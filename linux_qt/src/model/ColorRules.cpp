#include "ColorRules.h"

#include "ChartModel.h"
#include "ChartProject.h"
#include "CriticalPath.h"

#include <QSet>
#include <algorithm>
#include <cmath>

QString ColorRule::key() const
{
    switch (kind) {
    case Kind::Phase: return QStringLiteral("phase");
    case Kind::Resource: return QStringLiteral("resource");
    case Kind::Status: return QStringLiteral("status");
    case Kind::CriticalPath: return QStringLiteral("criticalPath");
    case Kind::Marker: return QStringLiteral("marker");
    }
    return {};
}

QString ColorRule::displayName() const
{
    switch (kind) {
    case Kind::Phase: return QStringLiteral("Phase");
    case Kind::Resource: return QStringLiteral("Resource");
    case Kind::Status: return QStringLiteral("Status");
    case Kind::CriticalPath: return QStringLiteral("Critical Path");
    case Kind::Marker: return QStringLiteral("Marker");
    }
    return {};
}

std::optional<ColorRule> ColorRule::fromJson(const QJsonObject &o)
{
    const QString k = o[QStringLiteral("kind")].toString();
    for (Kind kind : {Kind::Phase, Kind::Resource, Kind::Status, Kind::CriticalPath, Kind::Marker}) {
        ColorRule r{kind, {}};
        if (r.key() != k)
            continue;
        if (kind == Kind::Marker) {
            r.marker = QUuid::fromString(o[QStringLiteral("marker")].toString());
            if (r.marker.isNull())
                return std::nullopt;
        }
        return r;
    }
    return std::nullopt;
}

QJsonObject ColorRule::toJson() const
{
    QJsonObject o{{QStringLiteral("kind"), key()}};
    if (kind == Kind::Marker)
        o[QStringLiteral("marker")] = marker.toString(QUuid::WithoutBraces).toUpper();
    return o;
}

namespace ColorRules {

QString statusName(ItemStatus s)
{
    switch (s) {
    case ItemStatus::Complete: return QStringLiteral("Complete");
    case ItemStatus::OnTrack: return QStringLiteral("On Track");
    case ItemStatus::Behind: return QStringLiteral("Behind");
    case ItemStatus::NotStarted: return QStringLiteral("Not Started");
    }
    return {};
}

QColor statusColor(ItemStatus s, const ChartTheme &theme)
{
    switch (s) {
    case ItemStatus::Complete: return theme.statusColors.complete;
    case ItemStatus::OnTrack: return theme.statusColors.onTrack;
    case ItemStatus::Behind: return theme.statusColors.behind;
    case ItemStatus::NotStarted: return theme.statusColors.notStarted;
    }
    return {};
}

QColor page(const ChartTheme &theme) { return theme.pageBackground.value_or(QColor(Qt::white)); }

const GanttItem *phaseOf(const ChartModel &m, const GanttItem &it)
{
    const GanttItem *current = &it;
    QSet<QUuid> seen;
    while (!current->parent.isNull() && !seen.contains(current->parent)) {
        seen.insert(current->parent);
        const GanttItem *parent = m.find(current->parent);
        if (!parent)
            break;
        current = parent;
    }
    return current->kind == ItemKind::Summary && current->parent.isNull() ? current : nullptr;
}

ItemStatus status(const ChartModel &m, const GanttItem &it, const QDate &today)
{
    if (it.percentComplete >= 1)
        return ItemStatus::Complete;
    if (it.start > today)
        return ItemStatus::NotStarted;
    if (it.isRepeating()) {
        // Behind when an occurrence that's over isn't done.
        for (const GanttItem &one : m.occurrences(it))
            if (one.percentComplete < 1 && std::max(one.finish(), one.start.addDays(1)) <= today)
                return ItemStatus::Behind;
        return ItemStatus::OnTrack;
    }
    if (it.duration <= 0)
        return ItemStatus::Behind;
    const double reached = it.duration * it.percentComplete;
    return it.start.daysTo(today) > reached ? ItemStatus::Behind : ItemStatus::OnTrack;
}

void assignPhaseSlots(ChartModel &m)
{
    const int slotCount = ChartTheme::kPaletteSize - 1;
    QVector<int> phases;
    for (int i = 0; i < m.items.size(); ++i)
        if (m.items[i].kind == ItemKind::Summary && m.items[i].parent.isNull())
            phases.push_back(i);
    std::stable_sort(phases.begin(), phases.end(), [&](int a, int b) { return m.items[a].row < m.items[b].row; });
    QVector<int> counts(slotCount, 0);
    for (int i : phases)
        if (const auto slot = m.items[i].phaseSlot; slot && *slot >= 0 && *slot < slotCount)
            ++counts[*slot];
    for (int i : phases) {
        const auto slot = m.items[i].phaseSlot;
        if (slot && *slot >= 0 && *slot < slotCount)
            continue;
        const int chosen = int(std::min_element(counts.begin(), counts.end()) - counts.begin());
        m.items[i].phaseSlot = chosen;
        ++counts[chosen];
    }
}

std::optional<QColor> ruleColor(const ChartModel &m, const GanttItem &it, const ColorRule &rule,
                                const CriticalPathAnalysis *critical, const QDate &today)
{
    if (!Kinds::isSchedule(it.kind))
        return std::nullopt;
    const ChartTheme &theme = m.theme;
    switch (rule.kind) {
    case ColorRule::Kind::Phase: {
        const GanttItem *phase = phaseOf(m, it);
        if (!phase || !phase->phaseSlot || *phase->phaseSlot < 0 || *phase->phaseSlot >= theme.palette.size())
            return std::nullopt;
        return theme.palette[*phase->phaseSlot];
    }
    case ColorRule::Kind::Resource:
        if (it.kind != ItemKind::Task || it.resourceIDs.isEmpty())
            return std::nullopt;
        if (const Resource *r = m.findResource(it.resourceIDs.first()))
            return r->color;
        return std::nullopt;
    case ColorRule::Kind::Status: return statusColor(status(m, it, today), theme);
    case ColorRule::Kind::CriticalPath:
        if (critical && critical->isCritical(it.id))
            return CriticalPathAnalysis::highlightColor();
        return Themes::mixed(theme.kindColor(it.kind), page(theme), kMutedShare);
    case ColorRule::Kind::Marker: {
        const MarkerDefinition *d = m.findMarker(rule.marker);
        if (!d)
            return std::nullopt;
        for (const MarkerValue &v : it.markers)
            if (v.markerID == rule.marker)
                return Themes::mixed(d->color, page(theme), markerShare(d->intensity(v)));
        return std::nullopt;
    }
    }
    return std::nullopt;
}

bool isColoredByRule(const ChartModel &m, const GanttItem &it)
{
    if (!m.colorRule || it.themeColor.source != ThemeColor::Source::KindDefault)
        return false;
    const CriticalPathAnalysis critical = m.colorRule->kind == ColorRule::Kind::CriticalPath
                                            ? CriticalPathAnalysis::compute(m) : CriticalPathAnalysis();
    return ruleColor(m, it, *m.colorRule, &critical, QDate::currentDate()).has_value();
}

std::optional<Legend> legend(const ChartModel &m)
{
    if (!m.colorRule)
        return std::nullopt;
    const ChartTheme &theme = m.theme;
    switch (m.colorRule->kind) {
    case ColorRule::Kind::Phase: return std::nullopt;
    case ColorRule::Kind::Status: {
        Legend l{QStringLiteral("Status"), {}};
        for (ItemStatus s : {ItemStatus::Complete, ItemStatus::OnTrack, ItemStatus::Behind, ItemStatus::NotStarted})
            l.entries.push_back({statusColor(s, theme), statusName(s)});
        return l;
    }
    case ColorRule::Kind::CriticalPath:
        return Legend{QStringLiteral("Critical path"),
                      {{CriticalPathAnalysis::highlightColor(), QStringLiteral("Critical")},
                       {Themes::mixed(theme.kindColor(ItemKind::Task), page(theme), kMutedShare), QStringLiteral("Not critical")}}};
    case ColorRule::Kind::Resource: {
        QSet<QUuid> used;
        for (const GanttItem &it : m.items)
            if (it.kind == ItemKind::Task && !it.resourceIDs.isEmpty())
                used.insert(it.resourceIDs.first());
        Legend l{QStringLiteral("Resource"), {}};
        for (const Resource &r : m.resources)
            if (used.contains(r.id))
                l.entries.push_back({r.color, r.name});
        return l.entries.isEmpty() ? std::nullopt : std::optional(l);
    }
    case ColorRule::Kind::Marker: {
        const MarkerDefinition *d = m.findMarker(m.colorRule->marker);
        if (!d)
            return std::nullopt;
        Legend l{d->name, {}};
        if (d->kind == MarkerKind::Level) {
            for (int level = 0; level < d->levels.size(); ++level) {
                MarkerValue v;
                v.markerID = d->id;
                v.level = level;
                l.entries.push_back({Themes::mixed(d->color, page(theme), markerShare(d->intensity(v))), d->levels[level]});
            }
        } else {
            l.entries.push_back({d->color, QStringLiteral("On")});
        }
        return l;
    }
    }
    return std::nullopt;
}

} // namespace ColorRules

// ---------------------------------------------------------------------------------------
// ChartModel and ChartProject

qint64 ColorRules::msUntilNextMidnight(const QDateTime &now)
{
    const QDateTime midnight(now.date().addDays(1), QTime(0, 0)); // local time, as `now` is
    return now.msecsTo(midnight) + 1000;
}

void ChartModel::resolveThemeColors(const QDate &today)
{
    if (colorRule && colorRule->kind == ColorRule::Kind::Phase)
        ColorRules::assignPhaseSlots(*this);
    const CriticalPathAnalysis critical = colorRule && colorRule->kind == ColorRule::Kind::CriticalPath
                                            ? CriticalPathAnalysis::compute(*this) : CriticalPathAnalysis();
    for (GanttItem &it : items) {
        std::optional<QColor> c = theme.color(it.themeColor, it.kind);
        if (!c)
            continue;
        if (it.themeColor.source == ThemeColor::Source::KindDefault && colorRule)
            if (const auto ruled = ColorRules::ruleColor(*this, it, *colorRule, &critical, today)) {
                // Opaque: the item's own opacity is kept separately, as with any fill.
                c = *ruled;
                c->setAlphaF(1);
            }
        if (*c != it.color)
            it.color = *c;
    }
}

void ChartModel::setColorRule(const std::optional<ColorRule> &rule, bool restyleCustom)
{
    colorRule = rule;
    if (restyleCustom)
        for (GanttItem &it : items)
            if (Kinds::isSchedule(it.kind))
                it.themeColor = ThemeColor::kindDefault();
    resolveThemeColors();
}

void ChartProject::setColorRule(const std::optional<ColorRule> &rule, bool restyleCustom, const QUuid &id)
{
    for (ChartSheet &sheet : sheets) {
        if (!themesLinked && sheet.id != id)
            continue;
        // A marker belongs to one chart, so another tab can't be coloured by it.
        if (rule && rule->kind == ColorRule::Kind::Marker && !sheet.chart.findMarker(rule->marker))
            continue;
        sheet.chart.setColorRule(rule, restyleCustom);
    }
}
