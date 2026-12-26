import Foundation

/// Which backend answers a conversation turn. Picked by the user in
/// Settings; all conform to the same `AIBackend` protocol so the rest of
/// the app doesn't care which is active.
nonisolated enum AIBackendKind: String, CaseIterable, Sendable {
    case apiKey
    case claudeCLI
    /// Apple's on-device model: free, private, and offline, but with a
    /// small context window (see `AppleIntelligenceBackend`).
    case appleOnDevice
    /// Apple's Private Cloud Compute model: larger and still private,
    /// within a usage quota Apple sets.
    case applePrivateCloud

    var displayName: String {
        switch self {
        case .apiKey: "Anthropic API Key"
        case .claudeCLI: "Claude Code CLI (subscription)"
        case .appleOnDevice: "Apple Intelligence (on device)"
        case .applePrivateCloud: "Apple Intelligence (Private Cloud Compute)"
        }
    }

    /// Whether the backend is Claude, which is what the model id and the
    /// Anthropic-specific settings apply to.
    var isClaude: Bool {
        self == .apiKey || self == .claudeCLI
    }

    /// Whether this build can use the backend at all, and so offers it in
    /// Settings. The CLI needs an unsandboxed Mac build (the App Store's
    /// build is sandboxed), and Private Cloud Compute needs Apple's managed
    /// entitlement, which this app doesn't have yet.
    var isOffered: Bool {
        switch self {
        case .apiKey, .appleOnDevice:
            true
        case .claudeCLI:
            #if os(macOS)
            !AISandboxCheck.isSandboxed
            #else
            false
            #endif
        case .applePrivateCloud:
            AppleIntelligenceBackend.hasPrivateCloudEntitlement
        }
    }

    static var offered: [AIBackendKind] { allCases.filter(\.isOffered) }

    /// Whether a turn sends the chart to Anthropic, which the person has to
    /// agree to first (see `AIDataConsent`). Apple Intelligence keeps it on
    /// the device or in Private Cloud Compute, which Apple's own terms cover.
    var sendsToThirdParty: Bool { isClaude }
}

/// The person's agreement to their charts being sent to Anthropic, asked
/// before the first message a Claude backend would send (App Store Review
/// Guideline 5.1.2(i)) and withdrawn in Settings. Kept per machine, like
/// the rest of the assistant's settings.
nonisolated enum AIDataConsent {
    static let key = "ai.anthropicConsent"

    static var isGiven: Bool {
        get { UserDefaults.standard.bool(forKey: key) }
        set { UserDefaults.standard.set(newValue, forKey: key) }
    }

    static let title = "Send this chart to Anthropic?"
    static let message = "To answer, the assistant sends Anthropic, the maker of Claude, what you type, any picture you attach, and the chart's contents: every tab's items, names, dates, notes, resources, and markers (and, with a codebase attached, the files it reads). Anthropic handles it under its own terms and privacy policy, those of your API key or Claude account. Nothing is sent until you allow it, and you can withdraw this in Settings. Apple Intelligence, chosen in Settings, keeps everything on Apple's systems instead."
}

/// `@AppStorage` key names. The API key itself is never one of these —
/// it lives only in `KeychainStore`.
nonisolated enum AISettingsKeys {
    static let backendKind = "ai.backendKind"
    static let modelID = "ai.modelID"
    static let cliPathOverride = "ai.cliPathOverride"
    static let chatExpanded = "ai.chatExpanded"
    static let leftColumnWidth = "ai.leftColumnWidth"
    static let chatHeight = "ai.chatHeight"
    static let inspectorColumnWidth = "ai.inspectorColumnWidth"
    /// Not an assistant setting, but the window-layout preferences
    /// already live here beside the column widths.
    static let navigatorShown = "view.navigatorShown"
}

nonisolated enum AISettingsDefaults {
    /// The iPad has no Settings window to enter an API key in, and can't
    /// run the CLI, so it starts on the one backend that needs neither.
    #if os(macOS)
    static let backendKind = AIBackendKind.apiKey
    #else
    static let backendKind = AIBackendKind.appleOnDevice
    #endif
    /// Model ids churn; this is a starting point, not a guarantee — it's
    /// user-editable in Settings for exactly that reason.
    static let modelID = "claude-sonnet-5"
}

/// Everything a backend needs for one turn, read fresh from
/// `UserDefaults`/the Keychain right before sending — never cached, so a
/// Settings change takes effect on the very next message.
nonisolated struct AISettingsSnapshot: Sendable {
    var backendKind: AIBackendKind
    var modelID: String
    var cliPathOverride: String?
    var apiKey: String?

    static func current() -> AISettingsSnapshot {
        let defaults = UserDefaults.standard
        let backendRaw = defaults.string(forKey: AISettingsKeys.backendKind) ?? AISettingsDefaults.backendKind.rawValue
        var backendKind = AIBackendKind(rawValue: backendRaw) ?? AISettingsDefaults.backendKind
        // A choice this build can't honour (the CLI in a sandboxed build)
        // falls back rather than failing every turn.
        if !backendKind.isOffered { backendKind = AISettingsDefaults.backendKind }
        let modelID = defaults.string(forKey: AISettingsKeys.modelID) ?? AISettingsDefaults.modelID
        let rawPath = defaults.string(forKey: AISettingsKeys.cliPathOverride)
        let cliPathOverride = (rawPath?.isEmpty == false) ? rawPath : nil
        return AISettingsSnapshot(backendKind: backendKind, modelID: modelID, cliPathOverride: cliPathOverride, apiKey: KeychainStore.load())
    }
}

/// The CLI backend can't run inside the App Sandbox (it blocks exec of
/// binaries outside the bundle, and hides `~/.claude` behind the
/// container). Checked at runtime so the UI never claims a capability the
/// current build doesn't actually have.
nonisolated enum AISandboxCheck {
    static var isSandboxed: Bool {
        ProcessInfo.processInfo.environment["APP_SANDBOX_CONTAINER_ID"] != nil
    }
}
