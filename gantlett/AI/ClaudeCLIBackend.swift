import Foundation

// Launches a subprocess, which iPadOS doesn't allow, so the Claude
// Code CLI backend is macOS-only; the iPad uses the API-key backend.
#if os(macOS)

/// Reuses a local Claude Code CLI login (Pro/Max subscription or API key,
/// whatever the person is already signed into) instead of a separate
/// Anthropic API key. Can't work inside the App Sandbox (blocks exec of
/// binaries outside the bundle, hides `~/.claude`) and can't use tool-use,
/// so it gives the same schema as plain text and parses the reply with
/// `JSONExtractor` instead — see `AIPromptBuilder`.
nonisolated struct ClaudeCLIBackend: AIBackend {
    var displayName: String { "Claude Code CLI" }
    var readsCodebases: Bool { true }
    let pathOverride: String?
    let modelID: String

    func preflight() async throws {
        try await Self.performPreflight(pathOverride: pathOverride)
    }

    func send(_ request: AITurnRequest) async throws -> AITurnResponse {
        try await Self.perform(request, pathOverride: pathOverride, modelID: modelID)
    }

    @concurrent
    private static func performPreflight(pathOverride: String?) async throws {
        guard !AISandboxCheck.isSandboxed else {
            throw AIError(message: "The app sandbox is enabled in this build, which blocks running the Claude Code CLI.")
        }
        guard ClaudeCLILocator.locate(override: pathOverride) != nil else {
            throw AIError(message: "Couldn't find the Claude Code CLI. Install it, or set a path override in Settings.")
        }
    }

    @concurrent
    private static func perform(_ request: AITurnRequest, pathOverride: String?, modelID: String) async throws -> AITurnResponse {
        guard !AISandboxCheck.isSandboxed else {
            throw AIError(message: "The app sandbox is enabled in this build, which blocks running the Claude Code CLI.")
        }
        guard let executablePath = ClaudeCLILocator.locate(override: pathOverride) else {
            throw AIError(message: "Couldn't find the Claude Code CLI. Install it, or set a path override in Settings.")
        }

        let workDirectory = FileManager.default.temporaryDirectory
            .appendingPathComponent("com.gantlett.ai-attachments", isDirectory: true)
            .appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: workDirectory, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        defer { try? FileManager.default.removeItem(at: workDirectory) }

        var imagePaths: [String] = []
        for (index, image) in request.images.enumerated() {
            guard let data = Data(base64Encoded: image.base64Data) else { continue }
            let ext = image.mediaType == "image/png" ? "png" : "jpg"
            let fileURL = workDirectory.appendingPathComponent("attachment-\(index).\(ext)")
            try data.write(to: fileURL, options: [.atomic])
            try FileManager.default.setAttributes([.posixPermissions: 0o600], ofItemAtPath: fileURL.path)
            imagePaths.append(fileURL.path)
        }

        let prompt = buildPrompt(request, imagePaths: imagePaths)
        var codebase: URL?
        if let path = request.codebasePath {
            var isDirectory: ObjCBool = false
            guard FileManager.default.fileExists(atPath: path, isDirectory: &isDirectory), isDirectory.boolValue else {
                throw AIError(message: "The attached codebase folder \(path) can't be found. Attach it again, or remove it.")
            }
            codebase = URL(fileURLWithPath: path, isDirectory: true)
        }
        let timeout: TimeInterval = codebase == nil ? 300 : 1800

        let onProgress = request.onProgress
        let root = codebase?.path
        let result = try await ProcessRunner.run(
            executablePath: executablePath,
            arguments: ["-p", prompt]
                + cliOptions(readsImages: !imagePaths.isEmpty, codebase: codebase, workDirectory: workDirectory)
                + ["--model", modelID],
            currentDirectory: codebase ?? workDirectory,
            timeout: timeout,
            onStdoutLine: { line in
                if let onProgress, let step = progressStep(line, root: root) { onProgress(step) }
            }
        )

        if result.timedOut {
            throw AIError(message: "The Claude Code CLI timed out after \(Int(timeout / 60)) minutes.")
        }

        // --output-format stream-json writes one event per line and ends with
        // a "result" event holding the reply. Unwrap it, then run the
        // extractor on the *decoded* result text. Never run it on the raw
        // event text directly -- the envelope's own JSON has no "operations"
        // key, and the inner JSON is only real nested JSON once its
        // \-escapes have been interpreted by a real decode.
        let resultEvent = result.stdout.split(separator: "\n").reversed().lazy.compactMap { line in
            (try? JSONSerialization.jsonObject(with: Data(line.utf8))) as? [String: Any]
        }.first { $0["type"] as? String == "result" }
        guard result.exitCode == 0, resultEvent?["is_error"] as? Bool != true else {
            let detail = (resultEvent?["result"] as? String).map { String($0) }
                ?? (result.stderr.isEmpty ? String(result.stdout.suffix(500)) : result.stderr)
            throw AIError(message: "The Claude Code CLI exited with an error: \(detail.prefix(500))")
        }
        guard let resultText = resultEvent?["result"] as? String else {
            throw AIError(message: "Unexpected output from the Claude Code CLI: \(result.stdout.suffix(500))")
        }

        let batch = JSONExtractor.firstBatch(in: resultText)
        return AITurnResponse(assistantText: resultText, batch: batch)
    }

    /// Claude Code is a coding agent by default: its own system prompt tells the model it works
    /// in a directory with file, shell, and web tools, so asked to "plan a port of X", it went
    /// looking for X's source. Here it is the chart assistant and nothing else. The chart
    /// assistant's instructions replace that system prompt, and every tool is switched off
    /// except what the turn needs: Read for an attached image, which it can only reach inside
    /// the private working directory, and Read, Glob, and Grep over an attached codebase, which
    /// becomes the working directory. Nothing can write or run. Only the person's own settings
    /// load, not the codebase's, so a repository's hooks and permissions don't come along (its
    /// CLAUDE.md is read as a file instead). Nothing is added to the person's Claude Code session
    /// history, and no MCP servers or slash commands are loaded.
    private static func cliOptions(readsImages: Bool, codebase: URL?, workDirectory: URL) -> [String] {
        var systemPrompt = AIPromptBuilder.systemPrompt
        var tools = readsImages ? "Read" : ""
        var options: [String] = []
        if let codebase {
            systemPrompt += "\n\n" + AIPromptBuilder.codebaseInstructions(path: codebase.path)
            tools = "Read,Glob,Grep"
            if readsImages { options += ["--add-dir", workDirectory.path] }
        }
        systemPrompt += "\n\n" + AIPromptBuilder.cliResponseFormatInstructions
        return options + [
            "--system-prompt", systemPrompt,
            "--tools", tools,
            "--setting-sources", "user",
            "--no-session-persistence", "--strict-mcp-config", "--disable-slash-commands",
            "--output-format", "stream-json", "--verbose",
        ]
    }

    /// What one stream-json event says the CLI is doing, in the person's words, when it's
    /// a tool call worth showing: "Reading Sources/App.swift", "Searching for “Scheduler”".
    static func progressStep(_ line: String, root: String?) -> String? {
        guard let event = (try? JSONSerialization.jsonObject(with: Data(line.utf8))) as? [String: Any],
              event["type"] as? String == "assistant",
              let message = event["message"] as? [String: Any],
              let content = message["content"] as? [[String: Any]]
        else { return nil }
        func relative(_ path: String) -> String {
            guard let root, path.hasPrefix(root + "/") else { return path }
            return String(path.dropFirst(root.count + 1))
        }
        for block in content.reversed() where block["type"] as? String == "tool_use" {
            let input = block["input"] as? [String: Any] ?? [:]
            switch block["name"] as? String {
            case "Read": return "Reading \(relative(input["file_path"] as? String ?? "a file"))"
            case "Glob": return "Looking for \(input["pattern"] as? String ?? "files")"
            case "Grep": return "Searching for “\(input["pattern"] as? String ?? "")”"
            default: continue
            }
        }
        return nil
    }

    private static func buildPrompt(_ request: AITurnRequest, imagePaths: [String]) -> String {
        var parts: [String] = []
        if !request.history.isEmpty {
            let historyText = request.history
                .map { "\($0.role.rawValue.capitalized): \($0.text)" }
                .joined(separator: "\n\n")
            parts.append("Conversation so far:\n\(historyText)")
        }
        if !imagePaths.isEmpty {
            parts.append("Attached image file(s) (read these from disk): \(imagePaths.joined(separator: ", "))")
        }
        parts.append("Current chart state:\n\(request.chartStateJSON)")
        parts.append("User: \(request.userText)")
        return parts.joined(separator: "\n\n---\n\n")
    }
}

#endif
