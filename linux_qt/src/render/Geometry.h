#pragma once

#include "ChartMetrics.h"

#include <QPainterPath>
#include <QPolygonF>
#include <QRectF>
#include <QTransform>

// Where each object sits on the page. Shared by painting, hit-testing and handles so
// they can never disagree.
namespace Geometry {

// The item's unrotated frame in page coordinates.
// How far above its frame's bottom an arrow's shaft runs, as on the Mac.
constexpr double kArrowShaftInset = 6;

QRectF frame(const GanttItem &it, const ChartMetrics &cm);
// The frame from the item's own day and row, ignoring any anchor.
QRectF unanchoredFrame(const GanttItem &it, const ChartMetrics &cm);
// One of a repeating item's occurrences after the first, and where it's drawn.
struct Occurrence {
    GanttItem item;
    QRectF rect;
};
// Where `it`'s occurrences after the first are drawn, which every renderer takes from here.
// None when it doesn't repeat (the Mac's ChartMetrics.laterOccurrences).
QVector<Occurrence> laterOccurrences(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm);
// Where the last occurrence's shape ends, for a label that goes after the series. Nothing when
// the item doesn't repeat.
std::optional<double> seriesEndX(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm);
// Rotation about the frame's centre (identity for unrotated kinds).
QTransform rotation(const GanttItem &it, const ChartMetrics &cm);
// The frame after rotation.
QPolygonF outline(const GanttItem &it, const ChartMetrics &cm);
// Everything the item paints, including a callout's tail.
QRectF bounds(const GanttItem &it, const ChartMetrics &cm);

// A task's corner radius, and a summary's outline and how deep the bar across its top is,
// under the chart's theme.
double taskRadius(const ChartTheme &theme, const QRectF &frame);
QPolygonF summaryOutline(const ChartTheme &theme, const QRectF &frame);
double summaryDepth(const ChartTheme &theme, const QRectF &frame);

// Summary bar height relative to the row, used by drop-to-nest hit testing.
QRectF summaryBar(const GanttItem &it, const ChartMetrics &cm);

QPointF calloutTip(const GanttItem &it, const ChartMetrics &cm);
QPainterPath calloutPath(const GanttItem &it, const ChartMetrics &cm);

// Where a label is drawn and where the in-place editor opens (unrotated frame coords).
QRectF labelRect(const GanttItem &it, const ChartMetrics &cm);

// Dependency attachment: the start (left) or finish (right) end of the item.
QPointF attachPoint(const GanttItem &it, const ChartMetrics &cm, bool finish);
// Connect handle, just outside the start or finish edge.
QPointF connectHandle(const GanttItem &it, const ChartMetrics &cm, bool finish);
// Whether a connection dropped at page point `page` on `it` attaches to its finish rather
// than its start: landing within `handleHit` of a handle picks that handle; elsewhere on a
// bar the nearer end wins, and a milestone, having no length, takes its start (v0.68).
bool connectDropsOnFinish(const GanttItem &it, const ChartMetrics &cm, const QPointF &page, double handleHit = 7);

// How a task's resource badges sit on its bar, the Mac's ResourceBadgeLayout: up to three
// circles of initials at the trailing end, the rest folded into a "+N" counter, and none
// at all once the bar is too short for a legible circle or too narrow to spare half its
// width. Every renderer places them from this, so the canvas and exports agree.
struct BadgeLayout {
    static constexpr int kMaxVisible = 3;
    static constexpr double kSpacing = 2;
    static constexpr double kTrailingInset = 4;
    static constexpr double kMinimumDiameter = 9;

    double diameter = 0;
    QVector<const Resource *> shown;
    int overflow = 0;       // how many the counter stands for
    double stripWidth = 0;  // reserved at the bar's end; the label pads itself away from it

    bool isEmpty() const { return shown.isEmpty() && overflow == 0; }
    // "+2" beside other badges, a bare count when it's the only one there's room for.
    QString overflowLabel() const;
    // Each badge's circle, left to right, the counter last.
    QVector<QRectF> circles(const QRectF &bar) const;
};
BadgeLayout badgeLayout(const QVector<const Resource *> &resources, const QSizeF &barSize);

bool hit(const GanttItem &it, const ChartMetrics &cm, const QPointF &p, double tolerance = 2.0);
// The same, on `it` or any other occurrence of it.
bool hitAny(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm, const QPointF &p, double tolerance = 2.0);
// Whether a marquee over `marquee` takes the item: anything it touches, except a box it lies
// wholly inside, which it takes only on reaching the box's edge. The Mac's
// GanttItem.isTouched(byMarquee:frame:).
bool touchedByMarquee(const GanttItem &it, const ChartMetrics &cm, const QRectF &marquee);
// The same, touching `it` or any other occurrence of it.
bool anyTouchedByMarquee(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm, const QRectF &marquee);
// How far outside a box's frame its selection and hover outlines sit, clear of its own
// outline. The Mac's boxSelectionInset.
double boxSelectionInset(const GanttItem &it);

QPolygonF dependencyPath(const ChartModel &m, const Dependency &d, const ChartMetrics &cm);
double distanceToPolyline(const QPolygonF &line, const QPointF &p);

} // namespace Geometry
