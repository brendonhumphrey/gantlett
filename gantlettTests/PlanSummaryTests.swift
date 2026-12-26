import Foundation
import Testing
@testable import gantlett

/// The plan summary in the chart inspector and the assistant's chart state.
/// The port's `summary*` tests pin the same cases.
@MainActor
struct PlanSummaryTests {
    /// From Monday 21 September 2026: Alice (full time) on Build, Monday to
    /// Friday, and on Review, Wednesday to Friday of the same week; a
    /// three-person team on Fit-out the week after; 16 hours of effort-driven
    /// Commissioning nobody is on yet; a phase; and Handover on the third
    /// Wednesday.
    private func chart() -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let alice = Resource(name: "Alice")
        let team = Resource(name: "Fit-out crew", availability: 3)
        chart.resources = [alice, team]
        var build = GanttItem(kind: .task, name: "Build", row: 1, startDay: 0, durationDays: 5)
        build.resourceIDs = [alice.id]
        var review = GanttItem(kind: .task, name: "Review", row: 2, startDay: 2, durationDays: 3)
        review.resourceIDs = [alice.id]
        var fitOut = GanttItem(kind: .task, name: "Fit-out", row: 3, startDay: 7, durationDays: 5)
        fitOut.resourceIDs = [team.id]
        var commissioning = GanttItem(kind: .task, name: "Commissioning", row: 4, startDay: 14, durationDays: 2)
        commissioning.allocatedHours = 16
        chart.items = [GanttItem(kind: .summary, name: "Phase 1", row: 0, startDay: 0, durationDays: 12),
                       build, review, fitOut, commissioning,
                       GanttItem(kind: .milestone, name: "Handover", row: 5, startDay: 16, durationDays: 0),
                       GanttItem(kind: .text, name: "A note", row: 6, startDay: 30, durationDays: 3)]
        return chart
    }

    @Test func theSummaryCountsThePlan() {
        let summary = PlanSummary(chart: chart())
        #expect(summary.tasks == 4 && summary.milestones == 1 && summary.summaries == 1)
        #expect(summary.resources == 2 && summary.people == 4)
    }

    /// Work is what the resource graph counts: a day of each resource per
    /// task it's on, double-booking included, and hours nobody is on apart.
    @Test func workIsCountedAsTheResourceGraphCountsIt() {
        let chart = chart()
        let summary = PlanSummary(chart: chart)
        #expect(summary.hours == 40 + 24 + 120)
        #expect(summary.unstaffedHours == 16)
        let graph = chart.resourceUtilization(unit: .hoursPerDay, dayCount: 17)
        #expect(summary.hours == graph.days.reduce(0) { $0 + $1.total })
        // 23 person-days over 13 working days.
        #expect(abs(summary.fullTimeEquivalents - 23.0 / 13.0) < 0.0001)
    }

    /// The span runs from the first start to the last day worked, with
    /// decorations left out, and names the milestone's own day.
    @Test func theSpanNamesTheLastDayWorked() {
        let chart = chart()
        let summary = PlanSummary(chart: chart)
        #expect(summary.firstDay == 0 && summary.lastDay == 16)
        #expect(summary.calendarDays == 17 && summary.workingDays == 13)
        let format = Date.FormatStyle.dateTime.day().month(.abbreviated)
        let finish = TestSupport.day(2026, 10, 7).formatted(format.year())
        #expect(summary.spanText(in: chart) == "\(TestSupport.monday.formatted(format)) – \(finish)")
    }

    @Test func anEmptyPlanHasNothingScheduled() {
        let summary = PlanSummary(chart: ChartModel(projectStart: TestSupport.monday))
        #expect(summary.tasks == 0 && summary.firstDay == nil && summary.hours == 0 && summary.fullTimeEquivalents == 0)
        #expect(summary.spanText(in: ChartModel()) == nil)
    }

    /// The assistant sees the same figures.
    @Test func theAssistantSeesTheSummary() {
        let json = ChartSnapshotEncoder.encode(chart()).json
        #expect(json.contains(#""summary":{"#))
        #expect(json.contains(#""hours":184"#))
        #expect(json.contains(#""unstaffedHours":16"#))
        #expect(json.contains(#""fte":1.77"#))
        #expect(json.contains(#""workingDays":13"#))
    }
}
