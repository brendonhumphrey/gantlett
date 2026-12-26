import CoreGraphics
import CoreSpotlight
import Foundation
import Testing
@testable import gantlett

/// The v0.64 loose ends. The port pins the same lock, label column, saved
/// theme, smart guide, and navigator cases.
@MainActor
@Suite(.serialized)
struct LooseEndsTests {
    private func apply(_ json: String, to chart: ChartModel) throws -> (chart: ChartModel, report: ApplyReport) {
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(json.utf8))
        return ChartOperationApplier.apply(batch.operations, to: chart, handles: ChartHandleTable(chart: chart))
    }

    // MARK: Lock

    @Test func theAssistantLocksObjects() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 5)]
        let locked = try apply(Fixtures.lock, to: chart).chart
        #expect(locked.named("Build").isLocked && locked.named("Frame").isLocked)
        let json = ChartSnapshotEncoder.encode(locked).json
        #expect(json.components(separatedBy: #""locked":true"#).count - 1 == 2)
        let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: locked))).activeChart
        #expect(reopened.named("Frame").isLocked)
        let unlocked = String(decoding: try JSONEncoder().encode(chart.items[0]), as: UTF8.self)
        #expect(!unlocked.contains("locked"))
        var unlocking = locked
        unlocking.setLocked(false, ids: [locked.named("Build").id])
        #expect(!unlocking.named("Build").isLocked && unlocking.named("Frame").isLocked)
    }

    // MARK: Label column width

    @Test func theLabelColumnTakesAWidth() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 5)]
        let wide = try apply(Fixtures.labelColumnWidth, to: chart).chart
        let layout = try #require(LabelColumnLayout(chart: wide, metrics: ChartPicture.metrics(for: wide)))
        #expect(layout.columns.first?.width == 150)
        #expect(ChartSnapshotEncoder.encode(wide).json.contains(#""labelColumnWidth":150"#))
        #expect(LabelColumnLayout.clampedWidth(1000) == 480 && LabelColumnLayout.clampedWidth(20) == 80)
        let cleared = try apply(#"{"operations":[{"op":"setPage","labelColumnWidth":0}]}"#, to: wide).chart
        #expect(cleared.page.labelColumnWidth == nil)
        let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: wide))).activeChart
        #expect(reopened.page.labelColumnWidth == 150)
    }

    // MARK: Saved theme updates

    @Test func aChangedSavedThemeIsOffered() {
        var acme = ChartTheme.presentation
        acme.name = "Acme house style"
        acme.savedID = UUID()
        #expect(ThemeLibrary.update(for: acme, in: [acme]) == nil)
        var changed = acme
        changed.textScale = 1.4
        #expect(ThemeLibrary.update(for: acme, in: [changed]) == changed)
        var adjusted = acme
        adjusted.textScale = 1.2
        adjusted.isModified = true
        #expect(ThemeLibrary.update(for: adjusted, in: [acme]) == acme)
        var renamed = acme
        renamed.name = "Acme"
        #expect(ThemeLibrary.update(for: acme, in: [renamed]) == nil)
        #expect(ThemeLibrary.update(for: .classic, in: [acme]) == nil)
    }

    // MARK: Smart guides while resizing

    @Test func aResizedEdgeSnapsToAlignments() {
        let target = CGRect(x: 140, y: 0, width: 20, height: 20)
        #expect(SmartGuides.snapEdge(edge: 100, raw: 37, step: 10, targets: [target], across: true, rowHeight: 20) == 4)
        #expect(SmartGuides.snapEdge(edge: 100, raw: 20, step: 10, targets: [target], across: true, rowHeight: 20) == 2)
        let offGrid = CGRect(x: 133, y: 0, width: 20, height: 20)
        #expect(SmartGuides.snapEdge(edge: 100, raw: 33, step: 10, targets: [offGrid], across: true, rowHeight: 20) == 3)
        let lines = SmartGuides.edgeLines(edge: 140, across: true, moving: CGRect(x: 60, y: 30, width: 80, height: 20),
                                          targets: [target], rowHeight: 20)
        #expect(lines == [SmartGuides.Line(vertical: true, position: 140, from: 0, to: 50)])
        #expect(SmartGuides.edgeLines(edge: 139, across: true, moving: .zero, targets: [target], rowHeight: 20).isEmpty)
    }

    // MARK: Navigator zoom

    @Test func theNavigatorZoomsByItsBoxWidth() {
        #expect(NavigatorView.zoom(from: 1, oldBoxWidth: 100, newBoxWidth: 50, range: 0.05...3) == 2)
        #expect(NavigatorView.zoom(from: 1, oldBoxWidth: 100, newBoxWidth: 1000, range: 0.5...3) == 0.5)
        #expect(NavigatorView.zoom(from: 2, oldBoxWidth: 100, newBoxWidth: 10, range: 0.05...3) == 3)
    }

    // MARK: Chip tooltips

    @Test func aChipHasATooltip() {
        func applied(_ name: String, note: String = "", assistant: Bool = false) -> AppliedMarker {
            var definition = MarkerDefinition(name: name, kind: .flag)
            definition.description = ""
            var value = MarkerValue(markerID: definition.id)
            value.note = note
            value.setBy = assistant ? .assistant : .person
            return AppliedMarker(definition: definition, value: value)
        }
        let markers = [applied("Untested", note: "No tests around rounding", assistant: true), applied("Supplier"),
                       applied("Legal"), applied("Security")]
        let bar = CGRect(x: 0, y: 0, width: 200, height: 30)
        let layout = MarkerChipLayout(markers: markers, kind: .task, barSize: bar.size)
        let slots = layout.slotRects(in: bar)
        let first = layout.tooltip(at: CGPoint(x: slots[0].midX, y: slots[0].midY), in: bar)
        #expect(first == markers[0].tooltip)
        #expect(first?.contains("Set by the assistant") == true && first?.contains("No tests around rounding") == true)
        let counter = layout.tooltip(at: CGPoint(x: slots.last!.midX, y: slots.last!.midY), in: bar)
        #expect(counter == layout.hidden.map { $0.definition.describe($0.value) }.joined(separator: "\n"))
        #expect(layout.tooltip(at: CGPoint(x: 150, y: 15), in: bar) == nil)
    }

    // MARK: Midnight

    @Test func statusIsWorkedOutAgainAtMidnight() throws {
        let late = try #require(Calendar.current.date(from: DateComponents(year: 2026, month: 9, day: 28, hour: 23, minute: 59, second: 30)))
        #expect(ChartModel.timeUntilNextMidnight(after: late) == 31)

        var chart = ChartModel(projectStart: Calendar.current.startOfDay(for: .now.addingTimeInterval(-10 * 86_400)))
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 5)]
        chart.setColorRule(.status)
        chart.settleDerivedFields()
        let project = ChartProject(chart: chart)
        #expect(project.recolouredForToday() == nil)
        var stale = project
        var staleChart = stale.activeChart
        staleChart.items[0].color = ItemColor(hex: "123456")
        stale.activeChart = staleChart
        let recoloured = try #require(stale.recolouredForToday())
        #expect(recoloured.activeChart.items[0].color == chart.items[0].color)
    }

    // MARK: Spotlight

    @Test func spotlightFindsScheduleItemsAndRevealsThem() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 5),
                       GanttItem(kind: .text, name: "A note", row: 1, startDay: 0, durationDays: 1)]
        let entities = ChartSpotlight.entities(chartID: "file:/tmp/Retrofit.gantt", chart: chart)
        #expect(entities.map(\.name) == ["Build"])
        #expect(entities[0].attributeSet.displayName == "Build")
        #expect(entities[0].attributeSet.contentDescription?.hasSuffix("Retrofit") == true)

        let document = GanttDocument()
        document.project = ChartProject(chart: chart)
        var selected: [UUID] = []
        let window = UUID()
        OpenCharts.shared.register(id: window, document: document, apply: { _, _ in }, select: { selected.append($0) })
        defer { OpenCharts.shared.unregister(id: window) }
        try OpenCharts.shared.reveal(chart.items[0].id, onChart: ChartReference.window(window))
        #expect(selected == [chart.items[0].id])
    }
}
