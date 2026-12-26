import SwiftUI

/// What the canvas is showing, shared between the canvas and the
/// navigator above it: the canvas publishes the part of the page in
/// view, and the navigator asks for it to move. Owned by `ContentView`,
/// which is the one place both views hang off.
///
/// A scroll is asked for rather than performed, since only the canvas
/// holds its scroll view's `ScrollPosition`: the navigator sets
/// `requestedOrigin`, and the canvas acts on the change and clears it.
@Observable
final class CanvasViewport {
    /// The visible part of the page, in page ("canvas") coordinates.
    /// Can run past the page's edges, since the page floats in a margin.
    var visibleRect: CGRect = .zero
    /// A page-coordinate top-left corner the canvas should scroll to.
    var requestedOrigin: CGPoint?
    /// Asks the canvas to take the keyboard, which it clears once it has.
    var wantsFocus = false
}

/// The navigator strip, pinned between the tabs and the canvas:
/// the whole chart shrunk to fit the window, with a box marking the part
/// of it on screen. Dragging the box, or clicking anywhere in the strip,
/// scrolls the canvas there — the quick way around a chart too long to
/// see at any legible zoom.
///
/// Unlike the timeline band this is window furniture, not page: it
/// never appears on the clipboard or on paper, and whether it's showing
/// is a preference rather than something saved with the file.
///
/// It maps the page's full scrollable extent onto the strip, each axis
/// on its own scale, so the box always covers exactly the share of the
/// page that's visible, in both directions. Items are drawn in their
/// rows at that scale: a coarse outline of the plan's shape, not a
/// legible copy of it.
struct NavigatorView: View {
    let chart: ChartModel
    let metrics: ChartMetrics
    let viewport: CanvasViewport
    /// Zooms horizontally to a new zoom, keeping the day at the viewport's
    /// left edge (`keepingLeft`) or right edge where it is.
    var onZoom: (_ zoom: CGFloat, _ keepingLeft: Bool) -> Void = { _, _ in }
    /// The zoom's own limits.
    var zoomRange: ClosedRange<CGFloat> = 0.05...3

    /// How near the box's left or right edge (in strip points) a drag has
    /// to start to zoom rather than scroll.
    static let edgeGrab: CGFloat = 4

    /// The zoom a drag of the box's edge asks for: the box's width is the
    /// share of the page in view, which shrinks as the zoom grows.
    static func zoom(from oldZoom: CGFloat, oldBoxWidth: CGFloat, newBoxWidth: CGFloat,
                     range: ClosedRange<CGFloat>) -> CGFloat {
        min(range.upperBound, max(range.lowerBound, oldZoom * oldBoxWidth / max(newBoxWidth, 4)))
    }

    /// An edge of the box being dragged: which, and where it's got to.
    private struct EdgeDrag {
        var left: Bool
        var x: CGFloat
    }
    @State private var edgeDrag: EdgeDrag?
    @State private var showsResizeCursor = false

    static let height: CGFloat = 92
    private static let scaleHeight: CGFloat = 16
    private static let inset: CGFloat = 8

    /// Where inside the box the drag grabbed it, so dragging moves the
    /// box by the cursor's travel instead of snapping its centre to the
    /// cursor. Nil when the drag started outside the box, which recentres
    /// it on the click first, so a click jumps there.
    @State private var grabOffset: CGSize?

    var body: some View {
        GeometryReader { proxy in
            let map = NavigatorMap(metrics: metrics,
                                   area: CGRect(x: Self.inset, y: Self.scaleHeight,
                                                width: max(1, proxy.size.width - Self.inset * 2),
                                                height: max(1, proxy.size.height - Self.scaleHeight - 6)))
            Canvas { context, _ in
                drawPage(in: &context, map: map)
                drawScale(in: &context, map: map)
                drawMap(in: &context, map: map)
                drawViewport(in: &context, map: map)
            }
            .contentShape(Rectangle())
            .gesture(DragGesture(minimumDistance: 0)
                .onChanged { value in
                    let box = map.rect(forPage: viewport.visibleRect)
                    if edgeDrag == nil, grabOffset == nil, let left = edge(of: box, at: value.startLocation) {
                        edgeDrag = EdgeDrag(left: left, x: value.location.x)
                    }
                    if edgeDrag != nil {
                        edgeDrag?.x = value.location.x
                    } else {
                        drag(to: value.location, from: value.startLocation, map: map)
                    }
                }
                .onEnded { value in
                    grabOffset = nil
                    guard let drag = edgeDrag else { return }
                    edgeDrag = nil
                    let box = map.rect(forPage: viewport.visibleRect)
                    let newWidth = drag.left ? box.maxX - value.location.x : value.location.x - box.minX
                    onZoom(Self.zoom(from: metrics.dayWidth / ChartMetrics.referenceDayWidth, oldBoxWidth: box.width, newBoxWidth: newWidth, range: zoomRange),
                           !drag.left)
                })
            .onContinuousHover { phase in
                let box = map.rect(forPage: viewport.visibleRect)
                var near = false
                if case .active(let location) = phase { near = edge(of: box, at: location) != nil }
                guard near != showsResizeCursor else { return }
                showsResizeCursor = near
                if near { PlatformCursor.pushResizeLeftRight() } else { PlatformCursor.pop() }
            }
            .overlay {
                // The edge being dragged, where the box's side will land.
                if let edgeDrag {
                    let box = map.rect(forPage: viewport.visibleRect)
                    let minX = edgeDrag.left ? min(edgeDrag.x, box.maxX - 4) : box.minX
                    let maxX = edgeDrag.left ? box.maxX : max(edgeDrag.x, box.minX + 4)
                    Rectangle()
                        .strokeBorder(Color.accentColor, style: StrokeStyle(lineWidth: 1.5, dash: [3, 2]))
                        .frame(width: maxX - minX, height: box.height)
                        .position(x: (minX + maxX) / 2, y: box.midY)
                        .allowsHitTesting(false)
                }
            }
        }
        .frame(height: Self.height)
        .background(.background.secondary)
        .overlay(alignment: .bottom) { Divider() }
        .accessibilityIdentifier("navigator")
    }

    // MARK: Interaction

    /// Whether `point` is on the box's left edge (true), its right (false),
    /// or neither.
    private func edge(of box: CGRect, at point: CGPoint) -> Bool? {
        guard point.y >= box.minY - Self.edgeGrab, point.y <= box.maxY + Self.edgeGrab else { return nil }
        if abs(point.x - box.minX) <= Self.edgeGrab { return true }
        if abs(point.x - box.maxX) <= Self.edgeGrab { return false }
        return nil
    }

    private func drag(to location: CGPoint, from start: CGPoint, map: NavigatorMap) {
        let box = map.rect(forPage: viewport.visibleRect)
        if grabOffset == nil {
            grabOffset = box.contains(start)
                ? CGSize(width: start.x - box.midX, height: start.y - box.midY)
                : .zero
        }
        let offset = grabOffset ?? .zero
        let center = map.pagePoint(for: CGPoint(x: location.x - offset.width, y: location.y - offset.height))
        let visible = viewport.visibleRect.size
        let maxX = max(0, metrics.contentWidth - visible.width)
        let maxY = max(0, metrics.contentHeight - visible.height)
        let origin = CGPoint(x: min(max(0, center.x - visible.width / 2), maxX),
                             y: min(max(0, center.y - visible.height / 2), maxY))
        viewport.requestedOrigin = origin
    }

    // MARK: Drawing

    /// Month boundaries and names across the top, thinning to every
    /// quarter, then every year, as the strip gets too crowded to label
    /// each one — the same coarsening the page's own header does as it
    /// zooms out.
    /// The strip itself is window chrome, but the miniature page inside it
    /// is a picture of the page, so it takes the theme's page colour.
    /// Classic leaves the page unset and the strip shows through, as before.
    private func drawPage(in context: inout GraphicsContext, map: NavigatorMap) {
        guard let page = chart.theme.pageBackground else { return }
        context.fill(Path(roundedRect: map.area, cornerRadius: 2), with: .color(page.color))
    }

    /// Whether the miniature page is dark enough that the viewport box
    /// needs a light outline to stand out on it.
    private var pageIsDark: Bool { (chart.theme.pageBackground?.luminance ?? 1) < 0.5 }

    private func drawScale(in context: inout GraphicsContext, map: NavigatorMap) {
        let calendar = Calendar.current
        // A month's width: about 21.7 columns with weekends folded away.
        let monthWidth = map.xScale * metrics.dayWidth * (metrics.hidesWeekends ? 21.7 : 30.4)
        let step = monthWidth >= 44 ? 1 : (monthWidth * 3 >= 44 ? 3 : 12)
        var date = calendar.date(from: calendar.dateComponents([.year, .month], from: chart.projectStart)) ?? chart.projectStart
        let lastDay = Double(metrics.dayCount)
        var isFirstLabel = true
        while true {
            let day = chart.day(for: date)
            guard day <= lastDay else { break }
            let month = calendar.component(.month, from: date)
            if day >= 0, (month - 1) % step == 0 {
                let x = map.x(forPage: metrics.xForDay(day))
                // Chrome grey above the page, the theme's grid colour on it.
                var tick = Path()
                tick.move(to: CGPoint(x: x, y: 3))
                tick.addLine(to: CGPoint(x: x, y: map.area.minY))
                context.stroke(tick, with: .color(.gray.opacity(0.18)), lineWidth: 0.5)
                var onPage = Path()
                onPage.move(to: CGPoint(x: x, y: map.area.minY))
                onPage.addLine(to: CGPoint(x: x, y: map.area.maxY))
                context.stroke(onPage, with: .color((chart.theme.gridColor?.color ?? .gray).opacity(0.18 * chart.theme.gridStrength)),
                               lineWidth: 0.5)
                // The year only where it changes (and on the first
                // label), so "Oct" reads as a month and not as "Oct 26"
                // the date.
                let label: String
                if step == 12 {
                    label = date.formatted(.dateTime.year())
                } else if month == 1 || isFirstLabel {
                    label = date.formatted(.dateTime.month(.abbreviated).year())
                } else {
                    label = date.formatted(.dateTime.month(.abbreviated))
                }
                isFirstLabel = false
                context.draw(Text(label).font(.system(size: 9)).foregroundStyle(.secondary),
                             at: CGPoint(x: x + 3, y: Self.scaleHeight / 2), anchor: .leading)
            }
            guard let next = calendar.date(byAdding: .month, value: 1, to: date) else { break }
            date = next
        }
    }

    private func drawMap(in context: inout GraphicsContext, map: NavigatorMap) {
        // The project's own span, so its start and end read at a glance
        // against the padding the page carries past them.
        let span = map.rect(forPage: CGRect(x: 0, y: metrics.gridTop,
                                            width: metrics.xForDay(chart.projectDurationDays),
                                            height: metrics.chartHeight))
        context.fill(Path(roundedRect: span, cornerRadius: 2), with: .color(.gray.opacity(0.08)))

        for block in SwimlaneLayout(chart: chart, metrics: metrics)?.blocks ?? [] {
            let band = map.rect(forPage: CGRect(x: 0, y: block.rect.minY, width: metrics.xForDay(chart.projectDurationDays),
                                                height: block.rect.height))
            let heading = map.rect(forPage: block.rect)
            context.fill(Path(band), with: .color(block.color.color.opacity(SwimlaneLayout.tint * 2)))
            context.fill(Path(heading), with: .color(block.color.color.opacity(0.7)))
        }

        let laneHeight = max(1.5, metrics.rowHeight * map.yScale * 0.6)
        let shown = chart.items.filter { $0.kind.canShowOnTimeline && !metrics.folding.isHidden($0.id) }
        for item in shown.flatMap({ chart.occurrences(of: $0) }) {
            let midY = map.y(forPage: metrics.yForRow(item.row) + metrics.rowHeight / 2)
            switch item.kind {
            case .milestone:
                let size = max(4, laneHeight + 1)
                context.fill(TimelineLayer.diamondPath(center: CGPoint(x: map.x(forPage: metrics.xForDay(item.startDay)), y: midY),
                                                       size: size),
                             with: .color(item.color.color))
            default:
                let minX = map.x(forPage: metrics.xForDay(item.startDay))
                let maxX = map.x(forPage: metrics.xForDay(item.endDay))
                let height = item.kind == .summary ? max(1.5, laneHeight * 0.5) : laneHeight
                let bar = CGRect(x: minX, y: midY - height / 2, width: max(1.5, maxX - minX), height: height)
                context.fill(Path(roundedRect: bar, cornerRadius: min(1.5, height / 2)),
                             with: .color(item.kind == .summary ? (chart.theme.pageInk?.color ?? Color.primary).opacity(0.55)
                                                                : item.color.color))
            }
        }

        let todayDay = chart.day(for: .now)
        if todayDay >= 0 && todayDay <= chart.projectDurationDays {
            let x = map.x(forPage: metrics.xForDay(todayDay))
            var line = Path()
            line.move(to: CGPoint(x: x, y: map.area.minY))
            line.addLine(to: CGPoint(x: x, y: map.area.maxY))
            context.stroke(line, with: .color(chart.theme.todayLine?.color ?? .red), style: StrokeStyle(lineWidth: 1, dash: [2, 2]))
        }
    }

    private func drawViewport(in context: inout GraphicsContext, map: NavigatorMap) {
        guard viewport.visibleRect.width > 0 else { return }
        let box = map.rect(forPage: viewport.visibleRect).intersection(map.area)
        guard !box.isNull else { return }
        let shape = Path(roundedRect: box, cornerRadius: 3)
        context.fill(shape, with: .color(.accentColor.opacity(0.12)))
        // The accent alone sinks into a dark page, so a light outline
        // sits under it there.
        if pageIsDark {
            context.stroke(shape, with: .color(.white.opacity(0.85)), lineWidth: 3.5)
        }
        context.stroke(shape, with: .color(.accentColor), lineWidth: 1.5)
    }
}

/// The mapping between page coordinates and the navigator strip.
struct NavigatorMap {
    let area: CGRect
    let xScale: CGFloat
    let yScale: CGFloat

    init(metrics: ChartMetrics, area: CGRect) {
        self.area = area
        xScale = area.width / max(1, metrics.contentWidth)
        yScale = area.height / max(1, metrics.contentHeight)
    }

    func x(forPage x: CGFloat) -> CGFloat { area.minX + x * xScale }
    func y(forPage y: CGFloat) -> CGFloat { area.minY + y * yScale }

    func rect(forPage rect: CGRect) -> CGRect {
        CGRect(x: x(forPage: rect.minX), y: y(forPage: rect.minY),
               width: rect.width * xScale, height: rect.height * yScale)
    }

    func pagePoint(for point: CGPoint) -> CGPoint {
        CGPoint(x: (point.x - area.minX) / xScale, y: (point.y - area.minY) / yScale)
    }
}
