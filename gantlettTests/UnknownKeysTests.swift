import Foundation
import SwiftUI
import Testing
@testable import gantlett

/// A file keeps what this build doesn't know (`docs/spec/external-ids.md`), as the port's
/// `unknownKeysSurviveAtEveryLevel` pins there.
@MainActor
struct UnknownKeysTests {
    private static let a = "AAAAAAAA-0000-4000-8000-000000000001"
    private static let b = "AAAAAAAA-0000-4000-8000-000000000002"
    private static let later = "fromALaterBuild"
    /// Every shape of JSON, and a number too long for a Double.
    private static let value: [String: Any] = [
        "id": NSNumber(value: Int64(9_007_199_254_740_993)), "share": 0.25, "on": true, "none": NSNull(), "list": [1, "two"],
    ]

    private static func item(_ id: String, row: Int) -> [String: Any] {
        ["id": id, "kind": "task", "name": "T\(row)", "row": row, "startDay": Double(row * 5), "durationDays": 5.0,
         "external": ["connection": b, "kind": "issue", "id": "4201"], later: value]
    }

    private static func file() throws -> Data {
        let chart: [String: Any] = [
            "projectStart": "2026-09-21T00:00:00Z", "projectEnd": "2026-12-21T00:00:00Z", "rowCount": 12,
            "items": [item(a, row: 0), item(b, row: 1)],
            "dependencies": [["id": "AAAAAAAA-0000-4000-8000-000000000003", "fromID": a, "toID": b,
                              "type": "finishToStart", later: value]],
            "resources": [["id": "AAAAAAAA-0000-4000-8000-000000000004", "name": "Ana", later: value]],
            "markers": [["id": "AAAAAAAA-0000-4000-8000-000000000005", "name": "Risk", later: value]],
            later: value,
        ]
        let root: [String: Any] = [
            "formatVersion": 2,
            "sheets": [["id": "AAAAAAAA-0000-4000-8000-000000000007", "name": "Plan", "chart": chart, later: value]],
            "connections": [["id": "AAAAAAAA-0000-4000-8000-000000000006", "kind": "somethingNew", later: value]],
            later: value,
        ]
        return try JSONSerialization.data(withJSONObject: root)
    }

    private static func json(_ project: ChartProject) throws -> [String: Any] {
        try #require(try JSONSerialization.jsonObject(with: ChartFileFormat.encode(project)) as? [String: Any])
    }

    private func expectKept(_ object: [String: Any]?, _ level: String, sourceLocation: SourceLocation = #_sourceLocation) {
        #expect(object?[Self.later] as? NSDictionary == Self.value as NSDictionary, "\(level)", sourceLocation: sourceLocation)
    }

    @Test func survivesASaveAtEveryLevel() throws {
        var project = try ChartFileFormat.decode(Self.file())
        // Even once what holds them has been edited.
        project.activeChart.items[0].name = "Renamed"
        project.activeChart.dependencies[0].type = .startToStart
        project.activeChart.resources[0].name = "Ben"
        project.activeChart.markers[0].name = "Doubt"
        project.renameSheet(id: project.activeSheetID, to: "Plan 2")

        let root = try Self.json(project)
        let sheet = try #require((root["sheets"] as? [[String: Any]])?.first)
        let chart = try #require(sheet["chart"] as? [String: Any])
        expectKept(root, "project")
        expectKept(sheet, "tab")
        expectKept(chart, "chart")
        for list in ["items", "dependencies", "resources", "markers"] {
            expectKept((chart[list] as? [[String: Any]])?.first, list)
        }
        expectKept((root["connections"] as? [[String: Any]])?.first, "connection")
        #expect(root["formatVersion"] as? Int == ChartFileFormat.currentVersion)
        #expect(sheet["name"] as? String == "Plan 2")
        #expect((chart["items"] as? [[String: Any]])?.first?["name"] as? String == "Renamed")
        #expect(try ChartFileFormat.decode(ChartFileFormat.encode(project)) == project)
    }

    /// One thing elsewhere, one object here.
    @Test func aDuplicatedTabStandsForNothingElsewhere() throws {
        var project = try ChartFileFormat.decode(Self.file())
        project.duplicateSheet(id: project.activeSheetID)
        #expect(project.sheets[0].chart.items[0].external?.id == "4201")
        #expect(project.activeChart.items.allSatisfy { $0.external == nil })
        #expect(project.activeChart.items[0].unknown.values[Self.later] != nil)
    }

    /// What's encoded by hand still writes everything: each property set to something other
    /// than its default comes back.
    @Test func everyPropertyOfAnItemIsSaved() throws {
        var item = GanttItem(kind: .box, name: "Everything", row: 3, startDay: 4, durationDays: 5)
        item.notes = "Notes"
        item.color = ItemColor(color: .red)
        item.themeColor = .custom
        item.phaseSlot = 2
        item.sizeScale = 1.5
        item.heightRows = 2
        item.widthPoints = 90
        item.rotation = 30
        item.horizontalTextAlign = .leading
        item.verticalTextAlign = .top
        item.fontName = "Georgia"
        item.fontSize = 15
        item.fontWeight = .bold
        item.isItalic = true
        item.isUnderlined = true
        item.isStruckThrough = true
        item.textColor = ItemColor(color: .green)
        item.lineSpacing = 1.4
        item.lineWeight = 4
        item.gradient = FillGradient(color: ItemColor(color: .blue), angle: 45)
        item.isFilled = false
        item.percentComplete = 40
        item.parentID = UUID()
        item.resourceIDs = [UUID()]
        item.allocatedHours = 12
        item.markers = [MarkerValue(markerID: UUID(), level: 1)]
        item.anchorItemID = UUID()
        item.anchorOffsetPoints = CGSize(width: 3, height: 4)
        item.calloutTailTip = CGSize(width: 5, height: 6)
        item.showsOnTimeline = true
        item.workDays = 3
        item.locked = true
        item.collapsed = true
        item.labelPosition = .before
        item.baselineStart = TestSupport.monday
        item.baselineFinish = TestSupport.day(2026, 9, 28)
        item.deadline = TestSupport.day(2026, 9, 30)
        item.recurrence = Recurrence(unit: .weeks, end: .times(3))
        item.external = ExternalReference(connection: UUID(), kind: "issue", id: "4201")

        let untouched = GanttItem(kind: .task, name: "", row: 0, startDay: 0, durationDays: 0)
        for (set, plain) in zip(Mirror(reflecting: item).children, Mirror(reflecting: untouched).children)
        where set.label != "unknown" {
            #expect("\(set.value)" != "\(plain.value)", "\(set.label ?? "") needs a value in this test")
        }
        #expect(try JSONDecoder().decode(GanttItem.self, from: JSONEncoder().encode(item)) == item)
    }

    @Test func theSampleIsUnchangedByASave() throws {
        let original = try TestSupport.sample()
        #expect(try ChartFileFormat.decode(ChartFileFormat.encode(original)) == original)
    }
}
