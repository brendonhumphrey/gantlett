import Foundation

// Templates: whole documents kept to start new charts from. See
// docs/spec/templates.md. A template is an ordinary `.gantt` file, so
// there's no format here, only where they live and what starting from one
// changes.

nonisolated extension ChartProject {
    /// A new chart from this template: every date moved by the same whole
    /// number of weeks, so the earliest tab's first day falls in the week of
    /// `date`, and the record of any earlier run left out.
    func newChart(inWeekOf date: Date) -> ChartProject {
        guard let earliest = sheets.map(\.chart.projectStart).min() else { return self }
        let calendar = Calendar.current
        let days = calendar.dateComponents([.day], from: Self.monday(of: earliest), to: Self.monday(of: date)).day ?? 0
        func moved(_ date: Date) -> Date { calendar.date(byAdding: .day, value: days, to: date) ?? date }

        var project = self
        for sheet in sheets {
            var chart = sheet.chart
            chart.projectStart = moved(chart.projectStart)
            chart.projectEnd = moved(chart.projectEnd)
            chart.page.fixedDate = chart.page.fixedDate.map(moved)
            for index in chart.items.indices {
                chart.items[index].deadline = chart.items[index].deadline.map(moved)
                if case .until(let date) = chart.items[index].recurrence?.end { chart.items[index].recurrence?.end = .until(moved(date)) }
            }
            project.setChart(chart, forSheet: sheet.id)
        }
        // After the move, so what it settles is settled round the holidays
        // and weekends where the plan now is.
        return project.withoutRecord()
    }

    /// The plan without the record of carrying it out: no progress,
    /// baseline, or leave, and standing for nothing elsewhere.
    func withoutRecord() -> ChartProject {
        var project = self
        project.connections = []
        // One this build couldn't read is kept among the unknown keys.
        _ = project.unknown.take("connections") { _ in true }
        for sheet in sheets {
            var chart = sheet.chart
            chart.baselineSetAt = nil
            chart.baselines = []
            chart.showsBaseline = false
            chart.filter = nil
            for index in chart.items.indices {
                chart.items[index].percentComplete = 0
                chart.items[index].baselineStart = nil
                chart.items[index].baselineFinish = nil
                chart.items[index].disconnect()
            }
            for index in chart.resources.indices {
                chart.resources[index].leave = []
                chart.resources[index].external = nil
                chart.resources[index].unknown.dropExternalReference()
            }
            chart.settleDerivedFields()
            project.setChart(chart, forSheet: sheet.id)
        }
        return project
    }

    private static func monday(of date: Date) -> Date {
        let calendar = Calendar.current
        let start = calendar.startOfDay(for: date)
        return calendar.date(byAdding: .day, value: -((calendar.component(.weekday, from: start) + 5) % 7), to: start) ?? start
    }
}

/// A template as the chooser shows it.
nonisolated struct ChartTemplate: Identifiable, Equatable, Sendable {
    var name: String
    var url: URL
    var isBuiltIn: Bool
    var project: ChartProject

    var id: URL { url }
}

/// The templates there are to start from: the ones built into the app, and
/// the machine's own, which are the `.gantt` files in `Gantlett/Templates` in
/// the platform's application data, or `GANTLETT_TEMPLATES_DIR` when set. A
/// template's name is its file's.
nonisolated struct TemplateLibrary: Sendable {
    let directory: URL

    static let fileExtension = "gantt"
    /// In the order the chooser shows them.
    static let builtInNames = ["Simple Project", "Product Launch", "Software Release", "Event", "Roadmap"]

    enum SaveError: LocalizedError, Equatable {
        case emptyName
        case builtInName(String)
        case nameInUse(String)
        case notFound

        var errorDescription: String? {
            switch self {
            case .emptyName: "A template needs a name."
            case .builtInName(let name): "“\(name)” is one of the built-in templates. Choose another name."
            case .nameInUse(let name): "There's already a template called “\(name)”."
            case .notFound: "That template is no longer there."
            }
        }
    }

    static var standard: TemplateLibrary {
        if let override = ProcessInfo.processInfo.environment["GANTLETT_TEMPLATES_DIR"], !override.isEmpty {
            return TemplateLibrary(directory: URL(fileURLWithPath: override, isDirectory: true))
        }
        let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory()).appendingPathComponent("Library/Application Support")
        return TemplateLibrary(directory: support.appendingPathComponent("Gantlett/Templates", isDirectory: true))
    }

    /// The built-in templates. Their dates are written against UTC, and read
    /// as the same days everywhere (see `SavedDays`).
    static func builtIn(in bundle: Bundle = .main) -> [ChartTemplate] {
        builtInNames.compactMap { name in
            guard let url = bundle.url(forResource: name, withExtension: fileExtension), let project = read(url) else { return nil }
            return ChartTemplate(name: name, url: url, isBuiltIn: true, project: project)
        }
    }

    /// The machine's own that read, in name order, ignoring case.
    func templates() -> [ChartTemplate] {
        files().compactMap { url in
            Self.read(url).map {
                ChartTemplate(name: Self.name(of: url), url: url, isBuiltIn: false, project: $0)
            }
        }
    }

    /// The template a name belongs to, ignoring case, whether or not it
    /// reads, since saving would replace its file all the same.
    func existingName(for name: String) -> String? {
        file(named: Self.fileName(for: name)).map(Self.name(of:))
    }

    /// Saves `project`, less the record of its run, under `name`, replacing
    /// a template already called that. Returns the name it was given.
    @discardableResult
    func save(_ project: ChartProject, as name: String) throws -> String {
        let name = try validated(name)
        let data = try ChartFileFormat.encode(project.withoutRecord())
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        let old = file(named: name)
        let url = self.url(for: name)
        try data.write(to: url, options: .atomic)
        // One replaced under another case is a second file where the disk
        // tells the two apart, and keeps its old name where it doesn't.
        if let old, old.lastPathComponent != url.lastPathComponent { try settle(old, as: url) }
        return name
    }

    func rename(_ name: String, to newName: String) throws {
        let newName = try validated(newName)
        guard let old = file(named: name) else { throw SaveError.notFound }
        if let clash = file(named: newName), clash != old { throw SaveError.nameInUse(Self.name(of: clash)) }
        let url = self.url(for: newName)
        guard old.lastPathComponent != url.lastPathComponent else { return }
        try FileManager.default.moveItem(at: old, to: url)
    }

    func remove(_ name: String) throws {
        guard let url = file(named: name) else { throw SaveError.notFound }
        try FileManager.default.removeItem(at: url)
    }

    /// `name` as a file can hold it.
    static func fileName(for name: String) -> String {
        var name = name.trimmingCharacters(in: .whitespacesAndNewlines)
            .replacingOccurrences(of: "/", with: "-").replacingOccurrences(of: ":", with: "-")
        if name.hasPrefix(".") { name = "-" + name.dropFirst() }
        return name
    }

    // MARK: - Private

    private static func read(_ url: URL) -> ChartProject? {
        (try? Data(contentsOf: url)).flatMap { try? ChartFileFormat.decode($0) }
    }

    private static func name(of url: URL) -> String { url.deletingPathExtension().lastPathComponent }

    private func url(for name: String) -> URL {
        directory.appendingPathComponent("\(name).\(Self.fileExtension)", isDirectory: false)
    }

    private func files() -> [URL] {
        ((try? FileManager.default.contentsOfDirectory(at: directory, includingPropertiesForKeys: nil, options: .skipsHiddenFiles)) ?? [])
            .filter { $0.pathExtension.lowercased() == Self.fileExtension }
            .sorted { Self.name(of: $0).localizedCaseInsensitiveCompare(Self.name(of: $1)) == .orderedAscending }
    }

    private func file(named name: String) -> URL? {
        files().first { Self.name(of: $0).caseInsensitiveCompare(name) == .orderedSame }
    }

    /// Leaves `url` as the one file where `old` and it are the same but for case.
    private func settle(_ old: URL, as url: URL) throws {
        let names = try FileManager.default.contentsOfDirectory(atPath: directory.path)
        if names.contains(old.lastPathComponent), names.contains(url.lastPathComponent) {
            try FileManager.default.removeItem(at: old)
        } else if names.contains(old.lastPathComponent) {
            try FileManager.default.moveItem(at: old, to: url)
        }
    }

    private func validated(_ name: String) throws -> String {
        let name = Self.fileName(for: name)
        guard !name.isEmpty else { throw SaveError.emptyName }
        if let builtIn = Self.builtInNames.first(where: { $0.caseInsensitiveCompare(name) == .orderedSame }) {
            throw SaveError.builtInName(builtIn)
        }
        return name
    }
}
