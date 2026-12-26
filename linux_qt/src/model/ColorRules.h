#pragma once

#include <QColor>
#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QUuid>
#include <QVector>
#include <optional>

struct ChartModel;
struct ChartProject;
struct ChartTheme;
struct GanttItem;
struct CriticalPathAnalysis;

// Colour rules: colour a chart's schedule items by what they are rather than by hand. The
// Mac's ColorRules.swift, with the same rules, file keys, and arithmetic. See docs/spec/colour-rules.md.
struct ColorRule {
    enum class Kind { Phase, Resource, Status, CriticalPath, Marker };
    Kind kind = Kind::Phase;
    QUuid marker; // for Marker

    QString key() const;     // "phase", "criticalPath", …
    QString displayName() const;
    // {"kind": "status"}, or {"kind": "marker", "marker": id}; none for a rule this build
    // doesn't know, which is dropped rather than refusing the chart.
    static std::optional<ColorRule> fromJson(const QJsonObject &o);
    QJsonObject toJson() const;

    bool operator==(const ColorRule &o) const { return kind == o.kind && (kind != Kind::Marker || marker == o.marker); }
};

enum class ItemStatus { Complete, OnTrack, Behind, NotStarted };

namespace ColorRules {

constexpr double kMutedShare = 0.35;
// How much of a marker's colour a bar keeps: a low level pale, the top level full.
inline double markerShare(double intensity) { return 0.35 + 0.65 * intensity; }

QString statusName(ItemStatus s);
QColor statusColor(ItemStatus s, const ChartTheme &theme);
QColor page(const ChartTheme &theme);

// The top-level summary `it` is in, or `it` itself when it is one.
const GanttItem *phaseOf(const ChartModel &m, const GanttItem &it);
// Where `it` stands against `today`: complete at 100%; not started when it begins after
// today; behind when today has passed the point its progress has reached (a milestone,
// when its day has come without it being done); otherwise on track.
ItemStatus status(const ChartModel &m, const GanttItem &it, const QDate &today);
// Gives each phase without a colour the palette slot fewest phases use, in order down the
// chart, keeping back the palette's last slot.
void assignPhaseSlots(ChartModel &m);
// The colour `rule` gives `it`, or none where it has nothing to say.
std::optional<QColor> ruleColor(const ChartModel &m, const GanttItem &it, const ColorRule &rule,
                                const CriticalPathAnalysis *critical, const QDate &today);
bool isColoredByRule(const ChartModel &m, const GanttItem &it);

// How long until an open chart re-evaluates its status colours (v0.64): to the next local
// midnight, plus a second so the new day has surely begun.
qint64 msUntilNextMidnight(const QDateTime &now);

struct LegendEntry {
    QColor color;
    QString label;
};
struct Legend {
    QString title;
    QVector<LegendEntry> entries;
};
// The legend line a rule adds; none for phase, whose summary bars are labelled.
std::optional<Legend> legend(const ChartModel &m);

} // namespace ColorRules
