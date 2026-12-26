#include "Recurrence.h"

#include "ChartModel.h"
#include "render/ChartMetrics.h"
#include "render/LabelPlacement.h"

#include <QJsonObject>
#include <algorithm>
#include <cmath>

// ---------------------------------------------------------------------------------------
// The rule

Recurrence Recurrence::make(Unit unit, const End &end, int every, bool byWeekday)
{
    Recurrence r;
    r.every = std::clamp(every, kMinEvery, kMaxEvery);
    r.unit = unit;
    r.byWeekday = byWeekday && unit == Unit::Months;
    r.end = end.isByCount() ? End::after(std::clamp(end.times, 1, kLimit)) : End::onDate(end.until);
    return r;
}

QString Recurrence::unitName(Unit unit)
{
    switch (unit) {
    case Unit::Days: return QStringLiteral("days");
    case Unit::Weeks: return QStringLiteral("weeks");
    case Unit::Months: return QStringLiteral("months");
    }
    return {};
}

QString Recurrence::text() const
{
    const QString units = unitName(unit);
    const QString often = every == 1 ? QStringLiteral("every ") + units.chopped(1) : QStringLiteral("every %1 %2").arg(every).arg(units);
    const QString ending = end.isByCount() ? QStringLiteral("for %1 %2").arg(end.times).arg(end.times == 1 ? QStringLiteral("time") : QStringLiteral("times"))
                                           : QStringLiteral("until ") + end.until.toString(Qt::ISODate);
    return often + (byWeekday ? QStringLiteral(" by weekday ") : QStringLiteral(" ")) + ending;
}

std::optional<Recurrence> Recurrence::fromText(const QString &text)
{
    QStringList words = text.toLower().simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.isEmpty())
        return std::nullopt;
    const QString first = words.takeFirst();
    int every = 1;
    Unit unit;
    if (first == QLatin1String("daily")) {
        unit = Unit::Days;
    } else if (first == QLatin1String("weekly")) {
        unit = Unit::Weeks;
    } else if (first == QLatin1String("fortnightly") || first == QLatin1String("biweekly")) {
        every = 2;
        unit = Unit::Weeks;
    } else if (first == QLatin1String("monthly")) {
        unit = Unit::Months;
    } else if (first == QLatin1String("quarterly")) {
        every = 3;
        unit = Unit::Months;
    } else if (first == QLatin1String("every")) {
        bool isNumber = false;
        if (const int count = words.value(0).toInt(&isNumber); isNumber) {
            if (count < kMinEvery || count > kMaxEvery)
                return std::nullopt;
            every = count;
            words.removeFirst();
        }
        if (words.isEmpty())
            return std::nullopt;
        const QString named = words.takeFirst();
        std::optional<Unit> found;
        for (Unit u : {Unit::Days, Unit::Weeks, Unit::Months})
            if (named == unitName(u) || named == unitName(u).chopped(1))
                found = u;
        if (!found)
            return std::nullopt;
        unit = *found;
    } else {
        return std::nullopt;
    }

    bool byWeekday = false;
    if (words.mid(0, 2) == QStringList{QStringLiteral("by"), QStringLiteral("weekday")}) {
        if (unit != Unit::Months)
            return std::nullopt;
        byWeekday = true;
        words.remove(0, 2);
    }

    if (words.size() == 2 && words[0] == QLatin1String("until")) {
        if (const QDate date = QDate::fromString(words[1], Qt::ISODate); date.isValid())
            return make(unit, End::onDate(date), every, byWeekday);
    } else if (words.size() == 3 && words[0] == QLatin1String("for")
               && (words[2] == QLatin1String("time") || words[2] == QLatin1String("times"))) {
        bool isNumber = false;
        if (const int count = words[1].toInt(&isNumber); isNumber && count >= 1 && count <= kLimit)
            return make(unit, End::after(count), every, byWeekday);
    }
    return std::nullopt;
}

QJsonObject Recurrence::toJson() const
{
    QJsonObject o{{QStringLiteral("every"), every}, {QStringLiteral("unit"), unitName(unit)}};
    if (byWeekday)
        o[QStringLiteral("byWeekday")] = true;
    if (end.isByCount())
        o[QStringLiteral("times")] = end.times;
    else
        o[QStringLiteral("until")] = end.until.toString(Qt::ISODate);
    return o;
}

std::optional<Recurrence> Recurrence::fromJson(const QJsonValue &value)
{
    const QJsonObject o = value.toObject();
    std::optional<Unit> unit;
    for (Unit u : {Unit::Days, Unit::Weeks, Unit::Months})
        if (o[QStringLiteral("unit")].toString() == unitName(u))
            unit = u;
    if (!unit)
        return std::nullopt;
    End end;
    if (const QDate until = QDate::fromString(o[QStringLiteral("until")].toString(), Qt::ISODate); until.isValid())
        end = End::onDate(until);
    else if (o[QStringLiteral("times")].isDouble())
        end = End::after(o[QStringLiteral("times")].toInt());
    else
        return std::nullopt;
    return make(*unit, end, o[QStringLiteral("every")].toInt(1), o[QStringLiteral("byWeekday")].toBool(false));
}

// ---------------------------------------------------------------------------------------
// Working them out

namespace {

// The day the occurrence `step` after the first is due, before any day off moves it. Always
// counted from the first, so the 31st comes back after a short month.
QDate dueDay(int step, const QDate &first, const Recurrence &rule)
{
    switch (rule.unit) {
    case Recurrence::Unit::Days: return first.addDays(step * rule.every);
    case Recurrence::Unit::Weeks: return first.addDays(step * rule.every * 7);
    case Recurrence::Unit::Months: {
        if (!rule.byWeekday)
            return first.addMonths(step * rule.every);
        const QDate month = QDate(first.year(), first.month(), 1).addMonths(step * rule.every);
        int offset = (first.dayOfWeek() - month.dayOfWeek() + 7) % 7 + (first.day() - 1) / 7 * 7;
        // A fifth one is the last there is.
        if (offset >= month.daysInMonth())
            offset -= 7;
        return month.addDays(offset);
    }
    }
    return {};
}

} // namespace

QVector<GanttItem> ChartModel::occurrences(const GanttItem &it) const
{
    if (!it.isRepeating())
        return {it};
    const Recurrence rule = *it.recurrence;
    const auto isDayOff = [&](const QDate &d) { return d.dayOfWeek() >= 6 || isHoliday(d); };
    // Somebody who put the first on a day off meant to.
    const bool movesOffDaysOff = !isDayOff(it.start);
    const bool countsWorkingDays = it.kind == ItemKind::Task && (isWorkingDayTask(it) || it.isEffortDriven());
    const bool someoneWorks = countsWorkingDays && !workingWeekdays(it).isEmpty();
    const int limit = rule.end.isByCount() ? rule.end.times : Recurrence::kLimit;

    QVector<GanttItem> found{it};
    // Days off and overlaps can leave some out, so more are tried than kept.
    for (int step = 1; step < Recurrence::kLimit * 8 && found.size() < limit; ++step) {
        const QDate due = dueDay(step, it.start, rule);
        if (!due.isValid() || (!rule.end.isByCount() && due > rule.end.until))
            break;
        GanttItem next = it;
        next.start = due;
        if (countsWorkingDays) {
            int moved = 0;
            while (someoneWorks && moved < 3650 && !worksOn(it, due.addDays(moved)))
                ++moved;
            if (moved < 3650)
                next.start = due.addDays(moved);
        } else if (movesOffDaysOff) {
            while (isDayOff(next.start) && due.daysTo(next.start) < 366)
                next.start = next.start.addDays(1);
        }
        next.duration = derivedDuration(next).value_or(it.duration);
        const GanttItem &last = found.last();
        if (next.start <= last.start || next.start < last.finish())
            continue;
        found.push_back(next);
    }

    const double done = std::clamp(it.percentComplete, 0.0, 1.0) * found.size();
    for (int i = 0; i < found.size(); ++i)
        found[i].percentComplete = std::clamp(done - i, 0.0, 1.0);
    return found;
}

QDate ChartModel::seriesFinish(const GanttItem &it) const
{
    return it.isRepeating() ? occurrences(it).last().finish() : it.finish();
}

GanttItem ChartModel::firstOccurrence(const GanttItem &it) const
{
    return it.isRepeating() ? occurrences(it).first() : it;
}

// ---------------------------------------------------------------------------------------
// Changing them

void ChartModel::setRecurrence(const QUuid &id, const std::optional<Recurrence> &rule)
{
    GanttItem *it = find(id);
    if (!it || !Recurrences::canRepeat(it->kind))
        return;
    it->recurrence = rule;
    projectEnd = std::max(projectEnd, seriesFinish(*it));
}

Recurrence ChartModel::startingRecurrence(const GanttItem &it, Recurrence::Unit unit) const
{
    QDate planEnd = it.finish();
    for (const GanttItem &other : items)
        if (Kinds::isSchedule(other.kind))
            planEnd = std::max(planEnd, other.finish());
    const Recurrence rule = Recurrence::make(unit, Recurrence::End::onDate(std::max(it.start, planEnd.addDays(-1))));
    GanttItem trial = it;
    trial.recurrence = rule;
    return occurrences(trial).size() > 1 ? rule : Recurrence::make(unit, Recurrence::End::after(5));
}

namespace Recurrences {

void separate(ChartModel &m, const QSet<QUuid> &ids, bool numbered)
{
    if (std::none_of(m.items.cbegin(), m.items.cend(), [&](const GanttItem &it) { return ids.contains(it.id) && it.isRepeating(); }))
        return;
    // Names stay where they stand at the chart's own row height and 100%, as on the Mac.
    ChartModel measured = m;
    measured.zoom = 1;
    const ChartMetrics cm = ChartMetrics::forModel(measured);
    QVector<GanttItem> result;
    for (const GanttItem &it : std::as_const(m.items)) {
        if (!ids.contains(it.id) || !it.isRepeating()) {
            result.push_back(it);
            continue;
        }
        const QVector<GanttItem> all = m.occurrences(it);
        bool namedBefore = false;
        if (!numbered && all.size() > 1 && it.kind == ItemKind::Task) {
            const auto placed = LabelPlacement::place(measured, it, cm);
            namedBefore = placed && placed->spot == LabelPlacement::Spot::Before;
        }
        for (int i = 0; i < all.size(); ++i) {
            GanttItem one = all[i];
            one.recurrence.reset();
            if (numbered)
                one.name = QStringLiteral("%1 %2").arg(it.name).arg(i + 1);
            if (i > 0) {
                one.id = QUuid::createUuid();
                one.baselineStart.reset();
                one.baselineFinish.reset();
                one.external.reset();
                for (const char *key : {"baselineStart", "baselineFinish", "external"})
                    one.source.remove(QLatin1String(key));
                if (!numbered)
                    one.labelPosition = LabelPosition::Hidden;
            } else if (namedBefore) {
                one.labelPosition = LabelPosition::Before;
            }
            result.push_back(one);
        }
    }
    m.items = result;
}

} // namespace Recurrences
