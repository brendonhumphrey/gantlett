import Foundation
import Testing
@testable import gantlett

/// What the App Store's sandboxed build needs of the app: backends it can't
/// use aren't offered, and a chart that isn't open stays reachable through a
/// bookmark. The test host runs outside the sandbox, as the direct build does.
/// Mac and iPad only, so the port has no counterpart.
/// Serialized: these read and write the app's own defaults.
@MainActor
@Suite(.serialized)
struct AppStorePackagingTests {
    @Test func anUnsandboxedMacOffersTheCLIButNotPrivateCloudWithoutItsEntitlement() {
        #expect(!AISandboxCheck.isSandboxed)
        #expect(AIBackendKind.claudeCLI.isOffered)
        #expect(!AIBackendKind.applePrivateCloud.isOffered)
        #expect(AIBackendKind.offered == [.apiKey, .claudeCLI, .appleOnDevice])
    }

    @Test func onlyClaudeBackendsSendTheChartToAThirdParty() {
        #expect(AIBackendKind.apiKey.sendsToThirdParty)
        #expect(AIBackendKind.claudeCLI.sendsToThirdParty)
        #expect(!AIBackendKind.appleOnDevice.sendsToThirdParty)
        #expect(!AIBackendKind.applePrivateCloud.sendsToThirdParty)
    }

    @Test func aStoredBackendThisBuildDoesntOfferFallsBackToTheDefault() {
        let defaults = UserDefaults.standard
        let saved = defaults.string(forKey: AISettingsKeys.backendKind)
        defer { defaults.set(saved, forKey: AISettingsKeys.backendKind) }
        defaults.set(AIBackendKind.applePrivateCloud.rawValue, forKey: AISettingsKeys.backendKind)
        #expect(AISettingsSnapshot.current().backendKind == AISettingsDefaults.backendKind)
        defaults.set(AIBackendKind.appleOnDevice.rawValue, forKey: AISettingsKeys.backendKind)
        #expect(AISettingsSnapshot.current().backendKind == .appleOnDevice)
    }

    @Test func aRecentChartIsReadAndWrittenThroughItsBookmark() throws {
        let url = try TestSupport.temporaryDirectory().appendingPathComponent("Recent.gantt")
        try Data("{}".utf8).write(to: url)
        RecentCharts.note(url)
        #expect(RecentCharts.urls.first == url)
        let read = try RecentCharts.accessing(url) { try Data(contentsOf: url) }
        #expect(read == Data("{}".utf8))
        try FileManager.default.removeItem(at: url)
        #expect(!RecentCharts.urls.contains(url))
    }
}
