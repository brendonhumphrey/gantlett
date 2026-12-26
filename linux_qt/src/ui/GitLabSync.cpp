#include "GitLabSync.h"

#include "GitLabDialogs.h"
#include "net/Keyring.h"

#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTimeZone>
#include <QToolButton>
#include <algorithm>
#include <utility>

GitLabSync::GitLabSync(Document *doc, QWidget *parent) : QWidget(parent), m_doc(doc)
{
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(10, 3, 6, 3);
    m_label = new QLabel;
    m_label->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    m_label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_label->setWordWrap(true);
    l->addWidget(m_label, 1);
    m_settle = new QPushButton(QStringLiteral("Settle Clashes…"));
    l->addWidget(m_settle);
    m_cancel = new QPushButton(QStringLiteral("Cancel"));
    l->addWidget(m_cancel);
    m_close = new QToolButton;
    m_close->setText(QStringLiteral("✕"));
    m_close->setAutoRaise(true);
    m_close->setToolTip(QStringLiteral("Close"));
    l->addWidget(m_close);
    connect(m_label, &QLabel::linkActivated, this, &GitLabSync::select);
    connect(m_settle, &QPushButton::clicked, this, &GitLabSync::settleClashes);
    connect(m_cancel, &QPushButton::clicked, this, [this] { stop(); });
    connect(m_close, &QToolButton::clicked, this, &QWidget::hide);
    hide();
}

QString GitLabSync::text() const { return isHidden() ? QString() : m_label->text(); }

void GitLabSync::say(const QString &message, bool isRunning)
{
    m_label->setText(message);
    m_cancel->setVisible(isRunning);
    m_close->setVisible(!isRunning);
    m_settle->setVisible(!isRunning && !m_result.clashes.isEmpty());
    show();
    emit stateChanged();
}

QList<QUuid> GitLabSync::refreshable(const QUuid &sheet) const
{
    const ChartProject &p = m_doc->project();
    QList<QUuid> out;
    for (const Connection &c : p.connections) {
        if (c.kind != GitLab::kKind)
            continue;
        const int index = sheet.isNull() ? -1 : p.indexOf(sheet);
        if (sheet.isNull()
            || (index >= 0 && std::any_of(p.sheets[index].chart.items.cbegin(), p.sheets[index].chart.items.cend(),
                                          [&](const GanttItem &it) { return it.external && it.external->connection == c.id; })))
            out << c.id;
    }
    return out;
}

void GitLabSync::connectToGitLab()
{
    if (isRefreshing())
        return;
    GitLabConnectDialog dialog(m_doc->project(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    // Drawn before the tracker existed, perhaps: offered, never assumed.
    ChartProject trial = m_doc->project();
    trial.connections.push_back(dialog.connection());
    QVector<GitLab::NameMatch> matches = GitLab::nameMatches(trial, dialog.connection().id, dialog.fetched());
    if (!matches.isEmpty()) {
        const auto chosen = askMatches(QStringLiteral("Connect to GitLab"), matches);
        if (!chosen)
            return;
        matches = *chosen;
    }
    finishConnecting(dialog.connection(), dialog.title(), dialog.fetched(), matches);
}

std::optional<QVector<GitLab::NameMatch>> GitLabSync::askMatches(const QString &title, const QVector<GitLab::NameMatch> &matches)
{
    QMessageBox box(QMessageBox::Question, title,
                    matches.size() == 1 ? QStringLiteral("Match 1 task that has the same name as an issue?")
                                        : QStringLiteral("Match %1 tasks that have the same names as issues?").arg(matches.size()),
                    QMessageBox::NoButton, this);
    box.setInformativeText(QStringLiteral("Matched tasks stay where they are and stand for their issues. Otherwise those issues "
                                          "are added as new tasks."));
    QStringList names;
    for (const GitLab::NameMatch &m : std::as_const(matches))
        names << QStringLiteral("%1  %2").arg(m.issue.key, m.issue.title);
    box.setDetailedText(names.join(QLatin1Char('\n')));
    QPushButton *match = box.addButton(QStringLiteral("Match"), QMessageBox::AcceptRole);
    QPushButton *separate = box.addButton(QStringLiteral("Add as New"), QMessageBox::DestructiveRole);
    QPushButton *cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(match);
    box.setEscapeButton(cancel);
    box.exec();
    if (box.clickedButton() == separate)
        return QVector<GitLab::NameMatch>();
    if (box.clickedButton() != match)
        return std::nullopt;
    return matches;
}

void GitLabSync::finishConnecting(const Connection &connection, const QString &title, const GitLab::Fetched &fetched,
                                  const QVector<GitLab::NameMatch> &matches)
{
    reset();
    m_doc->applyProject(QStringLiteral("Connect to GitLab"), [&](ChartProject &p) {
        Connection c = connection;
        c.lastRefreshed = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch(), QTimeZone::UTC);
        add(GitLab::connect(p, c, title, fetched, matches, QDate::currentDate()), fetched);
    });
    finish();
}

QString GitLabSync::askForToken(const Connection &connection, const QString &why)
{
    // The file named this server, so the person is shown where the token would go.
    bool ok = false;
    QString prompt = QStringLiteral("%1\n\nAccess token for %2:").arg(why, connection.server);
    if (connection.server.startsWith(QLatin1String("http:")))
        prompt.prepend(QStringLiteral("This connection isn't encrypted, so the token can be read on the way.\n\n"));
    const QString token = QInputDialog::getText(this, m_isPush ? QStringLiteral("Review Changes for GitLab") : QStringLiteral("Refresh from GitLab"), prompt, QLineEdit::Password, {}, &ok).trimmed();
    return ok ? token : QString();
}

void GitLabSync::refresh(const QUuid &sheet)
{
    if (isRefreshing())
        return;
    m_waiting = refreshable(sheet);
    reset();
    if (!m_waiting.isEmpty())
        next();
}

void GitLabSync::reset()
{
    m_result = {};
    m_fetched = {};
    m_isPush = false;
    m_queue.clear();
    m_sent.clear();
    m_created.clear();
    m_making.clear();
    m_notSent.clear();
    m_failures.clear();
}

void GitLabSync::next()
{
    dropClient();
    const Connection *found = nullptr;
    while (!found && !m_waiting.isEmpty())
        found = External::findConnection(m_doc->project(), m_waiting.takeFirst());
    if (!found)
        return finish();
    const Connection c = *found;
    if (!open(c))
        return;
    const QString doing = QStringLiteral("Refreshing from %1…").arg(c.name.toHtmlEscaped());
    connect(m_client.get(), &GitLabClient::progress, this,
            [=, this](int n) { say(QStringLiteral("%1 %2 fetched").arg(doing).arg(n), true); });
    say(doing, true);
    m_client->issues(c.project, GitLabClient::Choice::fromOptions(c.options), GitLab::issueNumbers(m_doc->project(), c.id),
                     QDate::currentDate(), [=, this](const std::optional<GitLab::Fetched> &fetched, const std::optional<GitLabClient::Error> &error) {
                         if (!fetched) {
                             if (error->kind != GitLabClient::Error::Kind::SignedOut)
                                 return stop(error->message);
                             // Asked for once more; what's saved is replaced only by another.
                             const QString again = askForToken(c, error->message);
                             if (again.isEmpty())
                                 return stop(error->message);
                             Keyring::setToken(c.server, again);
                             m_waiting.prepend(c.id);
                             return next();
                         }
                         // Before adding an issue beside a task it may already be: one whose
                         // making we never heard the end of, or drawn by hand.
                         QVector<GitLab::NameMatch> matches = GitLab::nameMatches(m_doc->project(), c.id, *fetched);
                         if (!matches.isEmpty()) {
                             const auto chosen = askMatches(QStringLiteral("Refresh from GitLab"), matches);
                             if (!chosen)
                                 return stop();
                             matches = *chosen;
                         }
                         m_doc->applyProject(QStringLiteral("Refresh from GitLab"), [&](ChartProject &p) {
                             const ChartProject before = p;
                             GitLab::adopt(p, c.id, matches);
                             add(GitLab::refresh(p, c.id, *fetched, QDate::currentDate()), *fetched);
                             // Only along with a change, or every refresh would leave the
                             // document edited.
                             for (Connection &each : p.connections)
                                 if (each.id == c.id && !(p == before))
                                     each.lastRefreshed = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch(), QTimeZone::UTC);
                         });
                         next();
                     });
}

namespace {
// The file's word, which goes into an address, so checked.
bool isNumber(const QString &s)
{
    return !s.isEmpty() && std::all_of(s.cbegin(), s.cend(), [](QChar ch) { return ch >= u'0' && ch <= u'9'; });
}
} // namespace

bool GitLabSync::open(const Connection &c, const QString &why)
{
    dropClient();
    const auto address = GitLabClient::parseAddress(c.server + QStringLiteral("/a/b"));
    if (!address || GitLabClient::serverText(address->server) != c.server || !isNumber(c.project)) {
        stop(QStringLiteral("%1 has an address Gantlett can't use.").arg(c.name));
        return false;
    }
    QString token = why.isEmpty() ? Keyring::token(c.server) : QString();
    if (token.isEmpty()) {
        token = askForToken(c, why.isEmpty() ? QStringLiteral("There's no token saved for this server.") : why);
        if (token.isEmpty()) {
            stop(why);
            return false;
        }
        if (const QString failed = Keyring::setToken(c.server, token); !failed.isEmpty()) {
            stop(QStringLiteral("The token couldn't be saved in %1: %2").arg(Keyring::place(), failed));
            return false;
        }
    }
    m_client = std::make_unique<GitLabClient>(address->server, token);
    connect(m_client.get(), &GitLabClient::waiting, this,
            [this](int s) { say(QStringLiteral("GitLab asked us to slow down. Waiting %1 seconds…").arg(s), true); });
    return true;
}

// ---------------------------------------------------------------------------------------
// Sending changes back

void GitLabSync::review()
{
    if (isRefreshing())
        return;
    reset();
    m_isPush = true;
    m_waiting = refreshable();
    nextReview();
}

void GitLabSync::nextReview()
{
    dropClient();
    const ChartProject &p = m_doc->project();
    const Connection *found = nullptr;
    while (!found && !m_waiting.isEmpty()) {
        const QUuid id = m_waiting.takeFirst();
        const GitLab::Review any = GitLab::review(p, id, {});
        if (!any.isEmpty())
            found = External::findConnection(p, id);
    }
    if (!found)
        return finish();
    const Connection c = *found;
    if (!open(c))
        return;
    say(QStringLiteral("Asking %1 what it can take…").arg(c.name.toHtmlEscaped()), true);
    auto asked = std::make_shared<std::function<void(const std::optional<GitLabClient::Metadata> &, const std::optional<GitLabClient::Error> &)>>();
    *asked = [=, this, weak = std::weak_ptr(asked)](const std::optional<GitLabClient::Metadata> &m, const std::optional<GitLabClient::Error> &error) {
        using Kind = GitLabClient::Error::Kind;
        if (error && error->kind == Kind::SignedOut) {
            if (open(c, error->message))
                m_client->metadata([again = weak.lock()](const auto &v, const auto &e) { (*again)(v, e); });
            return;
        }
        // Too old to say, or not telling us: too old for start dates then.
        if (error && error->kind != Kind::NotFound && error->kind != Kind::Forbidden)
            return stop(error->message);
        dropClient();
        const GitLab::Limits limits = m ? GitLab::Limits::from(m->version, m->isEnterprise, m->plan) : GitLab::Limits{false, true};
        const GitLab::Review review = GitLab::review(m_doc->project(), c.id, limits);
        GitLabReviewDialog dialog(m_doc->project(), c, review, this);
        connect(&dialog, &GitLabReviewDialog::ticksChanged, this,
                [&] { emit outlinesChanged(GitLab::outlines(m_doc->project(), dialog.chosen())); });
        connect(&dialog, &GitLabReviewDialog::showItem, this, [this](const QUuid &item) { showOnChart({item}, true); });
        const int answer = dialog.exec();
        emit outlinesChanged({});
        if (answer != QDialog::Accepted)
            return stop();
        push(c.id, dialog.chosen(), dialog.chosenDrafts());
    };
    m_client->metadata([asked](const auto &v, const auto &e) { (*asked)(v, e); });
}

void GitLabSync::push(const QUuid &connection, const QVector<GitLab::Offer> &chosen, const QVector<GitLab::Draft> &drafts)
{
    m_isPush = true;
    m_queue.clear();
    for (const GitLab::Offer &o : chosen) {
        if (m_queue.isEmpty() || !m_queue.last().offers.first().ref.matches(o.ref))
            m_queue.push_back({});
        m_queue.last().offers << o;
    }
    for (const GitLab::Draft &d : drafts)
        m_queue.push_back({{}, d});
    m_queued = int(m_queue.size());
    const Connection *c = External::findConnection(m_doc->project(), connection);
    if (!c)
        return finish();
    m_pushing = *c;
    if (open(m_pushing))
        nextPush();
}

void GitLabSync::nextPush()
{
    if (m_queue.isEmpty())
        return nextReview();
    const Job job = m_queue.takeFirst();
    say(QStringLiteral("Sending %1 of %2 to %3…").arg(m_queued - m_queue.size()).arg(m_queued).arg(m_pushing.name.toHtmlEscaped()), true);
    if (job.draft)
        return create(*job.draft);
    const QVector<GitLab::Offer> offers = job.offers;
    const ExternalRef &ref = offers.first().ref;
    const bool isIssue = ref.kind == QLatin1String("issue");
    const QString number = isIssue ? ref.key.mid(1) : ref.id;
    if (!isNumber(number)) {
        failed({offers, {}}, QStringLiteral("Its number in GitLab isn't known. Refresh first."));
        return nextPush();
    }
    if (isIssue)
        m_client->issue(m_pushing.project, number, [=, this](const auto &now, const auto &error) { pushOne(offers, now, error); });
    else
        m_client->milestone(m_pushing.project, number, [=, this](const auto &now, const auto &error) { pushOne(offers, now, error); });
}

template <typename T>
void GitLabSync::pushOne(const QVector<GitLab::Offer> &offers, const std::optional<T> &now, const std::optional<GitLabClient::Error> &error)
{
    if (!now) {
        if (endsPush({offers, {}}, *error))
            return;
        failed({offers, {}}, error->message);
        return nextPush();
    }
    constexpr bool isIssue = std::is_same_v<T, GitLab::Issue>;
    const ExternalRef &ref = offers.first().ref;
    if (now->id != ref.id) {
        // The number is the file's word; the ID is what it stands for.
        failed({offers, {}}, QStringLiteral("%1 is something else in GitLab now. Refresh first.").arg(ref.key));
        return nextPush();
    }
    if constexpr (isIssue) {
        if (!now->movedTo.isEmpty()) {
            failed({offers, {}}, QStringLiteral("The issue has been moved to another project."));
            return nextPush();
        }
        // Only when it's to change, since it takes a request of its own.
        if (!now->parent && std::any_of(offers.begin(), offers.end(), [](const GitLab::Offer &o) { return o.field == QLatin1String("parent"); }))
            return m_client->parents(m_pushing.project, {now->id}, [=, this, found = *now](const auto &parents, const auto &e) {
                std::optional<GitLab::Issue> known;
                if (parents) {
                    known = found;
                    known->parent = parents->value(found.id);
                }
                pushOne(offers, known, e);
            });
        m_fetched.issues << *now; // names whoever a clash is about
    }
    GitLab::Step step = GitLab::step(offers, GitLab::values(*now));
    for (const GitLab::Clash &clash : std::as_const(step.clashes)) {
        // Once, though the issue may be tried again with another token.
        m_result.clashes.removeIf([&](const GitLab::Clash &c) { return c.item == clash.item && c.field == clash.field; });
        m_result.clashes << clash;
    }
    if (!step.already.isEmpty())
        m_doc->amendHistory([&](ChartProject &p) {
            for (const GitLab::Offer &o : std::as_const(step.already)) {
                if constexpr (isIssue)
                    GitLab::recordPushed(p, o, o.value, now->checklist);
                else
                    GitLab::recordPushed(p, o, o.value);
            }
        });
    if (step.sending.isEmpty())
        return nextPush();
    const QString number = isIssue ? ref.key.mid(1) : ref.id;
    if (step.body.isEmpty())
        return sendParent(step.sending.first());
    auto done = [=, this](const std::optional<T> &after, const std::optional<GitLabClient::Error> &e) { pushed(step, after, e); };
    if constexpr (isIssue) {
        if (now->lockVersion.isDouble() && step.body.contains(QStringLiteral("title")))
            step.body[QStringLiteral("lock_version")] = now->lockVersion;
        m_client->updateIssue(m_pushing.project, number, step.body, done);
    } else {
        m_client->updateMilestone(m_pushing.project, number, step.body, done);
    }
}

template <typename T>
void GitLabSync::pushed(const GitLab::Step &step, const std::optional<T> &after, const std::optional<GitLabClient::Error> &error)
{
    if (!after) {
        if (endsPush({step.sending, {}}, *error))
            return;
        failed({step.sending, {}}, error->message);
        return nextPush();
    }
    std::optional<GitLab::Offer> parent;
    // What came back is what GitLab holds, whatever was asked for.
    const QJsonObject now = GitLab::values(*after);
    QVector<std::pair<GitLab::Offer, QJsonValue>> took;
    QVector<GitLab::Offer> dropped;
    for (const GitLab::Offer &o : step.sending) {
        if (o.field == QLatin1String("parent")) {
            parent = o;
            continue;
        }
        const QJsonValue holds = now.value(o.field);
        const bool isSome = o.field == QLatin1String("assignees") && holds != o.agreed && !holds.toArray().isEmpty();
        if (holds == o.value || isSome)
            took.push_back({o, holds});
        else
            dropped << o;
        if (holds != o.value && isSome)
            m_failures.push_back({o.ref.key, QStringLiteral("GitLab didn't keep everybody assigned.")});
    }
    if (!took.isEmpty()) {
        std::optional<double> checklist;
        if constexpr (std::is_same_v<T, GitLab::Issue>)
            checklist = after->checklist;
        // At once, so stopping halfway leaves a true record.
        m_doc->amendHistory([&](ChartProject &p) {
            for (const auto &[o, holds] : std::as_const(took))
                GitLab::recordPushed(p, o, holds, checklist);
        });
        m_sent << took.first().first.item;
    }
    if (!dropped.isEmpty()) {
        QStringList names;
        for (const GitLab::Offer &o : std::as_const(dropped))
            names << GitLab::fieldName(o.field).toLower();
        failed({dropped, {}}, QStringLiteral("GitLab didn't take the %1. The token's role may not be allowed to change it.").arg(names.join(QStringLiteral(" or "))));
    }
    sendParent(parent);
}

void GitLabSync::sendParent(const std::optional<GitLab::Offer> &offer)
{
    if (!offer)
        return nextPush();
    m_client->setParent(offer->ref.id, offer->value.toString(), [=, this, o = *offer](const std::optional<QString> &now, const auto &error) {
        if (!now) {
            if (endsPush({{o}, {}}, *error))
                return;
            failed({{o}, {}}, error->message);
        } else if (*now != o.value.toString()) {
            failed({{o}, {}}, QStringLiteral("GitLab didn't take the parent. The token's role may not be allowed to change it."));
        } else {
            m_doc->amendHistory([&](ChartProject &p) { GitLab::recordPushed(p, o, o.value); });
            if (!m_sent.contains(o.item) && !m_created.contains(o.item))
                m_sent << o.item;
        }
        nextPush();
    });
}

void GitLabSync::create(const GitLab::Draft &draft)
{
    // One made a moment ago without our hearing of it would otherwise be made again.
    m_client->recentIssues(m_pushing.project, draft.name, [=, this](const auto &found, const auto &error) {
        if (!found) {
            if (endsPush({{}, draft}, *error))
                return;
            failed({{}, draft}, error->message);
            return nextPush();
        }
        for (const GitLab::Issue &i : *found)
            if (!GitLab::isKnown(m_doc->project(), m_pushing.id, i)) {
                failed({{}, draft}, QStringLiteral("GitLab was given an issue with this name in the last day (%1). Refresh to match them, or "
                                                   "rename the task.").arg(i.key));
                return nextPush();
            }
        m_making = draft.name;
        m_client->createIssue(m_pushing.project, draft.body(), [=, this](const auto &issue, const auto &e) { created(draft, issue, e); });
    });
}

void GitLabSync::created(const GitLab::Draft &draft, const std::optional<GitLab::Issue> &issue, const std::optional<GitLabClient::Error> &error)
{
    m_making.clear();
    if (!issue) {
        if (endsPush({{}, draft}, *error))
            return;
        failed({{}, draft}, error->message);
        return nextPush();
    }
    m_fetched.issues << *issue;
    m_doc->amendHistory([&](ChartProject &p) { GitLab::recordCreated(p, m_pushing.id, draft, *issue); });
    m_created << draft.item;
    const QJsonObject now = GitLab::values(*issue);
    QStringList names;
    for (auto it = draft.sent.begin(); it != draft.sent.end(); ++it)
        if (it.key() != QLatin1String("parent") && now.value(it.key()) != it.value())
            names << GitLab::fieldName(it.key()).toLower();
    if (!names.isEmpty())
        m_failures.push_back({issue->key, QStringLiteral("GitLab made it without the %1. The token's role may not be allowed to set it.")
                                              .arg(names.join(QStringLiteral(" or ")))});
    const QString parent = draft.sent.value(QLatin1String("parent")).toString();
    if (parent.isEmpty())
        return nextPush();
    ExternalRef ref;
    ref.connection = m_pushing.id;
    ref.kind = QStringLiteral("issue");
    ref.id = issue->id;
    ref.key = issue->key;
    sendParent(GitLab::Offer{draft.sheet, draft.item, ref, QStringLiteral("parent"), QJsonValue(QJsonValue::Null), parent, parent});
}

void GitLabSync::failed(const Job &job, const QString &why)
{
    const QUuid item = job.draft ? job.draft->item : job.offers.first().item;
    QString key = job.draft ? job.draft->name.simplified() : job.offers.first().ref.key;
    if (key.isEmpty())
        if (const int sheet = m_doc->project().indexOf(job.offers.first().sheet); sheet >= 0)
            if (const GanttItem *it = m_doc->project().sheets[sheet].chart.find(item))
                key = it->name.simplified();
    m_failures.push_back({key, why});
    if (!m_notSent.contains(item))
        m_notSent << item;
}

bool GitLabSync::endsPush(const Job &job, const GitLabClient::Error &error)
{
    using Kind = GitLabClient::Error::Kind;
    if (error.kind == Kind::NotFound || error.kind == Kind::Refused)
        return false;
    if (error.kind == Kind::SignedOut || error.kind == Kind::NeedsScope) {
        // Nothing was written, so the same issue is tried again with another token. What's
        // been sent is kept either way.
        dropClient();
        if (const QString token = askForToken(m_pushing, error.message); !token.isEmpty()) {
            Keyring::setToken(m_pushing.server, token);
            m_queue.prepend(job);
            if (open(m_pushing))
                nextPush();
            return true;
        }
    }
    failed(job, error.message);
    for (const Job &rest : std::as_const(m_queue))
        failed(rest, QStringLiteral("Not tried."));
    dropClient();
    m_queue.clear();
    m_waiting.clear();
    finish();
    return true;
}

void GitLabSync::dropClient()
{
    // Later, since this may be running in one of its own callbacks.
    if (m_client) {
        m_client->cancel();
        m_client.release()->deleteLater();
    }
}

void GitLabSync::stop(const QString &message)
{
    dropClient();
    m_waiting.clear();
    m_queue.clear();
    if (!m_making.isEmpty())
        m_failures.push_back({std::exchange(m_making, {}).simplified(),
                              QStringLiteral("Stopped while its issue was being made, so it may or may not have been. Refresh to see.")});
    if (m_isPush && !(m_sent.isEmpty() && m_created.isEmpty() && m_failures.isEmpty() && m_result.clashes.isEmpty())) {
        // What's been sent stays sent, so it's still reported.
        if (!message.isEmpty())
            m_failures.push_back({QStringLiteral("Stopped"), message});
        return finish();
    }
    if (message.isEmpty()) {
        hide();
        emit stateChanged();
    } else {
        say(message.toHtmlEscaped(), false);
    }
}

void GitLabSync::add(const GitLab::Result &r, const GitLab::Fetched &fetched)
{
    m_result.added += r.added;
    m_result.updated += r.updated;
    m_result.clashes += r.clashes;
    m_result.notFound += r.notFound;
    m_result.moved += r.moved;
    m_result.backToFront += r.backToFront;
    m_fetched.issues += fetched.issues;
}

void GitLabSync::finish()
{
    dropClient();
    QStringList parts;
    auto part = [&](const char *id, qsizetype n, const QString &says) {
        if (n > 0)
            parts << QStringLiteral("<a href=\"%1\">%2 %3</a>").arg(QLatin1String(id)).arg(n).arg(says);
    };
    part("sent", m_sent.size(), QStringLiteral("sent"));
    part("created", m_created.size(), QStringLiteral("created"));
    part("notSent", m_notSent.size(), QStringLiteral("not sent"));
    part("updated", m_result.updated.size(), QStringLiteral("updated"));
    part("added", m_result.added.size(), QStringLiteral("added"));
    part("clashes", m_result.clashes.size(), m_result.clashes.size() == 1 ? QStringLiteral("clash") : QStringLiteral("clashes"));
    part("notFound", m_result.notFound.size(), QStringLiteral("not found"));
    part("moved", m_result.moved.size(), QStringLiteral("moved to another project"));
    part("backToFront", m_result.backToFront.size(), QStringLiteral("due before starting"));
    QString text = QStringLiteral("GitLab: ")
        + (!parts.isEmpty() ? parts.join(QStringLiteral(", "))
           : m_isPush       ? QStringLiteral("there's nothing to send.")
                            : QStringLiteral("nothing has changed."));
    // Why, once for everything it's true of.
    QStringList reasons;
    for (const Failure &f : std::as_const(m_failures))
        if (!reasons.contains(f.why))
            reasons << f.why;
    for (const QString &why : std::as_const(reasons)) {
        QStringList keys;
        for (const Failure &f : std::as_const(m_failures))
            if (f.why == why && !keys.contains(f.key))
                keys << f.key.toHtmlEscaped();
        const auto more = keys.size() - 8;
        if (more > 0)
            keys = keys.mid(0, 8) << QStringLiteral("and %1 more").arg(more);
        text += QStringLiteral("<br>%1: %2").arg(keys.join(QStringLiteral(", ")), why.toHtmlEscaped());
    }
    say(text, false);
}

void GitLabSync::select(const QString &part)
{
    QSet<QUuid> ids;
    auto take = [&](const QList<QUuid> &list) { ids = QSet<QUuid>(list.begin(), list.end()); };
    if (part == QLatin1String("sent"))
        take(m_sent);
    else if (part == QLatin1String("created"))
        take(m_created);
    else if (part == QLatin1String("notSent"))
        take(m_notSent);
    else if (part == QLatin1String("updated"))
        take(m_result.updated);
    else if (part == QLatin1String("added"))
        take(m_result.added);
    else if (part == QLatin1String("notFound"))
        take(m_result.notFound);
    else if (part == QLatin1String("moved"))
        take(m_result.moved);
    else if (part == QLatin1String("backToFront"))
        take(m_result.backToFront);
    else
        for (const GitLab::Clash &c : std::as_const(m_result.clashes))
            ids.insert(c.item);
    showOnChart(ids, false);
}

void GitLabSync::showOnChart(const QSet<QUuid> &ids, bool behindList)
{
    // A selection is of one tab: the one in front if any are there, or the first that has some.
    auto on = [&](const ChartSheet &s) {
        QList<QUuid> found;
        for (const GanttItem &it : s.chart.items)
            if (ids.contains(it.id))
                found << it.id;
        return found;
    };
    QList<QUuid> found = on(m_doc->project().activeSheet());
    for (const ChartSheet &s : m_doc->project().sheets) {
        if (!found.isEmpty())
            break;
        found = on(s);
        if (!found.isEmpty()) {
            m_doc->setActiveSheet(s.id);
            break;
        }
    }
    if (found.isEmpty())
        return;
    m_doc->setSelection(Selection::ofItems(found));
    emit showSelection(behindList);
}

void GitLabSync::settleClashes()
{
    GitLabClashesDialog dialog(m_doc->project(), m_result.clashes, m_fetched, this);
    connect(&dialog, &GitLabClashesDialog::showItem, this, [this](const QUuid &item) { showOnChart({item}, true); });
    emit outlinesChanged(GitLab::outlines(m_doc->project(), m_result.clashes));
    const int answer = dialog.exec();
    emit outlinesChanged({});
    if (answer != QDialog::Accepted)
        return;
    const auto choices = dialog.choices();
    QVector<GitLab::Clash> left;
    m_doc->applyProject(QStringLiteral("Settle Clashes"), [&](ChartProject &p) {
        for (int i = 0; i < choices.size(); ++i) {
            if (choices[i])
                GitLab::resolve(p, m_result.clashes[i], *choices[i], m_fetched);
            else
                left << m_result.clashes[i];
        }
    });
    m_result.clashes = left;
    if (left.isEmpty())
        hide();
    else
        finish();
}
