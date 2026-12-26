#include "Grouping.h"

#include "Geometry.h"
#include "model/Operations.h"
#include "model/Scheduler.h"

#include <algorithm>
#include <climits>

namespace Grouping {

namespace {

constexpr double kPad = 8;
constexpr double kLabelRoom = 10; // a summary's name stands a little above its row

int depth(const ChartModel &m, const GanttItem &it)
{
    int d = 0;
    for (const GanttItem *p = m.find(it.parent); p && d < 100; p = m.find(p->parent))
        ++d;
    return d;
}

bool hasAncestorIn(const ChartModel &m, const GanttItem &it, const QSet<QUuid> &ids)
{
    int guard = 0;
    for (const GanttItem *p = m.find(it.parent); p && guard < 100; p = m.find(p->parent), ++guard)
        if (ids.contains(p->id))
            return true;
    return false;
}

// Its bar's and its descendants' extent across the page.
QRectF span(const ChartModel &m, const ChartMetrics &cm, const GanttItem &summary)
{
    QRectF r = Geometry::frame(summary, cm);
    for (const QUuid &id : Scheduler::descendants(m, summary.id))
        if (const GanttItem *it = m.find(id)) {
            r = r.united(Geometry::frame(*it, cm));
            for (const Geometry::Occurrence &one : Geometry::laterOccurrences(m, *it, cm))
                r = r.united(one.rect);
        }
    return r;
}

// Follows its anchor's row rather than its own (Anchors::settle re-places it).
bool isAnchored(const ChartModel &m, const GanttItem &it) { return !it.anchorItem.isNull() && m.find(it.anchorItem); }

} // namespace

QSet<int> rows(const ChartModel &m, const QUuid &summary, bool landing)
{
    const GanttItem *s = m.find(summary);
    if (!s)
        return {};
    QSet<int> own{s->row}, others;
    const auto inside = Scheduler::descendants(m, summary);
    for (const GanttItem &it : m.items) {
        if (inside.contains(it.id))
            own.insert(it.row);
        else if (it.id != summary && Kinds::isNestable(it.kind))
            others.insert(it.row);
    }
    const auto [lo, hi] = std::minmax_element(own.cbegin(), own.cend());
    // Nor is the row beneath its own to land on when that's another swimlane's.
    const bool hasRoom = landing && !s->isCollapsed && Swimlanes::idAt(m.swimlanes, *hi) == Swimlanes::idAt(m.swimlanes, *hi + 1);
    const int first = *lo, last = *hi + (hasRoom ? 1 : 0);
    for (int r = first; r <= last; ++r)
        if (!others.contains(r))
            own.insert(r);
    return own;
}

QVector<QRectF> region(const ChartModel &m, const ChartMetrics &cm, const QUuid &summary)
{
    const GanttItem *s = m.find(summary);
    if (!s)
        return {};
    const QSet<int> held = rows(m, summary);
    QList<int> sorted(held.begin(), held.end());
    std::sort(sorted.begin(), sorted.end());
    const QRectF across = span(m, cm, *s);
    QVector<QRectF> out;
    for (int i = 0; i < sorted.size();) {
        const int first = i;
        int j = i;
        while (j + 1 < sorted.size() && sorted[j + 1] == sorted[j] + 1)
            ++j;
        i = j + 1;
        // Rows that are all folded have nothing to show.
        if (cm.yForRow(sorted[j] + 1) <= cm.yForRow(sorted[first]))
            continue;
        const double top = cm.yForRow(sorted[first]) - (sorted[first] == s->row ? kLabelRoom : 0);
        out.push_back(QRectF(QPointF(across.left() - kPad, top),
                             QPointF(across.right() + kPad, cm.yForRow(sorted[j] + 1))));
    }
    return out;
}

Drop dropFor(const ChartModel &base, const ChartModel &landed, const QUuid &id, const QSet<QUuid> &dragged)
{
    const GanttItem *now = landed.find(id);
    const GanttItem *was = base.find(id);
    if (!now || now->kind == ItemKind::Summary || !Kinds::isNestable(now->kind))
        return {};
    if (hasAncestorIn(landed, *now, dragged))
        return {}; // its own summary is coming along
    Drop none;
    none.from = none.to = was ? was->parent : QUuid();
    if (was && was->row == now->row)
        return none; // a move only in time

    // Within its own group's rows, only a group nested inside that one can take it.
    const bool staysIn = was && !was->parent.isNull() && rows(base, was->parent, true).contains(now->row);
    // Measured on one page, since a drag can grow it to the left.
    const ChartMetrics cm = ChartMetrics::forModel(landed);
    const QRectF f = Geometry::frame(*now, cm);
    const Folding folding = Folding::compute(base);
    const GanttItem *best = nullptr;
    int bestDepth = -1;
    double bestGap = 0;
    for (const GanttItem &s : base.items) {
        if (s.kind != ItemKind::Summary || folding.isHidden(s.id) || dragged.contains(s.id) || hasAncestorIn(base, s, dragged)
            || (staysIn && !hasAncestorIn(base, s, {was->parent})) || !rows(base, s.id, true).contains(now->row))
            continue;
        // The innermost, and of groups side by side on the row the nearest in time.
        const QRectF across = span(base, cm, s);
        const double gap = std::max({0.0, f.left() - across.right(), across.left() - f.right()});
        const int d = depth(base, s);
        if (!best || d > bestDepth || (d == bestDepth && gap < bestGap)) {
            best = &s;
            bestDepth = d;
            bestGap = gap;
        }
    }
    if (!best && staysIn)
        return none;
    Drop out = none;
    out.to = best ? best->id : QUuid();
    out.changes = out.to != out.from;
    return out;
}

void join(ChartModel &m, const QList<QUuid> &ids, const QUuid &to)
{
    const GanttItem *summary = m.find(to);
    if (!summary)
        return;
    QSet<QUuid> joining;
    for (const QUuid &id : ids)
        if (Scheduler::canNest(m, id, to)) {
            Ops::setParent(m, id, to);
            joining.insert(id);
        }
    if (joining.isEmpty())
        return;
    int top = INT_MAX, bottom = INT_MIN;
    QSet<int> wanted;
    for (const QUuid &id : joining) {
        const int row = m.find(id)->row;
        top = std::min(top, row);
        bottom = std::max(bottom, row);
        wanted.insert(row);
    }
    int owner = top;
    if (const int bar = summary->row; wanted.contains(bar)) {
        owner = bar;
        const int down = bar + 1 - top;
        for (const QUuid &id : joining)
            m.find(id)->row += down;
        QSet<int> moved;
        for (int r : std::as_const(wanted))
            moved.insert(r + down);
        wanted = moved;
        top += down;
        bottom += down;
    }
    const bool taken = std::any_of(m.items.cbegin(), m.items.cend(), [&](const GanttItem &it) {
        return !joining.contains(it.id) && Kinds::isNestable(it.kind) && wanted.contains(it.row);
    });
    if (!taken)
        return;
    const int room = bottom - top + 1;
    for (GanttItem &it : m.items)
        if (!joining.contains(it.id) && it.row >= top && !isAnchored(m, it))
            it.row += room;
    Swimlanes::openRows(m.swimlanes, room, top, owner);
}

Drop land(const ChartModel &base, ChartModel &landed, const QUuid &primary, const QSet<QUuid> &selection)
{
    const Drop drop = dropFor(base, landed, primary, selection);
    if (!drop.changes)
        return drop;
    QList<QUuid> joining;
    QList<QUuid> leaving;
    for (const GanttItem &it : std::as_const(landed.items)) {
        if (!selection.contains(it.id) || it.kind == ItemKind::Summary || !Kinds::isNestable(it.kind)
            || hasAncestorIn(landed, it, selection))
            continue;
        if (!drop.to.isNull()) {
            if (it.parent != drop.to)
                joining << it.id;
        } else if (const Drop own = dropFor(base, landed, it.id, selection); own.changes && own.to.isNull()) {
            leaving << it.id;
        }
    }
    for (const QUuid &id : leaving)
        Ops::setParent(landed, id, {});
    if (!joining.isEmpty())
        join(landed, joining, drop.to);
    return drop;
}

ChartModel moved(const ChartModel &base, const QSet<QUuid> &moving, const QSet<QUuid> &leads, const QSet<QUuid> &dragged,
                 const QUuid &primary, int columns, int lanes, Drop *drop)
{
    ChartModel m = base;
    const Folding folding = Folding::compute(base);
    // In a filtered chart the rows seen side by side aren't neighbours, so nothing leaves its own.
    if (base.isFiltered())
        lanes = 0;
    if (folding.isEmpty() || lanes == 0) {
        Ops::moveCarrying(m, moving, leads, columns, lanes);
        if (drop)
            *drop = land(base, m, primary, dragged);
        m.restoreEmptySwimlanes();
        return m;
    }

    // The collapsed summaries being moved, and the rows each keeps folded under it.
    struct Fold {
        QUuid summary;
        QHash<QUuid, int> place; // what it hides, and which of its rows each is on
        int count = 0;
    };
    QVector<Fold> folds;
    QSet<int> lifted;
    QSet<QUuid> inFolds;
    for (const QUuid &id : leads) {
        if (!folding.summaryRow.contains(id) || folding.isHidden(id))
            continue;
        QSet<int> own;
        QList<const GanttItem *> held;
        for (const GanttItem &it : base.items)
            if (folding.hiddenIn.value(it.id) == id && !isAnchored(base, it)) {
                held << &it;
                own.insert(it.row);
            }
        const auto [lo, hi] = std::minmax_element(own.cbegin(), own.cend());
        for (int r = *lo, last = *hi; r <= last; ++r)
            if (folding.isFolded(r))
                own.insert(r);
        QList<int> rows(own.begin(), own.end());
        std::sort(rows.begin(), rows.end());
        Fold f{id, {}, int(rows.size())};
        for (const GanttItem *it : std::as_const(held)) {
            f.place.insert(it->id, int(rows.indexOf(it->row)));
            inFolds.insert(it->id);
        }
        for (int r : std::as_const(rows))
            if (folding.isFolded(r))
                lifted.insert(r);
        folds << f;
    }

    // Lift those rows out, leaving what was on them with their summary. The page looks the
    // same: they had no height.
    for (GanttItem &it : m.items)
        if (!inFolds.contains(it.id) && !isAnchored(base, it))
            it.row -= int(std::count_if(lifted.cbegin(), lifted.cend(), [&](int r) { return r < it.row; }));
    Swimlanes::closeRows(m.swimlanes, lifted);
    for (const Fold &f : std::as_const(folds))
        for (auto p = f.place.cbegin(); p != f.place.cend(); ++p)
            m.find(p.key())->row = m.find(f.summary)->row;

    const ChartModel before = m;
    const Folding still = Folding::compute(before);
    const int from = before.find(primary)->row;
    const int to = int(still.rowOfLane(std::max(0.0, std::floor(still.laneOfRow(from)) + lanes)));
    Ops::moveCarrying(m, moving, leads + inFolds, columns, to - from);
    if (drop)
        *drop = land(before, m, primary, dragged);

    // And put them back under it where it's landed, lowest first so none disturbs another.
    std::sort(folds.begin(), folds.end(), [&](const Fold &a, const Fold &b) { return m.find(a.summary)->row > m.find(b.summary)->row; });
    for (const Fold &f : std::as_const(folds)) {
        const int bar = m.find(f.summary)->row;
        for (GanttItem &it : m.items) {
            if (const auto p = f.place.constFind(it.id); p != f.place.constEnd())
                it.row = bar + 1 + *p;
            else if (it.row > bar && !isAnchored(base, it))
                it.row += f.count;
        }
        Swimlanes::openRows(m.swimlanes, f.count, bar + 1, bar);
    }
    m.restoreEmptySwimlanes();
    return m;
}

} // namespace Grouping
