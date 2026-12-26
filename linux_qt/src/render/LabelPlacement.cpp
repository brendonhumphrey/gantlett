#include "LabelPlacement.h"

#include "DeadlineMark.h"
#include "Geometry.h"
#include "MarkerRender.h"

#include <QFontMetricsF>
#include <QLocale>
#include <algorithm>
#include <cmath>

namespace LabelPlacement {

namespace {
// What a label keeps off the page's left edge, and how far down a time bar's label may go.
constexpr double kPageInset = 2;
constexpr double kTimeBarLabelRows = 8;
} // namespace

QString labelText(const ChartModel &m, const GanttItem &it)
{
    // With the label column showing, the details are its columns.
    if (!Kinds::isSchedule(it.kind) || m.page.showsLabelColumn)
        return it.name;
    QStringList parts{it.name};
    const PageSettings &page = m.page;
    if (page.labelShowsDates) {
        // Day and abbreviated month, as the timeline band names dates.
        const QLocale loc;
        const QString format = QStringLiteral("d MMM");
        const QString start = loc.toString(it.start, format);
        // A bar's dates name the last day worked, not the midnight after it.
        const QDate end = m.seriesFinish(it);
        const QString finish = loc.toString(it.kind == ItemKind::Milestone ? end : std::max(it.start, end.addDays(-1)), format);
        parts << (start == finish ? start : QStringLiteral("%1 – %2").arg(start, finish));
    }
    if (page.labelShowsDuration && it.kind != ItemKind::Milestone)
        parts << QStringLiteral("%1d").arg(it.duration);
    if (page.labelShowsProgress && it.kind != ItemKind::Milestone)
        parts << QStringLiteral("%1%").arg(std::lround(std::clamp(it.percentComplete, 0.0, 1.0) * 100));
    return parts.join(QStringLiteral(" · "));
}

QColor besideColor(const ChartTheme &theme) { return theme.secondaryText.value_or(QColor(0x22, 0x22, 0x22)); }

double textWidth(const QString &text, const TextRender::LabelStyle &style)
{
    return std::ceil(QFontMetricsF(style.font).horizontalAdvance(text));
}

double lineHeight(const TextRender::LabelStyle &style)
{
    const QFontMetricsF fm(style.font);
    return std::ceil(fm.ascent() + fm.descent() + std::max(0.0, fm.leading()));
}

std::optional<Placement> place(const ChartModel &m, const GanttItem &it, const QRectF &frame, double topLimit, double leftLimit,
                               std::optional<double> deadlineX, std::optional<double> seriesEndX)
{
    if (!Kinds::isSchedule(it.kind))
        return std::nullopt;
    Placement pl;
    pl.text = labelText(m, it);
    pl.style = TextRender::labelStyle(it, m.theme, nullptr);
    const LabelPosition chosen = it.labelPosition.value_or(LabelPosition::Automatic);
    // With the label column showing, it carries the labels of every item left on Automatic,
    // and their bars go quiet.
    const LabelPosition position = chosen != LabelPosition::Automatic ? chosen
        : m.page.showsLabelColumn                                     ? LabelPosition::Hidden
                                                                      : m.page.labelPosition;
    const MarkerRender::ChipLayout chips =
        MarkerRender::chipLayout(m.showsMarkers ? m.appliedMarkers(it) : QVector<AppliedMarker>(), it.kind, frame.size());
    const double width = textWidth(pl.text, pl.style);
    const double height = lineHeight(pl.style);

    if (it.kind == ItemKind::Task) {
        const Geometry::BadgeLayout badges = Geometry::badgeLayout(m.assignedResources(it), frame.size());
        const double room = frame.width() - 16 - badges.stripWidth - chips.stripWidth;
        switch (position) {
        case LabelPosition::Automatic: pl.spot = width <= room ? Spot::Inside : seriesEndX ? Spot::Before : Spot::Beside; break;
        case LabelPosition::Inside: pl.spot = Spot::Inside; break;
        case LabelPosition::Beside: pl.spot = Spot::Beside; break;
        case LabelPosition::Before: pl.spot = Spot::Before; break;
        case LabelPosition::Hidden: pl.spot = Spot::Hidden; break;
        }
        if ((pl.spot == Spot::Beside || pl.spot == Spot::Before) && !it.text.textColor)
            pl.style.color = besideColor(m.theme);
    } else {
        switch (position) {
        case LabelPosition::Automatic:
        case LabelPosition::Inside: pl.spot = Spot::Above; break;
        case LabelPosition::Beside: pl.spot = Spot::Beside; break;
        case LabelPosition::Before: pl.spot = Spot::Before; break;
        case LabelPosition::Hidden: pl.spot = Spot::Hidden; break;
        }
    }

    if (pl.spot == Spot::Before && frame.left() - kGap - width < leftLimit)
        pl.spot = Spot::Beside;

    // A milestone's or summary's chips sit just after its shape, so a label beside it moves
    // along past them; a task's are inside its bar.
    const double trailing = it.kind == ItemKind::Task ? 0 : chips.stripWidth;
    switch (pl.spot) {
    case Spot::Beside: {
        double x = std::max(frame.right(), seriesEndX.value_or(frame.right())) + kGap + trailing;
        const double reach = DeadlineMark::kTriangleWidth / 2 + DeadlineMark::kHalo;
        if (deadlineX && *deadlineX + reach > x && *deadlineX - reach < x + width)
            x = *deadlineX + reach + kGap / 2;
        pl.rect = QRectF(x, frame.center().y() - height / 2, width, height);
        break;
    }
    case Spot::Before:
        pl.rect = QRectF(frame.left() - kGap - width, frame.center().y() - height / 2, width, height);
        break;
    case Spot::Above: {
        // Where the Mac's have always sat, widened for a long one.
        const double w = std::max(kAboveWidth, width);
        const double top = std::max(frame.top() - 12 - 7, topLimit);
        // In the top row the header leaves less than a line's room: the label is centred in what
        // there is, rather than running down into its own shape.
        const double h = top > topLimit ? 14 : std::clamp(frame.top() - 1 - top, 8.0, 14.0);
        pl.rect = frame.center().x() - width / 2 < leftLimit ? QRectF(leftLimit, top, width, h)
                                                             : QRectF(frame.center().x() - w / 2, top, w, h);
        break;
    }
    case Spot::Inside:
    case Spot::Hidden: break;
    }
    return pl;
}

std::optional<Placement> place(const ChartModel &m, const GanttItem &it, const ChartMetrics &cm)
{
    return place(m, it, Geometry::frame(it, cm), cm.gridTop(), cm.leadingWidth + kPageInset, DeadlineMark::xFor(it, cm),
                 Geometry::seriesEndX(m, it, cm));
}

QHash<QUuid, QRectF> timeBarLabels(const ChartModel &m, const ChartMetrics &cm)
{
    QHash<QUuid, QRectF> out;
    QVector<const GanttItem *> bars;
    for (const GanttItem &it : m.items)
        if (it.kind == ItemKind::TimeBar)
            bars << &it;
    if (std::all_of(bars.cbegin(), bars.cend(), [](const GanttItem *b) { return b->name.isEmpty(); }))
        return out;
    std::stable_sort(bars.begin(), bars.end(), [](const GanttItem *a, const GanttItem *b) { return a->start < b->start; });

    // Only the rows near the top are looked at: a label far down its line isn't read as its name.
    const double top = cm.gridTop() + 2, bottom = top + kTimeBarLabelRows * cm.rowHeight;
    QVector<QRectF> taken, lines;
    for (const GanttItem &it : m.items) {
        if (it.kind == ItemKind::TimeBar) {
            lines << Geometry::frame(it, cm);
            continue;
        }
        // A box is meant to have things drawn across it.
        if (it.kind == ItemKind::Box || cm.folding.isHidden(it.id))
            continue;
        const QRectF b = Geometry::bounds(it, cm);
        if (b.top() > bottom + cm.rowHeight || b.bottom() < top)
            continue;
        taken << b;
        for (const Geometry::Occurrence &one : Geometry::laterOccurrences(m, it, cm))
            taken << one.rect;
        if (const auto placed = place(m, it, cm); placed && !placed->rect.isNull() && !placed->text.isEmpty()) {
            // Just the words, not the wider span a short label above its shape is centred in.
            QRectF words = placed->rect;
            const double w = std::min(words.width(), textWidth(placed->text, placed->style));
            words = QRectF(words.center().x() - w / 2, words.top(), w, words.height());
            taken << words;
        }
    }
    auto clear = [](const QRectF &r, const QVector<QRectF> &others) {
        return std::none_of(others.cbegin(), others.cend(), [&](const QRectF &o) { return o.adjusted(-2, 0, 2, 0).intersects(r); });
    };
    for (const GanttItem *bar : std::as_const(bars)) {
        if (bar->name.isEmpty())
            continue;
        const auto style = TextRender::labelStyle(*bar, m.theme, nullptr);
        const QSizeF size(textWidth(bar->name, style) + 4, lineHeight(style));
        const QRectF line = Geometry::frame(*bar, cm);
        const QRectF first(QPointF(line.right() + 3, top), size);
        // Clear of everything if it can be; failing that, across another bar's line; failing
        // that, wherever it covers least.
        QRectF least = first;
        double covered = std::numeric_limits<double>::infinity();
        auto find = [&](bool acrossLines) -> std::optional<QRectF> {
            for (double y = top; y + size.height() <= bottom; y += size.height() + 2) {
                const QRectF after(QPointF(line.right() + 3, y), size), before(QPointF(line.left() - 3 - size.width(), y), size);
                for (const QRectF &r : {after, before}) {
                    if (r.left() < cm.leadingWidth || r.right() > cm.width())
                        continue;
                    if (clear(r, taken) && (acrossLines || clear(r, lines)))
                        return r;
                    double over = 0;
                    for (const QRectF &o : std::as_const(taken)) {
                        const QRectF both = o.intersected(r);
                        over += both.width() * both.height();
                    }
                    if (over < covered) {
                        covered = over;
                        least = r;
                    }
                }
            }
            return std::nullopt;
        };
        auto spot = find(false);
        if (!spot)
            spot = find(true);
        out.insert(bar->id, spot.value_or(least));
        taken << out.value(bar->id);
    }
    return out;
}

} // namespace LabelPlacement
