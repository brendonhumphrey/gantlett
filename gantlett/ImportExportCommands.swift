import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif
import UniformTypeIdentifiers

/// The focused document window's import/export entry points, exposed to
/// the app-level File menu through `FocusedValues` — the same bridge
/// `PrintMenuCommand` and `ResourceLevelingMenuCommands` use, since
/// `.commands` in `MyApp` sits outside any one window's view hierarchy
/// and so can't otherwise reach that window's chart.
nonisolated struct ChartInterchangeActions {
    var importChart: (() -> Void)?
    /// Reads the file the tab in front came from again, and what it's
    /// called; nil when it came from none that can be.
    var updateChart: (() -> Void)?
    var updateName: String?
    var exportChart: ((ChartInterchangeFormat) -> Void)?
    var exportPicture: ((ChartPictureFormat) -> Void)?
}

private struct ChartInterchangeKey: FocusedValueKey {
    typealias Value = ChartInterchangeActions
}

extension FocusedValues {
    var chartInterchange: ChartInterchangeActions? {
        get { self[ChartInterchangeKey.self] }
        set { self[ChartInterchangeKey.self] = newValue }
    }
}

/// The File menu's Import… command and Export submenu. Export is a
/// submenu rather than one command with a format popup inside the save
/// panel, because the two formats aren't interchangeable renderings of
/// the same thing — CSV is a task table for a spreadsheet and MSPDI is
/// a full plan for another scheduler — so naming both in the menu says
/// what each is for before the panel opens.
struct ImportExportMenuCommands: View {
    @FocusedValue(\.chartInterchange) private var actions

    var body: some View {
        Group {
            Button("Import…") { actions?.importChart?() }
                .keyboardShortcut("i", modifiers: [.command, .shift])
                .disabled(actions?.importChart == nil)
            #if os(macOS)
            Button(actions?.updateName.map { "Update from “\($0)”" } ?? "Update from File") { actions?.updateChart?() }
                .disabled(actions?.updateChart == nil)
            #endif
            // The schedule formats, then, after a separator, the chart as
            // a picture (see `ChartPicture`).
            Menu("Export") {
                ForEach(ChartInterchangeFormat.exported) { format in
                    Button(format.menuTitle) { actions?.exportChart?(format) }
                }
                Divider()
                ForEach(ChartPictureFormat.allCases) { format in
                    Button(format.menuTitle) { actions?.exportPicture?(format) }
                }
                .disabled(actions?.exportPicture == nil)
            }
            .disabled(actions?.exportChart == nil)
        }
    }
}

/// Running the open/save panels, and the file I/O either side of them.
/// Kept apart from `ChartInterchange`, which stays pure data → data, so
/// the formats can be exercised (and a round trip checked) without a
/// panel in the way.
@MainActor
enum ChartInterchangePanels {
    /// What was chosen to import: a schedule file already read, or a
    /// picture still to be read (see `PictureRecognizer`), which takes a
    /// moment and so is the caller's to await.
    enum ImportSource {
        case chart(ImportedPlan, URL)
        case picture(URL)
    }

    /// The pictures Import… takes beside the schedule formats.
    static let pictureTypes: [UTType] = [.png, .jpeg, .heic, .tiff]

    /// Asks for a file and returns what it holds, or `nil` if the user
    /// cancelled. Throws whatever the reader threw, for the caller to
    /// surface — a malformed file is something the user needs told
    /// about, not something to swallow.
    ///
    /// `sheet` gives the workbook's sheet to read, by the file's name, and
    /// `looking` is the name of a file that isn't where it was.
    static func chooseImport(sheet: (_ fileName: String) -> String? = { _ in nil }, looking: String? = nil) throws -> ImportSource? {
        #if os(macOS)
        let panel = NSOpenPanel()
        panel.allowedContentTypes = ChartInterchangeFormat.importedTypes + pictureTypes
        panel.allowsMultipleSelection = false
        panel.canChooseDirectories = false
        panel.message = looking.map { "Where is “\($0)”? Choose it to update this chart from it." } ?? "Choose an Excel workbook, a CSV task list, a Microsoft Project (MSPDI) XML file, or a picture of a plan."
        panel.prompt = "Import"
        guard panel.runModal() == .OK, let url = panel.url else { return nil }
        if let type = UTType(filenameExtension: url.pathExtension), type.conforms(to: .image) {
            return .picture(url)
        }
        guard let format = ChartInterchangeFormat.inferred(from: url) else {
            throw ChartInterchangeError.unrecognizedFormat(url.lastPathComponent)
        }
        return .chart(try ChartInterchange.plan(from: try Data(contentsOf: url), format: format, sheet: sheet(url.lastPathComponent)), url)
        #else
        // iPad spike: no modal open panel exists here. The real version
        // is SwiftUI's `.fileImporter`, which both platforms share.
        return nil
        #endif
    }

    /// Asks where to put an export and writes it there. A no-op if the
    /// user cancels.
    static func chooseAndWrite(_ chart: ChartModel, as format: ChartInterchangeFormat) throws {
        #if os(macOS)
        let panel = NSSavePanel()
        panel.allowedContentTypes = [format.contentType]
        panel.nameFieldStringValue = "\(suggestedName()).\(format.fileExtension)"
        panel.message = "Export this chart's schedule as \(format.displayName)."
        panel.prompt = "Export"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        try ChartInterchange.encode(chart, format: format).write(to: url, options: .atomic)
        #endif
    }

    /// Asks where to save the chart's picture in `format`, and, when
    /// something is selected, whether to save all of it or only the
    /// selection (All by default, as printing offers). Returns the file
    /// and the chosen items (`nil` for all), or `nil` if cancelled.
    static func choosePictureDestination(_ format: ChartPictureFormat, hasSelection: Bool) -> (url: URL, selectionOnly: Bool)? {
        #if os(macOS)
        let panel = NSSavePanel()
        panel.allowedContentTypes = [format.contentType]
        panel.nameFieldStringValue = "\(suggestedName()).\(format.fileExtension)"
        panel.message = format == .pptx
            ? "Export this chart as a PowerPoint slide, made of shapes that can be edited there."
            : "Export a picture of this chart as \(format.displayName)."
        panel.prompt = "Export"
        var scope: NSPopUpButton?
        if hasSelection {
            let popUp = NSPopUpButton(frame: .zero, pullsDown: false)
            popUp.addItems(withTitles: ["All", "Selection"])
            let label = NSTextField(labelWithString: "Export:")
            let stack = NSStackView(views: [label, popUp])
            stack.edgeInsets = NSEdgeInsets(top: 8, left: 12, bottom: 8, right: 12)
            panel.accessoryView = stack
            scope = popUp
        }
        guard panel.runModal() == .OK, let url = panel.url else { return nil }
        return (url, scope?.indexOfSelectedItem == 1)
        #else
        return nil
        #endif
    }

    /// The document's own file name, so an export lands beside the
    /// chart it came from under a matching name. Read off the key
    /// window's `representedURL` — which AppKit sets for every
    /// document window, `DocumentGroup`'s included — rather than
    /// threading a `URLDocumentConfiguration` down from the scene,
    /// since a default file name is the only thing it's wanted for.
    #if os(macOS)
    private static func suggestedName() -> String {
        guard let url = NSApp.keyWindow?.representedURL else { return "Gantlett Chart" }
        return url.deletingPathExtension().lastPathComponent
    }
    #endif
}
