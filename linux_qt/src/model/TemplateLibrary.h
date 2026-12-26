#pragma once

#include "ChartProject.h"

#include <QDate>
#include <QString>
#include <QVector>
#include <optional>

// Templates: whole documents kept to start new charts from (docs/spec/templates.md). A
// template is an ordinary .gantt file, so there's no format here, only where they live and
// what starting from one changes. The Mac's Templates.swift, with the same rules and
// messages.
namespace Templates {

// A new chart from `project`: every date moved by the same whole number of weeks, so the
// earliest tab's first day falls in the week of `date`, and the record of any earlier run
// left out.
ChartProject newChart(const ChartProject &project, const QDate &date);

// The plan without the record of carrying it out: no progress, baseline, or leave, and
// standing for nothing elsewhere.
ChartProject withoutRecord(const ChartProject &project);

} // namespace Templates

// A template as the chooser shows it.
struct ChartTemplate {
    QString name;
    QString path; // a resource's, for a built-in
    bool isBuiltIn = false;
    ChartProject project;

    bool operator==(const ChartTemplate &) const = default;
};

// The templates there are to start from: the ones built into the app, and the machine's own,
// which are the .gantt files in a Templates folder beside the saved themes'. A template's
// name is its file's.
class TemplateLibrary {
public:
    // The desktop's own data folder (GenericDataLocation/Gantlett/Templates), or
    // GANTLETT_TEMPLATES_DIR when set.
    TemplateLibrary();
    explicit TemplateLibrary(const QString &directory);

    const QString &directory() const { return m_dir; }

    // In the order the chooser shows them.
    static QStringList builtInNames();
    // The built-in templates, compiled into the app (gantlett_core) from gantlett/Templates.
    // Their dates are written against UTC, being the same file everywhere.
    static QVector<ChartTemplate> builtIn();
    // The machine's own that read, in name order, ignoring case.
    QVector<ChartTemplate> templates() const;

    // The template a name belongs to, ignoring case, whether or not it reads, since saving
    // would replace its file all the same. Empty for none.
    QString existingName(const QString &name) const;

    // Saves `project`, less the record of its run, under `name`, replacing a template already
    // called that. Returns the name it was given, or none with `error` set.
    std::optional<QString> save(const ChartProject &project, const QString &name, QString *error = nullptr) const;
    bool rename(const QString &name, const QString &newName, QString *error = nullptr) const;
    bool remove(const QString &name, QString *error = nullptr) const;

    // `name` as a file can hold it.
    static QString fileName(const QString &name);

    static QString emptyNameMessage() { return QStringLiteral("A template needs a name."); }
    static QString builtInNameMessage(const QString &name);
    static QString nameInUseMessage(const QString &name);
    static QString notFoundMessage() { return QStringLiteral("That template is no longer there."); }

private:
    QString pathFor(const QString &name) const;
    QStringList files() const;                // file names, in name order
    QString file(const QString &name) const;  // the file name of the template called that, or empty
    // `name` as it will be saved, or none with `error` set when it can't be used.
    static std::optional<QString> validated(const QString &name, QString *error);

    QString m_dir;
};
