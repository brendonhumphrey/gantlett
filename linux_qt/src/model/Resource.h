#pragma once

#include "External.h"

#include <QColor>
#include <QDate>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QUuid>
#include <QVector>
#include <algorithm>

// What the resource utilisation graph's y axis counts: hours of work a day, or full-time
// equivalents. Both measure the same demand, so only the scale and labels differ.
enum class ResourceGraphUnit { HoursPerDay, FullTimeEquivalents };

// When a resource works: which weekdays, and how long its working day is. The other half
// of what a resource delivers is Resource::availability; this half is what stretches an
// effort-driven task across the weekends and days off inside it.
struct WorkCalendar {
    // Weekdays numbered as the macOS app (and its files) number them: Sunday = 1 through
    // Saturday = 7.
    QSet<int> workingWeekdays{2, 3, 4, 5, 6};
    double hoursPerDay = 8;

    static WorkCalendar standard() { return {}; }  // Mon–Fri, 8 hours
    static WorkCalendar sevenDay() { return {{1, 2, 3, 4, 5, 6, 7}, 8}; }
    static WorkCalendar fourDay() { return {{2, 3, 4, 5}, 8}; }

    // The Mac's weekday number for a date.
    static int weekday(const QDate &d) { return d.dayOfWeek() % 7 + 1; }
    bool isWorkingDay(const QDate &d) const { return workingWeekdays.contains(weekday(d)); }
    // "Mon–Fri" where the days run together, else a list ("Mon, Wed, Fri").
    QString shortDescription() const;

    bool operator==(const WorkCalendar &) const = default;
};

// A period a resource doesn't work, whatever its work calendar says (v0.67): its first and
// last days, inclusive, and why.
struct LeavePeriod {
    QDate from;
    QDate to;
    QString note;

    bool contains(const QDate &d) const { return from <= d && d <= to; }
    bool operator==(const LeavePeriod &) const = default;
};

// A person, or a team of people: a team is the same type with a higher availability
// (300% for three), so nothing in the scheduling needs to tell them apart.
struct Resource {
    QUuid id;
    QString name;
    double availability = 1; // 1 full time, 0.5 half, 3 a three-person team
    WorkCalendar workCalendar;
    QColor color;            // its badge colour on task bars
    double opacity = 1;
    QString notes;
    // Its leave, in date order, each period the right way round (see setLeave).
    QVector<LeavePeriod> leave;
    // Who it stands for somewhere else (a GitLab user), if anybody.
    std::optional<ExternalRef> external;
    // The JSON this resource was read from; see GanttItem::source.
    QJsonObject source;

    bool isOnLeave(const QDate &d) const
    {
        return std::any_of(leave.begin(), leave.end(), [&](const LeavePeriod &p) { return p.contains(d); });
    }
    // Replaces the leave: invalid periods dropped, back-to-front ones turned round, in order.
    void setLeave(QVector<LeavePeriod> periods);

    // Hours delivered on one of its own working days: what effort-driven durations divide by.
    double hoursPerWorkingDay() const { return std::max(0.0, availability) * std::max(0.0, workCalendar.hoursPerDay); }
    // The initial of each of the first two words ("Build Team" -> "BT"), or the first two
    // letters of a one-word name ("Alice" -> "AL").
    QString initials() const;

    // The colours new resources cycle through, the Mac's Resource.palette.
    static QColor paletteColor(int index);

    bool operator==(const Resource &) const = default;
};
