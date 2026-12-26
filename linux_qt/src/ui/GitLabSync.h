#pragma once

#include "doc/Document.h"
#include "model/GitLab.h"
#include "net/GitLabClient.h"

#include <QWidget>
#include <memory>

class QLabel;
class QPushButton;
class QToolButton;

// Connecting a document to GitLab and refreshing it, and the strip above the canvas that says
// how that's going and what it did, each part of which selects its tasks. Hidden otherwise.
//
// Only connect(), refresh(), and review() reach a server, and only what's ticked in a review
// is ever written there. The document stays usable while one runs, and
// what comes back is settled against it as it is then, as one undo step.
class GitLabSync : public QWidget
{
    Q_OBJECT
public:
    explicit GitLabSync(Document *doc, QWidget *parent = nullptr);

    void connectToGitLab();
    // Every GitLab connection, one after another, or just those with something on `sheet`.
    void refresh(const QUuid &sheet = {});
    // The connections that would be.
    QList<QUuid> refreshable(const QUuid &sheet = {}) const;
    // Shows what the chart has changed, for each connection in turn, and sends what's ticked:
    // one issue at a time, each read again first.
    void review();
    // The second half of it, for one connection.
    void push(const QUuid &connection, const QVector<GitLab::Offer> &chosen, const QVector<GitLab::Draft> &drafts = {});
    bool isRefreshing() const { return m_client != nullptr; }
    void settleClashes();

    // Applies what the Connect dialog came back with.
    void finishConnecting(const Connection &connection, const QString &title, const GitLab::Fetched &fetched,
                          const QVector<GitLab::NameMatch> &matches);
    // What the strip says, for tests.
    QString text() const;

signals:
    // Something was selected that may be out of sight.
    void showSelection(bool behindList);
    // Where GitLab has what a list is about, while it's open; nothing once it closes.
    void outlinesChanged(const QVector<GitLab::Outline> &outlines);
    void stateChanged();

private:
    void reset();
    void next();
    void nextReview();
    // One request's worth of a push: the changes to one thing, or an issue to make.
    struct Job {
        QVector<GitLab::Offer> offers;
        std::optional<GitLab::Draft> draft;
    };
    void nextPush();
    void create(const GitLab::Draft &draft);
    void created(const GitLab::Draft &draft, const std::optional<GitLab::Issue> &issue, const std::optional<GitLabClient::Error> &error);
    // Which of `matches` to connect; nothing if the person thought better of it all.
    std::optional<QVector<GitLab::NameMatch>> askMatches(const QString &title, const QVector<GitLab::NameMatch> &matches);
    template <typename T> void pushOne(const QVector<GitLab::Offer> &offers, const std::optional<T> &now, const std::optional<GitLabClient::Error> &error);
    template <typename T> void pushed(const GitLab::Step &step, const std::optional<T> &now, const std::optional<GitLabClient::Error> &error);
    // Last, puts one of GitLab's tasks in the issue it's in on the chart, if that's wanted.
    void sendParent(const std::optional<GitLab::Offer> &offer);
    void failed(const Job &job, const QString &why);
    // Whether `error` ends the whole push rather than one issue's.
    bool endsPush(const Job &job, const GitLabClient::Error &error);
    // Makes the client for a connection, asking for a token if there's none, or `why` there's
    // to be another. If it can't, says so and stops.
    bool open(const Connection &connection, const QString &why = {});
    void dropClient();
    void stop(const QString &message = {});
    void finish();
    void add(const GitLab::Result &result, const GitLab::Fetched &fetched);
    void say(const QString &message, bool isRunning);
    void select(const QString &part);
    void showOnChart(const QSet<QUuid> &items, bool behindList);
    QString askForToken(const Connection &connection, const QString &why);

    Document *m_doc;
    std::unique_ptr<GitLabClient> m_client;
    QList<QUuid> m_waiting;
    // A push: what's left of it, each entry about one issue or milestone.
    struct Failure {
        QString key;
        QString why;
    };
    Connection m_pushing;
    QVector<Job> m_queue;
    QString m_making; // the task whose issue is being made, until GitLab answers
    int m_queued = 0;
    bool m_isPush = false;
    QList<QUuid> m_sent, m_created, m_notSent;
    QVector<Failure> m_failures;
    GitLab::Result m_result; // of the whole run
    GitLab::Fetched m_fetched;
    QLabel *m_label;
    QPushButton *m_cancel, *m_settle;
    QToolButton *m_close;
};
