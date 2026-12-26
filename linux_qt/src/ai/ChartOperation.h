#pragma once

#include "model/ChartModel.h"

#include <QHash>
#include <QJsonObject>
#include <QStringList>

// The edits the assistant can make to a chart in one batch (the Mac's ChartOperation). Every
// field beyond `op` is optional so a partly wrong reply still decodes; the applier decides
// which fields matter to an op, and validates and clamps them.
namespace AI {

enum class OperationKind {
    AddItem, UpdateItem, DeleteItem, AddDependency, RemoveDependency, SetProjectSpan, AddResource, UpdateResource,
    DeleteResource, AllocateResource, DeallocateResource, LevelResources, SetBaseline, ClearBaseline, ImportChart,
    // Layout tidying, run through ChartCommand as levelling is.
    DistributeHorizontally, DistributeVertically, SortRowsByStart, RemoveEmptyRows,
    // Tabs. There's deliberately no DeleteSheet: removing a tab is left to the person.
    AddSheet, RenameSheet, DuplicateSheet,
    // Markers.
    AddMarker, UpdateMarker, DeleteMarker, SetMarker, ClearMarker,
    // Themes.
    SetTheme, SetColorRule,
    // Presentation.
    SetPage,
    // The chart's holidays.
    SetHolidays,
    // Swimlanes.
    AddSwimlane, UpdateSwimlane, DeleteSwimlane,
    // Measures against another of the chart's baselines, by name.
    CompareBaseline
};
std::optional<OperationKind> operationKind(const QString &raw);
QString operationName(OperationKind k);

struct ChartOperation {
    OperationKind op = OperationKind::AddItem;
    // The tab it acts on ("$n", a tab's name, or a sheetKey from this batch); the
    // conversation's own tab when absent. For renameSheet/duplicateSheet, the tab renamed
    // or copied.
    std::optional<QString> sheet;
    // addSheet/duplicateSheet: a batch-local key for the tab this one creates.
    std::optional<QString> sheetKey;
    std::optional<QString> ref, key, kind, name, parent;
    std::optional<int> row;
    std::optional<double> startDay;
    std::optional<QString> startDate;
    std::optional<double> durationDays, durationWeeks;
    std::optional<QString> notes, color;
    std::optional<double> sizeScale, rotation;
    std::optional<QString> horizontalTextAlign, verticalTextAlign;
    // A box's, text's, callout's, or text box's height in rows; a box's outline or an arrow's line
    // weight; and a box's gradient: its second colour ("none" turns it off) and its angle.
    std::optional<double> heightRows, lineWeight;
    std::optional<QString> gradientColor;
    std::optional<double> gradientAngle;
    std::optional<bool> filled; // a box: false for outline only
    std::optional<bool> showOnTimeline;
    // addItem/updateItem, schedule items only: "automatic", "inside", "beside", "before", or
    // "hidden" (see LabelPosition). setPage: the chart's default.
    std::optional<QString> labelPosition;
    std::optional<double> allocatedHours;
    // addItem/updateItem, tasks and milestones: percent complete, 0-100 (a summary's is derived).
    std::optional<double> percentComplete;
    // addItem/updateItem, schedule items only: the last day it may finish on, yyyy-MM-dd, or
    // "none" to remove it.
    std::optional<QString> deadline;
    // Tasks and milestones: how it repeats, as Recurrence::text has it, or "none" to stop it.
    std::optional<QString> repeats;
    // addItem/updateItem, any kind: Keynote's Lock against handling by hand.
    std::optional<bool> locked;
    std::optional<QStringList> resources;
    std::optional<QString> resource, resourceKey;
    std::optional<double> availability, hoursPerDay;
    std::optional<QStringList> workingDays;
    // addResource/updateResource: the resource's leave as sent, each {from, to, note} (dates
    // yyyy-MM-dd; the applier checks), replacing what it has. An empty list clears it.
    struct LeaveValue {
        QString from, to, note;
    };
    std::optional<QVector<LeaveValue>> leave;
    std::optional<QString> from, to, type;
    // addDependency only: the working days to leave between the linked ends, which moves the
    // successor to exactly that gap. On a pair that's already linked, `type` and `lagDays`
    // change that link instead.
    std::optional<double> lagDays;
    std::optional<QString> projectStartDate, projectEndDate;
    std::optional<QStringList> items;
    std::optional<QString> format, content;
    // Markers: which marker ("%n", a name, or a markerKey from this batch), a batch-local key
    // for one addMarker defines, its kind, levels, drop level, glyph, and meaning, and for
    // setMarker a level (by name, or a number counting from 1) and the note saying why.
    // overridePerson lets setMarker/clearMarker change a value the person set.
    std::optional<QString> marker, markerKey, markerKind, dropLevel, glyph, description, level, note;
    std::optional<QStringList> levels;
    std::optional<bool> overridePerson;
    // setTheme: a built-in theme by name or id, whether to give custom-coloured items the
    // theme's colours too, and attributes to change (the Mac's ThemeSettings, kept as the
    // object it arrived as and read by the applier).
    std::optional<QString> theme;
    std::optional<bool> restyle;
    std::optional<QJsonObject> themeSettings;
    // setColorRule: "phase", "resource", "status", "criticalPath", "marker" (naming it in
    // `marker`), or "none".
    std::optional<QString> rule;
    // setPage (see PageSettings): the title block's visibility, title (empty follows the
    // tab's name), subtitle, date ("none", "today", or "fixed") and fixed date (yyyy-MM-dd),
    // the slide frame ("none", "widescreen", or "standard"), and the label details.
    std::optional<bool> showTitleBlock;
    std::optional<QString> title, subtitle, titleDate, titleDateValue, slideFrame;
    std::optional<bool> showLabelColumn;
    // setPage: the label column's Name width in points; 0 returns it to automatic.
    std::optional<double> labelColumnWidth;
    // The time scale: weekends folded away, weeks named by "date" or "number", and the month
    // the fiscal year starts in, as sent (a number 1-12 or a month's name; the applier checks).
    std::optional<bool> hideWeekends;
    std::optional<QString> weekLabels, fiscalYearStart;
    std::optional<bool> labelShowsDates, labelShowsDuration, labelShowsProgress;
    // setHolidays: the chart's holidays as sent, each a date (yyyy-MM-dd; the applier checks)
    // and a name, replacing any it has. An empty list clears them.
    std::optional<QVector<QPair<QString, QString>>> holidays;
    // Swimlanes. addItem/updateItem: the one it goes in; updateSwimlane/deleteSwimlane: the one
    // meant, by name, or by the id the snapshot gives when two share a name. How many rows tall
    // it is, and its place among them, 1 at the top.
    std::optional<QString> lane;
    std::optional<int> rows, position;

    // Nothing for an entry with no recognisable op, which is dropped rather than failing
    // the batch.
    static std::optional<ChartOperation> fromJson(const QJsonObject &o);
};

// The reply for one turn: a plain-English summary and the edits.
struct OperationBatch {
    QString summary;
    QVector<ChartOperation> operations;
    static OperationBatch fromJson(const QJsonObject &o);
};

// Limits and clamps applied to every batch before it may touch a chart.
namespace Limits {
inline constexpr int kMaxOperationsPerBatch = 200;
inline constexpr double kMaxStartDayMagnitude = 36500;
inline constexpr double kMaxExtendStartDays = 3650;
inline constexpr double kMaxDuration = 3650;
inline constexpr int kMaxRow = 500;
inline constexpr double kMinSizeScale = 0.25, kMaxSizeScale = 10;
inline constexpr int kMaxResources = 200;
inline constexpr int kMaxMarkers = 30;
inline constexpr int kMaxSheets = 50;
inline constexpr int kMaxSwimlanes = 50;
inline constexpr int kMaxBaselines = 50;
inline constexpr int kMaxResourcesPerItem = 20;
inline constexpr double kMaxAvailability = 50;
inline constexpr double kMinHoursPerDay = 0.5, kMaxHoursPerDay = 24;
inline constexpr double kMaxAllocatedHours = 100000;
inline constexpr int kMaxNameLength = 200;
inline constexpr int kMaxNotesLength = 2000;
inline constexpr int kMaxImportLength = 1000000;
// A batch deleting more than this many items, or more than this fraction of them, is
// confirmed before it lands.
inline constexpr int kDestructiveCountThreshold = 5;
inline constexpr double kDestructiveFractionThreshold = 0.5;
} // namespace Limits

// Resolves the references a reply uses ("#3", a name, or a batch-local key) to real ids,
// without ever letting the model invent one. Items are "#n" and resources "@n", in two
// separate tables, since an item and a resource may share a name.
class HandleTable
{
public:
    enum class Error { None, Unknown, Ambiguous };
    struct Resolution {
        QUuid id;
        Error error = Error::None;
        bool ok() const { return error == Error::None; }
    };

    HandleTable() = default;
    explicit HandleTable(const ChartModel &chart);
    void bind(const QString &key, const QUuid &id);
    void bindResource(const QString &key, const QUuid &id);
    void bindMarker(const QString &key, const QUuid &id);
    Resolution resolve(const QString &ref) const;
    Resolution resolveResource(const QString &ref) const;
    // Markers are "%n", in their own table too, since a marker may share an item's name.
    Resolution resolveMarker(const QString &ref) const;

private:
    static QString normalize(const QString &name) { return name.trimmed().toLower(); }
    static Resolution lookup(const QString &ref, const QHash<QString, QUuid> &handles, const QHash<QString, QUuid> &keys,
                             const QHash<QString, QVector<QUuid>> &names, const QSet<QUuid> &known);

    QHash<QString, QUuid> m_handles, m_keys, m_resourceHandles, m_resourceKeys, m_markerHandles, m_markerKeys;
    QHash<QString, QVector<QUuid>> m_names, m_resourceNames, m_markerNames;
    QSet<QUuid> m_known, m_knownResources, m_knownMarkers;
};

} // namespace AI
