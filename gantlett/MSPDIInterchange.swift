import Foundation

// Built on Foundation's `XMLDocument`/`XMLElement` tree API, which
// exists only on macOS. The iPad build leaves MSPDI out until this is
// rewritten onto `XMLParser` (reading) and plain string building
// (writing), both of which every platform has.
#if os(macOS)

/// Import and export of MSPDI — the Microsoft Project Data Interchange
/// XML format, the documented, non-proprietary way a project plan moves
/// between MS Project and everything else.
///
/// This is the full-fidelity side of the pair: unlike the flat CSV
/// table (see `CSVInterchange`), MSPDI has somewhere to put everything
/// this app's schedule model holds — the outline hierarchy, all four
/// relationship types, percent complete, notes, effort-driven hours,
/// and, in `<Calendars>`, each resource's own working weekdays and day
/// length.
///
/// Three decisions in here are worth knowing about, because they're
/// where the two apps' scheduling models genuinely differ rather than
/// just their syntax:
///
/// - **Exported leaf tasks are marked `<Manual>1</Manual>`.** MS
///   Project, left to itself, recalculates a task's dates from its
///   links and would move an imported plan off the dates it was drawn
///   at. Manually-scheduled tasks keep exactly the `<Start>`/
///   `<Finish>` written here, which is the same stance Gantlett takes
///   on its own chart: the dates are the truth and a relationship is a
///   floor applied when something moves, not a tie that repositions it
///   on sight. Summaries are left automatic, since their span is a
///   rollup of their children in both apps (see
///   `ChartModel.recomputeSummarySpans`).
/// - **`<Work>` only becomes `allocatedHours` when the task is
///   genuinely effort-driven** — `<Type>2</Type>` (fixed work) or
///   `<EffortDriven>1</EffortDriven>`. MS Project writes a `<Work>`
///   figure for *every* assigned task, including fixed-duration ones,
///   so adopting it unconditionally would make an entire imported plan
///   effort-driven and have
///   `ChartModel.recomputeEffortDrivenDurations()` immediately re-derive
///   every span — silently rewriting the dates the file just stated.
///   Exported effort-driven tasks carry both markers, so a Gantlett
///   round trip keeps its hours.
/// - **Link lag is read and discarded.** Gantlett's lag is the gap
///   between two tasks' dates, and the file's own `<Start>` already
///   contains it. Adding the lag on top would apply it twice. Export
///   writes each link's lag in working days.
nonisolated enum MSPDIInterchange {
    private static let namespace = "http://schemas.microsoft.com/project"
    /// UID 1 is the project's own base calendar; resource calendars are
    /// numbered from 2 up.
    private static let baseCalendarUID = 1
    /// MS Project's own default working day, which `<MinutesPerDay>`
    /// and the `<Duration>` figures below are stated against.
    private static let defaultHoursPerDay = 8.0

    // MARK: - Writing

    static func write(_ project: InterchangeProject) throws -> Data {
        let root = XMLElement(name: "Project")
        root.addNamespace(XMLNode.namespace(withName: "", stringValue: namespace) as! XMLNode)

        let start = project.start ?? project.tasks.map(\.start).min() ?? .now
        let finish = project.finish ?? project.tasks.map(\.finish).max() ?? start

        root.addChild(element("SaveVersion", "14"))
        root.addChild(element("Name", project.name.isEmpty ? "Gantlett Chart" : project.name))
        root.addChild(element("ScheduleFromStart", "1"))
        root.addChild(element("StartDate", dateTime(start, hour: 8)))
        root.addChild(element("FinishDate", dateTime(finish, hour: 17)))
        root.addChild(element("CalendarUID", String(baseCalendarUID)))
        root.addChild(element("DefaultStartTime", "08:00:00"))
        root.addChild(element("DefaultFinishTime", "17:00:00"))
        root.addChild(element("MinutesPerDay", String(Int(defaultHoursPerDay * 60))))
        root.addChild(element("MinutesPerWeek", String(Int(defaultHoursPerDay * 60 * 5))))
        root.addChild(element("DaysPerMonth", "20"))
        // Fixed duration by default, matching a Gantlett task that
        // carries no hours: its span is what the user set, not
        // something derived from an assignment.
        root.addChild(element("DefaultTaskType", "1"))
        root.addChild(element("DurationFormat", "7"))

        // Calendars: the Standard base calendar, then one per resource
        // carrying its own weekdays and day length. A resource whose
        // calendar happens to match Standard still gets its own, so the
        // UID numbering stays a simple 2-plus-index and nothing has to
        // reason about which resources share one.
        // Markers as MS Project's own custom fields, declared before the
        // calendars as the schema's element order requires.
        let markerFields = MarkerField.allocate(for: project)
        if !markerFields.isEmpty {
            root.addChild(extendedAttributesElement(markerFields))
        }

        let calendars = element("Calendars")
        calendars.addChild(calendarElement(uid: baseCalendarUID, name: "Standard",
                                           weekdays: WorkCalendar.standard.workingWeekdays,
                                           hoursPerDay: defaultHoursPerDay,
                                           isBase: true))
        for (index, resource) in project.resources.enumerated() {
            calendars.addChild(calendarElement(uid: resourceCalendarUID(index),
                                               name: resource.name,
                                               weekdays: resource.workCalendar.workingWeekdays,
                                               hoursPerDay: resource.workCalendar.hoursPerDay,
                                               isBase: false))
        }
        root.addChild(calendars)

        // Tasks. UIDs are the interchange ids, which
        // `ChartInterchange.project(from:)` already numbered 1, 2, 3…
        // down the outline, so `<UID>` and `<ID>` can both use them and
        // a `<PredecessorLink>` needs no second mapping.
        let tasks = element("Tasks")
        for task in project.tasks {
            tasks.addChild(taskElement(task, markerFields: markerFields))
        }
        root.addChild(tasks)

        let resources = element("Resources")
        for (index, resource) in project.resources.enumerated() {
            resources.addChild(resourceElement(resource, uid: index + 1,
                                               calendarUID: resourceCalendarUID(index)))
        }
        root.addChild(resources)

        // Assignments, which is where MSPDI records who is on what —
        // the allocation itself lives here rather than on the task.
        let resourceUIDsByName = Dictionary(
            project.resources.enumerated().map { ($0.element.name.lowercased(), $0.offset + 1) },
            uniquingKeysWith: { first, _ in first }
        )
        let assignments = element("Assignments")
        var assignmentUID = 1
        for task in project.tasks {
            for name in task.resourceNames {
                guard let resourceUID = resourceUIDsByName[name.lowercased()],
                      let taskUID = Int(task.externalID) else { continue }
                let assignment = element("Assignment")
                assignment.addChild(element("UID", String(assignmentUID)))
                assignment.addChild(element("TaskUID", String(taskUID)))
                assignment.addChild(element("ResourceUID", String(resourceUID)))
                assignment.addChild(element("Units", "1"))
                assignments.addChild(assignment)
                assignmentUID += 1
            }
        }
        root.addChild(assignments)

        let document = XMLDocument(rootElement: root)
        document.version = "1.0"
        document.characterEncoding = "UTF-8"
        document.isStandalone = true
        return document.xmlData(options: [.nodePrettyPrint, .nodeCompactEmptyElement])
    }

    private static func resourceCalendarUID(_ index: Int) -> Int { baseCalendarUID + 1 + index }

    /// Child order follows the MSPDI schema's own sequence for `Task`,
    /// which MS Project reads strictly — hence the slightly odd-looking
    /// grouping (`Milestone`/`Summary` after `Work`, `Notes` last
    /// before the links) rather than a tidier logical one.
    private static func taskElement(_ task: InterchangeTask, markerFields: [MarkerField]) -> XMLElement {
        let element = Self.element("Task")
        element.addChild(Self.element("UID", task.externalID))
        element.addChild(Self.element("ID", task.externalID))
        element.addChild(Self.element("Name", task.name))
        element.addChild(Self.element("Active", "1"))
        // See this type's doc comment: manual scheduling is what makes
        // MS Project honor the dates rather than recompute them. A
        // summary is left automatic so its own rollup applies.
        element.addChild(Self.element("Manual", task.kind == .summary ? "0" : "1"))
        let isEffortDriven = task.kind == .task && (task.workHours ?? 0) > 0
        // 2 = fixed work, 1 = fixed duration.
        element.addChild(Self.element("Type", isEffortDriven ? "2" : "1"))
        element.addChild(Self.element("OutlineLevel", String(task.outlineLevel)))
        element.addChild(Self.element("Priority", "500"))
        element.addChild(Self.element("Start", dateTime(task.start, hour: 8)))
        element.addChild(Self.element("Finish", dateTime(task.finish, hour: task.kind == .milestone ? 8 : 17)))
        element.addChild(Self.element("Duration", isoDuration(hours: workingHours(for: task))))
        element.addChild(Self.element("DurationFormat", "7"))
        if let hours = task.workHours, hours > 0 {
            element.addChild(Self.element("Work", isoDuration(hours: hours)))
        }
        element.addChild(Self.element("EffortDriven", isEffortDriven ? "1" : "0"))
        element.addChild(Self.element("Milestone", task.kind == .milestone ? "1" : "0"))
        element.addChild(Self.element("Summary", task.kind == .summary ? "1" : "0"))
        element.addChild(Self.element("PercentComplete", String(Int(task.percentComplete.rounded()))))
        element.addChild(Self.element("PercentWorkComplete", String(Int(task.percentComplete.rounded()))))
        // 0 = As Soon As Possible. The manual-scheduling flag above is
        // what pins the dates; a hard constraint here would additionally
        // stop the user rescheduling the task in MS Project at all.
        element.addChild(Self.element("ConstraintType", "0"))
        if let deadline = task.deadline {
            element.addChild(Self.element("Deadline", dateTime(deadline, hour: 17)))
        }
        if !task.notes.isEmpty {
            element.addChild(Self.element("Notes", task.notes))
        }
        for predecessor in task.predecessors {
            let link = Self.element("PredecessorLink")
            link.addChild(Self.element("PredecessorUID", predecessor.externalID))
            link.addChild(Self.element("Type", String(linkType(for: predecessor.type))))
            link.addChild(Self.element("CrossProject", "0"))
            // Tenths of a minute, in eight-hour working days (format 7).
            link.addChild(Self.element("LinkLag", String(predecessor.lagDays * 4800)))
            link.addChild(Self.element("LagFormat", "7"))
            element.addChild(link)
        }
        // Marker values, after the links and before the baseline.
        for field in markerFields {
            guard let value = task.markers.first(where: { $0.marker == field.marker.name }) else { continue }
            element.addChild(extendedAttribute(fieldID: field.fieldID, value: field.marker.levels.isEmpty ? "1" : (value.level ?? "")))
            if let noteFieldID = field.noteFieldID, !value.note.isEmpty {
                element.addChild(extendedAttribute(fieldID: noteFieldID, value: value.note))
            }
        }
        // Baseline 0, MS Project's primary baseline, is the one compared, and
        // the others follow as 1 to 10. After the links, as the schema's
        // element order requires.
        var baselines = task.otherBaselines
        if let start = task.baselineStart, let finish = task.baselineFinish {
            baselines[0] = ChartBaseline.Span(start: start, finish: finish)
        }
        for (number, span) in baselines.sorted(by: { $0.key < $1.key }) {
            var planned = task
            planned.start = span.start
            planned.finish = span.finish
            let baseline = Self.element("Baseline")
            baseline.addChild(Self.element("Number", String(number)))
            baseline.addChild(Self.element("Start", dateTime(span.start, hour: 8)))
            baseline.addChild(Self.element("Finish", dateTime(span.finish, hour: task.kind == .milestone ? 8 : 17)))
            baseline.addChild(Self.element("Duration", isoDuration(hours: workingHours(for: planned))))
            baseline.addChild(Self.element("DurationFormat", "7"))
            element.addChild(baseline)
        }
        return element
    }

    private static func resourceElement(_ resource: InterchangeResource, uid: Int, calendarUID: Int) -> XMLElement {
        let element = Self.element("Resource")
        element.addChild(Self.element("UID", String(uid)))
        element.addChild(Self.element("ID", String(uid)))
        element.addChild(Self.element("Name", resource.name))
        // 1 = a work resource (a person or team), as opposed to a
        // material (0) or cost (2) one, neither of which this app has.
        element.addChild(Self.element("Type", "1"))
        element.addChild(Self.element("Initials", Resource(name: resource.name).initials))
        // MSPDI states units as a multiplier, which is exactly what
        // `Resource.availability` already is — a three-person team is
        // 3, not 300.
        element.addChild(Self.element("MaxUnits", decimal(resource.availability)))
        element.addChild(Self.element("CalendarUID", String(calendarUID)))
        if !resource.notes.isEmpty {
            element.addChild(Self.element("Notes", resource.notes))
        }
        return element
    }

    /// A calendar naming all seven weekdays explicitly, so a reader
    /// doesn't have to fall back to the base calendar for the days this
    /// resource doesn't work.
    private static func calendarElement(uid: Int, name: String, weekdays: Set<Int>,
                                        hoursPerDay: Double, isBase: Bool) -> XMLElement {
        let calendar = element("Calendar")
        calendar.addChild(element("UID", String(uid)))
        calendar.addChild(element("Name", name))
        calendar.addChild(element("IsBaseCalendar", isBase ? "1" : "0"))
        calendar.addChild(element("BaseCalendarUID", isBase ? "-1" : String(baseCalendarUID)))
        let weekDays = element("WeekDays")
        // `DayType` is `Calendar`-numbered the same way
        // `WorkCalendar.workingWeekdays` is — Sunday = 1 — which is why
        // that set can be tested directly here.
        for dayType in 1...7 {
            let weekDay = element("WeekDay")
            weekDay.addChild(element("DayType", String(dayType)))
            let isWorking = weekdays.contains(dayType)
            weekDay.addChild(element("DayWorking", isWorking ? "1" : "0"))
            if isWorking {
                let workingTimes = element("WorkingTimes")
                for span in workingSpans(hoursPerDay: hoursPerDay) {
                    let workingTime = element("WorkingTime")
                    workingTime.addChild(element("FromTime", span.from))
                    workingTime.addChild(element("ToTime", span.to))
                    workingTimes.addChild(workingTime)
                }
                weekDay.addChild(workingTimes)
            }
            weekDays.addChild(weekDay)
        }
        calendar.addChild(weekDays)
        return calendar
    }

    /// A working day as clock times starting at 08:00, split around a
    /// one-hour lunch once it runs past four hours — so the familiar
    /// eight-hour day comes out as MS Project's own 08:00–12:00 /
    /// 13:00–17:00 rather than an unbroken 08:00–16:00.
    private static func workingSpans(hoursPerDay: Double) -> [(from: String, to: String)] {
        let hours = min(24, max(0, hoursPerDay))
        guard hours > 0 else { return [] }
        guard hours > 4 else {
            return [(from: "08:00:00", to: clockTime(8 + hours))]
        }
        let afternoon = min(hours - 4, 10)
        return [(from: "08:00:00", to: "12:00:00"),
                (from: "13:00:00", to: clockTime(13 + afternoon))]
    }

    private static func clockTime(_ hoursFromMidnight: Double) -> String {
        let totalMinutes = Int((min(23.98, max(0, hoursFromMidnight)) * 60).rounded())
        return String(format: "%02d:%02d:00", totalMinutes / 60, totalMinutes % 60)
    }

    /// The working hours `<Duration>` states, counted as the Mon–Fri
    /// days inside the task's own span at eight hours each. Informative
    /// rather than load-bearing — the explicit `<Start>`/`<Finish>`
    /// above are what actually place the task — but it has to be
    /// roughly right or a reader recomputing a span from it lands
    /// somewhere odd.
    private static func workingHours(for task: InterchangeTask) -> Double {
        guard task.kind != .milestone else { return 0 }
        let calendar = Calendar.current
        var day = calendar.startOfDay(for: task.start)
        let last = calendar.startOfDay(for: task.finish)
        var workingDays = 0
        while day <= last, workingDays < 10_000 {
            if WorkCalendar.standard.isWorkingDay(calendar.component(.weekday, from: day)) {
                workingDays += 1
            }
            guard let next = calendar.date(byAdding: .day, value: 1, to: day) else { break }
            day = next
        }
        return Double(max(1, workingDays)) * defaultHoursPerDay
    }

    // MARK: - Reading

    static func read(_ data: Data) throws -> InterchangeProject {
        let document: XMLDocument
        do {
            document = try XMLDocument(data: data, options: [.nodeLoadExternalEntitiesNever])
        } catch {
            throw ChartInterchangeError.malformed("That XML file couldn't be parsed: \(error.localizedDescription)")
        }
        guard let root = document.rootElement(), root.localName == "Project" || root.name == "Project" else {
            throw ChartInterchangeError.malformed(
                "That XML file isn't a Microsoft Project (MSPDI) file — its root element should be <Project>."
            )
        }

        // Calendars first: a resource names one by UID, so the working
        // weekdays and day length have to be in hand before the
        // resources are read.
        var calendars: [Int: (weekdays: Set<Int>, hoursPerDay: Double)] = [:]
        for calendar in root.child("Calendars")?.children("Calendar") ?? [] {
            guard let uid = calendar.int("UID") else { continue }
            var weekdays: Set<Int> = []
            var hours: [Double] = []
            for weekDay in calendar.child("WeekDays")?.children("WeekDay") ?? [] {
                guard let dayType = weekDay.int("DayType"), (1...7).contains(dayType) else { continue }
                guard weekDay.int("DayWorking") == 1 else { continue }
                weekdays.insert(dayType)
                let dayHours = (weekDay.child("WorkingTimes")?.children("WorkingTime") ?? [])
                    .reduce(0.0) { total, span in
                        guard let from = clockHours(span.text("FromTime")),
                              let to = clockHours(span.text("ToTime")) else { return total }
                        return total + max(0, to - from)
                    }
                if dayHours > 0 { hours.append(dayHours) }
            }
            guard !weekdays.isEmpty else { continue }
            // One figure for the whole calendar, since
            // `WorkCalendar.hoursPerDay` is a single value: the longest
            // working day, so a resource with one short Friday isn't
            // read as working short days all week.
            calendars[uid] = (weekdays: weekdays, hoursPerDay: hours.max() ?? defaultHoursPerDay)
        }

        // Resources, by UID so assignments can find them.
        var resourcesByUID: [Int: InterchangeResource] = [:]
        var resourceOrder: [Int] = []
        for element in root.child("Resources")?.children("Resource") ?? [] {
            guard element.int("IsNull") != 1,
                  let uid = element.int("UID"),
                  // UID 0 is MS Project's own "unassigned" placeholder
                  // resource, not somebody's time.
                  uid != 0,
                  // Only work resources are people or teams; material
                  // (0) and cost (2) resources have no place in a
                  // chart that allocates days of somebody's week.
                  element.int("Type") ?? 1 == 1,
                  let name = element.text("Name")?.trimmingCharacters(in: .whitespacesAndNewlines),
                  !name.isEmpty
            else { continue }
            let calendar = element.int("CalendarUID").flatMap { calendars[$0] }
            resourcesByUID[uid] = InterchangeResource(
                name: name,
                availability: element.double("MaxUnits").map { $0 > 0 ? $0 : 1 } ?? 1,
                workingWeekdays: calendar?.weekdays ?? WorkCalendar.standard.workingWeekdays,
                hoursPerDay: calendar?.hoursPerDay ?? defaultHoursPerDay,
                notes: element.text("Notes") ?? ""
            )
            resourceOrder.append(uid)
        }

        // Allocations, which MSPDI records as separate assignment
        // records rather than on the task itself.
        var resourceNamesByTaskUID: [Int: [String]] = [:]
        for assignment in root.child("Assignments")?.children("Assignment") ?? [] {
            guard let taskUID = assignment.int("TaskUID"),
                  let resourceUID = assignment.int("ResourceUID"),
                  let resource = resourcesByUID[resourceUID]
            else { continue }
            var names = resourceNamesByTaskUID[taskUID] ?? []
            guard !names.contains(resource.name) else { continue }
            names.append(resource.name)
            resourceNamesByTaskUID[taskUID] = names
        }

        let markerReading = MarkerField.read(root.child("ExtendedAttributes")?.children("ExtendedAttribute") ?? [])

        var tasks: [InterchangeTask] = []
        for element in root.child("Tasks")?.children("Task") ?? [] {
            guard element.int("IsNull") != 1,
                  let uid = element.int("UID"),
                  // UID 0 is the project summary task — the whole
                  // plan's own rollup row, not a task in it.
                  uid != 0,
                  let start = element.date("Start")
            else { continue }
            let isMilestone = element.int("Milestone") == 1
            let isSummary = element.int("Summary") == 1
            let kind: PrimitiveKind = isMilestone ? .milestone : (isSummary ? .summary : .task)
            let finish = element.date("Finish").map { inclusiveFinish($0, notBefore: start) } ?? start

            // See this type's doc comment: `<Work>` is only adopted as
            // effort-driven hours where the file says the task really
            // is driven by it.
            let declaresEffort = element.int("EffortDriven") == 1 || element.int("Type") == 2
            let work = declaresEffort ? element.duration("Work") : nil

            // MS Project's eleven, 0 being the primary one. Interim plans
            // are something else, and have no counterpart here.
            var baselines: [Int: ChartBaseline.Span] = [:]
            for planned in element.children("Baseline") where planned.int("Interim") != 1 {
                let number = planned.int("Number") ?? 0
                guard (0...10).contains(number), baselines[number] == nil, let start = planned.date("Start") else { continue }
                let finish = planned.date("Finish").map { inclusiveFinish($0, notBefore: start) } ?? start
                baselines[number] = ChartBaseline.Span(start: Calendar.current.startOfDay(for: start),
                                                       finish: Calendar.current.startOfDay(for: finish))
            }
            let baseline = baselines.removeValue(forKey: 0)

            // "Finish No Later Than" (constraint 7) says what a deadline
            // does; the other constraints have no counterpart here.
            let deadline = element.date("Deadline")
                ?? (element.int("ConstraintType") == 7 ? element.date("ConstraintDate") : nil)

            var markers: [InterchangeMarkerValue] = []
            let attributes = element.children("ExtendedAttribute").compactMap { attribute -> (Int, String)? in
                guard let fieldID = attribute.int("FieldID") else { return nil }
                return (fieldID, attribute.text("Value") ?? "")
            }
            for (fieldID, value) in attributes {
                guard let marker = markerReading.byFieldID[fieldID] else { continue }
                let note = attributes.first { markerReading.noteFieldIDs[marker.name.lowercased()] == $0.0 }?.1 ?? ""
                if marker.levels.isEmpty {
                    if ["1", "true", "yes"].contains(value.lowercased()) {
                        markers.append(InterchangeMarkerValue(marker: marker.name, note: note))
                    }
                } else if !value.isEmpty {
                    markers.append(InterchangeMarkerValue(marker: marker.name, level: value, note: note))
                }
            }

            tasks.append(InterchangeTask(
                externalID: String(uid),
                name: element.text("Name")?.trimmingCharacters(in: .whitespacesAndNewlines) ?? "",
                kind: kind,
                key: String(uid),
                outlineLevel: element.int("OutlineLevel") ?? 1,
                start: Calendar.current.startOfDay(for: start),
                finish: Calendar.current.startOfDay(for: finish),
                percentComplete: element.double("PercentComplete") ?? 0,
                baselineStart: baseline?.start,
                baselineFinish: baseline?.finish,
                otherBaselines: baselines,
                deadline: deadline.map { Calendar.current.startOfDay(for: $0) },
                workHours: (work ?? 0) > 0 ? work : nil,
                notes: element.text("Notes") ?? "",
                resourceNames: resourceNamesByTaskUID[uid] ?? [],
                predecessors: element.children("PredecessorLink").compactMap { link in
                    guard let predecessorUID = link.int("PredecessorUID") else { return nil }
                    return InterchangePredecessor(externalID: String(predecessorUID),
                                                  type: dependencyType(forLinkType: link.int("Type") ?? 1))
                },
                markers: markers
            ))
        }

        guard !tasks.isEmpty else { throw ChartInterchangeError.noTasks }
        // The file's task list is already in outline order — MSPDI
        // stores it the way it reads down the Gantt — and
        // `ChartInterchange` relies on that to resolve
        // `outlineLevel` into parents, so it is deliberately not
        // re-sorted here.
        return InterchangeProject(
            name: root.text("Title") ?? root.text("Name") ?? "",
            start: root.date("StartDate"),
            finish: root.date("FinishDate"),
            tasks: tasks,
            resources: resourceOrder.compactMap { resourcesByUID[$0] },
            markers: markerReading.markers
        )
    }

    /// MS Project writes a task's finish as the end of its last working
    /// day (17:00), which is the inclusive last day
    /// `InterchangeTask.finish` wants. Some other writers instead use
    /// an exclusive midnight boundary — the next day at 00:00 — which
    /// would read as one day too long, so a finish landing exactly on
    /// midnight is stepped back a day.
    private static func inclusiveFinish(_ finish: Date, notBefore start: Date) -> Date {
        let calendar = Calendar.current
        let startOfFinishDay = calendar.startOfDay(for: finish)
        guard finish == startOfFinishDay, startOfFinishDay > calendar.startOfDay(for: start) else {
            return finish
        }
        return calendar.date(byAdding: .day, value: -1, to: startOfFinishDay) ?? finish
    }

    // MARK: - Relationship types

    /// MSPDI numbers the four relationships in its own order, which is
    /// neither this app's nor an obvious one.
    private static func linkType(for type: DependencyType) -> Int {
        switch type {
        case .finishToFinish: 0
        case .finishToStart: 1
        case .startToFinish: 2
        case .startToStart: 3
        }
    }

    private static func dependencyType(forLinkType value: Int) -> DependencyType {
        switch value {
        case 0: .finishToFinish
        case 2: .startToFinish
        case 3: .startToStart
        default: .finishToStart
        }
    }

    // MARK: - Markers as custom fields

    /// A marker carried in MS Project's custom fields: a flag in a Flag
    /// field; a level marker in a Text field with a value list of its
    /// levels, lowest first; and its notes, where any value has one, in a
    /// further Text field whose alias is the marker's name and " note".
    struct MarkerField {
        var marker: InterchangeMarker
        var fieldID: Int
        var fieldName: String
        var noteFieldID: Int?
        var noteFieldName: String?

        /// MS Project's field ids for Task Text1–30 and Flag1–20.
        static let textFields: [(id: Int, name: String)] =
            zip([188743731, 188743734, 188743737, 188743740, 188743743, 188743746, 188743747, 188743748, 188743749, 188743750]
                + Array(188743997...188744016), 1...30).map { ($0, "Text\($1)") }
        static let flagFields: [(id: Int, name: String)] =
            zip(Array(188743752...188743761) + Array(188743972...188743981), 1...20).map { ($0, "Flag\($1)") }

        /// The fields a project's markers take, in order. A marker beyond
        /// the twenty flags or thirty text fields MS Project has is left out.
        static func allocate(for project: InterchangeProject) -> [MarkerField] {
            var flags = flagFields[...]
            var texts = textFields[...]
            var out: [MarkerField] = []
            for marker in project.markers {
                let isFlag = marker.levels.isEmpty
                guard let field = isFlag ? flags.popFirst() : texts.popFirst() else { continue }
                var allocated = MarkerField(marker: marker, fieldID: field.id, fieldName: field.name)
                if project.tasks.contains(where: { $0.markers.contains { $0.marker == marker.name && !$0.note.isEmpty } }),
                   let note = texts.popFirst() {
                    allocated.noteFieldID = note.id
                    allocated.noteFieldName = note.name
                }
                out.append(allocated)
            }
            return out
        }

        struct Reading {
            var markers: [InterchangeMarker] = []
            var byFieldID: [Int: InterchangeMarker] = [:]
            var noteFieldIDs: [String: Int] = [:]
        }

        /// The markers a file's custom-field definitions describe: a Flag
        /// field with an alias is a flag, a Text field with a value list a
        /// level marker, and a Text field aliased "<marker> note" its notes.
        /// Other custom fields aren't markers, and are left alone.
        static func read(_ definitions: [XMLElement]) -> Reading {
            var reading = Reading()
            var plainText: [(id: Int, alias: String)] = []
            for definition in definitions {
                guard let fieldID = definition.int("FieldID"),
                      let alias = definition.text("Alias")?.trimmingCharacters(in: .whitespacesAndNewlines), !alias.isEmpty
                else { continue }
                let values = definition.child("ValueList")?.children("Value").compactMap { $0.text("Value") } ?? []
                if flagFields.contains(where: { $0.id == fieldID }) {
                    let marker = InterchangeMarker(name: alias)
                    reading.markers.append(marker)
                    reading.byFieldID[fieldID] = marker
                } else if textFields.contains(where: { $0.id == fieldID }) {
                    if values.count >= 2 {
                        let marker = InterchangeMarker(name: alias, levels: values)
                        reading.markers.append(marker)
                        reading.byFieldID[fieldID] = marker
                    } else {
                        plainText.append((fieldID, alias))
                    }
                }
            }
            for (fieldID, alias) in plainText where alias.lowercased().hasSuffix(" note") {
                let name = String(alias.dropLast(" note".count)).lowercased()
                if reading.markers.contains(where: { $0.name.lowercased() == name }) {
                    reading.noteFieldIDs[name] = fieldID
                }
            }
            return reading
        }
    }

    private static func extendedAttributesElement(_ fields: [MarkerField]) -> XMLElement {
        let attributes = element("ExtendedAttributes")
        func define(_ id: Int, _ name: String, alias: String, values: [String]) {
            let definition = element("ExtendedAttribute")
            definition.addChild(element("FieldID", String(id)))
            definition.addChild(element("FieldName", name))
            definition.addChild(element("Alias", alias))
            if !values.isEmpty {
                let list = element("ValueList")
                for (index, value) in values.enumerated() {
                    let entry = element("Value")
                    entry.addChild(element("ID", String(index + 1)))
                    entry.addChild(element("Value", value))
                    list.addChild(entry)
                }
                definition.addChild(list)
            }
            attributes.addChild(definition)
        }
        for field in fields {
            define(field.fieldID, field.fieldName, alias: field.marker.name, values: field.marker.levels)
            if let noteID = field.noteFieldID, let noteName = field.noteFieldName {
                define(noteID, noteName, alias: field.marker.name + " note", values: [])
            }
        }
        return attributes
    }

    private static func extendedAttribute(fieldID: Int, value: String) -> XMLElement {
        let attribute = element("ExtendedAttribute")
        attribute.addChild(element("FieldID", String(fieldID)))
        attribute.addChild(element("Value", value))
        return attribute
    }

    // MARK: - Scalars

    private static func element(_ name: String, _ value: String? = nil) -> XMLElement {
        let element = XMLElement(name: name)
        if let value { element.stringValue = value }
        return element
    }

    private static func decimal(_ value: Double) -> String {
        value == value.rounded() ? String(format: "%.1f", value) : String(format: "%.4f", value)
    }

    /// MSPDI's date-time form: local wall-clock with no zone offset,
    /// which is how MS Project writes every date in the file.
    private static let dateTimeFormatter: DateFormatter = {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.timeZone = .current
        formatter.dateFormat = "yyyy-MM-dd'T'HH:mm:ss"
        return formatter
    }()

    private static func dateTime(_ date: Date, hour: Int) -> String {
        let calendar = Calendar.current
        let stamped = calendar.date(bySettingHour: hour, minute: 0, second: 0,
                                    of: calendar.startOfDay(for: date)) ?? date
        return dateTimeFormatter.string(from: stamped)
    }

    /// An ISO 8601 duration as MSPDI states work and duration.
    private static func isoDuration(hours: Double) -> String {
        let totalMinutes = max(0, Int((hours * 60).rounded()))
        return "PT\(totalMinutes / 60)H\(totalMinutes % 60)M0S"
    }

    /// `"13:30:00"` → 13.5 hours past midnight.
    private static func clockHours(_ value: String?) -> Double? {
        guard let parts = value?.split(separator: ":"), !parts.isEmpty else { return nil }
        let numbers = parts.compactMap { Double($0) }
        guard let hours = numbers.first else { return nil }
        return hours + (numbers.count > 1 ? numbers[1] / 60 : 0) + (numbers.count > 2 ? numbers[2] / 3600 : 0)
    }

    /// Parses `PT40H0M0S`, and the day/month/year components a writer
    /// may use as well. A `D` is taken as MS Project's own eight-hour
    /// working day rather than 24 clock hours, since these durations
    /// measure work, not elapsed time.
    fileprivate static func parseISODuration(_ value: String) -> Double? {
        var text = value.trimmingCharacters(in: .whitespacesAndNewlines).uppercased()
        guard text.hasPrefix("P") else { return Double(text) }
        text.removeFirst()
        var hours = 0.0
        var digits = ""
        var inTime = false
        for character in text {
            if character == "T" {
                inTime = true
                digits = ""
                continue
            }
            if character.isNumber || character == "." {
                digits.append(character)
                continue
            }
            let amount = Double(digits) ?? 0
            digits = ""
            switch character {
            case "Y": hours += amount * 260 * defaultHoursPerDay
            case "M": hours += inTime ? amount / 60 : amount * 20 * defaultHoursPerDay
            case "W": hours += amount * 5 * defaultHoursPerDay
            case "D": hours += amount * defaultHoursPerDay
            case "H": hours += amount
            case "S": hours += amount / 3600
            default: break
            }
        }
        return hours
    }

    fileprivate static func parseDateTime(_ value: String) -> Date? {
        let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
        if let date = dateTimeFormatter.date(from: trimmed) { return date }
        if let date = ISO8601DateFormatter().date(from: trimmed) { return date }
        let dayOnly = DateFormatter()
        dayOnly.locale = Locale(identifier: "en_US_POSIX")
        dayOnly.timeZone = .current
        dayOnly.dateFormat = "yyyy-MM-dd"
        return dayOnly.date(from: trimmed)
    }
}

/// Element lookup by *local* name, which sidesteps MSPDI's default
/// namespace entirely. `elements(forName:)` matches the qualified name,
/// so it silently returns nothing for a document whose elements are all
/// in `http://schemas.microsoft.com/project` unless every lookup is
/// namespace-qualified — and files in the wild vary in whether they
/// declare that namespace at all.
nonisolated private extension XMLElement {
    func children(_ name: String) -> [XMLElement] {
        (children ?? []).compactMap { $0 as? XMLElement }.filter { ($0.localName ?? $0.name) == name }
    }

    func child(_ name: String) -> XMLElement? { children(name).first }

    func text(_ name: String) -> String? {
        guard let value = child(name)?.stringValue, !value.isEmpty else { return nil }
        return value
    }

    func int(_ name: String) -> Int? {
        guard let value = text(name) else { return nil }
        return Int(value) ?? Double(value).map { Int($0.rounded()) }
    }

    func double(_ name: String) -> Double? { text(name).flatMap(Double.init) }

    func date(_ name: String) -> Date? { text(name).flatMap(MSPDIInterchange.parseDateTime) }

    /// Hours, from an ISO 8601 duration.
    func duration(_ name: String) -> Double? { text(name).flatMap(MSPDIInterchange.parseISODuration) }
}

#endif
