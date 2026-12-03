import Foundation

/// Counts detached calls that are inside the core right now. A job is entered on the main actor
/// before it is detached and left on its worker thread the moment the core call returns, so
/// shutdown can see (and wait for) it without depending on the main-actor code that runs afterwards.
final class CoreJobTracker: @unchecked Sendable {
    private let lock = NSLock()
    private var active = 0

    func enter() {
        lock.lock()
        active += 1
        lock.unlock()
    }

    func leave() {
        lock.lock()
        active = max(0, active - 1)
        lock.unlock()
    }

    var isIdle: Bool {
        lock.lock()
        defer { lock.unlock() }
        return active == 0
    }
}
