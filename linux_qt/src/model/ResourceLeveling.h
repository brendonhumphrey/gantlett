#pragma once

#include "ChartModel.h"

#include <QSet>

// Resource levelling, as the macOS app defines it (its ResourceLeveling.swift).
//
// Repacks the allocated tasks so that no resource is booked on two tasks at once and each
// one's utilisation sits as close to the 100% it could deliver as the plan allows, which
// under this model is the same statement: one task is 100% of a resource's day. Walking
// tasks and milestones in dependency order, earliest-drawn first, each levelable task gets
// the *earliest* whole day its resources are all free for its whole span; earliest rather
// than merely legal is what closes the troughs as well as flattening the peaks.
//
// Two bounds keep it from rewriting the plan: nothing moves earlier than the earliest day
// anything in scope already starts, and every relationship is still a floor. Tasks outside
// the scope don't move but book their days first-come, so levelling a selection packs it
// into the gaps the rest of the plan leaves. Only allocated tasks move.
namespace ResourceLeveling {

struct Outcome {
    QSet<QUuid> moved;      // start or derived span changed
    int considered = 0;     // tasks in scope
    QSet<QUuid> unresolved; // left double-booked: no clear day within the search horizon
    bool didMoveAnything() const { return !moved.isEmpty(); }
};

// The tasks a pass may move out of `scope` (the whole chart when null): allocated tasks.
QSet<QUuid> levelableItemIDs(const ChartModel &m, const QSet<QUuid> *scope = nullptr);

// The earliest start `item` can take without breaking a relationship into it, if any does.
std::optional<QDate> dependencyFloor(const ChartModel &m, const GanttItem &item);

Outcome level(ChartModel &m, const QSet<QUuid> *scope = nullptr);

} // namespace ResourceLeveling
