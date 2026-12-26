import Foundation

/// Why an intent couldn't do what it was asked, in words for the person.
struct ChartIntentError: LocalizedError, Equatable {
    var message: String
    init(_ message: String) { self.message = message }
    var errorDescription: String? { message }
}

/// A chart an intent can act on: a document open in a window, or (on the
/// Mac) a chart file that isn't. Its `id` is the file's path when it has
/// one, so a chart is the same entity whether or not it's open, and the
/// window's own id when it has never been saved.
struct ChartReference: Hashable, Sendable {
    var id: String
    var name: String

    static func file(_ url: URL) -> String { "file:" + url.standardizedFileURL.path }
    static func window(_ id: UUID) -> String { "window:" + id.uuidString }
}

/// What the App Intents do, apart from the intents themselves, so it can be
/// tested without the system running them. Edits go through the same
/// pipeline as the assistant's replies and gantlett-mcp's edits: the
/// applier over fresh handle tables, then settling, then either the open
/// window (one undoable step) or the file.
enum ChartIntentService {
    // MARK: - Finding charts

    /// Open windows first, the one in front first, then recent files that
    /// aren't open (on the Mac, where a closed chart can be edited).
    static func charts() -> [ChartReference] {
        var seen = Set<String>()
        var result: [ChartReference] = []
        for window in OpenCharts.shared.ordered {
            let reference = reference(for: window)
            if seen.insert(reference.id).inserted { result.append(reference) }
        }
        #if os(macOS)
        for url in RecentCharts.urls {
            let reference = ChartReference(id: ChartReference.file(url), name: displayName(of: url))
            if seen.insert(reference.id).inserted { result.append(reference) }
        }
        #endif
        return result
    }

    /// The chart in front, or failing any window, the chart opened last.
    static func defaultChart() -> ChartReference? { charts().first }

    static func reference(for window: OpenCharts.Window) -> ChartReference {
        if let url = window.fileURL {
            return ChartReference(id: ChartReference.file(url), name: displayName(of: url))
        }
        return ChartReference(id: ChartReference.window(window.id), name: "Untitled")
    }

    static func displayName(of url: URL) -> String {
        url.deletingPathExtension().lastPathComponent
    }

    /// Where a chart lives now: its open window if it has one, else its file.
    enum Location {
        case window(OpenCharts.Window)
        case file(URL)
    }

    static func locate(_ id: String) throws -> Location {
        if id.hasPrefix("window:"), let uuid = UUID(uuidString: String(id.dropFirst("window:".count))) {
            guard let window = OpenCharts.shared.window(withID: uuid) else {
                throw ChartIntentError("That chart's window has been closed.")
            }
            return .window(window)
        }
        guard id.hasPrefix("file:") else { throw ChartIntentError("That isn't a Gantlett chart.") }
        let url = URL(fileURLWithPath: String(id.dropFirst("file:".count)))
        if let window = OpenCharts.shared.window(showing: url) { return .window(window) }
        #if os(macOS)
        guard RecentCharts.accessing(url, { FileManager.default.fileExists(atPath: url.path) }) else {
            throw ChartIntentError("“\(displayName(of: url))” is no longer where it was.")
        }
        return .file(url)
        #else
        throw ChartIntentError("Open “\(displayName(of: url))” in Gantlett first.")
        #endif
    }

    static func resolve(_ reference: ChartReference?) throws -> ChartReference {
        if let reference { return reference }
        guard let chart = defaultChart() else {
            throw ChartIntentError("There's no Gantlett chart open. Open one, or choose a chart.")
        }
        return chart
    }

    // MARK: - Reading

    static func project(of id: String) throws -> ChartProject {
        switch try locate(id) {
        case .window(let window):
            guard let document = window.document else { throw ChartIntentError("That chart's window has been closed.") }
            return document.project
        case .file(let url):
            do {
                return try RecentCharts.accessing(url) { try ChartFileFormat.decode(Data(contentsOf: url)) }
            } catch {
                throw ChartIntentError("“\(displayName(of: url))” couldn't be read: \(error.localizedDescription)")
            }
        }
    }

    /// The chart on the tab in front.
    static func chart(of id: String) throws -> ChartModel {
        try project(of: id).activeChart
    }

    // MARK: - Editing

    /// Applies `operations` to the chart's tab in front as one step named
    /// `actionName`, and returns the tab as it now is and what the applier
    /// reported. Nothing is changed when every operation was refused, which
    /// is an error unless `nothingIsFine` (levelling a chart that needs none).
    @discardableResult
    static func edit(_ id: String, operations: [ChartOperation], actionName: String,
                     nothingIsFine: Bool = false) throws -> (chart: ChartModel, report: ApplyReport) {
        let location = try locate(id)
        let project = try project(of: id)
        var handles: [UUID: ChartHandleTable] = [:]
        for sheet in project.sheets { handles[sheet.id] = ChartHandleTable(chart: sheet.chart) }
        let (applied, report) = ChartOperationApplier.apply(operations, to: project, sheetID: project.activeSheetID,
                                                            handles: handles, savedThemes: ThemeLibrary.standard.themes())
        guard report.applied > 0 else {
            if nothingIsFine { return (project.activeChart, report) }
            throw ChartIntentError(report.problems.first ?? "Nothing was changed.")
        }
        var updated = applied.settlingChangedSheets(since: project)
        updated.activeSheetID = project.activeSheetID
        if updated != project {
            switch location {
            case .window(let window):
                window.apply(updated, actionName)
            case .file(let url):
                do {
                    let data = try ChartFileFormat.encode(updated)
                    try RecentCharts.accessing(url) {
                        do {
                            try data.write(to: url, options: .atomic)
                        } catch {
                            // A sandboxed app's access to a file doesn't reach
                            // the folder an atomic save writes its temporary
                            // copy into, so it writes the file in place.
                            try data.write(to: url)
                        }
                    }
                } catch {
                    throw ChartIntentError("“\(displayName(of: url))” couldn't be saved: \(error.localizedDescription)")
                }
            }
        }
        return (updated.activeChart, report)
    }

    // MARK: - Questions

    /// Items finishing later than their baseline, latest first, with how many
    /// days late; nil when the chart has no baseline at all.
    static func slipping(in chart: ChartModel) -> [(item: GanttItem, days: Double)]? {
        let baselined = chart.items.filter { chart.baselineDays(for: $0) != nil }
        guard !baselined.isEmpty else { return nil }
        return baselined.compactMap { item in
            guard let variance = chart.baselineVariance(for: item), variance.isLate else { return nil }
            return (item, variance.finish)
        }
        .sorted { $0.days != $1.days ? $0.days > $1.days : $0.item.name < $1.item.name }
    }

    static func slippingSentence(in chart: ChartModel) -> String {
        guard let late = slipping(in: chart) else {
            return "This chart has no baseline yet, so nothing can be late against one. Set a baseline first."
        }
        guard !late.isEmpty else { return "Nothing is slipping: everything finishes on or before its baseline." }
        let parts = late.prefix(8).map { "\($0.item.name) is \(BaselineVariance.describe($0.days))" }
        let more = late.count > 8 ? "; and \(late.count - 8) more" : ""
        return parts.joined(separator: "; ") + more + "."
    }

    /// The chart inspector's plan summary, as a sentence.
    static func summarySentence(of chart: ChartModel, named name: String) -> String {
        let summary = PlanSummary(chart: chart)
        func count(_ n: Int, _ one: String, _ many: String) -> String { "\(n) \(n == 1 ? one : many)" }
        var sentences = ["“\(name)” has " + [count(summary.tasks, "task", "tasks"),
                                              count(summary.milestones, "milestone", "milestones"),
                                              count(summary.summaries, "summary", "summaries")].joined(separator: ", ") + "."]
        if let span = summary.spanText(in: chart) {
            sentences.append("It runs \(span), \(count(summary.calendarDays, "calendar day", "calendar days")) "
                             + "(\(count(summary.workingDays, "working day", "working days"))).")
        }
        if summary.resources > 0 {
            sentences.append("\(count(summary.resources, "resource", "resources")) adding up to "
                             + "\(PlanSummary.format(summary.people)) \(summary.people == 1 ? "person" : "people") "
                             + "are allocated \(PlanSummary.format(summary.hours)) hours of work, "
                             + "\(PlanSummary.format(summary.fullTimeEquivalents)) full-time on average.")
        }
        if summary.unstaffedHours > 0 {
            sentences.append("\(PlanSummary.format(summary.unstaffedHours)) more hours are in tasks nobody is allocated to yet.")
        }
        return sentences.joined(separator: " ")
    }

    /// The chart's tab in front as a schedule file.
    static func export(_ chart: ChartModel, format: ChartInterchangeFormat) throws -> Data {
        do {
            return try ChartInterchange.encode(chart, format: format)
        } catch {
            throw ChartIntentError(error.localizedDescription)
        }
    }

    // MARK: - Operations

    /// A date as the operations write one.
    static func dayString(_ date: Date) -> String {
        let parts = Calendar.current.dateComponents([.year, .month, .day], from: date)
        return String(format: "%04d-%02d-%02d", parts.year ?? 2000, parts.month ?? 1, parts.day ?? 1)
    }
}
