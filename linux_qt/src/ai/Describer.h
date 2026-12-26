#pragma once

#include "ChartOperation.h"

#include <QStringList>

// Words a batch the way the person would say it, one line per operation ("Add task “Design”
// from 2026-10-05 for 14 days", "Link “Design” → “Build”"), as the Mac's
// ChartOperationDescriber does, word for word. It describes what was *proposed*; the
// applier still decides what lands. gantlett-mcp returns these as an edit's changes.
namespace AI::Describer {
QStringList describe(const QVector<ChartOperation> &operations, const ChartModel &chart, const HandleTable &handles);
} // namespace AI::Describer
