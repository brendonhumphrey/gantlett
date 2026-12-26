import Foundation
import SwiftUI

/// Serializes a `ChartModel` into the compact `<chart_state>` JSON sent to
/// the AI each turn, alongside the `ChartHandleTable` that assigns the
/// `"#n"` handles used in that JSON. Rebuilt fresh every turn; never
/// resent from a previous turn.
nonisolated enum ChartSnapshotEncoder {
    /// Hard cap on the encoded snapshot's UTF-8 byte count. Beyond this the
    /// snapshot degrades (drop notes/dates, then drop decoration items)
    /// rather than sending an ever-growing payload every turn.
    static let maxEncodedLength = 40_000

    struct Result {
        var json: String
        var handles: ChartHandleTable
        /// False when the budget forced leading-items-only truncation, so
        /// some tasks, milestones, or summaries are missing from `json`.
        /// (Dropping notes, dates, and decorations first still leaves the
        /// whole schedule, and counts as complete.)
        var isComplete = true
    }

    /// - Parameter maxLength: the byte budget, which a backend with a
    ///   small context window (the on-device model) sets well below the
    ///   default. Past the usual degradation steps, a snapshot that still
    ///   doesn't fit keeps only as many of its leading items as do, marked
    ///   `truncated`; the handle table still covers every item, so the
    ///   model can name the rest.
    ///
    /// With `includeDesignReview`, the snapshot carries the app's design
    /// review (see `DesignReview`) while it has room; it's the first thing
    /// to go when the chart doesn't fit.
    static func encode(_ chart: ChartModel, maxLength: Int = maxEncodedLength, includeDesignReview: Bool = true,
                       savedThemes: [String] = []) -> Result {
        let handles = ChartHandleTable(chart: chart)

        if includeDesignReview,
           let json = encodeSnapshot(chart, savedThemes: savedThemes, includeNotesAndDates: true, decorationsOnly: false, includeDesignReview: true),
           json.utf8.count <= maxLength {
            return Result(json: json, handles: handles)
        }
        if let json = encodeSnapshot(chart, savedThemes: savedThemes, includeNotesAndDates: true, decorationsOnly: false),
           json.utf8.count <= maxLength {
            return Result(json: json, handles: handles)
        }
        if let json = encodeSnapshot(chart, savedThemes: savedThemes, includeNotesAndDates: false, decorationsOnly: false),
           json.utf8.count <= maxLength {
            return Result(json: json, handles: handles)
        }
        if let json = encodeSnapshot(chart, savedThemes: savedThemes, includeNotesAndDates: false, decorationsOnly: true),
           json.utf8.count <= maxLength {
            return Result(json: json, handles: handles)
        }
        // Binary search for the longest prefix of items that fits.
        var fits = 0
        var tooMany = chart.items.count
        while tooMany - fits > 1 {
            let middle = (fits + tooMany) / 2
            if let json = encodeSnapshot(chart, savedThemes: savedThemes, includeNotesAndDates: false, decorationsOnly: true, itemLimit: middle),
               json.utf8.count <= maxLength {
                fits = middle
            } else {
                tooMany = middle
            }
        }
        let degraded = encodeSnapshot(chart, savedThemes: savedThemes, includeNotesAndDates: false, decorationsOnly: true, itemLimit: fits)
            ?? "{\"error\":\"chart too large to encode\"}"
        return Result(json: degraded, handles: handles, isComplete: false)
    }

    /// The snapshot for the tab `sheetID` of `project`, as `encode(_:maxLength:)`
    /// gives it, plus a `tabs` list naming every tab with a `"$n"` handle.
    /// With `includeOtherTabs`, the other tabs also carry a compact copy of
    /// their schedule, fitted into whatever budget the tab in front left
    /// over (`contentOmitted` when none did), so the assistant can read one
    /// tab while writing another. The tab in front keeps its full share:
    /// it's the one the person is talking about.
    struct ProjectResult {
        var json: String
        /// The tab in front's handles, as `Result.handles`.
        var handles: ChartHandleTable
        /// Every tab's handle table, by tab id, for operations that name
        /// another tab.
        var sheetHandles: [UUID: ChartHandleTable]
        var isComplete: Bool
    }

    static func encode(_ project: ChartProject, sheetID: UUID, maxLength: Int = maxEncodedLength,
                       includeOtherTabs: Bool, includeDesignReview: Bool = true,
                       savedThemes: [String] = []) -> ProjectResult {
        let front = project.sheet(withID: sheetID)?.chart ?? project.activeChart
        let result = encode(front, maxLength: maxLength, includeDesignReview: includeDesignReview, savedThemes: savedThemes)
        var sheetHandles: [UUID: ChartHandleTable] = [:]
        for sheet in project.sheets {
            sheetHandles[sheet.id] = sheet.id == sheetID ? result.handles : ChartHandleTable(chart: sheet.chart)
        }
        guard includeOtherTabs,
              var object = (try? JSONSerialization.jsonObject(with: Data(result.json.utf8))) as? [String: Any]
        else {
            return ProjectResult(json: result.json, handles: result.handles, sheetHandles: sheetHandles, isComplete: result.isComplete)
        }

        var tabs: [[String: Any]] = project.sheets.enumerated().map { index, sheet in
            var tab: [String: Any] = ["h": "$\(index + 1)", "name": sheet.name]
            if sheet.id == sheetID { tab["active"] = true } else { tab["itemCount"] = sheet.chart.items.count }
            return tab
        }
        func serialized(_ tabs: [[String: Any]]) -> Data? {
            var copy = object
            copy["tabs"] = tabs
            return try? JSONSerialization.data(withJSONObject: copy, options: [.sortedKeys])
        }
        // Each other tab in turn, as fully as the remaining budget allows.
        for (index, sheet) in project.sheets.enumerated() where sheet.id != sheetID {
            var placed = false
            for scheduleOnly in [false, true] {
                var limit = sheet.chart.items.count
                while limit >= 0 && !placed {
                    var candidate = tabs
                    candidate[index].merge(compactTab(sheet.chart, scheduleOnly: scheduleOnly, itemLimit: limit)) { $1 }
                    if let data = serialized(candidate), data.count <= maxLength {
                        tabs = candidate
                        placed = true
                    } else if limit == 0 {
                        break
                    } else {
                        limit = limit > 8 ? limit / 2 : limit - 1
                    }
                }
                if placed { break }
            }
            if !placed { tabs[index]["contentOmitted"] = true }
        }
        object["tabs"] = tabs
        let data = (try? JSONSerialization.data(withJSONObject: object, options: [.sortedKeys])) ?? Data(result.json.utf8)
        return ProjectResult(json: String(decoding: data, as: UTF8.self), handles: result.handles,
                             sheetHandles: sheetHandles, isComplete: result.isComplete)
    }

    /// Another tab's schedule, reduced to what summarising or copying from
    /// it needs: each item's handle (its own tab's `"#n"`), kind, name, row,
    /// days from that tab's own start, and parent, and the links between
    /// the items listed.
    private static func compactTab(_ chart: ChartModel, scheduleOnly: Bool, itemLimit: Int) -> [String: Any] {
        var items: [[String: Any]] = []
        var listed: Set<UUID> = []
        for (index, item) in chart.items.enumerated() {
            guard items.count < itemLimit else { break }
            if scheduleOnly, !onlyConnectableAndDecorationKinds.contains(item.kind) { continue }
            var entry: [String: Any] = ["h": "#\(index + 1)", "kind": item.kind.rawValue, "name": item.name,
                                        "row": item.row, "startDay": item.startDay]
            if item.durationDays != 0 { entry["durationDays"] = item.durationDays }
            if let parentID = item.parentID, let parentIndex = chart.items.firstIndex(where: { $0.id == parentID }) {
                entry["parent"] = "#\(parentIndex + 1)"
            }
            items.append(entry)
            listed.insert(item.id)
        }
        let dependencies: [[String: Any]] = chart.dependencies.compactMap { dependency in
            guard listed.contains(dependency.fromID), listed.contains(dependency.toID),
                  let from = chart.items.firstIndex(where: { $0.id == dependency.fromID }),
                  let to = chart.items.firstIndex(where: { $0.id == dependency.toID })
            else { return nil }
            var entry: [String: Any] = ["from": "#\(from + 1)", "to": "#\(to + 1)", "type": dependency.type.rawValue]
            if let lag = chart.lagDays(of: dependency), lag != 0 { entry["lagDays"] = lag }
            return entry
        }
        var tab: [String: Any] = ["projectStart": dayString(for: chart.projectStart), "items": items,
                                  "dependencies": dependencies]
        if items.count < chart.items.count { tab["truncated"] = true }
        return tab
    }

    private struct SnapshotItem: Encodable {
        var h: String
        var kind: String
        var name: String
        var row: Int
        /// The swimlane that row is in, when it's in one.
        var lane: String?
        var startDay: Double
        var durationDays: Double?
        /// On a task with resources and no hours, whose `durationDays`
        /// counts working days: the calendar days that takes.
        var spanDays: Double?
        var date: String?
        var notes: String?
        var color: String?
        var sizeScale: Double?
        var rotation: Double?
        var horizontalTextAlign: String?
        var verticalTextAlign: String?
        /// Wherever it isn't 1: a box's rows, or how tall a text, callout,
        /// or text box has grown.
        var heightRows: Double?
        /// A box's outline or an arrow's line, in points.
        var lineWeight: Double?
        /// A box's gradient, when it has one.
        var gradient: SnapshotGradient?
        /// Present (and false) only on a box that's only outlined.
        var filled: Bool?
        var parent: String?
        /// Above 0 only: how far through it is (a summary's rolled up).
        var percentComplete: Double?
        /// Present (and true) only on a locked object.
        var locked: Bool?
        /// The `"@n"` handles of the resources allocated to this task.
        var resources: [String]?
        /// Present only on an effort-driven task, whose `durationDays`
        /// above is therefore derived rather than settable.
        var allocatedHours: Double?
        /// Tasks and milestones only: how many days this item could
        /// slip before the project's finish would (see
        /// `CriticalPathAnalysis`); 0 or less means it's on the
        /// critical path. Present whether or not the chart is
        /// outlining that path, since it's a fact about the schedule.
        var slackDays: Double?
        /// Present (and true) only on an item shown on the timeline band.
        var onTimeline: Bool?
        /// Present only when the item places its label itself (see `LabelPosition`).
        var labelPosition: String?
        /// Present only on a baselined item: its planned span in the same
        /// day units as `startDay`, and how many days later (positive) or
        /// earlier its finish now is than planned.
        var baselineStartDay: Double?
        var baselineDurationDays: Double?
        var finishVarianceDays: Double?
        /// Present only on an item with a deadline: the last day it may
        /// finish on, and once it's missed, by how many calendar days.
        var deadline: String?
        var daysPastDeadline: Double?
        /// Present only on an item that repeats: its rule in words, how many
        /// times it happens, and the day the last starts.
        var repeats: String?
        var occurrences: Int?
        var lastOccurrence: String?
        /// The markers this item carries, by `"%n"` handle.
        var markers: [SnapshotMarkerValue]?
    }

    private struct SnapshotGradient: Encodable {
        var color: String
        var angle: Double
    }

    private struct SnapshotMarkerValue: Encodable {
        var m: String
        /// A level marker's level, by name.
        var level: String?
        var note: String?
        /// "person" or "assistant": the assistant never replaces the
        /// person's without being asked.
        var by: String
    }

    private struct SnapshotMarker: Encodable {
        var h: String
        var name: String
        var kind: String
        var levels: [String]?
        var description: String?
    }

    private struct SnapshotResource: Encodable {
        var h: String
        var name: String
        var availability: Double
        var hoursPerDay: Double
        var workingDays: [String]
        var hoursPerWorkingDay: Double
        /// Its periods of leave, when it has any.
        var leave: [SnapshotLeave]?
    }

    private struct SnapshotLeave: Encodable {
        var from: String
        var to: String
        var note: String?
    }

    private struct SnapshotDependency: Encodable {
        var from: String
        var to: String
        var type: String
        /// The working days between the linked ends, only when there are any.
        var lagDays: Int? = nil
    }

    private struct Snapshot: Encodable {
        var projectStart: String
        var projectStartWeekday: String
        /// So "next week" or "by Friday" means something. Without it the
        /// model guesses a date, and gets its weekday wrong too.
        var today: String
        var todayWeekday: String
        var projectEndDay: Double
        var rowCount: Int
        var itemCount: Int
        var units: String
        var items: [SnapshotItem]
        var dependencies: [SnapshotDependency]
        var resources: [SnapshotResource]
        /// Absent when the chart defines none, so a chart without markers
        /// reads exactly as it always did.
        var markers: [SnapshotMarker]?
        /// The chart's theme, by name, and its palette, so the assistant
        /// colours from it ("palette3") rather than inventing colours.
        var theme: SnapshotTheme
        /// The chart's swimlanes, top first; absent when none.
        var swimlanes: [SnapshotSwimlane]?
        /// The chart's baselines, once it has more than one or its one has
        /// a name.
        var baselines: [SnapshotBaseline]?
        /// Days nobody on the chart works, as {date, name}; absent when none.
        var holidays: [SnapshotHoliday]?
        /// The machine's saved themes, which `setTheme` can name; absent
        /// when there are none.
        var savedThemes: [String]?
        /// What schedule items are coloured by, when anything: "phase",
        /// "status", "marker %2", and so on.
        var colorRule: String?
        /// The title block, slide frame, and label defaults, absent while
        /// they're all as a new chart has them.
        var page: SnapshotPage?
        /// What looks wrong with the chart's design, as the app judges it
        /// (see `DesignReview`); absent when nothing does, or when the
        /// backend has no room for it.
        var designReview: SnapshotDesignReview?
        /// The plan at a glance (see `PlanSummary`), as the inspector shows it.
        var summary: SnapshotSummary
        var truncated: Bool?
    }

    private struct SnapshotBaseline: Encodable {
        var name: String
        /// The day it was set, when that's known.
        var set: String?
        /// On the one the items' baseline fields are from.
        var compared: Bool?
    }

    private struct SnapshotSwimlane: Encodable {
        /// Only when another has the same name.
        var id: String?
        var name: String
        var row: Int
        var rows: Int
        var color: String?
    }

    /// What the snapshot calls a lane: its name, or its id when that's shared.
    private static func reference(to lane: Swimlane, in chart: ChartModel) -> String {
        chart.swimlanes.count { $0.name.lowercased() == lane.name.lowercased() } > 1 ? lane.id.uuidString : lane.name
    }

    private struct SnapshotSummary: Encodable {
        var tasks: Int
        var milestones: Int
        var summaries: Int
        var resources: Int
        var people: Double
        var hours: Double
        var unstaffedHours: Double?
        var fte: Double
        var firstDay: Int?
        var lastDay: Int?
        var calendarDays: Int
        var workingDays: Int
        /// Present only when something has a deadline.
        var deadlines: Int?
        var missedDeadlines: Int?

        init(_ summary: PlanSummary) {
            func rounded(_ value: Double) -> Double { (value * 10).rounded() / 10 }
            tasks = summary.tasks
            milestones = summary.milestones
            summaries = summary.summaries
            resources = summary.resources
            people = rounded(summary.people)
            hours = rounded(summary.hours)
            unstaffedHours = summary.unstaffedHours > 0 ? rounded(summary.unstaffedHours) : nil
            fte = (summary.fullTimeEquivalents * 100).rounded() / 100
            firstDay = summary.firstDay
            lastDay = summary.lastDay
            calendarDays = summary.calendarDays
            workingDays = summary.workingDays
            deadlines = summary.deadlines > 0 ? summary.deadlines : nil
            missedDeadlines = summary.deadlines > 0 ? summary.missedDeadlines : nil
        }
    }

    private struct SnapshotDesignReview: Encodable {
        var findings: [SnapshotFinding]
        var omitted: Int?
    }

    private struct SnapshotFinding: Encodable {
        var kind: String
        var items: [String]?
        var detail: String
        var fix: String
    }

    private static func snapshotDesignReview(_ chart: ChartModel) -> SnapshotDesignReview? {
        let review = DesignReview(chart: chart)
        guard !review.findings.isEmpty else { return nil }
        let handles = Dictionary(uniqueKeysWithValues: chart.items.enumerated().map { ($1.id, "#\($0 + 1)") })
        return SnapshotDesignReview(
            findings: review.findings.map { finding in
                let items = finding.itemIDs.compactMap { handles[$0] }
                return SnapshotFinding(kind: finding.kind.rawValue, items: items.isEmpty ? nil : items,
                                       detail: finding.detail, fix: finding.fix)
            },
            omitted: review.omitted > 0 ? review.omitted : nil)
    }

    private struct SnapshotHoliday: Encodable {
        var date: String
        var name: String
    }

    private struct SnapshotPage: Encodable {
        var titleBlock: Bool?
        var title: String?
        var subtitle: String?
        var titleDate: String?
        var slideFrame: String?
        var labelColumn: Bool?
        var labelColumnWidth: Double?
        var labelPosition: String?
        var labelDetails: [String]?
        var hideWeekends: Bool?
        var weekLabels: String?
        var fiscalYearStart: Int?
    }

    private static func snapshotPage(_ chart: ChartModel) -> SnapshotPage? {
        let page = chart.page
        guard page != PageSettings() else { return nil }
        let details = [(page.labelShowsDates, "dates"), (page.labelShowsDuration, "duration"), (page.labelShowsProgress, "progress")]
            .filter(\.0).map(\.1)
        let date: String? = switch page.date {
        case .none: nil
        case .today: "today"
        case .fixed: page.fixedDate.map { "fixed " + $0.formatted(.iso8601.year().month().day()) } ?? "fixed"
        }
        return SnapshotPage(titleBlock: page.showsTitleBlock ? true : nil,
                            title: page.showsTitleBlock ? chart.resolvedPageTitle : nil,
                            subtitle: page.subtitle.isEmpty ? nil : page.subtitle,
                            titleDate: date,
                            slideFrame: page.slideFrame == .none ? nil : page.slideFrame.rawValue,
                            labelColumn: page.showsLabelColumn ? true : nil,
                            labelColumnWidth: page.labelColumnWidth,
                            labelPosition: page.labelPosition == .automatic ? nil : page.labelPosition.rawValue,
                            labelDetails: details.isEmpty ? nil : details,
                            hideWeekends: page.hidesWeekends ? true : nil,
                            weekLabels: page.weekLabels == .date ? nil : page.weekLabels.rawValue,
                            fiscalYearStart: page.fiscalYearStartMonth == 1 ? nil : page.fiscalYearStartMonth)
    }

    private struct SnapshotTheme: Encodable {
        var name: String
        var palette: [String]
    }

    private static let onlyConnectableAndDecorationKinds: Set<PrimitiveKind> = [.task, .milestone, .timeBar, .summary]

    private static func encodeSnapshot(_ chart: ChartModel, savedThemes: [String] = [], includeNotesAndDates: Bool, decorationsOnly: Bool, itemLimit: Int? = nil,
                                       includeDesignReview: Bool = false) -> String? {
        var includedItems: [(handle: String, item: GanttItem)] = []
        for (index, item) in chart.items.enumerated() {
            if let itemLimit, includedItems.count >= itemLimit { break }
            if decorationsOnly, !onlyConnectableAndDecorationKinds.contains(item.kind) { continue }
            includedItems.append(("#\(index + 1)", item))
        }

        let criticalPath = chart.criticalPathAnalysis()
        let snapshotItems = includedItems.map { entry -> SnapshotItem in
            let item = entry.item
            // Resolved the same way `SnapshotDependency` resolves its
            // endpoints: the parent's handle is stable (based on its
            // index in the full, unfiltered `chart.items`) even under
            // the degraded/truncated encoding path.
            let parentHandle = item.parentID.flatMap { parentID in
                chart.items.firstIndex(where: { $0.id == parentID }).map { "#\($0 + 1)" }
            }
            // Resolved against the resource list's own indices, matching
            // the "@n" handles `ChartHandleTable` hands out.
            let resourceHandles = item.resourceIDs.compactMap { resourceID in
                chart.resources.firstIndex(where: { $0.id == resourceID }).map { "@\($0 + 1)" }
            }
            let series = item.isRepeating ? chart.occurrences(of: item) : []
            return SnapshotItem(
                h: entry.handle,
                kind: item.kind.rawValue,
                name: item.name,
                row: item.row,
                lane: item.kind == .timeBar ? nil : chart.swimlanes.at(row: item.row).map { reference(to: $0, in: chart) },
                startDay: item.startDay,
                durationDays: item.isWorkingDayTask ? Double(item.workDays ?? Int(item.durationDays.rounded()))
                                                    : (item.durationDays == 0 ? nil : item.durationDays),
                spanDays: item.isWorkingDayTask ? item.durationDays : nil,
                date: includeNotesAndDates ? dayString(for: chart.date(forDay: item.startDay)) : nil,
                notes: (includeNotesAndDates && !item.notes.isEmpty) ? item.notes : nil,
                color: colorReference(for: item),
                sizeScale: item.sizeScale == 1 ? nil : item.sizeScale,
                rotation: item.rotation == 0 ? nil : item.rotation,
                horizontalTextAlign: item.horizontalTextAlign == .center ? nil : item.horizontalTextAlign.rawValue,
                verticalTextAlign: item.verticalTextAlign == .center ? nil : item.verticalTextAlign.rawValue,
                heightRows: item.heightRows == 1 ? nil : item.heightRows,
                lineWeight: (item.kind == .box || item.kind == .arrow) ? item.lineWeight : nil,
                gradient: item.kind == .box
                    ? item.gradient.map { SnapshotGradient(color: hexString($0.color), angle: $0.angle) }
                    : nil,
                filled: (item.kind == .box && !item.isFilled) ? false : nil,
                parent: parentHandle,
                percentComplete: item.percentComplete > 0 ? item.percentComplete : nil,
                locked: item.isLocked ? true : nil,
                resources: resourceHandles.isEmpty ? nil : resourceHandles,
                allocatedHours: item.allocatedHours,
                slackDays: criticalPath.slack(for: item.id),
                onTimeline: item.showsOnTimeline ? true : nil,
                labelPosition: item.labelPosition?.rawValue,
                baselineStartDay: chart.baselineDays(for: item).map { ($0.start * 100).rounded() / 100 },
                baselineDurationDays: chart.baselineDays(for: item).map { (($0.end - $0.start) * 100).rounded() / 100 },
                finishVarianceDays: chart.baselineVariance(for: item).map { ($0.finish * 100).rounded() / 100 },
                deadline: item.kind.canHaveDeadline ? item.deadline.map { dayString(for: $0) } : nil,
                daysPastDeadline: chart.deadlineStatus(for: item).flatMap { $0.isMissed ? ($0.daysPast * 100).rounded() / 100 : nil },
                repeats: item.activeRecurrence?.text,
                occurrences: series.isEmpty ? nil : series.count,
                lastOccurrence: series.last.map { dayString(for: chart.date(forDay: $0.startDay)) },
                markers: markerValues(for: item, in: chart, includeNotes: includeNotesAndDates)
            )
        }

        let snapshotResources = chart.resources.enumerated().map { index, resource in
            SnapshotResource(
                h: "@\(index + 1)",
                name: resource.name,
                availability: resource.availability,
                hoursPerDay: resource.workCalendar.hoursPerDay,
                workingDays: resource.workCalendar.workingWeekdays.sorted().compactMap {
                    WorkCalendar.weekdaySymbols.indices.contains($0) ? WorkCalendar.weekdaySymbols[$0].lowercased() : nil
                },
                hoursPerWorkingDay: resource.hoursPerWorkingDay,
                leave: resource.leave.isEmpty ? nil : resource.leave.map {
                    SnapshotLeave(from: Holiday(date: $0.from, name: "").dayString, to: Holiday(date: $0.to, name: "").dayString,
                                  note: $0.note.isEmpty ? nil : $0.note)
                }
            )
        }

        let includedIDs = Set(includedItems.map(\.item.id))
        let snapshotDependencies = chart.dependencies.compactMap { dependency -> SnapshotDependency? in
            guard includedIDs.contains(dependency.fromID), includedIDs.contains(dependency.toID),
                  let fromIndex = chart.items.firstIndex(where: { $0.id == dependency.fromID }),
                  let toIndex = chart.items.firstIndex(where: { $0.id == dependency.toID })
            else { return nil }
            return SnapshotDependency(from: "#\(fromIndex + 1)", to: "#\(toIndex + 1)", type: dependency.type.rawValue,
                                      lagDays: chart.lagDays(of: dependency).flatMap { $0 == 0 ? nil : $0 })
        }

        let snapshot = Snapshot(
            projectStart: dayString(for: chart.projectStart),
            projectStartWeekday: weekdayName(for: chart.projectStart),
            today: dayString(for: Date()),
            todayWeekday: weekdayName(for: Date()),
            projectEndDay: chart.projectDurationDays,
            rowCount: chart.rowCount,
            itemCount: chart.items.count,
            units: "startDay/durationDays are whole days offset from projectStart; 1 week = 7 days",
            items: snapshotItems,
            dependencies: snapshotDependencies,
            resources: snapshotResources,
            markers: chart.markers.isEmpty ? nil : chart.markers.enumerated().map { index, marker in
                SnapshotMarker(h: "%\(index + 1)", name: marker.name, kind: marker.kind.rawValue,
                               levels: marker.kind == .level ? marker.levels : nil,
                               description: marker.description.isEmpty ? nil : marker.description)
            },
            theme: SnapshotTheme(name: chart.theme.displayName, palette: chart.theme.palette.map(hexString)),
            swimlanes: chart.swimlanes.isEmpty ? nil : chart.swimlanes.map { lane in
                let isShared = reference(to: lane, in: chart) != lane.name
                let color: String? = switch lane.themeColor {
                case .kindDefault: nil
                case .palette: lane.themeColor.key
                case .custom: hexString(lane.color)
                }
                return SnapshotSwimlane(id: isShared ? lane.id.uuidString : nil, name: lane.name, row: lane.row, rows: lane.rows, color: color)
            },
            baselines: chart.baselines.isEmpty ? nil : chart.allBaselines.map { baseline in
                SnapshotBaseline(name: baseline.name, set: baseline.setAt.map(dayString(for:)), compared: baseline.isCompared ? true : nil)
            },
            holidays: chart.holidays.isEmpty ? nil : chart.holidays.map { SnapshotHoliday(date: $0.dayString, name: $0.name) },
            savedThemes: savedThemes.isEmpty ? nil : savedThemes,
            colorRule: chart.colorRule.map { rule in
                guard case .marker(let id) = rule else { return rule.key }
                return chart.markers.firstIndex { $0.id == id }.map { "marker %\($0 + 1)" } ?? "marker"
            },
            page: snapshotPage(chart),
            designReview: includeDesignReview ? snapshotDesignReview(chart) : nil,
            summary: SnapshotSummary(PlanSummary(chart: chart)),
            truncated: decorationsOnly ? true : nil
        )

        let encoder = JSONEncoder()
        encoder.outputFormatting = [.sortedKeys]
        guard let data = try? encoder.encode(snapshot) else { return nil }
        return String(data: data, encoding: .utf8)
    }

    private static func markerValues(for item: GanttItem, in chart: ChartModel, includeNotes: Bool) -> [SnapshotMarkerValue]? {
        let values = chart.appliedMarkers(for: item).compactMap { applied -> SnapshotMarkerValue? in
            guard let index = chart.markers.firstIndex(where: { $0.id == applied.definition.id }) else { return nil }
            let level = applied.value.level.flatMap { applied.definition.levels.indices.contains($0) ? applied.definition.levels[$0] : nil }
            return SnapshotMarkerValue(m: "%\(index + 1)", level: level,
                                       note: includeNotes && !applied.value.note.isEmpty ? applied.value.note : nil,
                                       by: applied.value.setBy.rawValue)
        }
        return values.isEmpty ? nil : values
    }

    /// An item's colour as the assistant writes it: a palette slot, its
    /// own hex colour, or nothing when it takes its kind's theme colour.
    private static func colorReference(for item: GanttItem) -> String? {
        switch item.themeColor {
        case .kindDefault: nil
        case .palette(let slot): "palette\(slot + 1)"
        case .custom: hexString(item.color)
        }
    }

    private static func hexString(_ color: ItemColor) -> String {
        func component(_ value: Double) -> String {
            String(format: "%02X", Int((value * 255).rounded().clamped(to: 0...255)))
        }
        return "#\(component(color.red))\(component(color.green))\(component(color.blue))"
    }

    private static func dayString(for date: Date) -> String {
        let components = Calendar.current.dateComponents([.year, .month, .day], from: date)
        return String(format: "%04d-%02d-%02d", components.year ?? 0, components.month ?? 0, components.day ?? 0)
    }

    private static let weekdaySymbols = ["", "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"]

    private static func weekdayName(for date: Date) -> String {
        let weekday = Calendar.current.component(.weekday, from: date)
        guard weekdaySymbols.indices.contains(weekday) else { return "" }
        return weekdaySymbols[weekday]
    }
}

private extension Double {
    func clamped(to range: ClosedRange<Double>) -> Double {
        Swift.min(Swift.max(self, range.lowerBound), range.upperBound)
    }
}
