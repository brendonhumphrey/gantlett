#include "ObjectStyle.h"

ObjectStyle ObjectStyle::of(const GanttItem &it)
{
    ObjectStyle s;
    s.kind = it.kind;
    s.themeColor = it.themeColor;
    s.color = it.color;
    s.opacity = it.opacity;
    s.text = it.text;
    s.sizeScale = it.sizeScale;
    s.lineWeight = it.lineWeight;
    s.gradient = it.gradient;
    s.isFilled = it.isFilled;
    s.labelPosition = it.labelPosition;
    return s;
}

bool ObjectStyle::usesSizeScale(ItemKind k)
{
    return k == ItemKind::Task || k == ItemKind::Milestone || k == ItemKind::Summary || k == ItemKind::Separator;
}

void ObjectStyle::applyTo(GanttItem &it) const
{
    it.themeColor = themeColor;
    it.color = color;
    it.opacity = opacity;
    const auto hAlign = it.text.hAlign;
    const auto vAlign = it.text.vAlign;
    it.text = text;
    if (it.kind != ItemKind::Callout && it.kind != ItemKind::TextBox) {
        it.text.hAlign = hAlign;
        it.text.vAlign = vAlign;
    }
    if (usesSizeScale(kind) && usesSizeScale(it.kind))
        it.sizeScale = sizeScale;
    if (kind == ItemKind::Arrow && it.kind == ItemKind::Arrow)
        it.lineWeight = lineWeight;
    // A box's outline weight, gradient (or its having none), and fill go only to another box.
    if (kind == ItemKind::Box && it.kind == ItemKind::Box) {
        it.lineWeight = lineWeight;
        it.gradient = gradient;
        it.isFilled = isFilled;
    }
    // Where a label goes is how an item looks, between the kinds whose labels are placed.
    if (Kinds::isSchedule(kind) && Kinds::isSchedule(it.kind))
        it.labelPosition = labelPosition;
}

namespace Styles {

bool paste(ChartModel &m, const ObjectStyle &style, const QSet<QUuid> &ids)
{
    const QVector<GanttItem> before = m.items;
    for (GanttItem &it : m.items)
        if (ids.contains(it.id))
            style.applyTo(it);
    m.resolveThemeColors();
    return !(m.items == before);
}

std::optional<ObjectStyle> &copied()
{
    static std::optional<ObjectStyle> style;
    return style;
}

} // namespace Styles
