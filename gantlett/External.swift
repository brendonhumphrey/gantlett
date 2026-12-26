import Foundation

// What a chart's objects stand for somewhere else (see
// `docs/spec/external-ids.md`): the connections a project lists, the
// references its objects and resources carry, and how a value that both
// sides hold is settled.

nonisolated extension JSONValue {
    var string: String? { if case .string(let value) = self { value } else { nil } }
    var array: [JSONValue]? { if case .array(let value) = self { value } else { nil } }
    var object: [String: JSONValue]? { if case .object(let value) = self { value } else { nil } }
    var double: Double? {
        switch self {
        case .integer(let value): Double(value)
        case .number(let value): value
        default: nil
        }
    }
}

/// Somewhere objects come from: a GitLab project, or an imported file.
/// Listed by the project and shared by its tabs. Never holds a token, or
/// anything else that is the person's own.
nonisolated struct Connection: Equatable, Identifiable, Sendable {
    var id = UUID()
    /// `gitlab`, `file`, and so on. One this build doesn't know is kept
    /// and ignored.
    var kind: String
    /// What the person sees.
    var name = ""
    /// A tracker's base address, its own numeric project ID as text, and
    /// the path for display, since a path can be renamed.
    var server = ""
    var project = ""
    var projectPath = ""
    /// Kind-specific choices.
    var options: [String: JSONValue] = [:]
    /// When, to the second, for display only.
    var lastRefreshed: Date?
    /// The keys this build doesn't know.
    var unknown: [String: JSONValue] = [:]

    init(id: UUID = UUID(), kind: String) {
        self.id = id
        self.kind = kind
    }

    init?(json: JSONValue) {
        guard var rest = json.object, let id = rest["id"]?.string.flatMap(UUID.init(uuidString:)),
              let kind = rest["kind"]?.string else { return nil }
        self.init(id: id, kind: kind)
        rest["id"] = nil
        rest["kind"] = nil
        name = rest.takeText("name")
        server = rest.takeText("server")
        project = rest.takeText("project")
        projectPath = rest.takeText("projectPath")
        if let value = rest["options"]?.object {
            options = value
            rest["options"] = nil
        }
        if let date = rest["lastRefreshed"]?.string.flatMap({ ISO8601DateFormatter().date(from: $0) }) {
            lastRefreshed = date
            rest["lastRefreshed"] = nil
        }
        unknown = rest
    }

    var json: JSONValue {
        var object = unknown
        object["id"] = .string(id.uuidString)
        object["kind"] = .string(kind)
        object.putText(name, "name")
        object.putText(server, "server")
        object.putText(project, "project")
        object.putText(projectPath, "projectPath")
        if !options.isEmpty { object["options"] = .object(options) }
        if let lastRefreshed { object["lastRefreshed"] = .string(ISO8601DateFormatter().string(from: lastRefreshed)) }
        return .object(object)
    }

    private static let dismissedKey = "dismissed"

    /// What was deleted from the chart, or disconnected, which a refresh
    /// mustn't bring back.
    var dismissed: [String] {
        get { options[Self.dismissedKey]?.array?.compactMap(\.string) ?? [] }
        set { options[Self.dismissedKey] = newValue.isEmpty ? nil : .array(newValue.map(JSONValue.string)) }
    }

    func isDismissed(_ reference: ExternalReference) -> Bool { dismissed.contains(reference.dismissalKey) }
}

/// The one thing elsewhere that an object or a resource stands for.
nonisolated struct ExternalReference: Equatable, Sendable {
    var connection: UUID
    /// `issue`, `milestone`, `user`, `row`, and so on.
    var kind: String
    /// Its permanent ID there, not the number people use.
    var id: String
    /// How people refer to it (`#42`), and its page.
    var key = ""
    var url = ""
    /// Only when two objects stand for one thing.
    var part = ""
    /// Each shared field's value when the two sides last matched, in the
    /// other side's terms.
    var synced: [String: JSONValue] = [:]
    /// The other side said there's no such thing when last asked: deleted,
    /// or hidden from us.
    var notFound = false
    var unknown: [String: JSONValue] = [:]

    init(connection: UUID, kind: String, id: String, key: String = "", url: String = "", part: String = "") {
        self.connection = connection
        self.kind = kind
        self.id = id
        self.key = key
        self.url = url
        self.part = part
    }

    /// Nil when `json` isn't a reference this build can use, which its
    /// owner then keeps untouched among its unknown keys.
    init?(json: JSONValue) {
        guard var rest = json.object, let connection = rest["connection"]?.string.flatMap(UUID.init(uuidString:)),
              let kind = rest["kind"]?.string, !kind.isEmpty, let id = rest["id"]?.string, !id.isEmpty else { return nil }
        self.init(connection: connection, kind: kind, id: id)
        for key in ["connection", "kind", "id"] { rest[key] = nil }
        key = rest.takeText("key")
        url = rest.takeText("url")
        part = rest.takeText("part")
        if let value = rest["synced"]?.object {
            synced = value
            rest["synced"] = nil
        }
        if case .bool(let value)? = rest["notFound"] {
            notFound = value
            rest["notFound"] = nil
        }
        unknown = rest
    }

    var json: JSONValue {
        var object = unknown
        object["connection"] = .string(connection.uuidString)
        object["kind"] = .string(kind)
        object["id"] = .string(id)
        object.putText(key, "key")
        object.putText(url, "url")
        object.putText(part, "part")
        if !synced.isEmpty { object["synced"] = .object(synced) }
        if notFound { object["notFound"] = .bool(true) }
        return .object(object)
    }

    /// Whether the two stand for the same thing. Names never come into it.
    func matches(_ other: ExternalReference) -> Bool {
        connection == other.connection && kind == other.kind && id == other.id && part == other.part
    }

    /// `issue/4211`, as `Connection.dismissed` lists it.
    var dismissalKey: String { ([kind, id] + (part.isEmpty ? [] : [part])).joined(separator: "/") }

    /// What was made up to draw a value the other side lacks.
    var guessed: [String: JSONValue] {
        get { synced["guessed"]?.object ?? [:] }
        set { synced["guessed"] = newValue.isEmpty ? nil : .object(newValue) }
    }
}

nonisolated private extension [String: JSONValue] {
    /// The text under `key`, taken out; anything that isn't text is left.
    mutating func takeText(_ key: String) -> String {
        guard let text = self[key]?.string else { return "" }
        self[key] = nil
        return text
    }

    mutating func putText(_ text: String, _ key: String) {
        if !text.isEmpty { self[key] = .string(text) }
    }
}

nonisolated enum Settling {
    /// How one field stands between the chart and the other side.
    enum Outcome: Sendable {
        /// Neither moved.
        case unchanged
        /// The other side changed: take its value, and agree on it.
        case take
        /// The chart changed: a change waiting to be pushed.
        case pending
        /// Both changed, to the same value.
        case agree
        /// Both changed, differently: keep the chart's, and ask.
        case clash
    }

    /// The settling table, all in the other side's terms. `agreed` is nil
    /// for a field never agreed, which `.null` (agreed that there's none)
    /// isn't. A chart still showing what was `guessed` for a missing value
    /// hasn't been changed by anybody.
    static func settle(chart: JSONValue, other: JSONValue, agreed: JSONValue?, guessed: JSONValue? = nil) -> Outcome {
        let otherChanged = other != agreed
        let chartChanged = chart != agreed && (guessed == nil || chart != guessed)
        guard chartChanged else { return otherChanged ? .take : .unchanged }
        guard otherChanged else { return .pending }
        return chart == other ? .agree : .clash
    }
}

nonisolated extension ChartProject {
    func connection(withID id: UUID) -> Connection? { connections.first { $0.id == id } }

    /// Whether some object on any tab already stands for `reference`.
    func holds(_ reference: ExternalReference) -> Bool {
        sheets.contains { $0.chart.items.contains { $0.external?.matches(reference) == true } }
    }

    /// The objects and resources whose reference an earlier one already
    /// holds, in a file that breaks the one-object-each rule. They're
    /// treated as unconnected. One object in the whole project, but one
    /// resource in each chart, since a chart has its own resources.
    var duplicateReferences: [(sheet: UUID, owner: UUID)] {
        var found: [(sheet: UUID, owner: UUID)] = []
        var objects: [ExternalReference] = []
        for sheet in sheets {
            var people: [ExternalReference] = []
            for item in sheet.chart.items {
                guard let reference = item.external else { continue }
                if objects.contains(where: reference.matches) { found.append((sheet.id, item.id)) } else { objects.append(reference) }
            }
            for resource in sheet.chart.resources {
                guard let reference = resource.external else { continue }
                if people.contains(where: reference.matches) { found.append((sheet.id, resource.id)) } else { people.append(reference) }
            }
        }
        return found
    }

    /// Remembers each reference that an edit took from a tab still there,
    /// so a refresh doesn't bring it back, and forgets any that returned.
    /// For edits only, never an undo, which restores what was remembered
    /// along with everything else.
    mutating func settleDismissed(since previous: ChartProject) {
        guard !connections.isEmpty else { return }
        // A tab deleted whole isn't its issues being turned away one by one.
        let remaining = Set(sheets.map(\.id))
        let before = Self.held(in: previous.sheets.filter { remaining.contains($0.id) })
        let now = Self.held(in: sheets)
        for index in connections.indices {
            let id = connections[index].id
            let held = now[id] ?? []
            let list = connections[index].dismissed
            let kept = list.filter { !held.contains($0) }
            let gone = (before[id] ?? []).subtracting(held).subtracting(kept).sorted()
            if kept + gone != list { connections[index].dismissed = kept + gone }
        }
    }

    private static func held(in sheets: [ChartSheet]) -> [UUID: Set<String>] {
        var held: [UUID: Set<String>] = [:]
        for sheet in sheets {
            for case let reference? in sheet.chart.items.map(\.external) {
                held[reference.connection, default: []].insert(reference.dismissalKey)
            }
        }
        return held
    }
}

nonisolated extension ChartProject {
    /// The page a reference is of, if it's on its connection's own server:
    /// a file can hold any address, and only that one is somewhere the
    /// person chose to go.
    func page(of reference: ExternalReference) -> URL? {
        func place(_ text: String) -> (scheme: String, host: String, port: Int)? {
            guard let parts = URLComponents(string: text), let scheme = parts.scheme?.lowercased(), ["http", "https"].contains(scheme),
                  let host = parts.host?.lowercased(), !host.isEmpty, parts.user == nil, parts.password == nil else { return nil }
            return (scheme, host, parts.port ?? (scheme == "https" ? 443 : 80))
        }
        guard let connection = connection(withID: reference.connection), let server = place(connection.server),
              let page = place(reference.url), page == server else { return nil }
        return URL(string: reference.url)
    }

    /// Forgets a connection and everything that stands for something in
    /// it. The objects stay.
    mutating func removeConnection(_ id: UUID) {
        connections.removeAll { $0.id == id }
        for sheet in sheets {
            var chart = sheet.chart
            for index in chart.items.indices where chart.items[index].external?.connection == id { chart.items[index].external = nil }
            for index in chart.resources.indices where chart.resources[index].external?.connection == id { chart.resources[index].external = nil }
            if chart != sheet.chart { setChart(chart, forSheet: sheet.id) }
        }
    }
}

/// Changes that belong to every state in the undo history rather than being
/// a step in it: what a push recorded, which undoing mustn't take back, or
/// the next refresh would read the person's own undo as news from the
/// other side. A state kept for undo remembers how many there were when it
/// was taken, and has the later ones made to it as it's put back.
nonisolated struct HistoryAmendments {
    private var changes: [(inout ChartProject) -> Void] = []

    var count: Int { changes.count }

    mutating func append(_ change: @escaping (inout ChartProject) -> Void) { changes.append(change) }

    func applied(to project: ChartProject, since count: Int) -> ChartProject {
        var project = project
        for change in changes[count...] { change(&project) }
        return project
    }
}
