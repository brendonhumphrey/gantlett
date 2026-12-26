import Foundation
import CoreGraphics

// MARK: - Calendar days

/// Whole calendar days as Julian day numbers, so the header and the folded
/// axis count days by arithmetic rather than by adding seconds to a date,
/// which a daylight-saving change would throw a day out. The Linux port
/// counts the same way through `QDate`, which is a Julian day number.
nonisolated enum CivilDay {
    static func julianDay(year: Int, month: Int, day: Int) -> Int {
        let a = (month - 14) / 12
        return (1461 * (year + 4800 + a)) / 4 + (367 * (month - 2 - 12 * a)) / 12
            - (3 * ((year + 4900 + a) / 100)) / 4 + day - 32075
    }

    /// The Julian day of `date`'s calendar day in `calendar`.
    static func julianDay(of date: Date, calendar: Calendar = .current) -> Int {
        let parts = calendar.dateComponents([.year, .month, .day], from: date)
        return julianDay(year: parts.year ?? 2000, month: parts.month ?? 1, day: parts.day ?? 1)
    }

    static func components(_ julianDay: Int) -> (year: Int, month: Int, day: Int) {
        var l = julianDay + 68569
        let n = 4 * l / 146097
        l -= (146097 * n + 3) / 4
        let i = 4000 * (l + 1) / 1461001
        l = l - 1461 * i / 4 + 31
        let j = 80 * l / 2447
        let day = l - 2447 * j / 80
        l = j / 11
        return (100 * (n - 49) + i + l, j + 2 - 12 * l, day)
    }

    /// Monday 0 through Sunday 6.
    static func weekday(_ julianDay: Int) -> Int { ((julianDay % 7) + 7) % 7 }

    /// The day's date at midnight in `calendar`, for formatting a label.
    static func date(_ julianDay: Int, calendar: Calendar = .current) -> Date {
        let (year, month, day) = components(julianDay)
        return calendar.date(from: DateComponents(year: year, month: month, day: day)) ?? .distantPast
    }
}

// MARK: - The axis

/// Where each day sits across the page: `dayWidth` per day, or, with
/// weekends hidden, per working day, Saturday's and Sunday's columns
/// taking no width (see docs/spec/time-scale.md). Everything that places
/// a day on the page goes through here, by way of `ChartMetrics`, so the
/// canvas, the bands, and every picture fold the same way.
nonisolated struct DayAxis: Equatable, Sendable {
    var dayWidth: CGFloat
    var hidesWeekends = false
    /// The weekday of day 0, Monday 0 through Sunday 6.
    var firstWeekday = 0
    /// Where day 0 sits across the page: after the label column, when the
    /// chart shows one, and otherwise at the page's left edge.
    var origin: CGFloat = 0

    /// Which of a column boundary's days a position means: a start is the
    /// day on its right, an end the midnight after the day on its left.
    enum Bias { case start, end }

    /// The weekday index (Monday 0) of `date` in `calendar`.
    static func weekdayIndex(of date: Date, calendar: Calendar = .current) -> Int {
        (calendar.component(.weekday, from: date) + 5) % 7
    }

    func weekday(_ day: Int) -> Int { ((firstWeekday + day) % 7 + 7) % 7 }

    /// Whether `day` takes no width.
    func isHidden(_ day: Int) -> Bool { hidesWeekends && weekday(day) >= 5 }

    /// The columns before whole day `day`: the working days in 0..<day,
    /// counted back from zero for a negative day.
    func columns(before day: Int) -> Int {
        guard hidesWeekends else { return day }
        let weeks = Int((Double(day) / 7).rounded(.down))
        var count = weeks * 5
        for offset in 0..<(day - weeks * 7) where weekday(offset) < 5 { count += 1 }
        return count
    }

    /// `day` in columns: a working day's fraction counts, a hidden one's doesn't.
    func column(_ day: Double) -> Double {
        guard hidesWeekends else { return day }
        let whole = day.rounded(.down)
        let n = Int(whole)
        return Double(columns(before: n)) + (isHidden(n) ? 0 : day - whole)
    }

    func x(_ day: Double) -> CGFloat { origin + CGFloat(column(day)) * dayWidth }

    /// The day drawn in whole column `column`: the working day that many
    /// working days on from day 0.
    func day(inColumn column: Int) -> Int {
        guard hidesWeekends else { return column }
        let weeks = Int((Double(column) / 5).rounded(.down))
        var remaining = column - weeks * 5
        var offset = 0
        while true {
            if weekday(offset) < 5 {
                if remaining == 0 { break }
                remaining -= 1
            }
            offset += 1
        }
        return weeks * 7 + offset
    }

    func day(atColumn column: Double, bias: Bias = .start) -> Double {
        guard hidesWeekends else { return column }
        let whole = column.rounded(.down)
        let n = Int(whole)
        if whole == column && bias == .end { return Double(day(inColumn: n - 1) + 1) }
        return Double(day(inColumn: n)) + (column - whole)
    }

    func day(forX x: CGFloat, bias: Bias = .start) -> Double {
        day(atColumn: Double((x - origin) / dayWidth), bias: bias)
    }

    /// `day` moved `columns` columns, on a whole day: a move steps from
    /// column to column, so with weekends hidden it moves by working days
    /// and lands on a weekday. A move of no columns keeps a weekend day.
    func shifted(_ day: Double, byColumns columns: Int) -> Double {
        guard hidesWeekends, columns != 0 else { return (day + Double(columns)).rounded() }
        let start = Int(day.rounded())
        return Double(self.day(inColumn: self.columns(before: start) + columns))
    }

    /// An edge at `day` moved `columns` columns, as a resize moves it:
    /// onto a column boundary, a start taking the day to its right and an
    /// end the day to its left.
    func edge(_ day: Double, movedBy columns: Double, bias: Bias) -> Double {
        guard hidesWeekends else { return (day + columns).rounded() }
        return self.day(atColumn: (column(day) + columns).rounded(), bias: bias)
    }
}

// MARK: - Labels

/// How the header names its periods, shared by the canvas and the SVG so
/// the two can't disagree, and pinned by the same cases as the port's.
nonisolated enum TimeScale {
    /// The width a period's name needs in the header, estimated the same
    /// way on every platform (6.5 points a character and its inset), so
    /// they leave out the same names.
    static func estimatedNameWidth(_ text: String) -> CGFloat {
        CGFloat(text.count) * 6.5 + 8
    }

    /// ISO 8601 week number of the week holding `julianDay`.
    static func isoWeek(_ julianDay: Int) -> Int {
        // The week's Thursday decides its year.
        let thursday = julianDay - CivilDay.weekday(julianDay) + 3
        let year = CivilDay.components(thursday).year
        return (thursday - CivilDay.julianDay(year: year, month: 1, day: 1)) / 7 + 1
    }

    /// A week's name, from its Monday: "21 Sep" in the locale's order, or "W38".
    static func weekLabel(_ julianDay: Int, style: WeekLabels, calendar: Calendar = .current) -> String {
        switch style {
        case .date: CivilDay.date(julianDay, calendar: calendar).formatted(.dateTime.day().month(.abbreviated))
        case .number: "W\(isoWeek(julianDay))"
        }
    }

    /// The fiscal quarter (1–4) a month falls in.
    static func quarter(month: Int, fiscalStart: Int) -> Int {
        ((month - fiscalStart + 12) % 12) / 3 + 1
    }

    /// The fiscal year a month falls in, named by the calendar year it ends in.
    static func fiscalYear(year: Int, month: Int, fiscalStart: Int) -> Int {
        fiscalStart == 1 || month < fiscalStart ? year : year + 1
    }

    /// "2026", or "FY27" for a fiscal year.
    static func yearLabel(year: Int, month: Int, fiscalStart: Int) -> String {
        let fiscal = fiscalYear(year: year, month: month, fiscalStart: fiscalStart)
        return fiscalStart == 1 ? "\(fiscal)" : "FY" + String(format: "%02d", fiscal % 100)
    }

    /// "Q3 2026", or "Q1 FY27" for a fiscal year.
    static func quarterLabel(year: Int, month: Int, fiscalStart: Int) -> String {
        "Q\(quarter(month: month, fiscalStart: fiscalStart)) " + yearLabel(year: year, month: month, fiscalStart: fiscalStart)
    }

    static func isQuarterStart(month: Int, day: Int, fiscalStart: Int) -> Bool {
        day == 1 && (month - fiscalStart + 12) % 3 == 0
    }

    static func isYearStart(month: Int, day: Int, fiscalStart: Int) -> Bool {
        day == 1 && month == fiscalStart
    }
}

// MARK: - The header and grid

/// The date header's labels, the grid's vertical lines, and the weekend
/// shading, worked out once for `GridLayer` and `SVGChartRenderer` to
/// draw, so the canvas and every picture show the same header.
struct TimeScaleLayout {
    /// The level of time detail, coarsening as the chart zooms out, and
    /// always the finest still legible at the current day width.
    enum Resolution { case day, week, month, quarter, year }

    struct Line: Equatable {
        var x: CGFloat
        var strength: Double
        var width: CGFloat
    }

    struct Label: Equatable {
        var text: String
        var x: CGFloat
        /// Down the header, as a share of its height.
        var y: CGFloat
        /// The period's name (drawn at caption size in the header's text
        /// colour), or a cell's detail (drawn small and faint).
        var major: Bool
        /// A detail's point size.
        var size: CGFloat = 9
        var centered = false
    }

    static func resolution(dayWidth: CGFloat) -> Resolution {
        if dayWidth > 24 { return .day }
        if dayWidth > 14 { return .week }
        if dayWidth > 5 { return .month }
        if dayWidth > 2.2 { return .quarter }
        return .year
    }

    let resolution: Resolution
    private(set) var lines: [Line] = []
    private(set) var labels: [Label] = []
    /// Weekend columns to shade, as (x, width).
    private(set) var weekends: [(x: CGFloat, width: CGFloat)] = []

    init(chart: ChartModel, metrics: ChartMetrics, calendar: Calendar = .current) {
        let axis = metrics.axis
        let dayCount = metrics.dayCount
        let fiscalStart = chart.page.fiscalYearStartMonth
        let origin = CivilDay.julianDay(of: chart.projectStart, calendar: calendar)
        resolution = Self.resolution(dayWidth: metrics.dayWidth)
        let days = (0...dayCount).map { CivilDay.components(origin + $0) }
        func x(_ day: Int) -> CGFloat { axis.x(Double(day)) }
        func isWeekStart(_ day: Int) -> Bool { CivilDay.weekday(origin + day) == 0 }
        func isMonthStart(_ day: Int) -> Bool { day == 0 || days[day].day == 1 }
        func isQuarterStart(_ day: Int) -> Bool {
            day == 0 || TimeScale.isQuarterStart(month: days[day].month, day: days[day].day, fiscalStart: fiscalStart)
        }
        func isYearStart(_ day: Int) -> Bool {
            day == 0 || TimeScale.isYearStart(month: days[day].month, day: days[day].day, fiscalStart: fiscalStart)
        }
        func line(at day: Int, _ strength: Double, _ width: CGFloat) {
            lines.append(Line(x: x(day), strength: strength, width: width))
        }
        /// A period's name at its start, left out when its cell (the part
        /// of a week or month at the page's left edge, say) is too narrow
        /// to hold it rather than drawn cut off.
        func periodName(_ text: String, from day: Int, to end: Int, y: CGFloat = 0.5) {
            guard x(end) - x(day) >= TimeScale.estimatedNameWidth(text) else { return }
            labels.append(Label(text: text, x: x(day) + 4, y: y, major: true))
        }
        func detail(_ text: String, centeredAt x: CGFloat, size: CGFloat = 9) {
            labels.append(Label(text: text, x: x, y: 0.8, major: false, size: size, centered: true))
        }
        /// The day-of-month number in each day cell, sparsified to
        /// Monday-only once every day's two-digit number would collide
        /// (see `ChartMetrics.showsDailyDayNumbers`).
        func dayNumbers() {
            let everyDay = metrics.showsDailyDayNumbers
            for day in 0..<dayCount where !axis.isHidden(day) && (everyDay || isWeekStart(day)) {
                detail("\(days[day].day)", centeredAt: x(day) + metrics.dayWidth / 2, size: ChartMetrics.dayNumberFontSize)
            }
        }
        /// Each span between consecutive starts, as (start, end) days.
        func spans(_ isStart: (Int) -> Bool) -> [(Int, Int)] {
            let starts = (0..<dayCount).filter(isStart)
            return zip(starts, starts.dropFirst() + [dayCount]).map { ($0, $1) }
        }

        // Weekend shading, until the resolution is too coarse to read it,
        // and never with weekends folded away.
        if resolution == .day || resolution == .week || resolution == .month {
            if !axis.hidesWeekends {
                for day in 0..<dayCount where CivilDay.weekday(origin + day) >= 5 {
                    weekends.append((x(day), metrics.dayWidth))
                }
            }
            // The chart's holidays are shaded as weekends are, and aren't
            // folded away with them.
            for day in chart.holidayDays.sorted() where day >= 0 && day < dayCount && !axis.isHidden(day)
                && (axis.hidesWeekends || CivilDay.weekday(origin + day) < 5) {
                weekends.append((x(day), metrics.dayWidth))
            }
        }

        switch resolution {
        case .day:
            // Every day's line, stronger at each week's start.
            for day in 0...dayCount where !axis.isHidden(day) {
                let weekStart = isWeekStart(day)
                line(at: day, weekStart ? 0.35 : 0.15, weekStart ? 1 : 0.5)
            }
            for (day, end) in spans(isWeekStart) {
                periodName(TimeScale.weekLabel(origin + day, style: chart.page.weekLabels, calendar: calendar), from: day, to: end, y: 0.35)
            }
            let letters = calendar.veryShortWeekdaySymbols
            for day in 0..<dayCount where !axis.isHidden(day) {
                // Calendar symbols start on Sunday.
                detail(letters[(CivilDay.weekday(origin + day) + 1) % 7], centeredAt: x(day) + metrics.dayWidth / 2)
            }

        case .week:
            for day in 0...dayCount where isWeekStart(day) { line(at: day, 0.3, 1) }
            for (day, end) in spans(isWeekStart) {
                periodName(TimeScale.weekLabel(origin + day, style: chart.page.weekLabels, calendar: calendar), from: day, to: end)
            }
            dayNumbers()

        case .month:
            for day in 0...dayCount where isMonthStart(day) { line(at: day, 0.3, 1) }
            for (day, end) in spans(isMonthStart) {
                let date = CivilDay.date(origin + day, calendar: calendar)
                periodName(date.formatted(.dateTime.month(.wide).year(.twoDigits)), from: day, to: end)
            }
            dayNumbers()

        case .quarter:
            for day in 0...dayCount where isMonthStart(day) {
                if isQuarterStart(day) { line(at: day, 0.35, 1) } else { line(at: day, 0.15, 0.5) }
            }
            for (day, end) in spans(isQuarterStart) {
                periodName(TimeScale.quarterLabel(year: days[day].year, month: days[day].month, fiscalStart: fiscalStart), from: day, to: end)
            }
            // Each month named in its own cell.
            for (start, end) in spans(isMonthStart) {
                let width = x(end) - x(start)
                let name = calendar.shortMonthSymbols[days[start].month - 1]
                let shown = width >= 28 ? name : width >= 8 ? String(name.prefix(1)) : ""
                if !shown.isEmpty { detail(shown, centeredAt: (x(start) + x(end)) / 2) }
            }

        case .year:
            for day in 0...dayCount where isQuarterStart(day) {
                if isYearStart(day) { line(at: day, 0.35, 1) } else { line(at: day, 0.15, 0.5) }
            }
            for (day, end) in spans(isYearStart) {
                periodName(TimeScale.yearLabel(year: days[day].year, month: days[day].month, fiscalStart: fiscalStart), from: day, to: end)
            }
            for (start, end) in spans(isQuarterStart) where x(end) - x(start) >= 18 {
                let quarter = TimeScale.quarter(month: days[start].month, fiscalStart: fiscalStart)
                detail("Q\(quarter)", centeredAt: (x(start) + x(end)) / 2)
            }
        }
    }
}
