import CoreGraphics
import Testing
@testable import gantlett

/// Smart guides: a move snaps to the grid step that lines it up with a
/// still object, when one is in reach, and draws a line along each
/// alignment. The port's `smartGuides*` tests pin the same cases.
struct SmartGuidesTests {
    /// A 10-day box at the page's left, a row high.
    private let box = CGRect(x: 0, y: 0, width: 30, height: 20)
    private let target = CGRect(x: 60, y: 100, width: 30, height: 20)

    /// Zoomed out, where a day is 3 points, the pointer at day 19 is
    /// pulled to day 20, where the box's start meets the target's.
    @Test func snapsToAnAlignmentInReach() {
        let snapped = SmartGuides.snap(moving: box, raw: CGSize(width: 57, height: 0), step: CGSize(width: 3, height: 20),
                                       xTargets: [target], yTargets: [target])
        #expect(snapped.days == 20)
        #expect(snapped.rows == 0)
        // Out of reach, the nearest day wins.
        let far = SmartGuides.snap(moving: box, raw: CGSize(width: 45, height: 0), step: CGSize(width: 3, height: 20),
                                   xTargets: [target], yTargets: [target])
        #expect(far.days == 15)
    }

    /// Zoomed in, where a day is 40 points, no whole day lines the box up
    /// with the target, so the nearest day wins and nothing is drawn.
    @Test func neverSnapsOffTheGrid() {
        let step = CGSize(width: 40, height: 20)
        let snapped = SmartGuides.snap(moving: box, raw: CGSize(width: 57, height: 0), step: step,
                                       xTargets: [target], yTargets: [target])
        #expect(snapped.days == 1)
        let landed = box.offsetBy(dx: 40, dy: 0)
        #expect(SmartGuides.lines(moving: landed, rowHeight: 20, xTargets: [target], yTargets: [target]).isEmpty)
    }

    /// Lined up across, a line at each shared edge and centre, spanning
    /// the box and the target.
    @Test func drawsALinePerAlignment() {
        let landed = box.offsetBy(dx: 60, dy: 0)
        let lines = SmartGuides.lines(moving: landed, rowHeight: 20, xTargets: [target], yTargets: [target])
        #expect(lines == [60, 75, 90].map { SmartGuides.Line(vertical: true, position: $0, from: 0, to: 120) })
    }

    /// Down the page, objects a row high line up only by sharing a row,
    /// which says nothing; a taller box's edges do get a guide.
    @Test func alignsDownThePageOnlyPastARow() {
        let neighbour = CGRect(x: 100, y: 40, width: 30, height: 20)
        let sameRow = CGRect(x: 0, y: 40, width: 20, height: 20)
        #expect(SmartGuides.lines(moving: sameRow, rowHeight: 20, xTargets: [], yTargets: [neighbour]).isEmpty)
        let tall = CGRect(x: 0, y: 0, width: 20, height: 60)
        #expect(SmartGuides.lines(moving: tall, rowHeight: 20, xTargets: [], yTargets: [neighbour])
                == [SmartGuides.Line(vertical: false, position: 60, from: 0, to: 130)])
    }

    /// A moving separator can't change day, and a time bar can't change row.
    @Test func lockedAxesStayPut() {
        let snapped = SmartGuides.snap(moving: box, raw: CGSize(width: 57, height: 45), step: CGSize(width: 3, height: 20),
                                       xTargets: [target], yTargets: [target], lockX: true, lockY: true)
        #expect(snapped.days == 0 && snapped.rows == 0)
    }
}
