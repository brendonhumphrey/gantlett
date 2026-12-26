import Foundation
import CoreGraphics
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// A table of names down the left of the page (see "Label
/// column" in docs/spec/presentation-output.md): each row's schedule
/// items by name, indented by nesting, with the label details as columns
/// of their own. Laid out once here for the canvas, which freezes it at the
/// window's left edge, and the SVG renderer, which puts it at the picture's
/// left edge, so the two draw the same table.
nonisolated struct LabelColumnLayout: Equatable {
    static let maxNameWidth: CGFloat = 240
    static let minNameWidth: CGFloat = 80
    /// The page between the column and the chart's first day, so a
    /// milestone on that day (centred on it) isn't half hidden.
    static let gap: CGFloat = 16
    /// The widest a Name column set by hand can be.
    static let maxSetWidth: Double = 480

    /// A width set by hand, within 80 to 480 points.
    nonisolated static func clampedWidth(_ width: Double) -> Double {
        min(maxSetWidth, max(Double(minNameWidth), width))
    }
    static let indent: CGFloat = 14
    static let padding: CGFloat = 10

    struct Column: Equatable {
        var title: String
        var width: CGFloat
        /// Names read from the left; figures line up on the right.
        var leading: Bool
    }

    struct Row: Equatable {
        var row: Int
        var name: String
        var depth: Int
        var isSummary: Bool
        var itemIDs: [UUID]
        /// One per detail column, after the name.
        var details: [String]
    }

    var columns: [Column]
    var rows: [Row]
    var nameSize: CGFloat
    var detailSize: CGFloat
    var fontFamily: String?

    var width: CGFloat { columns.reduce(0) { $0 + $1.width } }

    /// Nil when the chart isn't showing its label column.
    init?(chart: ChartModel, metrics: ChartMetrics) {
        guard chart.page.showsLabelColumn else { return nil }
        let nameSize = (12 * chart.theme.textScale).rounded()
        let detailSize = (11 * chart.theme.textScale).rounded()
        self.nameSize = nameSize
        self.detailSize = detailSize
        fontFamily = chart.theme.fontFamily

        let page = chart.page
        var detailTitles: [String] = []
        if page.labelShowsDates { detailTitles += ["Start", "Finish"] }
        if page.labelShowsDuration { detailTitles.append("Duration") }
        if page.labelShowsProgress { detailTitles.append("% Complete") }

        let scheduled = chart.items.filter { $0.kind.hasLabelPlacement && !metrics.folding.isHidden($0.id) }
        let dayFormat = Date.FormatStyle.dateTime.day().month(.abbreviated)
        var rows: [Row] = []
        for row in 0..<metrics.rowCount {
            let here = scheduled.filter { $0.row == row }
                .sorted { $0.startDay != $1.startDay ? $0.startDay < $1.startDay : false }
            guard let first = here.first else { continue }
            var details: [String] = []
            let start = here.map(\.startDay).min() ?? first.startDay
            let lastDay = here.map { item in
                item.kind == .milestone || item.durationDays <= 0
                    ? chart.seriesEnd(of: item).rounded(.down) : chart.seriesEnd(of: item).rounded(.up) - 1
            }.max() ?? first.startDay
            for title in detailTitles {
                switch title {
                case "Start": details.append(chart.date(forDay: start).formatted(dayFormat))
                case "Finish": details.append(chart.date(forDay: lastDay).formatted(dayFormat))
                case "Duration":
                    if here.count == 1, first.kind != .milestone {
                        let days = (first.durationDays * 10).rounded() / 10
                        details.append(days == days.rounded() ? "\(Int(days))d" : "\(days)d")
                    } else {
                        details.append("")
                    }
                default:
                    details.append(here.count == 1 && first.kind != .milestone
                                   ? "\(Int(min(100, max(0, first.percentComplete)).rounded()))%" : "")
                }
            }
            rows.append(Row(row: row, name: here.map(\.name).joined(separator: ", "),
                            depth: Self.depth(of: first, in: chart), isSummary: first.kind == .summary,
                            itemIDs: here.map(\.id), details: details))
        }

        let nameWidth = rows.map { row in
            Self.textWidth(row.name, size: nameSize, semibold: row.isSummary) + CGFloat(row.depth) * Self.indent
        }.max() ?? 0
        // A width set by hand wins; otherwise the longest name, within bounds.
        let automatic = min(Self.maxNameWidth, max(Self.minNameWidth, nameWidth + Self.padding * 2))
        var columns = [Column(title: "Name",
                              width: chart.page.labelColumnWidth.map { CGFloat(Self.clampedWidth($0)) } ?? automatic,
                              leading: true)]
        for (index, title) in detailTitles.enumerated() {
            let widest = rows.map { Self.textWidth($0.details[index], size: detailSize, semibold: false) }.max() ?? 0
            let heading = Self.textWidth(title, size: detailSize, semibold: true)
            columns.append(Column(title: title, width: (max(widest, heading) + Self.padding * 2).rounded(.up), leading: false))
        }
        self.columns = columns
        self.rows = rows
    }

    /// How deeply `item` is nested under summaries.
    private static func depth(of item: GanttItem, in chart: ChartModel) -> Int {
        var depth = 0
        var parent = item.parentID
        var seen: Set<UUID> = []
        while let id = parent, seen.insert(id).inserted, let next = chart.item(withID: id) {
            depth += 1
            parent = next.parentID
        }
        return depth
    }

    static func textWidth(_ text: String, size: CGFloat, semibold: Bool) -> CGFloat {
        ResourceGraphGeometry.textWidth(text, size: size, weight: semibold ? .semibold : .regular).rounded(.up)
    }

    /// `row`'s name as it fits its column, ending in "…" when it doesn't.
    func fittedName(_ row: Row) -> String {
        let room = columns[0].width - Self.padding * 2 - CGFloat(row.depth) * Self.indent
        guard Self.textWidth(row.name, size: nameSize, semibold: row.isSummary) > room else { return row.name }
        var characters = Array(row.name)
        while !characters.isEmpty {
            characters.removeLast()
            let candidate = String(characters).trimmingCharacters(in: .whitespaces) + "…"
            if Self.textWidth(candidate, size: nameSize, semibold: row.isSummary) <= room { return candidate }
        }
        return ""
    }

    /// Where each column starts, from the column's own left edge.
    var columnOffsets: [CGFloat] {
        var x: CGFloat = 0
        return columns.map { column in
            defer { x += column.width }
            return x
        }
    }
}
