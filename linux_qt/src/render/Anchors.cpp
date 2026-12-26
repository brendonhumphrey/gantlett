#include "Anchors.h"

#include "Geometry.h"

#include <cmath>

namespace Anchors {

bool canAnchor(ItemKind k)
{
    return k == ItemKind::Text || k == ItemKind::Callout || k == ItemKind::TextBox || k == ItemKind::Arrow;
}

bool isTarget(ItemKind k) { return k == ItemKind::Task || k == ItemKind::Milestone || k == ItemKind::Summary; }

void resolve(ChartMetrics &cm, const ChartModel &m)
{
    cm.anchoredOrigins.clear();
    for (const GanttItem &it : m.items) {
        if (it.anchorItem.isNull() || !canAnchor(it.kind))
            continue;
        const GanttItem *anchor = m.find(it.anchorItem);
        if (!anchor || !isTarget(anchor->kind))
            continue;
        cm.anchoredOrigins.insert(it.id, Geometry::unanchoredFrame(*anchor, cm).topLeft() + it.anchorOffset);
    }
}

namespace {

// The day and row whose own frame sits nearest `origin`, the inverse of Geometry's layout:
// a text, callout, or text box hangs from the top of its row, an arrow is centred in it.
// With a filter on, the rows seen beside each other aren't neighbours, so it keeps its own.
void placeAt(GanttItem &it, const QPointF &origin, const ChartMetrics &cm, bool filtered)
{
    // The nearest column boundary, as the day starting there (never a hidden weekend day).
    it.start = cm.dateAtBoundary(origin.x());
    if (filtered)
        return;
    const double h = Geometry::unanchoredFrame(it, cm).height();
    const double rowTop = it.kind == ItemKind::Arrow ? origin.y() + h / 2 - cm.rowHeight / 2 : origin.y();
    it.row = std::max(0, int(std::lround(cm.folding.rowOfLane(std::round(cm.laneAt(rowTop))))));
}

} // namespace

void settle(ChartModel &m, const ChartModel &before)
{
    const ChartMetrics cm = ChartMetrics::forModel(m);
    bool shifted = false;
    for (GanttItem &it : m.items) {
        if (it.anchorItem.isNull() || !canAnchor(it.kind) || cm.folding.isHidden(it.id))
            continue;
        const GanttItem *was = before.find(it.id);
        // Only a move of the annotation itself, and only once: an edit that set the anchor or
        // offset itself (a drag's preview, re-anchoring) has already placed it.
        if (!was || (was->start == it.start && was->row == it.row) || was->anchorItem != it.anchorItem
            || was->anchorOffset != it.anchorOffset)
            continue;
        // Moved itself: keep the move, less however far its anchor moved with it.
        QPointF delta = Geometry::unanchoredFrame(it, cm).topLeft() - Geometry::unanchoredFrame(*was, cm).topLeft();
        const GanttItem *anchor = m.find(it.anchorItem);
        const GanttItem *anchorWas = before.find(it.anchorItem);
        if (anchor && anchorWas)
            delta -= Geometry::unanchoredFrame(*anchor, cm).topLeft() - Geometry::unanchoredFrame(*anchorWas, cm).topLeft();
        it.anchorOffset += delta;
        shifted = true;
    }
    const ChartMetrics resolved = shifted ? ChartMetrics::forModel(m) : cm;
    for (GanttItem &it : m.items)
        if (const auto o = resolved.anchoredOrigins.constFind(it.id); o != resolved.anchoredOrigins.constEnd() && !resolved.folding.isHidden(it.id))
            placeAt(it, *o, resolved, m.isFiltered());
}

double edgeGap(const QRectF &a, const QRectF &b)
{
    const double dx = std::max(0.0, std::max(b.left() - a.right(), a.left() - b.right()));
    const double dy = std::max(0.0, std::max(b.top() - a.bottom(), a.top() - b.bottom()));
    return std::hypot(dx, dy);
}

std::optional<QUuid> nearestTarget(const ChartModel &m, const ChartMetrics &cm, const QRectF &rect,
                                   const QUuid &excluding, double maxDistance)
{
    std::optional<QUuid> best;
    double bestGap = maxDistance;
    for (const GanttItem &t : m.items) {
        if (t.id == excluding || !isTarget(t.kind) || cm.folding.isHidden(t.id))
            continue;
        const double gap = edgeGap(rect, Geometry::frame(t, cm));
        if (gap <= bestGap && (!best || gap < bestGap)) {
            best = t.id;
            bestGap = gap;
        }
    }
    return best;
}

void reevaluate(ChartModel &m, const QSet<QUuid> &ids)
{
    const ChartMetrics cm = ChartMetrics::forModel(m);
    for (GanttItem &it : m.items) {
        if (!ids.contains(it.id) || !canAnchor(it.kind))
            continue;
        const QRectF rect = Geometry::frame(it, cm);
        std::optional<QUuid> target = nearestTarget(m, cm, rect, it.id, kSnapDistance);
        if (!target && !it.anchorItem.isNull())
            if (const GanttItem *current = m.find(it.anchorItem); current && edgeGap(rect, Geometry::frame(*current, cm)) <= kKeepDistance)
                target = current->id;
        if (target) {
            it.anchorItem = *target;
            it.anchorOffset = rect.topLeft() - Geometry::frame(*m.find(*target), cm).topLeft();
        } else {
            it.anchorItem = QUuid();
            it.anchorOffset = QPointF();
        }
    }
}

void settleChangedSheets(ChartProject &next, const ChartProject &before)
{
    for (ChartSheet &sheet : next.sheets)
        if (const int i = before.indexOf(sheet.id); i >= 0 && !(sheet.chart == before.sheets[i].chart)) {
            // Every edit to a project settles here, so this is where a filtered chart keeps
            // what's being worked on in view.
            sheet.chart.keepInView(before.sheets[i].chart);
            settle(sheet.chart, before.sheets[i].chart);
        }
}

} // namespace Anchors
