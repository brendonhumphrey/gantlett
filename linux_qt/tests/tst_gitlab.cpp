#include "doc/Document.h"
#include "model/FileFormat.h"
#include "net/GitLabClient.h"
#include "net/Keyring.h"
#include "ui/CanvasView.h"
#include "ui/GitLabDialogs.h"
#include "ui/GitLabSync.h"
#include "ui/Inspector.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <QUrlQuery>
#include <QUuid>

namespace {

// Stands in for GitLab: answers each request with whatever `answer` makes of it.
class StubServer : public QTcpServer
{
public:
    struct Request {
        QString path; // as sent, still encoded
        QUrlQuery query;
        QByteArray token;
        QByteArray verb;
        QJsonObject body;
    };
    struct Response {
        int status = 200;
        QByteArray body = "[]";
        QList<std::pair<QByteArray, QByteArray>> headers = {};
        bool isSilent = false; // never answered
        bool hangsUp = false;  // closed without an answer
    };
    std::function<Response(const Request &)> answer;
    QList<Request> requests;

    StubServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                    const QByteArray head = socket->property("head").toByteArray() + socket->readAll();
                    socket->setProperty("head", head);
                    const qsizetype end = head.indexOf("\r\n\r\n");
                    if (end < 0)
                        return;
                    qsizetype length = 0;
                    for (const QByteArray &line : head.left(end).split('\n'))
                        if (line.toLower().startsWith("content-length:"))
                            length = line.mid(15).trimmed().toLongLong();
                    if (head.size() < end + 4 + length)
                        return;
                    socket->setProperty("head", QByteArray());
                    // Brackets as themselves, which QUrlQuery otherwise keeps as sent.
                    const QUrl url = QUrl::fromEncoded("http://stub" + head.split(' ')[1].replace("%5B", "[").replace("%5D", "]"));
                    Request r{url.path(QUrl::FullyEncoded), QUrlQuery(url), {}, head.split(' ')[0], QJsonDocument::fromJson(head.mid(end + 4)).object()};
                    for (const QByteArray &line : head.split('\n'))
                        if (line.toLower().startsWith("private-token:"))
                            r.token = line.mid(14).trimmed();
                    requests << r;
                    const Response a = answer(r);
                    if (a.isSilent)
                        return;
                    if (a.hangsUp)
                        return socket->disconnectFromHost();
                    QByteArray out = "HTTP/1.1 " + QByteArray::number(a.status) + " X\r\nContent-Length: " + QByteArray::number(a.body.size())
                                     + "\r\nConnection: close\r\n";
                    for (const auto &[k, v] : a.headers)
                        out += k + ": " + v + "\r\n";
                    socket->write(out + "\r\n" + a.body);
                    socket->disconnectFromHost();
                });
            }
        });
    }
    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(serverPort())); }
};

const QDate kToday(2027, 1, 1);

QByteArray json(const QJsonArray &a) { return QJsonDocument(a).toJson(QJsonDocument::Compact); }

QJsonObject issue(int id, const QString &state = QStringLiteral("opened"), const QString &closedAt = {})
{
    return {{QStringLiteral("id"), 4000 + id}, {QStringLiteral("iid"), id}, {QStringLiteral("title"), QStringLiteral("Issue %1").arg(id)},
            {QStringLiteral("state"), state}, {QStringLiteral("closed_at"), closedAt.isEmpty() ? QJsonValue() : QJsonValue(closedAt)}};
}

QJsonArray sampleIssues()
{
    QFile f(QStringLiteral(GANTLETT_SAMPLES_DIR "/gitlab/issues.json"));
    if (!f.open(QIODevice::ReadOnly))
        qFatal("samples/gitlab/issues.json is missing");
    return QJsonDocument::fromJson(f.readAll()).array();
}

// Project 7, "Planner", holding `issues`, for a token of "good".
void serve(StubServer &server, const QJsonArray &issues)
{
    server.answer = [&issues](const StubServer::Request &r) -> StubServer::Response {
        if (r.token != "good")
            return {401, R"({"message":"401 Unauthorized"})"};
        if (!r.path.endsWith(QLatin1String("/issues")))
            return {200, R"({"id":7,"name":"Planner","path_with_namespace":"tools/planner"})"};
        QJsonArray out;
        const QString state = r.query.queryItemValue(QStringLiteral("state"));
        const QStringList numbers = r.query.allQueryItemValues(QStringLiteral("iids[]"));
        for (const QJsonValue &v : issues)
            if (numbers.isEmpty() ? state.isEmpty() || v[QStringLiteral("state")] == state
                                  : numbers.contains(QString::number(v[QStringLiteral("iid")].toInt())))
                out.append(v);
        return {200, json(out), {{"X-Total", QByteArray::number(out.size())}}};
    };
}

// The same, with changes made to `issues` as Community Edition makes them: one assignee kept,
// back-to-front dates refused, and nothing said about what a Guest may not change.
struct WritableProject {
    QJsonArray issues = sampleIssues();
    bool isGuest = false;
    QByteArray canWrite = "good"; // the token that may
    bool losesAnswers = false; // to a create, having done it
    QHash<QString, QString> parents; // what holds each task, by ID
    bool hasGraph = true;
    int refusals = 0; // how many more changes of parent to answer as if the token had expired

    QJsonObject issue(int number) const
    {
        for (const QJsonValue &v : issues)
            if (v[QStringLiteral("iid")].toInt() == number)
                return v.toObject();
        return {};
    }
    void change(int number, const QJsonObject &fields)
    {
        for (int i = 0; i < issues.size(); ++i)
            if (issues[i][QStringLiteral("iid")].toInt() == number) {
                QJsonObject o = issues[i].toObject();
                for (auto it = fields.begin(); it != fields.end(); ++it)
                    o[it.key()] = it.value();
                issues[i] = o;
            }
    }
    void serve(StubServer &server)
    {
        ::serve(server, issues);
        server.answer = [this, read = server.answer](const StubServer::Request &r) -> StubServer::Response {
            const QString last = r.path.section(QLatin1Char('/'), -1);
            if (r.path.endsWith(QLatin1String("/metadata")) && (r.token == "good" || r.token == canWrite))
                return {200, R"({"version":"19.5.11","enterprise":false})"};
            if (r.path == QLatin1String("/api/graphql")) {
                if (!hasGraph)
                    return {404, R"({"error":"404 Not Found"})"};
                const QJsonObject with = r.body[QStringLiteral("variables")].toObject();
                auto number = [](const QJsonValue &id) { return id.toString().section(QLatin1Char('/'), -1); };
                auto item = [&](const QString &id) {
                    const QString in = parents.value(id);
                    return QJsonObject{{QStringLiteral("id"), QStringLiteral("gid://gitlab/WorkItem/") + id},
                                       {QStringLiteral("widgets"), QJsonArray{QJsonObject{{QStringLiteral("parent"), in.isEmpty() ? QJsonValue()
                                            : QJsonValue(QJsonObject{{QStringLiteral("id"), QStringLiteral("gid://gitlab/WorkItem/") + in}})}}}}};
                };
                auto wrap = [](const char *key, const QJsonValue &v) { return QJsonObject{{QLatin1String(key), v}}; };
                if (r.body[QStringLiteral("query")].toString().startsWith(QLatin1String("mutation"))) {
                    if (refusals > 0) {
                        --refusals;
                        return {401, "{}"};
                    }
                    const QString id = number(with[QStringLiteral("id")]), to = number(with[QStringLiteral("parent")]);
                    for (const QJsonValue &v : issues)
                        if (QString::number(v[QStringLiteral("id")].toInt()) == to && v[QStringLiteral("issue_type")].toString() == QLatin1String("task"))
                            return {200, "{\"data\":{\"workItemUpdate\":{\"errors\":[\"#9 cannot be added: it's not allowed to add this type of parent item\"],\"workItem\":null}}}"};
                    parents[id] = to;
                    return {200, QJsonDocument(wrap("data", wrap("workItemUpdate", QJsonObject{{QStringLiteral("errors"), QJsonArray()}, {QStringLiteral("workItem"), item(id)}}))).toJson(QJsonDocument::Compact)};
                }
                QJsonArray found;
                for (const QJsonValue &id : with[QStringLiteral("ids")].toArray())
                    found.append(item(number(id)));
                return {200, QJsonDocument(wrap("data", wrap("projects", wrap("nodes", QJsonArray{wrap("workItems", wrap("nodes", found))})))).toJson(QJsonDocument::Compact)};
            }
            if (r.path.endsWith(QLatin1String("/issues")) && r.verb == "POST") {
                if (r.token != canWrite)
                    return {403, R"({"error":"insufficient_scope","scope":"api"})"};
                const int number = int(issues.size()) + 1;
                QJsonObject made{{QStringLiteral("id"), 5000 + number}, {QStringLiteral("iid"), number},
                                 {QStringLiteral("state"), QStringLiteral("opened")}};
                for (const char *key : {"title", "start_date", "due_date", "issue_type"})
                    made[QLatin1String(key)] = r.body.contains(QLatin1String(key)) ? r.body[QLatin1String(key)] : QJsonValue();
                issues.append(made);
                if (losesAnswers)
                    return {.hangsUp = true};
                return {201, QJsonDocument(made).toJson(QJsonDocument::Compact)};
            }
            if (const QString wanted = r.query.queryItemValue(QStringLiteral("search"), QUrl::FullyDecoded); !wanted.isEmpty()) {
                QJsonArray found;
                for (const QJsonValue &v : issues)
                    if (v[QStringLiteral("title")].toString().contains(wanted))
                        found.append(v);
                return {200, json(found)};
            }
            if (!r.path.contains(QLatin1String("/issues/")))
                return read(r);
            const QJsonObject now = issue(last.toInt());
            if (now.isEmpty())
                return {404, R"({"message":"404 Not found"})"};
            if (r.verb == "PUT") {
                if (r.token != canWrite)
                    return {403, R"({"error":"insufficient_scope","scope":"api"})"};
                QJsonObject set;
                for (const char *key : {"title", "start_date", "due_date"})
                    if (r.body.contains(QLatin1String(key)) && (!isGuest || qstrcmp(key, "title") == 0))
                        set[QLatin1String(key)] = r.body[QLatin1String(key)];
                const QString start = (set.contains(QStringLiteral("start_date")) ? set : now)[QStringLiteral("start_date")].toString();
                const QString due = (set.contains(QStringLiteral("due_date")) ? set : now)[QStringLiteral("due_date")].toString();
                if (!start.isEmpty() && !due.isEmpty() && due < start)
                    return {400, R"({"message":{"due_date":["must be greater than or equal to start date"]}})"};
                if (r.body.contains(QStringLiteral("state_event")))
                    set[QStringLiteral("state")] = r.body[QStringLiteral("state_event")].toString() == QLatin1String("close") ? QStringLiteral("closed") : QStringLiteral("opened");
                if (r.body.contains(QStringLiteral("assignee_ids")) && !isGuest) {
                    QJsonArray people;
                    if (const QJsonArray ids = r.body[QStringLiteral("assignee_ids")].toArray(); !ids.isEmpty())
                        people.append(QJsonObject{{QStringLiteral("id"), ids[0]}, {QStringLiteral("name"), QStringLiteral("Somebody")}});
                    set[QStringLiteral("assignees")] = people;
                }
                if (r.body.contains(QStringLiteral("milestone_id")) && !isGuest)
                    set[QStringLiteral("milestone")] = r.body[QStringLiteral("milestone_id")].toInt() == 0
                        ? QJsonValue() : QJsonValue(QJsonObject{{QStringLiteral("id"), r.body[QStringLiteral("milestone_id")]}});
                change(last.toInt(), set);
            }
            return {200, QJsonDocument(issue(last.toInt())).toJson(QJsonDocument::Compact)};
        };
    }
};

template <typename T> struct Outcome {
    std::optional<T> value;
    std::optional<GitLabClient::Error> error;
    int calls = 0;
    GitLabClient::Done<T> done()
    {
        return [this](const std::optional<T> &v, const std::optional<GitLabClient::Error> &e) {
            value = v;
            error = e;
            ++calls;
        };
    }
};

} // namespace

class TestGitLab : public QObject
{
    Q_OBJECT
private slots:
    // The real store, with an account of its own that it removes. Asked for by name, since it's
    // the person's (packaging/build-windows.ps1 asks). First, before anything keeps secrets in memory.
    void liveKeyring()
    {
        if (!qEnvironmentVariableIsSet("GANTLETT_LIVE_KEYRING"))
            QSKIP("set GANTLETT_LIVE_KEYRING=1 to try the desktop's own keyring");
        QVERIFY2(Keyring::isAvailable(), qPrintable(Keyring::unavailable()));
        const QString account = QStringLiteral("test ") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString secret = QStringLiteral("not a secret, é");
        QVERIFY(Keyring::read(account).isEmpty());
        QCOMPARE(Keyring::write(account, secret), QString());
        const QString kept = Keyring::read(account);
        QCOMPARE(Keyring::write(account, {}), QString());
        QCOMPARE(kept, secret);
        QVERIFY(Keyring::read(account).isEmpty());
    }

    void addressesFromABrowser_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("server");
        QTest::addColumn<QString>("path");
        const QString host = QStringLiteral("https://gitlab.example.com");
        QTest::newRow("project") << host + QStringLiteral("/tools/planner") << host << QStringLiteral("tools/planner");
        QTest::newRow("an issue in it") << host + QStringLiteral("/a/b/planner/-/issues/42?x=1#note") << host << QStringLiteral("a/b/planner");
        QTest::newRow("clone address") << host + QStringLiteral("/tools/planner.git") << host << QStringLiteral("tools/planner");
        QTest::newRow("no scheme") << QStringLiteral(" gitlab.example.com/tools/planner/ ") << host << QStringLiteral("tools/planner");
        QTest::newRow("port") << QStringLiteral("http://localhost:8080/me/plan") << QStringLiteral("http://localhost:8080") << QStringLiteral("me/plan");
        QTest::newRow("a password isn't kept") << QStringLiteral("https://me:secret@gitlab.example.com/me/plan") << host << QStringLiteral("me/plan");
        QTest::newRow("no project") << host + QStringLiteral("/tools") << QString() << QString();
        QTest::newRow("not the web") << QStringLiteral("ssh://git@gitlab.example.com/tools/planner") << QString() << QString();
        QTest::newRow("nothing") << QString() << QString() << QString();
    }
    void addressesFromABrowser()
    {
        QFETCH(QString, text);
        QFETCH(QString, server);
        QFETCH(QString, path);
        const auto a = GitLabClient::parseAddress(text);
        QCOMPARE(a.has_value(), !server.isEmpty());
        if (a) {
            QCOMPARE(a->server.toString(), server);
            QCOMPARE(a->path, path);
            QCOMPARE(a->isUnencrypted(), server.startsWith(QLatin1String("http:")));
        }
    }

    void projectAndMetadata()
    {
        StubServer server;
        server.answer = [](const StubServer::Request &r) -> StubServer::Response {
            if (r.path == QLatin1String("/api/v4/metadata"))
                return {200, R"({"version":"19.5.0","revision":"abc","enterprise":false})"};
            return {200, R"({"id":7,"name":"Planner","path_with_namespace":"tools/planner"})"};
        };
        GitLabClient client(server.url(), QStringLiteral(" token\n"));
        Outcome<GitLabClient::Project> project;
        client.project(QStringLiteral("tools/planner"), project.done());
        QTRY_COMPARE(project.calls, 1);
        QCOMPARE(project.value->id, QStringLiteral("7"));
        QCOMPARE(server.requests[0].path, QStringLiteral("/api/v4/projects/tools%2Fplanner"));
        QCOMPARE(server.requests[0].token, QByteArray("token"));
        Outcome<GitLabClient::Metadata> metadata;
        client.metadata(metadata.done());
        QTRY_COMPARE(metadata.calls, 1);
        QCOMPARE(metadata.value->version, QStringLiteral("19.5.0"));
        QVERIFY(!metadata.value->isEnterprise && metadata.value->plan.isEmpty());
    }

    // Page after page; what's closed lately but not what only changed lately; and what's on
    // the chart whether or not it's still in the choice.
    void issuesArePagedAndCompleted()
    {
        StubServer server;
        server.answer = [](const StubServer::Request &r) -> StubServer::Response {
            if (r.query.hasQueryItem(QStringLiteral("iids[]")))
                return {200, json({issue(9, QStringLiteral("closed"), QStringLiteral("2026-03-01T00:00:00.000Z"))})};
            if (r.query.queryItemValue(QStringLiteral("state")) == QLatin1String("closed"))
                return {200, json({issue(5, QStringLiteral("closed"), QStringLiteral("2026-12-20T10:00:00.000Z")),
                                   issue(6, QStringLiteral("closed"), QStringLiteral("2026-05-01T10:00:00.000+10:00"))})};
            if (r.query.queryItemValue(QStringLiteral("page")) == QLatin1String("1"))
                return {200, json({issue(1), issue(2)}), {{"X-Next-Page", "2"}}};
            return {200, json({issue(2), issue(3)}), {{"X-Next-Page", ""}}};
        };
        GitLabClient client(server.url(), QStringLiteral("t"));
        GitLabClient::Choice choice;
        choice.label = QStringLiteral("a+b & c");
        Outcome<GitLab::Fetched> got;
        client.issues(QStringLiteral("7"), choice,
                      {{QStringLiteral("4001"), QStringLiteral("1")}, {QStringLiteral("4009"), QStringLiteral("9")}, {QStringLiteral("4010"), QStringLiteral("10")}},
                      kToday, got.done());
        QTRY_COMPARE(got.calls, 1);
        QVERIFY(got.value);
        QStringList keys;
        for (const GitLab::Issue &i : got.value->issues)
            keys << i.key;
        QCOMPARE(keys, (QStringList{QStringLiteral("#1"), QStringLiteral("#2"), QStringLiteral("#3"), QStringLiteral("#5"), QStringLiteral("#9")}));
        QCOMPARE(got.value->notFound, QSet<QString>{QStringLiteral("4010")});
        QCOMPARE(server.requests.size(), 4);
        QCOMPARE(server.requests[0].query.queryItemValue(QStringLiteral("labels"), QUrl::FullyDecoded), choice.label);
        QCOMPARE(server.requests[2].query.queryItemValue(QStringLiteral("updated_after"), QUrl::FullyDecoded), QStringLiteral("2026-12-02T00:00:00Z"));
        QCOMPARE(server.requests[3].query.allQueryItemValues(QStringLiteral("iids[]")).size(), 2);
    }

    void countsBeforeFetching()
    {
        StubServer server;
        server.answer = [](const StubServer::Request &r) -> StubServer::Response {
            return {200, "[]", {{"X-Total", r.query.queryItemValue(QStringLiteral("state")) == QLatin1String("opened") ? "120" : "7"}}};
        };
        GitLabClient client(server.url(), QStringLiteral("t"));
        Outcome<int> got;
        client.count(QStringLiteral("7"), {}, got.done());
        QTRY_COMPARE(got.calls, 1);
        QCOMPARE(got.value, std::optional(127));
    }

    // The token goes to the server it was given for and nowhere else.
    void tokenNeverFollowsARedirect()
    {
        StubServer elsewhere;
        elsewhere.answer = [](const StubServer::Request &) { return StubServer::Response{}; };
        StubServer server;
        server.answer = [&](const StubServer::Request &r) -> StubServer::Response {
            return {302, "", {{"Location", elsewhere.url().toEncoded() + r.path.toLatin1()}}};
        };
        GitLabClient client(server.url(), QStringLiteral("sekrit"));
        Outcome<GitLabClient::Project> got;
        client.project(QStringLiteral("a/b"), got.done());
        QTRY_COMPARE(got.calls, 1);
        QVERIFY(got.error && got.error->kind == GitLabClient::Error::Kind::Redirected);
        QVERIFY(elsewhere.requests.isEmpty());
        QVERIFY(!got.error->message.contains(QLatin1String("sekrit")));

        // Within the server is a renamed project, and followed, but not round in circles.
        server.answer = [&](const StubServer::Request &r) -> StubServer::Response {
            if (r.path.endsWith(QLatin1String("/7")))
                return {200, R"({"id":7})"};
            return {301, "", {{"Location", "/api/v4/projects/7"}}};
        };
        client.project(QStringLiteral("a/b"), got.done());
        QTRY_COMPARE(got.calls, 2);
        QCOMPARE(got.value->id, QStringLiteral("7"));
        server.requests.clear();
        server.answer = [](const StubServer::Request &) { return StubServer::Response{301, "", {{"Location", "/api/v4/round"}}}; };
        client.project(QStringLiteral("a/b"), got.done());
        QTRY_COMPARE(got.calls, 3);
        QVERIFY(got.error);
        QCOMPARE(server.requests.size(), 4);
    }

    void failuresSayWhat_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("says");
        using K = GitLabClient::Error::Kind;
        QTest::newRow("401") << 401 << QByteArray(R"({"message":"401 Unauthorized"})") << int(K::SignedOut) << QStringLiteral("expired");
        QTest::newRow("403") << 403 << QByteArray(R"({"error":"insufficient_scope","scope":"api read_api"})") << int(K::Forbidden) << QStringLiteral("api read_api");
        QTest::newRow("404") << 404 << QByteArray("{}") << int(K::NotFound) << QStringLiteral("no such project");
        QTest::newRow("500") << 500 << QByteArray("<html>") << int(K::Server) << QStringLiteral("500");
        QTest::newRow("a web page") << 200 << QByteArray("<html>") << int(K::Unreadable) << QStringLiteral("as GitLab does");
        QTest::newRow("something else's JSON") << 200 << QByteArray("{}") << int(K::Unreadable) << QStringLiteral("as GitLab does");
    }
    void failuresSayWhat()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(int, kind);
        QFETCH(QString, says);
        StubServer server;
        server.answer = [&](const StubServer::Request &) { return StubServer::Response{status, body}; };
        GitLabClient client(server.url(), QStringLiteral("t"));
        Outcome<GitLabClient::Project> got;
        client.project(QStringLiteral("a/b"), got.done());
        QTRY_COMPARE(got.calls, 1);
        QVERIFY(got.error);
        QCOMPARE(int(got.error->kind), kind);
        QVERIFY2(got.error->message.contains(says), qPrintable(got.error->message));
    }

    // A failure on a later page fails the whole, rather than passing off half as everything:
    // the rest would read as not found.
    void halfAFetchIsNone()
    {
        StubServer server;
        server.answer = [](const StubServer::Request &r) -> StubServer::Response {
            if (r.query.queryItemValue(QStringLiteral("page")) == QLatin1String("2"))
                return {502, ""};
            return {200, json({issue(1)}), {{"X-Next-Page", "2"}}};
        };
        GitLabClient client(server.url(), QStringLiteral("t"));
        Outcome<GitLab::Fetched> got;
        client.issues(QStringLiteral("7"), {}, {}, kToday, got.done());
        QTRY_COMPARE(got.calls, 1);
        QVERIFY(!got.value && got.error);
    }

    void waitsWhenAskedTo()
    {
        StubServer server;
        int asked = 0;
        server.answer = [&](const StubServer::Request &) -> StubServer::Response {
            return ++asked == 1 ? StubServer::Response{429, "", {{"Retry-After", "1"}}} : StubServer::Response{200, R"({"id":7})"};
        };
        GitLabClient client(server.url(), QStringLiteral("t"));
        int waited = 0;
        connect(&client, &GitLabClient::waiting, this, [&](int s) { waited = s; });
        Outcome<GitLabClient::Project> got;
        client.project(QStringLiteral("a/b"), got.done());
        QTRY_COMPARE(waited, 1);
        QCOMPARE(got.calls, 0);
        QTRY_COMPARE(got.calls, 1);
        QVERIFY(got.value);
    }

    void givesUpAndCancels()
    {
        StubServer server;
        server.answer = [](const StubServer::Request &) { return StubServer::Response{200, "", {}, true}; };
        GitLabClient client(server.url(), QStringLiteral("t"));
        client.setTimeouts(500, 100);
        Outcome<GitLabClient::Project> got;
        client.project(QStringLiteral("a/b"), got.done());
        QTRY_COMPARE(got.calls, 1);
        QCOMPARE(got.error->kind, GitLabClient::Error::Kind::Unreachable);

        client.project(QStringLiteral("a/b"), got.done());
        QTRY_COMPARE(server.requests.size(), 2);
        client.cancel();
        QTest::qWait(200);
        QCOMPARE(got.calls, 1);

        const QUrl gone = server.url();
        server.close();
        GitLabClient nobody(gone, QStringLiteral("t"));
        nobody.project(QStringLiteral("a/b"), got.done());
        QTRY_COMPARE(got.calls, 2);
        QCOMPARE(got.error->kind, GitLabClient::Error::Kind::Unreachable);
    }

    // From an address and a token to a plan on a new tab, in one undo step; then a refresh
    // that finds nothing, one that finds a change, and one that finds a clash.
    void connectsRefreshesAndSettles()
    {
        Keyring::useMemoryForTests();
        QJsonArray issues = sampleIssues();
        StubServer server;
        serve(server, issues);
        const QString host = GitLabClient::serverText(server.url());
        Document doc(ChartProject::make());

        GitLabConnectDialog dialog(doc.project());
        dialog.show();
        auto *address = dialog.findChild<QLineEdit *>(QStringLiteral("address"));
        auto *token = dialog.findChild<QLineEdit *>(QStringLiteral("token"));
        auto *go = dialog.findChild<QPushButton *>(QStringLiteral("go"));
        auto *status = dialog.findChild<QLabel *>(QStringLiteral("status"));
        QVERIFY(!go->isEnabled());
        address->setText(host + QStringLiteral("/tools/planner"));
        token->setText(QStringLiteral("bad"));
        QVERIFY(!go->isEnabled()); // until sending it unencrypted is agreed to
        dialog.findChild<QCheckBox *>(QStringLiteral("unencrypted"))->setChecked(true);
        QVERIFY(server.requests.isEmpty());
        go->click();
        QTRY_VERIFY(status->text().contains(QLatin1String("expired")));
        token->setText(QStringLiteral("good"));
        QCOMPARE(go->text(), QStringLiteral("Find Project"));
        go->click();
        QTRY_VERIFY2(status->text().startsWith(QLatin1String("7 issues")), qPrintable(status->text()));
        QVERIFY(Keyring::token(host).isEmpty()); // not kept until it's used
        if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
            QVERIFY(dialog.grab().save(dir + QStringLiteral("/gitlab-connect.png")));
        QCOMPARE(go->text(), QStringLiteral("Connect"));
        dialog.findChild<QComboBox *>(QStringLiteral("issues"))->setCurrentIndex(1); // all, whatever today is
        QSignalSpy accepted(&dialog, &QDialog::accepted);
        go->click();
        QTRY_COMPARE(accepted.size(), 1);
        QCOMPARE(Keyring::token(host), QStringLiteral("good"));

        GitLabSync sync(&doc);
        sync.resize(700, 40);
        sync.finishConnecting(dialog.connection(), dialog.title(), dialog.fetched(), {});
        QCOMPARE(doc.project().sheets.size(), 2);
        QCOMPARE(doc.project().activeSheet().name, QStringLiteral("Planner"));
        QCOMPARE(doc.project().connections.size(), 1);
        QVERIFY2(sync.text().contains(QLatin1String("7 added")), qPrintable(sync.text()));
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(sync.refreshable(doc.project().sheets[0].id).size(), 0);
        QCOMPARE(sync.refreshable(doc.project().sheets[1].id).size(), 1);
        // No token in the document.
        QVERIFY(!QJsonDocument(FileFormat::projectToJson(doc.project())).toJson().contains("good"));

        doc.undoStack()->setClean();
        sync.refresh();
        QVERIFY(sync.isRefreshing());
        QTRY_VERIFY(!sync.isRefreshing());
        QVERIFY2(sync.text().contains(QLatin1String("nothing has changed")), qPrintable(sync.text()));
        QVERIFY(!doc.isModified());

        auto change = [&](int index, const char *key, const QJsonValue &value) {
            QJsonObject o = issues[index].toObject();
            o[QLatin1String(key)] = value;
            issues[index] = o;
        };
        const QString title = issues[0][QStringLiteral("title")].toString();
        change(0, "title", QStringLiteral("Theirs"));
        change(1, "title", QStringLiteral("Renamed there"));
        doc.apply(QStringLiteral("Rename"), [&](ChartModel &m) {
            for (GanttItem &it : m.items)
                if (it.name == title)
                    it.name = QStringLiteral("Mine");
        });
        sync.refresh();
        QTRY_VERIFY(!sync.isRefreshing());
        QVERIFY2(sync.text().contains(QLatin1String("1 updated")) && sync.text().contains(QLatin1String("1 clash<")), qPrintable(sync.text()));

        // Its parts select what they're about.
        QSignalSpy shows(&sync, &GitLabSync::showSelection);
        emit sync.findChild<QLabel *>()->linkActivated(QStringLiteral("clashes"));
        QCOMPARE(shows.size(), 1);
        QCOMPARE(doc.selection().items.size(), 1);
        QCOMPARE(doc.model().find(doc.selection().items[0])->name, QStringLiteral("Mine"));

        QTimer::singleShot(0, &sync, [&] {
            auto *settle = sync.findChild<GitLabClashesDialog *>();
            if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
                settle->grab().save(dir + QStringLiteral("/gitlab-clashes.png"));
            const auto sides = settle->findChildren<QRadioButton *>();
            QCOMPARE(sides.size(), 2);
            QCOMPARE(sides[1]->text(), QStringLiteral("Theirs"));
            sides[1]->click();
            settle->accept();
        });
        sync.settleClashes();
        QCOMPARE(doc.model().find(doc.selection().items[0])->name, QStringLiteral("Theirs"));
        QVERIFY(sync.text().isEmpty());

        // Already connected: a second would add every issue twice.
        GitLabConnectDialog again(doc.project());
        again.findChild<QLineEdit *>(QStringLiteral("address"))->setText(host + QStringLiteral("/tools/planner"));
        emit again.findChild<QLineEdit *>(QStringLiteral("address"))->editingFinished();
        again.findChild<QCheckBox *>(QStringLiteral("unencrypted"))->setChecked(true);
        again.findChild<QPushButton *>(QStringLiteral("go"))->click(); // with the saved token
        QTRY_VERIFY(again.findChild<QLabel *>(QStringLiteral("status"))->text().contains(QLatin1String("already connected")));
    }

    // A chart from somebody else names a server: nothing goes there without a token given for
    // it, and one that's refused is asked for again.
    void refreshAsksForAToken()
    {
        Keyring::useMemoryForTests();
        const QJsonArray issues = sampleIssues();
        StubServer server;
        serve(server, issues);
        ChartProject p = ChartProject::make();
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = GitLab::kKind;
        c.name = QStringLiteral("Planner <b>");
        c.server = GitLabClient::serverText(server.url());
        c.project = QStringLiteral("7");
        p.connections = {c};
        Document doc(p);
        GitLabSync sync(&doc);

        QString asked;
        auto answer = [&](const QString &token) {
            // Whenever it's asked, which may be from within a wait of the test's own.
            auto *poll = new QTimer(&sync);
            poll->start(10);
            connect(poll, &QTimer::timeout, &sync, [&, token, poll] {
                auto *ask = sync.findChild<QInputDialog *>();
                if (!ask)
                    return;
                poll->deleteLater();
                poll->stop();
                asked = ask->labelText();
                ask->setTextValue(token);
                token.isEmpty() ? ask->reject() : ask->accept();
            });
        };
        answer({});
        sync.refresh();
        QVERIFY(asked.contains(c.server));
        QVERIFY(!sync.isRefreshing());
        QVERIFY(server.requests.isEmpty());

        Keyring::setToken(c.server, QStringLiteral("stale"));
        asked.clear();
        answer(QStringLiteral("good"));
        sync.refresh();
        QVERIFY(sync.text().contains(QLatin1String("Planner &lt;b&gt;")));
        QTRY_VERIFY(!sync.isRefreshing());
        QVERIFY(asked.contains(QLatin1String("expired")));
        QCOMPARE(Keyring::token(c.server), QStringLiteral("good"));
        QVERIFY(!doc.model().items.isEmpty());

        // Cancelled, it leaves everything alone.
        const ChartProject before = doc.project();
        server.answer = [](const StubServer::Request &) { return StubServer::Response{200, "", {}, true}; };
        sync.refresh();
        QTRY_VERIFY(sync.isRefreshing());
        for (QPushButton *b : sync.findChildren<QPushButton *>())
            if (b->text() == QLatin1String("Cancel"))
                b->click();
        QVERIFY(!sync.isRefreshing());
        QVERIFY(doc.project() == before);
    }

    // The inspector says what a task stands for and what's changed, and can let it go; the
    // chart's says what comes in, and brings back what was removed.
    void inspectorShowsTheConnection()
    {
        Document doc(ChartProject::make());
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = GitLab::kKind;
        c.name = QStringLiteral("Planner on gitlab.example.com");
        c.server = QStringLiteral("https://gitlab.example.com");
        c.project = QStringLiteral("7");
        doc.applyProject(QStringLiteral("Connect"), [&](ChartProject &p) {
            GitLab::connect(p, c, QStringLiteral("Planner"), GitLab::Fetched::fromJson(sampleIssues()), {}, kToday);
        });
        QUuid shipped;
        for (const GanttItem &it : doc.model().items)
            if (it.name == QLatin1String("Shipped"))
                shipped = it.id;
        Inspector inspector(&doc);
        inspector.resize(300, 900);
        inspector.show();
        auto shoot = [&](const char *name) {
            QCoreApplication::processEvents();
            if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty()) {
                inspector.findChild<QPushButton *>(QString::fromLatin1(name))->setFocus();
                for (QScrollArea *a : inspector.findChildren<QScrollArea *>())
                    if (auto *w = inspector.findChild<QPushButton *>(QString::fromLatin1(name)); a->isAncestorOf(w))
                        a->ensureWidgetVisible(w, 0, 120);
                inspector.grab().save(dir + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
            }
        };
        doc.setSelection(Selection::ofItems({shipped}));
        auto *status = inspector.findChild<QLabel *>(QStringLiteral("gitlabStatus"));
        QVERIFY(status);
        QVERIFY(inspector.findChild<QLabel *>(QStringLiteral("gitlabLink"))->text().contains(QLatin1String("#2</a>")));
        QVERIFY(status->text().startsWith(QLatin1String("The same here")));
        doc.apply(QStringLiteral("Rename"), [&](ChartModel &m) { m.find(shipped)->name = QStringLiteral("Released"); });
        QVERIFY2(status->text().contains(QStringLiteral("Name: Shipped → Released")), qPrintable(status->text()));
        shoot("gitlabDisconnect");
        inspector.findChild<QPushButton *>(QStringLiteral("gitlabDisconnect"))->click();
        QVERIFY(!doc.model().find(shipped)->external);
        QTRY_VERIFY(!inspector.findChild<QLabel *>(QStringLiteral("gitlabStatus")));

        doc.setSelection(Selection::ofBackground());
        auto *bringBack = inspector.findChild<QPushButton *>(QStringLiteral("gitlabBringBack"));
        QVERIFY(bringBack && !bringBack->isHidden());
        shoot("gitlabRemove");
        auto *label = inspector.findChild<QLineEdit *>(QStringLiteral("gitlabLabel"));
        label->setText(QStringLiteral("plan"));
        emit label->editingFinished();
        QCOMPARE(doc.project().connections[0].options[QStringLiteral("label")].toString(), QStringLiteral("plan"));
        QCOMPARE(External::dismissedCount(doc.project().connections[0]), 1);
        bringBack->click();
        QCOMPARE(External::dismissedCount(doc.project().connections[0]), 0);
        QVERIFY(bringBack->isHidden());
        const int steps = doc.undoStack()->count();
        emit label->editingFinished(); // nothing changed, so not an edit
        QCOMPARE(doc.undoStack()->count(), steps);
        inspector.findChild<QPushButton *>(QStringLiteral("gitlabRemove"))->click();
        QVERIFY(doc.project().connections.isEmpty());
        QTRY_VERIFY(!inspector.findChild<QPushButton *>(QStringLiteral("gitlabRemove")));
        // On a tab with nothing from GitLab there's nothing about it.
        doc.undoStack()->undo();
        doc.setActiveSheet(doc.project().sheets[0].id);
        doc.setSelection(Selection::ofBackground());
        QTRY_VERIFY(!inspector.findChild<QPushButton *>(QStringLiteral("gitlabRemove")));
    }

private:
    // A document connected to what `server` holds, and its items by name.
    static std::unique_ptr<Document> connected(const StubServer &server, const QJsonArray &issues)
    {
        Keyring::useMemoryForTests();
        auto doc = std::make_unique<Document>(ChartProject::make());
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = GitLab::kKind;
        c.name = QStringLiteral("Planner");
        c.server = GitLabClient::serverText(server.url());
        c.project = QStringLiteral("7");
        c.options = {{QStringLiteral("issues"), QStringLiteral("all")}}; // whatever today is
        Keyring::setToken(c.server, QStringLiteral("good"));
        doc->applyProject(QStringLiteral("Connect"), [&](ChartProject &p) {
            GitLab::connect(p, c, QStringLiteral("Planner"), GitLab::Fetched::fromJson(issues), {}, kToday);
        });
        return doc;
    }
    static QUuid numbered(const Document &doc, int number)
    {
        for (const GanttItem &it : doc.model().items)
            if (it.external && it.external->key == QStringLiteral("#%1").arg(number))
                return it.id;
        qFatal("no #%d", number);
    }
    // Reviews, letting `look` at the sheet before it's accepted, and waits for the end.
    static void review(GitLabSync &sync, const std::function<void(GitLabReviewDialog &)> &look = {})
    {
        QTimer poll;
        poll.setInterval(5);
        connect(&poll, &QTimer::timeout, &sync, [&] {
            if (auto *dialog = sync.findChild<GitLabReviewDialog *>(); dialog && dialog->isVisible()) {
                poll.stop();
                if (look)
                    look(*dialog);
                dialog->accept();
            }
        });
        poll.start();
        sync.review();
        QTRY_VERIFY_WITH_TIMEOUT(!sync.isRefreshing() && !sync.findChild<GitLabReviewDialog *>(), 10000);
    }
    static QList<StubServer::Request> writes(const StubServer &server)
    {
        QList<StubServer::Request> out;
        for (const auto &r : server.requests)
            if (r.verb != "GET")
                out << r;
        return out;
    }

private slots:
    // What's ticked is sent, one request an issue, holding only what changed; and then the two
    // sides agree, whatever is undone.
    void reviewsAndPushes()
    {
        StubServer server;
        WritableProject gitlab;
        gitlab.serve(server);
        auto doc = connected(server, gitlab.issues);
        const QUuid one = numbered(*doc, 1), two = numbered(*doc, 2);
        const QDate start = doc->model().find(one)->start;
        doc->apply(QStringLiteral("Move"), [&](ChartModel &m) {
            m.find(one)->start = start.addDays(-14); // due before GitLab's start: both or neither
            m.find(one)->name = QStringLiteral("Mine");
            m.find(two)->percentComplete = 0.4;
        });
        GitLabSync sync(doc.get());
        sync.resize(700, 40);
        doc->undoStack()->setClean();
        const int steps = doc->undoStack()->count();
        review(sync, [&](GitLabReviewDialog &d) {
            if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
                d.grab().save(dir + QStringLiteral("/gitlab-review.png"));
            QCOMPARE(d.findChild<QPushButton *>(QStringLiteral("send"))->text(), QStringLiteral("Update 1 Issue"));
            QCOMPARE(d.chosen().size(), 3); // reopening isn't ticked
            QVERIFY(writes(server).isEmpty());
        });
        QCOMPARE(writes(server).size(), 1);
        const QJsonObject sent = writes(server)[0].body;
        QCOMPARE(QStringList(sent.keys()), (QStringList{QStringLiteral("due_date"), QStringLiteral("start_date"), QStringLiteral("title")}));
        QCOMPARE(gitlab.issue(1)[QStringLiteral("start_date")].toString(), start.addDays(-14).toString(Qt::ISODate));
        QVERIFY2(sync.text().contains(QLatin1String("1 sent")), qPrintable(sync.text()));
        QCOMPARE(doc->undoStack()->count(), steps); // not an edit to undo
        QVERIFY(doc->isModified());                 // but one to save
        const QUuid sheet = doc->project().activeSheetID;
        QVERIFY(GitLab::pending(doc->project(), sheet, one).isEmpty());
        QCOMPARE(GitLab::pending(doc->project(), sheet, two).size(), 1);

        // Refreshing after it finds nothing.
        const ChartProject before = doc->project();
        sync.refresh();
        QTRY_VERIFY(!sync.isRefreshing());
        QVERIFY2(sync.text().contains(QLatin1String("nothing has changed")), qPrintable(sync.text()));
        QVERIFY(doc->project() == before);

        // Undone past the push, the old dates are the person's change, not GitLab's news.
        doc->undoStack()->undo();
        QCOMPARE(doc->model().find(one)->start, start);
        QCOMPARE(GitLab::pending(doc->project(), sheet, one).size(), 3);
        sync.refresh();
        QTRY_VERIFY(!sync.isRefreshing());
        QVERIFY(sync.text().contains(QLatin1String("nothing has changed")));
        QCOMPARE(doc->model().find(one)->start, start);
        doc->undoStack()->redo();
        QVERIFY(GitLab::pending(doc->project(), sheet, one).isEmpty());
        doc->markSaved();
        QVERIFY(!doc->isModified());
    }

    // While a list is open, the canvas shows where GitLab has each thing, and only then.
    void outlinesWhileListsAreOpen()
    {
        StubServer server;
        WritableProject gitlab;
        gitlab.serve(server);
        auto doc = connected(server, gitlab.issues);
        const QUuid one = numbered(*doc, 1);
        const QDate start = doc->model().find(one)->start;
        doc->apply(QStringLiteral("Move"), [&](ChartModel &m) { m.find(one)->start = start.addDays(14); });
        GitLabSync sync(doc.get());
        CanvasView canvas(doc.get());
        canvas.resize(1100, 700);
        canvas.show();
        QVector<GitLab::Outline> shown;
        connect(&sync, &GitLabSync::outlinesChanged, &sync, [&](const auto &o) { shown = o; });
        connect(&sync, &GitLabSync::outlinesChanged, &canvas, &CanvasView::setOutlines);
        connect(&sync, &GitLabSync::showSelection, &canvas, &CanvasView::showSelection);
        // Whether they make any difference to what's drawn.
        auto outlined = [&] {
            const QImage with = canvas.viewport()->grab().toImage();
            canvas.setOutlines({});
            const bool differs = canvas.viewport()->grab().toImage() != with;
            canvas.setOutlines(shown);
            return differs;
        };
        auto shoot = [&](const char *name) {
            if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
                canvas.grab().save(dir + QLatin1Char('/') + QLatin1String(name));
        };
        QVERIFY(!outlined());
        review(sync, [&](GitLabReviewDialog &d) {
            QTRY_COMPARE(shown.size(), 1);
            QCOMPARE(shown[0].start, start);
            QVERIFY(shown[0].isGoing);
            auto *list = d.findChild<QTreeWidget *>();
            emit list->itemClicked(list->topLevelItem(0), 0);
            QCOMPARE(doc->selection().items, QList<QUuid>{one});
            shoot("gitlab-outline-review.png");
            QVERIFY(outlined());
            list->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
            QTRY_VERIFY(shown.isEmpty());
            QVERIFY(!outlined());
            list->topLevelItem(0)->setCheckState(0, Qt::Checked);
            QTRY_COMPARE(shown.size(), 1);
        });
        QVERIFY(shown.isEmpty()); // sent
        QVERIFY(!outlined());

        // The same thing moved in both places.
        gitlab.change(1, {{QStringLiteral("due_date"), start.addDays(30).toString(Qt::ISODate)}});
        doc->apply(QStringLiteral("Move"), [&](ChartModel &m) { m.find(one)->start = start.addDays(7); });
        sync.refresh();
        QTRY_VERIFY(!sync.isRefreshing());
        QVERIFY2(sync.text().contains(QLatin1String("1 clash<")), qPrintable(sync.text()));
        QTimer::singleShot(0, &sync, [&] {
            auto *settle = sync.findChild<GitLabClashesDialog *>();
            QCOMPARE(shown.size(), 1);
            QCOMPARE(shown[0].start, start.addDays(14)); // only its due date is at issue
            QCOMPARE(shown[0].finish, start.addDays(31));
            QVERIFY(!shown[0].isGoing);
            settle->findChildren<QRadioButton *>()[0]->click(); // which brings it into view
            QVERIFY(outlined());
            shoot("gitlab-outline-clash.png");
            settle->reject();
        });
        sync.settleClashes();
        QVERIFY(shown.isEmpty());
        QVERIFY(!outlined());
    }

    // Changed there since it was last refreshed: that field isn't sent, and the rest is.
    void pushNeverOverwrites()
    {
        StubServer server;
        WritableProject gitlab;
        gitlab.serve(server);
        auto doc = connected(server, gitlab.issues);
        const QUuid one = numbered(*doc, 1), two = numbered(*doc, 2);
        doc->apply(QStringLiteral("Edit"), [&](ChartModel &m) {
            m.find(one)->name = QStringLiteral("Mine");
            m.find(one)->workDays = m.workingDayCount(*m.find(one)) + 1;
            m.find(two)->name = QStringLiteral("Same");
        });
        gitlab.change(1, {{QStringLiteral("title"), QStringLiteral("Theirs")}});
        gitlab.change(2, {{QStringLiteral("title"), QStringLiteral("Same")}});
        GitLabSync sync(doc.get());
        review(sync);
        QCOMPARE(writes(server).size(), 1);
        QCOMPARE(QStringList(writes(server)[0].body.keys()), QStringList{QStringLiteral("due_date")});
        QCOMPARE(gitlab.issue(1)[QStringLiteral("title")].toString(), QStringLiteral("Theirs"));
        QVERIFY2(sync.text().contains(QLatin1String("1 clash<")), qPrintable(sync.text()));
        QCOMPARE(doc->model().find(one)->name, QStringLiteral("Mine"));
        QVERIFY(GitLab::pending(doc->project(), doc->project().activeSheetID, two).isEmpty());
    }

    // One failing doesn't stop the rest, and each says why.
    void pushSaysWhatDidntGo()
    {
        StubServer server;
        WritableProject gitlab;
        gitlab.serve(server);
        auto doc = connected(server, gitlab.issues);
        const QUuid sheet = doc->project().activeSheetID;
        const QUuid one = numbered(*doc, 1), two = numbered(*doc, 2);
        doc->apply(QStringLiteral("Edit"), [&](ChartModel &m) {
            m.find(one)->workDays = m.workingDayCount(*m.find(one)) + 1;
            m.find(one)->name = QStringLiteral("Mine");
            m.find(two)->name = QStringLiteral("Also mine");
        });
        GitLabSync sync(doc.get());
        // A Guest's dates are dropped, and it answers 200.
        gitlab.isGuest = true;
        review(sync);
        QVERIFY2(sync.text().contains(QLatin1String("2 sent")) && sync.text().contains(QLatin1String("#1: GitLab didn't take the due date")),
                 qPrintable(sync.text()));
        const auto left = GitLab::pending(doc->project(), sheet, one);
        QCOMPARE(left.size(), 1);
        QCOMPARE(left[0].field, QStringLiteral("due"));

        // Refused for what it says, and the next still goes.
        gitlab.isGuest = false;
        doc->apply(QStringLiteral("Edit"), [&](ChartModel &m) { m.find(two)->name = QStringLiteral("Again"); });
        auto answer = server.answer;
        server.answer = [&](const StubServer::Request &r) -> StubServer::Response {
            return r.verb == "PUT" && r.path.endsWith(QLatin1String("/1"))
                ? StubServer::Response{400, R"({"message":{"due_date":["must be <b>later</b>"]}})"} : answer(r);
        };
        review(sync);
        QVERIFY2(sync.text().contains(QLatin1String("1 sent")) && sync.text().contains(QLatin1String("#1: GitLab refused the change: due date must be &lt;b&gt;")),
                 qPrintable(sync.text()));
        QCOMPARE(gitlab.issue(2)[QStringLiteral("title")].toString(), QStringLiteral("Again"));

        // The number is the file's word: what it stands for is the ID.
        gitlab.change(1, {{QStringLiteral("id"), 999}});
        const auto before = writes(server).size();
        review(sync);
        QCOMPARE(writes(server).size(), before);
        QVERIFY2(sync.text().contains(QLatin1String("something else in GitLab now")), qPrintable(sync.text()));

        // A redirect isn't followed with a change, and the server going away ends it.
        gitlab.change(1, {{QStringLiteral("id"), doc->model().find(one)->external->id.toInt()}});
        doc->apply(QStringLiteral("Edit"), [&](ChartModel &m) { m.find(two)->name = QStringLiteral("Once more"); });
        server.answer = [&](const StubServer::Request &r) -> StubServer::Response {
            return r.verb == "PUT" ? StubServer::Response{307, "", {{"Location", "/api/v4/projects/7/issues/3"}}} : answer(r);
        };
        const auto sofar = writes(server).size();
        review(sync);
        QCOMPARE(writes(server).size(), sofar + 1);
        QVERIFY2(sync.text().contains(QLatin1String("2 not sent")) && sync.text().contains(QLatin1String("#2: Not tried.")), qPrintable(sync.text()));
    }

    // A token that can only read is replaced, without losing what was ticked.
    void pushAsksForATokenThatCanWrite()
    {
        StubServer server;
        WritableProject gitlab;
        gitlab.canWrite = "writes";
        gitlab.serve(server);
        auto doc = connected(server, gitlab.issues);
        const QUuid one = numbered(*doc, 1);
        doc->apply(QStringLiteral("Edit"), [&](ChartModel &m) {
            m.find(one)->name = QStringLiteral("Mine");
            m.find(one)->start = m.find(one)->start.addDays(-7);
        });
        gitlab.change(1, {{QStringLiteral("start_date"), QStringLiteral("2026-12-01")}});
        GitLabSync sync(doc.get());
        QString asked;
        QTimer prompt;
        prompt.setInterval(5);
        connect(&prompt, &QTimer::timeout, &sync, [&] {
            if (auto *input = sync.findChild<QInputDialog *>(); input && input->isVisible()) {
                asked = input->labelText();
                prompt.stop();
                input->setTextValue(QStringLiteral("writes"));
                input->accept();
            }
        });
        prompt.start();
        review(sync);
        QVERIFY2(asked.contains(QLatin1String("api scope")), qPrintable(asked));
        QCOMPARE(gitlab.issue(1)[QStringLiteral("title")].toString(), QStringLiteral("Mine"));
        // Tried twice, the clash is still listed once.
        QVERIFY2(sync.text().contains(QLatin1String("1 sent")) && sync.text().contains(QLatin1String("1 clash<")), qPrintable(sync.text()));

        // Nothing left: it says so, and asks the server nothing.
        doc->undoStack()->undo();
        doc->amendHistory([&](ChartProject &p) { p.connections.clear(); });
        const auto requests = server.requests.size();
        sync.review();
        QVERIFY(!sync.isRefreshing());
        QVERIFY(sync.text().contains(QLatin1String("nothing to send")));
        QCOMPARE(server.requests.size(), requests);
    }

    // A task with no issue is given one, and stands for it from then on, whatever is undone.
    void createsIssues()
    {
        StubServer server;
        WritableProject gitlab;
        gitlab.serve(server);
        auto doc = connected(server, gitlab.issues);
        QUuid task;
        auto add = [&](const char *name) {
            doc->apply(QStringLiteral("Add Task"), [&](ChartModel &m) {
                GanttItem it = GanttItem::make(ItemKind::Task, QDate(2027, 1, 11), 30);
                it.name = QString::fromLatin1(name);
                it.duration = 5;
                task = it.id;
                m.items.push_back(it);
            });
        };
        add("New one");
        doc->apply(QStringLiteral("Rename"), [&](ChartModel &m) { m.find(numbered(*doc, 1))->name = QStringLiteral("Mine"); });
        GitLabSync sync(doc.get());
        sync.resize(700, 40);
        auto tickNew = [](GitLabReviewDialog &d) {
            auto *list = d.findChild<QTreeWidget *>();
            list->topLevelItem(list->topLevelItemCount() - 1)->setCheckState(0, Qt::Checked);
        };
        review(sync, [&](GitLabReviewDialog &d) {
            auto *send = d.findChild<QPushButton *>(QStringLiteral("send"));
            QCOMPARE(send->text(), QStringLiteral("Update 1 Issue")); // never ticked to begin with
            tickNew(d);
            QCOMPARE(send->text(), QStringLiteral("Update 1 Issue and Create 1"));
            if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
{
                QCoreApplication::processEvents(); // the button's new width
                d.grab().save(dir + QStringLiteral("/gitlab-review-new.png"));
            }
        });
        QCOMPARE(writes(server).size(), 2);
        QCOMPARE(writes(server)[1].verb, QByteArray("POST"));
        QCOMPARE(writes(server)[1].body[QStringLiteral("due_date")].toString(), QStringLiteral("2027-01-15"));
        QVERIFY2(sync.text().contains(QLatin1String("1 sent")) && sync.text().contains(QLatin1String("1 created")), qPrintable(sync.text()));
        QCOMPARE(doc->model().find(task)->external->key, QStringLiteral("#8"));
        const ChartProject before = doc->project();
        sync.refresh();
        QTRY_VERIFY(!sync.isRefreshing());
        QVERIFY2(sync.text().contains(QLatin1String("nothing has changed")), qPrintable(sync.text()));
        QVERIFY(doc->project() == before);
        doc->undoStack()->undo(); // the rename, past the push
        QCOMPARE(doc->model().find(task)->external->key, QStringLiteral("#8"));

        // Made, but the answer was lost: asked for once, and not again until it's settled.
        add("Lost one");
        gitlab.losesAnswers = true;
        auto posts = [&] {
            int n = 0;
            for (const auto &r : server.requests)
                n += r.verb == "POST";
            return n;
        };
        auto onlyNew = [&](GitLabReviewDialog &d) {
            auto *list = d.findChild<QTreeWidget *>();
            for (int i = 0; i < list->topLevelItemCount(); ++i)
                list->topLevelItem(i)->setCheckState(0, Qt::Unchecked);
            tickNew(d);
            QCOMPARE(d.findChild<QPushButton *>(QStringLiteral("send"))->text(), QStringLiteral("Create 1 Issue"));
        };
        review(sync, onlyNew);
        QCOMPARE(posts(), 2);
        QVERIFY2(sync.text().contains(QLatin1String("may or may not have been made")), qPrintable(sync.text()));
        QVERIFY(!doc->model().find(task)->external);
        gitlab.losesAnswers = false;
        review(sync, onlyNew);
        QCOMPARE(posts(), 2);
        QVERIFY2(sync.text().contains(QLatin1String("Lost one: GitLab was given an issue with this name in the last day (#9)")), qPrintable(sync.text()));

        // The next refresh offers to match them, and adds no second task.
        const int items = int(doc->model().items.size()), steps = doc->undoStack()->count();
        QString asked;
        QTimer poll;
        poll.setInterval(5);
        connect(&poll, &QTimer::timeout, &sync, [&] {
            if (auto *box = sync.findChild<QMessageBox *>(); box && box->isVisible()) {
                poll.stop();
                asked = box->text();
                box->defaultButton()->click();
            }
        });
        poll.start();
        sync.refresh();
        QTRY_VERIFY(!sync.isRefreshing());
        QCOMPARE(asked, QStringLiteral("Match 1 task that has the same name as an issue?"));
        QCOMPARE(doc->model().items.size(), items);
        QCOMPARE(doc->undoStack()->count(), steps + 1);
        QCOMPARE(doc->model().find(task)->external->key, QStringLiteral("#9"));
        QVERIFY(GitLab::pending(doc->project(), doc->project().activeSheetID, task).isEmpty());

        // Stopped while one is being made, it says so.
        add("Cancelled one");
        auto answer = server.answer;
        server.answer = [&](const StubServer::Request &r) { return r.verb == "POST" ? StubServer::Response{.isSilent = true} : answer(r); };
        QTimer cancel;
        cancel.setInterval(5);
        connect(&cancel, &QTimer::timeout, &sync, [&] {
            if (posts() < 3)
                return;
            cancel.stop();
            for (auto *b : sync.findChildren<QPushButton *>())
                if (b->text() == QLatin1String("Cancel"))
                    b->click();
        });
        cancel.start();
        review(sync, onlyNew);
        QVERIFY2(sync.text().contains(QLatin1String("Cancelled one: Stopped while its issue was being made")), qPrintable(sync.text()));
    }

    // What holds what, asked for with the issues, and changed from the chart.
    void nestsAndMovesTasks()
    {
        StubServer server;
        WritableProject gitlab;
        QFile f(QStringLiteral(GANTLETT_SAMPLES_DIR "/gitlab/tasks.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject tasks = QJsonDocument::fromJson(f.readAll()).object();
        gitlab.serve(server);
        auto doc = connected(server, gitlab.issues);
        for (const QJsonValue &v : tasks[QStringLiteral("tasks")].toArray())
            gitlab.issues.append(v);
        const QJsonObject parents = tasks[QStringLiteral("parents")].toObject();
        for (auto it = parents.begin(); it != parents.end(); ++it)
            gitlab.parents[it.key()] = it.value().toString();
        GitLabSync sync(doc.get());
        sync.resize(700, 40);
        auto refresh = [&] {
            sync.refresh();
            [&] { QTRY_VERIFY(!sync.isRefreshing()); }();
            return sync.text();
        };
        // A server that won't say what holds what still brings the rest.
        gitlab.hasGraph = false;
        QVERIFY(refresh().contains(QLatin1String("4 added")));
        QVERIFY(doc->model().find(numbered(*doc, 11))->parent.isNull());
        gitlab.hasGraph = true;
        QVERIFY2(refresh().contains(QLatin1String("2 updated")), qPrintable(sync.text()));
        const QUuid one = numbered(*doc, 1), draw = numbered(*doc, 11), write = numbered(*doc, 12);
        QCOMPARE(doc->model().find(draw)->parent, one);
        QVERIFY2(refresh().contains(QLatin1String("nothing has changed")), qPrintable(sync.text()));
        if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty()) {
            CanvasView canvas(doc.get());
            canvas.resize(1100, 700);
            canvas.show();
            doc->setSelection(Selection::ofItems({draw}));
            canvas.showSelection();
            canvas.grab().save(dir + QStringLiteral("/gitlab-nested.png"));
        }

        // Taken out and renamed: two requests, and both kept.
        auto graphs = [&] {
            int n = 0;
            for (const auto &r : server.requests)
                n += r.path == QLatin1String("/api/graphql") && r.body[QStringLiteral("query")].toString().startsWith(QLatin1String("mutation"));
            return n;
        };
        doc->apply(QStringLiteral("Move"), [&](ChartModel &m) {
            m.find(write)->parent = QUuid();
            m.find(write)->name = QStringLiteral("Write it well");
        });
        review(sync, [&](GitLabReviewDialog &d) { QCOMPARE(d.findChild<QPushButton *>(QStringLiteral("send"))->text(), QStringLiteral("Update 1 Issue")); });
        QVERIFY2(sync.text().contains(QLatin1String(">1 sent")), qPrintable(sync.text()));
        QCOMPARE(gitlab.parents.value(QStringLiteral("4302")), QString());
        QCOMPARE(gitlab.issue(12)[QStringLiteral("title")].toString(), QStringLiteral("Write it well"));
        QCOMPARE(graphs(), 1);
        QVERIFY(refresh().contains(QLatin1String("nothing has changed")));

        // Moved there since: not overwritten.
        doc->apply(QStringLiteral("Move back"), [&](ChartModel &m) { m.find(write)->parent = one; });
        gitlab.parents[QStringLiteral("4302")] = QStringLiteral("4203");
        review(sync);
        QVERIFY2(sync.text().contains(QLatin1String("1 clash<")), qPrintable(sync.text()));
        QCOMPARE(graphs(), 1);
        gitlab.parents[QStringLiteral("4302")] = QString();

        // One drawn in an issue is made as its task, then put in it.
        QUuid test;
        doc->apply(QStringLiteral("Add"), [&](ChartModel &m) {
            GanttItem it = GanttItem::make(ItemKind::Task, QDate(2027, 1, 13), 60);
            it.name = QStringLiteral("Test it");
            it.parent = one;
            test = it.id;
            m.items.push_back(it);
        });
        // And only once, though the token gives out in between.
        gitlab.refusals = 1;
        const auto count = gitlab.issues.size();
        QTimer answer;
        answer.setInterval(5);
        connect(&answer, &QTimer::timeout, &sync, [&] {
            if (auto *ask = sync.findChild<QInputDialog *>(); ask && ask->isVisible()) {
                answer.stop();
                ask->setTextValue(QStringLiteral("good"));
                ask->accept();
            }
        });
        answer.start();
        review(sync, [&](GitLabReviewDialog &d) {
            auto *list = d.findChild<QTreeWidget *>();
            list->topLevelItem(list->topLevelItemCount() - 1)->setCheckState(0, Qt::Checked);
        });
        QVERIFY(!answer.isActive());
        QCOMPARE(gitlab.issues.size(), count + 1);
        QVERIFY2(sync.text().contains(QLatin1String("1 created")) && !sync.text().contains(QLatin1String("<br>")), qPrintable(sync.text()));
        const QString made = doc->model().find(test)->external->id;
        QCOMPARE(gitlab.parents.value(made), QStringLiteral("4201"));
        QCOMPARE(gitlab.issues.last()[QStringLiteral("issue_type")].toString(), QStringLiteral("task"));
        QVERIFY(GitLab::pending(doc->project(), doc->project().activeSheetID, test).isEmpty());
        QVERIFY2(refresh().contains(QLatin1String("nothing has changed")), qPrintable(sync.text()));

        // Refused, for a reason GitLab gives with a 200: said, and offered again.
        for (int i = 0; i < gitlab.issues.size(); ++i)
            if (gitlab.issues[i][QStringLiteral("iid")].toInt() == 3) {
                QJsonObject o = gitlab.issues[i].toObject();
                o[QStringLiteral("issue_type")] = QStringLiteral("task");
                gitlab.issues[i] = o;
            }
        doc->apply(QStringLiteral("Move"), [&](ChartModel &m) {
            m.find(numbered(*doc, 3))->kind = ItemKind::Summary;
            m.find(draw)->parent = numbered(*doc, 3);
        });
        review(sync);
        QVERIFY2(sync.text().contains(QLatin1String("not allowed to add this type")), qPrintable(sync.text()));
        QCOMPARE(doc->model().find(draw)->external->synced[QStringLiteral("parent")].toString(), QStringLiteral("4201"));
    }

    // Against a real server, by hand: GANTLETT_LIVE_GITLAB is a scratch project's address and
    // GANTLETT_LIVE_GITLAB_TOKEN a file holding a token that can write to it. Changes its
    // first open issue with both dates, and puts it back. Assigns nobody.
    void livePush()
    {
        const QString where = qEnvironmentVariable("GANTLETT_LIVE_GITLAB");
        if (where.isEmpty())
            QSKIP("GANTLETT_LIVE_GITLAB isn't set");
        QFile file(qEnvironmentVariable("GANTLETT_LIVE_GITLAB_TOKEN"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString token = QString::fromUtf8(file.readAll()).trimmed();
        const auto address = GitLabClient::parseAddress(where);
        QVERIFY(address);
        GitLabClient client(address->server, token);
        Outcome<GitLabClient::Project> project;
        client.project(address->path, project.done());
        QTRY_COMPARE_WITH_TIMEOUT(project.calls, 1, 10000);
        QVERIFY2(project.value, project.error ? qPrintable(project.error->message) : "");
        Outcome<GitLab::Fetched> fetched;
        client.issues(project.value->id, {}, {}, QDate::currentDate(), fetched.done());
        QTRY_COMPARE_WITH_TIMEOUT(fetched.calls, 1, 10000);
        QVERIFY(fetched.value);
        const GitLab::Issue *chosen = nullptr;
        for (const GitLab::Issue &i : fetched.value->issues)
            if (!chosen && !i.isClosed && i.start.isValid() && i.due.isValid())
                chosen = &i;
        QVERIFY(chosen);

        Keyring::useMemoryForTests();
        Document doc(ChartProject::make());
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = GitLab::kKind;
        c.name = QStringLiteral("Live");
        c.server = GitLabClient::serverText(address->server);
        c.project = project.value->id;
        Keyring::setToken(c.server, token);
        doc.applyProject(QStringLiteral("Connect"), [&](ChartProject &p) {
            GitLab::connect(p, c, QStringLiteral("Live"), *fetched.value, {}, QDate::currentDate());
        });
        QUuid item;
        for (const GanttItem &it : doc.model().items)
            if (it.external && it.external->id == chosen->id && it.external->kind == QLatin1String("issue"))
                item = it.id;
        doc.apply(QStringLiteral("Edit"), [&](ChartModel &m) {
            m.find(item)->start = m.find(item)->start.addDays(-28);
            m.find(item)->name += QStringLiteral(" (moved)");
        });
        GitLabSync sync(&doc);
        for (const bool isBack : {false, true}) {
            if (isBack)
                doc.undoStack()->undo();
            review(sync, [&](GitLabReviewDialog &d) { QCOMPARE(d.chosen().size(), 3); });
            QVERIFY2(sync.text().contains(QLatin1String("1 sent")) && !sync.text().contains(QLatin1String("not sent")), qPrintable(sync.text()));
            Outcome<GitLab::Issue> now;
            client.issue(c.project, chosen->key.mid(1), now.done());
            QTRY_COMPARE_WITH_TIMEOUT(now.calls, 1, 10000);
            QCOMPARE(now.value->start, chosen->start.addDays(isBack ? 0 : -28));
            QCOMPARE(now.value->due, chosen->due.addDays(isBack ? 0 : -28));
            QCOMPARE(now.value->title, chosen->title + (isBack ? QString() : QStringLiteral(" (moved)")));
            sync.refresh();
            QTRY_VERIFY_WITH_TIMEOUT(!sync.isRefreshing(), 15000);
            QVERIFY2(sync.text().contains(QLatin1String("nothing has changed")), qPrintable(sync.text()));
        }
    }

    // The same by hand, making an issue and then closing it. It's left there, closed.
    void liveCreate()
    {
        const QString where = qEnvironmentVariable("GANTLETT_LIVE_GITLAB");
        if (where.isEmpty())
            QSKIP("GANTLETT_LIVE_GITLAB isn't set");
        QFile file(qEnvironmentVariable("GANTLETT_LIVE_GITLAB_TOKEN"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString token = QString::fromUtf8(file.readAll()).trimmed();
        const auto address = GitLabClient::parseAddress(where);
        QVERIFY(address);
        GitLabClient client(address->server, token);
        Outcome<GitLabClient::Project> project;
        client.project(address->path, project.done());
        QTRY_COMPARE_WITH_TIMEOUT(project.calls, 1, 10000);
        QVERIFY(project.value);

        Keyring::useMemoryForTests();
        Document doc(ChartProject::make());
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = GitLab::kKind;
        c.name = QStringLiteral("Live");
        c.server = GitLabClient::serverText(address->server);
        c.project = project.value->id;
        Keyring::setToken(c.server, token);
        GanttItem task = GanttItem::make(ItemKind::Task, QDate(2027, 2, 1), 1);
        task.name = QStringLiteral("Gantlett check: created %1 + \"quoted\" & ü").arg(QDateTime::currentSecsSinceEpoch());
        task.duration = 5;
        task.notes = QStringLiteral("From a test.\n/close\n/title Overwritten");
        doc.applyProject(QStringLiteral("Connect"), [&](ChartProject &p) {
            GitLab::connect(p, c, QStringLiteral("Live"), {}, {}, QDate::currentDate());
            p.activeChart().items.push_back(task);
        });
        GitLabSync sync(&doc);
        review(sync, [](GitLabReviewDialog &d) { d.findChild<QTreeWidget *>()->topLevelItem(0)->setCheckState(0, Qt::Checked); });
        QVERIFY2(sync.text().contains(QLatin1String("1 created")) && !sync.text().contains(QLatin1String("<br>")), qPrintable(sync.text()));
        const ExternalRef made = *doc.model().find(task.id)->external;
        auto read = [&] {
            Outcome<GitLab::Issue> now;
            client.issue(c.project, made.key.mid(1), now.done());
            [&] { QTRY_COMPARE_WITH_TIMEOUT(now.calls, 1, 10000); }();
            return now.value.value_or(GitLab::Issue{});
        };
        QCOMPARE(read().title, task.name);
        QVERIFY(!read().isClosed); // its notes were text, not orders
        QCOMPARE(read().due, QDate(2027, 2, 5));
        // Which is how one whose making we never heard of would be found.
        Outcome<QVector<GitLab::Issue>> recent;
        client.recentIssues(c.project, task.name, recent.done());
        QTRY_COMPARE_WITH_TIMEOUT(recent.calls, 1, 10000);
        QVERIFY(recent.value && recent.value->size() == 1);

        doc.apply(QStringLiteral("Finish"), [&](ChartModel &m) { m.find(task.id)->percentComplete = 1; });
        review(sync);
        QVERIFY2(sync.text().contains(QLatin1String("1 sent")), qPrintable(sync.text()));
        QVERIFY(read().isClosed);
    }

    // The same by hand: a task made inside an issue, seen there from another chart, taken out,
    // and both closed. They're left there.
    void liveNest()
    {
        const QString where = qEnvironmentVariable("GANTLETT_LIVE_GITLAB");
        if (where.isEmpty())
            QSKIP("GANTLETT_LIVE_GITLAB isn't set");
        QFile file(qEnvironmentVariable("GANTLETT_LIVE_GITLAB_TOKEN"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString token = QString::fromUtf8(file.readAll()).trimmed();
        const auto address = GitLabClient::parseAddress(where);
        QVERIFY(address);
        GitLabClient client(address->server, token);
        Outcome<GitLabClient::Project> project;
        client.project(address->path, project.done());
        QTRY_COMPARE_WITH_TIMEOUT(project.calls, 1, 10000);
        QVERIFY(project.value);
        Keyring::useMemoryForTests();
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = GitLab::kKind;
        c.name = QStringLiteral("Live");
        c.server = GitLabClient::serverText(address->server);
        c.project = project.value->id;
        Keyring::setToken(c.server, token);
        Document doc(ChartProject::make());
        GanttItem outer = GanttItem::make(ItemKind::Task, QDate(2027, 3, 1), 1), inner = GanttItem::make(ItemKind::Task, QDate(2027, 3, 2), 2);
        outer.name = QStringLiteral("Gantlett check: outer %1").arg(QDateTime::currentSecsSinceEpoch());
        inner.name = QStringLiteral("Gantlett check: inner %1").arg(QDateTime::currentSecsSinceEpoch());
        doc.applyProject(QStringLiteral("Connect"), [&](ChartProject &p) {
            GitLab::connect(p, c, QStringLiteral("Live"), {}, {}, QDate::currentDate());
            p.activeChart().items.push_back(outer);
        });
        GitLabSync sync(&doc);
        const auto tickAll = [](GitLabReviewDialog &d) {
            auto *list = d.findChild<QTreeWidget *>();
            for (int i = 0; i < list->topLevelItemCount(); ++i)
                list->topLevelItem(i)->setCheckState(0, Qt::Checked);
        };
        const auto clean = [&] { return !sync.text().contains(QLatin1String("<br>")); };
        review(sync, tickAll);
        QVERIFY2(sync.text().contains(QLatin1String("1 created")) && clean(), qPrintable(sync.text()));
        doc.apply(QStringLiteral("Nest"), [&](ChartModel &m) {
            m.find(outer.id)->kind = ItemKind::Summary;
            inner.parent = outer.id;
            m.items.push_back(inner);
        });
        review(sync, tickAll);
        QVERIFY2(sync.text().contains(QLatin1String("1 created")) && clean(), qPrintable(sync.text()));
        const ExternalRef in = *doc.model().find(inner.id)->external, out = *doc.model().find(outer.id)->external;

        // Another chart of the same project puts it there too.
        Outcome<GitLab::Fetched> all;
        client.issues(c.project, {}, {}, QDate::currentDate(), all.done());
        QTRY_COMPARE_WITH_TIMEOUT(all.calls, 1, 10000);
        QVERIFY(all.value);
        ChartProject other = ChartProject::make();
        GitLab::connect(other, c, QStringLiteral("Other"), *all.value, {}, QDate::currentDate());
        QString within;
        for (const GanttItem &it : other.activeChart().items)
            if (it.name == inner.name)
                if (const GanttItem *up = other.activeChart().find(it.parent))
                    within = up->name;
        QCOMPARE(within, outer.name);

        doc.apply(QStringLiteral("Take out"), [&](ChartModel &m) {
            m.find(inner.id)->parent = QUuid();
            m.find(inner.id)->percentComplete = 1;
            m.find(outer.id)->kind = ItemKind::Task;
            m.find(outer.id)->percentComplete = 1;
        });
        review(sync, tickAll);
        QVERIFY2(sync.text().contains(QLatin1String("2 sent")) && clean(), qPrintable(sync.text()));
        Outcome<QHash<QString, QString>> parents;
        client.parents(c.project, {in.id}, parents.done());
        QTRY_COMPARE_WITH_TIMEOUT(parents.calls, 1, 10000);
        QCOMPARE(parents.value->value(in.id, QStringLiteral("?")), QString());
        for (const ExternalRef &ref : {in, out}) {
            Outcome<GitLab::Issue> now;
            client.issue(c.project, ref.key.mid(1), now.done());
            QTRY_COMPARE_WITH_TIMEOUT(now.calls, 1, 10000);
            QVERIFY(now.value && now.value->isClosed);
        }
    }
};

QTEST_MAIN(TestGitLab)
#include "tst_gitlab.moc"
