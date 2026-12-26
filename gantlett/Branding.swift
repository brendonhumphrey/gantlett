import SwiftUI
#if canImport(AppKit)
import AppKit
#endif

// Gantlett's mark, and the launch screens built around it.
//
// The mark is the app's own grammar reduced to a glyph: three bars
// cascading down the chart, joined by a finish-to-start and a
// start-to-start link, ending in a milestone. It's drawn here from the
// same 1024-point geometry as the app icon's layers
// (AppIcon.icon/Assets/*.svg), so the icon, the Mac splash, and the iPad
// launch screen can't drift apart. Change one, change the other.

enum GantlettBrand {
    /// The icon's field: the `automatic-gradient` base in AppIcon.icon,
    /// shaded the way the system renders it (lighter at the top).
    static let fieldTop = Color(red: 0.24, green: 0.33, blue: 0.78)
    static let fieldBottom = Color(red: 0.09, green: 0.12, blue: 0.36)
    static let cyan = Color(red: 0x5E / 255, green: 0xE1 / 255, blue: 0xFF / 255)
    static let mint = Color(red: 0x5F / 255, green: 0xE3 / 255, blue: 0xA1 / 255)
    static let pink = Color(red: 0xFF / 255, green: 0x6F / 255, blue: 0xA8 / 255)
    static let gold = Color(red: 0xFF / 255, green: 0xC5 / 255, blue: 0x3D / 255)

    static let tagline = "Plans, drawn."
}

/// The deep indigo field the mark sits on, with the faint day grid of a
/// chart ruled across it.
struct GantlettBrandBackground: View {
    var body: some View {
        ZStack {
            LinearGradient(colors: [GantlettBrand.fieldTop, GantlettBrand.fieldBottom],
                           startPoint: .top, endPoint: .bottom)
            Canvas { context, size in
                let spacing: CGFloat = 28
                var x: CGFloat = spacing
                var column = 0
                while x < size.width {
                    var line = Path()
                    line.move(to: CGPoint(x: x, y: 0))
                    line.addLine(to: CGPoint(x: x, y: size.height))
                    // A stronger line every seventh column, as the chart
                    // draws at each week boundary.
                    let isWeek = column % 7 == 6
                    context.stroke(line, with: .color(.white.opacity(isWeek ? 0.10 : 0.04)), lineWidth: 1)
                    x += spacing
                    column += 1
                }
            }
        }
    }
}

/// The mark, drawn to fit its frame. `progress` runs 0 to 1 and builds it
/// up in the order a plan is drawn: bars grow in from their start, the
/// links follow, and the milestone lands last. At 1 it's the finished mark.
struct GantlettMark: View, Animatable {
    var progress: Double = 1

    /// Lets `withAnimation` tween `progress`, so the mark draws itself
    /// frame by frame rather than jumping to finished.
    var animatableData: Double {
        get { progress }
        set { progress = newValue }
    }

    // The icon's layers, in its 1024-point space.
    private static let bars: [(rect: CGRect, color: Color)] = [
        (CGRect(x: 152, y: 294, width: 316, height: 112), GantlettBrand.cyan),
        (CGRect(x: 534, y: 456, width: 330, height: 112), GantlettBrand.mint),
        (CGRect(x: 290, y: 620, width: 410, height: 112), GantlettBrand.pink),
    ]
    private static let links: [[CGPoint]] = [
        [CGPoint(x: 468, y: 350), CGPoint(x: 490, y: 350), CGPoint(x: 490, y: 512), CGPoint(x: 500, y: 512)],
        [CGPoint(x: 196, y: 402), CGPoint(x: 196, y: 676), CGPoint(x: 256, y: 676)],
        [CGPoint(x: 700, y: 676), CGPoint(x: 722, y: 676)],
    ]
    private static let arrowTips: [CGPoint] = [
        CGPoint(x: 532, y: 512), CGPoint(x: 288, y: 676), CGPoint(x: 754, y: 676),
    ]
    static let milestoneCentre = CGPoint(x: 842, y: 676)
    /// The artwork's bounds within the 1024 space, which is what gets
    /// fitted to the frame (the icon adds its own margin around it).
    static let artBounds = CGRect(x: 140, y: 280, width: 812, height: 506)

    var body: some View {
        Canvas { context, size in
            let scale = min(size.width / Self.artBounds.width, size.height / Self.artBounds.height)
            let offset = CGPoint(x: (size.width - Self.artBounds.width * scale) / 2 - Self.artBounds.minX * scale,
                                 y: (size.height - Self.artBounds.height * scale) / 2 - Self.artBounds.minY * scale)
            func p(_ point: CGPoint) -> CGPoint {
                CGPoint(x: point.x * scale + offset.x, y: point.y * scale + offset.y)
            }
            func phase(_ start: Double, _ length: Double) -> Double {
                min(1, max(0, (progress - start) / length))
            }

            // Links first, so the bars sit over the lines' ends. Drawn solid
            // into one layer that is then faded as a whole, or each line
            // would show through its own arrowhead.
            let linkPhase = phase(0.55, 0.25)
            if linkPhase > 0 {
                var faded = context
                faded.opacity = 0.88 * linkPhase
                faded.drawLayer { layer in
                    for (index, points) in Self.links.enumerated() {
                        var line = Path()
                        line.addLines(points.map(p))
                        layer.stroke(line, with: .color(.white),
                                     style: StrokeStyle(lineWidth: 22 * scale, lineCap: .round, lineJoin: .round))
                        let tip = p(Self.arrowTips[index])
                        let back = 40 * scale, spread = 25 * scale
                        var head = Path()
                        head.move(to: tip)
                        head.addLine(to: CGPoint(x: tip.x - back, y: tip.y - spread))
                        head.addLine(to: CGPoint(x: tip.x - back, y: tip.y + spread))
                        head.closeSubpath()
                        layer.fill(head, with: .color(.white))
                    }
                }
            }

            for (index, bar) in Self.bars.enumerated() {
                let grow = phase(Double(index) * 0.15, 0.4)
                guard grow > 0 else { continue }
                let eased = 1 - pow(1 - grow, 3)
                var rect = bar.rect
                rect.size.width = max(rect.height, rect.width * eased)
                let shape = Path(roundedRect: CGRect(origin: p(rect.origin),
                                                     size: CGSize(width: rect.width * scale, height: rect.height * scale)),
                                 cornerRadius: rect.height * scale / 2)
                // Solid, so the grid and links don't show through, and lit
                // from above: a glow of its own colour, a soft gloss over
                // the top half, and a bright rim.
                let top = p(CGPoint(x: rect.minX, y: rect.minY))
                let middle = p(CGPoint(x: rect.minX, y: rect.midY))
                let bottom = p(CGPoint(x: rect.minX, y: rect.maxY))
                var glowing = context
                glowing.addFilter(.shadow(color: bar.color.opacity(0.45), radius: 34 * scale, y: 14 * scale))
                glowing.fill(shape, with: .color(bar.color))
                context.fill(shape, with: .linearGradient(
                    Gradient(colors: [.clear, GantlettBrand.fieldBottom.opacity(0.28)]),
                    startPoint: middle, endPoint: bottom))
                context.fill(shape, with: .linearGradient(
                    Gradient(colors: [.white.opacity(0.42), .white.opacity(0.04)]),
                    startPoint: top, endPoint: middle))
                context.stroke(shape, with: .linearGradient(
                    Gradient(colors: [.white.opacity(0.75), .white.opacity(0.08)]),
                    startPoint: top, endPoint: bottom), lineWidth: max(0.75, 4 * scale))
            }

            let land = phase(0.8, 0.2)
            if land > 0 {
                // Overshoots a little before settling, like a pin dropping.
                let size = 96 * (land < 1 ? 0.6 + 0.55 * sin(land * .pi * 0.75) : 1)
                let c = p(Self.milestoneCentre)
                let r = size * scale * 1.12
                var diamond = Path()
                diamond.move(to: CGPoint(x: c.x, y: c.y - r))
                diamond.addLine(to: CGPoint(x: c.x + r, y: c.y))
                diamond.addLine(to: CGPoint(x: c.x, y: c.y + r))
                diamond.addLine(to: CGPoint(x: c.x - r, y: c.y))
                diamond.closeSubpath()
                var glowing = context
                glowing.addFilter(.shadow(color: GantlettBrand.gold.opacity(0.55), radius: 44 * scale))
                glowing.fill(diamond, with: .color(GantlettBrand.gold))
                // Two facets, so it catches the light the bars do.
                var facet = Path()
                facet.move(to: CGPoint(x: c.x, y: c.y - r))
                facet.addLine(to: CGPoint(x: c.x + r, y: c.y))
                facet.addLine(to: CGPoint(x: c.x - r, y: c.y))
                facet.closeSubpath()
                context.fill(facet, with: .linearGradient(
                    Gradient(colors: [.white.opacity(0.55), .white.opacity(0.12)]),
                    startPoint: CGPoint(x: c.x, y: c.y - r), endPoint: c))
            }
        }
        .accessibilityLabel("Gantlett")
    }
}

#if os(macOS)
/// The splash's artwork at one moment: a small chart, with the days
/// ruled along its top and the mark plotted on it, and the name below.
/// `progress` runs 0 to 1: the mark draws itself, a ring goes out from the
/// milestone as it lands, and the name rises into place.
struct SplashCard: View, Animatable {
    var progress: Double = 1
    var version = ""

    var animatableData: Double {
        get { progress }
        set { progress = newValue }
    }

    /// Twenty-four of the background's 28-point day columns.
    static let size = CGSize(width: 672, height: 420)
    private static let markFrame = CGRect(x: 204, y: 48, width: 420, height: 262)
    private static let headerHeight: CGFloat = 28

    private var milestone: CGPoint {
        let art = GantlettMark.artBounds, frame = Self.markFrame
        let scale = min(frame.width / art.width, frame.height / art.height)
        return CGPoint(x: frame.midX + (GantlettMark.milestoneCentre.x - art.midX) * scale,
                       y: frame.midY + (GantlettMark.milestoneCentre.y - art.midY) * scale)
    }

    /// How far through one stage of the animation `progress` is, eased out.
    private func stage(_ start: Double, _ length: Double) -> Double {
        let t = min(1, max(0, (progress - start) / length))
        return 1 - pow(1 - t, 3)
    }

    var body: some View {
        let mark = min(1, progress / 0.7)
        let name = stage(0.45, 0.4)
        let tagline = stage(0.6, 0.4)
        let ring = stage(0.62, 0.38)

        ZStack(alignment: .topLeading) {
            GantlettBrandBackground()
            // Light behind the mark, and shade under the name.
            RadialGradient(colors: [Color(red: 0.45, green: 0.55, blue: 1).opacity(0.55), .clear],
                           center: UnitPoint(x: 0.62, y: 0.38), startRadius: 0, endRadius: 340)
            RadialGradient(colors: [GantlettBrand.fieldBottom.opacity(0.7), .clear],
                           center: .bottomLeading, startRadius: 0, endRadius: 420)
            days

            Circle()
                .strokeBorder(GantlettBrand.gold.opacity(0.7 * (1 - ring)), lineWidth: 2)
                .frame(width: 60 + 190 * ring, height: 60 + 190 * ring)
                .opacity(ring > 0 ? 1 : 0)
                .position(milestone)
            GantlettMark(progress: 1 - pow(1 - mark, 2))
                .frame(width: Self.markFrame.width, height: Self.markFrame.height)
                .offset(x: Self.markFrame.minX, y: Self.markFrame.minY)

            VStack(alignment: .leading, spacing: 2) {
                Text("Gantlett")
                    .font(.system(size: 60, weight: .bold, design: .rounded))
                    .tracking(-1)
                    .foregroundStyle(.white)
                    .opacity(name)
                    .offset(y: 14 * (1 - name))
                Text(GantlettBrand.tagline)
                    .font(.system(size: 19, weight: .medium, design: .rounded))
                    .foregroundStyle(.white.opacity(0.8))
                    .padding(.leading, 3)
                    .opacity(tagline)
                    .offset(y: 10 * (1 - tagline))
            }
            .padding(.leading, 38)
            .padding(.bottom, 32)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottomLeading)

            Text(version)
                .font(.caption2)
                .foregroundStyle(.white.opacity(0.55))
                .padding(18)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottomTrailing)
        }
        .frame(width: Self.size.width, height: Self.size.height)
        .clipShape(RoundedRectangle(cornerRadius: 24, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 24, style: .continuous)
            .strokeBorder(LinearGradient(colors: [.white.opacity(0.4), .white.opacity(0.08)],
                                         startPoint: .top, endPoint: .bottom)))
    }

    /// The chart's day header and shaded weekends, on the background's grid.
    private var days: some View {
        Canvas { context, size in
            let spacing: CGFloat = 28
            let letters = ["M", "T", "W", "T", "F", "S", "S"]
            context.fill(Path(CGRect(x: 0, y: 0, width: size.width, height: Self.headerHeight)),
                         with: .color(.white.opacity(0.06)))
            for column in 0..<Int(size.width / spacing) {
                let x = CGFloat(column) * spacing
                let isWeekend = column % 7 >= 5
                if isWeekend {
                    context.fill(Path(CGRect(x: x, y: 0, width: spacing, height: size.height)),
                                 with: .color(GantlettBrand.fieldBottom.opacity(0.18)))
                }
                // The corners are rounded off, so the end columns go unlabelled.
                guard column > 0, x + spacing < size.width else { continue }
                context.draw(Text(letters[column % 7])
                                .font(.system(size: 10, weight: .semibold, design: .rounded))
                                .foregroundStyle(.white.opacity(isWeekend ? 0.3 : 0.55)),
                             at: CGPoint(x: x + spacing / 2, y: Self.headerHeight / 2))
            }
        }
        .accessibilityHidden(true)
    }
}

/// The card shown at launch (see `SplashCard`). It closes itself shortly
/// after the artwork finishes, or at once on a click or key press, and then
/// hands over to the Open panel if no document is showing, which is what
/// the app did at launch before there was a splash.
struct SplashView: View {
    @Environment(\.dismissWindow) private var dismissWindow
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var progress: Double = 0
    @State private var didClose = false

    static let windowID = "splash"

    private var version: String {
        let info = Bundle.main.infoDictionary
        let short = info?["CFBundleShortVersionString"] as? String ?? "1.0"
        let build = info?["CFBundleVersion"] as? String ?? "1"
        return "Version \(short) (\(build))"
    }

    var body: some View {
        SplashCard(progress: progress, version: version)
        .contentShape(Rectangle())
        .onTapGesture { close() }
        .focusable()
        .focusEffectDisabled()
        .onKeyPress { _ in close(); return .handled }
        .task {
            if reduceMotion {
                progress = 1
            } else {
                // Linear: each stage of the card eases itself.
                withAnimation(.linear(duration: 1.8)) { progress = 1 }
            }
            try? await Task.sleep(for: .seconds(2.6))
            close()
        }
    }

    private func close() {
        guard !didClose else { return }
        didClose = true
        dismissWindow(id: Self.windowID)
        // Only when nothing else is on screen: launching by opening a
        // document already has its window, and shouldn't also get a panel.
        DispatchQueue.main.async {
            // Hosting unit tests, a modal Open panel would block every test on the main actor.
            guard ProcessInfo.processInfo.environment["XCTestConfigurationFilePath"] == nil else { return }
            let hasDocumentWindow = NSApp.windows.contains { $0.isVisible && $0.canBecomeMain }
            if !hasDocumentWindow {
                NSDocumentController.shared.openDocument(nil)
            }
        }
    }
}
#endif

#Preview("Mark") {
    GantlettMark()
        .frame(width: 300, height: 190)
        .padding()
        .background(GantlettBrandBackground())
}

#if os(macOS)
#Preview("Splash") {
    SplashView()
}
#endif
