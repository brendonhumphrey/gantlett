import Foundation
import UniformTypeIdentifiers

/// Import and export of foreign task-list formats — CSV and Microsoft
/// Project's MSPDI XML — via one intermediate representation both of
/// them map through (`InterchangeProject` below).
///
/// The reason for that middle layer rather than two direct
/// `ChartModel` readers/writers is that almost none of the work is
/// actually format-specific. Resolving MS Project's outline levels into
/// `parentID`s, turning absolute calendar dates into `startDay` offsets
/// from the project start, matching resource *names* onto `Resource`
/// ids, and resolving predecessor references are the same problems in
/// both formats, and both formats' files are laid out as the same flat,
/// outline-ordered task list. Doing that once here is the same
/// don't-let-them-drift rule `ResourceBadgeLayout` and
/// `ResourceGraphGeometry` follow for the renderers: `CSVInterchange`
/// and `MSPDIInterchange` are reduced to pure syntax — commas and
/// quotes on one side, elements and ISO durations on the other.
///
/// Neither format has any notion of the chart's decorations (text,
/// separator, time bar, callout, text box, arrow), which are drawing,
/// not schedule. They are simply not exported, and nothing in either
/// format can produce one. Both formats *do* carry the full schedule:
/// tasks, milestones, summary nesting, all four relationship types,
/// percent complete, notes, resources, and effort-driven hours.

// MARK: - Intermediate representation

/// A reference to a predecessor by the *file's* own identifier, since
/// neither format uses UUIDs — CSV numbers its rows, MSPDI assigns
/// `<UID>`s — so the reference can only be resolved once every task in
/// the file has been read and given a real `GanttItem`.
nonisolated struct InterchangePredecessor: Equatable, Sendable {
    var externalID: String
    var type: DependencyType
    /// The link's lag in working days, as the chart places it (see
    /// `ChartModel.lagDays(of:)`). Written on export only: on import the
    /// file's dates already hold it.
    var lagDays: Int = 0
}

/// One row of a foreign task list. Dates rather than day offsets,
/// because dates are what both formats actually store and the project
/// start they'd be relative to is itself something read out of the file;
/// `ChartInterchange` owns all of the day arithmetic.
nonisolated struct InterchangeTask: Equatable, Sendable {
    /// This task's own identifier within the file, which its
    /// dependents' `InterchangePredecessor`s name.
    var externalID: String
    var name: String
    /// One of `.task`, `.milestone`, or `.summary` — the only kinds
    /// either format can describe. A reader may guess wrong here and
    /// leave a parent marked `.task`; `ChartInterchange` promotes it to
    /// `.summary` on the evidence of the outline levels (see
    /// `promoteSummaries`).
    var kind: PrimitiveKind
    /// What tells this row from the others the next time the file is
    /// imported (see `docs/spec/external-ids.md`, "Merging an import"):
    /// its ID, or a "Unique ID" beside one that's only its place in the list.
    var key: String? = nil
    /// MS Project's convention: 1 is top level, and a task nests under
    /// the nearest preceding task of a shallower level.
    var outlineLevel: Int
    /// Normalized to the start of its day; the chart's schedule is
    /// whole-day granular throughout.
    var start: Date
    /// The last calendar day the task *occupies*, inclusive — so a
    /// one-day task and a milestone both finish on the day they start.
    /// This is MS Project's convention as well as the only one that
    /// survives a round trip, and it is deliberately not
    /// `GanttItem.endDay`, which is exclusive.
    var finish: Date
    var percentComplete: Double = 0
    /// The baselined span, in the same whole-day, inclusive-finish
    /// convention as `start`/`finish`. Both nil when the task has no
    /// baseline. MSPDI calls this baseline 0; CSV has a column each.
    var baselineStart: Date? = nil
    var baselineFinish: Date? = nil
    /// Its spans in the chart's other baselines, by MS Project's number (1
    /// to 10), in the same convention. Only MSPDI has room for them.
    var otherBaselines: [Int: ChartBaseline.Span] = [:]
    /// The last day it may finish on, or nil.
    var deadline: Date? = nil
    /// How it repeats, or nil. Only CSV and Excel say.
    var recurrence: Recurrence? = nil
    /// Hours of work, making the task effort-driven (see
    /// `GanttItem.allocatedHours`); nil for a task whose duration is
    /// set directly.
    var workHours: Double? = nil
    var notes: String = ""
    /// Allocated resources by name. A name not declared among the
    /// file's own resources still produces one — see
    /// `ChartInterchange.chart(from:)`.
    var resourceNames: [String] = []
    var predecessors: [InterchangePredecessor] = []
    /// The markers this task carries, by marker name.
    var markers: [InterchangeMarkerValue] = []
}

/// A marker as a foreign format can describe it: a name, and for a level
/// marker its levels, lowest first (empty for a flag). Its glyph, colour,
/// and meaning have nowhere to go in either format.
nonisolated struct InterchangeMarker: Equatable, Sendable {
    var name: String
    var levels: [String] = []
}

/// One task's reading of one marker: its level by name (nil for a flag,
/// which is simply on) and the note saying why.
nonisolated struct InterchangeMarkerValue: Equatable, Sendable {
    var marker: String
    var level: String? = nil
    var note: String = ""
}

/// A resource as a foreign format describes it: a name, how much of it
/// there is, and when it works.
nonisolated struct InterchangeResource: Equatable, Sendable {
    var name: String
    /// `Resource.availability` — a multiplier, 1 being full time.
    var availability: Double = 1
    /// `Calendar`-numbered weekdays (Sunday = 1), matching
    /// `WorkCalendar.workingWeekdays`.
    var workingWeekdays: Set<Int> = WorkCalendar.standard.workingWeekdays
    var hoursPerDay: Double = WorkCalendar.standard.hoursPerDay
    var notes: String = ""

    var workCalendar: WorkCalendar {
        WorkCalendar(workingWeekdays: workingWeekdays.isEmpty ? WorkCalendar.standard.workingWeekdays : workingWeekdays,
                     hoursPerDay: hoursPerDay > 0 ? hoursPerDay : WorkCalendar.standard.hoursPerDay)
    }
}

/// A whole foreign file: its task list in outline order, its resources,
/// and whatever project span it declared.
nonisolated struct InterchangeProject: Equatable, Sendable {
    var name: String = ""
    /// The project's own start/end, where the format states them. Both
    /// optional because CSV has nowhere to put them, in which case the
    /// span is inferred from the tasks.
    var start: Date? = nil
    var finish: Date? = nil
    var tasks: [InterchangeTask] = []
    var resources: [InterchangeResource] = []
    var markers: [InterchangeMarker] = []
    /// What the file has columns for; nil when it can say everything. What
    /// it has none for isn't news about the plan.
    var columns: Set<ImportField>? = nil
    /// The names of the rows with no dates, which aren't imported, and the
    /// IDs of those with one.
    var leftOut: [String] = []
    var leftOutKeys: Set<String> = []
    /// Why the file's rows can't be recognised when it's imported again,
    /// if they can't.
    var keyProblem: String? = nil
    /// The markers, in lower case, that it has a column of notes for; nil
    /// when it can hold them for any.
    var noteColumns: Set<String>? = nil
    /// The workbook's sheet it was read from.
    var sheet: String? = nil
}

/// A file's plan, as a chart, with what's needed to recognise its rows when
/// the file is imported again (see `FileImport`).
nonisolated struct ImportedPlan: Equatable, Sendable {
    var chart: ChartModel
    /// Each item's row, by its ID. Empty when the rows can't be recognised.
    var keys: [UUID: String] = [:]
    /// What was read, whose `tasks` are left out, being the chart by now.
    var source: InterchangeProject
}

/// What an import says about a task, each settled on its own when the file
/// is imported again. The names are what the chart's file calls them.
nonisolated enum ImportField: String, CaseIterable, Sendable {
    case name, kind, parent, start, finish, complete, notes, deadline, repeats, work, resources, predecessors, baselineStart, baselineFinish
}

// MARK: - Formats

/// The interchange formats offered by File ▸ Import… and File ▸ Export.
nonisolated enum ChartInterchangeFormat: String, CaseIterable, Identifiable, Sendable {
    /// A spreadsheet-friendly task list. Deliberately the lossy one: it
    /// holds every task's schedule, nesting, relationships, and
    /// allocation, but a resource's work calendar has nowhere to live in
    /// a single flat table (its availability does — see
    /// `CSVInterchange`'s `Alice[300%]` syntax).
    case csv
    /// Microsoft Project Data Interchange XML — the full-fidelity
    /// format, including per-resource work calendars.
    case mspdi
    /// An Excel workbook, which is only read (see `XLSXInterchange`).
    case xlsx

    /// The ones Export offers.
    static let exported: [ChartInterchangeFormat] = [.csv, .mspdi]

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .csv: "Comma-Separated Values"
        case .mspdi: "Microsoft Project XML"
        case .xlsx: "Excel Workbook"
        }
    }

    /// What the Export submenu reads, naming the file extension too,
    /// since "CSV" and "MSPDI" are the words users of these formats
    /// actually recognize.
    var menuTitle: String {
        switch self {
        case .csv: "Comma-Separated Values (.csv)…"
        case .mspdi: "Microsoft Project XML (.xml)…"
        case .xlsx: "Excel Workbook (.xlsx)…"
        }
    }

    var fileExtension: String {
        switch self {
        case .csv: "csv"
        case .mspdi: "xml"
        case .xlsx: "xlsx"
        }
    }

    var contentType: UTType {
        switch self {
        case .csv: .commaSeparatedText
        case .mspdi: .xml
        case .xlsx: UTType("org.openxmlformats.spreadsheetml.sheet") ?? .spreadsheet
        }
    }

    /// Every type Import… takes: a workbook with macros is the same format,
    /// and the older ones are offered so as to be refused with a reason.
    static let importedTypes: [UTType] = allCases.map(\.contentType)
        + ["xlsm", "xls", "xlsb"].compactMap { UTType(filenameExtension: $0) }

    /// The format an existing file is in, guessed from its extension.
    /// Extension rather than content sniffing because the open panel
    /// already filters to these, so anything reaching here
    /// is one of them.
    static func inferred(from url: URL) -> ChartInterchangeFormat? {
        switch url.pathExtension.lowercased() {
        case "csv", "txt": .csv
        case "xml": .mspdi
        // An old one too, so that it's refused with a reason.
        case "xlsx", "xlsm", "xls", "xlsb": .xlsx
        default: nil
        }
    }
}

nonisolated enum ChartInterchangeError: LocalizedError {
    case unrecognizedFormat(String)
    /// The format exists but this platform's build can't read or write
    /// it yet (MSPDI on iPad).
    case unavailableOnThisPlatform(String)
    case malformed(String)
    case noTasks

    var errorDescription: String? {
        switch self {
        case .unrecognizedFormat(let name):
            "Gantlett doesn't recognize “\(name)”. Import expects a .csv task list, an Excel .xlsx workbook, or a Microsoft Project .xml (MSPDI) file."
        case .unavailableOnThisPlatform(let name):
            "\(name) files can't be imported or exported on this device yet."
        case .malformed(let detail):
            detail
        case .noTasks:
            "That file contains no tasks to import."
        }
    }
}

// MARK: - Coordinator

nonisolated enum ChartInterchange {
    // MARK: File-level entry points

    static func decode(_ data: Data, format: ChartInterchangeFormat) throws -> ChartModel {
        try plan(from: data, format: format).chart
    }

    /// Every import is read here. `sheet` is the workbook's sheet to read if
    /// it still has a plan on it.
    static func plan(from data: Data, format: ChartInterchangeFormat, sheet: String? = nil) throws -> ImportedPlan {
        let project = switch format {
        case .csv: try CSVInterchange.read(data)
        case .xlsx: try XLSXInterchange.read(data, sheet: sheet)
        case .mspdi:
            #if os(macOS)
            try MSPDIInterchange.read(data)
            #else
            throw ChartInterchangeError.unavailableOnThisPlatform(ChartInterchangeFormat.mspdi.displayName)
            #endif
        }
        guard !project.tasks.isEmpty else { throw ChartInterchangeError.noTasks }
        return plan(from: project)
    }

    static func encode(_ chart: ChartModel, format: ChartInterchangeFormat) throws -> Data {
        var chart = chart
        if format == .mspdi {
            // MS Project has no rule we can write, so each occurrence is a
            // task of its own, numbered as its own recurring tasks are.
            chart.separateOccurrences(of: Set(chart.items.map(\.id)), numbered: true)
        }
        let project = self.project(from: chart)
        return switch format {
        case .csv: try CSVInterchange.write(project)
        case .xlsx: throw ChartInterchangeError.unavailableOnThisPlatform(ChartInterchangeFormat.xlsx.displayName)
        case .mspdi:
            #if os(macOS)
            try MSPDIInterchange.write(project)
            #else
            throw ChartInterchangeError.unavailableOnThisPlatform(ChartInterchangeFormat.mspdi.displayName)
            #endif
        }
    }

    // MARK: Day arithmetic

    /// Whole-day offsets computed through `Calendar` rather than by
    /// dividing an interval by 86,400, so a project spanning a
    /// daylight-saving transition still yields integer day offsets —
    /// which is what the rest of the chart assumes `startDay` to be.
    private static func dayOffset(from start: Date, to date: Date) -> Int {
        let calendar = Calendar.current
        return calendar.dateComponents([.day],
                                       from: calendar.startOfDay(for: start),
                                       to: calendar.startOfDay(for: date)).day ?? 0
    }

    private static func date(_ start: Date, offsetByDays days: Int) -> Date {
        let calendar = Calendar.current
        let origin = calendar.startOfDay(for: start)
        return calendar.date(byAdding: .day, value: days, to: origin) ?? origin
    }

    /// The inclusive last day a span occupies, as
    /// `InterchangeTask.finish` means it: the start day itself for a
    /// milestone or a single-day task, and `durationDays - 1` days on
    /// from the start for anything longer.
    private static func inclusiveFinishDayOffset(startDay: Double, durationDays: Double) -> Int {
        let start = Int(startDay.rounded())
        let span = max(0, Int(max(0, durationDays).rounded()))
        return span <= 1 ? start : start + span - 1
    }

    // MARK: Chart → interchange

    /// Flattens the chart's schedule into an outline-ordered task list.
    ///
    /// Outline order — each top-level item, in the order it reads down
    /// the chart, immediately followed by its own descendants — is what
    /// makes the level numbers meaningful: both formats express nesting
    /// purely by "this row is deeper than the one above it", so a
    /// summary has to be emitted directly before its children. Within a
    /// level, items are ordered by row so the exported list reads
    /// top-to-bottom the way the chart does, and only then by date, so
    /// two items sharing a row still come out in a stable order.
    static func project(from chart: ChartModel) -> InterchangeProject {
        var tasks: [InterchangeTask] = []
        /// Assigned in emission order, so the ids in the file run 1, 2,
        /// 3… down the list the way a reader expects — and so
        /// `predecessors` can be resolved in a second pass below.
        var externalIDs: [UUID: String] = [:]

        func schedulable(_ item: GanttItem) -> Bool {
            item.kind == .task || item.kind == .milestone || item.kind == .summary
        }

        func sorted(_ items: [GanttItem]) -> [GanttItem] {
            items.sorted {
                ($0.row, $0.startDay, $0.name) < ($1.row, $1.startDay, $1.name)
            }
        }

        func emit(_ item: GanttItem, level: Int) {
            let startDay = Int(item.startDay.rounded())
            let finishDay = inclusiveFinishDayOffset(startDay: item.startDay, durationDays: item.durationDays)
            let externalID = String(tasks.count + 1)
            externalIDs[item.id] = externalID
            let baseline = chart.baselineDays(for: item).map { planned -> (Date, Date) in
                let start = Int(planned.start.rounded())
                let finish = inclusiveFinishDayOffset(startDay: planned.start, durationDays: planned.end - planned.start)
                return (date(chart.projectStart, offsetByDays: start), date(chart.projectStart, offsetByDays: finish))
            }
            var others: [Int: ChartBaseline.Span] = [:]
            for (index, stored) in chart.baselines.filter({ !$0.isCompared }).prefix(10).enumerated() {
                guard item.kind.canBaseline, let span = stored.spans?[item.id] else { continue }
                let start = chart.day(for: span.start), end = chart.day(for: span.finish)
                others[index + 1] = ChartBaseline.Span(
                    start: date(chart.projectStart, offsetByDays: Int(start.rounded())),
                    finish: date(chart.projectStart, offsetByDays: inclusiveFinishDayOffset(startDay: start, durationDays: end - start)))
            }
            tasks.append(InterchangeTask(
                externalID: externalID,
                name: item.name,
                kind: item.kind,
                outlineLevel: level,
                start: date(chart.projectStart, offsetByDays: startDay),
                finish: date(chart.projectStart, offsetByDays: finishDay),
                percentComplete: item.percentComplete,
                baselineStart: baseline?.0,
                baselineFinish: baseline?.1,
                otherBaselines: others,
                deadline: item.deadline,
                recurrence: item.activeRecurrence,
                workHours: item.allocatedHours,
                notes: item.notes,
                resourceNames: chart.assignedResources(for: item).map(\.name),
                markers: chart.appliedMarkers(for: item).map { applied in
                    InterchangeMarkerValue(
                        marker: applied.definition.name,
                        level: applied.value.level.flatMap { applied.definition.levels.indices.contains($0) ? applied.definition.levels[$0] : nil },
                        note: applied.value.note)
                }
            ))
            for child in sorted(chart.children(of: item.id)) where schedulable(child) {
                emit(child, level: level + 1)
            }
        }

        // Anything whose parent isn't itself being emitted (a top-level
        // item, or one orphaned by a decoration parent that can't
        // happen today but would silently drop the child if it did)
        // starts its own outline at level 1.
        let emittedIDs = Set(chart.items.filter(schedulable).map(\.id))
        let roots = chart.items.filter { item in
            schedulable(item) && !(item.parentID.map { emittedIDs.contains($0) } ?? false)
        }
        for root in sorted(roots) {
            emit(root, level: 1)
        }

        // Relationships, once every task has an id to be named by.
        // Summary tasks can't participate (their span is derived), so
        // any edge touching one is simply absent from the chart to
        // begin with.
        for index in tasks.indices {
            guard let itemID = externalIDs.first(where: { $0.value == tasks[index].externalID })?.key else { continue }
            tasks[index].predecessors = chart.dependencies
                .filter { $0.toID == itemID }
                .compactMap { dependency in
                    externalIDs[dependency.fromID].map {
                        InterchangePredecessor(externalID: $0, type: dependency.type,
                                               lagDays: chart.lagDays(of: dependency) ?? 0)
                    }
                }
                .sorted { Int($0.externalID) ?? 0 < Int($1.externalID) ?? 0 }
        }

        return InterchangeProject(
            name: "",
            start: chart.projectStart,
            finish: chart.projectEnd,
            tasks: tasks,
            resources: chart.resources.map {
                InterchangeResource(name: $0.name,
                                    availability: $0.availability,
                                    workingWeekdays: $0.workCalendar.workingWeekdays,
                                    hoursPerDay: $0.workCalendar.hoursPerDay,
                                    notes: $0.notes)
            },
            markers: chart.markers.map { InterchangeMarker(name: $0.name, levels: $0.kind == .level ? $0.levels : []) }
        )
    }

    // MARK: Interchange → chart

    /// Builds a chart from a foreign task list.
    ///
    /// The file's dates are taken as the truth: relationships are
    /// appended directly rather than through
    /// `ChartModel.addDependency`, which would reschedule each
    /// successor against its new floor and so quietly move imported
    /// tasks off the dates the file actually stated. That matches how
    /// the app treats a relationship everywhere else — a floor applied
    /// when something moves, not a tie that repositions it on sight —
    /// so an imported plan that already satisfies its own links comes
    /// in exactly as drawn, and one that doesn't gets clamped by the
    /// first edit, the same as any other chart.
    static func chart(from project: InterchangeProject) -> ChartModel { plan(from: project).chart }

    static func plan(from project: InterchangeProject) -> ImportedPlan {
        var keys: [UUID: String] = [:]
        var tasks = project.tasks
        promoteSummaries(&tasks)

        let projectStart = Calendar.current.startOfDay(
            for: project.start ?? tasks.map(\.start).min() ?? .now
        )
        var chart = ChartModel(projectStart: projectStart)

        // The span has to cover every task regardless of what the file
        // said, since day 0 is anchored to `projectStart` and the
        // canvas is sized from the span.
        let lastTaskDay = tasks.map { dayOffset(from: projectStart, to: $0.finish) }.max() ?? 0
        let declaredEndDay = project.finish.map { dayOffset(from: projectStart, to: $0) } ?? 0
        chart.projectEnd = date(projectStart, offsetByDays: max(lastTaskDay + 1, max(declaredEndDay, 20)))

        // Resources: the file's own declarations first, so they keep
        // their availability and calendar, then one default resource
        // for every name a task allocates that nothing declared —
        // which is the normal case for a hand-written CSV, where the
        // Resources column is the only place a resource appears at all.
        // Markers by name, as resources are: declared ones first, then any
        // a task names that the file didn't declare (as a flag). Their
        // glyph, colour, and meaning take the defaults, and every value is
        // the person's, since neither format says who set it.
        var markerIDsByName: [String: UUID] = [:]
        func markerID(named rawName: String, levels: [String]) -> UUID? {
            let name = rawName.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !name.isEmpty else { return nil }
            if let existing = markerIDsByName[name.lowercased()] { return existing }
            let id = chart.addMarker(kind: levels.count >= MarkerDefinition.levelCountRange.lowerBound ? .level : .flag, name: name)
            if var definition = chart.marker(withID: id), definition.kind == .level {
                definition.levels = Array(levels.prefix(MarkerDefinition.levelCountRange.upperBound))
                definition.glyph = .bolt
                chart.updateMarker(definition)
            }
            markerIDsByName[name.lowercased()] = id
            return id
        }
        for declared in project.markers {
            _ = markerID(named: declared.name, levels: declared.levels)
        }

        var resourceIDsByName: [String: UUID] = [:]
        func resourceID(named rawName: String) -> UUID? {
            let name = rawName.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !name.isEmpty else { return nil }
            if let existing = resourceIDsByName[name.lowercased()] { return existing }
            let resource = Resource(name: name,
                                    color: Resource.palette[chart.resources.count % Resource.palette.count])
            chart.resources.append(resource)
            resourceIDsByName[name.lowercased()] = resource.id
            return resource.id
        }
        for declared in project.resources {
            let name = declared.name.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !name.isEmpty, resourceIDsByName[name.lowercased()] == nil else { continue }
            let resource = Resource(name: name,
                                    availability: declared.availability > 0 ? declared.availability : 1,
                                    workCalendar: declared.workCalendar,
                                    color: Resource.palette[chart.resources.count % Resource.palette.count],
                                    notes: declared.notes)
            chart.resources.append(resource)
            resourceIDsByName[name.lowercased()] = resource.id
        }

        // Items, one per row of the file in file order, which is also
        // the row order on the canvas — a summary therefore lands
        // directly above its first child, exactly where
        // `enforceSummaryRowOrdering` would put it anyway.
        var itemIDs: [String: UUID] = [:]
        /// The open summaries at each outline level, innermost last —
        /// how both formats express nesting. A row nests under the
        /// nearest preceding row of a shallower level.
        var outlineStack: [(level: Int, id: UUID)] = []

        /// The span of a task's baseline, back in the chart's own day
        /// arithmetic: the exact inverse of which it's read with.
        func baselineSpan(_ planned: ChartBaseline.Span, of kind: PrimitiveKind) -> ChartBaseline.Span {
            let start = dayOffset(from: projectStart, to: planned.start)
            let finish = max(start, dayOffset(from: projectStart, to: planned.finish))
            return ChartBaseline.Span(start: chart.date(forDay: Double(start)),
                                      finish: chart.date(forDay: Double(kind == .milestone ? start : finish + 1)))
        }
        var otherBaselines: [Int: [UUID: ChartBaseline.Span]] = [:]

        for (index, task) in tasks.enumerated() {
            let startDay = dayOffset(from: projectStart, to: task.start)
            let finishDay = max(startDay, dayOffset(from: projectStart, to: task.finish))
            let duration: Double = task.kind == .milestone ? 0 : Double(finishDay - startDay + 1)

            var item = GanttItem(kind: task.kind,
                                 name: task.name.isEmpty ? task.kind.defaultName : task.name,
                                 row: index,
                                 startDay: Double(startDay),
                                 durationDays: duration)
            item.notes = task.notes
            item.percentComplete = min(100, max(0, task.percentComplete))
            if let plannedStart = task.baselineStart, let plannedFinish = task.baselineFinish {
                let span = baselineSpan(.init(start: plannedStart, finish: plannedFinish), of: task.kind)
                item.baselineStart = span.start
                item.baselineFinish = span.finish
            }
            for (number, planned) in task.otherBaselines {
                otherBaselines[number, default: [:]][item.id] = baselineSpan(planned, of: task.kind)
            }
            item.deadline = task.deadline.map { Calendar.current.startOfDay(for: $0) }
            if item.kind.canRepeat { item.recurrence = task.recurrence }
            if task.kind == .task, let hours = task.workHours, hours > 0 {
                item.allocatedHours = hours
            }
            if task.kind == .task {
                item.resourceIDs = task.resourceNames.compactMap(resourceID(named:))
            }
            item.markers = task.markers.compactMap { value in
                guard let id = markerID(named: value.marker, levels: []), let marker = chart.marker(withID: id) else { return nil }
                var level: Int? = nil
                if marker.kind == .level {
                    guard let named = value.level,
                          let index = marker.levels.firstIndex(where: { $0.caseInsensitiveCompare(named) == .orderedSame })
                    else { return nil }
                    level = index
                }
                return MarkerValue(markerID: id, level: level, note: value.note, setBy: .person)
            }

            while let open = outlineStack.last, open.level >= task.outlineLevel {
                outlineStack.removeLast()
            }
            item.parentID = outlineStack.last?.id

            itemIDs[task.externalID] = item.id
            if project.keyProblem == nil { keys[item.id] = task.key }
            chart.items.append(item)
            if task.kind == .summary {
                outlineStack.append((level: task.outlineLevel, id: item.id))
            }
        }

        for task in tasks {
            guard let toID = itemIDs[task.externalID],
                  chart.item(withID: toID)?.isConnectable == true
            else { continue }
            for predecessor in task.predecessors {
                guard let fromID = itemIDs[predecessor.externalID],
                      fromID != toID,
                      chart.item(withID: fromID)?.isConnectable == true,
                      !chart.dependencies.contains(where: { $0.fromID == fromID && $0.toID == toID }),
                      !chart.wouldCreateCycle(from: fromID, to: toID)
                else { continue }
                chart.dependencies.append(Dependency(fromID: fromID, toID: toID, type: predecessor.type))
            }
        }

        if !otherBaselines.isEmpty {
            chart.baselines = otherBaselines.sorted { $0.key < $1.key }.map { number, spans in
                ChartBaseline(name: "\(ChartBaseline.defaultName) \(number)", spans: spans)
            }
            chart.repairBaselines()
        }

        chart.rowCount = max(12, chart.items.count + 2)
        // The file's dates are the truth: a task with resources counts the
        // working days its imported span already covers.
        for index in chart.items.indices where chart.items[index].isWorkingDayTask {
            chart.items[index].workDays = max(1, chart.workingDayCount(for: chart.items[index]))
        }
        chart.recomputeSummarySpans()
        var source = project
        source.tasks = []
        return ImportedPlan(chart: chart, keys: keys, source: source)
    }

    /// Marks as a summary any task that has children by the outline
    /// levels but wasn't declared as one.
    ///
    /// Both formats carry an explicit flag for this (MSPDI's
    /// `<Summary>`, the CSV's Type column), but the outline levels are
    /// the load-bearing part and a hand-written file may well set only
    /// those. Without this the parent stack would refuse to nest
    /// anything under it, quietly flattening the whole hierarchy; with
    /// it, indentation alone is enough to describe a plan. The reverse
    /// is deliberately *not* done — a summary the file declares but
    /// gives no children keeps being one, since a childless summary is
    /// something the app itself can produce (delete a summary's last
    /// child) and a round trip shouldn't silently rewrite it.
    private static func promoteSummaries(_ tasks: inout [InterchangeTask]) {
        for index in tasks.indices {
            let hasChildren = index + 1 < tasks.count && tasks[index + 1].outlineLevel > tasks[index].outlineLevel
            if hasChildren, tasks[index].kind != .summary {
                tasks[index].kind = .summary
            }
        }
    }

    // MARK: Adopting an import into an open document

    /// The imported chart, carrying over the settings that describe how
    /// the open document is being *viewed* rather than what it
    /// contains: the two zoom scales, the utilisation band's visibility
    /// and unit, whether the critical path is outlined, and whether the
    /// timeline band is showing. Neither
    /// format has anywhere to record them, and an import that reset the
    /// user's zoom to 100% and closed their graph would read as a bug
    /// rather than as a faithful read of the file.
    static func adopting(_ imported: ChartModel, viewSettingsFrom existing: ChartModel) -> ChartModel {
        var result = imported
        result.zoom = existing.zoom
        result.rowScale = existing.rowScale
        result.showsResourceGraph = existing.showsResourceGraph
        result.resourceGraphUnit = existing.resourceGraphUnit
        result.showsCriticalPath = existing.showsCriticalPath
        result.showsTimeline = existing.showsTimeline
        result.showsBaseline = existing.showsBaseline || imported.hasBaseline
        return result
    }
}
