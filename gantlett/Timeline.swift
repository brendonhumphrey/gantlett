import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// Everything about the timeline band that has a position: the band
/// itself, the backdrop spanning the project, and where each flagged
/// item's bar or diamond and its labels land. The band is a
/// compact roll-up of the handful of tasks, phases,
/// and milestones somebody has picked out as worth seeing at a glance —
/// drawn across the top of the page above the date header, on the
/// chart's own time axis so each bar sits directly over its own columns.
///
/// Computed once, here, and read by both the canvas (`TimelineLayer`)
/// and the SVG export behind Copy Chart and printing, the same
/// don't-let-them-drift rule `ResourceGraphGeometry` follows for the
/// utilisation band. It also decides the band's height (see
/// `ChartMetrics.timelineHeight`), because that depends on how many
/// lanes the items need, so it's the one thing that has to be worked
/// out before the rest of the page can be laid out.
///
/// The band always sits at the top of the page, so every coordinate is
/// a page coordinate with no offset to apply.
struct TimelineLayout {
    static let titleHeight: CGFloat = 18
    static let milestoneLaneHeight: CGFloat = 26
    static let barLaneHeight: CGFloat = 30
    /// Vertical gap between a bar and the edges of its lane.
    static let barInset: CGFloat = 2
    /// Padding between the backdrop's edge and the bars inside it.
    static let backdropPadding: CGFloat = 4
    static let bottomInset: CGFloat = 8
    static let diamondSize: CGFloat = 11
    static let nameFontSize: CGFloat = 10
    static let dateFontSize: CGFloat = 8.5
    static let titleFontSize: CGFloat = 10
    /// Horizontal padding for a label drawn inside its bar, and the gap
    /// between a bar or diamond and a label drawn beside it.
    static let labelPadding: CGFloat = 5
    /// The smallest clear gap two things can share a lane across.
    static let laneGap: CGFloat = 8
    /// Shown in an empty band, so that switching the timeline on before
    /// flagging anything explains itself rather than drawing an empty box.
    static let emptyMessage = "Add tasks and milestones from their context menu or the inspector's Schedule tab"

    struct Bar: Identifiable {
        var id: UUID
        var kind: PrimitiveKind
        var rect: CGRect
        var name: String
        var dates: String
        var color: ItemColor
        /// Whether the label fits inside the bar. When it doesn't it's
        /// drawn to the right of the bar instead, and the lane packing
        /// already left room for it there.
        var labelInside: Bool
        var labelX: CGFloat
        var nameY: CGFloat
        var dateY: CGFloat
        /// The bar plus a label drawn beside it, for hit testing.
        var extent: CGRect
    }

    struct Milestone: Identifiable {
        var id: UUID
        var center: CGPoint
        var name: String
        var date: String
        var color: ItemColor
        var labelX: CGFloat
        var nameY: CGFloat
        var dateY: CGFloat
        /// The diamond plus its label, for hit testing.
        var extent: CGRect
    }

    var band: CGRect
    /// The backdrop running from the project's start to its finish that
    /// the bars sit on — a long pill.
    var backdrop: CGRect
    var bars: [Bar]
    var milestones: [Milestone]
    var title: String
    var span: String
    var visibleMinX: CGFloat

    var height: CGFloat { band.height }
    var isEmpty: Bool { bars.isEmpty && milestones.isEmpty }
    /// Where the title strip starts. Anchored to the span of page being
    /// drawn, not page zero, so printing a chart cropped to items well
    /// into its timeline still keeps the title (the same reason
    /// `ResourceGraphGeometry.visibleMinX` exists).
    var titleX: CGFloat { visibleMinX + 6 }
    var titleY: CGFloat { band.minY + Self.titleHeight / 2 }

    /// `visibleSpan` is the horizontal range of page actually being drawn
    /// (see `ResourceGraphGeometry.visibleMinX`); the whole page when nil.
    init(chart: ChartModel, axis: DayAxis, visibleSpan: ClosedRange<CGFloat>? = nil) {
        func x(_ day: Double) -> CGFloat { axis.x(day) }
        // A repeating task is one bar, from its first to its last.
        let flagged = chart.items.filter { $0.showsOnTimeline && $0.kind.canShowOnTimeline }.map { item in
            guard item.kind == .task, item.isRepeating else { return item }
            var whole = item
            whole.durationDays = chart.seriesEnd(of: item) - item.startDay
            whole.recurrence = nil
            return whole
        }
        let dayFormat = Date.FormatStyle.dateTime.day().month(.abbreviated)

        // Milestones: a diamond with its name and date beside it, packed
        // into lanes above the backdrop so a label never runs into the
        // next diamond along.
        var milestoneLaneEnds: [CGFloat] = []
        var milestoneDrafts: [(item: GanttItem, lane: Int, labelWidth: CGFloat)] = []
        for item in flagged.filter({ $0.kind == .milestone }).sorted(by: Self.packingOrder) {
            let date = chart.date(forDay: item.startDay).formatted(dayFormat)
            let labelWidth = max(Self.textWidth(item.name, size: Self.nameFontSize, weight: .semibold),
                                 Self.textWidth(date, size: Self.dateFontSize))
            let minX = x(item.startDay) - Self.diamondSize / 2
            let maxX = x(item.startDay) + Self.diamondSize / 2 + Self.labelPadding + labelWidth
            let lane = Self.firstFreeLane(in: &milestoneLaneEnds, from: minX, to: maxX)
            milestoneDrafts.append((item, lane, labelWidth))
        }

        // Tasks and summaries: a bar carrying its name and dates inside
        // when they fit, beside it when they don't.
        var barLaneEnds: [CGFloat] = []
        var barDrafts: [(item: GanttItem, lane: Int, rect: CGRect, labelInside: Bool, dates: String)] = []
        for item in flagged.filter({ $0.kind != .milestone }).sorted(by: Self.packingOrder) {
            let dates = Self.dateRange(for: item, chart: chart, format: dayFormat)
            let labelWidth = max(Self.textWidth(item.name, size: Self.nameFontSize, weight: .semibold),
                                 Self.textWidth(dates, size: Self.dateFontSize))
            let rect = CGRect(x: x(item.startDay), y: 0,
                              width: max(x(item.endDay) - x(item.startDay), 4), height: 0)
            let labelInside = labelWidth + Self.labelPadding * 2 <= rect.width
            let maxX = labelInside ? rect.maxX : rect.maxX + Self.labelPadding + labelWidth
            let lane = Self.firstFreeLane(in: &barLaneEnds, from: rect.minX, to: maxX)
            barDrafts.append((item, lane, rect, labelInside, dates))
        }

        // Stack the pieces top to bottom now their lane counts are known.
        let milestoneTop = Self.titleHeight
        let backdropTop = milestoneTop + CGFloat(milestoneLaneEnds.count) * Self.milestoneLaneHeight + 2
        let barTop = backdropTop + Self.backdropPadding
        let backdropHeight = CGFloat(max(1, barLaneEnds.count)) * Self.barLaneHeight + Self.backdropPadding * 2
        let bandHeight = backdropTop + backdropHeight + Self.bottomInset

        let firstDay = min(0, flagged.map(\.startDay).min() ?? 0)
        let lastDay = max(chart.projectDurationDays, flagged.map(\.endDay).max() ?? 0)
        band = CGRect(x: 0, y: 0, width: x(lastDay), height: bandHeight)
        backdrop = CGRect(x: x(firstDay), y: backdropTop, width: max(1, x(lastDay) - x(firstDay)), height: backdropHeight)
        visibleMinX = visibleSpan?.lowerBound ?? 0
        title = "Timeline"
        let finishFormat = Date.FormatStyle.dateTime.day().month(.abbreviated).year()
        span = "Start \(chart.projectStart.formatted(finishFormat))  ·  Finish \(chart.projectEnd.formatted(finishFormat))"

        milestones = milestoneDrafts.map { draft in
            let laneTop = milestoneTop + CGFloat(draft.lane) * Self.milestoneLaneHeight
            let center = CGPoint(x: x(draft.item.startDay), y: laneTop + Self.milestoneLaneHeight / 2)
            let labelX = center.x + Self.diamondSize / 2 + Self.labelPadding
            return Milestone(id: draft.item.id, center: center, name: draft.item.name,
                             date: chart.date(forDay: draft.item.startDay).formatted(dayFormat),
                             color: draft.item.color, labelX: labelX,
                             nameY: center.y - 5.5, dateY: center.y + 6,
                             extent: CGRect(x: center.x - Self.diamondSize / 2, y: laneTop,
                                            width: Self.diamondSize + Self.labelPadding + draft.labelWidth,
                                            height: Self.milestoneLaneHeight))
        }

        bars = barDrafts.map { draft in
            let laneTop = barTop + CGFloat(draft.lane) * Self.barLaneHeight
            let rect = CGRect(x: draft.rect.minX, y: laneTop + Self.barInset,
                              width: draft.rect.width, height: Self.barLaneHeight - Self.barInset * 2)
            let labelX = draft.labelInside ? rect.minX + Self.labelPadding : rect.maxX + Self.labelPadding
            let labelWidth = max(Self.textWidth(draft.item.name, size: Self.nameFontSize, weight: .semibold),
                                 Self.textWidth(draft.dates, size: Self.dateFontSize))
            let extent = draft.labelInside
                ? rect
                : CGRect(x: rect.minX, y: rect.minY, width: rect.width + Self.labelPadding + labelWidth, height: rect.height)
            return Bar(id: draft.item.id, kind: draft.item.kind, rect: rect, name: draft.item.name,
                       dates: draft.dates, color: draft.item.color, labelInside: draft.labelInside,
                       labelX: labelX, nameY: rect.midY - 5.5, dateY: rect.midY + 6, extent: extent)
        }
    }

    /// The item under `point`, if any — milestones first, since their
    /// lanes sit apart from the bars' and a diamond is the smaller target.
    func itemID(at point: CGPoint) -> UUID? {
        if let milestone = milestones.last(where: { $0.extent.contains(point) }) { return milestone.id }
        return bars.last(where: { $0.extent.contains(point) })?.id
    }

    /// Whether a label drawn inside a bar of `color` should be light: the
    /// bar is the label's background there, not the page, so the kind's
    /// usual text color can't be relied on to read against it.
    static func prefersLightLabel(on color: ItemColor) -> Bool {
        let luminance = 0.299 * color.red + 0.587 * color.green + 0.114 * color.blue
        return luminance * color.opacity + (1 - color.opacity) < 0.62
    }

    /// Measured with `NSFont` so the lane packing and the drawn text
    /// agree, as `ResourceGraphGeometry.textWidth` does.
    static func textWidth(_ text: String, size: CGFloat, weight: PlatformFont.Weight = .regular) -> CGFloat {
        ResourceGraphGeometry.textWidth(text, size: size, weight: weight)
    }

    /// Left to right, and the longer of two items starting together
    /// first, so a phase takes the top lane over the tasks inside it and
    /// the same chart always packs the same way.
    private static func packingOrder(_ a: GanttItem, _ b: GanttItem) -> Bool {
        if a.startDay != b.startDay { return a.startDay < b.startDay }
        if a.durationDays != b.durationDays { return a.durationDays > b.durationDays }
        return a.id.uuidString < b.id.uuidString
    }

    /// First-fit: the topmost lane whose last occupant ends clear of
    /// `minX`, or a new lane beneath the rest.
    private static func firstFreeLane(in laneEnds: inout [CGFloat], from minX: CGFloat, to maxX: CGFloat) -> Int {
        if let lane = laneEnds.firstIndex(where: { $0 + laneGap <= minX }) {
            laneEnds[lane] = maxX
            return lane
        }
        laneEnds.append(maxX)
        return laneEnds.count - 1
    }

    /// First and last day the item covers, the last being the day its
    /// work finishes on rather than the midnight after it that `endDay`
    /// marks — "3 Aug – 14 Aug" for a fortnight's task, not "– 15 Aug".
    private static func dateRange(for item: GanttItem, chart: ChartModel, format: Date.FormatStyle) -> String {
        let start = chart.date(forDay: item.startDay).formatted(format)
        let finish = chart.date(forDay: ChartModel.lastDayWorked(start: item.startDay, end: item.endDay)).formatted(format)
        return start == finish ? start : "\(start) – \(finish)"
    }
}

extension ChartModel {
    /// The day a span's work finishes on, which is what a finish date
    /// names: the day before the midnight `end` marks, or the start itself
    /// for a milestone ("3 Aug – 14 Aug" for a fortnight, not "– 15 Aug").
    nonisolated static func lastDayWorked(start: Double, end: Double) -> Double {
        max(start, end.rounded(.up) - 1)
    }
}

/// The timeline band across the top of the page (`ChartModel.showsTimeline`):
/// the flagged tasks and summaries as labelled bars on a backdrop
/// spanning the project, and the flagged milestones as diamonds above it.
///
/// Framed to the band alone rather than the whole page (unlike
/// `ResourceGraphLayer`), so it can take clicks — a click on a bar selects
/// that item on the chart — without swallowing the
/// ones meant for `GridLayer` below it.
/// The band sits at the top of the page, so its local coordinates are
/// page coordinates.
struct TimelineLayer: View {
    let chart: ChartModel
    let metrics: ChartMetrics
    let selectedIDs: Set<UUID>
    var onSelect: (UUID?) -> Void

    private static let gridColor = Color.gray

    /// Text on the band itself, in the theme's page colours where it has them.
    private var ink: Color { chart.theme.pageInk?.color ?? .primary }
    private var subtleInk: Color { chart.theme.secondaryText?.color ?? .secondary }

    var body: some View {
        let layout = TimelineLayout(chart: chart, axis: metrics.axis)
        let criticalPath = chart.showsCriticalPath ? chart.criticalPathAnalysis() : nil
        Canvas { context, size in
            // Band background and the hairline that separates it from
            // the date header below.
            let band = CGRect(x: 0, y: 0, width: size.width, height: layout.height)
            context.fill(Path(band), with: .color(Self.gridColor.opacity(0.05)))
            var bottomBorder = Path()
            bottomBorder.move(to: CGPoint(x: 0, y: band.maxY))
            bottomBorder.addLine(to: CGPoint(x: band.maxX, y: band.maxY))
            context.stroke(bottomBorder, with: .color(Self.gridColor.opacity(0.35)), lineWidth: 1)

            drawTitle(in: &context, layout: layout)

            // Translucent, so the today marker running down the page
            // shows through it just as it does through the grid.
            let backdrop = Path(roundedRect: layout.backdrop, cornerRadius: 6)
            context.fill(backdrop, with: .color(Self.gridColor.opacity(0.12)))
            context.stroke(backdrop, with: .color(Self.gridColor.opacity(0.3)), lineWidth: 0.75)

            if layout.isEmpty {
                context.draw(Text(TimelineLayout.emptyMessage)
                    .font(.system(size: TimelineLayout.nameFontSize))
                    .foregroundStyle(.tertiary),
                             at: CGPoint(x: layout.titleX + 4, y: layout.backdrop.midY), anchor: .leading)
            }

            for bar in layout.bars {
                drawBar(bar, in: &context, isCritical: criticalPath?.isCritical(bar.id) ?? false)
            }
            for milestone in layout.milestones {
                drawMilestone(milestone, in: &context, isCritical: criticalPath?.isCritical(milestone.id) ?? false)
            }
        }
        .frame(width: metrics.contentWidth, height: metrics.timelineHeight)
        .contentShape(Rectangle())
        .gesture(SpatialTapGesture().onEnded { value in
            onSelect(layout.itemID(at: value.location))
        })
        .accessibilityIdentifier("timelineBand")
    }

    private func drawTitle(in context: inout GraphicsContext, layout: TimelineLayout) {
        context.draw(Text(layout.title)
            .font(.system(size: TimelineLayout.titleFontSize, weight: .semibold))
            .foregroundStyle(subtleInk),
                     at: CGPoint(x: layout.titleX, y: layout.titleY), anchor: .leading)
        let spanX = layout.titleX
            + TimelineLayout.textWidth(layout.title, size: TimelineLayout.titleFontSize, weight: .semibold) + 10
        context.draw(Text(layout.span)
            .font(.system(size: TimelineLayout.titleFontSize))
            .foregroundStyle(subtleInk),
                     at: CGPoint(x: spanX, y: layout.titleY), anchor: .leading)
    }

    private func drawBar(_ bar: TimelineLayout.Bar, in context: inout GraphicsContext, isCritical: Bool) {
        let shape = Path(roundedRect: bar.rect, cornerRadius: 4)
        if isCritical {
            let halo = Path(roundedRect: bar.rect.insetBy(dx: -CriticalPathAnalysis.haloWidth,
                                                          dy: -CriticalPathAnalysis.haloWidth),
                            cornerRadius: 4 + CriticalPathAnalysis.haloWidth)
            context.stroke(halo, with: .color(CriticalPathAnalysis.highlightColor.color),
                           lineWidth: CriticalPathAnalysis.haloWidth)
        }
        context.fill(shape, with: .color(bar.color.color))
        if selectedIDs.contains(bar.id) {
            context.stroke(shape, with: .color(.accentColor), lineWidth: 2)
        }

        let labelColor: Color
        if bar.labelInside {
            labelColor = TimelineLayout.prefersLightLabel(on: bar.color) ? .white : .black
        } else {
            labelColor = ink
        }
        context.draw(Text(bar.name)
            .font(.system(size: TimelineLayout.nameFontSize, weight: .semibold))
            .foregroundStyle(labelColor),
                     at: CGPoint(x: bar.labelX, y: bar.nameY), anchor: .leading)
        context.draw(Text(bar.dates)
            .font(.system(size: TimelineLayout.dateFontSize))
            .foregroundStyle(labelColor.opacity(0.8)),
                     at: CGPoint(x: bar.labelX, y: bar.dateY), anchor: .leading)
    }

    private func drawMilestone(_ milestone: TimelineLayout.Milestone, in context: inout GraphicsContext, isCritical: Bool) {
        let diamond = Self.diamondPath(center: milestone.center, size: TimelineLayout.diamondSize)
        if isCritical {
            context.stroke(Self.diamondPath(center: milestone.center,
                                            size: TimelineLayout.diamondSize + CriticalPathAnalysis.haloWidth * 3),
                           with: .color(CriticalPathAnalysis.highlightColor.color),
                           lineWidth: CriticalPathAnalysis.haloWidth)
        }
        context.fill(diamond, with: .color(milestone.color.color))
        if selectedIDs.contains(milestone.id) {
            context.stroke(diamond, with: .color(.accentColor), lineWidth: 2)
        }
        context.draw(Text(milestone.name)
            .font(.system(size: TimelineLayout.nameFontSize, weight: .semibold))
            .foregroundStyle(ink),
                     at: CGPoint(x: milestone.labelX, y: milestone.nameY), anchor: .leading)
        context.draw(Text(milestone.date)
            .font(.system(size: TimelineLayout.dateFontSize))
            .foregroundStyle(subtleInk),
                     at: CGPoint(x: milestone.labelX, y: milestone.dateY), anchor: .leading)
    }

    static func diamondPath(center: CGPoint, size: CGFloat) -> Path {
        var path = Path()
        path.move(to: CGPoint(x: center.x, y: center.y - size / 2))
        path.addLine(to: CGPoint(x: center.x + size / 2, y: center.y))
        path.addLine(to: CGPoint(x: center.x, y: center.y + size / 2))
        path.addLine(to: CGPoint(x: center.x - size / 2, y: center.y))
        path.closeSubpath()
        return path
    }
}

extension ChartModel {
    /// Adds the items in `ids` to the timeline band, or takes them off
    /// it, skipping any whose kind can't appear there (a decoration in a
    /// mixed selection). Returns whether anything changed, so a caller
    /// can avoid registering an undo step for a no-op.
    @discardableResult
    mutating func setShowsOnTimeline(_ shows: Bool, for ids: Set<UUID>) -> Bool {
        var changed = false
        for index in items.indices where ids.contains(items[index].id)
            && items[index].kind.canShowOnTimeline
            && items[index].showsOnTimeline != shows {
            items[index].showsOnTimeline = shows
            changed = true
        }
        return changed
    }
}
