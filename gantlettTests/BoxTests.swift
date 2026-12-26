import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// Boxes: where they sit, how they're saved, what their theme gives them,
/// what Copy Style carries, and how layout tidying counts them. The port's
/// box tests pin the same cases.
@MainActor
struct BoxTests {
    private func box(_ name: String, row: Int = 2, start: Double = 1, days: Double = 4) -> GanttItem {
        var item = GanttItem(kind: .box, name: name, row: row, startDay: start, durationDays: days)
        item.applyCreationDefaults()
        return item
    }

    /// Days across, scaled like a task, and whole rows down from the top of
    /// its own row.
    @Test func framesDaysAndWholeRows() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var item = box("Frame")
        item.heightRows = 3
        chart.items = [item]
        for zoom in [0.5, 1.0, 2.0] as [CGFloat] {
            let metrics = ChartMetrics.compute(for: chart, zoom: zoom, rowScale: 1)
            let rect = metrics.rect(for: item)
            #expect(rect.minX == metrics.xForDay(1))
            #expect(rect.width == metrics.dayWidth * 4)
            #expect(rect.minY == metrics.yForRow(2))
            #expect(rect.height == metrics.rowHeight * 3)
            // The chart reaches the box's last row.
            #expect(metrics.rowCount >= 5)
        }
    }

    /// A new box is two rows high with a 1-point outline, and goes behind
    /// what's already there; anything else goes on top.
    @Test func newBoxGoesBehind() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.insertNewItem(GanttItem(kind: .task, name: "A", row: 0, startDay: 0, durationDays: 3))
        chart.insertNewItem(box("Frame"))
        chart.insertNewItem(GanttItem(kind: .task, name: "B", row: 1, startDay: 0, durationDays: 3))
        #expect(chart.items.map(\.name) == ["Frame", "A", "B"])
        #expect(chart.named("Frame").heightRows == 2 && chart.named("Frame").lineWeight == 1)
        #expect(!PrimitiveKind.box.canImplicitlyAnchor && !PrimitiveKind.box.canBeAnchorTarget)
        #expect(!PrimitiveKind.box.drawsLabel)
    }

    /// Its outline weight and gradient survive a save, and a removed
    /// gradient leaves no key behind.
    @Test func roundTripsThroughTheFile() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var item = box("Frame")
        item.heightRows = 4
        item.lineWeight = 0
        item.gradient = FillGradient(color: ItemColor(hex: "336699"), angle: 30)
        chart.items = [item]
        var reopened = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: chart))).activeChart
        let read = reopened.named("Frame")
        #expect(read.kind == .box && read.heightRows == 4 && read.lineWeight == 0)
        #expect(read.gradient?.angle == 30)
        #expect(read.gradient?.color.matchesRGB(ItemColor(hex: "336699")) == true)

        reopened.items[0].gradient = nil
        let data = try ChartFileFormat.encode(ChartProject(chart: reopened))
        #expect(!String(decoding: data, as: UTF8.self).contains("\"gradient\""))
    }

    /// The fill fades with opacity, the outline doesn't; the gradient's line
    /// runs corner to corner at 45 degrees; seeding lightens a dark fill and
    /// darkens a pale one.
    @Test func drawsItsFillOutlineAndGradient() {
        var item = box("Frame")
        item.color = ItemColor(red: 0.2, green: 0.4, blue: 0.6, opacity: 0.3)
        #expect(item.boxOutlineColor.opacity == 1)
        #expect(item.boxOutlineColor.matchesRGB(ItemColor(red: 0.2 * 0.72, green: 0.4 * 0.72, blue: 0.6 * 0.72)))

        let diagonal = FillGradient(color: ItemColor(hex: "FFFFFF"), angle: 45).endpoints(in: CGRect(x: 10, y: 20, width: 100, height: 40))
        #expect(abs(diagonal.start.x - (10 + 100 * (0.5 - cos(.pi / 4) / 2))) < 0.0001)
        #expect(abs(diagonal.end.y - (20 + 40 * (0.5 + sin(.pi / 4) / 2))) < 0.0001)
        let down = FillGradient(color: ItemColor(hex: "FFFFFF")).unitEndpoints
        #expect(abs(down.start.x - 0.5) < 0.0001 && abs(down.start.y) < 0.0001 && abs(down.end.y - 1) < 0.0001)

        let dark = FillGradient.seeded(from: ItemColor(red: 0.2, green: 0.2, blue: 0.2))
        #expect(abs(dark.color.red - (0.2 + 0.8 * 0.6)) < 0.0001)
        #expect(FillGradient.normalized(-90) == 270 && FillGradient.normalized(400) == 40)

        var chart = ChartModel(projectStart: TestSupport.monday)
        item.gradient = FillGradient(color: ItemColor(hex: "FFFFFF"), angle: 45)
        chart.items = [item]
        let svg = SVGChartRenderer.svgDocument(for: chart, metrics: ChartMetrics.compute(for: chart, zoom: 1, rowScale: 1)).markup
        #expect(svg.contains("gradientUnits=\"userSpaceOnUse\""))
        #expect(svg.contains("fill-opacity=\"0.30\""))
    }

    /// An unfilled box draws only its outline, keeps at least half a point
    /// of it, saves, and passes its fill (or lack of one) on through Copy
    /// Style.
    @Test func fillIsOptional() throws {
        var item = box("Frame")
        item.lineWeight = 0
        item.gradient = FillGradient(color: ItemColor(hex: "FFFFFF"))
        item.setFilled(false)
        #expect(!item.isFilled && item.lineWeight == 1 && item.minimumBoxOutline == 0.5)

        var chart = ChartModel(projectStart: TestSupport.monday)
        item.color = ItemColor(red: 0, green: 0, blue: 1)
        var filled = box("Filled", row: 6)
        filled.lineWeight = 0
        filled.color = ItemColor(red: 0, green: 1, blue: 0)
        chart.items = [item, filled]
        let svg = SVGChartRenderer.svgDocument(for: chart, metrics: ChartMetrics.compute(for: chart, zoom: 1, rowScale: 1)).markup
        // The filled one has a fill and no outline, the unfilled one the
        // reverse, in its colour's border shade.
        #expect(svg.contains("fill=\"rgb(0,255,0)\""))
        #expect(!svg.contains("fill=\"rgb(0,0,255)\"") && !svg.contains("fill=\"url(#box-"))
        #expect(svg.contains("fill=\"none\" stroke=\"rgb(0,0,184)\""))
        #expect(!svg.contains("stroke=\"rgb(0,184,0)\""))

        let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: chart))).activeChart
        #expect(!reopened.named("Frame").isFilled && reopened.named("Filled").isFilled)

        chart.pasteStyle(ObjectStyle(of: item), onto: [filled.id])
        #expect(!chart.named("Filled").isFilled)
    }

    /// A marquee inside a box takes what it touches there but not the box;
    /// one reaching the box's edge takes the box too. Its selection outline
    /// sits clear of its own.
    @Test func marqueeTakesABoxOnlyAtItsEdge() {
        var item = box("Frame")
        item.lineWeight = 2
        let frame = CGRect(x: 0, y: 0, width: 200, height: 100)
        #expect(!item.isTouched(byMarquee: CGRect(x: 40, y: 30, width: 50, height: 30), frame: frame))
        #expect(item.isTouched(byMarquee: CGRect(x: -10, y: 30, width: 50, height: 30), frame: frame))
        #expect(item.isTouched(byMarquee: CGRect(x: 2, y: 30, width: 50, height: 30), frame: frame))
        #expect(!item.isTouched(byMarquee: CGRect(x: 300, y: 30, width: 50, height: 30), frame: frame))
        let task = GanttItem(kind: .task, name: "A", row: 0, startDay: 0, durationDays: 3)
        #expect(task.isTouched(byMarquee: CGRect(x: 40, y: 30, width: 50, height: 30), frame: frame))
        #expect(item.boxSelectionInset > CGFloat(item.lineWeight) / 2)
    }

    /// Each built-in theme gives boxes a colour, and a theme saved before
    /// boxes existed takes its own base's, not Classic's.
    @Test func themeFillsMissingKindsFromItsBase() throws {
        for theme in ChartTheme.builtIn {
            #expect(theme.kindColors[.box] != nil)
        }
        var object = try #require(try JSONSerialization.jsonObject(with: JSONEncoder().encode(ChartTheme.blueprint)) as? [String: Any])
        var kinds = try #require(object["kindColors"] as? [String: Any])
        kinds["box"] = nil
        object["kindColors"] = kinds
        let decoded = try JSONDecoder().decode(ChartTheme.self, from: JSONSerialization.data(withJSONObject: object))
        #expect(decoded.kindColors[.box] == ItemColor(hex: "1A3D66"))
    }

    /// Copy Style carries a box's outline and gradient to another box, and
    /// neither to an arrow.
    @Test func copyStyleCarriesOutlineAndGradient() {
        var source = box("Source")
        source.lineWeight = 4
        source.gradient = FillGradient(color: ItemColor(hex: "FFFFFF"), angle: 0)
        var target = box("Target")
        target.gradient = FillGradient(color: ItemColor(hex: "000000"), angle: 90)
        let arrow = GanttItem(kind: .arrow, name: "Arrow", row: 5, startDay: 0, durationDays: 3)
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [source, target, arrow]
        chart.pasteStyle(ObjectStyle(of: source), onto: [target.id, arrow.id])
        #expect(chart.named("Target").lineWeight == 4)
        #expect(chart.named("Target").gradient == source.gradient)
        #expect(chart.named("Arrow").lineWeight == 2)

        chart.items[0].gradient = nil
        chart.pasteStyle(ObjectStyle(of: chart.items[0]), onto: [target.id])
        #expect(chart.named("Target").gradient == nil)
    }

    /// Boxes match each other's width in days and height in rows, not the
    /// text kinds', and cover every row they span.
    @Test func layoutCountsBoxesInDaysAndRows() {
        var wide = box("Wide", row: 0, days: 9)
        wide.heightRows = 3
        let narrow = box("Narrow", row: 6, days: 2)
        var note = GanttItem(kind: .textBox, name: "Note", row: 10, startDay: 0, durationDays: 4)
        note.heightRows = 5
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [wide, narrow, note]
        let ids = Set(chart.items.map(\.id))
        chart.matchWidth(ids: ids)
        chart.matchHeight(ids: ids)
        #expect(chart.named("Narrow").durationDays == 9)
        #expect(chart.named("Narrow").heightRows == 3)
        #expect(chart.named("Note").heightRows == 5)
        #expect(ChartModel.coveredRows(of: chart.named("Wide")) == 0...2)
    }
}
