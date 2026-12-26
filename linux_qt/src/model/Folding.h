#pragma once

#include "ChartModel.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QUuid>
#include <algorithm>

// Collapsed summaries fold the row axis, as hidden weekends fold the day axis: what they hold
// isn't drawn and its rows take no height, but nothing's row changes, so expanding one puts
// everything back exactly. See "Collapsing" under UI Style in docs/spec/ui-style.md.
//
// A filter (see ChartFilter) hides what doesn't match it in the same way, and while one is on
// nothing is collapsed.
//
// A "lane" is a row as seen: row numbers with the folded ones left out.
struct Folding {
    // Each hidden object, and the collapsed summary standing for it (the outermost, which is
    // the one that can be seen), with that summary's row.
    QHash<QUuid, QUuid> hiddenIn;
    QHash<QUuid, int> summaryRow;
    // What a filter hides, which nothing stands for.
    QSet<QUuid> filteredOut;
    // The rows that take no height, in order: those holding only hidden objects, and the
    // empty ones among them. A row with anything else on it stays.
    QList<int> rows;

    // Links into a collapsed summary that join the same two objects as seen, drawn as one:
    // the link that stands for each lot, with the others, and all those others.
    QHash<QUuid, QList<QUuid>> mergedInto;
    QSet<QUuid> merged;

    static Folding compute(const ChartModel &m);

    bool isEmpty() const { return hiddenIn.isEmpty() && filteredOut.isEmpty() && rows.isEmpty(); }
    bool isHidden(const QUuid &id) const { return hiddenIn.contains(id) || filteredOut.contains(id); }
    bool isFolded(int row) const { return !rows.isEmpty() && std::binary_search(rows.cbegin(), rows.cend(), row); }
    // The row an object is drawn on: a hidden one's is its summary's.
    int rowOf(const GanttItem &it) const
    {
        const auto s = hiddenIn.constFind(it.id);
        return s == hiddenIn.constEnd() ? it.row : summaryRow.value(*s, it.row);
    }
    // The object seen for this one: itself, or the collapsed summary it's hidden in.
    QUuid shown(const QUuid &id) const { return hiddenIn.value(id, id); }
    // A link shows unless both its ends are seen as one object, or another link stands for
    // it, or a filter hides either.
    bool showsLink(const Dependency &d) const
    {
        return !filteredOut.contains(d.from) && !filteredOut.contains(d.to) && shown(d.from) != shown(d.to) && !merged.contains(d.id);
    }
    double laneOfRow(double row) const;
    double rowOfLane(double lane) const;
};

namespace Ops {

// Whether a summary can be collapsed: it holds something.
bool canCollapse(const ChartModel &m, const QUuid &summary);
void setCollapsed(ChartModel &m, const QList<QUuid> &summaries, bool collapsed);
// Every summary holding something, at every level.
QList<QUuid> collapsible(const ChartModel &m);

// Outline levels: at level 1 only what's in no summary shows, at 2 what the outermost ones
// hold as well, and so on. How many the chart has, the last showing everything.
int outlineLevels(const ChartModel &m);
// Opens every summary above `level` and closes the rest, those out of sight too, so opening
// one by hand then shows just the level beneath it.
void setOutlineLevel(ChartModel &m, int level);
// The level the chart is seen at, or 0 when summaries at one depth differ.
int outlineLevel(const ChartModel &m);

} // namespace Ops
