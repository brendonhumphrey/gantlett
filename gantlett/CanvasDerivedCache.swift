import SwiftUI

/// Everything the canvas derives from the chart on its own, computed once
/// per change to the chart rather than once per use.
///
/// The canvas asks for its metrics, an item by id, or a summary's children
/// from every rect it draws or hit-tests, and a hover change redraws every
/// item. Deriving them afresh each time made rendering quadratic in the
/// number of items (each `ChartMetrics.compute` walks the whole chart and
/// lays out the timeline band), which a few hundred entries made visibly
/// sluggish.
///
/// Held by the canvas in `@State` as a plain reference type: filling it in
/// during `body` mutates nothing SwiftUI observes. It invalidates itself by
/// comparing the chart it was built from with the one it's handed, which
/// costs almost nothing when nothing has changed: an unchanged chart's
/// arrays still share storage with the cached copy's, and `Array`'s `==`
/// returns as soon as it sees the same buffer.
final class CanvasDerivedCache {
    /// Lookups over one version of the chart.
    struct Index {
        let itemsByID: [UUID: GanttItem]
        let childrenByParent: [UUID: [GanttItem]]
        /// Tasks levelling could move (see `ChartModel.levelableItemIDs`).
        let levelableIDs: Set<UUID>
        /// Top-level tasks and milestones: what a summary's "Add Existing
        /// Task…" menu offers, less the summary itself.
        let topLevelNestable: [GanttItem]
        /// The schedule items with a summary above them at their own level,
        /// which Indent would put them in.
        let indentableIDs: Set<UUID>
        /// The critical path when the chart is outlining it.
        let criticalPath: CriticalPathAnalysis?

        func item(withID id: UUID) -> GanttItem? { itemsByID[id] }
        func children(of id: UUID) -> [GanttItem] { childrenByParent[id] ?? [] }
    }

    private var chart: ChartModel?
    private var zoom: CGFloat = .nan
    private var rowScale: CGFloat = .nan
    private var cachedMetrics: ChartMetrics?
    private var cachedIndex: Index?

    private func sync(with chart: ChartModel) {
        guard self.chart != chart else { return }
        self.chart = chart
        cachedMetrics = nil
        cachedIndex = nil
    }

    func metrics(for chart: ChartModel, zoom: CGFloat, rowScale: CGFloat) -> ChartMetrics {
        sync(with: chart)
        if zoom != self.zoom || rowScale != self.rowScale {
            self.zoom = zoom
            self.rowScale = rowScale
            cachedMetrics = nil
        }
        if let cachedMetrics { return cachedMetrics }
        let metrics = ChartMetrics.compute(for: chart, zoom: zoom, rowScale: rowScale)
        cachedMetrics = metrics
        return metrics
    }

    func index(for chart: ChartModel) -> Index {
        sync(with: chart)
        if let cachedIndex { return cachedIndex }
        // The highest summary at each level, by what it's in.
        let topSummaryRows = Dictionary(chart.items.filter { $0.kind == .summary }.map { ($0.parentID, $0.row) }, uniquingKeysWith: min)
        let index = Index(
            itemsByID: Dictionary(chart.items.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first }),
            childrenByParent: Dictionary(grouping: chart.items.filter { $0.parentID != nil }, by: { $0.parentID! }),
            levelableIDs: chart.levelableItemIDs(),
            topLevelNestable: chart.items.filter { $0.parentID == nil && ($0.kind == .task || $0.kind == .milestone) },
            indentableIDs: Set(chart.items.filter { item in
                item.kind.canNestInSummary && topSummaryRows[item.parentID].map { $0 < item.row } ?? false
            }.map(\.id)),
            criticalPath: chart.showsCriticalPath ? chart.criticalPathAnalysis().asSeen(through: Folding(chart)) : nil
        )
        cachedIndex = index
        return index
    }
}

/// Which item the pointer is over, held so a hover change redraws only
/// the two items it affects, not the whole canvas.
///
/// Hover used to be canvas `@State`, so every time the pointer crossed
/// from one bar to the next the canvas re-ran its body, rebuilding the
/// inputs for every item on the chart. Here each item reads its own
/// `HoverFlag` instead, and Observation invalidates only the views that
/// read a flag that changed: the item the pointer left and the one it
/// entered. `itemID` is observable too, for the overlays that follow the
/// pointer from object to object; the canvas itself only asks for flags,
/// which reads nothing observable, so it isn't invalidated at all.
@Observable
final class HoverState {
    private(set) var itemID: UUID?
    @ObservationIgnored private var current: UUID?
    @ObservationIgnored private var flags: [UUID: HoverFlag] = [:]

    /// The flag an item's view reads, created on first request.
    func flag(for id: UUID) -> HoverFlag {
        if let flag = flags[id] { return flag }
        let flag = HoverFlag()
        flag.isOn = (id == current)
        flags[id] = flag
        return flag
    }

    func set(_ id: UUID?) {
        guard id != current else { return }
        if let current { flags[current]?.isOn = false }
        current = id
        itemID = id
        if let id { flag(for: id).isOn = true }
    }
}

@Observable
final class HoverFlag {
    var isOn = false
}

/// The canvas's visible region, held where SwiftUI doesn't watch it (see
/// `GanttCanvasView.visibleRect`).
final class ScrollGeometryBox {
    var visibleRect: CGRect = .zero
}

