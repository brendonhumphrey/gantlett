import SwiftUI

/// What one resource-levelling pass did, so a caller can name the undo
/// step, decide whether there's anything to commit, and say which tasks
/// it couldn't resolve.
nonisolated struct ResourceLevelingOutcome: Equatable, Sendable {
    /// Every item whose start day — or, for an effort-driven task, whose
    /// derived span — the pass actually changed.
    var movedItemIDs: Set<UUID> = []
    /// How many tasks were in scope for the pass to move, whether or not
    /// it ended up moving them.
    var consideredCount: Int = 0
    /// Tasks the pass had to leave double-booked because no day inside
    /// its search horizon could take them. Expected to stay empty in
    /// practice; a non-empty set means the graph will still show a red
    /// hatch after levelling, rather than the pass having silently
    /// pretended to succeed.
    var unresolvedItemIDs: Set<UUID> = []

    var didMoveAnything: Bool { !movedItemIDs.isEmpty }
}

/// Which whole-day columns each resource has already been committed to
/// during a levelling pass. One resource on one day is one task's worth
/// of its time, which is exactly the rule the utilisation graph reads
/// over-allocation by (see `ResourceUtilization.Day.overAllocation`), so
/// "free" here means "not yet booked at all that day" rather than
/// anything that needs summing. Bookings are counted rather than merely
/// recorded, so a task outside the scope that's pushed can give its old
/// days back without freeing a day another task still holds.
nonisolated private struct ResourceDayLedger {
    private var bookings: [UUID: [Int: Int]] = [:]

    func isFree(_ resourceID: UUID, on day: Int) -> Bool {
        (bookings[resourceID]?[day] ?? 0) == 0
    }

    mutating func book(_ resourceID: UUID, on day: Int) {
        bookings[resourceID, default: [:]][day, default: 0] += 1
    }

    mutating func release(_ resourceID: UUID, on day: Int) {
        guard let count = bookings[resourceID]?[day], count > 0 else { return }
        bookings[resourceID]?[day] = count - 1
    }
}

/// Where a levelling pass decided to put one task.
nonisolated private struct ResourceLevelingPlacement {
    var startDay: Double
    var durationDays: Double
    /// False when the search horizon ran out before a clear day turned
    /// up, in which case `startDay` is simply the earliest the task's
    /// predecessors allow and the double-booking stands.
    var isConflictFree: Bool
}

nonisolated extension ChartModel {
    // MARK: - Scope

    /// The tasks a levelling pass is allowed to move, out of `scope`
    /// (the whole chart when that's `nil`).
    ///
    /// Only tasks, and only tasks that carry an allocation: a milestone
    /// or summary has no resource to level (see
    /// `canAllocateResources(to:)`), and a task with nobody on it has no
    /// utilisation to pack, so moving it would rearrange the plan
    /// without answering the question levelling was asked. Those tasks
    /// still act as constraints — anything depending on one is held
    /// behind it exactly as it was. Nor does one that repeats: its time is
    /// set, and the pass works round every occurrence.
    func levelableItemIDs(scope: Set<UUID>? = nil) -> Set<UUID> {
        Set(items.lazy
            .filter { $0.kind == .task && !$0.resourceIDs.isEmpty && !$0.isRepeating && (scope?.contains($0.id) ?? true) }
            .map(\.id))
    }

    // MARK: - Levelling

    /// Repacks the chart's allocated tasks so that no resource is booked
    /// on two tasks at once, and so that each one's utilisation sits as
    /// close to the 100% of availability it could deliver as the plan's
    /// own constraints allow.
    ///
    /// The pass walks every task and milestone in dependency order and
    /// gives each levelable task the *earliest* whole day that its
    /// resources are all still free for the task's whole span. Earliest,
    /// rather than merely legal, is what does the packing: a task only
    /// slides later when somebody on it is already busy, so the troughs
    /// a levelled plan would otherwise leave — a resource idle on
    /// Tuesday while its next job waits until Friday — close up, and the
    /// peaks that ran over capacity flatten down onto it. Under this
    /// model one task is 100% of a resource's day, so "no double-booking
    /// and no idle day in between" *is* 100% utilisation; the graph's
    /// capacity line is what the bars end up sitting on.
    ///
    /// Two bounds keep it from rewriting the plan out from under the
    /// user:
    /// - No task moves earlier than the earliest day anything in scope
    ///   already starts. Packing closes the gaps inside the window the
    ///   plan already occupies; it never drags work back before the
    ///   point the user chose to begin it. Scoped to a selection, that
    ///   window is the selection's own earliest start, so levelling a
    ///   handful of tasks doesn't haul them back to the project start.
    /// - Every relationship is still a floor, on exactly the terms
    ///   `rescheduleAfterMove(of:previousStartDay:previousEndDay:)`
    ///   applies it (via the shared `dependencyFloor(for:)`), so all
    ///   four types survive the repack and existing lag past a floor is
    ///   free to close up like any other slack.
    ///
    /// Tasks *outside* the scope don't move, but they are counted: every
    /// one's resource-days are booked before the pass places anything, so
    /// levelling a selection packs it into the gaps the rest of the plan
    /// leaves rather than colliding with it, even with a task that starts
    /// later than the one being placed. Such a task can still be pushed
    /// later if a levelled predecessor lands past its floor — push-only,
    /// which is the same thing a drag would do to it — and then gives its
    /// old days back and books its new ones.
    ///
    /// Returns what moved; the caller commits the result as one undoable
    /// step (see `ContentView.levelResources(scopedToSelection:)`).
    @discardableResult
    mutating func levelResources(scope: Set<UUID>? = nil) -> ResourceLevelingOutcome {
        let movable = levelableItemIDs(scope: scope)
        var outcome = ResourceLevelingOutcome(consideredCount: movable.count)
        guard let windowStart = items.lazy.filter({ movable.contains($0.id) }).map(\.startDay).min() else {
            return outcome
        }

        let horizon = levelingHorizon()
        var ledger = ResourceDayLedger()
        // Weekdays are resolved through `date(forDay:)` rather than
        // day-index arithmetic, matching how the graph reads a day's
        // working status, and cached because the placement search asks
        // about the same handful of days over and over.
        var weekdays: [Int: Int] = [:]

        // Everything that won't move is booked up front, so a task placed
        // early in the pass sees the days a later, out-of-scope task holds.
        for item in items where !movable.contains(item.id) {
            bookDemand(of: item, into: &ledger, weekdays: &weekdays)
        }

        for id in levelingOrder() {
            guard let index = items.firstIndex(where: { $0.id == id }) else { continue }
            let previousStartDay = items[index].startDay
            let previousDurationDays = items[index].durationDays
            let before = items[index]
            let floor = dependencyFloor(for: items[index])

            if movable.contains(id) {
                let placement = levelingPlacement(for: items[index],
                                                  notEarlierThan: max(windowStart, floor ?? windowStart),
                                                  horizon: horizon, ledger: ledger, weekdays: &weekdays)
                items[index].startDay = placement.startDay
                items[index].durationDays = placement.durationDays
                if !placement.isConflictFree { outcome.unresolvedItemIDs.insert(id) }
            } else if let floor, items[index].startDay < floor {
                // Push-only, exactly as `rescheduleAfterMove` would: a
                // task outside the scope keeps the day it was given, but
                // it can't stay ahead of a predecessor levelling pushed
                // past it.
                items[index].startDay = floor
                if let derived = derivedDuration(for: items[index]) {
                    items[index].durationDays = derived
                }
            }

            let moved = items[index].startDay != previousStartDay || items[index].durationDays != previousDurationDays
            if moved { outcome.movedItemIDs.insert(id) }
            if movable.contains(id) {
                bookDemand(of: items[index], into: &ledger, weekdays: &weekdays)
            } else if moved {
                // Booked up front where it was; now it's somewhere else.
                bookDemand(of: before, into: &ledger, weekdays: &weekdays, releasing: true)
                bookDemand(of: items[index], into: &ledger, weekdays: &weekdays)
            }
        }

        // Packing generally shortens a plan, but a chart that was over-
        // allocated end to end gets longer, and a task pushed past the
        // project end would otherwise land off the page.
        if let latestEnd = items.map({ seriesEnd(of: $0) }).max() {
            extendEnd(toCoverDay: latestEnd)
        }
        return outcome
    }

    /// One task's levelled position: the earliest whole day at or after
    /// `lowerBound` where none of its resources is already booked on any
    /// day the task would need them.
    ///
    /// Whole days, because the packing is read off the utilisation
    /// graph's day columns and a task parked half a column over books a
    /// day it barely uses (see `demandDays(startDay:durationDays:)`).
    /// The task's span is re-derived at each candidate rather than
    /// carried along, since an effort-driven task's calendar span
    /// depends on the weekday it starts on — the same reason
    /// `recomputeEffortDrivenDurations()` has to iterate.
    private func levelingPlacement(for item: GanttItem, notEarlierThan lowerBound: Double, horizon: Int,
                                   ledger: ResourceDayLedger,
                                   weekdays: inout [Int: Int]) -> ResourceLevelingPlacement {
        let firstCandidate = lowerBound.rounded(.up)
        let resources = levelingResources(of: item)
        let workingWeekdays = resources.reduce(into: Set<Int>()) { $0.formUnion($1.workCalendar.workingWeekdays) }
        var probe = item

        for offset in 0...max(0, horizon) {
            probe.startDay = firstCandidate + Double(offset)
            probe.durationDays = derivedDuration(for: probe) ?? item.durationDays
            let days = demandDays(startDay: probe.startDay, durationDays: probe.durationDays)
            // A start nobody on the task works is never the right day to
            // begin: it buys no progress and only pads the span. Skipped
            // only when the allocation does work *some* day, since an
            // allocation that works none has no better day to hold out
            // for (and no demand to clash with either).
            if !workingWeekdays.isEmpty, let firstDay = days.first {
                let weekdayIndex = weekday(forDay: firstDay, cache: &weekdays)
                // Nobody on it works that day: their calendars, a holiday, or leave.
                if !resources.contains(where: { resource in
                    resource.workCalendar.isWorkingDay(weekdayIndex) && !leaveDays(of: resource).contains(firstDay)
                }) {
                    continue
                }
            }
            if !hasLevelingConflict(days: days, resources: resources, ledger: ledger, weekdays: &weekdays) {
                return ResourceLevelingPlacement(startDay: probe.startDay,
                                                 durationDays: probe.durationDays,
                                                 isConflictFree: true)
            }
        }

        // Nothing inside the horizon could take it. Leave it as early as
        // its predecessors allow and let the graph keep showing the
        // clash, rather than parking it at an arbitrary distant day.
        probe.startDay = firstCandidate
        probe.durationDays = derivedDuration(for: probe) ?? item.durationDays
        return ResourceLevelingPlacement(startDay: probe.startDay,
                                         durationDays: probe.durationDays,
                                         isConflictFree: false)
    }

    /// Whether any resource on the task is already booked on a day the
    /// task needs it — checked only on days that resource's own work
    /// calendar covers, since a weekend inside a span asks nothing of
    /// anybody and so can't clash.
    private func hasLevelingConflict(days: Range<Int>, resources: [Resource], ledger: ResourceDayLedger,
                                     weekdays: inout [Int: Int]) -> Bool {
        for day in days {
            let weekdayIndex = weekday(forDay: day, cache: &weekdays)
            for resource in resources where resource.workCalendar.isWorkingDay(weekdayIndex)
                && !leaveDays(of: resource).contains(day) {
                if !ledger.isFree(resource.id, on: day) { return true }
            }
        }
        return false
    }

    /// Books every resource-day `item` asks for, so the tasks placed
    /// after it see the time as taken, or with `releasing` gives them back.
    private func bookDemand(of item: GanttItem, into ledger: inout ResourceDayLedger,
                            weekdays: inout [Int: Int], releasing: Bool = false) {
        let resources = levelingResources(of: item)
        guard !resources.isEmpty else { return }
        for day in occurrences(of: item).flatMap({ demandDays(startDay: $0.startDay, durationDays: $0.durationDays) }) {
            let weekdayIndex = weekday(forDay: day, cache: &weekdays)
            for resource in resources where resource.workCalendar.isWorkingDay(weekdayIndex)
                && !leaveDays(of: resource).contains(day) {
                if releasing { ledger.release(resource.id, on: day) } else { ledger.book(resource.id, on: day) }
            }
        }
    }

    /// `item`'s allocation as real resources, with duplicates dropped —
    /// a resource named twice on one task is still one task's worth of
    /// its time, the same `Set` the utilisation graph counts through.
    private func levelingResources(of item: GanttItem) -> [Resource] {
        guard item.kind == .task else { return [] }
        return Set(item.resourceIDs).compactMap { resource(withID: $0) }
    }

    /// The whole-day columns a span occupies, by the same day-midpoint
    /// test `resourceUtilization(unit:dayCount:)` counts a day's demand
    /// with, so the levelling pass and the graph can never disagree
    /// about which days a task is asking for.
    func demandDays(startDay: Double, durationDays: Double) -> Range<Int> {
        let first = Int((startDay - 0.5).rounded(.up))
        let end = Int((startDay + durationDays - 0.5).rounded(.up))
        return first..<max(first, end)
    }

    /// The weekday index of a day column, memoized in `cache`.
    /// The weekday of whole day `day`, or 0 (a weekday no calendar works)
    /// on one of the chart's holidays, so levelling neither books nor starts
    /// a task on a holiday.
    private func weekday(forDay day: Int, cache: inout [Int: Int]) -> Int {
        if let cached = cache[day] { return cached }
        let weekday = holidayDays.contains(day) ? 0 : Calendar.current.component(.weekday, from: date(forDay: Double(day)))
        cache[day] = weekday
        return weekday
    }

    /// Every task and milestone, ordered so nothing is placed before a
    /// predecessor it depends on — which is what lets the pass read each
    /// item's dependency floor off positions that are already final
    /// instead of iterating to a fixed point.
    ///
    /// Among the items whose predecessors are all placed, the one the
    /// plan already starts earliest goes first, so levelling honours the
    /// running order the user drew rather than inventing its own.
    private func levelingOrder() -> [UUID] {
        let scheduled = items
            .filter { $0.kind == .task || $0.kind == .milestone }
            .sorted(by: Self.levelingPriority)
        var waitingOn = Dictionary(uniqueKeysWithValues: scheduled.map { ($0.id, 0) })
        for dependency in dependencies
        where waitingOn[dependency.fromID] != nil && waitingOn[dependency.toID] != nil {
            waitingOn[dependency.toID, default: 0] += 1
        }

        var order: [UUID] = []
        order.reserveCapacity(scheduled.count)
        while order.count < scheduled.count {
            // The highest-priority item with nothing left waiting on it;
            // a placed item is dropped from `waitingOn` so it can't be
            // picked twice.
            guard let next = scheduled.first(where: { waitingOn[$0.id] == 0 }) else { break }
            waitingOn[next.id] = nil
            order.append(next.id)
            for dependency in dependencies where dependency.fromID == next.id {
                if waitingOn[dependency.toID] != nil { waitingOn[dependency.toID]! -= 1 }
            }
        }
        // A cycle — which `addDependency` refuses to create — would
        // leave items stuck above zero. Append them in priority order so
        // a malformed chart is levelled imperfectly rather than having
        // tasks silently dropped from the pass.
        order.append(contentsOf: scheduled.lazy.filter { waitingOn[$0.id] != nil }.map(\.id))
        return order
    }

    /// Which task gets to claim its days first: the one the plan already
    /// starts earlier, then the longer one (a long task is the harder
    /// one to fit, so it picks its window before short ones fill the
    /// gaps), then the higher one on the chart, then by id so a pass
    /// over the same chart always produces the same packing.
    private static func levelingPriority(_ a: GanttItem, _ b: GanttItem) -> Bool {
        if a.startDay != b.startDay { return a.startDay < b.startDay }
        if a.durationDays != b.durationDays { return a.durationDays > b.durationDays }
        if a.row != b.row { return a.row < b.row }
        return a.id.uuidString < b.id.uuidString
    }

    /// How far past its earliest possible start a task may be pushed
    /// while looking for a clear day: the chart's own span plus every
    /// task's worth of work, the worst case being every task queued end
    /// to end behind one over-subscribed resource. Capped so that a
    /// pathological chart can't leave the pass grinding.
    private func levelingHorizon() -> Int {
        let earliest = items.map(\.startDay).min() ?? 0
        let latest = items.map(\.endDay).max() ?? 0
        let totalWork = items.lazy.filter { $0.kind == .task }.reduce(0.0) { $0 + max(0, $1.durationDays) }
        return min(20_000, Int((max(0, latest - earliest) + totalWork).rounded(.up)) + 64)
    }
}

// MARK: - Menu commands

/// The focused document window's levelling entry points, `nil` where
/// there's nothing in that scope to level.
nonisolated struct ResourceLevelingActions {
    var levelChart: (() -> Void)?
    var levelSelection: (() -> Void)?
}

private struct ResourceLevelingKey: FocusedValueKey {
    typealias Value = ResourceLevelingActions
}

extension FocusedValues {
    var resourceLeveling: ResourceLevelingActions? {
        get { self[ResourceLevelingKey.self] }
        set { self[ResourceLevelingKey.self] = newValue }
    }
}

/// The Edit menu's two levelling commands, wired to whichever document
/// window currently has focus — the same `FocusedValues` bridge
/// `CopyChartMenuCommand` and `PrintMenuCommand` use, since `.commands`
/// in `MyApp` sits outside any one window's view hierarchy and can't
/// otherwise reach its chart.
struct ResourceLevelingMenuCommands: View {
    @FocusedValue(\.resourceLeveling) private var actions

    var body: some View {
        Group {
            Button("Level Resources") { actions?.levelChart?() }
                .keyboardShortcut("l", modifiers: [.command, .option])
                .disabled(actions?.levelChart == nil)
            Button("Level Selected Tasks") { actions?.levelSelection?() }
                .keyboardShortcut("l", modifiers: [.command, .option, .shift])
                .disabled(actions?.levelSelection == nil)
        }
    }
}
