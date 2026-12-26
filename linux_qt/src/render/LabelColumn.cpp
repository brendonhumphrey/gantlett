#include "LabelColumn.h"

#include "SwimlaneLayout.h"
#include "TextRender.h"

#include <QFontMetricsF>
#include <QLocale>
#include <QPainter>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace LabelColumn {

namespace {

const QColor kHeaderFill(0xF7, 0xF8, 0xFA); // ChartRenderer's header, under a theme that doesn't set one
const QColor kRowLine(0xF0, 0xF1, 0xF3);    // ChartRenderer's row lines, likewise

QFont makeFont(const std::optional<QString> &family, double size, bool semibold, const QPaintDevice *device)
{
    QFont f(family.value_or(TextRender::defaultFamily()));
    TextRender::setPixelSizeF(f, size, device);
    f.setWeight(semibold ? QFont::DemiBold : QFont::Normal);
    return f;
}

// How deeply `it` is nested under summaries.
int depthOf(const GanttItem &it, const ChartModel &m)
{
    int depth = 0;
    QUuid parent = it.parent;
    QSet<QUuid> seen;
    while (!parent.isNull() && !seen.contains(parent)) {
        seen.insert(parent);
        const GanttItem *next = m.find(parent);
        if (!next)
            break;
        ++depth;
        parent = next->parent;
    }
    return depth;
}

// The last day an item is worked, a series' its last: a milestone's own day, else the day before
// the finish.
QDate lastDay(const ChartModel &m, const GanttItem &it)
{
    return m.seriesFinish(it).addDays(it.kind == ItemKind::Milestone || it.duration <= 0 ? 0 : -1);
}

} // namespace

// The same row lines the page's grid draws, under the chart's theme.
QColor rowLineColor(const ChartTheme &theme)
{
    if (!theme.gridColor)
        return theme.gridStrength == 1 ? kRowLine
                                       : QColor(kRowLine.red(), kRowLine.green(), kRowLine.blue(),
                                                std::clamp(int(255 * theme.gridStrength), 0, 255));
    QColor c = *theme.gridColor;
    c.setAlphaF(float(std::clamp(0.12 * theme.gridStrength, 0.0, 1.0)));
    return c;
}

double textWidth(const QString &text, double size, bool semibold, const std::optional<QString> &family)
{
    return std::ceil(QFontMetricsF(makeFont(family, size, semibold, nullptr)).horizontalAdvance(text));
}

double Layout::width() const
{
    double w = 0;
    for (const Column &c : columns)
        w += c.width;
    return w;
}

QList<double> Layout::columnOffsets() const
{
    QList<double> offsets;
    double x = 0;
    for (const Column &c : columns) {
        offsets << x;
        x += c.width;
    }
    return offsets;
}

QString Layout::fittedName(const Row &row) const
{
    const double room = columns.first().width - kPadding * 2 - row.depth * kIndent;
    if (textWidth(row.name, nameSize, row.isSummary, fontFamily) <= room)
        return row.name;
    QString characters = row.name;
    while (!characters.isEmpty()) {
        characters.chop(1);
        const QString candidate = characters.trimmed() + QStringLiteral("…");
        if (textWidth(candidate, nameSize, row.isSummary, fontFamily) <= room)
            return candidate;
    }
    return {};
}

const Row *Layout::rowAt(int row) const
{
    for (const Row &r : rows)
        if (r.row == row)
            return &r;
    return nullptr;
}

QFont Layout::nameFont(bool semibold, const QPaintDevice *device) const { return makeFont(fontFamily, nameSize, semibold, device); }
QFont Layout::detailFont(bool semibold, const QPaintDevice *device) const { return makeFont(fontFamily, detailSize, semibold, device); }

std::optional<Layout> layout(const ChartModel &m, const ChartMetrics &cm)
{
    if (!m.page.showsLabelColumn)
        return std::nullopt;
    Layout l;
    l.nameSize = std::round(12 * m.theme.textScale);
    l.detailSize = std::round(11 * m.theme.textScale);
    l.fontFamily = m.theme.fontFamily;

    const PageSettings &page = m.page;
    QStringList detailTitles;
    if (page.labelShowsDates)
        detailTitles << QStringLiteral("Start") << QStringLiteral("Finish");
    if (page.labelShowsDuration)
        detailTitles << QStringLiteral("Duration");
    if (page.labelShowsProgress)
        detailTitles << QStringLiteral("% Complete");

    QList<const GanttItem *> scheduled;
    for (const GanttItem &it : m.items)
        if (Kinds::isSchedule(it.kind) && !cm.folding.isHidden(it.id))
            scheduled << &it;
    // Day and abbreviated month, as the labels' own dates are written.
    const QLocale loc;
    const QString format = QStringLiteral("d MMM");
    for (int row = 0; row < cm.rowCount; ++row) {
        QList<const GanttItem *> here;
        for (const GanttItem *it : scheduled)
            if (it->row == row)
                here << it;
        if (here.isEmpty())
            continue;
        std::stable_sort(here.begin(), here.end(), [](const GanttItem *a, const GanttItem *b) { return a->start < b->start; });
        const GanttItem &first = *here.first();
        QDate start = first.start, last = lastDay(m, first);
        QStringList names;
        Row r;
        for (const GanttItem *it : here) {
            start = std::min(start, it->start);
            last = std::max(last, lastDay(m, *it));
            names << it->name;
            r.itemIDs << it->id;
        }
        const bool single = here.size() == 1 && first.kind != ItemKind::Milestone;
        for (const QString &title : detailTitles) {
            if (title == QLatin1String("Start"))
                r.details << loc.toString(start, format);
            else if (title == QLatin1String("Finish"))
                r.details << loc.toString(last, format);
            else if (title == QLatin1String("Duration"))
                r.details << (single ? QStringLiteral("%1d").arg(first.duration) : QString());
            else
                r.details << (single ? QStringLiteral("%1%").arg(std::lround(std::clamp(first.percentComplete, 0.0, 1.0) * 100))
                                     : QString());
        }
        r.row = row;
        r.name = names.join(QStringLiteral(", "));
        r.depth = depthOf(first, m);
        r.isSummary = first.kind == ItemKind::Summary;
        l.rows << r;
    }

    double nameWidth = 0;
    for (const Row &r : l.rows)
        nameWidth = std::max(nameWidth, textWidth(r.name, l.nameSize, r.isSummary, l.fontFamily) + r.depth * kIndent);
    // A width set by hand wins, the names ending in "…" to fit it.
    const double automatic = std::min(kMaxNameWidth, std::max(kMinNameWidth, nameWidth + kPadding * 2));
    l.columns << Column{QStringLiteral("Name"), m.page.labelColumnWidth.value_or(automatic), true};
    for (int i = 0; i < detailTitles.size(); ++i) {
        double widest = 0;
        for (const Row &r : l.rows)
            widest = std::max(widest, textWidth(r.details[i], l.detailSize, false, l.fontFamily));
        const double heading = textWidth(detailTitles[i], l.detailSize, true, l.fontFamily);
        l.columns << Column{detailTitles[i], std::ceil(std::max(widest, heading) + kPadding * 2), false};
    }
    return l;
}

void paint(QPainter &p, const ChartModel &m, const ChartMetrics &cm, const Layout &l, double left)
{
    const ChartTheme &theme = m.theme;
    const double top = cm.headerTop(), bottom = cm.chartBottom();
    const double width = l.width();
    const QColor ink = Themes::pageInk(theme);
    const QColor subtle = Themes::pageSecondary(theme);
    const QList<double> offsets = l.columnOffsets();
    constexpr double kWide = 100000;

    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    // On the page's colour, so the chart doesn't show through; headings on the header's.
    p.fillRect(QRectF(left, top, width, bottom - top), theme.pageBackground.value_or(Qt::white));
    p.fillRect(QRectF(left, top, width, ChartMetrics::kHeaderHeight), theme.headerBackground.value_or(kHeaderFill));
    // The swimlanes' bands run on through the column, which would otherwise cover them.
    const std::optional<SwimlaneLayout::Layout> lanes = SwimlaneLayout::layout(m, cm);
    if (lanes)
        SwimlaneLayout::paintTint(p, *lanes, left, left + width);

    p.setFont(l.detailFont(true, p.device()));
    p.setPen(subtle);
    const double headerMid = top + ChartMetrics::kHeaderHeight / 2;
    for (int i = 0; i < l.columns.size(); ++i) {
        const Column &c = l.columns[i];
        const double line = ChartMetrics::kHeaderHeight;
        if (c.leading)
            p.drawText(QRectF(left + offsets[i] + kPadding, headerMid - line / 2, kWide, line),
                       Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, c.title);
        else
            p.drawText(QRectF(left + offsets[i] + c.width - kPadding - kWide, headerMid - line / 2, kWide, line),
                       Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine, c.title);
    }

    // The grid's row lines, running on through the column.
    p.setPen(QPen(rowLineColor(theme), 1));
    for (int r = 0; r <= cm.rowCount; ++r) {
        if (cm.folding.isFolded(r))
            continue;
        const double y = std::round(cm.yForRow(r)) + 0.5;
        p.drawLine(QPointF(left, y), QPointF(left + width, y));
    }
    if (lanes)
        SwimlaneLayout::paintEdges(p, *lanes, left, left + width);

    const double rowH = cm.rowHeight;
    for (const Row &r : l.rows) {
        const double y = cm.yForRow(r.row);
        p.setFont(l.nameFont(r.isSummary, p.device()));
        p.setPen(ink);
        const double x = left + kPadding + r.depth * kIndent;
        p.drawText(QRectF(x, y, kWide, rowH), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, l.fittedName(r));
        p.setFont(l.detailFont(false, p.device()));
        p.setPen(subtle);
        for (int i = 0; i < r.details.size(); ++i) {
            if (r.details[i].isEmpty())
                continue;
            const Column &c = l.columns[i + 1];
            p.drawText(QRectF(left + offsets[i + 1] + c.width - kPadding - kWide, y, kWide, rowH),
                       Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine, r.details[i]);
        }
    }

    // A hairline against the chart.
    p.setPen(QPen(QColor(0, 0, 0, kEdgeAlpha), 1));
    p.drawLine(QPointF(left + width - 0.5, top), QPointF(left + width - 0.5, bottom));
    p.restore();
}

} // namespace LabelColumn
