#pragma once

#include "ChartModel.h"

#include <QHash>
#include <QList>
#include <optional>

// Deadlines: the day an item must be finished by, checked against the plan but never moving
// it (the Mac's Deadlines.swift; see docs/spec/deadlines.md). Where one is drawn is
// render/DeadlineMark.
namespace Deadlines {

// The kinds with a finish to hold to a date, as for a baseline.
inline bool canHave(ItemKind k) { return Kinds::isSchedule(k); }

// How an item stands against its deadline.
struct Status {
    int daysPast = 0; // calendar days past it; negative with days to spare
    bool isMissed() const { return daysPast > 0; }
    // "On the day", "4 days to spare", or "Missed by 2 days".
    QString description() const;
};

// Whether an item meets its deadline, or nothing without one: the one answer the canvas,
// pictures, inspector, and assistant all give. A milestone is judged on its own day, anything
// else on its last day worked, and a series on its last occurrence.
std::optional<Status> status(const ChartModel &m, const GanttItem &it);

// An item's own last day, where a deadline starts when it's switched on.
QDate lastDay(const GanttItem &it);

// The items that miss their deadlines, hidden ones too, in item order.
QList<QUuid> missed(const ChartModel &m);

// The latest each task and milestone can start with its own deadline met, and that of every
// summary it's in. A summary's holds to the midnight ending the day, for milestones too, as
// the summary's own finish does. Only items held by one are listed.
QHash<QUuid, QDate> latestStarts(const ChartModel &m);

// Sets an item's deadline, or removes it with nothing. Ignored on a kind that can't have one.
void set(ChartModel &m, const QUuid &id, std::optional<QDate> day);

} // namespace Deadlines
