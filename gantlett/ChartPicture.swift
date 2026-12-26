import Foundation
import CoreGraphics
import UniformTypeIdentifiers

/// The picture of a chart: what Copy Chart puts on the clipboard, Print
/// puts on paper, and File ▸ Export saves as a PowerPoint slide, SVG, PDF, or PNG. All
/// draw it from here, so what is pasted, printed, and saved can't
/// disagree (see docs/spec/presentation-output.md).
///
/// It is the page cropped to what's on it: every item drawn (with its
/// side label, callout tail, and baseline mark), widened to the full
/// height of each band that's showing, plus a margin of page. The empty
/// days and rows the canvas pads itself out with for comfortable
/// scrolling aren't part of it.
enum ChartPicture {
    /// The margin of page left around the items.
    static let margin: CGFloat = 30

    /// The chart's own persisted `zoom`/`rowScale`, the scale the canvas
    /// last displayed (see `ContentView.commitViewScale`), so a picture
    /// is drawn at the size the person was looking at.
    static func metrics(for chart: ChartModel) -> ChartMetrics {
        ChartMetrics.compute(for: chart, zoom: chart.zoom, rowScale: chart.rowScale)
    }

    /// The region of page, in canvas coordinates, the picture shows:
    /// every item when `itemIDs` is nil, or just those items, grown to
    /// the chart's slide frame when it has one. It can reach past the
    /// page's own edges, where a frame adds page around the content.
    static func rect(for chart: ChartModel, itemIDs: Set<UUID>?, metrics: ChartMetrics) -> CGRect {
        framed(contentRect(for: chart, itemIDs: itemIDs, metrics: metrics), to: chart.page.slideFrame)
    }

    /// `rect` grown to `frame`'s shape by adding page on its short side,
    /// the content centred.
    static func framed(_ rect: CGRect, to frame: SlideFrame) -> CGRect {
        guard let ratio = frame.aspectRatio, rect.height > 0 else { return rect }
        if rect.width / rect.height < ratio {
            let width = rect.height * ratio
            return rect.insetBy(dx: -(width - rect.width) / 2, dy: 0)
        }
        let height = rect.width / ratio
        return rect.insetBy(dx: 0, dy: -(height - rect.height) / 2)
    }

    /// View ▸ Zoom to Fit: the zoom at which everything on the chart, labels
    /// included, is across a canvas `width` wide, and where across the page
    /// the canvas then begins. Nil on an empty chart.
    static func zoomToFit(_ chart: ChartModel, width: CGFloat) -> (zoom: CGFloat, left: CGFloat)? {
        guard !chart.items.isEmpty else { return nil }
        let padding: CGFloat = 24, smallest: CGFloat = 0.05, largest: CGFloat = 2
        var room = max(100, width - 2 * padding)
        // Notes aren't measured in days, and a glued one's day changes with the zoom.
        let axis = ChartMetrics.compute(for: chart, zoom: 1, rowScale: chart.rowScale).axis
        let folding = Folding(chart)
        let measured = chart.items.filter { !$0.kind.isNote && !folding.filteredOut.contains($0.id) }
        let first = measured.map { axis.column($0.startDay) }.min() ?? 0
        let last = measured.map { axis.column(max(chart.seriesEnd(of: $0), $0.startDay + 1)) }.max() ?? 0
        func content(at zoom: CGFloat, _ ids: Set<UUID>?) -> CGRect {
            let metrics = ChartMetrics.compute(for: chart, zoom: zoom, rowScale: chart.rowScale)
            let rect = contentRect(for: chart, itemIDs: ids, metrics: metrics)
            // Swimlane headings are in view even when it's the schedule alone that's fitted.
            guard ids != nil, metrics.swimlaneWidth > 0 else { return rect }
            return rect.union(CGRect(x: 0, y: rect.minY, width: 0, height: rect.height))
        }
        // The items' days alone set the most it can be. Labels and notes keep
        // their size in points at every zoom, so what they add is found by
        // trying. Notes may cost the plan a quarter of its size; when they
        // need more, they may run past the edge, and it's the schedule and
        // its labels that are fitted, at no less than half. The padding gives
        // way before the notes do: ones that fit the canvas without it are
        // taken in, not cut off at its edge.
        let most = min(largest, max(smallest, room / (CGFloat(max(1, last - first)) * ChartMetrics.referenceDayWidth)))
        let least = max(smallest, most / 2)
        let schedule = Set(chart.items.filter(\.kind.canShowOnTimeline).map(\.id))
        var fitted: Set<UUID>?
        if !schedule.isEmpty {
            let withNotes = content(at: max(least, most * 0.75), nil).width
            if withNotes > max(room, width) { fitted = schedule } else { room = max(room, withNotes) }
        }
        var zoom = most
        if content(at: most, fitted).width > room {
            zoom = least
            var over = most
            while over - zoom > most / 500 {
                let middle = (zoom + over) / 2
                if content(at: middle, fitted).width <= room { zoom = middle } else { over = middle }
            }
        }
        // Centred, or from its start when it's still too wide.
        let shown = content(at: zoom, fitted)
        return (zoom, shown.width > room ? shown.minX - padding : shown.midX - width / 2)
    }

    /// The picture before any slide frame: the items, their margin, and
    /// every band showing, wide enough for the title block's text.
    static func contentRect(for chart: ChartModel, itemIDs: Set<UUID>?, metrics: ChartMetrics) -> CGRect {
        let fullRect = CGRect(x: 0, y: 0, width: metrics.contentWidth, height: metrics.contentHeight)

        var bounds: CGRect?
        func include(_ box: CGRect) { bounds = bounds.map { $0.union(box) } ?? box }
        let drawnItems = itemIDs.map { ids in chart.items.filter { ids.contains($0.id) } } ?? chart.items
        for item in drawnItems where !metrics.folding.isHidden(item.id) {
            let rect = metrics.resolvedRect(for: item, in: chart)
            include(SVGChartRenderer.rotatedBounds(of: rect, degrees: item.rotation))
            for occurrence in metrics.laterOccurrences(of: item, in: chart) { include(occurrence.rect) }
            if let labelRect = SVGChartRenderer.labelRect(for: item, rect: rect, chart: chart, metrics: metrics) {
                include(labelRect)
            }
            if let tailTip = metrics.calloutTailTipPoint(for: item, in: chart) {
                include(CGRect(origin: tailTip, size: .zero))
            }
        }
        // A baseline can sit well to one side of its slipped item.
        for mark in BaselineMark.marks(for: chart, metrics: metrics, itemIDs: itemIDs) {
            include(mark.rect)
        }
        for mark in DeadlineMark.marks(for: chart, metrics: metrics, itemIDs: itemIDs) {
            include(mark.rect)
        }
        guard var rect = bounds else { return fullRect }
        rect = rect.insetBy(dx: -margin, dy: -margin)
        // Every swimlane whole, empty rows and all.
        if itemIDs == nil, let lanes = SwimlaneLayout(chart: chart, metrics: metrics)?.blocks, let first = lanes.first, let last = lanes.last {
            rect = rect.union(CGRect(x: rect.minX, y: first.rect.minY, width: rect.width, height: last.rect.maxY + 1 - first.rect.minY))
        }
        // Every band showing is carried at its full height over the same
        // span of days: the timeline and header above (which is why this
        // runs from the top of the page), and the utilisation graph and
        // legend below, which cropping to the items would slice off.
        rect = rect.union(CGRect(x: rect.minX, y: 0, width: rect.width, height: metrics.gridTop))
        if metrics.resourceGraphHeight > 0 {
            rect = rect.union(CGRect(x: rect.minX, y: metrics.resourceGraphTop,
                                     width: rect.width, height: metrics.resourceGraphHeight))
        }
        if metrics.markerLegendHeight > 0 {
            rect = rect.union(CGRect(x: rect.minX, y: metrics.markerLegendTop,
                                     width: rect.width, height: metrics.markerLegendHeight))
        }
        rect = rect.intersection(fullRect)
        // The label column and swimlane headings are bands at the page's left edge, so a whole
        // chart's picture reaches back to take it in, as it takes in the
        // bands above and below. A selection is just its items.
        if itemIDs == nil, metrics.leadingWidth > 0, rect.minX > 0 {
            rect.size.width += rect.minX
            rect.origin.x = 0
        }
        // The title block's text is anchored to the picture, so a narrow
        // chart widens to hold it rather than cutting its title short.
        if let title = TitleBlockLayout(chart: chart), rect.width < title.minimumWidth {
            rect.size.width = title.minimumWidth
        }
        return rect
    }

    /// The picture as SVG, at `metrics` (the chart's own by default).
    static func svgDocument(for chart: ChartModel, itemIDs: Set<UUID>? = nil, metrics: ChartMetrics? = nil) -> SVGDocument {
        let metrics = metrics ?? Self.metrics(for: chart)
        let content = contentRect(for: chart, itemIDs: itemIDs, metrics: metrics)
        return SVGChartRenderer.svgDocument(for: chart, metrics: metrics, cropRect: framed(content, to: chart.page.slideFrame),
                                            itemIDs: itemIDs, anchorRect: content)
    }

    /// The picture as it becomes a PDF: the SVG document itself, unless
    /// the chart has a slide frame, when it declares the slide's size
    /// and is scaled onto it, so the PDF's page is a slide's page (which
    /// is how an app that sizes a pasted PDF by its page, LibreOffice
    /// Impress, lands it exactly on the slide).
    static func pdfSourceDocument(for chart: ChartModel, itemIDs: Set<UUID>? = nil, metrics: ChartMetrics? = nil) -> SVGDocument {
        let metrics = metrics ?? Self.metrics(for: chart)
        let content = contentRect(for: chart, itemIDs: itemIDs, metrics: metrics)
        return SVGChartRenderer.svgDocument(for: chart, metrics: metrics, cropRect: framed(content, to: chart.page.slideFrame),
                                            itemIDs: itemIDs, displaySize: chart.page.slideFrame.slideSize, anchorRect: content)
    }

    /// The picture in `format`, as the bytes of a file. SVG and PDF are
    /// vectors at one point per point (a framed PDF on a slide's page);
    /// PNG is drawn at twice that, for a sharp image on a high-resolution
    /// screen or slide. A PowerPoint slide is the same picture made of
    /// PowerPoint's own shapes. `nil` if the PDF or PNG conversion failed.
    @MainActor
    static func data(for chart: ChartModel, itemIDs: Set<UUID>? = nil, as format: ChartPictureFormat) async -> Data? {
        switch format {
        case .svg:
            return svgDocument(for: chart, itemIDs: itemIDs).markup.data(using: .utf8)
        case .pdf:
            let document = pdfSourceDocument(for: chart, itemIDs: itemIDs)
            return await SVGToPDF.pdfData(fromSVG: document.markup, size: document.size)
        case .png:
            let document = svgDocument(for: chart, itemIDs: itemIDs)
            return await SVGToPDF.pngData(fromSVG: document.markup, size: document.size, scale: 2)
        case .pptx:
            return PPTXChartRenderer.package(for: chart, itemIDs: itemIDs).data
        }
    }
}

/// The picture formats File ▸ Export offers beneath the schedule formats
/// (see `ChartInterchangeFormat`).
nonisolated enum ChartPictureFormat: String, CaseIterable, Identifiable, Sendable {
    case pptx, svg, pdf, png

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .pptx: "PowerPoint Slide"
        case .svg: "SVG Image"
        case .pdf: "PDF Document"
        case .png: "PNG Image"
        }
    }

    var menuTitle: String { "\(displayName) (.\(fileExtension))…" }

    var fileExtension: String { rawValue }

    var contentType: UTType {
        switch self {
        case .pptx: UTType(filenameExtension: "pptx") ?? .presentation
        case .svg: .svg
        case .pdf: .pdf
        case .png: .png
        }
    }
}
