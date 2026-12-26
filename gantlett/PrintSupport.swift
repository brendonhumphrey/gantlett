import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif
import PDFKit

/// Exposes the focused document window's Print action to the app-level
/// File menu command, since `.commands` in `MyApp` sits outside any one
/// window's view hierarchy and can't otherwise reach `ContentView`'s state.
private struct PrintChartKey: FocusedValueKey {
    typealias Value = () -> Void
}

extension FocusedValues {
    var printChart: (() -> Void)? {
        get { self[PrintChartKey.self] }
        set { self[PrintChartKey.self] = newValue }
    }
}

/// The File > Print… menu command, wired to whichever document window
/// currently has focus.
struct PrintMenuCommand: View {
    @FocusedValue(\.printChart) private var printChart

    var body: some View {
        Button("Print…") { printChart?() }
            .keyboardShortcut("p", modifiers: .command)
            .disabled(printChart == nil)
    }
}

/// Renders `chart` (or just `itemIDs`, if given) through the same SVG →
/// PDF pipeline `GanttCanvasView`'s Copy/Copy Chart commands use, and
/// returns the single resulting page. `nil` on any rendering failure.
@MainActor
private func renderPrintPage(chart: ChartModel, metrics: ChartMetrics, itemIDs: Set<UUID>?) async -> PDFPage? {
    let document = ChartPicture.svgDocument(for: chart, itemIDs: itemIDs, metrics: metrics)
    guard let pdfData = await SVGToPDF.pdfData(fromSVG: document.markup, size: document.size),
          let pdfDocument = PDFDocument(data: pdfData) else {
        return nil
    }
    return pdfDocument.page(at: 0)
}

#if os(macOS)
/// Draws one precomputed `PDFPage` for an `NSPrintOperation` — swapping
/// to `selectionPage` in `knowsPageRange` if the print panel's built-in
/// "Selection" radio button is chosen, the standard hook apps use to
/// react to that choice once the panel closes. Both pages are rendered
/// up front (see `GanttPrinter.printChart`) rather than lazily here,
/// since the render is asynchronous (WebKit-based) and `knowsPageRange`
/// must return synchronously.
private final class PDFPrintView: NSView {
    private let allPage: PDFPage
    private let selectionPage: PDFPage?

    init(allPage: PDFPage, selectionPage: PDFPage?) {
        self.allPage = allPage
        self.selectionPage = selectionPage
        super.init(frame: CGRect(origin: .zero, size: allPage.bounds(for: .mediaBox).size))
    }

    @objc required dynamic init?(coder: NSCoder) {
        fatalError("init(coder:) is not supported for PDFPrintView")
    }

    private var currentPage: PDFPage {
        let selectionOnly = NSPrintOperation.current?.printInfo.isSelectionOnly ?? false
        return (selectionOnly ? selectionPage : nil) ?? allPage
    }

    override func knowsPageRange(_ range: NSRangePointer) -> Bool {
        frame = CGRect(origin: .zero, size: currentPage.bounds(for: .mediaBox).size)
        return false
    }

    override func draw(_ dirtyRect: NSRect) {
        guard let context = NSGraphicsContext.current?.cgContext else { return }
        currentPage.draw(with: .mediaBox, to: context)
    }
}

#endif

/// Triggers the standard macOS print flow (Print panel — with a live
/// preview, paper size, orientation, copies, printer/device selection,
/// and an All/Selection choice when there's a current selection) for a
/// chart.
///
/// Rather than handing AppKit a live `NSHostingView` of the chart to
/// paginate and draw (as an early version of this did), the actual chart
/// content is rendered through the same SVG-then-PDF pipeline
/// `GanttCanvasView`'s Copy/Copy Chart commands already rely on: this
/// app's chart drawing leans heavily on SwiftUI `Canvas` and `.gradient`
/// fills, which — per the caveat already documented on `SVGToPDF` — do
/// not reliably render when drawn directly into a print/PDF `CGContext`
/// (the printed page came out with its text but none of its graphics).
/// `SVGChartRenderer` re-implements the same drawing as plain SVG
/// primitives with no such caveat, so converting that to a real vector
/// PDF (via the hidden-WebKit-view route `SVGToPDF` already uses) gives
/// correct output. That rendering is asynchronous, so both the "All" and
/// (if relevant) "Selection" pages are produced up front, and only then
/// handed to a real `NSPrintOperation` — the standard flow that gets us
/// a live preview and dynamic in-panel Selection support "for free" —
/// rather than manually driving a content-less `NSPrintPanel` first.
enum GanttPrinter {
    @MainActor
    static func printChart(_ chart: ChartModel, selectedItemIDs: Set<UUID>?) {
        let hasSelection = !(selectedItemIDs?.isEmpty ?? true)
        Task { @MainActor in
            let metrics = ChartPicture.metrics(for: chart)
            guard let allPage = await renderPrintPage(chart: chart, metrics: metrics, itemIDs: nil) else { return }
            let selectionPage = hasSelection
                ? await renderPrintPage(chart: chart, metrics: metrics, itemIDs: selectedItemIDs)
                : nil

            #if os(macOS)
            let printInfo = NSPrintInfo.shared.copy() as! NSPrintInfo
            // `.fit` scales the (already content-tight) page down to a
            // single physical page rather than tiling it across several
            // at 100%.
            printInfo.horizontalPagination = .fit
            printInfo.verticalPagination = .fit
            printInfo.isSelectionOnly = false
            // A Gantt chart is virtually always wider than it is tall;
            // default to whichever orientation actually matches this
            // content's shape (still overridable via the panel's own
            // Orientation control) rather than leaving portrait's usual
            // system default in place.
            let allBounds = allPage.bounds(for: .mediaBox)
            printInfo.orientation = allBounds.width >= allBounds.height ? .landscape : .portrait

            let view = PDFPrintView(allPage: allPage, selectionPage: selectionPage)
            let operation = NSPrintOperation(view: view, printInfo: printInfo)
            var options: NSPrintPanel.Options = [.showsPaperSize, .showsOrientation,
                                                  .showsCopies, .showsPreview, .showsPageSetupAccessory]
            if selectionPage != nil {
                options.insert(.showsPrintSelection)
            }
            operation.printPanel.options = options
            operation.showsPrintPanel = true
            operation.showsProgressPanel = true
            operation.run()
            #else
            // iPadOS's print sheet has no "Selection" choice to offer, so
            // a selection prints on its own when there is one, and the
            // whole chart otherwise — the same pages the Mac renders.
            let page = selectionPage ?? allPage
            guard let data = page.dataRepresentation else { return }
            let controller = UIPrintInteractionController.shared
            let info = UIPrintInfo.printInfo()
            info.outputType = .general
            let bounds = page.bounds(for: .mediaBox)
            info.orientation = bounds.width >= bounds.height ? .landscape : .portrait
            controller.printInfo = info
            controller.printingItem = data
            controller.present(animated: true)
            #endif
        }
    }
}
