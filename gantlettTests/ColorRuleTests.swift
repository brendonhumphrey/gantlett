import Foundation
import SwiftUI
import Testing
@testable import gantlett

/// Colour rules: what each colours items by, how they meet hand-chosen
/// colours, phases' stable colours, the file, the legend, and the tabs'
/// lock. The port's `colorRules*` tests in tst_model pin the same cases.
@MainActor
struct ColorRuleTests {
    /// Ten days before today, so status can be judged against a known today.
    private var start: Date {
        Calendar.current.date(byAdding: .day, value: -10, to: Calendar.current.startOfDay(for: .now))!
    }

    private func task(_ name: String, row: Int, startDay: Double, days: Double, percent: Double = 0) -> GanttItem {
        var item = GanttItem(kind: .task, name: name, row: row, startDay: startDay, durationDays: days)
        item.percentComplete = percent
        return item
    }

    @Test func statusIsJudgedAgainstToday() {
        var chart = ChartModel(projectStart: start)
        chart.items = [
            task("Done", row: 0, startDay: 0, days: 5, percent: 100),
            task("On track", row: 1, startDay: 8, days: 4, percent: 50),   // reached day 10: today
            task("Behind", row: 2, startDay: 5, days: 10, percent: 20),    // reached day 7, today is 10
            task("Later", row: 3, startDay: 12, days: 3),
        ]
        chart.setColorRule(.status)
        let colors = chart.statusColors
        #expect(chart.named("Done").color == colors.complete)
        #expect(chart.named("On track").color == colors.onTrack)
        #expect(chart.named("Behind").color == colors.behind)
        #expect(chart.named("Later").color == colors.notStarted)
        // A milestone whose day has come without being done is behind.
        #expect(chart.status(of: GanttItem(kind: .milestone, name: "M", row: 4, startDay: 9, durationDays: 0), today: 10) == .behind)

        // Off again: back to the theme.
        chart.setColorRule(nil)
        #expect(chart.named("Behind").color == ChartTheme.classic.kindColors[.task])
    }

    /// Each phase keeps the colour it was given as phases come and go, and
    /// picking a swatch on a phase's summary recolours the phase.
    @Test func phasesKeepTheirColours() {
        var chart = ChartModel(projectStart: start)
        let design = GanttItem(kind: .summary, name: "Design", row: 0, startDay: 0, durationDays: 1)
        let build = GanttItem(kind: .summary, name: "Build", row: 3, startDay: 0, durationDays: 1)
        var sketch = task("Sketch", row: 1, startDay: 0, days: 3)
        var code = task("Code", row: 4, startDay: 3, days: 5)
        sketch.parentID = design.id
        code.parentID = build.id
        chart.items = [design, build, sketch, code, task("Loose", row: 6, startDay: 0, days: 2)]
        chart.setColorRule(.phase)
        let palette = chart.theme.palette
        #expect(chart.named("Design").phaseSlot == 0 && chart.named("Build").phaseSlot == 1)
        #expect(chart.named("Sketch").color == palette[0])
        #expect(chart.named("Code").color == palette[1])
        #expect(chart.named("Loose").color == ChartTheme.classic.kindColors[.task])

        // A new phase above them both takes an unused slot; theirs stand.
        chart.items.append(GanttItem(kind: .summary, name: "Plan", row: -1, startDay: 0, durationDays: 1))
        chart.settleDerivedFields()
        #expect(chart.named("Plan").phaseSlot == 2)
        #expect(chart.named("Sketch").color == palette[0])

        chart.setColor(.palette(5), for: chart.named("Build").id)
        #expect(chart.named("Build").themeColor == .kindDefault)
        #expect(chart.named("Code").color == palette[5])

        // Off: back to the theme, with the phase's colour kept for next time.
        chart.setColorRule(nil)
        #expect(chart.named("Code").color == ChartTheme.classic.kindColors[.task])
        #expect(chart.named("Build").phaseSlot == 5)
    }

    /// A colour chosen by hand stands, unless the rule is given everything.
    @Test func chosenColoursStandUnlessRestyled() {
        var chart = ChartModel(projectStart: start)
        var mine = task("Mine", row: 0, startDay: 0, days: 5, percent: 100)
        mine.themeColor = .custom
        mine.color = ItemColor(hex: "123456")
        chart.items = [mine]
        chart.setColorRule(.status)
        #expect(chart.named("Mine").color == ItemColor(hex: "123456"))
        #expect(!chart.isColoredByRule(chart.named("Mine")))
        chart.setColorRule(.status, restyleCustom: true)
        #expect(chart.named("Mine").color == chart.theme.statusColors.complete)
        #expect(chart.isColoredByRule(chart.named("Mine")))
    }

    @Test func resourceCriticalAndMarkerRules() {
        var chart = ChartModel(projectStart: start)
        let first = task("First", row: 0, startDay: 0, days: 5)
        let second = task("Second", row: 1, startDay: 5, days: 5)
        let aside = task("Aside", row: 2, startDay: 0, days: 2)
        chart.items = [first, second, aside]
        chart.dependencies = [Dependency(fromID: first.id, toID: second.id)]
        let alice = chart.addResource(name: "Alice")
        chart.allocate(resourceID: alice, to: first.id)

        chart.setColorRule(.resource)
        #expect(chart.named("First").color == chart.resources[0].color)
        #expect(chart.named("Second").color == ChartTheme.classic.kindColors[.task])

        chart.setColorRule(.criticalPath)
        #expect(chart.named("Second").color == CriticalPathAnalysis.highlightColor)
        let muted = ChartTheme.classic.kindColors[.task]!.mixed(toward: ItemColor(red: 1, green: 1, blue: 1), keeping: ColorRules.mutedShare)
        #expect(chart.named("Aside").color == muted)

        let risk = chart.addMarker(kind: .level, name: "Risk")
        chart.setMarker(risk, on: [first.id], level: 2)
        chart.setMarker(risk, on: [second.id], level: 0)
        chart.setColorRule(.marker(risk))
        let marker = chart.marker(withID: risk)!
        #expect(chart.named("First").color == marker.color)
        #expect(chart.named("Second").color == marker.color.mixed(toward: ItemColor(red: 1, green: 1, blue: 1),
                                                                   keeping: ColorRules.markerShare(intensity: 0)))
        #expect(chart.named("Aside").color == ChartTheme.classic.kindColors[.task])
    }

    /// The rule and each phase's colour are saved; a rule a later build
    /// adds is dropped rather than refusing the file.
    @Test func rulesSurviveSaving() throws {
        var chart = ChartModel(projectStart: start)
        chart.items = [GanttItem(kind: .summary, name: "Phase", row: 0, startDay: 0, durationDays: 1)]
        chart.setColorRule(.phase)
        let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: chart))).activeChart
        #expect(reopened.colorRule == .phase)
        #expect(reopened.items[0].phaseSlot == 0)
        #expect(reopened.theme.statusColors == ChartTheme.classic.statusColors)

        let future = #"{"kind":"weather"}"#
        #expect((try? JSONDecoder().decode(ColorRule.self, from: Data(future.utf8))) == nil)
        let marker = UUID()
        let json = try JSONEncoder().encode(ColorRule.marker(marker))
        #expect(try JSONDecoder().decode(ColorRule.self, from: json) == .marker(marker))
    }

    /// Status, critical path, marker, and resource colours are explained in
    /// the legend band; phase isn't, its summaries being labelled.
    @Test func theLegendExplainsTheRule() {
        var chart = ChartModel(projectStart: start)
        chart.items = [task("Build", row: 0, startDay: 0, days: 5)]
        #expect(MarkerLegendLayout.height(for: chart) == 0)
        chart.setColorRule(.status)
        let legend = chart.colorRuleLegend
        #expect(legend?.title == "Status")
        #expect(legend?.entries.map(\.label) == ["Complete", "On Track", "Behind", "Not Started"])
        #expect(MarkerLegendLayout.height(for: chart) > 0)
        chart.setColorRule(.phase)
        #expect(chart.colorRuleLegend == nil)
    }

    /// Locked tabs share their rule, as they share their theme.
    @Test func lockedTabsShareTheRule() {
        var project = ChartProject(chart: ChartModel(projectStart: start))
        let first = project.activeSheetID
        project.addSheet()
        project.setThemesLinked(true)
        project.setColorRule(.status, toSheet: first)
        #expect(project.sheets.allSatisfy { $0.chart.colorRule == .status })
        project.setThemesLinked(false)
        project.setColorRule(.phase, toSheet: first)
        #expect(project.sheets.map(\.chart.colorRule) == [.phase, .status])
    }
}

private extension ChartModel {
    var statusColors: StatusColors { theme.statusColors }
}
