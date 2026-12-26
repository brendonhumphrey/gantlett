// Draws website/assets/img/social.jpg, the link preview picture, from social.html beside this file.
//
//     swift website/tools/draw_social.swift

import AppKit
import WebKit

let tools = URL(fileURLWithPath: #filePath).deletingLastPathComponent()
let output = tools.deletingLastPathComponent().appendingPathComponent("assets/img/social.jpg")
let size = CGSize(width: 1280, height: 640)

func fail(_ message: String) -> Never {
    FileHandle.standardError.write(Data((message + "\n").utf8))
    exit(1)
}

final class Renderer: NSObject, WKNavigationDelegate {
    func webView(_ view: WKWebView, didFinish navigation: WKNavigation!) {
        view.takeSnapshot(with: nil) { image, error in
            guard let image else { fail("Couldn't draw it: \(String(describing: error))") }
            // One pixel a point, whatever the screen's scale.
            guard let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(size.width), pixelsHigh: Int(size.height),
                                                bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
                                                colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)?
                .retagging(with: .sRGB) else { fail("Couldn't make the picture") }
            NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: bitmap)
            NSGraphicsContext.current?.imageInterpolation = .high
            image.draw(in: CGRect(origin: .zero, size: size))
            NSGraphicsContext.current?.flushGraphics()
            guard let data = bitmap.representation(using: .jpeg, properties: [.compressionFactor: 0.92]) else { fail("Couldn't encode it") }
            do { try data.write(to: output) } catch { fail("\(error)") }
            print("\(output.path): \(data.count / 1024) KB")
            exit(0)
        }
    }
}

let app = NSApplication.shared
app.setActivationPolicy(.prohibited)
let renderer = Renderer()
let view = WKWebView(frame: CGRect(origin: .zero, size: size))
view.navigationDelegate = renderer
view.loadFileURL(tools.appendingPathComponent("social.html"), allowingReadAccessTo: tools)
DispatchQueue.main.asyncAfter(deadline: .now() + 30) { fail("Timed out") }
app.run()
