import XCTest
@testable import PrezentApp

@MainActor
final class TelemetryTests: XCTestCase {
    private let device = TelemetryDevice(
        osVersion: "15.2.0", cpuArch: "arm64", cpuModel: "Apple M2", cpuCores: 8, ramGB: 16,
        machineModel: "Mac14,2", gpuModel: "Apple M2", displays: ["2560x1664@60", "1920x1080@60"],
        appVersion: "1.7.0", language: "en")

    private static let commonKeys: Set<String> = [
        "distinct_id", "$process_person_profile", "$geoip_disable", "$lib", "$lib_version", "platform", "app_version"
    ]

    /// The privacy promise in docs/TELEMETRY.md, as code: these fields and no others.
    func testAppStartedSendsOnlyTheDocumentedFields() throws {
        let event = TelemetryPayload.appStarted(installId: "id", device: device, workspaceMode: "studio", now: Date())
        XCTAssertEqual(event["event"] as? String, "app_started")
        let props = try XCTUnwrap(event["properties"] as? [String: Any])
        XCTAssertEqual(Set(props.keys), Self.commonKeys.union([
            "$os", "$os_version", "cpu_arch", "cpu_model", "cpu_cores", "ram_gb", "machine_model", "gpu_model",
            "display_count", "displays", "app_language", "workspace_mode"
        ]))
        XCTAssertEqual(props["$process_person_profile"] as? Bool, false)
        XCTAssertEqual(props["$geoip_disable"] as? Bool, true)
    }

    func testDailyUsageSendsOnlyYesNoFeaturesAndBuckets() throws {
        let event = TelemetryPayload.dailyUsage(installId: "id", appVersion: "1.7.0", day: "2026-12-04",
                                                features: ["ndi_output"], maxOpenScreens: 2, librarySize: "50-199", now: Date())
        let props = try XCTUnwrap(event["properties"] as? [String: Any])
        let featureKeys = Set(TelemetryFeature.allCases.map { "used_\($0.rawValue)" })
        XCTAssertEqual(Set(props.keys), Self.commonKeys.union(featureKeys).union(["day", "max_open_screens", "library_size"]))
        XCTAssertEqual(props["used_ndi_output"] as? Bool, true)
        XCTAssertEqual(props["used_recording"] as? Bool, false)
    }

    func testLibrarySizeIsOnlyARoughBucket() {
        XCTAssertEqual(TelemetryPayload.librarySizeBucket(0, truncated: false), "0")
        XCTAssertEqual(TelemetryPayload.librarySizeBucket(49, truncated: false), "1-49")
        XCTAssertEqual(TelemetryPayload.librarySizeBucket(50, truncated: false), "50-199")
        XCTAssertEqual(TelemetryPayload.librarySizeBucket(999, truncated: false), "500-999")
        XCTAssertEqual(TelemetryPayload.librarySizeBucket(10, truncated: true), "1000+")
    }

    /// Development builds and tests never send, whatever the settings say.
    func testDevelopmentBuildsNeverSend() {
        XCTAssertFalse(TelemetryReporter().canSend)
    }

    /// Nothing from the library (here: the demo library's titles) can end up in what is sent.
    func testPreviewContainsNoLibraryContent() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("prezent-telemetry-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let defaults = try XCTUnwrap(UserDefaults(suiteName: "prezent-telemetry-tests-\(UUID().uuidString)"))
        let store = EngineStore(dbPathOverride: dir.appendingPathComponent("prezent.sqlite3").path)
        RunLoop.main.run(until: Date().addingTimeInterval(1.0))
        let preview = TelemetryReporter(defaults: defaults).preview(store: store)
        XCTAssertTrue(preview.contains("app_started") && preview.contains("daily_usage"))
        let titles = (store.libraryItems.map(\.title) + store.scheduleItems.map(\.title)).filter { $0.count > 3 }
        XCTAssertFalse(titles.isEmpty, "the demo library should give titles to check against")
        for title in titles {
            XCTAssertFalse(preview.contains(title), "telemetry must not include library title \(title)")
        }
        XCTAssertFalse(preview.contains(dir.path))
        XCTAssertFalse(preview.contains(Host.current().localizedName ?? "\u{0}"))
    }
}
