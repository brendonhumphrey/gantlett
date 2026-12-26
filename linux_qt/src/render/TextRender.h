#pragma once

#include "model/GanttItem.h"

#include <QColor>
#include <QFont>
#include <QRectF>

class QPainter;
class QPaintDevice;

// The one place label typography is resolved, so the canvas, clipboard SVG/PDF and print
// always agree. Sizes are in canvas units ("pt" in the UI), which are Mac points.
namespace TextRender {

struct LabelStyle {
    QFont font;
    QColor color;
    HAlign hAlign = HAlign::Center;
    VAlign vAlign = VAlign::Middle;
    double lineSpacing = 1.0;
};

QString defaultFamily();
QString effectiveFamily(const TextStyle &s);
QString effectiveFamily(const TextStyle &s, const ChartTheme &theme);
QFont::Weight weightForTypeface(const QString &family, const QString &typeface);
QFont::Weight resolvedWeight(const GanttItem &it);

// Font sizes are given in device-independent pixels; convert for whatever device paints.
void setPixelSizeF(QFont &f, double px, const QPaintDevice *device);

// Labels keep their point size at every zoom, as on the Mac; only a task's label shrinks,
// to fit its bar (drawFitted).
// Under `theme`, which supplies the font family and scales the default size where the item
// hasn't set its own, as the Mac's GanttItem.labelStyle(in:) does.
LabelStyle labelStyle(const GanttItem &it, const ChartTheme &theme, const QPaintDevice *device);

// `text` as one line in `room`: shrunk to fit, down to `minScale`, then ending in "…".
struct FittedLine {
    QFont font;
    QString text;
};
FittedLine fitLine(const QSizeF &room, const QString &text, const LabelStyle &style, double minScale = 0.4,
                   const QPaintDevice *device = nullptr);
// One line, shrunk (down to minScale) to fit, then elided with "…".
void drawFitted(QPainter &p, const QRectF &r, const QString &text, const LabelStyle &style,
                Qt::Alignment align, double minScale = 0.4);
// The same line in two colours, meeting at `splitX`: `style`'s before it and `after` past it.
void drawFittedSplit(QPainter &p, const QRectF &r, const QString &text, const LabelStyle &style, const QColor &after,
                     double splitX, Qt::Alignment align);
// One line, elided if it doesn't fit.
void drawLine(QPainter &p, const QRectF &r, const QString &text, const LabelStyle &style, Qt::Alignment align);
// Word-wrapped, multi-paragraph block honouring alignment and line spacing, clipped to r.
void drawBlock(QPainter &p, const QRectF &r, const QString &text, const LabelStyle &style);

} // namespace TextRender
