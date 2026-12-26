#include "PreferencesDialog.h"

#include "ai/Settings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

using AI::Settings::BackendKind;

PreferencesDialog::PreferencesDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Preferences"));
    setMinimumWidth(480);

    auto *assistant = new QGroupBox(QStringLiteral("Assistant"));
    auto *form = new QFormLayout(assistant);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_backend = new QComboBox;
    m_backend->addItem(AI::Settings::displayName(BackendKind::ClaudeCli), int(BackendKind::ClaudeCli));
    m_backend->addItem(AI::Settings::displayName(BackendKind::ApiKey), int(BackendKind::ApiKey));
    m_backend->setCurrentIndex(m_backend->findData(int(AI::Settings::backendKind())));
    form->addRow(QStringLiteral("Answered by"), m_backend);
    connect(m_backend, &QComboBox::activated, this, [this] {
        AI::Settings::setBackendKind(BackendKind(m_backend->currentData().toInt()));
        updateState();
    });

    m_model = new QLineEdit(AI::Settings::modelID());
    m_model->setPlaceholderText(AI::Settings::kDefaultModelID);
    form->addRow(QStringLiteral("Model"), m_model);
    connect(m_model, &QLineEdit::editingFinished, this, [this] { AI::Settings::setModelID(m_model->text()); });

    // API key.
    m_apiKey = new QLineEdit;
    m_apiKey->setEchoMode(QLineEdit::Password);
    m_apiKey->setPlaceholderText(QStringLiteral("sk-ant-…"));
    auto *save = new QPushButton(QStringLiteral("Save"));
    auto *clear = new QPushButton(QStringLiteral("Remove"));
    connect(save, &QPushButton::clicked, this, &PreferencesDialog::saveKey);
    connect(clear, &QPushButton::clicked, this, [this] {
        m_apiKey->clear();
        saveKey();
    });
    auto *keyRow = new QHBoxLayout;
    keyRow->addWidget(m_apiKey, 1);
    keyRow->addWidget(save);
    keyRow->addWidget(clear);
    form->addRow(QStringLiteral("API key"), keyRow);
    m_keyStatus = new QLabel;
    m_keyStatus->setWordWrap(true);
    m_keyStatus->setForegroundRole(QPalette::PlaceholderText);
    form->addRow(QString(), m_keyStatus);

    // CLI.
    m_cliPath = new QLineEdit(AI::Settings::cliPathOverride());
    m_cliPath->setPlaceholderText(QStringLiteral("Found automatically"));
    auto *browse = new QPushButton(QStringLiteral("Choose…"));
    connect(browse, &QPushButton::clicked, this, &PreferencesDialog::chooseCli);
    connect(m_cliPath, &QLineEdit::editingFinished, this, [this] {
        AI::Settings::setCliPathOverride(m_cliPath->text());
        updateState();
    });
    auto *cliRow = new QHBoxLayout;
    cliRow->addWidget(m_cliPath, 1);
    cliRow->addWidget(browse);
    form->addRow(QStringLiteral("CLI path"), cliRow);
    m_cliStatus = new QLabel;
    m_cliStatus->setWordWrap(true);
    m_cliStatus->setForegroundRole(QPalette::PlaceholderText);
    form->addRow(QString(), m_cliStatus);

    // Privacy.
    auto *consent = new QCheckBox(QStringLiteral("Allow sending charts to Anthropic"));
    consent->setChecked(AI::Settings::consentGiven());
    connect(consent, &QCheckBox::toggled, this, [](bool on) { AI::Settings::setConsentGiven(on); });
    form->addRow(QStringLiteral("Privacy"), consent);
    auto *consentNote = new QLabel(QStringLiteral("To answer, the assistant sends Anthropic what you type, any picture you attach, and the "
                                                  "chart's contents. Turned off, it asks again before the next message."));
    consentNote->setWordWrap(true);
    consentNote->setForegroundRole(QPalette::PlaceholderText);
    form->addRow(QString(), consentNote);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    auto *l = new QVBoxLayout(this);
    l->addWidget(assistant);
    l->addWidget(buttons);
    updateState();
}

void PreferencesDialog::updateState()
{
    const bool api = BackendKind(m_backend->currentData().toInt()) == BackendKind::ApiKey;
    m_apiKey->setEnabled(api && AI::Settings::keyringAvailable());
    if (!AI::Settings::keyringAvailable())
        m_keyStatus->setText(QStringLiteral("This build has no keyring support, so it can't store an API key. Install "
                                            "QtKeychain (qtkeychain-qt6-devel) and rebuild."));
    else if (api)
        m_keyStatus->setText(AI::Settings::apiKey().isEmpty() ? QStringLiteral("No key saved.")
                                                              : QStringLiteral("A key is saved in the desktop keyring."));
    else
        m_keyStatus->setText(QStringLiteral("Only used with the Anthropic API Key backend."));

    const QString found = AI::Settings::locateCli();
    m_cliStatus->setText(found.isEmpty() ? QStringLiteral("The Claude Code CLI wasn't found. Install it, or choose it here.")
                                         : QStringLiteral("Using %1").arg(found));
}

void PreferencesDialog::saveKey()
{
    const QString error = AI::Settings::setApiKey(m_apiKey->text());
    m_apiKey->clear();
    updateState();
    if (!error.isEmpty())
        m_keyStatus->setText(error);
}

void PreferencesDialog::chooseCli()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Choose the Claude Code CLI"));
    if (path.isEmpty())
        return;
    // Tested before it's saved, so a wrong choice is caught here rather than mid-conversation.
    if (!AI::Settings::selfTestCli(path)) {
        m_cliStatus->setText(QStringLiteral("“%1” didn't run as the Claude Code CLI (claude --version failed).").arg(path));
        return;
    }
    m_cliPath->setText(path);
    AI::Settings::setCliPathOverride(path);
    updateState();
}
