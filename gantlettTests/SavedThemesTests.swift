import Foundation
import Testing
@testable import gantlett

/// Saved themes (v0.61): the machine's library, theme files, and the
/// assistant. The port's saved-theme tests pin the same cases.
@MainActor
struct SavedThemesTests {
    /// A library in a folder of its own, removed afterwards.
    private func withLibrary(_ body: (ThemeLibrary, URL) throws -> Void) throws {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent("themes-\(UUID().uuidString)")
        defer { try? FileManager.default.removeItem(at: folder) }
        try body(ThemeLibrary(directory: folder.appendingPathComponent("Themes")), folder)
    }

    private var adjustedPresentation: ChartTheme {
        var theme = ChartTheme.presentation
        theme.textScale = 1.3
        theme.isModified = true
        return theme
    }

    @Test func aThemeFileRoundTrips() throws {
        try withLibrary { _, folder in
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let url = folder.appendingPathComponent("a.gantlett-theme")
            try ThemeLibrary.export(adjustedPresentation, to: url)
            var read = try ThemeFile.decode(Data(contentsOf: url))
            #expect(read.savedID != nil)
            read.savedID = nil
            #expect(read == adjustedPresentation)
        }
        #expect(throws: ThemeFile.ReadError.newerVersion) {
            try ThemeFile.decode(Data(#"{"gantlettTheme":2,"theme":{}}"#.utf8))
        }
        #expect(throws: ThemeFile.ReadError.notATheme) {
            try ThemeFile.decode(Data(#"{"name":"x"}"#.utf8))
        }
        #expect(ThemeFile.ReadError.newerVersion.errorDescription == "This theme was saved by a newer version of Gantlett.")
        #expect(ThemeFile.ReadError.notATheme.errorDescription == "This isn't a Gantlett theme file.")
    }

    /// Saving under a name in use replaces that theme, keeping its identity;
    /// a built-in's name is refused; names sort ignoring case.
    @Test func savingRenamingAndRemoving() throws {
        try withLibrary { library, _ in
            let acme = try library.save(adjustedPresentation, as: "Acme house style")
            #expect(library.themes().count == 1)
            let saved = try #require(library.themes().first)
            #expect(saved.name == "Acme house style" && !saved.isModified && saved.savedID != nil)
            #expect(saved.baseID == "presentation" && saved.textScale == 1.3)
            #expect(saved == acme)

            let replaced = try library.save(ChartTheme.blueprint, as: "ACME HOUSE STYLE")
            #expect(library.themes().count == 1)
            #expect(replaced.savedID == acme.savedID)
            #expect(library.themes().first?.baseID == "blueprint" && library.themes().first?.name == "ACME HOUSE STYLE")

            #expect(throws: ThemeLibrary.SaveError.builtInName("Classic")) { try library.save(.monochrome, as: "classic") }
            #expect(throws: ThemeLibrary.SaveError.emptyName) { try library.save(.monochrome, as: "  ") }

            let beta = try library.save(.monochrome, as: "Beta")
            #expect(library.themes().map(\.name) == ["ACME HOUSE STYLE", "Beta"])
            let betaID = try #require(beta.savedID)
            #expect(throws: ThemeLibrary.SaveError.nameInUse("ACME HOUSE STYLE")) { try library.rename(betaID, to: "acme house style") }
            try library.rename(betaID, to: "Gamma")
            #expect(library.themes().map(\.name) == ["ACME HOUSE STYLE", "Gamma"])
            try library.remove(betaID)
            #expect(library.themes().map(\.name) == ["ACME HOUSE STYLE"])
        }
    }

    /// Importing a file whose identity is saved replaces it; otherwise the
    /// theme is added, a name in use gaining " 2".
    @Test func importingReplacesOrAdds() throws {
        try withLibrary { library, folder in
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let acme = try library.save(adjustedPresentation, as: "ACME HOUSE STYLE")
            let file = folder.appendingPathComponent("acme.gantlett-theme")
            try ThemeLibrary.export(acme, to: file)
            var changed = acme
            changed.textScale = 0.8
            try library.save(changed, as: "ACME HOUSE STYLE")
            #expect(library.themes().first?.textScale == 0.8)

            try library.importFile(at: file)
            #expect(library.themes().count == 1)
            #expect(library.themes().first?.textScale == 1.3)

            var other = ChartTheme.blueprint
            other.name = "ACME HOUSE STYLE"
            other.savedID = UUID()
            let otherFile = folder.appendingPathComponent("other.gantlett-theme")
            try ThemeLibrary.export(other, to: otherFile)
            let added = try library.importFile(at: otherFile)
            #expect(added.name == "ACME HOUSE STYLE 2" && added.savedID == other.savedID)

            var unsaved = ChartTheme.monochrome
            unsaved.name = "Classic"
            let unsavedFile = folder.appendingPathComponent("classic.gantlett-theme")
            try ThemeFile.encode(unsaved).write(to: unsavedFile)
            let classic = try library.importFile(at: unsavedFile)
            #expect(classic.name == "Classic 2" && classic.savedID != nil)
            #expect(library.themes().count == 3)
        }
    }

    /// A chart keeps the saved theme it came from, and older files have none.
    @Test func aChartRemembersItsSavedTheme() throws {
        try withLibrary { library, _ in
            let acme = try library.save(adjustedPresentation, as: "Acme house style")
            var chart = ChartModel(projectStart: TestSupport.monday)
            chart.applyTheme(acme)
            #expect(chart.theme.savedID == acme.savedID && chart.theme.name == "Acme house style" && !chart.theme.isModified)
            let reopened = try ChartFileFormat.decode(ChartFileFormat.encode(ChartProject(chart: chart))).activeChart
            #expect(reopened.theme.savedID == acme.savedID)
            let old = try JSONDecoder().decode(ChartTheme.self, from: Data(#"{"baseID":"blueprint","name":"Blueprint"}"#.utf8))
            #expect(old.savedID == nil)
        }
    }

    /// The assistant chooses a saved theme by name and sees the library's names.
    @Test func theAssistantChoosesASavedTheme() throws {
        try withLibrary { library, _ in
            let acme = try library.save(adjustedPresentation, as: "Acme house style")
            let chart = ChartModel(projectStart: TestSupport.monday)
            let handles = ChartHandleTable(chart: chart)
            let batch = try JSONDecoder().decode(OperationBatch.self, from: Data(Fixtures.savedTheme.utf8))

            let applied = ChartOperationApplier.apply(batch.operations, to: chart, handles: handles, savedThemes: library.themes())
            #expect(applied.chart.theme.name == "Acme house style" && applied.chart.theme.savedID == acme.savedID)
            #expect(ChartSnapshotEncoder.encode(chart, savedThemes: library.themes().map(\.name)).json
                        .contains(#""savedThemes":["Acme house style"]"#))
            #expect(!ChartSnapshotEncoder.encode(chart).json.contains("savedThemes"))

            let without = ChartOperationApplier.apply(batch.operations, to: chart, handles: handles)
            #expect(without.chart.theme == chart.theme)
            let problem = try #require(without.report.problems.first)
            #expect(problem.contains("Colour-blind Safe") && !problem.contains("Acme"))

            let unknown = try JSONDecoder().decode(OperationBatch.self, from: Data(#"{"operations":[{"op":"setTheme","theme":"Zebra"}]}"#.utf8))
            let refused = ChartOperationApplier.apply(unknown.operations, to: chart, handles: handles, savedThemes: library.themes())
            #expect(refused.report.problems.first?.contains("Acme house style") == true)

            // A saved "Classic 2" is itself, not the built-in Classic.
            let classic2 = try library.save(.blueprint, as: "Classic 2")
            let pick = try JSONDecoder().decode(OperationBatch.self, from: Data(#"{"operations":[{"op":"setTheme","theme":"Classic 2"}]}"#.utf8))
            let picked = ChartOperationApplier.apply(pick.operations, to: chart, handles: handles, savedThemes: library.themes())
            #expect(picked.chart.theme.savedID == classic2.savedID)
        }
    }
}
