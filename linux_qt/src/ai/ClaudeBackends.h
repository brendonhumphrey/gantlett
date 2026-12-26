#pragma once

#include "Backend.h"

#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;

namespace AI {

// The Anthropic Messages API with the user's key (the Mac's AnthropicAPIBackend). Asks for
// the batch through tool use, with the operations schema as the tool's input schema, and
// falls back to reading it out of the reply text if the model answered in prose instead.
class AnthropicBackend : public Backend
{
    Q_OBJECT
public:
    AnthropicBackend(QString apiKey, QString modelID, QObject *parent = nullptr);
    QString displayName() const override { return QStringLiteral("Anthropic API"); }
    QString preflight() const override;
    void send(const TurnRequest &request) override;
    void cancel() override;

private:
    void handleReply();

    QString m_apiKey, m_modelID;
    QNetworkAccessManager *m_network;
    QPointer<QNetworkReply> m_reply;
};

// The local Claude Code CLI, reusing whatever the person is signed into (the Mac's
// ClaudeCLIBackend). It can't use tool use, so the schema goes in the prompt as the
// required reply format and the batch is read out of the reply text. Attached images are
// written to a private temporary directory the CLI is pointed at, and removed afterwards.
class ClaudeCliBackend : public Backend
{
    Q_OBJECT
public:
    static constexpr int kTimeoutSeconds = 300;
    static constexpr int kCodebaseTimeoutSeconds = 1800; // reading a large codebase takes a while

    ClaudeCliBackend(QString pathOverride, QString modelID, QObject *parent = nullptr);
    QString displayName() const override { return QStringLiteral("Claude Code CLI"); }
    QString preflight() const override;
    bool readsCodebases() const override { return true; }
    void send(const TurnRequest &request) override;
    void cancel() override;

    // What one stream-json event says the CLI is doing, when it's a tool call worth showing.
    static QString progressStep(const QByteArray &line, const QString &root);

    // The whole prompt, as the Mac builds it, for tests and for the curious.
    static QString buildPrompt(const TurnRequest &request, const QStringList &imagePaths);

private:
    void handleFinished();

    QString m_pathOverride, m_modelID;
    QPointer<QProcess> m_process;
    std::unique_ptr<QTemporaryDir> m_workDir;
    QTimer m_timeout;
    bool m_timedOut = false;
    int m_timeoutSeconds = kTimeoutSeconds;
    QString m_codebase;
    QByteArray m_pending; // stdout not yet split into lines
    QByteArray m_output;  // all of stdout
};

} // namespace AI
