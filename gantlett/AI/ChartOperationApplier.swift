import Foundation
import SwiftUI

/// Outcome of applying one AI-proposed batch: how many operations landed,
/// how many were skipped and why, which new items were created, and how
/// many items were deleted (used to gate a destructive-change confirmation).
nonisolated struct ApplyReport: Sendable {
    var applied: Int = 0
    var skipped: Int = 0
    var problems: [String] = []
    var createdIDs: [UUID] = []
    var destructiveCount: Int = 0
    /// Whether an `importChart` replaced the chart wholesale, which the
    /// confirmation asks about in those words rather than as a count of
    /// deletions.
    var replacesChart = false
    /// Tabs the batch added or duplicated.
    var createdSheetIDs: [UUID] = []

    /// Whether the batch should be confirmed before it lands: it replaces
    /// the chart, or deletes more than a handful of items or more than
    /// half of them (see `AILimits`). `itemCount` is the chart's before
    /// the batch.
    func isDestructive(itemCount: Int) -> Bool {
        let fraction = itemCount > 0 ? Double(destructiveCount) / Double(itemCount) : 0
        return replacesChart
            || destructiveCount > AILimits.destructiveCountThreshold
            || fraction > AILimits.destructiveFractionThreshold
    }
}

/// The only place AI output is allowed to mutate a `ChartModel`. Takes a
/// copy, validates and clamps every field, and returns a new value built
/// exclusively from `ChartModel`'s existing mutation helpers — never writes
/// `chart.dependencies` directly and never reimplements scheduling.
nonisolated enum ChartOperationApplier {
    static func apply(_ operations: [ChartOperation], to chart: ChartModel, handles: ChartHandleTable,
                      savedThemes: [ChartTheme] = []) -> (chart: ChartModel, report: ApplyReport) {
        let project = ChartProject(chart: chart)
        let result = apply(operations, to: project, sheetID: project.activeSheetID,
                           handles: [project.activeSheetID: handles], savedThemes: savedThemes)
        return (result.project.activeChart, result.report)
    }

    /// One tab's share of a batch: its working chart and handle table, and
    /// the steps deferred until the batch has minted every handle.
    private struct SheetContext {
        var chart: ChartModel
        var handles: ChartHandleTable
        var nextAutoRow: Int
        // Deferred until every addItem in the batch has registered its
        // handle, so a "parent" reference can name a summary created
        // later in the same batch (or a child created before its
        // eventual parent).
        var pendingParents: [(itemID: UUID, ref: String)] = []
        // Deferred for the same reason as `pendingParents`: a task can
        // name a resource that a later `addResource` in the same batch
        // creates, so allocations are only resolved once every handle
        // the batch mints is registered.
        var pendingAllocations: [(itemID: UUID, refs: [String])] = []
        // Whole-chart commands run after every edit in the batch has
        // landed and been normalized, in the order given, so "add these
        // tasks, allocate them, then level" levels the tasks as added
        // and allocated rather than before their allocations resolve.
        var pendingCommands: [ChartOperation] = []
        /// Whether an operation has touched this tab yet, which is what
        /// `importChart` has to come before.
        var isFresh = true
        /// The machine's saved themes, which `setTheme` can name.
        var savedThemes: [ChartTheme] = []

        init(chart: ChartModel, handles: ChartHandleTable, savedThemes: [ChartTheme] = []) {
            self.chart = chart
            self.handles = handles
            self.savedThemes = savedThemes
            nextAutoRow = (chart.items.map(\.row).max() ?? -1) + 1
        }
    }

    /// Applies a batch that may reach beyond one tab. Each operation acts on
    /// the tab its `sheet` names (the tab `sheetID` when it names none), with
    /// that tab's own handle table; `addSheet`, `renameSheet`, and
    /// `duplicateSheet` act on the project itself. Every tab touched is
    /// finished exactly as a single chart is. There is no operation that
    /// deletes a tab.
    static func apply(_ operations: [ChartOperation], to project: ChartProject, sheetID: UUID,
                      handles: [UUID: ChartHandleTable],
                      savedThemes: [ChartTheme] = []) -> (project: ChartProject, report: ApplyReport) {
        var report = ApplyReport()

        guard operations.count <= AILimits.maxOperationsPerBatch else {
            report.problems.append(
                "batch of \(operations.count) operations exceeds the limit of \(AILimits.maxOperationsPerBatch); no changes were applied"
            )
            report.skipped = operations.count
            return (project, report)
        }

        var workingProject = project
        var contexts: [UUID: SheetContext] = [:]
        var sheetKeys: [String: UUID] = [:]
        // The tabs in the order a batch first touched them, so they're
        // finished in a stable order.
        var touched: [UUID] = []
        // The last tab a setTheme reached, and whether it restyled, for
        // carrying the theme to the other tabs while they're locked.
        var themed: (sheet: UUID, restyle: Bool)?
        var ruled: (sheet: UUID, restyle: Bool)?

        func context(for id: UUID) -> SheetContext? {
            if let existing = contexts[id] { return existing }
            guard let sheet = workingProject.sheet(withID: id) else { return nil }
            touched.append(id)
            return SheetContext(chart: sheet.chart, handles: handles[id] ?? ChartHandleTable(chart: sheet.chart),
                                savedThemes: savedThemes)
        }
        /// A tab's chart as the batch has it so far, for copying it.
        func flush(_ id: UUID) {
            guard let ctx = contexts[id], let index = workingProject.sheets.firstIndex(where: { $0.id == id }) else { return }
            workingProject.setChart(ctx.chart, forSheet: workingProject.sheets[index].id)
        }

        for operation in operations {
            switch operation.op {
            case .addSheet:
                applyAddSheet(operation, project: &workingProject, after: sheetID, keys: &sheetKeys, report: &report)
                continue
            case .renameSheet, .duplicateSheet:
                guard let ref = operation.sheet else {
                    report.skipped += 1
                    report.problems.append("\(operation.op.rawValue): missing sheet")
                    continue
                }
                guard case .success(let id) = resolveSheet(ref, project: workingProject, keys: sheetKeys) else {
                    report.skipped += 1
                    report.problems.append(describeSheet(ref, project: workingProject, keys: sheetKeys, context: operation.op.rawValue))
                    continue
                }
                if operation.op == .renameSheet {
                    applyRenameSheet(operation, sheetID: id, project: &workingProject, report: &report)
                } else {
                    flush(id)
                    applyDuplicateSheet(operation, sheetID: id, project: &workingProject, keys: &sheetKeys, report: &report)
                }
                continue
            default:
                break
            }

            var target = sheetID
            if let ref = operation.sheet {
                guard case .success(let id) = resolveSheet(ref, project: workingProject, keys: sheetKeys) else {
                    report.skipped += 1
                    report.problems.append(describeSheet(ref, project: workingProject, keys: sheetKeys, context: operation.op.rawValue))
                    continue
                }
                target = id
            }
            guard var ctx = context(for: target) else {
                report.skipped += 1
                report.problems.append("\(operation.op.rawValue): that tab no longer exists")
                continue
            }
            applyOne(operation, context: &ctx, report: &report)
            ctx.isFresh = false
            contexts[target] = ctx
            if operation.op == .setTheme { themed = (target, operation.restyle ?? false) }
            if operation.op == .setColorRule { ruled = (target, operation.restyle ?? false) }
        }

        for id in touched {
            guard var ctx = contexts[id] else { continue }
            finish(&ctx, report: &report)
            workingProject.setChart(ctx.chart, forSheet: id)
        }
        if let themed, workingProject.themesLinked, let theme = workingProject.sheet(withID: themed.sheet)?.chart.theme {
            workingProject.applyTheme(theme, restyleCustom: themed.restyle, toSheet: themed.sheet)
        }
        if let ruled, workingProject.themesLinked, let chart = workingProject.sheet(withID: ruled.sheet)?.chart {
            workingProject.setColorRule(chart.colorRule, restyleCustom: ruled.restyle, toSheet: ruled.sheet)
        }
        return (workingProject, report)
    }

    private static func applyOne(_ operation: ChartOperation, context ctx: inout SheetContext, report: inout ApplyReport) {
        switch operation.op {
        case .addItem:
            applyAddItem(operation, chart: &ctx.chart, handles: &ctx.handles, nextAutoRow: &ctx.nextAutoRow, pendingParents: &ctx.pendingParents, pendingAllocations: &ctx.pendingAllocations, report: &report)
        case .updateItem:
            applyUpdateItem(operation, chart: &ctx.chart, handles: ctx.handles, pendingParents: &ctx.pendingParents, pendingAllocations: &ctx.pendingAllocations, report: &report)
        case .deleteItem:
            applyDeleteItem(operation, chart: &ctx.chart, handles: ctx.handles, report: &report)
        case .addDependency:
            applyAddDependency(operation, chart: &ctx.chart, handles: ctx.handles, report: &report)
        case .removeDependency:
            applyRemoveDependency(operation, chart: &ctx.chart, handles: ctx.handles, report: &report)
        case .setProjectSpan:
            applySetProjectSpan(operation, chart: &ctx.chart, report: &report)
        case .addResource:
            applyAddResource(operation, chart: &ctx.chart, handles: &ctx.handles, report: &report)
        case .updateResource:
            applyUpdateResource(operation, chart: &ctx.chart, handles: ctx.handles, report: &report)
        case .deleteResource:
            applyDeleteResource(operation, chart: &ctx.chart, handles: ctx.handles, report: &report)
        case .allocateResource:
            applyAllocateResource(operation, chart: &ctx.chart, handles: ctx.handles, allocate: true, report: &report)
        case .deallocateResource:
            applyAllocateResource(operation, chart: &ctx.chart, handles: ctx.handles, allocate: false, report: &report)
        case .addMarker:
            applyAddMarker(operation, chart: &ctx.chart, handles: &ctx.handles, report: &report)
        case .updateMarker:
            applyUpdateMarker(operation, chart: &ctx.chart, handles: ctx.handles, report: &report)
        case .deleteMarker:
            applyDeleteMarker(operation, chart: &ctx.chart, handles: ctx.handles, report: &report)
        case .setMarker:
            applySetMarker(operation, chart: &ctx.chart, handles: ctx.handles, set: true, report: &report)
        case .clearMarker:
            applySetMarker(operation, chart: &ctx.chart, handles: ctx.handles, set: false, report: &report)
        case .setTheme:
            applySetTheme(operation, chart: &ctx.chart, savedThemes: ctx.savedThemes, report: &report)
        case .setColorRule:
            applySetColorRule(operation, chart: &ctx.chart, handles: ctx.handles, report: &report)
        case .setPage:
            applySetPage(operation, chart: &ctx.chart, report: &report)
        case .setHolidays:
            applySetHolidays(operation, chart: &ctx.chart, report: &report)
        case .addSwimlane:
            applyAddSwimlane(operation, chart: &ctx.chart, report: &report)
        case .updateSwimlane:
            applyUpdateSwimlane(operation, chart: &ctx.chart, report: &report)
        case .deleteSwimlane:
            guard let id = resolveSwimlane(operation.lane, in: ctx.chart, context: "deleteSwimlane", report: &report) else {
                report.skipped += 1
                return
            }
            ctx.chart.removeSwimlane(id)
            report.applied += 1
        case .levelResources, .setBaseline, .clearBaseline, .compareBaseline,
             .distributeHorizontally, .distributeVertically, .sortRowsByStart, .removeEmptyRows:
            ctx.pendingCommands.append(operation)
        case .importChart:
            // First on its tab, since it replaces that tab's chart; into a
            // tab the batch just added, that's naturally the case.
            guard ctx.isFresh else {
                report.skipped += 1
                report.problems.append("importChart: must be the first operation on its tab, since it replaces the whole chart; skipped")
                return
            }
            applyImportChart(operation, chart: &ctx.chart, handles: &ctx.handles, report: &report)
            ctx.nextAutoRow = (ctx.chart.items.map(\.row).max() ?? -1) + 1
        case .addSheet, .renameSheet, .duplicateSheet:
            break // handled at the project level
        }
        // A swimlane may have grown, moving what was beneath it down.
        if !ctx.chart.swimlanes.isEmpty {
            ctx.nextAutoRow = max(ctx.nextAutoRow, (ctx.chart.items.map(\.row).max() ?? -1) + 1)
        }
    }

    private static func finish(_ ctx: inout SheetContext, report: inout ApplyReport) {
        var workingChart = ctx.chart
        let workingHandles = ctx.handles
        let pendingParents = ctx.pendingParents
        let pendingAllocations = ctx.pendingAllocations
        let pendingCommands = ctx.pendingCommands
        for pending in pendingAllocations {
            guard workingChart.item(withID: pending.itemID) != nil else { continue }
            var resolved: [UUID] = []
            for ref in pending.refs {
                guard case .success(let resourceID) = workingHandles.resolveResource(ref) else {
                    report.problems.append(describe(workingHandles.resolveResource(ref), context: "resources"))
                    continue
                }
                if !resolved.contains(resourceID) { resolved.append(resourceID) }
            }
            // Set as a whole rather than allocated one at a time: the
            // field means "these are the resources on this task", so
            // anything previously allocated and not named here goes.
            workingChart.deallocateAll(from: pending.itemID)
            for resourceID in resolved.prefix(AILimits.maxResourcesPerItem) {
                workingChart.allocate(resourceID: resourceID, to: pending.itemID)
            }
        }

        for pending in pendingParents {
            guard case .success(let parentID) = workingHandles.resolve(pending.ref) else {
                report.problems.append(describe(workingHandles.resolve(pending.ref), context: "parent"))
                continue
            }
            guard workingChart.item(withID: parentID) != nil,
                  !workingChart.wouldCreateParentCycle(child: pending.itemID, parent: parentID)
            else {
                report.problems.append("parent '\(pending.ref)': would create a cycle, field ignored")
                continue
            }
            workingChart.setParent(parentID, for: pending.itemID)
        }
        // Keeps every derived span consistent after the whole batch —
        // effort-driven task durations first, then the summary rollups
        // built on top of them — mirroring the same normalization, in
        // the same order, that `ContentView.setChart` applies to every
        // other mutation path. Done here as well as there so the
        // project-end extension just below covers the durations this
        // batch actually produced, not the pre-derivation ones.
        workingChart.recomputeEffortDrivenDurations()
        workingChart.recomputeSummarySpans()

        for operation in pendingCommands {
            applyCommand(operation, chart: &workingChart, handles: workingHandles, report: &report)
            // Levelling moves tasks, so the summaries over them are
            // re-rolled before a later setBaseline records them.
            workingChart.recomputeSummarySpans()
        }

        let maxEnd = workingChart.items.map { workingChart.seriesEnd(of: $0) }.max() ?? 0
        workingChart.extendEnd(toCoverDay: maxEnd)
        let maxRow = workingChart.items.map(\.row).max() ?? 0
        workingChart.rowCount = max(workingChart.rowCount, maxRow + 3)

        ctx.chart = workingChart
    }

    // MARK: - Tabs

    /// A `"$n"` handle, a key minted earlier in the batch, or a tab's exact
    /// name (case and surrounding space aside, and only when no other tab
    /// shares it).
    private static func resolveSheet(_ ref: String, project: ChartProject, keys: [String: UUID]) -> Result<UUID, ChartHandleTable.ResolutionError> {
        let trimmed = ref.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.hasPrefix("$"), let index = Int(trimmed.dropFirst()), project.sheets.indices.contains(index - 1) {
            return .success(project.sheets[index - 1].id)
        }
        if let id = keys[trimmed], project.sheet(withID: id) != nil { return .success(id) }
        let matches = project.sheets.filter { $0.name.trimmingCharacters(in: .whitespacesAndNewlines).lowercased() == trimmed.lowercased() }
        if matches.count == 1 { return .success(matches[0].id) }
        return .failure(matches.isEmpty ? .unknownReference(ref) : .ambiguousReference(ref))
    }

    private static func describeSheet(_ ref: String, project: ChartProject, keys: [String: UUID], context: String) -> String {
        if case .failure(.ambiguousReference) = resolveSheet(ref, project: project, keys: keys) {
            return "\(context): ambiguous tab '\(ref)' matches more than one tab"
        }
        return "\(context): unknown tab '\(ref)'"
    }

    private static func cleanSheetName(_ raw: String?) -> String? {
        let trimmed = (raw ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? nil : String(trimmed.prefix(AILimits.maxNameLength))
    }

    /// Adds a tab just after `after` (or after the last one this batch
    /// added), starting on the same dates, as the tab strip's "+" does.
    private static func applyAddSheet(_ operation: ChartOperation, project: inout ChartProject, after: UUID,
                                      keys: inout [String: UUID], report: inout ApplyReport) {
        guard project.sheets.count < AILimits.maxSheets else {
            report.skipped += 1
            report.problems.append("addSheet: the project already has the maximum of \(AILimits.maxSheets) tabs")
            return
        }
        let active = project.activeSheetID
        project.activeSheetID = report.createdSheetIDs.last ?? after
        let id = project.addSheet()
        project.activeSheetID = active
        if let name = cleanSheetName(operation.name) {
            project.renameSheet(id: id, to: name)
        }
        if let key = operation.sheetKey { keys[key] = id }
        report.createdSheetIDs.append(id)
        report.applied += 1
    }

    private static func applyRenameSheet(_ operation: ChartOperation, sheetID: UUID, project: inout ChartProject, report: inout ApplyReport) {
        guard let name = cleanSheetName(operation.name) else {
            report.skipped += 1
            report.problems.append("renameSheet: missing name")
            return
        }
        if project.renameSheet(id: sheetID, to: name) {
            report.applied += 1
        } else {
            report.skipped += 1
            report.problems.append("renameSheet: the tab is already called '\(name)'")
        }
    }

    private static func applyDuplicateSheet(_ operation: ChartOperation, sheetID: UUID, project: inout ChartProject,
                                            keys: inout [String: UUID], report: inout ApplyReport) {
        guard project.sheets.count < AILimits.maxSheets else {
            report.skipped += 1
            report.problems.append("duplicateSheet: the project already has the maximum of \(AILimits.maxSheets) tabs")
            return
        }
        let active = project.activeSheetID
        guard let id = project.duplicateSheet(id: sheetID) else { return }
        project.activeSheetID = active
        if let name = cleanSheetName(operation.name) {
            project.renameSheet(id: id, to: name)
        }
        if let key = operation.sheetKey { keys[key] = id }
        report.createdSheetIDs.append(id)
        report.applied += 1
    }

    // MARK: - addItem

    private static func applyAddItem(
        _ operation: ChartOperation,
        chart: inout ChartModel,
        handles: inout ChartHandleTable,
        nextAutoRow: inout Int,
        pendingParents: inout [(itemID: UUID, ref: String)],
        pendingAllocations: inout [(itemID: UUID, refs: [String])],
        report: inout ApplyReport
    ) {
        guard let kind = resolveKind(operation.kind) else {
            report.skipped += 1
            report.problems.append("addItem: unknown kind '\(operation.kind ?? "nil")'")
            return
        }

        var name = (operation.name ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        if name.isEmpty { name = kind.defaultName }
        if name.count > AILimits.maxNameLength { name = String(name.prefix(AILimits.maxNameLength)) }

        var row: Int
        if let requestedRow = operation.row {
            row = requestedRow.clamped(to: AILimits.rowRange)
        } else {
            row = nextAutoRow.clamped(to: AILimits.rowRange)
            nextAutoRow += 1
        }

        var startDay: Double = 0
        if let explicit = operation.startDay {
            guard explicit.isFinite, let resolved = resolveStartDay(explicit, chart: &chart) else {
                report.skipped += 1
                report.problems.append("addItem '\(name)': startDay out of range or non-finite")
                return
            }
            startDay = resolved
        } else if let dateString = operation.startDate, let date = parseDate(dateString) {
            guard let resolved = resolveStartDay(chart.day(for: date), chart: &chart) else {
                report.skipped += 1
                report.problems.append("addItem '\(name)': startDate out of range")
                return
            }
            startDay = resolved
        }

        let rawDuration: Double = operation.durationDays ?? operation.durationWeeks.map { $0 * 7 } ?? defaultDuration(for: kind)
        guard rawDuration.isFinite else {
            report.skipped += 1
            report.problems.append("addItem '\(name)': non-finite durationDays")
            return
        }
        let durationDays = forcedDuration(rawDuration.clamped(to: AILimits.durationRange), for: kind)

        // Its lane's own row for it, unless the one asked for is in it.
        if operation.lane != nil, kind != .timeBar,
           let id = resolveSwimlane(operation.lane, in: chart, context: "addItem '\(name)'", report: &report),
           operation.row == nil || chart.swimlane(withID: id)?.contains(row) != true {
            row = chart.freeRow(inSwimlane: id) ?? row
        }

        var item = GanttItem(kind: kind, name: name, row: row, startDay: startDay, durationDays: durationDays)
        if let notes = operation.notes {
            item.notes = String(notes.prefix(AILimits.maxNotesLength))
        }
        if let (reference, custom) = colorChoice(operation.color) {
            item.themeColor = reference
            if let custom { item.color = custom }
        }
        if let sizeScale = operation.sizeScale, sizeScale.isFinite {
            item.sizeScale = sizeScale.clamped(to: AILimits.sizeScaleRange)
        }
        if let rotation = operation.rotation, rotation.isFinite {
            item.rotation = rotation.truncatingRemainder(dividingBy: 360)
        }
        if let alignRaw = operation.horizontalTextAlign, let align = HorizontalTextAlign(rawValue: alignRaw) {
            item.horizontalTextAlign = align
        }
        if let alignRaw = operation.verticalTextAlign, let align = VerticalTextAlign(rawValue: alignRaw) {
            item.verticalTextAlign = align
        }
        if let hours = operation.allocatedHours, hours.isFinite {
            item.allocatedHours = resolveAllocatedHours(hours)
        }
        if let shows = operation.showOnTimeline, kind.canShowOnTimeline {
            item.showsOnTimeline = shows
        }
        applyPercentComplete(operation, to: &item, report: &report)
        applyDeadline(operation, to: &item, chart: chart, report: &report)
        applyRepeats(operation, to: &item, report: &report)
        if let locked = operation.locked { item.isLocked = locked }
        if let raw = operation.labelPosition, kind.hasLabelPlacement {
            if let position = LabelPosition(rawValue: raw) {
                item.labelPosition = position == .automatic ? nil : position
            } else {
                report.problems.append("addItem: no label position '\(raw)'; use automatic, inside, beside, before, or hidden")
            }
        }
        item.applyCreationDefaults()
        applyShapeFields(operation, to: &item, theme: chart.theme)

        // A box goes behind what's already there, as from the palette.
        chart.insertNewItem(item)
        chart.rowCount = max(chart.rowCount, row + Int(item.heightRows.rounded(.up)) + 2)
        if let key = operation.key {
            handles.bind(key: key, to: item.id)
        }
        if let parentRef = operation.parent, !parentRef.isEmpty {
            pendingParents.append((item.id, parentRef))
        }
        if let resourceRefs = operation.resources {
            pendingAllocations.append((item.id, resourceRefs))
        }
        report.createdIDs.append(item.id)
        report.applied += 1
    }

    /// `filled`, `heightRows`, `lineWeight`, `gradientColor`, and `gradientAngle`,
    /// each on the kinds it applies to and ignored on the rest (see
    /// docs/spec/boxes.md). The colour goes before the angle, so an angle
    /// that turns a gradient on seeds it from the fill already set, as
    /// `theme` resolves it, since colours aren't resolved until the batch
    /// ends. Returns whether anything was set.
    @discardableResult
    private static func applyShapeFields(_ operation: ChartOperation, to item: inout GanttItem, theme: ChartTheme) -> Bool {
        var changed = false
        if let filled = operation.filled, item.kind == .box {
            item.setFilled(filled)
            changed = true
        }
        if let rows = operation.heightRows, rows.isFinite {
            switch item.kind {
            case .box:
                item.heightRows = rows.rounded().clamped(to: 1...60)
                changed = true
            case .text, .callout, .textBox:
                item.heightRows = rows.clamped(to: 0.3...60)
                changed = true
            default: break
            }
        }
        if let weight = operation.lineWeight, weight.isFinite {
            switch item.kind {
            case .box:
                item.lineWeight = weight.clamped(to: item.minimumBoxOutline...12)
                changed = true
            case .arrow:
                item.lineWeight = weight.clamped(to: 0.5...12)
                changed = true
            default: break
            }
        }
        guard item.kind == .box else { return changed }
        if let raw = operation.gradientColor {
            if raw.trimmingCharacters(in: .whitespacesAndNewlines).lowercased() == "none" {
                item.gradient = nil
                changed = true
            } else if var color = parseColor(raw) {
                color.opacity = 1
                item.gradient = FillGradient(color: color, angle: item.gradient?.angle ?? 90)
                changed = true
            }
        }
        if let angle = operation.gradientAngle, angle.isFinite {
            var gradient = item.gradient ?? FillGradient.seeded(from: theme.resolve(item) ?? item.color)
            gradient.angle = FillGradient.normalized(angle)
            item.gradient = gradient
            changed = true
        }
        return changed
    }

    // MARK: - updateItem

    /// Sets a task's or milestone's percent complete, whole and within
    /// 0-100. A summary's comes from its children, so it's left alone and
    /// the reason reported; a decoration has none, so it's ignored.
    @discardableResult
    private static func applyPercentComplete(_ operation: ChartOperation, to item: inout GanttItem,
                                             report: inout ApplyReport) -> Bool {
        guard let percent = operation.percentComplete, percent.isFinite else { return false }
        if item.kind == .summary {
            report.problems.append("percentComplete: “\(item.name)” is a summary, whose progress comes from its children")
            return false
        }
        guard item.kind == .task || item.kind == .milestone else { return false }
        item.percentComplete = min(100, max(0, percent.rounded()))
        return true
    }

    /// Sets how an item repeats, or stops it. One on a kind that can't, or
    /// that doesn't read as a rule, is left out and reported.
    @discardableResult
    private static func applyRepeats(_ operation: ChartOperation, to item: inout GanttItem, report: inout ApplyReport) -> Bool {
        guard let raw = operation.repeats else { return false }
        guard item.kind.canRepeat else {
            report.problems.append("repeats: “\(item.name)” is a \(item.kind.rawValue), which can't repeat")
            return false
        }
        if ["none", ""].contains(raw.lowercased()) {
            item.recurrence = nil
            return true
        }
        guard let rule = Recurrence(text: raw) else {
            report.problems.append("repeats: '\(raw)' isn't a rule like “every 2 weeks until 2027-03-26” or “every month for 6 times”, or none")
            return false
        }
        item.recurrence = rule
        return true
    }

    /// Sets or removes an item's deadline. One on a kind that has no
    /// finish, or that isn't a usable date, is left out and reported.
    @discardableResult
    private static func applyDeadline(_ operation: ChartOperation, to item: inout GanttItem, chart: ChartModel,
                                      report: inout ApplyReport) -> Bool {
        guard let raw = operation.deadline else { return false }
        guard item.kind.canHaveDeadline else {
            report.problems.append("deadline: “\(item.name)” is a \(item.kind.rawValue), which can't have one")
            return false
        }
        if ["none", ""].contains(raw.lowercased()) {
            item.deadline = nil
            return true
        }
        guard let date = parseDate(raw), abs(chart.day(for: date)) <= AILimits.maxStartDayMagnitude else {
            report.problems.append("deadline: '\(raw)' isn't a date as yyyy-MM-dd, or none")
            return false
        }
        item.deadline = Calendar.current.startOfDay(for: date)
        return true
    }

    private static func applyUpdateItem(
        _ operation: ChartOperation,
        chart: inout ChartModel,
        handles: ChartHandleTable,
        pendingParents: inout [(itemID: UUID, ref: String)],
        pendingAllocations: inout [(itemID: UUID, refs: [String])],
        report: inout ApplyReport
    ) {
        guard let ref = operation.ref else {
            report.skipped += 1
            report.problems.append("updateItem: missing ref")
            return
        }
        guard case .success(let id) = handles.resolve(ref) else {
            report.skipped += 1
            report.problems.append(describe(handles.resolve(ref), context: "updateItem"))
            return
        }
        guard let index = chart.items.firstIndex(where: { $0.id == id }) else {
            report.skipped += 1
            report.problems.append("updateItem '\(ref)': item no longer exists")
            return
        }

        let previousStartDay = chart.items[index].startDay
        let previousEndDay = chart.items[index].endDay
        var changed = false

        if let kindRaw = operation.kind {
            if let kind = resolveKind(kindRaw) {
                chart.items[index].kind = kind
                changed = true
            } else {
                report.problems.append("updateItem '\(ref)': unknown kind '\(kindRaw)', field ignored")
            }
        }
        if let name = operation.name {
            let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
            if !trimmed.isEmpty {
                chart.items[index].name = String(trimmed.prefix(AILimits.maxNameLength))
                changed = true
            }
        }
        if let row = operation.row {
            chart.items[index].row = row.clamped(to: AILimits.rowRange)
            changed = true
        }
        if operation.lane != nil,
           let lane = resolveSwimlane(operation.lane, in: chart, context: "updateItem '\(ref)'", report: &report),
           chart.move(id, toSwimlane: lane) {
            changed = true
        }
        if let explicit = operation.startDay, explicit.isFinite {
            if let resolved = resolveStartDay(explicit, chart: &chart) {
                chart.items[index].startDay = resolved
                changed = true
            } else {
                report.problems.append("updateItem '\(ref)': startDay out of range, field ignored")
            }
        } else if let dateString = operation.startDate, let date = parseDate(dateString) {
            if let resolved = resolveStartDay(chart.day(for: date), chart: &chart) {
                chart.items[index].startDay = resolved
                changed = true
            } else {
                report.problems.append("updateItem '\(ref)': startDate out of range, field ignored")
            }
        }
        if let rawDuration = operation.durationDays ?? operation.durationWeeks.map({ $0 * 7 }), rawDuration.isFinite {
            let duration = forcedDuration(rawDuration.clamped(to: AILimits.durationRange), for: chart.items[index].kind)
            chart.items[index].durationDays = duration
            // On a task with resources (or given them here), days are working days.
            let allocated = !chart.items[index].resourceIDs.isEmpty || !(operation.resources ?? []).isEmpty
            if chart.items[index].kind == .task, allocated, chart.items[index].allocatedHours == nil {
                chart.items[index].workDays = max(1, Int(duration.rounded()))
            }
            changed = true
        }
        if let notes = operation.notes {
            chart.items[index].notes = String(notes.prefix(AILimits.maxNotesLength))
            changed = true
        }
        if let (reference, custom) = colorChoice(operation.color) {
            chart.setColor(reference, custom: custom, for: chart.items[index].id)
            changed = true
        }
        if let sizeScale = operation.sizeScale, sizeScale.isFinite {
            chart.items[index].sizeScale = sizeScale.clamped(to: AILimits.sizeScaleRange)
            changed = true
        }
        if let rotation = operation.rotation, rotation.isFinite {
            chart.items[index].rotation = rotation.truncatingRemainder(dividingBy: 360)
            changed = true
        }
        if let alignRaw = operation.horizontalTextAlign, let align = HorizontalTextAlign(rawValue: alignRaw) {
            chart.items[index].horizontalTextAlign = align
            changed = true
        }
        if let alignRaw = operation.verticalTextAlign, let align = VerticalTextAlign(rawValue: alignRaw) {
            chart.items[index].verticalTextAlign = align
            changed = true
        }
        if applyShapeFields(operation, to: &chart.items[index], theme: chart.theme) {
            changed = true
        }
        if let parentRef = operation.parent {
            if parentRef.isEmpty {
                chart.setParent(nil, for: id)
            } else {
                pendingParents.append((id, parentRef))
            }
            changed = true
        }
        if let hours = operation.allocatedHours, hours.isFinite {
            chart.items[index].allocatedHours = resolveAllocatedHours(hours)
            changed = true
        }
        if let shows = operation.showOnTimeline, chart.items[index].kind.canShowOnTimeline {
            chart.items[index].showsOnTimeline = shows
            changed = true
        }
        if applyPercentComplete(operation, to: &chart.items[index], report: &report) { changed = true }
        if applyDeadline(operation, to: &chart.items[index], chart: chart, report: &report) { changed = true }
        if applyRepeats(operation, to: &chart.items[index], report: &report) { changed = true }
        if let locked = operation.locked {
            chart.items[index].isLocked = locked
            changed = true
        }
        if let raw = operation.labelPosition, chart.items[index].kind.hasLabelPlacement {
            if let position = LabelPosition(rawValue: raw) {
                chart.items[index].labelPosition = position == .automatic ? nil : position
                changed = true
            } else {
                report.problems.append("updateItem: no label position '\(raw)'; use automatic, inside, beside, before, or hidden")
            }
        }
        if let resourceRefs = operation.resources {
            pendingAllocations.append((id, resourceRefs))
            changed = true
        }

        // The single place the scheduling rule is honoured: a combined
        // start+duration change must be reconciled through one call to
        // rescheduleAfterMove (which both clamps against predecessors and
        // propagates the resulting movement), not propagateShift
        // alone — see ChartModel.rescheduleAfterMove's doc comment.
        chart.rescheduleAfterMove(of: id, previousStartDay: previousStartDay, previousEndDay: previousEndDay)

        if changed {
            report.applied += 1
        } else {
            report.skipped += 1
            report.problems.append("updateItem '\(ref)': no recognized fields to apply")
        }
    }

    // MARK: - deleteItem

    private static func applyDeleteItem(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, report: inout ApplyReport) {
        guard let ref = operation.ref else {
            report.skipped += 1
            report.problems.append("deleteItem: missing ref")
            return
        }
        switch handles.resolve(ref) {
        case .failure(let error):
            report.skipped += 1
            report.problems.append(describe(.failure(error), context: "deleteItem"))
        case .success(let id):
            guard chart.item(withID: id) != nil else {
                report.skipped += 1
                report.problems.append("deleteItem '\(ref)': item no longer exists")
                return
            }
            chart.removeItem(id: id)
            report.destructiveCount += 1
            report.applied += 1
        }
    }

    // MARK: - Chart commands

    /// Runs levelling, baselining, or layout tidying through the same
    /// `ChartCommand` the menu bar uses. An `items` list that resolves to
    /// nothing skips the command rather than falling back to the whole
    /// chart, which would be a much bigger edit than was asked for.
    /// Distributing needs its items named, and sorting rows and removing
    /// empty rows always act on the whole chart, as the menu's do.
    private static func applyCommand(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, report: inout ApplyReport) {
        let label = operation.op.rawValue
        let distributes = operation.op == .distributeHorizontally || operation.op == .distributeVertically
        if distributes, (operation.items?.count ?? 0) < 3 {
            report.skipped += 1
            report.problems.append("\(label): needs three or more items in \"items\"; skipped")
            return
        }
        var scope: Set<UUID>?
        if let refs = operation.items, operation.op != .sortRowsByStart, operation.op != .removeEmptyRows {
            var resolved = Set<UUID>()
            for ref in refs {
                guard case .success(let id) = handles.resolve(ref), chart.item(withID: id) != nil else {
                    report.problems.append(describe(handles.resolve(ref), context: label))
                    continue
                }
                resolved.insert(id)
            }
            guard !resolved.isEmpty else {
                report.skipped += 1
                report.problems.append("\(label): none of the named items exist; skipped rather than applied to the whole chart")
                return
            }
            scope = resolved
        }

        // A name picks out one of the chart's baselines; without one, it's
        // the baseline compared.
        let name = operation.name.map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.flatMap { $0.isEmpty ? nil : $0 }
        let named = name.flatMap(chart.baseline(named:))
        if operation.op == .clearBaseline || operation.op == .compareBaseline, named == nil, name != nil || operation.op == .compareBaseline {
            report.skipped += 1
            report.problems.append(name.map { "\(label): no baseline called '\($0)'" } ?? "compareBaseline: missing name")
            return
        }
        if operation.op == .clearBaseline, scope != nil, let named, !named.isCompared {
            report.skipped += 1
            report.problems.append("clearBaseline: only the baseline compared can be cleared for some items; compare '\(named.name)' first")
            return
        }
        if operation.op == .setBaseline, let name {
            if let named {
                // Updating one compares against it, as setting one always has.
                chart.compareBaseline(named.id)
            } else if chart.allBaselines.count >= AILimits.maxBaselines {
                report.skipped += 1
                report.problems.append("setBaseline '\(name)': the chart already has the maximum of \(AILimits.maxBaselines)")
                return
            }
        }

        let command: ChartCommand = switch operation.op {
        case .setBaseline where name != nil && named == nil: .addBaseline(name: name, scope: scope)
        case .compareBaseline: .compareBaseline(named?.id ?? ChartModel.onlyBaselineID)
        case .clearBaseline where named != nil && scope == nil: .deleteBaseline(named?.id ?? ChartModel.onlyBaselineID)
        case .levelResources: .levelResources(scope: scope)
        case .setBaseline: .setBaseline(scope: scope)
        case .distributeHorizontally: .distributeHorizontally(scope ?? [])
        case .distributeVertically: .distributeVertically(scope ?? [])
        case .sortRowsByStart: .sortRowsByStart
        case .removeEmptyRows: .removeEmptyRows
        default: .clearBaseline(scope: scope)
        }
        guard let result = command.run(on: chart) else {
            report.skipped += 1
            switch operation.op {
            case .levelResources:
                report.problems.append("levelResources: nothing needed moving; no allocated task in scope is double-booked or waiting on a free resource")
            case .setBaseline:
                report.problems.append("setBaseline: nothing in scope can carry a baseline (only tasks, milestones, and summaries can)")
            case .compareBaseline:
                report.problems.append("compareBaseline: the chart is already compared with '\(name ?? "")'")
            case .distributeHorizontally:
                report.problems.append("distributeHorizontally: nothing moved; fewer than three of the items can move in time (summaries and separators can't), or they're already evenly spaced")
            case .distributeVertically:
                report.problems.append("distributeVertically: nothing moved; fewer than three of the items have a row (time bars don't), or they're already evenly spaced")
            case .sortRowsByStart:
                report.problems.append("sortRowsByStart: the rows are already in start order")
            case .removeEmptyRows:
                report.problems.append("removeEmptyRows: there are no empty rows to remove")
            default:
                report.problems.append("clearBaseline: nothing in scope has a baseline to clear")
            }
            return
        }
        chart = result.chart
        if let unresolved = result.leveling?.unresolvedItemIDs, !unresolved.isEmpty {
            report.problems.append("levelResources: \(unresolved.count) task(s) are still double-booked; no free slot was found for them")
        }
        report.applied += 1
    }

    /// Replaces the chart with a CSV or MSPDI plan given inline, through
    /// the same `ChartCommand` File ▸ Import… uses. Every item the chart
    /// held counts toward the destructive-change confirmation, so
    /// replacing anything but an empty chart is asked about first — as
    /// the GUI import does. The handle table is rebuilt from the
    /// imported chart, so later operations in the batch can name its
    /// items.
    private static func applyImportChart(_ operation: ChartOperation, chart: inout ChartModel, handles: inout ChartHandleTable, report: inout ApplyReport) {
        guard let content = operation.content, !content.isEmpty else {
            report.skipped += 1
            report.problems.append("importChart: missing content")
            return
        }
        guard content.count <= AILimits.maxImportLength else {
            report.skipped += 1
            report.problems.append("importChart: content exceeds \(AILimits.maxImportLength) characters")
            return
        }
        guard let format = resolveInterchangeFormat(operation.format) else {
            report.skipped += 1
            report.problems.append("importChart: unknown format '\(operation.format ?? "nil")'; expected csv or mspdi")
            return
        }
        let imported: ChartModel
        do {
            imported = try ChartInterchange.decode(Data(content.utf8), format: format)
        } catch {
            report.skipped += 1
            report.problems.append("importChart: \(error.localizedDescription)")
            return
        }
        guard let result = ChartCommand.importChart(imported).run(on: chart) else {
            report.skipped += 1
            report.problems.append("importChart: the imported plan is identical to the current chart")
            return
        }
        report.destructiveCount += chart.items.count
        report.replacesChart = !chart.items.isEmpty || !chart.resources.isEmpty
        chart = result.chart
        handles = ChartHandleTable(chart: chart)
        report.createdIDs.append(contentsOf: chart.items.map(\.id))
        report.applied += 1
    }

    private static func resolveInterchangeFormat(_ raw: String?) -> ChartInterchangeFormat? {
        switch raw?.trimmingCharacters(in: .whitespacesAndNewlines).lowercased() {
        case "csv": .csv
        case "mspdi", "xml", "msproject", "ms project", "microsoft project": .mspdi
        default: nil
        }
    }

    // MARK: - addDependency / removeDependency

    private static func applyAddDependency(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, report: inout ApplyReport) {
        guard let fromRef = operation.from, let toRef = operation.to else {
            report.skipped += 1
            report.problems.append("addDependency: missing from/to")
            return
        }
        guard case .success(let fromID) = handles.resolve(fromRef) else {
            report.skipped += 1
            report.problems.append(describe(handles.resolve(fromRef), context: "addDependency"))
            return
        }
        guard case .success(let toID) = handles.resolve(toRef) else {
            report.skipped += 1
            report.problems.append(describe(handles.resolve(toRef), context: "addDependency"))
            return
        }
        var type: DependencyType?
        if let rawType = operation.type {
            if let resolved = resolveDependencyType(rawType) {
                type = resolved
            } else {
                report.problems.append("addDependency '\(fromRef)'→'\(toRef)': unknown type '\(rawType)', treated as finishToStart")
            }
        }
        // Linking a pair that's already linked changes that link, which is
        // how a lag is set on an existing relationship.
        if let existing = chart.dependencies.first(where: { $0.fromID == fromID && $0.toID == toID }) {
            guard type != nil || operation.lagDays != nil else {
                report.skipped += 1
                report.problems.append("addDependency '\(fromRef)'→'\(toRef)' rejected: already linked")
                return
            }
            if let type { chart.setDependencyType(type, for: existing.id) }
            if let lagDays = operation.lagDays { chart.setDependencyLag(Int(lagDays.rounded()), for: existing.id) }
            report.applied += 1
            return
        }
        let before = chart.dependencies.count
        chart.addDependency(from: fromID, to: toID, type: type ?? .finishToStart)
        if chart.dependencies.count == before {
            report.skipped += 1
            report.problems.append("addDependency '\(fromRef)'→'\(toRef)' rejected: not connectable, already linked, or would create a cycle")
        } else {
            // A lag places the successor that many working days on.
            if let lagDays = operation.lagDays, let added = chart.dependencies.last {
                chart.setDependencyLag(Int(lagDays.rounded()), for: added.id)
            }
            report.applied += 1
        }
    }

    private static func applyRemoveDependency(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, report: inout ApplyReport) {
        guard let fromRef = operation.from, let toRef = operation.to else {
            report.skipped += 1
            report.problems.append("removeDependency: missing from/to")
            return
        }
        guard case .success(let fromID) = handles.resolve(fromRef), case .success(let toID) = handles.resolve(toRef) else {
            report.skipped += 1
            report.problems.append("removeDependency: unknown reference")
            return
        }
        guard let dependency = chart.dependencies.first(where: { $0.fromID == fromID && $0.toID == toID }) else {
            report.skipped += 1
            report.problems.append("removeDependency '\(fromRef)'→'\(toRef)': no such dependency")
            return
        }
        chart.removeDependency(id: dependency.id)
        report.applied += 1
    }

    // MARK: - Resources

    // MARK: - Markers

    /// Defines a marker, or reuses the chart's own when one already has the
    /// name, as the assistant reuses resources: two "Risk" markers would
    /// split one judgement across two legends.
    private static func applyAddMarker(_ operation: ChartOperation, chart: inout ChartModel, handles: inout ChartHandleTable, report: inout ApplyReport) {
        let name = String((operation.name ?? "").trimmingCharacters(in: .whitespacesAndNewlines).prefix(AILimits.maxNameLength))
        if !name.isEmpty, case .success(let existing) = handles.resolveMarker(name), chart.marker(withID: existing) != nil {
            if let key = operation.markerKey { handles.bindMarker(key: key, to: existing) }
            report.applied += 1
            return
        }
        guard chart.markers.count < AILimits.maxMarkers else {
            report.skipped += 1
            report.problems.append("addMarker: the chart already has the maximum of \(AILimits.maxMarkers) markers")
            return
        }
        let kind: MarkerKind = MarkerKind(rawValue: operation.markerKind?.lowercased() ?? "")
            ?? ((operation.levels?.isEmpty == false) ? .level : .flag)
        let id = chart.addMarker(kind: kind, name: name.isEmpty ? nil : name)
        if var definition = chart.marker(withID: id) {
            applyMarkerFields(operation, to: &definition, report: &report, context: "addMarker '\(definition.name)'")
            chart.updateMarker(definition)
        }
        if let key = operation.markerKey { handles.bindMarker(key: key, to: id) }
        report.applied += 1
    }

    private static func applyUpdateMarker(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, report: inout ApplyReport) {
        guard let (id, ref) = resolveMarker(operation, handles: handles, context: "updateMarker", acceptingRef: true, report: &report),
              var definition = chart.marker(withID: id) else { return }
        let before = definition
        if let name = operation.name?.trimmingCharacters(in: .whitespacesAndNewlines), !name.isEmpty {
            definition.name = String(name.prefix(AILimits.maxNameLength))
        }
        if let kind = operation.markerKind.flatMap({ MarkerKind(rawValue: $0.lowercased()) }) {
            definition.kind = kind
            if kind == .level, definition.levels.isEmpty { definition.levels = MarkerDefinition.defaultLevels }
        }
        applyMarkerFields(operation, to: &definition, report: &report, context: "updateMarker '\(ref)'")
        guard definition != before else {
            report.skipped += 1
            report.problems.append("updateMarker '\(ref)': no recognized fields to apply")
            return
        }
        chart.updateMarker(definition)
        report.applied += 1
    }

    private static func applyDeleteMarker(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, report: inout ApplyReport) {
        guard let (id, _) = resolveMarker(operation, handles: handles, context: "deleteMarker", acceptingRef: true, report: &report) else { return }
        chart.removeMarker(id: id)
        report.applied += 1
    }

    // MARK: - Swimlanes

    /// The lane a name or id means, or nil with the reason reported.
    private static func resolveSwimlane(_ ref: String?, in chart: ChartModel, context: String, report: inout ApplyReport) -> UUID? {
        let ref = (ref ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        if let id = UUID(uuidString: ref), chart.swimlane(withID: id) != nil { return id }
        let named = chart.swimlanes.filter { $0.name.trimmingCharacters(in: .whitespaces).lowercased() == ref.lowercased() }
        if named.count == 1 { return named[0].id }
        report.problems.append(ref.isEmpty ? "\(context): missing lane"
            : named.isEmpty ? "\(context): no swimlane called '\(ref)'"
            : "\(context): more than one swimlane is called '\(ref)'; use its id")
        return nil
    }

    private static func applyAddSwimlane(_ operation: ChartOperation, chart: inout ChartModel, report: inout ApplyReport) {
        func skip(_ why: String) {
            report.skipped += 1
            report.problems.append("addSwimlane: \(why)")
        }
        let name = String((operation.name ?? "").trimmingCharacters(in: .whitespacesAndNewlines).prefix(AILimits.maxNameLength))
        guard !chart.swimlanes.contains(where: { $0.name.lowercased() == name.lowercased() }) else {
            return skip("there's already one called '\(name)'")
        }
        guard chart.swimlanes.count < AILimits.maxSwimlanes else {
            return skip("the chart already has the maximum of \(AILimits.maxSwimlanes)")
        }
        guard let id = chart.addSwimlane(named: name.isEmpty ? nil : name, row: operation.row?.clamped(to: AILimits.rowRange),
                                         rows: (operation.rows ?? Swimlane.newRows).clamped(to: 1...Swimlane.maxRows)) else {
            return skip("some of those rows are in another swimlane already; two can't overlap")
        }
        if let (reference, custom) = colorChoice(operation.color) { chart.setSwimlaneColor(reference, custom: custom, for: id) }
        report.applied += 1
    }

    private static func applyUpdateSwimlane(_ operation: ChartOperation, chart: inout ChartModel, report: inout ApplyReport) {
        guard let id = resolveSwimlane(operation.lane, in: chart, context: "updateSwimlane", report: &report) else {
            report.skipped += 1
            return
        }
        let before = chart
        if let name = operation.name { chart.renameSwimlane(id, to: String(name.prefix(AILimits.maxNameLength))) }
        if let (reference, custom) = colorChoice(operation.color) { chart.setSwimlaneColor(reference, custom: custom, for: id) }
        if let rows = operation.rows { chart.resizeSwimlane(id, toRows: rows.clamped(to: 1...Swimlane.maxRows)) }
        if let place = operation.position { chart.moveSwimlane(id, to: place.clamped(to: 1...AILimits.maxSwimlanes) - 1) }
        guard chart != before else {
            report.skipped += 1
            report.problems.append("updateSwimlane '\(operation.lane ?? "")': nothing to change")
            return
        }
        report.applied += 1
    }

    // MARK: - Working time

    /// Replaces the chart's holidays; a date that isn't one is reported and
    /// the rest applied.
    private static func applySetHolidays(_ operation: ChartOperation, chart: inout ChartModel, report: inout ApplyReport) {
        guard let values = operation.holidays else {
            report.skipped += 1
            report.problems.append("setHolidays: needs holidays, a list of {date, name}; an empty list clears them")
            return
        }
        var byDay: [String: Holiday] = [:]
        for value in values {
            guard let date = Holiday.parse(value.date.trimmingCharacters(in: .whitespaces)) else {
                report.problems.append("setHolidays: '\(value.date)' isn't a yyyy-MM-dd date, so it was left out")
                continue
            }
            let holiday = Holiday(date: date, name: (value.name ?? "").trimmingCharacters(in: .whitespacesAndNewlines))
            byDay[holiday.dayString] = holiday
        }
        chart.holidays = byDay.values.sorted { $0.date < $1.date }
        report.applied += 1
    }

    // MARK: - Themes

    /// A built-in or saved theme, the current one adjusted, or both.
    /// Custom colours stay unless `restyle` says otherwise.
    private static func applySetTheme(_ operation: ChartOperation, chart: inout ChartModel, savedThemes: [ChartTheme],
                                      report: inout ApplyReport) {
        var theme = chart.theme
        if let name = operation.theme {
            // A saved theme's name never equals a built-in's, so an exact saved
            // name goes first: "Classic 2" is a saved theme, not Classic.
            guard let chosen = ThemeLibrary.theme(named: name, in: savedThemes) ?? ChartTheme.builtIn(named: name) else {
                report.skipped += 1
                let names = (ChartTheme.builtIn + savedThemes).map(\.name).joined(separator: ", ")
                report.problems.append("setTheme: no theme named '\(name)'; the themes are \(names)")
                return
            }
            theme = chosen
        }
        if let settings = operation.themeSettings {
            let before = theme
            applyThemeSettings(settings, to: &theme, report: &report)
            if theme != before { theme.isModified = true }
        }
        chart.applyTheme(theme, restyleCustom: operation.restyle ?? false)
        report.applied += 1
    }

    /// Colours the chart by a rule, or stops (see `ColorRule`).
    private static func applySetColorRule(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable,
                                          report: inout ApplyReport) {
        let name = (operation.rule ?? "").lowercased().filter(\.isLetter)
        let rule: ColorRule?
        switch name {
        case "none", "": rule = nil
        case "phase": rule = .phase
        case "resource": rule = .resource
        case "status": rule = .status
        case "criticalpath", "critical": rule = .criticalPath
        case "marker":
            guard let (id, _) = resolveMarker(operation, handles: handles, context: "setColorRule", report: &report) else { return }
            rule = .marker(id)
        default:
            report.skipped += 1
            report.problems.append("setColorRule: no rule '\(operation.rule ?? "")'; the rules are phase, resource, status, criticalPath, marker, and none")
            return
        }
        chart.setColorRule(rule, restyleCustom: operation.restyle ?? false)
        report.applied += 1
    }

    /// The title block, slide frame, and label defaults (see `PageSettings`).
    /// Each field given is set; the rest are left as they are.
    private static func applySetPage(_ operation: ChartOperation, chart: inout ChartModel, report: inout ApplyReport) {
        var page = chart.page
        func invalid(_ field: String, _ value: String, _ allowed: String) {
            report.problems.append("setPage: no \(field) '\(value)'; use \(allowed)")
        }
        if let shows = operation.showTitleBlock { page.showsTitleBlock = shows }
        if let title = operation.title {
            let trimmed = title.trimmingCharacters(in: .whitespacesAndNewlines)
            page.title = trimmed.isEmpty ? nil : trimmed
        }
        if let subtitle = operation.subtitle { page.subtitle = subtitle.trimmingCharacters(in: .whitespacesAndNewlines) }
        if let raw = operation.titleDate {
            if let date = TitleDate(rawValue: raw) { page.date = date } else { invalid("titleDate", raw, "none, today, or fixed") }
        }
        if let raw = operation.titleDateValue {
            if let date = parseDate(raw) {
                page.fixedDate = date
                if operation.titleDate == nil { page.date = .fixed }
            } else {
                invalid("titleDateValue", raw, "yyyy-MM-dd")
            }
        }
        if let raw = operation.slideFrame {
            if let frame = SlideFrame(rawValue: raw) { page.slideFrame = frame } else { invalid("slideFrame", raw, "none, widescreen, or standard") }
        }
        if let raw = operation.labelPosition {
            if let position = LabelPosition(rawValue: raw) {
                page.labelPosition = position
            } else {
                invalid("labelPosition", raw, "automatic, inside, beside, before, or hidden")
            }
        }
        if let shows = operation.showLabelColumn { page.showsLabelColumn = shows }
        if let width = operation.labelColumnWidth, width.isFinite {
            page.labelColumnWidth = width <= 0 ? nil : LabelColumnLayout.clampedWidth(width)
        }
        if let shows = operation.labelShowsDates { page.labelShowsDates = shows }
        if let shows = operation.labelShowsDuration { page.labelShowsDuration = shows }
        if let shows = operation.labelShowsProgress { page.labelShowsProgress = shows }
        if let hides = operation.hideWeekends { page.hidesWeekends = hides }
        if let raw = operation.weekLabels {
            if let labels = WeekLabels(rawValue: raw) { page.weekLabels = labels } else { invalid("weekLabels", raw, "date or number") }
        }
        if let value = operation.fiscalYearStart {
            if let month = value.month {
                page.fiscalYearStartMonth = month
            } else {
                invalid("fiscalYearStart", value.raw, "a month, 1 to 12 or its name")
            }
        }
        guard page != chart.page else {
            report.skipped += 1
            report.problems.append("setPage: nothing to change")
            return
        }
        chart.page = page
        report.applied += 1
    }

    private static func applyThemeSettings(_ settings: ThemeSettings, to theme: inout ChartTheme, report: inout ApplyReport) {
        func color(_ raw: String?, _ field: String) -> ItemColor? {
            guard let raw else { return nil }
            if let parsed = parseColor(raw) { return parsed }
            report.problems.append("setTheme: \(field) '\(raw)' isn't a colour")
            return nil
        }
        /// A page colour, where "default" hands it back to the platform.
        func pageColor(_ raw: String?, _ field: String, _ path: WritableKeyPath<ChartTheme, ItemColor?>) {
            guard let raw else { return }
            if raw.trimmingCharacters(in: .whitespaces).lowercased() == "default" {
                theme[keyPath: path] = nil
            } else if let parsed = color(raw, field) {
                theme[keyPath: path] = parsed
            }
        }
        func choice<T: RawRepresentable>(_ raw: String?, _ field: String, _ path: WritableKeyPath<ChartTheme, T>)
            where T.RawValue == String, T: CaseIterable {
            guard let raw else { return }
            let key = raw.lowercased().filter { $0.isLetter }
            if let value = T.allCases.first(where: { $0.rawValue.lowercased() == key }) {
                theme[keyPath: path] = value
            } else {
                report.problems.append("setTheme: \(field) '\(raw)' should be one of \(T.allCases.map(\.rawValue).joined(separator: ", "))")
            }
        }
        if let palette = settings.palette {
            for (slot, raw) in palette.prefix(ChartTheme.paletteSize).enumerated() {
                if let parsed = color(raw, "palette") { theme.palette[slot] = parsed }
            }
        }
        for (rawKind, raw) in settings.kindColors ?? [:] {
            guard let kind = PrimitiveKind(rawValue: rawKind) else {
                report.problems.append("setTheme: kindColors names '\(rawKind)', which isn't a kind")
                continue
            }
            if let parsed = color(raw, "kindColors.\(rawKind)") { theme.kindColors[kind] = parsed }
        }
        if let font = settings.font {
            let trimmed = font.trimmingCharacters(in: .whitespaces)
            theme.fontFamily = trimmed.isEmpty || trimmed.lowercased() == "system" ? nil : trimmed
        }
        if let scale = settings.textScale, scale.isFinite { theme.textScale = min(2, max(0.5, scale)) }
        if let height = settings.barHeight, height.isFinite { theme.barHeight = min(1, max(0.4, height)) }
        if let width = settings.linkWidth, width.isFinite { theme.linkWidth = min(4, max(0.5, width)) }
        if let strength = settings.gridStrength, strength.isFinite { theme.gridStrength = min(2, max(0, strength)) }
        choice(settings.barCorners, "barCorners", \.barCorners)
        choice(settings.progressStyle, "progressStyle", \.progressStyle)
        choice(settings.milestoneShape, "milestoneShape", \.milestoneShape)
        choice(settings.summaryStyle, "summaryStyle", \.summaryStyle)
        choice(settings.linkCorners, "linkCorners", \.linkCorners)
        pageColor(settings.linkColor, "linkColor", \.linkColor)
        pageColor(settings.pageBackground, "pageBackground", \.pageBackground)
        pageColor(settings.gridColor, "gridColor", \.gridColor)
        pageColor(settings.weekendColor, "weekendColor", \.weekendColor)
        pageColor(settings.headerBackground, "headerBackground", \.headerBackground)
        pageColor(settings.headerText, "headerText", \.headerText)
        pageColor(settings.todayLine, "todayLine", \.todayLine)
        pageColor(settings.secondaryText, "secondaryText", \.secondaryText)
    }

    /// `addMarker`'s and `updateMarker`'s shared fields: levels, the drop
    /// level, glyph, colour, and meaning.
    private static func applyMarkerFields(_ operation: ChartOperation, to definition: inout MarkerDefinition, report: inout ApplyReport, context: String) {
        if let raw = operation.levels {
            let levels = raw.map { String($0.trimmingCharacters(in: .whitespacesAndNewlines).prefix(AILimits.maxNameLength)) }
                .filter { !$0.isEmpty }
            if MarkerDefinition.levelCountRange.contains(levels.count) {
                definition.kind = .level
                definition.levels = levels
                definition.dropLevel = levels.count / 2
            } else {
                report.problems.append("\(context): levels needs \(MarkerDefinition.levelCountRange.lowerBound) to \(MarkerDefinition.levelCountRange.upperBound) names; kept \(definition.levels.isEmpty ? "none" : definition.levels.joined(separator: " / "))")
            }
        }
        if let raw = operation.dropLevel {
            if let level = resolveLevel(raw, in: definition) { definition.dropLevel = level }
            else { report.problems.append("\(context): dropLevel '\(raw)' isn't one of its levels") }
        }
        if let raw = operation.glyph {
            if let glyph = MarkerGlyph(rawValue: raw.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()) {
                definition.glyph = glyph
            } else {
                report.problems.append("\(context): unknown glyph '\(raw)' (one of \(MarkerGlyph.allCases.map(\.rawValue).joined(separator: ", ")))")
            }
        }
        if let color = parseColor(operation.color) { definition.color = color }
        if let description = operation.description {
            definition.description = String(description.prefix(AILimits.maxNotesLength))
        }
    }

    /// Puts a marker on items, or takes it off, as the assistant. A value
    /// must say why, and a value the person set is left alone unless the
    /// batch says the person asked for it to change.
    private static func applySetMarker(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, set: Bool, report: inout ApplyReport) {
        let name = set ? "setMarker" : "clearMarker"
        guard let (markerID, _) = resolveMarker(operation, handles: handles, context: name, report: &report),
              let definition = chart.marker(withID: markerID) else { return }
        let refs = operation.items ?? operation.ref.map { [$0] } ?? []
        guard !refs.isEmpty else {
            report.skipped += 1
            report.problems.append("\(name) '\(definition.name)': missing ref or items")
            return
        }
        var level: Int? = nil
        let note = (operation.note ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        if set {
            guard !note.isEmpty else {
                report.skipped += 1
                report.problems.append("setMarker '\(definition.name)': a note saying why is required, so the reading can be checked; skipped")
                return
            }
            if definition.kind == .level {
                if let raw = operation.level {
                    guard let resolved = resolveLevel(raw, in: definition) else {
                        report.skipped += 1
                        report.problems.append("setMarker '\(definition.name)': level '\(raw)' isn't one of \(definition.levels.joined(separator: " / "))")
                        return
                    }
                    level = resolved
                } else {
                    level = definition.dropLevel
                }
            }
        }
        var targets: Set<UUID> = []
        for ref in refs {
            guard case .success(let id) = handles.resolve(ref), let item = chart.item(withID: id) else {
                report.problems.append(describe(handles.resolve(ref), context: name))
                continue
            }
            guard ChartModel.canCarryMarkers(item.kind) else {
                report.problems.append("\(name) '\(ref)': only tasks, milestones, and summaries carry markers")
                continue
            }
            if let existing = item.markers.first(where: { $0.markerID == markerID }), existing.setBy == .person,
               operation.overridePerson != true {
                report.problems.append("\(name) '\(item.name)': the person set \(definition.describe(existing)) there; left as it is. Say so in your reply, and only change it if they ask")
                continue
            }
            targets.insert(id)
        }
        let changed = set ? chart.setMarker(markerID, on: targets, level: level, note: String(note.prefix(AILimits.maxNotesLength)), setBy: .assistant)
                          : chart.clearMarker(markerID, from: targets)
        if changed || !targets.isEmpty {
            report.applied += 1
        } else {
            report.skipped += 1
        }
    }

    /// The operation's marker. `updateMarker` and `deleteMarker` act on a
    /// marker alone, so they also accept it as `ref`; `setMarker` and
    /// `clearMarker` use `ref` for the item.
    private static func resolveMarker(_ operation: ChartOperation, handles: ChartHandleTable, context: String,
                                      acceptingRef: Bool = false, report: inout ApplyReport) -> (UUID, String)? {
        guard let ref = operation.marker ?? (acceptingRef ? operation.ref : nil) else {
            report.skipped += 1
            report.problems.append("\(context): missing marker")
            return nil
        }
        switch handles.resolveMarker(ref) {
        case .success(let id): return (id, ref)
        case .failure(.ambiguousReference):
            report.skipped += 1
            report.problems.append("\(context): '\(ref)' names more than one marker; use its %n handle")
        case .failure(.unknownReference):
            report.skipped += 1
            report.problems.append("\(context): no marker '\(ref)'")
        }
        return nil
    }

    /// A level by name (any case), or as a number counting from 1.
    private static func resolveLevel(_ raw: String, in definition: MarkerDefinition) -> Int? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if let index = definition.levels.firstIndex(where: { $0.caseInsensitiveCompare(trimmed) == .orderedSame }) { return index }
        if let number = Int(trimmed), definition.levels.indices.contains(number - 1) { return number - 1 }
        return nil
    }

    private static func applyAddResource(_ operation: ChartOperation, chart: inout ChartModel, handles: inout ChartHandleTable, report: inout ApplyReport) {
        guard chart.resources.count < AILimits.maxResources else {
            report.skipped += 1
            report.problems.append("addResource: the chart already has the maximum of \(AILimits.maxResources) resources")
            return
        }
        var name = (operation.name ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        if name.isEmpty { name = chart.uniqueResourceName() }
        if name.count > AILimits.maxNameLength { name = String(name.prefix(AILimits.maxNameLength)) }

        let id = chart.addResource(name: name)
        guard let index = chart.resources.firstIndex(where: { $0.id == id }) else { return }
        applyResourceFields(operation, to: &chart.resources[index], report: &report, context: "addResource '\(name)'")
        if let key = operation.resourceKey {
            handles.bindResource(key: key, to: id)
        }
        report.applied += 1
    }

    private static func applyUpdateResource(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, report: inout ApplyReport) {
        guard let ref = operation.ref ?? operation.resource else {
            report.skipped += 1
            report.problems.append("updateResource: missing ref")
            return
        }
        guard case .success(let id) = handles.resolveResource(ref) else {
            report.skipped += 1
            report.problems.append(describe(handles.resolveResource(ref), context: "updateResource"))
            return
        }
        guard let index = chart.resources.firstIndex(where: { $0.id == id }) else {
            report.skipped += 1
            report.problems.append("updateResource '\(ref)': resource no longer exists")
            return
        }

        var changed = false
        if let name = operation.name?.trimmingCharacters(in: .whitespacesAndNewlines), !name.isEmpty {
            chart.resources[index].name = String(name.prefix(AILimits.maxNameLength))
            changed = true
        }
        if applyResourceFields(operation, to: &chart.resources[index], report: &report, context: "updateResource '\(ref)'") {
            changed = true
        }

        if changed {
            report.applied += 1
        } else {
            report.skipped += 1
            report.problems.append("updateResource '\(ref)': no recognized fields to apply")
        }
    }

    /// The fields `addResource` and `updateResource` share. Returns
    /// whether anything actually changed, so `updateResource` can report
    /// a no-op batch entry.
    @discardableResult
    private static func applyResourceFields(_ operation: ChartOperation, to resource: inout Resource, report: inout ApplyReport, context: String) -> Bool {
        var changed = false
        if let availability = operation.availability, availability.isFinite {
            resource.availability = availability.clamped(to: AILimits.availabilityRange)
            changed = true
        }
        if let hoursPerDay = operation.hoursPerDay, hoursPerDay.isFinite {
            resource.workCalendar.hoursPerDay = hoursPerDay.clamped(to: AILimits.hoursPerDayRange)
            changed = true
        }
        if let rawDays = operation.workingDays {
            let weekdays = resolveWorkingDays(rawDays)
            if weekdays.isEmpty {
                report.problems.append("\(context): no recognizable working days in \(rawDays), field ignored")
            } else {
                resource.workCalendar.workingWeekdays = weekdays
                changed = true
            }
        }
        if let color = parseColor(operation.color) {
            resource.color = color
            changed = true
        }
        if let values = operation.leave {
            var periods: [LeavePeriod] = []
            for value in values {
                let fromText = value.from.trimmingCharacters(in: .whitespaces)
                let toText = (value.to ?? value.from).trimmingCharacters(in: .whitespaces)
                guard let start = Holiday.parse(fromText) else {
                    report.problems.append("leave: '\(value.from)' isn't a yyyy-MM-dd date, so that period was left out")
                    continue
                }
                guard let end = Holiday.parse(toText) else {
                    report.problems.append("leave: '\(toText)' isn't a yyyy-MM-dd date, so that period was left out")
                    continue
                }
                periods.append(LeavePeriod(from: start, to: end, note: (value.note ?? "").trimmingCharacters(in: .whitespacesAndNewlines)))
            }
            resource.leave = periods.sorted { $0.from < $1.from }
            changed = true
        }
        if let notes = operation.notes {
            resource.notes = String(notes.prefix(AILimits.maxNotesLength))
            changed = true
        }
        return changed
    }

    private static func applyDeleteResource(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, report: inout ApplyReport) {
        guard let ref = operation.ref ?? operation.resource else {
            report.skipped += 1
            report.problems.append("deleteResource: missing ref")
            return
        }
        guard case .success(let id) = handles.resolveResource(ref) else {
            report.skipped += 1
            report.problems.append(describe(handles.resolveResource(ref), context: "deleteResource"))
            return
        }
        guard chart.resource(withID: id) != nil else {
            report.skipped += 1
            report.problems.append("deleteResource '\(ref)': resource no longer exists")
            return
        }
        chart.removeResource(id: id)
        // Counted as destructive alongside deleted items: withdrawing a
        // resource silently changes every effort-driven task it was on.
        report.destructiveCount += 1
        report.applied += 1
    }

    private static func applyAllocateResource(_ operation: ChartOperation, chart: inout ChartModel, handles: ChartHandleTable, allocate: Bool, report: inout ApplyReport) {
        let label = allocate ? "allocateResource" : "deallocateResource"
        guard let itemRef = operation.ref ?? operation.to, let resourceRef = operation.resource else {
            report.skipped += 1
            report.problems.append("\(label): needs both a task (ref) and a resource")
            return
        }
        guard case .success(let itemID) = handles.resolve(itemRef) else {
            report.skipped += 1
            report.problems.append(describe(handles.resolve(itemRef), context: label))
            return
        }
        guard case .success(let resourceID) = handles.resolveResource(resourceRef) else {
            report.skipped += 1
            report.problems.append(describe(handles.resolveResource(resourceRef), context: label))
            return
        }
        guard let item = chart.item(withID: itemID) else {
            report.skipped += 1
            report.problems.append("\(label) '\(itemRef)': item no longer exists")
            return
        }
        guard chart.canAllocateResources(to: item) else {
            report.skipped += 1
            report.problems.append("\(label) '\(itemRef)': only a task can have resources allocated to it")
            return
        }
        if allocate {
            guard item.resourceIDs.count < AILimits.maxResourcesPerItem else {
                report.skipped += 1
                report.problems.append("allocateResource '\(itemRef)': already at the limit of \(AILimits.maxResourcesPerItem) resources")
                return
            }
            guard !item.resourceIDs.contains(resourceID) else {
                report.skipped += 1
                report.problems.append("allocateResource '\(resourceRef)'→'\(itemRef)': already allocated")
                return
            }
            chart.allocate(resourceID: resourceID, to: itemID)
        } else {
            guard item.resourceIDs.contains(resourceID) else {
                report.skipped += 1
                report.problems.append("deallocateResource '\(resourceRef)'→'\(itemRef)': not allocated to that task")
                return
            }
            chart.deallocate(resourceID: resourceID, from: itemID)
        }
        report.applied += 1
    }

    /// `0` (or anything non-positive) means "not effort-driven", which is
    /// how the model clears hours it previously set; otherwise the value
    /// is clamped into range.
    private static func resolveAllocatedHours(_ raw: Double) -> Double? {
        let clamped = raw.clamped(to: AILimits.allocatedHoursRange)
        return clamped > 0 ? clamped : nil
    }

    private static let weekdayNumbersByName: [String: Int] = {
        let full = ["sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"]
        var table: [String: Int] = [:]
        for (offset, name) in full.enumerated() {
            table[name] = offset + 1
            table[String(name.prefix(3))] = offset + 1
        }
        return table
    }()

    /// Parses `workingDays` into `Calendar` weekday numbers, accepting
    /// full or three-letter day names in any case, plus the two group
    /// words a model is likely to reach for instead of listing days.
    private static func resolveWorkingDays(_ raw: [String]) -> Set<Int> {
        var weekdays: Set<Int> = []
        for entry in raw {
            let normalized = entry.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            switch normalized {
            case "weekdays", "weekday": weekdays.formUnion([2, 3, 4, 5, 6])
            case "all", "everyday", "every day", "daily", "weekends included":
                weekdays.formUnion([1, 2, 3, 4, 5, 6, 7])
            case "weekend", "weekends": weekdays.formUnion([1, 7])
            default:
                if let number = weekdayNumbersByName[normalized] {
                    weekdays.insert(number)
                }
            }
        }
        return weekdays
    }

    // MARK: - setProjectSpan

    private static func applySetProjectSpan(_ operation: ChartOperation, chart: inout ChartModel, report: inout ApplyReport) {
        var changed = false

        if let startString = operation.projectStartDate, let newStart = parseDate(startString) {
            let offset = chart.day(for: newStart) // negative = earlier than current start
            if offset < 0 {
                let extendBy = -offset
                if extendBy <= AILimits.maxExtendStartDays {
                    chart.extendStart(byDays: extendBy)
                    changed = true
                } else {
                    report.problems.append("setProjectSpan: new start date too far in the past, ignored")
                }
            } else if offset > 0 {
                let shift = offset
                let minItemStart = chart.items.map(\.startDay).min() ?? .infinity
                if minItemStart - shift < 0 {
                    report.problems.append("setProjectSpan: moving start to \(startString) would push existing items before the project start; rejected")
                } else {
                    chart.projectStart = newStart
                    for index in chart.items.indices {
                        chart.items[index].startDay -= shift
                    }
                    changed = true
                }
            }
        }

        if let endString = operation.projectEndDate, let newEnd = parseDate(endString) {
            chart.projectEnd = max(newEnd, chart.projectStart)
            changed = true
        }

        if changed {
            report.applied += 1
        } else {
            report.skipped += 1
            report.problems.append("setProjectSpan: no valid fields")
        }
    }

    // MARK: - Field helpers

    /// Rounds and range-checks a proposed start day. A negative value
    /// (before the current project start) extends the project backward via
    /// `extendStart(byDays:)`, mirroring the drag-off-edge behavior, and
    /// the returned day is relative to the *new* start. Returns `nil` if
    /// the value is unusable (non-finite, or too extreme even to extend to).
    private static func resolveStartDay(_ raw: Double, chart: inout ChartModel) -> Double? {
        guard raw.isFinite else { return nil }
        var day = raw.rounded()
        guard abs(day) <= AILimits.maxStartDayMagnitude else { return nil }
        if day < 0 {
            let extendBy = -day
            guard extendBy <= AILimits.maxExtendStartDays else { return nil }
            chart.extendStart(byDays: extendBy)
            day = 0
        }
        return day
    }

    private static func parseDate(_ string: String) -> Date? {
        let parts = string.split(separator: "-").compactMap { Int($0) }
        guard parts.count == 3 else { return nil }
        var components = DateComponents()
        components.year = parts[0]
        components.month = parts[1]
        components.day = parts[2]
        return Calendar.current.date(from: components)
    }

    /// A childless summary needs a visible placeholder span like a task;
    /// once it has children, `recomputeSummarySpans` (called once at the
    /// end of `apply`) overwrites whatever's set here anyway.
    private static func defaultDuration(for kind: PrimitiveKind) -> Double {
        (kind == .task || kind == .textBox || kind == .summary || kind == .box) ? 5 : 0
    }

    private static func forcedDuration(_ value: Double, for kind: PrimitiveKind) -> Double {
        switch kind {
        case .task, .textBox, .summary, .box: return max(1, value)
        default: return 0
        }
    }

    private static let kindsByLowercasedRawValue: [String: PrimitiveKind] =
        Dictionary(uniqueKeysWithValues: PrimitiveKind.allCases.map { ($0.rawValue.lowercased(), $0) })

    private static let kindSynonyms: [String: PrimitiveKind] = [
        "bar": .task, "activity": .task,
        "diamond": .milestone, "deliverable": .milestone,
        "marker": .timeBar, "today": .timeBar, "deadline": .timeBar,
        "label": .text,
        "divider": .separator, "line": .separator,
        "note": .callout, "annotation": .callout,
        // "phase" reads more naturally as a summary (a group of work)
        // than a single task, which is precisely the word users reach
        // for when they mean "group these into a summary".
        "phase": .summary, "group": .summary, "rollup": .summary, "parent": .summary
    ]

    private static func resolveKind(_ raw: String?) -> PrimitiveKind? {
        guard let raw else { return nil }
        let normalized = raw.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        return kindsByLowercasedRawValue[normalized] ?? kindSynonyms[normalized]
    }

    private static let dependencyTypesByLowercasedRawValue: [String: DependencyType] =
        Dictionary(uniqueKeysWithValues: DependencyType.allCases.map { ($0.rawValue.lowercased(), $0) })

    private static let dependencyTypeSynonyms: [String: DependencyType] =
        Dictionary(uniqueKeysWithValues: DependencyType.allCases.flatMap { type -> [(String, DependencyType)] in
            // The abbreviation ("fs") and the spelled-out display name
            // ("finish to start"), which is what a model is most likely
            // to emit if it doesn't copy the schema's camelCase value
            // verbatim.
            [(type.shortName.lowercased(), type), (type.displayName.lowercased(), type)]
        })

    private static func resolveDependencyType(_ raw: String?) -> DependencyType? {
        guard let raw else { return nil }
        // Hyphens and underscores are folded to spaces so "finish-to-start"
        // and "finish_to_start" both land on the display-name synonym.
        let normalized = raw
            .trimmingCharacters(in: .whitespacesAndNewlines)
            .lowercased()
            .replacingOccurrences(of: "-", with: " ")
            .replacingOccurrences(of: "_", with: " ")
        return dependencyTypesByLowercasedRawValue[normalized.replacingOccurrences(of: " ", with: "")]
            ?? dependencyTypeSynonyms[normalized]
    }

    private static let namedColors: [String: ItemColor] = [
        "red": ItemColor(color: .red),
        "green": ItemColor(color: .green),
        "blue": ItemColor(color: .blue),
        "orange": ItemColor(color: .orange),
        "yellow": ItemColor(color: .yellow),
        "purple": ItemColor(color: .purple),
        "pink": ItemColor(color: .pink),
        "gray": ItemColor(color: .gray),
        "grey": ItemColor(color: .gray),
        "black": ItemColor(color: .black),
        "white": ItemColor(color: .white),
        "teal": ItemColor(color: .teal),
        "indigo": ItemColor(color: .indigo),
        "brown": ItemColor(color: .brown),
        "cyan": ItemColor(color: .cyan),
        "mint": ItemColor(color: .mint)
    ]

    /// An item's colour as the assistant names it: "palette1"–"palette8"
    /// for one of the theme's slots, "default" for its kind's theme
    /// colour, or a hex or named colour, which is its own.
    private static func colorChoice(_ raw: String?) -> (ThemeColor, ItemColor?)? {
        guard let raw else { return nil }
        let key = raw.lowercased().filter { !$0.isWhitespace }
        if ["default", "kind", "theme"].contains(key) { return (.kindDefault, nil) }
        if key.hasPrefix("palette"), case .palette(let slot) = ThemeColor(key: key) { return (.palette(slot), nil) }
        return parseColor(raw).map { (.custom, $0) }
    }

    private static func parseColor(_ raw: String?) -> ItemColor? {
        guard let raw else { return nil }
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.hasPrefix("#") {
            return hexColor(trimmed)
        }
        return namedColors[trimmed.lowercased()]
    }

    private static func hexColor(_ hex: String) -> ItemColor? {
        var value = hex
        value.removeFirst()
        if value.count == 3 {
            value = value.flatMap { [$0, $0] }.map(String.init).joined()
        }
        guard value.count == 6, let intValue = UInt32(value, radix: 16) else { return nil }
        let red = Double((intValue >> 16) & 0xFF) / 255
        let green = Double((intValue >> 8) & 0xFF) / 255
        let blue = Double(intValue & 0xFF) / 255
        return ItemColor(red: red, green: green, blue: blue)
    }

    private static func describe(_ result: Result<UUID, ChartHandleTable.ResolutionError>, context: String) -> String {
        guard case .failure(let error) = result else { return "" }
        switch error {
        // Deliberately says "reference" rather than "item reference":
        // the same helper describes failures from both the item and the
        // resource tables (see `ChartHandleTable.resolveResource`).
        case .unknownReference(let ref): return "\(context): unknown reference '\(ref)'"
        case .ambiguousReference(let ref): return "\(context): ambiguous reference '\(ref)' matches more than one item"
        }
    }
}

private extension Double {
    func clamped(to range: ClosedRange<Double>) -> Double {
        Swift.min(Swift.max(self, range.lowerBound), range.upperBound)
    }
}

private extension Int {
    func clamped(to range: ClosedRange<Int>) -> Int {
        Swift.min(Swift.max(self, range.lowerBound), range.upperBound)
    }
}
