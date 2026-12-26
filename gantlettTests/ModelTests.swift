import Foundation
import Testing
@testable import gantlett

/// Scheduling, hierarchy, and naming: the rules a drag, a link, and a group follow.
struct SchedulingTests {
    @Test func linkingPushesTheSuccessorToItsFloor() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 5), b = chart.place(2, 3, row: 1)
        chart.addDependency(from: a, to: b)
        #expect(chart[b].startDay == 5)
    }

    @Test func linkingLeavesSlackAlone() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 5), b = chart.place(10, 3, row: 1)
        chart.addDependency(from: a, to: b)
        #expect(chart[b].startDay == 10)
    }

    @Test func allFourTypesSetTheirFloors() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(4, 6)
        let ss = chart.place(0, 2, row: 1), ff = chart.place(0, 2, row: 2), sf = chart.place(0, 2, row: 3)
        chart.addDependency(from: a, to: ss, type: .startToStart)
        chart.addDependency(from: a, to: ff, type: .finishToFinish)
        chart.addDependency(from: a, to: sf, type: .startToFinish)
        #expect(chart[ss].startDay == 4)
        #expect(chart[ff].endDay == 10)
        #expect(chart[sf].endDay == 4)
    }

    /// A link's lag is the working-day gap the chart shows, so a drag changes it; setting it
    /// moves the successor to exactly that gap, earlier or later, onto a working day, and what
    /// follows the successor moves with it.
    @Test func lagIsTheWorkingDayGap() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 5), b = chart.place(7, 3, row: 1), c = chart.place(0, 2, row: 2)
        chart.addDependency(from: a, to: b)
        chart.addDependency(from: a, to: c, type: .finishToFinish)
        let ab = try #require(chart.dependencies.first { $0.toID == b })
        let ac = try #require(chart.dependencies.first { $0.toID == c })
        #expect(chart.lagDays(of: ab) == 0)             // Friday finish, Monday start
        #expect(chart.lagDays(of: ac) == 0)             // pushed to finish with it

        var item = chart[b]
        item.startDay = 9                               // the Wednesday
        chart.update(item)
        #expect(chart.lagDays(of: ab) == 2)

        let d = chart.place(14, 1, row: 3)
        chart.addDependency(from: b, to: d)
        chart.setDependencyLag(1, for: ab.id)
        #expect(chart[b].startDay == 8)                 // Tuesday: Monday lies between
        #expect(chart[d].startDay == 13)                // carried along, as a drag carries it
        chart.setDependencyLag(0, for: ab.id)
        #expect(chart[b].startDay == 7)                 // Monday, not the Saturday
        chart.setDependencyLag(-3, for: ab.id)
        #expect(chart[b].startDay == 7)                 // no lead
        chart.setDependencyLag(2, for: ac.id)
        #expect(chart[c].endDay == 9)                   // finishes Tuesday, two working days on
        #expect(chart.lagDays(of: ac) == 2)
    }

    /// The chart's holidays are nobody's working days, so a lag skips them
    /// as it skips a weekend (v0.69). The port's `lagSkipsHolidays` pins
    /// the same case.
    @Test func lagSkipsHolidays() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 3), b = chart.place(7, 2, row: 1)
        chart.addDependency(from: a, to: b)
        let ab = try #require(chart.dependencies.first)
        #expect(chart.lagDays(of: ab) == 2)             // Thursday and Friday
        chart.holidays = [Holiday(date: TestSupport.day(2026, 9, 25), name: "Friday off")]
        #expect(chart.lagDays(of: ab) == 1)
        chart.holidays.append(Holiday(date: TestSupport.day(2026, 9, 24), name: "Thursday off"))
        #expect(chart.lagDays(of: ab) == 0)
        chart.setDependencyLag(1, for: ab.id)
        #expect(chart[b].startDay == 8)                 // Tuesday: only Monday counts
    }

    /// A move carries what depends on it by the same amount (the connected-chain drag), through
    /// whichever end each link hangs from.
    @Test func movingCarriesSuccessorsByTheirDrivingEnd() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 5), fs = chart.place(5, 2, row: 1), ss = chart.place(0, 2, row: 2), next = chart.place(7, 1, row: 3)
        chart.addDependency(from: a, to: fs)
        chart.addDependency(from: a, to: ss, type: .startToStart)
        chart.addDependency(from: fs, to: next)

        // Lengthening moves only what hangs off the finish, and what follows that.
        var item = chart[a]
        item.durationDays = 8
        chart.update(item)
        chart.rescheduleAfterMove(of: a, previousStartDay: 0, previousEndDay: 5)
        #expect(chart[fs].startDay == 8)
        #expect(chart[next].startDay == 10)
        #expect(chart[ss].startDay == 0)

        // Moving the whole task moves both.
        item = chart[a]
        item.startDay = 2
        chart.update(item)
        chart.rescheduleAfterMove(of: a, previousStartDay: 0, previousEndDay: 8)
        #expect(chart[fs].startDay == 10)
        #expect(chart[ss].startDay == 2)
    }

    @Test func aMoveCantBreachItsOwnFloor() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 5), b = chart.place(5, 3, row: 1)
        chart.addDependency(from: a, to: b)
        var item = chart[b]
        item.startDay = 1
        chart.update(item)
        chart.rescheduleAfterMove(of: b, previousStartDay: 5, previousEndDay: 8)
        #expect(chart[b].startDay == 5)
    }

    @Test func cyclesDuplicatesAndSummariesAreRefused() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 3), b = chart.place(3, 3, row: 1), c = chart.place(6, 3, row: 2)
        chart.addDependency(from: a, to: b)
        chart.addDependency(from: b, to: c)
        #expect(chart.wouldCreateCycle(from: c, to: a))
        #expect(!chart.wouldCreateCycle(from: a, to: c))
        chart.addDependency(from: c, to: a)
        chart.addDependency(from: a, to: b)
        chart.addDependency(from: a, to: a)
        #expect(chart.dependencies.count == 2)

        let summary = chart.groupIntoSummary(ids: [a, b])!
        chart.addDependency(from: summary, to: c)
        #expect(chart.dependencies.count == 2)
    }

    @Test func groupingRollsUpAndUngroupingDissolves() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(2, 4), b = chart.place(8, 2, row: 1)
        var first = chart[a]
        first.percentComplete = 100
        chart.update(first)
        let grouped = chart.groupIntoSummary(ids: [a, b])
        let summaryID = try #require(grouped)
        chart.recomputeSummarySpans()
        let summary = chart[summaryID]
        #expect(summary.startDay == 2)
        #expect(summary.endDay == 10)
        #expect(summary.row < chart[a].row)                 // above its members
        #expect(abs(summary.percentComplete - 100 * 4 / 6) < 1e-9)
        #expect(chart[a].parentID == summaryID)

        chart.ungroupSummary(id: summaryID)
        #expect(chart.item(withID: summaryID) == nil)
        #expect(chart[a].parentID == nil)
    }

    @Test func deletingASummaryOrphansItsChildren() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 3), b = chart.place(3, 3, row: 1)
        let grouped = chart.groupIntoSummary(ids: [a, b])
        let summary = try #require(grouped)
        chart.removeItem(id: summary)
        #expect(chart.items.count == 2)
        #expect(chart[a].parentID == nil)
    }

    @Test func aDragCarriesTheWholeConnectedChain() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 3), b = chart.place(3, 3, row: 1), c = chart.place(10, 3, row: 2), lone = chart.place(0, 1, row: 3)
        chart.addDependency(from: a, to: b)
        chart.addDependency(from: c, to: b)
        let chain = chart.connectedItemIDs(to: [b])
        #expect(chain == [a, b, c])
        #expect(!chain.contains(lone))
    }

    @Test func newObjectsAreNamedUniquelyPerKind() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        #expect(chart.uniqueName(for: .task) == "Task")
        chart.items.append(GanttItem(kind: .task, name: "Task", row: 0, startDay: 0, durationDays: 1))
        #expect(chart.uniqueName(for: .task) == "Task-1")
        chart.items.append(GanttItem(kind: .task, name: "Task-1", row: 1, startDay: 0, durationDays: 1))
        #expect(chart.uniqueName(for: .task) == "Task-2")
        #expect(chart.uniqueName(for: .milestone) == "Milestone")
    }

    /// Arrange ▸ Bring to Front / Send to Back reorder drawing order, keeping
    /// each group's own order; the Linux port's `zOrderKeepsRelativeOrder`
    /// pins the same case.
    @Test func zOrderKeepsRelativeOrder() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = ["A", "B", "C", "D"].enumerated().map {
            GanttItem(kind: .task, name: $0.element, row: $0.offset, startDay: 0, durationDays: 1)
        }
        let id = { (name: String) in chart.named(name).id }
        let original = chart
        let moved = chart.bringToFront(ids: [id("A"), id("C")])
        #expect(moved)
        #expect(chart.items.map(\.name) == ["B", "D", "A", "C"])
        let movedAgain = chart.bringToFront(ids: [id("A"), id("C")])
        #expect(!movedAgain)

        chart = original
        let sent = chart.sendToBack(ids: [id("C"), id("D")])
        #expect(sent)
        #expect(chart.items.map(\.name) == ["C", "D", "A", "B"])
    }

    @Test func extendingTheStartKeepsEveryDate() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 3)
        let before = chart.date(forDay: chart[a].startDay)
        chart.extendStart(byDays: 10)
        #expect(chart.projectStart == TestSupport.day(2026, 9, 11))
        #expect(chart[a].startDay == 10)
        #expect(chart.date(forDay: chart[a].startDay) == before)
        chart.extendEnd(toCoverDay: 400)
        #expect(chart.projectDurationDays >= 400)
    }
}

/// Resources, effort, utilisation, and levelling.
struct ResourceTests {
    @Test func effortDrivenDurationsFollowTheWorkCalendar() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var task = GanttItem(kind: .task, name: "T", row: 0, startDay: 0, durationDays: 1)
        task.allocatedHours = 40
        #expect(chart.effortDrivenDuration(for: task) == 5)      // nobody on it: one assumed full-timer
        task.startDay = 3                                          // Thursday
        #expect(chart.effortDrivenDuration(for: task) == 7)      // the weekend inside stretches it

        let alice = chart.addResource(name: "Alice")
        let team = chart.addResource()
        #expect(chart.resource(withID: team)?.name == "Resource")
        task.startDay = 0
        task.resourceIDs = [alice, team]
        #expect(chart.effortDrivenDuration(for: task) == 3)      // ceil(40 / 16)
        var resource = try #require(chart.resource(withID: team))
        resource.availability = 3                                  // a three-person team
        chart.update(resource)
        #expect(chart.effortDrivenDuration(for: task) == 2)      // ceil(40 / 32)

        #expect(Resource(name: "Build Team").initials == "BT")
    }

    @Test func removingAResourceWithdrawsItEverywhere() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 5)
        let alice = chart.addResource(name: "Alice")
        chart.allocate(resourceID: alice, to: a)
        #expect(chart[a].resourceIDs == [alice])
        chart.removeResource(id: alice)
        #expect(chart[a].resourceIDs.isEmpty)
        chart.allocate(resourceID: alice, to: a)                  // gone: ignored
        #expect(chart[a].resourceIDs.isEmpty)
    }

    /// The Mac preview's scenario: Ana on two tasks at once over the first week, a
    /// three-person team, and a half-time resource who works weekends.
    @Test func utilisationCountsPerResourcePerDay() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let team = chart.addResource(name: "Platform Team")
        let sam = chart.addResource(name: "Sam")
        var resource = try #require(chart.resource(withID: team))
        resource.availability = 3
        chart.update(resource)
        resource = try #require(chart.resource(withID: sam))
        resource.availability = 0.5
        resource.workCalendar = WorkCalendar(workingWeekdays: [1, 2, 3, 4, 5, 6, 7], hoursPerDay: 6)
        chart.update(resource)
        let design = chart.place(0, 5), review = chart.place(0, 5, row: 1), build = chart.place(5, 9, row: 2)
        chart.setResources([ana, team], on: design)
        chart.setResources([ana], on: review)
        chart.setResources([team, sam], on: build)

        let usage = chart.resourceUtilization(unit: .hoursPerDay, dayCount: 14)
        #expect(usage.days.count == 14)
        // Monday: Ana twice (16h against her 8), the team once (24h).
        #expect(usage.days[0].total == 40)
        #expect(usage.days[0].isOverAllocated)
        #expect(usage.days[0].capacity == 35)                      // idle resources count: 8 + 24 + 3
        // Saturday: only Sam works, and his build task wants him.
        #expect(usage.days[5].capacity == 3)
        #expect(usage.days[5].total == 3)
        #expect(!usage.days[5].isOverAllocated)
        #expect(usage.legend.count == 3)
        #expect(usage.legend[0].isOverallocated)
        #expect(!usage.legend[1].isOverallocated)
        #expect(usage.peakSummary == "peak 40h · over-allocated")

        let fte = chart.resourceUtilization(unit: .fullTimeEquivalents, dayCount: 14)
        #expect(fte.days[0].total == 5)                            // Ana twice, plus a team of three
    }

    @Test func levellingPacksDoubleBookingsAndClosesGaps() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let a = chart.place(0, 3), b = chart.place(0, 2, row: 1), c = chart.place(14, 2, row: 2), idle = chart.place(0, 4, row: 3)
        for id in [a, b, c] { chart.setResources([ana], on: id) }
        let outcome = chart.levelResources()
        #expect(outcome.consideredCount == 3)                      // the unallocated task isn't levelled
        #expect(chart[a].startDay == 0)                            // longer of the two Monday starts claims first
        #expect(chart[b].startDay == 3)
        #expect(chart[c].startDay == 7)                            // Friday would span the weekend
        #expect(chart[idle].startDay == 0)
        #expect(outcome.unresolvedItemIDs.isEmpty)
        #expect(!chart.resourceUtilization(unit: .hoursPerDay, dayCount: 30).hasOverAllocation)
    }

    /// Levelling a selection packs it around the tasks outside it, even one
    /// starting later than the task being placed. The port's
    /// `levellingKeepsFloorsAndScope` pins the same case.
    @Test func levellingASelectionKeepsClearOfTheRest() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let ana = chart.addResource(name: "Ana")
        let a = chart.place(0, 3), b = chart.place(0, 3, row: 1), after = chart.place(3, 2, row: 2),
            outside = chart.place(7, 2, row: 3)
        chart.addDependency(from: a, to: after)
        for id in [a, b, after, outside] { chart.setResources([ana], on: id) }
        chart.levelResources(scope: [b, after])
        #expect(chart[a].startDay == 0)
        #expect(chart[outside].startDay == 7)
        #expect(chart[b].startDay == 3)          // after a, Thursday and Friday
        #expect(chart[after].startDay == 9)      // not Ana's Monday and Tuesday, which outside holds
        #expect(!chart.resourceUtilization(unit: .hoursPerDay, dayCount: 30).hasOverAllocation)
    }

    /// A finish date names the last day worked: the day before a span's
    /// end, or a milestone's own day.
    @Test func finishDatesNameTheLastDayWorked() {
        #expect(ChartModel.lastDayWorked(start: 0, end: 14) == 13)
        #expect(ChartModel.lastDayWorked(start: 5, end: 5) == 5)
        #expect(ChartModel.lastDayWorked(start: 2, end: 2.5) == 2)
    }

    @Test func levellingTheSampleLeavesNobodyDoubleBooked() throws {
        var chart = try TestSupport.sample().activeChart
        let days = Int(chart.projectDurationDays) + 400
        #expect(chart.resourceUtilization(unit: .hoursPerDay, dayCount: days).hasOverAllocation) // as drawn
        let outcome = chart.levelResources()
        #expect(outcome.didMoveAnything)
        #expect(outcome.unresolvedItemIDs.isEmpty)
        #expect(!chart.resourceUtilization(unit: .hoursPerDay, dayCount: days).hasOverAllocation)
        for dependency in chart.dependencies {
            let successor = chart[dependency.toID]
            if let floor = chart.dependencyFloor(for: successor) {
                #expect(successor.startDay >= floor - 1e-9)
            }
        }
    }
}

/// The critical path and the baseline.
struct OverviewTests {
    /// The Mac preview's chart: two routes from Kickoff to Launch.
    @Test func criticalPathFollowsTheLongRoute() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let kickoff = chart.place(0, 0, kind: .milestone), design = chart.place(0, 5, row: 1),
            build = chart.place(5, 10, row: 2), test = chart.place(15, 4, row: 3),
            docs = chart.place(5, 7, row: 4), review = chart.place(8, 2, row: 5),
            launch = chart.place(19, 0, row: 6, kind: .milestone)
        for (from, to) in [(kickoff, design), (design, build), (build, test), (test, launch),
                           (design, docs), (docs, launch), (design, review)] {
            chart.addDependency(from: from, to: to)
        }
        let analysis = chart.criticalPathAnalysis()
        for id in [kickoff, design, build, test, launch] { #expect(analysis.isCritical(id)) }
        #expect(analysis.slack(for: docs) == 7)
        #expect(analysis.slack(for: review) == 9)
        #expect(analysis.finishDay == 19)
        let link = { (from: UUID, to: UUID) in chart.dependencies.first { $0.fromID == from && $0.toID == to }!.id }
        #expect(analysis.isCritical(dependency: link(build, test)))
        #expect(!analysis.isCritical(dependency: link(docs, launch)))    // slack in it
        #expect(!analysis.isCritical(dependency: link(design, review)))  // critical ends, but a gap
        #expect(analysis.criticalDependencyIDs.count == 4)
    }

    @Test func baselineRecordsThePlanAndReadsSlip() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 5), b = chart.place(5, 3, row: 1)
        _ = chart.place(10, 0, row: 2, kind: .milestone)
        chart.addDependency(from: a, to: b)
        chart.setBaseline()
        #expect(chart.hasBaseline)
        #expect(chart.baselineVariance(for: chart[a])?.finish == 0)

        // a slips three days; b follows it.
        var item = chart[a]
        item.durationDays = 8
        chart.update(item)
        chart.rescheduleAfterMove(of: a, previousStartDay: 0, previousEndDay: 5)
        #expect(chart.baselineVariance(for: chart[a])?.finish == 3)
        #expect(chart.baselineVariance(for: chart[b])?.finish == 3)
        #expect(BaselineVariance.describe(3) == "3 days late")
        #expect(BaselineVariance.describe(-1) == "1 day early")
        let summary = chart.baselineSummary
        #expect(summary.baselinedCount == 3)
        #expect(summary.lateCount == 2)
        #expect(summary.projectFinishVariance == 1)                // b now finishes a day past the milestone

        // Extending the project start renumbers every offset but moves no date, so no slip.
        chart.extendStart(byDays: 7)
        #expect(chart.baselineVariance(for: chart[a])?.finish == 3)

        // Work added later has none, and reads as unplanned rather than on time.
        let added = chart.place(2, 2, row: 3)
        #expect(chart.baselineVariance(for: chart[added]) == nil)

        chart.clearBaseline()
        #expect(!chart.hasBaseline)
    }
}

/// The saved file, and CSV/MSPDI interchange.
struct FileAndInterchangeTests {
    @Test func theSampleRoundTripsLosslessly() throws {
        let project = try TestSupport.sample()
        let again = try ChartFileFormat.decode(ChartFileFormat.encode(project))
        #expect(again == project)
    }

    @Test func aNewerFileIsRefusedWithAClearMessage() throws {
        let data = Data(#"{"formatVersion": 99, "sheets": []}"#.utf8)
        let error = try #require(throws: ChartFileFormat.UnsupportedFormatVersion.self) { try ChartFileFormat.decode(data) }
        #expect(error.errorDescription?.contains("newer version") == true)
    }

    @Test func aFileFromBeforeTabsOpensAsOneTab() throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        _ = chart.place(0, 5)
        let encoder = JSONEncoder()
        encoder.dateEncodingStrategy = .iso8601
        let v1 = try encoder.encode(chart)                          // a bare chart, no formatVersion
        let project = try ChartFileFormat.decode(v1)
        #expect(project.sheets.count == 1)
        #expect(project.sheets[0].name == "Chart 1")
        #expect(project.activeChart.items.count == 1)
    }

    @Test func tabsFollowTheirRules() {
        var project = ChartProject(chart: ChartModel(projectStart: TestSupport.monday))
        let first = project.activeSheetID
        let removedLast = project.removeSheet(id: first)
        #expect(!removedLast)                                       // never empty
        let second = project.addSheet()
        #expect(project.sheets[1].name == "Chart 2")
        #expect(project.activeSheetID == second)
        #expect(project.activeChart.projectStart == TestSupport.monday)
        let blank = project.renameSheet(id: second, to: "   ")
        #expect(!blank)
        let renamed = project.renameSheet(id: second, to: "Plan")
        #expect(renamed)
        let copy = project.duplicateSheet(id: second)
        #expect(copy != nil)
        #expect(project.sheets[2].name == "Plan copy")
        _ = project.duplicateSheet(id: second)
        #expect(project.sheets[2].name == "Plan copy 2")
        let moved = project.moveSheet(id: first, to: 99)
        #expect(moved)
        #expect(project.sheets.last?.id == first)
    }

    @Test(arguments: [ChartInterchangeFormat.csv, .mspdi])
    func theScheduleSurvivesInterchange(format: ChartInterchangeFormat) throws {
        let original = try TestSupport.sample().activeChart
        let back = try ChartInterchange.decode(ChartInterchange.encode(original, format: format), format: format)
        let schedule = { (chart: ChartModel) in chart.items.filter { [.task, .milestone, .summary].contains($0.kind) } }
        #expect(schedule(back).count == schedule(original).count)
        #expect(back.items.count == schedule(back).count)            // no decorations came through
        #expect(back.dependencies.count == original.dependencies.count)
        #expect(back.resources.count == original.resources.count)

        let key = { (chart: ChartModel, item: GanttItem) in "\(item.name)|\(item.kind)|\(chart.date(forDay: item.startDay).timeIntervalSince1970)" }
        let before = Dictionary(schedule(original).map { (key(original, $0), $0) }, uniquingKeysWith: { first, _ in first })
        var effort = 0
        for item in schedule(back) {
            let old = try #require(before[key(back, item)], "\(item.name) moved or was renamed")
            #expect(back.date(forDay: item.endDay) == original.date(forDay: old.endDay), "\(item.name)")
            #expect(item.allocatedHours == old.allocatedHours, "\(item.name)")
            #expect(item.notes == old.notes, "\(item.name)")
            #expect(back.assignedResources(for: item).map(\.name) == original.assignedResources(for: old).map(\.name), "\(item.name)")
            #expect(item.parentID.flatMap { back.item(withID: $0)?.name } == old.parentID.flatMap { original.item(withID: $0)?.name })
            effort += item.isEffortDriven ? 1 : 0
        }
        #expect(effort > 0)
        for resource in back.resources {
            let old = try #require(original.resources.first { $0.name == resource.name })
            #expect(resource.availability == old.availability)
            if format == .mspdi { #expect(resource.workCalendar == old.workCalendar) } // only MSPDI keeps one
        }
    }

    /// Each link's lag is exported in working days, as MS Project writes one, and the dates alone
    /// bring it back.
    @Test(arguments: [ChartInterchangeFormat.csv, .mspdi])
    func lagIsExported(format: ChartInterchangeFormat) throws {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let a = chart.place(0, 5), b = chart.place(9, 3, row: 1)
        chart.addDependency(from: a, to: b)
        let data = try ChartInterchange.encode(chart, format: format)
        let text = String(decoding: data, as: UTF8.self)
        #expect(text.contains(format == .csv ? "FS+2d" : "<LinkLag>9600</LinkLag>"))
        let back = try ChartInterchange.decode(data, format: format)
        #expect(back.date(forDay: back.named(chart[b].name).startDay) == chart.date(forDay: 9))
        #expect(back.dependencies.first.flatMap(back.lagDays(of:)) == 2)
    }

    @Test func csvReadsWhatPeopleActuallyWrite() throws {
        let csv = "Task ID,Title,Level,Start Date,Due,Effort,Assigned To,Depends On,Progress,Comments\r\n"
            + "1,Build phase,1,2026-01-05,2026-01-23,,,,33%,\r\n"
            + "2,Design,2,01/05/2026,01/09/2026,40h,Alice,,1.0,\"First cut, reviewed\r\nby Bob\"\r\n"
            + "3,Implement,2,2026-01-12,,,Build Team[300%]; Alice,2FS+3d,0.5,\r\n"
            + "\r\n"
            + "4,Ship,1,2026-01-26,2026-01-26,,,3,,\r\n"
        let project = try CSVInterchange.read(Data(csv.utf8))
        #expect(project.tasks.count == 4)
        #expect(project.tasks[1].start == TestSupport.day(2026, 1, 5))  // month-first slashes
        #expect(project.tasks[1].workHours == 40)                        // unit suffix
        #expect(project.tasks[1].notes == "First cut, reviewed\r\nby Bob")
        #expect(project.tasks[2].predecessors.count == 1)                // lag dropped
        #expect(project.resources.count == 2)
        #expect(project.resources.first { $0.name == "Build Team" }?.availability == 3)

        let chart = ChartInterchange.chart(from: project)
        // Nesting from indentation alone: Build phase becomes a summary over its children.
        #expect(chart.named("Build phase").kind == .summary)
        #expect(chart.named("Design").parentID == chart.named("Build phase").id)
        #expect(chart.named("Ship").parentID == nil)
        #expect(chart.dependencies.count == 2)

        #expect(throws: (any Error).self) { try CSVInterchange.read(Data("Start,Finish\r\n2026-01-01,2026-01-02\r\n".utf8)) }
    }

    @Test func mspdiReadsFilesWithAndWithoutItsNamespace() throws {
        let body = "<Tasks><Task><UID>0</UID><Name>Project</Name><Start>2026-01-05T08:00:00</Start></Task>"
            + "<Task><UID>1</UID><Name>A</Name><OutlineLevel>1</OutlineLevel><Start>2026-01-05T08:00:00</Start>"
            + "<Finish>2026-01-10T00:00:00</Finish><Type>1</Type><Work>PT40H0M0S</Work></Task>"
            + "<Task><UID>2</UID><Name>B</Name><OutlineLevel>1</OutlineLevel><Start>2026-01-12T08:00:00</Start>"
            + "<Finish>2026-01-16T17:00:00</Finish><EffortDriven>1</EffortDriven><Work>P5D</Work>"
            + "<PredecessorLink><PredecessorUID>1</PredecessorUID><Type>3</Type><LinkLag>4800</LinkLag></PredecessorLink>"
            + "</Task></Tasks>"
        for root in [#"<Project xmlns="http://schemas.microsoft.com/project">"#, "<Project>"] {
            let project = try MSPDIInterchange.read(Data((root + body + "</Project>").utf8))
            #expect(project.tasks.count == 2)                                // UID 0, the project row, skipped
            #expect(project.tasks[0].workHours == nil)                       // fixed duration: <Work> ignored
            #expect(project.tasks[1].workHours == 40)                        // effort-driven: 5 eight-hour days
            #expect(project.tasks[1].predecessors.first?.type == .startToStart)
        }
        #expect(throws: (any Error).self) { try MSPDIInterchange.read(Data("<Schedule/>".utf8)) }
    }
}

extension ChartModel {
    /// Adds an item and returns its id: the shorthand the tests build charts with.
    @discardableResult
    mutating func place(_ startDay: Double, _ durationDays: Double, row: Int = 0, kind: PrimitiveKind = .task) -> UUID {
        let item = GanttItem(kind: kind, name: "\(kind) \(items.count + 1)", row: row, startDay: startDay, durationDays: durationDays)
        items.append(item)
        return item.id
    }

    subscript(id: UUID) -> GanttItem { item(withID: id)! }

    mutating func setResources(_ ids: [UUID], on itemID: UUID) {
        var item = self[itemID]
        item.resourceIDs = ids
        update(item)
    }
}
