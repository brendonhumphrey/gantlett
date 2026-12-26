#pragma once

#include "ChartPicture.h"
#include "PptxPackage.h"

// The chart's picture as a PowerPoint slide made of PowerPoint's own shapes
// (docs/spec/powerpoint.md; the Mac's PPTXChartRenderer). It draws what ChartRenderer paints,
// from the same layouts, so the slide and the picture can't disagree about where anything goes;
// a change to what one draws is made in the other. What differs is how it's put together: a bar
// holds its label, a link is attached to its bars, and what belongs together is grouped.
namespace PptxChartRenderer {

// The slide of `m`: all of it, or the items given.
PptxPackage package(const ChartModel &m, const QList<QUuid> &ids = {});
PptxPackage package(const ChartModel &m, const ChartPicture::Picture &picture);

} // namespace PptxChartRenderer
