#include "Document.h"

#include "model/ChartCommand.h"
#include "model/FileFormat.h"
#include "model/Folding.h"

#include <utility>

#include "model/Scheduler.h"
#include "render/Anchors.h"

#include <QUndoCommand>

namespace {

class SnapshotCommand : public QUndoCommand
{
public:
    SnapshotCommand(Document *doc, const QString &name, ChartProject before, ChartProject after, QString mergeKey)
        : QUndoCommand(name), m_doc(doc), m_before(std::move(before)), m_after(std::move(after)),
          m_mergeKey(std::move(mergeKey))
    {
    }

    void undo() override { m_doc->restore(m_before); }
    void redo() override { m_doc->restore(m_after); }

    int id() const override { return m_mergeKey.isEmpty() ? -1 : 1; }

    bool mergeWith(const QUndoCommand *other) override
    {
        const auto *o = static_cast<const SnapshotCommand *>(other);
        // A run of zooms on one tab is one step; the same run continued on another isn't.
        if (o->m_mergeKey != m_mergeKey || o->m_after.activeSheetID != m_after.activeSheetID)
            return false;
        m_after = o->m_after;
        return true;
    }

    void amend(const std::function<void(ChartProject &)> &amend)
    {
        amend(m_before);
        amend(m_after);
    }

private:
    Document *m_doc;
    ChartProject m_before;
    ChartProject m_after;
    QString m_mergeKey;
};

// A project as a document holds it.
ChartProject settled(ChartProject p)
{
    p.syncTabNames();
    for (ChartSheet &s : p.sheets)
        Scheduler::normalize(s.chart);
    return p;
}

// What a project would be saved as, but for the tab in front: switching tabs isn't an edit
// anyone would want to protect. The models themselves can't be compared, since each keeps the
// JSON it was read from, which an edit made here and the same edit read back don't share.
QByteArray contents(ChartProject p)
{
    p.activeSheetID = p.sheets.isEmpty() ? QUuid() : p.sheets.first().id;
    return FileFormat::encode(p);
}

} // namespace

Document::Document(ChartProject project, QObject *parent) : QObject(parent), m_project(settled(std::move(project))), m_saved(m_project)
{
    connect(&m_undo, &QUndoStack::cleanChanged, this, &Document::filePathChanged);
}

Document::~Document()
{
    // A stack with unsaved edits emits cleanChanged as it's destroyed. Forwarded, that reached
    // MainWindow::updateTitle on a window already halfway through its own destructor, crashing
    // whenever a window closed with its changes discarded.
    disconnect(&m_undo, nullptr, this, nullptr);
}

bool Document::apply(const QString &undoName, const std::function<void(ChartModel &)> &edit, const QString &mergeKey)
{
    ChartModel next = m_project.activeChart();
    edit(next);
    // An edit that replaces the chart outright (an import) still belongs to this tab.
    next.tabName = m_project.activeSheet().name;
    Scheduler::normalize(next);
    next.keepInView(m_project.activeChart());
    // Anchored annotations follow their items, and keep a move made to them.
    Anchors::settle(next, m_project.activeChart());
    if (next == m_project.activeChart())
        return false;
    ChartProject after = m_project;
    after.activeChart() = std::move(next);
    External::settleDismissed(after, m_project);
    m_undo.push(new SnapshotCommand(this, undoName, m_project, std::move(after), mergeKey));
    return true;
}

bool Document::applyProject(const QString &undoName, const std::function<void(ChartProject &)> &edit, const QString &mergeKey)
{
    ChartProject next = m_project;
    edit(next);
    next.syncTabNames();
    Anchors::settleChangedSheets(next, m_project);
    External::settleDismissed(next, m_project);
    if (next == m_project)
        return false;
    m_undo.push(new SnapshotCommand(this, undoName, m_project, std::move(next), mergeKey));
    return true;
}

Document::ExternalChange Document::externalChange(const ChartProject &disk) const
{
    const QByteArray theirs = contents(settled(disk));
    if (theirs == contents(m_saved) || theirs == contents(m_project))
        return ExternalChange::None;
    return isModified() ? ExternalChange::Conflict : ExternalChange::Reload;
}

void Document::reload(const ChartProject &disk)
{
    ChartProject next = settled(disk);
    if (next.indexOf(m_project.activeSheetID) >= 0)
        next.activeSheetID = m_project.activeSheetID;
    m_undo.push(new SnapshotCommand(this, QStringLiteral("Reload from Disk"), m_project, std::move(next), {}));
    markSaved();
}

void Document::keepOver(const ChartProject &disk)
{
    m_saved = settled(disk);
    // Undoing back to what was last saved no longer matches the file.
    m_undo.resetClean();
}

void Document::markSaved()
{
    m_saved = m_project;
    m_undo.setClean();
    if (std::exchange(m_changedOutsideUndo, false))
        emit filePathChanged(); // the title's edited mark
}

void Document::amendHistory(const std::function<void(ChartProject &)> &amend)
{
    // Every command on the stack is one of ours, and the stack hands them out const only so
    // that what they do isn't changed, which this doesn't.
    for (int i = 0; i < m_undo.count(); ++i)
        const_cast<SnapshotCommand *>(static_cast<const SnapshotCommand *>(m_undo.command(i)))->amend(amend);
    amend(m_project);
    m_changedOutsideUndo = true;
    emit filePathChanged();
    emit modelChanged();
}

bool Document::refreshForToday(const QDate &today)
{
    bool changed = false;
    for (ChartSheet &sheet : m_project.sheets) {
        if (!sheet.chart.colorRule || sheet.chart.colorRule->kind != ColorRule::Kind::Status)
            continue;
        ChartModel updated = sheet.chart;
        updated.resolveThemeColors(today);
        if (updated.items != sheet.chart.items) {
            sheet.chart = updated;
            changed = true;
        }
    }
    if (changed) {
        m_changedOutsideUndo = true;
        emit modelChanged();
        emit filePathChanged();
    }
    return changed;
}

void Document::restore(const ChartProject &p)
{
    const QUuid previous = m_project.activeSheetID;
    const bool sheetsDiffer = p.sheets.size() != m_project.sheets.size() || [&] {
        for (int i = 0; i < p.sheets.size(); ++i)
            if (p.sheets[i].id != m_project.sheets[i].id || p.sheets[i].name != m_project.sheets[i].name)
                return true;
        return false;
    }();
    m_project = p;
    if (m_project.activeSheetID != previous) {
        m_selection = Selection();
        emit activeSheetChanged(previous, m_project.activeSheetID);
        emit selectionChanged();
    }
    if (sheetsDiffer || m_project.activeSheetID != previous)
        emit sheetsChanged();
    pruneSelection();
    emit modelChanged();
}

void Document::setActiveSheet(const QUuid &id)
{
    if (id == m_project.activeSheetID || m_project.indexOf(id) < 0)
        return;
    const QUuid previous = m_project.activeSheetID;
    m_project.activeSheetID = id;
    m_selection = Selection();
    emit activeSheetChanged(previous, id);
    emit sheetsChanged();
    emit selectionChanged();
    emit modelChanged();
}

void Document::setSelection(const Selection &s)
{
    if (s == m_selection)
        return;
    // What a filter hides has nothing to stand for it, so being taken there brings it into view.
    if (!s.items.isEmpty() && model().isFiltered())
        if (const auto shown = ChartCommand::reveal(QSet<QUuid>(s.items.begin(), s.items.end())).run(model()))
            apply(shown->actionName, [&](ChartModel &m) { m = shown->chart; });
    m_selection = s;
    pruneSelection();
    emit selectionChanged();
}

void Document::pruneSelection()
{
    const Selection before = m_selection;
    const ChartModel &m = model();
    m_selection.items.removeIf([&](const QUuid &id) { return !m.find(id); });
    // What a filter hides can't be selected. Nor can what's folded away under a collapsed
    // summary be seen to be: the summary is, in its place.
    if (const Folding folding = Folding::compute(m); !folding.isEmpty()) {
        QList<QUuid> seen;
        for (const QUuid &id : std::as_const(m_selection.items))
            if (folding.filteredOut.contains(id))
                continue;
            else if (const QUuid shown = folding.hiddenIn.value(id, id); !seen.contains(shown))
                seen << shown;
        m_selection.items = seen;
        if (const Dependency *d = m.findDependency(m_selection.dependency); d && !folding.showsLink(*d))
            m_selection.dependency = QUuid();
    }
    if (!m_selection.dependency.isNull() && !m.findDependency(m_selection.dependency))
        m_selection.dependency = QUuid();
    if (!m_selection.resource.isNull() && !m.findResource(m_selection.resource))
        m_selection.resource = QUuid();
    if (!m_selection.marker.isNull() && !m.findMarker(m_selection.marker))
        m_selection.marker = QUuid();
    if (!m_selection.swimlane.isNull() && !m.findSwimlane(m_selection.swimlane))
        m_selection.swimlane = QUuid();
    if (!(before == m_selection))
        emit selectionChanged();
}

void Document::setFilePath(const QString &path)
{
    m_filePath = path;
    emit filePathChanged();
}

bool Document::isPristine() const
{
    return m_filePath.isEmpty() && !isModified() && m_undo.count() == 0 && m_project.sheets.size() == 1
        && model().items.isEmpty();
}
