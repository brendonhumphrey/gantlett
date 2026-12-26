import Foundation
import CoreGraphics

/// A named band of rows across the chart (see docs/spec/swimlanes.md). It's
/// a place on the page, not an owner: an object is in the lane whose rows it
/// sits on, and nothing about it records that. (`Folding` calls a row as
/// seen a "lane"; this is the other sort.)
nonisolated struct Swimlane: Codable, Equatable, Identifiable, Sendable {
    var id = UUID()
    var name: String
    var row: Int
    var rows: Int
    /// Where its colour comes from, as an object's does. A lane is given a
    /// palette slot when it's made, so it keeps its colour when it moves;
    /// `.kindDefault` takes the palette in turn, by where it stands.
    var themeColor: ThemeColor = .kindDefault
    /// Its own colour, for `.custom`.
    var color: ItemColor = ItemColor(hex: "#8E8E93")
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    static let defaultName = "Swimlane"
    /// How many rows a new, empty one has.
    static let newRows = 3
    static let maxRows = 500

    /// The row after its last.
    var end: Int { row + rows }
    func contains(_ row: Int) -> Bool { row >= self.row && row < end }

    init(id: UUID = UUID(), name: String, row: Int, rows: Int, themeColor: ThemeColor = .kindDefault) {
        self.id = id
        self.name = name
        self.row = row
        self.rows = rows
        self.themeColor = themeColor
    }

    private enum CodingKeys: String, CodingKey { case id, name, row, rows, themeColor, color }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        id = try container.decodeIfPresent(UUID.self, forKey: .id) ?? UUID()
        name = try container.decodeIfPresent(String.self, forKey: .name) ?? Self.defaultName
        row = try container.decode(Int.self, forKey: .row)
        rows = try container.decodeIfPresent(Int.self, forKey: .rows) ?? 1
        themeColor = try container.decodeIfPresent(ThemeColor.self, forKey: .themeColor) ?? .kindDefault
        color = try container.decodeIfPresent(ItemColor.self, forKey: .color) ?? color
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
    }

    func encode(to encoder: Encoder) throws {
        try unknown.encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(id, forKey: .id)
        try container.encode(name, forKey: .name)
        try container.encode(row, forKey: .row)
        try container.encode(rows, forKey: .rows)
        try container.encode(themeColor, forKey: .themeColor)
        if themeColor == .custom { try container.encode(color, forKey: .color) }
    }
}

// MARK: - Keeping up with the rows

/// What moves rows calls these in the same step, so work stays in its lane.
/// The list is always in row order.
nonisolated extension Array where Element == Swimlane {
    /// `count` rows opening above `row`, for something on row `owner`, whose
    /// lane grows by them. Lanes beneath move down.
    mutating func openRows(_ count: Int, at row: Int, for owner: Int) {
        for index in indices {
            if self[index].contains(owner) || (self[index].row < row && self[index].end > row) {
                self[index].rows += count
            } else if self[index].row >= row {
                self[index].row += count
            }
        }
    }

    /// `closed` rows going, each from the lane it's in. One that loses every
    /// row is left with none, for `restoreEmptySwimlanes` to put back.
    mutating func closeRows(_ closed: Set<Int>) {
        for index in indices {
            let lane = self[index]
            self[index].row -= closed.count { $0 < lane.row }
            self[index].rows -= closed.count(where: lane.contains)
        }
    }

    /// The lane `row` is in, if any.
    func at(row: Int) -> Swimlane? { first { $0.contains(row) } }

    /// In order, clear of each other, and at least a row each: what a file
    /// written elsewhere might not be.
    mutating func repair() {
        var cursor = 0
        sort { $0.row < $1.row }
        for index in indices {
            let row = Swift.min(10_000, Swift.max(0, self[index].row))
            let end = row + Swift.min(Swimlane.maxRows, Swift.max(1, self[index].rows))
            self[index].row = Swift.max(row, cursor)
            self[index].rows = Swift.max(1, end - self[index].row)
            cursor = self[index].end
        }
    }
}

nonisolated extension ChartModel {
    func swimlane(withID id: UUID) -> Swimlane? { swimlanes.first { $0.id == id } }

    /// Its colour as drawn: its palette slot, its own colour, or the palette
    /// in turn.
    func color(of lane: Swimlane) -> ItemColor {
        var color: ItemColor
        switch lane.themeColor {
        case .custom: color = lane.color
        case .palette(let slot) where theme.palette.indices.contains(slot): color = theme.palette[slot]
        default:
            let place = swimlanes.firstIndex { $0.id == lane.id } ?? 0
            color = theme.palette[place % max(1, theme.palette.count)]
        }
        color.opacity = 1
        return color
    }

    mutating func setSwimlaneColor(_ reference: ThemeColor, custom: ItemColor? = nil, for id: UUID) {
        guard let index = swimlanes.firstIndex(where: { $0.id == id }) else { return }
        swimlanes[index].themeColor = reference
        if reference == .custom, let custom { swimlanes[index].color = custom }
    }

    @discardableResult
    mutating func renameSwimlane(_ id: UUID, to name: String) -> Bool {
        let name = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty, let index = swimlanes.firstIndex(where: { $0.id == id }), swimlanes[index].name != name
        else { return false }
        swimlanes[index].name = name
        return true
    }

    /// Opens `count` rows above `row` for something on row `owner`: every
    /// object from there down moves, and the lanes keep up.
    mutating func openRows(_ count: Int, at row: Int, for owner: Int) {
        for index in items.indices where items[index].kind != .timeBar && items[index].row >= row {
            items[index].row += count
        }
        swimlanes.openRows(count, at: row, for: owner)
    }

    /// Gives a lane whose last row has just gone one of its own again.
    mutating func restoreEmptySwimlanes() {
        for index in swimlanes.indices where swimlanes[index].rows < 1 {
            let row = swimlanes[index].row
            for item in items.indices where items[item].kind != .timeBar && items[item].row >= row { items[item].row += 1 }
            swimlanes[index].rows = 1
            for later in swimlanes.indices where later > index { swimlanes[later].row += 1 }
        }
    }

    /// The rows objects stand on. A time bar crosses every row, and a note
    /// glued to something goes where that does.
    private var usedRows: Set<Int> {
        let known = Set(items.map(\.id))
        var used: Set<Int> = []
        for item in items where item.kind != .timeBar && !(item.anchorItemID.map(known.contains) ?? false) {
            for row in Self.coveredRows(of: item) where row >= 0 { used.insert(row) }
        }
        return used
    }

    /// The row a new object in `lane` goes on: the first with nothing on it,
    /// or one opened at its foot. For something with a height, or a group,
    /// the first after `row`.
    mutating func freeRow(inSwimlane id: UUID, after row: Int = -1) -> Int? {
        guard let lane = swimlane(withID: id) else { return nil }
        let used = usedRows, folding = Folding(self)
        if let free = (max(lane.row, row + 1)..<max(lane.end, row + 1)).first(where: { !used.contains($0) && !folding.isFolded($0) }) {
            return free
        }
        openRows(1, at: lane.end, for: lane.row)
        rowCount = max(rowCount, lane.end + 1)
        return lane.end
    }

    /// Moves an object into `lane`, a summary with everything in it, each of
    /// its rows onto the next free one. One that's there already stays put.
    @discardableResult
    mutating func move(_ itemID: UUID, toSwimlane id: UUID) -> Bool {
        guard let item = item(withID: itemID), item.kind != .timeBar, let lane = swimlane(withID: id) else { return false }
        let block = descendantIDs(of: itemID).union([itemID])
        var waiting = Set(items.filter { block.contains($0.id) && !lane.contains($0.row) }.map(\.row)).sorted()
        var last = -1
        // Its rows are looked up afresh each time, since opening one moves
        // those beneath.
        while !waiting.isEmpty {
            let from = waiting.removeFirst()
            let movers = Set(items.filter { block.contains($0.id) && $0.row == from }.map(\.id))
            let end = swimlane(withID: id)!.end
            guard let row = freeRow(inSwimlane: id, after: last) else { return false }
            if row == end { waiting = waiting.map { $0 >= end ? $0 + 1 : $0 } }
            for index in items.indices where movers.contains(items[index].id) { items[index].row = row }
            last = row
        }
        return true
    }

    // MARK: Making them

    private func newSwimlane(row: Int, rows: Int, name: String? = nil) -> Swimlane {
        let taken = Set(swimlanes.map(\.name))
        var unique = Swimlane.defaultName, suffix = 0
        while taken.contains(unique) {
            suffix += 1
            unique = "\(Swimlane.defaultName)-\(suffix)"
        }
        // The palette's least used colour, the earliest of those.
        var uses = theme.palette.indices.map { _ in 0 }
        for case .palette(let slot) in swimlanes.map(\.themeColor) where uses.indices.contains(slot) { uses[slot] += 1 }
        let slot = uses.indices.min { uses[$0] < uses[$1] }
        return Swimlane(name: name ?? unique, row: row, rows: rows, themeColor: slot.map(ThemeColor.palette) ?? .kindDefault)
    }

    private mutating func insert(_ lane: Swimlane) -> UUID {
        swimlanes.append(lane)
        swimlanes.sort { $0.row < $1.row }
        rowCount = max(rowCount, lane.end)
        return lane.id
    }

    /// Insert ▸ Swimlane. Round the rows `selection` is on, and everything
    /// in it, splitting the lane they're part of; or empty, beneath `lane`
    /// when one is selected (or is wholly what's selected), and otherwise
    /// beneath everything. Returns the new lane.
    @discardableResult
    mutating func addSwimlane(round selection: Set<UUID> = [], beneath lane: UUID? = nil) -> UUID {
        let held = selection.reduce(into: selection) { $0.formUnion(descendantIDs(of: $1)) }
        let rows = items.filter { held.contains($0.id) && $0.kind != .timeBar }.flatMap { Array(Self.coveredRows(of: $0)) }.filter { $0 >= 0 }
        var above = lane.flatMap(swimlane(withID:))
        if let first = rows.min(), let last = rows.max() {
            guard let index = swimlanes.firstIndex(where: { $0.contains(first) }) else {
                let next = swimlanes.map(\.row).filter { $0 > first }.min() ?? .max
                return insert(newSwimlane(row: first, rows: min(last + 1, next) - first))
            }
            let split = swimlanes[index]
            if first > split.row {
                let new = newSwimlane(row: first, rows: split.end - first)
                swimlanes[index].rows = first - split.row
                return insert(new)
            }
            if last + 1 < split.end {
                let new = newSwimlane(row: first, rows: last + 1 - first)
                swimlanes[index].row = last + 1
                swimlanes[index].rows = split.end - last - 1
                return insert(new)
            }
            above = split
        }
        let row = above?.end ?? max((usedRows.max() ?? -1) + 1, swimlanes.last?.end ?? 0)
        let new = newSwimlane(row: row, rows: Swimlane.newRows)
        for index in items.indices where items[index].kind != .timeBar && items[index].row >= row { items[index].row += new.rows }
        for index in swimlanes.indices where swimlanes[index].row >= row { swimlanes[index].row += new.rows }
        return insert(new)
    }

    /// One over rows given outright, or nil when they're in another already.
    mutating func addSwimlane(named name: String?, row: Int?, rows: Int) -> UUID? {
        guard let row else {
            let id = addSwimlane()
            if let name { renameSwimlane(id, to: name) }
            resizeSwimlane(id, toRows: rows)
            return id
        }
        guard !swimlanes.contains(where: { $0.row < row + rows && $0.end > row }) else { return nil }
        return insert(newSwimlane(row: row, rows: rows, name: name))
    }

    /// The outermost summaries, top first.
    private var phases: [GanttItem] {
        items.filter { item in item.kind == .summary && (item.parentID.flatMap(self.item(withID:)) == nil) }
            .sorted { ($0.row, $0.startDay) < ($1.row, $1.startDay) }
    }

    var canMakeSwimlanesFromPhases: Bool { swimlanes.isEmpty && !phases.isEmpty }

    /// Insert ▸ Swimlanes from Phases: a lane round each outermost summary,
    /// named after it. Where another's work, or work in none, is among a
    /// phase's rows, the phase's come together first and the rest follow.
    @discardableResult
    mutating func makeSwimlanesFromPhases() -> Bool {
        guard canMakeSwimlanesFromPhases else { return false }
        let phases = phases
        var phaseOf: [UUID: Int] = [:]
        for (place, phase) in phases.enumerated() {
            for id in descendantIDs(of: phase.id).union([phase.id]) { phaseOf[id] = place }
        }
        let schedule = items.filter(\.kind.canNestInSummary)
        let spans = phases.indices.map { place -> ClosedRange<Int> in
            let rows = schedule.filter { phaseOf[$0.id] == place }.map(\.row)
            return rows.min()!...rows.max()!
        }
        func owner(ofRow row: Int) -> Int? { spans.firstIndex { $0.contains(row) } }

        // Each phase's share of each row, and what's in none of them.
        struct Share: Hashable { var row: Int, phase: Int? }
        var share: [UUID: Share] = [:]
        for item in items where item.kind != .timeBar {
            if schedule.contains(where: { $0.id == item.id }) {
                share[item.id] = Share(row: item.row, phase: phaseOf[item.id])
                continue
            }
            // A decoration goes with the nearest thing on its row.
            func gap(_ other: GanttItem) -> Double { max(other.startDay - item.startDay, item.startDay - other.endDay, 0) }
            let mate = schedule.filter { $0.row == item.row }.min { gap($0) < gap($1) }
            share[item.id] = Share(row: item.row, phase: mate.map { phaseOf[$0.id] } ?? owner(ofRow: item.row))
        }
        var shares = Set(share.values)
        let taken = Set(shares.map(\.row))
        for row in 0...max(0, taken.max() ?? 0) where !taken.contains(row) { shares.insert(Share(row: row, phase: owner(ofRow: row))) }
        func order(_ share: Share) -> (Int, Int, Int) {
            share.phase.map { (spans[$0].lowerBound, $0, share.row) } ?? (share.row, .max, share.row)
        }
        let ordered = shares.sorted { order($0) < order($1) }
        let place = Dictionary(uniqueKeysWithValues: ordered.enumerated().map { ($1, $0) })
        for index in items.indices {
            if let row = share[items[index].id].flatMap({ place[$0] }) { items[index].row = row }
        }
        for (index, phase) in phases.enumerated() {
            let rows = ordered.indices.filter { ordered[$0].phase == index }
            _ = insert(newSwimlane(row: rows.first!, rows: rows.count, name: phase.name))
        }
        return true
    }

    // MARK: Changing them

    /// Makes a lane `rows` tall. With another directly beneath, everything
    /// below moves with its edge, which stops at the last row in use;
    /// otherwise only the edge moves, as far as the next lane.
    @discardableResult
    mutating func resizeSwimlane(_ id: UUID, toRows rows: Int) -> Bool {
        guard let index = swimlanes.firstIndex(where: { $0.id == id }) else { return false }
        let lane = swimlanes[index]
        let next = swimlanes.indices.contains(index + 1) ? swimlanes[index + 1] : nil
        var rows = min(Swimlane.maxRows, max(1, rows))
        if let next, next.row == lane.end {
            if let last = usedRows.filter(lane.contains).max() { rows = max(rows, last - lane.row + 1) }
            let change = rows - lane.rows
            for item in items.indices where items[item].kind != .timeBar && items[item].row >= lane.end { items[item].row += change }
            for later in swimlanes.indices where later > index { swimlanes[later].row += change }
        } else if let next {
            rows = min(rows, next.row - lane.row)
        }
        swimlanes[index].rows = rows
        rowCount = max(rowCount, swimlanes.last!.end)
        return rows != lane.rows
    }

    /// Puts a lane, with everything on its rows, at `place` among the lanes.
    /// Rows in no lane stay where they are between them.
    @discardableResult
    mutating func moveSwimlane(_ id: UUID, to place: Int) -> Bool {
        guard let from = swimlanes.firstIndex(where: { $0.id == id }) else { return false }
        let to = min(swimlanes.count - 1, max(0, place))
        guard from != to else { return false }
        var order = swimlanes
        order.insert(order.remove(at: from), at: to)
        var shift: [(rows: Range<Int>, by: Int)] = []
        var cursor = 0, end = 0
        for index in swimlanes.indices {
            shift.append((end..<swimlanes[index].row, cursor - end))
            cursor += swimlanes[index].row - end
            end = swimlanes[index].end
            shift.append((order[index].row..<order[index].end, cursor - order[index].row))
            order[index].row = cursor
            cursor = order[index].end
        }
        for index in items.indices where items[index].kind != .timeBar {
            let row = items[index].row
            items[index].row += shift.first { $0.rows.contains(row) }?.by ?? 0
        }
        swimlanes = order
        return true
    }

    /// Takes a lane away, leaving what was in it where it is.
    @discardableResult
    mutating func removeSwimlane(_ id: UUID) -> Bool {
        let before = swimlanes.count
        swimlanes.removeAll { $0.id == id }
        return swimlanes.count != before
    }
}

// MARK: - Drawing

/// The lanes as drawn: each one's band across the page and its heading at
/// the left edge. The canvas and the SVG renderer both draw this.
nonisolated struct SwimlaneLayout: Equatable {
    static let minWidth: CGFloat = 72
    static let maxWidth: CGFloat = 160
    static let padding: CGFloat = 8
    /// How strongly a lane's colour shows over its rows, and along its edges.
    static let tint = 0.07
    static let edge = 0.55

    struct Block: Equatable, Identifiable {
        var id: UUID
        var name: String
        /// The name as it fits, a line each.
        var lines: [String]
        /// The heading. The band is these rows across the whole page.
        var rect: CGRect
        var color: ItemColor
        var label: ItemColor
    }

    var width: CGFloat
    var blocks: [Block]
    var fontSize: CGFloat
    var fontFamily: String?
    var lineHeight: CGFloat { (fontSize * 1.25).rounded() }

    /// Nil when no lane shows: there are none, or all their rows are folded.
    init?(chart: ChartModel, metrics: ChartMetrics) {
        guard !chart.swimlanes.isEmpty else { return nil }
        let size = (12 * chart.theme.textScale).rounded()
        fontSize = size
        fontFamily = chart.theme.fontFamily
        let shown = chart.swimlanes.filter { metrics.yForRow($0.end) - metrics.yForRow($0.row) > 0.5 }
        guard !shown.isEmpty else { return nil }
        let widest = shown.map { Self.measure($0.name, size) }.max() ?? 0
        width = min(Self.maxWidth, max(Self.minWidth, widest + Self.padding * 2))
        blocks = []
        for lane in shown {
            let top = metrics.yForRow(lane.row)
            let rect = CGRect(x: 0, y: top, width: width, height: metrics.yForRow(lane.end) - top)
            let color = chart.color(of: lane)
            blocks.append(Block(id: lane.id, name: lane.name,
                                lines: Self.wrap(lane.name, size: size, width: width - Self.padding * 2,
                                                 count: max(1, Int((rect.height - 6) / lineHeight))),
                                rect: rect, color: color, label: color.contrastingLabel))
        }
    }

    /// The middle of line `index` of a block's name.
    func lineCentre(_ index: Int, in block: Block) -> CGPoint {
        CGPoint(x: block.rect.midX,
                y: block.rect.midY + (CGFloat(index) - CGFloat(block.lines.count - 1) / 2) * lineHeight)
    }

    private static func measure(_ text: String, _ size: CGFloat) -> CGFloat {
        LabelColumnLayout.textWidth(text, size: size, semibold: true)
    }

    /// `name` over at most `count` lines, a word too long for one broken
    /// across them, and ending in "…" when there's more.
    static func wrap(_ name: String, size: CGFloat, width: CGFloat, count: Int) -> [String] {
        var lines: [String] = []
        var line = ""
        for word in name.split(whereSeparator: \.isWhitespace) {
            let longer = line.isEmpty ? String(word) : line + " " + word
            if measure(longer, size) <= width {
                line = longer
                continue
            }
            if !line.isEmpty { lines.append(line) }
            line = String(word)
            while measure(line, size) > width, line.count > 1 {
                var head = line
                while measure(head, size) > width, head.count > 1 { head.removeLast() }
                lines.append(head)
                line.removeFirst(head.count)
            }
        }
        if !line.isEmpty { lines.append(line) }
        guard lines.count > count else { return lines }
        var last = lines[count - 1]
        while measure(last + "…", size) > width, last.count > 1 { last.removeLast() }
        return lines.prefix(count - 1) + [last.trimmingCharacters(in: .whitespaces) + "…"]
    }
}
