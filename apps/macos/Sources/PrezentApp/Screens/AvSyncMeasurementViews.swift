import SwiftUI

// MARK: - Delay rows shared by the A/V sync panel and settings

/// "Picture delay" for one screen: slider + stepper (0–500 ms) and what the renderer actually applies.
struct ScreenPictureDelayControl: View {
    @ObservedObject var store: EngineStore
    let screenId: String
    var title: String = "Picture delay (this screen)"
    @Environment(\.prezentPalette) private var palette

    var body: some View {
        let ms = store.videoDelayMs(for: screenId)
        HStack(spacing: 10) {
            Text(title)
                .font(.system(size: 11, weight: .semibold))
                .foregroundColor(palette.textPrimary.swiftUIColor)
            Slider(
                value: Binding(
                    get: { Double(ms) },
                    set: { store.setScreenVideoDelayMs(Int($0.rounded()), screenId: screenId) }
                ),
                in: 0...500,
                step: 1
            )
            .frame(minWidth: 140, maxWidth: 240)
            Stepper(
                "\(ms) ms",
                onIncrement: { store.setScreenVideoDelayMs(ms + 1, screenId: screenId) },
                onDecrement: { store.setScreenVideoDelayMs(ms - 1, screenId: screenId) }
            )
            .font(.system(size: 11, weight: .medium).monospacedDigit())
            .fixedSize()
            Spacer(minLength: 8)
            Text(AvSyncText.appliedDelay(
                effectiveMs: store.effectiveVideoDelayMs(for: screenId),
                refreshHz: store.refreshRateHz(forScreen: screenId)
            ))
            .font(.system(size: 10).monospacedDigit())
            .foregroundColor(palette.textSecondary.swiftUIColor)
            .help("The picture is held back in whole display frames, so the applied delay can differ slightly from the setting. The audio delay takes up the rest.")
        }
    }
}

/// Delay of the audio embedded in NDI / streams; separate from the room speakers.
struct StreamAudioDelayControl: View {
    @ObservedObject var store: EngineStore
    @Environment(\.prezentPalette) private var palette

    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack(spacing: 10) {
                Text("Stream / NDI audio delay")
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(palette.textPrimary.swiftUIColor)
                Slider(
                    value: Binding(
                        get: { Double(store.streamAudioDelayMs) },
                        set: { store.setStreamAudioDelayMs(Int($0.rounded())) }
                    ),
                    in: 0...500,
                    step: 1
                )
                .frame(minWidth: 140, maxWidth: 240)
                Stepper(
                    "\(store.streamAudioDelayMs) ms",
                    onIncrement: { store.setStreamAudioDelayMs(store.streamAudioDelayMs + 1) },
                    onDecrement: { store.setStreamAudioDelayMs(store.streamAudioDelayMs - 1) }
                )
                .font(.system(size: 11, weight: .medium).monospacedDigit())
                .fixedSize()
                Spacer(minLength: 0)
            }
            Text("Only for the audio sent with NDI / the livestream. Usually 0: the stream's picture has no projector delay.")
                .font(.system(size: 10))
                .foregroundColor(palette.textSecondary.swiftUIColor)
                .fixedSize(horizontal: false, vertical: true)
        }
    }
}

// MARK: - Measure automatically (camera + microphone at an audience seat)

struct AvSyncMeasureSection: View {
    @ObservedObject var store: EngineStore
    let screenId: String
    @Environment(\.prezentPalette) private var palette

    private var measurement: AvSyncMeasurementModel { store.avSyncMeasurement }
    private var isRunning: Bool { measurement.state == .running }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("Measure automatically")
                .font(.system(size: 11, weight: .bold))
                .foregroundColor(palette.textPrimary.swiftUIColor)

            HStack(spacing: 10) {
                devicePicker("Camera", selection: $store.avSyncCameraId, devices: store.avSyncCameras, empty: "No camera found")
                devicePicker("Microphone", selection: $store.avSyncMicrophoneId, devices: store.avSyncMicrophones, empty: "No microphone found")
            }
            .disabled(isRunning)

            Text("An iPhone near this Mac appears as a camera and microphone (Continuity Camera). Put the phone or webcam at an audience seat, pointed at this screen so the screen fills most of the picture. Keep the room quiet. Takes about 15 seconds.")
                .font(.system(size: 10))
                .foregroundColor(palette.textSecondary.swiftUIColor)
                .fixedSize(horizontal: false, vertical: true)

            HStack(spacing: 8) {
                if isRunning {
                    Button("Cancel") { store.cancelAvSyncMeasurement() }
                    ProgressView(
                        value: Double(min(measurement.beatsElapsed, max(measurement.beatsWanted, 1))),
                        total: Double(max(measurement.beatsWanted, 1))
                    )
                    .frame(maxWidth: 160)
                    Text(AvSyncText.progress(elapsed: measurement.beatsElapsed, wanted: measurement.beatsWanted))
                        .font(.system(size: 10.5).monospacedDigit())
                        .foregroundColor(palette.textSecondary.swiftUIColor)
                } else {
                    Button("Measure") {
                        store.startAvSyncMeasurement(
                            screenId: screenId,
                            cameraId: store.avSyncCameraId,
                            micId: store.avSyncMicrophoneId
                        )
                    }
                    .disabled(store.avSyncCameraId.isEmpty || store.avSyncMicrophoneId.isEmpty)
                }
                Spacer(minLength: 0)
            }
            .font(.system(size: 11))

            if !store.avSyncMeasurementError.isEmpty {
                HStack(alignment: .top, spacing: 8) {
                    Text(store.avSyncMeasurementError)
                        .font(.system(size: 10.5))
                        .foregroundColor(BrandTokens.Semantic.warningOrange.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                    if store.avSyncCaptureAccessDenied {
                        Button("Open Privacy Settings") { store.openCapturePrivacySettings() }
                            .font(.system(size: 10.5))
                    }
                }
            }

            switch measurement.state {
            case .done: resultView
            case .failed:
                Text(measurement.message.isEmpty ? "The measurement did not work. Check the camera sees the screen and try again." : measurement.message)
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Semantic.warningOrange.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)
            case .idle, .running: EmptyView()
            }
        }
        .onAppear { store.avSyncPanelDidAppear() }
        .onDisappear { store.avSyncPanelDidDisappear() }
    }

    private var resultView: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 8) {
                Text(AvSyncText.offsetSummary(audioMinusVideoMs: measurement.audioMinusVideoMs))
                    .font(.system(size: 12, weight: .semibold))
                    .foregroundColor(palette.textPrimary.swiftUIColor)
                Text(AvSyncText.spread(measurement.spreadMs))
                    .font(.system(size: 11).monospacedDigit())
                    .foregroundColor(palette.textSecondary.swiftUIColor)
                    .help("How much the beats varied. Smaller is more reliable.")
            }
            if let note = AvSyncText.cameraResolutionNote(measurement.cameraResolutionMs) {
                Text(note)
                    .font(.system(size: 10))
                    .foregroundColor(palette.textSecondary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)
            }
            if !measurement.message.isEmpty {
                Text(measurement.message)
                    .font(.system(size: 10))
                    .foregroundColor(measurement.outOfRange
                        ? BrandTokens.Semantic.warningOrange.swiftUIColor
                        : palette.textSecondary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)
            }
            Button(AvSyncText.applyTitle(
                audioMs: measurement.suggestedAudioDelayMs,
                videoMs: measurement.suggestedVideoDelayMs
            )) {
                let target = store.avSyncMeasurementScreenId.isEmpty ? screenId : store.avSyncMeasurementScreenId
                store.applyAvSyncMeasurement(screenId: target)
            }
            .font(.system(size: 11, weight: .semibold))
            .disabled(measurement.state != .done)
        }
    }

    private func devicePicker(_ label: String, selection: Binding<String>, devices: [AvCaptureDeviceOption], empty: String) -> some View {
        Picker(label, selection: selection) {
            if devices.isEmpty { Text(empty).tag("") }
            ForEach(devices) { device in Text(device.name).tag(device.id) }
        }
        .font(.system(size: 11))
        .frame(maxWidth: 260)
    }
}
