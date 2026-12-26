#pragma once

#include "ChartModel.h"

// How much resource the chart asks for on each day, and how much its resources could
// deliver that day: the series the utilisation graph plots (the Mac's ResourceUtilization).
//
// Demand is counted per resource per day: a resource contributes one day of itself for
// every task it's on that day, on the days its own calendar covers, so one person on two
// overlapping tasks reads as twice themselves. Over-allocation is judged per resource, not
// by comparing the day's totals, because one person double-booked while a colleague idles
// nets out to a total the team could deliver, and nobody can hand half their day to
// someone else. Allocation alone counts, effort-driven or not; the fictional resource an
// unallocated effort-driven task is sized against never appears.
struct ResourceUtilization {
    static constexpr double kTolerance = 0.0001;

    struct Segment {
        QUuid resourceID;
        QColor color;
        double demand = 0;        // its contribution once per task it's on today
        double dailyCapacity = 0; // one day of it
        double excess() const { return std::max(0.0, demand - dailyCapacity); }
        bool isOverallocated() const { return excess() > kTolerance; }
    };
    struct Day {
        QVector<Segment> segments; // in the chart's resource order, so colours stack consistently
        double capacity = 0;       // everyone whose calendar covers today, allocated or idle
        double total() const;
        bool isOverAllocated() const;
    };
    struct LegendEntry {
        QString name;
        QColor color;
        bool isOverallocated = false;
    };

    ResourceGraphUnit unit = ResourceGraphUnit::HoursPerDay;
    QVector<Day> days; // one per page day, from the metrics' origin
    QVector<LegendEntry> legend;

    // In the chart's own unit unless another is asked for (the plan summary reads both).
    static ResourceUtilization compute(const ChartModel &m, const QDate &origin, int dayCount,
                                       std::optional<ResourceGraphUnit> unit = std::nullopt);

    bool isEmpty() const { return legend.isEmpty(); }
    double peakDemand() const;
    double peakCapacity() const;
    bool hasOverAllocation() const;
    // "peak 16h", or "peak 16h · over-allocated".
    QString peakSummary() const;
    // About four gridlines, on a ladder of round steps (hours climb in working days).
    double gridStep() const;
    double axisMaximum() const;

    static double dailyContribution(ResourceGraphUnit unit, const Resource &r);
    // "16h" for hours, a bare "1.5" for FTE.
    static QString label(ResourceGraphUnit unit, double value);
    static QString title(ResourceGraphUnit unit);     // the picker's "Hours / Day"
    static QString axisTitle(ResourceGraphUnit unit); // the band's "hours / day"
};
