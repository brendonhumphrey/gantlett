import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// The label column (v0.59): a table of names down the left of
/// the page. The port's `labelColumn*` tests pin the same cases.
@MainActor
struct LabelColumnTests {
    /// A phase with two tasks and a milestone under it, a note, and a row
    /// holding two tasks.
    private func chart() -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let discovery = GanttItem(kind: .summary, name: "Discovery", row: 0, startDay: 0, durationDays: 19)
        var interviews = GanttItem(kind: .task, name: "Stakeholder interviews", row: 1, startDay: 0, durationDays: 7)
        interviews.parentID = discovery.id
        interviews.percentComplete = 100
        var baseline = GanttItem(kind: .task, name: "Requirements baseline", row: 2, startDay: 5, durationDays: 10)
        baseline.parentID = discovery.id
        baseline.percentComplete = 80
        var signedOff = GanttItem(kind: .milestone, name: "Signed off", row: 3, startDay: 15, durationDays: 0)
        signedOff.parentID = discovery.id
        chart.items = [discovery, interviews, baseline, signedOff,
                       GanttItem(kind: .text, name: "A note", row: 4, startDay: 2, durationDays: 3),
                       GanttItem(kind: .task, name: "Build B", row: 5, startDay: 20, durationDays: 3),
                       GanttItem(kind: .task, name: "Build A", row: 5, startDay: 16, durationDays: 3)]
        chart.page.showsLabelColumn = true
        return chart
    }

    private func layout(_ chart: ChartModel) -> LabelColumnLayout? {
        LabelColumnLayout(chart: chart, metrics: ChartPicture.metrics(for: chart))
    }

    /// Each row's schedule items by name, indented by nesting, summaries
    /// semibold; decorations and empty rows left out; a shared row in
    /// start order.
    @Test func theColumnListsEachRowsItems() throws {
        let layout = try #require(layout(chart()))
        #expect(layout.rows.map(\.name) == ["Discovery", "Stakeholder interviews", "Requirements baseline", "Signed off",
                                            "Build A, Build B"])
        #expect(layout.rows.map(\.row) == [0, 1, 2, 3, 5])
        #expect(layout.rows.map(\.depth) == [0, 1, 1, 1, 0])
        #expect(layout.rows.map(\.isSummary) == [true, false, false, false, false])
        #expect(layout.columns.map(\.title) == ["Name"])
        var off = chart()
        off.page.showsLabelColumn = false
        #expect(self.layout(off) == nil)
    }

    /// The label details become columns, Finish naming the last day worked;
    /// a shared row gives its span but no single duration or progress.
    @Test func detailsBecomeColumns() throws {
        var chart = chart()
        chart.page.labelShowsDates = true
        chart.page.labelShowsDuration = true
        chart.page.labelShowsProgress = true
        let layout = try #require(layout(chart))
        #expect(layout.columns.map(\.title) == ["Name", "Start", "Finish", "Duration", "% Complete"])
        let format = Date.FormatStyle.dateTime.day().month(.abbreviated)
        func day(_ offset: Int) -> String { chart.date(forDay: Double(offset)).formatted(format) }
        #expect(layout.rows[2].details == [day(5), day(14), "10d", "80%"])
        #expect(layout.rows[3].details == [day(15), day(15), "", ""])
        #expect(layout.rows[4].details == [day(16), day(22), "", ""])
        // And they leave the labels, which no longer carry them.
        #expect(chart.named("Requirements baseline").labelText(in: chart) == "Requirements baseline")
    }

    /// With the column showing, bars on Automatic go quiet; an item's own
    /// position still holds.
    @Test func barsGoQuiet() {
        var chart = chart()
        let metrics = ChartPicture.metrics(for: chart)
        func spot(_ name: String) -> LabelPlacement.Spot? {
            let item = chart.named(name)
            return LabelPlacement(item: item, rect: metrics.resolvedRect(for: item, in: chart), chart: chart)?.spot
        }
        #expect(spot("Stakeholder interviews") == .hidden)
        #expect(spot("Discovery") == .hidden)
        let index = chart.items.firstIndex { $0.name == "Signed off" }!
        chart.items[index].labelPosition = .beside
        #expect(spot("Signed off") == .beside)
        // Nothing left on the bars to collide.
        #expect(!DesignReview(chart: chart).findings.contains { $0.kind == .labelCollision })
    }

    /// The name column fits its longest name, up to 240 points, then "…".
    @Test func longNamesEndInAnEllipsis() throws {
        var chart = chart()
        chart.items[1].name = "Stakeholder interviews across every operating region, depot, and partner fleet"
        let layout = try #require(layout(chart))
        #expect(layout.columns[0].width == LabelColumnLayout.maxNameWidth)
        let fitted = layout.fittedName(layout.rows[1])
        #expect(fitted.hasSuffix("…") && fitted.count < chart.items[1].name.count)
        #expect(layout.fittedName(layout.rows[0]) == "Discovery")
    }

    /// The column is a band of the page at its left edge, like the timeline
    /// and utilisation bands: the chart's days begin after it, it scrolls
    /// with the page, and a whole chart's picture reaches back to take it
    /// in. A selection's picture doesn't carry it.
    @Test func theColumnIsABandOfThePage() throws {
        var chart = chart()
        let metrics = ChartPicture.metrics(for: chart)
        let column = try #require(layout(chart))
        #expect(metrics.leadingWidth == column.width + LabelColumnLayout.gap)
        #expect(metrics.xForDay(0) == column.width + LabelColumnLayout.gap)
        chart.page.showsLabelColumn = false
        let plain = ChartPicture.metrics(for: chart)
        #expect(plain.leadingWidth == 0 && plain.xForDay(0) == 0)
        #expect(abs(metrics.rect(for: chart.named("Build A")).minX - plain.rect(for: chart.named("Build A")).minX
                    - metrics.leadingWidth) < 0.001)

        chart.page.showsLabelColumn = true
        let with = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: metrics)
        #expect(with.minX == 0)
        let markup = ChartPicture.svgDocument(for: chart).markup
        #expect(markup.contains(">Name</text>") && markup.contains(">Stakeholder interviews</text>"))
        let selection = ChartPicture.svgDocument(for: chart, itemIDs: [chart.named("Discovery").id]).markup
        #expect(!selection.contains(">Name</text>"))
    }

    /// Saved under `page`, and the assistant can switch it.
    @Test func theColumnIsSavedAndTheAssistantSwitchesIt() throws {
        let project = ChartProject(chart: chart())
        let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(project))
        #expect(reopened.activeChart.page.showsLabelColumn)

        var plain = chart()
        plain.page.showsLabelColumn = false
        let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.labelColumn.utf8))
        let result = ChartOperationApplier.apply(batch.operations, to: plain, handles: ChartHandleTable(chart: plain))
        #expect(result.chart.page.showsLabelColumn && result.chart.page.labelShowsDates)
        #expect(ChartSnapshotEncoder.encode(result.chart).json.contains(#""labelColumn":true"#))
        let lines = ChartOperationDescriber.describe(batch.operations, in: plain, handles: ChartHandleTable(chart: plain))
        #expect(lines.first == "Show the label column, show dates on labels")
    }
}
