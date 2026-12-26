import AppIntents
import CoreSpotlight
import Foundation
#if canImport(AppKit)
import AppKit
#endif

// Spotlight finds a chart's items (see docs/spec/app-intents.md): each
// saved chart's tasks, milestones, and summaries on its tab in front are
// indexed on the device, and choosing one opens its chart and selects it.

extension ChartItemEntity: IndexedEntity {
    var attributeSet: CSSearchableItemAttributeSet {
        let attributes = defaultAttributeSet
        attributes.displayName = name
        attributes.contentDescription = "\(kind) · \(dates) · \(ChartItemEntity.chartName(of: chartID))"
        return attributes
    }

    /// A chart's name from its id: its file's name, or Untitled.
    static func chartName(of chartID: String) -> String {
        guard chartID.hasPrefix("file:") else { return "Untitled" }
        return ChartIntentService.displayName(of: URL(fileURLWithPath: String(chartID.dropFirst("file:".count))))
    }
}

/// Keeps Spotlight's copy of each saved chart's items current: what's
/// indexed now, what was indexed for each chart before (so items deleted or
/// no longer on the tab in front drop out).
enum ChartSpotlight {
    private static var indexed: [String: Set<String>] = [:]

    /// The items worth indexing on a chart: its schedule items.
    static func entities(chartID: String, chart: ChartModel) -> [ChartItemEntity] {
        chart.items.filter(ChartItemEntity.isScheduleItem).map { ChartItemEntity(chartID: chartID, item: $0, in: chart) }
    }

    /// Indexes a saved chart's items, dropping those indexed before that
    /// are gone. An untitled chart isn't indexed: its items couldn't be
    /// found again once its window closed.
    static func index(chartID: String, chart: ChartModel) async {
        guard chartID.hasPrefix("file:") else { return }
        let entities = entities(chartID: chartID, chart: chart)
        let ids = Set(entities.map(\.id))
        let gone = (indexed[chartID] ?? []).subtracting(ids)
        indexed[chartID] = ids
        let index = CSSearchableIndex.default()
        if !gone.isEmpty { try? await index.deleteAppEntities(identifiedBy: Array(gone), ofType: ChartItemEntity.self) }
        try? await index.indexAppEntities(entities)
    }
}

/// What Spotlight runs when one of a chart's items is chosen: opens its
/// chart and selects it.
struct OpenChartItemIntent: OpenIntent {
    static let title: LocalizedStringResource = "Open Chart Item"
    static let description = IntentDescription("Opens the chart an item is on and selects it.")

    @Parameter(title: "Item") var target: ChartItemEntity

    @MainActor
    func perform() async throws -> some IntentResult {
        guard let (chartID, itemID) = ChartItemEntity.parse(target.id) else { throw ChartIntentError("That isn't an item on a chart.") }
        try OpenCharts.shared.reveal(itemID, onChart: chartID)
        return .result()
    }
}

extension OpenCharts {
    /// Brings `itemID` into view: selected in its chart's open window, or
    /// (on the Mac) its chart's file opened and the item selected once the
    /// window appears.
    func reveal(_ itemID: UUID, onChart chartID: String) throws {
        switch try ChartIntentService.locate(chartID) {
        case .window(let window):
            window.select(itemID)
            #if canImport(AppKit)
            NSApp.activate()
            #endif
        case .file(let url):
            #if canImport(AppKit)
            pendingSelections[url.standardizedFileURL.path] = itemID
            RecentCharts.accessing(url) {
                NSWorkspace.shared.open([url], withApplicationAt: Bundle.main.bundleURL, configuration: NSWorkspace.OpenConfiguration())
            }
            #endif
        }
    }
}
