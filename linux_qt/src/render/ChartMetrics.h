#pragma once

#include "model/Folding.h"
#include "model/ChartModel.h"
#include "model/TimeScale.h"

#include <QHash>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <cmath>

// Header/grid time resolution, coarsening as the user zooms out.
enum class Resolution { Day, Week, Month, Quarter, Year };

// Maps between dates/rows and page coordinates for one model at its current zoom.
// Page coordinates: (0,0) is the page's top-left; the header occupies the top band.
struct ChartMetrics {
    // Day width and row height at 100% match the macOS app's (ChartMetrics.referenceDayWidth
    // and its 44pt row), so a saved zoom means the same on both and the file's point-based
    // fields (a text box's widthPoints, a callout's tail) convert at the same scale. The
    // header is taller than the Mac's 32 because it also carries a row of weekday letters.
    static constexpr double kHeaderHeight = 44;
    static constexpr double kBaseDayWidth = 36;
    static constexpr double kBaseRowHeight = 44;
    static constexpr double kMinRowHeight = 20; // rows stay legible at extreme zoom-out
    // The page runs from the project start (or anything earlier) to at least kMinDays, and
    // kTrailingDays past the last thing on it, and has at least kSpareRows below the lowest
    // item: the macOS app's rule, so the page is the same shape on both.
    static constexpr int kMinDays = 60;
    static constexpr int kTrailingDays = 15;
    static constexpr int kSpareRows = 3;
    static constexpr double kTextObjectWidth = 150;
    // The utilisation band below the rows: a fixed height, since it holds a plot rather
    // than a lane of objects (the Mac's resourceGraphBandHeight).
    static constexpr double kResourceGraphHeight = 136;

    static constexpr double kMinZoom = 0.01;
    static constexpr double kMaxZoom = 8.0;
    static constexpr double kMinRowScale = 0.5;
    static constexpr double kMaxRowScale = 4.0;

    QDate origin;
    int dayCount = 0;
    double dayWidth = kBaseDayWidth;
    double rowHeight = kBaseRowHeight;
    int rowCount = 0;
    double resourceGraphHeight = 0; // kResourceGraphHeight while the chart shows its graph
    // The timeline band's height at the top of the page, above the header, while it shows.
    // It grows by a lane only when two flagged items would otherwise collide.
    double timelineHeight = 0;
    // The title block's height at the very top of the page, above the timeline, while it
    // shows (TitleBlock).
    double titleBlockHeight = 0;
    double barHeight = 1; // a task bar's height as a share of its usual one (ChartTheme::barHeight)
    // Saturdays and Sundays folded out of the axis (PageSettings::hidesWeekends): their
    // columns take no width, and every date-to-x mapping below skips them (see TimeScale).
    bool hidesWeekends = false;
    // Where each anchored annotation's frame sits: its anchor's frame plus its offset, in
    // points, so it stays with its item at every zoom (see Anchors).
    QHash<QUuid, QPointF> anchoredOrigins;
    // Where each time bar's label goes, clear of the others (LabelPlacement::timeBarLabels).
    QHash<QUuid, QRectF> timeBarLabels;
    // The marker legend at the foot of the page, while markers show and any is in use.
    double markerLegendHeight = 0;
    // The swimlanes' headings at the page's left edge (SwimlaneLayout), or 0 without any.
    double swimlaneWidth = 0;
    // The headings' width and the label column's beside them, plus LabelColumn::kGap, which the
    // chart's days begin after (both are bands of the page, like the timeline and utilisation
    // bands), or 0 without either.
    double leadingWidth = 0;
    // The rows folded away under collapsed summaries, which every row-to-y mapping below skips.
    Folding folding;

    static ChartMetrics forModel(const ChartModel &m);

    double width() const { return xForDate(origin.addDays(dayCount)); }
    // Top to bottom: the title block, the timeline band, the header, then the rows.
    double timelineTop() const { return titleBlockHeight; }
    double headerTop() const { return titleBlockHeight + timelineHeight; }
    double gridTop() const { return headerTop() + kHeaderHeight; }
    // Where the rows end and the utilisation band, if any, begins.
    double chartBottom() const { return gridTop() + (rowCount - folding.rows.size()) * rowHeight; }
    // Where the marker legend begins: the foot of the page, below the utilisation band.
    double markerLegendTop() const { return chartBottom() + resourceGraphHeight; }
    double height() const { return markerLegendTop() + markerLegendHeight; }
    QSizeF size() const { return {width(), height()}; }

    // The axis, in columns: a day each, or a weekday each with weekends hidden, counted from
    // the Julian epoch (TimeScale::column), so a gesture measured in columns survives the page
    // growing to the left.
    double originColumn() const { return TimeScale::column(double(origin.toJulianDay()), hidesWeekends); }
    double columnAt(double x) const { return originColumn() + (x - leadingWidth) / dayWidth; }
    double xForColumn(double column) const { return leadingWidth + (column - originColumn()) * dayWidth; }

    double xForDate(const QDate &d) const { return xForAbsoluteDay(double(d.toJulianDay())); }
    // Fractional days since the Julian epoch at page x. A column boundary is the start of the
    // day on its right, or with `endBias` the midnight after the day on its left.
    double absoluteDayAt(double x, bool endBias = false) const
    {
        return TimeScale::dayAtColumn(columnAt(x), hidesWeekends, endBias);
    }
    double xForAbsoluteDay(double jd) const { return xForColumn(TimeScale::column(jd, hidesWeekends)); }
    // The day whose column holds x (never a hidden weekend day).
    QDate dateAt(double x) const;
    // The day starting at the column boundary nearest x (never a hidden weekend day).
    QDate dateAtBoundary(double x) const
    {
        return QDate::fromJulianDay(std::llround(absoluteDayAt(xForColumn(std::round(columnAt(x))))));
    }
    // The date `columns` columns along from `d` (see TimeScale::shifted).
    QDate shifted(const QDate &d, int columns) const { return TimeScale::shifted(d, columns, hidesWeekends); }
    // Whether `d`'s column has any width.
    bool isVisible(const QDate &d) const { return !hidesWeekends || !TimeScale::isWeekend(d.toJulianDay()); }

    double yForRow(double row) const { return gridTop() + folding.laneOfRow(row) * rowHeight; }
    double rowAt(double y) const { return folding.rowOfLane(laneAt(y)); }
    // Down the page in rows as seen, folded ones not counted, so equal distances are equal.
    double laneAt(double y) const { return (y - gridTop()) / rowHeight; }


    Resolution resolution() const;
};
