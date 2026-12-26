import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
import PhotosUI
#endif

/// Main window layout: palette on the left, Gantt canvas in the center,
/// and a closable inspector pane on the trailing edge.
struct ContentView: View {
    @Bindable var document: GanttDocument
    @Environment(\.undoManager) private var undoManager
    #if os(macOS)
    @Environment(\.controlActiveState) private var controlActiveState
    #else
    @Environment(\.scenePhase) private var scenePhase
    #endif
    /// This window's place in `OpenCharts`, where App Intents find it.
    @State private var windowID = UUID()
    /// A picture being read for its plan, which the first time on a
    /// machine can take a while as the system readies its recogniser.
    @State private var readingPicture = false
    #if os(iOS)
    /// A photo picked to import a plan from (see `PictureRecognizer`).
    @State private var planPhoto: PhotosPickerItem?
    #endif

    @State private var selection: ChartSelection?
    /// Live-updating mirror of `document.chart.zoom`, seeded from it at
    /// init and kept in sync via `.onChange` so undo/redo (which writes
    /// `document.chart` directly) is reflected here too. Kept as its
    /// own `@State` — rather than binding straight into `document.chart`
    /// — so a continuous gesture (pinch-to-zoom) can update it on every
    /// frame without spamming the undo stack; `commitViewScale()` is
    /// what actually persists a settled value back into the document.
    @State private var zoom: CGFloat
    /// Independent vertical scale for row height (see `GanttCanvasView`'s
    /// own `rowScale` doc comment); persisted the same way as `zoom`.
    @State private var rowScale: CGFloat
    @State private var inspectorPresented = false
    /// View ▸ Show All Anchor Lines: every annotation's line to what it's
    /// glued to, rather than only those that matter just now (see
    /// `GanttCanvasView.anchorLines`). Belongs to the window, not the chart.
    @State private var showAnchorLines = false
    /// One assistant conversation per tab, since a conversation's
    /// history is full of handles into the chart it was about: carrying
    /// it across to another tab would have the assistant resolving "#3"
    /// against the wrong chart.
    @State private var conversations = TabConversations()
    /// A chart read from a CSV/MSPDI file and waiting on the user's
    /// confirmation to replace the one in this window — see
    /// `beginImport()`. Nil whenever no such question is outstanding,
    /// which is also what drives the confirmation dialog's presentation.
    @State private var pendingImport: PendingImport?
    /// What the last import or update did, on the strip above the canvas.
    @State private var importReport: ImportReport?
    /// The file's version, when it changed on disk while this window had
    /// unsaved edits and the person hasn't yet chosen between them.
    @State private var conflictingFileVersion: FileVersion?

    private struct FileVersion {
        var project: ChartProject
        var modified: Date?
    }
    /// The message from a failed import or export, shown in an alert.
    /// A file that won't parse is something the user has to be told
    /// about rather than something to swallow silently.
    @State private var interchangeError: String?
    @AppStorage(AISettingsKeys.chatExpanded) private var chatExpanded = false
    /// Whether the navigator strip (see `NavigatorView`) sits above the
    /// canvas. A preference rather than part of the file, since the
    /// navigator is window furniture, not page.
    @AppStorage(AISettingsKeys.navigatorShown) private var navigatorShown = false
    /// View ▸ Show/Hide Palette: the whole left column, assistant included,
    /// as in the Linux port.
    @AppStorage(PaletteKeys.columnShown) private var paletteShown = true
    /// The canvas's visible region and the navigator's scroll requests.
    @State private var viewport = CanvasViewport()
    /// This window's connecting to and refreshing from GitLab.
    @State private var gitLab = GitLabSync(tokens: .keychain)
    @State private var insertRequest: InsertRequest?
    /// What's being looked for by name.
    @State private var find = FindState()
    /// The filter's strip, open to make choices in. It's there whenever a
    /// filter is on, whatever this says.
    @State private var filterShown = false
    @AppStorage(AISettingsKeys.leftColumnWidth) private var leftColumnWidth = 200.0
    @AppStorage(AISettingsKeys.inspectorColumnWidth) private var inspectorColumnWidth = 230.0
    /// The expanded assistant's height, set by dragging the divider above
    /// it (the Linux port's splitter between the palettes and the assistant).
    @AppStorage(AISettingsKeys.chatHeight) private var chatHeight = 300.0
    /// A column or pane size as a drag began, so the drag moves it by
    /// exactly as far as the pointer has gone.
    @State private var dragStartSize: Double?

    private static let collapsedColumnWidth: CGFloat = 148
    private static let leftColumnWidthRange: ClosedRange<Double> = 200...520
    private static let inspectorColumnWidthRange: ClosedRange<Double> = 210...340
    /// The left column's width as drawn: the dragged width with the
    /// assistant open, the fixed narrow one with it collapsed.
    private var leftColumnFrameWidth: CGFloat {
        chatExpanded ? leftColumnWidth.clamped(to: Self.leftColumnWidthRange) : Self.collapsedColumnWidth
    }

    private static let minimumChatHeight: Double = 140
    /// Room the palettes above the assistant always keep.
    private static let minimumPaletteHeight: Double = 120

    init(document: GanttDocument) {
        self.document = document
        _zoom = State(initialValue: document.chart.zoom)
        _rowScale = State(initialValue: document.chart.rowScale)
    }

    var body: some View {
        HStack(spacing: 0) {
            if paletteShown {
            GeometryReader { column in
                let maxChat = max(Self.minimumChatHeight, column.size.height - Self.minimumPaletteHeight)
                VStack(spacing: 0) {
                    ScrollView {
                        VStack(spacing: 0) {
                            PaletteView(columnWidth: leftColumnFrameWidth, theme: document.chart.theme,
                                        onInsert: { insertRequest = InsertRequest(kind: $0) },
                                        onInsertSwimlane: { insertRequest = InsertRequest(kind: nil) })
                            Divider()
                            ResourcePaletteView(chart: chartBinding, selection: $selection)
                            Divider()
                            MarkerPaletteView(chart: chartBinding, selection: $selection)
                        }
                    }
                    .frame(maxHeight: .infinity)
                    .background(.background.secondary)
                    chatResizeHandle(maxHeight: maxChat)
                    AIChatPaneView(conversation: conversations.conversation(for: document.project.activeSheetID), isExpanded: $chatExpanded, project: { [document] in document.project }, sheetID: document.project.activeSheetID, applyEdit: applyAIEdit)
                        .frame(height: chatExpanded ? chatHeight.clamped(to: Self.minimumChatHeight...maxChat) : nil)
                }
            }
            .frame(width: leftColumnFrameWidth)
            leftColumnResizeHandle
            }
            VStack(spacing: 0) {
                ChartTabBar(project: document.project,
                            onSelect: selectTab,
                            onAdd: addTab,
                            onRename: renameTab,
                            onDuplicate: duplicateTab,
                            onDelete: deleteTab,
                            onMove: moveTab,
                            refresher: gitLabRefresher(for:))
                GitLabStrip(sync: gitLab, host: gitLabHost, onSelect: { showItems(on: $0, $1) },
                            onShow: { showItems(on: $0, [$1], isBehindList: true) })
                importStrip
                if find.isShown {
                    FindStrip(find: $find, status: findStatus, onType: findAsTyped, onStep: findNext, onDone: closeFind)
                }
                if showsFilterStrip {
                    FilterStrip(chart: document.chart, onChange: { perform(.setFilter($0)) }, onDone: closeFilter)
                        // Another tab's choices are its own.
                        .id(document.project.activeSheetID)
                }
                if navigatorShown {
                    NavigatorView(chart: document.chart,
                                  metrics: ChartMetrics.compute(for: document.chart, zoom: zoom, rowScale: rowScale),
                                  viewport: viewport,
                                  onZoom: zoomFromNavigator)
                }
                GanttCanvasView(chart: chartBinding, selection: $selection, zoom: $zoom, rowScale: $rowScale,
                                showAnchorLines: $showAnchorLines, onZoomSettled: commitViewScale,
                                viewport: viewport, insertRequest: $insertRequest,
                                gitLabOutlines: gitLab.outlines(in: document.project).filter { $0.sheet == document.project.activeSheetID })
                    // A fresh canvas per tab, so its scroll position and any
                    // in-flight gesture state belong to the chart they were
                    // made on rather than carrying over to the next one.
                    .id(document.project.activeSheetID)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .clipped()
            }
            if inspectorPresented {
                inspectorResizeHandle
                InspectorView(chart: chartBinding, selection: $selection, project: projectBinding)
                    .frame(width: inspectorColumnWidth.clamped(to: Self.inspectorColumnWidthRange))
                    .frame(maxHeight: .infinity)
                    .background(.background.secondary)
            }
        }
        .animation(.snappy, value: chatExpanded)
        .animation(.snappy, value: inspectorPresented)
        .animation(.snappy, value: paletteShown)
        .animation(.snappy, value: navigatorShown)
        .animation(.snappy, value: find.isShown)
        .animation(.snappy, value: showsFilterStrip)
        .frame(minWidth: 700, minHeight: 500)
        // The Linux port's toolbar, group for group: undo, zoom, row height,
        // the chart's overlays and levelling, then the inspector at the far
        // end. The overlays are toggles, so each shows whether it's on.
        .toolbar {
            ToolbarItemGroup {
                Button {
                    undoManager?.undo()
                } label: {
                    Label("Undo", systemImage: "arrow.uturn.backward")
                }
                .help("Undo")
                .disabled(!(undoManager?.canUndo ?? false))
                Button {
                    undoManager?.redo()
                } label: {
                    Label("Redo", systemImage: "arrow.uturn.forward")
                }
                .help("Redo")
                .disabled(!(undoManager?.canRedo ?? false))
            }
            ToolbarItemGroup {
                Button {
                    zoom(by: 1 / 1.25)
                } label: {
                    Label("Zoom Out", systemImage: "minus.magnifyingglass")
                }
                .help("Zoom Out")
                Text(zoom, format: .percent.precision(.fractionLength(0)))
                    .monospacedDigit()
                    .foregroundStyle(.secondary)
                    .help("Horizontal zoom (pinch to zoom)")
                Button {
                    zoom(by: 1.25)
                } label: {
                    Label("Zoom In", systemImage: "plus.magnifyingglass")
                }
                .help("Zoom In")
                Button {
                    zoomToFit()
                } label: {
                    Label("Zoom to Fit", systemImage: "arrow.left.and.right.square")
                }
                .help("Zoom to Fit: the whole chart across the canvas (⌘9)")
                .disabled(document.chart.items.isEmpty)
                Button {
                    goToToday()
                } label: {
                    Label("Go to Today", systemImage: "calendar.badge.clock")
                }
                .help("Go to Today (⇧⌘T)")
                .disabled(!isTodayOnPage)
            }
            ToolbarItemGroup {
                Button {
                    scaleRows(by: 1 / 1.25)
                } label: {
                    Label("Shorter Rows", systemImage: "rectangle.compress.vertical")
                }
                .help("Shorter Rows")
                Button {
                    scaleRows(by: 1.25)
                } label: {
                    Label("Taller Rows", systemImage: "rectangle.expand.vertical")
                }
                .help("Taller Rows")
            }
            ToolbarItemGroup {
                Toggle(isOn: $navigatorShown) {
                    Label("Navigator", systemImage: "rectangle.center.inset.filled")
                }
                .help("Show the whole chart in a strip above the canvas")
                Toggle(isOn: overlay(\.showsTimeline, toggleTimeline)) {
                    Label("Timeline", systemImage: "calendar.day.timeline.left")
                }
                .help("Show the timeline band across the top of the page")
                Toggle(isOn: overlay(\.showsCriticalPath, toggleCriticalPath)) {
                    Label("Critical Path", systemImage: "point.3.connected.trianglepath.dotted")
                }
                .help("Outline the tasks and links that decide when the plan finishes")
                Toggle(isOn: overlay(\.showsBaseline, toggleBaseline)) {
                    Label("Baseline", systemImage: "chart.bar.doc.horizontal")
                }
                .help("Show each item's baselined span beneath it")
                Toggle(isOn: overlay(\.showsResourceGraph, toggleResourceGraph)) {
                    Label("Resource Graph", systemImage: "chart.bar.xaxis")
                }
                .help("Show resource utilisation along the bottom of the page")
                // Beside the graph toggle because it's the graph's
                // companion: it flattens the peaks and closes the troughs
                // the band next door is showing.
                Button {
                    levelResources(scopedToSelection: canLevelSelection)
                } label: {
                    Label(canLevelSelection ? "Level Selected Tasks" : "Level Resources", systemImage: "equal.square")
                }
                .help(canLevelSelection ? "Level the selected tasks" : "Level resources across the chart")
                .disabled(!canLevelChart)
            }
            ToolbarItemGroup {
                Toggle(isOn: Binding(get: { showsFilterStrip }, set: { _ in toggleFilter() })) {
                    Label("Filter", systemImage: "line.3.horizontal.decrease")
                }
                .help("Show only the items that match (⇧⌘F)")
                #if os(iOS)
                Button(action: beginFind) {
                    Label("Find", systemImage: "magnifyingglass")
                }
                #endif
            }
            ToolbarSpacer(.flexible)
            #if os(iOS)
            // The iPad has no import panel yet, so a plan's picture comes
            // from the photo library.
            ToolbarItem {
                PhotosPicker(selection: $planPhoto, matching: .images) {
                    Label("Import Plan from Photo…", systemImage: "photo.badge.arrow.down")
                }
                .onChange(of: planPhoto) {
                    guard let item = planPhoto else { return }
                    planPhoto = nil
                    importPicture {
                        guard let data = try await item.loadTransferable(type: Data.self) else {
                            throw PicturePlanError.nothingFound
                        }
                        return try await PictureRecognizer.recognize(data: data)
                    }
                }
            }
            #endif
            ToolbarItem {
                Toggle(isOn: $inspectorPresented) {
                    Label("Inspector", systemImage: "sidebar.trailing")
                }
                .help("Show or hide the inspector")
            }
        }
        .focusedSceneValue(\.chartViewActions, viewActions)
        .focusedSceneValue(\.printChart, printChart)
        .focusedSceneValue(\.findActions, findActions)
        .focusedSceneValue(\.gitLabActions, gitLabActions)
        .focusedSceneValue(\.resourceLeveling, ResourceLevelingActions(
            levelChart: canLevelChart ? { levelResources(scopedToSelection: false) } : nil,
            levelSelection: canLevelSelection ? { levelResources(scopedToSelection: true) } : nil))
        .focusedSceneValue(\.baselineActions, baselineActions)
        .focusedSceneValue(\.chartInterchange, interchangeActions)
        .modifier(ImportQuestion(pending: $pendingImport, onUpdate: updateFromImport, onReplace: adoptImport))
        .overlay(alignment: .top) {
            if readingPicture {
                ProgressView("Reading the picture…")
                    .padding(.horizontal, 14)
                    .padding(.vertical, 8)
                    .background(.regularMaterial, in: Capsule())
                    .padding(.top, 12)
            }
        }
        // Registered for App Intents (see `OpenCharts`): an intent's edit
        // lands here as one undoable step named for the intent, as an
        // assistant reply does. Re-registered when the file changes, so a
        // newly saved chart is found by its path.
        .onAppear { registerForIntents() }
        .onChange(of: document.configuration?.fileURL) { registerForIntents() }
        .onDisappear { OpenCharts.shared.unregister(id: windowID) }
        // Spotlight's copy of this chart's items, a few seconds after they
        // settle, so typing doesn't reindex on every keystroke.
        .task(id: SpotlightKey(chart: document.chart, url: document.configuration?.fileURL)) {
            guard let url = document.configuration?.fileURL else { return }
            try? await Task.sleep(for: .seconds(3))
            guard !Task.isCancelled else { return }
            await ChartSpotlight.index(chartID: ChartReference.file(url), chart: document.chart)
        }
        // At midnight a chart left open shows today's status: not an undo
        // step, there being nothing the person did to undo.
        .task {
            while !Task.isCancelled {
                try? await Task.sleep(for: .seconds(ChartModel.timeUntilNextMidnight(after: .now)))
                guard !Task.isCancelled else { break }
                if let recoloured = document.project.recolouredForToday() { document.project = recoloured }
            }
        }
        #if os(macOS)
        .onChange(of: controlActiveState) { if controlActiveState == .key { OpenCharts.shared.activate(id: windowID) } }
        #else
        .onChange(of: scenePhase) { if scenePhase == .active { OpenCharts.shared.activate(id: windowID) } }
        #endif
        .task(id: document.configuration?.fileURL) {
            guard let url = document.configuration?.fileURL else { return }
            for await _ in FileChangeMonitor.changes(of: url) {
                noticeFileChange(at: url)
            }
        }
        #if os(macOS)
        .revertsThroughApp(revert(to:))
        .modifier(SaveAsTemplate(document: document))
        #endif
        .alert("“\(document.configuration?.fileURL?.deletingPathExtension().lastPathComponent ?? "This chart")” was changed by another application",
               isPresented: Binding(get: { conflictingFileVersion != nil },
                                    set: { if !$0 { conflictingFileVersion = nil } }),
               presenting: conflictingFileVersion) { version in
            Button("Keep My Version") {
                document.markCurrent(with: version.project, modified: version.modified)
                recordFileDate(version.modified, clearingEdits: false)
                conflictingFileVersion = nil
            }
            Button("Use the File’s Version") {
                reload(to: version)
                conflictingFileVersion = nil
            }
        } message: { _ in
            Text("This window has changes that haven’t been saved. Keep them, and they replace the file’s changes when the chart is next saved, or use the file’s version, which ⌘Z can undo.")
        }
        .alert("Couldn't Complete That",
               isPresented: Binding(get: { interchangeError != nil },
                                    set: { if !$0 { interchangeError = nil } })) {
            Button("OK") { interchangeError = nil }
        } message: {
            Text(interchangeError ?? "")
        }
        .onChange(of: document.chart) { _, newValue in
            // Undoing an add or redoing a delete can leave stale ids in
            // the selection; drop them, or clear the selection entirely
            // if none remain.
            // What a collapsed summary has just hidden hands over to it.
            switch selection {
            case .items, .dependency, .swimlane:
                let settled = selection?.asSeen(in: newValue)
                if settled != selection { selection = settled }
            case .resource(let id):
                if newValue.resource(withID: id) == nil {
                    selection = nil
                }
            case .marker(let id):
                if newValue.marker(withID: id) == nil {
                    selection = nil
                }
            case .background, nil:
                break
            }
        }
        // What's hidden can't be selected, by the timeline band, say:
        // selecting it selects its summary.
        // What a filter hides has nothing to stand for it, so being taken
        // there brings it into view.
        .onChange(of: selection) { _, newValue in
            if case .items(let ids) = newValue, !Folding(document.chart).filteredOut.isDisjoint(with: ids) {
                perform(.reveal(ids))
            }
            let settled = newValue?.asSeen(in: document.chart)
            if settled != newValue { selection = settled }
        }
        // Undo/redo writes `document.chart` directly, bypassing `zoom`/
        // `rowScale`'s own state — pull the restored values back in so
        // the toolbar and canvas reflect whichever zoom was undone/redone to.
        // Selection names objects on one chart; none of it means anything
        // on another. Also covers an undo that brings a different tab back.
        .onChange(of: document.project.activeSheetID) { _, _ in
            selection = nil
            find.current = nil
        }
        .onChange(of: document.chart.zoom) { _, newValue in
            zoom = newValue
        }
        .onChange(of: document.chart.rowScale) { _, newValue in
            rowScale = newValue
        }
    }

    // MARK: - Tabs

    /// Brings a tab to the front. Deliberately not an undo step, and not
    /// routed through `setProject`: which tab is showing is where the
    /// user is looking, not a change to what the document says — the
    /// same reason scrolling isn't undoable. It's still saved with the
    /// file, so a project reopens where it was left.
    private func selectTab(_ id: UUID) {
        guard id != document.project.activeSheetID, document.project.sheet(withID: id) != nil else { return }
        document.project.activeSheetID = id
    }

    private func addTab() {
        var project = document.project
        project.addSheet()
        undoManager?.setActionName("Add Chart")
        projectBinding.wrappedValue = project
    }

    private func renameTab(_ id: UUID, to name: String) {
        var project = document.project
        guard project.renameSheet(id: id, to: name) else { return }
        undoManager?.setActionName("Rename Chart")
        projectBinding.wrappedValue = project
    }

    private func duplicateTab(_ id: UUID) {
        var project = document.project
        guard project.duplicateSheet(id: id) != nil else { return }
        undoManager?.setActionName("Duplicate Chart")
        projectBinding.wrappedValue = project
    }

    /// No confirmation, even for a tab full of work: deleting is one ⌘Z
    /// away from undone, which is the same standard Keynote holds deleting
    /// a slide to.
    private func deleteTab(_ id: UUID) {
        var project = document.project
        guard project.removeSheet(id: id) else { return }
        undoManager?.setActionName("Delete Chart")
        projectBinding.wrappedValue = project
    }

    private func moveTab(_ id: UUID, to index: Int) {
        var project = document.project
        guard project.moveSheet(id: id, to: index) else { return }
        undoManager?.setActionName("Move Chart")
        projectBinding.wrappedValue = project
    }

    /// Shows or hides the resource utilisation band at the bottom of the
    /// page. Goes through `chartBinding` rather than a piece of view
    /// state because the band is part of the chart itself — it has to be
    /// saved with the file, and read by the SVG export and printing —
    /// which also makes toggling it a single undoable step.
    private func toggleResourceGraph() {
        var updated = document.chart
        updated.showsResourceGraph.toggle()
        undoManager?.setActionName(updated.showsResourceGraph ? "Show Resource Graph" : "Hide Resource Graph")
        chartBinding.wrappedValue = updated
    }

    /// Shows or hides the timeline band across the top of the page.
    /// Saved with the chart and undoable for the same reasons as
    /// `toggleResourceGraph()`.
    /// Shows or hides markers, chips and legend both. Saved with the chart
    /// and undoable, like the other overlays.
    private func toggleMarkers() {
        var updated = document.chart
        updated.showsMarkers.toggle()
        undoManager?.setActionName(updated.showsMarkers ? "Show Markers" : "Hide Markers")
        chartBinding.wrappedValue = updated
    }

    private func toggleTitleBlock() {
        var updated = document.chart
        updated.page.showsTitleBlock.toggle()
        undoManager?.setActionName(updated.page.showsTitleBlock ? "Show Title Block" : "Hide Title Block")
        chartBinding.wrappedValue = updated
    }

    private func toggleWeekends() {
        var updated = document.chart
        updated.page.hidesWeekends.toggle()
        undoManager?.setActionName(updated.page.hidesWeekends ? "Hide Weekends" : "Show Weekends")
        chartBinding.wrappedValue = updated
    }

    private func toggleLabelColumn() {
        var updated = document.chart
        updated.page.showsLabelColumn.toggle()
        undoManager?.setActionName(updated.page.showsLabelColumn ? "Show Label Column" : "Hide Label Column")
        chartBinding.wrappedValue = updated
    }

    private func setSlideFrame(_ frame: SlideFrame) {
        guard frame != document.chart.page.slideFrame else { return }
        var updated = document.chart
        updated.page.slideFrame = frame
        undoManager?.setActionName("Change Slide Frame")
        chartBinding.wrappedValue = updated
    }

    private func toggleTimeline() {
        var updated = document.chart
        updated.showsTimeline.toggle()
        undoManager?.setActionName(updated.showsTimeline ? "Show Timeline" : "Hide Timeline")
        chartBinding.wrappedValue = updated
    }

    // MARK: - Baseline

    /// Shows or hides the baseline marks. Saved with the chart and
    /// undoable for the same reasons as `toggleResourceGraph()`.
    private func toggleBaseline() {
        var updated = document.chart
        updated.showsBaseline.toggle()
        undoManager?.setActionName(updated.showsBaseline ? "Show Baseline" : "Hide Baseline")
        chartBinding.wrappedValue = updated
    }

    /// The Edit menu's baseline commands for this window, each nil when
    /// there's nothing for it to act on.
    private var baselineActions: BaselineActions {
        var actions = BaselineActions()
        if canBaseline {
            actions.setForChart = { setBaseline(scopedToSelection: false) }
            actions.add = { perform(.addBaseline(name: nil, scope: nil)) }
        }
        if canBaselineSelection {
            actions.setForSelection = { setBaseline(scopedToSelection: true) }
        }
        if document.chart.hasBaseline {
            actions.clear = { clearBaseline() }
            actions.baselines = document.chart.allBaselines
            actions.compare = { perform(.compareBaseline($0)) }
        }
        return actions
    }

    private var canBaseline: Bool {
        document.chart.items.contains { $0.kind.canBaseline }
    }

    private var canBaselineSelection: Bool {
        guard let ids = selectedItemIDs else { return false }
        return document.chart.items.contains { ids.contains($0.id) && $0.kind.canBaseline }
    }

    /// Records the current plan as the baseline, and turns the baseline
    /// on so the user sees what they just did.
    private func setBaseline(scopedToSelection: Bool) {
        perform(.setBaseline(scope: scopedToSelection ? selectedItemIDs : nil))
    }

    private func clearBaseline() {
        perform(.clearBaseline(scope: nil))
    }

    /// Outlines, or stops outlining, the tasks and links that decide the
    /// project's finish. Saved with the chart and undoable for the same
    /// reasons as `toggleResourceGraph()`.
    private func toggleCriticalPath() {
        var updated = document.chart
        updated.showsCriticalPath.toggle()
        undoManager?.setActionName(updated.showsCriticalPath ? "Show Critical Path" : "Hide Critical Path")
        chartBinding.wrappedValue = updated
    }

    /// Whether the chart holds any task resource levelling could move
    /// at all (see `ChartModel.levelableItemIDs(scope:)`) — what decides
    /// if the command is offered rather than greyed out.
    private var canLevelChart: Bool {
        !document.chart.levelableItemIDs().isEmpty
    }

    /// The same question asked of the current selection. Also what the
    /// toolbar button reads to decide which of the two it runs: with
    /// allocated tasks selected, levelling means "pack these", and
    /// otherwise "pack the chart".
    private var canLevelSelection: Bool {
        guard let ids = selectedItemIDs else { return false }
        return !document.chart.levelableItemIDs(scope: ids).isEmpty
    }

    /// Repacks the chart (or just the selected tasks) so no resource is
    /// booked on two tasks at once and each one's utilisation sits as
    /// close to 100% of what it can deliver as the plan allows — see
    /// `ChartModel.levelResources(scope:)` for what that means in
    /// detail. One assignment through `chartBinding`, so however many
    /// tasks it shuffles it stays a single ⌘Z.
    private func levelResources(scopedToSelection: Bool) {
        let scope: Set<UUID>?
        if scopedToSelection {
            guard let ids = selectedItemIDs else { return }
            scope = ids
        } else {
            scope = nil
        }
        perform(.levelResources(scope: scope))
    }

    /// Commits a `ChartCommand` as one undoable step under its own name,
    /// or does nothing at all when the command had nothing to change.
    private func perform(_ command: ChartCommand) {
        guard let result = command.run(on: document.chart) else { return }
        undoManager?.setActionName(result.actionName)
        chartBinding.wrappedValue = result.chart
    }

    // MARK: - Import and export

    private var interchangeActions: ChartInterchangeActions {
        var actions = ChartInterchangeActions(importChart: beginImport, exportChart: exportChart(as:), exportPicture: exportPicture(as:))
        if let connection = importedConnection {
            actions.updateChart = beginUpdate
            actions.updateName = connection.name
        }
        return actions
    }

    @ViewBuilder
    private var importStrip: some View {
        if let importReport, importReport.isCurrent(in: document.project) {
            ImportStrip(report: importReport, chart: document.project.sheet(withID: importReport.sheet)?.chart,
                        onSelect: { showItems(on: importReport.sheet, $0) }, onClose: { self.importReport = nil })
        }
    }

    /// Reads a schedule file or picture into this window, asking first when
    /// there's something on the chart to lose: whether to update the chart,
    /// if its tasks came from a file whose rows can be recognised (see
    /// `FileImport`), or to replace it. Either lands as one undoable step.
    private func beginImport() { chooseImport() }

    /// The import the tab in front came from, if it can be updated from it.
    private var importedConnection: Connection? {
        FileImport.connection(on: document.project.activeSheetID, in: document.project)
    }

    private func chooseImport(looking: String? = nil) {
        let connection = importedConnection
        do {
            switch try ChartInterchangePanels.chooseImport(
                sheet: { $0 == connection?.name ? connection.flatMap(FileImport.sheetName) : nil }, looking: looking) {
            case .chart(let imported, let url): offerImport(imported, from: url)
            case .picture(let url): importPicture { try await PictureRecognizer.recognize(url: url) }
            case nil: break
            }
        } catch {
            interchangeError = error.localizedDescription
        }
    }

    /// A picture's plan, read on the device (see `PictureRecognizer`),
    /// imported on exactly a CSV import's terms.
    private func importPicture(_ recognize: @escaping () async throws -> RecognizedPicture) {
        readingPicture = true
        Task {
            defer { readingPicture = false }
            do {
                offerImport(try PictureRecognizer.plan(from: try await recognize()), from: nil)
            } catch {
                interchangeError = error.localizedDescription
            }
        }
    }

    /// Replaces the chart at once when there's nothing on it to lose, and
    /// otherwise asks first.
    private func offerImport(_ plan: ImportedPlan, from url: URL?) {
        let pending = PendingImport(plan, from: url, connection: importedConnection, in: document.project)
        if document.chart.items.isEmpty && document.chart.resources.isEmpty {
            adoptImport(pending)
        } else {
            pendingImport = pending
        }
    }

    /// File ▸ Update from “Plan.xlsx”: the same file again, without asking
    /// unless it looks like another plan by now.
    private func beginUpdate() {
        #if os(macOS)
        guard let connection = importedConnection else { return }
        guard let (url, data) = ImportedFiles.read(for: connection.id), let format = ChartInterchangeFormat.inferred(from: url) else {
            return chooseImport(looking: connection.name)
        }
        do {
            let plan = try ChartInterchange.plan(from: data, format: format, sheet: FileImport.sheetName(of: connection))
            let pending = PendingImport(plan, from: url, connection: connection, in: document.project)
            if let update = pending.update, !update.result.looksDifferent {
                updateFromImport(pending)
            } else {
                pendingImport = pending
            }
        } catch {
            interchangeError = error.localizedDescription
        }
        #endif
    }

    /// Settled afresh against the chart as it is now.
    private func updateFromImport(_ pending: PendingImport) {
        guard let update = pending.update else { return }
        var project = document.project
        let result = FileImport.update(&project, sheet: pending.sheet, connection: update.connection, with: pending.plan, fileName: pending.name)
        if project != document.project { setProjectOutsideEvent(project, actionName: "Update from Import") }
        noteImportedFile(pending, for: update.connection)
        importReport = ImportReport(pending, updated: result)
        importReport?.refreshed = project.connection(withID: update.connection)?.lastRefreshed
    }

    private func noteImportedFile(_ pending: PendingImport, for connection: UUID?) {
        #if os(macOS)
        if let connection, let url = pending.url { ImportedFiles.note(url, for: connection) }
        #endif
    }

    // MARK: - Find and filter

    private var showsFilterStrip: Bool { filterShown || document.chart.isFiltered }

    private func toggleFilter() {
        if showsFilterStrip { closeFilter() } else { filterShown = true }
    }

    /// Closing the strip turns the filter off: one that couldn't be seen
    /// would pass for the whole plan.
    private func closeFilter() {
        filterShown = false
        if document.chart.isFiltered { perform(.setFilter(nil)) }
        viewport.wantsFocus = true
    }

    private var findActions: FindActions {
        let canStep = !ChartFind.trimmed(find.text).isEmpty
        return FindActions(find: beginFind, next: canStep ? { findNext(backwards: false) } : nil,
                           previous: canStep ? { findNext(backwards: true) } : nil)
    }

    private func beginFind() {
        find.isShown = true
        find.focusRequests += 1
    }

    private func closeFind() {
        find.isShown = false
        viewport.wantsFocus = true
    }

    /// The match gone to, while what's selected is still it, and otherwise
    /// the one object selected: where a step goes on from.
    private var findOrigin: UUID? {
        let folding = Folding(document.chart)
        guard case .items(let ids) = selection, ids.count == 1, let selected = ids.first else { return find.current }
        if let current = find.current, folding.shown(current) == selected || folding.filteredOut.contains(current) { return current }
        return selected
    }

    /// How many match, and which of them has been gone to.
    private var findStatus: FindStatus {
        let matches = ChartFind.matches(for: find.text, in: document.chart)
        let place = findOrigin.flatMap { matches.firstIndex(of: $0) }
        return FindStatus(count: matches.count, place: place,
                          isFilteredOut: place.map { Folding(document.chart).filteredOut.contains(matches[$0]) } ?? false)
    }

    /// Goes to the first match as it's typed, changing nothing in the chart:
    /// one that's hidden waits for a step to show it.
    private func findAsTyped() {
        find.current = ChartFind.next(for: find.text, in: document.chart, from: findOrigin, orStay: true)
        guard let current = find.current else { return }
        let folding = Folding(document.chart)
        guard !folding.filteredOut.contains(current) else { return }
        showItems([folding.shown(current)], isBehindList: false)
    }

    /// Goes to the next match, or to the one typing found but couldn't show.
    private func findNext(backwards: Bool) {
        let chart = document.chart
        let origin = findOrigin
        let isWaiting = origin != nil && origin == find.current && Folding(chart).isHidden(origin!)
            && ChartFind.matches(for: find.text, in: chart).contains(origin!)
        guard let next = isWaiting ? origin : ChartFind.next(for: find.text, in: chart, from: origin, backwards: backwards) else { return }
        find.current = next
        perform(.reveal([next]))
        showItems([next], isBehindList: false)
    }

    // MARK: - View

    private func zoom(by factor: CGFloat) {
        zoom = min(3, max(0.05, zoom * factor))
        commitViewScale()
    }

    /// The navigator's box edge dragged: zooms, keeping the day at the
    /// viewport's other edge where it is.
    private func zoomFromNavigator(_ newZoom: CGFloat, keepingLeft: Bool) {
        let old = ChartMetrics.compute(for: document.chart, zoom: zoom, rowScale: rowScale)
        let visible = viewport.visibleRect
        let fixedDay = old.day(forX: keepingLeft ? visible.minX : visible.maxX)
        zoom = newZoom
        commitViewScale()
        let new = ChartMetrics.compute(for: document.chart, zoom: zoom, rowScale: rowScale)
        let visibleWidth = visible.width
        let x = new.xForDay(fixedDay) - (keepingLeft ? 0 : visibleWidth)
        viewport.requestedOrigin = CGPoint(x: min(max(0, x), max(0, new.contentWidth - visibleWidth)), y: visible.minY)
    }

    /// View ▸ Zoom to Fit. Leaves the row height alone, and is an ordinary
    /// zoom to undo.
    private func zoomToFit() {
        guard let fit = ChartPicture.zoomToFit(document.chart, width: viewport.visibleRect.width) else { return }
        zoom = fit.zoom
        commitViewScale()
        viewport.requestedOrigin = CGPoint(x: fit.left, y: -GanttCanvasView.pageMargin)
    }

    /// Whether today is one of the days the page shows.
    private var isTodayOnPage: Bool {
        let today = document.chart.day(for: .now)
        return today >= 0 && today < Double(ChartMetrics.dayCount(for: document.chart))
    }

    /// View ▸ Go to Today: puts today's line in the middle of the canvas, on
    /// the same rows, changing nothing in the chart.
    private func goToToday() {
        guard isTodayOnPage else { return }
        let metrics = ChartMetrics.compute(for: document.chart, zoom: zoom, rowScale: rowScale)
        let visible = viewport.visibleRect
        viewport.requestedOrigin = CGPoint(x: metrics.xForDay(document.chart.day(for: .now)) - visible.width / 2, y: visible.minY)
    }

    private func scaleRows(by factor: CGFloat) {
        rowScale = min(4, max(0.5, rowScale * factor))
        commitViewScale()
    }

    /// A toolbar toggle for one of the chart's overlays, turned through
    /// the same function its menu command uses, so both are one undo step.
    private func overlay(_ shows: KeyPath<ChartModel, Bool>, _ toggle: @escaping () -> Void) -> Binding<Bool> {
        Binding(get: { document.chart[keyPath: shows] }, set: { _ in toggle() })
    }

    /// This window's half of the View menu (see `ChartViewMenuCommands`).
    private var viewActions: ChartViewActions {
        ChartViewActions(
            zoomIn: { zoom(by: 1.25) },
            zoomOut: { zoom(by: 1 / 1.25) },
            actualSize: {
                zoom = 1
                rowScale = 1
                commitViewScale()
            },
            zoomToFit: document.chart.items.isEmpty ? nil : { zoomToFit() },
            goToToday: isTodayOnPage ? { goToToday() } : nil,
            tallerRows: { scaleRows(by: 1.25) },
            shorterRows: { scaleRows(by: 1 / 1.25) },
            showsTitleBlock: document.chart.page.showsTitleBlock, toggleTitleBlock: toggleTitleBlock,
            showsLabelColumn: document.chart.page.showsLabelColumn, toggleLabelColumn: toggleLabelColumn,
            showsWeekends: !document.chart.page.hidesWeekends, toggleWeekends: toggleWeekends,
            slideFrame: document.chart.page.slideFrame, setSlideFrame: setSlideFrame,
            showsTimeline: document.chart.showsTimeline, toggleTimeline: toggleTimeline,
            showsCriticalPath: document.chart.showsCriticalPath, toggleCriticalPath: toggleCriticalPath,
            showsBaseline: document.chart.showsBaseline, toggleBaseline: toggleBaseline,
            showsResourceGraph: document.chart.showsResourceGraph, toggleResourceGraph: toggleResourceGraph,
            showsFilter: showsFilterStrip, toggleFilter: toggleFilter,
            showsMarkers: document.chart.showsMarkers, toggleMarkers: toggleMarkers,
            showsAnchorLines: showAnchorLines, toggleAnchorLines: { showAnchorLines.toggle() },
            inspectorShown: inspectorPresented, toggleInspector: { inspectorPresented.toggle() },
            paletteShown: paletteShown, togglePalette: { paletteShown.toggle() })
    }

    /// The file changed on disk. Show the change if nothing here is unsaved,
    /// ask if something is, and ignore it if it's this window's own save.
    private func noticeFileChange(at url: URL) {
        guard let data = try? Data(contentsOf: url),
              let project = try? ChartFileFormat.decode(data)
        else { return } // Mid-write, or not a chart: the next change will say.
        let modified = (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
        let version = FileVersion(project: project, modified: modified)
        switch document.externalChange(to: project) {
        case .none:
            document.markCurrent(with: project, modified: modified)
            recordFileDate(modified, clearingEdits: false)
        case .reload:
            reload(to: version)
        case .conflict:
            conflictingFileVersion = version
        }
    }

    /// Shows the file's version as one undoable step, so a reload that
    /// wasn't wanted is one ⌘Z from gone. A reload doesn't come from an
    /// event, so the undo manager's per-event grouping is switched off
    /// around it: left on, it opens a group that only a click or keystroke
    /// closes, and every reload until then would merge into one step.
    private func reload(to version: FileVersion, actionName: String = "Reload from Disk") {
        let shown = document.adoptDiskVersion(version.project, modified: version.modified)
        setProjectOutsideEvent(shown, actionName: actionName)
        recordFileDate(version.modified, clearingEdits: true)
    }

    /// One undo step of its own for a change that no click or keystroke
    /// made (see `reload(to:actionName:)`).
    private func setProjectOutsideEvent(_ project: ChartProject, actionName: String) {
        guard let undoManager else { return Self.setProject(project, on: document, undoManager: nil) }
        let groupsByEvent = undoManager.groupsByEvent
        undoManager.groupsByEvent = false
        undoManager.beginUndoGrouping()
        Self.setProject(project, on: document, undoManager: undoManager)
        undoManager.setActionName(actionName)
        undoManager.endUndoGrouping()
        undoManager.groupsByEvent = groupsByEvent
    }

    // MARK: - GitLab

    private var gitLabHost: GitLabHost {
        GitLabHost(project: { [document] in document.project },
                   apply: { project, actionName in
                       guard project != document.project else { return }
                       setProjectOutsideEvent(project, actionName: actionName)
                   },
                   amend: { change in
                       document.amend(change)
                       markEdited()
                   })
    }

    private var gitLabActions: GitLabActions {
        guard !gitLab.isRefreshing else { return GitLabActions() }
        return GitLabActions(connect: { gitLab.beginConnecting(document.project) },
                             refresh: GitLabSync.refreshable(in: document.project).isEmpty ? nil : { gitLab.refresh(on: gitLabHost) },
                             review: GitLabSync.refreshable(in: document.project).isEmpty ? nil : { gitLab.review(on: gitLabHost) })
    }

    private func gitLabRefresher(for sheet: UUID) -> (() -> Void)? {
        #if os(macOS)
        guard !gitLab.isRefreshing, !GitLabSync.refreshable(in: document.project, sheet: sheet).isEmpty else { return nil }
        return { gitLab.refresh(sheet: sheet, on: gitLabHost) }
        #else
        return nil
        #endif
    }

    /// Selects `ids` on the tab `sheet`, bringing it forward, and scrolls
    /// to the first of them unless it's in view.
    /// `isBehindList` brings them to the foot of the canvas, clear of a sheet
    /// over its middle, wherever they were.
    private func showItems(on sheet: UUID, _ ids: Set<UUID>, isBehindList: Bool = false) {
        guard sheet != document.project.activeSheetID else { return showItems(ids, isBehindList: isBehindList) }
        selectTab(sheet)
        Task {
            // Once the tab's own canvas is there to scroll, and the last
            // tab's selection has been put away.
            try? await Task.sleep(for: .milliseconds(100))
            guard document.project.activeSheetID == sheet else { return }
            showItems(ids, isBehindList: isBehindList)
        }
    }

    private func showItems(_ ids: Set<UUID>, isBehindList: Bool) {
        selection = .items(ids)
        let metrics = ChartMetrics.compute(for: document.chart, zoom: zoom, rowScale: rowScale)
        let frames = document.chart.items.filter { ids.contains($0.id) }.map { metrics.resolvedRect(for: $0, in: document.chart) }
        let visible = viewport.visibleRect
        guard let first = frames.min(by: { $0.minX < $1.minX }) else { return }
        if isBehindList {
            // With where GitLab has them, if it all fits across.
            let both = gitLab.outlines(in: document.project).reduce(first) { all, outline in
                guard ids.contains(outline.item), let item = document.chart.item(withID: outline.item) else { return all }
                return all.union(outline.rect(for: item, metrics: metrics))
            }
            viewport.requestedOrigin = CGPoint(x: both.width < visible.width * 0.9 ? both.midX - visible.width / 2 : first.minX - visible.width / 4,
                                               y: first.maxY - visible.height * 0.93)
            return
        }
        // Its row has to be clear of the pinned dates and the bottom edge, not
        // just its corner in view.
        let clear = visible.insetBy(dx: 0, dy: min(40, visible.height / 4))
        let foot = CGPoint(x: first.minX, y: min(first.maxY, first.minY + 40))
        guard !clear.contains(first.origin) || !clear.contains(foot) else { return }
        viewport.requestedOrigin = CGPoint(x: first.minX - visible.width / 4, y: first.midY - visible.height / 3)
    }

    /// File ▸ Revert To, done by the app rather than the document system,
    /// whose revert hangs it (see `RevertGuard`), and undoable, unlike the
    /// system's. The last saved version is the file itself, so reverting to
    /// it is a reload. An older one (Last Opened, Previous Save) is read from
    /// its own copy and becomes an ordinary edit, which the next save writes.
    private func revert(to olderVersion: NSFileVersion?) {
        guard let url = olderVersion?.url ?? document.configuration?.fileURL,
              let data = try? Data(contentsOf: url),
              let project = try? ChartFileFormat.decode(data)
        else { return }
        guard olderVersion != nil else {
            let modified = (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
            reload(to: FileVersion(project: project, modified: modified), actionName: "Revert to Saved")
            return
        }
        var reverted = project
        if project.sheet(withID: document.project.activeSheetID) != nil { reverted.activeSheetID = document.project.activeSheetID }
        Self.setProject(reverted, on: document, undoManager: undoManager)
        undoManager?.setActionName("Revert")
    }

    /// Tells the document system which version of the file this window has
    /// taken account of, and with `clearingEdits` that the window now
    /// matches it. Without the date, its next save would find the file
    /// changed underneath it; counted as an unsaved edit, a reload would
    /// make the next outside change look like a conflict. Either way the
    /// system would ask for itself, offering a Revert that hangs the app
    /// (see `FileChangeMonitor`). `URLDocumentConfiguration`'s own
    /// `lastContentModificationDate` doesn't reach that check.
    private func recordFileDate(_ modified: Date?, clearingEdits: Bool) {
        #if os(macOS)
        guard let url = document.configuration?.fileURL,
              let platformDocument = NSDocumentController.shared.document(for: url)
        else { return }
        if let modified { platformDocument.fileModificationDate = modified }
        if clearingEdits { platformDocument.updateChangeCount(.changeCleared) }
        #endif
    }

    /// Has the document saved for a change that made no undo step, which is
    /// how the system otherwise knows.
    private func markEdited() {
        #if os(macOS)
        guard let url = document.configuration?.fileURL else { return } // never saved, so not yet clean
        NSDocumentController.shared.document(for: url)?.updateChangeCount(.changeDone)
        #endif
    }

    private func adoptImport(_ pending: PendingImport) {
        selection = nil
        var plan = pending.plan, project = document.project
        // A picture has no rows to come back to.
        if pending.url == nil { plan.keys = [:] }
        let connection = FileImport.replace(&project, sheet: pending.sheet, with: plan, fileName: pending.name)
        project.settleDismissed(since: document.project)
        setProjectOutsideEvent(project, actionName: "Import")
        noteImportedFile(pending, for: connection)
        importReport = ImportReport(pending, isUpdatable: connection != nil)
        importReport?.refreshed = connection.flatMap(project.connection(withID:))?.lastRefreshed
    }

    private func exportChart(as format: ChartInterchangeFormat) {
        do {
            try ChartInterchangePanels.chooseAndWrite(document.chart, as: format)
        } catch {
            interchangeError = error.localizedDescription
        }
    }

    /// Saves the chart's picture (see `ChartPicture`) as a file: the
    /// whole chart, or the selection if the save panel says so.
    private func exportPicture(as format: ChartPictureFormat) {
        guard let destination = ChartInterchangePanels.choosePictureDestination(format, hasSelection: selectedItemIDs != nil) else { return }
        let chart = document.chart
        let itemIDs = destination.selectionOnly ? selectedItemIDs : nil
        Task {
            do {
                guard let data = await ChartPicture.data(for: chart, itemIDs: itemIDs, as: format) else {
                    throw CocoaError(.fileWriteUnknown)
                }
                try data.write(to: destination.url, options: .atomic)
            } catch {
                interchangeError = "The picture couldn't be saved. \(error.localizedDescription)"
            }
        }
    }

    /// Persists the current `zoom`/`rowScale` into the document, so
    /// they're saved with the file and restored the next time it's
    /// opened. Called once per discrete change (a toolbar click, or a
    /// pinch gesture's `onEnded`) rather than on every intermediate
    /// frame, matching how other continuous canvas gestures (drag,
    /// marquee) only commit once, at rest — see `chartBinding`.
    private func commitViewScale() {
        var updated = document.chart
        updated.zoom = zoom
        updated.rowScale = rowScale
        chartBinding.wrappedValue = updated
    }

    /// Routes every chart mutation through explicit, synchronous undo
    /// registration rather than reacting later via `.onChange`. This has
    /// to stay synchronous with the mutation: `UndoManager` only routes a
    /// `registerUndo` call onto the *redo* stack when that call happens
    /// while `isUndoing` is still true, i.e. synchronously inside the
    /// `undo()` call. `.onChange` fires on SwiftUI's next diff/render
    /// pass, by which point `undo()` has already returned — so a mirror
    /// registration made there always lands back on the *undo* stack,
    /// and Undo/Redo just ping-pongs between the last two states instead
    /// of walking back through history.
    private var chartBinding: Binding<ChartModel> {
        Binding(
            get: { document.chart },
            set: { newValue in Self.setChart(newValue, on: document, undoManager: undoManager) }
        )
    }

    /// The whole-document counterpart of `chartBinding`, for the tab
    /// operations that change more than the chart in front.
    private var projectBinding: Binding<ChartProject> {
        Binding(
            get: { document.project },
            set: { newValue in Self.setProject(newValue, on: document, undoManager: undoManager) }
        )
    }

    /// Every mutation in the app funnels through here, which makes this
    /// the one place summary-task invariants need to be kept in sync:
    /// normalize before the equality guard so a summary's derived
    /// start/duration/percent-complete stays consistent with its
    /// children, and no summary ever ends up sitting at or below one of
    /// its own children's rows — no matter which call site (canvas
    /// gesture, inspector binding, AI batch, paste, or undo's own
    /// recursive call) triggered the change.
    private static func setChart(_ newValue: ChartModel, on document: GanttDocument, undoManager: UndoManager?) {
        var normalized = newValue
        normalized.settleDerivedFields()
        normalized.keepInView(since: document.chart)
        guard normalized != document.chart else { return }
        var project = document.project
        project.activeChart = normalized
        project.settleDismissed(since: document.project)
        setProject(project, on: document, undoManager: undoManager)
    }

    /// The one place the document's contents change, whether that's an
    /// edit to the chart in front (via `setChart`) or adding, removing,
    /// renaming, or reordering a tab. Undo restores the whole project
    /// as it was, *including which tab was in front*, so undoing an edit
    /// made on another tab brings that tab back to show what was undone
    /// rather than silently changing a chart that isn't on screen —
    /// Keynote's behaviour when an undo lands on another slide. Merely
    /// switching tabs doesn't come through here and isn't an undo step.
    static func setProject(_ newValue: ChartProject, on document: GanttDocument, undoManager: UndoManager?) {
        let oldValue = document.project
        guard newValue != oldValue else { return }
        let amended = document.amendments.count
        undoManager?.registerUndo(withTarget: document) { target in
            setProject(target.amendments.applied(to: oldValue, since: amended), on: target, undoManager: undoManager)
        }
        document.project = newValue
    }

    private func registerForIntents() {
        let document = document
        let undoManager = undoManager
        OpenCharts.shared.register(id: windowID, document: document, apply: { project, actionName in
            undoManager?.setActionName(actionName)
            Self.setProject(project, on: document, undoManager: undoManager)
        }, select: { itemID in
            selection = .items([itemID])
        })
    }

    /// Only an object selection (not the background or a dependency arrow)
    /// counts as something the print panel's "Selection" option can print.
    private var selectedItemIDs: Set<UUID>? {
        guard case .items(let ids) = selection, !ids.isEmpty else { return nil }
        return ids
    }

    private func printChart() {
        GanttPrinter.printChart(document.chart, selectedItemIDs: selectedItemIDs)
    }

    /// The entire undo story for an AI edit: one `setProject` call, which
    /// is one undo step, however many operations and tabs the assistant's
    /// batch reached. Every tab it changed is normalized as `setChart`
    /// normalizes the one in front. The conversation's own tab stays in
    /// front, so the conversation stays on screen; a tab the reply added
    /// appears in the strip beside it.
    private func applyAIEdit(_ newProject: ChartProject, createdIDs: [UUID]) {
        var project = newProject.settlingChangedSheets(since: document.project)
        project.activeSheetID = document.project.activeSheetID
        undoManager?.setActionName("AI Edit")
        projectBinding.wrappedValue = project
    }

    /// A draggable divider that resizes the palette/chat column while the
    /// chat pane is expanded. Collapsed, the column reverts to its fixed
    /// width and the handle is inert.
    /// The divider between the palettes and the assistant, draggable while
    /// the assistant is open to give it more or less of the column.
    ///
    /// This and the column handles measure their drags in window
    /// coordinates: each handle moves with the size it sets, so a drag
    /// measured from the handle itself read as undone the moment it took
    /// effect, and the size flickered between two values.
    private func chatResizeHandle(maxHeight: Double) -> some View {
        ZStack {
            Divider()
            if chatExpanded {
                Color.clear
                    .frame(height: 6)
                    .contentShape(Rectangle())
                    .onHover { isHovering in
                        if isHovering {
                            PlatformCursor.pushResizeUpDown()
                        } else {
                            PlatformCursor.pop()
                        }
                    }
                    .gesture(
                        DragGesture(minimumDistance: 0, coordinateSpace: .global)
                            .onChanged { value in
                                let start = dragStartSize ?? chatHeight.clamped(to: Self.minimumChatHeight...maxHeight)
                                dragStartSize = start
                                // Dragging up makes the assistant taller.
                                chatHeight = (start - value.translation.height).clamped(to: Self.minimumChatHeight...maxHeight)
                            }
                            .onEnded { _ in dragStartSize = nil }
                    )
            }
        }
        .frame(height: chatExpanded ? 6 : 1)
    }

    private var leftColumnResizeHandle: some View {
        ZStack {
            Divider()
            if chatExpanded {
                Color.clear
                    .frame(width: 6)
                    .contentShape(Rectangle())
                    .onHover { isHovering in
                        if isHovering {
                            PlatformCursor.pushResizeLeftRight()
                        } else {
                            PlatformCursor.pop()
                        }
                    }
                    .gesture(
                        DragGesture(minimumDistance: 0, coordinateSpace: .global)
                            .onChanged { value in
                                let start = dragStartSize ?? leftColumnWidth
                                dragStartSize = start
                                leftColumnWidth = (start + value.translation.width).clamped(to: Self.leftColumnWidthRange)
                            }
                            .onEnded { _ in dragStartSize = nil }
                    )
            }
        }
        .frame(width: 6)
    }

    /// A draggable divider that resizes the inspector column. Dragging it
    /// left grows the inspector (and shrinks the canvas), since the handle
    /// sits on the inspector's leading edge.
    private var inspectorResizeHandle: some View {
        ZStack {
            Divider()
            Color.clear
                .frame(width: 6)
                .contentShape(Rectangle())
                .onHover { isHovering in
                    if isHovering {
                        PlatformCursor.pushResizeLeftRight()
                    } else {
                        PlatformCursor.pop()
                    }
                }
                .gesture(
                    DragGesture(minimumDistance: 0, coordinateSpace: .global)
                        .onChanged { value in
                            let start = dragStartSize ?? inspectorColumnWidth
                            dragStartSize = start
                            inspectorColumnWidth = (start - value.translation.width).clamped(to: Self.inspectorColumnWidthRange)
                        }
                        .onEnded { _ in dragStartSize = nil }
                )
        }
        .frame(width: 6)
    }
}

/// What Spotlight indexes of a chart, so the index is refreshed only when
/// that changes: each schedule item's name and span, and the file.
private struct SpotlightKey: Equatable {
    var items: [String]
    var url: URL?

    init(chart: ChartModel, url: URL?) {
        items = chart.items.filter(ChartItemEntity.isScheduleItem).map { "\($0.id)|\($0.name)|\($0.startDay)|\($0.durationDays)" }
        self.url = url
    }
}

/// Lazily hands out one `AIConversation` per tab (see
/// `ContentView.conversations`). A plain class rather than a dictionary
/// in `@State`, so the first request for a tab's conversation can create
/// it during `body` without mutating view state mid-render.
private final class TabConversations {
    private var byTab: [UUID: AIConversation] = [:]

    func conversation(for tabID: UUID) -> AIConversation {
        if let existing = byTab[tabID] { return existing }
        let created = AIConversation()
        byTab[tabID] = created
        return created
    }
}

private extension Double {
    func clamped(to range: ClosedRange<Double>) -> Double {
        Swift.min(Swift.max(self, range.lowerBound), range.upperBound)
    }
}

#Preview {
    ContentView(document: GanttDocument())
}
