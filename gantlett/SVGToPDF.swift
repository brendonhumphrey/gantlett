import Foundation
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif
import WebKit

/// Converts SVG markup (as produced by `SVGChartRenderer`) into a true
/// vector PDF, for pasteboard consumers that don't recognize `public.svg`
/// — e.g. LibreOffice Impress, which silently ignores a Paste of an SVG
/// pasteboard item rather than erroring. SwiftUI's own `ImageRenderer`
/// can draw into a PDF `CGContext` too, but for this app's gradient- and
/// `Canvas`-heavy chart drawing it flattens everything into one embedded
/// bitmap regardless of the destination context, which defeats the
/// point. Loading the SVG into a real (if invisible) browser engine and
/// asking it to print instead preserves the actual vector paths and
/// text, which is what lets a pasted chart stay crisp at any size.
///
/// Also offers a PNG rasterization of the same markup, for consumers
/// that only accept bitmap image data on the pasteboard.
enum SVGToPDF {
    private final class NavigationWaiter: NSObject, WKNavigationDelegate {
        var continuation: CheckedContinuation<Void, Never>?

        func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
            continuation?.resume()
            continuation = nil
        }
    }

    /// Loads `svg` into an invisible, `size`-sized web view and waits
    /// for it to finish rendering. Shared by `pdfData` and `pngData` so
    /// both pay for exactly one render pass. `nil` on invalid `size`.
    @MainActor
    private static func loadedWebView(svg: String, size: CGSize) async -> WKWebView? {
        guard size.width > 0, size.height > 0 else { return nil }

        let webView = WKWebView(frame: CGRect(origin: .zero, size: size))
        let waiter = NavigationWaiter()
        webView.navigationDelegate = waiter
        await withCheckedContinuation { (continuation: CheckedContinuation<Void, Never>) in
            waiter.continuation = continuation
            webView.loadHTMLString("<html><body style=\"margin:0\">\(svg)</body></html>", baseURL: nil)
        }
        return webView
    }

    /// `nil` on any failure (SVG parsing, WebKit unavailable, etc.) —
    /// callers treat the PDF pasteboard representation as a fallback
    /// alongside the SVG one, never a requirement.
    @MainActor
    static func pdfData(fromSVG svg: String, size: CGSize) async -> Data? {
        guard let webView = await loadedWebView(svg: svg, size: size) else { return nil }
        return try? await webView.pdf()
    }

    /// `nil` on any failure. Callers treat the PNG pasteboard
    /// representation as a bitmap-only fallback alongside the SVG and
    /// PDF ones, never a requirement.
    ///
    /// With a `scale`, the image is exactly `size` × `scale` pixels,
    /// whatever the screen's own backing scale; without one it's
    /// whatever the snapshot gives, which is what the clipboard has
    /// always carried.
    @MainActor
    static func pngData(fromSVG svg: String, size: CGSize, scale: CGFloat? = nil) async -> Data? {
        guard let webView = await loadedWebView(svg: svg, size: size) else { return nil }
        // Asking for the snapshot at the final width has WebKit draw the
        // vectors at that resolution, rather than enlarging a screen one.
        let configuration: WKSnapshotConfiguration? = scale.map {
            let configuration = WKSnapshotConfiguration()
            configuration.snapshotWidth = NSNumber(value: Double(size.width * $0))
            return configuration
        }
        #if canImport(AppKit)
        guard let image = await withCheckedContinuation({ (continuation: CheckedContinuation<NSImage?, Never>) in
            webView.takeSnapshot(with: configuration) { image, _ in
                continuation.resume(returning: image)
            }
        }) else { return nil }
        if let scale {
            let pixelsWide = Int((size.width * scale).rounded()), pixelsHigh = Int((size.height * scale).rounded())
            guard let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: pixelsWide, pixelsHigh: pixelsHigh,
                                                bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
                                                colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0),
                  let context = NSGraphicsContext(bitmapImageRep: bitmap) else { return nil }
            NSGraphicsContext.saveGraphicsState()
            NSGraphicsContext.current = context
            context.imageInterpolation = .high
            image.draw(in: CGRect(x: 0, y: 0, width: pixelsWide, height: pixelsHigh))
            NSGraphicsContext.restoreGraphicsState()
            return bitmap.representation(using: .png, properties: [:])
        }
        guard let tiffData = image.tiffRepresentation,
              let bitmap = NSBitmapImageRep(data: tiffData) else { return nil }
        return bitmap.representation(using: .png, properties: [:])
        #else
        guard let image = await withCheckedContinuation({ (continuation: CheckedContinuation<UIImage?, Never>) in
            webView.takeSnapshot(with: configuration) { image, _ in
                continuation.resume(returning: image)
            }
        }) else { return nil }
        return image.pngData()
        #endif
    }
}
