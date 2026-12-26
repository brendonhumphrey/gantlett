import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// Finding by name and filtering (docs/spec/find-and-filter.md), from
/// Monday 21 September 2026.
@MainActor
struct FindAndFilterTests {
    /// Row by row, with who's on it and what it's marked:
    ///
    ///     0  Decorating (summary)
    ///     1    Paint hall         Ana, Risk
    ///     2    Papier peint       Ben
    ///     3  Building (summary)
    ///     4    Kitchen (summary)
    ///     5      Paint kitchen    Ben
    ///     6      Fit units        Ana
    ///     8  Handover (milestone)
    ///
    /// Paint hall leads to Papier peint, and that to Fit units.
    private static let ana = Resource(name: "Ana"), ben = Resource(name: "Ben")
    private static let risk = MarkerDefinition(name: "Risk")

    private struct Fixture {
        var chart = ChartModel(projectStart: TestSupport.monday)
        init() {
            let ana = FindAndFilterTests.ana, ben = FindAndFilterTests.ben, risk = FindAndFilterTests.risk
            chart.resources = [ana, ben]
            chart.markers = [risk]
            let decorating = add("Decorating", .summary, 0, 5, row: 0)
            let hall = add("Paint hall", .task, 0, 5, row: 1, in: decorating, by: ana)
            let paper = add("Papier peint", .task, 5, 5, row: 2, in: decorating, by: ben)
            let building = add("Building", .summary, 0, 5, row: 3)
            let kitchen = add("Kitchen", .summary, 0, 5, row: 4, in: building)
            add("Paint kitchen", .task, 10, 5, row: 5, in: kitchen, by: ben)
            let units = add("Fit units", .task, 15, 5, row: 6, in: kitchen, by: ana)
            add("Handover", .milestone, 20, 0, row: 8)
            chart.setMarker(risk.id, on: [hall])
            chart.addDependency(from: hall, to: paper)
            chart.addDependency(from: paper, to: units)
            chart.settleDerivedFields()
        }

        @discardableResult
        mutating func add(_ name: String, _ kind: PrimitiveKind, _ start: Double, _ days: Double, row: Int,
                          in parent: UUID? = nil, by resource: Resource? = nil) -> UUID {
            var item = GanttItem(kind: kind, name: name, row: row, startDay: start, durationDays: days)
            item.parentID = parent
            item.resourceIDs = resource.map { [$0.id] } ?? []
            chart.items.append(item)
            return item.id
        }

        mutating func filter(_ choose: (inout ChartFilter) -> Void) {
            var filter = ChartFilter()
            choose(&filter)
            chart = ChartCommand.setFilter(filter).run(on: chart)?.chart ?? chart
        }
    }

    /// The names in view, in the order they're read.
    private func seen(_ chart: ChartModel) -> [String] {
        let folding = Folding(chart)
        return chart.items.filter { !folding.isHidden($0.id) }
            .sorted { ($0.row, $0.startDay) < ($1.row, $1.startDay) }.map(\.name)
    }
    private func names(_ text: String, in chart: ChartModel) -> [String] {
        ChartFind.matches(for: text, in: chart).map { chart[$0].name }
    }
    private func matching(_ chart: ChartModel) -> Set<String> {
        Set(chart.matches(chart.filter!).map { chart[$0].name })
    }

    // MARK: What matches

    @Test func namesMatchWhateverTheirCaseAndAccents() {
        var f = Fixture()
        f.add("Rénovation", .text, 0, 1, row: 9)
        f.add("Paint box", .box, 0, 5, row: 9)
        f.add("Paint line", .separator, 0, 5, row: 10)
        #expect(names("PAINT", in: f.chart) == ["Paint hall", "Paint kitchen"])
        #expect(names(" paint ", in: f.chart) == ["Paint hall", "Paint kitchen"])
        #expect(names("renov", in: f.chart) == ["Rénovation"])
        #expect(names("paint kit", in: f.chart) == ["Paint kitchen"])
        #expect(names("hall paint", in: f.chart).isEmpty && names("  ", in: f.chart).isEmpty)
    }

    @Test func everyChoiceHasToBeMet() {
        var f = Fixture()
        f.filter { $0.resources = [Self.ana.id] }
        #expect(matching(f.chart) == ["Paint hall", "Fit units"])
        f.filter { $0.resources = [Self.ana.id, Self.ben.id] }
        #expect(matching(f.chart).count == 4)
        f.filter { $0.markers = [Self.risk.id] }
        #expect(matching(f.chart) == ["Paint hall"])
        f.filter { $0.text = "paint"; $0.resources = [Self.ben.id] }
        #expect(matching(f.chart) == ["Paint kitchen"])
        f.filter { $0.text = "units"; $0.markers = [Self.risk.id] }
        #expect(matching(f.chart).isEmpty && seen(f.chart).isEmpty)
    }

    /// A summary's progress is its contents', so it's judged only with none.
    @Test func statusJudgesTheWork() {
        var f = Fixture()
        f.chart.projectStart = Calendar.current.date(byAdding: .day, value: -9, to: Calendar.current.startOfDay(for: .now))!
        f.add("Later", .summary, 30, 5, row: 9)
        var hall = f.chart.named("Paint hall")
        hall.percentComplete = 100
        f.chart.update(hall)
        f.filter { $0.statuses = [.complete] }
        #expect(matching(f.chart) == ["Paint hall"])
        f.filter { $0.statuses = [.behind] }
        #expect(matching(f.chart) == ["Papier peint"])
        f.filter { $0.statuses = [.notStarted] }
        #expect(matching(f.chart) == ["Paint kitchen", "Fit units", "Handover", "Later"])
    }

    // MARK: What shows

    @Test func aMatchBringsTheSummariesRoundIt() {
        var f = Fixture()
        f.filter { $0.resources = [Self.ana.id] }
        #expect(seen(f.chart) == ["Decorating", "Paint hall", "Building", "Kitchen", "Fit units"])
        // But one that matches doesn't bring what it holds.
        f.filter { $0.text = "kitchen" }
        #expect(seen(f.chart) == ["Building", "Kitchen", "Paint kitchen"])
        f.filter { $0.text = "decorating" }
        #expect(seen(f.chart) == ["Decorating"])
        #expect(seen(ChartCommand.setFilter(nil).run(on: f.chart)!.chart).count == 8)
    }

    @Test func rowsCloseUpAndNothingChangesRow() {
        var f = Fixture()
        let rows = f.chart.items.map(\.row)
        f.filter { $0.resources = [Self.ana.id] }
        #expect(f.chart.items.map(\.row) == rows)
        let folding = Folding(f.chart)
        // Papier peint's, Paint kitchen's, the empty one, and Handover's.
        #expect(folding.rows == [2, 5, 7, 8])
        #expect(["Decorating", "Paint hall", "Building", "Kitchen", "Fit units"].map { folding.lane(ofRow: f.chart.named($0).row) } == [0, 1, 2, 3, 4])
    }

    /// A match inside a collapsed summary shows, and it's still collapsed after.
    @Test func collapsingGivesWay() {
        var f = Fixture()
        f.chart.setCollapsed(true, summaries: f.chart.collapsibleSummaryIDs)
        #expect(seen(f.chart) == ["Decorating", "Building", "Handover"])
        f.filter { $0.text = "units" }
        #expect(seen(f.chart) == ["Building", "Kitchen", "Fit units"] && Folding(f.chart).hiddenIn.isEmpty)
        f.chart = ChartCommand.setFilter(nil).run(on: f.chart)!.chart
        #expect(seen(f.chart) == ["Decorating", "Building", "Handover"])
    }

    @Test func linksShowWhenBothEndsDo() {
        var f = Fixture()
        func shown() -> Int {
            let folding = Folding(f.chart)
            return f.chart.dependencies.count { folding.showsLink($0) }
        }
        #expect(shown() == 2)
        f.filter { $0.resources = [Self.ana.id] }
        #expect(shown() == 0)
        f.filter { $0.text = "pa" } // Paint hall, Papier peint, Paint kitchen
        #expect(shown() == 1)
    }

    @Test func notesBoxesAndTimeBars() {
        var f = Fixture()
        f.add("Trade show", .timeBar, 12, 0, row: 0)
        f.add("Loose", .text, 0, 1, row: 7)
        f.add("Line", .separator, 0, 1, row: 7)
        let glued = f.add("Ask her", .callout, 0, 1, row: 0)
        f.chart.items[f.chart.items.count - 1].anchorItemID = f.chart.named("Paint hall").id
        f.chart.items[f.chart.items.count - 1].anchorOffsetPoints = CGSize(width: 10, height: 30)
        let round = f.add("Round", .box, 0, 5, row: 1)
        f.chart.items[f.chart.items.count - 1].heightRows = 2
        let other = f.add("Other", .box, 0, 5, row: 5)
        f.filter { $0.markers = [Self.risk.id] }
        #expect(Set(seen(f.chart)) == ["Trade show", "Decorating", "Paint hall", "Ask her", "Round"])
        // The box is as tall as what's left in it.
        let metrics = ChartMetrics.compute(for: f.chart, zoom: 1, rowScale: 1)
        #expect(metrics.rect(for: f.chart[round]).height == metrics.rowHeight)
        #expect(Folding(f.chart).isHidden(other))
        // A note is found by its words, and brings what it's glued to.
        f.filter { $0.text = "ask" }
        #expect(Set(seen(f.chart)) == ["Trade show", "Decorating", "Paint hall", "Ask her", "Round"] && matching(f.chart) == ["Ask her"])
        f.filter { $0.text = "loose" }
        #expect(Set(seen(f.chart)) == ["Trade show", "Loose"])
        #expect(f.chart[glued].anchorItemID != nil)
    }

    @Test func aSwimlaneWithNothingShowingIsntDrawn() {
        var f = Fixture()
        f.chart.swimlanes = [Swimlane(name: "Finishes", row: 0, rows: 3), Swimlane(name: "Fabric", row: 3, rows: 5),
                             Swimlane(name: "End", row: 8, rows: 1), Swimlane(name: "Spare", row: 9, rows: 2)]
        f.filter { $0.markers = [Self.risk.id] }
        let metrics = ChartMetrics.compute(for: f.chart, zoom: 1, rowScale: 1)
        #expect(SwimlaneLayout(chart: f.chart, metrics: metrics)?.blocks.map(\.name) == ["Finishes", "Spare"])
    }

    /// Unlike a collapsed summary, a filter doesn't answer for what it hides.
    @Test func aHiddenDeadlineIsntDrawn() {
        var f = Fixture()
        for name in ["Paint hall", "Papier peint"] {
            var item = f.chart.named(name)
            item.deadline = TestSupport.monday
            f.chart.update(item)
        }
        func marks() -> Int { DeadlineMark.marks(for: f.chart, metrics: .compute(for: f.chart, zoom: 1, rowScale: 1)).count }
        #expect(marks() == 2)
        f.filter { $0.resources = [Self.ana.id] }
        #expect(marks() == 1)
    }

    @Test func thePlansFiguresAreUnchanged() {
        var f = Fixture()
        let before = f.chart.criticalPathAnalysis(), days = f.chart.named("Decorating").durationDays
        f.filter { $0.resources = [Self.ana.id] }
        f.chart.settleDerivedFields()
        #expect(f.chart.criticalPathAnalysis() == before && f.chart.named("Decorating").durationDays == days)
        #expect(DesignReview(chart: f.chart) == DesignReview(chart: ChartCommand.setFilter(nil).run(on: f.chart)!.chart))
    }

    // MARK: Editing

    @Test func aDragKeepsItsRow() {
        var f = Fixture()
        f.filter { $0.resources = [Self.ana.id] }
        let hall = f.chart.named("Paint hall")
        let moved = Grouping.moved(f.chart, [hall.id], primary: hall.id, columns: 2, lanes: 3, lands: true)
        #expect(moved.chart[hall.id].startDay == 2 && moved.chart.items.map(\.row) == f.chart.items.map(\.row))
        #expect(!moved.drop.changes)
    }

    @Test func aDragMovesTheSameDatesFilteredOrNot() {
        var f = Fixture()
        let hall = f.chart.named("Paint hall")
        func dates(_ chart: ChartModel) -> [[Double]] {
            Grouping.moved(chart, [hall.id], primary: hall.id, columns: 4, lanes: 0, lands: true).chart.items.map { [$0.startDay, $0.durationDays] }
        }
        let whole = dates(f.chart)
        f.filter { $0.resources = [Self.ana.id] }
        #expect(dates(f.chart) == whole)
    }

    @Test func whatsBeingWorkedOnStaysInView() {
        var f = Fixture()
        f.filter { $0.resources = [Self.ana.id] }
        let before = f.chart
        var units = f.chart.named("Fit units")
        units.resourceIDs = [Self.ben.id]
        f.chart.update(units)
        let added = f.add("New", .task, 0, 5, row: 9)
        f.chart.keepInView(since: before)
        #expect(seen(f.chart) == ["Decorating", "Paint hall", "Building", "Kitchen", "Fit units", "New"])
        #expect(matching(f.chart) == ["Paint hall"] && f.chart.filter?.also == [units.id, added])
        // Asking the same again changes nothing, and asking something else starts afresh.
        #expect(ChartCommand.setFilter(ChartFilter(resources: [Self.ana.id])).run(on: f.chart) == nil)
        f.filter { $0.resources = [Self.ana.id]; $0.text = "p" }
        #expect(seen(f.chart) == ["Decorating", "Paint hall"])
    }

    /// The assistant's, App Intents', and gantlett-mcp's edits all settle here.
    @Test func whatABatchAddsIsInView() {
        var f = Fixture()
        f.filter { $0.markers = [Self.risk.id] }
        let before = ChartProject(chart: f.chart)
        var after = before
        f.add("Snagging", .task, 0, 5, row: 9)
        after.activeChart = f.chart
        #expect(seen(after.settlingChangedSheets(since: before).activeChart) == ["Decorating", "Paint hall", "Snagging"])
    }

    @Test func whatsHiddenCantBeSelected() {
        var f = Fixture()
        f.filter { $0.resources = [Self.ana.id] }
        let hall = f.chart.named("Paint hall").id, paper = f.chart.named("Papier peint").id
        #expect(ChartSelection.items([hall, paper]).asSeen(in: f.chart) == .items([hall]))
        #expect(ChartSelection.items([paper]).asSeen(in: f.chart) == nil)
        #expect(ChartSelection.dependency(f.chart.dependencies[0].id).asSeen(in: f.chart) == nil)
    }

    // MARK: Pictures and files

    @Test func picturesShowWhatsSeenAndTablesEverything() throws {
        var f = Fixture()
        f.filter { $0.resources = [Self.ana.id] }
        let metrics = ChartPicture.metrics(for: f.chart)
        let crop = ChartPicture.rect(for: f.chart, itemIDs: nil, metrics: metrics)
        let picture = SVGChartRenderer.svgDocument(for: f.chart, metrics: metrics, cropRect: crop, itemIDs: nil).markup
        #expect(picture.contains("Fit units") && !picture.contains("Papier peint") && !picture.contains("Handover"))
        #expect(String(decoding: try ChartInterchange.encode(f.chart, format: .csv), as: UTF8.self).contains("Papier peint"))
    }

    private func saved(_ chart: ChartModel) throws -> String {
        String(decoding: try ChartFileFormat.encode(ChartProject(chart: chart)), as: UTF8.self)
    }

    @Test func aFilterIsSavedWithItsChart() throws {
        var f = Fixture()
        #expect(try !saved(f.chart).contains("\"filter\""))
        f.filter { $0.text = "paint"; $0.resources = [Self.ana.id]; $0.markers = [Self.risk.id]; $0.statuses = [.behind, .onTrack] }
        let handover = f.chart.named("Handover").id
        f.chart.filter?.also = [handover]
        let text = try saved(f.chart)
        #expect(try ChartFileFormat.decode(Data(text.utf8)).activeChart.filter == f.chart.filter)
    }

    /// What a later build might write: ignored where it isn't understood, and never fatal.
    @Test func aFilterThisBuildDoesntUnderstand() throws {
        func read(_ json: String) throws -> ChartFilter { try JSONDecoder().decode(ChartFilter.self, from: Data(json.utf8)) }
        #expect(try read(#"{"statuses": ["behind", "blocked"]}"#).statuses == [.behind])
        var f = Fixture()
        f.chart.filter = try read(#"{"dates": "this week"}"#)
        #expect(!f.chart.isFiltered && seen(f.chart).count == 8)
        f.chart.settleDerivedFields()
        #expect(try saved(f.chart).contains("this week"))
    }

    @Test func aFilterForgetsWhatsDeleted() {
        var f = Fixture()
        f.filter { $0.resources = [Self.ana.id]; $0.markers = [Self.risk.id] }
        f.chart.removeMarker(id: Self.risk.id)
        f.chart.settleDerivedFields()
        #expect(f.chart.filter == ChartFilter(resources: [Self.ana.id]))
        f.chart.removeResource(id: Self.ana.id)
        f.chart.settleDerivedFields()
        #expect(f.chart.filter == nil)
    }

    @Test func aTemplateAndAnImportLeaveItBehind() {
        var f = Fixture()
        f.filter { $0.resources = [Self.ana.id] }
        #expect(ChartProject(chart: f.chart).withoutRecord().activeChart.filter == nil)
        #expect(ChartCommand.importChart(ChartModel()).run(on: f.chart)?.chart.filter == nil)
    }

    // MARK: Find

    @Test func findGoesRoundInReadingOrder() {
        var f = Fixture()
        f.add("Paint door", .task, 20, 2, row: 1)
        f.chart.items.reverse()
        let hall = f.chart.named("Paint hall").id, door = f.chart.named("Paint door").id, kitchen = f.chart.named("Paint kitchen").id
        func next(_ from: UUID?, backwards: Bool = false, orStay: Bool = false) -> UUID? {
            ChartFind.next(for: "paint", in: f.chart, from: from, backwards: backwards, orStay: orStay)
        }
        #expect(ChartFind.matches(for: "paint", in: f.chart) == [hall, door, kitchen])
        #expect(next(nil) == hall && next(hall) == door && next(door) == kitchen && next(kitchen) == hall)
        #expect(next(nil, backwards: true) == kitchen && next(hall, backwards: true) == kitchen && next(kitchen, backwards: true) == door)
        #expect(next(door, orStay: true) == door)
        // From something that doesn't match itself.
        let paper = f.chart.named("Papier peint").id
        #expect(next(paper, orStay: true) == kitchen && next(paper, backwards: true) == door)
        #expect(ChartFind.next(for: "zebra", in: f.chart, from: hall) == nil)
    }

    @Test func goingToWhatsHiddenShowsIt() {
        var f = Fixture()
        let units = f.chart.named("Fit units").id
        #expect(ChartCommand.reveal([units]).run(on: f.chart) == nil)
        f.chart.setCollapsed(true, summaries: f.chart.collapsibleSummaryIDs)
        let opened = ChartCommand.reveal([units]).run(on: f.chart)!
        #expect(opened.actionName == "Show Item")
        #expect(seen(opened.chart) == ["Decorating", "Building", "Kitchen", "Paint kitchen", "Fit units", "Handover"])

        f.filter { $0.markers = [Self.risk.id] }
        let shown = ChartCommand.reveal([units]).run(on: f.chart)!.chart
        #expect(seen(shown) == ["Decorating", "Paint hall", "Building", "Kitchen", "Fit units"])
        // The summaries it's in weren't opened for good.
        #expect(shown.named("Kitchen").isCollapsed && shown.filter?.also == [units])
    }
}
