import Foundation
import Testing
@testable import gantlett

/// The design review the assistant is handed (see `DesignReview`). The
/// port's `designReview*` tests pin the same cases on the same chart.
@MainActor
struct DesignReviewTests {
    /// One of everything the review looks for.
    private func untidy() -> ChartModel {
        var chart = ChartModel(projectStart: TestSupport.monday)
        func task(_ name: String, row: Int, start: Double, days: Double) -> GanttItem {
            GanttItem(kind: .task, name: name, row: row, startDay: start, durationDays: days)
        }
        // A one-day task whose name goes beside it, straight into the next bar.
        let rig = task("Commission the second test rig", row: 1, start: 14, days: 1)
        let other = task("Other", row: 1, start: 16, days: 5)
        // A name kept inside a bar far too short for it.
        var squeezed = task("Regression suite for the planner", row: 2, start: 0, days: 1)
        squeezed.labelPosition = .inside
        // Two bars on top of each other.
        let first = task("First", row: 4, start: 0, days: 5)
        let second = task("Second", row: 4, start: 2, days: 5)
        // Three custom colours: one a hair off palette3, two not near anything.
        let palette = chart.theme.palette
        var nearly = task("Nearly", row: 5, start: 0, days: 10)
        nearly.themeColor = .custom
        nearly.color = ItemColor(red: palette[2].red, green: min(1, palette[2].green + 0.02), blue: palette[2].blue, opacity: 1)
        nearly.fontName = "Georgia"
        var navy = task("Navy", row: 6, start: 0, days: 10)
        navy.themeColor = .custom
        navy.color = ItemColor(hex: "123456")
        navy.fontName = "Courier New"
        var magenta = task("Magenta", row: 7, start: 0, days: 10)
        magenta.themeColor = .custom
        magenta.color = ItemColor(hex: "FF00FF")
        // A note a long way from everything, below twelve empty rows.
        let note = GanttItem(kind: .text, name: "Stray note", row: 20, startDay: 60, durationDays: 3)
        chart.items = [rig, other, squeezed, first, second, nearly, navy, magenta, note]
        return chart
    }

    private func finding(_ kind: DesignReview.Kind, in review: DesignReview) -> [DesignReview.Finding] {
        review.findings.filter { $0.kind == kind }
    }

    private func names(_ finding: DesignReview.Finding, in chart: ChartModel) -> [String] {
        finding.itemIDs.compactMap { chart.item(withID: $0)?.name }
    }

    @Test func theReviewFindsEachKindOfProblem() throws {
        let chart = untidy()
        let review = DesignReview(chart: chart)

        let collision = try #require(finding(.labelCollision, in: review).first)
        #expect(names(collision, in: chart) == ["Commission the second test rig", "Other"])
        #expect(finding(.labelTruncated, in: review).map { names($0, in: chart) } == [["Regression suite for the planner"]])

        let offPalette = finding(.offPalette, in: review)
        #expect(offPalette.count == 3)
        #expect(offPalette[0].detail.contains("almost exactly palette3"))
        #expect(offPalette[0].fix == "updateItem color palette3, so it follows the theme")
        #expect(offPalette[1].detail.hasPrefix("#123456"))
        #expect(finding(.manyCustomColours, in: review).first.map { names($0, in: chart) } == ["Nearly", "Navy", "Magenta"])

        #expect(finding(.unanchored, in: review).map { names($0, in: chart) } == [["Stray note"]])
        #expect(finding(.overlappingBars, in: review).map { names($0, in: chart) } == [["First", "Second"]])
        let gap = try #require(finding(.emptyRows, in: review).first)
        #expect(gap.detail.hasPrefix("12 empty rows, 8–19") && gap.fix == "removeEmptyRows")
        #expect(finding(.tooManyFonts, in: review).first.map { names($0, in: chart) } == ["Nearly", "Navy"])

        // Kinds come in a fixed order, so the same chart always reads the same.
        let kinds = review.findings.map(\.kind)
        #expect(kinds == kinds.sorted { DesignReview.Kind.allCases.firstIndex(of: $0)! < DesignReview.Kind.allCases.firstIndex(of: $1)! })
    }

    /// An anchored note is attached, however far away; a tidy chart has nothing to say.
    @Test func aTidyChartHasNoFindings() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        let build = GanttItem(kind: .task, name: "Build", row: 0, startDay: 0, durationDays: 10)
        var note = GanttItem(kind: .callout, name: "Owner: Priya", row: 1, startDay: 3, durationDays: 3)
        note.anchorItemID = build.id
        chart.items = [build, GanttItem(kind: .milestone, name: "Done", row: 1, startDay: 16, durationDays: 0), note]
        #expect(DesignReview(chart: chart).findings.isEmpty)
        #expect(!ChartSnapshotEncoder.encode(chart).json.contains("designReview"))
    }

    /// A very untidy chart lists 25 and counts the rest, the kinds taking
    /// turns so one kind can't crowd out another.
    @Test func theReviewIsCappedFairly() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        chart.items = (0..<30).flatMap { row in
            [GanttItem(kind: .task, name: "A\(row)", row: row, startDay: 0, durationDays: 5),
             GanttItem(kind: .task, name: "B\(row)", row: row, startDay: 2, durationDays: 5)]
        }
        chart.items.append(GanttItem(kind: .text, name: "Stray note", row: 29, startDay: 100, durationDays: 3))
        let review = DesignReview(chart: chart)
        #expect(review.findings.count == DesignReview.limit && review.omitted == 6)
        #expect(review.findings.filter { $0.kind == .overlappingBars }.count == 24)
        #expect(review.findings.filter { $0.kind == .unanchored }.count == 1)
    }

    /// Two labels running into each other are one finding, not two.
    @Test func aMutualCollisionIsReportedOnce() {
        var chart = ChartModel(projectStart: TestSupport.monday)
        var left = GanttItem(kind: .task, name: "Commission the second test rig", row: 0, startDay: 10, durationDays: 1)
        left.labelPosition = .beside
        var right = GanttItem(kind: .task, name: "Decommission the first test rig", row: 0, startDay: 20, durationDays: 1)
        right.labelPosition = .before
        chart.items = [left, right]
        let collisions = DesignReview(chart: chart).findings.filter { $0.kind == .labelCollision }
        #expect(collisions.count == 1)
    }

    /// The assistant sees the findings by handle; the on-device model doesn't.
    @Test func theAssistantSeesTheReview() {
        let chart = untidy()
        let json = ChartSnapshotEncoder.encode(chart).json
        #expect(json.contains(##""designReview":{"findings":["##))
        #expect(json.contains(##""items":["#4","#5"],"kind":"overlappingBars""##))
        #expect(!ChartSnapshotEncoder.encode(chart, includeDesignReview: false).json.contains("designReview"))
        #expect(AIPromptBuilder.chartGuide.contains("Design review: <chart_state>'s \"designReview\""))
    }
}
