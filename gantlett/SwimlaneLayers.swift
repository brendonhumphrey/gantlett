import SwiftUI

/// The swimlanes' tint over their rows, beneath the grid's own lines, with a
/// line along each one's top and bottom (see `SwimlaneLayout`).
struct SwimlaneBandLayer: View {
    let layout: SwimlaneLayout
    let metrics: ChartMetrics

    var body: some View {
        Canvas { context, size in
            Self.draw(layout, in: context, width: size.width, top: 0)
        }
        .frame(width: metrics.contentWidth, height: metrics.contentHeight)
        .allowsHitTesting(false)
    }

    /// Shared with the label column, whose opaque page covers the bands: it
    /// starts `top` down the page.
    static func draw(_ layout: SwimlaneLayout, in context: GraphicsContext, width: CGFloat, top: CGFloat) {
        for block in layout.blocks {
            let band = CGRect(x: 0, y: block.rect.minY - top, width: width, height: block.rect.height)
            context.fill(Path(band), with: .color(block.color.color.opacity(SwimlaneLayout.tint)))
            for y in [band.minY, band.maxY] {
                let line = Path { $0.move(to: CGPoint(x: 0, y: y)); $0.addLine(to: CGPoint(x: width, y: y)) }
                context.stroke(line, with: .color(block.color.color.opacity(SwimlaneLayout.edge)), lineWidth: 1)
            }
        }
    }
}

/// The swimlanes' headings down the page's left edge: click to select, type
/// or double-click to rename, drag to reorder, and drag the bottom edge to
/// make one taller or shorter.
struct SwimlaneHeadingsView: View {
    let layout: SwimlaneLayout
    let metrics: ChartMetrics
    let selectedID: UUID?
    let editingID: UUID?
    @Binding var editingText: String
    let renameFieldFocus: FocusState<Bool>.Binding
    var onSelect: (UUID) -> Void
    var onStartEditing: (UUID) -> Void
    var onCommitEditing: () -> Void
    var onCancelEditing: () -> Void
    /// A drag of a heading, or of its bottom edge, so far down the page.
    var onDrag: (UUID, SwimlaneGrab, CGFloat) -> Void
    var onDragEnded: () -> Void
    /// Moves it so many places among the lanes.
    var onMove: (UUID, Int) -> Void
    var onDelete: (UUID) -> Void

    var body: some View {
        ZStack(alignment: .topLeading) {
            ForEach(layout.blocks) { block in
                heading(block)
                    .offset(y: block.rect.minY)
            }
            // Over every heading, so each edge's strip takes the pointer
            // from the one beneath it too.
            ForEach(layout.blocks) { block in
                Color.clear
                    .contentShape(Rectangle())
                    .frame(width: layout.width, height: 8)
                    .onHover { inside in
                        if inside { PlatformCursor.pushResizeUpDown() } else { PlatformCursor.pop() }
                    }
                    .gesture(drag(block.id, .edge))
                    .offset(y: block.rect.maxY - 4)
                    .accessibilityIdentifier("swimlaneEdge")
            }
        }
        .frame(width: layout.width, height: metrics.contentHeight, alignment: .topLeading)
    }

    private func heading(_ block: SwimlaneLayout.Block) -> some View {
        let isEditing = editingID == block.id
        let place = layout.blocks.firstIndex { $0.id == block.id } ?? 0
        return Rectangle()
            .fill(block.color.color)
            .overlay {
                if isEditing {
                    TextField("Name", text: $editingText, axis: .vertical)
                        .textFieldStyle(.plain)
                        .font(font)
                        .multilineTextAlignment(.center)
                        .foregroundStyle(block.label.color)
                        .focused(renameFieldFocus)
                        .onSubmit(onCommitEditing)
                        .onEscape { onCancelEditing() }
                        .padding(.horizontal, 4)
                } else {
                    // Line by line, where the picture puts them.
                    ForEach(Array(block.lines.enumerated()), id: \.offset) { index, line in
                        let centre = layout.lineCentre(index, in: block)
                        Text(line)
                            .font(font)
                            .foregroundStyle(block.label.color)
                            .fixedSize()
                            .position(x: centre.x, y: centre.y - block.rect.minY)
                    }
                }
            }
            .overlay {
                if selectedID == block.id { Rectangle().strokeBorder(Color.accentColor, lineWidth: 2.5) }
            }
            .frame(width: layout.width, height: max(1, block.rect.height - 1))
            .padding(.vertical, 0.5)
            .contentShape(Rectangle())
            .onTapGesture(count: 2) { onStartEditing(block.id) }
            .onTapGesture { onSelect(block.id) }
            .gesture(drag(block.id, .heading), isEnabled: !isEditing)
            .contextMenu {
                Button("Rename") { onStartEditing(block.id) }
                Divider()
                Button("Move Up") { onMove(block.id, -1) }.disabled(place == 0)
                Button("Move Down") { onMove(block.id, 1) }.disabled(place == layout.blocks.count - 1)
                Divider()
                Button("Delete Swimlane") { onDelete(block.id) }
            }
            .help(block.name)
            .accessibilityElement(children: isEditing ? .contain : .ignore)
            .accessibilityLabel("Swimlane \(block.name)")
            .accessibilityAddTraits(selectedID == block.id ? [.isButton, .isSelected] : .isButton)
            .accessibilityAction { onSelect(block.id) }
            .accessibilityAction(named: "Rename") { onStartEditing(block.id) }
            .accessibilityAction(named: "Move Up") { onMove(block.id, -1) }
            .accessibilityAction(named: "Move Down") { onMove(block.id, 1) }
            .accessibilityIdentifier("swimlaneHeading")
    }

    /// Measured against the window, since what's dragged moves under the
    /// pointer as the preview follows it.
    private func drag(_ id: UUID, _ grab: SwimlaneGrab) -> some Gesture {
        DragGesture(minimumDistance: 3, coordinateSpace: .global)
            .onChanged { onDrag(id, grab, $0.translation.height) }
            .onEnded { _ in onDragEnded() }
    }

    private var font: Font {
        if let family = layout.fontFamily { return .custom(family, size: layout.fontSize).weight(.semibold) }
        return .system(size: layout.fontSize, weight: .semibold)
    }
}

/// What of a swimlane's heading is being dragged.
enum SwimlaneGrab { case heading, edge }

extension ChartModel {
    /// What a drag of a swimlane's heading or bottom edge by `distance` down
    /// the page does, or nil when it hasn't gone far enough to do anything.
    /// A lane changes places with one it has been dragged past the middle of.
    func swimlaneDrag(_ id: UUID, _ grab: SwimlaneGrab, by distance: CGFloat, metrics: ChartMetrics) -> ChartCommand? {
        guard let index = swimlanes.firstIndex(where: { $0.id == id }) else { return nil }
        let lane = swimlanes[index]
        switch grab {
        case .heading:
            func middle(_ lane: Swimlane) -> CGFloat { (metrics.yForRow(lane.row) + metrics.yForRow(lane.end)) / 2 }
            let top = metrics.yForRow(lane.row) + distance, bottom = metrics.yForRow(lane.end) + distance
            let passed = swimlanes[(index + 1)...].count { middle($0) < bottom } - swimlanes[..<index].count { middle($0) > top }
            return passed == 0 ? nil : .moveSwimlane(id, to: index + passed)
        case .edge:
            // In rows as seen, so the edge passes over folded ones.
            let steps = Int((distance / metrics.rowHeight).rounded())
            guard steps != 0 else { return nil }
            let end = metrics.folding.row(ofLane: max(0, metrics.folding.lane(ofRow: lane.end) + steps))
            return .resizeSwimlane(id, rows: end - lane.row)
        }
    }
}
