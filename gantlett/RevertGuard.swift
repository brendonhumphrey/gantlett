#if os(macOS)
import AppKit
import SwiftUI

/// Keeps File ▸ Revert To from reaching the document system, whose revert
/// hangs the app on macOS 27.2: reverting, or showing an older version, has
/// AppKit read a file on the main thread, and SwiftUI's
/// `URLPlatformDocument.read` then blocks that thread waiting for work that
/// needs it (see `FileChangeMonitor` for the same bug reached another way).
///
/// The system still builds the Revert To submenu, which it does around the
/// document the revert action would reach, so a `RevertGuard` in each
/// window's responder chain stays out of the way while a menu is open. Once
/// it closes, which is when a chosen item's action is sent, the guard takes
/// the revert actions ahead of the document: Last Saved, Last Opened, and
/// Previous Save run `revert` with the version chosen, which the app reads
/// itself, and Browse All Versions… explains that it's unavailable, since
/// the browser can't show a version without the hanging read. Once the OS
/// is fixed, removing `.revertsThroughApp` restores the system's own
/// behaviour.
extension View {
    /// `revert` receives the older version chosen, or nil for the last saved one.
    func revertsThroughApp(_ revert: @escaping (NSFileVersion?) -> Void) -> some View {
        background(RevertGuardInstaller(revert: revert))
    }
}

private let revertAction = Selector(("revertDocumentToSaved:"))
private let browseAction = Selector(("browseDocumentVersions:"))

private struct RevertGuardInstaller: NSViewRepresentable {
    var revert: (NSFileVersion?) -> Void

    func makeNSView(context: Context) -> InstallerView {
        let view = InstallerView()
        view.responder.revert = revert
        return view
    }

    func updateNSView(_ view: InstallerView, context: Context) {
        view.responder.revert = revert
    }

    static func dismantleNSView(_ view: InstallerView, coordinator: ()) {
        view.responder.uninstall()
    }

    final class InstallerView: NSView {
        let responder = RevertGuard()

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            responder.install(in: window)
        }
    }
}

/// One window's answer to Revert To. SwiftUI's window hands document actions
/// to the document itself (as a supplemental target), so the guard sits just
/// before the window in the responder chain, after the window's root view
/// controller. SwiftUI rewires that chain, so the guard's place is checked
/// again whenever a menu opens.
private final class RevertGuard: NSResponder {
    var revert: (NSFileVersion?) -> Void = { _ in }
    private weak var window: NSWindow?

    private static let all = NSHashTable<RevertGuard>.weakObjects()
    private static var menuIsOpen = false
    private static var observers: [NSObjectProtocol] = []

    func install(in window: NSWindow?) {
        uninstall()
        self.window = window
        Self.all.add(self)
        Self.watchMenus()
        reseat()
    }

    func uninstall() {
        if let controller = window?.contentViewController, controller.nextResponder === self {
            controller.nextResponder = nextResponder
        }
        window = nil
        Self.all.remove(self)
    }

    private func reseat() {
        guard let controller = window?.contentViewController, controller.nextResponder !== self else { return }
        nextResponder = controller.nextResponder
        controller.nextResponder = self
    }

    private static func watchMenus() {
        guard observers.isEmpty else { return }
        let center = NotificationCenter.default
        observers.append(center.addObserver(forName: NSMenu.didBeginTrackingNotification, object: nil, queue: .main) { note in
            MainActor.assumeIsolated {
                guard note.object as? NSMenu === NSApp.mainMenu else { return }
                menuIsOpen = true
                all.allObjects.forEach { $0.reseat() }
            }
        })
        observers.append(center.addObserver(forName: NSMenu.didEndTrackingNotification, object: nil, queue: .main) { note in
            MainActor.assumeIsolated {
                guard note.object as? NSMenu === NSApp.mainMenu else { return }
                menuIsOpen = false
            }
        })
    }

    override func responds(to selector: Selector!) -> Bool {
        if selector == revertAction || selector == browseAction { return !Self.menuIsOpen }
        return super.responds(to: selector)
    }

    @objc func revertDocumentToSaved(_ sender: Any?) {
        revert((sender as? NSMenuItem)?.representedObject as? NSFileVersion)
    }

    @objc func browseDocumentVersions(_ sender: Any?) {
        guard let window else { return }
        let alert = NSAlert()
        alert.messageText = "Browsing versions isn't available"
        alert.informativeText = "On this version of macOS, showing an earlier version of a chart stops Gantlett responding. Revert To still offers the last saved and last opened versions."
        alert.beginSheetModal(for: window)
    }
}
#endif
