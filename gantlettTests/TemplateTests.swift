import Foundation
import Testing
@testable import gantlett

/// Templates: starting a chart from one, what's left out, the folder they
/// live in, and the ones built in (see docs/spec/templates.md).
@MainActor
struct TemplateTests {
    /// A library in a folder of its own, removed afterwards.
    private func withLibrary(_ body: (TemplateLibrary) throws -> Void) throws {
        let folder = try TestSupport.temporaryDirectory()
        defer { try? FileManager.default.removeItem(at: folder) }
        try body(TemplateLibrary(directory: folder.appendingPathComponent("Templates")))
    }

    /// A two-week plan from Monday 21 September 2026, with a run behind it.
    private func plan() -> ChartProject {
        var chart = ChartModel(projectStart: TestSupport.monday, projectEnd: TestSupport.day(2026, 10, 19))
        var ana = Resource(name: "Ana")
        ana.leave = [LeavePeriod(from: TestSupport.day(2026, 10, 1), to: TestSupport.day(2026, 10, 2))]
        ana.external = ExternalReference(connection: UUID(), kind: "user", id: "7")
        chart.resources = [ana]
        var phase = GanttItem(kind: .summary, name: "Phase", row: 0, startDay: 0, durationDays: 5)
        phase.collapsed = true
        var build = GanttItem(kind: .task, name: "Build", row: 1, startDay: 0, durationDays: 5)
        build.parentID = phase.id
        build.resourceIDs = [ana.id]
        build.percentComplete = 60
        build.notes = "Two parts"
        build.locked = true
        build.deadline = TestSupport.day(2026, 9, 25)
        build.external = ExternalReference(connection: UUID(), kind: "issue", id: "42")
        let done = GanttItem(kind: .milestone, name: "Done", row: 2, startDay: 7, durationDays: 0)
        chart.items = [phase, build, done]
        chart.dependencies = [Dependency(fromID: build.id, toID: done.id)]
        chart.settleDerivedFields()
        chart.setBaseline()
        chart.showsBaseline = true
        var project = ChartProject(chart: chart)
        project.connections = [Connection(kind: "gitlab")]
        return project
    }

    // MARK: - Dates

    @Test func everyDateMovesByWholeWeeksIntoTheWeekChosen() {
        var project = plan()
        project.activeChart.page.fixedDate = TestSupport.day(2026, 9, 23)
        // A Thursday, eight weeks on, and a Sunday, three weeks back.
        for (chosen, start, deadline, fixed) in [
            (TestSupport.day(2026, 11, 19), TestSupport.day(2026, 11, 16), TestSupport.day(2026, 11, 20), TestSupport.day(2026, 11, 18)),
            (TestSupport.day(2026, 9, 6), TestSupport.day(2026, 8, 31), TestSupport.day(2026, 9, 4), TestSupport.day(2026, 9, 2)),
        ] {
            let chart = project.newChart(inWeekOf: chosen).activeChart
            #expect(chart.projectStart == start)
            #expect(chart.projectDurationDays == 28)
            #expect(chart.named("Build").deadline == deadline)
            #expect(chart.page.fixedDate == fixed)
            #expect(chart.named("Build").startDay == 0 && chart.named("Build").durationDays == 5)
            #expect(chart.named("Done").startDay == 7)
        }
    }

    @Test func aPageStartingMidweekKeepsItsWeekday() {
        var chart = ChartModel(projectStart: TestSupport.day(2026, 9, 23))
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 3)]
        let started = ChartProject(chart: chart).newChart(inWeekOf: TestSupport.day(2027, 1, 4)).activeChart
        #expect(started.projectStart == TestSupport.day(2027, 1, 6))
    }

    @Test func theSameWeekMovesNothing() {
        #expect(plan().newChart(inWeekOf: TestSupport.day(2026, 9, 27)).activeChart.projectStart == TestSupport.monday)
    }

    @Test func clockChangesMoveNothingByADay() {
        // Half the year either way crosses one wherever there are any.
        for date in [TestSupport.day(2027, 1, 13), TestSupport.day(2027, 4, 14), TestSupport.day(2027, 7, 14), TestSupport.day(2027, 10, 13)] {
            let chart = plan().newChart(inWeekOf: date).activeChart
            #expect(chart.projectStart == Calendar.current.date(byAdding: .day, value: -2, to: date))
            #expect(chart.projectDurationDays == 28)
            #expect(chart.named("Build").deadline == Calendar.current.date(byAdding: .day, value: 2, to: date))
        }
    }

    @Test func tabsKeepTheirDistance() {
        var project = plan()
        let first = project.activeSheetID
        let second = project.addSheet()
        var later = ChartModel(projectStart: TestSupport.day(2026, 10, 14))
        later.items = [GanttItem(kind: .task, name: "Later", row: 0, startDay: 0, durationDays: 2)]
        project.setChart(later, forSheet: second)
        let started = project.newChart(inWeekOf: TestSupport.day(2027, 2, 1))
        #expect(started.sheet(withID: first)?.chart.projectStart == TestSupport.day(2027, 2, 1))
        #expect(started.sheet(withID: second)?.chart.projectStart == TestSupport.day(2027, 2, 24))
        #expect(started.activeSheetID == second)
    }

    @Test func holidaysStayAndWorkSettlesRoundThem() {
        var project = plan()
        project.activeChart.holidays = [Holiday(date: TestSupport.day(2026, 12, 25), name: "Christmas Day")]
        let chart = project.newChart(inWeekOf: TestSupport.day(2026, 12, 21)).activeChart
        #expect(chart.holidays.map(\.date) == [TestSupport.day(2026, 12, 25)])
        // Five working days over Christmas finish on the Monday, and the
        // milestone after them follows.
        #expect(chart.named("Build").workDays == 5)
        #expect(chart.named("Build").endDay == 8)
        #expect(chart.named("Done").startDay >= 8)
    }

    // MARK: - Leaving out

    private func expectNoRecord(_ project: ChartProject) {
        let chart = project.activeChart
        #expect(project.connections.isEmpty)
        #expect(!chart.hasBaseline && chart.baselineSetAt == nil && !chart.showsBaseline)
        #expect(chart.items.allSatisfy { $0.percentComplete == 0 && $0.external == nil })
        #expect(chart.resources.allSatisfy { $0.leave.isEmpty && $0.external == nil })
    }

    @Test func savingLeavesOutTheRecordAndKeepsThePlan() throws {
        try withLibrary { library in
            let original = plan()
            try library.save(original, as: "Ours")
            #expect(original.activeChart.named("Build").percentComplete == 60)
            let saved = try #require(library.templates().first).project
            expectNoRecord(saved)
            let build = saved.activeChart.named("Build"), before = original.activeChart
            #expect(build.notes == "Two parts" && build.isLocked && build.deadline == TestSupport.day(2026, 9, 25))
            #expect(build.resourceIDs == before.resources.map(\.id))
            #expect(saved.activeChart.named("Phase").isCollapsed)
            #expect(saved.activeChart.dependencies == before.dependencies)
            #expect(saved.activeChart.theme == before.theme)
        }
    }

    @Test func aFilePutInTheFolderByHandLosesItsRecordToo() throws {
        try withLibrary { library in
            try FileManager.default.createDirectory(at: library.directory, withIntermediateDirectories: true)
            try ChartFileFormat.encode(plan()).write(to: library.directory.appendingPathComponent("Dropped in.gantt"))
            let template = try #require(library.templates().first)
            #expect(template.name == "Dropped in" && !template.isBuiltIn)
            expectNoRecord(template.project.newChart(inWeekOf: TestSupport.monday))
        }
    }

    @Test func unknownKeysSurviveButAnUnreadableConnectionDoesNot() throws {
        var json = try #require(JSONSerialization.jsonObject(with: ChartFileFormat.encode(plan())) as? [String: Any])
        json["fromLater"] = "kept"
        json["connections"] = "not a list"
        let project = try ChartFileFormat.decode(JSONSerialization.data(withJSONObject: json)).withoutRecord()
        let written = try #require(JSONSerialization.jsonObject(with: ChartFileFormat.encode(project)) as? [String: Any])
        #expect(written["fromLater"] as? String == "kept")
        #expect(written["connections"] == nil)
    }

    // MARK: - The library

    @Test func savingReplacingRenamingAndRemoving() throws {
        try withLibrary { library in
            #expect(library.templates().isEmpty)
            try library.save(plan(), as: "  Zebra ")
            try library.save(plan(), as: "acme")
            #expect(library.templates().map(\.name) == ["acme", "Zebra"])

            #expect(library.existingName(for: "ACME") == "acme")
            var changed = plan()
            changed.renameSheet(id: changed.activeSheetID, to: "Changed")
            try library.save(changed, as: "Acme")
            #expect(library.templates().map(\.name) == ["Acme", "Zebra"])
            #expect(library.templates().first?.project.activeSheet.name == "Changed")

            #expect(throws: TemplateLibrary.SaveError.nameInUse("Zebra")) { try library.rename("Acme", to: "zebra") }
            try library.rename("Acme", to: "ACME")
            #expect(library.templates().map(\.name) == ["ACME", "Zebra"])
            try library.rename("Zebra", to: "House plan")
            #expect(library.templates().map(\.name) == ["ACME", "House plan"])
            try library.remove("ACME")
            #expect(library.templates().map(\.name) == ["House plan"])
            #expect(throws: TemplateLibrary.SaveError.notFound) { try library.remove("ACME") }
        }
    }

    @Test func namesThatCantBeUsed() throws {
        try withLibrary { library in
            #expect(throws: TemplateLibrary.SaveError.emptyName) { try library.save(plan(), as: "  ") }
            #expect(throws: TemplateLibrary.SaveError.builtInName("Simple Project")) { try library.save(plan(), as: "simple project") }
            #expect(library.templates().isEmpty)
            try #expect(library.save(plan(), as: "Q1/Q2: plan") == "Q1-Q2- plan")
            try #expect(library.save(plan(), as: ".hidden") == "-hidden")
            #expect(library.templates().map(\.name).sorted() == ["-hidden", "Q1-Q2- plan"])
            #expect(library.existingName(for: "Q1/Q2: plan") == "Q1-Q2- plan")
            #expect(TemplateLibrary.SaveError.builtInName("Event").errorDescription == "“Event” is one of the built-in templates. Choose another name.")
        }
    }

    @Test func aFileThatDoesntReadIsLeftOut() throws {
        try withLibrary { library in
            try library.save(plan(), as: "Good")
            try Data("not a chart".utf8).write(to: library.directory.appendingPathComponent("Bad.gantt"))
            try Data(#"{"formatVersion": 999}"#.utf8).write(to: library.directory.appendingPathComponent("Later.gantt"))
            try Data("notes".utf8).write(to: library.directory.appendingPathComponent("Readme.txt"))
            #expect(library.templates().map(\.name) == ["Good"])
            // It's still in the way of its name.
            #expect(library.existingName(for: "later") == "Later")
        }
    }

    // MARK: - The built-in ones

    @Test func everyBuiltInIsReadyToUse() throws {
        let templates = TemplateLibrary.builtIn()
        #expect(templates.map(\.name) == ["Simple Project", "Product Launch", "Software Release", "Event", "Roadmap"])
        for template in templates {
            #expect(template.isBuiltIn)
            #expect(template.project.activeChart.projectStart == TestSupport.day(2026, 1, 5), "\(template.name)")
            let project = template.project.newChart(inWeekOf: TestSupport.day(2027, 3, 3))
            #expect(project.sheets.count == 1 && project.activeSheet.name == template.name)
            let chart = project.activeChart
            #expect(chart.projectStart == TestSupport.day(2027, 3, 1))
            #expect((10...20).contains(chart.items.count))
            #expect(chart.resources.isEmpty)
            #expect(chart.items.allSatisfy { $0.startDay >= 0 && $0.endDay <= chart.projectDurationDays && $0.row < chart.rowCount })
            #expect(chart.missedDeadlineIDs.isEmpty)
            #expect(chart.dependencies.allSatisfy { (chart.lagDays(of: $0) ?? -1) >= 0 })
            #expect(DesignReview(chart: chart).findings.map(\.detail) == [], "\(template.name)")
        }
    }

    // MARK: - A new chart

    @Test func editingAChartLeavesItsTemplateAlone() throws {
        try withLibrary { library in
            try library.save(plan(), as: "Ours")
            let template = try #require(library.templates().first)
            let file = try Data(contentsOf: template.url)
            let document = GanttDocument()
            document.project = template.project.newChart(inWeekOf: TestSupport.day(2027, 3, 1))
            document.chart.items.removeAll()
            #expect(document.configuration == nil && document.savedSheets == nil)
            try #expect(Data(contentsOf: template.url) == file)
        }
    }

    @Test func aChartWaitsForOneNewDocumentAndNotForLong() {
        let now = Date.now
        TemplateStart.expect(.init(project: plan(), templateName: "Ours"), at: now)
        #expect(TemplateStart.take(at: now.addingTimeInterval(1))?.templateName == "Ours")
        #expect(TemplateStart.take(at: now.addingTimeInterval(1)) == nil)
        TemplateStart.expect(.init(project: plan(), templateName: "Ours"), at: now)
        #expect(TemplateStart.take(at: now.addingTimeInterval(60)) == nil)
    }
}
