import Foundation

/// An object's look without its content, for Copy Style and Paste Style
/// (see docs/spec/ui-style.md): its fill, opacity, text style, size
/// multiplier, an arrow's line weight, and a box's outline, fill, and gradient.
/// The port's `model/ObjectStyle.h` carries the same fields.
nonisolated struct ObjectStyle: Equatable, Sendable {
    var kind: PrimitiveKind
    /// The fill as the object has it: a palette slot or its kind's theme
    /// colour, which a pasted object then follows too, or a custom colour.
    var themeColor: ThemeColor
    var color: ItemColor
    var opacity: Double
    var fontName: String?
    var fontSize: Double?
    var fontWeight: TextWeight?
    var isItalic: Bool
    var isUnderlined: Bool
    var isStruckThrough: Bool
    var textColor: ItemColor?
    var horizontalTextAlign: HorizontalTextAlign
    var verticalTextAlign: VerticalTextAlign
    var lineSpacing: Double
    var sizeScale: Double
    var lineWeight: Double
    var gradient: FillGradient?
    var isFilled: Bool
    var labelPosition: LabelPosition?

    init(of item: GanttItem) {
        kind = item.kind
        themeColor = item.themeColor
        color = item.color
        opacity = item.color.opacity
        fontName = item.fontName
        fontSize = item.fontSize
        fontWeight = item.fontWeight
        isItalic = item.isItalic
        isUnderlined = item.isUnderlined
        isStruckThrough = item.isStruckThrough
        textColor = item.textColor
        horizontalTextAlign = item.horizontalTextAlign
        verticalTextAlign = item.verticalTextAlign
        lineSpacing = item.lineSpacing
        sizeScale = item.sizeScale
        lineWeight = item.lineWeight
        gradient = item.gradient
        isFilled = item.isFilled
        labelPosition = item.labelPosition
    }

    /// The kinds whose height is a size multiplier rather than rows.
    static func usesSizeScale(_ kind: PrimitiveKind) -> Bool {
        kind == .task || kind == .milestone || kind == .summary || kind == .separator
    }

    /// Puts this style on `item`, as far as its kind has each part: the
    /// size multiplier only between kinds that have one, the line weight
    /// only from one arrow to another or one box to another, a gradient and
    /// whether it's filled only between boxes, the in-shape alignment only onto a callout or
    /// text box.
    func apply(to item: inout GanttItem) {
        item.themeColor = themeColor
        var fill = color
        fill.opacity = opacity
        item.color = fill
        item.fontName = fontName
        item.fontSize = fontSize
        item.fontWeight = fontWeight
        item.isItalic = isItalic
        item.isUnderlined = isUnderlined
        item.isStruckThrough = isStruckThrough
        item.textColor = textColor
        item.lineSpacing = lineSpacing
        if item.kind == .callout || item.kind == .textBox {
            item.horizontalTextAlign = horizontalTextAlign
            item.verticalTextAlign = verticalTextAlign
        }
        if Self.usesSizeScale(kind) && Self.usesSizeScale(item.kind) {
            item.sizeScale = sizeScale
        }
        if kind == .arrow && item.kind == .arrow {
            item.lineWeight = lineWeight
        }
        // Where the label goes is how a schedule item looks, not what it says.
        if kind.hasLabelPlacement && item.kind.hasLabelPlacement {
            item.labelPosition = labelPosition
        }
        if kind == .box && item.kind == .box {
            item.lineWeight = lineWeight
            item.gradient = gradient
            item.isFilled = isFilled
        }
    }
}

nonisolated extension ChartModel {
    /// Pastes `style` onto the items `ids`, then re-resolves colours, so a
    /// pasted palette slot or theme colour takes this chart's theme and rule.
    /// Returns whether anything changed.
    @discardableResult
    mutating func pasteStyle(_ style: ObjectStyle, onto ids: Set<UUID>) -> Bool {
        let before = items
        for index in items.indices where ids.contains(items[index].id) {
            style.apply(to: &items[index])
        }
        resolveThemeColors()
        return items != before
    }
}

/// The style Copy Style last took, app-wide rather than per document so it
/// carries between tabs and windows, and kept off the system clipboard so
/// it doesn't displace a copied object. Gone when the app quits.
@MainActor @Observable
final class StyleClipboard {
    static let shared = StyleClipboard()
    var style: ObjectStyle?
}
