import Foundation

// The Linux port's copy of these descriptions is linux_qt/src/mcp/ChartToolDefinitions.cpp,
// word for word except where the platforms differ; change the two together.
extension ChartTools {
    /// Sent once, at `initialize`: what the server is and how its tools fit
    /// together. How charts themselves work is in `edit_chart`'s description,
    /// which every client shows the model, where not every client passes
    /// server instructions on.
    static let instructions = """
    Gantlett is a Gantt chart app for macOS, iPad, Linux, and Windows. This server reads and edits its chart \
    files (.gantt) directly, through the app's own model, so an edit made here lands exactly as the app's \
    built-in assistant would make it.

    Work in this order: read_chart to see a chart and get its revision and handles (#n items, @n resources, \
    $n tabs), then edit_chart with that revision and a batch of operations. A batch is all-or-nothing on \
    disk: it's applied, checked, and written as one save. edit_chart returns the new revision, so another \
    edit can follow; read again whenever you need fresh handles, and always after deleting items. \
    create_chart makes a new file, and export_chart turns a chart into CSV or Microsoft Project XML, a picture of it as SVG, or a PowerPoint slide.

    Paths are absolute. A chart open in the Gantlett app on the Mac shows an edit as soon as it's saved \
    here, so the person can watch the plan change; if that window has unsaved changes of its own, the app \
    asks them which version to keep. edit_chart refuses to act on a revision that is no longer what's on \
    disk, rather than guess, so an edit the app has saved meanwhile is never overwritten.
    """

    static var definitions: [[String: Any]] {
        [createChartDefinition, readChartDefinition, editChartDefinition, exportChartDefinition]
    }

    private static let pathProperty: [String: Any] = [
        "type": "string",
        "description": "Absolute path of the .gantt file (a leading ~ is expanded).",
    ]
    private static let tabProperty: [String: Any] = [
        "type": "string",
        "description": "Which tab: a $n handle from chart_state's tabs, or the tab's name. Omit for the tab the file was saved on.",
    ]

    private static var createChartDefinition: [String: Any] {
        [
            "name": "create_chart",
            "title": "Create chart",
            "description": "Create a new, empty Gantlett chart file, starting on this week's Monday, and return it as read_chart would, with the revision to edit it from. Won't overwrite an existing file.",
            "inputSchema": [
                "type": "object",
                "required": ["path"],
                "additionalProperties": false,
                "properties": [
                    "path": pathProperty,
                    "tab_name": ["type": "string", "description": "Name for the chart's first tab. Defaults to \"Chart 1\"."],
                ],
            ],
            "annotations": ["readOnlyHint": false, "destructiveHint": false, "idempotentHint": false, "openWorldHint": false],
        ]
    }

    private static var readChartDefinition: [String: Any] {
        [
            "name": "read_chart",
            "title": "Read chart",
            "description": """
            Read a Gantlett chart. Returns chart_state, the chart as the app's own assistant sees it: every item \
            with its #n handle, kind, name, row, dates (as day offsets from projectStart), parent, resources, \
            slackDays (0 means on the critical path), deadline, how it repeats, and baseline variance; the links between them; the \
            swimlanes and which one each item is in; the baselines, when it keeps several; the resources with their @n handles; today's date; and every tab with its $n handle (the tab read in \
            full, the others condensed). Also returns revision, which edit_chart needs. complete is false when \
            a very large chart had to be cut short.
            """,
            "inputSchema": [
                "type": "object",
                "required": ["path"],
                "additionalProperties": false,
                "properties": ["path": pathProperty, "tab": tabProperty],
            ],
            "annotations": ["readOnlyHint": true, "openWorldHint": false],
        ]
    }

    private static var editChartDefinition: [String: Any] {
        let schema = AIPromptBuilder.operationsSchemaObject
        let operations = (schema["properties"] as? [String: Any])?["operations"] ?? ["type": "array"]
        return [
            "name": "edit_chart",
            "title": "Edit chart",
            "description": """
            Apply a batch of operations to a Gantlett chart and save it. Pass the revision from read_chart (or \
            from the previous edit_chart); if the file has changed since, nothing is applied. Operations that \
            can't be applied are skipped and listed in problems, with the rest still landing; changes lists what \
            the batch did in plain words. A batch that would delete more than a handful of items, or import over \
            the chart, is refused until you've asked the person and resend it with confirm_destructive: true. \
            Deleting a tab isn't possible here: that's left to the person, in the app.

            The guide below is the one the app's assistant follows. Read <chart_state> as the chart_state \
            read_chart returns, "the tab the person is talking to you from" as the tab parameter (or the file's \
            saved tab), and "respond with a summary" as this tool's optional summary. Exporting is export_chart.

            \(AIPromptBuilder.chartGuide)
            """,
            "inputSchema": [
                "type": "object",
                "required": ["path", "revision", "operations"],
                "additionalProperties": false,
                "properties": [
                    "path": pathProperty,
                    "revision": ["type": "string", "description": "The revision the operations were planned against."],
                    "tab": tabProperty,
                    "operations": operations,
                    "summary": ["type": "string", "description": "A sentence on what the batch does, echoed back."],
                    "confirm_destructive": ["type": "boolean", "description": "Set only after the person has agreed to a batch this tool refused as destructive."],
                ],
            ],
            "annotations": ["readOnlyHint": false, "destructiveHint": true, "idempotentHint": false, "openWorldHint": false],
        ]
    }

    private static var exportChartDefinition: [String: Any] {
        [
            "name": "export_chart",
            "title": "Export chart",
            "description": """
            Export one tab of a Gantlett chart as a schedule for another tool: "csv", a flat task table with \
            outline levels and MS Project-style predecessors (12FS) for a spreadsheet, or "mspdi", Microsoft \
            Project XML, which loses nothing of the schedule. Neither carries the chart's decorations (text, \
            separators, time bars, callouts, text boxes, arrows) or its colours. Or "svg", a picture of the chart \
            as the app draws it for Copy Chart and File ▸ Export: the page cropped to its items and bands, \
            decorations, colours, and theme included, for a slide, document, or web page. Or "pptx", the same \
            picture as a PowerPoint slide whose bars, labels, and links are PowerPoint's own shapes, to be \
            edited there; it needs an output_path. Returns the file's text, or with output_path writes it \
            there instead (never over an existing file).
            """,
            "inputSchema": [
                "type": "object",
                "required": ["path", "format"],
                "additionalProperties": false,
                "properties": [
                    "path": pathProperty,
                    "tab": tabProperty,
                    "format": ["type": "string", "enum": ["csv", "mspdi", "svg", "pptx"]],
                    "output_path": ["type": "string", "description": "Absolute path to write the export to."],
                ],
            ],
            "annotations": ["readOnlyHint": false, "destructiveHint": false, "openWorldHint": false],
        ]
    }
}
