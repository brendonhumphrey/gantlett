#pragma once

#include "ChartModel.h"

#include <QSet>

// Schedule baselining, as the Mac does it (see docs/spec/baselines.md). A chart can keep
// several and compares against one at a time, captured per item as calendar dates, so moving
// the project later reads as slip and work added afterwards has none (reads as unplanned
// rather than on time). Everything that draws, measures, or exports "the baseline" reads it
// there; the rest wait in ChartModel::baselines, and choosing one swaps the two. Variance is
// judged on the finish.
namespace Baseline {

inline bool canBaseline(ItemKind k) { return Kinds::isSchedule(k); }

struct Variance {
    int start = 0;
    int finish = 0; // positive: later than planned
    bool isLate() const { return finish > 0; }
    bool isEarly() const { return finish < 0; }
    // "3 days late", "1 day early", or "On plan".
    static QString describe(int days);
};

std::optional<Variance> variance(const GanttItem &it);

// Records the current span of every schedule item, or those in `ids`, and stamps when.
void set(ChartModel &m, const QSet<QUuid> *ids = nullptr, const QDateTime &at = QDateTime::currentDateTime());
// Forgets the baseline compared for every item, or those in `ids`. With none of it left, the
// latest of the others is compared instead.
void clear(ChartModel &m, const QSet<QUuid> *ids = nullptr);

// Every baseline the chart has, in the order they were added, for showing: a chart's only one
// needn't be in ChartModel::baselines.
QVector<ChartBaseline> all(const ChartModel &m);
// What `all` calls a chart's only one before it has a name.
QUuid onlyID();
// The one everything is measured against.
std::optional<ChartBaseline> compared(const ChartModel &m);
// A baseline by name, however it's capitalised.
std::optional<ChartBaseline> named(const ChartModel &m, const QString &name);
// Records the current plan (or just `ids`) as a further baseline and compares against it,
// keeping the others. Nothing happens when there's nothing to record.
void add(ChartModel &m, const QString &name = {}, const QSet<QUuid> *ids = nullptr,
         const QDateTime &at = QDateTime::currentDateTime());
// Compares against another of the chart's baselines.
void compare(ChartModel &m, const QUuid &id);
// Blank names are refused; one that's taken has a number added.
void rename(ChartModel &m, const QUuid &id, const QString &name);
// Forgets one baseline whole, compared or not.
void remove(ChartModel &m, const QUuid &id);
// After reading a file: exactly one baseline is compared, whatever an app that knows of only
// one did to it.
void repair(ChartModel &m);

struct Summary {
    int baselined = 0, late = 0, early = 0;
    std::optional<int> projectFinishVariance; // latest finish now against latest planned
};
Summary summary(const ChartModel &m);

// The line the chart inspector shows: when it was set, the finish's slip, and counts.
QString summaryText(const ChartModel &m);

} // namespace Baseline
