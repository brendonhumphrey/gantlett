#include "CriticalPath.h"

#include "Folding.h"

#include "Deadlines.h"

#include <algorithm>

CriticalPathAnalysis CriticalPathAnalysis::compute(const ChartModel &m)
{
    CriticalPathAnalysis a;
    QHash<QUuid, const GanttItem *> byID;
    for (const GanttItem &it : m.items)
        if (Kinds::isConnectable(it.kind)) {
            byID.insert(it.id, &it);
            if (!a.finish || it.finish() > *a.finish)
                a.finish = it.finish();
        }
    if (!a.finish)
        return a;

    QVector<const Dependency *> links;
    QHash<QUuid, QVector<const Dependency *>> outgoing, incoming;
    for (const Dependency &d : m.dependencies)
        if (byID.contains(d.from) && byID.contains(d.to)) {
            links.push_back(&d);
            outgoing[d.from].push_back(&d);
            incoming[d.to].push_back(&d);
        }

    // Successors before predecessors, so each late start reads off final ones. Anything
    // on a cycle (which an imported file isn't held to avoiding) never drains out and is
    // left unanalysed rather than looping.
    QHash<QUuid, int> remainingSuccessors;
    for (auto it = byID.cbegin(); it != byID.cend(); ++it)
        remainingSuccessors.insert(it.key(), outgoing.value(it.key()).size());
    QVector<QUuid> ready;
    for (auto it = remainingSuccessors.cbegin(); it != remainingSuccessors.cend(); ++it)
        if (it.value() == 0)
            ready.push_back(it.key());

    const QHash<QUuid, QDate> deadlines = Deadlines::latestStarts(m);
    QHash<QUuid, QDate> lateStart;
    QHash<QUuid, QDate> constraintOnPredecessor; // per link
    while (!ready.isEmpty()) {
        const QUuid id = ready.takeLast();
        const GanttItem *item = byID.value(id);
        // With nothing downstream, the only limits are the finish itself and any deadline.
        QDate latest = a.finish->addDays(-item->duration);
        if (const auto held = deadlines.constFind(id); held != deadlines.cend())
            latest = std::min(latest, *held);
        for (const Dependency *d : outgoing.value(id)) {
            const GanttItem *succ = byID.value(d->to);
            if (!lateStart.contains(d->to))
                continue;
            // The successor's anchored end at its latest; the predecessor's anchored end may
            // not pass it, walked back to a start where the link measures from its finish.
            const QDate successorDay = DependencyTypes::successorUsesFinish(d->type)
                                         ? lateStart.value(d->to).addDays(succ->duration)
                                         : lateStart.value(d->to);
            const QDate limit = DependencyTypes::predecessorUsesFinish(d->type) ? successorDay.addDays(-item->duration)
                                                                                : successorDay;
            constraintOnPredecessor.insert(d->id, limit);
            latest = std::min(latest, limit);
        }
        lateStart.insert(id, latest);
        for (const Dependency *d : incoming.value(id))
            if (--remainingSuccessors[d->from] == 0)
                ready.push_back(d->from);
    }

    // A task counted in working days (resources, or hours) has its slack counted in working
    // days too (v0.68): only the days somebody on it works count, so the weekend between a
    // Friday finish and a Monday successor is no room to slip.
    const auto countsWorkingDays = [&](const GanttItem &it) {
        return it.kind == ItemKind::Task && (m.isWorkingDayTask(it) || it.isEffortDriven());
    };
    const auto workingSlack = [&](const GanttItem &it, int calendarSlack) {
        if (!countsWorkingDays(it) || calendarSlack <= 0)
            return calendarSlack;
        int worked = 0;
        for (int k = 0; k < calendarSlack; ++k)
            if (m.worksOn(it, it.finish().addDays(k)))
                ++worked;
        return worked;
    };
    for (auto it = lateStart.cbegin(); it != lateStart.cend(); ++it) {
        const GanttItem *item = byID.value(it.key());
        const int slack = workingSlack(*item, int(item->start.daysTo(it.value())));
        a.slackDays.insert(it.key(), slack);
        if (countsWorkingDays(*item))
            a.workingDaySlack.insert(it.key());
        if (slack <= 0)
            a.criticalItems.insert(it.key());
    }
    for (const Dependency *d : links) {
        if (!a.isCritical(d->from) || !a.isCritical(d->to) || !constraintOnPredecessor.contains(d->id))
            continue;
        const GanttItem *predecessor = byID.value(d->from);
        if (workingSlack(*predecessor, int(predecessor->start.daysTo(constraintOnPredecessor.value(d->id)))) <= 0)
            a.criticalDependencies.insert(d->id);
    }
    return a;
}

CriticalPathAnalysis CriticalPathAnalysis::asSeen(const Folding &folding) const
{
    CriticalPathAnalysis seen = *this;
    for (auto h = folding.hiddenIn.cbegin(); h != folding.hiddenIn.cend(); ++h)
        if (isCritical(h.key()))
            seen.criticalItems.insert(h.value());
    for (auto link = folding.mergedInto.cbegin(); link != folding.mergedInto.cend(); ++link)
        if (std::any_of(link->cbegin(), link->cend(), [&](const QUuid &id) { return criticalDependencies.contains(id); }))
            seen.criticalDependencies.insert(link.key());
    return seen;
}
