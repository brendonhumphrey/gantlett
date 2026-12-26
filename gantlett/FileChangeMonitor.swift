import Foundation

/// Tells a window when its file changes on disk, whoever changed it:
/// gantlett-mcp, a sync service, a `git checkout`, or the window's own save
/// (which `GanttDocument.externalChange(to:)` then recognises and ignores).
///
/// The document system doesn't do this itself for an ordinary write, and
/// where it does, for a write made through `NSFileCoordinator`, it reverts
/// by blocking the main thread on a read that needs the main thread, which
/// hangs the app (seen on macOS 27.2). So the window watches its file and
/// reloads it itself.
///
/// It watches the file rather than its folder, and re-attaches whenever the
/// file is replaced, since a safe save (the app's own, and gantlett-mcp's)
/// writes a new file and renames it over the old one. A burst of events is
/// reported once, after it settles.
enum FileChangeMonitor {
    static func changes(of url: URL) -> AsyncStream<Void> {
        AsyncStream { continuation in
            let watcher = Watcher(url: url) { continuation.yield() }
            continuation.onTermination = { _ in
                Task { @MainActor in watcher.stop() }
            }
            watcher.start()
        }
    }

    private final class Watcher {
        private let url: URL
        private let onChange: () -> Void
        private var source: DispatchSourceFileSystemObject?
        private var pending: DispatchWorkItem?
        private var stopped = false

        /// How long the file has to stay quiet before a change is reported.
        private static let settle: TimeInterval = 0.25
        /// How long to wait for a replaced file to reappear.
        private static let reattach: TimeInterval = 0.1

        init(url: URL, onChange: @escaping () -> Void) {
            self.url = url
            self.onChange = onChange
        }

        func start() {
            guard !stopped else { return }
            let descriptor = open(url.path, O_EVTONLY)
            guard descriptor >= 0 else {
                // Mid-replace, or gone for now: look again shortly.
                DispatchQueue.main.asyncAfter(deadline: .now() + Self.reattach) { [weak self] in self?.start() }
                return
            }
            let source = DispatchSource.makeFileSystemObjectSource(
                fileDescriptor: descriptor, eventMask: [.write, .extend, .delete, .rename, .revoke], queue: .main)
            source.setEventHandler { [weak self, unowned source] in
                MainActor.assumeIsolated { self?.handle(source.data) }
            }
            source.setCancelHandler { close(descriptor) }
            self.source = source
            source.resume()
        }

        func stop() {
            stopped = true
            pending?.cancel()
            source?.cancel()
            source = nil
        }

        private func handle(_ events: DispatchSource.FileSystemEvent) {
            if !events.isDisjoint(with: [.delete, .rename, .revoke]) {
                // The file this descriptor names is no longer the one at
                // the path. Follow the path to its replacement.
                source?.cancel()
                source = nil
                DispatchQueue.main.asyncAfter(deadline: .now() + Self.reattach) { [weak self] in self?.start() }
            }
            pending?.cancel()
            let report = DispatchWorkItem { [weak self] in
                guard let self, !self.stopped else { return }
                self.onChange()
            }
            pending = report
            DispatchQueue.main.asyncAfter(deadline: .now() + Self.settle, execute: report)
        }
    }
}
