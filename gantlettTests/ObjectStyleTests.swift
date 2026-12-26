import Foundation
import Testing
@testable import gantlett

/// Copy Style and Paste Style: what travels, what stays, and what each
/// kind takes. The port's `objectStyle*` tests pin the same cases.
@MainActor
struct ObjectStyleTests {
    private func styled() -> GanttItem {
        var source = GanttItem(kind: .task, name: "Source", row: 0, startDay: 2, durationDays: 5)
        source.themeColor = .custom
        source.color = ItemColor(red: 0x12 / 255.0, green: 0x34 / 255.0, blue: 0x56 / 255.0, opacity: 0.5)
        source.fontName = "Georgia"
        source.fontSize = 15
        source.fontWeight = .bold
        source.isItalic = true
        source.textColor = ItemColor(hex: "FFEE00")
        source.lineSpacing = 1.4
        source.sizeScale = 1.3
        return source
    }

    /// The look travels; the content, place, and geometry don't. Each kind
    /// takes what it has: a text box no size multiplier.
    @Test func styleCarriesLookNotContent() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let milestone = GanttItem(kind: .milestone, name: "Launch", row: 1, startDay: 9, durationDays: 0)
        var box = GanttItem(kind: .textBox, name: "Note", row: 2, startDay: 0, durationDays: 4)
        box.heightRows = 2
        chart.items = [styled(), milestone, box]
        let style = ObjectStyle(of: chart.items[0])
        let changed = chart.pasteStyle(style, onto: [milestone.id, box.id])
        #expect(changed)

        let pastedMilestone = chart.named("Launch")
        #expect(pastedMilestone.themeColor == .custom)
        #expect(pastedMilestone.color == ItemColor(red: 0x12 / 255.0, green: 0x34 / 255.0, blue: 0x56 / 255.0, opacity: 0.5))
        #expect(pastedMilestone.fontName == "Georgia" && pastedMilestone.fontSize == 15 && pastedMilestone.fontWeight == .bold)
        #expect(pastedMilestone.isItalic && pastedMilestone.textColor == ItemColor(hex: "FFEE00"))
        #expect(pastedMilestone.sizeScale == 1.3)
        #expect(pastedMilestone.startDay == 9 && pastedMilestone.row == 1)

        let pastedBox = chart.named("Note")
        #expect(pastedBox.sizeScale == 1)
        #expect(pastedBox.heightRows == 2)
        #expect(pastedBox.lineSpacing == 1.4)

        // Pasting the same again changes nothing.
        let again = chart.pasteStyle(style, onto: [milestone.id, box.id])
        #expect(!again)
    }

    /// A palette colour pastes as the slot, so it takes the destination
    /// chart's theme.
    @Test func aPaletteColourFollowsTheDestinationTheme() {
        var source = GanttItem(kind: .task, name: "Source", row: 0, startDay: 0, durationDays: 3)
        source.themeColor = .palette(2)
        let style = ObjectStyle(of: source)

        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.applyTheme(.blueprint)
        chart.items = [GanttItem(kind: .task, name: "Target", row: 0, startDay: 0, durationDays: 3)]
        chart.pasteStyle(style, onto: [chart.items[0].id])
        #expect(chart.items[0].themeColor == .palette(2))
        #expect(chart.items[0].color.matchesRGB(ChartTheme.blueprint.palette[2]))
    }

    /// An arrow's line weight goes only to another arrow, and a callout's
    /// alignment only to a shape that has one.
    @Test func kindSpecificPartsGoOnlyWhereTheyApply() {
        var arrow = GanttItem(kind: .arrow, name: "A", row: 0, startDay: 0, durationDays: 3)
        arrow.lineWeight = 5
        var callout = GanttItem(kind: .callout, name: "C", row: 1, startDay: 0, durationDays: 0)
        callout.horizontalTextAlign = .leading
        callout.verticalTextAlign = .top

        var target = GanttItem(kind: .arrow, name: "B", row: 2, startDay: 0, durationDays: 3)
        ObjectStyle(of: arrow).apply(to: &target)
        #expect(target.lineWeight == 5)
        var task = GanttItem(kind: .task, name: "T", row: 3, startDay: 0, durationDays: 3)
        ObjectStyle(of: arrow).apply(to: &task)
        #expect(task.lineWeight == 2)

        var box = GanttItem(kind: .textBox, name: "Box", row: 4, startDay: 0, durationDays: 3)
        ObjectStyle(of: callout).apply(to: &box)
        #expect(box.horizontalTextAlign == .leading && box.verticalTextAlign == .top)
        ObjectStyle(of: callout).apply(to: &task)
        #expect(task.horizontalTextAlign == .center)
    }
}
