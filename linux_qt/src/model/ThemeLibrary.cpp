#include "ThemeLibrary.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>

namespace {

bool isBuiltInName(const QString &name)
{
    for (const ChartTheme &t : ChartTheme::builtIn())
        if (t.name.compare(name, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

} // namespace

ThemeLibrary::ThemeLibrary()
{
    const QByteArray env = qgetenv("GANTLETT_THEMES_DIR");
    m_dir = !env.isEmpty() ? QString::fromLocal8Bit(env)
                           : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                                 + QStringLiteral("/Gantlett/Themes");
}

ThemeLibrary::ThemeLibrary(const QString &directory) : m_dir(directory) {}

QVector<ChartTheme> ThemeLibrary::themes() const
{
    QVector<ChartTheme> out;
    const QDir dir(m_dir);
    for (const QString &file : dir.entryList({QStringLiteral("*.") + extension()}, QDir::Files)) {
        QFile f(dir.filePath(file));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        if (auto theme = decode(f.readAll()); theme && theme->savedID)
            out.append(*theme);
    }
    std::sort(out.begin(), out.end(), [](const ChartTheme &a, const ChartTheme &b) {
        const int c = a.name.compare(b.name, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a.savedID->toString() < b.savedID->toString();
    });
    return out;
}

std::optional<ChartTheme> ThemeLibrary::theme(const QUuid &id) const
{
    for (const ChartTheme &t : themes())
        if (t.savedID == id)
            return t;
    return std::nullopt;
}

QString ThemeLibrary::nameProblem(const QString &name, const std::optional<QUuid> &except) const
{
    if (name.trimmed().isEmpty())
        return QStringLiteral("A saved theme needs a name.");
    if (isBuiltInName(name.trimmed()))
        return QStringLiteral("“%1” is one of the built-in themes. Choose another name.").arg(name.trimmed());
    for (const ChartTheme &t : themes())
        if (t.savedID != except && t.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0)
            return QStringLiteral("A saved theme is already called “%1”.").arg(t.name);
    return {};
}

QString ThemeLibrary::unusedName(const QString &name, const std::optional<QUuid> &except) const
{
    const QString base = name.trimmed().isEmpty() ? QStringLiteral("Theme") : name.trimmed();
    if (nameProblem(base, except).isEmpty())
        return base;
    for (int n = 2;; ++n) {
        const QString candidate = QStringLiteral("%1 %2").arg(base).arg(n);
        if (nameProblem(candidate, except).isEmpty())
            return candidate;
    }
}

std::optional<ChartTheme> ThemeLibrary::save(const ChartTheme &theme, const QString &name, QString *error)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || isBuiltInName(trimmed)) {
        setError(error, nameProblem(trimmed, std::nullopt));
        return std::nullopt;
    }
    ChartTheme saved = theme;
    saved.name = trimmed;
    saved.isModified = false;
    saved.savedID = QUuid::createUuid();
    for (const ChartTheme &t : themes())
        if (t.name.compare(trimmed, Qt::CaseInsensitive) == 0)
            saved.savedID = t.savedID; // replacing it keeps its identity
    if (!write(saved, error))
        return std::nullopt;
    return saved;
}

bool ThemeLibrary::rename(const QUuid &id, const QString &name, QString *error)
{
    auto t = theme(id);
    if (!t) {
        setError(error, QStringLiteral("That saved theme no longer exists."));
        return false;
    }
    if (const QString problem = nameProblem(name, id); !problem.isEmpty()) {
        setError(error, problem);
        return false;
    }
    t->name = name.trimmed();
    return write(*t, error);
}

bool ThemeLibrary::remove(const QUuid &id)
{
    bool removed = false;
    const QDir dir(m_dir);
    for (const QString &file : dir.entryList({QStringLiteral("*.") + extension()}, QDir::Files)) {
        QFile f(dir.filePath(file));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const auto t = decode(f.readAll());
        f.close();
        if (t && t->savedID == id)
            removed = QFile::remove(dir.filePath(file)) || removed;
    }
    return removed;
}

std::optional<ChartTheme> ThemeLibrary::importFile(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        setError(error, f.errorString());
        return std::nullopt;
    }
    auto t = decode(f.readAll(), error);
    if (!t)
        return std::nullopt;
    if (!t->savedID)
        t->savedID = QUuid::createUuid();
    t->isModified = false;
    t->name = unusedName(t->name, t->savedID);
    if (!write(*t, error))
        return std::nullopt;
    return t;
}

bool ThemeLibrary::exportFile(const ChartTheme &theme, const QString &path, QString *error)
{
    ChartTheme out = theme;
    if (!out.savedID)
        out.savedID = QUuid::createUuid();
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        setError(error, f.errorString());
        return false;
    }
    f.write(encode(out));
    if (!f.commit()) {
        setError(error, f.errorString());
        return false;
    }
    return true;
}

std::optional<ChartTheme> savedThemeUpdate(const ChartTheme &chartTheme, const QVector<ChartTheme> &library)
{
    if (!chartTheme.savedID)
        return std::nullopt;
    const auto look = [](ChartTheme t) {
        t.name.clear();
        t.isModified = false;
        t.savedID.reset();
        return t;
    };
    for (const ChartTheme &saved : library)
        if (saved.savedID == chartTheme.savedID)
            return look(saved) == look(chartTheme) ? std::nullopt : std::optional<ChartTheme>(saved);
    return std::nullopt;
}

QByteArray ThemeLibrary::encode(const ChartTheme &theme)
{
    const QJsonObject o{{QStringLiteral("gantlettTheme"), kFormatVersion}, {QStringLiteral("theme"), theme.toJson()}};
    return QJsonDocument(o).toJson(QJsonDocument::Indented);
}

std::optional<ChartTheme> ThemeLibrary::decode(const QByteArray &data, QString *error)
{
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    const QJsonObject o = doc.object();
    if (!doc.isObject() || !o.contains(QStringLiteral("gantlettTheme")) || !o[QStringLiteral("theme")].isObject()) {
        setError(error, notAThemeMessage());
        return std::nullopt;
    }
    if (o[QStringLiteral("gantlettTheme")].toInt() > kFormatVersion) {
        setError(error, newerVersionMessage());
        return std::nullopt;
    }
    return ChartTheme::fromJson(o[QStringLiteral("theme")].toObject());
}

QString ThemeLibrary::pathFor(const QUuid &id) const
{
    return QDir(m_dir).filePath(id.toString(QUuid::WithoutBraces).toUpper() + QStringLiteral(".") + extension());
}

bool ThemeLibrary::write(const ChartTheme &theme, QString *error) const
{
    if (!QDir().mkpath(m_dir)) {
        setError(error, QStringLiteral("Couldn't create %1.").arg(m_dir));
        return false;
    }
    // Any other file holding this identity goes, so the identity is only ever in one file.
    const QDir dir(m_dir);
    const QString target = pathFor(*theme.savedID);
    for (const QString &file : dir.entryList({QStringLiteral("*.") + extension()}, QDir::Files)) {
        if (dir.filePath(file) == target)
            continue;
        QFile f(dir.filePath(file));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const auto t = decode(f.readAll());
        f.close();
        if (t && t->savedID == theme.savedID)
            QFile::remove(dir.filePath(file));
    }
    return exportFile(theme, target, error);
}
