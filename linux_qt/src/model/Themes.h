#pragma once

#include "Types.h"

#include <QColor>
#include <QHash>
#include <QJsonObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QUuid>
#include <QVector>
#include <optional>

// Themes: one chart-wide look that every object follows unless someone has styled it
// deliberately. The Mac's Themes.swift, with the same themes, file keys, and rules. See
// docs/spec/themes.md.

// Where an item's fill comes from. An item following its theme keeps its resolved colour in
// GanttItem::color too (see ChartModel::resolveThemeColors), so every renderer, and every
// older build, reads the right colour without knowing themes exist.
struct ThemeColor {
    enum class Source { KindDefault, Palette, Custom };
    Source source = Source::KindDefault;
    int slot = 0; // 0-based palette slot, for Palette

    static ThemeColor kindDefault() { return {}; }
    static ThemeColor palette(int slot) { return {Source::Palette, slot}; }
    static ThemeColor custom() { return {Source::Custom, 0}; }
    bool isCustom() const { return source == Source::Custom; }

    // One short string in the file ("kind", "palette3", "custom"), read leniently: anything
    // unrecognised is a custom colour, which keeps the colour the item already has.
    static ThemeColor fromKey(const QString &key);
    QString key() const;

    bool operator==(const ThemeColor &o) const { return source == o.source && (source != Source::Palette || slot == o.slot); }
};

enum class BarCorners { Square, Rounded, Pill };
enum class ProgressStyle { DarkenDone, LightenRemaining };
enum class MilestoneStyle { Triangle, Diamond };
enum class SummaryStyle { Bracket, ThinBar };
enum class LinkCorners { Square, Rounded };

// What the status colour rule shows: done, on schedule, behind it, and not yet begun. In
// the theme because the four carry meaning a palette slot doesn't.
struct StatusColors {
    QColor complete{0x50, 0xB8, 0x6C};
    QColor onTrack{0x4A, 0x90, 0xD9};
    QColor behind{0xE0, 0x53, 0x3D};
    QColor notStarted{0xB8, 0xBE, 0xC6};
    bool operator==(const StatusColors &) const = default;
};

// A chart's whole look, saved with the chart in full rather than by name, so a file draws
// the same everywhere even after the built-in themes are revised. The page's colours are
// optional: unset means the platform's own default, exactly as Classic leaves them.
struct ChartTheme {
    static constexpr int kPaletteSize = 8;

    QString baseID;         // the built-in theme this one started from ("classic")
    QString name;
    bool isModified = false; // an attribute changed since it was chosen: "Presentation (modified)"
    // The machine's saved theme this one was chosen from (ThemeLibrary), or none for a
    // built-in; baseID stays the built-in it was ultimately made from.
    std::optional<QUuid> savedID;

    QVector<QColor> palette;          // eight colours, the last usually a dark neutral
    QHash<ItemKind, QColor> kindColors; // the fill each kind takes when nobody chose one

    std::optional<QString> fontFamily; // none: the system font
    double textScale = 1;              // every label's default size is multiplied by this

    BarCorners barCorners = BarCorners::Rounded;
    double barHeight = 1; // a task bar's height as a share of its usual one
    ProgressStyle progressStyle = ProgressStyle::DarkenDone;
    MilestoneStyle milestoneShape = MilestoneStyle::Triangle;
    SummaryStyle summaryStyle = SummaryStyle::Bracket;
    std::optional<QColor> linkColor;
    double linkWidth = 1.5;
    LinkCorners linkCorners = LinkCorners::Square;

    std::optional<QColor> pageBackground;
    std::optional<QColor> gridColor; // its line strengths are scaled by gridStrength
    double gridStrength = 1;
    std::optional<QColor> weekendColor;
    std::optional<QColor> headerBackground;
    std::optional<QColor> headerText;
    std::optional<QColor> todayLine;
    std::optional<QColor> secondaryText; // labels beside a shape rather than on it
    StatusColors statusColors;

    QString displayName() const { return isModified ? QStringLiteral("%1 (modified)").arg(name) : name; }
    // The colour an item with `ref` draws in, or none for a custom colour.
    std::optional<QColor> color(const ThemeColor &ref, ItemKind kind) const;
    QColor kindColor(ItemKind kind) const { return kindColors.value(kind, palette.value(0)); }

    static const ChartTheme &classic();
    static const QVector<ChartTheme> &builtIn();
    // A built-in theme by id or name, as the assistant names one.
    static std::optional<ChartTheme> builtIn(const QString &name);

    static ChartTheme fromJson(const QJsonObject &o);
    QJsonObject toJson() const;

    bool operator==(const ChartTheme &) const = default;
};

namespace Themes {

// Choice names, as the file and the assistant write them.
QString key(BarCorners v);
QString key(ProgressStyle v);
QString key(MilestoneStyle v);
QString key(SummaryStyle v);
QString key(LinkCorners v);
QString displayName(BarCorners v);
QString displayName(ProgressStyle v);
QString displayName(MilestoneStyle v);
QString displayName(SummaryStyle v);
QString displayName(LinkCorners v);
template <typename T> std::optional<T> fromKey(const QString &key);
template <> std::optional<BarCorners> fromKey(const QString &key);
template <> std::optional<ProgressStyle> fromKey(const QString &key);
template <> std::optional<MilestoneStyle> fromKey(const QString &key);
template <> std::optional<SummaryStyle> fromKey(const QString &key);
template <> std::optional<LinkCorners> fromKey(const QString &key);

// Same red, green, and blue within a rounding step, ignoring alpha.
bool matchesRgb(const QColor &a, const QColor &b, double tolerance = 0.01);
double luminance(const QColor &c);
// `c` blended toward `other`, keeping `share` of itself (alpha kept).
QColor mixed(const QColor &c, const QColor &other, double share);
inline constexpr QRgb kNearBlackLabel = 0xFF1E1E1E;
// White or near-black, whichever reads better on `fill`.
QColor contrastingLabel(const QColor &fill);
// Text on the page itself: the bands' titles and names, and what's quieter beside them.
QColor pageInk(const ChartTheme &theme);
QColor pageSecondary(const ChartTheme &theme);
// A filled box's border: a little darker than the fill, or a neutral grey around a fill so
// pale that darker would still vanish.
QColor boxBorder(const QColor &fill);
// Whether an item from before themes followed its default: the Mac's old blue for every
// kind, or the port's own colour for this one.
bool followedDefaultBeforeThemes(const QColor &color, ItemKind kind);
// The corner radius for a bar `height` tall.
double barRadius(BarCorners corners, double height);

// The outlines a theme's shapes take, shared with the Mac's ThemeGeometry.
QVector<QPointF> milestone(MilestoneStyle style, const QRectF &r);
QVector<QPointF> summary(SummaryStyle style, const QRectF &r);

} // namespace Themes
