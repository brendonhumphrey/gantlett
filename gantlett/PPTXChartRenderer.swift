import Foundation
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// The chart's picture as a PowerPoint slide made of PowerPoint's own shapes
/// (see `docs/spec/powerpoint.md`). It draws what `SVGChartRenderer` draws,
/// in the same order and from the same layouts, so the slide and the picture
/// can't disagree about where anything goes. What differs is how it's put
/// together: a bar holds its label, a link is attached to its bars, and what
/// belongs together is grouped.
struct PPTXChartRenderer {
    /// The slide of `chart` as a `.pptx` file: all of it, or the items given.
    static func package(for chart: ChartModel, itemIDs: Set<UUID>? = nil) -> PPTXPackage {
        // A slide has to have a shape, so with no frame it's widescreen.
        let frame: SlideFrame = chart.page.slideFrame == .none ? .widescreen : chart.page.slideFrame
        let size = frame.slideSize ?? CGSize(width: 960, height: 540)
        let metrics = ChartPicture.metrics(for: chart)
        let content = ChartPicture.contentRect(for: chart, itemIDs: itemIDs, metrics: metrics)
        let crop = ChartPicture.framed(content, to: frame)
        var renderer = PPTXChartRenderer(chart: chart, metrics: metrics, itemIDs: itemIDs, crop: crop, anchor: content,
                                         scale: size.width / max(1, crop.width))
        renderer.drawAll()
        let colours = renderer.colours, theme = chart.theme
        return PPTXPackage(
            title: chart.resolvedPageTitle, size: size,
            theme: PPTXPackage.Theme(name: theme.name, page: PPTXColours.hex(colours.page), ink: PPTXColours.hex(colours.ink),
                                     secondInk: PPTXColours.hex(theme.palette.last ?? colours.ink),
                                     secondPage: PPTXColours.hex(theme.headerBackground.map { flat($0, on: colours.page) } ?? colours.page.mixed(toward: colours.ink, keeping: 0.93)),
                                     accents: (0..<6).map { PPTXColours.hex(theme.palette[min($0, theme.palette.count - 1)]) },
                                     font: theme.fontFamily ?? defaultFont),
            shapes: renderer.shapes)
    }

    /// The deck's font when the chart names none, its own being Apple's.
    static let defaultFont = "Arial"

    private typealias SVG = SVGChartRenderer
    private typealias Node = PPTXDrawing.Node
    private typealias Part = PPTXDrawing.Part
    private typealias Run = PPTXDrawing.Run
    private typealias Stroke = PPTXDrawing.Stroke

    private let chart: ChartModel
    private let metrics: ChartMetrics
    private let itemIDs: Set<UUID>?
    private let crop: CGRect
    /// The span the bands anchor their text to (see `SVGChartRenderer`).
    private let anchor: CGRect
    /// The page that's on the slide. The bands are cut to it, since a shape
    /// hanging off the slide would still be there to trip over.
    private let page: CGRect
    private let colours: PPTXColours
    private var drawing: PPTXDrawing
    private var shapes = ""
    /// The shape each item's links attach to.
    private var attachments: [UUID: (shape: Int, left: Int, right: Int)] = [:]

    private var theme: ChartTheme { chart.theme }

    private init(chart: ChartModel, metrics: ChartMetrics, itemIDs: Set<UUID>?, crop: CGRect, anchor: CGRect, scale: CGFloat) {
        self.chart = chart
        self.metrics = metrics
        self.itemIDs = itemIDs
        self.crop = crop
        self.anchor = anchor
        page = crop.intersection(CGRect(x: 0, y: 0, width: metrics.contentWidth, height: metrics.contentHeight))
        colours = PPTXColours(chart.theme)
        drawing = PPTXDrawing(crop: crop, scale: scale)
    }

    private mutating func add(_ node: Node?) { shapes += node?.xml ?? "" }

    /// The same order, back to front, as `SVGChartRenderer.svgDocument`.
    private mutating func drawAll() {
        let lanes = itemIDs == nil ? SwimlaneLayout(chart: chart, metrics: metrics) : nil
        if let lanes { drawLaneBands(lanes) }
        drawGrid()
        drawResourceGraph()
        drawTitleBlock()
        drawTimeline()
        drawLegend()
        drawBaseline()
        let items = chart.items.filter { (itemIDs?.contains($0.id) ?? true) && !metrics.folding.isHidden($0.id) }
        let critical = chart.showsCriticalPath ? chart.criticalPathAnalysis().asSeen(through: metrics.folding) : nil
        for item in SVG.drawingOrder(items) {
            drawItem(item, isCritical: critical?.isCritical(item.id) ?? false)
        }
        for link in SVG.drawnLinks(chart.dependencies, among: Set(items.map(\.id)), metrics: metrics) {
            drawLink(link, isCritical: critical?.isCritical(dependency: link.id) ?? false)
        }
        drawDeadlines()
        if itemIDs == nil { drawLabelColumn(left: metrics.swimlaneWidth, lanes: lanes) }
        if let lanes { drawLaneHeadings(lanes) }
    }

    // MARK: - Pieces

    private func rect(_ x: CGFloat, _ y: CGFloat, _ width: CGFloat, _ height: CGFloat) -> CGRect {
        CGRect(x: x, y: y, width: width, height: height)
    }

    /// `rect` cut to the slide, or nil if none of it is there.
    private func onSlide(_ rect: CGRect) -> CGRect? {
        let cut = rect.standardized.intersection(page)
        return cut.isNull || cut.width <= 0 || cut.height <= 0 ? nil : cut
    }

    private static func flat(_ color: ItemColor, on page: ItemColor) -> ItemColor {
        color.mixed(toward: page, keeping: color.opacity)
    }

    private func area(_ rects: [CGRect]) -> CGPath {
        let path = CGMutablePath()
        for rect in rects { path.addRect(rect) }
        return path
    }

    private func polygon(_ points: [CGPoint], closed: Bool = true) -> CGPath {
        let path = CGMutablePath()
        path.addLines(between: points)
        if closed { path.closeSubpath() }
        return path
    }

    /// Straight lines cut to the slide, as one shape however many there are.
    private mutating func rules(_ name: String, _ lines: [(from: CGPoint, to: CGPoint)], _ stroke: Stroke) -> Node? {
        let path = CGMutablePath()
        for line in lines {
            let from = CGPoint(x: min(max(line.from.x, page.minX), page.maxX), y: min(max(line.from.y, page.minY), page.maxY))
            let to = CGPoint(x: min(max(line.to.x, page.minX), page.maxX), y: min(max(line.to.y, page.minY), page.maxY))
            // One wholly off to a side is squeezed to nothing, or onto the edge.
            let isUpright = line.from.x == line.to.x
            guard isUpright ? line.from.x == from.x && from.y != to.y : line.from.y == from.y && from.x != to.x else { continue }
            path.addLines(between: [from, to])
        }
        guard !path.isEmpty else { return nil }
        return drawing.shape(name, .paths([Part(path: path, filled: false, stroked: true)]), stroke: stroke, locked: true)
    }

    private func across(_ y: CGFloat, from left: CGFloat, to right: CGFloat) -> (from: CGPoint, to: CGPoint) {
        (CGPoint(x: left, y: y), CGPoint(x: right, y: y))
    }

    private func gray(_ value: Double) -> ItemColor { ItemColor(red: value / 255, green: value / 255, blue: value / 255) }

    /// One line of text at `x`, centred on `y`, as `<text>` places it, or nil
    /// when it's off the slide.
    private mutating func label(_ text: String, x: CGFloat, y: CGFloat, size: CGFloat, bold: Bool = false, paint: String,
                                align: HorizontalTextAlign = .leading, family: String? = nil, name: String? = nil,
                                locked: Bool = true) -> Node? {
        guard !text.isEmpty else { return nil }
        let font = PlatformFonts.font(family: family, weight: bold ? .semibold : .regular, italic: false, size: size)
        let width = (text as NSString).size(withAttributes: [.font: font]).width.rounded(.up), height = size * 1.3
        let left = switch align { case .leading: x; case .center: x - width / 2; case .trailing: x - width }
        let frame = rect(left, y - height / 2, width, height)
        guard frame.intersects(crop) else { return nil }
        return drawing.shape(name ?? text, .rect(frame),
                             text: PPTXDrawing.Text(paragraphs: [[Run(text: text, paint: paint, size: size, bold: bold, family: family)]], horizontal: align),
                             isTextBox: true, locked: locked)
    }

    private func runs(_ text: String, style: LabelStyle, color: ItemColor? = nil) -> [Run] {
        [Run(text: text.replacingOccurrences(of: "\n", with: " "), paint: colours.solid(color ?? style.color), size: style.nsFont.pointSize,
             bold: style.weight != .light && style.weight != .regular && style.weight != .medium, italic: style.italic,
             underline: style.underline, strikethrough: style.strikethrough, family: style.fontFamily)]
    }

    /// Text over as many lines as it needs, a paragraph for each one typed.
    private func paragraphs(_ text: String, style: LabelStyle) -> [[Run]] {
        text.isEmpty ? [] : text.components(separatedBy: "\n").map { $0.isEmpty ? [] : runs($0, style: style) }
    }

    // MARK: - Swimlanes

    private mutating func laneBands(_ layout: SwimlaneLayout, from left: CGFloat, to right: CGFloat) -> [Node] {
        var nodes: [Node] = []
        for block in layout.blocks {
            guard let band = onSlide(rect(left, block.rect.minY, right - left, block.rect.height)) else { continue }
            nodes.append(drawing.shape(block.name, .rect(band), fill: colours.solid(block.color, opacity: SwimlaneLayout.tint), locked: true))
            if let edges = rules("\(block.name) – edges", [across(block.rect.minY, from: left, to: right), across(block.rect.maxY, from: left, to: right)],
                                 Stroke(paint: colours.solid(block.color, opacity: SwimlaneLayout.edge), width: 1)) { nodes.append(edges) }
        }
        return nodes
    }

    private mutating func drawLaneBands(_ layout: SwimlaneLayout) {
        add(drawing.group("Swimlanes", laneBands(layout, from: 0, to: metrics.contentWidth), locked: true))
    }

    private mutating func drawLaneHeadings(_ layout: SwimlaneLayout) {
        let nodes = layout.blocks.map { block in
            // The chart's own lines, since a font a little wider would break
            // a word that only just fits.
            drawing.shape(block.name, .rect(block.rect.insetBy(dx: 0, dy: 0.5)), fill: colours.solid(block.color),
                          text: PPTXDrawing.Text(paragraphs: block.lines.map {
                              [Run(text: $0, paint: colours.solid(block.label), size: layout.fontSize, bold: true, family: layout.fontFamily)]
                          }, horizontal: .center), locked: true)
        }
        add(drawing.group("Swimlane Headings", nodes, locked: true))
    }

    // MARK: - Title block

    private mutating func drawTitleBlock() {
        guard metrics.titleBlockHeight > 0, let layout = TitleBlockLayout(chart: chart) else { return }
        let left = anchor.minX + TitleBlockLayout.inset, right = anchor.maxX - TitleBlockLayout.inset
        let subtle = colours.solid(theme.secondaryText ?? SVG.secondaryGray, opacity: SVG.secondaryTextOpacity)
        // As wide as there's room for before the date, since a title is likely
        // to be retyped.
        let dateWidth = layout.date.map { ResourceGraphGeometry.textWidth($0, size: layout.detailSize) * 1.2 + TitleBlockLayout.inset } ?? 0
        let box = rect(left, layout.titleY - layout.titleLineHeight / 2, max(layout.titleSize, right - left - dateWidth), layout.titleLineHeight)
        add(drawing.shape("Title", .rect(box), text: PPTXDrawing.Text(paragraphs: [[
            Run(text: layout.title, paint: colours.inkFill(), size: layout.titleSize, bold: true, family: layout.fontFamily)]]), isTitle: true))
        if let subtitle = layout.subtitle {
            add(label(subtitle, x: left, y: layout.subtitleY, size: layout.detailSize, paint: subtle, family: layout.fontFamily,
                      name: "Subtitle", locked: false))
        }
        if let date = layout.date {
            add(label(date, x: right, y: layout.dateY, size: layout.detailSize, paint: subtle, align: .trailing, family: layout.fontFamily,
                      name: "Date", locked: false))
        }
    }

    // MARK: - Dates and grid

    private mutating func drawGrid() {
        let paint = SVG.GridPaint(theme), width = metrics.contentWidth, bottom = metrics.contentHeight
        let scale = TimeScaleLayout(chart: chart, metrics: metrics)
        var grid: [Node?] = []
        if let header = onSlide(rect(0, metrics.headerTop, width, metrics.headerHeight)) {
            grid.append(drawing.shape("Header", .rect(header), fill: colours.solid(paint.header), locked: true))
        }
        let today = chart.day(for: .now)
        if today >= 0, today <= chart.projectDurationDays {
            let x = metrics.xForDay(today)
            grid.append(rules("Today", [(CGPoint(x: x, y: metrics.timelineTop), CGPoint(x: x, y: bottom))],
                              Stroke(paint: colours.solid(paint.today), width: 1.5, dash: [2, 3], roundEnds: true)))
        }
        let weekends = scale.weekends.compactMap { onSlide(rect($0.x, metrics.gridTop, $0.width, metrics.chartHeight)) }
        if !weekends.isEmpty {
            grid.append(drawing.shape("Weekends", .paths([Part(path: area(weekends))]), fill: colours.solid(paint.weekend), locked: true))
        }
        grid.append(rules("Rows", (0...metrics.laneCount).map { across(metrics.yForLane($0), from: 0, to: width) },
                          Stroke(paint: colours.solid(paint.line, opacity: 0.12 * paint.strength), width: 0.5)))
        // All the lines of a weight are one shape.
        var weights: [(strength: Double, width: CGFloat, lines: [(from: CGPoint, to: CGPoint)])] = []
        for line in scale.lines {
            let ends = (from: CGPoint(x: line.x, y: metrics.gridTop), to: CGPoint(x: line.x, y: bottom))
            if let index = weights.firstIndex(where: { $0.strength == Double(line.strength) && $0.width == line.width }) {
                weights[index].lines.append(ends)
            } else {
                weights.append((Double(line.strength), line.width, [ends]))
            }
        }
        for weight in weights {
            grid.append(rules("Days", weight.lines, Stroke(paint: colours.solid(paint.line, opacity: weight.strength * paint.strength), width: weight.width)))
        }
        add(drawing.group("Grid", grid.compactMap { $0 }, locked: true))

        let labels = scale.labels.compactMap { mark in
            label(mark.text, x: mark.x, y: metrics.headerTop + metrics.headerHeight * mark.y, size: mark.major ? 11 : mark.size,
                  paint: colours.solid(paint.text, opacity: paint.textOpacity(mark.major ? 1 : 0.35)), align: mark.centered ? .center : .leading)
        }
        add(drawing.group("Dates", labels, locked: true))
    }

    // MARK: - Baseline and deadlines

    private mutating func drawBaseline() {
        for mark in BaselineMark.marks(for: chart, metrics: metrics, itemIDs: itemIDs) {
            let name = "Baseline: \(chart.item(withID: mark.id)?.name ?? "")", late = colours.solid(BaselineMark.lateStroke)
            switch mark.shape {
            case .bar:
                add(drawing.shape(name, .rounded(mark.rect, mark.rect.height / 2), fill: colours.solid(BaselineMark.fill, opacity: 0.75),
                                  stroke: mark.isLate ? Stroke(paint: late, width: 1) : nil))
            case .diamond:
                add(drawing.shape(name, .diamond(mark.rect), stroke: Stroke(paint: mark.isLate ? late : colours.solid(BaselineMark.fill), width: 1.5)))
            }
        }
    }

    private mutating func drawDeadlines() {
        let width = DeadlineMark.lineWidth, wide = width + 2 * DeadlineMark.halo
        for mark in DeadlineMark.marks(for: chart, metrics: metrics, itemIDs: itemIDs) {
            let ink = colours.solid(DeadlineMark.color(isMissed: mark.isMissed, theme: theme)), triangle = polygon(mark.triangle)
            var nodes: [Node] = []
            if let overrun = mark.overrun {
                nodes.append(drawing.line("Halo", from: overrun.from, to: overrun.to, stroke: Stroke(paint: colours.pageFill, width: wide)))
            }
            nodes.append(drawing.line("Halo", from: mark.stem.from, to: mark.stem.to, stroke: Stroke(paint: colours.pageFill, width: wide)))
            nodes.append(drawing.shape("Halo", .paths([Part(path: triangle, stroked: true)]), fill: colours.pageFill,
                                       stroke: Stroke(paint: colours.pageFill, width: 1 + 2 * DeadlineMark.halo)))
            if let overrun = mark.overrun {
                nodes.append(drawing.line("Overrun", from: overrun.from, to: overrun.to, stroke: Stroke(paint: ink, width: width, dash: DeadlineMark.dash)))
            }
            nodes.append(drawing.line("Line", from: mark.stem.from, to: mark.stem.to, stroke: Stroke(paint: ink, width: width)))
            nodes.append(drawing.shape("Marker", .paths([Part(path: triangle, stroked: true)]), fill: mark.isMissed ? ink : colours.pageFill,
                                       stroke: Stroke(paint: ink, width: 1)))
            add(drawing.group("Deadline: \(chart.item(withID: mark.id)?.name ?? "")", nodes, description: mark.isMissed ? "Deadline, missed" : "Deadline"))
        }
    }

    // MARK: - Items

    private mutating func drawItem(_ item: GanttItem, isCritical: Bool) {
        let frame = metrics.resolvedRect(for: item, in: chart), style = item.labelStyle(in: theme)
        let name = item.name.isEmpty ? item.kind.displayName : item.name
        switch item.kind {
        case .task, .milestone, .summary:
            drawScheduled(item, frame: frame, name: name, isCritical: isCritical)
        case .timeBar:
            guard let bar = onSlide(frame) else { return }
            let main = drawing.shape(name, .rounded(bar, 3), fill: colours.solid(item.color, opacity: 0.8))
            attach(item, to: main)
            var nodes = [main]
            if let spot = metrics.timeBarLabels[item.id] {
                nodes.append(textBox("\(name) – label", spot, runs(item.name, style: style), spot.minX < frame.minX ? .trailing : .leading))
            }
            finish(name, nodes)
        case .separator:
            guard let bar = onSlide(frame) else { return }
            let main = drawing.shape(name, .rounded(bar, 2), fill: colours.solid(item.color, opacity: 0.85))
            attach(item, to: main)
            var nodes = [main]
            if !item.name.isEmpty, let spot = SVG.sideLabelRect(for: item, rect: frame) {
                nodes.append(textBox("\(name) – label", spot, runs(item.name, style: style), .leading))
            }
            finish(name, nodes)
        case .text:
            let main = drawing.shape(name, .rect(frame),
                                     text: PPTXDrawing.Text(paragraphs: [runs(item.name, style: style)], horizontal: .center, left: 4, right: 4,
                                                            lineSpacing: style.lineSpacingMultiple),
                                     rotation: item.rotation, isTextBox: true)
            attach(item, to: main)
            add(main)
        case .callout, .textBox:
            let isCallout = item.kind == .callout
            let main = drawing.shape(
                name, isCallout ? callout(item, frame) : .rounded(frame, 4), fill: colours.solid(item.color),
                stroke: isCallout ? nil : Stroke(paint: colours.solid(item.color.boxBorder), width: 1.2),
                text: PPTXDrawing.Text(paragraphs: paragraphs(item.name, style: style), horizontal: item.horizontalTextAlign,
                                       vertical: item.verticalTextAlign, left: 8, right: 8, bottom: isCallout ? 8 : 0, wraps: true,
                                       lineSpacing: style.lineSpacingMultiple))
            attach(item, to: main)
            add(main)
        case .arrow:
            // The line and its name turn together, about the item's middle.
            let y = frame.maxY - 6
            let main = drawing.line(name, from: CGPoint(x: frame.minX, y: y), to: CGPoint(x: frame.maxX, y: y),
                                    stroke: Stroke(paint: colours.solid(item.color), width: CGFloat(item.lineWeight), roundEnds: true, head: .arrow, headLength: min(14, frame.width * 0.5)))
            var nodes = [main]
            if !item.name.isEmpty {
                nodes.append(textBox("\(name) – label", rect(frame.minX, frame.minY, frame.width, max(0, y - frame.minY)), runs(item.name, style: style), .center))
            }
            add(drawing.group(name, nodes, frame: frame, rotation: item.rotation))
        case .box:
            let main = drawing.shape(name, .rect(frame), fill: item.isFilled ? boxFill(item, frame) : nil,
                                     stroke: item.lineWeight > 0 ? Stroke(paint: colours.solid(item.boxOutlineColor), width: CGFloat(item.lineWeight)) : nil)
            attach(item, to: main)
            add(main)
        }
    }

    /// Remembers the shape `item`'s links meet, and which of its connection
    /// points are its left and right.
    private mutating func attach(_ item: GanttItem, to node: Node, left: Int = 1, right: Int = 3) {
        attachments[item.id] = (node.id, left, right)
    }

    /// One object of an item's shapes: a group when there's more than one.
    private mutating func finish(_ name: String, _ nodes: [Node], description: String? = nil) {
        add(nodes.count > 1 ? drawing.group(name, nodes, description: description) : nodes.first)
    }

    private mutating func textBox(_ name: String, _ frame: CGRect, _ runs: [Run], _ align: HorizontalTextAlign, left: CGFloat = 0) -> Node {
        drawing.shape(name, .rect(frame), text: PPTXDrawing.Text(paragraphs: [runs], horizontal: align, left: left), isTextBox: true)
    }

    private func boxFill(_ item: GanttItem, _ frame: CGRect) -> String {
        guard let gradient = item.gradient else { return colours.solid(item.color) }
        // The chart's gradient runs between two points of the box; PowerPoint's
        // from corner to corner at an angle, so the ends are set in from there.
        let (start, end) = gradient.endpoints(in: frame)
        let dx = end.x - start.x, dy = end.y - start.y, length = hypot(dx, dy)
        guard length > 0 else { return colours.solid(item.color) }
        let whole = (frame.width * abs(dx) + frame.height * abs(dy)) / length
        let share = Double(min(1, length / max(whole, 0.01))) / 2
        return colours.gradient([(0.5 - share, colours.mark(item.color, opacity: item.color.opacity)),
                                 (0.5 + share, colours.mark(gradient.color, opacity: item.color.opacity))],
                                angle: atan2(dy, dx) * 180 / .pi)
    }

    private func callout(_ item: GanttItem, _ frame: CGRect) -> PPTXDrawing.Geometry {
        let base = frame.minX + GanttItem.calloutTailBaseInset, tip = item.resolvedCalloutTailTip
        let tail = polygon([CGPoint(x: base - 5, y: frame.maxY), CGPoint(x: base + tip.width, y: frame.maxY + tip.height), CGPoint(x: base + 5, y: frame.maxY)])
        let radius = min(8, frame.width / 2, frame.height / 2)
        return .paths([Part(path: CGPath(roundedRect: frame, cornerWidth: radius, cornerHeight: radius, transform: nil)), Part(path: tail)], frame: frame)
    }

    /// A task, milestone, or summary, with everything on and round it.
    private mutating func drawScheduled(_ item: GanttItem, frame: CGRect, name: String, isCritical: Bool) {
        let chips = MarkerChipLayout(markers: chart.showsMarkers ? chart.appliedMarkers(for: item) : [], kind: item.kind, barSize: frame.size)
        let placement = LabelPlacement(item: item, chart: chart, metrics: metrics)
        let badges = ResourceBadgeLayout(resources: item.kind == .task ? chart.assignedResources(for: item) : [], barSize: frame.size)
        let radius = theme.barCorners == .square ? 0 : theme.barCorners.radius(forHeight: frame.height)
        let halo = CriticalPathAnalysis.haloWidth, red = colours.solid(CriticalPathAnalysis.highlightColor)
        let description = describe(item)
        var nodes: [Node] = []

        // The rest of a series, as bare shapes. They're drawn first, so that
        // links meet the first one, whose shape is attached last.
        for (occurrence, spot) in metrics.laterOccurrences(of: item, in: chart) {
            if item.kind == .milestone {
                nodes.append(drawing.shape(name, theme.milestoneShape == .diamond ? .diamond(spot) : .triangle(spot), fill: colours.solid(item.color)))
            } else {
                nodes += bar(occurrence, frame: spot, radius: radius, name: name, description: describe(occurrence), label: nil,
                             chips: MarkerChipLayout(markers: [], kind: .task, barSize: spot.size),
                             badges: ResourceBadgeLayout(resources: [], barSize: spot.size))
            }
        }

        switch item.kind {
        case .milestone:
            let shape: PPTXDrawing.Geometry = theme.milestoneShape == .diamond ? .diamond(frame) : .triangle(frame)
            if isCritical { nodes.append(drawing.shape("\(name) – critical", shape, stroke: Stroke(paint: red, width: halo * 2))) }
            let main = drawing.shape(name, shape, fill: colours.solid(item.color), description: description)
            // A triangle has points along its slopes as well as at its corners.
            if theme.milestoneShape == .diamond { attach(item, to: main) } else { attach(item, to: main, left: 1, right: 5) }
            nodes.append(main)
        case .summary:
            let outline = polygon(ThemeGeometry.summary(theme.summaryStyle, in: frame))
            if isCritical {
                nodes.append(drawing.shape("\(name) – critical", .paths([Part(path: outline, filled: false, stroked: true)]), stroke: Stroke(paint: red, width: halo * 2)))
            }
            let main = drawing.shape(name, .paths([Part(path: outline)], frame: frame), fill: colours.bar(item.color), description: description)
            attach(item, to: main)
            nodes.append(main)
        default:
            if isCritical { nodes.append(drawing.shape("\(name) – critical", .rounded(frame.insetBy(dx: -halo, dy: -halo), radius + halo), fill: red)) }
            nodes += bar(chart.firstOccurrence(of: item), frame: frame, radius: radius, name: name, description: description, label: placement, chips: chips, badges: badges)
        }

        if let placement, let spot = placement.rect, !placement.text.isEmpty {
            let align: HorizontalTextAlign = switch placement.spot { case .above: .center; case .before: .trailing; default: .leading }
            nodes.append(textBox("\(name) – label", spot, runs(placement.text, style: placement.style), align))
        }
        nodes += resourceBadges(badges, in: frame, barColor: item.color)
        for (marker, slot) in zip(chips.shown, chips.slotRects(in: frame)) { nodes += chip(marker, in: slot) }
        if chips.overflow > 0, let slot = chips.slotRects(in: frame).last {
            nodes.append(drawing.shape("More markers", .rounded(slot, MarkerChipStyle.cornerRadius(for: slot.width)), fill: colours.solid(SVG.white, opacity: 0.9),
                                       text: centred(chips.overflowLabel, size: slot.height * 0.55, colours.solid(gray(90)))))
        }
        finish(name, nodes, description: description)
    }

    private func centred(_ text: String, size: CGFloat, _ paint: String) -> PPTXDrawing.Text {
        PPTXDrawing.Text(paragraphs: [[Run(text: text, paint: paint, size: size, bold: true)]], horizontal: .center)
    }

    /// A task's bar, its progress, and its label if that's inside.
    private mutating func bar(_ item: GanttItem, frame: CGRect, radius: CGFloat, name: String, description: String, label: LabelPlacement?,
                              chips: MarkerChipLayout, badges: ResourceBadgeLayout) -> [Node] {
        let done = frame.width * CGFloat(min(100, max(0, item.percentComplete)) / 100)
        let pales = theme.progressStyle == .lightenRemaining, isSplit = pales && done > 0 && done < frame.width
        let outline = CGPath(roundedRect: frame, cornerWidth: min(radius, frame.width / 2), cornerHeight: min(radius, frame.height / 2), transform: nil)
        let left = 8 + chips.stripWidth

        var words: [Run] = []
        if let label, label.spot == .inside, !label.text.isEmpty {
            let room = max(0, frame.width - 16 - badges.stripWidth - chips.stripWidth)
            let style = SVG.shrunk(label.style, for: label.text, maxWidth: room)
            let text = LabelPlacement.truncated(label.text, style: style, maxWidth: room)
            let ink = item.barLabelInk(in: theme)
            words = ink.isSplit ? split(text, style: style, at: done - left, ink: ink) : runs(text, style: style, color: ink.start)
        }
        // Whatever is over the bar is over its words too, so where part of it
        // is paled the words go on top, in a box of their own.
        let ownText = isSplit || words.isEmpty ? nil : PPTXDrawing.Text(paragraphs: [words], left: left, right: 8 + badges.stripWidth)
        let main = drawing.shape(name, radius > 0 ? .rounded(frame, radius) : .rect(frame), fill: colours.bar(item.color, paled: pales && done <= 0),
                                 text: ownText, description: description)
        attach(item, to: main)
        var nodes = [main]
        if isSplit {
            let rest = outline.intersection(area([rect(frame.minX + done, frame.minY, frame.width - done, frame.height)]))
            nodes.append(drawing.shape("\(name) – to do", .paths([Part(path: rest)]), fill: colours.solid(SVG.white, opacity: 0.5)))
            if !words.isEmpty { nodes.append(textBox("\(name) – label", frame, words, .leading, left: left)) }
        } else if !pales, done > 0 {
            let strip = outline.intersection(area([rect(frame.minX, frame.maxY - 4, done, 4)]))
            if !strip.isEmpty {
                nodes.append(drawing.shape("\(name) – done", .paths([Part(path: strip)]), fill: colours.solid(gray(0), opacity: 0.35)))
            }
        }
        return nodes
    }

    /// `text` in two colours, changing at the letter that crosses `edge`,
    /// measured from where the text starts.
    private func split(_ text: String, style: LabelStyle, at edge: CGFloat, ink: BarLabelInk) -> [Run] {
        var count = 0, width: CGFloat = 0
        for length in 1...max(1, text.count) {
            let next = (String(text.prefix(length)) as NSString).size(withAttributes: [.font: style.nsFont]).width
            guard (width + next) / 2 < edge else { break }
            (count, width) = (length, next)
        }
        let done = String(text.prefix(count)), rest = String(text.dropFirst(count))
        return (done.isEmpty ? [] : runs(done, style: style, color: ink.done)) + (rest.isEmpty ? [] : runs(rest, style: style, color: ink.remaining))
    }

    private mutating func resourceBadges(_ layout: ResourceBadgeLayout, in frame: CGRect, barColor: ItemColor) -> [Node] {
        guard !layout.isEmpty else { return [] }
        let diameter = layout.diameter, step = diameter + ResourceBadgeLayout.spacing
        let slots = layout.shown.count + (layout.overflow > 0 ? 1 : 0)
        let left = frame.maxX - ResourceBadgeLayout.trailingInset - CGFloat(slots) * step + ResourceBadgeLayout.spacing
        let rim = Stroke(paint: colours.solid(SVG.white, opacity: 0.85), width: diameter > 16 ? 1 : 0.5)
        func circle(_ index: Int) -> CGRect { rect(left + CGFloat(index) * step, frame.midY - diameter / 2, diameter, diameter) }
        var nodes = layout.shown.enumerated().map { index, resource in
            drawing.shape(resource.name, .ellipse(circle(index)), fill: colours.solid(resource.color, opacity: 1 / max(0.01, resource.color.opacity)),
                          stroke: rim, text: centred(resource.initials, size: diameter * 0.42, colours.solid(SVG.white)))
        }
        if layout.overflow > 0 {
            nodes.append(drawing.shape("More resources", .ellipse(circle(layout.shown.count)), fill: colours.solid(SVG.white), stroke: rim,
                                       text: centred(layout.overflowLabel, size: diameter * 0.4, colours.solid(barColor))))
        }
        return nodes
    }

    /// A marker's chip and the glyph on it.
    private mutating func chip(_ marker: AppliedMarker, in slot: CGRect) -> [Node] {
        let style = MarkerChipStyle(marker), color = marker.definition.color, name = marker.definition.name
        // White under the marker's colour, as one fill.
        let fill = color.mixed(toward: SVG.white, keeping: style.fillOpacity)
        let glyphRect = MarkerChipStyle.glyphRect(in: slot), scale = glyphRect.width / MarkerGlyphGeometry.box
        func place(_ p: CGPoint) -> CGPoint { CGPoint(x: glyphRect.minX + p.x * scale, y: glyphRect.minY + p.y * scale) }
        let parts = MarkerGlyphGeometry.parts(for: marker.definition.glyph).map { part -> Part in
            switch part {
            case .polygon(let points): Part(path: polygon(points.map(place)))
            case .polyline(let points): Part(path: polygon(points.map(place), closed: false), filled: false, stroked: true)
            case .circle(let center, let radius, let filled):
                Part(path: CGPath(ellipseIn: CGRect(origin: place(center), size: .zero).insetBy(dx: -radius * scale, dy: -radius * scale), transform: nil),
                     filled: filled, stroked: !filled)
            }
        }
        let ink = colours.solid(style.glyphIsWhite ? SVG.white : color)
        var nodes = [
            drawing.shape(name, .rounded(slot.insetBy(dx: 0.25, dy: 0.25), MarkerChipStyle.cornerRadius(for: slot.width)), fill: colours.solid(fill),
                          stroke: Stroke(paint: colours.solid(color), width: 0.5), description: marker.definition.describe(marker.value)),
            drawing.shape("\(name) – glyph", .paths(parts), fill: ink, stroke: Stroke(paint: ink, width: MarkerGlyphGeometry.strokeWidth * scale, roundEnds: true)),
        ]
        if marker.value.setBy == .assistant {
            nodes.append(drawing.shape("Set by the assistant", .paths([Part(path: polygon(MarkerChipStyle.sparklePoints(for: slot)), stroked: true)]),
                                       fill: colours.solid(ItemColor(hex: "FFC400")), stroke: Stroke(paint: colours.solid(SVG.white), width: 0.5)))
        }
        return nodes
    }

    /// What a screen reader says of an item: "Task, 21 Sep to 4 Oct, 60% complete".
    private func describe(_ item: GanttItem) -> String {
        let format = Date.FormatStyle.dateTime.day().month(.abbreviated)
        let start = chart.date(forDay: item.startDay).formatted(format)
        // The last day worked, as a label's dates have it.
        let finish = chart.date(forDay: max(item.startDay, item.endDay.rounded(.up) - 1)).formatted(format)
        var parts = [item.kind.displayName, item.kind == .milestone || start == finish ? start : "\(start) to \(finish)"]
        if let rule = item.activeRecurrence { parts.append("repeats \(rule.text)") }
        if item.kind != .milestone, item.percentComplete > 0 { parts.append("\(Int(min(100, item.percentComplete).rounded()))% complete") }
        return parts.joined(separator: ", ")
    }

    // MARK: - Links

    private mutating func drawLink(_ link: Dependency, isCritical: Bool) {
        guard let from = chart.item(withID: link.fromID), let to = chart.item(withID: link.toID) else { return }
        let route = DependencyRoute.route(from: metrics.resolvedRect(for: from, in: chart), to: metrics.resolvedRect(for: to, in: chart), type: link.type)
        let color = isCritical ? CriticalPathAnalysis.highlightColor : theme.linkColor ?? SVG.gridGray
        let first = attachments[metrics.folding.shown(from.id)], last = attachments[metrics.folding.shown(to.id)]
        add(drawing.connector(
            "\(from.name) to \(to.name)", route: route,
            from: first.map { PPTXDrawing.End(shape: $0.shape, site: link.type.predecessorAnchor == .finish ? $0.right : $0.left) },
            to: last.map { PPTXDrawing.End(shape: $0.shape, site: link.type.successorAnchor == .finish ? $0.right : $0.left) },
            stroke: Stroke(paint: colours.solid(color), width: CGFloat(isCritical ? theme.linkWidth + 1 : theme.linkWidth), head: .triangle)))
    }

    // MARK: - Label column

    private mutating func drawLabelColumn(left: CGFloat, lanes: SwimlaneLayout?) {
        guard let layout = LabelColumnLayout(chart: chart, metrics: metrics) else { return }
        let paint = SVG.GridPaint(theme), family = layout.fontFamily
        let top = metrics.headerTop, bottom = metrics.gridTop + metrics.chartHeight, right = left + layout.width
        let subtle = colours.solid(theme.secondaryText ?? SVG.secondaryGray, opacity: SVG.secondaryTextOpacity)
        var nodes: [Node?] = []
        if let back = onSlide(rect(left, top, layout.width, bottom - top)) {
            nodes.append(drawing.shape("Page", .rect(back), fill: colours.pageFill, locked: true))
        }
        if let header = onSlide(rect(left, top, layout.width, metrics.headerHeight)) {
            nodes.append(drawing.shape("Header", .rect(header), fill: colours.solid(paint.header), locked: true))
        }
        if let lanes { nodes += laneBands(lanes, from: left, to: right) }
        for (column, offset) in zip(layout.columns, layout.columnOffsets) {
            nodes.append(label(column.title, x: left + offset + (column.leading ? LabelColumnLayout.padding : column.width - LabelColumnLayout.padding),
                               y: top + metrics.headerHeight / 2, size: layout.detailSize, bold: true, paint: subtle,
                               align: column.leading ? .leading : .trailing, family: family))
        }
        nodes.append(rules("Rows", (0...metrics.laneCount).map { across(metrics.yForLane($0), from: left, to: right) },
                           Stroke(paint: colours.solid(paint.line, opacity: 0.25 * paint.strength), width: 1)))
        for row in layout.rows {
            let y = metrics.yForRow(row.row) + metrics.rowHeight / 2
            nodes.append(label(layout.fittedName(row), x: left + LabelColumnLayout.padding + CGFloat(row.depth) * LabelColumnLayout.indent, y: y,
                               size: layout.nameSize, bold: row.isSummary, paint: colours.inkFill(), family: family, name: row.name))
            for (index, detail) in row.details.enumerated() {
                nodes.append(label(detail, x: left + layout.columnOffsets[index + 1] + layout.columns[index + 1].width - LabelColumnLayout.padding, y: y,
                                   size: layout.detailSize, paint: subtle, align: .trailing, family: family))
            }
        }
        nodes.append(rules("Edge", [(CGPoint(x: right, y: top), CGPoint(x: right, y: bottom))], Stroke(paint: colours.solid(gray(0), opacity: 0.18), width: 1)))
        add(drawing.group("Label Column", nodes.compactMap { $0 }, locked: true))
    }

    // MARK: - Timeline

    private mutating func drawTimeline() {
        guard chart.showsTimeline, metrics.timelineHeight > 0 else { return }
        let layout = TimelineLayout(chart: chart, axis: metrics.axis, visibleSpan: anchor.minX...max(anchor.minX, anchor.maxX))
        let critical = chart.showsCriticalPath ? chart.criticalPathAnalysis() : nil
        // The band is laid out from the top of the page, beneath any title.
        let down = metrics.timelineTop, titleSize = TimelineLayout.titleFontSize, nameSize = TimelineLayout.nameFontSize, dateSize = TimelineLayout.dateFontSize
        let gridGray = SVG.gridGray
        let subtle = colours.solid(theme.secondaryText ?? gridGray, opacity: SVG.secondaryTextOpacity)
        let halo = CriticalPathAnalysis.haloWidth, red = Stroke(paint: colours.solid(CriticalPathAnalysis.highlightColor), width: halo)
        var nodes: [Node?] = []
        if let band = onSlide(rect(0, down, metrics.contentWidth, layout.height)) {
            nodes.append(drawing.shape("Band", .rect(band), fill: colours.solid(gridGray, opacity: 0.05), locked: true))
        }
        nodes.append(rules("Edge", [across(down + layout.height, from: 0, to: metrics.contentWidth)], Stroke(paint: colours.solid(gridGray, opacity: 0.35), width: 1)))
        nodes.append(label(layout.title, x: layout.titleX, y: down + layout.titleY, size: titleSize, bold: true, paint: subtle))
        nodes.append(label(layout.span, x: layout.titleX + TimelineLayout.textWidth(layout.title, size: titleSize, weight: .semibold) + 10,
                           y: down + layout.titleY, size: titleSize, paint: subtle))
        nodes.append(drawing.shape("Track", .rounded(layout.backdrop.offsetBy(dx: 0, dy: down), 6), fill: colours.solid(gridGray, opacity: 0.12),
                                   stroke: Stroke(paint: colours.solid(gridGray, opacity: 0.3), width: 0.75), locked: true))
        if layout.isEmpty {
            nodes.append(label(TimelineLayout.emptyMessage, x: layout.titleX + 4, y: down + layout.backdrop.midY, size: nameSize,
                               paint: colours.solid(gridGray, opacity: SVG.tertiaryTextOpacity)))
        }
        for bar in layout.bars {
            let frame = bar.rect.offsetBy(dx: 0, dy: down)
            if critical?.isCritical(bar.id) ?? false {
                nodes.append(drawing.shape("\(bar.name) – critical", .rounded(frame.insetBy(dx: -halo, dy: -halo), 4 + halo), stroke: red, locked: true))
            }
            nodes.append(drawing.shape(bar.name, .rounded(frame, 4), fill: colours.solid(bar.color), locked: true))
            func ink(_ opacity: Double) -> String {
                guard bar.labelInside else { return colours.inkFill(opacity: opacity) }
                return colours.solid(TimelineLayout.prefersLightLabel(on: bar.color) ? SVG.white : gray(0), opacity: opacity)
            }
            nodes.append(label(bar.name, x: bar.labelX, y: down + bar.nameY, size: nameSize, bold: true, paint: ink(1)))
            nodes.append(label(bar.dates, x: bar.labelX, y: down + bar.dateY, size: dateSize, paint: ink(0.8)))
        }
        for milestone in layout.milestones {
            func diamond(_ size: CGFloat) -> PPTXDrawing.Geometry {
                .diamond(rect(milestone.center.x - size / 2, down + milestone.center.y - size / 2, size, size))
            }
            if critical?.isCritical(milestone.id) ?? false {
                nodes.append(drawing.shape("\(milestone.name) – critical", diamond(TimelineLayout.diamondSize + halo * 3), stroke: red, locked: true))
            }
            nodes.append(drawing.shape(milestone.name, diamond(TimelineLayout.diamondSize), fill: colours.solid(milestone.color), locked: true))
            nodes.append(label(milestone.name, x: milestone.labelX, y: down + milestone.nameY, size: nameSize, bold: true, paint: colours.inkFill()))
            nodes.append(label(milestone.date, x: milestone.labelX, y: down + milestone.dateY, size: dateSize, paint: subtle))
        }
        add(drawing.group("Timeline", nodes.compactMap { $0 }, locked: true))
    }

    // MARK: - Legend

    private mutating func drawLegend() {
        guard let legend = MarkerLegendLayout(chart: chart, metrics: metrics, visibleSpan: anchor.minX...max(anchor.minX, anchor.maxX)) else { return }
        let size = MarkerLegendLayout.fontSize, ink = colours.inkFill()
        var nodes: [Node?] = []
        // On the page's colour, so the grid's lines stop where it starts.
        if let band = onSlide(legend.band) {
            nodes.append(drawing.shape("Page", .rect(band), fill: colours.pageFill, locked: true))
        }
        nodes.append(rules("Edge", [across(legend.band.minY, from: legend.band.minX, to: legend.band.maxX)], Stroke(paint: colours.solid(gray(128), opacity: 0.35), width: 1)))
        nodes.append(label(legend.title, x: legend.titleOrigin.x, y: legend.titleOrigin.y, size: size, bold: true, paint: ink))
        if let title = legend.ruleTitle {
            nodes.append(label(title.text, x: title.origin.x, y: title.origin.y, size: size, bold: true, paint: ink))
        }
        for entry in legend.ruleEntries {
            nodes.append(drawing.shape(entry.label, .rounded(entry.swatch, 3), fill: colours.solid(entry.color),
                                       stroke: Stroke(paint: colours.solid(entry.color.boxBorder), width: 0.5), locked: true))
            nodes.append(label(entry.label, x: entry.textOrigin.x, y: entry.textOrigin.y, size: size, paint: ink))
        }
        for line in legend.lines {
            nodes += chip(line.marker, in: line.chip)
            nodes.append(label(line.text, x: line.textOrigin.x, y: line.textOrigin.y, size: size, paint: ink))
        }
        add(drawing.group("Legend", nodes.compactMap { $0 }, locked: true))
    }

    // MARK: - Resource utilisation graph

    private mutating func drawResourceGraph() {
        guard let utilization = chart.resourceUtilization(for: metrics),
              let geometry = ResourceGraphGeometry(metrics: metrics, utilization: utilization, visibleSpan: anchor.minX...max(anchor.minX, anchor.maxX))
        else { return }
        let paint = SVG.GridPaint(graphOf: theme), size = ResourceGraphGeometry.labelFontSize
        let text = colours.solid(paint.text, opacity: paint.textOpacity(SVG.secondaryTextOpacity)), red = colours.solid(SVG.overAllocationRed)
        let band = geometry.band, plot = geometry.plot
        var nodes: [Node?] = []
        if let shown = onSlide(band) {
            nodes.append(drawing.shape("Band", .rect(shown), fill: colours.solid(paint.line, opacity: 0.05), locked: true))
        }
        nodes.append(rules("Edge", [across(band.minY, from: band.minX, to: band.maxX)], Stroke(paint: colours.solid(paint.line, opacity: 0.35 * paint.strength), width: 1)))

        // The title, the busiest day, and whose colour is whose.
        let y = band.minY + ResourceGraphGeometry.titleHeight / 2, title = "Resource Utilisation (\(utilization.unit.axisTitle))"
        var x = geometry.titleX
        nodes.append(label(title, x: x, y: y, size: size, bold: true, paint: text))
        x += ResourceGraphGeometry.textWidth(title, size: size, weight: .semibold) + 10
        if !utilization.isEmpty {
            nodes.append(label(utilization.peakSummary, x: x, y: y, size: size, paint: utilization.hasOverAllocation ? red : text))
            x += ResourceGraphGeometry.textWidth(utilization.peakSummary, size: size) + 12
        }
        for entry in utilization.legend {
            let width = 9 + ResourceGraphGeometry.textWidth(entry.name, size: size)
            guard x + width <= geometry.titleTrailingLimit else { break }
            nodes.append(drawing.shape(entry.name, .rounded(rect(x, y - 3, 6, 6), 1.5), fill: colours.solid(entry.color), locked: true))
            nodes.append(label(entry.name, x: x + 9, y: y, size: size, paint: text))
            x += width + 9
        }
        defer { add(drawing.group("Resource Utilisation", nodes.compactMap { $0 }, locked: true)) }
        guard !utilization.isEmpty else {
            nodes.append(label("No resources allocated", x: geometry.titleX, y: plot.midY, size: size,
                               paint: colours.solid(paint.text, opacity: paint.textOpacity(SVG.tertiaryTextOpacity))))
            return
        }

        nodes.append(rules("Levels", geometry.gridValues.map { across(geometry.y(for: $0), from: plot.minX, to: plot.maxX) },
                           Stroke(paint: colours.solid(paint.line, opacity: 0.18 * paint.strength), width: 0.5)))
        nodes.append(rules("Base", [across(plot.maxY, from: plot.minX, to: plot.maxX)],
                           Stroke(paint: colours.solid(paint.line, opacity: 0.4 * paint.strength), width: 0.75)))

        // Each resource's bars are one shape, and everything over what they
        // can do another.
        var bars: [UUID: [CGRect]] = [:], over: [CGRect] = []
        for day in utilization.days where !metrics.axis.isHidden(day.day) {
            var running = 0.0
            for segment in day.segments {
                let top = running + segment.demand
                if let shown = onSlide(geometry.segmentRect(day: day.day, from: running, to: top, metrics: metrics)) {
                    bars[segment.resourceID, default: []].append(shown)
                    if segment.isOverallocated, let excess = onSlide(geometry.segmentRect(day: day.day, from: top - segment.excess, to: top, metrics: metrics)) {
                        over.append(excess)
                    }
                }
                running = top
            }
        }
        for entry in utilization.legend {
            guard let rects = bars[entry.resourceID] else { continue }
            nodes.append(drawing.shape("\(entry.name) – days", .paths([Part(path: area(rects))]), fill: colours.solid(entry.color, opacity: 0.85), locked: true))
        }
        if !over.isEmpty {
            let hatch = CGMutablePath()
            for line in over.flatMap({ ResourceGraphGeometry.hatchLines(in: $0) }) { hatch.addLines(between: [line.start, line.end]) }
            nodes.append(drawing.shape("Over capacity", .paths([Part(path: area(over), filled: false, stroked: true), Part(path: hatch, filled: false, stroked: true)]),
                                       stroke: Stroke(paint: colours.solid(SVG.overAllocationRed, opacity: 0.9), width: 0.75), locked: true))
        }

        if utilization.peakCapacity > 0 {
            var points: [CGPoint] = []
            for day in utilization.days {
                let left = max(page.minX, metrics.xForDay(Double(day.day))), right = min(page.maxX, metrics.xForDay(Double(day.day + 1)))
                guard right > left else { continue }
                let y = geometry.y(for: day.capacity)
                points += [CGPoint(x: left, y: y), CGPoint(x: right, y: y)]
            }
            if points.count > 1 {
                nodes.append(drawing.shape("Capacity", .paths([Part(path: polygon(points, closed: false), filled: false, stroked: true)]),
                                           stroke: Stroke(paint: colours.solid(SVG.capacityOrange, opacity: 0.8), width: 1, dash: [3, 2]), locked: true))
            }
        }
        for value in geometry.gridValues {
            let text = utilization.unit.label(for: value), back = geometry.axisLabelBackdrop(for: text, value: value)
            nodes.append(drawing.shape("Level", .rounded(back, 2), fill: colours.pageFill(opacity: 0.75), locked: true))
            nodes.append(label(text, x: back.minX + ResourceGraphGeometry.axisLabelPadding, y: back.midY, size: size,
                               paint: colours.solid(paint.text, opacity: paint.textOpacity(SVG.secondaryTextOpacity))))
        }
    }
}
