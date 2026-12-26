#pragma once

#include "Themes.h"

#include <QString>
#include <QUuid>
#include <QVector>
#include <optional>

// The machine's saved themes (docs/spec/themes.md, Saved themes): one .gantlett-theme file
// each in a Themes folder of the app's data, which on a Mac is the same folder the Mac app
// keeps. A theme's identity is the savedID inside its file, never the file's name. The
// Mac's ThemeLibrary, with the same rules and messages.
class ThemeLibrary {
public:
    // The desktop's own data folder (GenericDataLocation/Gantlett/Themes), or
    // GANTLETT_THEMES_DIR when set.
    ThemeLibrary();
    explicit ThemeLibrary(const QString &directory);

    const QString &directory() const { return m_dir; }

    // Every theme in the folder that reads, in name order, ignoring case.
    QVector<ChartTheme> themes() const;
    std::optional<ChartTheme> theme(const QUuid &id) const;

    // `theme` saved as `name`: a saved theme of that name (ignoring case) is replaced,
    // keeping its identity; any other name is a new saved theme. Returns the saved theme,
    // or none with `error` set for a built-in's name or an empty one.
    std::optional<ChartTheme> save(const ChartTheme &theme, const QString &name, QString *error = nullptr);
    bool rename(const QUuid &id, const QString &name, QString *error = nullptr);
    bool remove(const QUuid &id);

    // A theme file added to the machine's saved themes, replacing the one with its identity
    // if there is one; a name already taken gains " 2", " 3"…
    std::optional<ChartTheme> importFile(const QString &path, QString *error = nullptr);
    // `theme` written as a theme file; a theme without an identity is given one in the file.
    static bool exportFile(const ChartTheme &theme, const QString &path, QString *error = nullptr);

    // The file format: {"gantlettTheme": 1, "theme": {…}}.
    static QByteArray encode(const ChartTheme &theme);
    static std::optional<ChartTheme> decode(const QByteArray &data, QString *error = nullptr);

    static constexpr int kFormatVersion = 1;
    static QString extension() { return QStringLiteral("gantlett-theme"); }
    static QString newerVersionMessage() { return QStringLiteral("This theme was saved by a newer version of Gantlett."); }
    static QString notAThemeMessage() { return QStringLiteral("This isn't a Gantlett theme file."); }

private:
    bool write(const ChartTheme &theme, QString *error) const;
    QString pathFor(const QUuid &id) const;
    // The name's problem, if it can't be used: empty, a built-in's, or another saved theme's.
    QString nameProblem(const QString &name, const std::optional<QUuid> &except) const;
    QString unusedName(const QString &name, const std::optional<QUuid> &except) const;

    QString m_dir;
};

// The saved theme a chart's theme came from, when it has changed since the chart chose it:
// the library theme with the chart theme's savedID, if its look differs (the name, the
// "(modified)" mark, and the identity aside). None when there's no such theme or nothing
// differs. The Mac's savedThemeUpdate.
std::optional<ChartTheme> savedThemeUpdate(const ChartTheme &chartTheme, const QVector<ChartTheme> &library);
