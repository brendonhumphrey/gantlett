#include "FileFormat.h"

#include "Baseline.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTimeZone>
#include <algorithm>
#include <cmath>

namespace FileFormat {

namespace {

QString uuidString(const QUuid &id) { return id.toString(QUuid::WithoutBraces); }
// The Mac writes UUIDs in upper case; matching it keeps a round trip's diff to what changed.
QString macUuid(const QUuid &id) { return uuidString(id).toUpper(); }

QString hAlignKey(HAlign a)
{
    switch (a) {
    case HAlign::Left: return QStringLiteral("left");
    case HAlign::Center: return QStringLiteral("center");
    case HAlign::Right: return QStringLiteral("right");
    }
    return {};
}

std::optional<HAlign> hAlignFromKey(const QString &k)
{
    if (k == QLatin1String("left")) return HAlign::Left;
    if (k == QLatin1String("center")) return HAlign::Center;
    if (k == QLatin1String("right")) return HAlign::Right;
    return std::nullopt;
}

QString vAlignKey(VAlign a)
{
    switch (a) {
    case VAlign::Top: return QStringLiteral("top");
    case VAlign::Middle: return QStringLiteral("middle");
    case VAlign::Bottom: return QStringLiteral("bottom");
    }
    return {};
}

std::optional<VAlign> vAlignFromKey(const QString &k)
{
    if (k == QLatin1String("top")) return VAlign::Top;
    if (k == QLatin1String("middle")) return VAlign::Middle;
    if (k == QLatin1String("bottom")) return VAlign::Bottom;
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------
// The Mac's schema

// Reads the days in a file as the days they were where it was saved (the Mac's SavedDays).
//
// A file holds a day as a moment: its midnight, in the time zone of whoever saved it. Somewhere
// else that's partway through a day, often the day before. The chart's start says which day was
// meant, since only one is a midnight anywhere people live, and how far off the clocks were;
// the chart's other days are read by the same clocks. See "Days in another time zone" in
// docs/spec/persistence.md.
class SavedDays
{
public:
    explicit SavedDays(const QDateTime &chartStart)
    {
        if (isMidnightHere(chartStart))
            return;
        // Midnight is 10:00 UTC or earlier the same day from Hawaii east to London, and 10:15
        // UTC or later the day before from there to the Chatham Islands' summer.
        const qint64 start = chartStart.toSecsSinceEpoch();
        m_offset = floorDay(start + 13 * 3600 + 45 * 60) * kDay - start;
    }

    // A saved moment, as the same day and time of day here.
    QDateTime here(const QDateTime &saved) const
    {
        if (!m_offset && isMidnightHere(saved))
            return saved;
        const qint64 clock = saved.toSecsSinceEpoch() + m_offset.value_or(saved.toLocalTime().offsetFromUtc());
        const qint64 nearest = floorDay(clock + kDay / 2);
        const bool isMidnight = std::abs(clock - nearest * kDay) <= kClockChange;
        if (!isMidnight && !m_offset)
            return saved;
        const qint64 day = isMidnight ? nearest : floorDay(clock);
        return QDate(1970, 1, 1).addDays(day).startOfDay().addSecs(isMidnight ? 0 : clock - day * kDay);
    }

private:
    static constexpr qint64 kDay = 86400;
    // Clocks that agree at the chart's start can be two hours apart half a year on (New York's
    // and Santiago's), and nobody plans to the hour, so a moment this close to a midnight is it.
    static constexpr qint64 kClockChange = 7500;

    static qint64 floorDay(qint64 seconds) { return seconds >= 0 ? seconds / kDay : -((kDay - 1 - seconds) / kDay); }
    static bool isMidnightHere(const QDateTime &t) { return t.toLocalTime().date().startOfDay() == t; }

    // How far ahead of UTC the clocks were; none when the chart was saved by the clocks here.
    std::optional<qint64> m_offset;
};

// A chart's JSON with every day it holds as a moment read where it was saved, before anything
// else reads it. Deadlines, holidays, and leave are plain days, and baselineSetAt and a
// baseline's setAt really are moments. A chart saved here is left exactly as it is.
QJsonObject daysWhereSaved(QJsonObject chart)
{
    const auto moment = [](const QJsonValue &v) {
        const QString s = v.toString();
        return s.contains(QLatin1Char('T')) ? QDateTime::fromString(s, Qt::ISODate) : QDateTime();
    };
    const QDateTime start = moment(chart.value(QStringLiteral("projectStart")));
    if (!start.isValid())
        return chart;
    const SavedDays days(start);
    const auto read = [&](QJsonObject &o, std::initializer_list<QLatin1String> keys) {
        bool changed = false;
        for (const QLatin1String key : keys) {
            const QDateTime saved = moment(o.value(key));
            if (!saved.isValid())
                continue;
            if (const QDateTime here = days.here(saved); here != saved) {
                o[key] = here.toUTC().toString(Qt::ISODate);
                changed = true;
            }
        }
        return changed;
    };
    const auto readEach = [](QJsonObject &o, QLatin1String key, const auto &readOne) {
        QJsonArray list = o.value(key).toArray();
        bool changed = false;
        for (qsizetype i = 0; i < list.size(); ++i) {
            QJsonObject one = list.at(i).toObject();
            if (readOne(one)) {
                list[i] = one;
                changed = true;
            }
        }
        if (changed)
            o[key] = list;
        return changed;
    };
    read(chart, {QLatin1String("projectStart"), QLatin1String("projectEnd")});
    if (QJsonObject page = chart.value(QStringLiteral("page")).toObject(); read(page, {QLatin1String("fixedDate")}))
        chart[QStringLiteral("page")] = page;
    readEach(chart, QLatin1String("items"),
             [&](QJsonObject &item) { return read(item, {QLatin1String("baselineStart"), QLatin1String("baselineFinish")}); });
    readEach(chart, QLatin1String("baselines"), [&](QJsonObject &baseline) {
        return readEach(baseline, QLatin1String("items"),
                        [&](QJsonObject &span) { return read(span, {QLatin1String("start"), QLatin1String("finish")}); });
    });
    return chart;
}

// A Mac date is an instant: midnight local time, as UTC (see SavedDays for one saved elsewhere).
QDate macDate(const QJsonValue &v)
{
    const QString s = v.toString();
    const QDateTime dt = QDateTime::fromString(s, Qt::ISODate);
    if (dt.isValid())
        return dt.toLocalTime().date();
    return QDate::fromString(s, Qt::ISODate);
}

QString macDateString(const QDate &d)
{
    return QDateTime(d, QTime(0, 0), QTimeZone::LocalTime).toUTC().toString(Qt::ISODate);
}

struct MacColor {
    QColor color;
    double opacity = 1;
};

std::optional<MacColor> macColor(const QJsonValue &v)
{
    if (!v.isObject())
        return std::nullopt;
    const QJsonObject o = v.toObject();
    auto c = [&](const char *k) { return std::clamp(o[QLatin1String(k)].toDouble(0), 0.0, 1.0); };
    return MacColor{QColor::fromRgbF(c("red"), c("green"), c("blue")), o[QStringLiteral("opacity")].toDouble(1)};
}

QJsonObject macColorJson(const QColor &color, double opacity)
{
    return QJsonObject{{QStringLiteral("red"), color.redF()},
                       {QStringLiteral("green"), color.greenF()},
                       {QStringLiteral("blue"), color.blueF()},
                       {QStringLiteral("opacity"), opacity}};
}

// The Mac names six typefaces; the port keeps the font's own style name.
QString typefaceForMacWeight(const QString &w)
{
    if (w == QLatin1String("light")) return QStringLiteral("Light");
    if (w == QLatin1String("medium")) return QStringLiteral("Medium");
    if (w == QLatin1String("semibold")) return QStringLiteral("SemiBold");
    if (w == QLatin1String("bold")) return QStringLiteral("Bold");
    if (w == QLatin1String("heavy")) return QStringLiteral("Heavy");
    return QStringLiteral("Regular");
}

QString macWeightForTypeface(const QString &typeface)
{
    const QString t = typeface.toLower().remove(QLatin1Char(' '));
    if (t.contains(QLatin1String("semibold")) || t.contains(QLatin1String("demibold"))) return QStringLiteral("semibold");
    if (t.contains(QLatin1String("extrabold")) || t.contains(QLatin1String("ultrabold")) || t.contains(QLatin1String("black"))
        || t.contains(QLatin1String("heavy")))
        return QStringLiteral("heavy");
    if (t.contains(QLatin1String("bold"))) return QStringLiteral("bold");
    if (t.contains(QLatin1String("medium"))) return QStringLiteral("medium");
    if (t.contains(QLatin1String("light")) || t.contains(QLatin1String("thin"))) return QStringLiteral("light");
    return QStringLiteral("regular");
}

std::optional<HAlign> hAlignFromMac(const QString &k)
{
    if (k == QLatin1String("leading")) return HAlign::Left;
    if (k == QLatin1String("trailing")) return HAlign::Right;
    return HAlign::Center;
}

QString macHAlign(HAlign a)
{
    return a == HAlign::Left ? QStringLiteral("leading") : a == HAlign::Right ? QStringLiteral("trailing") : QStringLiteral("center");
}

std::optional<VAlign> vAlignFromMac(const QString &k)
{
    if (k == QLatin1String("top")) return VAlign::Top;
    if (k == QLatin1String("bottom")) return VAlign::Bottom;
    return VAlign::Middle;
}

QString macVAlign(VAlign a)
{
    return a == VAlign::Top ? QStringLiteral("top") : a == VAlign::Bottom ? QStringLiteral("bottom") : QStringLiteral("center");
}

using Kinds::hasFreeHeight;

// A callout with no widthPoints is the Mac's original fixed 160pt.
constexpr double kCalloutDefaultWidth = 160;

// The port's earlier measures, for its old files: 24 units a day and 28 a row at 100%,
// annotation heights in whole rows, and a callout's tail in days and rows from its
// top-left corner.
constexpr double kLegacyDayWidth = 24;
constexpr double kLegacyRowHeight = 28;

Resource macResourceFromJson(const QJsonObject &o)
{
    Resource r;
    r.id = QUuid::fromString(o[QStringLiteral("id")].toString());
    if (r.id.isNull())
        r.id = QUuid::createUuid();
    r.name = o[QStringLiteral("name")].toString();
    r.availability = o[QStringLiteral("availability")].toDouble(1);
    const QJsonObject cal = o[QStringLiteral("workCalendar")].toObject();
    if (!cal.isEmpty()) {
        r.workCalendar.hoursPerDay = cal[QStringLiteral("hoursPerDay")].toDouble(8);
        r.workCalendar.workingWeekdays.clear();
        for (const QJsonValue &d : cal[QStringLiteral("workingWeekdays")].toArray())
            r.workCalendar.workingWeekdays.insert(d.toInt());
    }
    if (auto c = macColor(o[QStringLiteral("color")])) {
        r.color = c->color;
        r.opacity = c->opacity;
    } else {
        r.color = Resource::paletteColor(0);
    }
    r.notes = o[QStringLiteral("notes")].toString();
    QVector<LeavePeriod> leave;
    for (const QJsonValue &v : o[QStringLiteral("leave")].toArray()) {
        const QJsonObject p = v.toObject();
        leave.push_back({QDate::fromString(p[QStringLiteral("from")].toString(), Qt::ISODate),
                         QDate::fromString(p[QStringLiteral("to")].toString(), Qt::ISODate), p[QStringLiteral("note")].toString()});
    }
    r.setLeave(leave);
    r.external = ExternalRef::fromJson(o[QStringLiteral("external")]);
    r.source = o;
    return r;
}

QJsonObject macResourceToJson(const Resource &r)
{
    QJsonObject o = r.source;
    const std::optional<Resource> derived = r.source.isEmpty() ? std::nullopt : std::optional(macResourceFromJson(r.source));
    auto changed = [&](auto field) { return !derived || !(field(*derived) == field(r)); };
    o[QStringLiteral("id")] = macUuid(r.id);
    if (changed([](const Resource &x) { return x.name; })) o[QStringLiteral("name")] = r.name;
    if (changed([](const Resource &x) { return x.availability; })) o[QStringLiteral("availability")] = r.availability;
    if (changed([](const Resource &x) { return x.workCalendar; })) {
        QList<int> days(r.workCalendar.workingWeekdays.begin(), r.workCalendar.workingWeekdays.end());
        std::sort(days.begin(), days.end());
        QJsonArray arr;
        for (int d : days)
            arr.append(d);
        o[QStringLiteral("workCalendar")] =
            QJsonObject{{QStringLiteral("hoursPerDay"), r.workCalendar.hoursPerDay}, {QStringLiteral("workingWeekdays"), arr}};
    }
    if (changed([](const Resource &x) { return std::make_pair(x.color, x.opacity); }))
        o[QStringLiteral("color")] = macColorJson(r.color, r.opacity);
    if (changed([](const Resource &x) { return x.notes; })) o[QStringLiteral("notes")] = r.notes;
    // A resource without leave is written without the key, as before leave existed.
    if (r.leave.isEmpty()) {
        o.remove(QStringLiteral("leave"));
    } else if (changed([](const Resource &x) { return x.leave; })) {
        QJsonArray leave;
        for (const LeavePeriod &p : r.leave)
            leave.append(QJsonObject{{QStringLiteral("from"), p.from.toString(Qt::ISODate)},
                                     {QStringLiteral("to"), p.to.toString(Qt::ISODate)},
                                     {QStringLiteral("note"), p.note}});
        o[QStringLiteral("leave")] = leave;
    }
    // A reference this build can't read is left as the file had it.
    if (changed([](const Resource &x) { return x.external; })) {
        if (r.external)
            o[QStringLiteral("external")] = r.external->toJson();
        else
            o.remove(QStringLiteral("external"));
    }
    return o;
}

MarkerDefinition macMarkerFromJson(const QJsonObject &o, int index)
{
    MarkerDefinition d;
    d.id = QUuid::fromString(o[QStringLiteral("id")].toString());
    if (d.id.isNull())
        d.id = QUuid::createUuid();
    d.name = o[QStringLiteral("name")].toString();
    // Unknown kinds and glyphs from a later build fall back, rather than refusing the file.
    d.kind = Markers::kindFromKey(o[QStringLiteral("kind")].toString()).value_or(MarkerKind::Flag);
    if (o.contains(QStringLiteral("levels")))
        for (const QJsonValue &v : o[QStringLiteral("levels")].toArray())
            d.levels << v.toString();
    else if (d.kind == MarkerKind::Level)
        d.levels = Markers::kDefaultLevels;
    d.dropLevel = o[QStringLiteral("dropLevel")].toInt(int(d.levels.size()) / 2);
    d.glyph = Markers::glyphFromKey(o[QStringLiteral("glyph")].toString()).value_or(MarkerGlyph::Flag);
    if (auto c = macColor(o[QStringLiteral("color")]))
        d.color = c->color;
    else
        d.color = Markers::paletteColor(index);
    d.description = o[QStringLiteral("description")].toString();
    d.source = o;
    return d;
}

QJsonObject macMarkerToJson(const MarkerDefinition &d)
{
    QJsonObject o = d.source;
    o[QStringLiteral("id")] = macUuid(d.id);
    o[QStringLiteral("name")] = d.name;
    o[QStringLiteral("kind")] = Markers::kindKey(d.kind);
    QJsonArray levels;
    for (const QString &l : d.levels)
        levels.append(l);
    o[QStringLiteral("levels")] = levels;
    o[QStringLiteral("dropLevel")] = d.dropLevel;
    o[QStringLiteral("glyph")] = Markers::glyphKey(d.glyph);
    if (!d.source.contains(QStringLiteral("color")) || macColor(d.source[QStringLiteral("color")]).value_or(MacColor{}).color != d.color)
        o[QStringLiteral("color")] = macColorJson(d.color, 1);
    o[QStringLiteral("description")] = d.description;
    return o;
}

ChartBaseline macBaselineFromJson(const QJsonObject &o)
{
    ChartBaseline b;
    if (const QUuid id = QUuid::fromString(o[QStringLiteral("id")].toString()); !id.isNull())
        b.id = id;
    b.name = o[QStringLiteral("name")].toString(ChartBaseline::defaultName());
    if (const QDateTime at = QDateTime::fromString(o[QStringLiteral("setAt")].toString(), Qt::ISODate); at.isValid())
        b.setAt = at;
    if (const QJsonValue items = o[QStringLiteral("items")]; items.isArray()) {
        b.spans.emplace();
        for (const QJsonValue &v : items.toArray()) {
            const QUuid id = QUuid::fromString(v[QStringLiteral("id")].toString());
            const ChartBaseline::Span span{macDate(v[QStringLiteral("start")]), macDate(v[QStringLiteral("finish")])};
            if (!id.isNull() && span.start.isValid() && span.finish.isValid() && !b.spans->contains(id))
                b.spans->insert(id, span);
        }
    }
    b.source = o;
    return b;
}

QJsonObject macBaselineToJson(const ChartBaseline &b)
{
    QJsonObject o = b.source;
    // What hasn't changed keeps its exact value, as an item's dates do.
    const ChartBaseline read = macBaselineFromJson(b.source);
    o[QStringLiteral("id")] = macUuid(b.id);
    o[QStringLiteral("name")] = b.name;
    if (!b.setAt)
        o.remove(QStringLiteral("setAt"));
    else if (b.setAt != read.setAt)
        o[QStringLiteral("setAt")] = b.setAt->toUTC().toString(Qt::ISODate);
    if (!b.spans) {
        o.remove(QStringLiteral("items"));
    } else if (b.spans != read.spans) {
        // In a fixed order, so saving twice writes the same file.
        QList<QUuid> ids = b.spans->keys();
        std::sort(ids.begin(), ids.end(), [](const QUuid &x, const QUuid &y) { return macUuid(x) < macUuid(y); });
        QJsonArray items;
        for (const QUuid &id : std::as_const(ids)) {
            const ChartBaseline::Span span = b.spans->value(id);
            items.append(QJsonObject{{QStringLiteral("id"), macUuid(id)},
                                     {QStringLiteral("start"), macDateString(span.start)},
                                     {QStringLiteral("finish"), macDateString(span.finish)}});
        }
        o[QStringLiteral("items")] = items;
    }
    return o;
}

Swimlane macSwimlaneFromJson(const QJsonObject &o)
{
    Swimlane l;
    if (const QUuid id = QUuid::fromString(o[QStringLiteral("id")].toString()); !id.isNull())
        l.id = id;
    l.name = o[QStringLiteral("name")].toString(Swimlane::defaultName());
    l.row = o[QStringLiteral("row")].toInt();
    l.rows = o[QStringLiteral("rows")].toInt(1);
    if (o.contains(QStringLiteral("themeColor")))
        l.themeColor = ThemeColor::fromKey(o[QStringLiteral("themeColor")].toString());
    if (auto c = macColor(o[QStringLiteral("color")]))
        l.color = c->color;
    l.source = o;
    return l;
}

QJsonObject macSwimlaneToJson(const Swimlane &l)
{
    QJsonObject o = l.source;
    o[QStringLiteral("id")] = macUuid(l.id);
    o[QStringLiteral("name")] = l.name;
    o[QStringLiteral("row")] = l.row;
    o[QStringLiteral("rows")] = l.rows;
    o[QStringLiteral("themeColor")] = l.themeColor.key();
    if (!l.themeColor.isCustom())
        o.remove(QStringLiteral("color"));
    else if (const auto was = macColor(l.source[QStringLiteral("color")]); !was || was->color != l.color)
        o[QStringLiteral("color")] = macColorJson(l.color, 1);
    return o;
}

QVector<MarkerValue> macMarkerValuesFromJson(const QJsonValue &v)
{
    QVector<MarkerValue> out;
    for (const QJsonValue &e : v.toArray()) {
        const QJsonObject o = e.toObject();
        MarkerValue m;
        m.markerID = QUuid::fromString(o[QStringLiteral("markerID")].toString());
        if (m.markerID.isNull())
            continue;
        if (o.contains(QStringLiteral("level")) && !o[QStringLiteral("level")].isNull())
            m.level = o[QStringLiteral("level")].toInt();
        m.note = o[QStringLiteral("note")].toString();
        m.setBy = Markers::setterFromKey(o[QStringLiteral("setBy")].toString());
        out.push_back(m);
    }
    return out;
}

QJsonArray macMarkerValuesToJson(const QVector<MarkerValue> &values)
{
    QJsonArray out;
    for (const MarkerValue &m : values) {
        QJsonObject o{{QStringLiteral("markerID"), macUuid(m.markerID)},
                      {QStringLiteral("note"), m.note},
                      {QStringLiteral("setBy"), Markers::setterKey(m.setBy)}};
        if (m.level)
            o[QStringLiteral("level")] = *m.level;
        out.append(o);
    }
    return out;
}

std::optional<GanttItem> macItemFromJson(const QJsonObject &o, const QDate &projectStart)
{
    const auto kind = Kinds::fromKey(o[QStringLiteral("kind")].toString());
    if (!kind)
        return std::nullopt;
    const double startDay = o[QStringLiteral("startDay")].toDouble(0);
    const double durationDays = o[QStringLiteral("durationDays")].toDouble(0);
    GanttItem it = GanttItem::make(*kind, projectStart.addDays(std::llround(startDay)), o[QStringLiteral("row")].toInt(0));
    const QUuid id = QUuid::fromString(o[QStringLiteral("id")].toString());
    if (!id.isNull())
        it.id = id;
    it.name = o[QStringLiteral("name")].toString();
    it.notes = o[QStringLiteral("notes")].toString();

    if (Kinds::hasPointWidth(*kind)) {
        // Before widthPoints existed, a text box's or arrow's width was its duration.
        const double fallback = *kind == ItemKind::Callout ? kCalloutDefaultWidth : kPointsPerDay * durationDays;
        it.widthPoints = o[QStringLiteral("widthPoints")].toDouble(fallback);
        it.duration = 0;
    } else {
        it.duration = std::max<int>(0, std::lround(durationDays));
    }

    if (auto c = macColor(o[QStringLiteral("color")])) {
        it.color = c->color;
        it.opacity = std::clamp(c->opacity, 0.0, 1.0);
    }
    // An item from before themes follows its theme when its colour was the default it was
    // created with, and keeps any other.
    if (o.contains(QStringLiteral("themeColor")))
        it.themeColor = ThemeColor::fromKey(o[QStringLiteral("themeColor")].toString());
    else
        it.themeColor = Themes::followedDefaultBeforeThemes(it.color, *kind) ? ThemeColor::kindDefault() : ThemeColor::custom();
    // Swift's CGSize, as [width, height].
    if (const QUuid anchor = QUuid::fromString(o[QStringLiteral("anchorItemID")].toString()); !anchor.isNull()) {
        const QJsonArray offset = o[QStringLiteral("anchorOffsetPoints")].toArray();
        if (offset.size() == 2) {
            it.anchorItem = anchor;
            it.anchorOffset = QPointF(offset[0].toDouble(), offset[1].toDouble());
        }
    }
    if (o.contains(QStringLiteral("phaseSlot")))
        it.phaseSlot = o[QStringLiteral("phaseSlot")].toInt();
    it.percentComplete = std::clamp(o[QStringLiteral("percentComplete")].toDouble(0) / 100.0, 0.0, 1.0);
    it.parent = QUuid::fromString(o[QStringLiteral("parentID")].toString());
    for (const QJsonValue &v : o[QStringLiteral("resourceIDs")].toArray())
        if (const QUuid r = QUuid::fromString(v.toString()); !r.isNull())
            it.resourceIDs.push_back(r);
    if (o.contains(QStringLiteral("allocatedHours")) && !o[QStringLiteral("allocatedHours")].isNull())
        it.allocatedHours = o[QStringLiteral("allocatedHours")].toDouble();
    if (o.contains(QStringLiteral("workDays")) && !o[QStringLiteral("workDays")].isNull())
        it.workDays = std::max(1, int(std::lround(o[QStringLiteral("workDays")].toDouble())));
    it.markers = macMarkerValuesFromJson(o[QStringLiteral("markers")]);
    if (Kinds::isSchedule(*kind)) {
        const QDate bs = macDate(o[QStringLiteral("baselineStart")]), bf = macDate(o[QStringLiteral("baselineFinish")]);
        if (bs.isValid() && bf.isValid()) {
            it.baselineStart = bs;
            it.baselineFinish = bf;
        }
    }
    // A plain day, as holidays are. One that isn't a date reads as none.
    if (const QDate d = QDate::fromString(o[QStringLiteral("deadline")].toString(), Qt::ISODate); d.isValid())
        it.deadline = d;
    // Nor is a rule this build can't read one.
    it.recurrence = Recurrence::fromJson(o[QStringLiteral("repeats")]);
    it.showsOnTimeline = o[QStringLiteral("showsOnTimeline")].toBool(false);
    it.isLocked = o[QStringLiteral("locked")].toBool(false);
    it.isCollapsed = it.kind == ItemKind::Summary && o[QStringLiteral("collapsed")].toBool(false);
    // Automatic, or a value this build doesn't know, is no choice of the item's own.
    if (const auto p = LabelPositions::fromKey(o[QStringLiteral("labelPosition")].toString()); p && *p != LabelPosition::Automatic)
        it.labelPosition = p;
    it.sizeScale = o[QStringLiteral("sizeScale")].toDouble(1);
    it.rotation = o[QStringLiteral("rotation")].toDouble(0);
    // An absent weight is an arrow's 2; a box's outline may be 0 (none).
    it.lineWeight = std::clamp(o[QStringLiteral("lineWeight")].toDouble(2), *kind == ItemKind::Box ? 0.0 : 0.5, 12.0);
    if (hasFreeHeight(*kind))
        it.heightRows = o[QStringLiteral("heightRows")].toDouble(1);
    if (*kind == ItemKind::Box) {
        it.isFilled = o[QStringLiteral("isFilled")].toBool(true);
        const QJsonObject g = o[QStringLiteral("gradient")].toObject();
        if (auto c = macColor(g[QStringLiteral("color")])) {
            QColor color = c->color;
            color.setAlphaF(float(std::clamp(c->opacity, 0.0, 1.0)));
            it.gradient = BoxGradient{color, g[QStringLiteral("angle")].toDouble(90)};
        }
    }
    const QJsonArray tip = o[QStringLiteral("calloutTailTip")].toArray();
    if (tip.size() == 2)
        it.tailTip = QPointF(tip[0].toDouble(), tip[1].toDouble());

    TextStyle &t = it.text;
    if (o.contains(QStringLiteral("fontName"))) t.fontFamily = o[QStringLiteral("fontName")].toString();
    if (o.contains(QStringLiteral("fontSize"))) t.pointSize = o[QStringLiteral("fontSize")].toDouble();
    if (o.contains(QStringLiteral("fontWeight"))) t.typeface = typefaceForMacWeight(o[QStringLiteral("fontWeight")].toString());
    t.italic = o[QStringLiteral("isItalic")].toBool(false);
    t.underline = o[QStringLiteral("isUnderlined")].toBool(false);
    t.strikethrough = o[QStringLiteral("isStruckThrough")].toBool(false);
    if (auto c = macColor(o[QStringLiteral("textColor")])) {
        QColor color = c->color;
        color.setAlphaF(std::clamp(c->opacity, 0.0, 1.0));
        t.textColor = color;
    }
    const double lineSpacing = o[QStringLiteral("lineSpacing")].toDouble(1);
    if (lineSpacing != 1)
        t.lineSpacing = lineSpacing;
    // Only callouts and text boxes have a block alignment on the Mac, centred by default.
    if (Kinds::hasBoxText(*kind)) {
        t.hAlign = hAlignFromMac(o[QStringLiteral("horizontalTextAlign")].toString());
        t.vAlign = vAlignFromMac(o[QStringLiteral("verticalTextAlign")].toString());
    }

    it.external = ExternalRef::fromJson(o[QStringLiteral("external")]);
    it.source = o;
    return it;
}

// Writes `it` into its source JSON. `derived` is what reading that source gave; a field
// still equal to it is left exactly as the file had it.
QJsonObject macItemToJson(const GanttItem &it, const QDate &projectStart, const QDate &sourceProjectStart)
{
    QJsonObject o = it.source;
    const std::optional<GanttItem> derived = it.source.isEmpty() ? std::nullopt : macItemFromJson(it.source, sourceProjectStart);
    auto changed = [&](auto field) { return !derived || !(field(*derived) == field(it)); };
    auto set = [&](const char *key, const QJsonValue &v) { o[QLatin1String(key)] = v; };
    auto setOrRemove = [&](const char *key, bool present, const QJsonValue &v) {
        if (present)
            o[QLatin1String(key)] = v;
        else
            o.remove(QLatin1String(key));
    };

    set("id", macUuid(it.id));
    set("kind", Kinds::key(it.kind));
    set("name", it.name);
    set("row", it.row);

    // A day offset the port didn't move keeps its fraction, renumbered if the project's
    // start has moved.
    if (changed([](const GanttItem &g) { return g.start; }))
        set("startDay", double(projectStart.daysTo(it.start)));
    else
        set("startDay", it.source[QStringLiteral("startDay")].toDouble(0) + projectStart.daysTo(sourceProjectStart));

    if (Kinds::hasPointWidth(it.kind)) {
        if (changed([](const GanttItem &g) { return g.widthPoints; }))
            set("widthPoints", it.widthPoints);
    } else if (changed([](const GanttItem &g) { return g.duration; })) {
        set("durationDays", double(it.duration));
    }
    if (!o.contains(QStringLiteral("durationDays")))
        set("durationDays", 0.0);

    if (changed([](const GanttItem &g) { return g.notes; })) set("notes", it.notes);
    if (changed([](const GanttItem &g) { return std::make_pair(g.color, g.opacity); }))
        set("color", macColorJson(it.color, it.opacity));
    if (changed([](const GanttItem &g) { return g.themeColor; }))
        set("themeColor", it.themeColor.key());
    if (changed([](const GanttItem &g) { return std::make_pair(g.anchorItem, g.anchorOffset); })) {
        setOrRemove("anchorItemID", !it.anchorItem.isNull(), macUuid(it.anchorItem));
        setOrRemove("anchorOffsetPoints", !it.anchorItem.isNull(), QJsonArray{it.anchorOffset.x(), it.anchorOffset.y()});
    }
    if (changed([](const GanttItem &g) { return g.phaseSlot; }))
        setOrRemove("phaseSlot", it.phaseSlot.has_value(), it.phaseSlot.value_or(0));
    if (changed([](const GanttItem &g) { return g.percentComplete; })) set("percentComplete", it.percentComplete * 100);
    if (changed([](const GanttItem &g) { return g.parent; }))
        setOrRemove("parentID", !it.parent.isNull(), macUuid(it.parent));
    if (changed([](const GanttItem &g) { return g.resourceIDs; })) {
        QJsonArray ids;
        for (const QUuid &r : it.resourceIDs)
            ids.append(macUuid(r));
        setOrRemove("resourceIDs", !it.resourceIDs.isEmpty(), ids);
    }
    if (changed([](const GanttItem &g) { return g.allocatedHours; }))
        setOrRemove("allocatedHours", it.allocatedHours.has_value(), it.allocatedHours.value_or(0));
    if (changed([](const GanttItem &g) { return g.workDays; }))
        setOrRemove("workDays", it.workDays.has_value(), it.workDays.value_or(0));
    if (changed([](const GanttItem &g) { return g.markers; }))
        setOrRemove("markers", !it.markers.isEmpty(), macMarkerValuesToJson(it.markers));
    if (changed([](const GanttItem &g) { return std::make_pair(g.baselineStart, g.baselineFinish); })) {
        setOrRemove("baselineStart", it.hasBaseline(), macDateString(it.baselineStart.value_or(QDate())));
        setOrRemove("baselineFinish", it.hasBaseline(), macDateString(it.baselineFinish.value_or(QDate())));
    }
    if (changed([](const GanttItem &g) { return g.deadline; }))
        setOrRemove("deadline", it.deadline.has_value(), it.deadline.value_or(QDate()).toString(Qt::ISODate));
    if (changed([](const GanttItem &g) { return g.recurrence; }))
        setOrRemove("repeats", it.recurrence.has_value(), it.recurrence ? it.recurrence->toJson() : QJsonObject());
    if (changed([](const GanttItem &g) { return g.showsOnTimeline; })) set("showsOnTimeline", it.showsOnTimeline);
    // Written only while locked, so a chart that never locks anything saves as before.
    if (changed([](const GanttItem &g) { return g.isLocked; })) setOrRemove("locked", it.isLocked, true);
    // Likewise only while a summary is collapsed.
    if (changed([](const GanttItem &g) { return g.isCollapsed; })) setOrRemove("collapsed", it.isCollapsed, true);
    // Written only when the item chooses one, so a chart that never did saves as before.
    if (changed([](const GanttItem &g) { return g.labelPosition; }))
        setOrRemove("labelPosition", it.labelPosition.has_value(),
                    LabelPositions::key(it.labelPosition.value_or(LabelPosition::Automatic)));
    if (changed([](const GanttItem &g) { return g.sizeScale; })) set("sizeScale", it.sizeScale);
    if (changed([](const GanttItem &g) { return g.rotation; })) set("rotation", it.rotation);
    if (changed([](const GanttItem &g) { return g.lineWeight; })) set("lineWeight", it.lineWeight);
    if (hasFreeHeight(it.kind) && changed([](const GanttItem &g) { return g.heightRows; }))
        set("heightRows", it.heightRows);
    if (it.kind == ItemKind::Box && changed([](const GanttItem &g) { return g.gradient; })) {
        setOrRemove("gradient", it.gradient.has_value(),
                    it.gradient ? QJsonObject{{QStringLiteral("color"), macColorJson(it.gradient->color, it.gradient->color.alphaF())},
                                              {QStringLiteral("angle"), it.gradient->angle}}
                                : QJsonObject());
    }
    if (it.kind == ItemKind::Box && changed([](const GanttItem &g) { return g.isFilled; }))
        set("isFilled", it.isFilled);
    if (it.kind == ItemKind::Callout && changed([](const GanttItem &g) { return g.tailTip; }))
        set("calloutTailTip", QJsonArray{it.tailTip.x(), it.tailTip.y()});

    const TextStyle &t = it.text;
    if (changed([](const GanttItem &g) { return g.text.fontFamily; }))
        setOrRemove("fontName", t.fontFamily.has_value(), t.fontFamily.value_or(QString()));
    if (changed([](const GanttItem &g) { return g.text.pointSize; }))
        setOrRemove("fontSize", t.pointSize.has_value(), t.pointSize.value_or(0));
    if (changed([](const GanttItem &g) { return g.text.typeface; }))
        setOrRemove("fontWeight", t.typeface.has_value(), macWeightForTypeface(t.typeface.value_or(QString())));
    if (changed([](const GanttItem &g) { return g.text.italic; })) set("isItalic", t.italic);
    if (changed([](const GanttItem &g) { return g.text.underline; })) set("isUnderlined", t.underline);
    if (changed([](const GanttItem &g) { return g.text.strikethrough; })) set("isStruckThrough", t.strikethrough);
    if (changed([](const GanttItem &g) { return g.text.textColor; })) {
        setOrRemove("textColor", t.textColor.has_value(),
                    t.textColor ? macColorJson(*t.textColor, t.textColor->alphaF()) : QJsonObject());
    }
    if (changed([](const GanttItem &g) { return g.text.lineSpacing; })) set("lineSpacing", t.lineSpacing.value_or(1));
    if (changed([](const GanttItem &g) { return g.text.hAlign; }))
        set("horizontalTextAlign", macHAlign(t.hAlign.value_or(HAlign::Center)));
    if (changed([](const GanttItem &g) { return g.text.vAlign; }))
        set("verticalTextAlign", macVAlign(t.vAlign.value_or(VAlign::Middle)));
    // A reference this build can't read is left as the file had it.
    if (changed([](const GanttItem &g) { return g.external; }))
        setOrRemove("external", it.external.has_value(), it.external ? it.external->toJson() : QJsonObject());
    return o;
}

// ---------------------------------------------------------------------------------------
// The port's earlier schema

QJsonObject textStyleToJson(const TextStyle &s)
{
    QJsonObject o;
    if (s.fontFamily) o[QStringLiteral("fontFamily")] = *s.fontFamily;
    if (s.typeface) o[QStringLiteral("typeface")] = *s.typeface;
    if (s.pointSize) o[QStringLiteral("pointSize")] = *s.pointSize;
    if (s.italic) o[QStringLiteral("italic")] = true;
    if (s.underline) o[QStringLiteral("underline")] = true;
    if (s.strikethrough) o[QStringLiteral("strikethrough")] = true;
    if (s.textColor) o[QStringLiteral("textColor")] = s.textColor->name(QColor::HexRgb);
    if (s.hAlign) o[QStringLiteral("hAlign")] = hAlignKey(*s.hAlign);
    if (s.vAlign) o[QStringLiteral("vAlign")] = vAlignKey(*s.vAlign);
    if (s.lineSpacing) o[QStringLiteral("lineSpacing")] = *s.lineSpacing;
    return o;
}

TextStyle textStyleFromJson(const QJsonObject &o)
{
    TextStyle s;
    if (o.contains(QStringLiteral("fontFamily"))) s.fontFamily = o[QStringLiteral("fontFamily")].toString();
    if (o.contains(QStringLiteral("typeface"))) s.typeface = o[QStringLiteral("typeface")].toString();
    if (o.contains(QStringLiteral("pointSize"))) s.pointSize = o[QStringLiteral("pointSize")].toDouble();
    s.italic = o[QStringLiteral("italic")].toBool(false);
    s.underline = o[QStringLiteral("underline")].toBool(false);
    s.strikethrough = o[QStringLiteral("strikethrough")].toBool(false);
    if (o.contains(QStringLiteral("textColor"))) {
        const QColor c = QColor::fromString(o[QStringLiteral("textColor")].toString());
        if (c.isValid())
            s.textColor = c;
    }
    s.hAlign = hAlignFromKey(o[QStringLiteral("hAlign")].toString());
    s.vAlign = vAlignFromKey(o[QStringLiteral("vAlign")].toString());
    if (o.contains(QStringLiteral("lineSpacing"))) s.lineSpacing = o[QStringLiteral("lineSpacing")].toDouble();
    return s;
}

// A port-schema chart is told apart from a Mac flat chart (both format 1, or unstamped) by
// its dates: the Mac writes instants ("…T14:00:00Z"), the port plain dates.
bool isLegacyChart(const QJsonObject &root)
{
    return !root.contains(QStringLiteral("sheets")) && root.contains(QStringLiteral("projectStart"))
        && !root[QStringLiteral("projectStart")].toString().contains(QLatin1Char('T'));
}

} // namespace

const std::map<int, Migration> &migrations()
{
    static const std::map<int, Migration> table = {
        // Version 2 introduced tabs: a file that *was* one chart becomes a project whose one
        // tab holds that chart unchanged, named as a project's first tab is by default.
        {2, [](QJsonObject &root) {
             QJsonObject chart = root;
             chart.remove(QStringLiteral("formatVersion"));
             const QJsonObject sheet{{QStringLiteral("id"), macUuid(QUuid::createUuid())},
                                     {QStringLiteral("name"), ChartProject::kDefaultSheetBaseName + QStringLiteral(" 1")},
                                     {QStringLiteral("chart"), chart}};
             root = QJsonObject{{QStringLiteral("sheets"), QJsonArray{sheet}}};
         }},
    };
    return table;
}

ChartResult chartFromJson(const QJsonObject &saved)
{
    const QJsonObject o = daysWhereSaved(saved);
    ChartModel m;
    m.projectStart = macDate(o[QStringLiteral("projectStart")]);
    if (!m.projectStart.isValid())
        return {std::nullopt, QStringLiteral("The file is not a valid Gantlett chart (no project start date).")};
    m.projectEnd = macDate(o[QStringLiteral("projectEnd")]);
    if (!m.projectEnd.isValid() || m.projectEnd < m.projectStart)
        m.projectEnd = m.projectStart.addMonths(3);
    m.zoom = o[QStringLiteral("zoom")].toDouble(1);
    m.rowScale = o[QStringLiteral("rowScale")].toDouble(1);
    m.rowCount = o[QStringLiteral("rowCount")].toInt(12);
    m.showsResourceGraph = o[QStringLiteral("showsResourceGraph")].toBool(false);
    m.showsBaseline = o[QStringLiteral("showsBaseline")].toBool(false);
    m.showsCriticalPath = o[QStringLiteral("showsCriticalPath")].toBool(false);
    m.showsTimeline = o[QStringLiteral("showsTimeline")].toBool(false);
    if (const QDateTime at = QDateTime::fromString(o[QStringLiteral("baselineSetAt")].toString(), Qt::ISODate); at.isValid())
        m.baselineSetAt = at;
    m.resourceGraphUnit = o[QStringLiteral("resourceGraphUnit")].toString() == QLatin1String("fullTimeEquivalents")
                            ? ResourceGraphUnit::FullTimeEquivalents
                            : ResourceGraphUnit::HoursPerDay;
    for (const QJsonValue &v : o[QStringLiteral("resources")].toArray())
        m.resources.push_back(macResourceFromJson(v.toObject()));
    for (const QJsonValue &v : o[QStringLiteral("markers")].toArray())
        m.markers.push_back(macMarkerFromJson(v.toObject(), int(m.markers.size())));
    m.showsMarkers = o[QStringLiteral("showsMarkers")].toBool(true);
    if (o.contains(QStringLiteral("theme")))
        m.theme = ChartTheme::fromJson(o[QStringLiteral("theme")].toObject());
    if (o.contains(QStringLiteral("colorRule")))
        m.colorRule = ColorRule::fromJson(o[QStringLiteral("colorRule")].toObject());
    m.page = PageSettings::fromJson(o[QStringLiteral("page")].toObject());
    {
        QVector<Holiday> holidays;
        for (const QJsonValue &v : o[QStringLiteral("holidays")].toArray()) {
            const QJsonObject h = v.toObject();
            const QDate date = QDate::fromString(h[QStringLiteral("date")].toString(), Qt::ISODate);
            if (date.isValid())
                holidays.push_back({date, h[QStringLiteral("name")].toString()});
        }
        m.setHolidays(holidays);
    }
    for (const QJsonValue &v : o[QStringLiteral("swimlanes")].toArray())
        m.swimlanes.push_back(macSwimlaneFromJson(v.toObject()));
    Swimlanes::repair(m.swimlanes);
    m.filter = ChartFilter::fromJson(o[QStringLiteral("filter")]);
    for (const QJsonValue &v : o[QStringLiteral("items")].toArray())
        if (auto it = macItemFromJson(v.toObject(), m.projectStart))
            m.items.push_back(*it);
    for (const QJsonValue &v : o[QStringLiteral("baselines")].toArray())
        m.baselines.push_back(macBaselineFromJson(v.toObject()));
    Baseline::repair(m);
    for (const QJsonValue &v : o[QStringLiteral("dependencies")].toArray()) {
        const QJsonObject d = v.toObject();
        Dependency dep;
        dep.id = QUuid::fromString(d[QStringLiteral("id")].toString());
        dep.from = QUuid::fromString(d[QStringLiteral("fromID")].toString());
        dep.to = QUuid::fromString(d[QStringLiteral("toID")].toString());
        dep.type = DependencyTypes::fromKey(d[QStringLiteral("type")].toString());
        if (dep.from.isNull() || dep.to.isNull())
            continue;
        if (dep.id.isNull())
            dep.id = QUuid::createUuid();
        dep.source = d;
        m.dependencies.push_back(dep);
    }
    m.source = o;
    m.source.remove(QStringLiteral("items"));
    m.source.remove(QStringLiteral("dependencies"));
    // "resources" stays in the source, as a record of whether the file had the key at all:
    // a chart that never had one is written without it.
    return {m, {}};
}

QJsonObject chartToJson(const ChartModel &m)
{
    QJsonObject o = m.source;
    const QDate sourceStart = macDate(m.source[QStringLiteral("projectStart")]);
    const QDate itemBase = sourceStart.isValid() ? sourceStart : m.projectStart;
    if (sourceStart != m.projectStart)
        o[QStringLiteral("projectStart")] = macDateString(m.projectStart);
    if (macDate(m.source[QStringLiteral("projectEnd")]) != m.projectEnd)
        o[QStringLiteral("projectEnd")] = macDateString(m.projectEnd);
    o[QStringLiteral("zoom")] = m.zoom;
    o[QStringLiteral("rowScale")] = m.rowScale;
    o[QStringLiteral("rowCount")] = m.rowCount;
    // Written only where they differ from what the file said (or its default), so a chart
    // that never had the key doesn't gain one.
    if (m.showsResourceGraph != m.source[QStringLiteral("showsResourceGraph")].toBool(false))
        o[QStringLiteral("showsResourceGraph")] = m.showsResourceGraph;
    if (m.showsBaseline != m.source[QStringLiteral("showsBaseline")].toBool(false))
        o[QStringLiteral("showsBaseline")] = m.showsBaseline;
    if (m.showsCriticalPath != m.source[QStringLiteral("showsCriticalPath")].toBool(false))
        o[QStringLiteral("showsCriticalPath")] = m.showsCriticalPath;
    if (m.showsTimeline != m.source[QStringLiteral("showsTimeline")].toBool(false))
        o[QStringLiteral("showsTimeline")] = m.showsTimeline;
    if (m.showsMarkers != m.source[QStringLiteral("showsMarkers")].toBool(true))
        o[QStringLiteral("showsMarkers")] = m.showsMarkers;
    // A chart that has only ever been Classic is written without the key, as before themes.
    if (m.source.contains(QStringLiteral("theme")) || !(m.theme == ChartTheme::classic()))
        o[QStringLiteral("theme")] = m.theme.toJson();
    if (m.colorRule)
        o[QStringLiteral("colorRule")] = m.colorRule->toJson();
    else
        o.remove(QStringLiteral("colorRule"));
    // Like the flags above: a chart that never touched its page settings is written without
    // the key.
    if (!m.page.isDefault() || m.source.contains(QStringLiteral("page")))
        o[QStringLiteral("page")] = m.page.toJson();
    // A chart without holidays is written without the key, as before they existed.
    if (!m.holidays.isEmpty()) {
        QJsonArray holidays;
        for (const Holiday &h : m.holidays)
            holidays.append(QJsonObject{{QStringLiteral("date"), h.date.toString(Qt::ISODate)},
                                        {QStringLiteral("name"), h.name}});
        o[QStringLiteral("holidays")] = holidays;
    } else {
        o.remove(QStringLiteral("holidays"));
    }
    if (!m.swimlanes.isEmpty()) {
        QJsonArray swimlanes;
        for (const Swimlane &l : m.swimlanes)
            swimlanes.append(macSwimlaneToJson(l));
        o[QStringLiteral("swimlanes")] = swimlanes;
    } else {
        o.remove(QStringLiteral("swimlanes"));
    }
    if (!m.baselines.isEmpty()) {
        QJsonArray baselines;
        for (const ChartBaseline &b : m.baselines)
            baselines.append(macBaselineToJson(b));
        o[QStringLiteral("baselines")] = baselines;
    } else {
        o.remove(QStringLiteral("baselines"));
    }
    if (m.filter)
        o[QStringLiteral("filter")] = m.filter->toJson();
    else
        o.remove(QStringLiteral("filter"));
    {
        const QDateTime sourceAt = QDateTime::fromString(m.source[QStringLiteral("baselineSetAt")].toString(), Qt::ISODate);
        const std::optional<QDateTime> read = sourceAt.isValid() ? std::optional(sourceAt) : std::nullopt;
        if (m.baselineSetAt != read) {
            if (m.baselineSetAt)
                o[QStringLiteral("baselineSetAt")] = m.baselineSetAt->toUTC().toString(Qt::ISODate);
            else
                o.remove(QStringLiteral("baselineSetAt"));
        }
    }
    const bool sourceFte = m.source[QStringLiteral("resourceGraphUnit")].toString() == QLatin1String("fullTimeEquivalents");
    if ((m.resourceGraphUnit == ResourceGraphUnit::FullTimeEquivalents) != sourceFte)
        o[QStringLiteral("resourceGraphUnit")] = m.resourceGraphUnit == ResourceGraphUnit::FullTimeEquivalents
                                                     ? QStringLiteral("fullTimeEquivalents")
                                                     : QStringLiteral("hoursPerDay");
    QJsonArray items;
    for (const GanttItem &it : m.items)
        items.append(macItemToJson(it, m.projectStart, itemBase));
    o[QStringLiteral("items")] = items;
    QJsonArray deps;
    for (const Dependency &d : m.dependencies) {
        QJsonObject link = d.source;
        link[QStringLiteral("id")] = macUuid(d.id);
        link[QStringLiteral("fromID")] = macUuid(d.from);
        link[QStringLiteral("toID")] = macUuid(d.to);
        link[QStringLiteral("type")] = DependencyTypes::key(d.type);
        deps.append(link);
    }
    o[QStringLiteral("dependencies")] = deps;
    if (!m.resources.isEmpty() || m.source.contains(QStringLiteral("resources")) || m.source.isEmpty()) {
        QJsonArray resources;
        for (const Resource &r : m.resources)
            resources.append(macResourceToJson(r));
        o[QStringLiteral("resources")] = resources;
    }
    // Like resources: a chart that never had markers is written without the key.
    if (!m.markers.isEmpty() || m.source.contains(QStringLiteral("markers"))) {
        QJsonArray markers;
        for (const MarkerDefinition &d : m.markers)
            markers.append(macMarkerToJson(d));
        o[QStringLiteral("markers")] = markers;
    }
    return o;
}

LoadResult projectFromJson(QJsonObject root)
{
    const int version = root[QStringLiteral("formatVersion")].toInt(0);
    if (version > kCurrentVersion) {
        return {std::nullopt,
                QStringLiteral("This chart was saved by a newer version of Gantlett (file format %1; this "
                               "build understands up to %2). Please update Gantlett to open it.")
                    .arg(version)
                    .arg(kCurrentVersion)};
    }
    if (isLegacyChart(root)) {
        const ChartResult legacy = Legacy::chartFromJson(root);
        if (!legacy.chart)
            return {std::nullopt, legacy.error};
        return {ChartProject::make(*legacy.chart), {}};
    }
    for (int target = version + 1; target <= kCurrentVersion; ++target) {
        const auto it = migrations().find(target);
        if (it != migrations().end())
            it->second(root);
    }

    ChartProject p;
    for (const QJsonValue &v : root[QStringLiteral("sheets")].toArray()) {
        const QJsonObject s = v.toObject();
        const ChartResult chart = chartFromJson(s[QStringLiteral("chart")].toObject());
        if (!chart.chart)
            return {std::nullopt, chart.error};
        QUuid id = QUuid::fromString(s[QStringLiteral("id")].toString());
        if (id.isNull())
            id = QUuid::createUuid();
        QJsonObject source = s;
        source.remove(QStringLiteral("chart"));
        p.sheets.push_back(ChartSheet{id, s[QStringLiteral("name")].toString(), *chart.chart, source});
    }
    if (p.sheets.isEmpty())
        return {std::nullopt, QStringLiteral("The file is not a valid Gantlett chart (it has no charts in it).")};
    const QUuid active = QUuid::fromString(root[QStringLiteral("activeSheetID")].toString());
    p.activeSheetID = p.indexOf(active) >= 0 ? active : p.sheets.first().id;
    p.themesLinked = root[QStringLiteral("themesLinked")].toBool(false);
    p.syncTabNames();
    // Every tab's colours as its theme and rule give them today, so a chart coloured by
    // status shows today's status on opening, and an older file its theme's colours.
    for (ChartSheet &s : p.sheets)
        s.chart.resolveThemeColors();
    for (const QJsonValue &v : root[QStringLiteral("connections")].toArray())
        p.connections.push_back(Connection::fromJson(v.toObject()));
    p.source = root;
    p.source.remove(QStringLiteral("connections"));
    p.source.remove(QStringLiteral("themesLinked"));
    p.source.remove(QStringLiteral("sheets"));
    p.source.remove(QStringLiteral("activeSheetID"));
    p.source.remove(QStringLiteral("formatVersion"));
    return {p, {}};
}

QJsonObject projectToJson(const ChartProject &p)
{
    QJsonObject root = p.source;
    root[QStringLiteral("formatVersion")] = kCurrentVersion;
    QJsonArray sheets;
    for (const ChartSheet &s : p.sheets) {
        QJsonObject sheet = s.source;
        sheet[QStringLiteral("id")] = macUuid(s.id);
        sheet[QStringLiteral("name")] = s.name;
        sheet[QStringLiteral("chart")] = chartToJson(s.chart);
        sheets.append(sheet);
    }
    root[QStringLiteral("sheets")] = sheets;
    root[QStringLiteral("activeSheetID")] = macUuid(p.activeSheetID);
    if (p.themesLinked)
        root[QStringLiteral("themesLinked")] = true;
    if (!p.connections.isEmpty()) {
        QJsonArray connections;
        for (const Connection &c : p.connections)
            connections.append(c.toJson());
        root[QStringLiteral("connections")] = connections;
    }
    return root;
}

LoadResult decode(const QByteArray &data, const QString &fileName)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return {std::nullopt, QStringLiteral("“%1” is not a valid Gantlett chart: %2").arg(fileName, err.errorString())};
    return projectFromJson(doc.object());
}

QByteArray encode(const ChartProject &p)
{
    return QJsonDocument(projectToJson(p)).toJson(QJsonDocument::Indented);
}

LoadResult load(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {std::nullopt, QStringLiteral("Couldn't open “%1”: %2").arg(QFileInfo(path).fileName(), file.errorString())};
    return decode(file.readAll(), QFileInfo(path).fileName());
}

QString save(const QString &path, const ChartProject &p)
{
    return write(path, encode(p));
}

QString write(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return file.errorString();
    file.write(data);
    if (!file.commit())
        return file.errorString();
    return {};
}

namespace Legacy {

QJsonObject itemToJson(const GanttItem &it)
{
    QJsonObject o;
    o[QStringLiteral("id")] = uuidString(it.id);
    o[QStringLiteral("kind")] = Kinds::key(it.kind);
    o[QStringLiteral("name")] = it.name;
    if (!it.notes.isEmpty()) o[QStringLiteral("notes")] = it.notes;
    o[QStringLiteral("start")] = it.start.toString(Qt::ISODate);
    o[QStringLiteral("duration")] = it.duration;
    o[QStringLiteral("row")] = it.row;
    o[QStringLiteral("color")] = it.color.name(QColor::HexRgb);
    o[QStringLiteral("opacity")] = it.opacity;
    o[QStringLiteral("percentComplete")] = it.percentComplete;
    if (!it.parent.isNull()) o[QStringLiteral("parent")] = uuidString(it.parent);
    o[QStringLiteral("sizeScale")] = it.sizeScale;
    o[QStringLiteral("heightRows")] = it.heightRows;
    o[QStringLiteral("rotation")] = it.rotation;
    o[QStringLiteral("lineWeight")] = it.lineWeight;
    // Sizes in today's measures, which the "points" stamp tells the reader apart from an
    // old file's days and rows.
    o[QStringLiteral("units")] = QStringLiteral("points");
    if (!it.resourceIDs.isEmpty()) {
        QJsonArray ids;
        for (const QUuid &r : it.resourceIDs)
            ids.append(uuidString(r));
        o[QStringLiteral("resourceIDs")] = ids;
    }
    if (it.allocatedHours)
        o[QStringLiteral("allocatedHours")] = *it.allocatedHours;
    if (it.workDays)
        o[QStringLiteral("workDays")] = *it.workDays;
    if (it.deadline)
        o[QStringLiteral("deadline")] = it.deadline->toString(Qt::ISODate);
    if (it.recurrence)
        o[QStringLiteral("repeats")] = it.recurrence->toJson();
    o[QStringLiteral("widthPoints")] = it.widthPoints;
    o[QStringLiteral("tailTip")] = QJsonArray{it.tailTip.x(), it.tailTip.y()};
    if (!it.anchorItem.isNull()) {
        o[QStringLiteral("anchorItem")] = uuidString(it.anchorItem);
        o[QStringLiteral("anchorOffset")] = QJsonArray{it.anchorOffset.x(), it.anchorOffset.y()};
    }
    if (it.kind == ItemKind::Box) {
        o[QStringLiteral("isFilled")] = it.isFilled;
        if (it.gradient)
            o[QStringLiteral("gradient")] = QJsonObject{{QStringLiteral("color"), macColorJson(it.gradient->color, it.gradient->color.alphaF())},
                                                        {QStringLiteral("angle"), it.gradient->angle}};
    }
    if (it.isLocked)
        o[QStringLiteral("locked")] = true;
    if (it.isCollapsed)
        o[QStringLiteral("collapsed")] = true;
    const QJsonObject text = textStyleToJson(it.text);
    if (!text.isEmpty()) o[QStringLiteral("text")] = text;
    if (it.external) o[QStringLiteral("external")] = it.external->toJson();
    if (!it.source.isEmpty()) o[QStringLiteral("source")] = it.source;
    return o;
}

std::optional<GanttItem> itemFromJson(const QJsonObject &o)
{
    const auto kind = Kinds::fromKey(o[QStringLiteral("kind")].toString());
    const QDate start = QDate::fromString(o[QStringLiteral("start")].toString(), Qt::ISODate);
    if (!kind || !start.isValid())
        return std::nullopt;
    GanttItem it = GanttItem::make(*kind, start, o[QStringLiteral("row")].toInt(0));
    const QUuid id = QUuid::fromString(o[QStringLiteral("id")].toString());
    if (!id.isNull())
        it.id = id;
    it.name = o[QStringLiteral("name")].toString(it.name);
    it.notes = o[QStringLiteral("notes")].toString();
    it.duration = qMax(0, o[QStringLiteral("duration")].toInt(it.duration));
    const QColor c = QColor::fromString(o[QStringLiteral("color")].toString());
    if (c.isValid())
        it.color = c;
    it.opacity = qBound(0.0, o[QStringLiteral("opacity")].toDouble(1.0), 1.0);
    it.percentComplete = qBound(0.0, o[QStringLiteral("percentComplete")].toDouble(0.0), 1.0);
    it.parent = QUuid::fromString(o[QStringLiteral("parent")].toString());
    it.isLocked = o[QStringLiteral("locked")].toBool(false);
    it.isCollapsed = it.kind == ItemKind::Summary && o[QStringLiteral("collapsed")].toBool(false);
    it.sizeScale = o[QStringLiteral("sizeScale")].toDouble(1.0);
    it.heightRows = o[QStringLiteral("heightRows")].toDouble(it.heightRows);
    it.rotation = o[QStringLiteral("rotation")].toDouble(0.0);
    it.lineWeight = std::clamp(o[QStringLiteral("lineWeight")].toDouble(2.0), *kind == ItemKind::Box ? 0.0 : 0.5, 12.0);
    if (*kind == ItemKind::Box) {
        it.isFilled = o[QStringLiteral("isFilled")].toBool(true);
        const QJsonObject g = o[QStringLiteral("gradient")].toObject();
        if (auto gc = macColor(g[QStringLiteral("color")])) {
            QColor color = gc->color;
            color.setAlphaF(float(std::clamp(gc->opacity, 0.0, 1.0)));
            it.gradient = BoxGradient{color, g[QStringLiteral("angle")].toDouble(90)};
        }
    }
    for (const QJsonValue &v : o[QStringLiteral("resourceIDs")].toArray())
        if (const QUuid r = QUuid::fromString(v.toString()); !r.isNull())
            it.resourceIDs.push_back(r);
    if (o.contains(QStringLiteral("allocatedHours")))
        it.allocatedHours = o[QStringLiteral("allocatedHours")].toDouble();
    if (o.contains(QStringLiteral("workDays")))
        it.workDays = std::max(1, o[QStringLiteral("workDays")].toInt(1));
    if (const QDate d = QDate::fromString(o[QStringLiteral("deadline")].toString(), Qt::ISODate); d.isValid())
        it.deadline = d;
    it.recurrence = Recurrence::fromJson(o[QStringLiteral("repeats")]);
    if (o[QStringLiteral("units")].toString() == QLatin1String("points")) {
        it.widthPoints = o[QStringLiteral("widthPoints")].toDouble(it.widthPoints);
        const QJsonArray tip = o[QStringLiteral("tailTip")].toArray();
        if (tip.size() == 2)
            it.tailTip = QPointF(tip[0].toDouble(), tip[1].toDouble());
    } else {
        // An old file: widths were days, heights whole rows, and the tail a (days, rows)
        // point from the body's top-left, all at the old 24-by-28 scale.
        const double oldHeightRows = it.heightRows;
        if (Kinds::hasPointWidth(*kind)) {
            it.widthPoints = std::max(20.0, it.duration * kLegacyDayWidth);
            it.duration = 0;
        }
        if (hasFreeHeight(*kind))
            it.heightRows = oldHeightRows * kLegacyRowHeight / (GanttItem::baseHeightFactor(*kind) * kPointsPerRow);
        if (*kind == ItemKind::Callout) {
            const double tipX = o[QStringLiteral("anchorDays")].toDouble(-1) * kLegacyDayWidth;
            const double tipY = o[QStringLiteral("anchorRows")].toDouble(2.5) * kLegacyRowHeight;
            it.tailTip = QPointF(tipX - GanttItem::kCalloutTailBaseInset, tipY - oldHeightRows * kLegacyRowHeight);
        }
    }
    it.text = textStyleFromJson(o[QStringLiteral("text")].toObject());
    it.external = ExternalRef::fromJson(o[QStringLiteral("external")]);
    it.source = o[QStringLiteral("source")].toObject();
    if (const QUuid anchor = QUuid::fromString(o[QStringLiteral("anchorItem")].toString()); !anchor.isNull()) {
        const QJsonArray offset = o[QStringLiteral("anchorOffset")].toArray();
        it.anchorItem = anchor;
        it.anchorOffset = QPointF(offset.at(0).toDouble(), offset.at(1).toDouble());
    }
    return it;
}

QJsonObject dependencyToJson(const Dependency &d)
{
    QJsonObject o;
    o[QStringLiteral("id")] = uuidString(d.id);
    o[QStringLiteral("from")] = uuidString(d.from);
    o[QStringLiteral("to")] = uuidString(d.to);
    o[QStringLiteral("type")] = DependencyTypes::key(d.type);
    if (!d.source.isEmpty()) o[QStringLiteral("source")] = d.source;
    return o;
}

std::optional<Dependency> dependencyFromJson(const QJsonObject &o)
{
    Dependency d;
    d.id = QUuid::fromString(o[QStringLiteral("id")].toString());
    d.from = QUuid::fromString(o[QStringLiteral("from")].toString());
    d.to = QUuid::fromString(o[QStringLiteral("to")].toString());
    d.type = DependencyTypes::fromKey(o[QStringLiteral("type")].toString());
    d.source = o[QStringLiteral("source")].toObject();
    if (d.from.isNull() || d.to.isNull())
        return std::nullopt;
    if (d.id.isNull())
        d.id = QUuid::createUuid();
    return d;
}

ChartResult chartFromJson(const QJsonObject &root)
{
    ChartModel m;
    m.projectStart = QDate::fromString(root[QStringLiteral("projectStart")].toString(), Qt::ISODate);
    m.projectEnd = QDate::fromString(root[QStringLiteral("projectEnd")].toString(), Qt::ISODate);
    if (!m.projectStart.isValid())
        return {std::nullopt, QStringLiteral("The file is not a valid Gantlett chart (no project start date).")};
    if (!m.projectEnd.isValid() || m.projectEnd < m.projectStart)
        m.projectEnd = m.projectStart.addMonths(3);
    m.zoom = root[QStringLiteral("zoom")].toDouble(1.0);
    m.rowScale = root[QStringLiteral("rowScale")].toDouble(1.0);
    for (const QJsonValue &v : root[QStringLiteral("items")].toArray())
        if (auto it = itemFromJson(v.toObject()))
            m.items.push_back(*it);
    for (const QJsonValue &v : root[QStringLiteral("dependencies")].toArray())
        if (auto d = dependencyFromJson(v.toObject()))
            m.dependencies.push_back(*d);
    return {m, {}};
}

} // namespace Legacy

} // namespace FileFormat
