import Foundation

// Saved themes (see "Saved themes" in docs/spec/themes.md): a machine's
// own themes, one file each, shared by the app and gantlett-mcp. The
// port's `model/ThemeLibrary` reads and writes the same files.

/// A theme file (`.gantlett-theme`): the theme written exactly as a chart
/// saves its theme, inside a small versioned wrapper.
nonisolated enum ThemeFile {
    static let fileExtension = "gantlett-theme"
    static let currentVersion = 1

    enum ReadError: LocalizedError, Equatable {
        case newerVersion
        case notATheme

        var errorDescription: String? {
            switch self {
            case .newerVersion: "This theme was saved by a newer version of Gantlett."
            case .notATheme: "This isn't a Gantlett theme file."
            }
        }
    }

    private struct Wrapper: Codable {
        var gantlettTheme: Int
        var theme: ChartTheme
    }

    private struct VersionProbe: Decodable {
        var gantlettTheme: Int?
        var theme: IgnoredValue?
    }

    private struct IgnoredValue: Decodable {
        init(from decoder: Decoder) throws {}
    }

    static func encode(_ theme: ChartTheme) throws -> Data {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        return try encoder.encode(Wrapper(gantlettTheme: currentVersion, theme: theme))
    }

    static func decode(_ data: Data) throws -> ChartTheme {
        guard let probe = try? JSONDecoder().decode(VersionProbe.self, from: data),
              let version = probe.gantlettTheme, probe.theme != nil else { throw ReadError.notATheme }
        guard version <= currentVersion else { throw ReadError.newerVersion }
        guard let wrapper = try? JSONDecoder().decode(Wrapper.self, from: data) else { throw ReadError.notATheme }
        return wrapper.theme
    }
}

/// The machine's saved themes: every theme file in one folder, which is
/// `Gantlett/Themes` in the platform's application data
/// (`~/Library/Application Support` on the Mac), or `GANTLETT_THEMES_DIR`
/// when set. A theme's identity is the `savedID` inside its file, never
/// the file's name.
nonisolated struct ThemeLibrary: Sendable {
    let directory: URL

    enum SaveError: LocalizedError, Equatable {
        case emptyName
        case builtInName(String)
        case nameInUse(String)
        case notFound

        var errorDescription: String? {
            switch self {
            case .emptyName: "A saved theme needs a name."
            case .builtInName(let name): "“\(name)” is one of the built-in themes. Choose another name."
            case .nameInUse(let name): "There's already a saved theme called “\(name)”."
            case .notFound: "That saved theme is no longer there."
            }
        }
    }

    init(directory: URL) {
        self.directory = directory
    }

    static var standard: ThemeLibrary {
        if let override = ProcessInfo.processInfo.environment["GANTLETT_THEMES_DIR"], !override.isEmpty {
            return ThemeLibrary(directory: URL(fileURLWithPath: override, isDirectory: true))
        }
        let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory()).appendingPathComponent("Library/Application Support")
        return ThemeLibrary(directory: support.appendingPathComponent("Gantlett/Themes", isDirectory: true))
    }

    /// Every saved theme that reads, in name order, ignoring case.
    func themes() -> [ChartTheme] {
        entries().map(\.theme).sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }

    func theme(withID id: UUID) -> ChartTheme? {
        entries().first { $0.theme.savedID == id }?.theme
    }

    /// A saved theme by name, ignoring case, as the assistant names one.
    func theme(named name: String) -> ChartTheme? {
        Self.theme(named: name, in: themes())
    }

    /// The saved theme `theme` was chosen from, when that saved theme has
    /// changed since: its look differs (the name, `isModified`, and
    /// identity aside). A chart that has adjusted its copy is offered it
    /// too, since updating would replace the adjustment.
    static func update(for theme: ChartTheme, in themes: [ChartTheme]) -> ChartTheme? {
        guard let id = theme.savedID, let saved = themes.first(where: { $0.savedID == id }) else { return nil }
        func look(_ theme: ChartTheme) -> ChartTheme {
            var look = theme
            look.name = ""
            look.isModified = false
            look.savedID = nil
            return look
        }
        return look(saved) == look(theme) ? nil : saved
    }

    static func theme(named name: String, in themes: [ChartTheme]) -> ChartTheme? {
        let key = name.trimmingCharacters(in: .whitespaces)
        return themes.first { $0.name.caseInsensitiveCompare(key) == .orderedSame }
    }

    /// Saves `theme` under `name`: replacing the saved theme already called
    /// that (keeping its identity), or as a new one. Returns what was saved,
    /// which is what the chart's theme becomes.
    @discardableResult
    func save(_ theme: ChartTheme, as name: String) throws -> ChartTheme {
        let name = try validated(name)
        var saved = theme
        saved.name = name
        saved.isModified = false
        saved.savedID = Self.theme(named: name, in: themes())?.savedID ?? UUID()
        try write(saved)
        return saved
    }

    func rename(_ id: UUID, to name: String) throws {
        let name = try validated(name, allowing: id)
        guard var theme = theme(withID: id) else { throw SaveError.notFound }
        theme.name = name
        try write(theme)
    }

    func remove(_ id: UUID) throws {
        for entry in entries() where entry.theme.savedID == id {
            try FileManager.default.removeItem(at: entry.url)
        }
    }

    /// Adds a theme file to the library without applying it: one whose
    /// identity is already saved replaces that theme (an updated house
    /// style), and a name already in use gains " 2".
    @discardableResult
    func importFile(at url: URL) throws -> ChartTheme {
        var theme = try ThemeFile.decode(Data(contentsOf: url))
        theme.isModified = false
        let existing = themes()
        if let id = theme.savedID, existing.contains(where: { $0.savedID == id }) {
            // Replacing: keep the file's name unless another saved theme has it.
            theme.name = uniqueName(theme.name, among: existing.filter { $0.savedID != id })
        } else {
            if theme.savedID == nil || existing.contains(where: { $0.savedID == theme.savedID }) { theme.savedID = UUID() }
            theme.name = uniqueName(theme.name, among: existing)
        }
        try write(theme)
        return theme
    }

    /// Writes a theme file, giving a theme that has never been saved an identity.
    static func export(_ theme: ChartTheme, to url: URL) throws {
        var theme = theme
        if theme.savedID == nil { theme.savedID = UUID() }
        try ThemeFile.encode(theme).write(to: url, options: .atomic)
    }

    // MARK: - Private

    private struct Entry {
        var url: URL
        var theme: ChartTheme
    }

    private func entries() -> [Entry] {
        let urls = (try? FileManager.default.contentsOfDirectory(at: directory, includingPropertiesForKeys: nil)) ?? []
        return urls.filter { $0.pathExtension == ThemeFile.fileExtension }.compactMap { url in
            guard let data = try? Data(contentsOf: url), let theme = try? ThemeFile.decode(data),
                  theme.savedID != nil else { return nil }
            return Entry(url: url, theme: theme)
        }
    }

    private func write(_ theme: ChartTheme) throws {
        guard let id = theme.savedID else { return }
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        let url = directory.appendingPathComponent(id.uuidString.lowercased()).appendingPathExtension(ThemeFile.fileExtension)
        // A file holding this identity under another name goes, so one theme is one file.
        for entry in entries() where entry.theme.savedID == id && entry.url.standardizedFileURL != url.standardizedFileURL {
            try? FileManager.default.removeItem(at: entry.url)
        }
        try ThemeFile.encode(theme).write(to: url, options: .atomic)
    }

    private func validated(_ name: String, allowing id: UUID? = nil) throws -> String {
        let name = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty else { throw SaveError.emptyName }
        if let builtIn = ChartTheme.builtIn.first(where: { $0.name.caseInsensitiveCompare(name) == .orderedSame }) {
            throw SaveError.builtInName(builtIn.name)
        }
        if let id, let clash = Self.theme(named: name, in: themes()), clash.savedID != id {
            throw SaveError.nameInUse(clash.name)
        }
        return name
    }

    /// `name`, or "name 2", "name 3"… until it clashes with neither a
    /// built-in nor one of `themes`.
    private func uniqueName(_ name: String, among themes: [ChartTheme]) -> String {
        func taken(_ candidate: String) -> Bool {
            ChartTheme.builtIn.contains { $0.name.caseInsensitiveCompare(candidate) == .orderedSame }
                || Self.theme(named: candidate, in: themes) != nil
        }
        let base = name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty ? "Theme" : name
        guard taken(base) else { return base }
        var number = 2
        while taken("\(base) \(number)") { number += 1 }
        return "\(base) \(number)"
    }
}
