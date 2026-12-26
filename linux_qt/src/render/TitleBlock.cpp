#include "TitleBlock.h"

#include "TextRender.h"

#include <QFontMetricsF>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace TitleBlock {

namespace {

QFont makeFont(const std::optional<QString> &family, double size, bool semibold, const QPaintDevice *device)
{
    QFont f(family.value_or(TextRender::defaultFamily()));
    TextRender::setPixelSizeF(f, size, device);
    f.setWeight(semibold ? QFont::DemiBold : QFont::Normal);
    return f;
}

} // namespace

double Layout::titleLineHeight() const { return std::ceil(titleSize * 1.25); }
double Layout::detailLineHeight() const { return std::ceil(detailSize * 1.3); }

double Layout::height() const
{
    return kTopPadding + titleLineHeight() + (subtitle.isEmpty() ? 0 : kGap + detailLineHeight()) + kBottomPadding;
}

QFont Layout::titleFont(const QPaintDevice *device) const { return makeFont(fontFamily, titleSize, true, device); }
QFont Layout::detailFont(const QPaintDevice *device) const { return makeFont(fontFamily, detailSize, false, device); }

double Layout::minimumWidth() const
{
    const double titleWidth = QFontMetricsF(titleFont()).horizontalAdvance(title);
    const double subtitleWidth = subtitle.isEmpty() ? 0 : QFontMetricsF(detailFont()).horizontalAdvance(subtitle);
    const double dateWidth = date.isEmpty() ? 0 : QFontMetricsF(detailFont()).horizontalAdvance(date) + 24;
    return std::max(titleWidth + dateWidth, subtitleWidth) + kInset * 2;
}

std::optional<Layout> layout(const ChartModel &m, const QDate &today)
{
    if (!m.page.showsTitleBlock)
        return std::nullopt;
    Layout l;
    l.title = m.resolvedPageTitle();
    l.subtitle = m.page.subtitle.trimmed();
    l.date = m.pageTitleDate(today);
    // Twice the theme's base label size for the title.
    l.titleSize = std::round(26 * m.theme.textScale);
    l.detailSize = std::round(13 * m.theme.textScale);
    l.fontFamily = m.theme.fontFamily;
    return l;
}

double height(const ChartModel &m)
{
    const auto l = layout(m);
    return l ? l->height() : 0;
}

void paint(QPainter &p, const ChartModel &m, double pageWidth, const QRectF &anchor, const QRectF &region, const QDate &today)
{
    const auto l = layout(m, today);
    if (!l)
        return;
    p.save();
    // On the page's own colour, so the grid's lines and the today line don't run through it,
    // out as far as the region drawn reaches past the page (a slide frame adds page either side).
    const double x0 = region.isNull() ? 0 : std::min(0.0, region.left());
    const double x1 = region.isNull() ? pageWidth : std::max(pageWidth, region.right());
    p.fillRect(QRectF(x0, 0, x1 - x0, l->height()), m.theme.pageBackground.value_or(Qt::white));

    const QColor ink = Themes::pageInk(m.theme);
    const QColor subtle = Themes::pageSecondary(m.theme);
    const double left = textLeft(anchor), right = textRight(anchor);
    constexpr double kWide = 100000;
    p.setRenderHint(QPainter::TextAntialiasing, true);

    p.setFont(l->titleFont(p.device()));
    p.setPen(ink);
    const double titleLine = l->titleLineHeight();
    p.drawText(QRectF(left, l->titleY() - titleLine / 2, kWide, titleLine), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
               l->title);

    p.setFont(l->detailFont(p.device()));
    p.setPen(subtle);
    const double detailLine = l->detailLineHeight();
    if (!l->subtitle.isEmpty())
        p.drawText(QRectF(left, l->subtitleY() - detailLine / 2, kWide, detailLine),
                   Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, l->subtitle);
    if (!l->date.isEmpty())
        p.drawText(QRectF(right - kWide, l->dateY() - detailLine / 2, kWide, detailLine),
                   Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine, l->date);
    p.restore();
}

} // namespace TitleBlock
