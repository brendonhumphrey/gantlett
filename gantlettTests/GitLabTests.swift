import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// External IDs, settling, and what a GitLab project's issues become: the port's own tests of
/// `model/External` and `model/GitLab`, on the same JSON (`samples/gitlab/issues.json`).
@MainActor
struct GitLabTests {
    private static let today = TestSupport.day(2027, 1, 1)

    private static func issues() throws -> [JSONValue] {
        let url = TestSupport.repositoryRoot.appendingPathComponent("samples/gitlab/issues.json")
        return try JSONDecoder().decode([JSONValue].self, from: Data(contentsOf: url))
    }

    /// An empty chart connected to the project those issues are from.
    private static func project() -> ChartProject {
        var project = ChartProject(chart: ChartModel(projectStart: TestSupport.day(2026, 12, 28)))
        var connection = Connection(kind: GitLab.kind)
        connection.name = "planner on gitlab.example.com"
        connection.server = "https://gitlab.example.com"
        connection.project = "7"
        project.connections = [connection]
        return project
    }

    /// A project, what GitLab has, and refreshing one from the other.
    private struct Fixture {
        var project = GitLabTests.project()
        var issues: [JSONValue]
        init() throws { issues = try GitLabTests.issues() }

        var chart: ChartModel { project.activeChart }
        var connection: UUID { project.connections[0].id }

        mutating func refresh() -> GitLab.Result {
            GitLab.refresh(&project, connection: connection, with: GitLab.Fetched(json: issues), today: GitLabTests.today)
        }
        mutating func set(_ title: String, _ key: String, _ value: JSONValue) {
            let index = issues.firstIndex { $0.object?["title"]?.string == title }!
            var issue = issues[index].object!
            issue[key] = value
            issues[index] = .object(issue)
        }
        mutating func edit(_ name: String, _ change: (inout GanttItem) -> Void) {
            var item = chart.named(name)
            change(&item)
            project.activeChart.update(item)
        }
        func span(_ name: String) -> [String] {
            let item = chart.named(name)
            return [GitLab.Field.start, .due].map { GitLab.chartValue($0, of: item, in: chart).string ?? "" }
        }
    }

    // MARK: External IDs

    @Test func settlingFollowsTheTable() {
        let a = JSONValue.string("2027-01-14"), b = JSONValue.string("2027-01-21"), c = JSONValue.string("2027-01-28")
        #expect(Settling.settle(chart: a, other: a, agreed: a) == .unchanged)
        #expect(Settling.settle(chart: a, other: b, agreed: a) == .take)
        #expect(Settling.settle(chart: b, other: a, agreed: a) == .pending)
        #expect(Settling.settle(chart: b, other: b, agreed: a) == .agree)
        #expect(Settling.settle(chart: b, other: c, agreed: a) == .clash)
        // Never agreed: the same is agreement, and anything else has to be asked about.
        #expect(Settling.settle(chart: a, other: a, agreed: nil) == .agree)
        #expect(Settling.settle(chart: a, other: b, agreed: nil) == .clash)
        // A guess drawn for a missing date isn't a change until somebody moves it.
        #expect(Settling.settle(chart: a, other: .null, agreed: .null, guessed: a) == .unchanged)
        #expect(Settling.settle(chart: a, other: b, agreed: .null, guessed: a) == .take)
        #expect(Settling.settle(chart: b, other: .null, agreed: .null, guessed: a) == .pending)
        #expect(Settling.settle(chart: b, other: c, agreed: .null, guessed: a) == .clash)
    }

    /// A window knows its own save by the file reading back the same, so a connected chart has to.
    @Test func aConnectedChartReadsBackTheSame() throws {
        var fixture = try Fixture()
        _ = fixture.refresh()
        fixture.project.connections[0].lastRefreshed = Self.today
        fixture.project.connections[0].dismissed = ["issue/1"]
        fixture.edit("Someday") { $0.external?.notFound = true }
        let data = try ChartFileFormat.encode(fixture.project)
        #expect(try ChartFileFormat.decode(data) == fixture.project)

        // Disconnected, it's gone from the file too, and only what's set is written.
        fixture.edit("Someday") { $0.disconnect() }
        let root = try #require(try JSONSerialization.jsonObject(with: ChartFileFormat.encode(fixture.project)) as? [String: Any])
        let chart = (root["sheets"] as? [[String: Any]])?.first?["chart"] as? [String: Any]
        let items = try #require(chart?["items"] as? [[String: Any]])
        #expect(items.first { $0["name"] as? String == "Someday" }?["external"] == nil)
        let reference = items.first { $0["name"] as? String == "Shipped" }?["external"] as? [String: Any]
        #expect(reference?["id"] as? String == "4202" && reference?["part"] == nil && reference?["notFound"] == nil)
        #expect((root["connections"] as? [[String: Any]])?.first?["projectPath"] == nil)
    }

    /// One this build can't make sense of is left alone.
    @Test func anUnreadableReferenceIsKept() throws {
        let json = #"{"id":"AAAAAAAA-0000-4000-8000-000000000001","kind":"task","name":"T","row":0,"startDay":0,"durationDays":1,"external":"something else"}"#
        let item = try JSONDecoder().decode(GanttItem.self, from: Data(json.utf8))
        #expect(item.external == nil)
        let written = try JSONSerialization.jsonObject(with: JSONEncoder().encode(item)) as? [String: Any]
        #expect(written?["external"] as? String == "something else")
    }

    /// One thing elsewhere, one object here; a resource is one to a chart, so a duplicated tab's
    /// keep theirs.
    @Test func copiesStandForNothingElsewhere() throws {
        var fixture = try Fixture()
        _ = fixture.refresh()
        fixture.project.duplicateSheet(id: fixture.project.activeSheetID)
        #expect(fixture.chart.items.allSatisfy { $0.external == nil })
        #expect(fixture.chart.resources.allSatisfy { $0.external != nil })
        #expect(fixture.project.sheets[0].chart.items.allSatisfy { $0.external != nil })
        #expect(fixture.project.duplicateReferences.isEmpty)

        // A file that breaks the rule: the later one counts as unconnected.
        let shipped = fixture.project.sheets[0].chart.named("Shipped")
        fixture.edit("Shipped") { $0.external = shipped.external }
        let broken = fixture.project.duplicateReferences
        #expect(broken.count == 1)
        #expect(broken.first?.sheet == fixture.project.activeSheetID && broken.first?.owner == fixture.chart.named("Shipped").id)
    }

    // MARK: GitLab

    @Test func issuesBecomeAPlan() throws {
        var fixture = try Fixture()
        let result = fixture.refresh()
        let chart = fixture.chart
        #expect(result.added.count == 7 && result.clashes.isEmpty)

        // By milestone, the undated last, then what's in none; by start within each.
        let byRow = chart.items.sorted { $0.row < $1.row }
        #expect(byRow.map(\.name) == ["Beta", "Design the importer", "Shipped", "Due only", "Start only", "Back to front",
                                      "Beta due", "Later", "Someday", "No dates at all"])
        #expect(byRow.map(\.row) == Array(0..<10))

        // GitLab's due date is the last day of work.
        #expect(fixture.span("Design the importer") == ["2027-01-04", "2027-01-08"])
        #expect(fixture.span("Shipped") == ["2027-01-05", "2027-01-05"])
        #expect(fixture.span("Due only") == ["2027-01-11", "2027-01-15"])
        #expect(fixture.span("Start only") == ["2027-01-14", "2027-01-20"])
        #expect(fixture.span("Back to front") == ["2027-01-13", "2027-01-13"])
        #expect(result.backToFront == [chart.named("Back to front").id])
        // No dates and no milestone start: from today, a Friday.
        #expect(fixture.span("No dates at all") == ["2027-01-01", "2027-01-07"])
        #expect(fixture.span("Beta due")[0] == "2027-01-29")

        #expect(chart.named("Shipped").percentComplete == 100)
        #expect(chart.named("Due only").percentComplete == 25)
        #expect(chart.resources.map(\.name) == ["Ana Reyes", "Ben Okafor"])
        #expect(chart.named("Shipped").resourceIDs.count == 2)
        #expect(chart.named("Design the importer").external?.key == "#1")

        // Again: nothing new, and the project is exactly as it was.
        let before = fixture.project
        let again = GitLab.refresh(&fixture.project, connection: fixture.connection, with: GitLab.Fetched(json: fixture.issues),
                                   today: TestSupport.day(2027, 1, 10))
        #expect(again.added.isEmpty && again.updated.isEmpty && again.clashes.isEmpty)
        #expect(fixture.project == before)
        // Nor after a trip through a file.
        fixture.project = try ChartFileFormat.decode(ChartFileFormat.encode(before))
        let third = fixture.refresh()
        #expect(third.added.isEmpty && third.updated.isEmpty && third.clashes.isEmpty)
    }

    @Test func changesSettleWithTheChart() throws {
        var fixture = try Fixture()
        _ = fixture.refresh()

        // GitLab moved the due date while the chart renamed it: both stand, and neither clashes.
        fixture.edit("Design the importer") { $0.name = "Design the reader" }
        fixture.set("Design the importer", "due_date", .string("2027-01-12"))
        var result = fixture.refresh()
        #expect(result.clashes.isEmpty && result.updated.count == 1)
        #expect(fixture.span("Design the reader") == ["2027-01-04", "2027-01-12"])

        // Both renamed it: the chart's stays until somebody chooses.
        fixture.set("Design the importer", "title", .string("Design the CSV importer"))
        result = fixture.refresh()
        #expect(result.clashes.map(\.field) == [.title])
        #expect(fixture.refresh().clashes.count == 1) // and it's found again
        let clash = try #require(result.clashes.first)
        var mine = fixture
        GitLab.resolve(clash, takingGitLabs: false, in: &mine.project)
        #expect(mine.refresh().clashes.isEmpty)
        #expect(mine.chart.item(withID: clash.item)?.name == "Design the reader")
        GitLab.resolve(clash, takingGitLabs: true, in: &fixture.project)
        #expect(fixture.chart.named("Design the CSV importer").external?.key == "#1")
        #expect(fixture.refresh().clashes.isEmpty)

        // A guess isn't a change: a start that arrives replaces it, and the due date stands.
        fixture.set("Due only", "start_date", .string("2027-01-06"))
        fixture.set("Start only", "state", .string("closed"))
        result = fixture.refresh()
        #expect(result.clashes.isEmpty)
        #expect(fixture.span("Due only") == ["2027-01-06", "2027-01-15"])
        #expect(fixture.chart.named("Start only").percentComplete == 100)
        fixture.set("Start only", "state", .string("opened"))
        _ = fixture.refresh()
        #expect(fixture.chart.named("Start only").percentComplete == 0)

        // A checklist is followed until somebody types a figure over it.
        let half = JSONValue.object(["count": .integer(4), "completed_count": .integer(2)])
        let all = JSONValue.object(["count": .integer(4), "completed_count": .integer(4)])
        fixture.set("Due only", "task_completion_status", half)
        _ = fixture.refresh()
        #expect(fixture.chart.named("Due only").percentComplete == 50)
        fixture.set("Due only", "task_completion_status", all)
        _ = fixture.refresh()
        #expect(fixture.chart.named("Due only").percentComplete == 100)
        #expect(GitLab.chartValue(.state, of: fixture.chart.named("Due only"), in: fixture.chart) == .string("opened"))
        fixture.edit("Due only") { $0.percentComplete = 70 }
        fixture.set("Due only", "task_completion_status", half)
        _ = fixture.refresh()
        #expect(fixture.chart.named("Due only").percentComplete == 70)

        // Somebody who isn't in GitLab stays on the task when its assignees change.
        let carol = fixture.project.activeChart.addResource(name: "Carol")
        fixture.edit("Shipped") { $0.resourceIDs.append(carol) }
        fixture.set("Shipped", "assignees", .array([]))
        #expect(fixture.refresh().clashes.isEmpty)
        #expect(fixture.chart.named("Shipped").resourceIDs == [carol])
        #expect(fixture.span("Shipped")[0] == "2027-01-05")

        // An issue that can't be found stays, marked.
        result = GitLab.refresh(&fixture.project, connection: fixture.connection, with: GitLab.Fetched(notFound: ["4207"]), today: Self.today)
        #expect(result.notFound == [fixture.chart.named("No dates at all").id])
        #expect(fixture.chart.named("No dates at all").external?.notFound == true)
        _ = fixture.refresh()
        #expect(fixture.chart.named("No dates at all").external?.notFound == false)
    }

    @Test func milestonesHoldTheirIssues() throws {
        var fixture = try Fixture()
        let beta = try #require(fixture.issues[2].object?["milestone"]), later = try #require(fixture.issues[1].object?["milestone"])
        _ = fixture.refresh()

        // Into Beta: at its foot, above its diamond, and nobody's row shared.
        fixture.set("Someday", "milestone", beta)
        var result = fixture.refresh()
        #expect(result.updated == [fixture.chart.named("Someday").id])
        #expect(fixture.chart.named("Someday").parentID == fixture.chart.named("Beta").id)
        #expect(fixture.chart.named("Beta due").row == fixture.chart.named("Someday").row + 1)
        #expect(Set(fixture.chart.items.map(\.row)).count == fixture.chart.items.count)

        // A person's own group inside a milestone is still that milestone.
        var group = fixture.chart.newItem(kind: .summary, day: 0, row: 20)
        group.name = "Mine"
        group.parentID = fixture.chart.named("Beta").id
        fixture.project.activeChart.items.append(group)
        fixture.edit("Due only") { $0.parentID = group.id }
        #expect(GitLab.chartValue(.milestone, of: fixture.chart.named("Due only"), in: fixture.chart) == .string("71"))
        result = fixture.refresh()
        #expect(result.updated.isEmpty && result.clashes.isEmpty)

        // Dragged out here, while GitLab moved it elsewhere: that's a clash.
        fixture.edit("Someday") { $0.parentID = nil }
        fixture.set("Someday", "milestone", later)
        result = fixture.refresh()
        let clash = try #require(result.clashes.first)
        #expect(result.clashes.count == 1 && clash.field == .milestone)
        GitLab.resolve(clash, takingGitLabs: true, in: &fixture.project)
        #expect(fixture.chart.named("Someday").parentID == fixture.chart.named("Later").id)
        #expect(fixture.refresh().clashes.isEmpty)

        // Grouped by nothing, no summaries are made and moving a task means nothing.
        var flat = try Fixture()
        flat.project.connections[0].options["groupBy"] = .string("nothing")
        _ = flat.refresh()
        #expect(flat.chart.items.count == 7)
    }

    /// A task deleted from the chart isn't brought back; deleting its whole tab turns nothing away.
    @Test func whatWasDeletedIsRemembered() throws {
        var fixture = try Fixture()
        _ = fixture.refresh()
        let refreshed = fixture.project
        fixture.project.activeChart.items.removeAll { $0.name == "Shipped" }
        fixture.project = fixture.project.settlingChangedSheets(since: refreshed)
        #expect(fixture.project.connections[0].dismissed == ["issue/4202"])
        #expect(fixture.refresh().added.isEmpty)

        // Back again, and it's forgotten.
        let deleted = fixture.project
        fixture.project.activeChart.items.append(refreshed.activeChart.named("Shipped"))
        fixture.project = fixture.project.settlingChangedSheets(since: deleted)
        #expect(fixture.project.connections[0].dismissed.isEmpty)
        #expect(fixture.project.connections[0].options["dismissed"] == nil)

        var tabs = refreshed
        let connected = tabs.activeSheetID
        tabs.addSheet()
        tabs.removeSheet(id: connected)
        #expect(tabs.settlingChangedSheets(since: refreshed).connections[0].dismissed.isEmpty)
    }

    @Test func namesMatchOnlyWhenItsPlain() throws {
        var fixture = try Fixture()
        for name in ["Design the importer", "Someday", "Someday"] {
            fixture.project.activeChart.items.append(GanttItem(kind: .task, name: name, row: fixture.chart.items.count, startDay: 7, durationDays: 5))
        }
        let fetched = GitLab.Fetched(json: fixture.issues)
        let matches = GitLab.nameMatches(in: fixture.project, connection: fixture.connection, with: fetched)
        #expect(matches.map(\.issue.id) == ["4201"])
        let task = try #require(matches.first?.item)
        GitLab.adopt(matches, connection: fixture.connection, in: &fixture.project)
        let result = fixture.refresh()
        #expect(result.added.count == 6 && !result.added.contains(task))
        #expect(fixture.chart.item(withID: task)?.external?.key == "#1")
    }

    /// A due date nobody works on is drawn where the work ends, and isn't offered back.
    @Test func weekendDatesArentChanges() throws {
        var fixture = try Fixture()
        fixture.set("Design the importer", "due_date", .string("2027-01-10")) // a Sunday
        _ = fixture.refresh()
        #expect(fixture.span("Design the importer") == ["2027-01-04", "2027-01-08"])
        let reference = try #require(fixture.chart.named("Design the importer").external)
        #expect(reference.synced["due"] == .string("2027-01-10"))
        #expect(reference.guessed["due"] == .string("2027-01-08"))
        let before = fixture.project
        _ = fixture.refresh()
        #expect(fixture.project == before)
    }

    /// Days are counted on the calendar: a plan running past a clock change keeps its dates.
    @Test func datesHoldAcrossAClockChange() throws {
        var fixture = try Fixture()
        fixture.set("Design the importer", "start_date", .string("2027-07-05"))
        fixture.set("Design the importer", "due_date", .string("2027-11-12"))
        _ = fixture.refresh()
        #expect(fixture.span("Design the importer") == ["2027-07-05", "2027-11-12"])
        let before = fixture.project
        _ = fixture.refresh()
        #expect(fixture.project == before)
    }

    // MARK: Connecting

    @Test func connectsOnATabOfItsOwn() throws {
        let fetched = GitLab.Fetched(json: try Self.issues())
        var empty = Self.project()
        let connection = empty.connections.removeFirst()
        var project = empty
        var result = GitLab.connect(&project, to: connection, title: "Planner", with: fetched, matches: [], today: Self.today)
        #expect(result.added.count == 7)
        #expect(project.sheets.count == 2 && project.sheets[0].chart.items.isEmpty)
        #expect(project.sheets[project.activeIndex].name == "Planner")
        #expect(GitLab.issueNumbers(in: project, connection: connection.id)["4201"] == "1")
        #expect(GitLab.isInUse(connection.id, in: project))

        // Its tab deleted, connecting to the same place again starts afresh, not twice over.
        project.removeSheet(id: project.activeSheetID)
        #expect(!GitLab.isInUse(connection.id, in: project))
        var second = connection
        second.id = UUID()
        result = GitLab.connect(&project, to: second, title: "Planner", with: fetched, matches: [], today: Self.today)
        #expect(result.added.count == 7)
        #expect(project.connections.count == 1)

        // Everything matched is on one tab: that's its tab, and no other is made.
        var drawn = empty
        let task = GanttItem(kind: .task, name: "Design the importer", row: 0, startDay: 7, durationDays: 5)
        drawn.activeChart.items = [task]
        var trial = drawn
        trial.connections = [connection]
        let matches = GitLab.nameMatches(in: trial, connection: connection.id, with: fetched)
        #expect(matches.count == 1)
        result = GitLab.connect(&drawn, to: connection, title: "Planner", with: fetched, matches: matches, today: Self.today)
        #expect(drawn.sheets.count == 1)
        #expect(result.added.count == 6)
        #expect(drawn.activeChart.item(withID: task.id)?.external?.key == "#1")
    }

    /// Taking GitLab's side brings somebody the chart hasn't met by name.
    @Test func clashesNamePeople() throws {
        var fixture = try Fixture()
        _ = fixture.refresh()
        fixture.edit("Shipped") { $0.resourceIDs = [] }
        fixture.set("Shipped", "assignees", .array([.object(["id": .integer(99), "name": .string("Cam Lee")])]))
        let fetched = GitLab.Fetched(json: fixture.issues)
        let result = fixture.refresh()
        let clash = try #require(result.clashes.first)
        #expect(result.clashes.count == 1 && clash.field.label == "Assignees")
        #expect(GitLab.text(clash.chart, of: clash.field, on: clash.sheet, in: fixture.project, with: fetched) == "None")
        #expect(GitLab.text(clash.gitlab, of: clash.field, on: clash.sheet, in: fixture.project, with: fetched) == "Cam Lee")
        GitLab.resolve(clash, takingGitLabs: true, in: &fixture.project, with: fetched)
        #expect(fixture.chart.resources.last?.name == "Cam Lee")
    }

    // MARK: What's waiting

    /// What a push would offer: what the chart changed, and nothing it made up.
    @Test func knowsWhatsWaiting() throws {
        var fixture = try Fixture()
        _ = fixture.refresh()
        func waiting(_ name: String) -> [String] {
            let sheet = fixture.project.activeSheetID
            return GitLab.pending(in: fixture.project, sheet: sheet, item: fixture.chart.named(name).id).map { change in
                let (old, new) = (change.agreed, change.chart)
                if [.start, .due].contains(change.field) { return "\(change.field.label): \(old.string ?? "") > \(new.string ?? "")" }
                return "\(change.field.label): " + [old, new].map { GitLab.text($0, of: change.field, on: sheet, in: fixture.project) }.joined(separator: " > ")
            }
        }
        for item in fixture.chart.items {
            #expect(GitLab.pending(in: fixture.project, sheet: fixture.project.activeSheetID, item: item.id).isEmpty, "\(item.name)")
        }

        fixture.edit("Design the importer") {
            $0.name = "Design the reader"
            $0.durationDays += 3
            $0.percentComplete = 100
        }
        #expect(waiting("Design the reader") == ["Name: Design the importer > Design the reader", "Due date: 2027-01-08 > 2027-01-11",
                                                 "State: Open > Closed"])
        let reader = fixture.chart.named("Design the reader").id
        #expect(GitLab.standing(of: reader, on: fixture.project.activeSheetID, in: fixture.project)
            .hasPrefix("Changed here, not in GitLab:\nName: Design the importer → Design the reader\n"))
        fixture.edit("Beta due") { $0.startDay += 3 }
        #expect(waiting("Beta due") == ["Due date: 2027-01-29 > 2027-02-01"])
        // A second object for the same issue counts as unconnected.
        var copy = fixture.chart.named("Shipped")
        copy.id = UUID()
        copy.name = "Copy"
        fixture.project.activeChart.items.append(copy)
        #expect(waiting("Copy").isEmpty)
        fixture.project.activeChart.items.removeLast()

        // Taken out of its milestone is a change; a milestone that isn't there to be in is not.
        let beta = try #require(fixture.chart.named("Shipped").parentID)
        fixture.edit("Shipped") { $0.parentID = nil }
        #expect(waiting("Shipped") == ["Milestone: Beta > None"])
        let before = fixture.project
        var summary = try #require(fixture.chart.item(withID: beta))
        summary.external = nil
        fixture.project.activeChart.update(summary)
        fixture.project.settleDismissed(since: before)
        #expect(waiting("Shipped").isEmpty)
        #expect(waiting("Due only").isEmpty)
        // Nor does it stop GitLab moving the issue to one that is.
        fixture.set("Due only", "milestone", .object(["id": .integer(72), "title": .string("Later")]))
        #expect(fixture.refresh().clashes.isEmpty)
        #expect(fixture.chart.named("Due only").parentID == fixture.chart.named("Later").id)

        // Everything disconnected: the plan stays, standing for nothing.
        let count = fixture.chart.items.count
        fixture.project.removeConnection(fixture.connection)
        #expect(fixture.project.connections.isEmpty)
        #expect(fixture.chart.items.count == count)
        #expect(fixture.chart.items.allSatisfy { $0.external == nil })
        #expect(fixture.chart.resources.allSatisfy { $0.external == nil })
    }

    /// A file can hold any address: only one on the connection's own server is opened.
    @Test func pagesStayOnTheirServer() {
        let project = Self.project()
        var reference = ExternalReference(connection: project.connections[0].id, kind: "issue", id: "1")
        func opens(_ url: String) -> Bool {
            reference.url = url
            return project.page(of: reference) != nil
        }
        #expect(opens("https://gitlab.example.com/tools/planner/-/issues/1"))
        #expect(opens("https://gitlab.example.com:443/tools/planner/-/issues/1"))
        for url in ["http://gitlab.example.com/a", "https://gitlab.example.com:8443/a", "https://gitlab.example.com.evil.com/a",
                    "https://gitlab.example.com@evil.com/a", "https://evil.com/gitlab.example.com", "file:///etc/passwd", "javascript:alert(1)", ""] {
            #expect(!opens(url), "\(url)")
        }
        reference.connection = UUID()
        #expect(!opens("https://gitlab.example.com/a"))
    }

    /// Which issues to bring in can change without losing the connection's other settings.
    @Test func aChoiceReplacesOnlyItself() {
        let options: [String: JSONValue] = ["tab": .string("t"), "dismissed": .array([.string("issue/1")]), "issues": .string("all"), "label": .string("x")]
        #expect(GitLabClient.Choice(milestone: "Beta").replacing(in: options)
            == ["tab": .string("t"), "dismissed": .array([.string("issue/1")]), "milestone": .string("Beta")])
        #expect(GitLab.connections(on: UUID(), in: Self.project()).isEmpty)
    }

    // MARK: Sending changes back

    /// What this server can't take is said once, and not offered.
    @Test func aReviewKnowsTheServer() throws {
        let community = GitLab.Limits(version: "19.5.11", isEnterprise: false, plan: "")
        #expect(community == GitLab.Limits(setsStart: true, severalAssignees: false))
        #expect(!GitLab.Limits(version: "18.11.0-ee", isEnterprise: true, plan: "").setsStart)
        #expect(GitLab.Limits(version: "20.0.0-pre", isEnterprise: true, plan: "premium").setsStart)
        #expect(GitLab.Limits(version: "19.6.0-ee", isEnterprise: true, plan: "").severalAssignees)
        #expect(!GitLab.Limits(version: "19.6.0-ee", isEnterprise: true, plan: "free").severalAssignees)

        var fixture = try Fixture()
        _ = fixture.refresh()
        let id = fixture.connection
        #expect(GitLab.review(of: fixture.project, connection: id, limits: community).isEmpty)

        // With several people on a task, the first goes.
        var chart = fixture.chart
        let first = chart.resources[0]
        let camID = chart.addResource(name: "Cam Lee")
        var cam = try #require(chart.resource(withID: camID))
        cam.external = ExternalReference(connection: id, kind: "user", id: "99")
        chart.update(cam)
        fixture.project.activeChart = chart
        fixture.edit("Design the importer") {
            $0.resourceIDs = [cam.id, first.id]
            $0.startDay += 1
        }
        var review = GitLab.review(of: fixture.project, connection: id, limits: community)
        #expect(review.offers.map(\.field) == [.start, .due, .assignees])
        #expect(review.offers[2].value == .array([.string("99")]))
        #expect(review.notes.count == 1 && review.notes[0].contains("one assignee") && review.notes[0].contains(first.name))
        let old = GitLab.review(of: fixture.project, connection: id, limits: GitLab.Limits(setsStart: false))
        #expect(old.offers.count == 2 && old.notes[0].contains("too old"))

        // Sent, the one GitLab couldn't hold isn't offered again.
        let step = GitLab.step(review.offers, now: [.start: review.offers[0].agreed, .due: review.offers[1].value,
                                                    .assignees: review.offers[2].agreed])
        #expect(step.already.count == 1)
        #expect(step.body.keys.sorted() == ["assignee_ids", "start_date"])
        #expect(step.body["assignee_ids"] == .array([.integer(99)]))
        for offer in review.offers { GitLab.recordPushed(offer, as: offer.value, checklist: nil, in: &fixture.project) }
        #expect(GitLab.review(of: fixture.project, connection: id, limits: community).offers.isEmpty)

        // Clearing is a value too.
        var none = review.offers[2]
        none.value = .array([])
        #expect(GitLab.step([none], now: [.assignees: none.agreed]).body == ["assignee_ids": .array([])])
        none.field = .milestone
        none.agreed = .string("71")
        none.value = .null
        #expect(GitLab.step([none], now: [.milestone: none.agreed]).body == ["milestone_id": .integer(0)])

        // A group's milestone, and an issue that's gone, aren't offered.
        fixture.edit("Beta due") { $0.startDay += 3 }
        #expect(GitLab.review(of: fixture.project, connection: id, limits: community).offers.count == 1)
        fixture.edit("Beta due") { $0.external?.url = "https://gitlab.example.com/groups/tools/-/milestones/1" }
        fixture.edit("Shipped") {
            $0.name = "Gone"
            $0.external?.notFound = true
        }
        review = GitLab.review(of: fixture.project, connection: id, limits: community)
        #expect(review.offers.isEmpty && review.notes.count == 2)

        // A number that isn't one goes into no address.
        #expect(GitLab.path(of: ExternalReference(connection: id, kind: "issue", id: "1", key: "#4/../5")) == nil)
        #expect(GitLab.path(of: ExternalReference(connection: id, kind: "issue", id: "1", key: "#42")) == "issues/42")
    }

    static func day(_ text: String, in chart: ChartModel) -> Double {
        Double(Calendar.current.dateComponents([.day], from: Calendar.current.startOfDay(for: chart.projectStart), to: Holiday.parse(text)!).day!)
    }

    /// Tasks with no issue, where the connection's are: what one would be made with.
    @Test func draftsNewIssues() throws {
        let community = GitLab.Limits(setsStart: true, severalAssignees: false)
        var fixture = try Fixture()
        _ = fixture.refresh()
        let id = fixture.connection
        let beta = fixture.chart.named("Beta").id
        let team = fixture.chart.named("Shipped").resourceIDs
        #expect(team.count == 2)
        func add(_ name: String, in parent: UUID?, _ kind: PrimitiveKind = .task) {
            var item = GanttItem(kind: kind, name: name, row: 40 + fixture.chart.items.count, startDay: Self.day("2027-01-11", in: fixture.chart), durationDays: 5)
            item.parentID = parent
            fixture.project.activeChart.items.append(item)
        }
        func drafts(_ limits: GitLab.Limits = community) -> [GitLab.Draft] { GitLab.review(of: fixture.project, connection: id, limits: limits).drafts }
        add(" Inside ", in: beta)
        add("Outside", in: nil)
        add("A milestone", in: beta, .milestone)
        add("  ", in: beta)
        // Outside a milestone's summary, only on the connection's own tab.
        #expect(drafts().map(\.name) == ["Inside"])
        fixture.project.connections[0].options["tab"] = .string(fixture.project.activeSheetID.uuidString)
        #expect(drafts().map(\.name) == ["Inside", "Outside"])

        fixture.edit(" Inside ") {
            $0.resourceIDs = team
            $0.notes = "See /usr\n/close\n  /assign @ana\n/ not one"
            $0.name = "Inside"
        }
        let draft = drafts()[0], body = draft.body
        #expect(body.keys.sorted() == ["assignee_ids", "description", "due_date", "milestone_id", "start_date", "title"])
        #expect(body["title"] == .string("Inside") && body["milestone_id"] == .integer(71))
        #expect(body["start_date"] == .string("2027-01-11") && body["due_date"] == .string("2027-01-15"))
        #expect(body["assignee_ids"]?.array?.count == 1)
        // A line GitLab would carry out is escaped, and nothing else is.
        #expect(body["description"] == .string("See /usr\n\\/close\n  \\/assign @ana\n/ not one"))
        let first = try #require(fixture.chart.resource(withID: team[0])?.name)
        #expect(GitLab.text(of: draft, in: fixture.project).hasSuffix(", \(first), Beta"))
        #expect(GitLab.text(of: draft, in: fixture.project).contains(" to "))

        // Made, it stands for the issue, and what GitLab couldn't hold isn't offered.
        let person = try #require(body["assignee_ids"]?.array?.first)
        let issue = try #require(GitLab.Issue(json: .object([
            "id": .integer(5000), "iid": .integer(50), "title": .string("Inside"), "state": .string("opened"),
            "start_date": .string("2027-01-11"), "due_date": .string("2027-01-15"), "assignees": .array([.object(["id": person])]),
            "milestone": .object(["id": .integer(71), "title": .string("Beta")]),
        ])))
        #expect(!GitLab.isKnown(issue, connection: id, in: fixture.project))
        GitLab.recordCreated(draft, as: issue, connection: id, in: &fixture.project)
        #expect(GitLab.isKnown(issue, connection: id, in: fixture.project))
        let made = fixture.chart.named("Inside")
        #expect(made.external?.key == "#50")
        #expect(GitLab.pending(in: fixture.project, sheet: fixture.project.activeSheetID, item: made.id).isEmpty)
        #expect(drafts().count == 1)
        // Too old a server for starts makes it without.
        let old = drafts(GitLab.Limits(setsStart: false, severalAssignees: false))[0]
        #expect(old.body["start_date"] == nil)
        // One issue isn't given to a second task.
        GitLab.recordCreated(old, as: issue, connection: id, in: &fixture.project)
        #expect(drafts().count == 1)
    }

    /// Where GitLab has what a clash or a change is about.
    @Test func outlinesWhereItHasThings() throws {
        var fixture = try Fixture()
        _ = fixture.refresh()
        let sheet = fixture.project.activeSheetID
        let task = try #require(fixture.chart.items.first {
            $0.kind == .task && $0.external?.synced["start"]?.string != nil && $0.external?.synced["due"]?.string != nil
        })
        let start = task.startDay, finish = task.endDay, first = Int(start), last = Int(finish) - 1
        func text(_ day: Int) -> JSONValue { .string(fixture.chart.calendarDay(day)) }
        func clash(_ field: GitLab.Field, _ theirs: JSONValue) -> GitLab.Clash {
            GitLab.Clash(sheet: sheet, item: task.id, field: field, chart: .null, gitlab: theirs)
        }
        func spans(_ clashes: GitLab.Clash...) -> [[Double]] {
            GitLab.outlines(of: clashes, in: fixture.project).map { [$0.start, $0.finish] }
        }

        // One date clashing: the other is the one agreed.
        #expect(spans(clash(.due, text(last + 5))) == [[start, finish + 5]])
        #expect(spans(clash(.start, text(first - 3)), clash(.due, text(first))) == [[start - 3, start + 1]])
        // One it has none of leaves the bar's length; with neither, or no date at issue, nothing.
        #expect(spans(clash(.start, .null), clash(.due, text(last + 7))) == [[finish + 7 - task.durationDays, finish + 7]])
        #expect(spans(clash(.start, .null), clash(.due, .null)).isEmpty)
        #expect(spans(clash(.title, .string("Theirs"))).isEmpty)
        // Back to front, it's still somewhere.
        #expect(spans(clash(.start, text(first + 9)), clash(.due, text(first + 2))) == [[start + 2, start + 10]])

        // A change waiting to be sent: where GitLab has it now, though only one date is ticked.
        fixture.edit(task.name) { $0.startDay += 14 }
        let offers = GitLab.review(of: fixture.project, connection: fixture.connection,
                                   limits: GitLab.Limits(setsStart: true, severalAssignees: false)).offers.filter { $0.field == .due }
        #expect(offers.count == 1)
        let moved = GitLab.outlines(of: offers, in: fixture.project)
        #expect(moved == [GitLab.Outline(sheet: sheet, item: task.id, start: start, finish: finish, isGoing: true)])
        // Drawn at its dates, and a little taller than the bar, so it shows behind one.
        let metrics = ChartMetrics.compute(for: fixture.chart, zoom: 1, rowScale: 1)
        let rect = try #require(moved.first).rect(for: fixture.chart.named(task.name), metrics: metrics)
        #expect(rect.minX == metrics.xForDay(start) && rect.maxX == metrics.xForDay(finish))
        #expect(rect.height > metrics.rect(for: task).height)
        // Put back, there's nothing to show.
        fixture.edit(task.name) { $0.startDay = start }
        #expect(GitLab.outlines(of: offers, in: fixture.project).isEmpty)

        // A milestone is on its day.
        let mark = try #require(fixture.chart.items.first { $0.kind == .milestone && $0.external != nil })
        let there = GitLab.Clash(sheet: sheet, item: mark.id, field: .due, chart: .null, gitlab: text(Int(mark.startDay) + 5))
        #expect(GitLab.outlines(of: [there], in: fixture.project).map { [$0.start, $0.finish] } == [[mark.startDay + 5, mark.startDay + 5]])
    }

    /// GitLab's tasks, two of which one of the issues holds, and what holds each.
    static func tasks() throws -> (tasks: [JSONValue], parents: [String: String]) {
        let file = TestSupport.repositoryRoot.appendingPathComponent("samples/gitlab/tasks.json")
        let object = try JSONDecoder().decode(JSONValue.self, from: Data(contentsOf: file)).object ?? [:]
        return (object["tasks"]?.array ?? [], (object["parents"]?.object ?? [:]).compactMapValues(\.string))
    }

    private static func nested() throws -> GitLab.Fetched {
        let (tasks, parents) = try tasks()
        var fetched = GitLab.Fetched(json: try issues() + tasks)
        for index in fetched.issues.indices where fetched.issues[index].isTask { fetched.issues[index].parent = parents[fetched.issues[index].id] }
        return fetched
    }

    /// GitLab's tasks go in the issue that holds them, which becomes a summary.
    @Test func nestsTasks() throws {
        let community = GitLab.Limits(setsStart: true, severalAssignees: false)
        var fixture = try Fixture()
        var fetched = try Self.nested()
        let id = fixture.connection, sheet = fixture.project.activeSheetID
        func refresh() -> GitLab.Result { GitLab.refresh(&fixture.project, connection: id, with: fetched, today: Self.today) }
        func item(_ name: String) -> GanttItem { fixture.chart.named(name) }
        func parent(_ name: String) -> String? { item(name).parentID.flatMap(fixture.chart.item(withID:))?.name }
        func issue(_ title: String, _ change: (inout GitLab.Issue) -> Void) {
            change(&fetched.issues[fetched.issues.firstIndex { $0.title == title }!])
        }
        func fields(_ name: String) -> [GitLab.Field] { GitLab.pending(in: fixture.project, sheet: sheet, item: item(name).id).map(\.field) }

        #expect(refresh().added.count == 11)
        #expect(item("Design the importer").kind == .summary)
        #expect(parent("Design the importer") == "Beta")
        #expect(parent("Draw it") == "Design the importer" && parent("Write it") == "Design the importer")
        #expect(item("Draw it").row == item("Design the importer").row + 1)
        #expect(item("Write it").row == item("Design the importer").row + 2)
        #expect(fixture.span("Design the importer") == ["2027-01-04", "2027-01-12"]) // its tasks', not its own
        #expect(parent("In nothing") == nil && parent("In one not here") == "Beta")
        #expect(Set(fixture.chart.items.map(\.row)).count == fixture.chart.items.count) // each its own
        // None of which is a change to send, or found again by the next refresh.
        #expect(GitLab.review(of: fixture.project, connection: id, limits: community).isEmpty)
        let settled = fixture.project
        #expect(refresh().updated.isEmpty)
        #expect(fixture.project == settled)

        // Taken out in GitLab, it goes to its own milestone, or to none.
        issue("Draw it") { $0.parent = "" }
        #expect(refresh().updated == [item("Draw it").id])
        #expect(parent("Draw it") == nil && item("Design the importer").kind == .summary)
        // Moved between issues; and the one left with nothing is a task again, with its dates.
        issue("Write it") { $0.parent = "4203" }
        _ = refresh()
        #expect(parent("Write it") == "Due only" && item("Due only").kind == .summary)
        #expect(item("Design the importer").kind == .task)
        #expect(fixture.span("Design the importer") == ["2027-01-04", "2027-01-08"])
        #expect(GitLab.review(of: fixture.project, connection: id, limits: community).isEmpty)

        // An issue moved to another milestone takes its tasks with it, a row each.
        let later = fetched.issues.first { $0.title == "Someday" }?.milestone
        issue("Due only") { $0.milestone = later }
        _ = refresh()
        #expect(parent("Due only") == "Later" && parent("Write it") == "Due only")
        #expect(item("Write it").row == item("Due only").row + 1)

        // Moved on the chart, that's the change to send; its milestone goes unsaid.
        let beside = item("Due only").parentID, design = item("Design the importer").id
        fixture.edit("Write it") { $0.parentID = beside }
        #expect(fields("Write it") == [.milestone, .parent])
        fixture.edit("Design the importer") { $0.kind = .summary }
        fixture.edit("Write it") { $0.parentID = design }
        #expect(fields("Write it") == [.parent])
        let offers = GitLab.review(of: fixture.project, connection: id, limits: community).offers
        #expect(offers.count == 1)
        #expect(GitLab.text(offers[0].agreed, of: .parent, on: sheet, in: fixture.project) == "#3 Due only")
        #expect(GitLab.text(offers[0].value, of: .parent, on: sheet, in: fixture.project) == "#1 Design the importer")
        // Both moved it: a clash, settled either way.
        issue("Write it") { $0.parent = "4204" }
        let clash = try #require(refresh().clashes.first)
        #expect(clash.field == .parent)
        var mine = fixture.project
        GitLab.resolve(clash, takingGitLabs: false, in: &mine, with: fetched)
        #expect(GitLab.refresh(&mine, connection: id, with: fetched, today: Self.today).clashes.isEmpty)
        #expect(GitLab.review(of: mine, connection: id, limits: community).offers.count == 1)
        GitLab.resolve(clash, takingGitLabs: true, in: &fixture.project, with: fetched)
        #expect(parent("Write it") == "Start only" && item("Design the importer").kind == .task)
        #expect(refresh().updated.isEmpty)

        // An issue in an issue is the chart's own doing.
        let holder = item("Start only").id
        fixture.edit("Someday") { $0.parentID = holder }
        #expect(!fields("Someday").contains(.parent))
        // One whose issue only now arrives goes in it.
        var late = try #require(fetched.issues.first { $0.title == "No dates at all" })
        late.id = "9999"
        late.key = "#99"
        late.title = "Late"
        fetched.issues.append(late)
        _ = refresh()
        #expect(parent("In one not here") == "Late")
    }

    /// What it does for a chart from before nesting, or with a link in the way, or none wanted.
    @Test func nestingKeepsItsDistance() throws {
        let fixture = try Fixture()
        let id = fixture.connection, nested = try Self.nested()
        let community = GitLab.Limits(setsStart: true, severalAssignees: false)
        var flat = nested, project = fixture.project
        for index in flat.issues.indices {
            flat.issues[index].isTask = false
            flat.issues[index].parent = nil
        }
        _ = GitLab.refresh(&project, connection: id, with: flat, today: Self.today)
        #expect(project.activeChart.named("Design the importer").kind == .task)
        // An older chart's are nested by its next refresh, with no clash.
        var older = project
        #expect(GitLab.refresh(&older, connection: id, with: nested, today: Self.today).clashes.isEmpty)
        #expect(older.activeChart.named("Draw it").parentID == older.activeChart.named("Design the importer").id)

        // A link between the two would tie the summary to its own contents.
        var linked = project
        linked.activeChart.dependencies.append(Dependency(fromID: linked.activeChart.named("Design the importer").id,
                                                              toID: linked.activeChart.named("Draw it").id))
        _ = GitLab.refresh(&linked, connection: id, with: nested, today: Self.today)
        #expect(linked.activeChart.named("Draw it").parentID == nil)
        #expect(linked.activeChart.named("Write it").parentID == linked.activeChart.named("Design the importer").id)
        #expect(!GitLab.review(of: linked, connection: id, limits: community).offers.contains { $0.field == .parent })

        // Grouped by nothing, it stays a flat list.
        project.connections[0].options["groupBy"] = .string("nothing")
        _ = GitLab.refresh(&project, connection: id, with: nested, today: Self.today)
        #expect(project.activeChart.named("Design the importer").kind == .task && project.activeChart.named("Draw it").parentID == nil)

        // A task drawn in an issue is made as one of its tasks.
        var fresh = GanttItem(kind: .task, name: "Test it", row: 60, startDay: Self.day("2027-01-13", in: older.activeChart), durationDays: 2)
        fresh.parentID = older.activeChart.named("Design the importer").id
        older.activeChart.items.append(fresh)
        let drafts = GitLab.review(of: older, connection: id, limits: community).drafts
        #expect(drafts.count == 1)
        #expect(drafts[0].body["issue_type"] == .string("task") && drafts[0].body["milestone_id"] == nil)
        #expect(GitLab.text(of: drafts[0], in: older).hasSuffix("in #1 Design the importer"))
    }
}
