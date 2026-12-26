#include "TimeScale.h"

#include <QLocale>
#include <algorithm>
#include <cmath>

namespace TimeScale {

namespace {

qint64 floorDiv(qint64 a, qint64 b)
{
    qint64 q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0)))
        --q;
    return q;
}

// Weekdays in [0, day): five in every whole week, then the leading weekdays of the rest.
qint64 weekdaysBefore(qint64 day)
{
    const qint64 weeks = floorDiv(day, 7);
    const qint64 rest = day - weeks * 7;
    return weeks * 5 + std::min<qint64>(rest, 5);
}

// The weekday occupying whole column `c` with weekends hidden.
qint64 weekdayAt(qint64 c)
{
    const qint64 weeks = floorDiv(c, 5);
    return weeks * 7 + (c - weeks * 5);
}

int monthOffset(const QDate &d, int fy)
{
    return (d.month() - std::clamp(fy, 1, 12) + 12) % 12;
}

} // namespace

int weekdayIndex(qint64 julianDay)
{
    return int(julianDay - floorDiv(julianDay, 7) * 7);
}

double column(double julianDay, bool hidesWeekends)
{
    if (!hidesWeekends)
        return julianDay;
    const double whole = std::floor(julianDay);
    const qint64 day = qint64(whole);
    return double(weekdaysBefore(day)) + (isWeekend(day) ? 0.0 : julianDay - whole);
}

double dayAtColumn(double c, bool hidesWeekends, bool endBias)
{
    if (!hidesWeekends)
        return c;
    const double whole = std::floor(c);
    const double fraction = c - whole;
    if (endBias && fraction == 0)
        return double(weekdayAt(qint64(whole) - 1)) + 1;
    return double(weekdayAt(qint64(whole))) + fraction;
}

QDate shifted(const QDate &d, int columns, bool hidesWeekends)
{
    if (columns == 0)
        return d;
    if (!hidesWeekends)
        return d.addDays(columns);
    const qint64 c = weekdaysBefore(d.toJulianDay()) + columns;
    return QDate::fromJulianDay(weekdayAt(c));
}

int fiscalYear(const QDate &d, int fy)
{
    if (fy <= 1)
        return d.year();
    return d.month() >= fy ? d.year() + 1 : d.year();
}

int fiscalQuarter(const QDate &d, int fy)
{
    return monthOffset(d, fy) / 3 + 1;
}

QDate quarterStart(const QDate &d, int fy)
{
    return QDate(d.year(), d.month(), 1).addMonths(-(monthOffset(d, fy) % 3));
}

QDate yearStart(const QDate &d, int fy)
{
    return QDate(d.year(), d.month(), 1).addMonths(-monthOffset(d, fy));
}

QString yearLabel(const QDate &d, int fy)
{
    if (fy <= 1)
        return QString::number(d.year());
    return QStringLiteral("FY%1").arg(fiscalYear(d, fy) % 100, 2, 10, QLatin1Char('0'));
}

QString quarterName(const QDate &d, int fy)
{
    return QStringLiteral("Q%1").arg(fiscalQuarter(d, fy));
}

QString quarterLabel(const QDate &d, int fy)
{
    return quarterName(d, fy) + QLatin1Char(' ') + yearLabel(d, fy);
}

QString weekLabel(const QDate &monday, WeekLabels labels, bool withYear)
{
    if (labels == WeekLabels::Number)
        return QStringLiteral("W%1").arg(monday.weekNumber());
    return QLocale().toString(monday, withYear ? QStringLiteral("d MMM yyyy") : QStringLiteral("d MMM"));
}

} // namespace TimeScale
