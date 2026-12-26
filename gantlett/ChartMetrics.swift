import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// Converts between model coordinates (days, rows) and canvas points.
struct ChartMetrics {
    /// `dayWidth` at `zoom == 1`. Shared so a text box's fallback width
    /// (`GanttItem.durationDays` converted to points — see its doc
    /// comment) uses the exact same day-to-point scale `compute` does,
    /// rather than a second literal that could quietly drift out of sync.
    static let referenceDayWidth: CGFloat = 36

    /// Height of the resource utilisation band below the chart's rows —
    /// a fixed size, like `headerHeight`, rather than something that
    /// scales with `rowScale`: it holds a plot, not a lane of objects,
    /// so it needs the same room whatever the rows are doing.
    static let resourceGraphBandHeight: CGFloat = 136

    var dayWidth: CGFloat
    var rowHeight: CGFloat
    var headerHeight: CGFloat = 32
    var dayCount: Int
    var rowCount: Int
    /// `resourceGraphBandHeight` when the chart is showing its resource
    /// utilisation graph (`ChartModel.showsResourceGraph`), else 0.
    /// Folded into `contentHeight` so the page — on screen, on the
    /// clipboard, and on paper — grows to hold the band without any
    /// renderer having to know the graph exists.
    var resourceGraphHeight: CGFloat = 0
    /// Height of the title block across the very top of the page (see
    /// `TitleBlockLayout`), else 0.
    var titleBlockHeight: CGFloat = 0
    /// Height of the timeline band across the top of the page
    /// (`ChartModel.showsTimeline`, laid out by `TimelineLayout`), else 0.
    /// Unlike the utilisation band it isn't a fixed size: it grows by a
    /// lane whenever the flagged items can't share one without their
    /// labels colliding.
    var timelineHeight: CGFloat = 0
    /// Height of the marker legend at the foot of the page (see
    /// `MarkerLegendLayout`), else 0: none when markers are hidden or none
    /// is in use.
    var markerLegendHeight: CGFloat = 0
    /// A task bar's height as a share of its usual one (`ChartTheme.barHeight`).
    var barHeight: CGFloat = 1
    /// Saturdays and Sundays folded out of the axis (`PageSettings.hidesWeekends`).
    var hidesWeekends = false
    /// The weekday of day 0, Monday 0 through Sunday 6.
    var firstWeekday = 0
    /// The width of the swimlanes' headings at the page's left edge (see
    /// `SwimlaneLayout`), or 0.
    var swimlaneWidth: CGFloat = 0
    /// The headings and the label column after them (see
    /// `LabelColumnLayout`), which the chart's days begin after, or 0.
    var leadingWidth: CGFloat = 0
    /// The rows folded away under collapsed summaries, which every
    /// row-to-y mapping below skips.
    var folding = Folding()
    /// Where each named time bar's label goes, clear of the others (see
    /// `LabelPlacement.timeBarLabels(in:metrics:)`).
    var timeBarLabels: [UUID: CGRect] = [:]

    /// The rows as seen, folded ones not counted.
    var laneCount: Int { rowCount - folding.rows.count }
    /// Where the chart's days begin, less a hair: a label never runs off
    /// the page there.
    var labelLeftLimit: CGFloat { leadingWidth + 2 }

    /// Where each day sits across the page (see `DayAxis`).
    var axis: DayAxis {
        DayAxis(dayWidth: dayWidth, hidesWeekends: hidesWeekends, firstWeekday: firstWeekday, origin: leadingWidth)
    }

    var contentWidth: CGFloat { xForDay(Double(dayCount)) }
    var chartHeight: CGFloat { CGFloat(laneCount) * rowHeight }
    var contentHeight: CGFloat { titleBlockHeight + timelineHeight + headerHeight + chartHeight + resourceGraphHeight + markerLegendHeight }
    /// Top edge of the timeline band: immediately below the title block,
    /// or the top of the page when there isn't one.
    var timelineTop: CGFloat { titleBlockHeight }
    /// Top edge of the date header: immediately below the timeline band
    /// and title block, or the top of the page when there are neither.
    var headerTop: CGFloat { titleBlockHeight + timelineHeight }
    /// Top edge of row 0 — where the grid's lines and shading start.
    var gridTop: CGFloat { headerTop + headerHeight }
    /// Top edge of the utilisation band: immediately below the last row.
    var resourceGraphTop: CGFloat { gridTop + chartHeight }
    /// Top edge of the marker legend: the foot of the page, below the
    /// utilisation band when there is one.
    var markerLegendTop: CGFloat { resourceGraphTop + resourceGraphHeight }

    func xForDay(_ day: Double) -> CGFloat { axis.x(day) }
    func yForRow(_ row: Int) -> CGFloat { yForLane(folding.lane(ofRow: row)) }
    /// The top of a row as seen: what draws one line per row steps through
    /// lanes, so a folded row draws none.
    func yForLane(_ lane: Int) -> CGFloat { gridTop + CGFloat(lane) * rowHeight }
    func day(forX x: CGFloat, bias: DayAxis.Bias = .start) -> Double { axis.day(forX: x, bias: bias) }
    /// The width of the days from `start` to `end`: fewer points than
    /// their count with weekends folded away.
    func width(fromDay start: Double, toDay end: Double) -> CGFloat { xForDay(end) - xForDay(start) }
    func row(forY y: CGFloat) -> Int { folding.row(ofLane: max(0, Int(((y - gridTop) / rowHeight).rounded(.down)))) }

    /// How many days the page shows: every item, and some to spare.
    static func dayCount(for chart: ChartModel) -> Int {
        // A deadline's mark stands at the end of its day.
        let lastDeadline = (chart.items.compactMap { chart.deadlineDay(for: $0) }.max() ?? -1) + 1
        let maxEnd = max(chart.items.map { chart.seriesEnd(of: $0) }.max() ?? 0, chart.projectDurationDays, lastDeadline)
        return max(60, Int(maxEnd.rounded(.up)) + 15)
    }

    /// Computes full-chart metrics at a given zoom/row-scale: `dayCount`/
    /// `rowCount` pad out far enough to cover every item (`endDay`, and
    /// for a text/callout/text box, however far its `heightRows` extends
    /// past its own row). Takes `zoom`/`rowScale` as explicit parameters,
    /// rather than reading `chart.zoom`/`chart.rowScale` directly, so
    /// `GanttCanvasView`'s live on-screen metrics (driven by its own
    /// continuously-updating, possibly still-uncommitted, gesture state)
    /// and `ChartPicture`'s print-time metrics (driven by the chart's
    /// last-persisted `zoom`/`rowScale`, so a printed page matches what's
    /// on screen) compute geometry the same way without duplicating it.
    static func compute(for chart: ChartModel, zoom: CGFloat, rowScale: CGFloat) -> ChartMetrics {
        let rowHeight = max(44 * rowScale, 20)
        let provisional = ChartMetrics(dayWidth: Self.referenceDayWidth * zoom, rowHeight: rowHeight, dayCount: 1, rowCount: 1)
        let maxRow = chart.items.map { item -> Int in
            if item.kind == .box { return item.row + max(1, Int(item.heightRows.rounded(.up))) - 1 }
            guard item.kind == .text || item.kind == .textBox || item.kind == .callout else { return item.row }
            let height = provisional.baseHeight(for: item.kind) * CGFloat(item.heightRows)
            return item.row + Int((height / rowHeight / 2).rounded(.up))
        }.max() ?? 0
        let dayWidth = Self.referenceDayWidth * zoom
        let axis = DayAxis(dayWidth: dayWidth, hidesWeekends: chart.page.hidesWeekends,
                           firstWeekday: DayAxis.weekdayIndex(of: chart.projectStart))
        let folding = Folding(chart)
        // A page with rows folded away is that much shorter, down to a new
        // chart's own height.
        let rowCount = max(chart.rowCount, maxRow + 3, (chart.swimlanes.last?.end ?? 0) + 1, min(chart.rowCount, ChartModel.startingRowCount) + folding.rows.count)
        var metrics = ChartMetrics(
            dayWidth: dayWidth,
            rowHeight: rowHeight,
            dayCount: dayCount(for: chart),
            rowCount: rowCount,
            resourceGraphHeight: chart.showsResourceGraph ? Self.resourceGraphBandHeight : 0,
            titleBlockHeight: TitleBlockLayout.height(for: chart),
            timelineHeight: chart.showsTimeline ? TimelineLayout(chart: chart, axis: axis).height : 0,
            markerLegendHeight: MarkerLegendLayout.height(for: chart),
            barHeight: CGFloat(chart.theme.barHeight),
            hidesWeekends: axis.hidesWeekends,
            firstWeekday: axis.firstWeekday,
            folding: folding
        )
        // The swimlanes' headings and the label column are bands of the
        // page, at its left edge, and the chart's days begin after them.
        // Their widths don't depend on where days sit, so the metrics
        // without them can lay them out.
        metrics.swimlaneWidth = SwimlaneLayout(chart: chart, metrics: metrics)?.width ?? 0
        let columns = metrics.swimlaneWidth + (LabelColumnLayout(chart: chart, metrics: metrics)?.width ?? 0)
        metrics.leadingWidth = columns > 0 ? columns + LabelColumnLayout.gap : 0
        metrics.timeBarLabels = LabelPlacement.timeBarLabels(in: chart, metrics: metrics)
        return metrics
    }

    /// The font size for the small in-cell day-of-month number shown at
    /// `.week`/`.month` header resolution (see `showsDailyDayNumbers`).
    /// Shared by `GridLayer` and `SVGChartRenderer` so the exported SVG
    /// matches what's on screen.
    static let dayNumberFontSize: CGFloat = 7

    /// Whether `dayWidth` is wide enough to show a two-digit day-of-month
    /// number ("31") in every day cell without adjacent labels touching.
    /// Below this, only Monday's number is drawn (see `GridLayer`'s
    /// `.week`/`.month` cases and their `SVGChartRenderer` mirrors), so
    /// the ticker degrades to a sparser but still-legible reading as the
    /// chart zooms out, rather than a smear of overlapping digits.
    var showsDailyDayNumbers: Bool {
        let font = PlatformFont.systemFont(ofSize: Self.dayNumberFontSize)
        let widestLabel = ("31" as NSString).size(withAttributes: [.font: font]).width
        return dayWidth >= widestLabel + 2
    }

    /// The item's rendered height (or, for milestones, both dimensions) at
    /// `sizeScale == 1` (or, for text/callout/text box, `heightRows == 1`).
    /// Shared by `rect(for:)` and the on-canvas resize handles, which
    /// convert a pixel delta back into a `sizeScale`/`heightRows` delta.
    func baseHeight(for kind: PrimitiveKind) -> CGFloat {
        switch kind {
        case .task: rowHeight * 0.7 * barHeight
        case .text, .textBox: rowHeight * 0.7
        case .milestone: rowHeight * 0.55
        case .callout: rowHeight * 0.6
        case .separator: 4
        case .timeBar: chartHeight
        case .summary: rowHeight * 0.42
        case .arrow: rowHeight * 0.9
        case .box: rowHeight
        }
    }

    func rect(for item: GanttItem) -> CGRect {
        let scale = CGFloat(item.sizeScale)
        let top = yForRow(folding.row(of: item))
        switch item.kind {
        case .task:
            let width = max(width(fromDay: item.startDay, toDay: item.endDay), 12)
            let height = baseHeight(for: .task) * scale
            return CGRect(x: xForDay(item.startDay),
                          y: top + (rowHeight - height) / 2,
                          width: width,
                          height: height)
        case .milestone:
            let size = baseHeight(for: .milestone) * scale
            return CGRect(x: xForDay(item.startDay) - size / 2,
                          y: top + (rowHeight - size) / 2,
                          width: size,
                          height: size)
        case .timeBar:
            return CGRect(x: xForDay(item.startDay) - 3,
                          y: gridTop,
                          width: 6,
                          height: chartHeight)
        case .text:
            let height = baseHeight(for: .text) * CGFloat(item.heightRows)
            return CGRect(x: xForDay(item.startDay),
                          y: top + (rowHeight - height) / 2,
                          width: 150,
                          height: height)
        case .separator:
            let thickness = max(2, baseHeight(for: .separator) * scale)
            return CGRect(x: leadingWidth,
                          y: top + rowHeight / 2 - thickness / 2,
                          width: contentWidth - leadingWidth,
                          height: thickness)
        case .callout:
            // Points, not `dayWidth`-scaled, like `.textBox`/`.arrow`
            // below — see `GanttItem.widthPoints`'s doc comment. Falls
            // back to the callout's original fixed 160pt (see
            // `GanttItem.fallbackWidthPoints`) until resized.
            let width = max(item.widthPoints ?? item.fallbackWidthPoints, 40)
            let height = baseHeight(for: .callout) * CGFloat(item.heightRows)
            return CGRect(x: xForDay(item.startDay),
                          y: top + (rowHeight - height) / 2,
                          width: width,
                          height: height)
        case .textBox:
            // Points, not `dayWidth`-scaled — see `GanttItem.widthPoints`'s
            // doc comment for why a text box's width must stay fixed in
            // screen terms as zoom changes, unlike a task's.
            let width = max(item.widthPoints ?? (Self.referenceDayWidth * CGFloat(item.durationDays)), 40)
            let height = baseHeight(for: .textBox) * CGFloat(item.heightRows)
            return CGRect(x: xForDay(item.startDay),
                          y: top + (rowHeight - height) / 2,
                          width: width,
                          height: height)
        case .summary:
            // Same layout convention as `.task`: its `startDay`/
            // `durationDays` are kept in sync with its children by
            // `ChartModel.recomputeSummarySpans()`, so by the time this
            // renders they already reflect the rolled-up span.
            let width = max(width(fromDay: item.startDay, toDay: item.endDay), 12)
            let height = baseHeight(for: .summary) * scale
            return CGRect(x: xForDay(item.startDay),
                          y: top + (rowHeight - height) / 2,
                          width: width,
                          height: height)
        case .arrow:
            // Points, not `dayWidth`-scaled, same as `.textBox` and for
            // the same reason (see `GanttItem.widthPoints`'s doc
            // comment): an arrow is a free-form pointer, not a span of
            // scheduled time, so its length shouldn't drift with zoom.
            // Height is fixed either way — an arrow's thickness comes
            // from `lineWeight`, not a drag-resizable dimension, so
            // `sizeScale`/`heightRows` don't apply here.
            let width = max(item.widthPoints ?? (Self.referenceDayWidth * CGFloat(item.durationDays)), 40)
            let height = baseHeight(for: .arrow)
            return CGRect(x: xForDay(item.startDay),
                          y: top + (rowHeight - height) / 2,
                          width: width,
                          height: height)
        case .box:
            // A region of the chart, so it's measured in its units: days
            // across, scaled like a task's so it stays around what it
            // frames at every zoom, and whole rows down from the top of
            // its own row, less any folded away inside it.
            let bottom = Double(item.row) + max(item.heightRows, 0.1)
            let rows = folding.lane(ofRow: bottom) - Double(folding.lane(ofRow: item.row))
            return CGRect(x: xForDay(item.startDay),
                          y: top,
                          width: max(width(fromDay: item.startDay, toDay: item.endDay), 4),
                          height: baseHeight(for: .box) * CGFloat(max(rows, 0.1)))
        }
    }

    /// `rect(for:)` with any implicit anchor (`GanttItem.anchorItemID`)
    /// resolved against `chart`'s current data — the at-rest geometry an
    /// anchored annotation should actually draw at, everywhere that
    /// isn't the live interactive canvas. `GanttCanvasView` has its own,
    /// separate `baseRect`/`effectiveRect` for on-screen rendering,
    /// which layers in whatever drag/resize gesture is currently live;
    /// `PrintSupport` and `SVGChartRenderer` never have one (there's no
    /// gesture in flight when printing or exporting), so this simpler,
    /// state-free version is what keeps them agreeing with the canvas
    /// about where an anchored item sits, instead of falling back to
    /// its raw, possibly-stale `startDay`/`row`.
    func resolvedRect(for item: GanttItem, in chart: ChartModel) -> CGRect {
        guard let anchorID = item.anchorItemID,
              let offset = item.anchorOffsetPoints,
              let anchor = chart.item(withID: anchorID) else {
            return rect(for: item)
        }
        let anchorRect = resolvedRect(for: anchor, in: chart)
        let ownSize = rect(for: item).size
        return CGRect(x: anchorRect.minX + offset.width, y: anchorRect.minY + offset.height,
                      width: ownSize.width, height: ownSize.height)
    }

    /// The absolute canvas point a callout's tail currently points to,
    /// or `nil` for every other kind. Since the tail can be dragged
    /// well past its body (see `GanttItem.resolvedCalloutTailTip`),
    /// anything that computes a tight bounding box around an item for
    /// export/print (which crop to content, not the full canvas) needs
    /// to union this in too, or a far-dragged tail gets cropped off.
    func calloutTailTipPoint(for item: GanttItem, in chart: ChartModel) -> CGPoint? {
        guard item.kind == .callout else { return nil }
        let bodyRect = resolvedRect(for: item, in: chart)
        let tip = item.resolvedCalloutTailTip
        return CGPoint(x: bodyRect.minX + GanttItem.calloutTailBaseInset + tip.width, y: bodyRect.maxY + tip.height)
    }
}
