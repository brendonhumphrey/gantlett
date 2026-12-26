import Foundation
import Testing
@testable import gantlett

/// App Intents (v0.62), and the progress field they led the assistant's
/// language to gain (the port's `assistantSetsProgress` pins the same case).
/// Serialized: the open windows are one registry for the whole app.
@MainActor
@Suite(.serialized)
struct AppIntentsTests {
    /// Build (#1, not in the phase), Phase (#2, a summary), and Child (#3, in it).
    private func progressChart() -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let build = GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 5)
        let phase = GanttItem(kind: .summary, name: "Phase", row: 1, startDay: 0, durationDays: 4)
        var child = GanttItem(kind: .task, name: "Child", row: 2, startDay: 0, durationDays: 4)
        child.parentID = phase.id
        chart.items = [build, phase, child]
        return chart
    }

    @Test func theAssistantSetsProgress() throws {
        let chart = progressChart()
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.progress.utf8))
        var (result, report) = ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
        result.settleDerivedFields()
        #expect(result.named("Build").percentComplete == 60)
        #expect(result.named("Docs").percentComplete == 100)
        #expect(result.named("Phase").percentComplete == 0)
        #expect(report.problems.contains("percentComplete: “Phase” is a summary, whose progress comes from its children"))
        let json = ChartSnapshotEncoder.encode(result).json
        #expect(json.contains(#""percentComplete":60"#) && json.contains(#""percentComplete":100"#))
        #expect(!ChartSnapshotEncoder.encode(chart).json.contains("percentComplete"))
    }

    /// A chart file in a folder of its own, as an intent names a chart that isn't open.
    private func chartFile(_ chart: ChartModel) throws -> (ChartEntity, URL) {
        let url = try TestSupport.temporaryDirectory().appendingPathComponent("Retrofit.gantt")
        try ChartFileFormat.encode(ChartProject(chart: chart)).write(to: url)
        return (ChartEntity(ChartReference(id: ChartReference.file(url), name: "Retrofit")), url)
    }

    private func read(_ url: URL) throws -> ChartModel {
        try ChartFileFormat.decode(Data(contentsOf: url)).activeChart
    }

    private func item(_ name: String, in entity: ChartEntity) throws -> ChartItemEntity {
        let chart = try ChartIntentService.chart(of: entity.id)
        return ChartItemEntity(chartID: entity.id, item: chart.named(name), in: chart)
    }

    /// A chart that isn't open is edited in its file.
    @Test func intentsEditAChartFile() async throws {
        let (entity, url) = try chartFile(progressChart())

        let add = AddTaskIntent()
        add.chart = entity
        add.name = "Test"
        add.durationDays = 3
        add.after = try item("Build", in: entity)
        _ = try await add.perform()
        var chart = try read(url)
        #expect(chart.named("Test").startDay == 5 && chart.named("Test").durationDays == 3)
        #expect(chart.dependencies.contains { $0.fromID == chart.named("Build").id && $0.toID == chart.named("Test").id })

        let milestone = AddMilestoneIntent()
        milestone.chart = entity
        milestone.name = "Launch"
        milestone.date = chart.date(forDay: 10)
        _ = try await milestone.perform()
        chart = try read(url)
        #expect(chart.named("Launch").kind == .milestone && chart.named("Launch").startDay == 10)

        let percent = SetPercentCompleteIntent()
        percent.item = try item("Build", in: entity)
        percent.percent = 40
        _ = try await percent.perform()
        #expect(try read(url).named("Build").percentComplete == 40)

        let onSummary = SetPercentCompleteIntent()
        onSummary.item = try item("Phase", in: entity)
        onSummary.percent = 40
        await #expect(throws: ChartIntentError.self) { try await onSummary.perform() }
    }

    /// Set Baseline, then a shift, makes something slip; the summary and
    /// the export read the file.
    @Test func questionsAndCommandsReadTheChart() async throws {
        let (entity, url) = try chartFile(progressChart())

        let noBaseline = WhatsSlippingIntent()
        noBaseline.chart = entity
        #expect(ChartIntentService.slippingSentence(in: try read(url)).contains("no baseline"))

        let baseline = SetBaselineIntent()
        baseline.chart = entity
        _ = try await baseline.perform()
        #expect(ChartIntentService.slippingSentence(in: try read(url)) == "Nothing is slipping: everything finishes on or before its baseline.")

        let shift = ShiftItemIntent()
        shift.item = try item("Build", in: entity)
        shift.days = 4
        _ = try await shift.perform()
        let chart = try read(url)
        #expect(chart.named("Build").startDay == 4)
        #expect(ChartIntentService.slipping(in: chart)?.map(\.item.name) == ["Build"])
        #expect(ChartIntentService.slippingSentence(in: chart) == "Build is 4 days late.")
        _ = try await noBaseline.perform()

        let shiftSummary = ShiftItemIntent()
        shiftSummary.item = try item("Phase", in: entity)
        shiftSummary.days = 1
        await #expect(throws: ChartIntentError.self) { try await shiftSummary.perform() }

        let sentence = ChartIntentService.summarySentence(of: chart, named: "Retrofit")
        #expect(sentence.hasPrefix("“Retrofit” has 2 tasks, 0 milestones, 1 summary."))

        let csv = String(decoding: try ChartIntentService.export(chart, format: .csv), as: UTF8.self)
        #expect(csv.contains("Build") && csv.contains("Child"))
    }

    /// An open chart is the default, and an intent's edit lands in its
    /// window as one step named for the intent; the item query offers its
    /// schedule items and finds them by name.
    @Test func anOpenChartIsEditedInItsWindow() async throws {
        let document = GanttDocument()
        document.project = ChartProject(chart: progressChart())
        var applied: [String] = []
        let id = UUID()
        OpenCharts.shared.register(id: id, document: document) { project, actionName in
            applied.append(actionName)
            document.project = project
        }
        defer { OpenCharts.shared.unregister(id: id) }
        OpenCharts.shared.activate(id: id)

        let front = try #require(ChartIntentService.defaultChart())
        #expect(front.id == ChartReference.window(id) && front.name == "Untitled")

        let add = AddTaskIntent()
        add.name = "Review"
        add.durationDays = 2
        add.start = document.chart.date(forDay: 7)
        _ = try await add.perform()
        #expect(applied == ["Add Task"])
        #expect(document.chart.named("Review").startDay == 7)

        let suggested = try await ChartItemEntityQuery().suggestedEntities()
        #expect(suggested.map(\.name) == ["Build", "Phase", "Child", "Review"])
        #expect(try await ChartItemEntityQuery().entities(matching: "rev").map(\.name) == ["Review"])
        let resolved = try await ChartItemEntityQuery().entities(for: [suggested[0].id])
        #expect(resolved.first?.name == "Build")

        let level = LevelResourcesIntent()
        level.chart = ChartEntity(front)
        _ = try await level.perform()
        #expect(applied == ["Add Task"]) // nothing allocated, so nothing to level: no step

        OpenCharts.shared.unregister(id: id)
        #expect(throws: ChartIntentError.self) { try ChartIntentService.locate(front.id) }
    }
}
