#include "PptxChartRenderer.h"

#include "DeadlineMark.h"
#include "Geometry.h"
#include "LabelColumn.h"
#include "LabelPlacement.h"
#include "MarkerRender.h"
#include "PptxDrawing.h"
#include "ResourceGraph.h"
#include "SwimlaneLayout.h"
#include "TextRender.h"
#include "Timeline.h"
#include "TitleBlock.h"
#include "model/Baseline.h"
#include "model/CriticalPath.h"

#include <QFontMetricsF>
#include <QLocale>
#include <algorithm>
#include <cmath>
#include <functional>

namespace {

using Node = PptxDrawing::Node;
using Part = PptxDrawing::Part;
using Run = PptxDrawing::Run;
using Shape = PptxDrawing::Geometry;
using Stroke = PptxDrawing::Stroke;
using Text = PptxDrawing::Text;

// The deck's font when the chart names none, the desktop's own being on no other computer.
const QString kDefaultFont = QStringLiteral("Arial");
// The Mac's link's, a touch longer than ChartRenderer::kLinkHead, so that both platforms choose
// the same of PowerPoint's three sizes for a chart.
constexpr double kLinkHead = 8;

QColor flat(const QColor &color, const QColor &page)
{
    QColor out = Themes::mixed(color, page, color.alphaF());
    out.setAlphaF(1);
    return out;
}

QPainterPath polygon(const QPolygonF &points, bool closed = true)
{
    QPainterPath path;
    path.addPolygon(points);
    if (closed)
        path.closeSubpath();
    return path;
}

QPainterPath area(const QVector<QRectF> &rects)
{
    QPainterPath path;
    for (const QRectF &r : rects)
        path.addRect(r);
    return path;
}

// A canvas unit's worth of font, whatever resolution TextRender measured it at.
double fontSize(const QFont &font) { return font.pointSizeF() * 96.0 / 72.0; }

struct LabelOptions {
    bool bold = false;
    HAlign align = HAlign::Left;
    std::optional<QString> family = std::nullopt;
    QString name = {};
    bool locked = true;
};

class Slide {
public:
    Slide(const ChartModel &m, const ChartPicture::Picture &picture, const QRectF &crop, double scale)
        : colours(m.theme)
        , m(m)
        , cm(picture.metrics)
        , only(picture.selection ? &picture.only : nullptr)
        , crop(crop)
        , anchor(picture.content)
        , page(crop.intersected(QRectF(QPointF(0, 0), cm.size())))
        , drawing(crop, scale)
        , today(picture.options().today)
    {
    }

    PptxColours colours;

    // Back to front as ChartRenderer::paint has it. The items' shapes are made before the links,
    // which have to say what they're attached to, and put in after them.
    QString drawAll()
    {
        const auto lanes = only ? std::nullopt : SwimlaneLayout::layout(m, cm);
        drawGrid();
        if (lanes)
            add(drawing.group(QStringLiteral("Swimlanes"), laneBands(*lanes, 0, cm.width()), {.locked = true}));
        drawTitleBlock();
        drawTimeline();
        drawResourceGraph();
        drawLegend();

        const CriticalPathAnalysis critical =
            m.showsCriticalPath ? CriticalPathAnalysis::compute(m).asSeen(cm.folding) : CriticalPathAnalysis();
        QString behind, bars, items;
        for (const GanttItem &it : m.items) {
            if (cm.folding.isHidden(it.id) || (only && !only->contains(it.id)))
                continue;
            const std::optional<Node> node = drawItem(it, critical.isCritical(it.id));
            (it.kind == ItemKind::Box ? behind : it.kind == ItemKind::TimeBar ? bars : items) += node ? node->xml : QString();
        }
        shapes += behind + bars;
        for (const Dependency &d : m.dependencies)
            if (cm.folding.showsLink(d) && (!only || (only->contains(d.from) && only->contains(d.to))))
                drawLink(d, critical.criticalDependencies.contains(d.id));
        drawBaselines();
        shapes += items;
        drawDeadlines();
        if (!only)
            drawLabelColumn(cm.swimlaneWidth, lanes);
        if (lanes)
            drawLaneHeadings(*lanes);
        return shapes;
    }

private:
    const ChartModel &m;
    const ChartMetrics &cm;
    const QSet<QUuid> *only;
    QRectF crop;
    QRectF anchor; // the span the bands anchor their text to (see RenderOptions::anchor)
    // The page that's on the slide. The bands are cut to it, since a shape hanging off the
    // slide would still be there to trip over.
    QRectF page;

    PptxDrawing drawing;
    QDate today;
    QString shapes;
    struct Attachment {
        int shape = 0, left = 1, right = 3;
    };
    QHash<QUuid, Attachment> attachments; // the shape each item's links attach to

    void add(const std::optional<Node> &node)
    {
        if (node)
            shapes += node->xml;
    }

    // MARK: Pieces

    std::optional<QRectF> onSlide(const QRectF &r) const
    {
        const QRectF cut = r.normalized().intersected(page);
        return cut.width() <= 0 || cut.height() <= 0 ? std::nullopt : std::optional(cut);
    }

    // Part of a band, which can't be dragged by accident.
    Node fixed(const QString &name, const Shape &shape, const QString &fill, const std::optional<Stroke> &stroke = std::nullopt,
               const std::optional<Text> &text = std::nullopt)
    {
        return drawing.shape(name, shape, fill, stroke, text, {.locked = true});
    }

    void band(QVector<Node> &nodes, const QString &name, const QRectF &r, const QString &fill)
    {
        if (const auto shown = onSlide(r))
            nodes << fixed(name, Shape::rect(*shown), fill);
    }

    // Straight lines cut to the slide, as one shape however many there are.
    void rules(QVector<Node> &nodes, const QString &name, const QVector<QLineF> &lines, const Stroke &stroke)
    {
        QPainterPath path;
        for (const QLineF &l : lines) {
            const QPointF from(std::clamp(l.x1(), page.left(), page.right()), std::clamp(l.y1(), page.top(), page.bottom()));
            const QPointF to(std::clamp(l.x2(), page.left(), page.right()), std::clamp(l.y2(), page.top(), page.bottom()));
            // One wholly off to a side is squeezed to nothing, or onto the edge.
            if (l.x1() == l.x2() ? l.x1() != from.x() || from.y() == to.y() : l.y1() != from.y() || from.x() == to.x())
                continue;
            path.moveTo(from);
            path.lineTo(to);
        }
        if (!path.isEmpty())
            nodes << fixed(name, Shape::paths({Part{path, false, true}}), {}, stroke);
    }

    // The grid's lines, a shape for each colour and weight of them.
    void rules(QVector<Node> &nodes, const QString &name, const QVector<ChartRenderer::PageGrid::Line> &lines)
    {
        QVector<ChartRenderer::PageGrid::Line> looks;
        QVector<QVector<QLineF>> alike;
        for (const auto &l : lines) {
            int i = 0;
            while (i < looks.size() && !(looks[i].color == l.color && looks[i].width == l.width))
                ++i;
            if (i == looks.size()) {
                looks << l;
                alike << QVector<QLineF>();
            }
            alike[i] << l.line;
        }
        for (int i = 0; i < looks.size(); ++i)
            rules(nodes, name, alike[i], Stroke{.paint = colours.solid(looks[i].color), .width = looks[i].width});
    }

    // One line of text at `x`, centred on `y`, left out when it's off the slide.
    void label(QVector<Node> &nodes, const QString &text, double x, double y, double size, const QString &paint, const LabelOptions &o = {})
    {
        if (text.isEmpty())
            return;
        const double width = LabelColumn::textWidth(text, size, o.bold, o.family), height = size * 1.3;
        const double left = o.align == HAlign::Left ? x : o.align == HAlign::Center ? x - width / 2 : x - width;
        const QRectF frame(left, y - height / 2, width, height);
        if (!crop.contains(frame.center()))
            return;
        nodes << drawing.shape(o.name.isEmpty() ? text : o.name, Shape::rect(frame), {}, std::nullopt,
                               Text{.paragraphs = {{Run{.text = text, .paint = paint, .size = size, .bold = o.bold, .family = o.family}}},
                                    .horizontal = o.align},
                               {.isTextBox = true, .locked = o.locked});
    }

    std::optional<QString> family(const GanttItem &it) const { return it.text.fontFamily ? it.text.fontFamily : m.theme.fontFamily; }

    Run run(const GanttItem &it, const QString &text, const QFont &font, const QColor &color) const
    {
        QString shown = text;
        shown.replace(QLatin1Char('\n'), QLatin1Char(' '));
        return Run{shown, colours.solid(color), fontSize(font), font.weight() >= QFont::DemiBold, font.italic(), font.underline(),
                   font.strikeOut(), family(it)};
    }

    Node textBox(const QString &name, const QRectF &frame, const QVector<Run> &runs, HAlign align, VAlign vertical = VAlign::Middle,
                 double left = 0, double right = 0)
    {
        return drawing.shape(name, Shape::rect(frame), {}, std::nullopt,
                             Text{.paragraphs = {runs}, .horizontal = align, .vertical = vertical, .left = left, .right = right},
                             {.isTextBox = true});
    }

    static QString labelName(const QString &name) { return name + QStringLiteral(" – label"); }

    // MARK: Dates and grid

    void drawGrid()
    {
        const ChartRenderer::PageGrid grid = ChartRenderer::pageGrid(m, cm, page, today);
        QVector<Node> nodes;
        QVector<QRectF> shading;
        for (const QRectF &r : grid.shading)
            if (const auto shown = onSlide(r))
                shading << *shown;
        if (!shading.isEmpty())
            nodes << fixed(QStringLiteral("Weekends"), Shape::paths({Part{area(shading)}}), colours.solid(grid.shade));
        rules(nodes, QStringLiteral("Rows"), grid.rows);
        rules(nodes, QStringLiteral("Days"), grid.days);
        band(nodes, QStringLiteral("Header"), grid.header, colours.solid(grid.headerFill));
        rules(nodes, QStringLiteral("Header rules"), grid.headerRules);
        rules(nodes, QStringLiteral("Header lines"), grid.headerLines);
        // Qt squares off a dash's ends, so each reaches half the line's width further at both.
        const auto dashed = [&](const ChartRenderer::PageGrid::Line &l, double on, double off) {
            return Stroke{.paint = colours.solid(l.color), .width = l.width, .dash = {(on + 1) * l.width, (off - 1) * l.width}};
        };
        rules(nodes, QStringLiteral("Project end"), {grid.projectEnd.line}, dashed(grid.projectEnd, 4, 2));
        if (grid.today)
            rules(nodes, QStringLiteral("Today"), {grid.today->line}, dashed(*grid.today, 1, 2));
        add(drawing.group(QStringLiteral("Grid"), nodes, {.locked = true}));

        QVector<Node> dates;
        for (const auto &l : grid.labels) {
            const bool centred = l.align & Qt::AlignHCenter;
            label(dates, l.text, centred ? l.rect.center().x() : l.rect.left(), l.rect.center().y(), l.size, colours.solid(l.color),
                  {.bold = l.bold, .align = centred ? HAlign::Center : HAlign::Left});
        }
        add(drawing.group(QStringLiteral("Dates"), dates, {.locked = true}));
    }

    // MARK: Swimlanes

    QVector<Node> laneBands(const SwimlaneLayout::Layout &layout, double left, double right)
    {
        QVector<Node> nodes;
        for (const SwimlaneLayout::Block &b : layout.blocks) {
            band(nodes, b.name, QRectF(left, b.rect.top(), right - left, b.rect.height()), colours.solid(b.color, SwimlaneLayout::kTint));
            const double top = std::round(b.rect.top()) + 0.5, bottom = std::round(b.rect.bottom()) + 0.5;
            rules(nodes, b.name + QStringLiteral(" – edges"), {QLineF(left, top, right, top), QLineF(left, bottom, right, bottom)},
                  Stroke{.paint = colours.solid(b.color, SwimlaneLayout::kEdge)});
        }
        return nodes;
    }

    void drawLaneHeadings(const SwimlaneLayout::Layout &layout)
    {
        QVector<Node> nodes;
        for (const SwimlaneLayout::Block &b : layout.blocks) {
            // The chart's own lines, since a font a little wider would break a word that only
            // just fits.
            Text text{.horizontal = HAlign::Center};
            for (const QString &line : b.lines)
                text.paragraphs << QVector<Run>{Run{.text = line, .paint = colours.solid(b.label), .size = layout.fontSize, .bold = true, .family = layout.fontFamily}};
            nodes << fixed(b.name, Shape::rect(b.rect.adjusted(0, 0.5, 0, -0.5)), colours.solid(b.color), std::nullopt, text);
        }
        add(drawing.group(QStringLiteral("Swimlane Headings"), nodes, {.locked = true}));
    }

    // MARK: Title block

    void drawTitleBlock()
    {
        const auto l = TitleBlock::layout(m, today);
        if (!l)
            return;
        const double left = TitleBlock::textLeft(anchor), right = TitleBlock::textRight(anchor);
        const QString subtle = colours.solid(Themes::pageSecondary(m.theme));
        // As wide as there's room for before the date, since a title is likely to be retyped.
        const double date = l->date.isEmpty() ? 0 : LabelColumn::textWidth(l->date, l->detailSize, false, l->fontFamily) * 1.2 + TitleBlock::Layout::kInset;
        const QRectF box(left, l->titleY() - l->titleLineHeight() / 2, std::max(l->titleSize, right - left - date), l->titleLineHeight());
        add(drawing.shape(QStringLiteral("Title"), Shape::rect(box), {}, std::nullopt,
                          Text{.paragraphs = {{Run{.text = l->title, .paint = colours.inkFill(), .size = l->titleSize, .bold = true, .family = l->fontFamily}}}},
                          {.isTitle = true}));
        QVector<Node> nodes;
        label(nodes, l->subtitle, left, l->subtitleY(), l->detailSize, subtle,
              {.family = l->fontFamily, .name = QStringLiteral("Subtitle"), .locked = false});
        label(nodes, l->date, right, l->dateY(), l->detailSize, subtle,
              {.align = HAlign::Right, .family = l->fontFamily, .name = QStringLiteral("Date"), .locked = false});
        for (const Node &node : nodes)
            add(node);
    }

    // MARK: Baselines and deadlines

    void drawBaselines()
    {
        if (!m.showsBaseline)
            return;
        for (const GanttItem &it : m.items) {
            const auto variance = Baseline::variance(it);
            if (!variance || (only && !only->contains(it.id)) || cm.folding.isHidden(it.id))
                continue;
            const QRectF r = ChartRenderer::baselineMarkRect(it, cm);
            const QString name = QStringLiteral("Baseline: ") + it.name, late = colours.solid(CriticalPathAnalysis::highlightColor());
            const QString plain = colours.solid(ChartRenderer::baselineColor());
            if (it.kind == ItemKind::Milestone)
                add(drawing.shape(name, Shape::diamond(r), {}, Stroke{.paint = variance->isLate() ? late : plain, .width = 1.5}, std::nullopt, {}));
            else
                add(drawing.shape(name, Shape::rounded(r, r.height() / 2), colours.solid(ChartRenderer::baselineColor(), 0.75),
                                  variance->isLate() ? std::optional(Stroke{.paint = late}) : std::nullopt, std::nullopt, {}));
        }
    }

    void drawDeadlines()
    {
        constexpr double width = DeadlineMark::kLineWidth, wide = width + 2 * DeadlineMark::kHalo;
        const QString under = colours.pageFill(), halo = QStringLiteral("Halo");
        for (const DeadlineMark &mark : DeadlineMark::marks(m, cm, only)) {
            const QString ink = colours.solid(DeadlineMark::color(mark.isMissed, m.theme));
            const Shape triangle = Shape::paths({Part{polygon(mark.triangle()), true, true}});
            const auto overrun = mark.overrun();
            QVector<Node> nodes;
            if (overrun)
                nodes << drawing.line(halo, *overrun, Stroke{.paint = under, .width = wide});
            nodes << drawing.line(halo, mark.stem(), Stroke{.paint = under, .width = wide});
            nodes << drawing.shape(halo, triangle, under, Stroke{.paint = under, .width = 1 + 2 * DeadlineMark::kHalo, .mitred = true}, std::nullopt, {});
            if (overrun)
                nodes << drawing.line(QStringLiteral("Overrun"), *overrun,
                                      Stroke{.paint = ink, .width = width, .dash = {DeadlineMark::kDash, DeadlineMark::kDashGap}});
            nodes << drawing.line(QStringLiteral("Line"), mark.stem(), Stroke{.paint = ink, .width = width});
            nodes << drawing.shape(QStringLiteral("Marker"), triangle, mark.isMissed ? ink : under, Stroke{.paint = ink, .mitred = true}, std::nullopt, {});
            const GanttItem *it = m.find(mark.id);
            add(drawing.group(QStringLiteral("Deadline: ") + (it ? it->name : QString()), nodes,
                              {.description = mark.isMissed ? QStringLiteral("Deadline, missed") : QStringLiteral("Deadline")}));
        }
    }

    // MARK: Items

    // Remembers the shape `it`'s links meet, and which of its connection points are its left
    // and right.
    void attach(const GanttItem &it, const Node &node, int left = 1, int right = 3) { attachments.insert(it.id, {node.id, left, right}); }

    // One object of an item's shapes: a group when there's more than one.
    std::optional<Node> finish(const QString &name, const QVector<Node> &nodes, const QString &description = {})
    {
        return nodes.size() > 1 ? drawing.group(name, nodes, {.description = description})
             : nodes.isEmpty()  ? std::nullopt
                                : std::optional(nodes.first());
    }

    Stroke outline(const QColor &color, int darker, double width = 1) const
    {
        return Stroke{.paint = colours.shaded(color, color.darker(darker)), .width = width};
    }

    // An annotation's words, over as many lines as they need, in `room`.
    Text block(const GanttItem &it, const TextRender::LabelStyle &style, const QRectF &frame, const QRectF &room) const
    {
        Text text{.horizontal = style.hAlign, .vertical = style.vAlign, .left = room.left() - frame.left(), .top = room.top() - frame.top(),
                  .right = frame.right() - room.right(), .bottom = frame.bottom() - room.bottom(), .wraps = true, .lineSpacing = style.lineSpacing};
        if (!it.name.isEmpty())
            for (const QString &paragraph : it.name.split(QLatin1Char('\n')))
                text.paragraphs << (paragraph.isEmpty() ? QVector<Run>() : QVector<Run>{run(it, paragraph, style.font, style.color)});
        return text;
    }

    std::optional<Node> drawItem(const GanttItem &it, bool isCritical)
    {
        // A box's opacity fades only its fill, which says so itself.
        colours.fade = it.kind == ItemKind::Box ? 1 : it.opacity;
        const std::optional<Node> node = shapesOf(it, isCritical);
        colours.fade = 1;
        return node;
    }

    std::optional<Node> shapesOf(const GanttItem &it, bool isCritical)
    {
        const QRectF frame = Geometry::frame(it, cm), room = Geometry::labelRect(it, cm);
        const TextRender::LabelStyle style = TextRender::labelStyle(it, m.theme, nullptr);
        const QString name = it.name.isEmpty() ? Kinds::displayName(it.kind) : it.name;
        // The words of a one-line label as they fit `room`, ending in "…" when they don't.
        auto oneLine = [&] {
            const TextRender::FittedLine line = TextRender::fitLine(room.size(), it.name, style, 1);
            return QVector<Run>{run(it, line.text, line.font, style.color)};
        };
        switch (it.kind) {
        case ItemKind::Task:
        case ItemKind::Milestone:
        case ItemKind::Summary: return scheduled(it, frame, name, isCritical);
        case ItemKind::TimeBar: {
            const auto bar = onSlide(QRectF(frame.center().x() - 1, frame.top(), 2, frame.height()));
            if (!bar)
                return std::nullopt;
            QVector<Node> nodes{drawing.shape(name, Shape::rect(*bar), colours.solid(it.color), std::nullopt, std::nullopt, {})};
            attach(it, nodes.first());
            if (!it.name.isEmpty())
                nodes << textBox(labelName(name), room, {run(it, it.name, style.font, style.color)},
                                 room.left() < frame.left() ? HAlign::Right : HAlign::Left, VAlign::Top);
            return finish(name, nodes);
        }
        case ItemKind::Separator: {
            const auto bar = onSlide(frame);
            if (!bar)
                return std::nullopt;
            QVector<Node> nodes{drawing.shape(name, Shape::rounded(*bar, frame.height() / 2), colours.solid(it.color), std::nullopt, std::nullopt, {})};
            attach(it, nodes.first());
            if (!it.name.isEmpty())
                nodes << textBox(labelName(name), room, oneLine(), style.hAlign, VAlign::Bottom);
            return finish(name, nodes);
        }
        case ItemKind::Text: {
            const Node node = drawing.shape(name, Shape::rect(frame), {}, std::nullopt, block(it, style, frame, frame.adjusted(2, 1, -2, -1)),
                                            {.rotation = it.rotation, .isTextBox = true});
            attach(it, node);
            return node;
        }
        case ItemKind::Callout: {
            const Shape shape = Shape::paths({Part{Geometry::calloutPath(it, cm), true, true}}, frame);
            const Node node = drawing.shape(name, shape, colours.solid(it.color), outline(it.color, 150, 1.2), block(it, style, frame, room), {});
            attach(it, node);
            return node;
        }
        case ItemKind::TextBox: {
            const Node node = drawing.shape(name, Shape::rect(frame), colours.solid(it.color),
                                            Stroke{.paint = colours.solid(Themes::boxBorder(it.color)), .width = 1.2, .mitred = true},
                                            block(it, style, frame, room), {});
            attach(it, node);
            return node;
        }
        case ItemKind::Box: {
            std::optional<Stroke> edge;
            if (it.lineWeight > 0)
                edge = Stroke{.paint = colours.solid(Themes::boxBorder(it.color)), .width = it.lineWeight, .mitred = true};
            const Node node = drawing.shape(name, Shape::rect(frame), it.isFilled ? boxFill(it, frame) : QString(), edge, std::nullopt, {});
            attach(it, node);
            return node;
        }
        case ItemKind::Arrow: {
            // The line and its name turn together, about the item's middle.
            const double y = frame.bottom() - Geometry::kArrowShaftInset;
            QVector<Node> nodes{drawing.line(name, QLineF(frame.left(), y, frame.right(), y),
                                             Stroke{.paint = colours.solid(it.color), .width = it.lineWeight, .roundEnds = true,
                                                    .head = PptxDrawing::ArrowHead::Open, .headLength = std::min(14.0, frame.width() * 0.5)})};
            if (!it.name.isEmpty())
                nodes << textBox(labelName(name), room, oneLine(), HAlign::Center);
            return drawing.group(name, nodes, {.rotation = it.rotation}, frame);
        }
        }
        return std::nullopt;
    }

    QString boxFill(const GanttItem &it, const QRectF &frame) const
    {
        if (!it.gradient)
            return colours.solid(it.color, it.opacity);
        // The chart's gradient runs between two points of the box; PowerPoint's from corner to
        // corner at an angle, so the ends are set in from there.
        const double theta = it.gradient->angle * M_PI / 180;
        const double dx = frame.width() * std::cos(theta), dy = frame.height() * std::sin(theta), length = std::hypot(dx, dy);
        if (length <= 0)
            return colours.solid(it.color, it.opacity);
        const double whole = (frame.width() * std::abs(dx) + frame.height() * std::abs(dy)) / length;
        const double share = std::min(1.0, length / std::max(whole, 0.01)) / 2;
        return PptxColours::gradient({{0.5 - share, colours.mark(it.color, 1, 0, it.color.alphaF() * it.opacity)},
                                      {0.5 + share, colours.mark(it.gradient->color, 1, 0, it.gradient->color.alphaF() * it.opacity)}},
                                     std::atan2(dy, dx) * 180 / M_PI);
    }

    // A task, milestone, or summary, with everything on and round it.
    std::optional<Node> scheduled(const GanttItem &it, const QRectF &frame, const QString &name, bool isCritical)
    {
        const MarkerRender::ChipLayout chips =
            MarkerRender::chipLayout(m.showsMarkers ? m.appliedMarkers(it) : QVector<AppliedMarker>(), it.kind, frame.size());
        const auto placed = LabelPlacement::place(m, it, cm);
        const QString description = describe(it), criticalName = name + QStringLiteral(" – critical");
        const double halo = CriticalPathAnalysis::kHaloWidth;
        const QString red = colours.solid(CriticalPathAnalysis::highlightColor());
        QVector<Node> nodes;

        // The rest of a series, as bare shapes. They're drawn first, so that links meet the first
        // one, whose shape is attached last.
        for (const Geometry::Occurrence &one : Geometry::laterOccurrences(m, it, cm)) {
            if (it.kind == ItemKind::Milestone)
                nodes << drawing.shape(name, m.theme.milestoneShape == MilestoneStyle::Diamond ? Shape::diamond(one.rect) : Shape::triangle(one.rect),
                                       colours.solid(it.color), outline(it.color, 130), std::nullopt, {});
            else
                bar(nodes, one.item, one.rect, name, describe(one.item), false, std::nullopt, {});
        }

        if (it.kind == ItemKind::Milestone) {
            const bool isDiamond = m.theme.milestoneShape == MilestoneStyle::Diamond;
            const Shape shape = isDiamond ? Shape::diamond(frame) : Shape::triangle(frame);
            if (isCritical)
                nodes << drawing.shape(criticalName, shape, {}, Stroke{.paint = red, .width = halo * 2}, std::nullopt, {});
            nodes << drawing.shape(name, shape, colours.solid(it.color), outline(it.color, 130), std::nullopt, {.description = description});
            // A triangle has points along its slopes as well as at its corners.
            attach(it, nodes.last(), 1, isDiamond ? 3 : 5);
        } else if (it.kind == ItemKind::Summary) {
            const QPainterPath shape = polygon(Geometry::summaryOutline(m.theme, frame));
            if (isCritical)
                nodes << drawing.shape(criticalName, Shape::paths({Part{shape, false, true}}, frame), {}, Stroke{.paint = red, .width = halo * 2}, std::nullopt, {});
            nodes << drawing.shape(name, Shape::paths({Part{shape, true, true}}, frame), colours.solid(it.color), outline(it.color, 120), std::nullopt,
                                   {.description = description});
            attach(it, nodes.last());
            if (it.percentComplete > 0) {
                const QRectF done(frame.left(), frame.top(), frame.width() * it.percentComplete, Geometry::summaryDepth(m.theme, frame));
                overlay(nodes, name + QStringLiteral(" – done"), shape, done, colours.shaded(it.color, it.color.lighter(150)));
            }
        } else {
            bar(nodes, m.firstOccurrence(it), frame, name, description, isCritical, placed, chips);
        }

        if (placed && !placed->rect.isNull() && !placed->text.isEmpty()) {
            const HAlign align = placed->spot == LabelPlacement::Spot::Above  ? HAlign::Center
                               : placed->spot == LabelPlacement::Spot::Before ? HAlign::Right
                                                                              : HAlign::Left;
            nodes << textBox(labelName(name), placed->rect, {run(it, placed->text, placed->style.font, placed->style.color)}, align);
        }
        if (it.kind == ItemKind::Task)
            badges(nodes, Geometry::badgeLayout(m.assignedResources(it), frame.size()), frame);
        const QVector<QRectF> spots = chips.slotRects(frame);
        for (int i = 0; i < chips.shown.size(); ++i)
            chip(nodes, chips.shown[i], spots[i], false);
        if (chips.overflow > 0) {
            const QRectF spot = spots.last();
            nodes << drawing.shape(QStringLiteral("More markers"), Shape::rounded(spot, MarkerRender::chipRadius(spot.width())),
                                   colours.solid(MarkerRender::kCounterFill), std::nullopt,
                                   centred(chips.overflowLabel(), spot.height() * MarkerRender::kCounterText, MarkerRender::kCounterInk), {});
        }
        return finish(name, nodes, description);
    }

    Text centred(const QString &text, double size, const QColor &color) const
    {
        return Text{.paragraphs = {{Run{.text = text, .paint = colours.solid(color), .size = size, .bold = true}}}, .horizontal = HAlign::Center};
    }

    // The part of `shape` within `rect`, laid over it.
    void overlay(QVector<Node> &nodes, const QString &name, const QPainterPath &shape, const QRectF &rect, const QString &fill)
    {
        QPainterPath within;
        within.addRect(rect);
        const QPainterPath part = shape.intersected(within);
        if (!part.isEmpty())
            nodes << drawing.shape(name, Shape::paths({Part{part}}), fill, std::nullopt, std::nullopt, {});
    }

    // A task's bar, its progress, and its label if that's inside.
    void bar(QVector<Node> &nodes, const GanttItem &it, const QRectF &frame, const QString &name, const QString &description, bool isCritical,
             const std::optional<LabelPlacement::Placement> &placed, const MarkerRender::ChipLayout &chips)
    {
        const double radius = Geometry::taskRadius(m.theme, frame), halo = CriticalPathAnalysis::kHaloWidth;
        if (isCritical)
            nodes << drawing.shape(name + QStringLiteral(" – critical"), Shape::rounded(frame.adjusted(-halo, -halo, halo, halo), radius + halo),
                                   colours.solid(CriticalPathAnalysis::highlightColor()), std::nullopt, std::nullopt, {});
        const bool pales = m.theme.progressStyle == ProgressStyle::LightenRemaining;
        const double done = frame.width() * std::clamp(it.percentComplete, 0.0, 1.0);
        const bool isSplit = done > 0 && done < frame.width();
        // All of a bar one shade is that colour; part of it is a part laid over it.
        constexpr double pale = 128 / 255.0;
        QString fill = colours.solid(it.color);
        if (pales && done <= 0)
            fill = QStringLiteral("<a:solidFill>") + colours.mark(it.color, 1 - pale, pale, it.color.alphaF()) + QStringLiteral("</a:solidFill>");
        else if (!pales && done >= frame.width())
            fill = colours.shaded(it.color, it.color.darker(125));

        Text words;
        if (placed && placed->spot == LabelPlacement::Spot::Inside && !placed->text.isEmpty()) {
            const TextRender::LabelStyle style = TextRender::labelStyle(it, m.theme, nullptr);
            const Geometry::BadgeLayout badges = Geometry::badgeLayout(m.assignedResources(it), frame.size());
            const QRectF room = Geometry::labelRect(it, cm).adjusted(chips.stripWidth, 0, -badges.stripWidth, 0);
            if (room.width() > 2) {
                const TextRender::FittedLine line = TextRender::fitLine(room.size(), placed->text, style);
                words = Text{.horizontal = style.hAlign, .left = room.left() - frame.left(), .right = frame.right() - room.right()};
                words.paragraphs << labelRuns(it, line, room, style.hAlign, frame.left() + done);
            }
        }
        // Whatever is over the bar is over its words too, so with part of it another shade the
        // words go on top, in a box of their own.
        const bool ownWords = !isSplit && !words.paragraphs.isEmpty();
        nodes << drawing.shape(name, Shape::rounded(frame, radius), fill, outline(it.color, 125), ownWords ? std::optional(words) : std::nullopt,
                               {.description = description});
        attach(it, nodes.last());
        if (!isSplit)
            return;
        // Inside the outline, which is drawn over it on the chart.
        const QRectF inner = frame.adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath shape;
        shape.addRoundedRect(inner, std::max(0.0, radius - 0.5), std::max(0.0, radius - 0.5));
        const QRectF left(frame.left(), frame.top(), done, frame.height());
        const QRectF right(frame.left() + done, frame.top(), frame.width() - done, frame.height());
        if (pales)
            overlay(nodes, name + QStringLiteral(" – to do"), shape, right, colours.solid(Qt::white, pale));
        else
            overlay(nodes, name + QStringLiteral(" – done"), shape, left, colours.shaded(it.color, it.color.darker(125)));
        if (!words.paragraphs.isEmpty())
            nodes << drawing.shape(labelName(name), Shape::rect(frame), {}, std::nullopt, words, {.isTextBox = true});
    }

    // A label inside its bar, in two colours when the bar's two parts want them, changing at the
    // letter that crosses page x `edge`.
    QVector<Run> labelRuns(const GanttItem &it, const TextRender::FittedLine &line, const QRectF &room, HAlign align, double edge) const
    {
        const BarLabelInk ink = it.barLabelInk(m.theme);
        if (!ink.isSplit())
            return {run(it, line.text, line.font, ink.start())};
        const QFontMetricsF fm(line.font);
        const double width = fm.horizontalAdvance(line.text);
        const double start = align == HAlign::Left ? room.left() : align == HAlign::Right ? room.right() - width : room.center().x() - width / 2;
        int count = 0;
        double reached = 0;
        for (int length = 1; length <= line.text.size(); ++length) {
            if (line.text[length - 1].isHighSurrogate())
                continue;
            const double next = fm.horizontalAdvance(line.text.left(length));
            if (start + (reached + next) / 2 >= edge)
                break;
            count = length;
            reached = next;
        }
        QVector<Run> runs;
        if (count > 0)
            runs << run(it, line.text.left(count), line.font, ink.done);
        if (count < line.text.size())
            runs << run(it, line.text.mid(count), line.font, ink.remaining);
        return runs;
    }

    void badges(QVector<Node> &nodes, const Geometry::BadgeLayout &layout, const QRectF &frame)
    {
        if (layout.isEmpty())
            return;
        const QVector<QRectF> circles = layout.circles(frame);
        const Stroke rim{.paint = colours.solid(ChartRenderer::kBadgeRim)};
        const double size = layout.diameter * ChartRenderer::kBadgeText;
        for (int i = 0; i < circles.size(); ++i) {
            const Resource *r = i < layout.shown.size() ? layout.shown[i] : nullptr;
            nodes << drawing.shape(r ? r->name : QStringLiteral("More resources"), Shape::ellipse(circles[i]),
                                   r ? colours.solid(r->color, r->opacity) : colours.solid(ChartRenderer::kBadgeCounter), rim,
                                   centred(r ? r->initials() : layout.overflowLabel(), size, Qt::white), {});
        }
    }

    // A marker's chip and the glyph on it.
    void chip(QVector<Node> &nodes, const AppliedMarker &marker, const QRectF &spot, bool locked)
    {
        const MarkerRender::ChipLook look = MarkerRender::chipLook(marker, spot);
        const QColor color = marker.definition.color;
        const QString name = marker.definition.name;
        // White under the marker's colour, as one fill.
        nodes << drawing.shape(name, Shape::rounded(spot.adjusted(0.25, 0.25, -0.25, -0.25), look.radius),
                               colours.solid(Themes::mixed(color, Qt::white, look.fillOpacity)), Stroke{.paint = colours.solid(color), .width = 0.5},
                               std::nullopt, {.description = marker.definition.describe(marker.value), .locked = locked});
        const MarkerRender::GlyphPaths glyph = MarkerRender::glyphPaths(marker.definition.glyph, look.glyphRect);
        const QString ink = colours.solid(look.glyphInk);
        nodes << drawing.shape(name + QStringLiteral(" – glyph"), Shape::paths({Part{glyph.fill}, Part{glyph.stroke, false, true}}), ink,
                               Stroke{.paint = ink, .width = glyph.strokeWidth, .roundEnds = true}, std::nullopt, {.locked = locked});
        if (!look.sparkle.isEmpty())
            nodes << drawing.shape(QStringLiteral("Set by the assistant"), Shape::paths({Part{polygon(look.sparkle), true, true}}),
                                   colours.solid(MarkerRender::kSparkle), Stroke{.paint = colours.solid(Qt::white), .width = 0.5}, std::nullopt,
                                   {.locked = locked});
    }

    // What a screen reader says of an item: "Task, 21 Sep to 4 Oct, 60% complete".
    QString describe(const GanttItem &it) const
    {
        const QLocale loc;
        const QString format = QStringLiteral("d MMM");
        const QString start = loc.toString(it.start, format);
        // The last day worked, as a label's dates have it.
        const QString finish = loc.toString(std::max(it.start, it.finish().addDays(-1)), format);
        const bool isMilestone = it.kind == ItemKind::Milestone;
        QString text = Kinds::displayName(it.kind) + QStringLiteral(", ") + start;
        if (!isMilestone && start != finish)
            text += QStringLiteral(" to ") + finish;
        if (it.isRepeating())
            text += QStringLiteral(", repeats ") + it.recurrence->text();
        if (!isMilestone && it.percentComplete > 0)
            text += QStringLiteral(", %1% complete").arg(std::lround(std::min(1.0, it.percentComplete) * 100));
        return text;
    }

    // MARK: Links

    void drawLink(const Dependency &d, bool isCritical)
    {
        const GanttItem *from = m.find(d.from), *to = m.find(d.to);
        const QPolygonF route = Geometry::dependencyPath(m, d, cm);
        if (!from || !to || route.size() < 4)
            return;
        auto end = [&](const QUuid &id, bool finish) -> std::optional<PptxDrawing::End> {
            const auto at = attachments.constFind(cm.folding.shown(id));
            return at == attachments.constEnd() ? std::nullopt : std::optional(PptxDrawing::End{at->shape, finish ? at->right : at->left});
        };
        const ChartRenderer::LinkLook look = ChartRenderer::linkLook(m.theme, isCritical);
        add(drawing.connector(from->name + QStringLiteral(" to ") + to->name, route, end(d.from, DependencyTypes::predecessorUsesFinish(d.type)),
                              end(d.to, DependencyTypes::successorUsesFinish(d.type)),
                              Stroke{.paint = colours.solid(look.color), .width = look.width, .head = PptxDrawing::ArrowHead::Triangle,
                                     .headLength = kLinkHead}));
    }

    // MARK: Label column

    void drawLabelColumn(double left, const std::optional<SwimlaneLayout::Layout> &lanes)
    {
        const auto l = LabelColumn::layout(m, cm);
        if (!l)
            return;
        const double top = cm.headerTop(), bottom = cm.chartBottom(), width = l->width(), right = left + width;
        const QString subtle = colours.solid(Themes::pageSecondary(m.theme));
        const QList<double> offsets = l->columnOffsets();
        QVector<Node> nodes;
        band(nodes, QStringLiteral("Page"), QRectF(left, top, width, bottom - top), colours.pageFill());
        const ChartRenderer::PageGrid grid = ChartRenderer::pageGrid(m, cm, page, today);
        band(nodes, QStringLiteral("Header"), QRectF(left, top, width, ChartMetrics::kHeaderHeight), colours.solid(grid.headerFill));
        if (lanes)
            nodes += laneBands(*lanes, left, right);
        for (int i = 0; i < l->columns.size(); ++i) {
            const LabelColumn::Column &c = l->columns[i];
            label(nodes, c.title, left + offsets[i] + (c.leading ? LabelColumn::kPadding : c.width - LabelColumn::kPadding),
                  top + ChartMetrics::kHeaderHeight / 2, l->detailSize, subtle,
                  {.bold = true, .align = c.leading ? HAlign::Left : HAlign::Right, .family = l->fontFamily});
        }
        QVector<QLineF> rows;
        for (int r = 0; r <= cm.rowCount; ++r)
            if (!cm.folding.isFolded(r)) {
                const double y = std::round(cm.yForRow(r)) + 0.5;
                rows << QLineF(left, y, right, y);
            }
        rules(nodes, QStringLiteral("Rows"), rows, Stroke{.paint = colours.solid(LabelColumn::rowLineColor(m.theme))});
        for (const LabelColumn::Row &r : l->rows) {
            const double y = cm.yForRow(r.row) + cm.rowHeight / 2;
            label(nodes, l->fittedName(r), left + LabelColumn::kPadding + r.depth * LabelColumn::kIndent, y, l->nameSize, colours.inkFill(),
                  {.bold = r.isSummary, .family = l->fontFamily, .name = r.name});
            for (int i = 0; i < r.details.size(); ++i)
                label(nodes, r.details[i], left + offsets[i + 1] + l->columns[i + 1].width - LabelColumn::kPadding, y, l->detailSize, subtle,
                      {.align = HAlign::Right, .family = l->fontFamily});
        }
        rules(nodes, QStringLiteral("Edge"), {QLineF(right - 0.5, top, right - 0.5, bottom)},
              Stroke{.paint = colours.solid(QColor(0, 0, 0, LabelColumn::kEdgeAlpha))});
        add(drawing.group(QStringLiteral("Label Column"), nodes, {.locked = true}));
    }

    // MARK: Timeline

    void drawTimeline()
    {
        using Layout = Timeline::Layout;
        if (!m.showsTimeline || cm.timelineHeight <= 0)
            return;
        const Layout layout(m, cm.origin, cm.dayWidth, cm.leadingWidth);
        const CriticalPathAnalysis critical = m.showsCriticalPath ? CriticalPathAnalysis::compute(m) : CriticalPathAnalysis();
        const double down = cm.timelineTop(); // the band is laid out from the top of the page, beneath any title
        const QString subtle = colours.solid(Themes::pageSecondary(m.theme));
        const double halo = CriticalPathAnalysis::kHaloWidth;
        const Stroke red{.paint = colours.solid(CriticalPathAnalysis::highlightColor()), .width = halo};
        const QRectF whole = layout.band.translated(0, down);
        QVector<Node> nodes;
        band(nodes, QStringLiteral("Band"), whole, colours.solid(Timeline::kGrid, 0.05));
        rules(nodes, QStringLiteral("Edge"), {QLineF(whole.bottomLeft(), whole.bottomRight())}, Stroke{.paint = colours.solid(Timeline::kGrid, 0.35)});
        const double titleY = down + Layout::kTitleHeight / 2;
        label(nodes, Layout::title(), Layout::kTitleX, titleY, Layout::kTitleFontSize, subtle, {.bold = true});
        label(nodes, layout.span, layout.spanX(), titleY, Layout::kTitleFontSize, subtle);
        // The band runs the length of the page, whatever of it the slide shows.
        if (const auto track = onSlide(layout.backdrop.translated(0, down)))
            nodes << fixed(QStringLiteral("Track"), Shape::rounded(*track, 6), colours.solid(Timeline::kGrid, 0.12),
                           Stroke{.paint = colours.solid(Timeline::kGrid, 0.3), .width = 0.75});
        if (layout.isEmpty())
            label(nodes, Layout::emptyMessage(), Layout::kTitleX + 4, down + layout.backdrop.center().y(), Layout::kNameFontSize,
                  colours.solid(Themes::pageSecondary(m.theme), 0.6));
        for (const Layout::Bar &b : layout.bars) {
            const QRectF frame = b.rect.translated(0, down);
            if (const auto shown = onSlide(frame)) {
                if (critical.isCritical(b.id))
                    nodes << fixed(b.name + QStringLiteral(" – critical"), Shape::rounded(shown->adjusted(-halo, -halo, halo, halo), 4 + halo), {}, red);
                nodes << fixed(b.name, Shape::rounded(*shown, 4), colours.solid(b.color));
            }
            auto ink = [&](double opacity) { return b.labelInside ? colours.solid(Layout::labelInk(b.color), opacity) : colours.inkFill(opacity); };
            label(nodes, b.name, b.labelX, frame.center().y() - Layout::kNameRise, Layout::kNameFontSize, ink(1), {.bold = true});
            label(nodes, b.dates, b.labelX, frame.center().y() + Layout::kDateDrop, Layout::kDateFontSize, ink(0.8));
        }
        for (const Layout::Milestone &ms : layout.milestones) {
            const QPointF c = ms.center + QPointF(0, down);
            auto diamond = [&](double size) { return Shape::diamond(QRectF(c.x() - size / 2, c.y() - size / 2, size, size)); };
            if (page.contains(c)) {
                if (critical.isCritical(ms.id))
                    nodes << fixed(ms.name + QStringLiteral(" – critical"), diamond(Layout::kDiamondSize + halo * 3), {}, red);
                nodes << fixed(ms.name, diamond(Layout::kDiamondSize), colours.solid(ms.color));
            }
            label(nodes, ms.name, ms.labelX, c.y() - Layout::kNameRise, Layout::kNameFontSize, colours.inkFill(), {.bold = true});
            label(nodes, ms.date, ms.labelX, c.y() + Layout::kDateDrop, Layout::kDateFontSize, subtle);
        }
        add(drawing.group(QStringLiteral("Timeline"), nodes, {.locked = true}));
    }

    // MARK: Legend

    void drawLegend()
    {
        const auto l = MarkerRender::legendLayout(m, cm, QFont());
        if (!l)
            return;
        QVector<Node> nodes;
        // On the page's colour, so the grid's lines stop where it starts.
        band(nodes, QStringLiteral("Page"), l->band, colours.pageFill());
        rules(nodes, QStringLiteral("Edge"), {QLineF(l->band.topLeft(), l->band.topRight())}, Stroke{.paint = colours.solid(MarkerRender::kLegendEdge)});
        for (const auto &s : l->swatches)
            nodes << fixed(s.label, Shape::rounded(s.rect, 3), colours.solid(s.color),
                           Stroke{.paint = colours.solid(Themes::boxBorder(s.color)), .width = 0.5});
        for (const auto &c : l->chips)
            chip(nodes, c.marker, c.rect, true);
        for (const auto &t : l->texts)
            label(nodes, t.text, t.at.x(), t.at.y(), MarkerRender::kLegendFontSize, colours.inkFill(), {.bold = t.bold});
        add(drawing.group(QStringLiteral("Legend"), nodes, {.locked = true}));
    }

    // MARK: Resource utilisation graph

    void drawResourceGraph()
    {
        if (cm.resourceGraphHeight <= 0)
            return;
        const ResourceUtilization u = ResourceUtilization::compute(m, cm.origin, cm.dayCount);
        const ResourceGraph::Geometry g(cm, u);
        const ResourceGraph::Look look(m.theme);
        const double size = ResourceGraph::Geometry::kLabelFontSize;
        QVector<Node> nodes;
        band(nodes, QStringLiteral("Band"), g.band, colours.solid(look.grid, 0.05));
        rules(nodes, QStringLiteral("Edge"), {QLineF(g.band.topLeft(), g.band.topRight())}, Stroke{.paint = colours.solid(look.line(0.35))});
        const ResourceGraph::Strip title = ResourceGraph::strip(g, u, look, QFont());
        for (const auto &c : title.chips)
            if (page.contains(c.rect))
                nodes << fixed(c.name, Shape::rounded(c.rect, 1.5), colours.solid(c.color));
        for (const auto &t : title.texts)
            label(nodes, t.text, t.at.x(), t.at.y(), size, colours.solid(t.color), {.bold = t.semibold});
        if (!u.isEmpty())
            drawLoads(nodes, u, g, look);
        add(drawing.group(QStringLiteral("Resource Utilisation"), nodes, {.locked = true}));
    }

    void drawLoads(QVector<Node> &nodes, const ResourceUtilization &u, const ResourceGraph::Geometry &g, const ResourceGraph::Look &look)
    {
        QVector<QLineF> levels;
        for (double v : g.gridValues())
            levels << QLineF(g.plot.left(), g.y(v), g.plot.right(), g.y(v));
        rules(nodes, QStringLiteral("Levels"), levels, Stroke{.paint = colours.solid(look.line(0.18)), .width = 0.5});
        rules(nodes, QStringLiteral("Base"), {QLineF(g.plot.bottomLeft(), g.plot.bottomRight())}, Stroke{.paint = colours.solid(look.line(0.4)), .width = 0.75});

        // Each resource's bars are one shape, and everything over what they can do another.
        QHash<QUuid, QVector<QRectF>> bars;
        QVector<QRectF> over;
        for (int day = 0; day < u.days.size(); ++day) {
            if (!cm.isVisible(cm.origin.addDays(day)))
                continue;
            double running = 0;
            for (const ResourceUtilization::Segment &s : u.days[day].segments) {
                const double top = running + s.demand;
                if (const auto shown = onSlide(g.segmentRect(day, running, top, cm)))
                    bars[s.resourceID] << *shown;
                if (const auto excess = s.isOverallocated() ? onSlide(g.segmentRect(day, top - s.excess(), top, cm)) : std::nullopt)
                    over << *excess;
                running = top;
            }
        }
        for (const Resource &r : m.resources)
            if (const auto rects = bars.constFind(r.id); rects != bars.constEnd())
                nodes << fixed(r.name + QStringLiteral(" – days"), Shape::paths({Part{area(*rects)}}), colours.solid(r.color, ResourceGraph::kBarOpacity));
        if (!over.isEmpty()) {
            QPainterPath hatch;
            for (const QRectF &r : std::as_const(over))
                for (const QLineF &line : ResourceGraph::hatchLines(r)) {
                    hatch.moveTo(line.p1());
                    hatch.lineTo(line.p2());
                }
            nodes << fixed(QStringLiteral("Over capacity"), Shape::paths({Part{area(over), false, true}, Part{hatch, false, true}}), {},
                           Stroke{.paint = colours.solid(ResourceGraph::kOverAllocationMark), .width = 0.75});
        }

        QPolygonF capacity;
        for (const QLineF &level : ResourceGraph::capacityLevels(g, u, cm)) {
            const double left = std::max(page.left(), level.x1()), right = std::min(page.right(), level.x2());
            if (right > left)
                capacity << QPointF(left, level.y1()) << QPointF(right, level.y1());
        }
        if (capacity.size() > 1)
            nodes << fixed(QStringLiteral("Capacity"), Shape::paths({Part{polygon(capacity, false), false, true}}), {},
                           Stroke{.paint = colours.solid(ResourceGraph::kCapacity), .dash = {4, 1}}); // squared off, as the grid's are
        for (const ResourceGraph::AxisLabel &a : ResourceGraph::axisLabels(g, u, ResourceGraph::labelFont(QFont(), false))) {
            if (!page.contains(a.panel))
                continue;
            nodes << fixed(QStringLiteral("Level"), Shape::rounded(a.panel, 2), colours.pageFill(look.panel.alphaF()));
            label(nodes, a.text, a.panel.center().x(), a.panel.center().y(), ResourceGraph::Geometry::kLabelFontSize, colours.solid(look.ink),
                  {.align = HAlign::Center});
        }
    }
};

} // namespace

PptxPackage PptxChartRenderer::package(const ChartModel &m, const QList<QUuid> &ids) { return package(m, ChartPicture::make(m, ids)); }

PptxPackage PptxChartRenderer::package(const ChartModel &m, const ChartPicture::Picture &picture)
{
    // A slide has to have a shape, so with no frame it's widescreen.
    const SlideFrame frame = m.page.slideFrame == SlideFrame::None ? SlideFrame::Widescreen : m.page.slideFrame;
    const QSizeF size = SlideFrames::slideSize(frame);
    const QRectF crop = ChartPicture::framed(picture.content, frame);
    Slide slide(m, picture, crop, size.width() / std::max(1.0, crop.width()));

    PptxPackage out;
    out.title = m.resolvedPageTitle();
    out.size = size;
    out.shapes = slide.drawAll();
    const ChartTheme &theme = m.theme;
    const PptxColours &colours = slide.colours;
    out.theme.name = theme.name;
    out.theme.page = PptxColours::hex(colours.page);
    out.theme.ink = PptxColours::hex(colours.ink);
    out.theme.secondInk = PptxColours::hex(theme.palette.isEmpty() ? colours.ink : theme.palette.last());
    out.theme.secondPage = PptxColours::hex(theme.headerBackground ? flat(*theme.headerBackground, colours.page)
                                                                   : Themes::mixed(colours.page, colours.ink, 0.93));
    for (int i = 0; i < 6; ++i)
        out.theme.accents << PptxColours::hex(theme.palette.isEmpty() ? colours.ink : theme.palette[std::min<int>(i, theme.palette.size() - 1)]);
    out.theme.font = theme.fontFamily.value_or(kDefaultFont);
    return out;
}
