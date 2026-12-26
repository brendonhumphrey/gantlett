#pragma once

#include <QDate>
#include <QJsonObject>
#include <QSizeF>
#include <QString>
#include <algorithm>
#include <optional>

// Which date the title block shows at its trailing end (the Mac's TitleDate).
enum class TitleDate { None, Today, Fixed };

// The shape a chart's picture is given for a slide (the Mac's SlideFrame).
enum class SlideFrame { None, Widescreen, Standard };

// Where a schedule item's label goes (the Mac's LabelPosition; see "Label placement" in docs/spec/presentation-output.md). On an item, Automatic means "as the chart's default says"; as the chart's
// default, it means inside a task's bar when the label fits there at full size and beside it
// when it doesn't, and above a milestone or summary.
enum class LabelPosition { Automatic, Inside, Beside, Before, Hidden };

namespace LabelPositions {
QString key(LabelPosition p);                          // "automatic", "inside", …, as saved
std::optional<LabelPosition> fromKey(const QString &key); // nothing for a value this build doesn't know
QString displayName(LabelPosition p);                  // "Automatic", "Inside", …
inline constexpr LabelPosition kAll[] = {LabelPosition::Automatic, LabelPosition::Inside, LabelPosition::Beside,
                                         LabelPosition::Before, LabelPosition::Hidden};
} // namespace LabelPositions

namespace SlideFrames {
QString key(SlideFrame f);         // "none", "widescreen", "standard", as saved
SlideFrame fromKey(const QString &key); // an unknown value falls back to None
QString displayName(SlideFrame f); // "Widescreen 16:9"
// Width over height, or nothing for no frame.
std::optional<double> aspectRatio(SlideFrame f);
// The PDF page a framed picture is scaled onto: PowerPoint's and Keynote's own slide sizes,
// in points. Invalid for no frame.
QSizeF slideSize(SlideFrame f);
inline constexpr SlideFrame kAll[] = {SlideFrame::None, SlideFrame::Widescreen, SlideFrame::Standard};
} // namespace SlideFrames

// How the header names a week: by its Monday's date, or by its ISO 8601 week number ("W38").
enum class WeekLabels { Date, Number };

namespace WeekLabelsKeys {
QString key(WeekLabels w);             // "date", "number", as saved
std::optional<WeekLabels> fromKey(const QString &key); // nothing for a value this build doesn't know
QString displayName(WeekLabels w);     // "Dates", "Week Numbers"
inline constexpr WeekLabels kAll[] = {WeekLabels::Date, WeekLabels::Number};
} // namespace WeekLabelsKeys

namespace TitleDates {
QString key(TitleDate d);
TitleDate fromKey(const QString &key);
QString displayName(TitleDate d); // "None", "Today", "Fixed Date"
inline constexpr TitleDate kAll[] = {TitleDate::None, TitleDate::Today, TitleDate::Fixed};
} // namespace TitleDates

// What the page carries for presentation: the title block across its top, the slide frame
// its picture is shaped to, and how labels are placed (see docs/spec/presentation-output.md). Saved
// with the chart under one "page" key, in the Mac's PageSettings schema; every field is
// optional with a default, and keys this build doesn't model are kept (`source`).
struct PageSettings {
    bool showsTitleBlock = false;
    // The title as typed, or nothing to follow the tab's name.
    std::optional<QString> title;
    // Left out of the block when empty.
    QString subtitle;
    TitleDate date = TitleDate::None;
    // The date shown when `date` is Fixed.
    std::optional<QDate> fixedDate;
    SlideFrame slideFrame = SlideFrame::None;
    // Where the labels of items left on Automatic go.
    LabelPosition labelPosition = LabelPosition::Automatic;
    // Details added after each schedule item's label ("Design · 21 Sep – 4 Oct · 14d · 60%").
    bool labelShowsDates = false;
    bool labelShowsDuration = false;
    bool labelShowsProgress = false;
    // A table of names down the left of the page, instead of labels on the bars
    // (see render/LabelColumn).
    bool showsLabelColumn = false;
    // The label column's Name width set by hand, in points, or nothing to fit the longest
    // name. Always within kMinLabelColumnWidth...kMaxLabelColumnWidth.
    std::optional<double> labelColumnWidth;
    static constexpr double kMinLabelColumnWidth = 80;
    static constexpr double kMaxLabelColumnWidth = 480;
    static double clampLabelColumnWidth(double w) { return std::clamp(w, kMinLabelColumnWidth, kMaxLabelColumnWidth); }
    // The time scale (see docs/spec/time-scale.md): Saturdays and Sundays folded
    // out of the axis, how weeks are named, and the month the fiscal year starts in (1-12),
    // which the header's quarters and years count from.
    bool hidesWeekends = false;
    WeekLabels weekLabels = WeekLabels::Date;
    int fiscalYearStartMonth = 1;

    // The "page" object as read, for the fields this build doesn't model.
    QJsonObject source;

    static PageSettings fromJson(const QJsonObject &o);
    QJsonObject toJson() const;
    // Whether every modelled setting is its default, so a chart can be saved without the key.
    bool isDefault() const;

    bool operator==(const PageSettings &) const = default;
};
