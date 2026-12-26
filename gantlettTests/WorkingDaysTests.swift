import Foundation
import Testing
@testable import gantlett

/// Working days for allocated tasks, and a chart's holidays (v0.66). The
/// port's working-day tests pin the same cases, from Monday 21 September 2026.
@MainActor
struct WorkingDaysTests {
    private func settled(_ chart: ChartModel) -> ChartModel {
        var chart = chart
        chart.settleDerivedFields()
        return chart
    }

    private func holiday(_ month: Int, _ day: Int, _ name: String = "Holiday") -> Holiday {
        Holiday(date: TestSupport.day(2026, month, day), name: name)
    }

    /// A five-day task from Thursday is five working days once it has
    /// resources: seven calendar days over the weekend, eight with a
    /// Monday holiday. Losing its resources keeps the span it has.
    @Test func allocatedTasksCountWorkingDays() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let task = chart.place(3, 5)
        chart = settled(chart)
        #expect(chart[task].durationDays == 5 && chart[task].workDays == nil)

        chart.setResources([ana], on: task)
        chart = settled(chart)
        #expect(chart[task].workDays == 5 && chart[task].durationDays == 7)

        chart.holidays = [holiday(9, 28, "Show day")]
        chart = settled(chart)
        #expect(chart[task].durationDays == 8)

        chart.setResources([], on: task)
        chart = settled(chart)
        #expect(chart[task].durationDays == 8 && chart[task].workDays == nil)
    }

    @Test func movingAWorkingDayTaskRederivesItsSpan() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let task = chart.place(3, 5)
        chart.setResources([ana], on: task)
        chart = settled(chart)
        #expect(chart[task].durationDays == 7)
        var moved = chart[task]
        moved.startDay = 0
        chart.update(moved)
        chart = settled(chart)
        #expect(chart[task].durationDays == 5 && chart[task].workDays == 5)
    }

    /// A file saved before working days reads an allocated task's duration
    /// as working days as it opens, and what's linked after it moves on.
    @Test func anOlderFileIsReadAsWorkingDays() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let task = chart.place(3, 5)
        let next = chart.place(8, 2, row: 1)
        chart.setResources([ana], on: task)
        chart.dependencies = [Dependency(fromID: task, toID: next)]
        #expect(chart[task].workDays == nil)
        let data = try ChartFileFormat.encode(ChartProject(chart: chart))
        #expect(!String(decoding: data, as: UTF8.self).contains("workDays"))

        let opened = try ChartFileFormat.decode(data).activeChart
        #expect(opened[task].workDays == 5 && opened[task].durationDays == 7)
        #expect(opened[next].startDay >= 10)
    }

    @Test func effortDrivenTasksSkipHolidays() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let task = chart.place(0, 1)
        chart.setResources([ana], on: task)
        var item = chart[task]
        item.allocatedHours = 40
        chart.update(item)
        chart.holidays = [holiday(9, 23)]
        chart = settled(chart)
        #expect(chart[task].durationDays == 8 && chart[task].workDays == nil)
    }

    /// Nobody works a holiday: the graph counts no demand or capacity on
    /// it, and levelling doesn't start a task there.
    @Test func holidaysAreDaysOff() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let task = chart.place(3, 5)
        chart.setResources([ana], on: task)
        chart.holidays = [holiday(9, 28)]
        chart = settled(chart)
        let usage = chart.resourceUtilization(unit: .hoursPerDay, dayCount: 14)
        #expect(usage.days[7].capacity == 0 && usage.days[7].total == 0)
        #expect(usage.days[8].total == 8)

        var levelling = ChartModel(projectStart: TestSupport.monday)
        let sam = levelling.addResource(name: "Sam")
        let first = levelling.place(0, 1), second = levelling.place(0, 1, row: 1)
        levelling.setResources([sam], on: first)
        levelling.setResources([sam], on: second)
        levelling.holidays = [holiday(9, 22)]
        levelling = settled(levelling)
        levelling.levelResources()
        #expect(Set([levelling[first].startDay, levelling[second].startDay]) == [0, 2])
    }

    @Test func theAssistantSeesAndSetsWorkingTime() throws {
        let chart = ChartModel(projectStart: TestSupport.monday)
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.workingDays.utf8))
        var (result, report) = ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
        result.settleDerivedFields()
        #expect(report.problems.isEmpty)
        let fitOut = result.named("Fit-out")
        #expect(fitOut.workDays == 5 && fitOut.durationDays == 8)
        let json = ChartSnapshotEncoder.encode(result).json
        #expect(json.contains(#""spanDays":8"#))
        #expect(json.contains(#""holidays":[{"date":"2026-09-28","name":"Show day"}]"#))
        #expect(ChartOperationDescriber.describe(batch.operations, in: chart, handles: ChartHandleTable(chart: chart)).first
                == "Set the holidays: 1 day")

        let cleared = try JSONDecoder().decode(OperationBatch.self, from: Data(#"{"operations":[{"op":"setHolidays","holidays":[]}]}"#.utf8))
        #expect(ChartOperationApplier.apply(cleared.operations, to: result, handles: ChartHandleTable(chart: result)).chart.holidays.isEmpty)
        let bad = try JSONDecoder().decode(OperationBatch.self, from: Data(#"{"operations":[{"op":"setHolidays","holidays":[{"date":"28/9","name":"x"},{"date":"2026-12-25","name":"Christmas Day"}]}]}"#.utf8))
        let partly = ChartOperationApplier.apply(bad.operations, to: result, handles: ChartHandleTable(chart: result))
        #expect(partly.chart.holidays.map(\.name) == ["Christmas Day"])
        #expect(partly.report.problems.first == "setHolidays: '28/9' isn't a yyyy-MM-dd date, so it was left out")
    }

    /// A move reaches what's downstream once: an item reachable by two
    /// paths moves by the change, not twice it.
    @Test func aRescheduleMovesEachSuccessorOnce() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 2), b = chart.place(2, 2, row: 1), c = chart.place(2, 2, row: 2), d = chart.place(4, 2, row: 3)
        chart.dependencies = [Dependency(fromID: a, toID: b), Dependency(fromID: a, toID: c),
                              Dependency(fromID: b, toID: d), Dependency(fromID: c, toID: d)]
        var moved = chart[a]
        moved.startDay = 3
        chart.update(moved)
        chart.rescheduleAfterMove(of: a, previousStartDay: 0, previousEndDay: 2)
        #expect(chart[b].startDay == 5 && chart[c].startDay == 5 && chart[d].startDay == 7)
    }

    /// The sample reads its allocated tasks as working days on opening, as
    /// the port does (its working-day tests pin the same two figures).
    @Test func theSampleOpensInWorkingDays() throws {
        let chart = try TestSupport.sample().activeChart
        let working = chart.items.filter(\.isWorkingDayTask)
        #expect(working.count == 140)
        // Since v0.68 no working-day task starts on a day off: those that did
        // lose the weekend from their spans, and the chains after them move.
        #expect(working.reduce(0) { $0 + $1.durationDays } == 1323)
        #expect(chart.items.map(\.endDay).max() == 413)
    }

    @Test func holidaysAndWorkingDaysAreSaved() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.holidays = [holiday(12, 25, "Christmas Day")]
        let plain = chart.place(0, 3)
        chart = settled(chart)
        let data = try ChartFileFormat.encode(ChartProject(chart: chart))
        let text = String(decoding: data, as: UTF8.self)
        #expect(text.contains("2026-12-25") && !text.contains("workDays"))
        let reopened = try ChartFileFormat.decode(data).activeChart
        #expect(reopened.holidays == chart.holidays)
        #expect(reopened[plain].workDays == nil)
    }
}
