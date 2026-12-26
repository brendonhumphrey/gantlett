import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

// The handful of places where AppKit and UIKit name the same idea
// differently, gathered here so the rest of the app can say it once.
// Keep this to genuine one-for-one equivalents; anything where the two
// platforms *behave* differently (clipboard, printing, file panels)
// belongs with its feature, behind its own `#if os(macOS)`.

#if canImport(AppKit)
typealias PlatformFont = NSFont
typealias PlatformColor = NSColor
#else
typealias PlatformFont = UIFont
typealias PlatformColor = UIColor
#endif

extension Color {
    /// The page's own sheet colour — white, or the dark equivalent.
    static var pageBackground: Color {
        #if canImport(AppKit)
        Color(nsColor: .textBackgroundColor)
        #else
        Color(uiColor: .systemBackground)
        #endif
    }

    /// The neutral workspace the page floats in.
    static var workspaceBackground: Color {
        #if canImport(AppKit)
        Color(nsColor: .underPageBackgroundColor)
        #else
        Color(uiColor: .secondarySystemBackground)
        #endif
    }
}

extension ItemColor {
    /// The sRGB components of a SwiftUI colour, falling back to white
    /// if it can't be expressed in RGB at all.
    static func components(of color: Color) -> (red: Double, green: Double, blue: Double, opacity: Double) {
        #if canImport(AppKit)
        // `NSColor` can be created in color spaces (e.g. catalog colors)
        // that don't respond to component accessors directly, so convert
        // to deviceRGB first.
        let base = NSColor(color).usingColorSpace(.deviceRGB) ?? NSColor.white
        return (Double(base.redComponent), Double(base.greenComponent),
                Double(base.blueComponent), Double(base.alphaComponent))
        #else
        var red: CGFloat = 1, green: CGFloat = 1, blue: CGFloat = 1, alpha: CGFloat = 1
        guard UIColor(color).getRed(&red, green: &green, blue: &blue, alpha: &alpha) else { return (1, 1, 1, 1) }
        return (Double(red), Double(green), Double(blue), Double(alpha))
        #endif
    }
}

enum PlatformFonts {
    /// The installed font families, sorted, for the Text tab's picker.
    static var availableFamilies: [String] {
        #if canImport(AppKit)
        NSFontManager.shared.availableFontFamilies.sorted()
        #else
        UIFont.familyNames.sorted()
        #endif
    }

    /// The concrete font for a label: `family` at `weight` (and italic
    /// if asked), or the system font when no family was chosen or the
    /// family can't supply it.
    static func font(family: String?, weight: TextWeight, italic: Bool, size: CGFloat) -> PlatformFont {
        #if canImport(AppKit)
        var font: NSFont
        if let family {
            let traits: NSFontTraitMask = italic ? .italicFontMask : []
            font = NSFontManager.shared.font(withFamily: family,
                                             traits: traits,
                                             weight: weight.fontManagerWeight,
                                             size: size)
                ?? NSFont(name: family, size: size)
                ?? NSFont.systemFont(ofSize: size, weight: weight.platformWeight)
        } else {
            font = NSFont.systemFont(ofSize: size, weight: weight.platformWeight)
            if italic {
                font = NSFontManager.shared.convert(font, toHaveTrait: .italicFontMask)
            }
        }
        return font
        #else
        var descriptor: UIFontDescriptor
        if let family {
            descriptor = UIFontDescriptor(fontAttributes: [
                .family: family,
                .traits: [UIFontDescriptor.TraitKey.weight: weight.platformWeight]
            ])
        } else {
            descriptor = UIFont.systemFont(ofSize: size, weight: weight.platformWeight).fontDescriptor
        }
        if italic, let slanted = descriptor.withSymbolicTraits(descriptor.symbolicTraits.union(.traitItalic)) {
            descriptor = slanted
        }
        return UIFont(descriptor: descriptor, size: size)
        #endif
    }

    /// `font` at a different point size.
    static func resized(_ font: PlatformFont, to size: CGFloat) -> PlatformFont {
        #if canImport(AppKit)
        NSFont(descriptor: font.fontDescriptor, size: size) ?? font
        #else
        UIFont(descriptor: font.fontDescriptor, size: size)
        #endif
    }
}

/// The resize cursor shown over a column or pane divider. The Mac has a
/// cursor to change; on iPad the pointer (when there is one) is left alone.
enum PlatformCursor {
    static func pushResizeLeftRight() {
        #if canImport(AppKit)
        NSCursor.resizeLeftRight.push()
        #endif
    }

    static func pushResizeUpDown() {
        #if canImport(AppKit)
        NSCursor.resizeUpDown.push()
        #endif
    }

    static func pop() {
        #if canImport(AppKit)
        NSCursor.pop()
        #endif
    }
}

/// The general pasteboard, reduced to what the app actually does with
/// it: put one item on it carrying several representations of the same
/// thing, and read one representation back.
enum PlatformPasteboard {
    /// Replaces the pasteboard's contents with a single item holding
    /// `representations`, keyed by type identifier (a UTI, or a MIME
    /// type such as `image/svg+xml` that some cross-platform apps look
    /// for literally).
    static func write(_ representations: [(type: String, data: Data)]) {
        #if canImport(AppKit)
        let item = NSPasteboardItem()
        for representation in representations {
            item.setData(representation.data, forType: NSPasteboard.PasteboardType(representation.type))
        }
        let pasteboard = NSPasteboard.general
        pasteboard.clearContents()
        pasteboard.writeObjects([item])
        #else
        var item: [String: Any] = [:]
        for representation in representations {
            item[representation.type] = representation.data
        }
        UIPasteboard.general.setItems([item])
        #endif
    }

    /// Every item's data of `type`, in pasteboard order.
    static func data(ofType type: String) -> [Data] {
        #if canImport(AppKit)
        (NSPasteboard.general.pasteboardItems ?? []).compactMap {
            $0.data(forType: NSPasteboard.PasteboardType(type))
        }
        #else
        (UIPasteboard.general.data(forPasteboardType: type, inItemSet: nil) ?? []).compactMap { $0 as? Data }
        #endif
    }
}

enum PlatformKeyboard {
    /// Whether Shift is held right now, for Shift-click adding to a
    /// selection. The Mac asks the event system. The iPad has no such
    /// global to read, and without a hardware keyboard there is no Shift
    /// at all, so it always answers no; touch needs its own way to add
    /// to a selection instead (see docs/spec/ipad.md).
    static var isShiftDown: Bool {
        #if canImport(AppKit)
        NSEvent.modifierFlags.contains(.shift)
        #else
        false
        #endif
    }

    /// Puts the insertion point after the text in whichever field has
    /// keyboard focus, undoing the select-all AppKit gives a field as it
    /// takes focus.
    static func moveCursorToEndOfFocusedField() {
        #if canImport(AppKit)
        guard let text = NSApp.keyWindow?.firstResponder as? NSText else { return }
        text.selectedRange = NSRange(location: (text.string as NSString).length, length: 0)
        #endif
    }

    /// Selects all the text in whichever field has keyboard focus.
    static func selectAllInFocusedField() {
        #if canImport(AppKit)
        (NSApp.keyWindow?.firstResponder as? NSText)?.selectAll(nil)
        #else
        UIApplication.shared.sendAction(#selector(UIResponder.selectAll(_:)), to: nil, from: nil, for: nil)
        #endif
    }
}

extension View {
    /// Runs `action` when Escape is pressed while this view has focus:
    /// the Mac's exit command, and on iPad a hardware keyboard's Escape.
    func onEscape(perform action: @escaping () -> Void) -> some View {
        #if os(macOS)
        onExitCommand(perform: action)
        #else
        onKeyPress(.escape) {
            action()
            return .handled
        }
        #endif
    }
}

extension View {
    /// Runs `action` for the Delete key: the Mac's delete command, and on
    /// iPad a hardware keyboard's Delete or Backspace. Touch-only use
    /// needs an on-screen Delete as well (see docs/spec/ipad.md).
    func onDeleteKey(perform action: @escaping () -> Void) -> some View {
        #if os(macOS)
        onDeleteCommand(perform: action)
        #else
        onKeyPress(keys: [.delete, .deleteForward], phases: .down) { _ in
            action()
            return .handled
        }
        #endif
    }
}
