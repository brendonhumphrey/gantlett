import Foundation
import Security

/// Stores the user's secrets in the Keychain: their Anthropic API key and
/// their trackers' tokens. Never in `UserDefaults`/`@AppStorage`, never in a
/// chart, never logged. This project has no
/// `DEVELOPMENT_TEAM` configured (ad-hoc signing), under which
/// `kSecUseDataProtectionKeychain` frequently fails with
/// `errSecMissingEntitlement` (-34018); every operation here tries the
/// data-protection keychain first and silently falls back to the older
/// file-based keychain on that specific error, so the feature still works
/// on an ad-hoc-signed build.
nonisolated enum KeychainStore {
    struct KeychainError: Error, LocalizedError, Sendable {
        let status: OSStatus
        var errorDescription: String? {
            (SecCopyErrorMessageString(status, nil) as String?) ?? "Keychain error \(status)"
        }
    }

    /// Which secret.
    struct Entry: Sendable {
        var service: String
        var account: String

        static let anthropicAPIKey = Entry(service: "com.gantlett.anthropic-api-key", account: "default")
        /// A tracker's token belongs to its server (scheme, host, and
        /// port), and is only ever looked up by the server it's about to
        /// be sent to.
        static func trackerToken(for server: String) -> Entry { Entry(service: "com.gantlett.tracker-token", account: server) }
    }

    static func save(_ value: String, as entry: Entry = .anthropicAPIKey) throws {
        let data = Data(value.utf8)
        do {
            try write(data, as: entry, useDataProtectionKeychain: true)
        } catch let error as KeychainError where error.status == errSecMissingEntitlement {
            try write(data, as: entry, useDataProtectionKeychain: false)
        }
    }

    static func load(_ entry: Entry = .anthropicAPIKey) -> String? {
        guard let data = read(entry, useDataProtectionKeychain: true) ?? read(entry, useDataProtectionKeychain: false) else {
            return nil
        }
        return String(data: data, encoding: .utf8)
    }

    static func delete(_ entry: Entry = .anthropicAPIKey) {
        for useDataProtectionKeychain in [true, false] {
            let query = baseQuery(entry, useDataProtectionKeychain: useDataProtectionKeychain)
            SecItemDelete(query as CFDictionary)
        }
    }

    // MARK: - Plumbing

    private static func baseQuery(_ entry: Entry, useDataProtectionKeychain: Bool) -> [String: Any] {
        var query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: entry.service,
            kSecAttrAccount as String: entry.account
        ]
        if useDataProtectionKeychain {
            query[kSecUseDataProtectionKeychain as String] = true
        }
        return query
    }

    private static func write(_ data: Data, as entry: Entry, useDataProtectionKeychain: Bool) throws {
        let searchQuery = baseQuery(entry, useDataProtectionKeychain: useDataProtectionKeychain)
        let updateStatus = SecItemUpdate(searchQuery as CFDictionary, [kSecValueData as String: data] as CFDictionary)
        if updateStatus == errSecSuccess {
            return
        }
        guard updateStatus == errSecItemNotFound else {
            throw KeychainError(status: updateStatus)
        }
        var addQuery = searchQuery
        addQuery[kSecValueData as String] = data
        addQuery[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlock
        let addStatus = SecItemAdd(addQuery as CFDictionary, nil)
        guard addStatus == errSecSuccess else {
            throw KeychainError(status: addStatus)
        }
    }

    private static func read(_ entry: Entry, useDataProtectionKeychain: Bool) -> Data? {
        var query = baseQuery(entry, useDataProtectionKeychain: useDataProtectionKeychain)
        query[kSecReturnData as String] = true
        query[kSecMatchLimit as String] = kSecMatchLimitOne
        var item: CFTypeRef?
        let status = SecItemCopyMatching(query as CFDictionary, &item)
        guard status == errSecSuccess else { return nil }
        return item as? Data
    }
}
