import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// Markers: the model, the file format, and where chips and the legend go.
@MainActor
struct MarkerTests {
    private func chart() -> (ChartModel, task: UUID, milestone: UUID, text: UUID) {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let task = GanttItem(kind: .task, name: "Build", row: 0, startDay: 2, durationDays: 10)
        let milestone = GanttItem(kind: .milestone, name: "Launch", row: 1, startDay: 12, durationDays: 0)
        let text = GanttItem(kind: .text, name: "Note", row: 2, startDay: 0, durationDays: 3)
        chart.items = [task, milestone, text]
        return (chart, task.id, milestone.id, text.id)
    }

    @Test func markersSurviveSavingAndOldFilesOpen() throws {
        var (chart, task, _, _) = chart()
        let risk = chart.addMarker(kind: .level, name: "Risk")
        chart.setMarker(risk, on: [task], level: 2, note: "Touches the ledger", setBy: .assistant)
        chart.showsMarkers = false

        let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: chart))).activeChart
        #expect(reopened.markers == chart.markers)
        #expect(reopened.item(withID: task)?.markers == chart.item(withID: task)?.markers)
        #expect(reopened.showsMarkers == false)

        // A chart saved before markers existed: no marker keys anywhere.
        let old = try ChartFileFormat.decode(Data(contentsOf: TestSupport.sampleURL)).activeChart
        #expect(old.markers.isEmpty)
        #expect(old.showsMarkers)
        #expect(old.items.allSatisfy { $0.markers.isEmpty })
    }

    /// A file from a later build, with a glyph and kind this one doesn't
    /// know, still opens: one marker's symbol isn't worth refusing a chart.
    @Test func unknownGlyphsAndKindsFallBack() throws {
        let json = #"{"id":"\#(UUID().uuidString)","name":"Future","kind":"rating","glyph":"rocket"}"#
        let definition = try JSONDecoder().decode(MarkerDefinition.self, from: Data(json.utf8))
        #expect(definition.kind == .flag && definition.glyph == .flag)
        let value = try JSONDecoder().decode(MarkerValue.self, from: Data(#"{"markerID":"\#(UUID().uuidString)","setBy":"robot"}"#.utf8))
        #expect(value.setBy == .person)
    }

    @Test func onlyScheduleItemsCarryMarkersAndLevelsAreClamped() {
        var (chart, task, milestone, text) = chart()
        let risk = chart.addMarker(kind: .level, name: "Risk")
        let changed = chart.setMarker(risk, on: [task, milestone, text], level: 9)
        #expect(changed)
        #expect(chart.item(withID: task)?.markers.first?.level == 2)
        #expect(chart.item(withID: milestone)?.markers.first?.level == 2)
        #expect(chart.item(withID: text)?.markers.isEmpty == true)

        // Dropped without a level, a level marker lands at its drop level.
        let other = chart.addMarker(kind: .level, name: "Effort")
        chart.setMarker(other, on: [task])
        #expect(chart.appliedMarkers(for: chart.item(withID: task)!).last?.value.level == 1)

        // Fewer levels pull existing values down with them.
        var shrunk = chart.marker(withID: risk)!
        shrunk.levels = ["Low", "High"]
        chart.updateMarker(shrunk)
        #expect(chart.item(withID: task)?.markers.first?.level == 1)

        // A flag's values carry no level.
        var flag = chart.marker(withID: risk)!
        flag.kind = .flag
        chart.updateMarker(flag)
        #expect(chart.item(withID: task)?.markers.first?.level == nil)
    }

    @Test func notesAndProvenanceFollowEdits() {
        var (chart, task, _, _) = chart()
        let risk = chart.addMarker(kind: .level, name: "Risk")
        chart.setMarker(risk, on: [task], level: 2, note: "14 files, no tests", setBy: .assistant)
        // Changing the level by hand keeps the note but makes it the person's.
        chart.setMarker(risk, on: [task], level: 1, setBy: .person)
        let value = chart.item(withID: task)?.markers.first
        #expect(value?.note == "14 files, no tests")
        #expect(value?.setBy == .person)

        let cleared = chart.clearMarker(risk, from: [task])
        #expect(cleared)
        let clearedAgain = chart.clearMarker(risk, from: [task])
        #expect(!clearedAgain)

        chart.setMarker(risk, on: [task])
        chart.removeMarker(id: risk)
        #expect(chart.markers.isEmpty)
        #expect(chart.item(withID: task)?.markers.isEmpty == true)
    }

    @Test func chipsSitWhereTheBarLetsThem() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ids = (0..<5).map { chart.addMarker(kind: .flag, name: "F\($0)") }
        let applied = ids.map { AppliedMarker(definition: chart.marker(withID: $0)!, value: MarkerValue(markerID: $0)) }

        // Inside a task's bar, at its leading end, collapsing past three.
        let task = MarkerChipLayout(markers: applied, kind: .task, barSize: CGSize(width: 300, height: 30))
        #expect(task.isInside)
        #expect(task.shown.count == 2 && task.overflow == 3)
        let rect = CGRect(x: 100, y: 0, width: 300, height: 30)
        #expect(task.slotRects(in: rect).first!.minX == rect.minX + MarkerChipLayout.inset)

        // Too short a bar shows none, rather than illegible dots.
        #expect(MarkerChipLayout(markers: applied, kind: .task, barSize: CGSize(width: 300, height: 12)).isEmpty)
        // A narrow bar keeps half itself for its name.
        #expect(MarkerChipLayout(markers: applied, kind: .task, barSize: CGSize(width: 30, height: 30)).isEmpty)

        // A milestone's go just after its shape.
        let milestone = MarkerChipLayout(markers: Array(applied.prefix(2)), kind: .milestone, barSize: CGSize(width: 20, height: 20))
        let shape = CGRect(x: 50, y: 0, width: 20, height: 20)
        #expect(!milestone.isInside)
        #expect(milestone.slotRects(in: shape).first!.minX > shape.maxX)

        // Decorations carry none.
        #expect(MarkerChipLayout(markers: applied, kind: .text, barSize: CGSize(width: 300, height: 30)).isEmpty)
    }

    /// Markers go out and come back through both formats: names, kinds, and
    /// levels, and each value's level and note, as the person's (neither
    /// format says who set a value). The port's markersTravelThroughInterchange
    /// pins the same case.
    @Test(arguments: [ChartInterchangeFormat.csv, .mspdi])
    func markersTravelThroughInterchange(format: ChartInterchangeFormat) throws {
        var (chart, task, milestone, _) = chart()
        let risk = chart.addMarker(kind: .level, name: "Risk")
        let test = chart.addMarker(kind: .flag, name: "Extra test required")
        chart.setMarker(risk, on: [task], level: 2, note: "Rewrites the ledger", setBy: .assistant)
        chart.setMarker(risk, on: [milestone], level: 0)
        chart.setMarker(test, on: [task])

        let back = try ChartInterchange.decode(ChartInterchange.encode(chart, format: format), format: format)
        #expect(back.markers.map(\.name) == ["Risk", "Extra test required"])
        #expect(back.markers[0].kind == .level && back.markers[0].levels == ["Low", "Medium", "High"])
        #expect(back.markers[1].kind == .flag)
        let build = back.appliedMarkers(for: back.named("Build"))
        #expect(build.map { $0.definition.describe($0.value) } == ["Risk: High", "Extra test required"])
        #expect(build.first?.value.note == "Rewrites the ledger")
        #expect(build.allSatisfy { $0.value.setBy == .person })
        #expect(back.appliedMarkers(for: back.named("Launch")).first?.value.level == 0)
    }

    /// A spreadsheet's own extra columns aren't markers; only "Marker:" ones are.
    @Test func onlyMarkerColumnsBecomeMarkers() throws {
        let csv = """
            ID,Name,Start,Finish,Cost,Marker: Risk (Low / High),Marker note: Risk,Marker: Blocked
            1,Build,2026-09-21,2026-09-25,4000,High,No tests,yes
            2,Test,2026-09-28,2026-10-02,1000,,,no
            """
        let chart = try ChartInterchange.decode(Data(csv.utf8), format: .csv)
        #expect(chart.markers.map(\.name) == ["Risk", "Blocked"])
        let build = chart.appliedMarkers(for: chart.named("Build"))
        #expect(build.map { $0.definition.describe($0.value) } == ["Risk: High", "Blocked"])
        #expect(build.first?.value.note == "No tests")
        #expect(chart.appliedMarkers(for: chart.named("Test")).isEmpty)
    }

    @Test func theLegendShowsOnlyMarkersInUse() {
        var (chart, task, _, _) = chart()
        let risk = chart.addMarker(kind: .level, name: "Risk")
        chart.addMarker(kind: .flag, name: "Unused")
        #expect(MarkerLegendLayout.height(for: chart) == 0)

        chart.setMarker(risk, on: [task])
        let metrics = ChartMetrics.compute(for: chart, zoom: 1, rowScale: 1)
        #expect(metrics.markerLegendHeight > 0)
        let legend = MarkerLegendLayout(chart: chart, metrics: metrics)
        #expect(legend?.lines.map(\.marker.definition.name) == ["Risk"])
        #expect(legend?.lines.first?.text.contains("Low · Medium · High") == true)
        #expect(SVGChartRenderer.svgDocument(for: chart, metrics: metrics).markup.contains(">Markers</text>"))

        chart.showsMarkers = false
        #expect(ChartMetrics.compute(for: chart, zoom: 1, rowScale: 1).markerLegendHeight == 0)
    }
}
