import Foundation

/// CSV import and export of a chart's task list, as a flat table with a
/// header row — the format a spreadsheet, a ticket export, or a
/// hand-typed plan actually arrives in.
///
/// ```
/// ID,Name,Type,Outline Level,Start,Finish,Duration (days),Work (hours),% Complete,Resources,Predecessors,Notes
/// 1,Build phase,Summary,1,2026-01-05,2026-01-23,15,,33,,,
/// 2,Design,Task,2,2026-01-05,2026-01-09,5,40,100,Alice,,First cut
/// 3,Implement,Task,2,2026-01-12,2026-01-23,10,,0,Build Team[300%],2FS,
/// 4,Ship,Milestone,1,2026-01-26,2026-01-26,0,,0,,3FS,
/// ```
///
/// Two conventions in there are MS Project's rather than this app's,
/// because they're what a file arriving from elsewhere will already be
/// using:
///
/// - **Outline Level** expresses nesting: 1 is top level, and a row
///   nests under the nearest preceding row of a shallower level.
/// - **Predecessors** name a row's `ID` followed by the two-letter
///   relationship code (`2FS`, `2SS`, `2FF`, `2SF`), with a bare `2`
///   meaning finish-to-start. A trailing lag (`2FS+3d`) is parsed and
///   then ignored: Gantlett's lag is the gap between the dates, so the
///   file's own Start/Finish columns *are* the lag, and applying it
///   twice would push the task out. Export writes each link's lag, in
///   working days, as MS Project's "d" counts them.
///
/// The one thing this format is asked to carry and can't is a
/// resource's work calendar — which weekdays it works and how long its
/// day is has nowhere to go in a single flat table of tasks. Its
/// availability does, via the `Alice[300%]` suffix MS Project uses for
/// assignment units, so a three-person team survives the trip; the
/// calendar falls back to `WorkCalendar.standard`, and a resource
/// nobody is allocated to has no row to appear in at all. Export to
/// MSPDI instead when that matters — see `MSPDIInterchange`.
nonisolated enum CSVInterchange {

    // MARK: - Columns

    /// The columns written on export and recognized on import. Import
    /// matches on a squashed, lowercased form of the header cell (see
    /// `Field.matching`), so "Duration (days)", "duration", and
    /// "Duration_Days" all land on the same field and a file need
    /// neither include every column nor put them in this order.
    enum Field: CaseIterable {
        case id, uniqueID, name, type, outlineLevel, start, finish, duration, work, percentComplete, resources, predecessors, notes,
             baselineStart, baselineFinish, deadline, repeats

        var header: String {
            switch self {
            case .id: "ID"
            case .uniqueID: "Unique ID"
            case .name: "Name"
            case .type: "Type"
            case .outlineLevel: "Outline Level"
            case .start: "Start"
            case .finish: "Finish"
            case .duration: "Duration (days)"
            case .work: "Work (hours)"
            case .percentComplete: "% Complete"
            case .resources: "Resources"
            case .predecessors: "Predecessors"
            case .notes: "Notes"
            case .baselineStart: "Baseline Start"
            case .baselineFinish: "Baseline Finish"
            case .deadline: "Deadline"
            case .repeats: "Repeats"
            }
        }

        /// Every squashed header spelling that maps onto this field,
        /// covering the names MS Project, Jira, and Smartsheet use for
        /// the same column alongside this app's own.
        var aliases: [String] {
            switch self {
            case .id: ["id", "uid", "no", "num", "number", "row", "taskid"]
            // Read only: one that stays a row's own as rows come and go,
            // where MS Project's "ID" is the row's place in the list.
            case .uniqueID: ["uniqueid", "issuekey"]
            case .name: ["name", "task", "taskname", "title", "summary", "description", "activity"]
            case .type: ["type", "kind", "tasktype"]
            case .outlineLevel: ["outlinelevel", "level", "indent", "outline", "wbslevel"]
            case .start: ["start", "startdate", "begin", "begindate", "from"]
            case .finish: ["finish", "finishdate", "end", "enddate", "due", "duedate", "to"]
            case .duration: ["duration", "durationdays", "days", "length"]
            case .work: ["work", "workhours", "hours", "effort", "efforthours", "allocatedhours"]
            case .percentComplete: ["complete", "percentcomplete", "pctcomplete", "progress", "done"]
            case .resources: ["resources", "resource", "resourcenames", "assignedto", "assignee", "owner", "who"]
            case .predecessors: ["predecessors", "predecessor", "dependson", "dependencies", "after"]
            case .notes: ["notes", "note", "comment", "comments", "detail", "details"]
            case .baselineStart: ["baselinestart", "baselinestartdate", "plannedstart", "originalstart"]
            case .baselineFinish: ["baselinefinish", "baselinefinishdate", "baselineend", "plannedfinish",
                                   "plannedend", "originalfinish", "originalend"]
            case .deadline: ["deadline", "finishby", "mustfinishby", "completeby"]
            case .repeats: ["repeats", "repeat", "recurrence", "recurs"]
            }
        }

        /// Reduces a header cell to the form `aliases` are written in:
        /// letters and digits only, lowercased, so punctuation, spacing,
        /// and units in parentheses can't cause a miss.
        static func squash(_ header: String) -> String {
            header.lowercased().filter { $0.isLetter || $0.isNumber }
        }

        static func matching(_ header: String) -> Field? {
            let squashed = squash(header)
            guard !squashed.isEmpty else { return nil }
            // An exact alias wins over a prefix match, so "Start" can't
            // be claimed by a field that merely begins the same way.
            if let exact = exactly(squashed) { return exact }
            // Not the shortest, or "Total" would be "to", nor the IDs, or
            // "Number of people" would be one.
            return allCases.first { field in
                field != .id && field != .uniqueID && field.aliases.contains { $0.count > 2 && squashed.hasPrefix($0) }
            }
        }

        static func exactly(_ squashed: String) -> Field? { allCases.first { $0.aliases.contains(squashed) } }
    }

    /// Which column holds what, from a table's header row.
    struct Header {
        var columns: [Field: Int] = [:]
        var markers: [(index: Int, marker: InterchangeMarker)] = []
        var notes: [String: Int] = [:]

        /// Marker columns are told apart by their "Marker:" prefix first, so
        /// a standard field's loose matching can never claim one. Then the
        /// exact names, wherever they are, before the near ones, so that MS
        /// Project's "Task Mode" isn't the name when "Name" comes after it.
        init(_ cells: [String]) {
            var rest: [(index: Int, cell: String)] = []
            for (index, cell) in cells.enumerated() {
                if let name = MarkerColumn.noteName(cell) {
                    notes[name.lowercased()] = index
                } else if let marker = MarkerColumn.marker(cell) {
                    markers.append((index, marker))
                } else {
                    rest.append((index, cell))
                }
            }
            for (index, cell) in rest {
                if let field = Field.exactly(Field.squash(cell)), columns[field] == nil { columns[field] = index }
            }
            for (index, cell) in rest where Field.exactly(Field.squash(cell)) == nil {
                if let field = Field.matching(cell), columns[field] == nil { columns[field] = index }
            }
        }

        /// Whether a row of a spreadsheet, which may have a title above its
        /// table, is the one naming the columns.
        var isTaskTable: Bool { columns[.name] != nil && (columns[.start] != nil || columns[.finish] != nil) }

        func field(at index: Int) -> Field? { columns.first { $0.value == index }?.key }
    }

    /// The standard header a table's header cell stands for ("Owner" is
    /// "Resources", "Due" is "Finish"), or nil when it names no column
    /// this reader knows. The picture reader (`PicturePlanReader`) names
    /// its columns through this, so a table photographed and a table
    /// typed are read by one set of words.
    static func standardHeader(for cell: String) -> String? {
        Field.matching(cell)?.header
    }

    /// How a marker is written as a column: "Marker: Extra test required"
    /// for a flag, "Marker: Risk (Low / Medium / High)" for a level marker,
    /// whose levels a spreadsheet would otherwise have no way to order, and
    /// "Marker note: Risk" for its notes. The prefix is what keeps an
    /// arbitrary extra column (Cost, Owner…) from being read as a marker.
    enum MarkerColumn {
        static func header(for marker: InterchangeMarker) -> String {
            marker.levels.isEmpty ? "Marker: \(marker.name)" : "Marker: \(marker.name) (\(marker.levels.joined(separator: " / ")))"
        }

        static func noteHeader(for name: String) -> String { "Marker note: \(name)" }

        static func noteName(_ header: String) -> String? {
            let trimmed = header.trimmingCharacters(in: .whitespaces)
            guard trimmed.lowercased().hasPrefix("marker note:") else { return nil }
            let name = trimmed.dropFirst("marker note:".count).trimmingCharacters(in: .whitespaces)
            return name.isEmpty ? nil : name
        }

        static func marker(_ header: String) -> InterchangeMarker? {
            let trimmed = header.trimmingCharacters(in: .whitespaces)
            guard trimmed.lowercased().hasPrefix("marker:") else { return nil }
            var name = trimmed.dropFirst("marker:".count).trimmingCharacters(in: .whitespaces)
            var levels: [String] = []
            if name.hasSuffix(")"), let open = name.range(of: " (", options: .backwards) {
                levels = name[open.upperBound..<name.index(before: name.endIndex)]
                    .split(separator: "/").map { $0.trimmingCharacters(in: .whitespaces) }.filter { !$0.isEmpty }
                name = String(name[..<open.lowerBound]).trimmingCharacters(in: .whitespaces)
            }
            return name.isEmpty ? nil : InterchangeMarker(name: name, levels: levels)
        }
    }

    // MARK: - Writing

    static func write(_ project: InterchangeProject) throws -> Data {
        /// Availability by lowercased name, so the `Alice[300%]` suffix
        /// can be attached to a task's allocation — the task rows are
        /// the only place a resource appears in this format.
        let availabilityByName = Dictionary(
            project.resources.map { ($0.name.lowercased(), $0.availability) },
            uniquingKeysWith: { first, _ in first }
        )

        // Markers follow the standard columns: one per marker, and a note
        // column beside it when any value has a note.
        let markerColumns = project.markers.map { marker in
            (marker: marker,
             hasNotes: project.tasks.contains { $0.markers.contains { $0.marker == marker.name && !$0.note.isEmpty } })
        }
        // Deadlines and repeats have a column only when something has one.
        let fields = Field.allCases.filter { field in
            switch field {
            case .uniqueID: false
            case .deadline: project.tasks.contains { $0.deadline != nil }
            case .repeats: project.tasks.contains { $0.recurrence != nil }
            default: true
            }
        }
        var header = fields.map(\.header)
        for column in markerColumns {
            header.append(MarkerColumn.header(for: column.marker))
            if column.hasNotes { header.append(MarkerColumn.noteHeader(for: column.marker.name)) }
        }
        var rows: [[String]] = [header]
        for task in project.tasks {
            let startDay = dayNumber(task.start)
            let finishDay = dayNumber(task.finish)
            let duration = task.kind == .milestone ? 0 : max(1, finishDay - startDay + 1)
            rows.append(fields.map { field in
                switch field {
                case .id: task.externalID
                case .uniqueID: ""
                case .name: task.name
                case .type: typeName(for: task.kind)
                case .outlineLevel: String(task.outlineLevel)
                case .start: Self.dateFormatter.string(from: task.start)
                case .finish: Self.dateFormatter.string(from: task.finish)
                case .duration: String(duration)
                case .work: task.workHours.map(number) ?? ""
                case .percentComplete: task.percentComplete == 0 ? "0" : number(task.percentComplete)
                case .resources: task.resourceNames.map { name in
                    let availability = availabilityByName[name.lowercased()] ?? 1
                    guard abs(availability - 1) > 0.0001 else { return name }
                    return "\(name)[\(number(availability * 100))%]"
                }.joined(separator: "; ")
                case .predecessors: task.predecessors
                    .map { "\($0.externalID)\($0.type.shortName)\(Dependency.lagSuffix($0.lagDays))" }
                    .joined(separator: "; ")
                case .notes: task.notes
                case .baselineStart: task.baselineStart.map { Self.dateFormatter.string(from: $0) } ?? ""
                case .baselineFinish: task.baselineFinish.map { Self.dateFormatter.string(from: $0) } ?? ""
                case .deadline: task.deadline.map { Self.dateFormatter.string(from: $0) } ?? ""
                case .repeats: task.recurrence?.text ?? ""
                }
            } + markerColumns.flatMap { column -> [String] in
                let value = task.markers.first { $0.marker == column.marker.name }
                let cell = value.map { $0.level ?? "Yes" } ?? ""
                return column.hasNotes ? [cell, value?.note ?? ""] : [cell]
            })
        }

        // CRLF line endings, which is what RFC 4180 specifies and what
        // Excel is happiest opening; the reader accepts either.
        let text = rows.map { row in row.map(escape).joined(separator: ",") }.joined(separator: "\r\n") + "\r\n"
        guard let data = text.data(using: .utf8) else {
            throw ChartInterchangeError.malformed("The chart's text couldn't be encoded as UTF-8.")
        }
        return data
    }

    /// Quotes a field only where it has to be — a comma, a quote, or a
    /// line break in the value — doubling any embedded quote, per RFC
    /// 4180. Notes legitimately contain line breaks, which is why the
    /// reader is a real parser rather than a line split.
    private static func escape(_ value: String) -> String {
        guard value.contains(where: { $0 == "," || $0 == "\"" || $0 == "\n" || $0 == "\r" }) else { return value }
        return "\"\(value.replacingOccurrences(of: "\"", with: "\"\""))\""
    }

    /// A number with no pointless ".0" tail, since these columns are
    /// read by people as often as by software.
    private static func number(_ value: Double) -> String {
        value == value.rounded()
            ? String(Int(value.rounded()))
            : String(format: "%.2f", value)
    }

    private static func typeName(for kind: PrimitiveKind) -> String {
        switch kind {
        case .milestone: "Milestone"
        case .summary: "Summary"
        default: "Task"
        }
    }

    // MARK: - Reading

    static func read(_ data: Data) throws -> InterchangeProject {
        guard let text = String(data: data, encoding: .utf8)
            ?? String(data: data, encoding: .isoLatin1) else {
            throw ChartInterchangeError.malformed("That CSV file isn't valid UTF-8 text.")
        }
        let rows = parse(text)
        guard let headerRow = rows.first else { throw ChartInterchangeError.noTasks }

        let header = Header(headerRow)
        guard header.columns[.name] != nil else {
            throw ChartInterchangeError.malformed(
                "That CSV file has no recognizable task-name column. Expected a header row starting with columns like “ID, Name, Type, Outline Level, Start, Finish”."
            )
        }
        return try read(rows.dropFirst(), under: header)
    }

    /// A task table, whatever it was typed in: how CSV and Excel files are
    /// both read. `groupLevels` is each row's place in the spreadsheet's own
    /// row grouping, used when no column gives an outline level.
    static func read(_ rows: some Collection<[String]>, under header: Header, groupLevels: [Int]? = nil) throws -> InterchangeProject {
        let columns = header.columns, markerColumns = header.markers, noteColumns = header.notes

        func cell(_ row: [String], _ field: Field) -> String? {
            guard let index = columns[field], index < row.count else { return nil }
            let value = row[index].trimmingCharacters(in: .whitespacesAndNewlines)
            return value.isEmpty ? nil : value
        }

        var tasks: [InterchangeTask] = []
        var resources: [String: InterchangeResource] = [:]
        /// Falls back to the row's own position when a file has no ID
        /// column, so its predecessor references (which would then be
        /// row numbers) still resolve.
        var fallbackID = 0
        /// The IDs its rows go by, which predecessors are read against.
        let ids = Set(rows.compactMap { cell($0, .id) })
        /// Rows with no dates of their own, by their place in `tasks`.
        var undated: Set<Int> = []
        let hasDuration = columns[.duration] != nil

        for row in rows {
            fallbackID += 1
            // Skip a blank or all-empty line rather than importing a
            // nameless task for it; trailing blank lines are routine.
            guard row.contains(where: { !$0.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }) else { continue }
            guard let name = cell(row, .name) else { continue }

            var kind = parseKind(cell(row, .type))
            let start = cell(row, .start).flatMap(parseDate)
            let finish = cell(row, .finish).flatMap(parseDate)
            let duration = cell(row, .duration).flatMap(parseDuration)

            // Start is the anchor; the others fill in around whichever
            // of them the file actually provided. MS Project's milestones
            // are the rows with no duration.
            if duration == 0, cell(row, .type) == nil, finish == nil || finish == start { kind = .milestone }
            if start == nil, finish == nil { undated.insert(tasks.count) }
            var resolvedStart = start ?? finish ?? .distantPast
            if start == nil, let finish, let duration, duration > 1, kind != .milestone {
                resolvedStart = addingDays(1 - Int(duration.rounded()), to: finish)
            }
            let resolvedFinish: Date
            if let finish, finish >= resolvedStart {
                resolvedFinish = finish
            } else if kind == .milestone {
                resolvedFinish = resolvedStart
            } else if let duration, duration >= 1 {
                resolvedFinish = addingDays(Int(duration.rounded()) - 1, to: resolvedStart)
            } else {
                resolvedFinish = resolvedStart
            }

            let allocations = parseResourceList(cell(row, .resources))
            for allocation in allocations where resources[allocation.name.lowercased()] == nil {
                resources[allocation.name.lowercased()] = InterchangeResource(
                    name: allocation.name,
                    availability: allocation.availability ?? 1
                )
            }

            // A baseline needs a start; a missing finish means a
            // one-day (or milestone) plan, as it does for the dates above.
            let baseline: (start: Date, finish: Date)? = cell(row, .baselineStart).flatMap(parseDate).map { start in
                let finish = cell(row, .baselineFinish).flatMap(parseDate).map { max($0, start) } ?? start
                return (Calendar.current.startOfDay(for: start), Calendar.current.startOfDay(for: finish))
            }
            tasks.append(InterchangeTask(
                externalID: cell(row, .id) ?? String(fallbackID),
                name: name,
                kind: kind,
                key: cell(row, columns[.uniqueID] == nil ? .id : .uniqueID),
                outlineLevel: cell(row, .outlineLevel).flatMap { Int($0) }
                    ?? groupLevels.flatMap { $0.indices.contains(fallbackID - 1) ? $0[fallbackID - 1] + 1 : nil } ?? 1,
                start: Calendar.current.startOfDay(for: resolvedStart),
                finish: Calendar.current.startOfDay(for: resolvedFinish),
                percentComplete: cell(row, .percentComplete).flatMap(parsePercent) ?? 0,
                baselineStart: baseline?.start,
                baselineFinish: baseline?.finish,
                deadline: cell(row, .deadline).flatMap(parseDate),
                recurrence: cell(row, .repeats).flatMap(Recurrence.init(text:)),
                workHours: cell(row, .work).flatMap(parseNumber),
                notes: cell(row, .notes) ?? "",
                resourceNames: allocations.map(\.name),
                predecessors: parsePredecessors(cell(row, .predecessors), ids: ids),
                markers: markerColumns.compactMap { column in
                    guard column.index < row.count else { return nil }
                    let value = row[column.index].trimmingCharacters(in: .whitespacesAndNewlines)
                    guard !value.isEmpty else { return nil }
                    let note = noteColumns[column.marker.name.lowercased()]
                        .flatMap { $0 < row.count ? row[$0].trimmingCharacters(in: .whitespacesAndNewlines) : nil } ?? ""
                    if column.marker.levels.isEmpty {
                        // A flag: anything but an explicit no is on.
                        let off = ["no", "false", "0", "n", "off"].contains(value.lowercased())
                        return off ? nil : InterchangeMarkerValue(marker: column.marker.name, note: note)
                    }
                    return InterchangeMarkerValue(marker: column.marker.name, level: value, note: note)
                }
            ))
        }

        // A phase's heading often has no dates: it spans what it holds. Any
        // other row without them has no schedule to import.
        for index in undated.sorted(by: >) {
            let held = tasks[(index + 1)...].enumerated().prefix { $0.element.outlineLevel > tasks[index].outlineLevel }
                .filter { !undated.contains(index + 1 + $0.offset) }.map(\.element)
            guard let start = held.map(\.start).min(), let finish = held.map(\.finish).max() else { continue }
            tasks[index].start = start
            tasks[index].finish = finish
            undated.remove(index)
        }
        let leftOut = undated.sorted().map { tasks[$0] }
        tasks = tasks.enumerated().filter { !undated.contains($0.offset) }.map(\.element)

        guard !tasks.isEmpty else { throw ChartInterchangeError.noTasks }
        var project = InterchangeProject(tasks: tasks,
                                  resources: tasks
                                      .flatMap(\.resourceNames)
                                      .compactMap { resources[$0.lowercased()] }
                                      .reduced(),
                                  markers: markerColumns.map(\.marker))
        project.columns = Set(columns.keys.compactMap(\.imported))
        if hasDuration { project.columns?.insert(.finish) }
        if columns[.finish] != nil, columns[.start] == nil { project.columns?.insert(.start) }
        if groupLevels?.contains(where: { $0 > 0 }) == true { project.columns?.insert(.parent) }
        project.noteColumns = Set(noteColumns.keys)
        project.leftOut = leftOut.map(\.name)
        project.leftOutKeys = Set(leftOut.compactMap(\.key))
        project.keyProblem = keyProblem(tasks, hasColumn: columns[.uniqueID] != nil || columns[.id] != nil)
        return project
    }

    /// Why the rows can't be told apart next time, if they can't: every one
    /// needs an ID, and one of its own. Nil when they can.
    private static func keyProblem(_ tasks: [InterchangeTask], hasColumn: Bool) -> String? {
        guard hasColumn else { return "It has no ID column." }
        var seen: [String: String] = [:]
        for task in tasks {
            guard let key = task.key else { return "“\(task.name)” has no ID." }
            if let other = seen[key] { return "“\(other)” and “\(task.name)” have the same ID, \(key)." }
            seen[key] = task.name
        }
        return nil
    }

    // MARK: Field parsing

    private static func parseKind(_ value: String?) -> PrimitiveKind {
        guard let squashed = value.map({ Field.squash($0) }), !squashed.isEmpty else { return .task }
        if squashed.hasPrefix("milestone") || squashed == "event" { return .milestone }
        if squashed.hasPrefix("summary") || squashed.hasPrefix("group")
            || squashed.hasPrefix("phase") || squashed.hasPrefix("parent") { return .summary }
        return .task
    }

    private static func parseNumber(_ value: String) -> Double? {
        // Tolerates a unit suffix ("40h", "5 days") and thousands
        // separators, since both turn up in exports from elsewhere.
        let digits = value.filter { $0.isNumber || $0 == "." || $0 == "-" }
        return digits.isEmpty ? nil : Double(digits)
    }

    /// Days, from "5", "5 days", "2w", "2 weeks", "1 month" (30 days), or
    /// hours at eight to the day.
    private static func parseDuration(_ value: String) -> Double? {
        guard let number = parseNumber(value) else { return nil }
        let unit = value.lowercased().drop { !$0.isLetter }
        if unit.hasPrefix("w") { return number * 7 }
        if unit.hasPrefix("mo") { return number * 30 }
        if unit.hasPrefix("h") { return (number / 8).rounded(.up) }
        return number
    }

    /// A percentage as either 0–100 ("75", "75%") or a 0–1 fraction
    /// ("0.75"), which is what a spreadsheet's own percent formatting
    /// stores. A bare "1" is read as one percent rather than complete,
    /// since the columns this reads are overwhelmingly 0–100.
    private static func parsePercent(_ value: String) -> Double? {
        guard let number = parseNumber(value) else { return nil }
        guard !value.contains("%"), number > 0, number < 1 else { return number }
        return number * 100
    }

    /// `Alice; Build Team[300%]` → the names and, where stated, the
    /// availability behind them. Split on both separators because MS
    /// Project's own CSV uses commas inside a quoted cell while a
    /// semicolon is what survives an unquoted one.
    private static func parseResourceList(_ value: String?) -> [(name: String, availability: Double?)] {
        guard let value else { return [] }
        return value.split(whereSeparator: { $0 == ";" || $0 == "," })
            .compactMap { entry in
                var text = entry.trimmingCharacters(in: .whitespacesAndNewlines)
                var availability: Double?
                if let open = text.lastIndex(of: "["), let close = text.lastIndex(of: "]"), open < close {
                    let units = text[text.index(after: open)..<close]
                    if let number = parseNumber(String(units)) {
                        // "[300%]" is a percentage; a bare "[3]" is
                        // already a multiplier, which is how MSPDI
                        // states the same thing.
                        availability = units.contains("%") ? number / 100 : number
                    }
                    text = String(text[text.startIndex..<open]).trimmingCharacters(in: .whitespacesAndNewlines)
                }
                guard !text.isEmpty else { return nil }
                return (name: text, availability: availability)
            }
    }

    /// `2FS; 5SS+3d` → the references, with any lag dropped (see this
    /// type's doc comment for why).
    private static func parsePredecessors(_ value: String?, ids: Set<String>) -> [InterchangePredecessor] {
        guard let value else { return [] }
        return value.split(whereSeparator: { $0 == ";" || $0 == "," })
            .compactMap { entry in
                let text = entry.trimmingCharacters(in: .whitespacesAndNewlines)
                // An ID of the file's own first ("A-12FS", "1.2"), the
                // longest that leaves only a relationship after it.
                let known = text.indices.reversed().map { String(text[...$0]) }.first { id in
                    ids.contains(id) && String(text.dropFirst(id.count))
                        .range(of: #"^\s*(FS|SS|FF|SF)?\s*([+-].*)?$"#, options: [.regularExpression, .caseInsensitive]) != nil
                }
                let id = known ?? String(text.prefix { $0.isNumber })
                guard !id.isEmpty else { return nil }
                let suffix = Field.squash(String(text.dropFirst(id.count)))
                let type: DependencyType = switch suffix.prefix(2) {
                case "ss": .startToStart
                case "ff": .finishToFinish
                case "sf": .startToFinish
                default: .finishToStart
                }
                return InterchangePredecessor(externalID: id, type: type)
            }
    }

    // MARK: Dates

    private static let dateFormatter: DateFormatter = {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.timeZone = .current
        formatter.dateFormat = "yyyy-MM-dd"
        return formatter
    }()

    /// The spellings accepted on import, in priority order.
    /// Slash-separated dates are read month-first, which is ambiguous
    /// in principle ("03/04/2026") but is what MS Project and Excel in
    /// a US locale actually write — and `yyyy-MM-dd`, which isn't
    /// ambiguous at all, is what this app writes.
    private static let inputFormats = [
        "yyyy-MM-dd", "yyyy-MM-dd HH:mm", "yyyy-MM-dd'T'HH:mm:ss", "yyyy-MM-dd HH:mm:ss",
        "yyyy/MM/dd", "MM/dd/yyyy", "MM/dd/yyyy HH:mm", "MM/dd/yy", "MM/dd/yy HH:mm",
        "dd-MMM-yyyy", "d MMM yyyy", "MMM d, yyyy"
    ]

    private static func parseDate(_ value: String) -> Date? {
        let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.timeZone = .current
        for format in inputFormats {
            formatter.dateFormat = format
            if let date = formatter.date(from: trimmed) { return date }
        }
        return ISO8601DateFormatter().date(from: trimmed)
    }

    private static func dayNumber(_ date: Date) -> Int {
        let calendar = Calendar.current
        return calendar.ordinality(of: .day, in: .era, for: date) ?? 0
    }

    private static func addingDays(_ days: Int, to date: Date) -> Date {
        Calendar.current.date(byAdding: .day, value: days, to: date) ?? date
    }

    // MARK: - RFC 4180 parsing

    /// Splits CSV text into rows of fields, honoring quoted fields with
    /// embedded commas, quotes (doubled), and line breaks — the last of
    /// which is why this can't be a line split: an item's notes
    /// legitimately span several lines, and the writer above quotes
    /// them rather than mangling them.
    private static func parse(_ text: String) -> [[String]] {
        var rows: [[String]] = []
        var row: [String] = []
        var field = ""
        var inQuotes = false
        var iterator = text.startIndex

        func endField() {
            row.append(field)
            field = ""
        }
        func endRow() {
            endField()
            rows.append(row)
            row = []
        }

        while iterator < text.endIndex {
            let character = text[iterator]
            if inQuotes {
                if character == "\"" {
                    let next = text.index(after: iterator)
                    if next < text.endIndex, text[next] == "\"" {
                        field.append("\"")
                        iterator = next
                    } else {
                        inQuotes = false
                    }
                } else {
                    field.append(character)
                }
            } else {
                switch character {
                case "\"": inQuotes = true
                case ",": endField()
                // All three spellings of a line break, and no
                // lookahead for the LF of a CRLF pair: Swift's
                // `Character` is a grapheme cluster, and "\r\n" is a
                // single one — so a CRLF file (which is what `write`
                // above produces) never yields a bare "\r" to pair up.
                case "\r\n", "\n", "\r": endRow()
                default: field.append(character)
                }
            }
            iterator = text.index(after: iterator)
        }
        // A file with no trailing newline still has one last row in
        // flight; one *with* a trailing newline has nothing pending.
        if !field.isEmpty || !row.isEmpty { endRow() }
        return rows
    }
}

nonisolated extension CSVInterchange.Field {
    /// What a column says about a task, where that's something to compare
    /// when the file is imported again.
    var imported: ImportField? {
        switch self {
        case .id, .uniqueID: nil
        case .name: .name
        case .type: .kind
        case .outlineLevel: .parent
        case .start: .start
        case .finish, .duration: .finish
        case .work: .work
        case .percentComplete: .complete
        case .resources: .resources
        case .predecessors: .predecessors
        case .notes: .notes
        case .baselineStart: .baselineStart
        case .baselineFinish: .baselineFinish
        case .deadline: .deadline
        case .repeats: .repeats
        }
    }
}

nonisolated private extension Array where Element == InterchangeResource {
    /// Collapses repeats, since a resource is named once per task it's
    /// allocated to but should only be declared once.
    func reduced() -> [InterchangeResource] {
        var seen: Set<String> = []
        return filter { seen.insert($0.name.lowercased()).inserted }
    }
}
