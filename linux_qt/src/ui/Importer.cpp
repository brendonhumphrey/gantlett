#include "Importer.h"

#include "model/Platform.h"

#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>

namespace {
const QString kSetting = QStringLiteral("importedFiles");
constexpr int kShownOverrides = 4;

QString idText(const QUuid &id) { return id.toString(QUuid::WithoutBraces); }
} // namespace

namespace ImportedFiles {

// Pairs of a connection and a path, oldest first.
void note(const QString &path, const QUuid &connection)
{
    QSettings settings;
    QStringList stored = settings.value(kSetting).toStringList(), kept;
    for (qsizetype i = 0; i + 1 < stored.size(); i += 2)
        if (stored[i] != idText(connection))
            kept << stored[i] << stored[i + 1];
    kept << idText(connection) << QFileInfo(path).absoluteFilePath();
    settings.setValue(kSetting, kept.mid(std::max<qsizetype>(0, kept.size() - 2 * kLimit)));
}

QString path(const QUuid &connection)
{
    const QStringList stored = QSettings().value(kSetting).toStringList();
    for (qsizetype i = 0; i + 1 < stored.size(); i += 2)
        if (stored[i] == idText(connection))
            return stored[i + 1];
    return {};
}

} // namespace ImportedFiles

Importer::Importer(Document *doc, QWidget *parent) : QWidget(parent), m_doc(doc)
{
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(10, 3, 6, 3);
    auto *lines = new QVBoxLayout;
    lines->setSpacing(3);
    m_label = new QLabel;
    m_label->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    m_overrides = new QLabel;
    m_overrides->setObjectName(QStringLiteral("importOverrides"));
    m_notes = new QLabel;
    for (QLabel *l : {m_overrides, m_notes}) {
        l->setTextFormat(Qt::PlainText);
        l->setForegroundRole(QPalette::PlaceholderText);
    }
    for (QLabel *l : {m_label, m_overrides, m_notes}) {
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        l->setWordWrap(true);
        lines->addWidget(l);
    }
    row->addLayout(lines, 1);
    auto *close = new QToolButton;
    close->setText(QStringLiteral("✕"));
    close->setAutoRaise(true);
    close->setToolTip(QStringLiteral("Close"));
    row->addWidget(close, 0, Qt::AlignTop);
    connect(close, &QToolButton::clicked, this, &QWidget::hide);
    connect(m_label, &QLabel::linkActivated, this, &Importer::select);
    connect(m_doc, &Document::modelChanged, this, &Importer::settle);
    hide();
}

const Connection *Importer::connection() const { return FileImport::connectionOn(m_doc->project(), m_doc->project().activeSheetID); }

QString Importer::text() const
{
    if (isHidden())
        return {};
    QStringList out;
    for (const QLabel *l : {m_label, m_overrides, m_notes})
        if (!l->text().isEmpty())
            out << l->text();
    return out.join(QLatin1Char('\n'));
}

void Importer::refuse(const QString &why) { QMessageBox::warning(window(), QStringLiteral("Couldn't Complete That"), why); }

void Importer::chooseImport(const QString &title)
{
    if (const QString path = chooseFile ? chooseFile(title) : QString(); !path.isEmpty())
        importFile(path);
}

std::optional<Importer::Pending> Importer::read(const QString &path)
{
    const QString name = QFileInfo(path).fileName();
    const auto format = Interchange::inferred(path);
    if (!format) {
        refuse(QStringLiteral("Gantlett doesn't recognize “%1”. Import expects a .csv task list, an Excel .xlsx workbook, or a "
                              "Microsoft Project .xml (MSPDI) file.")
                   .arg(name));
        return std::nullopt;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        refuse(QStringLiteral("“%1” couldn't be read: %2").arg(name, file.errorString()));
        return std::nullopt;
    }
    const Connection *from = connection();
    // The sheet it was read from before, for the same workbook; no more than a workbook may be
    // is held, and one byte more, which is refused.
    const QByteArray data = *format == Interchange::Format::Xlsx ? file.read(Interchange::Xlsx::kSizeLimit + 1) : file.readAll();
    auto result = Interchange::plan(data, *format, from && from->name == name ? FileImport::sheetName(*from) : QString());
    if (!result.plan) {
        refuse(result.error);
        return std::nullopt;
    }
    Pending p;
    p.plan = std::move(*result.plan);
    p.path = path;
    p.name = name;
    p.sheet = m_doc->project().activeSheetID;
    p.cameFromFile = from != nullptr;
    if (from && !p.plan.keys.isEmpty()) {
        ChartProject trial = m_doc->project();
        p.connection = from->id;
        p.trial = FileImport::update(trial, p.sheet, from->id, p.plan, name);
    }
    return p;
}

void Importer::importFile(const QString &path)
{
    const auto p = read(path);
    if (!p)
        return;
    // One confirmation is enough, since the whole import is one undo step; a chart with nothing
    // on it has nothing to lose and isn't asked about.
    const ChartModel &current = m_doc->model();
    if (current.items.isEmpty() && current.resources.isEmpty())
        replaceWith(*p);
    else
        answer(*p);
}

void Importer::update()
{
    const Connection *from = connection();
    if (!from)
        return;
    const QString path = ImportedFiles::path(from->id);
    if (path.isEmpty() || !QFileInfo(path).isReadable() || !Interchange::inferred(path))
        return chooseImport(QStringLiteral("Where is “%1”? Choose it to update this chart from it.").arg(from->name));
    const auto p = read(path);
    if (!p)
        return;
    if (p->canUpdate() && !p->trial.looksDifferent)
        updateFrom(*p);
    else
        answer(*p);
}

void Importer::answer(const Pending &p)
{
    switch (ask(p)) {
    case Answer::Update: updateFrom(p); break;
    case Answer::Replace: replaceWith(p); break;
    case Answer::Cancel: break;
    }
}

Importer::Answer Importer::ask(const Pending &p)
{
    const QString replacing = QStringLiteral("Replacing removes everything on this tab's chart, including any text, callouts, and other "
                                             "decorations, which the file can't carry.");
    QString question, message;
    if (!p.canUpdate()) {
        question = QStringLiteral("Replace this chart with the imported file?");
        if (p.cameFromFile && !p.plan.source.keyProblem.isEmpty())
            message = QStringLiteral("The chart can't be updated from this file. ") + p.plan.source.keyProblem
                + QStringLiteral(" Every row needs an ID of its own.\n\n");
        message += replacing + QStringLiteral(" This can be undone with %1.").arg(Platform::keys("Ctrl+Z"));
    } else {
        question = QStringLiteral("Update this chart from “") + p.name + QStringLiteral("”, or replace it?");
        if (p.trial.looksDifferent)
            message = QStringLiteral("Most of this file's rows aren't the tasks that had the same IDs, so it may be a different plan.\n\n");
        message += QStringLiteral("Updating keeps what you've done on the chart, except where the file has changed the same thing. ")
            + FileImport::forecast(p.trial) + QStringLiteral("\n\n") + replacing + QStringLiteral(" Either can be undone with %1.").arg(Platform::keys("Ctrl+Z"));
    }
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Import"), question, QMessageBox::Cancel, window());
    box.setTextFormat(Qt::PlainText); // a file's name and its rows' are somebody else's
    box.setInformativeText(message);
    // The likelier first, which is the one Return presses.
    QPushButton *update = nullptr;
    if (p.canUpdate() && !p.trial.looksDifferent)
        update = box.addButton(QStringLiteral("Update Chart"), QMessageBox::AcceptRole);
    QPushButton *replace = box.addButton(QStringLiteral("Replace Chart"), QMessageBox::DestructiveRole);
    if (p.canUpdate() && p.trial.looksDifferent)
        update = box.addButton(QStringLiteral("Update Anyway"), QMessageBox::ActionRole);
    box.setDefaultButton(p.canUpdate() && !p.trial.looksDifferent ? update : replace);
    box.exec();
    return box.clickedButton() == replace ? Answer::Replace : update && box.clickedButton() == update ? Answer::Update : Answer::Cancel;
}

void Importer::updateFrom(const Pending &p)
{
    FileImport::Result result;
    m_doc->applyProject(QStringLiteral("Update from Import"),
                        [&](ChartProject &project) { result = FileImport::update(project, p.sheet, p.connection, p.plan, p.name); });
    ImportedFiles::note(p.path, p.connection);
    report(p, result, {}, p.connection);
}

void Importer::replaceWith(const Pending &p)
{
    m_doc->setSelection(Selection());
    QUuid made;
    m_doc->applyProject(QStringLiteral("Import"), [&](ChartProject &project) { made = FileImport::replace(project, p.sheet, p.plan, p.name); });
    QStringList notes;
    if (made.isNull() && !p.plan.source.keyProblem.isEmpty())
        notes << QStringLiteral("To update this chart from the file later, every row needs an ID of its own. ") + p.plan.source.keyProblem;
    if (!made.isNull())
        ImportedFiles::note(p.path, made);
    report(p, std::nullopt, notes, made);
}

void Importer::report(const Pending &p, const std::optional<FileImport::Result> &result, QStringList notes, const QUuid &connection)
{
    const QStringList out = p.plan.source.leftOut;
    if (!out.isEmpty()) {
        QStringList some;
        for (const QString &name : out.mid(0, 3))
            some << QStringLiteral("“") + name + QStringLiteral("”");
        notes.prepend((out.size() == 1 ? QStringLiteral("1 row was left out for having no dates: ")
                                       : QStringLiteral("%1 rows were left out for having no dates: ").arg(out.size()))
                      + some.join(QStringLiteral(", ")) + (out.size() > 3 ? QStringLiteral("…") : QString()));
    }
    // Nothing the person wouldn't already know.
    if (!result && notes.isEmpty())
        return hide();

    m_sheet = p.sheet;
    m_result = result.value_or(FileImport::Result());
    const Connection *c = External::findConnection(m_doc->project(), connection);
    m_refreshed = c ? c->lastRefreshed : QDateTime();

    QStringList parts;
    auto part = [&](const char *key, qsizetype count, const QString &words) {
        if (count > 0)
            parts << QStringLiteral("<a href=\"%1\">%2 %3</a>").arg(QLatin1String(key)).arg(count).arg(words);
    };
    part("updated", m_result.updated.size(), QStringLiteral("updated"));
    part("added", m_result.added.size(), QStringLiteral("added"));
    part("overridden", m_result.overrides.size(),
         m_result.overrides.size() == 1 ? QStringLiteral("change of yours replaced") : QStringLiteral("changes of yours replaced"));
    part("missing", m_result.missing.size(), QStringLiteral("not in the file"));
    m_label->setText(p.name.toHtmlEscaped() + QStringLiteral(": ")
                     + (!result           ? QStringLiteral("imported.")
                        : parts.isEmpty() ? QStringLiteral("nothing has changed.")
                                          : parts.join(QStringLiteral(" · "))));

    const int sheet = m_doc->project().indexOf(m_sheet);
    QStringList lines, rest;
    for (const FileImport::Override &o : std::as_const(m_result.overrides))
        (lines.size() < kShownOverrides ? lines : rest) << FileImport::text(o, m_doc->project().sheets[sheet].chart);
    if (!rest.isEmpty())
        lines << QStringLiteral("and %1 more").arg(rest.size());
    m_overrides->setText(lines.join(QLatin1Char('\n')));
    m_overrides->setToolTip(rest.isEmpty() ? QString() : QStringLiteral("<p style='white-space:pre'>%1</p>").arg(rest.join(QLatin1Char('\n')).toHtmlEscaped()));
    m_overrides->setVisible(!lines.isEmpty());
    m_notes->setText(notes.join(QLatin1Char('\n')));
    m_notes->setVisible(!notes.isEmpty());
    show();
}

void Importer::settle()
{
    if (isHidden())
        return;
    const Connection *c = FileImport::connectionOn(m_doc->project(), m_sheet);
    if (m_doc->project().indexOf(m_sheet) < 0 || (c ? c->lastRefreshed : QDateTime()) != m_refreshed)
        hide();
}

void Importer::select(const QString &part)
{
    const int sheet = m_doc->project().indexOf(m_sheet);
    if (sheet < 0)
        return;
    QList<QUuid> wanted;
    if (part == QLatin1String("updated"))
        wanted = m_result.updated;
    else if (part == QLatin1String("added"))
        wanted = m_result.added;
    else if (part == QLatin1String("missing"))
        wanted = m_result.missing;
    else
        for (const FileImport::Override &o : std::as_const(m_result.overrides))
            wanted << o.item;
    // Any deleted since are gone.
    QList<QUuid> here;
    for (const GanttItem &it : m_doc->project().sheets[sheet].chart.items)
        if (wanted.contains(it.id))
            here << it.id;
    if (here.isEmpty())
        return;
    if (m_doc->project().activeSheetID != m_sheet)
        m_doc->setActiveSheet(m_sheet);
    m_doc->setSelection(Selection::ofItems(here));
    emit showSelection(false);
}
