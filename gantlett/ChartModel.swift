import Foundation
import UniformTypeIdentifiers
import CoreTransferable
import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// The kinds of scheduling primitives that can be placed on the chart.
nonisolated enum PrimitiveKind: String, Codable, CaseIterable, Identifiable, Sendable {
    case task
    case milestone
    case timeBar
    case text
    case separator
    case callout
    case textBox
    case summary
    case arrow
    case box

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .task: "Task"
        case .milestone: "Milestone"
        case .timeBar: "Time Bar"
        case .text: "Text"
        case .separator: "Separator"
        case .callout: "Callout"
        case .textBox: "Text Box"
        case .summary: "Summary Task"
        case .arrow: "Arrow"
        case .box: "Box"
        }
    }

    var defaultName: String {
        switch self {
        case .task: "Task"
        case .milestone: "Milestone"
        case .timeBar: "Time Bar"
        case .text: "Text"
        case .separator: "Separator"
        case .callout: "Callout"
        case .textBox: "Text Box"
        case .summary: "Summary"
        case .arrow: "Arrow"
        case .box: "Box"
        }
    }

    /// Whether an item of this kind can be in a summary task: the schedule
    /// kinds. Time bars and the annotation kinds never nest (see
    /// `Grouping`).
    var canNestInSummary: Bool {
        self == .task || self == .milestone || self == .summary
    }

    /// Free-form annotation kinds that, lacking any inherent schedule
    /// meaning of their own, implicitly glue themselves to whichever
    /// schedule item they're dropped or dragged next to — see
    /// `GanttCanvasView.updateImplicitAnchor`. This is the prototype fix
    /// for the mixed-metaphor drift where a decoration positioned by
    /// absolute day/row separates visibly from the task it was labeling
    /// as soon as the chart is zoomed.
    var canImplicitlyAnchor: Bool {
        self == .text || self == .callout || self == .textBox || self == .arrow
    }

    /// Schedule primitives an annotation (see `canImplicitlyAnchor`) can
    /// attach itself to. Deliberately excludes other annotations, so an
    /// anchor chain can never form.
    var canBeAnchorTarget: Bool {
        self == .task || self == .milestone || self == .summary
    }

    /// The schedule kinds that can be added to the timeline band (see
    /// `GanttItem.showsOnTimeline`) — the ones with
    /// a span or a date to roll up, which decorations don't have.
    var canShowOnTimeline: Bool {
        self == .task || self == .milestone || self == .summary
    }

    /// Whether the item's name is drawn on the chart. A box's isn't: it's
    /// a region of the page, and its name only identifies it (see
    /// docs/spec/boxes.md).
    var drawsLabel: Bool { self != .box }
}

/// A box's fill blending from its own colour to `color`, along a line at
/// `angle` degrees through its unit square (0 left to right, 90 top to
/// bottom). The second colour is fixed rather than themed, so a theme
/// change or colour rule moves only the first.
nonisolated struct FillGradient: Codable, Equatable, Sendable {
    var color: ItemColor
    var angle: Double = 90

    /// The gradient line's ends in the box's unit square, which every
    /// renderer maps onto the box and draws with bands perpendicular to
    /// the line on the page (SVG's `userSpaceOnUse`, not its bounding-box
    /// units, which would skew a diagonal).
    var unitEndpoints: (start: CGPoint, end: CGPoint) {
        let radians = angle * .pi / 180
        let dx = cos(radians) / 2, dy = sin(radians) / 2
        return (CGPoint(x: 0.5 - dx, y: 0.5 - dy), CGPoint(x: 0.5 + dx, y: 0.5 + dy))
    }

    /// `unitEndpoints` placed on `rect`.
    func endpoints(in rect: CGRect) -> (start: CGPoint, end: CGPoint) {
        let (start, end) = unitEndpoints
        return (CGPoint(x: rect.minX + rect.width * start.x, y: rect.minY + rect.height * start.y),
                CGPoint(x: rect.minX + rect.width * end.x, y: rect.minY + rect.height * end.y))
    }

    /// An angle folded into 0 up to 360.
    static func normalized(_ angle: Double) -> Double {
        let folded = angle.truncatingRemainder(dividingBy: 360)
        return folded < 0 ? folded + 360 : folded
    }

    /// What turning a gradient on starts with: the fill lightened, or
    /// darkened when it's already pale, so the blend is visible either way.
    static func seeded(from fill: ItemColor) -> FillGradient {
        let color = fill.luminance > 0.6
            ? ItemColor(red: fill.red * 0.75, green: fill.green * 0.75, blue: fill.blue * 0.75)
            : ItemColor(red: fill.red + (1 - fill.red) * 0.6, green: fill.green + (1 - fill.green) * 0.6,
                        blue: fill.blue + (1 - fill.blue) * 0.6)
        return FillGradient(color: color)
    }
}

/// A freeform RGBA color, stored as plain components so it can be encoded
/// directly (SwiftUI's `Color` has no `Codable` conformance of its own).
nonisolated struct ItemColor: Codable, Equatable, Sendable {
    var red: Double
    var green: Double
    var blue: Double
    var opacity: Double

    var color: Color { Color(red: red, green: green, blue: blue, opacity: opacity) }

    init(red: Double, green: Double, blue: Double, opacity: Double = 1) {
        self.red = red
        self.green = green
        self.blue = blue
        self.opacity = opacity
    }

    init(color: Color) {
        let components = ItemColor.components(of: color)
        red = components.red
        green = components.green
        blue = components.blue
        opacity = components.opacity
    }
}

/// Horizontal alignment of wrapped/multi-line text within a callout or
/// text box, i.e. how each line lines up relative to the others.
nonisolated enum HorizontalTextAlign: String, Codable, CaseIterable, Sendable {
    case leading, center, trailing

    var textAlignment: TextAlignment {
        switch self {
        case .leading: .leading
        case .center: .center
        case .trailing: .trailing
        }
    }

    var alignment: HorizontalAlignment {
        switch self {
        case .leading: .leading
        case .center: .center
        case .trailing: .trailing
        }
    }
}

/// Vertical positioning of the whole text block within a callout or text
/// box's bounds.
nonisolated enum VerticalTextAlign: String, Codable, CaseIterable, Sendable {
    case top, center, bottom

    var alignment: VerticalAlignment {
        switch self {
        case .top: .top
        case .center: .center
        case .bottom: .bottom
        }
    }
}

/// The typefaces offered in the inspector's Text tab, named rather than
/// numeric so the same choice can be handed to SwiftUI (canvas), AppKit
/// (measurement), and SVG's numeric `font-weight` (export) without any
/// one of them drifting from the others.
nonisolated enum TextWeight: String, Codable, CaseIterable, Identifiable, Sendable {
    case light, regular, medium, semibold, bold, heavy

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .light: "Light"
        case .regular: "Regular"
        case .medium: "Medium"
        case .semibold: "Semibold"
        case .bold: "Bold"
        case .heavy: "Heavy"
        }
    }

    var fontWeight: Font.Weight {
        switch self {
        case .light: .light
        case .regular: .regular
        case .medium: .medium
        case .semibold: .semibold
        case .bold: .bold
        case .heavy: .heavy
        }
    }

    var platformWeight: PlatformFont.Weight {
        switch self {
        case .light: .light
        case .regular: .regular
        case .medium: .medium
        case .semibold: .semibold
        case .bold: .bold
        case .heavy: .heavy
        }
    }

    /// `NSFontManager`'s own 0–15 weight scale, where 5 is book/regular
    /// and 9 is bold — needed for family lookups, which don't take an
    /// `PlatformFont.Weight`.
    var fontManagerWeight: Int {
        switch self {
        case .light: 3
        case .regular: 5
        case .medium: 6
        case .semibold: 8
        case .bold: 9
        case .heavy: 11
        }
    }

    var svgValue: Int {
        switch self {
        case .light: 300
        case .regular: 400
        case .medium: 500
        case .semibold: 600
        case .bold: 700
        case .heavy: 800
        }
    }

    /// Whether the Text tab's Bold button reads as lit at this weight.
    var isBold: Bool { self == .semibold || self == .bold || self == .heavy }
}

/// The colours a label inside a task's bar takes over the bar's done and
/// remaining parts (see `GanttItem.barLabelInk`).
nonisolated struct BarLabelInk: Equatable {
    var done: ItemColor
    var remaining: ItemColor
    /// How much of the bar's width, 0 to 1, is the done part.
    var doneShare: Double

    /// The colour at the bar's start, and all along it unless it's split.
    var start: ItemColor { doneShare > 0 ? done : remaining }

    /// Whether the label changes colour partway along the bar.
    var isSplit: Bool { doneShare > 0 && doneShare < 1 && done != remaining }
}

/// An item label's text attributes, resolved once into the concrete form
/// the non-SwiftUI renderers need (SVG export, print, line measurement)
/// so they can't drift from what the canvas draws.
nonisolated struct LabelStyle {
    var nsFont: PlatformFont
    /// The family to name in SVG, or nil to use the export's own
    /// system-font stack — so an item whose font was never customized
    /// exports exactly as it did before this existed.
    var fontFamily: String?
    var weight: TextWeight
    var italic: Bool
    var underline: Bool
    var strikethrough: Bool
    var color: ItemColor
    /// Line height as a multiple of the font's natural one.
    var lineSpacingMultiple: Double

    /// The same size at a different point size, for the shrink-to-fit
    /// pass task labels get.
    func resized(to pointSize: CGFloat) -> LabelStyle {
        var copy = self
        copy.nsFont = PlatformFonts.resized(nsFont, to: pointSize)
        return copy
    }
}

/// When a resource is available to work: which days of the week it works
/// at all, and how long its working day is. The other half of how much
/// work a resource actually delivers is `Resource.availability`; this
/// part is what stretches an effort-driven task's span across the
/// weekends and days off that fall inside it.
/// A day nobody on the chart works (see docs/spec/resources.md): a date
/// and its name. Written as `{"date": "2026-12-25", "name": "Christmas Day"}`.
nonisolated struct Holiday: Codable, Equatable, Hashable, Sendable {
    /// Midnight at the start of the day, in the current calendar.
    var date: Date
    var name: String

    init(date: Date, name: String) {
        self.date = Calendar.current.startOfDay(for: date)
        self.name = name
    }

    private enum CodingKeys: String, CodingKey { case date, name }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        let text = try c.decode(String.self, forKey: .date)
        guard let date = Holiday.parse(text) else {
            throw DecodingError.dataCorruptedError(forKey: .date, in: c, debugDescription: "Not a yyyy-MM-dd date: \(text)")
        }
        self.init(date: date, name: try c.decodeIfPresent(String.self, forKey: .name) ?? "")
    }

    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(dayString, forKey: .date)
        try c.encode(name, forKey: .name)
    }

    var dayString: String {
        let parts = Calendar.current.dateComponents([.year, .month, .day], from: date)
        return String(format: "%04d-%02d-%02d", parts.year ?? 2000, parts.month ?? 1, parts.day ?? 1)
    }

    static func parse(_ text: String) -> Date? {
        let parts = text.split(separator: "-").compactMap { Int($0) }
        guard parts.count == 3 else { return nil }
        return Calendar.current.date(from: DateComponents(year: parts[0], month: parts[1], day: parts[2]))
    }
}

/// A period a resource is away (see `Resource.leave`): its first and last
/// day, inclusive, and why. Written as
/// `{"from": "2026-10-05", "to": "2026-10-09", "note": "Conference"}`.
nonisolated struct LeavePeriod: Codable, Equatable, Hashable, Sendable {
    var from: Date
    var to: Date
    var note: String

    /// A period entered back to front is turned the right way round.
    init(from: Date, to: Date, note: String = "") {
        let a = Calendar.current.startOfDay(for: from), b = Calendar.current.startOfDay(for: to)
        self.from = min(a, b)
        self.to = max(a, b)
        self.note = note
    }

    private enum CodingKeys: String, CodingKey { case from, to, note }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        let fromText = try c.decode(String.self, forKey: .from)
        let toText = try c.decodeIfPresent(String.self, forKey: .to) ?? fromText
        guard let start = Holiday.parse(fromText), let end = Holiday.parse(toText) else {
            throw DecodingError.dataCorruptedError(forKey: .from, in: c, debugDescription: "Not yyyy-MM-dd dates")
        }
        self.init(from: start, to: end, note: try c.decodeIfPresent(String.self, forKey: .note) ?? "")
    }

    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(Holiday(date: from, name: "").dayString, forKey: .from)
        try c.encode(Holiday(date: to, name: "").dayString, forKey: .to)
        try c.encode(note, forKey: .note)
    }
}

nonisolated struct WorkCalendar: Codable, Equatable, Sendable {
    /// Weekday numbers exactly as `Calendar` numbers them — Sunday = 1
    /// through Saturday = 7 — so a working day can be tested directly
    /// against `Calendar.component(.weekday, from:)` without a second
    /// mapping to get out of step with the chart's weekend shading.
    var workingWeekdays: Set<Int>
    /// Hours in one working day, before `Resource.availability` scales it.
    var hoursPerDay: Double

    /// Monday to Friday, eight hours a day: what a resource gets unless
    /// someone says otherwise, and what the one fictional resource an
    /// unallocated task is sized against uses (see
    /// `ChartModel.assumedResource`).
    static let standard = WorkCalendar(workingWeekdays: [2, 3, 4, 5, 6], hoursPerDay: 8)

    /// The presets offered in the inspector, named so the picker and the
    /// AI's `workCalendar` field agree on the same vocabulary. Anything
    /// outside these still round-trips fine — the picker just shows
    /// "Custom" for it.
    static let fiveDay = standard
    static let sevenDay = WorkCalendar(workingWeekdays: [1, 2, 3, 4, 5, 6, 7], hoursPerDay: 8)
    static let fourDay = WorkCalendar(workingWeekdays: [2, 3, 4, 5], hoursPerDay: 8)

    static let weekdaySymbols = ["", "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"]

    func isWorkingDay(_ weekday: Int) -> Bool { workingWeekdays.contains(weekday) }

    /// "Mon–Fri" where the working days are contiguous, else a plain list
    /// ("Mon, Wed, Fri") — the inspector's one-line summary.
    var shortDescription: String {
        let days = workingWeekdays.sorted()
        guard let first = days.first, let last = days.last else { return "No working days" }
        let names = days.compactMap { Self.weekdaySymbols.indices.contains($0) ? Self.weekdaySymbols[$0] : nil }
        if days.count > 2, last - first == days.count - 1 {
            return "\(Self.weekdaySymbols[first])–\(Self.weekdaySymbols[last])"
        }
        return names.joined(separator: ", ")
    }
}

/// A person or a team of people that work can be allocated to. A team is
/// deliberately the same type as a person rather than a container of
/// people: `availability` is a plain multiplier, so a three-person team
/// is just a resource at 300% — there is no roster to keep in step, and
/// nothing in the scheduling math needs to know the difference.
nonisolated struct Resource: Identifiable, Codable, Equatable, Sendable {
    var id: UUID = UUID()
    var name: String
    /// How much of the work calendar this resource actually gives to this
    /// project, as a multiplier: 1 is full time, 0.5 half time, 3 a
    /// three-person team. Shown as a percentage in the inspector, per the
    /// panel's usual convention.
    var availability: Double = 1
    var workCalendar: WorkCalendar = .standard
    /// The badge color on the task bar. Separate from any item's color so
    /// a resource stays recognizable across differently-colored tasks.
    var color: ItemColor = ItemColor(color: .teal)
    var notes: String = ""
    /// Periods this resource doesn't work, however its calendar reads, in
    /// date order (see docs/spec/resources.md).
    var leave: [LeavePeriod] = []
    /// Who this stands for somewhere else (see `ExternalReference`), if anybody.
    /// Saved as `external`, through `unknown`.
    var external: ExternalReference? = nil
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    init(id: UUID = UUID(), name: String, availability: Double = 1,
         workCalendar: WorkCalendar = .standard,
         color: ItemColor = ItemColor(color: .teal), notes: String = "") {
        self.id = id
        self.name = name
        self.availability = availability
        self.workCalendar = workCalendar
        self.color = color
        self.notes = notes
    }

    /// Hours this resource delivers on one of its own working days —
    /// the calendar's day length scaled by how available it is. This is
    /// the number effort-driven duration actually divides by.
    var hoursPerWorkingDay: Double {
        max(0, availability) * max(0, workCalendar.hoursPerDay)
    }

    /// The one or two letters drawn in the mini badge on a task bar:
    /// the initial of each of the first two words ("Build Team" → "BT"),
    /// or the first two letters of a single-word name ("Alice" → "AL").
    var initials: String {
        let words = name.split(whereSeparator: { $0.isWhitespace || $0 == "-" || $0 == "_" })
        switch words.count {
        case 0: return "?"
        case 1: return String(words[0].prefix(2)).uppercased()
        default: return words.prefix(2).compactMap(\.first).map(String.init).joined().uppercased()
        }
    }

    /// The fill cycle new resources are created from, so a handful of
    /// resources are distinguishable on a task bar without anyone having
    /// to pick colors by hand.
    static let palette: [ItemColor] = [
        ItemColor(color: .teal), ItemColor(color: .indigo), ItemColor(color: .pink),
        ItemColor(color: .green), ItemColor(color: .orange), ItemColor(color: .purple),
        ItemColor(color: .brown), ItemColor(color: .cyan)
    ]

    /// Hand-written so every field but `name` falls back to its default
    /// when absent, the same `decodeIfPresent` pattern the rest of the
    /// model uses (see `Dependency.init(from:)`) — a resource written by
    /// a future build with extra fields still opens here.
    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        id = try container.decodeIfPresent(UUID.self, forKey: .id) ?? UUID()
        name = try container.decode(String.self, forKey: .name)
        availability = try container.decodeIfPresent(Double.self, forKey: .availability) ?? 1
        workCalendar = try container.decodeIfPresent(WorkCalendar.self, forKey: .workCalendar) ?? .standard
        color = try container.decodeIfPresent(ItemColor.self, forKey: .color) ?? ItemColor(color: .teal)
        notes = try container.decodeIfPresent(String.self, forKey: .notes) ?? ""
        leave = ((try? container.decodeIfPresent([LeavePeriod].self, forKey: .leave)) ?? nil ?? []).sorted { $0.from < $1.from }
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
        external = unknown.take("external", ExternalReference.init(json:))
    }

    private enum CodingKeys: String, CodingKey {
        case id, name, availability, workCalendar, color, notes, leave
    }

    /// Written by hand so a resource with no leave writes no `leave` key,
    /// and one from a later build keeps what this one doesn't know.
    func encode(to encoder: Encoder) throws {
        try unknown.adding(external?.json, as: "external").encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(id, forKey: .id)
        try container.encode(name, forKey: .name)
        try container.encode(availability, forKey: .availability)
        try container.encode(workCalendar, forKey: .workCalendar)
        try container.encode(color, forKey: .color)
        try container.encode(notes, forKey: .notes)
        if !leave.isEmpty { try container.encode(leave, forKey: .leave) }
    }
}

/// How the mini resource badges sit on a task's bar, resolved once from
/// the bar's size so every renderer places them identically — the canvas
/// (`ItemNodeView.resourceBadges`), and SVG export/print
/// (`SVGChartRenderer.resourceBadges`). The bar's own size is what
/// decides how many appear at all: row height floors well below a
/// legible badge, and a short task has to keep room for its own name.
nonisolated struct ResourceBadgeLayout {
    /// Past three, individual initials stop reading as a list, so the
    /// rest collapse into a trailing "+N" counter.
    static let maxVisible = 3
    static let spacing: CGFloat = 2
    static let trailingInset: CGFloat = 4
    /// Below this the circle is too small for two letters to survive.
    static let minimumDiameter: CGFloat = 9

    var diameter: CGFloat
    /// The resources drawn with their own initials badge.
    var shown: [Resource]
    /// How many are folded into the "+N" counter; 0 when none are.
    var overflow: Int
    /// Width reserved on the bar's trailing end, which the label pads
    /// itself away from so a long name doesn't run under the badges.
    var stripWidth: CGFloat

    var isEmpty: Bool { shown.isEmpty && overflow == 0 }

    /// The counter badge's text: "+2" where it adds to badges beside
    /// it, but a bare count when it's the only badge the bar has room
    /// for, since then there's nothing for it to be "more than".
    var overflowLabel: String {
        guard overflow > 0 else { return "" }
        return shown.isEmpty ? "\(overflow)" : "+\(overflow)"
    }

    init(resources: [Resource], barSize: CGSize) {
        diameter = min(barSize.height - 6, 18)
        guard !resources.isEmpty, diameter >= Self.minimumDiameter else {
            shown = []
            overflow = 0
            stripWidth = 0
            return
        }
        let available = max(0, barSize.width / 2 - Self.trailingInset)
        let fits = Int(available / (diameter + Self.spacing))
        let visible = max(0, min(min(fits, Self.maxVisible), resources.count))
        guard visible > 0 else {
            shown = []
            overflow = 0
            stripWidth = 0
            return
        }
        if visible < resources.count {
            // The last slot becomes the counter rather than dropping the
            // overflow silently.
            shown = Array(resources.prefix(visible - 1))
            overflow = resources.count - shown.count
        } else {
            shown = resources
            overflow = 0
        }
        let slots = shown.count + (overflow > 0 ? 1 : 0)
        stripWidth = CGFloat(slots) * (diameter + Self.spacing) + Self.trailingInset
    }
}

/// A single object placed on the Gantt chart.
nonisolated struct GanttItem: Identifiable, Codable, Equatable, Sendable {
    var id: UUID = UUID()
    var kind: PrimitiveKind
    var name: String
    /// Vertical lane index, starting at 0. Ignored for time bars.
    var row: Int
    /// Offset in days from the project start date. Ignored for separators,
    /// which always span the full width of the chart. For a summary task,
    /// this is derived (see `ChartModel.recomputeSummarySpans`) and should
    /// not be set directly.
    var startDay: Double
    /// Length in days. Zero for milestones, time bars, callouts, and text.
    /// For a summary task, this is derived — see `startDay`. Historically
    /// also a text box's or arrow's width (`dayWidth * durationDays`),
    /// which made it drift with zoom exactly like the drift `widthPoints`
    /// now fixes; still used as that fallback width — in reference
    /// day-width units, see `ChartMetrics.referenceDayWidth` — for a text
    /// box/arrow that predates `widthPoints`, or one created by the AI,
    /// which still only knows to set this field. A human resizing either
    /// from its handle or the inspector sets `widthPoints` instead, which
    /// then wins.
    var durationDays: Double
    var notes: String = ""
    var color: ItemColor = ItemColor(color: .blue)
    /// Where `color` comes from: the chart theme's colour for this kind
    /// (what a new item gets), one of its palette slots, or a colour
    /// chosen outright. `color` always holds the resolved value, kept so
    /// by `ChartModel.resolveThemeColors()`, so anything drawing the item
    /// just reads `color`.
    var themeColor: ThemeColor = .kindDefault
    /// A top-level summary's phase colour, as a palette slot, for the
    /// phase colour rule. Kept when the rule is off, so the phase has the
    /// same colour next time.
    var phaseSlot: Int? = nil
    /// Uniform size multiplier on top of the kind's base rendered size.
    /// Ignored for time bars, which always span the full chart height, and
    /// for text, callouts, and text boxes, which use `heightRows` instead.
    var sizeScale: Double = 1
    /// Height in row-units for the kinds that aren't pinned to a single
    /// row's height: text, callout, and text box. A value of 1 renders at
    /// the kind's normal single-row size; larger values let the object
    /// grow past its own row and freely overlap the rows above/below it,
    /// which are otherwise not reserved or reflowed for it. Ignored for
    /// every other kind, whose vertical size is schedule/row-locked and
    /// governed by `sizeScale` instead.
    var heightRows: Double = 1
    /// A text box's or arrow's width/length in points, set once it's been
    /// resized from its handle or the inspector — see `durationDays`'s
    /// doc comment for why this exists and what a `nil` value falls back
    /// to. Unlike a task's width, deliberately not day-based: neither a
    /// text box's content nor an arrow's role as a free-form pointer
    /// gets longer or shorter as the project's schedule changes, so
    /// their width shouldn't be re-derived from `dayWidth` (which is what
    /// made both drift with zoom before this existed). `nil` for every
    /// other kind: text and callout don't have an independent width at
    /// all, and a task derives it from `durationDays` normally, since a
    /// task's width *is* legitimately schedule-driven.
    var widthPoints: Double? = nil
    /// Rotation in degrees. Only meaningful for text objects and arrows.
    var rotation: Double = 0
    /// How the (possibly multi-line) text lines up with itself, and where
    /// that text block sits within the shape. Only meaningful for callouts
    /// and text boxes, which support multi-line text.
    var horizontalTextAlign: HorizontalTextAlign = .center
    var verticalTextAlign: VerticalTextAlign = .center

    // MARK: Text attributes
    //
    // The inspector's Text tab. Every one of these is `nil`/false/1 by
    // default, meaning "however this kind has always drawn its label" —
    // both so old files need no migration (the synthesized decoder falls
    // back to these defaults) and so an item nobody has restyled renders
    // byte-for-byte as it did before these existed.

    /// Font family name, or nil for the system font.
    var fontName: String? = nil
    /// Explicit point size, or nil for `defaultFontSize`.
    var fontSize: Double? = nil
    /// Explicit typeface, or nil for `defaultFontWeight`.
    var fontWeight: TextWeight? = nil
    var isItalic: Bool = false
    var isUnderlined: Bool = false
    var isStruckThrough: Bool = false
    /// Label color, or nil for whatever the kind's own default is — white
    /// inside a task or callout, the item's color for a text object or
    /// text box, grey for the side labels — which is why this can't just
    /// default to a fixed color.
    var textColor: ItemColor? = nil
    /// Line height as a multiple of the font's natural one. Only
    /// meaningful for the kinds whose label can wrap (callout, text box).
    var lineSpacing: Double = 1
    /// Stroke width in points: an arrow's line, or a box's outline (0 for
    /// none). Unused by every other kind.
    var lineWeight: Double = 2
    /// A box's gradient fill, or nil for a solid one. Only meaningful for
    /// boxes.
    var gradient: FillGradient? = nil
    /// Whether a box is filled, or only outlined. Only meaningful for
    /// boxes; an unfilled one draws no fill or gradient, and is hit only
    /// on its outline, so it frames a region without covering it.
    var isFilled: Bool = true
    /// Fraction of the task's duration considered done, 0...100. Only
    /// meaningful for tasks. For a summary task, this is a derived
    /// duration-weighted rollup of its children (see `recomputeSummarySpans`).
    var percentComplete: Double = 0
    /// The summary task this item is nested under, or nil if top-level.
    var parentID: UUID? = nil

    // MARK: Resources

    /// The resources allocated to this task, in the order their badges
    /// are drawn on its bar (see `ItemNodeView.resourceBadges`). Only
    /// meaningful for tasks: a milestone has no work to do, and a
    /// summary's span is derived from its children, so allocating to
    /// either would have nothing to act on.
    var resourceIDs: [UUID] = []
    /// Total hours of work this task represents, if it's effort-driven.
    /// `nil` — the default, and what every task created before this
    /// existed stays — means the task's `durationDays` is set directly
    /// by the user and resources are informational only. Once set, the
    /// relationship inverts: hours plus the allocated resources' daily
    /// capacity determine `durationDays`, recomputed on every mutation
    /// by `ChartModel.recomputeEffortDrivenDurations()`.
    var allocatedHours: Double? = nil
    /// The markers this item carries (see `MarkerDefinition`), one value
    /// per marker. Only tasks, milestones, and summaries carry any.
    var markers: [MarkerValue] = []

    /// Whether this task's duration is derived from `allocatedHours`
    /// rather than set directly — i.e. whether the Schedule tab shows
    /// Duration as a read-only readout.
    var isEffortDriven: Bool { kind == .task && allocatedHours != nil }
    /// A task with resources and no hours counts its duration in working
    /// days (see `workDays`), its calendar span derived from them.
    var isWorkingDayTask: Bool { kind == .task && !resourceIDs.isEmpty && allocatedHours == nil }
    /// A task whose span is counted in working days: a working-day task or
    /// an effort-driven one. It never starts on a day nobody on it works,
    /// and its slack is counted in the days they do.
    var countsWorkingDays: Bool { kind == .task && (isWorkingDayTask || isEffortDriven) }

    /// For an implicitly-anchorable annotation (`PrimitiveKind.canImplicitlyAnchor`):
    /// the schedule item this one is glued to, established automatically
    /// when it's dropped or dragged within snapping distance of one (see
    /// `GanttCanvasView.updateImplicitAnchor`) — nil if it's currently
    /// free-floating. Both optional (rather than defaulting `anchorItemID`
    /// to some sentinel) purely so old files missing this key entirely
    /// decode as "unanchored" with no migration needed.
    var anchorItemID: UUID? = nil
    /// The fixed offset, in points (not days/rows), from the anchor's
    /// rect origin to this item's own — captured at the moment the
    /// anchor was established. Points rather than day/row units is the
    /// actual fix for the drift this exists to solve: a day-unit gap
    /// gets multiplied by `dayWidth` as the chart zooms in, while a
    /// point offset stays visually constant regardless of zoom.
    var anchorOffsetPoints: CGSize? = nil

    /// Where a callout's speech-bubble tail points, as a point offset
    /// from its fixed base on the body's bottom edge (see
    /// `GanttItem.calloutTailBaseInset`) — draggable via its own handle
    /// on the canvas. `nil` reproduces the tail's original fixed
    /// look (pointing straight down). Only meaningful for callouts.
    var calloutTailTip: CGSize? = nil

    /// Whether this item appears on the chart's timeline band (see
    /// `TimelineLayout`). Only
    /// meaningful for the schedule kinds (`PrimitiveKind.canShowOnTimeline`);
    /// the band reads it only while `ChartModel.showsTimeline` is on, so
    /// flagging items is harmless while the band itself is hidden.
    var showsOnTimeline: Bool = false
    /// A working-day task's duration in working days: the days its
    /// resources work on it, which `durationDays` (its calendar span) is
    /// derived from, skipping days none of them works and the chart's
    /// holidays. Nil for every other item.
    var workDays: Int? = nil
    /// Keynote's Lock: true while the object is locked against moving,
    /// resizing, and deleting by hand, and nil otherwise, so an unlocked
    /// object writes no `locked` key (see `isLocked`).
    var locked: Bool? = nil
    /// True while a summary is collapsed, hiding what it holds, and nil
    /// otherwise, so an open one writes no `collapsed` key (see
    /// `isCollapsed` and `Folding`).
    var collapsed: Bool? = nil
    /// Where a task's, milestone's, or summary's label goes (see
    /// `LabelPlacement`), or nil for Automatic: the chart's default.
    var labelPosition: LabelPosition? = nil

    /// When this item was planned to start and finish as of the last time
    /// a baseline was set (see `ChartModel.setBaseline`), or nil if it
    /// has never been baselined. Absolute dates rather than day offsets
    /// like `startDay`: a baseline records a commitment on the calendar,
    /// so moving the whole project later has to show as slip against it,
    /// and extending the project's start (which renumbers every offset)
    /// mustn't move it. `baselineFinish` is exclusive, like `endDay`.
    var baselineStart: Date? = nil
    var baselineFinish: Date? = nil
    /// The day it must be finished by, at its midnight, or nil (see
    /// Deadlines.swift). Saved as a plain day, `"2026-12-18"`.
    var deadline: Date? = nil
    /// How a task or milestone repeats, or nil when it doesn't (see
    /// Recurrence.swift). The item itself is the first occurrence.
    var recurrence: Recurrence? = nil
    /// What this stands for somewhere else (see `ExternalReference`), if anything.
    /// Saved as `external`, through `unknown`.
    var external: ExternalReference? = nil
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    var endDay: Double { startDay + durationDays }

    /// How far in from the body's bottom-left corner a callout's tail
    /// attaches, in points. A fixed anchor point rather than something
    /// that re-attaches to whichever edge faces the current tip (as a
    /// real speech bubble might) — simpler, and the tip itself is still
    /// freely draggable in any direction from there. Shared by every
    /// place that draws or measures the tail (canvas rendering/handle
    /// placement, SVG export, print bounding box) so they can't drift
    /// out of sync.
    static let calloutTailBaseInset: CGFloat = 16

    /// `calloutTailTip`, or the default straight-down tail every
    /// callout had before this field existed.
    var resolvedCalloutTailTip: CGSize {
        calloutTailTip ?? CGSize(width: 0, height: 8)
    }

    /// `widthPoints`'s fallback for a kind that has an independent,
    /// point-based width but hasn't been resized from it yet: a
    /// callout's original fixed 160pt, or a text box's/arrow's original
    /// day-derived width (see `durationDays`'s doc comment, and
    /// `ChartMetrics.referenceDayWidth`). `0` for every other kind,
    /// which doesn't use `widthPoints` at all.
    var fallbackWidthPoints: Double {
        switch kind {
        case .callout: 160
        case .textBox, .arrow: ChartMetrics.referenceDayWidth * durationDays
        default: 0
        }
    }

    // MARK: Resolved text attributes

    /// The point size this kind's label has always drawn at. Used as the
    /// starting value in the inspector, and wherever an explicit size is
    /// needed even though the user hasn't chosen one (SVG export, line
    /// measurement) — so these must stay in step with the semantic fonts
    /// `ItemNodeView` passes as each label's default.
    var defaultFontSize: Double {
        switch kind {
        case .task, .textBox: 13
        case .text: 17
        case .milestone, .timeBar, .separator, .summary, .callout, .arrow, .box: 11
        }
    }

    /// Text objects have always drawn a touch heavier than everything
    /// else, being standalone annotations rather than labels inside a
    /// shape.
    var defaultFontWeight: TextWeight { kind == .text ? .medium : .regular }

    var resolvedFontSize: Double { fontSize ?? defaultFontSize }
    var resolvedFontWeight: TextWeight { fontWeight ?? defaultFontWeight }

    /// Extra leading in points, as SwiftUI's `.lineSpacing` wants it.
    var extraLineSpacing: CGFloat {
        max(0, CGFloat(lineSpacing - 1) * CGFloat(resolvedFontSize))
    }

    /// The label's point size under `theme`: the item's own, or its
    /// kind's default scaled by the theme.
    func fontSize(in theme: ChartTheme) -> Double {
        fontSize ?? defaultFontSize * theme.textScale
    }

    /// The label's font family under `theme`, or nil for the system font.
    func fontFamily(in theme: ChartTheme) -> String? {
        fontName ?? theme.fontFamily
    }

    /// The label's SwiftUI font, built on top of the semantic font the
    /// kind draws with by default (`.callout`, `.caption`, …) and only
    /// replacing it outright once a family or size has actually been
    /// chosen, by the item or its theme. An untouched item in a theme
    /// that leaves type alone keeps rendering at whatever size that
    /// semantic font resolves to, including any Dynamic Type scaling.
    func labelFont(default base: Font, in theme: ChartTheme) -> Font {
        var font: Font
        let size = CGFloat(fontSize(in: theme))
        if let family = fontFamily(in: theme) {
            font = .custom(family, size: size)
        } else if fontSize != nil || theme.textScale != 1 {
            font = .system(size: size)
        } else {
            font = base
        }
        font = font.weight(resolvedFontWeight.fontWeight)
        return isItalic ? font.italic() : font
    }

    /// The label color this kind draws with when `textColor` hasn't been
    /// set. A label inside a fill (task, callout, text box) takes white
    /// or near-black, whichever reads on it; a text object is its own
    /// colour; a label beside its shape takes the theme's secondary text
    /// colour. The same rule on every platform (see docs/spec/themes.md).
    /// For a task, this is the colour its label starts in; one part done
    /// may change along the bar (`barLabelInk`).
    func defaultTextColor(in theme: ChartTheme) -> ItemColor {
        switch kind {
        case .task where theme.progressStyle == .lightenRemaining && percentComplete <= 0: .nearBlackLabel
        case .task, .callout, .textBox, .box: color.contrastingLabel
        case .text: color
        case .milestone, .timeBar, .separator, .summary, .arrow:
            theme.secondaryText ?? ItemColor(red: 0.56, green: 0.56, blue: 0.58, opacity: 1)
        }
    }

    /// The colours of a label inside a task's bar, against what is drawn
    /// beneath it: a theme that lightens the part still to do gives the bar
    /// two shades, and the label changes colour where they meet. The canvas
    /// and the SVG renderer both draw from this.
    func barLabelInk(in theme: ChartTheme) -> BarLabelInk {
        let start = textColor ?? defaultTextColor(in: theme)
        guard kind == .task, textColor == nil, theme.progressStyle == .lightenRemaining else {
            return BarLabelInk(done: start, remaining: start, doneShare: 1)
        }
        // Half white over anything is pale enough that near-black always
        // reads better on it than white does.
        return BarLabelInk(done: color.contrastingLabel, remaining: .nearBlackLabel,
                           doneShare: min(100, max(0, percentComplete)) / 100)
    }

    /// The label as AppKit sees it, for the renderers that can't use a
    /// SwiftUI `Font`: SVG export, print, and word-wrap measurement.
    func labelStyle(in theme: ChartTheme) -> LabelStyle {
        let size = CGFloat(fontSize(in: theme))
        let weight = resolvedFontWeight
        let family = fontFamily(in: theme)
        let font = PlatformFonts.font(family: family, weight: weight, italic: isItalic, size: size)
        return LabelStyle(
            nsFont: font,
            fontFamily: family,
            weight: weight,
            italic: isItalic,
            underline: isUnderlined,
            strikethrough: isStruckThrough,
            color: textColor ?? defaultTextColor(in: theme),
            lineSpacingMultiple: lineSpacing
        )
    }

    /// Starting values a new item of this kind takes beyond what the
    /// memberwise initializer sets: a box is two rows high with a 1-point
    /// outline (see docs/spec/boxes.md).
    mutating func applyCreationDefaults() {
        if kind == .box {
            heightRows = 2
            lineWeight = 1
        }
    }

    /// A box's outline colour: its colour's border shade, at full strength
    /// whatever the fill's opacity, which fades only the fill, and whether
    /// or not it's filled.
    var boxOutlineColor: ItemColor {
        var outline = color.boxBorder
        outline.opacity = 1
        return outline
    }

    /// How wide a band around an unfilled box's outline takes a click (and
    /// how near its edge a marquee must reach to take any box).
    static let boxOutlineHitWidth: CGFloat = 10

    /// How far outside a box's frame its selection and hover outlines sit:
    /// clear of its own outline, which is centred on the edge, so the
    /// outline's colour and weight stay visible while it's selected.
    var boxSelectionInset: CGFloat { CGFloat(lineWeight) / 2 + 3 }

    /// Whether a marquee over `marquee` takes this item, whose frame is
    /// `rect`. Anything it touches, except a box it lies wholly inside:
    /// a box is taken only when the marquee reaches its edge, so a marquee
    /// drawn around the items a box frames doesn't take the box too.
    func isTouched(byMarquee marquee: CGRect, frame rect: CGRect) -> Bool {
        guard rect.intersects(marquee) else { return false }
        guard kind == .box else { return true }
        let band = max(CGFloat(lineWeight), Self.boxOutlineHitWidth) / 2
        return !rect.insetBy(dx: band, dy: band).contains(marquee)
    }

    /// The thinnest outline a box can have: none while it's filled, but
    /// half a point once it isn't, so it never disappears.
    var minimumBoxOutline: Double { isFilled ? 0 : 0.5 }

    /// Turns a box's fill on or off. Turned off with no outline, it gets a
    /// 1-point one, so it's still there to see.
    mutating func setFilled(_ filled: Bool) {
        isFilled = filled
        if !filled && lineWeight < minimumBoxOutline { lineWeight = 1 }
    }

    /// Only tasks and milestones participate in dependency relationships.
    /// Summary tasks deliberately don't: their position is derived from
    /// their children, so a dependency into/out of one would need a
    /// second scheduling mechanism to mean anything.
    var isConnectable: Bool { kind == .task || kind == .milestone }

    var isSummary: Bool { kind == .summary }
}

/// Decoding is hand-written — and lives in an extension so the
/// memberwise initializer every call site uses survives — because a
/// *synthesized* decoder ignores a property's default value for a
/// missing key and throws instead (the same trap
/// `Dependency.init(from:)` documents). Every field but the five an
/// item has always had is read with `decodeIfPresent`, so a file saved
/// by any earlier build simply picks up today's defaults for whatever
/// it predates, and adding another optional-with-a-default property
/// here needs no format-version bump — exactly the rule
/// `ChartFileFormat` states.
nonisolated extension GanttItem {
    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        id = try container.decodeIfPresent(UUID.self, forKey: .id) ?? UUID()
        kind = try container.decode(PrimitiveKind.self, forKey: .kind)
        name = try container.decode(String.self, forKey: .name)
        row = try container.decode(Int.self, forKey: .row)
        startDay = try container.decode(Double.self, forKey: .startDay)
        durationDays = try container.decode(Double.self, forKey: .durationDays)
        notes = try container.decodeIfPresent(String.self, forKey: .notes) ?? ""
        color = try container.decodeIfPresent(ItemColor.self, forKey: .color) ?? ItemColor(color: .blue)
        // An item from before themes follows its theme when its colour
        // was the default it was created with, and keeps any other.
        themeColor = try container.decodeIfPresent(ThemeColor.self, forKey: .themeColor)
            ?? (GanttItem.followedDefaultBeforeThemes(color, kind: kind) ? .kindDefault : .custom)
        phaseSlot = try container.decodeIfPresent(Int.self, forKey: .phaseSlot)
        sizeScale = try container.decodeIfPresent(Double.self, forKey: .sizeScale) ?? 1
        heightRows = try container.decodeIfPresent(Double.self, forKey: .heightRows) ?? 1
        widthPoints = try container.decodeIfPresent(Double.self, forKey: .widthPoints)
        rotation = try container.decodeIfPresent(Double.self, forKey: .rotation) ?? 0
        horizontalTextAlign = try container.decodeIfPresent(HorizontalTextAlign.self, forKey: .horizontalTextAlign) ?? .center
        verticalTextAlign = try container.decodeIfPresent(VerticalTextAlign.self, forKey: .verticalTextAlign) ?? .center
        fontName = try container.decodeIfPresent(String.self, forKey: .fontName)
        fontSize = try container.decodeIfPresent(Double.self, forKey: .fontSize)
        fontWeight = try container.decodeIfPresent(TextWeight.self, forKey: .fontWeight)
        isItalic = try container.decodeIfPresent(Bool.self, forKey: .isItalic) ?? false
        isUnderlined = try container.decodeIfPresent(Bool.self, forKey: .isUnderlined) ?? false
        isStruckThrough = try container.decodeIfPresent(Bool.self, forKey: .isStruckThrough) ?? false
        textColor = try container.decodeIfPresent(ItemColor.self, forKey: .textColor)
        lineSpacing = try container.decodeIfPresent(Double.self, forKey: .lineSpacing) ?? 1
        lineWeight = try container.decodeIfPresent(Double.self, forKey: .lineWeight) ?? 2
        gradient = try container.decodeIfPresent(FillGradient.self, forKey: .gradient)
        isFilled = try container.decodeIfPresent(Bool.self, forKey: .isFilled) ?? true
        percentComplete = try container.decodeIfPresent(Double.self, forKey: .percentComplete) ?? 0
        parentID = try container.decodeIfPresent(UUID.self, forKey: .parentID)
        resourceIDs = try container.decodeIfPresent([UUID].self, forKey: .resourceIDs) ?? []
        allocatedHours = try container.decodeIfPresent(Double.self, forKey: .allocatedHours)
        markers = try container.decodeIfPresent([MarkerValue].self, forKey: .markers) ?? []
        anchorItemID = try container.decodeIfPresent(UUID.self, forKey: .anchorItemID)
        anchorOffsetPoints = try container.decodeIfPresent(CGSize.self, forKey: .anchorOffsetPoints)
        calloutTailTip = try container.decodeIfPresent(CGSize.self, forKey: .calloutTailTip)
        showsOnTimeline = try container.decodeIfPresent(Bool.self, forKey: .showsOnTimeline) ?? false
        locked = try container.decodeIfPresent(Bool.self, forKey: .locked) == true ? true : nil
        collapsed = try container.decodeIfPresent(Bool.self, forKey: .collapsed) == true ? true : nil
        workDays = try container.decodeIfPresent(Int.self, forKey: .workDays)
        // A position this build doesn't know is Automatic rather than refusing the item.
        labelPosition = (try? container.decodeIfPresent(LabelPosition.self, forKey: .labelPosition)) ?? nil
        if labelPosition == .automatic { labelPosition = nil }
        baselineStart = try container.decodeIfPresent(Date.self, forKey: .baselineStart)
        baselineFinish = try container.decodeIfPresent(Date.self, forKey: .baselineFinish)
        // One that isn't a date reads as none, rather than refusing the item.
        deadline = (try? container.decodeIfPresent(String.self, forKey: .deadline))?.flatMap { Holiday.parse($0) }
        // Nor does a rule this build can't read.
        recurrence = (try? container.decodeIfPresent(Recurrence.self, forKey: .repeats)) ?? nil
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
        external = unknown.take("external", ExternalReference.init(json:))
    }

    private enum CodingKeys: String, CodingKey {
        case id, kind, name, row, startDay, durationDays
        case notes, color, themeColor, phaseSlot, sizeScale, heightRows
        case widthPoints, rotation, horizontalTextAlign, verticalTextAlign, fontName, fontSize
        case fontWeight, isItalic, isUnderlined, isStruckThrough, textColor, lineSpacing
        case lineWeight, gradient, isFilled, percentComplete, parentID, resourceIDs
        case allocatedHours, markers, anchorItemID, anchorOffsetPoints, calloutTailTip, showsOnTimeline
        case locked, collapsed, workDays, labelPosition, baselineStart, baselineFinish, deadline, repeats
    }

    /// Written by hand to keep the keys of a later build: a new property
    /// needs its line here too.
    func encode(to encoder: Encoder) throws {
        try unknown.adding(external?.json, as: "external").encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(id, forKey: .id)
        try container.encode(kind, forKey: .kind)
        try container.encode(name, forKey: .name)
        try container.encode(row, forKey: .row)
        try container.encode(startDay, forKey: .startDay)
        try container.encode(durationDays, forKey: .durationDays)
        try container.encode(notes, forKey: .notes)
        try container.encode(color, forKey: .color)
        try container.encode(themeColor, forKey: .themeColor)
        try container.encodeIfPresent(phaseSlot, forKey: .phaseSlot)
        try container.encode(sizeScale, forKey: .sizeScale)
        try container.encode(heightRows, forKey: .heightRows)
        try container.encodeIfPresent(widthPoints, forKey: .widthPoints)
        try container.encode(rotation, forKey: .rotation)
        try container.encode(horizontalTextAlign, forKey: .horizontalTextAlign)
        try container.encode(verticalTextAlign, forKey: .verticalTextAlign)
        try container.encodeIfPresent(fontName, forKey: .fontName)
        try container.encodeIfPresent(fontSize, forKey: .fontSize)
        try container.encodeIfPresent(fontWeight, forKey: .fontWeight)
        try container.encode(isItalic, forKey: .isItalic)
        try container.encode(isUnderlined, forKey: .isUnderlined)
        try container.encode(isStruckThrough, forKey: .isStruckThrough)
        try container.encodeIfPresent(textColor, forKey: .textColor)
        try container.encode(lineSpacing, forKey: .lineSpacing)
        try container.encode(lineWeight, forKey: .lineWeight)
        try container.encodeIfPresent(gradient, forKey: .gradient)
        try container.encode(isFilled, forKey: .isFilled)
        try container.encode(percentComplete, forKey: .percentComplete)
        try container.encodeIfPresent(parentID, forKey: .parentID)
        try container.encode(resourceIDs, forKey: .resourceIDs)
        try container.encodeIfPresent(allocatedHours, forKey: .allocatedHours)
        try container.encode(markers, forKey: .markers)
        try container.encodeIfPresent(anchorItemID, forKey: .anchorItemID)
        try container.encodeIfPresent(anchorOffsetPoints, forKey: .anchorOffsetPoints)
        try container.encodeIfPresent(calloutTailTip, forKey: .calloutTailTip)
        try container.encode(showsOnTimeline, forKey: .showsOnTimeline)
        try container.encodeIfPresent(locked, forKey: .locked)
        try container.encodeIfPresent(collapsed, forKey: .collapsed)
        try container.encodeIfPresent(workDays, forKey: .workDays)
        try container.encodeIfPresent(labelPosition, forKey: .labelPosition)
        try container.encodeIfPresent(baselineStart, forKey: .baselineStart)
        try container.encodeIfPresent(baselineFinish, forKey: .baselineFinish)
        try container.encodeIfPresent(deadline.map { Holiday(date: $0, name: "").dayString }, forKey: .deadline)
        try container.encodeIfPresent(recurrence, forKey: .repeats)
    }
}

nonisolated extension GanttItem {
    /// Makes this stand for nothing elsewhere, as a copy does: two objects
    /// for one issue would push different dates to it.
    mutating func disconnect() {
        external = nil
        unknown.dropExternalReference()
    }

    /// Whether the object is locked (Keynote's Lock): it can be selected
    /// and inspected, but not moved, resized, rotated, nudged, or deleted
    /// by hand. The schedule and the assistant still move it.
    var isLocked: Bool {
        get { locked ?? false }
        set { locked = newValue ? true : nil }
    }
}

nonisolated extension ChartModel {
    /// Locks or unlocks every object in `ids`.
    mutating func setLocked(_ isLocked: Bool, ids: Set<UUID>) {
        for index in items.indices where ids.contains(items[index].id) {
            items[index].isLocked = isLocked
        }
    }
}

nonisolated extension UTType {
    /// Identifies a clipboard selection of one or more `GanttItem`s.
    static let ganttItem = UTType(exportedAs: "com.gantlett.gantt-item")
}

/// A copied group of canvas objects, bundled as a single Transferable
/// payload so the whole selection round-trips through the system
/// Clipboard as one pasteboard item — both for pasting back into
/// Gantlett (via `items`) and, via `svgDocument`, so external
/// vector-aware apps (e.g. Keynote) get one combined scalable image of
/// the selection instead of a separate bitmap per object.
nonisolated struct GanttSelection: Equatable, Sendable {
    var items: [GanttItem]
    /// Precomputed at copy time (needs the canvas's current geometry),
    /// so this type doesn't need any outside context to export itself.
    var svgDocument: SVGDocument?
}

/// Excludes `svgDocument` from the JSON payload: it's only relevant as
/// an export-time rendering, never something a paste needs to read back.
nonisolated extension GanttSelection: Codable {
    private enum CodingKeys: String, CodingKey { case items }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        items = try container.decode([GanttItem].self, forKey: .items)
        svgDocument = nil
    }

    func encode(to encoder: Encoder) throws {
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(items, forKey: .items)
    }
}

/// Enables copy/paste cloning of canvas objects via the system Clipboard.
nonisolated extension GanttSelection: Transferable {
    struct MissingSVGError: Error {}

    static var transferRepresentation: some TransferRepresentation {
        CodableRepresentation(contentType: .ganttItem)
        DataRepresentation(exportedContentType: .svg) { selection in
            guard let document = selection.svgDocument, let data = document.markup.data(using: .utf8) else {
                throw MissingSVGError()
            }
            return data
        }
        // A PDF fallback for consumers that paste an image from the
        // clipboard but don't recognize `public.svg` — e.g. LibreOffice
        // Impress (see `SVGToPDF`). CoreTransferable only calls this
        // when a receiving app actually asks for `.pdf`, so the
        // conversion cost is paid at most once, and only when needed.
        DataRepresentation(exportedContentType: .pdf) { selection in
            guard let document = selection.svgDocument,
                  let data = await SVGToPDF.pdfData(fromSVG: document.markup, size: document.size) else {
                throw MissingSVGError()
            }
            return data
        }
        // A PNG fallback for consumers that only accept bitmap image
        // data on the pasteboard, e.g. apps with no vector-aware paste
        // handling at all. Same lazy, only-when-asked-for cost profile
        // as the PDF representation above.
        DataRepresentation(exportedContentType: .png) { selection in
            guard let document = selection.svgDocument,
                  let data = await SVGToPDF.pngData(fromSVG: document.markup, size: document.size) else {
                throw MissingSVGError()
            }
            return data
        }
    }
}

/// Which end of an item a dependency attaches to. A relationship is
/// fully described by one anchor on each side of it, which is exactly
/// how the canvas's two connect handles and the four named
/// `DependencyType`s line up.
nonisolated enum DependencyAnchor: String, Codable, Sendable {
    case start, finish
}

/// The four standard task relationships. Each is just a pair of
/// anchors — which end of the predecessor drives the constraint, and
/// which end of the successor it constrains — so callers should reason
/// in terms of `predecessorAnchor`/`successorAnchor` rather than
/// switching over the four cases.
nonisolated enum DependencyType: String, Codable, CaseIterable, Identifiable, Sendable {
    case finishToStart
    case startToStart
    case finishToFinish
    case startToFinish

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .finishToStart: "Finish to Start"
        case .startToStart: "Start to Start"
        case .finishToFinish: "Finish to Finish"
        case .startToFinish: "Start to Finish"
        }
    }

    var shortName: String {
        switch self {
        case .finishToStart: "FS"
        case .startToStart: "SS"
        case .finishToFinish: "FF"
        case .startToFinish: "SF"
        }
    }

    /// The inspector's plain-English description of the constraint. Every
    /// type is a floor, never an exact tie: the successor is pushed later
    /// when it would otherwise violate the rule, but is never pulled
    /// earlier, so slack deliberately survives.
    var explanation: String {
        switch self {
        case .finishToStart: "The successor starts no earlier than the predecessor finishes."
        case .startToStart: "The successor starts no earlier than the predecessor starts."
        case .finishToFinish: "The successor finishes no earlier than the predecessor finishes."
        case .startToFinish: "The successor finishes no earlier than the predecessor starts."
        }
    }

    /// The end of the predecessor the constraint is measured from.
    var predecessorAnchor: DependencyAnchor {
        switch self {
        case .finishToStart, .finishToFinish: .finish
        case .startToStart, .startToFinish: .start
        }
    }

    /// The end of the successor the constraint applies to.
    var successorAnchor: DependencyAnchor {
        switch self {
        case .finishToStart, .startToStart: .start
        case .finishToFinish, .startToFinish: .finish
        }
    }

    init(predecessorAnchor: DependencyAnchor, successorAnchor: DependencyAnchor) {
        switch (predecessorAnchor, successorAnchor) {
        case (.finish, .start): self = .finishToStart
        case (.start, .start): self = .startToStart
        case (.finish, .finish): self = .finishToFinish
        case (.start, .finish): self = .startToFinish
        }
    }
}

/// A scheduling relationship between two connectable items, of one of
/// the four standard types (see `DependencyType`).
nonisolated struct Dependency: Identifiable, Codable, Equatable {
    var id: UUID = UUID()
    var fromID: UUID
    var toID: UUID
    var type: DependencyType = .finishToStart
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    init(id: UUID = UUID(), fromID: UUID, toID: UUID, type: DependencyType = .finishToStart) {
        self.id = id
        self.fromID = fromID
        self.toID = toID
        self.type = type
    }

    /// Hand-written so `type` falls back to finish-to-start when absent:
    /// synthesized `Codable` ignores a property's default value for a
    /// missing key and throws instead, which would make every document
    /// saved before relationship types existed fail to open.
    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        id = try container.decode(UUID.self, forKey: .id)
        fromID = try container.decode(UUID.self, forKey: .fromID)
        toID = try container.decode(UUID.self, forKey: .toID)
        type = try container.decodeIfPresent(DependencyType.self, forKey: .type) ?? .finishToStart
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
    }

    private enum CodingKeys: String, CodingKey { case id, fromID, toID, type }

    func encode(to encoder: Encoder) throws {
        try unknown.encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(id, forKey: .id)
        try container.encode(fromID, forKey: .fromID)
        try container.encode(toID, forKey: .toID)
        try container.encode(type, forKey: .type)
    }

    /// A lag as MS Project writes it after a relationship's type: "+3d",
    /// or nothing when there's none.
    static func lagSuffix(_ lagDays: Int) -> String {
        lagDays == 0 ? "" : (lagDays > 0 ? "+" : "") + "\(lagDays)d"
    }
}

/// Reads the days in a file as the days they were where it was saved.
///
/// A file holds a day as a moment: its midnight, in the time zone of whoever
/// saved it. Somewhere else that's partway through a day, often the day
/// before. The chart's start says which day was meant, since only one is a
/// midnight anywhere people live, and how far off the clocks were; the
/// chart's other days are read by the same clocks. See "Days in another time
/// zone" in docs/spec/persistence.md.
nonisolated struct SavedDays {
    private static let day: TimeInterval = 86_400
    /// Clocks that agree at the chart's start can be two hours apart half a
    /// year on (New York's and Santiago's), and nobody plans to the hour, so
    /// a moment this close to a midnight is it.
    private static let clockChange: TimeInterval = 7_500

    private let calendar: Calendar
    /// How far ahead of UTC the clocks were; nil when the chart was saved by
    /// the clocks here.
    private let offset: TimeInterval?

    init(chartStart: Date, calendar: Calendar = .current) {
        self.calendar = calendar
        guard calendar.startOfDay(for: chartStart) != chartStart else {
            offset = nil
            return
        }
        // Midnight is 10:00 UTC or earlier the same day from Hawaii east to
        // London, and 10:15 UTC or later the day before from there to the
        // Chatham Islands' summer.
        let start = chartStart.timeIntervalSince1970
        offset = ((start + 13.75 * 3600) / Self.day).rounded(.down) * Self.day - start
    }

    /// A saved moment, as the same day and time of day here.
    func here(_ saved: Date) -> Date {
        guard calendar.startOfDay(for: saved) != saved || offset != nil else { return saved }
        let clock = saved.timeIntervalSince1970 + (offset ?? TimeInterval(calendar.timeZone.secondsFromGMT(for: saved)))
        let midnight = (clock / Self.day).rounded() * Self.day
        let isMidnight = abs(clock - midnight) <= Self.clockChange
        guard isMidnight || offset != nil else { return saved }

        var utc = Calendar(identifier: .gregorian)
        utc.timeZone = .gmt
        let whole = isMidnight ? midnight : (clock / Self.day).rounded(.down) * Self.day
        let parts = utc.dateComponents([.year, .month, .day], from: Date(timeIntervalSince1970: whole))
        // Through noon, since a clock change can leave a day with no midnight.
        guard let noon = calendar.date(from: DateComponents(year: parts.year, month: parts.month, day: parts.day, hour: 12)) else {
            return saved
        }
        return calendar.startOfDay(for: noon).addingTimeInterval(isMidnight ? 0 : clock - whole)
    }
}

/// The complete serializable state of one Gantt chart.
nonisolated struct ChartModel: Codable, Equatable {
    var projectStart: Date
    /// Defaults to three months after `projectStart`.
    var projectEnd: Date
    var items: [GanttItem] = []
    var dependencies: [Dependency] = []
    /// The people and teams work can be allocated to, shared across the
    /// whole chart (a resource exists once and is referenced by every
    /// task it works on, via `GanttItem.resourceIDs`).
    var resources: [Resource] = []
    /// The markers this chart defines, which its items carry by id (see
    /// `GanttItem.markers`), in legend order.
    var markers: [MarkerDefinition] = []
    /// Whether markers are drawn, chips and legend both. Part of the page
    /// like the other overlays, but on unless turned off: a marker nobody
    /// can see would be pointless.
    var showsMarkers: Bool = true
    /// The chart's look (see `ChartTheme`): what an item with no colour
    /// of its own takes, and how bars, links, and the page draw.
    var theme: ChartTheme = .classic
    /// What schedule items are coloured by (see `ColorRule`), if anything.
    var colorRule: ColorRule? = nil
    /// The rows a new chart shows.
    static let startingRowCount = 12
    /// Minimum number of lanes to display; grows as items are placed lower.
    var rowCount: Int = ChartModel.startingRowCount
    /// Horizontal zoom level applied to day columns, persisted so a
    /// chart reopens at the scale it was last viewed at.
    var zoom: CGFloat = 1
    /// Independent vertical row-height scale (see `GanttCanvasView`'s
    /// own `rowScale` doc comment), persisted alongside `zoom`.
    var rowScale: CGFloat = 1
    /// Whether the resource utilisation graph occupies a band below the
    /// chart's rows (see `ResourceUtilization`). Lives on the chart
    /// rather than in view state because the graph is part of the page:
    /// SVG export, Copy Chart, and printing all read it from here to
    /// decide whether to draw the band at all.
    var showsResourceGraph: Bool = false
    /// What that graph's y axis counts, persisted alongside it so a
    /// chart reopens — and exports — reading in the unit it was last
    /// viewed in.
    var resourceGraphUnit: ResourceUtilizationUnit = .hoursPerDay
    /// Whether the critical path (see `CriticalPathAnalysis`) is outlined
    /// on the chart. On the chart rather than in view state for the same
    /// reason as `showsResourceGraph`: the highlight is part of the page,
    /// so Copy Chart and printing read it from here too.
    var showsCriticalPath: Bool = false
    /// Whether the timeline band (see `TimelineLayout`)
    /// sits across the top of the page, above the date header, holding a
    /// compact roll-up of the items flagged `GanttItem.showsOnTimeline`.
    /// On the chart for the same reason as `showsResourceGraph`: the band
    /// is part of the page, so Copy Chart and printing carry it too.
    var showsTimeline: Bool = false
    /// Whether each baselined item's planned span is drawn beneath it
    /// (see `BaselineMark`). Part of the page like the other overlays, so
    /// Copy Chart and printing show it too.
    var showsBaseline: Bool = false
    /// When the baseline was last set, or nil if the chart has none.
    var baselineSetAt: Date? = nil
    /// The chart's baselines, once it has more than one or its one has a
    /// name (see `ChartBaseline`). The one compared has only its name here:
    /// its dates are on the items. Read through `allBaselines`.
    var baselines: [ChartBaseline] = []
    /// The title block, slide frame, and label placement (see `PageSettings`).
    var page = PageSettings()
    /// Days nobody on the chart works (see `Holiday`), in date order.
    var holidays: [Holiday] = []
    /// Named bands of rows (see `Swimlane`), top first and clear of each
    /// other.
    var swimlanes: [Swimlane] = []
    /// Which items show, or nil for all of them (see `ChartFilter`). Part of
    /// the chart for the same reason as collapsing: every picture of it is
    /// as it's seen.
    var filter: ChartFilter? = nil
    /// The name of the tab holding this chart, which a title block with
    /// no title of its own shows. Kept current by `ChartSheet` and never
    /// saved, since the tab's name already is.
    var tabName = ""
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    private enum CodingKeys: String, CodingKey {
        case projectStart, projectEnd, items, dependencies, resources, markers, showsMarkers, theme, colorRule
        case rowCount, zoom, rowScale, showsResourceGraph, resourceGraphUnit, showsCriticalPath, showsTimeline
        case showsBaseline, baselineSetAt, baselines, page, holidays, swimlanes, filter
    }

    private static let secondsPerDay: TimeInterval = 86_400

    /// The most recent Monday on or before `date` (i.e. `date` itself if it's already Monday).
    private static func mostRecentMonday(from date: Date) -> Date {
        let calendar = Calendar.current
        let startOfDay = calendar.startOfDay(for: date)
        let weekday = calendar.component(.weekday, from: startOfDay) // Sunday = 1 ... Saturday = 7
        let daysSinceMonday = (weekday + 5) % 7
        return calendar.date(byAdding: .day, value: -daysSinceMonday, to: startOfDay) ?? startOfDay
    }

    init(projectStart: Date = ChartModel.mostRecentMonday(from: .now),
         projectEnd: Date? = nil,
         items: [GanttItem] = [],
         dependencies: [Dependency] = [],
         rowCount: Int = ChartModel.startingRowCount) {
        self.projectStart = projectStart
        self.projectEnd = projectEnd ?? Calendar.current.date(byAdding: .month, value: 3, to: projectStart)
            ?? projectStart.addingTimeInterval(90 * Self.secondsPerDay)
        self.items = items
        self.dependencies = dependencies
        self.rowCount = rowCount
    }

    /// Hand-written so `zoom`/`rowScale` fall back to their defaults
    /// when absent: synthesized `Decodable` ignores a property's
    /// default value for a missing key and throws instead, which
    /// would make every document saved before these existed fail to
    /// open (see `Dependency.init(from:)` for the same pattern).
    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        projectStart = try container.decode(Date.self, forKey: .projectStart)
        projectEnd = try container.decode(Date.self, forKey: .projectEnd)
        items = try container.decode([GanttItem].self, forKey: .items)
        dependencies = try container.decode([Dependency].self, forKey: .dependencies)
        rowCount = try container.decode(Int.self, forKey: .rowCount)
        zoom = try container.decodeIfPresent(CGFloat.self, forKey: .zoom) ?? 1
        rowScale = try container.decodeIfPresent(CGFloat.self, forKey: .rowScale) ?? 1
        resources = try container.decodeIfPresent([Resource].self, forKey: .resources) ?? []
        markers = try container.decodeIfPresent([MarkerDefinition].self, forKey: .markers) ?? []
        showsMarkers = try container.decodeIfPresent(Bool.self, forKey: .showsMarkers) ?? true
        theme = try container.decodeIfPresent(ChartTheme.self, forKey: .theme) ?? .classic
        // A rule this build doesn't know is dropped rather than refusing the chart.
        colorRule = (try? container.decodeIfPresent(ColorRule.self, forKey: .colorRule)) ?? nil
        showsResourceGraph = try container.decodeIfPresent(Bool.self, forKey: .showsResourceGraph) ?? false
        resourceGraphUnit = try container.decodeIfPresent(ResourceUtilizationUnit.self, forKey: .resourceGraphUnit) ?? .hoursPerDay
        showsCriticalPath = try container.decodeIfPresent(Bool.self, forKey: .showsCriticalPath) ?? false
        showsTimeline = try container.decodeIfPresent(Bool.self, forKey: .showsTimeline) ?? false
        showsBaseline = try container.decodeIfPresent(Bool.self, forKey: .showsBaseline) ?? false
        baselineSetAt = try container.decodeIfPresent(Date.self, forKey: .baselineSetAt)
        page = try container.decodeIfPresent(PageSettings.self, forKey: .page) ?? PageSettings()
        holidays = try container.decodeIfPresent([Holiday].self, forKey: .holidays) ?? []
        swimlanes = try container.decodeIfPresent([Swimlane].self, forKey: .swimlanes) ?? []
        swimlanes.repair()
        // One this build can't read shows everything rather than refusing the chart.
        filter = (try? container.decodeIfPresent(ChartFilter.self, forKey: .filter)) ?? nil
        baselines = try container.decodeIfPresent([ChartBaseline].self, forKey: .baselines) ?? []
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
        readDaysWhereSaved()
        repairBaselines()
    }

    /// Every day the file holds as a moment. Deadlines, holidays, and leave
    /// are saved as plain days, and `baselineSetAt` really is a moment.
    private mutating func readDaysWhereSaved() {
        let days = SavedDays(chartStart: projectStart)
        projectStart = days.here(projectStart)
        projectEnd = days.here(projectEnd)
        page.fixedDate = page.fixedDate.map(days.here)
        for index in items.indices where items[index].baselineStart != nil || items[index].baselineFinish != nil {
            items[index].baselineStart = items[index].baselineStart.map(days.here)
            items[index].baselineFinish = items[index].baselineFinish.map(days.here)
        }
        for index in baselines.indices {
            baselines[index].spans = baselines[index].spans?.mapValues {
                ChartBaseline.Span(start: days.here($0.start), finish: days.here($0.finish))
            }
        }
    }

    /// Written by hand to keep the keys of a later build: a new property
    /// needs its line here too.
    func encode(to encoder: Encoder) throws {
        try unknown.encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(projectStart, forKey: .projectStart)
        try container.encode(projectEnd, forKey: .projectEnd)
        try container.encode(items, forKey: .items)
        try container.encode(dependencies, forKey: .dependencies)
        try container.encode(resources, forKey: .resources)
        try container.encode(markers, forKey: .markers)
        try container.encode(showsMarkers, forKey: .showsMarkers)
        try container.encode(theme, forKey: .theme)
        try container.encodeIfPresent(colorRule, forKey: .colorRule)
        try container.encode(rowCount, forKey: .rowCount)
        try container.encode(zoom, forKey: .zoom)
        try container.encode(rowScale, forKey: .rowScale)
        try container.encode(showsResourceGraph, forKey: .showsResourceGraph)
        try container.encode(resourceGraphUnit, forKey: .resourceGraphUnit)
        try container.encode(showsCriticalPath, forKey: .showsCriticalPath)
        try container.encode(showsTimeline, forKey: .showsTimeline)
        try container.encode(showsBaseline, forKey: .showsBaseline)
        try container.encodeIfPresent(baselineSetAt, forKey: .baselineSetAt)
        if !baselines.isEmpty { try container.encode(baselines, forKey: .baselines) }
        try container.encode(page, forKey: .page)
        try container.encode(holidays, forKey: .holidays)
        if !swimlanes.isEmpty { try container.encode(swimlanes, forKey: .swimlanes) }
        try container.encodeIfPresent(filter, forKey: .filter)
    }

    /// The project span in days, used to size the chart canvas.
    var projectDurationDays: Double {
        max(0, day(for: projectEnd))
    }

    func item(withID id: UUID) -> GanttItem? {
        items.first { $0.id == id }
    }

    /// Adds a newly created item on top of everything, except a box, which
    /// goes behind, since it's usually framing what's already there.
    mutating func insertNewItem(_ item: GanttItem) {
        if item.kind == .box {
            items.insert(item, at: 0)
        } else {
            items.append(item)
        }
    }

    /// A new object of `kind` as the palette makes one, at `day` and `row`:
    /// its default name, size, and the defaults its kind starts with.
    func newItem(kind: PrimitiveKind, day: Double, row: Int) -> GanttItem {
        var item = GanttItem(
            kind: kind,
            name: kind == .timeBar ? "" : uniqueName(for: kind),
            row: row,
            startDay: day,
            durationDays: (kind == .task || kind == .textBox || kind == .summary || kind == .arrow || kind == .box) ? 5 : 0
        )
        item.applyCreationDefaults()
        // Matches the old day-based default's width at zoom 1 (5 days
        // × the reference day width) — see `GanttItem.widthPoints`.
        if kind == .textBox || kind == .arrow { item.widthPoints = 5 * ChartMetrics.referenceDayWidth }
        return item
    }

    /// Where an object added without a drag goes (Insert, or a palette
    /// double-click; v0.68): the row after the last one in use, so repeated
    /// adds step down the chart, starting where the selected schedule item
    /// finishes (the day after its last day worked, or a milestone's own
    /// day), or with nothing selected from `firstVisibleDay`, a weekend
    /// moving on to the Monday.
    func insertionPoint(selectedID: UUID?, firstVisibleDay: Int) -> (day: Double, row: Int) {
        let row = items.map { item -> Int in
            switch item.kind {
            case .box, .text, .textBox, .callout: item.row + max(1, Int(item.heightRows.rounded(.up)))
            default: item.row + 1
            }
        }.max() ?? 0
        var day = max(0, firstVisibleDay)
        if let selectedID, let selected = item(withID: selectedID),
           [.task, .milestone, .summary].contains(selected.kind) {
            day = Int(selected.kind == .milestone ? selected.startDay : selected.endDay.rounded(.up))
        }
        let calendar = Calendar.current
        // Either way, a weekend moves on to the Monday (Sunday and Saturday
        // are weekdays 1 and 7).
        while [1, 7].contains(calendar.component(.weekday, from: date(forDay: Double(day)))) { day += 1 }
        return (Double(day), row)
    }

    /// The next available default name for a newly-dropped item of
    /// `kind` — `kind.defaultName` itself if unused, otherwise that
    /// base name suffixed with the lowest unused `-N`, so successive
    /// drops read "Task", "Task-1", "Task-2", … per kind rather than
    /// piling up indistinguishable duplicates.
    func uniqueName(for kind: PrimitiveKind) -> String {
        let base = kind.defaultName
        let existingNames = Set(items.filter { $0.kind == kind }.map(\.name))
        guard existingNames.contains(base) else { return base }
        var suffix = 1
        while existingNames.contains("\(base)-\(suffix)") {
            suffix += 1
        }
        return "\(base)-\(suffix)"
    }

    mutating func update(_ item: GanttItem) {
        guard let index = items.firstIndex(where: { $0.id == item.id }) else { return }
        items[index] = item
    }

    /// Days are counted on the calendar, not in lots of 24 hours: past a
    /// clock change those would fall at 11pm the night before, and a Monday
    /// would read as a Sunday.
    func date(forDay day: Double) -> Date {
        let whole = day.rounded(.down)
        let start = midnight(ofDay: Int(whole))
        guard day != whole else { return start }
        return start.addingTimeInterval((day - whole) * midnight(ofDay: Int(whole) + 1).timeIntervalSince(start))
    }

    func day(for date: Date) -> Double {
        // Within a day either way of the answer, whatever the clocks did.
        var whole = Int((date.timeIntervalSince(projectStart) / Self.secondsPerDay).rounded(.down))
        while midnight(ofDay: whole) > date { whole -= 1 }
        while midnight(ofDay: whole + 1) <= date { whole += 1 }
        let start = midnight(ofDay: whole)
        return Double(whole) + date.timeIntervalSince(start) / midnight(ofDay: whole + 1).timeIntervalSince(start)
    }

    /// The moment day `index` starts, at the time of day the project does.
    private func midnight(ofDay index: Int) -> Date {
        Calendar.current.date(byAdding: .day, value: index, to: projectStart)
            ?? projectStart.addingTimeInterval(Double(index) * Self.secondsPerDay)
    }

    // MARK: - Auto-extending bounds

    /// Moves the project start `days` earlier, and shifts every item's
    /// `startDay` by the same amount so their actual calendar dates (and
    /// relative positions/dependencies) are unaffected. Called when a
    /// drag pushes an item before the current project start, since day 0
    /// is anchored to `projectStart` and can't otherwise go negative.
    /// Goes by whole days, however little is asked for: the start is always
    /// a midnight, which is how a file says which day it is (`SavedDays`).
    mutating func extendStart(byDays days: Double) {
        guard days > 0 else { return }
        let days = days.rounded(.up)
        projectStart = date(forDay: -days)
        for index in items.indices {
            items[index].startDay += days
        }
    }

    /// Moves the project end date out so it covers at least `day`. Called
    /// when a drag pushes an item beyond the current project end.
    mutating func extendEnd(toCoverDay day: Double) {
        guard day > projectDurationDays else { return }
        projectEnd = date(forDay: day)
    }

    // MARK: - Dependencies

    /// True if adding an edge from `from` to `to` would create a cycle.
    func wouldCreateCycle(from: UUID, to: UUID) -> Bool {
        var visited: Set<UUID> = []
        var stack = [to]
        while let current = stack.popLast() {
            if current == from { return true }
            guard visited.insert(current).inserted else { continue }
            for dependency in dependencies where dependency.fromID == current {
                stack.append(dependency.toID)
            }
        }
        return false
    }

    /// Every item transitively reachable from any of `seedIDs` via a
    /// dependency edge, treating dependencies as undirected — i.e. the
    /// whole connected component(s) the seeds belong to, including the
    /// seeds themselves. Used to drag a task's entire connected chain
    /// (predecessors and successors alike) along with it, live, rather
    /// than only cascading forward to successors once the drag commits.
    func connectedItemIDs(to seedIDs: Set<UUID>) -> Set<UUID> {
        var visited = seedIDs
        var stack = Array(seedIDs)
        while let current = stack.popLast() {
            for dependency in dependencies where dependency.fromID == current || dependency.toID == current {
                let neighbor = dependency.fromID == current ? dependency.toID : dependency.fromID
                guard visited.insert(neighbor).inserted else { continue }
                stack.append(neighbor)
            }
        }
        return visited
    }

    /// The earliest start day `successor` can take without violating
    /// `dependency`. The predecessor contributes whichever of its own
    /// ends the relationship measures from; if the relationship
    /// constrains the successor's *finish*, that day is walked back by
    /// the successor's duration to express it as a start day, so every
    /// type reduces to a single comparable "no earlier than" floor.
    private func earliestStart(for successor: GanttItem, under dependency: Dependency) -> Double? {
        guard let predecessor = item(withID: dependency.fromID) else { return nil }
        let drivingDay = dependency.type.predecessorAnchor == .start ? predecessor.startDay : predecessor.endDay
        return dependency.type.successorAnchor == .start ? drivingDay : drivingDay - successor.durationDays
    }

    /// The earliest start day `item` can take without breaking any
    /// relationship pointing at it, or `nil` when nothing does — the
    /// single floor every relationship type reduces to.
    ///
    /// Internal rather than private because the resource-levelling pass
    /// (`levelResources(scope:)`) places tasks against exactly this
    /// floor: the packing would otherwise need its own reading of what
    /// each relationship type means, which is precisely the kind of
    /// second implementation that drifts.
    func dependencyFloor(for item: GanttItem) -> Double? {
        dependencies
            .filter { $0.toID == item.id }
            .compactMap { earliestStart(for: item, under: $0) }
            .max()
    }

    /// Adds a dependency of `type` and recalculates the affected time
    /// relationships. At most one relationship is allowed per ordered
    /// pair, so re-linking two items that are already linked is a no-op
    /// — change the existing one's type via `setDependencyType(_:for:)`
    /// instead.
    mutating func addDependency(from: UUID, to: UUID, type: DependencyType = .finishToStart) {
        guard from != to,
              item(withID: from)?.isConnectable == true,
              item(withID: to)?.isConnectable == true,
              !dependencies.contains(where: { $0.fromID == from && $0.toID == to }),
              !wouldCreateCycle(from: from, to: to)
        else { return }
        dependencies.append(Dependency(fromID: from, toID: to, type: type))
        guard let toItem = item(withID: to) else { return }
        rescheduleAfterMove(of: to, previousStartDay: toItem.startDay, previousEndDay: toItem.endDay)
    }

    /// Changes an existing relationship's type, then re-applies the new
    /// constraint to its successor (and anything downstream of it).
    mutating func setDependencyType(_ type: DependencyType, for id: UUID) {
        guard let index = dependencies.firstIndex(where: { $0.id == id }),
              dependencies[index].type != type
        else { return }
        dependencies[index].type = type
        guard let successor = item(withID: dependencies[index].toID) else { return }
        rescheduleAfterMove(of: successor.id, previousStartDay: successor.startDay, previousEndDay: successor.endDay)
    }

    // MARK: - Lag

    /// The range a lag can be set to: from butting up (0) to a year of
    /// working days. There's no lead, since a relationship's floor stops a
    /// successor at its predecessor's end.
    static let lagRange: ClosedRange<Int> = 0...365

    /// A relationship's lag: the working days (Monday to Friday less the
    /// chart's holidays, the same for every link) between the predecessor's driving end and the
    /// successor's anchored end, as the chart places them. It isn't stored.
    /// It is the gap on the page, so dragging either task changes it, and
    /// finish-to-start tasks butting up read 0 (as do a Friday finish and a
    /// Monday start). Negative only when the successor sits before its
    /// floor, which removing a link or importing a file can leave behind.
    func lagDays(of dependency: Dependency) -> Int? {
        guard let (driving, anchored) = lagEnds(of: dependency) else { return nil }
        let from = min(driving, anchored), to = max(driving, anchored)
        let holidays = holidayDays
        let count = (from..<to).filter { isLagWorkingDay($0, holidays: holidays) }.count
        return anchored < driving ? -count : count
    }

    /// Moves `id`'s successor so its lag is exactly `lagDays`, earlier or
    /// later, then reschedules as a drag does: its other relationships
    /// still hold their floors, and what follows it moves with it, keeping
    /// its own gaps. A successor anchored by its start lands on a working
    /// day, so setting 0 after a Friday finish starts it on Monday.
    mutating func setDependencyLag(_ lagDays: Int, for id: UUID) {
        let lagDays = min(max(lagDays, Self.lagRange.lowerBound), Self.lagRange.upperBound)
        guard let dependency = dependencies.first(where: { $0.id == id }),
              let (driving, _) = lagEnds(of: dependency),
              var successor = item(withID: dependency.toID)
        else { return }
        let holidays = holidayDays
        var day = driving, counted = 0
        while counted < lagDays {
            if isLagWorkingDay(day, holidays: holidays) { counted += 1 }
            day += 1
        }
        let anchoredByStart = dependency.type.successorAnchor == .start
        if anchoredByStart {
            while !isLagWorkingDay(day, holidays: holidays) { day += 1 }
        }
        let newStart = anchoredByStart ? Double(day) : Double(day) - successor.durationDays
        guard newStart != successor.startDay else { return }
        let previousStart = successor.startDay, previousEnd = successor.endDay
        successor.startDay = newStart
        update(successor)
        rescheduleAfterMove(of: successor.id, previousStartDay: previousStart, previousEndDay: previousEnd)
    }

    /// The whole days a lag is measured between: the predecessor's driving
    /// end and the successor's anchored end, each the midnight a day starts
    /// at (so an end is the day after the last one worked).
    private func lagEnds(of dependency: Dependency) -> (driving: Int, anchored: Int)? {
        guard let predecessor = item(withID: dependency.fromID),
              let successor = item(withID: dependency.toID)
        else { return nil }
        let driving = dependency.type.predecessorAnchor == .start ? predecessor.startDay : predecessor.endDay
        let anchored = dependency.type.successorAnchor == .start ? successor.startDay : successor.endDay
        return (Int((driving + 1e-6).rounded(.down)), Int((anchored + 1e-6).rounded(.down)))
    }

    /// Whether `day` counts towards a lag: a weekday that isn't one of the
    /// chart's holidays. Read at midday, so a daylight-saving change can't
    /// tip the date into its neighbour.
    private func isLagWorkingDay(_ day: Int, holidays: Set<Int>) -> Bool {
        !holidays.contains(day)
            && WorkCalendar.standard.isWorkingDay(Calendar.current.component(.weekday, from: date(forDay: Double(day) + 0.5)))
    }

    /// Removes a dependency. Per the design, removal does not trigger
    /// any recalculation or move tasks.
    mutating func removeDependency(id: UUID) {
        dependencies.removeAll { $0.id == id }
    }

    /// Removes an item along with any dependencies that reference it. Any
    /// child nested under this item becomes top-level again (orphaned,
    /// not cascade-deleted), matching Ungroup's semantics and the safer
    /// default for a Delete key press.
    mutating func removeItem(id: UUID) {
        items.removeAll { $0.id == id }
        dependencies.removeAll { $0.fromID == id || $0.toID == id }
        for index in items.indices where items[index].parentID == id {
            items[index].parentID = nil
        }
    }

    /// Removes a set of items in one pass, along with any dependencies
    /// that reference any of them, orphaning (not cascade-deleting) any
    /// children left behind — see `removeItem(id:)`.
    mutating func removeItems(ids: Set<UUID>) {
        items.removeAll { ids.contains($0.id) }
        dependencies.removeAll { ids.contains($0.fromID) || ids.contains($0.toID) }
        for index in items.indices {
            if let parentID = items[index].parentID, ids.contains(parentID) {
                items[index].parentID = nil
            }
        }
    }

    /// Shifts every downstream dependent of `itemID` recursively, so
    /// that an upstream schedule change preserves each dependency's
    /// existing lag instead of just closing the gap to zero.
    ///
    /// The two deltas are what make mixed relationship types behave:
    /// each outgoing edge follows whichever end of `itemID` it actually
    /// measures from, so lengthening a task (end moves, start doesn't)
    /// carries its finish-driven successors along but correctly leaves
    /// its start-driven ones where they are. A successor always moves
    /// rigidly, hence the single delta passed down on recursion.
    ///
    /// Private on purpose: every caller outside the model now goes
    /// through `rescheduleAfterMove`, which clamps before propagating.
    /// Shifting downstream without that clamp was only ever sound for
    /// finish-to-start, and silently skips the constraint for the other
    /// three types.
    /// Moves everything downstream of `changes` (items whose start and end
    /// have already moved by the given amounts) so each keeps the gap it had
    /// to its predecessors: in dependency order, each item shifts once, by
    /// the most any of its predecessors' moves asks of it. Walking the
    /// relationships one path at a time instead moved an item reachable by
    /// two paths twice, and one downstream of several changed items once
    /// for each of them.
    mutating func shiftDownstream(of changes: [UUID: (start: Double, end: Double)]) {
        guard changes.contains(where: { $0.value.start != 0 || $0.value.end != 0 }) else { return }
        let incoming = Dictionary(grouping: dependencies, by: \.toID)
        let indexByID = Dictionary(uniqueKeysWithValues: items.enumerated().map { ($1.id, $0) })
        var startShift: [UUID: Double] = [:]
        var endShift: [UUID: Double] = [:]
        for id in dependencyOrder() {
            let own = changes[id]
            var shift = own?.start
            for dependency in incoming[id] ?? [] {
                guard let start = startShift[dependency.fromID], let end = endShift[dependency.fromID] else { continue }
                let driving = dependency.type.predecessorAnchor == .start ? start : end
                shift = max(shift ?? driving, driving)
            }
            guard let shift else { continue }
            startShift[id] = shift
            endShift[id] = shift + (own.map { $0.end - $0.start } ?? 0)
            let applied = own?.start ?? 0
            if shift != applied, let index = indexByID[id] { items[index].startDay += shift - applied }
        }
    }

    /// Every item's id with each after all its predecessors (Kahn's order;
    /// relationships never form a cycle).
    func dependencyOrder() -> [UUID] {
        var remaining = Dictionary(uniqueKeysWithValues: items.map { ($0.id, 0) })
        var outgoing: [UUID: [UUID]] = [:]
        for dependency in dependencies where remaining[dependency.toID] != nil && remaining[dependency.fromID] != nil {
            remaining[dependency.toID, default: 0] += 1
            outgoing[dependency.fromID, default: []].append(dependency.toID)
        }
        var ready = items.map(\.id).filter { remaining[$0] == 0 }
        var order: [UUID] = []
        order.reserveCapacity(items.count)
        while let id = ready.popLast() {
            order.append(id)
            for next in outgoing[id] ?? [] {
                remaining[next, default: 0] -= 1
                if remaining[next] == 0 { ready.append(next) }
            }
        }
        return order
    }

    /// Clamps `itemID` against every relationship pointing at it, then
    /// propagates the resulting movement downstream. Call this after
    /// `itemID`'s own span changes directly — a drag, a start date or
    /// duration edited in the inspector, a resize. Duration changes go
    /// through here too, not `propagateShift` alone: a finish-anchored
    /// relationship measures the successor's own duration, so changing
    /// it can newly violate the constraint.
    mutating func rescheduleAfterMove(of itemID: UUID, previousStartDay: Double, previousEndDay: Double) {
        guard let index = items.firstIndex(where: { $0.id == itemID }) else { return }
        let floor = dependencyFloor(for: items[index])
        if let floor, items[index].startDay < floor {
            items[index].startDay = floor
        }
        shiftDownstream(of: [itemID: (items[index].startDay - previousStartDay, items[index].endDay - previousEndDay)])
    }

    // MARK: - Hierarchy (summary tasks)

    /// Every item directly nested under `id`.
    func children(of id: UUID) -> [GanttItem] {
        items.filter { $0.parentID == id }
    }

    /// Every descendant of `id` — children, grandchildren, and so on —
    /// found by walking down the parent tree.
    func descendantIDs(of id: UUID) -> Set<UUID> {
        var result: Set<UUID> = []
        var stack = children(of: id).map(\.id)
        while let current = stack.popLast() {
            guard result.insert(current).inserted else { continue }
            stack.append(contentsOf: children(of: current).map(\.id))
        }
        return result
    }

    /// Every ancestor of `id` — its parent, grandparent, and so on —
    /// found by walking up the parent chain. The mirror of
    /// `descendantIDs(of:)`.
    func ancestorIDs(of id: UUID) -> Set<UUID> {
        var result: Set<UUID> = []
        var current = item(withID: id)?.parentID
        while let parentID = current, result.insert(parentID).inserted {
            current = item(withID: parentID)?.parentID
        }
        return result
    }

    /// True if making `parent` the parent of `child` would create a
    /// cycle, i.e. `parent` is `child` itself or already one of its
    /// descendants.
    func wouldCreateParentCycle(child: UUID, parent: UUID) -> Bool {
        child == parent || descendantIDs(of: child).contains(parent)
    }

    /// Depth in the parent chain (0 for a top-level item). Used to
    /// process nested summaries deepest-first when rolling up spans, so
    /// an outer summary's span reflects its inner summaries' just-updated
    /// spans rather than stale ones.
    func depth(of id: UUID) -> Int {
        var depth = 0
        var current = item(withID: id)?.parentID
        while let parentID = current {
            depth += 1
            current = item(withID: parentID)?.parentID
        }
        return depth
    }

    /// Sets (or clears, via nil) `id`'s parent, guarding against
    /// self-parenting and cycles. No-ops silently on an invalid request,
    /// mirroring `addDependency`'s guard-and-return style.
    mutating func setParent(_ parentID: UUID?, for id: UUID) {
        guard let index = items.firstIndex(where: { $0.id == id }) else { return }
        if let parentID {
            guard item(withID: parentID) != nil,
                  !wouldCreateParentCycle(child: id, parent: parentID)
            else { return }
        }
        items[index].parentID = parentID
    }

    /// Recomputes every summary task's span (min child start, max child
    /// end) and rolled-up percent-complete (duration-weighted mean of its
    /// children), processing nested summaries deepest-first so an outer
    /// summary's span already reflects its inner summaries' up-to-date
    /// spans. A childless summary keeps whatever span it already has
    /// rather than collapsing to zero width. Idempotent — safe to call
    /// after every mutation, which is exactly how it's used (see
    /// `ContentView.setChart`).
    mutating func recomputeSummarySpans() {
        let summaryIDs = items
            .filter { $0.kind == .summary }
            .map(\.id)
            .sorted { depth(of: $0) > depth(of: $1) }
        for summaryID in summaryIDs {
            guard let index = items.firstIndex(where: { $0.id == summaryID }) else { continue }
            let kids = children(of: summaryID)
            guard !kids.isEmpty else { continue }
            let newStart = kids.map(\.startDay).min()!
            let newEnd = kids.map { seriesEnd(of: $0) }.max()!
            items[index].startDay = newStart
            items[index].durationDays = newEnd - newStart
            // A series weighs as much as all its occurrences.
            let weights = kids.map { $0.isRepeating ? $0.durationDays * Double(occurrences(of: $0).count) : $0.durationDays }
            let totalDuration = weights.reduce(0, +)
            if totalDuration > 0 {
                items[index].percentComplete = zip(kids, weights).reduce(0) { $0 + $1.0.percentComplete * $1.1 } / totalDuration
            }
        }
    }

    /// Settles every derived field after an edit, in dependency order:
    /// effort-driven tasks first, since a summary's span is derived from
    /// its children's and would otherwise roll up spans one edit stale,
    /// then the summaries, then the rows summaries sit in. Every edit
    /// lands through this, from the canvas (`ContentView.setChart`), the
    /// assistant (`ChartProject.settlingChangedSheets(since:)`), or
    /// gantlett-mcp.
    mutating func settleDerivedFields() {
        settleFilter()
        recomputeEffortDrivenDurations()
        openEmptySummaries()
        recomputeSummarySpans()
        enforceSummaryRowOrdering()
        // Last, since a colour rule reads the settled schedule: a summary's
        // rolled-up progress, and the critical path.
        resolveThemeColors()
    }

    /// Maintains the invariant that every summary task sits exactly one
    /// row above its highest (topmost) child — not merely "at least"
    /// one row above, but always normalized to exactly that, the same
    /// way `recomputeSummarySpans()` always normalizes a summary's span
    /// to exactly its children's extent rather than only correcting an
    /// outright violation. This has to match unconditionally: the
    /// live drag preview (`GanttCanvasView.effectiveSummaryRect`) always
    /// pins a summary to a fixed clearance above its current topmost
    /// child too, and if this only corrected genuine violations, a
    /// summary that started with *more* than the minimum gap would
    /// never actually get pulled down to match — so releasing a drag
    /// that visually tightened the gap would snap back to that stale,
    /// wider committed value instead of keeping what was just shown.
    /// Processes nested summaries deepest-first, mirroring
    /// `recomputeSummarySpans()`, so an outer summary's row is set
    /// against its inner summary's already-normalized row rather than a
    /// stale one. If the target row would be negative, or in the swimlane
    /// above its child's, every item's row from the child's on is shifted
    /// down by one first — the same "make room" trick
    /// `groupIntoSummary` already uses. Idempotent — safe to call after
    /// every mutation, which is exactly how it's used (see
    /// `ContentView.setChart`).
    mutating func enforceSummaryRowOrdering() {
        let summaryIDs = items
            .filter { $0.kind == .summary }
            .map(\.id)
            .sorted { depth(of: $0) > depth(of: $1) }
        for summaryID in summaryIDs {
            guard let index = items.firstIndex(where: { $0.id == summaryID }) else { continue }
            guard let minChildRow = children(of: summaryID).map(\.row).min() else { continue }
            var targetRow = minChildRow - 1
            if targetRow < 0 || swimlanes.contains(where: { $0.row == minChildRow }) {
                openRows(1, at: minChildRow, for: minChildRow)
                targetRow += 1
            }
            guard items[index].row != targetRow else { continue }
            items[index].row = targetRow
            rowCount = max(rowCount, targetRow + 3)
        }
    }

    /// Arrange ▸ Bring to Front: draws `ids` above everything else, by
    /// moving them to the end of `items` (which is drawing order), each
    /// keeping its place among the others moved. Returns whether anything
    /// moved.
    @discardableResult
    mutating func bringToFront(ids: Set<UUID>) -> Bool {
        let reordered = items.filter { !ids.contains($0.id) } + items.filter { ids.contains($0.id) }
        defer { items = reordered }
        return reordered.map(\.id) != items.map(\.id)
    }

    /// Arrange ▸ Send to Back: draws `ids` beneath everything else.
    @discardableResult
    mutating func sendToBack(ids: Set<UUID>) -> Bool {
        let reordered = items.filter { ids.contains($0.id) } + items.filter { !ids.contains($0.id) }
        defer { items = reordered }
        return reordered.map(\.id) != items.map(\.id)
    }

    /// Groups the schedule items among `ids` (skipping any whose summary
    /// is also in `ids`) under one new summary task, inside the summary
    /// they were all in, if they shared one. It goes a row above the topmost
    /// member, moving that member and everything from there down a row
    /// first if something is on it already. Requires at least two eligible members;
    /// returns the new summary's id, or nil otherwise.
    mutating func groupIntoSummary(ids: Set<UUID>) -> UUID? {
        let members = outlineRoots(of: ids)
        guard members.count > 1 else { return nil }

        let minRow = members.map(\.row).min() ?? 0
        let summaryRow: Int
        let memberParent = members[0].parentID
        let sharedParent = members.allSatisfy { $0.parentID == memberParent } ? memberParent : nil
        // The bar of the summary they're in comes up out of the way itself.
        let taken = items.contains { $0.kind.canNestInSummary && $0.row == minRow - 1 && $0.id != sharedParent }
        if minRow == 0 || taken || swimlanes.contains(where: { $0.row == minRow }) {
            openRows(1, at: minRow, for: minRow)
            summaryRow = minRow
        } else {
            summaryRow = minRow - 1
        }

        var summary = GanttItem(kind: .summary, name: PrimitiveKind.summary.defaultName,
                                 row: summaryRow, startDay: 0, durationDays: 1)
        // A group whose members share a chosen colour (a palette slot, or
        // the same custom colour) takes it; otherwise the summary's own.
        if let first = members.first, first.themeColor != .kindDefault,
           members.allSatisfy({ $0.themeColor == first.themeColor && $0.color.matchesRGB(first.color) }) {
            summary.themeColor = first.themeColor
            summary.color = first.color
        }
        summary.parentID = sharedParent
        let summaryID = summary.id
        items.append(summary)
        for member in members {
            setParent(summaryID, for: member.id)
        }
        rowCount = max(rowCount, summaryRow + 3)
        recomputeSummarySpans()
        return summaryID
    }

    /// Dissolves a summary task: its direct children are re-parented to
    /// the summary's own parent (so nesting collapses by one level
    /// rather than always scattering to top-level), and the summary item
    /// itself is removed.
    mutating func ungroupSummary(id: UUID) {
        guard let summary = item(withID: id), summary.kind == .summary else { return }
        let grandParentID = summary.parentID
        for child in children(of: id) {
            setParent(grandParentID, for: child.id)
        }
        removeItem(id: id)
    }

    // MARK: - Resources

    /// The one fictional full-time resource an unallocated task is sized
    /// against, so "hours of work" still divides by *something* when
    /// nobody has been allocated yet — a task with 40 hours on it and an
    /// empty allocation is a normal five-day task, not an infinitely
    /// long one. Never appears in `resources` and never gets a badge; it
    /// exists purely as the denominator of last resort.
    static let assumedResource = Resource(name: "Unassigned", availability: 1, workCalendar: .standard)

    func resource(withID id: UUID) -> Resource? {
        resources.first { $0.id == id }
    }

    /// `item`'s allocation, resolved to real resources in the order it
    /// records them, silently dropping any id whose resource has since
    /// been deleted.
    func assignedResources(for item: GanttItem) -> [Resource] {
        item.resourceIDs.compactMap { resource(withID: $0) }
    }

    /// Whether work can be allocated to this kind at all — tasks only.
    /// A milestone is a zero-duration event and a summary's span is
    /// derived from its children, so neither has any work for a resource
    /// to absorb.
    func canAllocateResources(to item: GanttItem) -> Bool { item.kind == .task }

    /// Every resource whose capacity counts toward `item`'s duration:
    /// its own allocation, or `assumedResource` when that's empty.
    func effortResources(for item: GanttItem) -> [Resource] {
        let assigned = assignedResources(for: item)
        return assigned.isEmpty ? [Self.assumedResource] : assigned
    }

    /// Hours of work `item`'s allocation delivers on a single day that
    /// all of them work — the divisor in "duration is allocated hours
    /// divided by the resources allocated to the task", with each
    /// resource contributing its own availability and day length rather
    /// than counting as a flat 1.
    func dailyEffortHours(for item: GanttItem) -> Double {
        effortResources(for: item).reduce(0) { $0 + $1.hoursPerWorkingDay }
    }

    /// The weekdays on which *somebody* on `item`'s allocation is
    /// working. A calendar day nobody works is skipped when converting
    /// working days into a calendar span, which is what stretches an
    /// effort-driven task over the weekends inside it.
    func workingWeekdays(for item: GanttItem) -> Set<Int> {
        effortResources(for: item).reduce(into: Set<Int>()) { $0.formUnion($1.workCalendar.workingWeekdays) }
    }

    /// `item`'s duration in calendar days as its allocated hours and
    /// resources imply, or `nil` when it isn't effort-driven (see
    /// `GanttItem.allocatedHours`) or the allocation can't do any work
    /// at all (zero availability, or a calendar with no working days) —
    /// in which case its existing duration is left alone rather than
    /// being driven to zero or infinity.
    func effortDrivenDuration(for item: GanttItem) -> Double? {
        guard item.isEffortDriven, let hours = item.allocatedHours, hours > 0 else { return nil }
        let daily = dailyEffortHours(for: item)
        guard daily > 0 else { return nil }
        return workingSpan(for: item, workingDays: max(1, Int((hours / daily).rounded(.up))))
    }

    /// `item`'s calendar span as it's derived rather than set: from its
    /// hours when it's effort-driven, from its working days when it has
    /// resources and no hours, and otherwise nil (its own duration stands).
    func derivedDuration(for item: GanttItem) -> Double? {
        if item.isEffortDriven { return effortDrivenDuration(for: item) }
        guard item.isWorkingDayTask, let workDays = item.workDays else { return nil }
        return workingSpan(for: item, workingDays: max(1, workDays))
    }

    /// The chart's holidays as day indices from the project start.
    var holidayDays: Set<Int> {
        Set(holidays.map { Int(day(for: $0.date).rounded()) })
    }

    /// The days `resource` is on leave, as day indices from the project start.
    func leaveDays(of resource: Resource) -> Set<Int> {
        var days: Set<Int> = []
        for period in resource.leave {
            let first = Int(day(for: period.from).rounded()), last = Int(day(for: period.to).rounded())
            if last >= first { days.formUnion(first...last) }
        }
        return days
    }

    /// Whether `resource` works whole day `day`: its calendar covers the
    /// weekday, it isn't a holiday, and it isn't on leave. The one test the
    /// span walk, the utilisation graph, and levelling all use.
    func works(_ resource: Resource, onDay day: Int, weekday: Int, holidays: Set<Int>, leave: Set<Int>) -> Bool {
        resource.workCalendar.isWorkingDay(weekday) && !holidays.contains(day) && !leave.contains(day)
    }

    /// Whether whole day `day` is one somebody on `resources` works.
    private func isWorkingDay(_ day: Int, resources: [(Resource, Set<Int>)], holidays: Set<Int>, calendar: Calendar) -> Bool {
        let weekday = calendar.component(.weekday, from: date(forDay: Double(day)))
        return resources.contains { works($0.0, onDay: day, weekday: weekday, holidays: holidays, leave: $0.1) }
    }

    /// The calendar days, walking forward from `item`'s start, that cover
    /// `workingDays` days somebody on its allocation works, or nil when its
    /// allocation works no day at all. A job needing one working day that
    /// starts on a Saturday runs Saturday to Monday.
    func workingSpan(for item: GanttItem, workingDays: Int) -> Double? {
        guard !workingWeekdays(for: item).isEmpty else { return nil }
        let resources = effortResources(for: item).map { ($0, leaveDays(of: $0)) }
        let holidays = holidayDays
        let calendar = Calendar.current
        let first = Int(item.startDay.rounded(.down))
        var covered = 0
        var calendarDays = 0
        while covered < workingDays, calendarDays < 3_650 {
            if isWorkingDay(first + calendarDays, resources: resources, holidays: holidays, calendar: calendar) { covered += 1 }
            calendarDays += 1
        }
        return Double(max(1, calendarDays))
    }

    /// The first whole day from `day` on that somebody on `item`'s
    /// allocation works, or nil when it works no day at all.
    func firstWorkedDay(for item: GanttItem, onOrAfter day: Int) -> Int? {
        guard !workingWeekdays(for: item).isEmpty else { return nil }
        let resources = effortResources(for: item).map { ($0, leaveDays(of: $0)) }
        let holidays = holidayDays
        let calendar = Calendar.current
        return (day..<(day + 3_650)).first { isWorkingDay($0, resources: resources, holidays: holidays, calendar: calendar) }
    }

    /// How many of the `count` whole days from `first` somebody on `item`'s
    /// allocation works.
    func workedDays(for item: GanttItem, from first: Int, count: Int) -> Int {
        guard count > 0, !workingWeekdays(for: item).isEmpty else { return 0 }
        let resources = effortResources(for: item).map { ($0, leaveDays(of: $0)) }
        let holidays = holidayDays
        let calendar = Calendar.current
        return (0..<count).count { isWorkingDay(first + $0, resources: resources, holidays: holidays, calendar: calendar) }
    }

    /// How many days of `item`'s current span are days somebody on its
    /// allocation actually works — the inverse of `workingSpan`.
    func workingDayCount(for item: GanttItem) -> Int {
        guard !workingWeekdays(for: item).isEmpty else { return 0 }
        let resources = effortResources(for: item).map { ($0, leaveDays(of: $0)) }
        let holidays = holidayDays
        let calendar = Calendar.current
        let first = Int(item.startDay.rounded(.down))
        let span = max(1, Int(item.durationDays.rounded()))
        return (0..<span).count { isWorkingDay(first + $0, resources: resources, holidays: holidays, calendar: calendar) }
    }

    /// Keeps each task's working-day count in step with its allocation: a
    /// task newly given resources reads its number of days as working days;
    /// one that has lost its last resource, or gained hours, drops the count
    /// and keeps its calendar span.
    mutating func normalizeWorkDays() {
        for index in items.indices {
            if items[index].isWorkingDayTask {
                if items[index].workDays == nil { items[index].workDays = max(1, Int(items[index].durationDays.rounded())) }
            } else if items[index].workDays != nil {
                items[index].workDays = nil
            }
        }
    }

    /// The hours that would reproduce `item`'s *current* span given its
    /// current allocation, so switching a task to effort-driven starts
    /// from the work its existing duration already implies rather than
    /// some arbitrary number. It preserves the amount of work, not the
    /// span down to the day: a duration whose last day or two nobody
    /// works (a task that ran to Sunday on a Mon–Fri calendar) has no
    /// hours in that tail to preserve, so the derived finish pulls back
    /// to the last working day.
    func equivalentAllocatedHours(for item: GanttItem) -> Double {
        let workingDays = max(1, workingDayCount(for: item))
        let daily = dailyEffortHours(for: item)
        guard daily > 0 else { return Double(workingDays) * WorkCalendar.standard.hoursPerDay }
        return (Double(workingDays) * daily).rounded()
    }

    /// Re-derives every effort-driven task's `durationDays` from its
    /// hours and allocation, rescheduling anything downstream of a task
    /// whose span actually changed. Idempotent, and called on every
    /// mutation alongside `recomputeSummarySpans()` (see
    /// `ContentView.setChart`), so allocating a resource, editing a
    /// resource's availability, and editing the hours all land on the
    /// same recalculated schedule by the same route.
    ///
    /// Repeats until it settles because the two steps feed each other: a
    /// new duration can push a successor later, and a successor that
    /// moves to a different weekday can need a different *calendar* span
    /// for the same number of working days. Capped rather than looped to
    /// a fixed point so a pathological chart can't spin here.
    mutating func recomputeEffortDrivenDurations() {
        normalizeWorkDays()
        // A moved start can push a successor onto a day off in turn, so a
        // chain can take a round per link; capped only against a
        // pathological chart.
        for _ in 0..<64 {
            // Every span re-derived where it stands, then what's downstream
            // moved once for all of them together (see `shiftDownstream`).
            var changes: [UUID: (start: Double, end: Double)] = [:]
            for index in items.indices {
                let item = items[index]
                // A task counted in working days never starts on a day
                // nobody on it works: it moves on to the next one.
                var moved = item
                if item.countsWorkingDays, let next = firstWorkedDay(for: item, onOrAfter: Int(item.startDay.rounded(.down))),
                   Double(next) > item.startDay {
                    moved.startDay = Double(next)
                }
                let duration = derivedDuration(for: moved) ?? item.durationDays
                guard moved.startDay != item.startDay || duration != item.durationDays else { continue }
                items[index].startDay = moved.startDay
                items[index].durationDays = duration
                changes[item.id] = (moved.startDay - item.startDay,
                                    moved.startDay + duration - item.startDay - item.durationDays)
            }
            if changes.isEmpty { return }
            shiftDownstream(of: changes)
        }
    }

    /// The next unused default name for a new resource, mirroring
    /// `uniqueName(for:)`: "Resource", then "Resource-1", and so on.
    func uniqueResourceName(base: String = "Resource") -> String {
        let existingNames = Set(resources.map(\.name))
        guard existingNames.contains(base) else { return base }
        var suffix = 1
        while existingNames.contains("\(base)-\(suffix)") {
            suffix += 1
        }
        return "\(base)-\(suffix)"
    }

    /// Appends a new resource, coloring it from `Resource.palette` by
    /// position so a few resources are distinguishable on a task bar
    /// without anyone choosing colors, and returns its id.
    @discardableResult
    mutating func addResource(name: String? = nil) -> UUID {
        let resource = Resource(
            name: name ?? uniqueResourceName(),
            color: Resource.palette[resources.count % Resource.palette.count]
        )
        resources.append(resource)
        return resource.id
    }

    mutating func update(_ resource: Resource) {
        guard let index = resources.firstIndex(where: { $0.id == resource.id }) else { return }
        resources[index] = resource
    }

    /// Deletes a resource and withdraws it from every task allocated to
    /// it. An effort-driven task left with an empty allocation falls
    /// back to the assumed single resource (see `assumedResource`), so
    /// its duration is recalculated rather than left stale.
    mutating func removeResource(id: UUID) {
        resources.removeAll { $0.id == id }
        for index in items.indices {
            items[index].resourceIDs.removeAll { $0 == id }
        }
    }

    /// Allocates a resource to a task, ignoring a duplicate allocation
    /// and anything that can't take one (see `canAllocateResources`) —
    /// the guard-and-return style `addDependency` uses.
    mutating func allocate(resourceID: UUID, to itemID: UUID) {
        guard resource(withID: resourceID) != nil,
              let index = items.firstIndex(where: { $0.id == itemID }),
              canAllocateResources(to: items[index]),
              !items[index].resourceIDs.contains(resourceID)
        else { return }
        items[index].resourceIDs.append(resourceID)
    }

    mutating func deallocate(resourceID: UUID, from itemID: UUID) {
        guard let index = items.firstIndex(where: { $0.id == itemID }) else { return }
        items[index].resourceIDs.removeAll { $0 == resourceID }
    }

    /// Clears an item's whole allocation, for the callers that set it as
    /// a set rather than one at a time (see `ChartOperationApplier`'s
    /// `resources` field).
    mutating func deallocateAll(from itemID: UUID) {
        guard let index = items.firstIndex(where: { $0.id == itemID }) else { return }
        items[index].resourceIDs.removeAll()
    }

    // MARK: - Multi-select alignment and sizing

    enum HAlign { case left, right, center }
    enum VAlign { case top, bottom, center }

    /// Separators always span the full chart width, so they have no
    /// meaningful horizontal position to align. Summary tasks' horizontal
    /// position is derived from their children, so aligning one directly
    /// would only be undone by the next `recomputeSummarySpans()` pass.
    private func horizontallyAlignable(_ ids: Set<UUID>) -> [GanttItem] {
        items.filter { ids.contains($0.id) && $0.kind != .separator && $0.kind != .summary }
    }

    /// Time bars always span the full chart height, so they have no
    /// meaningful row/vertical position to align.
    private func verticallyAlignable(_ ids: Set<UUID>) -> [GanttItem] {
        items.filter { ids.contains($0.id) && $0.kind != .timeBar }
    }

    mutating func setStartDay(_ day: Double, for id: UUID) {
        guard let index = items.firstIndex(where: { $0.id == id }) else { return }
        let previousStartDay = items[index].startDay
        let previousEndDay = items[index].endDay
        items[index].startDay = max(0, day)
        rescheduleAfterMove(of: id, previousStartDay: previousStartDay, previousEndDay: previousEndDay)
    }

    mutating func setRow(_ row: Int, for id: UUID) {
        guard let index = items.firstIndex(where: { $0.id == id }) else { return }
        items[index].row = max(0, row)
        rowCount = max(rowCount, row + 3)
    }

    /// Aligns the left/right edges or horizontal centers of every selected
    /// item that has a horizontal position (i.e. everything but separators).
    mutating func alignHorizontally(_ alignment: HAlign, ids: Set<UUID>) {
        let subjects = horizontallyAlignable(ids)
        guard subjects.count > 1 else { return }
        switch alignment {
        case .left:
            let target = subjects.map(\.startDay).min() ?? 0
            for subject in subjects { setStartDay(target, for: subject.id) }
        case .right:
            let target = subjects.map(\.endDay).max() ?? 0
            for subject in subjects { setStartDay(target - subject.durationDays, for: subject.id) }
        case .center:
            let minLeft = subjects.map(\.startDay).min() ?? 0
            let maxRight = subjects.map(\.endDay).max() ?? 0
            let center = (minLeft + maxRight) / 2
            for subject in subjects { setStartDay(center - subject.durationDays / 2, for: subject.id) }
        }
    }

    /// Aligns the top/bottom edges or vertical centers (rows) of every
    /// selected item that occupies a row (i.e. everything but time bars).
    mutating func alignVertically(_ alignment: VAlign, ids: Set<UUID>) {
        let subjects = verticallyAlignable(ids)
        guard subjects.count > 1 else { return }
        switch alignment {
        case .top:
            let target = subjects.map(\.row).min() ?? 0
            for subject in subjects { setRow(target, for: subject.id) }
        case .bottom:
            let target = subjects.map(\.row).max() ?? 0
            for subject in subjects { setRow(target, for: subject.id) }
        case .center:
            let minRow = subjects.map(\.row).min() ?? 0
            let maxRow = subjects.map(\.row).max() ?? 0
            let target = Int(((Double(minRow) + Double(maxRow)) / 2).rounded())
            for subject in subjects { setRow(target, for: subject.id) }
        }
    }

    /// Matches every selected task to the widest one's duration, and
    /// every selected text box/callout/arrow to the widest one's point
    /// width — two separate families, since a task's width is
    /// legitimately schedule-driven (`durationDays`) while the others'
    /// is a fixed on-screen size (`widthPoints`, see its doc comment)
    /// that would drift with zoom if matched in day units the way a
    /// task's is. A family only changes if two or more of its own
    /// members are selected. Other kinds don't have a width to match;
    /// summary tasks are excluded implicitly — their width is derived,
    /// not settable — and an effort-driven task (see
    /// `GanttItem.allocatedHours`) is excluded explicitly for the same
    /// reason, since `recomputeEffortDrivenDurations()` would only put
    /// its own derived span straight back.
    mutating func matchWidth(ids: Set<UUID>) {
        let tasks = items.filter { ids.contains($0.id) && $0.kind == .task && !$0.isEffortDriven }
        if tasks.count > 1, let target = tasks.map(\.durationDays).max() {
            for subject in tasks {
                guard let index = items.firstIndex(where: { $0.id == subject.id }) else { continue }
                let previousStartDay = items[index].startDay
                let previousEndDay = items[index].endDay
                items[index].durationDays = target
                rescheduleAfterMove(of: subject.id, previousStartDay: previousStartDay, previousEndDay: previousEndDay)
            }
        }
        let pointWidthSubjects = items.filter { ids.contains($0.id) && ($0.kind == .textBox || $0.kind == .arrow || $0.kind == .callout) }
        if pointWidthSubjects.count > 1,
           let target = pointWidthSubjects.map({ $0.widthPoints ?? $0.fallbackWidthPoints }).max() {
            for subject in pointWidthSubjects {
                guard let index = items.firstIndex(where: { $0.id == subject.id }) else { continue }
                items[index].widthPoints = target
            }
        }
        // Boxes are measured in days, like tasks, but have no schedule to
        // reflow, so they're a family of their own.
        let boxes = items.filter { ids.contains($0.id) && $0.kind == .box }
        if boxes.count > 1, let target = boxes.map(\.durationDays).max() {
            for index in items.indices where items[index].kind == .box && ids.contains(items[index].id) {
                items[index].durationDays = target
            }
        }
    }

    /// Matches every selected item's height to the largest one's, within
    /// each of the two families that represent height differently: the
    /// row-locked kinds match `sizeScale`, while text/callout/text box
    /// (not row-locked, see `heightRows`) match `heightRows` instead. A
    /// family only changes if two or more of its members are selected.
    /// Time bars and arrows are excluded: time bars always span the full
    /// chart height, and an arrow's height is fixed (its thickness comes
    /// from `lineWeight`, not a drag-resizable dimension).
    mutating func matchHeight(ids: Set<UUID>) {
        let subjects = items.filter { ids.contains($0.id) && $0.kind != .timeBar && $0.kind != .arrow }
        let rowLocked = subjects.filter { $0.kind != .text && $0.kind != .textBox && $0.kind != .callout && $0.kind != .box }
        if rowLocked.count > 1, let target = rowLocked.map(\.sizeScale).max() {
            for subject in rowLocked {
                guard let index = items.firstIndex(where: { $0.id == subject.id }) else { continue }
                items[index].sizeScale = target
            }
        }
        let rowUnlocked = subjects.filter { $0.kind == .text || $0.kind == .textBox || $0.kind == .callout }
        if rowUnlocked.count > 1, let target = rowUnlocked.map(\.heightRows).max() {
            for subject in rowUnlocked {
                guard let index = items.firstIndex(where: { $0.id == subject.id }) else { continue }
                items[index].heightRows = target
            }
        }
        // A box's rows are whole rows, not the text kinds' shorter units,
        // so the two don't match each other.
        let boxes = subjects.filter { $0.kind == .box }
        if boxes.count > 1, let target = boxes.map(\.heightRows).max() {
            for index in items.indices where items[index].kind == .box && ids.contains(items[index].id) {
                items[index].heightRows = target
            }
        }
    }
}
