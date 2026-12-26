import Foundation

/// Reads a plan from an Excel workbook: the first visible sheet with a task
/// table on it, turned into the rows a CSV import reads, so the two are read
/// by one set of rules (see `docs/spec/interchange.md`, "Excel workbooks").
///
/// A workbook is somebody else's file. What it unpacks to is bounded, a
/// document type declaration (which no workbook has) is refused, macros and
/// formulas are never run, and nothing outside the file is opened.
nonisolated enum XLSXInterchange {
    /// The most a workbook may be, and unpack to, in bytes.
    static let sizeLimit = 50_000_000, unpackedLimit = 200_000_000
    static let rowLimit = 10_000
    /// How far down the header row may be, below a title and notes.
    static let headerDepth = 50
    static let columnLimit = 500

    static func read(_ data: Data, sheet: String? = nil, unpackedLimit: Int = unpackedLimit) throws -> InterchangeProject {
        // Excel's older format, and also how a password-protected workbook
        // is wrapped.
        if data.starts(with: [0xD0, 0xCF, 0x11, 0xE0]) {
            throw problem("That workbook has a password, or was saved in Excel’s older .xls format. In Excel, take off the password or save it as an Excel Workbook (.xlsx), then import it again.")
        }
        guard data.count <= sizeLimit else { throw tooLarge }
        do {
            var workbook = try Workbook(ZipReader(data, limit: unpackedLimit))
            return try workbook.plan(preferring: sheet)
        } catch ZipReader.Problem.tooLarge {
            throw tooLarge
        } catch ZipReader.Problem.encrypted {
            throw problem("That workbook has a password. Take it off in Excel, then import it again.")
        } catch is ZipReader.Problem {
            throw unreadable
        }
    }

    fileprivate static func problem(_ text: String) -> ChartInterchangeError { .malformed(text) }
    fileprivate static var unreadable: ChartInterchangeError {
        problem("That file couldn’t be read as an Excel workbook. If it opens in Excel, save it there as an Excel Workbook (.xlsx), then import it again.")
    }
    fileprivate static var tooLarge: ChartInterchangeError {
        problem("That workbook is too large to import. Copy the sheet with the plan into a workbook of its own, with no more than \(rowLimit.formatted()) rows.")
    }

    // MARK: - Dates

    /// The day a serial number stands for, as `yyyy-MM-dd`. Excel counts
    /// from 1 January 1900 as day 1, and believes that there was a 29
    /// February that year; workbooks from older Macs count from 1 January
    /// 1904 as day 0.
    static func day(_ serial: Double, is1904: Bool) -> String? {
        // A time of day is dropped, half a second being taken for rounding.
        guard serial.isFinite, serial >= 0, serial < 2_958_466 else { return nil }
        var days = Int((serial + 0.5 / 86_400).rounded(.down))
        if is1904 {
            days += 1462
        } else if days == 0 || days == 60 {
            return nil
        } else if days < 60 {
            days += 1
        }
        // From 30 December 1899, in a calendar with no clocks to change.
        var calendar = Calendar(identifier: .gregorian)
        calendar.timeZone = .gmt
        guard let origin = calendar.date(from: DateComponents(year: 1899, month: 12, day: 30)),
              let date = calendar.date(byAdding: .day, value: days, to: origin) else { return nil }
        let parts = calendar.dateComponents([.year, .month, .day], from: date)
        guard let year = parts.year, let month = parts.month, let day = parts.day, year <= 9999 else { return nil }
        return String(format: "%04d-%02d-%02d", year, month, day)
    }

    /// What a number is shown as.
    enum NumberStyle: Equatable { case plain, date, time, percent }

    static func style(builtIn id: Int) -> NumberStyle {
        switch id {
        case 9, 10: .percent
        case 14...17, 22, 27...31, 36, 50...58: .date
        case 18...21, 32...35, 45...47: .time
        default: .plain
        }
    }

    /// Told from the letters in the first part of a number format, leaving
    /// out what's quoted, escaped, or in brackets (a colour, a language).
    static func style(ofFormat code: String) -> NumberStyle {
        var letters = "", isQuoted = false, isBracketed = false, bracket = "", skips = false
        for character in code.lowercased() {
            if skips { skips = false; continue }
            switch character {
            case "\"" where !isBracketed: isQuoted.toggle()
            case _ where isQuoted: break
            case "[": isBracketed = true; bracket = ""
            case "]":
                isBracketed = false
                // Hours past a day's worth: [h]:mm.
                if !bracket.isEmpty, Set(bracket).count == 1, "hms".contains(bracket.first!) { letters += bracket }
            case _ where isBracketed: bracket.append(character)
            case "\\", "_", "*": skips = true
            case ";": return style(ofLetters: letters)
            default: letters.append(character)
            }
        }
        return style(ofLetters: letters)
    }

    private static func style(ofLetters letters: String) -> NumberStyle {
        if letters.contains("general") { return .plain }
        if letters.contains(where: { "yd".contains($0) }) { return .date }
        if letters.contains(where: { "hs".contains($0) }) { return .time }
        if letters.contains("m") { return .date }
        return letters.contains("%") ? .percent : .plain
    }

    // MARK: - Cells

    fileprivate enum Cell {
        case text(String), number(Double, NumberStyle), flag(Bool), error
        /// A formula whose result was never saved.
        case unanswered

        /// As the task table's reader expects it under `field`.
        func text(for field: CSVInterchange.Field?, is1904: Bool) -> String {
            switch self {
            case .text(let text): return text
            case .error, .unanswered: return ""
            case .flag(let isOn): return field == .percentComplete ? (isOn ? "100%" : "0%") : (isOn ? "Yes" : "No")
            case .number(let value, let style):
                let plain = value == value.rounded() && abs(value) < 1e15 ? String(Int64(value)) : String(value)
                switch field {
                // A number in a date's column is a date however it's shown.
                case .start, .finish, .baselineStart, .baselineFinish, .deadline:
                    return XLSXInterchange.day(value, is1904: is1904) ?? ""
                case .work: return style == .time ? String(value * 24) : plain
                case .percentComplete: return style == .percent ? String(value * 100) + "%" : plain
                case .id, .uniqueID, .duration, .outlineLevel, .predecessors: return plain
                default: return style == .date ? XLSXInterchange.day(value, is1904: is1904) ?? plain : plain
                }
            }
        }
    }

    /// "BC12" as its column and row, from 0.
    fileprivate static func place(_ reference: Substring) -> (column: Int, row: Int)? {
        var column = 0
        let letters = reference.prefix { $0.isASCII && $0.isLetter }
        guard !letters.isEmpty, letters.count <= 3, let row = Int(reference.dropFirst(letters.count)), row > 0 else { return nil }
        for letter in letters.uppercased().utf8 { column = column * 26 + Int(letter) - 64 }
        return (column - 1, row - 1)
    }

    /// Text as Office writes it, with control characters as `_x000D_`.
    fileprivate static func unescaped(_ text: String) -> String {
        guard text.contains("_x") else { return text }
        var out = "", rest = Substring(text)
        while let found = rest.range(of: "_x[0-9A-Fa-f]{4}_", options: .regularExpression) {
            out += rest[..<found.lowerBound]
            if let code = UInt32(rest[found].dropFirst(2).dropLast(), radix: 16), let scalar = Unicode.Scalar(code) {
                out.unicodeScalars.append(scalar)
            }
            rest = rest[found.upperBound...]
        }
        return (out + rest).replacingOccurrences(of: "\r\n", with: "\n").replacingOccurrences(of: "\r", with: "\n")
    }

    // MARK: - Workbook

    private struct Workbook {
        var files: ZipReader
        var strings: [String] = []
        var styles: [NumberStyle] = []
        var is1904 = false
        var sheets: [(name: String, path: String)] = []

        init(_ files: ZipReader) throws {
            self.files = files
            let root = try relationships(of: "")
            guard let main = root.first(where: { $0.type.hasSuffix("/officeDocument") })?.path else { throw unreadable }
            let parts = try relationships(of: main)

            var found: [(name: String, id: String)] = [], countsFrom1904 = false
            try parse(main) { element, attributes, _ in
                switch element {
                case "workbookPr": countsFrom1904 = ["1", "true"].contains(attributes["date1904"])
                // A sheet somebody hid isn't what they mean to import.
                case "sheet" where (attributes["state"] ?? "visible") == "visible":
                    if let id = attributes.first(where: { $0.key.hasSuffix(":id") })?.value { found.append((attributes["name"] ?? "", id)) }
                default: break
                }
            }
            is1904 = countsFrom1904
            sheets = found.compactMap { sheet in
                parts.first { $0.id == sheet.id && $0.type.hasSuffix("/worksheet") }.map { (sheet.name, $0.path) }
            }
            if let path = parts.first(where: { $0.type.hasSuffix("/sharedStrings") })?.path { try readStrings(path) }
            if let path = parts.first(where: { $0.type.hasSuffix("/styles") })?.path { try readStyles(path) }
        }

        /// What a part of the workbook refers to inside the file. A link to
        /// anything outside it is passed over.
        private mutating func relationships(of part: String) throws -> [(id: String, type: String, path: String)] {
            let folder = (part as NSString).deletingLastPathComponent, name = (part as NSString).lastPathComponent
            var out: [(id: String, type: String, path: String)] = []
            try parse((folder.isEmpty ? "" : folder + "/") + "_rels/\(name).rels") { element, attributes, _ in
                guard element == "Relationship", attributes["TargetMode"] != "External",
                      let id = attributes["Id"], let type = attributes["Type"], let target = attributes["Target"] else { return }
                var path: [Substring] = target.hasPrefix("/") ? [] : folder.split(separator: "/")
                for step in target.split(separator: "/") where step != "." {
                    if step == ".." { _ = path.popLast() } else { path.append(step) }
                }
                out.append((id, type, path.joined(separator: "/")))
            }
            return out
        }

        /// Reads a part, calling `onEnd` as each element closes, with its
        /// text.
        private mutating func parse(_ path: String, onEnd: @escaping (_ element: String, _ attributes: [String: String], _ text: String) -> Void) throws {
            guard let data = try files.file(path) else { throw unreadable }
            try XMLReader(onEnd: onEnd).read(data)
        }

        private mutating func readStrings(_ path: String) throws {
            var all: [String] = [], text = ""
            var isPhonetic = false
            guard let data = try files.file(path) else { throw unreadable }
            try XMLReader(onStart: { element, _ in if element == "rPh" { isPhonetic = true } }, onEnd: { element, _, content in
                switch element {
                case "t": if !isPhonetic { text += content }
                case "rPh": isPhonetic = false
                case "si":
                    all.append(XLSXInterchange.unescaped(text))
                    text = ""
                default: break
                }
            }).read(data)
            strings = all
        }

        private mutating func readStyles(_ path: String) throws {
            var custom: [Int: NumberStyle] = [:], ids: [Int] = [], isCells = false
            guard let data = try files.file(path) else { throw unreadable }
            try XMLReader(onStart: { element, attributes in
                switch element {
                case "cellXfs": isCells = true
                case "xf" where isCells: ids.append(attributes["numFmtId"].flatMap(Int.init) ?? 0)
                case "numFmt":
                    if let id = attributes["numFmtId"].flatMap(Int.init), let code = attributes["formatCode"] {
                        custom[id] = XLSXInterchange.style(ofFormat: code)
                    }
                default: break
                }
            }, onEnd: { element, _, _ in if element == "cellXfs" { isCells = false } }).read(data)
            styles = ids.map { custom[$0] ?? XLSXInterchange.style(builtIn: $0) }
        }

        /// The plan on `preferred`, or else on the first sheet, in the order
        /// of their tabs, with a task table on it.
        mutating func plan(preferring preferred: String?) throws -> InterchangeProject {
            var wasTooLong = false
            for sheet in sheets.filter({ $0.name == preferred }) + sheets.filter({ $0.name != preferred }) {
                guard let data = try files.file(sheet.path) else { throw unreadable }
                let reader = SheetReader(strings: strings, styles: styles, is1904: is1904)
                try reader.read(data)
                guard let header = reader.header else { continue }
                if reader.isTooLong {
                    wasTooLong = true
                    continue
                }
                var project = try reader.project(under: header)
                project.sheet = sheet.name
                return project
            }
            guard !wasTooLong else { throw tooLarge }
            throw problem("That workbook has no sheet with a table of tasks. Gantlett looks for a row that names the columns, with at least a name (such as Task) and a date (such as Start or Due Date), on a sheet that isn’t hidden.")
        }
    }

    // MARK: - A sheet

    private final class SheetReader {
        private let strings: [String], styles: [NumberStyle], is1904: Bool
        private var rows: [(number: Int, level: Int, cells: [Int: Cell])] = []
        private var merges: [(column: Int, rows: ClosedRange<Int>)] = []
        private(set) var header: CSVInterchange.Header?
        private(set) var isTooLong = false

        private var row = 0, column = 0, level = 0
        private var cells: [Int: Cell] = [:]
        private var value: String?, inline = "", hasFormula = false, isPhonetic = false

        init(strings: [String], styles: [NumberStyle], is1904: Bool) {
            self.strings = strings
            self.styles = styles
            self.is1904 = is1904
            row = -1
        }

        func read(_ data: Data) throws {
            let reader = XMLReader(onStart: { [unowned self] element, attributes in
                switch element {
                case "row":
                    row = attributes["r"].flatMap(Int.init).map { $0 - 1 } ?? row + 1
                    level = min(max(attributes["outlineLevel"].flatMap(Int.init) ?? 0, 0), 7)
                    column = -1
                    cells = [:]
                case "c":
                    column = attributes["r"].flatMap { XLSXInterchange.place($0[...])?.column } ?? column + 1
                    value = nil
                    inline = ""
                    hasFormula = false
                case "rPh": isPhonetic = true
                default: break
                }
            }, onEnd: { [unowned self] element, attributes, text in
                switch element {
                case "v": value = text
                case "f": hasFormula = true
                case "t": if !isPhonetic { inline += text }
                case "rPh": isPhonetic = false
                case "c": if column < XLSXInterchange.columnLimit, let cell = cell(attributes) { cells[column] = cell }
                case "row": endRow()
                case "mergeCell":
                    let ends = (attributes["ref"] ?? "").split(separator: ":").compactMap(XLSXInterchange.place)
                    if ends.count == 2, ends[0].row < ends[1].row { merges.append((ends[0].column, ends[0].row...ends[1].row)) }
                default: break
                }
            })
            reader.shouldStop = { [unowned self] in isTooLong || (header == nil && rows.count >= XLSXInterchange.headerDepth) }
            try reader.read(data)
        }

        private func cell(_ attributes: [String: String]) -> Cell? {
            let type = attributes["t"] ?? "n"
            if type == "inlineStr" { return inline.isEmpty ? nil : .text(XLSXInterchange.unescaped(inline)) }
            // LibreOffice and Excel both write an empty value for a formula
            // whose answer is empty text, which is an answer.
            guard let value else { return hasFormula ? .unanswered : nil }
            switch type {
            case "s": return Int(value).flatMap { strings.indices.contains($0) ? .text(strings[$0]) : nil }
            case "str": return value.isEmpty ? nil : .text(XLSXInterchange.unescaped(value))
            case "b": return .flag(value == "1" || value == "true")
            case "e": return .error
            case "d": return .text(String(value.prefix(10)))
            default:
                guard let number = Double(value), number.isFinite else { return hasFormula ? .unanswered : nil }
                let style = attributes["s"].flatMap(Int.init).flatMap { styles.indices.contains($0) ? styles[$0] : nil } ?? .plain
                return .number(number, style)
            }
        }

        private func endRow() {
            guard !cells.isEmpty else { return }
            if header == nil {
                let header = CSVInterchange.Header(texts(of: cells))
                if header.isTaskTable {
                    self.header = header
                    rows = []
                    return
                }
            }
            guard rows.count < XLSXInterchange.rowLimit else {
                isTooLong = true
                return
            }
            rows.append((row, level, cells))
        }

        private func texts(of cells: [Int: Cell]) -> [String] {
            (0...(cells.keys.max() ?? 0)).map { index in
                cells[index]?.text(for: header?.field(at: index), is1904: is1904) ?? ""
            }
        }

        func project(under header: CSVInterchange.Header) throws -> InterchangeProject {
            // A cell merged down several rows says the same of each: whose
            // they are, or when. A name or an ID is one row's.
            let places = Dictionary(rows.enumerated().map { ($0.element.number, $0.offset) }, uniquingKeysWith: { first, _ in first })
            let shared = Set(header.columns.filter { ![.id, .uniqueID, .name].contains($0.key) }.values)
                .union(header.markers.map(\.index)).union(header.notes.values)
            for merge in merges where shared.contains(merge.column) {
                guard let first = places[merge.rows.lowerBound], let cell = rows[first].cells[merge.column] else { continue }
                for index in rows.indices.dropFirst(first + 1).prefix(while: { merge.rows.contains(rows[$0].number) })
                where rows[index].cells[merge.column] == nil {
                    rows[index].cells[merge.column] = cell
                }
            }
            for row in rows {
                for (column, cell) in row.cells {
                    guard case .unanswered = cell, header.field(at: column) != nil else { continue }
                    throw problem("The formula in cell \(Self.letters(column))\(row.number + 1) has no answer saved with it. Open the workbook in Excel, save it, then import it again.")
                }
            }
            let last = header.columns.values.max() ?? 0
            let table = rows.map { row -> [String] in
                let texts = texts(of: row.cells)
                return texts + Array(repeating: "", count: max(0, last + 1 - texts.count))
            }
            return try CSVInterchange.read(table, under: header, groupLevels: rows.map(\.level))
        }

        private static func letters(_ column: Int) -> String {
            var out = "", rest = column + 1
            while rest > 0 {
                out = String(UnicodeScalar(UInt8(65 + (rest - 1) % 26))) + out
                rest = (rest - 1) / 26
            }
            return out
        }
    }

    // MARK: - XML

    /// The system's own XML parser, as closures. A document type
    /// declaration ends it: a workbook has none, and entities that expand to
    /// gigabytes, or name a file, need one.
    private final class XMLReader: NSObject, XMLParserDelegate {
        private let onStart: (String, [String: String]) -> Void
        private let onEnd: (String, [String: String], String) -> Void
        var shouldStop: () -> Bool = { false }
        private var open: [(attributes: [String: String], text: String)] = []
        private var hasStopped = false

        init(onStart: @escaping (String, [String: String]) -> Void = { _, _ in }, onEnd: @escaping (String, [String: String], String) -> Void) {
            self.onStart = onStart
            self.onEnd = onEnd
        }

        func read(_ data: Data) throws {
            // Named in the file's own encoding, UTF-8 or either UTF-16, near
            // its start.
            let head = data.prefix(4096).filter { $0 != 0 }
            guard head.range(of: Data("<!DOCTYPE".utf8)) == nil else { throw unreadable }
            let parser = XMLParser(data: data)
            parser.shouldProcessNamespaces = true
            parser.shouldResolveExternalEntities = false
            parser.delegate = self
            guard parser.parse() || hasStopped else { throw unreadable }
        }

        func parser(_ parser: XMLParser, didStartElement element: String, namespaceURI: String?, qualifiedName: String?,
                    attributes: [String: String] = [:]) {
            open.append((attributes, ""))
            onStart(element, attributes)
        }

        func parser(_ parser: XMLParser, foundCharacters string: String) {
            if !open.isEmpty { open[open.count - 1].text += string }
        }

        func parser(_ parser: XMLParser, foundCDATA CDATABlock: Data) {
            if !open.isEmpty { open[open.count - 1].text += String(decoding: CDATABlock, as: UTF8.self) }
        }

        func parser(_ parser: XMLParser, didEndElement element: String, namespaceURI: String?, qualifiedName: String?) {
            guard let (attributes, text) = open.popLast() else { return }
            onEnd(element, attributes, text)
            if shouldStop() {
                hasStopped = true
                parser.abortParsing()
            }
        }

        func parser(_ parser: XMLParser, foundInternalEntityDeclarationWithName name: String, value: String?) { parser.abortParsing() }
        func parser(_ parser: XMLParser, foundExternalEntityDeclarationWithName name: String, publicID: String?, systemID: String?) {
            parser.abortParsing()
        }
    }
}
