import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// Recurring tasks (docs/spec/recurring.md), from Monday 21 September 2026.
@MainActor
struct RecurrenceTests {
    private func chart() -> ChartModel { ChartModel(projectStart: TestSupport.monday) }

    private func starts(_ rule: String, from day: Double = 0, length: Double = 1, holidays: [Date] = []) throws -> [Double] {
        var chart = chart()
        chart.holidays = holidays.map { Holiday(date: $0, name: "") }
        let task = chart.place(day, length)
        chart.setRecurrence(try #require(Recurrence(text: rule)), for: task)
        return chart.occurrences(of: chart[task]).map(\.startDay)
    }

    // MARK: When they fall

    @Test func dailySkipsTheWeekend() throws {
        #expect(try starts("every day until 2026-10-02") == [0, 1, 2, 3, 4, 7, 8, 9, 10, 11])
    }

    @Test func weeklyMovesOffAHolidayAndNotTheOnesAfter() throws {
        #expect(try starts("every week for 4 times", holidays: [TestSupport.day(2026, 9, 28)]) == [0, 8, 14, 21])
        #expect(try starts("every 2 weeks until 2026-10-19") == [0, 14, 28])   // the last day counts
    }

    @Test func oneChosenOnADayOffStaysThere() throws {
        #expect(try starts("weekly for 3 times", from: 5) == [5, 12, 19])      // Saturdays
    }

    @Test func monthlyByDate() throws {
        // 21 October, then Saturday 21 November on the Monday, then 21 December.
        #expect(try starts("every month for 4 times") == [0, 30, 63, 91])
        // The 31st: a Sunday held on 1 February, the last of February held on 1 March, then 31 March.
        #expect(try starts("every month for 4 times", from: 101) == [101, 133, 161, 191])
    }

    @Test func monthlyByWeekday() throws {
        #expect(try starts("every month by weekday for 3 times") == [0, 28, 56])            // third Mondays
        #expect(try starts("every month by weekday for 4 times", from: 9) == [9, 37, 65, 100]) // last Wednesdays
    }

    @Test func oneThatWouldOverlapIsLeftOut() throws {
        #expect(try starts("every day for 3 times", length: 2) == [0, 2, 4])
    }

    @Test func endingBeforeTheFirstLeavesJustIt() throws {
        #expect(try starts("every week until 2026-01-01") == [0])
        #expect(try starts("every day for 500 times").count == 500)
    }

    @Test func aTaskWithPeopleFollowsTheirDays() {
        var chart = chart()
        let person = chart.addResource(name: "Ana")
        chart.resources[0].workCalendar = .fourDay                             // Monday to Thursday
        chart.resources[0].leave = [LeavePeriod(from: TestSupport.day(2026, 9, 30), to: TestSupport.day(2026, 9, 30))]
        let task = chart.place(2, 2)                                           // Wednesday and Thursday
        chart.allocate(resourceID: person, to: task)
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(3)), for: task)
        chart.settleDerivedFields()
        let series = chart.occurrences(of: chart[task])
        #expect(series.map(\.startDay) == [2, 10, 16])                          // past the day's leave
        #expect(series.map(\.durationDays) == [2, 5, 2])                        // Thursday, then the Monday
    }

    // MARK: What follows the series

    @Test func aSummaryAndThePageHoldItAll() {
        var chart = chart()
        let task = chart.place(0, 1, row: 1), other = chart.place(0, 1, row: 2)
        let summary = chart.groupIntoSummary(ids: [task, other])!
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(20)), for: task)
        chart.settleDerivedFields()
        #expect(chart[summary].startDay == 0 && chart[summary].endDay == 134)
        let metrics = ChartPicture.metrics(for: chart)
        #expect(ChartMetrics.dayCount(for: chart) > 134)
        #expect(ChartPicture.contentRect(for: chart, itemIDs: [task], metrics: metrics).maxX >= metrics.xForDay(134))
        #expect(PlanSummary(chart: chart).lastDay == 133)
    }

    @Test func eachOneAsksForItsPeople() {
        var chart = chart()
        let person = chart.addResource(name: "Ana")
        let meeting = chart.place(0, 1), work = chart.place(7, 1, row: 1)
        for id in [meeting, work] { chart.allocate(resourceID: person, to: id) }
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(3)), for: meeting)
        chart.settleDerivedFields()
        let days = chart.resourceUtilization(unit: .hoursPerDay, dayCount: 20).days
        #expect(days.filter { $0.total > 0 }.map(\.day) == [0, 7, 14])
        #expect(days[7].total == 16)
        // Levelling moves the work, never the meeting.
        chart.levelResources()
        #expect(chart[meeting].startDay == 0 && chart[work].startDay == 8)
    }

    @Test func aDeadlineIsMissedByTheLast() {
        var chart = chart()
        let task = chart.place(0, 1), long = chart.place(0, 60, row: 1)
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(3)), for: task)
        chart.setDeadline(TestSupport.day(2026, 10, 2), for: task)
        #expect(chart.deadlineStatus(for: chart[task])?.daysPast == 3)          // Monday 5 October
        #expect(chart.criticalPathAnalysis().slack(for: task) == -3)
        #expect(chart.criticalPathAnalysis().slack(for: long) == 0)
    }

    @Test func itDoesNotDriveThePlansFinish() {
        var chart = chart()
        let task = chart.place(0, 5), meeting = chart.place(0, 1, row: 1)
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(30)), for: meeting)
        let path = chart.criticalPathAnalysis()
        #expect(path.finishDay == 5 && path.isCritical(task) && !path.isCritical(meeting))
    }

    @Test func progressIsOfTheSeries() {
        var chart = chart()
        let task = chart.place(0, 1), other = chart.place(0, 4, row: 1)
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(4)), for: task)
        chart.items[0].percentComplete = 62.5
        #expect(chart.occurrences(of: chart[task]).map(\.percentComplete) == [100, 100, 50, 0])
        // Four days' work against four.
        let summary = chart.groupIntoSummary(ids: [task, other])!
        chart.settleDerivedFields()
        #expect(chart[summary].percentComplete == 31.25)
        #expect(chart.status(of: chart[task], today: 10) == .onTrack)
        #expect(chart.status(of: chart[task], today: 16) == .behind)
    }

    // MARK: Drawing

    @Test func thePicturesDrawEveryOne() throws {
        var chart = chart()
        let task = chart.place(0, 1)
        chart.items[0].name = "Steering meeting"
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(4)), for: task)
        let metrics = ChartPicture.metrics(for: chart)
        let later = metrics.laterOccurrences(of: chart[task], in: chart)
        #expect(later.map(\.rect.minX) == [7, 14, 21].map { metrics.xForDay($0) })
        let svg = SVGChartRenderer.svgDocument(for: chart, metrics: metrics).markup
        #expect(svg.components(separatedBy: "fill=\"url(#grad-").count - 1 == 4)
        #expect(svg.components(separatedBy: "Steering meeting").count - 1 == 1)
        // No room before the first, so its name goes after the last.
        let label = try #require(LabelPlacement(item: chart[task], chart: chart, metrics: metrics))
        #expect(label.spot == .beside && label.rect!.minX > later.last!.rect.maxX)
        chart.items[0].startDay = 28
        #expect(LabelPlacement(item: chart[task], chart: chart, metrics: metrics)?.spot == .before)
    }

    // MARK: Changing them

    @Test func whatOneStartsWith() {
        var chart = chart()
        let task = chart.place(0, 1)
        #expect(chart.startingRecurrence(for: chart[task], unit: .weeks).end == .times(5))
        _ = chart.place(0, 26, row: 1)                                          // to Friday 16 October
        #expect(chart.startingRecurrence(for: chart[task], unit: .weeks).end == .until(TestSupport.day(2026, 10, 16)))
    }

    @Test func separatingKeepsTheFirstsLinks() throws {
        var chart = chart()
        let before = chart.place(0, 1), task = chart.place(1, 1, row: 1)
        chart.addDependency(from: before, to: task)
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(3)), for: task)
        let result = try #require(ChartCommand.separateOccurrences([task]).run(on: chart))
        #expect(result.actionName == "Separate Occurrences")
        let row = result.chart.items.filter { $0.row == 1 }
        #expect(row.map(\.startDay) == [1, 8, 15] && row[0].id == task && Set(row.map(\.id)).count == 3)
        #expect(row.allSatisfy { !$0.isRepeating } && result.chart.dependencies == chart.dependencies)
        #expect(ChartCommand.separateOccurrences([before]).run(on: chart) == nil)
    }

    @Test func separatingLeavesTheNameWhereItWas() {
        var chart = chart()
        let long = chart.place(28, 1), short = chart.place(28, 5, row: 1)
        chart.items[0].name = "Steering meeting"
        chart.items[1].name = "Visit"
        for id in [long, short] { chart.setRecurrence(Recurrence(unit: .weeks, end: .times(3)), for: id) }
        chart.separateOccurrences(of: [long, short])
        // Automatic would put the first name under the second meeting.
        #expect(chart.items.filter { $0.row == 0 }.map(\.labelPosition) == [.before, .hidden, .hidden])
        #expect(chart.items.filter { $0.row == 1 }.map(\.labelPosition) == [nil, .hidden, .hidden])
    }

    // MARK: Files

    @Test func itIsSavedOnlyWhenSet() throws {
        var chart = chart()
        let task = chart.place(0, 1)
        func saved() throws -> String { String(decoding: try ChartFileFormat.encode(ChartProject(chart: chart)), as: UTF8.self) }
        #expect(try !saved().contains("repeats"))
        for text in ["every 2 weeks until 2027-03-26", "every month by weekday for 6 times", "every day for 1 time"] {
            chart.setRecurrence(try #require(Recurrence(text: text)), for: task)
            let back = try ChartFileFormat.decode(Data(try saved().utf8)).activeChart[task].recurrence
            #expect(back == chart[task].recurrence && back?.text == text)
        }
        let odd = try saved().replacingOccurrences(of: "\"days\"", with: "\"fortnights\"")
        #expect(try ChartFileFormat.decode(Data(odd.utf8)).activeChart[task].recurrence == nil)
    }

    @Test func wordsThatAreNotARule() {
        for text in ["", "every", "every week", "weekly until soon", "every 0 weeks for 2 times", "every week by weekday for 2 times",
                     "every week for 0 times", "every week for 501 times"] {
            #expect(Recurrence(text: text) == nil, "\(text)")
        }
        #expect(Recurrence(text: "Fortnightly for 6 times")?.text == "every 2 weeks for 6 times")
    }

    @Test func csvCarriesTheRuleAndMSPDIEachOne() throws {
        var chart = chart()
        let task = chart.place(0, 1)
        chart.items[0].name = "Meeting"
        #expect(!String(decoding: try ChartInterchange.encode(chart, format: .csv), as: UTF8.self).contains("Repeats"))
        chart.setRecurrence(Recurrence(unit: .weeks, end: .times(3)), for: task)
        let csv = try ChartInterchange.decode(ChartInterchange.encode(chart, format: .csv), format: .csv)
        #expect(csv.items.map(\.recurrence) == [chart[task].recurrence])
        let xml = try ChartInterchange.decode(ChartInterchange.encode(chart, format: .mspdi), format: .mspdi)
        #expect(xml.items.map(\.name) == ["Meeting 1", "Meeting 2", "Meeting 3"] && xml.items.map(\.startDay) == [0, 7, 14])
    }

    @Test func aTemplateMovesItsEnd() {
        var chart = chart()
        let task = chart.place(0, 1)
        chart.setRecurrence(Recurrence(unit: .weeks, end: .until(TestSupport.day(2026, 10, 5))), for: task)
        let made = ChartProject(chart: chart).newChart(inWeekOf: TestSupport.day(2027, 2, 3)).activeChart
        #expect(made[task].recurrence?.end == .until(TestSupport.day(2027, 2, 15)))
        #expect(made.occurrences(of: made[task]).count == 3)
    }

    // MARK: Assistant

    @Test func theAssistantSetsAndReadsIt() throws {
        func apply(_ json: String, to chart: ChartModel) throws -> (chart: ChartModel, report: ApplyReport) {
            let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(json.utf8))
            return ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
        }
        var (chart, report) = try apply(Fixtures.repeats, to: chart())
        #expect(chart.named("Steering").recurrence?.text == "every 2 weeks until 2026-11-02")
        #expect(chart.named("Report").recurrence == nil && chart.named("Phase").recurrence == nil)
        #expect(report.problems.count == 2)                                     // "sometimes", and the summary
        let state = ChartSnapshotEncoder.encode(chart).json
        #expect(state.contains(#""repeats":"every 2 weeks until 2026-11-02""#))
        #expect(state.contains(#""occurrences":4"#) && state.contains(#""lastOccurrence":"2026-11-02""#))

        chart = try apply(#"{"summary":"","operations":[{"op":"updateItem","ref":"Steering","repeats":"none"}]}"#, to: chart).chart
        #expect(!chart.named("Steering").isRepeating && !ChartSnapshotEncoder.encode(chart).json.contains("repeats"))
    }
}
