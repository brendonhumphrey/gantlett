import Foundation
@testable import gantlett

/// Shared fixtures. The samples are read from the repository, located from this file's own
/// path, so the tests need no bundled resources.
enum TestSupport {
    static let repositoryRoot = URL(fileURLWithPath: #filePath)
        .deletingLastPathComponent().deletingLastPathComponent()
    static let sampleURL = repositoryRoot.appendingPathComponent("samples/Autonomous Vehicle Retrofit.gantt")

    /// A fixed Monday, so day offsets in the tests mean the same dates every run.
    static let monday = day(2026, 9, 21)

    static func day(_ year: Int, _ month: Int, _ day: Int) -> Date {
        Calendar.current.date(from: DateComponents(year: year, month: month, day: day))!
    }

    /// A fresh, empty folder, removed with the rest of the system's temporary files.
    static func temporaryDirectory() throws -> URL {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("gantlettTests-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        return url
    }

    static func sample() throws -> ChartProject {
        try ChartFileFormat.decode(Data(contentsOf: sampleURL))
    }
}

extension ChartModel {
    /// The one item with this name; a test that asks for a missing or repeated name fails.
    func named(_ name: String) -> GanttItem {
        let matches = items.filter { $0.name == name }
        precondition(matches.count == 1, "expected one item named \(name), found \(matches.count)")
        return matches[0]
    }
}
