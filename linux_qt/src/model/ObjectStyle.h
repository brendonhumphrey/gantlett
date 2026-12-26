#pragma once

#include "ChartModel.h"

#include <QSet>
#include <optional>

// An object's look without its content, for Copy Style and Paste Style: its fill, opacity,
// text style, size multiplier, an arrow's line weight, a box's outline, fill, and gradient, and
// a schedule item's label position. The
// Mac's ObjectStyle.swift.
struct ObjectStyle {
    ItemKind kind = ItemKind::Task;
    // The fill as the object has it: a palette slot or its kind's theme colour, which a
    // pasted object then follows too, or a custom colour.
    ThemeColor themeColor;
    QColor color;
    double opacity = 1;
    TextStyle text;
    double sizeScale = 1;
    double lineWeight = 2;
    std::optional<BoxGradient> gradient; // a box's, including none
    bool isFilled = true;                // a box's
    std::optional<LabelPosition> labelPosition; // a schedule item's, including Automatic

    static ObjectStyle of(const GanttItem &it);
    // The kinds whose height is a size multiplier rather than rows.
    static bool usesSizeScale(ItemKind k);
    // Puts this style on `it`, as far as its kind has each part: the size multiplier only
    // between kinds that have one, the in-shape alignment only onto a callout or text box.
    void applyTo(GanttItem &it) const;

    bool operator==(const ObjectStyle &) const = default;
};

namespace Styles {

// Pastes `style` onto the items `ids`, then re-resolves colours so a pasted palette slot or
// theme colour takes this chart's theme and rule. Whether anything changed.
bool paste(ChartModel &m, const ObjectStyle &style, const QSet<QUuid> &ids);

// The style Copy Style last took: app-wide, so it carries between tabs and windows, and
// off the system clipboard so it doesn't displace a copied object.
std::optional<ObjectStyle> &copied();

} // namespace Styles
