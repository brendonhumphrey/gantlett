#pragma once

#include "doc/Document.h"

#include <QWidget>
#include <algorithm>
#include <optional>

class CanvasView;

// The navigator strip, pinned between the tabs and the canvas: the whole chart
// shrunk to fit, with a box marking the part on screen (the Mac's NavigatorView).
// Dragging the box scrolls the canvas with it; clicking elsewhere jumps the box there.
//
// Window furniture rather than page: never copied or printed, and whether it shows is a
// preference rather than something saved in the file. Each axis maps the page's whole
// extent onto the strip on its own scale, so the box always covers exactly the share of
// the page in view in both directions. The chart is drawn as a coarse outline (task bars
// in their colours and rows, summaries as thin dark lines, milestones as dots, the project
// span shaded, the today line) under month labels that thin to quarters, then years.
class Navigator : public QWidget
{
    Q_OBJECT
public:
    static constexpr int kHeight = 92;

    Navigator(Document *doc, CanvasView *canvas, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {400, kHeight}; }

    // Dragging the box's left or right edge zooms horizontally (v0.64): the zoom that makes
    // the box `newBoxWidth` wide from `oldBoxWidth` at `oldZoom`, within the zoom's limits.
    // The Mac's navigatorZoom.
    static double zoomFor(double oldZoom, double oldBoxWidth, double newBoxWidth, double minZoom, double maxZoom)
    {
        return std::clamp(oldZoom * oldBoxWidth / std::max(newBoxWidth, 4.0), minZoom, maxZoom);
    }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    struct Map;
    Map map() const;
    void dragTo(const QPointF &p);

    Document *m_doc;
    CanvasView *m_canvas;
    // Where in the box the drag took hold, so the box moves by the pointer's travel;
    // zero when the press was outside the box, which recentres it on the click first.
    std::optional<QPointF> m_grab;
    // An edge of the box being dragged to zoom: which, the zoom and box width it started
    // from, and where the other edge sits on the strip.
    struct EdgeDrag {
        bool left = false;
        double startZoom = 1, startWidth = 1, fixedX = 0;
    };
    std::optional<EdgeDrag> m_edge;
    // Which edge of the box a strip point is on, if either.
    std::optional<bool> edgeAt(const QPointF &p) const;
};
