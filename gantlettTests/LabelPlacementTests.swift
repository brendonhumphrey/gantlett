import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// Label placement (v0.56): where a schedule item's label goes, and what
/// it says. The port's `label*` tests pin the same cases.
@MainActor
struct LabelPlacementTests {
    /// A long task named briefly, a short one named at length, and a milestone.
    private func chart() -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var build = GanttItem(kind: .task, name: "Build", row: 0, startDay: 14, durationDays: 10)
        build.percentComplete = 60
        chart.items = [build,
                       GanttItem(kind: .task, name: "Commission the second test rig", row: 1, startDay: 14, durationDays: 1),
                       GanttItem(kind: .milestone, name: "Launch", row: 2, startDay: 24, durationDays: 0)]
        return chart
    }

    private func placement(_ name: String, in chart: ChartModel) -> LabelPlacement {
        let item = chart.named(name)
        let rect = ChartPicture.metrics(for: chart).resolvedRect(for: item, in: chart)
        return LabelPlacement(item: item, rect: rect, chart: chart)!
    }

    private func rect(_ name: String, in chart: ChartModel) -> CGRect {
        ChartPicture.metrics(for: chart).resolvedRect(for: chart.named(name), in: chart)
    }

    /// Automatic keeps a label in its bar when it fits at full size, and
    /// puts it beside the bar when it doesn't; a milestone's goes above.
    @Test func automaticPutsALabelThatDoesntFitBesideItsBar() throws {
        let chart = chart()
        #expect(placement("Build", in: chart).spot == .inside)
        #expect(placement("Build", in: chart).rect == nil)
        let short = placement("Commission the second test rig", in: chart)
        #expect(short.spot == .beside)
        let bar = rect("Commission the second test rig", in: chart)
        let label = try #require(short.rect)
        #expect(label.minX == bar.maxX + LabelPlacement.gap)
        #expect(abs(label.midY - bar.midY) < 0.5)
        // Beside the bar it takes the beside colour, not the bar's contrast.
        #expect(short.style.color == GanttItem.besideLabelColor(in: chart.theme))
        #expect(placement("Launch", in: chart).spot == .above)
    }

    /// The chart's default applies to every item left on Automatic; an
    /// item's own choice wins.
    @Test func theChartsDefaultAppliesUnlessAnItemChooses() throws {
        var chart = chart()
        chart.page.labelPosition = .before
        #expect(placement("Build", in: chart).spot == .before)
        let label = try #require(placement("Build", in: chart).rect)
        #expect(label.maxX == rect("Build", in: chart).minX - LabelPlacement.gap)
        #expect(placement("Launch", in: chart).spot == .before)

        let index = chart.items.firstIndex { $0.name == "Build" }!
        chart.items[index].labelPosition = .inside
        #expect(placement("Build", in: chart).spot == .inside)
        chart.items[index].labelPosition = .hidden
        #expect(placement("Build", in: chart).spot == .hidden)
        #expect(!ChartPicture.svgDocument(for: chart).markup.contains(">Build<"))
    }

    @Test func aMilestonesLabelCanSitBesideIt() throws {
        var chart = chart()
        let index = chart.items.firstIndex { $0.name == "Launch" }!
        chart.items[index].labelPosition = .beside
        let label = try #require(placement("Launch", in: chart).rect)
        #expect(label.minX == rect("Launch", in: chart).maxX + LabelPlacement.gap)
    }

    /// Details follow the name, joined with a middle dot; a bar's dates
    /// name the last day worked.
    @Test func detailsFollowTheLabel() {
        var chart = chart()
        chart.page.labelShowsDates = true
        chart.page.labelShowsDuration = true
        chart.page.labelShowsProgress = true
        let dates = Date.FormatStyle.dateTime.day().month(.abbreviated)
        let start = TestSupport.day(2026, 10, 5).formatted(dates), finish = TestSupport.day(2026, 10, 14).formatted(dates)
        #expect(chart.named("Build").labelText(in: chart) == "Build · \(start) – \(finish) · 10d · 60%")
        // A milestone has a date but no duration or progress.
        #expect(chart.named("Launch").labelText(in: chart) == "Launch · \(TestSupport.day(2026, 10, 15).formatted(dates))")
        #expect(ChartPicture.svgDocument(for: chart).markup.contains("Build · \(start)"))
    }

    /// An Inside label that won't fit even at 40% ends in "…" in the SVG.
    @Test func anInsideLabelThatWontFitIsTruncated() {
        var chart = chart()
        let index = chart.items.firstIndex { $0.name == "Commission the second test rig" }!
        chart.items[index].labelPosition = .inside
        let markup = ChartPicture.svgDocument(for: chart).markup
        #expect(!markup.contains(">Commission the second test rig<"))
        #expect(markup.contains("…</text>"))
    }

    /// A label beside its bar is part of the picture.
    @Test func thePictureHoldsALabelBesideItsBar() throws {
        let chart = chart()
        let metrics = ChartPicture.metrics(for: chart)
        let label = try #require(placement("Commission the second test rig", in: chart).rect)
        #expect(ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics).contains(label))
    }

    /// Saved with the item, but only when it isn't Automatic, and carried
    /// by Copy Style.
    @Test func labelPositionsAreSavedAndCopiedAsStyle() throws {
        var chart = chart()
        chart.page.labelPosition = .beside
        chart.page.labelShowsProgress = true
        var index = chart.items.firstIndex { $0.name == "Build" }!
        chart.items[index].labelPosition = .before
        let project = ChartProject(chart: chart)
        let data = try ChartFileFormat.encode(project)
        let text = String(decoding: data, as: UTF8.self)
        #expect(text.components(separatedBy: "\"labelPosition\"").count - 1 == 2)   // the page's, and Build's
        let reopened = try ChartFileFormat.decode(data).activeChart
        #expect(reopened.named("Build").labelPosition == .before)
        #expect(reopened.named("Launch").labelPosition == nil)
        #expect(reopened.page.labelPosition == .beside && reopened.page.labelShowsProgress)

        let style = ObjectStyle(of: chart.items[index])
        index = chart.items.firstIndex { $0.name == "Launch" }!
        chart.pasteStyle(style, onto: [chart.items[index].id])
        #expect(chart.named("Launch").labelPosition == .before)
    }
}
