import Foundation
import SwiftUI

// Themes: one chart-wide look that every object follows unless someone has
// styled it deliberately (see docs/spec/themes.md). The port's
// `model/Themes.h` holds the same themes under the same file keys.

/// Where an item's fill comes from. An item following its theme keeps its
/// resolved colour in `GanttItem.color` too (see
/// `ChartModel.resolveThemeColors()`), so every renderer, and every older
/// build, reads the right colour without knowing themes exist.
nonisolated enum ThemeColor: Equatable, Hashable, Sendable {
    /// The theme's colour for the item's kind.
    case kindDefault
    /// One of the theme's palette slots, 0-based (written 1-based).
    case palette(Int)
    /// A colour chosen outright, which a theme change leaves alone.
    case custom
}

nonisolated extension ThemeColor: Codable {
    /// Written as one short string ("kind", "palette3", "custom"), so a
    /// file stays readable, and read leniently: anything unrecognised is
    /// a custom colour, which keeps whatever colour the item already has.
    init(from decoder: Decoder) throws {
        self = ThemeColor(key: try decoder.singleValueContainer().decode(String.self))
    }

    func encode(to encoder: Encoder) throws {
        var container = encoder.singleValueContainer()
        try container.encode(key)
    }

    init(key: String) {
        if key == "kind" {
            self = .kindDefault
        } else if key.hasPrefix("palette"), let slot = Int(key.dropFirst("palette".count)),
                  (1...ChartTheme.paletteSize).contains(slot) {
            self = .palette(slot - 1)
        } else {
            self = .custom
        }
    }

    var key: String {
        switch self {
        case .kindDefault: "kind"
        case .palette(let slot): "palette\(slot + 1)"
        case .custom: "custom"
        }
    }
}

nonisolated enum BarCorners: String, Codable, CaseIterable, Sendable {
    case square, rounded, pill

    var displayName: String { rawValue.capitalized }

    /// The corner radius for a bar `height` tall.
    func radius(forHeight height: CGFloat) -> CGFloat {
        switch self {
        case .square: 1
        case .rounded: min(6, height / 2)
        case .pill: height / 2
        }
    }
}

nonisolated enum ProgressStyle: String, Codable, CaseIterable, Sendable {
    /// The completed part drawn darker over the bar.
    case darkenDone
    /// The bar drawn full strength up to the progress point, paler after.
    case lightenRemaining

    var displayName: String {
        switch self {
        case .darkenDone: "Darken Done"
        case .lightenRemaining: "Lighten Remaining"
        }
    }
}

nonisolated enum MilestoneStyle: String, Codable, CaseIterable, Sendable {
    case triangle, diamond

    var displayName: String { rawValue.capitalized }
}

nonisolated enum SummaryStyle: String, Codable, CaseIterable, Sendable {
    /// The bar with downward points at each end.
    case bracket
    /// A thin rule spanning the children.
    case thinBar

    var displayName: String {
        switch self {
        case .bracket: "Bracket"
        case .thinBar: "Thin Bar"
        }
    }
}

nonisolated enum LinkCorners: String, Codable, CaseIterable, Sendable {
    case square, rounded

    var displayName: String { rawValue.capitalized }
}

/// What the status colour rule shows: done, on schedule, behind it, and
/// not yet begun.
nonisolated struct StatusColors: Codable, Equatable, Sendable {
    var complete: ItemColor
    var onTrack: ItemColor
    var behind: ItemColor
    var notStarted: ItemColor

    static let classic = StatusColors(complete: ItemColor(hex: "50B86C"), onTrack: ItemColor(hex: "4A90D9"),
                                      behind: ItemColor(hex: "E0533D"), notStarted: ItemColor(hex: "B8BEC6"))

    /// Lenient: a colour a file leaves out is Classic's.
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        let fallback = StatusColors.classic
        complete = (try? c.decodeIfPresent(ItemColor.self, forKey: .complete)) ?? fallback.complete
        onTrack = (try? c.decodeIfPresent(ItemColor.self, forKey: .onTrack)) ?? fallback.onTrack
        behind = (try? c.decodeIfPresent(ItemColor.self, forKey: .behind)) ?? fallback.behind
        notStarted = (try? c.decodeIfPresent(ItemColor.self, forKey: .notStarted)) ?? fallback.notStarted
    }

    init(complete: ItemColor, onTrack: ItemColor, behind: ItemColor, notStarted: ItemColor) {
        self.complete = complete
        self.onTrack = onTrack
        self.behind = behind
        self.notStarted = notStarted
    }

    init(hex complete: String, _ onTrack: String, _ behind: String, _ notStarted: String) {
        self.init(complete: ItemColor(hex: complete), onTrack: ItemColor(hex: onTrack),
                  behind: ItemColor(hex: behind), notStarted: ItemColor(hex: notStarted))
    }
}

/// A chart's whole look. Saved with the chart in full rather than by
/// name, so a file draws the same everywhere even after the built-in
/// themes are revised.
///
/// The page's colours are optional: unset means the platform's own
/// default (on the Mac, a sheet that follows dark mode and grey lines
/// that adapt with it), which is exactly how Classic leaves them.
nonisolated struct ChartTheme: Equatable, Sendable {
    static let paletteSize = 8

    /// The built-in theme this one started from ("classic").
    var baseID: String
    var name: String
    /// Whether an attribute has been changed since the theme was chosen,
    /// which makes it that chart's own variant ("Presentation (modified)").
    var isModified: Bool = false
    /// The saved theme this one was chosen from, if any (see `ThemeLibrary`).
    var savedID: UUID? = nil

    // Colours
    /// Eight colours, in order, the last usually a dark neutral: what the
    /// inspector's Shape Styles swatches offer.
    var palette: [ItemColor]
    /// The fill each kind takes when nobody has chosen one.
    var kindColors: [PrimitiveKind: ItemColor]

    // Typography
    /// The label font, or nil for the system font.
    var fontFamily: String? = nil
    /// Every label's default size is multiplied by this.
    var textScale: Double = 1

    // Shapes
    var barCorners: BarCorners = .rounded
    /// A bar's height as a share of its usual height.
    var barHeight: Double = 1
    var progressStyle: ProgressStyle = .darkenDone
    var milestoneShape: MilestoneStyle = .triangle
    var summaryStyle: SummaryStyle = .bracket
    var linkColor: ItemColor? = nil
    var linkWidth: Double = 1.5
    var linkCorners: LinkCorners = .square

    // Page
    var pageBackground: ItemColor? = nil
    /// The grid's colour; its several line strengths are kept relative to
    /// each other and scaled by `gridStrength`.
    var gridColor: ItemColor? = nil
    var gridStrength: Double = 1
    var weekendColor: ItemColor? = nil
    var headerBackground: ItemColor? = nil
    var headerText: ItemColor? = nil
    var todayLine: ItemColor? = nil
    /// Labels drawn beside a shape rather than on it.
    var secondaryText: ItemColor? = nil

    // Status (see `ColorRule.status`), in the theme because the four
    // carry meaning a palette slot doesn't.
    var statusColors: StatusColors = .classic

    var displayName: String { isModified ? "\(name) (modified)" : name }

    /// Text drawn straight on the page, like the timeline band's labels:
    /// whatever reads on the theme's page, or nil for the platform's own.
    var pageInk: ItemColor? { pageBackground.map(\.contrastingLabel) }

    /// The colour an item with `reference` draws in, or nil for a custom
    /// colour, which is the item's own.
    func color(for reference: ThemeColor, kind: PrimitiveKind) -> ItemColor? {
        switch reference {
        case .kindDefault: kindColors[kind] ?? palette[0]
        case .palette(let slot): palette.indices.contains(slot) ? palette[slot] : nil
        case .custom: nil
        }
    }

    /// `color(for:kind:)`, keeping the item's own opacity, which a theme
    /// doesn't set.
    func resolve(_ item: GanttItem) -> ItemColor? {
        guard var resolved = color(for: item.themeColor, kind: item.kind) else { return nil }
        resolved.opacity = item.color.opacity
        return resolved
    }

    /// The palette slot a colour matches, for marking the swatch an item
    /// with a custom colour happens to share.
    func paletteSlot(matching color: ItemColor) -> Int? {
        palette.firstIndex { $0.matchesRGB(color) }
    }
}

nonisolated extension ItemColor {
    /// Same red, green, and blue within a rounding step, ignoring opacity.
    func matchesRGB(_ other: ItemColor, tolerance: Double = 0.01) -> Bool {
        abs(red - other.red) <= tolerance && abs(green - other.green) <= tolerance && abs(blue - other.blue) <= tolerance
    }

    /// From a hex string, "#4A90D9" or "4A90D9".
    init(hex: String) {
        let digits = hex.hasPrefix("#") ? String(hex.dropFirst()) : hex
        let value = UInt32(digits, radix: 16) ?? 0
        self.init(red: Double((value >> 16) & 0xFF) / 255,
                  green: Double((value >> 8) & 0xFF) / 255,
                  blue: Double(value & 0xFF) / 255)
    }

    /// Relative luminance, for choosing a label colour that reads on it.
    var luminance: Double { 0.2126 * red + 0.7152 * green + 0.0722 * blue }

    /// This colour blended toward `other`, keeping `share` of itself.
    func mixed(toward other: ItemColor, keeping share: Double) -> ItemColor {
        ItemColor(red: red * share + other.red * (1 - share),
                  green: green * share + other.green * (1 - share),
                  blue: blue * share + other.blue * (1 - share),
                  opacity: opacity)
    }

    static let nearBlackLabel = ItemColor(hex: "1E1E1E")

    /// White or near-black, whichever reads better on this colour.
    var contrastingLabel: ItemColor {
        luminance > 0.6 ? .nearBlackLabel : ItemColor(red: 1, green: 1, blue: 1)
    }
}

// MARK: - Built-in themes

nonisolated extension ChartTheme {
    /// Each kind's colour as the Linux port has always drawn it, which the
    /// palette glyphs on both platforms show.
    static let classicKindColors: [PrimitiveKind: ItemColor] = [
        .task: ItemColor(hex: "4A90D9"),
        .milestone: ItemColor(hex: "E0533D"),
        .summary: ItemColor(hex: "3A3F4B"),
        .text: ItemColor(hex: "222222"),
        .separator: ItemColor(hex: "8A8F98"),
        .timeBar: ItemColor(hex: "F5A623"),
        .callout: ItemColor(hex: "FFF3B8"),
        .textBox: ItemColor(hex: "FFFFFF"),
        .arrow: ItemColor(hex: "555A64"),
        .box: ItemColor(hex: "E3ECF7"),
    ]

    private static func kinds(_ hex: [PrimitiveKind: String]) -> [PrimitiveKind: ItemColor] {
        hex.mapValues { ItemColor(hex: $0) }
    }

    /// Today's look, which every existing chart opens in.
    static let classic = ChartTheme(
        baseID: "classic", name: "Classic",
        palette: ["4A90D9", "50B86C", "F5A623", "E0533D", "8E6AC8", "2BB0A8", "E86FA3", "3A3F4B"].map { ItemColor(hex: $0) },
        kindColors: classicKindColors)

    static let presentation = ChartTheme(
        baseID: "presentation", name: "Presentation",
        palette: ["2F6FDE", "2EAD6B", "F29D38", "E5484D", "8B5CF6", "14B8A6", "EC4899", "334155"].map { ItemColor(hex: $0) },
        kindColors: kinds([.task: "2F6FDE", .milestone: "E5484D", .summary: "334155", .text: "1E293B",
                           .separator: "94A3B8", .timeBar: "F29D38", .callout: "FEF3C7", .textBox: "FFFFFF",
                           .arrow: "475569", .box: "DBEAFE"]),
        textScale: 1.15,
        barCorners: .pill, barHeight: 0.85, progressStyle: .lightenRemaining,
        milestoneShape: .diamond, summaryStyle: .thinBar,
        linkColor: ItemColor(hex: "64748B"), linkWidth: 1.75, linkCorners: .rounded,
        pageBackground: ItemColor(hex: "FFFFFF"), gridColor: ItemColor(hex: "94A3B8"), gridStrength: 0.55,
        weekendColor: ItemColor(red: 0.58, green: 0.64, blue: 0.72, opacity: 0.05),
        headerBackground: ItemColor(hex: "F1F5F9"), headerText: ItemColor(hex: "475569"),
        todayLine: ItemColor(hex: "E5484D"), secondaryText: ItemColor(hex: "64748B"),
        statusColors: StatusColors(hex: "2EAD6B", "2F6FDE", "E5484D", "CBD5E1"))

    static let blueprint = ChartTheme(
        baseID: "blueprint", name: "Blueprint",
        palette: ["4FC3F7", "81C784", "FFD54F", "FF8A65", "BA68C8", "4DD0E1", "F48FB1", "E3F2FD"].map { ItemColor(hex: $0) },
        kindColors: kinds([.task: "4FC3F7", .milestone: "FFD54F", .summary: "E3F2FD", .text: "E3F2FD",
                           .separator: "5C7FA8", .timeBar: "FF8A65", .callout: "1C4470", .textBox: "16365C",
                           .arrow: "9CC3F0", .box: "1A3D66"]),
        barCorners: .square, barHeight: 0.8, milestoneShape: .diamond, summaryStyle: .thinBar,
        linkColor: ItemColor(hex: "9CC3F0"), linkWidth: 1.25,
        pageBackground: ItemColor(hex: "0F2A4A"), gridColor: ItemColor(hex: "DCEBFF"), gridStrength: 0.9,
        weekendColor: ItemColor(red: 1, green: 1, blue: 1, opacity: 0.04),
        headerBackground: ItemColor(hex: "0B2240"), headerText: ItemColor(hex: "C9DCF5"),
        todayLine: ItemColor(hex: "FF6B6B"), secondaryText: ItemColor(hex: "9CC3F0"),
        statusColors: StatusColors(hex: "81C784", "4FC3F7", "FF8A65", "5C7FA8"))

    static let monochrome = ChartTheme(
        baseID: "monochrome", name: "Monochrome",
        palette: ["5A5A5A", "7A7A7A", "9A9A9A", "BDBDBD", "3A3A3A", "D6D6D6", "1F6FEB", "222222"].map { ItemColor(hex: $0) },
        kindColors: kinds([.task: "5A5A5A", .milestone: "1F6FEB", .summary: "222222", .text: "222222",
                           .separator: "A0A0A0", .timeBar: "1F6FEB", .callout: "F2F2F2", .textBox: "FFFFFF",
                           .arrow: "555555", .box: "EBEBEB"]),
        barCorners: .square, progressStyle: .lightenRemaining,
        linkColor: ItemColor(hex: "777777"), linkWidth: 1.25,
        pageBackground: ItemColor(hex: "FFFFFF"), gridColor: ItemColor(hex: "8A8A8A"), gridStrength: 0.8,
        weekendColor: ItemColor(red: 0, green: 0, blue: 0, opacity: 0.035),
        headerBackground: ItemColor(hex: "F2F2F2"), headerText: ItemColor(hex: "444444"),
        todayLine: ItemColor(hex: "1F6FEB"), secondaryText: ItemColor(hex: "666666"),
        statusColors: StatusColors(hex: "9A9A9A", "5A5A5A", "1F6FEB", "D6D6D6"))

    /// The Okabe–Ito palette, distinguishable under the common colour
    /// vision deficiencies, with diamond milestones so shape tells a
    /// milestone from a bar without relying on colour.
    static let colorBlindSafe = ChartTheme(
        baseID: "colorBlindSafe", name: "Colour-blind Safe",
        palette: ["0072B2", "E69F00", "009E73", "D55E00", "CC79A7", "56B4E9", "F0E442", "000000"].map { ItemColor(hex: $0) },
        kindColors: kinds([.task: "0072B2", .milestone: "D55E00", .summary: "333333", .text: "222222",
                           .separator: "999999", .timeBar: "E69F00", .callout: "FBF6C8", .textBox: "FFFFFF",
                           .arrow: "555555", .box: "D7ECF8"]),
        milestoneShape: .diamond,
        pageBackground: ItemColor(hex: "FFFFFF"), todayLine: ItemColor(hex: "D55E00"),
        statusColors: StatusColors(hex: "009E73", "0072B2", "D55E00", "BBBBBB"))

    static let builtIn: [ChartTheme] = [.classic, .presentation, .blueprint, .monochrome, .colorBlindSafe]

    static func builtIn(id: String) -> ChartTheme? {
        builtIn.first { $0.baseID.caseInsensitiveCompare(id) == .orderedSame }
    }

    /// A built-in theme by id or name, as the assistant names one.
    static func builtIn(named name: String) -> ChartTheme? {
        let key = name.lowercased().filter(\.isLetter)
        return builtIn.first { $0.baseID.lowercased() == key || $0.name.lowercased().filter(\.isLetter) == key }
    }
}

// MARK: - Coding

nonisolated extension ChartTheme: Codable {
    private enum CodingKeys: String, CodingKey {
        case baseID, name, isModified, savedID, palette, kindColors, fontFamily, textScale
        case barCorners, barHeight, progressStyle, milestoneShape, summaryStyle
        case linkColor, linkWidth, linkCorners
        case pageBackground, gridColor, gridStrength, weekendColor, headerBackground, headerText, todayLine, secondaryText
        case statusColors
    }

    /// Lenient throughout: whatever a file leaves out, or names in a way
    /// this build doesn't know, is taken from Classic rather than
    /// refusing the chart over its looks.
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        var theme = ChartTheme.classic
        func value<T: Decodable>(_ key: CodingKeys) -> T? { (try? c.decodeIfPresent(T.self, forKey: key)) ?? nil }
        func choice<T: RawRepresentable>(_ key: CodingKeys) -> T? where T.RawValue == String {
            value(key).flatMap { T(rawValue: $0) }
        }
        theme.baseID = value(.baseID) ?? theme.baseID
        // A kind the file doesn't name, such as one added since it was
        // saved, takes its colour from the theme's own base, not Classic's.
        if let base = ChartTheme.builtIn(id: theme.baseID) { theme.kindColors = base.kindColors }
        theme.name = value(.name) ?? theme.name
        theme.isModified = value(.isModified) ?? false
        theme.savedID = value(.savedID)
        if let palette: [ItemColor] = value(.palette), !palette.isEmpty {
            theme.palette = Array((palette + ChartTheme.classic.palette).prefix(ChartTheme.paletteSize))
        }
        if let kinds: [String: ItemColor] = value(.kindColors) {
            for (key, color) in kinds {
                if let kind = PrimitiveKind(rawValue: key) { theme.kindColors[kind] = color }
            }
        }
        theme.fontFamily = value(.fontFamily)
        theme.textScale = min(2, max(0.5, value(.textScale) ?? 1))
        theme.barCorners = choice(.barCorners) ?? theme.barCorners
        theme.barHeight = min(1, max(0.4, value(.barHeight) ?? 1))
        theme.progressStyle = choice(.progressStyle) ?? theme.progressStyle
        theme.milestoneShape = choice(.milestoneShape) ?? theme.milestoneShape
        theme.summaryStyle = choice(.summaryStyle) ?? theme.summaryStyle
        theme.linkColor = value(.linkColor)
        theme.linkWidth = min(4, max(0.5, value(.linkWidth) ?? theme.linkWidth))
        theme.linkCorners = choice(.linkCorners) ?? theme.linkCorners
        theme.pageBackground = value(.pageBackground)
        theme.gridColor = value(.gridColor)
        theme.gridStrength = min(2, max(0, value(.gridStrength) ?? 1))
        theme.weekendColor = value(.weekendColor)
        theme.headerBackground = value(.headerBackground)
        theme.headerText = value(.headerText)
        theme.todayLine = value(.todayLine)
        theme.secondaryText = value(.secondaryText)
        theme.statusColors = value(.statusColors) ?? theme.statusColors
        self = theme
    }

    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(baseID, forKey: .baseID)
        try c.encode(name, forKey: .name)
        if isModified { try c.encode(true, forKey: .isModified) }
        try c.encodeIfPresent(savedID, forKey: .savedID)
        try c.encode(palette, forKey: .palette)
        // Keyed by the kind's name, in a stable order, so the file is a
        // readable object rather than Swift's array-of-pairs encoding.
        let kinds = Dictionary(uniqueKeysWithValues: kindColors.map { ($0.key.rawValue, $0.value) })
        try c.encode(kinds, forKey: .kindColors)
        try c.encodeIfPresent(fontFamily, forKey: .fontFamily)
        try c.encode(textScale, forKey: .textScale)
        try c.encode(barCorners, forKey: .barCorners)
        try c.encode(barHeight, forKey: .barHeight)
        try c.encode(progressStyle, forKey: .progressStyle)
        try c.encode(milestoneShape, forKey: .milestoneShape)
        try c.encode(summaryStyle, forKey: .summaryStyle)
        try c.encodeIfPresent(linkColor, forKey: .linkColor)
        try c.encode(linkWidth, forKey: .linkWidth)
        try c.encode(linkCorners, forKey: .linkCorners)
        try c.encodeIfPresent(pageBackground, forKey: .pageBackground)
        try c.encodeIfPresent(gridColor, forKey: .gridColor)
        try c.encode(gridStrength, forKey: .gridStrength)
        try c.encodeIfPresent(weekendColor, forKey: .weekendColor)
        try c.encodeIfPresent(headerBackground, forKey: .headerBackground)
        try c.encodeIfPresent(headerText, forKey: .headerText)
        try c.encodeIfPresent(todayLine, forKey: .todayLine)
        try c.encodeIfPresent(secondaryText, forKey: .secondaryText)
        try c.encode(statusColors, forKey: .statusColors)
    }
}

// MARK: - Charts

nonisolated extension GanttItem {
    /// The colour a file from before themes most likely meant as "the
    /// default": the Mac's old blue for every kind, or the port's own
    /// colour for this one. Such an item follows its theme; any other
    /// colour was chosen, and stays.
    static func followedDefaultBeforeThemes(_ color: ItemColor, kind: PrimitiveKind) -> Bool {
        macDefaultBlues.contains { color.matchesRGB($0) }
            || (ChartTheme.classicKindColors[kind].map { color.matchesRGB($0) } ?? false)
    }

    /// SwiftUI's `.blue`, which every new item took before themes, as it
    /// resolved in light and dark appearance on the macOS releases the app
    /// has run on. Listed rather than read from `Color.blue` at run time,
    /// which follows today's appearance, and so the port can list the same.
    static let macDefaultBlues = ["007AFF", "0A84FF", "0088FF", "0091FF"].map { ItemColor(hex: $0) }
}

nonisolated extension ChartModel {
    /// Rewrites every themed item's stored colour from the chart's theme.
    /// Part of `settleDerivedFields()`, so a new item, a pasted one, and
    /// one the assistant recoloured by slot all land in the right colour.
    /// An item following its theme takes its colour rule's colour, where
    /// the chart has one and it applies (see `ColorRule`).
    mutating func resolveThemeColors() {
        if colorRule == .phase { assignPhaseSlots() }
        let critical = colorRule == .criticalPath ? criticalPathAnalysis() : nil
        let today = todayDay
        for index in items.indices {
            guard var resolved = theme.resolve(items[index]) else { continue }
            if items[index].themeColor == .kindDefault, let colorRule,
               let ruled = ruleColor(for: items[index], rule: colorRule, criticalPath: critical, today: today) {
                resolved = ruled
                resolved.opacity = items[index].color.opacity
            }
            if items[index].color != resolved { items[index].color = resolved }
        }
    }

    /// Whether anything has a colour of its own that a theme change
    /// would otherwise leave alone: a custom fill or label colour.
    var hasCustomColors: Bool {
        items.contains { $0.themeColor == .custom || $0.textColor != nil }
    }

    /// Switches to `theme`. With `restyleCustom`, items with a colour of
    /// their own give it up for their kind's, fill and label alike.
    mutating func applyTheme(_ theme: ChartTheme, restyleCustom: Bool = false) {
        self.theme = theme
        if restyleCustom {
            for index in items.indices {
                items[index].themeColor = .kindDefault
                items[index].textColor = nil
            }
        }
        resolveThemeColors()
    }

    /// Sets one item's fill outright: a palette slot, the kind's default,
    /// or (for `.custom`) the colour given.
    mutating func setColor(_ reference: ThemeColor, custom: ItemColor? = nil, for id: UUID) {
        guard let index = items.firstIndex(where: { $0.id == id }) else { return }
        // Colouring by phase, a swatch picked on a phase's summary is the
        // whole phase's colour.
        if colorRule == .phase, case .palette(let slot) = reference,
           items[index].kind == .summary, items[index].parentID == nil, items[index].themeColor == .kindDefault {
            items[index].phaseSlot = slot
            resolveThemeColors()
            return
        }
        items[index].themeColor = reference
        if reference == .custom, var custom {
            custom.opacity = items[index].color.opacity
            items[index].color = custom
        }
        if let resolved = theme.resolve(items[index]) { items[index].color = resolved }
    }
}

nonisolated extension ChartProject {
    /// Gives `theme` to the tab `id`, and to every tab while they're
    /// locked together.
    mutating func applyTheme(_ theme: ChartTheme, restyleCustom: Bool = false, toSheet id: UUID) {
        for sheet in sheets where themesLinked || sheet.id == id {
            var chart = sheet.chart
            chart.applyTheme(theme, restyleCustom: restyleCustom)
            setChart(chart, forSheet: sheet.id)
        }
    }

    /// Locks the tabs' themes together or apart. Locking brings every tab
    /// into line with the one in front.
    mutating func setThemesLinked(_ linked: Bool) {
        themesLinked = linked
        if linked {
            applyTheme(activeChart.theme, toSheet: activeSheetID)
            setColorRule(activeChart.colorRule, toSheet: activeSheetID)
        }
    }
}

// MARK: - Shared shape geometry

nonisolated extension ItemColor {
    /// A filled box's border: a little darker than the fill, or a neutral
    /// grey around a fill so pale that darker would still vanish.
    var boxBorder: ItemColor {
        if luminance > 0.94 { return ItemColor(hex: "9A9FA8") }
        return ItemColor(red: red * 0.72, green: green * 0.72, blue: blue * 0.72, opacity: opacity)
    }
}

/// The outlines a theme's shapes take, as polygons, so the canvas's
/// shapes and the SVG export draw exactly the same thing.
nonisolated enum ThemeGeometry {
    static func milestone(_ style: MilestoneStyle, in rect: CGRect) -> [CGPoint] {
        switch style {
        case .triangle:
            [CGPoint(x: rect.midX, y: rect.maxY), CGPoint(x: rect.minX, y: rect.minY), CGPoint(x: rect.maxX, y: rect.minY)]
        case .diamond:
            [CGPoint(x: rect.midX, y: rect.minY), CGPoint(x: rect.maxX, y: rect.midY),
             CGPoint(x: rect.midX, y: rect.maxY), CGPoint(x: rect.minX, y: rect.midY)]
        }
    }

    static func summary(_ style: SummaryStyle, in rect: CGRect) -> [CGPoint] {
        switch style {
        case .bracket:
            let capHeight = min(rect.height * 0.6, 10)
            let capWidth = min(rect.width * 0.3, 10)
            let barBottom = rect.minY + rect.height - capHeight
            return [
                CGPoint(x: rect.minX, y: rect.minY), CGPoint(x: rect.maxX, y: rect.minY),
                CGPoint(x: rect.maxX, y: barBottom), CGPoint(x: rect.maxX - capWidth, y: rect.maxY),
                CGPoint(x: rect.maxX - capWidth, y: barBottom), CGPoint(x: rect.minX + capWidth, y: barBottom),
                CGPoint(x: rect.minX + capWidth, y: rect.maxY), CGPoint(x: rect.minX, y: barBottom),
            ]
        case .thinBar:
            // A thin rule across the span, with short ticks down at each
            // end so it still reads as enclosing what's beneath it.
            let thickness = max(2, rect.height * 0.3)
            let tick = min(max(2, thickness * 0.8), rect.width / 4)
            let top = rect.midY - thickness / 2
            return [
                CGPoint(x: rect.minX, y: top), CGPoint(x: rect.maxX, y: top),
                CGPoint(x: rect.maxX, y: rect.maxY), CGPoint(x: rect.maxX - tick, y: rect.maxY),
                CGPoint(x: rect.maxX - tick, y: top + thickness), CGPoint(x: rect.minX + tick, y: top + thickness),
                CGPoint(x: rect.minX + tick, y: rect.maxY), CGPoint(x: rect.minX, y: rect.maxY),
            ]
        }
    }

    /// A polyline with its corners rounded off by up to `radius`, as a
    /// series of straight runs and quadratic curves: the start point,
    /// then for each interior corner the point where the curve begins,
    /// the corner itself as control point, and where it ends.
    static func roundedPolyline(_ points: [CGPoint], radius: CGFloat) -> [(line: CGPoint, curve: (control: CGPoint, end: CGPoint)?)] {
        guard points.count > 2, radius > 0 else { return points.map { ($0, nil) } }
        var out: [(line: CGPoint, curve: (control: CGPoint, end: CGPoint)?)] = [(points[0], nil)]
        for index in 1..<(points.count - 1) {
            let previous = points[index - 1], corner = points[index], next = points[index + 1]
            let inLength = hypot(corner.x - previous.x, corner.y - previous.y)
            let outLength = hypot(next.x - corner.x, next.y - corner.y)
            let r = min(radius, inLength / 2, outLength / 2)
            guard r > 0.5 else { out.append((corner, nil)); continue }
            let start = CGPoint(x: corner.x - (corner.x - previous.x) / inLength * r,
                                y: corner.y - (corner.y - previous.y) / inLength * r)
            let end = CGPoint(x: corner.x + (next.x - corner.x) / outLength * r,
                              y: corner.y + (next.y - corner.y) / outLength * r)
            out.append((start, (corner, end)))
        }
        out.append((points[points.count - 1], nil))
        return out
    }
}
