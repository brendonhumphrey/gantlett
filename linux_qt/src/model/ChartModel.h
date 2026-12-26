#pragma once

#include "ColorRules.h"
#include "Filter.h"
#include "GanttItem.h"
#include "PageSettings.h"
#include "Resource.h"
#include "Swimlanes.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QVector>

// A day nobody on the chart works ("Christmas Day"), whatever their work calendars say.
struct Holiday {
    QDate date;
    QString name;
    bool operator==(const Holiday &) const = default;
};

// One of a chart's baselines (see docs/spec/baselines.md, and namespace Baseline for what's
// done with them).
struct ChartBaseline {
    // An item's planned dates, the finish exclusive as in GanttItem.
    struct Span {
        QDate start, finish;
        bool operator==(const Span &) const = default;
    };

    QUuid id = QUuid::createUuid();
    QString name;
    // When it was last set; nothing for the one compared, whose moment is
    // ChartModel::baselineSetAt, and for one read from another program.
    std::optional<QDateTime> setAt = {};
    // What it recorded, by item; nothing for the one compared, whose dates are on the items.
    std::optional<QHash<QUuid, Span>> spans = {};
    QJsonObject source = {}; // its JSON as read, for the keys this build doesn't know

    static QString defaultName() { return QStringLiteral("Baseline"); }
    static constexpr int kMaxNameLength = 200;

    bool isCompared() const { return !spans; }
    bool operator==(const ChartBaseline &) const = default;
};

// One Gantt chart. A plain value type: undo works by snapshotting whole models.
struct ChartModel {
    QDate projectStart;
    QDate projectEnd;
    double zoom = 1.0;     // horizontal zoom, 1.0 == 100%
    double rowScale = 1.0; // independent row-height zoom
    static constexpr int kStartingRowCount = 12;
    int rowCount = kStartingRowCount;     // lanes shown at least; the page grows past it to fit the items
    // The utilisation band below the rows is part of the page (so it's copied and printed),
    // which is why whether it shows, and in what unit, is saved with the chart.
    bool showsResourceGraph = false;
    ResourceGraphUnit resourceGraphUnit = ResourceGraphUnit::HoursPerDay;
    bool showsBaseline = false;     // draw each baselined item's planned span beneath it
    bool showsCriticalPath = false; // outline the path that sets the finish; part of the page
    bool showsTimeline = false;     // the timeline band across the top of the page
    std::optional<QDateTime> baselineSetAt; // when the baseline was last set, if there is one
    // The chart's baselines, once it has more than one or its one has a name. The one compared
    // has only its name here: its dates are on the items. Read through Baseline::all.
    QVector<ChartBaseline> baselines;
    bool hasBaseline() const
    {
        for (const GanttItem &it : items)
            if (it.hasBaseline())
                return true;
        return false;
    }

    QVector<GanttItem> items; // paint order == z order
    QVector<Dependency> dependencies;
    // The people and teams work can be allocated to, shared by the whole chart.
    QVector<Resource> resources;
    // The chart's holidays, by date, one per date (v0.66).
    QVector<Holiday> holidays;
    bool isHoliday(const QDate &d) const;
    // Replaces the holidays, sorted by date and one per date (a later one wins).
    void setHolidays(QVector<Holiday> list);
    // Named bands of rows, in row order and clear of each other (see Swimlane).
    QVector<Swimlane> swimlanes;
    // The markers this chart defines, in legend order, which its items carry by id.
    QVector<MarkerDefinition> markers;
    // Whether markers draw, chips and legend both; on unless turned off, and saved.
    bool showsMarkers = true;
    // The chart's look (see ChartTheme): what an item with no colour of its own takes, and
    // how bars, links, and the page draw.
    ChartTheme theme = ChartTheme::classic();
    // What schedule items are coloured by (see ColorRule), if anything.
    std::optional<ColorRule> colorRule;
    // Which items show, or nothing for all of them (see ChartFilter). Part of the chart for the
    // same reason as collapsing: every picture of it is as it's seen.
    std::optional<ChartFilter> filter;
    // The title block and slide frame (see PageSettings), saved under "page".
    PageSettings page;
    // The name of the tab this chart is on, which the title block shows unless a title is
    // typed. Not saved: ChartProject keeps it in step with its sheet's name (syncTabNames).
    QString tabName;

    // The title the block shows: the one typed, or the tab's name, or "Untitled".
    QString resolvedPageTitle() const;
    // The date the block shows, formatted ("25 Sep 2026"), or empty for none. Today's date
    // is taken when drawn, so a chart printed next week says next week.
    QString pageTitleDate(const QDate &today = QDate::currentDate()) const;

    // The chart's JSON as read, less its items and dependencies, for the keys this build
    // doesn't model (resources, overlays, baseline…). See GanttItem::source.
    QJsonObject source;

    // A new project starts on the most recent Monday on or before `today` and ends 3 months later.
    static ChartModel makeNew(const QDate &today = QDate::currentDate());

    int indexOf(const QUuid &id) const;
    const GanttItem *find(const QUuid &id) const;

    // Where an object added without a drag goes (Insert menu, palette double-click; v0.68):
    // the row after the last one in use, starting where the selected schedule item finishes
    // (the day after its last day worked, or a milestone's own day), or with nothing selected
    // on the first weekday from `firstVisibleDay`. Days count from the project start.
    struct InsertionPoint {
        int day = 0;
        int row = 0;
        bool operator==(const InsertionPoint &) const = default;
    };
    InsertionPoint insertionPoint(const QUuid &selected, int firstVisibleDay) const;
    GanttItem *find(const QUuid &id);

    QVector<QUuid> childrenOf(const QUuid &parent) const;
    const Dependency *findDependency(const QUuid &id) const;
    Dependency *findDependency(const QUuid &id);

    // Lag, as the Mac's ChartModel.lagDays(of:) and setDependencyLag. The range a lag can be
    // set to: from butting up (0) to a year of working days. There's no lead, since a
    // relationship's floor stops a successor at its predecessor's end.
    static constexpr int kLagMin = 0;
    static constexpr int kLagMax = 365;
    // A relationship's lag: the working days (Monday to Friday, the same week for every link)
    // between the predecessor's driving end and the successor's anchored end, as the chart
    // places them. It isn't stored. It is the gap on the page, so dragging either task
    // changes it, and finish-to-start tasks butting up read 0 (as do a Friday finish and a
    // Monday start). Negative only when the successor sits before its floor, which removing
    // a link or importing a file can leave behind. Nothing when either end is missing.
    std::optional<int> lagDays(const Dependency &d) const;
    // Moves the link's successor so its lag is exactly `lagDays` (clamped to the range),
    // earlier or later, then reschedules as the Mac's drag does: its other relationships
    // still hold their floors, and what follows it moves with it, keeping its own gaps. A
    // successor anchored by its start lands on a working day, so setting 0 after a Friday
    // finish starts it on Monday. Returns whether anything moved; the next normalize settles
    // the rest, as after any edit.
    bool setDependencyLag(const QUuid &id, int lagDays);

    // Resources and effort-driven scheduling, as the macOS app defines them.
    const Resource *findResource(const QUuid &id) const;
    Resource *findResource(const QUuid &id);
    // The item's allocation resolved to resources, dropping any since deleted.
    QVector<const Resource *> assignedResources(const GanttItem &it) const;
    static bool canAllocate(const GanttItem &it) { return it.kind == ItemKind::Task; }
    // Hours the allocation delivers on a day all of it works; one fictional full-time,
    // Mon–Fri resource when nobody is allocated (never shown, never badged).
    double dailyEffortHours(const GanttItem &it) const;
    // Weekdays (Mac numbering) on which somebody on the allocation works.
    QSet<int> workingWeekdays(const GanttItem &it) const;
    // Whether somebody on the item's allocation works on `d`: one of their weekdays, and not
    // a holiday.
    bool worksOn(const GanttItem &it, const QDate &d) const;
    // Whether `r` works on `d`: one of its weekdays, not a holiday, and not its leave (v0.67).
    // The one test of a resource's working day, used by spans, the utilisation graph, and
    // levelling alike.
    bool resourceWorksOn(const Resource &r, const QDate &d) const;
    // A task with resources and no hours: its duration counts working days (v0.66).
    bool isWorkingDayTask(const GanttItem &it) const;
    // Whether a working-day or effort-driven task starts on a day nobody on it works, which
    // the settle pass moves on to the next working day (v0.68).
    bool startsOnNonWorkingDay(const GanttItem &it) const;
    // The calendar days from the item's start that cover `workingDays` days it works.
    std::optional<int> spanForWorkingDays(const GanttItem &it, int workingDays) const;
    // The calendar span the hours and allocation imply, or nothing when the task isn't
    // effort-driven or its allocation can't do any work (its duration is then left alone).
    std::optional<int> effortDrivenDuration(const GanttItem &it) const;
    // The derived span of an effort-driven or working-day task, or nothing for any other
    // item (whose duration is its own).
    std::optional<int> derivedDuration(const GanttItem &it) const;
    // Keeps each task's working-day count in step with its allocation: a task newly
    // allocated (or read from an older file) takes its duration as its working days; one
    // that loses its last resource, or gains hours, goes back to its calendar span.
    void settleWorkDays();
    // Days of the item's current span somebody on its allocation works.
    int workingDayCount(const GanttItem &it) const;
    // The hours that reproduce the item's current work, for switching a task to
    // effort-driven without changing what it describes.
    double equivalentAllocatedHours(const GanttItem &it) const;

    QString uniqueResourceName(const QString &base = QStringLiteral("Resource")) const;
    QUuid addResource(const QString &name = {});
    // Deletes a resource and withdraws it from every task.
    void removeResource(const QUuid &id);
    void allocate(const QUuid &resourceID, const QUuid &itemID);
    void deallocate(const QUuid &resourceID, const QUuid &itemID);

    // Repeating items, as the Mac's (Recurrence.cpp).
    // Each time `it` happens, in order, as copies of it standing where they fall, the first being
    // where the item itself is. The progress of the series is shared out among them from the
    // first. An item that doesn't repeat is just itself.
    QVector<GanttItem> occurrences(const GanttItem &it) const;
    // When the last occurrence ends (exclusive, like finish()), or the item itself if it doesn't
    // repeat.
    QDate seriesFinish(const GanttItem &it) const;
    // `it` as its own bar is drawn: a series' first occurrence shows only its own share of the
    // progress.
    GanttItem firstOccurrence(const GanttItem &it) const;
    // Sets how an item repeats, or stops it with nothing. Ignored on a kind that can't.
    void setRecurrence(const QUuid &id, const std::optional<Recurrence> &rule);
    // What an item starts with when it's first made to repeat: until the plan's last day, or a
    // few times when that's too soon to repeat at all.
    Recurrence startingRecurrence(const GanttItem &it, Recurrence::Unit unit) const;

    // Markers, as the Mac's (Markers.cpp).
    const MarkerDefinition *findMarker(const QUuid &id) const;
    QVector<AppliedMarker> appliedMarkers(const GanttItem &it) const; // in the chart's marker order
    QVector<MarkerDefinition> markersInUse() const;                    // for the legend
    QUuid addMarker(MarkerKind kind, const QString &name = {});        // named uniquely, next colour
    // Replaces a definition, keeping values valid: a flag's lose their levels, a level
    // marker's are clamped to its levels.
    void updateMarker(MarkerDefinition definition);
    void removeMarker(const QUuid &id); // and every value for it
    // Puts a marker on each item that can carry one: at `level` (the existing level, or the
    // drop level, when none), with `note` (the existing note when none). Returns whether
    // anything changed.
    bool setMarker(const QUuid &markerID, const QSet<QUuid> &itemIDs, std::optional<int> level = std::nullopt,
                   std::optional<QString> note = std::nullopt, MarkerSetter setBy = MarkerSetter::Person);
    bool clearMarker(const QUuid &markerID, const QSet<QUuid> &itemIDs);

    // Swimlanes, as the Mac's (Swimlanes.cpp).
    const Swimlane *findSwimlane(const QUuid &id) const;
    // Its colour as drawn: its palette slot, its own colour, or the palette in turn.
    QColor swimlaneColor(const Swimlane &lane) const;
    void setSwimlaneColor(const QUuid &id, const ThemeColor &ref, const QColor &custom = {});
    bool renameSwimlane(const QUuid &id, const QString &name);
    // Opens `count` rows above `row` for something on row `owner`: every object from there down
    // moves, and the swimlanes keep up.
    void openRows(int count, int row, int owner);
    // Gives a swimlane whose last row has just gone one of its own again.
    void restoreEmptySwimlanes();
    // The row a new object in a swimlane goes on: the first with nothing on it, or one opened
    // at its foot. For something with a height, or a group, the first after `after`.
    std::optional<int> freeRowInSwimlane(const QUuid &id, int after = -1);
    // Moves an object into a swimlane, a summary with everything in it, each of its rows onto
    // the next free one. One that's there already stays put.
    bool moveToSwimlane(const QUuid &itemID, const QUuid &id);
    // Insert > Swimlane. Round the rows `round` is on, and everything in it, splitting the
    // swimlane they're part of; or empty, beneath `beneath` when one is selected (or is wholly
    // what's selected), and otherwise beneath everything. Returns the new one.
    QUuid addSwimlane(const QSet<QUuid> &round = {}, const QUuid &beneath = {});
    // One over rows given outright, or nothing when they're in another already.
    std::optional<QUuid> addSwimlaneNamed(const QString &name, std::optional<int> row, int rows);
    // Insert > Swimlanes from Phases: one round each outermost summary, named after it. Where
    // another's work, or work in none, is among a phase's rows, the phase's come together first
    // and the rest follow.
    bool canMakeSwimlanesFromPhases() const;
    bool makeSwimlanesFromPhases();
    // Makes one `rows` tall. With another directly beneath, everything below moves with its
    // edge, which stops at the last row in use; otherwise only the edge moves, as far as the
    // next one.
    bool resizeSwimlane(const QUuid &id, int rows);
    // Puts one, with everything on its rows, at `place` among them. Rows in none stay where
    // they are between them.
    bool moveSwimlane(const QUuid &id, int place);
    // Takes one away, leaving what was in it where it is.
    bool removeSwimlane(const QUuid &id);

    // Filtering, as the Mac's (Filter.cpp).
    // Whether a filter is hiding what doesn't match it.
    bool isFiltered() const { return filter && !filter->isEmpty(); }
    // The items satisfying every choice `f` makes.
    QSet<QUuid> matching(const ChartFilter &f) const;
    // What a chart filtered by `f` shows: what matches or is kept in view, the summaries round
    // it, and the notes glued to it, with the chart's time bars. Boxes go by the rows left, so
    // they're Folding's.
    QSet<QUuid> shownBy(const ChartFilter &f) const;
    // Keeps in view what was in view in `previous` and an edit has stopped matching, and
    // whatever the edit added, as long as the filter still makes the same choices.
    void keepInView(const ChartModel &previous);
    // Forgets anything the filter names that's no longer on the chart, and the filter with it
    // once it asks for nothing.
    void settleFilter();
    // Brings `ids` into view: into the filtered view, or out of any collapsed summary.
    void reveal(const QSet<QUuid> &ids);

    // Themes, as the Mac's (Themes.cpp).
    // Rewrites every themed item's stored colour from the theme, or its colour rule where it
    // has one; the last step of Scheduler::normalize (ColorRules.cpp).
    // `today` decides the status colour rule; the current date unless given.
    void resolveThemeColors(const QDate &today = QDate::currentDate());
    // Switches rule (or off, with none); with `restyleCustom`, items give up their own colours.
    void setColorRule(const std::optional<ColorRule> &rule, bool restyleCustom = false);
    // Whether anything has a colour of its own a theme change would leave alone.
    bool hasCustomColors() const;
    // Switches theme; with `restyleCustom`, items give up their own colours for their kind's.
    void applyTheme(const ChartTheme &theme, bool restyleCustom = false);
    // Sets one item's fill: a palette slot, the kind's default, or (Custom) `custom`.
    void setColor(const QUuid &id, const ThemeColor &ref, const QColor &custom = {});

    bool operator==(const ChartModel &) const = default;
};
