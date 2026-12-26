#pragma once

#include "Themes.h"

#include <QColor>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QUuid>
#include <QVector>

// A named band of rows across the chart (see docs/spec/swimlanes.md). It's a place on the page,
// not an owner: an object is in the swimlane whose rows it sits on, and nothing about it records
// that. (`Folding` calls a row as seen a "lane"; this is the other sort.)
struct Swimlane {
    static constexpr int kNewRows = 3; // how many a new, empty one has
    static constexpr int kMaxRows = 500;
    static QString defaultName() { return QStringLiteral("Swimlane"); }

    QUuid id = QUuid::createUuid();
    QString name;
    int row = 0;
    int rows = 1;
    // Where its colour comes from, as an object's does. One is given a palette slot when it's
    // made, so it keeps its colour when it moves; the kind's default takes the palette in turn,
    // by where it stands.
    ThemeColor themeColor;
    QColor color{0x8E, 0x8E, 0x93}; // its own colour, for a custom one
    QJsonObject source;             // its JSON as read, for the keys this build doesn't know

    static Swimlane make(const QString &name, int row, int rows, const ThemeColor &themeColor = {});

    int end() const { return row + rows; } // the row after its last
    bool contains(int r) const { return r >= row && r < end(); }
    bool operator==(const Swimlane &) const = default;
};

// What moves rows calls these in the same step, so work stays in its swimlane. The list is
// always in row order.
namespace Swimlanes {

// `count` rows opening above `row`, for something on row `owner`, whose swimlane grows by them.
// Those beneath move down.
void openRows(QVector<Swimlane> &lanes, int count, int row, int owner);
// `closed` rows going, each from the swimlane it's in. One that loses every row is left with
// none, for ChartModel::restoreEmptySwimlanes to put back.
void closeRows(QVector<Swimlane> &lanes, const QSet<int> &closed);
// The one `row` is in, or null.
const Swimlane *at(const QVector<Swimlane> &lanes, int row);
QUuid idAt(const QVector<Swimlane> &lanes, int row);
// In order, clear of each other, and at least a row each: what a file written elsewhere might
// not be.
void repair(QVector<Swimlane> &lanes);

} // namespace Swimlanes
