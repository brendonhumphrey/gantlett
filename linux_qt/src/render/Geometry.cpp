#include "Geometry.h"

#include <QLineF>
#include <algorithm>
#include <cmath>

namespace Geometry {

namespace {

double lockedHeight(const GanttItem &it, const ChartMetrics &cm, double base)
{
    return std::min(0.96, base * it.sizeScale) * cm.rowHeight;
}

// Text, callout, and text box: heightRows multiples of the kind's base height.
double freeHeight(const GanttItem &it, const ChartMetrics &cm)
{
    return it.heightRows * GanttItem::baseHeightFactor(it.kind) * cm.rowHeight;
}

QRectF centredInRow(double x0, double x1, double h, int row, const ChartMetrics &cm)
{
    const double mid = cm.yForRow(row + 0.5);
    return QRectF(QPointF(x0, mid - h / 2), QPointF(x1, mid + h / 2));
}

} // namespace

namespace {

QRectF ownFrame(const GanttItem &it, const ChartMetrics &cm)
{
    const int row = cm.folding.rowOf(it);
    const double x0 = cm.xForDate(it.start);
    // A span lying wholly within hidden weekend days has no width on the folded axis, so it
    // keeps a sliver where it would otherwise vanish.
    double x1 = cm.xForDate(it.finish());
    if (Kinds::isSchedule(it.kind) || it.kind == ItemKind::Box)
        x1 = std::max(x1, x0 + std::min(4.0, cm.dayWidth));
    switch (it.kind) {
    case ItemKind::Task: return centredInRow(x0, x1, lockedHeight(it, cm, 0.64) * cm.barHeight, row, cm);
    case ItemKind::Milestone: {
        const double s = lockedHeight(it, cm, 0.64);
        return centredInRow(x0 - s / 2, x0 + s / 2, s, row, cm);
    }
    case ItemKind::Summary: return centredInRow(x0, x1, lockedHeight(it, cm, 0.5), row, cm);
    case ItemKind::Separator:
        return centredInRow(x0, x1, std::max(2.0, lockedHeight(it, cm, 0.14)), row, cm);
    case ItemKind::TimeBar: return QRectF(QPointF(x0 - 1.5, cm.yForRow(0)), QPointF(x0 + 1.5, cm.height()));
    case ItemKind::Text:
        return QRectF(x0, cm.yForRow(row), ChartMetrics::kTextObjectWidth, freeHeight(it, cm));
    case ItemKind::Callout:
    case ItemKind::TextBox: return QRectF(x0, cm.yForRow(row), it.widthPoints, freeHeight(it, cm));
    // Whole days across and whole rows down from the top of its row.
    case ItemKind::Box: return QRectF(QPointF(x0, cm.yForRow(row)), QPointF(x1, cm.yForRow(it.row + it.heightRows)));
    // As the Mac's: most of a row tall, the shaft near the bottom and the label above it.
    case ItemKind::Arrow: return centredInRow(x0, x0 + it.widthPoints, 0.9 * cm.rowHeight, row, cm);
    }
    return {};
}

} // namespace

QRectF frame(const GanttItem &it, const ChartMetrics &cm)
{
    QRectF r = ownFrame(it, cm);
    // An anchored annotation sits at its anchor's position plus its offset (see Anchors).
    if (const auto o = cm.anchoredOrigins.constFind(it.id); o != cm.anchoredOrigins.constEnd())
        r.moveTopLeft(*o);
    return r;
}

QRectF unanchoredFrame(const GanttItem &it, const ChartMetrics &cm) { return ownFrame(it, cm); }

QTransform rotation(const GanttItem &it, const ChartMetrics &cm)
{
    if (!Kinds::isRotatable(it.kind) || it.rotation == 0)
        return {};
    const QPointF c = frame(it, cm).center();
    QTransform t;
    t.translate(c.x(), c.y());
    t.rotate(it.rotation);
    t.translate(-c.x(), -c.y());
    return t;
}

QPolygonF outline(const GanttItem &it, const ChartMetrics &cm)
{
    return rotation(it, cm).map(QPolygonF(frame(it, cm)));
}

QRectF bounds(const GanttItem &it, const ChartMetrics &cm)
{
    if (it.kind == ItemKind::Callout)
        return calloutPath(it, cm).boundingRect();
    return outline(it, cm).boundingRect();
}

double taskRadius(const ChartTheme &theme, const QRectF &f)
{
    // Rounded is the port's own rounding; square and pill as on the Mac.
    return theme.barCorners == BarCorners::Rounded ? std::min(4.0, f.height() / 3) : Themes::barRadius(theme.barCorners, f.height());
}

double summaryDepth(const ChartTheme &theme, const QRectF &f)
{
    return theme.summaryStyle == SummaryStyle::Bracket ? std::max(3.0, f.height() * 0.42) : f.height();
}

QPolygonF summaryOutline(const ChartTheme &theme, const QRectF &f)
{
    // Bracket is the port's own; the thin bar is the Mac's shared outline.
    if (theme.summaryStyle != SummaryStyle::Bracket)
        return QPolygonF(Themes::summary(SummaryStyle::ThinBar, f));
    const double bar = summaryDepth(theme, f), tick = std::min(f.height() * 0.7, f.width() / 3);
    return QPolygonF({f.topLeft(), f.topRight(), f.bottomRight(), QPointF(f.right() - tick, f.top() + bar),
                      QPointF(f.left() + tick, f.top() + bar), f.bottomLeft()});
}

QRectF summaryBar(const GanttItem &it, const ChartMetrics &cm)
{
    const QRectF f = frame(it, cm);
    // Generous vertical target: the whole row, so dropping onto the bracket is easy.
    return QRectF(f.left(), cm.yForRow(it.row), std::max(f.width(), 8.0), cm.rowHeight);
}

QPointF calloutTip(const GanttItem &it, const ChartMetrics &cm)
{
    const QRectF f = frame(it, cm);
    return QPointF(f.left() + GanttItem::kCalloutTailBaseInset + it.tailTip.x(), f.bottom() + it.tailTip.y());
}

QPainterPath calloutPath(const GanttItem &it, const ChartMetrics &cm)
{
    const QRectF f = frame(it, cm);
    const double radius = std::min({8.0, f.width() / 4, f.height() / 4});
    QPainterPath box;
    box.addRoundedRect(f, radius, radius);

    const QPointF tip = calloutTip(it, cm);
    if (f.contains(tip))
        return box;

    // Tail base: a short span of the edge facing the tip, centred on where the line
    // from the box centre towards the tip leaves the box.
    const QPointF c = f.center();
    const QPointF d = tip - c;
    const double sx = d.x() == 0 ? 1e9 : (f.width() / 2) / std::abs(d.x());
    const double sy = d.y() == 0 ? 1e9 : (f.height() / 2) / std::abs(d.y());
    QPointF b1, b2;
    if (sx < sy) { // exits through the left/right edge
        const double x = d.x() > 0 ? f.right() : f.left();
        const double y = std::clamp(c.y() + d.y() * sx, f.top() + radius, f.bottom() - radius);
        const double half = std::min(10.0, f.height() / 4);
        b1 = QPointF(x, std::max(f.top() + 1, y - half));
        b2 = QPointF(x, std::min(f.bottom() - 1, y + half));
    } else {
        const double y = d.y() > 0 ? f.bottom() : f.top();
        const double x = std::clamp(c.x() + d.x() * sy, f.left() + radius, f.right() - radius);
        const double half = std::min(10.0, f.width() / 4);
        b1 = QPointF(std::max(f.left() + 1, x - half), y);
        b2 = QPointF(std::min(f.right() - 1, x + half), y);
    }
    // Pull the base slightly inside so the union has no seam.
    const QPointF inward = (c - (b1 + b2) / 2) * 0.02;
    QPainterPath tail;
    tail.moveTo(b1 + inward);
    tail.lineTo(tip);
    tail.lineTo(b2 + inward);
    tail.closeSubpath();
    return box.united(tail).simplified();
}

QString BadgeLayout::overflowLabel() const
{
    if (overflow <= 0)
        return {};
    return shown.isEmpty() ? QString::number(overflow) : QStringLiteral("+%1").arg(overflow);
}

QVector<QRectF> BadgeLayout::circles(const QRectF &bar) const
{
    QVector<QRectF> out;
    const int badgeCount = shown.size() + (overflow > 0 ? 1 : 0);
    double x = bar.right() - kTrailingInset - badgeCount * (diameter + kSpacing) + kSpacing;
    const double y = bar.center().y() - diameter / 2;
    for (int i = 0; i < badgeCount; ++i, x += diameter + kSpacing)
        out.push_back(QRectF(x, y, diameter, diameter));
    return out;
}

BadgeLayout badgeLayout(const QVector<const Resource *> &resources, const QSizeF &barSize)
{
    BadgeLayout b;
    b.diameter = std::min(barSize.height() - 6, 18.0);
    if (resources.isEmpty() || b.diameter < BadgeLayout::kMinimumDiameter)
        return b;
    const double available = std::max(0.0, barSize.width() / 2 - BadgeLayout::kTrailingInset);
    const int fits = int(available / (b.diameter + BadgeLayout::kSpacing));
    const int visible = std::max(0, std::min<int>({fits, BadgeLayout::kMaxVisible, int(resources.size())}));
    if (visible == 0)
        return b;
    if (visible < resources.size()) {
        // The last slot becomes the counter rather than dropping the rest silently.
        b.shown = resources.mid(0, visible - 1);
        b.overflow = resources.size() - b.shown.size();
    } else {
        b.shown = resources;
    }
    const int badgeCount = b.shown.size() + (b.overflow > 0 ? 1 : 0);
    b.stripWidth = badgeCount * (b.diameter + BadgeLayout::kSpacing) + BadgeLayout::kTrailingInset;
    return b;
}

QRectF labelRect(const GanttItem &it, const ChartMetrics &cm)
{
    const QRectF f = frame(it, cm);
    switch (it.kind) {
    case ItemKind::Milestone:
    case ItemKind::Summary:
        // Above the shape, where LabelPlacement puts it by default (which the renderer uses).
        return QRectF(f.center().x() - 80, f.top() - 19, 160, 14);
    case ItemKind::Separator:
        return QRectF(f.left(), f.top() - cm.rowHeight * 0.5, std::max(f.width(), 60.0), cm.rowHeight * 0.5);
    case ItemKind::TimeBar:
        return cm.timeBarLabels.value(it.id, QRectF(f.right() + 3, cm.yForRow(0) + 2, 160, cm.rowHeight * 0.7));
    case ItemKind::Arrow:
        return QRectF(f.left(), f.top(), f.width(), std::max(0.0, f.height() - kArrowShaftInset));
    case ItemKind::TextBox:
    case ItemKind::Callout: return f.adjusted(6, 4, -6, -4);
    case ItemKind::Task: return f.adjusted(4, 0, -4, 0);
    case ItemKind::Text:
    case ItemKind::Box: return f;
    }
    return f;
}

QVector<Occurrence> laterOccurrences(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm)
{
    QVector<Occurrence> later;
    if (!it.isRepeating())
        return later;
    const QVector<GanttItem> all = m.occurrences(it);
    for (int i = 1; i < all.size(); ++i)
        later.push_back({all[i], frame(all[i], cm)});
    return later;
}

std::optional<double> seriesEndX(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm)
{
    if (!it.isRepeating())
        return std::nullopt;
    return frame(m.occurrences(it).last(), cm).right();
}

QPointF attachPoint(const GanttItem &it, const ChartMetrics &cm, bool finish)
{
    const QRectF f = frame(it, cm);
    return QPointF(finish ? f.right() : f.left(), f.center().y());
}

QPointF connectHandle(const GanttItem &it, const ChartMetrics &cm, bool finish)
{
    const QPointF p = attachPoint(it, cm, finish);
    return p + QPointF(finish ? 9 : -9, 0);
}

bool hit(const GanttItem &it, const ChartMetrics &cm, const QPointF &p, double tolerance)
{
    if (it.kind == ItemKind::Callout)
        return calloutPath(it, cm).contains(p) || frame(it, cm).adjusted(-tolerance, -tolerance, tolerance, tolerance).contains(p);
    const QPointF local = rotation(it, cm).inverted().map(p);
    QRectF f = frame(it, cm);
    // An unfilled box is hit only in a band around its outline, so what it frames stays
    // clickable and a marquee can start inside it. The Mac's BoxShapeView.hitShape.
    if (it.kind == ItemKind::Box && !it.isFilled) {
        const double band = std::max(it.lineWeight, 10.0) / 2 + tolerance; // as touchedByMarquee's
        return f.adjusted(-band, -band, band, band).contains(local)
            && !f.adjusted(band, band, -band, -band).contains(local);
    }
    // Thin objects get a comfortable minimum hit thickness.
    if (f.height() < 10)
        f.adjust(0, -(10 - f.height()) / 2, 0, (10 - f.height()) / 2);
    if (f.width() < 8)
        f.adjust(-(8 - f.width()) / 2, 0, (8 - f.width()) / 2, 0);
    return f.adjusted(-tolerance, -tolerance, tolerance, tolerance).contains(local);
}

bool hitAny(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm, const QPointF &p, double tolerance)
{
    if (hit(it, cm, p, tolerance))
        return true;
    if (!it.isRepeating())
        return false;
    const QVector<GanttItem> all = m.occurrences(it);
    return std::any_of(all.cbegin() + 1, all.cend(), [&](const GanttItem &one) { return hit(one, cm, p, tolerance); });
}

bool anyTouchedByMarquee(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm, const QRectF &marquee)
{
    if (touchedByMarquee(it, cm, marquee))
        return true;
    const QVector<Occurrence> later = laterOccurrences(m, it, cm);
    return std::any_of(later.cbegin(), later.cend(), [&](const Occurrence &one) { return one.rect.intersects(marquee); });
}

bool touchedByMarquee(const GanttItem &it, const ChartMetrics &cm, const QRectF &marquee)
{
    if (!bounds(it, cm).intersects(marquee))
        return false;
    if (it.kind != ItemKind::Box)
        return true;
    const double band = std::max(it.lineWeight, 10.0) / 2;
    return !frame(it, cm).adjusted(band, band, -band, -band).contains(marquee);
}

double boxSelectionInset(const GanttItem &it) { return it.lineWeight / 2 + 3; }

QPolygonF dependencyPath(const ChartModel &m, const Dependency &d, const ChartMetrics &cm)
{
    const GanttItem *a = m.find(d.from);
    const GanttItem *b = m.find(d.to);
    if (!a || !b)
        return {};
    const bool outFinish = DependencyTypes::predecessorUsesFinish(d.type);
    const bool inFinish = DependencyTypes::successorUsesFinish(d.type);
    const QPointF P = attachPoint(*a, cm, outFinish);
    const QPointF S = attachPoint(*b, cm, inFinish);
    const double outDir = outFinish ? 1 : -1; // direction the line leaves the predecessor
    const double inDir = inFinish ? -1 : 1;   // direction the line travels as it enters
    const double g = 8;

    QPolygonF path;
    path << P;
    if (outDir == inDir && (S.x() - P.x()) * outDir >= 2 * g) {
        const double xk = P.x() + outDir * g;
        path << QPointF(xk, P.y()) << QPointF(xk, S.y());
    } else if (outDir != inDir) {
        const double xk = outDir > 0 ? std::max(P.x(), S.x()) + g : std::min(P.x(), S.x()) - g;
        path << QPointF(xk, P.y()) << QPointF(xk, S.y());
    } else {
        // Doubling back: step out, drop to the row boundary, run across, step in.
        const int from = cm.folding.rowOf(*a), to = cm.folding.rowOf(*b);
        const double yMid = to > from ? cm.yForRow(to) : cm.yForRow(to < from ? from : from + 1);
        const double x1 = P.x() + outDir * g;
        const double x2 = S.x() - inDir * g;
        path << QPointF(x1, P.y()) << QPointF(x1, yMid) << QPointF(x2, yMid) << QPointF(x2, S.y());
    }
    path << S;
    return path;
}

double distanceToPolyline(const QPolygonF &line, const QPointF &p)
{
    double best = 1e18;
    for (int i = 1; i < line.size(); ++i) {
        const QPointF a = line[i - 1], b = line[i];
        const QPointF ab = b - a;
        const double len2 = QPointF::dotProduct(ab, ab);
        const double t = len2 == 0 ? 0 : std::clamp(QPointF::dotProduct(p - a, ab) / len2, 0.0, 1.0);
        best = std::min(best, QLineF(p, a + ab * t).length());
    }
    return best;
}

bool connectDropsOnFinish(const GanttItem &it, const ChartMetrics &cm, const QPointF &page, double handleHit)
{
    const auto near = [&](bool finish) { return QLineF(page, connectHandle(it, cm, finish)).length() <= handleHit; };
    if (near(true))
        return true;
    if (near(false) || it.kind == ItemKind::Milestone)
        return false;
    const QRectF f = frame(it, cm);
    return std::abs(page.x() - f.right()) < std::abs(page.x() - f.left());
}

} // namespace Geometry
