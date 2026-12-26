#include "GanttItem.h"

#include <algorithm>

GanttItem GanttItem::make(ItemKind kind, const QDate &start, int row)
{
    GanttItem it;
    it.id = QUuid::createUuid();
    it.kind = kind;
    it.name = Kinds::displayName(kind);
    it.start = start;
    it.row = row;
    it.duration = defaultDuration(kind);
    it.color = defaultColor(kind);
    // As the Mac makes them: a callout 160pt wide, a text box or arrow 180 (five days at
    // 100%), each one base height tall.
    if (Kinds::hasPointWidth(kind))
        it.widthPoints = kind == ItemKind::Callout ? 160 : 180;
    // A box: five days by two whole rows, with a 1pt outline and no gradient.
    if (kind == ItemKind::Box) {
        it.heightRows = 2;
        it.lineWeight = 1;
    }
    return it;
}

QColor GanttItem::seededGradientColor(const QColor &fill)
{
    const double r = fill.redF(), g = fill.greenF(), b = fill.blueF();
    if (Themes::luminance(fill) > 0.6)
        return QColor::fromRgbF(float(r * 0.75), float(g * 0.75), float(b * 0.75));
    return QColor::fromRgbF(float(r + (1 - r) * 0.6), float(g + (1 - g) * 0.6), float(b + (1 - b) * 0.6));
}

double GanttItem::baseHeightFactor(ItemKind kind)
{
    switch (kind) {
    case ItemKind::Callout: return 0.6;
    case ItemKind::Text:
    case ItemKind::TextBox: return 0.7;
    default: return 1;
    }
}

QColor GanttItem::defaultColor(ItemKind kind)
{
    // Classic's colour for the kind; a chart's own theme replaces it once the item is on the
    // chart (see ChartModel::resolveThemeColors).
    return ChartTheme::classic().kindColor(kind);
}

int GanttItem::defaultDuration(ItemKind kind)
{
    switch (kind) {
    case ItemKind::Task: return 5;
    case ItemKind::Summary: return 5;
    case ItemKind::Box: return 5;
    case ItemKind::Separator: return 14;
    default: return 0; // point-width kinds and zero-length ones
    }
}

double GanttItem::defaultFontSize() const
{
    // The macOS app's defaultFontSize.
    switch (kind) {
    case ItemKind::Task:
    case ItemKind::TextBox: return 13;
    case ItemKind::Text: return 17;
    default: return 11;
    }
}

QFont::Weight GanttItem::defaultFontWeight() const
{
    return kind == ItemKind::Summary ? QFont::DemiBold : QFont::Normal;
}

QColor GanttItem::defaultTextColor(const ChartTheme &theme) const
{
    switch (kind) {
    case ItemKind::Task:
        if (theme.progressStyle == ProgressStyle::LightenRemaining && percentComplete <= 0)
            return QColor(Themes::kNearBlackLabel);
        return Themes::contrastingLabel(color);
    case ItemKind::Callout:
    case ItemKind::TextBox: return Themes::contrastingLabel(color);
    case ItemKind::Text: return color;
    case ItemKind::TimeBar: return theme.secondaryText.value_or(color.darker(140));
    case ItemKind::Separator: return theme.secondaryText.value_or(color.darker(130));
    default: return theme.secondaryText.value_or(QColor(0x22, 0x22, 0x22));
    }
}

BarLabelInk GanttItem::barLabelInk(const ChartTheme &theme) const
{
    const QColor start = text.textColor ? *text.textColor : defaultTextColor(theme);
    if (kind != ItemKind::Task || text.textColor || theme.progressStyle != ProgressStyle::LightenRemaining)
        return {start, start, 1};
    // Half white over anything is pale enough that near-black always reads better on it than
    // white does.
    return {Themes::contrastingLabel(color), QColor(Themes::kNearBlackLabel), std::clamp(double(percentComplete), 0.0, 1.0)};
}

HAlign GanttItem::effectiveHAlign() const
{
    if (text.hAlign)
        return *text.hAlign;
    return kind == ItemKind::TextBox ? HAlign::Left : HAlign::Center;
}

VAlign GanttItem::effectiveVAlign() const
{
    if (text.vAlign)
        return *text.vAlign;
    return kind == ItemKind::TextBox ? VAlign::Top : VAlign::Middle;
}

QString Dependency::lagSuffix(int lagDays)
{
    if (lagDays == 0)
        return {};
    return (lagDays > 0 ? QStringLiteral("+") : QString()) + QString::number(lagDays) + QStringLiteral("d");
}
