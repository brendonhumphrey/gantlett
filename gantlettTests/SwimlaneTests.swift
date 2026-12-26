import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// Swimlanes (docs/spec/swimlanes.md), from Monday 21 September 2026.
@MainActor
struct SwimlaneTests {
    /// Design on rows 0-1 and Build on 2-4, each a lane, and a task in none on 5.
    private func chart() -> (chart: ChartModel, ids: [UUID]) {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ids = (0..<6).map { chart.place(Double($0), 5, row: $0) }
        chart.swimlanes = [Swimlane(name: "Design", row: 0, rows: 2, themeColor: .palette(0)),
                           Swimlane(name: "Build", row: 2, rows: 3, themeColor: .palette(1))]
        return (chart, ids)
    }
    private func spans(_ chart: ChartModel) -> [[Int]] { chart.swimlanes.map { [$0.row, $0.rows] } }
    private func rows(_ chart: ChartModel, _ ids: [UUID]) -> [Int] { ids.map { chart[$0].row } }
    /// Which lane each is in.
    private func lanes(_ chart: ChartModel, _ ids: [UUID]) -> [String?] { ids.map { chart.swimlanes.at(row: chart[$0].row)?.name } }

    // MARK: Work stays in its lane

    @Test func groupingGrowsTheLaneItsIn() {
        var (chart, ids) = chart()
        let before = lanes(chart, ids)
        let summary = chart.groupIntoSummary(ids: [ids[2], ids[3]])!
        chart.settleDerivedFields()
        #expect(spans(chart) == [[0, 2], [2, 4]])
        #expect(chart[summary].row == 2 && rows(chart, ids) == [0, 1, 3, 4, 5, 6] && lanes(chart, ids) == before)
    }

    /// A bar goes above its first child, and in the child's own lane.
    @Test func aBarDoesntRiseIntoTheLaneAbove() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let summary = chart.place(0, 5, kind: .summary), child = chart.place(0, 5, row: 1)
        chart.setParent(summary, for: child)
        chart.swimlanes = [Swimlane(name: "A", row: 0, rows: 1), Swimlane(name: "B", row: 1, rows: 1)]
        chart.settleDerivedFields()
        #expect(spans(chart) == [[0, 1], [1, 2]] && chart[summary].row == 1 && chart[child].row == 2)
        let settled = chart
        chart.settleDerivedFields()
        #expect(chart == settled)
    }

    @Test func droppingIntoASummaryOpensTheRowInItsLane() {
        var (chart, ids) = chart()
        chart.groupIntoSummary(ids: [ids[2], ids[3]])
        chart.settleDerivedFields()
        // The task in no lane, dropped on the first child's row.
        let moved = Grouping.moved(chart, [ids[5]], primary: ids[5], columns: 0, lanes: -3, lands: true)
        #expect(moved.drop.to != nil && spans(moved.chart) == [[0, 2], [2, 5]])
        #expect(lanes(moved.chart, ids) == ["Design", "Design", "Build", "Build", "Build", "Build"])
    }

    /// The row beneath a phase is its own to drop at the end of, unless it's another lane's.
    @Test func aGroupDoesntReachIntoTheNextLane() {
        var (chart, ids) = chart()
        let summary = chart.groupIntoSummary(ids: [ids[0], ids[1]])!
        chart.settleDerivedFields()
        #expect(chart.swimlanes[0].end == 3 && !Grouping.rows(of: summary, in: chart, landing: true).contains(3))
        chart.swimlanes = []
        chart.items.removeAll { $0.id == ids[2] }
        #expect(Grouping.rows(of: summary, in: chart, landing: true).contains(3))
    }

    @Test func outdentingKeepsBothLanesWhole() {
        var (chart, ids) = chart()
        let summary = chart.groupIntoSummary(ids: [ids[2], ids[3], ids[4]])!
        chart.settleDerivedFields()
        chart.outdent(ids: [ids[2]])
        chart.settleDerivedFields()
        #expect(chart[ids[2]].parentID == nil && chart[summary].row == 2)
        #expect(spans(chart) == [[0, 2], [2, 4]] && lanes(chart, ids) == ["Design", "Design", "Build", "Build", "Build", nil])
    }

    /// A collapsed phase takes its folded rows out of the lane it leaves and into the one it lands in.
    @Test func aCollapsedPhaseCarriesItsRows() {
        var (chart, ids) = chart()
        let summary = chart.groupIntoSummary(ids: [ids[2], ids[3]])!
        chart.setCollapsed(true, summaries: [summary])
        chart.settleDerivedFields()
        let moved = Grouping.moved(chart, [summary], primary: summary, columns: 0, lanes: -1, lands: true).chart
        #expect(spans(moved) == [[0, 4], [4, 2]])
        #expect(lanes(moved, [summary, ids[2], ids[3], ids[4]]) == ["Design", "Design", "Design", "Build"])
    }

    /// One whose only rows were folded away under a phase in another lane keeps a row when the phase goes.
    @Test func aLaneNeverLosesItsLastRow() {
        var (chart, ids) = chart()
        let summary = chart.groupIntoSummary(ids: [ids[1], ids[2]])!
        chart.settleDerivedFields()
        chart.swimlanes = [Swimlane(name: "A", row: 0, rows: 3), Swimlane(name: "B", row: 3, rows: 1), Swimlane(name: "C", row: 4, rows: 2)]
        chart.setCollapsed(true, summaries: [summary])
        let moved = Grouping.moved(chart, [summary], primary: summary, columns: 0, lanes: 2, lands: true).chart
        #expect(moved.swimlanes.allSatisfy { $0.rows >= 1 } && zip(moved.swimlanes, moved.swimlanes.dropFirst()).allSatisfy { $0.end == $1.row })
        #expect(lanes(moved, [ids[0], ids[3], ids[4]]) == ["A", "C", "C"])
    }

    @Test func sortingStaysWithinEachLane() {
        var (chart, ids) = chart()
        for (index, id) in ids.enumerated() { chart.setStartDay(Double(10 - index), for: id) }
        chart.sortRowsByStart()
        #expect(rows(chart, ids) == [1, 0, 4, 3, 2, 5] && spans(chart) == [[0, 2], [2, 3]])
    }

    @Test func removingEmptyRowsLeavesAnEmptyLaneOne() {
        var (chart, ids) = chart()
        chart.removeItems(ids: [ids[0], ids[2], ids[3], ids[4]])
        chart.removeEmptyRows()
        #expect(spans(chart) == [[0, 1], [1, 1]] && rows(chart, [ids[1], ids[5]]) == [0, 2])
        let again = chart.removeEmptyRows()
        #expect(!again)
    }

    // MARK: Adding

    @Test func oneGoesRoundWhatsSelected() {
        var (chart, ids) = chart()
        chart.swimlanes = []
        let summary = chart.groupIntoSummary(ids: [ids[1], ids[2]])!
        chart.settleDerivedFields()
        let id = chart.addSwimlane(round: [summary])
        #expect(spans(chart) == [[1, 3]] && chart.swimlane(withID: id)?.name == "Swimlane")
        chart.addSwimlane()
        #expect(spans(chart) == [[1, 3], [7, 3]] && chart.swimlanes.map(\.name) == ["Swimlane", "Swimlane-1"])
        #expect(chart.swimlanes.map(\.themeColor) == [.palette(0), .palette(1)])
    }

    @Test func partOfALaneSplitsIt() {
        var (chart, ids) = chart()
        chart.addSwimlane(round: [ids[3]])
        #expect(spans(chart) == [[0, 2], [2, 1], [3, 2]] && chart.swimlanes[2].name == "Swimlane")
        // From its first row, it takes only what's selected.
        chart.addSwimlane(round: [ids[0]])
        #expect(spans(chart) == [[0, 1], [1, 1], [2, 1], [3, 2]] && chart.swimlanes[1].name == "Design")
        #expect(rows(chart, ids) == [0, 1, 2, 3, 4, 5])
    }

    @Test func withALaneSelectedAnEmptyOneGoesBeneath() {
        for whole in [false, true] {
            var (chart, ids) = chart()
            if whole { chart.addSwimlane(round: [ids[0], ids[1]]) } else { chart.addSwimlane(beneath: chart.swimlanes[0].id) }
            #expect(spans(chart) == [[0, 2], [2, 3], [5, 3]] && rows(chart, ids) == [0, 1, 5, 6, 7, 8])
        }
    }

    @Test func phasesBecomeLanes() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let loose = chart.place(0, 1, row: 0), a = chart.place(0, 5, row: 2), b = chart.place(5, 5, row: 5)
        let one = chart.groupIntoSummary(ids: [a, chart.place(1, 5, row: 4)])!, two = chart.groupIntoSummary(ids: [b, chart.place(6, 5, row: 6)])!
        chart.settleDerivedFields()
        for (id, name) in [(one, "Design"), (two, "Build")] { var item = chart[id]; item.name = name; chart.update(item) }
        let before = chart.items
        #expect(chart.canMakeSwimlanesFromPhases)
        chart.makeSwimlanesFromPhases()
        #expect(!chart.canMakeSwimlanesFromPhases)
        #expect(chart.swimlanes.map(\.name) == ["Design", "Build"] && chart.items == before)
        #expect(chart.swimlanes.at(row: chart[loose].row) == nil)
        for lane in chart.swimlanes {
            #expect(chart.items.filter { lane.contains($0.row) }.count == 3)
        }
        let settled = chart
        chart.settleDerivedFields()
        #expect(chart.swimlanes == settled.swimlanes)
    }

    @Test func mixedPhasesAreBroughtTogether() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ids = (0..<6).map { chart.place(Double($0), 5, row: $0, kind: $0 < 2 ? .summary : .task) }
        // Rows: A, B, a, b, loose, a.
        for (child, parent) in [(2, 0), (3, 1), (5, 0)] { chart.setParent(ids[parent], for: ids[child]) }
        chart.makeSwimlanesFromPhases()
        #expect(rows(chart, ids) == [0, 3, 1, 4, 5, 2] && spans(chart) == [[0, 3], [3, 2]])
        #expect(chart.swimlanes.at(row: chart[ids[4]].row) == nil)
    }

    // MARK: Changing

    @Test func aLaneWithAnotherBeneathPushesIt() {
        var (chart, ids) = chart()
        let design = chart.swimlanes[0].id
        chart.resizeSwimlane(design, toRows: 4)
        #expect(spans(chart) == [[0, 4], [4, 3]] && rows(chart, ids) == [0, 1, 4, 5, 6, 7])
        // No further up than the last row in use.
        chart.resizeSwimlane(design, toRows: 1)
        #expect(spans(chart) == [[0, 2], [2, 3]] && rows(chart, ids) == [0, 1, 2, 3, 4, 5])
    }

    @Test func otherwiseOnlyItsEdgeMoves() {
        var (chart, ids) = chart()
        let build = chart.swimlanes[1].id
        chart.resizeSwimlane(build, toRows: 5)
        #expect(spans(chart) == [[0, 2], [2, 5]] && rows(chart, ids) == [0, 1, 2, 3, 4, 5])
        chart.resizeSwimlane(build, toRows: 1)
        #expect(spans(chart) == [[0, 2], [2, 1]] && rows(chart, ids) == [0, 1, 2, 3, 4, 5])
        chart.removeSwimlane(chart.swimlanes[0].id)
        chart.swimlanes.insert(Swimlane(name: "Top", row: 0, rows: 1), at: 0)
        chart.resizeSwimlane(chart.swimlanes[0].id, toRows: 9)              // as far as the next
        #expect(spans(chart) == [[0, 2], [2, 1]])
    }

    @Test func aLaneMovesWithItsContents() {
        var (chart, ids) = chart()
        for index in 2..<6 { chart.items[index].row += 1 }                  // a row in none between them
        chart.swimlanes[1].row = 3
        let build = chart.swimlanes[1].id
        chart.moveSwimlane(build, to: 0)
        #expect(chart.swimlanes.map(\.name) == ["Build", "Design"] && spans(chart) == [[0, 3], [4, 2]])
        #expect(rows(chart, ids) == [4, 5, 0, 1, 2, 6])
        chart.moveSwimlane(build, to: 1)
        #expect(rows(chart, ids) == [0, 1, 3, 4, 5, 6])
        let again = chart.moveSwimlane(build, to: 5)
        #expect(!again)
    }

    @Test func dragsAreTheSameCommands() {
        let (chart, _) = chart()
        let metrics = ChartPicture.metrics(for: chart), row = metrics.rowHeight
        let design = chart.swimlanes[0].id, build = chart.swimlanes[1].id
        #expect(chart.swimlaneDrag(design, .heading, by: row, metrics: metrics) == nil)
        #expect(chart.swimlaneDrag(design, .heading, by: row * 2, metrics: metrics) == .moveSwimlane(design, to: 1))
        #expect(chart.swimlaneDrag(build, .heading, by: -row * 1.5, metrics: metrics) == .moveSwimlane(build, to: 0))
        #expect(chart.swimlaneDrag(design, .edge, by: row * 0.4, metrics: metrics) == nil)
        #expect(chart.swimlaneDrag(design, .edge, by: row * 1.6, metrics: metrics) == .resizeSwimlane(design, rows: 4))
    }

    @Test func commandsNameTheirStepAndSkipNothing() {
        let (chart, ids) = chart()
        let design = chart.swimlanes[0].id
        let deleted = ChartCommand.deleteSwimlane(design).run(on: chart)
        #expect(deleted?.actionName == "Delete Swimlane" && deleted?.chart.swimlanes.map(\.name) == ["Build"])
        #expect(deleted.map { rows($0.chart, ids) } == rows(chart, ids))
        #expect(ChartCommand.moveSwimlane(design, to: 0).run(on: chart) == nil)
        #expect(ChartCommand.resizeSwimlane(design, rows: 2).run(on: chart) == nil)
        #expect(ChartCommand.swimlanesFromPhases.run(on: chart) == nil)
        #expect(ChartCommand.addSwimlane(round: [], beneath: nil).run(on: chart)?.chart.swimlanes.count == 3)
    }

    @Test func aSelectedLaneIsLetGoWithIt() {
        var (chart, _) = chart()
        let selection = ChartSelection.swimlane(chart.swimlanes[0].id)
        #expect(selection.asSeen(in: chart) == selection)
        chart.removeSwimlane(chart.swimlanes[0].id)
        #expect(selection.asSeen(in: chart) == nil)
    }

    // MARK: On the page

    @Test func headingsTakeRoomAtTheLeft() {
        var (chart, _) = chart()
        let metrics = ChartPicture.metrics(for: chart)
        #expect(metrics.swimlaneWidth == SwimlaneLayout.minWidth && metrics.leadingWidth == SwimlaneLayout.minWidth + LabelColumnLayout.gap)
        chart.swimlanes[0].name = "Procurement and supplier management across every region"
        chart.page.showsLabelColumn = true
        let wide = ChartPicture.metrics(for: chart)
        #expect(wide.swimlaneWidth == SwimlaneLayout.maxWidth)
        #expect(wide.leadingWidth == wide.swimlaneWidth + LabelColumnLayout(chart: chart, metrics: wide)!.width + LabelColumnLayout.gap)
        chart.swimlanes = []
        chart.page.showsLabelColumn = false
        #expect(ChartPicture.metrics(for: chart).leadingWidth == 0)
    }

    @Test func aNameWrapsAndEndsInAnEllipsis() {
        let name = "Procurement and supplier management"
        let all = SwimlaneLayout.wrap(name, size: 12, width: 100, count: 9)
        #expect(all.count > 1 && all.joined(separator: " ") == name)
        #expect(SwimlaneLayout.wrap(name, size: 12, width: 100, count: 1) .count == 1)
        #expect(SwimlaneLayout.wrap(name, size: 12, width: 100, count: 1)[0].hasSuffix("…"))
        #expect(SwimlaneLayout.wrap("Donaudampfschifffahrtsgesellschaft", size: 12, width: 60, count: 9).joined() == "Donaudampfschifffahrtsgesellschaft")
    }

    @Test func aFoldedLaneIsntDrawn() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let summary = chart.place(0, 5, kind: .summary), a = chart.place(0, 5, row: 1), b = chart.place(0, 5, row: 2)
        for id in [a, b] { chart.setParent(summary, for: id) }
        chart.swimlanes = [Swimlane(name: "A", row: 0, rows: 2), Swimlane(name: "B", row: 2, rows: 1)]
        chart.setCollapsed(true, summaries: [summary])
        let layout = SwimlaneLayout(chart: chart, metrics: ChartPicture.metrics(for: chart))
        #expect(layout?.blocks.map(\.name) == ["A"] && layout?.blocks[0].rect.height == ChartPicture.metrics(for: chart).rowHeight)
    }

    @Test func thePictureShowsEveryLaneWhole() {
        var (chart, ids) = chart()
        chart.addSwimlane(beneath: chart.swimlanes[1].id)
        chart.renameSwimlane(chart.swimlanes[2].id, to: "R&D")
        let metrics = ChartPicture.metrics(for: chart)
        let whole = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: metrics)
        #expect(whole.minX == 0 && whole.maxY >= metrics.yForRow(chart.swimlanes[2].end))
        let picture = ChartPicture.svgDocument(for: chart).markup
        #expect(picture.contains(">Design</text>") && picture.contains(">R&amp;D</text>"))
        let selection = ChartPicture.svgDocument(for: chart, itemIDs: [ids[0]]).markup
        #expect(!selection.contains(">Design</text>"))
    }

    /// Even when a wide note leaves only the schedule to be fitted.
    @Test func zoomToFitKeepsTheHeadingsInView() {
        var (chart, _) = chart()
        for wide in [false, true] {
            if wide {
                let note = chart.place(30, 1, row: 1, kind: .text)
                var item = chart[note]
                item.name = String(repeating: "a very long note ", count: 30)
                chart.update(item)
            }
            #expect(ChartPicture.zoomToFit(chart, width: 700)!.left <= 0)
        }
    }

    @Test func coloursFollowTheTheme() {
        var (chart, _) = chart()
        #expect(chart.color(of: chart.swimlanes[1]).matchesRGB(chart.theme.palette[1]))
        chart.applyTheme(ChartTheme.builtIn(named: "blueprint")!)
        #expect(chart.color(of: chart.swimlanes[1]).matchesRGB(chart.theme.palette[1]))
        chart.setSwimlaneColor(.custom, custom: ItemColor(hex: "#123456"), for: chart.swimlanes[1].id)
        #expect(chart.color(of: chart.swimlanes[1]).matchesRGB(ItemColor(hex: "#123456")))
    }

    // MARK: In the file

    @Test func theyAreSavedOnlyWhenThereAreAny() throws {
        var (chart, _) = chart()
        chart.setSwimlaneColor(.custom, custom: ItemColor(hex: "#123456"), for: chart.swimlanes[1].id)
        let data = try JSONEncoder().encode(chart)
        #expect(try JSONDecoder().decode(ChartModel.self, from: data).swimlanes == chart.swimlanes)
        chart.swimlanes = []
        #expect(!String(decoding: try JSONEncoder().encode(chart), as: UTF8.self).contains("swimlanes"))
    }

    @Test func badOnesArePutRight() throws {
        var (chart, _) = chart()
        chart.swimlanes = [Swimlane(name: "B", row: 2, rows: 4), Swimlane(name: "A", row: -1, rows: 4), Swimlane(name: "C", row: 9, rows: 0)]
        let read = try JSONDecoder().decode(ChartModel.self, from: JSONEncoder().encode(chart))
        #expect(read.swimlanes.map(\.name) == ["A", "B", "C"] && spans(read) == [[0, 4], [4, 2], [9, 1]])
    }

    /// A lane this build doesn't wholly know keeps what it doesn't.
    @Test func laterKeysSurvive() throws {
        let json = #"{"id":"6F1B4A0E-3C1B-4C55-9D3B-0E2C8E0E7C11","name":"A","row":0,"rows":2,"sublanes":["x"]}"#
        let lane = try JSONDecoder().decode(Swimlane.self, from: Data(json.utf8))
        #expect(String(decoding: try JSONEncoder().encode(lane), as: UTF8.self).contains("sublanes"))
    }

    // MARK: The assistant

    private func apply(_ json: String, to chart: ChartModel) throws -> (chart: ChartModel, report: ApplyReport) {
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(#"{"operations":[\#(json)]}"#.utf8))
        return ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
    }

    @Test func theAssistantPutsWorkInLanes() throws {
        let (chart, ids) = chart()
        let result = try apply("""
            {"op":"addSwimlane","name":"Suppliers","color":"palette4"},
            {"op":"addItem","kind":"task","name":"Order","lane":"suppliers"},
            {"op":"addItem","kind":"task","name":"Sketch","lane":"Design"},
            {"op":"updateItem","ref":"#6","lane":"Build"},
            {"op":"addItem","kind":"task","name":"Loose"}
            """, to: chart)
        let after = result.chart
        #expect(result.report.applied == 5 && result.report.problems.isEmpty)
        #expect(lanes(after, [after.named("Order").id, after.named("Sketch").id, ids[5]]) == ["Suppliers", "Design", "Build"])
        #expect(lanes(after, Array(ids[0..<5])) == lanes(chart, Array(ids[0..<5])))
        #expect(after.swimlanes[2].themeColor == .palette(3))
        // Nobody shares a row.
        #expect(Set(after.items.map(\.row)).count == after.items.count)
    }

    @Test func theAssistantMovesAPhaseWhole() throws {
        var (chart, ids) = chart()
        let summary = chart.groupIntoSummary(ids: [ids[0], ids[1]])!
        chart.settleDerivedFields()
        var after = try apply(#"{"op":"updateItem","ref":"\#(chart[summary].name)","lane":"Build"}"#, to: chart).chart
        after.settleDerivedFields()
        #expect(lanes(after, [summary] + ids) == ["Build", "Build", "Build", "Build", "Build", "Build", nil])
        #expect(Set(after.items.map(\.row)).count == after.items.count)
    }

    @Test func theAssistantChangesAndDeletesThem() throws {
        let (chart, ids) = chart()
        let after = try apply("""
            {"op":"updateSwimlane","lane":"Build","name":"Delivery","rows":4,"position":1,"color":"#123456"},
            {"op":"deleteSwimlane","lane":"Design"}
            """, to: chart).chart
        #expect(after.swimlanes.map(\.name) == ["Delivery"] && spans(after) == [[0, 4]] && after.items.count == ids.count)
        #expect(after.swimlanes[0].themeColor == .custom)
    }

    @Test func whatCantBeDoneIsReported() throws {
        let (chart, _) = chart()
        let result = try apply("""
            {"op":"addSwimlane","name":"Build"},
            {"op":"addSwimlane","name":"Over","row":1,"rows":2},
            {"op":"deleteSwimlane","lane":"Nobody"},
            {"op":"updateSwimlane","lane":"Build"}
            """, to: chart)
        #expect(result.chart.swimlanes == chart.swimlanes && result.report.skipped == 4 && result.report.problems.count == 4)
    }

    @Test func theAssistantSeesThem() {
        var (chart, _) = chart()
        let json = ChartSnapshotEncoder.encode(chart).json
        #expect(json.contains(#""swimlanes":[{"#) && json.contains(#""lane":"Design""#) && !json.contains(chart.swimlanes[0].id.uuidString))
        chart.swimlanes[1].name = "design"
        #expect(ChartSnapshotEncoder.encode(chart).json.contains(chart.swimlanes[0].id.uuidString))
        chart.swimlanes = []
        #expect(!ChartSnapshotEncoder.encode(chart).json.contains("lane"))
        #expect(AIPromptBuilder.chartGuide.contains("Swimlanes: a swimlane is a named band of rows"))
    }

    @Test func anImportBringsNone() {
        let (chart, _) = chart()
        let imported = ChartModel(projectStart: TestSupport.monday)
        #expect(ChartCommand.importChart(imported).run(on: chart)?.chart.swimlanes.isEmpty == true)
    }
}
