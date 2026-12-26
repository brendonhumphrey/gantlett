#pragma once

#include "ChartMetrics.h"

#include <QColor>
#include <QLineF>
#include <QPolygonF>
#include <QSet>
#include <QVector>
#include <optional>

class QPainter;

// One deadline as the page draws it: an upright line at the end of its day with a triangle at
// the top, and once missed a dashed line on to the item's end (the Mac's DeadlineMark). The
// renderer, the picture's crop, and label placement all take it from here.
struct DeadlineMark {
    QUuid id;
    double x = 0;
    double top = 0;
    double bottom = 0;
    bool isMissed = false;
    double endX = 0; // where the item ends, for a missed one's dashed line

    static constexpr double kTriangleWidth = 8;
    static constexpr double kTriangleHeight = 6;
    static constexpr double kLineWidth = 1.5;
    static constexpr double kHalo = 1; // the page's colour round the mark, on each side
    static constexpr double kDash = 3, kDashGap = 2;

    // The halo's extent, which the picture's crop takes in.
    QRectF rect() const;
    QPolygonF triangle() const;
    QLineF stem() const; // the upright, from the triangle's point
    // A missed deadline's line on to the item's end, if there's room for one.
    std::optional<QLineF> overrun() const;

    static QColor color(bool isMissed, const ChartTheme &theme);
    static QColor haloColor(const ChartTheme &theme);

    // Where an item's deadline is drawn across the page: the end of its day, or the page's
    // left edge for one before its first day.
    static std::optional<double> xFor(const GanttItem &it, const ChartMetrics &cm);

    // The marks for every deadline seen: all of those on items in view, and the missed ones
    // hidden in a collapsed summary, on its bar's row. `only` restricts them to a selection,
    // whose summaries still speak for what they hide.
    static QVector<DeadlineMark> marks(const ChartModel &m, const ChartMetrics &cm, const QSet<QUuid> *only = nullptr);

    static void paint(QPainter &p, const QVector<DeadlineMark> &marks, const ChartTheme &theme);
};
