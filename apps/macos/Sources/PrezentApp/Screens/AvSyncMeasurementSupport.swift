import CPrezentEngine
import Foundation

// MARK: - Automatic A/V sync measurement: models, text and C-string decoding

/// Decodes a fixed-size `char[N]` imported from C as a Swift tuple. Never reads past the tuple, stops at
/// the first NUL (or the end when there is none), and replaces invalid UTF-8 instead of failing.
enum CFixedString {
    static func decode<T>(_ tuple: T) -> String {
        withUnsafeBytes(of: tuple) { raw in
            String(decoding: raw.prefix(while: { $0 != 0 }), as: UTF8.self)
        }
    }
}

/// A camera or microphone the engine can measure with (prezent_render_list_capture_devices).
public struct AvCaptureDeviceOption: Identifiable, Hashable {
    public let id: String      // unique_id, passed back to the engine
    public let name: String
    public let isVideo: Bool

    init(_ c: PrezentCaptureDeviceInfo) {
        id = CFixedString.decode(c.unique_id)
        let decodedName = CFixedString.decode(c.name)
        name = decodedName.isEmpty ? id : decodedName
        isVideo = c.is_video != 0
    }

    public init(id: String, name: String, isVideo: Bool) {
        self.id = id
        self.name = name
        self.isVideo = isVideo
    }
}

public enum AvSyncMeasureState: Int32 {
    case idle = 0, running = 1, done = 2, failed = 3
}

/// Swift copy of PrezentAvSyncMeasurement; Equatable so the 3 Hz poll publishes only on change.
public struct AvSyncMeasurementModel: Equatable {
    public var state: AvSyncMeasureState = .idle
    public var beatsWanted: Int = 0
    public var beatsElapsed: Int = 0
    public var beatsUsed: Int = 0
    public var audioMinusVideoMs: Double = 0
    public var spreadMs: Double = 0
    public var cameraResolutionMs: Double = 0
    public var suggestedAudioDelayMs: Int = 0
    public var suggestedVideoDelayMs: Int = 0
    public var outOfRange: Bool = false
    public var message: String = ""

    public init() {}

    init(_ c: PrezentAvSyncMeasurement) {
        state = AvSyncMeasureState(rawValue: c.state) ?? .idle
        beatsWanted = Int(c.beats_wanted)
        beatsElapsed = Int(c.beats_elapsed)
        beatsUsed = Int(c.beats_used)
        audioMinusVideoMs = c.audio_minus_video_ms
        spreadMs = c.spread_ms
        cameraResolutionMs = c.camera_resolution_ms
        suggestedAudioDelayMs = Int(c.suggested_audio_delay_ms)
        suggestedVideoDelayMs = Int(c.suggested_video_delay_ms)
        outOfRange = c.out_of_range != 0
        message = CFixedString.decode(c.message).trimmingCharacters(in: .whitespacesAndNewlines)
    }
}

/// Operator-facing wording for the A/V sync panel (kept pure so it can be unit-tested).
enum AvSyncText {
    /// Offsets within this many ms are reported as "in sync".
    static let inSyncToleranceMs = 2

    static func offsetSummary(audioMinusVideoMs: Double) -> String {
        guard audioMinusVideoMs.isFinite else { return "No result" }
        let ms = Int(abs(audioMinusVideoMs).rounded())
        if ms <= inSyncToleranceMs { return "Sound and picture are in sync (within \(inSyncToleranceMs) ms)" }
        return "Sound arrives \(ms) ms \(audioMinusVideoMs > 0 ? "after" : "before") the picture"
    }

    static func spread(_ ms: Double) -> String {
        "±\(ms.isFinite ? Int(abs(ms).rounded()) : 0) ms"
    }

    /// "applied: 33 ms (2 frames)"; the frame count is left out when the refresh rate is unknown.
    static func appliedDelay(effectiveMs: Int, refreshHz: Int) -> String {
        let ms = max(0, effectiveMs)
        guard refreshHz > 0 else { return "applied: \(ms) ms" }
        let frames = Int((Double(ms) * Double(refreshHz) / 1000).rounded())
        return "applied: \(ms) ms (\(frames) \(frames == 1 ? "frame" : "frames"))"
    }

    static func progress(elapsed: Int, wanted: Int) -> String {
        "Beat \(min(max(0, elapsed), max(0, wanted))) of \(max(0, wanted))"
    }

    /// Shown when the camera's frame rate limits how precisely the flash could be timed.
    static func cameraResolutionNote(_ ms: Double) -> String? {
        guard ms.isFinite, ms > 4 else { return nil }
        return "The camera could only time the flash to about \(Int(ms.rounded())) ms. A faster camera (e.g. an iPhone set to 60 fps or more) gives a sharper result."
    }

    static func applyTitle(audioMs: Int, videoMs: Int) -> String {
        "Apply: audio delay \(audioMs) ms, picture delay \(videoMs) ms"
    }

    static let permissionDenied = "Prezent needs camera and microphone access to measure A/V sync. Turn on Prezent in System Settings > Privacy & Security > Camera and > Microphone, then try again."
}
