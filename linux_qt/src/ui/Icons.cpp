#include "Icons.h"

#include "model/GanttItem.h"

#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QApplication>
#include <cmath>
#include <functional>

namespace Icons {

namespace {

using Draw = std::function<void(QPainter &, double)>;

// Runs a drawing, made in a square of `size` units, at whatever size it's asked for.
class DrawnIcon : public QIconEngine
{
public:
    DrawnIcon(double size, Draw draw) : m_size(size), m_draw(std::move(draw)) {}

    void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State) override
    {
        const double side = std::min(rect.width(), rect.height());
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (mode == QIcon::Disabled)
            p->setOpacity(p->opacity() * 0.35);
        p->translate(rect.x() + (rect.width() - side) / 2, rect.y() + (rect.height() - side) / 2);
        p->scale(side / m_size, side / m_size);
        m_draw(*p, m_size);
        p->restore();
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(0, 0), size), mode, state);
        return pm;
    }

    QIconEngine *clone() const override { return new DrawnIcon(*this); }

private:
    double m_size;
    Draw m_draw;
};

QIcon drawn(int size, Draw draw) { return QIcon(new DrawnIcon(size, std::move(draw))); }

QColor ink() { return QApplication::palette().color(QPalette::WindowText); }

// A kind's colour is chosen for the chart's page, so a dark one (a summary's) would vanish into
// a dark desktop's panel. There, one too close to the panel is drawn part way to its ink. (On a
// light panel a pale one still reads, by its darker outline.)
QColor legible(const QColor &c)
{
    const QColor back = QApplication::palette().color(QPalette::Window);
    if (back.lightness() >= 128 || qGray(c.rgb()) - qGray(back.rgb()) >= 56)
        return c;
    const QColor to = ink();
    auto mix = [](int a, int b) { return (a * 45 + b * 55) / 100; };
    return QColor(mix(c.red(), to.red()), mix(c.green(), to.green()), mix(c.blue(), to.blue()));
}

} // namespace

QIcon swimlane(const ChartTheme &theme)
{
    const QColor colors[] = {legible(theme.palette.value(0)), legible(theme.palette.value(1))};
    return drawn(32, [first = colors[0], second = colors[1]](QPainter &p, double) {
        p.setPen(Qt::NoPen);
        for (const auto &[c, y] : {std::pair(first, 6.0), std::pair(second, 17.0)}) {
            QColor band = c;
            band.setAlphaF(0.25f);
            p.fillRect(QRectF(3, y, 26, 9), band);
            p.fillRect(QRectF(3, y, 8, 9), c);
        }
    });
}

QIcon kind(ItemKind k, const ChartTheme &theme)
{
    // A text box keeps its paper white, whatever page the theme draws on, so it still reads
    // against the palette's own background; the text glyph is drawn in the palette's ink.
    const QColor own = k == ItemKind::TextBox ? QColor(Qt::white) : theme.kindColor(k);
    const QColor accent = theme.palette.value(0, own);
    return drawn(32, [k, own, accent](QPainter &p, double s) {
        // A text box and a box are outlined, so they read on any panel as they are.
        const QColor c = k == ItemKind::TextBox || k == ItemKind::Box ? own : legible(own);
        const QColor dark = c.darker(140);
        p.setPen(QPen(dark, 1.2));
        p.setBrush(c);
        switch (k) {
        case ItemKind::Task: p.drawRoundedRect(QRectF(3, 11, s - 6, 10), 3, 3); break;
        case ItemKind::Milestone: {
            QPolygonF t;
            t << QPointF(7, 8) << QPointF(s - 7, 8) << QPointF(s / 2, s - 7);
            p.drawPolygon(t);
            break;
        }
        case ItemKind::Summary: {
            QPolygonF b;
            b << QPointF(3, 10) << QPointF(s - 3, 10) << QPointF(s - 3, 22) << QPointF(s - 8, 15) << QPointF(8, 15)
              << QPointF(3, 22);
            p.drawPolygon(b);
            break;
        }
        case ItemKind::Text: {
            QFont f = p.font();
            f.setPixelSize(20);
            f.setBold(true);
            p.setFont(f);
            p.setPen(ink());
            p.drawText(QRectF(0, 0, s, s), Qt::AlignCenter, QStringLiteral("T"));
            break;
        }
        case ItemKind::Separator:
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(QRectF(3, 14.5, s - 6, 3), 1.5, 1.5);
            break;
        case ItemKind::TimeBar:
            p.setPen(QPen(c, 2.5));
            p.drawLine(QPointF(s / 2, 3), QPointF(s / 2, s - 3));
            break;
        case ItemKind::Callout: {
            QPainterPath path;
            path.addRoundedRect(QRectF(4, 5, s - 8, 16), 4, 4);
            QPainterPath tail;
            tail.moveTo(9, 20);
            tail.lineTo(6, s - 4);
            tail.lineTo(15, 20);
            tail.closeSubpath();
            p.drawPath(path.united(tail));
            break;
        }
        case ItemKind::TextBox:
            p.setPen(QPen(QColor(0x80, 0x86, 0x90), 1.2));
            p.drawRect(QRectF(4.5, 7.5, s - 9, s - 15));
            p.setPen(QPen(QColor(0xA0, 0xA5, 0xAE), 1.5));
            p.drawLine(QPointF(8, 13), QPointF(s - 8, 13));
            p.drawLine(QPointF(8, 18), QPointF(s - 12, 18));
            break;
        case ItemKind::Box: {
            // Square corners, filled top to bottom from the theme's first palette colour to the
            // box's kind colour, outlined in that first colour darkened 30% toward black.
            const QRectF r(4.5, 8.5, 23, 15);
            QLinearGradient g(r.topLeft(), r.bottomLeft());
            g.setColorAt(0, accent);
            g.setColorAt(1, c);
            const QColor edge = QColor::fromRgbF(float(accent.redF() * 0.7), float(accent.greenF() * 0.7),
                                                 float(accent.blueF() * 0.7), accent.alphaF());
            p.setPen(QPen(edge, 1.2));
            p.setBrush(g);
            p.drawRect(r);
            break;
        }
        case ItemKind::Arrow: {
            QPolygonF a;
            a << QPointF(3, 14) << QPointF(19, 14) << QPointF(19, 9) << QPointF(s - 3, 16) << QPointF(19, 23)
              << QPointF(19, 18) << QPointF(3, 18);
            p.setPen(Qt::NoPen);
            p.drawPolygon(a);
            break;
        }
        }
    });
}

QIcon tool(Tool t, const QColor &color)
{
    // Prefer the desktop theme's standard icons where one exists.
    const char *themeName = nullptr;
    switch (t) {
    case Tool::Undo: themeName = "edit-undo"; break;
    case Tool::Redo: themeName = "edit-redo"; break;
    case Tool::ZoomIn: themeName = "zoom-in"; break;
    case Tool::ZoomOut: themeName = "zoom-out"; break;
    default: break;
    }
    if (themeName && QIcon::hasThemeIcon(QString::fromLatin1(themeName)))
        return QIcon::fromTheme(QString::fromLatin1(themeName));

    return drawn(20, [t, color](QPainter &p, double s) {
        const QColor c = color.isValid() ? color : ink();
        QPen pen(c, 1.4);
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        auto bar = [&](double x, double y, double w, double h) {
            p.setBrush(c);
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(QRectF(x, y, w, h), 1, 1);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
        };
        switch (t) {
        case Tool::Undo:
        case Tool::Redo: {
            QPainterPath path;
            const bool undo = t == Tool::Undo;
            path.moveTo(undo ? 5 : 15, 8);
            path.cubicTo(undo ? 12 : 8, 3, undo ? 18 : 2, 8, undo ? 15 : 5, 15);
            p.drawPath(path);
            p.drawLine(QPointF(undo ? 5 : 15, 8), QPointF(undo ? 5 : 15, 3.5));
            p.drawLine(QPointF(undo ? 5 : 15, 8), QPointF(undo ? 9.5 : 10.5, 8));
            break;
        }
        case Tool::ZoomIn:
        case Tool::ZoomOut:
            p.drawEllipse(QRectF(3, 3, 10, 10));
            p.drawLine(QPointF(12, 12), QPointF(17, 17));
            p.drawLine(QPointF(5.5, 8), QPointF(10.5, 8));
            if (t == Tool::ZoomIn)
                p.drawLine(QPointF(8, 5.5), QPointF(8, 10.5));
            break;
        case Tool::RowTaller:
        case Tool::RowShorter: {
            const bool taller = t == Tool::RowTaller;
            const double h = taller ? 10 : 5;
            p.drawRect(QRectF(4, (s - h) / 2, 12, h));
            p.drawLine(QPointF(10, 1.5), QPointF(10, taller ? 4 : 6));
            p.drawLine(QPointF(10, s - 1.5), QPointF(10, taller ? s - 4 : s - 6));
            break;
        }
        case Tool::ResourceGraph:
            bar(3, 11, 3.5, 6);
            bar(8, 6, 3.5, 11);
            bar(13, 9, 3.5, 8);
            p.drawLine(QPointF(2, 18), QPointF(18, 18));
            break;
        case Tool::Baseline:
            // A bar with its thinner planned span beneath it.
            bar(3, 5, 12, 6);
            p.drawRoundedRect(QRectF(2.5, 13.5, 11, 2.5), 1, 1);
            break;
        case Tool::Find:
            p.drawEllipse(QRectF(3, 3, 10, 10));
            p.drawLine(QPointF(11.8, 11.8), QPointF(17, 17));
            break;
        case Tool::Filter:
            p.drawLine(QPointF(3, 5.5), QPointF(17, 5.5));
            p.drawLine(QPointF(5.5, 10), QPointF(14.5, 10));
            p.drawLine(QPointF(8, 14.5), QPointF(12, 14.5));
            break;
        case Tool::Navigator:
            // A small map with the viewed part boxed.
            p.drawRoundedRect(QRectF(2.5, 4.5, 15, 11), 2, 2);
            p.drawRect(QRectF(6, 7, 6, 6));
            break;
        case Tool::Timeline:
            // A band of bars above a ruled line.
            p.drawRoundedRect(QRectF(2.5, 4.5, 15, 7), 2, 2);
            bar(4, 6, 5, 4);
            bar(10, 6, 6, 4);
            p.drawLine(QPointF(2, 15), QPointF(18, 15));
            break;
        case Tool::CriticalPath:
            // A chain of bars joined by links, the path through them heavier.
            bar(2, 3, 6, 3.5);
            bar(9, 9, 6, 3.5);
            bar(12, 15, 6, 3.5);
            p.drawLine(QPointF(8, 4.75), QPointF(10, 9));
            p.drawLine(QPointF(15, 10.75), QPointF(15, 15));
            break;
        case Tool::LevelResources:
            // Uneven bars flattened onto a line.
            bar(3, 8, 3.5, 9);
            bar(8, 8, 3.5, 9);
            bar(13, 8, 3.5, 9);
            p.drawLine(QPointF(2, 5), QPointF(18, 5));
            p.drawLine(QPointF(2, 18), QPointF(18, 18));
            break;
        case Tool::Inspector:
            p.drawRoundedRect(QRectF(2.5, 3.5, 15, 13), 2, 2);
            bar(12, 4, 5, 12);
            break;
        case Tool::ZoomToFit:
            // A bar between the canvas's two edges, arrows reaching out to them.
            p.drawLine(QPointF(2.5, 4), QPointF(2.5, 16));
            p.drawLine(QPointF(17.5, 4), QPointF(17.5, 16));
            p.drawLine(QPointF(5.5, 10), QPointF(14.5, 10));
            p.drawPolyline(QPolygonF{QPointF(8, 7.5), QPointF(5.5, 10), QPointF(8, 12.5)});
            p.drawPolyline(QPolygonF{QPointF(12, 7.5), QPointF(14.5, 10), QPointF(12, 12.5)});
            break;
        case Tool::GoToToday:
            // A calendar page with its day marked.
            p.drawRoundedRect(QRectF(2.5, 4, 15, 13), 2, 2);
            p.drawLine(QPointF(2.5, 8), QPointF(17.5, 8));
            p.drawLine(QPointF(6.5, 2.5), QPointF(6.5, 5));
            p.drawLine(QPointF(13.5, 2.5), QPointF(13.5, 5));
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawEllipse(QPointF(10, 12.5), 2, 2);
            break;
        case Tool::Add:
            p.drawLine(QPointF(10, 4.5), QPointF(10, 15.5));
            p.drawLine(QPointF(4.5, 10), QPointF(15.5, 10));
            break;
        case Tool::Close:
            p.drawLine(QPointF(5.5, 5.5), QPointF(14.5, 14.5));
            p.drawLine(QPointF(14.5, 5.5), QPointF(5.5, 14.5));
            break;
        case Tool::AttachImage: {
            // A picture: a frame, a sun, and a hill.
            p.drawRoundedRect(QRectF(2.5, 3.5, 15, 13), 2, 2);
            p.drawEllipse(QPointF(7, 7.8), 1.4, 1.4);
            QPainterPath hill(QPointF(3.5, 15));
            hill.lineTo(8, 11);
            hill.lineTo(10.5, 13);
            hill.lineTo(13.5, 9);
            hill.lineTo(17, 13);
            p.drawPath(hill);
            break;
        }
        case Tool::AttachFolder: {
            QPainterPath f(QPointF(2.5, 15));
            f.lineTo(2.5, 5);
            f.lineTo(8, 5);
            f.lineTo(9.7, 7);
            f.lineTo(17.5, 7);
            f.lineTo(17.5, 15);
            f.closeSubpath();
            pen.setJoinStyle(Qt::RoundJoin);
            p.setPen(pen);
            p.drawPath(f);
            break;
        }
        case Tool::Send:
            pen.setWidthF(1.8);
            p.setPen(pen);
            p.drawLine(QPointF(10, 16), QPointF(10, 4.5));
            p.drawLine(QPointF(10, 4.5), QPointF(5, 9.5));
            p.drawLine(QPointF(10, 4.5), QPointF(15, 9.5));
            break;
        case Tool::AlignLeft: p.drawLine(QPointF(3, 2), QPointF(3, 18)); bar(4, 5, 12, 4); bar(4, 11, 7, 4); break;
        case Tool::AlignRight: p.drawLine(QPointF(17, 2), QPointF(17, 18)); bar(4, 5, 12, 4); bar(9, 11, 7, 4); break;
        case Tool::AlignHCenter: p.drawLine(QPointF(10, 2), QPointF(10, 18)); bar(4, 5, 12, 4); bar(6.5, 11, 7, 4); break;
        case Tool::AlignTop: p.drawLine(QPointF(2, 3), QPointF(18, 3)); bar(5, 4, 4, 12); bar(11, 4, 4, 7); break;
        case Tool::AlignBottom: p.drawLine(QPointF(2, 17), QPointF(18, 17)); bar(5, 4, 4, 12); bar(11, 9, 4, 7); break;
        case Tool::AlignMiddle: p.drawLine(QPointF(2, 10), QPointF(18, 10)); bar(5, 4, 4, 12); bar(11, 6.5, 4, 7); break;
        case Tool::MatchWidth:
            bar(3, 4, 14, 4); bar(3, 12, 14, 4);
            break;
        case Tool::MatchHeight:
            bar(4, 3, 4, 14); bar(12, 3, 4, 14);
            break;
        case Tool::TextLeft:
        case Tool::TextCenter:
        case Tool::TextRight:
            for (int i = 0; i < 4; ++i) {
                const double w = (i % 2) ? 9 : 14;
                const double x = t == Tool::TextLeft ? 3 : t == Tool::TextRight ? 17 - w : (s - w) / 2;
                p.drawLine(QPointF(x, 4.5 + i * 3.8), QPointF(x + w, 4.5 + i * 3.8));
            }
            break;
        case Tool::TextTop:
        case Tool::TextMiddle:
        case Tool::TextBottom: {
            p.drawRect(QRectF(2.5, 2.5, 15, 15));
            const double y = t == Tool::TextTop ? 6 : t == Tool::TextBottom ? 12 : 9;
            p.drawLine(QPointF(6, y), QPointF(14, y));
            p.drawLine(QPointF(6, y + 2.5), QPointF(12, y + 2.5));
            break;
        }
        }
    });
}

QIcon app()
{
    return drawn(1024, [](QPainter &p, double s) {
        p.setPen(Qt::NoPen);
        QLinearGradient field(0, 0, 0, s);
        field.setColorAt(0, QColor::fromRgbF(0.24f, 0.33f, 0.78f));
        field.setColorAt(1, QColor::fromRgbF(0.09f, 0.12f, 0.36f));
        p.setBrush(field);
        p.drawRoundedRect(QRectF(40, 40, s - 80, s - 80), 210, 210);

        // Links first, so the bars sit over the lines' ends.
        const QColor link(255, 255, 255, 217);
        const QList<QPolygonF> lines = {{{468, 350}, {490, 350}, {490, 512}, {500, 512}},
                                        {{196, 402}, {196, 676}, {256, 676}},
                                        {{700, 676}, {722, 676}}};
        const QList<QPointF> tips = {{532, 512}, {288, 676}, {754, 676}};
        for (int i = 0; i < lines.size(); ++i) {
            p.setPen(QPen(link, 22, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(lines[i]);
            p.setPen(Qt::NoPen);
            p.setBrush(link);
            p.drawPolygon(QPolygonF{tips[i], tips[i] + QPointF(-40, -25), tips[i] + QPointF(-40, 25)});
        }
        const QList<std::pair<QRectF, QColor>> bars = {{QRectF(152, 294, 316, 112), QColor(0x5E, 0xE1, 0xFF)},
                                                       {QRectF(534, 456, 330, 112), QColor(0x5F, 0xE3, 0xA1)},
                                                       {QRectF(290, 620, 410, 112), QColor(0xFF, 0x6F, 0xA8)}};
        for (const auto &[r, c] : bars) {
            p.setBrush(c);
            p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
            p.setBrush(QColor(255, 255, 255, 89));
            p.drawRoundedRect(QRectF(r.x() + 18, r.y() + 10, r.width() - 36, 22), 11, 11);
        }
        const QPointF c(842, 676);
        constexpr double r = 96 * 1.12;
        p.setBrush(QColor(0xFF, 0xC5, 0x3D));
        p.drawPolygon(QPolygonF{c + QPointF(0, -r), c + QPointF(r, 0), c + QPointF(0, r), c + QPointF(-r, 0)});
    });
}

QIcon resourceBadge(const Resource &r, int size)
{
    const qreal dpr = 2;
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(r.color);
    p.drawEllipse(QRectF(0.5, 0.5, size - 1, size - 1));
    QFont f = p.font();
    f.setPixelSize(std::max(6, int(size * 0.4)));
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, r.initials());
    return QIcon(pm);
}

} // namespace Icons
