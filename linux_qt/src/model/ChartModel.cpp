#include "ChartModel.h"
#include "Scheduler.h"

#include <QLocale>
#include <QSet>
#include <algorithm>
#include <cmath>

ChartModel ChartModel::makeNew(const QDate &today)
{
    ChartModel m;
    m.projectStart = today.addDays(-(today.dayOfWeek() - 1)); // Qt: Monday == 1
    m.projectEnd = m.projectStart.addMonths(3);
    return m;
}

int ChartModel::indexOf(const QUuid &id) const
{
    for (int i = 0; i < items.size(); ++i)
        if (items[i].id == id)
            return i;
    return -1;
}

const GanttItem *ChartModel::find(const QUuid &id) const
{
    const int i = indexOf(id);
    return i < 0 ? nullptr : &items[i];
}

GanttItem *ChartModel::find(const QUuid &id)
{
    const int i = indexOf(id);
    return i < 0 ? nullptr : &items[i];
}

QVector<QUuid> ChartModel::childrenOf(const QUuid &parent) const
{
    QVector<QUuid> out;
    if (parent.isNull())
        return out;
    for (const GanttItem &it : items)
        if (it.parent == parent)
            out.push_back(it.id);
    return out;
}

const Dependency *ChartModel::findDependency(const QUuid &id) const
{
    for (const Dependency &d : dependencies)
        if (d.id == id)
            return &d;
    return nullptr;
}

Dependency *ChartModel::findDependency(const QUuid &id)
{
    for (Dependency &d : dependencies)
        if (d.id == id)
            return &d;
    return nullptr;
}

namespace {

// Whether `day` counts towards a lag: a weekday that isn't one of the chart's holidays.
bool isLagWorkingDay(const ChartModel &m, const QDate &day)
{
    return WorkCalendar::standard().isWorkingDay(day) && !m.isHoliday(day);
}

// The days a lag is measured between: the predecessor's driving end and the successor's
// anchored end, each the day it starts at (so an end is the day after the last one worked).
std::optional<std::pair<QDate, QDate>> lagEnds(const ChartModel &m, const Dependency &d)
{
    const GanttItem *pred = m.find(d.from);
    const GanttItem *succ = m.find(d.to);
    if (!pred || !succ)
        return std::nullopt;
    const QDate driving = DependencyTypes::predecessorUsesFinish(d.type) ? pred->finish() : pred->start;
    const QDate anchored = DependencyTypes::successorUsesFinish(d.type) ? succ->finish() : succ->start;
    return std::make_pair(driving, anchored);
}

} // namespace

std::optional<int> ChartModel::lagDays(const Dependency &d) const
{
    const auto ends = lagEnds(*this, d);
    if (!ends)
        return std::nullopt;
    const auto [driving, anchored] = *ends;
    const QDate from = std::min(driving, anchored), to = std::max(driving, anchored);
    int count = 0;
    for (QDate day = from; day < to; day = day.addDays(1))
        if (isLagWorkingDay(*this, day))
            ++count;
    return anchored < driving ? -count : count;
}

bool ChartModel::setDependencyLag(const QUuid &id, int lagDays)
{
    lagDays = std::clamp(lagDays, kLagMin, kLagMax);
    const Dependency *d = findDependency(id);
    if (!d)
        return false;
    const auto ends = lagEnds(*this, *d);
    GanttItem *succ = find(d->to);
    if (!ends || !succ)
        return false;
    QDate day = ends->first;
    for (int counted = 0; counted < lagDays; day = day.addDays(1))
        if (isLagWorkingDay(*this, day))
            ++counted;
    const bool anchoredByStart = !DependencyTypes::successorUsesFinish(d->type);
    if (anchoredByStart)
        while (!isLagWorkingDay(*this, day))
            day = day.addDays(1);
    const QDate newStart = anchoredByStart ? day : day.addDays(-succ->duration);
    if (newStart == succ->start)
        return false;
    const QDate previousStart = succ->start, previousFinish = succ->finish();
    succ->start = newStart;
    // Its relationships still hold their floors, as after a drag.
    std::optional<QDate> floor;
    for (const Dependency &in : dependencies) {
        const GanttItem *pred = in.to == succ->id ? find(in.from) : nullptr;
        if (!pred)
            continue;
        const QDate driving = DependencyTypes::predecessorUsesFinish(in.type) ? pred->finish() : pred->start;
        const QDate earliest = DependencyTypes::successorUsesFinish(in.type) ? driving.addDays(-succ->duration) : driving;
        if (!floor || earliest > *floor)
            floor = earliest;
    }
    if (floor && succ->start < *floor)
        succ->start = *floor;
    // What follows moves with it, in one pass in dependency order, as after a drag.
    const Scheduler::SpanChange change{int(previousStart.daysTo(succ->start)), int(previousFinish.daysTo(succ->finish()))};
    Scheduler::propagateShifts(*this, {{succ->id, change}});
    return true;
}

const Resource *ChartModel::findResource(const QUuid &id) const
{
    for (const Resource &r : resources)
        if (r.id == id)
            return &r;
    return nullptr;
}

Resource *ChartModel::findResource(const QUuid &id)
{
    for (Resource &r : resources)
        if (r.id == id)
            return &r;
    return nullptr;
}

QVector<const Resource *> ChartModel::assignedResources(const GanttItem &it) const
{
    QVector<const Resource *> out;
    for (const QUuid &id : it.resourceIDs)
        if (const Resource *r = findResource(id))
            out.push_back(r);
    return out;
}

namespace {
// The Mac's ChartModel.assumedResource: what an unallocated effort-driven task is sized
// against, so 40 hours with nobody on it is a normal five-day task.
const Resource &assumedResource()
{
    static const Resource r = [] {
        Resource a;
        a.name = QStringLiteral("Unassigned");
        return a;
    }();
    return r;
}
} // namespace

double ChartModel::dailyEffortHours(const GanttItem &it) const
{
    const auto assigned = assignedResources(it);
    if (assigned.isEmpty())
        return assumedResource().hoursPerWorkingDay();
    double total = 0;
    for (const Resource *r : assigned)
        total += r->hoursPerWorkingDay();
    return total;
}

QSet<int> ChartModel::workingWeekdays(const GanttItem &it) const
{
    const auto assigned = assignedResources(it);
    if (assigned.isEmpty())
        return assumedResource().workCalendar.workingWeekdays;
    QSet<int> days;
    for (const Resource *r : assigned)
        days.unite(r->workCalendar.workingWeekdays);
    return days;
}

bool ChartModel::isHoliday(const QDate &d) const
{
    for (const Holiday &h : holidays)
        if (h.date == d)
            return true;
    return false;
}

void ChartModel::setHolidays(QVector<Holiday> list)
{
    QVector<Holiday> out;
    for (const Holiday &h : list) {
        if (!h.date.isValid())
            continue;
        out.removeIf([&](const Holiday &o) { return o.date == h.date; });
        out.push_back(h);
    }
    std::sort(out.begin(), out.end(), [](const Holiday &a, const Holiday &b) { return a.date < b.date; });
    holidays = out;
}

bool ChartModel::resourceWorksOn(const Resource &r, const QDate &d) const
{
    return r.workCalendar.isWorkingDay(d) && !isHoliday(d) && !r.isOnLeave(d);
}

bool ChartModel::worksOn(const GanttItem &it, const QDate &d) const
{
    const auto assigned = assignedResources(it);
    if (assigned.isEmpty())
        return resourceWorksOn(assumedResource(), d);
    return std::any_of(assigned.begin(), assigned.end(), [&](const Resource *r) { return resourceWorksOn(*r, d); });
}

bool ChartModel::isWorkingDayTask(const GanttItem &it) const
{
    return it.kind == ItemKind::Task && !it.isEffortDriven() && !assignedResources(it).isEmpty();
}

bool ChartModel::startsOnNonWorkingDay(const GanttItem &it) const
{
    if (it.kind != ItemKind::Task || !(isWorkingDayTask(it) || it.isEffortDriven()))
        return false;
    return !workingWeekdays(it).isEmpty() && !worksOn(it, it.start);
}

std::optional<int> ChartModel::spanForWorkingDays(const GanttItem &it, int workingDays) const
{
    const QSet<int> weekdays = workingWeekdays(it);
    if (weekdays.isEmpty())
        return std::nullopt;
    const int needed = std::max(1, workingDays);
    // Walk forward from the task's own start, so a one-day job starting on a Saturday runs
    // Saturday to Monday.
    int covered = 0, days = 0;
    while (covered < needed && days < 3650) {
        // A day counts when at least one of its resources works it (v0.67: leave too).
        if (worksOn(it, it.start.addDays(days)))
            ++covered;
        ++days;
    }
    return std::max(1, days);
}

std::optional<int> ChartModel::effortDrivenDuration(const GanttItem &it) const
{
    if (!it.isEffortDriven() || *it.allocatedHours <= 0)
        return std::nullopt;
    const double daily = dailyEffortHours(it);
    if (daily <= 0)
        return std::nullopt;
    return spanForWorkingDays(it, std::max(1, int(std::ceil(*it.allocatedHours / daily))));
}

std::optional<int> ChartModel::derivedDuration(const GanttItem &it) const
{
    if (it.isEffortDriven())
        return effortDrivenDuration(it);
    if (it.workDays && isWorkingDayTask(it))
        return spanForWorkingDays(it, *it.workDays);
    return std::nullopt;
}

void ChartModel::settleWorkDays()
{
    for (GanttItem &it : items) {
        if (isWorkingDayTask(it)) {
            if (!it.workDays)
                it.workDays = std::max(1, it.duration);
        } else {
            it.workDays.reset();
        }
    }
}

int ChartModel::workingDayCount(const GanttItem &it) const
{
    int count = 0;
    for (int i = 0; i < std::max(1, it.duration); ++i)
        if (worksOn(it, it.start.addDays(i)))
            ++count;
    return count;
}

double ChartModel::equivalentAllocatedHours(const GanttItem &it) const
{
    const int days = std::max(1, workingDayCount(it));
    const double daily = dailyEffortHours(it);
    if (daily <= 0)
        return days * WorkCalendar::standard().hoursPerDay;
    return std::round(days * daily);
}

QString ChartModel::uniqueResourceName(const QString &base) const
{
    QSet<QString> taken;
    for (const Resource &r : resources)
        taken.insert(r.name);
    if (!taken.contains(base))
        return base;
    int n = 1;
    while (taken.contains(QStringLiteral("%1-%2").arg(base).arg(n)))
        ++n;
    return QStringLiteral("%1-%2").arg(base).arg(n);
}

QUuid ChartModel::addResource(const QString &name)
{
    Resource r;
    r.id = QUuid::createUuid();
    r.name = name.isEmpty() ? uniqueResourceName() : name;
    r.color = Resource::paletteColor(resources.size());
    resources.push_back(r);
    return r.id;
}

void ChartModel::removeResource(const QUuid &id)
{
    resources.removeIf([&](const Resource &r) { return r.id == id; });
    for (GanttItem &it : items)
        it.resourceIDs.removeAll(id);
}

void ChartModel::allocate(const QUuid &resourceID, const QUuid &itemID)
{
    GanttItem *it = find(itemID);
    if (!findResource(resourceID) || !it || !canAllocate(*it) || it->resourceIDs.contains(resourceID))
        return;
    it->resourceIDs.push_back(resourceID);
}

void ChartModel::deallocate(const QUuid &resourceID, const QUuid &itemID)
{
    if (GanttItem *it = find(itemID))
        it->resourceIDs.removeAll(resourceID);
}

// ---------------------------------------------------------------------------------------
// Themes


bool ChartModel::hasCustomColors() const
{
    return std::any_of(items.cbegin(), items.cend(),
                       [](const GanttItem &it) { return it.themeColor.isCustom() || it.text.textColor.has_value(); });
}

void ChartModel::applyTheme(const ChartTheme &t, bool restyleCustom)
{
    theme = t;
    if (restyleCustom)
        for (GanttItem &it : items) {
            it.themeColor = ThemeColor::kindDefault();
            it.text.textColor.reset();
        }
    resolveThemeColors();
}

void ChartModel::setColor(const QUuid &id, const ThemeColor &ref, const QColor &custom)
{
    GanttItem *it = find(id);
    if (!it)
        return;
    // Colouring by phase, a swatch picked on a phase's summary is the whole phase's colour.
    if (colorRule && colorRule->kind == ColorRule::Kind::Phase && ref.source == ThemeColor::Source::Palette
        && it->kind == ItemKind::Summary && it->parent.isNull() && it->themeColor.source == ThemeColor::Source::KindDefault) {
        it->phaseSlot = ref.slot;
        resolveThemeColors();
        return;
    }
    it->themeColor = ref;
    if (ref.isCustom() && custom.isValid())
        it->color = QColor(custom.red(), custom.green(), custom.blue());
    if (const auto c = theme.color(ref, it->kind))
        it->color = *c;
}

QString ChartModel::resolvedPageTitle() const
{
    if (page.title && !page.title->trimmed().isEmpty())
        return *page.title;
    return tabName.isEmpty() ? QStringLiteral("Untitled") : tabName;
}

QString ChartModel::pageTitleDate(const QDate &today) const
{
    QDate d;
    switch (page.date) {
    case TitleDate::None: return {};
    case TitleDate::Today: d = today; break;
    case TitleDate::Fixed: d = page.fixedDate.value_or(today); break;
    }
    // Day, abbreviated month, year, as the Mac's .dateTime.day().month(.abbreviated).year().
    return QLocale().toString(d, QStringLiteral("d MMM yyyy"));
}

ChartModel::InsertionPoint ChartModel::insertionPoint(const QUuid &selected, int firstVisibleDay) const
{
    InsertionPoint point;
    for (const GanttItem &it : items) {
        const bool freeHeight = it.kind == ItemKind::Box || it.kind == ItemKind::Text
            || it.kind == ItemKind::TextBox || it.kind == ItemKind::Callout;
        const int rows = freeHeight ? std::max(1, int(std::ceil(it.heightRows))) : 1;
        point.row = std::max(point.row, it.row + rows);
    }
    QDate day = projectStart.addDays(std::max(0, firstVisibleDay));
    if (const GanttItem *sel = selected.isNull() ? nullptr : find(selected);
        sel && (sel->kind == ItemKind::Task || sel->kind == ItemKind::Milestone || sel->kind == ItemKind::Summary))
        day = sel->kind == ItemKind::Milestone ? sel->start : sel->finish();
    // Either way, a weekend moves on to the Monday.
    while (day.dayOfWeek() >= 6)
        day = day.addDays(1);
    point.day = int(projectStart.daysTo(day));
    return point;
}
