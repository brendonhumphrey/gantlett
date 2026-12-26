#include "Keyring.h"

#include <QEventLoop>
#include <QHash>
#include <optional>

#ifdef GANTLETT_HAVE_QTKEYCHAIN
#include <qt6keychain/keychain.h>
#endif

namespace Keyring {

namespace {

const QString kService = QStringLiteral("Gantlett");
std::optional<QHash<QString, QString>> memory;

QString trackerAccount(const QString &server) { return QStringLiteral("tracker-token ") + server; }

#ifdef GANTLETT_HAVE_QTKEYCHAIN
void run(QKeychain::Job &job, const QString &account)
{
    job.setAutoDelete(false);
    job.setKey(account);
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
#ifdef GANTLETT_HAVE_QTKEYCHAIN
    return true;
#else
    return memory.has_value();
#endif
}

QString read(const QString &account)
{
    if (memory)
        return memory->value(account);
#ifdef GANTLETT_HAVE_QTKEYCHAIN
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
#ifdef GANTLETT_HAVE_QTKEYCHAIN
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
    return QStringLiteral("This build has no keyring support. Install QtKeychain (qtkeychain-qt6-devel) and rebuild.");
#endif
}

QString token(const QString &server) { return read(trackerAccount(server)); }
QString setToken(const QString &server, const QString &token) { return write(trackerAccount(server), token.trimmed()); }

} // namespace Keyring
