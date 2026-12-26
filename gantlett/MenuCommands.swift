import SwiftUI

// The Arrange and View menus. Both follow the Linux port's menus item for
// item, in the Mac's own idiom (Show/Hide titles, ⌘ for Ctrl). Each window
// publishes what it can do as a focused value; a nil action greys its
// command out.

/// What Arrange's commands can do with the frontmost window's selection.
struct ArrangeActions {
    var group: (() -> Void)?
    var ungroup: (() -> Void)?
    var removeFromSummary: (() -> Void)?
    var bringToFront: (() -> Void)?
    var sendToBack: (() -> Void)?
    var distributeHorizontally: (() -> Void)?
    var distributeVertically: (() -> Void)?
    var sortRowsByStart: (() -> Void)?
    var removeEmptyRows: (() -> Void)?
    /// Locks the selection, or unlocks it when all of it is locked.
    var toggleLock: (() -> Void)?
    var lockTitle = "Lock"
    var indent: (() -> Void)?
    var outdent: (() -> Void)?
    /// Collapses the selected summaries, or those round the selection, or
    /// expands them when all of them are collapsed.
    var toggleCollapse: (() -> Void)?
    var collapseTitle = "Collapse"
    var collapseAll: (() -> Void)?
    var expandAll: (() -> Void)?
    /// How many outline levels the chart has, the one it's seen at, and
    /// what shows another.
    var outlineLevels = 1
    var outlineLevel: Int?
    var showOutlineLevel: ((Int) -> Void)?
}

/// The frontmost window's view settings, for the View menu.
struct ChartViewActions {
    var zoomIn: () -> Void
    var zoomOut: () -> Void
    var actualSize: () -> Void
    /// Nil on an empty chart.
    var zoomToFit: (() -> Void)?
    /// Nil when today isn't on the page.
    var goToToday: (() -> Void)?
    var tallerRows: () -> Void
    var shorterRows: () -> Void
    var showsTitleBlock: Bool
    var toggleTitleBlock: () -> Void
    var showsLabelColumn: Bool
    var toggleLabelColumn: () -> Void
    var showsWeekends: Bool
    var toggleWeekends: () -> Void
    var slideFrame: SlideFrame
    var setSlideFrame: (SlideFrame) -> Void
    var showsTimeline: Bool
    var toggleTimeline: () -> Void
    var showsCriticalPath: Bool
    var toggleCriticalPath: () -> Void
    var showsBaseline: Bool
    var toggleBaseline: () -> Void
    var showsResourceGraph: Bool
    var toggleResourceGraph: () -> Void
    /// Whether the filter's strip is open, as it is whenever a filter is on.
    var showsFilter: Bool
    var toggleFilter: () -> Void
    var showsMarkers: Bool
    var toggleMarkers: () -> Void
    var showsAnchorLines: Bool
    var toggleAnchorLines: () -> Void
    var inspectorShown: Bool
    var toggleInspector: () -> Void
    var paletteShown: Bool
    var togglePalette: () -> Void
}

private struct ArrangeActionsKey: FocusedValueKey { typealias Value = ArrangeActions }
/// Adds an object of a kind without a drag (Insert, and a palette
/// double-click), placed by `ChartModel.insertionPoint`.
struct InsertAction {
    var insert: (PrimitiveKind) -> Void
    var insertSwimlane: () -> Void
    /// Nil when the chart has lanes already, or no phases to make them from.
    var swimlanesFromPhases: (() -> Void)?
}
private struct InsertActionKey: FocusedValueKey { typealias Value = InsertAction }
/// A palette double-click, handed to the canvas to add (a fresh id each
/// time, so adding the same kind twice is two requests).
struct InsertRequest: Equatable {
    /// Nil for a swimlane, which isn't an object.
    var kind: PrimitiveKind?
    var id = UUID()
}
/// Edit ▸ Find in the frontmost window. The steps are nil with nothing to
/// look for.
struct FindActions {
    var find: () -> Void
    var next: (() -> Void)?
    var previous: (() -> Void)?
}
private struct FindActionsKey: FocusedValueKey { typealias Value = FindActions }
private struct ChartViewActionsKey: FocusedValueKey { typealias Value = ChartViewActions }

extension FocusedValues {
    var arrangeActions: ArrangeActions? {
        get { self[ArrangeActionsKey.self] }
        set { self[ArrangeActionsKey.self] = newValue }
    }

    var chartViewActions: ChartViewActions? {
        get { self[ChartViewActionsKey.self] }
        set { self[ChartViewActionsKey.self] = newValue }
    }

    var findActions: FindActions? {
        get { self[FindActionsKey.self] }
        set { self[FindActionsKey.self] = newValue }
    }

    var insertAction: InsertAction? {
        get { self[InsertActionKey.self] }
        set { self[InsertActionKey.self] = newValue }
    }
}

/// Insert: the palette's kinds in its order, each added as a palette
/// double-click adds it (v0.68), so there's a way in without a drag.
struct InsertMenuCommands: View {
    @FocusedValue(\.insertAction) private var action

    var body: some View {
        ForEach(PaletteView.kinds, id: \.self) { kind in
            Button(kind == .summary ? "Summary" : kind.displayName) { action?.insert(kind) }
                .disabled(action == nil)
        }
        Divider()
        Button("Swimlane") { action?.insertSwimlane() }
            .disabled(action == nil)
        Button("Swimlanes from Phases") { action?.swimlanesFromPhases?() }
            .disabled(action?.swimlanesFromPhases == nil)
    }
}

struct FindMenuCommands: View {
    @FocusedValue(\.findActions) private var actions

    var body: some View {
        Menu("Find") {
            Button("Find…") { actions?.find() }
                .keyboardShortcut("f", modifiers: .command)
                .disabled(actions == nil)
            Button("Find Next") { actions?.next?() }
                .keyboardShortcut("g", modifiers: .command)
                .disabled(actions?.next == nil)
            Button("Find Previous") { actions?.previous?() }
                .keyboardShortcut("g", modifiers: [.command, .shift])
                .disabled(actions?.previous == nil)
        }
    }
}

struct ArrangeMenuCommands: View {
    @FocusedValue(\.arrangeActions) private var actions

    var body: some View {
        item("Group as Summary Task", actions?.group)
            .keyboardShortcut("g", modifiers: [.command, .option])
        item("Ungroup", actions?.ungroup)
            .keyboardShortcut("g", modifiers: [.command, .option, .shift])
        item("Remove from Summary Task", actions?.removeFromSummary)
        Divider()
        // Tab and Shift+Tab, with the canvas in use (see `GanttCanvasView`).
        item("Indent", actions?.indent)
        item("Outdent", actions?.outdent)
        Divider()
        item(actions?.collapseTitle ?? "Collapse", actions?.toggleCollapse)
            .keyboardShortcut("e", modifiers: .command)
        item("Collapse All", actions?.collapseAll)
        item("Expand All", actions?.expandAll)
        outlineLevelMenu
        Divider()
        item("Bring to Front", actions?.bringToFront)
            .keyboardShortcut("]", modifiers: [.command, .shift])
        item("Send to Back", actions?.sendToBack)
            .keyboardShortcut("[", modifiers: [.command, .shift])
        Divider()
        item(actions?.lockTitle ?? "Lock", actions?.toggleLock)
            .keyboardShortcut("l", modifiers: .command)
        Divider()
        item("Distribute Horizontally", actions?.distributeHorizontally)
        item("Distribute Vertically", actions?.distributeVertically)
        Divider()
        item("Sort Rows by Start Date", actions?.sortRowsByStart)
        item("Remove Empty Rows", actions?.removeEmptyRows)
    }

    /// The levels the chart has, up to eight, the last showing everything.
    private var outlineLevelMenu: some View {
        let last = min(8, actions?.outlineLevels ?? 1)
        return Menu("Outline Level") {
            ForEach(1...last, id: \.self) { level in
                let everything = level == (actions?.outlineLevels ?? 1)
                Toggle(everything ? "Level \(level) (Everything)" : "Level \(level)",
                       isOn: Binding(get: { actions?.outlineLevel == level }, set: { _ in actions?.showOutlineLevel?(level) }))
                    .keyboardShortcut(KeyEquivalent(Character("\(level)")), modifiers: .command)
            }
        }
        .disabled(last < 2)
    }

    private func item(_ title: String, _ action: (() -> Void)?) -> some View {
        Button(title) { action?() }
            .disabled(action == nil)
    }
}

/// The View menu's own items, in the Linux port's order: zoom, row height,
/// the navigator and the chart's overlays, then the side columns. The
/// navigator and assistant are app-wide preferences; the rest belong to
/// the frontmost window.
struct ChartViewMenuCommands: View {
    @FocusedValue(\.chartViewActions) private var actions
    @AppStorage(AISettingsKeys.navigatorShown) private var navigatorShown = false
    @AppStorage(AISettingsKeys.chatExpanded) private var chatExpanded = false

    var body: some View {
        Button("Zoom In") { actions?.zoomIn() }
            .keyboardShortcut("+", modifiers: .command)
            .disabled(actions == nil)
        Button("Zoom Out") { actions?.zoomOut() }
            .keyboardShortcut("-", modifiers: .command)
            .disabled(actions == nil)
        Button("Actual Size") { actions?.actualSize() }
            .keyboardShortcut("0", modifiers: .command)
            .disabled(actions == nil)
        Button("Zoom to Fit") { actions?.zoomToFit?() }
            .keyboardShortcut("9", modifiers: .command)
            .disabled(actions?.zoomToFit == nil)
        Button("Go to Today") { actions?.goToToday?() }
            .keyboardShortcut("t", modifiers: [.command, .shift])
            .disabled(actions?.goToToday == nil)
        Divider()
        Button("Taller Rows") { actions?.tallerRows() }
            .keyboardShortcut("+", modifiers: [.command, .option])
            .disabled(actions == nil)
        Button("Shorter Rows") { actions?.shorterRows() }
            .keyboardShortcut("-", modifiers: [.command, .option])
            .disabled(actions == nil)
        Divider()
        Button(navigatorShown ? "Hide Navigator" : "Show Navigator") { navigatorShown.toggle() }
            .keyboardShortcut("n", modifiers: [.command, .option])
        toggle("Title Block", actions?.showsTitleBlock, actions?.toggleTitleBlock)
        toggle("Label Column", actions?.showsLabelColumn, actions?.toggleLabelColumn)
        toggle("Weekends", actions?.showsWeekends, actions?.toggleWeekends)
        toggle("Timeline", actions?.showsTimeline, actions?.toggleTimeline)
        toggle("Critical Path", actions?.showsCriticalPath, actions?.toggleCriticalPath)
        toggle("Baseline", actions?.showsBaseline, actions?.toggleBaseline)
        toggle("Resource Graph", actions?.showsResourceGraph, actions?.toggleResourceGraph)
        toggle("Markers", actions?.showsMarkers, actions?.toggleMarkers)
        toggle("Filter", actions?.showsFilter, actions?.toggleFilter)
            .keyboardShortcut("f", modifiers: [.command, .shift])
        toggle("All Anchor Lines", actions?.showsAnchorLines, actions?.toggleAnchorLines)
        Picker("Slide Frame", selection: Binding(get: { actions?.slideFrame ?? .none },
                                                 set: { actions?.setSlideFrame($0) })) {
            ForEach(SlideFrame.allCases) { frame in
                Text(frame.displayName).tag(frame)
            }
        }
        .disabled(actions == nil)
        Divider()
        toggle("Inspector", actions?.inspectorShown, actions?.toggleInspector)
            .keyboardShortcut("i", modifiers: [.command, .option])
        toggle("Palette", actions?.paletteShown, actions?.togglePalette)
        Button(chatExpanded ? "Hide Assistant" : "Show Assistant") { chatExpanded.toggle() }
            .keyboardShortcut("a", modifiers: [.command, .option])
    }

    private func toggle(_ name: String, _ shown: Bool?, _ action: (() -> Void)?) -> some View {
        Button((shown ?? false) ? "Hide \(name)" : "Show \(name)") { action?() }
            .disabled(action == nil)
    }
}
