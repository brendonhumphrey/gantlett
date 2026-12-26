#include "Scheduler.h"

#include <QHash>
#include <QQueue>

namespace Scheduler {

void forwardPass(ChartModel &m)
{
    QHash<QUuid, int> index;
    for (int i = 0; i < m.items.size(); ++i)
        index.insert(m.items[i].id, i);

    QHash<QUuid, QVector<const Dependency *>> outgoing;
    QHash<QUuid, int> indegree;
    for (const Dependency &d : m.dependencies) {
        if (!index.contains(d.from) || !index.contains(d.to))
            continue;
        outgoing[d.from].push_back(&d);
        indegree[d.to] += 1;
        indegree.insert(d.from, indegree.value(d.from, 0));
    }

    QQueue<QUuid> ready;
    for (auto it = indegree.cbegin(); it != indegree.cend(); ++it)
        if (it.value() == 0)
            ready.enqueue(it.key());

    // Nodes caught in a cycle never become ready and are left alone; cycles are
    // rejected on creation, so this only guards against a hand-edited file.
    while (!ready.isEmpty()) {
        const QUuid u = ready.dequeue();
        const GanttItem &pred = m.items[index.value(u)];
        for (const Dependency *d : outgoing.value(u)) {
            GanttItem &succ = m.items[index.value(d->to)];
            const QDate anchor = DependencyTypes::predecessorUsesFinish(d->type) ? pred.finish() : pred.start;
            if (DependencyTypes::successorUsesFinish(d->type)) {
                if (succ.finish() < anchor)
                    succ.start = anchor.addDays(-succ.duration);
            } else if (succ.start < anchor) {
                succ.start = anchor;
            }
            if (--indegree[d->to] == 0)
                ready.enqueue(d->to);
        }
    }
}

namespace {

void rollupOne(ChartModel &m, const QUuid &id, QSet<QUuid> &visiting, QSet<QUuid> &done)
{
    if (done.contains(id) || visiting.contains(id))
        return;
    visiting.insert(id);
    const QVector<QUuid> kids = m.childrenOf(id);
    for (const QUuid &k : kids) {
        const GanttItem *kid = m.find(k);
        if (kid && kid->kind == ItemKind::Summary)
            rollupOne(m, k, visiting, done);
    }
    visiting.remove(id);
    done.insert(id);

    if (kids.isEmpty())
        return; // an empty summary keeps its last span
    QDate first, last;
    double weighted = 0, weight = 0, plain = 0;
    for (const QUuid &k : kids) {
        const GanttItem *kid = m.find(k);
        if (!kid)
            continue;
        if (!first.isValid() || kid->start < first)
            first = kid->start;
        // A series weighs as much as all its occurrences.
        const QVector<GanttItem> series = m.occurrences(*kid);
        const QDate finish = series.last().finish();
        if (!last.isValid() || finish > last)
            last = finish;
        const double length = double(kid->duration) * series.size();
        weighted += kid->percentComplete * length;
        weight += length;
        plain += kid->percentComplete;
    }
    GanttItem *s = m.find(id);
    if (!s || !first.isValid())
        return;
    s->start = first;
    s->duration = int(first.daysTo(last));
    s->percentComplete = weight > 0 ? weighted / weight : plain / kids.size();
}

} // namespace

void rollupSummaries(ChartModel &m)
{
    // Children pointing at something that is no longer a summary become top-level.
    for (GanttItem &it : m.items) {
        if (it.parent.isNull())
            continue;
        const GanttItem *p = m.find(it.parent);
        if (!p || p->kind != ItemKind::Summary || p->id == it.id)
            it.parent = QUuid();
    }
    QSet<QUuid> visiting, done;
    QVector<QUuid> summaries;
    for (const GanttItem &it : m.items)
        if (it.kind == ItemKind::Summary)
            summaries.push_back(it.id);
    for (const QUuid &id : summaries)
        rollupOne(m, id, visiting, done);
    // A collapsed summary left with nothing in it opens, or whatever joined it next would
    // vanish into what looks like an ordinary one.
    for (GanttItem &it : m.items)
        if (it.isCollapsed && m.childrenOf(it.id).isEmpty())
            it.isCollapsed = false;
}

void propagateShifts(ChartModel &m, const QHash<QUuid, SpanChange> &changes)
{
    QHash<QUuid, int> index;
    for (int i = 0; i < m.items.size(); ++i)
        index.insert(m.items[i].id, i);
    QHash<QUuid, QVector<const Dependency *>> incoming, outgoing;
    QHash<QUuid, int> indegree;
    for (const GanttItem &it : m.items)
        indegree.insert(it.id, 0);
    for (const Dependency &d : m.dependencies) {
        if (!index.contains(d.from) || !index.contains(d.to))
            continue;
        incoming[d.to].push_back(&d);
        outgoing[d.from].push_back(&d);
        indegree[d.to] += 1;
    }
    // One pass in dependency order, so an item reachable by several paths, or downstream of
    // several changed items, moves once, by the most any of them asks.
    QQueue<QUuid> ready;
    for (const GanttItem &it : m.items)
        if (indegree.value(it.id) == 0)
            ready.enqueue(it.id);
    QHash<QUuid, int> startShift, endShift;
    while (!ready.isEmpty()) {
        const QUuid v = ready.dequeue();
        const bool changed = changes.contains(v);
        std::optional<int> shift;
        if (changed)
            shift = changes.value(v).start;
        for (const Dependency *d : incoming.value(v)) {
            if (!startShift.contains(d->from))
                continue;
            const int driving = DependencyTypes::predecessorUsesFinish(d->type) ? endShift.value(d->from)
                                                                                : startShift.value(d->from);
            shift = shift ? std::max(*shift, driving) : driving;
        }
        if (shift) {
            const SpanChange own = changes.value(v);
            startShift.insert(v, *shift);
            endShift.insert(v, *shift + (changed ? own.end - own.start : 0));
            const int move = *shift - (changed ? own.start : 0);
            if (move != 0) {
                GanttItem &it = m.items[index.value(v)];
                it.start = it.start.addDays(move);
            }
        }
        for (const Dependency *d : outgoing.value(v))
            if (--indegree[d->to] == 0)
                ready.enqueue(d->to);
    }
}

void normalize(ChartModel &m)
{
    m.settleFilter();
    // Summaries can never take part in a relationship.
    m.dependencies.removeIf([&](const Dependency &d) {
        const GanttItem *a = m.find(d.from);
        const GanttItem *b = m.find(d.to);
        return !a || !b || !Kinds::isConnectable(a->kind) || !Kinds::isConnectable(b->kind);
    });
    rollupSummaries(m);
    m.settleWorkDays();
    // Effort-driven and working-day spans and dependency floors feed each other: a new span pushes a
    // successor later, and a successor that lands on a different weekday can need a
    // different calendar span for the same working days. Capped, as on the Mac, so a
    // pathological chart can't spin here.
    for (int pass = 0; pass < 64; ++pass) {
        // Every derived span re-derived where its item stands; what's linked after a span
        // that changed moves with it, keeping its gap, as after a drag.
        QHash<QUuid, SpanChange> changes;
        for (GanttItem &it : m.items) {
            // A working-day or effort-driven task never starts on a day nobody on it works
            // (v0.68): its start moves on to the next day one of them does.
            int moved = 0;
            if (m.startsOnNonWorkingDay(it)) {
                while (moved < 3650 && !m.worksOn(it, it.start.addDays(moved)))
                    ++moved;
                if (moved >= 3650)
                    moved = 0;
            }
            const int oldDuration = it.duration;
            it.start = it.start.addDays(moved);
            const auto span = m.derivedDuration(it);
            if (span)
                it.duration = *span;
            if (moved != 0 || it.duration != oldDuration)
                changes.insert(it.id, SpanChange{moved, moved + it.duration - oldDuration});
        }
        if (!changes.isEmpty())
            propagateShifts(m, changes);
        // Relationships are floors whatever moved: a successor never starts ahead of one.
        forwardPass(m);
        if (changes.isEmpty())
            break;
    }
    rollupSummaries(m);
    // Last, since a colour rule reads the settled schedule: a summary's rolled-up progress,
    // and the critical path.
    m.resolveThemeColors();
}

bool wouldCreateCycle(const ChartModel &m, const QUuid &from, const QUuid &to)
{
    if (from == to)
        return true;
    // Adding from->to closes a cycle iff `from` is already reachable from `to`.
    QSet<QUuid> seen{to};
    QQueue<QUuid> queue;
    queue.enqueue(to);
    while (!queue.isEmpty()) {
        const QUuid u = queue.dequeue();
        for (const Dependency &d : m.dependencies) {
            if (d.from != u || seen.contains(d.to))
                continue;
            if (d.to == from)
                return true;
            seen.insert(d.to);
            queue.enqueue(d.to);
        }
    }
    return false;
}

QString connectionProblem(const ChartModel &m, const QUuid &from, const QUuid &to)
{
    const GanttItem *a = m.find(from);
    const GanttItem *b = m.find(to);
    if (!a || !b)
        return QStringLiteral("Both ends must exist.");
    if (!Kinds::isConnectable(a->kind) || !Kinds::isConnectable(b->kind))
        return QStringLiteral("Only tasks and milestones can be connected.");
    if (from == to)
        return QStringLiteral("An object can't depend on itself.");
    for (const Dependency &d : m.dependencies)
        if (d.from == from && d.to == to)
            return QStringLiteral("These objects are already connected in that direction.");
    if (wouldCreateCycle(m, from, to))
        return QStringLiteral("That relationship would create a cycle.");
    return {};
}

QSet<QUuid> connectedChain(const ChartModel &m, const QUuid &id)
{
    QSet<QUuid> seen{id};
    QQueue<QUuid> queue;
    queue.enqueue(id);
    while (!queue.isEmpty()) {
        const QUuid u = queue.dequeue();
        for (const Dependency &d : m.dependencies) {
            QUuid other;
            if (d.from == u)
                other = d.to;
            else if (d.to == u)
                other = d.from;
            else
                continue;
            if (!seen.contains(other)) {
                seen.insert(other);
                queue.enqueue(other);
            }
        }
    }
    return seen;
}

QSet<QUuid> descendants(const ChartModel &m, const QUuid &id)
{
    QSet<QUuid> out;
    QQueue<QUuid> queue;
    queue.enqueue(id);
    while (!queue.isEmpty()) {
        const QUuid u = queue.dequeue();
        for (const QUuid &k : m.childrenOf(u)) {
            if (k == id || out.contains(k))
                continue;
            out.insert(k);
            queue.enqueue(k);
        }
    }
    return out;
}

bool canNest(const ChartModel &m, const QUuid &child, const QUuid &parent)
{
    const GanttItem *c = m.find(child);
    const GanttItem *p = m.find(parent);
    if (!c || !p || p->kind != ItemKind::Summary || child == parent)
        return false;
    if (!Kinds::isNestable(c->kind))
        return false;
    return !descendants(m, child).contains(parent);
}

} // namespace Scheduler
