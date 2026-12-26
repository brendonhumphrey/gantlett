#include "Interchange.h"

#include "Baseline.h"

#include "Scheduler.h"

#include <QFileInfo>
#include <QHash>
#include <algorithm>
#include <functional>
#include <cmath>

namespace Interchange {

QString displayName(Format f)
{
    return f == Format::Csv    ? QStringLiteral("Comma-Separated Values")
         : f == Format::Mspdi ? QStringLiteral("Microsoft Project XML")
                              : QStringLiteral("Excel Workbook");
}

QString menuTitle(Format f)
{
    return QStringLiteral("%1 (.%2)…").arg(displayName(f), fileExtension(f));
}

QString fileExtension(Format f)
{
    return f == Format::Csv ? QStringLiteral("csv") : f == Format::Mspdi ? QStringLiteral("xml") : QStringLiteral("xlsx");
}

QString fileFilter(Format f)
{
    return QStringLiteral("%1 (*.%2)").arg(displayName(f), fileExtension(f));
}

QString importFilter()
{
    return QStringLiteral("Plans (*.xlsx *.xlsm *.xls *.xlsb *.csv *.txt *.xml);;Excel Workbook (*.xlsx *.xlsm);;%1;;%2")
        .arg(fileFilter(Format::Csv), fileFilter(Format::Mspdi));
}

std::optional<Format> inferred(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QLatin1String("csv") || ext == QLatin1String("txt"))
        return Format::Csv;
    if (ext == QLatin1String("xml"))
        return Format::Mspdi;
    // An old one too, so that it's refused with a reason.
    if (ext == QLatin1String("xlsx") || ext == QLatin1String("xlsm") || ext == QLatin1String("xls") || ext == QLatin1String("xlsb"))
        return Format::Xlsx;
    return std::nullopt;
}

PlanResult plan(const QByteArray &data, Format f, const QString &sheet)
{
    QString error;
    const Project p = f == Format::Csv    ? Csv::read(data, error)
                    : f == Format::Mspdi ? Mspdi::read(data, error)
                                         : Xlsx::read(data, error, sheet);
    if (!error.isEmpty())
        return {std::nullopt, error};
    if (p.tasks.isEmpty())
        return {std::nullopt, QStringLiteral("That file contains no tasks to import.")};
    return {plan(p), {}};
}

Result decode(const QByteArray &data, Format f)
{
    PlanResult r = plan(data, f);
    if (!r.plan)
        return {std::nullopt, r.error};
    return {std::move(r.plan->chart), {}};
}

QByteArray encode(const ChartModel &m, Format f)
{
    ChartModel separated;
    if (f == Format::Mspdi) {
        // MS Project has no rule we can write, so each occurrence is a task of its own, numbered
        // as its own recurring tasks are.
        QSet<QUuid> all;
        for (const GanttItem &it : m.items)
            all.insert(it.id);
        separated = m;
        Recurrences::separate(separated, all, true);
    }
    const Project p = project(f == Format::Mspdi ? separated : m);
    return f == Format::Csv ? Csv::write(p) : f == Format::Mspdi ? Mspdi::write(p) : QByteArray();
}

// ---------------------------------------------------------------------------------------
// Chart -> interchange

namespace {

bool schedulable(const GanttItem &it) { return Kinds::isSchedule(it.kind); }

// The last day a span occupies: the start itself for a milestone or a one-day task.
QDate inclusiveFinish(const QDate &start, int duration) { return duration <= 1 ? start : start.addDays(duration - 1); }

} // namespace

Project project(const ChartModel &m)
{
    Project p;
    p.start = m.projectStart;
    p.finish = m.projectEnd;
    QHash<QUuid, QString> externalIDs;
    QVector<QUuid> emittedOrder;

    // Outline order: each top-level item, down the chart, straight after it its own
    // descendants, since both formats express nesting only as "deeper than the row above".
    auto sorted = [&](QVector<const GanttItem *> v) {
        std::sort(v.begin(), v.end(), [](const GanttItem *a, const GanttItem *b) {
            return std::make_tuple(a->row, a->start, a->name) < std::make_tuple(b->row, b->start, b->name);
        });
        return v;
    };
    std::function<void(const GanttItem &, int)> emitItem = [&](const GanttItem &it, int level) {
        Task t;
        t.externalID = QString::number(p.tasks.size() + 1);
        externalIDs.insert(it.id, t.externalID);
        emittedOrder.push_back(it.id);
        t.name = it.name;
        t.kind = it.kind;
        t.outlineLevel = level;
        t.start = it.start;
        t.finish = inclusiveFinish(it.start, it.duration);
        t.percentComplete = it.percentComplete * 100;
        if (it.hasBaseline()) {
            t.baselineStart = *it.baselineStart;
            t.baselineFinish = inclusiveFinish(*it.baselineStart, int(it.baselineStart->daysTo(*it.baselineFinish)));
        }
        int number = 0;
        for (const ChartBaseline &b : m.baselines) {
            if (b.isCompared())
                continue;
            if (++number > 10)
                break;
            if (const auto span = b.spans->constFind(it.id); span != b.spans->constEnd())
                t.otherBaselines.insert(number, {span->start, inclusiveFinish(span->start, int(span->start.daysTo(span->finish)))});
        }
        t.deadline = it.deadline.value_or(QDate());
        if (it.isRepeating())
            t.recurrence = it.recurrence;
        t.workHours = it.allocatedHours;
        t.notes = it.notes;
        for (const Resource *r : m.assignedResources(it))
            t.resourceNames << r->name;
        for (const AppliedMarker &a : m.appliedMarkers(it)) {
            MarkerReading r{a.definition.name, std::nullopt, a.value.note};
            if (a.value.level && *a.value.level >= 0 && *a.value.level < a.definition.levels.size())
                r.level = a.definition.levels[*a.value.level];
            t.markers.push_back(r);
        }
        p.tasks.push_back(t);
        QVector<const GanttItem *> kids;
        for (const QUuid &k : m.childrenOf(it.id))
            if (const GanttItem *kid = m.find(k); kid && schedulable(*kid))
                kids.push_back(kid);
        for (const GanttItem *kid : sorted(kids))
            emitItem(*kid, level + 1);
    };

    QSet<QUuid> emittable;
    for (const GanttItem &it : m.items)
        if (schedulable(it))
            emittable.insert(it.id);
    QVector<const GanttItem *> roots;
    for (const GanttItem &it : m.items)
        if (schedulable(it) && !emittable.contains(it.parent))
            roots.push_back(&it);
    for (const GanttItem *r : sorted(roots))
        emitItem(*r, 1);

    for (int i = 0; i < p.tasks.size(); ++i) {
        const QUuid id = emittedOrder[i];
        for (const Dependency &d : m.dependencies)
            if (d.to == id && externalIDs.contains(d.from))
                p.tasks[i].predecessors.push_back({externalIDs.value(d.from), d.type, m.lagDays(d).value_or(0)});
        std::sort(p.tasks[i].predecessors.begin(), p.tasks[i].predecessors.end(),
                  [](const Predecessor &a, const Predecessor &b) { return a.externalID.toInt() < b.externalID.toInt(); });
    }

    for (const Resource &r : m.resources)
        p.resources.push_back({r.name, r.availability, r.workCalendar.workingWeekdays, r.workCalendar.hoursPerDay, r.notes});
    for (const MarkerDefinition &d : m.markers)
        p.markers.push_back({d.name, d.kind == MarkerKind::Level ? d.levels : QStringList()});
    return p;
}

// ---------------------------------------------------------------------------------------
// Interchange -> chart

ChartModel chart(const Project &p) { return plan(p).chart; }

ImportedPlan plan(const Project &input)
{
    QHash<QUuid, QString> keys;
    QVector<Task> tasks = input.tasks;
    // A task with children by the outline levels is a summary even if the file didn't say
    // so, since indentation alone is enough to describe a plan. (Not the reverse: a
    // childless summary is something the app itself produces.)
    for (int i = 0; i + 1 < tasks.size(); ++i)
        if (tasks[i + 1].outlineLevel > tasks[i].outlineLevel)
            tasks[i].kind = ItemKind::Summary;

    QDate projectStart = input.start;
    if (!projectStart.isValid()) {
        for (const Task &t : tasks)
            if (!projectStart.isValid() || t.start < projectStart)
                projectStart = t.start;
    }
    if (!projectStart.isValid())
        projectStart = QDate::currentDate();
    ChartModel m = ChartModel::makeNew(projectStart);
    m.projectStart = projectStart;

    // The span covers every task whatever the file declared.
    qint64 lastTaskDay = 0;
    for (const Task &t : tasks)
        lastTaskDay = std::max(lastTaskDay, projectStart.daysTo(t.finish));
    const qint64 declaredEnd = input.finish.isValid() ? projectStart.daysTo(input.finish) : 0;
    m.projectEnd = projectStart.addDays(std::max({lastTaskDay + 1, declaredEnd, qint64(20)}));

    // Markers by name, as resources are: declared ones first, then any a task names that the
    // file didn't declare (as a flag). Their glyph, colour, and meaning take the defaults, and
    // every value is the person's, since neither format says who set it.
    QHash<QString, QUuid> markerIDs;
    auto markerID = [&](const QString &raw, const QStringList &levels) -> QUuid {
        const QString name = raw.trimmed();
        if (name.isEmpty())
            return {};
        if (markerIDs.contains(name.toLower()))
            return markerIDs.value(name.toLower());
        const bool level = levels.size() >= Markers::kMinLevels;
        const QUuid id = m.addMarker(level ? MarkerKind::Level : MarkerKind::Flag, name);
        if (level) {
            MarkerDefinition d = *m.findMarker(id);
            d.levels = levels.mid(0, Markers::kMaxLevels);
            d.glyph = MarkerGlyph::Bolt;
            m.updateMarker(d);
        }
        markerIDs.insert(name.toLower(), id);
        return id;
    };
    for (const Marker &declared : input.markers)
        markerID(declared.name, declared.levels);

    // Declared resources first, keeping their availability and calendar; then a default
    // one for every name a task allocates that nothing declared (the normal case for CSV).
    QHash<QString, QUuid> byName;
    auto add = [&](const QString &name, double availability, const WorkCalendar &cal, const QString &notes) {
        Resource r;
        r.id = QUuid::createUuid();
        r.name = name;
        r.availability = availability > 0 ? availability : 1;
        r.workCalendar = cal;
        r.color = Resource::paletteColor(m.resources.size());
        r.notes = notes;
        m.resources.push_back(r);
        byName.insert(name.toLower(), r.id);
        return r.id;
    };
    for (const ResourceEntry &e : input.resources) {
        const QString name = e.name.trimmed();
        if (name.isEmpty() || byName.contains(name.toLower()))
            continue;
        WorkCalendar cal;
        cal.workingWeekdays = e.workingWeekdays.isEmpty() ? WorkCalendar::standard().workingWeekdays : e.workingWeekdays;
        cal.hoursPerDay = e.hoursPerDay > 0 ? e.hoursPerDay : 8;
        add(name, e.availability, cal, e.notes);
    }
    auto resourceID = [&](const QString &raw) -> QUuid {
        const QString name = raw.trimmed();
        if (name.isEmpty())
            return {};
        if (byName.contains(name.toLower()))
            return byName.value(name.toLower());
        return add(name, 1, WorkCalendar::standard(), QString());
    };

    // A task's baseline back in the chart's own terms, the finish exclusive.
    const auto baselineSpan = [](const QDate &start, const QDate &finish, ItemKind kind) {
        return ChartBaseline::Span{start, kind == ItemKind::Milestone ? start : std::max(start, finish).addDays(1)};
    };
    QMap<int, QHash<QUuid, ChartBaseline::Span>> otherBaselines;

    // One item per row of the file, in file order, which is also the canvas row order.
    QHash<QString, QUuid> itemIDs;
    QVector<QPair<int, QUuid>> outline; // open summaries, innermost last
    for (int i = 0; i < tasks.size(); ++i) {
        const Task &t = tasks[i];
        GanttItem it = GanttItem::make(t.kind, t.start, i);
        it.name = t.name.isEmpty() ? Kinds::displayName(t.kind) : t.name;
        const QDate finish = std::max(t.start, t.finish);
        it.duration = t.kind == ItemKind::Milestone ? 0 : int(t.start.daysTo(finish)) + 1;
        it.notes = t.notes;
        it.percentComplete = std::clamp(t.percentComplete, 0.0, 100.0) / 100.0;
        if (t.baselineStart.isValid() && t.baselineFinish.isValid()) {
            const ChartBaseline::Span span = baselineSpan(t.baselineStart, t.baselineFinish, t.kind);
            it.baselineStart = span.start;
            it.baselineFinish = span.finish;
        }
        for (auto b = t.otherBaselines.cbegin(); b != t.otherBaselines.cend(); ++b)
            otherBaselines[b.key()].insert(it.id, baselineSpan(b->start, b->finish, t.kind));
        if (t.deadline.isValid())
            it.deadline = t.deadline;
        if (Recurrences::canRepeat(t.kind))
            it.recurrence = t.recurrence;
        if (t.kind == ItemKind::Task) {
            if (t.workHours && *t.workHours > 0)
                it.allocatedHours = t.workHours;
            for (const QString &name : t.resourceNames)
                if (const QUuid r = resourceID(name); !r.isNull() && !it.resourceIDs.contains(r))
                    it.resourceIDs.push_back(r);
        }
        for (const MarkerReading &r : t.markers) {
            const QUuid id = markerID(r.marker, {});
            const MarkerDefinition *d = m.findMarker(id);
            if (!d || std::any_of(it.markers.cbegin(), it.markers.cend(), [&](const MarkerValue &v) { return v.markerID == id; }))
                continue;
            std::optional<int> level;
            if (d->kind == MarkerKind::Level) {
                const auto named = std::find_if(d->levels.cbegin(), d->levels.cend(), [&](const QString &l) {
                    return r.level && l.compare(*r.level, Qt::CaseInsensitive) == 0;
                });
                if (named == d->levels.cend())
                    continue; // a level the marker doesn't have
                level = int(named - d->levels.cbegin());
            }
            it.markers.push_back(MarkerValue{id, level, r.note, MarkerSetter::Person});
        }
        while (!outline.isEmpty() && outline.last().first >= t.outlineLevel)
            outline.removeLast();
        if (!outline.isEmpty())
            it.parent = outline.last().second;
        itemIDs.insert(t.externalID, it.id);
        if (input.keyProblem.isEmpty() && !t.key.isEmpty())
            keys.insert(it.id, t.key);
        m.items.push_back(it);
        if (t.kind == ItemKind::Summary)
            outline.push_back({t.outlineLevel, it.id});
    }

    // A task with resources and no work counts working days: as many as its imported span
    // covers, so the file's dates are kept.
    for (GanttItem &it : m.items)
        if (m.isWorkingDayTask(it))
            it.workDays = std::max(1, m.workingDayCount(it));

    // Relationships as the floors they are everywhere else, not applied on sight.
    for (const Task &t : tasks) {
        const QUuid to = itemIDs.value(t.externalID);
        const GanttItem *toItem = m.find(to);
        if (!toItem || !Kinds::isConnectable(toItem->kind))
            continue;
        for (const Predecessor &pred : t.predecessors) {
            const QUuid from = itemIDs.value(pred.externalID);
            const GanttItem *fromItem = m.find(from);
            if (!fromItem || from == to || !Kinds::isConnectable(fromItem->kind))
                continue;
            const bool duplicate = std::any_of(m.dependencies.begin(), m.dependencies.end(),
                                               [&](const Dependency &d) { return d.from == from && d.to == to; });
            if (duplicate || Scheduler::wouldCreateCycle(m, from, to))
                continue;
            m.dependencies.push_back(Dependency{QUuid::createUuid(), from, to, pred.type});
        }
    }
    for (auto b = otherBaselines.cbegin(); b != otherBaselines.cend(); ++b)
        m.baselines.push_back({.name = QStringLiteral("%1 %2").arg(ChartBaseline::defaultName()).arg(b.key()), .spans = b.value()});
    Baseline::repair(m);

    m.rowCount = std::max(12, int(m.items.size()) + 2);
    Scheduler::rollupSummaries(m);
    Project source = input;
    source.tasks.clear();
    return {std::move(m), std::move(keys), std::move(source)};
}

ChartModel adopting(ChartModel imported, const ChartModel &existing)
{
    imported.zoom = existing.zoom;
    imported.rowScale = existing.rowScale;
    imported.showsResourceGraph = existing.showsResourceGraph;
    imported.resourceGraphUnit = existing.resourceGraphUnit;
    imported.showsBaseline = existing.showsBaseline || imported.hasBaseline();
    imported.showsCriticalPath = existing.showsCriticalPath;
    imported.showsTimeline = existing.showsTimeline;
    return imported;
}

} // namespace Interchange
