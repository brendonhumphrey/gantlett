import Foundation
import CoreGraphics

/// The file a PowerPoint slide is saved in (see `docs/spec/powerpoint.md`):
/// one slide's shapes, drawn by `PPTXChartRenderer`, with the fixed parts
/// round them that make a deck PowerPoint will open. Everything is written
/// by hand, so the app needs no Office library.
nonisolated struct PPTXPackage {
    /// The deck's colours, as six-digit hex: the chart's own palette (see
    /// `PPTXChartRenderer.Colours`).
    struct Theme {
        var name: String
        var page: String
        var ink: String
        var secondInk: String
        var secondPage: String
        /// Six of them.
        var accents: [String]
        var font: String
    }

    /// English Metric Units, PowerPoint's own, in a point.
    static let unitsPerPoint: CGFloat = 12700

    var title: String
    /// The slide, in points.
    var size: CGSize
    var theme: Theme
    /// The slide's shapes, as DrawingML.
    var shapes: String

    var data: Data { Self.zip(parts.map { ($0.path, Data($0.content.utf8)) }) }

    /// Every file in the package, in the order they're written.
    var parts: [(path: String, content: String)] {
        [
            ("[Content_Types].xml", contentTypes),
            ("_rels/.rels", Self.relationships([
                (Self.office + "/officeDocument", "ppt/presentation.xml"),
                ("http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties", "docProps/core.xml"),
                (Self.office + "/extended-properties", "docProps/app.xml"),
            ])),
            ("docProps/core.xml", Self.header + """
            <cp:coreProperties xmlns:cp="http://schemas.openxmlformats.org/package/2006/metadata/core-properties" xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>\(Self.escape(title))</dc:title></cp:coreProperties>
            """),
            ("docProps/app.xml", Self.header + """
            <Properties xmlns="http://schemas.openxmlformats.org/officeDocument/2006/extended-properties"><Application>Gantlett</Application><Slides>1</Slides></Properties>
            """),
            ("ppt/presentation.xml", presentation),
            ("ppt/_rels/presentation.xml.rels", Self.relationships([
                (Self.office + "/slideMaster", "slideMasters/slideMaster1.xml"),
                (Self.office + "/slide", "slides/slide1.xml"),
                (Self.office + "/theme", "theme/theme1.xml"),
            ])),
            ("ppt/theme/theme1.xml", themePart),
            ("ppt/slideMasters/slideMaster1.xml", master),
            ("ppt/slideMasters/_rels/slideMaster1.xml.rels", Self.relationships([
                (Self.office + "/slideLayout", "../slideLayouts/slideLayout1.xml"),
                (Self.office + "/theme", "../theme/theme1.xml"),
            ])),
            ("ppt/slideLayouts/slideLayout1.xml", layout),
            ("ppt/slideLayouts/_rels/slideLayout1.xml.rels", Self.relationships([
                (Self.office + "/slideMaster", "../slideMasters/slideMaster1.xml"),
            ])),
            ("ppt/slides/slide1.xml", slide),
            ("ppt/slides/_rels/slide1.xml.rels", Self.relationships([
                (Self.office + "/slideLayout", "../slideLayouts/slideLayout1.xml"),
            ])),
        ]
    }

    // MARK: - Parts

    private static let header = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    private static let office = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
    private static let namespaces = "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
        + "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
        + "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\""

    private static func relationships(_ targets: [(type: String, target: String)]) -> String {
        header + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
            + targets.enumerated().map { "<Relationship Id=\"rId\($0.offset + 1)\" Type=\"\($0.element.type)\" Target=\"\($0.element.target)\"/>" }.joined()
            + "</Relationships>"
    }

    private var contentTypes: String {
        let presentationML = "application/vnd.openxmlformats-officedocument.presentationml."
        let overrides = [
            ("/ppt/presentation.xml", presentationML + "presentation.main+xml"),
            ("/ppt/slideMasters/slideMaster1.xml", presentationML + "slideMaster+xml"),
            ("/ppt/slideLayouts/slideLayout1.xml", presentationML + "slideLayout+xml"),
            ("/ppt/slides/slide1.xml", presentationML + "slide+xml"),
            ("/ppt/theme/theme1.xml", "application/vnd.openxmlformats-officedocument.theme+xml"),
            ("/docProps/core.xml", "application/vnd.openxmlformats-package.core-properties+xml"),
            ("/docProps/app.xml", "application/vnd.openxmlformats-officedocument.extended-properties+xml"),
        ]
        return Self.header + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
            + "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
            + "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
            + overrides.map { "<Override PartName=\"\($0.0)\" ContentType=\"\($0.1)\"/>" }.joined() + "</Types>"
    }

    private var width: Int { Int((size.width * Self.unitsPerPoint).rounded()) }
    private var height: Int { Int((size.height * Self.unitsPerPoint).rounded()) }

    private var presentation: String {
        Self.header + """
        <p:presentation \(Self.namespaces)><p:sldMasterIdLst><p:sldMasterId id="2147483648" r:id="rId1"/></p:sldMasterIdLst><p:sldIdLst><p:sldId id="256" r:id="rId2"/></p:sldIdLst><p:sldSz cx="\(width)" cy="\(height)"/><p:notesSz cx="6858000" cy="9144000"/></p:presentation>
        """
    }

    private static let emptyTree = "<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
        + "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>"

    /// The title placeholder a slide's title is one of, so it shows in
    /// PowerPoint's outline.
    private func titlePlaceholder() -> String {
        let inset = width / 24
        return "<p:sp><p:nvSpPr><p:cNvPr id=\"2\" name=\"Title\"/><p:cNvSpPr><a:spLocks noGrp=\"1\"/></p:cNvSpPr><p:nvPr><p:ph type=\"title\"/></p:nvPr></p:nvSpPr>"
            + "<p:spPr><a:xfrm><a:off x=\"\(inset)\" y=\"\(height / 24)\"/><a:ext cx=\"\(width - 2 * inset)\" cy=\"\(height / 8)\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr>"
            + "<p:txBody><a:bodyPr anchor=\"ctr\"/><a:lstStyle/><a:p><a:r><a:rPr/><a:t>Title</a:t></a:r></a:p></p:txBody></p:sp>"
    }

    private var master: String {
        let level = "<a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/><a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/>"
        return Self.header + "<p:sldMaster \(Self.namespaces)><p:cSld>"
            + "<p:bg><p:bgPr><a:solidFill><a:schemeClr val=\"bg1\"/></a:solidFill><a:effectLst/></p:bgPr></p:bg>"
            + "<p:spTree>\(Self.emptyTree)\(titlePlaceholder())</p:spTree></p:cSld>"
            + "<p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
            + "<p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" r:id=\"rId1\"/></p:sldLayoutIdLst>"
            + "<p:txStyles><p:titleStyle><a:lvl1pPr algn=\"l\"><a:defRPr sz=\"2800\" b=\"1\">\(level)</a:defRPr></a:lvl1pPr></p:titleStyle>"
            + "<p:bodyStyle><a:lvl1pPr><a:defRPr sz=\"1800\">\(level)</a:defRPr></a:lvl1pPr></p:bodyStyle>"
            + "<p:otherStyle><a:lvl1pPr><a:defRPr sz=\"1800\">\(level)</a:defRPr></a:lvl1pPr></p:otherStyle></p:txStyles></p:sldMaster>"
    }

    private var layout: String {
        Self.header + "<p:sldLayout \(Self.namespaces) type=\"titleOnly\" preserve=\"1\"><p:cSld name=\"Title Only\">"
            + "<p:spTree>\(Self.emptyTree)\(titlePlaceholder())</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>"
    }

    private var slide: String {
        Self.header + "<p:sld \(Self.namespaces)><p:cSld name=\"\(Self.escape(title))\"><p:spTree>\(Self.emptyTree)\(shapes)</p:spTree></p:cSld>"
            + "<p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>"
    }

    private var themePart: String {
        func colour(_ name: String, _ hex: String) -> String { "<a:\(name)><a:srgbClr val=\"\(hex)\"/></a:\(name)>" }
        let placeholder = "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>"
        let font = "<a:latin typeface=\"\(Self.escape(theme.font))\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/>"
        let accents = theme.accents.enumerated().map { colour("accent\($0.offset + 1)", $0.element) }.joined()
        let lines = [6350, 12700, 19050].map { "<a:ln w=\"\($0)\">\(placeholder)</a:ln>" }.joined()
        let effects = String(repeating: "<a:effectStyle><a:effectLst/></a:effectStyle>", count: 3)
        return Self.header + "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"\(Self.escape(theme.name))\"><a:themeElements>"
            + "<a:clrScheme name=\"\(Self.escape(theme.name))\">" + colour("dk1", theme.ink) + colour("lt1", theme.page)
            + colour("dk2", theme.secondInk) + colour("lt2", theme.secondPage) + accents
            + colour("hlink", theme.accents[0]) + colour("folHlink", theme.accents[4]) + "</a:clrScheme>"
            + "<a:fontScheme name=\"\(Self.escape(theme.name))\"><a:majorFont>\(font)</a:majorFont><a:minorFont>\(font)</a:minorFont></a:fontScheme>"
            + "<a:fmtScheme name=\"Plain\"><a:fillStyleLst>\(String(repeating: placeholder, count: 3))</a:fillStyleLst>"
            + "<a:lnStyleLst>\(lines)</a:lnStyleLst><a:effectStyleLst>\(effects)</a:effectStyleLst>"
            + "<a:bgFillStyleLst>\(String(repeating: placeholder, count: 3))</a:bgFillStyleLst></a:fmtScheme></a:themeElements></a:theme>"
    }

    /// For text or an attribute, without the control characters XML can't hold.
    static func escape(_ text: String) -> String {
        String(String.UnicodeScalarView(text.unicodeScalars.filter {
            ($0.value >= 0x20 || $0 == "\t" || $0 == "\n") && $0.value != 0xFFFE && $0.value != 0xFFFF
        }))
            .replacingOccurrences(of: "&", with: "&amp;")
            .replacingOccurrences(of: "<", with: "&lt;")
            .replacingOccurrences(of: ">", with: "&gt;")
            .replacingOccurrences(of: "\"", with: "&quot;")
    }

    // MARK: - Zip

    /// A zip archive of `files`, compressed where that helps. The dates are
    /// all the format's first, so the same chart always gives the same file.
    static func zip(_ files: [(path: String, data: Data)]) -> Data {
        var archive = Data(), directory = Data()
        func append(_ value: UInt32, _ bytes: Int, to data: inout Data) {
            for byte in 0..<bytes { data.append(UInt8((value >> (8 * UInt32(byte))) & 0xFF)) }
        }
        for file in files {
            let deflated = (try? (file.data as NSData).compressed(using: .zlib)) as Data?
            let packed = deflated.flatMap { $0.count < file.data.count ? $0 : nil }
            let body = packed ?? file.data
            let name = Data(file.path.utf8), offset = UInt32(archive.count)
            // What the local header and the directory's entry have in common.
            var common = Data()
            append(20, 2, to: &common)                              // version needed
            append(0x0800, 2, to: &common)                          // UTF-8 names
            append(packed == nil ? 0 : 8, 2, to: &common)           // stored or deflated
            append(0, 2, to: &common)                               // time
            append(0x21, 2, to: &common)                            // 1 January 1980
            append(crc32(file.data), 4, to: &common)
            append(UInt32(body.count), 4, to: &common)
            append(UInt32(file.data.count), 4, to: &common)
            append(UInt32(name.count), 2, to: &common)
            append(0, 2, to: &common)                               // no extra field

            append(0x04034B50, 4, to: &archive)
            archive.append(common)
            archive.append(name)
            archive.append(body)

            append(0x02014B50, 4, to: &directory)
            append(20, 2, to: &directory)                           // version made by
            directory.append(common)
            append(0, 2, to: &directory)                            // no comment
            append(0, 2, to: &directory)                            // disk
            append(0, 2, to: &directory)                            // attributes
            append(0, 4, to: &directory)
            append(offset, 4, to: &directory)
            directory.append(name)
        }
        let start = UInt32(archive.count)
        archive.append(directory)
        append(0x06054B50, 4, to: &archive)
        append(0, 4, to: &archive)                                  // disks
        append(UInt32(files.count), 2, to: &archive)
        append(UInt32(files.count), 2, to: &archive)
        append(UInt32(directory.count), 4, to: &archive)
        append(start, 4, to: &archive)
        append(0, 2, to: &archive)
        return archive
    }

    private static let crcTable: [UInt32] = (0..<256).map { index in
        (0..<8).reduce(UInt32(index)) { value, _ in value & 1 == 1 ? 0xEDB88320 ^ (value >> 1) : value >> 1 }
    }

    static func crc32(_ data: Data) -> UInt32 {
        ~data.reduce(~UInt32(0)) { crcTable[Int(($0 ^ UInt32($1)) & 0xFF)] ^ ($0 >> 8) }
    }
}
