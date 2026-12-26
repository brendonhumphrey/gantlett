import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// Summaries as containers, collapsing, and outline levels: the port's own
/// tests of `render/Grouping` and `model/Folding`, on the Mac's code.
@MainActor
struct GroupingTests {
    /// A chart built by hand, each object found again by its id.
    private struct Fixture {
        var chart = ChartModel(items: [], dependencies: [])

        mutating func add(_ kind: PrimitiveKind, _ start: Double = 0, _ days: Double = 0, row: Int, in parent: UUID? = nil) -> UUID {
            var item = GanttItem(kind: kind, name: kind.displayName, row: row, startDay: start, durationDays: days)
            item.parentID = parent
            chart.items.append(item)
            return item.id
        }
        mutating func summary(row: Int, in parent: UUID? = nil) -> UUID { add(.summary, 0, 5, row: row, in: parent) }
        mutating func task(_ start: Double, _ days: Double, row: Int, in parent: UUID? = nil) -> UUID {
            add(.task, start, days, row: row, in: parent)
        }
        init() { chart.projectStart = TestSupport.monday }
    }

    private func rows(_ chart: ChartModel, _ ids: [UUID]) -> [Int] { ids.map { chart.item(withID: $0)!.row } }
    private func parent(_ chart: ChartModel, _ id: UUID) -> UUID? { chart.item(withID: id)!.parentID }
    private func drag(_ base: ChartModel, _ ids: Set<UUID>, _ primary: UUID? = nil, days: Int = 0, rows: Int) -> (chart: ChartModel, drop: Grouping.Drop) {
        Grouping.moved(base, ids, primary: primary ?? ids.first!, columns: days, lanes: rows, lands: true)
    }

    // MARK: - Dragging in and out

    @Test func linkedTasksKeepTheirRows() {
        var f = Fixture()
        let a = f.task(0, 3, row: 1), b = f.task(3, 3, row: 2)
        f.chart.addDependency(from: a, to: b)
        let moved = drag(f.chart, [b], days: 4, rows: 3).chart
        #expect(rows(moved, [a, b]) == [1, 5])
        #expect(moved.item(withID: b)!.startDay == 7)
        #expect(moved.item(withID: a)!.startDay == 4)
    }

    @Test func groupsHoldRows() {
        var f = Fixture()
        let s = f.summary(row: 1)
        _ = f.task(0, 3, row: 2, in: s)
        _ = f.task(3, 3, row: 5, in: s)
        _ = f.task(0, 2, row: 3) // an outsider among them
        #expect(Grouping.rows(of: s, in: f.chart) == [1, 2, 4, 5])
        #expect(Grouping.rows(of: s, in: f.chart, landing: true) == [1, 2, 4, 5, 6])
        _ = f.task(0, 2, row: 6)
        #expect(Grouping.rows(of: s, in: f.chart, landing: true) == [1, 2, 4, 5])
        #expect(Grouping.region(of: s, in: f.chart, metrics: ChartPicture.metrics(for: f.chart)).count == 2)
    }

    @Test func dragsJoinAndLeaveGroups() {
        var f = Fixture()
        let s = f.summary(row: 0), a = f.task(0, 5, row: 1, in: s), b = f.task(5, 5, row: 2, in: s)
        let loose = f.task(2, 3, row: 6), under = f.task(2, 3, row: 3)
        f.chart.settleDerivedFields()
        // Onto b's row: in, on that row, with b and everything below down one.
        var (m, drop) = drag(f.chart, [loose], rows: -4)
        #expect(drop.changes && drop.to == s)
        #expect(parent(m, loose) == s)
        #expect(rows(m, [loose, a, b, under]) == [2, 1, 3, 4])
        // Onto the bar itself: just beneath it.
        m = drag(f.chart, [loose], rows: -6).chart
        #expect(parent(m, loose) == s)
        #expect(rows(m, [s, loose, a]) == [0, 1, 2])
        // The row decides, not the time.
        (m, drop) = drag(f.chart, [loose], days: 60, rows: -4)
        #expect(drop.to == s)
        #expect(m.item(withID: s)!.endDay == m.item(withID: loose)!.endDay)
        // A child reordered, or moved however far in time, stays; clear of
        // the rows it leaves.
        #expect(!drag(f.chart, [b], rows: -1).drop.changes)
        #expect(!drag(f.chart, [b], days: 90, rows: 0).drop.changes)
        (m, drop) = drag(f.chart, [b], rows: 3)
        #expect(drop.changes && drop.to == nil && drop.from == s)
        #expect(parent(m, b) == nil)
        #expect(m.item(withID: s)!.endDay == m.item(withID: a)!.endDay)
        // A summary's place doesn't change by dragging.
        #expect(!drag(f.chart, [s], rows: 4).drop.changes)
    }

    /// The Mac keeps a summary on the row above its first child, so a child
    /// dropped on the bar goes beneath it, rather than pushing the bar up
    /// onto whatever is above.
    @Test func aChildDroppedOnItsOwnBarGoesFirst() {
        var f = Fixture()
        let above = f.task(0, 2, row: 0)
        let s = f.summary(row: 1), a = f.task(0, 5, row: 2, in: s), b = f.task(5, 5, row: 3, in: s)
        f.chart.settleDerivedFields()
        let (m, drop) = drag(f.chart, [b], rows: -2)
        #expect(!drop.changes)
        #expect(rows(m, [above, s, b, a]) == [0, 1, 2, 3])
    }

    /// When the first child leaves, its summary comes down to the next.
    @Test func theBarFollowsWhenTheFirstChildLeaves() {
        var f = Fixture()
        let s = f.summary(row: 0), a = f.task(0, 5, row: 1, in: s), b = f.task(5, 5, row: 2, in: s)
        f.chart.settleDerivedFields()
        let m = drag(f.chart, [a], rows: 4).chart
        #expect(parent(m, a) == nil)
        #expect(rows(m, [s, b, a]) == [1, 2, 5])
        #expect(m.item(withID: s)!.startDay == 5)
    }

    @Test func dragsChooseTheNearerOfGroupsOnARow() {
        var f = Fixture()
        let early = f.summary(row: 0), late = f.summary(row: 0)
        _ = f.task(0, 5, row: 1, in: early)
        _ = f.task(40, 5, row: 1, in: late)
        let x = f.task(8, 3, row: 5), y = f.task(33, 3, row: 6)
        f.chart.settleDerivedFields()
        #expect(drag(f.chart, [x], rows: -4).drop.to == early)
        #expect(drag(f.chart, [y], rows: -5).drop.to == late)
    }

    @Test func dragsChooseTheInnermostGroup() {
        var f = Fixture()
        let outer = f.summary(row: 0), direct = f.task(0, 20, row: 1, in: outer)
        let inner = f.summary(row: 2, in: outer)
        let deep = f.task(0, 5, row: 3, in: inner)
        _ = f.task(2, 5, row: 4, in: inner)
        let last = f.task(0, 5, row: 5, in: outer), loose = f.task(2, 3, row: 9)
        f.chart.settleDerivedFields()
        #expect(drag(f.chart, [loose], rows: -6).drop.to == inner)
        #expect(drag(f.chart, [loose], rows: -8).drop.to == outer)
        #expect(drag(f.chart, [direct], rows: 2).drop.to == inner) // into the group inside its own
        #expect(drag(f.chart, [deep], rows: 2).drop.to == outer) // out of the inner, still in the outer
        #expect(drag(f.chart, [deep], rows: 6).drop.to == nil)
        #expect(!drag(f.chart, [last], rows: 1).drop.changes) // the row below the last is still the group's
    }

    @Test func dragsTakeTheSelectionIntoAGroup() {
        var f = Fixture()
        let s = f.summary(row: 0), a = f.task(0, 5, row: 1, in: s), b = f.task(0, 5, row: 2, in: s)
        let x = f.task(0, 3, row: 6), y = f.add(.milestone, 1, row: 7)
        // A note glued to b follows it rather than being moved by the gap.
        let note = f.add(.text, 0, 1, row: 2)
        f.chart.items[f.chart.items.count - 1].anchorItemID = b
        f.chart.items[f.chart.items.count - 1].anchorOffsetPoints = CGSize(width: 0, height: 10)
        f.chart.settleDerivedFields()
        let m = drag(f.chart, [x, y], x, rows: -4).chart
        #expect(parent(m, x) == s && parent(m, y) == s)
        #expect(rows(m, [a, x, y, b, note]) == [1, 2, 3, 4, 2])
    }

    // MARK: - Collapsing

    @Test func collapsingFoldsRows() {
        var f = Fixture()
        let s = f.summary(row: 1), a = f.task(0, 3, row: 2, in: s), b = f.task(3, 3, row: 4, in: s)
        _ = f.task(0, 2, row: 3)
        let below = f.task(0, 2, row: 5)
        let note = f.add(.text, 0, 1, row: 9)
        f.chart.items[f.chart.items.count - 1].anchorItemID = a
        f.chart.items[f.chart.items.count - 1].anchorOffsetPoints = .zero
        let box = f.add(.box, 0, 2, row: 4)
        // Loose notes: inside the group's rows and dates, off to its side,
        // and by the outsider.
        let inside = f.add(.text, 1, 1, row: 2), beside = f.add(.textBox, 30, 3, row: 3), byOutsider = f.add(.text, 1, 1, row: 3)
        f.chart.addDependency(from: a, to: b)
        f.chart.addDependency(from: b, to: below)
        f.chart.settleDerivedFields()
        let open = ChartPicture.metrics(for: f.chart)
        #expect(open.folding.isEmpty)
        let before = f.chart

        f.chart.setCollapsed(true, summaries: [s])
        let metrics = ChartPicture.metrics(for: f.chart), folding = metrics.folding
        for id in [a, b, note, box, inside] { #expect(folding.isHidden(id)) }
        #expect(!folding.isHidden(beside) && !folding.isHidden(byOutsider))
        #expect(folding.rows == [2, 4]) // the outsider keeps row 3 open
        #expect(f.chart.items.map(\.row) == before.items.map(\.row))
        #expect(metrics.yForRow(3) == open.yForRow(2))
        #expect(metrics.yForRow(5) == open.yForRow(3))
        #expect(metrics.row(forY: open.yForRow(3) + 5) == 5)
        for row in [0, 1, 3, 5, 7] { #expect(metrics.row(forY: metrics.yForRow(row) + 5) == row) }
        // A hidden object is measured on its summary's row, on its own days,
        // so a link to it still meets the page there; one wholly inside goes.
        let hidden = metrics.rect(for: f.chart.item(withID: b)!)
        #expect(abs(hidden.midY - metrics.rect(for: f.chart.item(withID: s)!).midY) < 0.001)
        #expect(hidden.minX == metrics.xForDay(f.chart.item(withID: b)!.startDay))
        #expect(!folding.showsLink(f.chart.dependencies[0]))
        #expect(folding.showsLink(f.chart.dependencies[1]))

        f.chart.setCollapsed(false, summaries: [s])
        #expect(f.chart == before)
        // Left with nothing in it, it opens.
        f.chart.setCollapsed(true, summaries: [s])
        f.chart.setParent(nil, for: a)
        f.chart.setParent(nil, for: b)
        f.chart.settleDerivedFields()
        #expect(!f.chart.item(withID: s)!.isCollapsed)
        #expect(f.chart.collapsibleSummaryIDs.isEmpty)
    }

    /// What's hidden isn't in the picture, the label column, or the review.
    @Test func whatIsHiddenIsDrawnNowhere() {
        var f = Fixture()
        let s = f.summary(row: 0), a = f.task(0, 3, row: 1, in: s)
        f.chart.items[1].name = "Folded away"
        _ = f.task(0, 3, row: 2)
        f.chart.showsBaseline = true
        f.chart.setBaseline(for: nil)
        f.chart.page.showsLabelColumn = true
        f.chart.settleDerivedFields()
        #expect(ChartPicture.svgDocument(for: f.chart).markup.contains("Folded away"))
        f.chart.setCollapsed(true, summaries: [s])
        let metrics = ChartPicture.metrics(for: f.chart)
        #expect(!ChartPicture.svgDocument(for: f.chart).markup.contains("Folded away"))
        #expect(LabelColumnLayout(chart: f.chart, metrics: metrics)?.rows.count == 2)
        #expect(!BaselineMark.marks(for: f.chart, metrics: metrics).contains { $0.id == a })
    }

    /// A collapsed summary is outlined for the critical work inside it.
    @Test func aCollapsedSummarySpeaksForCriticalWork() {
        var f = Fixture()
        let s = f.summary(row: 0), a = f.task(0, 9, row: 1, in: s)
        f.chart.settleDerivedFields()
        let path = f.chart.criticalPathAnalysis()
        #expect(path.isCritical(a))
        f.chart.setCollapsed(true, summaries: [s])
        #expect(path.asSeen(through: Folding(f.chart)).isCritical(s))
    }

    @Test func collapsedGroupsNest() {
        var f = Fixture()
        let outer = f.summary(row: 0), inner = f.summary(row: 1, in: outer), a = f.task(0, 3, row: 2, in: inner)
        _ = f.task(0, 3, row: 3)
        f.chart.setCollapsed(true, summaries: f.chart.collapsibleSummaryIDs)
        var folding = Folding(f.chart)
        #expect(folding.shown(a) == outer && folding.shown(inner) == outer)
        #expect(folding.rows == [1, 2])
        f.chart.setCollapsed(false, summaries: [outer])
        folding = Folding(f.chart)
        #expect(!folding.isHidden(inner))
        #expect(folding.shown(a) == inner)
        #expect(folding.rows == [2])
    }

    @Test func movingPastCollapsedGroups() {
        var f = Fixture()
        let s = f.summary(row: 0), a = f.task(0, 3, row: 1, in: s), b = f.task(3, 3, row: 2, in: s)
        let x = f.task(0, 3, row: 3), y = f.task(0, 3, row: 4), z = f.task(0, 3, row: 5)
        f.chart.setCollapsed(true, summaries: [s])
        f.chart.settleDerivedFields()
        // Onto y's row, two down as seen. Its own rows go with it, just
        // beneath, and z, below them, is still below.
        var (m, drop) = drag(f.chart, [s], rows: 2)
        #expect(rows(m, [x, s, y, a, b, z]) == [1, 2, 2, 3, 4, 5])
        #expect(!drop.changes)
        // In time alone, nothing's row changes.
        #expect(rows(drag(f.chart, [s], days: 3, rows: 0).chart, [s, a, b, x]) == [0, 1, 2, 3])
        // Up one from just below: onto the bar, so into the group, and out of sight.
        (m, drop) = drag(f.chart, [x], rows: -1)
        #expect(drop.to == s && parent(m, x) == s)
        #expect(Folding(m).isHidden(x))
        // One below the bar isn't the group's while it's collapsed.
        (m, drop) = drag(f.chart, [y], rows: -1)
        #expect(!drop.changes)
        #expect(rows(m, [y]) == [3])
    }

    @Test func collapsedIsSaved() throws {
        var f = Fixture()
        let s = f.summary(row: 0)
        _ = f.task(0, 3, row: 1, in: s)
        func roundTrip() throws -> (ChartModel, String) {
            let data = try JSONEncoder().encode(f.chart)
            return (try JSONDecoder().decode(ChartModel.self, from: data), String(decoding: data, as: UTF8.self))
        }
        #expect(try !roundTrip().1.contains("collapsed")) // written only when used
        f.chart.setCollapsed(true, summaries: [s])
        #expect(try roundTrip().0.item(withID: s)!.isCollapsed)
        f.chart.setCollapsed(false, summaries: [s])
        #expect(try !roundTrip().1.contains("collapsed"))
    }

    @Test func linksIntoACollapsedGroupMerge() {
        var f = Fixture()
        let s = f.summary(row: 1), a = f.task(0, 3, row: 2, in: s), b = f.task(3, 4, row: 3, in: s)
        let x = f.task(10, 2, row: 5), y = f.task(14, 2, row: 6)
        // The first leaves last, so it stands for both to x.
        f.chart.dependencies = [(b, x), (a, x), (a, y), (x, y)].map { Dependency(fromID: $0.0, toID: $0.1) }
        func shown() -> [Int] {
            let folding = Folding(f.chart)
            return f.chart.dependencies.indices.filter { folding.showsLink(f.chart.dependencies[$0]) }
        }
        #expect(shown() == [0, 1, 2, 3])
        f.chart.setCollapsed(true, summaries: [s])
        #expect(shown() == [0, 2, 3])
        #expect(Folding(f.chart).mergedInto[f.chart.dependencies[0].id] == [f.chart.dependencies[1].id])
        // Two links between objects both in view are each their own.
        f.chart.dependencies.append(Dependency(fromID: x, toID: y, type: .finishToFinish))
        #expect(shown() == [0, 2, 3, 4])
    }

    // MARK: - Outline

    @Test func outlineLevels() {
        #expect(ChartModel(items: [], dependencies: []).outlineLevels == 1)
        var f = Fixture()
        let outer = f.summary(row: 0), inner = f.summary(row: 1, in: outer)
        let a = f.task(0, 3, row: 2, in: inner), b = f.task(0, 3, row: 3, in: outer)
        let other = f.summary(row: 4), c = f.task(0, 3, row: 5, in: other), loose = f.task(0, 3, row: 6)
        let empty = f.summary(row: 7) // holds nothing, so it's no level and never closes
        func seen() -> Set<UUID> {
            let folding = Folding(f.chart)
            return Set(f.chart.items.map(\.id).filter { !folding.isHidden($0) })
        }
        #expect(f.chart.outlineLevels == 3)
        #expect(f.chart.outlineLevel == 3)
        f.chart.setOutlineLevel(1)
        #expect(seen() == [outer, other, loose, empty])
        #expect(f.chart.outlineLevel == 1)
        f.chart.setOutlineLevel(2)
        #expect(seen() == [outer, inner, b, other, c, loose, empty])
        #expect(f.chart.outlineLevel == 2)
        #expect(!f.chart.item(withID: empty)!.isCollapsed)
        // Opened by hand from level 1, a phase shows just the level beneath
        // it, and the chart is at no one level.
        f.chart.setOutlineLevel(1)
        f.chart.setCollapsed(false, summaries: [outer])
        #expect(seen() == [outer, inner, b, other, loose, empty])
        #expect(f.chart.outlineLevel == nil)
        // What's out of sight doesn't count: this looks like level 1, so it is.
        f.chart.setCollapsed(true, summaries: [outer])
        f.chart.setCollapsed(false, summaries: [inner])
        #expect(f.chart.outlineLevel == 1)
        f.chart.setOutlineLevel(3)
        #expect(f.chart.outlineLevel == 3)
        #expect(seen().contains(a))
    }

    @Test func indentsAndOutdents() {
        var f = Fixture()
        let first = f.task(0, 2, row: 0), s = f.summary(row: 1), a = f.task(0, 5, row: 2, in: s)
        let b = f.task(5, 5, row: 3), c = f.task(6, 5, row: 4), after = f.task(0, 2, row: 5)
        #expect(!f.chart.canIndent(ids: [first])) // nothing above it
        #expect(!f.chart.canOutdent(ids: [b]))
        #expect(f.chart.indent(ids: [b, c]) == [s])
        #expect(parent(f.chart, b) == s && parent(f.chart, c) == s)
        #expect(rows(f.chart, [b]) == [3]) // stays on its row
        // The last child leaves where it stands; one from the middle goes to
        // just below the rest, and what's under the group doesn't move.
        var last = f.chart
        last.outdent(ids: [c])
        #expect(parent(last, c) == nil && rows(last, [c]) == [4])
        f.chart.outdent(ids: [a])
        #expect(parent(f.chart, a) == nil)
        #expect(rows(f.chart, [b, c, a, after]) == [2, 3, 4, 5])
        // A summary indents with its children, into the summary above at its
        // own level, and comes back out a level at a time.
        let t = f.summary(row: 6), inside = f.task(0, 3, row: 7, in: t)
        f.chart.indent(ids: [t, inside])
        #expect(parent(f.chart, t) == s && parent(f.chart, inside) == t)
        f.chart.outdent(ids: [inside])
        #expect(parent(f.chart, inside) == s)
        f.chart.outdent(ids: [inside])
        #expect(parent(f.chart, inside) == nil)
    }

    /// An empty summary's bar would come down to the task that joined it, so
    /// with other work between, the task goes up to it instead.
    @Test func indentingIntoAnEmptySummaryPassesNothing() {
        var f = Fixture()
        let s = f.summary(row: 0), between = f.task(0, 3, row: 1), b = f.task(0, 3, row: 2), under = f.task(0, 3, row: 3)
        f.chart.indent(ids: [b])
        f.chart.settleDerivedFields()
        #expect(parent(f.chart, b) == s)
        #expect(rows(f.chart, [s, b, between, under]) == [0, 1, 2, 3])
    }

    // MARK: - Labels on a crowded page

    @Test func labelsStayOnThePage() {
        var first = GanttItem(kind: .milestone, name: "Programme kickoff and mobilisation", row: 2, startDay: 0, durationDays: 0)
        var before = GanttItem(kind: .task, name: first.name, row: 4, startDay: 0, durationDays: 1)
        before.labelPosition = .before
        var later = GanttItem(kind: .task, name: first.name, row: 4, startDay: 20, durationDays: 1)
        later.labelPosition = .before
        for column in [false, true] {
            if column { first.labelPosition = .inside } // drawn, rather than left to the column
            var chart = ChartModel(items: [first, before, later], dependencies: [])
            chart.page.showsLabelColumn = column
            let metrics = ChartPicture.metrics(for: chart)
            let above = LabelPlacement(item: first, chart: chart, metrics: metrics)!
            #expect(above.spot == .above)
            #expect(above.rect!.minX >= metrics.leadingWidth)
            #expect(above.rect!.width >= LabelPlacement.textWidth(above.text, style: above.style))
            #expect(LabelPlacement(item: before, chart: chart, metrics: metrics)?.spot == .beside)
            #expect(LabelPlacement(item: later, chart: chart, metrics: metrics)?.spot == .before)
        }
    }

    @Test func timeBarLabelsKeepClear() {
        func bar(_ name: String, _ day: Double) -> GanttItem { GanttItem(kind: .timeBar, name: name, row: 0, startDay: day, durationDays: 0) }
        let alone = bar("Freeze", 10)
        var chart = ChartModel(items: [alone], dependencies: [])
        var metrics = ChartPicture.metrics(for: chart)
        #expect(metrics.timeBarLabels[alone.id]?.origin == CGPoint(x: metrics.rect(for: alone).maxX + 3, y: metrics.gridTop + 2))

        let a = bar("Year-end shutdown", 30), b = bar("End Q2 (31 Dec)", 31), c = bar("Board meeting", 32)
        var title = GanttItem(kind: .textBox, name: "Title", row: 0, startDay: 8, durationDays: 5)
        title.widthPoints = 300
        chart.items += [a, b, c, title]
        metrics = ChartPicture.metrics(for: chart)
        let bars = [alone, a, b, c], picture = ChartPicture.rect(for: chart, itemIDs: nil, metrics: metrics)
        for item in bars {
            let label = metrics.timeBarLabels[item.id]!
            #expect(label.minY >= metrics.gridTop && label.minX >= 0)
            #expect(!label.intersects(metrics.rect(for: title)))
            for other in bars {
                // The middle one is hemmed in by both its neighbours' lines, so has to cross one.
                #expect(item.id == b.id || !label.intersects(metrics.rect(for: other)))
                #expect(other.id == item.id || !label.intersects(metrics.timeBarLabels[other.id]!))
            }
            #expect(picture.contains(label)) // wherever it went, it's in the picture
        }
        // The first of a crowded pair takes the free side of its line.
        #expect(metrics.timeBarLabels[a.id]!.maxX < metrics.rect(for: a).minX)
    }

    /// Time bars are drawn before the bars and notes they pass.
    @Test func timeBarsRunBehindTheWork() throws {
        var bar = GanttItem(kind: .timeBar, name: "Deadline", row: 0, startDay: 3, durationDays: 0)
        bar.color = ItemColor(red: 1, green: 0, blue: 1, opacity: 1)
        let task = GanttItem(kind: .task, name: "Work", row: 1, startDay: 0, durationDays: 9)
        let markup = ChartPicture.svgDocument(for: ChartModel(items: [task, bar], dependencies: [])).markup
        let line = try #require(markup.range(of: ">Deadline<")), work = try #require(markup.range(of: ">Work<"))
        #expect(line.lowerBound < work.lowerBound)
    }
}
