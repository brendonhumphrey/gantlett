import SwiftUI

/// A file that's been read, waiting on the person's answer: update the
/// chart from it, if its rows are the chart's, or replace it.
struct PendingImport {
    var plan: ImportedPlan
    /// Nil for a picture.
    var url: URL?
    /// The tab it was read for.
    var sheet: UUID
    /// The earlier import an update would settle with, and what it would do.
    var update: (connection: UUID, result: FileImport.Result)?
    /// Whether the chart came from a file that could be updated from.
    private var cameFromFile: Bool

    var name: String { url?.lastPathComponent ?? "" }

    init(_ plan: ImportedPlan, from url: URL?, connection: Connection?, in project: ChartProject) {
        self.plan = plan
        self.url = url
        sheet = project.activeSheetID
        cameFromFile = connection != nil && url != nil
        if let connection, url != nil, !plan.keys.isEmpty {
            var trial = project
            update = (connection.id, FileImport.update(&trial, sheet: sheet, connection: connection.id, with: plan, fileName: name))
        }
    }

    var question: String {
        update == nil ? "Replace this chart with the imported file?" : "Update this chart from “\(name)”, or replace it?"
    }

    var message: String {
        let replacing = "Replacing removes everything on this tab’s chart, including any text, callouts, and other decorations, which the file can’t carry."
        guard let update else {
            let why = plan.source.keyProblem.flatMap { cameFromFile ? "The chart can’t be updated from this file. \($0) Every row needs an ID of its own.\n\n" : nil } ?? ""
            return why + replacing + " This can be undone with ⌘Z."
        }
        let doubt = update.result.looksDifferent
            ? "Most of this file’s rows aren’t the tasks that had the same IDs, so it may be a different plan.\n\n" : ""
        return doubt + "Updating keeps what you’ve done on the chart, except where the file has changed the same thing. "
            + FileImport.forecast(update.result) + "\n\n" + replacing + " Either can be undone with ⌘Z."
    }
}

/// Asks whether to update the chart from a file that's been read, or
/// replace it.
struct ImportQuestion: ViewModifier {
    @Binding var pending: PendingImport?
    var onUpdate: (PendingImport) -> Void
    var onReplace: (PendingImport) -> Void

    func body(content: Content) -> some View {
        content.confirmationDialog(pending?.question ?? "",
                                   isPresented: Binding(get: { pending != nil }, set: { if !$0 { pending = nil } }),
                                   presenting: pending) { pending in
            // The likelier first, which is the one Return presses.
            if let update = pending.update, !update.result.looksDifferent {
                Button("Update Chart") { onUpdate(pending) }
            }
            Button("Replace Chart", role: .destructive) { onReplace(pending) }
            if let update = pending.update, update.result.looksDifferent {
                Button("Update Anyway") { onUpdate(pending) }
            }
            Button("Cancel", role: .cancel) {}
        } message: { pending in
            Text(verbatim: pending.message)
        }
    }
}

/// What an import or update did, where that's worth saying.
struct ImportReport {
    enum Part: CaseIterable {
        case updated, added, overridden, missing

        func label(_ count: Int) -> String {
            switch self {
            case .updated: "\(count) updated"
            case .added: "\(count) added"
            case .overridden: count == 1 ? "1 change of yours replaced" : "\(count) changes of yours replaced"
            case .missing: "\(count) not in the file"
            }
        }
    }

    var sheet: UUID
    var name: String
    /// Nil after a first import, or a replacement.
    var result: FileImport.Result?
    var notes: [String] = []
    /// When the chart was last brought in line with the file, as of this
    /// report: another time, and it's been undone.
    var refreshed: Date?

    func isCurrent(in project: ChartProject) -> Bool {
        FileImport.connection(on: sheet, in: project)?.lastRefreshed == refreshed
    }

    init(_ pending: PendingImport, updated result: FileImport.Result) {
        sheet = pending.sheet
        name = pending.name
        self.result = result
        noteLeftOut(pending)
    }

    /// Nil when there's nothing the person wouldn't already know.
    init?(_ pending: PendingImport, isUpdatable: Bool) {
        sheet = pending.sheet
        name = pending.name
        noteLeftOut(pending)
        if pending.url != nil, !isUpdatable, let problem = pending.plan.source.keyProblem {
            notes.append("To update this chart from the file later, every row needs an ID of its own. \(problem)")
        }
        if notes.isEmpty { return nil }
    }

    private mutating func noteLeftOut(_ pending: PendingImport) {
        let names = pending.plan.source.leftOut
        guard !names.isEmpty else { return }
        let some = names.prefix(3).map { "“\($0)”" }.joined(separator: ", ") + (names.count > 3 ? "…" : "")
        notes.append((names.count == 1 ? "1 row was left out for having no dates: " : "\(names.count) rows were left out for having no dates: ") + some)
    }

    func items(in part: Part) -> [UUID] {
        guard let result else { return [] }
        return switch part {
        case .updated: result.updated
        case .added: result.added
        case .overridden: result.overrides.map(\.item)
        case .missing: result.missing
        }
    }
}

/// The strip between the tabs and the canvas after an import, as GitLab has
/// one after a refresh: each count selects its tasks.
struct ImportStrip: View {
    let report: ImportReport
    let chart: ChartModel?
    var onSelect: (Set<UUID>) -> Void
    var onClose: () -> Void

    private static let shownOverrides = 4

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack(spacing: 8) {
                Text(verbatim: report.name.isEmpty ? "Import:" : "\(report.name):").lineLimit(1).truncationMode(.middle)
                if report.result != nil, parts.isEmpty { Text("nothing has changed.") }
                ForEach(parts, id: \.self) { part in
                    Button { select(report.items(in: part)) } label: { Text(verbatim: part.label(report.items(in: part).count)).underline().fixedSize() }
                        .buttonStyle(.plain)
                        .foregroundStyle(.tint)
                        .help("Select these tasks")
                }
                if report.result == nil { Text("imported.") }
                Spacer()
                Button(action: onClose) { Image(systemName: "xmark") }
                    .buttonStyle(.borderless)
                    .help("Close")
                    .accessibilityLabel("Close")
            }
            if let chart, let overrides = report.result?.overrides {
                ForEach(overrides.prefix(Self.shownOverrides).indices, id: \.self) { index in
                    note(FileImport.text(of: overrides[index], in: chart))
                }
                if overrides.count > Self.shownOverrides {
                    let rest = overrides.dropFirst(Self.shownOverrides)
                    note("and \(rest.count) more").help(rest.map { FileImport.text(of: $0, in: chart) }.joined(separator: "\n"))
                }
            }
            ForEach(report.notes, id: \.self) { note($0) }
        }
        .font(.system(size: 12))
        .padding(.horizontal, 10)
        .padding(.vertical, 5)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(.background.secondary)
        .overlay(alignment: .bottom) { Divider() }
    }

    private func note(_ text: String) -> some View {
        Text(verbatim: text)
            .foregroundStyle(.secondary)
            .fixedSize(horizontal: false, vertical: true)
    }

    private var parts: [ImportReport.Part] { ImportReport.Part.allCases.filter { !report.items(in: $0).isEmpty } }

    private func select(_ ids: [UUID]) {
        // Any deleted since are gone.
        let here = Set(ids).intersection(chart?.items.map(\.id) ?? [])
        if !here.isEmpty { onSelect(here) }
    }
}
