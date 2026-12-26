import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// What the resource utilisation graph's y axis counts. Both options
/// measure the same thing — how much resource the chart is asking for on
/// a given day — and differ only in the unit they express it in, so the
/// graph's shape is identical either way and only its scale and labels
/// change.
nonisolated enum ResourceUtilizationUnit: String, Codable, CaseIterable, Identifiable, Sendable {
    /// Hours of work per day: each resource contributes its availability
    /// times its own working-day length (`Resource.hoursPerWorkingDay`),
    /// the same number effort-driven duration divides by — so a day's
    /// total reads in exactly the units the inspector's Effort group
    /// spells its arithmetic out in.
    case hoursPerDay
    /// Full-time equivalents: each resource contributes its availability
    /// factor alone, so a three-person team reads as 3.0 regardless of
    /// how long its working day is.
    case fullTimeEquivalents

    var id: Self { self }

    /// The picker's label for this unit.
    var title: String {
        switch self {
        case .hoursPerDay: "Hours / Day"
        case .fullTimeEquivalents: "People (FTE)"
        }
    }

    /// The short form drawn in the graph's own title strip, where the
    /// word "utilisation" already supplies the context a picker label has
    /// to carry on its own.
    var axisTitle: String {
        switch self {
        case .hoursPerDay: "hours / day"
        case .fullTimeEquivalents: "FTE"
        }
    }

    /// What one resource delivers on a single day it works — the unit
    /// quantity everything else here is a multiple of. This is the one
    /// place the two units actually differ.
    func dailyContribution(of resource: Resource) -> Double {
        switch self {
        case .hoursPerDay: resource.hoursPerWorkingDay
        case .fullTimeEquivalents: max(0, resource.availability)
        }
    }

    /// A value as it appears on an axis label or readout: whole numbers
    /// stay whole ("16h", not "16.0h"), and hours carry their unit
    /// suffix while an FTE count reads as a bare number.
    func label(for value: Double) -> String {
        let decimals = self == .hoursPerDay ? 1 : 2
        let text = value.formatted(.number.precision(.fractionLength(0...decimals)))
        return self == .hoursPerDay ? "\(text)h" : text
    }

    /// The round values the graph's horizontal gridlines are allowed to
    /// step by, coarsest-usable-first. Hours climb a working-day ladder
    /// (a day, two days, a week) rather than the generic 1/2/5 decimal
    /// one, because "8" is the number a reader of an hours axis is
    /// actually counting in.
    var gridStepLadder: [Double] {
        switch self {
        case .hoursPerDay: [1, 2, 4, 8, 16, 24, 40, 80, 160, 400, 800]
        case .fullTimeEquivalents: [0.25, 0.5, 1, 2, 5, 10, 25, 50, 100]
        }
    }
}

/// How much resource the chart asks for on each day of its span, and how
/// much the project's resources could actually deliver on that same day —
/// the series the utilisation graph plots.
///
/// Demand is counted per resource per day, so a resource sitting on two
/// tasks that overlap contributes twice and the stack rises above the
/// capacity line: an over-allocation is a thing this graph exists to
/// make visible, not an error to be clamped away. Allocation alone is
/// what counts, whether or not the task is effort-driven — a resource
/// named on a task that spans Tuesday is wanted on Tuesday either way
/// (see `GanttItem.allocatedHours` for why only the effort-driven ones
/// let that reshape the schedule). The fictional `assumedResource` an
/// unallocated effort-driven task is sized against is deliberately
/// absent: it is a denominator of last resort, not somebody's time.
nonisolated struct ResourceUtilization: Equatable, Sendable {
    /// Anything below this is rounding noise rather than a real excess.
    static let tolerance = 0.0001

    /// One resource's share of one day's demand — a single band in that
    /// day's stacked bar.
    struct Segment: Equatable, Sendable {
        var resourceID: UUID
        var name: String
        var color: ItemColor
        /// This resource's demand for the day, in `unit`'s terms:
        /// its daily contribution once for every task it's on that day.
        var demand: Double
        /// One day of this resource — what it could deliver if it were
        /// on a single task. `demand` above this is time it doesn't have.
        var dailyCapacity: Double

        /// How much of `demand` this resource can't actually supply,
        /// i.e. the cost of being on two or more tasks at once.
        var excess: Double { max(0, demand - dailyCapacity) }
        var isOverallocated: Bool { excess > ResourceUtilization.tolerance }
    }

    /// One calendar day's column.
    struct Day: Equatable, Sendable {
        var day: Int
        /// Per-resource demand in `chart.resources` order, so a stack's
        /// colors keep the same vertical order from one day to the next
        /// instead of reshuffling wherever the allocation changes.
        var segments: [Segment]
        /// What every resource whose work calendar covers this weekday
        /// could deliver — including resources with nothing allocated,
        /// since idle capacity is still capacity. Zero on a day nobody
        /// works, which is what makes the capacity line visibly drop
        /// through every weekend.
        var capacity: Double

        var total: Double { segments.reduce(0) { $0 + $1.demand } }

        /// How much of today's demand is double-booked, summed across
        /// resources.
        ///
        /// Deliberately per-resource rather than `total - capacity`:
        /// comparing the day's aggregates hides the very thing this
        /// graph is for, because one person on two concurrent tasks
        /// while a colleague sits idle nets out to a total the team
        /// could collectively deliver — and nobody can hand half their
        /// day to someone else. Somebody being double-booked is
        /// over-allocation whatever the rest of the team is doing.
        var overAllocation: Double { segments.reduce(0) { $0 + $1.excess } }
        var isOverAllocated: Bool { overAllocation > ResourceUtilization.tolerance }
    }

    /// One resource's entry in the graph's legend.
    struct LegendEntry: Equatable, Sendable {
        var resourceID: UUID
        var name: String
        var color: ItemColor
        /// Whether this resource is double-booked on at least one day.
        var isOverallocated: Bool
    }

    var unit: ResourceUtilizationUnit
    var days: [Day]
    /// Every resource that appears in at least one day's stack, in
    /// `chart.resources` order.
    var legend: [LegendEntry]

    /// True when nothing is allocated anywhere in the graphed span, so
    /// the band can say so rather than drawing an empty axis.
    var isEmpty: Bool { legend.isEmpty }

    var peakDemand: Double { days.map(\.total).max() ?? 0 }
    var peakCapacity: Double { days.map(\.capacity).max() ?? 0 }

    /// Whether any resource is double-booked on any day.
    var hasOverAllocation: Bool { days.contains { $0.isOverAllocated } }

    /// The title strip's one-line readout of the busiest day, naming a
    /// double-booking where there is one — shared by both renderers so
    /// a printed band says exactly what the on-screen one says.
    var peakSummary: String {
        let peak = "peak \(unit.label(for: peakDemand))"
        return hasOverAllocation ? "\(peak) · over-allocated" : peak
    }

    /// The gap between horizontal gridlines: the coarsest step on the
    /// unit's own ladder that still puts about four lines across the
    /// plotted range, so the axis stays readable at any scale without
    /// the line count growing with the numbers.
    var gridStep: Double {
        let ladder = unit.gridStepLadder
        let fallback = ladder.last ?? 1
        let range = max(peakDemand, peakCapacity)
        guard range > 0 else { return unit == .hoursPerDay ? 8 : 1 }
        return ladder.first { $0 >= range / 4 } ?? fallback
    }

    /// The axis's top: the plotted range rounded up to a whole number of
    /// `gridStep`s, so the topmost gridline is also the top of the plot.
    var axisMaximum: Double {
        let range = max(peakDemand, peakCapacity)
        let step = gridStep
        guard range > 0, step > 0 else { return step }
        return (range / step).rounded(.up) * step
    }
}

extension ChartModel {
    /// Builds the utilisation series for days `0..<dayCount` (the canvas's
    /// full padded day span, so the graph runs the exact width of the
    /// chart above it).
    ///
    /// A day counts a task if the day's midpoint falls inside the task's
    /// span, which keeps a fractionally-positioned task — one dragged to
    /// land mid-column — from claiming a day it barely touches at either
    /// end.
    func resourceUtilization(unit: ResourceUtilizationUnit, dayCount: Int) -> ResourceUtilization {
        let calendar = Calendar.current
        // Only tasks carry an allocation at all (see
        // `canAllocateResources(to:)`), and one with nobody on it has no
        // demand to contribute.
        let allocatedTasks = items.filter { $0.kind == .task && !$0.resourceIDs.isEmpty }.flatMap { occurrences(of: $0) }

        var days: [ResourceUtilization.Day] = []
        days.reserveCapacity(max(0, dayCount))
        var appeared: Set<UUID> = []
        var overallocated: Set<UUID> = []

        // A holiday is a day nobody works, and leave one that resource
        // doesn't: no demand, and no capacity.
        let holidays = holidayDays
        let leave = Dictionary(uniqueKeysWithValues: resources.map { ($0.id, leaveDays(of: $0)) })
        for day in 0..<max(0, dayCount) {
            let midday = Double(day) + 0.5
            let weekday = holidays.contains(day) ? 0 : calendar.component(.weekday, from: date(forDay: Double(day)))

            // How many concurrently-running tasks each resource is on
            // today. `Set` because a duplicated allocation on one task
            // is one task's worth of work, not two.
            var taskCounts: [UUID: Int] = [:]
            for task in allocatedTasks where task.startDay <= midday && task.endDay > midday {
                for resourceID in Set(task.resourceIDs) {
                    taskCounts[resourceID, default: 0] += 1
                }
            }

            var segments: [ResourceUtilization.Segment] = []
            var capacity: Double = 0
            for resource in resources where works(resource, onDay: day, weekday: weekday, holidays: holidays,
                                                  leave: leave[resource.id] ?? []) {
                let contribution = unit.dailyContribution(of: resource)
                capacity += contribution
                guard let taskCount = taskCounts[resource.id], taskCount > 0, contribution > 0 else { continue }
                segments.append(ResourceUtilization.Segment(
                    resourceID: resource.id, name: resource.name, color: resource.color,
                    demand: contribution * Double(taskCount), dailyCapacity: contribution))
                appeared.insert(resource.id)
                if taskCount > 1 { overallocated.insert(resource.id) }
            }

            days.append(ResourceUtilization.Day(day: day, segments: segments, capacity: capacity))
        }

        let legend = resources.compactMap { resource -> ResourceUtilization.LegendEntry? in
            guard appeared.contains(resource.id) else { return nil }
            return ResourceUtilization.LegendEntry(
                resourceID: resource.id, name: resource.name, color: resource.color,
                isOverallocated: overallocated.contains(resource.id))
        }

        return ResourceUtilization(unit: unit, days: days, legend: legend)
    }

    /// The utilisation series for the whole canvas at `metrics`, which is
    /// how both renderers ask for it — `nil` when the graph is switched
    /// off, so neither has to repeat the check.
    func resourceUtilization(for metrics: ChartMetrics) -> ResourceUtilization? {
        guard showsResourceGraph else { return nil }
        return resourceUtilization(unit: resourceGraphUnit, dayCount: metrics.dayCount)
    }
}

/// Where everything inside the utilisation band sits, resolved once from
/// the chart's own metrics so the canvas (`ResourceGraphLayer`) and the
/// SVG export/print (`SVGChartRenderer.resourceGraphSVG`) place their
/// bars, gridlines, and capacity line identically — the same
/// one-shared-layout rule `ResourceBadgeLayout` follows for the resource
/// badges on a task bar.
///
/// Deliberately *not* `nonisolated`, unlike `ResourceUtilization` above:
/// everything here is expressed in terms of `ChartMetrics`, which is
/// main-actor isolated, and both consumers (the canvas layer and the SVG
/// renderer) are too. The numbers are the part that needs to travel
/// freely; the geometry only has to reach the two things that draw it.
struct ResourceGraphGeometry {
    /// Strip along the top of the band carrying the title, unit, and
    /// legend.
    static let titleHeight: CGFloat = 18
    /// Clear space kept above the tallest bar — enough that the topmost
    /// axis label, which sits just above its own gridline, clears the
    /// title strip rather than crowding it.
    static let topInset: CGFloat = 10
    /// Clear space below the baseline, inside the band.
    static let bottomInset: CGFloat = 5
    /// Font size for the axis value labels and the title strip.
    static let labelFontSize: CGFloat = 8.5
    /// Breathing room between an axis label and the edge of the panel
    /// drawn behind it.
    static let axisLabelPadding: CGFloat = 2
    /// Below this column width, the gap between adjacent bars stops
    /// being legible and the bars are drawn flush instead, merging into
    /// a filled area — the same degrade-rather-than-smear rule the
    /// header's day labels follow as the chart zooms out.
    static let minimumColumnWidthForGap: CGFloat = 6

    /// The whole band, in page coordinates.
    var band: CGRect
    /// The plotting area: the band minus its title strip and insets.
    var plot: CGRect
    var axisMaximum: Double
    var gridStep: Double
    /// The horizontal span of the page actually being drawn. The whole
    /// page on the canvas and for Copy Chart, but printing crops tightly
    /// to the items (see `ChartPicture.rect`), and a chart whose
    /// work starts well into the timeline crops away everything left of
    /// it — so the title and axis labels hang off this rather than off
    /// page zero, and stay on the page whatever the crop.
    var visibleMinX: CGFloat
    var visibleMaxX: CGFloat

    /// Where the axis value labels start.
    var axisLabelX: CGFloat { visibleMinX + 3 }
    /// Where the title strip starts.
    var titleX: CGFloat { visibleMinX + 6 }
    /// The x past which the title strip stops laying out legend chips.
    var titleTrailingLimit: CGFloat { visibleMaxX - 4 }

    /// `nil` when the band has no height, i.e. the graph is switched off.
    init?(metrics: ChartMetrics, utilization: ResourceUtilization, visibleSpan: ClosedRange<CGFloat>? = nil) {
        guard metrics.resourceGraphHeight > 0 else { return nil }
        band = CGRect(x: 0, y: metrics.resourceGraphTop,
                      width: metrics.contentWidth, height: metrics.resourceGraphHeight)
        plot = CGRect(x: 0, y: band.minY + Self.titleHeight + Self.topInset,
                      width: band.width,
                      height: max(1, band.height - Self.titleHeight - Self.topInset - Self.bottomInset))
        axisMaximum = utilization.axisMaximum
        gridStep = utilization.gridStep
        visibleMinX = visibleSpan?.lowerBound ?? band.minX
        visibleMaxX = visibleSpan?.upperBound ?? band.maxX
    }

    /// Where a value on the y axis lands vertically. Clamped, so a value
    /// past the axis maximum (which `axisMaximum` is built not to allow)
    /// could never draw outside the band.
    func y(for value: Double) -> CGFloat {
        guard axisMaximum > 0 else { return plot.maxY }
        let fraction = min(max(value / axisMaximum, 0), 1)
        return plot.maxY - plot.height * CGFloat(fraction)
    }

    /// The gridline values above the baseline, `gridStep` apart up to
    /// and including `axisMaximum`.
    var gridValues: [Double] {
        guard gridStep > 0, axisMaximum > 0 else { return [] }
        let count = max(1, Int((axisMaximum / gridStep).rounded()))
        return (1...count).map { Double($0) * gridStep }
    }

    /// The small panel of page background drawn behind an axis value
    /// label so it reads over a bar. Sits just above its own gridline,
    /// which is where the label itself is anchored.
    func axisLabelBackdrop(for text: String, value: Double) -> CGRect {
        let height = Self.labelFontSize + Self.axisLabelPadding * 2
        let width = Self.textWidth(text, size: Self.labelFontSize) + Self.axisLabelPadding * 2
        return CGRect(x: axisLabelX, y: y(for: value) - 4 - height / 2, width: width, height: height)
    }

    /// One day's full-height column.
    func columnRect(day: Int, metrics: ChartMetrics) -> CGRect {
        let inset = metrics.dayWidth >= Self.minimumColumnWidthForGap ? min(1.5, metrics.dayWidth * 0.12) : 0
        return CGRect(x: metrics.xForDay(Double(day)) + inset, y: plot.minY,
                      width: max(0.5, metrics.dayWidth - inset * 2), height: plot.height)
    }

    /// The slice of one day's column between two running stack totals.
    func segmentRect(day: Int, from lower: Double, to upper: Double, metrics: ChartMetrics) -> CGRect {
        let column = columnRect(day: day, metrics: metrics)
        let top = y(for: upper)
        let bottom = y(for: lower)
        return CGRect(x: column.minX, y: top, width: column.width, height: max(0.5, bottom - top))
    }

    /// The diagonal hatch that marks an over-allocated slice: 45° line
    /// segments, already clipped to `rect`, running bottom-left to
    /// top-right.
    ///
    /// A pattern rather than a colour wash, because a wash has to
    /// compete with whatever the resource's own badge colour happens to
    /// be — it turns muddy over a teal band, and would be outright
    /// ambiguous over the palette's pink one, which already looks red.
    /// Pre-clipped and handed back as plain segments so both renderers
    /// can draw it: the SVG export emits flat markup with no `<defs>`,
    /// so it has no `<clipPath>` or `<pattern>` to lean on.
    static func hatchLines(in rect: CGRect, spacing: CGFloat = 4) -> [(start: CGPoint, end: CGPoint)] {
        guard rect.width > 0, rect.height > 0, spacing > 0 else { return [] }
        var lines: [(start: CGPoint, end: CGPoint)] = []
        // Each line is y = (x - offset) + rect.minY; walking `offset`
        // from a full height left of the rect to its right edge sweeps
        // every line that can cross it.
        var offset = rect.minX - rect.height
        while offset <= rect.maxX {
            let startX = max(rect.minX, offset)
            let endX = min(rect.maxX, offset + rect.height)
            if endX > startX {
                lines.append((CGPoint(x: startX, y: rect.minY + (startX - offset)),
                              CGPoint(x: endX, y: rect.minY + (endX - offset))))
            }
            offset += spacing
        }
        return lines
    }

    /// Measured with `NSFont` rather than estimated from a character
    /// count, so the title strip's running left-to-right layout matches
    /// the text that actually gets drawn — the same approach
    /// `ChartMetrics.showsDailyDayNumbers` takes to decide whether a
    /// label fits. Lives here, beside the rest of the band's layout, so
    /// the canvas and the SVG export lay the strip out from one
    /// measurement rather than two.
    static func textWidth(_ text: String, size: CGFloat, weight: PlatformFont.Weight = .regular) -> CGFloat {
        let font = PlatformFont.systemFont(ofSize: size, weight: weight)
        return (text as NSString).size(withAttributes: [.font: font]).width
    }
}

/// The resource utilisation graph: a stacked bar per day, one band per
/// resource in the chart's own resource order and badge colors, against
/// a dashed step line showing what those resources could actually
/// deliver that day. Occupies the band `ChartMetrics` reserves below the
/// chart's rows, sharing the chart's exact time axis — the bar for a
/// given day sits directly under that day's column.
///
/// Drawn across the full page rather than only its own band (like
/// `GridLayer`) so every coordinate here is a page coordinate, the same
/// space `ResourceGraphGeometry` and the SVG mirror work in. Hit testing
/// is off so a click in the band still reaches `GridLayer` underneath
/// and selects the chart background, as clicking anywhere else off an
/// object does.
struct ResourceGraphLayer: View {
    let chart: ChartModel
    let metrics: ChartMetrics

    private static let gridColor = Color.gray
    private static let capacityColor = Color.orange
    private static let overAllocationColor = Color.red

    /// The band's lines and text in the theme's grid and secondary text
    /// colours, so they read on a dark page; the system's greys otherwise.
    private func gridLine(_ strength: Double) -> Color {
        (chart.theme.gridColor?.color ?? Self.gridColor).opacity(strength * chart.theme.gridStrength)
    }
    private var ink: Color { chart.theme.secondaryText?.color ?? .secondary }

    var body: some View {
        Canvas { context, _ in
            guard let utilization = chart.resourceUtilization(for: metrics),
                  let geometry = ResourceGraphGeometry(metrics: metrics, utilization: utilization) else { return }

            // Band background and the hairline that separates the graph
            // from the chart's last row.
            context.fill(Path(geometry.band), with: .color(gridLine(0.05)))
            var topBorder = Path()
            topBorder.move(to: CGPoint(x: geometry.band.minX, y: geometry.band.minY))
            topBorder.addLine(to: CGPoint(x: geometry.band.maxX, y: geometry.band.minY))
            context.stroke(topBorder, with: .color(gridLine(0.35)), lineWidth: 1)

            drawTitleStrip(in: &context, geometry: geometry, utilization: utilization)
            guard !utilization.isEmpty else {
                context.draw(Text("No resources allocated")
                    .font(.system(size: ResourceGraphGeometry.labelFontSize))
                    .foregroundStyle(ink.opacity(0.6)),
                             at: CGPoint(x: geometry.titleX, y: geometry.plot.midY), anchor: .leading)
                return
            }

            // Gridlines under the bars, their labels over them: a bar
            // starts at day zero, exactly where the labels sit, so
            // drawn underneath they'd be buried by the first column.
            drawGridLines(in: &context, geometry: geometry)
            drawBars(in: &context, geometry: geometry, utilization: utilization)
            drawCapacityLine(in: &context, geometry: geometry, utilization: utilization)
            drawAxisLabels(in: &context, geometry: geometry, utilization: utilization)
        }
        .allowsHitTesting(false)
    }

    /// Title, unit, peak readout, and a color chip per resource in the
    /// graph. Laid out left to right from the page's leading edge and
    /// truncated at whatever the page's width actually allows, so a
    /// heavily zoomed-out (and therefore narrow) chart drops legend
    /// entries rather than drawing them off the page.
    private func drawTitleStrip(in context: inout GraphicsContext,
                                geometry: ResourceGraphGeometry,
                                utilization: ResourceUtilization) {
        let baseline = geometry.band.minY + ResourceGraphGeometry.titleHeight / 2
        var x = geometry.titleX

        let title = "Resource Utilisation (\(utilization.unit.axisTitle))"
        context.draw(Text(title)
            .font(.system(size: ResourceGraphGeometry.labelFontSize, weight: .semibold))
            .foregroundStyle(ink),
                     at: CGPoint(x: x, y: baseline), anchor: .leading)
        x += ResourceGraphGeometry.textWidth(title, size: ResourceGraphGeometry.labelFontSize, weight: .semibold) + 10

        if !utilization.isEmpty {
            let peak = utilization.peakSummary
            context.draw(Text(peak)
                .font(.system(size: ResourceGraphGeometry.labelFontSize))
                .foregroundStyle(utilization.hasOverAllocation ? Self.overAllocationColor : ink),
                         at: CGPoint(x: x, y: baseline), anchor: .leading)
            x += ResourceGraphGeometry.textWidth(peak, size: ResourceGraphGeometry.labelFontSize) + 12
        }

        let chipSize: CGFloat = 6
        for entry in utilization.legend {
            let width = chipSize + 3 + ResourceGraphGeometry.textWidth(entry.name, size: ResourceGraphGeometry.labelFontSize)
            guard x + width <= geometry.titleTrailingLimit else { break }
            let chip = CGRect(x: x, y: baseline - chipSize / 2, width: chipSize, height: chipSize)
            context.fill(Path(roundedRect: chip, cornerRadius: 1.5), with: .color(entry.color.color))
            context.draw(Text(entry.name)
                .font(.system(size: ResourceGraphGeometry.labelFontSize))
                .foregroundStyle(ink),
                         at: CGPoint(x: chip.maxX + 3, y: baseline), anchor: .leading)
            x += width + 9
        }
    }

    /// Horizontal value gridlines and the baseline.
    private func drawGridLines(in context: inout GraphicsContext, geometry: ResourceGraphGeometry) {
        for value in geometry.gridValues {
            let y = geometry.y(for: value)
            var line = Path()
            line.move(to: CGPoint(x: geometry.plot.minX, y: y))
            line.addLine(to: CGPoint(x: geometry.plot.maxX, y: y))
            context.stroke(line, with: .color(gridLine(0.18)), lineWidth: 0.5)
        }

        var baseline = Path()
        baseline.move(to: CGPoint(x: geometry.plot.minX, y: geometry.plot.maxY))
        baseline.addLine(to: CGPoint(x: geometry.plot.maxX, y: geometry.plot.maxY))
        context.stroke(baseline, with: .color(gridLine(0.4)), lineWidth: 0.75)
    }

    /// Each gridline's value, drawn over the bars on a small panel of
    /// page background so it stays readable whether it lands on a bar
    /// or on empty plot.
    private func drawAxisLabels(in context: inout GraphicsContext,
                                geometry: ResourceGraphGeometry,
                                utilization: ResourceUtilization) {
        for value in geometry.gridValues {
            let text = utilization.unit.label(for: value)
            let backdrop = geometry.axisLabelBackdrop(for: text, value: value)
            context.fill(Path(roundedRect: backdrop, cornerRadius: 2),
                         with: .color((chart.theme.pageBackground?.color ?? Color.pageBackground).opacity(0.75)))
            context.draw(Text(text)
                .font(.system(size: ResourceGraphGeometry.labelFontSize))
                .foregroundStyle(ink),
                         at: CGPoint(x: backdrop.minX + ResourceGraphGeometry.axisLabelPadding,
                                     y: backdrop.midY), anchor: .leading)
        }
    }

    /// One stacked bar per day. A resource that's double-booked gets a
    /// red hatch over the top of *its own* band — the part of its demand
    /// it can't supply — rather than over the top of the whole stack,
    /// which would point the finger at whichever resource happened to
    /// be stacked last.
    private func drawBars(in context: inout GraphicsContext,
                          geometry: ResourceGraphGeometry,
                          utilization: ResourceUtilization) {
        // A folded weekend has no column to stand in.
        for day in utilization.days where !day.segments.isEmpty && !metrics.axis.isHidden(day.day) {
            var running: Double = 0
            for segment in day.segments {
                let top = running + segment.demand
                let rect = geometry.segmentRect(day: day.day, from: running, to: top, metrics: metrics)
                context.fill(Path(rect), with: .color(segment.color.color.opacity(0.85)))

                if segment.isOverallocated {
                    let excess = geometry.segmentRect(day: day.day, from: top - segment.excess, to: top,
                                                      metrics: metrics)
                    var hatch = Path()
                    for line in ResourceGraphGeometry.hatchLines(in: excess) {
                        hatch.move(to: line.start)
                        hatch.addLine(to: line.end)
                    }
                    context.stroke(hatch, with: .color(Self.overAllocationColor.opacity(0.9)), lineWidth: 1)
                    context.stroke(Path(excess), with: .color(Self.overAllocationColor.opacity(0.9)),
                                   lineWidth: 0.75)
                }
                running = top
            }
        }
    }

    /// What the project's resources could deliver each day, as a dashed
    /// step line. It drops to the baseline across every day nobody
    /// works, so a bar standing over a weekend reads as the exception it
    /// is.
    private func drawCapacityLine(in context: inout GraphicsContext,
                                  geometry: ResourceGraphGeometry,
                                  utilization: ResourceUtilization) {
        guard utilization.peakCapacity > 0 else { return }
        var line = Path()
        for day in utilization.days {
            let y = geometry.y(for: day.capacity)
            let startX = metrics.xForDay(Double(day.day))
            let endX = metrics.xForDay(Double(day.day + 1))
            if day.day == utilization.days.first?.day {
                line.move(to: CGPoint(x: startX, y: y))
            } else {
                line.addLine(to: CGPoint(x: startX, y: y))
            }
            line.addLine(to: CGPoint(x: endX, y: y))
        }
        context.stroke(line, with: .color(Self.capacityColor.opacity(0.8)),
                       style: StrokeStyle(lineWidth: 1, dash: [3, 2]))
    }
}
