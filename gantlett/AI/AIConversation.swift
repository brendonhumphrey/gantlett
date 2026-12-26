import Foundation
import Observation

nonisolated enum ChatTurnRole: Sendable {
    case user, assistant, system
}

nonisolated struct ChatTurn: Identifiable, Sendable {
    let id = UUID()
    var role: ChatTurnRole
    var text: String
    var problems: [String] = []
    var isError: Bool = false
    var hasImageAttachment: Bool = false
}

/// What a turn asks the person before it changes the chart. `changes` is
/// set when the backend reviews every batch (`AIBackend.confirmsEdits`),
/// and then lists the batch in words; otherwise the question is about the
/// deletions or replacement in `report` alone.
nonisolated struct AIConfirmationRequest: Sendable {
    var report: ApplyReport
    var changes: [String]? = nil
}

/// One AI chat session, owned by `ContentView` for the life of the window.
/// Orchestrates a turn: snapshot the chart, call whichever backend is
/// configured, apply the resulting batch through `ChartOperationApplier`,
/// and hand the new chart to the caller to commit through the document's
/// normal undo-registering `chartBinding` — exactly once per turn, so one
/// ⌘Z reverts the whole AI edit.
@Observable
final class AIConversation {
    private(set) var turns: [ChatTurn] = []
    var composerText: String = ""
    private(set) var pendingImage: AIImageAttachment?
    private(set) var isSending = false
    private(set) var lastError: String?
    /// A folder of source code this conversation plans against, read-only, until
    /// removed. Belongs to the conversation, not the document, since a path means
    /// nothing on another machine.
    var codebase: URL?
    /// What the backend last said it was doing, while a turn runs.
    private(set) var progress: String?

    private var sendTask: Task<Void, Never>?
    /// Where each turn's settings come from, and who answers it. The app reads
    /// Settings (and the Keychain) afresh every turn; tests pass fixed settings
    /// and a stub backend, which is what makes a whole turn testable.
    private let settingsProvider: () -> AISettingsSnapshot
    private let backendFactory: (AISettingsSnapshot) -> AIBackend

    init(settings: @escaping () -> AISettingsSnapshot = AISettingsSnapshot.current,
         backendFactory: @escaping (AISettingsSnapshot) -> AIBackend = AIConversation.makeBackend(settings:)) {
        self.settingsProvider = settings
        self.backendFactory = backendFactory
    }


    func attachImage(data: Data, mediaType: String) {
        pendingImage = AIImageAttachment(mediaType: mediaType, base64Data: data.base64EncodedString())
    }

    func clearAttachment() {
        pendingImage = nil
    }

    func cancel() {
        sendTask?.cancel()
        sendTask = nil
        isSending = false
        progress = nil
        turns.append(ChatTurn(role: .system, text: "Cancelled."))
    }

    /// - Parameters:
    ///   - project: the document's tabs, read once to snapshot the one this
    ///     conversation belongs to (`sheetID`) and again when the reply
    ///     arrives, so edits made while waiting aren't overwritten.
    ///   - applyEdit: commits a new project through the document's undo
    ///     choke point. Called at most once per turn.
    ///   - requestConfirmation: shown before a destructive-looking batch
    ///     (many deletions, or an import replacing the chart) is applied,
    ///     or before any batch from a backend that `confirmsEdits`;
    ///     returns whether to proceed.
    func send(
        project: @escaping () -> ChartProject,
        sheetID: UUID,
        applyEdit: @escaping (ChartProject, [UUID]) -> Void,
        requestConfirmation: @escaping (AIConfirmationRequest) async -> Bool
    ) {
        let trimmed = composerText.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, !isSending else { return }

        let hadImage = pendingImage != nil
        let images = pendingImage.map { [$0] } ?? []
        composerText = ""
        pendingImage = nil

        turns.append(ChatTurn(role: .user, text: trimmed, hasImageAttachment: hadImage))
        isSending = true
        lastError = nil

        let settings = settingsProvider()
        let backend = backendFactory(settings)
        let snapshot = ChartSnapshotEncoder.encode(project(), sheetID: sheetID, maxLength: backend.maxSnapshotLength,
                                                   includeOtherTabs: backend.seesOtherTabs,
                                                   includeDesignReview: backend.seesDesignReview,
                                                   savedThemes: ThemeLibrary.standard.themes().map(\.name))
        if backend.needsWholeChart && !snapshot.isComplete {
            let message = "This chart is too large for \(backend.displayName) to see all of it, and working from part of a plan it would get things wrong. Choose a Claude backend in Settings for this chart."
            lastError = message
            turns.append(ChatTurn(role: .system, text: message, isError: true))
            isSending = false
            return
        }
        if codebase != nil && !backend.readsCodebases {
            let message = "\(backend.displayName) can't read a codebase. Choose the Claude Code CLI in Settings, or remove the attached folder."
            lastError = message
            turns.append(ChatTurn(role: .system, text: message, isError: true))
            isSending = false
            return
        }
        let history = Array(historyMessages().suffix(backend.maxHistoryTurns))

        let request = AITurnRequest(
            systemPrompt: backend.systemPrompt,
            history: history,
            userText: trimmed,
            chartStateJSON: snapshot.json,
            images: images,
            settings: settings,
            codebasePath: codebase?.path,
            onProgress: { step in
                // Held only while this turn's request is.
                Task { @MainActor in
                    if self.isSending { self.progress = step }
                }
            }
        )
        progress = nil

        sendTask = Task { [weak self] in
            guard let self else { return }
            do {
                try await backend.preflight()
                let response = try await backend.send(request)
                try Task.checkCancellation()
                await self.handleResponse(
                    response, project: project(), sheetID: sheetID, handles: snapshot.sheetHandles,
                    reviewsEdits: backend.confirmsEdits,
                    applyEdit: applyEdit, requestConfirmation: requestConfirmation
                )
            } catch is CancellationError {
                // cancel() already appended the "Cancelled." turn.
            } catch let error as AIError {
                self.lastError = error.message
                self.turns.append(ChatTurn(role: .system, text: error.message, isError: true))
            } catch {
                self.lastError = error.localizedDescription
                self.turns.append(ChatTurn(role: .system, text: error.localizedDescription, isError: true))
            }
            self.isSending = false
            self.progress = nil
            self.sendTask = nil
        }
    }

    /// Applies the batch through `ChartOperationApplier`, gating a
    /// destructive-looking result (see `AILimits`), or with `reviewsEdits`
    /// any result at all, behind `requestConfirmation` before it ever
    /// reaches `applyEdit` — so a declined confirmation leaves the chart
    /// completely untouched rather than needing to be undone.
    private func handleResponse(
        _ response: AITurnResponse,
        project: ChartProject,
        sheetID: UUID,
        handles: [UUID: ChartHandleTable],
        reviewsEdits: Bool,
        applyEdit: @escaping (ChartProject, [UUID]) -> Void,
        requestConfirmation: @escaping (AIConfirmationRequest) async -> Bool
    ) async {
        let said = JSONExtractor.prose(in: response.assistantText)
        guard let batch = response.batch, !batch.operations.isEmpty else {
            let summary = response.batch?.summary ?? ""
            let text = !summary.isEmpty ? summary : said.isEmpty ? "(No changes.)" : said
            turns.append(ChatTurn(role: .assistant, text: text))
            return
        }

        guard let chart = project.sheet(withID: sheetID)?.chart else {
            turns.append(ChatTurn(role: .system, text: "The tab this conversation was about has been deleted, so nothing was changed.", isError: true))
            return
        }
        // Against the project as it is now, by the ids the snapshot handed out.
        let (newProject, report) = ChartOperationApplier.apply(batch.operations, to: project, sheetID: sheetID, handles: handles,
                                                               savedThemes: ThemeLibrary.standard.themes())

        let isDestructive = report.isDestructive(itemCount: chart.items.count)

        // Nothing to review when nothing would land; the problems say why.
        let reviews = reviewsEdits && report.applied > 0
        if isDestructive || reviews {
            let changes = reviews ? ChartOperationDescriber.describe(batch.operations, in: chart, handles: handles[sheetID] ?? ChartHandleTable(chart: chart)) : nil
            let proceed = await requestConfirmation(AIConfirmationRequest(report: report, changes: changes))
            guard proceed else {
                let declined = reviews
                    ? "Not applied: you chose not to make these changes."
                    : report.replacesChart
                    ? "Not applied: you declined to replace the chart with the imported plan."
                    : "Not applied: you declined to confirm deleting \(report.destructiveCount) item(s)."
                turns.append(ChatTurn(
                    role: .assistant,
                    text: batch.summary ?? said,
                    problems: [declined]
                ))
                return
            }
        }

        applyEdit(newProject, report.createdIDs)

        var summaryText = batch.summary ?? said
        if summaryText.isEmpty {
            summaryText = "Applied \(report.applied) change(s)."
        }
        turns.append(ChatTurn(role: .assistant, text: summaryText, problems: report.problems))
    }

    /// Prior turns as plain text for the next request, folding in what the
    /// applier actually did with an assistant turn's batch (if any) so the
    /// model learns from rejected operations instead of repeating them.
    /// Never includes a chart snapshot — only the current turn's does.
    private func historyMessages() -> [AIMessage] {
        turns.compactMap { turn -> AIMessage? in
            switch turn.role {
            case .user:
                return AIMessage(role: .user, text: turn.text)
            case .assistant:
                var text = turn.text
                if !turn.problems.isEmpty {
                    text += "\n[Not applied: \(turn.problems.joined(separator: "; "))]"
                }
                return AIMessage(role: .assistant, text: text)
            case .system:
                return nil
            }
        }
    }

    static func makeBackend(settings: AISettingsSnapshot) -> AIBackend {
        switch settings.backendKind {
        case .apiKey:
            return AnthropicAPIBackend(apiKey: settings.apiKey ?? "", modelID: settings.modelID)
        case .claudeCLI:
            #if os(macOS)
            return ClaudeCLIBackend(pathOverride: settings.cliPathOverride, modelID: settings.modelID)
            #else
            return AnthropicAPIBackend(apiKey: settings.apiKey ?? "", modelID: settings.modelID)
            #endif
        case .appleOnDevice:
            return AppleIntelligenceBackend(tier: .onDevice)
        case .applePrivateCloud:
            return AppleIntelligenceBackend(tier: .privateCloud)
        }
    }
}

extension AIConversation {
    /// Builds a conversation already in a given state, for `#Preview`s that
    /// need to show a populated transcript or an in-flight/error state
    /// without actually calling a backend.
    static func preview(turns: [ChatTurn] = [], composerText: String = "", isSending: Bool = false) -> AIConversation {
        let conversation = AIConversation()
        conversation.turns = turns
        conversation.composerText = composerText
        conversation.isSending = isSending
        return conversation
    }
}
