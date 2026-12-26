import CoreGraphics
import Foundation

/// A `.gantt` file drawn for Quick Look: Finder's preview (the spacebar and
/// the preview pane) and its thumbnail icon both come from here, through the
/// same picture as printing (see `ChartPicture`), so a file previews exactly
/// as it prints, title block, slide frame, and labels included. Compiled by the app and by its two
/// Quick Look extensions, which have no other code of their own.
enum ChartPreview {
    /// One tab's drawing, with the name on its tab.
    struct Page {
        var name: String
        var document: SVGDocument
    }

    /// Every tab's drawing, the tab in front first and the rest in strip
    /// order, each cropped to its content as a printed page is.
    static func pages(for project: ChartProject) -> [Page] {
        let front = project.activeSheet
        let sheets = [front] + project.sheets.filter { $0.id != front.id }
        return sheets.map { Page(name: $0.name, document: document(for: $0.chart)) }
    }

    /// The whole chart, cropped to its content.
    static func document(for chart: ChartModel) -> SVGDocument {
        ChartPicture.svgDocument(for: chart)
    }

    /// The front tab for a thumbnail icon. A long plan's page is a tall
    /// strip, and a long project's a wide one, and either shrunk into an icon
    /// is a sliver, so the crop is kept no taller than it is wide and no more
    /// than twice as wide as it is tall. What's kept is the top left: the
    /// date header and the plan's start.
    static func thumbnailDocument(for project: ChartProject) -> SVGDocument {
        let chart = project.activeChart
        let metrics = ChartPicture.metrics(for: chart)
        // The content, not a slide frame's margins, which would waste an icon.
        let content = ChartPicture.contentRect(for: chart, itemIDs: nil, metrics: metrics)
        var crop = content
        crop.size.height = min(crop.height, crop.width)
        crop.size.width = min(crop.width, crop.height * 2)
        return SVGChartRenderer.svgDocument(for: chart, metrics: metrics, cropRect: crop, itemIDs: nil, anchorRect: content)
    }

    /// The preview: each tab's drawing as inline SVG, scaled to the width of
    /// the Quick Look window so it stays vector-sharp at any size, and each
    /// captioned with its tab's name when there's more than one.
    /// `contentSize` is the window size Quick Look is asked to open at.
    static func html(for project: ChartProject) -> (html: String, contentSize: CGSize) {
        let pages = pages(for: project)
        let captioned = pages.count > 1
        var body = ""
        for page in pages {
            body += "<section>"
            if captioned {
                body += "<h1>\(escaped(page.name))</h1>"
            }
            body += inlineSVG(page.document.markup)
            body += "</section>\n"
        }
        let html = """
        <!DOCTYPE html>
        <html><head><meta charset="utf-8"><style>
        :root { color-scheme: light dark; }
        body { margin: 0; padding: 12px; background: #e6e6e8; font: 13px -apple-system, sans-serif; color: #3a3a3c; }
        @media (prefers-color-scheme: dark) { body { background: #2c2c2e; color: #d1d1d6; } }
        section { margin-bottom: 20px; }
        h1 { font-size: 13px; font-weight: 600; margin: 0 0 6px; }
        svg { display: block; max-width: 100%; height: auto; box-shadow: 0 1px 4px rgba(0,0,0,0.25); }
        </style></head><body>
        \(body)</body></html>
        """
        let first = pages.first?.document.size ?? CGSize(width: 800, height: 600)
        let contentSize = CGSize(width: min(max(first.width + 24, 400), 1400),
                                 height: min(max(first.height + (captioned ? 50 : 24), 300), 1000))
        return (html, contentSize)
    }

    /// The renderer's standalone SVG, less its XML declaration, which has no
    /// place inside an HTML body.
    private static func inlineSVG(_ markup: String) -> String {
        guard let start = markup.range(of: "<svg") else { return markup }
        return String(markup[start.lowerBound...])
    }

    private static func escaped(_ text: String) -> String {
        text.replacingOccurrences(of: "&", with: "&amp;")
            .replacingOccurrences(of: "<", with: "&lt;")
            .replacingOccurrences(of: ">", with: "&gt;")
    }
}
