import Foundation
import Testing
@testable import gantlett

/// Importing a file again (`docs/spec/external-ids.md`, "Merging an import"), on the workbooks in
/// `samples/excel` and on tables both platforms' tests share word for word.
@MainActor
struct FileImportTests {
    nonisolated private static let header = "ID,Name,Type,Outline Level,Start,Finish,Work (hours),% Complete,Resources,Predecessors,Notes,Baseline Start,Baseline Finish,Deadline,Marker: Late,Marker: Risk (Low / High),Marker note: Risk\n"
    nonisolated private static let table = header + """
        1,Phase,Summary,1,2026-01-05,2026-01-16,,,,,,,,,,,
        2,Design,Task,2,2026-01-05,2026-01-09,,10,Alice,,First,2026-01-05,2026-01-08,2026-01-20,,Low,Why
        3,Build,Task,2,2026-01-12,2026-01-16,,0,Bob,2FS,,,,,,,
        4,Ship,Milestone,1,2026-01-19,2026-01-19,,0,,3FS,,,,,,,
        """

    /// A document with a file imported into it, and importing others.
    private struct Fixture {
        var project = ChartProject(chart: ChartModel(projectStart: TestSupport.monday))
        var connection: UUID!

        init(_ data: Data = Data(table.utf8), _ format: ChartInterchangeFormat = .csv, name: String = "Plan.csv") throws {
            let plan = try ChartInterchange.plan(from: data, format: format)
            connection = try #require(FileImport.replace(&project, sheet: project.activeSheetID, with: plan, fileName: name) as UUID?)
        }

        var chart: ChartModel { project.activeChart }

        @discardableResult
        mutating func update(_ csv: String) throws -> FileImport.Result { try update(Data(csv.utf8), .csv) }
        @discardableResult
        mutating func update(_ data: Data, _ format: ChartInterchangeFormat) throws -> FileImport.Result {
            FileImport.update(&project, sheet: project.activeSheetID, connection: connection, with: try ChartInterchange.plan(from: data, format: format), fileName: "Plan.csv")
        }
        /// An edit, settled as the window settles one.
        mutating func edit(_ change: (inout ChartModel) -> Void) {
            let before = project
            var chart = project.activeChart
            change(&chart)
            chart.settleDerivedFields()
            project.activeChart = chart
            project.settleDismissed(since: before)
        }
        mutating func edit(_ name: String, _ change: (inout GanttItem) -> Void) {
            edit { chart in
                var item = chart.named(name)
                change(&item)
                chart.update(item)
            }
        }
        func values(_ name: String) -> [String: JSONValue] {
            FileImport.values(of: chart.named(name), in: chart) { [connection] in $0.external?.connection == connection ? $0.external?.id : nil }
        }
        func span(_ name: String) -> [String] { ["start", "finish"].map { values(name)[$0]?.string ?? "" } }
    }

    // MARK: The workbooks

    @Test func importingRemembersTheRowsAndNothingAboutTheMachine() throws {
        let fixture = try Fixture(ExcelImportTests.workbook("plan"), .xlsx, name: "plan.xlsx")
        let connection = try #require(FileImport.connection(on: fixture.project.activeSheetID, in: fixture.project))
        #expect(connection.name == "plan.xlsx" && FileImport.sheetName(of: connection) == "Plan" && fixture.project.connections.count == 1)
        #expect(fixture.chart.items.allSatisfy { $0.external?.kind == "row" })
        #expect(fixture.chart.named("Prototype").external?.id == "3")
        #expect(fixture.values("Prototype")["predecessors"] == .array([.string("2FS")]))
        #expect(fixture.values("Prototype")["parent"] == .string("1"))
        let data = try ChartFileFormat.encode(fixture.project)
        #expect(try ChartFileFormat.decode(data) == fixture.project)
        #expect(!String(decoding: data, as: UTF8.self).contains("/samples/"))
    }

    @Test(arguments: ["plan", "plan-libreoffice", "plan-changed"])
    func theSameFileAgainChangesNothing(_ name: String) throws {
        var fixture = try Fixture(ExcelImportTests.workbook(name), .xlsx)
        let before = fixture.project
        let result = try fixture.update(ExcelImportTests.workbook(name), .xlsx)
        #expect(result == FileImport.Result() && fixture.project == before)
    }

    @Test func aChangedWorkbookUpdatesTheChart() throws {
        var fixture = try Fixture(ExcelImportTests.workbook("plan"), .xlsx)
        // Work done on the chart since.
        fixture.edit("Research") { $0.notes = "Mine"; $0.isLocked = true }
        fixture.edit("Prototype") { $0.workDays = 6 } // to the 19th, and the file to the 20th
        fixture.edit { chart in
            var mine = GanttItem(kind: .task, name: "My own", row: chart.items.map(\.row).max()! + 1, startDay: 3, durationDays: 2)
            mine.notes = "Not from the file"
            chart.items.append(mine)
        }
        let mine = fixture.chart.named("My own"), rows = fixture.chart.items.map(\.row)
        let result = try fixture.update(ExcelImportTests.workbook("plan-changed"), .xlsx)
        let chart = fixture.chart
        func ids(_ names: String...) -> Set<UUID> { Set(names.map { chart.named($0).id }) }
        #expect(Set(result.updated) == ids("User research", "Prototype", "Implement", "Launch"))
        #expect(Set(result.added) == ids("Train support") && Set(result.missing) == ids("Write help") && !result.looksDifferent)
        // What lengthening it carried along gives way too, and is said with it.
        #expect(Set(result.overrides.map { "\(chart.item(withID: $0.item)!.name) \($0.field)" }) == ["Prototype finish", "Implement start", "Implement finish", "Launch start", "Launch finish"])
        #expect(result.overrides.filter { $0.item == chart.named("Prototype").id } == [FileImport.Override(item: chart.named("Prototype").id, field: "finish", chart: .string("2026-01-19"), file: .string("2026-01-20"))])

        #expect(chart.named("User research").notes == "Mine" && chart.named("User research").isLocked)
        #expect(fixture.span("Prototype") == ["2026-01-12", "2026-01-20"] && chart.named("Prototype").percentComplete == 100)
        #expect(fixture.span("Implement") == ["2026-01-21", "2026-02-06"])
        #expect(chart.assignedResources(for: chart.named("Implement")).map(\.name) == ["Bob"])
        #expect(chart.named("Launch").kind == .milestone && fixture.span("Launch") == ["2026-02-09", "2026-02-09"])
        #expect(fixture.values("Launch")["predecessors"] == .array([.string("5FS"), .string("8FS")]))
        #expect(chart.named("Train support").parentID == chart.named("Build").id)
        #expect(chart.named("Train support").row == chart.named("Implement").row + 1) // beneath the row above it
        #expect(chart.named("Write help").external?.notFound == true && chart.named("Write help").parentID == chart.named("Build").id)
        let kept = chart.named("My own")
        #expect(kept.id == mine.id && kept.notes == mine.notes && kept.startDay == mine.startDay && kept.external == nil)
        #expect(chart.items.count == rows.count + 1 && Set(chart.items.map(\.row)).count == chart.items.count) // nothing covered

        // It's all agreed now, and the row that went can come back.
        let before = fixture.project
        #expect(try fixture.update(ExcelImportTests.workbook("plan-changed"), .xlsx).missing == result.missing)
        #expect(fixture.project == before)
        #expect(try fixture.update(ExcelImportTests.workbook("plan"), .xlsx).missing == [chart.named("Train support").id])
        #expect(fixture.chart.named("Write help").external?.notFound == false)
    }

    // MARK: The settling table

    /// Every field, with what the file says next and what the person made it instead.
    private static let fields: [(field: String, row: String, now: String, file: JSONValue, edit: @MainActor (inout ChartModel) -> Void)] = {
        func change(_ edit: @escaping (inout GanttItem) -> Void) -> @MainActor (inout ChartModel) -> Void {
            { chart in
                var item = chart.items.first { $0.external?.id == "2" }!
                edit(&item)
                chart.update(item)
            }
        }
        func row(_ cells: [Int: String]) -> String {
            var all = "2,Design,Task,2,2026-01-05,2026-01-09,,10,Alice,,First,2026-01-05,2026-01-08,2026-01-20,,Low,Why".components(separatedBy: ",")
            for (index, cell) in cells { all[index] = cell }
            return all.joined(separator: ",")
        }
        return [
            ("name", row([:]), row([1: "Design work"]), .string("Design work"), change { $0.name = "My design" }),
            ("start", row([:]), row([4: "2026-01-06"]), .string("2026-01-06"), change { $0.startDay += 2; $0.durationDays -= 2 }),
            ("finish", row([:]), row([5: "2026-01-12"]), .string("2026-01-12"), change { $0.workDays = 3; $0.durationDays = 3 }),
            ("complete", row([:]), row([7: "60"]), .number(60), change { $0.percentComplete = 25 }),
            ("notes", row([:]), row([10: "Second"]), .string("Second"), change { $0.notes = "Mine" }),
            ("deadline", row([:]), row([13: "2026-01-22"]), .string("2026-01-22"), change { $0.deadline = nil }),
            ("baselineFinish", row([:]), row([12: "2026-01-09"]), .string("2026-01-09"),
             change { $0.baselineFinish = Calendar.current.date(byAdding: .day, value: 3, to: $0.baselineFinish!) }),
            ("resources", row([:]), row([8: "Alice; Carol"]), .array([.string("Alice"), .string("Carol")]), change { $0.resourceIDs = [] }),
            ("marker:Risk", row([:]), row([15: "High"]), .string("High"), change { $0.markers = [] }),
            ("note:Risk", row([:]), row([16: "Because"]), .string("Because"), change { $0.markers[0].note = "Mine" }),
            ("marker:Late", row([:]), row([14: "Yes"]), .bool(true), { _ in }),
            ("work", row([:]), row([6: "16"]), .number(16), { _ in }),
        ]
    }()

    @Test(arguments: 0..<12)
    func eachFieldSettlesOnItsOwn(_ index: Int) throws {
        let (field, was, now, file, edit) = Self.fields[index]
        let changed = Self.table.replacingOccurrences(of: was, with: now)
        try #require(changed != Self.table)

        // The file's news is taken.
        var fixture = try Fixture()
        func design(_ fixture: Fixture) -> GanttItem { fixture.chart.items.first { $0.external?.id == "2" }! }
        func value(_ fixture: Fixture) -> JSONValue? { fixture.values(design(fixture).name)[field] }
        let original = value(fixture)
        var result = try fixture.update(changed)
        #expect(value(fixture) == file && result.updated == [design(fixture).id] && result.overrides.isEmpty, "\(field)")
        #expect(try fixture.update(changed) == FileImport.Result())

        // The person's change is kept while the file says nothing new.
        fixture = try Fixture()
        fixture.edit(edit)
        let mine = value(fixture)
        guard mine != original else { return } // one with nothing to edit back
        result = try fixture.update(Self.table)
        #expect(value(fixture) == mine && result == FileImport.Result(), "\(field)")
        // Both changed: the file's, and it's said.
        result = try fixture.update(changed)
        #expect(FileImport.forecast(result) == "Of its tasks, 1 would change. 1 change of yours would be replaced by the file’s.")
        #expect(value(fixture) == file && result.overrides.map(\.field) == [field], "\(field)")
        #expect(result.overrides.first?.chart == mine ?? .null)
    }

    @Test func linksSettleToo() throws {
        var fixture = try Fixture()
        let mine = GanttItem(kind: .task, name: "Mine", row: 9, startDay: 0, durationDays: 1)
        fixture.edit { chart in
            chart.items.append(mine)
            chart.dependencies.append(Dependency(fromID: mine.id, toID: chart.named("Build").id, type: .finishToStart))
        }
        try fixture.update(Self.table.replacingOccurrences(of: "Bob,2FS", with: "Bob,2SS").replacingOccurrences(of: ",3FS,", with: ",,"))
        #expect(fixture.values("Build")["predecessors"] == .array([.string("2SS")]) && fixture.values("Ship")["predecessors"] == nil)
        #expect(fixture.chart.dependencies.contains { $0.fromID == mine.id }) // the person's own
        // One taken off the chart isn't put back by a file that still has it.
        fixture = try Fixture()
        fixture.edit { $0.dependencies = [] }
        #expect(try fixture.update(Self.table) == FileImport.Result() && fixture.chart.dependencies.isEmpty)
    }

    // MARK: Shape

    @Test func rowsMoveBetweenPhasesAndChangeKind() throws {
        var fixture = try Fixture()
        // Build comes out of the phase, Ship holds a new row, and becomes a phase.
        let changed = Self.header + """
            1,Phase,Summary,1,2026-01-05,2026-01-09,,,,,,,,,,,
            2,Design,Task,2,2026-01-05,2026-01-09,,10,Alice,,First,2026-01-05,2026-01-08,2026-01-20,,Low,Why
            3,Build,Milestone,1,2026-01-12,2026-01-12,,0,Bob,2FS,,,,,,,
            4,Ship,Summary,1,2026-01-19,2026-01-20,,0,,,,,,,,,
            5,Pack,Task,2,2026-01-19,2026-01-20,,0,Dee,3FS,,,,,,,
            """
        try fixture.update(changed)
        #expect(fixture.chart.named("Build").parentID == nil && fixture.chart.named("Build").kind == .milestone && fixture.chart.named("Build").durationDays == 0)
        #expect(fixture.chart.named("Ship").kind == .summary && fixture.chart.named("Pack").parentID == fixture.chart.named("Ship").id)
        #expect(fixture.span("Phase") == ["2026-01-05", "2026-01-09"] && fixture.span("Ship") == ["2026-01-19", "2026-01-20"])
        #expect(try fixture.update(changed) == FileImport.Result())
        // And back: Ship has dates of its own again once it holds nothing.
        fixture.edit { chart in chart.items.removeAll { $0.name == "Pack" } }
        try fixture.update(Self.table)
        #expect(fixture.chart.named("Ship").kind == .milestone && fixture.span("Ship") == ["2026-01-19", "2026-01-19"])
        #expect(fixture.chart.named("Build").parentID == fixture.chart.named("Phase").id && fixture.span("Build") == ["2026-01-12", "2026-01-16"])
        #expect(try fixture.update(Self.table).updated.isEmpty)
    }

    /// A start before the chart's first day moves the first day.
    @Test func earlierWorkExtendsTheChart() throws {
        var fixture = try Fixture()
        try fixture.update(Self.table.replacingOccurrences(of: "2,2026-01-05,2026-01-09", with: "2,2025-12-29,2026-01-09"))
        #expect(fixture.span("Design") == ["2025-12-29", "2026-01-09"] && fixture.span("Build") == ["2026-01-12", "2026-01-16"])
        #expect(fixture.chart.items.allSatisfy { $0.startDay >= 0 })
    }

    // MARK: What isn't news

    @Test func aColumnThatIsntThereIsntCompared() throws {
        var fixture = try Fixture(Data("ID,Name,Start,Finish\n1,Design,2026-01-05,2026-01-09".utf8))
        fixture.edit("Design") { $0.notes = "Mine"; $0.percentComplete = 40 }
        #expect(try fixture.update("ID,Name,Start,Finish\n1,Design,2026-01-05,2026-01-09") == FileImport.Result())
        // One that turns up later is compared with empty.
        let result = try fixture.update("ID,Name,Start,Finish,Resources,Notes\n1,Design,2026-01-05,2026-01-09,Bob,Theirs")
        #expect(result.overrides.map(\.field) == ["notes"] && fixture.chart.named("Design").notes == "Theirs")
        // And one taken out of the file empties nothing.
        #expect(try fixture.update("ID,Name,Start,Finish\n1,Design,2026-01-05,2026-01-09") == FileImport.Result())
        #expect(fixture.chart.named("Design").notes == "Theirs" && fixture.chart.resources.map(\.name) == ["Bob"])
    }

    /// Bob works Mondays to Fridays, so a Sunday start is drawn on the Monday: the chart's doing,
    /// not a change anybody made.
    @Test func whatTheChartMadeOfADateIsntAChange() throws {
        let sunday = "ID,Name,Start,Finish,Resources\n1,Design,2026-01-11,2026-01-16,Bob"
        var fixture = try Fixture(Data(sunday.utf8))
        #expect(fixture.span("Design").first == "2026-01-12")
        #expect(try fixture.update(sunday) == FileImport.Result())
        let result = try fixture.update("ID,Name,Start,Finish,Resources\n1,Design,2026-01-13,2026-01-16,Bob")
        #expect(result.overrides.isEmpty && fixture.span("Design") == ["2026-01-13", "2026-01-16"])
    }

    /// The start moved here and the finish there, past each other: the bar is a day long.
    @Test func aFinishBeforeTheStartMakesADaysTask() throws {
        var fixture = try Fixture()
        fixture.edit("Build") { $0.startDay += 3; $0.workDays = 2 } // the 15th and 16th
        let changed = Self.table.replacingOccurrences(of: "2026-01-12,2026-01-16", with: "2026-01-12,2026-01-13")
        try fixture.update(changed)
        #expect(fixture.span("Build") == ["2026-01-13", "2026-01-13"])
        #expect(try fixture.update(changed) == FileImport.Result())
    }

    @Test func theBaselinesEndsSettleApart() throws {
        var fixture = try Fixture()
        fixture.edit("Design") { $0.baselineStart = Calendar.current.date(byAdding: .day, value: 1, to: $0.baselineStart!) }
        let changed = Self.table.replacingOccurrences(of: "2026-01-05,2026-01-08,", with: "2026-01-05,2026-01-09,")
        #expect(try fixture.update(changed).overrides.isEmpty)
        #expect(fixture.values("Design")["baselineStart"] == .string("2026-01-06") && fixture.values("Design")["baselineFinish"] == .string("2026-01-09"))
        // One cleared here comes back whole.
        fixture = try Fixture()
        fixture.edit("Design") { $0.baselineStart = nil; $0.baselineFinish = nil }
        try fixture.update(changed)
        #expect(fixture.chart.named("Design").baselineStart != nil && fixture.chart.named("Design").baselineFinish != nil)
        #expect(try fixture.update(changed) == FileImport.Result())
    }

    @Test func whatWasDeletedStaysDeleted() throws {
        var fixture = try Fixture()
        fixture.edit { chart in chart.removeItems(ids: [chart.named("Ship").id]) }
        #expect(fixture.project.connections.first?.dismissed == ["row/4"])
        #expect(try fixture.update(Self.table) == FileImport.Result())
        fixture.project.connections[0].dismissed = []
        #expect(try fixture.update(Self.table).added.count == 1 && fixture.chart.named("Ship").kind == .milestone)
    }

    @Test func aRowOnAnotherTabIsntAddedAgain() throws {
        var fixture = try Fixture()
        let first = fixture.project.activeSheetID, ship = fixture.chart.named("Ship")
        fixture.project.addSheet()
        fixture.project.activeChart.items = [ship]
        var chart = fixture.project.sheet(withID: first)!.chart
        chart.removeItems(ids: [ship.id])
        fixture.project.setChart(chart, forSheet: first)
        fixture.project.activeSheetID = first
        #expect(try fixture.update(Self.table).added.isEmpty)
    }

    @Test func rowsLeftOutForHavingNoDatesArentGone() throws {
        var fixture = try Fixture()
        let result = try fixture.update(Self.table.replacingOccurrences(of: "2026-01-19,2026-01-19", with: ","))
        #expect(result.missing.isEmpty && fixture.span("Ship") == ["2026-01-19", "2026-01-19"])
    }

    // MARK: Update or replace

    @Test func anotherPlanWithTheSameIDsIsDoubted() throws {
        var fixture = try Fixture()
        // Renaming on the chart isn't the file's doing.
        for name in ["Design", "Build", "Ship"] { fixture.edit(name) { $0.name = "Something else entirely \(name.count)\(name)" } }
        #expect(try !fixture.update(Self.table).looksDifferent)
        let other = "ID,Name,Start\n1,Hire,2026-01-05\n2,Train,2026-01-05\n3,Build office,2026-01-05\n4,Open,2026-01-05"
        #expect(try fixture.update(other).looksDifferent)
        #expect(try Fixture().project.connections.count == 1)
        #expect(FileImport.areSimilar("Research", "User research") && FileImport.areSimilar("Phase 1: Design", "design (phase 1)"))
        #expect(!FileImport.areSimilar("Design", "Build") && !FileImport.areSimilar("", "Build"))
    }

    @Test func rowsWithoutIDsAreOnlyReplaced() throws {
        var fixture = try Fixture()
        let plan = try ChartInterchange.plan(from: Data("Name,Start\nAlpha,2026-01-05".utf8), format: .csv)
        #expect(plan.keys.isEmpty)
        #expect(FileImport.replace(&fixture.project, sheet: fixture.project.activeSheetID, with: plan, fileName: "Other.csv") == nil)
        #expect(fixture.chart.items.map(\.name) == ["Alpha"] && fixture.chart.items[0].external == nil && fixture.project.connections.isEmpty)
    }

    @Test func replacingMakesANewConnection() throws {
        var fixture = try Fixture()
        let was = fixture.connection, before = fixture.project
        let plan = try ChartInterchange.plan(from: Data(Self.table.utf8), format: .csv)
        fixture.connection = FileImport.replace(&fixture.project, sheet: fixture.project.activeSheetID, with: plan, fileName: "Plan.csv")
        fixture.project.settleDismissed(since: before)
        #expect(fixture.project.connections.map(\.id) == [fixture.connection] && fixture.connection != was)
        #expect(fixture.project.connections[0].dismissed.isEmpty)
    }

    /// MSPDI's rows have UIDs, so a plan exported and brought back is recognised.
    @Test func projectFilesUpdateToo() throws {
        let plan = try ChartInterchange.plan(from: Data(Self.table.utf8), format: .csv)
        let xml = try ChartInterchange.encode(plan.chart, format: .mspdi)
        var fixture = try Fixture(xml, .mspdi)
        #expect(try fixture.update(xml, .mspdi) == FileImport.Result())
        var chart = plan.chart, design = chart.named("Design")
        design.name = "Design work"
        chart.update(design)
        #expect(try fixture.update(ChartInterchange.encode(chart, format: .mspdi), .mspdi).updated.count == 1)
        #expect(fixture.chart.items.contains { $0.name == "Design work" })
    }

    @Test func aLongPlanIsQuick() throws {
        func table(_ finish: String) -> String {
            "ID,Name,Start,Finish,Predecessors\n" + (1...1000).map { "\($0),Task \($0),2026-01-05,\(finish),\($0 > 1 ? "\($0 - 1)SS" : "")" }.joined(separator: "\n")
        }
        var fixture = try Fixture(Data(table("2026-01-09").utf8))
        let started = ContinuousClock.now
        #expect(try fixture.update(table("2026-01-12")).updated.count == 1000)
        // 3.5 seconds on an M-series Mac, unoptimised, and GitHub's are slower.
        #expect(ContinuousClock.now - started < .seconds(20))
    }
}
