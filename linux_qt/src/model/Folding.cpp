#include "Folding.h"

#include "Operations.h"

#include <algorithm>
#include <cmath>

namespace {

// Everything but what the chart's filter shows hidden, and the rows with none of it on them
// closed up.
Folding filtered(const ChartModel &m)
{
    Folding f;
    const QSet<QUuid> shown = m.shownBy(*m.filter);
    QSet<QUuid> known;
    for (const GanttItem &it : m.items)
        known.insert(it.id);
    // As when collapsing: a glued note stands by its item, a time bar crosses every row, and a
    // box is drawn round rows, not on one.
    QSet<int> standing, used;
    for (const GanttItem &it : m.items) {
        const bool box = it.kind == ItemKind::Box;
        if (it.kind == ItemKind::TimeBar || (!box && known.contains(it.anchorItem)))
            continue;
        const auto [lo, hi] = Ops::coveredRows(it);
        for (int r = lo; r <= hi; ++r) {
            used.insert(r);
            if (box && m.filter->also.contains(it.id))
                standing.insert(r);
        }
        if (!box && shown.contains(it.id))
            standing.insert(it.row);
    }
    for (const GanttItem &it : m.items) {
        bool seen = shown.contains(it.id);
        if (it.kind == ItemKind::Box) {
            const auto [lo, hi] = Ops::coveredRows(it);
            seen = false;
            for (int r = lo; r <= hi && !seen; ++r)
                seen = standing.contains(r);
        }
        if (!seen)
            f.filteredOut.insert(it.id);
    }

    // A swimlane with nothing in it has nothing hidden, so it stays.
    QSet<int> open = standing;
    int end = m.swimlanes.isEmpty() ? 0 : m.swimlanes.last().end();
    for (int r : std::as_const(used))
        end = std::max(end, r + 1);
    for (const Swimlane &lane : m.swimlanes)
        if (std::none_of(used.cbegin(), used.cend(), [&](int r) { return lane.contains(r); }))
            for (int r = lane.row; r < lane.end(); ++r)
                open.insert(r);
    for (int r = 0; r < end; ++r)
        if (!open.contains(r))
            f.rows << r;
    return f;
}

} // namespace

Folding Folding::compute(const ChartModel &m)
{
    if (m.isFiltered())
        return filtered(m);
    Folding f;
    if (std::none_of(m.items.cbegin(), m.items.cend(),
                     [](const GanttItem &it) { return it.kind == ItemKind::Summary && it.isCollapsed; }))
        return f;
    QHash<QUuid, const GanttItem *> index;
    for (const GanttItem &it : m.items)
        index.insert(it.id, &it);

    // What each collapsed summary holds, and from which row to which.
    QHash<QUuid, std::pair<int, int>> extent;
    for (const GanttItem &it : m.items) {
        const GanttItem *outermost = nullptr;
        int guard = 0;
        for (const GanttItem *p = index.value(it.parent); p && guard < 100; p = index.value(p->parent), ++guard)
            if (p->kind == ItemKind::Summary && p->isCollapsed)
                outermost = p;
        if (!outermost)
            continue;
        f.hiddenIn.insert(it.id, outermost->id);
        f.summaryRow.insert(outermost->id, outermost->row);
        auto e = extent.find(outermost->id);
        if (e == extent.end())
            extent.insert(outermost->id, {std::min(outermost->row, it.row), std::max(outermost->row, it.row)});
        else
            *e = {std::min(e->first, it.row), std::max(e->second, it.row)};
    }
    if (f.hiddenIn.isEmpty())
        return f;
    // A note glued to something hidden goes with it.
    auto anchorOf = [&](const GanttItem &it) { return it.anchorItem.isNull() ? nullptr : index.value(it.anchorItem); };
    for (const GanttItem &it : m.items)
        if (const GanttItem *a = anchorOf(it); a && f.hiddenIn.contains(a->id))
            f.hiddenIn.insert(it.id, f.hiddenIn.value(a->id));

    // So does a loose note among its rows and within its dates, which would otherwise be left
    // pointing at nothing. One off to the side stays, as does one by something still in view.
    QSet<int> scheduled;
    for (const GanttItem &it : m.items)
        if (Kinds::isNestable(it.kind) && !f.hiddenIn.contains(it.id))
            scheduled.insert(it.row);
    for (const GanttItem &it : m.items) {
        const bool note = it.kind == ItemKind::Text || it.kind == ItemKind::Callout || it.kind == ItemKind::TextBox || it.kind == ItemKind::Arrow;
        if (!note || anchorOf(it) || scheduled.contains(it.row))
            continue;
        for (auto e = extent.cbegin(); e != extent.cend(); ++e) {
            const GanttItem *s = index.value(e.key());
            if (it.row >= e->first && it.row <= e->second && it.start >= s->start && it.start < s->finish()) {
                f.hiddenIn.insert(it.id, s->id);
                break;
            }
        }
    }

    // Rows something in view stands on. A glued note stands by its item, wherever its own row
    // says; a time bar crosses every row; and a box is drawn round rows, not on one.
    QSet<int> seen;
    for (const GanttItem &it : m.items)
        if (it.kind != ItemKind::TimeBar && it.kind != ItemKind::Box && !f.hiddenIn.contains(it.id) && !anchorOf(it))
            seen.insert(it.row);
    QHash<int, QUuid> folded;
    for (auto e = extent.cbegin(); e != extent.cend(); ++e)
        for (int r = e->first; r <= e->second; ++r)
            if (!seen.contains(r))
                folded.insert(r, e.key());
    f.rows = folded.keys();
    std::sort(f.rows.begin(), f.rows.end());
    // A box drawn wholly round folded rows would have no height, so it's hidden too.
    for (const GanttItem &it : m.items) {
        if (it.kind != ItemKind::Box)
            continue;
        const int last = it.row + std::max(1, int(std::ceil(it.heightRows))) - 1;
        bool all = true;
        for (int r = it.row; r <= last && all; ++r)
            all = folded.contains(r);
        if (all)
            f.hiddenIn.insert(it.id, folded.value(it.row));
    }

    // Several links between the same two objects as seen say one thing between them. The one
    // leaving last stands for the rest, being the one most likely to hold the later object up.
    auto leaves = [&](const Dependency &d) {
        const GanttItem *from = index.value(d.from);
        return !from ? QDate() : DependencyTypes::predecessorUsesFinish(d.type) ? from->finish() : from->start;
    };
    QHash<std::pair<QUuid, QUuid>, QList<const Dependency *>> between;
    for (const Dependency &d : m.dependencies)
        if ((f.isHidden(d.from) || f.isHidden(d.to)) && f.shown(d.from) != f.shown(d.to))
            between[{f.shown(d.from), f.shown(d.to)}] << &d;
    for (const auto &links : std::as_const(between)) {
        if (links.size() < 2)
            continue;
        const Dependency *lead = *std::max_element(links.cbegin(), links.cend(), [&](const Dependency *a, const Dependency *b) {
            return leaves(*a) < leaves(*b);
        });
        for (const Dependency *d : links) {
            if (d == lead)
                continue;
            f.mergedInto[lead->id] << d->id;
            f.merged.insert(d->id);
        }
    }
    return f;
}

double Folding::laneOfRow(double row) const
{
    if (rows.isEmpty())
        return row;
    const double whole = std::floor(row);
    const int above = int(std::lower_bound(rows.cbegin(), rows.cend(), int(whole)) - rows.cbegin());
    // Anywhere in a folded row is the boundary it folds into.
    return isFolded(int(whole)) ? whole - above : row - above;
}

double Folding::rowOfLane(double lane) const
{
    if (rows.isEmpty())
        return lane;
    const double whole = std::floor(lane);
    int row = int(whole);
    for (int r : rows) {
        if (r > row)
            break;
        ++row;
    }
    return row + (lane - whole);
}

namespace Ops {

bool canCollapse(const ChartModel &m, const QUuid &summary)
{
    const GanttItem *s = m.find(summary);
    return s && s->kind == ItemKind::Summary && !m.childrenOf(summary).isEmpty();
}

void setCollapsed(ChartModel &m, const QList<QUuid> &summaries, bool collapsed)
{
    for (const QUuid &id : summaries)
        if (GanttItem *it = m.find(id); it && it->kind == ItemKind::Summary)
            it->isCollapsed = collapsed && canCollapse(m, id);
}

QList<QUuid> collapsible(const ChartModel &m)
{
    QList<QUuid> out;
    for (const GanttItem &it : m.items)
        if (canCollapse(m, it.id))
            out << it.id;
    return out;
}

namespace {

// Each summary that holds something, with its depth (1 for one in no other) and whether a
// collapsed one round it hides it.
struct Nested {
    QUuid id;
    int depth = 1;
    bool collapsed = false;
    bool hidden = false;
};

QVector<Nested> nestedSummaries(const ChartModel &m)
{
    QHash<QUuid, const GanttItem *> index;
    QSet<QUuid> holding;
    for (const GanttItem &it : m.items) {
        index.insert(it.id, &it);
        if (!it.parent.isNull())
            holding.insert(it.parent);
    }
    QVector<Nested> out;
    for (const GanttItem &it : m.items) {
        if (it.kind != ItemKind::Summary || !holding.contains(it.id))
            continue;
        Nested n{it.id, 1, it.isCollapsed, false};
        for (const GanttItem *p = index.value(it.parent); p && n.depth < 100; p = index.value(p->parent)) {
            ++n.depth;
            n.hidden |= p->isCollapsed;
        }
        out << n;
    }
    return out;
}

} // namespace

int outlineLevels(const ChartModel &m)
{
    int deepest = 0;
    for (const Nested &n : nestedSummaries(m))
        deepest = std::max(deepest, n.depth);
    return deepest + 1;
}

void setOutlineLevel(ChartModel &m, int level)
{
    for (const Nested &n : nestedSummaries(m))
        m.find(n.id)->isCollapsed = n.depth >= level;
}

int outlineLevel(const ChartModel &m)
{
    const QVector<Nested> all = nestedSummaries(m);
    // Everything open above the shallowest closed one in sight, and nothing open from there on.
    int level = 1, closed = 0;
    for (const Nested &n : all) {
        level = std::max(level, n.depth + 1);
        if (n.collapsed && !n.hidden)
            closed = closed == 0 ? n.depth : std::min(closed, n.depth);
    }
    if (closed == 0)
        return level;
    const bool even = std::all_of(all.cbegin(), all.cend(), [&](const Nested &n) { return n.hidden || n.collapsed == (n.depth >= closed); });
    return even ? closed : 0;
}

} // namespace Ops
