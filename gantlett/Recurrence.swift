import CoreGraphics
import Foundation

/// How a task or milestone repeats (see docs/spec/recurring.md): how often,
/// and until when. The item is the first occurrence; the rest are worked out
/// from it by `ChartModel.occurrences(of:)`, and never stored.
nonisolated struct Recurrence: Equatable, Sendable {
    enum Unit: String, CaseIterable, Identifiable, Sendable {
        case days, weeks, months
        var id: String { rawValue }
        /// "day", for "every day".
        var singular: String { String(rawValue.dropLast()) }
    }

    enum End: Equatable, Sendable {
        /// The last day one can be due, at its midnight.
        case until(Date)
        /// So many in all, the first included.
        case times(Int)
    }

    static let everyRange = 1...99
    /// The most occurrences there can be, the first included.
    static let limit = 500

    var every: Int
    var unit: Unit
    /// By the month, on the same weekday of it ("the second Tuesday")
    /// rather than the same date.
    var byWeekday: Bool
    var end: End

    init(every: Int = 1, unit: Unit, byWeekday: Bool = false, end: End) {
        self.every = min(max(every, Self.everyRange.lowerBound), Self.everyRange.upperBound)
        self.unit = unit
        self.byWeekday = byWeekday && unit == .months
        self.end = switch end {
        case .until(let date): .until(Calendar.current.startOfDay(for: date))
        case .times(let count): .times(min(max(count, 1), Self.limit))
        }
    }

    // MARK: As words

    /// "every 2 weeks until 2027-03-26", which CSV and the assistant carry.
    var text: String {
        let often = every == 1 ? "every \(unit.singular)" : "every \(every) \(unit.rawValue)"
        let ending = switch end {
        case .until(let date): "until \(Holiday(date: date, name: "").dayString)"
        case .times(let count): "for \(count) \(count == 1 ? "time" : "times")"
        }
        return "\(often)\(byWeekday ? " by weekday" : "") \(ending)"
    }

    /// Reads `text`, and the shorter "weekly until …" and "fortnightly for 6
    /// times". Nil for anything else, an ending left out included.
    init?(text: String) {
        var words = text.lowercased().split(whereSeparator: \.isWhitespace).map(String.init)
        guard let first = words.first else { return nil }
        words.removeFirst()

        var every = 1
        let unit: Unit
        switch first {
        case "daily": unit = .days
        case "weekly": unit = .weeks
        case "fortnightly", "biweekly": (every, unit) = (2, .weeks)
        case "monthly": unit = .months
        case "quarterly": (every, unit) = (3, .months)
        case "every":
            if let count = words.first.flatMap(Int.init) {
                guard Self.everyRange.contains(count) else { return nil }
                every = count
                words.removeFirst()
            }
            guard let named = words.first, let found = Unit.allCases.first(where: { [$0.rawValue, $0.singular].contains(named) })
            else { return nil }
            unit = found
            words.removeFirst()
        default: return nil
        }

        var byWeekday = false
        if words.prefix(2) == ["by", "weekday"] {
            guard unit == .months else { return nil }
            byWeekday = true
            words.removeFirst(2)
        }

        if words.count == 2, words[0] == "until", let date = Holiday.parse(words[1]) {
            self.init(every: every, unit: unit, byWeekday: byWeekday, end: .until(date))
        } else if words.count == 3, words[0] == "for", ["time", "times"].contains(words[2]),
                  let count = Int(words[1]), (1...Self.limit).contains(count) {
            self.init(every: every, unit: unit, byWeekday: byWeekday, end: .times(count))
        } else {
            return nil
        }
    }
}

/// Saved as `{"every": 2, "unit": "weeks", "until": "2027-03-26"}`, or with
/// `"times": 6`, and `"byWeekday": true` only when it is.
nonisolated extension Recurrence: Codable {
    private enum CodingKeys: String, CodingKey { case every, unit, byWeekday, until, times }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        let unitName = try container.decode(String.self, forKey: .unit)
        guard let unit = Unit(rawValue: unitName) else {
            throw DecodingError.dataCorruptedError(forKey: .unit, in: container, debugDescription: "Not a unit: \(unitName)")
        }
        let end: End
        if let text = try container.decodeIfPresent(String.self, forKey: .until), let date = Holiday.parse(text) {
            end = .until(date)
        } else {
            end = .times(try container.decode(Int.self, forKey: .times))
        }
        self.init(every: try container.decodeIfPresent(Int.self, forKey: .every) ?? 1, unit: unit,
                  byWeekday: try container.decodeIfPresent(Bool.self, forKey: .byWeekday) ?? false, end: end)
    }

    func encode(to encoder: Encoder) throws {
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(every, forKey: .every)
        try container.encode(unit.rawValue, forKey: .unit)
        if byWeekday { try container.encode(true, forKey: .byWeekday) }
        switch end {
        case .until(let date): try container.encode(Holiday(date: date, name: "").dayString, forKey: .until)
        case .times(let count): try container.encode(count, forKey: .times)
        }
    }
}

nonisolated extension PrimitiveKind {
    /// The kinds that can repeat.
    var canRepeat: Bool { self == .task || self == .milestone }
}

nonisolated extension GanttItem {
    /// The rule it repeats by, if it's a kind that can.
    var activeRecurrence: Recurrence? { kind.canRepeat ? recurrence : nil }
    var isRepeating: Bool { activeRecurrence != nil }
}

nonisolated extension ChartModel {
    // MARK: - Working them out

    /// Each time `item` happens, in order, as copies of it standing where
    /// they fall, the first being where the item itself is. The progress of
    /// the series is shared out among them from the first. An item that
    /// doesn't repeat is just itself.
    func occurrences(of item: GanttItem) -> [GanttItem] {
        guard let rule = item.activeRecurrence else { return [item] }
        let calendar = Calendar.current
        let chartStart = calendar.startOfDay(for: projectStart)
        func dayIndex(_ date: Date) -> Int {
            calendar.dateComponents([.day], from: chartStart, to: calendar.startOfDay(for: date)).day ?? 0
        }

        let first = Int(item.startDay.rounded(.down))
        let partDay = item.startDay - Double(first)
        let holidays = holidayDays
        func isDayOff(_ day: Int) -> Bool {
            holidays.contains(day) || calendar.isDateInWeekend(date(forDay: Double(day)))
        }
        // Somebody who put the first on a day off meant to.
        let movesOffDaysOff = !isDayOff(first)
        let (limit, lastDue): (Int, Int) = switch rule.end {
        case .times(let count): (count, .max)
        case .until(let date): (Recurrence.limit, dayIndex(date))
        }

        var found = [item]
        // Days off and overlaps can leave some out, so more are tried than kept.
        for step in 1..<(Recurrence.limit * 8) {
            guard found.count < limit, let due = dueDay(step, from: first, rule: rule, dayIndex: dayIndex), due <= lastDue else { break }
            var next = item
            var day = due
            if item.countsWorkingDays {
                day = firstWorkedDay(for: item, onOrAfter: due) ?? due
            } else if movesOffDaysOff {
                while isDayOff(day), day < due + 366 { day += 1 }
            }
            next.startDay = Double(day) + partDay
            next.durationDays = derivedDuration(for: next) ?? item.durationDays
            guard let last = found.last, next.startDay > last.startDay, next.startDay >= last.endDay else { continue }
            found.append(next)
        }

        let done = min(100, max(0, item.percentComplete)) / 100 * Double(found.count)
        for index in found.indices {
            found[index].percentComplete = min(1, max(0, done - Double(index))) * 100
        }
        return found
    }

    /// The day the occurrence `step` after the first is due, before any day
    /// off moves it. Always counted from the first, so the 31st comes back
    /// after a short month.
    private func dueDay(_ step: Int, from first: Int, rule: Recurrence, dayIndex: (Date) -> Int) -> Int? {
        let calendar = Calendar.current
        switch rule.unit {
        case .days: return first + step * rule.every
        case .weeks: return first + step * rule.every * 7
        case .months:
            let start = date(forDay: Double(first))
            guard rule.byWeekday else {
                return calendar.date(byAdding: .month, value: step * rule.every, to: start).map(dayIndex)
            }
            let parts = calendar.dateComponents([.year, .month, .day, .weekday], from: start)
            guard let day = parts.day, let weekday = parts.weekday,
                  let monthStart = calendar.date(from: DateComponents(year: parts.year, month: parts.month, day: 1)),
                  let month = calendar.date(byAdding: .month, value: step * rule.every, to: monthStart) else { return nil }
            let which = (day - 1) / 7
            var offset = (weekday - calendar.component(.weekday, from: month) + 7) % 7 + which * 7
            // A fifth one is the last there is.
            if let length = calendar.range(of: .day, in: .month, for: month)?.count, offset >= length { offset -= 7 }
            return dayIndex(month) + offset
        }
    }

    /// When the last occurrence ends, or the item itself if it doesn't repeat.
    func seriesEnd(of item: GanttItem) -> Double {
        item.isRepeating ? occurrences(of: item).last?.endDay ?? item.endDay : item.endDay
    }

    /// `item` as its own bar is drawn: a series' first occurrence shows only
    /// its own share of the progress.
    func firstOccurrence(of item: GanttItem) -> GanttItem {
        item.isRepeating ? occurrences(of: item)[0] : item
    }

    // MARK: - Changing them

    /// Sets how an item repeats, or stops it with nil.
    mutating func setRecurrence(_ rule: Recurrence?, for id: UUID) {
        guard let index = items.firstIndex(where: { $0.id == id }), items[index].kind.canRepeat else { return }
        items[index].recurrence = rule
        extendEnd(toCoverDay: seriesEnd(of: items[index]))
    }

    /// What an item starts with when it's first made to repeat: until the
    /// plan's last day, or a few times when that's too soon to repeat at all.
    func startingRecurrence(for item: GanttItem, unit: Recurrence.Unit) -> Recurrence {
        let planEnd = items.filter { $0.kind.canRepeat || $0.kind == .summary }.map(\.endDay).max() ?? item.endDay
        let rule = Recurrence(unit: unit, end: .until(date(forDay: ChartModel.lastDayWorked(start: item.startDay, end: planEnd))))
        var trial = item
        trial.recurrence = rule
        return occurrences(of: trial).count > 1 ? rule : Recurrence(unit: unit, end: .times(5))
    }

    /// Makes each occurrence of `ids` an ordinary object of its own, where it
    /// stands. The first keeps the item's identity, and so its links,
    /// baseline, and notes; only it shows its name, unless `numbered`, when
    /// each is named with its number.
    /// A name that didn't fit inside stays before the first: Automatic would
    /// now put it after, under the second.
    mutating func separateOccurrences(of ids: Set<UUID>, numbered: Bool = false) {
        var result: [GanttItem] = []
        let metrics = ChartMetrics.compute(for: self, zoom: 1, rowScale: rowScale)
        for item in items {
            guard ids.contains(item.id), item.isRepeating else {
                result.append(item)
                continue
            }
            let all = occurrences(of: item)
            let namedBefore = !numbered && all.count > 1 && item.kind == .task
                && LabelPlacement(item: item, chart: self, metrics: metrics)?.spot == .before
            for (index, occurrence) in all.enumerated() {
                var separate = occurrence
                separate.recurrence = nil
                if numbered { separate.name = "\(item.name) \(index + 1)" }
                if index > 0 {
                    separate.id = UUID()
                    separate.baselineStart = nil
                    separate.baselineFinish = nil
                    separate.disconnect()
                    if !numbered { separate.labelPosition = .hidden }
                } else if namedBefore {
                    separate.labelPosition = .before
                }
                result.append(separate)
            }
        }
        items = result
    }
}

extension ChartMetrics {
    /// Where `item`'s occurrences after the first are drawn, which every
    /// renderer takes from here.
    func laterOccurrences(of item: GanttItem, in chart: ChartModel) -> [(item: GanttItem, rect: CGRect)] {
        guard item.isRepeating else { return [] }
        return chart.occurrences(of: item).dropFirst().map { ($0, rect(for: $0)) }
    }

    /// Where the last occurrence's shape ends, for a label that goes after
    /// the series. Nil when the item doesn't repeat.
    func seriesEndX(of item: GanttItem, in chart: ChartModel) -> CGFloat? {
        guard item.isRepeating, let last = chart.occurrences(of: item).last else { return nil }
        return rect(for: last).maxX
    }
}
