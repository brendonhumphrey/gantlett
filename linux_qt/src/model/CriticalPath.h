#pragma once

#include "ChartModel.h"

#include <QHash>
#include <QSet>

// Which items and relationships can't slip without the plan finishing later or a deadline
// being missed, and how far everything else could (the Mac's CriticalPathAnalysis).
//
// Items sit where the user put them and a relationship is only a floor, so the items'
// own positions already are the early schedule, and the analysis is the backward half of
// the critical-path method: working back from the finish, the latest each item could
// start without making the plan finish later or missing a deadline (Deadlines). The gap to where it does start is its
// slack; none makes it critical. Only tasks and milestones take part, being the only
// kinds a relationship joins.
struct Folding;

struct CriticalPathAnalysis {
    // Slack in days per task and milestone. Negative where a deadline is already missed or a
    // link broken, which counts as critical, being past the point where slipping costs something.
    QHash<QUuid, int> slackDays;
    QSet<QUuid> criticalItems;
    // The items whose slack counts working days rather than calendar days (v0.68).
    QSet<QUuid> workingDaySlack;
    // Links with both ends critical *and* the predecessor hard against this constraint:
    // two critical items joined by a link with a gap are critical by some other route.
    QSet<QUuid> criticalDependencies;
    std::optional<QDate> finish; // when the last task or milestone finishes

    static CriticalPathAnalysis compute(const ChartModel &m);
    // The same with rows folded away: a collapsed summary speaks for the critical work in it,
    // and a link standing for several is critical if any of them is.
    CriticalPathAnalysis asSeen(const Folding &folding) const;

    bool isCritical(const QUuid &id) const { return criticalItems.contains(id); }
    std::optional<int> slack(const QUuid &id) const
    {
        return slackDays.contains(id) ? std::optional(slackDays.value(id)) : std::nullopt;
    }

    // The one red every renderer outlines the path in, and how far it stands proud.
    static QColor highlightColor() { return QColor::fromRgbF(0.86, 0.16, 0.14); }
    static constexpr double kHaloWidth = 2.5;
};
