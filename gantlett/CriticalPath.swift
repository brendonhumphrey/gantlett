import SwiftUI

/// Which items and relationships can't slip without the plan finishing
/// later or a deadline being missed, and how far every other task and
/// milestone could.
///
/// Gantlett's chart is manually placed rather than auto-scheduled: every
/// item sits where the user put it, and a dependency is only ever a
/// "no earlier than" floor (see `ChartModel.dependencyFloor(for:)`). So
/// there is no forward pass to run — the items' own positions already
/// *are* the early schedule — and the analysis is the backward half of
/// the classic critical-path method alone: working back from the
/// project's finish, the latest each item could start without pushing
/// anything that finishes the plan later. The gap between that and
/// where it actually starts is its total slack, and an item with none
/// is critical.
///
/// Only tasks and milestones take part, being the only kinds a
/// dependency can join (`GanttItem.isConnectable`). A summary's span is
/// a rollup of its children's rather than something that can slip on
/// its own, and the decorations aren't schedule at all.
nonisolated struct CriticalPathAnalysis: Equatable, Sendable {
    /// Total slack in days for every task and milestone: how far it
    /// could start later without moving the project's finish or missing
    /// a deadline. Negative where a deadline is already missed, or a
    /// relationship violated — which removing a dependency or importing
    /// a file can leave behind, since neither reschedules — and such an
    /// item counts as critical, being already past the point where
    /// slipping costs something.
    var slackDays: [UUID: Double] = [:]
    /// The items whose slack is counted in working days (v0.68): tasks
    /// with resources or hours, for which only the days somebody on them
    /// works are room to slip.
    var workingDaySlackIDs: Set<UUID> = []
    /// The tasks and milestones with no slack.
    var criticalItemIDs: Set<UUID> = []
    /// The relationships the critical path runs along: both ends
    /// critical, *and* the predecessor hard up against this particular
    /// constraint. Two critical items linked by a dependency with a gap
    /// in it are critical because of some other route, and drawing that
    /// link red would trace a path the schedule doesn't actually follow.
    var criticalDependencyIDs: Set<UUID> = []
    /// The day the last task or milestone finishes — what "the project's
    /// finish" means above — or `nil` for a chart with neither.
    var finishDay: Double?

    /// Slack at or below this counts as none. Items are placed on whole
    /// days, so this only has to absorb floating-point residue from the
    /// arithmetic, not a fraction of a day anybody meant.
    static let tolerance = 1e-6

    /// The one red every renderer outlines the critical path in, so the
    /// canvas, Copy Chart, and print can't drift apart over it.
    static let highlightColor = ItemColor(red: 0.86, green: 0.16, blue: 0.14, opacity: 1)
    /// How far that red outline stands proud of a critical task's bar or
    /// milestone's triangle, again shared by every renderer.
    static let haloWidth: CGFloat = 2.5

    func isCritical(_ id: UUID) -> Bool { criticalItemIDs.contains(id) }
    func isCritical(dependency id: UUID) -> Bool { criticalDependencyIDs.contains(id) }
    func slack(for id: UUID) -> Double? { slackDays[id] }

    /// The path as it's outlined with summaries collapsed: one speaks for
    /// the critical work folded away in it, and a link standing for several
    /// is critical if any of them is.
    func asSeen(through folding: Folding) -> CriticalPathAnalysis {
        var seen = self
        for (id, summary) in folding.hiddenIn where isCritical(id) { seen.criticalItemIDs.insert(summary) }
        for (lead, others) in folding.mergedInto where others.contains(where: isCritical(dependency:)) {
            seen.criticalDependencyIDs.insert(lead)
        }
        return seen
    }
}

nonisolated extension ChartModel {
    /// Runs the critical-path analysis over the chart as it stands. Cheap
    /// enough — one topological sort and one pass over the dependencies —
    /// to recompute on every render rather than cache.
    func criticalPathAnalysis() -> CriticalPathAnalysis {
        let scheduled = items.filter(\.isConnectable)
        guard let finishDay = scheduled.map(\.endDay).max() else { return CriticalPathAnalysis() }
        let byID = Dictionary(uniqueKeysWithValues: scheduled.map { ($0.id, $0) })
        let links = dependencies.filter { byID[$0.fromID] != nil && byID[$0.toID] != nil }
        let outgoing = Dictionary(grouping: links, by: \.fromID)
        let incoming = Dictionary(grouping: links, by: \.toID)

        // Successors before predecessors, so each item's late start can
        // be read straight off its successors' already-final ones.
        // `addDependency` refuses cycles, but an imported file isn't held
        // to that; anything on one never drains out of the sort and is
        // simply left unanalysed rather than looping.
        var remainingSuccessors = Dictionary(uniqueKeysWithValues: scheduled.map { ($0.id, 0) })
        for link in links { remainingSuccessors[link.fromID, default: 0] += 1 }
        var ready = scheduled.filter { remainingSuccessors[$0.id] == 0 }.map(\.id)
        var lateStart: [UUID: Double] = [:]
        var constraintOnPredecessor: [UUID: Double] = [:]
        let deadlines = deadlineLatestStarts()

        while let id = ready.popLast() {
            guard let item = byID[id] else { continue }
            // With nothing downstream, the only limits are the project's
            // own finish, everything having to be done by the time the
            // last thing is, and any deadline.
            var latest = finishDay - item.durationDays
            if let deadline = deadlines[id] { latest = min(latest, deadline) }
            for link in outgoing[id] ?? [] {
                guard let successor = byID[link.toID], let successorLateStart = lateStart[link.toID] else { continue }
                let limit = Self.latestPredecessorStart(predecessor: item, successor: successor,
                                                        successorLateStart: successorLateStart, type: link.type)
                constraintOnPredecessor[link.id] = limit
                latest = min(latest, limit)
            }
            lateStart[id] = latest
            for link in incoming[id] ?? [] {
                remainingSuccessors[link.fromID, default: 0] -= 1
                if remainingSuccessors[link.fromID] == 0 { ready.append(link.fromID) }
            }
        }

        var analysis = CriticalPathAnalysis(finishDay: finishDay)
        for (id, latest) in lateStart {
            guard let item = byID[id] else { continue }
            let slack = workingSlack(for: item, calendarSlack: latest - item.startDay)
            analysis.slackDays[id] = slack
            if item.countsWorkingDays { analysis.workingDaySlackIDs.insert(id) }
            if slack <= CriticalPathAnalysis.tolerance { analysis.criticalItemIDs.insert(id) }
        }
        for link in links {
            guard analysis.isCritical(link.fromID), analysis.isCritical(link.toID),
                  let predecessor = byID[link.fromID], let limit = constraintOnPredecessor[link.id]
            else { continue }
            if workingSlack(for: predecessor, calendarSlack: limit - predecessor.startDay) <= CriticalPathAnalysis.tolerance {
                analysis.criticalDependencyIDs.insert(link.id)
            }
        }
        return analysis
    }

    /// `calendarSlack` as the days somebody on `item` works within it, for a
    /// task counted in working days; otherwise unchanged. A task finishing
    /// on a Friday before a Monday successor has two days of calendar slack
    /// but none it could use, the weekend being nobody's working time.
    private func workingSlack(for item: GanttItem, calendarSlack: Double) -> Double {
        guard item.countsWorkingDays else { return calendarSlack }
        let whole = Int((calendarSlack + CriticalPathAnalysis.tolerance).rounded(.down))
        guard whole > 0 else { return min(calendarSlack, 0) }
        return Double(workedDays(for: item, from: Int(item.endDay.rounded(.up)), count: whole))
    }

    /// The latest `predecessor` can start without pushing `successor`
    /// past `successorLateStart` under a relationship of `type` — the
    /// backward-pass mirror of `earliestStart(for:under:)`, reducing
    /// every type to a single "no later than" start day the same way that
    /// reduces every type to a "no earlier than" one.
    private static func latestPredecessorStart(predecessor: GanttItem, successor: GanttItem,
                                               successorLateStart: Double, type: DependencyType) -> Double {
        // The successor's anchored end, at the latest it can be.
        let successorDay = type.successorAnchor == .start
            ? successorLateStart
            : successorLateStart + successor.durationDays
        // The predecessor's anchored end may not pass that, so walk it
        // back to a start when the relationship measures from its finish.
        return type.predecessorAnchor == .start
            ? successorDay
            : successorDay - predecessor.durationDays
    }
}
