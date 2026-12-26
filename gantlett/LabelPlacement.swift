import Foundation
import CoreGraphics
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// Where a schedule item's label goes (see "Label placement" in
/// docs/spec/presentation-output.md). On an item, Automatic means "as the
/// chart's default says"; as the chart's default, it means inside a
/// task's bar when the label fits there at full size and beside it when
/// it doesn't, and above a milestone or summary.
nonisolated enum LabelPosition: String, Codable, CaseIterable, Identifiable, Sendable {
    case automatic, inside, beside, before, hidden

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .automatic: "Automatic"
        case .inside: "Inside"
        case .beside: "Beside"
        case .before: "Before"
        case .hidden: "Hidden"
        }
    }
}

extension PrimitiveKind {
    /// The kinds whose label can be placed: the schedule items.
    var hasLabelPlacement: Bool { self == .task || self == .milestone || self == .summary }
}

extension GanttItem {
    /// The label as drawn: the name, then whichever details the chart
    /// adds after it ("Design · 21 Sep – 4 Oct · 14d · 60%").
    func labelText(in chart: ChartModel) -> String {
        // With the label column showing, the details are its columns.
        guard kind.hasLabelPlacement, !chart.page.showsLabelColumn else { return name }
        var parts = [name]
        let page = chart.page
        if page.labelShowsDates {
            let format = Date.FormatStyle.dateTime.day().month(.abbreviated)
            let start = chart.date(forDay: startDay).formatted(format)
            // A bar's dates name the last day worked, not the midnight after it.
            let end = chart.seriesEnd(of: self)
            let lastDay = kind == .milestone ? end : max(startDay, end.rounded(.up) - 1)
            let finish = chart.date(forDay: lastDay).formatted(format)
            parts.append(start == finish ? start : "\(start) – \(finish)")
        }
        if page.labelShowsDuration, kind != .milestone {
            let days = (durationDays * 10).rounded() / 10
            parts.append(days == days.rounded() ? "\(Int(days))d" : "\(days)d")
        }
        if page.labelShowsProgress, kind != .milestone {
            parts.append("\(Int(min(100, max(0, percentComplete)).rounded()))%")
        }
        return parts.joined(separator: " · ")
    }
}

/// Where a task's, milestone's, or summary's label is drawn, and what it
/// says, worked out once for the canvas, the SVG renderer, and the
/// picture's crop, so none of them can disagree.
nonisolated struct LabelPlacement: Equatable {
    static func == (lhs: LabelPlacement, rhs: LabelPlacement) -> Bool {
        lhs.spot == rhs.spot && lhs.text == rhs.text && lhs.rect == rhs.rect
            && lhs.style.color == rhs.style.color && lhs.style.nsFont == rhs.style.nsFont
    }

    enum Spot: Equatable {
        /// In a task's bar, shrinking to 40% and then ending in "…".
        case inside
        /// After the bar's end, or the shape's (and its marker chips).
        case beside
        /// Before the bar's start.
        case before
        /// Centred above a milestone or summary.
        case above
        case hidden
    }

    static let gap: CGFloat = 6
    /// The width an above-the-shape label is centred in.
    static let aboveWidth: CGFloat = 160

    var spot: Spot
    var text: String
    /// Where an outside label sits: beside, before, or above. Nil inside
    /// (the bar is its rect) and hidden.
    var rect: CGRect?
    /// The label's own style, in the beside colour when it's outside a
    /// task's bar, since it no longer sits on the fill.
    var style: LabelStyle

    /// Nil for kinds whose labels aren't placed (decorations). `topLimit`
    /// is the top of the chart's first row, which a label above its shape
    /// never rises past into the date header. `leftLimit` is where the
    /// chart's days begin: a label never runs off the page there, one above
    /// its shape moving along and one before it going beside. `deadlineX` is
    /// where the item's deadline is marked, which a label beside steps past.
    /// `seriesEndX` is where the last occurrence of a repeating item ends: a
    /// label beside goes after them all, and one that doesn't fit inside goes
    /// before the first if it can.
    init?(item: GanttItem, rect: CGRect, chart: ChartModel, topLimit: CGFloat = -.greatestFiniteMagnitude,
          leftLimit: CGFloat = -.greatestFiniteMagnitude, deadlineX: CGFloat? = nil, seriesEndX: CGFloat? = nil) {
        guard item.kind.hasLabelPlacement else { return nil }
        let theme = chart.theme
        text = item.labelText(in: chart)
        style = item.labelStyle(in: theme)
        let chosen = item.labelPosition ?? .automatic
        // With the label column showing, it carries the labels of every
        // item left on Automatic, and their bars go quiet.
        let position = chosen != .automatic ? chosen : chart.page.showsLabelColumn ? .hidden : chart.page.labelPosition
        let chips = MarkerChipLayout(markers: chart.showsMarkers ? chart.appliedMarkers(for: item) : [],
                                     kind: item.kind, barSize: rect.size)
        let width = Self.textWidth(text, style: style)
        let height = Self.lineHeight(style)

        switch item.kind {
        case .task:
            let badges = ResourceBadgeLayout(resources: chart.assignedResources(for: item), barSize: rect.size)
            let room = rect.width - 16 - badges.stripWidth - chips.stripWidth
            switch position {
            case .automatic: spot = width <= room ? .inside : seriesEndX == nil ? .beside : .before
            case .inside: spot = .inside
            case .beside: spot = .beside
            case .before: spot = .before
            case .hidden: spot = .hidden
            }
            if spot == .beside || spot == .before, item.textColor == nil {
                style.color = GanttItem.besideLabelColor(in: theme)
            }
        default:
            switch position {
            case .automatic, .inside: spot = .above
            case .beside: spot = .beside
            case .before: spot = .before
            case .hidden: spot = .hidden
            }
        }

        if spot == .before, rect.minX - Self.gap - width < leftLimit { spot = .beside }

        let trailing = item.kind == .task || chips.isInside ? 0 : chips.stripWidth
        switch spot {
        case .beside:
            var x = max(rect.maxX, seriesEndX ?? rect.maxX) + Self.gap + trailing
            let reach = DeadlineMark.triangleWidth / 2 + DeadlineMark.halo
            if let deadlineX, deadlineX + reach > x, deadlineX - reach < x + width { x = deadlineX + reach + Self.gap / 2 }
            self.rect = CGRect(x: x, y: rect.midY - height / 2, width: width, height: height)
        case .before:
            self.rect = CGRect(x: rect.minX - Self.gap - width, y: rect.midY - height / 2, width: width, height: height)
        case .above:
            // Where these labels have always sat, widened for a long one.
            let aboveWidth = max(Self.aboveWidth, width)
            let top = max(rect.minY - 12 - 7, topLimit)
            // In the top row the header leaves less than a line's room: the
            // label is centred in what there is, rather than running down
            // into its own shape.
            let height = top > topLimit ? 14 : min(14, max(8, rect.minY - 1 - top))
            self.rect = rect.midX - width / 2 < leftLimit
                ? CGRect(x: leftLimit, y: top, width: width, height: height)
                : CGRect(x: rect.midX - aboveWidth / 2, y: top, width: aboveWidth, height: height)
        case .inside, .hidden:
            self.rect = nil
        }
    }

    /// The same, where the item stands on the page.
    init?(item: GanttItem, chart: ChartModel, metrics: ChartMetrics) {
        self.init(item: item, rect: metrics.resolvedRect(for: item, in: chart), chart: chart,
                  topLimit: metrics.gridTop, leftLimit: metrics.labelLeftLimit,
                  deadlineX: DeadlineMark.x(for: item, chart: chart, metrics: metrics),
                  seriesEndX: metrics.seriesEndX(of: item, in: chart))
    }

    /// Where each named time bar's label goes: beside its line, on either
    /// side, as near the top as there's room clear of the other time bars
    /// and of whatever stands in the rows there.
    static func timeBarLabels(in chart: ChartModel, metrics: ChartMetrics) -> [UUID: CGRect] {
        let bars = chart.items.enumerated().filter { $0.element.kind == .timeBar }
            .sorted { ($0.element.startDay, $0.offset) < ($1.element.startDay, $1.offset) }.map(\.element)
        guard bars.contains(where: { !$0.name.isEmpty }) else { return [:] }

        // Only the rows near the top are looked at: a label far down its
        // line isn't read as its name.
        let top = metrics.gridTop + 2, bottom = top + 8 * metrics.rowHeight
        let lines = bars.map { metrics.rect(for: $0) }
        var taken: [CGRect] = []
        // A box is meant to have things drawn across it.
        for item in chart.items where item.kind != .timeBar && item.kind != .box && !metrics.folding.isHidden(item.id) {
            let rect = metrics.resolvedRect(for: item, in: chart)
            let bounds = SVGChartRenderer.rotatedBounds(of: rect, degrees: item.rotation)
            guard bounds.minY <= bottom + metrics.rowHeight, bounds.maxY >= top else { continue }
            taken.append(bounds)
            taken += metrics.laterOccurrences(of: item, in: chart).map(\.rect)
            if let placed = LabelPlacement(item: item, rect: rect, chart: chart, topLimit: metrics.gridTop, leftLimit: metrics.labelLeftLimit,
                                           deadlineX: DeadlineMark.x(for: item, chart: chart, metrics: metrics),
                                           seriesEndX: metrics.seriesEndX(of: item, in: chart)),
               let label = placed.rect, !placed.text.isEmpty {
                // Just the words, not the wider span a short label above its
                // shape is centred in.
                let width = min(label.width, textWidth(placed.text, style: placed.style))
                taken.append(CGRect(x: label.midX - width / 2, y: label.minY, width: width, height: label.height))
            }
        }
        func isClear(_ rect: CGRect, of others: [CGRect]) -> Bool {
            !others.contains { $0.insetBy(dx: -2, dy: 0).intersects(rect) }
        }
        var labels: [UUID: CGRect] = [:]
        for (bar, line) in zip(bars, lines) where !bar.name.isEmpty {
            let style = bar.labelStyle(in: chart.theme)
            let size = CGSize(width: textWidth(bar.name, style: style) + 4, height: lineHeight(style))
            var spots: [CGRect] = []
            var y = top
            while y + size.height <= bottom {
                for x in [line.maxX + 3, line.minX - 3 - size.width]
                where x >= metrics.leadingWidth && x + size.width <= metrics.contentWidth {
                    spots.append(CGRect(origin: CGPoint(x: x, y: y), size: size))
                }
                y += size.height + 2
            }
            // Clear of everything if it can be; failing that, across another
            // bar's line; failing that, wherever it covers least.
            func covered(_ rect: CGRect) -> CGFloat {
                taken.reduce(0) { sum, other in
                    let both = other.intersection(rect)
                    return both.isNull ? sum : sum + both.width * both.height
                }
            }
            let clear = spots.filter { isClear($0, of: taken) }
            let label = clear.first { isClear($0, of: lines) } ?? clear.first ?? spots.min { covered($0) < covered($1) }
                ?? CGRect(origin: CGPoint(x: line.maxX + 3, y: top), size: size)
            labels[bar.id] = label
            taken.append(label)
        }
        return labels
    }

    /// `text`'s width on one line in `style`.
    static func textWidth(_ text: String, style: LabelStyle) -> CGFloat {
        (text as NSString).size(withAttributes: [.font: style.nsFont]).width.rounded(.up)
    }

    static func lineHeight(_ style: LabelStyle) -> CGFloat {
        let font = style.nsFont
        return (font.ascender - font.descender + max(font.leading, 0)).rounded(.up)
    }

    /// `text` shortened with a trailing "…" to fit `maxWidth` in `style`,
    /// for an inside label that still doesn't fit at 40% of its size.
    static func truncated(_ text: String, style: LabelStyle, maxWidth: CGFloat) -> String {
        guard textWidth(text, style: style) > maxWidth else { return text }
        var characters = Array(text)
        while !characters.isEmpty {
            characters.removeLast()
            let candidate = String(characters).trimmingCharacters(in: .whitespaces) + "…"
            if textWidth(candidate, style: style) <= maxWidth { return candidate }
        }
        return ""
    }
}

extension GanttItem {
    /// The colour a label beside its shape takes: the theme's secondary
    /// text colour (see `defaultTextColor(in:)`).
    static func besideLabelColor(in theme: ChartTheme) -> ItemColor {
        theme.secondaryText ?? ItemColor(red: 0.56, green: 0.56, blue: 0.58, opacity: 1)
    }
}
