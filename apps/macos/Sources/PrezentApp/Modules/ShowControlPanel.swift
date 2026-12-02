import AppKit
import CPrezentCore
import SwiftUI
import UniformTypeIdentifiers

public struct ShowControlPanel: View {
    @ObservedObject var store: EngineStore
    @State private var activeTab: String = "Macros"
    @State private var messageInput: String = "Nursery Alert: Parent #104"
    @State private var stageMessageInput: String = "Wrap up in 2 minutes"
    @State private var announcementInput: String = "Welcome to Sunday Worship — Coffee in Lobby at 10:15 AM"
    @State private var selectedAudioBusId: String = "bus_foh"
    @State private var byokProvider: String = "esv"
    @State private var byokApiKey: String = ""
    @State private var byokQuery: String = "John 3:16-17"
    @State private var captionInput: String = "Welcome everyone, please open to John 3:16"
    @State private var rtmpUrlInput: String = "rtmp://a.rtmp.youtube.com/live2/YOUR-STREAM-KEY"

    private let tabSpecs: [(id: String, icon: String, tip: String)] = [
        ("Macros",     "bolt.fill",                        "Macros & Slide Transport"),
        ("Looks",      "eye.fill",                         "Audience Looks"),
        ("Timers",     "timer",                            "Timers & Countdowns"),
        ("Props",      "pin.fill",                         "Persistent Props"),
        ("Audio",      "speaker.wave.2.fill",              "Multi-Channel Audio"),
        ("Broadcast",  "antenna.radiowaves.left.and.right","NDI / Live Camera"),
        ("Production", "record.circle",                    "Recording, RTMP, Captions & Warp"),
        ("Ecosystem",  "shippingbox.fill",                 "Bundles, CCLI & Bible APIs"),
        ("Messages",   "bell.badge.fill",                  "Real-Time Alerts"),
        ("Stage",      "person.wave.2.fill",               "Stage Display & Wi-Fi Remote")
    ]

    public var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            // Crisp 10-icon control strip (zero text overflow or clipping!)
            HStack(spacing: 3) {
                ForEach(tabSpecs, id: \.id) { tab in
                    let active = activeTab == tab.id
                    Button(action: { activeTab = tab.id }) {
                        Image(systemName: tab.icon)
                            .font(.system(size: 11.5, weight: .semibold))
                            .frame(maxWidth: .infinity)
                            .padding(.vertical, 6)
                            .background(active
                                        ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.22)
                                        : BrandTokens.BoothDark.surfaceElevated.swiftUIColor)
                            .foregroundColor(active
                                             ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                             : BrandTokens.BoothDark.textSecondary.swiftUIColor)
                            .cornerRadius(5)
                            .overlay(
                                RoundedRectangle(cornerRadius: 5)
                                    .stroke(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.6) : Color.clear, lineWidth: 1)
                            )
                    }
                    .buttonStyle(.plain)
                    .help(tab.tip)
                }
            }

            Group {
                switch activeTab {
                case "Macros":
                    macrosTab
                case "Looks":
                    looksTab
                case "Timers":
                    timersTab
                case "Props":
                    propsTab
                case "Audio":
                    audioTab
                case "Broadcast":
                    broadcastTab
                case "Production":
                    productionTab
                case "Ecosystem":
                    ecosystemTab
                case "Messages":
                    messagesTab
                default:
                    stageTab
                }
            }
            .padding(8)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
            .cornerRadius(6)
            .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))
        }
    }

    private var macrosTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 6) {
                Text("MACROS")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                Spacer()
                BoothIconButton(systemImage: "chevron.left", tooltip: "Previous Slide") {
                    store.previousSlide()
                }
                BoothIconButton(
                    systemImage: "chevron.right",
                    tooltip: "Next Slide",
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
                                .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                                .lineLimit(1)
                            Spacer()
                            Image(systemName: "bolt.fill")
                                .font(.system(size: 9.5, weight: .semibold))
                                .foregroundColor(colorFromHex(macro.colorHex).opacity(0.85))
                        }
                        .padding(.horizontal, 10)
                        .padding(.vertical, 7)
                        .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)
                        .cornerRadius(6)
                        .overlay(RoundedRectangle(cornerRadius: 6).stroke(colorFromHex(macro.colorHex).opacity(0.4), lineWidth: 1))
                    }
                    .buttonStyle(.plain)
                    .help("\(macro.name) (\(macro.actionCount) actions)")
                }
            }
        }
    }

    private var audioTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Text("MULTI-CHANNEL AUDIO")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                Spacer()
                Picker("Bus", selection: $selectedAudioBusId) {
                    ForEach(store.audioBuses) { bus in
                        Text("\(bus.name) (Ch \(bus.channelStart)-\(bus.channelStart + bus.channelCount - 1))").tag(bus.id)
                    }
                }
                .labelsHidden()
                .controlSize(.small)
                .frame(maxWidth: 160)

                Button("Add Track…") { pickAudioTrackFile() }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
            }

            if store.audioTracks.isEmpty {
                Text("No tracks queued. Add WAV, MP3, or M4A tracks routed to discrete FOH / Stream / Stage buses.")
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
            } else {
                ForEach(store.audioTracks) { track in
                    HStack(spacing: 6) {
                        Button(action: {
                            if track.isPlaying { store.stopAudio() } else { store.playAudioTrack(track.id) }
                        }) {
                            Image(systemName: track.isPlaying ? "stop.fill" : "play.fill")
                                .font(.system(size: 10))
                        }
                        .buttonStyle(.borderedProminent)
                        .tint(track.isPlaying ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.Semantic.tallyPreview.swiftUIColor)
                        .controlSize(.mini)

                        VStack(alignment: .leading, spacing: 1) {
                            Text(track.title)
                                .font(.system(size: 11, weight: .semibold))
                                .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                                .lineLimit(1)
                            Text("Bus: \(track.busId)")
                                .font(.system(size: 9, design: .monospaced))
                                .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                        }
                        Spacer()
                    }
                }
            }

            if !store.broadcastStatus.activeAudioTrackPath.isEmpty {
                HStack {
                    Text("Playing on Ch \(store.broadcastStatus.activeAudioChannelStart)+")
                        .font(.system(size: 10, design: .monospaced))
                        .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    Spacer()
                    Button("Stop Audio") { store.stopAudio() }
                        .buttonStyle(.bordered)
                        .controlSize(.mini)
                }
            }
        }
    }

    private var broadcastTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Circle()
                    .fill(store.broadcastStatus.ndiSenderActive
                          ? BrandTokens.Semantic.tallyLive.swiftUIColor
                          : (store.broadcastStatus.ndiRuntimeAvailable ? BrandTokens.Semantic.tallyPreview.swiftUIColor : .gray))
                    .frame(width: 8, height: 8)
                VStack(alignment: .leading, spacing: 1) {
                    Text("NDI Alpha Output (Dynamic Bridge)")
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                    Text(store.broadcastStatus.ndiRuntimeAvailable ? "Runtime Ready • \(store.broadcastStatus.ndiSourceName)" : "NDI Runtime Not Installed")
                        .font(.system(size: 9.5))
                        .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                }
                Spacer()
                Button(store.broadcastStatus.ndiSenderActive ? "Stop NDI" : "Start NDI") {
                    store.toggleNdiOutput()
                }
                .buttonStyle(.borderedProminent)
                .tint(store.broadcastStatus.ndiSenderActive ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .controlSize(.small)
            }

            HStack {
                Toggle("Live Camera Input (Layer 2)", isOn: Binding(
                    get: { store.broadcastStatus.liveVideoInputEnabled },
                    set: { _ in store.toggleLiveVideoInput() }
                ))
                .toggleStyle(.switch)
                .font(.system(size: 11))
            }

            HStack {
                Text("DeckLink SDI Key+Fill:")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                Text(store.broadcastStatus.deckLinkRuntimeAvailable ? "Desktop Video Detected" : "Not Detected")
                    .font(.system(size: 10.5, weight: .semibold, design: .monospaced))
                    .foregroundColor(store.broadcastStatus.deckLinkRuntimeAvailable
                                     ? BrandTokens.Semantic.tallyPreview.swiftUIColor
                                     : BrandTokens.BoothDark.textMuted.swiftUIColor)
            }

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            Text(store.stageServerRunning
                 ? "OpenAPI Companion & Mobile Remote: http://localhost:\(store.stageServerPort)/remote"
                 : "Start LAN Server (Stage tab) to enable Bitfocus Companion /v1/* & Wi-Fi /remote")
                .font(.system(size: 10, design: .monospaced))
                .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
        }
    }

    private var productionTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text("PROJECTOR EDGE BLEND & LED WARP")
                .font(.system(size: 10, weight: .bold))
                .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)

            HStack(spacing: 8) {
                Text("L \(Int(store.blendLeft * 100))%").font(.system(size: 10, design: .monospaced))
                Slider(value: Binding(
                    get: { store.blendLeft },
                    set: { store.applyEdgeBlend(left: $0, right: store.blendRight) }
                ), in: 0...0.35)
                Text("R \(Int(store.blendRight * 100))%").font(.system(size: 10, design: .monospaced))
                Slider(value: Binding(
                    get: { store.blendRight },
                    set: { store.applyEdgeBlend(left: store.blendLeft, right: $0) }
                ), in: 0...0.35)
                Button("Reset") { store.resetScreenWarp() }
                    .buttonStyle(.bordered)
                    .controlSize(.mini)
            }

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            HStack(spacing: 6) {
                Button(store.productionStatus.isRecording ? "Stop Rec (\(store.productionStatus.recordedFrames)f)" : "Record MP4") {
                    store.toggleProgramRecording()
                }
                .buttonStyle(.borderedProminent)
                .tint(store.productionStatus.isRecording ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .controlSize(.small)

                Button(store.productionStatus.isStreamingRtmp ? "Stop RTMP" : "Start RTMP") {
                    store.toggleRtmpStream(url: rtmpUrlInput)
                }
                .buttonStyle(.bordered)
                .controlSize(.small)

                Spacer()

                Picker("Locale", selection: Binding(
                    get: { store.productionStatus.activeLocale },
                    set: { store.setLocale($0) }
                )) {
                    ForEach(["en", "es", "pt", "fr", "de", "ko", "ar", "he"], id: \.self) { loc in
                        Text(loc.uppercased()).tag(loc)
                    }
                }
                .labelsHidden()
                .controlSize(.small)
                .frame(width: 68)
            }

            HStack(spacing: 6) {
                Toggle("Live Captions", isOn: Binding(
                    get: { store.productionStatus.liveCaptionsEnabled },
                    set: { store.setLiveCaptionsEnabled($0) }
                ))
                .toggleStyle(.switch)
                .font(.system(size: 11))

                TextField("Whisper / Caption text…", text: $captionInput)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 10.5))

                Button("Push") { store.pushLiveCaption(captionInput, isFinal: true) }
                    .buttonStyle(.bordered)
                    .controlSize(.mini)
            }

            HStack {
                Text("Plugins: \(store.productionStatus.loadedPluginsCount) • UI: \"\(store.translateUiKey("go_live"))\"\(store.productionStatus.localeIsRtl ? " (RTL)" : "")")
                    .font(.system(size: 10, design: .monospaced))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                Spacer()
                Button("Load Plugin…") { pickPluginDylib() }
                    .buttonStyle(.bordered)
                    .controlSize(.mini)
            }
        }
    }

    private func pickPluginDylib() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        if panel.runModal() == .OK, let url = panel.url {
            store.loadPlugin(path: url.path)
        }
    }

    private var ecosystemTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text("FORMATS, .PZTPKG BUNDLES & CCLI")
                .font(.system(size: 10, weight: .bold))
                .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)

            HStack(spacing: 6) {
                Button("Import Song/PPTX…") { pickEcosystemImportFile() }
                    .buttonStyle(.borderedProminent)
                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    .controlSize(.small)

                Button("Export .pztpkg") { saveBundleFile() }
                    .buttonStyle(.bordered)
                    .controlSize(.small)

                Button("Import .pztpkg") { pickBundleFile() }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
            }

            HStack(spacing: 6) {
                Text("CCLI Logged: \(store.ccliEntries.count) song(s)")
                    .font(.system(size: 10.5, design: .monospaced))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                Spacer()
                Button("Export CCLI CSV") { saveCcliReport(format: "csv") }
                    .buttonStyle(.bordered)
                    .controlSize(.mini)
                Button("JSON") { saveCcliReport(format: "json") }
                    .buttonStyle(.bordered)
                    .controlSize(.mini)
            }

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            Text("BYOK BIBLE API (ESV · NLT · NIV · NASB)")
                .font(.system(size: 10, weight: .bold))
                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)

            HStack(spacing: 6) {
                Picker("Translation", selection: $byokProvider) {
                    Text("ESV (Crossway)").tag("esv")
                    Text("NLT (Tyndale)").tag("nlt")
                    Text("NIV (API.Bible)").tag("niv")
                    Text("NASB (API.Bible)").tag("nasb")
                }
                .labelsHidden()
                .controlSize(.small)
                .frame(width: 120)

                SecureField(byokProvider == "nlt" ? "NLT Key (or TEST)" : "API Key", text: $byokApiKey)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 11))
            }

            HStack(spacing: 6) {
                TextField("Passage (e.g. John 3:16-17)", text: $byokQuery)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 11))
                Button("Fetch") {
                    switch byokProvider {
                    case "esv":
                        if !byokApiKey.isEmpty { store.esvApiKey = byokApiKey }
                        store.fetchByokBiblePassage(provider: "esv", apiKey: byokApiKey.isEmpty ? store.esvApiKey : byokApiKey, bibleId: "esv", abbrev: "ESV", query: byokQuery)
                    case "nlt":
                        if !byokApiKey.isEmpty { store.nltApiKey = byokApiKey }
                        let key = byokApiKey.isEmpty ? (store.nltApiKey.isEmpty ? "TEST" : store.nltApiKey) : byokApiKey
                        store.fetchByokBiblePassage(provider: "nlt", apiKey: key, bibleId: key, abbrev: "NLT", query: byokQuery)
                    case "niv":
                        if !byokApiKey.isEmpty { store.apiBibleKey = byokApiKey }
                        store.fetchByokBiblePassage(provider: "api_bible", apiKey: byokApiKey.isEmpty ? store.apiBibleKey : byokApiKey, bibleId: "78a9f6124f344018-01", abbrev: "NIV", query: byokQuery)
                    default:
                        if !byokApiKey.isEmpty { store.apiBibleKey = byokApiKey }
                        store.fetchByokBiblePassage(provider: "api_bible", apiKey: byokApiKey.isEmpty ? store.apiBibleKey : byokApiKey, bibleId: "a761ca71e0b3ddcf-01", abbrev: "NASB", query: byokQuery)
                    }
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                .controlSize(.small)
                .disabled(byokProvider != "nlt" && byokApiKey.isEmpty && (byokProvider == "esv" ? store.esvApiKey.isEmpty : store.apiBibleKey.isEmpty))
            }
        }
        .onAppear { store.refreshCcliUsage() }
    }

    private func pickEcosystemImportFile() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        if panel.runModal() == .OK, let url = panel.url {
            store.importEcosystemFile(path: url.path)
        }
    }

    private func saveBundleFile() {
        let panel = NSSavePanel()
        panel.nameFieldStringValue = "SundayService.pztpkg"
        if panel.runModal() == .OK, let url = panel.url {
            store.exportServiceBundle(to: url.path, includeMedia: true)
        }
    }

    private func pickBundleFile() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        if panel.runModal() == .OK, let url = panel.url {
            store.importServiceBundle(from: url.path)
        }
    }

    private func saveCcliReport(format: String) {
        let panel = NSSavePanel()
        panel.nameFieldStringValue = "Prezent_CCLI_Report.\(format)"
        if panel.runModal() == .OK, let url = panel.url {
            store.exportCcliReport(to: url.path, format: format)
        }
    }

    private func colorFromHex(_ hex: String) -> Color {
        let cleaned = hex.trimmingCharacters(in: CharacterSet.alphanumerics.inverted)
        var rgb: UInt64 = 0
        guard Scanner(string: cleaned).scanHexInt64(&rgb), cleaned.count == 6 else {
            return BrandTokens.BrandAccents.prismCyan.swiftUIColor
        }
        return Color(
            red: Double((rgb >> 16) & 0xFF) / 255.0,
            green: Double((rgb >> 8) & 0xFF) / 255.0,
            blue: Double(rgb & 0xFF) / 255.0
        )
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

    private var looksTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text("AUDIENCE LOOKS")
                .font(.system(size: 10, weight: .bold))
                .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)

            ForEach(store.looks) { look in
                Button(action: { store.setActiveLook(look.id) }) {
                    HStack {
                        Image(systemName: look.isActive ? "checkmark.circle.fill" : "circle")
                            .foregroundColor(look.isActive ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : .secondary)
                        Text(look.name)
                            .font(.system(size: 12, weight: look.isActive ? .semibold : .regular))
                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        Spacer()
                    }
                    .padding(.vertical, 3)
                }
                .buttonStyle(.plain)
            }

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            HStack {
                Toggle("Cinema Mask (Layer 8)", isOn: Binding(
                    get: { store.isMaskEnabled },
                    set: { store.setMaskEnabled($0) }
                ))
                .toggleStyle(.switch)
                .font(.system(size: 11))
            }

            HStack(spacing: 6) {
                TextField("Lobby announcement…", text: $announcementInput)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 11))
                Button("Set") { store.setAnnouncementText(announcementInput) }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
            }
        }
    }

    private var timersTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            ForEach(store.timers) { timer in
                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(timer.name)
                            .font(.system(size: 12, weight: .semibold))
                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        Text(timer.formattedTime)
                            .font(.system(size: 16, weight: .bold, design: .monospaced))
                            .foregroundColor(timer.isOverrun
                                             ? BrandTokens.Semantic.tallyLive.swiftUIColor
                                             : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    }
                    Spacer()
                    Button(timer.isRunning ? "Pause" : "Start") {
                        store.controlTimer(timer.id, state: timer.isRunning ? PREZENT_TIMER_PAUSED : PREZENT_TIMER_RUNNING)
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(timer.isRunning ? BrandTokens.Semantic.warningOrange.swiftUIColor : BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    .controlSize(.small)

                    Button("Reset") {
                        store.resetTimer(timer.id)
                    }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                }
            }
        }
    }

    private var propsTab: some View {
        VStack(alignment: .leading, spacing: 6) {
            ForEach(store.props) { prop in
                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(prop.name)
                            .font(.system(size: 12, weight: .semibold))
                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        Text(prop.textContent)
                            .font(.system(size: 10))
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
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

    private var messagesTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text("REAL-TIME ALERT (LAYER 7)")
                .font(.system(size: 10, weight: .bold))
                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
            TextField("Nursery / parking alert message…", text: $messageInput)
                .textFieldStyle(.roundedBorder)
            HStack {
                Button("Show Alert (30s)") {
                    store.fireMessage(messageInput, autoClearSeconds: 30)
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                .controlSize(.small)

                Button("Clear Alert") {
                    store.clearMessage()
                }
                .buttonStyle(.bordered)
                .controlSize(.small)
            }
        }
    }

    private var stageTab: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Circle()
                    .fill(store.stageServerRunning ? BrandTokens.Semantic.tallyPreview.swiftUIColor : .gray)
                    .frame(width: 8, height: 8)
                Text(store.stageServerRunning
                     ? "LAN Server: :\(store.stageServerPort) (/stage, /remote, /v1/*)"
                     : "LAN Stage & Remote Server Offline")
                    .font(.system(size: 11, weight: .medium, design: .monospaced))
                    .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                Spacer()
                Button(store.stageServerRunning ? "Stop" : "Start") {
                    store.toggleStageServer()
                }
                .buttonStyle(.borderedProminent)
                .tint(store.stageServerRunning ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .controlSize(.small)
            }

            HStack(spacing: 6) {
                TextField("Send stage message to band / speaker…", text: $stageMessageInput)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 11))
                Button("Send") { store.setStageMessage(stageMessageInput) }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                Button("Clear") { store.setStageMessage("") }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
            }
        }
    }
}
