#pragma once

#include "ChartOperation.h"
#include "model/ChartProject.h"

#include <QHash>

// The compact <chart_state> JSON sent with each turn, alongside the handle table that
// assigns its "#n" and "@n" handles (the Mac's ChartSnapshotEncoder). Rebuilt fresh every
// turn and never resent from a previous one.
namespace AI::ChartSnapshot {

inline constexpr int kMaxEncodedLength = 40000;

struct Result {
    QString json;
    HandleTable handles;
    // False when the budget forced dropping schedule items, not just notes and decorations.
    bool isComplete = true;
};

// Degrades to fit `maxLength` bytes: drop notes and dates, then decorations, then keep the
// longest prefix of items that fits, marked "truncated". The handle table still covers every
// item, so the model can name the rest.
// With `includeDesignReview`, the snapshot carries the app's design review (DesignReview)
// while it has room; it's the first thing to go when the chart doesn't fit. The port has no
// small-context backend, so its callers always include it.
// `savedThemes` are the machine's (ThemeLibrary), listed by name as "savedThemes" when there
// are any, so the assistant can choose one with setTheme.
Result encode(const ChartModel &chart, int maxLength = kMaxEncodedLength, bool includeDesignReview = true,
              const QVector<ChartTheme> &savedThemes = {});

// The snapshot of the tab `sheetID`, as encode() gives it, plus a "tabs" list naming every
// tab with a "$n" handle. With `includeOtherTabs`, the other tabs also carry a compact
// copy of their schedule, fitted into whatever budget the tab in front left over
// ("contentOmitted" when none did), so the assistant can read one tab while writing
// another. The tab in front keeps its full share: it's the one being talked about.
struct ProjectResult {
    QString json;
    HandleTable handles;                     // the tab in front's
    QHash<QUuid, HandleTable> sheetHandles;  // every tab's, for operations naming another
    bool isComplete = true;
};
ProjectResult encode(const ChartProject &project, const QUuid &sheetID, bool includeOtherTabs,
                     int maxLength = kMaxEncodedLength, bool includeDesignReview = true,
                     const QVector<ChartTheme> &savedThemes = {});

} // namespace AI::ChartSnapshot
