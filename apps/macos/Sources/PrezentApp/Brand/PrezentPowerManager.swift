import Foundation
import IOKit.pwr_mgt

/// Native macOS power-management controller that prevents both display sleep/dimming
/// and idle system sleep while Prezent is open. Uses IOKit `PreventUserIdleDisplaySleep`
/// paired with `ProcessInfo.beginActivity` (preventing App Nap) and always releases cleanly
/// when toggled off or when Prezent exits.
@MainActor
final class PrezentPowerManager {
    private var assertionID: IOPMAssertionID = 0
    private var hasAssertion: Bool = false
    private var activityToken: NSObjectProtocol?

    private(set) var isAssertionActive: Bool = false

    func setPreventSleep(_ enabled: Bool) {
        if enabled {
            acquire()
        } else {
            release()
        }
    }

    private func acquire() {
        if !hasAssertion {
            var id: IOPMAssertionID = 0
            let reason = "Prezent is open - keeping computer and displays awake for live presentation" as CFString
            let rc = IOPMAssertionCreateWithName(
                kIOPMAssertionTypePreventUserIdleDisplaySleep as CFString,
                IOPMAssertionLevel(kIOPMAssertionLevelOn),
                reason,
                &id
            )
            if rc == kIOReturnSuccess {
                assertionID = id
                hasAssertion = true
            }
        }
        if activityToken == nil {
            activityToken = ProcessInfo.processInfo.beginActivity(
                options: [.idleDisplaySleepDisabled, .idleSystemSleepDisabled],
                reason: "Prezent live presentation active"
            )
        }
        isAssertionActive = hasAssertion || (activityToken != nil)
    }

    func release() {
        if hasAssertion {
            IOPMAssertionRelease(assertionID)
            assertionID = 0
            hasAssertion = false
        }
        if let token = activityToken {
            ProcessInfo.processInfo.endActivity(token)
            activityToken = nil
        }
        isAssertionActive = false
    }

    deinit {
        if hasAssertion {
            IOPMAssertionRelease(assertionID)
        }
        if let token = activityToken {
            ProcessInfo.processInfo.endActivity(token)
        }
    }
}
