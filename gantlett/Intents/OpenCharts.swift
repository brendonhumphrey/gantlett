import Foundation
import SwiftUI

/// The chart windows open right now, so App Intents can find the chart in
/// front and edit an open chart in its window (see docs/spec/app-intents.md). Each `ContentView` registers itself when it appears, says
/// when its window comes to the front, and leaves when it goes.
final class OpenCharts {
    static let shared = OpenCharts()

    /// One open window: its document, and how to change that document as
    /// one undoable step named for what changed it.
    struct Window {
        let id: UUID
        weak var document: GanttDocument?
        var apply: (ChartProject, String) -> Void
        /// Selects an item in the window, as Spotlight's result asks.
        var select: (UUID) -> Void = { _ in }
        var lastActive: Date

        var fileURL: URL? { document?.configuration?.fileURL }
    }

    private var windows: [UUID: Window] = [:]
    /// Items to select once the file they're on opens, by the file's path.
    var pendingSelections: [String: UUID] = [:]

    func register(id: UUID, document: GanttDocument, apply: @escaping (ChartProject, String) -> Void,
                  select: @escaping (UUID) -> Void = { _ in }) {
        windows[id] = Window(id: id, document: document, apply: apply, select: select,
                             lastActive: windows[id]?.lastActive ?? .now)
        if let url = document.configuration?.fileURL {
            RecentCharts.note(url)
            if let itemID = pendingSelections.removeValue(forKey: url.standardizedFileURL.path) { select(itemID) }
        }
    }

    /// The window has come to the front.
    func activate(id: UUID) {
        windows[id]?.lastActive = .now
        if let url = windows[id]?.fileURL { RecentCharts.note(url) }
    }

    func unregister(id: UUID) {
        windows[id] = nil
    }

    /// Every window whose document is still there, the one in front first.
    var ordered: [Window] {
        windows.values.filter { $0.document != nil }.sorted { $0.lastActive > $1.lastActive }
    }

    func window(withID id: UUID) -> Window? {
        windows[id].flatMap { $0.document == nil ? nil : $0 }
    }

    /// The open window showing the file at `url`, if any.
    func window(showing url: URL) -> Window? {
        ordered.first { $0.fileURL?.standardizedFileURL == url.standardizedFileURL }
    }
}

/// The chart files this machine has opened lately, newest first, so an
/// intent can name a chart that isn't open (on the Mac, where one can be
/// edited in its file). Kept by the app rather than read from the document
/// system's own list, which SwiftUI's document scenes don't keep.
///
/// Each file also keeps a security-scoped bookmark, made while its window
/// has it open, since a sandboxed app (the App Store's build) can otherwise
/// reach a file only while the person has it open. `accessing` opens that
/// scope around a read or write of a chart that isn't open.
enum RecentCharts {
    private static let key = "RecentChartFiles"
    private static let bookmarksKey = "RecentChartBookmarks"
    static let limit = 10

    static var urls: [URL] {
        (UserDefaults.standard.stringArray(forKey: key) ?? [])
            .map { URL(fileURLWithPath: $0) }
            .filter { url in accessing(url) { FileManager.default.fileExists(atPath: url.path) } }
    }

    static func note(_ url: URL) {
        var paths = UserDefaults.standard.stringArray(forKey: key) ?? []
        paths.removeAll { $0 == url.path }
        paths.insert(url.path, at: 0)
        paths = Array(paths.prefix(limit))
        UserDefaults.standard.set(paths, forKey: key)

        var bookmarks = storedBookmarks.filter { paths.contains($0.key) }
        #if os(macOS)
        if let bookmark = try? url.bookmarkData(options: .withSecurityScope, includingResourceValuesForKeys: nil, relativeTo: nil) {
            bookmarks[url.path] = bookmark
        }
        #endif
        UserDefaults.standard.set(bookmarks, forKey: bookmarksKey)
    }

    /// Runs `body` with access to a recent chart's file, when its bookmark
    /// grants any; an app outside the sandbox has access anyway.
    static func accessing<T>(_ url: URL, _ body: () throws -> T) rethrows -> T {
        #if os(macOS)
        var isStale = false
        if let bookmark = storedBookmarks[url.path],
           let scoped = try? URL(resolvingBookmarkData: bookmark, options: .withSecurityScope, relativeTo: nil,
                                 bookmarkDataIsStale: &isStale),
           scoped.startAccessingSecurityScopedResource() {
            defer { scoped.stopAccessingSecurityScopedResource() }
            return try body()
        }
        #endif
        return try body()
    }

    private static var storedBookmarks: [String: Data] {
        UserDefaults.standard.dictionary(forKey: bookmarksKey) as? [String: Data] ?? [:]
    }
}
