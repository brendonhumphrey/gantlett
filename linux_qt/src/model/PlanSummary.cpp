#include "PlanSummary.h"

#include "Deadlines.h"
#include "ResourceUtilization.h"

#include <QLocale>
#include <climits>
#include <cmath>

PlanSummary PlanSummary::compute(const ChartModel &chart)
{
    PlanSummary s;
    QVector<const GanttItem *> scheduled;
    for (const GanttItem &it : chart.items)
        if (it.kind == ItemKind::Task || it.kind == ItemKind::Milestone || it.kind == ItemKind::Summary)
            scheduled.push_back(&it);
    for (const GanttItem *it : scheduled) {
        if (it->kind == ItemKind::Task) ++s.tasks;
        else if (it->kind == ItemKind::Milestone) ++s.milestones;
        else ++s.summaries;
        s.deadlines += it->deadline.has_value();
    }
    s.missedDeadlines = Deadlines::missed(chart).size();
    s.resources = chart.resources.size();
    for (const Resource &r : chart.resources)
        s.people += std::max(0.0, r.availability);

    for (const GanttItem &it : chart.items)
        if (it.kind == ItemKind::Task && it.resourceIDs.isEmpty() && it.allocatedHours)
            s.unstaffedHours += *it.allocatedHours * chart.occurrences(it).size();

    if (scheduled.isEmpty())
        return s;
    // The last day worked, not the midnight after it; a milestone falls on its own day.
    int first = INT_MAX, end = INT_MIN;
    for (const GanttItem *it : scheduled) {
        const int start = int(chart.projectStart.daysTo(it->start));
        first = std::min(first, start);
        const int finish = int(chart.projectStart.daysTo(chart.seriesFinish(*it)));
        end = std::max(end, it->kind == ItemKind::Milestone || it->duration <= 0 ? finish : finish - 1);
    }
    const int last = std::max(first, end);
    s.firstDay = first;
    s.lastDay = last;
    s.calendarDays = last - first + 1;
    for (int day = first; day <= last; ++day)
        if (chart.projectStart.addDays(day).dayOfWeek() <= 5)
            ++s.workingDays;

    // The graph's own series, read over the plan's days. It runs from day zero, so a plan
    // that starts before the project (a negative first day) is counted from its start.
    const int dayCount = last + 1;
    const auto hours = ResourceUtilization::compute(chart, chart.projectStart, dayCount, ResourceGraphUnit::HoursPerDay);
    const auto fte = ResourceUtilization::compute(chart, chart.projectStart, dayCount, ResourceGraphUnit::FullTimeEquivalents);
    const int from = std::max(0, first), to = std::max(0, last);
    double fteDays = 0;
    for (int day = from; day <= to && day < hours.days.size(); ++day) {
        s.hours += hours.days[day].total();
        fteDays += fte.days[day].total();
    }
    s.fullTimeEquivalents = s.workingDays > 0 ? fteDays / s.workingDays : 0;
    return s;
}

QString PlanSummary::spanText(const ChartModel &chart) const
{
    if (!firstDay || !lastDay)
        return {};
    const QDate start = chart.projectStart.addDays(*firstDay), finish = chart.projectStart.addDays(*lastDay);
    const QLocale locale;
    const QString startText = locale.toString(start, start.year() == finish.year() ? QStringLiteral("d MMM") : QStringLiteral("d MMM yyyy"));
    return startText + QStringLiteral(" – ") + locale.toString(finish, QStringLiteral("d MMM yyyy"));
}

QString PlanSummary::format(double value)
{
    const double rounded = std::round(value * 10) / 10;
    return rounded == std::round(rounded) ? QLocale().toString(qlonglong(rounded)) : QLocale().toString(rounded, 'f', 1);
}
