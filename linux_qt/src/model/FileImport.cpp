#include "FileImport.h"

#include "ChartCommand.h"
#include "Landing.h"
#include "Scheduler.h"

#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>
#include <cmath>

namespace FileImport {

using namespace Interchange::Fields;
using External::Outcome;
using Interchange::ImportedPlan;

namespace {

const QString kSheet = QStringLiteral("sheet");
const QString kGuessed = QStringLiteral("guessed");
const QString kMarker = QStringLiteral("marker:"), kNote = QStringLiteral("note:");
const QJsonValue kNull = QJsonValue(QJsonValue::Null);

bool sameName(const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) == 0; }

QString keyOf(const GanttItem &it, const QUuid &connection)
{
    return it.external && it.external->connection == connection && it.external->kind == kRowKind ? it.external->id : QString();
}

// A field nobody gave a value is null on both sides, so that nothing and nothing agree.
QJsonValue at(const QJsonObject &o, const QString &field) { return o.contains(field) ? o.value(field) : kNull; }

void put(QJsonObject &o, const QString &field, const QJsonObject &from)
{
    if (from.contains(field))
        o[field] = from.value(field);
    else
        o.remove(field);
}

// A value the chart shows in place of the file's, which may be null: that it shows nothing.
// `Undefined` for none.
QJsonValue guessOf(const ExternalRef &ref, const QString &field) { return ref.synced.value(kGuessed).toObject().value(field); }
void setGuess(ExternalRef &ref, const QString &field, const QJsonValue &value)
{
    QJsonObject all = ref.synced.value(kGuessed).toObject();
    if (value.isUndefined())
        all.remove(field);
    else
        all[field] = value;
    if (all.isEmpty())
        ref.synced.remove(kGuessed);
    else
        ref.synced[kGuessed] = all;
}

QJsonValue dayValue(const QDate &d) { return d.toString(Qt::ISODate); }
QDate dayOf(const QJsonValue &v) { return QDate::fromString(v.toString(), Qt::ISODate); }

// What the file says something about, by the names it's agreed under.
QStringList fieldsOf(const ImportedPlan &plan)
{
    QStringList out;
    for (const QString &f : kAll)
        if (!plan.source.columns || plan.source.columns->contains(f))
            out << f;
    for (const Interchange::Marker &m : plan.source.markers) {
        out << kMarker + m.name;
        if (!plan.source.noteColumns || plan.source.noteColumns->contains(m.name.toLower()))
            out << kNote + m.name;
    }
    return out;
}

// Whether the chart works a field out for itself.
bool isDerived(const QString &field, ItemKind kind, const GanttItem &it)
{
    if (field == kStart || field == kComplete || field == kResources || field == kWork)
        return kind == ItemKind::Summary;
    return field == kFinish && (kind == ItemKind::Summary || (it.isEffortDriven() && it.kind == kind));
}

// What the chart shows, once settled, wherever that isn't what the file gave: a start moved off a
// day nobody works, say. All of it is the chart's doing, so none of it counts later as somebody's
// change.
void recordGuesses(const QStringList &fields, const QUuid &id, const QUuid &connection, ChartModel &m)
{
    GanttItem *it = m.find(id);
    if (!it || !it->external)
        return;
    const QJsonObject shown = values(*it, m, [&](const GanttItem &each) { return keyOf(each, connection); });
    for (const QString &field : fields) {
        const bool isAsGiven = isDerived(field, it->kind, *it) || at(shown, field) == at(it->external->synced, field);
        setGuess(*it->external, field, isAsGiven ? QJsonValue(QJsonValue::Undefined) : at(shown, field));
    }
}

void describe(Connection &c, const ImportedPlan &plan, const QString &fileName, const QDateTime &now)
{
    c.name = fileName;
    if (plan.source.sheet.isEmpty())
        c.options.remove(kSheet);
    else
        c.options[kSheet] = plan.source.sheet;
    c.lastRefreshed = QDateTime::fromSecsSinceEpoch(now.toSecsSinceEpoch(), QTimeZone::UTC);
}

// The chart's resource by the name one has in the file, added if there's none.
QUuid resource(const QUuid &id, const ChartModel &source, ChartModel &m)
{
    const Resource *theirs = source.findResource(id);
    if (!theirs)
        return {};
    for (const Resource &r : std::as_const(m.resources))
        if (sameName(r.name, theirs->name))
            return r.id;
    Resource added = *theirs;
    added.color = Resource::paletteColor(int(m.resources.size()));
    m.resources.push_back(added);
    return added.id;
}

QVector<QUuid> resources(const GanttItem &row, const ChartModel &source, ChartModel &m)
{
    QVector<QUuid> out;
    for (const QUuid &id : row.resourceIDs)
        if (const QUuid mine = resource(id, source, m); !mine.isNull())
            out.push_back(mine);
    return out;
}

std::optional<MarkerValue> marker(MarkerValue value, const ChartModel &source, ChartModel &m)
{
    const MarkerDefinition *theirs = source.findMarker(value.markerID);
    if (!theirs)
        return std::nullopt;
    const auto known = std::find_if(m.markers.cbegin(), m.markers.cend(), [&](const MarkerDefinition &d) { return sameName(d.name, theirs->name); });
    if (known == m.markers.cend()) {
        m.markers.push_back(*theirs);
        return value;
    }
    value.markerID = known->id;
    if (known->kind != MarkerKind::Level) {
        value.level.reset();
        return value;
    }
    // A level this marker doesn't have is dropped, not guessed at.
    const QString level = value.level ? theirs->levels.value(*value.level) : QString();
    for (int i = 0; i < known->levels.size() && !level.isEmpty(); ++i)
        if (sameName(known->levels[i], level)) {
            value.level = i;
            return value;
        }
    return std::nullopt;
}

std::optional<MarkerValue> valueNamed(const QString &name, const GanttItem &it, const ChartModel &m)
{
    for (const MarkerValue &v : it.markers)
        if (const MarkerDefinition *d = m.findMarker(v.markerID); d && sameName(d->name, name))
            return v;
    return std::nullopt;
}

struct Taking {
    QUuid item;
    const GanttItem *row;
    QStringList fields;
    QJsonObject theirs;
};

// Makes the item say what the row does, in the fields taken, but for where it is and what it
// follows.
void apply(const Taking &t, const ImportedPlan &plan, ChartModel &m)
{
    auto has = [&](const QString &f) { return t.fields.contains(f); };
    const GanttItem &row = *t.row;
    // Worked out first, since a resource or marker it adds is the chart's, not the item's.
    const QVector<QUuid> people = has(kResources) ? resources(row, plan.chart, m) : QVector<QUuid>();
    const bool isEmpty = m.childrenOf(t.item).isEmpty();
    GanttItem &it = *m.find(t.item);
    if (has(kKind) && row.kind != ItemKind::Summary && isEmpty) {
        Landing::become(it, row.kind);
        it.isCollapsed = false;
    }
    if (has(kName))
        it.name = row.name;
    if (has(kNotes))
        it.notes = row.notes;
    if (has(kComplete))
        it.percentComplete = row.percentComplete;
    if (has(kDeadline))
        it.deadline = row.deadline;
    if (has(kRepeats))
        it.recurrence = row.recurrence;
    if (has(kWork))
        it.allocatedHours = row.allocatedHours;
    if (has(kResources))
        it.resourceIDs = people;
    if (has(kBaselineStart))
        it.baselineStart = row.baselineStart;
    if (has(kBaselineFinish))
        it.baselineFinish = row.baselineFinish;
    // Half a baseline is none: the file's other end completes it.
    if (it.baselineStart.has_value() != it.baselineFinish.has_value()) {
        it.baselineStart = row.baselineStart;
        it.baselineFinish = row.baselineFinish;
    }
    // A marker and its note are one thing on the chart.
    QStringList named;
    for (const QString &f : t.fields)
        for (const QString &prefix : {kMarker, kNote})
            if (f.startsWith(prefix) && !named.contains(f.mid(prefix.size())))
                named << f.mid(prefix.size());
    for (const QString &name : std::as_const(named)) {
        const auto was = valueNamed(name, it, m), now = valueNamed(name, row, plan.chart);
        std::optional<MarkerValue> value = was;
        if (has(kMarker + name))
            value = now ? marker(*now, plan.chart, m) : std::nullopt;
        if (value) {
            const auto &noted = has(kNote + name) ? now : was;
            value->note = noted ? noted->note : QString();
        }
        it.markers.removeIf([&](const MarkerValue &v) { return (was && v.markerID == was->markerID) || (value && v.markerID == value->markerID); });
        if (value)
            it.markers.push_back(*value);
    }

    if (it.kind == ItemKind::Summary)
        return;
    if (!has(kStart) && !has(kFinish) && !has(kKind)) {
        // The dates are what's agreed; who does it doesn't change them.
        if (has(kResources))
            Landing::setSpan(m, it, it.start, Landing::lastDay(it));
        return;
    }
    QDate start = has(kStart) ? dayOf(t.theirs.value(kStart)) : QDate();
    QDate finish = has(kFinish) ? dayOf(t.theirs.value(kFinish)) : QDate();
    if (!start.isValid())
        start = finish.isValid() ? std::min(finish, it.start) : it.start;
    finish = std::max(start, finish.isValid() ? finish : Landing::lastDay(it));
    if (it.kind == ItemKind::Milestone) {
        it.start = start;
        it.duration = 0;
    } else {
        Landing::setSpan(m, it, start, finish);
    }
}

} // namespace

const Connection *connectionOn(const ChartProject &p, const QUuid &sheet)
{
    const int index = p.indexOf(sheet);
    if (index < 0)
        return nullptr;
    QHash<QUuid, int> counts;
    for (const GanttItem &it : p.sheets[index].chart.items)
        if (it.external && it.external->kind == kRowKind)
            ++counts[it.external->connection];
    const Connection *most = nullptr;
    for (const Connection &c : p.connections)
        if (c.kind == kFileKind && counts.value(c.id) > (most ? counts.value(most->id) : 0))
            most = &c;
    return most;
}

QString sheetName(const Connection &c) { return c.options.value(kSheet).toString(); }

QUuid replace(ChartProject &p, const QUuid &sheet, const ImportedPlan &plan, const QString &fileName, const QDateTime &now)
{
    const int index = p.indexOf(sheet);
    if (index < 0)
        return {};
    const ChartModel &old = p.sheets[index].chart;
    const auto run = ChartCommand::importChart(plan.chart).run(old);
    ChartModel chart = run ? run->chart : old;
    Landing::settle(chart);
    std::optional<Connection> made;
    if (!plan.keys.isEmpty()) {
        made.emplace();
        made->id = QUuid::createUuid();
        made->kind = kFileKind;
        describe(*made, plan, fileName, now);
        const auto fileKey = [&](const GanttItem &it) { return plan.keys.value(it.id); };
        for (const GanttItem &row : plan.chart.items) {
            GanttItem *it = plan.keys.contains(row.id) ? chart.find(row.id) : nullptr;
            if (!it)
                continue;
            ExternalRef ref;
            ref.connection = made->id;
            ref.kind = kRowKind;
            ref.id = plan.keys.value(row.id);
            ref.synced = values(row, plan.chart, fileKey);
            it->external = ref;
        }
        const QStringList fields = fieldsOf(plan);
        for (const GanttItem &row : plan.chart.items)
            if (plan.keys.contains(row.id))
                recordGuesses(fields, row.id, made->id, chart);
    }
    p.sheets[index].chart = std::move(chart);
    QSet<QUuid> used;
    for (const ChartSheet &s : std::as_const(p.sheets))
        for (const GanttItem &it : s.chart.items)
            if (it.external)
                used.insert(it.external->connection);
    p.connections.removeIf([&](const Connection &c) { return c.kind == kFileKind && !used.contains(c.id); });
    if (!made)
        return {};
    p.connections.push_back(*made);
    return made->id;
}

Result update(ChartProject &p, const QUuid &sheet, const QUuid &id, const ImportedPlan &plan, const QString &fileName, const QDateTime &now)
{
    Result result;
    const int index = p.indexOf(sheet);
    const Connection *found = External::findConnection(p, id);
    if (index < 0 || !found || found->kind != kFileKind || plan.keys.isEmpty())
        return result;
    const Connection connection = *found;
    ChartModel chart = p.sheets[index].chart;
    const auto chartKey = [&](const GanttItem &it) { return keyOf(it, id); };
    const auto fileKey = [&](const GanttItem &it) { return plan.keys.value(it.id); };

    // Who stands for each row here; the first, in a file with two.
    QHash<QString, QUuid> held;
    for (const GanttItem &it : std::as_const(chart.items))
        if (const QString key = chartKey(it); !key.isEmpty() && !held.contains(key))
            held.insert(key, it.id);
    QSet<QString> elsewhere;
    for (const ChartSheet &s : std::as_const(p.sheets))
        if (s.id != sheet)
            for (const GanttItem &it : s.chart.items)
                elsewhere.insert(chartKey(it));
    const QVector<GanttItem> &rows = plan.chart.items;
    const QSet<QString> inFile(plan.keys.cbegin(), plan.keys.cend());

    // Everything is settled against the chart as it was, then done.
    const QStringList fields = fieldsOf(plan);
    QVector<Taking> taking;
    QHash<QUuid, QStringList> landed;
    QHash<QUuid, ExternalRef> references;
    int matched = 0, similar = 0;
    for (const GanttItem &row : rows) {
        const QString key = fileKey(row);
        const GanttItem *it = key.isEmpty() ? nullptr : chart.find(held.value(key));
        if (!it || !it->external)
            continue;
        ExternalRef ref = *it->external;
        const QJsonObject theirs = values(row, plan.chart, fileKey), ours = values(*it, chart, chartKey);
        ++matched;
        if (areSimilar(ref.synced.contains(kName) ? ref.synced.value(kName).toString() : it->name, row.name))
            ++similar;
        const auto outcome = [&](const QString &f) { return External::settle(at(ours, f), at(theirs, f), at(ref.synced, f), guessOf(ref, f)); };
        const bool changesKind = fields.contains(kKind) && (outcome(kKind) == Outcome::Take || outcome(kKind) == Outcome::Clash);
        const ItemKind becomes = changesKind ? row.kind : it->kind;
        // A summary that turns into a task has had no dates of its own.
        const bool takesAll = it->kind == ItemKind::Summary && becomes != ItemKind::Summary;
        QStringList taken, settled;
        for (const QString &field : fields) {
            if (isDerived(field, becomes, *it)) {
                put(ref.synced, field, theirs);
                setGuess(ref, field, QJsonValue::Undefined);
                continue;
            }
            const Outcome how = takesAll && isDerived(field, ItemKind::Summary, *it) ? Outcome::Take : outcome(field);
            if (how == Outcome::Pending)
                continue;
            settled << field;
            if (how == Outcome::Unchanged)
                continue;
            if (how != Outcome::Agree)
                taken << field;
            if (how == Outcome::Clash)
                result.overrides.push_back({it->id, field, at(ours, field), at(theirs, field)});
            put(ref.synced, field, theirs);
        }
        ref.notFound = false;
        references.insert(it->id, ref);
        landed.insert(it->id, settled);
        if (!taken.isEmpty()) {
            taking.push_back({it->id, &row, taken, theirs});
            result.updated.push_back(it->id);
        }
    }
    for (auto it = references.cbegin(); it != references.cend(); ++it)
        chart.find(it.key())->external = it.value();
    result.looksDifferent = similar * 2 < matched || matched == 0;

    // What's new goes in the row it's in, beneath the nearest before it.
    // The object to put something in, for a row in `parent` in the file.
    const auto holder = [&](const QUuid &parent) -> QUuid {
        for (const GanttItem *row = plan.chart.find(parent); row; row = plan.chart.find(row->parent))
            if (const GanttItem *it = chart.find(held.value(fileKey(*row))); it && it->kind == ItemKind::Summary)
                return it->id;
        return {};
    };
    // A task that now holds others has to be able to first.
    for (const Taking &t : std::as_const(taking)) {
        if (!t.fields.contains(kKind) || t.row->kind != ItemKind::Summary)
            continue;
        GanttItem &it = *chart.find(t.item);
        Landing::become(it, ItemKind::Summary);
        it.resourceIDs.clear();
        it.allocatedHours.reset();
        chart.dependencies.removeIf([&](const Dependency &d) { return d.from == t.item || d.to == t.item; });
    }
    for (int i = 0; i < rows.size(); ++i) {
        const GanttItem &row = rows[i];
        const QString key = fileKey(row);
        if (key.isEmpty() || held.contains(key) || elsewhere.contains(key))
            continue;
        ExternalRef ref;
        ref.connection = id;
        ref.kind = kRowKind;
        ref.id = key;
        if (External::isDismissed(connection, ref))
            continue;
        ref.synced = values(row, plan.chart, fileKey);
        GanttItem it = row;
        it.parent = holder(row.parent);
        it.external = ref;
        it.resourceIDs = resources(row, plan.chart, chart);
        it.markers.clear();
        for (const MarkerValue &v : row.markers)
            if (const auto mine = marker(v, plan.chart, chart))
                it.markers.push_back(*mine);
        const GanttItem *above = nullptr;
        for (int k = i - 1; k >= 0 && !above; --k)
            if (rows[k].parent == row.parent)
                if (const GanttItem *other = chart.find(held.value(fileKey(rows[k]))); other && other->parent == it.parent)
                    above = other;
        const GanttItem *parent = chart.find(it.parent);
        const int foot = above ? Landing::footOf(chart, above->id) : parent ? parent->row : Landing::lastRow(chart);
        it.row = Landing::openRowBelow(chart, foot);
        chart.items.push_back(it);
        held.insert(key, it.id);
        landed.insert(it.id, fields);
        result.added.push_back(it.id);
    }

    for (const Taking &t : std::as_const(taking)) {
        if (!t.fields.contains(kParent))
            continue;
        const QUuid parent = holder(t.row->parent);
        const QSet<QUuid> block = Landing::withContents(chart, t.item);
        if (parent != chart.find(t.item)->parent && !block.contains(parent))
            Landing::moveBelow(chart, t.item, parent, parent.isNull() ? Landing::lastRow(chart) : Landing::footOf(chart, parent, block));
    }
    for (const Taking &t : std::as_const(taking))
        apply(t, plan, chart);

    // Links last, once everything they join is here.
    QVector<QPair<QUuid, QUuid>> links; // the item, and its row in the file's chart
    for (const Taking &t : std::as_const(taking))
        if (t.fields.contains(kPredecessors))
            links.push_back({t.item, t.row->id});
    for (const QUuid &added : std::as_const(result.added))
        links.push_back({added, added});
    QSet<QUuid> relinked, fromFile;
    for (const auto &[item, row] : std::as_const(links))
        relinked.insert(item);
    for (const GanttItem &it : std::as_const(chart.items))
        if (!chartKey(it).isEmpty())
            fromFile.insert(it.id);
    chart.dependencies.removeIf([&](const Dependency &d) { return relinked.contains(d.to) && fromFile.contains(d.from); });
    QMultiHash<QUuid, const Dependency *> into;
    for (const Dependency &d : plan.chart.dependencies)
        into.insert(d.to, &d);
    for (const auto &[item, row] : std::as_const(links)) {
        auto theirs = into.values(row);
        std::reverse(theirs.begin(), theirs.end()); // the file's order
        for (const Dependency *link : std::as_const(theirs)) {
            const QUuid from = held.value(plan.keys.value(link->from)), to = item;
            const GanttItem *a = chart.find(from), *b = chart.find(to);
            if (!a || !b || from == to || !Kinds::isConnectable(a->kind) || !Kinds::isConnectable(b->kind)
                || std::any_of(chart.dependencies.cbegin(), chart.dependencies.cend(),
                               [&](const Dependency &d) { return d.from == from && d.to == to; })
                || Scheduler::wouldCreateCycle(chart, from, to))
                continue;
            chart.dependencies.push_back(Dependency{QUuid::createUuid(), from, to, link->type});
        }
    }

    for (GanttItem &it : chart.items) {
        const QString key = chartKey(it);
        if (key.isEmpty() || held.value(key) != it.id || inFile.contains(key) || plan.source.leftOutKeys.contains(key))
            continue;
        it.external->notFound = true;
        result.missing.push_back(it.id);
    }

    if (!taking.isEmpty() || !result.added.isEmpty())
        Landing::settle(chart);
    for (auto it = landed.cbegin(); it != landed.cend(); ++it)
        recordGuesses(it.value(), it.key(), id, chart);

    if (chart == p.sheets[index].chart)
        return result;
    p.sheets[index].chart = std::move(chart);
    for (Connection &c : p.connections)
        if (c.id == id)
            describe(c, plan, fileName, now);
    return result;
}

QJsonObject values(const GanttItem &it, const ChartModel &m, const std::function<QString(const GanttItem &)> &key)
{
    QJsonObject out{{kName, it.name}, {kKind, Kinds::key(it.kind)}, {kStart, dayValue(it.start)}, {kFinish, dayValue(Landing::lastDay(it))}};
    if (!it.notes.isEmpty())
        out[kNotes] = it.notes;
    // In hundredths, as on the Mac, without what's left over from holding it as a fraction.
    if (it.percentComplete != 0)
        out[kComplete] = std::round(it.percentComplete * 1e11) / 1e9;
    if (it.allocatedHours)
        out[kWork] = *it.allocatedHours;
    if (it.deadline)
        out[kDeadline] = dayValue(*it.deadline);
    if (it.isRepeating())
        out[kRepeats] = it.recurrence->text();
    if (it.baselineStart && it.baselineFinish) {
        out[kBaselineStart] = dayValue(*it.baselineStart);
        out[kBaselineFinish] = dayValue(std::max(*it.baselineStart, it.baselineFinish->addDays(-1)));
    }
    QStringList people, links;
    for (const QUuid &id : it.resourceIDs)
        if (const Resource *r = m.findResource(id))
            people << r->name;
    for (const Dependency &d : m.dependencies)
        if (d.to == it.id)
            if (const GanttItem *from = m.find(d.from))
                if (const QString k = key(*from); !k.isEmpty())
                    links << k + DependencyTypes::shortName(d.type);
    people.sort();
    links.sort();
    if (!people.isEmpty())
        out[kResources] = QJsonArray::fromStringList(people);
    if (!links.isEmpty())
        out[kPredecessors] = QJsonArray::fromStringList(links);
    // The nearest that's a row, so a group made on the chart is the person's own business.
    QSet<QUuid> visited;
    for (const GanttItem *up = m.find(it.parent); up && !visited.contains(up->id); up = m.find(up->parent)) {
        visited.insert(up->id);
        if (const QString k = key(*up); !k.isEmpty()) {
            out[kParent] = k;
            break;
        }
    }
    for (const MarkerValue &v : it.markers) {
        const MarkerDefinition *d = m.findMarker(v.markerID);
        if (!d)
            continue;
        if (d->kind != MarkerKind::Level)
            out[kMarker + d->name] = true;
        else if (v.level && *v.level >= 0 && *v.level < d->levels.size())
            out[kMarker + d->name] = d->levels[*v.level];
        if (!v.note.isEmpty())
            out[kNote + d->name] = v.note;
    }
    return out;
}

bool areSimilar(const QString &a, const QString &b)
{
    static const QRegularExpression between(QStringLiteral("[^\\p{L}\\p{N}]+"));
    auto words = [](const QString &text) {
        const QStringList list = text.toLower().split(between, Qt::SkipEmptyParts);
        return QSet<QString>(list.begin(), list.end());
    };
    const QSet<QString> x = words(a), y = words(b);
    if (x.isEmpty() || y.isEmpty())
        return x.isEmpty() && y.isEmpty();
    return (x & y).size() * 2 >= std::min(x.size(), y.size());
}

QString forecast(const Result &r)
{
    QStringList parts;
    if (!r.updated.isEmpty())
        parts << QStringLiteral("%1 would change").arg(r.updated.size());
    if (!r.added.isEmpty())
        parts << QStringLiteral("%1 would be added").arg(r.added.size());
    if (!r.missing.isEmpty())
        parts << (r.missing.size() == 1 ? QStringLiteral("1 isn’t in the file any more")
                                        : QStringLiteral("%1 aren’t in the file any more").arg(r.missing.size()));
    if (parts.isEmpty())
        return QStringLiteral("Nothing would change.");
    const QString last = parts.takeLast();
    const QString list = parts.isEmpty()   ? last
                       : parts.size() == 1 ? parts.first() + QStringLiteral(" and ") + last
                                           : parts.join(QStringLiteral(", ")) + QStringLiteral(", and ") + last;
    const auto clashes = r.overrides.size();
    return QStringLiteral("Of its tasks, ") + list + QLatin1Char('.')
         + (clashes == 0   ? QString()
            : clashes == 1 ? QStringLiteral(" 1 change of yours would be replaced by the file’s.")
                           : QStringLiteral(" %1 changes of yours would be replaced by the file’s.").arg(clashes));
}

QString text(const Override &o, const ChartModel &m)
{
    const GanttItem *it = m.find(o.item);
    const QString name = it ? it->name : QString();
    const bool isNote = o.field.startsWith(kNote);
    QString label = o.field;
    if (isNote || o.field.startsWith(kMarker))
        label = o.field.section(QLatin1Char(':'), 1) + (isNote ? QStringLiteral(" note") : QString());
    else if (o.field == kComplete)
        label = QStringLiteral("% complete");
    else if (o.field == kBaselineStart)
        label = QStringLiteral("baseline start");
    else if (o.field == kBaselineFinish)
        label = QStringLiteral("baseline finish");
    else if (o.field == kParent)
        label = QStringLiteral("summary");
    // Notes can be pages long.
    if (o.field == kNotes || isNote)
        return name + QStringLiteral(": ") + label;
    const QStringList days{kStart, kFinish, kDeadline, kBaselineStart, kBaselineFinish};
    auto shown = [&](const QJsonValue &v) -> QString {
        if (v.isNull() || v.isUndefined())
            return QStringLiteral("none");
        if (v.isBool())
            return v.toBool() ? QStringLiteral("on") : QStringLiteral("off");
        if (v.isArray())
            return v.toVariant().toStringList().join(QStringLiteral(", "));
        if (v.isDouble())
            return QLocale().toString(v.toDouble(), 'g', QLocale::FloatingPointShortest);
        if (o.field == kParent)
            for (const GanttItem &each : m.items)
                if (each.external && each.external->id == v.toString())
                    return each.name;
        if (const QDate d = dayOf(v); days.contains(o.field) && d.isValid())
            return QLocale().toString(d, QStringLiteral("d MMM yyyy"));
        return v.toString();
    };
    return QStringLiteral("%1: %2 %3 → %4").arg(name, label, shown(o.chart), shown(o.file));
}

} // namespace FileImport
