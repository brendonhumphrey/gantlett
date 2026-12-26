import Foundation
import CoreGraphics
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// What looks wrong with a chart's design, worked out by the app so the
/// assistant can explain and fix it (see docs/spec/design-review.md). A
/// model reading coordinates can't reliably see that two labels overlap or
/// that a blue is nearly the theme's blue; this can. Deterministic, and the
/// same on both platforms, so the port's `designReview*` tests pin the same
/// findings.
nonisolated struct DesignReview: Equatable, Sendable {
    /// Beyond this, the rest are counted rather than listed, so an untidy
    /// chart can't crowd out the rest of the assistant's chart state.
    static let limit = 25
    /// How far an unanchored annotation can sit from every schedule item
    /// before it reads as anchored to nothing: the distance anchoring itself
    /// uses for "no longer glued".
    static let strandedDistance: CGFloat = 180
    /// A custom colour this near a palette slot (0–100, see `colorDistance`)
    /// is almost certainly meant to be that slot.
    static let nearPalette = 8.0
    /// This many different custom colours and the chart has stopped reading
    /// as one palette.
    static let manyCustomColours = 3
    /// Overlaps narrower than this are items meeting, not hiding each other.
    static let overlapTolerance: CGFloat = 2

    enum Kind: String, Sendable, CaseIterable {
        case labelCollision, labelTruncated, offPalette, manyCustomColours, unanchored, overlappingBars, emptyRows, tooManyFonts
    }

    struct Finding: Equatable, Sendable {
        var kind: Kind
        /// The items it concerns, in chart order.
        var itemIDs: [UUID]
        /// What's wrong, in plain words.
        var detail: String
        /// What would fix it, in terms of the assistant's operations.
        var fix: String
    }

    var findings: [Finding] = []
    /// How many findings there were beyond `limit`.
    var omitted = 0

    init() {}

    init(chart: ChartModel) {
        // The whole chart, whatever a filter shows of it just now.
        var chart = chart
        chart.filter = nil
        let metrics = ChartMetrics.compute(for: chart, zoom: chart.zoom, rowScale: chart.rowScale)
        // Reviewed as seen: what a collapsed summary hides collides with nothing.
        chart.items.removeAll { metrics.folding.isHidden($0.id) }
        let rects = Dictionary(uniqueKeysWithValues: chart.items.map { ($0.id, metrics.resolvedRect(for: $0, in: chart)) })
        let order = Dictionary(uniqueKeysWithValues: chart.items.enumerated().map { ($1.id, $0) })
        var all: [Finding] = []
        all += Self.labelFindings(chart, rects: rects, metrics: metrics)
        all += Self.colourFindings(chart)
        all += Self.unanchoredFindings(chart, rects: rects)
        all += Self.overlapFindings(chart, rects: rects)
        all += Self.gapFindings(chart)
        all += Self.fontFindings(chart)
        // Kind order first, then chart order, so the same chart always reads the same.
        let kinds = Kind.allCases
        all.sort {
            let a = kinds.firstIndex(of: $0.kind)!, b = kinds.firstIndex(of: $1.kind)!
            if a != b { return a < b }
            return ($0.itemIDs.first.flatMap { order[$0] } ?? .max) < ($1.itemIDs.first.flatMap { order[$0] } ?? .max)
        }
        // Past the limit, the kinds take turns, so a chart with eighty
        // collisions still shows its one stray note and its off colours.
        var queues = kinds.map { kind in all.filter { $0.kind == kind }[...] }
        var kept = Array(repeating: 0, count: kinds.count)
        var total = 0
        while total < Self.limit, queues.contains(where: { !$0.isEmpty }) {
            for index in queues.indices where total < Self.limit && !queues[index].isEmpty {
                queues[index].removeFirst()
                kept[index] += 1
                total += 1
            }
        }
        findings = kinds.indices.flatMap { index in all.filter { $0.kind == kinds[index] }.prefix(kept[index]) }
        omitted = all.count - findings.count
    }

    private static func isSchedule(_ kind: PrimitiveKind) -> Bool { kind.hasLabelPlacement }
    private static func isAnnotation(_ kind: PrimitiveKind) -> Bool {
        kind == .text || kind == .callout || kind == .textBox || kind == .arrow
    }

    // MARK: - Labels

    private static func labelFindings(_ chart: ChartModel, rects: [UUID: CGRect], metrics: ChartMetrics) -> [Finding] {
        var placements: [UUID: LabelPlacement] = [:]
        for item in chart.items where isSchedule(item.kind) {
            if let rect = rects[item.id], let placement = LabelPlacement(item: item, rect: rect, chart: chart, topLimit: metrics.gridTop,
                                                                             leftLimit: metrics.labelLeftLimit,
                                                                             deadlineX: DeadlineMark.x(for: item, chart: chart, metrics: metrics),
                                                                             seriesEndX: metrics.seriesEndX(of: item, in: chart)) {
                placements[item.id] = placement
            }
        }
        var findings: [Finding] = []
        // Two labels running into each other are one problem, reported once.
        var reportedPairs: Set<[UUID]> = []
        for item in chart.items where isSchedule(item.kind) {
            guard let placement = placements[item.id], let rect = rects[item.id] else { continue }
            if let label = placement.rect {
                // What the label runs into: another schedule item's shape or
                // label, or an annotation. Boxes, time bars, and separators
                // are meant to have things drawn across them.
                var hits: [UUID] = []
                for other in chart.items where other.id != item.id {
                    var hit = false
                    if isSchedule(other.kind) || isAnnotation(other.kind), let shape = rects[other.id] {
                        hit = overlaps(label, shape)
                    }
                    if !hit, let otherLabel = placements[other.id]?.rect {
                        hit = overlaps(label, otherLabel)
                    }
                    let pair = [item.id, other.id].sorted { $0.uuidString < $1.uuidString }
                    if hit, reportedPairs.insert(pair).inserted { hits.append(other.id) }
                }
                if !hits.isEmpty {
                    let names = hits.compactMap { chart.item(withID: $0)?.name }.map { "“\($0)”" }
                    findings.append(Finding(
                        kind: .labelCollision, itemIDs: [item.id] + hits,
                        detail: "“\(item.name)”’s label runs into \(names.joined(separator: ", "))",
                        fix: "updateItem labelPosition (beside, before, inside, or hidden), a shorter name, or move what it runs into"))
                }
            } else if placement.spot == .inside, item.kind == .task {
                let badges = ResourceBadgeLayout(resources: chart.assignedResources(for: item), barSize: rect.size)
                let chips = MarkerChipLayout(markers: chart.showsMarkers ? chart.appliedMarkers(for: item) : [],
                                             kind: item.kind, barSize: rect.size)
                let room = rect.width - 16 - badges.stripWidth - chips.stripWidth
                let smallest = placement.style.resized(to: placement.style.nsFont.pointSize * 0.4)
                if LabelPlacement.textWidth(placement.text, style: smallest) > room {
                    findings.append(Finding(
                        kind: .labelTruncated, itemIDs: [item.id],
                        detail: "“\(item.name)” is cut short with “…” inside its bar",
                        fix: "updateItem labelPosition automatic or beside, or a shorter name"))
                }
            }
        }
        return findings
    }

    private static func overlaps(_ a: CGRect, _ b: CGRect) -> Bool {
        let overlap = a.intersection(b)
        return !overlap.isNull && overlap.width > overlapTolerance && overlap.height > overlapTolerance
    }

    // MARK: - Colours

    private static func colourFindings(_ chart: ChartModel) -> [Finding] {
        let palette = chart.theme.palette
        // One finding per distinct custom colour, naming every item using it.
        var groups: [(hex: String, color: ItemColor, ids: [UUID])] = []
        for item in chart.items where item.themeColor == .custom {
            let hex = hexString(item.color)
            if let index = groups.firstIndex(where: { $0.hex == hex }) {
                groups[index].ids.append(item.id)
            } else {
                groups.append((hex, item.color, [item.id]))
            }
        }
        var findings: [Finding] = []
        for group in groups {
            guard let nearest = palette.indices.min(by: { colorDistance(group.color, palette[$0]) < colorDistance(group.color, palette[$1]) })
            else { continue }
            let distance = colorDistance(group.color, palette[nearest])
            let nearness = distance < nearPalette ? "almost exactly" : "nearest to"
            findings.append(Finding(
                kind: .offPalette, itemIDs: group.ids,
                detail: "\(group.hex) isn't one of the theme's colours; it's \(nearness) palette\(nearest + 1)",
                fix: "updateItem color palette\(nearest + 1), so it follows the theme"))
        }
        if groups.count >= manyCustomColours {
            findings.append(Finding(
                kind: .manyCustomColours, itemIDs: groups.flatMap(\.ids),
                detail: "\(groups.count) different custom colours are in use, so the chart no longer reads as one palette",
                fix: "updateItem color with palette slots, or setColorRule to colour by meaning"))
        }
        return findings
    }

    /// How far apart two colours look, 0 (the same) to 100 (black and white),
    /// by the "redmean" weighting of sRGB, which tracks perception well
    /// enough to tell a slip from a choice.
    static func colorDistance(_ a: ItemColor, _ b: ItemColor) -> Double {
        let r1 = a.red * 255, g1 = a.green * 255, b1 = a.blue * 255
        let r2 = b.red * 255, g2 = b.green * 255, b2 = b.blue * 255
        let rMean = (r1 + r2) / 2
        let dr = r1 - r2, dg = g1 - g2, db = b1 - b2
        let distance = ((2 + rMean / 256) * dr * dr + 4 * dg * dg + (2 + (255 - rMean) / 256) * db * db).squareRoot()
        return distance / 764.8339663572415 * 100
    }

    static func hexString(_ color: ItemColor) -> String {
        func byte(_ value: Double) -> Int { Int((min(1, max(0, value)) * 255).rounded()) }
        return String(format: "#%02X%02X%02X", byte(color.red), byte(color.green), byte(color.blue))
    }

    // MARK: - Annotations

    private static func unanchoredFindings(_ chart: ChartModel, rects: [UUID: CGRect]) -> [Finding] {
        let scheduleRects = chart.items.filter { isSchedule($0.kind) }.compactMap { rects[$0.id] }
        guard !scheduleRects.isEmpty else { return [] }
        var findings: [Finding] = []
        for item in chart.items where isAnnotation(item.kind) {
            if let anchor = item.anchorItemID, chart.item(withID: anchor) != nil { continue }
            guard let rect = rects[item.id] else { continue }
            let nearest = scheduleRects.map { gap(rect, $0) }.min() ?? .infinity
            guard nearest > strandedDistance else { continue }
            findings.append(Finding(
                kind: .unanchored, itemIDs: [item.id],
                detail: "“\(item.name)” isn't attached to anything and sits \(Int(nearest.rounded())) points from the nearest task",
                fix: "ask whether it's still wanted; move it beside the item it describes (updateItem row/startDate), or deleteItem if the person agrees"))
        }
        return findings
    }

    /// The shortest distance between two rectangles, 0 when they touch.
    private static func gap(_ a: CGRect, _ b: CGRect) -> CGFloat {
        let dx = max(0, max(a.minX, b.minX) - min(a.maxX, b.maxX))
        let dy = max(0, max(a.minY, b.minY) - min(a.maxY, b.maxY))
        return (dx * dx + dy * dy).squareRoot()
    }

    // MARK: - Layout

    private static func overlapFindings(_ chart: ChartModel, rects: [UUID: CGRect]) -> [Finding] {
        let schedule = chart.items.filter { isSchedule($0.kind) }
        var findings: [Finding] = []
        for (i, a) in schedule.enumerated() {
            for b in schedule[(i + 1)...] where a.row == b.row {
                guard let ra = rects[a.id], let rb = rects[b.id] else { continue }
                let overlap = ra.intersection(rb)
                guard !overlap.isNull, overlap.width > overlapTolerance else { continue }
                findings.append(Finding(
                    kind: .overlappingBars, itemIDs: [a.id, b.id],
                    detail: "“\(a.name)” and “\(b.name)” overlap in the same row, so one hides the other",
                    fix: "updateItem row for one of them, or sortRowsByStart"))
            }
        }
        return findings
    }

    private static func gapFindings(_ chart: ChartModel) -> [Finding] {
        var occupied: Set<Int> = []
        for item in chart.items where item.kind != .timeBar {
            for row in ChartModel.coveredRows(of: item) where row >= 0 { occupied.insert(row) }
        }
        guard let first = occupied.min(), let last = occupied.max() else { return [] }
        var findings: [Finding] = []
        var runStart: Int?
        for row in first...last + 1 {
            if row <= last, !occupied.contains(row) {
                if runStart == nil { runStart = row }
            } else if let start = runStart {
                let count = row - start
                if count >= 2 {
                    findings.append(Finding(
                        kind: .emptyRows, itemIDs: [],
                        detail: "\(count) empty rows, \(start)–\(row - 1), leave a gap in the chart",
                        fix: "removeEmptyRows"))
                }
                runStart = nil
            }
        }
        return findings
    }

    private static func fontFindings(_ chart: ChartModel) -> [Finding] {
        var families: [String] = []
        var users: [UUID] = []
        for item in chart.items where item.kind.drawsLabel {
            let family = item.fontFamily(in: chart.theme) ?? "System"
            if !families.contains(family) { families.append(family) }
            if item.fontName != nil { users.append(item.id) }
        }
        guard families.count > 2 else { return [] }
        return [Finding(
            kind: .tooManyFonts, itemIDs: users,
            detail: "\(families.count) fonts are in use (\(families.joined(separator: ", "))), where the theme has one",
            fix: "setTheme themeSettings font for the theme's font; items given a font of their own keep it until the person changes it")]
    }
}
