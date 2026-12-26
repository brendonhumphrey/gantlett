import Foundation
import Testing
@testable import gantlett

/// Resource leave (v0.67). The port's leave tests pin the same cases, from
/// Monday 21 September 2026.
@MainActor
struct ResourceLeaveTests {
    private func settled(_ chart: ChartModel) -> ChartModel {
        var chart = chart
        chart.settleDerivedFields()
        return chart
    }

    private func leave(_ fromDay: Int, _ toDay: Int, _ note: String = "") -> LeavePeriod {
        LeavePeriod(from: TestSupport.day(2026, 9, fromDay), to: TestSupport.day(2026, 9, toDay), note: note)
    }

    @Test func theAssistantGivesLeave() throws {
        let chart = ChartModel(projectStart: TestSupport.monday)
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.leave.utf8))
        var (result, report) = ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
        result.settleDerivedFields()
        #expect(report.problems.isEmpty)
        #expect(result.named("Fit-out").workDays == 5 && result.named("Fit-out").durationDays == 9)
        #expect(ChartSnapshotEncoder.encode(result).json.contains(#""leave":[{"from":"2026-09-28","note":"Conference","to":"2026-09-29"}]"#)
                || ChartSnapshotEncoder.encode(result).json.contains(#""leave":[{"from":"2026-09-28","to":"2026-09-29","note":"Conference"}]"#))

        let handles = ChartHandleTable(chart: result)
        let cleared = try JSONDecoder().decode(OperationBatch.self, from: Data(#"{"operations":[{"op":"updateResource","ref":"@1","leave":[]}]}"#.utf8))
        var clearedChart = ChartOperationApplier.apply(cleared.operations, to: result, handles: handles).chart
        clearedChart.settleDerivedFields()
        #expect(clearedChart.resources[0].leave.isEmpty && clearedChart.named("Fit-out").durationDays == 7)

        let mixed = try JSONDecoder().decode(OperationBatch.self, from: Data(#"""
            {"operations":[{"op":"updateResource","ref":"@1","leave":[{"from":"soon","to":"2026-10-01"},{"from":"2026-10-09","to":"2026-10-05","note":"Back to front"}]}]}
            """#.utf8))
        let partly = ChartOperationApplier.apply(mixed.operations, to: result, handles: handles)
        #expect(partly.report.problems.first == "leave: 'soon' isn't a yyyy-MM-dd date, so that period was left out")
        let kept = try #require(partly.chart.resources[0].leave.first)
        #expect(partly.chart.resources[0].leave.count == 1 && kept.from < kept.to)
    }

    /// A task counts a day when anybody on it works: someone else on it
    /// keeps it moving while one of them is away.
    @Test func leaveStretchesOnlyWhenEveryoneIsAway() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let ben = chart.addResource(name: "Ben")
        chart.resources[0].leave = [leave(28, 29)]
        let task = chart.place(3, 5)
        chart.setResources([ana], on: task)
        chart = settled(chart)
        #expect(chart[task].durationDays == 9)
        chart.setResources([ana, ben], on: task)
        chart = settled(chart)
        #expect(chart[task].durationDays == 7)
    }

    @Test func leaveIsNeitherDemandNorCapacity() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        chart.resources[0].leave = [leave(28, 29)]
        let task = chart.place(3, 5)
        chart.setResources([ana], on: task)
        chart = settled(chart)
        let usage = chart.resourceUtilization(unit: .hoursPerDay, dayCount: 14)
        #expect(usage.days[7].capacity == 0 && usage.days[7].total == 0)
        #expect(usage.days[9].total == 8)

        var levelling = ChartModel(projectStart: TestSupport.monday)
        let sam = levelling.addResource(name: "Sam")
        levelling.resources[0].leave = [leave(22, 22)]
        let first = levelling.place(0, 1), second = levelling.place(0, 1, row: 1)
        levelling.setResources([sam], on: first)
        levelling.setResources([sam], on: second)
        levelling = settled(levelling)
        levelling.levelResources()
        #expect(Set([levelling[first].startDay, levelling[second].startDay]) == [0, 2])
    }

    @Test func leaveIsSaved() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        _ = chart.addResource(name: "Ana")
        _ = chart.addResource(name: "Ben")
        chart.resources[0].leave = [leave(28, 29, "Conference")]
        let data = try ChartFileFormat.encode(ChartProject(chart: chart))
        let reopened = try ChartFileFormat.decode(data).activeChart
        #expect(reopened.resources[0].leave == chart.resources[0].leave)
        let ben = String(decoding: try JSONEncoder().encode(chart.resources[1]), as: UTF8.self)
        #expect(!ben.contains("leave"))
    }
}
