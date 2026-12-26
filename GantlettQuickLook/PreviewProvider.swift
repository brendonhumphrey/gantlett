import Foundation
import QuickLookUI
import UniformTypeIdentifiers

/// Finder's preview of a `.gantt` file, for the spacebar and the preview
/// pane: every tab drawn as it prints, rather than the file's JSON. The
/// drawing is `ChartPreview`'s, handed back as HTML with the charts inline as
/// SVG, so Quick Look shows it vector-sharp at any window size.
final class PreviewProvider: QLPreviewProvider, QLPreviewingController {
    nonisolated func providePreview(for request: QLFilePreviewRequest) async throws -> QLPreviewReply {
        let data = try Data(contentsOf: request.fileURL)
        let preview = try await MainActor.run {
            ChartPreview.html(for: try ChartFileFormat.decode(data))
        }
        return QLPreviewReply(dataOfContentType: .html, contentSize: preview.contentSize) { _ in
            Data(preview.html.utf8)
        }
    }
}
