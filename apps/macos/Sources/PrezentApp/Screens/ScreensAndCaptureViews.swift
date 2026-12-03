import AppKit
import CPrezentCore
import SwiftUI

// MARK: - 1. Configure Screens (Screens > Configure Screens, ⌥⌘1)
public struct ConfigureScreensView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss
    @State private var selectedScreenId: String = "screen_main"

    private let topologies = ["Single", "Mirror", "Grouped", "Edge Blend", "Virtual"]

    public var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                PrezentPrismMark(size: 24)
                Text("Configure Screens")
                    .font(.system(size: 15, weight: .bold))
                Spacer()
                BoothIconButton(systemImage: "checkerboard.rectangle", label: "Test Patterns", tooltip: "Launch Calibration Test Patterns") {
                    dismiss()
                    store.showTestPatterns = true
                }
                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            HStack(spacing: 0) {
                // Left Sidebar: Audience & Stage Screens
                VStack(alignment: .leading, spacing: 10) {
                    Text("AUDIENCE SCREENS")
                        .font(.system(size: 10, weight: .bold))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)

                    ForEach(store.screens.filter { $0.role != "stage" }) { screen in
                        screenListRow(screen)
                    }

                    Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                    Text("STAGE SCREENS")
                        .font(.system(size: 10, weight: .bold))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)

                    ForEach(store.screens.filter { $0.role == "stage" }) { screen in
                        screenListRow(screen)
                    }

                    Spacer()

                    HStack(spacing: 6) {
                        BoothIconButton(
                            systemImage: store.isAudienceOutputOpen ? "tv.slash.fill" : "tv.fill",
                            label: "Audience",
                            tooltip: "Toggle Audience Outputs (⌘1)",
                            tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                            isActive: store.isAudienceOutputOpen
                        ) { store.toggleAudienceOutput() }

                        BoothIconButton(
                            systemImage: "person.wave.2.fill",
                            label: "Stage",
                            tooltip: "Toggle Stage Outputs (⌘2)",
                            tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor,
                            isActive: store.isStageOutputEnabled
                        ) { store.toggleStageOutput() }
                    }
                }
                .padding(12)
                .frame(width: 230)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                // Right Panel: Topology, Hardware / NDI / SDI / Syphon, Alpha Key & Edge Blending
                ScrollView {
                    VStack(alignment: .leading, spacing: 14) {
                        let screenName = store.screens.first(where: { $0.id == selectedScreenId })?.name ?? "Main Sanctuary"

                        HStack {
                            Text(screenName)
                                .font(.system(size: 16, weight: .bold))
                            Spacer()
                            Picker("", selection: Binding(
                                get: { store.screenTopology[selectedScreenId] ?? "Single" },
                                set: { store.screenTopology[selectedScreenId] = $0 }
                            )) {
                                ForEach(topologies, id: \.self) { t in Text(t).tag(t) }
                            }
                            .pickerStyle(.segmented)
                            .frame(width: 390)
                            .disabled(true)
                            .help("Multi-output screen topologies (Mirror, Grouped, Virtual) are not yet implemented; output runs on the single selected display below.")
                        }

                        audienceDisplayCard

                        // Hardware / Virtual Output Card
                        VStack(alignment: .leading, spacing: 10) {
                            Label("HARDWARE & VIRTUAL OUTPUT", systemImage: "display")
                                .font(.system(size: 10.5, weight: .bold))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)

                            HStack {
                                Text("Connected GPU Renderer")
                                    .font(.system(size: 12))
                                Spacer()
                                Text(store.activeGpu?.name ?? store.backendName)
                                    .font(.system(size: 11.5, weight: .semibold, design: .monospaced))
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            }

                            HStack {
                                Text("Alpha Keying (NDI)")
                                    .font(.system(size: 12))
                                Spacer()
                                Picker("", selection: $store.alphaKeyMode) {
                                    Text("Premultiplied").tag("premultiplied")
                                    Text("Straight").tag("straight")
                                }
                                .labelsHidden()
                                .frame(width: 150)
                                .disabled(true)
                                .help("NDI output currently sends premultiplied RGBA frames.")
                            }

                            HStack {
                                let ndiName = store.broadcastStatus.ndiSourceName.isEmpty ? "Prezent Output" : store.broadcastStatus.ndiSourceName
                                Text("NDI Alpha Output (\(ndiName))")
                                    .font(.system(size: 12))
                                Spacer()
                                BoothIconButton(
                                    systemImage: "antenna.radiowaves.left.and.right",
                                    label: store.broadcastStatus.ndiSenderActive ? "Stop NDI" : "Start NDI",
                                    tooltip: "Toggle NDI Alpha Broadcast Feed",
                                    tint: store.broadcastStatus.ndiSenderActive ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                                    isProminent: true
                                ) { store.toggleNdiOutput() }
                            }

                            HStack {
                                Text("Blackmagic DeckLink SDI Key+Fill")
                                    .font(.system(size: 12))
                                Spacer()
                                Text(store.broadcastStatus.deckLinkRuntimeAvailable ? "Driver Detected (SDI Output Not Yet Implemented)" : "Not Yet Implemented")
                                    .font(.system(size: 10.5, design: .monospaced))
                                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                            }
                        }
                        .padding(12)
                        .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                        .cornerRadius(8)

                        // Edge Blending & Corner-Pin Warp Card
                        VStack(alignment: .leading, spacing: 10) {
                            HStack {
                                Label("EDGE BLENDING & CORNER-PIN WARP", systemImage: "rectangle.split.2x1.fill")
                                    .font(.system(size: 10.5, weight: .bold))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                Spacer()
                                BoothIconButton(systemImage: "arrow.counterclockwise", label: "Reset", tooltip: "Reset Edge Blend & Warp") {
                                    store.resetScreenWarp()
                                }
                            }

                            HStack(spacing: 12) {
                                Text("Left Blend \(Int(store.blendLeft * 100))%")
                                    .font(.system(size: 11, design: .monospaced))
                                    .frame(width: 105, alignment: .leading)
                                Slider(value: Binding(
                                    get: { store.blendLeft },
                                    set: { store.applyEdgeBlend(left: $0, right: store.blendRight) }
                                ), in: 0...0.35)
                            }

                            HStack(spacing: 12) {
                                Text("Right Blend \(Int(store.blendRight * 100))%")
                                    .font(.system(size: 11, design: .monospaced))
                                    .frame(width: 105, alignment: .leading)
                                Slider(value: Binding(
                                    get: { store.blendRight },
                                    set: { store.applyEdgeBlend(left: store.blendLeft, right: $0) }
                                ), in: 0...0.35)
                            }

                            Toggle("Cinema Mask (Layer 8)", isOn: Binding(
                                get: { store.isMaskEnabled },
                                set: { store.setMaskEnabled($0) }
                            ))
                            .toggleStyle(.switch)
                            .font(.system(size: 12))
                        }
                        .padding(12)
                        .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                        .cornerRadius(8)
                    }
                    .padding(16)
                }
                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
            }
        }
        .prezentAppearance(store: store)
        .frame(width: 800, height: 520)
        .onAppear {
            if let first = store.screens.first { selectedScreenId = first.id }
        }
    }

    /// Which physical display the audience output opens on. The operator picks it here instead of
    /// the renderer guessing "the second screen".
    private var audienceDisplayCard: some View {
        let displays = store.attachedDisplays()
        let status = store.audienceOutputStatus
        let statusText: String
        let statusColor: Color
        if !status.isOpen {
            statusText = "Off"
            statusColor = BrandTokens.Surface.textMuted.swiftUIColor
        } else if !status.displayConnected {
            statusText = "Display disconnected"
            statusColor = BrandTokens.Semantic.tallyLive.swiftUIColor
        } else {
            statusText = status.displayName.isEmpty ? "Live" : "Live on \(status.displayName)"
            statusColor = BrandTokens.Semantic.tallyPreview.swiftUIColor
        }
        return VStack(alignment: .leading, spacing: 10) {
            Label("AUDIENCE OUTPUT DISPLAY", systemImage: "tv")
                .font(.system(size: 10.5, weight: .bold))
                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)

            HStack {
                Text("Show audience output on")
                    .font(.system(size: 12))
                Spacer()
                Picker("", selection: $store.audienceDisplayID) {
                    Text("Automatic (first external display)").tag(UInt32(0))
                    ForEach(displays) { display in
                        Text(display.isPrimary ? "\(display.name) — this Mac’s main display" : display.name)
                            .tag(display.id)
                    }
                    if store.audienceDisplayID != 0, !displays.contains(where: { $0.id == store.audienceDisplayID }) {
                        Text("Previously chosen display (not connected)").tag(store.audienceDisplayID)
                    }
                }
                .labelsHidden()
                .frame(width: 320)
            }

            HStack {
                Text("Audience output")
                    .font(.system(size: 12))
                Spacer()
                Text(statusText)
                    .font(.system(size: 11, weight: .semibold, design: .monospaced))
                    .foregroundColor(statusColor)
            }

            Text("\(displays.count) display\(displays.count == 1 ? "" : "s") connected. A change applies the next time the audience output is turned on (⌘1).")
                .font(.system(size: 10.5))
                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                .fixedSize(horizontal: false, vertical: true)
        }
        .padding(12)
        .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
        .cornerRadius(8)
    }

    private func screenListRow(_ screen: ScreenModel) -> some View {
        let active = selectedScreenId == screen.id
        return Button(action: {
            selectedScreenId = screen.id
            store.setActivePreviewScreen(screen.id)
        }) {
            HStack(spacing: 8) {
                Image(systemName: screen.role == "stage" ? "person.wave.2.fill" : "tv.fill")
                    .font(.system(size: 11))
                Text(screen.name)
                    .font(.system(size: 12, weight: active ? .semibold : .regular))
                Spacer()
                Text(store.screenTopology[screen.id] ?? "Single")
                    .font(.system(size: 9.5, design: .monospaced))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
            }
            .padding(.horizontal, 8)
            .padding(.vertical, 6)
            .foregroundColor(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textPrimary.swiftUIColor)
            .background(active ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
            .cornerRadius(6)
        }
        .buttonStyle(.plain)
    }
}

// MARK: - 2. Edit Looks (Screens > Edit Looks, ⇧⌘1) — Official 8-Layer × Screen Matrix
public struct EditLooksView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss
    @State private var selectedLookId: String = ""
    @State private var identifyScreens: Bool = false

    private let layers: [(name: String, icon: String, flag: UInt32)] = [
        ("Mask",          "theatermask.and.paintbrush", UInt32(PREZENT_LAYER_MASK.rawValue)),
        ("Messages",      "bell.badge.fill",            UInt32(PREZENT_LAYER_MESSAGES.rawValue)),
        ("Props",         "pin.fill",                   UInt32(PREZENT_LAYER_PROPS.rawValue)),
        ("Announcements", "megaphone.fill",             UInt32(PREZENT_LAYER_ANNOUNCEMENTS.rawValue)),
        ("Slide",         "text.aligncenter",           UInt32(PREZENT_LAYER_SLIDE.rawValue)),
        ("Slide BG",      "rectangle.fill",             UInt32(PREZENT_LAYER_SCREEN_COLOR.rawValue)),
        ("Media",         "photo.fill",                 UInt32(PREZENT_LAYER_MEDIA.rawValue)),
        ("Video Input",   "video.fill",                 UInt32(PREZENT_LAYER_VIDEO_INPUT.rawValue))
    ]

    public var body: some View {
        let audienceScreens = store.screens.filter { $0.role != "stage" }
        let activeLook = selectedLookId.isEmpty ? (store.looks.first(where: \.isActive)?.id ?? store.looks.first?.id ?? "look_worship") : selectedLookId

        VStack(spacing: 0) {
            HStack(spacing: 10) {
                PrezentPrismMark(size: 24)
                Text("Audience Looks")
                    .font(.system(size: 15, weight: .bold))
                Spacer()
                Toggle("Identify Screens", isOn: $identifyScreens)
                    .toggleStyle(.switch)
                    .font(.system(size: 11.5))
                    .disabled(true)
                    .help("On-screen display identification overlay is not yet implemented.")
                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            HStack(spacing: 0) {
                // Left Preset List
                VStack(alignment: .leading, spacing: 6) {
                    Text("LOOK PRESETS")
                        .font(.system(size: 10, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)

                    ForEach(store.looks) { look in
                        let selected = activeLook == look.id
                        Button(action: {
                            selectedLookId = look.id
                            store.setActiveLook(look.id)
                        }) {
                            HStack(spacing: 7) {
                                Circle()
                                    .fill(look.isActive ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.borderSubtle.swiftUIColor)
                                    .frame(width: 7, height: 7)
                                Text(look.name)
                                    .font(.system(size: 11.5, weight: selected ? .semibold : .regular))
                                    .lineLimit(2)
                                    .multilineTextAlignment(.leading)
                                Spacer()
                            }
                            .padding(.horizontal, 8)
                            .padding(.vertical, 7)
                            .background(selected ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
                            .cornerRadius(6)
                        }
                        .buttonStyle(.plain)
                    }

                    Spacer()

                    VStack(alignment: .leading, spacing: 4) {
                        Text("Look Transition (Uses Global Slide Transition)")
                            .font(.system(size: 10, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        Slider(value: $store.lookTransitionSeconds, in: 0...2.0, step: 0.1)
                            .disabled(true)
                    }
                }
                .padding(12)
                .frame(width: 230)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                // Right 8-Layer × Audience Screen Matrix (Read-only preset preview)
                VStack(alignment: .leading, spacing: 10) {
                    Text("Preset routing preview — switch active Looks on the left. Custom per-screen Look matrix editing is not yet persisted to the engine.")
                        .font(.system(size: 10.5))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)

                    HStack(spacing: 8) {
                        Text("OUTPUT LAYER")
                            .font(.system(size: 10, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                            .frame(width: 130, alignment: .leading)
                        ForEach(audienceScreens) { screen in
                            Text(screen.name)
                                .font(.system(size: 10.5, weight: .bold))
                                .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                .multilineTextAlignment(.center)
                                .lineLimit(2)
                                .minimumScaleFactor(0.85)
                                .frame(maxWidth: .infinity)
                        }
                    }
                    .padding(.bottom, 4)

                    ForEach(layers, id: \.name) { layer in
                        HStack(spacing: 8) {
                            HStack(spacing: 7) {
                                Image(systemName: layer.icon)
                                    .font(.system(size: 11))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                    .frame(width: 16)
                                Text(layer.name)
                                    .font(.system(size: 12, weight: .medium))
                            }
                            .frame(width: 130, alignment: .leading)

                            ForEach(audienceScreens) { screen in
                                let on = store.lookLayerEnabled(lookId: activeLook, screenId: screen.id, flag: layer.flag)
                                Image(systemName: on ? "checkmark.square.fill" : "square")
                                    .font(.system(size: 15))
                                    .foregroundColor(on ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.65) : BrandTokens.Surface.textMuted.swiftUIColor.opacity(0.5))
                                    .frame(maxWidth: .infinity, minHeight: 28)
                                    .background(on ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.06) : BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                                    .cornerRadius(5)
                            }
                        }
                    }

                    Spacer()

                    HStack {
                        Text("Selecting a Look on the left or clicking Make Live activates that Look immediately on all outputs.")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        Spacer()
                        BoothIconButton(systemImage: "checkmark.circle.fill", label: "Make Live", tooltip: "Activate Selected Look", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                            store.setActiveLook(activeLook)
                            dismiss()
                        }
                    }
                }
                .padding(16)
                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
            }
        }
        .prezentAppearance(store: store)
        .frame(width: 780, height: 470)
    }
}

// MARK: - 3. Capture Settings (Screens > Capture Settings & Top-Bar Live Pill)
public struct CaptureSettingsView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    private var isLiveCaptureActive: Bool {
        store.productionStatus.isRecording || store.productionStatus.isStreamingRtmp
    }

    /// Why "Start" is disabled (the renderer does not implement the chosen destination); nil when
    /// it can be pressed. Stopping a running capture is never blocked.
    private var captureStartBlockedReason: String? {
        guard !isLiveCaptureActive else { return nil }
        if store.captureDestination == "rtmp" {
            return store.canStreamRtmp ? nil : store.unavailableReason("RTMP streaming")
        }
        return store.canRecordProgram ? nil : store.unavailableReason("Program recording")
    }

    public var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                PrezentPrismMark(size: 24)
                Text("Capture Settings")
                    .font(.system(size: 15, weight: .bold))
                Spacer()
                if isLiveCaptureActive {
                    HStack(spacing: 5) {
                        Circle().fill(BrandTokens.Semantic.tallyLive.swiftUIColor).frame(width: 7, height: 7)
                        Text(store.productionStatus.isStreamingRtmp ? "STREAMING" : "REC \(store.productionStatus.recordedFrames)f")
                            .font(.system(size: 10.5, weight: .bold, design: .monospaced))
                            .foregroundColor(BrandTokens.Semantic.tallyLive.swiftUIColor)
                    }
                }
                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            VStack(alignment: .leading, spacing: 12) {
                formRow("Source Screen") {
                    Picker("", selection: $store.captureSourceScreenId) {
                        ForEach(store.screens) { s in Text(s.name).tag(s.id) }
                    }
                    .labelsHidden()
                    .disabled(true)
                    .help("Disk capture always records the active Program output.")
                }

                formRow("Destination") {
                    Picker("", selection: $store.captureDestination) {
                        Text("Disk (Local File)").tag("disk")
                        Text("RTMP / RTMPS Stream").tag("rtmp")
                    }
                    .pickerStyle(.segmented)
                    // Offering a stream the renderer cannot send would silently do nothing.
                    .disabled(!store.canStreamRtmp && store.captureDestination == "disk")
                    .help(store.canStreamRtmp ? "Record to a file or stream to an RTMP server" : store.unavailableReason("RTMP streaming"))
                }
                if !store.canStreamRtmp {
                    Text(store.unavailableReason("RTMP streaming") + " Capture records video-only MP4 to ~/Movies/Prezent.")
                        .font(.system(size: 10.5))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                }

                if store.captureDestination == "rtmp" {
                    formRow("RTMP Address") {
                        TextField("rtmp://a.rtmp.youtube.com/live2", text: $store.captureRtmpUrl)
                            .textFieldStyle(.roundedBorder)
                    }
                    formRow("Stream Key") {
                        SecureField("Paste stream key", text: $store.captureRtmpKey)
                            .textFieldStyle(.roundedBorder)
                    }
                    Toggle("Save Local Backup Copy While Streaming", isOn: $store.captureSaveLocalCopy)
                        .toggleStyle(.switch)
                        .font(.system(size: 12))
                }

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                formRow("Codec") {
                    Picker("", selection: $store.captureCodec) {
                        Text("H.264 (Standard MP4)").tag("h264")
                        Text("H.265 / HEVC (Hardware)").tag("hevc")
                    }
                    .labelsHidden()
                }

                HStack(spacing: 12) {
                    formRow("Resolution") {
                        Text("Matches Program Output (up to 1080p)")
                            .font(.system(size: 11, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                }

                formRow("Video Bitrate") {
                    HStack {
                        Slider(value: Binding(
                            get: { Double(store.captureBitrateKbps) },
                            set: { store.captureBitrateKbps = Int($0) }
                        ), in: 2000...25000, step: 500)
                        Text("\(store.captureBitrateKbps / 1000) Mbps")
                            .font(.system(size: 11, design: .monospaced))
                            .frame(width: 60, alignment: .trailing)
                    }
                }

                Spacer()

                HStack {
                    Text("Hardware encoder: \(store.activeGpu?.vendor ?? "System") · Video-only MP4 (no audio track yet)")
                        .font(.system(size: 10.5, design: .monospaced))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                    Spacer()
                    BoothIconButton(
                        systemImage: isLiveCaptureActive ? "stop.circle.fill" : "record.circle.fill",
                        label: isLiveCaptureActive ? "Stop Capture" : (store.captureDestination == "rtmp" ? "Start Stream" : "Start Capture"),
                        tooltip: captureStartBlockedReason ?? "Start or Stop Live Capture / RTMP Stream",
                        tint: isLiveCaptureActive ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true,
                        disabled: captureStartBlockedReason != nil
                    ) {
                        store.toggleCaptureFromSettings()
                    }
                }
            }
            .padding(16)
            .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
        }
        .prezentAppearance(store: store)
        .frame(width: 600, height: 430)
    }

    private func formRow<Content: View>(_ label: String, @ViewBuilder content: () -> Content) -> some View {
        HStack(spacing: 10) {
            Text(label)
                .font(.system(size: 12, weight: .medium))
                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                .frame(width: 115, alignment: .leading)
            content()
        }
    }
}

// MARK: - 4. Calibration Test Patterns (View > Test Patterns) — All 10 Official ProPresenter Patterns
public struct TestPatternsView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    private let patterns = [
        "Color Bars", "Blend Grid", "Audio Video Sync", "Focus", "Greyscale",
        "Lines", "Logo Bounce", "Radar", "Solid Color", "Text"
    ]

    public var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                PrezentPrismMark(size: 24)
                Text("Test Patterns")
                    .font(.system(size: 15, weight: .bold))
                Spacer()
                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            HStack(spacing: 0) {
                List(patterns, id: \.self) { pat in
                    Button(action: { store.activeTestPattern = pat }) {
                        HStack {
                            Image(systemName: store.activeTestPattern == pat ? "checkmark.circle.fill" : "circle")
                                .foregroundColor(store.activeTestPattern == pat ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                            Text(pat)
                                .font(.system(size: 12, weight: store.activeTestPattern == pat ? .semibold : .regular))
                            Spacer()
                        }
                        .padding(.vertical, 3)
                    }
                    .buttonStyle(.plain)
                }
                .listStyle(.plain)
                .scrollContentBackground(.hidden)
                .frame(width: 190)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                VStack(spacing: 12) {
                    patternCanvas(store.activeTestPattern)
                        .aspectRatio(16.0 / 9.0, contentMode: .fit)
                        .cornerRadius(8)
                        .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                    Text("\(store.activeTestPattern) · In-App Reference Preview Only (does not output to Audience screens yet)")
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                }
                .padding(16)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
            }
        }
        .prezentAppearance(store: store)
        .frame(width: 720, height: 430)
    }

    private func patternCanvas(_ pattern: String) -> some View {
        Canvas { ctx, size in
            switch pattern {
            case "Color Bars":
                let colors: [Color] = [.white, .yellow, .cyan, .green, .purple, .red, .blue]
                let w = size.width / CGFloat(colors.count)
                for (i, c) in colors.enumerated() {
                    ctx.fill(Path(CGRect(x: CGFloat(i) * w, y: 0, width: w + 1, height: size.height)), with: .color(c))
                }
            case "Greyscale":
                for i in 0..<10 {
                    let v = Double(i) / 9.0
                    let w = size.width / 10.0
                    ctx.fill(Path(CGRect(x: CGFloat(i) * w, y: 0, width: w + 1, height: size.height)), with: .color(Color(white: v)))
                }
            case "Blend Grid", "Focus":
                ctx.fill(Path(CGRect(origin: .zero, size: size)), with: .color(.black))
                let step: CGFloat = 32
                var grid = Path()
                var x: CGFloat = 0
                while x <= size.width { grid.move(to: CGPoint(x: x, y: 0)); grid.addLine(to: CGPoint(x: x, y: size.height)); x += step }
                var y: CGFloat = 0
                while y <= size.height { grid.move(to: CGPoint(x: 0, y: y)); grid.addLine(to: CGPoint(x: size.width, y: y)); y += step }
                ctx.stroke(grid, with: .color(.white.opacity(0.45)), lineWidth: 1)
                let r = min(size.width, size.height) * 0.38
                ctx.stroke(Path(ellipseIn: CGRect(x: size.width/2 - r, y: size.height/2 - r, width: r*2, height: r*2)), with: .color(.cyan), lineWidth: 2)
            case "Solid Color":
                ctx.fill(Path(CGRect(origin: .zero, size: size)), with: .color(BrandTokens.BrandAccents.prismCyan.swiftUIColor))
            default:
                ctx.fill(Path(CGRect(origin: .zero, size: size)), with: .color(Color(red: 0.06, green: 0.08, blue: 0.12)))
                let center = CGPoint(x: size.width / 2, y: size.height / 2)
                for mult in [0.15, 0.28, 0.42] {
                    let r = min(size.width, size.height) * mult
                    ctx.stroke(Path(ellipseIn: CGRect(x: center.x - r, y: center.y - r, width: r*2, height: r*2)), with: .color(.cyan.opacity(0.6)), lineWidth: 1.5)
                }
                var cross = Path()
                cross.move(to: CGPoint(x: 0, y: center.y)); cross.addLine(to: CGPoint(x: size.width, y: center.y))
                cross.move(to: CGPoint(x: center.x, y: 0)); cross.addLine(to: CGPoint(x: center.x, y: size.height))
                ctx.stroke(cross, with: .color(.orange.opacity(0.7)), lineWidth: 1.5)
            }
        }
    }
}

// MARK: - 5. Quick Search Palette (Edit > Search, ⌘F)
public struct QuickSearchPaletteView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss
    @State private var query: String = ""
    // Results come from the core's full-library search: filtering store.libraryItems only ever
    // saw the rows currently listed in the Songs panel, so most of a large library was unfindable.
    @State private var matchingLibrary: [LibraryItemModel] = []

    public var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                Image(systemName: "magnifyingglass")
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                TextField("Quick Search library songs, CCLI #, or open SongSelect…", text: $query)
                    .textFieldStyle(.plain)
                    .font(.system(size: 14, weight: .medium))
                BoothIconButton(systemImage: "music.note.list", label: "SongSelect", tooltip: "Search Online / SongSelect") {
                    dismiss()
                    store.showSongSelect = true
                }
                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            List(matchingLibrary) { item in
                HStack {
                    Image(systemName: item.kind == "scripture" ? "book.closed.fill" : "music.note")
                        .foregroundColor(item.kind == "scripture" ? BrandTokens.Semantic.scriptureAmber.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    VStack(alignment: .leading, spacing: 2) {
                        Text(item.title).font(.system(size: 13, weight: .semibold))
                        Text(item.author.isEmpty ? item.libraryName : item.author)
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    BoothIconButton(systemImage: "pencil", tooltip: "Edit in Reflow / Lyric Editor") {
                        dismiss()
                        store.openExistingSongInLyricEditor(itemId: item.id, item: item)
                    }
                    BoothIconButton(systemImage: "plus.circle.fill", tooltip: "Add to \(store.workspaceMode.scheduleLabel)", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                        store.addLibraryItemToSchedule(item.id)
                        dismiss()
                    }
                }
                .padding(.vertical, 2)
            }
            .listStyle(.plain)
            .scrollContentBackground(.hidden)
            .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
        }
        .prezentAppearance(store: store)
        .frame(width: 620, height: 420)
        .task(id: query) {
            // Restarted (previous one cancelled) on every keystroke: one query per typing pause.
            let text = query.trimmingCharacters(in: .whitespacesAndNewlines)
            if !text.isEmpty {
                try? await Task.sleep(nanoseconds: 200_000_000)
                if Task.isCancelled { return }
            }
            var results = store.searchLibraryItems(text, limit: text.isEmpty ? 12 : 100)
            if !text.isEmpty {
                // The core's text index does not cover CCLI numbers; keep the old CCLI # match
                // for the listed rows so typing a song number still finds it.
                let known = Set(results.map(\.id))
                results += store.libraryItems.filter {
                    !known.contains($0.id) && $0.ccliNumber.localizedCaseInsensitiveContains(text)
                }
            }
            matchingLibrary = results
        }
    }
}
