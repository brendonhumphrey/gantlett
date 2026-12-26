import AppKit
import QuickLookThumbnailing

/// Finder's icon for a `.gantt` file: a miniature of the tab in front
/// (`ChartPreview.thumbnailDocument`), drawn from the same SVG as the preview
/// through AppKit's own SVG support.
final class ThumbnailProvider: QLThumbnailProvider {
    nonisolated override func provideThumbnail(for request: QLFileThumbnailRequest, _ handler: @escaping (QLThumbnailReply?, Error?) -> Void) {
        let url = request.fileURL
        let maximumSize = request.maximumSize
        Task { @MainActor in
            do {
                let project = try ChartFileFormat.decode(Data(contentsOf: url))
                let document = ChartPreview.thumbnailDocument(for: project)
                guard let image = NSImage(data: Data(document.markup.utf8)),
                      document.size.width > 0, document.size.height > 0 else {
                    throw CocoaError(.fileReadCorruptFile)
                }
                let scale = min(maximumSize.width / document.size.width, maximumSize.height / document.size.height)
                let size = CGSize(width: (document.size.width * scale).rounded(),
                                  height: (document.size.height * scale).rounded())
                handler(QLThumbnailReply(contextSize: size, currentContextDrawing: {
                    image.draw(in: CGRect(origin: .zero, size: size))
                    return true
                }), nil)
            } catch {
                handler(nil, error)
            }
        }
    }
}
