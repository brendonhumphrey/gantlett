#include "DesignReview.h"

#include "Anchors.h"
#include "ChartMetrics.h"
#include "Geometry.h"
#include "LabelPlacement.h"
#include "MarkerRender.h"
#include "model/Operations.h"

#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace DesignReview {

QString key(Kind kind)
{
    switch (kind) {
    case Kind::LabelCollision: return QStringLiteral("labelCollision");
    case Kind::LabelTruncated: return QStringLiteral("labelTruncated");
    case Kind::OffPalette: return QStringLiteral("offPalette");
    case Kind::ManyCustomColours: return QStringLiteral("manyCustomColours");
    case Kind::Unanchored: return QStringLiteral("unanchored");
    case Kind::OverlappingBars: return QStringLiteral("overlappingBars");
    case Kind::EmptyRows: return QStringLiteral("emptyRows");
    case Kind::TooManyFonts: return QStringLiteral("tooManyFonts");
    }
    return {};
}

double colorDistance(const QColor &a, const QColor &b)
{
    const double r1 = a.redF() * 255, g1 = a.greenF() * 255, b1 = a.blueF() * 255;
    const double r2 = b.redF() * 255, g2 = b.greenF() * 255, b2 = b.blueF() * 255;
    const double rMean = (r1 + r2) / 2;
    const double dr = r1 - r2, dg = g1 - g2, db = b1 - b2;
    const double distance = std::sqrt((2 + rMean / 256) * dr * dr + 4 * dg * dg + (2 + (255 - rMean) / 256) * db * db);
    return distance / 764.8339663572415 * 100;
}

QString hexString(const QColor &c)
{
    auto byte = [](double v) { return int(std::lround(std::clamp(v, 0.0, 1.0) * 255)); };
    return QStringLiteral("#%1%2%3")
        .arg(byte(c.redF()), 2, 16, QLatin1Char('0'))
        .arg(byte(c.greenF()), 2, 16, QLatin1Char('0'))
        .arg(byte(c.blueF()), 2, 16, QLatin1Char('0'))
        .toUpper();
}

namespace {

using Rects = QHash<QUuid, QRectF>;

bool isSchedule(ItemKind k) { return Kinds::isSchedule(k); }
bool isAnnotation(ItemKind k)
{
    return k == ItemKind::Text || k == ItemKind::Callout || k == ItemKind::TextBox || k == ItemKind::Arrow;
}
QString quoted(const QString &s) { return QStringLiteral("“%1”").arg(s); }

bool overlaps(const QRectF &a, const QRectF &b)
{
    const QRectF o = a.intersected(b);
    return o.width() > kOverlapTolerance && o.height() > kOverlapTolerance;
}

// MARK: Labels

QVector<Finding> labelFindings(const ChartModel &chart, const Rects &rects, const ChartMetrics &cm)
{
    QHash<QUuid, LabelPlacement::Placement> placements;
    for (const GanttItem &it : chart.items)
        if (isSchedule(it.kind) && rects.contains(it.id))
            if (auto pl = LabelPlacement::place(chart, it, cm))
                placements.insert(it.id, *pl);
    QVector<Finding> findings;
    // Two labels running into each other are one problem, reported once.
    QSet<QPair<QUuid, QUuid>> reportedPairs;
    for (const GanttItem &it : chart.items) {
        if (!isSchedule(it.kind) || !placements.contains(it.id) || !rects.contains(it.id))
            continue;
        const LabelPlacement::Placement &pl = placements[it.id];
        const QRectF rect = rects[it.id];
        if (!pl.rect.isNull()) {
            // What the label runs into: another schedule item's shape or label, or an
            // annotation. Boxes, time bars, and separators are meant to have things drawn
            // across them.
            QVector<QUuid> hits;
            for (const GanttItem &other : chart.items) {
                if (other.id == it.id)
                    continue;
                bool hit = false;
                if ((isSchedule(other.kind) || isAnnotation(other.kind)) && rects.contains(other.id))
                    hit = overlaps(pl.rect, rects[other.id]);
                if (!hit) {
                    const auto o = placements.constFind(other.id);
                    if (o != placements.constEnd() && !o->rect.isNull())
                        hit = overlaps(pl.rect, o->rect);
                }
                const auto pair = it.id < other.id ? qMakePair(it.id, other.id) : qMakePair(other.id, it.id);
                if (hit && !reportedPairs.contains(pair)) {
                    reportedPairs.insert(pair);
                    hits.push_back(other.id);
                }
            }
            if (!hits.isEmpty()) {
                QStringList names;
                for (const QUuid &id : hits)
                    if (const GanttItem *o = chart.find(id))
                        names << quoted(o->name);
                Finding f{Kind::LabelCollision, {it.id}, QStringLiteral("%1\u2019s label runs into %2").arg(quoted(it.name), names.join(QStringLiteral(", "))),
                          QStringLiteral("updateItem labelPosition (beside, before, inside, or hidden), a shorter name, or move what it runs into")};
                f.itemIDs += hits;
                findings.push_back(f);
            }
        } else if (pl.spot == LabelPlacement::Spot::Inside && it.kind == ItemKind::Task) {
            const Geometry::BadgeLayout badges = Geometry::badgeLayout(chart.assignedResources(it), rect.size());
            const MarkerRender::ChipLayout chips = MarkerRender::chipLayout(
                chart.showsMarkers ? chart.appliedMarkers(it) : QVector<AppliedMarker>(), it.kind, rect.size());
            const double room = rect.width() - 16 - badges.stripWidth - chips.stripWidth;
            TextRender::LabelStyle smallest = pl.style;
            smallest.font.setPointSizeF(pl.style.font.pointSizeF() * 0.4);
            if (LabelPlacement::textWidth(pl.text, smallest) > room)
                findings.push_back({Kind::LabelTruncated, {it.id},
                                    QStringLiteral("%1 is cut short with “…” inside its bar").arg(quoted(it.name)),
                                    QStringLiteral("updateItem labelPosition automatic or beside, or a shorter name")});
        }
    }
    return findings;
}

// MARK: Colours

QVector<Finding> colourFindings(const ChartModel &chart)
{
    const QVector<QColor> &palette = chart.theme.palette;
    // One finding per distinct custom colour, naming every item using it.
    struct Group {
        QString hex;
        QColor color;
        QVector<QUuid> ids;
    };
    QVector<Group> groups;
    for (const GanttItem &it : chart.items) {
        if (!it.themeColor.isCustom())
            continue;
        const QString hex = hexString(it.color);
        auto g = std::find_if(groups.begin(), groups.end(), [&](const Group &g) { return g.hex == hex; });
        if (g != groups.end())
            g->ids.push_back(it.id);
        else
            groups.push_back({hex, it.color, {it.id}});
    }
    QVector<Finding> findings;
    for (const Group &g : groups) {
        if (palette.isEmpty())
            continue;
        int nearest = 0;
        for (int i = 1; i < palette.size(); ++i)
            if (colorDistance(g.color, palette[i]) < colorDistance(g.color, palette[nearest]))
                nearest = i;
        const double distance = colorDistance(g.color, palette[nearest]);
        const QString nearness = distance < kNearPalette ? QStringLiteral("almost exactly") : QStringLiteral("nearest to");
        findings.push_back({Kind::OffPalette, g.ids,
                            QStringLiteral("%1 isn't one of the theme's colours; it's %2 palette%3").arg(g.hex, nearness).arg(nearest + 1),
                            QStringLiteral("updateItem color palette%1, so it follows the theme").arg(nearest + 1)});
    }
    if (groups.size() >= kManyCustomColours) {
        QVector<QUuid> all;
        for (const Group &g : groups)
            all += g.ids;
        findings.push_back({Kind::ManyCustomColours, all,
                            QStringLiteral("%1 different custom colours are in use, so the chart no longer reads as one palette").arg(groups.size()),
                            QStringLiteral("updateItem color with palette slots, or setColorRule to colour by meaning")});
    }
    return findings;
}

// MARK: Annotations

QVector<Finding> unanchoredFindings(const ChartModel &chart, const Rects &rects)
{
    QVector<QRectF> scheduleRects;
    for (const GanttItem &it : chart.items)
        if (isSchedule(it.kind) && rects.contains(it.id))
            scheduleRects.push_back(rects[it.id]);
    if (scheduleRects.isEmpty())
        return {};
    QVector<Finding> findings;
    for (const GanttItem &it : chart.items) {
        if (!isAnnotation(it.kind))
            continue;
        if (!it.anchorItem.isNull() && chart.find(it.anchorItem))
            continue;
        if (!rects.contains(it.id))
            continue;
        const QRectF rect = rects[it.id];
        double nearest = std::numeric_limits<double>::infinity();
        for (const QRectF &r : scheduleRects)
            nearest = std::min(nearest, Anchors::edgeGap(rect, r));
        if (nearest <= kStrandedDistance)
            continue;
        findings.push_back(
            {Kind::Unanchored, {it.id},
             QStringLiteral("%1 isn't attached to anything and sits %2 points from the nearest task").arg(quoted(it.name)).arg(std::lround(nearest)),
             QStringLiteral("ask whether it's still wanted; move it beside the item it describes (updateItem row/startDate), or deleteItem if the person agrees")});
    }
    return findings;
}

// MARK: Layout

QVector<Finding> overlapFindings(const ChartModel &chart, const Rects &rects)
{
    QVector<const GanttItem *> schedule;
    for (const GanttItem &it : chart.items)
        if (isSchedule(it.kind))
            schedule.push_back(&it);
    QVector<Finding> findings;
    for (int i = 0; i < schedule.size(); ++i) {
        for (int j = i + 1; j < schedule.size(); ++j) {
            const GanttItem &a = *schedule[i], &b = *schedule[j];
            if (a.row != b.row || !rects.contains(a.id) || !rects.contains(b.id))
                continue;
            const QRectF overlap = rects[a.id].intersected(rects[b.id]);
            if (overlap.width() <= kOverlapTolerance)
                continue;
            findings.push_back({Kind::OverlappingBars, {a.id, b.id},
                                QStringLiteral("%1 and %2 overlap in the same row, so one hides the other").arg(quoted(a.name), quoted(b.name)),
                                QStringLiteral("updateItem row for one of them, or sortRowsByStart")});
        }
    }
    return findings;
}

QVector<Finding> gapFindings(const ChartModel &chart)
{
    // Occupancy as Remove Empty Rows reckons it.
    QSet<int> occupied;
    for (const GanttItem &it : chart.items) {
        if (it.kind == ItemKind::TimeBar)
            continue;
        const auto [lo, hi] = Ops::coveredRows(it);
        for (int r = std::max(0, lo); r <= hi; ++r)
            occupied.insert(r);
    }
    if (occupied.isEmpty())
        return {};
    const int first = *std::min_element(occupied.cbegin(), occupied.cend());
    const int last = *std::max_element(occupied.cbegin(), occupied.cend());
    QVector<Finding> findings;
    std::optional<int> runStart;
    for (int row = first; row <= last + 1; ++row) {
        if (row <= last && !occupied.contains(row)) {
            if (!runStart)
                runStart = row;
        } else if (runStart) {
            const int count = row - *runStart;
            if (count >= 2)
                findings.push_back({Kind::EmptyRows, {},
                                    QStringLiteral("%1 empty rows, %2–%3, leave a gap in the chart").arg(count).arg(*runStart).arg(row - 1),
                                    QStringLiteral("removeEmptyRows")});
            runStart.reset();
        }
    }
    return findings;
}

QVector<Finding> fontFindings(const ChartModel &chart)
{
    QStringList families;
    QVector<QUuid> users;
    for (const GanttItem &it : chart.items) {
        if (it.kind == ItemKind::Box) // the one kind that draws no label
            continue;
        const QString family = it.text.fontFamily ? *it.text.fontFamily : chart.theme.fontFamily.value_or(QStringLiteral("System"));
        if (!families.contains(family))
            families << family;
        if (it.text.fontFamily)
            users.push_back(it.id);
    }
    if (families.size() <= 2)
        return {};
    return {{Kind::TooManyFonts, users,
             QStringLiteral("%1 fonts are in use (%2), where the theme has one").arg(families.size()).arg(families.join(QStringLiteral(", "))),
             QStringLiteral("setTheme themeSettings font for the theme's font; items given a font of their own keep it until the person changes it")}};
}

int kindIndex(Kind k) { return int(k); }

} // namespace

Review review(const ChartModel &reviewed)
{
    // The whole chart, whatever a filter shows of it just now.
    ChartModel chart = reviewed;
    chart.filter.reset();
    const ChartMetrics cm = ChartMetrics::forModel(chart);
    Rects rects;
    QHash<QUuid, int> order;
    for (int i = 0; i < chart.items.size(); ++i) {
        // What's folded away under a collapsed summary can't collide with anything.
        if (!cm.folding.isHidden(chart.items[i].id))
            rects.insert(chart.items[i].id, Geometry::frame(chart.items[i], cm));
        order.insert(chart.items[i].id, i);
    }
    QVector<Finding> all;
    all += labelFindings(chart, rects, cm);
    all += colourFindings(chart);
    all += unanchoredFindings(chart, rects);
    all += overlapFindings(chart, rects);
    all += gapFindings(chart);
    all += fontFindings(chart);
    // Kind order first, then chart order, so the same chart always reads the same.
    auto firstOrder = [&](const Finding &f) {
        return f.itemIDs.isEmpty() ? std::numeric_limits<int>::max() : order.value(f.itemIDs.first(), std::numeric_limits<int>::max());
    };
    std::stable_sort(all.begin(), all.end(), [&](const Finding &a, const Finding &b) {
        if (a.kind != b.kind)
            return kindIndex(a.kind) < kindIndex(b.kind);
        return firstOrder(a) < firstOrder(b);
    });
    // Past the limit, the kinds take turns, so a chart with eighty collisions still shows its
    // one stray note and its off colours.
    constexpr int kKinds = int(std::size(kAllKinds));
    int available[kKinds] = {};
    for (const Finding &f : all)
        ++available[kindIndex(f.kind)];
    int kept[kKinds] = {};
    int total = 0;
    auto anyLeft = [&] {
        for (int i = 0; i < kKinds; ++i)
            if (kept[i] < available[i])
                return true;
        return false;
    };
    while (total < kLimit && anyLeft())
        for (int i = 0; i < kKinds && total < kLimit; ++i)
            if (kept[i] < available[i]) {
                ++kept[i];
                ++total;
            }
    Review r;
    int taken[kKinds] = {};
    for (const Finding &f : all) // already in kind order
        if (taken[kindIndex(f.kind)]++ < kept[kindIndex(f.kind)])
            r.findings.push_back(f);
    r.omitted = int(all.size() - r.findings.size());
    return r;
}

} // namespace DesignReview
