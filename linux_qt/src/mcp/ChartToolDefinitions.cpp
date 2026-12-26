#include "ChartTools.h"

#include "ai/PromptBuilder.h"

// The tools' descriptions and schemas, word for word from the Mac's ChartToolDefinitions.swift
// (change the two together), except where the platforms genuinely differ: the Qt app
// doesn't yet follow its file, so the instructions say what to do about an open chart.
namespace ChartTools {

namespace {

QJsonObject pathProperty()
{
    return {{QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("description"), QStringLiteral("Absolute path of the .gantt file (a leading ~ is expanded).")}};
}

QJsonObject tabProperty()
{
    return {{QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("description"),
             QStringLiteral("Which tab: a $n handle from chart_state's tabs, or the tab's name. Omit for the tab the file was saved on.")}};
}

QJsonObject stringProperty(const QString &description)
{
    return {{QStringLiteral("type"), QStringLiteral("string")}, {QStringLiteral("description"), description}};
}

QJsonObject schema(const QStringList &required, const QJsonObject &properties)
{
    return {{QStringLiteral("type"), QStringLiteral("object")},
            {QStringLiteral("required"), QJsonArray::fromStringList(required)},
            {QStringLiteral("additionalProperties"), false},
            {QStringLiteral("properties"), properties}};
}

QJsonObject createChartDefinition()
{
    return {
        {QStringLiteral("name"), QStringLiteral("create_chart")},
        {QStringLiteral("title"), QStringLiteral("Create chart")},
        {QStringLiteral("description"),
         QStringLiteral("Create a new, empty Gantlett chart file, starting on this week's Monday, and return it as read_chart would, with the revision to edit it from. Won't overwrite an existing file.")},
        {QStringLiteral("inputSchema"),
         schema({QStringLiteral("path")},
                {{QStringLiteral("path"), pathProperty()},
                 {QStringLiteral("tab_name"), stringProperty(QStringLiteral("Name for the chart's first tab. Defaults to \"Chart 1\"."))}})},
        {QStringLiteral("annotations"),
         QJsonObject{{QStringLiteral("readOnlyHint"), false}, {QStringLiteral("destructiveHint"), false},
                     {QStringLiteral("idempotentHint"), false}, {QStringLiteral("openWorldHint"), false}}},
    };
}

QJsonObject readChartDefinition()
{
    return {
        {QStringLiteral("name"), QStringLiteral("read_chart")},
        {QStringLiteral("title"), QStringLiteral("Read chart")},
        {QStringLiteral("description"),
         QStringLiteral("Read a Gantlett chart. Returns chart_state, the chart as the app's own assistant sees it: every item "
                        "with its #n handle, kind, name, row, dates (as day offsets from projectStart), parent, resources, "
                        "slackDays (0 means on the critical path), deadline, how it repeats, and baseline variance; the links between them; the "
                        "swimlanes and which one each item is in; the baselines, when it keeps several; the resources with their @n handles; today's date; and every tab with its $n handle (the tab read in "
                        "full, the others condensed). Also returns revision, which edit_chart needs. complete is false when "
                        "a very large chart had to be cut short.")},
        {QStringLiteral("inputSchema"),
         schema({QStringLiteral("path")}, {{QStringLiteral("path"), pathProperty()}, {QStringLiteral("tab"), tabProperty()}})},
        {QStringLiteral("annotations"), QJsonObject{{QStringLiteral("readOnlyHint"), true}, {QStringLiteral("openWorldHint"), false}}},
    };
}

QJsonObject editChartDefinition()
{
    QJsonValue operations = PromptBuilder::operationsSchemaObject()
                                .value(QStringLiteral("properties")).toObject()
                                .value(QStringLiteral("operations"));
    if (!operations.isObject())
        operations = QJsonObject{{QStringLiteral("type"), QStringLiteral("array")}};
    const QString description =
        QStringLiteral("Apply a batch of operations to a Gantlett chart and save it. Pass the revision from read_chart (or "
                       "from the previous edit_chart); if the file has changed since, nothing is applied. Operations that "
                       "can't be applied are skipped and listed in problems, with the rest still landing; changes lists what "
                       "the batch did in plain words. A batch that would delete more than a handful of items, or import over "
                       "the chart, is refused until you've asked the person and resend it with confirm_destructive: true. "
                       "Deleting a tab isn't possible here: that's left to the person, in the app.\n\n"
                       "The guide below is the one the app's assistant follows. Read <chart_state> as the chart_state "
                       "read_chart returns, \"the tab the person is talking to you from\" as the tab parameter (or the file's "
                       "saved tab), and \"respond with a summary\" as this tool's optional summary. Exporting is export_chart.\n\n")
        + PromptBuilder::chartGuide();
    return {
        {QStringLiteral("name"), QStringLiteral("edit_chart")},
        {QStringLiteral("title"), QStringLiteral("Edit chart")},
        {QStringLiteral("description"), description},
        {QStringLiteral("inputSchema"),
         schema({QStringLiteral("path"), QStringLiteral("revision"), QStringLiteral("operations")},
                {{QStringLiteral("path"), pathProperty()},
                 {QStringLiteral("revision"), stringProperty(QStringLiteral("The revision the operations were planned against."))},
                 {QStringLiteral("tab"), tabProperty()},
                 {QStringLiteral("operations"), operations},
                 {QStringLiteral("summary"), stringProperty(QStringLiteral("A sentence on what the batch does, echoed back."))},
                 {QStringLiteral("confirm_destructive"),
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                              {QStringLiteral("description"),
                               QStringLiteral("Set only after the person has agreed to a batch this tool refused as destructive.")}}}})},
        {QStringLiteral("annotations"),
         QJsonObject{{QStringLiteral("readOnlyHint"), false}, {QStringLiteral("destructiveHint"), true},
                     {QStringLiteral("idempotentHint"), false}, {QStringLiteral("openWorldHint"), false}}},
    };
}

QJsonObject exportChartDefinition()
{
    return {
        {QStringLiteral("name"), QStringLiteral("export_chart")},
        {QStringLiteral("title"), QStringLiteral("Export chart")},
        {QStringLiteral("description"),
         QStringLiteral("Export one tab of a Gantlett chart as a schedule for another tool: \"csv\", a flat task table with "
                        "outline levels and MS Project-style predecessors (12FS) for a spreadsheet, or \"mspdi\", Microsoft "
                        "Project XML, which loses nothing of the schedule. Neither carries the chart's decorations (text, "
                        "separators, time bars, callouts, text boxes, arrows) or its colours. Or \"pptx\", the chart as one "
                        "PowerPoint slide of shapes that can be edited there, which needs an output_path. Returns the file's text, or with "
                        "output_path writes it there instead (never over an existing file).")},
        {QStringLiteral("inputSchema"),
         schema({QStringLiteral("path"), QStringLiteral("format")},
                {{QStringLiteral("path"), pathProperty()},
                 {QStringLiteral("tab"), tabProperty()},
                 {QStringLiteral("format"),
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                              {QStringLiteral("enum"), QJsonArray{QStringLiteral("csv"), QStringLiteral("mspdi"), QStringLiteral("pptx")}}}},
                 {QStringLiteral("output_path"), stringProperty(QStringLiteral("Absolute path to write the export to."))}})},
        {QStringLiteral("annotations"),
         QJsonObject{{QStringLiteral("readOnlyHint"), false}, {QStringLiteral("destructiveHint"), false},
                     {QStringLiteral("openWorldHint"), false}}},
    };
}

} // namespace

const QString &instructions()
{
    static const QString s = QStringLiteral(
        "Gantlett is a Gantt chart app for macOS, iPad, Linux, and Windows. This server reads and edits its chart "
        "files (.gantt) directly, through the app's own model, so an edit made here lands exactly as the app's "
        "built-in assistant would make it.\n\n"
        "Work in this order: read_chart to see a chart and get its revision and handles (#n items, @n resources, "
        "$n tabs), then edit_chart with that revision and a batch of operations. A batch is all-or-nothing on "
        "disk: it's applied, checked, and written as one save. edit_chart returns the new revision, so another "
        "edit can follow; read again whenever you need fresh handles, and always after deleting items. "
        "create_chart makes a new file, and export_chart turns a chart into CSV, Microsoft Project XML, or a PowerPoint slide.\n\n"
        "Paths are absolute. The Gantlett app on Linux and Windows doesn't yet pick up a change made to a chart it has open, "
        "and saving that chart from the app would overwrite the edit, so before editing a chart the person may "
        "have open, ask them to close it and reopen it afterwards. edit_chart refuses to act on a revision that "
        "is no longer what's on disk, rather than guess, so an edit the app has saved meanwhile is never overwritten.");
    return s;
}

QJsonArray definitions()
{
    return {createChartDefinition(), readChartDefinition(), editChartDefinition(), exportChartDefinition()};
}

} // namespace ChartTools
