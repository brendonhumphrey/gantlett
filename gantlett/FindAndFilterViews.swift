import SwiftUI

// The two strips above the canvas: finding an item by name, and choosing
// which items show (see docs/spec/find-and-filter.md).

/// What a window is looking for.
struct FindState: Equatable {
    var isShown = false
    var text = ""
    /// The match last gone to.
    var current: UUID?
    /// Goes up each time Find is asked for, so asking again with the strip
    /// open puts the keyboard back in its field.
    var focusRequests = 0
}

struct FindStatus: Equatable {
    var count: Int
    var place: Int?
    var isFilteredOut: Bool

    var text: String {
        guard count > 0 else { return "Not found" }
        guard let place else { return "\(count) found" }
        return "\(place + 1) of \(count)" + (isFilteredOut ? ", hidden by the filter" : "")
    }
}

private extension View {
    /// A strip across the top of the canvas, as GitLab's is.
    func canvasStrip() -> some View {
        font(.system(size: 12))
            .controlSize(.small)
            .padding(.horizontal, 10)
            .padding(.vertical, 5)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(.background.secondary)
            .overlay(alignment: .bottom) { Divider() }
    }

    /// Escape while the strip's field has the keyboard.
    func onEscape(_ action: @escaping () -> Void) -> some View {
        #if os(macOS)
        onExitCommand(perform: action)
        #else
        onKeyPress(.escape) {
            action()
            return .handled
        }
        #endif
    }
}

struct FindStrip: View {
    @Binding var find: FindState
    let status: FindStatus
    var onType: () -> Void
    var onStep: (_ backwards: Bool) -> Void
    var onDone: () -> Void
    @FocusState private var isFocused: Bool

    private var isEmpty: Bool { ChartFind.trimmed(find.text).isEmpty }

    var body: some View {
        HStack(spacing: 8) {
            Image(systemName: "magnifyingglass").foregroundStyle(.secondary)
            TextField("Find by name", text: $find.text)
                .textFieldStyle(.roundedBorder)
                .frame(minWidth: 80, maxWidth: 260)
                .focused($isFocused)
                .onSubmit {
                    onStep(false)
                    isFocused = true
                }
                .onEscape(onDone)
                .accessibilityIdentifier("findField")
            if !isEmpty {
                Text(status.text)
                    .monospacedDigit()
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .accessibilityIdentifier("findStatus")
            }
            Spacer(minLength: 0)
            ControlGroup {
                Button { onStep(true) } label: { Label("Find Previous", systemImage: "chevron.left") }
                    .help("Find Previous (⇧⌘G)")
                Button { onStep(false) } label: { Label("Find Next", systemImage: "chevron.right") }
                    .help("Find Next (⌘G)")
            }
            .labelStyle(.iconOnly)
            .fixedSize()
            .disabled(status.count == 0)
            Button("Done", action: onDone)
        }
        .canvasStrip()
        .onChange(of: find.text) { onType() }
        .onAppear(perform: focus)
        .onChange(of: find.focusRequests) { focus() }
    }

    /// Puts the keyboard in the field with what's there selected. A strip
    /// just appearing isn't in the window yet, and asking then loses to a
    /// field that is, such as the filter's.
    private func focus() {
        DispatchQueue.main.async {
            isFocused = true
            DispatchQueue.main.async { PlatformKeyboard.selectAllInFocusedField() }
        }
    }
}

struct FilterStrip: View {
    let chart: ChartModel
    var onChange: (ChartFilter) -> Void
    var onDone: () -> Void
    @State private var text = ""
    /// The text last sent, so that its coming back isn't taken for a change
    /// made elsewhere while more is being typed.
    @State private var sent = ""
    @FocusState private var isFocused: Bool

    private var filter: ChartFilter { chart.filter ?? ChartFilter() }

    var body: some View {
        HStack(spacing: 8) {
            Image(systemName: "line.3.horizontal.decrease")
                .foregroundStyle(chart.isFiltered ? AnyShapeStyle(.tint) : AnyShapeStyle(.secondary))
            TextField("Name", text: $text)
                .textFieldStyle(.roundedBorder)
                .frame(minWidth: 80, maxWidth: 200)
                .focused($isFocused)
                .onSubmit(send)
                .onEscape(onDone)
                .accessibilityIdentifier("filterField")
            ViewThatFits(in: .horizontal) {
                HStack(spacing: 6) { menus }
                Menu(filter.resources.isEmpty && filter.markers.isEmpty && filter.statuses.isEmpty ? "Show Only" : "Show Only: \(choices)") { menus }
                    .fixedSize()
            }
            if chart.isFiltered {
                Text(count)
                    .monospacedDigit()
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .fixedSize()
                    .accessibilityIdentifier("filterCount")
            }
            Spacer(minLength: 0)
            Button("Done", action: onDone)
                .help(chart.isFiltered ? "Turn the filter off and show everything" : "Close the filter")
        }
        .canvasStrip()
        .onAppear {
            text = filter.text
            sent = text
            if !chart.isFiltered { DispatchQueue.main.async { isFocused = true } }
        }
        // Undo, or a change from elsewhere.
        .onChange(of: filter.text) { _, now in
            guard now != sent else { return }
            sent = now
            text = now
        }
        // A moment after typing stops, so a word is one step to undo.
        .task(id: text) {
            try? await Task.sleep(for: .milliseconds(400))
            if !Task.isCancelled { send() }
        }
    }

    private func send() {
        let wanted = ChartFind.trimmed(text)
        guard wanted != filter.text else { return }
        sent = wanted
        change { $0.text = wanted }
    }

    private func change(_ edit: (inout ChartFilter) -> Void) {
        var changed = filter
        edit(&changed)
        onChange(changed)
    }

    private var count: String {
        switch chart.matches(filter).count {
        case 0: "Nothing matches"
        case 1: "1 matches"
        case let count: "\(count) match"
        }
    }

    private var choices: Int { filter.resources.count + filter.markers.count + filter.statuses.count }

    @ViewBuilder
    private var menus: some View {
        menu("Resource", "resources", \.resources, chart.resources.map { ($0.id, $0.name) })
        menu("Marker", "markers", \.markers, chart.markers.map { ($0.id, $0.name) })
        menu("Status", "statuses", \.statuses, ItemStatus.allCases.map { ($0, $0.displayName) })
    }

    /// One choice's menu, named for what's ticked in it.
    private func menu<Value: Hashable>(_ title: String, _ plural: String, _ chosen: WritableKeyPath<ChartFilter, Set<Value>>,
                                       _ options: [(value: Value, name: String)]) -> some View {
        let ticked = options.filter { filter[keyPath: chosen].contains($0.value) }
        return Menu(ticked.isEmpty ? title : ticked.count == 1 ? ticked[0].name : "\(ticked.count) \(plural)") {
            ForEach(options, id: \.value) { option in
                Toggle(option.name, isOn: Binding(get: { filter[keyPath: chosen].contains(option.value) },
                                                  set: { isOn in
                    change {
                        if isOn { $0[keyPath: chosen].insert(option.value) } else { $0[keyPath: chosen].remove(option.value) }
                    }
                }))
            }
            if !ticked.isEmpty {
                Divider()
                Button("Any \(title)") { change { $0[keyPath: chosen] = [] } }
            }
        }
        .fixedSize()
        .disabled(options.isEmpty)
        .help(options.isEmpty ? "The chart has no \(plural)" : "Show only items with any of the \(plural) ticked")
    }
}
