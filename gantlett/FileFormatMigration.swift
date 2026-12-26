import Foundation

/// Versioning for a document's on-disk JSON schema (a `ChartProject`
/// since version 2; a single flat `ChartModel` before that), so a newer build
/// of Gantlett can always open a file saved by an older one, and an
/// older build fails clearly instead of silently misreading a newer
/// file.
///
/// Every file this app writes carries a top-level `formatVersion` key
/// alongside the project's own top-level keys (see `VersionedProject`
/// below). A file with no such key predates
/// versioning entirely — every file ever shipped before this existed —
/// and is treated as version 0; version 1's schema is identical to it,
/// so that gap needs no actual migration, just the stamp going forward.
///
/// When a future change to `ChartModel` isn't already handled by a
/// `decodeIfPresent` default inside its own `Codable` conformance (see
/// `Dependency.init(from:)` in ChartModel.swift for an example that
/// doesn't need a migration at all), bump `currentVersion` and add the
/// transformation the new version needs to `migrations`, keyed by the
/// version it upgrades a file *into*. Keep every old entry forever —
/// that's what lets a file saved years ago still open today. Saving
/// always rewrites the file stamped with `currentVersion` (see
/// `GanttDocument`), so a given migration only ever runs once per file,
/// the next time it's opened after being saved by an older build.
nonisolated enum ChartFileFormat {
    static let currentVersion = 2

    /// One entry per format change, keyed by the version it upgrades a
    /// file *to*. Each closure receives the raw decoded JSON object at
    /// the version just below its key and returns the equivalent object
    /// at its key's version — e.g. renaming a key, restructuring a
    /// value, or filling in a default for something that used to be
    /// required.
    private static let migrations: [Int: @Sendable ([String: Any]) -> [String: Any]] = [
        // Version 2 introduced tabs: a document became a `ChartProject`
        // holding a list of named charts, where before it *was* one chart,
        // its keys at the top level of the file. Such a file becomes a
        // project whose one tab holds that chart unchanged, named the
        // way a project's first tab is named by default. `activeSheetID`
        // is left out: decoding falls back to the first tab without it.
        2: { json in
            var chart = json
            chart.removeValue(forKey: "formatVersion")
            let sheet: [String: Any] = [
                "id": UUID().uuidString,
                "name": "\(ChartProject.defaultSheetBaseName) 1",
                "chart": chart
            ]
            return ["sheets": [sheet]]
        }
    ]

    /// Reads just the `formatVersion` key, ignoring everything else, so
    /// checking a file's version never fails even if the rest of its
    /// shape has changed.
    nonisolated private struct VersionPeek: Decodable {
        var formatVersion: Int?
    }

    nonisolated struct UnsupportedFormatVersion: LocalizedError {
        let fileVersion: Int
        let supportedVersion: Int

        var errorDescription: String? {
            "This file was saved by a newer version of Gantlett (format \(fileVersion)) and can't be opened by this version (format \(supportedVersion)). Please update Gantlett and try again."
        }
    }

    static func decode(_ data: Data) throws -> ChartProject {
        let decoder = JSONDecoder()
        decoder.dateDecodingStrategy = .iso8601

        let version = try decoder.decode(VersionPeek.self, from: data).formatVersion ?? 0
        guard version <= currentVersion else {
            throw UnsupportedFormatVersion(fileVersion: version, supportedVersion: currentVersion)
        }
        guard version < currentVersion else {
            return resolvingColors(try decoder.decode(ChartProject.self, from: data))
        }

        guard var json = try JSONSerialization.jsonObject(with: data) as? [String: Any] else {
            throw CocoaError(.fileReadCorruptFile)
        }
        for target in (version + 1)...currentVersion {
            if let migration = migrations[target] {
                json = migration(json)
            }
        }
        let migratedData = try JSONSerialization.data(withJSONObject: json)
        return resolvingColors(try decoder.decode(ChartProject.self, from: migratedData))
    }

    /// Every tab's colours as its theme and colour rule give them today, so
    /// a chart coloured by status shows today's status on opening, and an
    /// older file shows its theme's colours before its first edit.
    private static func resolvingColors(_ project: ChartProject) -> ChartProject {
        var resolved = project
        for sheet in project.sheets {
            var chart = sheet.chart
            // A task with resources saved before working days (v0.66) reads
            // its duration as working days, its span and anything linked
            // after it settling to match as the file opens. One starting on a
            // day nobody on it works (v0.68) moves on to the next that is.
            let startsOnDayOff = chart.items.contains { item in
                guard item.countsWorkingDays,
                      let next = chart.firstWorkedDay(for: item, onOrAfter: Int(item.startDay.rounded(.down))) else { return false }
                return Double(next) > item.startDay
            }
            if startsOnDayOff || chart.items.contains(where: { $0.isWorkingDayTask && $0.workDays == nil }) {
                chart.settleDerivedFields()
            }
            chart.resolveThemeColors()
            resolved.setChart(chart, forSheet: sheet.id)
        }
        return resolved
    }

    static func encode(_ project: ChartProject) throws -> Data {
        let encoder = JSONEncoder()
        encoder.dateEncodingStrategy = .iso8601
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        return try encoder.encode(VersionedProject(project: project))
    }
}

/// Merges `formatVersion` in as a sibling of the project's own
/// top-level keys, rather than nesting the project under a wrapper key,
/// so the version is always found in the same place whatever shape the
/// rest of the file has taken.
nonisolated private struct VersionedProject: Encodable {
    var project: ChartProject

    private enum CodingKeys: String, CodingKey { case formatVersion }

    func encode(to encoder: Encoder) throws {
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(ChartFileFormat.currentVersion, forKey: .formatVersion)
        try project.encode(to: encoder)
    }
}
