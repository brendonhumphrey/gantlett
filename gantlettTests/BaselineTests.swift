import Foundation
import Testing
@testable import gantlett

/// Keeping several baselines and choosing which to compare against (see
/// docs/spec/baselines.md). What one baseline records and how slip is read
/// from it is in `OverviewTests`.
struct BaselineTests {
    private static let firstSet = TestSupport.day(2026, 9, 21), secondSet = TestSupport.day(2026, 10, 5)

    /// "Build" planned for five days as "Kickoff", then replanned two days
    /// later as "Replan", which is the one compared.
    private static func replanned() -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var build = GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 5)
        chart.items = [build, GanttItem(kind: .milestone, name: "Launch", row: 1, startDay: 10, durationDays: 0)]
        chart.addBaseline(named: "Kickoff", at: firstSet)
        build.startDay = 2
        chart.items[0].startDay = 2
        chart.addBaseline(named: "Replan", at: secondSet)
        return chart
    }

    private func finishVariance(_ chart: ChartModel, _ name: String = "Build") -> Double? {
        chart.baselineVariance(for: chart.named(name))?.finish
    }

    @Test func aChartsOnlyBaselineIsSavedAsItAlwaysWas() throws {
        var chart = Self.replanned()
        chart.clearBaseline()
        chart.clearBaseline()
        #expect(!chart.hasBaseline && chart.baselines.isEmpty && chart.baselineSetAt == nil)
        chart.addBaseline(at: Self.firstSet)
        #expect(chart.hasBaseline && chart.baselines.isEmpty)
        #expect(chart.allBaselines.map(\.name) == ["Baseline"])
        let saved = try #require(JSONSerialization.jsonObject(with: JSONEncoder().encode(chart)) as? [String: Any])
        #expect(saved["baselines"] == nil)
    }

    @Test func addingOneKeepsTheOthers() {
        var chart = Self.replanned()
        #expect(chart.allBaselines.map(\.name) == ["Kickoff", "Replan"])
        #expect(chart.comparedBaseline?.name == "Replan")
        #expect(finishVariance(chart) == 0)
        let before = chart

        chart.compareBaseline(chart.allBaselines[0].id)
        #expect(chart.comparedBaseline?.name == "Kickoff" && chart.baselineSetAt == Self.firstSet)
        #expect(finishVariance(chart) == 2)
        #expect(chart.allBaselines.map(\.name) == ["Kickoff", "Replan"])  // the order they were added

        // Back again, with nothing lost on the way.
        chart.compareBaseline(chart.allBaselines[1].id)
        #expect(chart == before)
    }

    @Test func updatingChangesOnlyTheOneCompared() {
        var chart = Self.replanned()
        chart.items[0].startDay = 4
        chart.setBaseline(at: TestSupport.day(2026, 10, 12))
        #expect(finishVariance(chart) == 0)
        chart.compareBaseline(chart.allBaselines[0].id)
        #expect(finishVariance(chart) == 4)
    }

    @Test func workAddedLaterHasNoneInTheEarlierBaseline() {
        var chart = Self.replanned()
        chart.items.append(GanttItem(kind: .task, name: "Extra", row: 2, startDay: 3, durationDays: 1))
        chart.addBaseline(at: TestSupport.day(2026, 10, 12))
        #expect(chart.comparedBaseline?.name == "Baseline 3")
        #expect(finishVariance(chart, "Extra") == 0)
        chart.compareBaseline(chart.allBaselines[0].id)
        #expect(finishVariance(chart, "Extra") == nil)
    }

    @Test func clearingComparesWithTheLatestLeft() {
        var chart = Self.replanned()
        chart.addBaseline(at: TestSupport.day(2026, 10, 12))
        chart.compareBaseline(chart.allBaselines[0].id)
        chart.clearBaseline()
        #expect(chart.allBaselines.map(\.name) == ["Replan", "Baseline 3"])
        #expect(chart.comparedBaseline?.name == "Baseline 3")

        // One not compared goes without disturbing the one that is.
        chart.removeBaseline(chart.allBaselines[0].id)
        #expect(chart.allBaselines.map(\.name) == ["Baseline 3"])
        // Clearing some items leaves the baseline for the rest.
        chart.clearBaseline(for: [chart.items[0].id])
        #expect(finishVariance(chart) == nil && finishVariance(chart, "Launch") == 0)
    }

    @Test func namesStayApart() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 5)]
        chart.setBaseline()
        chart.addBaseline()
        #expect(chart.allBaselines.map(\.name) == ["Baseline 1", "Baseline 2"])
        chart.renameBaseline(chart.allBaselines[0].id, to: "baseline 2")
        #expect(chart.allBaselines.map(\.name) == ["baseline 3", "Baseline 2"])
        chart.renameBaseline(chart.allBaselines[0].id, to: "   ")
        #expect(chart.allBaselines[0].name == "baseline 3")
        chart.addBaseline(named: "Kickoff")
        chart.addBaseline(named: "Kickoff")
        #expect(chart.allBaselines.map(\.name) == ["baseline 3", "Baseline 2", "Kickoff", "Kickoff 2"])
        #expect(chart.baseline(named: " KICKOFF ")?.name == "Kickoff")
    }

    @Test func theOnlyOneCanBeNamed() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 5)]
        chart.setBaseline(at: Self.firstSet)
        chart.renameBaseline(chart.allBaselines[0].id, to: "Kickoff")
        #expect(chart.allBaselines.map(\.name) == ["Kickoff"])
        #expect(chart.baselineSetAt == Self.firstSet && finishVariance(chart) == 0)
    }

    // MARK: Commands

    @Test func commandsAreOneStepAndShowTheBaseline() throws {
        var chart = Self.replanned()
        let first = chart.allBaselines[0].id, second = chart.allBaselines[1].id
        #expect(ChartCommand.compareBaseline(UUID()).run(on: chart) == nil)
        let compared = try #require(ChartCommand.compareBaseline(first).run(on: chart))
        #expect(compared.actionName == "Compare Baseline" && compared.chart.showsBaseline)
        #expect(ChartCommand.compareBaseline(first).run(on: compared.chart) == nil)
        let deleted = try #require(ChartCommand.deleteBaseline(second).run(on: compared.chart))
        #expect(deleted.chart.allBaselines.map(\.name) == ["Kickoff"])
        chart.items = []
        #expect(ChartCommand.addBaseline(name: nil, scope: nil).run(on: chart) == nil)
    }

    // MARK: The file

    @Test func theyAreSavedWithTheChart() throws {
        let chart = Self.replanned()
        #expect(try JSONDecoder().decode(ChartModel.self, from: JSONEncoder().encode(chart)) == chart)
    }

    private func edited(_ chart: ChartModel, _ change: (inout [String: Any]) -> Void) throws -> ChartModel {
        var json = try #require(JSONSerialization.jsonObject(with: JSONEncoder().encode(chart)) as? [String: Any])
        change(&json)
        return try JSONDecoder().decode(ChartModel.self, from: JSONSerialization.data(withJSONObject: json))
    }

    /// An app that knows of one baseline sees the one compared, and leaves
    /// the others in the file.
    @Test func anEarlierAppsClearingLeavesTheOthers() throws {
        let chart = try edited(Self.replanned()) { json in
            json["baselineSetAt"] = nil
            json["items"] = (json["items"] as? [[String: Any]])?.map { item in
                item.filter { $0.key != "baselineStart" && $0.key != "baselineFinish" }
            }
        }
        #expect(chart.allBaselines.map(\.name) == ["Kickoff"])
        #expect(finishVariance(chart) == 2)
    }

    @Test func aFileWithNoneMarkedComparedIsRepaired() throws {
        let chart = try edited(Self.replanned()) { json in
            json["baselines"] = (json["baselines"] as? [[String: Any]])?.filter { $0["items"] != nil }
        }
        #expect(chart.allBaselines.map(\.name) == ["Baseline", "Kickoff"])
        #expect(chart.comparedBaseline?.name == "Baseline" && finishVariance(chart) == 0)
    }

    @Test func aLaterBuildsKeysAreKept() throws {
        let chart = try edited(Self.replanned()) { json in
            json["baselines"] = (json["baselines"] as? [[String: Any]])?.map { $0.merging(["later": "kept"]) { $1 } }
        }
        var moved = chart
        moved.compareBaseline(chart.allBaselines[0].id)
        let json = try #require(JSONSerialization.jsonObject(with: JSONEncoder().encode(moved)) as? [String: Any])
        #expect((json["baselines"] as? [[String: Any]])?.compactMap { $0["later"] as? String } == ["kept", "kept"])
    }

    @Test func aTemplateHasNone() throws {
        let project = ChartProject(chart: Self.replanned()).withoutRecord()
        #expect(project.activeChart.allBaselines.isEmpty)
    }

    // MARK: Interchange

    /// The one compared is MS Project's baseline 0, and the others follow.
    @Test func mspdiCarriesThemAll() throws {
        let data = try ChartInterchange.encode(Self.replanned(), format: .mspdi)
        var chart = try ChartInterchange.chart(from: MSPDIInterchange.read(data))
        #expect(chart.allBaselines.map(\.name) == ["Baseline", "Baseline 1"])
        #expect(finishVariance(chart) == 0)
        chart.compareBaseline(chart.allBaselines[1].id)
        #expect(finishVariance(chart) == 2)
        #expect(finishVariance(chart, "Launch") == 0)
    }

    @Test func csvCarriesTheOneCompared() throws {
        let data = try ChartInterchange.encode(Self.replanned(), format: .csv)
        let chart = try ChartInterchange.chart(from: CSVInterchange.read(data))
        #expect(chart.allBaselines.map(\.name) == ["Baseline"] && finishVariance(chart) == 0)
    }

    // MARK: The assistant

    private func apply(_ operations: String, to chart: ChartModel) throws -> (chart: ChartModel, report: ApplyReport) {
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(#"{"summary":"","operations":[\#(operations)]}"#.utf8))
        return ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
    }

    @Test func theAssistantIsToldOfThemAll() {
        var chart = Self.replanned()
        #expect(ChartSnapshotEncoder.encode(chart).json.contains(
            #""baselines":[{"name":"Kickoff","set":"2026-09-21"},{"compared":true,"name":"Replan","set":"2026-10-05"}]"#))
        // A chart with just the one reads as it always did.
        chart.clearBaseline()
        chart.clearBaseline()
        chart.setBaseline()
        #expect(!ChartSnapshotEncoder.encode(chart).json.contains(#""baselines""#))
    }

    @Test func theAssistantKeepsSeveral() throws {
        var chart = Self.replanned()
        chart.items[0].startDay = 5

        var result = try apply(#"{"op":"setBaseline","name":"Rescue plan"}"#, to: chart)
        #expect(result.report.problems.isEmpty)
        #expect(result.chart.allBaselines.map(\.name) == ["Kickoff", "Replan", "Rescue plan"])
        #expect(result.chart.comparedBaseline?.name == "Rescue plan" && result.chart.showsBaseline)

        // One it has is updated, not added again.
        result = try apply(#"{"op":"setBaseline","name":"kickoff"}"#, to: chart)
        #expect(result.chart.allBaselines.map(\.name) == ["Kickoff", "Replan"])
        #expect(result.chart.comparedBaseline?.name == "Kickoff" && finishVariance(result.chart) == 0)

        result = try apply(#"{"op":"compareBaseline","name":"Kickoff"}"#, to: chart)
        #expect(finishVariance(result.chart) == 5)

        result = try apply(#"{"op":"clearBaseline","name":"Kickoff"}"#, to: chart)
        #expect(result.chart.allBaselines.map(\.name) == ["Replan"])

        // Comparing with the one compared only shows it, so there's nothing to do once it's shown.
        #expect(try apply(#"{"op":"compareBaseline","name":"Replan"}"#, to: chart).chart.showsBaseline)
        chart.showsBaseline = true
        for operation in [#"{"op":"compareBaseline","name":"Nope"}"#, #"{"op":"compareBaseline"}"#,
                          #"{"op":"clearBaseline","name":"Nope"}"#, #"{"op":"clearBaseline","name":"Kickoff","items":["Build"]}"#,
                          #"{"op":"compareBaseline","name":"Replan"}"#] {
            result = try apply(operation, to: chart)
            #expect(result.report.skipped == 1 && result.report.problems.count == 1, "\(operation)")
        }
    }
}
