import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// The fixes from driving both apps by hand (v0.68). The port's
/// `tst_usability` pins the same cases, from Monday 21 September 2026.
@MainActor
struct UsabilityFixesTests {
    private func settled(_ chart: ChartModel) -> ChartModel {
        var chart = chart
        chart.settleDerivedFields()
        return chart
    }

    // MARK: Adding without a drag

    @Test func anAddedObjectGoesInTheNextRowFromWhatsSelected() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        #expect(chart.insertionPoint(selectedID: nil, firstVisibleDay: 0) == (0, 0))

        let task = chart.place(2, 5)
        let milestone = chart.place(10, 0, row: 3, kind: .milestone)
        #expect(chart.insertionPoint(selectedID: task, firstVisibleDay: 0) == (7, 4))
        #expect(chart.insertionPoint(selectedID: milestone, firstVisibleDay: 0) == (10, 4))
        // Saturday 26 September moves on to Monday.
        #expect(chart.insertionPoint(selectedID: nil, firstVisibleDay: 5) == (7, 4))

        var box = GanttItem(kind: .box, name: "Box", row: 5, startDay: 0, durationDays: 5)
        box.heightRows = 2
        chart.items.append(box)
        #expect(chart.insertionPoint(selectedID: nil, firstVisibleDay: 1) == (1, 7))
        // A task finishing on a Friday: the next object starts on the Monday.
        let week = chart.place(0, 5, row: 8)
        #expect(chart.insertionPoint(selectedID: week, firstVisibleDay: 0) == (7, 9))
    }

    @Test func aNewObjectHasThePalettesDefaults() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.place(0, 5)
        chart.items[0].name = "Task"
        let item = chart.newItem(kind: .task, day: 3, row: 2)
        #expect(item.name == "Task-1" && item.durationDays == 5 && item.startDay == 3 && item.row == 2)
        #expect(chart.newItem(kind: .milestone, day: 0, row: 0).durationDays == 0)
    }

    // MARK: Working-day starts

    @Test func aWorkingDayTaskStartsOnADaySomebodyWorks() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let task = chart.place(5, 3)
        chart.setResources([ana], on: task)
        let weekend = settled(chart)
        #expect(weekend[task].startDay == 7 && weekend[task].durationDays == 3 && weekend[task].workDays == 3)

        chart.holidays = [Holiday(date: TestSupport.day(2026, 9, 28), name: "Day off")]
        #expect(settled(chart)[task].startDay == 8)

        var sketch = ChartModel(projectStart: TestSupport.monday)
        let loose = sketch.place(5, 3)
        #expect(settled(sketch)[loose].startDay == 5)
    }

    @Test func aSuccessorPushedOntoAWeekendMovesOnToMonday() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let first = chart.place(2, 3)
        let second = chart.place(5, 2, row: 1)
        chart.setResources([ana], on: first)
        chart.setResources([ana], on: second)
        chart.addDependency(from: first, to: second)
        #expect(settled(chart)[second].startDay == 7)
    }

    // MARK: Slack in working days

    @Test func aWeekendIsNoRoomToSlip() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let first = chart.place(0, 5)
        let second = chart.place(7, 5, row: 1)
        chart.setResources([ana], on: first)
        chart.setResources([ana], on: second)
        chart.addDependency(from: first, to: second)
        chart = settled(chart)
        let analysis = chart.criticalPathAnalysis()
        #expect(analysis.slack(for: first) == 0 && analysis.isCritical(first))
        #expect(analysis.workingDaySlackIDs.contains(first))
        #expect(analysis.isCritical(dependency: chart.dependencies[0].id))

        var sketch = ChartModel(projectStart: TestSupport.monday)
        let a = sketch.place(0, 5)
        let b = sketch.place(7, 5, row: 1)
        sketch.addDependency(from: a, to: b)
        let loose = sketch.criticalPathAnalysis()
        #expect(loose.slack(for: a) == 2 && !loose.isCritical(a))
    }

    // MARK: Drawing

    @Test func aPeriodTooNarrowForItsNameIsntNamed() {
        let chart = ChartModel(projectStart: TestSupport.day(2026, 9, 28))
        let months = TimeScaleLayout(chart: chart, metrics: ChartMetrics.compute(for: chart, zoom: 6 / 36, rowScale: 1))
        #expect(months.resolution == .month)
        let names = months.labels.filter(\.major).map(\.text)
        #expect(!names.contains { $0.hasPrefix("September") })
        #expect(names.first?.hasPrefix("October") == true)

        let sunday = ChartModel(projectStart: TestSupport.day(2026, 9, 27))
        let metrics = ChartMetrics.compute(for: sunday, zoom: 1, rowScale: 1)
        let days = TimeScaleLayout(chart: sunday, metrics: metrics)
        #expect(days.labels.filter(\.major).first?.x == metrics.axis.x(1) + 4)
    }

    @Test func aLabelAboveNeverRisesIntoTheHeader() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let top = chart.place(0, 5, row: 0, kind: .summary)
        let lower = chart.place(0, 5, row: 3, kind: .summary)
        let metrics = ChartMetrics.compute(for: chart, zoom: 1, rowScale: 1)
        func label(_ id: UUID) throws -> CGRect {
            let rect = metrics.resolvedRect(for: chart[id], in: chart)
            return try #require(LabelPlacement(item: chart[id], rect: rect, chart: chart, topLimit: metrics.gridTop)?.rect)
        }
        #expect(try label(top).minY >= metrics.gridTop)
        let lowerRect = metrics.resolvedRect(for: chart[lower], in: chart)
        #expect(try label(lower).minY == lowerRect.minY - 19)
    }

    @Test func aDropOnAMilestoneLinksToItsStart() {
        let milestone = CGRect(x: 100, y: 0, width: 20, height: 20)
        #expect(ConnectDrop.anchor(for: .milestone, rect: milestone, at: CGPoint(x: 110, y: 10)) == .start)
        #expect(ConnectDrop.anchor(for: .milestone, rect: milestone, at: CGPoint(x: 128, y: 10)) == .finish)
        let task = CGRect(x: 100, y: 0, width: 90, height: 20)
        #expect(ConnectDrop.anchor(for: .task, rect: task, at: CGPoint(x: 110, y: 10)) == .start)
        #expect(ConnectDrop.anchor(for: .task, rect: task, at: CGPoint(x: 180, y: 10)) == .finish)
    }
}
