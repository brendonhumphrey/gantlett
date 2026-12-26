#pragma once

#include "External.h"
#include "Markers.h"
#include "PageSettings.h"
#include "Recurrence.h"
#include "Themes.h"
#include "Types.h"

#include <QColor>
#include <QDate>
#include <QFont>
#include <QJsonObject>
#include <QPointF>
#include <QString>
#include <QUuid>
#include <QVector>
#include <optional>

// Per-object type styling. Every field is "unset" by default so an object nobody
// has restyled renders exactly as its kind always has (see GanttItem::default*).
// Bold is not a flag: it is the typeface's weight, so the two can never disagree.
struct TextStyle {
    std::optional<QString> fontFamily;
    std::optional<QString> typeface;
    std::optional<double> pointSize;
    bool italic = false;
    bool underline = false;
    bool strikethrough = false;
    std::optional<QColor> textColor;
    std::optional<HAlign> hAlign;
    std::optional<VAlign> vAlign;
    std::optional<double> lineSpacing;

    bool operator==(const TextStyle &) const = default;
};

// A box's gradient: its fill blends linearly from the item's colour to `color` (a fixed
// colour of its own, RGBA, never themed) along `angle` degrees, 0 left to right and 90 top to
// bottom (y down). The Mac's BoxGradient.
struct BoxGradient {
    QColor color;
    double angle = 90;

    bool operator==(const BoxGradient &) const = default;
};

// The colours a label inside a task's bar takes over the bar's done and remaining parts
// (GanttItem::barLabelInk; the Mac's BarLabelInk).
struct BarLabelInk {
    QColor done;
    QColor remaining;
    double doneShare = 1; // how much of the bar's width, 0 to 1, is the done part

    // The colour at the bar's start, and all along it unless it's split.
    QColor start() const { return doneShare > 0 ? done : remaining; }
    // Whether the label changes colour partway along the bar.
    bool isSplit() const { return doneShare > 0 && doneShare < 1 && done != remaining; }
};

struct GanttItem {
    QUuid id;
    ItemKind kind = ItemKind::Task;
    QString name;
    QString notes;

    QDate start;
    int duration = 0;          // days; start + duration is the (exclusive) finish
    int row = 0;

    QColor color;
    // Where `color` comes from: the chart theme's colour for this kind (what a new item
    // gets), one of its palette slots, or a colour chosen outright. `color` always holds the
    // resolved value, kept so by ChartModel::resolveThemeColors.
    ThemeColor themeColor;
    // A top-level summary's phase colour, as a palette slot, for the phase colour rule. Kept
    // when the rule is off, so the phase has the same colour next time.
    std::optional<int> phaseSlot;
    double opacity = 1.0;      // 0..1
    double percentComplete = 0; // 0..1; derived for summaries
    QUuid parent;              // owning summary, if any

    double sizeScale = 1.0;    // row-locked kinds: vertical size multiplier
    double heightRows = 1.0;   // text / callout / text box: free height in rows; box: whole rows
    double rotation = 0.0;     // degrees, text and arrow only
    double lineWeight = 2.0;   // an arrow's stroke width, or a box's outline, in points
    // A box's gradient, when it has one. Boxes only.
    std::optional<BoxGradient> gradient;
    // Whether a box is filled, or only outlined. An unfilled box draws no fill or gradient
    // and is hit only near its outline, so what it frames stays clickable. Boxes only.
    bool isFilled = true;
    // The thinnest outline a box can have: none while it's filled, half a point once it
    // isn't, so it never disappears. The Mac's minimumBoxOutline.
    double minimumBoxOutline() const { return isFilled ? 0.0 : 0.5; }
    // Turns a box's fill on or off; turned off with no outline, it gets a 1-point one.
    void setFilled(bool filled)
    {
        isFilled = filled;
        if (!filled && lineWeight < minimumBoxOutline())
            lineWeight = 1;
    }

    // A callout's tail tip, as an offset in points from its fixed base kCalloutTailBaseInset
    // in from the body's bottom-left corner; (0, 8) points straight down. The macOS app's
    // calloutTailTip.
    QPointF tailTip{0, 8};
    // A text, callout, text box, or arrow glued to a task, milestone, or summary: the item it
    // follows, and its offset from that item's frame in points, so it stays put relative to
    // the item at every zoom. Null when free-floating. (The Mac's anchorItemID and
    // anchorOffsetPoints; see Anchors.)
    QUuid anchorItem;
    QPointF anchorOffset;
    // A callout's, text box's, or arrow's width in points. Unlike a task's width it isn't
    // measured in days, so it doesn't change as the chart zooms horizontally (the macOS
    // app's widthPoints). Unused by every other kind.
    double widthPoints = 0;

    TextStyle text;

    // The resources allocated to a task, in badge order. Tasks only.
    QVector<QUuid> resourceIDs;
    // The markers this item carries, one value per marker (tasks, milestones, summaries).
    QVector<MarkerValue> markers;
    // Hours of work, when the task is effort-driven: its duration is then derived from
    // these and its resources (ChartModel::effortDrivenDuration) rather than set directly.
    std::optional<double> allocatedHours;
    bool isEffortDriven() const { return kind == ItemKind::Task && allocatedHours.has_value(); }
    // A task with resources and no hours counts its duration in working days: this many
    // days its resources work, its calendar span (duration) derived from them by
    // ChartModel::derivedDuration. Unset for every other task (v0.66).
    std::optional<int> workDays;

    // The planned span when a baseline was last set: calendar dates rather than offsets, so
    // moving the project reads as slip. The finish is exclusive, like finish(). Only tasks,
    // milestones, and summaries carry one.
    std::optional<QDate> baselineStart;
    std::optional<QDate> baselineFinish;
    // The last day it may finish on, when it has a deadline (see Deadlines). It never moves
    // anything. Only tasks, milestones, and summaries use one.
    std::optional<QDate> deadline;
    // How a task or milestone repeats, or nothing when it doesn't (see Recurrence). The item
    // itself is the first occurrence.
    std::optional<Recurrence> recurrence;
    // Whether it repeats, being a kind that can.
    bool isRepeating() const { return recurrence.has_value() && Recurrences::canRepeat(kind); }
    // Whether it appears on the timeline band (tasks, milestones, and summaries).
    bool showsOnTimeline = false;
    // Keynote's Lock: selectable, but not moved, resized, rotated, nudged, or deleted by
    // hand. The schedule and the assistant still move it. Any kind.
    bool isLocked = false;
    // A summary's: what it holds is folded away (Folding).
    bool isCollapsed = false;
    // Where its label goes (tasks, milestones, and summaries), or nothing for Automatic: the
    // chart's default (PageSettings::labelPosition). See render/LabelPlacement.
    std::optional<LabelPosition> labelPosition;
    bool hasBaseline() const { return baselineStart.has_value() && baselineFinish.has_value(); }

    // What it stands for somewhere else (a GitLab issue, an imported row), if anything.
    std::optional<ExternalRef> external;

    // The JSON this item was read from, in the macOS app's schema, or empty for an item
    // made here. Saving starts from it, so fields this build doesn't model (resources,
    // baselines, anchoring…) survive, and a field it models but didn't change keeps its
    // exact original value (see FileFormat).
    QJsonObject source;

    QDate finish() const { return start.addDays(duration); }

    static constexpr double kCalloutTailBaseInset = 16;

    static GanttItem make(ItemKind kind, const QDate &start, int row);
    // What heightRows multiplies for the kinds whose height is free (text, callout, text
    // box): a fraction of a row, as on the Mac (its ChartMetrics.baseHeight). 1 otherwise.
    static double baseHeightFactor(ItemKind kind);
    static QColor defaultColor(ItemKind kind);
    // The second colour a box's gradient starts with when it's turned on: the fill mixed 60%
    // toward white, or 25% toward black when the fill is already pale (luminance over 0.6).
    // Opaque. The Mac's BoxGradient.seeded(from:).
    static QColor seededGradientColor(const QColor &fill);
    static int defaultDuration(ItemKind kind);

    double defaultFontSize() const;
    QFont::Weight defaultFontWeight() const;
    // The label colour when none was chosen. A label inside a fill (task, callout, text box)
    // takes white or near-black, whichever reads on it; a text object is its own colour; a
    // label beside its shape takes the theme's secondary text colour, or the port's own
    // defaults where the theme leaves it unset. The same rule as the Mac's. For a task, this
    // is the colour its label starts in; one part done may change along the bar (barLabelInk).
    QColor defaultTextColor(const ChartTheme &theme) const;
    // The colours of a label inside a task's bar, against what is drawn beneath it: a theme
    // that lightens the part still to do gives the bar two shades, and the label changes
    // colour where they meet.
    BarLabelInk barLabelInk(const ChartTheme &theme) const;

    HAlign effectiveHAlign() const;
    VAlign effectiveVAlign() const;

    bool operator==(const GanttItem &) const = default;
};

struct Dependency {
    QUuid id;
    QUuid from; // predecessor
    QUuid to;   // successor
    DependencyType type = DependencyType::FinishToStart;
    // The JSON this link was read from; see GanttItem::source.
    QJsonObject source = {};

    // A lag as MS Project writes it after a relationship's type: "+3d", or nothing when
    // there's none. A lag isn't stored: it's the gap the chart shows (ChartModel::lagDays).
    static QString lagSuffix(int lagDays);

    bool operator==(const Dependency &) const = default;
};
