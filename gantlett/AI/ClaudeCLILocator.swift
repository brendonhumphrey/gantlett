import Foundation

// Launches a subprocess, which iPadOS doesn't allow, so the Claude
// Code CLI backend is macOS-only; the iPad uses the API-key backend.
#if os(macOS)

/// Finds a usable local `claude` (Claude Code CLI) executable. A GUI app
/// inherits a minimal `PATH`, so an install from Homebrew/npm/the official
/// installer is often invisible without checking known install locations
/// and, as a last resort, asking a real login shell.
nonisolated enum ClaudeCLILocator {
    private static let candidatePaths: [String] = [
        "~/.claude/local/claude",
        "/usr/local/bin/claude",
        "/opt/homebrew/bin/claude",
        "~/.local/bin/claude"
    ]

    static func locate(override: String?) -> String? {
        if let override, !override.isEmpty, isUsable(override) {
            return override
        }
        for path in candidatePaths {
            let expanded = (path as NSString).expandingTildeInPath
            if isUsable(expanded) {
                return expanded
            }
        }
        return locateViaLoginShell()
    }

    static func isUsable(_ path: String) -> Bool {
        var isDirectory: ObjCBool = false
        guard FileManager.default.fileExists(atPath: path, isDirectory: &isDirectory), !isDirectory.boolValue else {
            return false
        }
        return FileManager.default.isExecutableFile(atPath: path)
    }

    /// Contains no user input — this only ever runs a fixed lookup command,
    /// never anything derived from a prompt or attachment.
    private static func locateViaLoginShell() -> String? {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/bin/zsh")
        process.arguments = ["-lic", "command -v claude"]
        let stdoutPipe = Pipe()
        process.standardOutput = stdoutPipe
        process.standardError = Pipe()
        do {
            try process.run()
        } catch {
            return nil
        }
        process.waitUntilExit()
        guard process.terminationStatus == 0 else { return nil }
        let data = stdoutPipe.fileHandleForReading.readDataToEndOfFile()
        guard let output = String(data: data, encoding: .utf8) else { return nil }
        let trimmed = output.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? nil : trimmed
    }

    /// Runs `<path> --version` as a self-test before persisting a
    /// user-chosen override path.
    static func selfTest(_ path: String, timeout: TimeInterval = 5) -> Bool {
        guard isUsable(path) else { return false }
        let process = Process()
        process.executableURL = URL(fileURLWithPath: path)
        process.arguments = ["--version"]
        process.standardOutput = Pipe()
        process.standardError = Pipe()
        do {
            try process.run()
        } catch {
            return false
        }
        let deadline = Date().addingTimeInterval(timeout)
        while process.isRunning, Date() < deadline {
            usleep(50_000)
        }
        if process.isRunning {
            process.terminate()
            return false
        }
        return process.terminationStatus == 0
    }
}

#endif
