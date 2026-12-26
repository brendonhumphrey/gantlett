#pragma once

#include "doc/Document.h"
#include "model/FileImport.h"

#include <QWidget>
#include <functional>
#include <optional>

class QLabel;

// Where imported files are on this machine, by their connection, in QSettings. Never in the
// chart, which would tell whoever is sent it about this computer.
namespace ImportedFiles {
inline constexpr int kLimit = 50;
void note(const QString &path, const QUuid &connection);
// Empty when this machine doesn't know.
QString path(const QUuid &connection);
} // namespace ImportedFiles

// Importing schedule files into a document, and updating its chart when one changes
// (docs/spec/external-ids.md, Merging an import): reading the file, asking whether to update or
// replace, and the strip above the canvas that says what came of it, each count of which selects
// its tasks. Hidden otherwise.
class Importer : public QWidget
{
    Q_OBJECT
public:
    explicit Importer(Document *doc, QWidget *parent = nullptr);

    // Asks the person for a file: given the panel's title, returns a path, or nothing.
    std::function<QString(const QString &title)> chooseFile;

    // File ▸ Import….
    void chooseImport() { chooseImport(QStringLiteral("Import")); }
    // Reads a file into the tab in front, asking first when there's something on it to lose.
    void importFile(const QString &path);
    // File ▸ Update from “Plan.xlsx”: the same file again, without asking unless it looks like
    // another plan by now.
    void update();

    // The import the tab in front came from, if it can be updated from it.
    const Connection *connection() const;
    // What the strip says, for tests.
    QString text() const;

signals:
    // Something was selected that may be out of sight.
    void showSelection(bool behindList);

private:
    // A file that's been read, waiting on the person's answer.
    struct Pending {
        Interchange::ImportedPlan plan;
        QString path, name;
        QUuid sheet;       // the tab it was read for
        QUuid connection;  // the earlier import an update would settle with, if one can
        FileImport::Result trial; // what an update would do
        bool cameFromFile = false;
        bool canUpdate() const { return !connection.isNull(); }
    };
    enum class Answer { Cancel, Update, Replace };

    void chooseImport(const QString &title);
    std::optional<Pending> read(const QString &path);
    Answer ask(const Pending &p);
    void answer(const Pending &p);
    void updateFrom(const Pending &p);
    void replaceWith(const Pending &p);
    void report(const Pending &p, const std::optional<FileImport::Result> &result, QStringList notes, const QUuid &connection);
    void refuse(const QString &why);
    void select(const QString &part);
    // The strip goes when what it reported has been undone, or its tab has gone.
    void settle();

    Document *m_doc;
    QLabel *m_label, *m_overrides, *m_notes;
    // What the strip reports.
    QUuid m_sheet;
    FileImport::Result m_result;
    QDateTime m_refreshed; // when the chart was last brought in line with the file, by this report
};
