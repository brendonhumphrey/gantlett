import SwiftUI

/// The elbow-routed polyline for one dependency arrow, derived purely
/// from the two items' rects and the relationship's type. Shared by the
/// live canvas, the print renderer, and the SVG exporter so all three
/// draw an identical arrow rather than each re-deriving the geometry.
struct DependencyRoute: Equatable {
    /// The polyline, running from the predecessor's anchored edge to
    /// just short of the arrowhead so the stroke doesn't poke through
    /// its tip.
    var points: [CGPoint]
    /// The arrowhead triangle, apex first.
    var arrowHead: [CGPoint]

    var tip: CGPoint { arrowHead.first ?? .zero }

    /// The shortest distance from `point` to the line or its arrowhead.
    func distance(to point: CGPoint) -> CGFloat {
        let segments = zip(points, points.dropFirst()) + [(points.last ?? tip, tip)]
        return segments.map { Self.distance(from: point, toSegment: $0.0, $0.1) }.min() ?? .infinity
    }

    private static func distance(from p: CGPoint, toSegment a: CGPoint, _ b: CGPoint) -> CGFloat {
        let dx = b.x - a.x, dy = b.y - a.y
        let lengthSquared = dx * dx + dy * dy
        guard lengthSquared > 0 else { return hypot(p.x - a.x, p.y - a.y) }
        let t = max(0, min(1, ((p.x - a.x) * dx + (p.y - a.y) * dy) / lengthSquared))
        return hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy))
    }

    /// Routes an arrow between two item rects. Which edge each end
    /// attaches to, and which way the arrowhead points, both fall out of
    /// the relationship's anchors — so a finish-to-finish arrow leaves
    /// the predecessor's right edge and enters the successor's right
    /// edge pointing left, without any special-casing here.
    static func route(from fromRect: CGRect, to toRect: CGRect, type: DependencyType) -> DependencyRoute {
        let exitsRight = type.predecessorAnchor == .finish
        let entersLeft = type.successorAnchor == .start
        // +1 points rightward. The exit stub runs away from the
        // predecessor's bar; the arrow travels into the successor's
        // anchored edge.
        let exitDirection: CGFloat = exitsRight ? 1 : -1
        let entryDirection: CGFloat = entersLeft ? 1 : -1

        let start = CGPoint(x: exitsRight ? fromRect.maxX : fromRect.minX, y: fromRect.midY)
        let entryX = entersLeft ? toRect.minX : toRect.maxX
        let end = CGPoint(x: entryX, y: toRect.midY)
        let outX = start.x + 12 * exitDirection
        let inX = entryX - 14 * entryDirection
        let stopShort = CGPoint(x: entryX - 7 * entryDirection, y: end.y)

        var points = [start, CGPoint(x: outX, y: start.y)]
        if (inX - outX) * entryDirection >= 0 {
            points.append(CGPoint(x: outX, y: end.y))
        } else {
            // The approach doubles back over the exit stub (e.g. a
            // successor sitting left of its predecessor's finish), so
            // detour along the midline between the two rows instead of
            // drawing a segment back through the bars.
            let midY = (start.y + end.y) / 2
            points.append(CGPoint(x: outX, y: midY))
            points.append(CGPoint(x: inX, y: midY))
        }
        points.append(CGPoint(x: inX, y: end.y))
        points.append(stopShort)

        let baseX = entryX - 8 * entryDirection
        return DependencyRoute(
            points: points,
            arrowHead: [end,
                        CGPoint(x: baseX, y: end.y - 4.5),
                        CGPoint(x: baseX, y: end.y + 4.5)]
        )
    }
}
