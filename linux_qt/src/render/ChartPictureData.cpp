// The picture drawn as a file's bytes, a thumbnail, or a printed page. Apart from where it is and
// what's in it (ChartPicture.cpp), which gantlett-mcp needs too, without Qt's SVG and PDF writers.
#include "ChartPicture.h"

#include "ClipboardExport.h"
#include "PptxChartRenderer.h"

#include <QBuffer>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace ChartPicture {

namespace {

// The largest PNG side, in pixels, before 2× is given up to keep the bitmap allocatable.
constexpr int kMaxPngSide = 16384;

} // namespace

QByteArray data(const ChartModel &m, const Picture &pic, Format f)
{
    const RenderOptions opt = pic.options();
    switch (f) {
    case Format::Pptx: return PptxChartRenderer::package(m, pic).data();
    case Format::Svg: return ClipboardExport::renderSvg(m, pic.metrics, pic.rect, opt);
    // A framed picture's PDF is on a slide's page, scaled to fit it, which is how an app that
    // sizes a pasted PDF by its page lands it exactly on the slide.
    case Format::Pdf: return ClipboardExport::renderPdf(m, pic.metrics, pic.rect, opt, SlideFrames::slideSize(m.page.slideFrame));
    case Format::Png: {
        const double longest = std::max(pic.rect.width(), pic.rect.height());
        const double scale = longest * 2 <= kMaxPngSide ? 2.0 : kMaxPngSide / longest;
        const QImage image = ClipboardExport::renderImage(m, pic.metrics, pic.rect, opt, scale);
        if (image.isNull())
            return {};
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer, "PNG"))
            return {};
        return bytes;
    }
    }
    return {};
}

QByteArray data(const ChartModel &m, Format f, const QList<QUuid> &ids) { return data(m, make(m, ids), f); }

QImage thumbnail(const ChartProject &project, const QSize &pixels)
{
    const ChartModel &m = project.activeChart();
    Picture pic;
    pic.metrics = ChartMetrics::forModel(m);
    // The content, not a slide frame's margins, which would waste the space.
    pic.content = contentRect(m, pic.metrics);
    pic.rect = pic.content;
    pic.rect.setHeight(std::min(pic.rect.height(), pic.rect.width()));
    pic.rect.setWidth(std::min(pic.rect.width(), pic.rect.height() * 2));
    if (pic.rect.isEmpty() || pixels.isEmpty())
        return {};
    const double scale = std::min(pixels.width() / pic.rect.width(), pixels.height() / pic.rect.height());
    return ClipboardExport::renderImage(m, pic.metrics, pic.rect, pic.options(), scale);
}

void paintFitted(QPainter &p, const ChartModel &m, const Picture &pic, const QRectF &target, double unitsToDevice)
{
    if (pic.rect.isEmpty())
        return;
    // A framed picture is fitted to the paper, as a slide is; otherwise it's only ever shrunk.
    const double fit = std::min(target.width() / pic.rect.width(), target.height() / pic.rect.height());
    const double scale = m.page.slideFrame != SlideFrame::None ? fit : std::min(unitsToDevice, fit);
    p.save();
    p.translate(target.topLeft());
    p.scale(scale, scale);
    p.translate(-pic.rect.topLeft());
    p.setClipRect(pic.rect);
    // Where a slide frame reaches past the page, what it adds is plain page.
    p.fillRect(pic.rect, m.theme.pageBackground.value_or(Qt::white));
    RenderOptions opt = pic.options();
    opt.clip = pic.rect;
    ChartRenderer::paint(p, m, pic.metrics, opt);
    p.restore();
}

} // namespace ChartPicture
