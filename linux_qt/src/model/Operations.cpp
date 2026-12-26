#include "Operations.h"
#include "TimeScale.h"

#include "FileFormat.h"
#include "Scheduler.h"

#include <QHash>
#include <QSet>
#include <QJsonArray>
#include <algorithm>
#include <functional>
#include <tuple>
#include <climits>
#include <cmath>

namespace Ops {

QString uniqueName(const ChartModel &m, ItemKind kind)
{
    const QString base = Kinds::displayName(kind);
    QSet<QString> used;
    for (const GanttItem &it : m.items)
        if (it.kind == kind)
            used.insert(it.name);
    if (!used.contains(base))
        return base;
    for (int n = 1;; ++n) {
        const QString candidate = QStringLiteral("%1-%2").arg(base).arg(n);
        if (!used.contains(candidate))
            return candidate;
    }
}

QSet<QUuid> moveSet(const ChartModel &m, const QList<QUuid> &selection)
{
    QSet<QUuid> out;
    QList<QUuid> pending = selection;
    while (!pending.isEmpty()) {
        const QUuid id = pending.takeLast();
        if (out.contains(id) || !m.find(id))
            continue;
        out.insert(id);
        const GanttItem *it = m.find(id);
        if (it->kind == ItemKind::Summary)
            for (const QUuid &d : Scheduler::descendants(m, id))
                pending.push_back(d);
        if (Kinds::isConnectable(it->kind))
            for (const QUuid &c : Scheduler::connectedChain(m, id))
                pending.push_back(c);
    }
    return out;
}

void moveItems(ChartModel &m, const QSet<QUuid> &ids, int dDays, int dRows)
{
    int topRow = INT_MAX;
    for (const GanttItem &it : m.items)
        if (ids.contains(it.id))
            topRow = std::min(topRow, it.row);
    if (topRow != INT_MAX)
        dRows = std::max(dRows, -topRow);
    for (GanttItem &it : m.items) {
        if (!ids.contains(it.id))
            continue;
        it.start = it.start.addDays(dDays);
        it.row += dRows;
    }
}

void shiftItems(ChartModel &m, const QSet<QUuid> &ids, int dColumns, int dRows)
{
    if (!m.page.hidesWeekends) {
        moveItems(m, ids, dColumns, dRows);
        return;
    }
    moveItems(m, ids, 0, dRows);
    for (GanttItem &it : m.items)
        if (ids.contains(it.id))
            it.start = TimeScale::shifted(it.start, dColumns, true);
}

void moveSelection(ChartModel &m, const QList<QUuid> &selection, int dColumns, int dRows)
{
    const QList<QUuid> led = withDescendants(m, selection);
    moveCarrying(m, moveSet(m, selection), QSet<QUuid>(led.begin(), led.end()), dColumns, dRows);
}

void moveCarrying(ChartModel &m, const QSet<QUuid> &moving, const QSet<QUuid> &leads, int dColumns, int dRows)
{
    shiftItems(m, moving, dColumns, 0);
    moveItems(m, leads, 0, dRows);
}

void extendBounds(ChartModel &m)
{
    for (const GanttItem &it : m.items) {
        if (it.start < m.projectStart)
            m.projectStart = it.start;
        m.projectEnd = std::max(m.projectEnd, m.seriesFinish(it));
    }
}

void deleteItems(ChartModel &m, const QSet<QUuid> &ids)
{
    for (GanttItem &it : m.items) {
        if (ids.contains(it.id) || it.parent.isNull() || !ids.contains(it.parent))
            continue;
        // Walk up past any deleted ancestors.
        QUuid p = it.parent;
        while (!p.isNull() && ids.contains(p)) {
            const GanttItem *pi = m.find(p);
            p = pi ? pi->parent : QUuid();
        }
        it.parent = p;
    }
    m.items.removeIf([&](const GanttItem &it) { return ids.contains(it.id); });
    m.dependencies.removeIf([&](const Dependency &d) { return ids.contains(d.from) || ids.contains(d.to); });
}

namespace {

QList<QUuid> nestableMembers(const ChartModel &m, const QList<QUuid> &ids)
{
    QList<QUuid> out;
    for (const QUuid &id : ids) {
        const GanttItem *it = m.find(id);
        if (it && Kinds::isNestable(it->kind) && !out.contains(id))
            out.push_back(id);
    }
    return out;
}

} // namespace

bool canGroup(const ChartModel &m, const QList<QUuid> &ids) { return nestableMembers(m, ids).size() >= 2; }

QUuid group(ChartModel &m, const QList<QUuid> &ids)
{
    const QList<QUuid> members = nestableMembers(m, ids);
    if (members.size() < 2)
        return {};
    const QSet<QUuid> memberSet(members.begin(), members.end());

    // The new summary sits wherever the members' common parent is, if they share one.
    QUuid commonParent = m.find(members.first())->parent;
    int topRow = INT_MAX;
    QDate first;
    for (const QUuid &id : members) {
        const GanttItem *it = m.find(id);
        if (it->parent != commonParent)
            commonParent = QUuid();
        topRow = std::min(topRow, it->row);
        if (!first.isValid() || it->start < first)
            first = it->start;
    }
    if (memberSet.contains(commonParent))
        commonParent = QUuid();

    for (GanttItem &it : m.items)
        if (it.row >= topRow)
            it.row += 1;
    // The row is the first member's own, so its swimlane grows by it.
    Swimlanes::openRows(m.swimlanes, 1, topRow, topRow);

    GanttItem summary = GanttItem::make(ItemKind::Summary, first, topRow);
    summary.name = uniqueName(m, ItemKind::Summary);
    summary.parent = commonParent;
    // A group whose members share a chosen colour (a palette slot, or the same custom
    // colour) takes it; otherwise the summary's own, as on the Mac.
    {
        const GanttItem *lead = m.find(members.first());
        const bool shared = lead->themeColor.source != ThemeColor::Source::KindDefault
            && std::all_of(members.cbegin(), members.cend(), [&](const QUuid &id) {
                   const GanttItem *it = m.find(id);
                   return it->themeColor == lead->themeColor && Themes::matchesRgb(it->color, lead->color);
               });
        if (shared) {
            summary.themeColor = lead->themeColor;
            summary.color = lead->color;
        }
    }
    // Insert just before the first member so it paints beneath its children.
    int insertAt = m.items.size();
    for (int i = 0; i < m.items.size(); ++i)
        if (memberSet.contains(m.items[i].id)) {
            insertAt = i;
            break;
        }
    m.items.insert(insertAt, summary);

    for (GanttItem &it : m.items) {
        // A member nested under another member keeps its existing parent.
        if (memberSet.contains(it.id) && !memberSet.contains(it.parent))
            it.parent = summary.id;
    }
    Scheduler::rollupSummaries(m);
    return summary.id;
}

void ungroup(ChartModel &m, const QUuid &summaryId)
{
    const GanttItem *s = m.find(summaryId);
    if (!s || s->kind != ItemKind::Summary)
        return;
    const QUuid grand = s->parent;
    for (GanttItem &it : m.items)
        if (it.parent == summaryId)
            it.parent = grand;
    m.items.removeIf([&](const GanttItem &it) { return it.id == summaryId; });
}

void setParent(ChartModel &m, const QUuid &child, const QUuid &parent)
{
    GanttItem *c = m.find(child);
    if (!c)
        return;
    if (parent.isNull()) {
        c->parent = QUuid();
        return;
    }
    if (Scheduler::canNest(m, child, parent))
        m.find(child)->parent = parent;
}

namespace {

// The nestable items of `ids` whose own summaries aren't among them, top row first.
QList<QUuid> outlineRoots(const ChartModel &m, const QList<QUuid> &ids)
{
    const QSet<QUuid> set(ids.begin(), ids.end());
    QList<QUuid> out = nestableMembers(m, ids);
    out.removeIf([&](const QUuid &id) {
        for (const GanttItem *p = m.find(m.find(id)->parent); p; p = m.find(p->parent))
            if (set.contains(p->id))
                return true;
        return false;
    });
    std::stable_sort(out.begin(), out.end(), [&](const QUuid &a, const QUuid &b) { return m.find(a)->row < m.find(b)->row; });
    return out;
}

QUuid indentTarget(const ChartModel &m, const QUuid &id, const QSet<QUuid> &with)
{
    const GanttItem *it = m.find(id);
    const GanttItem *best = nullptr;
    for (const GanttItem &s : m.items)
        if (s.kind == ItemKind::Summary && !with.contains(s.id) && s.parent == it->parent && s.row < it->row
            && (!best || s.row > best->row) && Scheduler::canNest(m, id, s.id))
            best = &s;
    return best ? best->id : QUuid();
}

} // namespace

QList<QUuid> indent(ChartModel &m, const QList<QUuid> &ids)
{
    const QSet<QUuid> with(ids.begin(), ids.end());
    QList<std::pair<QUuid, QUuid>> moves;
    for (const QUuid &id : outlineRoots(m, ids))
        if (const QUuid target = indentTarget(m, id, with); !target.isNull())
            moves.push_back({id, target});
    QList<QUuid> joined;
    for (const auto &[id, target] : std::as_const(moves)) {
        setParent(m, id, target);
        if (!joined.contains(target))
            joined << target;
    }
    return joined;
}

bool canIndent(const ChartModel &m, const QList<QUuid> &ids)
{
    const QSet<QUuid> with(ids.begin(), ids.end());
    const QList<QUuid> roots = outlineRoots(m, ids);
    return std::any_of(roots.cbegin(), roots.cend(), [&](const QUuid &id) { return !indentTarget(m, id, with).isNull(); });
}

bool canOutdent(const ChartModel &m, const QList<QUuid> &ids)
{
    const QList<QUuid> roots = outlineRoots(m, ids);
    return std::any_of(roots.cbegin(), roots.cend(), [&](const QUuid &id) { return m.find(m.find(id)->parent) != nullptr; });
}

void outdent(ChartModel &m, const QList<QUuid> &ids)
{
    // An annotation glued to something follows it (Anchors::settle), so its row doesn't count.
    auto placed = [&](const GanttItem &it) { return it.anchorItem.isNull() || !m.find(it.anchorItem); };
    const QList<QUuid> roots = outlineRoots(m, ids);
    QList<QUuid> summaries;
    for (const QUuid &id : roots)
        if (const GanttItem *p = m.find(m.find(id)->parent); p && !summaries.contains(p->id))
            summaries << p->id;
    for (const QUuid &summary : std::as_const(summaries)) {
        QList<QUuid> leaving;
        for (const QUuid &id : roots)
            if (m.find(id)->parent == summary)
                leaving << id;
        const QUuid outer = m.find(summary)->parent;
        for (const QUuid &id : std::as_const(leaving))
            m.find(id)->parent = outer;

        const auto remaining = Scheduler::descendants(m, summary);
        int last = -1;
        for (const QUuid &id : remaining)
            last = std::max(last, m.find(id)->row);
        // Whatever would be left among them moves, a summary with everything in it.
        QSet<QUuid> movers;
        QSet<int> rows;
        for (const QUuid &id : std::as_const(leaving)) {
            if (m.find(id)->row > last)
                continue;
            for (const QUuid &d : withDescendants(m, {id})) {
                movers.insert(d);
                rows.insert(m.find(d)->row);
            }
        }
        if (movers.isEmpty())
            continue;
        QList<int> from(rows.begin(), rows.end());
        std::sort(from.begin(), from.end());
        for (GanttItem &it : m.items) {
            if (movers.contains(it.id))
                it.row = last + 1 + int(from.indexOf(it.row));
            else if (it.row > last && placed(it))
                it.row += int(from.size());
        }
        Swimlanes::openRows(m.swimlanes, int(from.size()), last + 1, last);
        // The rows they left close up, so what's below the group stays where it was.
        for (int i = int(from.size()) - 1; i >= 0; --i) {
            const int row = from[i];
            const bool used = std::any_of(m.items.cbegin(), m.items.cend(), [&](const GanttItem &it) {
                if (it.kind == ItemKind::TimeBar || !placed(it))
                    return false;
                const auto [lo, hi] = coveredRows(it);
                return lo <= row && row <= hi;
            });
            // Nor does a swimlane give up its only row.
            if (const Swimlane *lane = Swimlanes::at(m.swimlanes, row); used || (lane && lane->rows == 1))
                continue;
            for (GanttItem &it : m.items)
                if (it.row > row && placed(it))
                    it.row -= 1;
            Swimlanes::closeRows(m.swimlanes, {row});
        }
    }
}

void align(ChartModel &m, const QList<QUuid> &ids, Align how)
{
    QList<GanttItem *> items;
    for (const QUuid &id : ids)
        if (GanttItem *it = m.find(id))
            items.push_back(it);
    if (items.size() < 2)
        return;

    QDate minStart, maxFinish;
    int minRow = INT_MAX, maxRow = INT_MIN;
    for (GanttItem *it : items) {
        if (!minStart.isValid() || it->start < minStart) minStart = it->start;
        if (!maxFinish.isValid() || it->finish() > maxFinish) maxFinish = it->finish();
        minRow = std::min(minRow, it->row);
        maxRow = std::max(maxRow, it->row);
    }
    const double centerJd = (minStart.toJulianDay() + maxFinish.toJulianDay()) / 2.0;

    // A summary's span is derived, so aligning it in time means moving its descendants.
    auto shiftTime = [&](GanttItem *it, const QDate &newStart) {
        const int delta = int(it->start.daysTo(newStart));
        if (it->kind == ItemKind::Summary)
            moveItems(m, Scheduler::descendants(m, it->id), delta, 0);
        it->start = newStart;
    };
    for (GanttItem *it : items) {
        switch (how) {
        case Align::Left: shiftTime(it, minStart); break;
        case Align::Right: shiftTime(it, maxFinish.addDays(-it->duration)); break;
        case Align::HCenter:
            shiftTime(it, QDate::fromJulianDay(qint64(std::llround(centerJd - it->duration / 2.0))));
            break;
        case Align::Top: it->row = minRow; break;
        case Align::Bottom: it->row = maxRow; break;
        case Align::Middle: it->row = (minRow + maxRow) / 2; break;
        }
    }
}

namespace {

// Boxes match among themselves, in whole days and rows, rather than against the point-sized
// kinds: each takes the widest (or tallest) box selected. Returns the rest of `ids`.
QList<QUuid> matchBoxes(ChartModel &m, const QList<QUuid> &ids, bool width)
{
    QList<QUuid> rest;
    QVector<GanttItem *> boxes;
    for (const QUuid &id : ids) {
        GanttItem *it = m.find(id);
        if (it && it->kind == ItemKind::Box)
            boxes.push_back(it);
        else
            rest.push_back(id);
    }
    double most = 0;
    for (const GanttItem *b : boxes)
        most = std::max(most, width ? double(b->duration) : b->heightRows);
    for (GanttItem *b : boxes) {
        if (width)
            b->duration = std::max(1, int(most));
        else
            b->heightRows = std::max(1.0, std::round(most));
    }
    return rest;
}

} // namespace

void matchWidth(ChartModel &m, const QList<QUuid> &all)
{
    const QList<QUuid> ids = matchBoxes(m, all, true);
    if (ids.isEmpty())
        return;
    const GanttItem *primary = m.find(ids.first());
    if (!primary)
        return;
    // A point-width shape and a day-width one are matched at the 100% scale of 36 points a
    // day, which is also how the file converts between them.
    constexpr double kPointsPerDay = 36;
    const double points = Kinds::hasPointWidth(primary->kind) ? primary->widthPoints : primary->duration * kPointsPerDay;
    for (const QUuid &id : ids) {
        GanttItem *it = m.find(id);
        if (!it || !Kinds::hasHorizontalResize(it->kind) || it->isEffortDriven())
            continue;
        if (Kinds::hasPointWidth(it->kind))
            it->widthPoints = std::max(20.0, points);
        else
            it->duration = std::max(1, int(std::lround(points / kPointsPerDay)));
    }
}

void matchHeight(ChartModel &m, const QList<QUuid> &all)
{
    const QList<QUuid> ids = matchBoxes(m, all, false);
    if (ids.isEmpty())
        return;
    const GanttItem *primary = m.find(ids.first());
    if (!primary)
        return;
    const bool locked = Kinds::isRowLocked(primary->kind);
    const double scale = primary->sizeScale;
    const double rows = primary->heightRows;
    for (const QUuid &id : ids) {
        GanttItem *it = m.find(id);
        if (!it || !Kinds::hasVerticalResize(it->kind))
            continue;
        if (locked && Kinds::isRowLocked(it->kind))
            it->sizeScale = scale;
        else if (!locked && !Kinds::isRowLocked(it->kind))
            it->heightRows = rows;
    }
}

bool distributeHorizontally(ChartModel &m, const QSet<QUuid> &ids)
{
    QVector<GanttItem *> subjects;
    for (GanttItem &it : m.items)
        if (ids.contains(it.id) && it.kind != ItemKind::Separator && it.kind != ItemKind::Summary)
            subjects.push_back(&it);
    if (subjects.size() < 3)
        return false;
    std::stable_sort(subjects.begin(), subjects.end(), [](const GanttItem *a, const GanttItem *b) {
        return std::make_pair(a->start, a->row) < std::make_pair(b->start, b->row);
    });
    const qint64 first = subjects.first()->start.toJulianDay(), last = subjects.last()->start.toJulianDay();
    const double step = double(last - first) / double(subjects.size() - 1);
    bool changed = false;
    for (int i = 1; i + 1 < subjects.size(); ++i) {
        const QDate target = QDate::fromJulianDay(first + std::llround(step * i));
        changed = changed || subjects[i]->start != target;
        subjects[i]->start = target;
    }
    return changed;
}

bool distributeVertically(ChartModel &m, const QSet<QUuid> &ids)
{
    QVector<GanttItem *> subjects;
    for (GanttItem &it : m.items)
        if (ids.contains(it.id) && it.kind != ItemKind::TimeBar)
            subjects.push_back(&it);
    if (subjects.size() < 3)
        return false;
    std::stable_sort(subjects.begin(), subjects.end(), [](const GanttItem *a, const GanttItem *b) {
        return std::make_pair(a->row, a->start) < std::make_pair(b->row, b->start);
    });
    const int first = subjects.first()->row, last = subjects.last()->row;
    const double step = double(last - first) / double(subjects.size() - 1);
    bool changed = false;
    for (int i = 1; i + 1 < subjects.size(); ++i) {
        const int target = first + int(std::llround(step * i));
        changed = changed || subjects[i]->row != target;
        subjects[i]->row = target;
    }
    return changed;
}

bool sortRowsByStart(ChartModel &m)
{
    QVector<const GanttItem *> schedule;
    QSet<QUuid> scheduleIDs;
    for (const GanttItem &it : m.items)
        if (Kinds::isSchedule(it.kind)) {
            schedule.push_back(&it);
            scheduleIDs.insert(it.id);
        }
    if (schedule.size() < 2)
        return false;
    auto before = [](const GanttItem *a, const GanttItem *b) {
        return std::make_tuple(a->start, a->finish(), a->row, a->name) < std::make_tuple(b->start, b->finish(), b->row, b->name);
    };
    QVector<int> rows;
    QVector<QUuid> ordered;
    // Each swimlane by itself, and the rows in none by themselves.
    QHash<QUuid, QVector<const GanttItem *>> sections;
    for (const GanttItem *it : schedule)
        sections[Swimlanes::idAt(m.swimlanes, it->row)].push_back(it);
    for (const QVector<const GanttItem *> &section : std::as_const(sections)) {
        QSet<QUuid> here;
        QVector<int> own;
        for (const GanttItem *it : section) {
            here.insert(it->id);
            own.push_back(it->row);
        }
        std::sort(own.begin(), own.end());
        rows += own;
        QSet<QUuid> visited;
        std::function<void(QVector<const GanttItem *>)> visit = [&](QVector<const GanttItem *> level) {
            std::stable_sort(level.begin(), level.end(), before);
            for (const GanttItem *it : level) {
                if (visited.contains(it->id))
                    continue;
                visited.insert(it->id);
                ordered.push_back(it->id);
                if (it->kind == ItemKind::Summary) {
                    QVector<const GanttItem *> kids;
                    for (const GanttItem *k : section)
                        if (k->parent == it->id)
                            kids.push_back(k);
                    visit(kids);
                }
            }
        };
        QVector<const GanttItem *> top;
        for (const GanttItem *it : section)
            if (it->parent.isNull() || !here.contains(it->parent))
                top.push_back(it);
        visit(top);
    }
    // Each decoration's schedule item, before anything moves: its anchor, or else the one
    // sharing its row nearest it in time, so a note stays beside its task.
    auto distance = [](const QDate &day, const GanttItem *it) -> qint64 {
        return day < it->start ? day.daysTo(it->start) : std::max<qint64>(0, it->finish().daysTo(day));
    };
    QVector<std::pair<QUuid, std::pair<QUuid, int>>> mates; // decoration, (mate, mate's old row)
    for (const GanttItem &d : m.items) {
        if (Kinds::isSchedule(d.kind) || d.kind == ItemKind::TimeBar)
            continue;
        const GanttItem *mate = scheduleIDs.contains(d.anchorItem) ? m.find(d.anchorItem) : nullptr;
        for (const GanttItem *it : schedule)
            if (!scheduleIDs.contains(d.anchorItem) && it->row == d.row && (!mate || distance(d.start, it) < distance(d.start, mate)))
                mate = it;
        if (mate)
            mates.push_back({d.id, {mate->id, mate->row}});
    }
    bool changed = false;
    for (int i = 0; i < std::min(rows.size(), ordered.size()); ++i)
        if (GanttItem *it = m.find(ordered[i]); it && it->row != rows[i]) {
            it->row = rows[i];
            changed = true;
        }
    for (const auto &[decoration, mate] : mates)
        if (GanttItem *d = m.find(decoration); d)
            if (const GanttItem *moved = m.find(mate.first))
                d->row += moved->row - mate.second;
    return changed;
}

std::pair<int, int> coveredRows(const GanttItem &it)
{
    // A box hangs from the top of its row down through every row it covers.
    if (it.kind == ItemKind::Box)
        return {it.row, it.row + std::max(1, int(std::ceil(it.heightRows))) - 1};
    if (it.kind != ItemKind::Text && it.kind != ItemKind::TextBox && it.kind != ItemKind::Callout)
        return {it.row, it.row};
    const int reach = std::max(0, int(std::ceil(it.heightRows * GanttItem::baseHeightFactor(it.kind) / 2 - 0.5)));
    return {it.row - reach, it.row + reach};
}

bool removeEmptyRows(ChartModel &m)
{
    QSet<int> occupied;
    int last = -1;
    for (const GanttItem &it : m.items) {
        if (it.kind == ItemKind::TimeBar)
            continue;
        const auto [lo, hi] = coveredRows(it);
        for (int r = std::max(0, lo); r <= hi; ++r) {
            occupied.insert(r);
            last = std::max(last, r);
        }
    }
    // A swimlane with nothing in it keeps a row.
    for (const Swimlane &lane : std::as_const(m.swimlanes)) {
        bool any = false;
        for (int r = lane.row; r < lane.end() && !any; ++r)
            any = occupied.contains(r);
        if (!any)
            occupied.insert(lane.row);
        last = std::max(last, lane.end() - 1);
    }
    QVector<int> empty;
    for (int r = 0; r <= last; ++r)
        if (!occupied.contains(r))
            empty.push_back(r);
    if (empty.isEmpty())
        return false;
    for (GanttItem &it : m.items) {
        if (it.kind == ItemKind::TimeBar)
            continue;
        const int row = it.row;
        it.row -= int(std::count_if(empty.cbegin(), empty.cend(), [row](int r) { return r < row; }));
    }
    Swimlanes::closeRows(m.swimlanes, QSet<int>(empty.cbegin(), empty.cend()));
    return true;
}

void bringToFront(ChartModel &m, const QSet<QUuid> &ids)
{
    std::stable_partition(m.items.begin(), m.items.end(), [&](const GanttItem &it) { return !ids.contains(it.id); });
}

void sendToBack(ChartModel &m, const QSet<QUuid> &ids)
{
    std::stable_partition(m.items.begin(), m.items.end(), [&](const GanttItem &it) { return ids.contains(it.id); });
}

QList<QUuid> withDescendants(const ChartModel &m, const QList<QUuid> &ids)
{
    QSet<QUuid> wanted(ids.begin(), ids.end());
    for (const QUuid &id : ids)
        if (const GanttItem *it = m.find(id); it && it->kind == ItemKind::Summary)
            wanted.unite(Scheduler::descendants(m, id));
    QList<QUuid> out;
    for (const GanttItem &it : m.items)
        if (wanted.contains(it.id))
            out.push_back(it.id);
    return out;
}

QJsonObject copySubset(const ChartModel &m, const QList<QUuid> &ids)
{
    const QList<QUuid> all = withDescendants(m, ids);
    const QSet<QUuid> set(all.begin(), all.end());
    QJsonArray items, deps;
    for (const GanttItem &it : m.items)
        if (set.contains(it.id))
            items.append(FileFormat::Legacy::itemToJson(it));
    for (const Dependency &d : m.dependencies)
        if (set.contains(d.from) && set.contains(d.to))
            deps.append(FileFormat::Legacy::dependencyToJson(d));
    QJsonObject o;
    o[QStringLiteral("items")] = items;
    o[QStringLiteral("dependencies")] = deps;
    return o;
}

QList<QUuid> pasteSubset(ChartModel &m, const QJsonObject &payload, int dDays, int dRows,
                         const std::function<bool(const ExternalRef &)> &keepsReference)
{
    // Resources belong to a chart, so a copy pasted into another tab keeps only the
    // allocations this chart can honour.
    QHash<QUuid, QUuid> remap;
    QVector<GanttItem> fresh;
    for (const QJsonValue &v : payload[QStringLiteral("items")].toArray()) {
        auto it = FileFormat::Legacy::itemFromJson(v.toObject());
        if (!it)
            continue;
        // A pasted copy is new work: it has no baseline of its own (as on the Mac).
        for (const char *key : {"baselineStart", "baselineFinish"})
            it->source.remove(QLatin1String(key));
        if (!it->external || !keepsReference || !keepsReference(*it->external)) {
            it->external.reset();
            it->source.remove(QStringLiteral("external"));
        }
        it->resourceIDs.removeIf([&](const QUuid &r) { return !m.findResource(r); });
        const QUuid newId = QUuid::createUuid();
        remap.insert(it->id, newId);
        it->id = newId;
        it->start = it->start.addDays(dDays);
        it->row = std::max(0, it->row + dRows);
        fresh.push_back(*it);
    }
    for (GanttItem &it : fresh) {
        if (remap.contains(it.parent))
            it.parent = remap.value(it.parent);
        else if (!m.find(it.parent))
            it.parent = QUuid();
        // An anchor survives only when its item was copied too, glued to that item's copy;
        // otherwise the copy is free-floating, not glued to the original's item.
        if (remap.contains(it.anchorItem)) {
            it.anchorItem = remap.value(it.anchorItem);
        } else {
            it.anchorItem = QUuid();
            it.anchorOffset = QPointF();
        }
    }
    QList<QUuid> out;
    for (const GanttItem &it : fresh) {
        m.items.push_back(it);
        out.push_back(it.id);
    }
    for (const QJsonValue &v : payload[QStringLiteral("dependencies")].toArray()) {
        auto d = FileFormat::Legacy::dependencyFromJson(v.toObject());
        if (!d || !remap.contains(d->from) || !remap.contains(d->to))
            continue;
        d->id = QUuid::createUuid();
        d->from = remap.value(d->from);
        d->to = remap.value(d->to);
        m.dependencies.push_back(*d);
    }
    return out;
}

} // namespace Ops
