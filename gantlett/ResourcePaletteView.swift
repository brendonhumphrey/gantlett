import SwiftUI

/// The prefix that marks a palette drag's payload as a resource rather
/// than a scheduling primitive. Both kinds of drag go onto the canvas as
/// a plain `String` (see `PaletteEntry`/`ResourcePaletteEntry`), so the
/// payload has to say which it is — hence `PaletteDragPayload` below,
/// which is the one place that string is written and read.
private let resourceDragPrefix = "resource:"
private let markerDragPrefix = "marker:"

/// What a drag out of the left-hand column is carrying: a new object to
/// place, or a resource to allocate to a task it's dropped on. Parsed
/// once here so the canvas's live hover feedback and its actual drop
/// handling can't disagree about what's being dragged.
enum PaletteDragPayload: Equatable {
    case kind(PrimitiveKind)
    case resource(UUID)
    case marker(UUID)

    init?(rawValue: String) {
        if rawValue.hasPrefix(markerDragPrefix) {
            guard let id = UUID(uuidString: String(rawValue.dropFirst(markerDragPrefix.count))) else { return nil }
            self = .marker(id)
        } else if rawValue.hasPrefix(resourceDragPrefix) {
            let idString = String(rawValue.dropFirst(resourceDragPrefix.count))
            guard let id = UUID(uuidString: idString) else { return nil }
            self = .resource(id)
        } else if let kind = PrimitiveKind(rawValue: rawValue) {
            self = .kind(kind)
        } else {
            return nil
        }
    }

    var rawValue: String {
        switch self {
        case .kind(let kind): kind.rawValue
        case .resource(let id): resourceDragPrefix + id.uuidString
        case .marker(let id): markerDragPrefix + id.uuidString
        }
    }
}

/// The resources palette: the people and teams on this chart, each
/// draggable onto a task to allocate it, plus the controls to add and
/// remove them. Clicking one selects it, which routes the inspector to
/// that resource's own editor (name, availability, work calendar).
struct ResourcePaletteView: View {
    @Binding var chart: ChartModel
    @Binding var selection: ChartSelection?
    @Environment(\.undoManager) private var undoManager
    @AppStorage(PaletteKeys.resourcesExpanded) private var isExpanded = true

    var body: some View {
        PaletteSection(title: "Resources", isExpanded: $isExpanded) {
            Button {
                // Adding while collapsed would put the new resource —
                // and the inspector it selects — out of sight, so this
                // always reveals the list.
                isExpanded = true
                addResource()
            } label: {
                Image(systemName: "plus")
            }
            .buttonStyle(.borderless)
            .help("Add a resource")
            .accessibilityIdentifier("addResource")
        } content: {
            if chart.resources.isEmpty {
                Text("No resources yet. Click + to add one.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else {
                VStack(spacing: 1) {
                    ForEach(chart.resources) { resource in
                        ResourcePaletteEntry(
                            resource: resource,
                            allocationCount: allocationCount(of: resource.id),
                            isSelected: selection == .resource(resource.id),
                            onSelect: { selection = .resource(resource.id) },
                            onDelete: { deleteResource(resource) }
                        )
                    }
                }
            }
        }
    }

    /// How many tasks this resource is allocated to, shown on its row so
    /// the palette doubles as a workload-at-a-glance list.
    private func allocationCount(of id: UUID) -> Int {
        chart.items.count { $0.resourceIDs.contains(id) }
    }

    private func addResource() {
        undoManager?.setActionName("Add Resource")
        var updated = chart
        let newID = updated.addResource()
        chart = updated
        // Its inspector takes the keyboard in the Name field, the name
        // selected, so typing names it (v0.68).
        ResourceNaming.pendingID = newID
        selection = .resource(newID)
    }

    private func deleteResource(_ resource: Resource) {
        undoManager?.setActionName("Delete Resource")
        chart.removeResource(id: resource.id)
        if selection == .resource(resource.id) {
            selection = nil
        }
    }
}

/// One row of the resources palette, as compact as the Linux port's list:
/// a badge and a name, with the details that change how long its work
/// takes in the tooltip, and a drag that carries it onto a task.
private struct ResourcePaletteEntry: View {
    let resource: Resource
    let allocationCount: Int
    let isSelected: Bool
    var onSelect: () -> Void
    var onDelete: () -> Void

    var body: some View {
        HStack(spacing: 8) {
            ResourceBadge(resource: resource, diameter: 20)
            Text(resource.name)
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
        .draggable(PaletteDragPayload.resource(resource.id).rawValue) {
            ResourceBadge(resource: resource, diameter: 28)
        }
        .contextMenu {
            Button("Delete Resource", role: .destructive, action: onDelete)
        }
        .help(tooltip)
        .accessibilityIdentifier("resource-\(resource.name)")
    }

    /// Availability and working days, the two things that change how long
    /// the work this resource is on actually takes, and its workload.
    private var tooltip: String {
        let percent = Int((resource.availability * 100).rounded())
        var text = "\(resource.name) · \(percent)% · \(resource.workCalendar.shortDescription)"
        if allocationCount > 0 {
            text += " · \(allocationCount) task\(allocationCount == 1 ? "" : "s")"
        }
        return text + "\nDrag onto a task to allocate."
    }
}

/// The mini icon a resource is represented by everywhere it appears: a
/// filled circle carrying its initials. Used by the palette, the
/// inspector, and (at task-bar scale) `ItemNodeView.resourceBadges`, so
/// one resource reads the same in all three.
struct ResourceBadge: View {
    let resource: Resource
    let diameter: CGFloat

    var body: some View {
        Circle()
            .fill(resource.color.color.gradient)
            .overlay {
                Circle().strokeBorder(.white.opacity(0.85), lineWidth: diameter > 16 ? 1 : 0.5)
            }
            .overlay {
                Text(resource.initials)
                    // Scaled off the circle rather than a fixed size, so
                    // the same view works at palette size and at the
                    // much smaller size a task bar allows.
                    .font(.system(size: diameter * 0.42, weight: .semibold))
                    .foregroundStyle(.white)
                    .minimumScaleFactor(0.5)
                    .lineLimit(1)
            }
            .frame(width: diameter, height: diameter)
            .accessibilityLabel(resource.name)
    }
}

#Preview {
    @Previewable @State var chart: ChartModel = {
        var model = ChartModel()
        model.resources = [
            Resource(name: "Alice", availability: 1, color: Resource.palette[0]),
            Resource(name: "Build Team", availability: 3, workCalendar: .sevenDay, color: Resource.palette[1]),
            Resource(name: "Bob", availability: 0.5, color: Resource.palette[2])
        ]
        return model
    }()
    @Previewable @State var selection: ChartSelection?

    ResourcePaletteView(chart: $chart, selection: $selection)
        .frame(width: 220)
        .background(.background.secondary)
}

/// The resource just added from the palette, whose inspector should put
/// the keyboard in its Name field when it appears.
@MainActor
enum ResourceNaming {
    static var pendingID: UUID?
}
