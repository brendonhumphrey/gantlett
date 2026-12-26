import Foundation
import Testing
#if canImport(AppKit)
import AppKit
#endif
@testable import gantlett

/// Plans from pictures (v0.63): the rules on recognised text, and Vision
/// itself on pictures drawn here.
@MainActor
struct PicturePlanTests {
    private let today = TestSupport.day(2026, 9, 21)

    private func chart(_ picture: RecognizedPicture) throws -> ChartModel {
        try PictureRecognizer.chart(from: picture, today: today)
    }

    private func day(_ chart: ChartModel, _ name: String) -> Date {
        Calendar.current.startOfDay(for: chart.date(forDay: chart.named(name).startDay))
    }

    /// A header row names the columns in CSV import's own words.
    @Test func aTableWithAHeader() throws {
        let picture = RecognizedPicture(tables: [[
            ["Task", "Start", "Finish", "Owner", "% Complete"],
            ["Discovery", "21 Sep 2026", "2 Oct 2026", "Ana", "100%"],
            ["Build", "5 Oct 2026", "23 Oct 2026", "Sam", "40%"],
            ["", "", "", "", ""],
        ]])
        let chart = try chart(picture)
        #expect(chart.items.map(\.name) == ["Discovery", "Build"])
        #expect(day(chart, "Build") == TestSupport.day(2026, 10, 5))
        #expect(chart.named("Build").durationDays == 19)
        #expect(chart.named("Build").percentComplete == 40)
        #expect(chart.resources.map(\.name).sorted() == ["Ana", "Sam"])
    }

    /// Without a header, columns are known by what they hold, and a row
    /// with no date follows the one before it.
    @Test func aTableWithoutAHeader() throws {
        let picture = RecognizedPicture(tables: [[
            ["1", "Discovery phase", "21 Sep 2026", "2w"],
            ["2", "Design", "5 Oct 2026", "5 days"],
            ["3", "Build and test", "", "3 weeks"],
        ]])
        let chart = try chart(picture)
        #expect(chart.items.map(\.name) == ["Discovery phase", "Design", "Build and test"])
        #expect(chart.named("Discovery phase").durationDays == 14)
        #expect(day(chart, "Build and test") == TestSupport.day(2026, 10, 10))
        #expect(chart.named("Build and test").durationDays == 21)
        #expect(chart.dependencies.count == 1)
    }

    /// Names against single dates are a list of key dates: milestones.
    @Test func aTableOfKeyDates() throws {
        let picture = RecognizedPicture(tables: [[
            ["Kickoff", "21 Sep 2026"],
            ["Design review", "12 Oct 2026"],
            ["Launch", "30 Nov 2026"],
        ]])
        let chart = try chart(picture)
        #expect(chart.items.allSatisfy { $0.kind == .milestone })
        #expect(day(chart, "Launch") == TestSupport.day(2026, 11, 30))
    }

    /// One task per line: a title left out, a phase over the lines beneath
    /// it, durations and dates read, and undated lines following in turn.
    @Test func linesOfAWhiteboard() throws {
        let picture = RecognizedPicture(lines: [
            "Retrofit plan",
            "Prepare:",
            "- Discovery 2w",
            "• Design 5 days",
            "Build:",
            "1. Build 3 weeks",
            "2) Review",
            "Launch 30 Nov 2026",
        ], title: "Retrofit plan")
        let chart = try chart(picture)
        #expect(chart.items.map(\.name) == ["Prepare", "Discovery", "Design", "Build", "Build", "Review", "Launch"])
        #expect(chart.items.filter { $0.kind == .summary }.map(\.name) == ["Prepare", "Build"])
        let discovery = chart.items[1], design = chart.items[2]
        #expect(Calendar.current.startOfDay(for: chart.date(forDay: discovery.startDay)) == today)
        #expect(discovery.durationDays == 14 && design.durationDays == 5)
        #expect(design.startDay == discovery.endDay)
        #expect(chart.named("Review").durationDays == Double(PicturePlanReader.defaultDuration))
        #expect(chart.named("Launch").kind == .milestone)
        #expect(day(chart, "Launch") == TestSupport.day(2026, 11, 30))
        #expect(chart.items[1].parentID == chart.items[0].id)
    }

    /// Two dates on a line are its start and finish.
    @Test func aLineWithTwoDates() throws {
        let chart = try chart(RecognizedPicture(lines: ["Pilot from 2 Nov 2026 to 13 Nov 2026"]))
        #expect(chart.items.map(\.name) == ["Pilot"])
        #expect(day(chart, "Pilot") == TestSupport.day(2026, 11, 2))
        #expect(chart.named("Pilot").durationDays == 12)
    }

    @Test func nothingPlanShaped() {
        #expect(throws: PicturePlanError.nothingFound) { try chart(RecognizedPicture()) }
        #expect(PicturePlanError.nothingFound.errorDescription
                == "No plan could be read from this picture. It needs a table of tasks, or a list with one task per line.")
    }

    @Test func durationsAndPercents() {
        #expect(PicturePlanReader.duration(in: "10d") == 10)
        #expect(PicturePlanReader.duration(in: "2 weeks") == 14)
        #expect(PicturePlanReader.duration(in: "1 month") == 30)
        #expect(PicturePlanReader.duration(in: "3/10") == nil)
        #expect(PicturePlanReader.percent(in: "40%") == 40)
    }

    #if canImport(AppKit)
    /// Draws lines of text as a picture, as a screenshot or a printout would be.
    private func picture(of lines: [String]) throws -> URL {
        let size = NSSize(width: 900, height: 60 + 44 * lines.count)
        let image = NSImage(size: size, flipped: true) { rect in
            NSColor.white.setFill()
            rect.fill()
            let attributes: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: 26), .foregroundColor: NSColor.black]
            for (index, line) in lines.enumerated() {
                (line as NSString).draw(at: NSPoint(x: 40, y: 30 + 44 * CGFloat(index)), withAttributes: attributes)
            }
            return true
        }
        let bitmap = try #require(image.tiffRepresentation.flatMap(NSBitmapImageRep.init(data:)))
        let url = try TestSupport.temporaryDirectory().appendingPathComponent("plan.png")
        try #require(bitmap.representation(using: .png, properties: [:])).write(to: url)
        return url
    }

    /// A printed schedule: a ruled table with a header row.
    private func pictureOfTable(_ rows: [[String]]) throws -> URL {
        let columnWidths: [CGFloat] = [300, 220, 220]
        let rowHeight: CGFloat = 48
        let size = NSSize(width: columnWidths.reduce(80, +), height: 80 + rowHeight * CGFloat(rows.count))
        let image = NSImage(size: size, flipped: true) { rect in
            NSColor.white.setFill()
            rect.fill()
            NSColor.black.setStroke()
            let attributes: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: 24), .foregroundColor: NSColor.black]
            for (r, row) in rows.enumerated() {
                var x: CGFloat = 40
                for (c, cell) in row.enumerated() {
                    let box = NSRect(x: x, y: 40 + rowHeight * CGFloat(r), width: columnWidths[c], height: rowHeight)
                    NSBezierPath(rect: box).stroke()
                    (cell as NSString).draw(at: NSPoint(x: box.minX + 10, y: box.minY + 10), withAttributes: attributes)
                    x += columnWidths[c]
                }
            }
            return true
        }
        let bitmap = try #require(image.tiffRepresentation.flatMap(NSBitmapImageRep.init(data:)))
        let url = try TestSupport.temporaryDirectory().appendingPathComponent("table.png")
        try #require(bitmap.representation(using: .png, properties: [:])).write(to: url)
        return url
    }

    @Test func visionReadsAPrintedTable() async throws {
        let url = try pictureOfTable([["Task", "Start", "Finish"],
                                      ["Discovery", "21 Sep 2026", "2 Oct 2026"],
                                      ["Design", "5 Oct 2026", "16 Oct 2026"],
                                      ["Build", "19 Oct 2026", "13 Nov 2026"]])
        let recognized = try await PictureRecognizer.recognize(url: url)
        let chart = try PictureRecognizer.chart(from: recognized, today: today)
        #expect(chart.items.map(\.name) == ["Discovery", "Design", "Build"])
        #expect(day(chart, "Build") == TestSupport.day(2026, 10, 19))
        #expect(chart.named("Build").durationDays == 26)
    }

    /// Vision reads a drawn list, and the plan comes out of it.
    @Test func visionReadsAPictureOfAPlan() async throws {
        let url = try picture(of: ["Discovery 2 weeks", "Design 5 days", "Build 3 weeks", "Launch 30 Nov 2026"])
        let recognized = try await PictureRecognizer.recognize(url: url)
        let chart = try PictureRecognizer.chart(from: recognized, today: today)
        #expect(chart.items.map(\.name) == ["Discovery", "Design", "Build", "Launch"])
        #expect(chart.named("Build").durationDays == 21)
        #expect(chart.named("Launch").kind == .milestone)
    }
    #endif
}
