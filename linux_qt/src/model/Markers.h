#pragma once

#include "Types.h"

#include <QColor>
#include <QJsonObject>
#include <QStringList>
#include <QUuid>
#include <QVector>
#include <optional>

// Markers: properties of a schedule item the chart shows at a glance, such as difficulty,
// risk, or "extra test required". The Mac's Markers.swift, with the same file keys, glyph
// identifiers, and rules. See docs/spec/markers.md.

enum class MarkerKind { Flag, Level };
// Named by identifier in files, so a file reads the same everywhere.
enum class MarkerGlyph { Flag, Warning, Bolt, Star, Beaker, Clock, Check, Cross, Question, Hourglass, Diamond, Dot };
// Who set a value: shown wherever it's drawn, and the assistant never replaces the person's
// unless asked.
enum class MarkerSetter { Person, Assistant };

struct MarkerValue {
    QUuid markerID;
    std::optional<int> level; // a level marker's level; none for a flag, which is simply on
    QString note;             // why, in a sentence
    MarkerSetter setBy = MarkerSetter::Person;

    bool operator==(const MarkerValue &) const = default;
};

struct MarkerDefinition {
    QUuid id;
    QString name;
    MarkerKind kind = MarkerKind::Flag;
    QStringList levels; // lowest first, two to five; empty for a flag
    int dropLevel = 0;  // the level a drag onto a bar applies
    MarkerGlyph glyph = MarkerGlyph::Flag;
    QColor color;
    QString description; // what it means, and what its levels mean; shown in the legend
    // The JSON this definition was read from; see GanttItem::source.
    QJsonObject source;

    // A level clamped to this marker's levels (its drop level when none is given), or none
    // for a flag.
    std::optional<int> clampedLevel(std::optional<int> level) const;
    // How strongly a value's chip fills: a flag, and a level marker's top level, fully.
    double intensity(const MarkerValue &value) const;
    // "Risk: High", or just the name for a flag.
    QString describe(const MarkerValue &value) const;

    bool operator==(const MarkerDefinition &o) const
    {
        return id == o.id && name == o.name && kind == o.kind && levels == o.levels && dropLevel == o.dropLevel
            && glyph == o.glyph && color == o.color && description == o.description;
    }
};

// A marker as one item carries it.
struct AppliedMarker {
    MarkerDefinition definition;
    MarkerValue value;

    QString tooltip() const;
    bool operator==(const AppliedMarker &) const = default;
};

namespace Markers {

inline const QStringList kDefaultLevels{QStringLiteral("Low"), QStringLiteral("Medium"), QStringLiteral("High")};
constexpr int kMinLevels = 2;
constexpr int kMaxLevels = 5;

// Tasks, milestones, and summaries carry markers; decorations have no schedule to qualify.
inline bool canCarry(ItemKind kind) { return kind == ItemKind::Task || kind == ItemKind::Milestone || kind == ItemKind::Summary; }

QString kindKey(MarkerKind kind);
std::optional<MarkerKind> kindFromKey(const QString &key);
QString kindName(MarkerKind kind);
QString glyphKey(MarkerGlyph glyph);
std::optional<MarkerGlyph> glyphFromKey(const QString &key);
QString glyphName(MarkerGlyph glyph);
const QVector<MarkerGlyph> &allGlyphs();
QString setterKey(MarkerSetter setter);
MarkerSetter setterFromKey(const QString &key);
// The colours new markers take in turn: SwiftUI's orange, red, purple, green, blue, brown.
QColor paletteColor(int index);

MarkerDefinition make(MarkerKind kind, const QString &name, int paletteIndex);

} // namespace Markers
