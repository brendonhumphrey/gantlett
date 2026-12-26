#include "Settings.h"

#include "model/Platform.h"
#include "net/Keyring.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

namespace AI::Settings {

namespace {
const QString kBackend = QStringLiteral("ai/backendKind");
const QString kModel = QStringLiteral("ai/modelID");
const QString kCliPath = QStringLiteral("ai/cliPathOverride");
const QString kChatExpanded = QStringLiteral("ai/chatExpanded");
const QString kConsent = QStringLiteral("ai/anthropicConsent");
const QString kKeyringAccount = QStringLiteral("anthropic-api-key");

bool isUsable(const QString &path)
{
    const QFileInfo info(path);
#ifdef Q_OS_WIN
    if (info.suffix().compare(QLatin1String("exe"), Qt::CaseInsensitive) != 0)
        return false;
#endif
    return info.exists() && info.isFile() && info.isExecutable();
}
} // namespace

QString displayName(BackendKind kind)
{
    return kind == BackendKind::ApiKey ? QStringLiteral("Anthropic API Key") : QStringLiteral("Claude Code CLI (subscription)");
}

// The CLI by default: it needs no key, and the API key needs a keyring.
BackendKind backendKind()
{
    return QSettings().value(kBackend, QStringLiteral("claudeCLI")).toString() == QLatin1String("apiKey") ? BackendKind::ApiKey
                                                                                                          : BackendKind::ClaudeCli;
}

void setBackendKind(BackendKind kind)
{
    QSettings().setValue(kBackend, kind == BackendKind::ApiKey ? QStringLiteral("apiKey") : QStringLiteral("claudeCLI"));
}

QString modelID()
{
    const QString id = QSettings().value(kModel).toString().trimmed();
    return id.isEmpty() ? kDefaultModelID : id;
}

void setModelID(const QString &id) { QSettings().setValue(kModel, id.trimmed()); }
QString cliPathOverride() { return QSettings().value(kCliPath).toString(); }
void setCliPathOverride(const QString &path) { QSettings().setValue(kCliPath, path.trimmed()); }
bool chatExpanded() { return QSettings().value(kChatExpanded, true).toBool(); }
void setChatExpanded(bool expanded) { QSettings().setValue(kChatExpanded, expanded); }

bool consentGiven() { return QSettings().value(kConsent, false).toBool(); }
void setConsentGiven(bool given) { QSettings().setValue(kConsent, given); }

bool keyringAvailable() { return Keyring::isAvailable(); }
QString apiKey() { return Keyring::read(kKeyringAccount); }

QString setApiKey(const QString &key)
{
    if (!Keyring::isAvailable())
        return QStringLiteral("There's nowhere safe to keep an API key. %1 Or use the Claude Code CLI.").arg(Keyring::unavailable());
    return Keyring::write(kKeyringAccount, key.trimmed());
}

QString locateCli(const QString &override)
{
    if (!override.isEmpty() && isUsable(override))
        return override;
    const QString home = QDir::homePath();
#ifdef Q_OS_WIN
    // Only a real executable. npm's claude.cmd would have cmd.exe re-parse every argument, and
    // the native installer's claude.exe is where Claude Code on Windows lives by default.
    for (const QString &path : {home + QStringLiteral("/.local/bin/claude.exe"), home + QStringLiteral("/.claude/local/claude.exe")})
        if (isUsable(path))
            return path;
    const QString found = QStandardPaths::findExecutable(QStringLiteral("claude.exe"));
    return isUsable(found) ? found : QString();
#else
    for (const QString &path : {home + QStringLiteral("/.claude/local/claude"), home + QStringLiteral("/.local/bin/claude"),
                                QStringLiteral("/opt/homebrew/bin/claude"),
                                QStringLiteral("/usr/local/bin/claude"), QStringLiteral("/usr/bin/claude"),
                                home + QStringLiteral("/.npm-global/bin/claude")})
        if (isUsable(path))
            return path;
    // A fixed lookup command only: nothing from a prompt or attachment ever reaches it.
    QProcess shell;
    const QString sh = qEnvironmentVariable("SHELL", Platform::kIsMac ? QStringLiteral("/bin/zsh") : QStringLiteral("/bin/bash"));
    shell.start(sh, {QStringLiteral("-lic"), QStringLiteral("command -v claude")});
    if (!shell.waitForFinished(5000) || shell.exitCode() != 0)
        return {};
    const QString found = QString::fromUtf8(shell.readAllStandardOutput()).trimmed().split(QLatin1Char('\n')).last().trimmed();
    return isUsable(found) ? found : QString();
#endif
}

bool selfTestCli(const QString &path)
{
    if (!isUsable(path))
        return false;
    QProcess p;
    p.start(path, {QStringLiteral("--version")});
    if (!p.waitForFinished(5000)) {
        p.kill();
        return false;
    }
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

} // namespace AI::Settings
