#pragma once

#include "ChartMetrics.h"
#include "model/ResourceUtilization.h"

#include <QColor>
#include <QFont>
#include <QLineF>
#include <QRectF>

class QPainter;
class QPaintDevice;

// The resource utilisation band: a stacked bar per day, one band per resource in the
// chart's resource order and badge colours, against a dashed step line for what those
// resources could deliver that day (dropping to zero across every day nobody works). An
// over-allocated resource gets a red hatch over its *own* band, not over the top of the
// stack, which would blame whoever happened to be stacked last. It sits below the last
// row inside the page, sharing the chart's time axis, so it's copied and printed too.
namespace ResourceGraph {

// Where everything in the band sits, shared by drawing and anything that measures it.
struct Geometry {
    static constexpr double kTitleHeight = 18;
    static constexpr double kTopInset = 10;
    static constexpr double kBottomInset = 5;
    static constexpr double kLabelFontSize = 8.5;
    static constexpr double kAxisLabelPadding = 2;
    // Below this column width the gaps between bars stop reading, so bars draw flush.
    static constexpr double kMinimumColumnWidthForGap = 6;

    QRectF band;
    QRectF plot;
    double axisMaximum = 0;
    double gridStep = 0;

    Geometry(const ChartMetrics &cm, const ResourceUtilization &u);
    double y(double value) const;
    QVector<double> gridValues() const;
    QRectF columnRect(int day, const ChartMetrics &cm) const;
    QRectF segmentRect(int day, double lower, double upper, const ChartMetrics &cm) const;
};

// The band's colours, from the theme where it has them.
struct Look {
    QColor grid;
    double strength = 1;
    QColor ink;
    QColor panel; // behind the axis's figures
    explicit Look(const ChartTheme &theme);
    QColor line(double opacity) const;
};
inline constexpr double kEmptyOpacity = 0.6;  // of the words when nobody is allocated
inline constexpr double kBarOpacity = 0.85;
inline const QColor kCapacity = QColor::fromRgbF(1.0, 0.584, 0.0, 0.8);          // SwiftUI orange
inline const QColor kOverAllocation = QColor::fromRgbF(1.0, 0.231, 0.188);       // SwiftUI red
inline const QColor kOverAllocationMark = QColor::fromRgbF(1.0, 0.231, 0.188, 0.9);

QFont labelFont(const QFont &base, bool semibold, const QPaintDevice *device = nullptr);

// The strip across the band's top: its title, the busiest day, and whose colour is whose, less
// whoever doesn't fit. With nobody allocated, just the title and words saying so.
struct Strip {
    struct Text {
        QPointF at; // its left end, on its middle
        QString text;
        bool semibold = false;
        QColor color;
    };
    struct Chip {
        QRectF rect;
        QColor color;
        QString name;
    };
    QVector<Text> texts;
    QVector<Chip> chips;
};
Strip strip(const Geometry &g, const ResourceUtilization &u, const Look &look, const QFont &base,
            const QPaintDevice *device = nullptr);

// 45° segments pre-clipped to `rect`, bottom-left to top-right.
QVector<QLineF> hatchLines(const QRectF &rect, double spacing = 4);
// What can be delivered on each day showing, as a level line across it.
QVector<QLineF> capacityLevels(const Geometry &g, const ResourceUtilization &u, const ChartMetrics &cm);
// The axis's figures, each on a small panel.
struct AxisLabel {
    QRectF panel;
    QString text;
};
QVector<AxisLabel> axisLabels(const Geometry &g, const ResourceUtilization &u, const QFont &font);

void paint(QPainter &p, const ChartModel &m, const ChartMetrics &cm);

} // namespace ResourceGraph
