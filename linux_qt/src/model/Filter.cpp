#include "Filter.h"

#include "ChartModel.h"
#include "Folding.h"

#include <QJsonArray>
#include <algorithm>

namespace {

QString statusKey(ItemStatus s)
{
    switch (s) {
    case ItemStatus::Complete: return QStringLiteral("complete");
    case ItemStatus::OnTrack: return QStringLiteral("onTrack");
    case ItemStatus::Behind: return QStringLiteral("behind");
    case ItemStatus::NotStarted: return QStringLiteral("notStarted");
    }
    return {};
}

// The strings of an optional array, or none when it's something else.
std::optional<QStringList> strings(const QJsonValue &v)
{
    if (v.isUndefined() || v.isNull())
        return QStringList();
    if (!v.isArray())
        return std::nullopt;
    QStringList out;
    for (const QJsonValue &e : v.toArray()) {
        if (!e.isString())
            return std::nullopt;
        out << e.toString();
    }
    return out;
}

std::optional<QSet<QUuid>> ids(const QJsonValue &v)
{
    const auto list = strings(v);
    if (!list)
        return std::nullopt;
    QSet<QUuid> out;
    for (const QString &s : *list) {
        const QUuid id = QUuid::fromString(s);
        if (id.isNull())
            return std::nullopt;
        out.insert(id);
    }
    return out;
}

QJsonArray sorted(const QSet<QUuid> &ids)
{
    QStringList out;
    for (const QUuid &id : ids)
        out << id.toString(QUuid::WithoutBraces).toUpper();
    out.sort();
    return QJsonArray::fromStringList(out);
}

// Without case or accents.
QString plain(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_D))
        if (c.category() != QChar::Mark_NonSpacing)
            out += c;
    return out.toCaseFolded();
}

QHash<QUuid, const GanttItem *> indexed(const ChartModel &m)
{
    QHash<QUuid, const GanttItem *> index;
    for (const GanttItem &it : m.items)
        index.insert(it.id, &it);
    return index;
}

QSet<QUuid> itemIDs(const ChartModel &m)
{
    QSet<QUuid> out;
    for (const GanttItem &it : m.items)
        out.insert(it.id);
    return out;
}

} // namespace

std::optional<ChartFilter> ChartFilter::fromJson(const QJsonValue &v)
{
    if (!v.isObject())
        return std::nullopt;
    QJsonObject o = v.toObject();
    const QJsonValue text = o.take(QStringLiteral("text"));
    const auto resources = ids(o.take(QStringLiteral("resources"))), markers = ids(o.take(QStringLiteral("markers"))),
               also = ids(o.take(QStringLiteral("also")));
    const auto statuses = strings(o.take(QStringLiteral("statuses")));
    if (!(text.isUndefined() || text.isNull() || text.isString()) || !resources || !markers || !also || !statuses)
        return std::nullopt;
    ChartFilter f{text.toString(), *resources, *markers, {}, *also, o};
    // One a later build added is ignored.
    for (ItemStatus s : kItemStatuses)
        if (statuses->contains(statusKey(s)))
            f.statuses.insert(s);
    return f;
}

QJsonObject ChartFilter::toJson() const
{
    QJsonObject o = unknown;
    if (!text.isEmpty()) o[QStringLiteral("text")] = text;
    if (!resources.isEmpty()) o[QStringLiteral("resources")] = sorted(resources);
    if (!markers.isEmpty()) o[QStringLiteral("markers")] = sorted(markers);
    if (!statuses.isEmpty()) {
        QJsonArray keys;
        for (ItemStatus s : kItemStatuses)
            if (statuses.contains(s))
                keys.append(statusKey(s));
        o[QStringLiteral("statuses")] = keys;
    }
    if (!also.isEmpty()) o[QStringLiteral("also")] = sorted(also);
    return o;
}

namespace ChartFind {

namespace {

QVector<const GanttItem *> reading(const ChartModel &m)
{
    QVector<const GanttItem *> out;
    for (const GanttItem &it : m.items)
        out << &it;
    std::stable_sort(out.begin(), out.end(), [](const GanttItem *a, const GanttItem *b) {
        return a->row != b->row ? a->row < b->row : a->start < b->start;
    });
    return out;
}

// `text` is plain already.
bool has(const GanttItem &it, const QString &text) { return showsName(it) && plain(it.name).contains(text); }

} // namespace

bool showsName(const GanttItem &it) { return it.kind != ItemKind::Box && it.kind != ItemKind::Separator; }

bool matches(const GanttItem &it, const QString &text) { return has(it, plain(text)); }

QList<QUuid> matches(const QString &text, const ChartModel &m)
{
    const QString wanted = plain(text.trimmed());
    QList<QUuid> out;
    if (wanted.isEmpty())
        return out;
    for (const GanttItem *it : reading(m))
        if (has(*it, wanted))
            out << it->id;
    return out;
}

QUuid next(const QString &text, const ChartModel &m, const QUuid &current, bool backwards, bool orStay)
{
    const QList<QUuid> found = matches(text, m);
    if (found.isEmpty())
        return {};
    if (orStay && found.contains(current))
        return current;
    const QUuid round = backwards ? found.last() : found.first();
    const QVector<const GanttItem *> order = reading(m);
    const auto at = std::find_if(order.cbegin(), order.cend(), [&](const GanttItem *it) { return it->id == current; });
    if (at == order.cend())
        return round;
    const int step = backwards ? -1 : 1;
    for (qsizetype i = (at - order.cbegin()) + step; i >= 0 && i < order.size(); i += step)
        if (found.contains(order[i]->id))
            return order[i]->id;
    return round;
}

} // namespace ChartFind

QSet<QUuid> ChartModel::matching(const ChartFilter &f) const
{
    const QString text = f.text.trimmed();
    const QDate today = QDate::currentDate();
    QSet<QUuid> holding;
    if (!f.statuses.isEmpty())
        for (const GanttItem &it : items)
            holding.insert(it.parent);
    QSet<QUuid> out;
    for (const GanttItem &it : items) {
        if (!ChartFind::showsName(it) || (!text.isEmpty() && !ChartFind::matches(it, text)))
            continue;
        if (!f.resources.isEmpty()
            && std::none_of(it.resourceIDs.cbegin(), it.resourceIDs.cend(), [&](const QUuid &id) { return f.resources.contains(id); }))
            continue;
        if (!f.markers.isEmpty()
            && std::none_of(it.markers.cbegin(), it.markers.cend(), [&](const auto &v) { return f.markers.contains(v.markerID); }))
            continue;
        // A summary's progress is only what it holds has made.
        if (!f.statuses.isEmpty()
            && (!(Kinds::isConnectable(it.kind) || (it.kind == ItemKind::Summary && !holding.contains(it.id)))
                || !f.statuses.contains(ColorRules::status(*this, it, today))))
            continue;
        out.insert(it.id);
    }
    return out;
}

QSet<QUuid> ChartModel::shownBy(const ChartFilter &f) const
{
    const auto index = indexed(*this);
    QSet<QUuid> shown = matching(f);
    for (const QUuid &id : f.also)
        if (index.contains(id))
            shown.insert(id);
    // A note brings what it's glued to, which brings its other notes.
    for (const QSet<QUuid> found = shown; const QUuid &id : found)
        if (const QUuid anchor = index.value(id)->anchorItem; index.contains(anchor))
            shown.insert(anchor);
    for (const QSet<QUuid> found = shown; const QUuid &id : found)
        for (const GanttItem *p = index.value(index.value(id)->parent); p && !shown.contains(p->id); p = index.value(p->parent))
            shown.insert(p->id);
    for (const GanttItem &it : items)
        if (it.kind == ItemKind::TimeBar || (!it.anchorItem.isNull() && shown.contains(it.anchorItem)))
            shown.insert(it.id);
    return shown;
}

void ChartModel::keepInView(const ChartModel &previous)
{
    if (!isFiltered() || !previous.filter || !filter->asksTheSame(*previous.filter))
        return;
    const QSet<QUuid> known = itemIDs(previous), was = previous.matching(*previous.filter) | previous.filter->also;
    const QSet<QUuid> matches = matching(*filter);
    for (const GanttItem &it : std::as_const(items))
        if (!matches.contains(it.id) && (was.contains(it.id) || !known.contains(it.id)))
            filter->also.insert(it.id);
}

void ChartModel::settleFilter()
{
    if (!filter)
        return;
    QSet<QUuid> people, marks;
    for (const Resource &r : std::as_const(resources))
        people.insert(r.id);
    for (const MarkerDefinition &d : std::as_const(markers))
        marks.insert(d.id);
    filter->resources &= people;
    filter->markers &= marks;
    filter->also &= itemIDs(*this);
    // What a later build asks is kept, though this one can't ask it.
    if (filter->isEmpty() && filter->unknown.isEmpty())
        filter.reset();
}

void ChartModel::reveal(const QSet<QUuid> &ids)
{
    if (isFiltered()) {
        const Folding folding = Folding::compute(*this);
        for (const QUuid &id : ids)
            if (folding.isHidden(id))
                filter->also.insert(id);
        return;
    }
    // The outermost first: a note standing among the rows of one inside it is only then seen
    // to be hidden there too.
    while (true) {
        const Folding folding = Folding::compute(*this);
        QSet<QUuid> opening;
        for (const QUuid &id : ids)
            if (folding.hiddenIn.contains(id))
                opening.insert(folding.hiddenIn.value(id));
        if (opening.isEmpty())
            return;
        Ops::setCollapsed(*this, opening.values(), false);
    }
}
