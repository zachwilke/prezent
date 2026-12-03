import Foundation
import XCTest
@testable import PrezentApp

final class OperatorSafetyTests: XCTestCase {
    func testLibraryRecoveryNeverQuarantinesLockedOrNewerSchema() {
        let alreadyOpen = OperatorSafety.libraryRecovery(kind: .alreadyOpen, libraryFileExists: true, otherInstanceRunning: true)
        XCTAssertFalse(alreadyOpen.canQuarantine)

        let readOnly = OperatorSafety.libraryRecovery(kind: .readOnly, libraryFileExists: true, otherInstanceRunning: false)
        XCTAssertFalse(readOnly.canQuarantine)

        let newer = OperatorSafety.libraryRecovery(kind: .newerSchema, libraryFileExists: true, otherInstanceRunning: false)
        XCTAssertFalse(newer.canQuarantine)

        let corrupt = OperatorSafety.libraryRecovery(kind: .corrupt, libraryFileExists: true, otherInstanceRunning: false)
        XCTAssertTrue(corrupt.canQuarantine)
        XCTAssertTrue(corrupt.quarantineWarning.isEmpty)

        let ioErr = OperatorSafety.libraryRecovery(kind: .io, libraryFileExists: true, otherInstanceRunning: false)
        XCTAssertTrue(ioErr.canQuarantine)
        XCTAssertFalse(ioErr.quarantineWarning.isEmpty)

        let ioErrOtherRunning = OperatorSafety.libraryRecovery(kind: .io, libraryFileExists: true, otherInstanceRunning: true)
        XCTAssertFalse(ioErrOtherRunning.canQuarantine)
    }

    func testPersistenceWarningCoversTemporaryReadOnlyAndDegraded() {
        XCTAssertEqual(
            OperatorSafety.persistenceWarning(
                temporarySession: false, isInMemory: false, isReadOnly: false, isDegraded: false,
                failedWriteCount: 0, lastError: "", libraryProblem: ""
            ),
            ""
        )

        let temp = OperatorSafety.persistenceWarning(
            temporarySession: true, isInMemory: true, isReadOnly: false, isDegraded: false,
            failedWriteCount: 0, lastError: "", libraryProblem: "corrupt file", sampleContentLoaded: true
        )
        XCTAssertTrue(temp.contains("TEMPORARY SESSION"))
        XCTAssertTrue(temp.contains("corrupt file"))

        let ro = OperatorSafety.persistenceWarning(
            temporarySession: false, isInMemory: false, isReadOnly: true, isDegraded: false,
            failedWriteCount: 0, lastError: "disk locked", libraryProblem: ""
        )
        XCTAssertTrue(ro.contains("READ-ONLY"))
        XCTAssertTrue(ro.contains("disk locked"))

        let degraded = OperatorSafety.persistenceWarning(
            temporarySession: false, isInMemory: false, isReadOnly: false, isDegraded: true,
            failedWriteCount: 3, lastError: "database is locked", libraryProblem: ""
        )
        XCTAssertTrue(degraded.contains("3 failed writes"))
        XCTAssertTrue(degraded.contains("database is locked"))
    }

    func testTerminationWarningRequiresActiveRisk() {
        XCTAssertNil(OperatorSafety.terminationWarning(outputOpen: false, recording: false, streaming: false, backgroundJobRunning: false))
        let msg = OperatorSafety.terminationWarning(outputOpen: true, recording: true, streaming: false, backgroundJobRunning: true)
        XCTAssertNotNil(msg)
        XCTAssertTrue(msg!.contains("audience output"))
        XCTAssertTrue(msg!.contains("recording"))
        XCTAssertTrue(msg!.contains("import or export"))
    }

    func testNumericAndCollectionBoundsAreSafe() {
        XCTAssertEqual(OperatorSafety.clampedCount(-5, capacity: 16), 0)
        XCTAssertEqual(OperatorSafety.clampedCount(99, capacity: 16), 16)
        XCTAssertEqual(OperatorSafety.clampedCount(5, capacity: -1), 0)

        XCTAssertEqual(OperatorSafety.finiteOrZero(Double.nan), 0)
        XCTAssertEqual(OperatorSafety.finiteOrZero(Double.infinity), 0)
        XCTAssertEqual(OperatorSafety.finiteOrZero(-12.5), 0)
        XCTAssertEqual(OperatorSafety.finiteOrZero(120.0), 120.0)

        XCTAssertEqual(OperatorSafety.clampedAudioChannelCount(0), 1)
        XCTAssertEqual(OperatorSafety.clampedAudioChannelCount(nil), 4)
        XCTAssertEqual(OperatorSafety.clampedAudioChannelCount(256), 64)
    }

    func testCacheEvictionOrdersOldestFirstAndRespectsBothLimits() {
        let now = Date()
        let files = [
            OperatorSafety.CacheFile(path: "/b", bytes: 400, lastUsed: now.addingTimeInterval(-50)),
            OperatorSafety.CacheFile(path: "/a", bytes: 400, lastUsed: now.addingTimeInterval(-100)),
            OperatorSafety.CacheFile(path: "/c", bytes: 400, lastUsed: now.addingTimeInterval(-10))
        ]
        let evict = OperatorSafety.cacheFilesToEvict(files, maxBytes: 1000, maxCount: 10)
        XCTAssertEqual(evict, ["/a"])
    }

    func testNoticeHistoryDeduplicatesBackToBackAndCapsLength() {
        let t0 = Date()
        var log: [OperatorNoticeEntry] = []
        log = OperatorSafety.appendingNotice(log, text: "Disk full", date: t0, limit: 3)
        log = OperatorSafety.appendingNotice(log, text: "Disk full", date: t0.addingTimeInterval(5), limit: 3)
        XCTAssertEqual(log.count, 1)
        log = OperatorSafety.appendingNotice(log, text: "Second", date: t0.addingTimeInterval(10), limit: 3)
        log = OperatorSafety.appendingNotice(log, text: "Third", date: t0.addingTimeInterval(15), limit: 3)
        log = OperatorSafety.appendingNotice(log, text: "Fourth", date: t0.addingTimeInterval(20), limit: 3)
        XCTAssertEqual(log.map(\.text), ["Second", "Third", "Fourth"])
    }

    func testCoreJobTrackerRefcountsAndFloorsAtZero() {
        let tracker = CoreJobTracker()
        XCTAssertTrue(tracker.isIdle)
        tracker.leave()
        XCTAssertTrue(tracker.isIdle)
        tracker.enter()
        tracker.enter()
        XCTAssertFalse(tracker.isIdle)
        tracker.leave()
        XCTAssertFalse(tracker.isIdle)
        tracker.leave()
        XCTAssertTrue(tracker.isIdle)
    }

    func testBundleFolderAndRemoteUrlSanitization() {
        let folder = OperatorSafety.bundleMediaFolderName(bundlePath: "/tmp/Sunday:Service/..test.pztpkg", date: Date(timeIntervalSince1970: 0), timeZone: TimeZone(secondsFromGMT: 0)!)
        XCTAssertFalse(folder.contains("/"))
        XCTAssertFalse(folder.contains(":"))

        let remote = OperatorSafety.remoteControlURL(host: "192.168.1.5", port: 50050, token: "abc+123/xyz")
        XCTAssertEqual(remote, "http://192.168.1.5:50050/remote?token=abc%2B123%2Fxyz")
    }
}
