import SwiftUI
import UniformTypeIdentifiers

/// The inspector's tabs, modeled on draw.io's Text/Style/Arrange split.
/// The scheduling primitives swap Arrange for Schedule, since for them
/// position on the canvas *is* the schedule (start date, duration, row)
/// rather than free-form geometry.
enum InspectorTab: String, CaseIterable, Identifiable, Hashable {
    case chart
    case schedule
    case text
    case style
    case arrange

    var id: String { rawValue }

    var title: String {
        switch self {
        case .chart: "Chart"
        case .schedule: "Schedule"
        case .text: "Text"
        case .style: "Style"
        case .arrange: "Arrange"
        }
    }
}

extension PrimitiveKind {
    /// The scheduling primitives (per the spec's own taxonomy: task,
    /// milestone, summary task) as opposed to the decorations, which are
    /// purely graphical and carry no schedule meaning of their own.
    var isScheduleElement: Bool {
        self == .task || self == .milestone || self == .summary
    }

    var inspectorTabs: [InspectorTab] {
        isScheduleElement ? [.schedule, .text, .style] : [.text, .style, .arrange]
    }
}

/// The right-hand pane presenting editable context for the current selection.
struct InspectorView: View {
    @Binding var chart: ChartModel
    @Binding var selection: ChartSelection?
    /// The whole document, for the one thing the inspector edits beyond
    /// the chart in front: a theme choice that reaches every tab while
    /// they're locked together. Nil where there's no document (previews).
    var project: Binding<ChartProject>? = nil

    /// The tab the user last picked, kept here rather than inside the
    /// per-object inspectors so it survives changing the selection — as
    /// with Keynote's format panel, staying on Style while clicking from
    /// object to object. `nil` until the user picks one, and ignored for
    /// a selection whose tab set doesn't offer it (see `InspectorPanel`).
    @State private var preferredTab: InspectorTab?

    init(chart: Binding<ChartModel>, selection: Binding<ChartSelection?>, project: Binding<ChartProject>? = nil,
         initialTab: InspectorTab? = nil) {
        _chart = chart
        _selection = selection
        self.project = project
        _preferredTab = State(initialValue: initialTab)
    }

    var body: some View {
        switch selection {
        case .items(let ids) where ids.count == 1:
            if let id = ids.first, let index = chart.items.firstIndex(where: { $0.id == id }) {
                ItemInspector(chart: $chart, index: index, selection: $selection, project: project?.wrappedValue,
                              preferredTab: $preferredTab)
                    .id(id)
            } else {
                emptyState
            }
        case .items(let ids):
            MultiSelectionInspector(chart: $chart, ids: ids, preferredTab: $preferredTab)
        case .dependency(let id):
            if let dependency = chart.dependencies.first(where: { $0.id == id }) {
                DependencyInspector(chart: $chart, dependency: dependency, selection: $selection)
            } else {
                emptyState
            }
        case .resource(let id):
            if let index = chart.resources.firstIndex(where: { $0.id == id }) {
                ResourceInspector(chart: $chart, index: index, selection: $selection)
                    .id(id)
            } else {
                emptyState
            }
        case .marker(let id):
            if let definition = chart.marker(withID: id) {
                MarkerInspector(chart: $chart, definition: definition, selection: $selection)
                    .id(id)
            } else {
                emptyState
            }
        case .swimlane(let id):
            if let lane = chart.swimlane(withID: id) {
                SwimlaneInspector(chart: $chart, lane: lane, selection: $selection)
                    .id(id)
            } else {
                emptyState
            }
        case .background:
            ChartInspector(chart: $chart, project: project, preferredTab: $preferredTab, selection: $selection)
        case nil:
            emptyState
        }
    }

    private var emptyState: some View {
        ContentUnavailableView(
            "No Selection",
            systemImage: "cursorarrow.click",
            description: Text("Select an object or arrow on the chart to edit it.")
        )
    }

}

// MARK: - Keynote-style panel chrome

/// Keynote's format-panel metrics: flat, tightly-packed rows on the
/// panel's own background, separated by inset hairlines, rather than
/// SwiftUI's rounded `Form` cards.
private enum PanelMetrics {
    static let horizontalInset: CGFloat = 12
    static let groupSpacing: CGFloat = 8
    static let groupPadding: CGFloat = 11
    /// Wide enough for "1730" or "-180" but no wider — the inspector
    /// column is only 210pt at its narrowest.
    static let fieldWidth: CGFloat = 52
    /// Keeps popup buttons from eating the whole row width.
    static let controlWidth: CGFloat = 132
}

/// One group of related controls, closed by an inset hairline — the unit
/// Keynote's format panel is built from (Size, Position, Rotate, …).
private struct InspectorGroup<Content: View>: View {
    private let title: String?
    private let content: Content

    init(_ title: String? = nil, @ViewBuilder content: () -> Content) {
        self.title = title
        self.content = content()
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            VStack(alignment: .leading, spacing: PanelMetrics.groupSpacing) {
                if let title {
                    Text(title)
                        .font(.subheadline.weight(.medium))
                }
                content
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(.horizontal, PanelMetrics.horizontalInset)
            .padding(.vertical, PanelMetrics.groupPadding)

            Divider()
                .padding(.horizontal, PanelMetrics.horizontalInset)
        }
    }
}

/// A label on the left, its control on the right: the panel's default row.
private struct InspectorRow<Control: View>: View {
    private let label: String
    private let control: Control

    init(_ label: String, @ViewBuilder control: () -> Control) {
        self.label = label
        self.control = control()
    }

    var body: some View {
        HStack(spacing: 6) {
            Text(label)
                .font(.subheadline)
                .lineLimit(1)
            Spacer(minLength: 4)
            control
        }
    }
}

/// A numeric field with its stepper, as used throughout Keynote's Arrange
/// tab — typing an exact value is often faster than nudging a slider to
/// it. Out-of-range entries are clamped rather than rejected.
private struct InspectorNumberField: View {
    @Binding var value: Double
    let range: ClosedRange<Double>
    var step: Double = 1
    /// Short suffix drawn after the field ("%", "°"); longer units read
    /// better in the row's own label, e.g. "Duration (days)".
    var unit: String = ""
    /// Maximum fraction digits, so a whole number still reads as "3"
    /// rather than "3.0".
    var decimals: Int = 0

    private var clamped: Binding<Double> {
        Binding(
            get: { value },
            set: { value = min(max($0, range.lowerBound), range.upperBound) }
        )
    }

    var body: some View {
        HStack(spacing: 2) {
            TextField(
                "",
                value: clamped,
                format: .number.precision(.fractionLength(0...decimals))
            )
            .textFieldStyle(.roundedBorder)
            .multilineTextAlignment(.trailing)
            .frame(width: PanelMetrics.fieldWidth)
            if !unit.isEmpty {
                Text(unit)
                    .font(.subheadline)
                    .foregroundStyle(.secondary)
            }
            Stepper("", value: clamped, in: range, step: step)
                .labelsHidden()
        }
    }
}

/// A slider paired with the same numeric field, Keynote's Opacity
/// control: drag for feel, type for precision.
private struct InspectorSliderRow: View {
    @Binding var value: Double
    let range: ClosedRange<Double>
    var step: Double = 1
    var unit: String = ""
    var decimals: Int = 0

    var body: some View {
        HStack(spacing: 6) {
            Slider(value: $value, in: range)
            InspectorNumberField(value: $value, range: range, step: step, unit: unit, decimals: decimals)
        }
    }
}

/// A numeric field captioned underneath, the form Keynote's paired
/// Width/Height and X/Y fields take. The caption carries the unit, which
/// keeps it out of the (narrow) field itself.
private struct InspectorFieldColumn: View {
    let caption: String
    @Binding var value: Double
    let range: ClosedRange<Double>
    var step: Double = 1
    var decimals: Int = 0

    var body: some View {
        VStack(spacing: 2) {
            InspectorNumberField(value: $value, range: range, step: step, decimals: decimals)
            Text(caption)
                .font(.caption)
                .foregroundStyle(.secondary)
                .lineLimit(1)
        }
    }
}

/// Keynote's Shape Styles grid, pared down to the one style attribute a
/// Gantlett object actually has: its color. The swatches are the chart
/// theme's palette, and picking one stores the slot rather than the RGB,
/// so the object follows the theme when it changes (see `ChartTheme`).
/// Beneath them, whether the object follows its theme, and a way back
/// to it. The freeform color well below still covers everything else.
private struct ShapeStyleGrid: View {
    let theme: ChartTheme
    /// The selection's shared colour reference and colour, if it has one,
    /// so the matching swatch can show a selection ring.
    let current: (reference: ThemeColor, color: ItemColor)?
    /// Why the object is the colour it is, when a colour rule decides it
    /// ("Coloured by status", "Phase colour") rather than the theme.
    var ruleCaption: String? = nil
    let apply: (ThemeColor) -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 6), count: 4), spacing: 6) {
                ForEach(Array(theme.palette.enumerated()), id: \.offset) { slot, preset in
                    Button {
                        apply(.palette(slot))
                    } label: {
                        RoundedRectangle(cornerRadius: 5)
                            .fill(preset.color)
                            .frame(height: 28)
                            .overlay {
                                Text("Text")
                                    .font(.caption2.weight(.semibold))
                                    .foregroundStyle(preset.contrastingLabel.color)
                            }
                            .overlay {
                                RoundedRectangle(cornerRadius: 5)
                                    .strokeBorder(.tint, lineWidth: isCurrent(slot) ? 2.5 : 0)
                            }
                    }
                    .buttonStyle(.plain)
                    .help("Palette colour \(slot + 1)")
                }
            }
            HStack {
                Text(caption)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Spacer()
                Button("Reset to Theme") { apply(.kindDefault) }
                    .controlSize(.small)
                    .disabled(current?.reference == .kindDefault)
            }
        }
    }

    private var caption: String {
        if let ruleCaption { return ruleCaption }
        return switch current?.reference {
        case .kindDefault: "Theme default"
        case .palette(let slot): "Palette colour \(slot + 1)"
        case .custom: "Custom"
        case nil: "Mixed"
        }
    }

    /// A custom colour that happens to equal a swatch shows it too.
    /// Opacity is ignored: a translucent red object is still red.
    private func isCurrent(_ slot: Int) -> Bool {
        guard let current else { return false }
        if case .palette(let chosen) = current.reference { return chosen == slot }
        return current.reference == .custom && theme.palette[slot].matchesRGB(current.color, tolerance: 0.02)
    }
}

/// The shared chrome for every tabbed inspector surface: a full-width
/// segmented tab picker pinned to the top (as in Keynote), a caption
/// naming what's selected, and the active tab's groups scrolling below.
private struct InspectorPanel<Content: View>: View {
    let subtitle: String
    let tabs: [InspectorTab]
    @Binding var preferredTab: InspectorTab?
    @ViewBuilder let content: (InspectorTab) -> Content

    /// The user's last pick, but only when this selection actually offers
    /// it — a task has no Arrange tab, a text box no Schedule tab — so
    /// clicking between the two kinds lands on a sensible tab instead of
    /// an empty one.
    private var activeTab: InspectorTab {
        if let preferredTab, tabs.contains(preferredTab) { return preferredTab }
        return tabs.first ?? .style
    }

    var body: some View {
        VStack(spacing: 0) {
            Picker("Tab", selection: Binding(get: { activeTab }, set: { preferredTab = $0 })) {
                ForEach(tabs) { tab in
                    Text(tab.title).tag(tab)
                }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            // The inspector column is deliberately slender (210–340pt),
            // where a regular-size segmented control's intrinsic width
            // overflows and clips its end segments.
            .controlSize(.small)
            .padding(.horizontal, 8)
            .padding(.top, 8)
            .padding(.bottom, 7)

            Divider()

            ScrollView {
                VStack(alignment: .leading, spacing: 0) {
                    HStack {
                        Text(subtitle)
                            .font(.caption)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                        Spacer(minLength: 0)
                    }
                    .padding(.horizontal, PanelMetrics.horizontalInset)
                    .padding(.top, 7)
                    .padding(.bottom, 3)

                    content(activeTab)
                }
            }
        }
    }
}

// MARK: - Multi-selection editing

/// Editing surface for two or more selected objects: recolor everything at
/// once, plus a drawing-program-style alignment/sizing toolset.
private struct MultiSelectionInspector: View {
    @Binding var chart: ChartModel
    let ids: Set<UUID>
    @Binding var preferredTab: InspectorTab?
    @Environment(\.undoManager) private var undoManager

    var body: some View {
        // No Text or Schedule tab: per the spec's inspector rules, only
        // settings common across a mixed selection are exposed, which
        // rules out per-item text and each kind's own schedule fields.
        InspectorPanel(
            subtitle: "\(ids.count) objects selected",
            tabs: [.style, .arrange],
            preferredTab: $preferredTab
        ) { tab in
            switch tab {
            case .style:
                styleGroups
            default:
                arrangeGroups
            }
        }
    }

    @ViewBuilder
    private var styleGroups: some View {
        InspectorGroup("Shape Styles") {
            ShapeStyleGrid(theme: chart.theme, current: sharedColor) { reference in
                undoManager?.setActionName("Recolor Objects")
                for id in ids { chart.setColor(reference, for: id) }
            }
        }

        InspectorGroup {
            InspectorRow("Color") {
                ColorPicker("", selection: colorBinding, supportsOpacity: false)
                    .labelsHidden()
            }
        }

        InspectorGroup("Opacity") {
            InspectorSliderRow(value: percentOpacityBinding, range: 0...100, unit: "%")
        }

        InspectorGroup {
            Text("Select a single object to edit its text, schedule, and other per-object properties.")
                .font(.caption)
                .foregroundStyle(.secondary)
        }
    }

    @ViewBuilder
    private var arrangeGroups: some View {
        InspectorGroup("Align") {
            HStack(spacing: 6) {
                alignButton("Left", "align.horizontal.left") { runAligned("Align Left") { $0.alignHorizontally(.left, ids: ids) } }
                alignButton("Center", "align.horizontal.center") { runAligned("Align Center") { $0.alignHorizontally(.center, ids: ids) } }
                alignButton("Right", "align.horizontal.right") { runAligned("Align Right") { $0.alignHorizontally(.right, ids: ids) } }
            }
            HStack(spacing: 6) {
                alignButton("Top", "align.vertical.top") { runAligned("Align Top") { $0.alignVertically(.top, ids: ids) } }
                alignButton("Middle", "align.vertical.center") { runAligned("Align Middle") { $0.alignVertically(.center, ids: ids) } }
                alignButton("Bottom", "align.vertical.bottom") { runAligned("Align Bottom") { $0.alignVertically(.bottom, ids: ids) } }
            }
        }

        if ids.count >= 3 {
            InspectorGroup("Distribute") {
                HStack(spacing: 6) {
                    Button("Horizontally") { run(.distributeHorizontally(ids)) }
                        .frame(maxWidth: .infinity)
                    Button("Vertically") { run(.distributeVertically(ids)) }
                        .frame(maxWidth: .infinity)
                }
            }
        }

        InspectorGroup("Size") {
            HStack(spacing: 6) {
                Button("Match Width") { runAligned("Match Width") { $0.matchWidth(ids: ids) } }
                    .frame(maxWidth: .infinity)
                Button("Match Height") { runAligned("Match Height") { $0.matchHeight(ids: ids) } }
                    .frame(maxWidth: .infinity)
            }
        }

        if ids.count > 1 {
            InspectorGroup {
                Button("Group as Summary Task") {
                    undoManager?.setActionName("Group Objects")
                    _ = chart.groupIntoSummary(ids: ids)
                }
                .frame(maxWidth: .infinity)
            }
        }
    }

    private func alignButton(_ title: String, _ systemImage: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            VStack(spacing: 3) {
                Image(systemName: systemImage)
                Text(title).font(.caption2)
            }
            .frame(maxWidth: .infinity)
        }
    }

    private func runAligned(_ actionName: String, _ operation: (inout ChartModel) -> Void) {
        undoManager?.setActionName(actionName)
        operation(&chart)
    }

    /// Commits a `ChartCommand` as one undoable step under its own name,
    /// or does nothing when it had nothing to change.
    private func run(_ command: ChartCommand) {
        guard let result = command.run(on: chart) else { return }
        undoManager?.setActionName(result.actionName)
        chart = result.chart
    }

    /// The selection's colour reference and colour when every member
    /// shares them, for the Shape Styles grid.
    private var sharedColor: (reference: ThemeColor, color: ItemColor)? {
        let members = ids.compactMap { chart.item(withID: $0) }
        guard let first = members.first,
              members.allSatisfy({ $0.themeColor == first.themeColor && $0.color.matchesRGB(first.color) })
        else { return nil }
        return (first.themeColor, first.color)
    }

    private var colorBinding: Binding<Color> {
        Binding(
            get: {
                guard let firstID = ids.first, let item = chart.item(withID: firstID) else { return .blue }
                return item.color.color.opacity(1)
            },
            set: { newValue in
                undoManager?.setActionName("Recolor Objects")
                for id in ids {
                    chart.setColor(.custom, custom: ItemColor(color: newValue), for: id)
                }
            }
        )
    }

    /// The stored `opacity` (0 = fully transparent, 1 = fully opaque)
    /// scaled to the 0–100 the panel's field and slider read in.
    private var percentOpacityBinding: Binding<Double> {
        Binding(
            get: {
                guard let firstID = ids.first, let item = chart.item(withID: firstID) else { return 100 }
                return item.color.opacity * 100
            },
            set: { newValue in
                undoManager?.setActionName("Adjust Opacity")
                for id in ids {
                    guard let index = chart.items.firstIndex(where: { $0.id == id }) else { continue }
                    chart.items[index].color.opacity = newValue / 100
                }
            }
        )
    }
}

// MARK: - Item editing

private struct ItemInspector: View {
    @Binding var chart: ChartModel
    let index: Int
    @Binding var selection: ChartSelection?
    /// Read only, for what the object stands for elsewhere.
    var project: ChartProject?
    @Binding var preferredTab: InspectorTab?
    @Environment(\.undoManager) private var undoManager

    @State private var notesDraft: String = ""
    @FocusState private var isNotesFocused: Bool

    private var item: GanttItem { chart.items[index] }

    var body: some View {
        // `index` is captured once when this view is constructed; it can
        // go stale for one transitional render when the inspected item is
        // deleted (chart.items shrinks, InspectorView hasn't swapped this
        // view out for the empty state yet). Guard against indexing past
        // the end rather than crashing.
        if chart.items.indices.contains(index) {
            panel
        } else {
            EmptyView()
        }
    }

    private var panel: some View {
        InspectorPanel(
            subtitle: item.kind.displayName,
            tabs: item.kind.inspectorTabs,
            preferredTab: $preferredTab
        ) { tab in
            switch tab {
            case .schedule: scheduleGroups
            case .text: textGroups
            case .style: styleGroups
            case .arrange, .chart: arrangeGroups
            }
            // Lock is last before Delete: rarely needed, so it shouldn't come before
            // what's edited most.
            if tab == .schedule { gitLabGroup }
            if tab == .schedule || tab == .arrange || tab == .chart { lockGroup }
            // Deleting the object isn't a property of any one tab, so it
            // stays reachable from all of them.
            deleteGroup
        }
    }

    // MARK: Schedule tab

    /// Everything that places the object in time and in the chart's
    /// hierarchy. Only shown for the scheduling primitives; the
    /// decorations put their (purely geometric) position in Arrange.
    @ViewBuilder
    private var scheduleGroups: some View {
        InspectorGroup("Dates") {
            if item.kind == .summary {
                // Derived from this summary's children by
                // `ChartModel.recomputeSummarySpans()` — not directly
                // editable, so shown read-only instead of a picker.
                InspectorRow("Start") { dateReadout(item.startDay) }
                InspectorRow("Finish") { dateReadout(ChartModel.lastDayWorked(start: item.startDay, end: item.endDay)) }
            } else {
                InspectorRow("Start") {
                    DatePicker("", selection: startDateBinding, displayedComponents: .date)
                        .labelsHidden()
                }
            }
            if item.kind == .task {
                if item.isEffortDriven {
                    // Derived from the allocated hours and the resources
                    // working on them (see the Resources group below),
                    // exactly as a summary's span is derived from its
                    // children — so it's a readout, not a field.
                    InspectorRow("Duration (days)") {
                        Text("\(Int(item.durationDays.rounded()))")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                    }
                } else if item.isWorkingDayTask {
                    // Working days, the weekends and holidays inside it
                    // stretching its calendar span.
                    InspectorRow("Duration") {
                        InspectorNumberField(value: durationBinding, range: 1...730)
                    }
                    let calendarDays = Int(item.durationDays.rounded())
                    Text("working days · \(calendarDays) calendar \(calendarDays == 1 ? "day" : "days")")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                } else {
                    InspectorRow("Duration (days)") {
                        InspectorNumberField(value: durationBinding, range: 1...730)
                    }
                }
                InspectorRow("Finish") { dateReadout(ChartModel.lastDayWorked(start: item.startDay, end: item.endDay)) }
            }
            if item.isConnectable {
                InspectorRow("Slack") { slackReadout }
            }
        }
        .disabled(item.isLocked)

        if item.kind.canRepeat {
            repeatGroup
        }

        if item.kind.canHaveDeadline {
            deadlineGroup
        }

        if item.kind.canBaseline {
            baselineGroup
        }

        if ChartModel.canCarryMarkers(item.kind) {
            InspectorGroup("Markers") {
                if chart.markers.isEmpty {
                    Text("No markers yet. Add one in the Markers palette, then drag it onto a bar.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                } else {
                    ForEach(chart.markers) { definition in
                        MarkerValueEditor(chart: $chart, itemID: item.id, definition: definition)
                    }
                }
            }
        }

        if item.kind == .task {
            resourceGroups
        }

        if item.kind == .task {
            InspectorGroup("Progress") {
                InspectorSliderRow(value: percentCompleteBinding, range: 0...100, unit: "%")
            }
        } else if item.kind == .summary {
            InspectorGroup("Progress") {
                // Duration-weighted rollup of this summary's children
                // (see `ChartModel.recomputeSummarySpans`); read-only.
                Text("\(Int(item.percentComplete.rounded()))% complete, rolled up from children")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
        }

        InspectorGroup("Placement") {
            if item.kind == .summary {
                // Always normalized to exactly one row above its
                // topmost child by `ChartModel.enforceSummaryRowOrdering()`
                // — not independently settable, same as Start/Finish.
                InspectorRow("Row") {
                    Text("\(item.row + 1)")
                        .font(.subheadline)
                        .foregroundStyle(.secondary)
                }
            } else {
                InspectorRow("Row") {
                    InspectorNumberField(value: rowBinding, range: 1...501)
                }
            }
            if isNestable {
                InspectorRow("Parent") { parentPicker }
            }
            if item.kind.canShowOnTimeline {
                InspectorRow("Timeline") {
                    Toggle("Show", isOn: showsOnTimelineBinding)
                }
            }
        }
        .disabled(item.isLocked)

        if item.kind == .summary {
            InspectorGroup {
                Button("Ungroup") {
                    undoManager?.setActionName("Ungroup Summary Task")
                    let childIDs = Set(chart.children(of: item.id).map(\.id))
                    chart.ungroupSummary(id: item.id)
                    selection = childIDs.isEmpty ? nil : .items(childIDs)
                }
                .frame(maxWidth: .infinity)
            }
        }
    }

    // MARK: Resources (Schedule tab, tasks only)

    /// Who's working on this task, and — via its allocated hours —
    /// whether that allocation is what decides how long it takes. Only
    /// shown for tasks: a milestone has no work in it, and a summary's
    /// span comes from its children (see
    /// `ChartModel.canAllocateResources(to:)`).
    @ViewBuilder
    private var resourceGroups: some View {
        InspectorGroup("Resources") {
            if allocatedResources.isEmpty {
                Text(chart.resources.isEmpty
                     ? "No resources exist yet. Add one in the Resources palette on the left."
                     : "Nobody allocated. Drag a resource onto the bar, or add one below.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else {
                ForEach(allocatedResources) { resource in
                    HStack(spacing: 8) {
                        ResourceBadge(resource: resource, diameter: 20)
                        VStack(alignment: .leading, spacing: 0) {
                            Text(resource.name)
                                .font(.subheadline)
                                .lineLimit(1)
                            Text("\(Int((resource.availability * 100).rounded()))% · \(resource.workCalendar.shortDescription)")
                                .font(.caption2)
                                .foregroundStyle(.secondary)
                                .lineLimit(1)
                        }
                        Spacer(minLength: 0)
                        Button {
                            undoManager?.setActionName("Remove \(resource.name)")
                            chart.deallocate(resourceID: resource.id, from: item.id)
                        } label: {
                            Image(systemName: "minus.circle")
                        }
                        .buttonStyle(.borderless)
                        .help("Remove \(resource.name) from this task")
                        .accessibilityLabel("Remove \(resource.name)")
                    }
                }
            }

            if !unallocatedResources.isEmpty {
                Menu("Add Resource") {
                    ForEach(unallocatedResources) { resource in
                        Button(resource.name) {
                            undoManager?.setActionName("Allocate \(resource.name)")
                            chart.allocate(resourceID: resource.id, to: item.id)
                        }
                    }
                }
                .frame(maxWidth: .infinity)
            }
        }

        InspectorGroup("Effort") {
            Toggle("Duration from hours of work", isOn: effortDrivenBinding)
                .font(.subheadline)
            if item.isEffortDriven {
                InspectorRow("Hours of Work") {
                    InspectorNumberField(value: allocatedHoursBinding, range: 1...100_000, step: 4)
                }
                Text(effortExplanation)
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else {
                Text("Turn this on to size the task from the work in it: the hours divided by what the allocated resources deliver in a day, spread over their working days.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
        }
    }

    /// The arithmetic actually used, spelled out — so a duration that
    /// looks longer than "hours ÷ capacity" reads as the weekend it is
    /// rather than a miscalculation.
    private var effortExplanation: String {
        let daily = chart.dailyEffortHours(for: item)
        let capacity = daily.formatted(.number.precision(.fractionLength(0...1)))
        let workingDays = chart.workingDayCount(for: item)
        let who = allocatedResources.isEmpty ? "one assumed full-time resource" : "\(allocatedResources.count) resource\(allocatedResources.count == 1 ? "" : "s")"
        return "\(capacity) h/day from \(who) · \(workingDays) working day\(workingDays == 1 ? "" : "s") across \(Int(item.durationDays.rounded())) calendar days."
    }

    private var allocatedResources: [Resource] {
        chart.assignedResources(for: item)
    }

    private var unallocatedResources: [Resource] {
        chart.resources.filter { !item.resourceIDs.contains($0.id) }
    }

    /// Flipping this on seeds the hours from the work the current span
    /// already implies (see `ChartModel.equivalentAllocatedHours`), so
    /// the number starts out describing this task rather than arriving
    /// from nowhere; flipping it off clears the hours, handing the
    /// duration back to the field above at whatever length it reached.
    private var effortDrivenBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].isEffortDriven },
            set: { newValue in
                undoManager?.setActionName(newValue ? "Use Hours of Work" : "Set Duration Directly")
                if newValue {
                    chart.items[index].allocatedHours = chart.equivalentAllocatedHours(for: chart.items[index])
                } else {
                    let workingDays = chart.workingDayCount(for: chart.items[index])
                    chart.items[index].allocatedHours = nil
                    if chart.items[index].isWorkingDayTask { chart.items[index].workDays = max(1, workingDays) }
                }
            }
        )
    }

    private var allocatedHoursBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].allocatedHours ?? chart.equivalentAllocatedHours(for: chart.items[index]) },
            set: { newValue in
                undoManager?.setActionName("Edit Hours of Work")
                chart.items[index].allocatedHours = max(1, newValue)
            }
        )
    }

    // MARK: Text tab

    /// The object's own words: its label, the type it's set in, how that
    /// text sits inside the shape, and the free-form notes attached to it.
    @ViewBuilder
    private var textGroups: some View {
        InspectorGroup(isMultiLineKind ? "Text" : "Name") {
            if isMultiLineKind {
                TextField("Text", text: nameBinding, axis: .vertical)
                    .textFieldStyle(.roundedBorder)
                    .lineLimit(2...8)
            } else {
                TextField("Name", text: nameBinding)
                    .textFieldStyle(.roundedBorder)
            }
            if item.kind.hasLabelPlacement {
                InspectorRow("Label") {
                    Picker("", selection: labelPositionBinding) {
                        ForEach(LabelPosition.allCases) { position in
                            Text(position == .automatic ? "Automatic (\(automaticLabelSpot))" : position.displayName)
                                .tag(position)
                        }
                    }
                    .labelsHidden()
                    .frame(width: PanelMetrics.controlWidth)
                }
            }
        }

        // A box's name isn't drawn (see docs/spec/boxes.md), so it has no
        // type to set.
        if item.kind.drawsLabel {
            InspectorGroup("Font") {
                Picker("", selection: fontFamilyBinding) {
                    Text("System Font").tag("")
                    Divider()
                    ForEach(Self.fontFamilies, id: \.self) { family in
                        Text(family).tag(family)
                    }
                }
                .labelsHidden()

                HStack(spacing: 6) {
                    Picker("", selection: fontWeightBinding) {
                        ForEach(TextWeight.allCases) { weight in
                            Text(weight.displayName).tag(weight)
                        }
                    }
                    .labelsHidden()
                    InspectorNumberField(value: fontSizeBinding, range: 5...200)
                }

                // Keynote's B / I / U / S row. Bold is the same setting as
                // the typeface picker above (it swaps between Bold and
                // Regular), which is why it lights up for any bold-ish
                // weight rather than tracking a separate flag.
                HStack(spacing: 4) {
                    styleToggle("bold", "Bold", isOn: boldBinding)
                    styleToggle("italic", "Italic", isOn: italicBinding)
                    styleToggle("underline", "Underline", isOn: underlineBinding)
                    styleToggle("strikethrough", "Strikethrough", isOn: strikethroughBinding)
                }

                InspectorRow("Text Color") {
                    ColorPicker("", selection: textColorBinding, supportsOpacity: false)
                        .labelsHidden()
                }
            }

            InspectorGroup("Alignment") {
                // Unlabeled full-width icon rows, as in Keynote's Text tab —
                // the icons say what they do. Buttons rather than a
                // segmented `Picker` because a segmented control keeps its
                // intrinsic width instead of filling the panel.
                HStack(spacing: 4) {
                    alignToggle("text.alignleft", "Align Left", .leading)
                    alignToggle("text.aligncenter", "Center", .center)
                    alignToggle("text.alignright", "Align Right", .trailing)
                }
                .disabled(!isMultiLineKind)
                if isMultiLineKind {
                    HStack(spacing: 4) {
                        positionToggle("align.vertical.top", "Align Top", .top)
                        positionToggle("align.vertical.center", "Align Middle", .center)
                        positionToggle("align.vertical.bottom", "Align Bottom", .bottom)
                    }
                } else {
                    // Only the callout and text box hold a text *block*;
                    // every other kind's label is a single line whose
                    // position is fixed by the shape it belongs to.
                    Text("Only callouts and text boxes can realign their text.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }

            if isMultiLineKind {
                InspectorGroup("Spacing") {
                    InspectorRow("Line Spacing") {
                        InspectorNumberField(value: lineSpacingBinding, range: 0.75...3, step: 0.1, decimals: 2)
                    }
                }
            }
        }

        InspectorGroup("Notes") {
            TextEditor(text: $notesDraft)
                .font(.body)
                .scrollContentBackground(.hidden)
                .padding(4)
                .frame(minHeight: 80)
                .background {
                    RoundedRectangle(cornerRadius: 5)
                        .fill(.background)
                        .stroke(.separator)
                }
                .focused($isNotesFocused)
                .onAppear { notesDraft = item.notes }
                .onChange(of: isNotesFocused) { _, focused in
                    if !focused { commitNotes() }
                }
                .onDisappear { commitNotes() }
        }
    }

    // MARK: Style tab

    /// How the object is painted.
    @ViewBuilder
    private var styleGroups: some View {
        InspectorGroup("Shape Styles") {
            ShapeStyleGrid(theme: chart.theme, current: swatchCurrent, ruleCaption: ruleCaption) { reference in
                undoManager?.setActionName("Recolor \(item.kind.displayName)")
                chart.setColor(reference, for: item.id)
            }
        }

        InspectorGroup {
            InspectorRow("Color") {
                ColorPicker("", selection: colorBinding, supportsOpacity: false)
                    .labelsHidden()
            }
        }

        if item.kind == .box {
            InspectorGroup("Fill") {
                Toggle("Fill", isOn: filledBinding)
                    .font(.subheadline)
                if !item.isFilled {
                    Text("Outline only. What it frames stays clickable through it.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
        }

        // Opacity fades only a box's fill, so an unfilled box has none.
        if item.kind != .box || item.isFilled {
            InspectorGroup("Opacity") {
                InspectorSliderRow(value: percentOpacityBinding, range: 0...100, unit: "%")
            }
        }

        if item.kind == .arrow {
            InspectorGroup("Line") {
                InspectorRow("Weight") {
                    InspectorSliderRow(value: lineWeightBinding, range: 0.5...12, unit: "pt")
                }
            }
        }

        if item.kind == .box {
            // Opacity above fades only a box's fill, so its outline still
            // frames the region at 0% (see docs/spec/boxes.md).
            InspectorGroup("Outline") {
                InspectorRow("Weight") {
                    InspectorSliderRow(value: lineWeightBinding, range: 0...12, unit: "pt")
                }
            }

            if item.isFilled {
                InspectorGroup("Gradient") {
                    Toggle("Gradient fill", isOn: gradientEnabledBinding)
                        .font(.subheadline)
                    if item.gradient != nil {
                        InspectorRow("End Color") {
                            ColorPicker("", selection: gradientColorBinding, supportsOpacity: false)
                                .labelsHidden()
                        }
                        InspectorRow("Angle") {
                            InspectorSliderRow(value: gradientAngleBinding, range: 0...360, unit: "°")
                        }
                    }
                }
            }
        }

        if item.kind.isScheduleElement {
            // A scheduling primitive's geometry is its schedule, so it
            // has no Arrange tab; the one thing left to size is this
            // uniform multiplier on how heavy the bar/diamond is drawn,
            // which reads as a style choice rather than a schedule one.
            InspectorGroup("Size") {
                InspectorSliderRow(value: percentSizeScaleBinding, range: 50...160, unit: "%")
            }
        }
    }

    // MARK: Arrange tab

    /// Geometry for the decorations: where they sit and how big they are.
    @ViewBuilder
    private var arrangeGroups: some View {
        InspectorGroup("Position") {
            if item.kind != .separator {
                // A separator always spans the chart's full width, so it
                // has no position in time of its own.
                InspectorRow("Start") {
                    DatePicker("", selection: startDateBinding, displayedComponents: .date)
                        .labelsHidden()
                }
            }
            if item.kind != .timeBar {
                InspectorRow("Row") {
                    InspectorNumberField(value: rowBinding, range: 1...501)
                }
            }
            if isNestable {
                InspectorRow("Parent") { parentPicker }
            }
        }
        .disabled(item.isLocked)

        if item.kind != .timeBar {
            // A time bar spans the full chart height and derives its
            // width from the day column, so it has nothing to size.
            InspectorGroup("Size") {
                if item.kind == .textBox || item.kind == .callout {
                    // Paired fields under their captions, as in
                    // Keynote's Arrange tab. Width is in points, not
                    // days (see `GanttItem.widthPoints`): a text box's
                    // or callout's width doesn't represent a span of
                    // time, so — unlike a task's Duration — it isn't
                    // tied to the project's date scale at all. Height is
                    // in rows and, not being row-locked, has no
                    // meaningful upper bound (see `GanttItem.heightRows`).
                    HStack(spacing: 8) {
                        InspectorFieldColumn(caption: "Width (pt)", value: widthPointsBinding,
                                             range: 40...2000, step: 10)
                        InspectorFieldColumn(caption: "Height (rows)", value: heightRowsBinding,
                                             range: 0.3...60, step: 0.5, decimals: 1)
                    }
                } else if item.kind == .box {
                    // Days and whole rows, the units a box frames the
                    // chart in, rather than a text box's points.
                    HStack(spacing: 8) {
                        InspectorFieldColumn(caption: "Duration (days)", value: durationBinding,
                                             range: 1...3650, step: 1)
                        InspectorFieldColumn(caption: "Height (rows)", value: boxHeightRowsBinding,
                                             range: 1...60, step: 1)
                    }
                } else if item.kind == .text {
                    InspectorRow("Height (rows)") {
                        InspectorNumberField(value: heightRowsBinding, range: 0.3...60, step: 0.5, decimals: 1)
                    }
                } else {
                    InspectorSliderRow(value: percentSizeScaleBinding, range: 50...160, unit: "%")
                }
            }
            .disabled(item.isLocked)
        }

        if item.kind == .text {
            InspectorGroup("Rotate") {
                InspectorSliderRow(value: rotationBinding, range: -180...180, unit: "°")
            }
            .disabled(item.isLocked)
        }
    }

    // MARK: Shared controls

    /// The installed font families, gathered once: the list runs to
    /// hundreds of entries and never changes while the app is running.
    private static let fontFamilies: [String] = PlatformFonts.availableFamilies

    /// Only the callout and text box lay their label out as a wrapped,
    /// realignable block of text; every other kind draws a single line.
    private var isMultiLineKind: Bool {
        item.kind == .callout || item.kind == .textBox
    }

    /// One of Keynote's B / I / U / S buttons.
    private func styleToggle(_ symbol: String, _ help: String, isOn: Binding<Bool>) -> some View {
        Toggle(isOn: isOn) {
            Image(systemName: symbol)
                .frame(maxWidth: .infinity)
        }
        .toggleStyle(.button)
        .help(help)
        .accessibilityLabel(help)
    }

    /// One choice in the horizontal text-alignment row. Re-picking the
    /// current alignment is a no-op rather than clearing it, so the row
    /// behaves like the radio group it looks like.
    private func alignToggle(_ symbol: String, _ help: String, _ value: HorizontalTextAlign) -> some View {
        styleToggle(symbol, help, isOn: Binding(
            get: { horizontalTextAlignBinding.wrappedValue == value },
            set: { isOn in if isOn { horizontalTextAlignBinding.wrappedValue = value } }
        ))
    }

    /// The same, for where the text block sits vertically in the shape.
    private func positionToggle(_ symbol: String, _ help: String, _ value: VerticalTextAlign) -> some View {
        styleToggle(symbol, help, isOn: Binding(
            get: { verticalTextAlignBinding.wrappedValue == value },
            set: { isOn in if isOn { verticalTextAlignBinding.wrappedValue = value } }
        ))
    }

    /// How often this happens, and until when. The dates above are the
    /// first occurrence's.
    private var repeatGroup: some View {
        InspectorGroup("Repeat") {
            InspectorRow("Repeats") {
                Picker("", selection: repeatUnitBinding) {
                    Text("Never").tag(Recurrence.Unit?.none)
                    Text("Daily").tag(Recurrence.Unit?.some(.days))
                    Text("Weekly").tag(Recurrence.Unit?.some(.weeks))
                    Text("Monthly").tag(Recurrence.Unit?.some(.months))
                }
                .labelsHidden()
                .fixedSize()
            }
            if let rule = item.activeRecurrence {
                InspectorRow("Every (\(rule.unit.rawValue))") {
                    InspectorNumberField(value: Binding(get: { Double(rule.every) }, set: { changeRepeat(every: Int($0.rounded())) }),
                                         range: Double(Recurrence.everyRange.lowerBound)...Double(Recurrence.everyRange.upperBound))
                }
                if rule.unit == .months {
                    InspectorRow("On") {
                        Picker("", selection: Binding(get: { rule.byWeekday }, set: { changeRepeat(byWeekday: $0) })) {
                            Text(monthDayName).tag(false)
                            Text(monthWeekdayName).tag(true)
                        }
                        .labelsHidden()
                        .fixedSize()
                    }
                }
                InspectorRow("Ends") {
                    Picker("", selection: repeatEndsByCountBinding(rule)) {
                        Text("On Date").tag(false)
                        Text("After").tag(true)
                    }
                    .labelsHidden()
                    .fixedSize()
                }
                switch rule.end {
                case .until(let date):
                    InspectorRow("Date") {
                        DatePicker("", selection: Binding(get: { date }, set: { newValue in
                            guard !Calendar.current.isDate(newValue, inSameDayAs: date) else { return }
                            changeRepeat(end: .until(newValue))
                        }), displayedComponents: .date)
                        .labelsHidden()
                    }
                case .times(let count):
                    InspectorRow("Times") {
                        InspectorNumberField(value: Binding(get: { Double(count) }, set: { changeRepeat(end: .times(Int($0.rounded()))) }),
                                             range: 1...Double(Recurrence.limit))
                    }
                }
                let series = chart.occurrences(of: item)
                if series.count > 1, let last = series.last {
                    Text("\(series.count) times, the last on \(chart.date(forDay: last.startDay).formatted(.dateTime.day().month().year()))")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                } else {
                    Text("Ends before it can repeat.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                Button("Separate Occurrences") {
                    guard let result = ChartCommand.separateOccurrences([item.id]).run(on: chart) else { return }
                    undoManager?.setActionName(result.actionName)
                    chart = result.chart
                }
                .help("Make each one an object of its own, to move or change by itself")
                .frame(maxWidth: .infinity)
            }
        }
        .disabled(item.isLocked)
    }

    /// Changing the unit keeps the rest of the rule.
    private var repeatUnitBinding: Binding<Recurrence.Unit?> {
        Binding(
            get: { item.activeRecurrence?.unit },
            set: { unit in
                guard unit != item.activeRecurrence?.unit else { return }
                undoManager?.setActionName(unit == nil ? "Stop Repeating" : "Set Repeat")
                let rule = unit.map { unit in
                    item.activeRecurrence.map { Recurrence(every: $0.every, unit: unit, end: $0.end) }
                        ?? chart.startingRecurrence(for: item, unit: unit)
                }
                chart.setRecurrence(rule, for: item.id)
            }
        )
    }

    /// Switching how it ends keeps the occurrences there are.
    private func repeatEndsByCountBinding(_ rule: Recurrence) -> Binding<Bool> {
        Binding(
            get: { if case .times = rule.end { true } else { false } },
            set: { byCount in
                let series = chart.occurrences(of: item)
                changeRepeat(end: byCount ? .times(series.count) : .until(chart.date(forDay: series.last?.startDay ?? item.startDay)))
            }
        )
    }

    private func changeRepeat(every: Int? = nil, byWeekday: Bool? = nil, end: Recurrence.End? = nil) {
        guard let rule = item.activeRecurrence else { return }
        let changed = Recurrence(every: every ?? rule.every, unit: rule.unit, byWeekday: byWeekday ?? rule.byWeekday, end: end ?? rule.end)
        guard changed != rule else { return }
        undoManager?.setActionName("Set Repeat")
        chart.setRecurrence(changed, for: item.id)
    }

    /// "Day 15", and "Second Tuesday" or "Last Friday".
    private var monthDayName: String {
        "Day \(Calendar.current.component(.day, from: chart.date(forDay: item.startDay)))"
    }
    private var monthWeekdayName: String {
        let date = chart.date(forDay: item.startDay)
        let which = ["First", "Second", "Third", "Fourth", "Last"][(Calendar.current.component(.day, from: date) - 1) / 7]
        return "\(which) \(date.formatted(.dateTime.weekday(.wide)))"
    }

    /// The day this must be finished by, and whether it is. Works on a
    /// locked item, as a baseline does: lock is about handling.
    private var deadlineGroup: some View {
        InspectorGroup("Deadline") {
            InspectorRow("Finish By") {
                Toggle("Finish By", isOn: hasDeadlineBinding)
                    .labelsHidden()
            }
            if let deadline = item.deadline, let status = chart.deadlineStatus(for: item) {
                InspectorRow("Date") {
                    DatePicker("", selection: deadlineBinding(deadline), displayedComponents: .date)
                        .labelsHidden()
                }
                Text(status.description)
                    .font(.caption)
                    .foregroundStyle(status.isMissed ? CriticalPathAnalysis.highlightColor.color : .secondary)
            }
        }
    }

    /// Switched on, a deadline starts at the item's own last day, so met.
    private var hasDeadlineBinding: Binding<Bool> {
        Binding(
            get: { item.deadline != nil },
            set: { newValue in
                undoManager?.setActionName(newValue ? "Set Deadline" : "Remove Deadline")
                let lastDay = ChartModel.lastDayWorked(start: item.startDay, end: item.endDay)
                chart.setDeadline(newValue ? chart.date(forDay: lastDay) : nil, for: item.id)
            }
        )
    }

    private func deadlineBinding(_ deadline: Date) -> Binding<Date> {
        Binding(
            get: { deadline },
            set: { newValue in
                guard !Calendar.current.isDate(newValue, inSameDayAs: deadline) else { return }
                undoManager?.setActionName("Set Deadline")
                chart.setDeadline(newValue, for: item.id)
            }
        )
    }

    /// This item's planned span and how far it has moved from it. Shown
    /// whether or not the chart is drawing its baseline, since variance
    /// is a fact about the schedule, like slack.
    @ViewBuilder
    private var baselineGroup: some View {
        InspectorGroup("Baseline") {
            if chart.allBaselines.count > 1, let compared = chart.comparedBaseline {
                InspectorRow("Compared With") {
                    Text(compared.name)
                        .font(.subheadline)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
            }
            if let planned = chart.baselineDays(for: item), let variance = chart.baselineVariance(for: item) {
                InspectorRow("Start") { dateReadout(planned.start) }
                if item.kind != .milestone {
                    // The last day planned, not the midnight after it.
                    InspectorRow("Finish") { dateReadout(ChartModel.lastDayWorked(start: planned.start, end: planned.end)) }
                }
                InspectorRow("Variance") {
                    Text(variance.finishDescription)
                        .font(.subheadline)
                        .foregroundStyle(variance.isLate ? Color.red : variance.isEarly ? Color.green : Color.secondary)
                }
            } else {
                Text("Not baselined. Set one to record its planned dates.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            Button(chart.baselineDays(for: item) == nil ? "Set Baseline" : "Update Baseline") {
                undoManager?.setActionName("Set Baseline")
                chart.setBaseline(for: [item.id])
            }
            .frame(maxWidth: .infinity)
        }
    }

    private func dateReadout(_ day: Double) -> some View {
        Text(chart.date(forDay: day), format: .dateTime.day().month().year())
            .font(.subheadline)
            .foregroundStyle(.secondary)
    }

    /// How far this task or milestone could slip before the project
    /// finishes later or a deadline is missed (see `CriticalPathAnalysis`). Shown whether or not
    /// the chart is outlining its critical path, since the figure is a
    /// property of the schedule rather than of how it's being drawn.
    @ViewBuilder
    private var slackReadout: some View {
        if let slack = chart.criticalPathAnalysis().slack(for: item.id) {
            let isCritical = slack <= CriticalPathAnalysis.tolerance
            Text(slack < -CriticalPathAnalysis.tolerance ? "\(Self.dayCount(-slack)) over (critical)"
                 : isCritical ? "None (critical)" : item.countsWorkingDays ? Self.dayCount(slack, unit: "working day") : Self.dayCount(slack))
                .font(.subheadline)
                .foregroundStyle(isCritical ? CriticalPathAnalysis.highlightColor.color : .secondary)
        } else {
            // Only reachable for an item caught in a dependency cycle,
            // which the analysis leaves out rather than loop on.
            Text("—")
                .font(.subheadline)
                .foregroundStyle(.secondary)
        }
    }

    private static func dayCount(_ days: Double, unit: String = "day") -> String {
        let formatted = days.formatted(.number.precision(.fractionLength(0...1)))
        return days == 1 ? "\(formatted) \(unit)" : "\(formatted) \(unit)s"
    }

    private var parentPicker: some View {
        Picker("", selection: parentIDBinding) {
            Text("None").tag(nil as UUID?)
            ForEach(eligibleParents) { candidate in
                Text(candidate.name).tag(candidate.id as UUID?)
            }
        }
        .labelsHidden()
        .frame(maxWidth: PanelMetrics.controlWidth)
    }

    private var deleteGroup: some View {
        InspectorGroup {
            Button("Delete \(item.kind.displayName)", role: .destructive) {
                undoManager?.setActionName("Delete \(item.kind.displayName)")
                chart.removeItem(id: item.id)
                selection = nil
            }
            .frame(maxWidth: .infinity)
        }
    }

    // MARK: Bindings

    private func commitNotes() {
        // Fires from .onDisappear, which also runs when this view is torn
        // down because the item itself was just deleted — at which point
        // `index` no longer points into `chart.items`.
        guard chart.items.indices.contains(index), chart.items[index].notes != notesDraft else { return }
        undoManager?.setActionName("Edit Notes")
        chart.items[index].notes = notesDraft
    }

    /// Where the label goes; Automatic follows the chart's default.
    private var labelPositionBinding: Binding<LabelPosition> {
        Binding(
            get: { chart.items[index].labelPosition ?? .automatic },
            set: { newValue in
                undoManager?.setActionName("Change Label Position")
                chart.items[index].labelPosition = newValue == .automatic ? nil : newValue
            }
        )
    }

    /// What Automatic chose for this item, so the popup says so.
    private var automaticLabelSpot: String {
        var automatic = item
        automatic.labelPosition = nil
        let metrics = ChartPicture.metrics(for: chart)
        let spot = LabelPlacement(item: automatic, chart: chart, metrics: metrics)?.spot
        return switch spot {
        case .inside: "Inside"
        case .beside: "Beside"
        case .before: "Before"
        case .above: "Above"
        case .hidden: "Hidden"
        case nil: "Inside"
        }
    }

    private var nameBinding: Binding<String> {
        Binding(
            get: { chart.items[index].name },
            set: { newValue in
                undoManager?.setActionName("Rename \(item.kind.displayName)")
                chart.items[index].name = newValue
            }
        )
    }

    /// An arrow's stroke width, or a box's outline, in points. A box's
    /// can be 0, for no outline.
    private var lineWeightBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].lineWeight },
            set: { newValue in
                undoManager?.setActionName("Change Line Weight")
                let minimum = chart.items[index].kind == .box ? chart.items[index].minimumBoxOutline : 0.5
                chart.items[index].lineWeight = min(12, max(minimum, newValue))
            }
        )
    }

    /// Whether a box is filled or only outlined (see `GanttItem.setFilled`).
    private var filledBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].isFilled },
            set: { isOn in
                undoManager?.setActionName(isOn ? "Fill Box" : "Remove Fill")
                chart.items[index].setFilled(isOn)
            }
        )
    }

    /// Turning a box's gradient on starts it from its fill (see
    /// `FillGradient.seeded(from:)`); turning it off forgets it.
    private var gradientEnabledBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].gradient != nil },
            set: { isOn in
                undoManager?.setActionName(isOn ? "Add Gradient" : "Remove Gradient")
                chart.items[index].gradient = isOn ? FillGradient.seeded(from: chart.items[index].color) : nil
            }
        )
    }

    private var gradientColorBinding: Binding<Color> {
        Binding(
            get: { chart.items[index].gradient?.color.color ?? .white },
            set: { newValue in
                undoManager?.setActionName("Change Gradient")
                var color = ItemColor(color: newValue)
                color.opacity = 1
                chart.items[index].gradient?.color = color
            }
        )
    }

    private var gradientAngleBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].gradient?.angle ?? 90 },
            set: { newValue in
                undoManager?.setActionName("Change Gradient")
                // 360 is the slider's end, the same direction as 0.
                chart.items[index].gradient?.angle = min(360, max(0, newValue.rounded()))
            }
        )
    }

    /// A box's height, in whole rows.
    private var boxHeightRowsBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].heightRows },
            set: { newValue in
                undoManager?.setActionName("Resize \(item.kind.displayName)")
                chart.items[index].heightRows = min(60, max(1, newValue.rounded()))
            }
        )
    }

    /// Whether this is a phase's summary while the chart is coloured by
    /// phase, whose swatch is the whole phase's colour.
    private var isPhaseSummary: Bool {
        chart.colorRule == .phase && item.kind == .summary && item.parentID == nil && item.themeColor == .kindDefault
    }

    /// The swatch to mark: a phase's own slot, or the item's colour.
    private var swatchCurrent: (reference: ThemeColor, color: ItemColor) {
        if isPhaseSummary, let slot = item.phaseSlot { return (.palette(slot), item.color) }
        return (item.themeColor, item.color)
    }

    private var ruleCaption: String? {
        if isPhaseSummary { return "Phase colour" }
        guard let rule = chart.colorRule, chart.isColoredByRule(item) else { return nil }
        return "Coloured by \(rule.displayName.lowercased())"
    }

    private var colorBinding: Binding<Color> {
        Binding(
            get: { chart.items[index].color.color.opacity(1) },
            set: { newValue in
                undoManager?.setActionName("Recolor \(item.kind.displayName)")
                chart.setColor(.custom, custom: ItemColor(color: newValue), for: chart.items[index].id)
            }
        )
    }

    /// The stored `opacity` (0 = fully transparent, 1 = fully opaque)
    /// scaled to the 0–100 the panel's field and slider read in.
    private var percentOpacityBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].color.opacity * 100 },
            set: { newValue in
                undoManager?.setActionName("Adjust Opacity")
                chart.items[index].color.opacity = newValue / 100
            }
        )
    }

    /// `sizeScale` as the percentage the panel shows, matching how the
    /// canvas's own zoom controls read.
    private var percentSizeScaleBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].sizeScale * 100 },
            set: { newValue in
                undoManager?.setActionName("Resize \(item.kind.displayName)")
                chart.items[index].sizeScale = newValue / 100
            }
        )
    }

    private var heightRowsBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].heightRows },
            set: { newValue in
                undoManager?.setActionName("Resize \(item.kind.displayName)")
                chart.items[index].heightRows = newValue
            }
        )
    }

    private var lockedBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].isLocked },
            set: { newValue in
                undoManager?.setActionName(newValue ? "Lock" : "Unlock")
                chart.items[index].isLocked = newValue
            }
        )
    }

    /// What a connected object stands for in GitLab, and what the chart has
    /// changed since the two were last the same.
    @ViewBuilder
    private var gitLabGroup: some View {
        if let project, let reference = item.external, project.connection(withID: reference.connection)?.kind == GitLab.kind {
            let isIssue = reference.kind == "issue"
            InspectorGroup("GitLab") {
                InspectorRow(isIssue ? "Issue" : "Milestone") {
                    if let page = project.page(of: reference) {
                        Link(destination: page) { Text(verbatim: reference.key.isEmpty ? "Open" : reference.key) }
                            .font(.subheadline)
                    } else {
                        Text(verbatim: reference.key.isEmpty ? "—" : reference.key)
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                    }
                }
                Text(verbatim: GitLab.standing(of: item.id, on: project.activeSheetID, in: project))
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                Button("Disconnect") {
                    undoManager?.setActionName("Disconnect from GitLab")
                    chart.items[index].external = nil
                }
                .help("Keep this on the chart as an ordinary object. Refreshing won’t change it or bring in another for the same \(isIssue ? "issue" : "milestone").")
                .frame(maxWidth: .infinity)
            }
        }
    }

    /// Keynote's Lock, last before Delete in the tab that places the object.
    private var lockGroup: some View {
        InspectorGroup("Lock") {
            InspectorRow("Locked") {
                Toggle("", isOn: lockedBinding)
                    .labelsHidden()
            }
        }
    }

    private var showsOnTimelineBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].showsOnTimeline },
            set: { newValue in
                undoManager?.setActionName(newValue ? "Add to Timeline" : "Remove from Timeline")
                chart.items[index].showsOnTimeline = newValue
            }
        )
    }

    private var percentCompleteBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].percentComplete },
            set: { newValue in
                undoManager?.setActionName("Edit Percent Complete")
                chart.items[index].percentComplete = newValue
            }
        )
    }

    private var rotationBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].rotation },
            set: { newValue in
                undoManager?.setActionName("Rotate \(item.kind.displayName)")
                chart.items[index].rotation = newValue
            }
        )
    }

    /// The chosen family, or "" for the system font — `fontName`'s `nil`
    /// can't be a `Picker` tag alongside `String`s.
    private var fontFamilyBinding: Binding<String> {
        Binding(
            get: { chart.items[index].fontName ?? "" },
            set: { newValue in
                undoManager?.setActionName("Change Font")
                chart.items[index].fontName = newValue.isEmpty ? nil : newValue
            }
        )
    }

    /// Reads the size the label is actually drawn at (see
    /// `GanttItem.defaultFontSize`) until an explicit one is chosen, so
    /// the field never shows a number the canvas isn't using.
    private var fontSizeBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].fontSize(in: chart.theme) },
            set: { newValue in
                undoManager?.setActionName("Change Font Size")
                chart.items[index].fontSize = newValue
            }
        )
    }

    private var fontWeightBinding: Binding<TextWeight> {
        Binding(
            get: { chart.items[index].resolvedFontWeight },
            set: { newValue in
                undoManager?.setActionName("Change Typeface")
                chart.items[index].fontWeight = newValue
            }
        )
    }

    /// Bold isn't a flag of its own: it's the typeface picker's Bold
    /// entry, so toggling it off returns to Regular.
    private var boldBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].resolvedFontWeight.isBold },
            set: { newValue in
                undoManager?.setActionName(newValue ? "Bold" : "Unbold")
                chart.items[index].fontWeight = newValue ? .bold : .regular
            }
        )
    }

    private var italicBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].isItalic },
            set: { newValue in
                undoManager?.setActionName("Italic")
                chart.items[index].isItalic = newValue
            }
        )
    }

    private var underlineBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].isUnderlined },
            set: { newValue in
                undoManager?.setActionName("Underline")
                chart.items[index].isUnderlined = newValue
            }
        )
    }

    private var strikethroughBinding: Binding<Bool> {
        Binding(
            get: { chart.items[index].isStruckThrough },
            set: { newValue in
                undoManager?.setActionName("Strikethrough")
                chart.items[index].isStruckThrough = newValue
            }
        )
    }

    /// Shows the kind's own default label color until one is picked (see
    /// `GanttItem.defaultTextColor`), so the well matches the text on
    /// screen rather than starting on an arbitrary swatch.
    private var textColorBinding: Binding<Color> {
        Binding(
            get: {
                let item = chart.items[index]
                return (item.textColor ?? item.defaultTextColor(in: chart.theme)).color.opacity(1)
            },
            set: { newValue in
                undoManager?.setActionName("Change Text Color")
                chart.items[index].textColor = ItemColor(color: newValue)
            }
        )
    }

    private var lineSpacingBinding: Binding<Double> {
        Binding(
            get: { chart.items[index].lineSpacing },
            set: { newValue in
                undoManager?.setActionName("Change Line Spacing")
                chart.items[index].lineSpacing = newValue
            }
        )
    }

    private var horizontalTextAlignBinding: Binding<HorizontalTextAlign> {
        Binding(
            get: { chart.items[index].horizontalTextAlign },
            set: { newValue in
                undoManager?.setActionName("Align Text")
                chart.items[index].horizontalTextAlign = newValue
            }
        )
    }

    private var verticalTextAlignBinding: Binding<VerticalTextAlign> {
        Binding(
            get: { chart.items[index].verticalTextAlign },
            set: { newValue in
                undoManager?.setActionName("Position Text")
                chart.items[index].verticalTextAlign = newValue
            }
        )
    }

    /// Moving an item in time recalculates downstream dependencies,
    /// preserving each dependency's existing lag.
    private var startDateBinding: Binding<Date> {
        Binding(
            get: { chart.date(forDay: chart.items[index].startDay) },
            set: { newDate in
                undoManager?.setActionName("Move \(item.kind.displayName)")
                let id = chart.items[index].id
                let previousStartDay = chart.items[index].startDay
                let previousEndDay = chart.items[index].endDay
                chart.items[index].startDay = max(0, chart.day(for: newDate).rounded())
                chart.rescheduleAfterMove(of: id, previousStartDay: previousStartDay, previousEndDay: previousEndDay)
            }
        )
    }

    private var durationBinding: Binding<Double> {
        Binding(
            get: {
                let item = chart.items[index]
                return item.isWorkingDayTask ? Double(item.workDays ?? Int(item.durationDays.rounded())) : item.durationDays
            },
            set: { newValue in
                undoManager?.setActionName("Resize \(item.kind.displayName)")
                let id = chart.items[index].id
                let previousStartDay = chart.items[index].startDay
                let previousEndDay = chart.items[index].endDay
                if chart.items[index].isWorkingDayTask {
                    // Working days; the calendar span follows at the next settle.
                    chart.items[index].workDays = max(1, Int(newValue.rounded()))
                    chart.items[index].durationDays = chart.derivedDuration(for: chart.items[index]) ?? max(1, newValue.rounded())
                } else {
                    chart.items[index].durationDays = max(1, newValue.rounded())
                }
                chart.rescheduleAfterMove(of: id, previousStartDay: previousStartDay, previousEndDay: previousEndDay)
            }
        )
    }

    /// Falls back to the same width the canvas renders when `widthPoints`
    /// hasn't been set yet (see `GanttItem.fallbackWidthPoints`), so
    /// opening the inspector on an old or AI-created text box/callout
    /// shows the width it's actually drawn at, not some other
    /// placeholder number.
    private var widthPointsBinding: Binding<Double> {
        Binding(
            get: {
                chart.items[index].widthPoints ?? chart.items[index].fallbackWidthPoints
            },
            set: { newValue in
                undoManager?.setActionName("Resize \(item.kind.displayName)")
                chart.items[index].widthPoints = max(40, newValue)
            }
        )
    }

    /// The row as the panel shows it: 1-based, matching the canvas's own
    /// row numbering, while `GanttItem.row` is 0-based.
    private var rowBinding: Binding<Double> {
        Binding(
            get: { Double(chart.items[index].row + 1) },
            set: { newValue in
                undoManager?.setActionName("Move \(item.kind.displayName)")
                let newRow = max(0, Int(newValue.rounded()) - 1)
                chart.items[index].row = newRow
                chart.rowCount = max(chart.rowCount, newRow + 3)
            }
        )
    }

    /// Decorative full-width/full-height kinds (separators, time bars)
    /// don't conceptually belong inside a phase, so they're excluded
    /// from the Parent picker.
    private var isNestable: Bool {
        item.kind != .separator && item.kind != .timeBar
    }

    /// Every summary task this item could validly be nested under:
    /// every other summary except itself and any of its own descendants
    /// (nesting under a descendant would create a cycle).
    private var eligibleParents: [GanttItem] {
        let descendants = chart.descendantIDs(of: item.id)
        return chart.items.filter { $0.kind == .summary && $0.id != item.id && !descendants.contains($0.id) }
    }

    private var parentIDBinding: Binding<UUID?> {
        Binding(
            get: { chart.items[index].parentID },
            set: { newValue in
                undoManager?.setActionName("Change Parent")
                chart.setParent(newValue, for: item.id)
            }
        )
    }
}

// MARK: - Chart (project) editing

/// The background inspector's Style tab: the chart's theme, chosen from
/// a gallery of the built-in ones and then adjustable attribute by
/// attribute, any change making it the chart's own variant. Every change
/// goes through the document when there is one, so it reaches every tab
/// while their themes are locked together.
private struct ChartThemeGroups: View {
    @Binding var chart: ChartModel
    var project: Binding<ChartProject>?
    @Environment(\.undoManager) private var undoManager
    /// A theme waiting on the keep-or-restyle question.
    @State private var pendingTheme: ChartTheme?
    /// A colour rule waiting on the same question.
    @State private var pendingRule: RuleChoice?
    /// The machine's saved themes (see `ThemeLibrary`).
    private var library: SavedThemeStore { .shared }
    /// A name being asked for: saving the chart's theme, or renaming a saved one.
    @State private var naming: ThemeNaming?
    @State private var nameDraft = ""
    /// A save waiting on "Replace “X”?".
    @State private var replacing: String?
    /// A saved theme waiting on "Delete “X”?".
    @State private var deleting: ChartTheme?
    @State private var libraryError: String?

    private enum ThemeNaming {
        case save
        case rename(ChartTheme)

        var isRename: Bool {
            if case .rename = self { return true }
            return false
        }
    }

    /// A picker tag for "no rule" or one rule.
    private struct RuleChoice: Hashable {
        var rule: ColorRule?
        init(_ rule: ColorRule?) { self.rule = rule }
        static let none = RuleChoice(nil)
    }

    private var ruleSummary: String {
        switch chart.colorRule {
        case nil: "Objects take their theme's colours."
        case .phase: "Each phase, and everything in it, in its own colour. Pick a phase's swatch to change it."
        case .resource: "Tasks in the colour of the first resource on them."
        case .status: "Complete, on track, behind, or not started, as of today."
        case .criticalPath: "The critical path in red, everything else muted."
        case .marker: "Stronger colour at higher levels."
        }
    }

    private func chooseRule(_ rule: ColorRule?) {
        guard rule != chart.colorRule else { return }
        if rule != nil, chart.hasCustomColors {
            pendingRule = RuleChoice(rule)
        } else {
            applyRule(rule, restyle: false)
        }
    }

    private func applyRule(_ rule: ColorRule?, restyle: Bool) {
        undoManager?.setActionName(rule == nil ? "Stop Colouring by Rule" : "Colour by \(rule!.displayName)")
        if let project {
            var updated = project.wrappedValue
            updated.setColorRule(rule, restyleCustom: restyle, toSheet: updated.activeSheetID)
            project.wrappedValue = updated
        } else {
            chart.setColorRule(rule, restyleCustom: restyle)
        }
        pendingRule = nil
    }

    private var theme: ChartTheme { chart.theme }
    private static let fontFamilies: [String] = PlatformFonts.availableFamilies

    var body: some View {
        InspectorGroup("Theme") {
            LazyVGrid(columns: [GridItem(.flexible(), spacing: 8), GridItem(.flexible(), spacing: 8)], spacing: 8) {
                ForEach(ChartTheme.builtIn, id: \.baseID) { candidate in
                    themeTile(candidate)
                }
                // Saved themes follow the built-ins, with their own commands.
                ForEach(library.themes, id: \.savedID) { candidate in
                    themeTile(candidate)
                        .contextMenu {
                            Button("Rename…") {
                                nameDraft = candidate.name
                                naming = .rename(candidate)
                            }
                            #if os(macOS)
                            Button("Export…") { export(candidate) }
                            #endif
                            Divider()
                            Button("Delete…", role: .destructive) { deleting = candidate }
                        }
                }
            }
            Text(theme.displayName)
                .font(.caption)
                .foregroundStyle(.secondary)
            HStack(spacing: 6) {
                Button("Save Theme…") {
                    nameDraft = theme.savedID.flatMap { id in library.themes.first { $0.savedID == id }?.name } ?? ""
                    naming = .save
                }
                #if os(macOS)
                Button("Import Theme…") { importTheme() }
                Button("Export Theme…") { export(theme) }
                #endif
            }
            .controlSize(.small)
            if let update = ThemeLibrary.update(for: theme, in: library.themes) {
                // The saved theme this chart's came from has changed since.
                HStack(alignment: .firstTextBaseline, spacing: 6) {
                    Text("“\(update.name)” has changed since this chart used it.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                    Button("Update") { choose(update) }
                        .controlSize(.small)
                }
            }
            if let project {
                InspectorRow("Same on Every Tab") {
                    Toggle("", isOn: Binding(
                        get: { project.wrappedValue.themesLinked },
                        set: { linked in
                            undoManager?.setActionName(linked ? "Link Tab Themes" : "Unlink Tab Themes")
                            var updated = project.wrappedValue
                            updated.setThemesLinked(linked)
                            project.wrappedValue = updated
                        }))
                    .labelsHidden()
                }
                .disabled(project.wrappedValue.sheets.count < 2 && !project.wrappedValue.themesLinked)
            }
        }
        .confirmationDialog("Keep the colours chosen for individual objects?",
                            isPresented: Binding(get: { pendingTheme != nil }, set: { if !$0 { pendingTheme = nil } }),
                            titleVisibility: .visible) {
            Button("Keep Custom Colours") { if let pendingTheme { apply(pendingTheme, restyle: false) } }
            Button("Restyle Everything") { if let pendingTheme { apply(pendingTheme, restyle: true) } }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("Some objects have colours of their own. Keeping them leaves those objects as they are; restyling gives everything the new theme's colours.")
        }
        .alert(naming?.isRename == true ? "Rename Theme" : "Save Theme",
               isPresented: Binding(get: { naming != nil }, set: { if !$0 { naming = nil } })) {
            TextField("Name", text: $nameDraft)
            Button("Cancel", role: .cancel) { naming = nil }
            Button(naming?.isRename == true ? "Rename" : "Save") { finishNaming() }
        } message: {
            Text(naming?.isRename == true ? "Charts already using this theme keep its old name."
                                          : "Save this chart's theme to use in other documents on this machine.")
        }
        .alert("Replace “\(replacing ?? "")”?", isPresented: Binding(get: { replacing != nil }, set: { if !$0 { replacing = nil } })) {
            Button("Cancel", role: .cancel) { replacing = nil }
            Button("Replace") { if let replacing { save(as: replacing) } }
        } message: {
            Text("A saved theme with this name already exists. Replacing it updates the theme; charts already using it keep their copy until it's chosen again.")
        }
        .alert("Delete “\(deleting?.name ?? "")”?", isPresented: Binding(get: { deleting != nil }, set: { if !$0 { deleting = nil } })) {
            Button("Cancel", role: .cancel) { deleting = nil }
            Button("Delete", role: .destructive) {
                if let id = deleting?.savedID { perform { try ThemeLibrary.standard.remove(id) } }
                deleting = nil
            }
        } message: {
            Text("Charts already using it keep their copy. This can't be undone.")
        }
        .alert("Theme", isPresented: Binding(get: { libraryError != nil }, set: { if !$0 { libraryError = nil } })) {
            Button("OK", role: .cancel) { libraryError = nil }
        } message: {
            Text(libraryError ?? "")
        }

        InspectorGroup("Colour By") {
            Picker("", selection: Binding(
                get: { chart.colorRule.map(RuleChoice.init) ?? .none },
                set: { choice in chooseRule(choice.rule) })) {
                Text("None").tag(RuleChoice.none)
                Divider()
                ForEach([ColorRule.phase, .resource, .status, .criticalPath], id: \.self) { rule in
                    Text(rule.displayName).tag(RuleChoice(rule))
                }
                if !chart.markers.isEmpty {
                    Divider()
                    ForEach(chart.markers) { marker in
                        Text(marker.name).tag(RuleChoice(.marker(marker.id)))
                    }
                }
            }
            .labelsHidden()
            Text(ruleSummary)
                .font(.caption)
                .foregroundStyle(.secondary)
        }
        .confirmationDialog("Keep the colours chosen for individual objects?",
                            isPresented: Binding(get: { pendingRule != nil }, set: { if !$0 { pendingRule = nil } }),
                            titleVisibility: .visible) {
            Button("Keep Custom Colours") { if let pendingRule { applyRule(pendingRule.rule, restyle: false) } }
            Button("Colour Everything by Rule") { if let pendingRule { applyRule(pendingRule.rule, restyle: true) } }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("Some objects have colours of their own, which a colour rule leaves alone unless you colour everything by it.")
        }

        InspectorGroup("Palette") {
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 4), count: 4), spacing: 4) {
                ForEach(0..<ChartTheme.paletteSize, id: \.self) { slot in
                    ColorPicker("", selection: colorBinding(\.palette[slot]), supportsOpacity: false)
                        .labelsHidden()
                        .help("Palette colour \(slot + 1)")
                }
            }
        }

        InspectorGroup("Object Colours") {
            // In the object palette's order, as the port lists them.
            ForEach(PaletteView.kinds) { kind in
                InspectorRow(kind.displayName) {
                    ColorPicker("", selection: kindColorBinding(kind), supportsOpacity: false)
                        .labelsHidden()
                }
            }
        }

        InspectorGroup("Text") {
            Picker("", selection: Binding(
                get: { theme.fontFamily ?? "" },
                set: { family in edit("Change Theme Font") { $0.fontFamily = family.isEmpty ? nil : family } })) {
                Text("System Font").tag("")
                Divider()
                ForEach(Self.fontFamilies, id: \.self) { Text($0).tag($0) }
            }
            .labelsHidden()
            InspectorRow("Size") {
                InspectorSliderRow(value: Binding(
                    get: { theme.textScale * 100 },
                    set: { value in edit("Change Theme Text Size") { $0.textScale = value / 100 } }),
                    range: 70...160, unit: "%")
            }
            InspectorRow("Beside Shapes") {
                ColorPicker("", selection: optionalColorBinding(\.secondaryText, fallback: ItemColor(red: 0.56, green: 0.56, blue: 0.58)),
                            supportsOpacity: false)
                    .labelsHidden()
            }
        }

        InspectorGroup("Bars") {
            choiceRow("Corners", \.barCorners, BarCorners.allCases, name: \.displayName)
            InspectorRow("Height") {
                InspectorSliderRow(value: Binding(
                    get: { theme.barHeight * 100 },
                    set: { value in edit("Change Bar Height") { $0.barHeight = value / 100 } }),
                    range: 40...100, unit: "%")
            }
            choiceRow("Progress", \.progressStyle, ProgressStyle.allCases, name: \.displayName)
            choiceRow("Milestones", \.milestoneShape, MilestoneStyle.allCases, name: \.displayName)
            choiceRow("Summaries", \.summaryStyle, SummaryStyle.allCases, name: \.displayName)
        }

        InspectorGroup("Links") {
            InspectorRow("Colour") {
                ColorPicker("", selection: optionalColorBinding(\.linkColor, fallback: ItemColor(hex: "8E8E93")), supportsOpacity: false)
                    .labelsHidden()
            }
            InspectorRow("Width") {
                InspectorSliderRow(value: Binding(
                    get: { theme.linkWidth },
                    set: { value in edit("Change Link Width") { $0.linkWidth = value } }),
                    range: 0.5...4, unit: "pt")
            }
            choiceRow("Corners", \.linkCorners, LinkCorners.allCases, name: \.displayName)
        }

        InspectorGroup("Page") {
            InspectorRow("Background") {
                ColorPicker("", selection: optionalColorBinding(\.pageBackground, fallback: ItemColor(hex: "FFFFFF")), supportsOpacity: false)
                    .labelsHidden()
            }
            InspectorRow("Header") {
                ColorPicker("", selection: optionalColorBinding(\.headerBackground, fallback: ItemColor(hex: "F4F4F5")), supportsOpacity: true)
                    .labelsHidden()
            }
            InspectorRow("Header Text") {
                ColorPicker("", selection: optionalColorBinding(\.headerText, fallback: ItemColor(hex: "8E8E93")), supportsOpacity: false)
                    .labelsHidden()
            }
            InspectorRow("Grid") {
                ColorPicker("", selection: optionalColorBinding(\.gridColor, fallback: ItemColor(hex: "8E8E93")), supportsOpacity: false)
                    .labelsHidden()
            }
            InspectorRow("Grid Strength") {
                InspectorSliderRow(value: Binding(
                    get: { theme.gridStrength * 100 },
                    set: { value in edit("Change Grid Strength") { $0.gridStrength = value / 100 } }),
                    range: 0...200, unit: "%")
            }
            InspectorRow("Weekends") {
                ColorPicker("", selection: optionalColorBinding(\.weekendColor, fallback: ItemColor(red: 0.56, green: 0.56, blue: 0.58, opacity: 0.06)),
                            supportsOpacity: true)
                    .labelsHidden()
            }
            InspectorRow("Today") {
                ColorPicker("", selection: optionalColorBinding(\.todayLine, fallback: ItemColor(hex: "FF3B30")), supportsOpacity: false)
                    .labelsHidden()
            }
        }
    }

    private func choiceRow<Value: Hashable>(_ title: String, _ path: WritableKeyPath<ChartTheme, Value>, _ values: [Value],
                                             name: KeyPath<Value, String>) -> some View {
        InspectorRow(title) {
            Picker("", selection: Binding(
                get: { theme[keyPath: path] },
                set: { value in edit("Change \(title)") { $0[keyPath: path] = value } })) {
                ForEach(values, id: \.self) { Text($0[keyPath: name]).tag($0) }
            }
            .labelsHidden()
            .frame(width: PanelMetrics.controlWidth)
        }
    }

    private func colorBinding(_ path: WritableKeyPath<ChartTheme, ItemColor>) -> Binding<Color> {
        Binding(
            get: { theme[keyPath: path].color },
            set: { color in edit("Change Theme Colour") { $0[keyPath: path] = ItemColor(color: color) } })
    }

    private func optionalColorBinding(_ path: WritableKeyPath<ChartTheme, ItemColor?>, fallback: ItemColor) -> Binding<Color> {
        Binding(
            get: { (theme[keyPath: path] ?? fallback).color },
            set: { color in edit("Change Theme Colour") { $0[keyPath: path] = ItemColor(color: color) } })
    }

    private func kindColorBinding(_ kind: PrimitiveKind) -> Binding<Color> {
        Binding(
            get: { (theme.kindColors[kind] ?? theme.palette[0]).color },
            set: { color in edit("Change Theme Colour") { $0.kindColors[kind] = ItemColor(color: color) } })
    }

    /// Whether `candidate` is the theme the chart is using: the saved theme
    /// it was chosen from, or else the built-in it was made from.
    private func isCurrent(_ candidate: ChartTheme) -> Bool {
        let fromLibrary = theme.savedID.map { id in library.themes.contains { $0.savedID == id } } ?? false
        if fromLibrary { return candidate.savedID == theme.savedID }
        return candidate.savedID == nil && candidate.baseID == theme.baseID
    }

    private func themeTile(_ candidate: ChartTheme) -> some View {
        let current = isCurrent(candidate)
        return Button { choose(candidate) } label: {
            VStack(spacing: 3) {
                ThemeThumbnail(theme: candidate)
                    .frame(height: 50)
                    .clipShape(RoundedRectangle(cornerRadius: 4))
                    .overlay {
                        RoundedRectangle(cornerRadius: 4)
                            .strokeBorder(current ? Color.accentColor : Color.black.opacity(0.15), lineWidth: current ? 2.5 : 1)
                    }
                Text(candidate.name)
                    .font(.caption2)
                    .lineLimit(1)
            }
        }
        .buttonStyle(.plain)
        .help(candidate.name)
    }

    private func finishNaming() {
        guard let request = naming else { return }
        naming = nil
        let name = nameDraft.trimmingCharacters(in: .whitespacesAndNewlines)
        switch request {
        case .save:
            if ThemeLibrary.theme(named: name, in: library.themes) != nil {
                replacing = name
            } else {
                save(as: name)
            }
        case .rename(let saved):
            guard let id = saved.savedID else { return }
            perform { try ThemeLibrary.standard.rename(id, to: name) }
        }
    }

    /// Saves the chart's theme under `name`, which the chart's theme then
    /// becomes, as one undoable step (the saved file itself isn't undone).
    private func save(as name: String) {
        replacing = nil
        do {
            let saved = try ThemeLibrary.standard.save(theme, as: name)
            library.reload()
            apply(saved, restyle: false, actionName: "Save Theme")
        } catch {
            libraryError = error.localizedDescription
        }
    }

    private func perform(_ change: () throws -> Void) {
        do { try change() } catch { libraryError = error.localizedDescription }
        library.reload()
    }

    #if os(macOS)
    private static let themeFileType = UTType(filenameExtension: ThemeFile.fileExtension, conformingTo: .json) ?? .json

    private func importTheme() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [Self.themeFileType]
        panel.allowsMultipleSelection = true
        panel.prompt = "Import"
        guard panel.runModal() == .OK else { return }
        for url in panel.urls {
            perform { try ThemeLibrary.standard.importFile(at: url) }
        }
    }

    private func export(_ exported: ChartTheme) {
        let panel = NSSavePanel()
        panel.allowedContentTypes = [Self.themeFileType]
        panel.nameFieldStringValue = "\(exported.name).\(ThemeFile.fileExtension)"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do { try ThemeLibrary.export(exported, to: url) } catch { libraryError = error.localizedDescription }
    }
    #endif

    /// A built-in theme picked from the gallery: straight on when nothing
    /// has a colour of its own, otherwise after asking what to do with it.
    private func choose(_ candidate: ChartTheme) {
        guard candidate != theme else { return }
        if chart.hasCustomColors {
            pendingTheme = candidate
        } else {
            apply(candidate, restyle: false)
        }
    }

    private func apply(_ newTheme: ChartTheme, restyle: Bool, actionName: String = "Change Theme") {
        undoManager?.setActionName(actionName)
        if let project {
            var updated = project.wrappedValue
            updated.applyTheme(newTheme, restyleCustom: restyle, toSheet: updated.activeSheetID)
            project.wrappedValue = updated
        } else {
            chart.applyTheme(newTheme, restyleCustom: restyle)
        }
        pendingTheme = nil
    }

    /// One attribute changed, which makes the theme the chart's own
    /// variant of the one it started from.
    private func edit(_ actionName: String, _ change: (inout ChartTheme) -> Void) {
        var updated = theme
        change(&updated)
        guard updated != theme else { return }
        updated.isModified = true
        apply(updated, restyle: false, actionName: actionName)
    }
}

/// A resource's leave (see `LeavePeriod`): periods it doesn't work, however
/// its calendar reads. Each change is one undo step.
private struct ResourceLeaveGroup: View {
    @Binding var resource: Resource
    @Environment(\.undoManager) private var undoManager
    @State private var from = Date.now
    @State private var to = Date.now
    @State private var note = ""

    var body: some View {
        InspectorGroup("Leave") {
            ForEach(resource.leave, id: \.self) { period in
                HStack {
                    Text(dates(period)).monospacedDigit()
                    if !period.note.isEmpty {
                        Text(period.note).foregroundStyle(.secondary).lineLimit(1)
                    }
                    Spacer()
                    Button {
                        undoManager?.setActionName("Remove Leave")
                        resource.leave.removeAll { $0 == period }
                    } label: {
                        Image(systemName: "minus.circle")
                    }
                    .buttonStyle(.borderless)
                    .help("Remove this leave")
                }
                .font(.caption)
            }
            InspectorRow("From") {
                DatePicker("", selection: $from, displayedComponents: .date).labelsHidden()
            }
            InspectorRow("To") {
                DatePicker("", selection: $to, displayedComponents: .date).labelsHidden()
            }
            HStack(spacing: 6) {
                TextField("Note", text: $note).textFieldStyle(.roundedBorder)
                Button("Add") {
                    undoManager?.setActionName("Add Leave")
                    resource.leave.append(LeavePeriod(from: from, to: to, note: note.trimmingCharacters(in: .whitespacesAndNewlines)))
                    resource.leave.sort { $0.from < $1.from }
                    note = ""
                }
                .controlSize(.small)
            }
            Text("Days on leave don't count toward the tasks this resource is on, as weekends and holidays don't.")
                .font(.caption)
                .foregroundStyle(.secondary)
        }
    }

    private func dates(_ period: LeavePeriod) -> String {
        let day = Date.FormatStyle.dateTime.day().month(.abbreviated)
        if Calendar.current.isDate(period.from, inSameDayAs: period.to) { return period.from.formatted(day.year()) }
        return "\(period.from.formatted(day)) – \(period.to.formatted(day.year()))"
    }
}

/// The chart's holidays (see `Holiday`): days nobody on it works, which
/// working-day and effort-driven spans skip. Each change is one undo step.
private struct HolidaysGroup: View {
    @Binding var chart: ChartModel
    @Environment(\.undoManager) private var undoManager
    @State private var newDate = Date.now
    @State private var newName = ""

    var body: some View {
        InspectorGroup("Holidays") {
            ForEach(chart.holidays, id: \.self) { holiday in
                HStack {
                    Text(holiday.date, format: .dateTime.day().month(.abbreviated).year())
                        .monospacedDigit()
                    Text(holiday.name)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                    Spacer()
                    Button {
                        undoManager?.setActionName("Remove Holiday")
                        chart.holidays.removeAll { $0 == holiday }
                    } label: {
                        Image(systemName: "minus.circle")
                    }
                    .buttonStyle(.borderless)
                    .help("Remove this holiday")
                }
                .font(.caption)
            }
            HStack(spacing: 6) {
                DatePicker("", selection: $newDate, displayedComponents: .date)
                    .labelsHidden()
                TextField("Name", text: $newName)
                    .textFieldStyle(.roundedBorder)
                Button("Add") { add() }
                    .controlSize(.small)
            }
            Text("Nobody works on a holiday: tasks with resources stretch over them, as over weekends.")
                .font(.caption)
                .foregroundStyle(.secondary)
        }
    }

    private func add() {
        let holiday = Holiday(date: newDate, name: newName.trimmingCharacters(in: .whitespacesAndNewlines))
        var holidays = chart.holidays.filter { !Calendar.current.isDate($0.date, inSameDayAs: holiday.date) }
        holidays.append(holiday)
        holidays.sort { $0.date < $1.date }
        undoManager?.setActionName("Add Holiday")
        chart.holidays = holidays
        newName = ""
    }
}

/// The design review (see `DesignReview`) for someone not asking the
/// assistant: worked out when asked for, since a large chart's review takes
/// a moment, and marked out of date once the chart changes. Clicking a
/// finding selects its items.
private struct DesignCheckGroup: View {
    let chart: ChartModel
    @Binding var selection: ChartSelection?
    @State private var review: DesignReview?
    @State private var checked: ChartModel?

    var body: some View {
        InspectorGroup("Design") {
            if let review {
                if checked != chart {
                    Text("The chart has changed since it was checked.")
                        .font(.caption)
                        .foregroundStyle(.orange)
                }
                if review.findings.isEmpty {
                    Text("Nothing to tidy.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                } else {
                    ForEach(Array(review.findings.enumerated()), id: \.offset) { _, finding in
                        Button {
                            let ids = Set(finding.itemIDs.filter { chart.item(withID: $0) != nil })
                            if !ids.isEmpty { selection = .items(ids) }
                        } label: {
                            Text(finding.detail)
                                .font(.caption)
                                .multilineTextAlignment(.leading)
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)
                        .help("Select the items this concerns")
                    }
                    if review.omitted > 0 {
                        Text("…and \(review.omitted) more.")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                }
            }
            Button(review == nil ? "Check Design" : "Check Again") {
                review = DesignReview(chart: chart)
                checked = chart
            }
            .controlSize(.small)
        }
    }
}

/// The machine's saved themes as the inspector shows them, shared by every
/// window so a theme saved or deleted in one appears in all of them.
@Observable
final class SavedThemeStore {
    static let shared = SavedThemeStore()

    private(set) var themes: [ChartTheme] = []

    private init() { reload() }

    func reload() {
        themes = ThemeLibrary.standard.themes()
    }
}

/// A theme's gallery thumbnail: the same small plan drawn in each theme,
/// so they compare like for like. A summary over two tasks with a link,
/// a milestone, on the theme's page and header.
private struct ThemeThumbnail: View {
    let theme: ChartTheme

    var body: some View {
        Canvas { context, size in
            let page = theme.pageBackground?.color ?? .white
            context.fill(Path(CGRect(origin: .zero, size: size)), with: .color(page))
            let header = CGRect(x: 0, y: 0, width: size.width, height: size.height * 0.16)
            context.fill(Path(header), with: .color(theme.headerBackground?.color ?? .gray.opacity(0.08)))
            let grid = (theme.gridColor?.color ?? .gray).opacity(0.18 * theme.gridStrength)
            for step in 1..<6 {
                let x = size.width * CGFloat(step) / 6
                context.stroke(Path { $0.move(to: CGPoint(x: x, y: header.maxY)); $0.addLine(to: CGPoint(x: x, y: size.height)) },
                               with: .color(grid), lineWidth: 0.5)
            }
            let row = (size.height - header.height) / 4
            func bar(_ x: CGFloat, _ width: CGFloat, row index: Int) -> CGRect {
                let height = row * 0.62 * CGFloat(theme.barHeight)
                return CGRect(x: size.width * x, y: header.maxY + row * (CGFloat(index) + 0.5) - height / 2,
                              width: size.width * width, height: height)
            }
            let summaryRect = CGRect(x: size.width * 0.08, y: header.maxY + row * 0.3, width: size.width * 0.62, height: row * 0.4)
            context.fill(SummaryShape(style: theme.summaryStyle).path(in: summaryRect),
                         with: .color((theme.kindColors[.summary] ?? theme.palette[7]).color))
            let first = bar(0.08, 0.3, row: 1)
            let second = bar(0.42, 0.28, row: 2)
            for (rect, color) in [(first, theme.kindColors[.task] ?? theme.palette[0]), (second, theme.palette[1])] {
                let radius = theme.barCorners.radius(forHeight: rect.height)
                context.fill(Path(roundedRect: rect, cornerRadius: radius), with: .color(color.color))
            }
            var link = Path()
            link.move(to: CGPoint(x: first.maxX, y: first.midY))
            link.addLine(to: CGPoint(x: first.maxX + 4, y: first.midY))
            link.addLine(to: CGPoint(x: first.maxX + 4, y: second.midY))
            link.addLine(to: CGPoint(x: second.minX, y: second.midY))
            context.stroke(link, with: .color(theme.linkColor?.color ?? .gray), lineWidth: 0.8)
            let milestoneSize = row * 0.55
            let milestone = CGRect(x: size.width * 0.8 - milestoneSize / 2, y: header.maxY + row * 3.5 - milestoneSize / 2,
                                   width: milestoneSize, height: milestoneSize)
            context.fill(MilestoneShape(style: theme.milestoneShape).path(in: milestone),
                         with: .color((theme.kindColors[.milestone] ?? theme.palette[3]).color))
        }
    }
}

/// Editing surface for the chart background itself: the project's
/// overall start and end dates, and the resource utilisation graph that
/// runs along the bottom of the page — a chart-wide view setting, so it
/// belongs to the background rather than to any one object.
/// One of the chart's GitLab connections: which issues a refresh brings in,
/// what it leaves out, and disconnecting.
private struct GitLabConnectionGroup: View {
    let project: Binding<ChartProject>
    let connection: Connection
    @Environment(\.undoManager) private var undoManager
    @State private var label = ""
    @State private var milestone = ""
    @FocusState private var focused: Field?

    private enum Field { case label, milestone }

    private var choice: GitLabClient.Choice { GitLabClient.Choice(options: connection.options) }

    var body: some View {
        InspectorGroup("GitLab") {
            Text(verbatim: connection.name)
                .font(.subheadline)
                .fixedSize(horizontal: false, vertical: true)
            InspectorRow("Issues") {
                Picker("Issues", selection: Binding(get: { choice.isEverything }, set: { value in choose { $0.isEverything = value } })) {
                    Text("Open and recent").tag(false)
                    Text("All").tag(true)
                }
                .labelsHidden()
                .frame(width: PanelMetrics.controlWidth)
                .help("Open and recent brings in open issues, and those closed within \(GitLabClient.recentDays) days")
            }
            InspectorRow("With label") { field($label, .label) }
            InspectorRow("In milestone") { field($milestone, .milestone) }
            if !connection.dismissed.isEmpty {
                Text(connection.dismissed.count == 1 ? "1 thing removed from the chart is left out when refreshing."
                                                     : "\(connection.dismissed.count) things removed from the chart are left out when refreshing.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                Button("Bring Them Back") { change("Bring Back GitLab Issues") { $0.dismissed = [] } }
                    .help("The next refresh adds them again")
                    .frame(maxWidth: .infinity)
            }
            Button("Disconnect Everything") {
                undoManager?.setActionName("Disconnect from GitLab")
                project.wrappedValue.removeConnection(connection.id)
            }
            .help("Keep the tasks, on every tab, but stop them standing for GitLab’s issues")
            .frame(maxWidth: .infinity)
        }
        .onAppear {
            label = choice.label
            milestone = choice.milestone
        }
        // Each on its own, so that changing one leaves another half typed.
        .onChange(of: choice.label) { _, new in label = new }
        .onChange(of: choice.milestone) { _, new in milestone = new }
        .onChange(of: focused) { commit() }
    }

    private func field(_ text: Binding<String>, _ which: Field) -> some View {
        TextField("", text: text, prompt: Text("Any"))
            .textFieldStyle(.roundedBorder)
            .font(.subheadline)
            .frame(width: PanelMetrics.controlWidth)
            .focused($focused, equals: which)
            .onSubmit(commit)
    }

    private func commit() {
        choose {
            $0.label = label.trimmingCharacters(in: .whitespaces)
            $0.milestone = milestone.trimmingCharacters(in: .whitespaces)
        }
    }

    private func choose(_ edit: (inout GitLabClient.Choice) -> Void) {
        var new = choice
        edit(&new)
        // Leaving a field alone isn't an edit.
        guard new != choice else { return }
        change("Change GitLab Issues") { $0.options = new.replacing(in: $0.options) }
    }

    private func change(_ actionName: String, _ edit: (inout Connection) -> Void) {
        guard let index = project.wrappedValue.connections.firstIndex(where: { $0.id == connection.id }) else { return }
        undoManager?.setActionName(actionName)
        edit(&project.wrappedValue.connections[index])
    }
}

/// The chart's baselines: whether one is drawn, which, what it's called, and
/// how the plan stands against it.
private struct BaselineGroup: View {
    @Binding var chart: ChartModel
    @Environment(\.undoManager) private var undoManager
    @State private var name = ""
    @FocusState private var isNameFocused: Bool

    var body: some View {
        let baselines = chart.allBaselines
        let compared = chart.comparedBaseline
        InspectorGroup("Baseline") {
            InspectorRow("Show") {
                Toggle("", isOn: Binding(
                    get: { chart.showsBaseline },
                    set: { newValue in
                        undoManager?.setActionName(newValue ? "Show Baseline" : "Hide Baseline")
                        chart.showsBaseline = newValue
                    }))
                    .labelsHidden()
            }
            if baselines.count > 1 {
                InspectorRow("Compare With") {
                    Picker("", selection: Binding(get: { compared?.id }, set: { id in
                        if let id { run(.compareBaseline(id)) }
                    })) {
                        ForEach(baselines) { Text($0.name).tag(Optional($0.id)) }
                    }
                    .labelsHidden()
                    .frame(width: PanelMetrics.controlWidth)
                    .accessibilityIdentifier("comparedBaseline")
                }
            }
            if let compared {
                InspectorRow("Name") {
                    TextField("Name", text: $name)
                        .textFieldStyle(.roundedBorder)
                        .frame(width: PanelMetrics.controlWidth)
                        .focused($isNameFocused)
                        .onSubmit { rename(compared.id) }
                        .onChange(of: isNameFocused) { _, focused in if !focused { rename(compared.id) } }
                        .onChange(of: compared, initial: true) { name = compared.name }
                        .accessibilityIdentifier("baselineName")
                }
            }
            Text(summary)
                .font(.caption)
                .foregroundStyle(.secondary)
            HStack {
                Button(chart.hasBaseline ? "Update" : "Set Baseline") { run(.setBaseline(scope: nil)) }
                    .help("Records the plan as it now stands, in place of what this baseline held.")
                    .disabled(!canBaseline)
                if chart.hasBaseline {
                    Button("Add") { run(.addBaseline(name: nil, scope: nil)) }
                        .help("Records the plan as it now stands as a further baseline, keeping this one.")
                        .disabled(!canBaseline)
                    Button("Clear") { run(.clearBaseline(scope: nil)) }
                        .help("Forgets this baseline.")
                }
            }
            .frame(maxWidth: .infinity)
        }
    }

    private var canBaseline: Bool { chart.items.contains { $0.kind.canBaseline } }

    private func rename(_ id: UUID) {
        run(.renameBaseline(id, to: name))
        // A blank name is refused, and a taken one has a number added.
        name = chart.comparedBaseline?.name ?? name
    }

    private func run(_ command: ChartCommand) {
        guard let result = command.run(on: chart) else { return }
        undoManager?.setActionName(result.actionName)
        chart = result.chart
    }

    /// When the baseline was set and how the plan now stands against it,
    /// or how to make one when there isn't one yet.
    private var summary: String {
        guard chart.hasBaseline else {
            return "Set a baseline to record today's plan, then see how the schedule moves from it."
        }
        let summary = chart.baselineSummary
        var parts: [String] = []
        if let setAt = chart.baselineSetAt {
            parts.append("Set \(setAt.formatted(date: .abbreviated, time: .shortened)).")
        }
        if let finish = summary.projectFinishVariance {
            parts.append("Project finish: \(BaselineVariance.describe(finish).lowercased()).")
        }
        parts.append("\(summary.lateCount) of \(summary.baselinedCount) late, \(summary.earlyCount) early.")
        return parts.joined(separator: " ")
    }
}

/// The file the chart was imported from: what an update leaves out, and
/// forgetting it.
private struct ImportedFileGroup: View {
    let project: Binding<ChartProject>
    let connection: Connection
    @Environment(\.undoManager) private var undoManager

    var body: some View {
        InspectorGroup("Imported File") {
            Text(verbatim: connection.name + (FileImport.sheetName(of: connection).map { " (\($0))" } ?? ""))
                .font(.subheadline)
                .fixedSize(horizontal: false, vertical: true)
            if !connection.dismissed.isEmpty {
                Text(connection.dismissed.count == 1 ? "1 task removed from the chart is left out when updating."
                                                     : "\(connection.dismissed.count) tasks removed from the chart are left out when updating.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                Button("Bring Them Back") {
                    guard let index = project.wrappedValue.connections.firstIndex(where: { $0.id == connection.id }) else { return }
                    undoManager?.setActionName("Bring Back Imported Tasks")
                    project.wrappedValue.connections[index].dismissed = []
                }
                .help("The next update adds them again")
                .frame(maxWidth: .infinity)
            }
            Button("Disconnect") {
                undoManager?.setActionName("Disconnect from File")
                project.wrappedValue.removeConnection(connection.id)
            }
            .help("Keep the tasks, but stop updating them from the file")
            .frame(maxWidth: .infinity)
        }
    }
}

private struct ChartInspector: View {
    @Binding var chart: ChartModel
    var project: Binding<ChartProject>?
    @Binding var preferredTab: InspectorTab?
    @Binding var selection: ChartSelection?
    @Environment(\.undoManager) private var undoManager

    var body: some View {
        InspectorPanel(subtitle: "Chart", tabs: [.chart, .style], preferredTab: $preferredTab) { tab in
            switch tab {
            case .style:
                ChartThemeGroups(chart: $chart, project: project)
            default:
                chartGroups
            }
        }
    }

    @ViewBuilder
    private var chartGroups: some View {
                summaryGroup
                DesignCheckGroup(chart: chart, selection: $selection)
                HolidaysGroup(chart: $chart)
                InspectorGroup("Project") {
                    InspectorRow("Start") {
                        DatePicker("", selection: startBinding, displayedComponents: .date)
                            .labelsHidden()
                    }
                    InspectorRow("End") {
                        DatePicker("", selection: endBinding, in: startBinding.wrappedValue...,
                                   displayedComponents: .date)
                            .labelsHidden()
                    }
                }
                InspectorGroup("Page") {
                    InspectorRow("Title Block") {
                        Toggle("", isOn: pageBinding(\.showsTitleBlock, action: { $0 ? "Show Title Block" : "Hide Title Block" }))
                            .labelsHidden()
                    }
                    InspectorRow("Title") {
                        TextField(chart.tabName, text: pageTitleBinding)
                            .textFieldStyle(.roundedBorder)
                    }
                    InspectorRow("Subtitle") {
                        TextField("None", text: pageBinding(\.subtitle, action: { _ in "Change Subtitle" }))
                            .textFieldStyle(.roundedBorder)
                    }
                    InspectorRow("Date") {
                        Picker("", selection: pageBinding(\.date, action: { _ in "Change Title Date" })) {
                            ForEach(TitleDate.allCases) { Text($0.displayName).tag($0) }
                        }
                        .labelsHidden()
                        .frame(width: PanelMetrics.controlWidth)
                    }
                    if chart.page.date == .fixed {
                        InspectorRow("") {
                            DatePicker("", selection: fixedTitleDateBinding, displayedComponents: .date)
                                .labelsHidden()
                        }
                    }
                    InspectorRow("Slide Frame") {
                        Picker("", selection: pageBinding(\.slideFrame, action: { _ in "Change Slide Frame" })) {
                            ForEach(SlideFrame.allCases) { Text($0.displayName).tag($0) }
                        }
                        .labelsHidden()
                        .frame(width: PanelMetrics.controlWidth)
                    }
                    InspectorRow("Label Column") {
                        Toggle("", isOn: pageBinding(\.showsLabelColumn, action: { $0 ? "Show Label Column" : "Hide Label Column" }))
                            .labelsHidden()
                    }
                    InspectorRow("Labels") {
                        Picker("", selection: pageBinding(\.labelPosition, action: { _ in "Change Label Position" })) {
                            ForEach(LabelPosition.allCases) { Text($0.displayName).tag($0) }
                        }
                        .labelsHidden()
                        .frame(width: PanelMetrics.controlWidth)
                    }
                    InspectorRow("Show Dates") {
                        Toggle("", isOn: pageBinding(\.labelShowsDates, action: { $0 ? "Show Dates on Labels" : "Hide Dates on Labels" }))
                            .labelsHidden()
                    }
                    InspectorRow("Show Duration") {
                        Toggle("", isOn: pageBinding(\.labelShowsDuration, action: { $0 ? "Show Duration on Labels" : "Hide Duration on Labels" }))
                            .labelsHidden()
                    }
                    InspectorRow("Show % Complete") {
                        Toggle("", isOn: pageBinding(\.labelShowsProgress, action: { $0 ? "Show % Complete on Labels" : "Hide % Complete on Labels" }))
                            .labelsHidden()
                    }
                    Text("The title block and slide frame shape what Copy Chart, printing, and File ▸ Export produce. An empty title follows the tab's name. Labels on Automatic sit inside a bar when they fit, and beside it when they don't.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                InspectorGroup("Time Scale") {
                    InspectorRow("Hide Weekends") {
                        Toggle("", isOn: pageBinding(\.hidesWeekends, action: { $0 ? "Hide Weekends" : "Show Weekends" }))
                            .labelsHidden()
                    }
                    InspectorRow("Week Labels") {
                        Picker("", selection: pageBinding(\.weekLabels, action: { _ in "Change Week Labels" })) {
                            ForEach(WeekLabels.allCases) { Text($0.displayName).tag($0) }
                        }
                        .labelsHidden()
                        .frame(width: PanelMetrics.controlWidth)
                    }
                    InspectorRow("Fiscal Year Starts") {
                        Picker("", selection: pageBinding(\.fiscalYearStartMonth, action: { _ in "Change Fiscal Year" })) {
                            ForEach(1...12, id: \.self) { month in
                                Text(Calendar.current.monthSymbols[month - 1]).tag(month)
                            }
                        }
                        .labelsHidden()
                        .frame(width: PanelMetrics.controlWidth)
                    }
                    Text("Hidden weekends take no width, so a week is five columns; dates and durations don't change. The header's quarters and years count from the fiscal year's first month, named by the year they end in.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                InspectorGroup("Timeline") {
                    InspectorRow("Show") {
                        Toggle("", isOn: showsTimelineBinding)
                            .labelsHidden()
                    }
                    Text(timelineSummary)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                InspectorGroup("Resource Graph") {
                    InspectorRow("Show") {
                        Toggle("", isOn: showsGraphBinding)
                            .labelsHidden()
                    }
                    InspectorRow("Measure") {
                        Picker("", selection: graphUnitBinding) {
                            ForEach(ResourceUtilizationUnit.allCases) { unit in
                                Text(unit.title).tag(unit)
                            }
                        }
                        .labelsHidden()
                        .frame(width: PanelMetrics.controlWidth)
                        .disabled(!chart.showsResourceGraph)
                    }
                }
                BaselineGroup(chart: $chart)
                InspectorGroup("Critical Path") {
                    InspectorRow("Show") {
                        Toggle("", isOn: showsCriticalPathBinding)
                            .labelsHidden()
                    }
                    Text(criticalPathSummary)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                if let project {
                    if let connection = FileImport.connection(on: project.wrappedValue.activeSheetID, in: project.wrappedValue) {
                        ImportedFileGroup(project: project, connection: connection)
                    }
                    ForEach(GitLab.connections(on: project.wrappedValue.activeSheetID, in: project.wrappedValue)) { connection in
                        GitLabConnectionGroup(project: project, connection: connection)
                    }
                }
    }

    /// The plan at a glance (see `PlanSummary`), worked out afresh from the
    /// chart as it stands whenever the inspector draws.
    @ViewBuilder
    private var summaryGroup: some View {
        let summary = PlanSummary(chart: chart)
        InspectorGroup("Summary") {
            InspectorRow("Tasks") { summaryReadout(summary.tasks.formatted()) }
            InspectorRow("Milestones") { summaryReadout(summary.milestones.formatted()) }
            InspectorRow("Summaries") { summaryReadout(summary.summaries.formatted()) }
            InspectorRow("Staff") {
                summaryReadout(summary.resources == 0 ? "None"
                    : "\(summary.resources.formatted()) (\(PlanSummary.format(summary.people)) \(summary.people == 1 ? "person" : "people"))")
            }
            InspectorRow("Work") { summaryReadout("\(PlanSummary.format(summary.hours)) h") }
            InspectorRow("FTE") { summaryReadout(PlanSummary.format(summary.fullTimeEquivalents)) }
            InspectorRow("Duration") {
                summaryReadout(summary.firstDay == nil ? "Nothing scheduled"
                    : "\(summary.calendarDays.formatted()) days (\(summary.workingDays.formatted()) working)")
            }
            if let span = summary.spanText(in: chart) {
                Text(span)
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            if summary.deadlines > 0 {
                InspectorRow("Deadlines") {
                    if summary.missedDeadlines > 0 {
                        Button("\(summary.deadlines.formatted()), \(summary.missedDeadlines.formatted()) missed") {
                            selection = .items(chart.missedDeadlineIDs)
                        }
                        .buttonStyle(.plain)
                        .foregroundStyle(Color.accentColor)
                        .help("Select what misses its deadline")
                    } else {
                        summaryReadout("\(summary.deadlines.formatted()), all met")
                    }
                }
            }
            Text(summaryCaption(summary))
                .font(.caption)
                .foregroundStyle(.secondary)
        }
    }

    private func summaryReadout(_ text: String) -> some View {
        Text(text)
            .font(.subheadline)
            .monospacedDigit()
            .foregroundStyle(.secondary)
    }

    /// What the work figures count, and what they leave out.
    private func summaryCaption(_ summary: PlanSummary) -> String {
        var caption = "Work counts each allocated resource's hours on the days it's booked, as the resource graph does; FTE is that work as full-time people, on average, over the working days."
        if summary.unstaffedHours > 0 {
            caption += " \(PlanSummary.format(summary.unstaffedHours)) h more is in tasks nobody is allocated to yet."
        }
        return caption
    }

    private var showsGraphBinding: Binding<Bool> {
        Binding(
            get: { chart.showsResourceGraph },
            set: { newValue in
                undoManager?.setActionName(newValue ? "Show Resource Graph" : "Hide Resource Graph")
                chart.showsResourceGraph = newValue
            }
        )
    }

    /// One of the page's settings, each change its own undo step named by `action`.
    private func pageBinding<Value: Equatable>(_ keyPath: WritableKeyPath<PageSettings, Value>,
                                               action: @escaping (Value) -> String) -> Binding<Value> {
        Binding(
            get: { chart.page[keyPath: keyPath] },
            set: { newValue in
                guard newValue != chart.page[keyPath: keyPath] else { return }
                undoManager?.setActionName(action(newValue))
                chart.page[keyPath: keyPath] = newValue
            }
        )
    }

    /// The typed title; clearing it goes back to following the tab's name.
    private var pageTitleBinding: Binding<String> {
        Binding(
            get: { chart.page.title ?? "" },
            set: { newValue in
                undoManager?.setActionName("Change Title")
                chart.page.title = newValue.isEmpty ? nil : newValue
            }
        )
    }

    private var fixedTitleDateBinding: Binding<Date> {
        Binding(
            get: { chart.page.fixedDate ?? Calendar.current.startOfDay(for: .now) },
            set: { newValue in
                undoManager?.setActionName("Change Title Date")
                chart.page.fixedDate = Calendar.current.startOfDay(for: newValue)
            }
        )
    }

    private var showsTimelineBinding: Binding<Bool> {
        Binding(
            get: { chart.showsTimeline },
            set: { newValue in
                undoManager?.setActionName(newValue ? "Show Timeline" : "Hide Timeline")
                chart.showsTimeline = newValue
            }
        )
    }

    /// How many items are on the timeline, or how to put some there.
    private var timelineSummary: String {
        let count = chart.items.filter { $0.showsOnTimeline && $0.kind.canShowOnTimeline }.count
        switch count {
        case 0: return "Add tasks, summaries, and milestones with Add to Timeline in their context menu or Schedule tab."
        case 1: return "1 item on the timeline."
        default: return "\(count) items on the timeline."
        }
    }

    private var showsCriticalPathBinding: Binding<Bool> {
        Binding(
            get: { chart.showsCriticalPath },
            set: { newValue in
                undoManager?.setActionName(newValue ? "Show Critical Path" : "Hide Critical Path")
                chart.showsCriticalPath = newValue
            }
        )
    }

    /// One line on what the path amounts to, so the group says something
    /// useful even before the outline is switched on.
    private var criticalPathSummary: String {
        let analysis = chart.criticalPathAnalysis()
        guard let finishDay = analysis.finishDay else {
            return "Add tasks or milestones to find the path that sets the project's finish."
        }
        let count = analysis.criticalItemIDs.count
        // The last day worked, not the midnight after it: the day before
        // the finish for a task, a milestone's own day.
        let lastDay = analysis.criticalItemIDs.compactMap { chart.item(withID: $0) }
            .filter { $0.endDay >= finishDay - 1e-9 }
            .map { ChartModel.lastDayWorked(start: $0.startDay, end: $0.endDay) }
            .max() ?? finishDay
        let finish = chart.date(forDay: lastDay).formatted(.dateTime.day().month().year())
        return "\(count) critical \(count == 1 ? "item" : "items"), finishing \(finish)."
    }

    private var graphUnitBinding: Binding<ResourceUtilizationUnit> {
        Binding(
            get: { chart.resourceGraphUnit },
            set: { newValue in
                undoManager?.setActionName("Change Resource Graph Unit")
                chart.resourceGraphUnit = newValue
            }
        )
    }

    private var startBinding: Binding<Date> {
        Binding(
            get: { chart.projectStart },
            set: { newValue in
                undoManager?.setActionName("Edit Project Dates")
                chart.projectStart = newValue
                if chart.projectEnd < newValue {
                    chart.projectEnd = newValue
                }
            }
        )
    }

    private var endBinding: Binding<Date> {
        Binding(
            get: { chart.projectEnd },
            set: { newValue in
                undoManager?.setActionName("Edit Project Dates")
                chart.projectEnd = newValue
            }
        )
    }
}

// MARK: - Resource editing

/// Editing surface for one resource picked in the resources palette: the
/// three things the spec gives a resource — its name, its availability,
/// and its work calendar — plus the badge color it's recognized by on a
/// task bar. A single-purpose form rather than a tabbed panel, like the
/// dependency and chart-background inspectors: a resource has no
/// geometry, no text of its own, and no schedule to sort into tabs.
private struct ResourceInspector: View {
    @Binding var chart: ChartModel
    let index: Int
    @Binding var selection: ChartSelection?
    @Environment(\.undoManager) private var undoManager
    @FocusState private var isNameFocused: Bool

    /// A resource just added from the palette takes the keyboard in its
    /// Name field, the default name selected, so typing replaces it.
    private func focusNameIfNew() {
        guard ResourceNaming.pendingID == resource.id else { return }
        ResourceNaming.pendingID = nil
        isNameFocused = true
        DispatchQueue.main.async { PlatformKeyboard.selectAllInFocusedField() }
    }

    @State private var notesDraft: String = ""
    @FocusState private var isNotesFocused: Bool

    private var resource: Resource { chart.resources[index] }

    var body: some View {
        // `index` is captured when this view is built and can go stale
        // for one render after the resource is deleted — the same guard
        // `ItemInspector` needs for the same reason.
        if chart.resources.indices.contains(index) {
            form
        } else {
            EmptyView()
        }
    }

    private var form: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 0) {
                InspectorGroup {
                    HStack(spacing: 10) {
                        ResourceBadge(resource: resource, diameter: 30)
                        VStack(alignment: .leading, spacing: 1) {
                            Text("Resource")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                            Text(allocationSummary)
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .lineLimit(1)
                        }
                        Spacer(minLength: 0)
                    }
                }

                InspectorGroup("Name") {
                    TextField("Name", text: nameBinding)
                        .textFieldStyle(.roundedBorder)
                        .focused($isNameFocused)
                        .onAppear { focusNameIfNew() }
                        .onChange(of: resource.id) { focusNameIfNew() }
                }

                InspectorGroup {
                    // A field rather than the panel's usual slider-plus-
                    // field pairing for a percentage: availability has no
                    // natural ceiling — above 100% is exactly how a team
                    // is expressed (see `Resource`) — so a slider track
                    // would either misrepresent the range or leave the
                    // common 100% sitting near its left end.
                    InspectorRow("Availability") {
                        InspectorNumberField(value: availabilityBinding, range: 0...5_000, step: 25, unit: "%")
                    }
                    Text("100% is one full-time person. A team of three is 300%.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }

                InspectorGroup("Work Calendar") {
                    InspectorRow("Hours / Day") {
                        InspectorNumberField(value: hoursPerDayBinding, range: 0.5...24, step: 0.5, decimals: 1)
                    }
                    Text("Working Days")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    // Sunday-first, matching `Calendar`'s own weekday
                    // numbering, which is what `WorkCalendar` stores.
                    HStack(spacing: 3) {
                        ForEach(1...7, id: \.self) { weekday in
                            weekdayToggle(weekday)
                        }
                    }
                    Text("Work only happens on the selected days, so a task's span stretches across the days off inside it.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    Text("Effective capacity: \(capacityText)")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                ResourceLeaveGroup(resource: $chart.resources[index])

                InspectorGroup("Badge Color") {
                    InspectorRow("Color") {
                        ColorPicker("", selection: colorBinding, supportsOpacity: false)
                            .labelsHidden()
                    }
                }

                InspectorGroup("Notes") {
                    TextEditor(text: $notesDraft)
                        .font(.body)
                        .scrollContentBackground(.hidden)
                        .padding(4)
                        .frame(minHeight: 60)
                        .background {
                            RoundedRectangle(cornerRadius: 5)
                                .fill(.background)
                                .stroke(.separator)
                        }
                        .focused($isNotesFocused)
                        .onAppear { notesDraft = resource.notes }
                        .onChange(of: isNotesFocused) { _, focused in
                            if !focused { commitNotes() }
                        }
                        .onDisappear { commitNotes() }
                }

                InspectorGroup {
                    Button("Delete Resource", role: .destructive) {
                        undoManager?.setActionName("Delete Resource")
                        chart.removeResource(id: resource.id)
                        selection = nil
                    }
                    .frame(maxWidth: .infinity)
                    Text("Deleting a resource also withdraws it from every task it was allocated to.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
            .padding(.top, 4)
        }
    }

    private var allocationSummary: String {
        let count = chart.items.count { $0.resourceIDs.contains(resource.id) }
        return count == 0 ? "Not allocated to any task" : "Allocated to \(count) task\(count == 1 ? "" : "s")"
    }

    /// The hours per day this resource actually contributes — the number
    /// effort-driven durations divide by, shown here so the effect of
    /// availability and day length together is visible.
    private var capacityText: String {
        let hours = resource.hoursPerWorkingDay
        return "\(hours.formatted(.number.precision(.fractionLength(0...1)))) h per working day"
    }

    private func weekdayToggle(_ weekday: Int) -> some View {
        let isOn = resource.workCalendar.workingWeekdays.contains(weekday)
        return Button {
            undoManager?.setActionName("Edit Work Calendar")
            var days = chart.resources[index].workCalendar.workingWeekdays
            if isOn { days.remove(weekday) } else { days.insert(weekday) }
            chart.resources[index].workCalendar.workingWeekdays = days
        } label: {
            Text(WorkCalendar.weekdaySymbols[weekday].prefix(1))
                .font(.caption.weight(.medium))
                .frame(maxWidth: .infinity)
        }
        .buttonStyle(.bordered)
        .tint(isOn ? .accentColor : .secondary)
        .help(WorkCalendar.weekdaySymbols[weekday])
        .accessibilityLabel(WorkCalendar.weekdaySymbols[weekday])
    }

    private func commitNotes() {
        guard chart.resources.indices.contains(index), chart.resources[index].notes != notesDraft else { return }
        undoManager?.setActionName("Edit Notes")
        chart.resources[index].notes = notesDraft
    }

    private var nameBinding: Binding<String> {
        Binding(
            get: { chart.resources[index].name },
            set: { newValue in
                undoManager?.setActionName("Rename Resource")
                chart.resources[index].name = newValue
            }
        )
    }

    /// Stored as a multiplier (1 = full time), shown as a percentage —
    /// the same convention the panel uses for opacity and size.
    private var availabilityBinding: Binding<Double> {
        Binding(
            get: { chart.resources[index].availability * 100 },
            set: { newValue in
                undoManager?.setActionName("Edit Availability")
                chart.resources[index].availability = newValue / 100
            }
        )
    }

    private var hoursPerDayBinding: Binding<Double> {
        Binding(
            get: { chart.resources[index].workCalendar.hoursPerDay },
            set: { newValue in
                undoManager?.setActionName("Edit Work Calendar")
                chart.resources[index].workCalendar.hoursPerDay = newValue
            }
        )
    }

    private var colorBinding: Binding<Color> {
        Binding(
            get: { chart.resources[index].color.color.opacity(1) },
            set: { newValue in
                undoManager?.setActionName("Recolor Resource")
                chart.resources[index].color = ItemColor(color: newValue)
            }
        )
    }
}

// MARK: - Dependency editing

private struct DependencyInspector: View {
    @Binding var chart: ChartModel
    let dependency: Dependency
    @Binding var selection: ChartSelection?
    @Environment(\.undoManager) private var undoManager

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 0) {
                InspectorGroup("Dependency") {
                    InspectorRow("From") {
                        Text(chart.item(withID: dependency.fromID)?.name ?? "Unknown")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                    }
                    InspectorRow("To") {
                        Text(chart.item(withID: dependency.toID)?.name ?? "Unknown")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                    }
                    InspectorRow("Type") {
                        Picker("", selection: typeBinding) {
                            ForEach(DependencyType.allCases) { type in
                                Text(type.displayName).tag(type)
                            }
                        }
                        .labelsHidden()
                        .frame(maxWidth: PanelMetrics.controlWidth)
                    }
                    InspectorRow("Lag (days)") {
                        InspectorNumberField(value: lagBinding,
                                             range: Double(ChartModel.lagRange.lowerBound)...Double(ChartModel.lagRange.upperBound))
                    }
                    Text(dependency.type.explanation + " " + lagExplanation)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    if let others = Folding(chart).mergedInto[dependency.id] {
                        Text("This line stands for \(others.count + 1) relationships, and this is the last of them. Expand the summary to see the rest.")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                }

                InspectorGroup {
                    Button("Delete Dependency", role: .destructive) {
                        undoManager?.setActionName("Delete Dependency")
                        chart.removeDependency(id: dependency.id)
                        selection = nil
                    }
                    .frame(maxWidth: .infinity)
                }
            }
            .padding(.top, 10)
        }
    }

    private var typeBinding: Binding<DependencyType> {
        Binding(
            get: { dependency.type },
            set: { newValue in
                undoManager?.setActionName("Change Dependency Type")
                chart.setDependencyType(newValue, for: dependency.id)
            }
        )
    }

    /// The gap as the chart places it, so it follows every drag; setting
    /// it moves the successor to exactly that gap.
    private var lagBinding: Binding<Double> {
        Binding(
            get: { Double(chart.lagDays(of: dependency) ?? 0) },
            set: { newValue in
                undoManager?.setActionName("Change Dependency Lag")
                chart.setDependencyLag(Int(newValue.rounded()), for: dependency.id)
            }
        )
    }

    /// What the gap is, in the same plain terms as the type's rule.
    private var lagExplanation: String {
        let lag = chart.lagDays(of: dependency) ?? 0
        let days = abs(lag)
        let unit = days == 1 ? "working day" : "working days"
        if lag > 0 { return "There are \(days) \(unit) between them." }
        if lag < 0 { return "It sits \(days) \(unit) earlier than the rule allows." }
        return "They butt up, with no working day between them."
    }
}

// MARK: - Previews

/// Hosts the inspector on a small chart with the given kinds selected, at
/// the inspector column's default width, so each kind's tab set can be
/// checked.
private struct InspectorPreviewHost: View {
    @State private var chart: ChartModel
    @State private var selection: ChartSelection?
    private let tab: InspectorTab?

    init(kinds: [PrimitiveKind], tab: InspectorTab? = nil) {
        var model = ChartModel()
        model.items = kinds.enumerated().map { offset, kind in
            GanttItem(
                kind: kind,
                name: kind.defaultName,
                row: offset + 1,
                startDay: Double(offset + 2),
                durationDays: kind == .task ? 10 : 0
            )
        }
        _chart = State(initialValue: model)
        _selection = State(initialValue: .items(Set(model.items.map(\.id))))
        self.tab = tab
    }

    var body: some View {
        InspectorView(chart: $chart, selection: $selection, initialTab: tab)
            .frame(width: 230, height: 620)
            .background(.background.secondary)
    }
}

#Preview("Task · Schedule") {
    InspectorPreviewHost(kinds: [.task])
}

#Preview("Task · Text") {
    InspectorPreviewHost(kinds: [.task], tab: .text)
}

#Preview("Task · Style") {
    InspectorPreviewHost(kinds: [.task], tab: .style)
}

#Preview("Text Box · Text") {
    InspectorPreviewHost(kinds: [.textBox])
}

#Preview("Text Box · Arrange") {
    InspectorPreviewHost(kinds: [.textBox], tab: .arrange)
}

#Preview("Time Bar · Arrange") {
    InspectorPreviewHost(kinds: [.timeBar], tab: .arrange)
}

#Preview("Multi-selection · Arrange") {
    InspectorPreviewHost(kinds: [.task, .milestone, .textBox], tab: .arrange)
}

/// A chart with resources, for the two surfaces they show up on: a
/// task's Resources/Effort groups, and a resource's own editor.
// MARK: - Markers

/// One marker as the selected item carries it (or doesn't): a switch for a
/// flag, a level picker for a level marker, and once set, its note and who
/// set it. Any edit here makes the value the person's.
private struct MarkerValueEditor: View {
    @Binding var chart: ChartModel
    let itemID: UUID
    let definition: MarkerDefinition
    @Environment(\.undoManager) private var undoManager
    @State private var noteDraft = ""
    @FocusState private var isNoteFocused: Bool

    private var value: MarkerValue? {
        chart.item(withID: itemID)?.markers.first { $0.markerID == definition.id }
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            InspectorRow(definition.name) {
                if definition.kind == .flag {
                    Toggle("", isOn: Binding(get: { value != nil }, set: { set($0 ? definition.dropLevel : nil) }))
                        .labelsHidden()
                } else {
                    Picker("", selection: Binding(get: { value.map { $0.level ?? definition.dropLevel } ?? -1 },
                                                  set: { set($0 < 0 ? nil : $0) })) {
                        Text("None").tag(-1)
                        ForEach(Array(definition.levels.enumerated()), id: \.offset) { index, level in
                            Text(level).tag(index)
                        }
                    }
                    .labelsHidden()
                }
            }
            if let value {
                TextField("Why?", text: $noteDraft, axis: .vertical)
                    .textFieldStyle(.roundedBorder)
                    .font(.caption)
                    .lineLimit(1...4)
                    .focused($isNoteFocused)
                    .onAppear { noteDraft = value.note }
                    .onChange(of: value.note) { _, note in if !isNoteFocused { noteDraft = note } }
                    .onChange(of: isNoteFocused) { _, focused in if !focused { commitNote() } }
                    .onSubmit { commitNote() }
                if value.setBy == .assistant {
                    Label("Set by the assistant", systemImage: "sparkle")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
        }
    }

    private func set(_ level: Int?) {
        var updated = chart
        if let level {
            guard updated.setMarker(definition.id, on: [itemID], level: level, setBy: .person) else { return }
            undoManager?.setActionName("Mark \(definition.name)")
        } else {
            guard updated.clearMarker(definition.id, from: [itemID]) else { return }
            undoManager?.setActionName("Clear \(definition.name)")
        }
        chart = updated
    }

    private func commitNote() {
        guard let value, noteDraft != value.note else { return }
        var updated = chart
        updated.setMarker(definition.id, on: [itemID], level: value.level, note: noteDraft, setBy: .person)
        undoManager?.setActionName("Edit \(definition.name) Note")
        chart = updated
    }
}

/// A marker's definition, picked in the markers palette: what it's called,
/// whether it's a flag or has levels, how it looks, and what it means.
private extension MarkerDefinition {
    /// This marker as it would look with `glyph`, for the glyph picker.
    func wearing(_ glyph: MarkerGlyph) -> MarkerDefinition {
        var copy = self
        copy.glyph = glyph
        return copy
    }
}

private struct MarkerInspector: View {
    @Binding var chart: ChartModel
    let definition: MarkerDefinition
    @Binding var selection: ChartSelection?
    @Environment(\.undoManager) private var undoManager
    @State private var descriptionDraft = ""
    @FocusState private var isDescriptionFocused: Bool

    private var usage: Int { chart.items.count { $0.markers.contains { $0.markerID == definition.id } } }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 0) {
                InspectorGroup {
                    HStack(spacing: 10) {
                        MarkerChip(marker: AppliedMarker(definition: definition, value: MarkerValue(
                            markerID: definition.id, level: definition.kind == .level ? definition.levels.count - 1 : nil)))
                            .frame(width: 28, height: 28)
                        VStack(alignment: .leading, spacing: 1) {
                            Text(definition.kind == .flag ? "Flag Marker" : "Level Marker")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                            Text(usage == 0 ? "Not on any item" : "On \(usage) item\(usage == 1 ? "" : "s")")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                        Spacer(minLength: 0)
                    }
                }

                InspectorGroup("Name") {
                    TextField("Name", text: field(\.name, action: "Rename Marker"))
                        .textFieldStyle(.roundedBorder)
                }

                InspectorGroup("Kind") {
                    Picker("", selection: kindBinding) {
                        ForEach(MarkerKind.allCases, id: \.self) { Text($0.displayName).tag($0) }
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                    Text(definition.kind == .flag ? "On or off, like “Extra test required”."
                                                  : "One of a few named levels, lowest first, like Low / Medium / High.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }

                if definition.kind == .level {
                    InspectorGroup("Levels") {
                        ForEach(Array(definition.levels.enumerated()), id: \.offset) { index, _ in
                            HStack(spacing: 4) {
                                TextField("Level", text: levelBinding(index))
                                    .textFieldStyle(.roundedBorder)
                                Button {
                                    var updated = definition
                                    updated.levels.remove(at: index)
                                    commit(updated, action: "Remove Level")
                                } label: {
                                    Image(systemName: "minus.circle")
                                }
                                .buttonStyle(.borderless)
                                .disabled(definition.levels.count <= MarkerDefinition.levelCountRange.lowerBound)
                            }
                        }
                        Button("Add Level") {
                            var updated = definition
                            updated.levels.append("Level \(definition.levels.count + 1)")
                            commit(updated, action: "Add Level")
                        }
                        .disabled(definition.levels.count >= MarkerDefinition.levelCountRange.upperBound)
                        InspectorRow("Drop Level") {
                            Picker("", selection: field(\.dropLevel, action: "Change Drop Level")) {
                                ForEach(Array(definition.levels.enumerated()), id: \.offset) { Text($1).tag($0) }
                            }
                            .labelsHidden()
                        }
                    }
                }

                InspectorGroup("Glyph") {
                    LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 4), count: 6), spacing: 4) {
                        ForEach(MarkerGlyph.allCases) { glyph in
                            let sample = definition.wearing(glyph)
                            Button {
                                var updated = definition
                                updated.glyph = glyph
                                commit(updated, action: "Change Glyph")
                            } label: {
                                MarkerChip(marker: AppliedMarker(definition: sample, value: MarkerValue(
                                    markerID: sample.id, level: sample.kind == .level ? sample.levels.count - 1 : nil)))
                                    .frame(width: 22, height: 22)
                                    .padding(2)
                                    .background(RoundedRectangle(cornerRadius: 5)
                                        .strokeBorder(Color.accentColor, lineWidth: glyph == definition.glyph ? 2 : 0))
                            }
                            .buttonStyle(.plain)
                            .help(glyph.displayName)
                        }
                    }
                    InspectorRow("Color") {
                        ColorPicker("", selection: Binding(get: { definition.color.color }, set: { newColor in
                            var updated = definition
                            updated.color = ItemColor(color: newColor)
                            commit(updated, action: "Change Marker Color")
                        }), supportsOpacity: false)
                        .labelsHidden()
                    }
                }

                InspectorGroup("Meaning") {
                    TextField(definition.kind == .level ? "High: changes shared code without tests" : "What it means",
                              text: $descriptionDraft, axis: .vertical)
                        .textFieldStyle(.roundedBorder)
                        .lineLimit(2...5)
                        .focused($isDescriptionFocused)
                        .onAppear { descriptionDraft = definition.description }
                        .onChange(of: isDescriptionFocused) { _, focused in if !focused { commitDescription() } }
                        .onSubmit { commitDescription() }
                        .onDisappear { commitDescription() }
                    Text("Shown in the legend at the foot of the page, so everyone reads the marker the same way.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }

                InspectorGroup {
                    Button("Delete Marker", role: .destructive) {
                        undoManager?.setActionName("Delete Marker")
                        chart.removeMarker(id: definition.id)
                        selection = nil
                    }
                    .frame(maxWidth: .infinity)
                    Text("Deleting a marker also takes it off every item carrying it.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
            .padding(.top, 4)
        }
    }

    private func commit(_ updated: MarkerDefinition, action: String) {
        guard updated != chart.marker(withID: definition.id) else { return }
        var chartCopy = chart
        chartCopy.updateMarker(updated)
        undoManager?.setActionName(action)
        chart = chartCopy
    }

    private func field<Value>(_ keyPath: WritableKeyPath<MarkerDefinition, Value>, action: String) -> Binding<Value> {
        Binding(get: { definition[keyPath: keyPath] }, set: { newValue in
            var updated = definition
            updated[keyPath: keyPath] = newValue
            commit(updated, action: action)
        })
    }

    private var kindBinding: Binding<MarkerKind> {
        Binding(get: { definition.kind }, set: { kind in
            var updated = definition
            updated.kind = kind
            if kind == .level, updated.levels.isEmpty { updated.levels = MarkerDefinition.defaultLevels; updated.dropLevel = 1 }
            commit(updated, action: "Change Marker Kind")
        })
    }

    private func levelBinding(_ index: Int) -> Binding<String> {
        Binding(get: { definition.levels.indices.contains(index) ? definition.levels[index] : "" }, set: { name in
            var updated = definition
            guard updated.levels.indices.contains(index) else { return }
            updated.levels[index] = name
            commit(updated, action: "Rename Level")
        })
    }

    private func commitDescription() {
        guard descriptionDraft != definition.description, chart.marker(withID: definition.id) != nil else { return }
        var updated = definition
        updated.description = descriptionDraft
        commit(updated, action: "Edit Marker Meaning")
    }
}

/// A swimlane's name, colour, height, and place among the others.
private struct SwimlaneInspector: View {
    @Binding var chart: ChartModel
    let lane: Swimlane
    @Binding var selection: ChartSelection?
    @Environment(\.undoManager) private var undoManager

    private var place: Int { chart.swimlanes.firstIndex { $0.id == lane.id } ?? 0 }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 0) {
                InspectorGroup("Swimlane") {
                    TextField("Name", text: Binding(get: { lane.name }, set: { name in
                        var updated = chart
                        // As typed, so a space can come before the next word.
                        guard !name.isEmpty, updated.swimlanes.indices.contains(place) else { return }
                        updated.swimlanes[place].name = name
                        commit(updated, "Rename Swimlane")
                    }))
                    .textFieldStyle(.roundedBorder)
                    .accessibilityIdentifier("swimlaneName")
                }
                InspectorGroup("Shape Styles") {
                    ShapeStyleGrid(theme: chart.theme, current: (lane.themeColor, chart.color(of: lane))) { recolor($0) }
                }
                InspectorGroup {
                    InspectorRow("Color") {
                        ColorPicker("", selection: Binding(get: { chart.color(of: lane).color },
                                                           set: { recolor(.custom, ItemColor(color: $0)) }),
                                    supportsOpacity: false)
                            .labelsHidden()
                    }
                }
                InspectorGroup {
                    InspectorRow("Rows") {
                        InspectorNumberField(value: Binding(get: { Double(lane.rows) },
                                                            set: { perform(.resizeSwimlane(lane.id, rows: Int($0.rounded()))) }),
                                             range: 1...Double(Swimlane.maxRows))
                    }
                }
                InspectorGroup("Order") {
                    HStack {
                        Button("Move Up") { perform(.moveSwimlane(lane.id, to: place - 1)) }
                            .disabled(place == 0)
                        Button("Move Down") { perform(.moveSwimlane(lane.id, to: place + 1)) }
                            .disabled(place >= chart.swimlanes.count - 1)
                    }
                    .controlSize(.small)
                }
                InspectorGroup {
                    Button("Delete Swimlane", role: .destructive) {
                        perform(.deleteSwimlane(lane.id))
                        selection = nil
                    }
                    Text("What’s in it stays where it is.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
        }
    }

    private func recolor(_ reference: ThemeColor, _ custom: ItemColor? = nil) {
        var updated = chart
        updated.setSwimlaneColor(reference, custom: custom, for: lane.id)
        commit(updated, "Recolor Swimlane")
    }

    private func perform(_ command: ChartCommand) {
        guard let result = command.run(on: chart) else { return }
        commit(result.chart, result.actionName)
    }

    private func commit(_ updated: ChartModel, _ name: String) {
        guard updated != chart else { return }
        undoManager?.setActionName(name)
        chart = updated
    }
}

private struct ResourceInspectorPreviewHost: View {
    @State private var chart: ChartModel
    @State private var selection: ChartSelection?

    /// - Parameter selectResource: select the resource itself (its own
    ///   editor) rather than the task allocated to it.
    init(selectResource: Bool, effortDriven: Bool = true) {
        var model = ChartModel()
        model.resources = [
            Resource(name: "Ana", availability: 1, color: Resource.palette[0]),
            Resource(name: "Platform Team", availability: 3, workCalendar: .sevenDay, color: Resource.palette[1])
        ]
        var task = GanttItem(kind: .task, name: "Build", row: 1, startDay: 2, durationDays: 10)
        task.resourceIDs = model.resources.map(\.id)
        if effortDriven { task.allocatedHours = 240 }
        model.items = [task]
        model.recomputeEffortDrivenDurations()
        _chart = State(initialValue: model)
        _selection = State(initialValue: selectResource ? .resource(model.resources[0].id) : .items([task.id]))
    }

    var body: some View {
        InspectorView(chart: $chart, selection: $selection)
            .frame(width: 230, height: 620)
            .background(.background.secondary)
    }
}

#Preview("Task · Resources") {
    ResourceInspectorPreviewHost(selectResource: false)
}

#Preview("Task · Resources, not effort-driven") {
    ResourceInspectorPreviewHost(selectResource: false, effortDriven: false)
}

#Preview("Resource") {
    ResourceInspectorPreviewHost(selectResource: true)
}
