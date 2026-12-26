import Foundation

/// Resolves the item references an AI response uses (`"#3"`, a name, or a
/// batch-local temp `key`) into real `UUID`s, without ever letting the model
/// invent one. Built fresh from the chart snapshot sent at the start of a
/// turn; `key`s minted by `addItem` operations are added as the batch is
/// applied so later operations in the same batch can reference them.
nonisolated struct ChartHandleTable {
    enum ResolutionError: Error, Equatable {
        case unknownReference(String)
        case ambiguousReference(String)
    }

    /// `"#1"`, `"#2"`, … in `chart.items` array order, as sent to the model
    /// in `<chart_state>`.
    private var handles: [String: UUID] = [:]
    /// Case/whitespace-normalized name → matching item ids. More than one
    /// entry for a name means references to that name are ambiguous.
    private var namesByNormalized: [String: [UUID]] = [:]
    /// Ids that exist in the chart, for the UUID-string fallback.
    private var knownIDs: Set<UUID> = []
    /// Batch-local `key` → freshly minted id, populated as `addItem`
    /// operations are applied.
    private var tempKeys: [String: UUID] = [:]

    /// The resource side of the same three lookups. Kept in its own set
    /// of tables, and handed out under an `"@n"` prefix rather than
    /// `"#n"`, so an item reference and a resource reference can never
    /// be mistaken for one another — a resource and a task are allowed
    /// to share a name ("Design" the phase, "Design" the team), and
    /// resolving one against the other's table would silently allocate
    /// or delete the wrong thing.
    private var resourceHandles: [String: UUID] = [:]
    private var resourceNamesByNormalized: [String: [UUID]] = [:]
    private var knownResourceIDs: Set<UUID> = []
    private var tempResourceKeys: [String: UUID] = [:]

    /// The marker side, under a `"%n"` prefix, for the same reason
    /// resources have their own: a marker and an item may share a name.
    private var markerHandles: [String: UUID] = [:]
    private var markerNamesByNormalized: [String: [UUID]] = [:]
    private var knownMarkerIDs: Set<UUID> = []
    private var tempMarkerKeys: [String: UUID] = [:]

    init(chart: ChartModel) {
        for (index, item) in chart.items.enumerated() {
            handles["#\(index + 1)"] = item.id
            knownIDs.insert(item.id)
            let normalized = Self.normalize(item.name)
            namesByNormalized[normalized, default: []].append(item.id)
        }
        for (index, resource) in chart.resources.enumerated() {
            resourceHandles["@\(index + 1)"] = resource.id
            knownResourceIDs.insert(resource.id)
            resourceNamesByNormalized[Self.normalize(resource.name), default: []].append(resource.id)
        }
        for (index, marker) in chart.markers.enumerated() {
            markerHandles["%\(index + 1)"] = marker.id
            knownMarkerIDs.insert(marker.id)
            markerNamesByNormalized[Self.normalize(marker.name), default: []].append(marker.id)
        }
    }

    private static func normalize(_ name: String) -> String {
        name.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
    }

    /// Records the id minted for a new item's `key` so later operations in
    /// the same batch can reference it via `addDependency`, etc.
    mutating func bind(key: String, to id: UUID) {
        tempKeys[key] = id
        knownIDs.insert(id)
    }

    func resolve(_ ref: String) -> Result<UUID, ResolutionError> {
        if let id = handles[ref] {
            return .success(id)
        }
        if let id = tempKeys[ref] {
            return .success(id)
        }
        let normalized = Self.normalize(ref)
        if let matches = namesByNormalized[normalized] {
            if matches.count == 1 {
                return .success(matches[0])
            }
            return .failure(.ambiguousReference(ref))
        }
        if let uuid = UUID(uuidString: ref), knownIDs.contains(uuid) {
            return .success(uuid)
        }
        return .failure(.unknownReference(ref))
    }

    /// Records the id minted for a new resource's `resourceKey`, the
    /// counterpart of `bind(key:to:)`.
    mutating func bindResource(key: String, to id: UUID) {
        tempResourceKeys[key] = id
        knownResourceIDs.insert(id)
    }

    /// `resolve(_:)` against the resource tables — an `"@n"` handle, a
    /// resource name, a batch-local `resourceKey`, or an echoed UUID.
    mutating func bindMarker(key: String, to id: UUID) {
        let trimmed = key.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        tempMarkerKeys[trimmed] = id
        knownMarkerIDs.insert(id)
    }

    /// A `"%n"` handle, a key from this batch, a marker's name, or its UUID.
    func resolveMarker(_ ref: String) -> Result<UUID, ResolutionError> {
        let trimmed = ref.trimmingCharacters(in: .whitespacesAndNewlines)
        if let id = markerHandles[trimmed] { return .success(id) }
        if let id = tempMarkerKeys[trimmed] { return .success(id) }
        if let ids = markerNamesByNormalized[Self.normalize(trimmed)] {
            return ids.count == 1 ? .success(ids[0]) : .failure(.ambiguousReference(ref))
        }
        if let id = UUID(uuidString: trimmed), knownMarkerIDs.contains(id) { return .success(id) }
        return .failure(.unknownReference(ref))
    }

    func resolveResource(_ ref: String) -> Result<UUID, ResolutionError> {
        if let id = resourceHandles[ref] {
            return .success(id)
        }
        if let id = tempResourceKeys[ref] {
            return .success(id)
        }
        let normalized = Self.normalize(ref)
        if let matches = resourceNamesByNormalized[normalized] {
            if matches.count == 1 {
                return .success(matches[0])
            }
            return .failure(.ambiguousReference(ref))
        }
        if let uuid = UUID(uuidString: ref), knownResourceIDs.contains(uuid) {
            return .success(uuid)
        }
        return .failure(.unknownReference(ref))
    }
}
