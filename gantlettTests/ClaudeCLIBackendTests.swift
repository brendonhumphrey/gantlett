import Foundation
import Testing
@testable import gantlett

/// The Claude Code CLI backend, run against a stand-in `claude`: a shell script that records
/// how it was started and answers with canned stream-json. No model and no network, so these
/// pin down the invocation, the reply parsing, the progress lines, and cancelling.
@MainActor
struct ClaudeCLIBackendTests {
    private static let resultReply = #"""
        {"type":"assistant","message":{"content":[{"type":"tool_use","name":"Read","input":{"file_path":"@ROOT@/src/main.swift"}}]}}
        {"type":"assistant","message":{"content":[{"type":"tool_use","name":"Grep","input":{"pattern":"Scheduler"}}]}}
        {"type":"result","subtype":"success","is_error":false,"result":"Planned it.\n\n```json\n{\"summary\":\"Planned\",\"operations\":[{\"op\":\"addItem\",\"kind\":\"task\",\"name\":\"Port\"}]}\n```"}
        """#

    @Test func runsAsTheChartAssistantWithNoTools() async throws {
        let cli = try FakeCLI(reply: Self.resultReply)
        let response = try await cli.backend.send(request())
        #expect(response.batch?.operations.first?.name == "Port")
        #expect(JSONExtractor.prose(in: response.assistantText) == "Planned it.")

        let args = try cli.arguments()
        #expect(args.first == "-p")
        #expect(args[1].contains("Current chart state:"))
        #expect(!args[1].contains(AIPromptBuilder.systemPrompt))     // instructions go in the system prompt
        #expect(args.value(after: "--system-prompt")?.hasPrefix(AIPromptBuilder.systemPrompt) == true)
        #expect(args.value(after: "--system-prompt")?.contains("Response format:") == true)
        #expect(args.value(after: "--tools") == "")
        #expect(args.value(after: "--setting-sources") == "user")
        #expect(args.value(after: "--output-format") == "stream-json")
        for flag in ["--verbose", "--no-session-persistence", "--strict-mcp-config", "--disable-slash-commands"] {
            #expect(args.contains(flag), "\(flag)")
        }
        #expect(!args.contains("--add-dir"))
        #expect(try cli.workingDirectory() != FileManager.default.currentDirectoryPath)
    }

    @Test func readsAnAttachedCodebaseAndSaysWhatItsReading() async throws {
        let root = try TestSupport.temporaryDirectory()
        let cli = try FakeCLI(reply: Self.resultReply.replacingOccurrences(of: "@ROOT@", with: root.path))
        let steps = StepRecorder()
        var turn = request()
        turn.codebasePath = root.path
        turn.onProgress = { steps.record($0) }
        _ = try await cli.backend.send(turn)

        let args = try cli.arguments()
        #expect(args.value(after: "--tools") == "Read,Glob,Grep")
        #expect(args.value(after: "--system-prompt")?.contains(AIPromptBuilder.codebaseInstructions(path: root.path)) == true)
        #expect(URL(fileURLWithPath: try cli.workingDirectory()).resolvingSymlinksInPath() == root.resolvingSymlinksInPath())
        #expect(steps.all == ["Reading src/main.swift", "Searching for “Scheduler”"])
    }

    @Test func aMissingCodebaseIsReported() async throws {
        let cli = try FakeCLI(reply: Self.resultReply)
        var turn = request()
        turn.codebasePath = "/nonexistent/\(UUID())"
        let error = await #expect(throws: AIError.self) { try await cli.backend.send(turn) }
        #expect(error?.message.contains("can't be found") == true)
    }

    @Test func anErrorResultIsReported() async throws {
        let cli = try FakeCLI(reply: #"{"type":"result","subtype":"error","is_error":true,"result":"Credit balance is too low"}"#)
        let error = await #expect(throws: AIError.self) { try await cli.backend.send(request()) }
        #expect(error?.message.contains("Credit balance is too low") == true)
    }

    /// Cancelling the turn stops the CLI, rather than leaving it running unseen until its timeout.
    @Test func cancellingStopsTheProcess() async throws {
        let cli = try FakeCLI(reply: "", sleepSeconds: 30)
        let backend = cli.backend
        let turn = request()
        let task = Task { try await backend.send(turn) }
        var pid: pid_t?
        for _ in 0..<200 where pid == nil {
            try await Task.sleep(for: .milliseconds(10))
            pid = try? cli.pid()
        }
        let running = try #require(pid)
        task.cancel()
        _ = await task.result
        try await Task.sleep(for: .milliseconds(300))
        #expect(kill(running, 0) != 0)                              // gone
    }

    @Test func progressStepsReadToolCalls() {
        let read = #"{"type":"assistant","message":{"content":[{"type":"tool_use","name":"Read","input":{"file_path":"/src/app/main.cpp"}}]}}"#
        #expect(ClaudeCLIBackend.progressStep(read, root: "/src/app") == "Reading main.cpp")
        let glob = #"{"type":"assistant","message":{"content":[{"type":"tool_use","name":"Glob","input":{"pattern":"**/*.swift"}}]}}"#
        #expect(ClaudeCLIBackend.progressStep(glob, root: nil) == "Looking for **/*.swift")
        #expect(ClaudeCLIBackend.progressStep(#"{"type":"result","result":"x"}"#, root: nil) == nil)
        #expect(ClaudeCLIBackend.progressStep("not json", root: nil) == nil)
    }

    private func request() -> AITurnRequest {
        AITurnRequest(systemPrompt: AIPromptBuilder.systemPrompt, history: [], userText: "Plan a port",
                      chartStateJSON: #"{"items":[]}"#, images: [],
                      settings: AISettingsSnapshot(backendKind: .claudeCLI, modelID: "test", cliPathOverride: nil, apiKey: nil))
    }
}

/// A stand-in `claude` in a temporary folder. It writes its arguments (NUL-separated), working
/// directory, and process id beside itself, then prints `reply` or sleeps.
nonisolated struct FakeCLI {
    let folder: URL
    let backend: ClaudeCLIBackend

    init(reply: String, sleepSeconds: Int = 0) throws {
        folder = try TestSupport.temporaryDirectory()
        let replyFile = folder.appendingPathComponent("reply.jsonl")
        try reply.write(to: replyFile, atomically: true, encoding: .utf8)
        let script = folder.appendingPathComponent("claude")
        try """
            #!/bin/sh
            echo $$ > '\(folder.path)/pid'
            pwd -P > '\(folder.path)/cwd'
            for a in "$@"; do printf '%s\\0' "$a"; done > '\(folder.path)/args'
            [ \(sleepSeconds) -gt 0 ] && sleep \(sleepSeconds)
            cat '\(replyFile.path)'
            """.write(to: script, atomically: true, encoding: .utf8)
        try FileManager.default.setAttributes([.posixPermissions: 0o755], ofItemAtPath: script.path)
        backend = ClaudeCLIBackend(pathOverride: script.path, modelID: "test")
    }

    func arguments() throws -> [String] {
        let data = try Data(contentsOf: folder.appendingPathComponent("args"))
        var parts = data.split(separator: 0, omittingEmptySubsequences: false).map { String(decoding: $0, as: UTF8.self) }
        if parts.last == "" { parts.removeLast() }
        return parts
    }

    func workingDirectory() throws -> String {
        try String(contentsOf: folder.appendingPathComponent("cwd"), encoding: .utf8).trimmingCharacters(in: .whitespacesAndNewlines)
    }

    func pid() throws -> pid_t {
        let text = try String(contentsOf: folder.appendingPathComponent("pid"), encoding: .utf8)
        guard let value = pid_t(text.trimmingCharacters(in: .whitespacesAndNewlines)) else { throw CocoaError(.fileReadCorruptFile) }
        return value
    }
}

nonisolated final class StepRecorder: @unchecked Sendable {
    private let lock = NSLock()
    private var steps: [String] = []
    var all: [String] { lock.withLock { steps } }
    func record(_ step: String) { lock.withLock { steps.append(step) } }
}

extension Array where Element == String {
    /// The argument following a flag.
    func value(after flag: String) -> String? {
        guard let index = firstIndex(of: flag), index + 1 < count else { return nil }
        return self[index + 1]
    }
}
