#pragma once

#include "ChartRenderer.h"

#include <QByteArray>
#include <QImage>
#include <QList>

class QMimeData;

// Vector representations of a chart (or a selection) for the clipboard: SVG under
// image/svg+xml, the same SVG wrapped as a LibreOffice drawing, and a PNG fallback. All are
// painted by ChartRenderer at the current on-screen zoom. renderPdf makes a true vector PDF,
// which only a Mac's clipboard offers, in place of the LibreOffice drawing.
//
// The LibreOffice drawing is what makes pasting into Impress or Draw work on Linux. There,
// Ctrl+V ignores image/svg+xml from another application, and takes application/pdf but inserts
// it at zero size. Worse, when a PDF is offered it takes that over anything else, so the
// clipboard carries none. What it does take is its own "Drawing Format", a flat OpenDocument
// file, so the SVG goes in one of those as a single picture frame and lands as a scalable
// graphic.
namespace ClipboardExport {

inline constexpr const char *kItemsMime = "application/x-gantlett-items";
inline constexpr const char *kLibreOfficeDrawingMime = "application/x-openoffice-drawing;windows_formatname=\"Drawing Format\"";

// The largest the pasted frame is made, in centimetres: inside a 16:9 slide, so the whole
// chart arrives in view. It's vector, so the person can enlarge it without loss.
inline constexpr double kPasteMaxWidthCm = 25.0;
inline constexpr double kPasteMaxHeightCm = 14.0;

// The longest side, in pixels, of the PNG fallback. A long plan's page is thousands of units
// across, and at double resolution its bitmap would run to hundreds of megabytes.
inline constexpr int kMaxBitmapSide = 8192;

QByteArray renderSvg(const ChartModel &m, const ChartMetrics &cm, const QRectF &region, const RenderOptions &opt);
// `pageSize` (points), when valid, is the page the region is scaled to fit, centred: a slide
// frame's slide. Otherwise the page is the region's own size.
QByteArray renderPdf(const ChartModel &m, const ChartMetrics &cm, const QRectF &region, const RenderOptions &opt,
                     const QSizeF &pageSize = {});
QImage renderImage(const ChartModel &m, const ChartMetrics &cm, const QRectF &region, const RenderOptions &opt,
                   double scale = 2.0);
// A flat OpenDocument drawing holding the SVG as one frame of the given size (page units at
// 96 per inch), shrunk to fit a slide.
QByteArray libreOfficeDrawing(const QByteArray &svg, const QSizeF &size);
// The fallback bitmap's resolution for a region: double, unless that makes it too large.
double bitmapScale(const QSizeF &size);

// Page-space region covering the given items, including labels drawn beside them.
QRectF itemsRegion(const ChartModel &m, const ChartMetrics &cm, const QList<QUuid> &ids);

// Whole chart: the picture (ChartPicture), background, every item and relationship.
QMimeData *chartMimeData(const ChartModel &m);
// Selection: the drawing of just those items plus the internal paste payload.
// `isCut` marks the objects as moved rather than copied, so a paste may keep what they
// stand for elsewhere.
QMimeData *selectionMimeData(const ChartModel &m, const QList<QUuid> &ids, bool isCut = false);

} // namespace ClipboardExport
