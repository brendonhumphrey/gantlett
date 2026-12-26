import SwiftUI

/// The markers palette, beneath Resources: the markers this chart defines,
/// each draggable onto a task, milestone, or summary to put it there, plus
/// the control to add one. Clicking one selects it, which opens its
/// definition in the inspector, as a resource's does.
struct MarkerPaletteView: View {
    @Binding var chart: ChartModel
    @Binding var selection: ChartSelection?
    @Environment(\.undoManager) private var undoManager
    @AppStorage(PaletteKeys.markersExpanded) private var isExpanded = true

    var body: some View {
        PaletteSection(title: "Markers", isExpanded: $isExpanded) {
            Menu {
                Button("Flag") { add(.flag) }
                Button("Level") { add(.level) }
            } label: {
                Image(systemName: "plus")
            }
            .menuStyle(.button)
            .buttonStyle(.borderless)
            .menuIndicator(.hidden)
            .fixedSize()
            .help("Add a marker")
            .accessibilityIdentifier("addMarker")
        } content: {
            if chart.markers.isEmpty {
                Text("No markers yet. Click + to add one.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else {
                VStack(spacing: 1) {
                    ForEach(chart.markers) { definition in
                        MarkerPaletteEntry(definition: definition,
                                           isSelected: selection == .marker(definition.id),
                                           onSelect: { selection = .marker(definition.id) },
                                           onDelete: { delete(definition) })
                    }
                }
            }
        }
    }

    private func add(_ kind: MarkerKind) {
        // Adding while collapsed would put the new marker, and the inspector
        // it selects, out of sight.
        isExpanded = true
        var updated = chart
        let id = updated.addMarker(kind: kind)
        undoManager?.setActionName("Add Marker")
        chart = updated
        selection = .marker(id)
    }

    private func delete(_ definition: MarkerDefinition) {
        undoManager?.setActionName("Delete Marker")
        chart.removeMarker(id: definition.id)
        if selection == .marker(definition.id) { selection = nil }
    }
}

private struct MarkerPaletteEntry: View {
    let definition: MarkerDefinition
    let isSelected: Bool
    var onSelect: () -> Void
    var onDelete: () -> Void

    private var sample: AppliedMarker {
        AppliedMarker(definition: definition, value: MarkerValue(
            markerID: definition.id, level: definition.kind == .level ? definition.levels.count - 1 : nil))
    }

    var body: some View {
        HStack(spacing: 8) {
            MarkerChip(marker: sample)
                .frame(width: 18, height: 18)
            Text(definition.name)
                .font(.callout)
                .lineLimit(1)
                .foregroundStyle(isSelected ? AnyShapeStyle(.white) : AnyShapeStyle(.primary))
            Spacer(minLength: 0)
        }
        .padding(.horizontal, 6)
        .padding(.vertical, 3)
        .background {
            RoundedRectangle(cornerRadius: 5)
                .fill(isSelected ? Color.accentColor : .clear)
        }
        .contentShape(Rectangle())
        .onTapGesture(perform: onSelect)
        .draggable(PaletteDragPayload.marker(definition.id).rawValue) {
            MarkerChip(marker: sample).frame(width: 22, height: 22)
        }
        .contextMenu {
            Button("Delete Marker", role: .destructive, action: onDelete)
        }
        .help(tooltip)
        .accessibilityIdentifier("marker-\(definition.name)")
    }

    private var tooltip: String {
        var text = definition.name
        if definition.kind == .level { text += " (" + definition.levels.joined(separator: " · ") + ")" }
        if !definition.description.isEmpty { text += "\n" + definition.description }
        return text + "\nDrag onto a task, milestone, or summary."
    }
}
