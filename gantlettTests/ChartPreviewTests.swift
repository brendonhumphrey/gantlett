import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// What Finder's Quick Look preview and thumbnail draw of a file (`ChartPreview`).
@MainActor
struct ChartPreviewTests {
    private func chart(_ names: [String], days: Double = 5) -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = names.enumerated().map { GanttItem(kind: .task, name: $0.element, row: $0.offset, startDay: 0, durationDays: days) }
        return chart
    }

    @Test func thePreviewLeadsWithTheTabInFront() throws {
        var project = ChartProject(chart: chart(["Design"]))
        let second = project.addSheet()
        _ = project.renameSheet(id: second, to: "R&D <draft>")
        project.setChart(chart(["Build"]), forSheet: second)
        project.activeSheetID = second

        let pages = ChartPreview.pages(for: project)
        #expect(pages.map(\.name) == ["R&D <draft>", "Chart 1"])
        #expect(pages[0].document.markup.contains("Build"))

        // Each tab is inline SVG, captioned with its (escaped) name, and the XML declaration is dropped.
        let html = ChartPreview.html(for: project).html
        #expect(html.components(separatedBy: "<svg").count == 3)
        #expect(html.contains("<h1>R&amp;D &lt;draft&gt;</h1>"))
        #expect(!html.contains("<?xml"))
        let buildIndex = try #require(html.range(of: "Build")).lowerBound
        let designIndex = try #require(html.range(of: "Design")).lowerBound
        #expect(buildIndex < designIndex)
    }

    @Test func aSingleTabIsNotCaptioned() {
        let html = ChartPreview.html(for: ChartProject(chart: chart(["Design"]))).html
        #expect(!html.contains("<h1>"))
    }

    /// The preview is the printed page, cropped to the content rather than the padded canvas.
    @Test func thePreviewIsCroppedAsPrintingIs() {
        let chart = chart(["Design", "Build"])
        let metrics = ChartPicture.metrics(for: chart)
        let printed = ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics)
        #expect(ChartPreview.document(for: chart).size == printed.size)
        #expect(printed.width < metrics.contentWidth)
    }

    /// A thumbnail is never a sliver: a tall plan keeps its top, a long one its start.
    @Test func theThumbnailKeepsAnIconShape() throws {
        let tall = ChartProject(chart: chart((1...60).map { "Task \($0)" }))
        let tallSize = ChartPreview.thumbnailDocument(for: tall).size
        #expect(tallSize.height <= tallSize.width)
        #expect(ChartPreview.document(for: tall.activeChart).size.height > tallSize.height)

        let long = ChartProject(chart: chart(["Design"], days: 400))
        let longSize = ChartPreview.thumbnailDocument(for: long).size
        #expect(longSize.width <= longSize.height * 2 + 0.5)

        let sample = try TestSupport.sample()
        let sampleSize = ChartPreview.thumbnailDocument(for: sample).size
        #expect(sampleSize.width > 0 && sampleSize.height > 0)
        #expect(sampleSize.height <= sampleSize.width)
    }
}
