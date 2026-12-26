#include "SwimlaneLayout.h"

#include "LabelColumn.h"
#include "TextRender.h"

#include <QPainter>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace SwimlaneLayout {

double Layout::lineHeight() const { return std::round(fontSize * 1.25); }

QPointF Layout::lineCentre(int index, const Block &block) const
{
    const QPointF middle = block.rect.center();
    return {middle.x(), middle.y() + (index - (block.lines.size() - 1) / 2.0) * lineHeight()};
}

QFont Layout::font(const QPaintDevice *device) const
{
    QFont f(fontFamily.value_or(TextRender::defaultFamily()));
    TextRender::setPixelSizeF(f, fontSize, device);
    f.setWeight(QFont::DemiBold);
    return f;
}

const Block *Layout::find(const QUuid &id) const
{
    for (const Block &b : blocks)
        if (b.id == id)
            return &b;
    return nullptr;
}

const Block *Layout::headingAt(const QPointF &page) const
{
    for (const Block &b : blocks)
        if (page.x() >= 0 && page.x() < b.rect.right() && page.y() >= b.rect.top() && page.y() < b.rect.bottom())
            return &b;
    return nullptr;
}

const Block *Layout::edgeAt(const QPointF &page) const
{
    for (const Block &b : blocks)
        if (page.x() >= 0 && page.x() < b.rect.right() && std::abs(page.y() - b.rect.bottom()) <= 4)
            return &b;
    return nullptr;
}

std::optional<Layout> layout(const ChartModel &m, const ChartMetrics &cm)
{
    Layout l;
    l.fontSize = std::round(12 * m.theme.textScale);
    l.fontFamily = m.theme.fontFamily;
    QVector<const Swimlane *> shown;
    double widest = 0;
    for (const Swimlane &lane : m.swimlanes)
        if (cm.yForRow(lane.end()) - cm.yForRow(lane.row) > 0.5) {
            shown.push_back(&lane);
            widest = std::max(widest, LabelColumn::textWidth(lane.name, l.fontSize, true, l.fontFamily));
        }
    if (shown.isEmpty())
        return std::nullopt;
    l.width = std::clamp(widest + kPadding * 2, kMinWidth, kMaxWidth);
    for (const Swimlane *lane : std::as_const(shown)) {
        const double top = cm.yForRow(lane->row);
        Block b;
        b.id = lane->id;
        b.name = lane->name;
        b.rect = QRectF(0, top, l.width, cm.yForRow(lane->end()) - top);
        b.lines = wrap(lane->name, l.fontSize, l.width - kPadding * 2, std::max(1, int((b.rect.height() - 6) / l.lineHeight())),
                       l.fontFamily);
        b.color = m.swimlaneColor(*lane);
        b.label = Themes::contrastingLabel(b.color);
        l.blocks.push_back(b);
    }
    return l;
}

QStringList wrap(const QString &name, double size, double width, int count, const std::optional<QString> &family)
{
    auto fits = [&](const QString &s) { return LabelColumn::textWidth(s, size, true, family) <= width; };
    static const QRegularExpression space(QStringLiteral("\\s+"));
    QStringList lines;
    QString line;
    for (const QString &word : name.split(space, Qt::SkipEmptyParts)) {
        const QString longer = line.isEmpty() ? word : line + QLatin1Char(' ') + word;
        if (fits(longer)) {
            line = longer;
            continue;
        }
        if (!line.isEmpty())
            lines << line;
        line = word;
        while (line.size() > 1 && !fits(line)) {
            QString head = line;
            while (head.size() > 1 && !fits(head))
                head.chop(1);
            // Never through the middle of a surrogate pair.
            if (head.size() > 1 && head.back().isHighSurrogate())
                head.chop(1);
            lines << head;
            line.remove(0, head.size());
        }
    }
    if (!line.isEmpty())
        lines << line;
    if (lines.size() <= count)
        return lines;
    QString last = lines[count - 1];
    while (last.size() > 1 && !fits(last + QStringLiteral("…")))
        last.chop(1);
    lines = lines.first(count - 1);
    lines << last.trimmed() + QStringLiteral("…");
    return lines;
}

void paintTint(QPainter &p, const Layout &layout, double left, double right)
{
    for (const Block &b : layout.blocks) {
        QColor tint = b.color;
        tint.setAlphaF(float(kTint));
        p.fillRect(QRectF(left, b.rect.top(), right - left, b.rect.height()), tint);
    }
}

void paintEdges(QPainter &p, const Layout &layout, double left, double right)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    for (const Block &b : layout.blocks) {
        QColor edge = b.color;
        edge.setAlphaF(float(kEdge));
        QPen pen(edge, 1);
        pen.setCapStyle(Qt::FlatCap);
        p.setPen(pen);
        for (const double at : {b.rect.top(), b.rect.bottom()}) {
            const double y = std::round(at) + 0.5; // as the grid's lines are
            p.drawLine(QPointF(left, y), QPointF(right, y));
        }
    }
    p.restore();
}

void paintHeadings(QPainter &p, const Layout &layout)
{
    constexpr double kWide = 10000;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(layout.font(p.device()));
    for (const Block &b : layout.blocks) {
        p.fillRect(b.rect.adjusted(0, 0.5, 0, -0.5), b.color);
        p.setPen(b.label);
        for (int i = 0; i < b.lines.size(); ++i) {
            const QPointF c = layout.lineCentre(i, b);
            p.drawText(QRectF(c.x() - kWide / 2, c.y() - layout.lineHeight(), kWide, layout.lineHeight() * 2),
                       Qt::AlignCenter | Qt::TextSingleLine, b.lines[i]);
        }
    }
    p.restore();
}

std::optional<ChartCommand> drag(const ChartModel &m, const ChartMetrics &cm, const QUuid &id, Grab grab, double distance)
{
    int index = -1;
    for (int i = 0; i < m.swimlanes.size(); ++i)
        if (m.swimlanes[i].id == id)
            index = i;
    if (index < 0)
        return std::nullopt;
    const Swimlane &lane = m.swimlanes[index];
    if (grab == Grab::Heading) {
        const double top = cm.yForRow(lane.row) + distance, bottom = cm.yForRow(lane.end()) + distance;
        int passed = 0;
        for (int i = 0; i < m.swimlanes.size(); ++i) {
            const double middle = (cm.yForRow(m.swimlanes[i].row) + cm.yForRow(m.swimlanes[i].end())) / 2;
            if (i > index && middle < bottom)
                ++passed;
            else if (i < index && middle > top)
                --passed;
        }
        return passed == 0 ? std::nullopt : std::optional(ChartCommand::moveSwimlane(id, index + passed));
    }
    // In rows as seen, so the edge passes over folded ones.
    const double steps = std::round(distance / cm.rowHeight);
    if (steps == 0)
        return std::nullopt;
    const int end = int(std::lround(cm.folding.rowOfLane(std::max(0.0, cm.folding.laneOfRow(lane.end()) + steps))));
    return ChartCommand::resizeSwimlane(id, end - lane.row);
}

} // namespace SwimlaneLayout
