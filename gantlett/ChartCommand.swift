import Foundation

/// The whole-chart commands that aren't a single object's edit:
/// levelling, baselining, importing a plan, and layout tidying. Each is spelled once
/// here, so the menu bar, the toolbar, a canvas context menu, and the
/// assistant (via `ChartOperation`) all mean exactly the same thing by
/// "level these" or "set the baseline", including what the command
/// turns on as a side effect and what its undo step is called. Any
/// future caller (an App Intent, say) goes through the same door.
///
/// A command is pure: it takes a chart and hands back a new one, leaving
/// the caller to commit the result as one undoable step under
/// `ChartCommandResult.actionName`.
nonisolated enum ChartCommand: Equatable, Sendable {
    /// Repacks the allocated tasks in `scope` (the whole chart when nil)
    /// against their resources' availability. See
    /// `ChartModel.levelResources(scope:)`.
    case levelResources(scope: Set<UUID>?)
    /// Records the current span of every schedule item in `scope` (the
    /// whole chart when nil) as its baseline, and shows the baseline so
    /// the user sees what they just did.
    case setBaseline(scope: Set<UUID>?)
    /// Forgets the baseline for `scope` (the whole chart when nil).
    case clearBaseline(scope: Set<UUID>?)
    /// Records the current plan as a further baseline, keeping the others,
    /// and compares against it (see `ChartModel.addBaseline(named:for:at:)`).
    case addBaseline(name: String?, scope: Set<UUID>?)
    /// Compares against another of the chart's baselines, and shows it.
    case compareBaseline(UUID)
    case renameBaseline(UUID, to: String)
    /// Forgets one of the chart's baselines whole.
    case deleteBaseline(UUID)
    /// Replaces the chart with an imported plan, keeping the view
    /// settings neither interchange format carries (see
    /// `ChartInterchange.adopting(_:viewSettingsFrom:)`).
    case importChart(ChartModel)
    /// Spaces the items evenly between the outermost two, by start date
    /// (see `ChartModel.distributeHorizontally(ids:)`). Needs three or more.
    case distributeHorizontally(Set<UUID>)
    /// Spaces the items evenly between the outermost two, by row (see
    /// `ChartModel.distributeVertically(ids:)`). Needs three or more.
    case distributeVertically(Set<UUID>)
    /// The waterfall (see `ChartModel.sortRowsByStart()`).
    case sortRowsByStart
    /// Closes up every row nothing sits on (see `ChartModel.removeEmptyRows()`).
    case removeEmptyRows
    /// Puts the items into the nearest summary above them (see
    /// `ChartModel.indent(ids:)`).
    case indent(Set<UUID>)
    /// Takes the items out of their summary (see `ChartModel.outdent(ids:)`).
    case outdent(Set<UUID>)
    /// Collapses or expands the summaries (see `Folding`).
    case setCollapsed(Bool, Set<UUID>)
    /// Collapses or expands every summary, at every level.
    case setAllCollapsed(Bool)
    /// Shows the chart down to an outline level (see
    /// `ChartModel.setOutlineLevel(_:)`).
    case showOutlineLevel(Int)
    /// Makes each occurrence of the repeating items an object of its own
    /// (see `ChartModel.separateOccurrences(of:numbered:)`).
    case separateOccurrences(Set<UUID>)
    /// Shows only what the filter matches, or everything when nil or asking
    /// for nothing (see `ChartFilter`).
    case setFilter(ChartFilter?)
    /// Brings hidden items into view (see `ChartModel.reveal(_:)`).
    case reveal(Set<UUID>)
    /// Adds a swimlane (see `ChartModel.addSwimlane(round:beneath:)`).
    case addSwimlane(round: Set<UUID>, beneath: UUID?)
    /// A swimlane round each outermost summary (see
    /// `ChartModel.makeSwimlanesFromPhases()`).
    case swimlanesFromPhases
    /// Puts a swimlane, contents and all, at a place among them.
    case moveSwimlane(UUID, to: Int)
    /// Makes a swimlane so many rows tall.
    case resizeSwimlane(UUID, rows: Int)
    /// Takes a swimlane away, leaving what's in it.
    case deleteSwimlane(UUID)

    /// Runs the command against `chart`. Returns nil, leaving `chart`
    /// untouched, when the command had nothing to do, so a caller never
    /// records an undo step that changes nothing.
    func run(on chart: ChartModel) -> ChartCommandResult? {
        var updated = chart
        var result = ChartCommandResult(chart: chart, actionName: actionName)
        switch self {
        case .levelResources(let scope):
            let outcome = updated.levelResources(scope: scope)
            guard outcome.didMoveAnything else { return nil }
            result.leveling = outcome
        case .setBaseline(let scope):
            updated.setBaseline(for: scope)
            updated.showsBaseline = true
        case .clearBaseline(let scope):
            updated.clearBaseline(for: scope)
        case .addBaseline(let name, let scope):
            updated.addBaseline(named: name, for: scope)
            guard updated != chart else { return nil }
            updated.showsBaseline = true
        case .compareBaseline(let id):
            guard updated.allBaselines.contains(where: { $0.id == id }) else { return nil }
            updated.compareBaseline(id)
            updated.showsBaseline = true
        case .renameBaseline(let id, let name):
            updated.renameBaseline(id, to: name)
        case .deleteBaseline(let id):
            updated.removeBaseline(id)
        case .importChart(let imported):
            updated = ChartInterchange.adopting(imported, viewSettingsFrom: chart)
        case .distributeHorizontally(let ids):
            updated.distributeHorizontally(ids: ids)
        case .distributeVertically(let ids):
            updated.distributeVertically(ids: ids)
        case .sortRowsByStart:
            updated.sortRowsByStart()
        case .removeEmptyRows:
            updated.removeEmptyRows()
        case .indent(let ids):
            updated.indent(ids: ids)
        case .outdent(let ids):
            updated.outdent(ids: ids)
        case .setCollapsed(let collapsed, let ids):
            updated.setCollapsed(collapsed, summaries: ids)
        case .setAllCollapsed(let collapsed):
            updated.setCollapsed(collapsed, summaries: updated.collapsibleSummaryIDs)
        case .showOutlineLevel(let level):
            updated.setOutlineLevel(level)
        case .separateOccurrences(let ids):
            updated.separateOccurrences(of: ids)
        case .setFilter(let filter):
            guard var filter, !filter.isEmpty else {
                updated.filter = nil
                break
            }
            // New choices start afresh.
            if let was = chart.filter, filter.asksTheSame(as: was) { return nil }
            filter.also = []
            updated.filter = filter
        case .reveal(let ids):
            updated.reveal(ids)
        case .addSwimlane(let ids, let lane):
            updated.addSwimlane(round: ids, beneath: lane)
        case .swimlanesFromPhases:
            updated.makeSwimlanesFromPhases()
        case .moveSwimlane(let id, let place):
            updated.moveSwimlane(id, to: place)
        case .resizeSwimlane(let id, let rows):
            updated.resizeSwimlane(id, toRows: rows)
        case .deleteSwimlane(let id):
            updated.removeSwimlane(id)
        }
        guard updated != chart else { return nil }
        result.chart = updated
        return result
    }

    /// The undo step's name. A scoped command says so, matching the menu
    /// bar's own pair of commands (Level Resources / Level Selected
    /// Tasks, Set Baseline / Set Baseline for Selection).
    var actionName: String {
        switch self {
        case .levelResources(let scope): scope == nil ? "Level Resources" : "Level Selected Tasks"
        case .setBaseline(let scope): scope == nil ? "Set Baseline" : "Set Baseline for Selection"
        case .clearBaseline(let scope): scope == nil ? "Clear Baseline" : "Clear Baseline for Selection"
        case .addBaseline: "Add Baseline"
        case .compareBaseline: "Compare Baseline"
        case .renameBaseline: "Rename Baseline"
        case .deleteBaseline: "Delete Baseline"
        case .importChart: "Import"
        case .distributeHorizontally: "Distribute Horizontally"
        case .distributeVertically: "Distribute Vertically"
        case .sortRowsByStart: "Sort Rows by Start Date"
        case .removeEmptyRows: "Remove Empty Rows"
        case .indent: "Indent"
        case .outdent: "Outdent"
        case .setCollapsed(let collapsed, _): collapsed ? "Collapse" : "Expand"
        case .setAllCollapsed(let collapsed): collapsed ? "Collapse All" : "Expand All"
        case .showOutlineLevel(let level): "Show Level \(level)"
        case .separateOccurrences: "Separate Occurrences"
        case .setFilter(let filter): filter?.isEmpty ?? true ? "Turn Off Filter" : "Filter"
        case .reveal: "Show Item"
        case .addSwimlane: "Add Swimlane"
        case .swimlanesFromPhases: "Add Swimlanes from Phases"
        case .moveSwimlane: "Move Swimlane"
        case .resizeSwimlane: "Resize Swimlane"
        case .deleteSwimlane: "Delete Swimlane"
        }
    }
}

/// What a command produced: the chart to commit, the name of the undo
/// step to commit it under, and, for levelling, what the pass did.
nonisolated struct ChartCommandResult: Sendable {
    var chart: ChartModel
    var actionName: String
    var leveling: ResourceLevelingOutcome?
}
