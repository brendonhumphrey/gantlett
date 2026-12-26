#pragma once

#include "ChartMetrics.h"

#include <QColor>
#include <QDate>
#include <QLineF>
#include <QRectF>
#include <QSet>
#include <QVector>

class QPainter;
namespace GitLab { struct Outline; }

struct RenderOptions {
    bool background = true;   // page fill, header, grid, weekend shading, today/end markers
    bool dependencies = true;
    const QSet<QUuid> *onlyItems = nullptr; // restrict to a subset (selection copy)
    const QSet<QUuid> *selected = nullptr;  // outlined on the timeline band (the canvas only)
    // Where GitLab has things, behind the items (the canvas only, while its lists are open).
    const QVector<GitLab::Outline> *outlines = nullptr;
    QRectF clip;              // page-space region that needs painting; null means all
    QDate today = QDate::currentDate();
    // The region the title block's text is anchored to: the picture's content, before any
    // slide frame (ChartPicture::contentRect), since a frame can reach far past the page and
    // text anchored to it would float away from the chart. Null means the whole chart's,
    // worked out when there's a title block to draw.
    QRectF anchor;
    // The swimlanes' headings and the label column, down the page's left edge, when the chart
    // has them and the whole chart is drawn. The canvas draws its own, over its overlays.
    bool leadingBands = true;
};

// Paints a chart in page coordinates. Used unchanged by the canvas, the SVG/PDF clipboard
// representations and printing, so what is copied or printed is what is on screen.
namespace ChartRenderer {

void paint(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const RenderOptions &opt = {});
void paintBackground(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const QRectF &clip, const QDate &today,
                     bool swimlanes = true);
// The grid, its shading, and the date header, laid out over `clip` (null for the whole page):
// what paintBackground paints and a PowerPoint slide is made from.
struct PageGrid {
    struct Line {
        QLineF line;
        QColor color;
        double width = 1;
    };
    struct Label {
        QRectF rect;
        QString text;
        QColor color;
        double size = 10;
        bool bold = false;
        Qt::Alignment align = Qt::AlignLeft | Qt::AlignVCenter;
    };
    QVector<QRectF> shading; // weekends and holidays
    QColor shade;
    QVector<Line> rows;
    QVector<Line> days;
    QRectF header;
    QColor headerFill;
    QVector<Line> headerRules; // the lines across it, its foot last
    QVector<Line> headerLines; // and those down it
    QVector<Label> labels;
    Line projectEnd;           // dashed
    std::optional<Line> today; // dotted
};
PageGrid pageGrid(const ChartModel &m, const ChartMetrics &cm, const QRectF &clip, const QDate &today);
// The date header's period names (its upper tier), each at page x with the width it's drawn
// in, between page x clipLeft and clipRight. A period too narrow for its name isn't named.
struct HeaderLabel {
    QString text;
    double x = 0;
    double width = 0;
    QDate start;
    QDate end; // the next period's start
};
QVector<HeaderLabel> headerPeriodLabels(const ChartModel &m, const ChartMetrics &cm, double clipLeft, double clipRight);
// `critical` draws the critical path's red halo behind a task or milestone.
void paintItem(QPainter &p, const ChartModel &m, const GanttItem &it, const ChartMetrics &cm, bool critical = false);
// A link's colour and width, in the theme's or as the critical path's.
struct LinkLook {
    QColor color;
    double width = 1;
};
void paintDependency(QPainter &p, const ChartModel &m, const Dependency &d, const ChartMetrics &cm,
                     const LinkLook &look);
LinkLook linkLook(const ChartTheme &theme, bool critical);
inline constexpr double kLinkHead = 7; // how long its arrowhead is
// A baseline mark's colour while its item isn't late.
QColor baselineColor();
// The counter after a bar's resource badges, and the rim round each of them.
inline const QColor kBadgeCounter{0x8E, 0x8E, 0x93};
inline const QColor kBadgeRim{255, 255, 255, 220};
inline constexpr double kBadgeText = 0.4; // of its diameter
// Where an item's baseline mark is drawn, or a null rect when it has no baseline.
QRectF baselineMarkRect(const GanttItem &it, const ChartMetrics &cm);
// Where a GitLab outline is drawn: its item's own shape at those dates, a little larger, so
// that it shows behind a bar covering it.
QRectF gitlabOutlineRect(const GitLab::Outline &outline, const GanttItem &it, const ChartMetrics &cm);
void paintArrowHead(QPainter &p, const QPointF &tip, const QPointF &from, double size, const QColor &color);

} // namespace ChartRenderer
