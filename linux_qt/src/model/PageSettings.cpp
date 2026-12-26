#include "PageSettings.h"

#include <QDateTime>
#include <QTimeZone>

namespace {

// A Mac date is an instant (midnight local time where it was saved, as UTC), read back in
// local time, as FileFormat reads the chart's other dates.
QDate readDate(const QJsonValue &v)
{
    const QString s = v.toString();
    const QDateTime dt = QDateTime::fromString(s, Qt::ISODate);
    if (dt.isValid())
        return dt.toLocalTime().date();
    return QDate::fromString(s, Qt::ISODate);
}

QString dateString(const QDate &d)
{
    return QDateTime(d, QTime(0, 0), QTimeZone::LocalTime).toUTC().toString(Qt::ISODate);
}

} // namespace

namespace LabelPositions {

QString key(LabelPosition p)
{
    switch (p) {
    case LabelPosition::Automatic: return QStringLiteral("automatic");
    case LabelPosition::Inside: return QStringLiteral("inside");
    case LabelPosition::Beside: return QStringLiteral("beside");
    case LabelPosition::Before: return QStringLiteral("before");
    case LabelPosition::Hidden: return QStringLiteral("hidden");
    }
    return QStringLiteral("automatic");
}

std::optional<LabelPosition> fromKey(const QString &k)
{
    for (LabelPosition p : kAll)
        if (key(p) == k)
            return p;
    return std::nullopt;
}

QString displayName(LabelPosition p)
{
    switch (p) {
    case LabelPosition::Automatic: return QStringLiteral("Automatic");
    case LabelPosition::Inside: return QStringLiteral("Inside");
    case LabelPosition::Beside: return QStringLiteral("Beside");
    case LabelPosition::Before: return QStringLiteral("Before");
    case LabelPosition::Hidden: return QStringLiteral("Hidden");
    }
    return {};
}

} // namespace LabelPositions

namespace SlideFrames {

QString key(SlideFrame f)
{
    switch (f) {
    case SlideFrame::None: return QStringLiteral("none");
    case SlideFrame::Widescreen: return QStringLiteral("widescreen");
    case SlideFrame::Standard: return QStringLiteral("standard");
    }
    return QStringLiteral("none");
}

SlideFrame fromKey(const QString &k)
{
    if (k == QLatin1String("widescreen"))
        return SlideFrame::Widescreen;
    if (k == QLatin1String("standard"))
        return SlideFrame::Standard;
    return SlideFrame::None;
}

QString displayName(SlideFrame f)
{
    switch (f) {
    case SlideFrame::None: return QStringLiteral("None");
    case SlideFrame::Widescreen: return QStringLiteral("Widescreen 16:9");
    case SlideFrame::Standard: return QStringLiteral("Standard 4:3");
    }
    return {};
}

std::optional<double> aspectRatio(SlideFrame f)
{
    switch (f) {
    case SlideFrame::None: return std::nullopt;
    case SlideFrame::Widescreen: return 16.0 / 9.0;
    case SlideFrame::Standard: return 4.0 / 3.0;
    }
    return std::nullopt;
}

QSizeF slideSize(SlideFrame f)
{
    switch (f) {
    case SlideFrame::None: return {};
    case SlideFrame::Widescreen: return {960, 540};
    case SlideFrame::Standard: return {720, 540};
    }
    return {};
}

} // namespace SlideFrames

namespace WeekLabelsKeys {

QString key(WeekLabels w)
{
    return w == WeekLabels::Number ? QStringLiteral("number") : QStringLiteral("date");
}

std::optional<WeekLabels> fromKey(const QString &k)
{
    if (k == QLatin1String("date"))
        return WeekLabels::Date;
    if (k == QLatin1String("number"))
        return WeekLabels::Number;
    return std::nullopt;
}

QString displayName(WeekLabels w)
{
    return w == WeekLabels::Number ? QStringLiteral("Week Numbers") : QStringLiteral("Dates");
}

} // namespace WeekLabelsKeys

namespace TitleDates {

QString key(TitleDate d)
{
    switch (d) {
    case TitleDate::None: return QStringLiteral("none");
    case TitleDate::Today: return QStringLiteral("today");
    case TitleDate::Fixed: return QStringLiteral("fixed");
    }
    return QStringLiteral("none");
}

TitleDate fromKey(const QString &k)
{
    if (k == QLatin1String("today"))
        return TitleDate::Today;
    if (k == QLatin1String("fixed"))
        return TitleDate::Fixed;
    return TitleDate::None;
}

QString displayName(TitleDate d)
{
    switch (d) {
    case TitleDate::None: return QStringLiteral("None");
    case TitleDate::Today: return QStringLiteral("Today");
    case TitleDate::Fixed: return QStringLiteral("Fixed Date");
    }
    return {};
}

} // namespace TitleDates

PageSettings PageSettings::fromJson(const QJsonObject &o)
{
    PageSettings p;
    p.showsTitleBlock = o[QStringLiteral("showsTitleBlock")].toBool(false);
    if (o[QStringLiteral("title")].isString())
        p.title = o[QStringLiteral("title")].toString();
    p.subtitle = o[QStringLiteral("subtitle")].toString();
    // A value this build doesn't know falls back rather than refusing the chart.
    p.date = TitleDates::fromKey(o[QStringLiteral("date")].toString());
    if (const QDate d = readDate(o[QStringLiteral("fixedDate")]); d.isValid())
        p.fixedDate = d;
    p.slideFrame = SlideFrames::fromKey(o[QStringLiteral("slideFrame")].toString());
    p.labelPosition = LabelPositions::fromKey(o[QStringLiteral("labelPosition")].toString()).value_or(LabelPosition::Automatic);
    p.labelShowsDates = o[QStringLiteral("labelShowsDates")].toBool(false);
    p.labelShowsDuration = o[QStringLiteral("labelShowsDuration")].toBool(false);
    p.labelShowsProgress = o[QStringLiteral("labelShowsProgress")].toBool(false);
    p.showsLabelColumn = o[QStringLiteral("showsLabelColumn")].toBool(false);
    if (const QJsonValue w = o[QStringLiteral("labelColumnWidth")]; w.isDouble() && w.toDouble() > 0)
        p.labelColumnWidth = clampLabelColumnWidth(w.toDouble());
    p.hidesWeekends = o[QStringLiteral("hidesWeekends")].toBool(false);
    p.weekLabels = WeekLabelsKeys::fromKey(o[QStringLiteral("weekLabels")].toString()).value_or(WeekLabels::Date);
    const int fy = o[QStringLiteral("fiscalYearStartMonth")].toInt(1);
    p.fiscalYearStartMonth = fy >= 1 && fy <= 12 ? fy : 1;
    p.source = o;
    return p;
}

QJsonObject PageSettings::toJson() const
{
    QJsonObject o = source;
    o[QStringLiteral("showsTitleBlock")] = showsTitleBlock;
    if (title)
        o[QStringLiteral("title")] = *title;
    else
        o.remove(QStringLiteral("title"));
    o[QStringLiteral("subtitle")] = subtitle;
    o[QStringLiteral("date")] = TitleDates::key(date);
    // An unchanged date keeps the exact instant the file had.
    if (!fixedDate)
        o.remove(QStringLiteral("fixedDate"));
    else if (readDate(source[QStringLiteral("fixedDate")]) != *fixedDate)
        o[QStringLiteral("fixedDate")] = dateString(*fixedDate);
    o[QStringLiteral("slideFrame")] = SlideFrames::key(slideFrame);
    o[QStringLiteral("labelPosition")] = LabelPositions::key(labelPosition);
    o[QStringLiteral("labelShowsDates")] = labelShowsDates;
    o[QStringLiteral("labelShowsDuration")] = labelShowsDuration;
    o[QStringLiteral("labelShowsProgress")] = labelShowsProgress;
    // Written only when on (or already in the file), so a chart that never used it saves as before.
    if (showsLabelColumn || source.contains(QStringLiteral("showsLabelColumn")))
        o[QStringLiteral("showsLabelColumn")] = showsLabelColumn;
    // Absent while automatic.
    if (labelColumnWidth)
        o[QStringLiteral("labelColumnWidth")] = *labelColumnWidth;
    else
        o.remove(QStringLiteral("labelColumnWidth"));
    // Likewise the time scale's keys, which older builds ignore.
    if (hidesWeekends || source.contains(QStringLiteral("hidesWeekends")))
        o[QStringLiteral("hidesWeekends")] = hidesWeekends;
    if (weekLabels != WeekLabels::Date || source.contains(QStringLiteral("weekLabels")))
        o[QStringLiteral("weekLabels")] = WeekLabelsKeys::key(weekLabels);
    if (fiscalYearStartMonth != 1 || source.contains(QStringLiteral("fiscalYearStartMonth")))
        o[QStringLiteral("fiscalYearStartMonth")] = fiscalYearStartMonth;
    return o;
}

bool PageSettings::isDefault() const
{
    return !showsTitleBlock && !title && subtitle.isEmpty() && date == TitleDate::None && !fixedDate
        && slideFrame == SlideFrame::None && labelPosition == LabelPosition::Automatic && !labelShowsDates
        && !labelShowsDuration && !labelShowsProgress && !showsLabelColumn && !labelColumnWidth && !hidesWeekends
        && weekLabels == WeekLabels::Date && fiscalYearStartMonth == 1;
}
