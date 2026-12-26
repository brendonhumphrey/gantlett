import Foundation

// Launches a subprocess, which iPadOS doesn't allow, so the Claude
// Code CLI backend is macOS-only; the iPad uses the API-key backend.
#if os(macOS)

nonisolated struct ProcessRunResult: Sendable {
    var stdout: String
    var stderr: String
    var exitCode: Int32
    var timedOut: Bool
}

/// Runs an external executable with a hard timeout, draining stdout/stderr
/// continuously as data arrives (not just after exit) — a subprocess that
/// writes more than one pipe buffer's worth of output would otherwise
/// block forever waiting for a reader that never shows up until the
/// process has already exited, which is exactly the deadlock this avoids.
/// Split out from `ClaudeCLIBackend` so the plumbing itself is directly
/// testable against ordinary executables like `/bin/echo` and
/// `/bin/sleep`, independent of whether the Claude Code CLI is installed.
nonisolated enum ProcessRunner {
    private final class PipeAccumulator: @unchecked Sendable {
        private let lock = NSLock()
        private var data = Data()
        private var lineStart = 0
        /// Called with each complete line as it arrives, off the main thread.
        var onLine: (@Sendable (String) -> Void)?

        func attach(to pipe: Pipe) {
            pipe.fileHandleForReading.readabilityHandler = { [weak self] handle in
                let chunk = handle.availableData
                guard !chunk.isEmpty, let self else { return }
                self.lock.lock()
                self.data.append(chunk)
                var lines: [String] = []
                if self.onLine != nil {
                    while let newline = self.data[self.lineStart...].firstIndex(of: UInt8(ascii: "\n")) {
                        lines.append(String(decoding: self.data[self.lineStart..<newline], as: UTF8.self))
                        self.lineStart = newline + 1
                    }
                }
                self.lock.unlock()
                lines.forEach { self.onLine?($0) }
            }
        }

        func finish(_ pipe: Pipe) -> Data {
            pipe.fileHandleForReading.readabilityHandler = nil
            let remaining = pipe.fileHandleForReading.readDataToEndOfFile()
            lock.lock()
            data.append(remaining)
            let result = data
            lock.unlock()
            return result
        }
    }

    @concurrent
    static func run(
        executablePath: String,
        arguments: [String],
        currentDirectory: URL? = nil,
        timeout: TimeInterval,
        onStdoutLine: (@Sendable (String) -> Void)? = nil
    ) async throws -> ProcessRunResult {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: executablePath)
        process.arguments = arguments
        if let currentDirectory {
            process.currentDirectoryURL = currentDirectory
        }

        let stdoutPipe = Pipe()
        let stderrPipe = Pipe()
        process.standardOutput = stdoutPipe
        process.standardError = stderrPipe

        let stdoutAccumulator = PipeAccumulator()
        let stderrAccumulator = PipeAccumulator()
        stdoutAccumulator.onLine = onStdoutLine
        stdoutAccumulator.attach(to: stdoutPipe)
        stderrAccumulator.attach(to: stderrPipe)

        try process.run()

        // Cancelling the task stops the process too, rather than leaving it running unseen.
        let deadline = Date().addingTimeInterval(timeout)
        while process.isRunning, Date() < deadline {
            do {
                try await Task.sleep(nanoseconds: 50_000_000)
            } catch {
                process.terminate()
                stdoutPipe.fileHandleForReading.readabilityHandler = nil
                stderrPipe.fileHandleForReading.readabilityHandler = nil
                throw error
            }
        }

        var timedOut = false
        if process.isRunning {
            process.terminate()
            timedOut = true
            let killDeadline = Date().addingTimeInterval(2)
            while process.isRunning, Date() < killDeadline {
                try await Task.sleep(nanoseconds: 50_000_000)
            }
        }

        let stdoutData = stdoutAccumulator.finish(stdoutPipe)
        let stderrData = stderrAccumulator.finish(stderrPipe)

        return ProcessRunResult(
            stdout: String(data: stdoutData, encoding: .utf8) ?? "",
            stderr: String(data: stderrData, encoding: .utf8) ?? "",
            exitCode: timedOut ? -1 : process.terminationStatus,
            timedOut: timedOut
        )
    }
}

#endif
