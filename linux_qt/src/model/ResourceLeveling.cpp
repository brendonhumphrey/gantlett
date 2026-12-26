#include "ResourceLeveling.h"

#include <QHash>
#include <algorithm>
#include <cmath>

namespace ResourceLeveling {

namespace {

// Which whole days each resource is already committed to. One resource on one day is one
// task's worth of its time, the rule the utilisation graph reads over-allocation by.
// Bookings are counted, so a pushed task outside the scope can give its old days back
// without freeing a day another task still holds.
class Ledger
{
public:
    bool isFree(const QUuid &r, qint64 day) const { return m_booked.value(r).value(day) == 0; }
    void book(const QUuid &r, qint64 day) { ++m_booked[r][day]; }
    void release(const QUuid &r, qint64 day)
    {
        auto days = m_booked.find(r);
        if (days != m_booked.end() && days->value(day) > 0)
            --(*days)[day];
    }

private:
    QHash<QUuid, QHash<qint64, int>> m_booked;
};

// The allocation as real resources, duplicates dropped.
QVector<const Resource *> levelingResources(const ChartModel &m, const GanttItem &it)
{
    QVector<const Resource *> out;
    if (it.kind != ItemKind::Task)
        return out;
    QSet<QUuid> seen;
    for (const QUuid &id : it.resourceIDs)
        if (!seen.contains(id)) {
            seen.insert(id);
            if (const Resource *r = m.findResource(id))
                out.push_back(r);
        }
    return out;
}

// A day a resource doesn't work (a day off, a holiday, its leave) asks nothing of it, so it
// can't clash and isn't booked.
bool hasConflict(const ChartModel &m, const GanttItem &probe, const QVector<const Resource *> &resources, const Ledger &ledger)
{
    for (QDate d = probe.start; d < probe.finish(); d = d.addDays(1))
        for (const Resource *r : resources)
            if (m.resourceWorksOn(*r, d) && !ledger.isFree(r->id, d.toJulianDay()))
                return true;
    return false;
}

void book(const ChartModel &m, const GanttItem &it, const QVector<const Resource *> &resources, Ledger &ledger,
          bool releasing = false)
{
    if (resources.isEmpty())
        return;
    for (const GanttItem &one : m.occurrences(it))
        for (QDate d = one.start; d < one.finish(); d = d.addDays(1))
            for (const Resource *r : resources)
                if (m.resourceWorksOn(*r, d)) {
                    if (releasing)
                        ledger.release(r->id, d.toJulianDay());
                    else
                        ledger.book(r->id, d.toJulianDay());
                }
}

// Who claims days first: the one the plan already starts earlier, then the longer (the
// harder to fit), then the higher on the chart, then by id so a pass is repeatable.
bool priority(const GanttItem *a, const GanttItem *b)
{
    if (a->start != b->start)
        return a->start < b->start;
    if (a->duration != b->duration)
        return a->duration > b->duration;
    if (a->row != b->row)
        return a->row < b->row;
    return a->id.toString(QUuid::WithoutBraces).toUpper() < b->id.toString(QUuid::WithoutBraces).toUpper();
}

// Tasks and milestones with nothing placed before a predecessor, so each floor is read off
// positions already final. Among the ready ones, the highest priority goes first.
QVector<QUuid> levelingOrder(const ChartModel &m)
{
    QVector<const GanttItem *> scheduled;
    for (const GanttItem &it : m.items)
        if (it.kind == ItemKind::Task || it.kind == ItemKind::Milestone)
            scheduled.push_back(&it);
    std::sort(scheduled.begin(), scheduled.end(), priority);

    QHash<QUuid, int> waitingOn;
    for (const GanttItem *it : scheduled)
        waitingOn.insert(it->id, 0);
    for (const Dependency &d : m.dependencies)
        if (waitingOn.contains(d.from) && waitingOn.contains(d.to))
            waitingOn[d.to] += 1;

    QVector<QUuid> order;
    while (order.size() < scheduled.size()) {
        const GanttItem *next = nullptr;
        for (const GanttItem *it : scheduled)
            if (waitingOn.contains(it->id) && waitingOn.value(it->id) == 0) {
                next = it;
                break;
            }
        if (!next)
            break;
        waitingOn.remove(next->id);
        order.push_back(next->id);
        for (const Dependency &d : m.dependencies)
            if (d.from == next->id && waitingOn.contains(d.to))
                waitingOn[d.to] -= 1;
    }
    // A cycle (which linking refuses to create) is levelled imperfectly, not dropped.
    for (const GanttItem *it : scheduled)
        if (waitingOn.contains(it->id))
            order.push_back(it->id);
    return order;
}

// How far past its earliest start a task may be pushed looking for a clear day: the
// chart's span plus all its work, the worst case being every task queued behind one
// over-subscribed resource. Capped so a pathological chart can't grind.
int horizon(const ChartModel &m)
{
    if (m.items.isEmpty())
        return 64;
    QDate earliest = m.items.first().start, latest = m.items.first().finish();
    qint64 work = 0;
    for (const GanttItem &it : m.items) {
        earliest = std::min(earliest, it.start);
        latest = std::max(latest, it.finish());
        if (it.kind == ItemKind::Task)
            work += std::max(0, it.duration);
    }
    return int(std::min<qint64>(20000, earliest.daysTo(latest) + work + 64));
}

} // namespace

QSet<QUuid> levelableItemIDs(const ChartModel &m, const QSet<QUuid> *scope)
{
    QSet<QUuid> out;
    for (const GanttItem &it : m.items)
        if (it.kind == ItemKind::Task && !it.resourceIDs.isEmpty() && !it.isRepeating() && (!scope || scope->contains(it.id)))
            out.insert(it.id);
    return out;
}

std::optional<QDate> dependencyFloor(const ChartModel &m, const GanttItem &item)
{
    std::optional<QDate> floor;
    for (const Dependency &d : m.dependencies) {
        if (d.to != item.id)
            continue;
        const GanttItem *pred = m.find(d.from);
        if (!pred)
            continue;
        const QDate driving = DependencyTypes::predecessorUsesFinish(d.type) ? pred->finish() : pred->start;
        const QDate earliest = DependencyTypes::successorUsesFinish(d.type) ? driving.addDays(-item.duration) : driving;
        if (!floor || earliest > *floor)
            floor = earliest;
    }
    return floor;
}

Outcome level(ChartModel &m, const QSet<QUuid> *scope)
{
    const QSet<QUuid> movable = levelableItemIDs(m, scope);
    Outcome outcome;
    outcome.considered = movable.size();
    std::optional<QDate> windowStart;
    for (const GanttItem &it : m.items)
        if (movable.contains(it.id) && (!windowStart || it.start < *windowStart))
            windowStart = it.start;
    if (!windowStart)
        return outcome;

    const int searchHorizon = horizon(m);
    Ledger ledger;
    // Everything that won't move is booked up front, so a task placed early in the pass
    // sees the days a later, out-of-scope task holds.
    for (const GanttItem &it : m.items)
        if (!movable.contains(it.id))
            book(m, it, levelingResources(m, it), ledger);

    for (const QUuid &id : levelingOrder(m)) {
        GanttItem *it = m.find(id);
        if (!it)
            continue;
        const GanttItem before = *it;
        const QDate previousStart = it->start;
        const int previousDuration = it->duration;
        const std::optional<QDate> floor = dependencyFloor(m, *it);
        const QVector<const Resource *> resources = levelingResources(m, *it);

        if (movable.contains(id)) {
            const QDate lowerBound = floor ? std::max(*windowStart, *floor) : *windowStart;
            QSet<int> workingWeekdays;
            for (const Resource *r : resources)
                workingWeekdays.unite(r->workCalendar.workingWeekdays);
            GanttItem probe = *it;
            bool placed = false;
            for (int offset = 0; offset <= searchHorizon && !placed; ++offset) {
                probe.start = lowerBound.addDays(offset);
                probe.duration = m.derivedDuration(probe).value_or(it->duration);
                // A start nobody on the task works (a day off, a holiday, or leave) buys no progress
                // and only pads the span.
                if (!workingWeekdays.isEmpty()
                    && std::none_of(resources.begin(), resources.end(),
                                    [&](const Resource *r) { return m.resourceWorksOn(*r, probe.start); }))
                    continue;
                placed = !hasConflict(m, probe, resources, ledger);
            }
            if (!placed) {
                // Nothing within the horizon could take it: as early as its predecessors
                // allow, with the clash left for the graph to show.
                probe.start = lowerBound;
                probe.duration = m.derivedDuration(probe).value_or(it->duration);
                outcome.unresolved.insert(id);
            }
            it->start = probe.start;
            it->duration = probe.duration;
        } else if (floor && it->start < *floor) {
            // Push-only, as a drag would: outside the scope, but not ahead of a predecessor
            // levelling pushed past it.
            it->start = *floor;
            if (const auto span = m.derivedDuration(*it))
                it->duration = *span;
        }

        const bool moved = it->start != previousStart || it->duration != previousDuration;
        if (moved)
            outcome.moved.insert(id);
        if (movable.contains(id)) {
            book(m, *it, resources, ledger);
        } else if (moved) {
            // Booked up front where it was; now it's somewhere else.
            book(m, before, resources, ledger, true);
            book(m, *it, resources, ledger);
        }
    }

    // A chart over-allocated end to end gets longer; keep it on the page.
    for (const GanttItem &it : m.items)
        m.projectEnd = std::max(m.projectEnd, m.seriesFinish(it));
    return outcome;
}

} // namespace ResourceLeveling
