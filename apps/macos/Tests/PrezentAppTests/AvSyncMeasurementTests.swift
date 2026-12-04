import CPrezentEngine
import Foundation
import XCTest
@testable import PrezentApp

/// Pure helpers only: no EngineStore, no renderer, no capture devices.
final class AvSyncMeasurementTests: XCTestCase {
    func testOffsetSummaryWordsAndInSyncTolerance() {
        XCTAssertEqual(AvSyncText.offsetSummary(audioMinusVideoMs: 42.4), "Sound arrives 42 ms after the picture")
        XCTAssertEqual(AvSyncText.offsetSummary(audioMinusVideoMs: -17.6), "Sound arrives 18 ms before the picture")
        XCTAssertEqual(AvSyncText.offsetSummary(audioMinusVideoMs: 2.4), "Sound and picture are in sync (within 2 ms)")
        XCTAssertEqual(AvSyncText.offsetSummary(audioMinusVideoMs: -1.9), "Sound and picture are in sync (within 2 ms)")
        XCTAssertEqual(AvSyncText.offsetSummary(audioMinusVideoMs: 2.6), "Sound arrives 3 ms after the picture")
        XCTAssertEqual(AvSyncText.offsetSummary(audioMinusVideoMs: .nan), "No result")
    }

    func testSpreadProgressAndApplyTitle() {
        XCTAssertEqual(AvSyncText.spread(3.6), "±4 ms")
        XCTAssertEqual(AvSyncText.spread(.infinity), "±0 ms")
        XCTAssertEqual(AvSyncText.progress(elapsed: 3, wanted: 10), "Beat 3 of 10")
        XCTAssertEqual(AvSyncText.progress(elapsed: 12, wanted: 10), "Beat 10 of 10")
        XCTAssertEqual(AvSyncText.applyTitle(audioMs: 80, videoMs: 0), "Apply: audio delay 80 ms, picture delay 0 ms")
    }

    func testAppliedDelayFramesText() {
        XCTAssertEqual(AvSyncText.appliedDelay(effectiveMs: 33, refreshHz: 60), "applied: 33 ms (2 frames)")
        XCTAssertEqual(AvSyncText.appliedDelay(effectiveMs: 17, refreshHz: 60), "applied: 17 ms (1 frame)")
        XCTAssertEqual(AvSyncText.appliedDelay(effectiveMs: 0, refreshHz: 50), "applied: 0 ms (0 frames)")
        XCTAssertEqual(AvSyncText.appliedDelay(effectiveMs: 40, refreshHz: 0), "applied: 40 ms")
        XCTAssertEqual(AvSyncText.appliedDelay(effectiveMs: -5, refreshHz: 0), "applied: 0 ms")
    }

    func testCameraResolutionNoteOnlyWhenCoarse() {
        XCTAssertNil(AvSyncText.cameraResolutionNote(0))
        XCTAssertNil(AvSyncText.cameraResolutionNote(4))
        XCTAssertNil(AvSyncText.cameraResolutionNote(.nan))
        XCTAssertTrue(AvSyncText.cameraResolutionNote(8.3)?.contains("about 8 ms") == true)
    }

    func testFixedStringDecodingIsBoundedAndUtf8Safe() {
        var m = PrezentAvSyncMeasurement()
        XCTAssertEqual(CFixedString.decode(m.message), "")

        write("Sound late ✓", into: &m.message)
        XCTAssertEqual(CFixedString.decode(m.message), "Sound late ✓")

        // No NUL at all: stops at the end of the 256-byte buffer instead of reading past it.
        withUnsafeMutableBytes(of: &m.message) { raw in
            for i in raw.indices { raw[i] = UInt8(ascii: "A") }
        }
        XCTAssertEqual(CFixedString.decode(m.message), String(repeating: "A", count: 256))

        // Invalid UTF-8 is replaced, not trapped on.
        withUnsafeMutableBytes(of: &m.message) { raw in
            raw[0] = 0xFF; raw[1] = UInt8(ascii: "x"); raw[2] = 0
        }
        XCTAssertEqual(CFixedString.decode(m.message), "\u{FFFD}x")
    }

    func testMeasurementAndDeviceModelsFromCStructs() {
        var c = PrezentAvSyncMeasurement()
        c.state = Int32(PREZENT_AV_SYNC_MEASURE_DONE.rawValue)
        c.beats_wanted = 10
        c.beats_elapsed = 10
        c.beats_used = 9
        c.audio_minus_video_ms = 42
        c.spread_ms = 3
        c.camera_resolution_ms = 8.3
        c.suggested_audio_delay_ms = 0
        c.suggested_video_delay_ms = 42
        c.out_of_range = 0
        write("  Done  \n", into: &c.message)
        let model = AvSyncMeasurementModel(c)
        XCTAssertEqual(model.state, .done)
        XCTAssertEqual(model.beatsUsed, 9)
        XCTAssertEqual(model.suggestedVideoDelayMs, 42)
        XCTAssertFalse(model.outOfRange)
        XCTAssertEqual(model.message, "Done")
        XCTAssertEqual(AvSyncMeasureState(rawValue: Int32(PREZENT_AV_SYNC_MEASURE_IDLE.rawValue)), .idle)
        XCTAssertEqual(AvSyncMeasureState(rawValue: Int32(PREZENT_AV_SYNC_MEASURE_RUNNING.rawValue)), .running)
        XCTAssertEqual(AvSyncMeasureState(rawValue: Int32(PREZENT_AV_SYNC_MEASURE_FAILED.rawValue)), .failed)

        var d = PrezentCaptureDeviceInfo()
        write("cam-123", into: &d.unique_id)
        d.is_video = 1
        let unnamed = AvCaptureDeviceOption(d)
        XCTAssertEqual(unnamed.id, "cam-123")
        XCTAssertEqual(unnamed.name, "cam-123")
        XCTAssertTrue(unnamed.isVideo)
        write("iPhone Camera", into: &d.name)
        XCTAssertEqual(AvCaptureDeviceOption(d).name, "iPhone Camera")
    }

    private func write<T>(_ text: String, into tuple: inout T) {
        withUnsafeMutableBytes(of: &tuple) { raw in
            for i in raw.indices { raw[i] = 0 }
            let bytes = Array(text.utf8.prefix(raw.count - 1))
            for (i, b) in bytes.enumerated() { raw[i] = b }
        }
    }
}
