import Foundation

// Layout tidying: Distribute, Sort Rows by Start Date, and Remove Empty Rows
// (see docs/spec/ui-style.md). The port's `Ops::distribute`, `Ops::sortRowsByStart`,
// and `Ops::removeEmptyRows` apply the same rules.

nonisolated extension ChartModel {
    /// Spaces the start dates of the items `ids` evenly between the
    /// earliest and latest, which stay put, on whole days. Summaries are
    /// left out, their span being their children's, as are separators,
    /// which span the chart. Needs three or more.
    @discardableResult
    mutating func distributeHorizontally(ids: Set<UUID>) -> Bool {
        let subjects = items
            .filter { ids.contains($0.id) && $0.kind != .separator && $0.kind != .summary }
            .sorted { ($0.startDay, $0.row) < ($1.startDay, $1.row) }
        guard subjects.count >= 3, let first = subjects.first?.startDay, let last = subjects.last?.startDay else { return false }
        let before = items
        let step = (last - first) / Double(subjects.count - 1)
        for (index, subject) in subjects.enumerated().dropFirst().dropLast() {
            setStartDay((first + step * Double(index)).rounded(), for: subject.id)
        }
        return items != before
    }

    /// Spaces the rows of the items `ids` evenly between the topmost and
    /// bottommost, which stay put, keeping their order. Time bars, spanning
    /// every row, are left out. Needs three or more.
    @discardableResult
    mutating func distributeVertically(ids: Set<UUID>) -> Bool {
        let subjects = items
            .filter { ids.contains($0.id) && $0.kind != .timeBar }
            .sorted { ($0.row, $0.startDay) < ($1.row, $1.startDay) }
        guard subjects.count >= 3, let first = subjects.first?.row, let last = subjects.last?.row else { return false }
        let before = items
        let step = Double(last - first) / Double(subjects.count - 1)
        for (index, subject) in subjects.enumerated().dropFirst().dropLast() {
            setRow(first + Int((step * Double(index)).rounded()), for: subject.id)
        }
        return items != before
    }

    /// The waterfall: every level of the outline ordered by start (then
    /// finish, then its old row, then name), each summary directly above
    /// its own children, laid back into exactly the rows schedule items
    /// already used. A decoration moves with the schedule item it belongs
    /// to (its anchor, or else the one sharing its row nearest it in time),
    /// so a note stays beside its task; one on a row of its own stays put.
    /// Each swimlane is sorted by itself, as are the rows in none.
    @discardableResult
    mutating func sortRowsByStart() -> Bool {
        let schedule = items.filter { $0.kind.canShowOnTimeline }
        guard schedule.count > 1 else { return false }
        let scheduleIDs = Set(schedule.map(\.id))
        func sorted(_ level: [GanttItem]) -> [GanttItem] {
            level.sorted { ($0.startDay, $0.endDay, $0.row, $0.name) < ($1.startDay, $1.endDay, $1.row, $1.name) }
        }
        var placed: [(row: Int, id: UUID)] = []
        for section in Dictionary(grouping: schedule, by: { swimlanes.at(row: $0.row)?.id }).values {
            let here = Set(section.map(\.id))
            var ordered: [UUID] = []
            var visited: Set<UUID> = []
            func visit(_ level: [GanttItem]) {
                for item in sorted(level) where visited.insert(item.id).inserted {
                    ordered.append(item.id)
                    if item.kind == .summary {
                        visit(section.filter { $0.parentID == item.id })
                    }
                }
            }
            visit(section.filter { $0.parentID.map { !here.contains($0) } ?? true })
            placed += zip(section.map(\.row).sorted(), ordered).map { ($0, $1) }
        }
        let before = items
        // Each decoration's schedule item, before anything moves.
        var mates: [(decoration: UUID, mate: UUID)] = []
        for decoration in items where !decoration.kind.canShowOnTimeline && decoration.kind != .timeBar {
            if let anchor = decoration.anchorItemID, scheduleIDs.contains(anchor) {
                mates.append((decoration.id, anchor))
            } else if let mate = schedule.filter({ $0.row == decoration.row })
                .min(by: { Self.distance(from: decoration.startDay, to: $0) < Self.distance(from: decoration.startDay, to: $1) }) {
                mates.append((decoration.id, mate.id))
            }
        }
        for (row, id) in placed {
            guard let index = items.firstIndex(where: { $0.id == id }) else { continue }
            items[index].row = row
        }
        for (decoration, mate) in mates {
            guard let index = items.firstIndex(where: { $0.id == decoration }),
                  let old = before.first(where: { $0.id == mate }), let new = item(withID: mate) else { continue }
            items[index].row += new.row - old.row
        }
        return items != before
    }

    /// How far a day is from an item's span, in days: nothing inside it.
    private static func distance(from day: Double, to item: GanttItem) -> Double {
        day < item.startDay ? item.startDay - day : max(0, day - item.endDay)
    }

    /// The rows an item covers: its own, for a tall text, callout, or
    /// text box the rows its height reaches into either side, and for a
    /// box the rows it spans down from its own.
    static func coveredRows(of item: GanttItem) -> ClosedRange<Int> {
        let factor: Double
        switch item.kind {
        case .text, .textBox: factor = 0.7
        case .callout: factor = 0.6
        case .box: return item.row...(item.row + max(1, Int(item.heightRows.rounded(.up))) - 1)
        default: return item.row...item.row
        }
        let reach = max(0, Int((item.heightRows * factor / 2 - 0.5).rounded(.up)))
        return (item.row - reach)...(item.row + reach)
    }

    /// Closes up every row nothing sits on, from the top of the chart to
    /// its last object or swimlane, which keeps a row when it has nothing on
    /// any. Time bars span every row and don't count.
    @discardableResult
    mutating func removeEmptyRows() -> Bool {
        var occupied: Set<Int> = []
        for item in items where item.kind != .timeBar {
            for row in Self.coveredRows(of: item) where row >= 0 { occupied.insert(row) }
        }
        for lane in swimlanes where !(lane.row..<lane.end).contains(where: occupied.contains) { occupied.insert(lane.row) }
        guard let last = [occupied.max(), swimlanes.last.map { $0.end - 1 }].compactMap({ $0 }).max() else { return false }
        let empty = (0...last).filter { !occupied.contains($0) }
        guard !empty.isEmpty else { return false }
        for index in items.indices where items[index].kind != .timeBar {
            let row = items[index].row
            items[index].row = row - empty.filter { $0 < row }.count
        }
        swimlanes.closeRows(Set(empty))
        return true
    }
}
