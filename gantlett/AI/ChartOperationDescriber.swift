import Foundation

/// Words a batch the way the person would say it, one line per operation,
/// for the review shown before a backend with `confirmsEdits` changes the
/// chart ("Add task “Design” from 2026-10-05 for 14 days", "Link “Design”
/// → “Build”"). It describes what the model *proposed*; the applier is
/// still what decides what lands.
nonisolated enum ChartOperationDescriber {
    static func describe(_ operations: [ChartOperation], in chart: ChartModel, handles: ChartHandleTable) -> [String] {
        // Items and resources created earlier in the batch are named by
        // their key, which the handle table can't resolve until the
        // applier has run, so their names are gathered here first.
        var keyNames: [String: String] = [:]
        var resourceKeyNames: [String: String] = [:]
        for operation in operations {
            if operation.op == .addItem, let key = operation.key, let name = operation.name {
                keyNames[key] = name
            }
            if operation.op == .addResource, let key = operation.resourceKey, let name = operation.name {
                resourceKeyNames[key] = name
            }
        }

        func item(_ ref: String?) -> String {
            guard let ref else { return "an item" }
            if let name = keyNames[ref] { return "“\(name)”" }
            if let id = try? handles.resolve(ref).get(), let found = chart.items.first(where: { $0.id == id }) {
                return found.name.isEmpty ? "an unnamed \(found.kind.rawValue)" : "“\(found.name)”"
            }
            return "“\(ref)”"
        }

        func resource(_ ref: String?) -> String {
            guard let ref else { return "a resource" }
            if let name = resourceKeyNames[ref] { return "“\(name)”" }
            if let id = try? handles.resolveResource(ref).get(), let found = chart.resources.first(where: { $0.id == id }) {
                return "“\(found.name)”"
            }
            return "“\(ref)”"
        }

        func marker(_ ref: String?) -> String {
            guard let ref else { return "a marker" }
            if let id = try? handles.resolveMarker(ref).get(), let found = chart.marker(withID: id) { return found.name }
            return ref
        }

        func lane(_ ref: String?) -> String {
            guard let ref else { return "a swimlane" }
            return "“\(UUID(uuidString: ref).flatMap(chart.swimlane(withID:))?.name ?? ref)”"
        }

        func targets(_ operation: ChartOperation) -> String {
            let refs = operation.items ?? operation.ref.map { [$0] } ?? []
            return refs.map(item).joined(separator: ", ")
        }

        func scope(_ items: [String]?) -> String {
            guard let items, !items.isEmpty else { return "the whole chart" }
            return items.count == 1 ? item(items[0]) : "\(items.count) items"
        }

        return operations.map { operation in
            switch operation.op {
            case .addItem:
                var line = "Add \(operation.kind ?? "item") “\(operation.name ?? "")”"
                if let date = operation.startDate { line += " from \(date)" }
                if let days = operation.durationDays, days > 0 { line += " for \(days.formatted()) day\(days == 1 ? "" : "s")" }
                if let name = operation.lane { line += " in \(lane(name))" }
                return line
            case .updateItem:
                let changed = changedFields(operation) + (operation.lane.map { ["swimlane \(lane($0))"] } ?? [])
                return "Change \(item(operation.ref))" + (changed.isEmpty ? "" : ": \(changed.joined(separator: ", "))")
            case .deleteItem:
                return "Delete \(item(operation.ref))"
            case .addDependency:
                let type = operation.type.flatMap(DependencyType.init(rawValue:)) ?? .finishToStart
                let lag = operation.lagDays.map { $0 == 0 ? ", no lag" : ", \(Dependency.lagSuffix(Int($0.rounded()))) lag" } ?? ""
                return "Link \(item(operation.from)) → \(item(operation.to)) (\(type.displayName.lowercased())\(lag))"
            case .removeDependency:
                return "Unlink \(item(operation.from)) → \(item(operation.to))"
            case .setProjectSpan:
                return "Change the project span"
            case .addResource:
                return "Add resource “\(operation.name ?? "")”"
            case .updateResource:
                return "Change resource \(resource(operation.ref ?? operation.resource))" + (operation.leave != nil ? ": leave" : "")
            case .deleteResource:
                return "Delete resource \(resource(operation.ref ?? operation.resource))"
            case .allocateResource:
                return "Put \(resource(operation.resource)) on \(item(operation.ref ?? operation.to))"
            case .deallocateResource:
                return "Take \(resource(operation.resource)) off \(item(operation.ref ?? operation.to))"
            case .levelResources:
                return "Level resources across \(scope(operation.items))"
            case .setBaseline:
                return "Set the baseline\(operation.name.map { " “\($0)”" } ?? "") for \(scope(operation.items))"
            case .clearBaseline:
                return "Clear the baseline\(operation.name.map { " “\($0)”" } ?? "") for \(scope(operation.items))"
            case .compareBaseline:
                return "Compare with the baseline “\(operation.name ?? "")”"
            case .distributeHorizontally:
                return "Space \(scope(operation.items)) evenly in time"
            case .distributeVertically:
                return "Space \(scope(operation.items)) evenly down the rows"
            case .sortRowsByStart:
                return "Sort the rows by start date"
            case .removeEmptyRows:
                return "Remove the empty rows"
            case .importChart:
                return "Replace the chart with an imported plan"
            case .addSheet:
                return "Add a tab" + (operation.name.map { " “\($0)”" } ?? "")
            case .renameSheet:
                return "Rename tab “\(operation.sheet ?? "")” to “\(operation.name ?? "")”"
            case .duplicateSheet:
                return "Duplicate tab “\(operation.sheet ?? "")”"
            case .addMarker:
                var line = "Add marker “\(operation.name ?? "Marker")”"
                if let levels = operation.levels, !levels.isEmpty { line += " (" + levels.joined(separator: " / ") + ")" }
                return line
            case .updateMarker:
                return "Change marker \(marker(operation.marker ?? operation.ref))"
            case .deleteMarker:
                return "Delete marker \(marker(operation.marker ?? operation.ref))"
            case .setMarker:
                return "Mark \(targets(operation)) \(marker(operation.marker))" + (operation.level.map { ": \($0)" } ?? "")
            case .clearMarker:
                return "Clear \(marker(operation.marker)) from \(targets(operation))"
            case .setColorRule:
                let rule = operation.rule ?? "none"
                if rule.lowercased() == "none" { return "Stop colouring by rule" }
                if rule.lowercased() == "marker" { return "Colour by marker \(marker(operation.marker))" }
                return "Colour by \(rule)" + (operation.restyle == true ? ", restyling every object" : "")
            case .setPage:
                return pageLine(operation)
            case .setHolidays:
                let count = operation.holidays?.count ?? 0
                return count == 0 ? "Clear the holidays" : "Set the holidays: \(count) day\(count == 1 ? "" : "s")"
            case .addSwimlane:
                return "Add swimlane “\(operation.name ?? Swimlane.defaultName)”"
            case .updateSwimlane:
                var changed: [String] = []
                if let name = operation.name { changed.append("rename to “\(name)”") }
                if operation.color != nil { changed.append("colour") }
                if let rows = operation.rows { changed.append("\(rows) row\(rows == 1 ? "" : "s")") }
                if operation.position != nil { changed.append("order") }
                return "Change swimlane \(lane(operation.lane))" + (changed.isEmpty ? "" : ": \(changed.joined(separator: ", "))")
            case .deleteSwimlane:
                return "Delete swimlane \(lane(operation.lane)), leaving what’s in it"
            case .setTheme:
                var line = operation.theme.map { "Use the “\(ChartTheme.builtIn(named: $0)?.name ?? $0)” theme" } ?? "Adjust the theme"
                if operation.theme != nil, operation.themeSettings != nil { line += ", adjusted" }
                if operation.restyle == true { line += ", restyling every object" }
                return line
            }
        }
    }

    /// What a `setPage` does, in the person's words.
    private static func pageLine(_ operation: ChartOperation) -> String {
        var parts: [String] = []
        if let shows = operation.showTitleBlock { parts.append(shows ? "show the title block" : "hide the title block") }
        if let title = operation.title { parts.append(title.isEmpty ? "title it after the tab" : "title it “\(title)”") }
        if let subtitle = operation.subtitle { parts.append(subtitle.isEmpty ? "no subtitle" : "subtitle “\(subtitle)”") }
        if let date = operation.titleDate { parts.append("date: \(date)") }
        if let frame = operation.slideFrame, let parsed = SlideFrame(rawValue: frame) {
            parts.append(parsed == .none ? "no slide frame" : "frame it \(parsed.displayName)")
        }
        if let shows = operation.showLabelColumn { parts.append(shows ? "show the label column" : "hide the label column") }
        if let width = operation.labelColumnWidth {
            parts.append(width <= 0 ? "fit the label column to its names" : "make the label column \(Int(LabelColumnLayout.clampedWidth(width))) points wide")
        }
        if let position = operation.labelPosition { parts.append("labels \(position)") }
        let details: [(Bool?, String)] = [(operation.labelShowsDates, "dates"), (operation.labelShowsDuration, "duration"),
                                          (operation.labelShowsProgress, "% complete")]
        for (value, name) in details {
            if let shows = value { parts.append(shows ? "show \(name) on labels" : "hide \(name) on labels") }
        }
        if let hides = operation.hideWeekends { parts.append(hides ? "hide weekends" : "show weekends") }
        if let labels = operation.weekLabels, let parsed = WeekLabels(rawValue: labels) {
            parts.append(parsed == .number ? "label weeks by number" : "label weeks by date")
        }
        if let month = operation.fiscalYearStart?.month {
            parts.append("start the fiscal year in \(MonthValue.names[month - 1].capitalized)")
        }
        guard !parts.isEmpty else { return "Change the page" }
        let line = parts.joined(separator: ", ")
        return line.prefix(1).uppercased() + line.dropFirst()
    }

    /// The fields an `updateItem` sets, in the person's words.
    private static func changedFields(_ operation: ChartOperation) -> [String] {
        var fields: [String] = []
        if let name = operation.name { fields.append("rename to “\(name)”") }
        if operation.startDate != nil || operation.startDay != nil { fields.append("start") }
        if operation.durationDays != nil || operation.durationWeeks != nil { fields.append("duration") }
        if operation.row != nil { fields.append("row") }
        if operation.parent != nil { fields.append("parent") }
        if operation.color != nil { fields.append("colour") }
        if operation.notes != nil { fields.append("notes") }
        if operation.allocatedHours != nil { fields.append("hours") }
        if let locked = operation.locked { fields.append(locked ? "lock" : "unlock") }
        if let percent = operation.percentComplete, percent.isFinite {
            fields.append("\(Int(min(100, max(0, percent)).rounded()))% complete")
        }
        if let deadline = operation.deadline {
            fields.append(["none", ""].contains(deadline.lowercased()) ? "no deadline" : "deadline \(deadline)")
        }
        if let rule = operation.repeats {
            fields.append(["none", ""].contains(rule.lowercased()) ? "no repeat" : "repeat \(rule)")
        }
        if operation.resources != nil { fields.append("resources") }
        if operation.showOnTimeline != nil { fields.append("timeline") }
        if let position = operation.labelPosition { fields.append("label \(position)") }
        if operation.sizeScale != nil || operation.rotation != nil || operation.heightRows != nil { fields.append("size") }
        if operation.lineWeight != nil { fields.append("outline") }
        if operation.gradientColor != nil || operation.gradientAngle != nil { fields.append("gradient") }
        if operation.filled != nil { fields.append("fill") }
        if operation.horizontalTextAlign != nil || operation.verticalTextAlign != nil { fields.append("alignment") }
        return fields
    }
}
