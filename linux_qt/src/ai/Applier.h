#pragma once

#include "ChartOperation.h"
#include "model/ChartProject.h"

#include <QHash>

// The only place assistant output may change a chart (the Mac's ChartOperationApplier).
// It works on a copy, validates and clamps every field, and builds the result only from the
// model's own edit helpers and ChartCommand, never reimplementing scheduling. The caller
// commits the result as one undo step, so one Ctrl+Z reverts the whole reply.
namespace AI {

struct ApplyReport {
    int applied = 0;
    int skipped = 0;
    QStringList problems;
    QVector<QUuid> created;
    int destructiveCount = 0; // deleted items and resources, for the confirmation
    bool replacesChart = false; // an importChart replaced a non-empty chart
    QVector<QUuid> createdSheets; // tabs added or duplicated

    // Whether the batch must be confirmed before it lands, on a chart of `itemCount` items:
    // it replaces the chart, or deletes more than a handful, or more than half, of its items.
    bool isDestructive(int itemCount) const;
};

struct ApplyResult {
    ChartModel chart;
    ApplyReport report;
};

// `savedThemes` are the machine's (ThemeLibrary), which setTheme can name after the built-ins.
ApplyResult apply(const QVector<ChartOperation> &operations, const ChartModel &chart, const HandleTable &handles,
                  const QVector<ChartTheme> &savedThemes = {});

// A batch that may reach beyond one tab. Each operation acts on the tab its `sheet` names
// (`sheetID` when it names none), with that tab's own handle table; addSheet, renameSheet,
// and duplicateSheet act on the project. Every tab touched is finished exactly as a single
// chart is. Nothing deletes a tab.
struct ProjectApplyResult {
    ChartProject project;
    ApplyReport report;
};
ProjectApplyResult apply(const QVector<ChartOperation> &operations, const ChartProject &project, const QUuid &sheetID,
                         const QHash<QUuid, HandleTable> &handles, const QVector<ChartTheme> &savedThemes = {});

} // namespace AI
