import SwiftUI

/// The title block across the top of the page (see `TitleBlockLayout`),
/// drawn on the page's own colour so the grid's lines don't run through
/// it. Its text is anchored to the picture's horizontal extent, as the
/// SVG renderer anchors it, so the canvas shows the title where a copied
/// or printed chart will have it.
struct TitleBlockLayer: View {
    let chart: ChartModel
    let metrics: ChartMetrics

    var body: some View {
        let layout = TitleBlockLayout(chart: chart)
        // The content, not any slide frame grown around it, so the title
        // stays beside the chart.
        let picture = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: metrics)
        let ink = chart.theme.pageInk?.color ?? .primary
        let subtle = chart.theme.secondaryText?.color ?? .secondary
        Canvas { context, size in
            context.fill(Path(CGRect(origin: .zero, size: size)),
                         with: .color(chart.theme.pageBackground?.color ?? Color.pageBackground))
            guard let layout else { return }
            let left = max(0, picture.minX) + TitleBlockLayout.inset
            let right = min(size.width, picture.maxX) - TitleBlockLayout.inset
            context.draw(Text(layout.title).font(font(layout, size: layout.titleSize, weight: .semibold))
                            .foregroundStyle(ink),
                         at: CGPoint(x: left, y: layout.titleY), anchor: .leading)
            if let subtitle = layout.subtitle {
                context.draw(Text(subtitle).font(font(layout, size: layout.detailSize, weight: .regular))
                                .foregroundStyle(subtle),
                             at: CGPoint(x: left, y: layout.subtitleY), anchor: .leading)
            }
            if let date = layout.date {
                context.draw(Text(date).font(font(layout, size: layout.detailSize, weight: .regular))
                                .foregroundStyle(subtle),
                             at: CGPoint(x: right, y: layout.dateY), anchor: .trailing)
            }
        }
        .frame(width: metrics.contentWidth, height: metrics.titleBlockHeight)
        .accessibilityIdentifier("titleBlock")
    }

    private func font(_ layout: TitleBlockLayout, size: CGFloat, weight: Font.Weight) -> Font {
        if let family = layout.fontFamily {
            return .custom(family, size: size).weight(weight)
        }
        return .system(size: size, weight: weight)
    }
}

/// The slide frame's outline on the canvas: a faint dashed box around
/// what Copy Chart, printing, and export will capture, so the effect of
/// adding a row or a callout on the slide can be seen while editing. It
/// is never itself captured.
struct SlideFrameOutline: View {
    let chart: ChartModel
    let metrics: ChartMetrics

    var body: some View {
        let rect = ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics)
        Path(rect)
            .stroke(Color.accentColor.opacity(0.45), style: StrokeStyle(lineWidth: 1, dash: [6, 4]))
            .frame(width: metrics.contentWidth, height: metrics.contentHeight, alignment: .topLeading)
            .allowsHitTesting(false)
            .accessibilityIdentifier("slideFrame")
    }
}

/// The label column on the canvas (see `LabelColumnLayout`): a band of the
/// page at its left edge, like the timeline and utilisation bands, with the
/// chart's days beginning after it, and scrolling with the page.
struct LabelColumnView: View {
    let chart: ChartModel
    let metrics: ChartMetrics
    let layout: LabelColumnLayout
    var onSelect: ([UUID]) -> Void
    var onRename: (UUID) -> Void
    /// Sets the Name column's width by hand, or with nil back to automatic.
    var onResize: (Double?) -> Void = { _ in }

    /// How far the right-edge hairline has been dragged, while it is.
    @State private var edgeDrag: CGFloat?

    var body: some View {
        let top = metrics.headerTop
        let height = metrics.headerHeight + metrics.chartHeight
        let theme = chart.theme
        let ink = theme.pageInk?.color ?? .primary
        let subtle = theme.secondaryText?.color ?? .secondary
        let lanes = SwimlaneLayout(chart: chart, metrics: metrics)
        ZStack(alignment: .topLeading) {
            Canvas { context, size in
                let offsets = layout.columnOffsets
                context.fill(Path(CGRect(origin: .zero, size: size)),
                             with: .color(theme.pageBackground?.color ?? Color.pageBackground))
                context.fill(Path(CGRect(x: 0, y: 0, width: size.width, height: metrics.headerHeight)),
                             with: .color(theme.headerBackground?.color ?? Color.gray.opacity(0.08)))
                if let lanes { SwimlaneBandLayer.draw(lanes, in: context, width: size.width, top: top) }
                for (column, offset) in zip(layout.columns, offsets) {
                    let x = column.leading ? offset + LabelColumnLayout.padding : offset + column.width - LabelColumnLayout.padding
                    context.draw(Text(column.title).font(font(layout.detailSize, .semibold)).foregroundStyle(subtle),
                                 at: CGPoint(x: x, y: metrics.headerHeight / 2), anchor: column.leading ? .leading : .trailing)
                }
                let lineColor = (theme.gridColor?.color ?? .gray).opacity(0.25 * theme.gridStrength)
                for lane in 0...metrics.laneCount {
                    let y = metrics.yForLane(lane) - top
                    var line = Path()
                    line.move(to: CGPoint(x: 0, y: y))
                    line.addLine(to: CGPoint(x: size.width, y: y))
                    context.stroke(line, with: .color(lineColor), lineWidth: 1)
                }
                for row in layout.rows {
                    let y = metrics.yForRow(row.row) - top + metrics.rowHeight / 2
                    context.draw(Text(layout.fittedName(row)).font(font(layout.nameSize, row.isSummary ? .semibold : .regular))
                                    .foregroundStyle(ink),
                                 at: CGPoint(x: LabelColumnLayout.padding + CGFloat(row.depth) * LabelColumnLayout.indent, y: y),
                                 anchor: .leading)
                    for (index, detail) in row.details.enumerated() where !detail.isEmpty {
                        let column = layout.columns[index + 1]
                        context.draw(Text(detail).font(font(layout.detailSize, .regular)).monospacedDigit().foregroundStyle(subtle),
                                     at: CGPoint(x: offsets[index + 1] + column.width - LabelColumnLayout.padding, y: y),
                                     anchor: .trailing)
                    }
                }
                var edge = Path()
                edge.move(to: CGPoint(x: size.width - 0.5, y: 0))
                edge.addLine(to: CGPoint(x: size.width - 0.5, y: size.height))
                context.stroke(edge, with: .color(.black.opacity(0.18)), lineWidth: 1)
            }
            .frame(width: layout.width, height: height)
            .shadow(color: .black.opacity(0.12), radius: 4, x: 2)

            ForEach(layout.rows, id: \.row) { row in
                Color.clear
                    .contentShape(Rectangle())
                    .frame(width: layout.width, height: metrics.rowHeight)
                    .offset(y: metrics.yForRow(row.row) - top)
                    .onTapGesture(count: 2) { if let id = row.itemIDs.first { onRename(id) } }
                    .onTapGesture { onSelect(row.itemIDs) }
            }

            // The right-edge hairline: dragging it sets the Name column's
            // width, double-clicking returns it to fitting the longest name.
            if let edgeDrag {
                Rectangle()
                    .fill(Color.accentColor)
                    .frame(width: 1.5, height: height)
                    .offset(x: layout.width + edgeDrag - 0.75)
                    .allowsHitTesting(false)
            }
            Color.clear
                .contentShape(Rectangle())
                .frame(width: 8, height: height)
                .offset(x: layout.width - 4)
                .onHover { inside in
                    if inside { PlatformCursor.pushResizeLeftRight() } else { PlatformCursor.pop() }
                }
                .onTapGesture(count: 2) { onResize(nil) }
                .gesture(DragGesture(minimumDistance: 1)
                    .onChanged { value in edgeDrag = value.translation.width }
                    .onEnded { value in
                        edgeDrag = nil
                        let name = layout.columns.first?.width ?? 0
                        onResize(LabelColumnLayout.clampedWidth(Double(name + value.translation.width)))
                    })
                .accessibilityIdentifier("labelColumnEdge")
        }
        .frame(width: layout.width, height: height, alignment: .topLeading)
        .offset(y: top)
        .accessibilityIdentifier("labelColumn")
    }

    private func font(_ size: CGFloat, _ weight: Font.Weight) -> Font {
        if let family = layout.fontFamily {
            return .custom(family, size: size).weight(weight)
        }
        return .system(size: size, weight: weight)
    }
}
