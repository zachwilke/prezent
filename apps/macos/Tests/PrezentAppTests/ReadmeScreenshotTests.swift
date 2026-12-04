import AppKit
import CPrezentEngine
import SwiftUI
import XCTest
@testable import PrezentApp

/// Regenerates the README screenshots off-screen on a throw-away library (never the real one).
/// Skipped unless PREZENT_SCREENSHOTS_DIR is set:
///   PREZENT_SCREENSHOTS_DIR=$PWD/docs/screenshots swift test --package-path apps/macos --filter ReadmeScreenshotTests
@MainActor
final class ReadmeScreenshotTests: XCTestCase {
    private var outDir: URL!
    private var store: EngineStore!
    private var tempDir: URL!

    override func setUp() async throws {
        guard let dir = ProcessInfo.processInfo.environment["PREZENT_SCREENSHOTS_DIR"], !dir.isEmpty else {
            throw XCTSkip("Set PREZENT_SCREENSHOTS_DIR to regenerate the README screenshots.")
        }
        outDir = URL(fileURLWithPath: dir, isDirectory: true)
        try FileManager.default.createDirectory(at: outDir, withIntermediateDirectories: true)
        tempDir = FileManager.default.temporaryDirectory.appendingPathComponent("prezent-shots-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
        store = EngineStore(dbPathOverride: tempDir.appendingPathComponent("prezent.sqlite3").path)
        pump(1.0)
    }

    override func tearDown() async throws {
        store = nil
        if let tempDir { try? FileManager.default.removeItem(at: tempDir) }
    }

    private func pump(_ seconds: TimeInterval) {
        RunLoop.main.run(until: Date().addingTimeInterval(seconds))
    }

    /// Renders `view` off-screen at 2x and writes it as a PNG. `before` runs once the view is on its window
    /// (after its onAppear work), so state staged there is what gets captured.
    private func snapshot<V: View>(_ view: V, size: CGSize, name: String, settle: TimeInterval = 2.0,
                                   before: (() -> Void)? = nil) throws {
        let window = NSWindow(contentRect: NSRect(origin: .zero, size: size),
                              styleMask: [.titled], backing: .buffered, defer: false)
        window.isReleasedWhenClosed = false
        window.appearance = NSAppearance(named: .darkAqua)
        let host = NSHostingView(rootView: view.frame(width: size.width, height: size.height))
        host.frame = NSRect(origin: .zero, size: size)
        window.contentView = host
        host.layoutSubtreeIfNeeded()
        pump(settle)
        if let before {
            before()
            pump(0.5)
        }
        host.layoutSubtreeIfNeeded()
        host.display()
        guard let rep = NSBitmapImageRep(
            bitmapDataPlanes: nil, pixelsWide: Int(size.width * 2), pixelsHigh: Int(size.height * 2),
            bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
            colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0) else {
            XCTFail("no bitmap for \(name)"); return
        }
        rep.size = size  // 2 pixels per point
        host.cacheDisplay(in: host.bounds, to: rep)
        guard let png = rep.representation(using: .png, properties: [:]) else {
            XCTFail("no PNG for \(name)"); return
        }
        try png.write(to: outDir.appendingPathComponent(name))
        window.close()
    }

    /// Screen Positioning Studio with the A/V sync calibration panel open on the main screen: picture delay,
    /// stream audio delay and a finished automatic measurement (demo devices and a sample result).
    func testAvSyncCalibrationPanel() throws {
        let screenId = "screen_main"
        store.setStreamAudioDelayMs(40)
        var m = AvSyncMeasurementModel()
        m.state = .done
        m.beatsWanted = 10
        m.beatsElapsed = 10
        m.beatsUsed = 10
        m.audioMinusVideoMs = 46.4    // sound arrives 46.4 ms after the picture
        m.spreadMs = 1.2
        // suggest_av_delays(0, 0, 46.4, 60 Hz): 3 frames of picture delay, 4 ms of audio delay.
        m.suggestedVideoDelayMs = 50
        m.suggestedAudioDelayMs = 4
        m.message = "Measured over 10 beats."
        try snapshot(ScreenPositioningStudioView(store: store), size: CGSize(width: 1180, height: 1500),
                     name: "av-sync-calibration.png") {
            // The first call shows the panel (whose onAppear lists the real devices); the second, after it has
            // appeared, replaces them with the demo devices and the sample result.
            self.store.stageAvSyncPreviewForScreenshots(screenId: screenId, effectiveVideoDelayMs: 0, measurement: m)
            self.pump(1.0)
            self.store.stageAvSyncPreviewForScreenshots(screenId: screenId, effectiveVideoDelayMs: 0, measurement: m)
        }
    }

    /// The A/V sync test pattern itself, exported by the engine exactly as projected.
    func testAvSyncTestPattern() throws {
        let path = outDir.appendingPathComponent("av-sync-test-pattern.png").path
        XCTAssertEqual(prezent_render_export_test_pattern_png(8, 1920, 1080, "Main Sanctuary", path), PREZENT_OK)
    }
}
