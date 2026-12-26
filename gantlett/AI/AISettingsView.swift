import SwiftUI

/// Content of the app's Settings window (⌘,): picks the AI backend, stores
/// the API key in the Keychain (never in `@AppStorage`), and configures
/// the model id and an optional CLI path override.
struct AISettingsView: View {
    @AppStorage(AISettingsKeys.backendKind) private var backendKindRaw = AISettingsDefaults.backendKind.rawValue
    @AppStorage(AISettingsKeys.modelID) private var modelID = AISettingsDefaults.modelID
    @AppStorage(AISettingsKeys.cliPathOverride) private var cliPathOverride = ""

    @State private var apiKeyDraft = ""
    @State private var apiKeySaved = false
    @State private var keychainErrorMessage: String?

    @AppStorage(AIDataConsent.key) private var consentGiven = false

    /// What's in use: a stored choice this build doesn't offer reads as the
    /// default, as `AISettingsSnapshot.current()` does.
    private var backendKind: AIBackendKind {
        let kind = AIBackendKind(rawValue: backendKindRaw) ?? AISettingsDefaults.backendKind
        return kind.isOffered ? kind : AISettingsDefaults.backendKind
    }

    var body: some View {
        Form {
            Picker("Backend", selection: $backendKindRaw) {
                ForEach(AIBackendKind.offered, id: \.rawValue) { kind in
                    Text(kind.displayName)
                        .tag(kind.rawValue)
                }
            }
            #if os(macOS)
            .pickerStyle(.radioGroup)
            #endif

            switch backendKind {
            case .apiKey: apiKeySection
            case .claudeCLI: cliSection
            case .appleOnDevice: appleSection(tier: .onDevice)
            case .applePrivateCloud: appleSection(tier: .privateCloud)
            }

            if backendKind.isClaude {
                Section {
                    TextField("Model", text: $modelID)
                    Text("Model ids change over time; edit this if requests start failing with a not-found error.")
                        .foregroundStyle(.secondary)
                        .font(.footnote)
                }
                Section("Privacy") {
                    Toggle("Allow sending charts to Anthropic", isOn: $consentGiven)
                    Text("To answer, the assistant sends Anthropic what you type, any picture you attach, and the chart's contents. Turned off, it asks again before the next message.")
                        .foregroundStyle(.secondary)
                        .font(.footnote)
                }
            }
        }
        .padding()
        .frame(width: 440)
        .onAppear {
            apiKeyDraft = KeychainStore.load() ?? ""
            if backendKind.rawValue != backendKindRaw { backendKindRaw = backendKind.rawValue }
        }
    }

    private var apiKeySection: some View {
        Section("Anthropic API Key") {
            SecureField("sk-ant-…", text: $apiKeyDraft)
                .onChange(of: apiKeyDraft) { _, _ in apiKeySaved = false }
            HStack {
                Button("Save") { saveAPIKey() }
                    .disabled(apiKeyDraft.isEmpty)
                if apiKeySaved {
                    Text("Saved").foregroundStyle(.secondary)
                }
            }
            if let keychainErrorMessage {
                Text(keychainErrorMessage)
                    .foregroundStyle(.red)
                    .font(.footnote)
            }
            Text("Stored in the Keychain. Billed per the Anthropic API's own pricing, separate from a Claude.ai subscription.")
                .foregroundStyle(.secondary)
                .font(.footnote)
        }
    }

    private var cliSection: some View {
        Section("Claude Code CLI") {
            TextField("Path override (optional)", text: $cliPathOverride)
            Text("Leave blank to auto-detect. Reuses whatever account you're already logged into with the CLI — Pro/Max subscription or API key — at no additional cost from this app.")
                .foregroundStyle(.secondary)
                .font(.footnote)
        }
    }

    private func appleSection(tier: AppleIntelligenceBackend.Tier) -> some View {
        Section("Apple Intelligence") {
            if let problem = AppleIntelligenceBackend.unavailableReason(for: tier) {
                Text(problem)
                    .foregroundStyle(.red)
                    .font(.footnote)
            } else {
                Text("Ready.")
                    .foregroundStyle(.secondary)
            }
            switch tier {
            case .onDevice:
                Text("Runs on this device: free, private, and works offline. Its short memory suits focused edits (adding, linking, and adjusting a few items) better than drafting a whole plan, and a very large chart is only partly visible to it.")
                    .foregroundStyle(.secondary)
                    .font(.footnote)
            case .privateCloud:
                Text("Runs on Apple's Private Cloud Compute servers, which don't keep your data. A larger model that can take in bigger charts, within a usage limit Apple sets.")
                    .foregroundStyle(.secondary)
                    .font(.footnote)
            }
        }
    }

    private func saveAPIKey() {
        do {
            try KeychainStore.save(apiKeyDraft)
            apiKeySaved = true
            keychainErrorMessage = nil
        } catch {
            apiKeySaved = false
            keychainErrorMessage = error.localizedDescription
        }
    }
}

#Preview("API key backend") {
    AISettingsView()
}
