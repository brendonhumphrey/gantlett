#pragma once

#include "model/GitLab.h"

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QHash>
#include <QUrl>
#include <functional>

class QNetworkReply;

// A GitLab project over its REST API (docs/spec/gitlab.md, Talking to the server). One request
// at a time. Only updateIssue, updateMilestone,
// createIssue, and setParent write anything. What holds what is GraphQL's alone to say.
//
// The token is sent only to the server it was given for: a redirect anywhere else is an
// error, not followed. It never appears in an error, a log, or an address.
class GitLabClient : public QObject
{
    Q_OBJECT
public:
    // A project's address as copied from a browser, taken apart. Nothing if it isn't one.
    struct Address {
        QUrl server;  // scheme, host, and port
        QString path; // "tools/planner"
        // Whether the token could be read on the way, which the person is warned about.
        bool isUnencrypted() const { return server.scheme() == QLatin1String("http"); }
    };
    static std::optional<Address> parseAddress(const QString &text);

    struct Error {
        // NeedsScope: the token can read but not write. Refused: this change, for what it says.
        enum class Kind { SignedOut, NeedsScope, Forbidden, NotFound, Refused, Redirected, Unreachable, Server, Unreadable };
        Kind kind;
        QString message; // in plain words, for the person
    };

    struct Project {
        QString id; // its number, which outlives a rename
        QString name;
        QString path;
    };
    // What a server can do, from its /metadata.
    struct Metadata {
        QString version;
        bool isEnterprise = false;
        QString plan; // from GitLab 19.6; empty before
    };
    // Which issues a connection asks for: its `options`.
    struct Choice {
        bool isEverything = false;  // or what's open, and closed in the last 30 days
        QString label;
        QString milestone;

        static Choice fromOptions(const QJsonObject &options);
        QJsonObject toOptions(QJsonObject options = {}) const;
    };
    // The server as a connection and the keyring name it: "https://host:port".
    static QString serverText(const QUrl &server) { return server.toString(QUrl::RemovePath | QUrl::StripTrailingSlash); }

    static constexpr int kRecentDays = 30;
    static constexpr int kPageSize = 100;
    // Above this many, connecting asks for a narrower choice.
    static constexpr int kMostIssues = 1000;

    GitLabClient(const QUrl &server, const QString &token, QObject *parent = nullptr);
    ~GitLabClient() override;

    template <typename T> using Done = std::function<void(const std::optional<T> &, const std::optional<Error> &)>;

    // Each calls back once, later, unless cancelled. Only one runs at a time.
    void project(const QString &path, Done<Project> done);
    void metadata(Done<Metadata> done);
    // How many issues `choice` would bring, without fetching them. At most: an issue changed
    // but not closed in the last 30 days is counted, and dropped when fetched.
    void count(const QString &project, const Choice &choice, Done<int> done);
    // Everything `choice` asks for, and every issue in `onChart` (id to number), so one
    // that has been closed or relabelled out of the choice is still updated.
    void issues(const QString &project, const Choice &choice, const QHash<QString, QString> &onChart, const QDate &today,
                Done<GitLab::Fetched> done);

    // One issue or milestone of a project numbered `project`, and changing the fields in
    // `body`, all in one request. Each calls back with it as it now is, which is the only way
    // to know what was taken: GitLab leaves out what the token's role may not change and
    // still says it went well.
    void issue(const QString &project, const QString &number, Done<GitLab::Issue> done);
    void updateIssue(const QString &project, const QString &number, const QJsonObject &body, Done<GitLab::Issue> done);
    void milestone(const QString &project, const QString &id, Done<GitLab::Milestone> done);
    void updateMilestone(const QString &project, const QString &id, const QJsonObject &body, Done<GitLab::Milestone> done);

    // Which issue holds each of these tasks (by ID, empty for none), leaving out any it can't
    // see; and putting one in an issue, or with an empty `parent` out of it, which calls back
    // with the one it's then in.
    void parents(const QString &project, const QStringList &ids, Done<QHash<QString, QString>> done);
    void setParent(const QString &id, const QString &parent, Done<QString> done);

    // Makes an issue. Never sent twice by itself: with no answer, there's no telling whether
    // it was made.
    void createIssue(const QString &project, const QJsonObject &body, Done<GitLab::Issue> done);
    // The open issues made in the last day with exactly this title, which is how one made
    // without our hearing of it is found.
    void recentIssues(const QString &project, const QString &title, Done<QVector<GitLab::Issue>> done);

    // Stops whatever is running; it doesn't call back.
    void cancel();

    // For tests: how long to wait to connect, and to be answered.
    void setTimeouts(int connectMs, int answerMs);

signals:
    void progress(int fetched);
    // The server asked us to slow down.
    void waiting(int seconds);

private:
    struct Answer {
        QJsonDocument body;
        int nextPage = 0;
        int total = -1;
    };
    using Answered = std::function<void(const std::optional<Answer> &, const std::optional<Error> &)>;
    using Query = QList<std::pair<QString, QString>>;
    using Listed = std::function<void(const std::optional<QJsonArray> &, const std::optional<Error> &)>;

    void get(const QString &path, const Query &query, Answered done);
    struct Request {
        QUrl url;
        QByteArray change; // the body of a PUT or POST; empty for a GET
        QString missing;   // what a "not found" means
        int redirects = 0;
        bool isNew = false; // a POST
        bool isGraph = false; // GraphQL, a POST even to read, which answers 200 to a refusal
        bool isRead = false;  // nothing is changed, though there's a body
    };
    void send(const Request &r, Answered done);
    void finished(QNetworkReply *reply, const Request &r, bool timedOut, const Answered &done);
    void graph(const QString &query, const QJsonObject &variables, bool isRead, Answered done);
    void addParents(const QString &project, GitLab::Fetched fetched, Done<GitLab::Fetched> done);
    template <typename T> void one(const char *kind, const QString &project, const QString &number, const QJsonObject &change, Done<T> done);
    void list(const QString &path, const Query &query, int page, QJsonArray soFar, Listed done);
    static QList<Query> queries(const Choice &choice, const QDate &today);

    QNetworkAccessManager m_network;
    QUrl m_server;
    QByteArray m_token;
    QPointer<QNetworkReply> m_reply;
    QTimer m_retry;
    int m_fetched = 0;
    int m_connectMs = 10000;
    int m_answerMs = 30000;
};
