#pragma once

#include "ChartProject.h"

#include <QDate>
#include <QHash>
#include <QJsonArray>
#include <QStringList>

// What a GitLab project's issues become on a chart (docs/spec/gitlab.md). Takes what was
// fetched as values and edits a project, so it needs no network and no server to test.
namespace GitLab {

inline const QString kKind = QStringLiteral("gitlab");

struct User {
    QString id;
    QString name;
};

struct Milestone {
    QString id;
    QString title;
    QString url;
    QDate start;
    QDate due;

    static std::optional<Milestone> fromJson(const QJsonObject &o);
};

struct Issue {
    QString id;  // the global one, which survives a move between projects
    QString key; // "#42"
    QString url;
    QString title;
    QDate start;
    QDate due;
    bool isClosed = false;
    // The share of the description's checklist done, when it has one.
    std::optional<double> checklist;
    QVector<User> assignees;
    std::optional<Milestone> milestone;
    // Where it went, if it was moved to another project.
    QString movedTo;

    // One of GitLab's tasks, which an issue can hold; and the ID of the one holding it, empty
    // for none, or nothing where that isn't known (REST doesn't say).
    bool isTask = false;
    std::optional<QString> parent;

    // From 19.7, a guard against somebody else changing the title in between.
    QJsonValue lockVersion = QJsonValue(QJsonValue::Undefined);

    // From one entry of GET /projects/:id/issues; nothing if it isn't an issue.
    static std::optional<Issue> fromJson(const QJsonObject &o);
};

struct Fetched {
    QVector<Issue> issues;
    // Issues on the chart that the server answered "not found" for.
    QSet<QString> notFound;

    static Fetched fromJson(const QJsonArray &issues);
};

// A field changed on both sides, differently. Values are in GitLab's terms.
struct Clash {
    QUuid sheet;
    QUuid item;
    QString field; // "title", "start", "due", "assignees", "milestone"
    QJsonValue chart;
    QJsonValue gitlab;
};

struct Result {
    QList<QUuid> added;
    QList<QUuid> updated;
    QVector<Clash> clashes;
    QList<QUuid> notFound;
    QList<QUuid> moved;
    QList<QUuid> backToFront; // due before they start: drawn as a day, on the due date
};

// Settles what was fetched against the project as it is now, adding what's new. Neither
// overwrites a change waiting to be pushed nor deletes anything. Fetching the same again
// changes nothing.
Result refresh(ChartProject &p, const QUuid &connection, const Fetched &fetched, const QDate &today);

// Settles one clash: takes GitLab's value, or keeps the chart's as a change to be pushed.
// `fetched` is what it was found in, naming a person or milestone the chart hasn't met.
void resolve(ChartProject &p, const Clash &clash, bool useGitLabs, const Fetched &fetched = {});

// Unconnected tasks with the same name as an issue about to be added, where the name appears
// once on each side: offered to the person, never matched by itself.
struct NameMatch {
    QUuid sheet;
    QUuid item;
    Issue issue;
};

// Connects the project to a GitLab one: a new tab after the one in front, named after it and
// holding its issues, with `matches` (see nameMatches) connected where they are instead. When
// everything matched is on one tab, that tab is the connection's and none is made.
// `connection` replaces one to the same place that nothing stands for any more.
Result connect(ChartProject &p, Connection connection, const QString &title, const Fetched &fetched,
               const QVector<NameMatch> &matches, const QDate &today);
// The connection already listed for the same server and project, if any.
const Connection *existing(const ChartProject &p, const Connection &connection);
// Whether anything on the chart stands for something in it.
bool isInUse(const ChartProject &p, const QUuid &connection);
// The issues on the chart, by ID, with their numbers: what a refresh must ask after.
QHash<QString, QString> issueNumbers(const ChartProject &p, const QUuid &connection);

// "Due date", and a value of it as a person would read it.
QString fieldName(const QString &field);
QString valueText(const ChartProject &p, const QUuid &sheet, const QString &field, const QJsonValue &value, const Fetched &fetched = {});

// What the chart has changed on one object since the two sides last agreed: what a push would
// offer to send. Values are in GitLab's terms.
struct Change {
    QString field;
    QJsonValue agreed;
    QJsonValue chart;
};
QVector<Change> pending(const ChartProject &p, const QUuid &sheet, const QUuid &item);

// What a server can take, from its /metadata. Unknown is taken to mean it can, since a push
// checks what came back.
struct Limits {
    bool setsStart = true;        // through REST, from 19.1
    bool severalAssignees = true; // Premium and Ultimate
    static Limits from(const QString &version, bool isEnterprise, const QString &plan);
};

// One change that could be sent, as the review lists it. Values are in GitLab's terms.
struct Offer {
    QUuid sheet;
    QUuid item;
    ExternalRef ref;
    QString field;
    QJsonValue agreed;
    QJsonValue chart;
    QJsonValue value; // what's sent: the chart's, or as much of it as GitLab can hold
    // Not for reopening an issue, which is as often a correction to the plan.
    bool isTicked = true;
};
// A task that stands for nothing, and could be made an issue: inside one of the connection's
// milestones, or on the tab its new issues land on.
struct Draft {
    QUuid sheet;
    QUuid item;
    QString name;
    QJsonObject chart; // what the chart has for each field, in GitLab's terms
    QJsonObject sent;  // as much of it as GitLab can hold
    QString notes;     // its description

    QJsonObject body() const; // of the request that makes it
};
struct Review {
    QVector<Offer> offers; // those about one thing together
    QVector<Draft> drafts; // never ticked to begin with
    QStringList notes;     // what can't be sent, and why
    bool isEmpty() const { return offers.isEmpty() && drafts.isEmpty() && notes.isEmpty(); }
};
Review review(const ChartProject &p, const QUuid &connection, const Limits &limits);

// What GitLab holds for each field, to compare with what's agreed.
QJsonObject values(const Issue &issue);
QJsonObject values(const Milestone &milestone);

// What to do about `offers`, all for one thing, now that it's been read again.
struct Step {
    QVector<Offer> sending;
    QVector<Offer> already; // GitLab has the same value by now
    QVector<Clash> clashes; // or another
    QJsonObject body;       // of the one request that sends them
};
Step step(const QVector<Offer> &offers, const QJsonObject &now);

// Records that GitLab holds `value` for what was offered. Done to every state in the undo
// history, or undoing past a push would read as news from GitLab.
void recordPushed(ChartProject &p, const Offer &offer, const QJsonValue &value, const std::optional<double> &checklist = {});

// Where GitLab has something the chart has elsewhere, shown as an outline behind it while
// clashes are settled or changes reviewed. Never saved, copied, or printed.
struct Outline {
    QUuid sheet;
    QUuid item;
    QDate start;
    QDate finish;         // the midnight after its last day; a milestone's own day
    bool isGoing = false; // waiting to be sent: GitLab's are to become the chart's
    bool operator==(const Outline &) const = default;
};
// One for each thing whose dates are among these, where GitLab's differ from the chart's.
QVector<Outline> outlines(const ChartProject &p, const QVector<Clash> &clashes);
QVector<Outline> outlines(const ChartProject &p, const QVector<Offer> &offers);

// "4 Jan 2027 to 8 Jan 2027, Ana Reyes": what an issue would be made with.
QString draftText(const ChartProject &p, const Draft &draft);
// Records that `issue` was made from a task, which stands for it from now on. Done to every
// state in the undo history, like recordPushed.
void recordCreated(ChartProject &p, const QUuid &connection, const Draft &draft, const Issue &issue);
// Whether something on the chart stands for an issue, or it was turned away.
bool isKnown(const ChartProject &p, const QUuid &connection, const Issue &issue);

// The GitLab connections with something on `sheet`, or whose new issues land there.
QVector<Connection> connectionsOn(const ChartProject &p, const QUuid &sheet);

// Finds them.
QVector<NameMatch> nameMatches(const ChartProject &p, const QUuid &connection, const Fetched &fetched);
// Connects them. The next refresh settles what differs.
void adopt(ChartProject &p, const QUuid &connection, const QVector<NameMatch> &matches);

// A field of a connected object as the chart has it, in GitLab's terms.
QJsonValue chartValue(const ChartModel &m, const GanttItem &it, const QString &field);

} // namespace GitLab
