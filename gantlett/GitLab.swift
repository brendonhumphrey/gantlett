import CoreGraphics
import Foundation

/// What a GitLab project's issues become on a chart (see
/// `docs/spec/gitlab.md`). Takes what was fetched as values and edits a
/// project, so it needs no network and no server to test. The port's
/// `model/GitLab`, rule for rule.
nonisolated enum GitLab {
    static let kind = "gitlab"

    struct User: Equatable, Sendable {
        var id: String
        var name: String
    }

    struct Milestone: Equatable, Sendable {
        var id: String
        var title: String
        var url: String
        /// Days as GitLab writes them, `yyyy-MM-dd`, which also sort.
        var start: String?
        var due: String?
    }

    struct Issue: Equatable, Sendable {
        /// The global one, which survives a move between projects.
        var id: String
        /// `#42`.
        var key: String
        var url: String
        var title: String
        var start: String?
        var due: String?
        var isClosed: Bool
        /// The share of the description's checklist done, when it has one.
        var checklist: Double?
        var assignees: [User]
        var milestone: Milestone?
        /// Where it went, if it was moved to another project.
        var movedTo: String?
        /// One of GitLab's tasks, which an issue can hold.
        var isTask = false
        /// The ID of the issue holding it, empty for none, or nil where that
        /// isn't known (REST doesn't say).
        var parent: String?
        /// From 19.7, a guard against somebody else changing the title in
        /// between.
        var lockVersion: JSONValue?

        var number: Int { Int(key.dropFirst()) ?? 0 }
    }

    struct Fetched: Sendable {
        var issues: [Issue] = []
        /// Issues on the chart that the server answered "not found" for.
        var notFound: Set<String> = []

        init(issues: [Issue] = [], notFound: Set<String> = []) {
            self.issues = issues
            self.notFound = notFound
        }

        /// Entries of `GET /projects/:id/issues`, each once: paging can
        /// repeat one that moved between pages.
        init(json: [JSONValue]) {
            var seen: Set<String> = []
            issues = json.compactMap(Issue.init(json:)).filter { seen.insert($0.id).inserted }
        }
    }

    /// A field changed on both sides, differently. Values are in GitLab's
    /// terms.
    struct Clash: Equatable, Sendable {
        var sheet: UUID
        var item: UUID
        var field: Field
        var chart: JSONValue
        var gitlab: JSONValue
    }

    struct Result: Sendable {
        var added: [UUID] = []
        var updated: [UUID] = []
        var clashes: [Clash] = []
        var notFound: [UUID] = []
        var moved: [UUID] = []
        /// Due before they start: drawn as a day, on the due date.
        var backToFront: [UUID] = []
    }

    /// The fields that settle by the table, by their keys in `synced`.
    enum Field: String, CaseIterable, Sendable {
        case title, start, due, state, assignees, milestone
        /// The issue holding one of GitLab's tasks.
        case parent
    }

    /// An unconnected task with the same name as an issue about to be
    /// added.
    struct NameMatch: Sendable {
        var sheet: UUID
        var item: UUID
        var issue: Issue
    }

    fileprivate static let issueKind = "issue"
    fileprivate static let milestoneKind = "milestone"
    fileprivate static let userKind = "user"
    fileprivate static let duePart = "due"
    fileprivate static let progressKey = "progress"
    fileprivate static let typeKey = "type"
    fileprivate static let task = JSONValue.string("task")
    fileprivate static let opened = JSONValue.string("opened")
    fileprivate static let closed = JSONValue.string("closed")
}

// MARK: - Reading GitLab's JSON

nonisolated extension GitLab.Milestone {
    init?(json: JSONValue) {
        guard let object = json.object, let id = GitLab.Issue.identifier(object["id"]) else { return nil }
        self.init(id: id, title: object["title"]?.string ?? "", url: object["web_url"]?.string ?? "",
                  start: GitLab.Issue.day(object["start_date"]), due: GitLab.Issue.day(object["due_date"]))
    }
}

nonisolated extension GitLab.Issue {
    init?(json: JSONValue) {
        guard let object = json.object, let id = Self.identifier(object["id"]) else { return nil }
        self.id = id
        key = "#" + (Self.identifier(object["iid"]) ?? "")
        url = object["web_url"]?.string ?? ""
        title = object["title"]?.string ?? ""
        start = Self.day(object["start_date"])
        due = Self.day(object["due_date"])
        isClosed = object["state"] == GitLab.closed
        let tasks = object["task_completion_status"]?.object
        if let count = tasks?["count"]?.double, count > 0 {
            checklist = min(max((tasks?["completed_count"]?.double ?? 0) / count, 0), 1)
        }
        assignees = (object["assignees"]?.array ?? []).compactMap { person in
            Self.identifier(person.object?["id"]).map { GitLab.User(id: $0, name: person.object?["name"]?.string ?? "") }
        }
        milestone = object["milestone"].flatMap(GitLab.Milestone.init(json:))
        if case .integer? = object["lock_version"] { lockVersion = object["lock_version"] }
        movedTo = Self.identifier(object["moved_to_id"])
        isTask = object["issue_type"]?.string == "task"
    }

    fileprivate static func identifier(_ value: JSONValue?) -> String? {
        if case .integer(let number)? = value { return String(number) }
        return value?.string.flatMap { $0.isEmpty ? nil : $0 }
    }

    fileprivate static func day(_ value: JSONValue?) -> String? {
        value?.string.flatMap(Holiday.parse).map { Holiday(date: $0, name: "").dayString }
    }

    /// What GitLab has for each field that settles by the table.
    fileprivate var values: [GitLab.Field: JSONValue] {
        var values: [GitLab.Field: JSONValue] = [
            .title: .string(title), .start: Self.valueOrNull(start), .due: Self.valueOrNull(due),
            .state: isClosed ? GitLab.closed : GitLab.opened,
            .assignees: GitLab.list(assignees.map(\.id)), .milestone: Self.valueOrNull(milestone?.id),
        ]
        if let parent { values[.parent] = parent.isEmpty ? .null : .string(parent) }
        return values
    }

    private static func valueOrNull(_ text: String?) -> JSONValue { text.map(JSONValue.string) ?? .null }
}

// MARK: - The chart in GitLab's terms

nonisolated extension GitLab {
    /// Whether something stands for one of GitLab's tasks, rather than an
    /// issue.
    fileprivate static func isTask(_ item: GanttItem) -> Bool { item.external?.synced[typeKey] == task }

    fileprivate static func list(_ ids: [String]) -> JSONValue { .array(Set(ids).sorted().map(JSONValue.string)) }

    /// A field of a connected object as the chart has it.
    static func chartValue(_ field: Field, of item: GanttItem, in chart: ChartModel) -> JSONValue {
        switch field {
        case .title:
            return .string(item.name)
        case .start:
            return .string(chart.calendarDay(Int(item.startDay.rounded(.down))))
        case .due:
            return .string(chart.calendarDay(lastDay(of: item)))
        case .state:
            // An open issue whose checklist is all ticked reads 100%
            // without anybody closing it.
            if let synced = item.external?.synced, synced[Field.state.rawValue] == opened,
               let checklist = synced[progressKey]?.double, abs(checklist * 100 - item.percentComplete) < 0.001 {
                return opened
            }
            return item.percentComplete >= 100 ? closed : opened
        case .assignees:
            return list(item.resourceIDs.compactMap { id in
                guard let person = chart.resource(withID: id)?.external, person.kind == userKind,
                      person.connection == item.external?.connection else { return nil }
                return person.id
            })
        case .milestone, .parent:
            // The nearest one, so a person's own groups inside a milestone
            // or an issue are theirs to make; and past any of GitLab's
            // tasks, which hold nothing.
            var visited: Set<UUID> = []
            var above = item.parentID
            while let id = above, visited.insert(id).inserted, let parent = chart.item(withID: id) {
                if let reference = parent.external, reference.kind == (field == .parent ? issueKind : milestoneKind),
                   reference.connection == item.external?.connection, !isTask(parent) {
                    return .string(reference.id)
                }
                above = parent.parentID
            }
            return .null
        }
    }

    /// GitLab's due date is the last day of work; a task's finish is the
    /// midnight after, and a milestone is on its day.
    static func lastDay(of item: GanttItem) -> Int {
        let first = Int(item.startDay.rounded(.down))
        return item.kind == .milestone ? first : max(first, Int(item.endDay.rounded(.up)) - 1)
    }
}

nonisolated extension ChartModel {
    /// Midnight on the project's first day. Read from its middle, so a
    /// start saved an hour or two out, across a clock change, is still that
    /// day.
    private var firstMidnight: Date {
        Calendar.current.startOfDay(for: projectStart.addingTimeInterval(12 * 3600))
    }

    /// Day `index` from the project start as `yyyy-MM-dd`, counted on the
    /// calendar rather than in seconds, which a clock change would put out.
    func calendarDay(_ index: Int) -> String {
        let date = Calendar.current.date(byAdding: .day, value: index, to: firstMidnight) ?? projectStart
        return Holiday(date: date, name: "").dayString
    }

    /// The reverse; nil for something that isn't a day.
    func dayIndex(_ text: String?) -> Int? {
        guard let date = text.flatMap(Holiday.parse) else { return nil }
        return Calendar.current.dateComponents([.day], from: firstMidnight, to: date).day
    }

    fileprivate func isWeekdayWorked(_ index: Int, holidays: Set<Int>) -> Bool {
        guard let date = Calendar.current.date(byAdding: .day, value: index, to: firstMidnight) else { return false }
        return (2...6).contains(Calendar.current.component(.weekday, from: date)) && !holidays.contains(index)
    }

    /// The far end of the five working days a guess covers, walking `step`
    /// (1 forward, -1 back) from `index`. Bounded, for a chart whose
    /// holidays leave no working days at all.
    fileprivate func guessedEnd(from index: Int, step: Int) -> Int {
        let holidays = holidayDays
        var worked = 0
        for offset in 0..<365 where isWeekdayWorked(index + offset * step, holidays: holidays) {
            worked += 1
            if worked == 5 { return index + offset * step }
        }
        return index + 4 * step
    }

    var lastRow: Int {
        items.filter { $0.kind != .timeBar }.map { Self.coveredRows(of: $0).upperBound }.max() ?? -1
    }

    /// Makes room for a row below `row` and returns it.
    mutating func openRow(below row: Int) -> Int {
        for index in items.indices where items[index].kind != .timeBar && items[index].row > row {
            items[index].row += 1
        }
        swimlanes.openRows(1, at: row + 1, for: row)
        return row + 1
    }

    /// The last row a summary holds, above the milestone that closes it.
    func foot(of summary: UUID, except: Set<UUID> = []) -> Int {
        let held = descendantIDs(of: summary)
        return items.filter { held.contains($0.id) && !except.contains($0.id) && $0.external?.part != GitLab.duePart }
            .map(\.row).reduce(item(withID: summary)?.row ?? lastRow, max)
    }

    /// Puts an item in `parent` (or in nothing) on the row below `foot`,
    /// with all it holds.
    mutating func move(_ id: UUID, into parent: UUID?, below foot: Int) {
        guard let top = item(withID: id)?.row else { return }
        let block = descendantIDs(of: id).union([id])
        let rows = (items.filter { block.contains($0.id) }.map(\.row).max() ?? top) - top + 1
        for index in items.indices {
            if block.contains(items[index].id) {
                items[index].row = foot + 1 + max(0, items[index].row - top)
            } else if items[index].kind != .timeBar, items[index].row > foot {
                items[index].row += rows
            }
        }
        swimlanes.openRows(rows, at: foot + 1, for: foot)
        change(id) { $0.parentID = parent }
    }

    mutating func change(_ id: UUID, _ edit: (inout GanttItem) -> Void) {
        guard let index = items.firstIndex(where: { $0.id == id }) else { return }
        edit(&items[index])
    }

    mutating func setSpan(of id: UUID, from start: Int, through due: Int) {
        change(id) {
            $0.startDay = Double(start)
            // An effort-driven task's length is worked out from its hours.
            if !$0.isEffortDriven { $0.durationDays = Double(max(1, due - start + 1)) }
        }
        if let item = item(withID: id), item.isWorkingDayTask {
            let count = max(1, workingDayCount(for: item))
            change(id) { $0.workDays = count }
        }
    }

    /// Settles a chart a refresh has changed, and grows it to hold what
    /// landed.
    mutating func settleAfterRefresh() {
        let earliest = Int((items.filter { $0.kind != .separator }.map(\.startDay).min() ?? 0).rounded(.down))
        if earliest < 0 {
            projectStart = Calendar.current.date(byAdding: .day, value: earliest, to: projectStart) ?? projectStart
            for index in items.indices { items[index].startDay -= Double(earliest) }
        }
        settleDerivedFields()
        extendEnd(toCoverDay: items.map(\.endDay).max() ?? 0)
        rowCount = max(rowCount, lastRow + 3)
    }
}

// MARK: - Refreshing

nonisolated extension GitLab {
    /// The project's charts while an edit runs, and what's needed to place
    /// things among them.
    private struct Work {
        let connection: Connection
        let sheets: [UUID]
        var charts: [ChartModel]
        var milestones: [String: Milestone] = [:]
        var people: [String: User] = [:]
        var touched: Set<Int> = []

        init(_ project: ChartProject, connection: Connection) {
            self.connection = connection
            sheets = project.sheets.map(\.id)
            charts = project.sheets.map(\.chart)
        }

        /// Notes the milestones and people `fetched` mentions.
        mutating func learn(_ fetched: Fetched) {
            for issue in fetched.issues {
                if let milestone = issue.milestone { milestones[milestone.id] = milestone }
                for user in issue.assignees { people[user.id] = user }
            }
        }

        func reference(_ kind: String, _ id: String, key: String = "", url: String = "", part: String = "") -> ExternalReference {
            ExternalReference(connection: connection.id, kind: kind, id: id, key: key, url: url, part: part)
        }

        /// The object standing for something; the first, in a file with
        /// more than one.
        func find(_ kind: String, _ id: String, part: String = "") -> (sheet: Int, item: UUID)? {
            let wanted = reference(kind, id, part: part)
            for (sheet, chart) in charts.enumerated() {
                if let item = chart.items.first(where: { $0.external?.matches(wanted) == true }) { return (sheet, item.id) }
            }
            return nil
        }

        /// The tab new issues land on: the one the connection made, or the
        /// first that has any.
        func home(in project: ChartProject) -> Int {
            if let tab = connection.options["tab"]?.string.flatMap(UUID.init(uuidString:)), let index = sheets.firstIndex(of: tab) {
                return index
            }
            return charts.firstIndex { $0.items.contains { $0.external?.connection == connection.id } } ?? project.activeIndex
        }

        /// The summary standing for a milestone, made at the foot of the
        /// chart if there isn't one. Nil when there's no telling where to
        /// put it: it's on another tab, or was dismissed.
        mutating func summary(for id: String, on sheet: Int) -> UUID? {
            if let place = find(milestoneKind, id) { return place.sheet == sheet ? place.item : nil }
            guard let milestone = milestones[id], !connection.isDismissed(reference(milestoneKind, id)) else { return nil }
            let chart = charts[sheet]
            var item = chart.newItem(kind: .summary, day: Double(chart.dayIndex(milestone.start) ?? 0), row: chart.lastRow + 1)
            item.name = milestone.title
            item.external = reference(milestoneKind, id, url: milestone.url)
            item.external?.synced = [Field.title.rawValue: .string(milestone.title)]
            charts[sheet].items.append(item)
            touched.insert(sheet)
            return item.id
        }

        /// The diamond at a milestone's due date, last in its summary.
        mutating func addDueMark(_ milestone: Milestone) {
            let mark = reference(milestoneKind, milestone.id, url: milestone.url, part: duePart)
            guard let due = milestone.due, let place = find(milestoneKind, milestone.id), !connection.isDismissed(mark),
                  find(milestoneKind, milestone.id, part: duePart) == nil,
                  let day = charts[place.sheet].dayIndex(due) else { return }
            let row = charts[place.sheet].openRow(below: charts[place.sheet].foot(of: place.item))
            var item = charts[place.sheet].newItem(kind: .milestone, day: Double(day), row: row)
            item.name = milestone.title + " due"
            item.parentID = place.item
            item.external = mark
            item.external?.synced = [Field.due.rawValue: .string(due)]
            charts[place.sheet].items.append(item)
            touched.insert(place.sheet)
        }

        /// Puts a task in a milestone's summary, or outside them all,
        /// keeping it off other rows.
        mutating func move(_ id: UUID, on sheet: Int, to milestone: String?) {
            guard let milestone else {
                // Below the outermost summary it was in, so it isn't left
                // among that one's children.
                let above = charts[sheet].ancestorIDs(of: id)
                guard let outermost = above.first(where: { charts[sheet].item(withID: $0)?.parentID == nil }) else { return }
                let held = charts[sheet].descendantIDs(of: outermost).union([outermost])
                let last = charts[sheet].items.filter { held.contains($0.id) }.map(\.row).max() ?? 0
                return charts[sheet].move(id, into: nil, below: last)
            }
            // With nowhere to go it stays, recorded as a guess rather than
            // a change.
            guard let summary = summary(for: milestone, on: sheet) else { return }
            let block = charts[sheet].descendantIDs(of: id).union([id])
            charts[sheet].move(id, into: summary, below: charts[sheet].foot(of: summary, except: block))
        }

        /// The object on `sheet` standing for the issue `parent`, if `id`
        /// can go in it. Nil for one that isn't there, or that a link
        /// already ties to it, which can't be to its own summary.
        func holder(_ parent: String, on sheet: Int, for id: UUID? = nil) -> UUID? {
            guard let place = find(issueKind, parent), place.sheet == sheet, let item = charts[sheet].item(withID: place.item),
                  !GitLab.isTask(item), item.kind == .task || item.kind == .summary else { return nil }
            guard let id else { return item.id }
            let block = charts[sheet].descendantIDs(of: id).union([id])
            let above = Set(charts[sheet].ancestorIDs(of: item.id)).union([item.id])
            guard !block.contains(item.id), !charts[sheet].dependencies.contains(where: {
                (block.contains($0.fromID) && above.contains($0.toID)) || (block.contains($0.toID) && above.contains($0.fromID))
            }) else { return nil }
            return item.id
        }

        /// Puts one of GitLab's tasks in the issue `parent`, which becomes a
        /// summary, or takes it out of the one it's in, to its own
        /// milestone. `emptied` is an issue left with nothing in it, which
        /// is a task again. Nil if nothing moved.
        mutating func follow(_ id: UUID, on sheet: Int, to parent: String) -> (moved: UUID, emptied: UUID?)? {
            guard let item = charts[sheet].item(withID: id) else { return nil }
            let was = GitLab.chartValue(.parent, of: item, in: charts[sheet]).string ?? ""
            guard was != parent else { return nil }
            if parent.isEmpty {
                let milestone = item.external?.synced[Field.milestone.rawValue]?.string
                move(id, on: sheet, to: milestone.flatMap { summary(for: $0, on: sheet) == nil ? nil : $0 })
            } else {
                guard let holder = holder(parent, on: sheet, for: id) else { return nil }
                charts[sheet].change(holder) { $0.kind = .summary }
                let block = charts[sheet].descendantIDs(of: id).union([id])
                charts[sheet].move(id, into: holder, below: charts[sheet].foot(of: holder, except: block))
            }
            guard !was.isEmpty, let old = find(issueKind, was), old.sheet == sheet,
                  charts[sheet].descendantIDs(of: old.item).isEmpty else { return (id, nil) }
            charts[sheet].change(old.item) {
                $0.kind = .task
                $0.isCollapsed = false
            }
            let synced = charts[sheet].item(withID: old.item)?.external?.synced ?? [:]
            var values: [Field: JSONValue] = [:]
            for field in [Field.start, .due, .state, .assignees] { values[field] = synced[field.rawValue] }
            _ = take([.start, .due, .state, .assignees], values, on: sheet, item: old.item, checklist: synced[progressKey]?.double, isNew: true)
            return (id, old.item)
        }

        /// What the chart shows for `field` that nobody chose: a value
        /// made up to draw a missing one, or no milestone, when the one
        /// agreed has nothing standing for it to be in (its summary was
        /// disconnected or deleted, which says nothing about its issues).
        func guess(for field: Field, in reference: ExternalReference, shown: JSONValue) -> JSONValue? {
            if field == .milestone, shown == .null, let agreed = reference.synced[field.rawValue]?.string,
               find(milestoneKind, agreed) == nil { return shown }
            // The same for the issue it was in, which is on another tab if
            // this was moved to one.
            if field == .parent, shown == .null, let agreed = reference.synced[field.rawValue]?.string {
                let own = find(issueKind, reference.id)
                if own.map({ here in !charts[here.sheet].items.contains { $0.external?.matches(self.reference(issueKind, agreed)) == true } }) ?? true {
                    return shown
                }
            }
            return reference.guessed[field.rawValue]
        }

        mutating func assign(_ ids: [String], to item: UUID, on sheet: Int) {
            func person(_ resource: Resource) -> String? {
                guard let reference = resource.external, reference.kind == userKind, reference.connection == connection.id else { return nil }
                return reference.id
            }
            // Somebody who isn't a GitLab user is the chart's own business,
            // and stays.
            var allocation = (charts[sheet].item(withID: item)?.resourceIDs ?? []).filter { id in
                charts[sheet].resource(withID: id).flatMap(person).map(ids.contains) ?? true
            }
            for id in ids {
                let resource: UUID
                if let known = charts[sheet].resources.first(where: { person($0) == id }) {
                    resource = known.id
                } else {
                    resource = charts[sheet].addResource(name: people[id]?.name)
                    if var added = charts[sheet].resource(withID: resource) {
                        added.external = reference(userKind, id)
                        charts[sheet].update(added)
                    }
                }
                if !allocation.contains(resource) { allocation.append(resource) }
            }
            charts[sheet].change(item) { $0.resourceIDs = allocation }
        }

        /// Applies what `fields` ask for to one task. Returns whether its
        /// dates came back to front.
        mutating func take(_ fields: Set<Field>, _ values: [Field: JSONValue], on sheet: Int, item id: UUID,
                           checklist: Double?, isNew: Bool = false) -> Bool {
            guard let before = charts[sheet].item(withID: id) else { return false }
            let guessed = before.external?.guessed ?? [:]
            if fields.contains(.title), let title = values[.title]?.string { charts[sheet].change(id) { $0.name = title } }
            if fields.contains(.state) {
                let done = values[.state] == closed ? 100 : (checklist ?? 0) * 100
                charts[sheet].change(id) { $0.percentComplete = done }
            }
            if fields.contains(.assignees) { assign(values[.assignees]?.array?.compactMap(\.string) ?? [], to: id, on: sheet) }
            if fields.contains(.milestone) { move(id, on: sheet, to: values[.milestone]?.string) }

            let chart = charts[sheet]
            guard let item = chart.item(withID: id) else { return false }
            let newStart = fields.contains(.start) ? chart.dayIndex(values[.start]?.string) : nil
            let newDue = fields.contains(.due) ? chart.dayIndex(values[.due]?.string) : nil
            var start = newStart ?? Int(item.startDay.rounded(.down))
            var due = newDue ?? GitLab.lastDay(of: item)
            guard newStart != nil || newDue != nil else {
                // The dates are what's agreed; who does it doesn't change
                // them.
                if fields.contains(.assignees) { charts[sheet].setSpan(of: id, from: start, through: due) }
                return false
            }
            func isGuess(_ field: Field) -> Bool {
                isNew || GitLab.chartValue(field, of: item, in: chart) == guessed[field.rawValue]
            }
            if newStart == nil, isGuess(.start) {
                start = chart.guessedEnd(from: due, step: -1)
            } else if newDue == nil, isGuess(.due) {
                due = chart.guessedEnd(from: start, step: 1)
            }
            var backToFront = false
            if due < start {
                backToFront = newStart != nil && newDue != nil
                // One day: on the due date, unless the start is the
                // person's own.
                if newStart != nil { start = due } else { due = start }
            }
            charts[sheet].setSpan(of: id, from: start, through: due)
            return backToFront
        }

        /// Once everything has landed and the chart has settled, records
        /// what it shows wherever that isn't what GitLab has: a made-up
        /// date, or one moved off a day nobody works. A task held back by a
        /// link is left out, since that's a real difference, waiting to be
        /// pushed.
        mutating func recordGuesses(_ fields: Set<Field>, for id: UUID, on sheet: Int) {
            guard let item = charts[sheet].item(withID: id), var reference = item.external else { return }
            let isLinked = charts[sheet].dependencies.contains { $0.toID == id }
            for field in fields {
                let shown = GitLab.chartValue(field, of: item, in: charts[sheet])
                let agreed = reference.synced[field.rawValue]
                let isDate = field == .start || field == .due
                let isReal = shown == agreed || (isDate && isLinked && agreed != .null && agreed != nil)
                reference.guessed[field.rawValue] = isReal ? nil : shown
            }
            charts[sheet].change(id) { $0.external = reference }
        }

        func write(to project: inout ChartProject) {
            for (id, chart) in zip(sheets, charts) where project.sheet(withID: id)?.chart != chart { project.setChart(chart, forSheet: id) }
        }
    }

    private static func groupsByMilestone(_ connection: Connection) -> Bool {
        connection.options["groupBy"]?.string != "nothing"
    }

    /// Settles what was fetched against the project as it is now, adding
    /// what's new. Neither overwrites a change waiting to be pushed nor
    /// deletes anything. Fetching the same again changes nothing.
    static func refresh(_ project: inout ChartProject, connection id: UUID, with fetched: Fetched, today: Date) -> Result {
        var result = Result()
        guard let connection = project.connection(withID: id), connection.kind == kind else { return result }
        let isGrouped = groupsByMilestone(connection)
        var work = Work(project, connection: connection)
        let home = work.home(in: project)
        work.learn(fetched)
        var landed: [(sheet: Int, item: UUID, fields: Set<Field>)] = []

        // The milestones already here.
        for milestone in work.milestones.values.sorted(by: { $0.id < $1.id }) {
            for (part, field, value) in [("", Field.title, JSONValue.string(milestone.title)),
                                         (duePart, Field.due, milestone.due.map(JSONValue.string) ?? .null)] {
                guard let place = work.find(milestoneKind, milestone.id, part: part),
                      let item = work.charts[place.sheet].item(withID: place.item), let reference = item.external else { continue }
                let shown = chartValue(field, of: item, in: work.charts[place.sheet])
                let outcome = Settling.settle(chart: shown, other: value, agreed: reference.synced[field.rawValue],
                                              guessed: reference.guessed[field.rawValue])
                switch outcome {
                case .unchanged, .pending:
                    continue
                case .clash:
                    result.clashes.append(Clash(sheet: work.sheets[place.sheet], item: item.id, field: field, chart: shown, gitlab: value))
                    continue
                case .take:
                    let day = work.charts[place.sheet].dayIndex(milestone.due)
                    work.charts[place.sheet].change(item.id) {
                        if field == .title { $0.name = milestone.title } else if let day { $0.startDay = Double(day) }
                    }
                    result.updated.append(item.id)
                case .agree:
                    break
                }
                work.charts[place.sheet].change(item.id) { $0.external?.synced[field.rawValue] = value }
                work.touched.insert(place.sheet)
                landed.append((place.sheet, item.id, [field]))
            }
        }

        var fresh: [Issue] = []
        // GitLab's tasks whose issue is to be followed, once every issue is
        // here to be in; and the issues about to be added, to the home tab.
        var moves: [(sheet: Int, item: UUID, parent: String)] = []
        let coming = Set(fetched.issues.filter {
            !$0.isTask && $0.movedTo == nil && work.find(issueKind, $0.id) == nil && !connection.isDismissed(work.reference(issueKind, $0.id))
        }.map(\.id))
        for issue in fetched.issues {
            guard let (sheet, id) = work.find(issueKind, issue.id), var item = work.charts[sheet].item(withID: id),
                  var reference = item.external else {
                if !connection.isDismissed(work.reference(issueKind, issue.id)), issue.movedTo == nil { fresh.append(issue) }
                continue
            }
            reference.key = issue.key
            reference.url = issue.url
            reference.notFound = false
            if issue.movedTo != nil { result.moved.append(id) }

            let values = issue.values
            var taken: Set<Field> = [], steady: Set<Field> = []
            reference.synced[typeKey] = issue.isTask ? task : nil
            item.external = reference
            var isMovingIn = false
            if let parent = issue.parent, let value = values[.parent], !isDerived(.parent, on: item, in: work.charts[sheet], isGrouped: isGrouped) {
                let shown = chartValue(.parent, of: item, in: work.charts[sheet])
                let wasLeftOut = reference.guessed[Field.parent.rawValue] != nil
                let outcome = Settling.settle(chart: shown, other: value, agreed: reference.synced[Field.parent.rawValue] ?? .null,
                                              guessed: work.guess(for: .parent, in: reference, shown: shown))
                if outcome == .clash {
                    result.clashes.append(Clash(sheet: work.sheets[sheet], item: id, field: .parent, chart: shown, gitlab: value))
                } else if outcome != .pending {
                    reference.synced[Field.parent.rawValue] = value
                }
                // Or there was no issue here for it to be in, and now there
                // may be.
                if outcome == .take || (outcome == .unchanged && wasLeftOut && shown != value) {
                    moves.append((sheet, id, parent))
                    isMovingIn = !parent.isEmpty && (work.holder(parent, on: sheet, for: id) != nil || (sheet == home && coming.contains(parent)))
                }
            }
            for field in Field.allCases where field != .parent {
                let value = values[field] ?? .null
                // What the chart works out for itself isn't compared.
                if isDerived(field, on: item, in: work.charts[sheet], isGrouped: isGrouped) || (field == .milestone && isMovingIn) {
                    reference.synced[field.rawValue] = value
                    continue
                }
                let shown = chartValue(field, of: item, in: work.charts[sheet])
                switch Settling.settle(chart: shown, other: value, agreed: reference.synced[field.rawValue],
                                       guessed: work.guess(for: field, in: reference, shown: shown)) {
                case .take:
                    taken.insert(field)
                case .agree:
                    reference.synced[field.rawValue] = value
                    steady.insert(field)
                case .unchanged:
                    steady.insert(field)
                case .pending:
                    break
                case .clash:
                    result.clashes.append(Clash(sheet: work.sheets[sheet], item: id, field: field, chart: shown, gitlab: value))
                }
            }
            work.charts[sheet].change(id) { $0.external = reference }
            var isChanged = !taken.isEmpty
            if isChanged, work.take(taken, values, on: sheet, item: id, checklist: issue.checklist) { result.backToFront.append(id) }

            work.charts[sheet].change(id) { item in
                for field in taken { item.external?.synced[field.rawValue] = values[field] }
                // A checklist only ever arrives: a figure somebody typed
                // over it is theirs.
                let before = item.external?.synced[progressKey]?.double
                if issue.isClosed || taken.contains(.state) {
                    item.external?.synced[progressKey] = issue.isClosed ? nil : issue.checklist.map(JSONValue.number)
                } else if item.kind != .summary, let checklist = issue.checklist, before != checklist,
                          abs(item.percentComplete - (before ?? 0) * 100) < 0.001 {
                    if abs(item.percentComplete - checklist * 100) >= 0.001 { isChanged = true }
                    item.percentComplete = checklist * 100
                    item.external?.synced[progressKey] = .number(checklist)
                }
            }
            if isChanged {
                result.updated.append(id)
                work.touched.insert(sheet)
                landed.append((sheet, id, taken.union(steady)))
            }
        }

        add(fresh, coming: coming, to: &work, on: home, isGrouped: isGrouped, today: today, result: &result, landed: &landed)
        for (sheet, item, parent) in moves {
            let followed = work.follow(item, on: sheet, to: parent)
            if followed != nil {
                work.touched.insert(sheet)
                if !result.updated.contains(item) { result.updated.append(item) }
            }
            landed.append((sheet, item, [.parent, .milestone]))
            if let emptied = followed?.emptied { landed.append((sheet, emptied, [.start, .due, .assignees])) }
        }
        if isGrouped {
            for milestone in work.milestones.values.sorted(by: { $0.id < $1.id }) { work.addDueMark(milestone) }
        }

        // Not found means deleted, or hidden from this token: there's no
        // telling which, so the task stays.
        for sheet in work.charts.indices {
            for index in work.charts[sheet].items.indices {
                guard let reference = work.charts[sheet].items[index].external, reference.connection == id,
                      reference.kind == issueKind, fetched.notFound.contains(reference.id) else { continue }
                work.charts[sheet].items[index].external?.notFound = true
                result.notFound.append(work.charts[sheet].items[index].id)
            }
        }

        for sheet in work.touched { work.charts[sheet].settleAfterRefresh() }
        for (sheet, id, fields) in landed {
            guard let item = work.charts[sheet].item(withID: id) else { continue }
            work.recordGuesses(fields.filter { !isDerived($0, on: item, in: work.charts[sheet], isGrouped: isGrouped) }, for: id, on: sheet)
        }
        work.write(to: &project)
        return result
    }

    /// Adds what's new, a milestone at a time by due date with the undated
    /// last, then the issues in none; within each by start, then number. An
    /// issue's own tasks come after them all, when it's there to hold them.
    private static func add(_ issues: [Issue], coming: Set<String>, to work: inout Work, on home: Int, isGrouped: Bool, today: Date,
                            result: inout Result, landed: inout [(sheet: Int, item: UUID, fields: Set<Field>)]) {
        let chart = work.charts[home]
        let inside = Set(issues.filter { issue in
            guard isGrouped, issue.isTask, let parent = issue.parent, !parent.isEmpty else { return false }
            return coming.contains(parent) || work.find(issueKind, parent).map { work.holder(parent, on: $0.sheet) != nil } ?? false
        }.map(\.id))
        func precedes(_ a: Issue, _ b: Issue) -> Bool {
            func rank(_ issue: Issue) -> (Int, String, Int) {
                if inside.contains(issue.id) { return (2, "", 0) }
                guard isGrouped, let milestone = issue.milestone else { return (1, "", 0) }
                return (0, milestone.due ?? "9999", Int(milestone.id) ?? 0)
            }
            func starts(_ issue: Issue) -> Int {
                chart.dayIndex(issue.start) ?? chart.dayIndex(issue.due).map { chart.guessedEnd(from: $0, step: -1) } ?? .max
            }
            if rank(a) != rank(b) { return rank(a) < rank(b) }
            return (starts(a), a.number) < (starts(b), b.number)
        }
        for issue in issues.sorted(by: precedes) {
            var summary: UUID?
            var sheet = home
            if inside.contains(issue.id) {
                if let parent = work.find(issueKind, issue.parent ?? "") {
                    (sheet, summary) = (parent.sheet, parent.item)
                    work.charts[sheet].change(parent.item) { $0.kind = .summary }
                }
            } else if isGrouped, let milestone = issue.milestone {
                summary = work.summary(for: milestone.id, on: sheet)
            }
            let holidays = work.charts[sheet].holidayDays
            let earliest = work.charts[sheet].dayIndex(issue.milestone?.start)
                ?? work.charts[sheet].dayIndex(Holiday(date: today, name: "").dayString) ?? 0
            let start = (earliest..<(earliest + 365)).first { work.charts[sheet].isWeekdayWorked($0, holidays: holidays) } ?? earliest
            let row: Int
            if let summary {
                row = work.charts[sheet].openRow(below: work.charts[sheet].foot(of: summary))
            } else {
                row = work.charts[sheet].lastRow + 1
            }
            var item = work.charts[sheet].newItem(kind: .task, day: Double(start), row: row)
            item.parentID = summary
            item.external = work.reference(issueKind, issue.id, key: issue.key, url: issue.url)
            work.charts[sheet].items.append(item)
            work.charts[sheet].setSpan(of: item.id, from: start, through: work.charts[sheet].guessedEnd(from: start, step: 1))

            let values = issue.values
            let fields: Set<Field> = [.title, .start, .due, .state, .assignees]
            if work.take(fields, values, on: sheet, item: item.id, checklist: issue.checklist, isNew: true) {
                result.backToFront.append(item.id)
            }
            work.charts[sheet].change(item.id) { item in
                for (field, value) in values { item.external?.synced[field.rawValue] = value }
                if issue.isTask { item.external?.synced[typeKey] = task }
                if !issue.isClosed, let checklist = issue.checklist { item.external?.synced[progressKey] = .number(checklist) }
            }
            result.added.append(item.id)
            work.touched.insert(sheet)
            landed.append((sheet, item.id, fields.union(issue.parent == nil ? [.milestone] : [.milestone, .parent])))
        }
    }

    /// Settles one clash: takes GitLab's value, or keeps the chart's as a
    /// change to be pushed. `fetched` is what it was found in, naming a
    /// person or milestone the chart hasn't met.
    static func resolve(_ clash: Clash, takingGitLabs: Bool, in project: inout ChartProject, with fetched: Fetched = Fetched()) {
        guard let item = project.sheet(withID: clash.sheet)?.chart.item(withID: clash.item), let reference = item.external,
              let connection = project.connection(withID: reference.connection) else { return }
        var work = Work(project, connection: connection)
        work.learn(fetched)
        guard let sheet = work.sheets.firstIndex(of: clash.sheet) else { return }
        if takingGitLabs {
            if item.kind == .milestone {
                if let day = work.charts[sheet].dayIndex(clash.gitlab.string) {
                    work.charts[sheet].change(item.id) { $0.startDay = Double(day) }
                }
            } else {
                if clash.field == .parent {
                    _ = work.follow(item.id, on: sheet, to: clash.gitlab.string ?? "")
                } else {
                    _ = work.take([clash.field], [clash.field: clash.gitlab], on: sheet, item: item.id, checklist: nil)
                }
            }
        }
        work.charts[sheet].change(item.id) { $0.external?.synced[clash.field.rawValue] = clash.gitlab }
        if takingGitLabs {
            work.charts[sheet].settleAfterRefresh()
            work.recordGuesses([clash.field], for: item.id, on: sheet)
        }
        work.write(to: &project)
    }

    // MARK: Matching by name

    /// Unconnected tasks with the same name as an issue about to be added,
    /// where the name appears once on each side: offered to the person,
    /// never matched by itself.
    static func nameMatches(in project: ChartProject, connection id: UUID, with fetched: Fetched) -> [NameMatch] {
        guard let connection = project.connection(withID: id) else { return [] }
        let work = Work(project, connection: connection)
        let issues = Dictionary(grouping: fetched.issues, by: \.title)
        let tasks = Dictionary(grouping: project.sheets.flatMap { sheet in
            sheet.chart.items.filter { $0.kind == .task }.map { (sheet: sheet.id, item: $0) }
        }, by: \.item.name)
        return fetched.issues.compactMap { issue in
            guard issues[issue.title]?.count == 1, let named = tasks[issue.title], named.count == 1, named[0].item.external == nil,
                  work.find(issueKind, issue.id) == nil, !connection.isDismissed(work.reference(issueKind, issue.id)) else { return nil }
            return NameMatch(sheet: named[0].sheet, item: named[0].item.id, issue: issue)
        }
    }

    /// Connects them. The next refresh settles what differs.
    static func adopt(_ matches: [NameMatch], connection id: UUID, in project: inout ChartProject) {
        guard let connection = project.connection(withID: id) else { return }
        var work = Work(project, connection: connection)
        for match in matches {
            guard let sheet = work.sheets.firstIndex(of: match.sheet), work.find(issueKind, match.issue.id) == nil else { continue }
            var reference = work.reference(issueKind, match.issue.id, key: match.issue.key, url: match.issue.url)
            // What GitLab has nothing for is the chart's to offer, not a
            // disagreement.
            for (field, value) in match.issue.values where value == .null || value.array?.isEmpty == true {
                reference.synced[field.rawValue] = value
            }
            work.charts[sheet].change(match.item) { if $0.external == nil { $0.external = reference } }
        }
        work.write(to: &project)
    }
}

// MARK: - Connecting

nonisolated extension GitLab {
    /// The connection already listed for the same server and project.
    static func existing(like connection: Connection, in project: ChartProject) -> Connection? {
        project.connections.first { $0.kind == kind && $0.server == connection.server && $0.project == connection.project }
    }

    /// Whether anything on the chart stands for something in it.
    static func isInUse(_ connection: UUID, in project: ChartProject) -> Bool {
        project.sheets.contains { $0.chart.items.contains { $0.external?.connection == connection } }
    }

    /// The issues on the chart, by ID, with their numbers: what a refresh
    /// must ask after.
    static func issueNumbers(in project: ChartProject, connection: UUID) -> [String: String] {
        var numbers: [String: String] = [:]
        for case let reference? in project.sheets.flatMap(\.chart.items).map(\.external)
        where reference.connection == connection && reference.kind == issueKind {
            numbers[reference.id] = String(reference.key.dropFirst())
        }
        return numbers
    }

    /// Connects the project to a GitLab one: a new tab after the one in
    /// front, named after it and holding its issues, with `matches`
    /// connected where they are instead. When everything matched is on one
    /// tab, that tab is the connection's and none is made. `connection`
    /// replaces one to the same place that nothing stands for any more.
    static func connect(_ project: inout ChartProject, to connection: Connection, title: String, with fetched: Fetched,
                        matches: [NameMatch], today: Date) -> Result {
        var connection = connection
        if let old = existing(like: connection, in: project) {
            project.connections.removeAll { $0.id == old.id }
            connection.id = old.id
        }
        let tabs = Set(matches.map(\.sheet))
        if tabs.count == 1, let tab = tabs.first {
            project.activeSheetID = tab
        } else {
            project.addSheet()
            project.renameSheet(id: project.activeSheetID, to: title)
        }
        connection.options["tab"] = .string(project.activeSheetID.uuidString)
        project.connections.append(connection)
        adopt(matches, connection: connection.id, in: &project)
        return refresh(&project, connection: connection.id, with: fetched, today: today)
    }

    /// One side of a clash or change as a person would read it.
    static func text(_ value: JSONValue, of field: Field, on sheet: UUID, in project: ChartProject, with fetched: Fetched = Fetched()) -> String {
        let none = "None"
        switch field {
        case .title:
            return value.string ?? ""
        case .state:
            return value == closed ? "Closed" : "Open"
        case .start, .due:
            return value.string.flatMap(Holiday.parse)?.formatted(.dateTime.day().month().year()) ?? none
        case .parent:
            guard let id = value.string else { return none }
            for item in project.sheets.flatMap(\.chart.items) {
                if let reference = item.external, reference.kind == issueKind, reference.id == id { return "\(reference.key) \(item.name)" }
            }
            return fetched.issues.first { $0.id == id }.map { "\($0.key) \($0.title)" } ?? "Another issue"
        case .assignees, .milestone:
            // By the name GitLab has just given, or else the chart's.
            var names: [String: String] = [:]
            let chart = project.sheet(withID: sheet)?.chart
            let isPeople = field == .assignees
            if isPeople {
                for resource in chart?.resources ?? [] where resource.external?.kind == userKind {
                    names[resource.external?.id ?? ""] = resource.name
                }
            } else {
                for item in chart?.items ?? [] where item.external?.kind == milestoneKind && item.external?.part == "" {
                    names[item.external?.id ?? ""] = item.name
                }
            }
            for issue in fetched.issues {
                if isPeople {
                    for user in issue.assignees { names[user.id] = user.name }
                } else if let milestone = issue.milestone {
                    names[milestone.id] = milestone.title
                }
            }
            let ids = value.array?.compactMap(\.string) ?? value.string.map { [$0] } ?? []
            let shown = ids.map { names[$0] ?? (isPeople ? "Someone else" : "Another milestone") }.sorted()
            return shown.isEmpty ? none : shown.joined(separator: ", ")
        }
    }
}

// MARK: - What's waiting

nonisolated extension GitLab {
    /// What the chart has changed on one object since the two sides last
    /// agreed: what a push would offer to send. Values are in GitLab's
    /// terms.
    struct Change: Equatable, Sendable {
        var field: Field
        var agreed: JSONValue
        var chart: JSONValue
    }

    static func pending(in project: ChartProject, sheet sheetID: UUID, item id: UUID) -> [Change] {
        guard let chart = project.sheet(withID: sheetID)?.chart, let item = chart.item(withID: id), let reference = item.external,
              let connection = project.connection(withID: reference.connection), connection.kind == kind,
              // A second object for one issue counts as unconnected.
              !project.duplicateReferences.contains(where: { $0.sheet == sheetID && $0.owner == id }) else { return [] }
        return changes(to: item, reference, in: chart, Work(project, connection: connection))
    }

    /// `pending` for an object already known to be the one that stands for
    /// its issue.
    private static func changes(to item: GanttItem, _ reference: ExternalReference, in chart: ChartModel, _ work: Work) -> [Change] {
        let isGrouped = groupsByMilestone(work.connection)
        let fields: [Field] = reference.kind != milestoneKind ? Field.allCases : reference.part == duePart ? [.due] : [.title]
        return fields.compactMap { field in
            guard let agreed = reference.synced[field.rawValue], !isDerived(field, on: item, in: chart, isGrouped: isGrouped) else { return nil }
            let shown = chartValue(field, of: item, in: chart)
            let outcome = Settling.settle(chart: shown, other: agreed, agreed: agreed,
                                          guessed: work.guess(for: field, in: reference, shown: shown))
            return outcome == .pending ? Change(field: field, agreed: agreed, chart: shown) : nil
        }
    }

    /// How a connected object stands, for the inspector.
    static func standing(of id: UUID, on sheet: UUID, in project: ChartProject) -> String {
        var lines: [String] = []
        if project.sheet(withID: sheet)?.chart.item(withID: id)?.external?.notFound == true {
            lines.append("Not found when last refreshed. It was deleted, or your token can’t see it.")
        }
        let changes = pending(in: project, sheet: sheet, item: id)
        if !changes.isEmpty { lines.append("Changed here, not in GitLab:") }
        lines += changes.map {
            "\($0.field.label): \(text($0.agreed, of: $0.field, on: sheet, in: project)) → \(text($0.chart, of: $0.field, on: sheet, in: project))"
        }
        return lines.isEmpty ? "The same here as when last refreshed." : lines.joined(separator: "\n")
    }

    /// Whether the chart works `field` out for itself, so that it isn't
    /// compared. A summary shows no dates, progress, or people of its own;
    /// and what's in an issue goes where that goes, whatever its own
    /// milestone.
    fileprivate static func isDerived(_ field: Field, on item: GanttItem, in chart: ChartModel, isGrouped: Bool) -> Bool {
        switch field {
        case .parent: !isGrouped || !isTask(item)
        case .milestone: !isGrouped || (isTask(item) && chartValue(.parent, of: item, in: chart) != .null)
        case .start, .state, .assignees: item.kind == .summary
        case .due: item.kind == .summary || item.isEffortDriven
        case .title: false
        }
    }

    /// The GitLab connections with something on `sheet`, or whose new
    /// issues land there.
    static func connections(on sheet: UUID, in project: ChartProject) -> [Connection] {
        let used = Set((project.sheet(withID: sheet)?.chart.items ?? []).compactMap(\.external?.connection))
        return project.connections.filter {
            $0.kind == kind && (used.contains($0.id) || $0.options["tab"]?.string.flatMap(UUID.init(uuidString:)) == sheet)
        }
    }
}

// MARK: - Sending changes back

nonisolated extension GitLab {
    /// What a server can take, from its `/metadata`. Unknown is taken to
    /// mean it can, since a push checks what came back.
    struct Limits: Equatable, Sendable {
        /// Through REST, from 19.1.
        var setsStart = true
        /// Premium and Ultimate.
        var severalAssignees = true

        init(setsStart: Bool = true, severalAssignees: Bool = true) {
            self.setsStart = setsStart
            self.severalAssignees = severalAssignees
        }

        init(version: String, isEnterprise: Bool, plan: String) {
            let parts = version.split(separator: ".").map { Int($0) ?? 0 }
            if parts.count >= 2 { setsStart = (parts[0], parts[1]) >= (19, 1) }
            severalAssignees = isEnterprise && plan != "free"
        }
    }

    /// One change that could be sent, as the review lists it. Values are in
    /// GitLab's terms.
    struct Offer: Equatable, Identifiable, Sendable {
        var sheet: UUID
        var item: UUID
        var reference: ExternalReference
        var field: Field
        var agreed: JSONValue
        var chart: JSONValue
        /// What's sent: the chart's, or as much of it as GitLab can hold.
        var value: JSONValue
        /// Not for reopening an issue, which is as often a correction to
        /// the plan.
        var isTicked = true

        var id: String { "\(item)/\(field.rawValue)" }
        var isMilestone: Bool { reference.kind == GitLab.milestoneKind }
        /// As the review names it.
        var label: String {
            field == .state ? (value == GitLab.closed ? "Close " : "Reopen ") + reference.key : field.label
        }
    }

    /// A task that stands for nothing, and could be made an issue: inside
    /// one of the connection's milestones, or on the tab its new issues
    /// land on.
    struct Draft: Equatable, Identifiable, Sendable {
        var sheet: UUID
        var item: UUID
        var name: String
        /// What the chart has for each field, in GitLab's terms.
        var chart: [Field: JSONValue]
        /// As much of it as GitLab can hold.
        var sent: [Field: JSONValue]
        /// Its description.
        var notes: String

        var id: UUID { item }

        /// Of the request that makes it.
        var body: [String: JSONValue] {
            var body: [String: JSONValue] = [:]
            for (field, value) in sent where value != .null && value.array?.isEmpty != true { GitLab.put(value, for: field, in: &body) }
            // What puts it in its issue is a request of its own.
            if sent[.parent]?.string != nil { body["issue_type"] = GitLab.task }
            if !notes.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
                // GitLab carries out a line such as "/close" or "/assign
                // @somebody", with the rights of whoever's token it is, and
                // a chart's notes can be anybody's. Escaped, it reads the
                // same.
                body["description"] = .string(notes.replacingOccurrences(of: "(?m)^([ \\t]*)/(?=[A-Za-z])", with: "$1\\\\/",
                                                                         options: .regularExpression))
            }
            return body
        }
    }

    struct Review: Sendable {
        /// Those about one thing together.
        var offers: [Offer] = []
        /// Never ticked to begin with.
        var drafts: [Draft] = []
        /// What can't be sent, and why.
        var notes: [String] = []

        var isEmpty: Bool { offers.isEmpty && drafts.isEmpty && notes.isEmpty }
        /// One entry for each issue or milestone.
        var groups: [[Offer]] { GitLab.grouped(offers) }
    }

    static func grouped(_ offers: [Offer]) -> [[Offer]] {
        offers.reduce(into: []) { groups, offer in
            if let last = groups.last?.first, last.reference.matches(offer.reference) {
                groups[groups.count - 1].append(offer)
            } else {
                groups.append([offer])
            }
        }
    }

    /// The people on a task that stand for somebody in GitLab, in the order
    /// they're allocated.
    private static func people(on item: GanttItem, in chart: ChartModel, _ connection: UUID) -> [Resource] {
        item.resourceIDs.compactMap(chart.resource(withID:)).filter {
            $0.external?.connection == connection && $0.external?.kind == userKind
        }
    }

    fileprivate static func put(_ value: JSONValue, for field: Field, in body: inout [String: JSONValue]) {
        func number(_ id: String) -> JSONValue { .integer(Int64(id) ?? 0) }
        switch field {
        case .title: body["title"] = value
        case .start: body["start_date"] = value
        case .due: body["due_date"] = value
        case .state: body["state_event"] = .string(value == closed ? "close" : "reopen")
        case .assignees: body["assignee_ids"] = .array((value.array ?? []).compactMap(\.string).map(number))
        case .milestone: body["milestone_id"] = number(value.string ?? "") // 0 is none
        case .parent: break // GraphQL's to change
        }
    }

    private static func drafts(in project: ChartProject, for connection: Connection, limits: Limits) -> [Draft] {
        let home = connection.options["tab"]?.string.flatMap(UUID.init(uuidString:))
        let isGrouped = groupsByMilestone(connection)
        var drafts: [Draft] = []
        for sheet in project.sheets {
            let items = sheet.chart.items.filter {
                $0.kind == .task && $0.external == nil && !$0.name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
            }
            for var item in items.enumerated().sorted(by: { ($0.element.row, $0.offset) < ($1.element.row, $1.offset) }).map(\.element) {
                // As it would read if it stood for something there.
                item.external = ExternalReference(connection: connection.id, kind: issueKind, id: "")
                // Inside an issue it's one of that one's tasks.
                let isInside = isGrouped && chartValue(.parent, of: item, in: sheet.chart) != .null
                if isInside { item.external?.synced[typeKey] = task }
                guard sheet.id == home || isInside || chartValue(.milestone, of: item, in: sheet.chart) != .null else { continue }
                var draft = Draft(sheet: sheet.id, item: item.id, name: item.name.trimmingCharacters(in: .whitespacesAndNewlines),
                                  chart: [:], sent: [:], notes: item.notes)
                for field in Field.allCases where field != .state && !isDerived(field, on: item, in: sheet.chart, isGrouped: isGrouped) {
                    let value = chartValue(field, of: item, in: sheet.chart)
                    draft.chart[field] = value
                    if field == .start, !limits.setsStart { continue }
                    draft.sent[field] = field == .assignees && !limits.severalAssignees
                        ? GitLab.list(people(on: item, in: sheet.chart, connection.id).prefix(1).compactMap(\.external?.id)) : value
                }
                draft.sent[.title] = .string(draft.name)
                drafts.append(draft)
            }
        }
        return drafts
    }

    /// Where GitLab has something the chart has elsewhere, shown as an
    /// outline behind it while clashes are settled or changes reviewed.
    /// Never saved, copied, or printed.
    struct Outline: Equatable, Identifiable, Sendable {
        var sheet: UUID
        var item: UUID
        var start: Double
        /// The midnight after its last day; a milestone's own day.
        var finish: Double
        /// Waiting to be sent: GitLab's dates are to become the chart's.
        var isGoing = false

        var id: UUID { item }

        /// Where it's drawn: its item's own shape at those dates, a little
        /// larger, so that it shows behind a bar covering it.
        func rect(for item: GanttItem, metrics: ChartMetrics) -> CGRect {
            var there = item
            there.startDay = start
            if item.kind != .milestone { there.durationDays = finish - start }
            let clear: CGFloat = 4
            // A bar's ends are its dates.
            return metrics.rect(for: there).insetBy(dx: item.kind == .milestone ? -clear : 0, dy: -clear)
        }
    }

    /// One for each thing whose dates are among these, where GitLab's
    /// differ from the chart's.
    static func outlines(of clashes: [Clash], in project: ChartProject) -> [Outline] {
        outlines(clashes.map { ($0.sheet, $0.item, $0.field, $0.gitlab) }, isGoing: false, in: project)
    }

    static func outlines(of offers: [Offer], in project: ChartProject) -> [Outline] {
        outlines(offers.map { ($0.sheet, $0.item, $0.field, $0.agreed) }, isGoing: true, in: project)
    }

    private static func outlines(_ changes: [(sheet: UUID, item: UUID, field: Field, theirs: JSONValue)], isGoing: Bool,
                                 in project: ChartProject) -> [Outline] {
        var order: [(sheet: UUID, item: UUID)] = []
        var dates: [UUID: [Field: JSONValue]] = [:]
        for change in changes where change.field == .start || change.field == .due {
            if dates[change.item] == nil { order.append((change.sheet, change.item)) }
            dates[change.item, default: [:]][change.field] = change.theirs
        }
        return order.compactMap { place in
            guard let chart = project.sheet(withID: place.sheet)?.chart, let item = chart.item(withID: place.item),
                  let synced = item.external?.synced else { return nil }
            // A date that isn't among them is the one last agreed.
            func day(_ field: Field) -> Double? {
                (dates[place.item]?[field] ?? synced[field.rawValue])?.string.flatMap { chart.dayIndex($0) }.map(Double.init)
            }
            var outline = Outline(sheet: place.sheet, item: place.item, start: 0, finish: 0, isGoing: isGoing)
            let start = day(.start), due = day(.due), first = item.startDay.rounded(.down)
            if item.kind == .milestone {
                guard let on = due ?? start, on != first else { return nil }
                outline.start = on
                outline.finish = on
                return outline
            }
            // One GitLab has none of is left to the bar's own length.
            let length = max(1, item.durationDays.rounded(.up))
            switch (start, due) {
            case (nil, nil): return nil // nowhere to show it
            case (let start?, nil): (outline.start, outline.finish) = (start, start + length)
            case (nil, let due?): (outline.start, outline.finish) = (due + 1 - length, due + 1)
            // Back to front, it's still somewhere.
            case (let start?, let due?): (outline.start, outline.finish) = (min(start, due), max(start, due) + 1)
            }
            return outline.start == first && outline.finish == Double(lastDay(of: item) + 1) ? nil : outline
        }
    }

    /// "4 Jan 2027 to 8 Jan 2027, Ana Reyes": what an issue would be made
    /// with.
    static func text(of draft: Draft, in project: ChartProject) -> String {
        var dates: [String] = []
        for field in [Field.start, .due] {
            guard let value = draft.sent[field] else { continue }
            let text = text(value, of: field, on: draft.sheet, in: project)
            if !dates.contains(text) { dates.append(text) }
        }
        var parts = dates.isEmpty ? [] : [dates.joined(separator: " to ")]
        for field in [Field.assignees, .milestone, .parent] {
            guard let value = draft.sent[field], value != .null, value.array?.isEmpty != true else { continue }
            parts.append((field == .parent ? "in " : "") + text(value, of: field, on: draft.sheet, in: project))
        }
        return parts.joined(separator: ", ")
    }

    /// Records that `issue` was made from a task, which stands for it from
    /// now on. Done to every state in the undo history, like
    /// `recordPushed`.
    static func recordCreated(_ draft: Draft, as issue: Issue, connection id: UUID, in project: inout ChartProject) {
        guard let connection = project.connection(withID: id) else { return }
        let work = Work(project, connection: connection)
        // A state from before it was connected, or that has it already.
        guard work.find(issueKind, issue.id) == nil,
              let sheet = project.sheets.first(where: { $0.chart.item(withID: draft.item) != nil }) else { return }
        var chart = sheet.chart
        chart.change(draft.item) { item in
            guard item.external == nil else { return }
            var reference = work.reference(issueKind, issue.id, key: issue.key, url: issue.url)
            for (field, value) in issue.values { reference.synced[field.rawValue] = value }
            if issue.isTask {
                reference.synced[typeKey] = task
                if issue.parent == nil { reference.synced[Field.parent.rawValue] = .null } // a new one is in nothing
            }
            // What GitLab can't hold isn't a change to offer.
            for (field, value) in draft.chart where field != .title && draft.sent[field] != value { reference.guessed[field.rawValue] = value }
            item.external = reference
        }
        project.setChart(chart, forSheet: sheet.id)
    }

    /// Whether something on the chart stands for an issue, or it was turned
    /// away.
    static func isKnown(_ issue: Issue, connection id: UUID, in project: ChartProject) -> Bool {
        guard let connection = project.connection(withID: id) else { return false }
        let work = Work(project, connection: connection)
        return work.find(issueKind, issue.id) != nil || connection.isDismissed(work.reference(issueKind, issue.id))
    }

    static func review(of project: ChartProject, connection id: UUID, limits: Limits = Limits()) -> Review {
        var review = Review()
        guard let connection = project.connection(withID: id), connection.kind == kind else { return review }
        let work = Work(project, connection: connection)
        review.drafts = drafts(in: project, for: connection, limits: limits)
        let twice = Set(project.duplicateReferences.map(\.owner))
        var starts = 0, missing = 0
        var unsent: [String] = [], groups: [String] = []
        for sheet in project.sheets {
            let chart = sheet.chart
            let items = chart.items.filter { $0.external?.connection == id && !twice.contains($0.id) }
            for item in items.enumerated().sorted(by: { ($0.element.row, $0.offset) < ($1.element.row, $1.offset) }).map(\.element) {
                guard let reference = item.external else { continue }
                let list = changes(to: item, reference, in: chart, work)
                guard !list.isEmpty else { continue }
                if reference.notFound {
                    missing += 1
                    continue
                }
                if reference.kind == milestoneKind, URLComponents(string: reference.url)?.path.hasPrefix("/groups/") == true {
                    groups.append(item.name)
                    continue
                }
                for change in list {
                    var offer = Offer(sheet: sheet.id, item: item.id, reference: reference, field: change.field, agreed: change.agreed,
                                      chart: change.chart, value: change.chart)
                    if change.field == .start, !limits.setsStart {
                        starts += 1
                        continue
                    }
                    if change.field == .assignees, !limits.severalAssignees, (change.chart.array?.count ?? 0) > 1 {
                        // The first of them, in the order they're allocated.
                        let people = people(on: item, in: chart, id)
                        unsent.append("\(people.dropFirst().map(\.name).joined(separator: ", ")) (\(item.name))")
                        offer.value = GitLab.list(people.prefix(1).compactMap(\.external?.id))
                        if offer.value == offer.agreed { continue }
                    }
                    offer.isTicked = !(change.field == .state && change.chart == opened)
                    review.offers.append(offer)
                }
            }
        }
        // Said only beside something to do, since it's no change to send.
        if groupsByMilestone(connection), !review.isEmpty {
            let inside = project.sheets.map { sheet in
                sheet.chart.items.filter {
                    $0.external?.connection == id && $0.external?.kind == issueKind && !isTask($0) && chartValue(.parent, of: $0, in: sheet.chart) != .null
                }.count
            }.reduce(0, +)
            if inside > 0 {
                review.notes.append("GitLab puts only its tasks inside an issue, so \(inside == 1 ? "the issue" : "each of \(inside) issues") inside another stays so on the chart alone.")
            }
        }
        if starts > 0 {
            review.notes.append("This GitLab is too old to be sent start dates, so \(starts == 1 ? "1 changed start" : "those of \(starts) tasks") stays on the chart.")
        }
        if !unsent.isEmpty {
            review.notes.append("This GitLab takes one assignee for each issue. Not sent: \(unsent.joined(separator: "; ")).")
        }
        if !groups.isEmpty {
            review.notes.append("Milestones that belong to a group can’t be changed from one of its projects: \(groups.joined(separator: ", ")).")
        }
        if missing > 0 {
            review.notes.append(missing == 1 ? "1 changed object was not found when last refreshed, so it’s left out."
                                             : "\(missing) changed objects were not found when last refreshed, so they’re left out.")
        }
        return review
    }

    /// An issue or milestone as the server has it, to compare with what's
    /// agreed.
    struct Held: Sendable {
        var id: String
        var values: [Field: JSONValue]
        /// When it's an issue.
        var issue: Issue?

        init(_ issue: Issue) {
            id = issue.id
            values = issue.values
            self.issue = issue
        }

        init(_ milestone: Milestone) {
            id = milestone.id
            values = [.title: .string(milestone.title), .due: milestone.due.map(JSONValue.string) ?? .null]
        }

        /// What a server answers when asked for `reference`.
        init?(json: JSONValue, for reference: ExternalReference) {
            if reference.kind == issueKind, let issue = Issue(json: json) {
                self.init(issue)
            } else if reference.kind == milestoneKind, let milestone = Milestone(json: json) {
                self.init(milestone)
            } else {
                return nil
            }
        }
    }

    /// Where to ask for what a reference stands for: `issues/42`. Nil if
    /// its number isn't one, which is the file's word.
    static func path(of reference: ExternalReference) -> String? {
        let isIssue = reference.kind == issueKind
        let number = isIssue ? String(reference.key.dropFirst()) : reference.id
        guard isIssue || reference.kind == milestoneKind, !number.isEmpty, number.allSatisfy({ $0.isASCII && $0.isNumber }) else { return nil }
        return (isIssue ? "issues/" : "milestones/") + number
    }

    /// What to do about some offers, all for one thing, now that it's been
    /// read again.
    struct Step: Sendable {
        var sending: [Offer] = []
        /// GitLab has the same value by now.
        var already: [Offer] = []
        /// Or another.
        var clashes: [Clash] = []
        /// Of the one request that sends them.
        var body: [String: JSONValue] = [:]
    }

    static func step(_ offers: [Offer], now: [Field: JSONValue]) -> Step {
        var step = Step()
        for offer in offers {
            let current = now[offer.field] ?? .null
            if current == offer.value {
                step.already.append(offer)
                continue
            }
            guard current == offer.agreed else {
                step.clashes.append(Clash(sheet: offer.sheet, item: offer.item, field: offer.field, chart: offer.chart, gitlab: current))
                continue
            }
            step.sending.append(offer)
            put(offer.value, for: offer.field, in: &step.body)
        }
        return step
    }

    /// Records that GitLab holds `value` for what was offered. Done to
    /// every state in the undo history (`HistoryAmendments`), or undoing
    /// past a push would read as news from GitLab.
    static func recordPushed(_ offer: Offer, as value: JSONValue, checklist: Double?, in project: inout ChartProject) {
        for sheet in project.sheets {
            var chart = sheet.chart
            for index in chart.items.indices {
                guard var reference = chart.items[index].external, reference.matches(offer.reference) else { continue }
                reference.synced[offer.field.rawValue] = value
                // What was drawn for want of a value isn't a guess once
                // there is one; what GitLab can't hold all of is
                // remembered, or it would be offered for ever.
                reference.guessed[offer.field.rawValue] = value == offer.chart ? nil : offer.chart
                // A reopened issue's figure is the person's, so its
                // checklist isn't followed.
                if offer.field == .state { reference.synced[progressKey] = value == opened ? checklist.map(JSONValue.number) : nil }
                chart.items[index].external = reference
            }
            if chart != sheet.chart { project.setChart(chart, forSheet: sheet.id) }
        }
    }
}

nonisolated extension GitLab.Field {
    /// As the clash list names it.
    var label: String {
        switch self {
        case .parent: "Parent"
        case .title: "Name"
        case .start: "Start"
        case .due: "Due date"
        case .state: "State"
        case .assignees: "Assignees"
        case .milestone: "Milestone"
        }
    }
}
