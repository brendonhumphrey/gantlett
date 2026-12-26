import XCTest

final class gantlettUITests: XCTestCase {

    override func setUpWithError() throws {
        // Put setup code here. This method is called before the invocation of each test method in the class.

        // In UI tests it is usually best to stop immediately when a failure occurs.
        continueAfterFailure = false

        // In UI tests it’s important to set the initial state - such as interface orientation - required for your tests before they run. The setUp method is a good place to do this.
    }

    override func tearDownWithError() throws {
        // Put teardown code here. This method is called after the invocation of each test method in the class.
    }

    /// Regression coverage for a bug where dragging a callout's top/bottom
    /// resize handle grew the shape live on screen, but the moment the
    /// drag ended it snapped back to roughly a single row's height — the
    /// live preview and the committed resize used two different formulas
    /// (see `GanttCanvasView.verticallyResized`). Text, callouts, and
    /// text boxes are no longer pinned to a single row's height, so a
    /// large drag on a callout's bottom handle should leave it well
    /// taller than one row once the drag ends, not snap back.
    ///
    /// Left as a skipped stub: getting a callout onto the canvas requires
    /// either the palette's drag-and-drop (SwiftUI `.draggable`/`.onDrop`,
    /// backed by `NSItemProvider`/`NSDraggingSession`) or opening a
    /// document that already contains one. Neither is currently automatable
    /// from this UI test target — the palette drag doesn't respond to
    /// XCUITest's synthetic drag events on macOS (a known AppKit/
    /// NSItemProvider gap), and seeding a document via a fixture file
    /// opened through `NSWorkspace` didn't reliably deliver its content to
    /// the document before the canvas was queried, for reasons that
    /// weren't pinned down. The accessibility identifiers below
    /// (`ganttCanvas`, `canvasItem-<name>`, `resizeHandle-<edge>-<name>`,
    /// `palette-<kind>`) are still wired up in the app and ready to use
    /// once either blocker is resolved.
    @MainActor
    func testCalloutResizeHandleGrowsPastOneRowWithoutSnappingBack() throws {
        throw XCTSkip("""
            Needs a callout already on the canvas to drive the resize handle. Palette \
            drag-and-drop doesn't respond to XCUITest's synthetic drag on macOS, and \
            seeding via an opened fixture document didn't reliably work either — see \
            this test's doc comment. Verify this behavior manually in the running app \
            until one of those is solved.
            """)
    }

    @MainActor
    func testLaunchPerformance() throws {
        // This measures how long it takes to launch your application.
        measure(metrics: [XCTApplicationLaunchMetric()]) {
            XCUIApplication().launch()
        }
    }
}
