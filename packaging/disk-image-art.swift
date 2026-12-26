// Draws the picture behind the icons in Gantlett's disk images, at 1x and 2x in one TIFF:
//   swift disk-image-art.swift out.tiff
// The places here and in disk-image.sh, which puts the icons on them, change together.
import AppKit

let size = NSSize(width: 660, height: 440)
let app = NSPoint(x: 180, y: 190), applications = NSPoint(x: 480, y: 190) // from the top left

func colour(_ hex: Int, _ alpha: CGFloat = 1) -> NSColor {
    NSColor(srgbRed: CGFloat(hex >> 16 & 255) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255, alpha: alpha)
}

func pill(_ x: CGFloat, _ y: CGFloat, _ width: CGFloat, _ fill: NSColor) {
    fill.setFill()
    NSBezierPath(roundedRect: NSRect(x: x, y: y, width: width, height: 20), xRadius: 10, yRadius: 10).fill()
}

func centred(_ text: String, y: CGFloat, font: NSFont, _ colour: NSColor) {
    let line = NSAttributedString(string: text, attributes: [.font: font, .foregroundColor: colour])
    line.draw(at: NSPoint(x: (size.width - line.size().width) / 2, y: y))
}

func draw() {
    // Finder writes the icons' names in black, or in white in dark mode, so the field is of a
    // middling lightness that either can be read on.
    NSGradient(starting: colour(0x6079DB), ending: colour(0x5870D0))!.draw(in: NSRect(origin: .zero, size: size), angle: 90)

    // A chart's days, with its weekends shaded.
    for day in 0..<22 {
        let x = CGFloat(day) * 30
        if day % 7 >= 5 {
            colour(0xFFFFFF, 0.05).setFill()
            NSRect(x: x, y: 0, width: 30, height: size.height).fill(using: .sourceOver)
        }
        colour(0xFFFFFF, 0.07).setFill()
        NSRect(x: x, y: 0, width: 1, height: size.height).fill(using: .sourceOver)
    }

    // Bars running off the edges, in the icon's colours.
    pill(-30, 340, 150, colour(0x5EE1FF, 0.55))
    pill(-30, 372, 96, colour(0xFF6FA8, 0.55))
    pill(540, 340, 150, colour(0x5FE3A1, 0.55))
    pill(596, 372, 96, colour(0xFFC53D, 0.6))

    centred("Drag Gantlett to Applications", y: 32, font: .systemFont(ofSize: 21, weight: .semibold), .white)

    // A light tile under each icon, since the app's own is the field's colour. It stops above the
    // icon's name.
    for place in [app, applications] {
        let tile = NSBezierPath(roundedRect: NSRect(x: place.x - 70, y: place.y - 75, width: 140, height: 140), xRadius: 32, yRadius: 32)
        colour(0xFFFFFF, 0.88).setFill()
        tile.fill()
    }

    // One of the app's links, from the one to the other.
    let from = app.x + 86, to = applications.x - 86
    colour(0xFFFFFF, 0.95).set()
    let link = NSBezierPath()
    link.lineWidth = 5
    link.lineCapStyle = .round
    link.move(to: NSPoint(x: from, y: app.y))
    link.line(to: NSPoint(x: to - 14, y: app.y))
    link.stroke()
    let head = NSBezierPath()
    head.move(to: NSPoint(x: to, y: app.y))
    head.line(to: NSPoint(x: to - 20, y: app.y - 12))
    head.line(to: NSPoint(x: to - 20, y: app.y + 12))
    head.close()
    head.lineJoinStyle = .round
    head.lineWidth = 3
    head.fill()
    head.stroke()
}

let pictures = [1, 2].map { scale -> NSBitmapImageRep in
    let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(size.width) * scale, pixelsHigh: Int(size.height) * scale,
                                  bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
                                  colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        .retagging(with: .sRGB)!
    let context = NSGraphicsContext(bitmapImageRep: bitmap)!
    let flipped = NSGraphicsContext(cgContext: context.cgContext, flipped: true)
    flipped.cgContext.translateBy(x: 0, y: size.height * CGFloat(scale))
    flipped.cgContext.scaleBy(x: CGFloat(scale), y: -CGFloat(scale))
    NSGraphicsContext.current = flipped
    draw()
    flipped.flushGraphics()
    bitmap.size = size   // what tells Finder the second is for a Retina display
    return bitmap
}
let tiff = NSBitmapImageRep.tiffRepresentationOfImageReps(in: pictures, using: .lzw, factor: 0)!
try tiff.write(to: URL(fileURLWithPath: CommandLine.arguments[1]))
