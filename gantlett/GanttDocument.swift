import SwiftUI
import UniformTypeIdentifiers

extension UTType {
    static let gantlettChart = UTType(exportedAs: "com.gantlett.chart")
}

/// The document object for a Gantt chart, persisted as JSON.
@Observable
final class GanttDocument: Document {
    static let readableContentTypes: [UTType] = [.gantlettChart]

    /// Every tab in the document. Saved and loaded as a whole.
    var project = ChartProject()

    /// What has been changed without an undo step, for the states kept for
    /// undo to catch up with as they're put back.
    @ObservationIgnored private(set) var amendments = HistoryAmendments()

    /// Changes the document and every state in its undo history.
    func amend(_ change: @escaping (inout ChartProject) -> Void) {
        amendments.append(change)
        change(&project)
    }

    /// The chart on the tab in front, which is what the canvas, inspector,
    /// assistant, export, and printing all work on — a pass-through to
    /// `project.activeChart`, so none of them need to know tabs exist.
    var chart: ChartModel {
        get { project.activeChart }
        set { project.activeChart = newValue }
    }

    /// Where the document system keeps this document: its file, and when
    /// that file was last written as far as the system knows.
    @ObservationIgnored let configuration: URLDocumentConfiguration?

    /// The tabs as the file on disk last held them, from this window's own
    /// read or save. Against it, an outside change to the file can be told
    /// from this window's own saves, and a window with unsaved edits from
    /// one without. The tab in front isn't compared: switching tabs isn't
    /// an edit anyone would want to protect.
    @ObservationIgnored private(set) var savedSheets: [ChartSheet]?

    /// The person's own template this chart began as, or was last saved as,
    /// which Save as Template… offers again. For this window only.
    @ObservationIgnored var templateName: String?

    init(configuration: URLDocumentConfiguration? = nil) {
        self.configuration = configuration
    }

    /// What a change to this document's file, made outside this window,
    /// calls for.
    enum ExternalChange: Equatable {
        /// Nothing: it's this window's own save, or the file already says
        /// what the window does.
        case none
        /// The window has no unsaved edits, so it can simply show the file.
        case reload
        /// The window has unsaved edits and the file has changed too, so
        /// the person has to choose.
        case conflict
    }

    func externalChange(to disk: ChartProject) -> ExternalChange {
        if disk.sheets == savedSheets || disk.sheets == project.sheets { return .none }
        return project.sheets == savedSheets ? .reload : .conflict
    }

    /// Takes the file's version: records it as what's on disk, and returns
    /// it as the project to show, on the tab already in front if it still
    /// exists (the file's own choice of tab is whoever wrote it last).
    func adoptDiskVersion(_ disk: ChartProject, modified: Date?) -> ChartProject {
        markCurrent(with: disk, modified: modified)
        var shown = disk
        if disk.sheet(withID: project.activeSheetID) != nil { shown.activeSheetID = project.activeSheetID }
        return shown
    }

    /// Records `disk` as what the file holds without showing it, so the
    /// window's own version replaces it at the next save, and the document
    /// system doesn't then refuse that save as overwriting a newer file.
    func markCurrent(with disk: ChartProject, modified: Date?) {
        savedSheets = disk.sheets
        if let modified { configuration?.lastContentModificationDate = modified }
    }

    // The reader and writer are nonisolated, and so is the file format they
    // call, so reading and writing a chart doesn't need the main thread.
    nonisolated func reader(configuration: sending ReadConfiguration) -> sending FileWrapperDocumentReader<ChartProject> {
        FileWrapperDocumentReader(configuration) { fileWrapper in
            guard let data = fileWrapper.regularFileContents else {
                throw CocoaError(.fileReadCorruptFile)
            }
            return try ChartFileFormat.decode(data)
        }
    }

    @MainActor
    func apply(snapshot: sending ChartProject, previous: sending ChartProject?) async throws {
        savedSheets = snapshot.sheets
        project = snapshot
    }

    nonisolated func writer(configuration: sending WriteConfiguration) -> sending FileWrapperDocumentWriter<ChartProject> {
        FileWrapperDocumentWriter(configuration) { snapshot, _ in
            FileWrapper(regularFileWithContents: try ChartFileFormat.encode(snapshot))
        }
    }

    @MainActor
    func snapshot(contentType: UTType) async throws -> sending ChartProject {
        savedSheets = project.sheets
        return project
    }
}
