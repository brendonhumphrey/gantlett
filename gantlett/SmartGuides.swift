import CoreGraphics

/// Keynote's smart guides, on a grid. While objects are dragged, their
/// bounding box snaps to where one of its edges or its centre lines up
/// with an edge or centre of an object that isn't moving, and a line is
/// drawn along each alignment. A move always lands on whole days and
/// rows, so a snap only ever picks a different grid step: one whose
/// landing position really aligns, within `threshold` points of the
/// pointer. That is what keeps a guide from promising an alignment the
/// drop can't deliver. Mostly it matters zoomed out, where a day is a
/// few points wide and hard to hit; zoomed in, the nearest day is the
/// only one in reach, and the guides just confirm what lines up.
///
/// The port's `SmartGuides` (render/SmartGuides) applies the same rules,
/// and both platforms' tests pin the same cases.
nonisolated enum SmartGuides {
    /// How close, in points, an alignment has to be to pull the drag to it.
    static let threshold: CGFloat = 6
    /// How close two positions have to be to count as lined up.
    static let tolerance: CGFloat = 0.5

    /// A line to draw: vertical at `position` (an x) from `from` to `to`
    /// down the page, or horizontal at `position` (a y) across it.
    struct Line: Equatable {
        var vertical: Bool
        var position: CGFloat
        var from: CGFloat
        var to: CGFloat
    }

    /// The grid steps to land a move on: whole days across and whole rows
    /// down, as `(days, rows)`. `moving` is the moving objects' bounding
    /// box before the move, `raw` how far the pointer has gone, and
    /// `step` a day's width and a row's height. `xTargets` are the still
    /// objects to line up with across (not separators, which span the
    /// page), `yTargets` those to line up with down (not time bars). An
    /// axis that's `locked` (a moving separator can't move in time, a
    /// time bar can't change row) keeps its nearest step.
    static func snap(moving: CGRect, raw: CGSize, step: CGSize,
                     xTargets: [CGRect], yTargets: [CGRect],
                     lockX: Bool = false, lockY: Bool = false) -> (days: Int, rows: Int) {
        let days = lockX ? 0 : snapAxis(raw: raw.width, step: step.width, moving: features(moving, vertical: true),
                                         targets: xTargets.map { features($0, vertical: true) })
        let tall = yTargets.filter { alignsVertically(moving, $0, rowHeight: step.height) }
        let rows = lockY ? 0 : snapAxis(raw: raw.height, step: step.height, moving: features(moving, vertical: false),
                                         targets: tall.map { features($0, vertical: false) })
        return (days, rows)
    }

    /// The guides for a box that has landed at `moving`: a line at each of
    /// its edges and its centre that lines up with a still object's,
    /// spanning the box and every object it lines up with there.
    static func lines(moving: CGRect, rowHeight: CGFloat, xTargets: [CGRect], yTargets: [CGRect]) -> [Line] {
        var lines: [Line] = []
        for position in features(moving, vertical: true) {
            let aligned = xTargets.filter { target in
                features(target, vertical: true).contains { abs($0 - position) < tolerance }
            }
            guard !aligned.isEmpty, !lines.contains(where: { $0.vertical && abs($0.position - position) < tolerance }) else { continue }
            lines.append(Line(vertical: true, position: position,
                              from: aligned.map(\.minY).reduce(moving.minY, min),
                              to: aligned.map(\.maxY).reduce(moving.maxY, max)))
        }
        for position in features(moving, vertical: false) {
            let aligned = yTargets.filter { target in
                alignsVertically(moving, target, rowHeight: rowHeight)
                    && features(target, vertical: false).contains { abs($0 - position) < tolerance }
            }
            guard !aligned.isEmpty, !lines.contains(where: { !$0.vertical && abs($0.position - position) < tolerance }) else { continue }
            lines.append(Line(vertical: false, position: position,
                              from: aligned.map(\.minX).reduce(moving.minX, min),
                              to: aligned.map(\.maxX).reduce(moving.maxX, max)))
        }
        return lines
    }

    /// The grid steps to move one edge being resized: its position before
    /// the drag is `edge`, and it snaps (by the same threshold and grid
    /// steps as a move) to line up with a target's edge or centre, across
    /// or, for a box's top or bottom, down (only against objects taller
    /// than a row, as moves are).
    static func snapEdge(edge: CGFloat, raw: CGFloat, step: CGFloat, targets: [CGRect], across: Bool,
                         rowHeight: CGFloat) -> Int {
        let candidates = across ? targets : targets.filter { $0.height > rowHeight + tolerance }
        return snapAxis(raw: raw, step: step, moving: [edge], targets: candidates.map { features($0, vertical: across) })
    }

    /// The guide through a resized edge that has landed at `edge`, when it
    /// lines up with a target's edge or centre: spanning the resized box
    /// and every target lined up there. Empty when nothing lines up.
    static func edgeLines(edge: CGFloat, across: Bool, moving: CGRect, targets: [CGRect], rowHeight: CGFloat) -> [Line] {
        let candidates = across ? targets : targets.filter { $0.height > rowHeight + tolerance }
        let aligned = candidates.filter { target in features(target, vertical: across).contains { abs($0 - edge) < tolerance } }
        guard !aligned.isEmpty else { return [] }
        if across {
            return [Line(vertical: true, position: edge, from: aligned.map(\.minY).reduce(moving.minY, min),
                         to: aligned.map(\.maxY).reduce(moving.maxY, max))]
        }
        return [Line(vertical: false, position: edge, from: aligned.map(\.minX).reduce(moving.minX, min),
                     to: aligned.map(\.maxX).reduce(moving.maxX, max))]
    }

    /// Leading edge, centre, and trailing edge, across (`vertical` lines,
    /// so x positions) or down.
    private static func features(_ rect: CGRect, vertical: Bool) -> [CGFloat] {
        vertical ? [rect.minX, rect.midX, rect.maxX] : [rect.minY, rect.midY, rect.maxY]
    }

    /// Whether lining two boxes up down the page means anything. Every
    /// object sits centred in its row, so two a row high or less line up
    /// exactly when they share a row, which the grid already shows; a
    /// guide there would only restate it. Only a box taller than a row (a
    /// tall text box, or a group spanning rows) has edges worth aligning.
    private static func alignsVertically(_ a: CGRect, _ b: CGRect, rowHeight: CGFloat) -> Bool {
        a.height > rowHeight + tolerance || b.height > rowHeight + tolerance
    }

    /// The grid step nearest `raw`, unless one within `threshold` of it
    /// lands a moving feature exactly on a target's, in which case the
    /// nearest such step.
    private static func snapAxis(raw: CGFloat, step: CGFloat, moving: [CGFloat], targets: [[CGFloat]]) -> Int {
        guard step > 0 else { return 0 }
        var best: (steps: Int, distance: CGFloat)?
        for target in targets {
            for position in target {
                for feature in moving {
                    let gap = position - feature
                    let steps = (gap / step).rounded()
                    guard abs(steps * step - gap) < tolerance else { continue }
                    let distance = abs(steps * step - raw)
                    guard distance <= threshold, distance < (best?.distance ?? .infinity) else { continue }
                    best = (Int(steps), distance)
                }
            }
        }
        return best?.steps ?? Int((raw / step).rounded())
    }
}
