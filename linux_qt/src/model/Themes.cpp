#include "Themes.h"

#include <QJsonArray>
#include <algorithm>
#include <cmath>

namespace {

QColor hex(const char *h) { return QColor(QLatin1Char('#') + QLatin1String(h)); }

QVector<QColor> hexes(std::initializer_list<const char *> list)
{
    QVector<QColor> out;
    for (const char *h : list)
        out.push_back(hex(h));
    return out;
}

QHash<ItemKind, QColor> kinds(const char *task, const char *milestone, const char *summary, const char *text,
                              const char *separator, const char *timeBar, const char *callout, const char *textBox,
                              const char *box, const char *arrow)
{
    return {{ItemKind::Task, hex(task)},         {ItemKind::Milestone, hex(milestone)},
            {ItemKind::Summary, hex(summary)},   {ItemKind::Text, hex(text)},
            {ItemKind::Separator, hex(separator)}, {ItemKind::TimeBar, hex(timeBar)},
            {ItemKind::Callout, hex(callout)},   {ItemKind::TextBox, hex(textBox)},
            {ItemKind::Box, hex(box)},           {ItemKind::Arrow, hex(arrow)}};
}

// The Mac's ItemColor: {red, green, blue, opacity}.
QJsonObject colorJson(const QColor &c)
{
    return QJsonObject{{QStringLiteral("red"), c.redF()},
                       {QStringLiteral("green"), c.greenF()},
                       {QStringLiteral("blue"), c.blueF()},
                       {QStringLiteral("opacity"), c.alphaF()}};
}

std::optional<QColor> colorFromJson(const QJsonValue &v)
{
    if (!v.isObject())
        return std::nullopt;
    const QJsonObject o = v.toObject();
    auto c = [&](const char *k) { return std::clamp(o[QLatin1String(k)].toDouble(0), 0.0, 1.0); };
    return QColor::fromRgbF(c("red"), c("green"), c("blue"), float(std::clamp(o[QStringLiteral("opacity")].toDouble(1), 0.0, 1.0)));
}

ChartTheme makeClassic()
{
    ChartTheme t;
    t.baseID = QStringLiteral("classic");
    t.name = QStringLiteral("Classic");
    t.palette = hexes({"4A90D9", "50B86C", "F5A623", "E0533D", "8E6AC8", "2BB0A8", "E86FA3", "3A3F4B"});
    t.kindColors = kinds("4A90D9", "E0533D", "3A3F4B", "222222", "8A8F98", "F5A623", "FFF3B8", "FFFFFF", "E3ECF7", "555A64");
    return t;
}

QVector<ChartTheme> makeBuiltIn()
{
    ChartTheme presentation;
    presentation.baseID = QStringLiteral("presentation");
    presentation.name = QStringLiteral("Presentation");
    presentation.palette = hexes({"2F6FDE", "2EAD6B", "F29D38", "E5484D", "8B5CF6", "14B8A6", "EC4899", "334155"});
    presentation.kindColors = kinds("2F6FDE", "E5484D", "334155", "1E293B", "94A3B8", "F29D38", "FEF3C7", "FFFFFF", "DBEAFE", "475569");
    presentation.textScale = 1.15;
    presentation.barCorners = BarCorners::Pill;
    presentation.barHeight = 0.85;
    presentation.progressStyle = ProgressStyle::LightenRemaining;
    presentation.milestoneShape = MilestoneStyle::Diamond;
    presentation.summaryStyle = SummaryStyle::ThinBar;
    presentation.linkColor = hex("64748B");
    presentation.linkWidth = 1.75;
    presentation.linkCorners = LinkCorners::Rounded;
    presentation.pageBackground = hex("FFFFFF");
    presentation.gridColor = hex("94A3B8");
    presentation.gridStrength = 0.55;
    presentation.weekendColor = QColor::fromRgbF(0.58f, 0.64f, 0.72f, 0.05f);
    presentation.headerBackground = hex("F1F5F9");
    presentation.headerText = hex("475569");
    presentation.todayLine = hex("E5484D");
    presentation.secondaryText = hex("64748B");
    presentation.statusColors = {hex("2EAD6B"), hex("2F6FDE"), hex("E5484D"), hex("CBD5E1")};

    ChartTheme blueprint;
    blueprint.baseID = QStringLiteral("blueprint");
    blueprint.name = QStringLiteral("Blueprint");
    blueprint.palette = hexes({"4FC3F7", "81C784", "FFD54F", "FF8A65", "BA68C8", "4DD0E1", "F48FB1", "E3F2FD"});
    blueprint.kindColors = kinds("4FC3F7", "FFD54F", "E3F2FD", "E3F2FD", "5C7FA8", "FF8A65", "1C4470", "16365C", "1A3D66", "9CC3F0");
    blueprint.barCorners = BarCorners::Square;
    blueprint.barHeight = 0.8;
    blueprint.milestoneShape = MilestoneStyle::Diamond;
    blueprint.summaryStyle = SummaryStyle::ThinBar;
    blueprint.linkColor = hex("9CC3F0");
    blueprint.linkWidth = 1.25;
    blueprint.pageBackground = hex("0F2A4A");
    blueprint.gridColor = hex("DCEBFF");
    blueprint.gridStrength = 0.9;
    blueprint.weekendColor = QColor::fromRgbF(1, 1, 1, 0.04f);
    blueprint.headerBackground = hex("0B2240");
    blueprint.headerText = hex("C9DCF5");
    blueprint.todayLine = hex("FF6B6B");
    blueprint.secondaryText = hex("9CC3F0");
    blueprint.statusColors = {hex("81C784"), hex("4FC3F7"), hex("FF8A65"), hex("5C7FA8")};

    ChartTheme monochrome;
    monochrome.baseID = QStringLiteral("monochrome");
    monochrome.name = QStringLiteral("Monochrome");
    monochrome.palette = hexes({"5A5A5A", "7A7A7A", "9A9A9A", "BDBDBD", "3A3A3A", "D6D6D6", "1F6FEB", "222222"});
    monochrome.kindColors = kinds("5A5A5A", "1F6FEB", "222222", "222222", "A0A0A0", "1F6FEB", "F2F2F2", "FFFFFF", "EBEBEB", "555555");
    monochrome.barCorners = BarCorners::Square;
    monochrome.progressStyle = ProgressStyle::LightenRemaining;
    monochrome.linkColor = hex("777777");
    monochrome.linkWidth = 1.25;
    monochrome.pageBackground = hex("FFFFFF");
    monochrome.gridColor = hex("8A8A8A");
    monochrome.gridStrength = 0.8;
    monochrome.weekendColor = QColor::fromRgbF(0, 0, 0, 0.035f);
    monochrome.headerBackground = hex("F2F2F2");
    monochrome.headerText = hex("444444");
    monochrome.todayLine = hex("1F6FEB");
    monochrome.secondaryText = hex("666666");
    monochrome.statusColors = {hex("9A9A9A"), hex("5A5A5A"), hex("1F6FEB"), hex("D6D6D6")};

    // The Okabe–Ito palette, with diamond milestones so shape tells a milestone from a bar
    // without relying on colour.
    ChartTheme colorBlind;
    colorBlind.baseID = QStringLiteral("colorBlindSafe");
    colorBlind.name = QStringLiteral("Colour-blind Safe");
    colorBlind.palette = hexes({"0072B2", "E69F00", "009E73", "D55E00", "CC79A7", "56B4E9", "F0E442", "000000"});
    colorBlind.kindColors = kinds("0072B2", "D55E00", "333333", "222222", "999999", "E69F00", "FBF6C8", "FFFFFF", "D7ECF8", "555555");
    colorBlind.milestoneShape = MilestoneStyle::Diamond;
    colorBlind.pageBackground = hex("FFFFFF");
    colorBlind.todayLine = hex("D55E00");
    colorBlind.statusColors = {hex("009E73"), hex("0072B2"), hex("D55E00"), hex("BBBBBB")};

    return {makeClassic(), presentation, blueprint, monochrome, colorBlind};
}

QString lettersOnly(const QString &s)
{
    QString out;
    for (const QChar c : s)
        if (c.isLetter())
            out += c.toLower();
    return out;
}

} // namespace

// ---------------------------------------------------------------------------------------
// ThemeColor

ThemeColor ThemeColor::fromKey(const QString &key)
{
    if (key == QLatin1String("kind"))
        return kindDefault();
    if (key.startsWith(QLatin1String("palette"))) {
        bool ok = false;
        const int slot = key.mid(7).toInt(&ok);
        if (ok && slot >= 1 && slot <= ChartTheme::kPaletteSize)
            return palette(slot - 1);
    }
    return custom();
}

QString ThemeColor::key() const
{
    switch (source) {
    case Source::KindDefault: return QStringLiteral("kind");
    case Source::Palette: return QStringLiteral("palette%1").arg(slot + 1);
    case Source::Custom: return QStringLiteral("custom");
    }
    return QStringLiteral("custom");
}

// ---------------------------------------------------------------------------------------
// ChartTheme

std::optional<QColor> ChartTheme::color(const ThemeColor &ref, ItemKind kind) const
{
    switch (ref.source) {
    case ThemeColor::Source::KindDefault: return kindColor(kind);
    case ThemeColor::Source::Palette:
        return ref.slot >= 0 && ref.slot < palette.size() ? std::optional(palette[ref.slot]) : std::nullopt;
    case ThemeColor::Source::Custom: return std::nullopt;
    }
    return std::nullopt;
}

const ChartTheme &ChartTheme::classic()
{
    static const ChartTheme theme = makeClassic();
    return theme;
}

const QVector<ChartTheme> &ChartTheme::builtIn()
{
    static const QVector<ChartTheme> themes = makeBuiltIn();
    return themes;
}

std::optional<ChartTheme> ChartTheme::builtIn(const QString &name)
{
    const QString key = lettersOnly(name);
    for (const ChartTheme &t : builtIn())
        if (t.baseID.toLower() == key || lettersOnly(t.name) == key)
            return t;
    return std::nullopt;
}

namespace Themes {

QString key(BarCorners v)
{
    switch (v) {
    case BarCorners::Square: return QStringLiteral("square");
    case BarCorners::Rounded: return QStringLiteral("rounded");
    case BarCorners::Pill: return QStringLiteral("pill");
    }
    return {};
}
QString key(ProgressStyle v) { return v == ProgressStyle::DarkenDone ? QStringLiteral("darkenDone") : QStringLiteral("lightenRemaining"); }
QString key(MilestoneStyle v) { return v == MilestoneStyle::Triangle ? QStringLiteral("triangle") : QStringLiteral("diamond"); }
QString key(SummaryStyle v) { return v == SummaryStyle::Bracket ? QStringLiteral("bracket") : QStringLiteral("thinBar"); }
QString key(LinkCorners v) { return v == LinkCorners::Square ? QStringLiteral("square") : QStringLiteral("rounded"); }

QString displayName(BarCorners v)
{
    const QString k = key(v);
    return k.left(1).toUpper() + k.mid(1);
}
QString displayName(ProgressStyle v) { return v == ProgressStyle::DarkenDone ? QStringLiteral("Darken Done") : QStringLiteral("Lighten Remaining"); }
QString displayName(MilestoneStyle v) { return v == MilestoneStyle::Triangle ? QStringLiteral("Triangle") : QStringLiteral("Diamond"); }
QString displayName(SummaryStyle v) { return v == SummaryStyle::Bracket ? QStringLiteral("Bracket") : QStringLiteral("Thin Bar"); }
QString displayName(LinkCorners v) { return v == LinkCorners::Square ? QStringLiteral("Square") : QStringLiteral("Rounded"); }

template <typename T> std::optional<T> fromKeyAmong(const QString &raw, std::initializer_list<T> values)
{
    const QString k = lettersOnly(raw);
    for (T v : values)
        if (key(v).toLower() == k)
            return v;
    return std::nullopt;
}

template <> std::optional<BarCorners> fromKey(const QString &k)
{
    return fromKeyAmong(k, {BarCorners::Square, BarCorners::Rounded, BarCorners::Pill});
}
template <> std::optional<ProgressStyle> fromKey(const QString &k)
{
    return fromKeyAmong(k, {ProgressStyle::DarkenDone, ProgressStyle::LightenRemaining});
}
template <> std::optional<MilestoneStyle> fromKey(const QString &k)
{
    return fromKeyAmong(k, {MilestoneStyle::Triangle, MilestoneStyle::Diamond});
}
template <> std::optional<SummaryStyle> fromKey(const QString &k)
{
    return fromKeyAmong(k, {SummaryStyle::Bracket, SummaryStyle::ThinBar});
}
template <> std::optional<LinkCorners> fromKey(const QString &k)
{
    return fromKeyAmong(k, {LinkCorners::Square, LinkCorners::Rounded});
}

bool matchesRgb(const QColor &a, const QColor &b, double tolerance)
{
    return std::abs(a.redF() - b.redF()) <= tolerance && std::abs(a.greenF() - b.greenF()) <= tolerance
        && std::abs(a.blueF() - b.blueF()) <= tolerance;
}

double luminance(const QColor &c) { return 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF(); }

QColor mixed(const QColor &c, const QColor &other, double share)
{
    return QColor::fromRgbF(float(c.redF() * share + other.redF() * (1 - share)),
                            float(c.greenF() * share + other.greenF() * (1 - share)),
                            float(c.blueF() * share + other.blueF() * (1 - share)), c.alphaF());
}

QColor contrastingLabel(const QColor &fill) { return luminance(fill) > 0.6 ? QColor(kNearBlackLabel) : QColor(Qt::white); }

QColor pageInk(const ChartTheme &theme)
{
    return theme.pageBackground ? contrastingLabel(*theme.pageBackground) : QColor(0x1D, 0x1D, 0x1F);
}

QColor pageSecondary(const ChartTheme &theme) { return theme.secondaryText.value_or(QColor(0x6E, 0x6E, 0x73)); }

QColor boxBorder(const QColor &fill)
{
    if (luminance(fill) > 0.94)
        return QColor(0x9A, 0x9F, 0xA8);
    return QColor::fromRgbF(float(fill.redF() * 0.72), float(fill.greenF() * 0.72), float(fill.blueF() * 0.72));
}

bool followedDefaultBeforeThemes(const QColor &color, ItemKind kind)
{
    // SwiftUI's .blue as it resolved, light and dark, on the macOS releases the Mac app has
    // run on: the Mac lists the same four.
    static const QVector<QColor> macBlues = hexes({"007AFF", "0A84FF", "0088FF", "0091FF"});
    for (const QColor &blue : macBlues)
        if (matchesRgb(color, blue))
            return true;
    return matchesRgb(color, ChartTheme::classic().kindColor(kind));
}

double barRadius(BarCorners corners, double height)
{
    switch (corners) {
    case BarCorners::Square: return 1;
    case BarCorners::Rounded: return std::min(6.0, height / 2);
    case BarCorners::Pill: return height / 2;
    }
    return 1;
}

QVector<QPointF> milestone(MilestoneStyle style, const QRectF &r)
{
    if (style == MilestoneStyle::Triangle)
        return {QPointF(r.center().x(), r.bottom()), r.topLeft(), r.topRight()};
    return {QPointF(r.center().x(), r.top()), QPointF(r.right(), r.center().y()), QPointF(r.center().x(), r.bottom()),
            QPointF(r.left(), r.center().y())};
}

QVector<QPointF> summary(SummaryStyle style, const QRectF &r)
{
    if (style == SummaryStyle::Bracket) {
        const double capHeight = std::min(r.height() * 0.6, 10.0);
        const double capWidth = std::min(r.width() * 0.3, 10.0);
        const double barBottom = r.top() + r.height() - capHeight;
        return {r.topLeft(),
                r.topRight(),
                QPointF(r.right(), barBottom),
                QPointF(r.right() - capWidth, r.bottom()),
                QPointF(r.right() - capWidth, barBottom),
                QPointF(r.left() + capWidth, barBottom),
                QPointF(r.left() + capWidth, r.bottom()),
                QPointF(r.left(), barBottom)};
    }
    // A thin rule across the span, with short ticks down at each end so it still reads as
    // enclosing what's beneath it.
    const double thickness = std::max(2.0, r.height() * 0.3);
    const double tick = std::min(std::max(2.0, thickness * 0.8), r.width() / 4);
    const double top = r.center().y() - thickness / 2;
    return {QPointF(r.left(), top),
            QPointF(r.right(), top),
            r.bottomRight(),
            QPointF(r.right() - tick, r.bottom()),
            QPointF(r.right() - tick, top + thickness),
            QPointF(r.left() + tick, top + thickness),
            QPointF(r.left() + tick, r.bottom()),
            r.bottomLeft()};
}

} // namespace Themes

// ---------------------------------------------------------------------------------------
// File format: the Mac's keys, read leniently. Whatever a file leaves out, or names in a
// way this build doesn't know, is taken from Classic rather than refusing the chart.

ChartTheme ChartTheme::fromJson(const QJsonObject &o)
{
    ChartTheme t = classic();
    t.baseID = o[QStringLiteral("baseID")].toString(t.baseID);
    t.name = o[QStringLiteral("name")].toString(t.name);
    t.isModified = o[QStringLiteral("isModified")].toBool(false);
    if (const QUuid id(o[QStringLiteral("savedID")].toString()); !id.isNull())
        t.savedID = id;
    // A kind the file doesn't name (one added since it was saved, like the box) takes its
    // built-in base's colour rather than Classic's.
    if (const auto base = builtIn(t.baseID))
        t.kindColors = base->kindColors;
    const QJsonArray palette = o[QStringLiteral("palette")].toArray();
    for (int i = 0; i < std::min<int>(palette.size(), kPaletteSize); ++i)
        if (const auto c = colorFromJson(palette[i]))
            t.palette[i] = *c;
    const QJsonObject kindObject = o[QStringLiteral("kindColors")].toObject();
    for (auto it = kindObject.begin(); it != kindObject.end(); ++it)
        if (const auto kind = Kinds::fromKey(it.key()))
            if (const auto c = colorFromJson(it.value()))
                t.kindColors[*kind] = *c;
    if (o.contains(QStringLiteral("fontFamily")))
        t.fontFamily = o[QStringLiteral("fontFamily")].toString();
    t.textScale = std::clamp(o[QStringLiteral("textScale")].toDouble(1), 0.5, 2.0);
    if (const auto v = Themes::fromKey<BarCorners>(o[QStringLiteral("barCorners")].toString())) t.barCorners = *v;
    t.barHeight = std::clamp(o[QStringLiteral("barHeight")].toDouble(1), 0.4, 1.0);
    if (const auto v = Themes::fromKey<ProgressStyle>(o[QStringLiteral("progressStyle")].toString())) t.progressStyle = *v;
    if (const auto v = Themes::fromKey<MilestoneStyle>(o[QStringLiteral("milestoneShape")].toString())) t.milestoneShape = *v;
    if (const auto v = Themes::fromKey<SummaryStyle>(o[QStringLiteral("summaryStyle")].toString())) t.summaryStyle = *v;
    t.linkColor = colorFromJson(o[QStringLiteral("linkColor")]);
    t.linkWidth = std::clamp(o[QStringLiteral("linkWidth")].toDouble(t.linkWidth), 0.5, 4.0);
    if (const auto v = Themes::fromKey<LinkCorners>(o[QStringLiteral("linkCorners")].toString())) t.linkCorners = *v;
    t.pageBackground = colorFromJson(o[QStringLiteral("pageBackground")]);
    t.gridColor = colorFromJson(o[QStringLiteral("gridColor")]);
    t.gridStrength = std::clamp(o[QStringLiteral("gridStrength")].toDouble(1), 0.0, 2.0);
    t.weekendColor = colorFromJson(o[QStringLiteral("weekendColor")]);
    t.headerBackground = colorFromJson(o[QStringLiteral("headerBackground")]);
    t.headerText = colorFromJson(o[QStringLiteral("headerText")]);
    t.todayLine = colorFromJson(o[QStringLiteral("todayLine")]);
    t.secondaryText = colorFromJson(o[QStringLiteral("secondaryText")]);
    const QJsonObject status = o[QStringLiteral("statusColors")].toObject();
    if (const auto c = colorFromJson(status[QStringLiteral("complete")])) t.statusColors.complete = *c;
    if (const auto c = colorFromJson(status[QStringLiteral("onTrack")])) t.statusColors.onTrack = *c;
    if (const auto c = colorFromJson(status[QStringLiteral("behind")])) t.statusColors.behind = *c;
    if (const auto c = colorFromJson(status[QStringLiteral("notStarted")])) t.statusColors.notStarted = *c;
    return t;
}

QJsonObject ChartTheme::toJson() const
{
    QJsonObject o;
    o[QStringLiteral("baseID")] = baseID;
    o[QStringLiteral("name")] = name;
    if (isModified)
        o[QStringLiteral("isModified")] = true;
    if (savedID)
        o[QStringLiteral("savedID")] = savedID->toString(QUuid::WithoutBraces).toUpper();
    QJsonArray paletteArray;
    for (const QColor &c : palette)
        paletteArray.append(colorJson(c));
    o[QStringLiteral("palette")] = paletteArray;
    QJsonObject kindObject;
    for (auto it = kindColors.begin(); it != kindColors.end(); ++it)
        kindObject[Kinds::key(it.key())] = colorJson(it.value());
    o[QStringLiteral("kindColors")] = kindObject;
    if (fontFamily)
        o[QStringLiteral("fontFamily")] = *fontFamily;
    o[QStringLiteral("textScale")] = textScale;
    o[QStringLiteral("barCorners")] = Themes::key(barCorners);
    o[QStringLiteral("barHeight")] = barHeight;
    o[QStringLiteral("progressStyle")] = Themes::key(progressStyle);
    o[QStringLiteral("milestoneShape")] = Themes::key(milestoneShape);
    o[QStringLiteral("summaryStyle")] = Themes::key(summaryStyle);
    if (linkColor) o[QStringLiteral("linkColor")] = colorJson(*linkColor);
    o[QStringLiteral("linkWidth")] = linkWidth;
    o[QStringLiteral("linkCorners")] = Themes::key(linkCorners);
    if (pageBackground) o[QStringLiteral("pageBackground")] = colorJson(*pageBackground);
    if (gridColor) o[QStringLiteral("gridColor")] = colorJson(*gridColor);
    o[QStringLiteral("gridStrength")] = gridStrength;
    if (weekendColor) o[QStringLiteral("weekendColor")] = colorJson(*weekendColor);
    if (headerBackground) o[QStringLiteral("headerBackground")] = colorJson(*headerBackground);
    if (headerText) o[QStringLiteral("headerText")] = colorJson(*headerText);
    if (todayLine) o[QStringLiteral("todayLine")] = colorJson(*todayLine);
    if (secondaryText) o[QStringLiteral("secondaryText")] = colorJson(*secondaryText);
    o[QStringLiteral("statusColors")] = QJsonObject{{QStringLiteral("complete"), colorJson(statusColors.complete)},
                                                    {QStringLiteral("onTrack"), colorJson(statusColors.onTrack)},
                                                    {QStringLiteral("behind"), colorJson(statusColors.behind)},
                                                    {QStringLiteral("notStarted"), colorJson(statusColors.notStarted)}};
    return o;
}
