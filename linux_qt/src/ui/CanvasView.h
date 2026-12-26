#pragma once

#include "model/GitLab.h"
#include "doc/Document.h"
#include "model/ChartCommand.h"
#include "render/ChartMetrics.h"
#include "render/LabelColumn.h"
#include "render/Grouping.h"
#include "render/SmartGuides.h"

#include <QAbstractScrollArea>
#include <QHash>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>
#include <optional>

// In-place label editor. Escape cancels; Return commits single-line labels (multi-line
// kinds take Return as a line break and commit on Ctrl+Return or by clicking away).
class InlineEditor : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit InlineEditor(QWidget *parent) : QPlainTextEdit(parent) {}
    bool multiline = false;

signals:
    void commitRequested();
    void cancelRequested();

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
};

// The chart canvas: a draw.io-style floating page inside a pannable, zoomable workspace.
class QToolButton;

class CanvasView : public QAbstractScrollArea
{
    Q_OBJECT
public:
    explicit CanvasView(Document *doc, QWidget *parent = nullptr);
    ~CanvasView() override;

    // Commits a rename in progress, if any (before a window closes, so its save question
    // counts it).
    void finishEditing() { commitEditing(); }

    // What is on screen: the committed model, or a live gesture preview of it.
    const ChartModel &displayedModel() const;
    ChartMetrics metrics() const;

    // Commands (menus, toolbar, shortcuts).
    void copySelection();
    void cutSelection();
    void paste();
    void deleteSelection();
    // Arrange ▸ Lock/Unlock: locks the selection, or unlocks it when all of it is locked.
    void toggleLock();
    bool canToggleLock() const;
    bool selectionIsLocked() const;
    void selectAll();
    void copyChart();
    // Copy Style (needs exactly one object selected) and Paste Style (onto the selection).
    void copyStyle();
    void pasteStyle();
    // View ▸ Show All Anchor Lines: every anchored annotation's line to its item, rather than
    // only those that matter to what's being pointed at, selected, or dragged.
    void setShowAnchorLines(bool on);
    void groupSelection();
    void indentSelection();
    void outdentSelection();
    // Collapses the selected summaries, or the ones the selection is in; expands them when
    // they're all collapsed already.
    void toggleCollapse();
    void collapseAll();
    void expandAll();
    // Arrange ▸ Outline Level: the whole chart opened to one depth (Ops::setOutlineLevel).
    void showOutlineLevel(int level);
    // Resource levelling over the selected tasks, or the whole chart: one undo step.
    void levelResources(bool selectionOnly);
    // Records the plan as the baseline (the selection's, or the chart's) and shows it.
    void setBaseline(bool selectionOnly);
    void clearBaseline();
    // Commits a whole-chart command as one undo step under its own name.
    void run(const ChartCommand &command);
    void ungroupSelection();
    void removeSelectionFromSummary();
    void bringToFront();
    void sendToBack();
    void zoomBy(double factor);
    void rowScaleBy(double factor);
    void resetZoom();
    // View ▸ Zoom to Fit: the days zoomed so everything on the chart is across the canvas, its
    // rows as they are, scrolled to the top. Up to 200%, so a short plan isn't blown up. Notes too
    // wide to fit without making the days unreadable may run past the edge.
    void zoomToFit();
    bool canZoomToFit() const { return !m_doc->model().items.isEmpty(); }
    // View ▸ Go to Today: today's line in the middle of the canvas, on the same rows. Not an
    // edit. Possible only while today is on the page.
    void goToToday(const QDate &today = QDate::currentDate());
    bool canGoToToday(const QDate &today = QDate::currentDate()) const;
    // Scrolls to the selection's first object, by start, unless it's in view.
    // `behindList` brings it to the foot of the canvas instead, clear of a dialog over the
    // middle, wherever it was.
    void showSelection(bool behindList = false);
    // Where GitLab has things, drawn behind them until set to nothing.
    void setOutlines(const QVector<GitLab::Outline> &outlines);
    void insertKind(ItemKind kind);
    // Insert > Swimlane, or its palette tile: round what's selected, or a new empty one, which
    // is selected so typing names it.
    void insertSwimlane();
    void insertSwimlanesFromPhases();
    void editSelectedLabel();

    bool canGroup() const;
    bool canIndent() const;
    bool canOutdent() const;
    bool canToggleCollapse() const { return !collapseTargets().isEmpty(); }
    bool selectionIsCollapsed() const;
    bool canCollapseAll() const;
    bool canExpandAll() const;
    bool showsAnchorLines() const { return m_showAnchorLines; }
    // The anchor lines showing now, each an annotation and the item its line runs to.
    QList<std::pair<QUuid, QUuid>> anchorLines() const;
    bool canCopyStyle() const { return m_doc->selection().items.size() == 1; }
    bool canPasteStyle() const;
    bool canLevel(bool selectionOnly) const;
    bool canBaselineSelection() const;
    QSet<QUuid> selectedIDs() const;
    bool canUngroup() const;
    bool canRemoveFromSummary() const;
    bool hasSelection() const;

    // The label column's frozen place on screen, in page coordinates: resting just left of
    // the page when scrolled to the start, pinned to the viewport's left edge once scrolled
    // further, and spanning the header and rows. Null when the chart shows no column.
    QRectF labelColumnRect() const;

    // The part of the page on screen, in page coordinates (it can run past the page's
    // edges, since the page floats in a margin), and a request to show another part.
    QRectF visiblePageRect() const;
    void scrollToPage(const QPointF &topLeft);

signals:
    void zoomChanged();
    // A style was copied, so Paste Style may now be possible.
    void styleCopied();
    void viewportChanged();

protected:
    bool focusNextPrevChild(bool next) override;
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void scrollContentsBy(int dx, int dy) override;
    bool viewportEvent(QEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void addMarkersMenu(QMenu &menu, const GanttItem &clicked);
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    void putSelectionOnClipboard(bool isCut);
    enum class Mode { None, Pending, Move, Resize, Rotate, CalloutTip, Connect, Marquee, Pan, ColumnResize, SwimlaneMove, SwimlaneResize };
    enum Edge { Left = 1, Right = 2, Top = 4, Bottom = 8 };

    struct HandleHit {
        enum Type { None, Resize, Rotate, Connect, CalloutTip } type = None;
        QUuid id;
        int edges = 0;
        bool finish = false;
    };

    struct Gesture {
        Mode mode = Mode::None;
        ChartModel base;
        ChartMetrics baseMetrics;
        QPoint pressViewport;
        QPointF pressPage;      // in baseMetrics page coordinates
        double pressColumn = 0; // absolute column under the press (a day, or a weekday with weekends hidden)
        double pressLane = 0; // the row under it as seen, folded ones not counted
        QUuid primary;
        // What the drag took hold of, that with summaries' descendants (which move across rows
        // too), and that with everything linked to it (which follows only in time).
        QSet<QUuid> dragged, leads;
        QSet<QUuid> moving;
        int edges = 0;
        bool fromFinish = false;
        bool pressedSelected = false;
        // Pressed on a locked object: a drag from it draws a marquee instead of moving it.
        bool pressedLocked = false;
        // Resizing the label column: its Name width when the drag began.
        double columnStartWidth = 0;
        // Dragging a swimlane's heading or its bottom edge: what letting go now would do.
        QUuid swimlane;
        std::optional<ChartCommand> swimlaneCommand;
        Selection selectionAtPress;
        QPoint lastViewport;
        QPointF currentPage;
        Grouping::Drop nest; // the summary a move joins or leaves by landing where it is
        QUuid connectTarget;
        bool connectTargetFinish = false;
        QPoint panScroll;
    };

    // Coordinates.
    QSizeF contentSize() const;
    QPointF pageOrigin() const; // page top-left in content coordinates
    QPointF toPage(const QPointF &viewportPos) const;
    QPointF toViewport(const QPointF &pagePos) const;
    void updateScrollRanges();
    void onModelChanged();
    // The committed chart's label column, kept current with the model (its width is the
    // extra workspace margin to the page's left).
    void refreshLabelColumn();
    // The column row under a page point, or -1 in its header or on an empty row; false when
    // the point isn't in the column at all.
    bool labelColumnHit(const QPointF &page, const LabelColumn::Row **row) const;
    void paintLabelColumn(QPainter &p, const ChartModel &m, const ChartMetrics &cm);
    // The swimlanes' headings, following a drag, with the selected one outlined.
    void paintSwimlaneHeadings(QPainter &p, const ChartModel &m, const ChartMetrics &cm);
    void beginEditingSwimlane(const QUuid &id, const std::optional<QString> &replacement);
    // The in-place editor, set up but for its text's look, at positionEditor's place.
    void openEditor(InlineEditor *ed, const QString &text, Qt::Alignment align, bool selectAll);
    void addSwimlaneMenu(QMenu &menu, const QUuid &id);

    // Hit testing.
    QUuid itemAt(const QPointF &page) const;
    QUuid dependencyAt(const QPointF &page) const;
    HandleHit handleAt(const QPointF &page) const;
    QVector<QPair<QPointF, int>> resizeHandles(const GanttItem &it, const ChartMetrics &cm) const;
    QPointF rotateHandle(const GanttItem &it, const ChartMetrics &cm) const;
    void updateHover(const QPointF &page);
    void updateCursor(const QPointF &page);

    // Gestures: preview and commit share these.
    void beginGesture(Mode mode, const QPoint &viewportPos);
    void updateGesture(const QPoint &viewportPos, Qt::KeyboardModifiers mods);
    void finishGesture();
    void cancelGesture();
    void onActiveSheetChanged(const QUuid &previous, const QUuid &current);
    // A move lands on whole days and rows, snapped by the smart guides; `guides` receives the
    // lines for where it lands.
    ChartModel computeMove(const Gesture &g, const QPointF &page, QVector<SmartGuides::Line> *guides = nullptr,
                           Grouping::Drop *drop = nullptr) const;
    ChartModel landMove(const Gesture &g, int dDays, int dRows, Grouping::Drop *drop = nullptr) const;
    ChartModel computeResize(const Gesture &g, const QPointF &page, QVector<SmartGuides::Line> *guides = nullptr) const;
    ChartModel computeRotate(const Gesture &g, const QPointF &page, bool snap) const;
    ChartModel computeCalloutTip(const Gesture &g, const QPointF &page) const;
    void updateConnectTarget(Gesture &g, const QPointF &page) const;
    QPointF basePageFor(const Gesture &g, const QPointF &displayedPage) const;
    void autoScrollTick();

    // Painting overlays. A summary's group shows as a tinted region while the summary is
    // hovered or selected, or a drag is in it, joining it, or leaving it.
    void paintGroups(QPainter &p, const ChartModel &m, const ChartMetrics &cm);
    void paintGroupTag(QPainter &p, const ChartModel &m, const ChartMetrics &cm);
    void flashGroup(const QUuid &summary); // briefly, on what an edit has just added to
    void paintOverlays(QPainter &p, const ChartModel &m, const ChartMetrics &cm);
    void paintHandles(QPainter &p, const GanttItem &it, const ChartMetrics &cm, bool light);
    void paintConnectHandles(QPainter &p, const GanttItem &it, const ChartMetrics &cm, int emphasise, bool light);

    // Editing.
    void beginEditing(const QUuid &id, const std::optional<QString> &replacement);
    void commitEditing();
    void cancelEditing();
    void positionEditor();
    // Shows the floating Group button by a selection that could be grouped, or hides it.
    void updateGroupButton();

    QList<QUuid> collapseTargets() const;
    void setCollapsed(const QList<QUuid> &summaries, bool collapsed);
    // The arrow before a summary's bar that opens and closes it. It shows on every collapsed
    // summary, and on an open one that's hovered or selected; chrome, never drawn elsewhere.
    QRectF collapseArrow(const GanttItem &it, const ChartMetrics &cm) const;
    QUuid collapseArrowAt(const QPointF &page) const;
    bool showsCollapseArrow(const GanttItem &it) const;
    void paintCollapseArrows(QPainter &p, const ChartModel &m, const ChartMetrics &cm);

    // Zoom anchored so the point under `anchor` stays put.
    void setZoom(double zoom, double rowScale, const QPoint &anchor, bool commit);

    void nudge(int dDays, int dRows);
    void select(const Selection &s);
    std::pair<QDate, int> landingFor(ItemKind kind, const QPointF &page) const;
    QUuid addItem(ItemKind kind, const QPointF &page, const QUuid &nestUnder);
    QUuid addItemAt(ItemKind kind, const QDate &date, int row, const QUuid &nestUnder,
                    const QUuid &swimlane = {}, int after = -1);
    QUuid resourceDropTarget(const QPointF &page) const;

    Document *m_doc;
    QVector<GitLab::Outline> m_outlines;
    std::optional<ChartModel> m_preview;
    Gesture m_gesture;
    QVector<SmartGuides::Line> m_guides; // the smart guides for a move in progress
    QUuid m_hovered;
    QUuid m_dropNestTarget; // the summary a palette drag would add to, and where the pointer is
    QPointF m_dropPoint;
    QUuid m_flashGroup;
    QVariantAnimation m_flash;
    std::optional<ItemKind> m_dropKind;
    QUuid m_dropResource;       // a resource being dragged in from the resources palette
    QUuid m_dropResourceTarget; // the task it would be allocated to, or the item a marker would land on
    QUuid m_dropMarker;         // a marker being dragged in from the markers palette
    QDate m_lastOrigin;
    QHash<QUuid, QPoint> m_sheetScroll; // each tab's own scroll position
    QTimer m_autoScroll;
    QPoint m_autoScrollVelocity;
    double m_pinchZoom = 0;
    QPoint m_pinchAnchor;

    QToolButton *m_groupButton = nullptr;
    QPointer<InlineEditor> m_editor;
    QUuid m_editingId;

    QByteArray m_lastPastePayload;
    int m_pasteCount = 0;
    bool m_showAnchorLines = false;
    std::optional<LabelColumn::Layout> m_labelColumn;
    // The label column's Name width while its hairline is being dragged.
    std::optional<double> m_columnWidthPreview;
public:
    // Whether a page point is on the label column's right-edge hairline, which drags to set
    // the column's width and double-clicks back to automatic.
    bool onLabelColumnEdge(const QPointF &page) const;
    // The navigator's edge drag: zoom horizontally, keeping the day at the viewport's right
    // edge in place (when the box's left edge is dragged) or at its left edge.
    void zoomKeepingEdge(double zoom, bool keepRight, bool commit);
    // The tooltip for a marker chip at a page point (v0.64): the marker's reading, its note,
    // and "Set by the assistant" when so; for a "+N" counter, the hidden markers' readings,
    // one per line. Empty when no chip is there.
    QString chipTooltipAt(const QPointF &page) const;
private:
};
