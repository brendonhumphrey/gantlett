import Foundation
import Testing
@testable import gantlett

/// A window follows its file: what an outside change calls for, and the watcher that notices one.
@MainActor
struct DocumentFileTests {
    private func project(_ names: [String]) -> ChartProject {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = names.enumerated().map { GanttItem(kind: .task, name: $0.element, row: $0.offset, startDay: 0, durationDays: 5) }
        return ChartProject(chart: chart)
    }

    /// A document as it is just after opening `opened`.
    private func document(opened: ChartProject) async throws -> GanttDocument {
        let document = GanttDocument()
        try await document.apply(snapshot: opened, previous: nil)
        return document
    }

    private func edited(_ project: ChartProject, adding name: String) -> ChartProject {
        var copy = project
        copy.activeChart.items.append(GanttItem(kind: .task, name: name, row: 9, startDay: 0, durationDays: 1))
        return copy
    }

    @Test func aWindowsOwnSaveIsIgnored() async throws {
        let opened = project(["Design"])
        let document = try await document(opened: opened)
        #expect(document.externalChange(to: opened) == .none)

        document.project = edited(opened, adding: "Build")
        _ = try await document.snapshot(contentType: .gantlettChart) // saving it
        #expect(document.externalChange(to: document.project) == .none)
    }

    @Test func aWindowWithNothingUnsavedReloads() async throws {
        let opened = project(["Design"])
        let document = try await document(opened: opened)
        let fromServer = edited(opened, adding: "Build")
        #expect(document.externalChange(to: fromServer) == .reload)

        let shown = document.adoptDiskVersion(fromServer, modified: nil)
        #expect(shown == fromServer)
        // Once shown, the same file is the window's own again.
        document.project = shown
        #expect(document.externalChange(to: fromServer) == .none)
    }

    @Test func unsavedEditsAndAChangedFileConflict() async throws {
        let opened = project(["Design"])
        let document = try await document(opened: opened)
        document.project = edited(opened, adding: "Mine")
        let fromServer = edited(opened, adding: "Theirs")
        #expect(document.externalChange(to: fromServer) == .conflict)

        // Keeping mine records the file as seen: the next save replaces it without asking again.
        document.markCurrent(with: fromServer, modified: nil)
        #expect(document.externalChange(to: fromServer) == .none)
    }

    @Test func switchingTabsIsntAnUnsavedEdit() async throws {
        var opened = project(["Design"])
        let first = opened.activeSheetID
        let second = opened.addSheet()
        opened.activeSheetID = first
        let document = try await document(opened: opened)
        document.project.activeSheetID = second

        let fromServer = edited(opened, adding: "Build")
        #expect(document.externalChange(to: fromServer) == .reload)
        // The reload keeps the tab the person is looking at.
        #expect(document.adoptDiskVersion(fromServer, modified: nil).activeSheetID == second)
    }

    @Test func theWatcherFollowsAFileThroughSafeSaves() async throws {
        let url = try TestSupport.temporaryDirectory().appendingPathComponent("Plan.gantt")
        try Data("one".utf8).write(to: url)
        var changes = FileChangeMonitor.changes(of: url).makeAsyncIterator()

        // Written as the app and gantlett-mcp save: a new file renamed over the old one.
        // The second replace is only seen if the watcher followed the first.
        for contents in ["two", "three"] {
            try await Task.sleep(for: .milliseconds(300))
            try Data(contents.utf8).write(to: url, options: .atomic)
            let noticed = try await withThrowingTaskGroup(of: Bool.self) { group in
                group.addTask { @MainActor in await changes.next() != nil }
                // The watcher reports on the main queue, which the rest of a
                // full parallel run (all main-actor suites) can hold for half
                // a minute at a time; a change is still reported, only later.
                // So the 20 seconds are counted there too, in turns that wait
                // as the watcher does. One that works answers in a quarter of
                // a second, and only one that's broken waits this out.
                group.addTask { @MainActor in
                    for _ in 0..<80 { try await Task.sleep(for: .milliseconds(250)) }
                    return false
                }
                let first = try await group.next() ?? false
                group.cancelAll()
                return first
            }
            #expect(noticed, "no change reported after writing \(contents)")
        }
    }

    /// What a push records is in every state undo and redo go back to, without a step of its own.
    @Test func undoKeepsWhatAPushRecorded() {
        let document = GanttDocument()
        let undoManager = UndoManager()
        undoManager.groupsByEvent = false
        func rename(_ name: String) {
            var project = document.project
            project.renameSheet(id: project.activeSheetID, to: name)
            undoManager.beginUndoGrouping()
            ContentView.setProject(project, on: document, undoManager: undoManager)
            undoManager.endUndoGrouping()
        }
        rename("One")
        rename("Two")
        document.amend { $0.connections.append(Connection(kind: GitLab.kind)) }
        undoManager.undo()
        #expect(document.project.sheets[0].name == "One" && document.project.connections.count == 1)
        undoManager.redo()
        #expect(document.project.sheets[0].name == "Two" && document.project.connections.count == 1)
        document.amend { $0.connections = [] }
        undoManager.undo()
        undoManager.undo()
        #expect(document.project.connections.isEmpty)
    }
}
