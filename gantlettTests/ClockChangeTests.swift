import Foundation
import Testing
@testable import gantlett

/// Days are counted on the calendar, so a plan that runs past a clock change keeps its weekdays.
/// Only a machine whose own time zone changes its clocks puts this to the test.
@MainActor
struct ClockChangeTests {
    @Test func everyDayStartsAtMidnight() {
        for start in [TestSupport.day(2026, 12, 28), TestSupport.day(2027, 7, 5)] {
            let chart = ChartModel(projectStart: start)
            for day in -400...400 {
                let expected = Calendar.current.date(byAdding: .day, value: day, to: start)!
                #expect(chart.date(forDay: Double(day)) == expected)
                #expect(chart.day(for: expected) == Double(day))
                #expect(abs(chart.day(for: chart.date(forDay: Double(day) + 0.25)) - Double(day) - 0.25) < 0.000_001)
            }
        }
    }

    @Test func aTaskStaysOnItsMonday() {
        for (start, monday) in [(TestSupport.day(2026, 12, 28), TestSupport.day(2027, 7, 5)),
                                (TestSupport.day(2027, 7, 5), TestSupport.day(2028, 1, 10))] {
            var chart = ChartModel(projectStart: start)
            let ana = chart.addResource(name: "Ana")
            var task = GanttItem(kind: .task, name: "Build", row: 0, startDay: chart.day(for: monday), durationDays: 5)
            task.resourceIDs = [ana]
            chart.items = [task]
            chart.settleDerivedFields()
            #expect(chart.date(forDay: chart.items[0].startDay) == monday)
            #expect(chart.items[0].durationDays == 5)
        }
    }

    @Test func extendingTheStartMovesNothing() {
        var chart = ChartModel(projectStart: TestSupport.day(2027, 7, 5))
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 2, durationDays: 5)]
        let before = chart.date(forDay: 2)
        chart.extendStart(byDays: 190)
        #expect(chart.projectStart == TestSupport.day(2026, 12, 27))
        #expect(chart.date(forDay: chart.items[0].startDay) == before)
    }
}
