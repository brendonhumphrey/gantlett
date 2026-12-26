import SwiftUI

/// One marker chip, drawn from the same shapes the SVG export writes
/// (`MarkerGlyphGeometry`, `MarkerChipStyle`), so the canvas and an exported
/// or printed chart show the same thing.
struct MarkerChip: View {
    let marker: AppliedMarker

    var body: some View {
        Canvas { context, size in
            Self.draw(marker, in: CGRect(origin: .zero, size: size), context: &context)
        }
    }

    static func draw(_ marker: AppliedMarker, in chip: CGRect, context: inout GraphicsContext) {
        let style = MarkerChipStyle(marker)
        let color = marker.definition.color.color
        let tile = Path(roundedRect: chip, cornerRadius: MarkerChipStyle.cornerRadius(for: chip.width))
        context.fill(tile, with: .color(.white))
        context.fill(tile, with: .color(color.opacity(style.fillOpacity)))
        context.stroke(Path(roundedRect: chip.insetBy(dx: 0.25, dy: 0.25), cornerRadius: MarkerChipStyle.cornerRadius(for: chip.width)),
                       with: .color(color), lineWidth: 0.5)
        let ink: Color = style.glyphIsWhite ? .white : color
        let glyphRect = MarkerChipStyle.glyphRect(in: chip)
        let paths = MarkerGlyphGeometry.paths(for: marker.definition.glyph, in: glyphRect)
        context.fill(paths.fill, with: .color(ink))
        context.stroke(paths.stroke, with: .color(ink),
                       style: StrokeStyle(lineWidth: MarkerGlyphGeometry.strokeWidth * glyphRect.width / MarkerGlyphGeometry.box,
                                          lineCap: .round, lineJoin: .round))
        if marker.value.setBy == .assistant {
            var sparkle = Path()
            sparkle.addLines(MarkerChipStyle.sparklePoints(for: chip))
            sparkle.closeSubpath()
            context.fill(sparkle, with: .color(Color(red: 1, green: 0.77, blue: 0)))
            context.stroke(sparkle, with: .color(.white), lineWidth: 0.5)
        }
    }
}

/// An item's marker chips, placed by `MarkerChipLayout`: inside a task's
/// bar at its leading end, or just before a milestone's or summary's shape.
/// Positioned in the item's own coordinates, `rect` being its frame.
struct MarkerChipStrip: View {
    let layout: MarkerChipLayout
    let size: CGSize

    var body: some View {
        let slots = layout.slotRects(in: CGRect(origin: .zero, size: size))
        ZStack(alignment: .topLeading) {
            ForEach(Array(zip(layout.shown, slots)), id: \.0.id) { marker, slot in
                MarkerChip(marker: marker)
                    .frame(width: slot.width, height: slot.height)
                    .offset(x: slot.minX, y: slot.minY)
            }
            if layout.overflow > 0, let slot = slots.last {
                RoundedRectangle(cornerRadius: MarkerChipStyle.cornerRadius(for: slot.width))
                    .fill(.white.opacity(0.9))
                    .overlay {
                        Text(layout.overflowLabel)
                            .font(.system(size: slot.height * 0.55, weight: .semibold))
                            .foregroundStyle(.secondary)
                            .minimumScaleFactor(0.5)
                    }
                    .frame(width: slot.width, height: slot.height)
                    .offset(x: slot.minX, y: slot.minY)
            }
        }
        .frame(width: size.width, height: size.height, alignment: .topLeading)
        .allowsHitTesting(false)
    }
}

/// The legend band at the foot of the page, drawn from `MarkerLegendLayout`
/// as the SVG export draws it.
struct MarkerLegendLayer: View {
    let chart: ChartModel
    let metrics: ChartMetrics

    var body: some View {
        Canvas { context, _ in
            guard let legend = MarkerLegendLayout(chart: chart, metrics: metrics) else { return }
            // Over the grid's day lines, which would otherwise run
            // through the text: the legend reads as text, not as a plot on
            // the time axis like the utilisation band.
            context.fill(Path(legend.band), with: .color(chart.theme.pageBackground?.color ?? .pageBackground))
            var border = Path()
            border.move(to: CGPoint(x: legend.band.minX, y: legend.band.minY))
            border.addLine(to: CGPoint(x: legend.band.maxX, y: legend.band.minY))
            context.stroke(border, with: .color(.gray.opacity(0.35)), lineWidth: 1)
            context.draw(Text(legend.title).font(.system(size: MarkerLegendLayout.fontSize, weight: .semibold))
                            .foregroundStyle(chart.theme.pageInk?.color ?? Color(white: 0.24)),
                         at: legend.titleOrigin, anchor: .leading)
            let ink = chart.theme.pageInk?.color ?? Color(white: 0.24)
            if let ruleTitle = legend.ruleTitle {
                context.draw(Text(ruleTitle.text).font(.system(size: MarkerLegendLayout.fontSize, weight: .semibold))
                                .foregroundStyle(ink),
                             at: ruleTitle.origin, anchor: .leading)
            }
            for entry in legend.ruleEntries {
                let swatch = Path(roundedRect: entry.swatch, cornerRadius: 3)
                context.fill(swatch, with: .color(entry.color.color))
                context.stroke(swatch, with: .color(entry.color.boxBorder.color), lineWidth: 0.5)
                context.draw(Text(entry.label).font(.system(size: MarkerLegendLayout.fontSize)).foregroundStyle(ink),
                             at: entry.textOrigin, anchor: .leading)
            }
            for line in legend.lines {
                MarkerChip.draw(line.marker, in: line.chip, context: &context)
                context.draw(Text(line.text).font(.system(size: MarkerLegendLayout.fontSize))
                                .foregroundStyle(chart.theme.pageInk?.color ?? Color(white: 0.24)),
                             at: line.textOrigin, anchor: .leading)
            }
        }
        .allowsHitTesting(false)
    }
}
