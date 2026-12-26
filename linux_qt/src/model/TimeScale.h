#pragma once

#include "PageSettings.h"

#include <QDate>
#include <QString>

// The time scale's arithmetic (see docs/spec/time-scale.md): the folded axis that
// hides Saturdays and Sundays, and the fiscal quarters and years and week names the header
// draws. Pure date math on Julian day numbers, so it's the same for every origin and zoom;
// ChartMetrics turns its columns into points.
namespace TimeScale {

// 0 for Monday … 6 for Sunday. Julian day 0 was a Monday.
int weekdayIndex(qint64 julianDay);
inline bool isWeekend(qint64 julianDay) { return weekdayIndex(julianDay) >= 5; }

// The column a (fractional) Julian day draws at, counted from Julian day 0. With weekends
// shown a column is a day. With them hidden only weekdays have width: a weekday's fraction
// counts, a weekend day's doesn't, so every instant of a Saturday or Sunday sits on the
// Monday's left edge.
double column(double julianDay, bool hidesWeekends);
// The Julian day at a column. A column boundary is taken as the start of the weekday on its
// right, or, with `endBias`, the midnight after the weekday on its left (an end dragged to a
// Monday's boundary ends on the Friday). With weekends shown the two agree.
double dayAtColumn(double column, bool hidesWeekends, bool endBias = false);
// `d` moved `columns` columns along the axis: whole days with weekends shown, weekdays with
// them hidden, starting from the column `d` draws in (a weekend day draws in the Monday's) and
// landing on a weekday. Zero columns leaves `d` exactly where it is.
QDate shifted(const QDate &d, int columns, bool hidesWeekends);

// Fiscal time, for a fiscal year starting on the first of `fiscalStartMonth` (1–12). A fiscal
// year is named by the calendar year it ends in; with January it is the calendar year.
int fiscalYear(const QDate &d, int fiscalStartMonth);
int fiscalQuarter(const QDate &d, int fiscalStartMonth); // 1–4
QDate quarterStart(const QDate &d, int fiscalStartMonth);
QDate yearStart(const QDate &d, int fiscalStartMonth);
inline bool isQuarterStart(const QDate &d, int fy) { return quarterStart(d, fy) == d; }
inline bool isYearStart(const QDate &d, int fy) { return yearStart(d, fy) == d; }
// "2026" for a calendar year, "FY27" for a fiscal one.
QString yearLabel(const QDate &d, int fiscalStartMonth);
// "Q3 2026", or "Q1 FY27".
QString quarterLabel(const QDate &d, int fiscalStartMonth);
// "Q1" … "Q4", for a cell.
QString quarterName(const QDate &d, int fiscalStartMonth);
// How the header names the week starting on `monday`: its date ("21 Sep", with the year when
// `withYear`) or its ISO 8601 week number ("W38").
QString weekLabel(const QDate &monday, WeekLabels labels, bool withYear = false);
// The width a header period name is taken to need: 6.5 points a character and 8 of margin,
// the same estimate on the Mac, so both leave out the same names (v0.68).
inline double estimatedLabelWidth(const QString &text) { return text.size() * 6.5 + 8; }

} // namespace TimeScale
