import CryptoKit
import Foundation

/// What a tool call produced: text for the client, and whether it failed.
/// A failure is still a result, not a protocol error, so the model sees why.
struct ToolOutcome: Equatable {
    var text: String
    var isError = false

    static func failure(_ message: String) -> ToolOutcome { ToolOutcome(text: message, isError: true) }
}

/// A tool call that can't go ahead, and why, in words for the model.
struct ToolError: Error {
    var message: String
    init(_ message: String) { self.message = message }
}

/// gantlett-mcp's tools. Each reads the file fresh and, if it changes
/// anything, writes it back whole, so the server keeps no state between
/// calls. Edits go through the same pipeline as the in-app assistant's:
/// `ChartOperationApplier` over handle tables built as the snapshot's were,
/// then `ChartProject.settlingChangedSheets(since:)`, then the file format's
/// own encoder, so a chart edited here is indistinguishable from one edited
/// in the app.
enum ChartTools {
    /// Snapshot budget for `read_chart`. Larger than the in-app assistant's
    /// (`ChartSnapshotEncoder.maxEncodedLength`): the snapshot is read once
    /// per task rather than resent every turn, and a client reading a large
    /// plan is better served by all of it.
    static let snapshotBudget = 150_000

    static let names: Set<String> = ["create_chart", "read_chart", "edit_chart", "export_chart"]

    static func call(_ name: String, arguments: [String: Any]) -> ToolOutcome {
        do {
            switch name {
            case "create_chart": return try createChart(arguments)
            case "read_chart": return try readChart(arguments)
            case "edit_chart": return try editChart(arguments)
            case "export_chart": return try exportChart(arguments)
            default: return .failure("Unknown tool: \(name)")
            }
        } catch let error as ToolError {
            return .failure(error.message)
        } catch {
            return .failure(error.localizedDescription)
        }
    }

    // MARK: - Tools

    private static func createChart(_ arguments: [String: Any]) throws -> ToolOutcome {
        let url = try fileURL(arguments["path"], requireExtension: "gantt")
        guard !FileManager.default.fileExists(atPath: url.path) else {
            throw ToolError("\(url.path) already exists. Read it with read_chart, or choose another path.")
        }
        var project = ChartProject()
        if let name = (arguments["tab_name"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !name.isEmpty {
            _ = project.renameSheet(id: project.activeSheetID, to: name)
        }
        let revision = try write(project, to: url)
        return snapshotOutcome(project, sheetID: project.activeSheetID, url: url, revision: revision,
                               extra: ["created": true])
    }

    private static func readChart(_ arguments: [String: Any]) throws -> ToolOutcome {
        let chart = try load(arguments["path"])
        let sheetID = try resolveTab(arguments["tab"], in: chart.project)
        return snapshotOutcome(chart.project, sheetID: sheetID, url: chart.url, revision: chart.revision)
    }

    private static func editChart(_ arguments: [String: Any]) throws -> ToolOutcome {
        let chart = try load(arguments["path"])
        guard let revision = arguments["revision"] as? String, !revision.isEmpty else {
            throw ToolError("edit_chart needs the revision read_chart returned, so the edit can't land on a chart that has changed since.")
        }
        guard revision == chart.revision else {
            throw ToolError("Not applied: \(chart.url.lastPathComponent) has changed since revision \(revision) was read (it's now \(chart.revision)), so its handles may no longer mean the same items. Read it again and redo the edit against what's there now.")
        }
        guard let rawOperations = arguments["operations"] as? [Any] else {
            throw ToolError("edit_chart needs an operations array.")
        }
        let project = chart.project
        let sheetID = try resolveTab(arguments["tab"], in: project)
        let batch = try decodeBatch(rawOperations)

        // Handles exactly as the snapshot handed them out: by item and
        // resource order on each tab.
        var handles: [UUID: ChartHandleTable] = [:]
        for sheet in project.sheets { handles[sheet.id] = ChartHandleTable(chart: sheet.chart) }
        guard let front = project.sheet(withID: sheetID)?.chart else { throw ToolError("That tab no longer exists.") }
        let changes = ChartOperationDescriber.describe(batch.operations, in: front, handles: handles[sheetID]!)

        // The machine's saved themes, as the app sees them, so setTheme can name one.
        let (applied, report) = ChartOperationApplier.apply(batch.operations, to: project, sheetID: sheetID, handles: handles,
                                                            savedThemes: ThemeLibrary.standard.themes())
        var problems = report.problems
        if batch.unreadable > 0 {
            problems.insert("\(batch.unreadable) operation(s) couldn't be read (an unknown op, or a field of the wrong type) and were skipped", at: 0)
        }

        if report.isDestructive(itemCount: front.items.count) && arguments["confirm_destructive"] as? Bool != true {
            let what = report.replacesChart
                ? "replace the whole chart with the imported plan, decorations included"
                : "delete \(report.destructiveCount) of the chart's \(front.items.count) items"
            return .failure("Not applied: this batch would \(what). Tell the person what it removes and ask them; if they agree, send the same batch again with confirm_destructive: true. Nothing was written.")
        }

        var updated = applied.settlingChangedSheets(since: project)
        // As in the app: the file reopens on the tab it was left on,
        // whichever tabs the batch reached or added.
        updated.activeSheetID = project.activeSheetID
        var result: [String: Any] = [
            "applied": report.applied,
            "skipped": report.skipped + batch.unreadable,
            "changes": changes,
            "problems": problems,
        ]
        if let summary = arguments["summary"] as? String, !summary.isEmpty { result["summary"] = summary }
        if updated == project {
            result["written"] = false
            result["revision"] = chart.revision
            return ToolOutcome(text: json(result), isError: report.applied == 0 && !problems.isEmpty)
        }
        result["written"] = true
        result["revision"] = try write(updated, to: chart.url)
        if report.destructiveCount > 0 || report.replacesChart {
            result["note"] = "Items were removed, so #n handles have shifted. Read the chart again before another edit that uses them."
        }
        return ToolOutcome(text: json(result))
    }

    private static func exportChart(_ arguments: [String: Any]) throws -> ToolOutcome {
        let chart = try load(arguments["path"])
        let sheetID = try resolveTab(arguments["tab"], in: chart.project)
        let tabChart = chart.project.sheet(withID: sheetID)!.chart
        let raw = (arguments["format"] as? String)?.lowercased()
        let data: Data
        let displayName: String
        if let raw, let format = ChartInterchangeFormat(rawValue: raw) {
            data = try ChartInterchange.encode(tabChart, format: format)
            displayName = format.displayName
        } else if raw == ChartPictureFormat.svg.rawValue {
            // The chart as a picture, exactly as the app's Copy Chart and
            // File ▸ Export draw it. PDF and PNG need the app, whose
            // conversions run through WebKit.
            data = Data(ChartPicture.svgDocument(for: tabChart).markup.utf8)
            displayName = ChartPictureFormat.svg.displayName
        } else if raw == ChartPictureFormat.pptx.rawValue {
            guard arguments["output_path"] != nil else {
                throw ToolError("A pptx isn't text, so it can't be returned here. Give an output_path to write it to.")
            }
            data = PPTXChartRenderer.package(for: tabChart).data
            displayName = ChartPictureFormat.pptx.displayName
        } else {
            throw ToolError("format must be \"csv\" (a task table for a spreadsheet), \"mspdi\" (Microsoft Project XML), \"svg\" (a picture of the chart), or \"pptx\" (a PowerPoint slide of it).")
        }
        guard let output = arguments["output_path"] else {
            return ToolOutcome(text: String(decoding: data, as: UTF8.self))
        }
        let url = try fileURL(output, requireExtension: nil)
        guard !FileManager.default.fileExists(atPath: url.path) else {
            throw ToolError("\(url.path) already exists; exporting won't overwrite a file. Choose another output_path.")
        }
        try data.write(to: url, options: .atomic)
        return ToolOutcome(text: "Wrote \(displayName) (\(data.count) bytes) to \(url.path).")
    }

    // MARK: - Files

    struct LoadedChart {
        var url: URL
        var project: ChartProject
        var revision: String
    }

    static func load(_ rawPath: Any?) throws -> LoadedChart {
        let url = try fileURL(rawPath, requireExtension: nil)
        let data: Data
        do {
            data = try Data(contentsOf: url)
        } catch {
            throw ToolError("Couldn't read \(url.path): \(error.localizedDescription)")
        }
        do {
            return LoadedChart(url: url, project: try ChartFileFormat.decode(data), revision: revision(of: data))
        } catch {
            throw ToolError("\(url.path) isn't a chart this version of Gantlett can read: \(error.localizedDescription)")
        }
    }

    /// Writes as the app saves, atomically, and returns the new revision.
    @discardableResult
    static func write(_ project: ChartProject, to url: URL) throws -> String {
        let data = try ChartFileFormat.encode(project)
        do {
            try data.write(to: url, options: .atomic)
        } catch {
            throw ToolError("Couldn't write \(url.path): \(error.localizedDescription)")
        }
        return revision(of: data)
    }

    /// Identifies a file's exact contents, so an edit can tell whether the
    /// chart it was planned against is still the one on disk.
    static func revision(of data: Data) -> String {
        SHA256.hash(data: data).prefix(8).map { String(format: "%02x", $0) }.joined()
    }

    /// An absolute path (a leading `~` is expanded). Relative paths are
    /// refused: a desktop client starts the server in `/`, so one would
    /// never mean what the person meant.
    static func fileURL(_ raw: Any?, requireExtension ext: String?) throws -> URL {
        guard let raw = raw as? String, !raw.trimmingCharacters(in: .whitespaces).isEmpty else {
            throw ToolError("A path is needed: the absolute path of a .gantt file.")
        }
        let path = (raw as NSString).expandingTildeInPath
        guard path.hasPrefix("/") else {
            throw ToolError("\(raw) is a relative path. Give the absolute path (or one starting with ~).")
        }
        let url = URL(fileURLWithPath: path).standardizedFileURL
        if let ext, url.pathExtension.lowercased() != ext {
            throw ToolError("\(url.lastPathComponent) needs the .\(ext) extension, which is what Gantlett opens.")
        }
        return url
    }

    // MARK: - Tabs, batches, output

    /// `nil` or empty is the tab the file was saved on; otherwise a `$n`
    /// handle from the snapshot's `tabs`, or a tab's name.
    static func resolveTab(_ raw: Any?, in project: ChartProject) throws -> UUID {
        guard let ref = (raw as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !ref.isEmpty else {
            return project.activeSheetID
        }
        if ref.hasPrefix("$"), let n = Int(ref.dropFirst()), project.sheets.indices.contains(n - 1) {
            return project.sheets[n - 1].id
        }
        if let exact = project.sheets.first(where: { $0.name == ref }) { return exact.id }
        let folded = project.sheets.filter { $0.name.caseInsensitiveCompare(ref) == .orderedSame }
        if folded.count == 1 { return folded[0].id }
        let names = project.sheets.enumerated().map { "$\($0.offset + 1) \"\($0.element.name)\"" }.joined(separator: ", ")
        throw ToolError("No tab \"\(ref)\". The tabs are \(names).")
    }

    struct DecodedBatch {
        var operations: [ChartOperation]
        /// Entries dropped by `OperationBatch`'s lenient decoding.
        var unreadable: Int
    }

    static func decodeBatch(_ raw: [Any]) throws -> DecodedBatch {
        guard JSONSerialization.isValidJSONObject(["operations": raw]),
              let data = try? JSONSerialization.data(withJSONObject: ["operations": raw]),
              let batch = try? JSONDecoder().decode(OperationBatch.self, from: data)
        else {
            throw ToolError("operations must be an array of operation objects, as the schema describes.")
        }
        return DecodedBatch(operations: batch.operations, unreadable: raw.count - batch.operations.count)
    }

    private static func snapshotOutcome(_ project: ChartProject, sheetID: UUID, url: URL, revision: String,
                                        extra: [String: Any] = [:]) -> ToolOutcome {
        let snapshot = ChartSnapshotEncoder.encode(project, sheetID: sheetID, maxLength: snapshotBudget, includeOtherTabs: true,
                                                   savedThemes: ThemeLibrary.standard.themes().map(\.name))
        let index = project.sheets.firstIndex { $0.id == sheetID } ?? 0
        var result: [String: Any] = [
            "path": url.path,
            "revision": revision,
            "tab": "$\(index + 1)",
            "complete": snapshot.isComplete,
            "chart_state": (try? JSONSerialization.jsonObject(with: Data(snapshot.json.utf8))) ?? snapshot.json,
        ]
        result.merge(extra) { $1 }
        return ToolOutcome(text: json(result))
    }

    static func json(_ object: [String: Any]) -> String {
        let data = (try? JSONSerialization.data(withJSONObject: object, options: [.sortedKeys, .withoutEscapingSlashes])) ?? Data("{}".utf8)
        return String(decoding: data, as: UTF8.self)
    }
}
