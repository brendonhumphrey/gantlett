import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// The time scale (v0.60): hidden weekends, quarter and fiscal-year header
/// levels, and week labels. The port's `timeScale*` tests pin the same cases.
@MainActor
struct TimeScaleTests {
    private let monday = TestSupport.day(2026, 9, 14)

    private func julian(_ year: Int, _ month: Int, _ day: Int) -> Int {
        CivilDay.julianDay(year: year, month: month, day: day)
    }

    /// A chart from Monday 14 September 2026 whose page is exactly 60 days.
    private func chart(hidesWeekends: Bool = true) -> ChartModel {
        var chart = ChartModel(projectStart: monday)
        chart.projectEnd = chart.date(forDay: 30)
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 14),
                       GanttItem(kind: .task, name: "Weekend job", row: 1, startDay: 5, durationDays: 1)]
        chart.page.hidesWeekends = hidesWeekends
        return chart
    }

    private func metrics(_ chart: ChartModel, zoom: CGFloat = 1) -> ChartMetrics {
        ChartMetrics.compute(for: chart, zoom: zoom, rowScale: 1)
    }

    @Test func civilDaysCountWholeDays() {
        #expect(CivilDay.weekday(julian(2026, 9, 14)) == 0)
        #expect(CivilDay.weekday(julian(2026, 9, 20)) == 6)
        #expect(CivilDay.components(julian(2027, 2, 28) + 1) == (2027, 3, 1))
        #expect(CivilDay.julianDay(of: monday) == julian(2026, 9, 14))
    }

    /// Quarters and years count from the fiscal year's first month, and a
    /// fiscal year is named by the calendar year it ends in.
    @Test func quartersAndYearsFollowTheFiscalYear() {
        #expect(TimeScale.quarterLabel(year: 2026, month: 7, fiscalStart: 7) == "Q1 FY27")
        #expect(TimeScale.yearLabel(year: 2026, month: 7, fiscalStart: 7) == "FY27")
        #expect(TimeScale.quarterLabel(year: 2026, month: 6, fiscalStart: 7) == "Q4 FY26")
        #expect(TimeScale.yearLabel(year: 2026, month: 6, fiscalStart: 7) == "FY26")
        #expect(TimeScale.quarterLabel(year: 2026, month: 8, fiscalStart: 1) == "Q3 2026")
        #expect(TimeScale.yearLabel(year: 2026, month: 8, fiscalStart: 1) == "2026")
        #expect(TimeScale.quarterLabel(year: 2026, month: 9, fiscalStart: 10) == "Q4 FY26")
        #expect(TimeScale.quarterLabel(year: 2026, month: 10, fiscalStart: 10) == "Q1 FY27")
        #expect(TimeScale.isQuarterStart(month: 10, day: 1, fiscalStart: 7))
        #expect(!TimeScale.isQuarterStart(month: 9, day: 1, fiscalStart: 7))
        #expect(TimeScale.isYearStart(month: 7, day: 1, fiscalStart: 7))
    }

    /// Weeks by ISO 8601 number.
    @Test func weekNumbersAreISO() {
        #expect(TimeScale.weekLabel(julian(2026, 9, 14), style: .number) == "W38")
        #expect(TimeScale.weekLabel(julian(2026, 12, 28), style: .number) == "W53")
        #expect(TimeScale.weekLabel(julian(2027, 1, 4), style: .number) == "W1")
    }

    /// Saturdays and Sundays take no width; a bar over a weekend is drawn
    /// across its working days, and one starting on a weekend from Monday.
    @Test func hiddenWeekendsFoldTheAxis() {
        let metrics = metrics(chart())
        #expect(metrics.xForDay(0) == 0)
        #expect(metrics.xForDay(5) == 180)   // Saturday
        #expect(metrics.xForDay(6) == 180)   // Sunday
        #expect(metrics.xForDay(7) == 180)   // Monday
        #expect(metrics.xForDay(8) == 216)   // Tuesday
        #expect(metrics.rect(for: chart().named("Build")).width == 360)
        #expect(metrics.rect(for: chart().named("Weekend job")).minX == 180)
        #expect(metrics.dayCount == 60)
        #expect(metrics.contentWidth == 1584)

        // Shown, every day has its width.
        let shown = self.metrics(chart(hidesWeekends: false))
        #expect(shown.xForDay(6) == 216 && shown.xForDay(7) == 252)
        #expect(shown.contentWidth == 2160)
    }

    /// A column boundary is the working day to its right as a start, and
    /// the midnight after the one to its left as an end; a move steps by
    /// columns, landing on weekdays, and a move of none keeps a weekend.
    @Test func positionsAndMovesLandOnWorkingDays() {
        let axis = metrics(chart()).axis
        #expect(axis.day(forX: 180) == 7)
        #expect(axis.day(forX: 180, bias: .end) == 5)
        #expect(axis.shifted(4, byColumns: 1) == 7)    // Friday → Monday
        #expect(axis.shifted(7, byColumns: -1) == 4)   // Monday → Friday
        #expect(axis.shifted(5, byColumns: 0) == 5)    // Saturday stays
        #expect(axis.shifted(5, byColumns: 1) == 8)    // Saturday → Tuesday
        #expect(axis.shifted(0, byColumns: -1) == -3)  // back over a weekend before day 0
        #expect(axis.edge(5, movedBy: 0.2, bias: .end) == 5)
        #expect(axis.edge(12, movedBy: 1, bias: .end) == 15)  // Friday's end → Monday's
        for day in -20...40 where !axis.isHidden(day) {
            #expect(axis.day(atColumn: axis.column(Double(day))) == Double(day))
        }
    }

    /// The header's levels by day width, quarter between month and year.
    @Test func quarterSitsBetweenMonthAndYear() {
        #expect(TimeScaleLayout.resolution(dayWidth: 30) == .day)
        #expect(TimeScaleLayout.resolution(dayWidth: 20) == .week)
        #expect(TimeScaleLayout.resolution(dayWidth: 10) == .month)
        #expect(TimeScaleLayout.resolution(dayWidth: 3) == .quarter)
        #expect(TimeScaleLayout.resolution(dayWidth: 2) == .year)
    }

    /// The header names fiscal quarters and years, and weeks by number.
    @Test func theHeaderNamesItsPeriods() {
        var chart = chart(hidesWeekends: false)
        chart.projectEnd = chart.date(forDay: 700)
        chart.page.fiscalYearStartMonth = 7
        let quarters = TimeScaleLayout(chart: chart, metrics: metrics(chart, zoom: 3 / 36))
        #expect(quarters.resolution == .quarter)
        // Q1 FY27's ten days from 21 Sep are too narrow for its name (v0.68).
        #expect(Array(quarters.labels.filter(\.major).map(\.text).prefix(3)) == ["Q2 FY27", "Q3 FY27", "Q4 FY27"])
        #expect(quarters.weekends.isEmpty)
        let years = TimeScaleLayout(chart: chart, metrics: metrics(chart, zoom: 2 / 36))
        #expect(Array(years.labels.filter(\.major).map(\.text).prefix(2)) == ["FY27", "FY28"])
        #expect(years.labels.contains { !$0.major && $0.text == "Q1" })

        chart.page.weekLabels = .number
        let days = TimeScaleLayout(chart: chart, metrics: metrics(chart))
        #expect(days.labels.filter(\.major).first?.text == "W38")
        #expect(!days.weekends.isEmpty)

        // Folded weekends: nothing to shade, and no letters for them.
        chart.page.hidesWeekends = true
        let foldedMetrics = metrics(chart)
        let folded = TimeScaleLayout(chart: chart, metrics: foldedMetrics)
        #expect(folded.weekends.isEmpty)
        let letters = folded.labels.filter { !$0.major }
        let weekdays = (0..<foldedMetrics.dayCount).filter { CivilDay.weekday(julian(2026, 9, 14) + $0) < 5 }
        #expect(letters.count == weekdays.count)
    }

    /// The SVG draws the same header, folded.
    @Test func thePictureFoldsToo() {
        var chart = chart()
        chart.page.weekLabels = .number
        let markup = ChartPicture.svgDocument(for: chart).markup
        #expect(markup.contains(">W38</text>") && markup.contains(">W39</text>"))
        let folded = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: ChartPicture.metrics(for: chart))
        chart.page.hidesWeekends = false
        let unfolded = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: ChartPicture.metrics(for: chart))
        #expect(folded.width < unfolded.width)
    }

    /// Saved under `page`, defaults when absent, and the assistant sets them.
    @Test func theTimeScaleIsSavedAndTheAssistantSetsIt() throws {
        var saved = chart()
        saved.page.weekLabels = .number
        saved.page.fiscalYearStartMonth = 4
        let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: saved))).activeChart.page
        #expect(reopened.hidesWeekends && reopened.weekLabels == .number && reopened.fiscalYearStartMonth == 4)
        let older = try JSONDecoder().decode(PageSettings.self, from: Data(#"{"showsTitleBlock":true}"#.utf8))
        #expect(!older.hidesWeekends && older.weekLabels == .date && older.fiscalYearStartMonth == 1)
        let odd = try JSONDecoder().decode(PageSettings.self, from: Data(#"{"weekLabels":"fortnight","fiscalYearStartMonth":13}"#.utf8))
        #expect(odd.weekLabels == .date && odd.fiscalYearStartMonth == 1)

        let plain = chart(hidesWeekends: false)
        let handles = ChartHandleTable(chart: plain)
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.timeScale.utf8))
        let result = ChartOperationApplier.apply(batch.operations, to: plain, handles: handles)
        #expect(result.chart.page.hidesWeekends && result.chart.page.weekLabels == .number)
        #expect(result.chart.page.fiscalYearStartMonth == 7)
        let json = ChartSnapshotEncoder.encode(result.chart).json
        #expect(json.contains(#""hideWeekends":true"#) && json.contains(#""weekLabels":"number""#)
                && json.contains(#""fiscalYearStart":7"#))
        #expect(ChartOperationDescriber.describe(batch.operations, in: plain, handles: handles).first
                == "Hide weekends, label weeks by number, start the fiscal year in July")

        let october = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.fiscalFromOctober.utf8))
        #expect(ChartOperationApplier.apply(october.operations, to: plain, handles: handles).chart.page.fiscalYearStartMonth == 10)

        let refused = try JSONDecoder().decode(OperationBatch.self, from: Data(#"""
            {"operations":[{"op":"setPage","weekLabels":"fortnight","fiscalYearStart":"Smarch"}]}
            """#.utf8))
        let outcome = ChartOperationApplier.apply(refused.operations, to: plain, handles: handles)
        #expect(outcome.chart.page == plain.page)
        #expect(outcome.report.problems.contains { $0.contains("weekLabels") })
        #expect(outcome.report.problems.contains { $0.contains("fiscalYearStart") })
    }
}
