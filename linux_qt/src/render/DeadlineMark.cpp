#include "DeadlineMark.h"

#include "Geometry.h"
#include "LabelPlacement.h"
#include "model/CriticalPath.h"
#include "model/Deadlines.h"

#include <QPainter>
#include <algorithm>

QRectF DeadlineMark::rect() const
{
    const double half = kTriangleWidth / 2 + kHalo;
    const double right = isMissed ? std::max(x + half, endX) : x + half;
    return QRectF(QPointF(x - half, top - kHalo), QPointF(right, bottom + kHalo));
}

QPolygonF DeadlineMark::triangle() const
{
    return QPolygonF({{x - kTriangleWidth / 2, top}, {x + kTriangleWidth / 2, top}, {x, top + kTriangleHeight}});
}

QLineF DeadlineMark::stem() const { return QLineF(x, top + kTriangleHeight, x, bottom); }

std::optional<QLineF> DeadlineMark::overrun() const
{
    const double start = x + kTriangleWidth / 2, y = top + kTriangleHeight / 2;
    if (!isMissed || endX <= start + 1)
        return std::nullopt;
    return QLineF(start, y, endX, y);
}

QColor DeadlineMark::color(bool isMissed, const ChartTheme &theme)
{
    return isMissed ? CriticalPathAnalysis::highlightColor() : LabelPlacement::besideColor(theme);
}

QColor DeadlineMark::haloColor(const ChartTheme &theme) { return theme.pageBackground.value_or(QColor(Qt::white)); }

std::optional<double> DeadlineMark::xFor(const GanttItem &it, const ChartMetrics &cm)
{
    if (!it.deadline || !Deadlines::canHave(it.kind))
        return std::nullopt;
    return std::max(cm.xForDate(it.deadline->addDays(1)), cm.leadingWidth + kTriangleWidth / 2 + kHalo);
}

QVector<DeadlineMark> DeadlineMark::marks(const ChartModel &m, const ChartMetrics &cm, const QSet<QUuid> *only)
{
    QVector<DeadlineMark> out;
    for (const GanttItem &it : m.items) {
        const auto status = Deadlines::status(m, it);
        const auto x = xFor(it, cm);
        const QUuid shown = cm.folding.shown(it.id);
        if (!status || !x || cm.folding.filteredOut.contains(it.id) || (only && !only->contains(shown)) || (cm.folding.isHidden(it.id) && !status->isMissed()))
            continue;
        const GanttItem *found = m.find(shown);
        const GanttItem &seen = found ? *found : it;
        const double rowTop = cm.yForRow(cm.folding.rowOf(it));
        // A milestone's or summary's label sits above its shape, so their marks start at the
        // shape rather than run through it.
        const double top = seen.kind == ItemKind::Task ? rowTop + 1 : std::max(rowTop + 1, Geometry::frame(seen, cm).top() - 4);
        out.push_back({it.id, *x, top, rowTop + cm.rowHeight - 1, status->isMissed(), cm.xForDate(m.seriesFinish(it))});
    }
    return out;
}

void DeadlineMark::paint(QPainter &p, const QVector<DeadlineMark> &marks, const ChartTheme &theme)
{
    const QColor halo = haloColor(theme);
    auto pen = [](const QColor &c, double width) {
        QPen pen(c, width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
        pen.setMiterLimit(10);
        return pen;
    };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const DeadlineMark &mark : marks) {
        const QColor ink = color(mark.isMissed, theme);
        const auto overrun = mark.overrun();
        p.setPen(pen(halo, kLineWidth + 2 * kHalo));
        if (overrun)
            p.drawLine(*overrun);
        p.drawLine(mark.stem());
        p.setPen(pen(halo, 1 + 2 * kHalo));
        p.setBrush(halo);
        p.drawPolygon(mark.triangle());
        if (overrun) {
            QPen dashed = pen(ink, kLineWidth);
            dashed.setDashPattern({kDash / kLineWidth, kDashGap / kLineWidth}); // in pen widths
            p.setPen(dashed);
            p.drawLine(*overrun);
        }
        p.setPen(pen(ink, kLineWidth));
        p.drawLine(mark.stem());
        p.setPen(pen(ink, 1));
        p.setBrush(mark.isMissed ? ink : halo);
        p.drawPolygon(mark.triangle());
    }
    p.restore();
}
