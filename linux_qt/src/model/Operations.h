#pragma once

#include "ChartModel.h"

#include <functional>
#include <QJsonObject>
#include <QList>
#include <QSet>

// Pure edits on a ChartModel. The canvas, inspector and menus all go through these,
// so a live drag preview and its committed result are always the same computation.
namespace Ops {

// "Task", then "Task-1", "Task-2", ... based on names already used by that kind.
QString uniqueName(const ChartModel &m, ItemKind kind);

// Everything that moves when `selection` is dragged: summaries carry their descendants,
// scheduling primitives carry their whole dependency-connected chain.
QSet<QUuid> moveSet(const ChartModel &m, const QList<QUuid> &selection);

// Shift items in time and row. Rows are clamped so nothing goes above row 0.
void moveItems(ChartModel &m, const QSet<QUuid> &ids, int dDays, int dRows);
// As moveItems, but along the chart's axis: `dColumns` columns, which are whole days, or
// weekdays when the chart hides weekends (TimeScale::shifted). What a drag or nudge commits.
void shiftItems(ChartModel &m, const QSet<QUuid> &ids, int dColumns, int dRows);
// A drag or nudge of `selection`: what's selected, and a summary's descendants, move in time
// and row; what's only linked to them follows in time and keeps its rows.
void moveSelection(ChartModel &m, const QList<QUuid> &selection, int dColumns, int dRows);
// The same for a drag, which works out once what it carries: all of `moving` in time (its
// moveSet), and only `leads` (the selection with its descendants) across rows.
void moveCarrying(ChartModel &m, const QSet<QUuid> &moving, const QSet<QUuid> &leads, int dColumns, int dRows);

// Grow the project's start/end span to contain every object.
void extendBounds(ChartModel &m);

// Delete items and any relationships touching them. Children of a deleted summary are
// re-parented to that summary's own parent (top level for an un-nested summary).
void deleteItems(ChartModel &m, const QSet<QUuid> &ids);

// Group two or more scheduling primitives under a new summary, inserted as a new row
// directly above the topmost member. Returns the new summary's id, or null.
QUuid group(ChartModel &m, const QList<QUuid> &ids);
bool canGroup(const ChartModel &m, const QList<QUuid> &ids);
void ungroup(ChartModel &m, const QUuid &summary);

// Tab and Shift+Tab. Indent puts each of `ids` into the nearest summary above it at its own
// level, leaving it on its row; outdent takes each up a level, out of its summary, and moves
// one that would be left among that summary's remaining children to just below them. An item
// whose summary is also in `ids` comes along with it. indent returns the summaries joined.
QList<QUuid> indent(ChartModel &m, const QList<QUuid> &ids);
bool canIndent(const ChartModel &m, const QList<QUuid> &ids);
void outdent(ChartModel &m, const QList<QUuid> &ids);
bool canOutdent(const ChartModel &m, const QList<QUuid> &ids);

// Null parent means top level. Invalid nestings are ignored.
void setParent(ChartModel &m, const QUuid &child, const QUuid &parent);

enum class Align { Left, HCenter, Right, Top, Middle, Bottom };
void align(ChartModel &m, const QList<QUuid> &ids, Align how);
// Match the first-selected item's width (duration) / height.
void matchWidth(ChartModel &m, const QList<QUuid> &ids);
void matchHeight(ChartModel &m, const QList<QUuid> &ids);

// Layout tidying, as the Mac's Layout.swift. Distribute spaces three or more items evenly
// between the outermost two (start dates on whole days, leaving out summaries and
// separators; rows, leaving out time bars). Sort Rows by Start Date orders every level of the
// outline by start, summaries above their children, back into the rows schedule items used.
// Remove Empty Rows closes up every row nothing sits on. Each returns whether it changed anything.
bool distributeHorizontally(ChartModel &m, const QSet<QUuid> &ids);
bool distributeVertically(ChartModel &m, const QSet<QUuid> &ids);
bool sortRowsByStart(ChartModel &m);
bool removeEmptyRows(ChartModel &m);
// The rows an item covers: its own, and for a tall text, callout, or text box the rows its
// height reaches into either side.
std::pair<int, int> coveredRows(const GanttItem &it);

void bringToFront(ChartModel &m, const QSet<QUuid> &ids);
void sendToBack(ChartModel &m, const QSet<QUuid> &ids);

// Selection plus every descendant of any selected summary, in model order.
QList<QUuid> withDescendants(const ChartModel &m, const QList<QUuid> &ids);

// Clipboard payload: items (with descendants) and the relationships among them.
QJsonObject copySubset(const ChartModel &m, const QList<QUuid> &ids);
// Adds fresh copies offset by (dDays, dRows); returns their ids. A copy stands for nothing
// elsewhere (docs/spec/external-ids.md) unless `keepsReference` says so, as a cut's does.
QList<QUuid> pasteSubset(ChartModel &m, const QJsonObject &payload, int dDays, int dRows,
                         const std::function<bool(const ExternalRef &)> &keepsReference = {});

} // namespace Ops
