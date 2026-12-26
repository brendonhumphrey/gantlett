#pragma once

#include "model/GitLab.h"
#include "net/GitLabClient.h"

#include <QDialog>
#include <QTimer>
#include <memory>

class QTreeWidget;
class QTreeWidgetItem;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;

// File ▸ Connect to GitLab…: a project's address and a token, then which of its issues, with
// how many that is before any are fetched. Accepted once they've been read; the chart isn't
// touched here.
class GitLabConnectDialog : public QDialog
{
    Q_OBJECT
public:
    explicit GitLabConnectDialog(const ChartProject &project, QWidget *parent = nullptr);
    ~GitLabConnectDialog() override;

    const Connection &connection() const { return m_connection; }
    const QString &title() const { return m_title; }
    const GitLab::Fetched &fetched() const { return m_fetched; }

private:
    void addressChanged();
    void find();
    void recount();
    void fetch();
    void showStatus(const QString &text, bool isError = false);
    void updateState();
    GitLabClient::Choice choice() const;

    const ChartProject m_project;
    std::optional<GitLabClient::Address> m_address;
    std::unique_ptr<GitLabClient> m_client;
    QString m_token;
    Connection m_connection;
    QString m_title;
    GitLab::Fetched m_fetched;
    std::optional<int> m_count;
    bool m_isBusy = false;
    QTimer m_recount;

    QLineEdit *m_addressField, *m_tokenField, *m_label, *m_milestone;
    QCheckBox *m_unencrypted;
    QPushButton *m_makeToken, *m_go;
    QGroupBox *m_what;
    QComboBox *m_issues, *m_groupBy;
    QLabel *m_status;
};

// Each value changed on both sides, with Keep Mine or Use GitLab's for each, or for all.
// Those left alone stay as they are, to be found again by the next refresh.
class GitLabClashesDialog : public QDialog
{
    Q_OBJECT
public:
    GitLabClashesDialog(const ChartProject &project, const QVector<GitLab::Clash> &clashes, const GitLab::Fetched &fetched,
                        QWidget *parent = nullptr);
    // One for each clash: true for GitLab's, false for the chart's, nothing if not chosen.
    QVector<std::optional<bool>> choices() const;

signals:
    // One was chosen or its name clicked: to be brought into view.
    void showItem(const QUuid &item);

private:
    QVector<QButtonGroup *> m_rows;
};

// File ▸ Review Changes for GitLab…: each changed issue and milestone with what would change,
// old and new, and a tick for each. Accepted by a button saying exactly what it will do.
class GitLabReviewDialog : public QDialog
{
    Q_OBJECT
public:
    GitLabReviewDialog(const ChartProject &project, const Connection &connection, const GitLab::Review &review, QWidget *parent = nullptr);
    // What's ticked.
    QVector<GitLab::Offer> chosen() const;
    QVector<GitLab::Draft> chosenDrafts() const;

signals:
    void ticksChanged(); // once for however many change together
    // A row was clicked: its task is to be brought into view.
    void showItem(const QUuid &item);

private:
    void updateState();

    const GitLab::Review m_review;
    QTimer m_ticked;
    QTreeWidget *m_list;
    QTreeWidgetItem *m_new = nullptr; // the head of the new issues, last in the list
    QPushButton *m_send;
};
