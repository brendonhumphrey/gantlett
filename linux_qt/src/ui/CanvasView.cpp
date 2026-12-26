#include "CanvasView.h"
#include "model/ObjectStyle.h"
#include "render/Anchors.h"
#include "render/MarkerRender.h"
#include "render/SmartGuides.h"
#include "render/SwimlaneLayout.h"

#include "Palette.h"
#include "MarkerPalette.h"
#include "ResourcePalette.h"
#include "model/Folding.h"
#include "model/Operations.h"
#include "model/Baseline.h"
#include "model/ChartCommand.h"
#include "model/ResourceLeveling.h"
#include "model/Scheduler.h"
#include "render/ChartPicture.h"
#include "render/ChartRenderer.h"
#include "render/ClipboardExport.h"
#include "render/Geometry.h"
#include "render/Grouping.h"
#include "render/LabelPlacement.h"
#include "render/Timeline.h"
#include "render/TextRender.h"

#include <QApplication>
#include <QClipboard>
#include <QDrag>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QTextDocument>
#include <QHelpEvent>
#include <QToolButton>
#include <QToolTip>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr double kMargin = 48;        // uniform grey margin around the floating page
constexpr double kHandle = 7;         // resize handle size
constexpr double kHandleHit = 5;
constexpr double kConnectHit = 7;
const QColor kAccent(0x2F, 0x7C, 0xF6);
const QColor kGroupBox(0x8F, 0xA3, 0xBF);
// The surround the page floats in: a quiet grey, or on a dark desktop a step darker than its
// panels, so a light band doesn't frame the page.
QColor workspaceColor(const QPalette &palette)
{
    const QColor window = palette.color(QPalette::Window);
    return window.lightness() < 128 ? window.darker(140) : QColor(0xE4, 0xE5, 0xE9);
}

double dist(const QPointF &a, const QPointF &b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

QColor withAlpha(QColor c, int a)
{
    c.setAlpha(a);
    return c;
}

// Largest sizeScale that still keeps a row-locked shape within about one row.
double maxSizeScale(ItemKind k)
{
    switch (k) {
    case ItemKind::Summary: return 0.96 / 0.5;
    case ItemKind::Separator: return 0.96 / 0.14;
    default: return 0.96 / 0.64;
    }
}

} // namespace

// ---------------------------------------------------------------------------------------
// InlineEditor

void InlineEditor::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        emit cancelRequested();
        return;
    }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        if (!multiline || (e->modifiers() & Qt::ControlModifier)) {
            emit commitRequested();
            return;
        }
    }
    QPlainTextEdit::keyPressEvent(e);
}

void InlineEditor::focusOutEvent(QFocusEvent *e)
{
    QPlainTextEdit::focusOutEvent(e);
    if (e->reason() != Qt::PopupFocusReason)
        emit commitRequested();
}

// ---------------------------------------------------------------------------------------
// CanvasView: setup and coordinates

CanvasView::CanvasView(Document *doc, QWidget *parent) : QAbstractScrollArea(parent), m_doc(doc)
{
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    viewport()->grabGesture(Qt::PinchGesture);
    horizontalScrollBar()->setSingleStep(20);
    verticalScrollBar()->setSingleStep(20);

    m_autoScroll.setInterval(30);
    connect(&m_autoScroll, &QTimer::timeout, this, &CanvasView::autoScrollTick);
    m_flash.setStartValue(1.0);
    m_flash.setEndValue(0.0);
    m_flash.setDuration(700);
    connect(&m_flash, &QVariantAnimation::valueChanged, viewport(), qOverload<>(&QWidget::update));
    connect(&m_flash, &QVariantAnimation::finished, this, [this] { m_flashGroup = QUuid(); viewport()->update(); });

    connect(m_doc, &Document::activeSheetChanged, this, &CanvasView::onActiveSheetChanged);
    connect(m_doc, &Document::modelChanged, this, &CanvasView::onModelChanged);
    connect(m_doc, &Document::selectionChanged, viewport(), qOverload<>(&QWidget::update));
    connect(m_doc, &Document::selectionChanged, this, &CanvasView::updateGroupButton);

    // White as the page is, whatever the desktop's colours, and never taking the keyboard, so
    // the arrows, Tab, and typing still act on the selection.
    m_groupButton = new QToolButton(viewport());
    m_groupButton->setObjectName(QStringLiteral("floatingGroup"));
    m_groupButton->setText(QStringLiteral("Group"));
    m_groupButton->setToolTip(QStringLiteral("Group as Summary Task (%1)")
                                  .arg(QKeySequence(QStringLiteral("Ctrl+Alt+G")).toString(QKeySequence::NativeText)));
    m_groupButton->setFocusPolicy(Qt::NoFocus);
    m_groupButton->setCursor(Qt::ArrowCursor);
    m_groupButton->setStyleSheet(QStringLiteral(
        "QToolButton { background: white; color: #2F7CF6; border: 1px solid #A9C6F8; border-radius: 6px;"
        " padding: 4px 12px; font-weight: 600; }"
        "QToolButton:hover { background: #2F7CF6; color: white; border-color: #2F7CF6; }"
        "QToolButton:pressed { background: #1F63CF; color: white; border-color: #1F63CF; }"));
    m_groupButton->hide();
    connect(m_groupButton, &QToolButton::clicked, this, &CanvasView::groupSelection);

    m_lastOrigin = metrics().origin;
    refreshLabelColumn();
    updateScrollRanges();
}

const ChartModel &CanvasView::displayedModel() const
{
    return m_preview ? *m_preview : m_doc->model();
}

ChartMetrics CanvasView::metrics() const { return ChartMetrics::forModel(displayedModel()); }

QSizeF CanvasView::contentSize() const
{
    const ChartMetrics cm = metrics();
    return cm.size() + QSizeF(2 * kMargin, 2 * kMargin);
}

QPointF CanvasView::pageOrigin() const
{
    const QSizeF page = metrics().size();
    const double vw = viewport()->width();
    // A page narrower than the window floats centred; otherwise it sits inside the margin.
    const double x = page.width() + 2 * kMargin < vw ? (vw - page.width()) / 2 : kMargin;
    return QPointF(x, kMargin);
}

void CanvasView::refreshLabelColumn()
{
    ChartModel m = m_doc->model();
    if (m_columnWidthPreview)
        m.page.labelColumnWidth = m_columnWidthPreview;
    m_labelColumn = LabelColumn::layout(m, ChartMetrics::forModel(m));
}

bool CanvasView::onLabelColumnEdge(const QPointF &page) const
{
    const QRectF r = labelColumnRect();
    return !r.isNull() && std::abs(page.x() - r.right()) <= 4 && page.y() >= r.top() && page.y() <= r.bottom();
}

QRectF CanvasView::labelColumnRect() const
{
    if (!m_labelColumn)
        return {};
    const ChartMetrics cm = metrics();
    // A band of the page at its left edge, after any swimlane headings, scrolling with it.
    return QRectF(cm.swimlaneWidth, cm.headerTop(), m_labelColumn->width(), cm.chartBottom() - cm.headerTop());
}

bool CanvasView::labelColumnHit(const QPointF &page, const LabelColumn::Row **row) const
{
    const QRectF r = labelColumnRect();
    if (r.isNull() || !r.contains(page))
        return false;
    const ChartMetrics cm = metrics();
    *row = page.y() >= cm.gridTop() ? m_labelColumn->rowAt(int(std::floor(cm.rowAt(page.y())))) : nullptr;
    return true;
}

QPointF CanvasView::toPage(const QPointF &v) const
{
    return v + QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value()) - pageOrigin();
}

QPointF CanvasView::toViewport(const QPointF &page) const
{
    return page + pageOrigin() - QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value());
}

void CanvasView::updateScrollRanges()
{
    const ChartMetrics cm = metrics();
    double shift = 0;
    // When the page grows to the left (project start extended), keep content still.
    if (m_lastOrigin.isValid() && cm.origin != m_lastOrigin)
        shift = cm.xForDate(m_lastOrigin);
    m_lastOrigin = cm.origin;

    const QSizeF cs = contentSize();
    QScrollBar *h = horizontalScrollBar();
    QScrollBar *v = verticalScrollBar();
    h->setRange(0, std::max(0, int(std::ceil(cs.width() - viewport()->width()))));
    v->setRange(0, std::max(0, int(std::ceil(cs.height() - viewport()->height()))));
    h->setPageStep(viewport()->width());
    v->setPageStep(viewport()->height());
    if (shift != 0)
        h->setValue(h->value() + int(std::lround(shift)));
}

// An open rename is dropped, not committed: the editor's focus-out as the canvas's widgets
// are torn down would otherwise call back into a canvas that is already half destroyed.
CanvasView::~CanvasView()
{
    if (InlineEditor *ed = m_editor) {
        m_editor = nullptr;
        ed->disconnect(this);
        delete ed;
    }
}

void CanvasView::onModelChanged()
{
    if (!m_editingId.isNull() && !m_doc->model().find(m_editingId) && !m_doc->model().findSwimlane(m_editingId))
        cancelEditing();
    refreshLabelColumn();
    updateScrollRanges();
    positionEditor();
    viewport()->update();
    emit zoomChanged();
    emit viewportChanged();
    updateGroupButton();
}

void CanvasView::onActiveSheetChanged(const QUuid &previous, const QUuid &current)
{
    // The scroll bars still hold the previous tab's position. Each tab keeps its own, and
    // a different chart coming forward isn't the page growing, so none of the
    // keep-content-still shifting in updateScrollRanges applies.
    m_sheetScroll.insert(previous, QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value()));
    cancelEditing();
    m_autoScroll.stop();
    m_gesture = Gesture{};
    m_preview.reset();
    m_lastOrigin = metrics().origin;
    refreshLabelColumn();
    updateScrollRanges();
    const QPoint pos = m_sheetScroll.value(current);
    horizontalScrollBar()->setValue(pos.x());
    verticalScrollBar()->setValue(pos.y());
}

void CanvasView::resizeEvent(QResizeEvent *e)
{
    QAbstractScrollArea::resizeEvent(e);
    updateScrollRanges();
    positionEditor();
    emit viewportChanged();
    updateGroupButton();
}

void CanvasView::scrollContentsBy(int, int)
{
    positionEditor();
    viewport()->update();
    emit viewportChanged();
    updateGroupButton();
}

QRectF CanvasView::visiblePageRect() const
{
    return QRectF(toPage(QPointF(0, 0)), QSizeF(viewport()->size()));
}

void CanvasView::scrollToPage(const QPointF &topLeft)
{
    const QPointF content = topLeft + pageOrigin();
    horizontalScrollBar()->setValue(int(std::lround(content.x())));
    verticalScrollBar()->setValue(int(std::lround(content.y())));
}

// ---------------------------------------------------------------------------------------
// Hit testing

QUuid CanvasView::itemAt(const QPointF &page) const
{
    const ChartModel &m = displayedModel();
    const ChartMetrics cm = metrics();
    // Topmost first, in the layers they're painted in: boxes at the bottom, then time bars.
    auto layer = [](ItemKind k) { return k == ItemKind::Box ? 0 : k == ItemKind::TimeBar ? 1 : 2; };
    for (int wanted = 2; wanted >= 0; --wanted)
        for (int i = m.items.size() - 1; i >= 0; --i)
            if (layer(m.items[i].kind) == wanted && !cm.folding.isHidden(m.items[i].id) && Geometry::hitAny(m, m.items[i], cm, page))
                return m.items[i].id;
    return {};
}

QUuid CanvasView::dependencyAt(const QPointF &page) const
{
    const ChartModel &m = displayedModel();
    const ChartMetrics cm = metrics();
    for (const Dependency &d : m.dependencies)
        if (cm.folding.showsLink(d) && Geometry::distanceToPolyline(Geometry::dependencyPath(m, d, cm), page) <= 5)
            return d.id;
    return {};
}

QVector<QPair<QPointF, int>> CanvasView::resizeHandles(const GanttItem &it, const ChartMetrics &cm) const
{
    QVector<QPair<QPointF, int>> out;
    // An effort-driven task's span is derived from its hours, so like a summary it has no
    // width handles.
    const bool h = Kinds::hasHorizontalResize(it.kind) && !it.isEffortDriven();
    const bool v = Kinds::hasVerticalResize(it.kind);
    const QRectF f = Geometry::frame(it, cm);
    const QTransform t = Geometry::rotation(it, cm);
    const double cx = f.center().x(), cy = f.center().y();
    if (h) {
        out.push_back({t.map(QPointF(f.left(), cy)), Left});
        out.push_back({t.map(QPointF(f.right(), cy)), Right});
    }
    if (v) {
        out.push_back({t.map(QPointF(cx, f.top())), Top});
        out.push_back({t.map(QPointF(cx, f.bottom())), Bottom});
    }
    if (h && v) {
        out.push_back({t.map(f.topLeft()), Left | Top});
        out.push_back({t.map(f.topRight()), Right | Top});
        out.push_back({t.map(f.bottomLeft()), Left | Bottom});
        out.push_back({t.map(f.bottomRight()), Right | Bottom});
    }
    return out;
}

QPointF CanvasView::rotateHandle(const GanttItem &it, const ChartMetrics &cm) const
{
    const QRectF f = Geometry::frame(it, cm);
    return Geometry::rotation(it, cm).map(QPointF(f.center().x(), f.top() - 20));
}

CanvasView::HandleHit CanvasView::handleAt(const QPointF &page) const
{
    const ChartModel &m = displayedModel();
    const ChartMetrics cm = metrics();
    const Selection &sel = m_doc->selection();

    QList<QUuid> candidates;
    if (sel.items.size() == 1)
        candidates.push_back(sel.items.first());
    if (!m_hovered.isNull() && !candidates.contains(m_hovered))
        candidates.push_back(m_hovered);

    for (const QUuid &id : candidates) {
        const GanttItem *it = m.find(id);
        if (!it)
            continue;
        // A locked object shows no handles, so none can be grabbed.
        if (it->isLocked)
            continue;
        const bool selected = sel.items.size() == 1 && sel.items.first() == id;
        if (Kinds::isConnectable(it->kind))
            for (bool finish : {false, true})
                if (dist(page, Geometry::connectHandle(*it, cm, finish)) <= kConnectHit)
                    return {HandleHit::Connect, id, 0, finish};
        if (selected && Kinds::isRotatable(it->kind) && dist(page, rotateHandle(*it, cm)) <= kConnectHit)
            return {HandleHit::Rotate, id, 0, false};
        if (selected && it->kind == ItemKind::Callout && dist(page, Geometry::calloutTip(*it, cm)) <= kConnectHit)
            return {HandleHit::CalloutTip, id, 0, false};
        for (const auto &[pos, edges] : resizeHandles(*it, cm))
            if (std::abs(pos.x() - page.x()) <= kHandleHit && std::abs(pos.y() - page.y()) <= kHandleHit)
                return {HandleHit::Resize, id, edges, false};
    }
    return {};
}

void CanvasView::updateHover(const QPointF &page)
{
    QUuid hovered = itemAt(page);
    if (hovered.isNull() && !m_hovered.isNull()) {
        const HandleHit h = handleAt(page);
        if (h.type != HandleHit::None && h.id == m_hovered)
            hovered = m_hovered; // keep the handles alive while the cursor is on them
        if (const QUuid summary = collapseArrowAt(page); !summary.isNull())
            hovered = summary;
    }
    // Hover tracking only runs outside a drag/drop session, so any stale drop-to-nest
    // highlight left behind by a cancelled palette drag is cleared here.
    const bool clearNest = !m_dropNestTarget.isNull();
    m_dropNestTarget = QUuid();
    if (hovered != m_hovered || clearNest) {
        m_hovered = hovered;
        viewport()->update();
    }
    updateCursor(page);
}

void CanvasView::updateCursor(const QPointF &page)
{
    const HandleHit h = handleAt(page);
    Qt::CursorShape shape = Qt::ArrowCursor;
    switch (h.type) {
    case HandleHit::Resize: {
        const bool horiz = h.edges & (Left | Right);
        const bool vert = h.edges & (Top | Bottom);
        if (horiz && vert)
            shape = ((h.edges & Left) && (h.edges & Top)) || ((h.edges & Right) && (h.edges & Bottom))
                        ? Qt::SizeFDiagCursor
                        : Qt::SizeBDiagCursor;
        else
            shape = horiz ? Qt::SizeHorCursor : Qt::SizeVerCursor;
        break;
    }
    case HandleHit::Connect:
    case HandleHit::Rotate:
    case HandleHit::CalloutTip: shape = Qt::CrossCursor; break;
    case HandleHit::None: break;
    }
    if (!collapseArrowAt(page).isNull())
        shape = Qt::PointingHandCursor;
    viewport()->setCursor(shape);
}

// ---------------------------------------------------------------------------------------
// Gestures

void CanvasView::beginGesture(Mode mode, const QPoint &pos)
{
    Gesture &g = m_gesture;
    g.mode = mode;
    g.base = m_doc->model();
    g.baseMetrics = ChartMetrics::forModel(g.base);
    g.pressViewport = pos;
    g.lastViewport = pos;
    g.pressPage = toPage(pos);
    g.currentPage = g.pressPage;
    g.pressColumn = g.baseMetrics.columnAt(g.pressPage.x());
    g.pressLane = g.baseMetrics.laneAt(g.pressPage.y());
    g.nest = {};
    g.connectTarget = QUuid();
    g.panScroll = QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value());
    updateGroupButton();
}

QPointF CanvasView::basePageFor(const Gesture &g, const QPointF &displayedPage) const
{
    // Measure in absolute columns so the gesture is unaffected by the page growing leftwards.
    const double column = metrics().columnAt(displayedPage.x());
    return QPointF(g.baseMetrics.xForColumn(column), displayedPage.y());
}

ChartModel CanvasView::landMove(const Gesture &g, int dDays, int dRows, Grouping::Drop *drop) const
{
    // Into or out of a summary's region, which may open a gap for it, so it's part of the move.
    Grouping::Drop landed;
    ChartModel m = Grouping::moved(g.base, g.moving, g.leads, g.dragged, g.primary, dDays, dRows, &landed);
    if (drop)
        *drop = landed;
    Scheduler::normalize(m);
    Ops::extendBounds(m);
    m.keepInView(g.base);
    // An anchored annotation being dragged moves off its anchor rather than staying pinned.
    Anchors::settle(m, g.base);
    return m;
}

namespace {

// The moving objects' bounding box in `m`, and the still objects' frames to line it up with:
// across, everything but separators (which span the page); down, everything but time bars.
// Whatever the move carries is left out: what's linked to `movingIDs` and follows them in time
// (`riders`), the summaries over anything moving, whose bars stretch with it, and annotations
// glued to anything moving, which follow it.
struct GuideFrames {
    QRectF moving;
    QVector<QRectF> x, y;
};

GuideFrames guideFrames(const ChartModel &m, const QSet<QUuid> &movingIDs, const QSet<QUuid> &riders = {})
{
    const ChartMetrics cm = ChartMetrics::forModel(m);
    QSet<QUuid> carried = movingIDs | riders;
    const QSet<QUuid> all = carried;
    for (const QUuid &id : all) {
        const GanttItem *it = m.find(id);
        for (QUuid p = it ? it->parent : QUuid(); !p.isNull();) {
            carried.insert(p);
            const GanttItem *parent = m.find(p);
            p = parent ? parent->parent : QUuid();
        }
    }
    GuideFrames out;
    for (const GanttItem &it : m.items) {
        if (cm.folding.isHidden(it.id))
            continue;
        const QRectF frame = Geometry::frame(it, cm);
        if (movingIDs.contains(it.id)) {
            out.moving = out.moving.isNull() ? frame : out.moving.united(frame);
            continue;
        }
        if (carried.contains(it.id) || (!it.anchorItem.isNull() && carried.contains(it.anchorItem)))
            continue;
        if (it.kind != ItemKind::Separator)
            out.x.push_back(frame);
        if (it.kind != ItemKind::TimeBar)
            out.y.push_back(frame);
    }
    return out;
}

} // namespace

ChartModel CanvasView::computeMove(const Gesture &g, const QPointF &page, QVector<SmartGuides::Line> *guides,
                                   Grouping::Drop *drop) const
{
    // In columns, which are days, or weekdays with weekends hidden.
    const double rawDays = metrics().columnAt(page.x()) - g.pressColumn;
    const double rawRows = g.baseMetrics.laneAt(page.y()) - g.pressLane;
    const ChartModel start = landMove(g, 0, 0);
    const ChartMetrics sm = ChartMetrics::forModel(start);
    const GuideFrames before = guideFrames(start, g.leads, g.moving);
    // Nothing changes rows in a filtered chart (see Grouping::moved).
    bool lockX = false, lockY = g.base.isFiltered();
    for (const QUuid &id : g.moving)
        if (const GanttItem *it = g.base.find(id)) {
            lockX |= it->kind == ItemKind::Separator;
            lockY |= it->kind == ItemKind::TimeBar;
        }
    const SmartGuides::Steps steps =
        SmartGuides::snap(before.moving, QSizeF(rawDays * sm.dayWidth, rawRows * sm.rowHeight),
                          QSizeF(sm.dayWidth, sm.rowHeight), before.x, before.y, lockX, lockY);
    ChartModel m = landMove(g, steps.days, steps.rows, drop);
    if (guides) {
        const GuideFrames after = guideFrames(m, g.leads, g.moving);
        *guides = SmartGuides::lines(after.moving, ChartMetrics::forModel(m).rowHeight, after.x, after.y);
    }
    return m;
}

ChartModel CanvasView::computeResize(const Gesture &g, const QPointF &page, QVector<SmartGuides::Line> *guides) const
{
    ChartModel m = g.base;
    GanttItem *it = m.find(g.primary);
    const GanttItem *base = g.base.find(g.primary);
    if (!it || !base)
        return m;
    const ChartMetrics &cm = g.baseMetrics;
    QPointF delta = basePageFor(g, page) - g.pressPage;
    if (Kinds::isRotatable(base->kind) && base->rotation != 0)
        delta = QTransform().rotate(-base->rotation).map(delta);
    const double dx = delta.x(), dy = delta.y();
    // The dragged edge snaps to line up with what isn't being resized (smart guides).
    const GuideFrames still = guideFrames(g.base, {g.primary});
    const QRectF frame0 = Geometry::frame(*base, cm);
    auto columnsFor = [&](double edge) { return SmartGuides::snapEdge(edge, dx, cm.dayWidth, still.x, true, cm.rowHeight); };
    bool guidedAcross = false, guidedDown = false;

    if (Kinds::hasPointWidth(base->kind) && (g.edges & (Left | Right))) {
        // Width in points: the right edge follows the pointer freely, the left edge snaps
        // to days (it's the item's start) with the right edge held still.
        constexpr double minWidth = 20;
        if (g.edges & Left) {
            const int dd = std::min(int(std::lround(dx / cm.dayWidth)),
                                    int(std::floor((base->widthPoints - minWidth) / cm.dayWidth)));
            it->start = cm.shifted(base->start, dd);
            it->widthPoints = base->widthPoints - dd * cm.dayWidth;
        } else {
            it->widthPoints = std::max(minWidth, std::round(base->widthPoints + dx));
        }
    } else if (g.edges & Left) {
        // Whole columns: the start is the day on the right of the boundary it lands on.
        const int dd = columnsFor(frame0.left());
        guidedAcross = true;
        QDate start = dd == 0 ? base->start
                              : QDate::fromJulianDay(std::llround(cm.absoluteDayAt(cm.xForDate(base->start) + dd * cm.dayWidth)));
        if (start >= base->finish())
            start = base->finish().addDays(-1);
        it->start = start;
        it->duration = int(start.daysTo(base->finish()));
    } else if (g.edges & Right) {
        // The end is the midnight after the day on the left of the boundary it lands on, so an
        // end dragged back to a Monday's boundary with weekends hidden ends on the Friday.
        const int dd = columnsFor(frame0.right());
        guidedAcross = true;
        if (dd != 0) {
            const QDate finish =
                QDate::fromJulianDay(std::llround(cm.absoluteDayAt(cm.xForDate(base->finish()) + dd * cm.dayWidth, true)));
            it->duration = std::max(1, int(base->start.daysTo(finish)));
        }
    }
    // A task with resources counts working days: as many as its resized span now covers.
    if ((g.edges & (Left | Right)) && !Kinds::hasPointWidth(base->kind) && m.isWorkingDayTask(*it))
        it->workDays = std::max(1, m.workingDayCount(*it));

    if (g.edges & (Top | Bottom)) {
        const double sign = (g.edges & Top) ? -1.0 : 1.0;
        if (Kinds::isRowLocked(base->kind)) {
            // Row-locked shapes stay centred in their lane and scale symmetrically.
            const double h0 = Geometry::frame(*base, cm).height();
            const double h1 = std::max(2.0, h0 + 2 * sign * dy);
            it->sizeScale = std::clamp(base->sizeScale * h1 / h0, 0.25, maxSizeScale(base->kind));
        } else if (base->kind == ItemKind::Box) {
            // Whole rows, at least one. The top edge moves the row and the height together,
            // keeping the bottom where it is.
            const int rows = std::max(1, int(std::lround(base->heightRows)));
            const int dr = SmartGuides::snapEdge((g.edges & Top) ? frame0.top() : frame0.bottom(), dy, cm.rowHeight, still.y, false,
                                                 cm.rowHeight);
            guidedDown = true;
            // Dragged in rows as seen, so an edge crosses folded rows at a step.
            const Folding &folding = cm.folding;
            const int end = base->row + rows;
            const double first = folding.laneOfRow(base->row), last = folding.laneOfRow(end) - 1;
            if (dr != 0 && (g.edges & Bottom)) {
                it->heightRows = int(folding.rowOfLane(std::max(first, last + dr))) + 1 - base->row;
            } else if (dr != 0) {
                it->row = int(folding.rowOfLane(std::clamp(first + dr, 0.0, std::max(0.0, last))));
                it->heightRows = end - it->row;
            }
        } else {
            // heightRows counts the kind's base height, a fraction of a row.
            const double unit = GanttItem::baseHeightFactor(base->kind) * cm.rowHeight;
            if (g.edges & Bottom) {
                it->heightRows = std::max(0.3, std::round((base->heightRows + dy / unit) * 20) / 20);
            } else {
                int dr = int(std::lround(dy / cm.rowHeight));
                dr = std::min(dr, int(std::floor((base->heightRows * unit - 0.3 * unit) / cm.rowHeight)));
                const double lane = std::floor(cm.folding.laneOfRow(base->row));
                dr = std::max(dr, -int(lane));
                if (dr != 0)
                    it->row = int(cm.folding.rowOfLane(lane + dr));
                it->heightRows = base->heightRows - dr * cm.rowHeight / unit;
            }
        }
    }
    Scheduler::normalize(m);
    Ops::extendBounds(m);
    m.keepInView(g.base);
    Anchors::settle(m, g.base);
    if (guides) {
        guides->clear();
        const GuideFrames after = guideFrames(m, {g.primary});
        const double rowHeight = ChartMetrics::forModel(m).rowHeight;
        if (guidedAcross)
            *guides += SmartGuides::edgeLines((g.edges & Left) ? after.moving.left() : after.moving.right(), true, after.moving,
                                              after.x, rowHeight);
        if (guidedDown)
            *guides += SmartGuides::edgeLines((g.edges & Top) ? after.moving.top() : after.moving.bottom(), false, after.moving,
                                              after.y, rowHeight);
    }
    return m;
}

ChartModel CanvasView::computeRotate(const Gesture &g, const QPointF &page, bool snap) const
{
    ChartModel m = g.base;
    GanttItem *it = m.find(g.primary);
    const GanttItem *base = g.base.find(g.primary);
    if (!it || !base)
        return m;
    const QPointF c = Geometry::frame(*base, g.baseMetrics).center();
    const QPointF v = basePageFor(g, page) - c;
    double angle = std::atan2(v.y(), v.x()) * 180.0 / M_PI + 90.0;
    if (snap)
        angle = std::round(angle / 15.0) * 15.0;
    else if (std::abs(std::remainder(angle, 90.0)) < 2.0)
        angle = std::round(angle / 90.0) * 90.0; // gentle detent at the right angles
    angle = std::remainder(angle, 360.0);
    if (std::abs(angle) < 1e-9)
        angle = 0;
    it->rotation = angle;
    return m;
}

ChartModel CanvasView::computeCalloutTip(const Gesture &g, const QPointF &page) const
{
    ChartModel m = g.base;
    GanttItem *it = m.find(g.primary);
    const GanttItem *base = g.base.find(g.primary);
    if (!it || !base)
        return m;
    const QRectF f = Geometry::frame(*base, g.baseMetrics);
    const QPointF p = basePageFor(g, page);
    it->tailTip = QPointF(p.x() - f.left() - GanttItem::kCalloutTailBaseInset, p.y() - f.bottom());
    return m;
}

void CanvasView::updateConnectTarget(Gesture &g, const QPointF &page) const
{
    g.connectTarget = QUuid();
    const ChartModel &m = displayedModel();
    const ChartMetrics cm = metrics();
    // Landing on a handle always picks that handle...
    for (int i = m.items.size() - 1; i >= 0; --i) {
        const GanttItem &it = m.items[i];
        if (!Kinds::isConnectable(it.kind) || it.id == g.primary)
            continue;
        for (bool finish : {false, true})
            if (dist(page, Geometry::connectHandle(it, cm, finish)) <= kConnectHit) {
                g.connectTarget = it.id;
                g.connectTargetFinish = finish;
                return;
            }
    }
    // ...but the whole bar is droppable too: the nearer end wins. A link is to the first
    // occurrence of an item that repeats, so it's dropped on that one.
    const GanttItem *it = m.find(itemAt(page));
    if (it && Kinds::isConnectable(it->kind) && it->id != g.primary && Geometry::hit(*it, cm, page)) {
        g.connectTarget = it->id;
        g.connectTargetFinish = Geometry::connectDropsOnFinish(*it, cm, page, kConnectHit);
    }
}

void CanvasView::updateGesture(const QPoint &pos, Qt::KeyboardModifiers mods)
{
    Gesture &g = m_gesture;
    g.lastViewport = pos;
    const QPointF page = toPage(pos);
    g.currentPage = page;

    if (g.mode == Mode::Pending) {
        if ((pos - g.pressViewport).manhattanLength() < QApplication::startDragDistance())
            return;
        if (g.pressedLocked) {
            // A locked object stays put: the drag draws a marquee from where it began.
            g.mode = Mode::Marquee;
        } else {
            g.mode = Mode::Move;
            QList<QUuid> dragged = m_doc->selection().items;
            if (!dragged.contains(g.primary))
                dragged = {g.primary};
            // Locked objects in the selection don't come along.
            dragged.removeIf([&](const QUuid &d) { const GanttItem *it = g.base.find(d); return it && it->isLocked; });
            g.dragged = QSet<QUuid>(dragged.begin(), dragged.end());
            const QList<QUuid> led = Ops::withDescendants(g.base, dragged);
            g.leads = QSet<QUuid>(led.begin(), led.end());
            g.moving = Ops::moveSet(g.base, dragged);
        }
    }

    switch (g.mode) {
    case Mode::Move: {
        g.nest = {};
        m_preview = computeMove(g, page, &m_guides, &g.nest);
        break;
    }
    case Mode::Resize: m_preview = computeResize(g, page, &m_guides); break;
    case Mode::Rotate: m_preview = computeRotate(g, page, mods & Qt::ShiftModifier); break;
    case Mode::CalloutTip: m_preview = computeCalloutTip(g, page); break;
    case Mode::Connect: updateConnectTarget(g, page); break;
    case Mode::Marquee: {
        const QRectF rect = QRectF(g.pressPage, page).normalized();
        Selection s = g.selectionAtPress;
        s.background = false;
        s.dependency = QUuid();
        s.swimlane = QUuid();
        const ChartMetrics cm = metrics();
        for (const GanttItem &it : displayedModel().items)
            if (!it.isLocked && !cm.folding.isHidden(it.id) && !s.items.contains(it.id) && Geometry::anyTouchedByMarquee(displayedModel(), it, cm, rect))
                s.items.push_back(it.id);
        if (s.items.isEmpty())
            s = Selection::ofBackground();
        m_doc->setSelection(s);
        break;
    }
    case Mode::ColumnResize:
        // Measured in the window, since the page shifts as the column it's beside grows.
        m_columnWidthPreview = PageSettings::clampLabelColumnWidth(g.columnStartWidth + (pos.x() - g.pressViewport.x()));
        refreshLabelColumn();
        break;
    case Mode::SwimlaneMove:
    case Mode::SwimlaneResize:
        g.swimlaneCommand = SwimlaneLayout::drag(g.base, g.baseMetrics, g.swimlane,
                                                 g.mode == Mode::SwimlaneMove ? SwimlaneLayout::Grab::Heading : SwimlaneLayout::Grab::Edge,
                                                 page.y() - g.pressPage.y());
        m_preview.reset();
        if (g.swimlaneCommand)
            if (auto result = g.swimlaneCommand->run(g.base)) {
                m_preview = std::move(result->chart);
                Anchors::settle(*m_preview, g.base);
            }
        break;
    case Mode::Pan:
        horizontalScrollBar()->setValue(g.panScroll.x() - (pos.x() - g.pressViewport.x()));
        verticalScrollBar()->setValue(g.panScroll.y() - (pos.y() - g.pressViewport.y()));
        break;
    default: break;
    }

    updateScrollRanges();
    viewport()->update();

    // Auto-scroll when dragging near or past the viewport edge.
    if (g.mode == Mode::Move || g.mode == Mode::Resize || g.mode == Mode::Connect || g.mode == Mode::Marquee
        || g.mode == Mode::SwimlaneMove || g.mode == Mode::SwimlaneResize) {
        const int edge = 24;
        const QRect r = viewport()->rect();
        auto speed = [edge](int d) { return std::clamp(d / 2, -40, 40); };
        int vx = 0, vy = 0;
        if (pos.x() < edge) vx = speed(pos.x() - edge);
        else if (pos.x() > r.width() - edge) vx = speed(pos.x() - (r.width() - edge));
        if (pos.y() < edge) vy = speed(pos.y() - edge);
        else if (pos.y() > r.height() - edge) vy = speed(pos.y() - (r.height() - edge));
        if (g.mode == Mode::SwimlaneMove || g.mode == Mode::SwimlaneResize)
            vx = 0; // a heading is at the window's edge, and only goes up and down
        m_autoScrollVelocity = QPoint(vx, vy);
        if (vx || vy) {
            if (!m_autoScroll.isActive())
                m_autoScroll.start();
        } else {
            m_autoScroll.stop();
        }
    }
}

void CanvasView::autoScrollTick()
{
    if (m_gesture.mode == Mode::None) {
        m_autoScroll.stop();
        return;
    }
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + m_autoScrollVelocity.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() + m_autoScrollVelocity.y());
    updateGesture(m_gesture.lastViewport, QGuiApplication::keyboardModifiers());
}

void CanvasView::finishGesture()
{
    m_autoScroll.stop();
    Gesture g = std::move(m_gesture);
    m_gesture = Gesture{};
    m_guides.clear();
    std::optional<ChartModel> preview = std::move(m_preview);
    m_preview.reset();

    switch (g.mode) {
    case Mode::Pending: {
        // A plain click on one member of a multi-selection narrows to that member.
        const Selection &sel = m_doc->selection();
        if (!(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier) && g.pressedSelected && sel.items.size() > 1)
            select(Selection::ofItems({g.primary}));
        break;
    }
    case Mode::Move:
        if (preview) {
            const QString name = g.nest.changes ? (g.nest.to.isNull() ? QStringLiteral("Remove from Summary Task")
                                                                       : QStringLiteral("Add to Summary Task"))
                               : g.moving.size() > 1    ? QStringLiteral("Move Items")
                                                        : QStringLiteral("Move");
            const ChartModel result = *preview;
            m_doc->apply(name, [&](ChartModel &m) {
                m = result;
                // Where a dragged annotation landed decides what it's glued to now.
                Anchors::reevaluate(m, g.moving);
            });
            if (g.nest.changes)
                flashGroup(g.nest.to);
        }
        break;
    case Mode::Resize:
    case Mode::Rotate:
    case Mode::CalloutTip:
        if (preview) {
            const QString name = g.mode == Mode::Resize ? QStringLiteral("Resize")
                               : g.mode == Mode::Rotate ? QStringLiteral("Rotate")
                                                        : QStringLiteral("Move Pointer");
            const ChartModel result = *preview;
            m_doc->apply(name, [&](ChartModel &m) { m = result; });
        }
        break;
    case Mode::SwimlaneMove:
    case Mode::SwimlaneResize:
        if (g.swimlaneCommand)
            run(*g.swimlaneCommand);
        break;
    case Mode::ColumnResize:
        if (const std::optional<double> width = std::exchange(m_columnWidthPreview, std::nullopt);
            width && std::abs(*width - g.columnStartWidth) > 0.5) {
            m_doc->apply(QStringLiteral("Resize Label Column"), [&](ChartModel &m) { m.page.labelColumnWidth = *width; });
        }
        refreshLabelColumn();
        break;
    case Mode::Connect:
        if (!g.connectTarget.isNull()) {
            const QString problem = Scheduler::connectionProblem(m_doc->model(), g.primary, g.connectTarget);
            if (problem.isEmpty()) {
                Dependency d;
                d.id = QUuid::createUuid();
                d.from = g.primary;
                d.to = g.connectTarget;
                d.type = DependencyTypes::fromEnds(g.fromFinish, g.connectTargetFinish);
                m_doc->apply(QStringLiteral("Connect"), [&](ChartModel &m) { m.dependencies.push_back(d); });
            } else {
                QToolTip::showText(QCursor::pos(), problem, this);
            }
        }
        break;
    default: break;
    }
    updateScrollRanges();
    viewport()->update();
    updateGroupButton();
}

void CanvasView::cancelGesture()
{
    m_autoScroll.stop();
    if (m_gesture.mode == Mode::Marquee)
        m_doc->setSelection(m_gesture.selectionAtPress.isEmpty() ? Selection::ofBackground() : m_gesture.selectionAtPress);
    if (m_gesture.mode == Mode::ColumnResize) {
        m_columnWidthPreview.reset();
        refreshLabelColumn();
    }
    m_gesture = Gesture{};
    m_guides.clear();
    m_preview.reset();
    updateScrollRanges();
    viewport()->update();
    updateGroupButton();
}

// ---------------------------------------------------------------------------------------
// Mouse

void CanvasView::mousePressEvent(QMouseEvent *e)
{
    setFocus(Qt::MouseFocusReason);
    if (m_editor)
        commitEditing();
    const QPoint pos = e->position().toPoint();

    if (e->button() == Qt::MiddleButton) {
        beginGesture(Mode::Pan, pos);
        viewport()->setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;

    const QPointF page = toPage(pos);
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    const Selection &sel = m_doc->selection();

    // A swimlane's heading selects it and drags to reorder it; its bottom edge resizes it.
    if (const auto lanes = SwimlaneLayout::layout(m_doc->model(), metrics())) {
        const SwimlaneLayout::Block *edge = lanes->edgeAt(page);
        if (const SwimlaneLayout::Block *block = edge ? edge : lanes->headingAt(page)) {
            select(Selection::ofSwimlane(block->id));
            beginGesture(edge ? Mode::SwimlaneResize : Mode::SwimlaneMove, pos);
            m_gesture.swimlane = block->id;
            return;
        }
    }

    // The label column's right edge drags to set its width.
    if (onLabelColumnEdge(page) && m_labelColumn && !m_labelColumn->columns.isEmpty()) {
        beginGesture(Mode::ColumnResize, pos);
        m_gesture.columnStartWidth = m_labelColumn->columns.first().width;
        return;
    }

    // A click on the label column selects that row's items, whatever is beneath it; its
    // header and empty rows select the background.
    if (const LabelColumn::Row *row = nullptr; labelColumnHit(page, &row)) {
        select(row ? Selection::ofItems(row->itemIDs) : Selection::ofBackground());
        return;
    }

    // A click on the timeline band selects the item there, and anywhere else in the band selects the background.
    // The title block above it likewise selects the background, whose inspector edits it.
    if (const ChartMetrics cm = metrics(); page.y() >= 0 && page.y() < cm.headerTop()) {
        QUuid hit;
        if (page.y() >= cm.timelineTop())
            hit = Timeline::Layout(m_doc->model(), cm.origin, cm.dayWidth, cm.leadingWidth).itemAt(page - QPointF(0, cm.timelineTop()));
        select(hit.isNull() ? Selection::ofBackground() : Selection::ofItems({hit}));
        return;
    }

    if (const QUuid summary = collapseArrowAt(page); !summary.isNull()) {
        const GanttItem *it = m_doc->model().find(summary);
        setCollapsed({summary}, !it->isCollapsed);
        updateHover(page);
        return;
    }

    const HandleHit h = handleAt(page);
    if (h.type != HandleHit::None) {
        if (!sel.contains(h.id))
            select(Selection::ofItems({h.id}));
        const Mode mode = h.type == HandleHit::Connect  ? Mode::Connect
                        : h.type == HandleHit::Rotate   ? Mode::Rotate
                        : h.type == HandleHit::CalloutTip ? Mode::CalloutTip
                                                          : Mode::Resize;
        beginGesture(mode, pos);
        m_gesture.primary = h.id;
        m_gesture.edges = h.edges;
        m_gesture.fromFinish = h.finish;
        return;
    }

    if (const QUuid id = itemAt(page); !id.isNull()) {
        const bool wasSelected = sel.contains(id);
        if (shift) {
            Selection s = sel;
            s.background = false;
            s.dependency = QUuid();
            s.swimlane = QUuid();
            if (wasSelected)
                s.items.removeAll(id);
            else
                s.items.push_back(id);
            select(s.items.isEmpty() ? Selection::ofBackground() : s);
        } else if (!wasSelected) {
            select(Selection::ofItems({id}));
        }
        beginGesture(Mode::Pending, pos);
        m_gesture.primary = id;
        m_gesture.pressedSelected = wasSelected;
        if (const GanttItem *it = m_doc->model().find(id); it && it->isLocked) {
            m_gesture.pressedLocked = true;
            m_gesture.selectionAtPress = shift ? m_doc->selection() : Selection{};
            m_gesture.selectionAtPress.background = false;
        }
        if (shift && wasSelected) {
            m_gesture.mode = Mode::None; // shift-click deselect: no drag
            updateGroupButton();
        }
        return;
    }

    if (const QUuid dep = dependencyAt(page); !dep.isNull()) {
        select(Selection::ofDependency(dep));
        return;
    }

    if (!shift)
        select(Selection::ofBackground());
    beginGesture(Mode::Marquee, pos);
    m_gesture.selectionAtPress = shift ? m_doc->selection() : Selection{};
    m_gesture.selectionAtPress.background = false;
}

void CanvasView::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    if (m_gesture.mode == Mode::None) {
        // Nothing under a swimlane's heading is hovered either.
        if (const auto lanes = SwimlaneLayout::layout(m_doc->model(), metrics())) {
            const bool edge = lanes->edgeAt(toPage(pos));
            if (edge || lanes->headingAt(toPage(pos))) {
                updateHover(QPointF(-1e9, -1e9));
                viewport()->setCursor(edge ? Qt::SizeVerCursor : Qt::ArrowCursor);
                return;
            }
        }
        if (onLabelColumnEdge(toPage(pos))) {
            updateHover(QPointF(-1e9, -1e9));
            viewport()->setCursor(Qt::SizeHorCursor);
            return;
        }
        // Nothing under the label column is hovered: the column covers it.
        if (const LabelColumn::Row *row = nullptr; labelColumnHit(toPage(pos), &row)) {
            updateHover(QPointF(-1e9, -1e9));
            viewport()->setCursor(Qt::ArrowCursor);
            return;
        }
        updateHover(toPage(pos));
        return;
    }
    updateGesture(pos, e->modifiers());
}

void CanvasView::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_gesture.mode == Mode::None)
        return;
    if (e->button() == Qt::LeftButton || (e->button() == Qt::MiddleButton && m_gesture.mode == Mode::Pan)) {
        updateGesture(e->position().toPoint(), e->modifiers());
        finishGesture();
        updateCursor(toPage(e->position()));
    }
}

void CanvasView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (const auto lanes = SwimlaneLayout::layout(m_doc->model(), metrics())) {
        if (lanes->edgeAt(toPage(e->position())))
            return;
        if (const SwimlaneLayout::Block *block = lanes->headingAt(toPage(e->position()))) {
            cancelGesture();
            beginEditingSwimlane(block->id, std::nullopt);
            return;
        }
    }
    // Double-clicking the label column's edge returns it to fitting its names.
    if (onLabelColumnEdge(toPage(e->position()))) {
        if (m_doc->model().page.labelColumnWidth)
            m_doc->apply(QStringLiteral("Resize Label Column"), [](ChartModel &m) { m.page.labelColumnWidth.reset(); });
        return;
    }
    // Double-clicking a name in the label column renames its (first) item.
    if (const LabelColumn::Row *row = nullptr; labelColumnHit(toPage(e->position()), &row)) {
        if (row && !row->itemIDs.isEmpty()) {
            cancelGesture();
            select(Selection::ofItems(row->itemIDs));
            beginEditing(row->itemIDs.first(), std::nullopt);
        }
        return;
    }
    const QUuid id = itemAt(toPage(e->position()));
    if (id.isNull())
        return;
    cancelGesture();
    select(Selection::ofItems({id}));
    beginEditing(id, std::nullopt);
}

void CanvasView::wheelEvent(QWheelEvent *e)
{
    const QPoint pos = e->position().toPoint();
    const int delta = e->angleDelta().y() != 0 ? e->angleDelta().y() : e->angleDelta().x();
    if (e->modifiers() & Qt::ControlModifier) {
        const double factor = std::pow(1.0015, delta);
        const ChartModel &m = m_doc->model();
        if (e->modifiers() & Qt::ShiftModifier)
            setZoom(m.zoom, m.rowScale * factor, pos, true);
        else
            setZoom(m.zoom * factor, m.rowScale, pos, true);
        e->accept();
        return;
    }
    if (e->modifiers() & Qt::ShiftModifier && e->angleDelta().x() == 0) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta);
        e->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(e);
}

bool CanvasView::viewportEvent(QEvent *e)
{
    switch (e->type()) {
    case QEvent::ToolTip: {
        // A marker chip explains itself; the chips still don't take clicks or drags.
        auto *help = static_cast<QHelpEvent *>(e);
        QString text;
        if (m_gesture.mode == Mode::None) {
            // A swimlane's heading gives its name whole, which it may be too short to.
            const auto lanes = SwimlaneLayout::layout(m_doc->model(), metrics());
            const SwimlaneLayout::Block *block = lanes ? lanes->headingAt(toPage(help->pos())) : nullptr;
            text = block ? block->name : chipTooltipAt(toPage(help->pos()));
        }
        if (text.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(help->globalPos(), text, viewport());
        return true;
    }
    case QEvent::Leave:
        if (m_gesture.mode == Mode::None && !m_hovered.isNull()) {
            m_hovered = QUuid();
            viewport()->update();
        }
        break;
    case QEvent::NativeGesture: {
        // Trackpad pinch: preview live, commit once at the end (one undo step per pinch).
        auto *ng = static_cast<QNativeGestureEvent *>(e);
        const QPoint pos = viewport()->mapFromGlobal(ng->globalPosition().toPoint());
        switch (ng->gestureType()) {
        case Qt::BeginNativeGesture:
            m_pinchZoom = m_doc->model().zoom;
            m_pinchAnchor = pos;
            return true;
        case Qt::ZoomNativeGesture:
            if (m_pinchZoom <= 0) {
                m_pinchZoom = m_doc->model().zoom;
                m_pinchAnchor = pos;
            }
            m_pinchZoom = std::clamp(m_pinchZoom * (1.0 + ng->value()), ChartMetrics::kMinZoom, ChartMetrics::kMaxZoom);
            setZoom(m_pinchZoom, m_doc->model().rowScale, m_pinchAnchor, false);
            return true;
        case Qt::EndNativeGesture:
            if (m_pinchZoom > 0)
                setZoom(m_pinchZoom, m_doc->model().rowScale, m_pinchAnchor, true);
            m_pinchZoom = 0;
            return true;
        default: break;
        }
        break;
    }
    default: break;
    }
    return QAbstractScrollArea::viewportEvent(e);
}

// ---------------------------------------------------------------------------------------
// Keyboard

void CanvasView::keyPressEvent(QKeyEvent *e)
{
    const Selection &sel = m_doc->selection();
    const bool commandish = e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier);

    if (e->key() == Qt::Key_Escape) {
        if (m_gesture.mode != Mode::None)
            cancelGesture();
        else
            select(Selection::ofBackground());
        return;
    }
    if (m_gesture.mode != Mode::None)
        return;

    switch (e->key()) {
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        if (!commandish) {
            if (e->key() == Qt::Key_Backtab || (e->modifiers() & Qt::ShiftModifier))
                outdentSelection();
            else
                indentSelection();
            return;
        }
        break;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        if (!commandish) {
            deleteSelection();
            return;
        }
        break;
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
        if (!commandish && !sel.items.isEmpty()) {
            // A day, or with Shift a week: seven columns, or five with weekends hidden.
            const int week = m_doc->model().page.hidesWeekends ? 5 : 7;
            const int step = (e->modifiers() & Qt::ShiftModifier) ? week : 1;
            if (e->key() == Qt::Key_Left) nudge(-step, 0);
            if (e->key() == Qt::Key_Right) nudge(step, 0);
            if (e->key() == Qt::Key_Up) nudge(0, -1);
            if (e->key() == Qt::Key_Down) nudge(0, 1);
            return;
        }
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_F2:
        if (sel.items.size() == 1) {
            beginEditing(sel.items.first(), std::nullopt);
            return;
        }
        if (!sel.swimlane.isNull()) {
            beginEditingSwimlane(sel.swimlane, std::nullopt);
            return;
        }
        break;
    default: break;
    }

    // Typing a plain character starts an edit that replaces the label outright.
    const QString text = e->text();
    if (!commandish && sel.items.size() == 1 && !text.isEmpty() && text.at(0).isPrint()) {
        beginEditing(sel.items.first(), text);
        return;
    }
    if (!commandish && !sel.swimlane.isNull() && !text.isEmpty() && text.at(0).isPrint()) {
        beginEditingSwimlane(sel.swimlane, text);
        return;
    }
    QAbstractScrollArea::keyPressEvent(e);
}

void CanvasView::nudge(int dDays, int dRows)
{
    QList<QUuid> ids = m_doc->selection().items;
    ids.removeIf([&](const QUuid &id) { const GanttItem *it = m_doc->model().find(id); return it && it->isLocked; });
    if (ids.isEmpty())
        return;
    m_doc->apply(QStringLiteral("Move"), [&](ChartModel &m) {
        const QList<QUuid> led = Ops::withDescendants(m, ids);
        m = Grouping::moved(m, Ops::moveSet(m, ids), QSet<QUuid>(led.begin(), led.end()), QSet<QUuid>(ids.begin(), ids.end()),
                            ids.first(), dDays, dRows, nullptr);
        Scheduler::normalize(m);
        Ops::extendBounds(m);
    });
}

// ---------------------------------------------------------------------------------------
// Context menu

bool CanvasView::canLevel(bool selectionOnly) const
{
    if (!selectionOnly)
        return !ResourceLeveling::levelableItemIDs(m_doc->model()).isEmpty();
    const QList<QUuid> sel = m_doc->selection().items;
    const QSet<QUuid> scope(sel.begin(), sel.end());
    return !scope.isEmpty() && !ResourceLeveling::levelableItemIDs(m_doc->model(), &scope).isEmpty();
}

bool CanvasView::canBaselineSelection() const
{
    for (const QUuid &id : m_doc->selection().items)
        if (const GanttItem *it = m_doc->model().find(id); it && Baseline::canBaseline(it->kind))
            return true;
    return false;
}

void CanvasView::run(const ChartCommand &command)
{
    if (auto result = command.run(m_doc->model()))
        m_doc->apply(result->actionName, [&](ChartModel &m) { m = result->chart; });
}

QSet<QUuid> CanvasView::selectedIDs() const
{
    const QList<QUuid> sel = m_doc->selection().items;
    return QSet<QUuid>(sel.begin(), sel.end());
}

void CanvasView::setBaseline(bool selectionOnly)
{
    run(ChartCommand::setBaseline(selectionOnly ? std::optional(selectedIDs()) : std::nullopt));
}

void CanvasView::clearBaseline() { run(ChartCommand::clearBaseline()); }

void CanvasView::levelResources(bool selectionOnly)
{
    run(ChartCommand::level(selectionOnly ? std::optional(selectedIDs()) : std::nullopt));
}

// ---------------------------------------------------------------------------------------
// Copy Style / Paste Style

void CanvasView::copyStyle()
{
    const Selection &sel = m_doc->selection();
    if (sel.items.size() != 1)
        return;
    if (const GanttItem *it = m_doc->model().find(sel.items.first()))
        Styles::copied() = ObjectStyle::of(*it);
    emit styleCopied();
}

bool CanvasView::canPasteStyle() const { return Styles::copied().has_value() && !m_doc->selection().items.isEmpty(); }

void CanvasView::pasteStyle()
{
    if (!canPasteStyle())
        return;
    const QList<QUuid> &items = m_doc->selection().items;
    const QSet<QUuid> ids(items.begin(), items.end());
    const ObjectStyle style = *Styles::copied();
    m_doc->apply(QStringLiteral("Paste Style"), [&](ChartModel &m) { Styles::paste(m, style, ids); });
}

void CanvasView::contextMenuEvent(QContextMenuEvent *e)
{
    if (m_editor)
        commitEditing();
    const QPointF page = toPage(e->pos());
    if (const auto lanes = SwimlaneLayout::layout(m_doc->model(), metrics()))
        if (const SwimlaneLayout::Block *block = lanes->headingAt(page)) {
            select(Selection::ofSwimlane(block->id));
            QMenu menu(this);
            addSwimlaneMenu(menu, block->id);
            menu.exec(e->globalPos());
            return;
        }
    const QUuid id = itemAt(page);
    if (!id.isNull()) {
        if (!m_doc->selection().contains(id))
            select(Selection::ofItems({id}));
    } else if (const QUuid dep = dependencyAt(page); !dep.isNull()) {
        select(Selection::ofDependency(dep));
    } else {
        select(Selection::ofBackground());
    }

    QMenu menu(this);
    const Selection &sel = m_doc->selection();
    const bool canPaste = QGuiApplication::clipboard()->mimeData()
                          && QGuiApplication::clipboard()->mimeData()->hasFormat(QString::fromLatin1(ClipboardExport::kItemsMime));
    if (!sel.items.isEmpty()) {
        menu.addAction(QStringLiteral("Cut"), this, &CanvasView::cutSelection);
        menu.addAction(QStringLiteral("Copy"), this, &CanvasView::copySelection);
        menu.addAction(QStringLiteral("Paste"), this, &CanvasView::paste)->setEnabled(canPaste);
        menu.addAction(QStringLiteral("Delete"), this, &CanvasView::deleteSelection);
        menu.addSeparator();
        // Copy Style from the object right-clicked; Paste Style onto the selection it's in.
        menu.addAction(QStringLiteral("Copy Style"), this, [this, id] {
            if (const GanttItem *it = m_doc->model().find(id))
                Styles::copied() = ObjectStyle::of(*it);
            emit styleCopied();
        })->setEnabled(!id.isNull());
        menu.addAction(QStringLiteral("Paste Style"), this, &CanvasView::pasteStyle)->setEnabled(canPasteStyle());
        menu.addSeparator();
        if (sel.items.size() == 1)
            menu.addAction(QStringLiteral("Edit Text"), this, &CanvasView::editSelectedLabel);
        menu.addAction(QStringLiteral("Group as Summary Task"), this, &CanvasView::groupSelection)->setEnabled(canGroup());
        if (canUngroup())
            menu.addAction(QStringLiteral("Ungroup"), this, &CanvasView::ungroupSelection);
        if (canIndent())
            menu.addAction(QStringLiteral("Indent\tTab"), this, &CanvasView::indentSelection);
        if (canOutdent())
            menu.addAction(QStringLiteral("Outdent\tShift+Tab"), this, &CanvasView::outdentSelection);
        if (canToggleCollapse())
            menu.addAction(selectionIsCollapsed() ? QStringLiteral("Expand") : QStringLiteral("Collapse"), this, &CanvasView::toggleCollapse);
        if (canRemoveFromSummary())
            menu.addAction(QStringLiteral("Remove from Summary Task"), this, &CanvasView::removeSelectionFromSummary);
        if (canLevel(true))
            menu.addAction(QStringLiteral("Level Selected Tasks"), this, [this] { levelResources(true); });
        if (const GanttItem *clicked = m_doc->model().find(id); clicked && clicked->isRepeating())
            menu.addAction(QStringLiteral("Separate Occurrences"), this,
                           [this] { run(ChartCommand::separateOccurrences(selectedIDs())); })->setEnabled(!clicked->isLocked);
        if (const GanttItem *clicked = m_doc->model().find(id); clicked && Baseline::canBaseline(clicked->kind)) {
            menu.addAction(clicked->hasBaseline() ? QStringLiteral("Update Baseline") : QStringLiteral("Set Baseline"), this,
                           [this] { run(ChartCommand::setBaseline(selectedIDs())); });
        }
        // Acts on the selection the clicked item is part of, which the click already made.
        if (const GanttItem *clicked = m_doc->model().find(id); clicked && Timeline::canShow(clicked->kind)) {
            const bool shows = !clicked->showsOnTimeline;
            menu.addAction(shows ? QStringLiteral("Add to Timeline") : QStringLiteral("Remove from Timeline"), this, [this, shows] {
                const QList<QUuid> ids = m_doc->selection().items;
                m_doc->apply(shows ? QStringLiteral("Add to Timeline") : QStringLiteral("Remove from Timeline"), [&](ChartModel &m) {
                    for (const QUuid &sid : ids)
                        if (GanttItem *it = m.find(sid); it && Timeline::canShow(it->kind))
                            it->showsOnTimeline = shows;
                });
            });
        }
        if (const GanttItem *clicked = m_doc->model().find(id); clicked && Markers::canCarry(clicked->kind)
                                                                && !m_doc->model().markers.isEmpty())
            addMarkersMenu(menu, *clicked);
        menu.addSeparator();
        menu.addAction(selectionIsLocked() ? QStringLiteral("Unlock") : QStringLiteral("Lock"), this, &CanvasView::toggleLock);
        menu.addAction(QStringLiteral("Bring to Front"), this, &CanvasView::bringToFront);
        menu.addAction(QStringLiteral("Send to Back"), this, &CanvasView::sendToBack);
    } else if (!sel.dependency.isNull()) {
        menu.addAction(QStringLiteral("Delete Relationship"), this, &CanvasView::deleteSelection);
    } else {
        menu.addAction(QStringLiteral("Paste"), this, &CanvasView::paste)->setEnabled(canPaste);
        menu.addAction(QStringLiteral("Select All"), this, &CanvasView::selectAll);
    }
    menu.exec(e->globalPos());
}

void CanvasView::addSwimlaneMenu(QMenu &menu, const QUuid &id)
{
    const QVector<Swimlane> &lanes = m_doc->model().swimlanes;
    int place = 0;
    for (int i = 0; i < lanes.size(); ++i)
        if (lanes[i].id == id)
            place = i;
    menu.addAction(QStringLiteral("Rename"), this, [this, id] { beginEditingSwimlane(id, std::nullopt); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Move Up"), this, [this, id, place] { run(ChartCommand::moveSwimlane(id, place - 1)); })
        ->setEnabled(place > 0);
    menu.addAction(QStringLiteral("Move Down"), this, [this, id, place] { run(ChartCommand::moveSwimlane(id, place + 1)); })
        ->setEnabled(place + 1 < lanes.size());
    menu.addSeparator();
    menu.addAction(QStringLiteral("Delete Swimlane"), this, &CanvasView::deleteSelection);
}

// Each marker as the clicked item carries it, acting on the selection it's part of: a flag
// checked when on, a level marker with its levels to pick from.
void CanvasView::addMarkersMenu(QMenu &menu, const GanttItem &clicked)
{
    QMenu *markers = menu.addMenu(QStringLiteral("Markers"));
    for (const MarkerDefinition &d : m_doc->model().markers) {
        std::optional<MarkerValue> current;
        for (const MarkerValue &v : clicked.markers)
            if (v.markerID == d.id)
                current = v;
        const QUuid markerID = d.id;
        const QString name = d.name;
        auto apply = [this, markerID, name](std::optional<int> level, bool on) {
            const QList<QUuid> ids = m_doc->selection().items;
            const QSet<QUuid> scope(ids.begin(), ids.end());
            m_doc->apply(on ? QStringLiteral("Mark %1").arg(name) : QStringLiteral("Clear %1").arg(name), [&](ChartModel &m) {
                if (on)
                    m.setMarker(markerID, scope, level);
                else
                    m.clearMarker(markerID, scope);
            });
        };
        if (d.kind == MarkerKind::Flag) {
            QAction *a = markers->addAction(d.name);
            a->setCheckable(true);
            a->setChecked(current.has_value());
            connect(a, &QAction::triggered, this, [apply](bool on) { apply(std::nullopt, on); });
        } else {
            QMenu *levels = markers->addMenu(d.name);
            QAction *none = levels->addAction(QStringLiteral("None"));
            none->setCheckable(true);
            none->setChecked(!current);
            connect(none, &QAction::triggered, this, [apply] { apply(std::nullopt, false); });
            for (int i = 0; i < d.levels.size(); ++i) {
                QAction *a = levels->addAction(d.levels[i]);
                a->setCheckable(true);
                a->setChecked(current && current->level == i);
                connect(a, &QAction::triggered, this, [apply, i] { apply(i, true); });
            }
        }
    }
}

// ---------------------------------------------------------------------------------------
// Palette drops

void CanvasView::dragEnterEvent(QDragEnterEvent *e)
{
    m_dropKind.reset();
    m_dropResource = QUuid();
    m_dropMarker = QUuid();
    if (e->mimeData()->hasFormat(QString::fromLatin1(MarkerPalette::kMarkerMime))) {
        m_dropMarker = QUuid::fromString(QString::fromUtf8(e->mimeData()->data(QString::fromLatin1(MarkerPalette::kMarkerMime))));
        if (m_doc->model().findMarker(m_dropMarker))
            e->acceptProposedAction();
        return;
    }
    if (e->mimeData()->hasFormat(QString::fromLatin1(ResourcePalette::kResourceMime))) {
        m_dropResource = QUuid::fromString(QString::fromUtf8(e->mimeData()->data(QString::fromLatin1(ResourcePalette::kResourceMime))));
        if (m_doc->model().findResource(m_dropResource))
            e->acceptProposedAction();
        return;
    }
    if (!e->mimeData()->hasFormat(QString::fromLatin1(Palette::kKindMime)))
        return;
    m_dropKind = Kinds::fromKey(QString::fromUtf8(e->mimeData()->data(QString::fromLatin1(Palette::kKindMime))));
    if (m_dropKind)
        e->acceptProposedAction();
}

void CanvasView::dragMoveEvent(QDragMoveEvent *e)
{
    // A marker lights up the item it would land on, with the same outline a resource uses.
    if (!m_dropMarker.isNull()) {
        const GanttItem *it = m_doc->model().find(itemAt(toPage(e->position())));
        const QUuid target = it && Markers::canCarry(it->kind) ? it->id : QUuid();
        if (target != m_dropResourceTarget) {
            m_dropResourceTarget = target;
            viewport()->update();
        }
        e->acceptProposedAction();
        return;
    }
    if (!m_dropResource.isNull()) {
        const QUuid target = resourceDropTarget(toPage(e->position()));
        if (target != m_dropResourceTarget) {
            m_dropResourceTarget = target;
            viewport()->update();
        }
        // Accepted everywhere, so releasing off a task just discards the drag quietly.
        e->acceptProposedAction();
        return;
    }
    if (!m_dropKind)
        return;
    // Only a positively confirmed non-summary kind may light a group's region.
    QUuid target;
    if (*m_dropKind != ItemKind::Summary && Kinds::isNestable(*m_dropKind)) {
        const auto [date, row] = landingFor(*m_dropKind, toPage(e->position()));
        const GanttItem item = GanttItem::make(*m_dropKind, date, row);
        ChartModel landed = m_doc->model();
        landed.items.push_back(item);
        target = Grouping::dropFor(m_doc->model(), landed, item.id, {}).to;
    }
    if (target != m_dropNestTarget || !target.isNull()) {
        m_dropNestTarget = target;
        m_dropPoint = toPage(e->position());
        viewport()->update();
    }
    e->acceptProposedAction();
}

void CanvasView::dragLeaveEvent(QDragLeaveEvent *)
{
    m_dropKind.reset();
    m_dropResource = QUuid();
    m_dropMarker = QUuid();
    m_dropResourceTarget = QUuid();
    m_dropNestTarget = QUuid();
    viewport()->update();
}

QUuid CanvasView::resourceDropTarget(const QPointF &page) const
{
    const GanttItem *it = m_doc->model().find(itemAt(page));
    return it && ChartModel::canAllocate(*it) ? it->id : QUuid();
}

void CanvasView::dropEvent(QDropEvent *e)
{
    if (!m_dropMarker.isNull()) {
        const QUuid marker = m_dropMarker;
        const GanttItem *it = m_doc->model().find(itemAt(toPage(e->position())));
        const QUuid target = it && Markers::canCarry(it->kind) ? it->id : QUuid();
        m_dropMarker = QUuid();
        m_dropResourceTarget = QUuid();
        viewport()->update();
        const MarkerDefinition *d = m_doc->model().findMarker(marker);
        if (!d || target.isNull())
            return;
        e->acceptProposedAction();
        // A level marker lands at its drop level.
        m_doc->apply(QStringLiteral("Mark %1").arg(d->name), [&](ChartModel &m) { m.setMarker(marker, {target}, d->clampedLevel({})); });
        select(Selection::ofItems({target}));
        setFocus(Qt::OtherFocusReason);
        return;
    }
    if (!m_dropResource.isNull()) {
        const QUuid resource = m_dropResource;
        const QUuid target = resourceDropTarget(toPage(e->position()));
        m_dropResource = QUuid();
        m_dropResourceTarget = QUuid();
        viewport()->update();
        const Resource *r = m_doc->model().findResource(resource);
        if (!r || target.isNull())
            return;
        e->acceptProposedAction();
        m_doc->apply(QStringLiteral("Allocate %1").arg(r->name), [&](ChartModel &m) { m.allocate(resource, target); });
        select(Selection::ofItems({target}));
        setFocus(Qt::OtherFocusReason);
        return;
    }
    const std::optional<ItemKind> kind = m_dropKind;
    const QUuid nest = m_dropNestTarget;
    m_dropKind.reset();
    m_dropNestTarget = QUuid();
    if (!kind)
        return;
    e->acceptProposedAction();
    const QUuid id = addItem(*kind, toPage(e->position()), nest);
    select(Selection::ofItems({id}));
    setFocus(Qt::OtherFocusReason);
    viewport()->update();
}

std::pair<QDate, int> CanvasView::landingFor(ItemKind kind, const QPointF &page) const
{
    const ChartMetrics cm = metrics();
    // Point-in-time kinds snap to the nearest day boundary; spans start on the day under the cursor.
    // A box, spanning whole days, snaps to the nearest one too.
    const bool instant = kind == ItemKind::Milestone || kind == ItemKind::TimeBar || kind == ItemKind::Box;
    const QDate date = instant ? cm.dateAtBoundary(page.x()) : cm.dateAt(page.x());
    const int row = std::max(0, int(std::floor(cm.rowAt(page.y()))));
    return {date, row};
}

QUuid CanvasView::addItem(ItemKind kind, const QPointF &page, const QUuid &nestUnder)
{
    const auto [date, row] = landingFor(kind, page);
    const QUuid id = addItemAt(kind, date, row, nestUnder);
    flashGroup(nestUnder);
    return id;
}

QUuid CanvasView::addItemAt(ItemKind kind, const QDate &date, int row, const QUuid &nestUnder, const QUuid &swimlane, int after)
{
    GanttItem item = GanttItem::make(kind, date, row);
    m_doc->apply(QStringLiteral("Add %1").arg(Kinds::displayName(kind)), [&](ChartModel &m) {
        item.name = Ops::uniqueName(m, kind);
        item.row = m.freeRowInSwimlane(swimlane, after).value_or(row);
        // A box goes behind everything already there, since it's usually framing it.
        if (kind == ItemKind::Box)
            m.items.insert(m.items.begin(), item);
        else
            m.items.push_back(item);
        if (!nestUnder.isNull())
            Grouping::join(m, {item.id}, nestUnder);
        Ops::extendBounds(m);
        // An annotation dropped beside a task, milestone, or summary glues itself to it.
        Anchors::reevaluate(m, {item.id});
    });
    return item.id;
}

void CanvasView::insertKind(ItemKind kind)
{
    // Added without a drag (Insert menu, palette double-click): the row after the last one in
    // use, from where the selected schedule item finishes or the first weekday in view (v0.68).
    const ChartModel &m = m_doc->model();
    const QList<QUuid> selected = m_doc->selection().items;
    const ChartMetrics cm = metrics();
    const double left = std::max(visiblePageRect().left(), cm.leadingWidth);
    const QDate firstVisible = QDate::fromJulianDay(std::llround(std::ceil(cm.absoluteDayAt(left) - 1e-6)));
    const ChartModel::InsertionPoint at = m.insertionPoint(selected.size() == 1 ? selected.first() : QUuid(),
                                                           int(m.projectStart.daysTo(firstVisible)));
    // With a swimlane selected, or something in one, it goes in that.
    const GanttItem *beside = selected.size() == 1 ? m.find(selected.first()) : nullptr;
    QUuid swimlane = m_doc->selection().swimlane;
    if (beside && beside->kind != ItemKind::TimeBar)
        swimlane = Swimlanes::idAt(m.swimlanes, beside->row);
    const QUuid id = addItemAt(kind, m.projectStart.addDays(at.day), at.row, {}, swimlane, beside ? beside->row : -1);
    select(Selection::ofItems({id}));
    // The canvas takes the keyboard, so typing names the new object at once.
    window()->activateWindow();
    setFocus(Qt::OtherFocusReason);
    viewport()->update();
}

void CanvasView::insertSwimlane()
{
    QSet<QUuid> known;
    for (const Swimlane &lane : m_doc->model().swimlanes)
        known.insert(lane.id);
    run(ChartCommand::addSwimlane(selectedIDs(), m_doc->selection().swimlane));
    for (const Swimlane &lane : m_doc->model().swimlanes)
        if (!known.contains(lane.id)) {
            select(Selection::ofSwimlane(lane.id));
            break;
        }
    window()->activateWindow();
    setFocus(Qt::OtherFocusReason);
}

void CanvasView::insertSwimlanesFromPhases() { run(ChartCommand::swimlanesFromPhases()); }

// ---------------------------------------------------------------------------------------
// Commands

void CanvasView::select(const Selection &s)
{
    m_doc->setSelection(s);
    viewport()->update();
}

bool CanvasView::hasSelection() const { return !m_doc->selection().items.isEmpty(); }

void CanvasView::copySelection() { putSelectionOnClipboard(false); }

void CanvasView::putSelectionOnClipboard(bool isCut)
{
    const QList<QUuid> ids = m_doc->selection().items;
    if (ids.isEmpty())
        return;
    QMimeData *mime = ClipboardExport::selectionMimeData(m_doc->model(), ids, isCut);
    m_lastPastePayload = mime->data(QString::fromLatin1(ClipboardExport::kItemsMime));
    m_pasteCount = 0;
    QGuiApplication::clipboard()->setMimeData(mime);
}

void CanvasView::cutSelection()
{
    // A locked object stays: only the rest is copied and removed.
    const Selection sel = m_doc->selection();
    QList<QUuid> unlocked = sel.items;
    unlocked.removeIf([&](const QUuid &id) { const GanttItem *it = m_doc->model().find(id); return it && it->isLocked; });
    if (unlocked.isEmpty())
        return;
    if (unlocked.size() != sel.items.size())
        m_doc->setSelection(Selection::ofItems(unlocked));
    putSelectionOnClipboard(true);
    // The clipboard copy stays where it was, so the first paste lands in place.
    m_pasteCount = -1;
    deleteSelection();
}

void CanvasView::paste()
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    const QString format = QString::fromLatin1(ClipboardExport::kItemsMime);
    if (!mime || !mime->hasFormat(format))
        return;
    const QByteArray bytes = mime->data(format);
    if (bytes == m_lastPastePayload) {
        ++m_pasteCount;
    } else {
        m_lastPastePayload = bytes;
        m_pasteCount = 1;
    }
    const QJsonObject payload = QJsonDocument::fromJson(bytes).object();
    const int offset = m_pasteCount;
    QList<QUuid> ids;
    m_doc->apply(QStringLiteral("Paste"), [&](ChartModel &m) {
        // What was cut is the same object put back, so it goes on standing for its issue.
        ids = Ops::pasteSubset(m, payload, offset, offset, [&](const ExternalRef &ref) {
            return payload[QStringLiteral("cut")].toBool() && External::canKeep(m_doc->project(), ref);
        });
        Ops::extendBounds(m);
    });
    if (!ids.isEmpty())
        select(Selection::ofItems(ids));
}

void CanvasView::deleteSelection()
{
    const Selection sel = m_doc->selection();
    if (!sel.dependency.isNull()) {
        m_doc->apply(QStringLiteral("Delete Relationship"), [&](ChartModel &m) {
            m.dependencies.removeIf([&](const Dependency &d) { return d.id == sel.dependency; });
        });
        select(Selection::ofBackground());
        return;
    }
    if (!sel.swimlane.isNull()) {
        // Only the swimlane: what's in it stays where it is.
        run(ChartCommand::deleteSwimlane(sel.swimlane));
        select(Selection::ofBackground());
        return;
    }
    if (sel.items.isEmpty())
        return;
    QSet<QUuid> ids(sel.items.begin(), sel.items.end());
    // A locked object isn't deleted by hand; if that's all there is, nothing happens.
    ids.removeIf([&](const QUuid &id) { const GanttItem *it = m_doc->model().find(id); return it && it->isLocked; });
    if (ids.isEmpty())
        return;
    const QList<QUuid> kept = [&] {
        QList<QUuid> left;
        for (const QUuid &id : sel.items)
            if (!ids.contains(id))
                left.push_back(id);
        return left;
    }();
    m_doc->apply(ids.size() > 1 ? QStringLiteral("Delete Items") : QStringLiteral("Delete"),
                 [&](ChartModel &m) { Ops::deleteItems(m, ids); });
    select(kept.isEmpty() ? Selection::ofBackground() : Selection::ofItems(kept));
}

bool CanvasView::canToggleLock() const { return !m_doc->selection().items.isEmpty(); }

bool CanvasView::selectionIsLocked() const
{
    const QList<QUuid> ids = m_doc->selection().items;
    if (ids.isEmpty())
        return false;
    for (const QUuid &id : ids)
        if (const GanttItem *it = m_doc->model().find(id); it && !it->isLocked)
            return false;
    return true;
}

void CanvasView::toggleLock()
{
    const QList<QUuid> ids = m_doc->selection().items;
    if (ids.isEmpty())
        return;
    const bool lock = !selectionIsLocked();
    const QString name = lock ? (ids.size() > 1 ? QStringLiteral("Lock Objects") : QStringLiteral("Lock"))
                              : (ids.size() > 1 ? QStringLiteral("Unlock Objects") : QStringLiteral("Unlock"));
    m_doc->apply(name, [&](ChartModel &m) {
        for (const QUuid &id : ids)
            if (GanttItem *it = m.find(id))
                it->isLocked = lock;
    });
    viewport()->update();
}

void CanvasView::selectAll()
{
    QList<QUuid> ids;
    const Folding folding = Folding::compute(m_doc->model());
    for (const GanttItem &it : m_doc->model().items)
        if (!folding.filteredOut.contains(it.id))
            ids.push_back(it.id);
    select(ids.isEmpty() ? Selection::ofBackground() : Selection::ofItems(ids));
}

void CanvasView::copyChart() { QGuiApplication::clipboard()->setMimeData(ClipboardExport::chartMimeData(m_doc->model())); }

bool CanvasView::canGroup() const { return Ops::canGroup(m_doc->model(), m_doc->selection().items); }

bool CanvasView::canUngroup() const
{
    for (const QUuid &id : m_doc->selection().items)
        if (const GanttItem *it = m_doc->model().find(id); it && it->kind == ItemKind::Summary)
            return true;
    return false;
}

bool CanvasView::canRemoveFromSummary() const
{
    for (const QUuid &id : m_doc->selection().items)
        if (const GanttItem *it = m_doc->model().find(id); it && !it->parent.isNull())
            return true;
    return false;
}

bool CanvasView::canIndent() const { return Ops::canIndent(m_doc->model(), m_doc->selection().items); }
bool CanvasView::canOutdent() const { return Ops::canOutdent(m_doc->model(), m_doc->selection().items); }

void CanvasView::indentSelection()
{
    if (!canIndent())
        return;
    const QList<QUuid> ids = m_doc->selection().items;
    QList<QUuid> joined;
    m_doc->apply(QStringLiteral("Indent"), [&](ChartModel &m) { joined = Ops::indent(m, ids); });
    if (!joined.isEmpty())
        flashGroup(joined.first());
}

void CanvasView::outdentSelection()
{
    if (!canOutdent())
        return;
    const QList<QUuid> ids = m_doc->selection().items;
    m_doc->apply(QStringLiteral("Outdent"), [&](ChartModel &m) { Ops::outdent(m, ids); });
    if (const GanttItem *it = m_doc->model().find(ids.first()))
        flashGroup(it->parent);
}

QList<QUuid> CanvasView::collapseTargets() const
{
    const ChartModel &m = m_doc->model();
    QList<QUuid> out, holding;
    if (m.isFiltered())
        return out; // nothing is collapsed (see Folding)
    for (const QUuid &id : m_doc->selection().items) {
        const GanttItem *it = m.find(id);
        if (!it)
            continue;
        if (Ops::canCollapse(m, id))
            out << id;
        else if (!it->parent.isNull() && !holding.contains(it->parent))
            holding << it->parent;
    }
    return out.isEmpty() ? holding : out;
}

bool CanvasView::selectionIsCollapsed() const
{
    const QList<QUuid> targets = collapseTargets();
    return !targets.isEmpty() && std::all_of(targets.cbegin(), targets.cend(), [&](const QUuid &id) { return m_doc->model().find(id)->isCollapsed; });
}

bool CanvasView::canCollapseAll() const
{
    if (m_doc->model().isFiltered())
        return false;
    const QList<QUuid> all = Ops::collapsible(m_doc->model());
    return std::any_of(all.cbegin(), all.cend(), [&](const QUuid &id) { return !m_doc->model().find(id)->isCollapsed; });
}

bool CanvasView::canExpandAll() const
{
    if (m_doc->model().isFiltered())
        return false;
    const QList<GanttItem> &items = m_doc->model().items;
    return std::any_of(items.cbegin(), items.cend(), [](const GanttItem &it) { return it.isCollapsed; });
}

void CanvasView::setCollapsed(const QList<QUuid> &summaries, bool collapsed)
{
    if (summaries.isEmpty())
        return;
    const QString name = summaries.size() > 1 && summaries == Ops::collapsible(m_doc->model())
        ? (collapsed ? QStringLiteral("Collapse All") : QStringLiteral("Expand All"))
        : (collapsed ? QStringLiteral("Collapse") : QStringLiteral("Expand"));
    m_doc->apply(name, [&](ChartModel &m) { Ops::setCollapsed(m, summaries, collapsed); });
}

void CanvasView::toggleCollapse() { setCollapsed(collapseTargets(), !selectionIsCollapsed()); }
void CanvasView::collapseAll() { setCollapsed(Ops::collapsible(m_doc->model()), true); }
void CanvasView::expandAll() { setCollapsed(Ops::collapsible(m_doc->model()), false); }

void CanvasView::showOutlineLevel(int level)
{
    if (Ops::outlineLevel(m_doc->model()) == level)
        return;
    m_doc->apply(QStringLiteral("Show Level %1").arg(level), [&](ChartModel &m) { Ops::setOutlineLevel(m, level); });
}

QRectF CanvasView::collapseArrow(const GanttItem &it, const ChartMetrics &cm) const
{
    const QRectF f = Geometry::frame(it, cm);
    return QRectF(f.left() - 21, cm.yForRow(it.row + 0.5) - 9, 18, 18);
}

bool CanvasView::showsCollapseArrow(const GanttItem &it) const
{
    return it.kind == ItemKind::Summary && !m_doc->model().isFiltered()
        && (it.isCollapsed || ((it.id == m_hovered || m_doc->selection().contains(it.id)) && Ops::canCollapse(m_doc->model(), it.id)));
}

QUuid CanvasView::collapseArrowAt(const QPointF &page) const
{
    const ChartModel &m = m_doc->model();
    const ChartMetrics cm = metrics();
    for (const GanttItem &it : m.items)
        if (it.kind == ItemKind::Summary && !cm.folding.isHidden(it.id) && showsCollapseArrow(it) && collapseArrow(it, cm).contains(page))
            return it.id;
    return {};
}

void CanvasView::paintCollapseArrows(QPainter &p, const ChartModel &m, const ChartMetrics &cm)
{
    const bool idle = m_gesture.mode == Mode::None || m_gesture.mode == Mode::Pending;
    p.save();
    for (const GanttItem &it : m.items) {
        if (it.kind != ItemKind::Summary || cm.folding.isHidden(it.id) || !showsCollapseArrow(it) || !(idle || it.isCollapsed))
            continue;
        const QRectF r = collapseArrow(it, cm);
        const QPointF c = r.center();
        p.setPen(QPen(QColor(0xB8, 0xBE, 0xC8), 1));
        p.setBrush(Qt::white);
        p.drawEllipse(r.adjusted(1, 1, -1, -1));
        QPen pen(it.isCollapsed ? kAccent : QColor(0x5B, 0x62, 0x70), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        if (it.isCollapsed)
            p.drawPolyline(QPolygonF{c + QPointF(-1.5, -3.5), c + QPointF(2, 0), c + QPointF(-1.5, 3.5)});
        else
            p.drawPolyline(QPolygonF{c + QPointF(-3.5, -1.5), c + QPointF(0, 2), c + QPointF(3.5, -1.5)});
    }
    p.restore();
}

bool CanvasView::focusNextPrevChild(bool next)
{
    // With something selected, Tab and Shift+Tab indent and outdent. Escape clears the
    // selection, and Tab then moves between the window's controls as usual.
    if (!m_doc->selection().items.isEmpty())
        return false;
    return QAbstractScrollArea::focusNextPrevChild(next);
}

void CanvasView::flashGroup(const QUuid &summary)
{
    m_flash.stop();
    m_flashGroup = summary;
    if (!summary.isNull())
        m_flash.start();
    viewport()->update();
}

void CanvasView::groupSelection()
{
    const QList<QUuid> ids = m_doc->selection().items;
    QUuid summary;
    m_doc->apply(QStringLiteral("Group"), [&](ChartModel &m) { summary = Ops::group(m, ids); });
    if (!summary.isNull()) {
        select(Selection::ofItems({summary}));
        flashGroup(summary);
    }
}

void CanvasView::ungroupSelection()
{
    const QList<QUuid> ids = m_doc->selection().items;
    QList<QUuid> freed;
    m_doc->apply(QStringLiteral("Ungroup"), [&](ChartModel &m) {
        for (const QUuid &id : ids) {
            const GanttItem *it = m.find(id);
            if (!it || it->kind != ItemKind::Summary)
                continue;
            freed += m.childrenOf(id);
            Ops::ungroup(m, id);
        }
    });
    if (!freed.isEmpty())
        select(Selection::ofItems(freed));
}

void CanvasView::removeSelectionFromSummary()
{
    const QList<QUuid> ids = m_doc->selection().items;
    m_doc->apply(QStringLiteral("Remove from Summary Task"), [&](ChartModel &m) {
        for (const QUuid &id : ids)
            Ops::setParent(m, id, QUuid());
    });
}

void CanvasView::bringToFront()
{
    const QList<QUuid> ids = m_doc->selection().items;
    m_doc->apply(QStringLiteral("Bring to Front"), [&](ChartModel &m) { Ops::bringToFront(m, QSet<QUuid>(ids.begin(), ids.end())); });
}

void CanvasView::sendToBack()
{
    const QList<QUuid> ids = m_doc->selection().items;
    m_doc->apply(QStringLiteral("Send to Back"), [&](ChartModel &m) { Ops::sendToBack(m, QSet<QUuid>(ids.begin(), ids.end())); });
}

void CanvasView::setZoom(double zoom, double rowScale, const QPoint &anchor, bool commit)
{
    zoom = std::clamp(zoom, ChartMetrics::kMinZoom, ChartMetrics::kMaxZoom);
    rowScale = std::clamp(rowScale, ChartMetrics::kMinRowScale, ChartMetrics::kMaxRowScale);
    const ChartMetrics before = metrics();
    const QPointF p0 = toPage(anchor);
    const double column = before.columnAt(p0.x());
    const double row = before.rowAt(p0.y());

    if (commit) {
        m_preview.reset();
        m_doc->apply(QStringLiteral("Zoom"), [&](ChartModel &m) {
            m.zoom = zoom;
            m.rowScale = rowScale;
        }, QStringLiteral("zoom"));
    } else {
        ChartModel m = m_doc->model();
        m.zoom = zoom;
        m.rowScale = rowScale;
        m_preview = m;
    }
    updateScrollRanges();
    const ChartMetrics after = metrics();
    const QPointF content = pageOrigin() + QPointF(after.xForColumn(column), after.yForRow(row));
    horizontalScrollBar()->setValue(int(std::lround(content.x() - anchor.x())));
    verticalScrollBar()->setValue(int(std::lround(content.y() - anchor.y())));
    positionEditor();
    viewport()->update();
    emit zoomChanged();
}

QString CanvasView::chipTooltipAt(const QPointF &page) const
{
    const ChartModel &m = displayedModel();
    if (!m.showsMarkers)
        return {};
    const ChartMetrics cm = metrics();
    // Topmost first, as the canvas draws later items over earlier ones.
    for (auto it = m.items.crbegin(); it != m.items.crend(); ++it) {
        const QVector<AppliedMarker> markers = m.appliedMarkers(*it);
        if (markers.isEmpty())
            continue;
        const QRectF frame = Geometry::frame(*it, cm);
        const MarkerRender::ChipLayout chips = MarkerRender::chipLayout(markers, it->kind, frame.size());
        const QVector<QRectF> squares = chips.slotRects(frame);
        for (int i = 0; i < squares.size(); ++i) {
            if (!squares[i].contains(page))
                continue;
            if (i < chips.shown.size())
                return chips.shown[i].tooltip();
            QStringList hidden;
            for (int j = int(chips.shown.size()); j < markers.size(); ++j)
                hidden << markers[j].definition.describe(markers[j].value);
            return hidden.join(QLatin1Char('\n'));
        }
    }
    return {};
}

void CanvasView::zoomKeepingEdge(double zoom, bool keepRight, bool commit)
{
    const QRect r = viewport()->rect();
    setZoom(zoom, m_doc->model().rowScale, QPoint(keepRight ? r.right() : r.left(), r.center().y()), commit);
}

void CanvasView::zoomBy(double factor)
{
    const ChartModel &m = m_doc->model();
    setZoom(m.zoom * factor, m.rowScale, viewport()->rect().center(), true);
}

void CanvasView::rowScaleBy(double factor)
{
    const ChartModel &m = m_doc->model();
    setZoom(m.zoom, m.rowScale * factor, viewport()->rect().center(), true);
}

void CanvasView::resetZoom() { setZoom(1.0, 1.0, viewport()->rect().center(), true); }

void CanvasView::zoomToFit()
{
    if (!canZoomToFit())
        return;
    commitEditing();
    constexpr double kPad = 24, kMaxFit = 2.0;
    double room = std::max(100.0, viewport()->width() - 2 * kPad);
    const ChartModel &m = m_doc->model();
    const Folding folding = Folding::compute(m);
    double first = std::numeric_limits<double>::max(), last = std::numeric_limits<double>::lowest();
    for (const GanttItem &it : m.items) {
        // Notes aren't measured in days, and a glued one's day changes with the zoom.
        if (Kinds::hasPointWidth(it.kind) || folding.filteredOut.contains(it.id))
            continue;
        first = std::min(first, TimeScale::column(double(it.start.toJulianDay()), m.page.hidesWeekends));
        last = std::max(last, TimeScale::column(double(std::max(m.seriesFinish(it), it.start.addDays(1)).toJulianDay()), m.page.hidesWeekends));
    }
    QList<QUuid> schedule;
    for (const GanttItem &it : m.items)
        if (Kinds::isSchedule(it.kind))
            schedule << it.id;
    auto rectAt = [&m](double zoom, const QList<QUuid> &ids) {
        ChartModel trial = m;
        trial.zoom = zoom;
        Anchors::settle(trial, m); // as committing it will, which can widen the page
        const ChartMetrics cm = ChartMetrics::forModel(trial);
        QRectF r = ChartPicture::contentRect(trial, cm, ids);
        // Swimlane headings are in view even when it's the schedule alone that's fitted.
        if (!ids.isEmpty() && cm.swimlaneWidth > 0)
            r.setLeft(std::min(0.0, r.left()));
        return r;
    };
    // The items' days alone set the most it can be. Labels and notes keep their size in points
    // at every zoom, so what they add is found by trying. Notes may cost the plan a quarter
    // of its size; when they need more, they may run past the edge, and it's the schedule and
    // its labels that are fitted, at no less than half. The padding gives way before the notes
    // do: ones that fit the canvas without it are taken in, not cut off at its edge.
    const double most = std::clamp(room / (std::max(1.0, last - first) * ChartMetrics::kBaseDayWidth), ChartMetrics::kMinZoom, kMaxFit);
    const double least = std::max(ChartMetrics::kMinZoom, most / 2);
    QList<QUuid> fitted;
    if (!schedule.isEmpty()) {
        const double withNotes = rectAt(std::max(least, most * 0.75), {}).width();
        if (withNotes > std::max(room, double(viewport()->width())))
            fitted = schedule;
        else
            room = std::max(room, withNotes);
    }
    double zoom = most;
    if (rectAt(most, fitted).width() > room) {
        zoom = least;
        for (double over = most; over - zoom > most / 500;) {
            const double mid = (zoom + over) / 2;
            (rectAt(mid, fitted).width() <= room ? zoom : over) = mid;
        }
    }
    const QRectF content = rectAt(zoom, fitted);
    setZoom(zoom, m.rowScale, viewport()->rect().center(), true);
    // Centred, or from its start when it's still too wide.
    scrollToPage(QPointF(content.width() > room ? content.left() - kPad : content.center().x() - viewport()->width() / 2.0, -kMargin));
}

bool CanvasView::canGoToToday(const QDate &today) const
{
    const ChartMetrics cm = metrics();
    return today >= cm.origin && today < cm.origin.addDays(cm.dayCount);
}

void CanvasView::goToToday(const QDate &today)
{
    if (!canGoToToday(today))
        return;
    const QRectF visible = visiblePageRect();
    scrollToPage(QPointF(metrics().xForDate(today) - visible.width() / 2, visible.top()));
}

void CanvasView::setOutlines(const QVector<GitLab::Outline> &outlines)
{
    m_outlines = outlines;
    viewport()->update();
}

void CanvasView::showSelection(bool behindList)
{
    const ChartMetrics mx = metrics();
    std::optional<QRectF> first;
    for (const QUuid &id : m_doc->selection().items)
        if (const GanttItem *it = m_doc->model().find(id))
            if (const QRectF r = Geometry::frame(*it, mx); !first || r.left() < first->left())
                first = r;
    const QRectF visible = visiblePageRect();
    if (first && behindList) {
        // With where GitLab has it, if both fit across.
        QRectF both = *first;
        for (const GitLab::Outline &o : std::as_const(m_outlines))
            if (const GanttItem *it = m_doc->model().find(o.item); it && m_doc->selection().items.contains(o.item))
                both |= ChartRenderer::gitlabOutlineRect(o, *it, mx);
        const double left = both.width() < visible.width() * 0.9 ? both.center().x() - visible.width() / 2 : first->left() - visible.width() / 4;
        scrollToPage(QPointF(left, first->bottom() - visible.height() * 0.93));
    } else if (first) {
        // Its row has to be clear of the canvas's top and bottom edges, not just its corner in view.
        const double inset = std::min(40.0, visible.height() / 4);
        const QRectF clear = visible.adjusted(0, inset, 0, -inset);
        if (clear.contains(first->topLeft()) && clear.contains(QPointF(first->left(), std::min(first->bottom(), first->top() + 40))))
            return;
        scrollToPage(QPointF(first->left() - visible.width() / 4, first->center().y() - visible.height() / 3));
    }
}

// ---------------------------------------------------------------------------------------
// In-place editing

void CanvasView::editSelectedLabel()
{
    const Selection &sel = m_doc->selection();
    if (sel.items.size() == 1)
        beginEditing(sel.items.first(), std::nullopt);
}

void CanvasView::beginEditing(const QUuid &id, const std::optional<QString> &replacement)
{
    const GanttItem *it = m_doc->model().find(id);
    // A box has no label to edit: its name is changed in the inspector.
    if (!it || it->kind == ItemKind::Box)
        return;
    if (m_editor)
        commitEditing();
    m_editingId = id;
    auto *ed = new InlineEditor(viewport());
    m_editor = ed;
    ed->multiline = Kinds::isMultiline(it->kind);
    const TextRender::LabelStyle style = TextRender::labelStyle(*it, m_doc->model().theme, viewport());
    ed->setFont(style.font);
    ed->setLineWrapMode(ed->multiline ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    Qt::Alignment align = Qt::AlignHCenter;
    if (it->kind == ItemKind::Milestone || it->kind == ItemKind::Summary || it->kind == ItemKind::TimeBar)
        align = Qt::AlignLeft;
    else if (it->effectiveHAlign() == HAlign::Left)
        align = Qt::AlignLeft;
    else if (it->effectiveHAlign() == HAlign::Right)
        align = Qt::AlignRight;
    openEditor(ed, replacement.value_or(it->name), align, !replacement);
}

void CanvasView::beginEditingSwimlane(const QUuid &id, const std::optional<QString> &replacement)
{
    const auto lanes = SwimlaneLayout::layout(m_doc->model(), metrics());
    if (!lanes || !lanes->find(id))
        return;
    if (m_editor)
        commitEditing();
    select(Selection::ofSwimlane(id));
    m_editingId = id;
    auto *ed = new InlineEditor(viewport());
    m_editor = ed;
    // Return commits, as for a task, though a long name wraps as its heading does.
    ed->multiline = false;
    ed->setFont(lanes->font(viewport()));
    ed->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    openEditor(ed, replacement.value_or(m_doc->model().findSwimlane(id)->name), Qt::AlignHCenter, !replacement);
    connect(ed, &QPlainTextEdit::textChanged, this, &CanvasView::positionEditor);
}

void CanvasView::openEditor(InlineEditor *ed, const QString &text, Qt::Alignment align, bool selectAll)
{
    ed->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ed->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ed->setStyleSheet(QStringLiteral("QPlainTextEdit { background: white; color: black; border: 1.5px solid #2F7CF6;"
                                     " border-radius: 3px; }"));
    ed->document()->setDocumentMargin(2);
    QTextOption opt = ed->document()->defaultTextOption();
    opt.setAlignment(align);
    ed->document()->setDefaultTextOption(opt);

    ed->setPlainText(text);
    if (selectAll)
        ed->selectAll();
    else
        ed->moveCursor(QTextCursor::End);
    connect(ed, &InlineEditor::commitRequested, this, &CanvasView::commitEditing);
    connect(ed, &InlineEditor::cancelRequested, this, &CanvasView::cancelEditing);
    positionEditor();
    ed->show();
    ed->setFocus(Qt::OtherFocusReason);
    updateGroupButton();
}

void CanvasView::updateGroupButton()
{
    if (!m_groupButton)
        return;
    // Two or more things to group, not counting what a selected summary already holds.
    const ChartModel &m = m_doc->model();
    const QList<QUuid> &selected = m_doc->selection().items;
    QRectF around;
    int count = 0;
    if (m_gesture.mode == Mode::None && !m_editor && selected.size() >= 2) {
        const QSet<QUuid> set(selected.begin(), selected.end());
        const ChartMetrics cm = metrics();
        for (const QUuid &id : selected) {
            const GanttItem *it = m.find(id);
            if (!it || !Kinds::isNestable(it->kind))
                continue;
            around = around.united(Geometry::frame(*it, cm));
            bool held = false;
            for (const GanttItem *p = m.find(it->parent); p && !held; p = m.find(p->parent))
                held = set.contains(p->id);
            count += held ? 0 : 1;
        }
    }
    const QRectF view = viewport()->rect();
    const QRectF seen = QRectF(toViewport(around.topLeft()), around.size()).intersected(view);
    if (count < 2 || seen.isEmpty()) {
        m_groupButton->hide();
        return;
    }
    // Above the selection, where the summary will go; below it when that would cover the
    // dates or run off the top; and always within the window.
    constexpr double kGap = 12, kEdge = 8;
    const QSizeF size = m_groupButton->sizeHint();
    const double ceiling = std::max(kEdge, toViewport(QPointF(0, metrics().gridTop())).y());
    double y = seen.top() - kGap - size.height();
    if (y < ceiling)
        y = seen.bottom() + kGap;
    y = std::max(kEdge, std::min(y, view.bottom() - kEdge - size.height()));
    const double x = std::max(kEdge, std::min(seen.center().x() - size.width() / 2, view.right() - kEdge - size.width()));
    m_groupButton->setGeometry(QRect(QPointF(x, y).toPoint(), size.toSize()));
    m_groupButton->show();
    m_groupButton->raise();
}

void CanvasView::positionEditor()
{
    if (!m_editor)
        return;
    if (const auto lanes = SwimlaneLayout::layout(displayedModel(), metrics())) {
        if (const SwimlaneLayout::Block *block = lanes->find(m_editingId)) {
            // As tall as what's typed, in the heading's middle, where the name is drawn.
            const int lines = int(SwimlaneLayout::wrap(m_editor->toPlainText(), lanes->fontSize, lanes->width - SwimlaneLayout::kPadding * 2,
                                                       1000, lanes->fontFamily).size());
            const QRectF most = block->rect.adjusted(3, 3, -3, -3);
            const double h = std::min(most.height(), std::max(1, lines) * QFontMetricsF(m_editor->font()).lineSpacing() + 8);
            const QRectF r(most.left(), most.center().y() - h / 2, most.width(), h);
            m_editor->setGeometry(QRectF(toViewport(r.topLeft()), r.size()).toAlignedRect());
            return;
        }
    }
    const GanttItem *it = displayedModel().find(m_editingId);
    if (!it)
        return;
    const ChartMetrics cm = metrics();
    QRectF r = Geometry::labelRect(*it, cm);
    // A schedule item's label is edited where it's drawn: beside, before, or above its shape.
    if (const auto placed = LabelPlacement::place(displayedModel(), *it, cm); placed && !placed->rect.isNull()) {
        r = placed->rect;
    } else if (placed && placed->spot == LabelPlacement::Spot::Hidden && it->kind != ItemKind::Task) {
        // A hidden label (the label column's, say) is still renamed somewhere: above the
        // shape, where a milestone's usually sits.
        const QRectF f = Geometry::frame(*it, cm);
        r = QRectF(f.center().x() - LabelPlacement::kAboveWidth / 2, f.top() - 19, LabelPlacement::kAboveWidth, 14);
    }
    if (Kinds::isRotatable(it->kind))
        r.moveCenter(Geometry::rotation(*it, cm).map(r.center()));
    const QFontMetricsF fm(m_editor->font());
    if (!m_editor->multiline) {
        const double h = fm.height() + 10;
        r = QRectF(r.left(), r.center().y() - h / 2, std::max(r.width(), 90.0), h);
    } else {
        r.setWidth(std::max(r.width(), 90.0));
        r.setHeight(std::max(r.height(), fm.height() * 2 + 10));
    }
    m_editor->setGeometry(QRectF(toViewport(r.topLeft()), r.size()).toAlignedRect());
}

void CanvasView::commitEditing()
{
    if (!m_editor)
        return;
    InlineEditor *ed = m_editor;
    const QUuid id = m_editingId;
    QString text = ed->toPlainText();
    if (!ed->multiline)
        text.replace(QLatin1Char('\n'), QLatin1Char(' '));
    m_editor = nullptr;
    m_editingId = QUuid();
    ed->disconnect(this);
    ed->hide();
    ed->deleteLater();
    if (m_doc->model().findSwimlane(id)) {
        m_doc->apply(QStringLiteral("Rename Swimlane"), [&](ChartModel &m) { m.renameSwimlane(id, text); });
    } else {
        m_doc->apply(QStringLiteral("Rename"), [&](ChartModel &m) {
            if (GanttItem *it = m.find(id))
                it->name = text;
        });
    }
    setFocus(Qt::OtherFocusReason);
    updateGroupButton();
}

void CanvasView::cancelEditing()
{
    if (!m_editor)
        return;
    InlineEditor *ed = m_editor;
    m_editor = nullptr;
    m_editingId = QUuid();
    ed->disconnect(this);
    ed->hide();
    ed->deleteLater();
    setFocus(Qt::OtherFocusReason);
    updateGroupButton();
}

// ---------------------------------------------------------------------------------------
// Painting

void CanvasView::paintEvent(QPaintEvent *e)
{
    QPainter p(viewport());
    p.fillRect(e->rect(), workspaceColor(palette()));

    const ChartModel &m = displayedModel();
    const ChartMetrics cm = metrics();
    const QPointF origin = toViewport(QPointF(0, 0));
    const QRectF pageV(origin, cm.size());

    // Soft drop shadow under the floating page.
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    for (int i = 6; i >= 1; --i) {
        p.setBrush(QColor(0, 0, 0, 7));
        p.drawRoundedRect(pageV.translated(0, 2).adjusted(-i, -i, i, i), i, i);
    }

    p.translate(origin);
    const QRectF clip = QRectF(e->rect()).translated(-origin).intersected(QRectF(QPointF(0, 0), cm.size()));
    p.save();
    p.setClipRect(QRectF(QPointF(0, 0), cm.size()));
    RenderOptions opt;
    opt.clip = clip;
    // The canvas draws its own headings and label column (below), over its handles and
    // outlines, and so that a width being dragged shows live.
    opt.leadingBands = false;
    const QSet<QUuid> selected(m_doc->selection().items.begin(), m_doc->selection().items.end());
    opt.selected = &selected;
    // What Copy Chart, printing, and export will capture: the title block's text is anchored
    // to its content (kept on the page here, as the Mac's canvas keeps it), and a slide frame
    // outlines the content grown to the slide's shape.
    const bool framed = m.page.slideFrame != SlideFrame::None;
    const QRectF content = framed || cm.titleBlockHeight > 0 ? ChartPicture::contentRect(m, cm) : QRectF();
    const QRectF picture = framed ? ChartPicture::framed(content, m.page.slideFrame) : content;
    if (!content.isNull()) {
        opt.anchor = content;
        opt.anchor.setLeft(std::max(0.0, content.left()));
        opt.anchor.setRight(std::min(cm.width(), content.right()));
    }
    opt.outlines = &m_outlines;
    ChartRenderer::paint(p, m, cm, opt);
    p.restore();

    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QColor(0xC4, 0xC7, 0xCC));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(QPointF(-0.5, -0.5), cm.size() + QSizeF(0, 0)));
    p.setRenderHint(QPainter::Antialiasing, true);
    if (framed) {
        // The slide frame: a faint dashed outline, drawn over the page rather than as part of
        // it, so it's never itself captured, and never hit-tested.
        QPen pen(withAlpha(kAccent, 115), 1, Qt::CustomDashLine);
        pen.setDashPattern({6, 4});
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(picture);
    }
    paintOverlays(p, m, cm);
    paintLabelColumn(p, m, cm);
    paintSwimlaneHeadings(p, m, cm);
    paintGroupTag(p, m, cm);
}

void CanvasView::paintSwimlaneHeadings(QPainter &p, const ChartModel &m, const ChartMetrics &cm)
{
    const auto lanes = SwimlaneLayout::layout(m, cm);
    if (!lanes)
        return;
    SwimlaneLayout::paintHeadings(p, *lanes);
    if (const SwimlaneLayout::Block *block = lanes->find(m_doc->selection().swimlane)) {
        p.setPen(QPen(kAccent, 2.5, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.setBrush(Qt::NoBrush);
        p.drawRect(block->rect.adjusted(1.25, 1.75, -1.25, -1.75));
    }
}

void CanvasView::paintLabelColumn(QPainter &p, const ChartModel &m, const ChartMetrics &cm)
{
    // During a gesture the column follows the preview, at the committed column's place.
    std::optional<LabelColumn::Layout> previewed;
    if (m_preview)
        previewed = LabelColumn::layout(m, cm);
    const LabelColumn::Layout *layout = m_preview ? (previewed ? &*previewed : nullptr) : (m_labelColumn ? &*m_labelColumn : nullptr);
    const QRectF r = labelColumnRect();
    if (!layout || r.isNull())
        return;
    p.save();
    p.resetTransform();
    p.translate(toViewport(QPointF(0, 0)));
    LabelColumn::paint(p, m, cm, *layout, r.left());
    p.restore();
}

void CanvasView::paintHandles(QPainter &p, const GanttItem &it, const ChartMetrics &cm, bool light)
{
    const QColor edge = light ? withAlpha(kAccent, 130) : kAccent;
    const QColor fill = light ? QColor(255, 255, 255, 170) : QColor(Qt::white);
    p.setPen(QPen(edge, 1));
    p.setBrush(fill);
    for (const auto &[pos, edges] : resizeHandles(it, cm)) {
        Q_UNUSED(edges);
        p.drawRect(QRectF(pos.x() - kHandle / 2, pos.y() - kHandle / 2, kHandle, kHandle));
    }
    if (light)
        return;
    if (Kinds::isRotatable(it.kind)) {
        const QRectF f = Geometry::frame(it, cm);
        const QTransform t = Geometry::rotation(it, cm);
        const QPointF top = t.map(QPointF(f.center().x(), f.top()));
        const QPointF h = rotateHandle(it, cm);
        p.setPen(QPen(kAccent, 1));
        p.drawLine(top, h);
        p.setBrush(Qt::white);
        p.drawEllipse(h, 4.5, 4.5);
    }
    if (it.kind == ItemKind::Callout) {
        const QPointF tip = Geometry::calloutTip(it, cm);
        QPolygonF diamond;
        diamond << tip + QPointF(0, -5) << tip + QPointF(5, 0) << tip + QPointF(0, 5) << tip + QPointF(-5, 0);
        p.setPen(QPen(QColor(0xB0, 0x80, 0x00), 1));
        p.setBrush(QColor(0xFF, 0xCC, 0x33));
        p.drawPolygon(diamond);
    }
}

void CanvasView::paintConnectHandles(QPainter &p, const GanttItem &it, const ChartMetrics &cm, int emphasise, bool light)
{
    const QColor edge = light ? withAlpha(kAccent, 140) : kAccent;
    for (bool finish : {false, true}) {
        const QPointF c = Geometry::connectHandle(it, cm, finish);
        // Normally: hollow start handle, filled finish handle. As a drop target, the end
        // that the drop would use is filled and enlarged; the other is hollow.
        const bool chosen = emphasise >= 0 && (emphasise == 1) == finish;
        const bool filled = emphasise >= 0 ? chosen : finish;
        const double r = chosen ? 6.0 : 4.5;
        p.setPen(QPen(edge, 1.3));
        p.setBrush(filled ? edge : QColor(255, 255, 255, light ? 170 : 255));
        p.drawEllipse(c, r, r);
    }
}

void CanvasView::setShowAnchorLines(bool on)
{
    m_showAnchorLines = on;
    viewport()->update();
}

QList<std::pair<QUuid, QUuid>> CanvasView::anchorLines() const
{
    const ChartModel &m = displayedModel();
    const ChartMetrics cm = metrics();
    const Gesture &g = m_gesture;
    const bool idle = g.mode == Mode::None || g.mode == Mode::Pending;
    // Either end being pointed at, or selected by itself, asks what's attached to what. A
    // selection of several is about the several, and would bring back a line for each.
    const QList<QUuid> &selected = m_doc->selection().items;
    auto inHand = [&](const QUuid &id) {
        return (idle && id == m_hovered) || (g.mode != Mode::Marquee && selected.size() == 1 && selected.first() == id);
    };
    QList<std::pair<QUuid, QUuid>> out;
    for (const GanttItem &it : m.items) {
        if (!Anchors::canAnchor(it.kind) || cm.folding.isHidden(it.id))
            continue;
        QUuid to;
        if (g.mode == Mode::Move && g.leads.contains(it.id)) {
            // What it would be glued to if let go now, as Anchors::reevaluate will decide:
            // something near, or else its own item until it's well away.
            const QRectF r = Geometry::frame(it, cm);
            to = Anchors::nearestTarget(m, cm, r, it.id, Anchors::kSnapDistance).value_or(QUuid());
            if (const GanttItem *own = m.find(it.anchorItem);
                to.isNull() && own && Anchors::edgeGap(r, Geometry::frame(*own, cm)) <= Anchors::kKeepDistance)
                to = own->id;
        }
        else if (cm.anchoredOrigins.contains(it.id) && (m_showAnchorLines || inHand(it.id) || inHand(it.anchorItem)))
            to = it.anchorItem;
        if (m.find(to))
            out.push_back({it.id, to});
    }
    return out;
}

void CanvasView::paintGroups(QPainter &p, const ChartModel &m, const ChartMetrics &cm)
{
    const Gesture &g = m_gesture;
    p.save();
    auto tint = [&](const QUuid &summary, const QColor &color, int fill, int edge, Qt::PenStyle style = Qt::SolidLine) {
        if (cm.folding.isHidden(summary))
            return;
        p.setPen(edge > 0 ? QPen(withAlpha(color, edge), 1.25, style) : QPen(Qt::NoPen));
        p.setBrush(withAlpha(color, fill));
        for (const QRectF &r : Grouping::region(m, cm, summary))
            p.drawRoundedRect(r.adjusted(0, 1, 0, -1), 6, 6);
    };
    const QColor grey(0x6B, 0x72, 0x80);
    if (g.mode == Mode::Move) {
        const GanttItem *primary = m.find(g.primary);
        if (g.nest.changes) {
            if (!g.nest.from.isNull())
                tint(g.nest.from, grey, 14, 150, Qt::DashLine);
            if (!g.nest.to.isNull())
                tint(g.nest.to, kAccent, 34, 200);
        } else if (primary && !primary->parent.isNull()) {
            tint(primary->parent, kAccent, 16, 70);
        }
    } else if (!m_dropNestTarget.isNull()) {
        tint(m_dropNestTarget, kAccent, 34, 200);
    } else if (g.mode == Mode::None || g.mode == Mode::Pending) {
        // At rest: the group of a summary that's selected or under the pointer.
        QList<QUuid> shown = m_doc->selection().items;
        if (!m_hovered.isNull() && !shown.contains(m_hovered))
            shown << m_hovered;
        for (const QUuid &id : std::as_const(shown))
            if (const GanttItem *it = m.find(id); it && it->kind == ItemKind::Summary && id != m_flashGroup)
                tint(id, kAccent, 16, 70);
    }
    if (!m_flashGroup.isNull() && g.mode != Mode::Move) {
        const double strength = m_flash.currentValue().toDouble();
        tint(m_flashGroup, kAccent, int(16 + 60 * strength), int(70 + 185 * strength));
    }
    p.restore();
}

// Says what letting go would do, in a small tag by what's being dragged.
void CanvasView::paintGroupTag(QPainter &p, const ChartModel &m, const ChartMetrics &cm)
{
    const Gesture &g = m_gesture;
    const bool moving = g.mode == Mode::Move && g.nest.changes;
    if (!moving && m_dropNestTarget.isNull())
        return;
    const QUuid to = moving ? g.nest.to : m_dropNestTarget;
    const GanttItem *summary = m.find(to.isNull() ? g.nest.from : to);
    if (!summary)
        return;
    QFont font = QApplication::font();
    font.setPixelSize(12);
    font.setWeight(QFont::DemiBold);
    const QFontMetricsF fm(font);
    const QString name = fm.elidedText(summary->name.simplified(), Qt::ElideRight, 220);
    const QString text = (to.isNull() ? QStringLiteral("Remove from %1") : QStringLiteral("Add to %1"))
                             .arg(name.isEmpty() ? QStringLiteral("Summary Task") : name);
    QRectF tag(0, 0, fm.horizontalAdvance(text) + 16, fm.height() + 8);
    if (const GanttItem *it = moving ? m.find(g.primary) : nullptr) {
        const QRectF f = Geometry::frame(*it, cm);
        // Beside it, where it doesn't cover the rows it's landing between: after it, or before
        // it when the window's edge is in the way.
        const QRectF room = visiblePageRect();
        const bool after = f.right() + 16 + tag.width() <= room.right() || f.left() - 16 - tag.width() < room.left();
        tag.moveTopLeft(QPointF(after ? f.right() + 10 : f.left() - 10 - tag.width(), f.center().y() - tag.height() / 2));
    } else {
        tag.moveTopLeft(m_dropPoint + QPointF(18, 20));
    }
    // Kept in view, whatever the page's edges are doing.
    const QRectF seen = visiblePageRect().adjusted(6, 6, -6, -6);
    tag.moveLeft(std::max(seen.left(), std::min(tag.left(), seen.right() - tag.width())));
    tag.moveTop(std::max(seen.top(), std::min(tag.top(), seen.bottom() - tag.height())));
    p.save();
    p.setPen(QPen(Qt::white, 1));
    p.setBrush(to.isNull() ? QColor(0x4B, 0x52, 0x5E) : kAccent);
    p.drawRoundedRect(tag, 5, 5);
    p.setFont(font);
    p.drawText(tag, Qt::AlignCenter, text);
    p.restore();
}

void CanvasView::paintOverlays(QPainter &p, const ChartModel &m, const ChartMetrics &cm)
{
    const Selection &sel = m_doc->selection();
    const Gesture &g = m_gesture;
    paintGroups(p, m, cm);

    if (const auto lines = anchorLines(); !lines.isEmpty()) {
        QPen pen(QColor(128, 128, 128, 170), 1, Qt::DashLine);
        pen.setDashPattern({4, 3});
        p.save();
        p.setPen(pen);
        for (const auto &[note, item] : lines)
            p.drawLine(Geometry::frame(*m.find(note), cm).center(), Geometry::frame(*m.find(item), cm).center());
        p.restore();
    }

    auto outlineOf = [&](const GanttItem &it, double pad) -> QPolygonF {
        // Clear of a box's own outline, so its colour and weight show while it's selected.
        if (it.kind == ItemKind::Box)
            pad = std::max(pad, Geometry::boxSelectionInset(it));
        if (it.kind == ItemKind::Callout)
            return QPolygonF(Geometry::bounds(it, cm).adjusted(-pad, -pad, pad, pad));
        return Geometry::rotation(it, cm).map(QPolygonF(Geometry::frame(it, cm).adjusted(-pad, -pad, pad, pad)));
    };

    // Every occurrence of an item that repeats is outlined with it; only the first has handles.
    auto outlineLater = [&](const GanttItem &it, double pad) {
        for (const Geometry::Occurrence &o : Geometry::laterOccurrences(m, it, cm))
            p.drawRect(o.rect.adjusted(-pad, -pad, pad, pad));
    };

    if (!sel.dependency.isNull())
        if (const Dependency *d = m.findDependency(sel.dependency))
            ChartRenderer::paintDependency(p, m, *d, cm, {kAccent, 2.4});

    // Smart guides: Keynote's yellow lines along each alignment a move lands on.
    if (g.mode == Mode::Move && !m_guides.isEmpty()) {
        constexpr double overhang = 8; // so a guide's ends read past the objects it joins
        p.save();
        p.setPen(QPen(QColor(255, 194, 0), 1));
        for (const SmartGuides::Line &l : m_guides) {
            if (l.vertical)
                p.drawLine(QPointF(l.position, l.from - overhang), QPointF(l.position, l.to + overhang));
            else
                p.drawLine(QPointF(l.from - overhang, l.position), QPointF(l.to + overhang, l.position));
        }
        p.restore();
    }

    // Group drag: a fine dashed box around everything moving together.
    // Left out while a group is taking or losing something, whose own outline is what matters.
    if (g.mode == Mode::Move && g.moving.size() > 1 && !g.nest.changes) {
        QRectF u;
        for (const QUuid &id : g.moving)
            if (const GanttItem *it = m.find(id))
                u = u.isNull() ? Geometry::bounds(*it, cm) : u.united(Geometry::bounds(*it, cm));
        QPen pen(kGroupBox, 1, Qt::DashLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(u.adjusted(-5, -5, 5, 5));
    }

    // Resource drop target: a dashed outline, since nothing is moving *into* the task.
    if (const GanttItem *t = m.find(m_dropResourceTarget)) {
        QPen pen(kAccent, 1.5, Qt::DashLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(Geometry::frame(*t, cm).adjusted(-3, -3, 3, 3), 5, 5);
        for (const Geometry::Occurrence &o : Geometry::laterOccurrences(m, *t, cm))
            p.drawRoundedRect(o.rect.adjusted(-3, -3, 3, 3), 5, 5);
    }

    // Hover preview.
    const bool idle = g.mode == Mode::None || g.mode == Mode::Pending;
    if (idle && !m_hovered.isNull() && !sel.contains(m_hovered)) {
        if (const GanttItem *it = m.find(m_hovered)) {
            p.setPen(QPen(withAlpha(kAccent, 110), 1));
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(outlineOf(*it, 2));
            outlineLater(*it, 2);
            if (!it->isLocked) {
                paintHandles(p, *it, cm, true);
                if (Kinds::isConnectable(it->kind))
                    paintConnectHandles(p, *it, cm, -1, true);
            }
        }
    }

    // Selection.
    for (const QUuid &id : sel.items) {
        const GanttItem *it = m.find(id);
        if (!it)
            continue;
        // A locked object's outline is dashed, and it has no handles.
        p.setPen(QPen(kAccent, 1.5, it->isLocked ? Qt::DashLine : Qt::SolidLine));
        // Held over a collapsed summary it would join, an object is folded away already: its
        // outline stands in for it on the summary's bar.
        p.setBrush(cm.folding.isHidden(id) ? QBrush(withAlpha(kAccent, 90)) : QBrush(Qt::NoBrush));
        p.drawPolygon(outlineOf(*it, 2));
        if (!cm.folding.isHidden(id))
            outlineLater(*it, 2);
    }
    p.setBrush(Qt::NoBrush);
    paintCollapseArrows(p, m, cm);
    if (sel.items.size() == 1 && g.mode != Mode::Move) {
        if (const GanttItem *it = m.find(sel.items.first()); it && !it->isLocked) {
            paintHandles(p, *it, cm, false);
            if (Kinds::isConnectable(it->kind) && g.mode != Mode::Connect)
                paintConnectHandles(p, *it, cm, -1, false);
        }
    }

    // Connection being drawn.
    if (g.mode == Mode::Connect) {
        if (const GanttItem *src = m.find(g.primary)) {
            const QPointF start = Geometry::connectHandle(*src, cm, g.fromFinish);
            QPointF end = g.currentPage;
            if (const GanttItem *target = m.find(g.connectTarget)) {
                end = Geometry::connectHandle(*target, cm, g.connectTargetFinish);
                p.setPen(QPen(kAccent, 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawPolygon(outlineOf(*target, 2));
                paintConnectHandles(p, *target, cm, g.connectTargetFinish ? 1 : 0, false);
            }
            paintConnectHandles(p, *src, cm, g.fromFinish ? 1 : 0, false);
            QPen pen(kAccent, 1.5, Qt::DashLine);
            p.setPen(pen);
            p.drawLine(start, end);
            ChartRenderer::paintArrowHead(p, end, start, 8, kAccent);
        }
    }

    if (g.mode == Mode::Marquee) {
        const QRectF r = QRectF(g.pressPage, g.currentPage).normalized();
        p.setPen(QPen(withAlpha(kAccent, 170), 1));
        p.setBrush(withAlpha(kAccent, 30));
        p.drawRect(r);
    }
}
