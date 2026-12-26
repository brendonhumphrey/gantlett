import Foundation

/// The plan at a glance, for the background inspector's Summary group and
/// the assistant's chart state (see the Summary in docs/spec/canvas.md): how many
/// things it holds, who works on it, how much work that is, and how long
/// it runs. Worked out from the chart as it stands, so it's always current.
///
/// Work is counted exactly as the utilisation graph counts demand, so the
/// two agree: each allocated resource contributes one day of itself for
/// every task it's on that day, on the days its own calendar works. The
/// hours of an effort-driven task nobody is on are counted apart, as work
/// not yet staffed, since the graph has nobody to show them against.
nonisolated struct PlanSummary: Equatable, Sendable {
    var tasks = 0
    var milestones = 0
    var summaries = 0
    var resources = 0
    /// The resources' availability added up: people, where a three-person
    /// team counts as three.
    var people: Double = 0
    /// Allocated work over the plan's span, in hours.
    var hours: Double = 0
    /// Hours of effort-driven tasks with nobody allocated.
    var unstaffedHours: Double = 0
    /// The allocated work as people working full time, on average, over
    /// the plan's working days.
    var fullTimeEquivalents: Double = 0
    /// The first day anything starts and the last day anything is worked,
    /// as day offsets; nil for a plan with no schedule items.
    var firstDay: Int?
    var lastDay: Int?
    var calendarDays = 0
    /// Monday to Friday within the span.
    var workingDays = 0
    /// How many items have a deadline, and how many miss theirs.
    var deadlines = 0
    var missedDeadlines = 0

    init() {}

    init(chart: ChartModel) {
        let scheduled = chart.items.filter { $0.kind == .task || $0.kind == .milestone || $0.kind == .summary }
        tasks = scheduled.filter { $0.kind == .task }.count
        milestones = scheduled.filter { $0.kind == .milestone }.count
        summaries = scheduled.filter { $0.kind == .summary }.count
        resources = chart.resources.count
        deadlines = scheduled.filter { $0.deadline != nil }.count
        missedDeadlines = chart.missedDeadlineIDs.count
        people = chart.resources.reduce(0) { $0 + max(0, $1.availability) }

        // The last day worked, not the midnight after it; a milestone
        // falls on its own day.
        let lastDays = scheduled.map { item in
            item.kind == .milestone || item.durationDays <= 0
                ? Int(chart.seriesEnd(of: item).rounded(.down)) : Int(chart.seriesEnd(of: item).rounded(.up)) - 1
        }
        guard let start = scheduled.map(\.startDay).min(), let end = lastDays.max() else { return }
        let first = Int(start.rounded(.down))
        let last = max(first, end)
        firstDay = first
        lastDay = last
        calendarDays = last - first + 1
        let calendar = Calendar.current
        workingDays = (first...last).filter { !calendar.isDateInWeekend(chart.date(forDay: Double($0))) }.count

        // The graph's own series, read over the plan's days. It runs from
        // day zero, so a plan that starts before the project (a negative
        // first day) is counted from the project's start.
        let dayCount = last + 1
        let hoursSeries = chart.resourceUtilization(unit: .hoursPerDay, dayCount: dayCount)
        let fteSeries = chart.resourceUtilization(unit: .fullTimeEquivalents, dayCount: dayCount)
        let span = max(0, first)...max(0, last)
        hours = hoursSeries.days.filter { span.contains($0.day) }.reduce(0) { $0 + $1.total }
        let fteDays = fteSeries.days.filter { span.contains($0.day) }.reduce(0) { $0 + $1.total }
        fullTimeEquivalents = workingDays > 0 ? fteDays / Double(workingDays) : 0

        unstaffedHours = chart.items
            .filter { $0.kind == .task && $0.resourceIDs.isEmpty }
            .compactMap { item in item.allocatedHours.map { $0 * Double(chart.occurrences(of: item).count) } }
            .reduce(0, +)
    }

    /// "21 Sep – 14 Dec 2026", naming the last day worked.
    func spanText(in chart: ChartModel) -> String? {
        guard let firstDay, let lastDay else { return nil }
        let start = chart.date(forDay: Double(firstDay)), finish = chart.date(forDay: Double(lastDay))
        let sameYear = Calendar.current.component(.year, from: start) == Calendar.current.component(.year, from: finish)
        let startText = start.formatted(sameYear ? .dateTime.day().month(.abbreviated)
                                                 : .dateTime.day().month(.abbreviated).year())
        return "\(startText) – \(finish.formatted(.dateTime.day().month(.abbreviated).year()))"
    }

    /// A number as the inspector shows it: whole when it is whole, else to
    /// one decimal place.
    static func format(_ value: Double) -> String {
        let rounded = (value * 10).rounded() / 10
        return rounded == rounded.rounded() ? Int(rounded).formatted() : rounded.formatted(.number.precision(.fractionLength(1)))
    }
}
