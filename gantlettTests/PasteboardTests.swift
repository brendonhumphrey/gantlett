import AppKit
import Foundation
import Testing
@testable import gantlett

/// What Copy Chart puts on the pasteboard for other applications.
@MainActor
struct PasteboardTests {
    @Test func copyChartOffersEveryDrawingFormat() async throws {
        let representations = try await Self.copyChartRepresentations(of: TestSupport.sample().activeChart)
        let types = representations.map(\.type)
        #expect(types.contains("public.svg-image"))
        #expect(types.contains("image/svg+xml"))   // though see the backlog: it never reaches the pasteboard
        #expect(types.contains("com.adobe.pdf"))
        #expect(types.contains("public.png"))
    }

    /// Puts Copy Chart's formats on the real pasteboard and leaves them there, for pasting into
    /// another application by hand or by script. Runs only with GANTLETT_PASTEBOARD_HOLD set
    /// (pass it to xcodebuild as TEST_RUNNER_GANTLETT_PASTEBOARD_HOLD=1), since it replaces
    /// whatever the person had copied. GANTLETT_PASTEBOARD_FILE picks a chart other than the
    /// sample, and GANTLETT_PASTEBOARD_ONLY a comma-separated subset of the formats.
    @Test(.enabled(if: ProcessInfo.processInfo.environment["GANTLETT_PASTEBOARD_HOLD"] != nil))
    func holdCopyChartOnThePasteboard() async throws {
        let environment = ProcessInfo.processInfo.environment
        let url = environment["GANTLETT_PASTEBOARD_FILE"].map { URL(fileURLWithPath: $0) } ?? TestSupport.sampleURL
        let chart = try ChartFileFormat.decode(Data(contentsOf: url)).activeChart
        var representations = try await Self.copyChartRepresentations(of: chart)
        if let only = environment["GANTLETT_PASTEBOARD_ONLY"] {
            let kept = Set(only.split(separator: ",").map(String.init))
            representations = representations.filter { kept.contains($0.type) }
        }
        PlatformPasteboard.write(representations)
        for representation in representations {
            print("offering \(representation.type) \(representation.data.count) bytes")
        }
        #expect(NSPasteboard.general.types?.isEmpty == false)
    }

    /// Exactly what the Copy Chart command builds.
    static func copyChartRepresentations(of chart: ChartModel) async throws -> [(type: String, data: Data)] {
        let metrics = ChartPicture.metrics(for: chart)
        return await GanttCanvasView.drawingRepresentations(
            of: ChartPicture.svgDocument(for: chart, metrics: metrics),
            pdfDocument: ChartPicture.pdfSourceDocument(for: chart, metrics: metrics))
    }
}
