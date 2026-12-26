#include "GitLabDialogs.h"

#include "net/Keyring.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QHeaderView>
#include <QScrollArea>
#include <QTreeWidget>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace {

// Text from a server is shown as text, whatever is in it.
QLabel *plainLabel(const QString &text = {})
{
    auto *l = new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setText(text);
    l->setWordWrap(true);
    return l;
}

} // namespace

GitLabConnectDialog::GitLabConnectDialog(const ChartProject &project, QWidget *parent) : QDialog(parent), m_project(project)
{
    setWindowTitle(QStringLiteral("Connect to GitLab"));
    setMinimumWidth(520);
    auto *l = new QVBoxLayout(this);

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_addressField = new QLineEdit;
    m_addressField->setObjectName(QStringLiteral("address"));
    m_addressField->setPlaceholderText(QStringLiteral("https://gitlab.example.com/group/project"));
    form->addRow(QStringLiteral("Project address"), m_addressField);
    m_unencrypted = new QCheckBox(QStringLiteral("Connect without encryption. The token can be read on the way."));
    m_unencrypted->setObjectName(QStringLiteral("unencrypted"));
    form->addRow(QString(), m_unencrypted);
    m_tokenField = new QLineEdit;
    m_tokenField->setObjectName(QStringLiteral("token"));
    m_tokenField->setEchoMode(QLineEdit::Password);
    m_makeToken = new QPushButton(QStringLiteral("Create Token…"));
    m_makeToken->setAutoDefault(false);
    m_makeToken->setToolTip(QStringLiteral("Open GitLab's page for making a token that can only read"));
    auto *tokenRow = new QHBoxLayout;
    tokenRow->addWidget(m_tokenField, 1);
    tokenRow->addWidget(m_makeToken);
    form->addRow(QStringLiteral("Access token"), tokenRow);
    l->addLayout(form);

    m_what = new QGroupBox;
    auto *what = new QFormLayout(m_what);
    what->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_issues = new QComboBox;
    m_issues->setObjectName(QStringLiteral("issues"));
    m_issues->addItem(QStringLiteral("Open and recently closed"));
    m_issues->addItem(QStringLiteral("All"));
    m_issues->setToolTip(QStringLiteral("Recently closed is within %1 days").arg(GitLabClient::kRecentDays));
    what->addRow(QStringLiteral("Issues"), m_issues);
    m_label = new QLineEdit;
    m_label->setObjectName(QStringLiteral("label"));
    m_label->setPlaceholderText(QStringLiteral("Any"));
    what->addRow(QStringLiteral("With label"), m_label);
    m_milestone = new QLineEdit;
    m_milestone->setObjectName(QStringLiteral("milestone"));
    m_milestone->setPlaceholderText(QStringLiteral("Any"));
    what->addRow(QStringLiteral("In milestone"), m_milestone);
    m_groupBy = new QComboBox;
    m_groupBy->setObjectName(QStringLiteral("groupBy"));
    m_groupBy->addItem(QStringLiteral("Milestone"));
    m_groupBy->addItem(QStringLiteral("Nothing"));
    what->addRow(QStringLiteral("Group by"), m_groupBy);
    l->addWidget(m_what);

    m_status = plainLabel();
    m_status->setObjectName(QStringLiteral("status"));
    l->addWidget(m_status);
    l->addStretch(1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    m_go = buttons->addButton(QString(), QDialogButtonBox::ActionRole);
    m_go->setObjectName(QStringLiteral("go"));
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    l->addWidget(buttons);

    m_recount.setSingleShot(true);
    m_recount.setInterval(500);
    connect(&m_recount, &QTimer::timeout, this, &GitLabConnectDialog::recount);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_go, &QPushButton::clicked, this, [this] { m_connection.project.isEmpty() ? find() : fetch(); });
    connect(m_addressField, &QLineEdit::textChanged, this, &GitLabConnectDialog::addressChanged);
    // Read from the keyring only once the address is finished: it can ask to be unlocked.
    connect(m_addressField, &QLineEdit::editingFinished, this, [this] {
        m_token = m_address ? Keyring::token(GitLabClient::serverText(m_address->server)) : QString();
        m_tokenField->setPlaceholderText(m_token.isEmpty() ? QString() : QStringLiteral("Saved in the keyring"));
        updateState();
    });
    connect(m_tokenField, &QLineEdit::textChanged, this, &GitLabConnectDialog::addressChanged);
    connect(m_unencrypted, &QCheckBox::toggled, this, &GitLabConnectDialog::updateState);
    connect(m_makeToken, &QPushButton::clicked, this, [this] {
        QUrl page = m_address->server;
        page.setPath(QStringLiteral("/-/user_settings/personal_access_tokens"));
        page.setQuery(QUrlQuery{{QStringLiteral("name"), QStringLiteral("Gantlett")}, {QStringLiteral("scopes"), QStringLiteral("read_api")}});
        QDesktopServices::openUrl(page);
    });
    auto changed = [this] {
        m_count.reset();
        m_client->cancel();
        m_recount.start();
        showStatus(QStringLiteral("Counting…"));
        updateState();
    };
    connect(m_issues, &QComboBox::activated, this, changed);
    connect(m_label, &QLineEdit::textEdited, this, changed);
    connect(m_milestone, &QLineEdit::textEdited, this, changed);
    addressChanged();
    if (!Keyring::isAvailable())
        showStatus(QStringLiteral("This build has no keyring support, so it has nowhere safe to keep a token. Install QtKeychain "
                                  "(qtkeychain-qt6-devel) and rebuild."),
                   true);
}

GitLabConnectDialog::~GitLabConnectDialog() = default;

GitLabClient::Choice GitLabConnectDialog::choice() const
{
    return {m_issues->currentIndex() == 1, m_label->text().trimmed(), m_milestone->text().trimmed()};
}

void GitLabConnectDialog::showStatus(const QString &text, bool isError)
{
    m_status->setText(text);
    QPalette p = palette();
    if (isError)
        p.setColor(QPalette::WindowText, QColor(0xc0, 0x39, 0x2b));
    m_status->setPalette(p);
}

void GitLabConnectDialog::updateState()
{
    const bool isFound = !m_connection.project.isEmpty();
    const bool isUnencrypted = m_address && m_address->isUnencrypted();
    m_unencrypted->setVisible(isUnencrypted);
    m_makeToken->setEnabled(m_address.has_value());
    m_what->setVisible(isFound);
    m_addressField->setEnabled(!m_isBusy);
    m_tokenField->setEnabled(!m_isBusy);
    m_what->setEnabled(!m_isBusy);
    m_go->setText(isFound ? QStringLiteral("Connect") : QStringLiteral("Find Project"));
    const bool hasToken = !m_tokenField->text().trimmed().isEmpty() || !m_token.isEmpty();
    m_go->setEnabled(!m_isBusy && Keyring::isAvailable() && m_address && hasToken && (!isUnencrypted || m_unencrypted->isChecked())
                     && (!isFound || (m_count && *m_count > 0 && *m_count <= GitLabClient::kMostIssues)));
    m_go->setDefault(true);
}

void GitLabConnectDialog::addressChanged()
{
    // A project found with one address or token says nothing about another.
    m_client.reset();
    m_recount.stop();
    m_connection = Connection();
    m_count.reset();
    const auto before = m_address;
    m_address = GitLabClient::parseAddress(m_addressField->text());
    if (!m_address || !before || before->server != m_address->server) {
        m_token.clear();
        m_tokenField->setPlaceholderText(QString());
        m_unencrypted->setChecked(false);
    }
    showStatus(QString());
    updateState();
}

void GitLabConnectDialog::find()
{
    if (!m_address)
        return;
    const QString server = GitLabClient::serverText(m_address->server);
    const QString typed = m_tokenField->text().trimmed();
    m_client = std::make_unique<GitLabClient>(m_address->server, typed.isEmpty() ? m_token : typed);
    connect(m_client.get(), &GitLabClient::waiting, this,
            [this](int s) { showStatus(QStringLiteral("GitLab asked us to slow down. Waiting %1 seconds…").arg(s)); });
    connect(m_client.get(), &GitLabClient::progress, this, [this](int n) { showStatus(QStringLiteral("Fetched %1 issues…").arg(n)); });
    m_isBusy = true;
    showStatus(QStringLiteral("Looking for the project…"));
    updateState();
    m_client->project(m_address->path, [=, this](const std::optional<GitLabClient::Project> &found, const std::optional<GitLabClient::Error> &error) {
        m_isBusy = false;
        if (!found) {
            showStatus(error->message, true);
            return updateState();
        }
        Connection c;
        c.id = QUuid::createUuid();
        c.kind = GitLab::kKind;
        c.server = server;
        c.project = found->id;
        c.projectPath = found->path;
        c.name = QStringLiteral("%1 on %2").arg(found->name, m_address->server.host());
        if (const Connection *old = GitLab::existing(m_project, c); old && GitLab::isInUse(m_project, old->id)) {
            showStatus(QStringLiteral("This document is already connected to %1. Refresh it from the File menu instead.").arg(c.name), true);
            return updateState();
        }
        m_connection = c;
        m_title = found->name;
        m_what->setTitle(QString(c.name).replace(QLatin1Char('&'), QStringLiteral("&&")));
        recount();
    });
}

void GitLabConnectDialog::recount()
{
    m_count.reset();
    showStatus(QStringLiteral("Counting…"));
    updateState();
    m_client->count(m_connection.project, choice(), [this](const std::optional<int> &n, const std::optional<GitLabClient::Error> &error) {
        m_count = n;
        if (!n)
            showStatus(error->message, true);
        else if (*n > GitLabClient::kMostIssues)
            showStatus(QStringLiteral("That's more than %1 issues. Choose a label or milestone to bring in fewer.")
                           .arg(QLocale().toString(GitLabClient::kMostIssues)),
                       true);
        else if (*n == 0)
            showStatus(QStringLiteral("No issues match."));
        else
            showStatus(*n == 1 ? QStringLiteral("1 issue will become a task on a new tab.")
                               : QStringLiteral("%1 issues will become tasks on a new tab.").arg(QLocale().toString(*n)));
        updateState();
    });
}

void GitLabConnectDialog::fetch()
{
    m_connection.options = choice().toOptions();
    if (m_groupBy->currentIndex() == 1)
        m_connection.options[QStringLiteral("groupBy")] = QStringLiteral("nothing");
    m_isBusy = true;
    updateState();
    m_client->issues(m_connection.project, choice(), {}, QDate::currentDate(),
                     [this](const std::optional<GitLab::Fetched> &fetched, const std::optional<GitLabClient::Error> &error) {
                         m_isBusy = false;
                         updateState();
                         if (!fetched)
                             return showStatus(error->message, true);
                         // Kept only now that it's known to work.
                         if (const QString typed = m_tokenField->text().trimmed(); !typed.isEmpty())
                             if (const QString failed = Keyring::setToken(m_connection.server, typed); !failed.isEmpty())
                                 return showStatus(QStringLiteral("The token couldn't be saved in the keyring: %1").arg(failed), true);
                         m_fetched = *fetched;
                         accept();
                     });
}

GitLabClashesDialog::GitLabClashesDialog(const ChartProject &project, const QVector<GitLab::Clash> &clashes,
                                         const GitLab::Fetched &fetched, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Settle Clashes"));
    auto *l = new QVBoxLayout(this);
    l->addWidget(plainLabel(QStringLiteral("These changed both here and in GitLab. Until you choose, the chart keeps yours.")));

    auto *rows = new QWidget;
    auto *grid = new QGridLayout(rows);
    grid->setColumnStretch(0, 1);
    grid->setHorizontalSpacing(16);
    const QStringList headings{QStringLiteral("Task"), QString(), QStringLiteral("Keep Mine"), QStringLiteral("Use GitLab's")};
    for (int i = 0; i < headings.size(); ++i) {
        auto *h = plainLabel(headings[i]);
        h->setForegroundRole(QPalette::PlaceholderText);
        grid->addWidget(h, 0, i);
    }
    auto shortened = [this](const QString &text) {
        return fontMetrics().elidedText(text.simplified(), Qt::ElideRight, 220).replace(QLatin1Char('&'), QStringLiteral("&&"));
    };
    for (const GitLab::Clash &c : clashes) {
        const int row = int(m_rows.size()) + 1;
        const int sheet = project.indexOf(c.sheet);
        const GanttItem *it = sheet < 0 ? nullptr : project.sheets[sheet].chart.find(c.item);
        auto *name = new QPushButton(shortened(it ? it->name : QString()));
        name->setFlat(true);
        name->setAutoDefault(false);
        name->setStyleSheet(QStringLiteral("text-align: left"));
        name->setMinimumWidth(160);
        name->setToolTip(QStringLiteral("Show it on the chart"));
        const auto show = [this, item = c.item] { emit showItem(item); };
        connect(name, &QPushButton::clicked, this, show);
        grid->addWidget(name, row, 0);
        grid->addWidget(plainLabel(GitLab::fieldName(c.field)), row, 1);
        auto *group = new QButtonGroup(this);
        for (int side = 0; side < 2; ++side) {
            const QString text = GitLab::valueText(project, c.sheet, c.field, side ? c.gitlab : c.chart, fetched);
            auto *b = new QRadioButton(shortened(text));
            b->setToolTip(text.toHtmlEscaped());
            group->addButton(b, side);
            connect(b, &QRadioButton::clicked, this, show);
            grid->addWidget(b, row, 2 + side);
        }
        m_rows << group;
    }
    grid->setRowStretch(int(m_rows.size()) + 1, 1);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(rows);
    l->addWidget(scroll, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *mine = buttons->addButton(QStringLiteral("Keep All Mine"), QDialogButtonBox::ActionRole);
    auto *theirs = buttons->addButton(QStringLiteral("Use All GitLab's"), QDialogButtonBox::ActionRole);
    auto all = [this](int side) {
        for (QButtonGroup *g : std::as_const(m_rows))
            g->button(side)->setChecked(true);
    };
    connect(mine, &QPushButton::clicked, this, [all] { all(0); });
    connect(theirs, &QPushButton::clicked, this, [all] { all(1); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    l->addWidget(buttons);
    resize(680, std::min(520, 170 + 30 * int(clashes.size())));
}

QVector<std::optional<bool>> GitLabClashesDialog::choices() const
{
    QVector<std::optional<bool>> out;
    for (const QButtonGroup *g : m_rows)
        out << (g->checkedId() < 0 ? std::nullopt : std::optional(g->checkedId() == 1));
    return out;
}

static constexpr int kItemRole = Qt::UserRole + 1;

GitLabReviewDialog::GitLabReviewDialog(const ChartProject &project, const Connection &connection, const GitLab::Review &review, QWidget *parent)
    : QDialog(parent), m_review(review)
{
    setWindowTitle(QStringLiteral("Review Changes for GitLab"));
    auto *l = new QVBoxLayout(this);
    l->addWidget(plainLabel(QStringLiteral("What you've changed since %1 was last refreshed. GitLab may email the people involved.").arg(connection.name)));
    for (const QString &note : review.notes) {
        auto *n = plainLabel(note);
        n->setForegroundRole(QPalette::PlaceholderText);
        l->addWidget(n);
    }
    m_list = new QTreeWidget;
    m_list->setHeaderLabels({QStringLiteral("Change"), QStringLiteral("In GitLab"), QStringLiteral("On the Chart")});
    m_list->setSelectionMode(QAbstractItemView::NoSelection);
    m_list->setUniformRowHeights(true);
    QTreeWidgetItem *parentRow = nullptr;
    for (int i = 0; i < review.offers.size(); ++i) {
        const GitLab::Offer &o = review.offers[i];
        if (i == 0 || !review.offers[i - 1].ref.matches(o.ref)) {
            const int sheet = project.indexOf(o.sheet);
            const GanttItem *it = sheet < 0 ? nullptr : project.sheets[sheet].chart.find(o.item);
            const QString name = it ? it->name.simplified() : QString();
            parentRow = new QTreeWidgetItem(m_list, {o.ref.key.isEmpty() ? name : o.ref.key + QStringLiteral("  ") + name});
            parentRow->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
            parentRow->setFirstColumnSpanned(true);
            parentRow->setExpanded(true);
            parentRow->setData(0, kItemRole, o.item);
        }
        const bool isState = o.field == QLatin1String("state");
        const QString what = !isState ? GitLab::fieldName(o.field)
                                      : (o.value.toString() == QLatin1String("closed") ? QStringLiteral("Close %1") : QStringLiteral("Reopen %1")).arg(o.ref.key);
        auto *row = new QTreeWidgetItem(parentRow, {what, GitLab::valueText(project, o.sheet, o.field, o.agreed).simplified(),
                                                    GitLab::valueText(project, o.sheet, o.field, o.value).simplified()});
        row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        row->setCheckState(0, o.isTicked ? Qt::Checked : Qt::Unchecked);
        row->setData(0, Qt::UserRole, i);
        row->setData(0, kItemRole, o.item);
        for (int column : {1, 2})
            row->setToolTip(column, row->text(column).toHtmlEscaped());
    }
    if (!review.drafts.isEmpty()) {
        m_new = new QTreeWidgetItem(m_list, {QStringLiteral("New issues, from tasks that have none")});
        m_new->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        m_new->setFirstColumnSpanned(true);
        m_new->setExpanded(true);
        for (const GitLab::Draft &d : review.drafts) {
            auto *row = new QTreeWidgetItem(m_new, {d.name.simplified(), QStringLiteral("None"), GitLab::draftText(project, d).simplified()});
            row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            row->setCheckState(0, Qt::Unchecked);
            row->setData(0, kItemRole, d.item);
            for (int column : {0, 2})
                row->setToolTip(column, row->text(column).toHtmlEscaped());
        }
    }
    m_list->header()->setStretchLastSection(true);
    m_list->setColumnWidth(0, 200);
    m_list->setColumnWidth(1, 210);
    l->addWidget(m_list, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *all = buttons->addButton(QStringLiteral("Tick All"), QDialogButtonBox::ActionRole);
    auto *none = buttons->addButton(QStringLiteral("Untick All"), QDialogButtonBox::ActionRole);
    m_send = buttons->addButton(QString(), QDialogButtonBox::AcceptRole);
    m_send->setObjectName(QStringLiteral("send"));
    // Other people hear about it, so a stray Return doesn't send.
    m_send->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    auto tick = [this](Qt::CheckState state) {
        for (int i = 0; i < m_list->topLevelItemCount(); ++i)
            m_list->topLevelItem(i)->setCheckState(0, state);
    };
    connect(all, &QPushButton::clicked, this, [tick] { tick(Qt::Checked); });
    connect(none, &QPushButton::clicked, this, [tick] { tick(Qt::Unchecked); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_list, &QTreeWidget::itemChanged, this, &GitLabReviewDialog::updateState);
    connect(m_list, &QTreeWidget::itemClicked, this, [this](const QTreeWidgetItem *row) {
        if (const QUuid item = row->data(0, kItemRole).toUuid(); !item.isNull())
            emit showItem(item);
    });
    m_ticked.setSingleShot(true);
    connect(&m_ticked, &QTimer::timeout, this, &GitLabReviewDialog::ticksChanged);
    l->addWidget(buttons);
    resize(680, std::min(560, 220 + 26 * int(review.offers.size() + review.drafts.size() + m_list->topLevelItemCount())));
    updateState();
}

QVector<GitLab::Draft> GitLabReviewDialog::chosenDrafts() const
{
    QVector<GitLab::Draft> out;
    for (int i = 0; m_new && i < m_new->childCount(); ++i)
        if (m_new->child(i)->checkState(0) == Qt::Checked)
            out << m_review.drafts[i];
    return out;
}

QVector<GitLab::Offer> GitLabReviewDialog::chosen() const
{
    QVector<GitLab::Offer> out;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i)
        for (int j = 0; m_list->topLevelItem(i) != m_new && j < m_list->topLevelItem(i)->childCount(); ++j)
            if (const QTreeWidgetItem *row = m_list->topLevelItem(i)->child(j); row->checkState(0) == Qt::Checked)
                out << m_review.offers[row->data(0, Qt::UserRole).toInt()];
    return out;
}

void GitLabReviewDialog::updateState()
{
    m_ticked.start(0);
    int issues = 0;
    QStringList milestones; // a milestone's name and its due date are two rows, but one thing
    const QVector<GitLab::Offer> list = chosen();
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].ref.kind == QLatin1String("milestone")) {
            if (!milestones.contains(list[i].ref.id))
                milestones << list[i].ref.id;
        } else if (i == 0 || !list[i - 1].ref.matches(list[i].ref)) {
            ++issues;
        }
    }
    QStringList parts;
    if (issues > 0)
        parts << (issues == 1 ? QStringLiteral("1 Issue") : QStringLiteral("%1 Issues").arg(issues));
    if (!milestones.isEmpty())
        parts << (milestones.size() == 1 ? QStringLiteral("1 Milestone") : QStringLiteral("%1 Milestones").arg(milestones.size()));
    const int made = int(chosenDrafts().size());
    QString title = parts.isEmpty() ? QString() : QStringLiteral("Update ") + parts.join(QStringLiteral(" and "));
    if (made > 0)
        title = title.isEmpty() ? (made == 1 ? QStringLiteral("Create 1 Issue") : QStringLiteral("Create %1 Issues").arg(made))
                                : title + QStringLiteral(" and Create %1").arg(made);
    m_send->setEnabled(!title.isEmpty());
    m_send->setText(title.isEmpty() ? QStringLiteral("Update") : title);
}
