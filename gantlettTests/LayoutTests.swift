import Foundation
import Testing
@testable import gantlett

/// Layout tidying: Distribute, Sort Rows by Start Date, and Remove Empty
/// Rows. The port's `layout*` tests pin the same cases.
@MainActor
struct LayoutTests {
    private func task(_ name: String, row: Int, start: Double, days: Double = 2) -> GanttItem {
        GanttItem(kind: .task, name: name, row: row, startDay: start, durationDays: days)
    }

    /// The outermost stay; the rest are spaced evenly, on whole days
    /// horizontally and whole rows vertically, in their order.
    @Test func distributeSpacesEvenlyBetweenTheEnds() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [task("A", row: 0, start: 0), task("B", row: 1, start: 2), task("C", row: 5, start: 3),
                       task("D", row: 9, start: 10)]
        let ids = Set(chart.items.map(\.id))
        let changed1 = chart.distributeHorizontally(ids: ids)
        #expect(changed1)
        #expect(chart.items.map(\.startDay) == [0, 3, 7, 10])
        let changed2 = chart.distributeVertically(ids: ids)
        #expect(changed2)
        #expect(chart.items.map(\.row) == [0, 3, 6, 9])

        // Two aren't enough to distribute.
        let two: Set<UUID> = [chart.items[0].id, chart.items[1].id]
        let changed3 = chart.distributeHorizontally(ids: two)
        #expect(!changed3)
    }

    /// Every level of the outline is ordered by start, summaries above
    /// their children, and schedule items go back into the rows schedule
    /// items used, so a note between them stays in its row.
    @Test func sortRowsMakesAWaterfall() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let phase = GanttItem(kind: .summary, name: "Phase", row: 0, startDay: 0, durationDays: 1)
        var late = task("Late", row: 1, start: 8)
        var early = task("Early", row: 2, start: 1)
        late.parentID = phase.id
        early.parentID = phase.id
        let note = GanttItem(kind: .text, name: "Note", row: 3, startDay: 0, durationDays: 0)
        let first = task("First", row: 4, start: 0)
        // A note beside "Late", on its row, which follows it.
        let aside = GanttItem(kind: .text, name: "Aside", row: 1, startDay: 11, durationDays: 0)
        chart.items = [phase, late, early, note, first, aside]
        chart.recomputeSummarySpans()

        let changed4 = chart.sortRowsByStart()
        #expect(changed4)
        // "First" starts on day 0, before the phase, which starts with "Early" on day 1.
        #expect(chart.named("First").row == 0)
        #expect(chart.named("Phase").row == 1)
        #expect(chart.named("Early").row == 2)
        #expect(chart.named("Late").row == 4)
        #expect(chart.named("Note").row == 3)
        #expect(chart.named("Aside").row == 4)
        let changed5 = chart.sortRowsByStart()
        #expect(!changed5)
    }

    /// Empty rows close up; a tall text box keeps the rows it covers, and
    /// a time bar doesn't count.
    @Test func removeEmptyRowsClosesGaps() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var box = GanttItem(kind: .textBox, name: "Box", row: 8, startDay: 0, durationDays: 3)
        box.heightRows = 4 // 2.8 rows tall: one row either side
        chart.items = [task("A", row: 2, start: 0), task("B", row: 4, start: 0), box,
                       GanttItem(kind: .timeBar, name: "Now", row: 20, startDay: 3, durationDays: 0)]
        let changed6 = chart.removeEmptyRows()
        #expect(changed6)
        #expect(chart.named("A").row == 0)
        #expect(chart.named("B").row == 1)
        #expect(chart.named("Box").row == 3)
        #expect(chart.named("Now").row == 20)
        let changed7 = chart.removeEmptyRows()
        #expect(!changed7)
    }
}
