import Foundation

/// One attached image, already downscaled/re-encoded and base64-ready.
nonisolated struct AIImageAttachment: Sendable, Equatable {
    var mediaType: String // "image/png" or "image/jpeg"
    var base64Data: String
}

/// One prior turn in the transcript, replayed as plain text each request.
nonisolated struct AIMessage: Sendable, Equatable {
    enum Role: String, Sendable {
        case user, assistant
    }
    var role: Role
    var text: String
}

/// Everything a backend needs to answer one turn. `chartStateJSON` is
/// appended to the outermost user turn (not the system prompt) so it's
/// always current; `history` never includes a previous turn's chart state,
/// only what was said.
nonisolated struct AITurnRequest: Sendable {
    var systemPrompt: String
    var history: [AIMessage]
    var userText: String
    var chartStateJSON: String
    var images: [AIImageAttachment]
    var settings: AISettingsSnapshot
    /// A folder of source code the model may read to ground its plan, for a
    /// backend that `readsCodebases`.
    var codebasePath: String? = nil
    /// Told what the backend is doing while a long turn runs ("Reading
    /// Sources/App.swift"), on whatever thread it happens.
    var onProgress: (@Sendable (String) -> Void)? = nil
}

/// A backend's reply: the plain-English part, and the parsed batch of
/// chart edits if the model made (or attempted) any.
nonisolated struct AITurnResponse: Sendable {
    var assistantText: String
    var batch: OperationBatch?
}

nonisolated struct AIError: Error, LocalizedError, Sendable {
    var message: String
    var errorDescription: String? { message }
}

/// A source of AI turns — either the Anthropic API directly, or a local
/// Claude Code CLI subprocess. Both produce the same `OperationBatch`
/// shape from the same schema (see `AIPromptBuilder`), so the rest of the
/// app never needs to know which one answered.
nonisolated protocol AIBackend: Sendable {
    var displayName: String { get }
    /// Cheap sanity check (API key present, CLI locatable, sandbox allows
    /// it) run before the first message of a session, so failure shows up
    /// as a clear error rather than a hang.
    func preflight() async throws
    func send(_ request: AITurnRequest) async throws -> AITurnResponse
    /// The system prompt this backend's model is given. A model with a
    /// small context window gets a condensed one.
    var systemPrompt: String { get }
    /// The byte budget for the `<chart_state>` snapshot (see
    /// `ChartSnapshotEncoder.encode(_:maxLength:)`).
    var maxSnapshotLength: Int { get }
    /// How many prior turns are replayed with each request.
    var maxHistoryTurns: Int { get }
    /// Whether every batch is shown for approval before it's applied,
    /// rather than only a destructive-looking one. For a model whose
    /// edits can't yet be trusted to be what was asked for.
    var confirmsEdits: Bool { get }
    /// Whether the chart state carries the app's design review (see
    /// `DesignReview`), which a small context has no room for.
    var seesDesignReview: Bool { get }
    /// Whether a request is refused, rather than sent, when the chart is
    /// too large for its snapshot to hold the whole schedule. For a model
    /// that works from a partial chart badly enough to be misleading.
    var needsWholeChart: Bool { get }
    /// Whether the backend is shown the project's other tabs and can create
    /// and fill them. Off for a backend whose reply format has no tab
    /// operations (the Apple models' per-operation schema).
    var seesOtherTabs: Bool { get }
    /// Whether the backend can read an attached folder of source code, read-only,
    /// to plan work on it. Only the Claude Code CLI can: it brings its own file
    /// tools, where the API would need the app to provide them.
    var readsCodebases: Bool { get }
}

nonisolated extension AIBackend {
    var systemPrompt: String { AIPromptBuilder.systemPrompt }
    var maxSnapshotLength: Int { ChartSnapshotEncoder.maxEncodedLength }
    var maxHistoryTurns: Int { 12 }
    var confirmsEdits: Bool { false }
    var seesDesignReview: Bool { true }
    var needsWholeChart: Bool { false }
    var seesOtherTabs: Bool { true }
    var readsCodebases: Bool { false }
}
