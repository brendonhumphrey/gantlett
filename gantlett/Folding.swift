import Foundation

/// Collapsed summaries fold the row axis, as hidden weekends fold the day
/// axis: what they hold isn't drawn and its rows take no height, but
/// nothing's row changes, so expanding one puts everything back exactly.
/// See "Collapsing" in docs/spec/ui-style.md. The Linux port's
/// `model/Folding` is the same thing.
///
/// A filter (see `ChartFilter`) hides what doesn't match it in the same way,
/// and while one is on nothing is collapsed.
///
/// A "lane" is a row as seen: row numbers with the folded ones left out.
nonisolated struct Folding: Equatable, Sendable {
    /// Each hidden object, and the collapsed summary standing for it: the
    /// outermost, which is the one that can be seen.
    private(set) var hiddenIn: [UUID: UUID] = [:]
    /// What a filter hides, which nothing stands for.
    private(set) var filteredOut: Set<UUID> = []
    /// The row of each summary standing for something.
    private var summaryRow: [UUID: Int] = [:]
    /// The rows that take no height, in order: those holding only hidden
    /// objects, and the empty ones among them. A row with anything else on
    /// it stays.
    private(set) var rows: [Int] = []
    /// Links into a collapsed summary that join the same two objects as
    /// seen, drawn as one: the link that stands for each lot, with the
    /// others.
    private(set) var mergedInto: [UUID: [UUID]] = [:]
    /// Every link another one stands for.
    private(set) var merged: Set<UUID> = []

    /// Nothing folded.
    init() {}

    init(_ chart: ChartModel) {
        if chart.isFiltered, let filter = chart.filter {
            hideAllBut(chart.shown(by: filter), keeping: filter.also, in: chart)
            return
        }
        guard chart.items.contains(where: { $0.kind == .summary && $0.isCollapsed }) else { return }
        let index = Dictionary(chart.items.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        func anchor(of item: GanttItem) -> GanttItem? { item.anchorItemID.flatMap { index[$0] } }

        // What each collapsed summary holds, and from which row to which.
        var extents: [UUID: ClosedRange<Int>] = [:]
        for item in chart.items {
            var outermost: GanttItem?
            var seen: Set<UUID> = [item.id]
            var next = item.parentID
            while let id = next, seen.insert(id).inserted, let parent = index[id] {
                if parent.kind == .summary, parent.isCollapsed { outermost = parent }
                next = parent.parentID
            }
            guard let summary = outermost else { continue }
            hiddenIn[item.id] = summary.id
            summaryRow[summary.id] = summary.row
            let extent = extents[summary.id] ?? summary.row...summary.row
            extents[summary.id] = min(extent.lowerBound, item.row)...max(extent.upperBound, item.row)
        }
        guard !hiddenIn.isEmpty else { return }

        // A note glued to something hidden goes with it.
        for item in chart.items {
            if let anchor = anchor(of: item), let summary = hiddenIn[anchor.id] { hiddenIn[item.id] = summary }
        }
        // So does a loose note among its rows and within its dates, which
        // would otherwise be left pointing at nothing. One off to the side
        // stays, as does one by something still in view.
        let scheduled = Set(chart.items.filter { $0.kind.canNestInSummary && hiddenIn[$0.id] == nil }.map(\.row))
        let summaries = extents.compactMap { id, extent in index[id].map { (summary: $0, extent: extent) } }
            .sorted { $0.summary.row < $1.summary.row }
        for item in chart.items where item.kind.isNote && anchor(of: item) == nil && !scheduled.contains(item.row) {
            if let over = summaries.first(where: {
                $0.extent.contains(item.row) && item.startDay >= $0.summary.startDay && item.startDay < $0.summary.endDay
            }) {
                hiddenIn[item.id] = over.summary.id
            }
        }

        // Rows something in view stands on. A glued note stands by its item,
        // wherever its own row says; a time bar crosses every row; and a box
        // is drawn round rows, not on one.
        let standing = Set(chart.items.filter {
            $0.kind != .timeBar && $0.kind != .box && hiddenIn[$0.id] == nil && anchor(of: $0) == nil
        }.map(\.row))
        var folded: [Int: UUID] = [:]
        for (summary, extent) in summaries {
            for row in extent where !standing.contains(row) { folded[row] = summary.id }
        }
        rows = folded.keys.sorted()
        // A box drawn wholly round folded rows would have no height, so it's
        // hidden too.
        for item in chart.items where item.kind == .box {
            if ChartModel.coveredRows(of: item).allSatisfy({ folded[$0] != nil }) { hiddenIn[item.id] = folded[item.row] }
        }

        // Several links between the same two objects as seen say one thing
        // between them. The one leaving last stands for the rest, being the
        // one most likely to hold the later object up.
        func leaves(_ link: Dependency) -> Double {
            guard let from = index[link.fromID] else { return -.infinity }
            return link.type.predecessorAnchor == .finish ? from.endDay : from.startDay
        }
        struct Ends: Hashable { var from: UUID, to: UUID }
        var between: [Ends: [Dependency]] = [:]
        for link in chart.dependencies where isHidden(link.fromID) || isHidden(link.toID) {
            let ends = Ends(from: shown(link.fromID), to: shown(link.toID))
            if ends.from != ends.to { between[ends, default: []].append(link) }
        }
        for links in between.values where links.count > 1 {
            // The first of any that leave together, as the port chooses.
            var lead = links[0]
            for link in links.dropFirst() where leaves(link) > leaves(lead) { lead = link }
            let others = links.map(\.id).filter { $0 != lead.id }
            mergedInto[lead.id] = others
            merged.formUnion(others)
        }
    }

    /// Everything but `shown` hidden, and the rows with none of it on them
    /// closed up.
    private mutating func hideAllBut(_ shown: Set<UUID>, keeping also: Set<UUID>, in chart: ChartModel) {
        let known = Set(chart.items.map(\.id))
        // As when collapsing: a glued note stands by its item, a time bar
        // crosses every row, and a box is drawn round rows, not on one.
        let placed = chart.items.filter {
            $0.kind != .timeBar && $0.kind != .box && !($0.anchorItemID.map(known.contains) ?? false)
        }
        var standing = Set(placed.filter { shown.contains($0.id) }.map(\.row))
        let boxes = chart.items.filter { $0.kind == .box }
        for box in boxes where also.contains(box.id) { standing.formUnion(ChartModel.coveredRows(of: box)) }
        filteredOut = Set(chart.items.filter { item in
            item.kind == .box ? standing.isDisjoint(with: ChartModel.coveredRows(of: item)) : !shown.contains(item.id)
        }.map(\.id))

        // A swimlane with nothing in it has nothing hidden, so it stays.
        let used = Set((placed + boxes).flatMap { Array(ChartModel.coveredRows(of: $0)) })
        let open = standing.union(chart.swimlanes.filter { lane in !used.contains(where: lane.contains) }.flatMap { Array($0.row..<$0.end) })
        let end = max((used.max() ?? -1) + 1, chart.swimlanes.last?.end ?? 0)
        rows = (0..<end).filter { !open.contains($0) }
    }

    var isEmpty: Bool { hiddenIn.isEmpty && filteredOut.isEmpty && rows.isEmpty }
    func isHidden(_ id: UUID) -> Bool { hiddenIn[id] != nil || filteredOut.contains(id) }
    /// The row an object is drawn on: a hidden one's is its summary's, where
    /// a link to it still meets the page.
    func row(of item: GanttItem) -> Int { hiddenIn[item.id].flatMap { summaryRow[$0] } ?? item.row }
    /// The object seen for this one: itself, or the collapsed summary it's
    /// hidden in.
    func shown(_ id: UUID) -> UUID { hiddenIn[id] ?? id }
    /// A link shows unless both its ends are seen as one object, or another
    /// link stands for it, or a filter hides either.
    func showsLink(_ link: Dependency) -> Bool {
        !filteredOut.contains(link.fromID) && !filteredOut.contains(link.toID) && shown(link.fromID) != shown(link.toID) && !merged.contains(link.id)
    }

    /// How many folded rows are above `row`.
    private func foldedRows(above row: Int) -> Int {
        var low = 0, high = rows.count
        while low < high {
            let middle = (low + high) / 2
            if rows[middle] < row { low = middle + 1 } else { high = middle }
        }
        return low
    }

    func isFolded(_ row: Int) -> Bool {
        let above = foldedRows(above: row)
        return above < rows.count && rows[above] == row
    }

    /// Where `row` is seen. Anywhere in a folded row is the boundary it
    /// folds into.
    func lane(ofRow row: Double) -> Double {
        guard !rows.isEmpty else { return row }
        let whole = row.rounded(.down)
        let above = Double(foldedRows(above: Int(whole)))
        return isFolded(Int(whole)) ? whole - above : row - above
    }

    func lane(ofRow row: Int) -> Int { row - foldedRows(above: row) }

    /// The row seen in `lane`, past any folded above it.
    func row(ofLane lane: Int) -> Int {
        var row = lane
        for folded in rows {
            if folded > row { break }
            row += 1
        }
        return row
    }
}

nonisolated extension PrimitiveKind {
    /// Notes: what a collapsing summary takes with it when they're among
    /// its rows.
    var isNote: Bool { self == .text || self == .callout || self == .textBox || self == .arrow }
}

// MARK: - Collapsing, and outline levels

nonisolated extension GanttItem {
    /// Whether a summary is collapsed, hiding what it holds.
    var isCollapsed: Bool {
        get { collapsed ?? false }
        set { collapsed = newValue ? true : nil }
    }
}

nonisolated extension ChartModel {
    /// Every summary holding something, at every level: the ones that can
    /// be collapsed.
    var collapsibleSummaryIDs: Set<UUID> {
        let parents = Set(items.compactMap(\.parentID))
        return Set(items.filter { $0.kind == .summary && parents.contains($0.id) }.map(\.id))
    }

    /// Collapses or expands `summaries`. An empty one never collapses.
    mutating func setCollapsed(_ collapsed: Bool, summaries: Set<UUID>) {
        let collapsible = collapsibleSummaryIDs
        for index in items.indices where items[index].kind == .summary && summaries.contains(items[index].id) {
            items[index].isCollapsed = collapsed && collapsible.contains(items[index].id)
        }
    }

    /// Opens any collapsed summary with nothing left in it, whose arrow
    /// would have gone with what it held.
    mutating func openEmptySummaries() {
        guard items.contains(where: { $0.isCollapsed }) else { return }
        let collapsible = collapsibleSummaryIDs
        for index in items.indices where items[index].isCollapsed && !collapsible.contains(items[index].id) {
            items[index].isCollapsed = false
        }
    }

    /// The summaries Collapse and Expand act on: those selected, or else
    /// the ones holding what's selected.
    func summariesToCollapse(for selection: Set<UUID>) -> Set<UUID> {
        let collapsible = collapsibleSummaryIDs
        let selected = selection.intersection(collapsible)
        if !selected.isEmpty { return selected }
        return Set(items.filter { selection.contains($0.id) }.compactMap(\.parentID)).intersection(collapsible)
    }

    /// A summary that holds something, with its depth (1 for one in no
    /// other) and whether a collapsed one round it hides it.
    private struct NestedSummary {
        var id: UUID
        var depth: Int
        var isCollapsed: Bool
        var isHidden: Bool
    }

    private var nestedSummaries: [NestedSummary] {
        let index = Dictionary(items.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        let collapsible = collapsibleSummaryIDs
        return items.filter { collapsible.contains($0.id) }.map { item in
            var nested = NestedSummary(id: item.id, depth: 1, isCollapsed: item.isCollapsed, isHidden: false)
            var seen: Set<UUID> = [item.id]
            var next = item.parentID
            while let id = next, seen.insert(id).inserted, let parent = index[id] {
                nested.depth += 1
                if parent.isCollapsed { nested.isHidden = true }
                next = parent.parentID
            }
            return nested
        }
    }

    /// How many outline levels the chart has. At level 1 only what's in no
    /// summary shows, at 2 what the outermost ones hold as well, and so on;
    /// the last shows everything.
    var outlineLevels: Int { (nestedSummaries.map(\.depth).max() ?? 0) + 1 }

    /// Opens every summary above `level` and closes the rest, those out of
    /// sight too, so opening one by hand then shows just the level beneath.
    mutating func setOutlineLevel(_ level: Int) {
        let depths = Dictionary(uniqueKeysWithValues: nestedSummaries.map { ($0.id, $0.depth) })
        for index in items.indices {
            if let depth = depths[items[index].id] { items[index].isCollapsed = depth >= level }
        }
    }

    /// The level the chart is seen at, or nil when summaries at one depth
    /// differ.
    var outlineLevel: Int? {
        let all = nestedSummaries
        // Everything open above the shallowest closed one in sight, and
        // nothing open from there on.
        guard let closed = all.filter({ $0.isCollapsed && !$0.isHidden }).map(\.depth).min() else { return outlineLevels }
        return all.allSatisfy { $0.isHidden || $0.isCollapsed == ($0.depth >= closed) } ? closed : nil
    }
}
