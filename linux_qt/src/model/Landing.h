#pragma once

#include "Types.h"

#include <QDate>
#include <QSet>
#include <QString>
#include <QUuid>

struct ChartModel;
struct GanttItem;

// Putting what comes from somewhere else on a chart that's already in use, shared by GitLab's
// refresh and an imported file's update: spans by their first and last days, and rows opened
// for what lands without disturbing the rest.
namespace Landing {

// The part of a GitLab milestone that closes its summary (ExternalRef::part).
inline const QString kDuePart = QStringLiteral("due");

// Makes an item run from `start` to `due`, both included. An effort-driven task's length stays
// worked out from its hours.
void setSpan(ChartModel &m, GanttItem &it, const QDate &start, const QDate &due);
QDate lastDay(const GanttItem &it);

// Makes room for a row below `row` and returns it.
int openRowBelow(ChartModel &m, int row);
int lastRow(const ChartModel &m);
// The last row a summary holds, above the milestone that closes it.
int footOf(const ChartModel &m, const QUuid &summary, const QSet<QUuid> &except = {});
// An item and everything in it.
QSet<QUuid> withContents(const ChartModel &m, const QUuid &item);
// Puts an item in `parent` (or in nothing) on the row below `foot`, with all it holds.
void moveBelow(ChartModel &m, const QUuid &item, const QUuid &parent, int foot);

// Changes an item's kind. Its look, where nobody chose one, follows what it has become.
void become(GanttItem &it, ItemKind kind);

// Settles a chart things have landed on, and grows it to hold them.
void settle(ChartModel &m);

} // namespace Landing
