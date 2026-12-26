import SwiftUI
import UniformTypeIdentifiers

/// The strip of tabs above the canvas, one per chart in the document —
/// Numbers' sheet tabs, which is the closest thing Apple's own apps have
/// to several independent canvases in one file. A "+" at the leading end
/// adds a chart; clicking a tab brings it to the front; double-clicking
/// renames it in place; dragging reorders; and a tab's context menu
/// offers Rename, Duplicate, and Delete.
///
/// Holds no document state of its own: every change is reported through
/// a callback so `ContentView` can land it as one undoable step.
struct ChartTabBar: View {
    let project: ChartProject
    var onSelect: (UUID) -> Void
    var onAdd: () -> Void
    var onRename: (UUID, String) -> Void
    var onDuplicate: (UUID) -> Void
    var onDelete: (UUID) -> Void
    var onMove: (UUID, Int) -> Void
    /// Refreshes a tab from GitLab, or nil for one with nothing to refresh.
    var refresher: (UUID) -> (() -> Void)? = { _ in nil }

    /// The tab whose name is being edited in place, if any.
    @State private var renamingID: UUID?
    @State private var draftName = ""
    @FocusState private var renameFieldFocused: Bool
    /// The tab a dragged tab is currently hovering over, which is where
    /// it will land — outlined so the drop point is visible before release.
    @State private var dropTargetID: UUID?

    static let height: CGFloat = 30

    var body: some View {
        HStack(spacing: 0) {
            Button(action: onAdd) {
                Image(systemName: "plus")
                    .frame(width: 26, height: 22)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.borderless)
            .help("Add Chart")
            .accessibilityIdentifier("addChartTab")
            Divider().frame(height: 16).padding(.horizontal, 4)
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 2) {
                    ForEach(project.sheets) { sheet in
                        tab(for: sheet)
                    }
                }
                .padding(.vertical, 3)
            }
        }
        .padding(.horizontal, 6)
        .frame(height: Self.height)
        .background(.background.secondary)
        .overlay(alignment: .bottom) { Divider() }
    }

    @ViewBuilder
    private func tab(for sheet: ChartSheet) -> some View {
        let isActive = sheet.id == project.activeSheetID
        Group {
            if renamingID == sheet.id {
                TextField("", text: $draftName)
                    .textFieldStyle(.plain)
                    .focused($renameFieldFocused)
                    .frame(minWidth: 60, maxWidth: 180)
                    .fixedSize()
                    .onSubmit { commitRename() }
                    .onEscape { renamingID = nil }
                    .onChange(of: renameFieldFocused) { _, focused in
                        if !focused { commitRename() }
                    }
            } else {
                Text(sheet.name)
                    .lineLimit(1)
            }
        }
        .font(.system(size: 12, weight: isActive ? .semibold : .regular))
        .foregroundStyle(isActive ? .primary : .secondary)
        .padding(.horizontal, 12)
        .frame(height: 24)
        .background {
            RoundedRectangle(cornerRadius: 6)
                .fill(isActive ? Color.pageBackground : Color.clear)
                .shadow(color: .black.opacity(isActive ? 0.15 : 0), radius: 1, y: 0.5)
        }
        .overlay {
            if dropTargetID == sheet.id {
                RoundedRectangle(cornerRadius: 6)
                    .strokeBorder(Color.accentColor, lineWidth: 1.5)
            }
        }
        .contentShape(Rectangle())
        .onTapGesture(count: 2) { beginRename(sheet) }
        .onTapGesture { onSelect(sheet.id) }
        .draggable(sheet.id.uuidString) {
            Text(sheet.name)
                .font(.system(size: 12, weight: .semibold))
                .padding(.horizontal, 12)
                .padding(.vertical, 4)
                .background(RoundedRectangle(cornerRadius: 6).fill(Color.pageBackground))
        }
        .dropDestination(for: String.self) { payload, _ in
            dropTargetID = nil
            guard let raw = payload.first, let draggedID = UUID(uuidString: raw),
                  draggedID != sheet.id,
                  let target = project.sheets.firstIndex(where: { $0.id == sheet.id }) else { return false }
            onMove(draggedID, target)
            return true
        } isTargeted: { targeted in
            if targeted {
                dropTargetID = sheet.id
            } else if dropTargetID == sheet.id {
                dropTargetID = nil
            }
        }
        .contextMenu {
            Button("Rename") { beginRename(sheet) }
            Button("Duplicate") { onDuplicate(sheet.id) }
            if let refresh = refresher(sheet.id) { Button("Refresh from GitLab", action: refresh) }
            Divider()
            Button("Delete", role: .destructive) { onDelete(sheet.id) }
                .disabled(project.sheets.count <= 1)
        }
        .help(sheet.name)
        .accessibilityIdentifier("chartTab-\(sheet.name)")
    }

    private func beginRename(_ sheet: ChartSheet) {
        onSelect(sheet.id)
        draftName = sheet.name
        renamingID = sheet.id
        renameFieldFocused = true
    }

    private func commitRename() {
        guard let id = renamingID else { return }
        renamingID = nil
        onRename(id, draftName)
    }
}
