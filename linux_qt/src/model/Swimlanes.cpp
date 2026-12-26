#include "Swimlanes.h"

#include "ChartModel.h"
#include "Folding.h"
#include "Operations.h"
#include "Scheduler.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <map>
#include <tuple>

Swimlane Swimlane::make(const QString &name, int row, int rows, const ThemeColor &themeColor)
{
    Swimlane lane;
    lane.name = name;
    lane.row = row;
    lane.rows = rows;
    lane.themeColor = themeColor;
    return lane;
}

namespace Swimlanes {

void openRows(QVector<Swimlane> &lanes, int count, int row, int owner)
{
    for (Swimlane &lane : lanes) {
        if (lane.contains(owner) || (lane.row < row && lane.end() > row))
            lane.rows += count;
        else if (lane.row >= row)
            lane.row += count;
    }
}

void closeRows(QVector<Swimlane> &lanes, const QSet<int> &closed)
{
    for (Swimlane &lane : lanes) {
        const Swimlane was = lane;
        lane.row -= int(std::count_if(closed.cbegin(), closed.cend(), [&](int r) { return r < was.row; }));
        lane.rows -= int(std::count_if(closed.cbegin(), closed.cend(), [&](int r) { return was.contains(r); }));
    }
}

const Swimlane *at(const QVector<Swimlane> &lanes, int row)
{
    for (const Swimlane &lane : lanes)
        if (lane.contains(row))
            return &lane;
    return nullptr;
}

QUuid idAt(const QVector<Swimlane> &lanes, int row)
{
    const Swimlane *lane = at(lanes, row);
    return lane ? lane->id : QUuid();
}

void repair(QVector<Swimlane> &lanes)
{
    int cursor = 0;
    std::stable_sort(lanes.begin(), lanes.end(), [](const Swimlane &a, const Swimlane &b) { return a.row < b.row; });
    for (Swimlane &lane : lanes) {
        const int row = std::clamp(lane.row, 0, 10000);
        const int end = row + std::clamp(lane.rows, 1, Swimlane::kMaxRows);
        lane.row = std::max(row, cursor);
        lane.rows = std::max(1, end - lane.row);
        cursor = lane.end();
    }
}

} // namespace Swimlanes

namespace {

// Whether an object stands on its own row: a time bar crosses every row, and a note glued to
// something goes where that does (Anchors::settle re-places it).
bool standsOnRow(const ChartModel &m, const GanttItem &it)
{
    return it.kind != ItemKind::TimeBar && !(!it.anchorItem.isNull() && m.find(it.anchorItem));
}

QSet<int> usedRows(const ChartModel &m)
{
    QSet<int> used;
    for (const GanttItem &it : m.items) {
        if (!standsOnRow(m, it))
            continue;
        const auto [lo, hi] = Ops::coveredRows(it);
        for (int r = std::max(0, lo); r <= hi; ++r)
            used.insert(r);
    }
    return used;
}

void shiftItemsFrom(ChartModel &m, int row, int by)
{
    for (GanttItem &it : m.items)
        if (it.row >= row && standsOnRow(m, it))
            it.row += by;
}

int indexOfSwimlane(const ChartModel &m, const QUuid &id)
{
    for (int i = 0; i < m.swimlanes.size(); ++i)
        if (m.swimlanes[i].id == id)
            return i;
    return -1;
}

Swimlane newSwimlane(const ChartModel &m, int row, int rows, const QString &name = {})
{
    auto taken = [&](const QString &n) {
        return std::any_of(m.swimlanes.cbegin(), m.swimlanes.cend(), [&](const Swimlane &l) { return l.name == n; });
    };
    QString unique = Swimlane::defaultName();
    for (int suffix = 1; taken(unique); ++suffix)
        unique = QStringLiteral("%1-%2").arg(Swimlane::defaultName()).arg(suffix);
    // The palette's least used colour, the earliest of those.
    QVector<int> uses(m.theme.palette.size(), 0);
    for (const Swimlane &l : m.swimlanes)
        if (l.themeColor.source == ThemeColor::Source::Palette && l.themeColor.slot >= 0 && l.themeColor.slot < uses.size())
            ++uses[l.themeColor.slot];
    const ThemeColor color = uses.isEmpty()
                                 ? ThemeColor::kindDefault()
                                 : ThemeColor::palette(int(std::min_element(uses.cbegin(), uses.cend()) - uses.cbegin()));
    return Swimlane::make(name.isEmpty() ? unique : name, row, rows, color);
}

QUuid insertSwimlane(ChartModel &m, const Swimlane &lane)
{
    m.swimlanes.push_back(lane);
    std::stable_sort(m.swimlanes.begin(), m.swimlanes.end(), [](const Swimlane &a, const Swimlane &b) { return a.row < b.row; });
    m.rowCount = std::max(m.rowCount, lane.end());
    return lane.id;
}

// The outermost summaries, top first.
QVector<const GanttItem *> phasesOf(const ChartModel &m)
{
    QVector<const GanttItem *> out;
    for (const GanttItem &it : m.items)
        if (it.kind == ItemKind::Summary && !m.find(it.parent))
            out.push_back(&it);
    std::stable_sort(out.begin(), out.end(), [](const GanttItem *a, const GanttItem *b) {
        return std::make_pair(a->row, a->start) < std::make_pair(b->row, b->start);
    });
    return out;
}

} // namespace

const Swimlane *ChartModel::findSwimlane(const QUuid &id) const
{
    const int i = indexOfSwimlane(*this, id);
    return i < 0 ? nullptr : &swimlanes[i];
}

QColor ChartModel::swimlaneColor(const Swimlane &lane) const
{
    QColor c;
    if (lane.themeColor.isCustom())
        c = lane.color;
    else if (lane.themeColor.source == ThemeColor::Source::Palette && lane.themeColor.slot >= 0
             && lane.themeColor.slot < theme.palette.size())
        c = theme.palette[lane.themeColor.slot];
    else if (!theme.palette.isEmpty())
        c = theme.palette[std::max(0, indexOfSwimlane(*this, lane.id)) % theme.palette.size()];
    else
        c = lane.color;
    c.setAlpha(255);
    return c;
}

void ChartModel::setSwimlaneColor(const QUuid &id, const ThemeColor &ref, const QColor &custom)
{
    const int i = indexOfSwimlane(*this, id);
    if (i < 0)
        return;
    swimlanes[i].themeColor = ref;
    if (ref.isCustom() && custom.isValid())
        swimlanes[i].color = custom;
}

bool ChartModel::renameSwimlane(const QUuid &id, const QString &to)
{
    const QString name = to.trimmed();
    const int i = indexOfSwimlane(*this, id);
    if (name.isEmpty() || i < 0 || swimlanes[i].name == name)
        return false;
    swimlanes[i].name = name;
    return true;
}

void ChartModel::openRows(int count, int row, int owner)
{
    shiftItemsFrom(*this, row, count);
    Swimlanes::openRows(swimlanes, count, row, owner);
}

void ChartModel::restoreEmptySwimlanes()
{
    for (int i = 0; i < swimlanes.size(); ++i) {
        if (swimlanes[i].rows >= 1)
            continue;
        shiftItemsFrom(*this, swimlanes[i].row, 1);
        swimlanes[i].rows = 1;
        for (int later = i + 1; later < swimlanes.size(); ++later)
            ++swimlanes[later].row;
    }
}

std::optional<int> ChartModel::freeRowInSwimlane(const QUuid &id, int after)
{
    const Swimlane *found = findSwimlane(id);
    if (!found)
        return std::nullopt;
    const Swimlane lane = *found;
    const QSet<int> used = usedRows(*this);
    const Folding folding = Folding::compute(*this);
    for (int r = std::max(lane.row, after + 1); r < lane.end(); ++r)
        if (!used.contains(r) && !folding.isFolded(r))
            return r;
    openRows(1, lane.end(), lane.row);
    rowCount = std::max(rowCount, lane.end() + 1);
    return lane.end();
}

bool ChartModel::moveToSwimlane(const QUuid &itemID, const QUuid &id)
{
    const GanttItem *item = find(itemID);
    const Swimlane *found = findSwimlane(id);
    if (!item || item->kind == ItemKind::TimeBar || !found)
        return false;
    const Swimlane lane = *found;
    QSet<QUuid> block = Scheduler::descendants(*this, itemID);
    block.insert(itemID);
    QSet<int> outside;
    for (const GanttItem &it : items)
        if (block.contains(it.id) && !lane.contains(it.row))
            outside.insert(it.row);
    QList<int> waiting(outside.begin(), outside.end());
    std::sort(waiting.begin(), waiting.end());
    int last = -1;
    // Its rows are looked up afresh each time, since opening one moves those beneath.
    while (!waiting.isEmpty()) {
        const int from = waiting.takeFirst();
        QSet<QUuid> movers;
        for (const GanttItem &it : std::as_const(items))
            if (block.contains(it.id) && it.row == from)
                movers.insert(it.id);
        const int end = findSwimlane(id)->end();
        const int row = *freeRowInSwimlane(id, last);
        if (row == end)
            for (int &r : waiting)
                if (r >= end)
                    ++r;
        for (GanttItem &it : items)
            if (movers.contains(it.id))
                it.row = row;
        last = row;
    }
    return true;
}

QUuid ChartModel::addSwimlane(const QSet<QUuid> &round, const QUuid &beneath)
{
    QSet<QUuid> held = round;
    for (const QUuid &id : round)
        held.unite(Scheduler::descendants(*this, id));
    int first = INT_MAX, last = -1;
    for (const GanttItem &it : std::as_const(items)) {
        if (!held.contains(it.id) || it.kind == ItemKind::TimeBar)
            continue;
        const auto [lo, hi] = Ops::coveredRows(it);
        if (hi < 0)
            continue;
        first = std::min(first, std::max(0, lo));
        last = std::max(last, hi);
    }
    int row = -1;
    if (const Swimlane *above = findSwimlane(beneath))
        row = above->end();
    if (last >= 0) {
        int index = -1;
        for (int i = 0; i < swimlanes.size() && index < 0; ++i)
            if (swimlanes[i].contains(first))
                index = i;
        if (index < 0) {
            int next = INT_MAX;
            for (const Swimlane &l : std::as_const(swimlanes))
                if (l.row > first)
                    next = std::min(next, l.row);
            return insertSwimlane(*this, newSwimlane(*this, first, std::min(last + 1, next) - first));
        }
        const Swimlane split = swimlanes[index];
        if (first > split.row) {
            const Swimlane lane = newSwimlane(*this, first, split.end() - first);
            swimlanes[index].rows = first - split.row;
            return insertSwimlane(*this, lane);
        }
        if (last + 1 < split.end()) {
            const Swimlane lane = newSwimlane(*this, first, last + 1 - first);
            swimlanes[index].row = last + 1;
            swimlanes[index].rows = split.end() - last - 1;
            return insertSwimlane(*this, lane);
        }
        row = split.end();
    }
    if (row < 0) {
        const QSet<int> used = usedRows(*this);
        row = swimlanes.isEmpty() ? 0 : swimlanes.last().end();
        for (int r : used)
            row = std::max(row, r + 1);
    }
    const Swimlane lane = newSwimlane(*this, row, Swimlane::kNewRows);
    shiftItemsFrom(*this, row, lane.rows);
    for (Swimlane &l : swimlanes)
        if (l.row >= row)
            l.row += lane.rows;
    return insertSwimlane(*this, lane);
}

std::optional<QUuid> ChartModel::addSwimlaneNamed(const QString &name, std::optional<int> row, int rows)
{
    if (!row) {
        const QUuid id = addSwimlane();
        renameSwimlane(id, name);
        resizeSwimlane(id, rows);
        return id;
    }
    for (const Swimlane &l : std::as_const(swimlanes))
        if (l.row < *row + rows && l.end() > *row)
            return std::nullopt;
    return insertSwimlane(*this, newSwimlane(*this, *row, rows, name));
}

bool ChartModel::canMakeSwimlanesFromPhases() const { return swimlanes.isEmpty() && !phasesOf(*this).isEmpty(); }

bool ChartModel::makeSwimlanesFromPhases()
{
    if (!canMakeSwimlanesFromPhases())
        return false;
    constexpr int kNone = INT_MAX; // in no phase
    QStringList names;
    QHash<QUuid, int> phaseOf;
    for (const GanttItem *phase : phasesOf(*this)) {
        const int place = int(names.size());
        names << phase->name;
        phaseOf.insert(phase->id, place);
        for (const QUuid &id : Scheduler::descendants(*this, phase->id))
            phaseOf.insert(id, place);
    }
    QVector<const GanttItem *> schedule;
    QVector<std::pair<int, int>> spans(names.size(), {INT_MAX, INT_MIN});
    for (const GanttItem &it : std::as_const(items)) {
        if (!Kinds::isNestable(it.kind))
            continue;
        schedule.push_back(&it);
        if (const auto p = phaseOf.constFind(it.id); p != phaseOf.constEnd())
            spans[*p] = {std::min(spans[*p].first, it.row), std::max(spans[*p].second, it.row)};
    }
    auto ownerOfRow = [&](int row) {
        for (int i = 0; i < spans.size(); ++i)
            if (spans[i].first <= row && row <= spans[i].second)
                return i;
        return kNone;
    };

    // Each phase's share of each row, and what's in none of them, in the order they'll stand:
    // a phase's together from its first row, the rest where they were.
    using Share = std::pair<int, int>; // row, phase
    using Order = std::tuple<int, int, int>;
    auto orderOf = [&](const Share &s) { return s.second == kNone ? Order(s.first, kNone, s.first) : Order(spans[s.second].first, s.second, s.first); };
    std::map<Order, int> places;
    QHash<QUuid, Order> shareOf;
    QSet<int> taken;
    int lastRow = 0;
    for (const GanttItem &it : std::as_const(items)) {
        if (!standsOnRow(*this, it))
            continue;
        int phase = kNone;
        if (Kinds::isNestable(it.kind)) {
            phase = phaseOf.value(it.id, kNone);
        } else {
            // A decoration goes with the nearest thing on its row.
            auto gap = [&](const GanttItem *o) {
                return std::max({it.start.daysTo(o->start), o->finish().daysTo(it.start), qint64(0)});
            };
            const GanttItem *mate = nullptr;
            for (const GanttItem *o : std::as_const(schedule))
                if (o->row == it.row && (!mate || gap(o) < gap(mate)))
                    mate = o;
            phase = mate ? phaseOf.value(mate->id, kNone) : ownerOfRow(it.row);
        }
        const Order order = orderOf({it.row, phase});
        shareOf.insert(it.id, order);
        places[order] = 0;
        taken.insert(it.row);
        lastRow = std::max(lastRow, it.row);
    }
    for (int row = 0; row <= lastRow; ++row)
        if (!taken.contains(row))
            places[orderOf({row, ownerOfRow(row)})] = 0;
    int next = 0;
    QVector<std::pair<int, int>> lanes(names.size(), {-1, 0}); // first row, rows
    for (auto &[order, place] : places) {
        place = next++;
        if (const int phase = std::get<1>(order); phase != kNone) {
            if (lanes[phase].first < 0)
                lanes[phase].first = place;
            ++lanes[phase].second;
        }
    }
    for (GanttItem &it : items)
        if (const auto s = shareOf.constFind(it.id); s != shareOf.constEnd())
            it.row = places[*s];
    for (int i = 0; i < names.size(); ++i)
        insertSwimlane(*this, newSwimlane(*this, lanes[i].first, lanes[i].second, names[i]));
    return true;
}

bool ChartModel::resizeSwimlane(const QUuid &id, int rows)
{
    const int index = indexOfSwimlane(*this, id);
    if (index < 0)
        return false;
    const Swimlane lane = swimlanes[index];
    const Swimlane *next = index + 1 < swimlanes.size() ? &swimlanes[index + 1] : nullptr;
    rows = std::clamp(rows, 1, Swimlane::kMaxRows);
    if (next && next->row == lane.end()) {
        for (int r : usedRows(*this))
            if (lane.contains(r))
                rows = std::max(rows, r - lane.row + 1);
        const int change = rows - lane.rows;
        shiftItemsFrom(*this, lane.end(), change);
        for (int later = index + 1; later < swimlanes.size(); ++later)
            swimlanes[later].row += change;
    } else if (next) {
        rows = std::min(rows, next->row - lane.row);
    }
    swimlanes[index].rows = rows;
    rowCount = std::max(rowCount, swimlanes.last().end());
    return rows != lane.rows;
}

bool ChartModel::moveSwimlane(const QUuid &id, int place)
{
    const int from = indexOfSwimlane(*this, id);
    if (from < 0)
        return false;
    const int to = std::clamp(place, 0, int(swimlanes.size()) - 1);
    if (from == to)
        return false;
    QVector<Swimlane> order = swimlanes;
    order.move(from, to);
    struct Shift {
        int from, end, by;
    };
    QVector<Shift> shifts;
    int cursor = 0, end = 0;
    for (int i = 0; i < swimlanes.size(); ++i) {
        // The rows in no lane above this place stay between the lanes either side.
        shifts.push_back({end, swimlanes[i].row, cursor - end});
        cursor += swimlanes[i].row - end;
        end = swimlanes[i].end();
        shifts.push_back({order[i].row, order[i].end(), cursor - order[i].row});
        order[i].row = cursor;
        cursor = order[i].end();
    }
    for (GanttItem &it : items) {
        if (!standsOnRow(*this, it))
            continue;
        for (const Shift &s : std::as_const(shifts))
            if (it.row >= s.from && it.row < s.end) {
                it.row += s.by;
                break;
            }
    }
    swimlanes = order;
    return true;
}

bool ChartModel::removeSwimlane(const QUuid &id)
{
    return swimlanes.removeIf([&](const Swimlane &l) { return l.id == id; }) > 0;
}
