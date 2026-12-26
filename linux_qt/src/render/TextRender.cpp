#include "TextRender.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPaintDevice>
#include <QPaintEngine>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

namespace TextRender {

QString defaultFamily()
{
#ifdef Q_OS_MACOS
    // gantlett-mcp and the tests run without the desktop, where Qt doesn't know its font, and
    // have to measure text as the app does.
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        return QStringLiteral(".AppleSystemUIFont");
#endif
    return QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
}

QString effectiveFamily(const TextStyle &s)
{
    return s.fontFamily ? *s.fontFamily : defaultFamily();
}

QString effectiveFamily(const TextStyle &s, const ChartTheme &theme)
{
    return s.fontFamily ? *s.fontFamily : theme.fontFamily ? *theme.fontFamily : defaultFamily();
}

QFont::Weight weightForTypeface(const QString &family, const QString &typeface)
{
    const int w = QFontDatabase::weight(family, typeface);
    if (w > 0)
        return QFont::Weight(w);
    const QString t = typeface.toLower().remove(QLatin1Char(' '));
    if (t.contains(QLatin1String("extrabold")) || t.contains(QLatin1String("ultrabold"))) return QFont::ExtraBold;
    if (t.contains(QLatin1String("semibold")) || t.contains(QLatin1String("demibold"))) return QFont::DemiBold;
    if (t.contains(QLatin1String("black")) || t.contains(QLatin1String("heavy"))) return QFont::Black;
    if (t.contains(QLatin1String("bold"))) return QFont::Bold;
    if (t.contains(QLatin1String("medium"))) return QFont::Medium;
    if (t.contains(QLatin1String("extralight")) || t.contains(QLatin1String("ultralight"))) return QFont::ExtraLight;
    if (t.contains(QLatin1String("light"))) return QFont::Light;
    if (t.contains(QLatin1String("thin"))) return QFont::Thin;
    return QFont::Normal;
}

QFont::Weight resolvedWeight(const GanttItem &it)
{
    if (it.text.typeface)
        return weightForTypeface(effectiveFamily(it.text), *it.text.typeface);
    return it.defaultFontWeight();
}

void setPixelSizeF(QFont &f, double px, const QPaintDevice *device)
{
    const double dpi = device ? device->logicalDpiY() : 96.0;
    f.setPointSizeF(std::max(0.5, px * 72.0 / dpi));
}

LabelStyle labelStyle(const GanttItem &it, const ChartTheme &theme, const QPaintDevice *device)
{
    LabelStyle s;
    const TextStyle &t = it.text;
    s.font = QFont(effectiveFamily(t, theme));
    setPixelSizeF(s.font, t.pointSize ? *t.pointSize : it.defaultFontSize() * theme.textScale, device);
    s.font.setWeight(resolvedWeight(it));
    bool italic = t.italic;
    if (t.typeface && QFontDatabase::italic(effectiveFamily(t), *t.typeface))
        italic = true;
    s.font.setItalic(italic);
    s.font.setUnderline(t.underline);
    s.font.setStrikeOut(t.strikethrough);
    s.color = t.textColor ? *t.textColor : it.defaultTextColor(theme);
    s.hAlign = it.effectiveHAlign();
    s.vAlign = it.effectiveVAlign();
    s.lineSpacing = t.lineSpacing && *t.lineSpacing > 0 ? std::max(0.5, *t.lineSpacing) : 1.0;
    return s;
}

FittedLine fitLine(const QSizeF &room, const QString &text, const LabelStyle &style, double minScale, const QPaintDevice *device)
{
    QFont f = style.font;
    const QFontMetricsF fm0(f, device);
    const double natural = fm0.horizontalAdvance(text);
    const double byWidth = natural > 0 ? room.width() / natural : 1.0;
    const double byHeight = fm0.height() > 0 ? room.height() / fm0.height() : 1.0;
    const double factor = std::clamp(std::min(byWidth, byHeight), minScale, 1.0);
    if (factor < 1.0)
        f.setPointSizeF(std::max(0.5, f.pointSizeF() * factor));
    const QFontMetricsF fm(f, device);
    return {f, fm.elidedText(text, Qt::ElideRight, room.width())};
}

void drawFitted(QPainter &p, const QRectF &r, const QString &text, const LabelStyle &style, Qt::Alignment align,
                double minScale)
{
    if (text.isEmpty() || r.width() <= 2)
        return;
    const FittedLine line = fitLine(r.size(), text, style, minScale, p.device());
    p.save();
    p.setFont(line.font);
    p.setPen(style.color);
    p.drawText(r, int(align) | Qt::TextSingleLine, line.text);
    p.restore();
}

void drawFittedSplit(QPainter &p, const QRectF &r, const QString &text, const LabelStyle &style, const QColor &after,
                     double splitX, Qt::Alignment align)
{
    if (text.isEmpty() || r.width() <= 2)
        return;
    LabelStyle past = style;
    past.color = after;
    const double left = std::min(r.left(), splitX) - 1, right = std::max(r.right(), splitX) + 1;
    const QRectF before(left, r.top(), splitX - left, r.height()), beyond(splitX, r.top(), right - splitX, r.height());
    if (!p.paintEngine() || p.paintEngine()->type() != QPaintEngine::SVG) {
        for (const auto &[side, inked] : {std::pair(before, style), std::pair(beyond, past)}) {
            p.save();
            p.setClipRect(side, Qt::IntersectClip);
            drawFitted(p, r, text, inked, align);
            p.restore();
        }
        return;
    }
    // Qt's SVG is Tiny 1.2, which can't clip, so there the label is drawn as outlines cut at
    // the split.
    const FittedLine line = fitLine(r.size(), text, style, 0.4, p.device());
    const QFont font(line.font, p.device());
    const QFontMetricsF fm(font, p.device());
    const double width = fm.horizontalAdvance(line.text);
    double x = r.left();
    if (align & Qt::AlignRight)
        x = r.right() - width;
    else if (align & Qt::AlignHCenter)
        x = r.center().x() - width / 2;
    QPainterPath glyphs;
    glyphs.setFillRule(Qt::WindingFill);
    glyphs.addText(QPointF(x, r.center().y() + (fm.ascent() - fm.descent()) / 2), font, line.text);
    for (const auto &[side, ink] : {std::pair(before, style.color), std::pair(beyond, after)}) {
        QPainterPath half;
        half.addRect(side);
        p.fillPath(glyphs.intersected(half), ink);
    }
}

void drawLine(QPainter &p, const QRectF &r, const QString &text, const LabelStyle &style, Qt::Alignment align)
{
    drawFitted(p, r, text, style, align, 1.0);
}

void drawBlock(QPainter &p, const QRectF &r, const QString &text, const LabelStyle &style)
{
    if (text.isEmpty() || r.width() <= 2 || r.height() <= 2)
        return;
    const QFontMetricsF fm(style.font, p.device());
    const double lineHeight = fm.height() * style.lineSpacing;

    Qt::Alignment h = Qt::AlignHCenter;
    if (style.hAlign == HAlign::Left) h = Qt::AlignLeft;
    if (style.hAlign == HAlign::Right) h = Qt::AlignRight;
    QTextOption option(h);
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);

    std::vector<std::shared_ptr<QTextLayout>> layouts;
    double y = 0;
    for (const QString &para : text.split(QLatin1Char('\n'))) {
        auto layout = std::make_shared<QTextLayout>(para, style.font, p.device());
        layout->setTextOption(option);
        layout->beginLayout();
        for (;;) {
            QTextLine line = layout->createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(r.width());
            line.setPosition(QPointF(0, y + (lineHeight - fm.height()) / 2));
            y += lineHeight;
        }
        layout->endLayout();
        layouts.push_back(layout);
    }
    const double total = y;
    double top = r.top();
    if (style.vAlign == VAlign::Middle) top = r.top() + (r.height() - total) / 2;
    if (style.vAlign == VAlign::Bottom) top = r.bottom() - total;
    top = std::max(top, r.top());

    p.save();
    p.setClipRect(r, Qt::IntersectClip);
    p.setPen(style.color);
    for (const auto &layout : layouts)
        layout->draw(&p, QPointF(r.left(), top));
    p.restore();
}

} // namespace TextRender
