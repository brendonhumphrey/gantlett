#pragma once

#include "ChartMetrics.h"
#include "model/Markers.h"

#include <QPainterPath>
#include <QFont>
#include <QPolygonF>
#include <QRectF>
#include <optional>
#include <QVector>

class QPainter;
class QPaintDevice;

// Markers on the page: where an item's chips go, how a chip and its glyph are drawn, and
// the legend band at the foot of the page. The Mac's MarkerChipLayout, MarkerChipStyle,
// MarkerGlyphGeometry, and MarkerLegendLayout, with the same numbers, so both platforms
// draw the same thing.
namespace MarkerRender {

// How an item's chips sit: inside a task's bar at its leading end (mirroring the resource
// badges at its trailing end), or just after a milestone's or summary's shape, whose label
// then moves along to make room. Past three they collapse into a "+N" counter, and a bar
// too small to read them shows none.
struct ChipLayout {
    static constexpr int kMaxVisible = 3;
    static constexpr double kSpacing = 2;
    static constexpr double kInset = 4;
    static constexpr double kMinimumSize = 9;

    double size = 0;
    QVector<AppliedMarker> shown;
    int overflow = 0;
    double stripWidth = 0; // inside a task's leading end, or after a milestone's or summary's shape
    bool inside = false;

    bool isEmpty() const { return shown.isEmpty() && overflow == 0; }
    int slotCount() const { return int(shown.size()) + (overflow > 0 ? 1 : 0); }
    QString overflowLabel() const;
    // Each slot's square for an item drawn in `frame`: the chips, then the counter.
    QVector<QRectF> slotRects(const QRectF &frame) const;
};
ChipLayout chipLayout(const QVector<AppliedMarker> &markers, ItemKind kind, const QSizeF &barSize);

// A glyph's filled and stroked shapes, from its 16-point drawing, placed in `rect`.
struct GlyphPaths {
    QPainterPath fill;
    QPainterPath stroke;
    double strokeWidth = 0;
};
GlyphPaths glyphPaths(MarkerGlyph glyph, const QRectF &rect);

// How a chip is drawn: its colour over a white tile, and what's on it.
struct ChipLook {
    double radius = 0;
    double fillOpacity = 1;
    QColor glyphInk;
    QRectF glyphRect;
    QPolygonF sparkle; // when the assistant set it
};
ChipLook chipLook(const AppliedMarker &marker, const QRectF &chip);
double chipRadius(double size);
inline const QColor kSparkle = QColor::fromRgbF(1, 0.77, 0);
// The "+N" counter's tile and ink, and its text's size as a share of the tile's.
inline const QColor kCounterFill{255, 255, 255, 230};
inline const QColor kCounterInk{90, 90, 90};
inline constexpr double kCounterText = 0.55;

// One chip: a white tile under the marker's colour, filled more strongly the higher a
// level marker's level, its glyph white on a strong fill and coloured on a light one, and a
// sparkle when the assistant set it.
void paintChip(QPainter &p, const AppliedMarker &marker, const QRectF &chip);
void paintChips(QPainter &p, const ChipLayout &layout, const QRectF &frame);

// The legend band: one line per marker in use, its chip, name, levels, and meaning.
constexpr double kLegendTitleHeight = 24;
constexpr double kLegendLineHeight = 20;
constexpr double kLegendBottomPadding = 8;
constexpr double kLegendChipSize = 14;
double legendHeight(const ChartModel &m);
constexpr double kLegendFontSize = 11;
inline const QColor kLegendEdge{128, 128, 128, 90};
struct LegendLayout {
    struct Text {
        QPointF at; // its left end, on its middle
        QString text;
        bool bold = false;
    };
    struct Swatch {
        QRectF rect;
        QColor color;
        QString label;
    };
    struct Chip {
        QRectF rect;
        AppliedMarker marker;
    };
    QRectF band;
    QColor ink;
    QVector<Text> texts;
    QVector<Swatch> swatches; // the colour rule's
    QVector<Chip> chips;
};
// Nothing without a legend. Measured in `font` on `device`, as it's to be painted.
std::optional<LegendLayout> legendLayout(const ChartModel &m, const ChartMetrics &cm, const QFont &font,
                                         const QPaintDevice *device = nullptr);
void paintLegend(QPainter &p, const ChartModel &m, const ChartMetrics &cm);
// A line's text: "Risk (Low · Medium · High) — what it means".
QString legendText(const MarkerDefinition &d);

} // namespace MarkerRender
