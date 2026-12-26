#include "Timeline.h"
#include "model/TimeScale.h"

#include "TextRender.h"
#include "model/CriticalPath.h"

#include <QFontMetricsF>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>

namespace Timeline {

namespace {

const QColor kAccent(0x0A, 0x84, 0xFF);

QColor alpha(QColor c, double a)
{
    c.setAlphaF(a);
    return c;
}

QString day(const QDate &d) { return QLocale().toString(d, QStringLiteral("d MMM")); }

// Left to right, and the longer of two starting together first, so a phase takes the top
// lane over the tasks inside it and a chart always packs the same way.
bool packingOrder(const GanttItem *a, const GanttItem *b)
{
    if (a->start != b->start)
        return a->start < b->start;
    if (a->duration != b->duration)
        return a->duration > b->duration;
    return a->id.toString(QUuid::WithoutBraces).toUpper() < b->id.toString(QUuid::WithoutBraces).toUpper();
}

// First fit: the topmost lane whose last occupant ends clear of minX, else a new one.
int firstFreeLane(QVector<double> &laneEnds, double minX, double maxX)
{
    for (int i = 0; i < laneEnds.size(); ++i)
        if (laneEnds[i] + Layout::kLaneGap <= minX) {
            laneEnds[i] = maxX;
            return i;
        }
    laneEnds.push_back(maxX);
    return laneEnds.size() - 1;
}

// The first and last day worked: "3 Aug – 14 Aug" for a fortnight, not the midnight after.
QString dateRange(const GanttItem &it)
{
    const QDate last = it.duration <= 1 ? it.start : it.finish().addDays(-1);
    return last == it.start ? day(it.start) : day(it.start) + QStringLiteral(" – ") + day(last);
}

bool prefersLightLabel(const QColor &c)
{
    const double luminance = 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF();
    return luminance * c.alphaF() + (1 - c.alphaF()) < 0.62;
}

QPainterPath diamond(const QPointF &c, double size)
{
    QPainterPath path;
    path.moveTo(c.x(), c.y() - size / 2);
    path.lineTo(c.x() + size / 2, c.y());
    path.lineTo(c.x(), c.y() + size / 2);
    path.lineTo(c.x() - size / 2, c.y());
    path.closeSubpath();
    return path;
}

} // namespace

QFont Layout::font(double size, bool semibold)
{
    QFont f;
    f.setPixelSize(qMax(1, qRound(size)));
    f.setWeight(semibold ? QFont::DemiBold : QFont::Normal);
    return f;
}

double Layout::textWidth(const QString &s, double size, bool semibold)
{
    return QFontMetricsF(font(size, semibold)).horizontalAdvance(s);
}

QString Layout::emptyMessage()
{
    return QStringLiteral("Add tasks and milestones from their context menu or the inspector's Schedule tab");
}

QColor Layout::labelInk(const QColor &bar) { return prefersLightLabel(bar) ? Qt::white : Qt::black; }

Layout::Layout(const ChartModel &m, const QDate &origin, double dayWidth, double leading)
{
    // On the chart's own axis, folded like it when weekends are hidden.
    const bool folded = m.page.hidesWeekends;
    const double originColumn = TimeScale::column(double(origin.toJulianDay()), folded);
    auto x = [&](const QDate &d) { return leading + (TimeScale::column(double(d.toJulianDay()), folded) - originColumn) * dayWidth; };
    // A repeating task is one bar, from its first to its last.
    QVector<GanttItem> shown;
    for (const GanttItem &it : m.items)
        if (it.showsOnTimeline && canShow(it.kind)) {
            shown.push_back(it);
            if (it.kind == ItemKind::Task && it.isRepeating()) {
                shown.last().duration = int(it.start.daysTo(m.seriesFinish(it)));
                shown.last().recurrence.reset();
            }
        }
    QVector<const GanttItem *> flagged;
    for (const GanttItem &it : std::as_const(shown))
        flagged.push_back(&it);
    std::sort(flagged.begin(), flagged.end(), packingOrder);

    struct MilestoneDraft {
        const GanttItem *item;
        int lane;
        double labelWidth;
    };
    struct BarDraft {
        const GanttItem *item;
        int lane;
        QRectF rect;
        bool labelInside;
        QString dates;
        double labelWidth;
    };
    QVector<double> milestoneLanes, barLanes;
    QVector<MilestoneDraft> milestoneDrafts;
    QVector<BarDraft> barDrafts;
    for (const GanttItem *it : flagged) {
        if (it->kind == ItemKind::Milestone) {
            const double labelWidth = std::max(textWidth(it->name, kNameFontSize, true), textWidth(day(it->start), kDateFontSize));
            const double cx = x(it->start);
            const int lane = firstFreeLane(milestoneLanes, cx - kDiamondSize / 2, cx + kDiamondSize / 2 + kLabelPadding + labelWidth);
            milestoneDrafts.push_back({it, lane, labelWidth});
        } else {
            const QString dates = dateRange(*it);
            const double labelWidth = std::max(textWidth(it->name, kNameFontSize, true), textWidth(dates, kDateFontSize));
            const QRectF rect(x(it->start), 0, std::max(x(it->finish()) - x(it->start), 4.0), 0);
            const bool inside = labelWidth + kLabelPadding * 2 <= rect.width();
            const double maxX = inside ? rect.right() : rect.right() + kLabelPadding + labelWidth;
            const int lane = firstFreeLane(barLanes, rect.left(), maxX);
            barDrafts.push_back({it, lane, rect, inside, dates, labelWidth});
        }
    }

    const double milestoneTop = kTitleHeight;
    const double backdropTop = milestoneTop + milestoneLanes.size() * kMilestoneLaneHeight + 2;
    const double barTop = backdropTop + kBackdropPadding;
    const double backdropHeight = std::max<qsizetype>(1, barLanes.size()) * kBarLaneHeight + kBackdropPadding * 2;

    QDate first = m.projectStart, last = m.projectEnd;
    for (const GanttItem *it : flagged) {
        first = std::min(first, it->start);
        last = std::max(last, it->finish());
    }
    band = QRectF(0, 0, std::max(x(last), 0.0), backdropTop + backdropHeight + kBottomInset);
    backdrop = QRectF(x(first), backdropTop, std::max(1.0, x(last) - x(first)), backdropHeight);
    span = QStringLiteral("Start %1  ·  Finish %2")
               .arg(QLocale().toString(m.projectStart, QStringLiteral("d MMM yyyy")),
                    QLocale().toString(m.projectEnd, QStringLiteral("d MMM yyyy")));

    for (const MilestoneDraft &d : milestoneDrafts) {
        const double laneTop = milestoneTop + d.lane * kMilestoneLaneHeight;
        Milestone ms;
        ms.id = d.item->id;
        ms.center = QPointF(x(d.item->start), laneTop + kMilestoneLaneHeight / 2);
        ms.name = d.item->name;
        ms.date = day(d.item->start);
        ms.color = d.item->color;
        ms.labelX = ms.center.x() + kDiamondSize / 2 + kLabelPadding;
        ms.extent = QRectF(ms.center.x() - kDiamondSize / 2, laneTop, kDiamondSize + kLabelPadding + d.labelWidth,
                           kMilestoneLaneHeight);
        milestones.push_back(ms);
    }
    for (const BarDraft &d : barDrafts) {
        const double laneTop = barTop + d.lane * kBarLaneHeight;
        Bar b;
        b.id = d.item->id;
        b.rect = QRectF(d.rect.left(), laneTop + kBarInset, d.rect.width(), kBarLaneHeight - kBarInset * 2);
        b.name = d.item->name;
        b.dates = d.dates;
        b.color = d.item->color;
        b.color.setAlphaF(d.item->opacity);
        b.labelInside = d.labelInside;
        b.labelX = d.labelInside ? b.rect.left() + kLabelPadding : b.rect.right() + kLabelPadding;
        b.extent = d.labelInside ? b.rect : QRectF(b.rect.topLeft(), QSizeF(b.rect.width() + kLabelPadding + d.labelWidth, b.rect.height()));
        bars.push_back(b);
    }
}

QUuid Layout::itemAt(const QPointF &p) const
{
    for (auto it = milestones.crbegin(); it != milestones.crend(); ++it)
        if (it->extent.contains(p))
            return it->id;
    for (auto it = bars.crbegin(); it != bars.crend(); ++it)
        if (it->extent.contains(p))
            return it->id;
    return {};
}

void paint(QPainter &p, const ChartModel &m, const QDate &origin, double dayWidth, const QSet<QUuid> *selected,
           double leading)
{
    if (!m.showsTimeline)
        return;
    const Layout layout(m, origin, dayWidth, leading);
    const CriticalPathAnalysis critical = m.showsCriticalPath ? CriticalPathAnalysis::compute(m) : CriticalPathAnalysis();
    auto isSelected = [&](const QUuid &id) { return selected && selected->contains(id); };
    auto font = [&](double size, bool semibold = false) {
        QFont f;
        TextRender::setPixelSizeF(f, size, p.device());
        f.setWeight(semibold ? QFont::DemiBold : QFont::Normal);
        return f;
    };
    auto text = [&](double x, double centerY, const QString &s, const QFont &f, const QColor &c) {
        p.setFont(f);
        p.setPen(c);
        p.drawText(QRectF(x, centerY - 8, 2000, 16), Qt::AlignLeft | Qt::AlignVCenter, s);
    };

    // Text on the band itself, in the theme's page colours where it has them.
    const QColor ink = Themes::pageInk(m.theme);
    const QColor subtle = Themes::pageSecondary(m.theme);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF band = layout.band;
    p.fillRect(band, alpha(kGrid, 0.05));
    p.setPen(QPen(alpha(kGrid, 0.35), 1));
    p.drawLine(band.bottomLeft(), band.bottomRight());

    const double titleY = Layout::kTitleHeight / 2;
    const QFont title = font(Layout::kTitleFontSize, true);
    text(Layout::kTitleX, titleY, Layout::title(), title, subtle);
    text(layout.spanX(), titleY, layout.span,
         font(Layout::kTitleFontSize), subtle);

    // Translucent, so the today line shows through it as through the grid.
    p.setPen(QPen(alpha(kGrid, 0.3), 0.75));
    p.setBrush(alpha(kGrid, 0.12));
    p.drawRoundedRect(layout.backdrop, 6, 6);
    if (layout.isEmpty())
        text(10, layout.backdrop.center().y(), Layout::emptyMessage(), font(Layout::kNameFontSize), alpha(subtle, 0.6));

    const QColor red = CriticalPathAnalysis::highlightColor();
    for (const Layout::Bar &b : layout.bars) {
        if (critical.isCritical(b.id)) {
            const double h = CriticalPathAnalysis::kHaloWidth;
            p.setPen(QPen(red, h));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(b.rect.adjusted(-h, -h, h, h), 4 + h, 4 + h);
        }
        p.setPen(isSelected(b.id) ? QPen(kAccent, 2) : QPen(Qt::NoPen));
        p.setBrush(b.color);
        p.drawRoundedRect(b.rect, 4, 4);
        const QColor label = b.labelInside ? Layout::labelInk(b.color) : ink;
        text(b.labelX, b.rect.center().y() - Layout::kNameRise, b.name, font(Layout::kNameFontSize, true), label);
        text(b.labelX, b.rect.center().y() + Layout::kDateDrop, b.dates, font(Layout::kDateFontSize), alpha(label, 0.8));
    }
    for (const Layout::Milestone &ms : layout.milestones) {
        if (critical.isCritical(ms.id)) {
            p.setPen(QPen(red, CriticalPathAnalysis::kHaloWidth));
            p.setBrush(Qt::NoBrush);
            p.drawPath(diamond(ms.center, Layout::kDiamondSize + CriticalPathAnalysis::kHaloWidth * 3));
        }
        p.setPen(isSelected(ms.id) ? QPen(kAccent, 2) : QPen(Qt::NoPen));
        p.setBrush(ms.color);
        p.drawPath(diamond(ms.center, Layout::kDiamondSize));
        text(ms.labelX, ms.center.y() - Layout::kNameRise, ms.name, font(Layout::kNameFontSize, true), ink);
        text(ms.labelX, ms.center.y() + Layout::kDateDrop, ms.date, font(Layout::kDateFontSize), subtle);
    }
    p.restore();
}

} // namespace Timeline
