import SwiftUI

/// Sleek Operate-mode Media Transport Bar mounted beneath the Live Monitor whenever a video
/// (Foreground Announcement/Bumper or Background Motion Loop) is loaded on Layer 3.
public struct MediaTransportBarView: View {
    @ObservedObject var store: EngineStore
    @State private var isScrubbing = false
    @State private var scrubPosition: Double = 0.0

    public init(store: EngineStore) {
        self.store = store
    }

    private var mt: EngineStore.MediaTransportModel { store.mediaTransport }

    private var fileName: String {
        let raw = mt.mediaPath.isEmpty ? store.activeMediaPath : mt.mediaPath
        return raw.isEmpty ? "Active Video" : URL(fileURLWithPath: raw).lastPathComponent
    }

    private var duration: Double { max(0.0, mt.durationSec) }

    private var displayPosition: Double {
        isScrubbing ? scrubPosition : min(max(0.0, mt.positionSec), max(0.01, duration))
    }

    private func formatTime(_ seconds: Double) -> String {
        let total = max(0, Int(seconds.rounded(.down)))
        let h = total / 3600
        let m = (total % 3600) / 60
        let s = total % 60
        if h > 0 {
            return String(format: "%d:%02d:%02d", h, m, s)
        }
        return String(format: "%02d:%02d", m, s)
    }

    private var endActionLabel: String {
        switch mt.endAction {
        case 0: return "Clear"
        case 2: return "Next Slide"
        default: return "Hold Frame"
        }
    }

    public var body: some View {
        if mt.hasMedia && mt.isVideo {
            VStack(spacing: 5) {
                // Header: FG/BG badge, filename, tabular timecode
                HStack(spacing: 6) {
                    Text(mt.isForeground ? "FG VIDEO" : "BG LOOP")
                        .font(.system(size: 8.5, weight: .bold, design: .monospaced))
                        .foregroundColor(mt.isForeground ? Color(red: 11/255, green: 13/255, blue: 18/255) : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        .padding(.horizontal, 5)
                        .padding(.vertical, 2)
                        .background(
                            mt.isForeground
                                ? BrandTokens.BrandAccents.prismCoral.swiftUIColor
                                : BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.18)
                        )
                        .cornerRadius(4)

                    Text(fileName)
                        .font(.system(size: 10.5, weight: .semibold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        .lineLimit(1)
                        .truncationMode(.middle)

                    Spacer(minLength: 4)

                    Text("\(formatTime(displayPosition)) / \(formatTime(duration))")
                        .font(.system(size: 10, weight: .semibold, design: .monospaced))
                        .monospacedDigit()
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }

                // Scrub timeline bar (interactive whenever duration > 0)
                if duration > 0.1 {
                    Slider(
                        value: Binding(
                            get: { displayPosition },
                            set: { val in
                                scrubPosition = val
                                if !isScrubbing { store.mediaSeek(to: val) }
                            }
                        ),
                        in: 0...duration,
                        onEditingChanged: { editing in
                            if editing {
                                scrubPosition = mt.positionSec
                                isScrubbing = true
                            } else {
                                isScrubbing = false
                                store.mediaSeek(to: scrubPosition)
                            }
                        }
                    )
                    .controlSize(.mini)
                    .tint(mt.isForeground ? BrandTokens.BrandAccents.prismCoral.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                }

                // Compact Transport Row: Play/Pause, Restart, -10s/+10s, Loop, Mute+Volume, Trim, End Action
                HStack(spacing: 5) {
                    Button {
                        store.mediaTogglePlayPause()
                    } label: {
                        Image(systemName: mt.isPlaying ? "pause.fill" : "play.fill")
                            .font(.system(size: 10.5, weight: .bold))
                            .foregroundColor(Color(red: 11/255, green: 13/255, blue: 18/255))
                            .frame(width: 24, height: 22)
                            .background(mt.isPlaying ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            .cornerRadius(5)
                    }
                    .buttonStyle(.plain)
                    .help(mt.isPlaying ? "Pause Video" : "Play Video")

                    transportIcon("backward.end.fill", tooltip: "Restart to Beginning / Trim In") {
                        store.mediaRestart()
                    }
                    transportIcon("gobackward.10", tooltip: "Skip Back 10s") {
                        store.mediaStep(by: -10)
                    }
                    transportIcon("goforward.10", tooltip: "Skip Forward 10s") {
                        store.mediaStep(by: 10)
                    }

                    // Loop toggle
                    Button {
                        store.mediaSetLoop(!mt.isLooping)
                    } label: {
                        Image(systemName: "repeat")
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundColor(mt.isLooping ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                            .frame(width: 22, height: 22)
                            .background(mt.isLooping ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.16) : BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(5)
                    }
                    .buttonStyle(.plain)
                    .help(mt.isLooping ? "Looping ON — click for Play Once" : "Play Once — click to enable Loop")

                    // Mute & compact volume
                    Button {
                        store.mediaSetMuted(!mt.isMuted)
                    } label: {
                        Image(systemName: mt.isMuted ? "speaker.slash.fill" : "speaker.wave.2.fill")
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundColor(mt.isMuted ? BrandTokens.Semantic.scriptureAmber.swiftUIColor : BrandTokens.Surface.textPrimary.swiftUIColor)
                            .frame(width: 22, height: 22)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(5)
                    }
                    .buttonStyle(.plain)
                    .help(mt.isMuted ? "Unmute Video Audio" : "Mute Video Audio")

                    Slider(
                        value: Binding(
                            get: { Double(mt.volume) },
                            set: { store.mediaSetVolume(Float($0)) }
                        ),
                        in: 0...1
                    )
                    .controlSize(.mini)
                    .frame(width: 48)
                    .disabled(mt.isMuted)

                    Spacer(minLength: 2)

                    // Trim & End Action menu (only 1 compact button — zero clutter!)
                    Menu {
                        Section("When Video Ends (Play Once)") {
                            Button { store.mediaSetEndAction(0) } label: {
                                Text(mt.endAction == 0 ? "✓ Clear Media Layer" : "Clear Media Layer")
                            }
                            Button { store.mediaSetEndAction(1) } label: {
                                Text(mt.endAction == 1 ? "✓ Hold Last Frame" : "Hold Last Frame")
                            }
                            Button { store.mediaSetEndAction(2) } label: {
                                Text(mt.endAction == 2 ? "✓ Advance to Next Slide" : "Advance to Next Slide")
                            }
                        }
                        Section("In / Out Trim Points") {
                            Button("Set Trim In at \(formatTime(displayPosition))") {
                                store.mediaSetTrim(inSec: displayPosition, outSec: mt.trimOutSec)
                            }
                            Button("Set Trim Out at \(formatTime(displayPosition))") {
                                store.mediaSetTrim(inSec: mt.trimInSec, outSec: displayPosition)
                            }
                            if mt.trimInSec > 0.05 || mt.trimOutSec > 0.05 {
                                Button("Clear Trim Points") {
                                    store.mediaSetTrim(inSec: 0, outSec: 0)
                                }
                            }
                        }
                    } label: {
                        HStack(spacing: 3) {
                            Image(systemName: mt.trimInSec > 0.05 || mt.trimOutSec > 0.05 ? "scissors" : "arrow.turn.down.right")
                                .font(.system(size: 9, weight: .semibold))
                            Text(endActionLabel)
                                .font(.system(size: 9.5, weight: .semibold))
                                .lineLimit(1)
                        }
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        .padding(.horizontal, 6)
                        .padding(.vertical, 3)
                        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                        .cornerRadius(5)
                    }
                    .menuStyle(.borderlessButton)
                    .fixedSize()
                    .help("Configure video End Action & In/Out Trim Points")
                }
            }
            .padding(.horizontal, 8)
            .padding(.vertical, 6)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
            .cornerRadius(7)
            .overlay(
                RoundedRectangle(cornerRadius: 7)
                    .stroke(
                        mt.isForeground
                            ? BrandTokens.BrandAccents.prismCoral.swiftUIColor.opacity(0.45)
                            : BrandTokens.Surface.borderSubtle.swiftUIColor,
                        lineWidth: 1
                    )
            )
        }
    }

    private func transportIcon(_ systemName: String, tooltip: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: systemName)
                .font(.system(size: 10, weight: .semibold))
                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                .frame(width: 22, height: 22)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(5)
        }
        .buttonStyle(.plain)
        .help(tooltip)
    }
}
