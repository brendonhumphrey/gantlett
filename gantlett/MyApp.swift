import SwiftUI

@main
struct MyApp: App {

    var body: some Scene {
        #if os(iOS)
        // The document launcher iPadOS shows before any chart is open,
        // dressed in the app's own field and mark (see Branding.swift).
        DocumentGroupLaunchScene("Gantlett") {
            NewDocumentButton("New Chart")
        } background: {
            GantlettBrandBackground()
        } overlayAccessoryView: { _ in
            // Pinned into the empty top-right corner by alignment: the
            // title sits top-left, and the browser sheet rises from below.
            GantlettMark()
                .frame(width: 230, height: 144)
                .padding(.top, 70)
                .padding(.trailing, 70)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topTrailing)
        }
        // Dark, so the system draws the title in white over the indigo
        // field (it ignores styling on the title itself), and the browser
        // sheet takes a dark material that sits well on it.
        .environment(\.colorScheme, .dark)
        #endif

        DocumentGroup { document in
            ContentView(document: document)
        } makeDocument: { configuration, context in
            let document = GanttDocument(configuration: configuration)
            #if os(macOS)
            // A chart from the template chooser. A file being opened isn't it.
            if configuration.fileURL == nil, let start = TemplateStart.take() {
                document.project = start.project
                document.templateName = start.templateName
            }
            #endif
            return document
        }
        .commands {
            #if os(macOS)
            CommandGroup(replacing: .appInfo) {
                Button("About Gantlett") { AboutBox.show() }
            }
            CommandGroup(after: .newItem) {
                NewFromTemplateCommand()
            }
            #endif
            CommandGroup(after: .sidebar) {
                ChartViewMenuCommands()
            }
            CommandMenu("Insert") {
                InsertMenuCommands()
            }
            CommandMenu("Arrange") {
                ArrangeMenuCommands()
            }
            CommandGroup(after: .saveItem) {
                #if os(macOS)
                SaveAsTemplateCommand()
                #endif
                PrintMenuCommand()
            }
            CommandGroup(after: .importExport) {
                ImportExportMenuCommands()
                #if os(macOS)
                GitLabMenuCommands()
                #endif
            }
            CommandGroup(after: .pasteboard) {
                FindMenuCommands()
                CopyChartMenuCommand()
                StyleMenuCommands()
                Divider()
                ResourceLevelingMenuCommands()
                Divider()
                BaselineMenuCommands()
            }
        }

        #if os(macOS)
        // The launch card (see `SplashView`): a plain, floating window
        // presented once at launch, kept out of the Window menu and out of
        // state restoration so it never comes back on its own.
        Window("Welcome to Gantlett", id: SplashView.windowID) {
            SplashView()
        }
        .windowStyle(.plain)
        .windowResizability(.contentSize)
        .windowLevel(.floating)
        .defaultLaunchBehavior(.presented)
        .restorationBehavior(.disabled)
        .defaultWindowPlacement { _, _ in WindowPlacement(.center) }
        .commandsRemoved()

        Window("Choose a Template", id: TemplateChooserView.windowID) {
            TemplateChooserView()
        }
        .defaultLaunchBehavior(.suppressed)
        .restorationBehavior(.disabled)
        .defaultSize(width: 760, height: 660)
        .defaultWindowPlacement { _, _ in WindowPlacement(.center) }
        .commandsRemoved()

        Settings {
            AISettingsView()
        }
        #endif
    }
}
