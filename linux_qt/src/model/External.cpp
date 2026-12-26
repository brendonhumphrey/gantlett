#include "External.h"

#include "ChartProject.h"

#include <QHash>
#include <QJsonArray>
#include <QSet>

namespace {

QString macUuid(const QUuid &id) { return id.toString(QUuid::WithoutBraces).toUpper(); }

// Text is written only when it differs from what was read, and an empty one not at all.
void setText(QJsonObject &o, const QString &key, const QString &value)
{
    if (o.value(key).toString() == value)
        return;
    if (value.isEmpty())
        o.remove(key);
    else
        o[key] = value;
}

void setObject(QJsonObject &o, const QString &key, const QJsonObject &value)
{
    if (o.value(key).toObject() == value)
        return;
    if (value.isEmpty())
        o.remove(key);
    else
        o[key] = value;
}

} // namespace

Connection Connection::fromJson(const QJsonObject &o)
{
    Connection c;
    c.id = QUuid::fromString(o[QStringLiteral("id")].toString());
    c.kind = o[QStringLiteral("kind")].toString();
    c.name = o[QStringLiteral("name")].toString();
    c.server = o[QStringLiteral("server")].toString();
    c.project = o[QStringLiteral("project")].toString();
    c.projectPath = o[QStringLiteral("projectPath")].toString();
    c.options = o[QStringLiteral("options")].toObject();
    c.lastRefreshed = QDateTime::fromString(o[QStringLiteral("lastRefreshed")].toString(), Qt::ISODate);
    c.source = o;
    return c;
}

QJsonObject Connection::toJson() const
{
    QJsonObject o = source;
    if (QUuid::fromString(o.value(QStringLiteral("id")).toString()) != id)
        o[QStringLiteral("id")] = macUuid(id);
    setText(o, QStringLiteral("kind"), kind);
    setText(o, QStringLiteral("name"), name);
    setText(o, QStringLiteral("server"), server);
    setText(o, QStringLiteral("project"), project);
    setText(o, QStringLiteral("projectPath"), projectPath);
    setObject(o, QStringLiteral("options"), options);
    if (QDateTime::fromString(o.value(QStringLiteral("lastRefreshed")).toString(), Qt::ISODate) != lastRefreshed)
        setText(o, QStringLiteral("lastRefreshed"),
                lastRefreshed.isValid() ? lastRefreshed.toUTC().toString(Qt::ISODate) : QString());
    return o;
}

std::optional<ExternalRef> ExternalRef::fromJson(const QJsonValue &v)
{
    const QJsonObject o = v.toObject();
    ExternalRef r;
    r.connection = QUuid::fromString(o[QStringLiteral("connection")].toString());
    r.kind = o[QStringLiteral("kind")].toString();
    r.id = o[QStringLiteral("id")].toString();
    if (r.connection.isNull() || r.kind.isEmpty() || r.id.isEmpty())
        return std::nullopt;
    r.key = o[QStringLiteral("key")].toString();
    r.url = o[QStringLiteral("url")].toString();
    r.part = o[QStringLiteral("part")].toString();
    r.synced = o[QStringLiteral("synced")].toObject();
    r.notFound = o[QStringLiteral("notFound")].toBool(false);
    r.source = o;
    return r;
}

QJsonObject ExternalRef::toJson() const
{
    QJsonObject o = source;
    if (QUuid::fromString(o.value(QStringLiteral("connection")).toString()) != connection)
        o[QStringLiteral("connection")] = macUuid(connection);
    setText(o, QStringLiteral("kind"), kind);
    setText(o, QStringLiteral("id"), id);
    setText(o, QStringLiteral("key"), key);
    setText(o, QStringLiteral("url"), url);
    setText(o, QStringLiteral("part"), part);
    setObject(o, QStringLiteral("synced"), synced);
    if (notFound)
        o[QStringLiteral("notFound")] = true;
    else
        o.remove(QStringLiteral("notFound"));
    return o;
}

namespace External {

Outcome settle(const QJsonValue &chart, const QJsonValue &other, const QJsonValue &agreed, const QJsonValue &guessed)
{
    const bool otherChanged = other != agreed;
    const bool chartChanged = chart != agreed && (guessed.isUndefined() || chart != guessed);
    if (!chartChanged)
        return otherChanged ? Outcome::Take : Outcome::Unchanged;
    if (!otherChanged)
        return Outcome::Pending;
    return chart == other ? Outcome::Agree : Outcome::Clash;
}

const Connection *findConnection(const ChartProject &p, const QUuid &id)
{
    if (id.isNull())
        return nullptr;
    for (const Connection &c : p.connections)
        if (c.id == id)
            return &c;
    return nullptr;
}

bool isHeld(const ChartProject &p, const ExternalRef &ref)
{
    for (const ChartSheet &s : p.sheets)
        for (const GanttItem &it : s.chart.items)
            if (it.external && it.external->matches(ref))
                return true;
    return false;
}

bool canKeep(const ChartProject &p, const ExternalRef &ref)
{
    return findConnection(p, ref.connection) && !isHeld(p, ref);
}

QVector<Duplicate> duplicates(const ChartProject &p)
{
    QVector<Duplicate> out;
    auto collect = [&out](QVector<const ExternalRef *> &seen, const std::optional<ExternalRef> &ref, const QUuid &sheet,
                          const QUuid &owner) {
        if (!ref)
            return;
        for (const ExternalRef *s : std::as_const(seen))
            if (s->matches(*ref)) {
                out.push_back({sheet, owner});
                return;
            }
        seen.push_back(&*ref);
    };
    // One object in the whole project, but one resource in each chart, since a chart has its
    // own resources.
    QVector<const ExternalRef *> objects;
    for (const ChartSheet &s : p.sheets) {
        for (const GanttItem &it : s.chart.items)
            collect(objects, it.external, s.id, it.id);
        QVector<const ExternalRef *> people;
        for (const Resource &r : s.chart.resources)
            collect(people, r.external, s.id, r.id);
    }
    return out;
}

namespace {

const QString kDismissed = QStringLiteral("dismissed");

QString dismissedKey(const ExternalRef &ref)
{
    const QString key = ref.kind + QLatin1Char('/') + ref.id;
    return ref.part.isEmpty() ? key : key + QLatin1Char('/') + ref.part;
}

// What each connection's objects stand for, on the tabs `on` lists.
QHash<QUuid, QSet<QString>> held(const ChartProject &p, const ChartProject *on = nullptr)
{
    QHash<QUuid, QSet<QString>> out;
    for (const ChartSheet &s : p.sheets)
        if (!on || on->indexOf(s.id) >= 0)
            for (const GanttItem &it : s.chart.items)
                if (it.external)
                    out[it.external->connection].insert(dismissedKey(*it.external));
    return out;
}

} // namespace

bool isDismissed(const Connection &c, const ExternalRef &ref)
{
    return c.options.value(kDismissed).toArray().contains(dismissedKey(ref));
}

void settleDismissed(ChartProject &after, const ChartProject &before)
{
    if (after.connections.isEmpty())
        return;
    // A tab deleted whole isn't its issues being turned away one by one.
    const auto was = held(before, &after);
    const auto is = held(after);
    for (Connection &c : after.connections) {
        const QJsonArray list = c.options.value(kDismissed).toArray();
        QSet<QString> gone = was.value(c.id) - is.value(c.id);
        QJsonArray next;
        for (const QJsonValue &v : list)
            if (!is.value(c.id).contains(v.toString())) {
                next.append(v);
                gone.remove(v.toString());
            }
        QStringList added(gone.begin(), gone.end());
        added.sort();
        for (const QString &key : std::as_const(added))
            next.append(key);
        if (next == list)
            continue;
        if (next.isEmpty())
            c.options.remove(kDismissed);
        else
            c.options[kDismissed] = next;
    }
}

int dismissedCount(const Connection &c) { return int(c.options.value(kDismissed).toArray().size()); }
void forgetDismissed(Connection &c) { c.options.remove(kDismissed); }

QUrl page(const ChartProject &p, const ExternalRef &ref)
{
    const Connection *c = findConnection(p, ref.connection);
    if (!c)
        return {};
    const QUrl url(ref.url, QUrl::StrictMode), server(c->server, QUrl::StrictMode);
    const bool isWeb = url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http");
    auto port = [](const QUrl &u) { return u.port(u.scheme() == QLatin1String("https") ? 443 : 80); };
    if (!url.isValid() || !isWeb || url.host().isEmpty() || !url.userInfo().isEmpty() || url.scheme() != server.scheme()
        || url.host() != server.host() || port(url) != port(server))
        return {};
    return url;
}

void removeConnection(ChartProject &p, const QUuid &id)
{
    p.connections.removeIf([&](const Connection &c) { return c.id == id; });
    for (ChartSheet &s : p.sheets) {
        for (GanttItem &it : s.chart.items)
            if (it.external && it.external->connection == id)
                it.external.reset();
        for (Resource &r : s.chart.resources)
            if (r.external && r.external->connection == id)
                r.external.reset();
    }
}

} // namespace External
