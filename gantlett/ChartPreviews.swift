import SwiftUI

// Previews of the canvas showing a chart overlay, kept out of the overlays'
// own files so those stay free of the canvas view and build into
// gantlett-mcp, which has no canvas.

// MARK: - Critical path

/// Two routes from Kickoff to Launch: Design → Build → Test is the long
/// one and should outline red end to end, arrows included, while Docs
/// finishes with a week to spare and stays plain — as does its link
/// into Launch, which has slack in it. Review hangs off Design with a
/// gap, so the Design → Review arrow stays grey even though Design is
/// critical.
private struct CriticalPathPreviewHost: View {
    @State private var chart: ChartModel
    @State private var selection: ChartSelection?
    @State private var zoom: CGFloat = 1
    @State private var rowScale: CGFloat = 1
    @State private var showAnchorLines = false

    init() {
        var model = ChartModel()
        model.rowCount = 7
        model.showsCriticalPath = true
        let kickoff = GanttItem(kind: .milestone, name: "Kickoff", row: 0, startDay: 0, durationDays: 0)
        let design = GanttItem(kind: .task, name: "Design", row: 1, startDay: 0, durationDays: 5)
        let build = GanttItem(kind: .task, name: "Build", row: 2, startDay: 5, durationDays: 10)
        let test = GanttItem(kind: .task, name: "Test", row: 3, startDay: 15, durationDays: 4)
        let docs = GanttItem(kind: .task, name: "Docs", row: 4, startDay: 5, durationDays: 7)
        let review = GanttItem(kind: .task, name: "Review", row: 5, startDay: 8, durationDays: 2)
        let launch = GanttItem(kind: .milestone, name: "Launch", row: 6, startDay: 19, durationDays: 0)
        model.items = [kickoff, design, build, test, docs, review, launch]
        model.dependencies = [
            Dependency(fromID: kickoff.id, toID: design.id),
            Dependency(fromID: design.id, toID: build.id),
            Dependency(fromID: build.id, toID: test.id),
            Dependency(fromID: test.id, toID: launch.id),
            Dependency(fromID: design.id, toID: docs.id),
            Dependency(fromID: docs.id, toID: launch.id),
            Dependency(fromID: design.id, toID: review.id)
        ]
        _chart = State(initialValue: model)
    }

    var body: some View {
        GanttCanvasView(chart: $chart, selection: $selection, zoom: $zoom, rowScale: $rowScale,
                        showAnchorLines: $showAnchorLines)
            .frame(width: 720, height: 360)
    }
}

#Preview("Critical path") {
    CriticalPathPreviewHost()
}

// MARK: - Utilisation graph

/// A chart with the utilisation band switched on, carrying a deliberate
/// double-booking (Ana is on two tasks at once over the first week) and
/// a resource that works weekends — so the red over-allocation wash and
/// the capacity line's weekend drop can both be checked without
/// clicking through the app. `rowCount` is trimmed so the band, which
/// sits below the last row, fits in the preview's frame.
private struct ResourceGraphPreviewHost: View {
    @State private var chart: ChartModel
    @State private var selection: ChartSelection?
    @State private var zoom: CGFloat = 1
    @State private var rowScale: CGFloat = 1
    @State private var showAnchorLines = false
    private let unit: ResourceUtilizationUnit

    init(unit: ResourceUtilizationUnit) {
        self.unit = unit
        var model = ChartModel()
        model.rowCount = 4
        model.showsResourceGraph = true
        model.resourceGraphUnit = unit

        let ana = Resource(name: "Ana", color: Resource.palette[0])
        let team = Resource(name: "Platform Team", availability: 3, color: Resource.palette[1])
        let sam = Resource(name: "Sam", availability: 0.5,
                           workCalendar: WorkCalendar(workingWeekdays: [1, 2, 3, 4, 5, 6, 7], hoursPerDay: 6),
                           color: Resource.palette[2])
        model.resources = [ana, team, sam]

        var design = GanttItem(kind: .task, name: "Design", row: 0, startDay: 0, durationDays: 5)
        design.resourceIDs = [ana.id, team.id]
        var review = GanttItem(kind: .task, name: "Review", row: 1, startDay: 0, durationDays: 5)
        review.resourceIDs = [ana.id]
        var build = GanttItem(kind: .task, name: "Build", row: 2, startDay: 5, durationDays: 9)
        build.resourceIDs = [team.id, sam.id]

        model.items = [design, review, build]
        _chart = State(initialValue: model)
    }

    var body: some View {
        GanttCanvasView(chart: $chart, selection: $selection, zoom: $zoom, rowScale: $rowScale,
                        showAnchorLines: $showAnchorLines)
            .frame(width: 720, height: 520)
    }
}

#Preview("Utilisation graph — hours") {
    ResourceGraphPreviewHost(unit: .hoursPerDay)
}

#Preview("Utilisation graph — FTE") {
    ResourceGraphPreviewHost(unit: .fullTimeEquivalents)
}

// MARK: - Timeline

/// A phase with three tasks under it and two milestones, only some of
/// them flagged: Discovery and then Review share the top lane, Design's
/// short bar is too narrow for its label so it lands beside it in a
/// second lane, where Build follows once that label is clear, and the
/// unflagged Docs task stays off the band entirely. Critical path is on
/// so the halo shows there too.
private struct TimelinePreviewHost: View {
    @State private var chart: ChartModel
    @State private var selection: ChartSelection?
    @State private var zoom: CGFloat = 1
    @State private var rowScale: CGFloat = 1
    @State private var showAnchorLines = false

    init() {
        var model = ChartModel()
        model.rowCount = 7
        model.showsTimeline = true
        model.showsCriticalPath = true
        var kickoff = GanttItem(kind: .milestone, name: "Kickoff", row: 0, startDay: 0, durationDays: 0)
        var discovery = GanttItem(kind: .task, name: "Discovery", row: 1, startDay: 0, durationDays: 7)
        var design = GanttItem(kind: .task, name: "Design", row: 2, startDay: 7, durationDays: 2)
        var review = GanttItem(kind: .task, name: "Review", row: 3, startDay: 9, durationDays: 5)
        var build = GanttItem(kind: .task, name: "Build", row: 4, startDay: 14, durationDays: 10)
        let docs = GanttItem(kind: .task, name: "Docs", row: 5, startDay: 9, durationDays: 6)
        var launch = GanttItem(kind: .milestone, name: "Launch", row: 6, startDay: 24, durationDays: 0)
        kickoff.showsOnTimeline = true
        discovery.showsOnTimeline = true
        design.showsOnTimeline = true
        review.showsOnTimeline = true
        build.showsOnTimeline = true
        launch.showsOnTimeline = true
        discovery.color = ItemColor(red: 0.2, green: 0.6, blue: 0.4, opacity: 1)
        review.color = ItemColor(red: 1, green: 0.8, blue: 0.2, opacity: 1)
        model.items = [kickoff, discovery, design, review, build, docs, launch]
        model.dependencies = [
            Dependency(fromID: discovery.id, toID: design.id),
            Dependency(fromID: design.id, toID: review.id),
            Dependency(fromID: review.id, toID: build.id),
            Dependency(fromID: build.id, toID: launch.id)
        ]
        _chart = State(initialValue: model)
    }

    var body: some View {
        GanttCanvasView(chart: $chart, selection: $selection, zoom: $zoom, rowScale: $rowScale,
                        showAnchorLines: $showAnchorLines)
            .frame(width: 900, height: 480)
    }
}

#Preview("Timeline") {
    TimelinePreviewHost()
}
