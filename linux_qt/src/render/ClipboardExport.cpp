#include "ClipboardExport.h"

#include "ChartPicture.h"
#include "DeadlineMark.h"
#include "model/Operations.h"

#include <QBuffer>
#include <QJsonDocument>
#include <QMimeData>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSvgGenerator>
#include <algorithm>
#include <cmath>

namespace ClipboardExport {

namespace {

// Everything is painted in canvas units; exports use 96 "dpi" so text converts exactly as
// it does on screen.
constexpr int kSvgResolution = 96;

void paintRegion(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const QRectF &region, RenderOptions opt)
{
    p.translate(-region.topLeft());
    // Where a slide frame reaches past the page, what it adds is plain page.
    if (opt.background)
        p.fillRect(region, m.theme.pageBackground.value_or(Qt::white));
    opt.clip = region;
    ChartRenderer::paint(p, m, cm, opt);
}

} // namespace

QByteArray renderSvg(const ChartModel &m, const ChartMetrics &cm, const QRectF &region, const RenderOptions &opt)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QSvgGenerator gen;
    gen.setOutputDevice(&buffer);
    gen.setResolution(kSvgResolution);
    gen.setSize(QSize(int(std::ceil(region.width())), int(std::ceil(region.height()))));
    gen.setViewBox(QRectF(QPointF(0, 0), region.size()));
    gen.setTitle(QStringLiteral("Gantlett chart"));
    {
        QPainter p(&gen);
        paintRegion(p, m, cm, region, opt);
    }
    return bytes;
}

QByteArray renderPdf(const ChartModel &m, const ChartMetrics &cm, const QRectF &region, const RenderOptions &opt,
                     const QSizeF &pageSize)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QPdfWriter writer(&buffer);
    writer.setCreator(QStringLiteral("Gantlett"));
    writer.setResolution(72); // one canvas unit == one PDF point
    const QSizeF page = pageSize.isValid() ? pageSize : region.size();
    writer.setPageSize(QPageSize(page, QPageSize::Point, QString(), QPageSize::ExactMatch));
    writer.setPageMargins(QMarginsF(0, 0, 0, 0));
    {
        QPainter p(&writer);
        if (pageSize.isValid() && !region.isEmpty()) {
            // Scaled uniformly to fit the page, centred on it.
            const double scale = std::min(page.width() / region.width(), page.height() / region.height());
            p.translate((page.width() - region.width() * scale) / 2, (page.height() - region.height() * scale) / 2);
            p.scale(scale, scale);
            p.setClipRect(QRectF(QPointF(0, 0), region.size()));
        }
        paintRegion(p, m, cm, region, opt);
    }
    return bytes;
}

QImage renderImage(const ChartModel &m, const ChartMetrics &cm, const QRectF &region, const RenderOptions &opt,
                   double scale)
{
    QImage img(QSize(int(std::ceil(region.width() * scale)), int(std::ceil(region.height() * scale))),
               QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(scale);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::TextAntialiasing);
    paintRegion(p, m, cm, region, opt);
    return img;
}

QByteArray libreOfficeDrawing(const QByteArray &svg, const QSizeF &size)
{
    constexpr double cmPerUnit = 2.54 / kSvgResolution;
    double width = size.width() * cmPerUnit, height = size.height() * cmPerUnit;
    const double fit = std::min({1.0, kPasteMaxWidthCm / width, kPasteMaxHeightCm / height});
    width *= fit;
    height *= fit;
    // What LibreOffice itself puts on the clipboard for a copied picture, reduced to the
    // frame and its image.
    QByteArray doc = QByteArrayLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<office:document xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
        "xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\" "
        "xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\" "
        "office:version=\"1.3\" office:mimetype=\"application/vnd.oasis.opendocument.graphics\">"
        "<office:body><office:drawing><draw:page draw:name=\"page1\">");
    doc += QStringLiteral("<draw:frame draw:name=\"Gantlett chart\" svg:width=\"%1cm\" svg:height=\"%2cm\" "
                          "svg:x=\"0cm\" svg:y=\"0cm\">")
               .arg(width, 0, 'f', 3)
               .arg(height, 0, 'f', 3)
               .toUtf8();
    doc += "<draw:image draw:mime-type=\"image/svg+xml\"><office:binary-data>" + svg.toBase64()
         + "</office:binary-data></draw:image></draw:frame></draw:page></office:drawing></office:body></office:document>";
    return doc;
}

double bitmapScale(const QSizeF &size)
{
    const double longest = std::max(size.width(), size.height());
    return longest <= 0 ? 2.0 : std::min(2.0, kMaxBitmapSide / longest);
}

QRectF itemsRegion(const ChartModel &m, const ChartMetrics &cm, const QList<QUuid> &ids)
{
    QRectF r;
    for (const QUuid &id : ids) {
        const GanttItem *it = m.find(id);
        if (!it || cm.folding.isHidden(id))
            continue;
        const QRectF b = ChartPicture::drawnBounds(m, cm, *it);
        r = r.isNull() ? b : r.united(b);
    }
    const QSet<QUuid> only(ids.begin(), ids.end());
    for (const DeadlineMark &mark : DeadlineMark::marks(m, cm, &only))
        r = r.united(mark.rect());
    return r.adjusted(-6, -6, 6, 6);
}

namespace {

void fillVector(QMimeData *mime, const ChartModel &m, const ChartMetrics &cm, const QRectF &region, const RenderOptions &opt)
{
#ifdef Q_OS_MACOS
    // What a Mac's applications take, best first: Keynote, PowerPoint, and LibreOffice there
    // all paste the PDF as a drawing.
    mime->setData(QStringLiteral("application/pdf"), renderPdf(m, cm, region, opt));
    mime->setData(QStringLiteral("image/svg+xml"), renderSvg(m, cm, region, opt));
#else
    const QByteArray svg = renderSvg(m, cm, region, opt);
    mime->setData(QString::fromLatin1(kLibreOfficeDrawingMime), libreOfficeDrawing(svg, region.size()));
    mime->setData(QStringLiteral("image/svg+xml"), svg);
    // No application/pdf: LibreOffice ranks it above its own drawing format and then inserts
    // it at zero size, so offering it is what broke pasting there.
#endif
    mime->setImageData(renderImage(m, cm, region, opt, bitmapScale(region.size())));
}

} // namespace

QMimeData *chartMimeData(const ChartModel &m)
{
    // The picture Print and File ▸ Export share, so a paste, a print, and a saved file agree.
    const ChartPicture::Picture pic = ChartPicture::make(m);
    auto *mime = new QMimeData;
    fillVector(mime, m, pic.metrics, pic.rect, pic.options());
    return mime;
}

QMimeData *selectionMimeData(const ChartModel &m, const QList<QUuid> &ids, bool isCut)
{
    const ChartMetrics cm = ChartMetrics::forModel(m);
    const QList<QUuid> all = Ops::withDescendants(m, ids);
    const QSet<QUuid> set(all.begin(), all.end());
    RenderOptions opt;
    opt.background = false;
    opt.onlyItems = &set;
    auto *mime = new QMimeData;
    fillVector(mime, m, cm, itemsRegion(m, cm, all), opt);
    QJsonObject payload = Ops::copySubset(m, ids);
    if (isCut)
        payload[QStringLiteral("cut")] = true;
    mime->setData(QString::fromLatin1(kItemsMime), QJsonDocument(payload).toJson(QJsonDocument::Compact));
    return mime;
}

} // namespace ClipboardExport
