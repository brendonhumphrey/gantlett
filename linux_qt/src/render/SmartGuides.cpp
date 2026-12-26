#include "SmartGuides.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace SmartGuides {

namespace {

// Leading edge, centre, and trailing edge, across (x positions, for vertical lines) or down.
std::array<double, 3> features(const QRectF &r, bool vertical)
{
    if (vertical)
        return {r.left(), r.center().x(), r.right()};
    return {r.top(), r.center().y(), r.bottom()};
}

// Whether lining two boxes up down the page means anything. Every object sits centred in its
// row, so two a row high or less line up exactly when they share a row, which the grid already
// shows; only a box taller than a row has edges worth aligning.
bool alignsVertically(const QRectF &a, const QRectF &b, double rowHeight)
{
    return a.height() > rowHeight + kTolerance || b.height() > rowHeight + kTolerance;
}

// The grid step nearest `raw`, unless one within kThreshold of it lands a moving feature
// exactly on a target's, in which case the nearest such step.
template <typename Features>
int snapAxis(double raw, double step, const Features &moving, const QVector<QRectF> &targets, bool vertical)
{
    if (step <= 0)
        return 0;
    std::optional<int> best;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (const QRectF &target : targets) {
        for (double position : features(target, vertical)) {
            for (double feature : moving) {
                const double gap = position - feature;
                const double steps = std::round(gap / step);
                if (std::abs(steps * step - gap) >= kTolerance)
                    continue;
                const double distance = std::abs(steps * step - raw);
                if (distance > kThreshold || distance >= bestDistance)
                    continue;
                best = int(steps);
                bestDistance = distance;
            }
        }
    }
    return best.value_or(int(std::lround(raw / step)));
}

} // namespace

Steps snap(const QRectF &moving, const QSizeF &raw, const QSizeF &step, const QVector<QRectF> &xTargets,
           const QVector<QRectF> &yTargets, bool lockX, bool lockY)
{
    Steps out;
    if (!lockX)
        out.days = snapAxis(raw.width(), step.width(), features(moving, true), xTargets, true);
    if (!lockY) {
        QVector<QRectF> tall;
        for (const QRectF &t : yTargets)
            if (alignsVertically(moving, t, step.height()))
                tall.push_back(t);
        out.rows = snapAxis(raw.height(), step.height(), features(moving, false), tall, false);
    }
    return out;
}

QVector<Line> lines(const QRectF &moving, double rowHeight, const QVector<QRectF> &xTargets,
                    const QVector<QRectF> &yTargets)
{
    QVector<Line> out;
    auto already = [&](bool vertical, double position) {
        return std::any_of(out.begin(), out.end(), [&](const Line &l) {
            return l.vertical == vertical && std::abs(l.position - position) < kTolerance;
        });
    };
    auto hits = [](const QRectF &target, bool vertical, double position) {
        const auto f = features(target, vertical);
        return std::any_of(f.begin(), f.end(), [&](double t) { return std::abs(t - position) < kTolerance; });
    };
    for (double position : features(moving, true)) {
        if (already(true, position))
            continue;
        Line line{true, position, moving.top(), moving.bottom()};
        bool aligned = false;
        for (const QRectF &t : xTargets) {
            if (!hits(t, true, position))
                continue;
            aligned = true;
            line.from = std::min(line.from, t.top());
            line.to = std::max(line.to, t.bottom());
        }
        if (aligned)
            out.push_back(line);
    }
    for (double position : features(moving, false)) {
        if (already(false, position))
            continue;
        Line line{false, position, moving.left(), moving.right()};
        bool aligned = false;
        for (const QRectF &t : yTargets) {
            if (!alignsVertically(moving, t, rowHeight) || !hits(t, false, position))
                continue;
            aligned = true;
            line.from = std::min(line.from, t.left());
            line.to = std::max(line.to, t.right());
        }
        if (aligned)
            out.push_back(line);
    }
    return out;
}

int snapEdge(double edge, double raw, double step, const QVector<QRectF> &targets, bool across, double rowHeight)
{
    QVector<QRectF> eligible;
    for (const QRectF &t : targets)
        if (across || t.height() > rowHeight + kTolerance)
            eligible.push_back(t);
    return snapAxis(raw, step, std::array<double, 1>{edge}, eligible, across);
}

QVector<Line> edgeLines(double edge, bool across, const QRectF &moving, const QVector<QRectF> &targets, double rowHeight)
{
    Line line{across, edge, across ? moving.top() : moving.left(), across ? moving.bottom() : moving.right()};
    bool aligned = false;
    for (const QRectF &t : targets) {
        if (!across && t.height() <= rowHeight + kTolerance)
            continue;
        const auto f = features(t, across);
        if (std::none_of(f.begin(), f.end(), [&](double v) { return std::abs(v - edge) < kTolerance; }))
            continue;
        aligned = true;
        line.from = std::min(line.from, across ? t.top() : t.left());
        line.to = std::max(line.to, across ? t.bottom() : t.right());
    }
    return aligned ? QVector<Line>{line} : QVector<Line>{};
}

} // namespace SmartGuides
