import AppKit
import Foundation
import PDFKit
import Testing
@testable import gantlett

/// The picture of a chart that Copy Chart, printing, and File ▸ Export
/// share (see `ChartPicture`). The port's `picture*` tests pin the same
/// cases.
@MainActor
struct PictureTests {
    /// Two tasks a fortnight into the project, the second a day long.
    private func chart() -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "Build", row: 2, startDay: 14, durationDays: 10),
                       GanttItem(kind: .milestone, name: "Launch", row: 3, startDay: 24, durationDays: 0)]
        return chart
    }

    /// Cropped to the items and a margin, left and right, not the padded
    /// canvas; the header comes along above them, from the top of the page.
    @Test func thePictureIsThePageCroppedToItsItems() {
        let chart = chart()
        let metrics = ChartPicture.metrics(for: chart)
        let rect = ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics)
        let build = metrics.resolvedRect(for: chart.named("Build"), in: chart)
        #expect(rect.minY == 0)
        #expect(rect.minX == build.minX - ChartPicture.margin)
        #expect(rect.width < metrics.contentWidth / 2)
        #expect(rect.height < metrics.contentHeight)
        #expect(rect.contains(build))
        // The milestone's label, above it, is inside too.
        let launch = metrics.resolvedRect(for: chart.named("Launch"), in: chart)
        #expect(rect.contains(SVGChartRenderer.labelRect(for: chart.named("Launch"), rect: launch, chart: chart, metrics: metrics)!))
    }

    /// Every band showing is carried at full height, the legend included
    /// (printing used to crop it away).
    @Test func thePictureCarriesEveryBand() {
        var chart = chart()
        chart.showsResourceGraph = true
        let risk = chart.addMarker(kind: .flag, name: "Risky")
        chart.setMarker(risk, on: [chart.named("Build").id])
        let metrics = ChartPicture.metrics(for: chart)
        #expect(metrics.markerLegendHeight > 0)
        let rect = ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics)
        #expect(rect.maxY == metrics.markerLegendTop + metrics.markerLegendHeight)
        #expect(rect.minY <= metrics.resourceGraphTop)
    }

    /// A selection's picture holds just the selection.
    @Test func aSelectionsPictureHoldsOnlyTheSelection() {
        let chart = chart()
        let metrics = ChartPicture.metrics(for: chart)
        let whole = ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics)
        let build = chart.named("Build").id
        let part = ChartPicture.rect(for: chart, itemIDs: [build], metrics: metrics)
        #expect(part.width < whole.width)
        let markup = ChartPicture.svgDocument(for: chart, itemIDs: [build]).markup
        #expect(markup.contains(">Build<"))
        #expect(!markup.contains(">Launch<"))
    }

    /// Copy Chart copies the picture, not the whole padded canvas.
    @Test func copyChartCopiesThePicture() async throws {
        let chart = chart()
        let representations = try await PasteboardTests.copyChartRepresentations(of: chart)
        let svg = try #require(representations.first { $0.type == "public.svg-image" })
        // The today line is drawn at this moment, time of day included, so
        // two renders a few milliseconds apart can place it a hair apart.
        func withoutToday(_ markup: String) -> String {
            markup.split(separator: "\n").filter { !$0.contains("stroke-dasharray=\"2,3\"") }.joined(separator: "\n")
        }
        #expect(withoutToday(String(decoding: svg.data, as: UTF8.self)) == withoutToday(ChartPicture.svgDocument(for: chart).markup))
    }

    /// SVG and PDF at one point per point, PNG at twice that.
    @Test func exportedFilesAreThePictureAtTheirScale() async throws {
        let chart = chart()
        let picture = ChartPicture.svgDocument(for: chart)
        let svg = try #require(await ChartPicture.data(for: chart, as: .svg))
        #expect(String(decoding: svg, as: UTF8.self) == picture.markup)

        let pdf = try #require(await ChartPicture.data(for: chart, as: .pdf))
        let page = try #require(PDFDocument(data: pdf)?.page(at: 0))
        let pageSize = page.bounds(for: .mediaBox).size
        #expect(abs(pageSize.width - picture.size.width) < 1)
        #expect(abs(pageSize.height - picture.size.height) < 1)

        let png = try #require(await ChartPicture.data(for: chart, as: .png))
        let bitmap = try #require(NSBitmapImageRep(data: png))
        #expect(bitmap.pixelsWide == Int((picture.size.width * 2).rounded()))
        #expect(bitmap.pixelsHigh == Int((picture.size.height * 2).rounded()))
    }

    @Test func theExportMenuNamesEachPictureFormat() {
        #expect(ChartPictureFormat.allCases.map(\.menuTitle) ==
                ["PowerPoint Slide (.pptx)…", "SVG Image (.svg)…", "PDF Document (.pdf)…", "PNG Image (.png)…"])
    }

    // MARK: - Title block and slide frame (v0.55); the port's title*/frame* tests

    @Test func pageSettingsAreSavedAndOldFilesOpen() throws {
        var project = ChartProject(chart: chart())
        project.activeChart.page.showsTitleBlock = true
        project.activeChart.page.subtitle = "Steering committee"
        project.activeChart.page.date = .fixed
        project.activeChart.page.fixedDate = TestSupport.day(2026, 9, 25)
        project.activeChart.page.slideFrame = .standard
        let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(project))
        #expect(reopened.activeChart.page == project.activeChart.page)

        // A chart saved before pages existed opens with none of it.
        let fresh = try ChartFileFormat.encode(ChartProject(chart: chart()))
        var json = try #require(try JSONSerialization.jsonObject(with: fresh) as? [String: Any])
        var sheets = try #require(json["sheets"] as? [[String: Any]])
        var chartJSON = try #require(sheets[0]["chart"] as? [String: Any])
        chartJSON["page"] = nil
        sheets[0]["chart"] = chartJSON
        json["sheets"] = sheets
        let old = try ChartFileFormat.decode(JSONSerialization.data(withJSONObject: json))
        #expect(old.activeChart.page == PageSettings())
    }

    @Test func theTitleFollowsTheTabUntilOneIsTyped() throws {
        var project = ChartProject(chart: chart())
        project.activeChart.page.showsTitleBlock = true
        #expect(project.activeChart.resolvedPageTitle == "Chart 1")
        _ = project.renameSheet(id: project.activeSheetID, to: "Retrofit")
        #expect(project.activeChart.resolvedPageTitle == "Retrofit")
        project.activeChart.page.title = "Autonomy retrofit: plan of record"
        #expect(project.activeChart.resolvedPageTitle == "Autonomy retrofit: plan of record")
        // The tab's name is never written into the chart, but comes back with the tab.
        let data = try ChartFileFormat.encode(project)
        #expect(!String(decoding: data, as: UTF8.self).contains("tabName"))
        #expect(try ChartFileFormat.decode(data).activeChart.tabName == "Retrofit")
    }

    @Test func theTitleBlockSitsAboveTheTimelineAndHeader() {
        var chart = chart()
        chart.tabName = "Plan"
        chart.showsTimeline = true
        let before = ChartPicture.metrics(for: chart)
        chart.page.showsTitleBlock = true
        let metrics = ChartPicture.metrics(for: chart)
        #expect(metrics.titleBlockHeight > 0)
        #expect(metrics.timelineTop == metrics.titleBlockHeight)
        #expect(metrics.headerTop == metrics.titleBlockHeight + metrics.timelineHeight)
        #expect(metrics.gridTop == before.gridTop + metrics.titleBlockHeight)
        #expect(ChartPicture.svgDocument(for: chart).markup.contains(">Plan</text>"))

        // A subtitle adds a line; an empty one doesn't.
        let plain = metrics.titleBlockHeight
        chart.page.subtitle = "   "
        #expect(ChartPicture.metrics(for: chart).titleBlockHeight == plain)
        chart.page.subtitle = "For the steering committee"
        #expect(ChartPicture.metrics(for: chart).titleBlockHeight > plain)
        #expect(ChartPicture.svgDocument(for: chart).markup.contains(">For the steering committee</text>"))
    }

    @Test func aNarrowChartWidensToHoldItsTitle() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "A", row: 0, startDay: 10, durationDays: 1)]
        chart.page.showsTitleBlock = true
        chart.page.title = "A rather long title for so small a plan, to be sure"
        chart.page.date = .today
        let metrics = ChartPicture.metrics(for: chart)
        let layout = try #require(TitleBlockLayout(chart: chart))
        #expect(ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics).width >= layout.minimumWidth)
    }

    @Test func aSlideFrameShapesThePicture() async throws {
        var chart = chart()
        let metrics = ChartPicture.metrics(for: chart)
        let content = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: metrics)
        for (frame, ratio) in [(SlideFrame.widescreen, 16.0 / 9.0), (.standard, 4.0 / 3.0)] {
            chart.page.slideFrame = frame
            let framed = ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics)
            #expect(abs(framed.width / framed.height - ratio) < 0.01)
            #expect(framed.insetBy(dx: -0.5, dy: -0.5).contains(content))
            #expect(abs(framed.midX - content.midX) < 0.5 && abs(framed.midY - content.midY) < 0.5)
        }

        // A framed chart's PDF is a slide's page; without a frame, the picture's own size.
        chart.page.slideFrame = .widescreen
        let pdf = try #require(await ChartPicture.data(for: chart, as: .pdf))
        let page = try #require(PDFDocument(data: pdf)?.page(at: 0)).bounds(for: .mediaBox).size
        #expect(abs(page.width - 960) < 1 && abs(page.height - 540) < 1)
        chart.page.slideFrame = .none
        let natural = ChartPicture.svgDocument(for: chart).size
        let plainPDF = try #require(await ChartPicture.data(for: chart, as: .pdf))
        let plainPage = try #require(PDFDocument(data: plainPDF)?.page(at: 0)).bounds(for: .mediaBox).size
        #expect(abs(plainPage.width - natural.width) < 1 && abs(plainPage.height - natural.height) < 1)
    }
}
