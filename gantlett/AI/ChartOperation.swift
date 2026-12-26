import Foundation

/// The kinds of edits the AI assistant can make to a chart in one batch.
nonisolated enum OperationKind: String, Codable, CaseIterable, Sendable {
    case addItem
    case updateItem
    case deleteItem
    case addDependency
    case removeDependency
    case setProjectSpan
    case addResource
    case updateResource
    case deleteResource
    case allocateResource
    case deallocateResource
    case levelResources
    case setBaseline
    case clearBaseline
    case compareBaseline
    case importChart
    // Layout tidying, run through `ChartCommand` as levelling is.
    case distributeHorizontally
    case distributeVertically
    case sortRowsByStart
    case removeEmptyRows
    // Tabs. There's deliberately no deleteSheet: removing a tab is left to the person.
    case addSheet
    case renameSheet
    case duplicateSheet
    // Markers.
    case addMarker
    case updateMarker
    case deleteMarker
    case setMarker
    case clearMarker
    // Themes.
    case setTheme
    case setColorRule
    // Presentation.
    case setPage
    // Working time.
    case setHolidays
    // Swimlanes.
    case addSwimlane
    case updateSwimlane
    case deleteSwimlane
}

/// One AI-proposed edit. All fields beyond `op` are optional so a
/// partially-wrong response from the model still decodes; the applier
/// decides which fields are relevant to a given `op` and validates them.
nonisolated struct ChartOperation: Codable, Sendable, Equatable {
    var op: OperationKind

    /// The tab an operation acts on: a `"$n"` handle from `<chart_state>`'s
    /// `tabs`, a tab's exact name, or a `sheetKey` from earlier in the same
    /// batch. Absent means the conversation's own tab. For `renameSheet`
    /// and `duplicateSheet`, the tab being renamed or copied.
    var sheet: String? = nil
    /// `addSheet`/`duplicateSheet`: a batch-local key, the tab counterpart
    /// of `key`, so later operations can put things on the tab this one
    /// creates.
    var sheetKey: String? = nil

    /// Identifies an existing item: a `"#n"` handle (see `ChartHandleTable`),
    /// an item name, or (rarely) a UUID string the model echoed back.
    var ref: String? = nil
    /// `addItem` only: a short client-chosen key so a later operation in the
    /// *same* batch can reference the item this one creates.
    var key: String? = nil

    // Item fields (all optional; nil means "leave unchanged" for updateItem).
    var kind: String? = nil
    var name: String? = nil
    var row: Int? = nil
    var startDay: Double? = nil
    var startDate: String? = nil
    var durationDays: Double? = nil
    var durationWeeks: Double? = nil
    var notes: String? = nil
    var color: String? = nil
    var sizeScale: Double? = nil
    var rotation: Double? = nil
    var horizontalTextAlign: String? = nil
    var verticalTextAlign: String? = nil
    /// Height in rows: a box's whole rows down from its row, or how far a
    /// text, callout, or text box grows from its row's centre.
    var heightRows: Double? = nil
    /// A box's outline or an arrow's line, in points.
    var lineWeight: Double? = nil
    /// A box's gradient: the colour its fill blends to (hex or a name, or
    /// "none" to turn it off), and its direction in degrees.
    var gradientColor: String? = nil
    var gradientAngle: Double? = nil
    /// Whether a box is filled, or only outlined.
    var filled: Bool? = nil
    /// The summary task this item nests under: a "#n" handle, name, or a
    /// key from earlier in this same batch. An empty string clears an
    /// existing parent (updateItem only). Resolved in a deferred pass
    /// after every operation in the batch has run, so a child can name a
    /// summary created later in the same batch, or vice versa.
    var parent: String? = nil
    /// `addItem`/`updateItem`, tasks, milestones, and summaries only:
    /// whether the item appears on the chart's timeline band
    /// (`GanttItem.showsOnTimeline`).
    var showOnTimeline: Bool? = nil
    /// `addItem`/`updateItem`, schedule items only: "automatic", "inside",
    /// "beside", "before", or "hidden" (see `LabelPosition`). `setPage`:
    /// the chart's default.
    var labelPosition: String? = nil
    /// `addItem`/`updateItem`, tasks and milestones: percent complete,
    /// 0-100. A summary's is derived from its children and can't be set.
    var percentComplete: Double? = nil
    /// `addItem`/`updateItem`, tasks, milestones, and summaries: the last
    /// day it may finish on, yyyy-MM-dd, or "none" to remove it.
    var deadline: String? = nil
    /// `addItem`/`updateItem`, tasks and milestones: how it repeats, as
    /// `Recurrence.text` has it, or "none" to stop it.
    var repeats: String? = nil
    /// `setHolidays`: the chart's holidays, replacing any it has.
    var holidays: [HolidayValue]? = nil
    /// `addResource`/`updateResource`: the resource's leave, replacing any.
    var leave: [LeaveValue]? = nil
    /// `addItem`/`updateItem`, any kind: Keynote's Lock, against moving,
    /// resizing, and deleting by hand. False unlocks.
    var locked: Bool? = nil

    // Swimlane fields (see `Swimlane`).
    /// `addItem`/`updateItem`: the swimlane it goes in. `updateSwimlane`/
    /// `deleteSwimlane`: the one meant. By name, or by the id the snapshot
    /// gives when two share a name.
    var lane: String? = nil
    /// `addSwimlane`/`updateSwimlane`: how many rows tall it is.
    var rows: Int? = nil
    /// `updateSwimlane`: its place among them, 1 at the top.
    var position: Int? = nil

    // Resource fields.
    /// `addItem`/`updateItem`: total hours of work in a task, which makes
    /// it effort-driven — its duration is then derived from these hours
    /// and whoever is allocated to it. `0` clears it, handing the
    /// duration back to `durationDays`.
    var allocatedHours: Double? = nil
    /// `addItem`/`updateItem`: the complete set of resources allocated to
    /// the task, replacing whatever was there. An empty array clears the
    /// allocation. Each entry is a `"@n"` resource handle, a resource
    /// name, or a `resourceKey` from earlier in this same batch.
    var resources: [String]? = nil
    /// `allocateResource`/`deallocateResource`: the resource to add to or
    /// remove from the task named by `ref`.
    var resource: String? = nil
    /// `addResource` only: a batch-local key, the resource counterpart of
    /// `key`, so a later operation can allocate the resource this one
    /// creates.
    var resourceKey: String? = nil
    /// `addResource`/`updateResource`: availability as a multiplier —
    /// 1 is one full-time person, 3 a three-person team.
    var availability: Double? = nil
    /// `addResource`/`updateResource`: hours in one working day.
    var hoursPerDay: Double? = nil
    /// `addResource`/`updateResource`: the days of the week this resource
    /// works, as three-letter names ("mon", "tue", …).
    var workingDays: [String]? = nil

    // Dependency fields.
    var from: String? = nil
    var to: String? = nil
    /// `addDependency` only: which of the four relationship types to
    /// create. Absent or unrecognized means finish-to-start.
    var type: String? = nil
    /// `addDependency` only: the working days to leave between the linked
    /// ends, which moves the successor to exactly that gap. On a pair
    /// that's already linked, `type` and `lagDays` change that link instead.
    var lagDays: Double? = nil

    // Project span fields.
    var projectStartDate: String? = nil
    var projectEndDate: String? = nil

    // Chart command fields (see `ChartCommand`).
    /// `levelResources`/`setBaseline`/`clearBaseline`: the items the
    /// command is limited to, as `"#n"` handles, names, or keys from
    /// this same batch. Absent means the whole chart.
    /// `distributeHorizontally`/`distributeVertically`: the three or
    /// more items to space out, which are required.
    var items: [String]? = nil
    /// `importChart` only: `"csv"` or `"mspdi"`.
    var format: String? = nil
    /// `importChart` only: the file's full text.
    var content: String? = nil

    // Marker fields (see `MarkerDefinition`).
    /// `updateMarker`/`deleteMarker`/`setMarker`/`clearMarker`: the marker,
    /// as a `"%n"` handle, its name, or a `markerKey` from this batch.
    var marker: String? = nil
    /// `addMarker` only: a batch-local key, so later operations can use the
    /// marker this one defines.
    var markerKey: String? = nil
    /// `addMarker`/`updateMarker`: `"flag"` or `"level"`.
    var markerKind: String? = nil
    /// `addMarker`/`updateMarker`, level markers: the levels, lowest first
    /// (two to five).
    var levels: [String]? = nil
    /// `addMarker`/`updateMarker`, level markers: the level a drag applies,
    /// by name.
    var dropLevel: String? = nil
    /// `addMarker`/`updateMarker`: one of `MarkerGlyph`'s identifiers.
    var glyph: String? = nil
    /// `addMarker`/`updateMarker`: what the marker, and its levels, mean.
    var description: String? = nil
    /// `setMarker`, level markers: the level, by name or as a number
    /// counting from 1.
    var level: String? = nil
    /// `setMarker`: why, citing the evidence. Required from the assistant.
    var note: String? = nil
    /// `setMarker`/`clearMarker`: replace or clear a value the person set.
    /// Only when the person asked for exactly that.
    var overridePerson: Bool? = nil

    // Theme fields (see `ChartTheme`).
    /// `setTheme`: a built-in theme, by name ("Presentation") or id.
    /// Absent means adjust the chart's current theme.
    var theme: String? = nil
    /// `setTheme`: also give the theme's colours to items that have
    /// colours of their own. Only when the person asked for that.
    var restyle: Bool? = nil
    /// `setTheme`: attributes to change, on top of `theme` or the current
    /// one, which makes the result the chart's own variant.
    var themeSettings: ThemeSettings? = nil
    /// `setColorRule`: "phase", "resource", "status", "criticalPath",
    /// "marker" (naming it in `marker`), or "none". `restyle` gives the
    /// rule items with colours of their own too.
    var rule: String? = nil

    // Page fields (see `PageSettings`), for `setPage`.
    var showTitleBlock: Bool? = nil
    /// Empty follows the tab's name.
    var title: String? = nil
    var subtitle: String? = nil
    /// "none", "today", or "fixed".
    var titleDate: String? = nil
    /// yyyy-MM-dd, with `titleDate` "fixed".
    var titleDateValue: String? = nil
    /// "none", "widescreen", or "standard".
    var slideFrame: String? = nil
    var showLabelColumn: Bool? = nil
    /// The label column's Name width in points; 0 returns it to automatic.
    var labelColumnWidth: Double? = nil
    var labelShowsDates: Bool? = nil
    var labelShowsDuration: Bool? = nil
    var labelShowsProgress: Bool? = nil
    /// Saturdays and Sundays folded out of the time axis.
    var hideWeekends: Bool? = nil
    /// "date" or "number".
    var weekLabels: String? = nil
    /// The fiscal year's first month, as 1–12 or its name.
    var fiscalYearStart: MonthValue? = nil
}

/// A period of leave as the assistant writes one.
nonisolated struct LeaveValue: Codable, Sendable, Equatable {
    var from: String
    var to: String? = nil
    var note: String? = nil
}

/// A holiday as the assistant writes one.
nonisolated struct HolidayValue: Codable, Sendable, Equatable {
    var date: String
    var name: String? = nil
}

/// A month as the assistant may give it: its number (7) or its English
/// name, whole or abbreviated ("July", "Jul").
nonisolated enum MonthValue: Codable, Sendable, Equatable {
    case number(Int)
    case name(String)

    static let names = ["january", "february", "march", "april", "may", "june",
                        "july", "august", "september", "october", "november", "december"]

    init(from decoder: Decoder) throws {
        let container = try decoder.singleValueContainer()
        if let number = try? container.decode(Int.self) {
            self = .number(number)
        } else {
            self = .name(try container.decode(String.self))
        }
    }

    func encode(to encoder: Encoder) throws {
        var container = encoder.singleValueContainer()
        switch self {
        case .number(let number): try container.encode(number)
        case .name(let name): try container.encode(name)
        }
    }

    /// 1–12, or nil for anything that isn't a month.
    var month: Int? {
        switch self {
        case .number(let number):
            return (1...12).contains(number) ? number : nil
        case .name(let name):
            let key = name.trimmingCharacters(in: .whitespaces).lowercased()
            if let number = Int(key) { return (1...12).contains(number) ? number : nil }
            guard key.count >= 3 else { return nil }
            return Self.names.firstIndex { $0 == key || $0.prefix(3) == key }.map { $0 + 1 }
        }
    }

    var raw: String {
        switch self {
        case .number(let number): "\(number)"
        case .name(let name): name
        }
    }
}

/// The theme attributes an assistant can set, each optional. Colours are
/// "#RRGGBB"; a page colour of "default" hands it back to the platform.
nonisolated struct ThemeSettings: Codable, Sendable, Equatable {
    var palette: [String]? = nil
    /// Kind name (task, milestone, …) to colour.
    var kindColors: [String: String]? = nil
    /// A font family, or "system".
    var font: String? = nil
    var textScale: Double? = nil
    var barCorners: String? = nil
    var barHeight: Double? = nil
    var progressStyle: String? = nil
    var milestoneShape: String? = nil
    var summaryStyle: String? = nil
    var linkColor: String? = nil
    var linkWidth: Double? = nil
    var linkCorners: String? = nil
    var pageBackground: String? = nil
    var gridColor: String? = nil
    var gridStrength: Double? = nil
    var weekendColor: String? = nil
    var headerBackground: String? = nil
    var headerText: String? = nil
    var todayLine: String? = nil
    var secondaryText: String? = nil
}

/// Decodes a single operation, swallowing failures (an unknown `op` string,
/// for instance) so one malformed entry doesn't invalidate the whole batch.
nonisolated struct LenientOperation: Decodable {
    let value: ChartOperation?

    init(from decoder: Decoder) throws {
        let container = try decoder.singleValueContainer()
        value = try? container.decode(ChartOperation.self)
    }
}

/// The AI's full reply for one turn: an optional plain-English summary plus
/// the batch of edits it wants applied.
nonisolated struct OperationBatch: Codable, Sendable {
    var summary: String?
    var operations: [ChartOperation]

    private enum CodingKeys: String, CodingKey {
        case summary, operations
    }

    init(summary: String? = nil, operations: [ChartOperation]) {
        self.summary = summary
        self.operations = operations
    }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        summary = try container.decodeIfPresent(String.self, forKey: .summary)
        let lenient = try container.decodeIfPresent([LenientOperation].self, forKey: .operations) ?? []
        operations = lenient.compactMap(\.value)
    }

    func encode(to encoder: Encoder) throws {
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encodeIfPresent(summary, forKey: .summary)
        try container.encode(operations, forKey: .operations)
    }
}

/// Limits and clamps applied to every AI-proposed batch before it's allowed
/// to touch a real `ChartModel`. See `ChartOperationApplier`.
nonisolated enum AILimits {
    static let maxOperationsPerBatch = 200
    static let maxStartDayMagnitude: Double = 36_500
    static let maxExtendStartDays: Double = 3_650
    static let durationRange: ClosedRange<Double> = 0...3_650
    static let rowRange: ClosedRange<Int> = 0...500
    static let sizeScaleRange: ClosedRange<Double> = 0.25...10
    static let maxResources = 200
    static let maxMarkers = 30
    static let maxSwimlanes = 50
    static let maxBaselines = 50
    /// Tabs a project may have before the assistant stops adding them.
    static let maxSheets = 50
    static let maxResourcesPerItem = 20
    static let availabilityRange: ClosedRange<Double> = 0...50
    static let hoursPerDayRange: ClosedRange<Double> = 0.5...24
    static let allocatedHoursRange: ClosedRange<Double> = 0...100_000
    static let maxNameLength = 200
    static let maxNotesLength = 2_000
    static let maxImportLength = 1_000_000
    static let destructiveCountThreshold = 5
    static let destructiveFractionThreshold = 0.5
}
