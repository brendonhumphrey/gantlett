#include "ClaudeBackends.h"

#include "JsonExtractor.h"
#include "PromptBuilder.h"
#include "Settings.h"
#include "model/Platform.h"
#include "net/Keyring.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>

namespace AI {

// ---------------------------------------------------------------------------------------
// Anthropic API

AnthropicBackend::AnthropicBackend(QString apiKey, QString modelID, QObject *parent)
    : Backend(parent), m_apiKey(std::move(apiKey)), m_modelID(std::move(modelID)), m_network(new QNetworkAccessManager(this))
{
}

QString AnthropicBackend::preflight() const
{
    if (!Settings::keyringAvailable())
        return QStringLiteral("There's nowhere safe to keep an API key. %1 Or choose the Claude Code CLI in %2.")
            .arg(Keyring::unavailable(), Platform::settingsName());
    return m_apiKey.isEmpty() ? QStringLiteral("No Anthropic API key is set. Add one in %1.").arg(Platform::settingsName()) : QString();
}

void AnthropicBackend::send(const TurnRequest &request)
{
    QJsonArray messages;
    for (const Message &m : request.history)
        messages.append(QJsonObject{{QStringLiteral("role"), m.role == Message::Role::User ? QStringLiteral("user") : QStringLiteral("assistant")},
                                    {QStringLiteral("content"), m.text}});
    QJsonArray content;
    for (const ImageAttachment &img : request.images)
        content.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("image")},
                                   {QStringLiteral("source"), QJsonObject{{QStringLiteral("type"), QStringLiteral("base64")},
                                                                          {QStringLiteral("media_type"), img.mediaType},
                                                                          {QStringLiteral("data"), QString::fromLatin1(img.base64)}}}});
    content.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("text")},
                               {QStringLiteral("text"), request.userText + QStringLiteral("\n\n") + request.chartStateJSON}});
    messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("user")}, {QStringLiteral("content"), content}});

    const QJsonObject body{
        {QStringLiteral("model"), m_modelID},
        {QStringLiteral("max_tokens"), 4096},
        {QStringLiteral("system"), request.systemPrompt},
        {QStringLiteral("messages"), messages},
        {QStringLiteral("tools"),
         QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("apply_chart_operations")},
                                {QStringLiteral("description"),
                                 QStringLiteral("Apply a batch of edits to the Gantt chart. Reply with an empty operations list if no "
                                                "chart change is needed.")},
                                {QStringLiteral("input_schema"), PromptBuilder::operationsSchemaObject()}}}},
        {QStringLiteral("tool_choice"), QJsonObject{{QStringLiteral("type"), QStringLiteral("auto")}}},
    };

    QNetworkRequest req(QUrl(QStringLiteral("https://api.anthropic.com/v1/messages")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("x-api-key", m_apiKey.toUtf8());
    req.setRawHeader("anthropic-version", "2023-06-01");
    req.setTransferTimeout(180000);
    m_reply = m_network->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(m_reply, &QNetworkReply::finished, this, &AnthropicBackend::handleReply);
}

void AnthropicBackend::cancel()
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
    }
}

void AnthropicBackend::handleReply()
{
    QNetworkReply *reply = m_reply;
    if (!reply)
        return;
    reply->deleteLater();
    const QByteArray data = reply->readAll();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject json = QJsonDocument::fromJson(data).object();
    if (reply->error() != QNetworkReply::NoError && status == 0) {
        emit failed(QStringLiteral("Network error: %1").arg(reply->errorString()));
        return;
    }
    if (status < 200 || status > 299) {
        const QString message = json.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
        emit failed(message.isEmpty() ? QStringLiteral("Request failed (HTTP %1)").arg(status) : message);
        return;
    }
    if (!json.value(QStringLiteral("content")).isArray()) {
        emit failed(QStringLiteral("Unexpected response format from the Anthropic API"));
        return;
    }
    TurnResponse response;
    for (const QJsonValue &v : json.value(QStringLiteral("content")).toArray()) {
        const QJsonObject block = v.toObject();
        const QString type = block.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("text")) {
            const QString text = block.value(QStringLiteral("text")).toString();
            response.assistantText += response.assistantText.isEmpty() ? text : QStringLiteral("\n") + text;
        } else if (type == QLatin1String("tool_use") && block.value(QStringLiteral("name")).toString() == QLatin1String("apply_chart_operations")) {
            response.batch = OperationBatch::fromJson(block.value(QStringLiteral("input")).toObject());
        }
    }
    if (!response.batch && !response.assistantText.isEmpty())
        response.batch = JsonExtractor::firstBatch(response.assistantText);
    emit finished(response);
}

// ---------------------------------------------------------------------------------------
// Claude Code CLI

ClaudeCliBackend::ClaudeCliBackend(QString pathOverride, QString modelID, QObject *parent)
    : Backend(parent), m_pathOverride(std::move(pathOverride)), m_modelID(std::move(modelID))
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(kTimeoutSeconds * 1000);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        m_timedOut = true;
        if (m_process)
            m_process->kill();
    });
}

QString ClaudeCliBackend::preflight() const
{
    return Settings::locateCli(m_pathOverride).isEmpty()
             ? QStringLiteral("Couldn't find the Claude Code CLI. Install it, or set its path in %1.").arg(Platform::settingsName())
             : QString();
}

QString ClaudeCliBackend::buildPrompt(const TurnRequest &request, const QStringList &imagePaths)
{
    QStringList parts;
    if (!request.history.isEmpty()) {
        QStringList lines;
        for (const Message &m : request.history)
            lines << (m.role == Message::Role::User ? QStringLiteral("User: ") : QStringLiteral("Assistant: ")) + m.text;
        parts << QStringLiteral("Conversation so far:\n") + lines.join(QStringLiteral("\n\n"));
    }
    if (!imagePaths.isEmpty())
        parts << QStringLiteral("Attached image file(s) (read these from disk): ") + imagePaths.join(QStringLiteral(", "));
    parts << QStringLiteral("Current chart state:\n") + request.chartStateJSON;
    parts << QStringLiteral("User: ") + request.userText;
    return parts.join(QStringLiteral("\n\n---\n\n"));
}

void ClaudeCliBackend::send(const TurnRequest &request)
{
    const QString executable = Settings::locateCli(m_pathOverride);
    if (executable.isEmpty()) {
        emit failed(QStringLiteral("Couldn't find the Claude Code CLI. Install it, or set its path in %1.").arg(Platform::settingsName()));
        return;
    }
    m_workDir = std::make_unique<QTemporaryDir>();
    if (!m_workDir->isValid()) {
        emit failed(QStringLiteral("Couldn't create a working directory for the Claude Code CLI."));
        return;
    }
    QFile::setPermissions(m_workDir->path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QStringList imagePaths;
    for (int i = 0; i < request.images.size(); ++i) {
        const ImageAttachment &img = request.images[i];
        const QString path = m_workDir->filePath(QStringLiteral("attachment-%1.%2").arg(i).arg(img.mediaType == QLatin1String("image/png") ? "png" : "jpg"));
        QFile f(path);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(QByteArray::fromBase64(img.base64));
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            imagePaths << path;
        }
    }
    m_codebase.clear();
    if (!request.codebasePath.isEmpty()) {
        if (!QFileInfo(request.codebasePath).isDir()) {
            m_workDir.reset();
            emit failed(QStringLiteral("The attached codebase folder %1 can't be found. Attach it again, or remove it.")
                            .arg(request.codebasePath));
            return;
        }
        m_codebase = QFileInfo(request.codebasePath).absoluteFilePath();
    }
    m_timeoutSeconds = m_codebase.isEmpty() ? kTimeoutSeconds : kCodebaseTimeoutSeconds;
    m_timeout.setInterval(m_timeoutSeconds * 1000);
    m_pending.clear();
    m_output.clear();
    m_process = new QProcess(this);
    m_process->setWorkingDirectory(m_codebase.isEmpty() ? m_workDir->path() : m_codebase);
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        const QByteArray chunk = m_process->readAllStandardOutput();
        m_output += chunk;
        m_pending += chunk;
        for (qsizetype nl; (nl = m_pending.indexOf('\n')) >= 0; m_pending.remove(0, nl + 1))
            if (const QString step = progressStep(m_pending.left(nl), m_codebase); !step.isEmpty())
                emit progress(step);
    });
    connect(m_process, &QProcess::finished, this, &ClaudeCliBackend::handleFinished);
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            m_timeout.stop();
            emit failed(QStringLiteral("The Claude Code CLI couldn't be started."));
        }
    });
    m_timedOut = false;
    m_timeout.start();
    // Claude Code is a coding agent by default: its own system prompt says it has file, shell,
    // and web tools, so asked to "plan a port of X" it went looking for X's source. Here it is
    // the chart assistant only (the Mac's cliOptions): the assistant's instructions replace that
    // system prompt, and every tool is off but what the turn needs, Read for an attached image
    // and Read, Glob, and Grep over an attached codebase, which becomes the working directory.
    // Nothing can write or run. Only the person's own settings load, not the codebase's, so a
    // repository's hooks don't come along. Nothing goes into the person's session history, and
    // no MCP servers or slash commands load.
    QString systemPrompt = PromptBuilder::systemPrompt();
    QString tools = imagePaths.isEmpty() ? QString() : QStringLiteral("Read");
    QStringList args{QStringLiteral("-p")};
    if (!m_codebase.isEmpty()) {
        systemPrompt += QStringLiteral("\n\n") + PromptBuilder::codebaseInstructions(m_codebase);
        tools = QStringLiteral("Read,Glob,Grep");
        if (!imagePaths.isEmpty())
            args << QStringLiteral("--add-dir") << m_workDir->path();
    }
    systemPrompt += QStringLiteral("\n\n") + PromptBuilder::cliResponseFormatInstructions();
    // The prompts go by file and stdin rather than as arguments: with the chart in them they
    // outgrow Windows' 32K command line, and no chart or chat text should be parsed as one.
    const QString systemPromptPath = m_workDir->filePath(QStringLiteral("system-prompt.txt"));
    QFile promptFile(systemPromptPath);
    if (!promptFile.open(QIODevice::WriteOnly) || promptFile.write(systemPrompt.toUtf8()) < 0) {
        m_timeout.stop();
        m_process->disconnect(this);
        m_process->deleteLater();
        m_workDir.reset();
        emit failed(QStringLiteral("Couldn't write the assistant's instructions for the Claude Code CLI."));
        return;
    }
    promptFile.close();
    args << QStringLiteral("--system-prompt-file") << systemPromptPath << QStringLiteral("--tools") << tools
         << QStringLiteral("--setting-sources") << QStringLiteral("user") << QStringLiteral("--no-session-persistence")
         << QStringLiteral("--strict-mcp-config") << QStringLiteral("--disable-slash-commands")
         << QStringLiteral("--output-format") << QStringLiteral("stream-json") << QStringLiteral("--verbose")
         << QStringLiteral("--model") << m_modelID;
    m_process->start(executable, args);
    m_process->write(buildPrompt(request, imagePaths).toUtf8());
    m_process->closeWriteChannel();
}

void ClaudeCliBackend::cancel()
{
    m_timeout.stop();
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        // Windows won't remove a directory a process is still running in, and the kill is
        // asynchronous there, so let it land before the working directory goes.
        m_process->waitForFinished(2000);
        m_process->deleteLater();
    }
    m_workDir.reset();
}

void ClaudeCliBackend::handleFinished()
{
    m_timeout.stop();
    QProcess *p = m_process;
    if (!p)
        return;
    p->deleteLater();
    m_output += p->readAllStandardOutput();
    const QString err = QString::fromUtf8(p->readAllStandardError());
    m_workDir.reset();
    if (m_timedOut) {
        emit failed(QStringLiteral("The Claude Code CLI timed out after %1 minutes.").arg(m_timeoutSeconds / 60));
        return;
    }
    // --output-format stream-json writes one event per line and ends with a "result" event
    // holding the reply. Read the batch out of its decoded result text, never the raw event,
    // whose inner JSON is only real JSON once decoded.
    QJsonObject result;
    const QList<QByteArray> lines = m_output.split('\n');
    for (auto it = lines.crbegin(); it != lines.crend() && result.isEmpty(); ++it) {
        const QJsonObject o = QJsonDocument::fromJson(*it).object();
        if (o.value(QStringLiteral("type")).toString() == QLatin1String("result"))
            result = o;
    }
    const QString out = QString::fromUtf8(m_output);
    if (p->exitStatus() != QProcess::NormalExit || p->exitCode() != 0 || result.value(QStringLiteral("is_error")).toBool()) {
        const QString detail = result.value(QStringLiteral("result")).isString() ? result.value(QStringLiteral("result")).toString()
                             : err.isEmpty()                                     ? out.right(500)
                                                                                 : err;
        emit failed(QStringLiteral("The Claude Code CLI exited with an error: %1").arg(detail.left(500)));
        return;
    }
    if (!result.value(QStringLiteral("result")).isString()) {
        emit failed(QStringLiteral("Unexpected output from the Claude Code CLI: %1").arg(out.right(500)));
        return;
    }
    const QString text = result.value(QStringLiteral("result")).toString();
    emit finished(TurnResponse{text, JsonExtractor::firstBatch(text)});
}

QString ClaudeCliBackend::progressStep(const QByteArray &line, const QString &root)
{
    const QJsonObject event = QJsonDocument::fromJson(line).object();
    if (event.value(QStringLiteral("type")).toString() != QLatin1String("assistant"))
        return {};
    const QJsonArray content = event.value(QStringLiteral("message")).toObject().value(QStringLiteral("content")).toArray();
    // The CLI names files natively (C:\src\app\main.cpp on Windows, where case doesn't matter
    // either), and the root is held with '/'.
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity pathCase = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity pathCase = Qt::CaseSensitive;
#endif
    const QString prefix = QDir::fromNativeSeparators(root) + QLatin1Char('/');
    const auto relative = [&](const QString &native) {
        const QString path = QDir::fromNativeSeparators(native);
        return !root.isEmpty() && path.startsWith(prefix, pathCase) ? path.mid(prefix.size()) : path;
    };
    for (qsizetype i = content.size() - 1; i >= 0; --i) {
        const QJsonObject block = content.at(i).toObject();
        if (block.value(QStringLiteral("type")).toString() != QLatin1String("tool_use"))
            continue;
        const QJsonObject input = block.value(QStringLiteral("input")).toObject();
        const QString name = block.value(QStringLiteral("name")).toString();
        if (name == QLatin1String("Read"))
            return QStringLiteral("Reading ") + relative(input.value(QStringLiteral("file_path")).toString(QStringLiteral("a file")));
        if (name == QLatin1String("Glob"))
            return QStringLiteral("Looking for ") + input.value(QStringLiteral("pattern")).toString(QStringLiteral("files"));
        if (name == QLatin1String("Grep"))
            return QStringLiteral("Searching for “%1”").arg(input.value(QStringLiteral("pattern")).toString());
    }
    return {};
}

} // namespace AI
