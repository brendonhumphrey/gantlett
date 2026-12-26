#pragma once

#include "ChartModel.h"
#include "ResourceLeveling.h"

#include <QSet>

// The whole-chart commands that aren't one object's edit: levelling, baselining,
// importing a plan, and layout tidying (the Mac's ChartCommand). Each is spelled once here, so the menu bar,
// the toolbar, a context menu, and the assistant all mean the same thing by "level these"
// or "set the baseline", down to what the command turns on and what its undo step is
// called. A command is pure: it takes a chart and hands back a new one, for the caller to
// commit as one undo step under `actionName`.
struct ChartCommand {
    enum class Kind {
        LevelResources, SetBaseline, ClearBaseline, ImportChart,
        DistributeHorizontally, DistributeVertically, SortRowsByStart, RemoveEmptyRows,
        AddSwimlane, SwimlanesFromPhases, MoveSwimlane, ResizeSwimlane, DeleteSwimlane,
        SetFilter, Reveal, SeparateOccurrences,
        AddBaseline, CompareBaseline, RenameBaseline, DeleteBaseline
    };

    Kind kind;
    std::optional<QSet<QUuid>> scope; // the whole chart when empty; Distribute's items
    ChartModel imported;              // ImportChart only
    QUuid swimlane = {};                // the one acted on, or that AddSwimlane goes beneath
    int amount = 0;                   // MoveSwimlane's place among them, or ResizeSwimlane's rows
    std::optional<ChartFilter> filter = {}; // SetFilter only
    QUuid baseline = {};              // the one compared, renamed, or deleted
    QString name = {};                // AddBaseline's (empty for the next number) and RenameBaseline's

    static ChartCommand level(std::optional<QSet<QUuid>> scope = std::nullopt) { return {Kind::LevelResources, std::move(scope), {}}; }
    static ChartCommand setBaseline(std::optional<QSet<QUuid>> scope = std::nullopt) { return {Kind::SetBaseline, std::move(scope), {}}; }
    static ChartCommand clearBaseline(std::optional<QSet<QUuid>> scope = std::nullopt) { return {Kind::ClearBaseline, std::move(scope), {}}; }
    // Records the current plan as a further baseline, keeping the others, and compares against
    // it (see Baseline::add).
    static ChartCommand addBaseline(const QString &name = {}, std::optional<QSet<QUuid>> scope = std::nullopt) { return {.kind = Kind::AddBaseline, .scope = std::move(scope), .imported = {}, .name = name}; }
    // Compares against another of the chart's baselines, and shows it.
    static ChartCommand compareBaseline(const QUuid &id) { return {.kind = Kind::CompareBaseline, .scope = {}, .imported = {}, .baseline = id}; }
    static ChartCommand renameBaseline(const QUuid &id, const QString &to) { return {.kind = Kind::RenameBaseline, .scope = {}, .imported = {}, .baseline = id, .name = to}; }
    // Forgets one of the chart's baselines whole.
    static ChartCommand deleteBaseline(const QUuid &id) { return {.kind = Kind::DeleteBaseline, .scope = {}, .imported = {}, .baseline = id}; }
    static ChartCommand importChart(ChartModel chart) { return {Kind::ImportChart, std::nullopt, std::move(chart)}; }
    // Spaces three or more items evenly between the outermost two (Ops::distribute*).
    static ChartCommand distributeHorizontally(QSet<QUuid> ids) { return {Kind::DistributeHorizontally, std::move(ids), {}}; }
    static ChartCommand distributeVertically(QSet<QUuid> ids) { return {Kind::DistributeVertically, std::move(ids), {}}; }
    static ChartCommand sortRowsByStart() { return {Kind::SortRowsByStart, std::nullopt, {}}; }
    static ChartCommand removeEmptyRows() { return {Kind::RemoveEmptyRows, std::nullopt, {}}; }
    // Swimlanes (see ChartModel's functions of the same names).
    static ChartCommand addSwimlane(QSet<QUuid> round, const QUuid &beneath = {}) { return {Kind::AddSwimlane, std::move(round), {}, beneath}; }
    static ChartCommand swimlanesFromPhases() { return {Kind::SwimlanesFromPhases, std::nullopt, {}}; }
    static ChartCommand moveSwimlane(const QUuid &id, int to) { return {Kind::MoveSwimlane, std::nullopt, {}, id, to}; }
    static ChartCommand resizeSwimlane(const QUuid &id, int rows) { return {Kind::ResizeSwimlane, std::nullopt, {}, id, rows}; }
    static ChartCommand deleteSwimlane(const QUuid &id) { return {Kind::DeleteSwimlane, std::nullopt, {}, id}; }

    // Shows only what the filter matches, or everything when there's none or it asks for nothing.
    static ChartCommand setFilter(std::optional<ChartFilter> filter) { return {Kind::SetFilter, std::nullopt, {}, {}, 0, std::move(filter)}; }
    // Brings hidden items into view (see ChartModel::reveal).
    static ChartCommand reveal(QSet<QUuid> ids) { return {Kind::Reveal, std::move(ids), {}}; }

    // Makes each occurrence of the repeating items an object of its own (Recurrences::separate).
    static ChartCommand separateOccurrences(QSet<QUuid> ids) { return {Kind::SeparateOccurrences, std::move(ids), {}}; }

    struct Result {
        ChartModel chart;
        QString actionName;
        std::optional<ResourceLeveling::Outcome> leveling;
    };
    // Nothing when the command had nothing to do, so a caller never records an undo step
    // that changes nothing.
    std::optional<Result> run(const ChartModel &chart) const;

    // A scoped command says so, matching the menu bar's pairs.
    QString actionName() const;
};
