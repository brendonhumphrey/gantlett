#pragma once

#include "model/ChartModel.h"

#include <QColor>
#include <QString>
#include <QUuid>
#include <QVector>

// What looks wrong with a chart's design, worked out by the app so the assistant can explain
// and fix it (the Mac's DesignReview; see docs/spec/design-review.md). A model
// reading coordinates can't reliably see that two labels overlap or that a blue is nearly the
// theme's blue; this can. Deterministic, and the same on both platforms, so the tests named
// designReview* pin the same findings as the Mac's DesignReviewTests.
namespace DesignReview {

// Beyond this, the rest are counted rather than listed, so an untidy chart can't crowd out
// the rest of the assistant's chart state.
inline constexpr int kLimit = 25;
// How far an unanchored annotation can sit from every schedule item before it reads as
// anchored to nothing: the distance anchoring itself uses for "no longer glued".
inline constexpr double kStrandedDistance = 180;
// A custom colour this near a palette slot (0–100, see colorDistance) is almost certainly
// meant to be that slot.
inline constexpr double kNearPalette = 8;
// This many different custom colours and the chart has stopped reading as one palette.
inline constexpr int kManyCustomColours = 3;
// Overlaps narrower than this are items meeting, not hiding each other.
inline constexpr double kOverlapTolerance = 2;

// In the order findings are listed.
enum class Kind { LabelCollision, LabelTruncated, OffPalette, ManyCustomColours, Unanchored, OverlappingBars, EmptyRows, TooManyFonts };
inline constexpr Kind kAllKinds[] = {Kind::LabelCollision, Kind::LabelTruncated, Kind::OffPalette,      Kind::ManyCustomColours,
                                     Kind::Unanchored,     Kind::OverlappingBars, Kind::EmptyRows,       Kind::TooManyFonts};
QString key(Kind kind); // "labelCollision", as the snapshot names it

struct Finding {
    Kind kind;
    QVector<QUuid> itemIDs; // the items it concerns, in chart order
    QString detail;         // what's wrong, in plain words
    QString fix;            // what would fix it, in terms of the assistant's operations
};

struct Review {
    QVector<Finding> findings;
    int omitted = 0; // how many findings there were beyond kLimit
};

// The review of `chart` as drawn at its saved zoom and row height.
Review review(const ChartModel &chart);

// How far apart two colours look, 0 (the same) to 100 (black and white), by the "redmean"
// weighting of sRGB, which tracks perception well enough to tell a slip from a choice.
double colorDistance(const QColor &a, const QColor &b);
QString hexString(const QColor &c); // "#1A2B3C"

} // namespace DesignReview
