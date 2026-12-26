import SwiftUI

// Schedule baselining: capturing the plan's dates at a point in time, so
// the chart can show how far the schedule has since moved from them.
//
// A chart can keep several and compares against one at a time (see
// docs/spec/baselines.md). The one compared is captured per item (see
// `GanttItem.baselineStart`), so work added later simply has none and
// reads as unplanned rather than as on time. Everything that draws,
// measures, or exports "the baseline" reads it there. The rest wait in
// `ChartModel.baselines`, and choosing one swaps the two.

/// One of a chart's baselines.
nonisolated struct ChartBaseline: Codable, Equatable, Identifiable, Sendable {
    /// An item's planned dates, the finish exclusive as in `GanttItem`.
    struct Span: Equatable, Sendable {
        var start: Date
        var finish: Date
    }

    var id = UUID()
    var name: String
    /// When it was last set; nil for the one compared, whose moment is
    /// `ChartModel.baselineSetAt`, and for one read from another program.
    var setAt: Date? = nil
    /// What it recorded, by item; nil for the one compared, whose dates are
    /// on the items.
    var spans: [UUID: Span]? = nil
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    static let defaultName = "Baseline"
    static let maxNameLength = 200

    var isCompared: Bool { spans == nil }

    init(id: UUID = UUID(), name: String, setAt: Date? = nil, spans: [UUID: Span]? = nil) {
        self.id = id
        self.name = name
        self.setAt = setAt
        self.spans = spans
    }

    private enum CodingKeys: String, CodingKey { case id, name, setAt, items }

    private struct SavedSpan: Codable {
        var id: UUID
        var start: Date
        var finish: Date
    }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        id = try container.decodeIfPresent(UUID.self, forKey: .id) ?? UUID()
        name = try container.decodeIfPresent(String.self, forKey: .name) ?? Self.defaultName
        setAt = try container.decodeIfPresent(Date.self, forKey: .setAt)
        spans = try container.decodeIfPresent([SavedSpan].self, forKey: .items).map { saved in
            Dictionary(saved.map { ($0.id, Span(start: $0.start, finish: $0.finish)) }, uniquingKeysWith: { first, _ in first })
        }
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
    }

    func encode(to encoder: Encoder) throws {
        try unknown.encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(id, forKey: .id)
        try container.encode(name, forKey: .name)
        try container.encodeIfPresent(setAt, forKey: .setAt)
        // In a fixed order, so saving twice writes the same file.
        try container.encodeIfPresent(spans.map { spans in
            spans.map { SavedSpan(id: $0.key, start: $0.value.start, finish: $0.value.finish) }
                .sorted { $0.id.uuidString < $1.id.uuidString }
        }, forKey: .items)
    }
}

/// How far an item has moved from its baseline, in days. Positive means
/// later than planned.
nonisolated struct BaselineVariance: Equatable {
    var start: Double
    var finish: Double

    /// Anything under half a day reads as on plan, since the schedule is
    /// whole-day granular and a drag can leave fractions behind.
    static let tolerance = 0.5

    var isLate: Bool { finish > Self.tolerance }
    var isEarly: Bool { finish < -Self.tolerance }

    /// "3 days late", "1 day early", or "On plan", judged on the finish,
    /// which is what a baseline is usually held to.
    var finishDescription: String {
        Self.describe(finish)
    }

    static func describe(_ days: Double) -> String {
        guard abs(days) > tolerance else { return "On plan" }
        let whole = Int(abs(days).rounded())
        let unit = whole == 1 ? "day" : "days"
        return days > 0 ? "\(whole) \(unit) late" : "\(whole) \(unit) early"
    }
}

/// The chart-wide picture the background inspector shows.
nonisolated struct BaselineSummary: Equatable {
    var baselinedCount: Int
    var lateCount: Int
    var earlyCount: Int
    /// The latest planned finish of anything baselined against the latest
    /// finish now, in days. Nil when nothing is baselined.
    var projectFinishVariance: Double?
}

nonisolated extension PrimitiveKind {
    /// The schedule kinds a baseline records: the same three that have a
    /// span on the calendar. Decorations have nothing to hold to a date.
    var canBaseline: Bool {
        self == .task || self == .milestone || self == .summary
    }
}

nonisolated extension ChartModel {
    var hasBaseline: Bool {
        items.contains { $0.baselineStart != nil }
    }

    /// The item's baseline as day offsets on this chart, for drawing and
    /// for variance. Converted through `day(for:)`, the exact inverse of
    /// the `date(forDay:)` it was captured with, so a baseline set and
    /// read back on the same chart lands on the same day.
    func baselineDays(for item: GanttItem) -> (start: Double, end: Double)? {
        guard item.kind.canBaseline, let start = item.baselineStart, let finish = item.baselineFinish else { return nil }
        return (day(for: start), day(for: finish))
    }

    func baselineVariance(for item: GanttItem) -> BaselineVariance? {
        guard let planned = baselineDays(for: item) else { return nil }
        return BaselineVariance(start: item.startDay - planned.start, finish: item.endDay - planned.end)
    }

    /// Records every schedule item's current span as its baseline, or just
    /// those in `ids`. Summaries are recorded too, from their rolled-up
    /// span, so a phase can be read against its plan as a whole.
    mutating func setBaseline(for ids: Set<UUID>? = nil, at moment: Date = .now) {
        for index in items.indices where items[index].kind.canBaseline && (ids?.contains(items[index].id) ?? true) {
            items[index].baselineStart = date(forDay: items[index].startDay)
            items[index].baselineFinish = date(forDay: items[index].endDay)
        }
        baselineSetAt = moment
    }

    /// Forgets the baseline compared for every item, or just those in `ids`.
    /// With none of it left, the latest of the others is compared instead.
    mutating func clearBaseline(for ids: Set<UUID>? = nil) {
        for index in items.indices where ids?.contains(items[index].id) ?? true {
            items[index].baselineStart = nil
            items[index].baselineFinish = nil
        }
        if !hasBaseline {
            baselineSetAt = nil
            baselines.removeAll(where: \.isCompared)
            compareLatestBaseline()
        }
    }

    // MARK: Several baselines

    /// Every baseline the chart has, in the order they were added, for
    /// showing: a chart's only one needn't be in `baselines`.
    var allBaselines: [ChartBaseline] {
        guard !baselines.isEmpty else {
            return hasBaseline ? [ChartBaseline(id: Self.onlyBaselineID, name: ChartBaseline.defaultName, setAt: baselineSetAt)] : []
        }
        return baselines.map { baseline in
            var shown = baseline
            if baseline.isCompared { shown.setAt = baselineSetAt }
            return shown
        }
    }

    /// What `allBaselines` calls a chart's only one before it has a name.
    static let onlyBaselineID = UUID(uuid: (0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1))

    /// The one everything is measured against.
    var comparedBaseline: ChartBaseline? { allBaselines.first(where: \.isCompared) }

    /// Records the current plan (or just `ids`) as a further baseline and
    /// compares against it, keeping the others. Nothing happens when there's
    /// nothing to record.
    mutating func addBaseline(named name: String? = nil, for ids: Set<UUID>? = nil, at moment: Date = .now) {
        guard items.contains(where: { $0.kind.canBaseline && (ids?.contains($0.id) ?? true) }) else { return }
        let given = Self.trimmedBaselineName(name)
        // A chart's first is just "the baseline" until it's named or joined.
        if hasBaseline || !baselines.isEmpty || given != nil {
            parkComparedBaseline()
            let name = uniqueBaselineName(given ?? "\(ChartBaseline.defaultName) \(baselines.count + 1)")
            baselines.append(ChartBaseline(name: name))
        }
        setBaseline(for: ids, at: moment)
    }

    /// Compares against another of the chart's baselines.
    mutating func compareBaseline(_ id: UUID) {
        guard baselines.contains(where: { $0.id == id && !$0.isCompared }) else { return }
        parkComparedBaseline()
        guard let index = baselines.firstIndex(where: { $0.id == id }), let spans = baselines[index].spans else { return }
        for item in items.indices {
            items[item].baselineStart = spans[items[item].id]?.start
            items[item].baselineFinish = spans[items[item].id]?.finish
        }
        baselineSetAt = baselines[index].setAt
        baselines[index].spans = nil
        baselines[index].setAt = nil
    }

    /// Blank names are refused; one that's taken has a number added.
    mutating func renameBaseline(_ id: UUID, to name: String) {
        guard let name = Self.trimmedBaselineName(name), allBaselines.contains(where: { $0.id == id && $0.name != name }) else { return }
        if baselines.isEmpty { baselines = [ChartBaseline(name: ChartBaseline.defaultName)] }
        guard let index = baselines.firstIndex(where: { $0.id == id }) ?? (id == Self.onlyBaselineID ? 0 : nil) else { return }
        baselines[index].name = uniqueBaselineName(name, besides: baselines[index].id)
    }

    /// Forgets one baseline whole, compared or not.
    mutating func removeBaseline(_ id: UUID) {
        guard let baseline = allBaselines.first(where: { $0.id == id }) else { return }
        if baseline.isCompared { clearBaseline() } else { baselines.removeAll { $0.id == id } }
    }

    /// A baseline by name, however it's capitalised.
    func baseline(named name: String) -> ChartBaseline? {
        guard let name = Self.trimmedBaselineName(name) else { return nil }
        return allBaselines.first { $0.name.caseInsensitiveCompare(name) == .orderedSame }
    }

    /// After reading a file: exactly one baseline is compared, whatever an
    /// app that knows of only one did to it.
    mutating func repairBaselines() {
        guard !baselines.isEmpty else { return }
        var ids = Set<UUID>(), hasCompared = false
        for index in baselines.indices {
            if !ids.insert(baselines[index].id).inserted { baselines[index].id = UUID() }
            guard baselines[index].isCompared else { continue }
            if hasCompared { baselines[index].spans = [:] }
            hasCompared = true
            baselines[index].setAt = nil
        }
        baselines.removeAll { $0.spans?.isEmpty == true }
        // `baselineSetAt` goes only when the baseline is cleared, not when
        // the last item in it is deleted.
        if !hasBaseline, baselineSetAt == nil {
            baselines.removeAll(where: \.isCompared)
            compareLatestBaseline()
        } else if !hasCompared {
            baselines.insert(ChartBaseline(name: uniqueBaselineName(ChartBaseline.defaultName)), at: 0)
        }
    }

    /// Moves the compared baseline off the items into its place in the list.
    private mutating func parkComparedBaseline() {
        if baselines.isEmpty, hasBaseline { baselines = [ChartBaseline(name: "\(ChartBaseline.defaultName) 1")] }
        guard let index = baselines.firstIndex(where: \.isCompared) else { return }
        var spans: [UUID: ChartBaseline.Span] = [:]
        for item in items.indices {
            if let start = items[item].baselineStart, let finish = items[item].baselineFinish {
                spans[items[item].id] = ChartBaseline.Span(start: start, finish: finish)
            }
            items[item].baselineStart = nil
            items[item].baselineFinish = nil
        }
        baselines[index].setAt = baselineSetAt
        baselines[index].spans = spans
        baselineSetAt = nil
        if spans.isEmpty { baselines.remove(at: index) }
    }

    private mutating func compareLatestBaseline() {
        let latest = baselines.max { ($0.setAt ?? .distantPast) < ($1.setAt ?? .distantPast) }
        if let latest { compareBaseline(latest.id) }
    }

    private static func trimmedBaselineName(_ name: String?) -> String? {
        let trimmed = (name ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? nil : String(trimmed.prefix(ChartBaseline.maxNameLength))
    }

    private func uniqueBaselineName(_ name: String, besides id: UUID? = nil) -> String {
        let taken = Set(baselines.filter { $0.id != id }.map { $0.name.lowercased() })
        guard taken.contains(name.lowercased()) else { return name }
        // "Baseline 2" is followed by "Baseline 3", and "Kickoff" by "Kickoff 2".
        let words = name.split(separator: " ")
        let isNumbered = words.count > 1 && Int(words[words.count - 1]) != nil
        let stem = isNumbered ? words.dropLast().joined(separator: " ") : name
        return (2...).lazy.map { "\(stem) \($0)" }.first { !taken.contains($0.lowercased()) } ?? name
    }

    var baselineSummary: BaselineSummary {
        var baselined = 0, late = 0, early = 0
        var plannedFinish: Double?
        var currentFinish: Double?
        for item in items where item.kind.canBaseline && item.kind != .summary {
            guard let variance = baselineVariance(for: item), let planned = baselineDays(for: item) else { continue }
            baselined += 1
            if variance.isLate { late += 1 }
            if variance.isEarly { early += 1 }
            plannedFinish = max(plannedFinish ?? planned.end, planned.end)
            currentFinish = max(currentFinish ?? item.endDay, item.endDay)
        }
        let finishVariance = zip2(currentFinish, plannedFinish).map { $0 - $1 }
        return BaselineSummary(baselinedCount: baselined, lateCount: late, earlyCount: early,
                               projectFinishVariance: finishVariance)
    }
}

nonisolated private func zip2<A, B>(_ a: A?, _ b: B?) -> (A, B)? {
    guard let a, let b else { return nil }
    return (a, b)
}

/// One item's baseline as the page draws it: a thin bar tucked under the
/// item's own bar in its row, or a small hollow diamond for a milestone.
/// Worked out here once so the canvas (`BaselineLayer`) and the SVG
/// export behind Copy Chart and printing place it identically.
struct BaselineMark: Equatable, Identifiable {
    enum Shape: Equatable { case bar, diamond }

    var id: UUID
    var shape: Shape
    var rect: CGRect
    var isLate: Bool

    static let fill = ItemColor(red: 0.55, green: 0.58, blue: 0.63, opacity: 1)
    static let lateStroke = ItemColor(red: 0.86, green: 0.16, blue: 0.14, opacity: 1)

    /// The marks for every baselined item, or none when the chart isn't
    /// showing its baseline. `itemIDs` restricts them to a selection, for
    /// copying and printing just part of the chart.
    static func marks(for chart: ChartModel, metrics: ChartMetrics, itemIDs: Set<UUID>? = nil) -> [BaselineMark] {
        guard chart.showsBaseline else { return [] }
        return chart.items.compactMap { item in
            guard itemIDs?.contains(item.id) ?? true, !metrics.folding.isHidden(item.id),
                  let planned = chart.baselineDays(for: item) else { return nil }
            let late = chart.baselineVariance(for: item)?.isLate ?? false
            let rowTop = metrics.yForRow(item.row)
            if item.kind == .milestone {
                let size = max(7, metrics.rowHeight * 0.3)
                return BaselineMark(id: item.id, shape: .diamond,
                                    rect: CGRect(x: metrics.xForDay(planned.start) - size / 2,
                                                 y: rowTop + metrics.rowHeight * 0.95 - size,
                                                 width: size, height: size),
                                    isLate: late)
            }
            // The item's own bar ends 0.85 of the way down its row (it's
            // 0.7 of the row, centred); the baseline sits just below it.
            let height = max(3, metrics.rowHeight * 0.1)
            let x = metrics.xForDay(planned.start)
            return BaselineMark(id: item.id, shape: .bar,
                                rect: CGRect(x: x, y: rowTop + metrics.rowHeight * 0.87,
                                             width: max(3, metrics.xForDay(planned.end) - x), height: height),
                                isLate: late)
        }
    }

    func path() -> Path {
        switch shape {
        case .bar:
            return Path(roundedRect: rect, cornerRadius: rect.height / 2)
        case .diamond:
            var path = Path()
            path.move(to: CGPoint(x: rect.midX, y: rect.minY))
            path.addLine(to: CGPoint(x: rect.maxX, y: rect.midY))
            path.addLine(to: CGPoint(x: rect.midX, y: rect.maxY))
            path.addLine(to: CGPoint(x: rect.minX, y: rect.midY))
            path.closeSubpath()
            return path
        }
    }
}

/// Every baseline mark on the chart, drawn into one `Canvas` under the
/// items, the same way `DependencyLayer` draws the arrows. A bar is grey;
/// one whose item now finishes late is edged in red, so slippage reads at
/// a glance without having to compare the bar above.
struct BaselineLayer: View, Equatable {
    let marks: [BaselineMark]

    var body: some View {
        Canvas { context, _ in
            for mark in marks {
                let path = mark.path()
                switch mark.shape {
                case .bar:
                    context.fill(path, with: .color(BaselineMark.fill.color.opacity(0.75)))
                    if mark.isLate {
                        context.stroke(path, with: .color(BaselineMark.lateStroke.color), lineWidth: 1)
                    }
                case .diamond:
                    context.stroke(path, with: .color(mark.isLate ? BaselineMark.lateStroke.color
                                                                  : BaselineMark.fill.color),
                                   lineWidth: 1.5)
                }
            }
        }
        .allowsHitTesting(false)
    }
}

// MARK: - Menu commands

/// The focused window's baseline commands, handed to the Edit menu the
/// same way `ResourceLevelingActions` hands it levelling. A nil action
/// greys its menu item out.
nonisolated struct BaselineActions {
    var setForChart: (() -> Void)?
    var setForSelection: (() -> Void)?
    /// Records a further one, keeping those there are.
    var add: (() -> Void)?
    /// The chart's baselines, and choosing which to compare against.
    var baselines: [ChartBaseline] = []
    var compare: ((UUID) -> Void)?
    var clear: (() -> Void)?
}

private struct BaselineActionsKey: FocusedValueKey {
    typealias Value = BaselineActions
}

extension FocusedValues {
    var baselineActions: BaselineActions? {
        get { self[BaselineActionsKey.self] }
        set { self[BaselineActionsKey.self] = newValue }
    }
}

struct BaselineMenuCommands: View {
    @FocusedValue(\.baselineActions) private var actions

    var body: some View {
        Group {
            Button("Set Baseline") { actions?.setForChart?() }
                .keyboardShortcut("b", modifiers: [.command, .option])
                .disabled(actions?.setForChart == nil)
            Button("Set Baseline for Selection") { actions?.setForSelection?() }
                .keyboardShortcut("b", modifiers: [.command, .option, .shift])
                .disabled(actions?.setForSelection == nil)
            Button("Add Baseline") { actions?.add?() }
                .disabled(actions?.add == nil)
            Menu("Compare With") {
                ForEach(actions?.baselines ?? []) { baseline in
                    Toggle(baseline.name, isOn: Binding(get: { baseline.isCompared },
                                                        set: { _ in actions?.compare?(baseline.id) }))
                }
            }
            .disabled((actions?.baselines.count ?? 0) < 2)
            Button("Clear Baseline") { actions?.clear?() }
                .disabled(actions?.clear == nil)
        }
    }
}
