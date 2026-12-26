#include "Applier.h"

#include "model/Baseline.h"
#include "model/ChartCommand.h"
#include "model/Deadlines.h"
#include "model/Interchange.h"
#include "model/Operations.h"
#include "model/Scheduler.h"

#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

namespace AI {

bool ApplyReport::isDestructive(int itemCount) const
{
    const double fraction = itemCount > 0 ? double(destructiveCount) / itemCount : 0;
    return replacesChart || destructiveCount > Limits::kDestructiveCountThreshold
        || fraction > Limits::kDestructiveFractionThreshold;
}

namespace {

// A month from a number 1-12 (a whole one) or its English name, full or three letters, in any
// case; 0 for anything else. The assistant's fiscalYearStart.
int monthNumber(const QString &raw)
{
    const QString t = raw.trimmed().toLower();
    bool ok = false;
    const double n = t.toDouble(&ok);
    if (ok)
        return n == std::floor(n) && n >= 1 && n <= 12 ? int(n) : 0;
    static const char *names[] = {"january", "february", "march", "april", "may", "june", "july",
                                  "august", "september", "october", "november", "december"};
    for (int i = 0; i < 12; ++i) {
        const QString name = QString::fromLatin1(names[i]);
        if (t == name || t == name.left(3))
            return i + 1;
    }
    return 0;
}

using Res = HandleTable::Resolution;

QString describe(const Res &r, const QString &ref, const QString &context)
{
    // "reference" rather than "item reference": the same words describe both tables.
    if (r.error == HandleTable::Error::Ambiguous)
        return QStringLiteral("%1: ambiguous reference '%2' matches more than one item").arg(context, ref);
    return QStringLiteral("%1: unknown reference '%2'").arg(context, ref);
}

template <typename T> T clamp(T v, T lo, T hi) { return std::min(std::max(v, lo), hi); }

std::optional<ItemKind> resolveKind(const std::optional<QString> &raw)
{
    if (!raw)
        return std::nullopt;
    const QString n = raw->trimmed().toLower();
    for (ItemKind k : Kinds::all)
        if (Kinds::key(k).toLower() == n)
            return k;
    // "phase" reads more naturally as a summary (a group of work) than as one task.
    static const QHash<QString, ItemKind> synonyms{
        {QStringLiteral("bar"), ItemKind::Task},          {QStringLiteral("activity"), ItemKind::Task},
        {QStringLiteral("diamond"), ItemKind::Milestone}, {QStringLiteral("deliverable"), ItemKind::Milestone},
        {QStringLiteral("marker"), ItemKind::TimeBar},    {QStringLiteral("today"), ItemKind::TimeBar},
        {QStringLiteral("deadline"), ItemKind::TimeBar},  {QStringLiteral("label"), ItemKind::Text},
        {QStringLiteral("divider"), ItemKind::Separator}, {QStringLiteral("line"), ItemKind::Separator},
        {QStringLiteral("note"), ItemKind::Callout},      {QStringLiteral("annotation"), ItemKind::Callout},
        {QStringLiteral("phase"), ItemKind::Summary},     {QStringLiteral("group"), ItemKind::Summary},
        {QStringLiteral("rollup"), ItemKind::Summary},    {QStringLiteral("parent"), ItemKind::Summary},
    };
    return synonyms.contains(n) ? std::optional(synonyms.value(n)) : std::nullopt;
}

std::optional<DependencyType> resolveDependencyType(const QString &raw)
{
    QString n = raw.trimmed().toLower();
    n.replace(QLatin1Char('-'), QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
    const QString compact = QString(n).remove(QLatin1Char(' '));
    for (DependencyType t : {DependencyType::FinishToStart, DependencyType::StartToStart, DependencyType::FinishToFinish,
                             DependencyType::StartToFinish}) {
        if (DependencyTypes::key(t).toLower() == compact || DependencyTypes::displayName(t).toLower() == n)
            return t;
    }
    // The abbreviation a model is most likely to emit: "fs", "ss", "ff", "sf".
    if (compact == QLatin1String("fs")) return DependencyType::FinishToStart;
    if (compact == QLatin1String("ss")) return DependencyType::StartToStart;
    if (compact == QLatin1String("ff")) return DependencyType::FinishToFinish;
    if (compact == QLatin1String("sf")) return DependencyType::StartToFinish;
    return std::nullopt;
}

// SwiftUI's named colours, as the Mac resolves them.
std::optional<QColor> parseColor(const std::optional<QString> &raw)
{
    if (!raw)
        return std::nullopt;
    const QString t = raw->trimmed();
    if (t.startsWith(QLatin1Char('#'))) {
        QString hex = t.mid(1);
        if (hex.size() == 3)
            hex = QString(hex[0]) + hex[0] + hex[1] + hex[1] + hex[2] + hex[2];
        bool ok = false;
        const uint v = hex.toUInt(&ok, 16);
        if (hex.size() != 6 || !ok)
            return std::nullopt;
        return QColor((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
    }
    static const QHash<QString, QColor> named{
        {QStringLiteral("red"), QColor::fromRgbF(1, 0.231, 0.188)},     {QStringLiteral("green"), QColor::fromRgbF(0.204, 0.780, 0.349)},
        {QStringLiteral("blue"), QColor::fromRgbF(0, 0.478, 1)},        {QStringLiteral("orange"), QColor::fromRgbF(1, 0.584, 0)},
        {QStringLiteral("yellow"), QColor::fromRgbF(1, 0.8, 0)},        {QStringLiteral("purple"), QColor::fromRgbF(0.686, 0.322, 0.871)},
        {QStringLiteral("pink"), QColor::fromRgbF(1, 0.176, 0.333)},    {QStringLiteral("gray"), QColor::fromRgbF(0.557, 0.557, 0.576)},
        {QStringLiteral("grey"), QColor::fromRgbF(0.557, 0.557, 0.576)}, {QStringLiteral("black"), QColor(Qt::black)},
        {QStringLiteral("white"), QColor(Qt::white)},                   {QStringLiteral("teal"), QColor::fromRgbF(0.188, 0.690, 0.780)},
        {QStringLiteral("indigo"), QColor::fromRgbF(0.345, 0.337, 0.839)}, {QStringLiteral("brown"), QColor::fromRgbF(0.635, 0.518, 0.369)},
        {QStringLiteral("cyan"), QColor::fromRgbF(0.196, 0.678, 0.902)}, {QStringLiteral("mint"), QColor::fromRgbF(0, 0.780, 0.745)},
    };
    const QString n = t.toLower();
    return named.contains(n) ? std::optional(named.value(n)) : std::nullopt;
}

// An item's colour as the assistant names it: "palette1"–"palette8" for one of the theme's
// slots, "default" for its kind's theme colour, or a hex or named colour, which is its own.
std::optional<std::pair<ThemeColor, std::optional<QColor>>> colorChoice(const std::optional<QString> &raw)
{
    if (!raw)
        return std::nullopt;
    QString key = raw->toLower();
    key.remove(QLatin1Char(' '));
    if (key == QLatin1String("default") || key == QLatin1String("kind") || key == QLatin1String("theme"))
        return std::make_pair(ThemeColor::kindDefault(), std::optional<QColor>());
    if (key.startsWith(QLatin1String("palette"))) {
        const ThemeColor ref = ThemeColor::fromKey(key);
        if (ref.source == ThemeColor::Source::Palette)
            return std::make_pair(ref, std::optional<QColor>());
    }
    if (const auto c = parseColor(raw))
        return std::make_pair(ThemeColor::custom(), std::optional(*c));
    return std::nullopt;
}

QDate parseDate(const QString &s)
{
    const QStringList parts = s.trimmed().split(QLatin1Char('-'));
    if (parts.size() != 3)
        return {};
    return QDate(parts[0].toInt(), parts[1].toInt(), parts[2].toInt());
}

// Calendar weekday numbers (Sunday = 1) from day names, plus the group words a model
// reaches for instead of listing days.
QSet<int> resolveWorkingDays(const QStringList &raw)
{
    static const char *const full[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
    QSet<int> out;
    for (const QString &entry : raw) {
        const QString n = entry.trimmed().toLower();
        if (n == QLatin1String("weekdays") || n == QLatin1String("weekday")) {
            out.unite({2, 3, 4, 5, 6});
        } else if (n == QLatin1String("all") || n == QLatin1String("everyday") || n == QLatin1String("every day")
                   || n == QLatin1String("daily") || n == QLatin1String("weekends included")) {
            out.unite({1, 2, 3, 4, 5, 6, 7});
        } else if (n == QLatin1String("weekend") || n == QLatin1String("weekends")) {
            out.unite({1, 7});
        } else {
            for (int i = 0; i < 7; ++i)
                if (n == QLatin1String(full[i]) || n == QLatin1String(full[i]).left(3))
                    out.insert(i + 1);
        }
    }
    return out;
}

// 0 (or less) means "not effort-driven", which is how a reply clears hours.
std::optional<double> resolveAllocatedHours(double raw)
{
    const double h = clamp(raw, 0.0, Limits::kMaxAllocatedHours);
    return h > 0 ? std::optional(h) : std::nullopt;
}

// A percentage from a reply as the fraction an item keeps: clamped to 0-100 and whole.
double progressFraction(double percent)
{
    return std::round(clamp(percent, 0.0, 100.0)) / 100.0;
}

QString summaryProgressProblem(const QString &name)
{
    return QStringLiteral("percentComplete: \u201C%1\u201D is a summary, whose progress comes from its children").arg(name);
}

bool hasDaySpan(ItemKind k)
{
    return k == ItemKind::Task || k == ItemKind::TextBox || k == ItemKind::Summary || k == ItemKind::Box;
}

int defaultDuration(ItemKind k) { return hasDaySpan(k) ? 5 : 0; }

int forcedDuration(double v, ItemKind k)
{
    const int d = int(std::lround(clamp(v, 0.0, Limits::kMaxDuration)));
    return hasDaySpan(k) ? std::max(1, d) : 0;
}

// A box's fill, a box's, text's, callout's, and text box's heightRows, an arrow's or box's
// lineWeight, and a box's gradient; each ignored on the kinds it doesn't apply to. The gradient's colour is
// applied before its angle, and an angle alone turns a gradient on with the seeded colour
// from the item's (theme-resolved) fill. Whether anything changed.
bool applyShapeFields(GanttItem &it, const ChartOperation &o, const ChartTheme &theme)
{
    bool changed = false;
    if (o.filled && it.kind == ItemKind::Box) {
        it.setFilled(*o.filled);
        changed = true;
    }
    if (o.heightRows && std::isfinite(*o.heightRows)) {
        if (it.kind == ItemKind::Box) {
            it.heightRows = clamp(std::round(*o.heightRows), 1.0, 60.0);
            changed = true;
        } else if (it.kind == ItemKind::Text || it.kind == ItemKind::Callout || it.kind == ItemKind::TextBox) {
            it.heightRows = clamp(*o.heightRows, 0.3, 60.0);
            changed = true;
        }
    }
    if (o.lineWeight && std::isfinite(*o.lineWeight)) {
        if (it.kind == ItemKind::Box) {
            it.lineWeight = clamp(*o.lineWeight, it.minimumBoxOutline(), 12.0);
            changed = true;
        } else if (it.kind == ItemKind::Arrow) {
            it.lineWeight = clamp(*o.lineWeight, 0.5, 12.0);
            changed = true;
        }
    }
    if (it.kind != ItemKind::Box)
        return changed;
    if (o.gradientColor) {
        if (o.gradientColor->trimmed().compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
            it.gradient.reset();
            changed = true;
        } else if (const auto c = parseColor(o.gradientColor)) {
            it.gradient = BoxGradient{*c, it.gradient ? it.gradient->angle : 90.0};
            changed = true;
        }
    }
    if (o.gradientAngle && std::isfinite(*o.gradientAngle)) {
        double angle = std::fmod(*o.gradientAngle, 360.0);
        if (angle < 0)
            angle += 360;
        if (angle >= 360)
            angle = 0;
        if (!it.gradient)
            it.gradient = BoxGradient{GanttItem::seededGradientColor(theme.color(it.themeColor, it.kind).value_or(it.color)), 90};
        it.gradient->angle = angle;
        changed = true;
    }
    return changed;
}

// A day relative to the project start. Before it extends the project backward, as dragging
// off the page's edge does; nothing when unusable.
std::optional<QDate> resolveStartDay(double raw, ChartModel &chart)
{
    if (!std::isfinite(raw))
        return std::nullopt;
    const double day = std::round(raw);
    if (std::abs(day) > Limits::kMaxStartDayMagnitude || -day > Limits::kMaxExtendStartDays)
        return std::nullopt;
    const QDate d = chart.projectStart.addDays(qint64(day));
    if (d < chart.projectStart)
        chart.projectStart = d;
    return d;
}

std::optional<QDate> resolveDate(const QString &s, ChartModel &chart)
{
    const QDate d = parseDate(s);
    if (!d.isValid())
        return std::nullopt;
    return resolveStartDay(double(chart.projectStart.daysTo(d)), chart);
}

std::optional<HAlign> horizontal(const std::optional<QString> &raw)
{
    if (!raw)
        return std::nullopt;
    if (*raw == QLatin1String("leading")) return HAlign::Left;
    if (*raw == QLatin1String("center")) return HAlign::Center;
    if (*raw == QLatin1String("trailing")) return HAlign::Right;
    return std::nullopt;
}

std::optional<VAlign> vertical(const std::optional<QString> &raw)
{
    if (!raw)
        return std::nullopt;
    if (*raw == QLatin1String("top")) return VAlign::Top;
    if (*raw == QLatin1String("center")) return VAlign::Middle;
    if (*raw == QLatin1String("bottom")) return VAlign::Bottom;
    return std::nullopt;
}

// A text box's or arrow's width follows the Mac's fallback: 36 points a day.
void setDuration(GanttItem &it, double raw)
{
    if (Kinds::hasPointWidth(it.kind))
        it.widthPoints = std::max(40.0, 36.0 * clamp(raw, 0.0, Limits::kMaxDuration));
    else
        it.duration = forcedDuration(raw, it.kind);
}

struct Pending {
    QUuid item;
    QString parentRef;
};
struct PendingAllocation {
    QUuid item;
    QStringList refs;
};

class Run
{
public:
    Run(const ChartModel &chart, const HandleTable &handles, ApplyReport &report) : m(chart), h(handles), r(report)
    {
        for (const GanttItem &it : m.items)
            nextRow = std::max(nextRow, it.row + 1);
    }

    ChartModel m;
    HandleTable h;
    ApplyReport &r; // shared by every tab the batch touches
    int nextRow = 0;
    bool fresh = true; // nothing has touched this tab yet, which importChart must come before
    QVector<Pending> parents;
    QVector<PendingAllocation> allocations;
    QVector<ChartOperation> commands;
    QVector<ChartTheme> savedThemes; // the machine's, which setTheme can name

    void skip(const QString &problem)
    {
        ++r.skipped;
        r.problems << problem;
    }

    // Sets or removes an item's deadline. One on a kind that has no finish, or that isn't a
    // usable date, is left out and reported.
    bool applyDeadline(GanttItem &it, const ChartOperation &o)
    {
        if (!o.deadline)
            return false;
        const QString raw = *o.deadline;
        if (!Deadlines::canHave(it.kind)) {
            r.problems << QStringLiteral("deadline: \u201C%1\u201D is a %2, which can't have one").arg(it.name, Kinds::key(it.kind));
            return false;
        }
        if (raw.isEmpty() || raw.toLower() == QLatin1String("none")) {
            it.deadline.reset();
            return true;
        }
        const QDate d = parseDate(raw);
        if (!d.isValid() || std::abs(double(m.projectStart.daysTo(d))) > Limits::kMaxStartDayMagnitude) {
            r.problems << QStringLiteral("deadline: '%1' isn't a date as yyyy-MM-dd, or none").arg(raw);
            return false;
        }
        it.deadline = d;
        return true;
    }

    // Sets how an item repeats, or stops it. One on a kind that can't, or that doesn't read as
    // a rule, is left out and reported.
    bool applyRepeats(GanttItem &it, const ChartOperation &o)
    {
        if (!o.repeats)
            return false;
        const QString raw = *o.repeats;
        if (!Recurrences::canRepeat(it.kind)) {
            r.problems << QStringLiteral("repeats: \u201C%1\u201D is a %2, which can't repeat").arg(it.name, Kinds::key(it.kind));
            return false;
        }
        if (raw.isEmpty() || raw.toLower() == QLatin1String("none")) {
            it.recurrence.reset();
            return true;
        }
        const auto rule = Recurrence::fromText(raw);
        if (!rule) {
            r.problems << QStringLiteral("repeats: '%1' isn't a rule like \u201Cevery 2 weeks until 2027-03-26\u201D or "
                                         "\u201Cevery month for 6 times\u201D, or none").arg(raw);
            return false;
        }
        it.recurrence = rule;
        return true;
    }

    void addItem(const ChartOperation &o)
    {
        const auto kind = resolveKind(o.kind);
        if (!kind)
            return skip(QStringLiteral("addItem: unknown kind '%1'").arg(o.kind.value_or(QStringLiteral("nil"))));
        QString name = o.name.value_or(QString()).trimmed();
        if (name.isEmpty())
            name = Kinds::displayName(*kind);
        name = name.left(Limits::kMaxNameLength);

        int row = clamp(o.row.value_or(nextRow), 0, Limits::kMaxRow);
        if (!o.row)
            ++nextRow;

        QDate start = m.projectStart;
        if (o.startDay) {
            const auto d = resolveStartDay(*o.startDay, m);
            if (!d)
                return skip(QStringLiteral("addItem '%1': startDay out of range or non-finite").arg(name));
            start = *d;
        } else if (o.startDate && parseDate(*o.startDate).isValid()) {
            const auto d = resolveDate(*o.startDate, m);
            if (!d)
                return skip(QStringLiteral("addItem '%1': startDate out of range").arg(name));
            start = *d;
        }
        const double rawDuration = o.durationDays ? *o.durationDays : o.durationWeeks ? *o.durationWeeks * 7 : defaultDuration(*kind);
        if (!std::isfinite(rawDuration))
            return skip(QStringLiteral("addItem '%1': non-finite durationDays").arg(name));

        // Its lane's own row for it, unless the one asked for is in it.
        if (o.lane && *kind != ItemKind::TimeBar)
            if (const auto lane = resolveSwimlane(o.lane, QStringLiteral("addItem '%1'").arg(name)))
                if (!o.row || !m.findSwimlane(*lane)->contains(row))
                    row = m.freeRowInSwimlane(*lane).value_or(row);

        GanttItem it = GanttItem::make(*kind, start, row);
        it.name = name;
        if (!Kinds::hasPointWidth(*kind) || o.durationDays || o.durationWeeks)
            setDuration(it, rawDuration);
        if (o.notes)
            it.notes = o.notes->left(Limits::kMaxNotesLength);
        if (const auto choice = colorChoice(o.color)) {
            it.themeColor = choice->first;
            if (choice->second)
                it.color = *choice->second;
        }
        if (o.sizeScale && std::isfinite(*o.sizeScale))
            it.sizeScale = clamp(*o.sizeScale, Limits::kMinSizeScale, Limits::kMaxSizeScale);
        if (o.rotation && std::isfinite(*o.rotation))
            it.rotation = std::fmod(*o.rotation, 360.0);
        if (const auto a = horizontal(o.horizontalTextAlign))
            it.text.hAlign = a;
        if (const auto a = vertical(o.verticalTextAlign))
            it.text.vAlign = a;
        if (o.allocatedHours && std::isfinite(*o.allocatedHours) && *kind == ItemKind::Task)
            it.allocatedHours = resolveAllocatedHours(*o.allocatedHours);
        if (o.showOnTimeline && Kinds::isSchedule(*kind))
            it.showsOnTimeline = *o.showOnTimeline;
        if (o.locked)
            it.isLocked = *o.locked;
        if (o.percentComplete && std::isfinite(*o.percentComplete)) {
            if (*kind == ItemKind::Task || *kind == ItemKind::Milestone)
                it.percentComplete = progressFraction(*o.percentComplete);
            else if (*kind == ItemKind::Summary)
                r.problems << summaryProgressProblem(name);
        }
        applyDeadline(it, o);
        applyRepeats(it, o);
        if (o.labelPosition && Kinds::isSchedule(*kind)) {
            if (const auto p = LabelPositions::fromKey(*o.labelPosition))
                it.labelPosition = *p == LabelPosition::Automatic ? std::nullopt : p;
            else
                r.problems << QStringLiteral("addItem: no label position '%1'; use automatic, inside, beside, before, or hidden")
                                  .arg(*o.labelPosition);
        }
        applyShapeFields(it, o, m.theme);

        // A box goes behind everything already on the chart. Later references resolve by
        // id, so moving the others along a place doesn't disturb them.
        if (*kind == ItemKind::Box)
            m.items.insert(m.items.begin(), it);
        else
            m.items.push_back(it);
        m.rowCount = std::max(m.rowCount, row + 3);
        if (o.key)
            h.bind(*o.key, it.id);
        if (o.parent && !o.parent->isEmpty())
            parents.push_back({it.id, *o.parent});
        if (o.resources)
            allocations.push_back({it.id, *o.resources});
        r.created.push_back(it.id);
        ++r.applied;
    }

    void updateItem(const ChartOperation &o)
    {
        if (!o.ref)
            return skip(QStringLiteral("updateItem: missing ref"));
        const Res res = h.resolve(*o.ref);
        if (!res.ok())
            return skip(describe(res, *o.ref, QStringLiteral("updateItem")));
        GanttItem *it = m.find(res.id);
        if (!it)
            return skip(QStringLiteral("updateItem '%1': item no longer exists").arg(*o.ref));

        bool changed = false;
        if (o.kind) {
            if (const auto k = resolveKind(o.kind)) {
                it->kind = *k;
                changed = true;
            } else {
                r.problems << QStringLiteral("updateItem '%1': unknown kind '%2', field ignored").arg(*o.ref, *o.kind);
            }
        }
        if (o.name && !o.name->trimmed().isEmpty()) {
            it->name = o.name->trimmed().left(Limits::kMaxNameLength);
            changed = true;
        }
        if (o.row) {
            it->row = clamp(*o.row, 0, Limits::kMaxRow);
            changed = true;
        }
        if (o.startDay && std::isfinite(*o.startDay)) {
            if (const auto d = resolveStartDay(*o.startDay, m)) {
                it = m.find(res.id);
                it->start = *d;
                changed = true;
            } else {
                r.problems << QStringLiteral("updateItem '%1': startDay out of range, field ignored").arg(*o.ref);
            }
        } else if (o.startDate && parseDate(*o.startDate).isValid()) {
            if (const auto d = resolveDate(*o.startDate, m)) {
                it = m.find(res.id);
                it->start = *d;
                changed = true;
            } else {
                r.problems << QStringLiteral("updateItem '%1': startDate out of range, field ignored").arg(*o.ref);
            }
        }
        const std::optional<double> duration = o.durationDays ? o.durationDays : o.durationWeeks ? std::optional(*o.durationWeeks * 7) : std::nullopt;
        if (duration && std::isfinite(*duration)) {
            setDuration(*it, *duration);
            // A task with resources counts its duration in working days; its calendar span
            // is worked out from them as the batch settles.
            if (m.isWorkingDayTask(*it))
                it->workDays = std::max(1, int(std::lround(clamp(*duration, 1.0, Limits::kMaxDuration))));
            changed = true;
        }
        if (o.notes) {
            it->notes = o.notes->left(Limits::kMaxNotesLength);
            changed = true;
        }
        if (const auto choice = colorChoice(o.color)) {
            m.setColor(it->id, choice->first, choice->second.value_or(QColor()));
            changed = true;
        }
        if (o.sizeScale && std::isfinite(*o.sizeScale)) {
            it->sizeScale = clamp(*o.sizeScale, Limits::kMinSizeScale, Limits::kMaxSizeScale);
            changed = true;
        }
        if (o.rotation && std::isfinite(*o.rotation)) {
            it->rotation = std::fmod(*o.rotation, 360.0);
            changed = true;
        }
        if (const auto a = horizontal(o.horizontalTextAlign)) {
            it->text.hAlign = a;
            changed = true;
        }
        if (const auto a = vertical(o.verticalTextAlign)) {
            it->text.vAlign = a;
            changed = true;
        }
        if (o.parent) {
            if (o.parent->isEmpty())
                Ops::setParent(m, res.id, QUuid());
            else
                parents.push_back({res.id, *o.parent});
            it = m.find(res.id);
            changed = true;
        }
        if (o.allocatedHours && std::isfinite(*o.allocatedHours)) {
            const bool hadHours = it->allocatedHours.has_value();
            it->allocatedHours = it->kind == ItemKind::Task ? resolveAllocatedHours(*o.allocatedHours) : std::nullopt;
            // Hours cleared on an allocated task: it keeps the working days its span covers.
            if (hadHours && !it->allocatedHours && m.isWorkingDayTask(*it))
                it->workDays = std::max(1, m.workingDayCount(*it));
            changed = true;
        }
        if (o.showOnTimeline && Kinds::isSchedule(it->kind)) {
            it->showsOnTimeline = *o.showOnTimeline;
            changed = true;
        }
        if (o.locked) {
            it->isLocked = *o.locked;
            changed = true;
        }
        if (o.percentComplete && std::isfinite(*o.percentComplete)) {
            if (it->kind == ItemKind::Task || it->kind == ItemKind::Milestone) {
                it->percentComplete = progressFraction(*o.percentComplete);
                changed = true;
            } else if (it->kind == ItemKind::Summary) {
                r.problems << summaryProgressProblem(it->name);
            }
        }
        if (applyDeadline(*it, o))
            changed = true;
        if (applyRepeats(*it, o))
            changed = true;
        if (o.labelPosition && Kinds::isSchedule(it->kind)) {
            if (const auto p = LabelPositions::fromKey(*o.labelPosition)) {
                it->labelPosition = *p == LabelPosition::Automatic ? std::nullopt : p;
                changed = true;
            } else {
                r.problems << QStringLiteral("updateItem: no label position '%1'; use automatic, inside, beside, before, or hidden")
                                  .arg(*o.labelPosition);
            }
        }
        if (applyShapeFields(*it, o, m.theme))
            changed = true;
        if (o.lane)
            if (const auto lane = resolveSwimlane(o.lane, QStringLiteral("updateItem '%1'").arg(*o.ref)); lane && m.moveToSwimlane(res.id, *lane))
                changed = true;
        if (o.resources) {
            allocations.push_back({res.id, *o.resources});
            changed = true;
        }
        if (changed)
            ++r.applied;
        else
            skip(QStringLiteral("updateItem '%1': no recognized fields to apply").arg(*o.ref));
    }

    void deleteItem(const ChartOperation &o)
    {
        if (!o.ref)
            return skip(QStringLiteral("deleteItem: missing ref"));
        const Res res = h.resolve(*o.ref);
        if (!res.ok())
            return skip(describe(res, *o.ref, QStringLiteral("deleteItem")));
        if (!m.find(res.id))
            return skip(QStringLiteral("deleteItem '%1': item no longer exists").arg(*o.ref));
        Ops::deleteItems(m, {res.id});
        ++r.destructiveCount;
        ++r.applied;
    }

    // A lag as the whole working days setDependencyLag takes, rounded as the Mac rounds it
    // (half away from zero), bounded first so a wild number can't overflow the int.
    static int wholeLag(double lagDays)
    {
        return std::isfinite(lagDays) ? int(std::lround(std::clamp(lagDays, -1e6, 1e6))) : 0;
    }

    void addDependency(const ChartOperation &o)
    {
        if (!o.from || !o.to)
            return skip(QStringLiteral("addDependency: missing from/to"));
        const Res from = h.resolve(*o.from), to = h.resolve(*o.to);
        if (!from.ok())
            return skip(describe(from, *o.from, QStringLiteral("addDependency")));
        if (!to.ok())
            return skip(describe(to, *o.to, QStringLiteral("addDependency")));
        std::optional<DependencyType> type;
        if (o.type) {
            if (const auto t = resolveDependencyType(*o.type))
                type = *t;
            else
                r.problems << QStringLiteral("addDependency '%1'→'%2': unknown type '%3', treated as finishToStart").arg(*o.from, *o.to, *o.type);
        }
        // Linking a pair that's already linked changes that link, which is how a lag is set
        // on an existing relationship.
        const auto existing = std::find_if(m.dependencies.begin(), m.dependencies.end(),
                                           [&](const Dependency &d) { return d.from == from.id && d.to == to.id; });
        if (existing != m.dependencies.end()) {
            if (!type && !o.lagDays)
                return skip(QStringLiteral("addDependency '%1'→'%2' rejected: already linked").arg(*o.from, *o.to));
            if (type)
                existing->type = *type;
            if (o.lagDays)
                m.setDependencyLag(existing->id, wholeLag(*o.lagDays));
            ++r.applied;
            return;
        }
        if (!Scheduler::connectionProblem(m, from.id, to.id).isEmpty())
            return skip(QStringLiteral("addDependency '%1'→'%2' rejected: not connectable, already linked, or would create a cycle")
                            .arg(*o.from, *o.to));
        m.dependencies.push_back(Dependency{QUuid::createUuid(), from.id, to.id, type.value_or(DependencyType::FinishToStart)});
        // A lag places the successor that many working days on.
        if (o.lagDays)
            m.setDependencyLag(m.dependencies.last().id, wholeLag(*o.lagDays));
        ++r.applied;
    }

    void removeDependency(const ChartOperation &o)
    {
        if (!o.from || !o.to)
            return skip(QStringLiteral("removeDependency: missing from/to"));
        const Res from = h.resolve(*o.from), to = h.resolve(*o.to);
        if (!from.ok() || !to.ok())
            return skip(QStringLiteral("removeDependency: unknown reference"));
        const auto it = std::find_if(m.dependencies.begin(), m.dependencies.end(),
                                     [&](const Dependency &d) { return d.from == from.id && d.to == to.id; });
        if (it == m.dependencies.end())
            return skip(QStringLiteral("removeDependency '%1'→'%2': no such dependency").arg(*o.from, *o.to));
        m.dependencies.erase(it);
        ++r.applied;
    }

    void setProjectSpan(const ChartOperation &o)
    {
        bool changed = false;
        if (o.projectStartDate) {
            const QDate start = parseDate(*o.projectStartDate);
            if (start.isValid() && start < m.projectStart) {
                if (start.daysTo(m.projectStart) <= Limits::kMaxExtendStartDays) {
                    m.projectStart = start;
                    changed = true;
                } else {
                    r.problems << QStringLiteral("setProjectSpan: new start date too far in the past, ignored");
                }
            } else if (start.isValid() && start > m.projectStart) {
                const bool beforeStart = std::any_of(m.items.begin(), m.items.end(), [&](const GanttItem &it) { return it.start < start; });
                if (beforeStart) {
                    r.problems << QStringLiteral("setProjectSpan: moving start to %1 would push existing items before the project start; rejected")
                                      .arg(*o.projectStartDate);
                } else {
                    m.projectStart = start;
                    changed = true;
                }
            }
        }
        if (o.projectEndDate) {
            const QDate end = parseDate(*o.projectEndDate);
            if (end.isValid()) {
                m.projectEnd = std::max(end, m.projectStart);
                changed = true;
            }
        }
        if (changed)
            ++r.applied;
        else
            skip(QStringLiteral("setProjectSpan: no valid fields"));
    }

    // The fields addResource and updateResource share; whether anything changed.
    bool resourceFields(const ChartOperation &o, Resource &res, const QString &context)
    {
        bool changed = false;
        if (o.availability && std::isfinite(*o.availability)) {
            res.availability = clamp(*o.availability, 0.0, Limits::kMaxAvailability);
            changed = true;
        }
        if (o.hoursPerDay && std::isfinite(*o.hoursPerDay)) {
            res.workCalendar.hoursPerDay = clamp(*o.hoursPerDay, Limits::kMinHoursPerDay, Limits::kMaxHoursPerDay);
            changed = true;
        }
        if (o.workingDays) {
            const QSet<int> days = resolveWorkingDays(*o.workingDays);
            if (days.isEmpty()) {
                r.problems << QStringLiteral("%1: no recognizable working days in [%2], field ignored").arg(context, o.workingDays->join(QStringLiteral(", ")));
            } else {
                res.workCalendar.workingWeekdays = days;
                changed = true;
            }
        }
        if (const auto c = parseColor(o.color)) {
            res.color = *c;
            res.opacity = 1;
            changed = true;
        }
        if (o.notes) {
            res.notes = o.notes->left(Limits::kMaxNotesLength);
            changed = true;
        }
        // The resource's leave, replacing what it has; a period whose date doesn't read is
        // reported and left out.
        if (o.leave) {
            QVector<LeavePeriod> leave;
            for (const auto &value : *o.leave) {
                const QDate from = parseDate(value.from), to = parseDate(value.to);
                if (!from.isValid() || !to.isValid()) {
                    r.problems << QStringLiteral("leave: '%1' isn't a yyyy-MM-dd date, so that period was left out")
                                      .arg(from.isValid() ? value.to : value.from);
                    continue;
                }
                leave.push_back({from, to, value.note.trimmed().left(Limits::kMaxNotesLength)});
            }
            res.setLeave(leave);
            changed = true;
        }
        return changed;
    }

    void addResource(const ChartOperation &o)
    {
        if (m.resources.size() >= Limits::kMaxResources)
            return skip(QStringLiteral("addResource: the chart already has the maximum of %1 resources").arg(Limits::kMaxResources));
        QString name = o.name.value_or(QString()).trimmed();
        if (name.isEmpty())
            name = m.uniqueResourceName();
        name = name.left(Limits::kMaxNameLength);
        const QUuid id = m.addResource(name);
        resourceFields(o, *m.findResource(id), QStringLiteral("addResource '%1'").arg(name));
        if (o.resourceKey)
            h.bindResource(*o.resourceKey, id);
        ++r.applied;
    }

    // ---- Markers, as the Mac's applier: a value the assistant sets must say why, it reuses a
    // marker by name, and it leaves the person's values alone unless told otherwise.

    std::optional<QUuid> markerRef(const ChartOperation &o, const QString &label, bool acceptingRef)
    {
        const std::optional<QString> ref = o.marker ? o.marker : (acceptingRef ? o.ref : std::nullopt);
        if (!ref) {
            skip(label + QStringLiteral(": missing marker"));
            return std::nullopt;
        }
        const Res res = h.resolveMarker(*ref);
        if (res.error == HandleTable::Error::Ambiguous) {
            skip(QStringLiteral("%1: '%2' names more than one marker; use its %n handle").arg(label, *ref));
            return std::nullopt;
        }
        if (!res.ok() || !m.findMarker(res.id)) {
            skip(QStringLiteral("%1: no marker '%2'").arg(label, *ref));
            return std::nullopt;
        }
        return res.id;
    }

    // A level by name (any case), or as a number counting from 1.
    static std::optional<int> resolveLevel(const QString &raw, const MarkerDefinition &d)
    {
        const QString t = raw.trimmed();
        for (int i = 0; i < d.levels.size(); ++i)
            if (d.levels[i].compare(t, Qt::CaseInsensitive) == 0)
                return i;
        bool ok = false;
        const int n = t.toInt(&ok);
        if (ok && n >= 1 && n <= d.levels.size())
            return n - 1;
        return std::nullopt;
    }

    void markerFields(const ChartOperation &o, MarkerDefinition &d, const QString &context)
    {
        if (o.levels) {
            QStringList levels;
            for (const QString &l : *o.levels)
                if (const QString t = l.trimmed().left(Limits::kMaxNameLength); !t.isEmpty())
                    levels << t;
            if (levels.size() >= Markers::kMinLevels && levels.size() <= Markers::kMaxLevels) {
                d.kind = MarkerKind::Level;
                d.levels = levels;
                d.dropLevel = int(levels.size()) / 2;
            } else {
                r.problems << QStringLiteral("%1: levels needs %2 to %3 names; kept %4")
                                  .arg(context).arg(Markers::kMinLevels).arg(Markers::kMaxLevels)
                                  .arg(d.levels.isEmpty() ? QStringLiteral("none") : d.levels.join(QStringLiteral(" / ")));
            }
        }
        if (o.dropLevel) {
            if (const auto level = resolveLevel(*o.dropLevel, d))
                d.dropLevel = *level;
            else
                r.problems << QStringLiteral("%1: dropLevel '%2' isn't one of its levels").arg(context, *o.dropLevel);
        }
        if (o.glyph) {
            if (const auto glyph = Markers::glyphFromKey(o.glyph->trimmed().toLower())) {
                d.glyph = *glyph;
            } else {
                QStringList keys;
                for (MarkerGlyph g : Markers::allGlyphs())
                    keys << Markers::glyphKey(g);
                r.problems << QStringLiteral("%1: unknown glyph '%2' (one of %3)").arg(context, *o.glyph, keys.join(QStringLiteral(", ")));
            }
        }
        if (const auto c = parseColor(o.color))
            d.color = *c;
        if (o.description)
            d.description = o.description->left(Limits::kMaxNotesLength);
    }

    void addMarker(const ChartOperation &o)
    {
        const QString name = o.name.value_or(QString()).trimmed().left(Limits::kMaxNameLength);
        // Reuses the chart's own when one has the name: two "Risk" markers would split one
        // judgement across two legends.
        if (!name.isEmpty()) {
            const Res existing = h.resolveMarker(name);
            if (existing.ok() && m.findMarker(existing.id)) {
                if (o.markerKey)
                    h.bindMarker(*o.markerKey, existing.id);
                ++r.applied;
                return;
            }
        }
        if (m.markers.size() >= Limits::kMaxMarkers)
            return skip(QStringLiteral("addMarker: the chart already has the maximum of %1 markers").arg(Limits::kMaxMarkers));
        const MarkerKind kind = Markers::kindFromKey(o.markerKind.value_or(QString()).toLower())
                                    .value_or(o.levels && !o.levels->isEmpty() ? MarkerKind::Level : MarkerKind::Flag);
        const QUuid id = m.addMarker(kind, name);
        MarkerDefinition d = *m.findMarker(id);
        markerFields(o, d, QStringLiteral("addMarker '%1'").arg(d.name));
        m.updateMarker(d);
        if (o.markerKey)
            h.bindMarker(*o.markerKey, id);
        ++r.applied;
    }

    void updateMarker(const ChartOperation &o)
    {
        const auto id = markerRef(o, QStringLiteral("updateMarker"), true);
        if (!id)
            return;
        const QString ref = o.marker.value_or(o.ref.value_or(QString()));
        MarkerDefinition d = *m.findMarker(*id);
        const MarkerDefinition before = d;
        if (o.name && !o.name->trimmed().isEmpty())
            d.name = o.name->trimmed().left(Limits::kMaxNameLength);
        if (o.markerKind)
            if (const auto kind = Markers::kindFromKey(o.markerKind->toLower())) {
                d.kind = *kind;
                if (d.kind == MarkerKind::Level && d.levels.isEmpty())
                    d.levels = Markers::kDefaultLevels;
            }
        markerFields(o, d, QStringLiteral("updateMarker '%1'").arg(ref));
        if (d == before)
            return skip(QStringLiteral("updateMarker '%1': no recognized fields to apply").arg(ref));
        m.updateMarker(d);
        ++r.applied;
    }

    void deleteMarker(const ChartOperation &o)
    {
        const auto id = markerRef(o, QStringLiteral("deleteMarker"), true);
        if (!id)
            return;
        m.removeMarker(*id);
        ++r.applied;
    }

    // The lane a name or id means, or nothing with the reason reported.
    std::optional<QUuid> resolveSwimlane(const std::optional<QString> &lane, const QString &context)
    {
        const QString ref = lane.value_or(QString()).trimmed();
        if (const QUuid id(ref); !id.isNull() && m.findSwimlane(id))
            return id;
        QVector<QUuid> named;
        for (const Swimlane &l : m.swimlanes)
            if (l.name.trimmed().toLower() == ref.toLower())
                named.push_back(l.id);
        if (named.size() == 1)
            return named.first();
        r.problems << (ref.isEmpty()     ? QStringLiteral("%1: missing lane").arg(context)
                       : named.isEmpty() ? QStringLiteral("%1: no swimlane called '%2'").arg(context, ref)
                                         : QStringLiteral("%1: more than one swimlane is called '%2'; use its id").arg(context, ref));
        return std::nullopt;
    }

    void addSwimlane(const ChartOperation &o)
    {
        const QString name = o.name.value_or(QString()).trimmed().left(Limits::kMaxNameLength);
        if (std::any_of(m.swimlanes.cbegin(), m.swimlanes.cend(), [&](const Swimlane &l) { return l.name.toLower() == name.toLower(); }))
            return skip(QStringLiteral("addSwimlane: there's already one called '%1'").arg(name));
        if (m.swimlanes.size() >= Limits::kMaxSwimlanes)
            return skip(QStringLiteral("addSwimlane: the chart already has the maximum of %1").arg(Limits::kMaxSwimlanes));
        const auto id = m.addSwimlaneNamed(name, o.row ? std::optional(clamp(*o.row, 0, Limits::kMaxRow)) : std::nullopt,
                                           clamp(o.rows.value_or(Swimlane::kNewRows), 1, Swimlane::kMaxRows));
        if (!id)
            return skip(QStringLiteral("addSwimlane: some of those rows are in another swimlane already; two can't overlap"));
        if (const auto choice = colorChoice(o.color))
            m.setSwimlaneColor(*id, choice->first, choice->second.value_or(QColor()));
        ++r.applied;
    }

    void updateSwimlane(const ChartOperation &o)
    {
        const auto id = resolveSwimlane(o.lane, QStringLiteral("updateSwimlane"));
        if (!id) {
            ++r.skipped;
            return;
        }
        const ChartModel before = m;
        if (o.name)
            m.renameSwimlane(*id, o.name->left(Limits::kMaxNameLength));
        if (const auto choice = colorChoice(o.color))
            m.setSwimlaneColor(*id, choice->first, choice->second.value_or(QColor()));
        if (o.rows)
            m.resizeSwimlane(*id, clamp(*o.rows, 1, Swimlane::kMaxRows));
        if (o.position)
            m.moveSwimlane(*id, clamp(*o.position, 1, Limits::kMaxSwimlanes) - 1);
        if (m == before)
            return skip(QStringLiteral("updateSwimlane '%1': nothing to change").arg(o.lane.value_or(QString())));
        ++r.applied;
    }

    void deleteSwimlane(const ChartOperation &o)
    {
        const auto id = resolveSwimlane(o.lane, QStringLiteral("deleteSwimlane"));
        if (!id) {
            ++r.skipped;
            return;
        }
        m.removeSwimlane(*id);
        ++r.applied;
    }

    // Colours the chart by a rule, or stops (see ColorRule).
    void setColorRule(const ChartOperation &o)
    {
        QString name;
        for (const QChar c : o.rule.value_or(QString()))
            if (c.isLetter())
                name += c.toLower();
        std::optional<ColorRule> rule;
        if (name == QLatin1String("none") || name.isEmpty()) {
            rule.reset();
        } else if (name == QLatin1String("marker")) {
            const auto id = markerRef(o, QStringLiteral("setColorRule"), false);
            if (!id)
                return;
            rule = ColorRule{ColorRule::Kind::Marker, *id};
        } else {
            if (name == QLatin1String("critical"))
                name = QStringLiteral("criticalpath");
            for (ColorRule::Kind k : {ColorRule::Kind::Phase, ColorRule::Kind::Resource, ColorRule::Kind::Status,
                                      ColorRule::Kind::CriticalPath})
                if (ColorRule{k, {}}.key().toLower() == name)
                    rule = ColorRule{k, {}};
            if (!rule)
                return skip(QStringLiteral("setColorRule: no rule '%1'; the rules are phase, resource, status, criticalPath, marker, and none")
                                .arg(o.rule.value_or(QString())));
        }
        m.setColorRule(rule, o.restyle.value_or(false));
        ++r.applied;
    }

    // The title block, slide frame, and label defaults (see PageSettings). Each field given is
    // set; the rest are left as they are.
    // Replaces the chart's holidays; a date that doesn't read is reported and left out.
    void setHolidays(const ChartOperation &o)
    {
        if (!o.holidays)
            return skip(QStringLiteral("setHolidays: needs holidays, a list of {date, name}; an empty list clears them"));
        QVector<Holiday> list;
        for (const auto &[raw, name] : *o.holidays) {
            const QDate date = parseDate(raw);
            if (!date.isValid()) {
                r.problems << QStringLiteral("setHolidays: '%1' isn't a yyyy-MM-dd date, so it was left out").arg(raw);
                continue;
            }
            list.push_back({date, name.trimmed().left(Limits::kMaxNameLength)});
        }
        ChartModel updated = m;
        updated.setHolidays(list);
        if (updated.holidays == m.holidays)
            return skip(QStringLiteral("setHolidays: nothing to change"));
        m.holidays = updated.holidays;
        ++r.applied;
    }

    void setPage(const ChartOperation &o)
    {
        PageSettings page = m.page;
        auto invalid = [&](const QString &field, const QString &value, const QString &allowed) {
            r.problems << QStringLiteral("setPage: no %1 '%2'; use %3").arg(field, value, allowed);
        };
        if (o.showTitleBlock)
            page.showsTitleBlock = *o.showTitleBlock;
        if (o.title) {
            const QString trimmed = o.title->trimmed();
            page.title = trimmed.isEmpty() ? std::nullopt : std::optional<QString>(trimmed);
        }
        if (o.subtitle)
            page.subtitle = o.subtitle->trimmed();
        if (o.titleDate) {
            const QString raw = *o.titleDate;
            if (raw == TitleDates::key(TitleDate::None) || raw == TitleDates::key(TitleDate::Today)
                || raw == TitleDates::key(TitleDate::Fixed))
                page.date = TitleDates::fromKey(raw);
            else
                invalid(QStringLiteral("titleDate"), raw, QStringLiteral("none, today, or fixed"));
        }
        if (o.titleDateValue) {
            if (const QDate d = parseDate(*o.titleDateValue); d.isValid()) {
                page.fixedDate = d;
                // A date on its own means a fixed date.
                if (!o.titleDate)
                    page.date = TitleDate::Fixed;
            } else {
                invalid(QStringLiteral("titleDateValue"), *o.titleDateValue, QStringLiteral("yyyy-MM-dd"));
            }
        }
        if (o.slideFrame) {
            const QString raw = *o.slideFrame;
            if (raw == SlideFrames::key(SlideFrame::None) || raw == SlideFrames::key(SlideFrame::Widescreen)
                || raw == SlideFrames::key(SlideFrame::Standard))
                page.slideFrame = SlideFrames::fromKey(raw);
            else
                invalid(QStringLiteral("slideFrame"), raw, QStringLiteral("none, widescreen, or standard"));
        }
        if (o.labelPosition) {
            if (const auto p = LabelPositions::fromKey(*o.labelPosition))
                page.labelPosition = *p;
            else
                invalid(QStringLiteral("labelPosition"), *o.labelPosition, QStringLiteral("automatic, inside, beside, before, or hidden"));
        }
        if (o.showLabelColumn)
            page.showsLabelColumn = *o.showLabelColumn;
        if (o.labelColumnWidth && std::isfinite(*o.labelColumnWidth)) {
            if (*o.labelColumnWidth <= 0)
                page.labelColumnWidth.reset();
            else
                page.labelColumnWidth = PageSettings::clampLabelColumnWidth(*o.labelColumnWidth);
        }
        if (o.hideWeekends)
            page.hidesWeekends = *o.hideWeekends;
        if (o.weekLabels) {
            if (const auto w = WeekLabelsKeys::fromKey(*o.weekLabels))
                page.weekLabels = *w;
            else
                invalid(QStringLiteral("weekLabels"), *o.weekLabels, QStringLiteral("date or number"));
        }
        if (o.fiscalYearStart) {
            if (const int month = monthNumber(*o.fiscalYearStart); month > 0)
                page.fiscalYearStartMonth = month;
            else
                invalid(QStringLiteral("fiscalYearStart"), *o.fiscalYearStart, QStringLiteral("a month, 1 to 12 or its name"));
        }
        if (o.labelShowsDates)
            page.labelShowsDates = *o.labelShowsDates;
        if (o.labelShowsDuration)
            page.labelShowsDuration = *o.labelShowsDuration;
        if (o.labelShowsProgress)
            page.labelShowsProgress = *o.labelShowsProgress;
        if (page == m.page)
            return skip(QStringLiteral("setPage: nothing to change"));
        m.page = page;
        ++r.applied;
    }

    // A built-in theme, the current one adjusted, or both. Custom colours stay unless
    // `restyle` says otherwise.
    void setTheme(const ChartOperation &o)
    {
        ChartTheme theme = m.theme;
        if (o.theme) {
            // A saved theme named exactly (ignoring case) first, then a built-in. Built-ins
            // match on letters alone, so a saved "Classic 2" would otherwise read as Classic;
            // a saved name can never be a built-in's, so the order changes nothing else.
            std::optional<ChartTheme> chosen;
            for (const ChartTheme &t : savedThemes)
                if (t.name.compare(o.theme->trimmed(), Qt::CaseInsensitive) == 0) {
                    chosen = t;
                    break;
                }
            if (!chosen)
                chosen = ChartTheme::builtIn(*o.theme);
            if (!chosen) {
                QStringList names;
                for (const ChartTheme &t : ChartTheme::builtIn())
                    names << t.name;
                for (const ChartTheme &t : savedThemes)
                    names << t.name;
                return skip(QStringLiteral("setTheme: no theme named '%1'; the themes are %2").arg(*o.theme, names.join(QStringLiteral(", "))));
            }
            theme = *chosen;
        }
        if (o.themeSettings) {
            const ChartTheme before = theme;
            applyThemeSettings(*o.themeSettings, theme);
            if (!(theme == before))
                theme.isModified = true;
        }
        m.applyTheme(theme, o.restyle.value_or(false));
        ++r.applied;
    }

    void applyThemeSettings(const QJsonObject &s, ChartTheme &t)
    {
        auto color = [&](const QString &raw, const QString &field) -> std::optional<QColor> {
            if (const auto c = parseColor(raw))
                return c;
            r.problems << QStringLiteral("setTheme: %1 '%2' isn't a colour").arg(field, raw);
            return std::nullopt;
        };
        // A page colour, where "default" hands it back to the platform.
        auto pageColor = [&](const char *field, std::optional<QColor> &target) {
            const QJsonValue v = s.value(QLatin1String(field));
            if (!v.isString())
                return;
            if (v.toString().trimmed().toLower() == QLatin1String("default"))
                target.reset();
            else if (const auto c = color(v.toString(), QLatin1String(field)))
                target = *c;
        };
        auto number = [&](const char *field) -> std::optional<double> {
            const QJsonValue v = s.value(QLatin1String(field));
            return v.isDouble() && std::isfinite(v.toDouble()) ? std::optional(v.toDouble()) : std::nullopt;
        };
        auto choice = [&]<typename T>(const char *field, T &target, std::initializer_list<T> values) {
            const QJsonValue v = s.value(QLatin1String(field));
            if (!v.isString())
                return;
            if (const auto parsed = Themes::fromKey<T>(v.toString())) {
                target = *parsed;
                return;
            }
            QStringList names;
            for (T value : values)
                names << Themes::key(value);
            r.problems << QStringLiteral("setTheme: %1 '%2' should be one of %3").arg(QLatin1String(field), v.toString(), names.join(QStringLiteral(", ")));
        };
        const QJsonArray palette = s.value(QStringLiteral("palette")).toArray();
        for (int slot = 0; slot < std::min<int>(palette.size(), ChartTheme::kPaletteSize); ++slot)
            if (const auto c = color(palette[slot].toString(), QStringLiteral("palette")))
                t.palette[slot] = *c;
        const QJsonObject kinds = s.value(QStringLiteral("kindColors")).toObject();
        for (auto it = kinds.begin(); it != kinds.end(); ++it) {
            const auto kind = Kinds::fromKey(it.key());
            if (!kind) {
                r.problems << QStringLiteral("setTheme: kindColors names '%1', which isn't a kind").arg(it.key());
                continue;
            }
            if (const auto c = color(it.value().toString(), QStringLiteral("kindColors.") + it.key()))
                t.kindColors[*kind] = *c;
        }
        if (const QJsonValue font = s.value(QStringLiteral("font")); font.isString()) {
            const QString family = font.toString().trimmed();
            t.fontFamily = family.isEmpty() || family.toLower() == QLatin1String("system") ? std::nullopt : std::optional(family);
        }
        if (const auto v = number("textScale")) t.textScale = std::clamp(*v, 0.5, 2.0);
        if (const auto v = number("barHeight")) t.barHeight = std::clamp(*v, 0.4, 1.0);
        if (const auto v = number("linkWidth")) t.linkWidth = std::clamp(*v, 0.5, 4.0);
        if (const auto v = number("gridStrength")) t.gridStrength = std::clamp(*v, 0.0, 2.0);
        choice("barCorners", t.barCorners, {BarCorners::Square, BarCorners::Rounded, BarCorners::Pill});
        choice("progressStyle", t.progressStyle, {ProgressStyle::DarkenDone, ProgressStyle::LightenRemaining});
        choice("milestoneShape", t.milestoneShape, {MilestoneStyle::Triangle, MilestoneStyle::Diamond});
        choice("summaryStyle", t.summaryStyle, {SummaryStyle::Bracket, SummaryStyle::ThinBar});
        choice("linkCorners", t.linkCorners, {LinkCorners::Square, LinkCorners::Rounded});
        pageColor("linkColor", t.linkColor);
        pageColor("pageBackground", t.pageBackground);
        pageColor("gridColor", t.gridColor);
        pageColor("weekendColor", t.weekendColor);
        pageColor("headerBackground", t.headerBackground);
        pageColor("headerText", t.headerText);
        pageColor("todayLine", t.todayLine);
        pageColor("secondaryText", t.secondaryText);
    }

    void setMarker(const ChartOperation &o, bool set)
    {
        const QString label = set ? QStringLiteral("setMarker") : QStringLiteral("clearMarker");
        const auto markerID = markerRef(o, label, false);
        if (!markerID)
            return;
        const MarkerDefinition d = *m.findMarker(*markerID);
        const QStringList refs = o.items ? *o.items : (o.ref ? QStringList{*o.ref} : QStringList());
        if (refs.isEmpty())
            return skip(QStringLiteral("%1 '%2': missing ref or items").arg(label, d.name));
        std::optional<int> level;
        const QString note = o.note.value_or(QString()).trimmed();
        if (set) {
            if (note.isEmpty())
                return skip(QStringLiteral("setMarker '%1': a note saying why is required, so the reading can be checked; skipped").arg(d.name));
            if (d.kind == MarkerKind::Level) {
                if (o.level) {
                    level = resolveLevel(*o.level, d);
                    if (!level)
                        return skip(QStringLiteral("setMarker '%1': level '%2' isn't one of %3")
                                        .arg(d.name, *o.level, d.levels.join(QStringLiteral(" / "))));
                } else {
                    level = d.dropLevel;
                }
            }
        }
        QSet<QUuid> targets;
        for (const QString &ref : refs) {
            const Res res = h.resolve(ref);
            const GanttItem *it = res.ok() ? m.find(res.id) : nullptr;
            if (!it) {
                r.problems << describe(res, ref, label);
                continue;
            }
            if (!Markers::canCarry(it->kind)) {
                r.problems << QStringLiteral("%1 '%2': only tasks, milestones, and summaries carry markers").arg(label, ref);
                continue;
            }
            const MarkerValue *existing = nullptr;
            for (const MarkerValue &v : it->markers)
                if (v.markerID == *markerID)
                    existing = &v;
            if (existing && existing->setBy == MarkerSetter::Person && !o.overridePerson.value_or(false)) {
                r.problems << QStringLiteral("%1 '%2': the person set %3 there; left as it is. Say so in your reply, and only change it if they ask")
                                  .arg(label, it->name, d.describe(*existing));
                continue;
            }
            targets.insert(it->id);
        }
        const bool changed = set ? m.setMarker(*markerID, targets, level, note.left(Limits::kMaxNotesLength), MarkerSetter::Assistant)
                                 : m.clearMarker(*markerID, targets);
        if (changed || !targets.isEmpty())
            ++r.applied;
        else
            ++r.skipped;
    }

    std::optional<QUuid> resourceRef(const ChartOperation &o, const QString &label)
    {
        const std::optional<QString> ref = o.ref ? o.ref : o.resource;
        if (!ref) {
            skip(label + QStringLiteral(": missing ref"));
            return std::nullopt;
        }
        const Res res = h.resolveResource(*ref);
        if (!res.ok()) {
            skip(describe(res, *ref, label));
            return std::nullopt;
        }
        if (!m.findResource(res.id)) {
            skip(QStringLiteral("%1 '%2': resource no longer exists").arg(label, *ref));
            return std::nullopt;
        }
        return res.id;
    }

    void updateResource(const ChartOperation &o)
    {
        const auto id = resourceRef(o, QStringLiteral("updateResource"));
        if (!id)
            return;
        Resource *res = m.findResource(*id);
        const QString ref = o.ref ? *o.ref : *o.resource;
        bool changed = false;
        if (o.name && !o.name->trimmed().isEmpty()) {
            res->name = o.name->trimmed().left(Limits::kMaxNameLength);
            changed = true;
        }
        changed = resourceFields(o, *res, QStringLiteral("updateResource '%1'").arg(ref)) || changed;
        if (changed)
            ++r.applied;
        else
            skip(QStringLiteral("updateResource '%1': no recognized fields to apply").arg(ref));
    }

    void deleteResource(const ChartOperation &o)
    {
        const auto id = resourceRef(o, QStringLiteral("deleteResource"));
        if (!id)
            return;
        m.removeResource(*id);
        // Destructive: withdrawing a resource silently changes every effort-driven task it was on.
        ++r.destructiveCount;
        ++r.applied;
    }

    void allocate(const ChartOperation &o, bool on)
    {
        const QString label = on ? QStringLiteral("allocateResource") : QStringLiteral("deallocateResource");
        const std::optional<QString> itemRef = o.ref ? o.ref : o.to;
        if (!itemRef || !o.resource)
            return skip(label + QStringLiteral(": needs both a task (ref) and a resource"));
        const Res item = h.resolve(*itemRef), res = h.resolveResource(*o.resource);
        if (!item.ok())
            return skip(describe(item, *itemRef, label));
        if (!res.ok())
            return skip(describe(res, *o.resource, label));
        const GanttItem *it = m.find(item.id);
        if (!it)
            return skip(QStringLiteral("%1 '%2': item no longer exists").arg(label, *itemRef));
        if (!ChartModel::canAllocate(*it))
            return skip(QStringLiteral("%1 '%2': only a task can have resources allocated to it").arg(label, *itemRef));
        if (on) {
            if (it->resourceIDs.size() >= Limits::kMaxResourcesPerItem)
                return skip(QStringLiteral("allocateResource '%1': already at the limit of %2 resources").arg(*itemRef).arg(Limits::kMaxResourcesPerItem));
            if (it->resourceIDs.contains(res.id))
                return skip(QStringLiteral("allocateResource '%1'→'%2': already allocated").arg(*o.resource, *itemRef));
            m.allocate(res.id, item.id);
        } else {
            if (!it->resourceIDs.contains(res.id))
                return skip(QStringLiteral("deallocateResource '%1'→'%2': not allocated to that task").arg(*o.resource, *itemRef));
            m.deallocate(res.id, item.id);
        }
        ++r.applied;
    }

    // Replaces the chart with a CSV or MSPDI plan given inline, through the same command as
    // File ▸ Import. Every item it held counts toward the confirmation.
    void importChart(const ChartOperation &o)
    {
        if (!o.content || o.content->isEmpty())
            return skip(QStringLiteral("importChart: missing content"));
        if (o.content->size() > Limits::kMaxImportLength)
            return skip(QStringLiteral("importChart: content exceeds %1 characters").arg(Limits::kMaxImportLength));
        const QString fmt = o.format.value_or(QString()).trimmed().toLower();
        std::optional<Interchange::Format> format;
        if (fmt == QLatin1String("csv"))
            format = Interchange::Format::Csv;
        else if (fmt == QLatin1String("mspdi") || fmt == QLatin1String("xml") || fmt == QLatin1String("msproject")
                 || fmt == QLatin1String("ms project") || fmt == QLatin1String("microsoft project"))
            format = Interchange::Format::Mspdi;
        if (!format)
            return skip(QStringLiteral("importChart: unknown format '%1'; expected csv or mspdi").arg(o.format.value_or(QStringLiteral("nil"))));
        const Interchange::Result decoded = Interchange::decode(o.content->toUtf8(), *format);
        if (!decoded.chart)
            return skip(QStringLiteral("importChart: ") + decoded.error);
        const auto result = ChartCommand::importChart(*decoded.chart).run(m);
        if (!result)
            return skip(QStringLiteral("importChart: the imported plan is identical to the current chart"));
        r.destructiveCount += m.items.size();
        r.replacesChart = !m.items.isEmpty() || !m.resources.isEmpty();
        m = result->chart;
        h = HandleTable(m);
        for (const GanttItem &it : m.items)
            r.created.push_back(it.id);
        nextRow = 0;
        for (const GanttItem &it : m.items)
            nextRow = std::max(nextRow, it.row + 1);
        ++r.applied;
    }

    // Levelling, baselining, and layout tidying through ChartCommand. An "items" list naming
    // nothing skips the command rather than widening it to the whole chart. Distributing needs
    // its items named, and sorting and removing empty rows act on the whole chart, as the
    // menu's do.
    void command(const ChartOperation &o)
    {
        const QString label = operationName(o.op);
        const bool distributes = o.op == OperationKind::DistributeHorizontally || o.op == OperationKind::DistributeVertically;
        if (distributes && (!o.items || o.items->size() < 3))
            return skip(label + QStringLiteral(": needs three or more items in \"items\"; skipped"));
        std::optional<QSet<QUuid>> scope;
        if (o.items && o.op != OperationKind::SortRowsByStart && o.op != OperationKind::RemoveEmptyRows) {
            QSet<QUuid> ids;
            for (const QString &ref : *o.items) {
                const Res res = h.resolve(ref);
                if (!res.ok() || !m.find(res.id)) {
                    r.problems << describe(res, ref, label);
                    continue;
                }
                ids.insert(res.id);
            }
            if (ids.isEmpty())
                return skip(label + QStringLiteral(": none of the named items exist; skipped rather than applied to the whole chart"));
            scope = ids;
        }
        // A name picks out one of the chart's baselines; without one, it's the baseline
        // compared.
        const bool sets = o.op == OperationKind::SetBaseline, clears = o.op == OperationKind::ClearBaseline,
                   compares = o.op == OperationKind::CompareBaseline;
        const QString name = sets || clears || compares ? o.name.value_or(QString()).trimmed() : QString();
        const auto named = Baseline::named(m, name);
        if (compares && name.isEmpty())
            return skip(QStringLiteral("compareBaseline: missing name"));
        if ((clears || compares) && !name.isEmpty() && !named)
            return skip(QStringLiteral("%1: no baseline called '%2'").arg(label, name));
        if (clears && scope && named && !named->isCompared())
            return skip(QStringLiteral("clearBaseline: only the baseline compared can be cleared for some items; compare '%1' first").arg(named->name));
        if (sets && named)
            Baseline::compare(m, named->id); // updating one compares against it, as setting one always has
        else if (sets && !name.isEmpty() && Baseline::all(m).size() >= Limits::kMaxBaselines)
            return skip(QStringLiteral("setBaseline '%1': the chart already has the maximum of %2").arg(name).arg(Limits::kMaxBaselines));
        auto commandFor = [&]() -> ChartCommand {
            if (sets && !name.isEmpty() && !named)
                return ChartCommand::addBaseline(name, scope);
            if (compares)
                return ChartCommand::compareBaseline(named->id);
            if (clears && named && !scope)
                return ChartCommand::deleteBaseline(named->id);
            switch (o.op) {
            case OperationKind::LevelResources: return ChartCommand::level(scope);
            case OperationKind::SetBaseline: return ChartCommand::setBaseline(scope);
            case OperationKind::DistributeHorizontally: return ChartCommand::distributeHorizontally(scope.value_or(QSet<QUuid>()));
            case OperationKind::DistributeVertically: return ChartCommand::distributeVertically(scope.value_or(QSet<QUuid>()));
            case OperationKind::SortRowsByStart: return ChartCommand::sortRowsByStart();
            case OperationKind::RemoveEmptyRows: return ChartCommand::removeEmptyRows();
            default: return ChartCommand::clearBaseline(scope);
            }
        };
        const auto result = commandFor().run(m);
        if (!result) {
            switch (o.op) {
            case OperationKind::LevelResources:
                skip(QStringLiteral("levelResources: nothing needed moving; no allocated task in scope is double-booked or waiting on a free resource"));
                break;
            case OperationKind::SetBaseline:
                skip(QStringLiteral("setBaseline: nothing in scope can carry a baseline (only tasks, milestones, and summaries can)"));
                break;
            case OperationKind::CompareBaseline:
                skip(QStringLiteral("compareBaseline: the chart is already compared with '%1'").arg(name));
                break;
            case OperationKind::DistributeHorizontally:
                skip(QStringLiteral("distributeHorizontally: nothing moved; fewer than three of the items can move in time (summaries and separators can't), or they're already evenly spaced"));
                break;
            case OperationKind::DistributeVertically:
                skip(QStringLiteral("distributeVertically: nothing moved; fewer than three of the items have a row (time bars don't), or they're already evenly spaced"));
                break;
            case OperationKind::SortRowsByStart: skip(QStringLiteral("sortRowsByStart: the rows are already in start order")); break;
            case OperationKind::RemoveEmptyRows: skip(QStringLiteral("removeEmptyRows: there are no empty rows to remove")); break;
            default: skip(QStringLiteral("clearBaseline: nothing in scope has a baseline to clear")); break;
            }
            return;
        }
        m = result->chart;
        if (result->leveling && !result->leveling->unresolved.isEmpty())
            r.problems << QStringLiteral("levelResources: %1 task(s) are still double-booked; no free slot was found for them")
                              .arg(result->leveling->unresolved.size());
        ++r.applied;
    }

    void finish()
    {
        for (const PendingAllocation &p : allocations) {
            if (!m.find(p.item))
                continue;
            QVector<QUuid> resolved;
            for (const QString &ref : p.refs) {
                const Res res = h.resolveResource(ref);
                if (!res.ok()) {
                    r.problems << describe(res, ref, QStringLiteral("resources"));
                    continue;
                }
                if (!resolved.contains(res.id))
                    resolved.push_back(res.id);
            }
            // The field means "these are the resources on this task": anything not named goes.
            m.find(p.item)->resourceIDs.clear();
            for (int i = 0; i < std::min<int>(resolved.size(), Limits::kMaxResourcesPerItem); ++i)
                m.allocate(resolved[i], p.item);
        }
        for (const Pending &p : parents) {
            const Res res = h.resolve(p.parentRef);
            if (!res.ok()) {
                r.problems << describe(res, p.parentRef, QStringLiteral("parent"));
                continue;
            }
            if (!m.find(res.id) || !Scheduler::canNest(m, p.item, res.id)) {
                r.problems << QStringLiteral("parent '%1': would create a cycle, field ignored").arg(p.parentRef);
                continue;
            }
            Ops::setParent(m, p.item, res.id);
        }
        // Effort-driven spans, dependency floors, and summary rollups, before the commands
        // read them, and again after each one moves anything.
        Scheduler::normalize(m);
        for (const ChartOperation &o : commands) {
            command(o);
            Scheduler::normalize(m);
        }
        Ops::extendBounds(m);
        int maxRow = 0;
        for (const GanttItem &it : m.items)
            maxRow = std::max(maxRow, it.row);
        m.rowCount = std::max(m.rowCount, maxRow + 3);
    }
};

} // namespace

ApplyResult apply(const QVector<ChartOperation> &operations, const ChartModel &chart, const HandleTable &handles,
                  const QVector<ChartTheme> &savedThemes)
{
    const ChartProject project = ChartProject::make(chart);
    const ProjectApplyResult r = apply(operations, project, project.activeSheetID, {{project.activeSheetID, handles}}, savedThemes);
    return {r.project.activeChart(), r.report};
}

namespace {

// "$n", a key minted earlier in the batch, or a tab's exact name (case and surrounding
// space aside, and only when no other tab shares it).
Res resolveSheet(const QString &ref, const ChartProject &p, const QHash<QString, QUuid> &keys)
{
    const QString t = ref.trimmed();
    if (t.startsWith(QLatin1Char('$'))) {
        bool ok = false;
        const int n = t.mid(1).toInt(&ok);
        if (ok && n >= 1 && n <= p.sheets.size())
            return {p.sheets[n - 1].id};
    }
    if (keys.contains(t) && p.indexOf(keys.value(t)) >= 0)
        return {keys.value(t)};
    QVector<QUuid> matches;
    for (const ChartSheet &s : p.sheets)
        if (s.name.trimmed().toLower() == t.toLower())
            matches.push_back(s.id);
    if (matches.size() == 1)
        return {matches.first()};
    return {{}, matches.isEmpty() ? HandleTable::Error::Unknown : HandleTable::Error::Ambiguous};
}

QString describeSheet(const Res &r, const QString &ref, const QString &context)
{
    return r.error == HandleTable::Error::Ambiguous ? QStringLiteral("%1: ambiguous tab '%2' matches more than one tab").arg(context, ref)
                                                    : QStringLiteral("%1: unknown tab '%2'").arg(context, ref);
}

std::optional<QString> sheetName(const std::optional<QString> &raw)
{
    const QString t = raw.value_or(QString()).trimmed();
    return t.isEmpty() ? std::nullopt : std::optional(t.left(Limits::kMaxNameLength));
}

} // namespace

ProjectApplyResult apply(const QVector<ChartOperation> &operations, const ChartProject &input, const QUuid &sheetID,
                         const QHash<QUuid, HandleTable> &handles, const QVector<ChartTheme> &savedThemes)
{
    ApplyReport report;
    if (operations.size() > Limits::kMaxOperationsPerBatch) {
        report.problems << QStringLiteral("batch of %1 operations exceeds the limit of %2; no changes were applied")
                               .arg(operations.size())
                               .arg(Limits::kMaxOperationsPerBatch);
        report.skipped = operations.size();
        return {input, report};
    }
    ChartProject project = input;
    std::map<QUuid, std::unique_ptr<Run>> runs;
    QVector<QUuid> touched; // in first-touched order, so tabs finish in a stable order
    QHash<QString, QUuid> sheetKeys;
    auto run = [&](const QUuid &id) -> Run * {
        auto it = runs.find(id);
        if (it != runs.end())
            return it->second.get();
        const int i = project.indexOf(id);
        if (i < 0)
            return nullptr;
        touched.push_back(id);
        const HandleTable table = handles.contains(id) ? handles.value(id) : HandleTable(project.sheets[i].chart);
        Run *added = runs.emplace(id, std::make_unique<Run>(project.sheets[i].chart, table, report)).first->second.get();
        added->savedThemes = savedThemes;
        return added;
    };
    auto skip = [&](const QString &problem) {
        ++report.skipped;
        report.problems << problem;
    };
    // Adds or copies a tab, as the tab strip does, keeping the tab in front where it was.
    auto created = [&](const QUuid &id, const ChartOperation &o) {
        if (const auto name = sheetName(o.name))
            project.renameSheet(id, *name);
        if (o.sheetKey)
            sheetKeys.insert(*o.sheetKey, id);
        report.createdSheets.push_back(id);
        ++report.applied;
    };

    // The last tab a setTheme reached, and whether it restyled, for carrying the theme to the
    // other tabs while they're locked.
    std::optional<std::pair<QUuid, bool>> themed;
    std::optional<std::pair<QUuid, bool>> ruled;

    for (const ChartOperation &o : operations) {
        const QString label = operationName(o.op);
        if (o.op == OperationKind::AddSheet) {
            if (project.sheets.size() >= Limits::kMaxSheets) {
                skip(QStringLiteral("addSheet: the project already has the maximum of %1 tabs").arg(Limits::kMaxSheets));
                continue;
            }
            const QUuid active = project.activeSheetID;
            // After the conversation's tab, or after the last tab this batch added.
            project.activeSheetID = report.createdSheets.isEmpty() ? sheetID : report.createdSheets.last();
            const QUuid id = project.addSheet();
            project.activeSheetID = active;
            created(id, o);
            continue;
        }
        if (o.op == OperationKind::RenameSheet || o.op == OperationKind::DuplicateSheet) {
            if (!o.sheet) {
                skip(label + QStringLiteral(": missing sheet"));
                continue;
            }
            const Res target = resolveSheet(*o.sheet, project, sheetKeys);
            if (!target.ok()) {
                skip(describeSheet(target, *o.sheet, label));
                continue;
            }
            if (o.op == OperationKind::RenameSheet) {
                const auto name = sheetName(o.name);
                if (!name)
                    skip(QStringLiteral("renameSheet: missing name"));
                else if (project.renameSheet(target.id, *name))
                    ++report.applied;
                else
                    skip(QStringLiteral("renameSheet: the tab is already called '%1'").arg(*name));
                continue;
            }
            if (project.sheets.size() >= Limits::kMaxSheets) {
                skip(QStringLiteral("duplicateSheet: the project already has the maximum of %1 tabs").arg(Limits::kMaxSheets));
                continue;
            }
            // The copy is of the tab as this batch has it so far.
            if (auto it = runs.find(target.id); it != runs.end())
                project.sheets[project.indexOf(target.id)].chart = it->second->m;
            const QUuid active = project.activeSheetID;
            const auto copy = project.duplicateSheet(target.id);
            project.activeSheetID = active;
            if (copy)
                created(*copy, o);
            continue;
        }

        QUuid target = sheetID;
        if (o.sheet) {
            const Res res = resolveSheet(*o.sheet, project, sheetKeys);
            if (!res.ok()) {
                skip(describeSheet(res, *o.sheet, label));
                continue;
            }
            target = res.id;
        }
        Run *r = run(target);
        if (!r) {
            skip(label + QStringLiteral(": that tab no longer exists"));
            continue;
        }
        switch (o.op) {
        case OperationKind::AddItem: r->addItem(o); break;
        case OperationKind::UpdateItem: r->updateItem(o); break;
        case OperationKind::DeleteItem: r->deleteItem(o); break;
        case OperationKind::AddDependency: r->addDependency(o); break;
        case OperationKind::RemoveDependency: r->removeDependency(o); break;
        case OperationKind::SetProjectSpan: r->setProjectSpan(o); break;
        case OperationKind::AddResource: r->addResource(o); break;
        case OperationKind::UpdateResource: r->updateResource(o); break;
        case OperationKind::DeleteResource: r->deleteResource(o); break;
        case OperationKind::AllocateResource: r->allocate(o, true); break;
        case OperationKind::DeallocateResource: r->allocate(o, false); break;
        case OperationKind::AddMarker: r->addMarker(o); break;
        case OperationKind::UpdateMarker: r->updateMarker(o); break;
        case OperationKind::DeleteMarker: r->deleteMarker(o); break;
        case OperationKind::SetMarker: r->setMarker(o, true); break;
        case OperationKind::ClearMarker: r->setMarker(o, false); break;
        case OperationKind::SetTheme:
            r->setTheme(o);
            themed = std::make_pair(target, o.restyle.value_or(false));
            break;
        case OperationKind::SetColorRule:
            r->setColorRule(o);
            ruled = std::make_pair(target, o.restyle.value_or(false));
            break;
        case OperationKind::SetPage: r->setPage(o); break;
        case OperationKind::SetHolidays: r->setHolidays(o); break;
        case OperationKind::AddSwimlane: r->addSwimlane(o); break;
        case OperationKind::UpdateSwimlane: r->updateSwimlane(o); break;
        case OperationKind::DeleteSwimlane: r->deleteSwimlane(o); break;
        // Run after every other edit on the tab has landed, in the order given.
        case OperationKind::LevelResources:
        case OperationKind::SetBaseline:
        case OperationKind::ClearBaseline:
        case OperationKind::CompareBaseline:
        case OperationKind::DistributeHorizontally:
        case OperationKind::DistributeVertically:
        case OperationKind::SortRowsByStart:
        case OperationKind::RemoveEmptyRows: r->commands.push_back(o); break;
        case OperationKind::ImportChart:
            // First on its tab, since it replaces that tab's chart; into a tab this batch just
            // added, that's naturally so.
            if (!r->fresh)
                r->skip(QStringLiteral("importChart: must be the first operation on its tab, since it replaces the whole chart; skipped"));
            else
                r->importChart(o);
            break;
        default: break;
        }
        // A swimlane may have grown, moving what was beneath it down.
        if (!r->m.swimlanes.isEmpty())
            for (const GanttItem &it : std::as_const(r->m.items))
                r->nextRow = std::max(r->nextRow, it.row + 1);
        r->fresh = false;
    }

    for (const QUuid &id : touched) {
        Run *r = runs.at(id).get();
        r->finish();
        project.sheets[project.indexOf(id)].chart = r->m;
    }
    if (themed && project.themesLinked && project.indexOf(themed->first) >= 0) {
        const ChartTheme theme = project.sheets[project.indexOf(themed->first)].chart.theme;
        project.applyTheme(theme, themed->second, themed->first);
    }
    if (ruled && project.themesLinked && project.indexOf(ruled->first) >= 0) {
        const std::optional<ColorRule> rule = project.sheets[project.indexOf(ruled->first)].chart.colorRule;
        project.setColorRule(rule, ruled->second, ruled->first);
    }
    return {project, report};
}

} // namespace AI
