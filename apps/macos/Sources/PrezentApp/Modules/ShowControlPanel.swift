import AppKit
import CPrezentCore
import SwiftUI
import UniformTypeIdentifiers

/// ProPresenter-Mirrored Live Show Controls (strictly live booth operations; setup/config lives in Settings & Screens!)
public struct ShowControlPanel: View {
    @ObservedObject var store: EngineStore
    @State private var messageInput: String = "Nursery Alert: Parent #104"
    @State private var stageMessageInput: String = "Wrap up in 2 minutes"
    @State private var announcementInput: String = "Welcome to Sunday Worship — Coffee in Lobby at 10:15 AM"
    @State private var selectedAudioBusId: String = "bus_foh"

    private let tabSpecs: [(id: String, icon: String, tip: String)] = [
        ("Macros",   "bolt.fill",            "Macros & Slide Transport"),
        ("Audio",    "speaker.wave.2.fill",  "Audio Bin & Track Playback"),
        ("Stage",    "person.wave.2.fill",   "Stage Controls & Messages (⇧⌘S)"),
        ("Messages", "bell.badge.fill",      "Live Audience Alerts (⌃M)"),
        ("Props",    "pin.fill",             "Persistent Overlay Props (⌃P)"),
        ("Timers",   "timer",                "Timers & Countdowns (⌃C)"),
        ("Looks",    "eye.fill",             "Quick Audience Looks (⇧⌘1)")
    ]

    public var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            // Calm 7-Icon Pure Live Show Controls Strip (mirrors ProPresenter 7.5+ Show Controls!)
            HStack(spacing: 4) {
                ForEach(tabSpecs, id: \.id) { tab in
                    let active = store.activeShowControlTab == tab.id
                    Button(action: { store.activeShowControlTab = tab.id }) {
                        Image(systemName: tab.icon)
                            .font(.system(size: 12, weight: .semibold))
                            .frame(maxWidth: .infinity)
                            .padding(.vertical, 6)
                            .background(active
                                        ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.22)
                                        : BrandTokens.Surface.surfaceElevated.swiftUIColor)
                            .foregroundColor(active
                                             ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                             : BrandTokens.Surface.textSecondary.swiftUIColor)
                            .cornerRadius(6)
                            .overlay(
                                RoundedRectangle(cornerRadius: 6)
                                    .stroke(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.55) : Color.clear, lineWidth: 1)
                            )
                    }
                    .buttonStyle(.plain)
                    .help(tab.tip)
                }
            }

            Group {
                switch store.activeShowControlTab {
                case "Macros":   macrosTab
                case "Audio":    audioTab
                case "Stage":    stageTab
                case "Messages": messagesTab
                case "Props":    propsTab
                case "Timers":   timersTab
                default:         looksTab
                }
            }
            .padding(10)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
            .cornerRadius(7)
            .overlay(RoundedRectangle(cornerRadius: 7).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
        }
    }

    // MARK: - 1. Macros & Slide Transport
    private var macrosTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 6) {
                Text("MACROS")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                Spacer()
                BoothIconButton(systemImage: "chevron.left", tooltip: "Previous Slide (←)") {
                    store.previousSlide()
                }
                BoothIconButton(
                    systemImage: "chevron.right",
                    tooltip: "Next Slide (→)",
                    tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                    isProminent: true
                ) {
                    store.nextSlide()
                }
            }

            VStack(spacing: 5) {
                ForEach(store.macros) { macro in
                    Button(action: { store.triggerMacro(macro.id) }) {
                        HStack(spacing: 8) {
                            Circle()
                                .fill(colorFromHex(macro.colorHex))
                                .frame(width: 7, height: 7)
                            Text(macro.name)
                                .font(.system(size: 11.5, weight: .semibold))
                                .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                .lineLimit(1)
                            Spacer()
                            Image(systemName: "bolt.fill")
                                .font(.system(size: 9.5, weight: .semibold))
                                .foregroundColor(colorFromHex(macro.colorHex).opacity(0.85))
                        }
                        .padding(.horizontal, 10)
                        .padding(.vertical, 7)
                        .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                        .cornerRadius(6)
                        .overlay(RoundedRectangle(cornerRadius: 6).stroke(colorFromHex(macro.colorHex).opacity(0.4), lineWidth: 1))
                    }
                    .buttonStyle(.plain)
                    .help("\(macro.name) (\(macro.actionCount) actions)")
                }
            }
        }
    }

    // MARK: - 2. Audio Bin
    private var audioTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 6) {
                Text("AUDIO BIN")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                Spacer()
                Picker("", selection: $selectedAudioBusId) {
                    ForEach(store.audioBuses) { bus in
                        Text(bus.name).tag(bus.id)
                    }
                }
                .labelsHidden()
                .controlSize(.small)
                .frame(maxWidth: 115)

                BoothIconButton(systemImage: "plus", tooltip: "Add Audio Track…") { pickAudioTrackFile() }
                BoothIconButton(systemImage: "slider.horizontal.3", tooltip: "Audio Channel Routing (Settings > Audio)") {
                    store.openSettings(tab: .audio)
                }
            }

            // Ambient Worship Pads (12-key zero-dependency synth with 2-second equal-power crossfade)
            VStack(alignment: .leading, spacing: 6) {
                HStack(spacing: 6) {
                    Text("WORSHIP PADS")
                        .font(.system(size: 10, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                    if store.worshipPad.active {
                        Text("KEY OF \(store.worshipPad.keyName)")
                            .font(.system(size: 9.5, weight: .bold, design: .monospaced))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    }
                    Spacer()
                    if store.worshipPad.active {
                        BoothIconButton(systemImage: "stop.fill", label: "Fade", tooltip: "Smooth 2s Pad Fade Out", tint: BrandTokens.Semantic.tallyLive.swiftUIColor, isProminent: true) {
                            store.stopWorshipPad()
                        }
                    }
                }

                LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 4), count: 6), spacing: 4) {
                    ForEach(WorshipPadModel.allKeys, id: \.self) { key in
                        let active = store.worshipPad.active && store.worshipPad.keyName == key
                        Button(action: {
                            if active { store.stopWorshipPad() } else { store.startWorshipPad(key: key, busId: selectedAudioBusId) }
                        }) {
                            Text(key)
                                .font(.system(size: 10.5, weight: .bold, design: .monospaced))
                                .frame(maxWidth: .infinity)
                                .padding(.vertical, 4)
                                .background(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                                .foregroundColor(active ? Color.black : BrandTokens.Surface.textPrimary.swiftUIColor)
                                .cornerRadius(4)
                        }
                        .buttonStyle(.plain)
                    }
                }
            }
            .padding(6)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor.opacity(0.6))
            .cornerRadius(6)

            Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

            if store.audioTracks.isEmpty {
                Text("Drop WAV, MP3, or M4A tracks from Finder here (or click +) to route to your audio buses.")
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(.vertical, 8)
            } else {
                ForEach(store.audioTracks) { track in
                    HStack(spacing: 8) {
                        BoothIconButton(
                            systemImage: track.isPlaying ? "stop.fill" : "play.fill",
                            tooltip: track.isPlaying ? "Stop Track" : (store.canPlayAudio ? "Play Track" : store.unavailableReason("Audio playback")),
                            tint: track.isPlaying ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.Semantic.tallyPreview.swiftUIColor,
                            isProminent: true,
                            disabled: !track.isPlaying && !store.canPlayAudio
                        ) {
                            if track.isPlaying { store.stopAudio() } else { store.playAudioTrack(track.id) }
                        }
                        VStack(alignment: .leading, spacing: 1) {
                            Text(track.title)
                                .font(.system(size: 11.5, weight: .semibold))
                                .lineLimit(1)
                            Text(track.busId)
                                .font(.system(size: 9.5, design: .monospaced))
                                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        }
                        Spacer()
                    }
                }
            }
        }
        .onDrop(
            of: [.fileURL],
            delegate: AudioFileDropDelegate(store: store, coordinator: PrezentDragCoordinator.shared, busId: selectedAudioBusId)
        )
    }

    // MARK: - 3. Stage Controls
    private var stageTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Circle()
                    .fill(store.stageServerRunning ? BrandTokens.Semantic.tallyPreview.swiftUIColor : .gray)
                    .frame(width: 7, height: 7)
                Text(store.stageServerRunning ? "STAGE :\(store.stageServerPort)" : "STAGE OFFLINE")
                    .font(.system(size: 10, weight: .bold, design: .monospaced))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                Spacer()
                BoothIconButton(
                    systemImage: store.stageServerRunning ? "stop.fill" : "play.fill",
                    tooltip: store.stageServerRunning ? "Stop Stage Server" : "Start LAN Stage Server",
                    tint: store.stageServerRunning ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                    isProminent: true,
                    disabled: store.stageServerBusy
                ) { store.toggleStageServer() }

                BoothIconButton(systemImage: "network", tooltip: "Network & Remote Settings") {
                    store.openSettings(tab: .network)
                }
            }

            RemoteAccessLinksView(store: store, compact: true)

            HStack(spacing: 6) {
                TextField("Stage message to band / speaker…", text: $stageMessageInput)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 11))
                BoothIconButton(systemImage: "paperplane.fill", tooltip: "Send Stage Message", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                    store.setStageMessage(stageMessageInput)
                }
                BoothIconButton(systemImage: "xmark", tooltip: "Clear Stage Message") {
                    store.setStageMessage("")
                }
            }
        }
    }

    // MARK: - 4. Messages (Layer 7 Alerts)
    private var messagesTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Text("MESSAGES (LAYER 7)")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                Spacer()
                Text("F6 Clear")
                    .font(.system(size: 9.5, design: .monospaced))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
            }
            TextField("Nursery / parking alert…", text: $messageInput)
                .textFieldStyle(.roundedBorder)
                .font(.system(size: 11.5))
            HStack(spacing: 6) {
                BoothIconButton(
                    systemImage: "bell.badge.fill",
                    label: "Show (30s)",
                    tooltip: "Display Alert Message for 30 Seconds",
                    tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor,
                    isProminent: true
                ) { store.fireMessage(messageInput, autoClearSeconds: 30) }

                BoothIconButton(systemImage: "xmark.circle", label: "Clear", tooltip: "Clear Active Alert (F6)") {
                    store.clearMessageLayer()
                }
            }
        }
    }

    // MARK: - 5. Props (Layer 6)
    private var propsTab: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text("PROPS (LAYER 6)")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                Spacer()
                BoothIconButton(systemImage: "xmark", tooltip: "Clear All Props (F4)") {
                    store.clearPropsLayer()
                }
            }
            ForEach(store.props) { prop in
                HStack {
                    VStack(alignment: .leading, spacing: 1) {
                        Text(prop.name).font(.system(size: 11.5, weight: .semibold))
                        Text(prop.textContent)
                            .font(.system(size: 10))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .lineLimit(1)
                    }
                    Spacer()
                    Toggle("", isOn: Binding(
                        get: { prop.isActive },
                        set: { store.setPropActive(prop.id, active: $0) }
                    ))
                    .labelsHidden()
                    .toggleStyle(.switch)
                }
            }
        }
    }

    // MARK: - 6. Timers
    private var timersTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text("TIMERS & CLOCKS")
                .font(.system(size: 10, weight: .bold))
                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
            ForEach(store.timers) { timer in
                HStack {
                    VStack(alignment: .leading, spacing: 1) {
                        Text(timer.name).font(.system(size: 11.5, weight: .semibold))
                        Text(timer.formattedTime)
                            .font(.system(size: 15, weight: .bold, design: .monospaced))
                            .foregroundColor(timer.isOverrun
                                             ? BrandTokens.Semantic.tallyLive.swiftUIColor
                                             : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    }
                    Spacer()
                    BoothIconButton(
                        systemImage: timer.isRunning ? "pause.fill" : "play.fill",
                        tooltip: timer.isRunning ? "Pause Timer" : "Start Timer",
                        tint: timer.isRunning ? BrandTokens.Semantic.warningOrange.swiftUIColor : BrandTokens.Semantic.tallyPreview.swiftUIColor,
                        isProminent: true
                    ) {
                        store.controlTimer(timer.id, state: timer.isRunning ? PREZENT_TIMER_PAUSED : PREZENT_TIMER_RUNNING)
                    }
                    BoothIconButton(systemImage: "arrow.counterclockwise", tooltip: "Reset Timer") {
                        store.resetTimer(timer.id)
                    }
                }
            }
        }
    }

    // MARK: - 7. Quick Audience Looks & Announcements
    private var looksTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Text("AUDIENCE LOOKS")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                Spacer()
                BoothIconButton(systemImage: "slider.horizontal.3", label: "Edit", tooltip: "Open 8-Layer Edit Looks Matrix (⇧⌘1)") {
                    store.showEditLooks = true
                }
            }

            ForEach(store.looks) { look in
                Button(action: { store.setActiveLook(look.id) }) {
                    HStack {
                        Image(systemName: look.isActive ? "checkmark.circle.fill" : "circle")
                            .foregroundColor(look.isActive ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : .secondary)
                        Text(look.name)
                            .font(.system(size: 11.5, weight: look.isActive ? .semibold : .regular))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Spacer()
                    }
                    .padding(.vertical, 2)
                }
                .buttonStyle(.plain)
            }

            Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

            HStack(spacing: 6) {
                TextField("Announcement (Layer 5)…", text: $announcementInput)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 11))
                BoothIconButton(systemImage: "megaphone.fill", tooltip: "Send to Announcement Layer", tint: BrandTokens.Semantic.tallyPreview.swiftUIColor, isProminent: true) {
                    store.setAnnouncementText(announcementInput)
                }
                BoothIconButton(systemImage: "xmark", tooltip: "Clear Announcements (F7)") {
                    store.clearAnnouncementsLayer()
                }
            }
        }
    }

    private func pickAudioTrackFile() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowedContentTypes = [.audio]
        if panel.runModal() == .OK, let url = panel.url {
            let title = url.deletingPathExtension().lastPathComponent
            store.addAudioTrack(title: title, filePath: url.path, busId: selectedAudioBusId, loopEnabled: false)
        }
    }
}
