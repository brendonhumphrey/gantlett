import Foundation

// Colour rules: colour a chart's schedule items by what they are rather
// than by hand (see docs/spec/colour-rules.md). The port's
// `model/ColorRules.h` has the same rules, file keys, and arithmetic.

/// What a chart's schedule items are coloured by, when anything. A rule
/// decides which colour an item takes; the theme decides what it looks like.
nonisolated enum ColorRule: Equatable, Hashable, Sendable {
    /// Each top-level summary's colour, for it and everything beneath it.
    case phase
    /// The first allocated resource's colour.
    case resource
    /// Complete, on track, behind, or not started.
    case status
    /// Critical items in the critical path's red, the rest muted.
    case criticalPath
    /// One marker's colour, strongest at its highest level.
    case marker(UUID)

    var displayName: String {
        switch self {
        case .phase: "Phase"
        case .resource: "Resource"
        case .status: "Status"
        case .criticalPath: "Critical Path"
        case .marker: "Marker"
        }
    }

    /// The rule's name in files and for the assistant.
    var key: String {
        switch self {
        case .phase: "phase"
        case .resource: "resource"
        case .status: "status"
        case .criticalPath: "criticalPath"
        case .marker: "marker"
        }
    }
}

nonisolated extension ColorRule: Codable {
    private enum CodingKeys: String, CodingKey { case kind, marker }

    /// `{"kind": "status"}`, or `{"kind": "marker", "marker": id}`.
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        switch try c.decode(String.self, forKey: .kind) {
        case "phase": self = .phase
        case "resource": self = .resource
        case "status": self = .status
        case "criticalPath": self = .criticalPath
        case "marker": self = .marker(try c.decode(UUID.self, forKey: .marker))
        case let other:
            throw DecodingError.dataCorruptedError(forKey: .kind, in: c, debugDescription: "Unknown colour rule \(other)")
        }
    }

    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(key, forKey: .kind)
        if case .marker(let id) = self { try c.encode(id, forKey: .marker) }
    }
}

/// Where an item stands against today, for the status rule.
nonisolated enum ItemStatus: CaseIterable, Sendable {
    case complete, onTrack, behind, notStarted

    var displayName: String {
        switch self {
        case .complete: "Complete"
        case .onTrack: "On Track"
        case .behind: "Behind"
        case .notStarted: "Not Started"
        }
    }

    func color(in theme: ChartTheme) -> ItemColor {
        switch self {
        case .complete: theme.statusColors.complete
        case .onTrack: theme.statusColors.onTrack
        case .behind: theme.statusColors.behind
        case .notStarted: theme.statusColors.notStarted
        }
    }
}

nonisolated enum ColorRules {
    /// How much of a marker's colour a bar keeps at `intensity` (see
    /// `MarkerDefinition.intensity(of:)`): a low level pale, the top level
    /// full, but never so faint the bar vanishes.
    static func markerShare(intensity: Double) -> Double { 0.35 + 0.65 * intensity }

    /// How much of its own colour an item off the critical path keeps.
    static let mutedShare = 0.35

    /// The page colour a rule fades toward.
    static func page(of theme: ChartTheme) -> ItemColor {
        theme.pageBackground ?? ItemColor(red: 1, green: 1, blue: 1)
    }
}

nonisolated extension ChartModel {
    /// The top-level summary `item` is in, or `item` itself when it is one.
    func phase(of item: GanttItem) -> GanttItem? {
        var current = item
        var seen: Set<UUID> = []
        while let parentID = current.parentID, let parent = self.item(withID: parentID), seen.insert(parentID).inserted {
            current = parent
        }
        return current.kind == .summary && current.parentID == nil ? current : nil
    }

    /// How long from `date` until just after the next local midnight, when
    /// an open chart's status colours are worked out again.
    static func timeUntilNextMidnight(after date: Date, calendar: Calendar = .current) -> TimeInterval {
        let midnight = calendar.nextDate(after: date, matching: DateComponents(hour: 0, minute: 0, second: 0),
                                         matchingPolicy: .nextTime) ?? date.addingTimeInterval(86_400)
        return midnight.timeIntervalSince(date) + 1
    }

    /// Whole days from the project start to today, for the status rule.
    var todayDay: Double { day(for: .now).rounded(.down) }

    /// Where `item` stands against today. Complete at 100%; not started
    /// when it begins after today; behind when today has passed the point
    /// its progress has reached (a milestone, when its day has come
    /// without it being done); otherwise on track.
    func status(of item: GanttItem, today: Double) -> ItemStatus {
        if item.percentComplete >= 100 { return .complete }
        if item.startDay > today { return .notStarted }
        if item.isRepeating {
            // Behind when an occurrence that's over isn't done.
            let late = occurrences(of: item).contains { $0.percentComplete < 100 && max($0.endDay, $0.startDay + 1) <= today }
            return late ? .behind : .onTrack
        }
        if item.durationDays <= 0 { return .behind }
        let reached = item.startDay + item.durationDays * item.percentComplete / 100
        return today > reached ? .behind : .onTrack
    }

    /// Gives each phase without a colour the palette slot fewest phases
    /// use, in order down the chart, so adding, moving, or deleting a
    /// phase never reshuffles the others. The palette's last slot, usually
    /// its dark neutral, is kept back.
    mutating func assignPhaseSlots() {
        let slots = ChartTheme.paletteSize - 1
        let phases = items.indices
            .filter { items[$0].kind == .summary && items[$0].parentID == nil }
            .sorted { items[$0].row < items[$1].row }
        var counts = Array(repeating: 0, count: slots)
        for index in phases {
            if let slot = items[index].phaseSlot, counts.indices.contains(slot) { counts[slot] += 1 }
        }
        for index in phases where items[index].phaseSlot.map({ !counts.indices.contains($0) }) ?? true {
            let slot = counts.indices.min { counts[$0] < counts[$1] } ?? 0
            items[index].phaseSlot = slot
            counts[slot] += 1
        }
    }

    /// The colour `rule` gives `item`, or nil where the rule has nothing
    /// to say about it (its kind's theme colour then applies).
    func ruleColor(for item: GanttItem, rule: ColorRule, criticalPath: CriticalPathAnalysis?, today: Double) -> ItemColor? {
        guard item.kind.canShowOnTimeline else { return nil }
        switch rule {
        case .phase:
            guard let slot = phase(of: item)?.phaseSlot, theme.palette.indices.contains(slot) else { return nil }
            return theme.palette[slot]
        case .resource:
            guard item.kind == .task, let first = item.resourceIDs.first else { return nil }
            return resources.first { $0.id == first }?.color
        case .status:
            return status(of: item, today: today).color(in: theme)
        case .criticalPath:
            if criticalPath?.isCritical(item.id) ?? false { return CriticalPathAnalysis.highlightColor }
            let own = theme.kindColors[item.kind] ?? theme.palette[0]
            return own.mixed(toward: ColorRules.page(of: theme), keeping: ColorRules.mutedShare)
        case .marker(let markerID):
            guard let definition = marker(withID: markerID),
                  let value = item.markers.first(where: { $0.markerID == markerID }) else { return nil }
            return definition.color.mixed(toward: ColorRules.page(of: theme),
                                          keeping: ColorRules.markerShare(intensity: definition.intensity(of: value)))
        }
    }

    /// Whether `item`'s colour is its rule's: it follows its theme and the
    /// rule has a colour for it.
    func isColoredByRule(_ item: GanttItem) -> Bool {
        guard let colorRule, item.themeColor == .kindDefault else { return false }
        let critical = colorRule == .criticalPath ? criticalPathAnalysis() : nil
        return ruleColor(for: item, rule: colorRule, criticalPath: critical, today: todayDay) != nil
    }

    /// Switches rule (or turns rules off with nil). With `restyleCustom`,
    /// items with a colour of their own give it up to the rule.
    mutating func setColorRule(_ rule: ColorRule?, restyleCustom: Bool = false) {
        colorRule = rule
        if restyleCustom {
            for index in items.indices where items[index].kind.canShowOnTimeline {
                items[index].themeColor = .kindDefault
            }
        }
        resolveThemeColors()
    }

    /// The legend line a rule adds, explaining its colours: none for phase,
    /// whose summary bars are labelled in their colours.
    var colorRuleLegend: (title: String, entries: [(color: ItemColor, label: String)])? {
        guard let colorRule else { return nil }
        switch colorRule {
        case .phase:
            return nil
        case .status:
            return ("Status", ItemStatus.allCases.map { ($0.color(in: theme), $0.displayName) })
        case .criticalPath:
            let muted = (theme.kindColors[.task] ?? theme.palette[0])
                .mixed(toward: ColorRules.page(of: theme), keeping: ColorRules.mutedShare)
            return ("Critical path", [(CriticalPathAnalysis.highlightColor, "Critical"), (muted, "Not critical")])
        case .resource:
            let used = Set(items.filter { $0.kind == .task }.compactMap(\.resourceIDs.first))
            let entries = resources.filter { used.contains($0.id) }.map { ($0.color, $0.name) }
            return entries.isEmpty ? nil : ("Resource", entries)
        case .marker(let id):
            guard let definition = marker(withID: id) else { return nil }
            let page = ColorRules.page(of: theme)
            if definition.kind == .level {
                return (definition.name, definition.levels.indices.map { level in
                    let value = MarkerValue(markerID: id, level: level)
                    let share = ColorRules.markerShare(intensity: definition.intensity(of: value))
                    return (definition.color.mixed(toward: page, keeping: share), definition.levels[level])
                })
            }
            return (definition.name, [(definition.color, "On")])
        }
    }
}

nonisolated extension ChartProject {
    /// Gives `rule` to the tab `id`, and to every tab while their themes
    /// are locked together.
    mutating func setColorRule(_ rule: ColorRule?, restyleCustom: Bool = false, toSheet id: UUID) {
        for sheet in sheets where themesLinked || sheet.id == id {
            var chart = sheet.chart
            // A marker belongs to one chart, so another tab can't be
            // coloured by it.
            if case .marker(let markerID) = rule, chart.marker(withID: markerID) == nil { continue }
            chart.setColorRule(rule, restyleCustom: restyleCustom)
            setChart(chart, forSheet: sheet.id)
        }
    }
}
