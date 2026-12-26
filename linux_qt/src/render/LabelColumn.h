#pragma once

#include "ChartMetrics.h"
#include "model/ChartModel.h"

#include <QFont>
#include <QList>
#include <QRectF>
#include <QStringList>
#include <QUuid>
#include <optional>

class QPainter;
class QPaintDevice;

// A table of names down the left of the page (the Mac's LabelColumnLayout; see
// "Label column" in docs/spec/presentation-output.md): each row's schedule
// items by name, indented by nesting, with the label details as columns of their own. It's a
// band of the page at its left edge, like the timeline and utilisation bands (the chart's days
// begin after it, see ChartMetrics::leadingWidth), laid out once here for the canvas and the
// renderer, so the two draw the same table.
namespace LabelColumn {

inline constexpr double kMaxNameWidth = 240;
inline constexpr double kMinNameWidth = 80;
inline constexpr double kIndent = 14;
inline constexpr double kPadding = 10;
// The page between the column and the chart's first day, so a milestone on that day (centred
// on it) isn't half hidden.
inline constexpr double kGap = 16;

struct Column {
    QString title;
    double width = 0;
    // Names read from the left; figures line up on the right.
    bool leading = false;
};

struct Row {
    int row = 0;
    QString name;
    int depth = 0;
    bool isSummary = false;
    QList<QUuid> itemIDs;
    // One per detail column, after the name.
    QStringList details;
};

struct Layout {
    QList<Column> columns;
    QList<Row> rows;
    double nameSize = 12;
    double detailSize = 11;
    std::optional<QString> fontFamily;

    double width() const;
    // Where each column starts, from the column's own left edge.
    QList<double> columnOffsets() const;
    // `row`'s name as it fits its column, ending in "…" when it doesn't.
    QString fittedName(const Row &row) const;
    // The row at chart row `row`, if it lists anything.
    const Row *rowAt(int row) const;

    QFont nameFont(bool semibold, const QPaintDevice *device = nullptr) const;
    QFont detailFont(bool semibold, const QPaintDevice *device = nullptr) const;
};

// The chart's column, or nothing when it isn't showing one.
std::optional<Layout> layout(const ChartModel &m, const ChartMetrics &cm);

// `text`'s width at `size` points, rounded up, in the theme's family.
double textWidth(const QString &text, double size, bool semibold, const std::optional<QString> &family);

// The grid's row lines as they run on through it.
QColor rowLineColor(const ChartTheme &theme);
inline constexpr int kEdgeAlpha = 46; // of the black hairline on its right edge

// Paints the column with its left edge at page x `left`, from the top of the date header to
// the foot of the rows: on the page's colour, headings on the header's background, the row
// lines running on through it, and a hairline on its right edge.
void paint(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const Layout &layout, double left);

} // namespace LabelColumn
