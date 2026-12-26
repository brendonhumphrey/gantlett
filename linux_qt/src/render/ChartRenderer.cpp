#include "ChartRenderer.h"

#include "MarkerRender.h"

#include "ChartPicture.h"
#include "LabelColumn.h"
#include "LabelPlacement.h"
#include "SwimlaneLayout.h"
#include "TitleBlock.h"
#include "Geometry.h"
#include "ResourceGraph.h"
#include "Timeline.h"
#include "DeadlineMark.h"
#include "model/Baseline.h"
#include "model/CriticalPath.h"
#include "model/GitLab.h"
#include "TextRender.h"

#include <QBrush>
#include <QLineF>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace ChartRenderer {

namespace {

const QColor kHeaderFill(0xF7, 0xF8, 0xFA);
const QColor kHeaderText(0x3C, 0x41, 0x4A);
const QColor kHeaderMinorText(0x9A, 0x9F, 0xA8); // same family as the week divider
const QColor kWeekend(0xF4, 0xF5, 0xF7);
const QColor kRowLine(0xF0, 0xF1, 0xF3);
const QColor kMinorLine(0xEE, 0xEF, 0xF1);
const QColor kMajorLine(0xC9, 0xCC, 0xD1);
const QColor kBoundaryRed(0xD8, 0x2C, 0x2C);
constexpr double kTier1 = 18;

// First boundary of `level` on or after d. Quarters and years follow the fiscal year, which
// starts in month `fy` (1 for the calendar year).
QDate periodStart(Resolution level, const QDate &d, int fy)
{
    switch (level) {
    case Resolution::Day: return d;
    case Resolution::Week: return d.addDays(-(d.dayOfWeek() - 1));
    case Resolution::Month: return QDate(d.year(), d.month(), 1);
    case Resolution::Quarter: return TimeScale::quarterStart(d, fy);
    case Resolution::Year: return TimeScale::yearStart(d, fy);
    }
    return d;
}

QDate advance(Resolution level, const QDate &d)
{
    switch (level) {
    case Resolution::Day: return d.addDays(1);
    case Resolution::Week: return d.addDays(7);
    case Resolution::Month: return d.addMonths(1);
    case Resolution::Quarter: return d.addMonths(3);
    case Resolution::Year: return d.addYears(1);
    }
    return d.addDays(1);
}

QDate nextBoundary(Resolution level, const QDate &d, int fy)
{
    const QDate start = periodStart(level, d, fy);
    return start == d ? d : advance(level, start);
}

Resolution finer(Resolution r)
{
    switch (r) {
    case Resolution::Year: return Resolution::Quarter;
    case Resolution::Quarter: return Resolution::Month;
    case Resolution::Month: return Resolution::Week;
    default: return Resolution::Day;
    }
}

template <typename F>
void forEachBoundary(Resolution level, const QDate &from, const QDate &to, int fy, F f)
{
    for (QDate d = nextBoundary(level, from, fy); d <= to; d = advance(level, d))
        f(d);
}

void headerText(QPainter &p, const QRectF &r, const QString &s, const QColor &c, double px, bool bold,
                Qt::Alignment align)
{
    QFont f(TextRender::defaultFamily());
    TextRender::setPixelSizeF(f, px, p.device());
    if (bold)
        f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(c);
    p.drawText(r, int(align) | Qt::TextSingleLine, s);
}

// Label for a tier-1 period of `level` (weeks are labelled by their start date, or their
// ISO week number).
QString tier1Label(Resolution level, const QDate &d, double width, const PageSettings &page)
{
    const QLocale loc;
    switch (level) {
    case Resolution::Week: return TimeScale::weekLabel(d, page.weekLabels, width >= 90);
    case Resolution::Month:
        return width >= 100 ? loc.toString(d, QStringLiteral("MMMM yyyy")) : loc.toString(d, QStringLiteral("MMM yy"));
    case Resolution::Quarter: return TimeScale::quarterLabel(d, page.fiscalYearStartMonth);
    case Resolution::Day:
    case Resolution::Year: return TimeScale::yearLabel(d, page.fiscalYearStartMonth);
    }
    return {};
}

} // namespace

QVector<HeaderLabel> headerPeriodLabels(const ChartModel &m, const ChartMetrics &cm, double clipLeft, double clipRight)
{
    const Resolution res = cm.resolution();
    const int fy = m.page.fiscalYearStartMonth;
    const Resolution tier1Level = res == Resolution::Day     ? Resolution::Week
                                : res == Resolution::Week    ? Resolution::Month
                                : res == Resolution::Quarter ? Resolution::Quarter
                                                             : Resolution::Year;
    const double pageLeft = cm.xForDate(cm.origin);
    const int d0 = std::max(0, int(cm.origin.daysTo(cm.dateAt(clipLeft))) - 1);
    const int d1 = std::min(cm.dayCount, int(cm.origin.daysTo(cm.dateAt(clipRight))) + 2);
    const QDate from = cm.origin.addDays(d0), to = cm.origin.addDays(d1);
    QVector<HeaderLabel> labels;
    for (QDate d = periodStart(tier1Level, from, fy); d <= to; d = advance(tier1Level, d)) {
        const QDate next = advance(tier1Level, d);
        const double x0 = cm.xForDate(d), x1 = cm.xForDate(next);
        const double labelX = std::max(x0, clipLeft) + 4;
        const double avail = x1 - labelX - 2;
        // A quarter too narrow for its year is named alone ("Q2") rather than cut short.
        const QString label = tier1Level == Resolution::Quarter && avail < 58 ? TimeScale::quarterName(d, fy)
                                                                               : tier1Label(tier1Level, d, x1 - x0, m.page);
        // A period whose cell (on the page) is too narrow for its name isn't named, rather
        // than having it cut off (v0.68): the part-week at the page's left edge, say.
        const double cell = x1 - std::max(x0, pageLeft);
        if (avail > 14 && cell >= TimeScale::estimatedLabelWidth(label))
            labels.push_back(HeaderLabel{label, labelX, avail, d, next});
    }
    return labels;
}

PageGrid pageGrid(const ChartModel &m, const ChartMetrics &cm, const QRectF &clipIn, const QDate &today)
{
    const QRectF page(QPointF(0, 0), cm.size());
    const QRectF clip = clipIn.isNull() ? page : clipIn.intersected(page);
    const double H = ChartMetrics::kHeaderHeight;
    const double T = cm.headerTop(); // the header sits below the title block and timeline, if any
    const double G = cm.gridTop();
    const double bottom = cm.height();
    const double dw = cm.dayWidth;
    const Resolution res = cm.resolution();

    // The page's colours under the chart's theme; unset ones are the port's own.
    const ChartTheme &theme = m.theme;
    auto gridLine = [&](const QColor &classicColor, double strength) {
        if (!theme.gridColor)
            return theme.gridStrength == 1 ? classicColor : QColor(classicColor.red(), classicColor.green(), classicColor.blue(),
                                                                    std::clamp(int(255 * theme.gridStrength), 0, 255));
        QColor c = *theme.gridColor;
        c.setAlphaF(float(std::clamp(strength * theme.gridStrength, 0.0, 1.0)));
        return c;
    };
    const QColor rowLine = gridLine(kRowLine, 0.12);
    const QColor minorLine = gridLine(kMinorLine, 0.15);
    const QColor majorLine = gridLine(kMajorLine, 0.35);
    const QColor headerInk = theme.headerText.value_or(kHeaderText);
    const QColor headerMinorInk = theme.headerText ? QColor(theme.headerText->red(), theme.headerText->green(),
                                                            theme.headerText->blue(), 140)
                                                   : kHeaderMinorText;
    PageGrid out;
    out.shade = theme.weekendColor.value_or(kWeekend);
    out.header = QRectF(clip.left(), T, clip.width(), H);
    out.headerFill = theme.headerBackground.value_or(kHeaderFill);

    const int fy = m.page.fiscalYearStartMonth;
    const int d0 = std::max(0, int(cm.origin.daysTo(cm.dateAt(clip.left()))) - 1);
    const int d1 = std::min(cm.dayCount, int(cm.origin.daysTo(cm.dateAt(clip.right()))) + 2);
    const QDate from = cm.origin.addDays(d0);
    const QDate to = cm.origin.addDays(d1);
    // A day's column, which has no width when it's a hidden weekend day.
    auto dayX = [&](const QDate &d) { return cm.xForDate(d); };
    auto upright = [](double x, double y0, double y1, const QColor &c) {
        const double xs = std::round(x) + 0.5; // crisp hairlines on screen
        return PageGrid::Line{QLineF(xs, y0, xs, y1), c, 1};
    };
    auto day = [&](const QDate &d, const QColor &c) { out.days << upright(dayX(d), G, bottom, c); };

    // Weekend shading, until the resolution is too coarse to read it, and never with the
    // weekends folded away, when there's nothing left to shade.
    if ((res == Resolution::Day || res == Resolution::Week || res == Resolution::Month) && !cm.hidesWeekends) {
        for (int i = d0; i < d1; ++i) {
            const QDate d = cm.origin.addDays(i);
            if (d.dayOfWeek() >= 6)
                out.shading << QRectF(dayX(d), G, dw, bottom - G);
        }
    }
    // The chart's holidays, shaded as weekends are, at the same resolutions, and still when
    // weekends are folded away: holidays aren't folded, only shaded.
    if (res == Resolution::Day || res == Resolution::Week || res == Resolution::Month) {
        for (const Holiday &h : m.holidays) {
            if (h.date < from || h.date > to)
                continue;
            // A weekend holiday is shaded as a weekend already, or folded away with it.
            if (h.date.dayOfWeek() >= 6)
                continue;
            out.shading << QRectF(dayX(h.date), G, dw, bottom - G);
        }
    }

    // Row lines.
    const int r0 = std::max(0, int(cm.rowAt(clip.top())));
    const int r1 = std::min(cm.rowCount, int(std::ceil(cm.rowAt(clip.bottom()))) + 1);
    for (int r = r0 + 1; r <= r1; ++r) {
        if (cm.folding.isFolded(r))
            continue;
        const double y = std::round(cm.yForRow(r)) + 0.5;
        out.rows << PageGrid::Line{QLineF(clip.left(), y, clip.right(), y), rowLine, 1};
    }

    // Vertical grid: the current level's boundaries strong, the next-finer level's as sublines.
    const Resolution minor = finer(res);
    const double weekColumns = cm.hidesWeekends ? 5 : 7;
    if (res == Resolution::Day) {
        for (int i = d0; i <= d1; ++i)
            if (cm.isVisible(cm.origin.addDays(i)))
                day(cm.origin.addDays(i), minorLine);
        forEachBoundary(Resolution::Week, from, to, fy, [&](const QDate &d) { day(d, majorLine); });
    } else {
        const double minorSpacing = minor == Resolution::Day     ? dw
                                  : minor == Resolution::Week    ? weekColumns * dw
                                  : minor == Resolution::Month   ? 30 * dw * weekColumns / 7
                                                                 : 91 * dw * weekColumns / 7;
        if (minorSpacing >= 3)
            forEachBoundary(minor, from, to, fy, [&](const QDate &d) { day(d, minorLine); });
        forEachBoundary(res, from, to, fy, [&](const QDate &d) { day(d, majorLine); });
    }

    // Header, below the timeline band.
    auto across = [&](double y, const QColor &c) { out.headerRules << PageGrid::Line{QLineF(clip.left(), T + y, clip.right(), T + y), c, 1}; };
    auto tick = [&](double x, double y0, double y1, const QColor &c) { out.headerLines << upright(x, T + y0, T + y1, c); };
    auto label = [&](const QRectF &r, const QString &text, const QColor &c, double size, bool bold, Qt::Alignment align) {
        if (!text.isEmpty())
            out.labels << PageGrid::Label{r.translated(0, T), text, c, size, bold, align | Qt::AlignVCenter};
    };
    across(kTier1 + 0.5, theme.gridColor ? minorLine : QColor(0xE1, 0xE3, 0xE6));

    // Tier 1: the coarser period label, drawn from the period containing the left edge. At
    // Quarter it's the quarter itself ("Q3 2026"), since its cells are months.
    const Resolution tier1Level = res == Resolution::Day     ? Resolution::Week
                                : res == Resolution::Week    ? Resolution::Month
                                : res == Resolution::Quarter ? Resolution::Quarter
                                                             : Resolution::Year;
    for (QDate d = periodStart(tier1Level, from, fy); d <= to; d = advance(tier1Level, d))
        tick(dayX(d), 0, kTier1, majorLine);
    for (const HeaderLabel &period : headerPeriodLabels(m, cm, clip.left(), clip.right()))
        label(QRectF(period.x, 0, period.width, kTier1), period.text, headerInk, 11, true, Qt::AlignLeft);

    // Tier 2: the current resolution's own cells.
    const QLocale loc;
    switch (res) {
    case Resolution::Day: {
        const bool everyNumber = dw >= 18;
        for (int i = d0; i < d1; ++i) {
            const QDate d = cm.origin.addDays(i);
            if (!cm.isVisible(d))
                continue;
            const double x = dayX(d);
            tick(x, kTier1, H, d.dayOfWeek() == 1 ? majorLine : minorLine);
            if (everyNumber || d.dayOfWeek() == 1)
                label(QRectF(x, kTier1 + 1, everyNumber ? dw : weekColumns * dw, 13), QString::number(d.day()), headerInk, 10, false,
                      everyNumber ? Qt::AlignHCenter : Qt::AlignLeft);
            label(QRectF(x, kTier1 + 13, dw, H - kTier1 - 13), loc.dayName(d.dayOfWeek(), QLocale::LongFormat).left(1),
                  headerMinorInk, 8.5, false, Qt::AlignHCenter);
        }
        break;
    }
    case Resolution::Week: {
        const double weekW = weekColumns * dw;
        int n = 0;
        const bool numbered = m.page.weekLabels == WeekLabels::Number;
        const int stride = weekW >= (numbered ? 26 : 18) ? 1 : 2;
        forEachBoundary(Resolution::Week, from.addDays(-7), to, fy, [&](const QDate &d) {
            const double x = dayX(d);
            tick(x, kTier1, H, majorLine);
            if (n++ % stride == 0) {
                const QString text = !numbered             ? QString::number(d.day())
                                   : weekW * stride >= 26 ? TimeScale::weekLabel(d, WeekLabels::Number)
                                                           : QString::number(d.weekNumber());
                label(QRectF(x + 2, kTier1, weekW * stride - 2, H - kTier1), text, headerInk, 10, false, Qt::AlignLeft);
            }
        });
        break;
    }
    case Resolution::Month:
    case Resolution::Quarter:
        // Months in their cells; at Quarter the quarters' boundaries are the strong lines.
        forEachBoundary(Resolution::Month, periodStart(Resolution::Month, from, fy), to, fy, [&](const QDate &d) {
            const double x0 = dayX(d), x1 = dayX(d.addMonths(1));
            const bool strong = res == Resolution::Month || TimeScale::isQuarterStart(d, fy);
            tick(x0, kTier1, H, strong ? majorLine : minorLine);
            const QString name = loc.monthName(d.month(), QLocale::ShortFormat);
            const QString shown = x1 - x0 >= 26 ? name : x1 - x0 >= 8 ? name.left(1) : QString();
            label(QRectF(x0, kTier1, x1 - x0, H - kTier1), shown, res == Resolution::Month ? headerInk : headerMinorInk,
                  res == Resolution::Month ? 10 : 9, false, Qt::AlignHCenter);
        });
        break;
    case Resolution::Year:
        // Quarters in their cells, the years' boundaries strong.
        forEachBoundary(Resolution::Quarter, periodStart(Resolution::Quarter, from, fy), to, fy, [&](const QDate &d) {
            const double x0 = dayX(d), x1 = dayX(d.addMonths(3));
            tick(x0, kTier1 + 12, H, TimeScale::isYearStart(d, fy) ? majorLine : minorLine);
            if (x1 - x0 >= 16)
                label(QRectF(x0, kTier1 + 10, x1 - x0, H - kTier1 - 10), TimeScale::quarterName(d, fy), headerMinorInk, 8, false,
                      Qt::AlignHCenter);
        });
        break;
    }
    across(H - 0.5, majorLine);

    // Project end: red dashed. Today (inside the project span): red dotted, full height.
    const double end = cm.xForDate(m.projectEnd);
    out.projectEnd = {QLineF(end, G, end, bottom), kBoundaryRed, 1.4};
    if (today >= m.projectStart && today <= m.projectEnd) {
        // Mid-day, or on the Monday's edge when today is a hidden weekend day.
        const double x = cm.xForDate(today) + (cm.isVisible(today) ? dw / 2 : 0);
        // From the top of the timeline band down: the title block above it is left clear.
        out.today = PageGrid::Line{QLineF(x, cm.timelineTop(), x, bottom), theme.todayLine.value_or(kBoundaryRed), 1.4};
    }
    return out;
}

void paintBackground(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const QRectF &clipIn, const QDate &today,
                     bool swimlanes)
{
    const QRectF page(QPointF(0, 0), cm.size());
    const QRectF clip = clipIn.isNull() ? page : clipIn.intersected(page);
    const PageGrid grid = pageGrid(m, cm, clipIn, today);
    auto draw = [&](const QVector<PageGrid::Line> &lines, Qt::PenCapStyle cap) {
        for (const PageGrid::Line &l : lines) {
            p.setPen(QPen(l.color, l.width, Qt::SolidLine, cap));
            p.drawLine(l.line);
        }
    };

    p.save();
    p.fillRect(page, m.theme.pageBackground.value_or(Qt::white));
    for (const QRectF &r : grid.shading)
        p.fillRect(r, grid.shade);
    // The swimlanes' tint, beneath the grid's lines.
    const std::optional<SwimlaneLayout::Layout> lanes = swimlanes ? SwimlaneLayout::layout(m, cm) : std::nullopt;
    if (lanes)
        SwimlaneLayout::paintTint(p, *lanes, clip.left(), clip.right());
    draw(grid.rows, Qt::SquareCap);
    draw(grid.days, Qt::FlatCap);
    if (lanes)
        SwimlaneLayout::paintEdges(p, *lanes, clip.left(), clip.right());
    p.fillRect(grid.header, grid.headerFill);
    draw(grid.headerRules.first(1), Qt::SquareCap);
    draw(grid.headerLines, Qt::FlatCap);
    for (const PageGrid::Label &l : grid.labels)
        headerText(p, l.rect, l.text, l.color, l.size, l.bold, l.align);
    draw(grid.headerRules.sliced(1), Qt::SquareCap);
    p.setPen(QPen(grid.projectEnd.color, grid.projectEnd.width, Qt::DashLine));
    p.drawLine(grid.projectEnd.line);
    if (grid.today) {
        p.setPen(QPen(grid.today->color, grid.today->width, Qt::DotLine));
        p.drawLine(grid.today->line);
    }
    p.restore();
}

void paintArrowHead(QPainter &p, const QPointF &tip, const QPointF &from, double size, const QColor &color)
{
    QLineF dir(tip, from);
    if (dir.length() == 0)
        return;
    dir.setLength(size);
    const QPointF back = dir.p2();
    const QPointF perp(-(back.y() - tip.y()) * 0.55, (back.x() - tip.x()) * 0.55);
    QPolygonF head;
    head << tip << back + perp << back - perp;
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPolygon(head);
}

LinkLook linkLook(const ChartTheme &theme, bool critical)
{
    if (critical)
        return {CriticalPathAnalysis::highlightColor(), theme.linkWidth + 1};
    // The port's links have always been a touch finer than the Mac's 1.5.
    return {theme.linkColor.value_or(QColor(0x5B, 0x62, 0x70)), theme.linkWidth == 1.5 ? 1.3 : theme.linkWidth};
}

QColor baselineColor() { return QColor::fromRgbF(0.55, 0.58, 0.63); }

void paintDependency(QPainter &p, const ChartModel &m, const Dependency &d, const ChartMetrics &cm,
                     const LinkLook &look)
{
    const QPolygonF path = Geometry::dependencyPath(m, d, cm);
    if (path.size() < 2)
        return;
    const auto [color, width] = look;
    p.save();
    QPen pen(color, width);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    // Stop the shaft short of the tip so the line doesn't poke through the head.
    QPolygonF shaft = path;
    QLineF last(shaft[shaft.size() - 2], shaft.last());
    if (last.length() > 5)
        last.setLength(last.length() - 5);
    shaft.last() = last.p2();
    if (m.theme.linkCorners == LinkCorners::Rounded && shaft.size() > 2) {
        // Each corner cut back by up to 6pt and bridged with a curve through it.
        QPainterPath rounded(shaft.first());
        for (int i = 1; i + 1 < shaft.size(); ++i) {
            const QPointF prev = shaft[i - 1], corner = shaft[i], next = shaft[i + 1];
            const double in = QLineF(prev, corner).length(), out = QLineF(corner, next).length();
            const double r = std::min({6.0, in / 2, out / 2});
            if (r <= 0.5) {
                rounded.lineTo(corner);
                continue;
            }
            rounded.lineTo(corner + (prev - corner) * (r / in));
            rounded.quadTo(corner, corner + (next - corner) * (r / out));
        }
        rounded.lineTo(shaft.last());
        p.drawPath(rounded);
    } else {
        p.drawPolyline(shaft);
    }
    paintArrowHead(p, path.last(), path[path.size() - 2], kLinkHead, color);
    p.restore();
}

QRectF gitlabOutlineRect(const GitLab::Outline &outline, const GanttItem &it, const ChartMetrics &cm)
{
    GanttItem there = it;
    there.start = outline.start;
    if (it.kind != ItemKind::Milestone)
        there.duration = int(outline.start.daysTo(outline.finish));
    constexpr double kClear = 4;
    const double sides = it.kind == ItemKind::Milestone ? kClear : 0; // a bar's ends are its dates
    return Geometry::unanchoredFrame(there, cm).adjusted(-sides, -kClear, sides, kClear);
}

QRectF baselineMarkRect(const GanttItem &it, const ChartMetrics &cm)
{
    if (!it.baselineStart || !it.baselineFinish)
        return {};
    const double rowTop = cm.yForRow(it.row);
    const double x0 = cm.xForDate(*it.baselineStart);
    if (it.kind == ItemKind::Milestone) {
        const double s = std::max(7.0, cm.rowHeight * 0.3);
        return QRectF(x0 - s / 2, rowTop + cm.rowHeight * 0.95 - s, s, s);
    }
    const double h = std::max(3.0, cm.rowHeight * 0.1);
    return QRectF(x0, rowTop + cm.rowHeight * 0.87, std::max(3.0, cm.xForDate(*it.baselineFinish) - x0), h);
}

namespace {

Qt::Alignment qtAlign(HAlign h)
{
    switch (h) {
    case HAlign::Left: return Qt::AlignLeft;
    case HAlign::Right: return Qt::AlignRight;
    default: return Qt::AlignHCenter;
    }
}

QPen outlinePen(const QColor &c, int darker, double w = 1.0)
{
    QPen pen(c.darker(darker), w);
    pen.setJoinStyle(Qt::RoundJoin);
    return pen;
}

// Circles of initials in each resource's colour, and a grey "+N" counter.
void paintBadges(QPainter &p, const Geometry::BadgeLayout &b, const QRectF &bar)
{
    if (b.isEmpty())
        return;
    const QVector<QRectF> circles = b.circles(bar);
    QFont font = p.font();
    TextRender::setPixelSizeF(font, b.diameter * kBadgeText, p.device());
    font.setWeight(QFont::DemiBold);
    p.save();
    p.setFont(font);
    for (int i = 0; i < circles.size(); ++i) {
        const bool counter = i >= b.shown.size();
        QColor fill = counter ? kBadgeCounter : b.shown[i]->color;
        if (!counter)
            fill.setAlphaF(b.shown[i]->opacity);
        p.setPen(QPen(kBadgeRim, 1));
        p.setBrush(fill);
        p.drawEllipse(circles[i]);
        p.setPen(Qt::white);
        p.drawText(circles[i], Qt::AlignCenter, counter ? b.overflowLabel() : b.shown[i]->initials());
    }
    p.restore();
}

// Each baselined item's planned span, under the items (the Mac's BaselineMark): a thin grey
// bar tucked beneath the item's own bar in its row, or a hollow diamond for a milestone,
// edged red once the item finishes late. Drawn from the committed plan, so a baseline stays
// put while its item is dragged away from it.
void paintBaselines(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const QSet<QUuid> *only)
{
    const QColor fill = baselineColor();
    const QColor late = CriticalPathAnalysis::highlightColor();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const GanttItem &it : m.items) {
        if ((only && !only->contains(it.id)) || cm.folding.isHidden(it.id) || !Baseline::variance(it))
            continue;
        const bool isLate = Baseline::variance(it)->isLate();
        const QRectF r = baselineMarkRect(it, cm);
        if (it.kind == ItemKind::Milestone) {
            QPolygonF diamond;
            diamond << QPointF(r.center().x(), r.top()) << QPointF(r.right(), r.center().y())
                    << QPointF(r.center().x(), r.bottom()) << QPointF(r.left(), r.center().y());
            p.setPen(QPen(isLate ? late : fill, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(diamond);
        } else {
            const double h = r.height();
            QColor f = fill;
            f.setAlphaF(0.75);
            p.setPen(isLate ? QPen(late, 1) : QPen(Qt::NoPen));
            p.setBrush(f);
            p.drawRoundedRect(r, h / 2, h / 2);
        }
    }
    p.restore();
}

// A dashed outline where GitLab has each, joined to its item when they stand apart: by an
// arrow when the item's dates are on their way there.
void paintOutlines(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const QVector<GitLab::Outline> &outlines)
{
    const QColor color(0xD9, 0x77, 0x06);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const GitLab::Outline &o : outlines) {
        const GanttItem *it = m.find(o.item);
        if (!it || cm.folding.isHidden(o.item))
            continue;
        const QRectF there = gitlabOutlineRect(o, *it, cm), here = Geometry::frame(*it, cm);
        QPen pen(color, 1.5);
        pen.setDashPattern({4, 2.5});
        p.setPen(pen);
        p.setBrush(QColor(color.red(), color.green(), color.blue(), 26));
        if (it->kind == ItemKind::Milestone)
            p.drawPolygon(QPolygonF{{there.center().x(), there.top()}, {there.right(), there.center().y()},
                                    {there.center().x(), there.bottom()}, {there.left(), there.center().y()}});
        else
            p.drawRoundedRect(there, 4, 4);
        const bool isLater = here.left() > there.right();
        const QPointF from(isLater ? there.right() : there.left(), here.center().y());
        // Short of the handles the item has when it's selected, if there's room.
        const double gap = std::max(here.left() - there.right(), there.left() - here.right());
        const double clear = gap >= 30 ? 16 : 0;
        const QPointF to(isLater ? here.left() - clear : here.right() + clear, here.center().y());
        if (gap < 6)
            continue;
        p.setPen(QPen(color, 1.5));
        p.drawLine(from, to);
        if (o.isGoing)
            paintArrowHead(p, to, from, 7, color);
    }
    p.restore();
}

} // namespace

static QBrush boxFill(const GanttItem &it, const QRectF &f, const QColor &first, const QColor &second)
{
    if (!it.gradient)
        return first;
    // The gradient line runs across the box's unit square at the angle (y down), mapped onto
    // the box, as the Mac and its SVG draw it.
    const double theta = it.gradient->angle * M_PI / 180;
    const double c = std::cos(theta) / 2, s = std::sin(theta) / 2;
    QLinearGradient g(QPointF(f.left() + f.width() * (0.5 - c), f.top() + f.height() * (0.5 - s)),
                      QPointF(f.left() + f.width() * (0.5 + c), f.top() + f.height() * (0.5 + s)));
    g.setColorAt(0, first);
    g.setColorAt(1, second);
    return g;
}

void paintItem(QPainter &p, const ChartModel &m, const GanttItem &it, const ChartMetrics &cm, bool critical)
{
    const QRectF f = Geometry::frame(it, cm);
    const TextRender::LabelStyle style = TextRender::labelStyle(it, m.theme, p.device());
    const QRectF label = Geometry::labelRect(it, cm);
    const MarkerRender::ChipLayout chips =
        MarkerRender::chipLayout(m.showsMarkers ? m.appliedMarkers(it) : QVector<AppliedMarker>(), it.kind, f.size());
    // A schedule item's label: where it goes and what it says, drawn in the painter's own font
    // resolution but the placement's colour.
    const std::optional<LabelPlacement::Placement> placed = LabelPlacement::place(m, it, cm);
    TextRender::LabelStyle placedStyle = style;
    if (placed)
        placedStyle.color = placed->style.color;
    auto paintOutsideLabel = [&] {
        if (!placed || placed->rect.isNull())
            return;
        // A little slack beyond the measured width, so a device's own rounding never elides it.
        switch (placed->spot) {
        case LabelPlacement::Spot::Beside:
            TextRender::drawLine(p, placed->rect.adjusted(0, -2, 24, 2), placed->text, placedStyle, Qt::AlignLeft | Qt::AlignVCenter);
            break;
        case LabelPlacement::Spot::Before:
            TextRender::drawLine(p, placed->rect.adjusted(-24, -2, 0, 2), placed->text, placedStyle, Qt::AlignRight | Qt::AlignVCenter);
            break;
        case LabelPlacement::Spot::Above:
            TextRender::drawLine(p, placed->rect.adjusted(-12, -2, 12, 2), placed->text, placedStyle, Qt::AlignHCenter | Qt::AlignVCenter);
            break;
        default: break;
        }
    };

    p.save();
    // A box's opacity fades its fill only, so it applies that itself (below).
    if (it.kind != ItemKind::Box)
        p.setOpacity(p.opacity() * it.opacity);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setTransform(Geometry::rotation(it, cm), true);

    // A task's bar and a milestone's shape, less anything on them.
    auto paintBar = [&](const GanttItem &one, const QRectF &r) {
        const double radius = Geometry::taskRadius(m.theme, r);
        QPainterPath bar;
        bar.addRoundedRect(r, radius, radius);
        p.setPen(Qt::NoPen);
        p.setBrush(one.color);
        p.drawPath(bar);
        if (m.theme.progressStyle == ProgressStyle::DarkenDone && one.percentComplete > 0) {
            p.save();
            p.setClipPath(bar);
            p.fillRect(QRectF(r.left(), r.top(), r.width() * one.percentComplete, r.height()), one.color.darker(125));
            p.restore();
        } else if (m.theme.progressStyle == ProgressStyle::LightenRemaining && one.percentComplete < 1) {
            // The part still to do, paled, so the done part reads as the bar at full strength.
            p.save();
            p.setClipPath(bar);
            const double done = r.width() * one.percentComplete;
            p.fillRect(QRectF(r.left() + done, r.top(), r.width() - done, r.height()), QColor(255, 255, 255, 128));
            p.restore();
        }
        p.setPen(outlinePen(one.color, 125));
        p.setBrush(Qt::NoBrush);
        p.drawPath(bar);
    };
    auto paintMilestone = [&](const GanttItem &one, const QRectF &r) {
        p.setPen(outlinePen(one.color, 130));
        p.setBrush(one.color);
        p.drawPolygon(QPolygonF(Themes::milestone(m.theme.milestoneShape, r)));
    };
    // The rest of a series, as bare shapes: the first carries the name.
    for (const Geometry::Occurrence &one : Geometry::laterOccurrences(m, it, cm)) {
        if (it.kind == ItemKind::Milestone)
            paintMilestone(one.item, one.rect);
        else
            paintBar(one.item, one.rect);
    }

    switch (it.kind) {
    case ItemKind::Task: {
        const double radius = Geometry::taskRadius(m.theme, f);
        const GanttItem first = m.firstOccurrence(it);
        if (critical) {
            // Outside the bar rather than on its border, so a selection outline can't hide it.
            const double h = CriticalPathAnalysis::kHaloWidth;
            p.setPen(Qt::NoPen);
            p.setBrush(CriticalPathAnalysis::highlightColor());
            p.drawRoundedRect(f.adjusted(-h, -h, h, h), radius + h, radius + h);
        }
        paintBar(first, f);
        const Geometry::BadgeLayout badges = Geometry::badgeLayout(m.assignedResources(it), f.size());
        // Marker chips claim the leading end, as the badges claim the trailing end. Inside, a
        // label shrinks to 40% and then ends in "…".
        if (placed && placed->spot == LabelPlacement::Spot::Inside) {
            const QRectF room = label.adjusted(chips.stripWidth, 0, -badges.stripWidth, 0);
            const Qt::Alignment align = qtAlign(style.hAlign) | Qt::AlignVCenter;
            const BarLabelInk ink = first.barLabelInk(m.theme);
            TextRender::LabelStyle inked = style;
            inked.color = ink.start();
            if (ink.isSplit())
                TextRender::drawFittedSplit(p, room, placed->text, inked, ink.remaining,
                                            f.left() + f.width() * ink.doneShare, align);
            else
                TextRender::drawFitted(p, room, placed->text, inked, align);
        } else {
            paintOutsideLabel();
        }
        paintBadges(p, badges, f);
        break;
    }
    case ItemKind::Milestone: {
        const QPolygonF tri(Themes::milestone(m.theme.milestoneShape, f));
        if (critical) {
            // A stroke centred on the outline beneath the fill leaves the same halo outside.
            QPen halo(CriticalPathAnalysis::highlightColor(), CriticalPathAnalysis::kHaloWidth * 2);
            halo.setJoinStyle(Qt::RoundJoin);
            p.setPen(halo);
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(tri);
        }
        paintMilestone(it, f);
        paintOutsideLabel();
        break;
    }
    case ItemKind::Summary: {
        const QPolygonF bracket = Geometry::summaryOutline(m.theme, f);
        const double bar = Geometry::summaryDepth(m.theme, f);
        if (critical) { // collapsed over critical work
            QPen halo(CriticalPathAnalysis::highlightColor(), CriticalPathAnalysis::kHaloWidth * 2);
            halo.setJoinStyle(Qt::RoundJoin);
            p.setPen(halo);
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(bracket);
        }
        p.setPen(outlinePen(it.color, 120));
        p.setBrush(it.color);
        p.drawPolygon(bracket);
        if (it.percentComplete > 0) {
            QPainterPath clip;
            clip.addPolygon(bracket);
            p.save();
            p.setClipPath(clip);
            p.fillRect(QRectF(f.left(), f.top(), f.width() * it.percentComplete, bar), it.color.lighter(150));
            p.restore();
        }
        paintOutsideLabel();
        break;
    }
    case ItemKind::Text:
        TextRender::drawBlock(p, f.adjusted(2, 1, -2, -1), it.name, style);
        break;
    case ItemKind::Separator:
        p.setPen(Qt::NoPen);
        p.setBrush(it.color);
        p.drawRoundedRect(f, f.height() / 2, f.height() / 2);
        TextRender::drawLine(p, label, it.name, style, qtAlign(style.hAlign) | Qt::AlignBottom);
        break;
    case ItemKind::TimeBar: // its line is drawn beneath everything else (paintTimeBarLine)
        if (label.left() < f.left())
            TextRender::drawLine(p, label.adjusted(-24, 0, 0, 0), it.name, style, Qt::AlignRight | Qt::AlignTop);
        else
            TextRender::drawLine(p, label.adjusted(0, 0, 24, 0), it.name, style, Qt::AlignLeft | Qt::AlignTop);
        break;
    case ItemKind::Callout: {
        p.setPen(outlinePen(it.color, 150, 1.2));
        p.setBrush(it.color);
        p.drawPath(Geometry::calloutPath(it, cm));
        TextRender::drawBlock(p, label, it.name, style);
        break;
    }
    case ItemKind::TextBox:
        p.setPen(QPen(Themes::boxBorder(it.color), 1.2));
        p.setBrush(it.color);
        p.drawRect(f);
        TextRender::drawBlock(p, label, it.name, style);
        break;
    case ItemKind::Box: {
        // Square corners, the fill if it has one (faded by the opacity, both colours of a gradient alike)
        // and then the outline at full strength, centred on the edge. No label.
        auto faded = [&](QColor c) {
            c.setAlphaF(float(c.alphaF() * it.opacity));
            return c;
        };
        if (it.isFilled) {
            p.setPen(Qt::NoPen);
            p.setBrush(boxFill(it, f, faded(it.color), it.gradient ? faded(it.gradient->color) : QColor()));
            p.drawRect(f);
        }
        if (it.lineWeight > 0) {
            QPen pen(Themes::boxBorder(it.color), it.lineWeight, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawRect(f);
        }
        break;
    }
    case ItemKind::Arrow: {
        // A shaft with an open chevron head, stroked at the arrow's line weight, as the Mac
        // draws it, with the label above the shaft.
        const double y = f.bottom() - Geometry::kArrowShaftInset;
        const double headLength = std::min(14.0, f.width() * 0.5);
        constexpr double headSpread = 8;
        QPen pen(it.color, it.lineWeight, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(f.left(), y), QPointF(f.right(), y));
        p.drawPolyline(QPolygonF({QPointF(f.right() - headLength, y - headSpread / 2), QPointF(f.right(), y),
                                  QPointF(f.right() - headLength, y + headSpread / 2)}));
        TextRender::drawLine(p, label, it.name, style, Qt::AlignHCenter | Qt::AlignVCenter);
        break;
    }
    }
    MarkerRender::paintChips(p, chips, f);
    p.restore();
}

namespace {

void paintTimeBarLine(QPainter &p, const GanttItem &it, const ChartMetrics &cm)
{
    const QRectF f = Geometry::frame(it, cm);
    QPen pen(it.color, 2);
    pen.setCapStyle(Qt::FlatCap);
    p.setPen(pen);
    p.drawLine(QPointF(f.center().x(), f.top()), QPointF(f.center().x(), f.bottom()));
}

} // namespace

void paint(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const RenderOptions &opt)
{
    if (opt.background) {
        paintBackground(p, m, cm, opt.clip, opt.today, !opt.onlyItems);
        if (cm.titleBlockHeight > 0) {
            // Its text is anchored to the picture, so the canvas shows the title where a
            // copied or printed chart will have it.
            const QRectF anchor = opt.anchor.isNull() ? ChartPicture::contentRect(m, cm) : opt.anchor;
            TitleBlock::paint(p, m, cm.width(), anchor, opt.clip, opt.today);
        }
        if (cm.timelineHeight > 0) {
            // The band is laid out from the top of the page; the title block sits above it.
            p.save();
            p.translate(0, cm.timelineTop());
            Timeline::paint(p, m, cm.origin, cm.dayWidth, opt.selected, cm.leadingWidth);
            p.restore();
        }
        ResourceGraph::paint(p, m, cm);
        MarkerRender::paintLegend(p, m, cm);
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const bool culling = !opt.clip.isNull();
    const QRectF clip = opt.clip.adjusted(-40, -40, 40, 40);
    // Part of the page, so the canvas, clipboard, and print all outline it alike.
    const CriticalPathAnalysis critical =
        m.showsCriticalPath ? CriticalPathAnalysis::compute(m).asSeen(cm.folding) : CriticalPathAnalysis();
    // Boxes, or everything but them, in item order.
    auto paintItems = [&](bool boxes) {
        for (const GanttItem &it : m.items) {
            if ((it.kind == ItemKind::Box) != boxes || cm.folding.isHidden(it.id))
                continue;
            if (opt.onlyItems && !opt.onlyItems->contains(it.id))
                continue;
            if (culling && it.kind != ItemKind::TimeBar) {
                // Labels can extend past the frame; pad generously.
                QRectF b = Geometry::bounds(it, cm);
                if (const auto end = Geometry::seriesEndX(m, it, cm))
                    b.setRight(std::max(b.right(), *end));
                b.adjust(-260, -cm.rowHeight, 260, cm.rowHeight);
                if (!b.intersects(clip))
                    continue;
            }
            paintItem(p, m, it, cm, critical.isCritical(it.id));
        }
    };
    // Boxes under the links, so a link through a framed region still shows.
    paintItems(true);
    // Then time bars, so a deadline runs behind the bars and notes it passes, as today's line
    // does, rather than through their words.
    for (const GanttItem &it : m.items)
        if (it.kind == ItemKind::TimeBar && (!opt.onlyItems || opt.onlyItems->contains(it.id)))
            paintTimeBarLine(p, it, cm);
    if (opt.dependencies) {
        for (const Dependency &d : m.dependencies) {
            if (opt.onlyItems && (!opt.onlyItems->contains(d.from) || !opt.onlyItems->contains(d.to)))
                continue;
            if (!cm.folding.showsLink(d))
                continue;
            paintDependency(p, m, d, cm, linkLook(m.theme, critical.criticalDependencies.contains(d.id)));
        }
    }
    if (m.showsBaseline)
        paintBaselines(p, m, cm, opt.onlyItems);
    if (opt.outlines)
        paintOutlines(p, m, cm, *opt.outlines);
    paintItems(false);
    // Over the items, since a missed deadline usually falls within its own item's bar. From the
    // chart being painted, so a drag's preview shows one missed as its item passes it.
    DeadlineMark::paint(p, DeadlineMark::marks(m, cm, opt.onlyItems), m.theme);
    p.restore();
    // Bands of the page at its left edge, drawn last, over anything that reaches that far.
    if (opt.leadingBands && opt.background && !opt.onlyItems) {
        if (const auto column = LabelColumn::layout(m, cm))
            LabelColumn::paint(p, m, cm, *column, cm.swimlaneWidth);
        if (const auto lanes = SwimlaneLayout::layout(m, cm))
            SwimlaneLayout::paintHeadings(p, *lanes);
    }
}

} // namespace ChartRenderer
