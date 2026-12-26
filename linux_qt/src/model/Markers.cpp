#include "Markers.h"

#include "ChartModel.h"

#include <algorithm>

std::optional<int> MarkerDefinition::clampedLevel(std::optional<int> level) const
{
    if (kind != MarkerKind::Level || levels.isEmpty())
        return std::nullopt;
    return std::clamp(level.value_or(dropLevel), 0, int(levels.size()) - 1);
}

double MarkerDefinition::intensity(const MarkerValue &value) const
{
    if (kind != MarkerKind::Level || levels.size() < 2 || !value.level)
        return 1;
    return double(*value.level) / double(levels.size() - 1);
}

QString MarkerDefinition::describe(const MarkerValue &value) const
{
    if (kind != MarkerKind::Level || !value.level || *value.level < 0 || *value.level >= levels.size())
        return name;
    return name + QStringLiteral(": ") + levels[*value.level];
}

QString AppliedMarker::tooltip() const
{
    QString text = definition.describe(value);
    if (!value.note.isEmpty())
        text += QLatin1Char('\n') + value.note;
    if (value.setBy == MarkerSetter::Assistant)
        text += QStringLiteral("\nSet by the assistant");
    return text;
}

namespace Markers {

namespace {
struct GlyphInfo {
    MarkerGlyph glyph;
    const char *key;
    const char *name;
};
const GlyphInfo kGlyphs[] = {
    {MarkerGlyph::Flag, "flag", "Flag"},         {MarkerGlyph::Warning, "warning", "Warning"},
    {MarkerGlyph::Bolt, "bolt", "Bolt"},         {MarkerGlyph::Star, "star", "Star"},
    {MarkerGlyph::Beaker, "beaker", "Beaker"},   {MarkerGlyph::Clock, "clock", "Clock"},
    {MarkerGlyph::Check, "check", "Check"},      {MarkerGlyph::Cross, "cross", "Cross"},
    {MarkerGlyph::Question, "question", "Question"}, {MarkerGlyph::Hourglass, "hourglass", "Hourglass"},
    {MarkerGlyph::Diamond, "diamond", "Diamond"}, {MarkerGlyph::Dot, "dot", "Dot"},
};
} // namespace

QString kindKey(MarkerKind kind) { return kind == MarkerKind::Flag ? QStringLiteral("flag") : QStringLiteral("level"); }

std::optional<MarkerKind> kindFromKey(const QString &key)
{
    if (key == QLatin1String("flag"))
        return MarkerKind::Flag;
    if (key == QLatin1String("level"))
        return MarkerKind::Level;
    return std::nullopt;
}

QString kindName(MarkerKind kind) { return kind == MarkerKind::Flag ? QStringLiteral("Flag") : QStringLiteral("Level"); }

QString glyphKey(MarkerGlyph glyph)
{
    for (const GlyphInfo &g : kGlyphs)
        if (g.glyph == glyph)
            return QString::fromLatin1(g.key);
    return QStringLiteral("flag");
}

std::optional<MarkerGlyph> glyphFromKey(const QString &key)
{
    for (const GlyphInfo &g : kGlyphs)
        if (key == QLatin1String(g.key))
            return g.glyph;
    return std::nullopt;
}

QString glyphName(MarkerGlyph glyph)
{
    for (const GlyphInfo &g : kGlyphs)
        if (g.glyph == glyph)
            return QString::fromLatin1(g.name);
    return {};
}

const QVector<MarkerGlyph> &allGlyphs()
{
    static const QVector<MarkerGlyph> all = [] {
        QVector<MarkerGlyph> v;
        for (const GlyphInfo &g : kGlyphs)
            v.push_back(g.glyph);
        return v;
    }();
    return all;
}

QString setterKey(MarkerSetter setter) { return setter == MarkerSetter::Assistant ? QStringLiteral("assistant") : QStringLiteral("person"); }
MarkerSetter setterFromKey(const QString &key) { return key == QLatin1String("assistant") ? MarkerSetter::Assistant : MarkerSetter::Person; }

QColor paletteColor(int index)
{
    static const QColor palette[] = {
        QColor::fromRgbF(1.0, 0.5843, 0.0),       QColor::fromRgbF(1.0, 0.2314, 0.1882),
        QColor::fromRgbF(0.6863, 0.3216, 0.8706), QColor::fromRgbF(0.2039, 0.7804, 0.3490),
        QColor::fromRgbF(0.0, 0.4784, 1.0),       QColor::fromRgbF(0.6353, 0.5176, 0.3686),
    };
    return palette[((index % 6) + 6) % 6];
}

MarkerDefinition make(MarkerKind kind, const QString &name, int paletteIndex)
{
    MarkerDefinition d;
    d.id = QUuid::createUuid();
    d.name = name;
    d.kind = kind;
    d.levels = kind == MarkerKind::Level ? kDefaultLevels : QStringList();
    d.dropLevel = int(d.levels.size()) / 2;
    d.glyph = kind == MarkerKind::Flag ? MarkerGlyph::Flag : MarkerGlyph::Bolt;
    d.color = paletteColor(paletteIndex);
    return d;
}

} // namespace Markers

// ---------------------------------------------------------------------------------------
// ChartModel's marker operations, as the Mac's.

const MarkerDefinition *ChartModel::findMarker(const QUuid &id) const
{
    for (const MarkerDefinition &m : markers)
        if (m.id == id)
            return &m;
    return nullptr;
}

QVector<AppliedMarker> ChartModel::appliedMarkers(const GanttItem &it) const
{
    QVector<AppliedMarker> out;
    for (const MarkerDefinition &d : markers)
        for (const MarkerValue &v : it.markers)
            if (v.markerID == d.id)
                out.push_back({d, v});
    return out;
}

QVector<MarkerDefinition> ChartModel::markersInUse() const
{
    QSet<QUuid> used;
    for (const GanttItem &it : items)
        for (const MarkerValue &v : it.markers)
            used.insert(v.markerID);
    QVector<MarkerDefinition> out;
    for (const MarkerDefinition &d : markers)
        if (used.contains(d.id))
            out.push_back(d);
    return out;
}

QUuid ChartModel::addMarker(MarkerKind kind, const QString &name)
{
    const QString base = name.isEmpty() ? Markers::kindName(kind) : name;
    QString candidate = base;
    for (int suffix = 1;; ++suffix) {
        const bool taken = std::any_of(markers.cbegin(), markers.cend(), [&](const MarkerDefinition &m) { return m.name == candidate; });
        if (!taken)
            break;
        candidate = base + QLatin1Char('-') + QString::number(suffix);
    }
    const MarkerDefinition d = Markers::make(kind, candidate, int(markers.size()));
    markers.push_back(d);
    return d.id;
}

void ChartModel::updateMarker(MarkerDefinition d)
{
    auto at = std::find_if(markers.begin(), markers.end(), [&](const MarkerDefinition &m) { return m.id == d.id; });
    if (at == markers.end())
        return;
    if (d.kind == MarkerKind::Level) {
        if (d.levels.size() < Markers::kMinLevels)
            d.levels = Markers::kDefaultLevels;
        while (d.levels.size() > Markers::kMaxLevels)
            d.levels.removeLast();
        d.dropLevel = std::clamp(d.dropLevel, 0, int(d.levels.size()) - 1);
    } else {
        d.levels.clear();
        d.dropLevel = 0;
    }
    d.source = at->source;
    *at = d;
    for (GanttItem &it : items)
        for (MarkerValue &v : it.markers)
            if (v.markerID == d.id)
                v.level = d.clampedLevel(v.level);
}

void ChartModel::removeMarker(const QUuid &id)
{
    markers.erase(std::remove_if(markers.begin(), markers.end(), [&](const MarkerDefinition &m) { return m.id == id; }), markers.end());
    for (GanttItem &it : items)
        it.markers.erase(std::remove_if(it.markers.begin(), it.markers.end(), [&](const MarkerValue &v) { return v.markerID == id; }),
                         it.markers.end());
}

bool ChartModel::setMarker(const QUuid &markerID, const QSet<QUuid> &itemIDs, std::optional<int> level,
                           std::optional<QString> note, MarkerSetter setBy)
{
    const MarkerDefinition *d = findMarker(markerID);
    if (!d)
        return false;
    bool changed = false;
    for (GanttItem &it : items) {
        if (!itemIDs.contains(it.id) || !Markers::canCarry(it.kind))
            continue;
        auto existing = std::find_if(it.markers.begin(), it.markers.end(), [&](const MarkerValue &v) { return v.markerID == markerID; });
        MarkerValue value;
        value.markerID = markerID;
        value.level = d->clampedLevel(level ? level : (existing != it.markers.end() ? existing->level : std::nullopt));
        value.note = note ? *note : (existing != it.markers.end() ? existing->note : QString());
        value.setBy = setBy;
        if (existing != it.markers.end()) {
            if (!(*existing == value)) {
                *existing = value;
                changed = true;
            }
        } else {
            it.markers.push_back(value);
            changed = true;
        }
    }
    return changed;
}

bool ChartModel::clearMarker(const QUuid &markerID, const QSet<QUuid> &itemIDs)
{
    bool changed = false;
    for (GanttItem &it : items) {
        if (!itemIDs.contains(it.id))
            continue;
        const auto before = it.markers.size();
        it.markers.erase(std::remove_if(it.markers.begin(), it.markers.end(), [&](const MarkerValue &v) { return v.markerID == markerID; }),
                         it.markers.end());
        changed |= it.markers.size() != before;
    }
    return changed;
}
