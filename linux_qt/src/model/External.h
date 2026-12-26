#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QUrl>
#include <QUuid>
#include <QVector>
#include <optional>

struct ChartProject;

// What a chart's objects stand for somewhere else (docs/spec/external-ids.md).

// Somewhere objects come from: a GitLab project, or an imported file. Listed by the project
// and shared by its tabs. Never holds a token, or anything else that is the person's own.
struct Connection {
    QUuid id;
    QString kind;        // "gitlab", "file"…; one this build doesn't know is kept and ignored
    QString name;        // what the person sees
    QString server;      // a tracker's base address
    QString project;     // its numeric project ID there, as text
    QString projectPath; // for display only, since a path can be renamed
    QJsonObject options; // kind-specific choices
    QDateTime lastRefreshed;
    // The JSON it was read from; see GanttItem::source.
    QJsonObject source;

    static Connection fromJson(const QJsonObject &o);
    QJsonObject toJson() const;
    bool operator==(const Connection &) const = default;
};

// The one thing elsewhere that an object or a resource stands for.
struct ExternalRef {
    QUuid connection;
    QString kind; // "issue", "milestone", "user", "row"…
    QString id;   // its permanent ID there, not the number people use
    QString key;  // how people refer to it ("#42")
    QString url;
    QString part; // only when two objects stand for one thing
    // Each shared field's value when the two sides last matched, in the other side's terms.
    QJsonObject synced;
    // The other side said there's no such thing when last asked (deleted, or hidden from us).
    bool notFound = false;
    QJsonObject source;

    // Whether the two stand for the same thing. Names never come into it.
    bool matches(const ExternalRef &o) const
    {
        return connection == o.connection && kind == o.kind && id == o.id && part == o.part;
    }

    // Nothing when `v` isn't a reference this build can use, which its owner then keeps in
    // its own source untouched.
    static std::optional<ExternalRef> fromJson(const QJsonValue &v);
    QJsonObject toJson() const;
    bool operator==(const ExternalRef &) const = default;
};

namespace External {

// How one field stands between the chart and the other side.
enum class Outcome {
    Unchanged, // neither moved
    Take,      // the other side changed: take its value, and agree on it
    Pending,   // the chart changed: a change waiting to be pushed
    Agree,     // both changed, to the same value
    Clash,     // both changed, differently: keep the chart's, and ask
};

// The settling table. All in the other side's terms; `agreed` is Undefined for a field never
// agreed. `guessed` is what was made up to draw a missing value (Undefined for none): a
// chart still showing it hasn't been changed by anybody.
Outcome settle(const QJsonValue &chart, const QJsonValue &other, const QJsonValue &agreed,
               const QJsonValue &guessed = QJsonValue(QJsonValue::Undefined));

const Connection *findConnection(const ChartProject &p, const QUuid &id);

// Whether some object on any tab already stands for `ref`.
bool isHeld(const ChartProject &p, const ExternalRef &ref);
// Whether an object cut and pasted into `p` may keep its reference: the project lists its
// connection, and nothing there already holds it.
bool canKeep(const ChartProject &p, const ExternalRef &ref);

// An object or resource whose reference an earlier one already holds, in a file that breaks
// the one-object-each rule. It is treated as unconnected.
struct Duplicate {
    QUuid sheet;
    QUuid owner;
    bool operator==(const Duplicate &) const = default;
};
QVector<Duplicate> duplicates(const ChartProject &p);

// What was deleted from the chart, or disconnected, remembered in its connection's options so
// that a refresh doesn't bring it back.
bool isDismissed(const Connection &c, const ExternalRef &ref);
// Called after every edit: remembers each reference that went from a tab still there, and
// forgets any that came back (a cut and paste).
void settleDismissed(ChartProject &after, const ChartProject &before);

// Lets a refresh bring back everything dismissed. How many that is.
int dismissedCount(const Connection &c);
void forgetDismissed(Connection &c);

// The page a reference is of, if it's on its connection's own server: a file can hold any
// address, and only that one is somewhere the person chose to go.
QUrl page(const ChartProject &p, const ExternalRef &ref);

// Forgets a connection and everything that stands for something in it. The objects stay.
void removeConnection(ChartProject &p, const QUuid &id);

} // namespace External
