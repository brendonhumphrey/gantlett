#include "ChartTools.h"

#include "render/PptxChartRenderer.h"
#include "ai/Applier.h"
#include "ai/ChartSnapshot.h"
#include "ai/Describer.h"
#include "model/FileFormat.h"
#include "model/Interchange.h"
#include "model/Scheduler.h"
#include "model/ThemeLibrary.h"
#include "render/Anchors.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>

namespace ChartTools {

namespace {

struct LoadedChart {
    QString path;
    ChartProject project;
    QString revision;
};

QString json(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

Outcome failure(const QString &message)
{
    return {message, true};
}

// An absolute path (a leading ~ is expanded). Relative paths are refused: a desktop client
// starts the server wherever it likes, so one would never mean what the person meant.
QString filePath(const QJsonValue &raw, const QString &requiredExtension = {})
{
    const QString given = raw.toString();
    if (given.trimmed().isEmpty())
        throw Error{QStringLiteral("A path is needed: the absolute path of a .gantt file.")};
    QString path = given;
    if (path == QLatin1String("~") || path.startsWith(QLatin1String("~/")))
        path = QDir::homePath() + path.mid(1);
    if (!QDir::isAbsolutePath(path))
        throw Error{QStringLiteral("%1 is a relative path. Give the absolute path (or one starting with ~).").arg(given)};
    path = QDir::cleanPath(path);
    const QFileInfo info(path);
    if (!requiredExtension.isEmpty() && info.suffix().toLower() != requiredExtension)
        throw Error{QStringLiteral("%1 needs the .%2 extension, which is what Gantlett opens.").arg(info.fileName(), requiredExtension)};
    return path;
}

// As Document opens a chart: every tab normalised, so derived fields (summary spans, theme
// colours, dependency floors) are what the app's own assistant would see.
LoadedChart load(const QJsonValue &rawPath)
{
    const QString path = filePath(rawPath);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Error{QStringLiteral("Couldn't read %1: %2").arg(path, file.errorString())};
    const QByteArray data = file.readAll();
    FileFormat::LoadResult loaded = FileFormat::decode(data, QFileInfo(path).fileName());
    if (!loaded.project)
        throw Error{QStringLiteral("%1 isn't a chart this version of Gantlett can read: %2").arg(path, loaded.error)};
    for (ChartSheet &sheet : loaded.project->sheets)
        Scheduler::normalize(sheet.chart);
    return {path, *loaded.project, revision(data)};
}

// Writes as the app saves, atomically, and returns the new revision.
QString write(const ChartProject &project, const QString &path)
{
    const QByteArray data = FileFormat::encode(project);
    if (const QString error = FileFormat::write(path, data); !error.isEmpty())
        throw Error{QStringLiteral("Couldn't write %1: %2").arg(path, error)};
    return revision(data);
}

Outcome snapshotOutcome(const ChartProject &project, const QUuid &sheetID, const QString &path, const QString &revision,
                        const QJsonObject &extra = {})
{
    // The machine's saved themes, which setTheme can name.
    const auto snapshot = AI::ChartSnapshot::encode(project, sheetID, true, kSnapshotBudget, true, ThemeLibrary().themes());
    QJsonObject result{
        {QStringLiteral("path"), path},
        {QStringLiteral("revision"), revision},
        {QStringLiteral("tab"), QStringLiteral("$%1").arg(std::max(project.indexOf(sheetID), 0) + 1)},
        {QStringLiteral("complete"), snapshot.isComplete},
        {QStringLiteral("chart_state"), QJsonDocument::fromJson(snapshot.json.toUtf8()).object()},
    };
    for (auto it = extra.begin(); it != extra.end(); ++it)
        result.insert(it.key(), it.value());
    return {json(result)};
}

// MARK: - Tools

Outcome createChart(const QJsonObject &arguments)
{
    const QString path = filePath(arguments.value(QStringLiteral("path")), QString::fromLatin1(FileFormat::kExtension));
    if (QFileInfo::exists(path))
        throw Error{QStringLiteral("%1 already exists. Read it with read_chart, or choose another path.").arg(path)};
    ChartProject project = ChartProject::make();
    if (const QString name = arguments.value(QStringLiteral("tab_name")).toString().trimmed(); !name.isEmpty())
        project.renameSheet(project.activeSheetID, name);
    for (ChartSheet &sheet : project.sheets)
        Scheduler::normalize(sheet.chart);
    const QString revision = write(project, path);
    return snapshotOutcome(project, project.activeSheetID, path, revision, {{QStringLiteral("created"), true}});
}

Outcome readChart(const QJsonObject &arguments)
{
    const LoadedChart chart = load(arguments.value(QStringLiteral("path")));
    const QUuid sheetID = resolveTab(arguments.value(QStringLiteral("tab")), chart.project);
    return snapshotOutcome(chart.project, sheetID, chart.path, chart.revision);
}

Outcome editChart(const QJsonObject &arguments)
{
    const LoadedChart chart = load(arguments.value(QStringLiteral("path")));
    const QString revision = arguments.value(QStringLiteral("revision")).toString();
    if (revision.isEmpty())
        throw Error{QStringLiteral("edit_chart needs the revision read_chart returned, so the edit can't land on a chart that has changed since.")};
    if (revision != chart.revision)
        throw Error{QStringLiteral("Not applied: %1 has changed since revision %2 was read (it's now %3), so its handles may no longer mean the same items. Read it again and redo the edit against what's there now.")
                        .arg(QFileInfo(chart.path).fileName(), revision, chart.revision)};
    const QJsonValue rawOperations = arguments.value(QStringLiteral("operations"));
    if (!rawOperations.isArray())
        throw Error{QStringLiteral("edit_chart needs an operations array.")};
    const ChartProject &project = chart.project;
    const QUuid sheetID = resolveTab(arguments.value(QStringLiteral("tab")), project);
    const QJsonArray raw = rawOperations.toArray();
    const AI::OperationBatch batch = AI::OperationBatch::fromJson({{QStringLiteral("operations"), raw}});
    const int unreadable = std::max(0, int(raw.size()) - int(batch.operations.size()));

    // Handles exactly as the snapshot handed them out: by item and resource order on each tab.
    QHash<QUuid, AI::HandleTable> handles;
    for (const ChartSheet &sheet : project.sheets)
        handles.insert(sheet.id, AI::HandleTable(sheet.chart));
    const ChartModel &front = project.sheets[project.indexOf(sheetID)].chart;
    const QStringList changes = AI::Describer::describe(batch.operations, front, handles.value(sheetID));

    const AI::ProjectApplyResult applied = AI::apply(batch.operations, project, sheetID, handles, ThemeLibrary().themes());
    const AI::ApplyReport &report = applied.report;
    QStringList problems = report.problems;
    if (unreadable > 0)
        problems.prepend(QStringLiteral("%1 operation(s) couldn't be read (an unknown op, or a field of the wrong type) and were skipped").arg(unreadable));

    if (report.isDestructive(front.items.size()) && !arguments.value(QStringLiteral("confirm_destructive")).toBool()) {
        const QString what = report.replacesChart
                               ? QStringLiteral("replace the whole chart with the imported plan, decorations included")
                               : QStringLiteral("delete %1 of the chart's %2 items").arg(report.destructiveCount).arg(front.items.size());
        return failure(QStringLiteral("Not applied: this batch would %1. Tell the person what it removes and ask them; if they agree, send the same batch again with confirm_destructive: true. Nothing was written.").arg(what));
    }

    // Finished as the app finishes an assistant reply (Conversation, then
    // Document::applyProject). As in the app, the file reopens on the tab it was left on,
    // whichever tabs the batch reached or added.
    ChartProject updated = applied.project;
    for (ChartSheet &sheet : updated.sheets)
        Scheduler::normalize(sheet.chart);
    updated.activeSheetID = project.activeSheetID;
    Anchors::settleChangedSheets(updated, project);
    External::settleDismissed(updated, project);

    QJsonObject result{
        {QStringLiteral("applied"), report.applied},
        {QStringLiteral("skipped"), report.skipped + unreadable},
        {QStringLiteral("changes"), QJsonArray::fromStringList(changes)},
        {QStringLiteral("problems"), QJsonArray::fromStringList(problems)},
    };
    if (const QString summary = arguments.value(QStringLiteral("summary")).toString(); !summary.isEmpty())
        result.insert(QStringLiteral("summary"), summary);
    if (updated == project) {
        result.insert(QStringLiteral("written"), false);
        result.insert(QStringLiteral("revision"), chart.revision);
        return {json(result), report.applied == 0 && !problems.isEmpty()};
    }
    result.insert(QStringLiteral("written"), true);
    result.insert(QStringLiteral("revision"), write(updated, chart.path));
    if (report.destructiveCount > 0 || report.replacesChart)
        result.insert(QStringLiteral("note"), QStringLiteral("Items were removed, so #n handles have shifted. Read the chart again before another edit that uses them."));
    return {json(result)};
}

Outcome exportChart(const QJsonObject &arguments)
{
    const LoadedChart chart = load(arguments.value(QStringLiteral("path")));
    const QUuid sheetID = resolveTab(arguments.value(QStringLiteral("tab")), chart.project);
    const QString raw = arguments.value(QStringLiteral("format")).toString().toLower();
    const bool isSlide = raw == QLatin1String("pptx");
    Interchange::Format format = Interchange::Format::Csv;
    if (raw == QLatin1String("csv") || isSlide)
        format = Interchange::Format::Csv;
    else if (raw == QLatin1String("mspdi"))
        format = Interchange::Format::Mspdi;
    else
        throw Error{QStringLiteral("format must be \"csv\" (a task table for a spreadsheet), \"mspdi\" (Microsoft Project XML), or \"pptx\" (a PowerPoint slide of editable shapes).")};
    const QJsonValue output = arguments.value(QStringLiteral("output_path"));
    const bool isReturned = output.isUndefined() || output.isNull();
    if (isSlide && isReturned)
        throw Error{QStringLiteral("A pptx isn't text, so it can't be returned here. Give an output_path to write it to.")};
    const ChartModel &sheet = chart.project.sheets[chart.project.indexOf(sheetID)].chart;
    const QByteArray data = isSlide ? PptxChartRenderer::package(sheet).data() : Interchange::encode(sheet, format);
    if (isReturned)
        return {QString::fromUtf8(data)};
    const QString path = filePath(output);
    if (QFileInfo::exists(path))
        throw Error{QStringLiteral("%1 already exists; exporting won't overwrite a file. Choose another output_path.").arg(path)};
    if (const QString error = FileFormat::write(path, data); !error.isEmpty())
        throw Error{QStringLiteral("Couldn't write %1: %2").arg(path, error)};
    return {QStringLiteral("Wrote %1 (%2 bytes) to %3.").arg(isSlide ? QStringLiteral("PowerPoint Slide") : Interchange::displayName(format)).arg(data.size()).arg(path)};
}

} // namespace

const QSet<QString> &names()
{
    static const QSet<QString> s{QStringLiteral("create_chart"), QStringLiteral("read_chart"), QStringLiteral("edit_chart"),
                                 QStringLiteral("export_chart")};
    return s;
}

Outcome call(const QString &name, const QJsonObject &arguments)
{
    try {
        if (name == QLatin1String("create_chart")) return createChart(arguments);
        if (name == QLatin1String("read_chart")) return readChart(arguments);
        if (name == QLatin1String("edit_chart")) return editChart(arguments);
        if (name == QLatin1String("export_chart")) return exportChart(arguments);
        return failure(QStringLiteral("Unknown tool: %1").arg(name));
    } catch (const Error &error) {
        return failure(error.message);
    }
}

QString revision(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).left(8).toHex());
}

QUuid resolveTab(const QJsonValue &raw, const ChartProject &project)
{
    const QString ref = raw.toString().trimmed();
    if (ref.isEmpty())
        return project.activeSheetID;
    if (ref.startsWith(QLatin1Char('$'))) {
        bool ok = false;
        const int n = ref.mid(1).toInt(&ok);
        if (ok && n >= 1 && n <= project.sheets.size())
            return project.sheets[n - 1].id;
    }
    for (const ChartSheet &sheet : project.sheets)
        if (sheet.name == ref)
            return sheet.id;
    QVector<QUuid> folded;
    for (const ChartSheet &sheet : project.sheets)
        if (sheet.name.compare(ref, Qt::CaseInsensitive) == 0)
            folded << sheet.id;
    if (folded.size() == 1)
        return folded.first();
    QStringList tabs;
    for (int i = 0; i < project.sheets.size(); ++i)
        tabs << QStringLiteral("$%1 \"%2\"").arg(i + 1).arg(project.sheets[i].name);
    throw Error{QStringLiteral("No tab \"%1\". The tabs are %2.").arg(ref, tabs.join(QStringLiteral(", ")))};
}

} // namespace ChartTools
