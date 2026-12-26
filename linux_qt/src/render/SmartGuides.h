#pragma once

#include <QRectF>
#include <QSizeF>
#include <QVector>

// Keynote's smart guides, on a grid (the Mac's SmartGuides). While objects are dragged, their
// bounding box snaps to where one of its edges or its centre lines up with an edge or centre of
// an object that isn't moving, and a line is drawn along each alignment. A move always lands on
// whole days and rows, so a snap only ever picks a different grid step: one whose landing
// position really aligns, within kThreshold points of the pointer, so a guide never promises an
// alignment the drop can't deliver. Both platforms' tests pin the same cases.
namespace SmartGuides {

// How close, in points, an alignment has to be to pull the drag to it, and how close two
// positions have to be to count as lined up.
constexpr double kThreshold = 6;
constexpr double kTolerance = 0.5;

// A line to draw: vertical at `position` (an x) from `from` to `to` down the page, or
// horizontal at `position` (a y) across it.
struct Line {
    bool vertical = true;
    double position = 0, from = 0, to = 0;
    bool operator==(const Line &) const = default;
};

struct Steps {
    int days = 0, rows = 0;
};

// The whole days and rows to land a move on. `moving` is the moving objects' bounding box
// before the move, `raw` how far the pointer has gone, `step` a day's width and a row's height.
// `xTargets` are the still objects to line up with across (not separators, which span the
// page), `yTargets` those to line up with down (not time bars). A locked axis (a moving
// separator can't change day, a time bar can't change row) stays put.
Steps snap(const QRectF &moving, const QSizeF &raw, const QSizeF &step, const QVector<QRectF> &xTargets,
           const QVector<QRectF> &yTargets, bool lockX = false, bool lockY = false);

// The guides for a box that has landed at `moving`: a line at each of its edges and its centre
// that lines up with a still object's, spanning the box and every object it lines up with there.
QVector<Line> lines(const QRectF &moving, double rowHeight, const QVector<QRectF> &xTargets,
                    const QVector<QRectF> &yTargets);

// Resizing (v0.64): the whole steps to move one edge by, `edge` being its position before the
// drag. It snaps to a target's edge or centre as a move's box does, across (x, against
// `targets`' left, centre, and right) or down (y, against their top, centre, and bottom, and
// only targets taller than a row, as for moves).
int snapEdge(double edge, double raw, double step, const QVector<QRectF> &targets, bool across, double rowHeight);

// The guide through an edge that has landed at `edge` of the resized `moving` box, when it
// lines up with a target's feature: spanning the box and every target it lines up with.
QVector<Line> edgeLines(double edge, bool across, const QRectF &moving, const QVector<QRectF> &targets, double rowHeight);

} // namespace SmartGuides
