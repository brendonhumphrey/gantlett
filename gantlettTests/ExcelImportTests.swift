import Foundation
import Testing
@testable import gantlett

/// Reading Excel workbooks, from the ones in `samples/excel` that both platforms share.
@MainActor
struct ExcelImportTests {
    static func workbook(_ name: String) throws -> Data {
        try Data(contentsOf: TestSupport.repositoryRoot.appendingPathComponent("samples/excel/\(name).xlsx"))
    }

    /// A workbook of one sheet, for what no honest program writes.
    private static func workbook(sheet: String, strings: String = "", workbook: String? = nil) -> Data {
        let office = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
        func links(_ all: [(String, String)]) -> String {
            "<Relationships>" + all.enumerated().map { #"<Relationship Id="r\#($0.offset)" Type="\#(office)/\#($0.element.0)" Target="\#($0.element.1)"/>"# }.joined() + "</Relationships>"
        }
        let files = [
            ("_rels/.rels", links([("officeDocument", "xl/workbook.xml")])),
            ("xl/_rels/workbook.xml.rels", links([("worksheet", "sheet.xml"), ("sharedStrings", "strings.xml")])),
            ("xl/workbook.xml", workbook ?? #"<workbook xmlns:r="\#(office)"><sheets><sheet name="S" r:id="r0"/></sheets></workbook>"#),
            ("xl/strings.xml", "<sst>\(strings)</sst>"),
            ("xl/sheet.xml", sheet),
        ]
        return PPTXPackage.zip(files.map { ($0.0, Data($0.1.utf8)) })
    }

    private static func sheet(_ rows: String) -> String { "<worksheet><sheetData>\(rows)</sheetData></worksheet>" }
    private static func text(_ cells: String...) -> String {
        "<row>" + cells.map { #"<c t="inlineStr"><is><t>\#($0)</t></is></c>"# }.joined() + "</row>"
    }

    private func message(_ data: Data, unpackedLimit: Int = XLSXInterchange.unpackedLimit) -> String {
        do {
            _ = try XLSXInterchange.read(data, unpackedLimit: unpackedLimit)
            return "read"
        } catch {
            return error.localizedDescription
        }
    }

    /// The same plan however it was written: by the script, and by LibreOffice from that.
    @Test(arguments: ["plan", "plan-libreoffice"])
    func aWorkbookBecomesAPlan(_ name: String) throws {
        let project = try XLSXInterchange.read(Self.workbook(name))
        // Neither the hidden sheet before it nor the one with no table.
        #expect(project.sheet == "Plan")
        // The rest would only trip over a missing one.
        try #require(project.tasks.map(\.name) == ["Design", "Research", "Prototype", "Build", "Implement", "Write help", "Launch"])
        #expect(project.tasks.map(\.key) == ["1", "2", "3", "4", "5", "6", "7"])
        #expect(project.keyProblem == nil && project.leftOut == ["Total"])
        func task(_ name: String) -> InterchangeTask { project.tasks.first { $0.name == name }! }
        func span(_ name: String) -> [String] { [task(name).start, task(name).finish].map { Holiday(date: $0, name: "").dayString } }
        #expect(span("Research") == ["2026-01-05", "2026-01-09"]) // a formula's stored answer
        #expect(span("Prototype") == ["2026-01-12", "2026-01-16"]) // a format of the workbook's own
        #expect(span("Implement") == ["2026-01-19", "2026-02-01"]) // "2 weeks"
        #expect(span("Design") == ["2026-01-05", "2026-01-16"]) // from what it holds
        #expect(span("Launch") == ["2026-02-02", "2026-02-02"] && task("Launch").kind == .milestone) // typed, no duration
        #expect(task("Research").percentComplete == 100 && task("Prototype").percentComplete == 50)
        #expect(task("Prototype").resourceNames == ["Alice"]) // merged down
        #expect(task("Implement").resourceNames == ["Bob", "Carol"])
        #expect(task("Prototype").predecessors == [InterchangePredecessor(externalID: "2", type: .finishToStart)])
        #expect(task("Prototype").notes == "Two rounds")

        let chart = try ChartInterchange.decode(Self.workbook(name), format: .xlsx)
        #expect(chart.named("Design").kind == .summary && chart.named("Research").parentID == chart.named("Design").id)
        #expect(chart.named("Launch").parentID == nil && chart.dependencies.count == 4)
    }

    @Test func datesAreCountedFrom1904WhenTheWorkbookSaysSo() throws {
        let tasks = try XLSXInterchange.read(Self.workbook("plan-1904")).tasks
        #expect(tasks.map(\.start) == [TestSupport.day(2026, 1, 5)] && tasks.map(\.finish) == [TestSupport.day(2026, 1, 9)])
    }

    @Test func serialNumbersAreDays() {
        func day(_ serial: Double, _ is1904: Bool = false) -> String? { XLSXInterchange.day(serial, is1904: is1904) }
        #expect(day(1) == "1900-01-01" && day(59) == "1900-02-28" && day(61) == "1900-03-01")
        #expect(day(60) == nil && day(0) == nil && day(-1) == nil && day(1e12) == nil) // 29 February 1900 never was
        #expect(day(46027) == "2026-01-05" && day(46027.99) == "2026-01-05" && day(46026.9999999) == "2026-01-05")
        #expect(day(0, true) == "1904-01-01" && day(44565, true) == "2026-01-05")
        #expect(day(2958465) == "9999-12-31")
    }

    @Test func numberFormatsAreToldApart() {
        let styles: [(String, XLSXInterchange.NumberStyle)] = [
            ("General", .plain), ("0.00", .plain), ("#,##0\\ \"days\"", .plain), ("[Red]0;[Blue]0", .plain), ("_-* #,##0_-", .plain),
            ("0%", .percent), ("0.0%;[Red]-0.0%", .percent),
            ("yyyy-mm-dd", .date), ("[$-409]d\\-mmm;@", .date), ("mmm", .date), ("dd/mm/yyyy hh:mm", .date),
            ("h:mm", .time), ("[h]:mm:ss", .time), ("mm:ss", .time),
        ]
        for (code, style) in styles { #expect(XLSXInterchange.style(ofFormat: code) == style, "\(code)") }
    }

    @Test func cellsOfEveryKindAreRead() throws {
        let rows = Self.text("Task", "Start", "Finish", "% Complete", "Work", "Marker: Late")
            + #"<row><c t="str"><f>A()</f><v>One_x000D_</v></c><c><v>46027</v></c><c t="d"><v>2026-01-09T00:00:00</v></c><c t="b"><v>1</v></c><c><v>8</v></c><c t="b"><v>1</v></c></row>"#
            + #"<row r="9"><c r="B9"><v>46030</v></c><c r="A9" t="inlineStr"><is><t>Two</t></is></c><c r="C9" t="e"><v>#REF!</v></c><c r="F9" t="b"><v>0</v></c></row>"#
        let tasks = try XLSXInterchange.read(Self.workbook(sheet: Self.sheet(rows))).tasks
        #expect(tasks.count == 2 && tasks[0].name == "One" && tasks[1].name == "Two")
        #expect(tasks[0].finish == TestSupport.day(2026, 1, 9) && tasks[0].percentComplete == 100 && tasks[0].workHours == 8)
        #expect(tasks[0].markers.count == 1 && tasks[1].markers.isEmpty)
        #expect(tasks[1].start == TestSupport.day(2026, 1, 8) && tasks[1].finish == tasks[1].start) // an error is an empty cell
    }

    // MARK: Refused

    @Test func whatCannotBeReadSaysWhy() throws {
        #expect(message(try Self.workbook("formula-without-an-answer")).contains("The formula in cell E4 has no answer"))
        #expect(message(Data([0xD0, 0xCF, 0x11, 0xE0, 0xA1])).contains("password"))
        #expect(message(Data("ID,Name".utf8)).contains("couldn’t be read"))
        #expect(message(Self.workbook(sheet: Self.sheet(Self.text("Name", "Cost")))).contains("no sheet with a table"))
        #expect(message(Self.workbook(sheet: "<worksheet><sheetData>")).contains("couldn’t be read"))
    }

    @Test func aDamagedOrGreedyArchiveIsRefused() throws {
        let good = try Self.workbook("plan")
        for length in stride(from: 0, to: good.count, by: 97) { #expect(message(good.prefix(length)) != "read") }
        #expect(message(good, unpackedLimit: 3000).contains("too large"))
        // An archive that understates what it holds is stopped at what it said.
        var lying = PPTXPackage.zip([("a", Data(count: 5_000_000))])
        let directory = lying.range(of: Data([0x50, 0x4B, 0x01, 0x02]))!.lowerBound
        lying.replaceSubrange((directory + 24)..<(directory + 28), with: [10, 0, 0, 0])
        var reader = try ZipReader(lying, limit: 1000)
        #expect(throws: ZipReader.Problem.damaged) { _ = try reader.file("a") }
        // Too many rows.
        let rows = Self.text("Task", "Start") + String(repeating: Self.text("T", "2026-01-05"), count: XLSXInterchange.rowLimit + 1)
        #expect(message(Self.workbook(sheet: Self.sheet(rows))).contains("too large"))
    }

    /// Entities that expand without end, or that name a file, need a declaration no workbook has.
    @Test func aDocumentTypeIsRefused() {
        let bomb = #"<!DOCTYPE x [<!ENTITY a "aaaaaaaaaa"><!ENTITY b "&a;&a;&a;&a;">]>"#
        let outside = #"<!DOCTYPE x [<!ENTITY a SYSTEM "file:///etc/hosts">]>"#
        for declaration in [bomb, outside, String(repeating: " ", count: 5000) + bomb] {
            let rows = Self.sheet(Self.text("Task", "Start") + Self.text("&a;", "2026-01-05"))
            #expect(message(Self.workbook(sheet: #"<?xml version="1.0"?>"# + declaration + rows)).contains("couldn’t be read"))
        }
    }

    // MARK: What CSV gained with it

    @Test func columnsAreNamedByTheirExactNamesFirst() throws {
        let csv = "ID,Task Mode,Name,Total Cost,Start,Finish\n1,Auto,Alpha,9,2026-01-05,2026-01-09"
        let tasks = try CSVInterchange.read(Data(csv.utf8)).tasks
        #expect(tasks.map(\.name) == ["Alpha"] && tasks.map(\.finish) == [TestSupport.day(2026, 1, 9)])
    }

    @Test func predecessorsNameAnyID() throws {
        let csv = "ID,Name,Start,Finish,Predecessors\nA-1,One,2026-01-05,2026-01-05,\nA-12,Two,2026-01-06,2026-01-06,A-1\nB,Three,2026-01-07,2026-01-07,A-12SS+2d; A-1FF"
        let tasks = try CSVInterchange.read(Data(csv.utf8)).tasks
        #expect(tasks[1].predecessors == [InterchangePredecessor(externalID: "A-1", type: .finishToStart)])
        #expect(tasks[2].predecessors == [InterchangePredecessor(externalID: "A-12", type: .startToStart),
                                          InterchangePredecessor(externalID: "A-1", type: .finishToFinish)])
    }

    @Test func rowsNeedAnIDOfTheirOwnToBeKnownAgain() throws {
        func problem(_ csv: String) throws -> String? { try CSVInterchange.read(Data(csv.utf8)).keyProblem }
        #expect(try problem("Name,Start\nA,2026-01-05") == "It has no ID column.")
        #expect(try problem("ID,Name,Start\n1,A,2026-01-05\n,B,2026-01-05") == "“B” has no ID.")
        #expect(try problem("ID,Name,Start\n1,A,2026-01-05\n1,B,2026-01-05") == "“A” and “B” have the same ID, 1.")
        #expect(try problem("ID,Name,Start\n1,A,2026-01-05\n,Total,") == nil) // not imported, so not needed
        let tasks = try CSVInterchange.read(Data("ID,Unique ID,Name,Start\n1,70,A,2026-01-05".utf8)).tasks
        #expect(tasks.first?.key == "70" && tasks.first?.externalID == "1")
    }
}
