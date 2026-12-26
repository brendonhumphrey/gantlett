import SwiftUI

// Deadlines: the day an item must be finished by, checked against the plan
// but never moving it. See docs/spec/deadlines.md.

/// How an item stands against its deadline.
nonisolated struct DeadlineStatus: Equatable, Sendable {
    /// Calendar days past the deadline; negative with days to spare.
    var daysPast: Double

    /// The same half day a baseline's variance allows, dates being whole.
    var isMissed: Bool { daysPast > BaselineVariance.tolerance }

    /// "On the day", "4 days to spare", or "Missed by 2 days".
    var description: String {
        guard abs(daysPast) > BaselineVariance.tolerance else { return "On the day" }
        let whole = Int(abs(daysPast).rounded())
        let days = "\(whole) \(whole == 1 ? "day" : "days")"
        return isMissed ? "Missed by \(days)" : "\(days) to spare"
    }
}

nonisolated extension PrimitiveKind {
    /// The kinds with a finish to hold to a date, as for a baseline.
    var canHaveDeadline: Bool { canBaseline }
}

nonisolated extension ChartModel {
    /// The day an item's deadline names, as an offset on this chart.
    /// Counted between calendar days, since a project can start partway
    /// through one.
    func deadlineDay(for item: GanttItem) -> Double? {
        guard item.kind.canHaveDeadline, let deadline = item.deadline else { return nil }
        let calendar = Calendar.current
        return calendar.dateComponents([.day], from: calendar.startOfDay(for: projectStart),
                                       to: calendar.startOfDay(for: deadline)).day.map(Double.init)
    }

    /// Whether an item meets its deadline: the one answer the canvas,
    /// pictures, inspector, and assistant all give. A milestone is judged
    /// on its own day, anything else on its last day worked, and a series on
    /// its last occurrence.
    func deadlineStatus(for item: GanttItem) -> DeadlineStatus? {
        guard let day = deadlineDay(for: item) else { return nil }
        return DeadlineStatus(daysPast: seriesEnd(of: item) - (item.kind == .milestone ? 0 : 1) - day)
    }

    /// The items that miss their deadlines, hidden ones too.
    var missedDeadlineIDs: Set<UUID> {
        Set(items.filter { deadlineStatus(for: $0)?.isMissed ?? false }.map(\.id))
    }

    /// The latest each task and milestone can start with its own deadline
    /// met, and that of every summary it's in. A summary's holds to the
    /// midnight ending the day, for milestones too, as the summary's own
    /// finish does. Only items held by one are listed.
    func deadlineLatestStarts() -> [UUID: Double] {
        guard items.contains(where: { $0.deadline != nil }) else { return [:] }
        let index = Dictionary(items.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        var latest: [UUID: Double] = [:]
        for item in items where item.isConnectable {
            var limits: [Double] = []
            // A series has to be over by then, not just its first occurrence.
            let length = seriesEnd(of: item) - item.startDay
            if let day = deadlineDay(for: item) {
                limits.append(item.kind == .milestone ? day - length : day + 1 - length)
            }
            var seen: Set<UUID> = [item.id]
            var next = item.parentID
            while let id = next, seen.insert(id).inserted, let parent = index[id] {
                if parent.kind == .summary, let day = deadlineDay(for: parent) { limits.append(day + 1 - length) }
                next = parent.parentID
            }
            if let limit = limits.min() { latest[item.id] = limit }
        }
        return latest
    }

    /// Sets an item's deadline to a day, or removes it with nil.
    mutating func setDeadline(_ date: Date?, for id: UUID) {
        guard let index = items.firstIndex(where: { $0.id == id }), items[index].kind.canHaveDeadline else { return }
        items[index].deadline = date.map { Calendar.current.startOfDay(for: $0) }
    }
}

/// One deadline as the page draws it: an upright line at the end of its
/// day with a triangle at the top, and once missed a dashed line on to the
/// item's end. Worked out here once for the canvas and the SVG renderer.
struct DeadlineMark: Equatable, Identifiable {
    var id: UUID
    var x: CGFloat
    var top: CGFloat
    var bottom: CGFloat
    var isMissed: Bool
    /// Where the item ends, for a missed one's dashed line.
    var endX: CGFloat

    static let triangleWidth: CGFloat = 8
    static let triangleHeight: CGFloat = 6
    static let lineWidth: CGFloat = 1.5
    /// How far the page's colour shows round the mark, on each side.
    static let halo: CGFloat = 1
    static let dash: [CGFloat] = [3, 2]

    /// The halo's extent, which the picture's crop takes in.
    var rect: CGRect {
        let half = Self.triangleWidth / 2 + Self.halo
        let right = isMissed ? max(x + half, endX) : x + half
        return CGRect(x: x - half, y: top - Self.halo, width: right - x + half, height: bottom - top + 2 * Self.halo)
    }

    var triangle: [CGPoint] {
        [CGPoint(x: x - Self.triangleWidth / 2, y: top), CGPoint(x: x + Self.triangleWidth / 2, y: top),
         CGPoint(x: x, y: top + Self.triangleHeight)]
    }
    /// The upright, from the triangle's point.
    var stem: (from: CGPoint, to: CGPoint) {
        (CGPoint(x: x, y: top + Self.triangleHeight), CGPoint(x: x, y: bottom))
    }
    /// A missed deadline's line on to the item's end, if there's room for one.
    var overrun: (from: CGPoint, to: CGPoint)? {
        let start = x + Self.triangleWidth / 2, y = top + Self.triangleHeight / 2
        guard isMissed, endX > start + 1 else { return nil }
        return (CGPoint(x: start, y: y), CGPoint(x: endX, y: y))
    }

    static func color(isMissed: Bool, theme: ChartTheme) -> ItemColor {
        isMissed ? CriticalPathAnalysis.highlightColor : GanttItem.besideLabelColor(in: theme)
    }
    static func haloColor(theme: ChartTheme) -> ItemColor {
        theme.pageBackground ?? ItemColor(red: 1, green: 1, blue: 1, opacity: 1)
    }

    /// Where an item's deadline is drawn across the page: the end of its
    /// day, or the page's left edge for one before the project begins.
    static func x(for item: GanttItem, chart: ChartModel, metrics: ChartMetrics) -> CGFloat? {
        chart.deadlineDay(for: item).map {
            max(metrics.xForDay($0 + 1), metrics.leadingWidth + triangleWidth / 2 + halo)
        }
    }

    /// The marks for every deadline seen: all of those on items in view,
    /// and the missed ones hidden in a collapsed summary, on its bar's row.
    /// `itemIDs` restricts them to a selection, whose summaries still speak
    /// for what they hide.
    static func marks(for chart: ChartModel, metrics: ChartMetrics, itemIDs: Set<UUID>? = nil) -> [DeadlineMark] {
        chart.items.compactMap { item in
            guard let status = chart.deadlineStatus(for: item), let x = x(for: item, chart: chart, metrics: metrics),
                  itemIDs?.contains(metrics.folding.shown(item.id)) ?? true,
                  !metrics.folding.filteredOut.contains(item.id), status.isMissed || !metrics.folding.isHidden(item.id) else { return nil }
            let seen = chart.item(withID: metrics.folding.shown(item.id)) ?? item
            let rowTop = metrics.yForRow(metrics.folding.row(of: item))
            // A milestone's or summary's label sits above its shape, so
            // their marks start at the shape rather than run through it.
            let top = seen.kind == .task ? rowTop + 1 : max(rowTop + 1, metrics.rect(for: seen).minY - 4)
            return DeadlineMark(id: item.id, x: x, top: top, bottom: rowTop + metrics.rowHeight - 1,
                                isMissed: status.isMissed, endX: metrics.xForDay(chart.seriesEnd(of: item)))
        }
    }
}

/// Every deadline on the chart, over the items, and taking no clicks.
struct DeadlineLayer: View, Equatable {
    let marks: [DeadlineMark]
    let theme: ChartTheme

    var body: some View {
        Canvas { context, _ in
            let halo = GraphicsContext.Shading.color(DeadlineMark.haloColor(theme: theme).color)
            for mark in marks {
                let ink = GraphicsContext.Shading.color(DeadlineMark.color(isMissed: mark.isMissed, theme: theme).color)
                let width = DeadlineMark.lineWidth
                var stem = Path()
                stem.move(to: mark.stem.from)
                stem.addLine(to: mark.stem.to)
                var triangle = Path()
                triangle.addLines(mark.triangle)
                triangle.closeSubpath()
                var overrun = Path()
                if let line = mark.overrun {
                    overrun.move(to: line.from)
                    overrun.addLine(to: line.to)
                }
                context.stroke(overrun, with: halo, lineWidth: width + 2 * DeadlineMark.halo)
                context.stroke(stem, with: halo, lineWidth: width + 2 * DeadlineMark.halo)
                context.stroke(triangle, with: halo, lineWidth: 1 + 2 * DeadlineMark.halo)
                context.stroke(overrun, with: ink, style: StrokeStyle(lineWidth: width, dash: DeadlineMark.dash))
                context.stroke(stem, with: ink, lineWidth: width)
                context.fill(triangle, with: mark.isMissed ? ink : halo)
                context.stroke(triangle, with: ink, lineWidth: 1)
            }
        }
        .allowsHitTesting(false)
    }
}
