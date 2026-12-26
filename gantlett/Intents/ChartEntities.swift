import AppIntents
import Foundation

/// A Gantlett chart, as Shortcuts and Siri offer one: the open windows
/// first, the one in front first, then (on the Mac) recently opened files.
struct ChartEntity: AppEntity {
    static let typeDisplayRepresentation = TypeDisplayRepresentation(name: "Chart")
    static let defaultQuery = ChartEntityQuery()

    var id: String
    var name: String

    init(_ reference: ChartReference) {
        id = reference.id
        name = reference.name
    }

    var reference: ChartReference { ChartReference(id: id, name: name) }

    var displayRepresentation: DisplayRepresentation {
        DisplayRepresentation(title: "\(name)")
    }
}

struct ChartEntityQuery: EntityQuery {
    func entities(for identifiers: [ChartEntity.ID]) async throws -> [ChartEntity] {
        await MainActor.run {
            let known = ChartIntentService.charts()
            return identifiers.compactMap { id in
                if let chart = known.first(where: { $0.id == id }) { return ChartEntity(chart) }
                // A file not in the recent list is still a chart.
                guard id.hasPrefix("file:") else { return nil }
                let url = URL(fileURLWithPath: String(id.dropFirst("file:".count)))
                return ChartEntity(ChartReference(id: id, name: ChartIntentService.displayName(of: url)))
            }
        }
    }

    func suggestedEntities() async throws -> [ChartEntity] {
        await MainActor.run { ChartIntentService.charts().map(ChartEntity.init) }
    }

    func defaultResult() async -> ChartEntity? {
        await MainActor.run { ChartIntentService.defaultChart().map(ChartEntity.init) }
    }
}

/// A task, milestone, or summary on a chart's tab in front. It carries its
/// chart, so an intent that takes one needs nothing else.
struct ChartItemEntity: AppEntity {
    static let typeDisplayRepresentation = TypeDisplayRepresentation(name: "Chart Item")
    static let defaultQuery = ChartItemEntityQuery()

    /// The chart's id and the item's, as "<chart>|<item>".
    var id: String
    var name: String
    var kind: String
    var dates: String

    init(chartID: String, item: GanttItem, in chart: ChartModel) {
        id = chartID + "|" + item.id.uuidString
        name = item.name
        kind = item.kind.displayName
        let format = Date.FormatStyle.dateTime.day().month(.abbreviated).year()
        let start = chart.date(forDay: item.startDay).formatted(format)
        let finish = chart.date(forDay: ChartModel.lastDayWorked(start: item.startDay, end: item.endDay)).formatted(format)
        dates = start == finish ? start : "\(start) – \(finish)"
    }

    var chartID: String { String(id[..<(id.lastIndex(of: "|") ?? id.endIndex)]) }
    var itemID: UUID? { id.lastIndex(of: "|").flatMap { UUID(uuidString: String(id[id.index(after: $0)...])) } }

    var displayRepresentation: DisplayRepresentation {
        DisplayRepresentation(title: "\(name)", subtitle: "\(kind) · \(dates)")
    }

    static func isScheduleItem(_ item: GanttItem) -> Bool {
        item.kind == .task || item.kind == .milestone || item.kind == .summary
    }
}

struct ChartItemEntityQuery: EntityStringQuery {
    func entities(for identifiers: [ChartItemEntity.ID]) async throws -> [ChartItemEntity] {
        await MainActor.run {
            identifiers.compactMap { id -> ChartItemEntity? in
                let probe = ChartItemEntity.parse(id)
                guard let (chartID, itemID) = probe,
                      let chart = try? ChartIntentService.chart(of: chartID),
                      let item = chart.item(withID: itemID) else { return nil }
                return ChartItemEntity(chartID: chartID, item: item, in: chart)
            }
        }
    }

    func entities(matching string: String) async throws -> [ChartItemEntity] {
        let needle = string.trimmingCharacters(in: .whitespaces)
        return try await suggestedEntities().filter { needle.isEmpty || $0.name.localizedCaseInsensitiveContains(needle) }
    }

    /// The schedule items on the chart in front's tab in front, in row order.
    func suggestedEntities() async throws -> [ChartItemEntity] {
        await MainActor.run {
            guard let chartRef = ChartIntentService.defaultChart(),
                  let chart = try? ChartIntentService.chart(of: chartRef.id) else { return [] }
            return chart.items.filter(ChartItemEntity.isScheduleItem)
                .sorted { $0.row != $1.row ? $0.row < $1.row : $0.startDay < $1.startDay }
                .map { ChartItemEntity(chartID: chartRef.id, item: $0, in: chart) }
        }
    }
}

extension ChartItemEntity {
    static func parse(_ id: String) -> (chartID: String, itemID: UUID)? {
        guard let bar = id.lastIndex(of: "|"), let itemID = UUID(uuidString: String(id[id.index(after: bar)...])) else { return nil }
        return (String(id[..<bar]), itemID)
    }
}

/// The schedule formats an intent can export.
enum ScheduleExportFormat: String, AppEnum {
    case csv
    case microsoftProject

    static let typeDisplayRepresentation = TypeDisplayRepresentation(name: "Schedule Format")
    static let caseDisplayRepresentations: [ScheduleExportFormat: DisplayRepresentation] = [
        .csv: "CSV",
        .microsoftProject: "Microsoft Project XML",
    ]

    var interchangeFormat: ChartInterchangeFormat {
        switch self {
        case .csv: .csv
        case .microsoftProject: .mspdi
        }
    }
}
