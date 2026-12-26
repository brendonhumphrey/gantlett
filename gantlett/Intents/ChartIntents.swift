import AppIntents
import Foundation
import UniformTypeIdentifiers

// The App Intents (see docs/spec/app-intents.md): thin entry points to
// the assistant's operations and the app's own questions, through
// `ChartIntentService`.

/// The item an intent named, on its chart as that chart is now.
@MainActor
private func resolveItem(_ entity: ChartItemEntity) throws -> (chartID: String, chart: ChartModel, item: GanttItem) {
    guard let (chartID, itemID) = ChartItemEntity.parse(entity.id) else { throw ChartIntentError("That isn't an item on a chart.") }
    let chart = try ChartIntentService.chart(of: chartID)
    guard let item = chart.item(withID: itemID) else {
        throw ChartIntentError("“\(entity.name)” is no longer on its chart.")
    }
    return (chartID, chart, item)
}

/// The item a batch just added: whichever item on the tab is new.
@MainActor
private func addedItem(before: ChartModel, after: ChartModel) -> GanttItem? {
    let old = Set(before.items.map(\.id))
    return after.items.last { !old.contains($0.id) }
}

struct AddTaskIntent: AppIntent {
    static let title: LocalizedStringResource = "Add Task"
    static let description = IntentDescription("Adds a task to a Gantlett chart, starting on a date or after another task.")

    @Parameter(title: "Chart") var chart: ChartEntity?
    @Parameter(title: "Name") var name: String
    @Parameter(title: "Start") var start: Date?
    @Parameter(title: "Duration (days)", default: 5, inclusiveRange: (1, 730)) var durationDays: Int
    @Parameter(title: "After") var after: ChartItemEntity?

    static var parameterSummary: some ParameterSummary {
        Summary("Add task \(\.$name) to \(\.$chart)") {
            \.$start
            \.$durationDays
            \.$after
        }
    }

    @MainActor
    func perform() async throws -> some IntentResult & ReturnsValue<ChartItemEntity> & ProvidesDialog {
        let added = try Self.add(kind: .task, name: name, chart: chart, start: start, durationDays: durationDays,
                                 after: after, actionName: "Add Task")
        return .result(value: added, dialog: "Added “\(added.name)”, \(added.dates).")
    }

    /// Adds a task or milestone: on `start` (today if none), or after `after`.
    @MainActor
    static func add(kind: PrimitiveKind, name: String, chart: ChartEntity?, start: Date?, durationDays: Int,
                    after: ChartItemEntity?, actionName: String) throws -> ChartItemEntity {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { throw ChartIntentError("A \(kind.displayName.lowercased()) needs a name.") }
        var chartID = try ChartIntentService.resolve(chart?.reference).id
        var add = ChartOperation(op: .addItem)
        add.key = "new"
        add.kind = kind.rawValue
        add.name = trimmed
        add.durationDays = kind == .milestone ? 0 : Double(durationDays)
        var operations = [add]
        if let after {
            let predecessor = try resolveItem(after)
            if let chart, chart.id != predecessor.chartID {
                throw ChartIntentError("“\(after.name)” is on another chart.")
            }
            chartID = predecessor.chartID
            operations[0].startDay = predecessor.item.endDay
            var link = ChartOperation(op: .addDependency)
            link.from = predecessor.item.id.uuidString
            link.to = "new"
            operations.append(link)
        } else {
            operations[0].startDate = ChartIntentService.dayString(start ?? .now)
        }
        let before = try ChartIntentService.chart(of: chartID)
        let (after, _) = try ChartIntentService.edit(chartID, operations: operations, actionName: actionName)
        guard let item = addedItem(before: before, after: after) else { throw ChartIntentError("Nothing was added.") }
        return ChartItemEntity(chartID: chartID, item: item, in: after)
    }
}

struct AddMilestoneIntent: AppIntent {
    static let title: LocalizedStringResource = "Add Milestone"
    static let description = IntentDescription("Adds a milestone to a Gantlett chart.")

    @Parameter(title: "Chart") var chart: ChartEntity?
    @Parameter(title: "Name") var name: String
    @Parameter(title: "Date") var date: Date?

    static var parameterSummary: some ParameterSummary {
        Summary("Add milestone \(\.$name) on \(\.$date) to \(\.$chart)")
    }

    @MainActor
    func perform() async throws -> some IntentResult & ReturnsValue<ChartItemEntity> & ProvidesDialog {
        let added = try AddTaskIntent.add(kind: .milestone, name: name, chart: chart, start: date, durationDays: 0,
                                          after: nil, actionName: "Add Milestone")
        return .result(value: added, dialog: "Added milestone “\(added.name)”, \(added.dates).")
    }
}

struct SetPercentCompleteIntent: AppIntent {
    static let title: LocalizedStringResource = "Set Percent Complete"
    static let description = IntentDescription("Sets how far through a task or milestone is.")

    @Parameter(title: "Item") var item: ChartItemEntity
    @Parameter(title: "Percent Complete", inclusiveRange: (0, 100)) var percent: Int

    static var parameterSummary: some ParameterSummary {
        Summary("Set \(\.$item) to \(\.$percent)% complete")
    }

    @MainActor
    func perform() async throws -> some IntentResult & ProvidesDialog {
        let target = try resolveItem(item)
        var update = ChartOperation(op: .updateItem)
        update.ref = target.item.id.uuidString
        update.percentComplete = Double(percent)
        try ChartIntentService.edit(target.chartID, operations: [update], actionName: "Set Percent Complete")
        return .result(dialog: "“\(target.item.name)” is \(min(100, max(0, percent)))% complete.")
    }
}

struct ShiftItemIntent: AppIntent {
    static let title: LocalizedStringResource = "Shift Item"
    static let description = IntentDescription("Moves a task or milestone later, or earlier with a negative number of days, rescheduling what depends on it.")

    @Parameter(title: "Item") var item: ChartItemEntity
    @Parameter(title: "Days", inclusiveRange: (-3650, 3650)) var days: Int

    static var parameterSummary: some ParameterSummary {
        Summary("Shift \(\.$item) by \(\.$days) days")
    }

    @MainActor
    func perform() async throws -> some IntentResult & ReturnsValue<ChartItemEntity> & ProvidesDialog {
        let target = try resolveItem(item)
        guard target.item.kind != .summary else {
            throw ChartIntentError("“\(target.item.name)” is a summary, whose dates come from its children. Shift them instead.")
        }
        var update = ChartOperation(op: .updateItem)
        update.ref = target.item.id.uuidString
        update.startDate = ChartIntentService.dayString(target.chart.date(forDay: target.item.startDay + Double(days)))
        let (chart, _) = try ChartIntentService.edit(target.chartID, operations: [update], actionName: "Shift \(target.item.kind.displayName)")
        guard let moved = chart.item(withID: target.item.id) else { throw ChartIntentError("“\(target.item.name)” is gone.") }
        let entity = ChartItemEntity(chartID: target.chartID, item: moved, in: chart)
        return .result(value: entity, dialog: "“\(entity.name)” is now \(entity.dates).")
    }
}

struct SetBaselineIntent: AppIntent {
    static let title: LocalizedStringResource = "Set Baseline"
    static let description = IntentDescription("Records every item's current dates as the chart's baseline.")

    @Parameter(title: "Chart") var chart: ChartEntity?

    static var parameterSummary: some ParameterSummary {
        Summary("Set the baseline of \(\.$chart)")
    }

    @MainActor
    func perform() async throws -> some IntentResult & ProvidesDialog {
        let chartRef = try ChartIntentService.resolve(chart?.reference)
        try ChartIntentService.edit(chartRef.id, operations: [ChartOperation(op: .setBaseline)], actionName: "Set Baseline")
        return .result(dialog: "Set the baseline of “\(chartRef.name)”.")
    }
}

struct LevelResourcesIntent: AppIntent {
    static let title: LocalizedStringResource = "Level Resources"
    static let description = IntentDescription("Repacks a chart's allocated tasks so nobody is booked on two at once.")

    @Parameter(title: "Chart") var chart: ChartEntity?

    static var parameterSummary: some ParameterSummary {
        Summary("Level resources in \(\.$chart)")
    }

    @MainActor
    func perform() async throws -> some IntentResult & ProvidesDialog {
        let chartRef = try ChartIntentService.resolve(chart?.reference)
        let before = try ChartIntentService.chart(of: chartRef.id)
        let (after, _) = try ChartIntentService.edit(chartRef.id, operations: [ChartOperation(op: .levelResources)],
                                                     actionName: "Level Resources", nothingIsFine: true)
        let moved = after.items.filter { item in
            guard let old = before.item(withID: item.id) else { return false }
            return old.startDay != item.startDay && item.kind == .task
        }.count
        return .result(dialog: moved == 0 ? "Nothing needed to move in “\(chartRef.name)”."
                                          : "Levelled “\(chartRef.name)”: \(moved) \(moved == 1 ? "task" : "tasks") moved.")
    }
}

struct WhatsSlippingIntent: AppIntent {
    static let title: LocalizedStringResource = "What's Slipping?"
    static let description = IntentDescription("Lists the items finishing later than the chart's baseline, latest first.")

    @Parameter(title: "Chart") var chart: ChartEntity?

    static var parameterSummary: some ParameterSummary {
        Summary("What's slipping in \(\.$chart)?")
    }

    @MainActor
    func perform() async throws -> some IntentResult & ReturnsValue<[ChartItemEntity]> & ProvidesDialog {
        let chartRef = try ChartIntentService.resolve(chart?.reference)
        let model = try ChartIntentService.chart(of: chartRef.id)
        let late = ChartIntentService.slipping(in: model) ?? []
        let items = late.map { ChartItemEntity(chartID: chartRef.id, item: $0.item, in: model) }
        return .result(value: items, dialog: "\(ChartIntentService.slippingSentence(in: model))")
    }
}

struct SummariseChartIntent: AppIntent {
    static let title: LocalizedStringResource = "Summarise Chart"
    static let description = IntentDescription("Describes a plan: its tasks and milestones, its span, and the work and people in it.")

    @Parameter(title: "Chart") var chart: ChartEntity?

    static var parameterSummary: some ParameterSummary {
        Summary("Summarise \(\.$chart)")
    }

    @MainActor
    func perform() async throws -> some IntentResult & ReturnsValue<String> & ProvidesDialog {
        let chartRef = try ChartIntentService.resolve(chart?.reference)
        let sentence = ChartIntentService.summarySentence(of: try ChartIntentService.chart(of: chartRef.id), named: chartRef.name)
        return .result(value: sentence, dialog: "\(sentence)")
    }
}

struct ExportScheduleIntent: AppIntent {
    static let title: LocalizedStringResource = "Export Schedule"
    static let description = IntentDescription("Exports a chart's schedule as CSV or Microsoft Project XML.")

    @Parameter(title: "Chart") var chart: ChartEntity?
    @Parameter(title: "Format", default: .csv) var format: ScheduleExportFormat

    static var parameterSummary: some ParameterSummary {
        Summary("Export \(\.$chart) as \(\.$format)")
    }

    @MainActor
    func perform() async throws -> some IntentResult & ReturnsValue<IntentFile> {
        let chartRef = try ChartIntentService.resolve(chart?.reference)
        let data = try ChartIntentService.export(try ChartIntentService.chart(of: chartRef.id), format: format.interchangeFormat)
        let file = switch format {
        case .csv: IntentFile(data: data, filename: "\(chartRef.name).csv", type: .commaSeparatedText)
        case .microsoftProject: IntentFile(data: data, filename: "\(chartRef.name).xml", type: .xml)
        }
        return .result(value: file)
    }
}

/// Siri's and Spotlight's phrases for the commonest intents.
struct GantlettShortcuts: AppShortcutsProvider {
    static var appShortcuts: [AppShortcut] {
        AppShortcut(intent: AddTaskIntent(), phrases: ["Add a task in \(.applicationName)"],
                    shortTitle: "Add Task", systemImageName: "plus.rectangle")
        AppShortcut(intent: WhatsSlippingIntent(), phrases: ["What's slipping in \(.applicationName)"],
                    shortTitle: "What's Slipping?", systemImageName: "exclamationmark.triangle")
        AppShortcut(intent: SummariseChartIntent(), phrases: ["Summarise my plan in \(.applicationName)",
                                                              "Summarize my plan in \(.applicationName)"],
                    shortTitle: "Summarise Chart", systemImageName: "text.alignleft")
        AppShortcut(intent: SetBaselineIntent(), phrases: ["Set a baseline in \(.applicationName)"],
                    shortTitle: "Set Baseline", systemImageName: "flag")
        AppShortcut(intent: LevelResourcesIntent(), phrases: ["Level resources in \(.applicationName)"],
                    shortTitle: "Level Resources", systemImageName: "chart.bar.xaxis")
    }
}
