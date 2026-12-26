import Foundation

/// One tab of a project: an independent Gantt chart with its own items,
/// dependencies, resources, project span, and view settings, plus the
/// name shown on its tab.
nonisolated struct ChartSheet: Codable, Equatable, Identifiable {
    var id: UUID = UUID()
    var name: String {
        didSet { storedChart.tabName = name }
    }
    /// The tab's chart, which always knows the tab's name (see
    /// `ChartModel.tabName`), however it was put here.
    var chart: ChartModel {
        get { storedChart }
        set {
            storedChart = newValue
            storedChart.tabName = name
        }
    }
    private var storedChart: ChartModel
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    init(id: UUID = UUID(), name: String, chart: ChartModel) {
        self.id = id
        self.name = name
        storedChart = chart
        storedChart.tabName = name
    }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        self.init(id: try container.decode(UUID.self, forKey: .id),
                  name: try container.decode(String.self, forKey: .name),
                  chart: try container.decode(ChartModel.self, forKey: .storedChart))
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
    }

    func encode(to encoder: Encoder) throws {
        try unknown.encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(id, forKey: .id)
        try container.encode(name, forKey: .name)
        try container.encode(storedChart, forKey: .storedChart)
    }

    private enum CodingKeys: String, CodingKey {
        case id, name
        case storedChart = "chart"
    }
}

/// The complete contents of a document: its tabs, in display order, and
/// which one is showing.
///
/// Everything that edits a chart still edits a single `ChartModel`: the
/// document hands the rest of the app the active sheet's chart through
/// `activeChart` (see `GanttDocument.chart`), so the canvas, inspector,
/// assistant, export, and printing all act on whichever tab is in front
/// and none of them had to learn that tabs exist.
nonisolated struct ChartProject: Codable, Equatable {
    /// Never empty: a project always has at least one tab to show, which
    /// is why `removeSheet(id:)` refuses to take the last one and decoding
    /// rejects a file without any.
    private(set) var sheets: [ChartSheet]
    /// Saved with the file so a project reopens on the tab it was left
    /// on, the way Keynote reopens on the slide it was left on.
    var activeSheetID: UUID
    /// Whether the tabs share one theme, so choosing or adjusting it on
    /// any tab does the same to all (see `applyTheme(_:restyleCustom:toSheet:)`).
    /// The document's rather than a chart's, being about how the tabs
    /// relate to each other.
    var themesLinked: Bool = false
    /// Where objects on any tab come from (see `Connection`). Saved as
    /// `connections`, through `unknown`, and only when there are any.
    var connections: [Connection] = []
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    static let defaultSheetBaseName = "Chart"

    init(chart: ChartModel = ChartModel()) {
        let sheet = ChartSheet(name: "\(Self.defaultSheetBaseName) 1", chart: chart)
        sheets = [sheet]
        activeSheetID = sheet.id
    }

    /// Tolerates a missing or stale `activeSheetID` (falling back to the
    /// first tab) but not an empty tab list, which has nothing to show.
    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        let sheets = try container.decode([ChartSheet].self, forKey: .sheets)
        guard let first = sheets.first else {
            throw DecodingError.dataCorruptedError(forKey: .sheets, in: container,
                                                   debugDescription: "A project needs at least one chart.")
        }
        self.sheets = sheets
        let active = try container.decodeIfPresent(UUID.self, forKey: .activeSheetID)
        activeSheetID = active.flatMap { id in sheets.contains { $0.id == id } ? id : nil } ?? first.id
        themesLinked = try container.decodeIfPresent(Bool.self, forKey: .themesLinked) ?? false
        // The version is `ChartFileFormat`'s to write.
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self, ignoring: ["formatVersion"])
        // All or none, so one this build can't read isn't dropped.
        connections = unknown.take("connections") { json in
            let read = json.array?.map(Connection.init(json:)) ?? [nil]
            return read.contains { $0 == nil } ? nil : read.compactMap(\.self)
        } ?? []
    }

    func encode(to encoder: Encoder) throws {
        try unknown.adding(connections.isEmpty ? nil : .array(connections.map(\.json)), as: "connections").encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(sheets, forKey: .sheets)
        try container.encode(activeSheetID, forKey: .activeSheetID)
        try container.encode(themesLinked, forKey: .themesLinked)
    }

    private enum CodingKeys: String, CodingKey { case sheets, activeSheetID, themesLinked }

    var activeIndex: Int {
        sheets.firstIndex { $0.id == activeSheetID } ?? 0
    }

    var activeSheet: ChartSheet { sheets[activeIndex] }

    /// The chart on the tab in front.
    var activeChart: ChartModel {
        get { sheets[activeIndex].chart }
        set { sheets[activeIndex].chart = newValue }
    }

    /// Replaces the chart on the tab `id`, for edits that reach a tab other
    /// than the one in front (the assistant's, which can span several).
    mutating func setChart(_ chart: ChartModel, forSheet id: UUID) {
        guard let index = sheets.firstIndex(where: { $0.id == id }) else { return }
        sheets[index].chart = chart
    }

    func sheet(withID id: UUID) -> ChartSheet? {
        sheets.first { $0.id == id }
    }

    /// "Chart N" for the lowest N no tab is already called, so adding a
    /// tab after deleting "Chart 2" fills the gap rather than skipping to
    /// a number nobody can see the reason for.
    func nextSheetName(base: String = ChartProject.defaultSheetBaseName) -> String {
        let taken = Set(sheets.map(\.name))
        var number = 1
        while taken.contains("\(base) \(number)") { number += 1 }
        return "\(base) \(number)"
    }

    /// The name for a copy of `name`: "Plan copy", then "Plan copy 2", and
    /// so on, as Keynote and Numbers name duplicated slides and sheets.
    func copyName(for name: String) -> String {
        let taken = Set(sheets.map(\.name))
        let base = "\(name) copy"
        guard taken.contains(base) else { return base }
        var number = 2
        while taken.contains("\(base) \(number)") { number += 1 }
        return "\(base) \(number)"
    }

    /// Inserts a new, empty chart immediately after the active tab and
    /// makes it active. The new chart starts on the same day as the one
    /// it was added beside, since tabs in one project are usually views of
    /// the same stretch of time, and a fresh chart starting on this
    /// week's Monday would put the two out of step for no reason.
    @discardableResult
    mutating func addSheet() -> UUID {
        let neighbour = activeChart
        var chart = ChartModel(projectStart: neighbour.projectStart, projectEnd: neighbour.projectEnd)
        chart.theme = neighbour.theme
        let sheet = ChartSheet(name: nextSheetName(), chart: chart)
        sheets.insert(sheet, at: activeIndex + 1)
        activeSheetID = sheet.id
        return sheet.id
    }

    /// Inserts a copy of the tab `id` immediately after it and makes the
    /// copy active. The copy's chart is an exact duplicate: its items keep
    /// their ids, which is safe because ids only have to be unique within
    /// the one chart every reference to them (dependencies, parents,
    /// anchors, allocations) lives in. They stand for nothing elsewhere,
    /// though: see `GanttItem.disconnect()`.
    @discardableResult
    mutating func duplicateSheet(id: UUID) -> UUID? {
        guard let index = sheets.firstIndex(where: { $0.id == id }) else { return nil }
        var copy = sheets[index]
        copy.id = UUID()
        copy.name = copyName(for: copy.name)
        for item in copy.chart.items.indices {
            copy.chart.items[item].disconnect()
        }
        sheets.insert(copy, at: index + 1)
        activeSheetID = copy.id
        return copy.id
    }

    /// Removes the tab `id`, unless it's the only one. If it was active,
    /// the tab that slides into its place takes over (or the one before
    /// it, when the last tab was removed) — the neighbour the eye is
    /// already on, as closing a browser tab does.
    @discardableResult
    mutating func removeSheet(id: UUID) -> Bool {
        guard sheets.count > 1, let index = sheets.firstIndex(where: { $0.id == id }) else { return false }
        sheets.remove(at: index)
        if activeSheetID == id {
            activeSheetID = sheets[min(index, sheets.count - 1)].id
        }
        return true
    }

    /// Renames the tab `id`. Blank names are refused rather than stored,
    /// since a tab with no label has nothing to click on.
    @discardableResult
    mutating func renameSheet(id: UUID, to name: String) -> Bool {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, let index = sheets.firstIndex(where: { $0.id == id }),
              sheets[index].name != trimmed else { return false }
        sheets[index].name = trimmed
        return true
    }

    /// Moves the tab `id` so it lands at `destination` in the final order
    /// (clamped to the ends).
    @discardableResult
    mutating func moveSheet(id: UUID, to destination: Int) -> Bool {
        guard let index = sheets.firstIndex(where: { $0.id == id }) else { return false }
        let target = max(0, min(destination, sheets.count - 1))
        guard target != index else { return false }
        let sheet = sheets.remove(at: index)
        sheets.insert(sheet, at: target)
        return true
    }
}

nonisolated extension ChartProject {
    /// `self` with every tab whose chart differs from `previous` settled
    /// (`ChartModel.settleDerivedFields()`), as an edit to the tab in
    /// front is. How an assistant batch or a gantlett-mcp edit, which can
    /// reach several tabs at once, lands.
    /// Every tab's colours worked out again against today, as at midnight
    /// for a chart left open; nil when nothing changed colour.
    func recolouredForToday() -> ChartProject? {
        var project = self
        for index in project.sheets.indices {
            project.sheets[index].chart.resolveThemeColors()
        }
        return project == self ? nil : project
    }

    func settlingChangedSheets(since previous: ChartProject) -> ChartProject {
        var project = self
        for sheet in sheets where sheet.chart != previous.sheet(withID: sheet.id)?.chart {
            var settled = sheet.chart
            settled.settleDerivedFields()
            if let was = previous.sheet(withID: sheet.id)?.chart { settled.keepInView(since: was) }
            project.setChart(settled, forSheet: sheet.id)
        }
        project.settleDismissed(since: previous)
        return project
    }
}
