#pragma once

#include "ChartModel.h"

#include <QByteArray>
#include <QHash>
#include <QMap>
#include <QSet>

// Import and export of the tools a plan already lives in: CSV (a flat task table, for
// spreadsheets and hand-typed plans) and MSPDI (Microsoft Project's XML, the full-fidelity
// one), and import from an Excel workbook, which is read into the same table as CSV. The same design as the macOS app's ChartInterchange: both map through one
// intermediate form, so the real work (outline levels to parents, dates to the chart's
// days, resource names to resources, predecessor references) is done once, and each
// format is reduced to its syntax.
//
// Both carry the whole schedule: tasks, milestones, summaries, nesting, all four
// relationship types, percent complete, notes, allocation, effort-driven hours, and the
// baseline, and markers (as custom columns and fields). Neither carries decorations, colours, fonts, or zoom, which are drawing rather
// than schedule; only MSPDI carries a resource's work calendar. A link's lag is read and
// dropped, since the file's own dates already contain it; export writes each link's lag in
// working days.
namespace Interchange {

// A workbook is only read.
enum class Format { Csv, Mspdi, Xlsx };
inline constexpr Format kExported[] = {Format::Csv, Format::Mspdi};

// What an import says about a task, each settled on its own when the file is imported again
// (see FileImport). The names are what the chart's file calls them, on both platforms.
namespace Fields {
inline const QString kName = QStringLiteral("name"), kKind = QStringLiteral("kind"), kParent = QStringLiteral("parent"),
                     kStart = QStringLiteral("start"), kFinish = QStringLiteral("finish"), kComplete = QStringLiteral("complete"),
                     kNotes = QStringLiteral("notes"), kDeadline = QStringLiteral("deadline"), kRepeats = QStringLiteral("repeats"), kWork = QStringLiteral("work"),
                     kResources = QStringLiteral("resources"), kPredecessors = QStringLiteral("predecessors"),
                     kBaselineStart = QStringLiteral("baselineStart"), kBaselineFinish = QStringLiteral("baselineFinish");
inline const QStringList kAll{kName, kKind, kParent, kStart, kFinish, kComplete, kNotes, kDeadline, kRepeats, kWork, kResources,
                              kPredecessors, kBaselineStart, kBaselineFinish};
} // namespace Fields

struct Predecessor {
    QString externalID; // the file's own id for the task, not a UUID
    DependencyType type = DependencyType::FinishToStart;
    // The link's lag in working days, as the chart places it (ChartModel::lagDays). Written
    // on export only: on import the file's dates already hold it.
    int lagDays = 0;
    bool operator==(const Predecessor &) const = default;
};

// A marker as a foreign format can describe it: a name, and for a level marker its levels,
// lowest first (empty for a flag). Its glyph, colour, and meaning have nowhere to go.
struct Marker {
    QString name;
    QStringList levels;
    bool operator==(const Marker &) const = default;
};

// One task's reading of one marker: its level by name (none for a flag, which is simply on)
// and the note saying why.
struct MarkerReading {
    QString marker;
    std::optional<QString> level;
    QString note;
    bool operator==(const MarkerReading &) const = default;
};

struct Task {
    QString externalID;
    QString name;
    ItemKind kind = ItemKind::Task; // task, milestone, or summary only
    int outlineLevel = 1;           // MS Project's: 1 is top level
    QDate start;
    QDate finish;                   // the last day occupied, inclusive
    double percentComplete = 0;     // 0–100
    QDate baselineStart, baselineFinish; // inclusive, as start/finish
    // Its spans in the chart's other baselines, by MS Project's number (1 to 10), inclusive
    // too. Only MSPDI has room for them.
    QMap<int, ChartBaseline::Span> otherBaselines;
    QDate deadline;                 // the last day it may finish on, when valid
    std::optional<Recurrence> recurrence; // how it repeats; only CSV and Excel say
    std::optional<double> workHours;
    QString notes;
    QStringList resourceNames;
    QVector<Predecessor> predecessors;
    QVector<MarkerReading> markers; // by marker name
    // What tells this row from the others the next time the file is imported
    // (docs/spec/external-ids.md, Merging an import): its ID, or a "Unique ID" beside one
    // that's only its place in the list. Empty for none.
    QString key;
};

struct ResourceEntry {
    QString name;
    double availability = 1;
    QSet<int> workingWeekdays = WorkCalendar::standard().workingWeekdays;
    double hoursPerDay = 8;
    QString notes;
};

struct Project {
    QString name;
    QDate start, finish; // where the format states them
    QVector<Task> tasks;
    QVector<ResourceEntry> resources;
    QVector<Marker> markers;
    // What the file has columns for (Fields), or nothing when it can say everything. What it
    // has none for isn't news about the plan.
    std::optional<QSet<QString>> columns = {};
    // The names of the rows with no dates, which aren't imported, and the IDs of those with one.
    QStringList leftOut = {};
    QSet<QString> leftOutKeys = {};
    // Why the file's rows can't be recognised when it's imported again, if they can't.
    QString keyProblem = {};
    // The markers, in lower case, that it has a column of notes for, or nothing when it can
    // hold them for any.
    std::optional<QSet<QString>> noteColumns = {};
    // The workbook's sheet it was read from.
    QString sheet = {};
};

// A file's plan, as a chart, with what's needed to recognise its rows when the file is
// imported again (see FileImport).
struct ImportedPlan {
    ChartModel chart;
    // Each item's row, by its ID. Empty when the rows can't be recognised.
    QHash<QUuid, QString> keys;
    // What was read, whose tasks are left out, being the chart by now.
    Project source;
};

struct PlanResult {
    std::optional<ImportedPlan> plan;
    QString error; // worded for the person, naming what was expected
};

struct Result {
    std::optional<ChartModel> chart;
    QString error; // worded for the person, naming what was expected
};

QString displayName(Format f);  // "Comma-Separated Values"
QString menuTitle(Format f);    // "Comma-Separated Values (.csv)…"
QString fileExtension(Format f);
QString fileFilter(Format f);
// Every file Import… takes: a workbook with macros is the same format, and the older ones are
// offered so as to be refused with a reason.
QString importFilter();
// Guessed from the extension: .csv or .txt, .xml, and .xlsx and its relations.
std::optional<Format> inferred(const QString &path);

// Every import is read here. `sheet` is the workbook's sheet to read if it still has a plan.
PlanResult plan(const QByteArray &data, Format f, const QString &sheet = {});
Result decode(const QByteArray &data, Format f);
QByteArray encode(const ChartModel &m, Format f);

Project project(const ChartModel &m);
ChartModel chart(const Project &p);
ImportedPlan plan(const Project &p);
// The imported chart with the open chart's view settings (zoom, row height, overlays),
// since neither format records them and resetting them would read as a bug.
ChartModel adopting(ChartModel imported, const ChartModel &existing);

namespace Csv {
QByteArray write(const Project &p);
// Fills `error` when the file can't be read.
Project read(const QByteArray &data, QString &error);

enum class Field { Id, UniqueId, Name, Type, OutlineLevel, Start, Finish, Duration, Work, PercentComplete, Resources,
                   Predecessors, Notes, BaselineStart, BaselineFinish, Deadline, Repeats };

// Which column holds what, from a table's header row.
struct Header {
    QHash<Field, int> columns;
    QVector<QPair<int, Marker>> markers;
    QHash<QString, int> notes; // by marker, in lower case

    Header() = default;
    explicit Header(const QStringList &cells);
    // Whether a row of a spreadsheet, which may have a title above its table, is the one naming
    // the columns.
    bool isTaskTable() const
    {
        return columns.contains(Field::Name) && (columns.contains(Field::Start) || columns.contains(Field::Finish));
    }
    std::optional<Field> fieldAt(int index) const;
};

// A task table, whatever it was typed in: how CSV and Excel files are both read. `groupLevels`
// is each row's place in the spreadsheet's own row grouping, used when no column gives an
// outline level.
Project read(const QVector<QStringList> &rows, const Header &header, const QVector<int> &groupLevels = {});
} // namespace Csv

namespace Mspdi {
QByteArray write(const Project &p);
Project read(const QByteArray &data, QString &error);
} // namespace Mspdi

// Reads a plan from an Excel workbook: the first visible sheet with a task table on it, turned
// into the rows a CSV import reads, so the two are read by one set of rules
// (docs/spec/interchange.md, Excel workbooks).
//
// A workbook is somebody else's file. What it unpacks to is bounded, a document type
// declaration (which no workbook has) is refused, macros and formulas are never run, and
// nothing outside the file is opened.
namespace Xlsx {
// The most a workbook may be, and unpack to, in bytes.
inline constexpr qint64 kSizeLimit = 50'000'000, kUnpackedLimit = 200'000'000;
inline constexpr int kRowLimit = 10'000;
// How far down the header row may be, below a title and notes.
inline constexpr int kHeaderDepth = 50;
inline constexpr int kColumnLimit = 500;

// `sheet` is read first, if it's there.
Project read(const QByteArray &data, QString &error, const QString &sheet = {}, qint64 unpackedLimit = kUnpackedLimit);

// The day a serial number stands for, or nothing. Excel counts from 1 January 1900 as day 1,
// and believes that there was a 29 February that year; workbooks from older Macs count from
// 1 January 1904 as day 0.
QDate day(double serial, bool is1904 = false);

// What a number is shown as.
enum class NumberStyle { Plain, Date, Time, Percent };
NumberStyle builtInStyle(int id);
// Told from the letters in the first part of a number format, leaving out what's quoted,
// escaped, or in brackets (a colour, a language).
NumberStyle formatStyle(const QString &code);
} // namespace Xlsx

} // namespace Interchange
