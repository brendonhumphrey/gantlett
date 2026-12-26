#pragma once

#include "ChartModel.h"

#include <QHash>
#include <QSet>

// The scheduling engine: dependency floors, summary rollups, graph queries.
namespace Scheduler {

// Push every successor that breaks a relationship later (never earlier), in
// topological order so a chain settles in one pass.
void forwardPass(ChartModel &m);

// How an item's start and end moved, in days.
struct SpanChange {
    int start = 0;
    int end = 0;
};

// Moves what's linked after the changed items with them, keeping each gap, as after a drag:
// one pass in dependency order, each successor shifted by the most any predecessor it's
// anchored to moved (its start for SS and SF, its end otherwise). Unlinked items stay put.
void propagateShifts(ChartModel &m, const QHash<QUuid, SpanChange> &changes);

// Recompute every summary's span and percent-complete from its children.
void rollupSummaries(ChartModel &m);

// The invariants every committed model satisfies: rollup, then effort-driven spans and
// the forward pass until they settle, then rollup again (a pushed child may widen its
// summary).
void normalize(ChartModel &m);

bool wouldCreateCycle(const ChartModel &m, const QUuid &from, const QUuid &to);

// Why a relationship from -> to can't be created, or empty if it can.
QString connectionProblem(const ChartModel &m, const QUuid &from, const QUuid &to);

// Undirected dependency component containing `id` (including `id`).
QSet<QUuid> connectedChain(const ChartModel &m, const QUuid &id);

// All transitive children of a summary (excluding the summary itself).
QSet<QUuid> descendants(const ChartModel &m, const QUuid &id);

// Could `child` be nested under `parent` without creating a cycle?
bool canNest(const ChartModel &m, const QUuid &child, const QUuid &parent);

} // namespace Scheduler
