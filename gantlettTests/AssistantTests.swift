import Foundation
import Testing
@testable import gantlett

/// The assistant's structured edits: the prompt's own examples land as described, what
/// shouldn't land doesn't, and a batch can reach the document's other tabs. The same cases
/// as the Qt port's tst_model, so the two applier implementations are held to one standard.
struct AssistantTests {
    // MARK: Applying the prompt's examples

    @Test func appliesThePromptsExamples() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)

        // Example 1: a fresh plan, linked by keys minted in the same batch.
        var result = try apply(Fixtures.plan, to: chart)
        #expect(result.report.applied == 5)
        #expect(result.report.problems.isEmpty)
        chart = result.chart
        #expect(chart.items.count == 3)
        #expect(chart.named("Design").durationDays == 21)
        #expect(chart.named("Build").startDay == 21)       // pushed behind Design by the link
        #expect(chart.named("Go live").startDay == 63)

        // Example 2: a follow-up by handle, rescheduling what follows.
        result = try apply(Fixtures.lengthenBuild, to: chart)
        chart = result.chart
        #expect(chart.named("Build").durationDays == 56)
        #expect(chart.named("Go live").startDay == 77)

        // Example 3: a summary made in the same batch as the parent references to it.
        result = try apply(Fixtures.group, to: chart)
        chart = result.chart
        let delivery = chart.named("Delivery")
        #expect(chart.named("Design").parentID == delivery.id)
        #expect(delivery.startDay == 0)                     // spans its children

        // Example 4: resources made and allocated by key, and effort-driven hours.
        result = try apply(Fixtures.resources, to: chart)
        chart = result.chart
        #expect(chart.resources.count == 2)
        #expect(chart.named("Build").resourceIDs.count == 2)
        #expect(chart.named("Build").durationDays == 10)   // 240h at 32h a day = 8 working days, Mon–Fri

        // Example 5, and the whole-chart commands, which run after every other edit.
        result = try apply(Fixtures.baselineAfterDeallocating, to: chart)
        chart = result.chart
        #expect(chart.hasBaseline)
        #expect(chart.showsBaseline)
        let build = chart.named("Build")
        #expect(build.resourceIDs.count == 1)
        #expect(build.durationDays == 40)                  // Ana alone: 30 working days
        // The baseline was set after the deallocation, so it records the longer span.
        #expect(build.baselineFinish == chart.date(forDay: build.endDay))
    }

    /// Layout tidying runs through the menu's commands, after every other
    /// edit and in the order given; one that changes nothing is skipped,
    /// and Distribute won't run on fewer than three items.
    @Test func tidiesTheLayout() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [
            GanttItem(kind: .task, name: "A", row: 0, startDay: 6, durationDays: 2),
            GanttItem(kind: .task, name: "B", row: 2, startDay: 0, durationDays: 2),
            GanttItem(kind: .task, name: "C", row: 4, startDay: 2, durationDays: 2),
        ]
        let result = try apply(Fixtures.tidy, to: chart)
        #expect(result.report.applied == 3)
        #expect(result.report.skipped == 2)
        #expect(result.report.problems.contains { $0.contains("needs three or more items") })
        #expect(result.report.problems.contains { $0.contains("already in start order") })
        let tidied = result.chart
        #expect(tidied.named("B").row == 0 && tidied.named("B").startDay == 0)
        #expect(tidied.named("C").row == 1 && tidied.named("C").startDay == 3)
        #expect(tidied.named("A").row == 2 && tidied.named("A").startDay == 6)
    }

    /// Boxes: each goes behind what's there, its rows and outline are
    /// clamped, a gradient's angle folds into 0–360 and turns one on seeded
    /// from the fill, and "none" takes it off. The chart state shows them.
    /// The port's assistantDrawsBoxes pins the same batch.
    @Test func drawsBoxes() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "A", row: 0, startDay: 0, durationDays: 3)]
        let result = try apply(Fixtures.boxes, to: chart)
        #expect(result.report.applied == 7)
        #expect(result.report.problems.isEmpty)
        let drawn = result.chart
        #expect(drawn.items.map(\.name) == ["Bare", "Plain", "Frame", "A"])

        let frame = drawn.named("Frame")
        #expect(frame.kind == .box && frame.startDay == 0 && frame.durationDays == 10 && frame.row == 0)
        #expect(frame.heightRows == 3 && frame.lineWeight == 2.5)
        #expect(frame.themeColor == .palette(1))
        #expect(frame.gradient?.color.matchesRGB(ItemColor(red: 1, green: 1, blue: 1)) == true)
        #expect(frame.gradient?.angle == 40)

        let plain = drawn.named("Plain")
        #expect(plain.durationDays == 5 && plain.heightRows == 3 && plain.lineWeight == 12)
        let seeded = try #require(plain.gradient)
        #expect(seeded.angle == 270)
        let classic = ItemColor(hex: "E3ECF7")
        #expect(abs(seeded.color.red - classic.red * 0.75) < 0.001)
        #expect(abs(seeded.color.green - classic.green * 0.75) < 0.001)
        #expect(abs(seeded.color.blue - classic.blue * 0.75) < 0.001)

        let bare = drawn.named("Bare")
        #expect(bare.gradient == nil && bare.heightRows == 2)
        #expect(!bare.isFilled && bare.lineWeight == 0.5)
        #expect(drawn.named("Frame").isFilled)

        let snapshot = try #require(try JSONSerialization.jsonObject(with: Data(ChartSnapshotEncoder.encode(drawn).json.utf8)) as? [String: Any])
        let items = try #require(snapshot["items"] as? [[String: Any]])
        let frameEntry = try #require(items.first { $0["name"] as? String == "Frame" })
        #expect(frameEntry["heightRows"] as? Double == 3)
        #expect(frameEntry["lineWeight"] as? Double == 2.5)
        let gradient = try #require(frameEntry["gradient"] as? [String: Any])
        #expect(gradient["color"] as? String == "#FFFFFF")
        #expect(gradient["angle"] as? Double == 40)
        let bareEntry = try #require(items.first { $0["name"] as? String == "Bare" })
        #expect(bareEntry["lineWeight"] as? Double == 0.5)
        #expect(bareEntry["gradient"] == nil)
        #expect(bareEntry["filled"] as? Bool == false)
        #expect(frameEntry["filled"] == nil)
    }

    /// A lag set when linking, then changed by linking the same pair again: each places the
    /// successor that many working days on.
    @Test func setsAndChangesALag() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [
            GanttItem(kind: .task, name: "Pour", row: 0, startDay: 0, durationDays: 2),
            GanttItem(kind: .task, name: "Frame", row: 1, startDay: 0, durationDays: 5),
        ]
        let result = try apply(Fixtures.lag, to: chart)
        #expect(result.report.applied == 2)
        #expect(result.report.problems.isEmpty)
        #expect(result.chart.dependencies.count == 1)
        let link = try #require(result.chart.dependencies.first)
        #expect(result.chart.lagDays(of: link) == 7)
        #expect(result.chart.named("Frame").startDay == 11)  // seven working days after Tuesday
    }

    @Test func refusesWhatItShould() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items.append(GanttItem(kind: .task, name: "A", row: 0, startDay: 0, durationDays: 3))
        let result = try apply(Fixtures.refusals, to: chart)
        #expect(result.report.applied == 1)                // only the delete
        #expect(result.report.destructiveCount == 1)
        let problems = result.report.problems.joined(separator: "|")
        #expect(problems.contains("#9"))
        #expect(problems.contains("must be the first operation"))
        #expect(problems.contains("spaceship"))
        #expect(result.chart.items.isEmpty)
    }

    // MARK: Reading replies

    @Test func readsTheBatchOutOfReplyText() {
        let batch = JSONExtractor.firstBatch(in: """
            Here's the change.
            ```json
            {"summary":"ok","operations":[{"op":"addItem","kind":"task","name":"A {b}"}]}
            ```
            """)
        #expect(batch?.operations.count == 1)
        #expect(batch?.operations.first?.name == "A {b}")
        #expect(JSONExtractor.firstBatch(in: #"{"type":"result","result":"no ops"}"#) == nil)
        #expect(JSONExtractor.firstBatch(in: #"Sure: {"operations":[]} done"#)?.operations.isEmpty == true)
    }

    @Test func chatShowsTheProseWithoutTheBatch() {
        #expect(JSONExtractor.prose(in: "I need more detail first.\n\n```json\n{\"operations\": []}\n```\n") == "I need more detail first.")
        #expect(JSONExtractor.prose(in: #"Sure: {"operations":[]}"#) == "Sure:")
        let codeSample = "Use this:\n```json\n{\"name\": \"x\"}\n```"
        #expect(JSONExtractor.prose(in: codeSample) == codeSample)
    }

    // MARK: What the model is shown

    @Test func snapshotFitsItsBudgetAndStillNamesEverything() throws {
        let chart = try TestSupport.sample().activeChart
        let full = ChartSnapshotEncoder.encode(chart)
        #expect(full.json.utf8.count <= ChartSnapshotEncoder.maxEncodedLength)
        let object = try #require(try JSONSerialization.jsonObject(with: Data(full.json.utf8)) as? [String: Any])
        #expect(object["today"] != nil)
        let small = ChartSnapshotEncoder.encode(chart, maxLength: 9_000)
        #expect(!small.isComplete)
        #expect(small.json.utf8.count <= 9_000)
        #expect((try? small.handles.resolve("#\(chart.items.count)").get()) != nil) // still names what it didn't list
    }

    // MARK: Tabs

    @Test func worksAcrossTabs() throws {
        var plan = ChartModel(projectStart: TestSupport.monday)
        plan.items.append(GanttItem(kind: .task, name: "A", row: 0, startDay: 0, durationDays: 5))
        var project = ChartProject(chart: plan)
        let first = project.activeSheetID

        // Summarise onto a new tab made in the same reply, filled through its key.
        var result = try apply(Fixtures.summariseOntoNewTab, to: project, sheetID: first)
        #expect(result.report.problems.isEmpty)
        #expect(result.report.applied == 5)
        #expect(result.project.sheets.count == 2)
        #expect(result.project.sheets[1].name == "Overview")   // right after the conversation's tab
        #expect(result.project.activeSheetID == first)         // the conversation's tab stays in front
        let overview = result.project.sheets[1].chart
        #expect(overview.items.count == 2)
        #expect(overview.dependencies.count == 1)
        #expect(overview.named("Build").startDay == 21)            // 12 Oct, three weeks after the tab's start
        #expect(result.project.sheets[0].chart.items[0].notes == "summarised on Overview") // no sheet: its own tab
        #expect(result.report.createdSheetIDs.count == 1)
        project = result.project

        // Another tab by handle and by name; rename; a copy of a tab mid-batch; and neither a
        // deleteSheet (no such operation) nor an unknown tab can do anything.
        result = try apply(Fixtures.editOtherTabs, to: project, sheetID: first)
        #expect(result.project.sheets.count == 3)
        #expect(result.project.sheets[1].name == "Summary")
        #expect(result.project.sheets[1].chart.items.contains { $0.name == "Design phase" })
        #expect(result.project.sheets[1].chart.items.count == 3)          // Launch added after the rename
        #expect(result.project.sheets[2].name == "Summary draft")
        #expect(result.project.sheets[2].chart.items.contains { $0.name == "Launch (draft)" }) // copied with Launch in it
        #expect(result.project.sheets[1].chart.items.contains { $0.name == "Launch" })         // the original untouched
        #expect(result.report.problems.joined(separator: "|").contains("Nowhere"))
        #expect(result.project.sheets[0].chart.items.count == 1)

        // Importing into a tab the reply just added replaces nothing, so it isn't confirmed.
        result = try apply(Fixtures.importIntoNewTab, to: project, sheetID: first)
        #expect(result.report.problems.isEmpty)
        #expect(!result.report.replacesChart)
        #expect(result.project.sheets[1].name == "Imported")
        #expect(result.project.sheets[1].chart.items.count == 2)
        #expect(result.project.sheets[0].chart.items.count == 1)

        // The snapshot names every tab and carries the others' schedules while there's room.
        let snapshot = ChartSnapshotEncoder.encode(project, sheetID: first, includeOtherTabs: true)
        let object = try #require(try JSONSerialization.jsonObject(with: Data(snapshot.json.utf8)) as? [String: Any])
        let tabs = try #require(object["tabs"] as? [[String: Any]])
        #expect(tabs.count == 2)
        #expect(tabs[1]["h"] as? String == "$2")
        #expect((tabs[1]["items"] as? [Any])?.count == 2)
        #expect((try? snapshot.sheetHandles[project.sheets[1].id]?.resolve("#2").get()) != nil)
        #expect(!ChartSnapshotEncoder.encode(project, sheetID: first, includeOtherTabs: false).json.contains("\"tabs\""))
    }

    // MARK: Review wording

    @Test func describesABatchInThePersonsWords() throws {
        let chart = ChartModel(projectStart: TestSupport.monday)
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.plan.utf8))
        let lines = ChartOperationDescriber.describe(batch.operations, in: chart, handles: ChartHandleTable(chart: chart))
        #expect(lines.count == 5)
        #expect(lines[0].contains("Design"))
        #expect(lines[3].contains("Design") && lines[3].contains("Build"))
    }

    // MARK: Markers

    /// Example 7: a marker defined and set in one batch, by the assistant,
    /// with its evidence; then the rules that keep its readings honest.
    @Test func setsMarkersAndKeepsItsRules() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = ["Plan", "Spec", "Wire", "Payments rewrite", "Settings screen"].enumerated().map {
            GanttItem(kind: .task, name: $0.element, row: $0.offset, startDay: 0, durationDays: 5)
        }

        var result = try apply(Fixtures.rateRisk, to: chart)
        #expect(result.report.problems.isEmpty)
        #expect(result.report.applied == 3)
        chart = result.chart
        let risk = try #require(chart.markers.first)
        #expect(risk.name == "Risk" && risk.kind == .level && risk.glyph == .warning)
        let rewrite = try #require(chart.appliedMarkers(for: chart.named("Payments rewrite")).first)
        #expect(risk.describe(rewrite.value) == "Risk: High")
        #expect(rewrite.value.setBy == .assistant)
        #expect(rewrite.value.note.contains("LedgerPosting"))
        #expect(chart.appliedMarkers(for: chart.named("Settings screen")).first?.value.level == 0)

        // The snapshot shows the marker, its readings, and who made them.
        let snapshot = ChartSnapshotEncoder.encode(chart).json
        #expect(snapshot.contains(#""h":"%1""#))
        #expect(snapshot.contains(#""by":"assistant""#))

        // A person's own reading is left alone, and a reading needs a note.
        chart.setMarker(risk.id, on: [chart.named("Settings screen").id], level: 1, setBy: .person)
        result = try apply(Fixtures.markerRefusals, to: chart)
        #expect(result.report.problems.contains { $0.contains("note saying why is required") })
        #expect(result.report.problems.contains { $0.contains("the person set Risk: Medium") })
        #expect(result.chart.appliedMarkers(for: result.chart.named("Settings screen")).first?.value.setBy == .person)
        // An addMarker naming a marker the chart has reuses it.
        #expect(result.chart.markers.count == 1)

        // Told to, it replaces the person's.
        result = try apply(Fixtures.overrideRisk, to: chart)
        let overridden = result.chart.appliedMarkers(for: result.chart.named("Settings screen")).first?.value
        #expect(overridden?.level == 2 && overridden?.setBy == .assistant)

        // The on-device model's review sheet names each one.
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.rateRisk.utf8))
        let lines = ChartOperationDescriber.describe(batch.operations, in: ChartModel(projectStart: TestSupport.monday),
                                                     handles: ChartHandleTable(chart: ChartModel(projectStart: TestSupport.monday)))
        #expect(lines.first == "Add marker “Risk” (Low / Medium / High)")
    }

    /// setTheme picks a built-in theme and adjusts it, items take palette
    /// slots or colours of their own, and locked tabs follow. The port's
    /// assistantSetsThemes pins the same case.
    @Test func theAssistantPreparesThePage() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = ["Plan", "Build", "Ship"].enumerated().map {
            GanttItem(kind: .task, name: $0.element, row: $0.offset, startDay: 0, durationDays: 5)
        }
        let result = try apply(Fixtures.readyForSlides, to: chart)
        let page = result.chart.page
        #expect(page.showsTitleBlock && page.title == "Retrofit: plan of record" && page.subtitle == "Steering committee")
        // A date on its own means a fixed date.
        #expect(page.date == .fixed && page.fixedDate == TestSupport.day(2026, 9, 29))
        #expect(page.slideFrame == .widescreen)
        #expect(page.labelPosition == .beside && page.labelShowsProgress)
        #expect(result.chart.named("Build").labelPosition == .inside)
        #expect(result.chart.named("Ship").labelPosition == nil)
        #expect(result.report.problems.contains { $0.contains("no label position 'sideways'") })
        #expect(result.report.problems.contains { $0.contains("no slideFrame 'cinema'") })

        // The chart state says what's set.
        let snapshot = ChartSnapshotEncoder.encode(result.chart).json
        #expect(snapshot.contains(#""slideFrame":"widescreen""#))
        #expect(snapshot.contains(#""labelPosition":"inside""#))
        #expect(!ChartSnapshotEncoder.encode(chart).json.contains(#""page""#))

        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.readyForSlides.utf8))
        let lines = ChartOperationDescriber.describe(batch.operations, in: chart, handles: ChartHandleTable(chart: chart))
        #expect(lines.first?.hasPrefix("Show the title block, title it “Retrofit: plan of record”") == true)
        #expect(lines.first?.contains("frame it Widescreen 16:9") == true)
    }

    @Test func theAssistantSetsThemes() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = ["Plan", "Build", "Ship"].enumerated().map {
            GanttItem(kind: .task, name: $0.element, row: $0.offset, startDay: 0, durationDays: 5)
        }
        var project = ChartProject(chart: chart)
        let front = project.activeSheetID
        project.addSheet()
        project.activeSheetID = front
        project.themesLinked = true

        let result = try apply(Fixtures.themeForSlides, to: project, sheetID: front)
        #expect(result.report.problems.isEmpty)
        #expect(result.report.applied == 3)
        let themed = try #require(result.project.sheet(withID: front)?.chart)
        #expect(themed.theme.baseID == "presentation" && themed.theme.isModified)
        #expect(themed.theme.barCorners == .square)
        #expect(themed.theme.pageBackground == ItemColor(hex: "FAFAF7"))
        #expect(themed.named("Plan").themeColor == .kindDefault)
        #expect(themed.named("Plan").color == ChartTheme.presentation.kindColors[.task])
        #expect(themed.named("Build").themeColor == .palette(2))
        #expect(themed.named("Build").color == ChartTheme.presentation.palette[2])
        #expect(themed.named("Ship").themeColor == .custom)
        #expect(themed.named("Ship").color == ItemColor(hex: "123456"))
        // Locked tabs share the theme.
        #expect(result.project.sheets.allSatisfy { $0.chart.theme == themed.theme })

        // The chart state names the theme and palette, and item colours as slots.
        let snapshot = ChartSnapshotEncoder.encode(themed).json
        #expect(snapshot.contains(#""name":"Presentation (modified)""#))
        #expect(snapshot.contains(#""color":"palette3""#))

        // An unknown theme is refused; an unknown choice is reported but the rest lands.
        let refused = try apply(Fixtures.themeRefusals, to: themed)
        #expect(refused.report.problems.contains { $0.contains("no theme named 'neon'") })
        #expect(refused.report.problems.contains { $0.contains("barCorners 'hexagonal'") })
        #expect(refused.chart.theme.barCorners == .square)
        #expect(refused.chart.theme.linkColor == nil)

        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.themeForSlides.utf8))
        let lines = ChartOperationDescriber.describe(batch.operations, in: chart, handles: ChartHandleTable(chart: chart))
        #expect(lines.first == "Use the “Presentation” theme, adjusted")
    }

    /// setColorRule sets and clears a rule, reaches locked tabs, and refuses
    /// what it can't name. The port's assistantSetsColorRules pins the same case.
    @Test func theAssistantSetsColorRules() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var mine = GanttItem(kind: .task, name: "Mine", row: 0, startDay: 0, durationDays: 5)
        mine.themeColor = .custom
        mine.color = ItemColor(hex: "123456")
        chart.items = [mine, GanttItem(kind: .task, name: "Plan", row: 1, startDay: 0, durationDays: 5)]
        var project = ChartProject(chart: chart)
        let front = project.activeSheetID
        project.addSheet()
        project.activeSheetID = front
        project.themesLinked = true

        let result = try apply(Fixtures.colorByStatus, to: project, sheetID: front)
        #expect(result.report.problems.isEmpty && result.report.applied == 1)
        #expect(result.project.sheets.allSatisfy { $0.chart.colorRule == .status })
        let coloured = try #require(result.project.sheet(withID: front)?.chart)
        #expect(coloured.named("Mine").color == ItemColor(hex: "123456"))
        #expect(ChartSnapshotEncoder.encode(coloured).json.contains(#""colorRule":"status""#))

        var marked = coloured
        _ = marked.addMarker(kind: .level, name: "Risk")
        let refused = try apply(Fixtures.colorRuleRefusals, to: marked)
        #expect(refused.report.problems.contains { $0.contains("no rule 'weather'") })
        #expect(refused.report.problems.contains { $0.contains("no marker 'Nope'") })
        #expect(refused.report.applied == 1)
        #expect(refused.chart.colorRule == .marker(marked.markers[0].id))
        #expect(refused.chart.named("Mine").themeColor == .kindDefault)

        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.colorByStatus.utf8))
        let lines = ChartOperationDescriber.describe(batch.operations, in: chart, handles: ChartHandleTable(chart: chart))
        #expect(lines == ["Colour by status"])
    }

    /// The schema is JSON inside a Swift string, so a stray escape breaks it
    /// silently: `operationsSchemaObject` would come back empty, and the API
    /// and Apple Intelligence backends would lose their schema.
    @Test func theOperationsSchemaParsesAndCoversEveryOperation() throws {
        let schema = AIPromptBuilder.operationsSchemaObject
        let operations = try #require((schema["properties"] as? [String: Any])?["operations"] as? [String: Any])
        let fields = try #require((operations["items"] as? [String: Any])?["properties"] as? [String: Any])
        let ops = try #require((fields["op"] as? [String: Any])?["enum"] as? [String])
        #expect(Set(ops) == Set(OperationKind.allCases.map(\.rawValue)))
        // Every field an Apple Intelligence variant names exists, or the
        // conversion throws and that backend can't run at all.
        _ = try GenerationSchemaConverter.schema(from: schema, includeDescriptions: true, maxOperations: 10)
    }

    // MARK: Helpers

    private func apply(_ json: String, to chart: ChartModel) throws -> (chart: ChartModel, report: ApplyReport) {
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(json.utf8))
        return ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
    }

    private func apply(_ json: String, to project: ChartProject, sheetID: UUID) throws -> (project: ChartProject, report: ApplyReport) {
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(json.utf8))
        let handles = Dictionary(uniqueKeysWithValues: project.sheets.map { ($0.id, ChartHandleTable(chart: $0.chart)) })
        return ChartOperationApplier.apply(batch.operations, to: project, sheetID: sheetID, handles: handles)
    }
}

/// The JSON replies the tests feed the applier, the same as the Qt port's
/// `tests/assistant_fixtures.h`.
enum Fixtures {
    // Recurring tasks: one that repeats, one whose rule can't be read, and
    // a summary, which can't.
    static let repeats = #"""
        {"summary":"Added the meetings.","operations":[
            {"op":"addItem","key":"steer","kind":"task","name":"Steering","startDay":0,"durationDays":1,"repeats":"every 2 weeks until 2026-11-02"},
            {"op":"addItem","key":"report","kind":"milestone","name":"Report","startDay":4,"repeats":"sometimes"},
            {"op":"addItem","key":"phase","kind":"summary","name":"Phase","repeats":"every week for 3 times"}
        ]}
        """#

    // Deadlines.
    static let deadlines = #"""
        {"summary":"Added the dates promised","operations":[
            {"op":"addItem","key":"build","kind":"task","name":"Build","startDay":0,"durationDays":5,"deadline":"2026-09-25"},
            {"op":"updateItem","ref":"build","deadline":"2026-09-23"},
            {"op":"addItem","key":"ship","kind":"milestone","name":"Ship","startDay":7,"deadline":"soon"},
            {"op":"addItem","key":"frame","kind":"box","name":"Frame","startDay":0,"durationDays":5,"deadline":"2026-09-25"}
        ]}
        """#

    // Boxes.
    static let boxes = #"""
        {"summary":"Framed the first fortnight.","operations":[{"op":"addItem","key":"frame","kind":"box","name":"Frame","startDay":0,"durationDays":10,"row":0,"heightRows":3,"color":"palette2","lineWeight":2.5,"gradientColor":"#FFFFFF","gradientAngle":45},{"op":"addItem","key":"plain","kind":"box","name":"Plain","startDay":2,"row":4},{"op":"addItem","key":"bare","kind":"box","name":"Bare","startDay":0,"row":8,"gradientColor":"#000000"},{"op":"updateItem","ref":"frame","gradientAngle":400},{"op":"updateItem","ref":"plain","lineWeight":40,"heightRows":2.6,"gradientAngle":-90},{"op":"updateItem","ref":"bare","gradientColor":"none"},{"op":"updateItem","ref":"bare","filled":false,"lineWeight":0}]}
        """#

    // Themes.
    static let themeForSlides = #"""
        {"summary":"Restyled for slides","operations":[
            {"op":"setTheme","theme":"presentation","themeSettings":{"barCorners":"square","pageBackground":"#FAFAF7"}},
            {"op":"updateItem","ref":"#2","color":"palette3"},
            {"op":"updateItem","ref":"#3","color":"#123456"}
        ]}
        """#
    static let themeRefusals = #"""
        {"summary":"Tried","operations":[
            {"op":"setTheme","theme":"neon"},
            {"op":"setTheme","themeSettings":{"barCorners":"hexagonal","linkColor":"default"}}
        ]}
        """#

    // Presentation (v0.56).
    static let readyForSlides = #"""
        {"summary":"Ready for Tuesday","operations":[
            {"op":"setPage","showTitleBlock":true,"title":"Retrofit: plan of record","subtitle":"Steering committee","titleDateValue":"2026-09-29","slideFrame":"widescreen","labelPosition":"beside","labelShowsProgress":true},
            {"op":"updateItem","ref":"#2","labelPosition":"inside"},
            {"op":"updateItem","ref":"#3","labelPosition":"sideways"},
            {"op":"setPage","slideFrame":"cinema"}
        ]}
        """#

    // Label column (v0.59).
    static let labelColumn = #"""
        {"summary":"Names in a column, with dates","operations":[{"op":"setPage","showLabelColumn":true,"labelShowsDates":true}]}
        """#

    // Time scale (v0.60).
    static let timeScale = #"""
        {"summary":"Weekdays only, fiscal from July, numbered weeks","operations":[{"op":"setPage","hideWeekends":true,"weekLabels":"number","fiscalYearStart":7}]}
        """#
    static let fiscalFromOctober = #"""
        {"summary":"Fiscal year from October","operations":[{"op":"setPage","fiscalYearStart":"October"}]}
        """#

    // Saved themes (v0.61).
    static let savedTheme = #"""
        {"summary":"House style","operations":[{"op":"setTheme","theme":"acme house style"}]}
        """#

    // Progress (v0.62).
    static let progress = #"""
        {"summary":"Progress","operations":[{"op":"updateItem","ref":"#1","percentComplete":60},{"op":"addItem","kind":"task","name":"Docs","startDay":2,"durationDays":3,"percentComplete":150},{"op":"updateItem","ref":"#2","percentComplete":40}]}
        """#

    // Loose ends (v0.64).
    static let lock = #"""
        {"summary":"Locked the frame","operations":[{"op":"addItem","key":"frame","kind":"box","name":"Frame","startDay":0,"durationDays":10,"row":1,"locked":true},{"op":"updateItem","ref":"#1","locked":true}]}
        """#
    static let labelColumnWidth = #"""
        {"summary":"Wider names","operations":[{"op":"setPage","showLabelColumn":true,"labelColumnWidth":150}]}
        """#

    // Working days and holidays (v0.66).
    static let workingDays = #"""
        {"summary":"Holidays and a team","operations":[{"op":"setHolidays","holidays":[{"date":"2026-09-28","name":"Show day"}]},{"op":"addResource","resourceKey":"ana","name":"Ana"},{"op":"addItem","key":"t","kind":"task","name":"Fit-out","startDay":3,"durationDays":5,"resources":["ana"]}]}
        """#

    // Resource leave (v0.67).
    static let leave = #"""
        {"summary":"Ana's leave","operations":[{"op":"addResource","resourceKey":"ana","name":"Ana","leave":[{"from":"2026-09-28","to":"2026-09-29","note":"Conference"}]},{"op":"addItem","key":"t","kind":"task","name":"Fit-out","startDay":3,"durationDays":5,"resources":["ana"]}]}
        """#

    // Colour rules.
    static let colorByStatus = #"""
        {"summary":"Coloured by status","operations":[
            {"op":"setColorRule","rule":"status"}
        ]}
        """#
    static let colorRuleRefusals = #"""
        {"summary":"Tried","operations":[
            {"op":"setColorRule","rule":"weather"},
            {"op":"setColorRule","rule":"marker","marker":"Nope"},
            {"op":"setColorRule","rule":"marker","marker":"Risk","restyle":true}
        ]}
        """#

    // Markers.
    static let rateRisk = #"""
        {"summary":"Rated","operations":[
            {"op":"addMarker","markerKey":"risk","name":"Risk","markerKind":"level","levels":["Low","Medium","High"],"glyph":"warning","description":"High: changes shared core code without tests"},
            {"op":"setMarker","marker":"risk","ref":"#4","level":"High","note":"Rewrites LedgerPosting: 14 files, no tests around rounding"},
            {"op":"setMarker","marker":"risk","ref":"#5","level":"Low","note":"A new screen behind a feature flag; touches nothing shared"}
        ]}
        """#
    static let markerRefusals = #"""
        {"summary":"Tried","operations":[
            {"op":"addMarker","markerKey":"r","name":"risk","markerKind":"level"},
            {"op":"setMarker","marker":"r","ref":"#1","level":"High"},
            {"op":"setMarker","marker":"%1","ref":"#5","level":"High","note":"Reads more of the code than it looks"}
        ]}
        """#
    static let overrideRisk = #"""
        {"summary":"Raised","operations":[
            {"op":"setMarker","marker":"Risk","ref":"#5","level":"3","note":"The person asked for High","overridePerson":true}
        ]}
        """#

    static let plan = #"""
        {"summary":"Added","operations":[
            {"op":"addItem","key":"design","kind":"task","name":"Design","durationWeeks":3},
            {"op":"addItem","key":"build","kind":"task","name":"Build","durationWeeks":6},
            {"op":"addItem","key":"golive","kind":"milestone","name":"Go live"},
            {"op":"addDependency","from":"design","to":"build"},
            {"op":"addDependency","from":"build","to":"golive"}]}
        """#
    static let lengthenBuild = ##"{"operations":[{"op":"updateItem","ref":"#2","durationWeeks":8}]}"##
    static let group = #"""
        {"operations":[
            {"op":"updateItem","ref":"Design","parent":"delivery"},
            {"op":"updateItem","ref":"Build","parent":"delivery"},
            {"op":"addItem","key":"delivery","kind":"summary","name":"Delivery","row":0}]}
        """#
    static let resources = #"""
        {"operations":[
            {"op":"addResource","resourceKey":"ana","name":"Ana","availability":1},
            {"op":"addResource","resourceKey":"platform","name":"Platform Team","availability":3},
            {"op":"updateItem","ref":"Build","allocatedHours":240,"resources":["ana","platform"]}]}
        """#
    static let baselineAfterDeallocating = #"""
        {"operations":[
            {"op":"setBaseline"},
            {"op":"deallocateResource","ref":"Build","resource":"Platform Team"}]}
        """#
    static let tidy = #"""
        {"operations":[
            {"op":"removeEmptyRows"},
            {"op":"distributeHorizontally","items":["A","B"]},
            {"op":"sortRowsByStart"},
            {"op":"distributeHorizontally","items":["A","B","C"]},
            {"op":"sortRowsByStart"}]}
        """#
    static let lag = #"""
        {"operations":[
            {"op":"addDependency","from":"Pour","to":"Frame","lagDays":3},
            {"op":"addDependency","from":"Pour","to":"Frame","lagDays":7}]}
        """#
    static let refusals = #"""
        {"operations":[
            {"op":"updateItem","ref":"#9","name":"x"},
            {"op":"addDependency","from":"#1","to":"#1"},
            {"op":"frobnicate"},
            {"op":"addItem","kind":"spaceship"},
            {"op":"importChart","format":"csv","content":"Name,Start\nX,2026-01-01"},
            {"op":"deleteItem","ref":"#1"}]}
        """#
    static let summariseOntoNewTab = #"""
        {"summary":"Added an Overview tab","operations":[
          {"op":"addSheet","sheetKey":"overview","name":"Overview"},
          {"op":"addItem","sheet":"overview","key":"d","kind":"task","name":"Design","startDate":"2026-09-21","durationDays":21,"row":0},
          {"op":"addItem","sheet":"overview","key":"b","kind":"task","name":"Build","startDate":"2026-10-12","durationDays":42,"row":1},
          {"op":"addDependency","sheet":"overview","from":"d","to":"b"},
          {"op":"updateItem","ref":"#1","notes":"summarised on Overview"}]}
        """#
    static let editOtherTabs = #"""
        {"operations":[
          {"op":"updateItem","sheet":"$2","ref":"#1","name":"Design phase"},
          {"op":"renameSheet","sheet":"Overview","name":"Summary"},
          {"op":"addItem","sheet":"Summary","kind":"milestone","name":"Launch","startDate":"2026-11-23"},
          {"op":"duplicateSheet","sheet":"$2","sheetKey":"copy","name":"Summary draft"},
          {"op":"updateItem","sheet":"copy","ref":"Launch","name":"Launch (draft)"},
          {"op":"deleteSheet","sheet":"$1"},
          {"op":"addItem","sheet":"Nowhere","kind":"task","name":"Lost"}]}
        """#
    static let importIntoNewTab = #"""
        {"operations":[
          {"op":"addSheet","sheetKey":"imp","name":"Imported"},
          {"op":"importChart","sheet":"imp","format":"csv","content":"Name,Start,Finish\nAlpha,2026-01-05,2026-01-09\nBeta,2026-01-12,2026-01-16"}]}
        """#
}
