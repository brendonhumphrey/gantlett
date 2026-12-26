#pragma once

#include <limits>

#include "ChartMetrics.h"
#include "TextRender.h"
#include "model/ChartModel.h"

#include <QRectF>
#include <optional>

// Where a task's, milestone's, or summary's label is drawn, and what it says (the Mac's
// LabelPlacement; see "Label placement" in docs/spec/presentation-output.md), worked out once for the
// renderer, the picture's crop, and the canvas's label editor, so none of them can disagree.
namespace LabelPlacement {

enum class Spot {
    Inside, // in a task's bar, shrinking to 40% and then ending in "…"
    Beside, // after the bar's end, or the shape's (and its marker chips)
    Before, // before the bar's start
    Above,  // centred above a milestone or summary
    Hidden,
};

inline constexpr double kGap = 6;
// The width an above-the-shape label is centred in.
inline constexpr double kAboveWidth = 160;

struct Placement {
    Spot spot = Spot::Inside;
    QString text;
    // Where an outside label sits: beside, before, or above. Null inside (the bar is its
    // rect) and hidden.
    QRectF rect;
    // The label's own style, in the beside colour when it's outside a task's bar, since it no
    // longer sits on the fill. Its font is measured at 96 dpi; a painter resolves its own.
    TextRender::LabelStyle style;
};

// The label as drawn: the name, then whichever details the chart adds after it
// ("Design · 21 Sep – 4 Oct · 14d · 60%"). Decorations' labels are just their names.
QString labelText(const ChartModel &m, const GanttItem &it);

// The colour a label outside its shape takes: the theme's secondary text colour, or the
// port's milestone label colour under a theme that doesn't set one.
QColor besideColor(const ChartTheme &theme);

// Where `it`'s label goes with its shape at `frame`, or nothing for a decoration.
// `topLimit` is the date header's bottom (the grid's top): a label above its shape never
// rises past it (v0.68). `leftLimit` is where the chart's days begin: a label never runs off
// the page there (v0.78), one above its shape moving along and one before it going beside.
// `deadlineX` is where the item's deadline is marked, which a label beside steps past.
// `seriesEndX` is where the last occurrence of a repeating item ends (Geometry::seriesEndX): a
// label beside goes after them all, and one that doesn't fit inside goes before the first if it
// can.
std::optional<Placement> place(const ChartModel &m, const GanttItem &it, const QRectF &frame,
                               double topLimit = -std::numeric_limits<double>::infinity(),
                               double leftLimit = -std::numeric_limits<double>::infinity(),
                               std::optional<double> deadlineX = std::nullopt, std::optional<double> seriesEndX = std::nullopt);
// The same, where the item stands on the page.
std::optional<Placement> place(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm);

// Where each named time bar's label goes: beside its line, on either side, as near the top as
// there's room clear of the other time bars and of whatever stands in the rows there.
QHash<QUuid, QRectF> timeBarLabels(const ChartModel &m, const ChartMetrics &cm);

// `text`'s width on one line, and the height of a line, in `style`'s font.
double textWidth(const QString &text, const TextRender::LabelStyle &style);
double lineHeight(const TextRender::LabelStyle &style);

} // namespace LabelPlacement
