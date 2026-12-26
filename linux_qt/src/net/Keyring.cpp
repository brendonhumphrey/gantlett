#include "Keyring.h"

#include <QEventLoop>
#include <QHash>
#include <optional>

#if defined(Q_OS_MACOS)
#include "KeychainMac.h"
#elif defined(GANTLETT_HAVE_QTKEYCHAIN)
#include <qt6keychain/keychain.h>
#endif

namespace Keyring {

namespace {

const QString kService = QStringLiteral("Gantlett");
std::optional<QHash<QString, QString>> memory;

QString trackerAccount(const QString &server) { return QStringLiteral("tracker-token ") + server; }

#if defined(GANTLETT_HAVE_QTKEYCHAIN) && !defined(Q_OS_MACOS)
void run(QKeychain::Job &job, const QString &account)
{
    job.setAutoDelete(false);
#ifdef Q_OS_WIN
    // Credential Manager files a secret under its key alone, whatever the service, so the key
    // says whose it is.
    job.setKey(kService + QLatin1Char(' ') + account);
#else
    job.setKey(account);
#endif
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
}
#endif

} // namespace

void useMemoryForTests() { memory.emplace(); }

bool isAvailable()
{
#if defined(Q_OS_MACOS) || defined(GANTLETT_HAVE_QTKEYCHAIN)
    return true;
#else
    return memory.has_value();
#endif
}

QString place()
{
#ifdef Q_OS_WIN
    return QStringLiteral("Windows Credential Manager");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("the Keychain");
#else
    return QStringLiteral("the desktop keyring");
#endif
}

QString unavailable()
{
#ifdef Q_OS_WIN
    return QStringLiteral("This build can't use Windows Credential Manager, having been built without QtKeychain.");
#else
    return QStringLiteral("This build has no keyring support. Install QtKeychain (qtkeychain-qt6-devel) and rebuild.");
#endif
}

QString read(const QString &account)
{
    if (memory)
        return memory->value(account);
#if defined(Q_OS_MACOS)
    return KeychainMac::read(kService, account);
#elif defined(GANTLETT_HAVE_QTKEYCHAIN)
    QKeychain::ReadPasswordJob job(kService);
    run(job, account);
    return job.error() == QKeychain::NoError ? job.textData() : QString();
#else
    return {};
#endif
}

QString write(const QString &account, const QString &secret)
{
    if (memory) {
        if (secret.isEmpty())
            memory->remove(account);
        else
            memory->insert(account, secret);
        return {};
    }
#if defined(Q_OS_MACOS)
    return KeychainMac::write(kService, account, secret);
#elif defined(GANTLETT_HAVE_QTKEYCHAIN)
    if (secret.isEmpty()) {
        QKeychain::DeletePasswordJob job(kService);
        run(job, account);
        return job.error() == QKeychain::NoError || job.error() == QKeychain::EntryNotFound ? QString() : job.errorString();
    }
    QKeychain::WritePasswordJob job(kService);
    job.setTextData(secret);
    run(job, account);
    return job.error() == QKeychain::NoError ? QString() : job.errorString();
#else
    return unavailable();
#endif
}

QString token(const QString &server) { return read(trackerAccount(server)); }
QString setToken(const QString &server, const QString &token) { return write(trackerAccount(server), token.trimmed()); }

} // namespace Keyring
