import CoreGraphics
import Foundation
import Testing
@testable import gantlett

/// What the canvas decides about zooming, selecting, and the chrome round a
/// group, apart from drawing it.
@MainActor
struct CanvasChromeTests {
    private func task(_ name: String, _ start: Double, _ days: Double, row: Int) -> GanttItem {
        GanttItem(kind: .task, name: name, row: row, startDay: start, durationDays: days)
    }

    // MARK: - Zoom to Fit

    @Test func zoomToFitPutsEverythingAcrossTheCanvas() throws {
        let chart = ChartModel(items: [task("First", 0, 20, row: 0), task("A long name beside a short bar", 200, 2, row: 1)], dependencies: [])
        let width: CGFloat = 900
        let fit = try #require(ChartPicture.zoomToFit(chart, width: width))
        let metrics = ChartMetrics.compute(for: chart, zoom: fit.zoom, rowScale: 1)
        let content = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: metrics)
        #expect(content.width <= width - 48)
        #expect(content.width > (width - 48) * 0.98) // and no smaller than it need be
        #expect(abs(fit.left + width / 2 - content.midX) < 0.001) // centred
    }

    @Test func zoomToFitStopsAtTwiceSize() throws {
        let chart = ChartModel(items: [task("Short", 0, 2, row: 0)], dependencies: [])
        #expect(try #require(ChartPicture.zoomToFit(chart, width: 1400)).zoom == 2)
        #expect(ChartPicture.zoomToFit(ChartModel(items: [], dependencies: []), width: 1400) == nil)
    }

    /// Wide notes would shrink the plan to a sliver, so they may run past the
    /// edge and it's the schedule that's fitted.
    @Test func zoomToFitDoesNotShrinkThePlanForItsNotes() throws {
        var note = GanttItem(kind: .textBox, name: "Note", row: 1, startDay: 58, durationDays: 5)
        note.widthPoints = 700
        let work = task("Work", 0, 60, row: 0)
        let chart = ChartModel(items: [work, note], dependencies: [])
        let fit = try #require(ChartPicture.zoomToFit(chart, width: 900))
        let alone = try #require(ChartPicture.zoomToFit(ChartModel(items: [work], dependencies: []), width: 900))
        #expect(abs(fit.zoom - alone.zoom) < 0.01)
    }

    /// The padding at the canvas's sides gives way before a note is cut off.
    @Test func zoomToFitTakesInANoteThatFitsWithoutThePadding() throws {
        var note = GanttItem(kind: .textBox, name: "Note", row: 2, startDay: 1, durationDays: 5)
        let width: CGFloat = 830
        note.widthPoints = width - 100
        let chart = ChartModel(items: [task("Task", 1, 2, row: 0), note], dependencies: [])
        let fit = try #require(ChartPicture.zoomToFit(chart, width: width))
        #expect(fit.zoom == 2) // it costs the days nothing
        let metrics = ChartMetrics.compute(for: chart, zoom: fit.zoom, rowScale: 1)
        let content = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: metrics)
        #expect(content.minX >= fit.left)
        #expect(content.maxX <= fit.left + width)
    }

    // MARK: - Selecting

    @Test func whatIsHiddenHandsItsSelectionToItsSummary() {
        var chart = ChartModel(items: [task("A", 0, 2, row: 1), task("B", 2, 2, row: 2), task("Other", 0, 2, row: 3)], dependencies: [])
        let a = chart.named("A").id, b = chart.named("B").id, other = chart.named("Other").id
        chart.addDependency(from: a, to: b)
        let link = chart.dependencies[0].id
        let summary = chart.groupIntoSummary(ids: [a, b])!
        #expect(ChartSelection.items([a, other]).asSeen(in: chart) == .items([a, other]))
        #expect(ChartSelection.dependency(link).asSeen(in: chart) == .dependency(link))
        chart.setCollapsed(true, summaries: [summary])
        #expect(ChartSelection.items([a, b, other]).asSeen(in: chart) == .items([summary, other]))
        #expect(ChartSelection.dependency(link).asSeen(in: chart) == nil)
        #expect(ChartSelection.items([UUID()]).asSeen(in: chart) == nil)
    }

    /// Typing on a selected object renames it, but the arrows nudge it, and
    /// arrive as characters too.
    @Test func onlyTextStartsARename() {
        for text in ["a", "É", "7", " ", "日"] { #expect(GanttCanvasView.isTyping(text)) }
        for key in ["", "\u{F700}", "\u{F701}", "\u{F702}", "\u{F703}", "\u{F704}", "\t", "\u{19}", "\r", "\u{1B}", "\u{7F}"] {
            #expect(!GanttCanvasView.isTyping(key))
        }
    }

    // MARK: - Grouping

    /// Grouping some of a phase's tasks makes a phase inside that one, and
    /// its bar never lands on a row that's taken.
    @Test func groupingWithinAGroupStaysInIt() {
        var chart = ChartModel(items: [task("A", 0, 2, row: 1), task("B", 2, 2, row: 2), task("C", 4, 2, row: 3)], dependencies: [])
        let ids = ["A", "B", "C"].map { chart.named($0).id }
        let outer = chart.groupIntoSummary(ids: Set(ids))!
        let inner = chart.groupIntoSummary(ids: [ids[1], ids[2]])!
        chart.settleDerivedFields()
        #expect(chart.item(withID: inner)!.parentID == outer)
        #expect(([outer] + [ids[0], inner, ids[1], ids[2]]).map { chart.item(withID: $0)!.row } == [0, 1, 2, 3, 4])
        // One summary and what it holds is one thing, with nothing to group.
        #expect(!chart.canGroupIntoSummary(ids: [inner, ids[1], ids[2]]))
        #expect(chart.canGroupIntoSummary(ids: [inner, ids[0]]))
    }

    @Test func theGroupButtonStandsAboveTheSelectionAndInTheWindow() throws {
        let visible = CGRect(x: 100, y: 0, width: 800, height: 600), size = FloatingGroupButton.size
        func frame(_ around: CGRect) -> CGRect? { FloatingGroupButton.frame(around: around, ceiling: 32, visible: visible) }
        let above = try #require(frame(CGRect(x: 300, y: 200, width: 100, height: 80)))
        #expect(above.midX == 250 && above.maxY == 188)
        // Below when above would cover the dates.
        #expect(try #require(frame(CGRect(x: 300, y: 40, width: 100, height: 80))).minY == 132)
        // Within the window at its edges, and gone with the selection.
        #expect(try #require(frame(CGRect(x: 80, y: 200, width: 30, height: 80))).minX == 8)
        #expect(try #require(frame(CGRect(x: 300, y: 0, width: 100, height: 900))).maxY == 600 - 8)
        #expect(frame(CGRect(x: 2000, y: 200, width: 100, height: 80)) == nil)
        #expect(size.height > 0)
    }

    @Test func theTagSaysWhatLettingGoDoes() {
        #expect(GroupTag.title(name: "Design", joins: true) == "Add to Design")
        #expect(GroupTag.title(name: "Design", joins: false) == "Remove from Design")
        #expect(GroupTag.title(name: "", joins: true) == "Add to Summary Task")
        #expect(GroupTag.title(name: String(repeating: "Long ", count: 40), joins: true).hasSuffix("…"))
        // Before its object when the window's edge is in the way, and always in view.
        let visible = CGRect(x: 0, y: 0, width: 500, height: 300)
        #expect(GroupTag(name: "Design", joins: true, beside: CGRect(x: 100, y: 100, width: 50, height: 30), visible: visible).rect.minX == 160)
        #expect(GroupTag(name: "Design", joins: true, beside: CGRect(x: 420, y: 100, width: 50, height: 30), visible: visible).rect.maxX == 410)
    }
}
