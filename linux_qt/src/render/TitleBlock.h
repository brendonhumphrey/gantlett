#pragma once

#include "model/ChartModel.h"

#include <QFont>
#include <QRectF>
#include <optional>

class QPainter;
class QPaintDevice;

// The title block across the very top of the page, above the timeline (the Mac's
// TitleBlockLayout and TitleBlockLayer): the chart's title, a subtitle beneath it, and a
// date at the trailing end. The band spans the page's width, but its text is anchored to
// the picture's content (ChartPicture::contentRect, before any slide frame), so it starts
// where a copied or printed chart's content starts rather than at day zero, and the canvas
// shows it where it will land. Not the framed rect: a frame can reach far past the page, and
// text anchored to it would float away from the chart.
namespace TitleBlock {

struct Layout {
    static constexpr double kInset = 16;
    static constexpr double kTopPadding = 14;
    static constexpr double kBottomPadding = 12;
    static constexpr double kGap = 4;

    QString title;
    QString subtitle; // empty: left out
    QString date;     // empty: none
    double titleSize = 26;
    double detailSize = 13;
    std::optional<QString> fontFamily;

    double height() const;
    double titleLineHeight() const;
    double detailLineHeight() const;
    // Vertical centres of the title and subtitle lines; the date sits on the title's.
    double titleY() const { return kTopPadding + titleLineHeight() / 2; }
    double subtitleY() const { return kTopPadding + titleLineHeight() + kGap + detailLineHeight() / 2; }
    double dateY() const { return titleY(); }
    // The narrowest span of page that holds the block's text without the date running into
    // the title.
    double minimumWidth() const;

    QFont titleFont(const QPaintDevice *device = nullptr) const;
    QFont detailFont(const QPaintDevice *device = nullptr) const;
};

// The chart's block, or nothing while it's hidden.
std::optional<Layout> layout(const ChartModel &m, const QDate &today = QDate::currentDate());
// The band's height, or 0 with no block.
double height(const ChartModel &m);

// Paints the band at the top of the page, `pageWidth` wide (and out over any part of
// `region`, the area being drawn, past the page's edges) in the page's colour, with its text
// anchored to `anchor`'s left and right. The text's own geometry is `textLeft`/`textRight`.
void paint(QPainter &p, const ChartModel &m, double pageWidth, const QRectF &anchor, const QRectF &region,
           const QDate &today);
// Where the title starts and the date ends, for text anchored to `anchor`.
inline double textLeft(const QRectF &anchor) { return anchor.left() + Layout::kInset; }
inline double textRight(const QRectF &anchor) { return anchor.right() - Layout::kInset; }

} // namespace TitleBlock
