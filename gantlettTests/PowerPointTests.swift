import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// A chart as a PowerPoint slide (docs/spec/powerpoint.md), from Monday 21
/// September 2026.
@MainActor
struct PowerPointTests {
    /// Three tasks and a milestone, linked, and nothing else.
    private func plain() -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = [GanttItem(kind: .task, name: "Design", row: 0, startDay: 0, durationDays: 10),
                       GanttItem(kind: .task, name: "Build", row: 1, startDay: 14, durationDays: 10),
                       GanttItem(kind: .task, name: "A name far too long for its bar", row: 2, startDay: 3, durationDays: 1),
                       GanttItem(kind: .milestone, name: "Launch", row: 3, startDay: 28, durationDays: 0)]
        chart.addDependency(from: chart.items[0].id, to: chart.items[1].id)
        return chart
    }

    /// One of everything the chart can draw.
    static func everything(theme: ChartTheme = .classic) -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var items = [
            GanttItem(kind: .box, name: "Box", row: 1, startDay: 0, durationDays: 12),
            GanttItem(kind: .summary, name: "Phase one", row: 0, startDay: 0, durationDays: 24),
            GanttItem(kind: .task, name: "Design", row: 1, startDay: 0, durationDays: 10),
            GanttItem(kind: .task, name: "Build & <test>", row: 2, startDay: 12, durationDays: 12),
            GanttItem(kind: .task, name: "Write the handbook", row: 3, startDay: 12, durationDays: 3),
            GanttItem(kind: .milestone, name: "Launch", row: 4, startDay: 26, durationDays: 0),
            GanttItem(kind: .callout, name: "Watch this", row: 5, startDay: 2, durationDays: 6),
            GanttItem(kind: .textBox, name: "Two\nlines", row: 5, startDay: 14, durationDays: 6),
            GanttItem(kind: .text, name: "Turned", row: 6, startDay: 22, durationDays: 5),
            GanttItem(kind: .arrow, name: "Onwards", row: 6, startDay: 8, durationDays: 6),
            GanttItem(kind: .separator, name: "Then", row: 7, startDay: 0, durationDays: 5),
            GanttItem(kind: .timeBar, name: "Trade show", row: 0, startDay: 20, durationDays: 1),
        ]
        items[0].heightRows = 2
        items[0].lineWeight = 1
        items[0].gradient = FillGradient.seeded(from: ItemColor(hex: "E3ECF7"))
        items[2].percentComplete = 60
        items[2].deadline = TestSupport.day(2026, 9, 25)
        items[3].deadline = TestSupport.day(2026, 10, 20)
        items[8].rotation = -30
        items[9].rotation = 20
        chart.items = items
        let ana = chart.addResource(name: "Ana Bell"), cam = chart.addResource(name: "Cam Lee")
        chart.items[2].resourceIDs = [ana, cam]
        chart.items[3].resourceIDs = [ana]
        chart.items[4].resourceIDs = [ana]
        let risk = chart.addMarker(kind: .level, name: "Risk")
        chart.setMarker(risk, on: [items[3].id, items[5].id], level: 2, setBy: .assistant)
        chart.addDependency(from: items[2].id, to: items[3].id)
        chart.addDependency(from: items[3].id, to: items[4].id)
        chart.addDependency(from: items[3].id, to: items[5].id)
        chart.swimlanes = [Swimlane(name: "Engineering", row: 0, rows: 4, themeColor: .palette(0)),
                           Swimlane(name: "Marketing", row: 4, rows: 4, themeColor: .palette(1))]
        chart.items[2].startDay = 1
        chart.setBaseline()
        chart.items[2].startDay = 0
        chart.items[3].startDay = 13
        chart.showsBaseline = true
        chart.showsCriticalPath = true
        chart.showsTimeline = true
        chart.showsResourceGraph = true
        chart.page.showsTitleBlock = true
        chart.page.title = "Everything"
        chart.page.subtitle = "And the rest"
        chart.applyTheme(theme)
        chart.settleDerivedFields()
        return chart
    }

    /// The slide, read back.
    private struct Slide {
        /// Kept, since its nodes don't outlive it.
        let document: XMLDocument
        init(_ package: PPTXPackage) throws {
            let part = try #require(package.parts.first { $0.path == "ppt/slides/slide1.xml" })
            document = try XMLDocument(xmlString: part.content)
        }
        func all(_ path: String) throws -> [XMLElement] { try document.nodes(forXPath: path).compactMap { $0 as? XMLElement } }
        /// Whatever is called `name`: a shape, a connector, or a group.
        func named(_ name: String, _ kind: String = "*") throws -> XMLElement? {
            try all("//p:\(kind)").first { try value($0, "*[1]/p:cNvPr/@name") == name }
        }
        func text(_ element: XMLElement) throws -> String { try element.nodes(forXPath: ".//a:t").compactMap(\.stringValue).joined() }
        func value(_ element: XMLElement, _ path: String) throws -> String? { try element.nodes(forXPath: path).first?.stringValue }
        /// In points on the slide.
        func frame(_ element: XMLElement) throws -> CGRect {
            func number(_ path: String) throws -> CGFloat { CGFloat(Double(try value(element, path) ?? "") ?? .nan) / 12700 }
            return CGRect(x: try number("*/a:xfrm/a:off/@x"), y: try number("*/a:xfrm/a:off/@y"),
                          width: try number("*/a:xfrm/a:ext/@cx"), height: try number("*/a:xfrm/a:ext/@cy"))
        }
    }
    private func slide(_ chart: ChartModel, itemIDs: Set<UUID>? = nil) throws -> Slide {
        try Slide(PPTXChartRenderer.package(for: chart, itemIDs: itemIDs))
    }
    /// Where the picture draws `rect`, on the slide.
    private func placed(_ rect: CGRect, _ chart: ChartModel) -> CGRect {
        var chart = chart
        if chart.page.slideFrame == .none { chart.page.slideFrame = .widescreen }
        let crop = ChartPicture.rect(for: chart, itemIDs: nil, metrics: ChartPicture.metrics(for: chart))
        let scale = chart.page.slideFrame.slideSize!.width / crop.width
        return CGRect(x: (rect.minX - crop.minX) * scale, y: (rect.minY - crop.minY) * scale, width: rect.width * scale, height: rect.height * scale)
    }
    private func near(_ a: CGRect, _ b: CGRect, by gap: CGFloat = 0.02) -> Bool {
        abs(a.minX - b.minX) < gap && abs(a.minY - b.minY) < gap && abs(a.width - b.width) < gap && abs(a.height - b.height) < gap
    }

    // MARK: The file

    @Test(arguments: ChartTheme.builtIn) func everyPartIsThereAndWellFormed(theme: ChartTheme) throws {
        let package = PPTXChartRenderer.package(for: Self.everything(theme: theme))
        let paths = Set(package.parts.map(\.path))
        for part in package.parts { #expect(throws: Never.self, "\(part.path)") { try XMLDocument(xmlString: part.content) } }
        // What each part points at is in the package, and has a type.
        let types = try #require(package.parts.first { $0.path == "[Content_Types].xml" }).content
        for part in package.parts where part.path.hasSuffix(".rels") {
            let folder = part.path.components(separatedBy: "_rels/")[0]
            for target in try XMLDocument(xmlString: part.content).nodes(forXPath: "//@Target").compactMap(\.stringValue) {
                let path = URL(fileURLWithPath: "/" + folder + target).standardized.path.dropFirst()
                #expect(paths.contains(String(path)), "\(part.path) → \(target)")
                #expect(types.contains("PartName=\"/\(path)\""))
            }
        }
        let ids = try Slide(package).all("//p:cNvPr").compactMap { $0.attribute(forName: "id")?.stringValue }
        #expect(ids.count > 50 && Set(ids).count == ids.count)
    }

    /// The archive is one `unzip` reads, and the same chart gives the same bytes.
    @Test func theFileUnzips() throws {
        let chart = plain(), data = PPTXChartRenderer.package(for: chart).data
        #expect(data == PPTXChartRenderer.package(for: chart).data)
        #expect(PPTXPackage.crc32(Data("123456789".utf8)) == 0xCBF43926)
        let folder = try TestSupport.temporaryDirectory(), file = folder.appendingPathComponent("Plan.pptx")
        try data.write(to: file)
        let unzip = Process()
        unzip.executableURL = URL(fileURLWithPath: "/usr/bin/unzip")
        unzip.arguments = ["-q", file.path, "-d", folder.path]
        try unzip.run()
        unzip.waitUntilExit()
        #expect(unzip.terminationStatus == 0)
        let slide = try String(contentsOf: folder.appendingPathComponent("ppt/slides/slide1.xml"), encoding: .utf8)
        #expect(slide.contains("<a:t>Design</a:t>"))
    }

    @Test func theSlideTakesTheChartsFrame() {
        var chart = plain()
        #expect(PPTXChartRenderer.package(for: chart).size == CGSize(width: 960, height: 540))
        chart.page.slideFrame = .standard
        let package = PPTXChartRenderer.package(for: chart)
        #expect(package.size == CGSize(width: 720, height: 540))
        #expect(package.parts.contains { $0.content.contains("<p:sldSz cx=\"9144000\" cy=\"6858000\"/>") })
    }

    // MARK: Agreeing with the picture

    @Test func everythingIsWhereThePictureHasIt() throws {
        let chart = Self.everything(), slide = try slide(chart), metrics = ChartPicture.metrics(for: chart)
        for name in ["Design", "Build & <test>", "Write the handbook", "Launch", "Phase one", "Watch this", "Two\nlines", "Turned", "Box"] {
            let item = chart.named(name), shown = name.replacingOccurrences(of: "\n", with: " ")
            let shape = try #require(try slide.named(shown, "sp"), "\(name)")
            #expect(near(try slide.frame(shape), placed(metrics.resolvedRect(for: item, in: chart), chart)), "\(name)")
        }
        // A label outside its shape is where the placement put it.
        let label = try #require(LabelPlacement(item: chart.named("Launch"), chart: chart, metrics: metrics)?.rect)
        #expect(near(try slide.frame(try #require(try slide.named("Launch – label"))), placed(label, chart)))
        // Nothing hangs off the slide but text at its edge.
        let page = CGRect(x: 0, y: 0, width: 960, height: 540).insetBy(dx: -0.1, dy: -0.1)
        for shape in try slide.all("//p:sp[not(p:nvSpPr/p:cNvSpPr/@txBox)]") where !(try slide.text(shape) == "Everything") {
            let name = try slide.value(shape, "p:nvSpPr/p:cNvPr/@name") ?? "", frame = try slide.frame(shape)
            #expect(page.contains(frame), "\(name)")
        }
    }

    @Test func aFoldedOrUnselectedItemIsntThere() throws {
        var chart = plain()
        let phase = GanttItem(kind: .summary, name: "Phase", row: 5, startDay: 0, durationDays: 5)
        var hidden = GanttItem(kind: .task, name: "Folded away", row: 6, startDay: 0, durationDays: 5)
        hidden.parentID = phase.id
        chart.items += [phase, hidden]
        chart.settleDerivedFields()
        #expect(try slide(chart).named("Folded away") != nil)
        chart.items[chart.items.firstIndex { $0.id == phase.id }!].isCollapsed = true
        #expect(try slide(chart).named("Folded away") == nil)

        let one = try slide(chart, itemIDs: [chart.named("Build").id])
        #expect(try one.named("Build") != nil)
        #expect(try one.named("Design") == nil && one.named("Design to Build") == nil)
    }

    // MARK: Shapes

    @Test func eachObjectIsItsOwnKindOfShape() throws {
        let slide = try slide(Self.everything())
        func preset(_ name: String) throws -> String? { try slide.value(try #require(try slide.named(name, "sp"), "\(name)"), "p:spPr/a:prstGeom/@prst") }
        #expect(try preset("Design") == "roundRect" && preset("Launch") == "triangle" && preset("Box") == "rect")
        #expect(try slide.value(try #require(try slide.named("Design", "grpSp")), "p:sp[p:nvSpPr/p:cNvPr/@name='Ana Bell']/p:spPr/a:prstGeom/@prst") == "ellipse")
        #expect(try preset("Phase one") == nil && preset("Watch this") == nil)
        #expect(try slide.named("Onwards", "cxnSp") != nil)
        #expect(try slide.value(try #require(try slide.named("Onwards", "grpSp")), "p:grpSpPr/a:xfrm/@rot") == "1200000")
        #expect(try slide.value(try #require(try slide.named("Turned")), "p:spPr/a:xfrm/@rot") == "19800000")
        let themed = try self.slide(Self.everything(theme: .presentation))
        #expect(try themed.value(try #require(try themed.named("Launch", "sp")), "p:spPr/a:prstGeom/@prst") == "diamond")
        // The legend stops the grid's lines, as it does on the page.
        #expect(try slide.value(try #require(try slide.named("Legend", "grpSp")), "p:sp[1]/p:spPr/a:solidFill/a:schemeClr/@val") == "bg1")
        // The title is a title, so the slide has a name in PowerPoint's outline.
        #expect(try slide.text(try #require(try slide.all("//p:sp[p:nvSpPr/p:nvPr/p:ph/@type='title']").first)) == "Everything")
        let grid = try #require(try slide.named("Grid", "grpSp"))
        #expect(try slide.value(grid, "p:nvGrpSpPr/p:cNvGrpSpPr/a:grpSpLocks/@noMove") == "1")
        #expect(try slide.all("//p:pic").isEmpty)
    }

    @Test func aBarHoldsItsLabelAndAGroupWhatGoesWithIt() throws {
        var chart = plain()
        var slide = try slide(chart)
        #expect(try slide.text(try #require(try slide.named("Design", "sp"))) == "Design")
        #expect(try slide.named("Design", "grpSp") == nil)
        // One that doesn't fit is beside its bar, and moves with it.
        let long = "A name far too long for its bar"
        #expect(try slide.text(try #require(try slide.named(long, "sp"))).isEmpty)
        #expect(try slide.text(try #require(try slide.named("\(long) – label"))) == long)
        #expect(try slide.named(long, "grpSp") != nil)

        chart.items[0].percentComplete = 50
        slide = try self.slide(chart)
        #expect(try slide.named("Design", "grpSp") != nil)
        #expect(try slide.text(try #require(try slide.named("Design", "sp"))) == "Design")
        let bar = try slide.frame(try #require(try slide.named("Design", "sp"))), done = try slide.frame(try #require(try slide.named("Design – done")))
        // Less what the bar's corner takes off it.
        #expect(abs(done.width - bar.width / 2) < 1 && abs(done.maxY - bar.maxY) < 0.1)

        // Paled over what's left, the label is on top, in both its colours.
        chart.applyTheme(.presentation)
        chart.items[0].percentComplete = 10
        slide = try self.slide(chart)
        #expect(try slide.text(try #require(try slide.named("Design", "sp"))).isEmpty)
        let label = try #require(try slide.named("Design – label"))
        #expect(try slide.text(label) == "Design")
        #expect(try label.nodes(forXPath: ".//a:r").count == 2)
    }

    @Test func namesAreEscaped() throws {
        var chart = plain()
        chart.items[0].name = "R&D \"<phase>\"\u{1}"
        let slide = try slide(chart)
        #expect(try slide.all("//p:sp").contains { try slide.text($0) == "R&D \"<phase>\"" })
        #expect(try slide.all("//p:cNvPr").contains { $0.attribute(forName: "name")?.stringValue == "R&D \"<phase>\"" })
    }

    @Test func aScreenReaderIsToldWhatABarIs() throws {
        var chart = plain()
        chart.items[0].percentComplete = 60
        let slide = try slide(chart), format = Date.FormatStyle.dateTime.day().month(.abbreviated)
        let last = TestSupport.day(2026, 9, 30).formatted(format)
        #expect(try slide.value(try #require(try slide.named("Design", "grpSp")), "p:nvGrpSpPr/p:cNvPr/@descr")
                == "Task, \(TestSupport.monday.formatted(format)) to \(last), 60% complete")
    }

    // MARK: Links

    @Test(arguments: DependencyType.allCases) func aLinkIsAttachedAndBendsWhereTheChartDoes(type: DependencyType) throws {
        for start in [14.0, 2.0] {
            var chart = plain()
            chart.items[1].startDay = start
            chart.dependencies = [Dependency(fromID: chart.items[0].id, toID: chart.items[1].id, type: type)]
            let slide = try slide(chart), link = try #require(try slide.named("Design to Build", "cxnSp"))
            func id(_ name: String) throws -> String? { try slide.value(try #require(try slide.named(name, "sp")), "p:nvSpPr/p:cNvPr/@id") }
            let ends = "p:nvCxnSpPr/p:cNvCxnSpPr/"
            #expect(try slide.value(link, ends + "a:stCxn/@id") == id("Design") && slide.value(link, ends + "a:endCxn/@id") == id("Build"))
            #expect(try slide.value(link, ends + "a:stCxn/@idx") == (type.predecessorAnchor == .finish ? "3" : "1"))
            #expect(try slide.value(link, ends + "a:endCxn/@idx") == (type.successorAnchor == .finish ? "3" : "1"))

            // Its own arithmetic, from PowerPoint's definition of the shape.
            let frame = try slide.frame(link), shape = try slide.value(link, "p:spPr/a:prstGeom/@prst")
            let guides = try link.nodes(forXPath: ".//a:gd/@fmla").compactMap { Double($0.stringValue!.dropFirst(4)) }.map { CGFloat($0 / 100_000) }
            let flipH = try slide.value(link, "p:spPr/a:xfrm/@flipH") == "1", flipV = try slide.value(link, "p:spPr/a:xfrm/@flipV") == "1"
            func x(_ share: CGFloat) -> CGFloat { flipH ? frame.maxX - frame.width * share : frame.minX + frame.width * share }
            func y(_ share: CGFloat) -> CGFloat { flipV ? frame.maxY - frame.height * share : frame.minY + frame.height * share }
            let drawn = shape == "bentConnector3"
                ? [CGPoint(x: x(0), y: y(0)), CGPoint(x: x(guides[0]), y: y(0)), CGPoint(x: x(guides[0]), y: y(1)), CGPoint(x: x(1), y: y(1))]
                : [CGPoint(x: x(0), y: y(0)), CGPoint(x: x(guides[0]), y: y(0)), CGPoint(x: x(guides[0]), y: y(guides[1])),
                   CGPoint(x: x(guides[2]), y: y(guides[1])), CGPoint(x: x(guides[2]), y: y(1)), CGPoint(x: x(1), y: y(1))]
            let metrics = ChartPicture.metrics(for: chart)
            let route = DependencyRoute.route(from: metrics.resolvedRect(for: chart.items[0], in: chart), to: metrics.resolvedRect(for: chart.items[1], in: chart), type: type)
            // The chart's own bends, less the one just before the arrowhead, which is straight on.
            let bends = (route.points.count > 5 ? [0, 1, 2, 3, 4] : [0, 1, 2]).map { route.points[$0] } + [route.tip]
            for (a, b) in zip(drawn, bends) {
                let there = placed(CGRect(origin: b, size: .zero), chart).origin
                #expect(hypot(a.x - there.x, a.y - there.y) < 0.05, "\(type) from day \(start)")
            }
            #expect(drawn.count == bends.count)
        }
    }

    /// Two bars finishing together: the link has no width of its own.
    @Test func aLinkStraightDownStillBends() throws {
        var chart = plain()
        chart.items[1].startDay = 0
        chart.dependencies = [Dependency(fromID: chart.items[0].id, toID: chart.items[1].id, type: .finishToFinish)]
        let slide = try slide(chart), link = try #require(try slide.named("Design to Build", "cxnSp"))
        let width = try slide.frame(link).width
        #expect(abs(width - 1) < 0.01)
    }

    // MARK: Colours and fonts

    @Test func thePaletteIsTheDecksAndTheRestIsWrittenIn() throws {
        var chart = plain()
        chart.items[1].themeColor = .custom
        chart.items[1].color = ItemColor(hex: "123456")
        chart.items[1].color.opacity = 0.5
        chart.items[2].themeColor = .palette(6)
        chart.resolveThemeColors()
        let package = PPTXChartRenderer.package(for: chart), slide = try Slide(package)
        let theme = try #require(package.parts.first { $0.path == "ppt/theme/theme1.xml" }).content
        #expect(theme.contains("<a:accent1><a:srgbClr val=\"4A90D9\"/></a:accent1>") && theme.contains("<a:dk2><a:srgbClr val=\"3A3F4B\"/></a:dk2>"))
        func fill(_ name: String, _ path: String) throws -> String? { try slide.value(try #require(try slide.named(name, "sp")), "p:spPr/*/a:gsLst/a:gs[1]/" + path) }
        #expect(try fill("Design", "a:schemeClr/@val") == "accent1" && fill("Design", "a:schemeClr/a:lumOff/@val") == "22000")
        #expect(try fill("Build", "a:schemeClr/@val") == nil && fill("Build", "a:srgbClr/@val") == "46617B")
        #expect(try fill("Build", "a:srgbClr/a:alpha/@val") == "50000")
        #expect(try fill("A name far too long for its bar", "a:schemeClr/@val") == nil)
        #expect(try slide.value(try #require(try slide.named("Launch", "sp")), "p:spPr/a:solidFill/a:schemeClr/@val") == "accent4")
    }

    /// A linked shade comes out as the chart's own, worked out as PowerPoint does.
    @Test func aLinkedShadeIsTheSameColour() {
        for theme in ChartTheme.builtIn {
            let colours = PPTXColours(theme)
            for color in theme.palette.prefix(6) {
                for (times, plus) in [(0.78, 0.22), (0.92, 0.0), (0.39, 0.61), (0.46, 0.5)] {
                    let xml = colours.mark(color, times: times, plus: plus, opacity: 1)
                    func share(_ name: String, _ otherwise: Double) -> Double {
                        guard let found = xml.range(of: "<a:\(name) val=\"") else { return otherwise }
                        return Double(xml[found.upperBound...].prefix { $0 != "\"" })! / 100_000
                    }
                    let shown = adjusted(color, saturation: share("satMod", 1), times: share("lumMod", 1), plus: share("lumOff", 0))
                    let wanted = ItemColor(red: color.red * times + plus, green: color.green * times + plus, blue: color.blue * times + plus)
                    #expect(shown.matchesRGB(wanted, tolerance: 0.004), "\(theme.name) \(PPTXColours.hex(color)) × \(times)")
                }
            }
        }
    }

    /// `color` with its saturation and lightness changed.
    private func adjusted(_ color: ItemColor, saturation: Double, times: Double, plus: Double) -> ItemColor {
        let parts = [color.red, color.green, color.blue], most = parts.max()!, least = parts.min()!
        let light = (most + least) / 2, spread = most - least
        let s = spread == 0 ? 0 : spread / (1 - abs(2 * light - 1))
        let newLight = min(1, light * times + plus), newSpread = min(1, s * saturation) * (1 - abs(2 * newLight - 1))
        let out = parts.map { spread == 0 ? newLight : newLight + ($0 - light) / spread * newSpread }
        return ItemColor(red: out[0], green: out[1], blue: out[2])
    }

    @Test func aChosenFontIsNamedAndTheSystemsIsnt() throws {
        var chart = plain()
        chart.items[1].fontName = "Georgia"
        let slide = try slide(chart)
        func face(_ name: String) throws -> String? { try slide.value(try #require(try slide.named(name, "sp")), ".//a:latin/@typeface") }
        #expect(try face("Design") == "+mn-lt" && face("Build") == "Georgia")
        #expect(PPTXChartRenderer.package(for: chart).theme.font == "Arial")
        chart.theme.fontFamily = "Avenir Next"
        #expect(PPTXChartRenderer.package(for: chart).theme.font == "Avenir Next")
    }
}
