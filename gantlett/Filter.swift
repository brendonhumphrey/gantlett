import Foundation

/// Which of a chart's items it shows (see docs/spec/find-and-filter.md).
/// Says only what matches: `Folding` works out from it what's hidden and
/// which rows close up.
nonisolated struct ChartFilter: Equatable, Sendable {
    /// Looked for in an item's name.
    var text = ""
    /// Tasks allocated to any of these.
    var resources: Set<UUID> = []
    /// Items carrying any of these.
    var markers: Set<UUID> = []
    var statuses: Set<ItemStatus> = []
    /// Kept in view though they don't match: what was added, edited, or gone
    /// to since the choices were made.
    var also: Set<UUID> = []
    /// The saved keys this build doesn't know (see `UnknownKeys`).
    var unknown = UnknownKeys()

    /// Whether it asks for nothing, so that everything shows.
    var isEmpty: Bool { text.isEmpty && resources.isEmpty && markers.isEmpty && statuses.isEmpty }

    /// Whether it makes the same choices, whatever else is kept in view.
    func asksTheSame(as other: ChartFilter) -> Bool {
        text == other.text && resources == other.resources && markers == other.markers && statuses == other.statuses
    }
}

nonisolated extension ItemStatus {
    /// Its name in files.
    var key: String {
        switch self {
        case .complete: "complete"
        case .onTrack: "onTrack"
        case .behind: "behind"
        case .notStarted: "notStarted"
        }
    }
}

nonisolated extension ChartFilter: Codable {
    private enum CodingKeys: String, CodingKey { case text, resources, markers, statuses, also }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        text = try container.decodeIfPresent(String.self, forKey: .text) ?? ""
        resources = try container.decodeIfPresent(Set<UUID>.self, forKey: .resources) ?? []
        markers = try container.decodeIfPresent(Set<UUID>.self, forKey: .markers) ?? []
        // One a later build added is ignored.
        let keys = try container.decodeIfPresent([String].self, forKey: .statuses) ?? []
        statuses = Set(ItemStatus.allCases.filter { keys.contains($0.key) })
        also = try container.decodeIfPresent(Set<UUID>.self, forKey: .also) ?? []
        unknown = try UnknownKeys(from: decoder, besides: CodingKeys.self)
    }

    /// In a settled order, so saving an unchanged chart writes the same file.
    func encode(to encoder: Encoder) throws {
        func sorted(_ ids: Set<UUID>) -> [UUID] { ids.sorted { $0.uuidString < $1.uuidString } }
        try unknown.encode(to: encoder)
        var container = encoder.container(keyedBy: CodingKeys.self)
        if !text.isEmpty { try container.encode(text, forKey: .text) }
        if !resources.isEmpty { try container.encode(sorted(resources), forKey: .resources) }
        if !markers.isEmpty { try container.encode(sorted(markers), forKey: .markers) }
        if !statuses.isEmpty { try container.encode(ItemStatus.allCases.filter(statuses.contains).map(\.key), forKey: .statuses) }
        if !also.isEmpty { try container.encode(sorted(also), forKey: .also) }
    }
}

// MARK: - What matches

nonisolated extension PrimitiveKind {
    /// Whether it shows its name. A box and a separator have one nobody sees.
    var showsName: Bool { self != .box && self != .separator }
}

nonisolated enum ChartFind {
    /// `text` as it's looked for.
    static func trimmed(_ text: String) -> String { text.trimmingCharacters(in: .whitespacesAndNewlines) }

    /// Whether `item`'s name has `text`, already trimmed, anywhere in it,
    /// whatever its case and accents.
    static func matches(_ item: GanttItem, _ text: String) -> Bool {
        item.kind.showsName && item.name.range(of: text, options: [.caseInsensitive, .diacriticInsensitive]) != nil
    }

    /// Every item in the order it's read: down the rows, and along each.
    private static func reading(_ chart: ChartModel) -> [GanttItem] {
        chart.items.enumerated().sorted { a, b in
            (a.element.row, a.element.startDay, a.offset) < (b.element.row, b.element.startDay, b.offset)
        }.map(\.element)
    }

    /// The items `text` finds, in reading order.
    static func matches(for text: String, in chart: ChartModel) -> [UUID] {
        let text = trimmed(text)
        return text.isEmpty ? [] : reading(chart).filter { matches($0, text) }.map(\.id)
    }

    /// The match after `current`, or before it going `backwards`, round the
    /// end if need be. `current` needn't be a match. With `orStay`, it's
    /// the answer itself when it is one.
    static func next(for text: String, in chart: ChartModel, from current: UUID?, backwards: Bool = false, orStay: Bool = false) -> UUID? {
        let matches = matches(for: text, in: chart)
        guard !matches.isEmpty else { return nil }
        if orStay, let current, matches.contains(current) { return current }
        let order = reading(chart).map(\.id)
        guard let current, let place = order.firstIndex(of: current) else { return backwards ? matches.last : matches.first }
        let found = Set(matches)
        return backwards ? order[..<place].last(where: found.contains) ?? matches.last
                         : order[(place + 1)...].first(where: found.contains) ?? matches.first
    }
}

nonisolated extension ChartModel {
    /// Whether a filter is hiding what doesn't match it.
    var isFiltered: Bool { !(filter?.isEmpty ?? true) }

    /// The items satisfying every choice `filter` makes.
    func matches(_ filter: ChartFilter) -> Set<UUID> {
        let text = ChartFind.trimmed(filter.text)
        let today = filter.statuses.isEmpty ? 0 : todayDay
        let holding = filter.statuses.isEmpty ? [] : Set(items.compactMap(\.parentID))
        return Set(items.filter { item in
            guard item.kind.showsName else { return false }
            if !text.isEmpty, !ChartFind.matches(item, text) { return false }
            if !filter.resources.isEmpty, filter.resources.isDisjoint(with: item.resourceIDs) { return false }
            if !filter.markers.isEmpty, !item.markers.contains(where: { filter.markers.contains($0.markerID) }) { return false }
            if !filter.statuses.isEmpty {
                // A summary's progress is only what it holds has made.
                guard item.isConnectable || (item.kind == .summary && !holding.contains(item.id)),
                      filter.statuses.contains(status(of: item, today: today)) else { return false }
            }
            return true
        }.map(\.id))
    }

    /// What a filtered chart shows: what matches or is kept in view, the
    /// summaries round it, and the notes glued to it, with the chart's time
    /// bars. Boxes go by the rows left, so they're `Folding`'s.
    func shown(by filter: ChartFilter) -> Set<UUID> {
        let index = Dictionary(items.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        var shown = matches(filter).union(filter.also.filter { index[$0] != nil })
        // A note brings what it's glued to, which brings its other notes.
        shown.formUnion(shown.compactMap { index[$0]?.anchorItemID }.filter { index[$0] != nil })
        for id in shown {
            var next = index[id]?.parentID
            while let id = next, let parent = index[id], shown.insert(id).inserted { next = parent.parentID }
        }
        for item in items where item.kind == .timeBar || item.anchorItemID.map(shown.contains) ?? false { shown.insert(item.id) }
        return shown
    }

    // MARK: Keeping what's being worked on in view

    /// Keeps in view what was in view in `previous` and an edit has stopped
    /// matching, and whatever the edit added, as long as the filter still
    /// makes the same choices.
    mutating func keepInView(since previous: ChartModel) {
        guard isFiltered, let filter, let before = previous.filter, filter.asksTheSame(as: before) else { return }
        let known = Set(previous.items.map(\.id))
        let was = previous.matches(before).union(before.also)
        let matching = matches(filter)
        let kept = items.filter { !matching.contains($0.id) && (was.contains($0.id) || !known.contains($0.id)) }
        self.filter?.also.formUnion(kept.map(\.id))
    }

    /// Forgets anything the filter names that's no longer on the chart, and
    /// the filter with it once it asks for nothing.
    mutating func settleFilter() {
        guard var filter else { return }
        filter.resources.formIntersection(resources.map(\.id))
        filter.markers.formIntersection(markers.map(\.id))
        filter.also.formIntersection(items.map(\.id))
        // What a later build asks is kept, though this one can't ask it.
        self.filter = filter.isEmpty && filter.unknown == UnknownKeys() ? nil : filter
    }

    /// Brings `ids` into view: into the filtered view, or out of any
    /// collapsed summary.
    mutating func reveal(_ ids: Set<UUID>) {
        if isFiltered {
            let hidden = ids.filter(Folding(self).isHidden)
            filter?.also.formUnion(hidden)
            return
        }
        // The outermost first: a note standing among the rows of one inside
        // it is only then seen to be hidden there too.
        while true {
            let folding = Folding(self)
            let opening = Set(ids.compactMap { folding.hiddenIn[$0] })
            guard !opening.isEmpty else { return }
            setCollapsed(false, summaries: opening)
        }
    }
}
