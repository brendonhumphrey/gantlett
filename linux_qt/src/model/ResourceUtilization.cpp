#include "ResourceUtilization.h"

#include <QHash>
#include <QLocale>
#include <cmath>

double ResourceUtilization::Day::total() const
{
    double t = 0;
    for (const Segment &s : segments)
        t += s.demand;
    return t;
}

bool ResourceUtilization::Day::isOverAllocated() const
{
    double excess = 0;
    for (const Segment &s : segments)
        excess += s.excess();
    return excess > kTolerance;
}

double ResourceUtilization::dailyContribution(ResourceGraphUnit unit, const Resource &r)
{
    return unit == ResourceGraphUnit::HoursPerDay ? r.hoursPerWorkingDay() : std::max(0.0, r.availability);
}

QString ResourceUtilization::label(ResourceGraphUnit unit, double value)
{
    const int decimals = unit == ResourceGraphUnit::HoursPerDay ? 1 : 2;
    QString text = QLocale().toString(value, 'f', decimals);
    // Whole numbers stay whole: "16h", not "16.0h".
    if (text.contains(QLocale().decimalPoint())) {
        while (text.endsWith(QLatin1Char('0')))
            text.chop(1);
        if (text.endsWith(QLocale().decimalPoint()))
            text.chop(1);
    }
    return unit == ResourceGraphUnit::HoursPerDay ? text + QLatin1Char('h') : text;
}

QString ResourceUtilization::title(ResourceGraphUnit unit)
{
    return unit == ResourceGraphUnit::HoursPerDay ? QStringLiteral("Hours / Day") : QStringLiteral("People (FTE)");
}

QString ResourceUtilization::axisTitle(ResourceGraphUnit unit)
{
    return unit == ResourceGraphUnit::HoursPerDay ? QStringLiteral("hours / day") : QStringLiteral("FTE");
}

ResourceUtilization ResourceUtilization::compute(const ChartModel &m, const QDate &origin, int dayCount,
                                                 std::optional<ResourceGraphUnit> unit)
{
    ResourceUtilization u;
    u.unit = unit.value_or(m.resourceGraphUnit);
    QVector<GanttItem> tasks; // every occurrence of one that repeats
    for (const GanttItem &it : m.items)
        if (it.kind == ItemKind::Task && !it.resourceIDs.isEmpty())
            tasks += m.occurrences(it);

    QSet<QUuid> appeared, overallocated;
    u.days.reserve(std::max(0, dayCount));
    for (int day = 0; day < dayCount; ++day) {
        const QDate date = origin.addDays(day);
        // How many running tasks each resource is on today; a duplicated allocation on one
        // task is still one task's work.
        QHash<QUuid, int> taskCounts;
        for (const GanttItem &t : std::as_const(tasks)) {
            if (!(t.start <= date && date < t.finish()))
                continue;
            const QSet<QUuid> ids(t.resourceIDs.begin(), t.resourceIDs.end());
            for (const QUuid &id : ids)
                taskCounts[id] += 1;
        }
        Day d;
        // A holiday, or a resource's leave, asks nothing of it and offers no capacity.
        for (const Resource &r : m.resources) {
            if (!m.resourceWorksOn(r, date))
                continue;
            const double contribution = dailyContribution(u.unit, r);
            d.capacity += contribution;
            const int count = taskCounts.value(r.id);
            if (count <= 0 || contribution <= 0)
                continue;
            d.segments.push_back(Segment{r.id, r.color, contribution * count, contribution});
            appeared.insert(r.id);
            if (count > 1)
                overallocated.insert(r.id);
        }
        u.days.push_back(d);
    }
    for (const Resource &r : m.resources)
        if (appeared.contains(r.id))
            u.legend.push_back(LegendEntry{r.name, r.color, overallocated.contains(r.id)});
    return u;
}

double ResourceUtilization::peakDemand() const
{
    double peak = 0;
    for (const Day &d : days)
        peak = std::max(peak, d.total());
    return peak;
}

double ResourceUtilization::peakCapacity() const
{
    double peak = 0;
    for (const Day &d : days)
        peak = std::max(peak, d.capacity);
    return peak;
}

bool ResourceUtilization::hasOverAllocation() const
{
    for (const Day &d : days)
        if (d.isOverAllocated())
            return true;
    return false;
}

QString ResourceUtilization::peakSummary() const
{
    const QString peak = QStringLiteral("peak ") + label(unit, peakDemand());
    return hasOverAllocation() ? peak + QStringLiteral(" · over-allocated") : peak;
}

double ResourceUtilization::gridStep() const
{
    static const double hours[] = {1, 2, 4, 8, 16, 24, 40, 80, 160, 400, 800};
    static const double fte[] = {0.25, 0.5, 1, 2, 5, 10, 25, 50, 100};
    const double range = std::max(peakDemand(), peakCapacity());
    if (range <= 0)
        return unit == ResourceGraphUnit::HoursPerDay ? 8 : 1;
    if (unit == ResourceGraphUnit::HoursPerDay) {
        for (double s : hours)
            if (s >= range / 4)
                return s;
        return 800;
    }
    for (double s : fte)
        if (s >= range / 4)
            return s;
    return 100;
}

double ResourceUtilization::axisMaximum() const
{
    const double range = std::max(peakDemand(), peakCapacity());
    const double step = gridStep();
    if (range <= 0 || step <= 0)
        return step;
    return std::ceil(range / step) * step;
}
