#pragma once

#include "ChartMetrics.h"

#include <QList>
#include <QRectF>
#include <QSet>
#include <QUuid>
#include <QVector>

// A summary task as a container: the rows it holds, the region that shows them, and what a
// drag into or out of that region does. See "Grouping" under UI Style in docs/spec/ui-style.md.
namespace Grouping {

// The rows a summary holds: its own, its descendants', and any empty ones between them. A row
// only an outsider sits on isn't the group's, even among its children. For a `landing`, also
// the row below the last, when nothing else is on it, so something can be put at the end,
// unless that's in another swimlane (not for a collapsed one, whose last row can't be seen: only its bar takes a drop).
QSet<int> rows(const ChartModel &m, const QUuid &summary, bool landing = false);

// The region on the page: one rectangle for each run of the group's rows.
QVector<QRectF> region(const ChartModel &m, const ChartMetrics &cm, const QUuid &summary);

// What a drag does to its object's place in the outline.
struct Drop {
    bool changes = false;
    QUuid from; // the summary it was in, or null
    QUuid to;   // the summary it goes into, or null for none
};

// Where `id`, which `base` may not hold yet (a palette drop), goes by landing where it is in
// `landed`. It joins the innermost group whose rows it lands on, whenever in time that is
// (phases follow one another, so a task from another is usually off to one side), and leaves
// its own by landing clear of that group's rows. A move only in time changes nothing, and nor
// does dragging a summary. `dragged` is everything in hand, which can't be joined.
Drop dropFor(const ChartModel &base, const ChartModel &landed, const QUuid &id, const QSet<QUuid> &dragged);

// Puts `ids`, already where they were dropped, into `to`. Landing on a row that's taken opens
// a gap for them there, and landing on the summary's own bar puts them just beneath it.
void join(ChartModel &m, const QList<QUuid> &ids, const QUuid &to);

// Applies a drag of `selection` led by `primary`: where the primary goes, the rest go with it,
// and when it only leaves its group, each of the others leaves if it's clear of its own too.
Drop land(const ChartModel &base, ChartModel &landed, const QUuid &primary, const QSet<QUuid> &selection);

// The chart with a drag or nudge of `dragged`, led by `primary`, applied: `moving` in time and
// `leads` down the page too, as Ops::moveCarrying. `lanes` counts rows as seen, so what's moved
// passes over folded rows rather than into them, and a collapsed summary takes its folded rows
// along, opening room for them where it lands. With `drop`, landing in or out of a group
// changes what's in it (land).
ChartModel moved(const ChartModel &base, const QSet<QUuid> &moving, const QSet<QUuid> &leads, const QSet<QUuid> &dragged,
                 const QUuid &primary, int columns, int lanes, Drop *drop);

} // namespace Grouping
