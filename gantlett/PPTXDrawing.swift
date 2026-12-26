import Foundation
import CoreGraphics

/// Writes shapes as DrawingML, PowerPoint's own markup, from positions on
/// the chart's page: `crop` is the part of the page the slide shows, and
/// `scale` what it's drawn at. Knows nothing of charts, which is
/// `PPTXChartRenderer`'s job.
struct PPTXDrawing {
    let crop: CGRect
    let scale: CGFloat
    private var lastID = 1

    init(crop: CGRect, scale: CGFloat) {
        self.crop = crop
        self.scale = scale
    }

    /// Something drawn: what PowerPoint knows it by, and the page it covers.
    struct Node {
        var id: Int
        var frame: CGRect
        var xml: String
    }

    /// One path of a freeform.
    struct Part {
        var path: CGPath
        var filled = true
        var stroked = false
    }

    enum Geometry {
        case rect(CGRect)
        case rounded(CGRect, CGFloat)
        case ellipse(CGRect)
        case diamond(CGRect)
        /// Point down, as a milestone's is.
        case triangle(CGRect)
        /// A freeform whose frame is the paths' own bounds, or `frame`. Links
        /// attach to the middles of its frame's sides.
        case paths([Part], frame: CGRect? = nil)

        var frame: CGRect {
            switch self {
            case .rect(let rect), .rounded(let rect, _), .ellipse(let rect), .diamond(let rect), .triangle(let rect): rect
            case .paths(let parts, let frame):
                frame ?? parts.map(\.path.boundingBoxOfPath).reduce(.null) { $0.union($1) }
            }
        }
    }

    enum ArrowHead: String { case triangle, arrow }

    struct Stroke {
        /// A fill, from `PPTXColours`.
        var paint: String
        var width: CGFloat
        /// Lengths on and off, in points.
        var dash: [CGFloat] = []
        var roundEnds = false
        var head: ArrowHead? = nil
        /// How long the head should be, in points on the page.
        var headLength: CGFloat = 8
    }

    struct Run {
        var text: String
        var paint: String
        var size: CGFloat
        var bold = false
        var italic = false
        var underline = false
        var strikethrough = false
        /// Nil for the deck's own font.
        var family: String? = nil
    }

    struct Text {
        var paragraphs: [[Run]]
        var horizontal: HorizontalTextAlign = .leading
        var vertical: VerticalTextAlign = .center
        var left: CGFloat = 0
        var right: CGFloat = 0
        var bottom: CGFloat = 0
        var wraps = false
        var lineSpacing: Double = 1
    }

    // MARK: - Shapes

    mutating func shape(_ name: String, _ geometry: Geometry, fill: String? = nil, stroke: Stroke? = nil, text: Text? = nil,
                        rotation: Double = 0, description: String? = nil, isTextBox: Bool = false, isTitle: Bool = false,
                        locked: Bool = false) -> Node {
        let id = newID(), frame = geometry.frame
        let locks = locked ? "<a:spLocks noGrp=\"1\" noRot=\"1\" noMove=\"1\" noResize=\"1\"/>" : isTitle ? "<a:spLocks noGrp=\"1\"/>" : ""
        var flipped = false
        if case .triangle = geometry { flipped = true }
        let xml = "<p:sp><p:nvSpPr>\(properties(id, name, description))<p:cNvSpPr\(isTextBox ? " txBox=\"1\"" : "")>\(locks)</p:cNvSpPr>"
            + "<p:nvPr>\(isTitle ? "<p:ph type=\"title\"/>" : "")</p:nvPr></p:nvSpPr>"
            + "<p:spPr>\(transform(frame, rotation: rotation, flipV: flipped))\(markup(geometry))\(fill ?? "<a:noFill/>")\(line(stroke))</p:spPr>"
            + (text.map(body) ?? "") + "</p:sp>\n"
        return Node(id: id, frame: frame, xml: xml)
    }

    /// A straight line.
    mutating func line(_ name: String, from: CGPoint, to: CGPoint, stroke: Stroke, description: String? = nil, locked: Bool = false) -> Node {
        let id = newID()
        let frame = CGRect(x: min(from.x, to.x), y: min(from.y, to.y), width: abs(to.x - from.x), height: abs(to.y - from.y))
        let locks = locked ? "<a:cxnSpLocks noGrp=\"1\" noRot=\"1\" noMove=\"1\" noResize=\"1\"/>" : ""
        let xml = "<p:cxnSp><p:nvCxnSpPr>\(properties(id, name, description))<p:cNvCxnSpPr>\(locks)</p:cNvCxnSpPr><p:nvPr/></p:nvCxnSpPr>"
            + "<p:spPr>\(transform(frame, flipH: to.x < from.x, flipV: to.y < from.y))<a:prstGeom prst=\"line\"><a:avLst/></a:prstGeom>\(line(stroke))</p:spPr></p:cxnSp>\n"
        return Node(id: id, frame: frame, xml: xml)
    }

    /// An end of a link: the shape it's attached to, and which side.
    struct End {
        var shape: Int
        /// The side's number among the shape's connection points.
        var site: Int
    }

    /// A link with its bends where `route` has them, as PowerPoint's elbow
    /// connector: along, across, and along again, or twice that for a route
    /// that doubles back.
    mutating func connector(_ name: String, route: DependencyRoute, from: End?, to: End?, stroke: Stroke) -> Node {
        let id = newID(), start = route.points[0], end = route.tip
        // PowerPoint measures the bends in parts of the connector's width, so
        // one with no width to speak of is given a point, as it does itself.
        let least = 1 / scale
        let across = abs(end.x - start.x) < least ? (end.x < start.x ? -least : least) : end.x - start.x
        let down = end.y - start.y
        func share(_ x: CGFloat) -> Int { Int(((x - start.x) / across * 100_000).rounded()) }
        let doublesBack = route.points.count > 5
        var guides = [share(route.points[1].x)]
        if doublesBack {
            guides += [down == 0 ? 50_000 : Int(((route.points[2].y - start.y) / down * 100_000).rounded()), share(route.points[3].x)]
        }
        let frame = CGRect(x: min(start.x, start.x + across), y: min(start.y, end.y), width: abs(across), height: abs(down))
        let ends = (from.map { "<a:stCxn id=\"\($0.shape)\" idx=\"\($0.site)\"/>" } ?? "")
            + (to.map { "<a:endCxn id=\"\($0.shape)\" idx=\"\($0.site)\"/>" } ?? "")
        let values = guides.enumerated().map { "<a:gd name=\"adj\($0.offset + 1)\" fmla=\"val \($0.element)\"/>" }.joined()
        let xml = "<p:cxnSp><p:nvCxnSpPr>\(properties(id, name, nil))<p:cNvCxnSpPr>\(ends)</p:cNvCxnSpPr><p:nvPr/></p:nvCxnSpPr>"
            + "<p:spPr>\(transform(frame, flipH: across < 0, flipV: down < 0))<a:prstGeom prst=\"bentConnector\(doublesBack ? 5 : 3)\"><a:avLst>\(values)</a:avLst></a:prstGeom>"
            + "\(line(stroke))</p:spPr></p:cxnSp>\n"
        return Node(id: id, frame: frame, xml: xml)
    }

    /// `nodes` as one object, or nil for none. Its frame is theirs, unless
    /// `frame` says what a turned one turns about.
    mutating func group(_ name: String, _ nodes: [Node], frame: CGRect? = nil, rotation: Double = 0, description: String? = nil,
                        locked: Bool = false) -> Node? {
        guard !nodes.isEmpty else { return nil }
        let id = newID(), frame = frame ?? nodes.map(\.frame).reduce(.null) { $0.union($1) }
        let locks = locked ? "<a:grpSpLocks noGrp=\"1\" noRot=\"1\" noMove=\"1\" noResize=\"1\"/>" : ""
        let xml = "<p:grpSp><p:nvGrpSpPr>\(properties(id, name, description))<p:cNvGrpSpPr>\(locks)</p:cNvGrpSpPr><p:nvPr/></p:nvGrpSpPr>"
            + "<p:grpSpPr>\(transform(frame, rotation: rotation, isGroup: true))</p:grpSpPr>\n" + nodes.map(\.xml).joined() + "</p:grpSp>\n"
        return Node(id: id, frame: frame, xml: xml)
    }

    // MARK: - Markup

    private mutating func newID() -> Int {
        lastID += 1
        return lastID
    }

    private func properties(_ id: Int, _ name: String, _ description: String?) -> String {
        let text = description.map { " descr=\"\(PPTXPackage.escape($0))\"" } ?? ""
        return "<p:cNvPr id=\"\(id)\" name=\"\(PPTXPackage.escape(name.replacingOccurrences(of: "\n", with: " ")))\"\(text)/>"
    }

    /// A length on the page, in the slide's units.
    private func units(_ length: CGFloat) -> Int { Int((length * scale * PPTXPackage.unitsPerPoint).rounded()) }

    private func transform(_ frame: CGRect, rotation: Double = 0, flipH: Bool = false, flipV: Bool = false, isGroup: Bool = false) -> String {
        var attributes = ""
        let turned = rotation.truncatingRemainder(dividingBy: 360)
        if turned != 0 { attributes += " rot=\"\(Int(((turned < 0 ? turned + 360 : turned) * 60_000).rounded()))\"" }
        if flipH { attributes += " flipH=\"1\"" }
        if flipV { attributes += " flipV=\"1\"" }
        let x = units(frame.minX - crop.minX), y = units(frame.minY - crop.minY), width = units(frame.width), height = units(frame.height)
        let inner = isGroup ? "<a:chOff x=\"\(x)\" y=\"\(y)\"/><a:chExt cx=\"\(width)\" cy=\"\(height)\"/>" : ""
        return "<a:xfrm\(attributes)><a:off x=\"\(x)\" y=\"\(y)\"/><a:ext cx=\"\(width)\" cy=\"\(height)\"/>\(inner)</a:xfrm>"
    }

    private func markup(_ geometry: Geometry) -> String {
        func preset(_ name: String, _ guide: String = "") -> String { "<a:prstGeom prst=\"\(name)\"><a:avLst>\(guide)</a:avLst></a:prstGeom>" }
        switch geometry {
        case .rect: return preset("rect")
        case .rounded(let rect, let radius):
            let share = min(50_000, Int((radius / max(0.01, min(rect.width, rect.height)) * 100_000).rounded()))
            return preset("roundRect", "<a:gd name=\"adj\" fmla=\"val \(share)\"/>")
        case .ellipse: return preset("ellipse")
        case .diamond: return preset("diamond")
        case .triangle: return preset("triangle")
        case .paths(let parts, _):
            let frame = geometry.frame
            let width = max(1, units(frame.width)), height = max(1, units(frame.height))
            // The same order as a rectangle's: top, left, bottom, right.
            let sites = [("16200000", "hc", "t"), ("10800000", "l", "vc"), ("5400000", "hc", "b"), ("0", "r", "vc")]
                .map { "<a:cxn ang=\"\($0.0)\"><a:pos x=\"\($0.1)\" y=\"\($0.2)\"/></a:cxn>" }.joined()
            return "<a:custGeom><a:avLst/><a:gdLst/><a:ahLst/><a:cxnLst>\(sites)</a:cxnLst><a:rect l=\"l\" t=\"t\" r=\"r\" b=\"b\"/><a:pathLst>"
                + parts.map { part in
                    "<a:path w=\"\(width)\" h=\"\(height)\"\(part.filled ? "" : " fill=\"none\"")\(part.stroked ? "" : " stroke=\"0\"")>"
                        + commands(part.path, origin: frame.origin) + "</a:path>"
                }.joined() + "</a:pathLst></a:custGeom>"
        }
    }

    private func commands(_ path: CGPath, origin: CGPoint) -> String {
        var xml = ""
        func point(_ p: CGPoint) -> String { "<a:pt x=\"\(units(p.x - origin.x))\" y=\"\(units(p.y - origin.y))\"/>" }
        path.applyWithBlock { element in
            let points = element.pointee.points
            switch element.pointee.type {
            case .moveToPoint: xml += "<a:moveTo>\(point(points[0]))</a:moveTo>"
            case .addLineToPoint: xml += "<a:lnTo>\(point(points[0]))</a:lnTo>"
            case .addQuadCurveToPoint: xml += "<a:quadBezTo>\(point(points[0]))\(point(points[1]))</a:quadBezTo>"
            case .addCurveToPoint: xml += "<a:cubicBezTo>\(point(points[0]))\(point(points[1]))\(point(points[2]))</a:cubicBezTo>"
            case .closeSubpath: xml += "<a:close/>"
            @unknown default: break
            }
        }
        return xml
    }

    private func line(_ stroke: Stroke?) -> String {
        guard let stroke, stroke.width > 0 else { return "<a:ln><a:noFill/></a:ln>" }
        var xml = "<a:ln w=\"\(max(1, units(stroke.width)))\"\(stroke.roundEnds ? " cap=\"rnd\"" : "")>\(stroke.paint)"
        if stroke.dash.count == 2 {
            let lengths = stroke.dash.map { Int(($0 / stroke.width * 100_000).rounded()) }
            xml += "<a:custDash><a:ds d=\"\(lengths[0])\" sp=\"\(lengths[1])\"/></a:custDash>"
        }
        xml += "<a:round/>"
        if let head = stroke.head {
            // Heads come in three sizes, in line widths, a line under two
            // points counting as two: whichever is nearest the chart's own.
            let unit = max(2, stroke.width * scale), wanted = stroke.headLength * scale
            let sizes: [(name: String, length: CGFloat)] = [("sm", 2), ("med", 3), ("lg", 5)]
            let size = sizes.min { abs($0.length * unit - wanted) < abs($1.length * unit - wanted) }!.name
            xml += "<a:tailEnd type=\"\(head.rawValue)\" w=\"\(size)\" len=\"\(size)\"/>"
        }
        return xml + "</a:ln>"
    }

    private func body(_ text: Text) -> String {
        let anchor = switch text.vertical { case .top: "t"; case .center: "ctr"; case .bottom: "b" }
        let align = switch text.horizontal { case .leading: "l"; case .center: "ctr"; case .trailing: "r" }
        let spacing = abs(text.lineSpacing - 1) < 0.005 ? "" : "<a:lnSpc><a:spcPct val=\"\(Int((max(0.1, text.lineSpacing) * 100_000).rounded()))\"/></a:lnSpc>"
        let paragraphs = text.paragraphs.isEmpty ? [[]] : text.paragraphs
        return "<p:txBody><a:bodyPr wrap=\"\(text.wraps ? "square" : "none")\" lIns=\"\(units(text.left))\" tIns=\"0\" rIns=\"\(units(text.right))\" bIns=\"\(units(text.bottom))\" rtlCol=\"0\" anchor=\"\(anchor)\"><a:noAutofit/></a:bodyPr><a:lstStyle/>"
            + paragraphs.map { runs in
                "<a:p><a:pPr algn=\"\(align)\">\(spacing)</a:pPr>\(runs.map(markup).joined())</a:p>"
            }.joined() + "</p:txBody>"
    }

    private func markup(_ run: Run) -> String {
        // A point is the least PowerPoint takes.
        let size = max(100, Int((run.size * scale * 100).rounded()))
        var attributes = " sz=\"\(size)\" b=\"\(run.bold ? 1 : 0)\""
        if run.italic { attributes += " i=\"1\"" }
        if run.underline { attributes += " u=\"sng\"" }
        if run.strikethrough { attributes += " strike=\"sngStrike\"" }
        let face = run.family.map { "<a:latin typeface=\"\(PPTXPackage.escape($0))\"/><a:cs typeface=\"\(PPTXPackage.escape($0))\"/>" } ?? "<a:latin typeface=\"+mn-lt\"/>"
        return "<a:r><a:rPr\(attributes)>\(run.paint)\(face)</a:rPr><a:t>\(PPTXPackage.escape(run.text))</a:t></a:r>"
    }
}

/// A chart's colours as a deck's: the palette's first six slots are the
/// accents, its last the second text colour, and the page and its ink the
/// background and text. An object in one of them is linked to it, so it
/// follows the deck's theme.
nonisolated struct PPTXColours {
    let palette: [ItemColor]
    let page: ItemColor
    let ink: ItemColor

    init(_ theme: ChartTheme) {
        palette = theme.palette
        page = theme.pageBackground ?? ItemColor(red: 1, green: 1, blue: 1)
        ink = theme.pageInk ?? ItemColor(red: 0.12, green: 0.14, blue: 0.16)
    }

    static func hex(_ color: ItemColor) -> String {
        [color.red, color.green, color.blue].map { String(format: "%02X", min(255, max(0, Int(($0 * 255).rounded())))) }.joined()
    }

    /// The deck's name for a colour of the palette it has room for.
    func slot(_ color: ItemColor) -> String? {
        let hex = Self.hex(color)
        if let accent = palette.prefix(6).firstIndex(where: { Self.hex($0) == hex }) { return "accent\(accent + 1)" }
        return palette.last.map { Self.hex($0) == hex } == true ? "tx2" : nil
    }

    var pageFill: String { pageFill(opacity: 1) }
    func pageFill(opacity: Double) -> String { fill(scheme: "bg1", opacity) }
    func inkFill(opacity: Double = 1) -> String { fill(scheme: "tx1", opacity) }

    /// `color`, with `opacity` over its own.
    func solid(_ color: ItemColor, opacity: Double = 1) -> String {
        "<a:solidFill>\(mark(color, opacity: color.opacity * opacity))</a:solidFill>"
    }

    /// A bar's fill, from a lighter shade of `color` down to a darker one, as
    /// the chart shades it. `paled` is for work still to do, under a theme
    /// that lightens it.
    func bar(_ color: ItemColor, paled: Bool = false) -> String {
        let (top, bottom) = paled ? ((0.39, 0.61), (0.46, 0.5)) : ((0.78, 0.22), (0.92, 0))
        return gradient([(0, mark(color, times: top.0, plus: top.1, opacity: color.opacity)),
                         (1, mark(color, times: bottom.0, plus: bottom.1, opacity: color.opacity))], angle: 90)
    }

    /// Stops along a line at `angle`, clockwise from left to right.
    func gradient(_ stops: [(at: Double, color: String)], angle: Double) -> String {
        "<a:gradFill rotWithShape=\"1\"><a:gsLst>"
            + stops.map { "<a:gs pos=\"\(Int(($0.at * 100_000).rounded()))\">\($0.color)</a:gs>" }.joined()
            + "</a:gsLst><a:lin ang=\"\(Int((FillGradient.normalized(angle) * 60_000).rounded()) % 21_600_000)\" scaled=\"0\"/></a:gradFill>"
    }

    private func fill(scheme: String, _ opacity: Double) -> String {
        "<a:solidFill><a:schemeClr val=\"\(scheme)\">\(alpha(opacity))</a:schemeClr></a:solidFill>"
    }

    private func alpha(_ opacity: Double) -> String {
        opacity >= 0.9995 ? "" : "<a:alpha val=\"\(Int((min(1, max(0, opacity)) * 100_000).rounded()))\"/>"
    }

    /// `color` with each of its parts multiplied and added to, which is how
    /// the chart lightens and darkens. A linked colour says it in hue,
    /// saturation, and lightness, which are all a deck's colours can be
    /// changed by.
    func mark(_ color: ItemColor, times: Double = 1, plus: Double = 0, opacity: Double) -> String {
        let shade = ItemColor(red: color.red * times + plus, green: color.green * times + plus, blue: color.blue * times + plus)
        guard let slot = slot(color) else { return "<a:srgbClr val=\"\(Self.hex(shade))\">\(alpha(opacity))</a:srgbClr>" }
        var changes = ""
        if times != 1 || plus != 0 {
            let before = Self.saturation(color), after = Self.saturation(shade)
            if before > 0, abs(after / before - 1) > 0.005 { changes += "<a:satMod val=\"\(Int((after / before * 100_000).rounded()))\"/>" }
            changes += "<a:lumMod val=\"\(Int((times * 100_000).rounded()))\"/>"
            if plus != 0 { changes += "<a:lumOff val=\"\(Int((plus * 100_000).rounded()))\"/>" }
        }
        return "<a:schemeClr val=\"\(slot)\">\(changes)\(alpha(opacity))</a:schemeClr>"
    }

    private static func saturation(_ color: ItemColor) -> Double {
        let most = max(color.red, color.green, color.blue), least = min(color.red, color.green, color.blue)
        let room = 1 - abs(most + least - 1)
        return room > 0.0001 ? (most - least) / room : 0
    }
}
