#include "ChartMetrics.h"
#include "Anchors.h"

#include "LabelColumn.h"
#include "LabelPlacement.h"
#include "MarkerRender.h"
#include "SwimlaneLayout.h"

#include "Timeline.h"
#include "TitleBlock.h"
#include "model/Deadlines.h"

#include <algorithm>
#include <cmath>

ChartMetrics ChartMetrics::forModel(const ChartModel &m)
{
    ChartMetrics c;
    c.dayWidth = kBaseDayWidth * std::clamp(m.zoom, kMinZoom, kMaxZoom);
    c.rowHeight = std::max(kMinRowHeight, kBaseRowHeight * std::clamp(m.rowScale, kMinRowScale, kMaxRowScale));

    QDate first = m.projectStart;
    QDate last = m.projectEnd;
    int maxRow = 0;
    for (const GanttItem &it : m.items) {
        if (it.start < first)
            first = it.start;
        QDate end = m.seriesFinish(it);
        if (Kinds::hasPointWidth(it.kind))
            end = TimeScale::shifted(it.start, int(std::ceil(it.widthPoints / c.dayWidth)), m.page.hidesWeekends);
        if (end > last)
            last = end;
        // A deadline's mark stands at the end of its day.
        if (it.deadline && Deadlines::canHave(it.kind))
            last = std::max(last, it.deadline->addDays(1));
        maxRow = std::max(maxRow, it.row + int(std::ceil(it.heightRows * GanttItem::baseHeightFactor(it.kind))));
    }
    // The last swimlane shows whole, with a row's room beneath to drop something on.
    const int laneRows = m.swimlanes.isEmpty() ? 0 : m.swimlanes.last().end() + 1;
    c.origin = first;
    c.hidesWeekends = m.page.hidesWeekends;
    c.dayCount = std::max(kMinDays, int(c.origin.daysTo(last)) + kTrailingDays);
    c.folding = Folding::compute(m);
    // A page with rows folded away is that much shorter, down to a new chart's own height.
    c.rowCount = std::max({m.rowCount, std::min(m.rowCount, ChartModel::kStartingRowCount) + int(c.folding.rows.size()), maxRow + kSpareRows, laneRows});
    c.resourceGraphHeight = m.showsResourceGraph ? kResourceGraphHeight : 0;
    c.barHeight = m.theme.barHeight;
    c.titleBlockHeight = TitleBlock::height(m);
    c.timelineHeight = m.showsTimeline ? Timeline::Layout(m, c.origin, c.dayWidth).height() : 0;
    c.markerLegendHeight = MarkerRender::legendHeight(m);
    // The swimlanes' headings and the label column are bands at the page's left edge and the
    // chart's days begin after them. Neither's layout depends on where days sit, so the metrics
    // without them can lay them out.
    if (const auto lanes = SwimlaneLayout::layout(m, c))
        c.swimlaneWidth = lanes->width;
    const auto column = LabelColumn::layout(m, c);
    if (const double bands = c.swimlaneWidth + (column ? column->width() : 0); bands > 0)
        c.leadingWidth = bands + LabelColumn::kGap;
    Anchors::resolve(c, m);
    c.timeBarLabels = LabelPlacement::timeBarLabels(m, c);
    return c;
}

QDate ChartMetrics::dateAt(double x) const
{
    return QDate::fromJulianDay(qint64(std::floor(TimeScale::dayAtColumn(std::floor(columnAt(x)), hidesWeekends))));
}

Resolution ChartMetrics::resolution() const
{
    if (dayWidth >= 12)
        return Resolution::Day;
    if (dayWidth >= 2.5)
        return Resolution::Week;
    if (dayWidth >= 1.0)
        return Resolution::Month;
    if (dayWidth >= 0.3)
        return Resolution::Quarter;
    return Resolution::Year;
}
