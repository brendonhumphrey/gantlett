import Foundation
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// The rendered result of an `SVGChartRenderer` export: the SVG markup
/// itself, plus the pixel size its `viewBox` declares. The size travels
/// separately from the markup so `SVGToPDF` can size the hidden web view
/// it uses to convert this into a PDF pasteboard fallback, without
/// having to parse it back out of the SVG text.
struct SVGDocument: Equatable, Sendable {
    var markup: String
    var size: CGSize
}

/// Renders a subset of a chart's items — plus any dependency arrows that
/// run entirely between them — as a standalone SVG document. This is
/// placed on the system Clipboard alongside the app's own JSON
/// representation whenever objects are copied, so that pasting into a
/// vector-aware consumer (e.g. LibreOffice on macOS) yields a scalable
/// image that stays crisp at any size, instead of a fixed-resolution
/// bitmap.
///
/// `PPTXChartRenderer` draws the same things as PowerPoint's own shapes. A
/// change to what's drawn here is made there too.
enum SVGChartRenderer {
    private static let padding: CGFloat = 20
    private static let fontFamily = "-apple-system, 'Helvetica Neue', Arial, sans-serif"
    static let secondaryGray = ItemColor(red: 0.56, green: 0.56, blue: 0.58, opacity: 1)
    static let white = ItemColor(red: 1, green: 1, blue: 1, opacity: 1)

    /// Builds the SVG document for `items`, or `nil` if there's nothing to
    /// draw. `metrics` supplies the same day/row geometry the canvas uses,
    /// so the exported image matches what was on screen at copy time.
    /// `chart` is the *full* chart `items` was selected from — needed so
    /// an anchored annotation resolves against its anchor (see
    /// `ChartMetrics.resolvedRect`) even if that anchor itself wasn't
    /// part of the selection being copied.
    static func svgDocument(for items: [GanttItem], dependencies: [Dependency], chart: ChartModel, metrics: ChartMetrics) -> SVGDocument? {
        // Drawn as seen: what a collapsed summary hides isn't part of it.
        let items = items.filter { !metrics.folding.isHidden($0.id) }
        guard !items.isEmpty else { return nil }

        let itemIDs = Set(items.map(\.id))
        let relevantDependencies = drawnLinks(dependencies, among: itemIDs, metrics: metrics)
        let rawRects = Dictionary(uniqueKeysWithValues: items.map { ($0.id, metrics.resolvedRect(for: $0, in: chart)) })

        var bounds: CGRect?
        for item in items {
            guard let rect = rawRects[item.id] else { continue }
            let box = rotatedBounds(of: rect, degrees: item.rotation)
            bounds = bounds.map { $0.union(box) } ?? box
            for occurrence in metrics.laterOccurrences(of: item, in: chart) { bounds = bounds.map { $0.union(occurrence.rect) } }
            if let labelRect = labelRect(for: item, rect: rect, chart: chart, metrics: metrics) {
                bounds = bounds.map { $0.union(labelRect) } ?? labelRect
            }
            if let tailTip = metrics.calloutTailTipPoint(for: item, in: chart) {
                bounds = bounds.map { $0.union(CGRect(origin: tailTip, size: .zero)) } ?? CGRect(origin: tailTip, size: .zero)
            }
        }
        // A baseline can sit well to one side of its item once the item
        // has slipped, so the copy is cropped to hold both.
        for mark in BaselineMark.marks(for: chart, metrics: metrics, itemIDs: Set(items.map(\.id))) {
            bounds = bounds.map { $0.union(mark.rect) } ?? mark.rect
        }
        let deadlines = DeadlineMark.marks(for: chart, metrics: metrics, itemIDs: itemIDs)
        for mark in deadlines {
            bounds = bounds.map { $0.union(mark.rect) } ?? mark.rect
        }
        guard let rawBounds = bounds else { return nil }
        let canvasBounds = rawBounds.insetBy(dx: -padding, dy: -padding)

        let rects = rawRects.mapValues { $0.offsetBy(dx: -canvasBounds.minX, dy: -canvasBounds.minY) }

        // Analysed over the whole chart, not just the copied items: what
        // makes a task critical is everything downstream of it, which a
        // selection needn't include.
        let criticalPath = chart.showsCriticalPath ? chart.criticalPathAnalysis().asSeen(through: metrics.folding) : nil
        var body = baselineSVG(BaselineMark.marks(for: chart, metrics: metrics, itemIDs: Set(items.map(\.id))).map {
            var mark = $0
            mark.rect = mark.rect.offsetBy(dx: -canvasBounds.minX, dy: -canvasBounds.minY)
            return mark
        })
        for item in drawingOrder(items) {
            guard let rect = rects[item.id] else { continue }
            body += element(for: item, rect: rect, chart: chart,
                            isCritical: criticalPath?.isCritical(item.id) ?? false,
                            topLimit: metrics.gridTop - canvasBounds.minY,
                            leftLimit: metrics.labelLeftLimit - canvasBounds.minX,
                            deadlineX: DeadlineMark.x(for: item, chart: chart, metrics: metrics).map { $0 - canvasBounds.minX },
                            timeBarLabel: metrics.timeBarLabels[item.id]?.offsetBy(dx: -canvasBounds.minX, dy: -canvasBounds.minY),
                            later: metrics.laterOccurrences(of: item, in: chart).map { ($0.item, $0.rect.offsetBy(dx: -canvasBounds.minX, dy: -canvasBounds.minY)) })
            body += "\n"
        }
        for dependency in relevantDependencies {
            guard let from = chart.item(withID: dependency.fromID), let to = chart.item(withID: dependency.toID) else { continue }
            let fromRect = metrics.resolvedRect(for: from, in: chart).offsetBy(dx: -canvasBounds.minX, dy: -canvasBounds.minY)
            let toRect = metrics.resolvedRect(for: to, in: chart).offsetBy(dx: -canvasBounds.minX, dy: -canvasBounds.minY)
            body += dependencyArrow(from: fromRect, to: toRect, type: dependency.type, theme: chart.theme,
                                    isCritical: criticalPath?.isCritical(dependency: dependency.id) ?? false)
            body += "\n"
        }

        body += deadlineSVG(deadlines.map {
            var mark = $0
            mark.x -= canvasBounds.minX
            mark.endX -= canvasBounds.minX
            mark.top -= canvasBounds.minY
            mark.bottom -= canvasBounds.minY
            return mark
        }, theme: chart.theme)

        let width = canvasBounds.width
        let height = canvasBounds.height
        let markup = """
        <?xml version="1.0" encoding="UTF-8" standalone="no"?>
        <svg xmlns="http://www.w3.org/2000/svg" width="\(fmt(width))" height="\(fmt(height))" viewBox="0 0 \(fmt(width)) \(fmt(height))">
        <rect x="0" y="0" width="\(fmt(width))" height="\(fmt(height))" fill="\(pageFill(chart.theme))"/>
        \(body)</svg>
        """
        return SVGDocument(markup: markup, size: CGSize(width: width, height: height))
    }

    /// Builds a standalone SVG document for the *entire* chart — the
    /// calendar/grid background (see `gridSVG`) plus every item and
    /// dependency arrow — sized to the full canvas content area at
    /// `metrics`' current zoom/resolution. Unlike `svgDocument(for
    /// items:dependencies:metrics:)` above, which only ever draws the
    /// current selection tightly cropped to its own bounds, this always
    /// draws the whole drawing including its background, for "Copy
    /// Chart" to put a WYSIWYG vector rendering on the clipboard.
    static func svgDocument(for chart: ChartModel, metrics: ChartMetrics) -> SVGDocument {
        let fullRect = CGRect(x: 0, y: 0, width: metrics.contentWidth, height: metrics.contentHeight)
        return svgDocument(for: chart, metrics: metrics, cropRect: fullRect, itemIDs: nil)
    }

    /// Builds the same whole-chart drawing as `svgDocument(for:metrics:)`
    /// above, but windowed to `cropRect` (a sub-rectangle of the full
    /// canvas, in the same day/row coordinate space as `metrics`) rather
    /// than the entire canvas, and restricted to `itemIDs` when given.
    /// Used by printing, which — unlike Copy Chart's whole-drawing
    /// clipboard export — needs to land on a single page sized to the
    /// chart's actual content rather than the full canvas (which pads
    /// out to a minimum day/row count for comfortable on-screen
    /// scrolling). Cropping is just a change of `viewBox`/declared size
    /// around body markup drawn in the same full-canvas coordinates,
    /// the SVG counterpart of cropping a rendered view with `.offset` +
    /// `.frame` + `.clipped()`.
    ///
    /// `displaySize`, when given, is the size the document declares
    /// instead of the crop's own, the drawing scaled to fit it: how a
    /// framed picture's PDF gets a slide's page (see `SlideFrame`).
    ///
    /// `anchorRect`, when given, is the span the bands anchor their text
    /// to instead of `cropRect`: the content a slide frame was grown
    /// around, so a title or legend stays beside the chart rather than
    /// drifting into the page the frame added.
    static func svgDocument(for chart: ChartModel, metrics: ChartMetrics, cropRect: CGRect, itemIDs: Set<UUID>?,
                            displaySize: CGSize? = nil, anchorRect: CGRect? = nil) -> SVGDocument {
        let anchor = anchorRect ?? cropRect
        let printedItems = chart.items.filter { (itemIDs?.contains($0.id) ?? true) && !metrics.folding.isHidden($0.id) }
        let printedItemIDs = Set(printedItems.map(\.id))

        let lanes = itemIDs == nil ? SwimlaneLayout(chart: chart, metrics: metrics) : nil
        var body = lanes.map { swimlaneBandsSVG($0, from: 0, to: metrics.contentWidth) } ?? ""
        body += gridSVG(chart: chart, metrics: metrics)
        body += resourceGraphSVG(chart: chart, metrics: metrics, cropRect: anchor)
        body += titleBlockSVG(chart: chart, metrics: metrics, cropRect: anchor)
        if metrics.timelineHeight > 0 {
            // The band is laid out from the top of the page; the title
            // block, when there is one, sits above it.
            body += "<g transform=\"translate(0,\(fmt(metrics.timelineTop)))\">\n"
                + timelineSVG(chart: chart, metrics: metrics, cropRect: anchor) + "</g>\n"
        }
        body += markerLegendSVG(chart: chart, metrics: metrics, cropRect: anchor)
        body += baselineSVG(BaselineMark.marks(for: chart, metrics: metrics, itemIDs: itemIDs))
        let criticalPath = chart.showsCriticalPath ? chart.criticalPathAnalysis().asSeen(through: metrics.folding) : nil
        for item in drawingOrder(printedItems) {
            body += element(for: item, rect: metrics.resolvedRect(for: item, in: chart), chart: chart,
                            isCritical: criticalPath?.isCritical(item.id) ?? false,
                            topLimit: metrics.gridTop, leftLimit: metrics.labelLeftLimit,
                            deadlineX: DeadlineMark.x(for: item, chart: chart, metrics: metrics),
                            timeBarLabel: metrics.timeBarLabels[item.id],
                            later: metrics.laterOccurrences(of: item, in: chart))
            body += "\n"
        }
        for dependency in drawnLinks(chart.dependencies, among: printedItemIDs, metrics: metrics) {
            guard let from = chart.item(withID: dependency.fromID),
                  let to = chart.item(withID: dependency.toID) else { continue }
            body += dependencyArrow(from: metrics.resolvedRect(for: from, in: chart), to: metrics.resolvedRect(for: to, in: chart), type: dependency.type, theme: chart.theme,
                                    isCritical: criticalPath?.isCritical(dependency: dependency.id) ?? false)
            body += "\n"
        }

        body += deadlineSVG(DeadlineMark.marks(for: chart, metrics: metrics, itemIDs: itemIDs), theme: chart.theme)

        if itemIDs == nil {
            body += labelColumnSVG(chart: chart, metrics: metrics, left: metrics.swimlaneWidth, lanes: lanes)
        }
        if let lanes { body += swimlaneHeadingsSVG(lanes) }

        let size = displaySize ?? cropRect.size
        let markup = """
        <?xml version="1.0" encoding="UTF-8" standalone="no"?>
        <svg xmlns="http://www.w3.org/2000/svg" width="\(fmt(size.width))" height="\(fmt(size.height))" viewBox="\(fmt(cropRect.minX)) \(fmt(cropRect.minY)) \(fmt(cropRect.width)) \(fmt(cropRect.height))">
        <rect x="\(fmt(cropRect.minX))" y="\(fmt(cropRect.minY))" width="\(fmt(cropRect.width))" height="\(fmt(cropRect.height))" fill="\(pageFill(chart.theme))"/>
        \(body)</svg>
        """
        return SVGDocument(markup: markup, size: size)
    }

    /// Boxes and then time bars first, so a deadline's line runs behind the
    /// bars and notes it passes rather than through their words, as the
    /// canvas layers them.
    static func drawingOrder(_ items: [GanttItem]) -> [GanttItem] {
        items.filter { $0.kind == .box } + items.filter { $0.kind == .timeBar }
            + items.filter { $0.kind != .box && $0.kind != .timeBar }
    }

    /// The links to draw among `itemIDs`: those with both ends in view, a
    /// hidden end meeting its collapsed summary's bar at its own dates, and
    /// one for each lot merged.
    static func drawnLinks(_ dependencies: [Dependency], among itemIDs: Set<UUID>, metrics: ChartMetrics) -> [Dependency] {
        let folding = metrics.folding
        return dependencies.filter {
            folding.showsLink($0) && itemIDs.contains(folding.shown($0.fromID)) && itemIDs.contains(folding.shown($0.toID))
        }
    }

    // MARK: - Label column

    /// The label column (see `LabelColumnLayout`) at `left`, the picture's
    /// left edge: on the page's colour so the chart doesn't show through,
    /// headings on the header's background, the row lines running on
    /// through it, and a hairline against the chart. Drawn last, over
    /// anything that reaches that far left.
    private static func labelColumnSVG(chart: ChartModel, metrics: ChartMetrics, left: CGFloat, lanes: SwimlaneLayout?) -> String {
        guard let layout = LabelColumnLayout(chart: chart, metrics: metrics) else { return "" }
        let paint = GridPaint(chart.theme)
        let ink = chart.theme.pageInk ?? ItemColor(red: 0.12, green: 0.14, blue: 0.16, opacity: 1)
        let subtle = chart.theme.secondaryText ?? secondaryGray
        let family = layout.fontFamily.map { "'\(escape($0))', \(fontFamily)" } ?? fontFamily
        let top = metrics.headerTop, bottom = metrics.gridTop + metrics.chartHeight
        let width = layout.width
        var svg = "<rect x=\"\(fmt(left))\" y=\"\(fmt(top))\" width=\"\(fmt(width))\" height=\"\(fmt(bottom - top))\" fill=\"\(pageFill(chart.theme))\"/>\n"
        svg += "<rect x=\"\(fmt(left))\" y=\"\(fmt(top))\" width=\"\(fmt(width))\" height=\"\(fmt(metrics.headerHeight))\" " +
               "fill=\"\(rgb(paint.header))\" fill-opacity=\"\(fmt(paint.header.opacity))\"/>\n"
        func text(_ string: String, x: CGFloat, y: CGFloat, size: CGFloat, weight: Int, color: ItemColor,
                  opacity: Double, anchor: String) -> String {
            "<text x=\"\(fmt(x))\" y=\"\(fmt(y))\" text-anchor=\"\(anchor)\" dominant-baseline=\"middle\" " +
            "font-family=\"\(family)\" font-size=\"\(fmt(size))\" font-weight=\"\(weight)\" " +
            "fill=\"\(rgb(color))\" fill-opacity=\"\(fmt(CGFloat(opacity)))\">\(escape(string))</text>\n"
        }
        if let lanes { svg += swimlaneBandsSVG(lanes, from: left, to: left + width) }
        let offsets = layout.columnOffsets
        for (column, offset) in zip(layout.columns, offsets) {
            let x = column.leading ? left + offset + LabelColumnLayout.padding : left + offset + column.width - LabelColumnLayout.padding
            svg += text(column.title, x: x, y: top + metrics.headerHeight / 2, size: layout.detailSize, weight: 600,
                        color: subtle, opacity: secondaryTextOpacity, anchor: column.leading ? "start" : "end")
        }
        for lane in 0...metrics.laneCount {
            let y = metrics.yForLane(lane)
            svg += "<line x1=\"\(fmt(left))\" y1=\"\(fmt(y))\" x2=\"\(fmt(left + width))\" y2=\"\(fmt(y))\" " +
                   "stroke=\"\(rgb(paint.line))\" stroke-opacity=\"\(fmt(0.25 * paint.strength))\" stroke-width=\"1\"/>\n"
        }
        for row in layout.rows {
            let y = metrics.yForRow(row.row) + metrics.rowHeight / 2
            svg += text(layout.fittedName(row), x: left + LabelColumnLayout.padding + CGFloat(row.depth) * LabelColumnLayout.indent,
                        y: y, size: layout.nameSize, weight: row.isSummary ? 600 : 400, color: ink, opacity: 1, anchor: "start")
            for (index, detail) in row.details.enumerated() where !detail.isEmpty {
                let column = layout.columns[index + 1]
                svg += text(detail, x: left + offsets[index + 1] + column.width - LabelColumnLayout.padding, y: y,
                            size: layout.detailSize, weight: 400, color: subtle, opacity: secondaryTextOpacity, anchor: "end")
            }
        }
        svg += "<line x1=\"\(fmt(left + width))\" y1=\"\(fmt(top))\" x2=\"\(fmt(left + width))\" y2=\"\(fmt(bottom))\" " +
               "stroke=\"rgb(0,0,0)\" stroke-opacity=\"0.18\" stroke-width=\"1\"/>\n"
        return svg
    }

    // MARK: - Swimlanes

    /// Each lane's tint over its rows, with a line along its top and bottom,
    /// beneath the grid's own lines.
    private static func swimlaneBandsSVG(_ layout: SwimlaneLayout, from left: CGFloat, to right: CGFloat) -> String {
        var svg = ""
        for block in layout.blocks {
            svg += "<rect x=\"\(fmt(left))\" y=\"\(fmt(block.rect.minY))\" width=\"\(fmt(right - left))\" height=\"\(fmt(block.rect.height))\" " +
                   "fill=\"\(rgb(block.color))\" fill-opacity=\"\(fmt(SwimlaneLayout.tint))\"/>\n"
            for y in [block.rect.minY, block.rect.maxY] {
                svg += "<line x1=\"\(fmt(left))\" y1=\"\(fmt(y))\" x2=\"\(fmt(right))\" y2=\"\(fmt(y))\" " +
                       "stroke=\"\(rgb(block.color))\" stroke-opacity=\"\(fmt(SwimlaneLayout.edge))\" stroke-width=\"1\"/>\n"
            }
        }
        return svg
    }

    /// The lanes' headings down the page's left edge (see `SwimlaneLayout`).
    private static func swimlaneHeadingsSVG(_ layout: SwimlaneLayout) -> String {
        let family = layout.fontFamily.map { "'\(escape($0))', \(fontFamily)" } ?? fontFamily
        var svg = ""
        for block in layout.blocks {
            let rect = block.rect.insetBy(dx: 0, dy: 0.5)
            svg += "<rect x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.minY))\" width=\"\(fmt(rect.width))\" height=\"\(fmt(rect.height))\" " +
                   "fill=\"\(rgb(block.color))\"/>\n"
            for (index, line) in block.lines.enumerated() {
                let centre = layout.lineCentre(index, in: block)
                svg += "<text x=\"\(fmt(centre.x))\" y=\"\(fmt(centre.y))\" text-anchor=\"middle\" dominant-baseline=\"middle\" " +
                       "font-family=\"\(family)\" font-size=\"\(fmt(layout.fontSize))\" font-weight=\"600\" " +
                       "fill=\"\(rgb(block.label))\">\(escape(line))</text>\n"
            }
        }
        return svg
    }

    // MARK: - Title block

    /// The title block across the top of the page, from `TitleBlockLayout`
    /// as `TitleBlockLayer` draws it: on the page's own colour, so the
    /// grid's lines don't run through it, with its text anchored to the
    /// picture's horizontal extent (`cropRect`).
    private static func titleBlockSVG(chart: ChartModel, metrics: ChartMetrics, cropRect: CGRect) -> String {
        guard metrics.titleBlockHeight > 0, let layout = TitleBlockLayout(chart: chart) else { return "" }
        let ink = chart.theme.pageInk ?? ItemColor(red: 0, green: 0, blue: 0, opacity: 1)
        let subtle = chart.theme.secondaryText ?? secondaryGray
        let family = layout.fontFamily.map { "'\(escape($0))', \(fontFamily)" } ?? fontFamily
        let left = cropRect.minX + TitleBlockLayout.inset, right = cropRect.maxX - TitleBlockLayout.inset
        func text(_ string: String, x: CGFloat, y: CGFloat, size: CGFloat, weight: Int, color: ItemColor,
                  opacity: Double, anchor: String) -> String {
            "<text x=\"\(fmt(x))\" y=\"\(fmt(y))\" text-anchor=\"\(anchor)\" dominant-baseline=\"middle\" " +
            "font-family=\"\(family)\" font-size=\"\(fmt(size))\" font-weight=\"\(weight)\" " +
            "fill=\"\(rgb(color))\" fill-opacity=\"\(fmt(CGFloat(opacity)))\">\(escape(string))</text>\n"
        }
        var svg = "<rect x=\"\(fmt(min(0, cropRect.minX)))\" y=\"0\" width=\"\(fmt(max(metrics.contentWidth, cropRect.maxX) - min(0, cropRect.minX)))\" " +
                  "height=\"\(fmt(metrics.titleBlockHeight))\" fill=\"\(pageFill(chart.theme))\"/>\n"
        svg += text(layout.title, x: left, y: layout.titleY, size: layout.titleSize, weight: 600,
                    color: ink, opacity: 1, anchor: "start")
        if let subtitle = layout.subtitle {
            svg += text(subtitle, x: left, y: layout.subtitleY, size: layout.detailSize, weight: 400,
                        color: subtle, opacity: secondaryTextOpacity, anchor: "start")
        }
        if let date = layout.date {
            svg += text(date, x: right, y: layout.dateY, size: layout.detailSize, weight: 400,
                        color: subtle, opacity: secondaryTextOpacity, anchor: "end")
        }
        return svg
    }

    // MARK: - Calendar/grid background

    static let gridGray = ItemColor(red: 142.0 / 255, green: 142.0 / 255, blue: 147.0 / 255, opacity: 1)
    private static let todayRed = ItemColor(red: 1, green: 59.0 / 255, blue: 48.0 / 255, opacity: 1)

    /// The page's own colours under a theme, with Classic's unset ones
    /// filled in as `GridLayer` draws them.
    struct GridPaint {
        var line: ItemColor = SVGChartRenderer.gridGray
        var strength: Double = 1
        var text: ItemColor = SVGChartRenderer.gridGray
        /// Whether the header text is the theme's own, which then draws
        /// its faint day letters stronger, as `GridLayer` does.
        var themedText = false
        var header = ItemColor(red: 142.0 / 255, green: 142.0 / 255, blue: 147.0 / 255, opacity: 0.08)
        var weekend = ItemColor(red: 142.0 / 255, green: 142.0 / 255, blue: 147.0 / 255, opacity: 0.06)
        var today: ItemColor = SVGChartRenderer.todayRed

        static let classic = GridPaint()

        init() {}

        init(_ theme: ChartTheme) {
            line = theme.gridColor ?? line
            strength = theme.gridStrength
            text = theme.headerText ?? text
            themedText = theme.headerText != nil
            header = theme.headerBackground ?? header
            weekend = theme.weekendColor ?? weekend
            today = theme.todayLine ?? today
        }

        /// The utilisation band's: lines in the grid's colour, text in the
        /// theme's secondary text colour, as `ResourceGraphLayer` draws them.
        init(graphOf theme: ChartTheme) {
            line = theme.gridColor ?? line
            strength = theme.gridStrength
            text = theme.secondaryText ?? text
        }

        func textOpacity(_ opacity: Double) -> Double {
            themedText && opacity < 1 ? 0.55 : opacity
        }
    }

    private static func pageFill(_ theme: ChartTheme) -> String {
        theme.pageBackground.map(rgb) ?? "white"
    }

    /// Renders the header band, today marker, weekend shading, row
    /// lines, and the resolution-specific boundary lines/labels — the
    /// SVG counterpart of `GridLayer`'s `Canvas` drawing in
    /// `GanttCanvasView.swift`, both drawing one `TimeScaleLayout`.
    private static func gridSVG(chart: ChartModel, metrics: ChartMetrics) -> String {
        let paint = GridPaint(chart.theme)
        let width = metrics.contentWidth
        let height = metrics.contentHeight
        var svg = ""

        svg += "<rect x=\"0\" y=\"\(fmt(metrics.headerTop))\" width=\"\(fmt(width))\" height=\"\(fmt(metrics.headerHeight))\" " +
               "fill=\"\(rgb(paint.header))\" fill-opacity=\"\(fmt(paint.header.opacity))\"/>\n"

        let todayDay = chart.day(for: .now)
        if todayDay >= 0 && todayDay <= chart.projectDurationDays {
            let x = metrics.xForDay(todayDay)
            svg += "<line x1=\"\(fmt(x))\" y1=\"\(fmt(metrics.timelineTop))\" x2=\"\(fmt(x))\" y2=\"\(fmt(height))\" " +
                   "stroke=\"\(rgb(paint.today))\" stroke-width=\"1.5\" stroke-linecap=\"round\" stroke-dasharray=\"2,3\"/>\n"
        }

        let scale = TimeScaleLayout(chart: chart, metrics: metrics)

        for weekend in scale.weekends {
            svg += "<rect x=\"\(fmt(weekend.x))\" y=\"\(fmt(metrics.gridTop))\" width=\"\(fmt(weekend.width))\" " +
                   "height=\"\(fmt(metrics.chartHeight))\" fill=\"\(rgb(paint.weekend))\" fill-opacity=\"\(fmt(paint.weekend.opacity))\"/>\n"
        }

        for lane in 0...metrics.laneCount {
            let y = metrics.yForLane(lane)
            svg += "<line x1=\"0\" y1=\"\(fmt(y))\" x2=\"\(fmt(width))\" y2=\"\(fmt(y))\" " +
                   "stroke=\"\(rgb(paint.line))\" stroke-opacity=\"\(fmt(0.12 * paint.strength))\" stroke-width=\"0.5\"/>\n"
        }

        for line in scale.lines {
            svg += gridLine(x: line.x, from: metrics.gridTop, to: height, opacity: line.strength, width: line.width, paint: paint)
        }
        for label in scale.labels {
            svg += gridLabel(label.text, x: label.x, y: metrics.headerTop + metrics.headerHeight * label.y,
                             size: label.major ? 11 : label.size, opacity: label.major ? 1 : 0.35,
                             anchor: label.centered ? "middle" : "start", paint: paint)
        }

        return svg
    }

    private static func gridLine(x: CGFloat, from top: CGFloat, to height: CGFloat,
                                  opacity: Double, width: CGFloat, paint: GridPaint = .classic) -> String {
        "<line x1=\"\(fmt(x))\" y1=\"\(fmt(top))\" x2=\"\(fmt(x))\" y2=\"\(fmt(height))\" " +
        "stroke=\"\(rgb(paint.line))\" stroke-opacity=\"\(fmt(CGFloat(opacity * paint.strength)))\" stroke-width=\"\(fmt(width))\"/>\n"
    }

    /// `dominant-baseline="middle"` mirrors `Canvas.draw(_:at:anchor:)`,
    /// which centers the text vertically on the anchor point regardless
    /// of which horizontal `anchor` case (`.leading`/`.center`) is used.
    private static func gridLabel(_ text: String, x: CGFloat, y: CGFloat, size: CGFloat,
                                   opacity: Double, anchor: String = "start", paint: GridPaint = .classic) -> String {
        "<text x=\"\(fmt(x))\" y=\"\(fmt(y))\" text-anchor=\"\(anchor)\" dominant-baseline=\"middle\" " +
        "font-family=\"\(fontFamily)\" font-size=\"\(fmt(size))\" fill=\"\(rgb(paint.text))\" " +
        "fill-opacity=\"\(fmt(CGFloat(paint.textOpacity(opacity))))\">\(escape(text))</text>\n"
    }

    // MARK: - Baseline

    /// The SVG counterpart of `BaselineLayer`, from the same marks.
    private static func baselineSVG(_ marks: [BaselineMark]) -> String {
        var svg = ""
        for mark in marks {
            let r = mark.rect
            switch mark.shape {
            case .bar:
                let stroke = mark.isLate
                    ? " stroke=\"\(rgb(BaselineMark.lateStroke))\" stroke-width=\"1\""
                    : ""
                svg += "<rect x=\"\(fmt(r.minX))\" y=\"\(fmt(r.minY))\" width=\"\(fmt(r.width))\" " +
                       "height=\"\(fmt(r.height))\" rx=\"\(fmt(r.height / 2))\" " +
                       "fill=\"\(rgb(BaselineMark.fill))\" fill-opacity=\"0.75\"\(stroke)/>\n"
            case .diamond:
                let color = mark.isLate ? BaselineMark.lateStroke : BaselineMark.fill
                let points = [(r.midX, r.minY), (r.maxX, r.midY), (r.midX, r.maxY), (r.minX, r.midY)]
                    .map { "\(fmt($0.0)),\(fmt($0.1))" }.joined(separator: " ")
                svg += "<polygon points=\"\(points)\" fill=\"none\" stroke=\"\(rgb(color))\" stroke-width=\"1.5\"/>\n"
            }
        }
        return svg
    }

    /// The SVG counterpart of `DeadlineLayer`, from the same marks.
    private static func deadlineSVG(_ marks: [DeadlineMark], theme: ChartTheme) -> String {
        func line(_ ends: (from: CGPoint, to: CGPoint), _ color: String, _ width: CGFloat, dash: String = "") -> String {
            "<line x1=\"\(fmt(ends.from.x))\" y1=\"\(fmt(ends.from.y))\" x2=\"\(fmt(ends.to.x))\" y2=\"\(fmt(ends.to.y))\" "
                + "stroke=\"\(color)\" stroke-width=\"\(fmt(width))\"\(dash)/>\n"
        }
        let halo = rgb(DeadlineMark.haloColor(theme: theme)), width = DeadlineMark.lineWidth
        let dash = " stroke-dasharray=\"\(DeadlineMark.dash.map { fmt($0) }.joined(separator: " "))\""
        var svg = ""
        for mark in marks {
            let ink = rgb(DeadlineMark.color(isMissed: mark.isMissed, theme: theme))
            let points = pointList(mark.triangle)
            let wide = width + 2 * DeadlineMark.halo
            if let overrun = mark.overrun { svg += line(overrun, halo, wide) }
            svg += line(mark.stem, halo, wide)
            svg += "<polygon points=\"\(points)\" fill=\"\(halo)\" stroke=\"\(halo)\" stroke-width=\"\(fmt(1 + 2 * DeadlineMark.halo))\"/>\n"
            if let overrun = mark.overrun { svg += line(overrun, ink, width, dash: dash) }
            svg += line(mark.stem, ink, width)
            svg += "<polygon points=\"\(points)\" fill=\"\(mark.isMissed ? ink : halo)\" stroke=\"\(ink)\" stroke-width=\"1\"/>\n"
        }
        return svg
    }

    // MARK: - Timeline

    /// The SVG counterpart of `TimelineLayer`, drawn from the same
    /// `TimelineLayout` so a pasted or printed band's bars and labels land
    /// exactly where the on-screen ones did. Empty markup when the chart
    /// isn't showing the timeline.
    private static func timelineSVG(chart: ChartModel, metrics: ChartMetrics, cropRect: CGRect) -> String {
        guard chart.showsTimeline, metrics.timelineHeight > 0 else { return "" }
        let layout = TimelineLayout(chart: chart, axis: metrics.axis,
                                    visibleSpan: cropRect.minX...max(cropRect.minX, cropRect.maxX))
        let criticalPath = chart.showsCriticalPath ? chart.criticalPathAnalysis() : nil
        let width = metrics.contentWidth
        var svg = ""

        svg += "<rect x=\"0\" y=\"0\" width=\"\(fmt(width))\" height=\"\(fmt(layout.height))\" " +
               "fill=\"\(rgb(gridGray))\" fill-opacity=\"0.05\"/>\n"
        svg += "<line x1=\"0\" y1=\"\(fmt(layout.height))\" x2=\"\(fmt(width))\" y2=\"\(fmt(layout.height))\" " +
               "stroke=\"\(rgb(gridGray))\" stroke-opacity=\"0.35\" stroke-width=\"1\"/>\n"

        // Text on the band itself, in the theme's page colours where it has them.
        let ink = chart.theme.pageInk ?? ItemColor(red: 0, green: 0, blue: 0, opacity: 1)
        let subtleInk = chart.theme.secondaryText ?? gridGray
        svg += timelineText(layout.title, x: layout.titleX, y: layout.titleY,
                            size: TimelineLayout.titleFontSize, weight: 600, color: subtleInk, opacity: secondaryTextOpacity)
        let spanX = layout.titleX
            + TimelineLayout.textWidth(layout.title, size: TimelineLayout.titleFontSize, weight: .semibold) + 10
        svg += timelineText(layout.span, x: spanX, y: layout.titleY, size: TimelineLayout.titleFontSize,
                            weight: 400, color: subtleInk, opacity: secondaryTextOpacity)

        let backdrop = layout.backdrop
        svg += "<rect x=\"\(fmt(backdrop.minX))\" y=\"\(fmt(backdrop.minY))\" " +
               "width=\"\(fmt(backdrop.width))\" height=\"\(fmt(backdrop.height))\" rx=\"6\" " +
               "fill=\"\(rgb(gridGray))\" fill-opacity=\"0.12\" " +
               "stroke=\"\(rgb(gridGray))\" stroke-opacity=\"0.3\" stroke-width=\"0.75\"/>\n"
        if layout.isEmpty {
            svg += gridLabel(TimelineLayout.emptyMessage, x: layout.titleX + 4, y: backdrop.midY,
                             size: TimelineLayout.nameFontSize, opacity: tertiaryTextOpacity)
        }

        let halo = CriticalPathAnalysis.haloWidth
        let critical = CriticalPathAnalysis.highlightColor
        let black = ItemColor(red: 0, green: 0, blue: 0, opacity: 1)
        let white = ItemColor(red: 1, green: 1, blue: 1, opacity: 1)
        for bar in layout.bars {
            let rect = bar.rect
            if criticalPath?.isCritical(bar.id) ?? false {
                let outer = rect.insetBy(dx: -halo, dy: -halo)
                svg += "<rect x=\"\(fmt(outer.minX))\" y=\"\(fmt(outer.minY))\" " +
                       "width=\"\(fmt(outer.width))\" height=\"\(fmt(outer.height))\" rx=\"\(fmt(4 + halo))\" " +
                       "fill=\"none\" stroke=\"\(rgb(critical))\" stroke-width=\"\(fmt(halo))\"/>\n"
            }
            svg += "<rect x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.minY))\" " +
                   "width=\"\(fmt(rect.width))\" height=\"\(fmt(rect.height))\" rx=\"4\" " +
                   "fill=\"\(rgb(bar.color))\" fill-opacity=\"\(fmt(CGFloat(bar.color.opacity)))\"/>\n"
            let labelColor = bar.labelInside ? (TimelineLayout.prefersLightLabel(on: bar.color) ? white : black) : ink
            svg += timelineText(bar.name, x: bar.labelX, y: bar.nameY, size: TimelineLayout.nameFontSize,
                                weight: 600, color: labelColor, opacity: 1)
            svg += timelineText(bar.dates, x: bar.labelX, y: bar.dateY, size: TimelineLayout.dateFontSize,
                                weight: 400, color: labelColor, opacity: 0.8)
        }

        for milestone in layout.milestones {
            if criticalPath?.isCritical(milestone.id) ?? false {
                svg += diamondSVG(center: milestone.center, size: TimelineLayout.diamondSize + halo * 3,
                                  attributes: "fill=\"none\" stroke=\"\(rgb(critical))\" stroke-width=\"\(fmt(halo))\"")
            }
            svg += diamondSVG(center: milestone.center, size: TimelineLayout.diamondSize,
                              attributes: "fill=\"\(rgb(milestone.color))\" fill-opacity=\"\(fmt(CGFloat(milestone.color.opacity)))\"")
            svg += timelineText(milestone.name, x: milestone.labelX, y: milestone.nameY,
                                size: TimelineLayout.nameFontSize, weight: 600, color: ink, opacity: 1)
            svg += timelineText(milestone.date, x: milestone.labelX, y: milestone.dateY,
                                size: TimelineLayout.dateFontSize, weight: 400, color: subtleInk, opacity: secondaryTextOpacity)
        }
        return svg
    }

    private static func timelineText(_ text: String, x: CGFloat, y: CGFloat, size: CGFloat, weight: Int,
                                     color: ItemColor, opacity: Double) -> String {
        "<text x=\"\(fmt(x))\" y=\"\(fmt(y))\" text-anchor=\"start\" dominant-baseline=\"middle\" " +
        "font-family=\"\(fontFamily)\" font-size=\"\(fmt(size))\" font-weight=\"\(weight)\" " +
        "fill=\"\(rgb(color))\" fill-opacity=\"\(fmt(CGFloat(opacity)))\">\(escape(text))</text>\n"
    }

    private static func diamondSVG(center: CGPoint, size: CGFloat, attributes: String) -> String {
        let half = size / 2
        let points = [(center.x, center.y - half), (center.x + half, center.y),
                      (center.x, center.y + half), (center.x - half, center.y)]
            .map { "\(fmt($0.0)),\(fmt($0.1))" }.joined(separator: " ")
        return "<polygon points=\"\(points)\" \(attributes)/>\n"
    }

    // MARK: - Resource utilisation graph

    /// System orange and red, matching `ResourceGraphLayer`'s
    /// `capacityColor`/`overAllocationColor`.
    static let capacityOrange = ItemColor(red: 1, green: 149.0 / 255, blue: 0, opacity: 1)
    static let overAllocationRed = ItemColor(red: 1, green: 59.0 / 255, blue: 48.0 / 255, opacity: 1)

    /// Opacities standing in for the `.secondary`/`.tertiary` hierarchical
    /// text styles the on-screen graph uses, which have no SVG equivalent.
    static let secondaryTextOpacity = 0.9
    static let tertiaryTextOpacity = 0.6

    /// The SVG counterpart of `ResourceGraphLayer` — the stacked bars,
    /// axis, capacity line, and title strip of the resource utilisation
    /// band. Empty markup when the chart isn't showing the graph.
    ///
    /// Both renderers take their positions from the same
    /// `ResourceGraphGeometry` and their numbers from the same
    /// `ResourceUtilization`, so only the drawing calls differ here —
    /// the reason a printed or pasted chart's bars land exactly where
    /// the on-screen ones did.
    private static func resourceGraphSVG(chart: ChartModel, metrics: ChartMetrics, cropRect: CGRect) -> String {
        let paint = GridPaint(graphOf: chart.theme)
        guard let utilization = chart.resourceUtilization(for: metrics),
              let geometry = ResourceGraphGeometry(metrics: metrics, utilization: utilization,
                                                   visibleSpan: cropRect.minX...max(cropRect.minX, cropRect.maxX))
        else { return "" }
        let labelSize = ResourceGraphGeometry.labelFontSize
        var svg = ""

        svg += "<rect x=\"\(fmt(geometry.band.minX))\" y=\"\(fmt(geometry.band.minY))\" " +
               "width=\"\(fmt(geometry.band.width))\" height=\"\(fmt(geometry.band.height))\" " +
               "fill=\"\(rgb(paint.line))\" fill-opacity=\"0.05\"/>\n"
        svg += "<line x1=\"\(fmt(geometry.band.minX))\" y1=\"\(fmt(geometry.band.minY))\" " +
               "x2=\"\(fmt(geometry.band.maxX))\" y2=\"\(fmt(geometry.band.minY))\" " +
               "stroke=\"\(rgb(paint.line))\" stroke-opacity=\"\(fmt(CGFloat(0.35 * paint.strength)))\" stroke-width=\"1\"/>\n"

        svg += resourceGraphTitleSVG(geometry: geometry, utilization: utilization, paint: paint)

        guard !utilization.isEmpty else {
            return svg + gridLabel("No resources allocated", x: geometry.titleX, y: geometry.plot.midY,
                                    size: labelSize, opacity: tertiaryTextOpacity, paint: paint)
        }

        // Gridlines and baseline, under the bars.
        for value in geometry.gridValues {
            let y = geometry.y(for: value)
            svg += "<line x1=\"\(fmt(geometry.plot.minX))\" y1=\"\(fmt(y))\" " +
                   "x2=\"\(fmt(geometry.plot.maxX))\" y2=\"\(fmt(y))\" " +
                   "stroke=\"\(rgb(paint.line))\" stroke-opacity=\"\(fmt(CGFloat(0.18 * paint.strength)))\" stroke-width=\"0.5\"/>\n"
        }
        svg += "<line x1=\"\(fmt(geometry.plot.minX))\" y1=\"\(fmt(geometry.plot.maxY))\" " +
               "x2=\"\(fmt(geometry.plot.maxX))\" y2=\"\(fmt(geometry.plot.maxY))\" " +
               "stroke=\"\(rgb(paint.line))\" stroke-opacity=\"\(fmt(CGFloat(0.4 * paint.strength)))\" stroke-width=\"0.75\"/>\n"

        // Stacked bars, each double-booked resource's own band hatched
        // red over the part of its demand it can't supply.
        // A folded weekend has no column to stand in.
        for day in utilization.days where !day.segments.isEmpty && !metrics.axis.isHidden(day.day) {
            var running: Double = 0
            for segment in day.segments {
                let top = running + segment.demand
                let rect = geometry.segmentRect(day: day.day, from: running, to: top, metrics: metrics)
                svg += "<rect x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.minY))\" " +
                       "width=\"\(fmt(rect.width))\" height=\"\(fmt(rect.height))\" " +
                       "fill=\"\(rgb(segment.color))\" fill-opacity=\"\(fmt(CGFloat(0.85 * segment.color.opacity)))\"/>\n"
                if segment.isOverallocated {
                    let excess = geometry.segmentRect(day: day.day, from: top - segment.excess, to: top,
                                                      metrics: metrics)
                    for line in ResourceGraphGeometry.hatchLines(in: excess) {
                        svg += "<line x1=\"\(fmt(line.start.x))\" y1=\"\(fmt(line.start.y))\" " +
                               "x2=\"\(fmt(line.end.x))\" y2=\"\(fmt(line.end.y))\" " +
                               "stroke=\"\(rgb(overAllocationRed))\" stroke-opacity=\"0.9\" stroke-width=\"1\"/>\n"
                    }
                    svg += "<rect x=\"\(fmt(excess.minX))\" y=\"\(fmt(excess.minY))\" " +
                           "width=\"\(fmt(excess.width))\" height=\"\(fmt(excess.height))\" fill=\"none\" " +
                           "stroke=\"\(rgb(overAllocationRed))\" stroke-opacity=\"0.9\" stroke-width=\"0.75\"/>\n"
                }
                running = top
            }
        }

        svg += resourceGraphCapacitySVG(geometry: geometry, utilization: utilization, metrics: metrics)

        // Axis labels last, on their backdrop panels, so a bar starting
        // at day zero can't bury them.
        for value in geometry.gridValues {
            let text = utilization.unit.label(for: value)
            let backdrop = geometry.axisLabelBackdrop(for: text, value: value)
            svg += "<rect x=\"\(fmt(backdrop.minX))\" y=\"\(fmt(backdrop.minY))\" " +
                   "width=\"\(fmt(backdrop.width))\" height=\"\(fmt(backdrop.height))\" rx=\"2\" " +
                   "fill=\"\(pageFill(chart.theme))\" fill-opacity=\"0.75\"/>\n"
            svg += gridLabel(text, x: backdrop.minX + ResourceGraphGeometry.axisLabelPadding,
                              y: backdrop.midY, size: labelSize, opacity: secondaryTextOpacity, paint: paint)
        }
        return svg
    }

    /// The band's title, peak readout, and per-resource legend chips —
    /// laid out left to right by the same running-x rule, and truncated
    /// against the same page edge, as `ResourceGraphLayer.drawTitleStrip`.
    private static func resourceGraphTitleSVG(geometry: ResourceGraphGeometry,
                                              utilization: ResourceUtilization, paint: GridPaint) -> String {
        let labelSize = ResourceGraphGeometry.labelFontSize
        let baseline = geometry.band.minY + ResourceGraphGeometry.titleHeight / 2
        var svg = ""
        var x = geometry.titleX

        let title = "Resource Utilisation (\(utilization.unit.axisTitle))"
        svg += "<text x=\"\(fmt(x))\" y=\"\(fmt(baseline))\" text-anchor=\"start\" dominant-baseline=\"middle\" " +
               "font-family=\"\(fontFamily)\" font-size=\"\(fmt(labelSize))\" font-weight=\"600\" " +
               "fill=\"\(rgb(paint.text))\" fill-opacity=\"\(fmt(CGFloat(secondaryTextOpacity)))\">" +
               "\(escape(title))</text>\n"
        x += ResourceGraphGeometry.textWidth(title, size: labelSize, weight: .semibold) + 10

        if !utilization.isEmpty {
            let peak = utilization.peakSummary
            if utilization.hasOverAllocation {
                svg += "<text x=\"\(fmt(x))\" y=\"\(fmt(baseline))\" text-anchor=\"start\" " +
                       "dominant-baseline=\"middle\" font-family=\"\(fontFamily)\" " +
                       "font-size=\"\(fmt(labelSize))\" fill=\"\(rgb(overAllocationRed))\">" +
                       "\(escape(peak))</text>\n"
            } else {
                svg += gridLabel(peak, x: x, y: baseline, size: labelSize, opacity: secondaryTextOpacity, paint: paint)
            }
            x += ResourceGraphGeometry.textWidth(peak, size: labelSize) + 12
        }

        let chipSize: CGFloat = 6
        for entry in utilization.legend {
            let width = chipSize + 3 + ResourceGraphGeometry.textWidth(entry.name, size: labelSize)
            guard x + width <= geometry.titleTrailingLimit else { break }
            svg += "<rect x=\"\(fmt(x))\" y=\"\(fmt(baseline - chipSize / 2))\" " +
                   "width=\"\(fmt(chipSize))\" height=\"\(fmt(chipSize))\" rx=\"1.5\" " +
                   "fill=\"\(rgb(entry.color))\" fill-opacity=\"\(fmt(CGFloat(entry.color.opacity)))\"/>\n"
            svg += gridLabel(entry.name, x: x + chipSize + 3, y: baseline,
                              size: labelSize, opacity: secondaryTextOpacity, paint: paint)
            x += width + 9
        }
        return svg
    }

    /// The dashed capacity step line, built as one polyline over the same
    /// day-by-day walk `ResourceGraphLayer.drawCapacityLine` makes.
    private static func resourceGraphCapacitySVG(geometry: ResourceGraphGeometry,
                                                 utilization: ResourceUtilization,
                                                 metrics: ChartMetrics) -> String {
        guard utilization.peakCapacity > 0 else { return "" }
        var points: [String] = []
        for day in utilization.days {
            let y = geometry.y(for: day.capacity)
            let startX = metrics.xForDay(Double(day.day))
            points.append("\(fmt(startX)),\(fmt(y))")
            points.append("\(fmt(metrics.xForDay(Double(day.day + 1)))),\(fmt(y))")
        }
        guard !points.isEmpty else { return "" }
        return "<polyline points=\"\(points.joined(separator: " "))\" fill=\"none\" " +
               "stroke=\"\(rgb(capacityOrange))\" stroke-opacity=\"0.8\" stroke-width=\"1\" " +
               "stroke-dasharray=\"3,2\"/>\n"
    }

    // MARK: - Bounding box helpers

    static func rotatedBounds(of rect: CGRect, degrees: Double) -> CGRect {
        guard degrees != 0 else { return rect }
        let radians = degrees * .pi / 180
        let cosR = CGFloat(cos(radians))
        let sinR = CGFloat(sin(radians))
        let center = CGPoint(x: rect.midX, y: rect.midY)
        let corners = [CGPoint(x: rect.minX, y: rect.minY), CGPoint(x: rect.maxX, y: rect.minY),
                       CGPoint(x: rect.minX, y: rect.maxY), CGPoint(x: rect.maxX, y: rect.maxY)]
        let rotated = corners.map { corner -> CGPoint in
            let dx = corner.x - center.x
            let dy = corner.y - center.y
            return CGPoint(x: center.x + dx * cosR - dy * sinR, y: center.y + dx * sinR + dy * cosR)
        }
        let xs = rotated.map(\.x)
        let ys = rotated.map(\.y)
        return CGRect(x: xs.min()!, y: ys.min()!, width: xs.max()! - xs.min()!, height: ys.max()! - ys.min()!)
    }

    /// Where `item`'s label sits outside its shape, if it does: from
    /// `LabelPlacement` for a schedule item or time bar, and the fixed
    /// side-label spot for a separator. What the crops hold.
    static func labelRect(for item: GanttItem, rect: CGRect, chart: ChartModel, metrics: ChartMetrics) -> CGRect? {
        if item.kind.hasLabelPlacement {
            return LabelPlacement(item: item, rect: rect, chart: chart, topLimit: metrics.gridTop, leftLimit: metrics.labelLeftLimit,
                                  deadlineX: DeadlineMark.x(for: item, chart: chart, metrics: metrics),
                                  seriesEndX: metrics.seriesEndX(of: item, in: chart))?.rect
        }
        if item.kind == .timeBar { return metrics.timeBarLabels[item.id] }
        return sideLabelRect(for: item, rect: rect)
    }

    /// Matches the side-label placement in `ItemNodeView.sideLabel`, used
    /// so exported milestones/time bars/separators/summary bars leave room
    /// for their name label instead of clipping it out of the canvas.
    static func sideLabelRect(for item: GanttItem, rect: CGRect) -> CGRect? {
        let width: CGFloat = 160
        let height: CGFloat = 14
        switch item.kind {
        case .milestone:
            return CGRect(x: rect.midX - width / 2, y: rect.minY - 12 - height / 2, width: width, height: height)
        case .separator:
            return CGRect(x: 8, y: rect.minY - 10 - height / 2, width: width, height: height)
        case .summary:
            return CGRect(x: rect.midX - width / 2, y: rect.minY - 12 - height / 2, width: width, height: height)
        case .task, .timeBar, .text, .callout, .textBox, .arrow, .box:
            return nil
        }
    }

    // MARK: - Per-kind rendering

    /// `chart` is passed through purely so a task's allocated resources
    /// can be resolved for its badges — the one per-kind rendering that
    /// needs to see anything beyond the item itself. `isCritical` is
    /// only ever true for a task or milestone.
    private static func element(for item: GanttItem, rect: CGRect, chart: ChartModel, isCritical: Bool,
                                topLimit: CGFloat, leftLimit: CGFloat, deadlineX: CGFloat?, timeBarLabel: CGRect?,
                                later: [(item: GanttItem, rect: CGRect)] = []) -> String {
        let chips = MarkerChipLayout(markers: chart.showsMarkers ? chart.appliedMarkers(for: item) : [],
                                     kind: item.kind, barSize: rect.size)
        let theme = chart.theme
        // The rest of a series, as bare shapes: the first carries the name.
        let rest = later.enumerated().map { index, occurrence in
            occurrence.item.kind == .task
                ? taskElement(occurrence.item, rect: occurrence.rect, theme: theme, resources: [],
                              chips: MarkerChipLayout(markers: [], kind: .task, barSize: occurrence.rect.size), label: nil, piece: index + 1)
                : milestoneElement(occurrence.item, rect: occurrence.rect, theme: theme, label: nil)
        }.joined()
        let seriesEndX = later.last?.rect.maxX
        let shape = switch item.kind {
        case .task: taskElement(chart.firstOccurrence(of: item), rect: rect, theme: theme, resources: chart.assignedResources(for: item), chips: chips,
                                label: LabelPlacement(item: item, rect: rect, chart: chart, topLimit: topLimit, leftLimit: leftLimit, deadlineX: deadlineX, seriesEndX: seriesEndX))
        case .milestone: milestoneElement(item, rect: rect, theme: theme, label: LabelPlacement(item: item, rect: rect, chart: chart, topLimit: topLimit, leftLimit: leftLimit, deadlineX: deadlineX, seriesEndX: seriesEndX))
        case .timeBar: timeBarElement(item, rect: rect, theme: theme, label: timeBarLabel)
        case .text: textElement(item, rect: rect, theme: theme)
        case .separator: separatorElement(item, rect: rect, theme: theme)
        case .callout: calloutElement(item, rect: rect, theme: theme)
        case .textBox: textBoxElement(item, rect: rect, theme: theme)
        case .summary: summaryElement(item, rect: rect, theme: theme, label: LabelPlacement(item: item, rect: rect, chart: chart, topLimit: topLimit, leftLimit: leftLimit, deadlineX: deadlineX))
        case .arrow: arrowElement(item, rect: rect, theme: theme)
        case .box: boxElement(item, rect: rect)
        }
        let marked = shape + markerChips(chips, in: rect)
        return isCritical ? rest + criticalHalo(for: item, rect: rect, theme: theme) + marked : rest + marked
    }

    // MARK: - Markers

    /// Mirrors `MarkerChipStrip`: each chip from the same `MarkerChipLayout`,
    /// so an exported or printed chart's chips land where the canvas's did.
    private static func markerChips(_ layout: MarkerChipLayout, in rect: CGRect) -> String {
        guard !layout.isEmpty else { return "" }
        let slots = layout.slotRects(in: rect)
        var svg = ""
        for (marker, chip) in zip(layout.shown, slots) {
            svg += markerChip(marker, in: chip)
        }
        if layout.overflow > 0, let chip = slots.last {
            let radius = MarkerChipStyle.cornerRadius(for: chip.width)
            svg += "<rect x=\"\(fmt(chip.minX))\" y=\"\(fmt(chip.minY))\" width=\"\(fmt(chip.width))\" height=\"\(fmt(chip.height))\" " +
                "rx=\"\(fmt(radius))\" fill=\"rgb(255,255,255)\" fill-opacity=\"0.9\"/>\n"
            let fontSize = chip.height * 0.55
            svg += "<text x=\"\(fmt(chip.midX))\" y=\"\(fmt(chip.midY + fontSize * 0.36))\" text-anchor=\"middle\" " +
                "font-family=\"\(fontFamily)\" font-size=\"\(fmt(fontSize))\" font-weight=\"600\" fill=\"rgb(90,90,90)\">" +
                "\(escape(layout.overflowLabel))</text>\n"
        }
        return svg
    }

    /// One chip, as `MarkerChip` draws it.
    private static func markerChip(_ marker: AppliedMarker, in chip: CGRect) -> String {
        let style = MarkerChipStyle(marker)
        let color = marker.definition.color
        let radius = MarkerChipStyle.cornerRadius(for: chip.width)
        func rounded(_ fill: String, opacity: Double) -> String {
            "<rect x=\"\(fmt(chip.minX))\" y=\"\(fmt(chip.minY))\" width=\"\(fmt(chip.width))\" height=\"\(fmt(chip.height))\" " +
            "rx=\"\(fmt(radius))\" fill=\"\(fill)\" fill-opacity=\"\(fmt(opacity))\"/>\n"
        }
        var svg = rounded("rgb(255,255,255)", opacity: 1) + rounded(rgb(color), opacity: style.fillOpacity)
        svg += "<rect x=\"\(fmt(chip.minX + 0.25))\" y=\"\(fmt(chip.minY + 0.25))\" width=\"\(fmt(chip.width - 0.5))\" " +
            "height=\"\(fmt(chip.height - 0.5))\" rx=\"\(fmt(radius))\" fill=\"none\" stroke=\"\(rgb(color))\" stroke-width=\"0.5\"/>\n"
        svg += markerGlyph(marker.definition.glyph, in: MarkerChipStyle.glyphRect(in: chip),
                           ink: style.glyphIsWhite ? "rgb(255,255,255)" : rgb(color))
        if marker.value.setBy == .assistant {
            let points = MarkerChipStyle.sparklePoints(for: chip).map { "\(fmt($0.x)),\(fmt($0.y))" }.joined(separator: " ")
            svg += "<polygon points=\"\(points)\" fill=\"rgb(255,196,0)\" stroke=\"rgb(255,255,255)\" stroke-width=\"0.5\"/>\n"
        }
        return svg
    }

    /// A glyph from `MarkerGlyphGeometry`, scaled into `rect`.
    private static func markerGlyph(_ glyph: MarkerGlyph, in rect: CGRect, ink: String) -> String {
        let scale = rect.width / MarkerGlyphGeometry.box
        func point(_ p: CGPoint) -> String { "\(fmt(rect.minX + p.x * scale)),\(fmt(rect.minY + p.y * scale))" }
        let strokeWidth = fmt(MarkerGlyphGeometry.strokeWidth * scale)
        var svg = ""
        for part in MarkerGlyphGeometry.parts(for: glyph) {
            switch part {
            case .polygon(let points):
                svg += "<polygon points=\"\(points.map(point).joined(separator: " "))\" fill=\"\(ink)\"/>\n"
            case .polyline(let points):
                svg += "<polyline points=\"\(points.map(point).joined(separator: " "))\" fill=\"none\" stroke=\"\(ink)\" " +
                    "stroke-width=\"\(strokeWidth)\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n"
            case .circle(let center, let radius, let filled):
                let c = CGPoint(x: rect.minX + center.x * scale, y: rect.minY + center.y * scale)
                svg += "<circle cx=\"\(fmt(c.x))\" cy=\"\(fmt(c.y))\" r=\"\(fmt(radius * scale))\" " +
                    (filled ? "fill=\"\(ink)\"/>\n" : "fill=\"none\" stroke=\"\(ink)\" stroke-width=\"\(strokeWidth)\"/>\n")
            }
        }
        return svg
    }

    /// Mirrors `MarkerLegendLayer`.
    private static func markerLegendSVG(chart: ChartModel, metrics: ChartMetrics, cropRect: CGRect) -> String {
        guard let legend = MarkerLegendLayout(chart: chart, metrics: metrics,
                                              visibleSpan: cropRect.minX...max(cropRect.minX, cropRect.maxX)) else { return "" }
        var svg = "<rect x=\"\(fmt(legend.band.minX))\" y=\"\(fmt(legend.band.minY))\" width=\"\(fmt(legend.band.width))\" " +
            "height=\"\(fmt(legend.band.height))\" fill=\"\(pageFill(chart.theme))\"/>\n"
        svg += "<line x1=\"\(fmt(legend.band.minX))\" y1=\"\(fmt(legend.band.minY))\" x2=\"\(fmt(legend.band.maxX))\" " +
            "y2=\"\(fmt(legend.band.minY))\" stroke=\"rgb(128,128,128)\" stroke-opacity=\"0.35\" stroke-width=\"1\"/>\n"
        let size = MarkerLegendLayout.fontSize
        let ink = chart.theme.pageInk.map(rgb) ?? "rgb(60,60,60)"
        svg += "<text x=\"\(fmt(legend.titleOrigin.x))\" y=\"\(fmt(legend.titleOrigin.y + size * 0.36))\" " +
            "font-family=\"\(fontFamily)\" font-size=\"\(fmt(size))\" font-weight=\"600\" fill=\"\(ink)\">\(escape(legend.title))</text>\n"
        if let ruleTitle = legend.ruleTitle {
            svg += "<text x=\"\(fmt(ruleTitle.origin.x))\" y=\"\(fmt(ruleTitle.origin.y + size * 0.36))\" " +
                "font-family=\"\(fontFamily)\" font-size=\"\(fmt(size))\" font-weight=\"600\" fill=\"\(ink)\">\(escape(ruleTitle.text))</text>\n"
        }
        for entry in legend.ruleEntries {
            let r = entry.swatch
            svg += "<rect x=\"\(fmt(r.minX))\" y=\"\(fmt(r.minY))\" width=\"\(fmt(r.width))\" height=\"\(fmt(r.height))\" rx=\"3\" " +
                "fill=\"\(rgb(entry.color))\" stroke=\"\(rgb(entry.color.boxBorder))\" stroke-width=\"0.5\"/>\n"
            svg += "<text x=\"\(fmt(entry.textOrigin.x))\" y=\"\(fmt(entry.textOrigin.y + size * 0.36))\" " +
                "font-family=\"\(fontFamily)\" font-size=\"\(fmt(size))\" fill=\"\(ink)\">\(escape(entry.label))</text>\n"
        }
        for line in legend.lines {
            svg += markerChip(line.marker, in: line.chip)
            svg += "<text x=\"\(fmt(line.textOrigin.x))\" y=\"\(fmt(line.textOrigin.y + size * 0.36))\" " +
                "font-family=\"\(fontFamily)\" font-size=\"\(fmt(size))\" fill=\"\(ink)\">\(escape(line.text))</text>\n"
        }
        return svg
    }

    /// Mirrors the halo `ItemNodeView` draws behind a critical task or
    /// milestone: drawn first, so the item's own fill covers all but a
    /// `CriticalPathAnalysis.haloWidth` ring around its outside.
    private static func criticalHalo(for item: GanttItem, rect: CGRect, theme: ChartTheme) -> String {
        let width = CriticalPathAnalysis.haloWidth
        let red = rgb(CriticalPathAnalysis.highlightColor)
        switch item.kind {
        case .task:
            let halo = rect.insetBy(dx: -width, dy: -width)
            let radius = theme.barCorners.radius(forHeight: rect.height)
            return "<rect x=\"\(fmt(halo.minX))\" y=\"\(fmt(halo.minY))\" width=\"\(fmt(halo.width))\" height=\"\(fmt(halo.height))\" " +
                   "rx=\"\(fmt(radius + width))\" ry=\"\(fmt(radius + width))\" fill=\"\(red)\"/>\n"
        case .milestone:
            let points = pointList(ThemeGeometry.milestone(theme.milestoneShape, in: rect))
            return "<polygon points=\"\(points)\" fill=\"none\" stroke=\"\(red)\" " +
                   "stroke-width=\"\(fmt(width * 2))\" stroke-linejoin=\"round\"/>\n"
        case .summary: // collapsed over critical work
            let points = pointList(ThemeGeometry.summary(theme.summaryStyle, in: rect))
            return "<polygon points=\"\(points)\" fill=\"none\" stroke=\"\(red)\" " +
                   "stroke-width=\"\(fmt(width * 2))\" stroke-linejoin=\"round\"/>\n"
        default:
            return ""
        }
    }

    private static func taskElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme, resources: [Resource], chips: MarkerChipLayout,
                                    label: LabelPlacement?, piece: Int = 0) -> String {
        // Which of a series this is, so no two share a gradient or clip.
        let pieceID = item.id.uuidString + (piece > 0 ? "-\(piece)" : "")
        let gradientID = "grad-\(pieceID)"
        var svg = "<defs>\(linearGradientDef(id: gradientID, color: item.color))</defs>\n"
        let radius = theme.barCorners.radius(forHeight: rect.height)
        let clipID = "bar-\(pieceID)"
        let bar = "x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.minY))\" width=\"\(fmt(rect.width))\" height=\"\(fmt(rect.height))\" " +
            "rx=\"\(fmt(radius))\" ry=\"\(fmt(radius))\""
        svg += "<rect \(bar) fill=\"url(#\(gradientID))\"/>\n"
        // Progress, as the canvas draws it for the theme: a dark strip
        // along the bottom of the done part, or the rest of the bar paled.
        let done = rect.width * CGFloat(min(100, max(0, item.percentComplete)) / 100)
        switch theme.progressStyle {
        case .darkenDone where done > 0:
            svg += "<defs><clipPath id=\"\(clipID)\"><rect \(bar)/></clipPath></defs>\n"
            svg += "<rect x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.maxY - 4))\" width=\"\(fmt(done))\" height=\"4\" " +
                "fill=\"black\" fill-opacity=\"0.35\" clip-path=\"url(#\(clipID))\"/>\n"
        case .lightenRemaining where done < rect.width:
            svg += "<defs><clipPath id=\"\(clipID)\"><rect \(bar)/></clipPath></defs>\n"
            svg += "<rect x=\"\(fmt(rect.minX + done))\" y=\"\(fmt(rect.minY))\" width=\"\(fmt(rect.width - done))\" " +
                "height=\"\(fmt(rect.height))\" fill=\"white\" fill-opacity=\"0.5\" clip-path=\"url(#\(clipID))\"/>\n"
        default:
            break
        }
        // The badges claim the bar's trailing end, so the label's
        // available width shrinks by exactly the same strip the canvas
        // pads its own label away from.
        let layout = ResourceBadgeLayout(resources: resources, barSize: rect.size)
        if let label, label.spot == .inside {
            // Marker chips claim the leading end the same way. A label that
            // still doesn't fit at 40% of its size ends in "…", as on screen.
            let room = max(0, rect.width - 16 - layout.stripWidth - chips.stripWidth)
            let style = shrunk(label.style, for: label.text, maxWidth: room)
            let text = LabelPlacement.truncated(label.text, style: style, maxWidth: room)
            let labelRect = CGRect(x: rect.minX + chips.stripWidth, y: rect.minY,
                                   width: max(0, rect.width - chips.stripWidth), height: rect.height)
            func block(_ ink: ItemColor) -> String {
                var inked = style
                inked.color = ink
                return textBlock(lines: [text], rect: labelRect, style: inked,
                                 horizontal: .leading, vertical: .center, insetX: 8, insetY: 0)
            }
            let ink = item.barLabelInk(in: theme)
            if ink.isSplit, labelRect.minX + 8 < rect.minX + done {
                // The same label twice, each clipped to the shade it reads
                // on, as the canvas masks it.
                func half(_ name: String, x: CGFloat, width: CGFloat, _ ink: ItemColor) -> String {
                    let id = "label-\(name)-\(item.id.uuidString)"
                    return "<defs><clipPath id=\"\(id)\"><rect x=\"\(fmt(x))\" y=\"\(fmt(rect.minY))\" width=\"\(fmt(width))\" " +
                        "height=\"\(fmt(rect.height))\"/></clipPath></defs>\n<g clip-path=\"url(#\(id))\">\n\(block(ink))</g>\n"
                }
                svg += half("done", x: rect.minX, width: done, ink.done)
                svg += half("remaining", x: rect.minX + done, width: rect.width - done, ink.remaining)
            } else {
                // A split label starting past the done part is all on the pale one.
                svg += block(ink.isSplit ? ink.remaining : ink.start)
            }
        } else if let label {
            svg += outsideLabel(label)
        }
        svg += resourceBadges(layout, in: rect, barColor: item.color)
        return svg
    }

    /// Mirrors `ItemNodeView.resourceBadges`: a row of filled circles
    /// carrying each resource's initials, right-aligned inside the bar,
    /// with a "+N" counter in the last slot when more are allocated than
    /// fit. Both sides read their geometry from the same
    /// `ResourceBadgeLayout`, so an exported or printed chart's badges
    /// land where the on-screen ones did.
    private static func resourceBadges(_ layout: ResourceBadgeLayout, in rect: CGRect, barColor: ItemColor) -> String {
        guard !layout.isEmpty else { return "" }
        let diameter = layout.diameter
        let radius = diameter / 2
        let centerY = rect.midY
        let slots = layout.shown.count + (layout.overflow > 0 ? 1 : 0)
        // Laid out from the strip's leading edge rightward, so the last
        // slot ends `trailingInset` in from the bar's right edge.
        var x = rect.maxX - ResourceBadgeLayout.trailingInset
            - CGFloat(slots) * (diameter + ResourceBadgeLayout.spacing)
            + ResourceBadgeLayout.spacing
        var svg = ""

        func circle(fill: ItemColor, text: String, textColor: ItemColor, fontSizeFactor: CGFloat) -> String {
            let centerX = x + radius
            var markup = "<circle cx=\"\(fmt(centerX))\" cy=\"\(fmt(centerY))\" r=\"\(fmt(radius))\" " +
                "fill=\"\(rgb(fill))\" stroke=\"rgb(255,255,255)\" stroke-opacity=\"0.85\" stroke-width=\"\(fmt(diameter > 16 ? 1 : 0.5))\"/>\n"
            let fontSize = diameter * fontSizeFactor
            // `dominant-baseline` isn't reliable across SVG consumers,
            // so the baseline is nudged by hand the way `textBlock` does.
            markup += "<text x=\"\(fmt(centerX))\" y=\"\(fmt(centerY + fontSize * 0.36))\" text-anchor=\"middle\" " +
                "font-family=\"\(fontFamily)\" font-size=\"\(fmt(fontSize))\" font-weight=\"600\" " +
                "fill=\"\(rgb(textColor))\">\(escape(text))</text>\n"
            return markup
        }

        for resource in layout.shown {
            svg += circle(fill: resource.color, text: resource.initials, textColor: white, fontSizeFactor: 0.42)
            x += diameter + ResourceBadgeLayout.spacing
        }
        if layout.overflow > 0 {
            svg += circle(fill: white, text: layout.overflowLabel, textColor: barColor, fontSizeFactor: 0.4)
        }
        return svg
    }

    private static func milestoneElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme, label: LabelPlacement?) -> String {
        let points = pointList(ThemeGeometry.milestone(theme.milestoneShape, in: rect))
        var svg = "<polygon points=\"\(points)\" fill=\"\(rgb(item.color))\" fill-opacity=\"\(fmt(item.color.opacity))\"/>\n"
        if let label {
            svg += outsideLabel(label)
        }
        return svg
    }

    /// A schedule item's label outside its shape: above it, beside it, or
    /// before it, where `LabelPlacement` put it.
    private static func outsideLabel(_ label: LabelPlacement) -> String {
        guard let rect = label.rect else { return "" }
        let horizontal: HorizontalTextAlign = switch label.spot {
        case .above: .center
        case .before: .trailing
        default: .leading
        }
        return textBlock(lines: [label.text], rect: rect, style: label.style,
                         horizontal: horizontal, vertical: .center, insetX: 0, insetY: 0)
    }

    private static func timeBarElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme, label: CGRect?) -> String {
        var svg = "<rect x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.minY))\" width=\"\(fmt(rect.width))\" height=\"\(fmt(rect.height))\" " +
                  "rx=\"3\" ry=\"3\" fill=\"\(rgb(item.color))\" fill-opacity=\"\(fmt(item.color.opacity * 0.8))\"/>\n"
        if let label {
            svg += textBlock(lines: [item.name], rect: label, style: item.labelStyle(in: theme),
                              horizontal: label.minX < rect.minX ? .trailing : .leading, vertical: .center, insetX: 0, insetY: 0)
        }
        return svg
    }

    private static func textElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme) -> String {
        let text = textBlock(lines: [item.name], rect: rect, style: item.labelStyle(in: theme),
                              horizontal: .center, vertical: .center, insetX: 4, insetY: 0)
        guard item.rotation != 0 else { return text }
        return "<g transform=\"rotate(\(fmt(item.rotation)) \(fmt(rect.midX)) \(fmt(rect.midY)))\">\n\(text)</g>\n"
    }

    /// Matches `ArrowShape.path(in:)`: a shaft with a chevron head near
    /// the bottom of `rect`, with the name label above it — both rotated
    /// together as one unit, mirroring the canvas's rigid shaft+label
    /// rotation.
    private static func arrowElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme) -> String {
        let y = rect.maxY - 6
        let headLength = min(14, rect.width * 0.5)
        let headSpread: CGFloat = 8
        let path = "M\(fmt(rect.minX)) \(fmt(y)) L\(fmt(rect.maxX)) \(fmt(y)) " +
            "M\(fmt(rect.maxX - headLength)) \(fmt(y - headSpread / 2)) L\(fmt(rect.maxX)) \(fmt(y)) " +
            "L\(fmt(rect.maxX - headLength)) \(fmt(y + headSpread / 2))"
        var svg = "<path d=\"\(path)\" fill=\"none\" stroke=\"\(rgb(item.color))\" stroke-opacity=\"\(fmt(item.color.opacity))\" " +
            "stroke-width=\"\(fmt(item.lineWeight))\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n"
        let labelRect = CGRect(x: rect.minX, y: rect.minY, width: rect.width, height: max(0, y - rect.minY))
        svg += textBlock(lines: [item.name], rect: labelRect, style: item.labelStyle(in: theme),
                          horizontal: .center, vertical: .center, insetX: 0, insetY: 0)
        guard item.rotation != 0 else { return svg }
        return "<g transform=\"rotate(\(fmt(item.rotation)) \(fmt(rect.midX)) \(fmt(rect.midY)))\">\n\(svg)</g>\n"
    }

    private static func separatorElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme) -> String {
        var svg = "<rect x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.minY))\" width=\"\(fmt(rect.width))\" height=\"\(fmt(rect.height))\" " +
                  "rx=\"2\" ry=\"2\" fill=\"\(rgb(item.color))\" fill-opacity=\"\(fmt(item.color.opacity * 0.85))\"/>\n"
        if let labelRect = sideLabelRect(for: item, rect: rect) {
            svg += textBlock(lines: [item.name], rect: labelRect, style: item.labelStyle(in: theme),
                              horizontal: .leading, vertical: .center, insetX: 0, insetY: 0)
        }
        return svg
    }

    /// Matches `CalloutShape.path(in:)`: a rounded body with a small
    /// triangular tail hanging off its bottom-left.
    /// Mirrors `CalloutShape.path(in:)`: the body is the full `rect`
    /// (no longer shortened to make room for the tail, which is now a
    /// second, independent closed subpath that can point anywhere, not
    /// just straight down — see `GanttItem.resolvedCalloutTailTip`).
    private static func calloutPathData(_ rect: CGRect, tailTip: CGSize) -> String {
        let tailWidth: CGFloat = 10
        let r: CGFloat = 8
        let tailBaseX = rect.minX + GanttItem.calloutTailBaseInset
        let baseY = rect.maxY
        let tip = CGPoint(x: tailBaseX + tailTip.width, y: baseY + tailTip.height)
        let rounded = "M\(fmt(rect.minX + r)) \(fmt(rect.minY)) " +
            "H\(fmt(rect.maxX - r)) A\(fmt(r)) \(fmt(r)) 0 0 1 \(fmt(rect.maxX)) \(fmt(rect.minY + r)) " +
            "V\(fmt(rect.maxY - r)) A\(fmt(r)) \(fmt(r)) 0 0 1 \(fmt(rect.maxX - r)) \(fmt(rect.maxY)) " +
            "H\(fmt(rect.minX + r)) A\(fmt(r)) \(fmt(r)) 0 0 1 \(fmt(rect.minX)) \(fmt(rect.maxY - r)) " +
            "V\(fmt(rect.minY + r)) A\(fmt(r)) \(fmt(r)) 0 0 1 \(fmt(rect.minX + r)) \(fmt(rect.minY)) Z"
        let tail = "M\(fmt(tailBaseX - tailWidth / 2)) \(fmt(baseY)) " +
            "L\(fmt(tip.x)) \(fmt(tip.y)) " +
            "L\(fmt(tailBaseX + tailWidth / 2)) \(fmt(baseY)) Z"
        return rounded + " " + tail
    }

    private static func calloutElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme) -> String {
        let clipID = "clip-\(item.id.uuidString)"
        let path = calloutPathData(rect, tailTip: item.resolvedCalloutTailTip)
        var svg = "<defs><clipPath id=\"\(clipID)\"><path d=\"\(path)\"/></clipPath></defs>\n"
        svg += "<path d=\"\(path)\" fill=\"\(rgb(item.color))\" fill-opacity=\"\(fmt(item.color.opacity))\"/>\n"
        let style = item.labelStyle(in: theme)
        let textRect = CGRect(x: rect.minX + 8, y: rect.minY, width: rect.width - 16, height: rect.height - 8)
        svg += "<g clip-path=\"url(#\(clipID))\">\n"
        svg += textBlock(lines: wrappedLines(item.name, font: style.nsFont, maxWidth: textRect.width),
                          rect: textRect, style: style,
                          horizontal: item.horizontalTextAlign, vertical: item.verticalTextAlign, insetX: 0, insetY: 0)
        svg += "</g>\n"
        return svg
    }

    private static func textBoxElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme) -> String {
        var svg = "<rect x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.minY))\" width=\"\(fmt(rect.width))\" height=\"\(fmt(rect.height))\" " +
                  "rx=\"4\" ry=\"4\" fill=\"\(rgb(item.color))\" fill-opacity=\"\(fmt(item.color.opacity))\" " +
                  "stroke=\"\(rgb(item.color.boxBorder))\" stroke-opacity=\"\(fmt(item.color.opacity))\" stroke-width=\"1.2\"/>\n"
        let style = item.labelStyle(in: theme)
        let textRect = CGRect(x: rect.minX + 8, y: rect.minY, width: rect.width - 16, height: rect.height)
        svg += textBlock(lines: wrappedLines(item.name, font: style.nsFont, maxWidth: textRect.width),
                          rect: textRect, style: style,
                          horizontal: item.horizontalTextAlign, vertical: item.verticalTextAlign, insetX: 0, insetY: 0)
        return svg
    }

    /// Matches `BoxShapeView`: the fill, if it has one, solid or blending along the
    /// gradient's line placed on the box in page units, so a diagonal's
    /// bands run as they do on the canvas; then the outline at full
    /// strength, centred on the edge.
    private static func boxElement(_ item: GanttItem, rect: CGRect) -> String {
        let geometry = "x=\"\(fmt(rect.minX))\" y=\"\(fmt(rect.minY))\" width=\"\(fmt(rect.width))\" height=\"\(fmt(rect.height))\""
        var svg = ""
        let fill: String
        if let gradient = item.gradient {
            let gradientID = "box-\(item.id.uuidString)"
            let (start, end) = gradient.endpoints(in: rect)
            svg += "<defs><linearGradient id=\"\(gradientID)\" gradientUnits=\"userSpaceOnUse\" " +
                   "x1=\"\(fmt(start.x))\" y1=\"\(fmt(start.y))\" x2=\"\(fmt(end.x))\" y2=\"\(fmt(end.y))\">" +
                   "<stop offset=\"0\" stop-color=\"\(rgb(item.color))\"/>" +
                   "<stop offset=\"1\" stop-color=\"\(rgb(gradient.color))\"/>" +
                   "</linearGradient></defs>\n"
            fill = "url(#\(gradientID))"
        } else {
            fill = rgb(item.color)
        }
        if item.isFilled {
            svg += "<rect \(geometry) fill=\"\(fill)\" fill-opacity=\"\(fmt(item.color.opacity))\"/>\n"
        }
        if item.lineWeight > 0 {
            svg += "<rect \(geometry) fill=\"none\" stroke=\"\(rgb(item.boxOutlineColor))\" " +
                   "stroke-width=\"\(fmt(item.lineWeight))\"/>\n"
        }
        return svg
    }

    /// Matches `SummaryShape`: the same `ThemeGeometry` outline, drawn as
    /// a plain polygon since it's all straight lines.
    private static func summaryElement(_ item: GanttItem, rect: CGRect, theme: ChartTheme, label: LabelPlacement?) -> String {
        let points = ThemeGeometry.summary(theme.summaryStyle, in: rect)
        let pointsAttr = points.map { "\(fmt($0.x)),\(fmt($0.y))" }.joined(separator: " ")
        let gradientID = "grad-\(item.id.uuidString)"
        var svg = "<defs>\(linearGradientDef(id: gradientID, color: item.color))</defs>\n"
        svg += "<polygon points=\"\(pointsAttr)\" fill=\"url(#\(gradientID))\"/>\n"
        if let label {
            svg += outsideLabel(label)
        }
        return svg
    }

    /// Draws the arrow from the same `DependencyRoute` the on-screen
    /// canvas uses, so an exported chart's arrows match what was on
    /// screen for every relationship type rather than re-deriving the
    /// elbow geometry here.
    private static func dependencyArrow(from fromRect: CGRect, to toRect: CGRect, type: DependencyType,
                                        theme: ChartTheme, isCritical: Bool) -> String {
        let route = DependencyRoute.route(from: fromRect, to: toRect, type: type)
        guard !route.points.isEmpty else { return "" }
        var d = ""
        let steps = theme.linkCorners == .rounded
            ? ThemeGeometry.roundedPolyline(route.points, radius: 6)
            : route.points.map { (line: $0, curve: nil) }
        for (index, step) in steps.enumerated() {
            d += (index == 0 ? "M " : " L ") + "\(fmt(step.line.x)) \(fmt(step.line.y))"
            if let curve = step.curve {
                d += " Q \(fmt(curve.control.x)) \(fmt(curve.control.y)) \(fmt(curve.end.x)) \(fmt(curve.end.y))"
            }
        }
        let arrow = pointList(route.arrowHead)
        let color = isCritical ? rgb(CriticalPathAnalysis.highlightColor) : (theme.linkColor.map(rgb) ?? "rgb(142,142,147)")
        let width = fmt(CGFloat(isCritical ? theme.linkWidth + 1 : theme.linkWidth))
        return "<path d=\"\(d)\" fill=\"none\" stroke=\"\(color)\" stroke-width=\"\(width)\" stroke-linejoin=\"round\"/>\n" +
               "<polygon points=\"\(arrow)\" fill=\"\(color)\"/>\n"
    }

    private static func pointList(_ points: [CGPoint]) -> String {
        points.map { "\(fmt($0.x)),\(fmt($0.y))" }.joined(separator: " ")
    }

    // MARK: - Text layout

    /// Word-wraps `text` (preserving existing newlines as paragraph
    /// breaks) to fit within `maxWidth`, measured with the real font
    /// metrics so line breaks land where they visually should.
    private static func wrappedLines(_ text: String, font: PlatformFont, maxWidth: CGFloat) -> [String] {
        guard !text.isEmpty else { return [] }
        guard maxWidth > 0 else { return text.components(separatedBy: "\n") }
        var lines: [String] = []
        for paragraph in text.components(separatedBy: "\n") {
            if paragraph.isEmpty {
                lines.append("")
                continue
            }
            var current = ""
            for word in paragraph.split(separator: " ", omittingEmptySubsequences: false) {
                let candidate = current.isEmpty ? String(word) : current + " " + word
                let width = (candidate as NSString).size(withAttributes: [.font: font]).width
                if width > maxWidth, !current.isEmpty {
                    lines.append(current)
                    current = String(word)
                } else {
                    current = candidate
                }
            }
            lines.append(current)
        }
        return lines
    }

    /// `style`, resized so `text` fits within `maxWidth` on one line but
    /// shrunk no smaller than 40% of its own size — mirroring the app's
    /// `.minimumScaleFactor(0.4)` on task labels.
    static func shrunk(_ style: LabelStyle, for text: String, maxWidth: CGFloat) -> LabelStyle {
        let baseSize = style.nsFont.pointSize
        guard maxWidth > 0 else { return style }
        let width = (text as NSString).size(withAttributes: [.font: style.nsFont]).width
        guard width > maxWidth, width > 0 else { return style }
        let scale = max(0.4, maxWidth / width)
        return style.resized(to: max(baseSize * scale, baseSize * 0.4))
    }

    /// Renders one `<text>` element per line, positioned so the whole
    /// block sits within `rect` per `horizontal`/`vertical` alignment, in
    /// the item's own resolved label style (see `GanttItem.labelStyle`).
    private static func textBlock(lines: [String], rect: CGRect, style: LabelStyle,
                                   horizontal: HorizontalTextAlign, vertical: VerticalTextAlign,
                                   insetX: CGFloat, insetY: CGFloat) -> String {
        guard !lines.isEmpty else { return "" }
        let font = style.nsFont
        let color = style.color
        let naturalLineHeight = font.ascender - font.descender + max(font.leading, 0)
        let lineHeight = naturalLineHeight * CGFloat(max(0.1, style.lineSpacingMultiple))
        let blockHeight = lineHeight * CGFloat(lines.count)
        let blockTop: CGFloat
        switch vertical {
        case .top: blockTop = rect.minY + insetY
        case .center: blockTop = rect.midY - blockHeight / 2
        case .bottom: blockTop = rect.maxY - insetY - blockHeight
        }
        let anchor: String
        let textX: CGFloat
        switch horizontal {
        case .leading: anchor = "start"; textX = rect.minX + insetX
        case .center: anchor = "middle"; textX = rect.midX
        case .trailing: anchor = "end"; textX = rect.maxX - insetX
        }
        // A family is only named when the user actually picked one, so an
        // untouched label still exports against the system font stack
        // exactly as it did before text attributes existed.
        var attributes = "font-family=\"\(style.fontFamily.map { "'\($0)', \(fontFamily)" } ?? fontFamily)\" " +
                         "font-size=\"\(fmt(font.pointSize))\""
        if style.weight != .regular {
            attributes += " font-weight=\"\(style.weight.svgValue)\""
        }
        if style.italic {
            attributes += " font-style=\"italic\""
        }
        let decorations = [style.underline ? "underline" : nil,
                           style.strikethrough ? "line-through" : nil].compactMap { $0 }
        if !decorations.isEmpty {
            attributes += " text-decoration=\"\(decorations.joined(separator: " "))\""
        }
        var svg = ""
        for (index, line) in lines.enumerated() where !line.isEmpty {
            let baseline = blockTop + lineHeight * CGFloat(index) + font.ascender
            svg += "<text x=\"\(fmt(textX))\" y=\"\(fmt(baseline))\" text-anchor=\"\(anchor)\" " +
                   attributes + " " +
                   "fill=\"\(rgb(color))\" fill-opacity=\"\(fmt(color.opacity))\">\(escape(line))</text>\n"
        }
        return svg
    }

    // MARK: - Color, formatting

    private static func linearGradientDef(id: String, color: ItemColor) -> String {
        let top = lighten(color, by: 0.22)
        let bottom = darken(color, by: 0.08)
        return "<linearGradient id=\"\(id)\" x1=\"0\" y1=\"0\" x2=\"0\" y2=\"1\">" +
               "<stop offset=\"0\" stop-color=\"\(rgb(top))\" stop-opacity=\"\(fmt(top.opacity))\"/>" +
               "<stop offset=\"1\" stop-color=\"\(rgb(bottom))\" stop-opacity=\"\(fmt(bottom.opacity))\"/>" +
               "</linearGradient>"
    }

    private static func lighten(_ color: ItemColor, by amount: Double) -> ItemColor {
        ItemColor(red: color.red + (1 - color.red) * amount,
                  green: color.green + (1 - color.green) * amount,
                  blue: color.blue + (1 - color.blue) * amount,
                  opacity: color.opacity)
    }

    private static func darken(_ color: ItemColor, by amount: Double) -> ItemColor {
        ItemColor(red: color.red * (1 - amount), green: color.green * (1 - amount), blue: color.blue * (1 - amount),
                  opacity: color.opacity)
    }

    private static func clamp255(_ value: Double) -> Int {
        min(255, max(0, Int((value * 255).rounded())))
    }

    private static func rgb(_ color: ItemColor) -> String {
        "rgb(\(clamp255(color.red)),\(clamp255(color.green)),\(clamp255(color.blue)))"
    }

    private static func escape(_ text: String) -> String {
        text.replacingOccurrences(of: "&", with: "&amp;")
            .replacingOccurrences(of: "<", with: "&lt;")
            .replacingOccurrences(of: ">", with: "&gt;")
    }

    /// Formats with a fixed `en_US_POSIX` locale so the decimal separator
    /// is always `.`, regardless of the user's system locale — a stray
    /// `,` here would corrupt the SVG's numeric attributes.
    private static func fmt(_ value: CGFloat) -> String {
        String(format: "%.2f", locale: Locale(identifier: "en_US_POSIX"), Double(value))
    }
}
