#pragma once

#include "model/ChartProject.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QString>

// gantlett-mcp's tools, as the Mac's ChartTools. Each reads the file fresh and, if it
// changes anything, writes it back whole, so the server keeps no state between calls. Edits
// go through the same pipeline as the in-app assistant's: AI::apply over handle tables built
// as the snapshot's were, every tab normalised and anchors settled as Document::applyProject
// finishes a reply, then FileFormat's own encoder, so a chart edited here is
// indistinguishable from one edited in the app.
namespace ChartTools {

// What a tool call produced: text for the client, and whether it failed. A failure is still
// a result, not a protocol error, so the model sees why.
struct Outcome {
    QString text;
    bool isError = false;
};

// A tool call that can't go ahead, and why, in words for the model.
struct Error {
    QString message;
};

// Snapshot budget for read_chart. Larger than the in-app assistant's: the snapshot is read
// once per task rather than resent every turn, and a client reading a large plan is better
// served by all of it.
inline constexpr int kSnapshotBudget = 150000;

const QSet<QString> &names();
Outcome call(const QString &name, const QJsonObject &arguments);

// Sent once, at initialize, and the tools' descriptions and schemas (ChartToolDefinitions.cpp).
const QString &instructions();
QJsonArray definitions();

// Identifies a file's exact contents (the first 8 bytes of its SHA-256, in hex, as on the
// Mac), so an edit can tell whether the chart it was planned against is still on disk.
QString revision(const QByteArray &data);
// Empty is the tab the file was saved on; otherwise a "$n" handle from the snapshot's tabs,
// or a tab's name (exactly, else ignoring case). Throws Error naming the tabs there are.
QUuid resolveTab(const QJsonValue &raw, const ChartProject &project);

} // namespace ChartTools
