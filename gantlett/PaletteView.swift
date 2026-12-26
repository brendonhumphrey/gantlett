import SwiftUI

/// `@AppStorage` keys for which of the left column's two palettes are
/// expanded (see `PaletteSection`).
enum PaletteKeys {
    /// Whether the left column (both palettes and the assistant) shows at
    /// all: View ▸ Show/Hide Palette.
    static let columnShown = "palette.columnShown"
    static let objectsExpanded = "palette.objectsExpanded"
    static let resourcesExpanded = "palette.resourcesExpanded"
    static let markersExpanded = "palette.markersExpanded"
}

/// One collapsible palette in the left column, with a click-anywhere
/// header and optional trailing control. Collapsing exists because the
/// column holds two palettes in one scroll view: nine object entries
/// would otherwise always push the resources list below the fold. Kept
/// compact, as in the Linux port: a small bold title over tight content.
struct PaletteSection<Content: View, Accessory: View>: View {
    let title: String
    @Binding var isExpanded: Bool
    @ViewBuilder let accessory: Accessory
    @ViewBuilder let content: Content

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 6) {
                Button {
                    isExpanded.toggle()
                } label: {
                    HStack(spacing: 4) {
                        Image(systemName: "chevron.right")
                            .font(.caption2.weight(.semibold))
                            .foregroundStyle(.secondary)
                            .rotationEffect(.degrees(isExpanded ? 90 : 0))
                        Text(title)
                            .font(.subheadline.weight(.semibold))
                        Spacer(minLength: 0)
                    }
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                accessory
            }
            if isExpanded {
                content
            }
        }
        .animation(.snappy, value: isExpanded)
        .padding(.horizontal, 8)
        .padding(.vertical, 8)
        // Sized to its own content rather than filling the column, so
        // the palette below it stays reachable.
        .frame(maxWidth: .infinity, alignment: .leading)
    }
}

/// The drag-and-drop palette of scheduling primitives: the Linux port's
/// compact grid, each kind a small glyph over its name.
struct PaletteView: View {
    /// The width of the column the palette sits in. The column count is
    /// decided from it rather than from the palette's own measured width,
    /// which the column count can itself change (fewer rows can hide the
    /// column's scroll bar and so widen the palette), and which could then
    /// feed back into the count.
    var columnWidth: CGFloat
    /// The chart's theme, whose colour for each kind the tiles show, as a
    /// dropped item will take it.
    var theme: ChartTheme = .classic
    /// Adds an object of a kind without a drag, as Insert does (v0.68).
    var onInsert: (PrimitiveKind) -> Void = { _ in }
    /// Adds a swimlane, round what's selected or empty.
    var onInsertSwimlane: () -> Void = {}

    @AppStorage(PaletteKeys.objectsExpanded) private var isExpanded = true

    /// Three columns once the column is dragged wide enough to hold them
    /// comfortably, two otherwise, the Linux port's rule.
    static func columnCount(forColumnWidth width: CGFloat) -> Int { width >= 300 ? 3 : 2 }

    /// The Linux port's order: the schedule's own kinds, then decorations.
    static let kinds: [PrimitiveKind] = [.task, .milestone, .summary, .text, .separator, .timeBar,
                                                 .callout, .textBox, .box, .arrow]

    var body: some View {
        PaletteSection(title: "Objects", isExpanded: $isExpanded) {
            EmptyView()
        } content: {
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 2),
                                     count: Self.columnCount(forColumnWidth: columnWidth)),
                      spacing: 2) {
                ForEach(Self.kinds) { kind in
                    PaletteEntry(kind: kind, theme: theme, onInsert: onInsert)
                }
                SwimlanePaletteEntry(theme: theme, onInsert: onInsertSwimlane)
            }
        }
    }
}

private struct PaletteEntry: View {
    let kind: PrimitiveKind
    let theme: ChartTheme
    var onInsert: (PrimitiveKind) -> Void
    @State private var isHovered = false

    var body: some View {
        VStack(spacing: 3) {
            PaletteGlyph(kind: kind, theme: theme)
                .frame(width: 28, height: 28)
            Text(kind == .summary ? "Summary" : kind.displayName)
                .font(.caption)
                .lineLimit(1)
                .minimumScaleFactor(0.8)
        }
        .frame(maxWidth: .infinity)
        .padding(.vertical, 5)
        .background(RoundedRectangle(cornerRadius: 6).fill(Color.primary.opacity(isHovered ? 0.08 : 0)))
        .contentShape(Rectangle())
        .onHover { isHovered = $0 }
        .onTapGesture(count: 2) { onInsert(kind) }
        .draggable(kind.rawValue) {
            DragPreview(kind: kind, theme: theme)
        }
        .help("Drag onto the chart, or double-click, to add a \(kind.displayName.lowercased())")
        // Without an explicit gesture/control of its own, this entry isn't
        // otherwise exposed as a single accessibility element for a UI
        // test to query by identifier — force it to be one.
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(kind.displayName)
        .accessibilityIdentifier("palette-\(kind.rawValue)")
    }
}

/// The swimlane's tile. It's added by double-click alone: a lane goes round
/// what's selected or beneath everything, not where it's dropped.
private struct SwimlanePaletteEntry: View {
    let theme: ChartTheme
    var onInsert: () -> Void
    @State private var isHovered = false

    var body: some View {
        VStack(spacing: 3) {
            Canvas { context, size in
                context.scaleBy(x: size.width / 32, y: size.width / 32)
                for (slot, y) in [6.0, 17.0].enumerated() {
                    let color = theme.palette[slot % theme.palette.count].color
                    context.fill(Path(CGRect(x: 3, y: y, width: 26, height: 9)), with: .color(color.opacity(0.25)))
                    context.fill(Path(CGRect(x: 3, y: y, width: 8, height: 9)), with: .color(color))
                }
            }
            .frame(width: 28, height: 28)
            Text("Swimlane")
                .font(.caption)
                .lineLimit(1)
                .minimumScaleFactor(0.8)
        }
        .frame(maxWidth: .infinity)
        .padding(.vertical, 5)
        .background(RoundedRectangle(cornerRadius: 6).fill(Color.primary.opacity(isHovered ? 0.08 : 0)))
        .contentShape(Rectangle())
        .onHover { isHovered = $0 }
        .onTapGesture(count: 2) { onInsert() }
        .help("Double-click to add a swimlane round the selected objects, or an empty one")
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Swimlane")
        .accessibilityIdentifier("palette-swimlane")
    }
}

/// Each kind's palette glyph, drawn as the Linux port draws it
/// (`Icons::kind`): the same shapes on the same 32-point grid, in each
/// kind's illustrative colour, outlined in a darker shade of it.
struct PaletteGlyph: View {
    let kind: PrimitiveKind
    var theme: ChartTheme = .classic

    /// The theme's colour for the kind, except for the two whose colour
    /// is text or a box's paper, which keep reading against the palette's
    /// own background whatever page the theme draws on.
    private var fill: Color {
        switch kind {
        case .text: .primary
        case .textBox: .white
        default: (theme.kindColors[kind] ?? theme.palette[0]).color
        }
    }

    var body: some View {
        Canvas { context, size in
            let unit = size.width / 32
            context.scaleBy(x: unit, y: unit)
            let s: CGFloat = 32
            let edge = fill.mix(with: .black, by: 0.3)
            func draw(_ path: Path, outlined: Bool = true) {
                context.fill(path, with: .color(fill))
                if outlined { context.stroke(path, with: .color(edge), lineWidth: 1.2) }
            }
            switch kind {
            case .task:
                draw(Path(roundedRect: CGRect(x: 3, y: 11, width: s - 6, height: 10), cornerRadius: 3))
            case .milestone:
                draw(Path { $0.addLines([CGPoint(x: 7, y: 8), CGPoint(x: s - 7, y: 8), CGPoint(x: s / 2, y: s - 7)]); $0.closeSubpath() })
            case .summary:
                draw(Path {
                    $0.addLines([CGPoint(x: 3, y: 10), CGPoint(x: s - 3, y: 10), CGPoint(x: s - 3, y: 22),
                                 CGPoint(x: s - 8, y: 15), CGPoint(x: 8, y: 15), CGPoint(x: 3, y: 22)])
                    $0.closeSubpath()
                })
            case .text:
                context.draw(Text("T").font(.system(size: 20, weight: .bold)).foregroundStyle(.primary),
                             at: CGPoint(x: s / 2, y: s / 2))
            case .separator:
                draw(Path(roundedRect: CGRect(x: 3, y: 14.5, width: s - 6, height: 3), cornerRadius: 1.5), outlined: false)
            case .timeBar:
                context.stroke(Path { $0.move(to: CGPoint(x: s / 2, y: 3)); $0.addLine(to: CGPoint(x: s / 2, y: s - 3)) },
                               with: .color(fill), lineWidth: 2.5)
            case .callout:
                var body = Path(roundedRect: CGRect(x: 4, y: 5, width: s - 8, height: 16), cornerRadius: 4)
                body.addPath(Path { $0.addLines([CGPoint(x: 9, y: 20), CGPoint(x: 6, y: s - 4), CGPoint(x: 15, y: 20)]); $0.closeSubpath() })
                draw(body.normalized())
            case .textBox:
                let box = Path(CGRect(x: 4.5, y: 7.5, width: s - 9, height: s - 15))
                context.fill(box, with: .color(fill))
                context.stroke(box, with: .color(Color(red: 0x80 / 255, green: 0x86 / 255, blue: 0x90 / 255)), lineWidth: 1.2)
                let lines = Path {
                    $0.move(to: CGPoint(x: 8, y: 13)); $0.addLine(to: CGPoint(x: s - 8, y: 13))
                    $0.move(to: CGPoint(x: 8, y: 18)); $0.addLine(to: CGPoint(x: s - 12, y: 18))
                }
                context.stroke(lines, with: .color(Color(red: 0xA0 / 255, green: 0xA5 / 255, blue: 0xAE / 255)), lineWidth: 1.5)
            case .box:
                // A gradient from the theme's first palette colour down to
                // the box's own, so the tile says what sets a box apart.
                let box = Path(CGRect(x: 4.5, y: 8.5, width: 23, height: 15))
                let top = theme.palette[0]
                context.fill(box, with: .linearGradient(
                    Gradient(colors: [top.color, (theme.kindColors[.box] ?? top).color]),
                    startPoint: CGPoint(x: 16, y: 8.5), endPoint: CGPoint(x: 16, y: 23.5)))
                context.stroke(box, with: .color(top.color.mix(with: .black, by: 0.3)), lineWidth: 1.2)
            case .arrow:
                draw(Path {
                    $0.addLines([CGPoint(x: 3, y: 14), CGPoint(x: 19, y: 14), CGPoint(x: 19, y: 9), CGPoint(x: s - 3, y: 16),
                                 CGPoint(x: 19, y: 23), CGPoint(x: 19, y: 18), CGPoint(x: 3, y: 18)])
                    $0.closeSubpath()
                }, outlined: false)
            }
        }
    }
}

/// The image shown while a palette entry is being dragged: the same
/// shape, color, and label a dropped item renders with on the canvas
/// under the chart's theme (mirroring `ItemNodeView.shapeView`), rather
/// than the palette tile's icon.
private struct DragPreview: View {
    let kind: PrimitiveKind
    let theme: ChartTheme

    private var item: ItemColor { theme.kindColors[kind] ?? theme.palette[0] }
    private var color: Color { item.color }
    private var label: Color { item.contrastingLabel.color }

    var body: some View {
        switch kind {
        case .task:
            let radius = theme.barCorners.radius(forHeight: 31 * theme.barHeight)
            RoundedRectangle(cornerRadius: radius)
                .fill(color.gradient)
                .overlay(alignment: .leading) {
                    Text(kind.defaultName)
                        .font(.callout)
                        .foregroundStyle(label)
                        .lineLimit(1)
                        .padding(.horizontal, 8)
                }
                .clipShape(RoundedRectangle(cornerRadius: radius))
                .frame(width: 140, height: 31 * theme.barHeight)
                .shadow(radius: 1)
        case .milestone:
            MilestoneShape(style: theme.milestoneShape)
                .fill(color.gradient)
                .frame(width: 24, height: 24)
                .shadow(radius: 1)
        case .timeBar:
            RoundedRectangle(cornerRadius: 3)
                .fill(color.opacity(0.8))
                .frame(width: 6, height: 100)
        case .text:
            Text(kind.defaultName)
                .font(.title3.weight(.medium))
                .foregroundStyle(color)
        case .separator:
            RoundedRectangle(cornerRadius: 2)
                .fill(color.opacity(0.85))
                .frame(width: 200, height: 4)
        case .callout:
            CalloutShape()
                .fill(color.gradient)
                .overlay {
                    Text(kind.defaultName)
                        .font(.caption)
                        .foregroundStyle(label)
                        .padding(.horizontal, 8)
                        .padding(.bottom, 8)
                        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .center)
                }
                .clipShape(CalloutShape())
                .frame(width: 160, height: 34)
                .shadow(radius: 1)
        case .textBox:
            RoundedRectangle(cornerRadius: 4)
                .fill(color)
                .overlay(RoundedRectangle(cornerRadius: 4).stroke(item.boxBorder.color, lineWidth: 1.2))
                .overlay {
                    Text(kind.defaultName)
                        .font(.callout)
                        .foregroundStyle(label)
                        .padding(.horizontal, 8)
                        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .center)
                }
                .clipShape(RoundedRectangle(cornerRadius: 4))
                .frame(width: 140, height: 31)
                .shadow(radius: 1)
        case .summary:
            SummaryShape(style: theme.summaryStyle)
                .fill(color.gradient)
                .frame(width: 140, height: 19)
                .shadow(radius: 1)
        case .box:
            BoxShapeView(item: {
                var box = GanttItem(kind: .box, name: kind.defaultName, row: 0, startDay: 0, durationDays: 5)
                box.applyCreationDefaults()
                box.color = item
                return box
            }())
            .frame(width: 140, height: 62)
        case .arrow:
            ZStack(alignment: .top) {
                ArrowShape()
                    .stroke(color, style: StrokeStyle(lineWidth: 2, lineCap: .round, lineJoin: .round))
                Text(kind.defaultName)
                    .font(.caption)
                    .foregroundStyle(color)
            }
            .frame(width: 140, height: 40)
        }
    }
}

#Preview {
    PaletteView(columnWidth: 220)
        .frame(width: 180, height: 400)
        .background(.background.secondary)
}
