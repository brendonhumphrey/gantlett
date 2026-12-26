import Foundation
import Testing
@testable import gantlett_mcp

/// A scratch folder per test, removed afterwards.
private final class Scratch {
    let url: URL
    init() throws {
        url = FileManager.default.temporaryDirectory.appendingPathComponent("gantlett-mcp-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
    }
    deinit { try? FileManager.default.removeItem(at: url) }
    func path(_ name: String) -> String { url.appendingPathComponent(name).path }
}

private let sampleURL = URL(fileURLWithPath: #filePath)
    .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
    .appendingPathComponent("samples/Autonomous Vehicle Retrofit.gantt")

private func object(_ outcome: ToolOutcome, sourceLocation: SourceLocation = #_sourceLocation) throws -> [String: Any] {
    #expect(!outcome.isError, "\(outcome.text)", sourceLocation: sourceLocation)
    return try #require(try JSONSerialization.jsonObject(with: Data(outcome.text.utf8)) as? [String: Any])
}

private func items(_ read: [String: Any]) -> [[String: Any]] {
    (read["chart_state"] as? [String: Any])?["items"] as? [[String: Any]] ?? []
}

/// An empty saved-themes library for the whole run, so a machine's own
/// saved themes never reach the snapshots these tests read.
private let isolatedThemes: Void = {
    let folder = FileManager.default.temporaryDirectory.appendingPathComponent("gantlett-mcp-themes-\(UUID().uuidString)")
    setenv("GANTLETT_THEMES_DIR", folder.path, 1)
}()

@Suite struct ChartToolsTests {
    init() { isolatedThemes }

    @Test func createReadEditRoundTrip() throws {
        let scratch = try Scratch()
        let path = scratch.path("Plan.gantt")
        let created = try object(ChartTools.call("create_chart", arguments: ["path": path, "tab_name": "Launch"]))
        let revision = try #require(created["revision"] as? String)
        #expect(items(created).isEmpty)

        let edit = try object(ChartTools.call("edit_chart", arguments: [
            "path": path, "revision": revision, "summary": "Design then build",
            "operations": [
                ["op": "addItem", "key": "design", "kind": "task", "name": "Design", "durationWeeks": 3],
                ["op": "addItem", "key": "build", "kind": "task", "name": "Build", "durationWeeks": 6],
                ["op": "addDependency", "from": "design", "to": "build"],
            ],
        ]))
        #expect(edit["applied"] as? Int == 3)
        #expect(edit["written"] as? Bool == true)
        #expect((edit["changes"] as? [String])?.count == 3)
        #expect(edit["revision"] as? String != revision)

        let read = try object(ChartTools.call("read_chart", arguments: ["path": path]))
        #expect(read["revision"] as? String == edit["revision"] as? String)
        let byName = Dictionary(uniqueKeysWithValues: items(read).map { ($0["name"] as! String, $0) })
        // The dependency pushed Build to Design's finish, as a drag would.
        #expect(byName["Design"]?["durationDays"] as? Double == 21)
        #expect(byName["Build"]?["startDay"] as? Double == (byName["Design"]?["startDay"] as? Double ?? 0) + 21)
        let tabs = (read["chart_state"] as? [String: Any])?["tabs"] as? [[String: Any]]
        #expect(tabs?.first?["name"] as? String == "Launch")

        // The file is an ordinary chart the app opens.
        let project = try ChartFileFormat.decode(Data(contentsOf: URL(fileURLWithPath: path)))
        #expect(project.activeChart.items.count == 2)
        #expect(project.activeChart.dependencies.count == 1)
    }

    @Test func aStaleRevisionChangesNothing() throws {
        let scratch = try Scratch()
        let path = scratch.path("Plan.gantt")
        let created = try object(ChartTools.call("create_chart", arguments: ["path": path]))
        let before = try Data(contentsOf: URL(fileURLWithPath: path))
        let outcome = ChartTools.call("edit_chart", arguments: [
            "path": path, "revision": "0000000000000000",
            "operations": [["op": "addItem", "kind": "task", "name": "Late"]],
        ])
        #expect(outcome.isError)
        #expect(outcome.text.contains("has changed since"))
        #expect(try Data(contentsOf: URL(fileURLWithPath: path)) == before)
        #expect(created["revision"] as? String != "0000000000000000")
    }

    @Test func deletingManyItemsWaitsForConfirmation() throws {
        let scratch = try Scratch()
        let path = scratch.path("Sample.gantt")
        try FileManager.default.copyItem(at: sampleURL, to: URL(fileURLWithPath: path))
        let read = try object(ChartTools.call("read_chart", arguments: ["path": path]))
        let revision = try #require(read["revision"] as? String)
        let deletions: [[String: Any]] = (1...6).map { ["op": "deleteItem", "ref": "#\($0)"] }

        let refused = ChartTools.call("edit_chart", arguments: ["path": path, "revision": revision, "operations": deletions])
        #expect(refused.isError)
        #expect(refused.text.contains("confirm_destructive"))
        #expect(try object(ChartTools.call("read_chart", arguments: ["path": path]))["revision"] as? String == revision)

        let confirmed = try object(ChartTools.call("edit_chart", arguments: [
            "path": path, "revision": revision, "operations": deletions, "confirm_destructive": true,
        ]))
        #expect(confirmed["written"] as? Bool == true)
        #expect(confirmed["note"] != nil)
        #expect(items(try object(ChartTools.call("read_chart", arguments: ["path": path]))).count == items(read).count - 6)
    }

    @Test func problemsAreReportedAndTheRestLands() throws {
        let scratch = try Scratch()
        let path = scratch.path("Plan.gantt")
        let revision = try #require(try object(ChartTools.call("create_chart", arguments: ["path": path]))["revision"] as? String)
        let edit = try object(ChartTools.call("edit_chart", arguments: [
            "path": path, "revision": revision,
            "operations": [
                ["op": "addItem", "kind": "task", "name": "Real"],
                ["op": "updateItem", "ref": "#99", "name": "Ghost"],
                ["op": "notAnOperation"],
            ],
        ]))
        #expect(edit["applied"] as? Int == 1)
        #expect(edit["skipped"] as? Int == 2)
        let problems = edit["problems"] as? [String] ?? []
        #expect(problems.contains { $0.contains("couldn't be read") })
        #expect(problems.contains { $0.contains("#99") })
    }

    @Test func tabsAreNamedByHandleOrName() throws {
        let scratch = try Scratch()
        let path = scratch.path("Sample.gantt")
        try FileManager.default.copyItem(at: sampleURL, to: URL(fileURLWithPath: path))
        let project = try ChartFileFormat.decode(Data(contentsOf: URL(fileURLWithPath: path)))
        #expect(project.sheets.count >= 2)
        let second = project.sheets[1]
        #expect(try ChartTools.resolveTab("$2", in: project) == second.id)
        #expect(try ChartTools.resolveTab(second.name.uppercased(), in: project) == second.id)
        #expect(try ChartTools.resolveTab(nil, in: project) == project.activeSheetID)
        #expect(throws: ToolError.self) { try ChartTools.resolveTab("No Such Tab", in: project) }
    }

    @Test func pathsMustBeAbsolute() {
        #expect(ChartTools.call("read_chart", arguments: ["path": "Plan.gantt"]).text.contains("relative path"))
        #expect(ChartTools.call("create_chart", arguments: ["path": "/tmp/Plan.txt"]).text.contains(".gantt extension"))
        #expect(ChartTools.call("read_chart", arguments: [:]).isError)
    }

    @Test func exportsBothFormats() throws {
        let csv = ChartTools.call("export_chart", arguments: ["path": sampleURL.path, "format": "csv"])
        #expect(!csv.isError)
        #expect(csv.text.hasPrefix("ID,"))
        let xml = ChartTools.call("export_chart", arguments: ["path": sampleURL.path, "format": "MSPDI"])
        #expect(xml.text.contains("<Project"))
        #expect(ChartTools.call("export_chart", arguments: ["path": sampleURL.path, "format": "pdf"]).isError)

        // The today line is drawn at this moment, time of day included, so two
        // drawings of a plan under way can differ. This one is long finished.
        let scratch = try Scratch()
        var past = try ChartFileFormat.decode(Data(contentsOf: sampleURL))
        let length = past.activeChart.projectDurationDays
        past.activeChart.projectStart = try #require(Calendar.current.date(from: DateComponents(year: 2001, month: 1, day: 1)))
        past.activeChart.projectEnd = past.activeChart.date(forDay: length)
        let pastPath = scratch.path("past.gantt")
        try ChartFileFormat.encode(past).write(to: URL(fileURLWithPath: pastPath))
        past = try ChartFileFormat.decode(Data(contentsOf: URL(fileURLWithPath: pastPath)))
        // A picture, as the app's Copy Chart draws it.
        let svg = ChartTools.call("export_chart", arguments: ["path": pastPath, "format": "svg"])
        #expect(!svg.isError)
        #expect(!svg.text.contains("stroke-dasharray=\"2,3\""), "there's a today line")
        #expect(svg.text == ChartPicture.svgDocument(for: past.activeChart).markup)

        // A slide isn't text, so it has to have somewhere to go.
        #expect(ChartTools.call("export_chart", arguments: ["path": sampleURL.path, "format": "pptx"]).text.contains("output_path"))
        let slide = scratch.path("plan.pptx")
        #expect(!ChartTools.call("export_chart", arguments: ["path": pastPath, "format": "pptx", "output_path": slide]).isError)
        #expect(try Data(contentsOf: URL(fileURLWithPath: slide)) == PPTXChartRenderer.package(for: past.activeChart).data)
        let out = scratch.path("plan.csv")
        #expect(!ChartTools.call("export_chart", arguments: ["path": sampleURL.path, "format": "csv", "output_path": out]).isError)
        #expect(FileManager.default.fileExists(atPath: out))
        #expect(ChartTools.call("export_chart", arguments: ["path": sampleURL.path, "format": "csv", "output_path": out]).isError)
    }
}

@Suite struct MCPServerTests {
    init() { isolatedThemes }

    private func reply(_ server: MCPServer, _ message: [String: Any]) throws -> [String: Any]? {
        let line = String(decoding: try JSONSerialization.data(withJSONObject: message), as: UTF8.self)
        return try server.handle(line: line).map { try JSONSerialization.jsonObject(with: Data($0.utf8)) as! [String: Any] }
    }

    @Test func handshakeNegotiatesTheVersion() throws {
        let server = MCPServer()
        let known = try #require(try reply(server, ["jsonrpc": "2.0", "id": 1, "method": "initialize",
                                                    "params": ["protocolVersion": "2025-06-18", "capabilities": [:]]]))
        let result = try #require(known["result"] as? [String: Any])
        #expect(result["protocolVersion"] as? String == "2025-06-18")
        #expect((result["capabilities"] as? [String: Any])?["tools"] != nil)
        #expect((result["instructions"] as? String)?.contains("read_chart") == true)

        let unknown = try reply(server, ["jsonrpc": "2.0", "id": 2, "method": "initialize", "params": ["protocolVersion": "1999-01-01"]])
        #expect((unknown?["result"] as? [String: Any])?["protocolVersion"] as? String == MCPServer.supportedProtocolVersions[0])
        #expect(try reply(server, ["jsonrpc": "2.0", "method": "notifications/initialized"]) == nil)
    }

    @Test func listsAndCallsTools() throws {
        let server = MCPServer()
        let list = try #require(try reply(server, ["jsonrpc": "2.0", "id": "a", "method": "tools/list"]))
        let tools = try #require((list["result"] as? [String: Any])?["tools"] as? [[String: Any]])
        #expect(Set(tools.compactMap { $0["name"] as? String }) == ChartTools.names)
        let edit = try #require(tools.first { $0["name"] as? String == "edit_chart" })
        #expect((edit["description"] as? String)?.contains("Relationship types") == true)
        let properties = (edit["inputSchema"] as? [String: Any])?["properties"] as? [String: Any]
        #expect(((properties?["operations"] as? [String: Any])?["items"]) != nil)
        // Every schema is valid JSON as sent.
        #expect(JSONSerialization.isValidJSONObject(["tools": tools]))

        let call = try #require(try reply(server, ["jsonrpc": "2.0", "id": 3, "method": "tools/call",
                                                   "params": ["name": "read_chart", "arguments": ["path": sampleURL.path]]]))
        let result = try #require(call["result"] as? [String: Any])
        #expect(result["isError"] as? Bool == false)
        #expect(call["id"] as? Int == 3)

        let bad = try reply(server, ["jsonrpc": "2.0", "id": 4, "method": "tools/call", "params": ["name": "delete_everything"]])
        #expect((bad?["error"] as? [String: Any])?["code"] as? Int == -32602)
        let missing = try reply(server, ["jsonrpc": "2.0", "id": 5, "method": "resources/list"])
        #expect((missing?["error"] as? [String: Any])?["code"] as? Int == -32601)
        #expect(server.handle(line: "not json")?.contains("-32700") == true)
    }
}
