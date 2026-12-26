#pragma once

#include "ChartProject.h"

#include <QJsonObject>
#include <functional>
#include <map>

// The document format shared with the macOS app (its ChartFileFormat): one versioned JSON
// file holding a project of tabs, each with its chart, in the Mac's schema key for key.
//
// Every file carries a formatVersion stamp. Opening an older file runs it through each
// migration up to the current version first; a file from a newer build fails with a clear
// "please update" error. Additive changes need no migration: readers fall back to a
// default for any absent key.
//
// The Mac's model has fields this port doesn't yet, and a few it keeps differently (days
// as fractions, sizes in points, colours as floating-point components). So each item and
// chart keeps the JSON it was read from, and saving starts from that: whatever this build
// doesn't model is written back untouched, and a field it models but didn't change keeps
// its original value exactly. A Mac chart opened and saved here loses nothing.
namespace FileFormat {

inline constexpr int kCurrentVersion = 2;
inline constexpr const char *kExtension = "gantt";
// What the port wrote before it shared the Mac's format. Still read, never written.
inline constexpr const char *kLegacyExtension = "gantlett";
inline constexpr const char *kFileFilter = "Gantlett charts (*.gantt *.gantlett)";
inline constexpr const char *kSaveFilter = "Gantlett charts (*.gantt)";

// The Mac's reference scale (ChartMetrics.referenceDayWidth, and its 44pt row at 100%),
// for the fields it stores in points.
inline constexpr double kPointsPerDay = 36;
inline constexpr double kPointsPerRow = 44;

// Migrations keyed by the version they upgrade a file *to*, as on the Mac.
using Migration = std::function<void(QJsonObject &)>;
const std::map<int, Migration> &migrations();

QJsonObject chartToJson(const ChartModel &m);
struct ChartResult {
    std::optional<ChartModel> chart;
    QString error;
};
ChartResult chartFromJson(const QJsonObject &o);

QJsonObject projectToJson(const ChartProject &p);
struct LoadResult {
    std::optional<ChartProject> project;
    QString error;
};
LoadResult projectFromJson(QJsonObject root);

LoadResult load(const QString &path);
// Atomically writes the file (QSaveFile). Returns an error message, or empty on success.
QString save(const QString &path, const ChartProject &p);
// The same, as bytes: what load() parses and save() writes, for a caller that needs the
// file's exact contents (gantlett-mcp's revisions). `fileName` names it in an error.
LoadResult decode(const QByteArray &data, const QString &fileName);
QByteArray encode(const ChartProject &p);
// Atomically writes `data` to `path`, as save() does.
QString write(const QString &path, const QByteArray &data);

// The port's own earlier schema: whole-day dates, hex colours, and sizes in days and rows.
// Read from .gantlett files, and still what the clipboard carries between windows, with
// the item's Mac-schema source riding along so a pasted copy keeps what this build
// doesn't model.
namespace Legacy {
QJsonObject itemToJson(const GanttItem &item);
std::optional<GanttItem> itemFromJson(const QJsonObject &o);
QJsonObject dependencyToJson(const Dependency &d);
std::optional<Dependency> dependencyFromJson(const QJsonObject &o);
ChartResult chartFromJson(const QJsonObject &root);
} // namespace Legacy

} // namespace FileFormat
