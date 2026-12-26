#include "GitLab.h"

#include <QRegularExpression>

#include "Landing.h"
#include "Operations.h"
#include "Scheduler.h"

#include <QLocale>
#include <algorithm>
#include <cmath>

namespace GitLab {

using namespace Landing;

namespace {

const QString kIssue = QStringLiteral("issue");
const QString kMilestone = QStringLiteral("milestone");
const QString kUser = QStringLiteral("user");

const QString kTitle = QStringLiteral("title");
const QString kStart = QStringLiteral("start");
const QString kDue = QStringLiteral("due");
const QString kState = QStringLiteral("state");
const QString kProgress = QStringLiteral("progress");
const QString kAssignees = QStringLiteral("assignees");
const QString kInMilestone = QStringLiteral("milestone");
const QString kParent = QStringLiteral("parent"); // the issue holding one of GitLab's tasks
const QString kType = QStringLiteral("type");     // "task", for one of those
const QString kTask = QStringLiteral("task");
const QString kGuessed = QStringLiteral("guessed");

const QString kOpened = QStringLiteral("opened");
const QString kClosed = QStringLiteral("closed");

constexpr int kGuessedDays = 5;

QString idText(const QJsonValue &v)
{
    return v.isDouble() ? QString::number(v.toInteger()) : v.toString();
}

QDate day(const QJsonValue &v) { return QDate::fromString(v.toString(), Qt::ISODate); }

QJsonValue dayValue(const QDate &d)
{
    return d.isValid() ? QJsonValue(d.toString(Qt::ISODate)) : QJsonValue(QJsonValue::Null);
}

QJsonValue idsValue(QStringList ids)
{
    ids.removeDuplicates();
    ids.sort();
    return QJsonArray::fromStringList(ids);
}

QJsonValue textOrNull(const QString &s) { return s.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(s); }

// What GitLab has for each field that settles by the table.
QJsonObject gitlabValues(const Issue &issue)
{
    QStringList people;
    for (const User &u : issue.assignees)
        people << u.id;
    QJsonObject out{{kTitle, issue.title},
            {kStart, dayValue(issue.start)},
            {kDue, dayValue(issue.due)},
            {kState, issue.isClosed ? kClosed : kOpened},
            {kAssignees, idsValue(people)},
            {kInMilestone, textOrNull(issue.milestone ? issue.milestone->id : QString())}};
    if (issue.parent)
        out[kParent] = textOrNull(*issue.parent);
    return out;
}

void noteType(ExternalRef &ref, const Issue &issue)
{
    if (issue.isTask)
        ref.synced[kType] = kTask;
    else
        ref.synced.remove(kType);
}

// Whether something stands for one of GitLab's tasks, rather than an issue.
bool isTask(const GanttItem &it) { return it.external && it.external->synced.value(kType).toString() == kTask; }

bool isWorked(const ChartModel &m, const QDate &d) { return d.dayOfWeek() <= 5 && !m.isHoliday(d); }

// The first and last of the five working days a guess covers. Bounded, for a chart whose
// holidays leave no working days at all.
QDate guessedDue(const ChartModel &m, QDate start)
{
    for (int i = 0, worked = 0; i < 365; ++i)
        if (isWorked(m, start.addDays(i)) && ++worked == kGuessedDays)
            return start.addDays(i);
    return start.addDays(kGuessedDays - 1);
}
QDate guessedStart(const ChartModel &m, QDate due)
{
    for (int i = 0, worked = 0; i < 365; ++i)
        if (isWorked(m, due.addDays(-i)) && ++worked == kGuessedDays)
            return due.addDays(-i);
    return due.addDays(1 - kGuessedDays);
}

struct Context {
    ChartProject &p;
    QUuid connection;
    QHash<QString, Milestone> milestones;

    // Notes the milestones `fetched` mentions, and returns its people.
    QHash<QString, User> learn(const Fetched &fetched)
    {
        QHash<QString, User> people;
        for (const Issue &i : fetched.issues) {
            if (i.milestone)
                milestones.insert(i.milestone->id, *i.milestone);
            for (const User &u : i.assignees)
                people.insert(u.id, u);
        }
        return people;
    }

    ExternalRef ref(const QString &kind, const QString &id, const QString &key, const QString &url,
                    const QString &part = {}) const
    {
        ExternalRef r;
        r.connection = connection;
        r.kind = kind;
        r.id = id;
        r.key = key;
        r.url = url;
        r.part = part;
        return r;
    }

    struct Place {
        int sheet = -1;
        QUuid item;
    };
    // The object standing for something; the first, in a file with more than one.
    Place find(const QString &kind, const QString &id, const QString &part = {}) const
    {
        const ExternalRef wanted = ref(kind, id, {}, {}, part);
        for (int s = 0; s < p.sheets.size(); ++s)
            for (const GanttItem &it : p.sheets[s].chart.items)
                if (it.external && it.external->matches(wanted))
                    return {s, it.id};
        return {};
    }
};

// The summary standing for a milestone, made at the foot of the chart if there isn't one.
// Null when there is no telling where to put it: it's on another tab, or was dismissed.
QUuid milestoneSummary(Context &c, int sheet, const QString &id)
{
    if (const auto at = c.find(kMilestone, id); at.sheet >= 0)
        return at.sheet == sheet ? at.item : QUuid();
    const Connection *connection = External::findConnection(c.p, c.connection);
    if (!c.milestones.contains(id) || (connection && External::isDismissed(*connection, c.ref(kMilestone, id, {}, {}))))
        return {};
    const Milestone milestone = c.milestones.value(id);
    ChartModel &m = c.p.sheets[sheet].chart;
    GanttItem s = GanttItem::make(ItemKind::Summary, milestone.start.isValid() ? milestone.start : m.projectStart, lastRow(m) + 1);
    s.name = milestone.title;
    s.external = c.ref(kMilestone, id, {}, milestone.url);
    s.external->synced = {{kTitle, milestone.title}};
    m.items.push_back(s);
    return s.id;
}

// The diamond at a milestone's due date, last in its summary.
void addDueMark(Context &c, const Milestone &milestone)
{
    const auto at = c.find(kMilestone, milestone.id);
    const ExternalRef ref = c.ref(kMilestone, milestone.id, {}, milestone.url, kDuePart);
    const Connection *connection = External::findConnection(c.p, c.connection);
    if (!milestone.due.isValid() || at.sheet < 0 || External::isHeld(c.p, ref)
        || (connection && External::isDismissed(*connection, ref)))
        return;
    ChartModel &m = c.p.sheets[at.sheet].chart;
    GanttItem mark = GanttItem::make(ItemKind::Milestone, milestone.due, openRowBelow(m, footOf(m, at.item)));
    mark.name = milestone.title + QStringLiteral(" due");
    mark.parent = at.item;
    mark.external = ref;
    mark.external->synced = {{kDue, dayValue(milestone.due)}};
    m.items.push_back(mark);
}

// Puts a task in a milestone's summary, or outside them all, keeping it off other rows.
void moveToMilestone(Context &c, int sheet, const QUuid &item, const QString &milestone)
{
    if (milestone.isEmpty()) {
        ChartModel &m = c.p.sheets[sheet].chart;
        // Below the outermost summary it was in, so it isn't left among that one's children.
        QUuid outermost;
        for (const GanttItem *up = m.find(m.find(item)->parent); up; up = m.find(up->parent))
            outermost = up->id;
        if (outermost.isNull())
            return;
        int last = m.find(outermost)->row;
        for (const QUuid &id : Scheduler::descendants(m, outermost))
            if (const GanttItem *it = m.find(id))
                last = std::max(last, it->row);
        return moveBelow(m, item, {}, last);
    }
    const QUuid summary = milestoneSummary(c, sheet, milestone);
    if (summary.isNull())
        return; // it stays where it is, which is recorded as a guess rather than a change
    ChartModel &m = c.p.sheets[sheet].chart;
    moveBelow(m, item, summary, footOf(m, summary, withContents(m, item)));
}

// The object on `sheet` standing for the issue `parent`, if `item` can go in it. Null for one
// that isn't there, or that a link already ties to the item, which can't be to its own summary.
QUuid holder(const Context &c, int sheet, const QUuid &item, const QString &parent)
{
    const auto at = c.find(kIssue, parent);
    const ChartModel &m = c.p.sheets[sheet].chart;
    const GanttItem *it = at.sheet == sheet ? m.find(at.item) : nullptr;
    if (!it || isTask(*it) || (it->kind != ItemKind::Task && it->kind != ItemKind::Summary))
        return {};
    if (item.isNull())
        return it->id;
    const QSet<QUuid> block = withContents(m, item);
    if (block.contains(it->id))
        return {};
    QSet<QUuid> above;
    for (const GanttItem *up = it; up && !above.contains(up->id); up = m.find(up->parent))
        above.insert(up->id);
    for (const Dependency &d : m.dependencies)
        if ((block.contains(d.from) && above.contains(d.to)) || (block.contains(d.to) && above.contains(d.from)))
            return {};
    return it->id;
}

bool take(Context &c, int sheet, const QUuid &item, const QStringList &taken, const QJsonObject &values,
          const QHash<QString, User> &people, const Issue *issue, bool isNew = false);

// Puts one of GitLab's tasks in the issue `parent`, which becomes a summary, or takes it out
// of the one it's in, to its own milestone. An issue left with nothing in it is a task again,
// and is returned in `emptied`. Returns whether anything moved.
bool follow(Context &c, int sheet, const QUuid &item, const QString &parent, const QHash<QString, User> &people, QUuid &emptied)
{
    ChartModel &m = c.p.sheets[sheet].chart;
    const QString was = chartValue(m, *m.find(item), kParent).toString();
    if (was == parent)
        return false;
    if (parent.isEmpty()) {
        const QString milestone = m.find(item)->external->synced.value(kInMilestone).toString();
        const QUuid summary = milestone.isEmpty() ? QUuid() : milestoneSummary(c, sheet, milestone);
        moveToMilestone(c, sheet, item, summary.isNull() ? QString() : milestone);
    } else {
        const QUuid into = holder(c, sheet, item, parent);
        if (into.isNull())
            return false;
        become(*m.find(into), ItemKind::Summary);
        moveBelow(m, item, into, footOf(m, into, withContents(m, item)));
    }
    if (const auto old = c.find(kIssue, was); !was.isEmpty() && old.sheet == sheet && Scheduler::descendants(m, old.item).isEmpty()) {
        GanttItem &it = *m.find(old.item);
        become(it, ItemKind::Task);
        it.isCollapsed = false;
        const QJsonObject synced = it.external->synced;
        take(c, sheet, old.item, {kStart, kDue, kState, kAssignees}, synced, people, nullptr, true);
        if (synced.value(kProgress).isDouble())
            m.find(old.item)->percentComplete = synced.value(kProgress).toDouble();
        emptied = old.item;
    }
    return true;
}

void assign(Context &c, int sheet, const QUuid &item, const QStringList &ids, const QHash<QString, User> &people)
{
    ChartModel &m = c.p.sheets[sheet].chart;
    auto standsFor = [&](const QUuid &resource) {
        const Resource *r = m.findResource(resource);
        return r && r->external && r->external->connection == c.connection && r->external->kind == kUser ? r->external->id
                                                                                                          : QString();
    };
    // Somebody who isn't a GitLab user is the chart's own business, and stays.
    QVector<QUuid> allocation = m.find(item)->resourceIDs;
    allocation.removeIf([&](const QUuid &r) { return !standsFor(r).isEmpty() && !ids.contains(standsFor(r)); });
    for (const QString &id : ids) {
        QUuid resource;
        for (const Resource &r : std::as_const(m.resources))
            if (standsFor(r.id) == id) {
                resource = r.id;
                break;
            }
        if (resource.isNull()) {
            resource = m.addResource(people.value(id).name);
            m.findResource(resource)->external = c.ref(kUser, id, {}, {});
        }
        if (!allocation.contains(resource))
            allocation.push_back(resource);
    }
    m.find(item)->resourceIDs = allocation;
}

QStringList textList(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &id : v.toArray())
        out << id.toString();
    return out;
}

// What `taken` asks for, applied to one task. Returns whether its dates came back to front.
bool take(Context &c, int sheet, const QUuid &item, const QStringList &taken, const QJsonObject &values,
          const QHash<QString, User> &people, const Issue *issue, bool isNew)
{
    ChartModel &m = c.p.sheets[sheet].chart;
    const QJsonObject guessed = m.find(item)->external->synced.value(kGuessed).toObject();
    if (taken.contains(kTitle))
        m.find(item)->name = values[kTitle].toString();
    if (taken.contains(kState)) {
        const bool closed = values[kState].toString() == kClosed;
        m.find(item)->percentComplete = closed ? 1.0 : issue ? issue->checklist.value_or(0) : 0;
    }
    if (taken.contains(kAssignees))
        assign(c, sheet, item, textList(values[kAssignees]), people);
    if (taken.contains(kInMilestone))
        moveToMilestone(c, sheet, item, values[kInMilestone].toString());

    bool backToFront = false;
    GanttItem &it = *m.find(item);
    const bool takeStart = taken.contains(kStart) && !values[kStart].isNull();
    const bool takeDue = taken.contains(kDue) && !values[kDue].isNull();
    if (takeStart || takeDue) {
        const bool guessedS = isNew || chartValue(m, it, kStart) == guessed[kStart];
        const bool guessedD = isNew || chartValue(m, it, kDue) == guessed[kDue];
        QDate start = takeStart ? day(values[kStart]) : it.start;
        QDate due = takeDue ? day(values[kDue]) : it.finish().addDays(-1);
        if (!takeStart && guessedS)
            start = guessedStart(m, due);
        else if (!takeDue && guessedD)
            due = guessedDue(m, start);
        if (due < start) {
            backToFront = takeStart && takeDue;
            // One day: on the due date, unless the start is the person's own.
            if (takeStart)
                start = due;
            else
                due = start;
        }
        setSpan(m, it, start, due);
    } else if (taken.contains(kAssignees)) {
        // The dates are what's agreed; who does it doesn't change them.
        setSpan(m, it, it.start, it.finish().addDays(-1));
    }
    return backToFront;
}

// Once everything has landed and the chart has settled, records what it shows wherever that
// isn't what GitLab has: a made-up date, or one moved off a day nobody works. A task held
// back by a link is left out, since that's a real difference, waiting to be pushed.
void recordGuesses(ChartModel &m, const QUuid &item, const QStringList &fields)
{
    GanttItem *it = m.find(item);
    if (!it || !it->external)
        return;
    const bool linked = std::any_of(m.dependencies.begin(), m.dependencies.end(), [&](const Dependency &d) { return d.to == item; });
    QJsonObject guessed = it->external->synced.value(kGuessed).toObject();
    for (const QString &field : fields) {
        const QJsonValue shown = chartValue(m, *it, field);
        const QJsonValue agreed = it->external->synced.value(field);
        const bool isDate = field == kStart || field == kDue;
        if (shown == agreed || (isDate && linked && !agreed.isNull()))
            guessed.remove(field);
        else
            guessed[field] = shown;
    }
    if (guessed.isEmpty())
        it->external->synced.remove(kGuessed);
    else
        it->external->synced[kGuessed] = guessed;
}

bool groupsByMilestone(const Connection &c)
{
    return c.options[QStringLiteral("groupBy")].toString() != QLatin1String("nothing");
}

// The tab new issues land on: the one the connection made, or the first that has any.
int homeSheet(const ChartProject &p, const Connection &c)
{
    if (const int i = p.indexOf(QUuid::fromString(c.options[QStringLiteral("tab")].toString())); i >= 0)
        return i;
    for (int s = 0; s < p.sheets.size(); ++s)
        for (const GanttItem &it : p.sheets[s].chart.items)
            if (it.external && it.external->connection == c.id)
                return s;
    return p.activeIndex();
}

// Whether the chart works `field` out for itself, so that it isn't compared. A summary shows
// no dates, progress, or people of its own; and what's in an issue goes where that goes,
// whatever its own milestone.
bool isDerived(const ChartModel &m, const GanttItem &it, const QString &field, bool grouped)
{
    if (field == kParent)
        return !grouped || !isTask(it);
    if (field == kInMilestone)
        return !grouped || (isTask(it) && chartValue(m, it, kParent).isString());
    return (field == kDue && it.isEffortDriven())
        || (it.kind == ItemKind::Summary && (field == kStart || field == kDue || field == kState || field == kAssignees));
}

// What the chart shows for `field` that nobody chose: a value made up to draw a missing one,
// or no milestone, when the one agreed has nothing standing for it to be in (its summary was
// disconnected or deleted, which says nothing about its issues).
QJsonValue guessed(const ChartProject &p, const GanttItem &it, const QString &field, const QJsonValue &shown)
{
    const ExternalRef &ref = *it.external;
    if (field == kInMilestone && shown.isNull() && ref.synced.value(field).isString()) {
        ExternalRef milestone;
        milestone.connection = ref.connection;
        milestone.kind = kMilestone;
        milestone.id = ref.synced.value(field).toString();
        if (!External::isHeld(p, milestone))
            return shown;
    }
    if (field == kParent && shown.isNull() && ref.synced.value(field).isString()) {
        // The same for the issue it was in, which is on another tab if this was moved to one.
        ExternalRef parent = ref;
        parent.id = ref.synced.value(field).toString();
        for (const ChartSheet &s : p.sheets)
            if (s.chart.find(it.id)
                && std::none_of(s.chart.items.begin(), s.chart.items.end(), [&](const GanttItem &other) { return other.external && other.external->matches(parent); }))
                return shown;
    }
    return ref.synced.value(kGuessed)[field];
}

void settleSheets(ChartProject &p, const QSet<int> &sheets)
{
    for (const int s : sheets)
        settle(p.sheets[s].chart);
}

} // namespace

std::optional<Milestone> Milestone::fromJson(const QJsonObject &o)
{
    const Milestone m{idText(o[QStringLiteral("id")]), o[QStringLiteral("title")].toString(), o[QStringLiteral("web_url")].toString(),
                      day(o[QStringLiteral("start_date")]), day(o[QStringLiteral("due_date")])};
    return m.id.isEmpty() ? std::nullopt : std::optional(m);
}

std::optional<Issue> Issue::fromJson(const QJsonObject &o)
{
    Issue i;
    i.id = idText(o[QStringLiteral("id")]);
    if (i.id.isEmpty())
        return std::nullopt;
    i.key = QStringLiteral("#") + idText(o[QStringLiteral("iid")]);
    i.url = o[QStringLiteral("web_url")].toString();
    i.title = o[QStringLiteral("title")].toString();
    i.start = day(o[QStringLiteral("start_date")]);
    i.due = day(o[QStringLiteral("due_date")]);
    i.isClosed = o[QStringLiteral("state")].toString() == kClosed;
    const QJsonObject tasks = o[QStringLiteral("task_completion_status")].toObject();
    if (const int count = tasks[QStringLiteral("count")].toInt(); count > 0)
        i.checklist = std::clamp(tasks[QStringLiteral("completed_count")].toInt() / double(count), 0.0, 1.0);
    for (const QJsonValue &v : o[QStringLiteral("assignees")].toArray())
        if (const QString id = idText(v[QStringLiteral("id")]); !id.isEmpty())
            i.assignees.push_back({id, v[QStringLiteral("name")].toString()});
    if (const QJsonObject m = o[QStringLiteral("milestone")].toObject(); !m.isEmpty())
        i.milestone = Milestone::fromJson(m);
    i.isTask = o[QStringLiteral("issue_type")].toString() == kTask;
    i.lockVersion = o[QStringLiteral("lock_version")];
    i.movedTo = idText(o[QStringLiteral("moved_to_id")]);
    return i;
}

Fetched Fetched::fromJson(const QJsonArray &issues)
{
    Fetched f;
    QSet<QString> seen; // paging can repeat one that moved between pages
    for (const QJsonValue &v : issues)
        if (auto i = Issue::fromJson(v.toObject()); i && !seen.contains(i->id)) {
            seen.insert(i->id);
            f.issues.push_back(*i);
        }
    return f;
}

QJsonValue chartValue(const ChartModel &m, const GanttItem &it, const QString &field)
{
    if (field == kTitle)
        return it.name;
    if (field == kStart)
        return dayValue(it.start);
    if (field == kDue) // a milestone is on its day; a task's finish is the midnight after its last
        return dayValue(it.kind == ItemKind::Milestone ? it.start : it.finish().addDays(-1));
    if (field == kState) {
        // An open issue whose checklist is all ticked reads 100% without anybody closing it.
        const QJsonObject synced = it.external ? it.external->synced : QJsonObject();
        if (synced.value(kState).toString() == kOpened && synced.value(kProgress).isDouble()
            && qFuzzyCompare(1 + synced.value(kProgress).toDouble(), 1 + it.percentComplete))
            return kOpened;
        return it.percentComplete >= 1 ? kClosed : kOpened;
    }
    if (field == kAssignees) {
        QStringList ids;
        for (const QUuid &id : it.resourceIDs)
            if (const Resource *r = m.findResource(id); r && r->external && it.external && r->external->kind == kUser
                && r->external->connection == it.external->connection)
                ids << r->external->id;
        return idsValue(ids);
    }
    if (field == kParent) {
        // Past any group of the person's own, and any of GitLab's tasks, which hold nothing.
        for (const GanttItem *up = m.find(it.parent); up; up = m.find(up->parent))
            if (up->external && it.external && up->external->kind == kIssue && up->external->connection == it.external->connection
                && !isTask(*up))
                return up->external->id;
        return QJsonValue(QJsonValue::Null);
    }
    if (field == kInMilestone) {
        // The nearest one, so a person's own groups inside a milestone are theirs to make.
        for (const GanttItem *up = m.find(it.parent); up; up = m.find(up->parent))
            if (up->external && it.external && up->external->kind == kMilestone
                && up->external->connection == it.external->connection)
                return up->external->id;
        return QJsonValue(QJsonValue::Null);
    }
    return QJsonValue(QJsonValue::Undefined);
}

Result refresh(ChartProject &p, const QUuid &connectionID, const Fetched &fetched, const QDate &today)
{
    Result result;
    const Connection *found = External::findConnection(p, connectionID);
    if (!found || found->kind != kKind)
        return result;
    const Connection connection = *found;
    const bool grouped = groupsByMilestone(connection);
    const int home = homeSheet(p, connection);

    Context c{p, connectionID, {}};
    const QHash<QString, User> people = c.learn(fetched);

    QSet<int> touched;
    struct Landed {
        int sheet;
        QUuid item;
        QStringList fields;
    };
    QVector<Landed> landed;
    QVector<Issue> fresh;
    // GitLab's tasks whose issue is to be followed, once every issue is here to be in.
    struct Move {
        int sheet;
        QUuid item;
        QString parent;
    };
    QVector<Move> moves;
    QSet<QString> coming; // issues about to be added, to the home tab
    for (const Issue &i : fetched.issues)
        if (!i.isTask && i.movedTo.isEmpty() && c.find(kIssue, i.id).sheet < 0 && !External::isDismissed(connection, c.ref(kIssue, i.id, {}, {})))
            coming.insert(i.id);

    // The milestones already here.
    for (const Milestone &milestone : std::as_const(c.milestones)) {
        for (const auto &[part, field, value] :
             {std::tuple{QString(), kTitle, QJsonValue(milestone.title)}, std::tuple{kDuePart, kDue, dayValue(milestone.due)}}) {
            const auto at = c.find(kMilestone, milestone.id, part);
            if (at.sheet < 0)
                continue;
            ChartModel &m = p.sheets[at.sheet].chart;
            GanttItem &it = *m.find(at.item);
            const QJsonValue shown = chartValue(m, it, field);
            const auto outcome = External::settle(shown, value, it.external->synced.value(field), it.external->synced.value(kGuessed)[field]);
            if (outcome == External::Outcome::Clash) {
                result.clashes.push_back({p.sheets[at.sheet].id, it.id, field, shown, value});
            } else if (outcome == External::Outcome::Take || outcome == External::Outcome::Agree) {
                it.external->synced[field] = value;
                if (outcome == External::Outcome::Take) {
                    if (field == kTitle)
                        it.name = value.toString();
                    else if (!value.isNull())
                        it.start = milestone.due;
                    result.updated << it.id;
                }
                touched.insert(at.sheet);
                landed.push_back({at.sheet, it.id, {field}});
            }
        }
    }

    for (const Issue &issue : fetched.issues) {
        const auto at = c.find(kIssue, issue.id);
        if (at.sheet < 0) {
            if (!External::isDismissed(connection, c.ref(kIssue, issue.id, {}, {})) && issue.movedTo.isEmpty())
                fresh.push_back(issue);
            continue;
        }
        ChartModel &m = p.sheets[at.sheet].chart;
        GanttItem &it = *m.find(at.item);
        ExternalRef &ref = *it.external;
        ref.key = issue.key;
        ref.url = issue.url;
        ref.notFound = false;
        if (!issue.movedTo.isEmpty())
            result.moved << it.id;

        const QJsonObject values = gitlabValues(issue);
        QStringList taken, steady;
        noteType(ref, issue);
        bool isMovingIn = false;
        if (issue.parent && !isDerived(m, it, kParent, grouped)) {
            const QJsonValue shown = chartValue(m, it, kParent), value = values[kParent];
            const QJsonValue agreed = ref.synced.contains(kParent) ? ref.synced.value(kParent) : QJsonValue(QJsonValue::Null);
            const bool wasLeftOut = ref.synced.value(kGuessed).toObject().contains(kParent);
            const auto outcome = External::settle(shown, value, agreed, guessed(p, it, kParent, shown));
            if (outcome == External::Outcome::Clash)
                result.clashes.push_back({p.sheets[at.sheet].id, it.id, kParent, shown, value});
            else if (outcome != External::Outcome::Pending)
                ref.synced[kParent] = value;
            // Or there was no issue here for it to be in, and now there may be.
            if (outcome == External::Outcome::Take || (outcome == External::Outcome::Unchanged && wasLeftOut && shown != value)) {
                moves.push_back({at.sheet, it.id, *issue.parent});
                isMovingIn = !issue.parent->isEmpty()
                    && (!holder(c, at.sheet, it.id, *issue.parent).isNull() || (at.sheet == home && coming.contains(*issue.parent)));
            }
        }
        for (const QString &field : {kTitle, kStart, kDue, kState, kAssignees, kInMilestone}) {
            // What the chart works out for itself isn't compared.
            if (isDerived(m, it, field, grouped) || (field == kInMilestone && isMovingIn)) {
                ref.synced[field] = values[field];
                continue;
            }
            const QJsonValue shown = chartValue(m, it, field);
            switch (External::settle(shown, values[field], ref.synced.value(field), guessed(p, it, field, shown))) {
            case External::Outcome::Take:
                taken << field;
                break;
            case External::Outcome::Agree:
                ref.synced[field] = values[field];
                steady << field;
                break;
            case External::Outcome::Unchanged:
                steady << field;
                break;
            case External::Outcome::Pending:
                break;
            case External::Outcome::Clash:
                result.clashes.push_back({p.sheets[at.sheet].id, it.id, field, shown, values[field]});
                break;
            }
        }
        bool changed = !taken.isEmpty();
        if (changed && take(c, at.sheet, at.item, taken, values, people, &issue))
            result.backToFront << at.item;
        GanttItem &now = *m.find(at.item); // adding a milestone's summary can move the items
        for (const QString &field : std::as_const(taken))
            now.external->synced[field] = values[field];

        // A checklist only ever arrives: a figure somebody typed over it is theirs.
        const QJsonValue checklist = issue.checklist ? QJsonValue(*issue.checklist) : QJsonValue(QJsonValue::Undefined);
        const QJsonValue before = now.external->synced.value(kProgress);
        if (issue.isClosed || taken.contains(kState)) {
            if (issue.isClosed || !issue.checklist)
                now.external->synced.remove(kProgress);
            else
                now.external->synced[kProgress] = checklist;
        } else if (now.kind != ItemKind::Summary && issue.checklist && before != checklist
                   && qFuzzyCompare(1 + now.percentComplete, 1 + before.toDouble(0))) {
            changed |= !qFuzzyCompare(1 + now.percentComplete, 1 + *issue.checklist);
            now.percentComplete = *issue.checklist;
            now.external->synced[kProgress] = checklist;
        }
        if (changed) {
            result.updated << at.item;
            touched.insert(at.sheet);
            landed.push_back({at.sheet, at.item, taken + steady});
        }
    }

    // What's new, a milestone at a time by due date with the undated last, then the issues in
    // none; within each by start, then number.
    // An issue's own tasks come after them all, when it's there to hold them.
    auto isInside = [&](const Issue &i) {
        if (!grouped || !i.isTask || !i.parent || i.parent->isEmpty())
            return false;
        const auto at = c.find(kIssue, *i.parent);
        return coming.contains(*i.parent) || (at.sheet >= 0 && !holder(c, at.sheet, {}, *i.parent).isNull());
    };
    auto milestoneOf = [&](const Issue &i) { return grouped && i.milestone && !isInside(i) ? i.milestone->id : QString(); };
    auto rank = [&](const Issue &i) {
        const Milestone milestone = c.milestones.value(milestoneOf(i));
        const QDate never(9999, 12, 31);
        const QDate starts = i.start.isValid() ? i.start : i.due.isValid() ? guessedStart(p.sheets[home].chart, i.due) : never;
        return std::tuple(isInside(i), milestone.id.isEmpty(), milestone.due.isValid() ? milestone.due : never, milestone.id.toLongLong(),
                          starts, i.key.mid(1).toLongLong());
    };
    std::stable_sort(fresh.begin(), fresh.end(), [&](const Issue &a, const Issue &b) { return rank(a) < rank(b); });
    for (const Issue &issue : std::as_const(fresh)) {
        const QString milestone = milestoneOf(issue);
        const auto parent = isInside(issue) ? c.find(kIssue, *issue.parent) : Context::Place{};
        const int sheet = parent.sheet >= 0 ? parent.sheet : home;
        const QUuid summary = parent.sheet >= 0 ? parent.item : milestone.isEmpty() ? QUuid() : milestoneSummary(c, home, milestone);
        ChartModel &m = p.sheets[sheet].chart;
        if (parent.sheet >= 0)
            become(*m.find(summary), ItemKind::Summary);
        QDate start = issue.milestone && issue.milestone->start.isValid() ? issue.milestone->start : today;
        for (int i = 0; i < 365 && !isWorked(m, start); ++i)
            start = start.addDays(1);
        GanttItem t = GanttItem::make(ItemKind::Task, start,
                                      summary.isNull() ? lastRow(m) + 1 : openRowBelow(m, footOf(m, summary)));
        t.parent = summary;
        t.external = c.ref(kIssue, issue.id, issue.key, issue.url);
        const QUuid id = t.id;
        m.items.push_back(t);
        setSpan(m, m.items.last(), start, guessedDue(m, start));

        const QJsonObject values = gitlabValues(issue);
        const QStringList fields{kTitle, kStart, kDue, kState, kAssignees};
        if (take(c, sheet, id, fields, values, people, &issue, true))
            result.backToFront << id;
        ExternalRef &ref = *m.find(id)->external;
        ref.synced = values;
        noteType(ref, issue);
        if (issue.checklist && !issue.isClosed)
            ref.synced[kProgress] = *issue.checklist;
        result.added << id;
        touched.insert(sheet);
        landed.push_back({sheet, id, fields + QStringList{kInMilestone} + (issue.parent ? QStringList{kParent} : QStringList())});
    }

    for (const Move &move : std::as_const(moves)) {
        QUuid emptied;
        if (follow(c, move.sheet, move.item, move.parent, people, emptied)) {
            touched.insert(move.sheet);
            if (!result.updated.contains(move.item))
                result.updated << move.item;
        }
        landed.push_back({move.sheet, move.item, {kParent, kInMilestone}});
        if (!emptied.isNull())
            landed.push_back({move.sheet, emptied, {kStart, kDue, kAssignees}});
    }

    if (grouped)
        for (const Milestone &milestone : std::as_const(c.milestones)) {
            const int before = int(p.sheets[home].chart.items.size());
            addDueMark(c, milestone);
            if (p.sheets[home].chart.items.size() != before)
                touched.insert(home);
        }

    // Not found means deleted, or hidden from this token: there's no telling which, so the
    // task stays.
    for (ChartSheet &s : p.sheets)
        for (GanttItem &it : s.chart.items)
            if (it.external && it.external->connection == connectionID && it.external->kind == kIssue
                && fetched.notFound.contains(it.external->id)) {
                it.external->notFound = true;
                result.notFound << it.id;
            }

    settleSheets(p, touched);
    for (Landed &l : landed) {
        const ChartModel &m = p.sheets[l.sheet].chart;
        l.fields.removeIf([&](const QString &field) { return isDerived(m, *m.find(l.item), field, grouped); });
        recordGuesses(p.sheets[l.sheet].chart, l.item, l.fields);
    }
    return result;
}

void resolve(ChartProject &p, const Clash &clash, bool useGitLabs, const Fetched &fetched)
{
    const int sheet = p.indexOf(clash.sheet);
    GanttItem *it = sheet < 0 ? nullptr : p.sheets[sheet].chart.find(clash.item);
    if (!it || !it->external)
        return;
    if (useGitLabs) {
        if (it->kind == ItemKind::Milestone && clash.field == kDue) {
            if (!clash.gitlab.isNull())
                it->start = day(clash.gitlab);
        } else {
            Context c{p, it->external->connection, {}};
            const QHash<QString, User> people = c.learn(fetched);
            QUuid emptied;
            if (clash.field == kParent)
                follow(c, sheet, clash.item, clash.gitlab.toString(), people, emptied);
            else
                take(c, sheet, clash.item, {clash.field}, {{clash.field, clash.gitlab}}, people, nullptr);
        }
    }
    p.sheets[sheet].chart.find(clash.item)->external->synced[clash.field] = clash.gitlab;
    if (useGitLabs) {
        settleSheets(p, {sheet});
        recordGuesses(p.sheets[sheet].chart, clash.item, {clash.field});
    }
}

QVector<NameMatch> nameMatches(const ChartProject &p, const QUuid &connectionID, const Fetched &fetched)
{
    const Connection *connection = External::findConnection(p, connectionID);
    if (!connection)
        return {};
    ChartProject copy = p;
    const Context c{copy, connectionID, {}};
    QHash<QString, int> issues;
    QHash<QString, QVector<NameMatch>> tasks;
    for (const Issue &i : fetched.issues)
        ++issues[i.title];
    for (const ChartSheet &s : p.sheets)
        for (const GanttItem &it : s.chart.items)
            if (it.kind == ItemKind::Task)
                tasks[it.name].push_back({s.id, it.id, {}});
    QVector<NameMatch> out;
    for (const Issue &i : fetched.issues) {
        if (issues.value(i.title) != 1 || tasks.value(i.title).size() != 1 || c.find(kIssue, i.id).sheet >= 0
            || External::isDismissed(*connection, c.ref(kIssue, i.id, {}, {})))
            continue;
        NameMatch match = tasks.value(i.title).first();
        if (p.sheets[p.indexOf(match.sheet)].chart.find(match.item)->external)
            continue;
        match.issue = i;
        out.push_back(match);
    }
    return out;
}

void adopt(ChartProject &p, const QUuid &connection, const QVector<NameMatch> &matches)
{
    const Context c{p, connection, {}};
    for (const NameMatch &match : matches) {
        const int sheet = p.indexOf(match.sheet);
        GanttItem *it = sheet < 0 ? nullptr : p.sheets[sheet].chart.find(match.item);
        const ExternalRef ref = c.ref(kIssue, match.issue.id, match.issue.key, match.issue.url);
        if (!it || it->external || External::isHeld(p, ref))
            continue;
        it->external = ref;
        // What GitLab has nothing for is the chart's to offer, not a disagreement.
        const QJsonObject values = gitlabValues(match.issue);
        for (auto v = values.begin(); v != values.end(); ++v)
            if (v.value().isNull() || (v.value().isArray() && v.value().toArray().isEmpty()))
                it->external->synced[v.key()] = v.value();
    }
}

const Connection *existing(const ChartProject &p, const Connection &connection)
{
    for (const Connection &c : p.connections)
        if (c.kind == kKind && c.server == connection.server && c.project == connection.project)
            return &c;
    return nullptr;
}

bool isInUse(const ChartProject &p, const QUuid &connection)
{
    for (const ChartSheet &s : p.sheets)
        for (const GanttItem &it : s.chart.items)
            if (it.external && it.external->connection == connection)
                return true;
    return false;
}

QHash<QString, QString> issueNumbers(const ChartProject &p, const QUuid &connection)
{
    QHash<QString, QString> out;
    for (const ChartSheet &s : p.sheets)
        for (const GanttItem &it : s.chart.items)
            if (it.external && it.external->connection == connection && it.external->kind == kIssue)
                out.insert(it.external->id, it.external->key.mid(1));
    return out;
}

Result connect(ChartProject &p, Connection connection, const QString &title, const Fetched &fetched,
               const QVector<NameMatch> &matches, const QDate &today)
{
    if (const Connection *old = existing(p, connection)) {
        const QUuid id = old->id;
        p.connections.removeIf([&](const Connection &c) { return c.id == id; });
        connection.id = id;
    }
    QSet<QUuid> tabs;
    for (const NameMatch &m : matches)
        tabs.insert(m.sheet);
    QUuid home;
    if (tabs.size() == 1) {
        home = *tabs.cbegin();
        p.activeSheetID = home;
    } else {
        home = p.addSheet();
        p.renameSheet(home, title);
    }
    connection.options[QStringLiteral("tab")] = home.toString(QUuid::WithoutBraces).toUpper();
    p.connections.push_back(connection);
    adopt(p, connection.id, matches);
    return refresh(p, connection.id, fetched, today);
}

QString fieldName(const QString &field)
{
    if (field == kTitle)
        return QStringLiteral("Name");
    if (field == kStart)
        return QStringLiteral("Start");
    if (field == kDue)
        return QStringLiteral("Due date");
    if (field == kState)
        return QStringLiteral("State");
    if (field == kParent)
        return QStringLiteral("Parent");
    return field == kAssignees ? QStringLiteral("Assignees") : QStringLiteral("Milestone");
}

QString valueText(const ChartProject &p, const QUuid &sheetID, const QString &field, const QJsonValue &value, const Fetched &fetched)
{
    const QString none = QStringLiteral("None");
    if (field == kStart || field == kDue) {
        const QDate d = day(value);
        return d.isValid() ? QLocale().toString(d, QStringLiteral("d MMM yyyy")) : none;
    }
    if (field == kState)
        return value.toString() == QLatin1String("closed") ? QStringLiteral("Closed") : QStringLiteral("Open");
    if (field == kTitle)
        return value.toString();
    if (field == kParent) {
        if (!value.isString())
            return none;
        for (const ChartSheet &s : p.sheets)
            for (const GanttItem &it : s.chart.items)
                if (it.external && it.external->kind == kIssue && it.external->id == value.toString())
                    return it.external->key + QStringLiteral(" ") + it.name;
        for (const Issue &i : fetched.issues)
            if (i.id == value.toString())
                return i.key + QStringLiteral(" ") + i.title;
        return QStringLiteral("Another issue");
    }
    // A person or milestone: by the name GitLab has just given, or else the chart's.
    QHash<QString, QString> names;
    const int sheet = p.indexOf(sheetID);
    const QString kind = field == kAssignees ? kUser : kMilestone;
    if (sheet >= 0) {
        for (const Resource &r : p.sheets[sheet].chart.resources)
            if (r.external && r.external->kind == kind)
                names.insert(r.external->id, r.name);
        for (const GanttItem &it : p.sheets[sheet].chart.items)
            if (it.external && it.external->kind == kind && it.external->part.isEmpty())
                names.insert(it.external->id, it.name);
    }
    for (const Issue &i : fetched.issues) {
        for (const User &u : i.assignees)
            if (kind == kUser)
                names.insert(u.id, u.name);
        if (i.milestone && kind == kMilestone)
            names.insert(i.milestone->id, i.milestone->title);
    }
    QStringList out;
    if (value.isArray())
        for (const QJsonValue &v : value.toArray())
            out << names.value(v.toString(), QStringLiteral("Someone else"));
    else if (value.isString())
        out << names.value(value.toString(), QStringLiteral("Another milestone"));
    out.sort();
    return out.isEmpty() ? none : out.join(QStringLiteral(", "));
}

namespace {

// `pending` for an object already known to be the one that stands for its issue.
QVector<Change> changes(const ChartProject &p, const Connection &c, const ChartModel &m, const GanttItem &it)
{
    const ExternalRef &ref = *it.external;
    QStringList fields{kTitle, kStart, kDue, kState, kAssignees, kInMilestone, kParent};
    if (ref.kind == kMilestone)
        fields = QStringList{ref.part == kDuePart ? kDue : kTitle};
    QVector<Change> out;
    for (const QString &field : std::as_const(fields)) {
        const QJsonValue agreed = ref.synced.value(field);
        if (agreed.isUndefined() || isDerived(m, it, field, groupsByMilestone(c)))
            continue;
        const QJsonValue shown = chartValue(m, it, field);
        if (External::settle(shown, agreed, agreed, guessed(p, it, field, shown)) == External::Outcome::Pending)
            out.push_back({field, agreed, shown});
    }
    return out;
}

} // namespace

QVector<Change> pending(const ChartProject &p, const QUuid &sheetID, const QUuid &itemID)
{
    const int sheet = p.indexOf(sheetID);
    const GanttItem *it = sheet < 0 ? nullptr : p.sheets[sheet].chart.find(itemID);
    const Connection *c = it && it->external ? External::findConnection(p, it->external->connection) : nullptr;
    // A second object for one issue counts as unconnected.
    if (!c || c->kind != kKind || External::duplicates(p).contains(External::Duplicate{sheetID, itemID}))
        return {};
    return changes(p, *c, p.sheets[sheet].chart, *it);
}

// ---------------------------------------------------------------------------------------
// Sending changes back

Limits Limits::from(const QString &version, bool isEnterprise, const QString &plan)
{
    Limits l;
    const QStringList parts = version.split(QLatin1Char('.'));
    if (parts.size() >= 2)
        l.setsStart = std::pair(parts[0].toInt(), parts[1].toInt()) >= std::pair(19, 1);
    l.severalAssignees = isEnterprise && plan != QLatin1String("free");
    return l;
}

namespace {

// The first of the people on a task, in the order they're allocated, and the names of the rest.
std::pair<QJsonValue, QStringList> firstAssignee(const ChartModel &m, const GanttItem &it, const QUuid &connection)
{
    QStringList left;
    QString first;
    for (const QUuid &id : it.resourceIDs) {
        const Resource *r = m.findResource(id);
        if (!r || !r->external || r->external->connection != connection || r->external->kind != kUser)
            continue;
        if (first.isEmpty())
            first = r->external->id;
        else
            left << r->name;
    }
    return {idsValue(first.isEmpty() ? QStringList() : QStringList{first}), left};
}

void put(QJsonObject &body, const QString &field, const QJsonValue &value)
{
    if (field == kTitle) {
        body[QStringLiteral("title")] = value;
    } else if (field == kStart || field == kDue) {
        body[field == kStart ? QStringLiteral("start_date") : QStringLiteral("due_date")] = value;
    } else if (field == kState) {
        body[QStringLiteral("state_event")] = value.toString() == kClosed ? QStringLiteral("close") : QStringLiteral("reopen");
    } else if (field == kAssignees) {
        QJsonArray ids;
        for (const QString &id : textList(value))
            ids.append(id.toLongLong());
        body[QStringLiteral("assignee_ids")] = ids;
    } else if (field == kInMilestone) {
        body[QStringLiteral("milestone_id")] = value.toString().toLongLong(); // 0 is none
    }
}

QVector<Draft> drafts(const ChartProject &p, const Connection &c, const Limits &limits)
{
    QVector<Draft> out;
    const QUuid home = QUuid::fromString(c.options[QStringLiteral("tab")].toString());
    const bool grouped = groupsByMilestone(c);
    for (const ChartSheet &s : p.sheets) {
        QVector<const GanttItem *> items;
        for (const GanttItem &it : s.chart.items)
            if (it.kind == ItemKind::Task && !it.external && !it.name.trimmed().isEmpty())
                items << &it;
        std::stable_sort(items.begin(), items.end(), [](auto *a, auto *b) { return a->row < b->row; });
        for (const GanttItem *each : std::as_const(items)) {
            // As it would read if it stood for something there.
            GanttItem it = *each;
            it.external = ExternalRef{};
            it.external->connection = c.id;
            it.external->kind = kIssue;
            // Inside an issue it's one of that one's tasks.
            const QJsonValue parent = chartValue(s.chart, it, kParent);
            if (grouped && parent.isString())
                it.external->synced[kType] = kTask;
            if (s.id != home && chartValue(s.chart, it, kInMilestone).isNull() && !(grouped && parent.isString()))
                continue;
            Draft d{s.id, it.id, it.name.trimmed(), {}, {}, it.notes};
            for (const QString &field : {kTitle, kStart, kDue, kAssignees, kInMilestone, kParent}) {
                if (isDerived(s.chart, it, field, grouped))
                    continue;
                const QJsonValue value = chartValue(s.chart, it, field);
                d.chart[field] = value;
                if (field == kStart && !limits.setsStart)
                    continue;
                d.sent[field] = field == kAssignees && !limits.severalAssignees ? firstAssignee(s.chart, it, c.id).first : value;
            }
            d.sent[kTitle] = d.name;
            out << d;
        }
    }
    return out;
}

} // namespace

namespace {

// Each changed date, as GitLab has it, gathered by the thing it belongs to.
template <typename T>
QVector<Outline> outlinesOf(const ChartProject &p, const QVector<T> &changes, QJsonValue T::*theirs, bool isGoing)
{
    QVector<Outline> out;
    QHash<QUuid, QJsonObject> dates;
    for (const T &c : changes) {
        if (c.field != kStart && c.field != kDue)
            continue;
        if (!dates.contains(c.item))
            out.push_back({c.sheet, c.item, {}, {}, isGoing});
        dates[c.item][c.field] = c.*theirs;
    }
    const auto place = [&](Outline &o) {
        const int sheet = p.indexOf(o.sheet);
        const GanttItem *it = sheet < 0 ? nullptr : p.sheets[sheet].chart.find(o.item);
        if (!it || !it->external)
            return false;
        // A date that isn't among them is the one last agreed.
        const QJsonObject changed = dates[o.item], synced = it->external->synced;
        const QDate start = day(changed.contains(kStart) ? changed[kStart] : synced[kStart]);
        const QDate due = day(changed.contains(kDue) ? changed[kDue] : synced[kDue]);
        if (it->kind == ItemKind::Milestone) {
            o.start = o.finish = due.isValid() ? due : start;
            return o.start.isValid() && o.start != it->start;
        }
        if (!start.isValid() && !due.isValid())
            return false; // nowhere to show it
        // One GitLab has none of is left to the bar's own length.
        const int length = std::max(1, int(it->duration));
        o.start = start.isValid() ? start : due.addDays(1 - length);
        o.finish = due.isValid() ? due.addDays(1) : start.addDays(length);
        if (o.finish <= o.start) { // back to front
            o.start = due;
            o.finish = start.addDays(1);
        }
        return o.start != it->start || o.finish != it->finish();
    };
    QVector<Outline> placed;
    for (Outline &o : out)
        if (place(o))
            placed << o;
    return placed;
}

} // namespace

QVector<Outline> outlines(const ChartProject &p, const QVector<Clash> &clashes) { return outlinesOf(p, clashes, &Clash::gitlab, false); }
QVector<Outline> outlines(const ChartProject &p, const QVector<Offer> &offers) { return outlinesOf(p, offers, &Offer::agreed, true); }

QJsonObject Draft::body() const
{
    QJsonObject body;
    for (auto it = sent.begin(); it != sent.end(); ++it)
        if (!it.value().isNull() && !(it.value().isArray() && it.value().toArray().isEmpty()))
            put(body, it.key(), it.value());
    // What puts it in its issue is a request of its own.
    if (sent.value(kParent).isString())
        body[QStringLiteral("issue_type")] = kTask;
    if (!notes.trimmed().isEmpty()) {
        // GitLab carries out a line such as "/close" or "/assign @somebody", with the rights of
        // whoever's token it is, and a chart's notes can be anybody's. Escaped, it reads the same.
        static const QRegularExpression command(QStringLiteral("^([ \\t]*)/(?=[A-Za-z])"), QRegularExpression::MultilineOption);
        body[QStringLiteral("description")] = QString(notes).replace(command, QStringLiteral("\\1\\/"));
    }
    return body;
}

QString draftText(const ChartProject &p, const Draft &draft)
{
    QStringList dates, parts;
    for (const QString &field : {kStart, kDue})
        if (draft.sent.contains(field) && !dates.contains(valueText(p, draft.sheet, field, draft.sent[field])))
            dates << valueText(p, draft.sheet, field, draft.sent[field]);
    if (!dates.isEmpty())
        parts << dates.join(QStringLiteral(" to "));
    for (const QString &field : {kAssignees, kInMilestone, kParent})
        if (const QJsonValue v = draft.sent[field]; v.isString() || !v.toArray().isEmpty())
            parts << (field == kParent ? QStringLiteral("in ") : QString()) + valueText(p, draft.sheet, field, v);
    return parts.join(QStringLiteral(", "));
}

void recordCreated(ChartProject &p, const QUuid &connection, const Draft &draft, const Issue &issue)
{
    const ExternalRef ref = Context{p, connection, {}}.ref(kIssue, issue.id, issue.key, issue.url);
    if (!External::canKeep(p, ref)) // a state from before it was connected, or that has it already
        return;
    for (ChartSheet &s : p.sheets)
        if (GanttItem *it = s.chart.find(draft.item); it && !it->external) {
            it->external = ref;
            it->external->synced = gitlabValues(issue);
            noteType(*it->external, issue);
            if (issue.isTask && !issue.parent)
                it->external->synced[kParent] = QJsonValue(QJsonValue::Null); // a new one is in nothing
            // What GitLab can't hold isn't a change to offer.
            QJsonObject guesses;
            for (auto v = draft.chart.begin(); v != draft.chart.end(); ++v)
                if (draft.sent.value(v.key()) != v.value() && v.key() != kTitle)
                    guesses[v.key()] = v.value();
            if (!guesses.isEmpty())
                it->external->synced[kGuessed] = guesses;
            return;
        }
}

bool isKnown(const ChartProject &p, const QUuid &connection, const Issue &issue)
{
    ExternalRef ref;
    ref.connection = connection;
    ref.kind = kIssue;
    ref.id = issue.id;
    const Connection *c = External::findConnection(p, connection);
    return External::isHeld(p, ref) || (c && External::isDismissed(*c, ref));
}

Review review(const ChartProject &p, const QUuid &connectionID, const Limits &limits)
{
    Review out;
    const Connection *c = External::findConnection(p, connectionID);
    if (!c || c->kind != kKind)
        return out;
    const auto twice = External::duplicates(p);
    out.drafts = drafts(p, *c, limits);
    int starts = 0, missing = 0;
    QStringList unsent, groups;
    for (const ChartSheet &s : p.sheets) {
        QVector<const GanttItem *> items;
        for (const GanttItem &it : s.chart.items)
            if (it.external && it.external->connection == connectionID && !twice.contains(External::Duplicate{s.id, it.id}))
                items << &it;
        std::stable_sort(items.begin(), items.end(), [](auto *a, auto *b) { return a->row < b->row; });
        for (const GanttItem *it : std::as_const(items)) {
            const auto list = changes(p, *c, s.chart, *it);
            if (list.isEmpty())
                continue;
            const ExternalRef &ref = *it->external;
            if (ref.notFound) {
                ++missing;
                continue;
            }
            if (ref.kind == kMilestone && QUrl(ref.url).path().startsWith(QLatin1String("/groups/"))) {
                groups << it->name;
                continue;
            }
            for (const Change &change : list) {
                Offer o{s.id, it->id, ref, change.field, change.agreed, change.chart, change.chart};
                if (change.field == kStart && !limits.setsStart) {
                    ++starts;
                    continue;
                }
                if (change.field == kAssignees && !limits.severalAssignees && change.chart.toArray().size() > 1) {
                    const auto [first, left] = firstAssignee(s.chart, *it, connectionID);
                    unsent << QStringLiteral("%1 (%2)").arg(left.join(QStringLiteral(", ")), it->name);
                    o.value = first;
                    if (o.value == o.agreed)
                        continue;
                }
                o.isTicked = !(change.field == kState && change.chart.toString() == kOpened);
                out.offers << o;
            }
        }
    }
    // Said only beside something to do, since it's no change to send.
    int inside = 0;
    if (groupsByMilestone(*c) && !out.isEmpty())
        for (const ChartSheet &s : p.sheets)
            for (const GanttItem &it : s.chart.items)
                inside += it.external && it.external->connection == connectionID && it.external->kind == kIssue && !isTask(it)
                    && chartValue(s.chart, it, kParent).isString();
    if (inside > 0)
        out.notes << QStringLiteral("GitLab puts only its tasks inside an issue, so %1 inside another stays so on the chart alone.")
                         .arg(inside == 1 ? QStringLiteral("the issue") : QStringLiteral("each of %1 issues").arg(inside));
    if (starts > 0)
        out.notes << QStringLiteral("This GitLab is too old to be sent start dates, so %1 stays on the chart.")
                         .arg(starts == 1 ? QStringLiteral("1 changed start") : QStringLiteral("those of %1 tasks").arg(starts));
    if (!unsent.isEmpty())
        out.notes << QStringLiteral("This GitLab takes one assignee for each issue. Not sent: %1.").arg(unsent.join(QStringLiteral("; ")));
    if (!groups.isEmpty())
        out.notes << QStringLiteral("Milestones that belong to a group can't be changed from one of its projects: %1.")
                         .arg(groups.join(QStringLiteral(", ")));
    if (missing > 0)
        out.notes << QStringLiteral("%1 not found when last refreshed, so %2 left out.")
                         .arg(missing == 1 ? QStringLiteral("1 changed object was") : QStringLiteral("%1 changed objects were").arg(missing),
                              missing == 1 ? QStringLiteral("it's") : QStringLiteral("they're"));
    return out;
}

QJsonObject values(const Issue &issue) { return gitlabValues(issue); }
QJsonObject values(const Milestone &m) { return {{kTitle, m.title}, {kDue, dayValue(m.due)}}; }

Step step(const QVector<Offer> &offers, const QJsonObject &now)
{
    Step out;
    for (const Offer &o : offers) {
        const QJsonValue current = now.value(o.field);
        if (current == o.value) {
            out.already << o;
            continue;
        }
        if (current != o.agreed) {
            out.clashes.push_back({o.sheet, o.item, o.field, o.chart, current});
            continue;
        }
        out.sending << o;
        put(out.body, o.field, o.value);
    }
    return out;
}

void recordPushed(ChartProject &p, const Offer &offer, const QJsonValue &value, const std::optional<double> &checklist)
{
    for (ChartSheet &s : p.sheets)
        for (GanttItem &it : s.chart.items) {
            if (!it.external || !it.external->matches(offer.ref))
                continue;
            QJsonObject &synced = it.external->synced;
            synced[offer.field] = value;
            // What was drawn for want of a value isn't a guess once there is one; what GitLab
            // can't hold all of is remembered, or it would be offered for ever.
            QJsonObject guesses = synced.value(kGuessed).toObject();
            if (value == offer.chart)
                guesses.remove(offer.field);
            else
                guesses[offer.field] = offer.chart;
            if (guesses.isEmpty())
                synced.remove(kGuessed);
            else
                synced[kGuessed] = guesses;
            // A reopened issue's figure is the person's, so its checklist isn't followed.
            if (offer.field == kState) {
                if (value.toString() == kOpened && checklist)
                    synced[kProgress] = *checklist;
                else
                    synced.remove(kProgress);
            }
        }
}

QVector<Connection> connectionsOn(const ChartProject &p, const QUuid &sheetID)
{
    QVector<Connection> out;
    const int sheet = p.indexOf(sheetID);
    if (sheet < 0)
        return out;
    const QVector<GanttItem> &items = p.sheets[sheet].chart.items;
    for (const Connection &c : p.connections)
        if (c.kind == kKind
            && (QUuid::fromString(c.options[QStringLiteral("tab")].toString()) == sheetID
                || std::any_of(items.cbegin(), items.cend(), [&](const GanttItem &it) { return it.external && it.external->connection == c.id; })))
            out.push_back(c);
    return out;
}

} // namespace GitLab
