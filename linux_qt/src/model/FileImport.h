#pragma once

#include "ChartProject.h"
#include "Interchange.h"

#include <QDateTime>
#include <functional>

// Importing a file again (docs/spec/external-ids.md, Merging an import): what an imported row's
// object remembers, and settling a later copy of the file against the chart as it is by then.
// The Mac's FileImport, by the same rules.
namespace FileImport {

inline const QString kFileKind = QStringLiteral("file");
inline const QString kRowKind = QStringLiteral("row");

// A change made on the chart that the file had also made, differently, and which gave way to the
// file's.
struct Override {
    QUuid item;
    QString field;
    QJsonValue chart;
    QJsonValue file;
    bool operator==(const Override &) const = default;
};

// What an update did, or would do.
struct Result {
    QVector<QUuid> updated;
    QVector<QUuid> added;
    QVector<Override> overrides;
    // Tasks whose rows aren't in the file any more.
    QVector<QUuid> missing;
    // So few rows are still called what they were that this may be another plan, whose IDs only
    // happen to be the same.
    bool looksDifferent = false;
    bool operator==(const Result &) const = default;
};

// The import the tab's tasks came from: the one most of them did. Null for none.
const Connection *connectionOn(const ChartProject &p, const QUuid &sheet);
QString sheetName(const Connection &c);

// Replaces the chart on `sheet` with the file's, whose rows are remembered if they can be.
// Returns the connection, if so, and null otherwise.
QUuid replace(ChartProject &p, const QUuid &sheet, const Interchange::ImportedPlan &plan, const QString &fileName,
              const QDateTime &now = QDateTime::currentDateTimeUtc());

// Settles the file against the chart its rows are on, adding what's new and deleting nothing.
// The same file again changes nothing.
Result update(ChartProject &p, const QUuid &sheet, const QUuid &connection, const Interchange::ImportedPlan &plan,
              const QString &fileName, const QDateTime &now = QDateTime::currentDateTimeUtc());

// An item in the file's terms, without what's empty. `key` gives the ID of the row an item
// stands for, empty for none.
QJsonObject values(const GanttItem &it, const ChartModel &m, const std::function<QString(const GanttItem &)> &key);

// Whether two names could be one task's: half the words of the shorter are in the longer.
bool areSimilar(const QString &a, const QString &b);

// "Of its tasks, 4 would change, 2 would be added, and 1 isn't in the file any more."
QString forecast(const Result &r);
// "Prototype: finish 20 Jan 2026 → 23 Jan 2026".
QString text(const Override &o, const ChartModel &m);

} // namespace FileImport
