#pragma once

#include "ChartRenderer.h"
#include "model/ChartProject.h"

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QSet>
#include <QString>
#include <QUuid>

class QPainter;

// The picture of a chart: what Copy Chart puts on the clipboard, Print puts on paper, and
// File ▸ Export saves as SVG, PDF, or PNG (the Mac's ChartPicture). All three draw it from
// here, so what is pasted, printed, and saved can't disagree (see docs/spec/presentation-output.md).
//
// It is the page cropped to what's on it: every item drawn (with its side label, callout
// tail, and baseline mark), widened to the full height of each band that's showing, plus a
// margin of page. The empty days and rows the canvas pads itself out with aren't part of it.
namespace ChartPicture {

// The margin of page left around the items.
inline constexpr double kMargin = 30;

enum class Format { Pptx, Svg, Pdf, Png };
inline constexpr Format kFormats[] = {Format::Pptx, Format::Svg, Format::Pdf, Format::Png};

// Pptx is a PowerPoint slide of shapes that can be edited, rather than one picture.
QString displayName(Format f);  // "SVG Image"
QString fileExtension(Format f); // "svg"
QString menuTitle(Format f);     // "SVG Image (.svg)…"
QString fileFilter(Format f);    // for a save dialog

// Everything one item draws, in page space: its frame (rotated, with a callout's tail), the
// label drawn beside a milestone, summary, time bar, separator, or arrow, and its baseline
// mark while baselines show.
QRectF drawnBounds(const ChartModel &m, const ChartMetrics &cm, const GanttItem &it);
// The region of page the picture shows: every item when `ids` is empty, or just those
// items, grown to the chart's slide frame when it has one. It can reach past the page's own
// edges, where a frame (or a title wider than the chart) adds plain page around the content.
// An empty chart's picture is the whole page.
QRectF rect(const ChartModel &m, const ChartMetrics &cm, const QList<QUuid> &ids = {});
// The picture before any slide frame: the items, their margin, and every band showing, wide
// enough for the title block's text.
QRectF contentRect(const ChartModel &m, const ChartMetrics &cm, const QList<QUuid> &ids = {});
// `r` grown to `frame`'s shape by adding page on its short side, the content centred.
QRectF framed(const QRectF &r, SlideFrame frame);

// Everything needed to draw one picture. `ids` empty means the whole chart; a selection
// takes its summaries' children along, as copying it does.
struct Picture {
    ChartMetrics metrics;
    QRectF rect;    // what's drawn: the content grown to the slide frame, if any
    QRectF content; // the content alone, which the title block's text is anchored to
    QSet<QUuid> only;
    bool selection = false;

    RenderOptions options() const;
};
Picture make(const ChartModel &m, const QList<QUuid> &ids = {});

// The picture as a file's bytes. SVG and PDF are vectors at one canvas unit per point (a
// framed chart's PDF on a slide's page, scaled to fit it); PNG is drawn at twice that. Empty
// if the PNG couldn't be made.
QByteArray data(const ChartModel &m, Format f, const QList<QUuid> &ids = {});
QByteArray data(const ChartModel &m, const Picture &picture, Format f);

// The document's thumbnail, at `pixels` or fewer either way: its front tab from the top left,
// cropped to a square at the tallest and two to one at the widest, so a long plan stays
// legible. The Mac's ChartPreview.thumbnailDocument, which draws Finder's icons.
QImage thumbnail(const ChartProject &project, const QSize &pixels);

// Draws the picture into `target` (device coordinates, e.g. a printer's paint rect), scaled
// down to fit when it's larger, never up past `unitsToDevice` (device pixels per point).
void paintFitted(QPainter &p, const ChartModel &m, const Picture &picture, const QRectF &target, double unitsToDevice);

} // namespace ChartPicture
