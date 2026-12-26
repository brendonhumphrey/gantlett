#pragma once

#include "ChartModel.h"

#include <optional>

// The plan at a glance, for the background inspector's Summary group and the assistant's
// chart state (the Mac's PlanSummary; see the Summary in docs/spec/canvas.md): how many
// things it holds, who works on it, how much work that is, and how long it runs. Worked out
// from the chart as it stands, so it's always current.
//
// Work is counted exactly as the utilisation graph counts demand, so the two agree: each
// allocated resource contributes one day of itself for every task it's on that day, on the
// days its own calendar works. The hours of an effort-driven task nobody is on are counted
// apart, as work not yet staffed, since the graph has nobody to show them against.
struct PlanSummary {
    int tasks = 0;
    int milestones = 0;
    int summaries = 0;
    int resources = 0;
    // The resources' availability added up: people, where a three-person team counts as three.
    double people = 0;
    // Allocated work over the plan's span, in hours.
    double hours = 0;
    // Hours of effort-driven tasks with nobody allocated.
    double unstaffedHours = 0;
    // The allocated work as people working full time, on average, over the working days.
    double fullTimeEquivalents = 0;
    // The first day anything starts and the last day anything is worked, as day offsets
    // from the project start; absent for a plan with no schedule items.
    std::optional<int> firstDay;
    std::optional<int> lastDay;
    int calendarDays = 0;
    int workingDays = 0; // Monday to Friday within the span
    // How many items have a deadline, and how many miss theirs.
    int deadlines = 0;
    int missedDeadlines = 0;

    static PlanSummary compute(const ChartModel &chart);

    // "21 Sep – 7 Oct 2026", naming the last day worked; empty with nothing scheduled.
    QString spanText(const ChartModel &chart) const;

    // A number as the inspector shows it: whole when it is whole, else to one decimal place.
    static QString format(double value);
};
