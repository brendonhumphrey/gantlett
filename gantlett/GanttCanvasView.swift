import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif
import UniformTypeIdentifiers

/// What is currently selected on the chart.
enum ChartSelection: Equatable, Hashable {
    /// One or more canvas objects (task/milestone/timeBar/text). A single
    /// selected object is simply a one-element set.
    case items(Set<UUID>)
    case dependency(UUID)
    /// A swimlane, by its heading (see `Swimlane`).
    case swimlane(UUID)
    /// A resource picked in the resources palette. Not a canvas object at
    /// all — nothing on the chart highlights — but it routes the
    /// inspector to that resource's own editor, which is where a
    /// resource's name, availability, and work calendar are edited.
    case resource(UUID)
    /// A marker picked in the markers palette: like a resource, not on the
    /// canvas, but it routes the inspector to the marker's definition.
    case marker(UUID)
    /// The chart background itself, exposing project-wide attributes.
    case background
}

extension ChartSelection {
    /// The selection as `chart` stands: without what's no longer there, and
    /// what a filter hides, and with a collapsed summary in place of anything
    /// it hides. Nil when nothing is left of it.
    func asSeen(in chart: ChartModel) -> ChartSelection? {
        let folding = Folding(chart)
        switch self {
        case .items(let ids):
            let known = Set(chart.items.map(\.id))
            let seen = Set(ids.filter { known.contains($0) && !folding.filteredOut.contains($0) }.map(folding.shown))
            return seen.isEmpty ? nil : .items(seen)
        case .dependency(let id):
            return chart.dependencies.contains { $0.id == id && folding.showsLink($0) } ? self : nil
        case .swimlane(let id):
            return chart.swimlane(withID: id) == nil ? nil : self
        default:
            return self
        }
    }
}

/// Which border of a selected object's bounding box is being dragged to
/// resize it.
enum ResizeEdge {
    case left, right, top, bottom

    /// Used only to build a stable accessibility identifier for UI tests.
    var name: String {
        switch self {
        case .left: "left"
        case .right: "right"
        case .top: "top"
        case .bottom: "bottom"
        }
    }
}

/// Which corner of a selected object's bounding box is being dragged to
/// resize it. Corners resize both axes at once (whichever axes the
/// object's kind actually supports), unlike a single-edge handle.
enum ResizeCorner: CaseIterable, Hashable {
    case topLeft, topRight, bottomLeft, bottomRight

    var horizontalEdge: ResizeEdge { self == .topLeft || self == .bottomLeft ? .left : .right }
    var verticalEdge: ResizeEdge { self == .topLeft || self == .topRight ? .top : .bottom }
}

/// A change to one or both axes of a resizable object's bounding box:
/// just one when dragging an edge handle, both at once when dragging a
/// corner handle.
struct ResizeChange {
    var horizontal: (edge: ResizeEdge, delta: CGFloat)?
    var vertical: (edge: ResizeEdge, delta: CGFloat)?
}

/// A rounded speech-bubble with a small tail, used for callouts. The
/// body always fills the full `rect`; the tail is a second, independent
/// closed subpath hanging off its bottom edge, so it can point anywhere
/// — not just straight down — without needing to carve a notch out of
/// the body first. Sharing one `Path`/`Shape` for both (rather than
/// drawing the tail as a separate overlay) is what makes a plain
/// `.fill()`/`.stroke()` render them as one seamless shape.
struct CalloutShape: Shape {
    /// Where the tail's tip sits, as a point offset from its fixed base
    /// on the body's bottom edge — see `GanttItem.resolvedCalloutTailTip`.
    var tailTip: CGSize = CGSize(width: 0, height: 8)

    func path(in rect: CGRect) -> Path {
        let tailWidth: CGFloat = 10
        var path = Path(roundedRect: rect, cornerRadius: 8)
        let tailBaseX = rect.minX + GanttItem.calloutTailBaseInset
        let baseY = rect.maxY
        let tip = CGPoint(x: tailBaseX + tailTip.width, y: baseY + tailTip.height)
        path.move(to: CGPoint(x: tailBaseX - tailWidth / 2, y: baseY))
        path.addLine(to: tip)
        path.addLine(to: CGPoint(x: tailBaseX + tailWidth / 2, y: baseY))
        path.closeSubpath()
        return path
    }
}

/// A milestone in its theme's shape (see `ThemeGeometry.milestone`).
struct MilestoneShape: Shape {
    let style: MilestoneStyle

    func path(in rect: CGRect) -> Path {
        Path { $0.addLines(ThemeGeometry.milestone(style, in: rect)); $0.closeSubpath() }
    }
}

/// A summary bar in its theme's style (see `ThemeGeometry.summary`):
/// by default the bracket, a flat top with a short downward tick at each
/// end, the conventional Gantt idiom for a bar that rolls up children.
struct SummaryShape: Shape {
    let style: SummaryStyle

    func path(in rect: CGRect) -> Path {
        Path { $0.addLines(ThemeGeometry.summary(style, in: rect)); $0.closeSubpath() }
    }
}

/// A straight shaft with a chevron head, used for arrows. Drawn near the
/// bottom of `rect` rather than through its vertical center, leaving
/// headroom above for the item's name label — both the shaft and the
/// label live inside the same (possibly rotated) frame, so they swing
/// together as one rigid unit when the arrow is rotated.
struct ArrowShape: Shape {
    func path(in rect: CGRect) -> Path {
        var path = Path()
        let y = rect.maxY - 6
        let headLength = min(14, rect.width * 0.5)
        let headSpread: CGFloat = 8
        path.move(to: CGPoint(x: rect.minX, y: y))
        path.addLine(to: CGPoint(x: rect.maxX, y: y))
        path.move(to: CGPoint(x: rect.maxX - headLength, y: y - headSpread / 2))
        path.addLine(to: CGPoint(x: rect.maxX, y: y))
        path.addLine(to: CGPoint(x: rect.maxX - headLength, y: y + headSpread / 2))
        return path
    }
}

/// A box as the canvas and the palette's drag preview draw it: its fill,
/// solid or blending to its gradient's colour and faded by its opacity,
/// and its outline at full strength, centred on its edge (see docs/spec/boxes.md). `SVGChartRenderer.boxElement` draws the same.
struct BoxShapeView: View {
    let item: GanttItem

    var body: some View {
        Rectangle()
            .fill(fill)
            .overlay {
                if item.lineWeight > 0 {
                    Rectangle().stroke(item.boxOutlineColor.color, lineWidth: CGFloat(item.lineWeight))
                }
            }
            .contentShape(hitShape)
    }

    /// Where a click lands on it: anywhere, or, with no fill, only near
    /// its outline, so what it frames stays clickable and a marquee can
    /// start inside it.
    private var hitShape: AnyShape {
        item.isFilled
            ? AnyShape(Rectangle())
            : AnyShape(Rectangle().stroke(lineWidth: max(CGFloat(item.lineWeight), GanttItem.boxOutlineHitWidth)))
    }

    private var fill: AnyShapeStyle {
        guard item.isFilled else { return AnyShapeStyle(Color.clear) }
        guard let gradient = item.gradient else { return AnyShapeStyle(item.color.color) }
        var end = gradient.color
        end.opacity = item.color.opacity
        let (start, finish) = gradient.unitEndpoints
        return AnyShapeStyle(LinearGradient(colors: [item.color.color, end.color],
                                            startPoint: UnitPoint(x: start.x, y: start.y),
                                            endPoint: UnitPoint(x: finish.x, y: finish.y)))
    }
}

/// Receives a palette drag (a plain `String` — the dragged
/// `PrimitiveKind`'s raw value, per `PaletteEntry.draggable`), reporting
/// its live location via `onHover` so the canvas can light up the group
/// or the item it would land in, and decoding the actual payload asynchronously via
/// `NSItemProvider` (the lower-level counterpart to `.dropDestination`'s
/// `Transferable`-based decoding) — once as soon as the drag enters, via
/// `onPayloadDecoded`, so `onHover` knows whether it's looking at a new
/// object or a resource being dragged
/// onto a task to allocate it — and again when the drag is released.
private struct PaletteDropDelegate: DropDelegate {
    var onHover: (CGPoint?) -> Void
    var onPayloadDecoded: (PaletteDragPayload) -> Void
    var onExit: () -> Void
    var onPerform: (String, CGPoint) -> Bool

    func dropEntered(info: DropInfo) {
        onHover(info.location)
        if let provider = info.itemProviders(for: [.text]).first {
            provider.loadObject(ofClass: NSString.self) { reading, _ in
                guard let raw = reading as? String, let payload = PaletteDragPayload(rawValue: raw) else { return }
                DispatchQueue.main.async { onPayloadDecoded(payload) }
            }
        }
    }

    func dropUpdated(info: DropInfo) -> DropProposal? {
        onHover(info.location)
        return DropProposal(operation: .copy)
    }

    func dropExited(info: DropInfo) {
        onHover(nil)
        onExit()
    }

    func performDrop(info: DropInfo) -> Bool {
        let location = info.location
        onHover(nil)
        onExit()
        guard let provider = info.itemProviders(for: [.text]).first else { return false }
        provider.loadObject(ofClass: NSString.self) { reading, _ in
            guard let raw = reading as? String else { return }
            DispatchQueue.main.async {
                _ = onPerform(raw, location)
            }
        }
        return true
    }
}

/// The zoomable, scrollable Gantt canvas.
struct GanttCanvasView: View {
    @Binding var chart: ChartModel
    @Binding var selection: ChartSelection?
    @Binding var zoom: CGFloat
    /// Independent vertical scale for row height, decoupled from `zoom` so
    /// rows (and the text/callout/text box content that lives in them) can
    /// stay large and readable while zooming out horizontally to fit a
    /// long project's full timeline.
    @Binding var rowScale: CGFloat
    /// Whether every annotation's line to what it's glued to is drawn,
    /// rather than only those that matter just now (see `anchorLines`).
    @Binding var showAnchorLines: Bool
    /// Invoked once a pinch-to-zoom gesture releases, so the caller can
    /// persist the settled `zoom` value — mirrors how other continuous
    /// gestures (drag, marquee) only commit once, at the end, rather
    /// than on every intermediate frame.
    var onZoomSettled: () -> Void = {}
    /// Shared with the navigator strip (see `NavigatorView`): this view
    /// publishes the part of the page in view there, and scrolls to any
    /// origin the navigator asks for. Nil when nothing is listening.
    var viewport: CanvasViewport? = nil
    /// A palette double-click to add (see `insertItem(kind:)`).
    var insertRequest: Binding<InsertRequest?> = .constant(nil)
    /// Where GitLab has things, while a list about them is open.
    var gitLabOutlines: [GitLab.Outline] = []
    @Environment(\.undoManager) private var undoManager

    @State private var moveState: MoveState?
    @State private var resizeState: ResizeState?
    /// A marker chip's tooltip while the pointer rests on one.
    @State private var chipTip: ChipTip?
    @State private var rotateState: RotateState?
    @State private var calloutTailDragState: CalloutTailDragState?
    @State private var connectState: ConnectState?
    @State private var marqueeState: MarqueeState?
    @State private var swimlaneDrag: SwimlaneDrag?
    @State private var pinchBaseZoom: CGFloat?
    @State private var scrollPosition = ScrollPosition()
    /// The currently visible region of the canvas, in content coordinates.
    /// Kept in sync via `.onScrollGeometryChange` and used to auto-scroll
    /// while dragging/resizing an item near or past an edge.
    ///
    /// Kept in a plain box rather than `@State`: it changes on every frame
    /// of a scroll but is only read by the gesture handlers, never while
    /// drawing, and as view state each of those frames re-ran the whole
    /// canvas body.
    @State private var scrollGeometry = ScrollGeometryBox()
    private var visibleRect: CGRect { scrollGeometry.visibleRect }
    /// `visibleRect` translated into the page's own "canvas" coordinate
    /// space. `onScrollGeometryChange` reports the visible rect in the
    /// scroll view's content space, which includes the `pageMargin`
    /// wrapped around the page, so every consumer of the visible region
    /// (auto-scroll math below) must shift by that same margin to line
    /// up with `metrics.rect(for:)`, which is page-relative.
    private var canvasVisibleRect: CGRect {
        visibleRect.offsetBy(dx: -leadingMargin, dy: -Self.pageMargin)
    }

    /// The label column, when the chart shows one (see `LabelColumnLayout`).
    private var labelColumn: LabelColumnLayout? {
        LabelColumnLayout(chart: chart, metrics: metrics)
    }

    /// The swimlanes' bands and headings, following a drag.
    private var swimlaneLayout: SwimlaneLayout? {
        SwimlaneLayout(chart: livePreview?.chart ?? chart, metrics: livePreview?.metrics ?? metrics)
    }

    /// The workspace to the page's left.
    private var leadingMargin: CGFloat { Self.pageMargin }
    /// The item currently under the mouse, if any — a single source of
    /// truth computed from one continuous-hover stream over the whole
    /// canvas (see `body`), rather than each item tracking its own
    /// `.onHover`. A previous per-item-`.onHover` design could get stuck
    /// visibly "hovering" forever whenever a view moved out from under a
    /// stationary cursor (e.g. a palette drop landing right under it)
    /// without a fresh mouse-move event to reset it; recomputing this
    /// fresh from the live cursor location on every hover update avoids
    /// that entirely.
    ///
    /// Held outside the canvas's own state (see `HoverState`) so that a
    /// hover change redraws only the two items involved.
    @State private var hover = HoverState()

    /// What a palette drag currently over the canvas is carrying,
    /// decoded asynchronously as soon as it enters (see
    /// `PaletteDropDelegate`). `nil` both before that decode resolves
    /// and once the drag ends.
    @State private var draggedPalettePayload: PaletteDragPayload?

    /// The summary a dragged task or milestone from the palette would join
    /// if released now, and where the pointer is.
    @State private var paletteGroup: PaletteGroup?

    struct PaletteGroup: Equatable {
        var summaryID: UUID
        var location: CGPoint
    }

    /// The group whose region is flashing, having just been added to.
    @State private var flash: GroupFlash?

    struct GroupFlash: Equatable {
        var summaryID: UUID
        var id = UUID()
    }

    /// The task a dragged resource would be allocated to if released
    /// now (see `resourceDropTarget(atLocation:)`); nil otherwise. The
    /// resource counterpart of `paletteGroup`, and cleared by the same
    /// self-healing hover rule — see `body`'s `onContinuousHover`.
    @State private var resourceDropTargetID: UUID?

    /// The item currently being renamed in place, if any, and the text
    /// it's being edited to. Held here rather than inside `ItemNodeView`
    /// so a plain keystroke on the selected item (see `pageContent`'s
    /// `.onKeyPress`) can kick off editing from outside that item's own
    /// view — draw.io-style: click selects, typing replaces the label
    /// outright, double click edits with the existing label selected.
    @State private var editingItemID: UUID?
    @State private var editingText: String = ""
    /// Set only for the double-click entry path, and consumed the moment
    /// the field actually gains focus (see the `isRenameFieldFocused`
    /// `onChange` in `pageContent`).
    @State private var selectAllOnEditFocus = false
    @FocusState private var isRenameFieldFocused: Bool
    /// The canvas's own keyboard focus, given to it whenever an object
    /// arrives, so typing names the new object at once.
    @FocusState private var isCanvasFocused: Bool

    struct MoveState {
        /// Every item being dragged together (the whole multi-selection
        /// if the dragged item is a member of it, else just that item,
        /// expanded to include any summary tasks' descendants — see
        /// `expandedWithDescendants`).
        var itemIDs: Set<UUID>
        /// Every task/milestone connected to `itemIDs` via a dependency,
        /// in either direction, that rides along in time (but keeps its
        /// own row) while the drag is live.
        var connectedIDs: Set<UUID>
        /// How far the pointer has gone, raw: what auto-scroll follows.
        var translation: CGSize
        /// The objects in hand, and the one of them under the pointer, which
        /// decides what group they go into.
        var dragged: Set<UUID>
        var primary: UUID
        /// Where the move lands, in whole days and rows as seen (see
        /// `SmartGuides.snap`). The live preview and `commitMove` both
        /// place items with it, so what's shown is what drops.
        var days: Int = 0
        var rows: Int = 0
        /// The chart as letting go now would leave it.
        var preview: MovePreview
        /// The smart guides for where it lands.
        var guides: [SmartGuides.Line] = []
    }

    /// The chart with a move applied by `Grouping.moved`, as the commit
    /// applies it: any gap opened, any group joined or left, and every
    /// summary's bar over what's in it now. On the same page as the chart
    /// at rest, whose edges only move once the drag ends.
    struct MovePreview {
        var chart: ChartModel
        var drop: Grouping.Drop
        var metrics: ChartMetrics
        /// Where everything is drawn, by id.
        var rects: [UUID: CGRect]
    }

    /// A swimlane being moved or resized: what letting go now would do, and
    /// the chart it would leave.
    struct SwimlaneDrag {
        var command: ChartCommand?
        var preview: MovePreview
    }

    /// The chart as the drag under way would leave it, of objects or of a
    /// swimlane.
    private var livePreview: MovePreview? { moveState?.preview ?? swimlaneDrag?.preview }

    struct ResizeState {
        var itemID: UUID
        var change: ResizeChange
        /// The smart guides through the edge being dragged.
        var guides: [SmartGuides.Line] = []
    }

    struct RotateState {
        var itemID: UUID
        var rotation: Double
    }

    /// A callout's tail tip being dragged — the point-offset counterpart
    /// to `RotateState`.
    struct CalloutTailDragState {
        var itemID: UUID
        var tip: CGSize
    }

    /// A dependency being drawn. `anchor` records which of the source's
    /// two connect handles started the drag, i.e. the predecessor end of
    /// the relationship being created.
    struct ConnectState {
        var fromID: UUID
        var anchor: DependencyAnchor
        var location: CGPoint
    }

    /// A drag-to-select rectangle on the empty canvas. `additive` records
    /// whether Shift was held when the drag began, so releasing it unions
    /// with the existing selection instead of replacing it.
    struct MarqueeState {
        var start: CGPoint
        var current: CGPoint
        var additive: Bool

        var rect: CGRect {
            CGRect(x: min(start.x, current.x), y: min(start.y, current.y),
                   width: abs(current.x - start.x), height: abs(current.y - start.y))
        }
    }

    // Driven by `rowScale` rather than `zoom`, so rows (and the objects
    // placed in them) stay legible — and independently enlargeable for a
    // long project's overview — even as horizontal zoom-out shrinks the
    // day columns.
    /// Metrics and lookups derived from the chart, built once per change
    /// to it rather than on every use (see `CanvasDerivedCache`).
    @State private var derived = CanvasDerivedCache()

    private var metrics: ChartMetrics {
        derived.metrics(for: chart, zoom: zoom, rowScale: rowScale)
    }

    private var index: CanvasDerivedCache.Index {
        derived.index(for: chart)
    }

    /// What's drawn, back to front: boxes, then time bars, whose lines run
    /// behind the work they pass, then summaries (appended to the chart as
    /// they're made, which would otherwise put them over their own children
    /// and steal their hover and clicks), then everything else. What a
    /// collapsed summary hides isn't there to draw, hover, or hit.
    private var zOrderedItems: [GanttItem] {
        let shown = visibleItems
        func layer(_ item: GanttItem) -> Int {
            switch item.kind {
            case .box: 0
            case .timeBar: 1
            case .summary: 2
            default: 3
            }
        }
        return (0...3).flatMap { level in shown.filter { layer($0) == level } }
    }

    /// The chart's items less any a collapsed summary or a filter hides.
    private var visibleItems: [GanttItem] {
        let folding = metrics.folding
        return folding.isEmpty ? chart.items : chart.items.filter { !folding.isHidden($0.id) }
    }

    /// Uniform gray margin kept between the page's edges and the scroll
    /// viewport, so the page never sits flush against the palette or
    /// inspector: a draw.io-style presentation of a distinct page
    /// floating in a neutral, pannable/zoomable workspace rather than a
    /// canvas that fills the viewport edge to edge.
    static let pageMargin: CGFloat = 64

    var body: some View {
        let leadingMargin = leadingMargin
        return ScrollView([.horizontal, .vertical]) {
            pageContent
                .padding(Self.pageMargin)
                .padding(.leading, leadingMargin - Self.pageMargin)
        }
        .defaultScrollAnchor(.topLeading)
        .scrollPosition($scrollPosition)
        .onScrollGeometryChange(for: CGRect.self) { geometry in
            geometry.visibleRect
        } action: { _, newValue in
            scrollGeometry.visibleRect = newValue
            viewport?.visibleRect = newValue.offsetBy(dx: -leadingMargin, dy: -Self.pageMargin)
        }
        .onChange(of: viewport?.requestedOrigin) { _, origin in
            guard let origin else { return }
            viewport?.requestedOrigin = nil
            // Back from page coordinates into the scroll view's content
            // space, which includes the margin around the page.
            scrollPosition.scrollTo(x: origin.x + leadingMargin, y: origin.y + Self.pageMargin)
        }
        .onChange(of: viewport?.wantsFocus) { _, wants in
            guard wants == true else { return }
            viewport?.wantsFocus = false
            isCanvasFocused = true
        }
        .simultaneousGesture(magnifyGesture)
        // Suppress the scroll view's own opaque default background so
        // the gray workspace color below actually shows through.
        .scrollContentBackground(.hidden)
        .background(Color.workspaceBackground)
        .overlay {
            if let bounds = groupButtonBounds {
                FloatingGroupButton(around: bounds, ceiling: metrics.gridTop, viewport: viewport) {
                    groupSelectionIntoSummary()
                    isCanvasFocused = true
                }
            }
        }
    }

    /// The page itself: the chart's content framed to its exact bounds
    /// and given a white background, hairline border, and drop shadow so
    /// it reads as a distinct sheet against the surrounding gray
    /// workspace (see `body`). All the canvas gestures/interactions stay
    /// scoped to this exact frame, so the "canvas" coordinate space they
    /// rely on (and the auto-scroll math in `autoScrollIfNeeded`, via
    /// `canvasVisibleRect`) is unaffected by the margin wrapped around it.
    private var pageContent: some View {
        chartContent
            .frame(width: metrics.contentWidth, height: metrics.contentHeight)
            .background(chart.theme.pageBackground?.color ?? Color.pageBackground)
            .overlay(Rectangle().stroke(Color.black.opacity(0.15), lineWidth: 1))
            .shadow(color: .black.opacity(0.25), radius: 6, y: 2)
            .coordinateSpace(name: "canvas")
            .overlay(alignment: .topLeading) {
                // A band of the page at its left edge, scrolling with it.
                let shown = swimlaneDrag?.preview
                if let column = shown.map({ LabelColumnLayout(chart: $0.chart, metrics: $0.metrics) }) ?? labelColumn {
                    LabelColumnView(chart: shown?.chart ?? chart, metrics: shown?.metrics ?? metrics, layout: column,
                                    onSelect: { ids in selection = .items(Set(ids)) },
                                    onRename: { id in
                                        if let item = chart.item(withID: id) { beginEditing(item) }
                                    },
                                    onResize: { width in
                                        var updated = chart
                                        updated.page.labelColumnWidth = width
                                        guard updated != chart else { return }
                                        undoManager?.setActionName("Resize Label Column")
                                        chart = updated
                                    })
                        .offset(x: metrics.swimlaneWidth)
                }
            }
            .overlay(alignment: .topLeading) {
                if let layout = swimlaneLayout { swimlaneHeadings(layout) }
            }
            // Anchor for UI tests that need to compute drop/drag
            // coordinates relative to the chart's own frame.
            .accessibilityIdentifier("ganttCanvas")
            .onContinuousHover(coordinateSpace: .named("canvas")) { phase in
                switch phase {
                case .active(let location):
                    // Padded outward so the connect/resize handles —
                    // which sit slightly outside an item's own rect —
                    // stay under the "hovering" umbrella too, rather
                    // than the indication dropping the instant the
                    // cursor reaches for one of them. Uses `zOrderedItems`
                    // (summaries first) so a summary bar never steals
                    // hover priority from a child that happens to overlap it.
                    hover.set(zOrderedItems.last {
                        let rect = effectiveRect(for: $0)
                        var reach = rect.insetBy(dx: -16, dy: -16)
                        if $0.kind == .summary { // out to its collapse arrow
                            reach.origin.x -= 8
                            reach.size.width += 8
                        }
                        if laterOccurrences(of: $0).contains(where: { $0.rect.insetBy(dx: -4, dy: -4).contains(location) }) { return true }
                        guard reach.contains(location) else { return false }
                        // An unfilled box is hovered near its outline, not
                        // over the region it frames.
                        guard $0.kind == .box, !$0.isFilled else { return true }
                        return !rect.insetBy(dx: 16, dy: 16).contains(location)
                    }?.id)
                    // Ordinary hover tracking only resumes once no mouse
                    // button is held and no OS-level drag session is in
                    // flight, so seeing one fire here is proof neither is
                    // active — a safety net against a palette
                    // drop's highlight getting stuck lit, since `DropDelegate` (unlike
                    // `onHover`) has no callback guaranteed to fire when
                    // a palette drag ends abnormally (e.g. cancelled
                    // outside any drop target). Guarded on `moveState`
                    // purely for belt-and-suspenders, in case that
                    // assumption ever stops holding for an in-canvas move.
                    // Written only when set: this runs on every pointer
                    // move, and assigning nil over nil would still
                    // invalidate the canvas.
                    if moveState == nil {
                        if paletteGroup != nil { paletteGroup = nil }
                        if resourceDropTargetID != nil { resourceDropTargetID = nil }
                    }
                    let tip = chipTooltip(at: location)
                    if tip?.text != chipTip?.text { chipTip = tip }
                case .ended:
                    if chipTip != nil { chipTip = nil }
                    hover.set(nil)
                    if moveState == nil {
                        if paletteGroup != nil { paletteGroup = nil }
                        if resourceDropTargetID != nil { resourceDropTargetID = nil }
                    }
                }
            }
            // A raw `DropDelegate` rather than `.dropDestination(for:action:)`
            // (used everywhere else a Transferable payload is dropped in
            // this app) because the higher-level API has no live-location
            // hover callback — only a same-view `isTargeted` boolean — and
            // lighting up the group a palette drag would land in while it's
            // still in flight needs to know *where* over the canvas it is,
            // not just that something is hovering somewhere over it.
            .onDrop(of: [.text], delegate: PaletteDropDelegate(
                onHover: { location in
                    // A dragged resource lights up the task it would be
                    // allocated to, never a group: it isn't a new object
                    // looking for a home in the hierarchy.
                    if case .resource = draggedPalettePayload {
                        paletteGroup = nil
                        resourceDropTargetID = location.flatMap { resourceDropTarget(atLocation: $0) }
                        return
                    }
                    // A marker lights up the item it would land on the same
                    // way, with the same dashed outline.
                    if case .marker = draggedPalettePayload {
                        paletteGroup = nil
                        resourceDropTargetID = location.flatMap { markerDropTarget(atLocation: $0) }
                        return
                    }
                    resourceDropTargetID = nil
                    // Only once the payload is known: it's decoded
                    // asynchronously, and SwiftUI can call this once more
                    // after the drop, when nothing would clear it again.
                    guard case .kind(let kind) = draggedPalettePayload, let location else {
                        paletteGroup = nil
                        return
                    }
                    paletteGroup = placed(kind: kind, at: location).summaryID.map { PaletteGroup(summaryID: $0, location: location) }
                },
                onPayloadDecoded: { draggedPalettePayload = $0 },
                onExit: {
                    draggedPalettePayload = nil
                    paletteGroup = nil
                    resourceDropTargetID = nil
                },
                onPerform: { raw, location in handleDrop(values: [raw], location: location) }
            ))
            .focusable()
            .focused($isCanvasFocused)
            .focusEffectDisabled()
            .onDeleteKey { deleteSelection() }
            .onKeyPress("a", phases: .down) { press in
                guard press.modifiers.contains(.command) else { return .ignored }
                selectAll()
                return .handled
            }
            // Tab and Shift+Tab indent and outdent, as Arrange's commands
            // do. With nothing selected they move the keyboard focus as
            // usual, so Escape and then Tab leaves the canvas. The menu only
            // names them: as shortcuts there they'd stop Tab moving between
            // the inspector's fields. Shift+Tab arrives as its own character.
            .onKeyPress(keys: [.tab, KeyEquivalent("\u{19}")], phases: .down) { press in
                guard editingItemID == nil, !selectedItemIDs.isEmpty else { return .ignored }
                if press.key != .tab || press.modifiers.contains(.shift) { outdentSelection() } else { indentSelection() }
                return .handled
            }
            .onKeyPress(.escape) {
                guard editingItemID == nil, !selectedItemIDs.isEmpty || selectedSwimlaneID != nil else { return .ignored }
                selection = .background
                return .handled
            }
            // Arrow keys nudge the selected item(s) by one day/row at a
            // time for fine positioning, mirroring a drag but without
            // needing pixel-perfect mouse control. Ignored while renaming
            // (the text field's own arrow-key caret movement should win)
            // or with nothing selected. The type-to-replace handler below
            // is offered every key before this one, and leaves these alone
            // (see `isTyping`).
            .onKeyPress(keys: [.leftArrow, .rightArrow, .upArrow, .downArrow], phases: .down) { press in
                guard editingItemID == nil, case .items(let ids) = selection, !ids.isEmpty else { return .ignored }
                switch press.key {
                case .leftArrow: nudgeSelection(dayDelta: -1, rowDelta: 0)
                case .rightArrow: nudgeSelection(dayDelta: 1, rowDelta: 0)
                case .upArrow: nudgeSelection(dayDelta: 0, rowDelta: -1)
                case .downArrow: nudgeSelection(dayDelta: 0, rowDelta: 1)
                default: return .ignored
                }
                return .handled
            }
            // draw.io-style "click then type to replace": a plain
            // character keystroke on a single selected editable item
            // starts an edit, discarding the old name outright, rather
            // than requiring a double click first. Command/Control
            // combinations are left alone so shortcuts (copy, undo, …)
            // keep working on the mere selection.
            .onKeyPress(phases: .down) { press in
                guard editingItemID == nil,
                      press.modifiers.isDisjoint(with: [.command, .control])
                else { return .ignored }
                if let lane = selectedSwimlaneID, Self.isTyping(press.characters) {
                    beginEditingSwimlane(lane, with: press.characters)
                    return .handled
                }
                guard case .items(let ids) = selection, ids.count == 1,
                      let item = chart.item(withID: ids.first!),
                      isEditableKind(item.kind),
                      Self.isTyping(press.characters)
                else { return .ignored }
                beginEditingReplacingText(of: item, with: press.characters)
                return .handled
            }
            .onChange(of: isRenameFieldFocused) { _, focused in
                if focused, selectAllOnEditFocus {
                    selectAllOnEditFocus = false
                    DispatchQueue.main.async {
                        PlatformKeyboard.selectAllInFocusedField()
                    }
                } else if focused {
                    // Typed into: the field holds the character that started
                    // the edit, which AppKit selects as the field takes focus,
                    // so the next keystroke would replace it.
                    DispatchQueue.main.async {
                        PlatformKeyboard.moveCursorToEndOfFocusedField()
                    }
                } else {
                    commitEdit()
                }
            }
            .copyable(clipboardPayload)
            .pasteDestination(for: GanttSelection.self) { selections in
                pasteClone(of: selections.flatMap(\.items))
            }
            .focusedSceneValue(\.copyChart) { Task { await copyWholeChartToClipboard() } }
            .focusedSceneValue(\.styleActions, styleActions)
            .focusedSceneValue(\.arrangeActions, arrangeActions)
            .focusedSceneValue(\.insertAction, InsertAction(
                insert: { insertItem(kind: $0) },
                insertSwimlane: { insertSwimlane() },
                swimlanesFromPhases: chart.canMakeSwimlanesFromPhases ? { perform(.swimlanesFromPhases) } : nil))
            .onChange(of: insertRequest.wrappedValue) { _, request in
                guard let request else { return }
                insertRequest.wrappedValue = nil
                if let kind = request.kind { insertItem(kind: kind) } else { insertSwimlane() }
            }
    }

    /// Scrolls just enough to keep `itemIDs`' combined bounding box (offset
    /// by any in-flight drag `translation`) within the visible viewport,
    /// following the drag as it approaches an edge rather than jumping
    /// once the item's already off-screen. Given only what's in hand, not
    /// what's linked to it, whose chain can run the length of the plan and
    /// would pull the view away from it. Called continuously while
    /// dragging, and once more after the move commits (with
    /// `translation: .zero`) in case the project bounds just extended.
    private func autoScrollIfNeeded(itemIDs: Set<UUID>, translation: CGSize) {
        var bounds: CGRect?
        for id in itemIDs {
            guard let item = chart.item(withID: id) else { continue }
            var rect = metrics.rect(for: item)
            if item.kind != .separator { rect.origin.x += translation.width }
            if item.kind != .timeBar { rect.origin.y += translation.height }
            bounds = bounds.map { $0.union(rect) } ?? rect
        }
        guard let rect = bounds else { return }
        autoScrollIfNeeded(for: rect)
    }

    /// The single-item equivalent, used while a resize is in progress:
    /// reads the item's live effective rect (via `effectiveRect`) so it
    /// accounts for the in-flight resize delta, unlike the model-only rect
    /// `metrics.rect(for:)` would give.
    private func autoScrollIfNeeded(itemID: UUID) {
        guard let item = chart.item(withID: itemID) else { return }
        autoScrollIfNeeded(for: effectiveRect(for: item))
    }

    private func autoScrollIfNeeded(for rect: CGRect) {
        guard visibleRect != .zero else { return }
        let visible = canvasVisibleRect
        let margin: CGFloat = 40
        var newX = visible.minX
        var newY = visible.minY
        let maxX = max(0, metrics.contentWidth - visible.width)
        let maxY = max(0, metrics.contentHeight - visible.height)

        if rect.minX < visible.minX + margin {
            newX = max(0, rect.minX - margin)
        } else if rect.maxX > visible.maxX - margin {
            newX = min(maxX, rect.maxX - visible.width + margin)
        }
        if rect.minY < visible.minY + margin {
            newY = max(0, rect.minY - margin)
        } else if rect.maxY > visible.maxY - margin {
            newY = min(maxY, rect.maxY - visible.height + margin)
        }

        guard newX != visible.minX || newY != visible.minY else { return }
        // Convert back from canvas-space to the scroll view's own
        // content space by re-adding the page margin.
        scrollPosition.scrollTo(x: newX + leadingMargin, y: newY + Self.pageMargin)
    }

    // MARK: - Clone (copy/paste)

    /// Only selected items can be copied/cloned; the background and
    /// dependency arrows are not clonable objects.
    private var selectedItemsForClipboard: [GanttItem] {
        guard case .items(let ids) = selection else { return [] }
        return chart.items.filter { ids.contains($0.id) }
    }

    /// The items a right-click Copy should act on: the whole
    /// multi-selection if `item` is a member of it, else just `item`.
    private func clipboardItems(includingRightClicked item: GanttItem) -> [GanttItem] {
        if case .items(let ids) = selection, ids.contains(item.id) {
            return chart.items.filter { ids.contains($0.id) }
        }
        return [item]
    }

    /// The pasteboard type identifier shared by the system Copy/Paste
    /// commands (via `GanttSelection`'s `Transferable` conformance) and
    /// the manual reads/writes triggered from a right-click context menu.
    private static let clipboardType = UTType.ganttItem.identifier

    /// The cross-platform MIME-style flavor name for SVG, as distinct
    /// from `UTType.svg`'s Apple-specific `"public.svg"` identifier.
    /// Declared alongside it (same bytes, no extra rendering cost) on
    /// the manually-written pasteboard paths below, since a
    /// cross-platform app's macOS clipboard code may check for this
    /// literal string rather than consulting the UTType system.
    private static let svgMIMEType = "image/svg+xml"

    /// Bundles the current selection, plus its combined SVG rendering,
    /// for `.copyable` — an empty array when nothing's selected, so the
    /// system Copy command (menu item and ⌘C alike) disables itself
    /// automatically rather than copying nothing. The PDF and PNG
    /// fallbacks for non-SVG-aware consumers (see `SVGToPDF`) aren't
    /// computed here: they're declared as additional, lazily-evaluated
    /// `DataRepresentation`s on `GanttSelection` itself, so
    /// CoreTransferable only pays for them if a receiving app actually
    /// asks for `.pdf` or `.png`.
    private var clipboardPayload: [GanttSelection] {
        let items = selectedItemsForClipboard
        guard !items.isEmpty else { return [] }
        let document = SVGChartRenderer.svgDocument(for: items, dependencies: chart.dependencies, chart: chart, metrics: metrics)
        return [GanttSelection(items: items, svgDocument: document)]
    }

    /// Writes `items` as a single pasteboard item carrying the app's own
    /// JSON (so `pasteFromClipboard`/`.pasteDestination` round-trip them
    /// as real objects), a combined SVG rendering of the whole group,
    /// and PDF/PNG conversions of that same SVG (see `SVGToPDF`) for
    /// consumers that don't recognize `public.svg` on the pasteboard
    /// (e.g. LibreOffice Impress silently ignores a Paste rather than
    /// erroring). Used by the right-click Copy menu; ⌘C and the Edit
    /// menu go through `.copyable`/`clipboardPayload` instead, which
    /// stays responder-chain-aware (so ⌘C while renaming an item still
    /// copies the text field's selection rather than the chart
    /// selection). `async` because the PDF/PNG conversions are: the
    /// pasteboard only gains its final contents once this returns, a
    /// beat after the menu click rather than synchronously with it.
    private func writeToClipboard(_ items: [GanttItem]) async {
        guard !items.isEmpty else { return }
        let document = SVGChartRenderer.svgDocument(for: items, dependencies: chart.dependencies, chart: chart, metrics: metrics)
        let selection = GanttSelection(items: items, svgDocument: document)
        guard let jsonData = try? JSONEncoder().encode(selection) else { return }
        var representations = [(type: Self.clipboardType, data: jsonData)]
        if let document {
            representations += await Self.drawingRepresentations(of: document)
        }
        PlatformPasteboard.write(representations)
    }

    /// The same drawing as SVG (under both its UTI and its MIME name),
    /// PDF, and PNG, for whichever one a receiving app understands.
    ///
    /// `pdfDocument` is the drawing the PDF is made from, when it differs
    /// from the SVG's: a framed chart's, declared at a slide's size (see
    /// `ChartPicture.pdfSourceDocument`).
    static func drawingRepresentations(of document: SVGDocument, pdfDocument: SVGDocument? = nil) async -> [(type: String, data: Data)] {
        var representations: [(type: String, data: Data)] = []
        if let svgData = document.markup.data(using: .utf8) {
            representations.append((UTType.svg.identifier, svgData))
            representations.append((svgMIMEType, svgData))
        }
        let pdfSource = pdfDocument ?? document
        if let pdfData = await SVGToPDF.pdfData(fromSVG: pdfSource.markup, size: pdfSource.size) {
            representations.append((UTType.pdf.identifier, pdfData))
        }
        if let pngData = await SVGToPDF.pngData(fromSVG: document.markup, size: document.size) {
            representations.append((UTType.png.identifier, pngData))
        }
        return representations
    }

    /// Puts the picture of the whole chart (see `ChartPicture`: the page
    /// cropped to its items and bands, as printed and exported) on the
    /// clipboard as SVG, matching the current on-screen zoom/resolution,
    /// plus PDF and PNG conversions of that SVG (see `SVGToPDF`) for
    /// consumers that don't recognize `public.svg` (e.g. LibreOffice
    /// Impress, or a bitmap-only paste target).
    /// Unlike `writeToClipboard`/`clipboardPayload` above, which only
    /// ever act on the current selection, this is the "Copy Chart" menu
    /// command's whole-drawing counterpart, wired via `.copyChart` below.
    /// No app JSON alongside it, so pasting this back into the app
    /// itself (⌘V) is a no-op rather than duplicating every item on the
    /// chart.
    private func copyWholeChartToClipboard() async {
        let document = ChartPicture.svgDocument(for: chart, metrics: metrics)
        let representations = await Self.drawingRepresentations(
            of: document, pdfDocument: ChartPicture.pdfSourceDocument(for: chart, metrics: metrics))
        guard !representations.isEmpty else { return }
        PlatformPasteboard.write(representations)
    }

    private func pasteFromClipboard() {
        let items = PlatformPasteboard.data(ofType: Self.clipboardType).compactMap {
            try? JSONDecoder().decode(GanttSelection.self, from: $0)
        }.flatMap(\.items)
        pasteClone(of: items)
    }

    /// Inserts an independent copy of each item, offset so the group
    /// doesn't sit exactly on top of the originals, and selects the
    /// clones. Old-id-to-new-id remapping is built up front so that
    /// pasting a whole summary-task subtree keeps its internal
    /// parent/child links; a child pasted without its parent instead
    /// becomes top-level, matching the existing "a clone is a new
    /// independent object" rule for dependencies.
    private func pasteClone(of items: [GanttItem]) {
        guard !items.isEmpty else { return }
        undoManager?.setActionName(items.count > 1 ? "Paste Objects" : "Paste \(items[0].kind.displayName)")
        let idMap = Dictionary(uniqueKeysWithValues: items.map { ($0.id, UUID()) })
        var newIDs: Set<UUID> = []
        for item in items {
            var clone = item
            clone.id = idMap[item.id] ?? UUID()
            clone.startDay = item.startDay + 2
            clone.row = item.row + 1
            clone.parentID = item.parentID.flatMap { idMap[$0] }
            // Mirrors `parentID` just above: an anchor only survives the
            // paste if its target was copied in the same batch (so the
            // clone points at the anchor's own clone, not the original);
            // otherwise it reverts to free-floating at the shifted
            // startDay/row rather than staying glued to an anchor it
            // wasn't actually copied alongside.
            clone.anchorItemID = item.anchorItemID.flatMap { idMap[$0] }
            if clone.anchorItemID == nil { clone.anchorOffsetPoints = nil }
            // A pasted copy is new work, which nobody planned: it doesn't
            // inherit the original's commitment.
            clone.baselineStart = nil
            clone.baselineFinish = nil
            clone.disconnect()
            chart.items.append(clone)
            chart.rowCount = max(chart.rowCount, clone.row + 3)
            newIDs.insert(clone.id)
        }
        selection = .items(newIDs)
    }

    private var chartContent: some View {
        ZStack(alignment: .topLeading) {
            if let layout = swimlaneLayout { SwimlaneBandLayer(layout: layout, metrics: metrics) }
            GridLayer(chart: chart, metrics: metrics)
                // The arrows are drawn by a layer that doesn't take clicks
                // (see `DependencyLayer`), so a click that reaches the grid
                // is tested against them here before it clears the
                // selection.
                .onTapGesture(coordinateSpace: .named("canvas")) { location in
                    selection = dependencyID(at: location).map { .dependency($0) } ?? .background
                }
                .gesture(marqueeDrag)
                .contextMenu {
                    Button("Paste") { pasteFromClipboard() }
                }
            // Directly above the grid, so the grid's own day lines and
            // today marker (which run the full page height) show through
            // beneath the bars rather than over them.
            ResourceGraphLayer(chart: chart, metrics: metrics)
            if metrics.markerLegendHeight > 0 {
                MarkerLegendLayer(chart: chart, metrics: metrics)
            }
            if chart.showsTimeline {
                TimelineLayer(chart: chart, metrics: metrics, selectedIDs: selectedItemIDs) { id in
                    if let id {
                        toggleSelection(of: id, additive: PlatformKeyboard.isShiftDown)
                    } else {
                        selection = .background
                    }
                }
                .offset(y: metrics.timelineTop)
            }
            if metrics.titleBlockHeight > 0 {
                TitleBlockLayer(chart: chart, metrics: metrics)
                    .onTapGesture { selection = .background }
            }
            if chart.page.slideFrame != .none {
                SlideFrameOutline(chart: chart, metrics: metrics)
            }
            baselineLayer
            // Boxes and time bars under the links, so a link through a
            // framed region or past a deadline still shows; everything else
            // over them.
            itemLayer { $0.kind == .box }
            groupRegions
            itemLayer { $0.kind == .timeBar }
            dependencyLayer
            connectionPreview
            itemLayer { $0.kind != .box && $0.kind != .timeBar }
            deadlineLayer
            AnchorLinesLayer(lines: anchorLines, hover: isGestureLive ? nil : hover)
            connectTargetOverlay
            smartGuideOverlay
            chipTooltipOverlay
            moveExtentOverlay
            groupTagOverlay
            resourceDropTargetOverlay
            marqueeOverlay
        }
    }

    // MARK: - Selection

    private var selectedItemIDs: Set<UUID> {
        if case .items(let ids) = selection { return ids }
        return []
    }

    private func isSelected(_ id: UUID) -> Bool {
        if case .items(let ids) = selection { return ids.contains(id) }
        return false
    }

    /// Non-additive clicks replace the selection; Shift-held clicks toggle
    /// membership in the existing multi-selection.
    private func toggleSelection(of id: UUID, additive: Bool) {
        if additive, case .items(var ids) = selection {
            if ids.contains(id) { ids.remove(id) } else { ids.insert(id) }
            selection = ids.isEmpty ? nil : .items(ids)
        } else {
            selection = .items([id])
        }
    }

    private func selectAll() {
        guard !chart.items.isEmpty else { return }
        selection = .items(Set(visibleItems.map(\.id)))
    }

    // MARK: - Grouping (summary tasks)

    /// Groups the current multi-selection (if it has 2+ members) into a
    /// new summary task via `ChartModel.groupIntoSummary`, then selects
    /// just the new summary — the Keynote-style "Group" gesture, bound to
    /// ⌥⌘G and the per-item context menu.
    private func groupSelectionIntoSummary() {
        var updated = chart
        guard let summaryID = updated.groupIntoSummary(ids: selectedItemIDs) else { return }
        undoManager?.setActionName("Group Objects")
        chart = updated
        selection = .items([summaryID])
        flashGroup(summaryID)
    }

    /// Whether a gesture on the canvas is under way.
    private var isGestureLive: Bool {
        moveState != nil || resizeState != nil || rotateState != nil || calloutTailDragState != nil
            || connectState != nil || marqueeState != nil || swimlaneDrag != nil
    }

    /// What the floating Group button stands by: the selected objects, when
    /// two or more of them could be grouped (not counting what a selected
    /// summary already holds) and nothing is being dragged or renamed.
    private var groupButtonBounds: CGRect? {
        guard !isGestureLive, editingItemID == nil, chart.canGroupIntoSummary(ids: selectedItemIDs) else { return nil }
        return visibleItems.filter { isSelected($0.id) && $0.kind.canNestInSummary }.map { effectiveRect(for: $0) }
            .reduce(nil) { $0?.union($1) ?? $1 }
    }

    /// Arrange ▸ Indent: puts each selected object into the nearest summary
    /// above it.
    private func indentSelection(_ ids: Set<UUID>? = nil) {
        var trial = chart
        let joined = trial.indent(ids: ids ?? selectedItemIDs)
        perform(.indent(ids ?? selectedItemIDs))
        if let summary = chart.items.filter({ joined.contains($0.id) }).min(by: { $0.row < $1.row }) { flashGroup(summary.id) }
    }

    /// Arrange ▸ Outdent: takes each selected object up a level.
    private func outdentSelection(_ ids: Set<UUID>? = nil) {
        let ids = ids ?? selectedItemIDs
        guard chart.canOutdent(ids: ids) else { return }
        // Asked of a copy: from a key press, `chart` still reads as it was
        // before the change until the view updates.
        var trial = chart
        trial.outdent(ids: ids)
        perform(.outdent(ids))
        if let outer = trial.items.first(where: { ids.contains($0.id) })?.parentID { flashGroup(outer) }
    }

    /// Whether a key press's characters are text, rather than a key that
    /// does something: a control character (Return, Tab, Escape), or one of
    /// AppKit's private-use stand-ins for the arrows, Home, F1, and so on.
    nonisolated static func isTyping(_ characters: String) -> Bool {
        !characters.isEmpty && !characters.unicodeScalars.contains {
            CharacterSet.controlCharacters.contains($0) || (0xF700...0xF8FF).contains($0.value)
        }
    }

    /// Flashes a group's region once, as something is added to it.
    private func flashGroup(_ summaryID: UUID) {
        let started = GroupFlash(summaryID: summaryID)
        flash = started
        Task {
            try? await Task.sleep(for: .seconds(GroupFlashView.duration))
            if flash == started { flash = nil }
        }
    }

    /// Collapses or expands one summary, from its arrow or context menu.
    private func toggleCollapse(_ summary: GanttItem) {
        perform(.setCollapsed(!summary.isCollapsed, [summary.id]))
    }

    // MARK: - Resource levelling

    /// The tasks a right-click on `item` would level: the whole
    /// multi-selection when `item` is part of one, else just `item` —
    /// the same "act on the selection I'm inside of, otherwise on me"
    /// rule Copy follows (see `clipboardItems(includingRightClicked:)`).
    private func levelingScope(including item: GanttItem) -> Set<UUID> {
        if case .items(let ids) = selection, ids.contains(item.id) { return ids }
        return [item.id]
    }

    /// Whether that scope holds anything levelling could move, which is
    /// what decides if the context menu offers it at all.
    private func canLevelSelection(including item: GanttItem) -> Bool {
        !index.levelableIDs.isDisjoint(with: levelingScope(including: item))
    }

    /// Packs that scope's tasks against their resources' availability —
    /// the selection-scoped half of the levelling command, reachable
    /// here as well as from the Edit menu and the toolbar (which is
    /// where the whole-chart pass lives, since it has no one object to
    /// hang off).
    private func levelSelectedTasks(including item: GanttItem) {
        perform(.levelResources(scope: levelingScope(including: item)))
    }

    // MARK: - Baseline

    /// Records the current span of `item`, or of the whole selection it
    /// belongs to, as its baseline — the same "the selection I'm inside
    /// of, otherwise me" rule as levelling and the timeline.
    private func setBaseline(including item: GanttItem) {
        perform(.setBaseline(scope: levelingScope(including: item)))
    }

    /// Commits a `ChartCommand` as one undoable step under its own name,
    /// or does nothing when it had nothing to change.
    private func perform(_ command: ChartCommand) {
        guard let result = command.run(on: chart) else { return }
        undoManager?.setActionName(result.actionName)
        chart = result.chart
    }

    // MARK: - Copy Style / Paste Style

    /// The menu's Copy Style and Paste Style for the current selection.
    private var styleActions: StyleActions {
        var actions = StyleActions()
        if case .items(let ids) = selection, !ids.isEmpty {
            if ids.count == 1, let id = ids.first, let item = chart.item(withID: id) {
                actions.copy = { copyStyle(of: item) }
            }
            if StyleClipboard.shared.style != nil {
                actions.paste = { pasteStyle(onto: ids) }
            }
        }
        return actions
    }

    private func copyStyle(of item: GanttItem) {
        StyleClipboard.shared.style = ObjectStyle(of: item)
    }

    /// Pastes the copied style onto `ids` as one undoable step.
    private func pasteStyle(onto ids: Set<UUID>) {
        guard let style = StyleClipboard.shared.style else { return }
        var updated = chart
        guard updated.pasteStyle(style, onto: ids) else { return }
        undoManager?.setActionName("Paste Style")
        chart = updated
    }

    // MARK: - Markers

    /// The context menu's Markers submenu: puts a marker on `item`, or the
    /// selection it's part of, at `level`, or takes it off when `level` is
    /// nil, as one undoable step.
    private func applyMarker(_ markerID: UUID, level: Int?, including item: GanttItem) {
        guard let marker = chart.marker(withID: markerID) else { return }
        let scope = levelingScope(including: item)
        var updated = chart
        let changed = level == nil ? updated.clearMarker(markerID, from: scope)
                                   : updated.setMarker(markerID, on: scope, level: level, setBy: .person)
        guard changed else { return }
        undoManager?.setActionName(level == nil ? "Clear \(marker.name)" : "Mark \(marker.name)")
        chart = updated
    }

    // MARK: - Timeline

    /// Adds `item` to the timeline band, or takes it off — along with
    /// the rest of the multi-selection it belongs to, following the same
    /// "act on the selection I'm inside of, otherwise on me" rule as
    /// levelling. The right-clicked item's own state decides which way
    /// the whole scope goes, since that's what its menu item promised.
    private func toggleTimeline(including item: GanttItem) {
        let shows = !item.showsOnTimeline
        var updated = chart
        guard updated.setShowsOnTimeline(shows, for: levelingScope(including: item)) else { return }
        undoManager?.setActionName(shows ? "Add to Timeline" : "Remove from Timeline")
        chart = updated
    }

    /// The Arrange menu's commands for the current selection, each nil when
    /// it has nothing to act on (Keynote-style: ⌥⌘G groups a
    /// multi-selection into a new summary, ⇧⌥⌘G ungroups a selected one).
    private var arrangeActions: ArrangeActions {
        // Tidying the rows acts on the whole chart, selection or not.
        var actions = ArrangeActions(
            sortRowsByStart: { perform(.sortRowsByStart) },
            removeEmptyRows: { perform(.removeEmptyRows) })
        // With a filter on, nothing is collapsed (see `Folding`).
        let holding = chart.isFiltered ? [] : chart.collapsibleSummaryIDs
        let collapsible = chart.items.filter { holding.contains($0.id) }
        actions.collapseAll = collapsible.allSatisfy(\.isCollapsed) ? nil : { perform(.setAllCollapsed(true)) }
        actions.expandAll = collapsible.contains(where: \.isCollapsed) ? { perform(.setAllCollapsed(false)) } : nil
        actions.outlineLevels = chart.isFiltered ? 1 : chart.outlineLevels
        actions.outlineLevel = chart.outlineLevel
        actions.showOutlineLevel = { perform(.showOutlineLevel($0)) }
        guard case .items(let ids) = selection, !ids.isEmpty else { return actions }
        let selected = chart.items.filter { ids.contains($0.id) }
        let summary = selected.count == 1 && selected[0].kind == .summary ? selected[0] : nil
        let nested = selected.filter { $0.parentID != nil }
        actions.group = chart.canGroupIntoSummary(ids: ids) ? { groupSelectionIntoSummary() } : nil
        actions.indent = chart.canIndent(ids: ids) ? { indentSelection() } : nil
        actions.outdent = chart.canOutdent(ids: ids) ? { outdentSelection() } : nil
        let toCollapse = chart.isFiltered ? [] : chart.summariesToCollapse(for: ids)
        if !toCollapse.isEmpty {
            let expands = collapsible.allSatisfy { !toCollapse.contains($0.id) || $0.isCollapsed }
            actions.collapseTitle = expands ? "Expand" : "Collapse"
            actions.toggleCollapse = { perform(.setCollapsed(!expands, toCollapse)) }
        }
        actions.ungroup = summary.map { summary in { ungroup(summary) } }
        actions.removeFromSummary = nested.isEmpty ? nil : { removeFromParent(nested) }
        actions.bringToFront = { reorder(ids, toFront: true) }
        actions.sendToBack = { reorder(ids, toFront: false) }
        let allLocked = selected.allSatisfy(\.isLocked)
        actions.lockTitle = allLocked ? "Unlock" : "Lock"
        actions.toggleLock = { setLocked(!allLocked, ids: ids) }
        if ids.count >= 3 {
            actions.distributeHorizontally = { perform(.distributeHorizontally(ids)) }
            actions.distributeVertically = chart.isFiltered ? nil : { perform(.distributeVertically(ids)) }
        }
        return actions
    }

    /// Arrange ▸ Lock / Unlock, as one undoable step.
    private func setLocked(_ isLocked: Bool, ids: Set<UUID>) {
        var updated = chart
        updated.setLocked(isLocked, ids: ids)
        guard updated != chart else { return }
        let plural = ids.count > 1
        undoManager?.setActionName(isLocked ? (plural ? "Lock Objects" : "Lock") : (plural ? "Unlock Objects" : "Unlock"))
        chart = updated
    }

    /// Arrange ▸ Bring to Front / Send to Back, as one undoable step.
    private func reorder(_ ids: Set<UUID>, toFront: Bool) {
        var updated = chart
        guard toFront ? updated.bringToFront(ids: ids) : updated.sendToBack(ids: ids) else { return }
        undoManager?.setActionName(toFront ? "Bring to Front" : "Send to Back")
        chart = updated
    }

    /// Dissolves `item` (a summary task) via `ChartModel.ungroupSummary`
    /// and selects its former direct children, so the user can see what
    /// they now have as independent top-level objects again.
    private func ungroup(_ item: GanttItem) {
        guard item.kind == .summary else { return }
        undoManager?.setActionName("Ungroup Summary Task")
        let childIDs = Set(chart.children(of: item.id).map(\.id))
        chart.ungroupSummary(id: item.id)
        selection = childIDs.isEmpty ? nil : .items(childIDs)
    }

    /// Un-nests a single child from its summary task, leaving it on its row,
    /// without deleting or ungrouping anything else: the menu's equivalent
    /// of dragging it clear of the group's rows (see `Grouping`).
    private func removeFromParent(_ item: GanttItem) {
        removeFromParent([item])
    }

    /// The same for several items at once, as one undoable step.
    private func removeFromParent(_ items: [GanttItem]) {
        var updated = chart
        for item in items where item.parentID != nil { updated.setParent(nil, for: item.id) }
        guard updated != chart else { return }
        undoManager?.setActionName("Change Parent")
        chart = updated
    }

    /// Every top-level task/milestone that could be nested under
    /// `summary` — i.e. not already nested somewhere else, and not the
    /// summary itself — for the "Add Existing Task…" context-menu
    /// submenu. Deliberately excludes other summaries: this menu is
    /// about populating a phase with work items, not restructuring the
    /// nesting hierarchy (the inspector's Parent picker and drag-to-nest
    /// already cover that).
    private func eligibleForNesting(under summary: GanttItem) -> [GanttItem] {
        guard summary.kind == .summary else { return [] }
        return index.topLevelNestable.filter { $0.id != summary.id }
    }

    /// Creates a new task, already nested under `summary`, on the row after
    /// its last — the context menu's "Add New Task".
    private func addNewChildTask(to summary: GanttItem) {
        let last = Grouping.rows(of: summary.id, in: chart).max() ?? summary.row
        let task = GanttItem(kind: .task, name: PrimitiveKind.task.defaultName, row: last + 1,
                             startDay: summary.startDay, durationDays: 5)
        var updated = chart
        updated.items.append(task)
        Grouping.join([task.id], to: summary.id, in: &updated)
        updated.setCollapsed(false, summaries: [summary.id]) // or the new task couldn't be seen
        updated.rowCount = max(updated.rowCount, last + 4)
        undoManager?.setActionName("Add \(PrimitiveKind.task.displayName)")
        chart = updated
        selection = .items([task.id])
        flashGroup(summary.id)
    }

    /// Nests an already-existing top-level item under `summary` — the
    /// context menu's "Add Existing Task…" submenu action.
    private func addExistingChildTask(_ existingID: UUID, to summary: GanttItem) {
        undoManager?.setActionName("Change Parent")
        chart.setParent(summary.id, for: existingID)
    }

    /// `ids` plus every descendant of any summary task among them, so
    /// dragging/nudging a summary carries its whole subtree along rather
    /// than leaving children behind while their parent's derived span
    /// snaps back onto them next mutation. A no-op (returns `ids`
    /// unchanged) for a selection with no summaries in it.
    private func expandedWithDescendants(_ ids: Set<UUID>) -> Set<UUID> {
        ids.union(ids.flatMap { chart.descendantIDs(of: $0) })
    }

    // MARK: - In-place rename

    private func isEditableKind(_ kind: PrimitiveKind) -> Bool {
        [.task, .milestone, .timeBar, .text, .textBox, .callout, .summary, .arrow].contains(kind)
    }

    /// The double-click entry path: starts from the item's current name,
    /// selected in full once the field gains focus (see the
    /// `isRenameFieldFocused` `onChange` in `pageContent`) so typing
    /// immediately overwrites it.
    private func beginEditing(_ item: GanttItem) {
        guard isEditableKind(item.kind) else { return }
        editingItemID = item.id
        editingText = item.name
        selectAllOnEditFocus = true
        isRenameFieldFocused = true
    }

    /// The "just start typing" entry path: the item's old name is
    /// discarded outright in favor of the character just typed.
    private func beginEditingReplacingText(of item: GanttItem, with character: String) {
        guard isEditableKind(item.kind) else { return }
        editingItemID = item.id
        editingText = character
        selectAllOnEditFocus = false
        isRenameFieldFocused = true
    }

    /// Idempotent: both the field's own `onSubmit` and the focus-lost
    /// `onChange` in `pageContent` call this, so committing must be safe
    /// to invoke twice for the same edit.
    private func commitEdit() {
        guard let id = editingItemID else { return }
        editingItemID = nil
        if chart.swimlane(withID: id) != nil {
            var updated = chart
            guard updated.renameSwimlane(id, to: editingText) else { return }
            undoManager?.setActionName("Rename Swimlane")
            chart = updated
            return
        }
        guard let item = chart.item(withID: id) else { return }
        let trimmed = editingText.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        undoManager?.setActionName("Rename \(item.kind.displayName)")
        var updated = item
        updated.name = trimmed
        chart.update(updated)
    }

    private func cancelEdit() {
        editingItemID = nil
    }

    // MARK: - Swimlanes

    private var selectedSwimlaneID: UUID? {
        if case .swimlane(let id) = selection { return id }
        return nil
    }

    private func swimlaneHeadings(_ layout: SwimlaneLayout) -> some View {
        SwimlaneHeadingsView(
            layout: layout, metrics: metrics, selectedID: selectedSwimlaneID, editingID: editingItemID,
            editingText: $editingText, renameFieldFocus: $isRenameFieldFocused,
            onSelect: { id in
                selection = .swimlane(id)
                isCanvasFocused = true
            },
            onStartEditing: { beginEditingSwimlane($0) },
            onCommitEditing: commitEdit,
            onCancelEditing: cancelEdit,
            onDrag: { id, grab, distance in
                if selectedSwimlaneID != id { selection = .swimlane(id) }
                let command = chart.swimlaneDrag(id, grab, by: distance, metrics: metrics)
                guard swimlaneDrag == nil || swimlaneDrag?.command != command else { return }
                var result = command?.run(on: chart)?.chart ?? chart
                result.settleDerivedFields()
                swimlaneDrag = SwimlaneDrag(command: command, preview: preview(of: result))
            },
            onDragEnded: {
                let command = swimlaneDrag?.command
                swimlaneDrag = nil
                if let command { perform(command) }
                isCanvasFocused = true
            },
            onMove: { id, places in
                guard let place = chart.swimlanes.firstIndex(where: { $0.id == id }) else { return }
                selection = .swimlane(id)
                perform(.moveSwimlane(id, to: place + places))
            },
            onDelete: { perform(.deleteSwimlane($0)) })
    }

    /// Renames a swimlane in its heading, from its name (a double-click) or
    /// from the character just typed over it.
    private func beginEditingSwimlane(_ id: UUID, with character: String? = nil) {
        guard let lane = chart.swimlane(withID: id) else { return }
        selection = .swimlane(id)
        editingItemID = id
        editingText = character ?? lane.name
        selectAllOnEditFocus = character == nil
        isRenameFieldFocused = true
    }

    /// Insert ▸ Swimlane, or its palette tile: round what's selected, or a
    /// new empty one, selected so typing names it.
    private func insertSwimlane() {
        guard let result = ChartCommand.addSwimlane(round: selectedItemIDs, beneath: selectedSwimlaneID).run(on: chart) else { return }
        let known = Set(chart.swimlanes.map(\.id))
        undoManager?.setActionName(result.actionName)
        chart = result.chart
        selection = result.chart.swimlanes.first { !known.contains($0.id) }.map { .swimlane($0.id) }
        isCanvasFocused = true
    }

    private var marqueeDrag: some Gesture {
        DragGesture(minimumDistance: 3, coordinateSpace: .named("canvas"))
            .onChanged { value in
                if marqueeState == nil {
                    marqueeState = MarqueeState(start: value.startLocation, current: value.location,
                                                 additive: PlatformKeyboard.isShiftDown)
                } else {
                    marqueeState?.current = value.location
                }
            }
            .onEnded { _ in
                commitMarquee()
                marqueeState = nil
            }
    }

    private func commitMarquee() {
        guard let marqueeState else { return }
        let rect = marqueeState.rect
        // A locked object never joins a marquee, so a box framing a region
        // stays out of the way of what it frames.
        let enclosed = Set(visibleItems.filter { item in
            !item.isLocked && (item.isTouched(byMarquee: rect, frame: effectiveRect(for: item))
                || laterOccurrences(of: item).contains { $0.rect.intersects(rect) })
        }.map(\.id))
        if enclosed.isEmpty {
            if !marqueeState.additive { selection = .background }
            return
        }
        if marqueeState.additive, case .items(let existing) = selection {
            selection = .items(existing.union(enclosed))
        } else {
            selection = .items(enclosed)
        }
    }

    @ViewBuilder
    private var marqueeOverlay: some View {
        if let marqueeState {
            let rect = marqueeState.rect
            Rectangle()
                .fill(Color.accentColor.opacity(0.12))
                .overlay(Rectangle().stroke(Color.accentColor, lineWidth: 1))
                .frame(width: rect.width, height: rect.height)
                .position(x: rect.midX, y: rect.midY)
                .allowsHitTesting(false)
        }
    }

    /// The regions of the groups that matter just now (see `Grouping`): the
    /// one a drag is within, joining, or leaving, and at rest that of a
    /// summary that's selected or under the pointer.
    @ViewBuilder
    private var groupRegions: some View {
        if let moveState {
            let preview = moveState.preview
            if preview.drop.changes {
                if let from = preview.drop.from { groupRegion(from, .leaving, in: preview) }
                if let to = preview.drop.to { groupRegion(to, .joining, in: preview) }
            } else if let parent = index.item(withID: moveState.primary)?.parentID {
                groupRegion(parent, .resting, in: preview)
            }
        } else if let paletteGroup {
            GroupRegionView(rects: Grouping.region(of: paletteGroup.summaryID, in: chart, metrics: metrics), style: .joining)
        } else {
            RestingGroupRegions(chart: chart, metrics: metrics, selectedIDs: isGestureLive ? [] : selectedItemIDs,
                                hover: isGestureLive ? nil : hover, except: flash?.summaryID)
        }
        if let flash, moveState == nil, !metrics.folding.isHidden(flash.summaryID) {
            GroupFlashView(rects: Grouping.region(of: flash.summaryID, in: chart, metrics: metrics)).id(flash.id)
        }
    }

    @ViewBuilder
    private func groupRegion(_ summaryID: UUID, _ style: GroupRegionView.Style, in preview: MovePreview) -> some View {
        if !preview.metrics.folding.isHidden(summaryID) {
            GroupRegionView(rects: Grouping.region(of: summaryID, in: preview.chart, metrics: preview.metrics), style: style)
        }
    }

    /// What letting go will do to the outline, said beside what's being
    /// dragged: "Add to Design", or "Remove from Design".
    @ViewBuilder
    private var groupTagOverlay: some View {
        if let moveState, moveState.preview.drop.changes,
           let summary = index.item(withID: moveState.preview.drop.to ?? moveState.preview.drop.from ?? moveState.primary) {
            GroupTag(name: summary.name, joins: moveState.preview.drop.to != nil,
                     beside: moveState.preview.rects[moveState.primary], visible: canvasVisibleRect)
        } else if let paletteGroup, let summary = index.item(withID: paletteGroup.summaryID) {
            GroupTag(name: summary.name, joins: true, at: paletteGroup.location, visible: canvasVisibleRect)
        }
    }

    /// The task a dragged resource is about to be allocated to, outlined
    /// while the drag is still in flight. Deliberately a different
    /// treatment from a group's tinted region — nothing
    /// is being moved into anything here, so the task is merely
    /// outlined, the same way a connect drag outlines its drop target.
    @ViewBuilder
    private var resourceDropTargetOverlay: some View {
        if let resourceDropTargetID, let target = chart.item(withID: resourceDropTargetID) {
            let rect = effectiveRect(for: target)
            RoundedRectangle(cornerRadius: 6)
                .strokeBorder(Color.accentColor, style: StrokeStyle(lineWidth: 2.5, dash: [5, 3]))
                .frame(width: rect.width + 6, height: rect.height + 6)
                .position(x: rect.midX, y: rect.midY)
                .allowsHitTesting(false)
        }
    }

    /// The task under a dragged resource, if any. Uses a generous
    /// hotspot so the gesture doesn't demand pixel
    /// precision on a thin bar, and only tasks qualify (see
    /// `ChartModel.canAllocateResources`).
    private func markerDropTarget(atLocation location: CGPoint) -> UUID? {
        zOrderedItems.last { candidate in
            ChartModel.canCarryMarkers(candidate.kind) && isDropTarget(candidate, at: location)
        }?.id
    }

    private func resourceDropTarget(atLocation location: CGPoint) -> UUID? {
        visibleItems.first { candidate in
            chart.canAllocateResources(to: candidate) && isDropTarget(candidate, at: location)
        }?.id
    }

    /// Whether `location` is on `item`, or on any occurrence of it.
    private func isDropTarget(_ item: GanttItem, at location: CGPoint) -> Bool {
        ([metrics.rect(for: item)] + metrics.laterOccurrences(of: item, in: chart).map(\.rect))
            .contains { $0.insetBy(dx: -6, dy: -10).contains(location) }
    }

    /// The lines from annotations to what they're glued to. Each is drawn
    /// only while it matters: when either end is under the pointer or is
    /// the one thing selected, or while the annotation is being dragged,
    /// when it goes to whatever letting go now would glue it to (as
    /// `updateImplicitAnchor` will decide). View ▸ Show All Anchor Lines
    /// draws them all. Chrome, never printed or copied.
    private var anchorLines: [AnchorLinesLayer.Line] {
        let selected = selectedItemIDs
        let single = marqueeState == nil && selected.count == 1 ? selected.first : nil
        return visibleItems.compactMap { item in
            guard item.kind.canImplicitlyAnchor else { return nil }
            let rect = effectiveRect(for: item)
            var anchor = item.anchorItemID.flatMap { index.item(withID: $0) }
            var isShown = showAnchorLines
            if let moveState, moveState.itemIDs.contains(item.id) {
                isShown = true
                if let near = nearestAnchorCandidate(to: rect, excluding: item.id, within: Self.anchorSnapDistance) {
                    anchor = near
                } else if let own = anchor, edgeGap(rect, effectiveRect(for: own)) > Self.anchorKeepDistance {
                    anchor = nil
                }
            }
            guard let anchor else { return nil }
            let anchorRect = effectiveRect(for: anchor)
            return AnchorLinesLayer.Line(id: item.id, anchorID: anchor.id,
                                         from: CGPoint(x: rect.midX, y: rect.midY),
                                         to: CGPoint(x: anchorRect.midX, y: anchorRect.midY),
                                         isShown: isShown || single == item.id || single == anchor.id)
        }
    }

    /// The union bounding box of every object riding along in the
    /// current live move — the dragged item(s) (`itemIDs`, already
    /// expanded to a summary's descendants) plus any dependency-connected
    /// neighbors following in time (`connectedIDs`). `nil` whenever no drag
    /// is active, while it would change what group something is in (the
    /// regions say more), or when it only ever
    /// touches a single object — a lone task/milestone with no
    /// connections needs no extent box, since its own selection outline
    /// already shows exactly what's moving.
    private func moveExtentRect() -> CGRect? {
        guard let moveState, !moveState.preview.drop.changes else { return nil }
        let folding = metrics.folding
        let allIDs = moveState.itemIDs.union(moveState.connectedIDs).filter { !folding.isHidden($0) }
        guard allIDs.count > 1 else { return nil }
        let rects = allIDs.compactMap { index.item(withID: $0) }.map { effectiveRect(for: $0) }
        guard let first = rects.first else { return nil }
        return rects.dropFirst().reduce(first) { $0.union($1) }
    }

    /// The axis a move steps along, from the chart as it stands: a move
    /// that pushes the project's start earlier renumbers every day, so
    /// the weekday of day 0 is read afresh rather than from `metrics`.
    /// With weekends hidden, `days` counts columns, so a move steps by
    /// working days (see `DayAxis.shifted`).
    private var moveAxis: DayAxis {
        DayAxis(dayWidth: metrics.dayWidth, hidesWeekends: chart.page.hidesWeekends,
                firstWeekday: DayAxis.weekdayIndex(of: chart.projectStart), origin: metrics.leadingWidth)
    }

    /// `item` moved by whole `days` and `rows` as seen: a separator keeps
    /// its day, a time bar its row.
    private func landed(_ item: GanttItem, days: Int, rows: Int) -> GanttItem {
        var moved = item
        let folding = metrics.folding
        if item.kind != .separator { moved.startDay = moveAxis.shifted(item.startDay, byColumns: days) }
        if item.kind != .timeBar { moved.row = folding.row(ofLane: max(0, folding.lane(ofRow: item.row) + rows)) }
        return moved
    }

    /// The move for a drag of `dragged` by `primary` that has gone
    /// `translation`: which whole days and rows it lands on, snapped by the
    /// smart guides to line up with the objects that aren't moving, the
    /// chart it would leave, and the guides to draw there.
    private func landedMove(_ dragged: Set<UUID>, primary: UUID, translation: CGSize) -> MoveState {
        let itemIDs = expandedWithDescendants(dragged)
        let connectedIDs = chart.connectedItemIDs(to: itemIDs).subtracting(itemIDs)
        let moving = visibleItems.filter { itemIDs.contains($0.id) }
        func box(days: Int, rows: Int) -> CGRect? {
            moving.map { metrics.rect(for: landed($0, days: days, rows: rows)) }.reduce(nil) { $0?.union($1) ?? $1 }
        }

        // Everything the move carries is left out: the riders, the
        // summaries over anything moving (whose bars stretch with it),
        // and annotations glued to any of those.
        var carried = itemIDs.union(connectedIDs)
        for id in carried { carried.formUnion(chart.ancestorIDs(of: id)) }
        let still = visibleItems.filter { item in
            !carried.contains(item.id) && !(item.anchorItemID.map(carried.contains) ?? false)
        }
        // Snapped to where things stand at rest, not where the preview has
        // them, or opening a gap would shift what the drag is snapping to.
        let step = CGSize(width: metrics.dayWidth, height: metrics.rowHeight)
        var days = 0, rows = 0
        if let start = box(days: 0, rows: 0) {
            let snapped = SmartGuides.snap(moving: start, raw: translation, step: step,
                                           xTargets: still.filter { $0.kind != .separator }.map { baseRect(for: $0) },
                                           yTargets: still.filter { $0.kind != .timeBar }.map { baseRect(for: $0) },
                                           lockX: moving.contains { $0.kind == .separator },
                                           // Nothing changes rows in a filtered chart (see `Grouping.moved`).
                                           lockY: chart.isFiltered || moving.contains { $0.kind == .timeBar })
            days = snapped.days
            rows = snapped.rows
        }
        // The same step as last time needs no new preview.
        let preview: MovePreview
        if let moveState, moveState.dragged == dragged, moveState.primary == primary, moveState.days == days, moveState.rows == rows {
            preview = moveState.preview
        } else {
            preview = movePreview(of: dragged, moving: itemIDs, primary: primary, days: days, rows: rows)
        }
        var state = MoveState(itemIDs: itemIDs, connectedIDs: connectedIDs, translation: translation,
                              dragged: dragged, primary: primary, days: days, rows: rows, preview: preview)
        if let end = moving.compactMap({ preview.rects[$0.id] }).reduce(nil, { $0?.union($1) ?? $1 }) {
            state.guides = SmartGuides.lines(moving: end, rowHeight: metrics.rowHeight,
                                             xTargets: still.filter { $0.kind != .separator }.compactMap { preview.rects[$0.id] },
                                             yTargets: still.filter { $0.kind != .timeBar }.compactMap { preview.rects[$0.id] })
        }
        return state
    }

    private func movePreview(of dragged: Set<UUID>, moving: Set<UUID>, primary: UUID, days: Int, rows: Int) -> MovePreview {
        var (moved, drop) = Grouping.moved(chart, dragged, primary: primary, columns: days, lanes: rows, lands: true)
        // An annotation in hand is where the pointer has it, not by its item.
        for index in moved.items.indices where moving.contains(moved.items[index].id) {
            moved.items[index].anchorItemID = nil
            moved.items[index].anchorOffsetPoints = nil
        }
        var preview = preview(of: moved)
        preview.drop = drop
        return preview
    }

    /// Where everything would be drawn were `moved` the chart, on the page
    /// as it is.
    private func preview(of moved: ChartModel) -> MovePreview {
        var moved = moved
        moved.keepInView(since: chart)
        var page = metrics
        page.folding = Folding(moved)
        page.timeBarLabels = LabelPlacement.timeBarLabels(in: moved, metrics: page)
        let rects = moved.items.map { ($0.id, page.resolvedRect(for: $0, in: moved)) }
        return MovePreview(chart: moved, drop: Grouping.Drop(), metrics: page, rects: Dictionary(rects, uniquingKeysWith: { first, _ in first }))
    }

    /// A resize of a task's ends, or any edge of a box, on whole days and
    /// rows, snapped by the smart guides to line up with objects that
    /// aren't being resized, and the guides to draw there. Both the preview
    /// and the commit take the snapped change, so they land alike. Other
    /// kinds' sizes are in points or a size multiplier, and pass through.
    private func snappedResize(_ item: GanttItem, change: ResizeChange) -> (change: ResizeChange, guides: [SmartGuides.Line]) {
        let snapsAcross = item.kind == .box || (item.kind == .task && !item.isEffortDriven)
        let snapsDown = item.kind == .box
        guard snapsAcross || snapsDown else { return (change, []) }
        let rect = metrics.rect(for: item)
        let still = visibleItems.filter { $0.id != item.id && $0.anchorItemID != item.id }
        let xTargets = still.filter { $0.kind != .separator }.map { effectiveRect(for: $0) }
        let yTargets = still.filter { $0.kind != .timeBar }.map { effectiveRect(for: $0) }
        var snapped = change
        var guides: [SmartGuides.Line] = []
        if snapsAcross, let (edge, delta) = change.horizontal, edge == .left || edge == .right {
            let position = edge == .left ? rect.minX : rect.maxX
            let steps = SmartGuides.snapEdge(edge: position, raw: delta, step: metrics.dayWidth, targets: xTargets,
                                             across: true, rowHeight: metrics.rowHeight)
            let moved = CGFloat(steps) * metrics.dayWidth
            snapped.horizontal = (edge, moved)
            let moving = edge == .left ? CGRect(x: rect.minX + moved, y: rect.minY, width: rect.width - moved, height: rect.height)
                                       : CGRect(x: rect.minX, y: rect.minY, width: rect.width + moved, height: rect.height)
            guides += SmartGuides.edgeLines(edge: position + moved, across: true, moving: moving,
                                            targets: xTargets, rowHeight: metrics.rowHeight)
        }
        if snapsDown, let (edge, delta) = change.vertical, edge == .top || edge == .bottom {
            let position = edge == .top ? rect.minY : rect.maxY
            let steps = SmartGuides.snapEdge(edge: position, raw: delta, step: metrics.rowHeight, targets: yTargets,
                                             across: false, rowHeight: metrics.rowHeight)
            let moved = CGFloat(steps) * metrics.rowHeight
            snapped.vertical = (edge, moved)
            let moving = edge == .top ? CGRect(x: rect.minX, y: rect.minY + moved, width: rect.width, height: rect.height - moved)
                                      : CGRect(x: rect.minX, y: rect.minY, width: rect.width, height: rect.height + moved)
            guides += SmartGuides.edgeLines(edge: position + moved, across: false, moving: moving,
                                            targets: yTargets, rowHeight: metrics.rowHeight)
        }
        return (snapped, guides)
    }

    /// A marker chip's tooltip, and where the pointer rested on it.
    struct ChipTip: Equatable {
        var text: String
        var location: CGPoint
    }

    /// The tooltip for a marker chip under `location`, if any. The chips
    /// don't take the pointer (the bar beneath keeps its drags), so they're
    /// found here from the same layout that draws them.
    private func chipTooltip(at location: CGPoint) -> ChipTip? {
        guard chart.showsMarkers, moveState == nil, resizeState == nil else { return nil }
        for item in zOrderedItems.reversed() where ChartModel.canCarryMarkers(item.kind) {
            let rect = effectiveRect(for: item)
            guard rect.insetBy(dx: -60, dy: -4).contains(location) else { continue }
            let layout = MarkerChipLayout(markers: chart.appliedMarkers(for: item), kind: item.kind, barSize: rect.size)
            if let text = layout.tooltip(at: location, in: rect) { return ChipTip(text: text, location: location) }
        }
        return nil
    }

    @ViewBuilder
    private var chipTooltipOverlay: some View {
        if let chipTip {
            Color.clear
                .overlay(alignment: .topLeading) {
                    Text(chipTip.text)
                        .font(.caption)
                        .multilineTextAlignment(.leading)
                        .padding(.horizontal, 7)
                        .padding(.vertical, 4)
                        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 5))
                        .overlay(RoundedRectangle(cornerRadius: 5).strokeBorder(Color.black.opacity(0.12)))
                        .fixedSize()
                        .offset(x: chipTip.location.x + 12, y: chipTip.location.y + 16)
                }
                .allowsHitTesting(false)
        }
    }

    /// Keynote's yellow alignment lines, while a move lines up with
    /// something that isn't moving (see `SmartGuides`).
    @ViewBuilder
    private var smartGuideOverlay: some View {
        if let guides = moveState?.guides ?? resizeState?.guides, !guides.isEmpty {
            Path { path in
                for line in guides {
                    if line.vertical {
                        path.move(to: CGPoint(x: line.position, y: line.from - Self.guideOverhang))
                        path.addLine(to: CGPoint(x: line.position, y: line.to + Self.guideOverhang))
                    } else {
                        path.move(to: CGPoint(x: line.from - Self.guideOverhang, y: line.position))
                        path.addLine(to: CGPoint(x: line.to + Self.guideOverhang, y: line.position))
                    }
                }
            }
            .stroke(Self.guideColor, lineWidth: 1)
            .allowsHitTesting(false)
        }
    }

    /// How far a guide runs past the objects it joins, so its ends read.
    private static let guideOverhang: CGFloat = 8
    private static let guideColor = Color(red: 1.0, green: 0.76, blue: 0.0)

    /// Whenever a drag is moving more than one object at once — a
    /// summary carrying its descendants, a multi-selection, or a task
    /// dragging its dependency-connected neighbors along — a fine,
    /// light grey-blue dashed box outlines the live extent of the whole
    /// group (draw.io's group-drag convention), distinct from any
    /// single object's own (accent-blue) selection outline, so it's
    /// clear the drag isn't just moving the one item under the cursor.
    @ViewBuilder
    private var moveExtentOverlay: some View {
        if let rect = moveExtentRect() {
            Rectangle()
                .stroke(Color(red: 0.42, green: 0.56, blue: 0.75), style: StrokeStyle(lineWidth: 1, dash: [4, 3]))
                .frame(width: rect.width, height: rect.height)
                .position(x: rect.midX, y: rect.midY)
                .allowsHitTesting(false)
        }
    }

    // MARK: - Layers

    /// The critical-path analysis when the chart is outlining it, else
    /// `nil`. Read from the committed chart, so mid-drag the outline
    /// stays where it was until the move lands and the path is re-run.
    private var criticalPath: CriticalPathAnalysis? {
        index.criticalPath
    }

    /// Every relationship's route, at the items' live positions so an
    /// arrow follows a drag as it happens.
    private var dependencyArrows: [DependencyArrow] {
        let criticalPath = criticalPath
        let folding = metrics.folding
        return chart.dependencies.compactMap { dependency in
            guard folding.showsLink(dependency), let from = index.item(withID: dependency.fromID),
                  let to = index.item(withID: dependency.toID) else { return nil }
            return DependencyArrow(
                id: dependency.id,
                route: DependencyRoute.route(from: effectiveRect(for: from), to: effectiveRect(for: to),
                                             type: dependency.type),
                isSelected: selection == .dependency(dependency.id),
                isCritical: criticalPath?.isCritical(dependency: dependency.id) ?? false)
        }
    }

    /// The planned spans under each baselined item, from the committed
    /// chart: a baseline is a fixed record, so it stays put while its
    /// item is dragged away from it.
    private var baselineLayer: some View {
        BaselineLayer(marks: BaselineMark.marks(for: chart, metrics: metrics))
            .equatable()
            .frame(width: metrics.contentWidth, height: metrics.contentHeight)
            .overlay {
                if !gitLabOutlines.isEmpty { GitLabOutlineLayer(outlines: gitLabOutlines, chart: chart, metrics: metrics) }
            }
    }

    /// Each deadline, over the items. Unlike a baseline's, these follow a
    /// drag: a deadline stays put, but whether it's missed changes as its
    /// item is moved or stretched past it.
    private var deadlineLayer: some View {
        DeadlineLayer(marks: deadlineMarks, theme: chart.theme)
            .equatable()
            .frame(width: metrics.contentWidth, height: metrics.contentHeight)
    }

    private var deadlineMarks: [DeadlineMark] {
        if let preview = livePreview { return DeadlineMark.marks(for: preview.chart, metrics: preview.metrics) }
        if let resizeState, let item = index.item(withID: resizeState.itemID),
           let duration = endResizedDuration(of: item, change: resizeState.change) {
            var resized = item
            resized.durationDays = duration
            if resized.isWorkingDayTask { resized.workDays = max(1, chart.workingDayCount(for: resized)) }
            var trial = chart
            trial.update(resized)
            trial.recomputeSummarySpans()
            return DeadlineMark.marks(for: trial, metrics: metrics)
        }
        return DeadlineMark.marks(for: chart, metrics: metrics)
    }

    private var dependencyLayer: some View {
        DependencyLayer(arrows: dependencyArrows, theme: chart.theme)
            .equatable()
            .frame(width: metrics.contentWidth, height: metrics.contentHeight)
    }

    /// The relationship whose arrow passes within a finger's width of
    /// `location` (the same 12pt-wide band each arrow used to accept
    /// clicks in), preferring the topmost, i.e. last drawn.
    private func dependencyID(at location: CGPoint) -> UUID? {
        dependencyArrows.last { $0.route.distance(to: location) <= DependencyLayer.hitTolerance }?.id
    }

    /// The items one layer of the page holds, in z-order.
    private func itemLayer(_ holds: (GanttItem) -> Bool) -> some View {
        let criticalPath = criticalPath
        let page = livePreview?.metrics ?? metrics
        let groupable = chart.canGroupIntoSummary(ids: selectedItemIDs)
        let selectionIndents = chart.canIndent(ids: selectedItemIDs), selectionOutdents = chart.canOutdent(ids: selectedItemIDs)
        return ForEach(zOrderedItems.filter(holds)) { item in
            let later = laterOccurrences(of: item)
            ItemNodeView(
                item: chart.firstOccurrence(of: item),
                laterOccurrences: later,
                theme: chart.theme,
                rect: effectiveRect(for: item),
                rotation: effectiveRotation(for: item),
                tailTip: effectiveCalloutTailTip(for: item),
                isSelected: isSelected(item.id),
                hover: hover.flag(for: item.id),
                isEditing: editingItemID == item.id,
                canGroup: groupable && isSelected(item.id),
                canIndent: isSelected(item.id) ? selectionIndents : index.indentableIDs.contains(item.id),
                canOutdent: isSelected(item.id) ? selectionOutdents : item.parentID != nil && item.kind.canNestInSummary,
                canCollapse: !chart.isFiltered && item.kind == .summary && !index.children(of: item.id).isEmpty,
                eligibleForNesting: eligibleForNesting(under: item),
                canLevelSelection: canLevelSelection(including: item),
                allocatedResources: chart.assignedResources(for: item),
                markers: chart.showsMarkers ? chart.appliedMarkers(for: item) : [],
                labelPlacement: LabelPlacement(item: item, rect: effectiveRect(for: item), chart: chart,
                                               topLimit: metrics.gridTop, leftLimit: metrics.labelLeftLimit,
                                               deadlineX: DeadlineMark.x(for: item, chart: chart, metrics: metrics),
                                               seriesEndX: later.last?.rect.maxX),
                timeBarLabel: page.timeBarLabels[item.id],
                isCritical: criticalPath?.isCritical(item.id) ?? false,
                editingText: $editingText,
                renameFieldFocus: $isRenameFieldFocused,
                onTap: { toggleSelection(of: item.id, additive: PlatformKeyboard.isShiftDown) },
                onStartEditing: { beginEditing(item) },
                onCommitEditing: commitEdit,
                onCancelEditing: cancelEdit,
                onCopyRequest: { Task { await writeToClipboard(clipboardItems(includingRightClicked: item)) } },
                canPasteStyle: StyleClipboard.shared.style != nil,
                onCopyStyleRequest: { copyStyle(of: item) },
                onPasteStyleRequest: { pasteStyle(onto: levelingScope(including: item)) },
                onPasteRequest: { pasteFromClipboard() },
                onGroupRequest: { groupSelectionIntoSummary() },
                onIndentRequest: { indentSelection(levelingScope(including: item)) },
                onOutdentRequest: { outdentSelection(levelingScope(including: item)) },
                onToggleCollapseRequest: { toggleCollapse(item) },
                onLevelSelectionRequest: { levelSelectedTasks(including: item) },
                onToggleTimelineRequest: { toggleTimeline(including: item) },
                onSeparateOccurrencesRequest: { perform(.separateOccurrences(levelingScope(including: item))) },
                onToggleLockRequest: {
                    let ids = levelingScope(including: item)
                    setLocked(!item.isLocked, ids: ids)
                },
                availableMarkers: chart.markers,
                onMarkerRequest: { markerID, level in applyMarker(markerID, level: level, including: item) },
                onSetBaselineRequest: { setBaseline(including: item) },
                onUngroupRequest: { ungroup(item) },
                onRemoveFromParentRequest: { removeFromParent(item) },
                onAddNewTaskRequest: { addNewChildTask(to: item) },
                onAddExistingTaskRequest: { existingID in addExistingChildTask(existingID, to: item) },
                onMoveChanged: { translation in
                    let baseIDs: Set<UUID>
                    if case .items(let ids) = selection, ids.contains(item.id) {
                        baseIDs = ids
                    } else {
                        baseIDs = [item.id]
                        selection = .items(baseIDs)
                    }
                    let state = landedMove(baseIDs, primary: item.id, translation: translation)
                    moveState = state
                    autoScrollIfNeeded(itemIDs: [state.primary], translation: translation)
                },
                onMoveEnded: { translation, predictedEndTranslation in
                    commitMove(item, translation: translation, predictedEndTranslation: predictedEndTranslation)
                },
                onMarqueeChanged: { start, current in
                    if marqueeState == nil {
                        marqueeState = MarqueeState(start: start, current: current, additive: PlatformKeyboard.isShiftDown)
                    } else {
                        marqueeState?.current = current
                    }
                },
                onMarqueeEnded: {
                    commitMarquee()
                    marqueeState = nil
                },
                onResizeChanged: { change in
                    let snapped = snappedResize(item, change: change)
                    resizeState = ResizeState(itemID: item.id, change: snapped.change, guides: snapped.guides)
                    autoScrollIfNeeded(itemID: item.id)
                },
                onResizeEnded: { change in
                    commitResize(item, change: snappedResize(item, change: change).change)
                },
                onConnectChanged: { anchor, location in
                    connectState = ConnectState(fromID: item.id, anchor: anchor, location: location)
                },
                onConnectEnded: { anchor, location in
                    commitConnect(from: item, anchor: anchor, at: location)
                },
                onRotateChanged: { rotation in
                    rotateState = RotateState(itemID: item.id, rotation: rotation)
                },
                onRotateEnded: { rotation in
                    commitRotate(item, rotation: rotation)
                },
                onTailChanged: { tip in
                    calloutTailDragState = CalloutTailDragState(itemID: item.id, tip: tip)
                },
                onTailEnded: { tip in
                    commitCalloutTail(item, tip: tip)
                }
            )
            // Skips re-rendering every item whose own inputs didn't change
            // — a hover or selection change otherwise redraws all of them
            // (see `ItemNodeView`'s `Equatable` conformance).
            .equatable()
            // Held over a collapsed summary's bar, where it would be hidden:
            // faint, so the bar it would go into shows through.
            .opacity(moveState != nil && page.folding.isHidden(item.id) ? 0.45 : 1)
        }
    }

    /// The object a connect drag currently sits over, if any. Shared by
    /// the live drop-target affordance and `commitConnect`, so what the
    /// canvas highlights mid-drag is by construction what a release
    /// actually connects to.
    private func connectTarget(of sourceID: UUID, at location: CGPoint) -> GanttItem? {
        visibleItems.first { candidate in
            candidate.id != sourceID
                && candidate.isConnectable
                && effectiveRect(for: candidate).insetBy(dx: -10, dy: -10).contains(location)
        }
    }

    /// Which end of a prospective target a drop would attach to: the
    /// nearer of its two ends. Landing directly on one of the two drop
    /// handles therefore always picks that handle, while the rest of the
    /// bar stays forgiving rather than requiring a precise hit.
    private func connectDropAnchor(for target: GanttItem, at location: CGPoint) -> DependencyAnchor {
        ConnectDrop.anchor(for: target.kind, rect: effectiveRect(for: target), at: location)
    }

    /// Where a connect handle sits for an item — the same offsets
    /// `ItemNodeView.connectHandle` uses, so the drop handles shown on a
    /// hovered target line up exactly with the ones on the source.
    private func connectHandlePoint(for rect: CGRect, anchor: DependencyAnchor) -> CGPoint {
        CGPoint(x: anchor == .start ? rect.minX - 8 : rect.maxX + 8, y: rect.midY)
    }

    /// The live rubber band, snapped to the drop handle it would land on
    /// once it's over a valid target, so the line visibly commits to an
    /// end of that object rather than trailing the raw cursor.
    @ViewBuilder
    private var connectionPreview: some View {
        if let connectState, let from = chart.item(withID: connectState.fromID) {
            let fromRect = effectiveRect(for: from)
            let origin = connectHandlePoint(for: fromRect, anchor: connectState.anchor)
            let target = connectTarget(of: connectState.fromID, at: connectState.location)
            let destination: CGPoint = {
                guard let target else { return connectState.location }
                let anchor = connectDropAnchor(for: target, at: connectState.location)
                return connectHandlePoint(for: effectiveRect(for: target), anchor: anchor)
            }()
            Path { path in
                path.move(to: origin)
                path.addLine(to: destination)
            }
            .stroke(Color.accentColor, style: StrokeStyle(lineWidth: 1.5, dash: [5, 4]))
            .allowsHitTesting(false)
        }
    }

    /// While a connection is being drawn, the object under the cursor
    /// reveals its own two connect handles as drop targets, with the one
    /// the drop would use filled and enlarged and the other left hollow.
    /// This is what makes the relationship type visible *as it's being
    /// chosen*: the pair of handles the drag started from and the pair
    /// being dropped onto together spell out which of the four types is
    /// about to be created, instead of it hinging on an invisible
    /// midline through the target.
    @ViewBuilder
    private var connectTargetOverlay: some View {
        if let connectState,
           let target = connectTarget(of: connectState.fromID, at: connectState.location) {
            let rect = effectiveRect(for: target)
            let activeAnchor = connectDropAnchor(for: target, at: connectState.location)
            RoundedRectangle(cornerRadius: 6)
                .strokeBorder(Color.accentColor.opacity(0.7), lineWidth: 2)
                .frame(width: rect.width + 4, height: rect.height + 4)
                .position(x: rect.midX, y: rect.midY)
                .allowsHitTesting(false)
            ForEach([DependencyAnchor.start, .finish], id: \.rawValue) { anchor in
                let isActive = anchor == activeAnchor
                Circle()
                    .fill(isActive ? Color.accentColor : Color.white)
                    .overlay(Circle().stroke(isActive ? .white : Color.accentColor, lineWidth: 1.5))
                    .frame(width: isActive ? 15 : 11, height: isActive ? 15 : 11)
                    .position(connectHandlePoint(for: rect, anchor: anchor))
                    .allowsHitTesting(false)
            }
        }
    }

    // MARK: - Geometry

    /// Where `item` is drawn, including any drag or resize in flight. While
    /// something is being moved that's where the move's preview has it.
    private func effectiveRect(for item: GanttItem) -> CGRect {
        if let livePreview { return livePreview.rects[item.id] ?? baseRect(for: item) }
        guard let resizeState else { return baseRect(for: item) }
        return item.kind == .summary && resizeState.itemID != item.id ? resizedSummaryRect(for: item) : resizedRect(for: item)
    }

    /// The occurrences of `item` after its first, where they're drawn,
    /// including any drag or resize in flight.
    private func laterOccurrences(of item: GanttItem) -> [PlacedOccurrence] {
        guard item.isRepeating else { return [] }
        let placed: [(item: GanttItem, rect: CGRect)]
        if let livePreview {
            placed = livePreview.metrics.laterOccurrences(of: livePreview.chart.item(withID: item.id) ?? item, in: livePreview.chart)
        } else if let resizeState, resizeState.itemID == item.id {
            placed = metrics.laterOccurrences(of: resizing(item, change: resizeState.change), in: chart)
        } else {
            placed = metrics.laterOccurrences(of: item, in: chart)
        }
        return placed.map { PlacedOccurrence(percentComplete: $0.item.percentComplete, rect: $0.rect) }
    }

    /// A task as letting go of `change` would leave it, for the occurrences
    /// that follow from it.
    private func resizing(_ item: GanttItem, change: ResizeChange) -> GanttItem {
        var resized = item
        if let duration = endResizedDuration(of: item, change: change) {
            resized.durationDays = duration
        } else if item.kind == .task, let (edge, delta) = change.horizontal, edge == .left {
            let start = metrics.hidesWeekends
                ? metrics.axis.edge(item.startDay, movedBy: Double(delta / metrics.dayWidth), bias: .start)
                : item.startDay + Double(delta / metrics.dayWidth).rounded()
            resized.startDay = min(start, item.endDay - 1)
            resized.durationDays = item.endDay - resized.startDay
        }
        if resized.isWorkingDayTask { resized.workDays = max(1, chart.workingDayCount(for: resized)) }
        if let (edge, delta) = change.vertical, edge == .top || edge == .bottom {
            resized = verticallyResized(resized, edge: edge, delta: delta)
        }
        return resized
    }

    /// A summary's bar while something is being resized: over its children
    /// where they are now, mirroring `ChartModel.recomputeSummarySpans()`,
    /// so it stretches along rather than catching up once the resize
    /// commits. Nested summaries recurse, since a child that's itself a
    /// summary routes back through `effectiveRect`.
    private func resizedSummaryRect(for summary: GanttItem) -> CGRect {
        var rect = baseRect(for: summary)
        guard isDescendantLive(of: summary) else { return rect }
        let children = index.children(of: summary.id)
        let childRects = children.map { effectiveRect(for: $0) }
        // A milestone counts from its day, the middle of its shape.
        let starts = zip(children, childRects).map { $0.kind == .milestone ? $1.midX : $1.minX }
        let ends = zip(children, childRects).map { child, rect in
            let last = laterOccurrences(of: child).last?.rect ?? rect
            return child.kind == .milestone ? last.midX : last.maxX
        }
        guard let minX = starts.min(), let maxX = ends.max() else { return rect }
        rect.origin.x = minX
        rect.size.width = max(12, maxX - minX)
        return rect
    }

    /// Whether something in `summary` is being resized.
    private func isDescendantLive(of summary: GanttItem) -> Bool {
        guard let resizeState else { return false }
        return chart.ancestorIDs(of: resizeState.itemID).contains(summary.id)
    }

    /// `metrics.rect(for: item)` for a free-floating item, or — for an
    /// implicitly-anchored annotation — the anchor's own live
    /// `effectiveRect` (so it tracks the anchor through a resize in flight
    /// too) plus the fixed point offset captured
    /// when the anchor was established. This is what actually keeps an
    /// anchored text/callout/text box glued to its schedule item as zoom
    /// changes: the offset is in points, never converted through
    /// day/row units, so it can't be amplified by `dayWidth` the way the
    /// item's own `startDay` would be.
    private func baseRect(for item: GanttItem) -> CGRect {
        guard let anchorID = item.anchorItemID,
              let offset = item.anchorOffsetPoints,
              let anchor = index.item(withID: anchorID) else {
            return metrics.rect(for: item)
        }
        let anchorRect = effectiveRect(for: anchor)
        let ownSize = metrics.rect(for: item).size
        return CGRect(x: anchorRect.minX + offset.width, y: anchorRect.minY + offset.height,
                      width: ownSize.width, height: ownSize.height)
    }

    /// The item's own rectangle including any resize in flight that applies
    /// directly to it.
    private func resizedRect(for item: GanttItem) -> CGRect {
        var rect = baseRect(for: item)
        if let resizeState, resizeState.itemID == item.id {
            // A box snaps to whole days and rows as it's dragged, through
            // the same function the commit uses.
            if item.kind == .box {
                return metrics.rect(for: resizedBox(item, change: resizeState.change))
            }
            if let (edge, delta) = resizeState.change.horizontal {
                switch edge {
                case .left:
                    rect.origin.x += delta
                    rect.size.width = max(12, rect.width - delta)
                case .right:
                    rect.size.width = max(12, rect.width + delta)
                default: break
                }
            }
            if let (edge, delta) = resizeState.change.vertical, edge == .top || edge == .bottom {
                // Reuses the exact same math `commitResize` will persist
                // (see `verticallyResized`) rather than moving the
                // dragged edge pixel-for-pixel, so the preview never
                // shows a shape the eventual commit can't actually match.
                let resized = metrics.rect(for: verticallyResized(item, edge: edge, delta: delta))
                rect.origin.y = resized.origin.y
                rect.size.height = resized.size.height
            }
        }
        return rect
    }

    /// The item's rotation (degrees) including any in-flight rotate drag.
    private func effectiveRotation(for item: GanttItem) -> Double {
        if let rotateState, rotateState.itemID == item.id { return rotateState.rotation }
        return item.rotation
    }

    /// A callout's tail tip, including any in-flight drag of its handle.
    /// Meaningless for every other kind, but harmless to call regardless.
    private func effectiveCalloutTailTip(for item: GanttItem) -> CGSize {
        if let calloutTailDragState, calloutTailDragState.itemID == item.id { return calloutTailDragState.tip }
        return item.resolvedCalloutTailTip
    }

    // MARK: - Implicit annotation anchoring

    /// How close (in points) a just-dropped or just-dragged annotation
    /// needs to land to a schedule item to implicitly glue itself to it,
    /// *or* to steal the connection away from a different item it's
    /// already attached to (see `updateImplicitAnchor`). Deliberately
    /// generous — this is a snap gesture, not a precision one, so a
    /// label roughly next to the task it's meant to describe should
    /// attach without the user having to land it pixel-perfect.
    private static let anchorSnapDistance: CGFloat = 60

    /// How far an *already*-anchored annotation can drift from its
    /// current anchor before the connection breaks on its own — wider
    /// than `anchorSnapDistance` on purpose. An existing connection is
    /// stickier than a new one: without this gap, hovering right around
    /// the snap-in radius would flicker attached/detached from one
    /// drag-frame to the next, and a slightly-too-enthusiastic drag
    /// would drop a connection the user only meant to nudge.
    private static let anchorKeepDistance: CGFloat = 180

    /// How far a released drag's momentum would have carried it onward
    /// (`DragGesture.Value.predictedEndTranslation` minus `translation`)
    /// before it's treated as a deliberate "yank it away" rather than a
    /// slow, careful move — see `updateImplicitAnchor`'s `fling` parameter.
    private static let anchorBreakFlingDistance: CGFloat = 80

    /// The gap between two rects' nearest edges — zero if they overlap
    /// or touch on either axis, growing from whichever side actually
    /// faces the other. Comparing corners (e.g. leading-to-leading)
    /// instead would make a label dropped snug against the *right* end
    /// of a long task bar register as far away as the bar's own width,
    /// which defeats the most natural placement ("label right after the
    /// bar") the whole feature is meant to support.
    private func edgeGap(_ a: CGRect, _ b: CGRect) -> CGFloat {
        let dx = max(0, max(b.minX - a.maxX, a.minX - b.maxX))
        let dy = max(0, max(b.minY - a.maxY, a.minY - b.maxY))
        return hypot(dx, dy)
    }

    /// The nearest eligible anchor target to `rect`, if any is within
    /// `maxDistance` of its nearest edge (see `edgeGap`).
    private func nearestAnchorCandidate(to rect: CGRect, excluding excludedID: UUID, within maxDistance: CGFloat) -> GanttItem? {
        visibleItems
            .filter { $0.id != excludedID && $0.kind.canBeAnchorTarget }
            .map { candidate in (candidate, edgeGap(rect, effectiveRect(for: candidate))) }
            .filter { $0.1 <= maxDistance }
            .min { $0.1 < $1.1 }?.0
    }

    /// Points `item` at `anchor`, recording the current gap between them
    /// as the new fixed point offset — used both to establish a fresh
    /// connection and to refresh an existing one's offset after `item`
    /// moves relative to it.
    private func attachAnchor(_ item: GanttItem, to anchor: GanttItem, rect: CGRect) {
        var updated = item
        let anchorRect = metrics.rect(for: anchor)
        updated.anchorItemID = anchor.id
        updated.anchorOffsetPoints = CGSize(width: rect.minX - anchorRect.minX, height: rect.minY - anchorRect.minY)
        chart.update(updated)
    }

    /// Re-evaluates an annotation's implicit anchor from its current
    /// on-screen position: called once a drag or a palette drop settles
    /// (never continuously — see `nearestAnchorCandidate`'s doc for why
    /// re-anchoring on every frame would be worse than the drift this
    /// solves). In order: a fast `fling` always breaks any existing
    /// connection outright, regardless of where it lands (a deliberate
    /// "yank it away" gesture, not a careful move that happens to land
    /// far from anything); otherwise, anything within the tight
    /// `anchorSnapDistance` wins the connection — even stealing it from
    /// a different item `item` was already attached to; failing that,
    /// an *existing* anchor survives as long as it's still within the
    /// looser `anchorKeepDistance`; otherwise the annotation reverts to
    /// plain free-floating placement.
    private func updateImplicitAnchor(for item: GanttItem, fling: Bool = false) {
        guard item.kind.canImplicitlyAnchor, let updated = chart.item(withID: item.id) else { return }
        let rect = metrics.rect(for: updated)

        guard !fling else {
            var cleared = updated
            cleared.anchorItemID = nil
            cleared.anchorOffsetPoints = nil
            chart.update(cleared)
            return
        }

        if let candidate = nearestAnchorCandidate(to: rect, excluding: item.id, within: Self.anchorSnapDistance) {
            attachAnchor(updated, to: candidate, rect: rect)
            return
        }

        if let anchorID = updated.anchorItemID, let anchor = chart.item(withID: anchorID),
           edgeGap(rect, metrics.rect(for: anchor)) <= Self.anchorKeepDistance {
            attachAnchor(updated, to: anchor, rect: rect)
            return
        }

        var cleared = updated
        cleared.anchorItemID = nil
        cleared.anchorOffsetPoints = nil
        chart.update(cleared)
    }

    /// Keeps every anchored annotation's stored `startDay`/`row` from
    /// going stale relative to its anchor. Only the *rendered* position
    /// (`baseRect`) actually needs to track the anchor pixel-for-pixel
    /// as zoom changes; this just re-derives the model-level fallback
    /// at today's zoom whenever an anchor might have moved, so starting
    /// a fresh drag on a long-anchored annotation — or the anchor being
    /// deleted — doesn't leave it snapping back to some long-outdated
    /// position.
    private func resyncAnchoredItems() {
        // On the page with nothing folded, so a note glued to something in
        // a collapsed summary gets a row by it rather than below the fold.
        var metrics = metrics
        metrics.folding = Folding()
        for item in chart.items {
            guard let anchorID = item.anchorItemID,
                  let offset = item.anchorOffsetPoints,
                  let anchor = chart.item(withID: anchorID) else { continue }
            let anchorRect = metrics.rect(for: anchor)
            var updated = item
            updated.startDay = max(0, metrics.day(forX: anchorRect.minX + offset.width))
            updated.row = max(0, metrics.row(forY: anchorRect.minY + offset.height))
            if updated.startDay != item.startDay || updated.row != item.row {
                chart.update(updated)
            }
        }
    }

    // MARK: - Gesture commits

    private func commitMove(_ item: GanttItem, translation: CGSize, predictedEndTranslation: CGSize) {
        guard let state = moveState else { return }
        // Where the live preview showed it landing (see `landedMove`),
        // through the same function.
        let result = moved(state.dragged, primary: state.primary, columns: state.days, rows: state.rows, lands: true)
        if result.chart != chart {
            undoManager?.setActionName(
                result.drop.changes ? (result.drop.to == nil ? "Remove from Summary Task" : "Add to Summary Task")
                    : state.itemIDs.count > 1 ? "Move Objects" : "Move \(item.kind.displayName)")
            chart = result.chart
        }
        moveState = nil
        if result.drop.changes, let joined = result.drop.to { flashGroup(joined) }
        // Re-evaluate anchoring now that the drag has settled: any
        // annotation just dragged may have landed next to a different
        // schedule item (or none at all), and any schedule item just
        // dragged may have carried anchored annotations along with it
        // (already reflected live via `effectiveRect`) whose stored
        // fallback position now needs to catch up — see
        // `updateImplicitAnchor`/`resyncAnchoredItems`. A fast fling
        // (release while still carrying momentum, per the gap between
        // `translation` and where the drag's own predicted end lands)
        // always breaks an anchor outright — see `anchorBreakFlingDistance`.
        let flingDistance = hypot(predictedEndTranslation.width - translation.width,
                                   predictedEndTranslation.height - translation.height)
        let isFling = flingDistance > Self.anchorBreakFlingDistance
        for id in state.itemIDs {
            guard let moved = chart.item(withID: id) else { continue }
            updateImplicitAnchor(for: moved, fling: isFling)
        }
        resyncAnchoredItems()
        autoScrollIfNeeded(itemIDs: [state.primary], translation: .zero)
    }

    /// The chart with a move applied by `Grouping.moved`, its bounds grown to
    /// hold it: one going before the project's first day pulls the start
    /// earlier, renumbering every day, and one past the end extends it.
    private func moved(_ dragged: Set<UUID>, primary: UUID, columns: Int, rows: Int, lands: Bool) -> (chart: ChartModel, drop: Grouping.Drop) {
        let leads = expandedWithDescendants(dragged)
        let moving = leads.union(chart.connectedItemIDs(to: leads))
        var base = chart
        let earliest = chart.items.filter { moving.contains($0.id) && $0.kind != .separator }
            .map { moveAxis.shifted($0.startDay, byColumns: columns) }.min() ?? 0
        if earliest < 0 { base.extendStart(byDays: -earliest) }
        var result = Grouping.moved(base, dragged, primary: primary, columns: columns, lanes: rows, lands: lands)
        for item in result.chart.items where moving.contains(item.id) {
            result.chart.rowCount = max(result.chart.rowCount, item.row + 3)
            result.chart.extendEnd(toCoverDay: result.chart.seriesEnd(of: item))
        }
        return result
    }

    /// Keyboard equivalent of `commitMove`, for nudging the selection one
    /// day/row at a time via the arrow keys (see the `.onKeyPress` in
    /// `pageContent`), through the same function. A nudge never changes
    /// what group anything is in: Tab does that from the keyboard.
    private func nudgeSelection(dayDelta: Int, rowDelta: Int) {
        guard case .items(let selected) = selection else { return }
        let ids = selected.filter { chart.item(withID: $0)?.isLocked != true }
        guard let first = chart.items.filter({ ids.contains($0.id) }).min(by: { $0.row < $1.row }) else { return }
        let updated = moved(ids, primary: first.id, columns: dayDelta, rows: rowDelta, lands: false).chart
        guard updated != chart else { return }
        undoManager?.setActionName(ids.count > 1 ? "Move Objects" : "Move \(first.kind.displayName)")
        chart = updated
        autoScrollIfNeeded(itemIDs: ids, translation: .zero)
    }

    /// Applies a vertical resize delta to `item`, shared by `commitResize`
    /// (which persists the result) and `resizedRect` (which
    /// previews it live while the drag is still in progress) so the two
    /// never disagree — previously the live preview moved the dragged
    /// edge pixel-for-pixel while the commit instead applied a
    /// row-relative, clamped `sizeScale`/`heightRows` change, so the
    /// object visibly "snapped back" the instant the drag ended. Text,
    /// callouts, and text boxes aren't pinned to a single row's height
    /// (see `GanttItem.heightRows`), so they're free to grow well past
    /// it; every other (schedule-bound) kind stays governed by the
    /// existing single-row-relative `sizeScale`.
    private func verticallyResized(_ item: GanttItem, edge: ResizeEdge, delta: CGFloat) -> GanttItem {
        var updated = item
        let signedDelta = edge == .top ? -delta : delta
        let rowsDelta = Double(signedDelta) / Double(metrics.baseHeight(for: item.kind))
        if item.kind == .text || item.kind == .textBox || item.kind == .callout {
            updated.heightRows = min(60, max(0.3, item.heightRows + rowsDelta))
        } else {
            updated.sizeScale = min(1.6, max(0.5, item.sizeScale + rowsDelta))
        }
        return updated
    }

    /// A box resized by `change`, on whole days and whole rows, at least
    /// one of each. Its left edge keeps its right one where it is, and its
    /// top edge its bottom one, which moves its row. Shared by
    /// `commitResize` and `resizedRect`, so the preview is exactly
    /// what lands.
    private func resizedBox(_ item: GanttItem, change: ResizeChange) -> GanttItem {
        var updated = item
        if let (edge, delta) = change.horizontal {
            // In columns, which with weekends hidden are working days.
            let columns = Double(delta / metrics.dayWidth)
            let axis = metrics.axis
            switch edge {
            case .right:
                let end = axis.hidesWeekends ? axis.edge(item.endDay, movedBy: columns, bias: .end)
                                             : item.startDay + (item.durationDays + columns.rounded()).rounded()
                updated.durationDays = max(1, end - item.startDay)
            case .left:
                let end = item.endDay
                let moved = axis.hidesWeekends ? axis.edge(item.startDay, movedBy: columns, bias: .start)
                                               : (item.startDay + columns.rounded()).rounded()
                let start = min(end - 1, max(0, moved))
                updated.startDay = start
                updated.durationDays = end - start
            default: break
            }
        }
        if let (edge, delta) = change.vertical {
            // In rows as seen, so an edge passes over folded ones.
            let folding = metrics.folding
            let lanes = Int((Double(delta) / Double(metrics.rowHeight)).rounded())
            func moved(_ row: Int) -> Int { folding.row(ofLane: max(0, folding.lane(ofRow: row) + lanes)) }
            let height = max(1, Int(item.heightRows.rounded()))
            switch edge {
            case .top:
                let bottom = item.row + height
                let row = min(bottom - 1, max(0, bottom - 60, moved(item.row)))
                updated.row = row
                updated.heightRows = Double(bottom - row)
            case .bottom:
                let last = lanes == 0 ? item.row + height - 1 : moved(item.row + height - 1)
                updated.heightRows = Double(min(60, max(1, last - item.row + 1)))
            default: break
            }
        }
        return updated
    }

    /// How long dragging a task's end makes it, for the commit and for the
    /// deadline marks while the drag is live; nil for any other resize.
    private func endResizedDuration(of item: GanttItem, change: ResizeChange) -> Double? {
        guard item.kind == .task, let (edge, delta) = change.horizontal, edge == .right, delta != 0 else { return nil }
        let dayDelta = Double(delta / metrics.dayWidth)
        guard metrics.hidesWeekends else { return max(1, (item.durationDays + dayDelta).rounded()) }
        // Onto a column boundary, ending on the working day to its left.
        return max(1, metrics.axis.edge(item.endDay, movedBy: dayDelta, bias: .end) - item.startDay)
    }

    /// Applies a resize change to `item`. A corner handle supplies both
    /// `horizontal` and `vertical` at once (dragged simultaneously as a
    /// single gesture), so both take effect together as one undo step;
    /// an edge handle supplies just the one it controls.
    private func commitResize(_ item: GanttItem, change: ResizeChange) {
        defer { resizeState = nil }
        if item.kind == .box {
            let updated = resizedBox(item, change: change)
            guard updated != item else { return }
            undoManager?.setActionName("Resize \(item.kind.displayName)")
            chart.update(updated)
            autoScrollIfNeeded(itemIDs: [item.id], translation: .zero)
            return
        }
        var updated = item
        var didChange = false

        if let (edge, delta) = change.horizontal, delta != 0,
           item.kind == .textBox || item.kind == .arrow || item.kind == .callout {
            // Point-based, not day-based (see `GanttItem.widthPoints`'s
            // doc comment): none of these should scale with `dayWidth`
            // the way a task's width does, so this resizes directly in
            // points rather than going through a day delta. Only a
            // left-edge drag also touches `startDay` — still
            // legitimately day-based, since that's the item's
            // *position*, not its size — to keep the right edge fixed
            // while only the left one moves.
            let currentWidth = item.widthPoints ?? CGFloat(item.fallbackWidthPoints)
            switch edge {
            case .right:
                updated.widthPoints = max(40, currentWidth + delta)
                didChange = true
            case .left:
                let newWidth = max(40, currentWidth - delta)
                let actualDelta = currentWidth - newWidth
                updated.widthPoints = newWidth
                updated.startDay = max(0, metrics.day(forX: metrics.xForDay(item.startDay) + actualDelta))
                didChange = true
            default: break
            }
        } else if let (edge, delta) = change.horizontal, delta != 0, item.kind == .task {
            switch edge {
            case .right:
                updated.durationDays = endResizedDuration(of: item, change: change) ?? item.durationDays
                chart.extendEnd(toCoverDay: item.startDay + updated.durationDays)
                didChange = true
            case .left:
                let dayDelta = Double(delta / metrics.dayWidth).rounded()
                // With weekends hidden, onto a column boundary, starting on
                // the working day to its right.
                let newDuration = metrics.hidesWeekends
                    ? max(1, item.endDay - metrics.axis.edge(item.startDay, movedBy: Double(delta / metrics.dayWidth), bias: .start))
                    : max(1, item.durationDays - dayDelta)
                // If shrinking the duration from the left would push the
                // start before day 0, shift the whole project's start
                // earlier first so the fixed end day still lands where
                // expected once startDay is recomputed below.
                let prospectiveStart = item.endDay - newDuration
                if prospectiveStart < 0 {
                    chart.extendStart(byDays: -prospectiveStart)
                }
                // Recompute the start from the unchanged end day (now
                // read back post-shift) rather than applying `dayDelta`
                // directly, so dragging the left border never drifts the
                // right edge even after the duration floor clamps.
                let anchorEndDay = chart.item(withID: item.id)?.endDay ?? item.endDay
                updated.durationDays = newDuration
                updated.startDay = max(0, anchorEndDay - newDuration)
                didChange = true
            default: break
            }
        }

        if let (edge, delta) = change.vertical, delta != 0, item.kind != .timeBar, item.kind != .arrow {
            updated = verticallyResized(updated, edge: edge, delta: delta)
            didChange = true
        }

        guard didChange else { return }
        undoManager?.setActionName("Resize \(item.kind.displayName)")
        // A working-day task's end sets how many working days it now covers.
        if updated.isWorkingDayTask, change.horizontal != nil {
            updated.workDays = max(1, chart.workingDayCount(for: updated))
        }
        chart.update(updated)
        // Not `.textBox`/`.arrow`: only task/milestone can have
        // dependencies (see `GanttItem.isConnectable`), so there's
        // nothing for a reschedule to propagate.
        if let (edge, _) = change.horizontal, item.kind == .task {
            switch edge {
            case .right, .left:
                chart.rescheduleAfterMove(of: item.id, previousStartDay: item.startDay, previousEndDay: item.endDay)
            default: break
            }
        }
        autoScrollIfNeeded(itemIDs: [item.id], translation: .zero)
    }

    private func commitRotate(_ item: GanttItem, rotation: Double) {
        undoManager?.setActionName("Rotate \(item.kind.displayName)")
        var updated = item
        updated.rotation = rotation
        chart.update(updated)
        rotateState = nil
    }

    private func commitCalloutTail(_ item: GanttItem, tip: CGSize) {
        undoManager?.setActionName("Resize \(item.kind.displayName)")
        var updated = item
        updated.calloutTailTip = tip
        chart.update(updated)
        calloutTailDragState = nil
    }

    /// Completes a connect drag. The relationship's type falls out of the
    /// gesture itself: `anchor` is the handle the drag started from (the
    /// predecessor's end), and the drop handle it was released on picks
    /// the successor's end — so dragging from the right handle onto the
    /// target's start handle is the familiar finish-to-start, and the
    /// other three combinations give the other three types. Both the
    /// target and the anchor come from the same helpers that drove the
    /// live highlight, so a release always commits what was shown.
    private func commitConnect(from item: GanttItem, anchor: DependencyAnchor, at location: CGPoint) {
        connectState = nil
        guard let target = connectTarget(of: item.id, at: location) else { return }
        let type = DependencyType(predecessorAnchor: anchor,
                                  successorAnchor: connectDropAnchor(for: target, at: location))
        undoManager?.setActionName("Connect \(item.kind.displayName)")
        chart.addDependency(from: item.id, to: target.id, type: type)
    }

    // MARK: - Drop, delete, zoom

    private func handleDrop(values: [String], location: CGPoint) -> Bool {
        guard let raw = values.first, let payload = PaletteDragPayload(rawValue: raw) else {
            return false
        }
        switch payload {
        case .kind(let kind):
            return addItem(kind: kind, at: location)
        case .resource(let resourceID):
            return allocateDroppedResource(resourceID, at: location)
        case .marker(let markerID):
            return applyDroppedMarker(markerID, at: location)
        }
    }

    /// A marker dragged out of the markers palette and released over a
    /// task, milestone, or summary: puts it there, a level marker at its
    /// drop level. Released anywhere else it's discarded, as a resource is.
    private func applyDroppedMarker(_ markerID: UUID, at location: CGPoint) -> Bool {
        resourceDropTargetID = nil
        guard let targetID = markerDropTarget(atLocation: location),
              let marker = chart.marker(withID: markerID)
        else { return false }
        var updated = chart
        guard updated.setMarker(markerID, on: [targetID], level: marker.clampedLevel(nil)) else { return false }
        undoManager?.setActionName("Mark \(marker.name)")
        chart = updated
        selection = .items([targetID])
        return true
    }

    /// A resource dragged out of the resources palette and released over
    /// a task: allocates it there. Released anywhere else it's simply
    /// discarded — there's nothing for a resource to become on empty
    /// canvas, so a miss is a no-op rather than an error.
    private func allocateDroppedResource(_ resourceID: UUID, at location: CGPoint) -> Bool {
        resourceDropTargetID = nil
        guard let targetID = resourceDropTarget(atLocation: location),
              let resource = chart.resource(withID: resourceID),
              let target = chart.item(withID: targetID),
              !target.resourceIDs.contains(resourceID)
        else { return false }
        undoManager?.setActionName("Allocate \(resource.name)")
        chart.allocate(resourceID: resourceID, to: targetID)
        selection = .items([targetID])
        return true
    }

    /// The chart with a new object of `kind` dropped at `location`: on the
    /// day and row there, in the group whose rows it lands on, if any (see
    /// `Grouping`). What a palette drag lights up and what its drop does
    /// both come from here.
    private func placed(kind: PrimitiveKind, at location: CGPoint) -> (chart: ChartModel, itemID: UUID, summaryID: UUID?) {
        // The nearest column boundary's day, which with weekends hidden is a weekday.
        let day = max(0, metrics.axis.day(atColumn: Double((location.x - metrics.leadingWidth) / metrics.dayWidth).rounded()))
        let row = metrics.row(forY: location.y)
        let item = chart.newItem(kind: kind, day: day, row: row)
        var updated = chart
        updated.insertNewItem(item)
        updated.rowCount = max(updated.rowCount, row + Int(item.heightRows.rounded(.up)) + 2)
        let summaryID = Grouping.drop(of: item.id, from: chart, landed: updated, dragged: [item.id]).to
        if let summaryID { Grouping.join([item.id], to: summaryID, in: &updated) }
        return (updated, item.id, summaryID)
    }

    private func addItem(kind: PrimitiveKind, at location: CGPoint) -> Bool {
        let result = placed(kind: kind, at: location)
        undoManager?.setActionName("Add \(kind.displayName)")
        chart = result.chart
        // A text/callout/text box dropped near an existing task,
        // milestone, or summary implicitly glues itself there — see
        // `updateImplicitAnchor`.
        if let item = chart.item(withID: result.itemID) { updateImplicitAnchor(for: item) }
        selection = .items([result.itemID])
        isCanvasFocused = true
        if let summaryID = result.summaryID { flashGroup(summaryID) }
        return true
    }

    /// Adds an object of `kind` without a drag (Insert, or a palette
    /// double-click): in the row after the last one in use, from where the
    /// selected schedule item finishes or else the first weekday in view.
    /// With a swimlane selected, or something in one, it goes in that.
    private func insertItem(kind: PrimitiveKind) {
        let selectedID: UUID? = {
            if case .items(let ids) = selection, ids.count == 1 { return ids.first }
            return nil
        }()
        let visibleLeft = viewport?.visibleRect.minX ?? 0
        let column = ((visibleLeft - metrics.leadingWidth) / metrics.dayWidth).rounded(.up)
        let firstVisibleDay = Int(max(0, metrics.axis.day(atColumn: Double(max(0, column)))).rounded(.up))
        let point = chart.insertionPoint(selectedID: selectedID, firstVisibleDay: firstVisibleDay)
        var updated = chart
        let beside = selectedID.flatMap { chart.item(withID: $0)?.row }
        let lane = selectedSwimlaneID ?? beside.flatMap { chart.swimlanes.at(row: $0)?.id }
        let row = lane.flatMap { updated.freeRow(inSwimlane: $0, after: beside ?? -1) } ?? point.row
        let item = updated.newItem(kind: kind, day: point.day, row: row)
        updated.insertNewItem(item)
        updated.rowCount = max(updated.rowCount, row + Int(item.heightRows.rounded(.up)) + 2)
        undoManager?.setActionName("Add \(kind.displayName)")
        chart = updated
        selection = .items([item.id])
        isCanvasFocused = true
    }

    private func deleteSelection() {
        switch selection {
        case .items(let selected):
            // A locked object stays; with only locked ones selected, nothing happens.
            let ids = selected.filter { chart.item(withID: $0)?.isLocked != true }
            guard !ids.isEmpty else { return }
            if ids.count == 1, let id = ids.first {
                let name = chart.item(withID: id)?.kind.displayName ?? "Object"
                undoManager?.setActionName("Delete \(name)")
            } else {
                undoManager?.setActionName("Delete Objects")
            }
            chart.removeItems(ids: ids)
        case .dependency(let id):
            undoManager?.setActionName("Delete Dependency")
            chart.removeDependency(id: id)
        case .swimlane(let id):
            perform(.deleteSwimlane(id))
        // A resource isn't on the canvas, so the canvas's Delete key
        // doesn't remove it — the palette's context menu and the
        // inspector's Delete button do, where what's being deleted is
        // actually in view.
        case .resource, .marker, .background, nil:
            return
        }
        selection = nil
    }

    private var magnifyGesture: some Gesture {
        MagnifyGesture()
            .onChanged { value in
                let base = pinchBaseZoom ?? zoom
                if pinchBaseZoom == nil { pinchBaseZoom = zoom }
                zoom = min(3, max(0.05, base * value.magnification))
            }
            .onEnded { _ in
                pinchBaseZoom = nil
                onZoomSettled()
            }
    }
}

// MARK: - Grid

/// Timeline header, day/week/month lines, weekend shading, and row lines.
struct GridLayer: View {
    let chart: ChartModel
    let metrics: ChartMetrics

    private var theme: ChartTheme { chart.theme }

    /// A grid line at one of the grid's relative strengths, in the
    /// theme's colour and scaled by its overall strength.
    private func gridLine(_ strength: Double) -> Color {
        (theme.gridColor?.color ?? .gray).opacity(strength * theme.gridStrength)
    }

    private var headerText: Color { theme.headerText?.color ?? .secondary }
    private var faintHeaderText: Color { theme.headerText?.color.opacity(0.55) ?? .gray.opacity(0.35) }

    var body: some View {
        Canvas { context, size in
            let scale = TimeScaleLayout(chart: chart, metrics: metrics)

            // Header band.
            let header = CGRect(x: 0, y: metrics.headerTop, width: size.width, height: metrics.headerHeight)
            context.fill(Path(header), with: .color(theme.headerBackground?.color ?? .gray.opacity(0.08)))

            // Today marker, shown only while the current date falls within
            // the project's span.
            let todayDay = chart.day(for: .now)
            if todayDay >= 0 && todayDay <= chart.projectDurationDays {
                let todayX = metrics.xForDay(todayDay)
                var todayLine = Path()
                todayLine.move(to: CGPoint(x: todayX, y: metrics.timelineTop))
                todayLine.addLine(to: CGPoint(x: todayX, y: size.height))
                context.stroke(todayLine, with: .color(theme.todayLine?.color ?? .red),
                                style: StrokeStyle(lineWidth: 1.5, lineCap: .round, dash: [2, 3]))
            }

            // Weekend shading, where the resolution still reads it.
            for weekend in scale.weekends {
                let rect = CGRect(x: weekend.x, y: metrics.gridTop, width: weekend.width, height: metrics.chartHeight)
                context.fill(Path(rect), with: .color(theme.weekendColor?.color ?? .gray.opacity(0.06)))
            }

            // Horizontal row lines.
            for lane in 0...metrics.laneCount {
                let y = metrics.yForLane(lane)
                var line = Path()
                line.move(to: CGPoint(x: 0, y: y))
                line.addLine(to: CGPoint(x: size.width, y: y))
                context.stroke(line, with: .color(gridLine(0.12)), lineWidth: 0.5)
            }

            // The resolution's boundaries, with the next-finer level's as sublines.
            for boundary in scale.lines {
                var line = Path()
                line.move(to: CGPoint(x: boundary.x, y: metrics.gridTop))
                line.addLine(to: CGPoint(x: boundary.x, y: size.height))
                context.stroke(line, with: .color(gridLine(boundary.strength)), lineWidth: boundary.width)
            }

            // Each period's name, and the detail in its cells.
            for label in scale.labels {
                let text = label.major
                    ? Text(label.text).font(.caption).foregroundStyle(headerText)
                    : Text(label.text).font(.system(size: label.size)).foregroundStyle(faintHeaderText)
                context.draw(text,
                             at: CGPoint(x: label.x, y: metrics.headerTop + metrics.headerHeight * label.y),
                             anchor: label.centered ? .center : .leading)
            }
        }
    }
}

// MARK: - Copy Chart command

/// Exposes the focused document window's "Copy Chart" action (see
/// `GanttCanvasView.copyWholeChartToClipboard`) to the app-level Edit
/// menu command, mirroring `PrintChartKey`/`PrintMenuCommand` in
/// `PrintSupport.swift` since `.commands` in `MyApp` sits outside any
/// one window's view hierarchy and can't otherwise reach it.
private struct CopyChartKey: FocusedValueKey {
    typealias Value = () -> Void
}

extension FocusedValues {
    var copyChart: (() -> Void)? {
        get { self[CopyChartKey.self] }
        set { self[CopyChartKey.self] = newValue }
    }
}

/// The Edit > Copy Chart menu command, wired to whichever document
/// window currently has focus. Distinct from the standard ⌘C, which
/// stays selection-only (see `GanttCanvasView`'s `.copyable`).
struct CopyChartMenuCommand: View {
    @FocusedValue(\.copyChart) private var copyChart

    var body: some View {
        Button("Copy Chart") { copyChart?() }
            .keyboardShortcut("c", modifiers: [.command, .shift])
            .disabled(copyChart == nil)
    }
}

// MARK: - Copy Style / Paste Style

/// The focused window's Copy Style and Paste Style, each nil when there's
/// nothing to act on: Copy Style needs exactly one object selected, Paste
/// Style a copied style and a selection.
struct StyleActions {
    var copy: (() -> Void)?
    var paste: (() -> Void)?
}

private struct StyleActionsKey: FocusedValueKey {
    typealias Value = StyleActions
}

extension FocusedValues {
    var styleActions: StyleActions? {
        get { self[StyleActionsKey.self] }
        set { self[StyleActionsKey.self] = newValue }
    }
}

/// Edit ▸ Copy Style (⌥⌘C) and Paste Style (⌥⌘V), as in Keynote.
struct StyleMenuCommands: View {
    @FocusedValue(\.styleActions) private var actions

    var body: some View {
        Button("Copy Style") { actions?.copy?() }
            .keyboardShortcut("c", modifiers: [.command, .option])
            .disabled(actions?.copy == nil)
        Button("Paste Style") { actions?.paste?() }
            .keyboardShortcut("v", modifiers: [.command, .option])
            .disabled(actions?.paste == nil)
    }
}

// MARK: - Items

/// One object on the canvas plus its selection handles.
/// Equatable on what it draws, ignoring its callbacks, so `.equatable()`
/// lets SwiftUI skip the body of every item a change didn't touch. The
/// callbacks can be ignored because they don't carry state of their own:
/// they reach the canvas's state through its `@State` storage and
/// bindings, which always read current values, and the `item` they
/// capture is part of the comparison. An item being renamed always
/// re-renders, since its text field's contents aren't compared.
/// One of a repeating item's occurrences after the first, as drawn.
struct PlacedOccurrence: Equatable {
    var percentComplete: Double
    var rect: CGRect
}

struct ItemNodeView: View, Equatable {
    static func == (lhs: ItemNodeView, rhs: ItemNodeView) -> Bool {
        !lhs.isEditing && !rhs.isEditing
            && lhs.item == rhs.item
            && lhs.laterOccurrences == rhs.laterOccurrences
            && lhs.theme == rhs.theme
            && lhs.rect == rhs.rect
            && lhs.rotation == rhs.rotation
            && lhs.tailTip == rhs.tailTip
            && lhs.isSelected == rhs.isSelected
            && lhs.hover === rhs.hover
            && lhs.canGroup == rhs.canGroup
            && lhs.canIndent == rhs.canIndent
            && lhs.canOutdent == rhs.canOutdent
            && lhs.canCollapse == rhs.canCollapse
            && lhs.timeBarLabel == rhs.timeBarLabel
            && lhs.canPasteStyle == rhs.canPasteStyle
            && lhs.canLevelSelection == rhs.canLevelSelection
            && lhs.isCritical == rhs.isCritical
            && lhs.allocatedResources == rhs.allocatedResources
            && lhs.markers == rhs.markers
            && lhs.labelPlacement == rhs.labelPlacement
            && lhs.availableMarkers == rhs.availableMarkers
            && lhs.eligibleForNesting.map(\.id) == rhs.eligibleForNesting.map(\.id)
    }

    let item: GanttItem
    /// The rest of a series, drawn in the item's own colours, and clicked
    /// and dragged as it is.
    let laterOccurrences: [PlacedOccurrence]
    /// The chart's theme, for label type and colour and for the shape's
    /// corners, progress, and outline (see `ChartTheme`).
    let theme: ChartTheme
    let rect: CGRect
    let rotation: Double
    /// Where a callout's tail tip sits (see `GanttItem.resolvedCalloutTailTip`).
    /// Read by `GanttCanvasView.effectiveCalloutTailTip`, not `item`
    /// directly, so a live drag of the tail handle previews before it
    /// commits — the same live-value pattern `rotation` above uses.
    /// Ignored for every other kind.
    let tailTip: CGSize
    let isSelected: Bool
    /// Whether the cursor is currently over this item, set by the canvas
    /// from one continuous-hover stream (see `GanttCanvasView.body`)
    /// rather than tracked locally here — a draw.io-style "partially
    /// selected" preview: handles become visible, and the border shows a
    /// lighter version of the selection outline, without actually
    /// selecting the object.
    let hover: HoverFlag
    /// Read here, in the item's own body, rather than passed in as a
    /// value, so a hover change invalidates only this view (see
    /// `HoverState`).
    private var isHovering: Bool { hover.isOn }
    /// Whether *this* item is the one currently being renamed. Editing
    /// state lives one level up, in `GanttCanvasView`, rather than here —
    /// see that type's `editingItemID` for why.
    let isEditing: Bool
    /// Whether this item is part of a selection that could be grouped, i.e.
    /// whether "Group as Summary Task" is offered in its context menu.
    /// Computed by the canvas, which is the only place that knows the
    /// current selection.
    let canGroup: Bool
    /// Whether Indent and Outdent have anything to do to this item, or the
    /// selection it's part of.
    let canIndent: Bool
    let canOutdent: Bool
    /// Whether this is a summary holding something, which gets an arrow to
    /// collapse it.
    let canCollapse: Bool
    /// Top-level tasks/milestones this item (a summary) could adopt, for
    /// the "Add Existing Task…" context-menu submenu. Empty for any
    /// non-summary kind. Computed by the canvas since it needs to see
    /// every other item in the chart.
    let eligibleForNesting: [GanttItem]
    /// Whether "Level Selected Tasks" has anything to act on for this
    /// item — i.e. whether it (or the multi-selection it belongs to)
    /// holds an allocated task. Computed by the canvas, which is the
    /// only place that can see both the selection and the chart's
    /// resources.
    let canLevelSelection: Bool
    /// The resources allocated to this item, already resolved from
    /// `item.resourceIDs` by the canvas (which owns the chart's resource
    /// list), drawn as mini initial badges on a task's bar.
    let allocatedResources: [Resource]
    /// The markers this item carries, resolved by the canvas (empty when
    /// the chart hides markers), drawn as chips by `MarkerChipStrip`.
    let markers: [AppliedMarker]
    /// Where a schedule item's label goes and what it says, resolved by
    /// the canvas (which sees the chart's defaults) with the same
    /// `LabelPlacement` the SVG renderer uses. Nil for decorations.
    let labelPlacement: LabelPlacement?
    /// Where a time bar's label goes, clear of the others (see
    /// `LabelPlacement.timeBarLabels`). Nil for every other kind.
    let timeBarLabel: CGRect?
    /// Whether to outline this item as part of the critical path —
    /// already false unless the chart is showing it (see
    /// `GanttCanvasView.criticalPath`).
    let isCritical: Bool
    var editingText: Binding<String>
    var renameFieldFocus: FocusState<Bool>.Binding
    var onTap: () -> Void
    var onStartEditing: () -> Void
    var onCommitEditing: () -> Void
    var onCancelEditing: () -> Void
    var onCopyRequest: () -> Void
    /// Whether a style has been copied, for Paste Style in the context menu.
    let canPasteStyle: Bool
    var onCopyStyleRequest: () -> Void
    var onPasteStyleRequest: () -> Void
    var onPasteRequest: () -> Void
    var onGroupRequest: () -> Void
    var onIndentRequest: () -> Void
    var onOutdentRequest: () -> Void
    var onToggleCollapseRequest: () -> Void
    var onLevelSelectionRequest: () -> Void
    var onToggleTimelineRequest: () -> Void
    var onSeparateOccurrencesRequest: () -> Void
    /// Locks this object (or the selection it's part of), or unlocks it.
    var onToggleLockRequest: () -> Void
    /// The chart's markers, for the context menu's Markers submenu.
    let availableMarkers: [MarkerDefinition]
    /// Puts a marker on this item (or the selection it's part of) at a
    /// level, or takes it off when the level is nil.
    var onMarkerRequest: (UUID, Int?) -> Void
    var onSetBaselineRequest: () -> Void
    var onUngroupRequest: () -> Void
    var onRemoveFromParentRequest: () -> Void
    var onAddNewTaskRequest: () -> Void
    var onAddExistingTaskRequest: (UUID) -> Void
    var onMoveChanged: (CGSize) -> Void
    /// `translation`, then the drag's own `predictedEndTranslation` —
    /// the gap between them is how `GanttCanvasView.commitMove` detects
    /// a fast fling for `updateImplicitAnchor`'s `fling` parameter.
    var onMoveEnded: (CGSize, CGSize) -> Void
    /// A drag that starts on a locked object draws a marquee instead.
    var onMarqueeChanged: (CGPoint, CGPoint) -> Void
    var onMarqueeEnded: () -> Void
    var onResizeChanged: (ResizeChange) -> Void
    var onResizeEnded: (ResizeChange) -> Void
    var onConnectChanged: (DependencyAnchor, CGPoint) -> Void
    var onConnectEnded: (DependencyAnchor, CGPoint) -> Void
    var onRotateChanged: (Double) -> Void
    var onRotateEnded: (Double) -> Void
    var onTailChanged: (CGSize) -> Void
    var onTailEnded: (CGSize) -> Void

    @State private var isRotating = false

    private static var criticalHaloWidth: CGFloat { CriticalPathAnalysis.haloWidth }
    private static var criticalColor: Color { CriticalPathAnalysis.highlightColor.color }

    private var color: Color { item.color.color }
    private var showsHandles: Bool { (isSelected || isHovering) && !item.isLocked }
    /// A locked object's own outline gives way to the dashed one drawn
    /// around it (see `lockedOutline`).
    private var drawsSelection: Bool { isSelected && !item.isLocked }
    /// The lighter, hover-only outline treatment — distinct from the full
    /// selection border, and never shown once the item is actually
    /// selected.
    private var isHoverPreview: Bool { isHovering && !isSelected }

    var body: some View {
        // A `ZStack` rather than a `Group`: every part positions itself in
        // page coordinates with `.position`, which relied on a `Group`'s
        // children being flattened into the canvas's own `ZStack`. Wrapped
        // in `.equatable()` (see `GanttCanvasView.itemLayer`) they aren't
        // flattened any more, and would otherwise stack vertically, each
        // part a row lower than the last.
        ZStack(alignment: .topLeading) {
            occurrences
            mainBody
            if !markerChipLayout.isEmpty {
                MarkerChipStrip(layout: markerChipLayout, size: rect.size)
                    .position(x: rect.midX, y: rect.midY)
            }
            sideLabel
            if showsHandles {
                handles
            }
            if canCollapse, item.isCollapsed || isSelected || isHovering {
                collapseArrow
            }
            if isSelected && item.isLocked {
                lockedOutline
            }
        }
    }

    /// The arrow before a summary's bar: pointing right, in the accent
    /// colour, while it's collapsed, and down on an open one that's hovered
    /// or selected. Chrome, never printed or copied.
    private var collapseArrow: some View {
        Button(action: onToggleCollapseRequest) {
            Image(systemName: item.isCollapsed ? "chevron.right" : "chevron.down")
                .font(.system(size: 9, weight: .bold))
                .foregroundStyle(.white)
                .frame(width: 18, height: 18)
                .background(item.isCollapsed ? Color.accentColor : Color(red: 0.357, green: 0.384, blue: 0.439), in: Circle())
                .contentShape(Circle())
        }
        .buttonStyle(.plain)
        .focusable(false)
        .help(item.isCollapsed ? "Expand" : "Collapse")
        .accessibilityLabel(item.isCollapsed ? "Expand \(item.name)" : "Collapse \(item.name)")
        .accessibilityIdentifier("collapseArrow-\(item.name)")
        .position(x: rect.minX - 12, y: rect.midY)
    }

    /// A selected locked object: a dashed outline just outside it, and a
    /// small lock at its corner, where its handles would be.
    private var lockedOutline: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 3)
                .stroke(Color.accentColor, style: StrokeStyle(lineWidth: 1.5, dash: [5, 3]))
                .frame(width: rect.width + 6, height: rect.height + 6)
                .rotationEffect(.degrees(rotation), anchor: .center)
                .position(x: rect.midX, y: rect.midY)
            Image(systemName: "lock.fill")
                .font(.system(size: 9, weight: .semibold))
                .foregroundStyle(Color.accentColor)
                .position(x: rect.maxX + 8, y: rect.minY - 8)
        }
        .allowsHitTesting(false)
    }

    /// The rest of a series: its shape alone, since the first carries the name
    /// and handles.
    private var occurrences: some View {
        ForEach(Array(laterOccurrences.enumerated()), id: \.offset) { index, occurrence in
            occurrenceShape(occurrence)
                .frame(width: occurrence.rect.width, height: occurrence.rect.height)
                .shadow(radius: isSelected ? 3 : (isHoverPreview ? 2 : 1))
                .position(x: occurrence.rect.midX, y: occurrence.rect.midY)
                .onTapGesture(count: 2, perform: onStartEditing)
                .onTapGesture(perform: onTap)
                .gesture(moveDrag)
                .contextMenu { itemMenu }
                .accessibilityIdentifier("canvasOccurrence-\(item.name)-\(index + 2)")
        }
    }

    @ViewBuilder
    private func occurrenceShape(_ occurrence: PlacedOccurrence) -> some View {
        let outline = Color.accentColor.opacity(drawsSelection ? 1 : isHoverPreview ? 0.5 : 0)
        let outlineWidth: CGFloat = drawsSelection ? 2.5 : 1.5
        if item.kind == .milestone {
            MilestoneShape(style: theme.milestoneShape)
                .fill(color.gradient)
                .overlay { MilestoneShape(style: theme.milestoneShape).stroke(outline, lineWidth: outlineWidth) }
        } else {
            let done = CGFloat(min(100, max(0, occurrence.percentComplete)) / 100)
            RoundedRectangle(cornerRadius: barRadius)
                .fill(color.gradient)
                .overlay(alignment: .bottomLeading) {
                    if done > 0, theme.progressStyle == .darkenDone {
                        Rectangle().fill(Color.black.opacity(0.35)).frame(width: occurrence.rect.width * done, height: 4)
                    }
                }
                .overlay(alignment: .trailing) {
                    if theme.progressStyle == .lightenRemaining {
                        Rectangle().fill(Color.white.opacity(0.5)).frame(width: occurrence.rect.width * (1 - done))
                    }
                }
                .clipShape(RoundedRectangle(cornerRadius: barRadius))
                .overlay { RoundedRectangle(cornerRadius: barRadius).strokeBorder(outline, lineWidth: outlineWidth) }
        }
    }

    private var mainBody: some View {
        shapeView
            .frame(width: rect.width, height: rect.height)
            // Rotate the box around its own center *before* `.position`
            // places it on the canvas. Doing this the other way around
            // (position, then rotate) makes SwiftUI rotate around the
            // center of the enclosing canvas instead of this item's own
            // center, since `.position` re-roots the coordinate space its
            // following modifiers operate in.
            .rotationEffect(.degrees(rotation), anchor: .center)
            .position(x: rect.midX, y: rect.midY)
            .onTapGesture(count: 2, perform: onStartEditing)
            .onTapGesture(perform: onTap)
            .gesture(moveDrag)
            .contextMenu { itemMenu }
            // Identifies this item for UI testing (e.g. drag-resize
            // regression coverage) — keyed by name since kind/row/id
            // aren't otherwise convenient to assert against externally.
            .accessibilityIdentifier("canvasItem-\(item.name)")
    }

    @ViewBuilder
    private var itemMenu: some View {
        Button("Copy") { onCopyRequest() }
        Button("Paste") { onPasteRequest() }
        Divider()
        Button("Copy Style") { onCopyStyleRequest() }
        Button("Paste Style") { onPasteStyleRequest() }
            .disabled(!canPasteStyle)
        Divider()
        Button(item.isLocked ? "Unlock" : "Lock") { onToggleLockRequest() }
        if canGroup {
            Divider()
            Button("Group as Summary Task") { onGroupRequest() }
        }
        if canIndent || canOutdent {
            Divider()
            Button("Indent") { onIndentRequest() }
                .disabled(!canIndent)
            Button("Outdent") { onOutdentRequest() }
                .disabled(!canOutdent)
        }
        if canCollapse {
            Divider()
            Button(item.isCollapsed ? "Expand" : "Collapse") { onToggleCollapseRequest() }
        }
        if canLevelSelection {
            Divider()
            Button("Level Selected Tasks") { onLevelSelectionRequest() }
        }
        if item.isRepeating {
            Divider()
            Button("Separate Occurrences") { onSeparateOccurrencesRequest() }
                .disabled(item.isLocked)
        }
        if item.kind.canShowOnTimeline {
            Divider()
            Button(item.showsOnTimeline ? "Remove from Timeline" : "Add to Timeline") {
                onToggleTimelineRequest()
            }
        }
        if item.kind.canBaseline {
            Button(item.baselineStart == nil ? "Set Baseline" : "Update Baseline") {
                onSetBaselineRequest()
            }
        }
        if ChartModel.canCarryMarkers(item.kind), !availableMarkers.isEmpty {
            markersMenu
        }
        if item.kind == .summary {
            Divider()
            Button("Add New Task") { onAddNewTaskRequest() }
            if !eligibleForNesting.isEmpty {
                Menu("Add Existing Task…") {
                    ForEach(eligibleForNesting) { candidate in
                        Button(candidate.name) { onAddExistingTaskRequest(candidate.id) }
                    }
                }
            }
            Divider()
            Button("Ungroup") { onUngroupRequest() }
        }
        if item.parentID != nil {
            Divider()
            Button("Remove from Summary Task") { onRemoveFromParentRequest() }
        }
    }

    @ViewBuilder
    private var shapeView: some View {
        switch item.kind {
        case .task:
            RoundedRectangle(cornerRadius: barRadius)
                .fill(color.gradient)
                .overlay(alignment: .bottomLeading) {
                    if item.percentComplete > 0, theme.progressStyle == .darkenDone {
                        Rectangle()
                            .fill(Color.black.opacity(0.35))
                            .frame(width: rect.width * CGFloat(min(100, item.percentComplete) / 100), height: 4)
                    }
                }
                .overlay(alignment: .trailing) {
                    // The part still to do, paled, so the done part
                    // reads as the bar at full strength.
                    // While its name is typed the whole bar is paled, since
                    // a text field takes only one colour.
                    if theme.progressStyle == .lightenRemaining {
                        let done = isEditingSplitLabel ? 0 : min(100, max(0, item.percentComplete)) / 100
                        Rectangle()
                            .fill(Color.white.opacity(0.5))
                            .frame(width: rect.width * CGFloat(1 - done))
                    }
                }
                .overlay(alignment: .leading) {
                    if isEditing {
                        TextField("", text: editingText)
                            .textFieldStyle(.plain)
                            .font(labelFont(.callout))
                            .foregroundStyle((isEditingSplitLabel ? barLabelInk.remaining : barLabelInk.start).color)
                            // Clear of the marker chips and resource badges,
                            // as the label is, so what's typed isn't hidden.
                            .padding(.leading, 8 + markerChipLayout.stripWidth)
                            .padding(.trailing, 8 + resourceBadgeStripWidth)
                            .focused(renameFieldFocus)
                            .onSubmit { onCommitEditing() }
                            .onEscape { onCancelEditing() }
                    } else if labelPlacement?.spot ?? .inside == .inside {
                        let ink = barLabelInk
                        if ink.isSplit {
                            // The same label twice, each showing only over
                            // the shade it reads on.
                            let done = rect.width * CGFloat(ink.doneShare)
                            ZStack(alignment: .leading) {
                                barLabel(ink.done)
                                    .mask(alignment: .leading) { Rectangle().frame(width: done) }
                                barLabel(ink.remaining)
                                    .mask(alignment: .trailing) { Rectangle().frame(width: rect.width - done) }
                                    .accessibilityHidden(true)
                            }
                        } else {
                            barLabel(ink.start)
                        }
                    }
                }
                .overlay(alignment: .trailing) {
                    resourceBadges
                }
                .clipShape(RoundedRectangle(cornerRadius: barRadius))
                .overlay {
                    if drawsSelection {
                        RoundedRectangle(cornerRadius: barRadius)
                            .strokeBorder(Color.accentColor, lineWidth: 2.5)
                    } else if isHoverPreview {
                        RoundedRectangle(cornerRadius: barRadius)
                            .strokeBorder(Color.accentColor.opacity(0.5), lineWidth: 1.5)
                    }
                }
                .shadow(radius: isSelected ? 3 : (isHoverPreview ? 2 : 1))
                // Outside the bar rather than on its border, so the
                // selection outline (which is on the border) doesn't
                // hide it — selecting a critical task shouldn't make it
                // look like it stopped being one.
                .background {
                    if isCritical {
                        RoundedRectangle(cornerRadius: barRadius + Self.criticalHaloWidth)
                            .fill(Self.criticalColor)
                            .padding(-Self.criticalHaloWidth)
                    }
                }
        case .milestone:
            MilestoneShape(style: theme.milestoneShape)
                .fill(color.gradient)
                .overlay {
                    if drawsSelection {
                        MilestoneShape(style: theme.milestoneShape).stroke(Color.accentColor, lineWidth: 2.5)
                    } else if isHoverPreview {
                        MilestoneShape(style: theme.milestoneShape).stroke(Color.accentColor.opacity(0.5), lineWidth: 1.5)
                    }
                }
                .shadow(radius: isSelected ? 3 : (isHoverPreview ? 2 : 1))
                // A stroke centred on the outline and drawn beneath the
                // fill: the fill covers its inner half, leaving the same
                // halo width outside the triangle as around a task.
                .background {
                    if isCritical {
                        MilestoneShape(style: theme.milestoneShape)
                            .stroke(Self.criticalColor,
                                    style: StrokeStyle(lineWidth: Self.criticalHaloWidth * 2, lineJoin: .round))
                    }
                }
        case .timeBar:
            RoundedRectangle(cornerRadius: 3)
                .fill(color.opacity(0.8))
                .overlay {
                    if drawsSelection {
                        RoundedRectangle(cornerRadius: 3)
                            .stroke(Color.accentColor, lineWidth: 2)
                    } else if isHoverPreview {
                        RoundedRectangle(cornerRadius: 3)
                            .stroke(Color.accentColor.opacity(0.5), lineWidth: 1.5)
                    }
                }
        case .text:
            Group {
                if isEditing {
                    TextField("", text: editingText)
                        .textFieldStyle(.plain)
                        .font(labelFont(.title3))
                        .foregroundStyle(labelColor(color))
                        .focused(renameFieldFocus)
                        .onSubmit { onCommitEditing() }
                        .onEscape { onCancelEditing() }
                } else {
                    labelText(item.name)
                        .font(labelFont(.title3))
                        .foregroundStyle(labelColor(color))
                        .lineLimit(1)
                }
            }
            // Centered, not leading: `.rotationEffect` below rotates this
            // whole node around `rect`'s center, so the glyphs need to sit
            // there too, or rotating makes the text swing through an arc
            // instead of spinning in place.
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .center)
            .padding(.horizontal, 4)
            .overlay {
                if drawsSelection {
                    RoundedRectangle(cornerRadius: 4)
                        .stroke(Color.accentColor,
                                style: StrokeStyle(lineWidth: 1.5, dash: [4, 3]))
                } else if isHoverPreview {
                    RoundedRectangle(cornerRadius: 4)
                        .stroke(Color.accentColor.opacity(0.5),
                                style: StrokeStyle(lineWidth: 1.5, dash: [4, 3]))
                }
            }
            .contentShape(Rectangle())
        case .separator:
            RoundedRectangle(cornerRadius: 2)
                .fill(color.opacity(0.85))
                .overlay {
                    if drawsSelection {
                        RoundedRectangle(cornerRadius: 2)
                            .stroke(Color.accentColor, lineWidth: 2)
                    } else if isHoverPreview {
                        RoundedRectangle(cornerRadius: 2)
                            .stroke(Color.accentColor.opacity(0.5), lineWidth: 1.5)
                    }
                }
        case .callout:
            CalloutShape(tailTip: tailTip)
                .fill(color.gradient)
                .overlay {
                    editableText(font: .caption, textColor: fillLabelColor)
                        .padding(.horizontal, 8)
                        .padding(.bottom, 8)
                }
                .clipShape(CalloutShape(tailTip: tailTip))
                .overlay {
                    if drawsSelection {
                        CalloutShape(tailTip: tailTip).stroke(Color.accentColor, lineWidth: 2.5)
                    } else if isHoverPreview {
                        CalloutShape(tailTip: tailTip).stroke(Color.accentColor.opacity(0.5), lineWidth: 1.5)
                    }
                }
                .shadow(radius: isSelected ? 3 : (isHoverPreview ? 2 : 1))
        case .textBox:
            RoundedRectangle(cornerRadius: 4)
                .fill(color)
                .overlay(RoundedRectangle(cornerRadius: 4).stroke(item.color.boxBorder.color, lineWidth: 1.2))
                .overlay {
                    editableText(font: .callout, textColor: fillLabelColor)
                        .padding(.horizontal, 8)
                }
                .clipShape(RoundedRectangle(cornerRadius: 4))
                .overlay {
                    if drawsSelection {
                        RoundedRectangle(cornerRadius: 4)
                            .strokeBorder(Color.accentColor, lineWidth: 2.5)
                    } else if isHoverPreview {
                        RoundedRectangle(cornerRadius: 4)
                            .strokeBorder(Color.accentColor.opacity(0.5), lineWidth: 1.5)
                    }
                }
                .shadow(radius: isSelected ? 3 : (isHoverPreview ? 2 : 1))
        case .summary:
            SummaryShape(style: theme.summaryStyle)
                .fill(color.gradient)
                .overlay {
                    if drawsSelection {
                        SummaryShape(style: theme.summaryStyle).stroke(Color.accentColor, lineWidth: 2.5)
                    } else if isHoverPreview {
                        SummaryShape(style: theme.summaryStyle).stroke(Color.accentColor.opacity(0.5), lineWidth: 1.5)
                    }
                }
                .shadow(radius: isSelected ? 3 : (isHoverPreview ? 2 : 1))
                // Only a collapsed one, over critical work folded away in it.
                .background {
                    if isCritical {
                        SummaryShape(style: theme.summaryStyle)
                            .stroke(Self.criticalColor,
                                    style: StrokeStyle(lineWidth: Self.criticalHaloWidth * 2, lineJoin: .round))
                    }
                }
        case .box:
            BoxShapeView(item: item)
                .overlay {
                    // Outside the box's own outline rather than over it, so
                    // a colour or weight change shows while it's selected.
                    if drawsSelection {
                        Rectangle().stroke(Color.accentColor, lineWidth: 1.5)
                            .padding(-item.boxSelectionInset)
                    } else if isHoverPreview {
                        Rectangle().stroke(Color.accentColor.opacity(0.5), lineWidth: 1.5)
                            .padding(-item.boxSelectionInset)
                    }
                }
        case .arrow:
            ZStack(alignment: .top) {
                ArrowShape()
                    .stroke(color, style: StrokeStyle(lineWidth: CGFloat(item.lineWeight), lineCap: .round, lineJoin: .round))
                Group {
                    if isEditing {
                        TextField("", text: editingText)
                            .textFieldStyle(.plain)
                            .font(labelFont(.caption))
                            .multilineTextAlignment(.center)
                            .focused(renameFieldFocus)
                            .onSubmit { onCommitEditing() }
                            .onEscape { onCancelEditing() }
                    } else {
                        labelText(item.name)
                            .font(labelFont(.caption))
                            .foregroundStyle(labelColor(besideLabelColor))
                            .lineLimit(1)
                    }
                }
                .frame(maxWidth: .infinity)
            }
            .contentShape(Rectangle())
            .overlay {
                if drawsSelection {
                    RoundedRectangle(cornerRadius: 4)
                        .stroke(Color.accentColor, style: StrokeStyle(lineWidth: 1.5, dash: [4, 3]))
                } else if isHoverPreview {
                    RoundedRectangle(cornerRadius: 4)
                        .stroke(Color.accentColor.opacity(0.5), style: StrokeStyle(lineWidth: 1.5, dash: [4, 3]))
                }
            }
        }
    }

    // MARK: Marker chips

    /// Each marker, as this item carries it: a flag checked when on, a level
    /// marker with its levels to pick from.
    private var markersMenu: some View {
        Menu("Markers") {
            ForEach(availableMarkers) { definition in
                let current = item.markers.first { $0.markerID == definition.id }
                if definition.kind == .flag {
                    Toggle(definition.name, isOn: Binding(get: { current != nil },
                                                          set: { onMarkerRequest(definition.id, $0 ? definition.dropLevel : nil) }))
                } else {
                    Menu(definition.name) {
                        Picker(definition.name, selection: Binding(
                            get: { current.map { $0.level ?? definition.dropLevel } ?? -1 },
                            set: { onMarkerRequest(definition.id, $0 < 0 ? nil : $0) })) {
                            Text("None").tag(-1)
                            ForEach(Array(definition.levels.enumerated()), id: \.offset) { Text($1).tag($0) }
                        }
                        .pickerStyle(.inline)
                        .labelsHidden()
                    }
                }
            }
        }
    }

    /// Where this item's marker chips go, resolved by the same shared
    /// layout the SVG/print export uses.
    private var markerChipLayout: MarkerChipLayout {
        MarkerChipLayout(markers: markers, kind: item.kind, barSize: rect.size)
    }

    // MARK: Resource badges

    /// Where this task's resource badges go, resolved by the same shared
    /// layout the SVG/print export uses (see `ResourceBadgeLayout`).
    private var resourceBadgeLayout: ResourceBadgeLayout {
        ResourceBadgeLayout(resources: item.kind == .task ? allocatedResources : [], barSize: rect.size)
    }

    private var resourceBadgeStripWidth: CGFloat {
        resourceBadgeLayout.stripWidth
    }

    /// The mini initial icons for the resources allocated to this task.
    /// Non-interactive: the bar underneath keeps its own drag/click
    /// behavior, and allocation is changed from the inspector or by
    /// dropping a resource on the bar, not by clicking a badge.
    @ViewBuilder
    private var resourceBadges: some View {
        let layout = resourceBadgeLayout
        if !layout.isEmpty {
            HStack(spacing: ResourceBadgeLayout.spacing) {
                ForEach(layout.shown) { resource in
                    ResourceBadge(resource: resource, diameter: layout.diameter)
                }
                if layout.overflow > 0 {
                    Circle()
                        .fill(.white.opacity(0.9))
                        .overlay {
                            Text(layout.overflowLabel)
                                .font(.system(size: layout.diameter * 0.4, weight: .semibold))
                                .foregroundStyle(color)
                                .minimumScaleFactor(0.5)
                                .lineLimit(1)
                        }
                        .frame(width: layout.diameter, height: layout.diameter)
                }
            }
            .padding(.trailing, ResourceBadgeLayout.trailingInset)
            .allowsHitTesting(false)
        }
    }

    // MARK: Label text attributes

    /// The item's label font, built from its Text-tab attributes on top
    /// of the semantic font this kind draws with by default.
    private func labelFont(_ base: Font) -> Font {
        item.labelFont(default: base, in: theme)
    }

    /// The colour a label inside the item's fill takes by default: white
    /// or near-black, whichever reads on it.
    private var fillLabelColor: Color { item.defaultTextColor(in: theme).color }

    /// The colours of a task's label inside its bar.
    private var barLabelInk: BarLabelInk { item.barLabelInk(in: theme) }

    /// Whether the name being typed is a label that would change colour
    /// partway along its bar.
    private var isEditingSplitLabel: Bool { isEditing && barLabelInk.isSplit }

    /// A task's label inside its bar, filling the bar's width. Shrinks to
    /// 40%, then ends in "…", as the SVG does.
    private func barLabel(_ ink: ItemColor) -> some View {
        labelText(labelPlacement?.text ?? item.name)
            .font(labelFont(.callout))
            .foregroundStyle(ink.color)
            .lineLimit(1)
            .minimumScaleFactor(0.4)
            .truncationMode(.tail)
            .padding(.leading, 8 + markerChipLayout.stripWidth)
            // Leaves the badges their own strip on the bar's trailing end
            // rather than letting a long label run underneath them.
            .padding(.trailing, 8 + resourceBadgeStripWidth)
            .frame(width: rect.width, alignment: .leading)
    }

    /// The colour of a label beside its shape: the theme's, or the
    /// system's secondary label colour, which follows dark mode.
    private var besideLabelColor: Color { theme.secondaryText?.color ?? .secondary }

    private var barRadius: CGFloat { theme.barCorners.radius(forHeight: rect.height) }

    /// The item's label color, or this kind's own default when the user
    /// hasn't picked one.
    private func labelColor(_ base: Color) -> Color {
        item.textColor?.color ?? base
    }

    /// The label itself, carrying the decorations that only a `Text` can
    /// express (underline, strikethrough).
    private func labelText(_ string: String) -> Text {
        Text(string)
            .underline(item.isUnderlined)
            .strikethrough(item.isStruckThrough)
    }

    /// The editable name text shared by callouts and text boxes: a
    /// multi-line-capable text field while editing (Return inserts a line
    /// break; clicking away or Escape finishes editing), plain multi-line
    /// text otherwise. Both the line alignment and the block's position
    /// within the shape follow the item's stored text alignment.
    @ViewBuilder
    private func editableText(font: Font, textColor: Color) -> some View {
        let blockAlignment = Alignment(horizontal: item.horizontalTextAlign.alignment,
                                        vertical: item.verticalTextAlign.alignment)
        Group {
            if isEditing {
                // `TextField(axis: .vertical)` doesn't reliably treat Return
                // as a literal newline once it's boxed into a fixed-height
                // container on macOS; `TextEditor` always does.
                TextEditor(text: editingText)
                    .font(labelFont(font))
                    .foregroundStyle(labelColor(textColor))
                    .multilineTextAlignment(item.horizontalTextAlign.textAlignment)
                    .lineSpacing(item.extraLineSpacing)
                    .scrollContentBackground(.hidden)
                    .scrollIndicators(.hidden)
                    .background(Color.clear)
                    .focused(renameFieldFocus)
                    .onEscape { onCancelEditing() }
            } else {
                labelText(item.name)
                    .font(labelFont(font))
                    .foregroundStyle(labelColor(textColor))
                    .multilineTextAlignment(item.horizontalTextAlign.textAlignment)
                    .lineSpacing(item.extraLineSpacing)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: blockAlignment)
    }

    /// Name labels drawn above milestones and summary bars, and beside
    /// time bars — kept outside the shape itself rather than painted as
    /// white text on top of it, since the fill under the text can't be
    /// guaranteed to contrast (arbitrary item color, or, for summary
    /// bars, a shape that's mostly unpainted where the label would sit).
    @ViewBuilder
    private var sideLabel: some View {
        switch item.kind {
        case .milestone, .summary, .task:
            placedLabel
        case .timeBar:
            // On either side of its line, wherever there's room; one with no
            // name yet still needs somewhere to be given one.
            let place = timeBarLabel ?? CGRect(x: rect.maxX + 3, y: rect.minY + 2, width: 160, height: 16)
            let label = isEditing && place.width < 160 && place.minX > rect.minX
                ? CGRect(x: place.minX, y: place.minY, width: 160, height: place.height) : place
            editableSideLabel(centered: false)
                .frame(width: label.width + 2, alignment: label.minX < rect.minX ? .trailing : .leading)
                .position(x: label.midX, y: label.midY)
        case .separator:
            labelText(item.name)
                .font(labelFont(.caption))
                .foregroundStyle(labelColor(besideLabelColor))
                .lineLimit(1)
                .frame(width: 160, alignment: .leading)
                .position(x: 88, y: rect.minY - 10)
                .allowsHitTesting(false)
        case .text, .textBox, .callout, .arrow, .box:
            EmptyView()
        }
    }

    /// A schedule item's label outside its shape, where `LabelPlacement`
    /// put it: above a milestone or summary, or beside or before any of
    /// them. A task's label inside its bar is drawn with the bar.
    @ViewBuilder
    private var placedLabel: some View {
        // A hidden label (the label column's, say) still needs somewhere to
        // be renamed: above the shape, where a milestone's usually sits.
        let editingRect = isEditing && item.kind != .task
            ? CGRect(x: rect.midX - LabelPlacement.aboveWidth / 2, y: rect.minY - 19, width: LabelPlacement.aboveWidth, height: 14)
            : nil
        if let placement = labelPlacement, let labelRect = placement.rect ?? editingRect {
            let alignment: Alignment = switch placement.spot {
            case .above: .center
            case .before: .trailing
            default: .leading
            }
            // A task's label outside its bar is the task's own text, so
            // it's renamed where it's read; the field sits in the bar.
            editableSideLabel(centered: placement.spot == .above, text: placement.text,
                              font: labelFont(item.kind == .task ? .callout : .caption),
                              editable: item.kind != .task)
                .frame(width: labelRect.width + 2, alignment: alignment)
                .position(x: labelRect.midX, y: labelRect.midY)
        }
    }

    /// The side label shared by milestones, time bars, and summary bars:
    /// the same click-to-select/double-click-to-edit label, differing only
    /// in whether it centers over the shape or sits beside it.
    @ViewBuilder
    private func editableSideLabel(centered: Bool, text: String? = nil, font: Font? = nil,
                                   editable: Bool = true) -> some View {
        Group {
            if isEditing && editable {
                TextField("", text: editingText)
                    .textFieldStyle(.plain)
                    .font(font ?? labelFont(.caption))
                    .multilineTextAlignment(centered ? .center : .leading)
                    .focused(renameFieldFocus)
                    .onSubmit { onCommitEditing() }
                    .onEscape { onCancelEditing() }
            } else {
                labelText(text ?? item.name)
                    .font(font ?? labelFont(.caption))
                    .foregroundStyle(labelColor(besideLabelColor))
                    .lineLimit(1)
                    .contentShape(Rectangle())
                    .onTapGesture(count: 2, perform: onStartEditing)
                    .onTapGesture(perform: onTap)
            }
        }
    }

    @ViewBuilder
    private var handles: some View {
        // An effort-driven task has no independently draggable duration:
        // its span is derived from its allocated hours and the resources
        // working on it (see `GanttItem.allocatedHours`) exactly as a
        // summary's is derived from its children, so — like a summary —
        // it gets no horizontal handles at all, and the hours are
        // changed in the inspector instead.
        if item.kind == .task && !item.isEffortDriven {
            edgeHandle(.left, help: "Drag to change duration")
            edgeHandle(.right, help: "Drag to change duration")
        } else if item.kind == .textBox || item.kind == .arrow || item.kind == .callout || item.kind == .box {
            edgeHandle(.left, help: "Drag to resize")
            edgeHandle(.right, help: "Drag to resize")
        }
        if item.kind != .timeBar && item.kind != .arrow {
            edgeHandle(.top, help: "Drag to resize")
            edgeHandle(.bottom, help: "Drag to resize")
        }
        // Corners resize both axes in one drag, so they only make sense
        // where both an edgeHandle(.left/.right) and an edgeHandle(.top/
        // .bottom) exist above, i.e. task, text box, callout, and box.
        if (item.kind == .task && !item.isEffortDriven) || item.kind == .textBox || item.kind == .callout
            || item.kind == .box {
            ForEach(ResizeCorner.allCases, id: \.self) { corner in
                cornerHandle(corner)
            }
        }
        if item.isConnectable {
            connectHandle(.start)
            connectHandle(.finish)
        }
        if item.kind == .text || item.kind == .arrow {
            rotationHandle
        }
        if item.kind == .callout {
            calloutTailHandle
        }
    }

    /// A Keynote-style rotation handle: a short stem rising from the top of
    /// the (unrotated) bounding box to a grab handle, both swinging
    /// together around the item's own center as `rotation` changes, plus a
    /// floating degree readout that only appears while actively dragging.
    private var rotationHandle: some View {
        let radians = (rotation - 90) * Double.pi / 180
        let stemInnerRadius = rect.height / 2
        let stemOuterRadius = stemInnerRadius + 18
        let cosR = CGFloat(cos(radians))
        let sinR = CGFloat(sin(radians))
        let stemStart = CGPoint(x: rect.midX + stemInnerRadius * cosR, y: rect.midY + stemInnerRadius * sinR)
        let handlePoint = CGPoint(x: rect.midX + stemOuterRadius * cosR, y: rect.midY + stemOuterRadius * sinR)
        return ZStack {
            Path { path in
                path.move(to: stemStart)
                path.addLine(to: handlePoint)
            }
            .stroke(Color.accentColor.opacity(0.7), lineWidth: 1.5)
            .allowsHitTesting(false)
            if isRotating {
                Text("\(Int(rotation.rounded()))°")
                    .font(.caption2.monospacedDigit())
                    .padding(.horizontal, 6)
                    .padding(.vertical, 3)
                    .background(Color.black.opacity(0.75), in: Capsule())
                    .foregroundStyle(.white)
                    .position(x: handlePoint.x, y: handlePoint.y - 16)
                    .allowsHitTesting(false)
            }
            Circle()
                .fill(Color.white.opacity(0.95))
                .overlay(Circle().stroke(Color.accentColor, lineWidth: 1.5))
                .frame(width: 13, height: 13)
                .position(handlePoint)
                .gesture(rotateDrag)
                .help("Drag to rotate. Hold Shift to snap to 15° increments.")
        }
    }

    /// Where a callout's tail attaches to its body — see
    /// `GanttItem.calloutTailBaseInset`. Not rotation-aware like
    /// `handlePosition(for:)`: callouts, unlike text/arrows, are never
    /// rotatable, so the plain unrotated `rect` is always the right frame.
    private var calloutTailBase: CGPoint {
        CGPoint(x: rect.minX + GanttItem.calloutTailBaseInset, y: rect.maxY)
    }

    /// A grab handle at the tail's tip, draggable to point it anywhere —
    /// the free-form counterpart to `rotationHandle`, using the same
    /// "report the absolute value live, let the caller decide what to
    /// do with it" pattern as `rotateDrag` rather than an incremental
    /// translation, since the tip is just a point, not an angle/edge
    /// that needs decomposing.
    private var calloutTailHandle: some View {
        let base = calloutTailBase
        let tip = CGPoint(x: base.x + tailTip.width, y: base.y + tailTip.height)
        return Circle()
            .fill(Color.white.opacity(0.95))
            .overlay(Circle().stroke(Color.accentColor, lineWidth: 1.5))
            .frame(width: 13, height: 13)
            .position(tip)
            .gesture(calloutTailDrag)
            .help("Drag to point the callout's tail in a different direction")
    }

    private var calloutTailDrag: some Gesture {
        DragGesture(minimumDistance: 1, coordinateSpace: .named("canvas"))
            .onChanged { value in
                let base = calloutTailBase
                onTailChanged(CGSize(width: value.location.x - base.x, height: value.location.y - base.y))
            }
            .onEnded { value in
                let base = calloutTailBase
                onTailEnded(CGSize(width: value.location.x - base.x, height: value.location.y - base.y))
            }
    }

    /// A small square grab point, matching the traditional selection-box
    /// convention (Keynote/PowerPoint/Sketch): a dot centered exactly on
    /// each vertex and each edge midpoint, rather than a bar spanning the
    /// edge. Wrapped in a larger invisible hit area since the visual dot
    /// alone is too small to reliably grab with a mouse.
    private func pointHandle(at position: CGPoint) -> some View {
        ZStack {
            Color.clear.frame(width: 16, height: 16)
            Rectangle()
                .fill(Color.white)
                .overlay(Rectangle().stroke(Color.accentColor, lineWidth: 1))
                .frame(width: 7, height: 7)
        }
        .contentShape(Rectangle())
        .position(position)
    }

    /// A grab point centered on the given border's midpoint, draggable to
    /// resize the item from that edge alone.
    private func edgeHandle(_ edge: ResizeEdge, help: String) -> some View {
        pointHandle(at: handlePosition(for: edge))
            .gesture(resizeDrag(edge))
            .help(help)
            .accessibilityIdentifier("resizeHandle-\(edge.name)-\(item.name)")
    }

    /// A grab point centered on the given corner, draggable to resize the
    /// item along both axes at once.
    private func cornerHandle(_ corner: ResizeCorner) -> some View {
        pointHandle(at: handlePosition(forCorner: corner))
            .gesture(cornerDrag(corner))
            .help("Drag to resize")
    }

    /// Rotates a 2D vector by `degrees`, using the same clockwise-on-a-
    /// Y-down-screen convention as `.rotationEffect`. Shared by handle
    /// placement (rotate the local offset into world space) and drag
    /// decomposition (rotate a world-space drag back into local space).
    private func rotated(_ vector: CGSize, by degrees: Double) -> CGSize {
        let radians = degrees * Double.pi / 180
        let cosR = CGFloat(cos(radians))
        let sinR = CGFloat(sin(radians))
        return CGSize(width: vector.width * cosR - vector.height * sinR,
                      height: vector.width * sinR + vector.height * cosR)
    }

    /// Where the given border's grab handle sits once the item's own
    /// rotation is taken into account, so a rotated text object's handles
    /// swing around with it instead of staying pinned to the unrotated
    /// bounding box.
    private func handlePosition(for edge: ResizeEdge) -> CGPoint {
        let local: CGSize
        switch edge {
        case .left: local = CGSize(width: -rect.width / 2, height: 0)
        case .right: local = CGSize(width: rect.width / 2, height: 0)
        case .top: local = CGSize(width: 0, height: -rect.height / 2)
        case .bottom: local = CGSize(width: 0, height: rect.height / 2)
        }
        let world = rotated(local, by: rotation)
        return CGPoint(x: rect.midX + world.width, y: rect.midY + world.height)
    }

    /// Where the given corner's grab handle sits, following the same
    /// rotation convention as `handlePosition(for:)`.
    private func handlePosition(forCorner corner: ResizeCorner) -> CGPoint {
        let localX = corner.horizontalEdge == .left ? -rect.width / 2 : rect.width / 2
        let localY = corner.verticalEdge == .top ? -rect.height / 2 : rect.height / 2
        let world = rotated(CGSize(width: localX, height: localY), by: rotation)
        return CGPoint(x: rect.midX + world.width, y: rect.midY + world.height)
    }

    // MARK: Gestures

    private var moveDrag: some Gesture {
        DragGesture(minimumDistance: 3, coordinateSpace: .named("canvas"))
            .onChanged { value in
                if item.isLocked { onMarqueeChanged(value.startLocation, value.location) } else { onMoveChanged(value.translation) }
            }
            .onEnded { value in
                if item.isLocked { onMarqueeEnded() } else { onMoveEnded(value.translation, value.predictedEndTranslation) }
            }
    }

    /// The rotation (degrees, 0 = upright) implied by dragging the rotate
    /// handle to `location`, measured around the item's own center. Holding
    /// Shift snaps to 15° increments, matching Keynote's rotate-handle
    /// convention.
    private func rotationAngle(for location: CGPoint) -> Double {
        let center = CGPoint(x: rect.midX, y: rect.midY)
        let radians = atan2(location.y - center.y, location.x - center.x)
        let angle = radians * 180 / .pi + 90
        guard PlatformKeyboard.isShiftDown else { return angle }
        return (angle / 15).rounded() * 15
    }

    private var rotateDrag: some Gesture {
        DragGesture(minimumDistance: 1, coordinateSpace: .named("canvas"))
            .onChanged { value in
                isRotating = true
                onRotateChanged(rotationAngle(for: value.location))
            }
            .onEnded { value in
                isRotating = false
                onRotateEnded(rotationAngle(for: value.location))
            }
    }

    /// The drag's translation, expressed along the item's own (possibly
    /// rotated) axes rather than the screen's, so dragging a rotated
    /// handle outward along its own tilted direction still grows the
    /// object instead of behaving like it's still axis-aligned.
    private func localDelta(for edge: ResizeEdge, translation: CGSize) -> CGFloat {
        let local = rotated(translation, by: -rotation)
        return (edge == .left || edge == .right) ? local.width : local.height
    }

    /// Wraps a single-edge delta into the axis it controls, matching how
    /// `commitResize`/`effectiveRect` distinguish horizontal (left/right)
    /// from vertical (top/bottom) changes.
    private func singleAxisChange(_ edge: ResizeEdge, delta: CGFloat) -> ResizeChange {
        switch edge {
        case .left, .right: ResizeChange(horizontal: (edge, delta))
        case .top, .bottom: ResizeChange(vertical: (edge, delta))
        }
    }

    private func resizeDrag(_ edge: ResizeEdge) -> some Gesture {
        DragGesture(minimumDistance: 1)
            .onChanged { value in
                onResizeChanged(singleAxisChange(edge, delta: localDelta(for: edge, translation: value.translation)))
            }
            .onEnded { value in
                onResizeEnded(singleAxisChange(edge, delta: localDelta(for: edge, translation: value.translation)))
            }
    }

    /// A corner's drag decomposes into both axes at once, so both sides
    /// of the bounding box change together in a single gesture.
    private func cornerDrag(_ corner: ResizeCorner) -> some Gesture {
        DragGesture(minimumDistance: 1)
            .onChanged { value in
                onResizeChanged(cornerChange(corner, translation: value.translation))
            }
            .onEnded { value in
                onResizeEnded(cornerChange(corner, translation: value.translation))
            }
    }

    private func cornerChange(_ corner: ResizeCorner, translation: CGSize) -> ResizeChange {
        let horizontalDelta = localDelta(for: corner.horizontalEdge, translation: translation)
        let verticalDelta = localDelta(for: corner.verticalEdge, translation: translation)
        return ResizeChange(horizontal: (corner.horizontalEdge, horizontalDelta),
                             vertical: (corner.verticalEdge, verticalDelta))
    }

    /// One of the two grab points a dependency can be drawn from: the
    /// start handle off the item's left edge, the finish handle off its
    /// right. Which one is used sets the predecessor end of the
    /// relationship, so the same drag gesture can produce any of the
    /// four types (see `GanttCanvasView.commitConnect`). The finish
    /// handle is filled and the start handle hollow, so the two are
    /// distinguishable at a glance without a label.
    private func connectHandle(_ anchor: DependencyAnchor) -> some View {
        let isStart = anchor == .start
        return Circle()
            .fill(isStart ? Color.white : Color.accentColor)
            .overlay(Circle().stroke(isStart ? Color.accentColor : .white, lineWidth: 1))
            .frame(width: 11, height: 11)
            .position(x: isStart ? rect.minX - 8 : rect.maxX + 8, y: rect.midY)
            .gesture(connectDrag(anchor))
            .help(isStart
                  ? "Drag from this object's start to another object to create a dependency"
                  : "Drag from this object's finish to another object to create a dependency")
    }

    private func connectDrag(_ anchor: DependencyAnchor) -> some Gesture {
        DragGesture(minimumDistance: 1, coordinateSpace: .named("canvas"))
            .onChanged { value in onConnectChanged(anchor, value.location) }
            .onEnded { value in onConnectEnded(anchor, value.location) }
    }
}

// MARK: - Dependency arrows

/// An elbow-routed arrow between two items. Clickable for selection.
/// One relationship's arrow, as the dependency layer draws it.
struct DependencyArrow: Equatable {
    let id: UUID
    let route: DependencyRoute
    let isSelected: Bool
    let isCritical: Bool
}

/// Every dependency arrow on the chart, drawn into one `Canvas`.
///
/// Drawing them as one view per arrow put a couple of hundred views on a
/// large chart that SwiftUI had to re-check on every update. One canvas
/// is a single view, and being `Equatable` on its arrows it isn't redrawn
/// at all unless one of them changes. It doesn't take clicks: the grid
/// beneath it tests a click against the arrows (see
/// `GanttCanvasView.dependencyID(at:)`), which keeps the rest of the page
/// free for the grid's own click-to-deselect and marquee.
struct DependencyLayer: View, Equatable {
    let arrows: [DependencyArrow]
    /// The theme's link colour, width, and corners.
    var theme: ChartTheme = .classic

    /// How far from its line a click still selects an arrow.
    static let hitTolerance: CGFloat = 6

    var body: some View {
        Canvas { context, _ in
            for arrow in arrows {
                let shading: GraphicsContext.Shading
                if arrow.isSelected {
                    shading = .color(.accentColor)
                } else if arrow.isCritical {
                    shading = .color(CriticalPathAnalysis.highlightColor.color)
                } else if let linkColor = theme.linkColor {
                    shading = .color(linkColor.color)
                } else {
                    shading = .style(.secondary)
                }
                let width = CGFloat(theme.linkWidth)
                context.stroke(Self.path(arrow.route.points, corners: theme.linkCorners), with: shading,
                               style: StrokeStyle(lineWidth: arrow.isSelected || arrow.isCritical ? width + 1 : width,
                                                  lineJoin: .round))
                var head = Path()
                head.addLines(arrow.route.arrowHead)
                head.closeSubpath()
                context.fill(head, with: shading)
            }
        }
        .allowsHitTesting(false)
    }

    /// A link's route, its corners rounded when the theme asks.
    static func path(_ points: [CGPoint], corners: LinkCorners) -> Path {
        var path = Path()
        guard corners == .rounded else {
            path.addLines(points)
            return path
        }
        for (index, step) in ThemeGeometry.roundedPolyline(points, radius: 6).enumerated() {
            if index == 0 { path.move(to: step.line) } else { path.addLine(to: step.line) }
            if let curve = step.curve { path.addQuadCurve(to: curve.end, control: curve.control) }
        }
        return path
    }
}

// MARK: - Previews

/// A chart whose items exercise the inspector's Text-tab attributes, so
/// the canvas side of them can be checked without clicking through the
/// app.
private struct StyledLabelPreviewHost: View {
    @State private var chart: ChartModel
    @State private var selection: ChartSelection?
    @State private var zoom: CGFloat = 1
    @State private var rowScale: CGFloat = 1
    @State private var showAnchorLines = false

    init() {
        var model = ChartModel()

        var plainTask = GanttItem(kind: .task, name: "Plain task", row: 0, startDay: 1, durationDays: 6)
        plainTask.color = ItemColor(color: .blue)

        var boldTask = GanttItem(kind: .task, name: "Bold underlined", row: 1, startDay: 1, durationDays: 6)
        boldTask.color = ItemColor(color: .blue)
        boldTask.fontWeight = .bold
        boldTask.isUnderlined = true

        var serifText = GanttItem(kind: .text, name: "Times italic 24", row: 2, startDay: 1, durationDays: 0)
        serifText.fontName = "Times New Roman"
        serifText.fontSize = 24
        serifText.isItalic = true
        serifText.color = ItemColor(color: .purple)

        var spacedBox = GanttItem(kind: .textBox, name: "Double\nspaced\nbox", row: 4, startDay: 1, durationDays: 5)
        spacedBox.lineSpacing = 2
        spacedBox.heightRows = 3
        spacedBox.color = ItemColor(color: .teal)

        var struckMilestone = GanttItem(kind: .milestone, name: "Struck out, red", row: 7, startDay: 4, durationDays: 0)
        struckMilestone.isStruckThrough = true
        struckMilestone.textColor = ItemColor(color: .red)

        model.items = [plainTask, boldTask, serifText, spacedBox, struckMilestone]
        _chart = State(initialValue: model)
    }

    var body: some View {
        GanttCanvasView(chart: $chart, selection: $selection, zoom: $zoom, rowScale: $rowScale,
                        showAnchorLines: $showAnchorLines)
            .frame(width: 560, height: 420)
    }
}

#Preview("Styled labels") {
    StyledLabelPreviewHost()
}

/// Tasks carrying resource allocations, so badge placement can be
/// checked at a roomy bar size, at a narrow one, and past the point
/// where they collapse into a "+N" counter.
private struct ResourceBadgePreviewHost: View {
    @State private var chart: ChartModel
    @State private var selection: ChartSelection?
    @State private var zoom: CGFloat = 1
    @State private var rowScale: CGFloat = 1
    @State private var showAnchorLines = false

    init() {
        var model = ChartModel()
        let names = ["Ana", "Bob Smith", "Platform Team", "Carol", "Dev Ops"]
        model.resources = names.enumerated().map { offset, name in
            Resource(name: name, color: Resource.palette[offset % Resource.palette.count])
        }

        var solo = GanttItem(kind: .task, name: "One resource", row: 0, startDay: 1, durationDays: 8)
        solo.resourceIDs = [model.resources[0].id]

        var pair = GanttItem(kind: .task, name: "Two resources", row: 1, startDay: 1, durationDays: 8)
        pair.resourceIDs = model.resources.prefix(2).map(\.id)

        var crowded = GanttItem(kind: .task, name: "Five resources", row: 2, startDay: 1, durationDays: 10)
        crowded.resourceIDs = model.resources.map(\.id)

        var narrow = GanttItem(kind: .task, name: "Short", row: 3, startDay: 1, durationDays: 2)
        narrow.resourceIDs = model.resources.prefix(3).map(\.id)

        var effort = GanttItem(kind: .task, name: "120h of work", row: 4, startDay: 1, durationDays: 5)
        effort.resourceIDs = model.resources.prefix(2).map(\.id)
        effort.allocatedHours = 120

        model.items = [solo, pair, crowded, narrow, effort]
        model.recomputeEffortDrivenDurations()
        _chart = State(initialValue: model)
    }

    var body: some View {
        GanttCanvasView(chart: $chart, selection: $selection, zoom: $zoom, rowScale: $rowScale,
                        showAnchorLines: $showAnchorLines)
            .frame(width: 620, height: 380)
    }
}

#Preview("Resource badges") {
    ResourceBadgePreviewHost()
}

/// Which end of a connect target a drop lands on.
enum ConnectDrop {
    /// How far a connect handle sits beyond its object's edge.
    static let handleOffset: CGFloat = 8
    /// How close to a handle a drop has to land to count as on it.
    static let handleHitRadius: CGFloat = 8

    /// The nearer end of a bar. A milestone has no length, so anywhere on
    /// its shape means its start, and only its finish handle its finish:
    /// a link into a milestone almost always means finish-to-start.
    static func anchor(for kind: PrimitiveKind, rect: CGRect, at location: CGPoint) -> DependencyAnchor {
        if kind == .milestone {
            let finish = CGPoint(x: rect.maxX + handleOffset, y: rect.midY)
            return hypot(location.x - finish.x, location.y - finish.y) <= handleHitRadius ? .finish : .start
        }
        return location.x < rect.midX ? .start : .finish
    }
}
