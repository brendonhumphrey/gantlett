#include <algorithm>
#include "ResourceGraph.h"

#include "TextRender.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

namespace ResourceGraph {

namespace {

QColor alpha(QColor c, double a)
{
    c.setAlphaF(a);
    return c;
}

} // namespace

Geometry::Geometry(const ChartMetrics &cm, const ResourceUtilization &u)
{
    band = QRectF(0, cm.chartBottom(), cm.width(), cm.resourceGraphHeight);
    plot = QRectF(0, band.top() + kTitleHeight + kTopInset, band.width(),
                  std::max(1.0, band.height() - kTitleHeight - kTopInset - kBottomInset));
    axisMaximum = u.axisMaximum();
    gridStep = u.gridStep();
}

double Geometry::y(double value) const
{
    if (axisMaximum <= 0)
        return plot.bottom();
    return plot.bottom() - plot.height() * std::clamp(value / axisMaximum, 0.0, 1.0);
}

QVector<double> Geometry::gridValues() const
{
    QVector<double> out;
    if (gridStep <= 0 || axisMaximum <= 0)
        return out;
    const int count = std::max(1, int(std::lround(axisMaximum / gridStep)));
    for (int i = 1; i <= count; ++i)
        out.push_back(i * gridStep);
    return out;
}

QRectF Geometry::columnRect(int day, const ChartMetrics &cm) const
{
    // On the chart's axis: a hidden weekend's column has no width, and is never drawn.
    const double inset = cm.dayWidth >= kMinimumColumnWidthForGap ? std::min(1.5, cm.dayWidth * 0.12) : 0;
    const double x0 = cm.xForDate(cm.origin.addDays(day));
    return QRectF(x0 + inset, plot.top(), std::max(0.5, cm.dayWidth - inset * 2), plot.height());
}

QRectF Geometry::segmentRect(int day, double lower, double upper, const ChartMetrics &cm) const
{
    const QRectF column = columnRect(day, cm);
    const double top = y(upper), bottom = y(lower);
    return QRectF(column.left(), top, column.width(), std::max(0.5, bottom - top));
}

Look::Look(const ChartTheme &theme)
    : grid(theme.gridColor.value_or(QColor(0x8E, 0x8E, 0x93)))
    , strength(theme.gridStrength)
    , ink(Themes::pageSecondary(theme))
    , panel(theme.pageBackground.value_or(Qt::white))
{
    panel.setAlpha(191);
}

QColor Look::line(double opacity) const { return alpha(grid, std::clamp(opacity * strength, 0.0, 1.0)); }

QFont labelFont(const QFont &base, bool semibold, const QPaintDevice *device)
{
    QFont f = base;
    TextRender::setPixelSizeF(f, Geometry::kLabelFontSize, device);
    f.setWeight(semibold ? QFont::DemiBold : QFont::Normal);
    f.setItalic(false);
    return f;
}

Strip strip(const Geometry &g, const ResourceUtilization &u, const Look &look, const QFont &base, const QPaintDevice *device)
{
    Strip out;
    const QFontMetricsF regular(labelFont(base, false, device)), semibold(labelFont(base, true, device));
    const double y = g.band.top() + Geometry::kTitleHeight / 2, left = g.band.left() + 6;
    const QString title = QStringLiteral("Resource Utilisation (%1)").arg(ResourceUtilization::axisTitle(u.unit));
    out.texts << Strip::Text{{left, y}, title, true, look.ink};
    if (u.isEmpty()) {
        out.texts << Strip::Text{{left, g.plot.center().y()}, QStringLiteral("No resources allocated"), false, alpha(look.ink, kEmptyOpacity)};
        return out;
    }
    double x = left + semibold.horizontalAdvance(title) + 10;
    out.texts << Strip::Text{{x, y}, u.peakSummary(), false, u.hasOverAllocation() ? kOverAllocation : look.ink};
    x += regular.horizontalAdvance(u.peakSummary()) + 12;
    // Dropping whoever doesn't fit rather than running off the page.
    constexpr double chip = 6;
    for (const ResourceUtilization::LegendEntry &e : u.legend) {
        const double w = chip + 3 + regular.horizontalAdvance(e.name);
        if (x + w > g.band.right() - 4)
            break;
        out.chips << Strip::Chip{QRectF(x, y - chip / 2, chip, chip), e.color, e.name};
        out.texts << Strip::Text{{x + chip + 3, y}, e.name, false, look.ink};
        x += w + 9;
    }
    return out;
}

QVector<QLineF> hatchLines(const QRectF &rect, double spacing)
{
    QVector<QLineF> out;
    if (rect.width() <= 0 || rect.height() <= 0)
        return out;
    for (double offset = rect.left() - rect.height(); offset <= rect.right(); offset += spacing) {
        const double x0 = std::max(rect.left(), offset);
        const double x1 = std::min(rect.right(), offset + rect.height());
        if (x1 > x0)
            out << QLineF(x0, rect.bottom() - (x0 - offset), x1, rect.bottom() - (x1 - offset));
    }
    return out;
}

QVector<QLineF> capacityLevels(const Geometry &g, const ResourceUtilization &u, const ChartMetrics &cm)
{
    QVector<QLineF> out;
    if (u.peakCapacity() <= 0)
        return out;
    for (int day = 0; day < u.days.size(); ++day) {
        if (!cm.isVisible(cm.origin.addDays(day)))
            continue;
        const double y = g.y(u.days[day].capacity), x = cm.xForDate(cm.origin.addDays(day));
        out << QLineF(x, y, x + cm.dayWidth, y);
    }
    return out;
}

QVector<AxisLabel> axisLabels(const Geometry &g, const ResourceUtilization &u, const QFont &font)
{
    QVector<AxisLabel> out;
    const double h = Geometry::kLabelFontSize + Geometry::kAxisLabelPadding * 2;
    for (double v : g.gridValues()) {
        const QString s = ResourceUtilization::label(u.unit, v);
        const double w = QFontMetricsF(font).horizontalAdvance(s) + Geometry::kAxisLabelPadding * 2;
        out << AxisLabel{QRectF(g.band.left() + 3, g.y(v) - 4 - h / 2, w, h), s};
    }
    return out;
}

void paint(QPainter &p, const ChartModel &m, const ChartMetrics &cm)
{
    if (cm.resourceGraphHeight <= 0)
        return;
    const ResourceUtilization u = ResourceUtilization::compute(m, cm.origin, cm.dayCount);
    const Geometry g(cm, u);
    const Look look(m.theme);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    // Band background, and the hairline separating it from the last row.
    p.fillRect(g.band, alpha(look.grid, 0.05));
    p.setPen(QPen(look.line(0.35), 1));
    p.drawLine(g.band.topLeft(), g.band.topRight());

    const QFont regular = labelFont(p.font(), false, p.device()), semibold = labelFont(p.font(), true, p.device());
    const Strip title = strip(g, u, look, p.font(), p.device());
    p.setPen(Qt::NoPen);
    for (const Strip::Chip &chip : title.chips) {
        p.setBrush(chip.color);
        p.drawRoundedRect(chip.rect, 1.5, 1.5);
    }
    for (const Strip::Text &t : title.texts) {
        const QFont &font = t.semibold ? semibold : regular;
        p.setFont(font);
        p.setPen(t.color);
        p.drawText(QRectF(t.at.x(), t.at.y() - 8, QFontMetricsF(font).horizontalAdvance(t.text) + 2, 16), Qt::AlignLeft | Qt::AlignVCenter,
                   t.text);
    }
    if (u.isEmpty()) {
        p.restore();
        return;
    }

    // Gridlines under the bars.
    p.setBrush(Qt::NoBrush);
    for (double v : g.gridValues()) {
        p.setPen(QPen(look.line(0.18), 0.5));
        p.drawLine(QPointF(g.plot.left(), g.y(v)), QPointF(g.plot.right(), g.y(v)));
    }
    p.setPen(QPen(look.line(0.4), 0.75));
    p.drawLine(QPointF(g.plot.left(), g.plot.bottom()), QPointF(g.plot.right(), g.plot.bottom()));

    // Bars, each over-allocated resource hatched across its own excess.
    for (int day = 0; day < u.days.size(); ++day) {
        if (!cm.isVisible(cm.origin.addDays(day)))
            continue;
        double running = 0;
        for (const ResourceUtilization::Segment &s : u.days[day].segments) {
            const double top = running + s.demand;
            p.fillRect(g.segmentRect(day, running, top, cm), alpha(s.color, kBarOpacity));
            if (s.isOverallocated()) {
                const QRectF excess = g.segmentRect(day, top - s.excess(), top, cm);
                p.setPen(QPen(kOverAllocationMark, 1));
                for (const QLineF &line : hatchLines(excess))
                    p.drawLine(line);
                p.setPen(QPen(kOverAllocationMark, 0.75));
                p.setBrush(Qt::NoBrush);
                p.drawRect(excess);
            }
            running = top;
        }
    }

    // Capacity: a dashed step line, down to the baseline on every day nobody works.
    if (const QVector<QLineF> levels = capacityLevels(g, u, cm); !levels.isEmpty()) {
        QPainterPath line(levels.first().p1());
        for (const QLineF &level : levels) {
            line.lineTo(level.p1());
            line.lineTo(level.p2());
        }
        QPen pen(kCapacity, 1);
        pen.setDashPattern({3, 2});
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(line);
    }

    // Axis labels over the bars, on small panels of page background, since the first
    // column starts exactly where they sit.
    p.setFont(regular);
    for (const AxisLabel &label : axisLabels(g, u, regular)) {
        p.setPen(Qt::NoPen);
        p.setBrush(look.panel);
        p.drawRoundedRect(label.panel, 2, 2);
        p.setPen(look.ink);
        p.drawText(label.panel, Qt::AlignCenter, label.text);
    }
    p.restore();
}

} // namespace ResourceGraph
