#include "ChartPicture.h"

#include "DeadlineMark.h"
#include "Geometry.h"
#include "LabelPlacement.h"
#include "TextRender.h"
#include "TitleBlock.h"
#include "model/Baseline.h"
#include "model/Operations.h"

#include <QFontMetricsF>
#include <algorithm>
#include <cmath>

namespace ChartPicture {

QString displayName(Format f)
{
    switch (f) {
    case Format::Pptx: return QStringLiteral("PowerPoint Slide");
    case Format::Svg: return QStringLiteral("SVG Image");
    case Format::Pdf: return QStringLiteral("PDF Document");
    case Format::Png: return QStringLiteral("PNG Image");
    }
    return {};
}

QString fileExtension(Format f)
{
    switch (f) {
    case Format::Pptx: return QStringLiteral("pptx");
    case Format::Svg: return QStringLiteral("svg");
    case Format::Pdf: return QStringLiteral("pdf");
    case Format::Png: return QStringLiteral("png");
    }
    return {};
}

QString menuTitle(Format f) { return QStringLiteral("%1 (.%2)…").arg(displayName(f), fileExtension(f)); }

QString fileFilter(Format f) { return QStringLiteral("%1 (*.%2)").arg(displayName(f), fileExtension(f)); }

QRectF framed(const QRectF &r, SlideFrame frame)
{
    const auto ratio = SlideFrames::aspectRatio(frame);
    if (!ratio || r.height() <= 0)
        return r;
    if (r.width() / r.height() < *ratio) {
        const double grow = (r.height() * *ratio - r.width()) / 2;
        return r.adjusted(-grow, 0, grow, 0);
    }
    const double grow = (r.width() / *ratio - r.height()) / 2;
    return r.adjusted(0, -grow, 0, grow);
}

QRectF drawnBounds(const ChartModel &m, const ChartMetrics &cm, const GanttItem &it)
{
    QRectF b = Geometry::bounds(it, cm);
    for (const Geometry::Occurrence &one : Geometry::laterOccurrences(m, it, cm))
        b = b.united(one.rect);
    // A schedule item's label outside its shape (beside, before, or above it) is part of what
    // it draws: for one above, the whole span it's centred in, as the Mac's crop takes it.
    if (const auto placed = LabelPlacement::place(m, it, cm); placed) {
        if (!placed->rect.isNull() && !placed->text.isEmpty())
            b = b.united(placed->rect);
    } else if (it.kind == ItemKind::TimeBar || it.kind == ItemKind::Separator || it.kind == ItemKind::Arrow) {
        const auto style = TextRender::labelStyle(it, m.theme, nullptr);
        const QRectF label = Geometry::labelRect(it, cm);
        const double w = QFontMetricsF(style.font).horizontalAdvance(it.name) + 4;
        if (!it.name.isEmpty())
            b = b.united(it.kind == ItemKind::TimeBar ? label : QRectF(label.topLeft(), QSizeF(std::min(w, label.width()), label.height())));
    }
    if (it.kind == ItemKind::TimeBar) // a lone time bar only needs a short stub
        b.setBottom(std::min(b.bottom(), std::max(cm.yForRow(it.row + 2), Geometry::labelRect(it, cm).bottom())));
    // A baseline can sit well to one side of its slipped item.
    if (m.showsBaseline && Baseline::variance(it))
        b = b.united(ChartRenderer::baselineMarkRect(it, cm));
    return b;
}

QRectF rect(const ChartModel &m, const ChartMetrics &cm, const QList<QUuid> &ids)
{
    return framed(contentRect(m, cm, ids), m.page.slideFrame);
}

QRectF contentRect(const ChartModel &m, const ChartMetrics &cm, const QList<QUuid> &ids)
{
    const QRectF full(QPointF(0, 0), cm.size());
    const QSet<QUuid> only(ids.begin(), ids.end());
    QRectF bounds;
    for (const GanttItem &it : m.items) {
        if ((!only.isEmpty() && !only.contains(it.id)) || cm.folding.isHidden(it.id))
            continue;
        const QRectF b = drawnBounds(m, cm, it);
        bounds = bounds.isNull() ? b : bounds.united(b);
    }
    for (const DeadlineMark &mark : DeadlineMark::marks(m, cm, only.isEmpty() ? nullptr : &only))
        bounds = bounds.united(mark.rect());
    const std::optional<TitleBlock::Layout> title = TitleBlock::layout(m);
    // The title block's text is anchored to the picture, so a narrow chart widens to hold it
    // rather than cutting its title short.
    auto widenForTitle = [&](QRectF r) {
        if (title) {
            const double minimum = std::ceil(title->minimumWidth());
            if (r.width() < minimum)
                r.setWidth(minimum);
        }
        return r;
    };
    if (bounds.isNull())
        return widenForTitle(full);
    QRectF r = bounds.adjusted(-kMargin, -kMargin, kMargin, kMargin);
    // Every band showing is carried at its full height over the same span of days: the
    // timeline and header above (which is why this runs from the top of the page), and the
    // utilisation graph and legend below, which cropping to the items would slice off.
    r = r.united(QRectF(r.left(), 0, r.width(), cm.gridTop()));
    if (cm.resourceGraphHeight > 0)
        r = r.united(QRectF(r.left(), cm.chartBottom(), r.width(), cm.resourceGraphHeight));
    if (cm.markerLegendHeight > 0)
        r = r.united(QRectF(r.left(), cm.markerLegendTop(), r.width(), cm.markerLegendHeight));
    // As is every row of every swimlane, whatever is on it.
    if (only.isEmpty() && !m.swimlanes.isEmpty())
        r = r.united(QRectF(QPointF(r.left(), cm.yForRow(m.swimlanes.first().row)),
                            QPointF(r.right(), cm.yForRow(m.swimlanes.last().end()) + 1)));
    // Whole units, so the SVG's declared size, the PDF's page, and the PNG's pixels all match
    // it exactly.
    r = QRectF(QPointF(std::floor(r.left()), std::floor(r.top())), QPointF(std::ceil(r.right()), std::ceil(r.bottom())));
    r = r.intersected(full);
    // The swimlanes' headings and the label column are bands at the page's left edge, so a
    // whole chart's picture reaches back to take them in, as it takes in the bands above and below. A selection is just its
    // items.
    if (only.isEmpty() && cm.leadingWidth > 0 && r.left() > 0)
        r.setLeft(0);
    return widenForTitle(r);
}

RenderOptions Picture::options() const
{
    RenderOptions opt;
    // Text anchored to the picture's sides keeps to the content, not the frame around it.
    opt.anchor = content;
    if (selection)
        opt.onlyItems = &only;
    return opt;
}

Picture make(const ChartModel &m, const QList<QUuid> &ids)
{
    Picture pic;
    pic.metrics = ChartMetrics::forModel(m);
    QList<QUuid> drawn;
    if (!ids.isEmpty()) {
        drawn = Ops::withDescendants(m, ids);
        pic.only = QSet<QUuid>(drawn.begin(), drawn.end());
        pic.selection = true;
    }
    pic.content = contentRect(m, pic.metrics, drawn);
    pic.rect = framed(pic.content, m.page.slideFrame);
    return pic;
}

} // namespace ChartPicture
