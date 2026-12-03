import AppKit
import SwiftUI

/// Quit handling. SwiftUI never runs EngineStore.deinit at process exit, so without this a running
/// program recording was left unfinalised and the audience output vanished without a question.
@MainActor
final class PrezentAppDelegate: NSObject, NSApplicationDelegate {
    weak var store: EngineStore?

    /// How long an unanswered "Quit Prezent?" may hold up a log out / restart / shut down.
    private static let systemQuitGraceSeconds: TimeInterval = 20
    private var systemPowerOffRequestedAt: Date?
    private var powerOffObserver: NSObjectProtocol?

    func applicationDidFinishLaunching(_ notification: Notification) {
        // When launched as a bare SwiftPM binary (`swift run` / `.build/debug/PrezentApp`), macOS
        // defaults the process to `.prohibited` (hidden, no Dock icon, no menu bar) and shows a
        // generic `exec` icon. Promote to a regular foreground app and set the Prezent Dock icon.
        if NSApp.activationPolicy() != .regular {
            NSApp.setActivationPolicy(.regular)
        }
        if Bundle.main.bundleURL.pathExtension != "app", let icon = Self.makeDevelopmentDockIcon() {
            NSApp.applicationIconImage = icon
        }
        NSApp.activate(ignoringOtherApps: true)
        DispatchQueue.main.async {
            NSApp.activate(ignoringOtherApps: true)
            for window in NSApp.windows where window.canBecomeMain {
                window.makeKeyAndOrderFront(nil)
            }
        }

        // Second signal for "the system is asking us to quit" (see quitWasRequestedBySystem).
        powerOffObserver = NSWorkspace.shared.notificationCenter.addObserver(
            forName: NSWorkspace.willPowerOffNotification, object: nil, queue: .main
        ) { [weak self] _ in
            MainActor.assumeIsolated { self?.systemPowerOffRequestedAt = Date() }
        }
    }

    private static func makeDevelopmentDockIcon() -> NSImage? {
        // Prefer the official generated .icns when launched from a repo checkout; otherwise render
        // the vector PrezentPrismMark directly so the Dock icon never falls back to `exec`.
        if var dir = Bundle.main.executableURL?.deletingLastPathComponent() {
            for _ in 0..<8 {
                let candidate = dir.appendingPathComponent("assets/brand/generated/macos/Prezent.icns")
                if let icns = NSImage(contentsOf: candidate) {
                    return icns
                }
                let parent = dir.deletingLastPathComponent()
                if parent.path == dir.path { break }
                dir = parent
            }
        }
        let renderer = ImageRenderer(content: PrezentPrismMark(size: 512, showContainer: true))
        renderer.scale = 2.0
        return renderer.nsImage
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard let store, let warning = store.terminationWarning() else { return .terminateNow }
        let unattended = quitWasRequestedBySystem()
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Quit Prezent?"
        alert.informativeText = warning
        // Default (Return) keeps the show running: an accidental ⌘Q must not black out the room.
        alert.addButton(withTitle: "Keep Running")
        alert.addButton(withTitle: "Quit")
        var timeout: Timer?
        if unattended {
            // Nobody may be at the desk when the Mac logs out or shuts down: an unanswered question
            // must not hang the system. Quit by ourselves; the recording is finalised on the way out.
            alert.informativeText = warning + "\n\nThe Mac is logging out, restarting or shutting down. Prezent will quit by itself in \(Int(Self.systemQuitGraceSeconds)) seconds unless you choose Keep Running."
            let timer = Timer(timeInterval: Self.systemQuitGraceSeconds, repeats: false) { _ in
                MainActor.assumeIsolated { NSApp.abortModal() }
            }
            RunLoop.main.add(timer, forMode: .common)   // .common includes the alert's modal mode
            timeout = timer
        }
        NSApp.activate(ignoringOtherApps: true)
        let response = alert.runModal()
        timeout?.invalidate()
        alert.window.orderOut(nil)
        let quit = response == .alertSecondButtonReturn || (unattended && response == .abort)
        return quit ? .terminateNow : .terminateCancel
    }

    func applicationWillTerminate(_ notification: Notification) {
        guard let store else { return }
        // Shutdown waits a few seconds for a running import / export; show why nothing happens.
        let panel = store.hasBackgroundCoreJobs ? Self.makeFinishingPanel() : nil
        panel?.orderFrontRegardless()
        store.shutDownForTermination()
        panel?.orderOut(nil)
    }

    /// loginwindow tags the quit event it sends for log out / restart / shut down with a reason
    /// (kAEQuitReason); a ⌘Q or Dock quit has none. The power-off notification covers the case
    /// where the event is not the current one when we are asked.
    private func quitWasRequestedBySystem() -> Bool {
        let quitReasonKeyword: AEKeyword = 0x7768_793F   // 'why?' == kAEQuitReason
        if NSAppleEventManager.shared().currentAppleEvent?.attributeDescriptor(forKeyword: quitReasonKeyword) != nil {
            return true
        }
        if let requested = systemPowerOffRequestedAt, Date().timeIntervalSince(requested) < 120 {
            return true
        }
        return false
    }

    private static func makeFinishingPanel() -> NSPanel {
        let spinner = NSProgressIndicator()
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.startAnimation(nil)
        let label = NSTextField(labelWithString: "Finishing import… Prezent will quit in a moment.")
        let stack = NSStackView(views: [spinner, label])
        stack.orientation = .horizontal
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 18, left: 20, bottom: 18, right: 20)
        let panel = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 380, height: 64),
            styleMask: [.titled],
            backing: .buffered,
            defer: false
        )
        panel.title = "Prezent"
        panel.isReleasedWhenClosed = false
        panel.level = .modalPanel
        panel.contentView = stack
        panel.center()
        return panel
    }
}
