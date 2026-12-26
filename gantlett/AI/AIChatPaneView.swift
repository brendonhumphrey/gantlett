import SwiftUI
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif
import UniformTypeIdentifiers

/// The collapsible chat pane stacked under the palette. Talking to it
/// looks like explaining a plan to a colleague — free text, an optional
/// image attachment — and its replies land on the canvas as one undoable
/// edit via `applyEdit`, which the caller wires to the document's
/// undo-registering `chartBinding`.
struct AIChatPaneView: View {
    @Bindable var conversation: AIConversation
    @Binding var isExpanded: Bool
    /// The document's tabs, read when a message is sent and again when its
    /// reply arrives.
    var project: () -> ChartProject
    var sheetID: UUID
    var applyEdit: (ChartProject, [UUID]) -> Void

    @State private var pendingConfirmation: PendingConfirmation?
    @State private var isTargetedForDrop = false
    @State private var isAskingConsent = false

    private struct PendingConfirmation: Identifiable {
        let id = UUID()
        var request: AIConfirmationRequest
        var continuation: CheckedContinuation<Bool, Never>
    }

    var body: some View {
        VStack(spacing: 0) {
            header
            if isExpanded {
                Divider()
                transcript
                Divider()
                composer
            }
        }
        .confirmationDialog(
            confirmationTitle,
            isPresented: Binding(
                get: { pendingConfirmation != nil },
                set: { if !$0 { resolvePendingConfirmation(false) } }
            ),
            titleVisibility: .visible
        ) {
            if isReview {
                Button("Apply Changes") { resolvePendingConfirmation(true) }
            } else {
                Button(replacesChart ? "Replace Chart" : "Delete", role: .destructive) { resolvePendingConfirmation(true) }
            }
            Button("Cancel", role: .cancel) { resolvePendingConfirmation(false) }
        } message: {
            Text(confirmationMessage)
        }
        .alert(AIDataConsent.title, isPresented: $isAskingConsent) {
            Button("Allow") {
                AIDataConsent.isGiven = true
                sendIfPossible()
            }
            Button("Don't Allow", role: .cancel) {}
        } message: {
            Text(AIDataConsent.message)
        }
    }

    private var header: some View {
        Button {
            isExpanded.toggle()
        } label: {
            HStack {
                Image(systemName: "sparkles")
                Text("Assistant")
                    .font(.footnote.weight(.medium))
                Spacer()
                Image(systemName: isExpanded ? "chevron.down" : "chevron.up")
                    .font(.caption)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .foregroundStyle(.secondary)
        .padding(.horizontal, 10)
        .padding(.vertical, 6)
    }

    private var transcript: some View {
        ScrollView {
            LazyVStack(alignment: .leading, spacing: 10) {
                if conversation.turns.isEmpty {
                    Text("Describe a plan like you're explaining it to a colleague — \"three week design phase, then a six week build phase, with a go-live milestone at the end.\" You can attach a photo of a rough sketch too\(AIBackendKind.claudeCLI.isOffered ? ", or a codebase to plan changes against" : "").")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
                ForEach(conversation.turns) { turn in
                    ChatTurnView(turn: turn)
                }
                if conversation.isSending {
                    HStack(spacing: 6) {
                        ProgressView().controlSize(.small)
                        Text(conversation.progress.map { "\($0)…" } ?? "Thinking…")
                            .font(.footnote).foregroundStyle(.secondary)
                            .lineLimit(1).truncationMode(.middle)
                        Spacer()
                        Button("Cancel") { conversation.cancel() }
                            .font(.footnote)
                            .buttonStyle(.plain)
                            .foregroundStyle(Color.accentColor)
                    }
                }
            }
            .padding(10)
        }
    }

    private var composer: some View {
        VStack(alignment: .leading, spacing: 4) {
            if let codebase = conversation.codebase {
                HStack(spacing: 4) {
                    Image(systemName: "folder")
                    Text(codebase.lastPathComponent)
                        .font(.footnote)
                        .lineLimit(1).truncationMode(.middle)
                    Spacer()
                    Button {
                        conversation.codebase = nil
                    } label: {
                        Image(systemName: "xmark.circle.fill")
                    }
                    .buttonStyle(.plain)
                    .disabled(conversation.isSending)
                }
                .foregroundStyle(.secondary)
                .help("Plans are grounded in this folder, which the assistant can read but not change: \(codebase.path)")
                .padding(.horizontal, 8)
            }
            if conversation.pendingImage != nil {
                HStack(spacing: 4) {
                    Image(systemName: "photo")
                    Text("Image attached")
                        .font(.footnote)
                    Spacer()
                    Button {
                        conversation.clearAttachment()
                    } label: {
                        Image(systemName: "xmark.circle.fill")
                    }
                    .buttonStyle(.plain)
                }
                .foregroundStyle(.secondary)
                .padding(.horizontal, 8)
            }
            HStack(alignment: .bottom, spacing: 6) {
                Button {
                    pickImage()
                } label: {
                    Image(systemName: "paperclip")
                }
                .buttonStyle(.plain)
                .help("Attach an image of a sketch")

                #if os(macOS)
                if AIBackendKind.claudeCLI.isOffered {
                    Button {
                        pickCodebase()
                    } label: {
                        Image(systemName: "folder.badge.plus")
                    }
                    .buttonStyle(.plain)
                    .disabled(conversation.isSending)
                    .help("Attach a codebase to plan against (Claude Code CLI)")
                }
                #endif

                TextField("Describe the plan…", text: $conversation.composerText, axis: .vertical)
                    .textFieldStyle(.plain)
                    .lineLimit(1...4)
                    .onSubmit(sendIfPossible)
                    .disabled(conversation.isSending)

                Button {
                    sendIfPossible()
                } label: {
                    Image(systemName: "arrow.up.circle.fill")
                }
                .buttonStyle(.plain)
                .disabled(conversation.composerText.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty || conversation.isSending)
            }
            .padding(8)
        }
        .background(isTargetedForDrop ? Color.accentColor.opacity(0.12) : Color.clear)
        .dropDestination(for: URL.self) { urls, _ in
            guard let url = urls.first else { return false }
            #if os(macOS)
            if (try? url.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true {
                guard AIBackendKind.claudeCLI.isOffered else { return false }
                conversation.codebase = url
                return true
            }
            #endif
            guard let data = try? Data(contentsOf: url) else { return false }
            conversation.attachImage(data: data, mediaType: mediaType(for: url))
            return true
        } isTargeted: { isTargetedForDrop = $0 }
    }

    private func mediaType(for url: URL) -> String {
        url.pathExtension.lowercased() == "png" ? "image/png" : "image/jpeg"
    }

    private func sendIfPossible() {
        guard !conversation.composerText.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty,
              !conversation.isSending else { return }
        if AISettingsSnapshot.current().backendKind.sendsToThirdParty && !AIDataConsent.isGiven {
            isAskingConsent = true
            return
        }
        conversation.send(project: project, sheetID: sheetID, applyEdit: applyEdit, requestConfirmation: requestConfirmation)
    }

    private func requestConfirmation(_ request: AIConfirmationRequest) async -> Bool {
        await withCheckedContinuation { continuation in
            pendingConfirmation = PendingConfirmation(request: request, continuation: continuation)
        }
    }

    private var isReview: Bool { pendingConfirmation?.request.changes != nil }
    private var replacesChart: Bool { pendingConfirmation?.request.report.replacesChart ?? false }

    private var confirmationTitle: String {
        if isReview { return "Make these changes?" }
        return replacesChart ? "Replace the chart?" : "Delete \(pendingConfirmation?.request.report.destructiveCount ?? 0) item(s)?"
    }

    /// The most lines a review lists before summing up the rest, so a big
    /// batch doesn't push the buttons off the screen.
    private static let maxReviewLines = 12

    /// Worded as File ▸ Import… words its own confirmation, since an
    /// assistant import costs exactly the same: everything on the chart,
    /// decorations included, which neither interchange format carries.
    private var confirmationMessage: String {
        if let request = pendingConfirmation?.request, let changes = request.changes {
            var lines = changes.prefix(Self.maxReviewLines).map { "• \($0)" }
            if changes.count > Self.maxReviewLines {
                lines.append("…and \(changes.count - Self.maxReviewLines) more")
            }
            if !request.report.problems.isEmpty {
                lines.append("")
                lines.append("Some of this can't be made as asked and will be skipped. The reply will say what.")
            }
            return lines.joined(separator: "\n")
        }
        if replacesChart {
            return "The assistant wants to replace everything on this chart with the imported plan, including text, callouts, and other decorations, which the file can't carry. You can undo this afterward with ⌘Z."
        }
        return "The assistant wants to delete \(pendingConfirmation?.request.report.destructiveCount ?? 0) item(s) from the chart. You can undo this afterward with ⌘Z."
    }

    private func resolvePendingConfirmation(_ proceed: Bool) {
        pendingConfirmation?.continuation.resume(returning: proceed)
        pendingConfirmation = nil
    }

    #if os(macOS)
    private func pickCodebase() {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = false
        panel.prompt = "Attach"
        panel.message = "Choose a codebase for the assistant to read (never change) when planning."
        guard panel.runModal() == .OK, let url = panel.url else { return }
        conversation.codebase = url
    }
    #endif

    private func pickImage() {
        #if os(macOS)
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.image]
        panel.allowsMultipleSelection = false
        guard panel.runModal() == .OK, let url = panel.url, let data = try? Data(contentsOf: url) else { return }
        conversation.attachImage(data: data, mediaType: mediaType(for: url))
        #else
        // iPad spike: the real version is a `PhotosPicker` (or the camera),
        // which suits sketch photos better than a file panel anyway.
        #endif
    }
}

private struct ChatTurnView: View {
    let turn: ChatTurn

    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack(spacing: 4) {
                if turn.hasImageAttachment {
                    Image(systemName: "photo").font(.caption2)
                }
                Text(roleLabel)
                    .font(.caption2.weight(.semibold))
                    .foregroundStyle(turn.isError ? .red : .secondary)
            }
            Text(turn.text)
                .font(.footnote)
                .textSelection(.enabled)
            if !turn.problems.isEmpty {
                DisclosureGroup("Details (\(turn.problems.count))") {
                    VStack(alignment: .leading, spacing: 2) {
                        ForEach(Array(turn.problems.enumerated()), id: \.offset) { _, problem in
                            Text(problem)
                                .font(.caption2)
                                .foregroundStyle(.secondary)
                        }
                    }
                    .padding(.top, 2)
                }
                .font(.caption2)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    private var roleLabel: String {
        switch turn.role {
        case .user: "You"
        case .assistant: "Assistant"
        case .system: "System"
        }
    }
}

#Preview("Collapsed") {
    AIChatPaneView(conversation: .preview(), isExpanded: .constant(false), project: { ChartProject() }, sheetID: UUID(), applyEdit: { _, _ in })
        .frame(width: 260, height: 400)
}

#Preview("Empty expanded") {
    AIChatPaneView(conversation: .preview(), isExpanded: .constant(true), project: { ChartProject() }, sheetID: UUID(), applyEdit: { _, _ in })
        .frame(width: 300, height: 400)
}

#Preview("Populated transcript") {
    AIChatPaneView(
        conversation: .preview(turns: [
            ChatTurn(role: .user, text: "Three week design phase, then a six week build phase, then a go-live milestone.", hasImageAttachment: true),
            ChatTurn(role: .assistant, text: "Added Design (3 weeks), Build (6 weeks) right after it, and a Go live milestone at the end.", problems: ["addDependency 'Design'→'Build' rejected: duplicate"]),
            ChatTurn(role: .user, text: "Make build 8 weeks instead."),
            ChatTurn(role: .assistant, text: "Extended Build to 8 weeks; Go live shifted to keep the same gap.")
        ]),
        isExpanded: .constant(true),
        project: { ChartProject() }, sheetID: UUID(),
        applyEdit: { _, _ in }
    )
    .frame(width: 300, height: 500)
}

#Preview("In-flight") {
    AIChatPaneView(
        conversation: .preview(turns: [ChatTurn(role: .user, text: "Add a two week testing phase after build.")], isSending: true),
        isExpanded: .constant(true),
        project: { ChartProject() }, sheetID: UUID(),
        applyEdit: { _, _ in }
    )
    .frame(width: 300, height: 400)
}

#Preview("Error state") {
    AIChatPaneView(
        conversation: .preview(turns: [
            ChatTurn(role: .user, text: "Add a testing phase."),
            ChatTurn(role: .system, text: "No Anthropic API key is set. Add one in Settings.", isError: true)
        ]),
        isExpanded: .constant(true),
        project: { ChartProject() }, sheetID: UUID(),
        applyEdit: { _, _ in }
    )
    .frame(width: 300, height: 400)
}
