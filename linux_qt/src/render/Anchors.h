#pragma once

#include "ChartMetrics.h"
#include "model/ChartProject.h"

#include <QRectF>
#include <QSet>
#include <optional>

// Implicit annotation anchoring, as the Mac's: a text, callout, text box, or arrow dropped or
// dragged near a task, milestone, or summary glues itself to it, and follows it from then on
// at a fixed offset in points. See docs/spec/canvas.md.
namespace Anchors {

// How near an annotation has to land to glue itself to an item, or to steal the connection
// from another, and how far an already-glued one can drift before it comes free.
constexpr double kSnapDistance = 60;
constexpr double kKeepDistance = 180;

bool canAnchor(ItemKind k);  // text, callout, text box, arrow
bool isTarget(ItemKind k);   // task, milestone, summary

// Positions every anchored annotation at its anchor's frame plus its offset; part of
// ChartMetrics::forModel. An anchor that's gone leaves the annotation at its own day and row.
void resolve(ChartMetrics &cm, const ChartModel &m);

// After any edit: an annotation that was itself moved keeps its move, by shifting its
// offset (less however far its anchor moved with it); every anchored annotation's own day
// and row are then re-derived from where it's drawn, as a fallback for when its anchor
// goes, and for builds that don't read anchors.
void settle(ChartModel &m, const ChartModel &before);
// settle() for each tab of `next` whose chart differs from its counterpart in `before`, as
// an edit reaching several tabs at once (an assistant reply) is finished, keeping what it
// worked on in view where a filter is on.
void settleChangedSheets(ChartProject &next, const ChartProject &before);

// After a drag or a drop settles: each of `ids` that can anchor glues to the nearest item
// within kSnapDistance, else keeps its anchor if still within kKeepDistance, else comes free.
void reevaluate(ChartModel &m, const QSet<QUuid> &ids);

// The gap between two rects' nearest edges: none when they touch or overlap.
double edgeGap(const QRectF &a, const QRectF &b);
// The nearest item `rect` could glue to within `maxDistance`, other than `excluding`.
std::optional<QUuid> nearestTarget(const ChartModel &m, const ChartMetrics &cm, const QRectF &rect,
                                   const QUuid &excluding, double maxDistance);

} // namespace Anchors
