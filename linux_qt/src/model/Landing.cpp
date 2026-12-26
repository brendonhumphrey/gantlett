#include "Landing.h"

#include "ChartModel.h"
#include "Operations.h"
#include "Scheduler.h"

#include <algorithm>

namespace Landing {

void setSpan(ChartModel &m, GanttItem &it, const QDate &start, const QDate &due)
{
    it.start = start;
    if (it.isEffortDriven())
        return; // its length is worked out from its hours
    it.duration = std::max(1, int(start.daysTo(due)) + 1);
    if (m.isWorkingDayTask(it))
        it.workDays = std::max(1, m.workingDayCount(it));
}

QDate lastDay(const GanttItem &it)
{
    return it.kind == ItemKind::Milestone ? it.start : it.start.addDays(std::max(1, it.duration) - 1);
}

int openRowBelow(ChartModel &m, int row)
{
    for (GanttItem &it : m.items)
        if (it.kind != ItemKind::TimeBar && it.row > row)
            ++it.row;
    Swimlanes::openRows(m.swimlanes, 1, row + 1, row);
    return row + 1;
}

int lastRow(const ChartModel &m)
{
    int last = -1;
    for (const GanttItem &it : m.items)
        if (it.kind != ItemKind::TimeBar)
            last = std::max(last, Ops::coveredRows(it).second);
    return last;
}

int footOf(const ChartModel &m, const QUuid &summary, const QSet<QUuid> &except)
{
    const GanttItem *s = m.find(summary);
    int foot = s ? s->row : lastRow(m);
    for (const QUuid &id : Scheduler::descendants(m, summary)) {
        const GanttItem *it = m.find(id);
        if (it && !except.contains(id) && !(it->external && it->external->part == kDuePart))
            foot = std::max(foot, it->row);
    }
    return foot;
}

QSet<QUuid> withContents(const ChartModel &m, const QUuid &item)
{
    QSet<QUuid> out{item};
    for (const QUuid &id : Scheduler::descendants(m, item))
        out.insert(id);
    return out;
}

void moveBelow(ChartModel &m, const QUuid &item, const QUuid &parent, int foot)
{
    const QSet<QUuid> block = withContents(m, item);
    const int top = m.find(item)->row;
    int rows = 1;
    for (const QUuid &id : block)
        rows = std::max(rows, m.find(id)->row - top + 1);
    for (GanttItem &it : m.items) {
        if (block.contains(it.id))
            it.row = foot + 1 + std::max(0, it.row - top);
        else if (it.kind != ItemKind::TimeBar && it.row > foot)
            it.row += rows;
    }
    Swimlanes::openRows(m.swimlanes, rows, foot + 1, foot);
    m.find(item)->parent = parent;
}

void become(GanttItem &it, ItemKind kind)
{
    if (it.kind == kind)
        return;
    it.kind = kind;
    if (it.themeColor.source == ThemeColor::Source::KindDefault)
        it.color = GanttItem::defaultColor(kind);
}

void settle(ChartModel &m)
{
    Scheduler::normalize(m);
    Ops::extendBounds(m);
}

} // namespace Landing
