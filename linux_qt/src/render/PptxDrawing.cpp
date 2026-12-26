#include "PptxDrawing.h"

#include "PptxPackage.h"

#include <algorithm>
#include <cmath>

namespace {

QRectF united(const QRectF &a, const QRectF &b)
{
    // Unlike QRectF::united, one with no width or no height still counts.
    return QRectF(QPointF(std::min(a.left(), b.left()), std::min(a.top(), b.top())),
                  QPointF(std::max(a.right(), b.right()), std::max(a.bottom(), b.bottom())));
}

qint64 parts(double share, double whole = 100000) { return std::llround(share * whole); }

QString properties(int id, const QString &name, const QString &description)
{
    QString shown = name;
    shown.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return QStringLiteral("<p:cNvPr id=\"") + QString::number(id) + QStringLiteral("\" name=\"") + PptxPackage::escape(shown) + QLatin1Char('"')
        + (description.isEmpty() ? QString() : QStringLiteral(" descr=\"") + PptxPackage::escape(description) + QLatin1Char('"'))
        + QStringLiteral("/>");
}

} // namespace

PptxDrawing::Geometry PptxDrawing::Geometry::paths(const QVector<Part> &parts, const std::optional<QRectF> &frame)
{
    QRectF bounds = frame.value_or(QRectF());
    if (!frame) {
        bool first = true;
        for (const Part &part : parts) {
            if (part.path.isEmpty())
                continue;
            bounds = first ? part.path.boundingRect() : united(bounds, part.path.boundingRect());
            first = false;
        }
    }
    return {Paths, bounds, 0, parts};
}

PptxDrawing::Node PptxDrawing::shape(const QString &name, const Geometry &geometry, const QString &fill, const std::optional<Stroke> &stroke,
                                     const std::optional<Text> &text, const Options &options)
{
    const int id = ++m_lastID;
    const QString locks = options.locked  ? QStringLiteral("<a:spLocks noGrp=\"1\" noRot=\"1\" noMove=\"1\" noResize=\"1\"/>")
                        : options.isTitle ? QStringLiteral("<a:spLocks noGrp=\"1\"/>")
                                          : QString();
    return {id, geometry.frame,
            QStringLiteral("<p:sp><p:nvSpPr>") + properties(id, name, options.description) + QStringLiteral("<p:cNvSpPr")
                + (options.isTextBox ? QStringLiteral(" txBox=\"1\"") : QString()) + QLatin1Char('>') + locks + QStringLiteral("</p:cNvSpPr><p:nvPr>")
                + (options.isTitle ? QStringLiteral("<p:ph type=\"title\"/>") : QString()) + QStringLiteral("</p:nvPr></p:nvSpPr><p:spPr>")
                + transform(geometry.frame, options.rotation, false, geometry.kind == Geometry::Triangle, false) + markup(geometry)
                + (fill.isEmpty() ? QStringLiteral("<a:noFill/>") : fill) + ink(stroke) + QStringLiteral("</p:spPr>")
                + (text ? body(*text) : QString()) + QStringLiteral("</p:sp>\n")};
}

PptxDrawing::Node PptxDrawing::line(const QString &name, const QLineF &line, const Stroke &stroke)
{
    const int id = ++m_lastID;
    const QRectF frame(QPointF(std::min(line.x1(), line.x2()), std::min(line.y1(), line.y2())),
                       QSizeF(std::abs(line.dx()), std::abs(line.dy())));
    return {id, frame,
            QStringLiteral("<p:cxnSp><p:nvCxnSpPr>") + properties(id, name, {}) + QStringLiteral("<p:cNvCxnSpPr/><p:nvPr/></p:nvCxnSpPr><p:spPr>")
                + transform(frame, 0, line.dx() < 0, line.dy() < 0, false) + QStringLiteral("<a:prstGeom prst=\"line\"><a:avLst/></a:prstGeom>")
                + ink(stroke) + QStringLiteral("</p:spPr></p:cxnSp>\n")};
}

PptxDrawing::Node PptxDrawing::connector(const QString &name, const QPolygonF &route, const std::optional<End> &from,
                                         const std::optional<End> &to, const Stroke &stroke)
{
    const int id = ++m_lastID;
    const QPointF start = route.first(), end = route.last();
    // PowerPoint measures the bends in parts of the connector's width, so one with no width to
    // speak of is given a point, as it does itself.
    const double least = 1 / m_scale;
    const double across = std::abs(end.x() - start.x()) < least ? (end.x() < start.x() ? -least : least) : end.x() - start.x();
    const double down = end.y() - start.y();
    const bool doublesBack = route.size() > 4;
    QVector<qint64> guides{parts((route[1].x() - start.x()) / across)};
    if (doublesBack)
        guides << (down == 0 ? 50000 : parts((route[2].y() - start.y()) / down)) << parts((route[3].x() - start.x()) / across);
    const QRectF frame(QPointF(std::min(start.x(), start.x() + across), std::min(start.y(), end.y())), QSizeF(std::abs(across), std::abs(down)));
    QString ends, values;
    if (from)
        ends += QStringLiteral("<a:stCxn id=\"%1\" idx=\"%2\"/>").arg(from->shape).arg(from->site);
    if (to)
        ends += QStringLiteral("<a:endCxn id=\"%1\" idx=\"%2\"/>").arg(to->shape).arg(to->site);
    for (int i = 0; i < guides.size(); ++i)
        values += QStringLiteral("<a:gd name=\"adj%1\" fmla=\"val %2\"/>").arg(i + 1).arg(guides[i]);
    return {id, frame,
            QStringLiteral("<p:cxnSp><p:nvCxnSpPr>") + properties(id, name, {}) + QStringLiteral("<p:cNvCxnSpPr>") + ends
                + QStringLiteral("</p:cNvCxnSpPr><p:nvPr/></p:nvCxnSpPr><p:spPr>") + transform(frame, 0, across < 0, down < 0, false)
                + QStringLiteral("<a:prstGeom prst=\"bentConnector%1\"><a:avLst>").arg(doublesBack ? 5 : 3) + values
                + QStringLiteral("</a:avLst></a:prstGeom>") + ink(stroke) + QStringLiteral("</p:spPr></p:cxnSp>\n")};
}

std::optional<PptxDrawing::Node> PptxDrawing::group(const QString &name, const QVector<Node> &nodes, const Options &options,
                                                    const std::optional<QRectF> &frame)
{
    if (nodes.isEmpty())
        return std::nullopt;
    const int id = ++m_lastID;
    QRectF covered = nodes.first().frame;
    QString inside;
    for (const Node &node : nodes) {
        covered = united(covered, node.frame);
        inside += node.xml;
    }
    covered = frame.value_or(covered);
    const QString locks = options.locked ? QStringLiteral("<a:grpSpLocks noGrp=\"1\" noRot=\"1\" noMove=\"1\" noResize=\"1\"/>") : QString();
    return Node{id, covered,
                QStringLiteral("<p:grpSp><p:nvGrpSpPr>") + properties(id, name, options.description) + QStringLiteral("<p:cNvGrpSpPr>") + locks
                    + QStringLiteral("</p:cNvGrpSpPr><p:nvPr/></p:nvGrpSpPr><p:grpSpPr>") + transform(covered, options.rotation, false, false, true)
                    + QStringLiteral("</p:grpSpPr>\n") + inside + QStringLiteral("</p:grpSp>\n")};
}

int PptxDrawing::units(double length) const { return int(std::lround(length * m_scale * PptxPackage::kUnitsPerPoint)); }

QString PptxDrawing::transform(const QRectF &frame, double rotation, bool flipH, bool flipV, bool isGroup) const
{
    QString attributes;
    const double turned = std::fmod(rotation, 360);
    if (turned != 0)
        attributes += QStringLiteral(" rot=\"%1\"").arg(parts(turned < 0 ? turned + 360 : turned, 60000));
    if (flipH)
        attributes += QStringLiteral(" flipH=\"1\"");
    if (flipV)
        attributes += QStringLiteral(" flipV=\"1\"");
    const int x = units(frame.left() - m_crop.left()), y = units(frame.top() - m_crop.top());
    const int width = units(frame.width()), height = units(frame.height());
    const QString inner = isGroup ? QStringLiteral("<a:chOff x=\"%1\" y=\"%2\"/><a:chExt cx=\"%3\" cy=\"%4\"/>").arg(x).arg(y).arg(width).arg(height)
                                  : QString();
    return QStringLiteral("<a:xfrm%1><a:off x=\"%2\" y=\"%3\"/><a:ext cx=\"%4\" cy=\"%5\"/>%6</a:xfrm>")
        .arg(attributes).arg(x).arg(y).arg(width).arg(height).arg(inner);
}

QString PptxDrawing::markup(const Geometry &geometry) const
{
    auto preset = [](const char *name, const QString &guide = {}) {
        return QStringLiteral("<a:prstGeom prst=\"%1\"><a:avLst>%2</a:avLst></a:prstGeom>").arg(QLatin1String(name), guide);
    };
    const QRectF &frame = geometry.frame;
    switch (geometry.kind) {
    case Geometry::Rect: return preset("rect");
    case Geometry::Rounded: {
        const qint64 share = std::min<qint64>(50000, parts(geometry.radius / std::max(0.01, std::min(frame.width(), frame.height()))));
        return preset("roundRect", QStringLiteral("<a:gd name=\"adj\" fmla=\"val %1\"/>").arg(share));
    }
    case Geometry::Ellipse: return preset("ellipse");
    case Geometry::Diamond: return preset("diamond");
    case Geometry::Triangle: return preset("triangle");
    case Geometry::Paths: break;
    }
    // The same order as a rectangle's: top, left, bottom, right.
    QString xml = QStringLiteral("<a:custGeom><a:avLst/><a:gdLst/><a:ahLst/><a:cxnLst>"
                                 "<a:cxn ang=\"16200000\"><a:pos x=\"hc\" y=\"t\"/></a:cxn><a:cxn ang=\"10800000\"><a:pos x=\"l\" y=\"vc\"/></a:cxn>"
                                 "<a:cxn ang=\"5400000\"><a:pos x=\"hc\" y=\"b\"/></a:cxn><a:cxn ang=\"0\"><a:pos x=\"r\" y=\"vc\"/></a:cxn>"
                                 "</a:cxnLst><a:rect l=\"l\" t=\"t\" r=\"r\" b=\"b\"/><a:pathLst>");
    const int width = std::max(1, units(frame.width())), height = std::max(1, units(frame.height()));
    for (const Part &part : geometry.parts) {
        if (part.path.isEmpty())
            continue;
        xml += QStringLiteral("<a:path w=\"%1\" h=\"%2\"%3%4>").arg(width).arg(height)
                   .arg(part.filled ? QString() : QStringLiteral(" fill=\"none\""), part.stroked ? QString() : QStringLiteral(" stroke=\"0\""));
        xml += commands(part.path, frame.topLeft()) + QStringLiteral("</a:path>");
    }
    return xml + QStringLiteral("</a:pathLst></a:custGeom>");
}

QString PptxDrawing::commands(const QPainterPath &path, const QPointF &origin) const
{
    QString xml;
    auto point = [&](const QPainterPath::Element &e) {
        return QStringLiteral("<a:pt x=\"%1\" y=\"%2\"/>").arg(units(e.x - origin.x())).arg(units(e.y - origin.y()));
    };
    // QPainterPath has no command to close an outline: one is closed when it ends where it began.
    int first = 0;
    auto close = [&](int end) {
        if (end - first < 3)
            return;
        const QPointF a = path.elementAt(first), b = path.elementAt(end - 1);
        if (std::abs(a.x() - b.x()) < 1e-6 && std::abs(a.y() - b.y()) < 1e-6)
            xml += QStringLiteral("<a:close/>");
    };
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element e = path.elementAt(i);
        switch (e.type) {
        case QPainterPath::MoveToElement:
            close(i);
            first = i;
            xml += QStringLiteral("<a:moveTo>") + point(e) + QStringLiteral("</a:moveTo>");
            break;
        case QPainterPath::LineToElement: xml += QStringLiteral("<a:lnTo>") + point(e) + QStringLiteral("</a:lnTo>"); break;
        case QPainterPath::CurveToElement:
            xml += QStringLiteral("<a:cubicBezTo>") + point(e) + point(path.elementAt(i + 1)) + point(path.elementAt(i + 2))
                + QStringLiteral("</a:cubicBezTo>");
            i += 2;
            break;
        case QPainterPath::CurveToDataElement: break;
        }
    }
    close(path.elementCount());
    return xml;
}

QString PptxDrawing::ink(const std::optional<Stroke> &stroke) const
{
    if (!stroke || stroke->width <= 0)
        return QStringLiteral("<a:ln><a:noFill/></a:ln>");
    QString xml = QStringLiteral("<a:ln w=\"%1\"%2>").arg(std::max(1, units(stroke->width))).arg(stroke->roundEnds ? QStringLiteral(" cap=\"rnd\"") : QString())
        + stroke->paint;
    if (stroke->dash.size() == 2)
        xml += QStringLiteral("<a:custDash><a:ds d=\"%1\" sp=\"%2\"/></a:custDash>")
                   .arg(parts(stroke->dash[0] / stroke->width)).arg(parts(stroke->dash[1] / stroke->width));
    xml += stroke->mitred ? QStringLiteral("<a:miter lim=\"800000\"/>") : QStringLiteral("<a:round/>");
    if (stroke->head != ArrowHead::None) {
        // Heads come in three sizes, in line widths, a line under two points counting as two:
        // whichever is nearest the chart's own.
        const double unit = std::max(2.0, stroke->width * m_scale), wanted = stroke->headLength * m_scale;
        const char *size = "sm";
        double nearest = std::abs(2 * unit - wanted);
        for (const auto &[name, length] : {std::pair("med", 3.0), std::pair("lg", 5.0)})
            if (const double off = std::abs(length * unit - wanted); off < nearest) {
                nearest = off;
                size = name;
            }
        xml += QStringLiteral("<a:tailEnd type=\"%1\" w=\"%2\" len=\"%2\"/>")
                   .arg(stroke->head == ArrowHead::Triangle ? QStringLiteral("triangle") : QStringLiteral("arrow"), QLatin1String(size));
    }
    return xml + QStringLiteral("</a:ln>");
}

QString PptxDrawing::body(const Text &text) const
{
    const QString anchor = text.vertical == VAlign::Top ? QStringLiteral("t") : text.vertical == VAlign::Bottom ? QStringLiteral("b") : QStringLiteral("ctr");
    const QString align = text.horizontal == HAlign::Left ? QStringLiteral("l") : text.horizontal == HAlign::Right ? QStringLiteral("r") : QStringLiteral("ctr");
    const QString spacing = std::abs(text.lineSpacing - 1) < 0.005
        ? QString()
        : QStringLiteral("<a:lnSpc><a:spcPct val=\"%1\"/></a:lnSpc>").arg(parts(std::max(0.1, text.lineSpacing)));
    QString xml = QStringLiteral("<p:txBody><a:bodyPr wrap=\"%1\" lIns=\"%2\" tIns=\"%3\" rIns=\"%4\" bIns=\"%5\" rtlCol=\"0\" anchor=\"%6\">"
                                 "<a:noAutofit/></a:bodyPr><a:lstStyle/>")
                      .arg(text.wraps ? QStringLiteral("square") : QStringLiteral("none"))
                      .arg(units(text.left)).arg(units(text.top)).arg(units(text.right)).arg(units(text.bottom)).arg(anchor);
    QVector<QVector<Run>> paragraphs = text.paragraphs;
    if (paragraphs.isEmpty())
        paragraphs << QVector<Run>();
    for (const QVector<Run> &runs : paragraphs) {
        xml += QStringLiteral("<a:p><a:pPr algn=\"%1\">%2</a:pPr>").arg(align, spacing);
        for (const Run &run : runs)
            xml += markup(run);
        xml += QStringLiteral("</a:p>");
    }
    return xml + QStringLiteral("</p:txBody>");
}

QString PptxDrawing::markup(const Run &run) const
{
    // A point is the least PowerPoint takes.
    QString attributes = QStringLiteral(" sz=\"%1\" b=\"%2\"").arg(std::max<qint64>(100, parts(run.size * m_scale, 100))).arg(run.bold ? 1 : 0);
    if (run.italic)
        attributes += QStringLiteral(" i=\"1\"");
    if (run.underline)
        attributes += QStringLiteral(" u=\"sng\"");
    if (run.strikethrough)
        attributes += QStringLiteral(" strike=\"sngStrike\"");
    QString face = QStringLiteral("<a:latin typeface=\"+mn-lt\"/>");
    if (run.family) {
        const QString family = PptxPackage::escape(*run.family);
        face = QStringLiteral("<a:latin typeface=\"") + family + QStringLiteral("\"/><a:cs typeface=\"") + family + QStringLiteral("\"/>");
    }
    return QStringLiteral("<a:r><a:rPr") + attributes + QLatin1Char('>') + run.paint + face + QStringLiteral("</a:rPr><a:t>")
        + PptxPackage::escape(run.text) + QStringLiteral("</a:t></a:r>");
}

// ---------------------------------------------------------------------------------------

namespace {

double saturation(double red, double green, double blue)
{
    const double most = std::max({red, green, blue}), least = std::min({red, green, blue});
    const double room = 1 - std::abs(most + least - 1);
    return room > 0.0001 ? (most - least) / room : 0;
}

} // namespace

PptxColours::PptxColours(const ChartTheme &theme)
    : palette(theme.palette), page(theme.pageBackground.value_or(Qt::white)), ink(Themes::pageInk(theme))
{
}

QString PptxColours::hex(const QColor &color) { return color.name(QColor::HexRgb).mid(1).toUpper(); }

QString PptxColours::slot(const QColor &color) const
{
    const QString wanted = hex(color);
    for (int i = 0; i < std::min<int>(6, palette.size()); ++i)
        if (hex(palette[i]) == wanted)
            return QStringLiteral("accent%1").arg(i + 1);
    return !palette.isEmpty() && hex(palette.last()) == wanted ? QStringLiteral("tx2") : QString();
}

QString PptxColours::alpha(double opacity) const
{
    const double seen = opacity * fade;
    return seen >= 0.9995 ? QString() : QStringLiteral("<a:alpha val=\"%1\"/>").arg(parts(std::clamp(seen, 0.0, 1.0)));
}

QString PptxColours::scheme(const QString &name, double opacity) const
{
    return QStringLiteral("<a:solidFill><a:schemeClr val=\"%1\">%2</a:schemeClr></a:solidFill>").arg(name, alpha(opacity));
}

QString PptxColours::solid(const QColor &color, double opacity) const
{
    return QStringLiteral("<a:solidFill>") + mark(color, 1, 0, color.alphaF() * opacity) + QStringLiteral("</a:solidFill>");
}

QString PptxColours::shaded(const QColor &color, const QColor &shade) const
{
    // Lightening and darkening keep a colour's hue, so every part of it has been multiplied by
    // one figure and had another added.
    const double most = std::max({color.redF(), color.greenF(), color.blueF()}), least = std::min({color.redF(), color.greenF(), color.blueF()});
    const double most2 = std::max({shade.redF(), shade.greenF(), shade.blueF()}), least2 = std::min({shade.redF(), shade.greenF(), shade.blueF()});
    double times = 0, plus = most2;
    if (most - least > 0.001) {
        times = (most2 - least2) / (most - least);
        plus = most2 - times * most;
    } else if (most > 0) {
        times = most2 / most;
        plus = 0;
    }
    if (std::abs(plus) < 0.002)
        plus = 0;
    return QStringLiteral("<a:solidFill>") + mark(color, times, plus, shade.alphaF()) + QStringLiteral("</a:solidFill>");
}

QString PptxColours::gradient(const QVector<Stop> &stops, double angle)
{
    QString xml = QStringLiteral("<a:gradFill rotWithShape=\"1\"><a:gsLst>");
    for (const Stop &stop : stops)
        xml += QStringLiteral("<a:gs pos=\"%1\">").arg(parts(stop.at)) + stop.color + QStringLiteral("</a:gs>");
    const double turned = std::fmod(std::fmod(angle, 360) + 360, 360);
    return xml + QStringLiteral("</a:gsLst><a:lin ang=\"%1\" scaled=\"0\"/></a:gradFill>").arg(parts(turned, 60000) % 21600000);
}

QString PptxColours::mark(const QColor &color, double times, double plus, double opacity) const
{
    const auto part = [&](double v) { return std::clamp(v * times + plus, 0.0, 1.0); };
    const double red = part(color.redF()), green = part(color.greenF()), blue = part(color.blueF());
    const QString linked = slot(color);
    if (linked.isEmpty())
        return QStringLiteral("<a:srgbClr val=\"%1\">%2</a:srgbClr>").arg(hex(QColor::fromRgbF(float(red), float(green), float(blue))), alpha(opacity));
    QString changes;
    if (times != 1 || plus != 0) {
        const double before = saturation(color.redF(), color.greenF(), color.blueF()), after = saturation(red, green, blue);
        if (before > 0 && std::abs(after / before - 1) > 0.005)
            changes += QStringLiteral("<a:satMod val=\"%1\"/>").arg(parts(after / before));
        changes += QStringLiteral("<a:lumMod val=\"%1\"/>").arg(parts(times));
        if (plus != 0)
            changes += QStringLiteral("<a:lumOff val=\"%1\"/>").arg(parts(plus));
    }
    return QStringLiteral("<a:schemeClr val=\"%1\">%2%3</a:schemeClr>").arg(linked, changes, alpha(opacity));
}
