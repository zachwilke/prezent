import XCTest
@testable import PrezentApp

@MainActor
final class AppUpdaterTests: XCTestCase {
    /// Outside a release bundle (here: the xctest runner, like `swift run`) there is no feed URL or public
    /// key, so the updater must never start, check, or show anything.
    func testUpdaterStaysOffOutsideAReleaseBundle() {
        let updater = AppUpdater()
        XCTAssertFalse(updater.isAvailable)
        var asked = false
        updater.start { asked = true; return false }
        updater.checkForUpdates()
        XCTAssertFalse(updater.canCheckForUpdates)
        XCTAssertFalse(asked)
        XCTAssertEqual(updater.pendingUpdateVersion, "")
    }
}
