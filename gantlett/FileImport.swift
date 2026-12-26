import Foundation

/// Importing a file again (see `docs/spec/external-ids.md`, "Merging an
/// import"): what an imported row's object remembers, and settling a later
/// copy of the file against the chart as it is by then.
nonisolated enum FileImport {
    static let kind = "file"
    static let rowKind = "row"
    private static let sheetKey = "sheet"

    /// A change made on the chart that the file had also made, differently,
    /// and which gave way to the file's.
    struct Override: Equatable, Sendable {
        var item: UUID
        var field: String
        var chart: JSONValue
        var file: JSONValue
    }

    /// What an update did, or would do.
    struct Result: Equatable, Sendable {
        var updated: [UUID] = []
        var added: [UUID] = []
        var overrides: [Override] = []
        /// Tasks whose rows aren't in the file any more.
        var missing: [UUID] = []
        /// So few rows are still called what they were that this may be
        /// another plan, whose IDs only happen to be the same.
        var looksDifferent = false
    }

    // MARK: - Connections

    /// The import the tab's tasks came from: the one most of them did.
    static func connection(on sheet: UUID, in project: ChartProject) -> Connection? {
        let items = project.sheet(withID: sheet)?.chart.items ?? []
        return project.connections.filter { $0.kind == kind }
            .map { connection in (connection, items.count { key(of: $0, from: connection.id) != nil }) }
            .filter { $0.1 > 0 }.max { $0.1 < $1.1 }?.0
    }

    static func sheetName(of connection: Connection) -> String? { connection.options[sheetKey]?.string }

    private static func key(of item: GanttItem, from connection: UUID) -> String? {
        guard let reference = item.external, reference.connection == connection, reference.kind == rowKind else { return nil }
        return reference.id
    }

    // MARK: - Importing

    /// Replaces the chart on `sheet` with the file's, whose rows are
    /// remembered if they can be. Returns the connection, if so.
    @discardableResult
    static func replace(_ project: inout ChartProject, sheet: UUID, with plan: ImportedPlan, fileName: String, now: Date = .now) -> UUID? {
        guard let old = project.sheet(withID: sheet)?.chart else { return nil }
        var chart = ChartCommand.importChart(plan.chart).run(on: old)?.chart ?? old
        chart.settleDerivedFields()
        var made: Connection?
        if !plan.keys.isEmpty {
            var connection = Connection(kind: kind)
            describe(&connection, plan, fileName, now)
            for (id, key) in plan.keys {
                guard let item = plan.chart.item(withID: id) else { continue }
                let agreed = values(of: item, in: plan.chart, key: { plan.keys[$0.id] })
                chart.change(id) {
                    $0.external = ExternalReference(connection: connection.id, kind: rowKind, id: key)
                    $0.external?.synced = agreed
                }
            }
            for id in plan.keys.keys { recordGuesses(Set(fields(of: plan)), for: id, from: connection.id, in: &chart) }
            made = connection
        }
        project.setChart(chart, forSheet: sheet)
        let used = Set(project.sheets.flatMap(\.chart.items).compactMap(\.external?.connection))
        project.connections.removeAll { $0.kind == kind && !used.contains($0.id) }
        if let made { project.connections.append(made) }
        return made?.id
    }

    private static func describe(_ connection: inout Connection, _ plan: ImportedPlan, _ fileName: String, _ now: Date) {
        connection.name = fileName
        connection.options[sheetKey] = plan.source.sheet.map(JSONValue.string)
        connection.lastRefreshed = Date(timeIntervalSince1970: now.timeIntervalSince1970.rounded(.down))
    }

    /// Settles the file against the chart its rows are on, adding what's new
    /// and deleting nothing. The same file again changes nothing.
    static func update(_ project: inout ChartProject, sheet: UUID, connection id: UUID, with plan: ImportedPlan, fileName: String,
                       now: Date = .now) -> Result {
        var result = Result()
        guard var chart = project.sheet(withID: sheet)?.chart, let connection = project.connection(withID: id), connection.kind == kind,
              !plan.keys.isEmpty else { return result }
        func chartKey(_ item: GanttItem) -> String? { key(of: item, from: id) }
        func fileKey(_ item: GanttItem) -> String? { plan.keys[item.id] }

        // Who stands for each row here; the first, in a file with two.
        var held: [String: UUID] = [:]
        for item in chart.items { if let key = chartKey(item), held[key] == nil { held[key] = item.id } }
        let elsewhere = Set(project.sheets.filter { $0.id != sheet }.flatMap(\.chart.items).compactMap(chartKey))
        let rows = plan.chart.items
        let inFile = Set(plan.keys.values)

        // Everything is settled against the chart as it was, then done.
        let fields = fields(of: plan)
        var taking: [(item: UUID, row: GanttItem, fields: Set<String>, theirs: [String: JSONValue])] = []
        var landed: [UUID: Set<String>] = [:]
        var matched = 0, similar = 0
        for row in rows {
            guard let key = fileKey(row), let itemID = held[key], let item = chart.item(withID: itemID), var reference = item.external else { continue }
            let theirs = values(of: row, in: plan.chart, key: fileKey), ours = values(of: item, in: chart, key: chartKey)
            matched += 1
            if areSimilar(reference.synced[ImportField.name.rawValue]?.string ?? item.name, row.name) { similar += 1 }
            func outcome(_ field: String) -> Settling.Outcome {
                Settling.settle(chart: ours[field] ?? .null, other: theirs[field] ?? .null, agreed: reference.synced[field] ?? .null,
                                guessed: reference.guessed[field])
            }
            let kindField = ImportField.kind.rawValue
            let changesKind = fields.contains(kindField) && [.take, .clash].contains(outcome(kindField))
            let becomes = changesKind ? row.kind : item.kind
            // A summary that turns into a task has had no dates of its own.
            let takesAll = item.kind == .summary && becomes != .summary
            var taken: Set<String> = [], settled: Set<String> = []
            for field in fields {
                let value = theirs[field] ?? .null
                if isDerived(field, kind: becomes, item: item) {
                    reference.synced[field] = theirs[field]
                    reference.guessed[field] = nil
                    continue
                }
                switch takesAll && isDerived(field, kind: .summary, item: item) ? .take : outcome(field) {
                case .unchanged:
                    settled.insert(field)
                    continue
                case .pending:
                    continue
                case .agree: break
                case .take: taken.insert(field)
                case .clash:
                    taken.insert(field)
                    result.overrides.append(Override(item: itemID, field: field, chart: ours[field] ?? .null, file: value))
                }
                settled.insert(field)
                reference.synced[field] = theirs[field]
            }
            reference.notFound = false
            chart.change(itemID) { $0.external = reference }
            landed[itemID] = settled
            if !taken.isEmpty {
                taking.append((itemID, row, taken, theirs))
                result.updated.append(itemID)
            }
        }
        result.looksDifferent = similar * 2 < matched || matched == 0

        // What's new goes in the row it's in, beneath the nearest before it.
        /// The object to put something in, for a row in `parent` in the file.
        func holder(_ parent: UUID?) -> UUID? {
            var above = parent
            while let row = above.flatMap(plan.chart.item(withID:)) {
                if let id = fileKey(row).flatMap({ held[$0] }), chart.item(withID: id)?.kind == .summary { return id }
                above = row.parentID
            }
            return nil
        }
        // A task that now holds others has to be able to first.
        for take in taking where take.fields.contains(ImportField.kind.rawValue) && take.row.kind == .summary {
            chart.change(take.item) {
                $0.kind = .summary
                $0.resourceIDs = []
                $0.allocatedHours = nil
            }
            chart.dependencies.removeAll { $0.fromID == take.item || $0.toID == take.item }
        }
        for (index, row) in rows.enumerated() {
            guard let key = fileKey(row), held[key] == nil, !elsewhere.contains(key) else { continue }
            var reference = ExternalReference(connection: id, kind: rowKind, id: key)
            guard !connection.isDismissed(reference) else { continue }
            reference.synced = values(of: row, in: plan.chart, key: fileKey)
            var item = row
            let parent = holder(row.parentID)
            item.parentID = parent
            item.external = reference
            item.startDay = Double(chart.dayIndex(plan.chart.calendarDay(Int(row.startDay))) ?? 0)
            item.resourceIDs = row.resourceIDs.compactMap { resource($0, from: plan.chart, in: &chart) }
            item.markers = row.markers.compactMap { value in marker(value, from: plan.chart, in: &chart) }
            let above = rows[..<index].last { other in
                other.parentID == row.parentID && fileKey(other).flatMap { held[$0] }.flatMap(chart.item(withID:))?.parentID == parent
            }.flatMap { fileKey($0).flatMap { held[$0] } }
            item.row = chart.openRow(below: above.map { chart.foot(of: $0) } ?? parent.flatMap { chart.item(withID: $0)?.row } ?? chart.lastRow)
            chart.items.append(item)
            held[key] = item.id
            landed[item.id] = Set(fields)
            result.added.append(item.id)
        }

        for take in taking {
            if take.fields.contains(ImportField.parent.rawValue) {
                let parent = holder(take.row.parentID), block = chart.descendantIDs(of: take.item).union([take.item])
                if parent != chart.item(withID: take.item)?.parentID, parent.map({ !block.contains($0) }) ?? true {
                    chart.move(take.item, into: parent, below: parent.map { chart.foot(of: $0, except: block) } ?? chart.lastRow)
                }
            }
        }
        for take in taking { apply(take.fields, of: take.row, theirs: take.theirs, from: plan, to: take.item, in: &chart) }
        // Links last, once everything they join is here.
        let links = taking.filter { $0.fields.contains(ImportField.predecessors.rawValue) }.map { ($0.item, $0.row) }
            + result.added.compactMap { added in plan.chart.item(withID: added).map { (added, $0) } }
        let relinked = Set(links.map(\.0)), fromFile = Set(chart.items.filter { chartKey($0) != nil }.map(\.id))
        chart.dependencies.removeAll { relinked.contains($0.toID) && fromFile.contains($0.fromID) }
        for (item, row) in links {
            for link in plan.chart.dependencies where link.toID == row.id {
                guard let from = plan.keys[link.fromID].flatMap({ held[$0] }), from != item,
                      chart.item(withID: from)?.isConnectable == true, chart.item(withID: item)?.isConnectable == true,
                      !chart.dependencies.contains(where: { $0.fromID == from && $0.toID == item }),
                      !chart.wouldCreateCycle(from: from, to: item) else { continue }
                chart.dependencies.append(Dependency(fromID: from, toID: item, type: link.type))
            }
        }

        for item in chart.items {
            guard let key = chartKey(item), held[key] == item.id, !inFile.contains(key), !plan.source.leftOutKeys.contains(key) else { continue }
            chart.change(item.id) { $0.external?.notFound = true }
            result.missing.append(item.id)
        }

        if !taking.isEmpty || !result.added.isEmpty { chart.settleAfterRefresh() }
        for (item, fields) in landed { recordGuesses(fields, for: item, from: id, in: &chart) }

        guard chart != project.sheet(withID: sheet)?.chart else { return result }
        project.setChart(chart, forSheet: sheet)
        if let index = project.connections.firstIndex(where: { $0.id == id }) { describe(&project.connections[index], plan, fileName, now) }
        return result
    }

    /// Makes `item` say what the row does, in `fields`, but for where it is
    /// and what it follows.
    private static func apply(_ fields: Set<String>, of row: GanttItem, theirs: [String: JSONValue], from plan: ImportedPlan,
                              to id: UUID, in chart: inout ChartModel) {
        func has(_ field: ImportField) -> Bool { fields.contains(field.rawValue) }
        if has(.kind), row.kind != .summary, chart.children(of: id).isEmpty {
            chart.change(id) { $0.kind = row.kind }
        }
        let resources = has(.resources) ? row.resourceIDs.compactMap { resource($0, from: plan.chart, in: &chart) } : nil
        chart.change(id) {
            if has(.name) { $0.name = row.name }
            if has(.notes) { $0.notes = row.notes }
            if has(.complete) { $0.percentComplete = row.percentComplete }
            if has(.deadline) { $0.deadline = row.deadline }
            if has(.repeats) { $0.recurrence = row.recurrence }
            if has(.work) { $0.allocatedHours = row.allocatedHours }
            if let resources { $0.resourceIDs = resources }
            if has(.baselineStart) { $0.baselineStart = row.baselineStart }
            if has(.baselineFinish) { $0.baselineFinish = row.baselineFinish }
            // Half a baseline is none: the file's other end completes it.
            if ($0.baselineStart == nil) != ($0.baselineFinish == nil) {
                $0.baselineStart = row.baselineStart
                $0.baselineFinish = row.baselineFinish
            }
        }
        // A marker and its note are one thing on the chart.
        let named = Set(fields.compactMap { field in [markerPrefix, notePrefix].first(where: field.hasPrefix).map { String(field.dropFirst($0.count)) } })
        for name in named {
            let was = chart.item(withID: id)?.markers.first { value in isMarker(value.markerID, named: name, in: chart) }
            let now = row.markers.first { value in isMarker(value.markerID, named: name, in: plan.chart) }
            var value = fields.contains(markerPrefix + name) ? now.flatMap { marker($0, from: plan.chart, in: &chart) } : was
            if value != nil { value?.note = (fields.contains(notePrefix + name) ? now : was)?.note ?? "" }
            chart.change(id) { item in
                item.markers.removeAll { $0.markerID == was?.markerID || $0.markerID == value?.markerID }
                if let value { item.markers.append(value) }
            }
        }

        guard let item = chart.item(withID: id), item.kind != .summary else { return }
        guard has(.start) || has(.finish) || has(.kind) else {
            // The dates are what's agreed; who does it doesn't change them.
            if has(.resources) { chart.setSpan(of: id, from: Int(item.startDay.rounded(.down)), through: GitLab.lastDay(of: item)) }
            return
        }
        var start = has(.start) ? chart.dayIndex(theirs[ImportField.start.rawValue]?.string) : nil
        var finish = has(.finish) ? chart.dayIndex(theirs[ImportField.finish.rawValue]?.string) : nil
        start = start ?? finish.map { min($0, Int(item.startDay.rounded(.down))) } ?? Int(item.startDay.rounded(.down))
        finish = max(start!, finish ?? GitLab.lastDay(of: item))
        if item.kind == .milestone {
            chart.change(id) {
                $0.startDay = Double(start!)
                $0.durationDays = 0
            }
        } else {
            chart.setSpan(of: id, from: start!, through: finish!)
        }
    }

    /// The chart's resource by the name one has in the file, added if
    /// there's none.
    private static func resource(_ id: UUID, from source: ChartModel, in chart: inout ChartModel) -> UUID? {
        guard var resource = source.resource(withID: id) else { return nil }
        if let known = chart.resources.first(where: { $0.name.caseInsensitiveCompare(resource.name) == .orderedSame }) { return known.id }
        resource.color = Resource.palette[chart.resources.count % Resource.palette.count]
        chart.resources.append(resource)
        return resource.id
    }

    private static func marker(_ value: MarkerValue, from source: ChartModel, in chart: inout ChartModel) -> MarkerValue? {
        guard let definition = source.marker(withID: value.markerID) else { return nil }
        var value = value
        guard let known = chart.markers.first(where: { $0.name.caseInsensitiveCompare(definition.name) == .orderedSame }) else {
            chart.markers.append(definition)
            return value
        }
        value.markerID = known.id
        guard known.kind == .level else {
            value.level = nil
            return value
        }
        // A level this marker doesn't have is dropped, not guessed at.
        guard let level = value.level.flatMap({ definition.levels.indices.contains($0) ? definition.levels[$0] : nil }),
              let index = known.levels.firstIndex(where: { $0.caseInsensitiveCompare(level) == .orderedSame }) else { return nil }
        value.level = index
        return value
    }

    private static func isMarker(_ id: UUID, named name: String, in chart: ChartModel) -> Bool {
        chart.marker(withID: id)?.name.caseInsensitiveCompare(name) == .orderedSame
    }

    // MARK: - Values

    private static let markerPrefix = "marker:", notePrefix = "note:"

    /// What the file says something about, by the names it's agreed under.
    private static func fields(of plan: ImportedPlan) -> [String] {
        var fields = ImportField.allCases.filter { plan.source.columns?.contains($0) ?? true }.map(\.rawValue)
        for marker in plan.source.markers {
            fields.append(markerPrefix + marker.name)
            if plan.source.noteColumns?.contains(marker.name.lowercased()) ?? true { fields.append(notePrefix + marker.name) }
        }
        return fields
    }

    /// An item in the file's terms, without what's empty. `key` gives the ID
    /// of the row an item stands for.
    static func values(of item: GanttItem, in chart: ChartModel, key: (GanttItem) -> String?) -> [String: JSONValue] {
        var values: [String: JSONValue] = [:]
        func put(_ field: ImportField, _ value: JSONValue?) { values[field.rawValue] = value }
        put(.name, .string(item.name))
        put(.kind, .string(item.kind.rawValue))
        put(.start, .string(chart.calendarDay(Int(item.startDay.rounded(.down)))))
        put(.finish, .string(chart.calendarDay(GitLab.lastDay(of: item))))
        if !item.notes.isEmpty { put(.notes, .string(item.notes)) }
        if item.percentComplete != 0 { put(.complete, .number(item.percentComplete)) }
        put(.work, item.allocatedHours.map(JSONValue.number))
        put(.deadline, item.deadline.map { .string(Holiday(date: $0, name: "").dayString) })
        put(.repeats, item.activeRecurrence.map { .string($0.text) })
        if let planned = chart.baselineDays(for: item) {
            let start = Int(planned.start.rounded())
            put(.baselineStart, .string(chart.calendarDay(start)))
            put(.baselineFinish, .string(chart.calendarDay(max(start, Int(planned.end.rounded()) - 1))))
        }
        let people = item.resourceIDs.compactMap { chart.resource(withID: $0)?.name }.sorted()
        if !people.isEmpty { put(.resources, .array(people.map(JSONValue.string))) }
        let links = chart.dependencies.filter { $0.toID == item.id }
            .compactMap { link in chart.item(withID: link.fromID).flatMap(key).map { $0 + link.type.shortName } }.sorted()
        if !links.isEmpty { put(.predecessors, .array(links.map(JSONValue.string))) }
        // The nearest that's a row, so a group made on the chart is the
        // person's own business.
        var above = item.parentID, visited: Set<UUID> = []
        while let id = above, visited.insert(id).inserted, let parent = chart.item(withID: id) {
            if let key = key(parent) {
                put(.parent, .string(key))
                break
            }
            above = parent.parentID
        }
        for value in item.markers {
            guard let marker = chart.marker(withID: value.markerID) else { continue }
            let level = value.level.flatMap { marker.levels.indices.contains($0) ? marker.levels[$0] : nil }
            values[markerPrefix + marker.name] = marker.kind == .level ? level.map(JSONValue.string) : .bool(true)
            if !value.note.isEmpty { values[notePrefix + marker.name] = .string(value.note) }
        }
        return values
    }

    /// Whether the chart works a field out for itself.
    private static func isDerived(_ field: String, kind: PrimitiveKind, item: GanttItem) -> Bool {
        switch ImportField(rawValue: field) {
        case .start, .complete, .resources, .work: kind == .summary
        case .finish: kind == .summary || (item.isEffortDriven && item.kind == kind)
        default: false
        }
    }

    /// What the chart shows, once settled, wherever that isn't what the file
    /// gave: a start moved off a day nobody works, say. All of it is the
    /// chart's doing, so none of it counts later as somebody's change.
    private static func recordGuesses(_ fields: Set<String>, for id: UUID, from connection: UUID, in chart: inout ChartModel) {
        guard let item = chart.item(withID: id), var reference = item.external else { return }
        let shown = values(of: item, in: chart, key: { key(of: $0, from: connection) })
        for field in fields {
            let isAsGiven = isDerived(field, kind: item.kind, item: item) || (shown[field] ?? .null) == (reference.synced[field] ?? .null)
            reference.guessed[field] = isAsGiven ? nil : shown[field] ?? .null
        }
        if reference != item.external { chart.change(id) { $0.external = reference } }
    }

    /// Whether two names could be one task's: half the words of the shorter
    /// are in the longer.
    static func areSimilar(_ a: String, _ b: String) -> Bool {
        func words(_ text: String) -> Set<String> {
            Set(text.lowercased().split { !$0.isLetter && !$0.isNumber }.map(String.init))
        }
        let a = words(a), b = words(b)
        guard !a.isEmpty, !b.isEmpty else { return a.isEmpty && b.isEmpty }
        return a.intersection(b).count * 2 >= min(a.count, b.count)
    }

    // MARK: - Words

    /// "4 would change, 2 would be added, and 1 isn't in the file any more."
    static func forecast(_ result: Result) -> String {
        var parts: [String] = []
        if !result.updated.isEmpty { parts.append("\(result.updated.count) would change") }
        if !result.added.isEmpty { parts.append("\(result.added.count) would be added") }
        if !result.missing.isEmpty { parts.append(result.missing.count == 1 ? "1 isn’t in the file any more" : "\(result.missing.count) aren’t in the file any more") }
        guard !parts.isEmpty else { return "Nothing would change." }
        let clashes = switch result.overrides.count {
        case 0: ""
        case 1: " 1 change of yours would be replaced by the file’s."
        case let count: " \(count) changes of yours would be replaced by the file’s."
        }
        return "Of its tasks, " + parts.formatted(.list(type: .and).locale(Locale(identifier: "en"))) + "." + clashes
    }

    /// "Prototype: finish 20 Jan 2026 → 23 Jan 2026".
    static func text(of override: Override, in chart: ChartModel) -> String {
        let name = chart.item(withID: override.item)?.name ?? ""
        let field = ImportField(rawValue: override.field)
        let label = switch field {
        case .complete: "% complete"
        case .baselineStart: "baseline start"
        case .baselineFinish: "baseline finish"
        case .parent: "summary"
        case nil: String(override.field.drop { $0 != ":" }.dropFirst()) + (override.field.hasPrefix(notePrefix) ? " note" : "")
        case let field?: field.rawValue
        }
        func text(_ value: JSONValue) -> String {
            switch value {
            case .null: return "none"
            case .bool(let isOn): return isOn ? "on" : "off"
            case .array(let list): return list.compactMap(\.string).joined(separator: ", ")
            case .string(let text):
                if field == .parent { return chart.items.first { $0.external?.id == text }?.name ?? text }
                if [.start, .finish, .deadline, .baselineStart, .baselineFinish].contains(field), let day = Holiday.parse(text) {
                    return day.formatted(date: .abbreviated, time: .omitted)
                }
                return text
            default: return value.double.map { $0.formatted() } ?? ""
            }
        }
        // Notes can be pages long.
        guard field != .notes, !override.field.hasPrefix(notePrefix) else { return "\(name): \(label)" }
        return "\(name): \(label) \(text(override.chart)) → \(text(override.file))"
    }
}

/// Where imported files are on this machine, by their connection. Never in
/// the chart, which would tell whoever is sent it about this computer.
enum ImportedFiles {
    private static let key = "ImportedFiles"
    static let limit = 50

    /// Oldest first.
    private static var stored: [[String: Any]] {
        get { UserDefaults.standard.array(forKey: key) as? [[String: Any]] ?? [] }
        set { UserDefaults.standard.set(Array(newValue.suffix(limit)), forKey: key) }
    }

    #if os(macOS)
    static func note(_ url: URL, for connection: UUID) {
        let bookmark = (try? url.bookmarkData(options: [.withSecurityScope, .securityScopeAllowOnlyReadAccess], includingResourceValuesForKeys: nil, relativeTo: nil))
            ?? (try? url.bookmarkData())
        guard let bookmark else { return }
        stored = stored.filter { $0["connection"] as? String != connection.uuidString } + [["connection": connection.uuidString, "bookmark": bookmark]]
    }

    /// What the file holds now, and where it is, or nil if this machine
    /// doesn't know, or it has gone.
    static func read(for connection: UUID) -> (url: URL, data: Data)? {
        guard let bookmark = stored.first(where: { $0["connection"] as? String == connection.uuidString })?["bookmark"] as? Data else { return nil }
        var isStale = false
        guard let url = (try? URL(resolvingBookmarkData: bookmark, options: .withSecurityScope, relativeTo: nil, bookmarkDataIsStale: &isStale))
            ?? (try? URL(resolvingBookmarkData: bookmark, bookmarkDataIsStale: &isStale)) else { return nil }
        let isScoped = url.startAccessingSecurityScopedResource()
        defer { if isScoped { url.stopAccessingSecurityScopedResource() } }
        guard let data = try? Data(contentsOf: url) else { return nil }
        if isStale { note(url, for: connection) }
        return (url, data)
    }
    #endif
}
