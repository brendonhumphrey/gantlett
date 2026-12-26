#pragma once

#include "ChartOperation.h"

// Pulls the batch out of free-form reply text (the Mac's JSONExtractor): the CLI backend
// can't use tool use, so it replies with prose and, ideally, a fenced JSON block, and the
// API backend's plain-text fallback needs the same robustness. The last fenced block that
// decodes wins, then the last brace-balanced object; only a candidate that really has an
// "operations" key counts, so a stray JSON blob can't pass for an empty batch.
namespace AI::JsonExtractor {
std::optional<OperationBatch> firstBatch(const QString &text);
// The reply as the person should read it: without the batch it carried, which is what's left
// of a CLI reply when the batch has no summary. Only JSON that decodes as a batch is removed.
QString prose(const QString &text);
} // namespace AI::JsonExtractor
