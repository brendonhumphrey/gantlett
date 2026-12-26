import CoreGraphics
import Foundation
import SwiftUI
import Testing
@testable import gantlett

/// Themes: what follows a theme and what doesn't, the file format old
/// and new builds read, and the tabs' lock. The port's `themes*` tests in
/// tst_model pin the same cases.
@MainActor
struct ThemeTests {
    private func chart() -> (ChartModel, task: UUID, milestone: UUID, custom: UUID) {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let task = GanttItem(kind: .task, name: "Build", row: 0, startDay: 2, durationDays: 10)
        let milestone = GanttItem(kind: .milestone, name: "Launch", row: 1, startDay: 12, durationDays: 0)
        var custom = GanttItem(kind: .task, name: "Brand", row: 2, startDay: 0, durationDays: 3)
        custom.themeColor = .custom
        custom.color = ItemColor(hex: "123456")
        chart.items = [task, milestone, custom]
        chart.settleDerivedFields()
        return (chart, task.id, milestone.id, custom.id)
    }

    @Test func newItemsTakeTheirKindsThemeColour() {
        let (chart, task, milestone, custom) = chart()
        #expect(chart.item(withID: task)?.color == ItemColor(hex: "4A90D9"))
        #expect(chart.item(withID: milestone)?.color == ItemColor(hex: "E0533D"))
        #expect(chart.item(withID: custom)?.color == ItemColor(hex: "123456"))
    }

    /// Changing theme recolours what follows it and leaves chosen colours
    /// alone, unless asked to restyle everything.
    @Test func changingThemeKeepsCustomColoursUnlessAsked() {
        var (chart, task, _, custom) = chart()
        #expect(chart.hasCustomColors)
        chart.applyTheme(.blueprint)
        #expect(chart.item(withID: task)?.color == ChartTheme.blueprint.kindColors[.task])
        #expect(chart.item(withID: custom)?.color == ItemColor(hex: "123456"))

        chart.applyTheme(.monochrome, restyleCustom: true)
        #expect(chart.item(withID: custom)?.themeColor == .kindDefault)
        #expect(chart.item(withID: custom)?.color == ChartTheme.monochrome.kindColors[.task])
        #expect(!chart.hasCustomColors)
    }

    /// A swatch stores its slot, so the item is still that slot, in the
    /// new palette's colour, after the theme changes. Opacity is the
    /// item's own throughout.
    @Test func paletteSlotsFollowTheTheme() {
        var (chart, task, _, _) = chart()
        chart.items[0].color.opacity = 0.5
        chart.setColor(.palette(2), for: task)
        #expect(chart.item(withID: task)?.color == ItemColor(red: ChartTheme.classic.palette[2].red,
                                                              green: ChartTheme.classic.palette[2].green,
                                                              blue: ChartTheme.classic.palette[2].blue, opacity: 0.5))
        chart.applyTheme(.colorBlindSafe)
        #expect(chart.item(withID: task)?.color.matchesRGB(ChartTheme.colorBlindSafe.palette[2]) == true)
        #expect(chart.item(withID: task)?.color.opacity == 0.5)
    }

    /// The file keeps each item's resolved colour where it always was, so
    /// an older build shows the right colours, with the reference and the
    /// theme beside it; and a theme with unknown values still opens.
    @Test func themesSurviveSavingAndStayReadableByOlderBuilds() throws {
        var (chart, task, _, _) = chart()
        chart.applyTheme(.presentation)
        chart.setColor(.palette(4), for: task)
        let data = try ChartFileFormat.encode(ChartProject(chart: chart))
        let reopened = try ChartFileFormat.decode(data).activeChart
        #expect(reopened.theme == chart.theme)
        #expect(reopened.items == chart.items)

        let json = try #require(try JSONSerialization.jsonObject(with: data) as? [String: Any])
        let item = try #require(((json["sheets"] as? [[String: Any]])?.first?["chart"] as? [String: Any])?["items"] as? [[String: Any]])
        #expect(item[0]["themeColor"] as? String == "palette5")
        #expect(item[0]["color"] != nil)

        let future = #"{"baseID":"neon","name":"Neon","barCorners":"hexagonal","milestoneShape":"star","textScale":9}"#
        let theme = try JSONDecoder().decode(ChartTheme.self, from: Data(future.utf8))
        #expect(theme.name == "Neon")
        #expect(theme.barCorners == .rounded)
        #expect(theme.milestoneShape == .triangle)
        #expect(theme.textScale == 2)
        #expect(theme.palette == ChartTheme.classic.palette)
    }

    /// A file from before themes opens in Classic. Items still in the
    /// default they were made with (the Mac's blue, or the port's colour
    /// for their kind) follow the theme; anything else was chosen.
    @Test func filesFromBeforeThemesOpenInClassic() throws {
        let macBlue = ItemColor(hex: "007AFF")
        let items: [[String: Any]] = [
            ["kind": "milestone", "name": "Mac default", "row": 0, "startDay": 0, "durationDays": 0,
             "color": ["red": macBlue.red, "green": macBlue.green, "blue": macBlue.blue, "opacity": 1]],
            ["kind": "summary", "name": "Port default", "row": 1, "startDay": 0, "durationDays": 2,
             "color": ["red": 0x3A / 255.0, "green": 0x3F / 255.0, "blue": 0x4B / 255.0, "opacity": 1]],
            ["kind": "task", "name": "Chosen", "row": 2, "startDay": 0, "durationDays": 2,
             "color": ["red": 0.2, "green": 0.6, "blue": 0.4, "opacity": 1]],
        ]
        let decoded = try items.map { try JSONDecoder().decode(GanttItem.self, from: JSONSerialization.data(withJSONObject: $0)) }
        #expect(decoded.map(\.themeColor) == [.kindDefault, .kindDefault, .custom])

        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = decoded
        chart.settleDerivedFields()
        #expect(chart.theme == .classic)
        #expect(chart.items[0].color == ItemColor(hex: "E0533D"))
        #expect(chart.items[2].color == ItemColor(red: 0.2, green: 0.6, blue: 0.4))

        let sample = try ChartFileFormat.decode(Data(contentsOf: TestSupport.sampleURL))
        #expect(!sample.themesLinked)
        #expect(sample.sheets.allSatisfy { $0.chart.theme == .classic })
    }

    /// Labels inside a fill read against it; labels beside a shape take the
    /// theme's secondary colour; a text object is its own colour.
    @Test func labelColoursAreWorkedOutFromTheFill() {
        var callout = GanttItem(kind: .callout, name: "Note", row: 0, startDay: 0, durationDays: 0)
        callout.color = ItemColor(hex: "FFF3B8")
        #expect(callout.defaultTextColor(in: .classic) == ItemColor(hex: "1E1E1E"))
        var task = GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 3)
        task.color = ItemColor(hex: "0F2A4A")
        #expect(task.defaultTextColor(in: .classic) == ItemColor(red: 1, green: 1, blue: 1))
        let milestone = GanttItem(kind: .milestone, name: "Ship", row: 0, startDay: 0, durationDays: 0)
        #expect(milestone.defaultTextColor(in: .blueprint) == ChartTheme.blueprint.secondaryText)
        var text = GanttItem(kind: .text, name: "Title", row: 0, startDay: 0, durationDays: 0)
        text.color = ItemColor(hex: "E3F2FD")
        #expect(text.defaultTextColor(in: .blueprint) == ItemColor(hex: "E3F2FD"))
    }

    /// A theme that lightens the part still to do gives a bar two shades,
    /// and its label reads against the one beneath it: near-black on the
    /// pale part, whatever reads on the fill over the done part, changing
    /// where they meet.
    @Test func barLabelsReadOnTheShadeBeneathThem() {
        let white = ItemColor(red: 1, green: 1, blue: 1), dark = ItemColor(hex: "1E1E1E")
        var task = GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 3)
        for theme in [ChartTheme.presentation, .monochrome] {
            task.color = theme.kindColors[.task]!
            task.percentComplete = 0
            #expect(task.defaultTextColor(in: theme) == dark)
            #expect(task.barLabelInk(in: theme) == BarLabelInk(done: white, remaining: dark, doneShare: 0))
            #expect(task.barLabelInk(in: theme).start == dark)
            #expect(!task.barLabelInk(in: theme).isSplit)
            task.percentComplete = 40
            #expect(task.defaultTextColor(in: theme) == white)
            #expect(task.barLabelInk(in: theme) == BarLabelInk(done: white, remaining: dark, doneShare: 0.4))
            #expect(task.barLabelInk(in: theme).isSplit)
            task.percentComplete = 100
            #expect(task.barLabelInk(in: theme).start == white)
            #expect(!task.barLabelInk(in: theme).isSplit)
        }
        // A pale fill's label is near-black all along, a chosen colour is
        // kept, and a theme that darkens the done part has one shade.
        task.percentComplete = 40
        task.color = ItemColor(hex: "FEF3C7")
        #expect(!task.barLabelInk(in: .presentation).isSplit)
        task.color = ItemColor(hex: "2F6FDE")
        #expect(task.barLabelInk(in: .classic) == BarLabelInk(done: white, remaining: white, doneShare: 1))
        task.textColor = ItemColor(hex: "FFD54F")
        #expect(task.barLabelInk(in: .presentation).start == ItemColor(hex: "FFD54F"))
        #expect(!task.barLabelInk(in: .presentation).isSplit)
    }

    /// The picture draws what `barLabelInk` says: one dark label on an
    /// unstarted bar, and on a part-done one a label in each colour,
    /// clipped to its shade.
    @Test func picturesColourBarLabelsByShade() {
        func labels(percentComplete: Double) -> [String] {
            var chart = ChartModel(projectStart: TestSupport.monday)
            var task = GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 10)
            task.percentComplete = percentComplete
            task.labelPosition = .inside
            chart.items = [task]
            chart.applyTheme(.presentation)
            chart.settleDerivedFields()
            let metrics = ChartMetrics.compute(for: chart, zoom: 1, rowScale: 1)
            return SVGChartRenderer.svgDocument(for: chart, metrics: metrics).markup
                .components(separatedBy: "\n").filter { $0.contains(">Build</text>") }
        }
        let unstarted = labels(percentComplete: 0)
        #expect(unstarted.count == 1)
        #expect(unstarted.allSatisfy { $0.contains("fill=\"rgb(30,30,30)\"") })
        let partDone = labels(percentComplete: 10)
        #expect(partDone.count == 2)
        #expect(partDone.first?.contains("fill=\"rgb(255,255,255)\"") == true)
        #expect(partDone.last?.contains("fill=\"rgb(30,30,30)\"") == true)
        // Too little done to reach the label's start: all of it is on the pale part.
        #expect(labels(percentComplete: 1).count == 1)
        let done = labels(percentComplete: 100)
        #expect(done.count == 1)
        #expect(done.allSatisfy { $0.contains("fill=\"rgb(255,255,255)\"") })
    }

    /// Locked tabs share a theme: choosing one on any tab does it to all,
    /// and locking brings every tab into line with the one in front. A new
    /// tab starts in the theme of the tab it was added from either way.
    @Test func lockedTabsShareOneTheme() {
        var project = ChartProject(chart: chart().0)
        let first = project.activeSheetID
        let second = project.addSheet()
        #expect(project.activeChart.theme == .classic)

        project.applyTheme(.blueprint, toSheet: second)
        #expect(project.sheet(withID: first)?.chart.theme == .classic)

        project.setThemesLinked(true)
        #expect(project.sheets.allSatisfy { $0.chart.theme == .blueprint })

        project.applyTheme(.monochrome, toSheet: first)
        #expect(project.sheets.allSatisfy { $0.chart.theme == .monochrome })
        let third = project.addSheet()
        #expect(project.sheet(withID: third)?.chart.theme == .monochrome)
    }

    /// Grouping keeps a colour its members share by choice, and otherwise
    /// gives the summary its own.
    @Test func groupingKeepsASharedChosenColour() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = GanttItem(kind: .task, name: "A", row: 0, startDay: 0, durationDays: 2)
        let b = GanttItem(kind: .task, name: "B", row: 1, startDay: 2, durationDays: 2)
        chart.items = [a, b]
        chart.setColor(.palette(1), for: a.id)
        chart.setColor(.palette(1), for: b.id)
        let grouped = chart.groupIntoSummary(ids: [a.id, b.id])
        let summary = try #require(grouped)
        #expect(chart.item(withID: summary)?.themeColor == .palette(1))

        var plain = ChartModel(projectStart: TestSupport.monday)
        plain.items = [a, b]
        let plainGrouped = plain.groupIntoSummary(ids: [a.id, b.id])
        let plainSummary = try #require(plainGrouped)
        plain.settleDerivedFields()
        #expect(plain.item(withID: plainSummary)?.themeColor == .kindDefault)
        #expect(plain.item(withID: plainSummary)?.color == ItemColor(hex: "3A3F4B"))
    }
}
