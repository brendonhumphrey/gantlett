#include "MarkerRender.h"

#include <QFontMetricsF>

#include "TextRender.h"

#include <QPainter>
#include <cmath>

namespace MarkerRender {

namespace {

constexpr double kGlyphBox = 16;
constexpr double kGlyphStroke = 1.8;

// The Mac's MarkerGlyphGeometry.parts: polygons are filled, polylines stroked.
struct Part {
    enum Kind { Polygon, Polyline, Circle } kind;
    QVector<QPointF> points;
    QPointF center;
    double radius = 0;
    bool filled = false;
};

QVector<Part> parts(MarkerGlyph glyph)
{
    auto poly = [](std::initializer_list<QPointF> pts) { return Part{Part::Polygon, QVector<QPointF>(pts), {}, 0, true}; };
    auto line = [](std::initializer_list<QPointF> pts) { return Part{Part::Polyline, QVector<QPointF>(pts), {}, 0, false}; };
    auto circle = [](QPointF c, double r, bool filled) { return Part{Part::Circle, {}, c, r, filled}; };
    switch (glyph) {
    case MarkerGlyph::Flag: return {line({{4, 2}, {4, 14}}), poly({{4, 2.5}, {13, 5}, {4, 8.5}})};
    case MarkerGlyph::Warning:
        return {line({{8, 2}, {14.5, 13.5}, {1.5, 13.5}, {8, 2}}), line({{8, 6}, {8, 9.5}}), circle({8, 11.6}, 0.9, true)};
    case MarkerGlyph::Bolt: return {poly({{9.5, 1}, {3, 9}, {7.5, 9}, {6, 15}, {13, 6.5}, {8.5, 6.5}, {10.5, 1}})};
    case MarkerGlyph::Star: {
        Part star{Part::Polygon, {}, {}, 0, true};
        for (int i = 0; i < 10; ++i) {
            const double angle = -M_PI / 2 + i * M_PI / 5;
            const double r = i % 2 == 0 ? 7 : 3;
            star.points << QPointF(8 + r * std::cos(angle), 8.5 + r * std::sin(angle));
        }
        return {star};
    }
    case MarkerGlyph::Beaker: return {poly({{6, 2}, {10, 2}, {10, 6.5}, {14, 14}, {2, 14}, {6, 6.5}})};
    case MarkerGlyph::Clock: return {circle({8, 8}, 6, false), line({{8, 4.5}, {8, 8}, {11, 9.5}})};
    case MarkerGlyph::Check: return {line({{3, 8.5}, {6.5, 12}, {13, 4}})};
    case MarkerGlyph::Cross: return {line({{4, 4}, {12, 12}}), line({{12, 4}, {4, 12}})};
    case MarkerGlyph::Question:
        return {line({{5, 5.5}, {5.6, 3.6}, {8, 2.6}, {10.4, 3.6}, {11, 5.5}, {10, 7.2}, {8, 8.4}, {8, 10.5}}),
                circle({8, 13.2}, 1, true)};
    case MarkerGlyph::Hourglass: return {poly({{4, 2}, {12, 2}, {8, 8}, {12, 14}, {4, 14}, {8, 8}})};
    case MarkerGlyph::Diamond: return {poly({{8, 2}, {14, 8}, {8, 14}, {2, 8}})};
    case MarkerGlyph::Dot: return {circle({8, 8}, 4, true)};
    }
    return {};
}

} // namespace

QString ChipLayout::overflowLabel() const
{
    return shown.isEmpty() ? QString::number(overflow) : QStringLiteral("+%1").arg(overflow);
}

QVector<QRectF> ChipLayout::slotRects(const QRectF &frame) const
{
    QVector<QRectF> out;
    const double y = frame.center().y() - size / 2;
    const double start = inside ? frame.left() + kInset : frame.right() + kInset;
    for (int i = 0; i < slotCount(); ++i)
        out.push_back(QRectF(start + i * (size + kSpacing), y, size, size));
    return out;
}

ChipLayout chipLayout(const QVector<AppliedMarker> &markers, ItemKind kind, const QSizeF &barSize)
{
    ChipLayout c;
    c.inside = kind == ItemKind::Task;
    c.size = std::min(barSize.height() - (c.inside ? 6 : 0), 16.0);
    if (markers.isEmpty() || !Markers::canCarry(kind) || c.size < ChipLayout::kMinimumSize)
        return c;
    // Inside a task, up to half the bar (the badges take the other half); outside, only the cap.
    const int fits = c.inside ? int(std::max(0.0, barSize.width() / 2 - ChipLayout::kInset) / (c.size + ChipLayout::kSpacing))
                              : ChipLayout::kMaxVisible;
    const int visible = std::max(0, std::min<int>({fits, ChipLayout::kMaxVisible, int(markers.size())}));
    if (visible == 0)
        return c;
    if (visible < markers.size()) {
        c.shown = markers.mid(0, visible - 1);
        c.overflow = int(markers.size() - c.shown.size());
    } else {
        c.shown = markers;
    }
    c.stripWidth = c.slotCount() * (c.size + ChipLayout::kSpacing) + ChipLayout::kInset;
    return c;
}

GlyphPaths glyphPaths(MarkerGlyph glyph, const QRectF &rect)
{
    const double scale = rect.width() / kGlyphBox;
    auto t = [&](const QPointF &q) { return QPointF(rect.left() + q.x() * scale, rect.top() + q.y() * scale); };
    GlyphPaths out;
    out.strokeWidth = kGlyphStroke * scale;
    for (const Part &part : parts(glyph)) {
        switch (part.kind) {
        case Part::Polygon: {
            QPolygonF poly;
            for (const QPointF &q : part.points)
                poly << t(q);
            out.fill.addPolygon(poly);
            out.fill.closeSubpath();
            break;
        }
        case Part::Polyline: {
            out.stroke.moveTo(t(part.points.first()));
            for (int i = 1; i < part.points.size(); ++i)
                out.stroke.lineTo(t(part.points[i]));
            break;
        }
        case Part::Circle: {
            const QPointF c = t(part.center);
            const double r = part.radius * scale;
            (part.filled ? out.fill : out.stroke).addEllipse(c, r, r);
            break;
        }
        }
    }
    return out;
}

double chipRadius(double size) { return size * 0.25; }

ChipLook chipLook(const AppliedMarker &marker, const QRectF &chip)
{
    const double intensity = marker.definition.intensity(marker.value);
    ChipLook look;
    look.radius = chipRadius(chip.width());
    look.fillOpacity = 0.2 + 0.8 * intensity;
    look.glyphInk = intensity >= 0.5 ? QColor(Qt::white) : marker.definition.color;
    look.glyphRect = chip.adjusted(chip.width() * 0.14, chip.height() * 0.14, -chip.width() * 0.14, -chip.height() * 0.14);
    if (marker.value.setBy == MarkerSetter::Assistant) {
        const double r = chip.width() * 0.28;
        const QPointF c(chip.right() - r * 0.35, chip.top() + r * 0.35);
        for (int i = 0; i < 8; ++i) {
            const double angle = i * M_PI / 4;
            const double rr = i % 2 == 0 ? r : r * 0.35;
            look.sparkle << QPointF(c.x() + rr * std::cos(angle), c.y() + rr * std::sin(angle));
        }
    }
    return look;
}

void paintChip(QPainter &p, const AppliedMarker &marker, const QRectF &chip)
{
    const ChipLook look = chipLook(marker, chip);
    const QColor color = marker.definition.color;
    const double radius = look.radius;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawRoundedRect(chip, radius, radius);
    QColor fill = color;
    fill.setAlphaF(look.fillOpacity);
    p.setBrush(fill);
    p.drawRoundedRect(chip, radius, radius);
    p.setPen(QPen(color, 0.5));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(chip.adjusted(0.25, 0.25, -0.25, -0.25), radius, radius);

    const GlyphPaths g = glyphPaths(marker.definition.glyph, look.glyphRect);
    p.setPen(Qt::NoPen);
    p.setBrush(look.glyphInk);
    p.drawPath(g.fill);
    QPen stroke(look.glyphInk, g.strokeWidth);
    stroke.setCapStyle(Qt::RoundCap);
    stroke.setJoinStyle(Qt::RoundJoin);
    p.setPen(stroke);
    p.setBrush(Qt::NoBrush);
    p.drawPath(g.stroke);

    if (!look.sparkle.isEmpty()) {
        p.setPen(QPen(Qt::white, 0.5));
        p.setBrush(kSparkle);
        p.drawPolygon(look.sparkle);
    }
    p.restore();
}

void paintChips(QPainter &p, const ChipLayout &layout, const QRectF &frame)
{
    if (layout.isEmpty())
        return;
    const QVector<QRectF> rects = layout.slotRects(frame);
    for (int i = 0; i < layout.shown.size(); ++i)
        paintChip(p, layout.shown[i], rects[i]);
    if (layout.overflow > 0) {
        const QRectF chip = rects.last();
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(kCounterFill);
        p.drawRoundedRect(chip, chipRadius(chip.width()), chipRadius(chip.width()));
        QFont font = p.font();
        TextRender::setPixelSizeF(font, chip.height() * kCounterText, p.device());
        font.setWeight(QFont::DemiBold);
        p.setFont(font);
        p.setPen(kCounterInk);
        p.drawText(chip, Qt::AlignCenter, layout.overflowLabel());
        p.restore();
    }
}

double legendHeight(const ChartModel &m)
{
    // A line per marker in use, and one for the colour rule when it needs a key.
    const qsizetype count = (m.showsMarkers ? m.markersInUse().size() : 0) + (ColorRules::legend(m) ? 1 : 0);
    return count == 0 ? 0 : kLegendTitleHeight + count * kLegendLineHeight + kLegendBottomPadding;
}

QString legendText(const MarkerDefinition &d)
{
    QString text = d.name;
    if (d.kind == MarkerKind::Level)
        text += QStringLiteral(" (") + d.levels.join(QStringLiteral(" · ")) + QLatin1Char(')');
    if (!d.description.isEmpty())
        text += QStringLiteral(" — ") + d.description;
    return text;
}

std::optional<LegendLayout> legendLayout(const ChartModel &m, const ChartMetrics &cm, const QFont &base, const QPaintDevice *device)
{
    if (cm.markerLegendHeight <= 0)
        return std::nullopt;
    const QVector<MarkerDefinition> used = m.showsMarkers ? m.markersInUse() : QVector<MarkerDefinition>();
    const std::optional<ColorRules::Legend> rule = ColorRules::legend(m);
    LegendLayout l;
    l.band = QRectF(0, cm.markerLegendTop(), cm.width(), cm.markerLegendHeight);
    l.ink = m.theme.pageBackground ? Themes::contrastingLabel(*m.theme.pageBackground) : QColor(60, 60, 60);
    QFont font = base;
    TextRender::setPixelSizeF(font, kLegendFontSize, device);
    QFont bold = font;
    bold.setWeight(QFont::DemiBold);
    const double x = l.band.left() + 12;
    l.texts << LegendLayout::Text{{x, l.band.top() + kLegendTitleHeight / 2}, rule ? QStringLiteral("Legend") : QStringLiteral("Markers"), true};
    int first = 0;
    if (rule) {
        // The colour rule's line, above the markers: its name, then a swatch and label per
        // colour, as the Mac's MarkerLegendLayout lays it out.
        const double mid = l.band.top() + kLegendTitleHeight + 0.5 * kLegendLineHeight;
        const QString heading = QStringLiteral("Colour by %1:").arg(rule->title.toLower());
        l.texts << LegendLayout::Text{{x, mid}, heading, true};
        double entryX = x + QFontMetricsF(bold, device).horizontalAdvance(heading) + 10;
        const QFontMetricsF fm(font, device);
        for (const ColorRules::LegendEntry &e : rule->entries) {
            const QRectF swatch(entryX, mid - kLegendChipSize / 2, kLegendChipSize, kLegendChipSize);
            l.swatches << LegendLayout::Swatch{swatch, e.color, e.label};
            l.texts << LegendLayout::Text{{swatch.right() + 5, mid}, e.label};
            entryX = swatch.right() + 5 + fm.horizontalAdvance(e.label) + 14;
        }
        first = 1;
    }
    for (int i = 0; i < used.size(); ++i) {
        const MarkerDefinition &d = used[i];
        const double mid = l.band.top() + kLegendTitleHeight + (i + first + 0.5) * kLegendLineHeight;
        MarkerValue strongest;
        strongest.markerID = d.id;
        if (d.kind == MarkerKind::Level)
            strongest.level = int(d.levels.size()) - 1;
        l.chips << LegendLayout::Chip{QRectF(x, mid - kLegendChipSize / 2, kLegendChipSize, kLegendChipSize), {d, strongest}};
        l.texts << LegendLayout::Text{{x + kLegendChipSize + 6, mid}, legendText(d)};
    }
    return l;
}

void paintLegend(QPainter &p, const ChartModel &m, const ChartMetrics &cm)
{
    const auto l = legendLayout(m, cm, p.font(), p.device());
    if (!l)
        return;
    p.save();
    // Over the grid's day lines, which would otherwise run through the text.
    p.fillRect(l->band, m.theme.pageBackground.value_or(Qt::white));
    p.setPen(QPen(kLegendEdge, 1));
    p.drawLine(l->band.topLeft(), l->band.topRight());
    for (const LegendLayout::Swatch &s : l->swatches) {
        p.setPen(QPen(Themes::boxBorder(s.color), 0.5));
        p.setBrush(s.color);
        p.drawRoundedRect(s.rect, 3, 3);
    }
    for (const LegendLayout::Chip &c : l->chips)
        paintChip(p, c.marker, c.rect);
    QFont font = p.font();
    TextRender::setPixelSizeF(font, kLegendFontSize, p.device());
    QFont bold = font;
    bold.setWeight(QFont::DemiBold);
    p.setPen(l->ink);
    for (const LegendLayout::Text &t : l->texts) {
        p.setFont(t.bold ? bold : font);
        p.drawText(QRectF(t.at.x(), t.at.y() - kLegendTitleHeight / 2, l->band.width(), kLegendTitleHeight),
                   Qt::AlignLeft | Qt::AlignVCenter, t.text);
    }
    p.restore();
}

} // namespace MarkerRender
