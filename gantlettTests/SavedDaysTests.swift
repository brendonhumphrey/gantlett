import Foundation
import Testing
@testable import gantlett

/// A chart opens on the days it was saved on, whatever the time zone. The
/// port's saved-day tests pin the same cases.
@MainActor
struct SavedDaysTests {
    private static let zones = ["UTC", "Europe/London", "America/New_York", "America/Los_Angeles", "Pacific/Honolulu",
                                "America/Santiago", "Asia/Kolkata", "Asia/Tokyo", "Australia/Brisbane", "Australia/Lord_Howe",
                                "Australia/Sydney", "Pacific/Auckland", "Pacific/Chatham"]

    private func calendar(_ zone: String) -> Calendar {
        var calendar = Calendar(identifier: .gregorian)
        calendar.timeZone = TimeZone(identifier: zone)!
        return calendar
    }

    private func midnight(_ year: Int, _ month: Int, _ day: Int, in calendar: Calendar) -> Date {
        calendar.startOfDay(for: calendar.date(from: DateComponents(year: year, month: month, day: day, hour: 12))!)
    }

    /// Winter and summer starts, with days on both sides of the clock
    /// changes, saved in each zone and read in each.
    @Test(arguments: zones) func aDayIsTheSameDayEverywhere(savedIn: String) {
        let there = calendar(savedIn)
        for zone in Self.zones {
            let here = calendar(zone)
            for start in [(2026, 1, 5), (2026, 5, 4), (2026, 9, 21)] {
                let days = SavedDays(chartStart: midnight(start.0, start.1, start.2, in: there), calendar: here)
                for day in [start, (2026, 3, 30), (2026, 7, 13), (2026, 12, 7), (2027, 2, 1)] {
                    let read = days.here(midnight(day.0, day.1, day.2, in: there))
                    #expect(read == midnight(day.0, day.1, day.2, in: here), "\(day) saved in \(savedIn), read in \(zone)")
                }
            }
        }
    }

    /// A drag can leave half days, which stay half days.
    @Test func aHalfDayStaysOne() {
        let sydney = calendar("Australia/Sydney"), london = calendar("Europe/London")
        let start = midnight(2026, 5, 4, in: sydney), noon = midnight(2026, 5, 6, in: sydney).addingTimeInterval(12 * 3600)
        #expect(SavedDays(chartStart: start, calendar: london).here(noon) == midnight(2026, 5, 6, in: london).addingTimeInterval(12 * 3600))
        #expect(SavedDays(chartStart: start, calendar: sydney).here(noon) == noon)
        // Three in the afternoon in London is not the next day.
        let afternoon = midnight(2026, 5, 6, in: london).addingTimeInterval(15 * 3600)
        #expect(SavedDays(chartStart: midnight(2026, 5, 4, in: london), calendar: london).here(afternoon) == afternoon)
    }

    /// An item left on a half day can go past the chart's start, which moves
    /// by whole days, so it's still a midnight. The port's dates are whole.
    @Test func theStartStaysAMidnight() {
        var chart = ChartModel(projectStart: TestSupport.day(2026, 5, 4))
        let task = chart.place(2, 5)
        chart.extendStart(byDays: 0.5)
        #expect(chart.projectStart == TestSupport.day(2026, 5, 3))
        #expect(chart[task].startDay == 3)
    }

    /// Whole files, from Sydney and Los Angeles, wherever this runs.
    @Test(arguments: [("2026-05-03T14:00:00Z", "2026-12-06T13:00:00Z"), ("2026-05-04T07:00:00Z", "2026-12-07T08:00:00Z")])
    func everyDayInAFileIsRead(start: String, later: String) throws {
        var chart = ChartModel(projectStart: TestSupport.day(2026, 5, 4), projectEnd: TestSupport.day(2026, 12, 7))
        let task = chart.place(0, 5)
        chart.setBaseline()
        chart.page.date = .fixed
        chart.page.fixedDate = TestSupport.day(2026, 12, 7)
        chart.baselines = [ChartBaseline(name: "Earlier", spans: [task: .init(start: TestSupport.day(2026, 5, 4),
                                                                              finish: TestSupport.day(2026, 12, 7))])]
        chart.repairBaselines()
        var root = try JSONSerialization.jsonObject(with: ChartFileFormat.encode(ChartProject(chart: chart))) as! [String: Any]
        var sheets = root["sheets"] as! [[String: Any]]
        var json = sheets[0]["chart"] as! [String: Any]
        json["projectStart"] = start
        json["projectEnd"] = later
        var items = json["items"] as! [[String: Any]]
        items[0]["baselineStart"] = start
        items[0]["baselineFinish"] = later
        json["items"] = items
        var page = json["page"] as! [String: Any]
        page["fixedDate"] = later
        json["page"] = page
        json["baselines"] = (json["baselines"] as! [[String: Any]]).map { baseline in
            var baseline = baseline
            if var spans = baseline["items"] as? [[String: Any]], !spans.isEmpty {
                spans[0]["start"] = start
                spans[0]["finish"] = later
                baseline["items"] = spans
            }
            return baseline
        }
        sheets[0]["chart"] = json
        root["sheets"] = sheets

        let read = try ChartFileFormat.decode(JSONSerialization.data(withJSONObject: root)).activeChart
        let first = TestSupport.day(2026, 5, 4), last = TestSupport.day(2026, 12, 7)
        #expect(read.projectStart == first && read.projectEnd == last)
        #expect(read.page.fixedDate == last)
        #expect(read[task].baselineStart == first && read[task].baselineFinish == last)
        let kept = try #require(read.baselines.first { $0.name == "Earlier" }?.spans?[task])
        #expect(kept.start == first && kept.finish == last)
        // Saved again, it's the same days.
        let again = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: read))).activeChart
        #expect(again == read)
    }

    @Test func theSampleAndTheTemplatesStartOnTheirMondays() throws {
        let sample = try ChartFileFormat.decode(Data(contentsOf: TestSupport.sampleURL))
        #expect(sample.sheets.allSatisfy { $0.chart.projectStart == TestSupport.day(2026, 5, 4) })
        let builtIn = TemplateLibrary.builtIn()
        #expect(!builtIn.isEmpty)
        #expect(builtIn.allSatisfy { $0.project.activeChart.projectStart == TestSupport.day(2026, 1, 5) })
    }
}
