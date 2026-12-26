import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// Deadlines (docs/spec/deadlines.md), from Monday 21 September 2026. The
/// port's tests (`linux_qt/tests/tst_model.cpp`) pin the same cases.
@MainActor
struct DeadlineTests {
    private func chart() -> ChartModel { ChartModel(projectStart: TestSupport.monday) }
    private func past(_ chart: ChartModel, _ id: UUID) -> Double? { chart.deadlineStatus(for: chart[id])?.daysPast }

    // MARK: Missed or met

    @Test func aTaskIsJudgedOnItsLastDayWorked() {
        var chart = chart()
        let task = chart.place(0, 5)                                  // Monday to Friday 25
        #expect(chart.deadlineStatus(for: chart[task]) == nil)
        for (day, daysPast, missed, words) in [(24, 1.0, true, "Missed by 1 day"), (25, 0, false, "On the day"),
                                               (29, -4, false, "4 days to spare")] {
            chart.setDeadline(TestSupport.day(2026, 9, day), for: task)
            let status = chart.deadlineStatus(for: chart[task])
            #expect(status?.daysPast == daysPast && status?.isMissed == missed && status?.description == words)
        }
    }

    @Test func aMilestoneIsJudgedOnItsOwnDay() {
        var chart = chart()
        let milestone = chart.place(5, 0, kind: .milestone)           // Saturday 26
        chart.setDeadline(TestSupport.day(2026, 9, 26), for: milestone)
        #expect(past(chart, milestone) == 0)
        chart.setDeadline(TestSupport.day(2026, 9, 25), for: milestone)
        #expect(past(chart, milestone) == 1)
    }

    @Test func aSummaryIsJudgedOnWhatItHolds() {
        var chart = chart()
        let a = chart.place(0, 3, row: 1), b = chart.place(3, 4, row: 2)
        let summary = chart.groupIntoSummary(ids: [a, b])!
        chart.settleDerivedFields()
        chart.setDeadline(TestSupport.day(2026, 9, 27), for: summary)
        #expect(past(chart, summary) == 0)
        chart.setDeadline(TestSupport.day(2026, 9, 25), for: summary)
        #expect(past(chart, summary) == 2)
    }

    /// Clocks change in either hemisphere across these months, and a
    /// project can start partway through a day.
    @Test func daysAreCountedOnTheCalendar() {
        for hour in [0, 10, 23] {
            var chart = ChartModel(projectStart: TestSupport.monday.addingTimeInterval(Double(hour) * 3600))
            let task = chart.place(0, 200)
            let last = Calendar.current.date(byAdding: .day, value: 199, to: TestSupport.monday)!
            chart.setDeadline(last, for: task)
            #expect(past(chart, task) == 0)
        }
    }

    @Test func onlyScheduleItemsHaveOne() {
        var chart = chart()
        let box = chart.place(0, 5, kind: .box)
        chart.setDeadline(TestSupport.monday, for: box)
        #expect(chart[box].deadline == nil)
    }

    // MARK: Slack

    @Test func slackIsMeasuredToTheDeadline() {
        var chart = chart()
        let task = chart.place(0, 5), long = chart.place(0, 20, row: 1)
        let without = chart.criticalPathAnalysis()
        #expect(without.slack(for: task) == 15 && !without.isCritical(task))

        for (day, slack) in [(24, -1.0), (25, 0), (27, 2)] {
            chart.setDeadline(TestSupport.day(2026, 9, day), for: task)
            let analysis = chart.criticalPathAnalysis()
            #expect(analysis.slack(for: task) == slack && analysis.isCritical(task) == (slack <= 0))
            #expect(analysis.slack(for: long) == 0 && analysis.finishDay == without.finishDay)
        }
        // One past the plan's finish adds nothing.
        chart.setDeadline(TestSupport.day(2027, 1, 1), for: task)
        #expect(chart.criticalPathAnalysis() == without)
    }

    /// Reached back along each kind of link: A is days 0–5, B 6–10 with a
    /// deadline on its last day, and a long task holds the finish away.
    @Test(arguments: [(DependencyType.finishToStart, 1.0), (.startToStart, 6), (.finishToFinish, 5), (.startToFinish, 10)])
    func aDeadlineReachesBackAlongLinks(type: DependencyType, slack: Double) {
        var chart = chart()
        let a = chart.place(0, 5), b = chart.place(6, 4, row: 1)
        _ = chart.place(0, 40, row: 2)
        chart.dependencies = [Dependency(fromID: a, toID: b, type: type)]
        chart.setDeadline(TestSupport.day(2026, 9, 30), for: b)
        let analysis = chart.criticalPathAnalysis()
        #expect(analysis.slack(for: b) == 0 && analysis.slack(for: a) == slack)
    }

    @Test func aPhasesDeadlineHoldsAllOfIt() {
        var chart = chart()
        let task = chart.place(0, 3, row: 2), milestone = chart.place(5, 0, row: 3, kind: .milestone)
        let inner = chart.groupIntoSummary(ids: [task, milestone])!
        let other = chart.place(0, 2, row: 5)
        let outer = chart.groupIntoSummary(ids: [inner, other])!
        _ = chart.place(0, 40, row: 8)
        chart.settleDerivedFields()
        chart.setDeadline(TestSupport.day(2026, 9, 25), for: outer)   // ends at the midnight that starts day 5
        let analysis = chart.criticalPathAnalysis()
        #expect(past(chart, outer) == 0)
        #expect(analysis.slack(for: task) == 2 && analysis.slack(for: other) == 3)
        #expect(analysis.slack(for: milestone) == 0)
    }

    @Test func aWorkingDayTaskCountsWorkingDaysToIt() {
        var chart = chart()
        let ana = chart.addResource(name: "Ana")
        let task = chart.place(0, 5)
        _ = chart.place(0, 40, row: 1)
        chart.setResources([ana], on: task)
        chart.settleDerivedFields()
        chart.setDeadline(TestSupport.day(2026, 9, 27), for: task)    // the Sunday after its Friday finish
        #expect(past(chart, task) == -2)
        #expect(chart.criticalPathAnalysis().slack(for: task) == 0)
        chart.setDeadline(TestSupport.day(2026, 9, 29), for: task)
        #expect(chart.criticalPathAnalysis().slack(for: task) == 2)
    }

    // MARK: Drawing

    private func metrics(_ chart: ChartModel) -> ChartMetrics { ChartMetrics.compute(for: chart, zoom: 1, rowScale: 1) }

    @Test func theMarkStandsAtTheEndOfItsDay() throws {
        var chart = chart()
        let task = chart.place(0, 8)                                  // to Monday 28
        chart.setDeadline(TestSupport.day(2026, 9, 26), for: task)    // Saturday
        var page = metrics(chart)
        var mark = try #require(DeadlineMark.marks(for: chart, metrics: page).first)
        #expect(mark.x == page.xForDay(6) && mark.isMissed && mark.overrun?.to.x == page.xForDay(8))

        chart.page.hidesWeekends = true
        page = metrics(chart)
        mark = try #require(DeadlineMark.marks(for: chart, metrics: page).first)
        #expect(mark.x == page.xForDay(5) && mark.isMissed)

        chart.setDeadline(TestSupport.day(2026, 9, 30), for: task)
        mark = try #require(DeadlineMark.marks(for: chart, metrics: page).first)
        #expect(!mark.isMissed && mark.overrun == nil)
        // One from before the project begins stays on the page.
        chart.setDeadline(TestSupport.day(2026, 9, 1), for: task)
        #expect(DeadlineMark.marks(for: chart, metrics: page)[0].rect.minX >= 0)
    }

    @Test func aClosedPhaseShowsOnlyTheMissedOnesInside() {
        var chart = chart()
        let late = chart.place(0, 5, row: 1), fine = chart.place(0, 2, row: 2)
        let summary = chart.groupIntoSummary(ids: [late, fine])!
        chart.settleDerivedFields()
        chart.setDeadline(TestSupport.day(2026, 9, 23), for: late)
        chart.setDeadline(TestSupport.day(2026, 9, 23), for: fine)
        chart.setDeadline(TestSupport.day(2026, 9, 30), for: summary)
        #expect(DeadlineMark.marks(for: chart, metrics: metrics(chart)).count == 3)

        chart.setCollapsed(true, summaries: [summary])
        let page = metrics(chart), marks = DeadlineMark.marks(for: chart, metrics: page)
        #expect(Set(marks.map(\.id)) == [late, summary])
        let row = page.yForRow(chart[summary].row)
        #expect(marks.allSatisfy { $0.top >= row && $0.bottom <= row + page.rowHeight })
        #expect(DeadlineMark.marks(for: chart, metrics: page, itemIDs: [summary]).count == 2)
    }

    @Test func picturesTakeInAMarkBeyondTheLastBar() {
        var chart = chart()
        let task = chart.place(0, 5)
        chart.setDeadline(TestSupport.day(2027, 1, 20), for: task)
        let page = metrics(chart), mark = DeadlineMark.marks(for: chart, metrics: page)[0]
        #expect(page.contentWidth > mark.rect.maxX)
        #expect(ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: page).contains(mark.rect))
        let copied = SVGChartRenderer.svgDocument(for: [chart[task]], dependencies: [], chart: chart, metrics: page)
        #expect((copied?.size.width ?? 0) > mark.x)
    }

    @Test func aMissedOneIsDashedInPictures() {
        var chart = chart()
        let task = chart.place(0, 5)
        chart.setDeadline(TestSupport.day(2026, 9, 25), for: task)
        #expect(!SVGChartRenderer.svgDocument(for: chart, metrics: metrics(chart)).markup.contains("stroke-dasharray=\"3.00 2.00\""))
        chart.setDeadline(TestSupport.day(2026, 9, 23), for: task)
        #expect(SVGChartRenderer.svgDocument(for: chart, metrics: metrics(chart)).markup.contains("stroke-dasharray=\"3.00 2.00\""))
    }

    @Test func aLabelBesideStepsPastTheMark() throws {
        var chart = chart()
        let task = chart.place(0, 1)
        chart.items[0].name = "A name too long for a bar of one day"
        let page = metrics(chart)
        let before = try #require(LabelPlacement(item: chart[task], chart: chart, metrics: page)?.rect)
        chart.setDeadline(TestSupport.day(2026, 9, 22), for: task)
        let after = try #require(LabelPlacement(item: chart[task], chart: chart, metrics: page)?.rect)
        #expect(before.minX < page.xForDay(2) && after.minX > page.xForDay(2))
    }

    /// A drag's preview and its commit are the same chart, so its marks are
    /// too: the deadline stays put as the task passes it.
    @Test func aDeadlineStaysPutAsItsItemMoves() {
        var chart = chart()
        let task = chart.place(0, 5)
        chart.setDeadline(TestSupport.day(2026, 9, 28), for: task)
        let before = DeadlineMark.marks(for: chart, metrics: metrics(chart))[0]
        let moved = Grouping.moved(chart, [task], primary: task, columns: 5, lanes: 0, lands: true).chart
        let after = DeadlineMark.marks(for: moved, metrics: metrics(moved))[0]
        #expect(!before.isMissed && after.isMissed && before.x == after.x)
    }

    // MARK: Editing and files

    @Test func extendingTheStartLeavesItAlone() {
        var chart = chart()
        let task = chart.place(0, 5)
        chart.setDeadline(TestSupport.day(2026, 9, 24), for: task)
        chart.extendStart(byDays: 10)
        #expect(chart[task].startDay == 10 && past(chart, task) == 1)
    }

    @Test func aDuplicatedTabKeepsThem() {
        var chart = chart()
        let task = chart.place(0, 5)
        chart.setDeadline(TestSupport.day(2026, 9, 24), for: task)
        var project = ChartProject(chart: chart)
        _ = project.duplicateSheet(id: project.activeSheetID)
        #expect(project.sheets.allSatisfy { $0.chart.items[0].deadline == TestSupport.day(2026, 9, 24) })
    }

    @Test func itIsSavedAsAPlainDayAndOnlyWhenSet() throws {
        var chart = chart()
        let task = chart.place(0, 5)
        func saved() throws -> String { String(decoding: try ChartFileFormat.encode(ChartProject(chart: chart)), as: UTF8.self) }
        #expect(try !saved().contains("deadline"))
        chart.setDeadline(TestSupport.day(2026, 12, 18), for: task)
        let text = try saved()
        #expect(text.contains("\"2026-12-18\""))
        #expect(try ChartFileFormat.decode(Data(text.utf8)).activeChart[task].deadline == TestSupport.day(2026, 12, 18))
        for bad in ["\"soon\"", "12"] {
            let opened = try ChartFileFormat.decode(Data(text.replacingOccurrences(of: "\"2026-12-18\"", with: bad).utf8))
            #expect(opened.activeChart[task].deadline == nil)
        }
    }

    @Test(arguments: [ChartInterchangeFormat.csv, .mspdi])
    func itTravels(format: ChartInterchangeFormat) throws {
        var chart = chart()
        let task = chart.place(0, 5)
        _ = chart.place(0, 2, row: 1)
        #expect(!String(decoding: try ChartInterchange.encode(chart, format: format), as: UTF8.self).contains("Deadline"))
        chart.setDeadline(TestSupport.day(2026, 10, 2), for: task)
        let data = try ChartInterchange.encode(chart, format: format)
        if format == .mspdi { #expect(String(decoding: data, as: UTF8.self).contains("<Deadline>2026-10-02T17:00:00</Deadline>")) }
        let back = try ChartInterchange.decode(data, format: format)
        #expect(back.items.map(\.deadline) == [TestSupport.day(2026, 10, 2), nil])
    }

    @Test func aDueDateIsStillTheFinish() throws {
        let csv = "Name,Start,Due Date,Finish By\r\nBuild,2026-01-05,2026-01-09,2026-01-12\r\n"
        let task = try CSVInterchange.read(Data(csv.utf8)).tasks[0]
        #expect(task.finish == TestSupport.day(2026, 1, 9) && task.deadline == TestSupport.day(2026, 1, 12))
    }

    @Test func onlyFinishNoLaterThanIsReadAsOne() throws {
        func deadline(_ type: Int, _ extra: String = "") throws -> Date? {
            let xml = "<Project><Tasks><Task><UID>1</UID><Name>A</Name><OutlineLevel>1</OutlineLevel><Start>2026-01-05T08:00:00</Start>"
                + "<Finish>2026-01-09T17:00:00</Finish><ConstraintType>\(type)</ConstraintType>"
                + "<ConstraintDate>2026-01-14T17:00:00</ConstraintDate>\(extra)</Task></Tasks></Project>"
            return try MSPDIInterchange.read(Data(xml.utf8)).tasks[0].deadline
        }
        for type in 0...6 { #expect(try deadline(type) == nil) }
        #expect(try deadline(7) == TestSupport.day(2026, 1, 14))
        #expect(try deadline(7, "<Deadline>2026-01-12T00:00:00</Deadline>") == TestSupport.day(2026, 1, 12))
    }

    // MARK: Assistant, and the Summary

    private func apply(_ json: String, to chart: ChartModel) throws -> (chart: ChartModel, report: ApplyReport) {
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(json.utf8))
        return ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
    }

    @Test func theAssistantSetsAndReadsThem() throws {
        var (chart, report) = try apply(Fixtures.deadlines, to: chart())
        #expect(chart.named("Build").deadline == TestSupport.day(2026, 9, 23))
        #expect(chart.named("Ship").deadline == nil && chart.named("Frame").deadline == nil)
        #expect(report.problems.count == 2)                           // the box, and "soon"

        let state = ChartSnapshotEncoder.encode(chart).json
        #expect(state.contains(#""deadline":"2026-09-23""#) && state.contains(#""daysPastDeadline":2"#))
        #expect(state.contains(#""deadlines":1"#) && state.contains(#""missedDeadlines":1"#))
        #expect(PlanSummary(chart: chart).missedDeadlines == 1 && chart.missedDeadlineIDs == [chart.named("Build").id])

        chart = try apply(#"{"summary":"","operations":[{"op":"updateItem","ref":"Build","deadline":"none"}]}"#, to: chart).chart
        #expect(chart.named("Build").deadline == nil)
        #expect(ChartSnapshotEncoder.encode(chart).json.contains("eadline") == false)
    }
}
