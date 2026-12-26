import Foundation
import CoreGraphics

/// A summary task as a container: the rows it holds, the region that shows
/// them, and what a drag into or out of that region does. See "Grouping" in
/// docs/spec/ui-style.md. The Linux port's `render/Grouping` is the same
/// thing.
///
/// The one difference is that on the Mac a summary always sits on the row
/// above its topmost child (`ChartModel.enforceSummaryRowOrdering`), so a
/// child put on its summary's own bar goes back beneath it.
nonisolated enum Grouping {
    /// What a drag does to its object's place in the outline.
    struct Drop: Equatable {
        /// The summary it was in, if any.
        var from: UUID?
        /// The summary it goes into, or nil for none.
        var to: UUID?
        var changes: Bool { from != to }
    }

    /// The rows a summary holds: its own, its descendants', and any empty
    /// ones between them. A row only an outsider sits on isn't the group's,
    /// even among its children. For a `landing`, also the row below the
    /// last, when nothing else is on it, so something can be put at the end,
    /// unless that's in another swimlane
    /// (not for a collapsed one, whose last row can't be seen: only its bar
    /// takes a drop).
    static func rows(of summaryID: UUID, in chart: ChartModel, landing: Bool = false) -> Set<Int> {
        guard let summary = chart.item(withID: summaryID) else { return [] }
        let inside = chart.descendantIDs(of: summaryID)
        var own: Set<Int> = [summary.row], others: Set<Int> = []
        for item in chart.items {
            if inside.contains(item.id) {
                own.insert(item.row)
            } else if item.id != summaryID, item.kind.canNestInSummary {
                others.insert(item.row)
            }
        }
        let foot = own.max()!
        let hasRoom = landing && !summary.isCollapsed && chart.swimlanes.at(row: foot)?.id == chart.swimlanes.at(row: foot + 1)?.id
        let first = own.min()!, last = foot + (hasRoom ? 1 : 0)
        return own.union((first...last).filter { !others.contains($0) })
    }

    /// The days from a summary's first to its last, with everything in it.
    private static func span(of summary: GanttItem, in chart: ChartModel) -> ClosedRange<Double> {
        let inside = chart.descendantIDs(of: summary.id)
        let held = chart.items.filter { inside.contains($0.id) } + [summary]
        let start = held.map(\.startDay).min()!
        return start...max(start, held.map { chart.seriesEnd(of: $0) }.max()!)
    }

    /// Where `id`, which `base` may not hold yet (a palette drop), goes by
    /// landing where it is in `landed`. It joins the innermost group whose
    /// rows it lands on, whenever in time that is (phases follow one
    /// another, so a task from another is usually off to one side), and
    /// leaves its own by landing clear of that group's rows. A move only in
    /// time changes nothing, and nor does dragging a summary. `dragged` is
    /// everything in hand, which can't be joined.
    static func drop(of id: UUID, from base: ChartModel, landed: ChartModel, dragged: Set<UUID>) -> Drop {
        let was = base.item(withID: id)
        guard let now = landed.item(withID: id), now.kind != .summary, now.kind.canNestInSummary,
              landed.ancestorIDs(of: id).isDisjoint(with: dragged) // else its own summary is coming along
        else { return Drop() }
        let unchanged = Drop(from: was?.parentID, to: was?.parentID)
        if let was, was.row == now.row { return unchanged }

        // Within its own group's rows, only a group nested inside that one
        // can take it.
        let parent = was?.parentID
        let staysIn = parent.map { rows(of: $0, in: base, landing: true).contains(now.row) } ?? false
        let axis = DayAxis(dayWidth: 1, hidesWeekends: base.page.hidesWeekends,
                           firstWeekday: DayAxis.weekdayIndex(of: base.projectStart))
        let folding = Folding(base)
        var best: (id: UUID, depth: Int, gap: Double)?
        for summary in base.items where summary.kind == .summary {
            let ancestors = base.ancestorIDs(of: summary.id)
            guard !folding.isHidden(summary.id), !dragged.contains(summary.id), ancestors.isDisjoint(with: dragged),
                  !staysIn || ancestors.contains(parent!),
                  rows(of: summary.id, in: base, landing: true).contains(now.row) else { continue }
            // The innermost, and of groups side by side on the row the
            // nearest in time.
            let across = span(of: summary, in: base)
            let gap = max(0, axis.column(now.startDay) - axis.column(across.upperBound),
                          axis.column(across.lowerBound) - axis.column(now.endDay))
            if best.map({ ancestors.count > $0.depth || (ancestors.count == $0.depth && gap < $0.gap) }) ?? true {
                best = (summary.id, ancestors.count, gap)
            }
        }
        if best == nil, staysIn { return unchanged }
        return Drop(from: parent, to: best?.id)
    }

    /// Follows its anchor rather than its own row.
    private static func isAnchored(_ item: GanttItem, in chart: ChartModel) -> Bool {
        item.anchorItemID.map { chart.item(withID: $0) != nil } ?? false
    }

    /// Puts `ids`, already where they were dropped, into `summaryID`.
    /// Landing on a row that's taken opens a gap for them there, and landing
    /// on the summary's own bar puts them just beneath it.
    static func join(_ ids: [UUID], to summaryID: UUID, in chart: inout ChartModel) {
        guard let summary = chart.item(withID: summaryID) else { return }
        let joining = Set(ids.filter { chart.item(withID: $0) != nil && !chart.wouldCreateParentCycle(child: $0, parent: summaryID) })
        for id in joining { chart.setParent(summaryID, for: id) }
        var wanted = Set(chart.items.filter { joining.contains($0.id) }.map(\.row))
        guard var top = wanted.min(), var bottom = wanted.max() else { return }
        var owner = top
        if wanted.contains(summary.row) {
            owner = summary.row
            let down = summary.row + 1 - top
            for index in chart.items.indices where joining.contains(chart.items[index].id) { chart.items[index].row += down }
            wanted = Set(wanted.map { $0 + down })
            top += down
            bottom += down
        }
        guard chart.items.contains(where: { !joining.contains($0.id) && $0.kind.canNestInSummary && wanted.contains($0.row) })
        else { return }
        let before = chart
        for index in chart.items.indices {
            let item = chart.items[index]
            if !joining.contains(item.id), item.row >= top, item.kind != .timeBar, !isAnchored(item, in: before) {
                chart.items[index].row += bottom - top + 1
            }
        }
        chart.swimlanes.openRows(bottom - top + 1, at: top, for: owner)
    }

    /// Applies a drag of `selection` led by `primary`: where the primary
    /// goes, the rest go with it, and when it only leaves its group, each of
    /// the others leaves if it's clear of its own too.
    static func land(_ primary: UUID, selection: Set<UUID>, from base: ChartModel, in landed: inout ChartModel) -> Drop {
        let result = drop(of: primary, from: base, landed: landed, dragged: selection)
        let movable = landed.items.filter {
            selection.contains($0.id) && $0.kind != .summary && $0.kind.canNestInSummary
                && landed.ancestorIDs(of: $0.id).isDisjoint(with: selection)
        }
        if result.changes, let target = result.to {
            join(movable.filter { $0.parentID != target }.map(\.id), to: target, in: &landed)
        } else if result.changes {
            let leaving = movable.filter {
                let own = drop(of: $0.id, from: base, landed: landed, dragged: selection)
                return own.changes && own.to == nil
            }
            for item in leaving { landed.setParent(nil, for: item.id) }
        }
        // One left on its own summary's bar goes beneath it, rather than
        // pushing the bar up onto the row above.
        let onBar = landed.items.filter { item in
            guard movable.contains(where: { $0.id == item.id }), let parent = item.parentID.flatMap({ landed.item(withID: $0) }),
                  parent.row == item.row else { return false }
            return base.item(withID: item.id)?.row != item.row
        }
        for (parent, _) in Dictionary(grouping: onBar, by: { $0.parentID! }).sorted(by: { $0.value[0].row < $1.value[0].row }) {
            join(movable.filter { landed.item(withID: $0.id)?.parentID == parent }.map(\.id), to: parent, in: &landed)
        }
        return result
    }

    /// The chart with a drag or nudge of `dragged`, led by `primary`,
    /// applied. They and everything in them go `columns` in time and `lanes`
    /// down the page, and what's linked to them follows in time only. Lanes are rows as seen, so
    /// what's moved passes over folded rows rather than into them, and a
    /// collapsed summary takes its folded rows along, opening room for them
    /// where it lands. When it `lands`, being put in or out of a group
    /// changes what's in it (see `land`).
    ///
    /// The canvas draws this while a drag is live and commits it when it
    /// ends, so what's shown is what lands.
    static func moved(_ base: ChartModel, _ dragged: Set<UUID>, primary: UUID,
                      columns: Int, lanes: Int, lands: Bool) -> (chart: ChartModel, drop: Drop) {
        // In a filtered chart the rows seen side by side aren't neighbours,
        // so nothing leaves its own.
        let lanes = base.isFiltered ? 0 : lanes
        let leads = dragged.reduce(into: dragged) { $0.formUnion(base.descendantIDs(of: $1)) }
        var chart = base
        shift(&chart, leads.union(base.connectedItemIDs(to: leads)), columns: columns)
        let folding = Folding(base)
        guard !folding.isEmpty, lanes != 0 else {
            shift(&chart, leads, rows: lanes)
            let drop = lands ? land(primary, selection: dragged, from: base, in: &chart) : Drop()
            return (settled(chart), drop)
        }

        // The collapsed summaries being moved, and the rows each keeps
        // folded under it: what it hides, and which of its rows each is on.
        struct Fold {
            var summary: UUID
            var place: [UUID: Int]
            var count: Int
        }
        var folds: [Fold] = []
        var lifted: Set<Int> = []
        var inFolds: Set<UUID> = []
        for id in leads where !folding.isHidden(id) && folding.hiddenIn.values.contains(id) {
            let held = base.items.filter { folding.hiddenIn[$0.id] == id && !isAnchored($0, in: base) }
            var own = Set(held.map(\.row))
            guard let first = own.min(), let last = own.max() else { continue }
            own.formUnion((first...last).filter(folding.isFolded))
            let rows = own.sorted()
            folds.append(Fold(summary: id,
                              place: Dictionary(uniqueKeysWithValues: held.map { ($0.id, rows.firstIndex(of: $0.row)!) }),
                              count: rows.count))
            inFolds.formUnion(held.map(\.id))
            lifted.formUnion(rows.filter(folding.isFolded))
        }

        // Lift those rows out, leaving what was on them with their summary.
        // The page looks the same: they had no height.
        for index in chart.items.indices {
            let item = chart.items[index]
            if !inFolds.contains(item.id), !isAnchored(item, in: base) {
                chart.items[index].row -= lifted.count { $0 < item.row }
            }
        }
        chart.swimlanes.closeRows(lifted)
        for fold in folds {
            let row = chart.item(withID: fold.summary)!.row
            for index in chart.items.indices where fold.place[chart.items[index].id] != nil { chart.items[index].row = row }
        }

        let before = chart
        let still = Folding(before)
        let from = before.item(withID: primary)?.row ?? 0
        let to = still.row(ofLane: max(0, still.lane(ofRow: from) + lanes))
        shift(&chart, leads.union(inFolds), rows: to - from)
        let drop = lands ? land(primary, selection: dragged, from: before, in: &chart) : Drop()

        // And put them back under it where it's landed, lowest first so none
        // disturbs another.
        for fold in folds.sorted(by: { chart.item(withID: $0.summary)!.row > chart.item(withID: $1.summary)!.row }) {
            let bar = chart.item(withID: fold.summary)!.row
            for index in chart.items.indices {
                let item = chart.items[index]
                if let place = fold.place[item.id] {
                    chart.items[index].row = bar + 1 + place
                } else if item.row > bar, item.kind != .timeBar, !isAnchored(item, in: base) {
                    chart.items[index].row += fold.count
                }
            }
            chart.swimlanes.openRows(fold.count, at: bar + 1, for: bar)
        }
        return (settled(chart), drop)
    }

    /// Summaries over what moved, their bars spanning it from the row above,
    /// as committing the move leaves them.
    private static func settled(_ chart: ChartModel) -> ChartModel {
        var chart = chart
        chart.restoreEmptySwimlanes()
        chart.openEmptySummaries()
        chart.recomputeSummarySpans()
        chart.enforceSummaryRowOrdering()
        return chart
    }

    /// Steps `ids` along the day axis by columns, which with weekends hidden
    /// are working days. A separator spans every day, so it keeps its own.
    private static func shift(_ chart: inout ChartModel, _ ids: Set<UUID>, columns: Int) {
        guard columns != 0 else { return }
        let axis = DayAxis(dayWidth: 1, hidesWeekends: chart.page.hidesWeekends,
                           firstWeekday: DayAxis.weekdayIndex(of: chart.projectStart))
        for index in chart.items.indices where ids.contains(chart.items[index].id) && chart.items[index].kind != .separator {
            chart.items[index].startDay = axis.shifted(chart.items[index].startDay, byColumns: columns)
        }
    }

    /// Moves `ids` down by `rows`, together, no higher than the first row. A
    /// time bar crosses every row, so it keeps its own.
    private static func shift(_ chart: inout ChartModel, _ ids: Set<UUID>, rows: Int) {
        let movers = chart.items.indices.filter { ids.contains(chart.items[$0].id) && chart.items[$0].kind != .timeBar }
        guard let top = movers.map({ chart.items[$0].row }).min() else { return }
        let rows = max(rows, -top)
        for index in movers { chart.items[index].row += rows }
    }
}

extension Grouping {
    /// How far a group's region stands clear of what it holds, and the room
    /// above its bar for the summary's name.
    private static let regionPadding: CGFloat = 8
    private static let labelRoom: CGFloat = 10

    /// The region on the page: one rectangle for each run of the group's
    /// rows.
    static func region(of summaryID: UUID, in chart: ChartModel, metrics: ChartMetrics) -> [CGRect] {
        guard let summary = chart.item(withID: summaryID) else { return [] }
        let inside = chart.descendantIDs(of: summaryID)
        let across = chart.items.filter { inside.contains($0.id) }
            .reduce(metrics.rect(for: summary)) { $0.union(metrics.rect(for: $1)) }
        var runs: [ClosedRange<Int>] = []
        for row in rows(of: summaryID, in: chart).sorted() {
            if let last = runs.last, last.upperBound + 1 == row {
                runs[runs.count - 1] = last.lowerBound...row
            } else {
                runs.append(row...row)
            }
        }
        return runs.filter { metrics.yForRow($0.upperBound + 1) > metrics.yForRow($0.lowerBound) }.map { run in
            let top = metrics.yForRow(run.lowerBound) - (run.contains(summary.row) ? labelRoom : 0)
            return CGRect(x: across.minX - regionPadding, y: top, width: across.width + regionPadding * 2,
                          height: metrics.yForRow(run.upperBound + 1) - top)
        }
    }
}

// MARK: - Indent and outdent

nonisolated extension ChartModel {
    /// The schedule items among `ids` with none of their summaries selected
    /// too, top row first: what an indent or outdent moves, the rest coming
    /// along inside them.
    func outlineRoots(of ids: Set<UUID>) -> [GanttItem] {
        let parents = Dictionary(items.map { ($0.id, $0.parentID) }, uniquingKeysWith: { first, _ in first })
        return items.filter { item in
            guard ids.contains(item.id), item.kind.canNestInSummary else { return false }
            var seen: Set<UUID> = [item.id]
            var next = item.parentID
            while let id = next, seen.insert(id).inserted {
                if ids.contains(id), parents[id] != nil { return false }
                next = parents[id] ?? nil
            }
            return true
        }
            .sorted { $0.row < $1.row }
    }

    /// The nearest summary above `item` at its own level.
    private func indentTarget(for item: GanttItem, with ids: Set<UUID>) -> UUID? {
        items.filter {
            $0.kind == .summary && !ids.contains($0.id) && $0.parentID == item.parentID && $0.row < item.row
        }.max { $0.row < $1.row }?.id
    }

    /// Whether `ids` has two or more things to group, not counting what a
    /// summary among them already holds.
    func canGroupIntoSummary(ids: Set<UUID>) -> Bool { ids.count > 1 && outlineRoots(of: ids).count > 1 }

    func canIndent(ids: Set<UUID>) -> Bool {
        outlineRoots(of: ids).contains { indentTarget(for: $0, with: ids) != nil }
    }

    func canOutdent(ids: Set<UUID>) -> Bool {
        outlineRoots(of: ids).contains { $0.parentID.map { item(withID: $0) != nil } ?? false }
    }

    /// Puts each of `ids` into the nearest summary above it at its own
    /// level, staying on its row. An empty summary with other work between
    /// takes them just beneath it instead, since its bar would otherwise
    /// come down onto that work. Returns the summaries joined.
    @discardableResult
    mutating func indent(ids: Set<UUID>) -> Set<UUID> {
        var joining: [UUID: [UUID]] = [:]
        for item in outlineRoots(of: ids) {
            if let target = indentTarget(for: item, with: ids) { joining[target, default: []].append(item.id) }
        }
        for (target, members) in joining {
            let wasEmpty = children(of: target).isEmpty
            for id in members { setParent(target, for: id) }
            guard wasEmpty, let bar = item(withID: target)?.row,
                  let top = items.filter({ members.contains($0.id) }).map(\.row).min(),
                  items.contains(where: { $0.kind.canNestInSummary && $0.id != target && $0.row > bar && $0.row < top })
            else { continue }
            let carried = members.reduce(into: Set(members)) { $0.formUnion(descendantIDs(of: $1)) }
            placeBelow(row: bar, carried)
        }
        return Set(joining.keys)
    }

    /// Takes each of `ids` out of its summary, into the one that's in, if
    /// any. One among the summary's remaining rows moves to just below them,
    /// a summary with everything in it, and the rows it leaves close up, so
    /// what's below the group stays where it was.
    mutating func outdent(ids: Set<UUID>) {
        let roots = outlineRoots(of: ids)
        var summaries: [UUID] = []
        for root in roots {
            if let parent = root.parentID, item(withID: parent) != nil, !summaries.contains(parent) { summaries.append(parent) }
        }
        for summary in summaries {
            let leaving = roots.map(\.id).filter { item(withID: $0)?.parentID == summary }
            let outer = item(withID: summary)?.parentID
            for id in leaving { setParent(outer, for: id) }
            let remaining = descendantIDs(of: summary)
            guard let last = items.filter({ remaining.contains($0.id) }).map(\.row).max() else { continue }
            let movers = leaving.filter { item(withID: $0)!.row <= last }
                .reduce(into: Set<UUID>()) { $0.formUnion(descendantIDs(of: $1).union([$1])) }
            if !movers.isEmpty { placeBelow(row: last, movers) }
        }
    }

    /// Moves `ids` to the rows just below `row`, closed up in their order,
    /// opening room for them there and closing up the rows they left. A note
    /// glued to something follows it, so its own row doesn't count.
    private mutating func placeBelow(row last: Int, _ ids: Set<UUID>) {
        let known = Set(items.map(\.id))
        func isPlaced(_ item: GanttItem) -> Bool {
            item.kind != .timeBar && !(item.anchorItemID.map(known.contains) ?? false)
        }
        let from = Set(items.filter { ids.contains($0.id) }.map(\.row)).sorted()
        for index in items.indices {
            if ids.contains(items[index].id) {
                items[index].row = last + 1 + from.firstIndex(of: items[index].row)!
            } else if items[index].row > last, isPlaced(items[index]) {
                items[index].row += from.count
            }
        }
        swimlanes.openRows(from.count, at: last + 1, for: last)
        // Where the rows they left are now: below `last`, further down.
        for left in from.map({ $0 > last ? $0 + from.count : $0 }).reversed()
        where !items.contains(where: { isPlaced($0) && Self.coveredRows(of: $0).contains(left) })
            && swimlanes.at(row: left)?.rows != 1 {
            for index in items.indices where items[index].row > left && isPlaced(items[index]) { items[index].row -= 1 }
            swimlanes.closeRows([left])
        }
    }
}
