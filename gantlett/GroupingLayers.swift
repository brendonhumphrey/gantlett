import SwiftUI

// What the canvas draws around summaries and the things glued to them. All
// of it is chrome, never printed or copied. The views here that read the
// hover do so in their own bodies, so moving the pointer redraws them and
// not the canvas (see `HoverState`).

/// A summary's region (see `Grouping.region`), tinted.
struct GroupRegionView: View {
    enum Style {
        /// At rest, or with a drag within it.
        case resting
        /// Something in hand would join it.
        case joining
        /// Something in hand would leave it.
        case leaving
    }

    let rects: [CGRect]
    var style: Style = .resting

    var body: some View {
        let path = Self.path(rects)
        switch style {
        case .resting:
            Self.tint(path, .accentColor, fill: 16, edge: 70)
        case .joining:
            Self.tint(path, .accentColor, fill: 34, edge: 200)
        case .leaving:
            Self.tint(path, Color(red: 0.42, green: 0.447, blue: 0.502), fill: 14, edge: 150, dash: [5, 3])
        }
    }

    static func path(_ rects: [CGRect]) -> Path {
        var path = Path()
        for rect in rects where rect.height > 2 {
            path.addRoundedRect(in: rect.insetBy(dx: 0, dy: 1), cornerSize: CGSize(width: 6, height: 6))
        }
        return path
    }

    static func tint(_ path: Path, _ color: Color, fill: Double, edge: Double, dash: [CGFloat] = []) -> some View {
        ZStack {
            path.fill(color.opacity(fill / 255))
            path.stroke(color.opacity(edge / 255), style: StrokeStyle(lineWidth: 1.25, dash: dash))
        }
        .allowsHitTesting(false)
    }
}

/// The regions of the summaries that are selected or under the pointer.
struct RestingGroupRegions: View {
    let chart: ChartModel
    let metrics: ChartMetrics
    let selectedIDs: Set<UUID>
    /// Nil while a gesture is under way.
    let hover: HoverState?
    /// One that's flashing, which draws itself.
    let except: UUID?

    var body: some View {
        let shown = selectedIDs.union([hover?.itemID].compactMap { $0 })
        let summaries = chart.items.filter {
            $0.kind == .summary && shown.contains($0.id) && $0.id != except && !metrics.folding.isHidden($0.id)
        }
        ForEach(summaries) { summary in
            GroupRegionView(rects: Grouping.region(of: summary.id, in: chart, metrics: metrics))
        }
    }
}

/// A region flashing once, as something is added to it.
struct GroupFlashView: View {
    static let duration = 0.7

    let rects: [CGRect]
    @State private var strength = 1.0

    var body: some View {
        ZStack {
            GroupRegionView(rects: rects)
            GroupRegionView.tint(GroupRegionView.path(rects), .accentColor, fill: 60, edge: 185)
                .opacity(strength)
        }
        .allowsHitTesting(false)
        .onAppear { withAnimation(.linear(duration: Self.duration)) { strength = 0 } }
    }
}

/// The tag saying which group letting go adds to or removes from.
struct GroupTag: View {
    let text: String
    let joins: Bool
    let rect: CGRect

    /// Beside `beside`, where it doesn't cover the rows it's landing
    /// between: after it, or before it when the window's edge is in the
    /// way; or else by the pointer `at`. Kept within `visible`.
    init(name: String, joins: Bool, beside: CGRect? = nil, at point: CGPoint = .zero, visible: CGRect) {
        let title = Self.title(name: name, joins: joins)
        let size = CGSize(width: ResourceGraphGeometry.textWidth(title, size: 12, weight: .semibold).rounded(.up) + 16, height: 23)
        var origin = CGPoint(x: point.x + 18, y: point.y + 20)
        if let beside {
            let after = beside.maxX + 16 + size.width <= visible.maxX || beside.minX - 16 - size.width < visible.minX
            origin = CGPoint(x: after ? beside.maxX + 10 : beside.minX - 10 - size.width, y: beside.midY - size.height / 2)
        }
        if !visible.isEmpty {
            let seen = visible.insetBy(dx: 6, dy: 6)
            origin.x = max(seen.minX, min(origin.x, seen.maxX - size.width))
            origin.y = max(seen.minY, min(origin.y, seen.maxY - size.height))
        }
        text = title
        self.joins = joins
        rect = CGRect(origin: origin, size: size)
    }

    /// "Add to Design", a long name ending in "…".
    static func title(name: String, joins: Bool) -> String {
        var name = name.split(whereSeparator: \.isWhitespace).joined(separator: " ")
        if name.isEmpty { name = PrimitiveKind.summary.displayName }
        func fits(_ text: String) -> Bool { ResourceGraphGeometry.textWidth(text, size: 12, weight: .semibold) <= 220 }
        if !fits(name) {
            while !name.isEmpty, !fits(name + "…") { name.removeLast() }
            name += "…"
        }
        return (joins ? "Add to " : "Remove from ") + name
    }

    var body: some View {
        Text(text)
            .font(.system(size: 12, weight: .semibold))
            .foregroundStyle(.white)
            .lineLimit(1)
            .frame(width: rect.width, height: rect.height)
            .background(joins ? Color.accentColor : Color(red: 0.294, green: 0.322, blue: 0.369), in: RoundedRectangle(cornerRadius: 5))
            .overlay(RoundedRectangle(cornerRadius: 5).stroke(.white, lineWidth: 1))
            .position(x: rect.midX, y: rect.midY)
            .allowsHitTesting(false)
            .accessibilityIdentifier("groupTag")
    }
}

/// The Group button standing by a selection that could be grouped: centred
/// just above it, where the summary will go, or below when that would cover
/// the dates, and always within the window.
struct FloatingGroupButton: View {
    /// The selection's bounds, on the page.
    let around: CGRect
    /// The top of the page's rows, which the button stays below.
    let ceiling: CGFloat
    let viewport: CanvasViewport?
    let action: () -> Void

    static let size = CGSize(width: 64, height: 26)

    init(around: CGRect, ceiling: CGFloat, viewport: CanvasViewport?, action: @escaping () -> Void) {
        self.around = around
        self.ceiling = ceiling
        self.viewport = viewport
        self.action = action
    }

    /// Where the button goes in the window, which shows `visible` of the
    /// page, or nil when none of the selection is in view.
    static func frame(around: CGRect, ceiling: CGFloat, visible: CGRect) -> CGRect? {
        let seen = around.intersection(visible)
        guard !seen.isNull, !visible.isEmpty else { return nil }
        let gap: CGFloat = 12, edge: CGFloat = 8
        let top = max(edge, ceiling - visible.minY)
        var y = seen.minY - visible.minY - gap - size.height
        if y < top { y = seen.maxY - visible.minY + gap }
        y = max(edge, min(y, visible.height - edge - size.height))
        let x = max(edge, min(seen.midX - visible.minX - size.width / 2, visible.width - edge - size.width))
        return CGRect(origin: CGPoint(x: x, y: y), size: size)
    }

    var body: some View {
        if let viewport, let frame = Self.frame(around: around, ceiling: ceiling, visible: viewport.visibleRect) {
            Button(action: action) {
                Text("Group")
                    .font(.system(size: 12, weight: .semibold))
                    .foregroundStyle(Color.accentColor)
                    .frame(width: Self.size.width, height: Self.size.height)
                    .background(.white, in: RoundedRectangle(cornerRadius: 7))
                    .overlay(RoundedRectangle(cornerRadius: 7).strokeBorder(.black.opacity(0.15)))
                    .contentShape(RoundedRectangle(cornerRadius: 7))
            }
            .buttonStyle(.plain)
            .focusable(false)
            .shadow(color: .black.opacity(0.2), radius: 4, y: 1)
            .help("Group as Summary Task (⌥⌘G)")
            .accessibilityIdentifier("floatingGroup")
            .position(x: frame.midX, y: frame.midY)
        }
    }
}

/// The dotted lines from annotations to what they're glued to.
struct AnchorLinesLayer: View {
    struct Line: Identifiable, Equatable {
        /// The annotation, and what it's glued to.
        var id: UUID
        var anchorID: UUID
        var from: CGPoint
        var to: CGPoint
        /// Drawn whatever the pointer is over.
        var isShown: Bool
    }

    let lines: [Line]
    /// Nil while a gesture is under way.
    let hover: HoverState?

    var body: some View {
        let hovered = hover?.itemID
        Path { path in
            for line in lines where line.isShown || line.id == hovered || line.anchorID == hovered {
                path.move(to: line.from)
                path.addLine(to: line.to)
            }
        }
        .stroke(Color.gray.opacity(0.67), style: StrokeStyle(lineWidth: 1, dash: [4, 3]))
        .allowsHitTesting(false)
    }
}
