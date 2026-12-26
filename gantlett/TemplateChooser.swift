#if os(macOS)
import AppKit
import SwiftUI

// File ▸ New from Template… and Save as Template…. See docs/spec/templates.md.

/// A chart on its way from the chooser to the document window made for it:
/// the system makes the document itself, so that it has its place on disk
/// from the start, and says nothing about why.
@MainActor
enum TemplateStart {
    /// The chart, and the name to offer if it's saved as a template again.
    struct Chart {
        var project: ChartProject
        var templateName: String?
    }

    private static var pending: (chart: Chart, since: Date)?
    /// How long a document has to appear. One that never does mustn't leave
    /// its chart for a File ▸ New much later.
    static let patience: TimeInterval = 5

    /// Opens `chart` as a new, untitled document, by the same way as File ▸
    /// New. (SwiftUI's own `newDocument(contentType:)` does nothing when
    /// called from the chooser's window, as of macOS 27.3.)
    static func open(_ chart: Chart) {
        expect(chart)
        NSDocumentController.shared.newDocument(nil)
    }

    static func expect(_ chart: Chart, at now: Date = .now) { pending = (chart, now) }

    /// The chart a new document should start as, once.
    static func take(at now: Date = .now) -> Chart? {
        defer { pending = nil }
        guard let pending, now.timeIntervalSince(pending.since) < patience else { return nil }
        return pending.chart
    }
}

/// The templates as the chooser shows them, with their pictures.
@MainActor
@Observable
final class TemplateStore {
    private(set) var templates: [ChartTemplate] = []
    private(set) var hasLoaded = false
    private var pictures: [URL: (project: ChartProject, image: NSImage)] = [:]

    func reload() {
        templates = TemplateLibrary.builtIn() + TemplateLibrary.standard.templates()
        hasLoaded = true
    }

    /// Draws the pictures not yet drawn, one at a time, so a folder of large
    /// plans fills in rather than holding up the window.
    func drawPictures() async {
        for template in templates where pictures[template.url]?.project != template.project {
            await Task.yield()
            guard !Task.isCancelled else { return }
            let document = ChartPreview.thumbnailDocument(for: template.project)
            guard let image = NSImage(data: Data(document.markup.utf8)) else { continue }
            pictures[template.url] = (template.project, image)
        }
    }

    func picture(of template: ChartTemplate) -> NSImage? { pictures[template.url]?.image }
}

/// The template chooser: Keynote's theme chooser, with the week the chart
/// starts in. A window of its own, since it's wanted most when no chart is open.
struct TemplateChooserView: View {
    static let windowID = "templates"

    @Environment(\.dismissWindow) private var dismissWindow
    @Environment(\.controlActiveState) private var controlActiveState
    @State private var store = TemplateStore()
    @State private var chosen: URL?
    @State private var week = Date.now
    @State private var renaming: ChartTemplate?
    @State private var nameDraft = ""
    @State private var deleting: ChartTemplate?
    @State private var libraryError: String?

    private var builtIn: [ChartTemplate] { store.templates.filter(\.isBuiltIn) }
    private var own: [ChartTemplate] { store.templates.filter { !$0.isBuiltIn } }
    private var selection: ChartTemplate? { store.templates.first { $0.url == chosen } }

    var body: some View {
        VStack(spacing: 0) {
            ScrollView {
                VStack(alignment: .leading, spacing: 20) {
                    section("Gantlett", builtIn)
                    if own.isEmpty {
                        VStack(alignment: .leading, spacing: 6) {
                            Text("My Templates").font(.headline)
                            Text("Choose File ▸ Save as Template… to keep a chart here.")
                                .foregroundStyle(.secondary)
                        }
                    } else {
                        section("My Templates", own)
                    }
                }
                .padding(20)
                .frame(maxWidth: .infinity, alignment: .leading)
            }
            Divider()
            HStack {
                DatePicker("Starts in the week of", selection: $week, displayedComponents: .date)
                    .fixedSize()
                Spacer()
                Button("Cancel", role: .cancel) { close() }
                    .keyboardShortcut(.cancelAction)
                Button("Choose") { if let selection { start(selection) } }
                    .keyboardShortcut(.defaultAction)
                    .disabled(selection == nil)
            }
            .padding(16)
        }
        .frame(minWidth: 560, idealWidth: 760, minHeight: 380, idealHeight: 660)
        .onAppear { week = .now }
        // Files can come and go in the folder while the window is behind.
        .onChange(of: controlActiveState, initial: true) {
            if controlActiveState == .key || !store.hasLoaded { reload() }
        }
        .task(id: store.templates) { await store.drawPictures() }
        .alert("Rename Template", isPresented: Binding(get: { renaming != nil }, set: { if !$0 { renaming = nil } }),
               presenting: renaming) { template in
            TextField("Name", text: $nameDraft)
            Button("Cancel", role: .cancel) {}
            Button("Rename") { perform { try TemplateLibrary.standard.rename(template.name, to: nameDraft) } }
        }
        .alert("Delete “\(deleting?.name ?? "")”?", isPresented: Binding(get: { deleting != nil }, set: { if !$0 { deleting = nil } }),
               presenting: deleting) { template in
            Button("Cancel", role: .cancel) {}
            Button("Delete", role: .destructive) { perform { try TemplateLibrary.standard.remove(template.name) } }
        } message: { _ in
            Text("Charts made from it aren't affected. This can't be undone.")
        }
        .alert("Couldn't Complete That", isPresented: Binding(get: { libraryError != nil }, set: { if !$0 { libraryError = nil } })) {
            Button("OK") {}
        } message: {
            Text(libraryError ?? "")
        }
    }

    private func section(_ title: String, _ templates: [ChartTemplate]) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(title).font(.headline)
            LazyVGrid(columns: [GridItem(.adaptive(minimum: 210, maximum: 280), spacing: 16)], alignment: .leading, spacing: 16) {
                ForEach(templates) { tile($0) }
            }
        }
    }

    private func tile(_ template: ChartTemplate) -> some View {
        let isChosen = template.url == chosen
        return Button {
            chosen = template.url
            // The second click of a double-click.
            if NSApp.currentEvent?.type == .leftMouseUp, NSApp.currentEvent?.clickCount == 2 { start(template) }
        } label: {
            VStack(spacing: 6) {
                ZStack {
                    Color(nsColor: .textBackgroundColor)
                    if let picture = store.picture(of: template) {
                        Image(nsImage: picture).resizable().scaledToFit()
                    }
                }
                .frame(height: 130)
                .clipShape(RoundedRectangle(cornerRadius: 6))
                .overlay {
                    RoundedRectangle(cornerRadius: 6)
                        .strokeBorder(isChosen ? Color.accentColor : Color.primary.opacity(0.15), lineWidth: isChosen ? 3 : 1)
                }
                Text(template.name).lineLimit(1)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(isChosen ? .isSelected : [])
        .contextMenu {
            if !template.isBuiltIn {
                Button("Rename…") {
                    nameDraft = template.name
                    renaming = template
                }
                Button("Show in Finder") { NSWorkspace.shared.activateFileViewerSelecting([template.url]) }
                Divider()
                Button("Delete…", role: .destructive) { deleting = template }
            }
        }
    }

    private func start(_ template: ChartTemplate) {
        close()
        TemplateStart.open(.init(project: template.project.newChart(inWeekOf: week),
                                 templateName: template.isBuiltIn ? nil : template.name))
    }

    private func close() { dismissWindow(id: Self.windowID) }

    private func perform(_ change: () throws -> Void) {
        do { try change() } catch { libraryError = error.localizedDescription }
        reload()
    }

    private func reload() {
        store.reload()
        if selection == nil { chosen = store.templates.first?.url }
    }
}

/// File ▸ New from Template….
struct NewFromTemplateCommand: View {
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        Button("New from Template…") { openWindow(id: TemplateChooserView.windowID) }
            .keyboardShortcut("n", modifiers: [.command, .shift])
    }
}

private struct SaveAsTemplateKey: FocusedValueKey {
    typealias Value = () -> Void
}

extension FocusedValues {
    var saveAsTemplate: (() -> Void)? {
        get { self[SaveAsTemplateKey.self] }
        set { self[SaveAsTemplateKey.self] = newValue }
    }
}

/// File ▸ Save as Template….
struct SaveAsTemplateCommand: View {
    @FocusedValue(\.saveAsTemplate) private var saveAsTemplate

    var body: some View {
        Button("Save as Template…") { saveAsTemplate?() }
            .disabled(saveAsTemplate == nil)
    }
}

/// The questions Save as Template… asks of a document window.
struct SaveAsTemplate: ViewModifier {
    let document: GanttDocument
    @State private var isNaming = false
    @State private var name = ""
    /// A name in use, waiting on "Replace “X”?".
    @State private var replacing: String?
    @State private var failure: String?

    func body(content: Content) -> some View {
        content
            .focusedSceneValue(\.saveAsTemplate, begin)
            .alert("Save as Template", isPresented: $isNaming) {
                TextField("Name", text: $name)
                Button("Cancel", role: .cancel) {}
                Button("Save") {
                    if let existing = TemplateLibrary.standard.existingName(for: name) { replacing = existing } else { save() }
                }
            } message: {
                Text("Keeps this document, with all its tabs, to start new charts from. Progress, the baseline, leave, and links to GitLab are left out.")
            }
            .alert("Replace “\(replacing ?? "")”?", isPresented: Binding(get: { replacing != nil }, set: { if !$0 { replacing = nil } })) {
                Button("Cancel", role: .cancel) {}
                Button("Replace") { save() }
            } message: {
                Text("A template with this name already exists. Charts already made from it aren't affected.")
            }
            .alert("Couldn't Save the Template", isPresented: Binding(get: { failure != nil }, set: { if !$0 { failure = nil } })) {
                Button("OK") {}
            } message: {
                Text(failure ?? "")
            }
    }

    /// Offers the file's name, or that of the template the chart began as,
    /// which is how one is edited.
    private func begin() {
        name = document.templateName ?? document.configuration?.fileURL?.deletingPathExtension().lastPathComponent ?? ""
        isNaming = true
    }

    private func save() {
        do {
            document.templateName = try TemplateLibrary.standard.save(document.project, as: name)
        } catch {
            failure = error.localizedDescription
        }
    }
}
#endif
