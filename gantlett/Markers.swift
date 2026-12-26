import SwiftUI

// Markers: properties of a schedule item the chart shows at a glance, such as
// difficulty, risk, or "extra test required". See docs/spec/markers.md.

/// Whether a marker is simply on or off, or has an ordered set of levels.
nonisolated enum MarkerKind: String, Codable, CaseIterable, Sendable {
    case flag
    case level

    var displayName: String {
        switch self {
        case .flag: "Flag"
        case .level: "Level"
        }
    }
}

/// The fixed set of glyphs a marker can wear, named by identifier rather
/// than any platform's symbol name so a file reads the same everywhere.
/// Each is drawn from `MarkerGlyphGeometry`, by the canvas and the SVG export
/// alike.
nonisolated enum MarkerGlyph: String, Codable, CaseIterable, Identifiable, Sendable {
    case flag, warning, bolt, star, beaker, clock, check, cross, question, hourglass, diamond, dot

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .flag: "Flag"
        case .warning: "Warning"
        case .bolt: "Bolt"
        case .star: "Star"
        case .beaker: "Beaker"
        case .clock: "Clock"
        case .check: "Check"
        case .cross: "Cross"
        case .question: "Question"
        case .hourglass: "Hourglass"
        case .diamond: "Diamond"
        case .dot: "Dot"
        }
    }
}

/// A marker the chart defines, which its schedule items can then carry.
nonisolated struct MarkerDefinition: Identifiable, Codable, Equatable, Sendable {
    var id: UUID = UUID()
    var name: String
    var kind: MarkerKind = .flag
    /// A level marker's levels, lowest first (two to five of them). Empty
    /// for a flag.
    var levels: [String] = []
    /// The level a drag onto a bar applies.
    var dropLevel: Int = 0
    var glyph: MarkerGlyph = .flag
    var color: ItemColor = ItemColor(color: .orange)
    /// What the marker means, and for a level marker what its levels mean,
    /// shown in the legend so a reading means the same to everyone.
    var description: String = ""
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    static let defaultLevels = ["Low", "Medium", "High"]
    static let levelCountRange = 2...5

    init(id: UUID = UUID(), name: String, kind: MarkerKind = .flag, levels: [String]? = nil,
         dropLevel: Int? = nil, glyph: MarkerGlyph = .flag, color: ItemColor = ItemColor(color: .orange),
         description: String = "") {
        self.id = id
        self.name = name
        self.kind = kind
        let resolvedLevels = kind == .level ? (levels ?? Self.defaultLevels) : []
        self.levels = resolvedLevels
        self.dropLevel = dropLevel ?? max(0, resolvedLevels.count / 2)
        self.glyph = glyph
        self.color = color
        self.description = description
    }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        id = try container.decodeIfPresent(UUID.self, forKey: .id) ?? UUID()
        name = try container.decode(String.self, forKey: .name)
        // Read as strings with fallbacks, so a file using a kind or glyph a
        // later build added still opens here, rather than the whole chart
        // being refused over one marker's symbol.
        kind = (try container.decodeIfPresent(String.self, forKey: .kind)).flatMap(MarkerKind.init(rawValue:)) ?? .flag
        levels = try container.decodeIfPresent([String].self, forKey: .levels) ?? (kind == .level ? Self.defaultLevels : [])
        dropLevel = try container.decodeIfPresent(Int.self, forKey: .dropLevel) ?? max(0, levels.count / 2)
        glyph = (try container.decodeIfPresent(String.self, forKey: .glyph)).flatMap(MarkerGlyph.init(rawValue:)) ?? .flag
        color = try container.decodeIfPresent(ItemColor.self, forKey: .color) ?? ItemColor(color: .orange)
        description = try container.decodeIfPresent(String.self, forKey: .description) ?? ""
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
    }

    private enum CodingKeys: String, CodingKey {
        case id, name, kind, levels, dropLevel, glyph, color, description
    }

    func encode(to encoder: Encoder) throws {
        try unknown.encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(id, forKey: .id)
        try container.encode(name, forKey: .name)
        try container.encode(kind, forKey: .kind)
        try container.encode(levels, forKey: .levels)
        try container.encode(dropLevel, forKey: .dropLevel)
        try container.encode(glyph, forKey: .glyph)
        try container.encode(color, forKey: .color)
        try container.encode(description, forKey: .description)
    }

    /// A level clamped to this marker's levels, or nil for a flag.
    func clampedLevel(_ level: Int?) -> Int? {
        guard kind == .level, !levels.isEmpty else { return nil }
        return min(max(level ?? dropLevel, 0), levels.count - 1)
    }

    /// How strongly a value's chip is filled: a flag, and a level marker's
    /// top level, fully; its lowest level lightly.
    func intensity(of value: MarkerValue) -> Double {
        guard kind == .level, levels.count > 1, let level = value.level else { return 1 }
        return Double(level) / Double(levels.count - 1)
    }

    /// "Risk: High", or just the name for a flag.
    func describe(_ value: MarkerValue) -> String {
        guard kind == .level, let level = value.level, levels.indices.contains(level) else { return name }
        return "\(name): \(levels[level])"
    }

    /// The cycle new markers take their colours from.
    static let palette: [ItemColor] = [
        ItemColor(color: .orange), ItemColor(color: .red), ItemColor(color: .purple),
        ItemColor(color: .green), ItemColor(color: .blue), ItemColor(color: .brown)
    ]
}

/// Who set a marker's value. Shown wherever it's drawn, and a rule the
/// assistant keeps: it never replaces a value the person set unless asked.
nonisolated enum MarkerSetter: String, Codable, Sendable {
    case person
    case assistant
}

/// One marker on one item.
nonisolated struct MarkerValue: Codable, Equatable, Sendable {
    var markerID: UUID
    /// The level, for a level marker; nil for a flag, which is simply on.
    var level: Int? = nil
    /// Why, in a sentence ("Rewrites `LedgerPosting`: 14 files, no tests").
    var note: String = ""
    var setBy: MarkerSetter = .person

    init(markerID: UUID, level: Int? = nil, note: String = "", setBy: MarkerSetter = .person) {
        self.markerID = markerID
        self.level = level
        self.note = note
        self.setBy = setBy
    }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        markerID = try container.decode(UUID.self, forKey: .markerID)
        level = try container.decodeIfPresent(Int.self, forKey: .level)
        note = try container.decodeIfPresent(String.self, forKey: .note) ?? ""
        setBy = (try container.decodeIfPresent(String.self, forKey: .setBy)).flatMap(MarkerSetter.init(rawValue:)) ?? .person
    }
}

/// A marker as one item carries it: the definition and this item's value.
nonisolated struct AppliedMarker: Equatable, Identifiable, Sendable {
    var definition: MarkerDefinition
    var value: MarkerValue
    var id: UUID { definition.id }

    /// The chip's tooltip: the reading, the note, and who set it.
    var tooltip: String {
        var text = definition.describe(value)
        if !value.note.isEmpty { text += "\n\(value.note)" }
        if value.setBy == .assistant { text += "\nSet by the assistant" }
        return text
    }
}

// MARK: - Model operations

nonisolated extension ChartModel {
    /// Tasks, milestones, and summaries carry markers; decorations have no
    /// schedule for a marker to qualify.
    static func canCarryMarkers(_ kind: PrimitiveKind) -> Bool {
        kind == .task || kind == .milestone || kind == .summary
    }

    func marker(withID id: UUID) -> MarkerDefinition? {
        markers.first { $0.id == id }
    }

    /// The markers `item` carries, in the chart's marker order.
    func appliedMarkers(for item: GanttItem) -> [AppliedMarker] {
        markers.compactMap { definition in
            item.markers.first { $0.markerID == definition.id }.map { AppliedMarker(definition: definition, value: $0) }
        }
    }

    /// The markers any item carries, for the legend.
    var markersInUse: [MarkerDefinition] {
        let used = Set(items.flatMap { $0.markers.map(\.markerID) })
        return markers.filter { used.contains($0.id) }
    }

    /// Adds a marker named uniquely ("Marker", "Marker-1", ...), taking the
    /// next colour in the cycle, and returns its id.
    @discardableResult
    mutating func addMarker(kind: MarkerKind, name: String? = nil) -> UUID {
        let base = name ?? (kind == .flag ? "Flag" : "Level")
        var candidate = base
        var suffix = 1
        let taken = Set(markers.map(\.name))
        while taken.contains(candidate) {
            candidate = "\(base)-\(suffix)"
            suffix += 1
        }
        let definition = MarkerDefinition(name: candidate, kind: kind,
                                          glyph: kind == .flag ? .flag : .bolt,
                                          color: MarkerDefinition.palette[markers.count % MarkerDefinition.palette.count])
        markers.append(definition)
        return definition.id
    }

    /// Replaces a definition, keeping every item's value valid against it:
    /// a flag's values lose their levels, a level marker's are clamped to
    /// its levels.
    mutating func updateMarker(_ definition: MarkerDefinition) {
        guard let index = markers.firstIndex(where: { $0.id == definition.id }) else { return }
        var definition = definition
        if definition.kind == .level {
            if definition.levels.count < MarkerDefinition.levelCountRange.lowerBound {
                definition.levels = MarkerDefinition.defaultLevels
            }
            definition.levels = Array(definition.levels.prefix(MarkerDefinition.levelCountRange.upperBound))
            definition.dropLevel = min(max(definition.dropLevel, 0), definition.levels.count - 1)
        } else {
            definition.levels = []
            definition.dropLevel = 0
        }
        markers[index] = definition
        for itemIndex in items.indices {
            for valueIndex in items[itemIndex].markers.indices where items[itemIndex].markers[valueIndex].markerID == definition.id {
                items[itemIndex].markers[valueIndex].level = definition.clampedLevel(items[itemIndex].markers[valueIndex].level)
            }
        }
    }

    /// Removes a marker, and with it every item's value for it.
    mutating func removeMarker(id: UUID) {
        markers.removeAll { $0.id == id }
        for index in items.indices {
            items[index].markers.removeAll { $0.markerID == id }
        }
    }

    /// Puts `markerID` on each of `itemIDs` that can carry one, at `level`
    /// for a level marker (its drop level when nil). Returns whether
    /// anything changed.
    @discardableResult
    mutating func setMarker(_ markerID: UUID, on itemIDs: Set<UUID>, level: Int? = nil,
                            note: String? = nil, setBy: MarkerSetter = .person) -> Bool {
        guard let definition = marker(withID: markerID) else { return false }
        let before = items
        for index in items.indices where itemIDs.contains(items[index].id) && Self.canCarryMarkers(items[index].kind) {
            let existing = items[index].markers.first { $0.markerID == markerID }
            let value = MarkerValue(markerID: markerID,
                                    level: definition.clampedLevel(level ?? existing?.level),
                                    note: note ?? existing?.note ?? "",
                                    setBy: setBy)
            if let at = items[index].markers.firstIndex(where: { $0.markerID == markerID }) {
                items[index].markers[at] = value
            } else {
                items[index].markers.append(value)
            }
        }
        return items != before
    }

    /// Takes `markerID` off each of `itemIDs`. Returns whether anything changed.
    @discardableResult
    mutating func clearMarker(_ markerID: UUID, from itemIDs: Set<UUID>) -> Bool {
        let before = items
        for index in items.indices where itemIDs.contains(items[index].id) {
            items[index].markers.removeAll { $0.markerID == markerID }
        }
        return items != before
    }
}

// MARK: - Geometry

/// One glyph as simple shapes in a 16-point box, so the canvas and the SVG
/// export draw the same thing (and the Linux port can draw it too).
nonisolated struct MarkerGlyphGeometry {
    enum Part {
        /// A closed shape, filled.
        case polygon([CGPoint])
        /// An open line, stroked.
        case polyline([CGPoint])
        case circle(center: CGPoint, radius: CGFloat, filled: Bool)
    }

    static let box: CGFloat = 16
    static let strokeWidth: CGFloat = 1.8

    static func parts(for glyph: MarkerGlyph) -> [Part] {
        func p(_ x: CGFloat, _ y: CGFloat) -> CGPoint { CGPoint(x: x, y: y) }
        switch glyph {
        case .flag:
            return [.polyline([p(4, 2), p(4, 14)]), .polygon([p(4, 2.5), p(13, 5), p(4, 8.5)])]
        case .warning:
            return [.polyline([p(8, 2), p(14.5, 13.5), p(1.5, 13.5), p(8, 2)]),
                    .polyline([p(8, 6), p(8, 9.5)]),
                    .circle(center: p(8, 11.6), radius: 0.9, filled: true)]
        case .bolt:
            return [.polygon([p(9.5, 1), p(3, 9), p(7.5, 9), p(6, 15), p(13, 6.5), p(8.5, 6.5), p(10.5, 1)])]
        case .star:
            let points = (0..<10).map { i -> CGPoint in
                let angle = -CGFloat.pi / 2 + CGFloat(i) * .pi / 5
                let radius: CGFloat = i.isMultiple(of: 2) ? 7 : 3
                return p(8 + radius * cos(angle), 8.5 + radius * sin(angle))
            }
            return [.polygon(points)]
        case .beaker:
            return [.polygon([p(6, 2), p(10, 2), p(10, 6.5), p(14, 14), p(2, 14), p(6, 6.5)])]
        case .clock:
            return [.circle(center: p(8, 8), radius: 6, filled: false), .polyline([p(8, 4.5), p(8, 8), p(11, 9.5)])]
        case .check:
            return [.polyline([p(3, 8.5), p(6.5, 12), p(13, 4)])]
        case .cross:
            return [.polyline([p(4, 4), p(12, 12)]), .polyline([p(12, 4), p(4, 12)])]
        case .question:
            return [.polyline([p(5, 5.5), p(5.6, 3.6), p(8, 2.6), p(10.4, 3.6), p(11, 5.5), p(10, 7.2), p(8, 8.4), p(8, 10.5)]),
                    .circle(center: p(8, 13.2), radius: 1, filled: true)]
        case .hourglass:
            return [.polygon([p(4, 2), p(12, 2), p(8, 8), p(12, 14), p(4, 14), p(8, 8)])]
        case .diamond:
            return [.polygon([p(8, 2), p(14, 8), p(8, 14), p(2, 8)])]
        case .dot:
            return [.circle(center: p(8, 8), radius: 4, filled: true)]
        }
    }

    /// The glyph as one SwiftUI path set within `rect`: filled parts and
    /// stroked parts separately, since they're drawn differently.
    static func paths(for glyph: MarkerGlyph, in rect: CGRect) -> (fill: Path, stroke: Path) {
        let scale = rect.width / box
        func t(_ point: CGPoint) -> CGPoint { CGPoint(x: rect.minX + point.x * scale, y: rect.minY + point.y * scale) }
        var fill = Path()
        var stroke = Path()
        for part in parts(for: glyph) {
            switch part {
            case .polygon(let points):
                fill.addLines(points.map(t))
                fill.closeSubpath()
            case .polyline(let points):
                stroke.addLines(points.map(t))
            case .circle(let center, let radius, let filled):
                let circle = Path(ellipseIn: CGRect(x: t(center).x - radius * scale, y: t(center).y - radius * scale,
                                                    width: 2 * radius * scale, height: 2 * radius * scale))
                if filled { fill.addPath(circle) } else { stroke.addPath(circle) }
            }
        }
        return (fill, stroke)
    }
}

/// How marker chips sit on an item, resolved once so the canvas and the
/// SVG/print export place them identically. For a task they sit inside the
/// bar's leading end, mirroring the resource badges at its trailing end;
/// a milestone's and a summary's shapes are too slight to hold them, so
/// theirs sit just outside, after the shape (before it, one starting on the
/// page's first day would push them off the page; their labels sit above). As with badges, the bar
/// decides how many appear: past three they collapse into a "+N" counter,
/// and on a bar too small to read them there are none.
nonisolated struct MarkerChipLayout {
    static let maxVisible = 3
    static let spacing: CGFloat = 2
    static let inset: CGFloat = 4
    static let minimumSize: CGFloat = 9

    var size: CGFloat
    var shown: [AppliedMarker]
    var overflow: Int
    /// The markers the "+N" counter stands for.
    var hidden: [AppliedMarker] = []
    /// Width taken inside a task's bar at its leading end, which its label
    /// pads itself away from (or outside a milestone's or summary's end).
    var stripWidth: CGFloat
    var isInside: Bool

    var isEmpty: Bool { shown.isEmpty && overflow == 0 }
    var overflowLabel: String { shown.isEmpty ? "\(overflow)" : "+\(overflow)" }
    var slotCount: Int { shown.count + (overflow > 0 ? 1 : 0) }

    init(markers: [AppliedMarker], kind: PrimitiveKind, barSize: CGSize) {
        isInside = kind == .task
        size = min(barSize.height - (isInside ? 6 : 0), 16)
        guard !markers.isEmpty, ChartModel.canCarryMarkers(kind), size >= Self.minimumSize else {
            shown = []
            overflow = 0
            stripWidth = 0
            return
        }
        // Inside a task, the chips may take up to half the bar; the badges
        // take the other half. Outside, only the cap limits them.
        let fits = isInside ? Int(max(0, barSize.width / 2 - Self.inset) / (size + Self.spacing)) : Self.maxVisible
        let visible = max(0, min(min(fits, Self.maxVisible), markers.count))
        guard visible > 0 else {
            shown = []
            overflow = 0
            stripWidth = 0
            return
        }
        if visible < markers.count {
            shown = Array(markers.prefix(visible - 1))
            overflow = markers.count - shown.count
            hidden = Array(markers.dropFirst(shown.count))
        } else {
            shown = markers
            overflow = 0
        }
        stripWidth = CGFloat(shown.count + (overflow > 0 ? 1 : 0)) * (size + Self.spacing) + Self.inset
    }

    /// The tooltip for the chip under `point`, for an item drawn in `rect`:
    /// the chip's own (its reading, note, and who set it), or for the "+N"
    /// counter, the readings it stands for, one a line. Nil off the chips.
    func tooltip(at point: CGPoint, in rect: CGRect) -> String? {
        guard let slot = slotRects(in: rect).firstIndex(where: { $0.contains(point) }) else { return nil }
        if slot < shown.count { return shown[slot].tooltip }
        return hidden.map { $0.definition.describe($0.value) }.joined(separator: "\n")
    }

    /// Where each slot's chip goes for an item drawn in `rect`: the chips in
    /// order, then the counter.
    func slotRects(in rect: CGRect) -> [CGRect] {
        let y = rect.midY - size / 2
        let start = isInside ? rect.minX + Self.inset : rect.maxX + Self.inset
        return (0..<slotCount).map { CGRect(x: start + CGFloat($0) * (size + Self.spacing), y: y, width: size, height: size) }
    }
}

/// How a chip looks: a white tile under the marker's colour, filled more
/// strongly the higher a level marker's level, with the glyph in white on a
/// strong fill and in the marker's colour on a light one.
nonisolated struct MarkerChipStyle {
    var fillOpacity: Double
    var glyphIsWhite: Bool

    init(_ marker: AppliedMarker) {
        let intensity = marker.definition.intensity(of: marker.value)
        fillOpacity = 0.2 + 0.8 * intensity
        glyphIsWhite = intensity >= 0.5
    }

    static func cornerRadius(for size: CGFloat) -> CGFloat { size * 0.25 }
    /// The glyph's box within a chip of `size`.
    static func glyphRect(in chip: CGRect) -> CGRect { chip.insetBy(dx: chip.width * 0.14, dy: chip.height * 0.14) }
    /// The sparkle an assistant-set value wears, at the chip's top corner.
    static func sparklePoints(for chip: CGRect) -> [CGPoint] {
        let r = chip.width * 0.28
        let c = CGPoint(x: chip.maxX - r * 0.35, y: chip.minY + r * 0.35)
        return (0..<8).map { i in
            let angle = CGFloat(i) * .pi / 4
            let radius = i.isMultiple(of: 2) ? r : r * 0.35
            return CGPoint(x: c.x + radius * cos(angle), y: c.y + radius * sin(angle))
        }
    }
}

/// The legend band at the foot of the page: one line per marker in use,
/// its chip, name, levels, and description. Positioned against the span of
/// page actually drawn, as the other bands are, so a cropped print keeps it.
nonisolated struct MarkerLegendLayout {
    static let titleHeight: CGFloat = 24
    static let lineHeight: CGFloat = 20
    static let bottomPadding: CGFloat = 8
    static let chipSize: CGFloat = 14
    static let leadingPadding: CGFloat = 12
    static let fontSize: CGFloat = 11

    struct Line {
        var marker: AppliedMarker
        var text: String
        var chip: CGRect
        var textOrigin: CGPoint
    }

    /// One colour the chart's colour rule uses, and what it means.
    struct RuleEntry {
        var color: ItemColor
        var label: String
        var swatch: CGRect
        var textOrigin: CGPoint
    }

    var band: CGRect
    /// "Markers", or "Legend" once the colour rule has a line too.
    var title: String
    var titleOrigin: CGPoint
    var lines: [Line]
    /// The colour rule's line, above the markers: its name, then a swatch
    /// and label per colour.
    var ruleTitle: (text: String, origin: CGPoint)?
    var ruleEntries: [RuleEntry]

    /// The band's height for `chart`: none when it has nothing to explain
    /// (markers hidden or none in use, and no colour rule needing a key).
    static func height(for chart: ChartModel) -> CGFloat {
        let count = (chart.showsMarkers ? chart.markersInUse.count : 0) + (chart.colorRuleLegend == nil ? 0 : 1)
        return count == 0 ? 0 : titleHeight + CGFloat(count) * lineHeight + bottomPadding
    }

    init?(chart: ChartModel, metrics: ChartMetrics, visibleSpan: ClosedRange<CGFloat>? = nil) {
        let used = chart.showsMarkers ? chart.markersInUse : []
        let rule = chart.colorRuleLegend
        guard !used.isEmpty || rule != nil, metrics.markerLegendHeight > 0 else { return nil }
        let span = visibleSpan ?? 0...metrics.contentWidth
        let band = CGRect(x: 0, y: metrics.markerLegendTop, width: metrics.contentWidth, height: metrics.markerLegendHeight)
        self.band = band
        let x = span.lowerBound + Self.leadingPadding
        title = rule == nil ? "Markers" : "Legend"
        titleOrigin = CGPoint(x: x, y: band.minY + Self.titleHeight / 2)
        var firstLine = 0
        ruleEntries = []
        ruleTitle = nil
        if let rule {
            let midY = band.minY + Self.titleHeight + 0.5 * Self.lineHeight
            let heading = "Colour by \(rule.title.lowercased()):"
            ruleTitle = (heading, CGPoint(x: x, y: midY))
            var entryX = x + TimelineLayout.textWidth(heading, size: Self.fontSize, weight: .semibold) + 10
            for entry in rule.entries {
                let swatch = CGRect(x: entryX, y: midY - Self.chipSize / 2, width: Self.chipSize, height: Self.chipSize)
                ruleEntries.append(RuleEntry(color: entry.color, label: entry.label, swatch: swatch,
                                             textOrigin: CGPoint(x: swatch.maxX + 5, y: midY)))
                entryX = swatch.maxX + 5 + TimelineLayout.textWidth(entry.label, size: Self.fontSize) + 14
            }
            firstLine = 1
        }
        lines = used.enumerated().map { index, definition in
            // Shown at its strongest, so the colour reads as the marker's.
            let value = MarkerValue(markerID: definition.id, level: definition.kind == .level ? definition.levels.count - 1 : nil)
            let marker = AppliedMarker(definition: definition, value: value)
            let midY = band.minY + Self.titleHeight + (CGFloat(index + firstLine) + 0.5) * Self.lineHeight
            var text = definition.name
            if definition.kind == .level { text += " (" + definition.levels.joined(separator: " · ") + ")" }
            if !definition.description.isEmpty { text += " — " + definition.description }
            return Line(marker: marker, text: text,
                        chip: CGRect(x: x, y: midY - Self.chipSize / 2, width: Self.chipSize, height: Self.chipSize),
                        textOrigin: CGPoint(x: x + Self.chipSize + 6, y: midY))
        }
    }
}
