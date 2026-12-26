#include "Navigator.h"

#include "CanvasView.h"
#include "render/SwimlaneLayout.h"
#include "render/ChartMetrics.h"

#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>

namespace {
constexpr double kScaleHeight = 16;
constexpr double kInset = 8;
const QColor kAccent(0x0A, 0x84, 0xFF);
} // namespace

// Page coordinates to strip coordinates, each axis on its own scale.
struct Navigator::Map {
    QRectF area;
    double xScale = 1, yScale = 1;

    double x(double pageX) const { return area.left() + pageX * xScale; }
    double y(double pageY) const { return area.top() + pageY * yScale; }
    QRectF rect(const QRectF &r) const { return QRectF(x(r.left()), y(r.top()), r.width() * xScale, r.height() * yScale); }
    QPointF page(const QPointF &p) const { return {(p.x() - area.left()) / xScale, (p.y() - area.top()) / yScale}; }
};

Navigator::Navigator(Document *doc, CanvasView *canvas, QWidget *parent) : QWidget(parent), m_doc(doc), m_canvas(canvas)
{
    setFixedHeight(kHeight);
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::AlternateBase);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true); // for the resize cursor over the box's edges
    connect(m_doc, &Document::modelChanged, this, qOverload<>(&QWidget::update));
    connect(m_canvas, &CanvasView::viewportChanged, this, qOverload<>(&QWidget::update));
}

Navigator::Map Navigator::map() const
{
    const ChartMetrics cm = ChartMetrics::forModel(m_doc->model());
    Map m;
    m.area = QRectF(kInset, kScaleHeight, std::max(1.0, width() - kInset * 2), std::max(1.0, height() - kScaleHeight - 6));
    m.xScale = m.area.width() / std::max(1.0, cm.width());
    m.yScale = m.area.height() / std::max(1.0, cm.height());
    return m;
}

void Navigator::paintEvent(QPaintEvent *)
{
    const ChartModel &m = m_doc->model();
    const ChartMetrics cm = ChartMetrics::forModel(m);
    const Map map = this->map();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor secondary = palette().color(QPalette::PlaceholderText);
    const ChartTheme &theme = m.theme;

    // The strip is window chrome, but the miniature page inside it is a picture of the page,
    // so it takes the theme's page colour. Classic leaves it unset, and the strip shows through.
    if (theme.pageBackground) {
        p.setPen(Qt::NoPen);
        p.setBrush(*theme.pageBackground);
        p.drawRoundedRect(map.area, 2, 2);
    }
    QColor gridTick = theme.gridColor.value_or(QColor(128, 128, 128));
    gridTick.setAlphaF(float(std::clamp(0.18 * theme.gridStrength, 0.0, 1.0)));

    // Months across the top, thinning to quarters then years as the strip crowds, with the
    // year shown only where it changes so "Oct" can't be read as a date.
    const double monthWidth = map.xScale * cm.dayWidth * 30.4;
    const int step = monthWidth >= 44 ? 1 : monthWidth * 3 >= 44 ? 3 : 12;
    QFont f = font();
    f.setPixelSize(9);
    p.setFont(f);
    bool first = true;
    for (QDate d(cm.origin.year(), cm.origin.month(), 1); cm.origin.daysTo(d) <= cm.dayCount; d = d.addMonths(1)) {
        if (d < cm.origin || (d.month() - 1) % step != 0)
            continue;
        const double x = map.x(cm.xForDate(d));
        // Chrome grey above the page, the theme's grid colour on it.
        p.setPen(QPen(QColor(128, 128, 128, 46), 0.5));
        p.drawLine(QPointF(x, 3), QPointF(x, map.area.top()));
        p.setPen(QPen(gridTick, 0.5));
        p.drawLine(QPointF(x, map.area.top()), QPointF(x, map.area.bottom()));
        const QString label = step == 12              ? QString::number(d.year())
                            : d.month() == 1 || first ? QLocale().toString(d, QStringLiteral("MMM yyyy"))
                                                      : QLocale().toString(d, QStringLiteral("MMM"));
        first = false;
        p.setPen(secondary);
        p.drawText(QRectF(x + 3, 0, 200, kScaleHeight), Qt::AlignLeft | Qt::AlignVCenter, label);
    }

    // The project's own span, so its ends read against the page's padding.
    const QRectF span = map.rect(QRectF(cm.xForDate(m.projectStart), cm.gridTop(),
                                        cm.xForDate(m.projectEnd) - cm.xForDate(m.projectStart), cm.chartBottom() - cm.gridTop()));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(128, 128, 128, 20));
    p.drawRoundedRect(span, 2, 2);

    if (const auto lanes = SwimlaneLayout::layout(m, cm))
        for (const SwimlaneLayout::Block &b : lanes->blocks) {
            QColor band = b.color, heading = b.color;
            band.setAlphaF(float(SwimlaneLayout::kTint * 2));
            heading.setAlphaF(0.7f);
            p.fillRect(map.rect(QRectF(0, b.rect.top(), cm.xForDate(m.projectEnd), b.rect.height())), band);
            p.fillRect(map.rect(b.rect), heading);
        }

    const double lane = std::max(1.5, cm.rowHeight * map.yScale * 0.6);
    QColor summary = theme.pageBackground ? Themes::contrastingLabel(*theme.pageBackground) : palette().color(QPalette::WindowText);
    summary.setAlphaF(0.55);
    QVector<GanttItem> shown;
    for (const GanttItem &it : m.items)
        if (Kinds::isSchedule(it.kind) && !cm.folding.isHidden(it.id))
            shown += m.occurrences(it);
    for (const GanttItem &it : std::as_const(shown)) {
        const double midY = map.y(cm.yForRow(it.row) + cm.rowHeight / 2);
        if (it.kind == ItemKind::Milestone) {
            const double s = std::max(4.0, lane + 1);
            const QPointF c(map.x(cm.xForDate(it.start)), midY);
            QPainterPath diamond;
            diamond.moveTo(c.x(), c.y() - s / 2);
            diamond.lineTo(c.x() + s / 2, c.y());
            diamond.lineTo(c.x(), c.y() + s / 2);
            diamond.lineTo(c.x() - s / 2, c.y());
            diamond.closeSubpath();
            p.setBrush(it.color);
            p.drawPath(diamond);
        } else {
            const double x0 = map.x(cm.xForDate(it.start)), x1 = map.x(cm.xForDate(it.finish()));
            const double h = it.kind == ItemKind::Summary ? std::max(1.5, lane * 0.5) : lane;
            p.setBrush(it.kind == ItemKind::Summary ? summary : it.color);
            p.drawRoundedRect(QRectF(x0, midY - h / 2, std::max(1.5, x1 - x0), h), std::min(1.5, h / 2), std::min(1.5, h / 2));
        }
    }

    const QDate today = QDate::currentDate();
    if (today >= m.projectStart && today <= m.projectEnd) {
        const double x = map.x(cm.xForDate(today));
        QPen pen(theme.todayLine.value_or(QColor(Qt::red)), 1);
        pen.setDashPattern({2, 2});
        p.setPen(pen);
        p.drawLine(QPointF(x, map.area.top()), QPointF(x, map.area.bottom()));
    }

    // The part of the page on screen.
    const QRectF box = map.rect(m_canvas->visiblePageRect()).intersected(map.area);
    if (!box.isEmpty()) {
        QColor fill = kAccent;
        fill.setAlphaF(0.12);
        // The accent alone sinks into a dark page, so a light outline sits under it there.
        if (theme.pageBackground && Themes::luminance(*theme.pageBackground) < 0.5) {
            p.setPen(QPen(QColor(255, 255, 255, 217), 3.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(box, 3, 3);
        }
        p.setPen(QPen(kAccent, 1.5));
        p.setBrush(fill);
        p.drawRoundedRect(box, 3, 3);
    }
    p.setPen(palette().color(QPalette::Mid));
    p.drawLine(QPointF(0, height() - 0.5), QPointF(width(), height() - 0.5));
}

std::optional<bool> Navigator::edgeAt(const QPointF &p) const
{
    const QRectF box = map().rect(m_canvas->visiblePageRect());
    if (p.y() < box.top() - 2 || p.y() > box.bottom() + 2)
        return std::nullopt;
    if (std::abs(p.x() - box.left()) <= 4)
        return true;
    if (std::abs(p.x() - box.right()) <= 4)
        return false;
    return std::nullopt;
}

void Navigator::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QRectF box = map().rect(m_canvas->visiblePageRect());
    const QPointF p = e->position();
    if (const auto left = edgeAt(p)) {
        m_edge = EdgeDrag{*left, m_doc->model().zoom, box.width(), *left ? box.right() : box.left()};
        return;
    }
    m_grab = box.contains(p) ? p - box.center() : QPointF();
    dragTo(p);
}

void Navigator::mouseMoveEvent(QMouseEvent *e)
{
    if (m_edge) {
        const double width = m_edge->left ? m_edge->fixedX - e->position().x() : e->position().x() - m_edge->fixedX;
        const double zoom = zoomFor(m_edge->startZoom, m_edge->startWidth, width, ChartMetrics::kMinZoom, ChartMetrics::kMaxZoom);
        m_canvas->zoomKeepingEdge(zoom, m_edge->left, false);
        return;
    }
    if (m_grab) {
        dragTo(e->position());
        return;
    }
    setCursor(edgeAt(e->position()) ? Qt::SizeHorCursor : Qt::PointingHandCursor);
}

void Navigator::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_edge) {
        const double width = m_edge->left ? m_edge->fixedX - e->position().x() : e->position().x() - m_edge->fixedX;
        const double zoom = zoomFor(m_edge->startZoom, m_edge->startWidth, width, ChartMetrics::kMinZoom, ChartMetrics::kMaxZoom);
        m_canvas->zoomKeepingEdge(zoom, m_edge->left, true);
        m_edge.reset();
    }
    m_grab.reset();
}

void Navigator::dragTo(const QPointF &p)
{
    const Map map = this->map();
    const QPointF center = map.page(p - m_grab.value_or(QPointF()));
    const QSizeF visible = m_canvas->visiblePageRect().size();
    m_canvas->scrollToPage(QPointF(center.x() - visible.width() / 2, center.y() - visible.height() / 2));
}
