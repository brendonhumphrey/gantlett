#include "GitLabClient.h"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimeZone>
#include <algorithm>
#include <memory>

namespace {

constexpr int kMostRedirects = 3;
constexpr int kMostRetryWait = 300;

int portOf(const QUrl &u) { return u.port(u.scheme() == QLatin1String("https") ? 443 : 80); }

bool isSameServer(const QUrl &a, const QUrl &b)
{
    return a.scheme() == b.scheme() && a.host() == b.host() && portOf(a) == portOf(b);
}

QString idText(const QJsonValue &v) { return v.isDouble() ? QString::number(v.toInteger()) : v.toString(); }

} // namespace

std::optional<GitLabClient::Address> GitLabClient::parseAddress(const QString &text)
{
    QString trimmed = text.trimmed();
    if (!trimmed.contains(QLatin1String("://")))
        trimmed.prepend(QLatin1String("https://"));
    const QUrl url(trimmed, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty()
        || (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http")))
        return std::nullopt;
    // A page within the project ("/-/issues/42") is still that project.
    QString path = url.path().section(QStringLiteral("/-/"), 0, 0);
    while (path.endsWith(QLatin1Char('/')) || path.endsWith(QLatin1String("/-")))
        path.chop(path.endsWith(QLatin1Char('/')) ? 1 : 2);
    path.remove(0, 1);
    if (path.endsWith(QLatin1String(".git")))
        path.chop(4);
    // A project is always inside a group or a person's namespace.
    if (path.count(QLatin1Char('/')) < 1 || path.contains(QLatin1String("//")))
        return std::nullopt;
    Address a;
    a.server.setScheme(url.scheme());
    a.server.setHost(url.host());
    a.server.setPort(url.port());
    a.path = path;
    return a;
}

GitLabClient::Choice GitLabClient::Choice::fromOptions(const QJsonObject &options)
{
    return {options[QStringLiteral("issues")].toString() == QLatin1String("all"), options[QStringLiteral("label")].toString(),
            options[QStringLiteral("milestone")].toString()};
}

QJsonObject GitLabClient::Choice::toOptions(QJsonObject options) const
{
    auto put = [&](const char *key, const QString &value) {
        if (value.isEmpty())
            options.remove(QLatin1String(key));
        else
            options[QLatin1String(key)] = value;
    };
    put("issues", isEverything ? QStringLiteral("all") : QString());
    put("label", label);
    put("milestone", milestone);
    return options;
}

GitLabClient::GitLabClient(const QUrl &server, const QString &token, QObject *parent)
    : QObject(parent), m_server(server), m_token(token.trimmed().toUtf8())
{
    m_network.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
    m_retry.setSingleShot(true);
}

GitLabClient::~GitLabClient() { cancel(); }

void GitLabClient::setTimeouts(int connectMs, int answerMs)
{
    m_connectMs = connectMs;
    m_answerMs = answerMs;
}

void GitLabClient::cancel()
{
    m_retry.stop();
    m_retry.disconnect();
    if (QNetworkReply *reply = m_reply) {
        m_reply = nullptr;
        reply->disconnect();
        reply->abort();
        reply->deleteLater();
    }
}

void GitLabClient::get(const QString &path, const Query &query, Answered done)
{
    QUrl url = m_server;
    url.setPath(QStringLiteral("/api/v4/") + path, QUrl::TolerantMode); // a "%2F" in it stays one
    if (!query.isEmpty()) {
        // Encoded whole, since a "+" left as it is would be read as a space.
        QStringList parts;
        for (const auto &[key, value] : query)
            parts << QString::fromLatin1(QUrl::toPercentEncoding(key) + '=' + QUrl::toPercentEncoding(value));
        url.setQuery(parts.join(QLatin1Char('&')), QUrl::StrictMode);
    }
    send({url, {}, QStringLiteral("%1 has no such project, or this token can’t see it.").arg(m_server.host())}, std::move(done));
}

void GitLabClient::send(const Request &r, Answered done)
{
    cancel();
    QNetworkRequest request(r.url);
    request.setRawHeader("PRIVATE-TOKEN", m_token);
    request.setRawHeader("Accept", "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Gantlett"));
    // Nothing from here is kept on disk, and no cookie signs us in as somebody else.
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);

    if (!r.change.isEmpty())
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = r.change.isEmpty() ? m_network.get(request)
                         : r.isNew || r.isGraph ? m_network.post(request, r.change)
                                            : m_network.put(request, r.change);
    m_reply = reply;
    // Ten seconds to get the request out, then thirty for the answer.
    auto timedOut = std::make_shared<bool>(false);
    auto *timer = new QTimer(reply);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, reply, [reply, timedOut] {
        *timedOut = true;
        reply->abort();
    });
    connect(reply, &QNetworkReply::requestSent, timer, [this, timer] { timer->start(m_answerMs); });
    timer->start(m_connectMs);
    connect(reply, &QNetworkReply::finished, this,
            [=, this, done = std::move(done)] { finished(reply, r, *timedOut, done); });
}

namespace {

// GitLab's reason for refusing a change, as text: {"message": "…"}, {"message": {"field":
// ["…"]}}, or {"error": "…"}.
QString reason(const QJsonObject &body)
{
    const QJsonValue message = body[QStringLiteral("message")];
    if (!message.isObject())
        return message.isString() ? message.toString() : body[QStringLiteral("error")].toString();
    QStringList out;
    const QJsonObject fields = message.toObject();
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        QStringList why;
        for (const QJsonValue &v : it.value().toArray())
            why << v.toString();
        const QString name = it.key() == QLatin1String("base") ? QString() : QString(it.key()).replace(QLatin1Char('_'), QLatin1Char(' ')) + QLatin1Char(' ');
        out << name + why.join(QStringLiteral(", "));
    }
    return out.join(QStringLiteral("; "));
}

} // namespace

void GitLabClient::finished(QNetworkReply *reply, const Request &r, bool timedOut, const Answered &done)
{
    if (m_reply == reply)
        m_reply = nullptr;
    reply->deleteLater();
    using Kind = Error::Kind;
    const QString host = m_server.host();
    auto fail = [&](Kind kind, const QString &message) { done(std::nullopt, Error{kind, message}); };

    const bool isChange = !r.change.isEmpty() && !r.isRead;
    // Once a change is on its way, no answer doesn't mean it didn't happen.
    const QString perhaps = r.isNew ? QStringLiteral(" The issue may or may not have been made; refresh to see.")
                          : isChange ? QStringLiteral(" The last change may or may not have been made; refresh to see.")
                                     : QString();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (timedOut)
        return fail(Kind::Unreachable, QStringLiteral("%1 took too long to answer.").arg(host) + perhaps);
    if (status == 0) {
        if (reply->error() == QNetworkReply::SslHandshakeFailedError)
            return fail(Kind::Unreachable,
                        QStringLiteral("%1’s certificate isn’t one this computer trusts. If it’s from your own authority, add "
                                       "that to the system’s trusted certificates.")
                            .arg(host));
        return fail(Kind::Unreachable, QStringLiteral("Couldn’t reach %1.").arg(host) + perhaps);
    }
    if (status >= 300 && status < 400) {
        const QUrl target = r.url.resolved(reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
        if (!isSameServer(target, m_server) || r.redirects >= kMostRedirects || isChange)
            return fail(Kind::Redirected,
                        QStringLiteral("%1 sent us on to another address (%2), so the token wasn’t sent there. Connect using "
                                       "that address if it’s the right one.")
                            .arg(host, target.host()));
        Request next = r;
        next.url = target;
        ++next.redirects;
        return send(next, done);
    }
    if (status == 429) {
        const int seconds = std::clamp(reply->rawHeader("Retry-After").toInt(), 1, kMostRetryWait);
        emit waiting(seconds);
        connect(&m_retry, &QTimer::timeout, this, [=, this] { send(r, done); });
        m_retry.start(seconds * 1000);
        return;
    }
    const QByteArray data = reply->readAll();
    QJsonParseError parse;
    const QJsonDocument body = QJsonDocument::fromJson(data, &parse);
    if (status == 401)
        return fail(Kind::SignedOut, QStringLiteral("%1 didn’t accept the token. It may have expired or been revoked.").arg(host));
    if (status == 403) {
        const QString scope = body.object()[QStringLiteral("scope")].toString();
        if (isChange)
            return scope.isEmpty() ? fail(Kind::Forbidden, QStringLiteral("The token’s role in this project isn’t allowed to make this change."))
                                   : fail(Kind::NeedsScope, QStringLiteral("The token can only read. Sending changes needs one with the api scope."));
        return fail(Kind::Forbidden, scope.isEmpty()
                                         ? QStringLiteral("The token isn’t allowed to read this. It needs the read_api scope.")
                                         : QStringLiteral("The token isn’t allowed to read this. It needs one of these scopes: %1.").arg(scope));
    }
    if (status == 404)
        return fail(Kind::NotFound, r.missing);
    if (isChange && (status == 400 || status == 409 || status == 422)) {
        const QString why = reason(body.object());
        return fail(Kind::Refused, status == 409 ? QStringLiteral("Somebody else was changing it at the same moment.")
                                   : why.isEmpty() ? QStringLiteral("GitLab refused the change.")
                                                   : QStringLiteral("GitLab refused the change: %1.").arg(why));
    }
    if (status != (r.isNew ? 201 : 200))
        return fail(Kind::Server, QStringLiteral("%1 answered with an error (%2).").arg(host).arg(status) + perhaps);
    if (parse.error != QJsonParseError::NoError || reply->error() != QNetworkReply::NoError)
        return fail(Kind::Unreadable, QStringLiteral("%1 didn’t answer as GitLab does.").arg(host) + perhaps);

    Answer answer;
    answer.body = body;
    answer.nextPage = reply->rawHeader("X-Next-Page").toInt();
    if (reply->hasRawHeader("X-Total"))
        answer.total = reply->rawHeader("X-Total").toInt();
    done(answer, std::nullopt);
}

void GitLabClient::project(const QString &path, Done<Project> done)
{
    get(QStringLiteral("projects/") + QString::fromLatin1(QUrl::toPercentEncoding(path)), {},
        [this, done = std::move(done)](const std::optional<Answer> &answer, const std::optional<Error> &error) {
            if (!answer)
                return done(std::nullopt, error);
            const QJsonObject o = answer->body.object();
            const Project p{idText(o[QStringLiteral("id")]), o[QStringLiteral("name")].toString(),
                            o[QStringLiteral("path_with_namespace")].toString()};
            if (p.id.isEmpty())
                return done(std::nullopt,
                            Error{Error::Kind::Unreadable, QStringLiteral("%1 didn’t answer as GitLab does.").arg(m_server.host())});
            done(p, std::nullopt);
        });
}

void GitLabClient::metadata(Done<Metadata> done)
{
    get(QStringLiteral("metadata"), {}, [done = std::move(done)](const std::optional<Answer> &answer, const std::optional<Error> &error) {
        if (!answer)
            return done(std::nullopt, error);
        const QJsonObject o = answer->body.object();
        done(Metadata{o[QStringLiteral("version")].toString(), o[QStringLiteral("enterprise")].toBool(),
                      o[QStringLiteral("plan")].toString()},
             std::nullopt);
    });
}

template <typename T>
void GitLabClient::one(const char *kind, const QString &project, const QString &number, const QJsonObject &change, Done<T> done)
{
    const bool isIssue = std::is_same_v<T, GitLab::Issue>;
    const QString missing = isIssue ? QStringLiteral("The issue has been deleted, or this token can’t see it.")
                                    : QStringLiteral("The milestone has been deleted, or belongs to a group rather than this project.");
    QUrl url = m_server;
    url.setPath(QStringLiteral("/api/v4/projects/%1/%2/%3").arg(project, QLatin1String(kind), number));
    send({url, change.isEmpty() ? QByteArray() : QJsonDocument(change).toJson(QJsonDocument::Compact), missing},
         [this, done = std::move(done)](const std::optional<Answer> &answer, const std::optional<Error> &error) {
             if (!answer)
                 return done(std::nullopt, error);
             const std::optional<T> found = T::fromJson(answer->body.object());
             if (!found)
                 return done(std::nullopt,
                             Error{Error::Kind::Unreadable, QStringLiteral("%1 didn’t answer as GitLab does.").arg(m_server.host())});
             done(found, std::nullopt);
         });
}

void GitLabClient::issue(const QString &project, const QString &number, Done<GitLab::Issue> done)
{
    one<GitLab::Issue>("issues", project, number, {}, std::move(done));
}
void GitLabClient::updateIssue(const QString &project, const QString &number, const QJsonObject &body, Done<GitLab::Issue> done)
{
    one<GitLab::Issue>("issues", project, number, body, std::move(done));
}
void GitLabClient::milestone(const QString &project, const QString &id, Done<GitLab::Milestone> done)
{
    one<GitLab::Milestone>("milestones", project, id, {}, std::move(done));
}
void GitLabClient::updateMilestone(const QString &project, const QString &id, const QJsonObject &body, Done<GitLab::Milestone> done)
{
    one<GitLab::Milestone>("milestones", project, id, body, std::move(done));
}

void GitLabClient::graph(const QString &query, const QJsonObject &variables, bool isRead, Answered done)
{
    Request r;
    r.url = m_server;
    r.url.setPath(QStringLiteral("/api/graphql"));
    r.change = QJsonDocument(QJsonObject{{QStringLiteral("query"), query}, {QStringLiteral("variables"), variables}}).toJson(QJsonDocument::Compact);
    r.missing = QStringLiteral("%1 has no GraphQL API.").arg(m_server.host());
    r.isGraph = true;
    r.isRead = isRead;
    send(r, [this, done = std::move(done)](const std::optional<Answer> &answer, const std::optional<Error> &error) {
        if (!answer)
            return done(std::nullopt, error);
        const QJsonArray errors = answer->body[QStringLiteral("errors")].toArray();
        if (!errors.isEmpty())
            return done(std::nullopt, Error{Error::Kind::Refused, QStringLiteral("GitLab refused the change: %1.")
                                                                      .arg(errors[0][QStringLiteral("message")].toString())});
        if (!answer->body[QStringLiteral("data")].isObject())
            return done(std::nullopt, Error{Error::Kind::Unreadable, QStringLiteral("%1 didn’t answer as GitLab does.").arg(m_server.host())});
        done(answer, std::nullopt);
    });
}

namespace {
const QString kWorkItem = QStringLiteral("gid://gitlab/WorkItem/"); // the same IDs as REST's
QString workItemID(const QJsonValue &item) { return item[QStringLiteral("id")].toString().section(QLatin1Char('/'), -1); }
// The ID of what holds a work item, empty for nothing.
QString parentOf(const QJsonValue &item)
{
    for (const QJsonValue &w : item[QStringLiteral("widgets")].toArray())
        if (w[QStringLiteral("parent")].isObject())
            return workItemID(w[QStringLiteral("parent")]);
    return {};
}
} // namespace

void GitLabClient::parents(const QString &project, const QStringList &ids, Done<QHash<QString, QString>> done)
{
    auto next = std::make_shared<std::function<void(int, const QHash<QString, QString> &)>>();
    // Held only by the request in flight, so it goes with it.
    *next = [=, this, weak = std::weak_ptr(next)](int from, const QHash<QString, QString> &soFar) {
        if (from >= ids.size())
            return done(soFar, std::nullopt);
        QJsonArray some;
        for (const QString &id : ids.mid(from, kPageSize))
            some.append(kWorkItem + id);
        graph(QStringLiteral("query($project: [ID!], $ids: [WorkItemID!]) { projects(ids: $project) { nodes { workItems(ids: $ids, first: 100) "
                             "{ nodes { id widgets(onlyTypes: [HIERARCHY]) { ... on WorkItemWidgetHierarchy { parent { id } } } } } } } }"),
              {{QStringLiteral("project"), QJsonArray{QStringLiteral("gid://gitlab/Project/") + project}}, {QStringLiteral("ids"), some}}, true,
              [=, self = weak.lock()](const std::optional<Answer> &answer, const std::optional<Error> &error) {
                  if (!answer)
                      return done(std::nullopt, error);
                  QHash<QString, QString> found = soFar;
                  const QJsonValue projects = answer->body[QStringLiteral("data")][QStringLiteral("projects")][QStringLiteral("nodes")];
                  for (const QJsonValue &item : projects[0][QStringLiteral("workItems")][QStringLiteral("nodes")].toArray())
                      found.insert(workItemID(item), parentOf(item));
                  (*self)(from + kPageSize, found);
              });
    };
    (*next)(0, {});
}

void GitLabClient::addParents(const QString &project, GitLab::Fetched fetched, Done<GitLab::Fetched> done)
{
    QStringList ids;
    for (const GitLab::Issue &i : std::as_const(fetched.issues))
        if (i.isTask)
            ids << i.id;
    if (ids.isEmpty())
        return done(fetched, std::nullopt);
    parents(project, ids, [=, done = std::move(done)](const std::optional<QHash<QString, QString>> &found, const std::optional<Error> &error) {
        using Kind = Error::Kind;
        // A server too old to say, or not telling this token: the rest is still worth having.
        if (error && error->kind != Kind::NotFound && error->kind != Kind::Forbidden && error->kind != Kind::Refused)
            return done(std::nullopt, error);
        GitLab::Fetched out = fetched;
        if (found)
            for (GitLab::Issue &i : out.issues)
                if (const auto at = found->constFind(i.id); i.isTask && at != found->constEnd())
                    i.parent = *at;
        done(out, std::nullopt);
    });
}

void GitLabClient::setParent(const QString &id, const QString &parent, Done<QString> done)
{
    graph(QStringLiteral("mutation($id: WorkItemID!, $parent: WorkItemID) { workItemUpdate(input: { id: $id, hierarchyWidget: { parentId: $parent } }) "
                         "{ errors workItem { id widgets(onlyTypes: [HIERARCHY]) { ... on WorkItemWidgetHierarchy { parent { id } } } } } }"),
          {{QStringLiteral("id"), kWorkItem + id}, {QStringLiteral("parent"), parent.isEmpty() ? QJsonValue() : QJsonValue(kWorkItem + parent)}}, false,
          [done = std::move(done)](const std::optional<Answer> &answer, const std::optional<Error> &error) {
              if (!answer)
                  return done(std::nullopt, error);
              const QJsonValue update = answer->body[QStringLiteral("data")][QStringLiteral("workItemUpdate")];
              if (!update[QStringLiteral("workItem")].isObject())
                  return done(std::nullopt, Error{Error::Kind::Refused, QStringLiteral("GitLab refused the change: %1.")
                                                                            .arg(update[QStringLiteral("errors")][0].toString())});
              done(parentOf(update[QStringLiteral("workItem")]), std::nullopt);
          });
}

void GitLabClient::createIssue(const QString &project, const QJsonObject &body, Done<GitLab::Issue> done)
{
    Request r;
    r.url = m_server;
    r.url.setPath(QStringLiteral("/api/v4/projects/%1/issues").arg(project));
    r.change = QJsonDocument(body).toJson(QJsonDocument::Compact);
    r.missing = QStringLiteral("The project has gone, or this token can’t see it.");
    r.isNew = true;
    send(r, [this, done = std::move(done)](const std::optional<Answer> &answer, const std::optional<Error> &error) {
        if (!answer)
            return done(std::nullopt, error);
        const auto issue = GitLab::Issue::fromJson(answer->body.object());
        if (!issue)
            return done(std::nullopt, Error{Error::Kind::Unreadable, QStringLiteral("%1 didn’t answer as GitLab does. The issue may or may "
                                                                                    "not have been made; refresh to see.").arg(m_server.host())});
        done(issue, std::nullopt);
    });
}

void GitLabClient::recentIssues(const QString &project, const QString &title, Done<QVector<GitLab::Issue>> done)
{
    const QString since = QDateTime::currentDateTimeUtc().addDays(-1).toString(Qt::ISODate);
    get(QStringLiteral("projects/%1/issues").arg(project),
        {{QStringLiteral("scope"), QStringLiteral("all")}, {QStringLiteral("state"), QStringLiteral("opened")},
         {QStringLiteral("created_after"), since}, {QStringLiteral("in"), QStringLiteral("title")}, {QStringLiteral("search"), title},
         {QStringLiteral("per_page"), QString::number(kPageSize)}},
        [title, done = std::move(done)](const std::optional<Answer> &answer, const std::optional<Error> &error) {
            if (!answer)
                return done(std::nullopt, error);
            QVector<GitLab::Issue> found = GitLab::Fetched::fromJson(answer->body.array()).issues;
            found.removeIf([&](const GitLab::Issue &i) { return i.title != title; });
            done(found, std::nullopt);
        });
}

QList<GitLabClient::Query> GitLabClient::queries(const Choice &choice, const QDate &today)
{
    // In the order they were made, so one added while we read doesn't shift the pages.
    Query common{{QStringLiteral("scope"), QStringLiteral("all")},
                 {QStringLiteral("order_by"), QStringLiteral("created_at")},
                 {QStringLiteral("sort"), QStringLiteral("asc")}};
    if (!choice.label.isEmpty())
        common.append({QStringLiteral("labels"), choice.label});
    if (!choice.milestone.isEmpty())
        common.append({QStringLiteral("milestone"), choice.milestone});
    if (choice.isEverything)
        return {common};
    Query open = common, closed = common;
    open.append({QStringLiteral("state"), QStringLiteral("opened")});
    // Closing an issue updates it, so everything closed lately is among what changed lately.
    closed.append({QStringLiteral("state"), QStringLiteral("closed")});
    closed.append({QStringLiteral("updated_after"), today.addDays(-kRecentDays).toString(Qt::ISODate) + QStringLiteral("T00:00:00Z")});
    return {open, closed};
}

void GitLabClient::count(const QString &project, const Choice &choice, Done<int> done)
{
    const QList<Query> asks = queries(choice, QDate::currentDate());
    auto next = std::make_shared<std::function<void(int, int)>>();
    // Held only by the request in flight, so it goes with it.
    *next = [=, this, weak = std::weak_ptr(next)](int index, int sum) {
        if (index == asks.size())
            return done(sum, std::nullopt);
        Query query = asks[index];
        query.append({QStringLiteral("per_page"), QStringLiteral("1")});
        get(QStringLiteral("projects/%1/issues").arg(project), query,
            [=, self = weak.lock()](const std::optional<Answer> &answer, const std::optional<Error> &error) {
                if (!answer)
                    return done(std::nullopt, error);
                // GitLab leaves the total out above ten thousand.
                (*self)(index + 1, sum + (answer->total >= 0 ? answer->total : 10001));
            });
    };
    (*next)(0, 0);
}

void GitLabClient::list(const QString &path, const Query &query, int page, QJsonArray soFar, Listed done)
{
    Query paged = query;
    paged.append({QStringLiteral("per_page"), QString::number(kPageSize)});
    paged.append({QStringLiteral("page"), QString::number(page)});
    get(path, paged, [=, this, done = std::move(done)](const std::optional<Answer> &answer, const std::optional<Error> &error) {
        if (!answer)
            return done(std::nullopt, error);
        if (!answer->body.isArray())
            return done(std::nullopt,
                        Error{Error::Kind::Unreadable, QStringLiteral("%1 didn’t answer as GitLab does.").arg(m_server.host())});
        QJsonArray all = soFar;
        const QJsonArray fresh = answer->body.array();
        for (const QJsonValue &v : fresh)
            all.append(v);
        m_fetched += int(fresh.size());
        emit progress(m_fetched);
        // A server that names the page we're on as the next would have us here for ever.
        if (answer->nextPage > page)
            list(path, query, answer->nextPage, all, done);
        else
            done(all, std::nullopt);
    });
}

void GitLabClient::issues(const QString &project, const Choice &choice, const QHash<QString, QString> &onChart, const QDate &today,
                          Done<GitLab::Fetched> done)
{
    m_fetched = 0;
    const QString path = QStringLiteral("projects/%1/issues").arg(project);
    const QList<Query> asks = queries(choice, today);
    const QDateTime since(today.addDays(-kRecentDays), QTime(0, 0), QTimeZone::UTC);

    // The rest of what's on the chart, by number, once the choice has come.
    auto finish = [=, this](const QJsonArray &chosen) {
        QSet<QString> have;
        for (const QJsonValue &v : chosen)
            have.insert(idText(v[QStringLiteral("id")]));
        QStringList missing;
        for (auto it = onChart.begin(); it != onChart.end(); ++it)
            if (!have.contains(it.key()))
                missing << it.value();
        missing.sort();
        auto next = std::make_shared<std::function<void(int, const QJsonArray &)>>();
        *next = [=, this, weak = std::weak_ptr(next)](int from, const QJsonArray &soFar) {
            if (from >= missing.size()) {
                GitLab::Fetched fetched = GitLab::Fetched::fromJson(soFar);
                QSet<QString> found;
                for (const GitLab::Issue &i : std::as_const(fetched.issues))
                    found.insert(i.id);
                for (auto it = onChart.begin(); it != onChart.end(); ++it)
                    if (!found.contains(it.key()))
                        fetched.notFound.insert(it.key());
                return addParents(project, fetched, done);
            }
            Query query{{QStringLiteral("scope"), QStringLiteral("all")}};
            for (const QString &number : missing.mid(from, kPageSize))
                query.append({QStringLiteral("iids[]"), number});
            list(path, query, 1, soFar, [=, self = weak.lock()](const std::optional<QJsonArray> &all, const std::optional<Error> &error) {
                if (!all)
                    return done(std::nullopt, error);
                (*self)(from + kPageSize, *all);
            });
        };
        (*next)(0, chosen);
    };

    auto next = std::make_shared<std::function<void(int, const QJsonArray &)>>();
    *next = [=, this, weak = std::weak_ptr(next)](int index, const QJsonArray &soFar) {
        if (index == asks.size()) {
            QJsonArray chosen;
            for (const QJsonValue &v : soFar) {
                // Changed lately, but closed before then.
                const QDateTime closed = QDateTime::fromString(v[QStringLiteral("closed_at")].toString(), Qt::ISODateWithMs);
                if (choice.isEverything || v[QStringLiteral("state")].toString() != QLatin1String("closed") || !closed.isValid()
                    || closed >= since)
                    chosen.append(v);
            }
            return finish(chosen);
        }
        list(path, asks[index], 1, soFar, [=, self = weak.lock()](const std::optional<QJsonArray> &all, const std::optional<Error> &error) {
            if (!all)
                return done(std::nullopt, error);
            (*self)(index + 1, *all);
        });
    };
    (*next)(0, {});
}
