#pragma once

#include "ChartMetrics.h"
#include "model/ChartCommand.h"

#include <QColor>
#include <QFont>
#include <QRectF>
#include <QStringList>
#include <QVector>
#include <optional>

class QPainter;
class QPaintDevice;

// The swimlanes as drawn (docs/spec/swimlanes.md): each one's band across the page and its
// heading at the left edge. Laid out once here, for the renderer and the canvas's clicks.
namespace SwimlaneLayout {

inline constexpr double kMinWidth = 72;
inline constexpr double kMaxWidth = 160;
inline constexpr double kPadding = 8;
// How strongly one's colour shows over its rows, and along its edges.
inline constexpr double kTint = 0.07;
inline constexpr double kEdge = 0.55;

struct Block {
    QUuid id;
    QString name;
    QStringList lines; // the name as it fits, a line each
    QRectF rect;       // the heading; the band is these rows across the whole page
    QColor color;
    QColor label;
};

struct Layout {
    double width = 0;
    QVector<Block> blocks;
    double fontSize = 12;
    std::optional<QString> fontFamily;

    double lineHeight() const;
    // The middle of line `index` of a block's name.
    QPointF lineCentre(int index, const Block &block) const;
    QFont font(const QPaintDevice *device = nullptr) const;
    const Block *find(const QUuid &id) const;
    // The heading at a point on the page, or the one whose bottom edge is there (its strip
    // reaches 4 points either side, over the heading beneath too); null for neither.
    const Block *headingAt(const QPointF &page) const;
    const Block *edgeAt(const QPointF &page) const;
};

// Nothing when no swimlane shows: there are none, or all their rows are folded.
std::optional<Layout> layout(const ChartModel &m, const ChartMetrics &cm);

// `name` over at most `count` lines, a word too long for one broken across them, and ending in
// "…" when there's more.
QStringList wrap(const QString &name, double size, double width, int count, const std::optional<QString> &family = {});

// The tint over their rows between page x `left` and `right`, which goes beneath the grid's
// lines, and the line along each one's top and bottom, which goes over the row lines there.
void paintTint(QPainter &p, const Layout &layout, double left, double right);
void paintEdges(QPainter &p, const Layout &layout, double left, double right);
void paintHeadings(QPainter &p, const Layout &layout);

// What of a heading is being dragged.
enum class Grab { Heading, Edge };
// What a drag of one's heading or bottom edge by `distance` down the page does, or nothing when
// it hasn't gone far enough to do anything. It changes places with one it has been dragged past
// the middle of.
std::optional<ChartCommand> drag(const ChartModel &m, const ChartMetrics &cm, const QUuid &id, Grab grab, double distance);

} // namespace SwimlaneLayout
