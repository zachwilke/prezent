import AppKit
import CPrezentCore
import SwiftUI
import UniformTypeIdentifiers

public struct ProPresenterSettingsView: View {
    @ObservedObject var store: EngineStore
    /// nil where Settings is shown without the app's updater / telemetry reporter (previews, tests).
    var updater: AppUpdater?
    var telemetry: TelemetryReporter?
    @State private var showTelemetryPayload = false
    @Environment(\.dismissWindow) private var dismissWindow
    @State private var newGroupName: String = ""
    @State private var newGroupColor: String = "#22D3EE"
    @State private var captionTestInput: String = "Welcome everyone, please turn to John 3:16"
    @State private var newIntervalName: String = "Pre-Service Countdown"
    @State private var newIntervalWeekday: Int = 0
    @State private var newIntervalHour: Int = 8
    @State private var newIntervalMinute: Int = 55
    @State private var newIntervalActionKind: String = "timer_start"
    @State private var newIntervalTargetId: String = "timer_countdown"
    public init(store: EngineStore) {
        self.store = store
    }

    init(store: EngineStore, updater: AppUpdater, telemetry: TelemetryReporter) {
        self.store = store
        self.updater = updater
        self.telemetry = telemetry
    }

    /// Before opening something that appears on the main window (a sheet), so it is not hidden behind Settings.
    private func closeSettingsWindow() {
        dismissWindow(id: PrezentWindowID.settings)
    }

    public var body: some View {
        // The lock is enforced here, not only by the menus: this window can be reached however macOS reopens it.
        if store.isBoothLocked {
            VStack(spacing: 10) {
                Image(systemName: "lock.fill")
                    .font(.system(size: 28))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                Text("Settings are locked in Volunteer Booth Mode.")
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
            .onAppear { closeSettingsWindow() }
        } else {
            settingsContent
        }
    }

    private var settingsContent: some View {
        VStack(spacing: 0) {
            // Luminous Prism Settings Header
            HStack(spacing: 10) {
                PrezentPrismMark(size: 24)
                Text("Settings")
                    .font(.system(size: 15, weight: .bold))
                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                Text("· \(store.selectedSettingsTab.rawValue)")
                    .font(.system(size: 13, weight: .medium))
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                Spacer()
                BoothIconButton(systemImage: "keyboard", label: "Keys", tooltip: "Open Custom Key Mappings") {
                    store.showKeyMappings = true
                }
            }
            .padding(.horizontal, 14)
            .padding(.vertical, 10)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            HStack(spacing: 0) {
                // Left 12-Tab ProPresenter Settings Rail
                ScrollView {
                    VStack(spacing: 3) {
                        ForEach(PrezentSettingsTab.allCases) { tab in
                            let active = store.selectedSettingsTab == tab
                            Button(action: { store.selectedSettingsTab = tab }) {
                                HStack(spacing: 9) {
                                    Image(systemName: tab.icon)
                                        .font(.system(size: 12, weight: .semibold))
                                        .frame(width: 18)
                                    Text(tab.rawValue)
                                        .font(.system(size: 12, weight: active ? .semibold : .medium))
                                    Spacer()
                                }
                                .padding(.horizontal, 10)
                                .padding(.vertical, 7)
                                .foregroundColor(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textSecondary.swiftUIColor)
                                .background(active ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
                                .cornerRadius(6)
                                .overlay(
                                    RoundedRectangle(cornerRadius: 6)
                                        .stroke(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.45) : Color.clear, lineWidth: 1)
                                )
                            }
                            .buttonStyle(.plain)
                        }
                    }
                    .padding(10)
                }
                .frame(width: 170)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                // Right Content Pane
                ScrollView {
                    VStack(alignment: .leading, spacing: 16) {
                        switch store.selectedSettingsTab {
                        case .general:       generalTab
                        case .screens:       screensTab
                        case .stageLayout:   stageLayoutTab
                        case .inputs:        inputsTab
                        case .audio:         audioTab
                        case .importPresets: importTab
                        case .media:         mediaTab
                        case .labels:        labelsTab
                        case .network:       networkTab
                        case .devices:       devicesTab
                        case .integrations:  integrationsTab
                        case .sync:          syncTab
                        case .advanced:      advancedTab
                        }
                    }
                    .padding(18)
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
            }
        }
        .prezentAppearance(store: store)
        .frame(minWidth: 880, minHeight: 620)
        .onAppear { store.refreshCcliUsage() }
    }

    // MARK: - 1. General
    private var generalTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("Appearance & Low Light (Crowd Mode)", icon: store.appearanceMode.icon) {
                HStack(spacing: 10) {
                    ForEach(PrezentAppearanceMode.allCases) { mode in
                        let selected = store.appearanceMode == mode
                        let preview = mode.palette
                        Button(action: { store.setAppearanceMode(mode) }) {
                            VStack(alignment: .leading, spacing: 8) {
                                // Mini console color swatch preview
                                VStack(spacing: 3) {
                                    HStack(spacing: 4) {
                                        Circle().fill(preview.accentPrimary.swiftUIColor).frame(width: 6, height: 6)
                                        RoundedRectangle(cornerRadius: 2).fill(preview.textPrimary.swiftUIColor.opacity(0.65)).frame(height: 4)
                                    }
                                    HStack(spacing: 4) {
                                        RoundedRectangle(cornerRadius: 3).fill(preview.surfaceElevated.swiftUIColor).frame(width: 24, height: 22)
                                        RoundedRectangle(cornerRadius: 3).fill(preview.surfacePanel.swiftUIColor).frame(maxWidth: .infinity, maxHeight: 22)
                                            .overlay(RoundedRectangle(cornerRadius: 3).stroke(preview.borderSubtle.swiftUIColor, lineWidth: 0.7))
                                    }
                                }
                                .padding(6)
                                .background(preview.surfaceCanvas.swiftUIColor)
                                .cornerRadius(6)
                                .overlay(
                                    RoundedRectangle(cornerRadius: 6)
                                        .stroke(preview.borderStrong.swiftUIColor, lineWidth: 1)
                                )
                                .overlay {
                                    if mode == .lowLight {
                                        Color.black.opacity(0.35).cornerRadius(6)
                                    }
                                }

                                HStack(spacing: 5) {
                                    Image(systemName: mode.icon)
                                        .font(.system(size: 11, weight: .semibold))
                                        .foregroundColor(selected ? BrandTokens.Surface.accentPrimary.swiftUIColor : BrandTokens.Surface.textSecondary.swiftUIColor)
                                    Text(mode.title)
                                        .font(.system(size: 11.5, weight: .semibold))
                                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                        .lineLimit(1)
                                }

                                Text(mode.subtitle)
                                    .font(.system(size: 10))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                    .lineLimit(2)
                                    .fixedSize(horizontal: false, vertical: true)
                            }
                            .padding(9)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .background(selected ? BrandTokens.Surface.surfaceElevated.swiftUIColor : BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(8)
                            .overlay(
                                RoundedRectangle(cornerRadius: 8)
                                    .stroke(selected ? BrandTokens.Surface.accentPrimary.swiftUIColor : BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: selected ? 1.5 : 1)
                            )
                        }
                        .buttonStyle(.plain)
                    }
                }

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                HStack(spacing: 10) {
                    Text("Low Light Crowd Dimmer")
                        .font(.system(size: 12))
                    Spacer()
                    Slider(
                        value: Binding(
                            get: { store.lowLightDimLevel },
                            set: { val in
                                store.lowLightDimLevel = val
                                if store.appearanceMode != .lowLight {
                                    store.setAppearanceMode(.lowLight)
                                }
                            }
                        ),
                        in: 0.15...0.78
                    )
                    .frame(width: 180)
                    Text("\(Int(round(store.lowLightDimLevel * 100)))%")
                        .font(.system(size: 11, weight: .semibold, design: .monospaced))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        .frame(width: 38, alignment: .trailing)
                }

                Toggle("Warm Sanctuary Filter (reduce blue light spill when operating from the crowd)", isOn: $store.lowLightWarmFilter)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                HStack(spacing: 6) {
                    Image(systemName: "checkmark.shield.fill")
                        .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    Text("Operator console only: Low Light never dims fullscreen Live Audience GPU outputs or NDI feeds. Toggle anytime with ⇧⌘L.")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }
            }

            settingsCard("Power & Sleep Protection", icon: store.preventSleepWhileOpen ? "bolt.shield.fill" : "moon.zzz") {
                Toggle("Keep computer and displays awake while Prezent is open", isOn: $store.preventSleepWhileOpen)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                HStack(spacing: 6) {
                    Image(systemName: store.isSleepPreventionActive ? "checkmark.circle.fill" : "moon.fill")
                        .foregroundColor(
                            store.isSleepPreventionActive
                                ? BrandTokens.Semantic.tallyPreview.swiftUIColor
                                : BrandTokens.Surface.textMuted.swiftUIColor
                        )
                    Text(
                        store.isSleepPreventionActive
                            ? "Active · Display dimming, screensavers, and idle system sleep are prevented while Prezent is open."
                            : "Off · macOS Energy / Lock Screen power settings control sleep normally."
                    )
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }
            }

            if let updater, updater.isAvailable {
                settingsCard("Software Updates", icon: "arrow.down.circle") {
                    UpdatesSettingsContent(updater: updater)
                }
            }

            settingsCard("Anonymous Usage Statistics", icon: "chart.bar.xaxis") {
                Toggle("Share anonymous usage statistics to help improve Prezent", isOn: $store.shareAnonymousUsage)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))
                Text("Your computer's hardware and macOS version, Prezent's version and language, and once a day which features were used and a rough library size. Never library content, titles, file names, device or computer names, network details or anything that identifies you or your church. Turning this off also deletes the random ID used.")
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)
                if let telemetry {
                    DisclosureGroup("Show what's sent", isExpanded: $showTelemetryPayload) {
                        ScrollView {
                            Text(showTelemetryPayload ? telemetry.preview(store: store) : "")
                                .font(.system(size: 10.5, design: .monospaced))
                                .textSelection(.enabled)
                                .frame(maxWidth: .infinity, alignment: .leading)
                        }
                        .frame(height: 220)
                    }
                    .font(.system(size: 11.5))
                }
            }

            settingsCard("Workspace & Familiarity", icon: "square.grid.2x2") {
                HStack {
                    Text("Operator Interface Mode")
                        .font(.system(size: 12))
                    Spacer()
                    Picker("", selection: Binding(
                        get: { store.workspaceMode },
                        set: { store.setWorkspaceMode($0) }
                    )) {
                        ForEach(WorkspaceMode.allCases) { mode in
                            Text(mode.title).tag(mode)
                        }
                    }
                    .labelsHidden()
                    .frame(width: 240)
                }

                HStack {
                    Text("Slide Transition Effect")
                        .font(.system(size: 12))
                    Spacer()
                    Picker("", selection: Binding(
                        get: { store.transitionKind },
                        set: { store.setTransitionKind($0) }
                    )) {
                        ForEach(TransitionKindOption.allCases) { opt in
                            Text(opt.title).tag(opt)
                        }
                    }
                    .labelsHidden()
                    .frame(width: 240)
                }

                HStack {
                    Text("Slide Transition Duration")
                        .font(.system(size: 12))
                    Spacer()
                    Picker("", selection: $store.slideTransitionMs) {
                        Text("Cut (Instant · 0 ms)").tag(0)
                        Text("Fast (150 ms)").tag(150)
                        Text("Smooth (220 ms)").tag(220)
                        Text("Worship (400 ms)").tag(400)
                        Text("Slow Fade (700 ms)").tag(700)
                    }
                    .labelsHidden()
                    .frame(width: 240)
                }

                Toggle("Show House of Worship Integrations (Bibles, SongSelect, PCO, Copyright)", isOn: $store.showHouseOfWorshipIntegrations)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                Toggle("Advance Schedule after Go Live is pressed (EasyWorship Classic behavior)", isOn: $store.advanceScheduleAfterGoLive)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                Toggle("Show Live Output Screen automatically on startup", isOn: $store.showLiveScreenOnStartup)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                HStack {
                    Text("Preferred Language")
                        .font(.system(size: 12))
                    Spacer()
                    Picker("", selection: Binding(
                        get: { store.productionStatus.activeLocale },
                        set: { store.setLocale($0) }
                    )) {
                        Text("English (EN)").tag("en")
                        Text("Español (ES)").tag("es")
                        Text("Português (PT)").tag("pt")
                        Text("Français (FR)").tag("fr")
                        Text("Deutsch (DE)").tag("de")
                        Text("한국어 (KO)").tag("ko")
                        Text("العربية (AR · RTL)").tag("ar")
                        Text("עברית (HE · RTL)").tag("he")
                    }
                    .labelsHidden()
                    .frame(width: 190)
                }
            }

            settingsCard("Visual Theme & Slide Designer", icon: "paintbrush.pointed.fill") {
                HStack(spacing: 12) {
                    VStack(alignment: .leading, spacing: 3) {
                        Text("Customize fonts, stroke outlines, drop shadows, scrim bars, and text box positions.")
                            .font(.system(size: 11.5))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text("\(store.themeConfigs.count) themes saved · pixel-identical HarfBuzz + FreeType rendering on macOS & Windows.")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    Button {
                        closeSettingsWindow()
                        store.showThemeDesigner = true
                    } label: {
                        Label("Open Theme Designer…", systemImage: "paintbrush.pointed.fill")
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                }
            }

            if store.showHouseOfWorshipIntegrations {
                settingsCard("Legal Copyright & CCLI Footer Overlay", icon: "c.circle.fill") {
                    Text("Renders legal song title, author, copyright notice, CCLI Song #, and your church's CCLI License # directly onto the live output canvas.")
                        .font(.system(size: 10.5))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)

                    Toggle("Render Copyright & CCLI Footer on Song Slides", isOn: $store.enableCopyrightDisplay)
                        .toggleStyle(.switch)
                        .font(.system(size: 12))

                    HStack {
                        Text("CCLI License #")
                            .font(.system(size: 12))
                            .frame(width: 110, alignment: .leading)
                        TextField("e.g. 1234567", text: $store.ccliLicenseNumber)
                            .textFieldStyle(.roundedBorder)
                            .frame(width: 160)
                        Spacer()
                        Text("Show On")
                            .font(.system(size: 11.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Picker("", selection: $store.copyrightSlideTarget) {
                            Text("First Slide").tag("first")
                            Text("Last Slide").tag("last")
                            Text("First & Last").tag("first_and_last")
                            Text("All Slides").tag("all")
                        }
                        .labelsHidden()
                        .frame(width: 135)
                        .disabled(!store.enableCopyrightDisplay)
                    }

                    HStack(spacing: 14) {
                        Toggle("Song Title", isOn: Binding(
                            get: { store.copyrightConfig.showTitle },
                            set: { var c = store.copyrightConfig; c.showTitle = $0; store.updateCopyrightConfig(c) }
                        ))
                        Toggle("Author", isOn: Binding(
                            get: { store.copyrightConfig.showAuthor },
                            set: { var c = store.copyrightConfig; c.showAuthor = $0; store.updateCopyrightConfig(c) }
                        ))
                        Toggle("Copyright", isOn: Binding(
                            get: { store.copyrightConfig.showCopyright },
                            set: { var c = store.copyrightConfig; c.showCopyright = $0; store.updateCopyrightConfig(c) }
                        ))
                        Toggle("CCLI Numbers", isOn: Binding(
                            get: { store.copyrightConfig.showCcli },
                            set: { var c = store.copyrightConfig; c.showCcli = $0; store.updateCopyrightConfig(c) }
                        ))
                    }
                    .toggleStyle(.checkbox)
                    .font(.system(size: 11))
                    .disabled(!store.enableCopyrightDisplay)
                }
            }

            settingsCard("Default Text Formatting & Worship Auto-Capitalization", icon: "textformat") {
                Toggle("Normalize text size across all song slides", isOn: $store.normalizeTextSizeAcrossSlides)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                Toggle("Show Verse / Chorus label badge on screen", isOn: $store.showVerseChorusLabelOnScreen)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                Toggle("Auto-capitalize first word of each lyric line", isOn: $store.autoCapitalizeFirstWord)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                VStack(alignment: .leading, spacing: 4) {
                    Text("Always capitalize these words (comma-separated):")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    TextField("God, Lord, Jesus, He, Him, His…", text: $store.autoCapitalizeWorshipWords)
                        .textFieldStyle(.roundedBorder)
                        .font(.system(size: 11.5))
                }
            }

            settingsCard("Support Files & Workspace", icon: "folder.fill") {
                HStack {
                    Text("Storage Scope")
                        .font(.system(size: 12))
                    Spacer()
                    Picker("", selection: $store.supportFilesScope) {
                        Text("Only This User").tag("this_user")
                        Text("For All Users").tag("all_users")
                        Text("Custom Folder").tag("custom")
                    }
                    .labelsHidden()
                    .frame(width: 180)
                }
                Text("Database: ~/Library/Application Support/Prezent/prezent.sqlite3")
                    .font(.system(size: 10.5, design: .monospaced))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
            }
        }
    }

    // MARK: - 2. Screens
    private var screensTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            ScreenPositioningStudioView(store: store)

            settingsCard("Screen Utilities", icon: "slider.horizontal.3") {
                HStack(spacing: 8) {
                    BoothIconButton(
                        systemImage: "display.2",
                        label: "Configure Screens…",
                        tooltip: "Open Configure Screens (⌥⌘1)",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true
                    ) {
                        closeSettingsWindow()
                        store.showConfigureScreens = true
                    }

                    BoothIconButton(
                        systemImage: "eye.fill",
                        label: "Edit Looks…",
                        tooltip: "Open 8-Layer Audience Looks Matrix (⇧⌘1)"
                    ) {
                        closeSettingsWindow()
                        store.showEditLooks = true
                    }

                    BoothIconButton(
                        systemImage: "checkerboard.rectangle",
                        label: "Test Patterns…",
                        tooltip: "Open Calibration Test Patterns"
                    ) {
                        closeSettingsWindow()
                        store.showTestPatterns = true
                    }

                    Spacer()
                }
            }

            settingsCard("Transitions (Slide · Black · Clear · Logo)", icon: "wand.and.rays") {
                Text("Slide dissolve duration is configured under General → Slide Transition. Independent Black/Clear/Logo styles are not yet wired to the GPU renderer.")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)

                Group {
                    transitionRow("Slide Transition", config: $store.slideTransition)
                    transitionRow("Black Transition", config: $store.blackTransition)
                    transitionRow("Clear Transition", config: $store.clearTransition)
                    transitionRow("Logo Transition", config: $store.logoTransition)

                    Toggle("Lock background when possible (transition foreground text only)", isOn: $store.lockBackgroundDuringTransition)
                        .toggleStyle(.switch)
                        .font(.system(size: 12))
                }
                .disabled(true)
                .opacity(0.6)
            }

            settingsCard("Automated Service Intervals (Scheduled Timers, Macros & Pads)", icon: "clock.badge.checkmark") {
                Text("Automatically starts countdown timers, fires macros, or fades in worship pads at scheduled weekly service times.")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)

                if store.coreServiceIntervals.isEmpty {
                    Text("No automated service intervals scheduled yet. Add one below (e.g., Sunday 08:55 → Start Countdown).")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                } else {
                    ForEach(store.coreServiceIntervals) { iv in
                        HStack(spacing: 8) {
                            Toggle("", isOn: Binding(
                                get: { iv.enabled },
                                set: { val in
                                    var updated = iv
                                    updated.enabled = val
                                    store.saveCoreServiceInterval(updated)
                                }
                            ))
                            .labelsHidden()
                            .toggleStyle(.switch)
                            .controlSize(.small)

                            VStack(alignment: .leading, spacing: 1) {
                                Text(iv.name)
                                    .font(.system(size: 11.5, weight: .semibold))
                                Text("\(iv.weekdayLabel) @ \(iv.formattedTime) · \(iv.actionKind) (\(iv.targetId))")
                                    .font(.system(size: 10, design: .monospaced))
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            }
                            Spacer()
                            BoothIconButton(systemImage: "trash", tooltip: "Delete Service Interval") {
                                store.deleteCoreServiceInterval(id: iv.id)
                            }
                        }
                        .padding(.vertical, 3)
                    }
                }

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                VStack(alignment: .leading, spacing: 8) {
                    HStack(spacing: 6) {
                        TextField("Trigger Name", text: $newIntervalName)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(size: 11.5))
                        Picker("", selection: $newIntervalWeekday) {
                            Text("Every Day").tag(-1)
                            Text("Sunday").tag(0)
                            Text("Monday").tag(1)
                            Text("Tuesday").tag(2)
                            Text("Wednesday").tag(3)
                            Text("Thursday").tag(4)
                            Text("Friday").tag(5)
                            Text("Saturday").tag(6)
                        }
                        .labelsHidden()
                        .frame(width: 110)

                        Stepper(String(format: "%02dh", newIntervalHour), value: $newIntervalHour, in: 0...23)
                            .font(.system(size: 11, design: .monospaced))
                        Stepper(String(format: "%02dm", newIntervalMinute), value: $newIntervalMinute, in: 0...59)
                            .font(.system(size: 11, design: .monospaced))
                    }

                    HStack(spacing: 6) {
                        Picker("", selection: $newIntervalActionKind) {
                            Text("Start Timer").tag("timer_start")
                            Text("Reset Timer").tag("timer_reset")
                            Text("Trigger Macro").tag("macro")
                            Text("Worship Pad").tag("worship_pad")
                        }
                        .labelsHidden()
                        .frame(width: 130)

                        TextField("Target ID (e.g. timer_countdown, macro_preservice, G)", text: $newIntervalTargetId)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(size: 11, design: .monospaced))

                        BoothIconButton(systemImage: "plus.circle.fill", label: "Add", tooltip: "Add Automated Service Interval", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                            let model = CoreServiceIntervalModel(
                                id: "",
                                name: newIntervalName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty ? "Service Trigger" : newIntervalName,
                                weekday: newIntervalWeekday,
                                hour24: newIntervalHour,
                                minute: newIntervalMinute,
                                enabled: true,
                                actionKind: newIntervalActionKind,
                                targetId: newIntervalTargetId.trimmingCharacters(in: .whitespacesAndNewlines)
                            )
                            store.saveCoreServiceInterval(model)
                        }
                    }
                }
            }

            settingsCard("Keying & Capture", icon: "sparkles.tv") {
                HStack {
                    Text("Alpha Key Mode (NDI)")
                        .font(.system(size: 12))
                    Spacer()
                    Picker("", selection: $store.alphaKeyMode) {
                        Text("Premultiplied").tag("premultiplied")
                        Text("Straight").tag("straight")
                    }
                    .labelsHidden()
                    .frame(width: 160)
                    .disabled(true)
                    .help("NDI output currently sends premultiplied RGBA frames.")
                }

                HStack {
                    Text("Program Recording & RTMP Streaming")
                        .font(.system(size: 12))
                    Spacer()
                    BoothIconButton(systemImage: "record.circle", label: "Capture Settings…", tooltip: "Configure Disk MP4/HEVC & RTMP Streaming") {
                        closeSettingsWindow()
                        store.showCaptureSettings = true
                    }
                }
            }
        }
    }

    // MARK: - 3. Inputs
    private var inputsTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("Video Inputs (Layer 2)", icon: "video.fill") {
                Toggle("Enable Live Camera / Capture Input", isOn: Binding(
                    get: { store.broadcastStatus.liveVideoInputEnabled },
                    set: { _ in store.toggleLiveVideoInput() }
                ))
                .toggleStyle(.switch)
                .font(.system(size: 12))
                // Turning it off always stays possible; turning it on needs a renderer with camera input.
                .disabled(!store.canUseLiveCamera && !store.broadcastStatus.liveVideoInputEnabled)
                .help(store.canUseLiveCamera ? "Show a live camera / capture device on Video Layer 2" : store.unavailableReason("Live camera input"))

                HStack {
                    Text("Blackmagic DeckLink SDK")
                        .font(.system(size: 12))
                    Spacer()
                    Text(store.broadcastStatus.deckLinkRuntimeAvailable ? "Detected (SDI Output Not Yet Implemented)" : "Not Detected")
                        .font(.system(size: 11, weight: .semibold, design: .monospaced))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                }

                HStack {
                    Text("NDI Output Bridge (\(store.broadcastStatus.ndiSourceName))")
                        .font(.system(size: 12))
                    Spacer()
                    BoothIconButton(
                        systemImage: "antenna.radiowaves.left.and.right",
                        label: store.broadcastStatus.ndiSenderActive ? "Stop NDI" : "Start NDI",
                        tooltip: "Toggle NDI Alpha Broadcast Output",
                        tint: store.broadcastStatus.ndiSenderActive ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true
                    ) {
                        store.toggleNdiOutput()
                    }
                }
            }

            settingsCard("Audio Inputs", icon: "mic.fill") {
                Text("Live audio input routing and A/V sync delay are not yet implemented.")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)
                Group {
                    HStack {
                        Text("Input Activation Mode")
                            .font(.system(size: 12))
                        Spacer()
                        Picker("", selection: $store.audioInputMode) {
                            Text("Off").tag("off")
                            Text("On (Always)").tag("on")
                            Text("Auto Off (Mute during FG video)").tag("auto_off")
                            Text("Auto On (Follow Video Input)").tag("auto_on")
                        }
                        .labelsHidden()
                        .frame(width: 240)
                    }

                    HStack {
                        Text("Audio Input Delay (A/V Sync)")
                            .font(.system(size: 12))
                        Spacer()
                        Stepper("\(store.audioInputDelayMs) ms", value: $store.audioInputDelayMs, in: 0...500, step: 10)
                            .font(.system(size: 11.5, design: .monospaced))
                    }
                }
                .disabled(true)
                .opacity(0.6)
            }
        }
    }

    // MARK: - 4. Audio (Multi-Bus Channel Routing, Worship Pads & A/V Sync Delay)
    private var audioTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("Audio Engine, NDI Audio & A/V Lip-Sync Delay", icon: "speaker.wave.2.fill") {
                Toggle("Embed Mixed Audio into Active NDI Broadcast Output", isOn: Binding(
                    get: { store.coreAudioNdiEmbed },
                    set: { store.setCoreAudioNdiEmbed($0) }
                ))
                .toggleStyle(.switch)
                .font(.system(size: 12))

                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Main Output A/V Sync Delay")
                            .font(.system(size: 12))
                        Text("Compensates for projector / scaler video latency (0–500 ms)")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    Stepper("\(store.coreAudioDelayMs) ms", value: Binding(
                        get: { store.coreAudioDelayMs },
                        set: { store.setCoreAudioDelayMs($0) }
                    ), in: 0...500, step: 10)
                    .font(.system(size: 11.5, design: .monospaced))
                }

                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Stream / NDI Audio Delay")
                            .font(.system(size: 12))
                        Text("Delays only the audio sent with NDI / the livestream (0–500 ms). Usually 0: the stream's picture has no projector latency.")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    Stepper("\(store.streamAudioDelayMs) ms", value: Binding(
                        get: { store.streamAudioDelayMs },
                        set: { store.setStreamAudioDelayMs($0) }
                    ), in: 0...500, step: 10)
                    .font(.system(size: 11.5, design: .monospaced))
                }
            }

            settingsCard("Multi-Bus Physical Channel Matrix (FOH · Stream · Stage)", icon: "slider.horizontal.3") {
                Text("Map each logical Prezent audio bus onto discrete channels of any multi-channel USB, Dante, or MADI audio interface.")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)

                ForEach(store.audioBuses) { bus in
                    VStack(alignment: .leading, spacing: 6) {
                        HStack(spacing: 8) {
                            Text(bus.name)
                                .font(.system(size: 12, weight: .semibold))
                            Spacer()
                            Stepper("Ch \(bus.channelStart)–\(bus.channelStart + bus.channelCount - 1)", value: Binding(
                                get: { bus.channelStart },
                                set: { store.updateAudioBus(id: bus.id, channelStart: $0, channelCount: bus.channelCount, gainDb: bus.gainDb, muted: bus.muted) }
                            ), in: 1...31, step: 2)
                            .font(.system(size: 11, design: .monospaced))

                            Toggle("Mute", isOn: Binding(
                                get: { bus.muted },
                                set: { store.updateAudioBus(id: bus.id, channelStart: bus.channelStart, channelCount: bus.channelCount, gainDb: bus.gainDb, muted: $0) }
                            ))
                            .toggleStyle(.checkbox)
                            .font(.system(size: 11))
                        }

                        HStack(spacing: 8) {
                            Text("Gain")
                                .font(.system(size: 10.5))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            Slider(value: Binding(
                                get: { Double(bus.gainDb) },
                                set: { store.updateAudioBus(id: bus.id, channelStart: bus.channelStart, channelCount: bus.channelCount, gainDb: Float($0), muted: bus.muted) }
                            ), in: -36...12)
                            Text(String(format: "%+.1f dB", bus.gainDb))
                                .font(.system(size: 10.5, design: .monospaced))
                                .frame(width: 58, alignment: .trailing)
                        }
                    }
                    .padding(8)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(6)
                }
            }

            settingsCard("Ambient Worship Pads (12-Key Synth w/ 2s Crossfade)", icon: "waveform") {
                HStack(spacing: 8) {
                    Text(store.worshipPad.active ? "Playing Key of \(store.worshipPad.keyName)" : "Pad Standby")
                        .font(.system(size: 12, weight: .semibold))
                        .foregroundColor(store.worshipPad.active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textSecondary.swiftUIColor)
                    Spacer()
                    Picker("Bus", selection: Binding(
                        get: { store.worshipPad.busId },
                        set: { newBus in
                            store.worshipPad.busId = newBus
                            if store.worshipPad.active {
                                store.startWorshipPad(key: store.worshipPad.keyName, busId: newBus)
                            }
                        }
                    )) {
                        ForEach(store.audioBuses) { b in
                            Text(b.name).tag(b.id)
                        }
                    }
                    .frame(width: 140)

                    if store.worshipPad.active {
                        BoothIconButton(systemImage: "stop.fill", label: "Fade Out", tooltip: "Smooth 2-second pad fade out", tint: BrandTokens.Semantic.tallyLive.swiftUIColor, isProminent: true) {
                            store.stopWorshipPad()
                        }
                    }
                }

                LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 6), count: 6), spacing: 6) {
                    ForEach(WorshipPadModel.allKeys, id: \.self) { key in
                        let isPlaying = store.worshipPad.active && store.worshipPad.keyName == key
                        Button(action: {
                            if isPlaying { store.stopWorshipPad() } else { store.startWorshipPad(key: key) }
                        }) {
                            Text(key)
                                .font(.system(size: 12, weight: .bold, design: .monospaced))
                                .frame(maxWidth: .infinity)
                                .padding(.vertical, 6)
                                .background(isPlaying ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                                .foregroundColor(isPlaying ? Color.black : BrandTokens.Surface.textPrimary.swiftUIColor)
                                .cornerRadius(6)
                                .overlay(RoundedRectangle(cornerRadius: 6).stroke(isPlaying ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                        }
                        .buttonStyle(.plain)
                    }
                }

                HStack(spacing: 8) {
                    Text("Pad Level")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    Slider(value: Binding(
                        get: { Double(store.worshipPad.volume) },
                        set: { store.setWorshipPadVolume(Float($0)) }
                    ), in: 0...1)
                    Text("\(Int(round(store.worshipPad.volume * 100)))%")
                        .font(.system(size: 11, design: .monospaced))
                        .frame(width: 38, alignment: .trailing)
                }
            }
        }
    }

    // MARK: - 5. Import (Media Import Presets)
    private var importTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Media import scaling and cue behavior presets are not yet wired to the GPU renderer. Background images/videos currently scale to fill and loop automatically.")
                .font(.system(size: 11))
                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                .fixedSize(horizontal: false, vertical: true)

            Group {
                settingsCard("Scaling Presets", icon: "aspectratio.fill") {
                    HStack {
                        Text("Background Scaling")
                            .font(.system(size: 12))
                        Spacer()
                        Picker("", selection: $store.bgScalingMode) {
                            Text("Scale to Fill").tag("fill")
                            Text("Scale to Fit").tag("fit")
                            Text("Stretch to Fill").tag("stretch")
                            Text("Scale and Blur").tag("blur")
                        }
                        .labelsHidden()
                        .frame(width: 170)
                    }

                    HStack {
                        Text("Foreground Scaling")
                            .font(.system(size: 12))
                        Spacer()
                        Picker("", selection: $store.fgScalingMode) {
                            Text("Scale to Fit").tag("fit")
                            Text("Scale to Fill").tag("fill")
                            Text("Stretch to Fill").tag("stretch")
                            Text("Scale and Blur").tag("blur")
                        }
                        .labelsHidden()
                        .frame(width: 170)
                    }
                }

                settingsCard("Default Cue Playback Behavior", icon: "play.rectangle.fill") {
                    HStack {
                        Text("Images Import As")
                            .font(.system(size: 12))
                        Spacer()
                        Picker("", selection: $store.defaultImageLayer) {
                            Text("Background").tag("background")
                            Text("Foreground").tag("foreground")
                        }
                        .labelsHidden()
                        .frame(width: 160)
                    }

                    HStack {
                        Text("Video Playback")
                            .font(.system(size: 12))
                        Spacer()
                        Picker("", selection: $store.defaultVideoPlayback) {
                            Text("Loop").tag("loop")
                            Text("Stop at End").tag("stop")
                        }
                        .labelsHidden()
                        .frame(width: 160)
                    }

                    HStack {
                        Text("Audio Playback")
                            .font(.system(size: 12))
                        Spacer()
                        Picker("", selection: $store.defaultAudioPlayback) {
                            Text("Stop").tag("stop")
                            Text("Loop").tag("loop")
                            Text("Play Next").tag("next")
                        }
                        .labelsHidden()
                        .frame(width: 160)
                    }
                }
            }
            .disabled(true)
            .opacity(0.6)
        }
    }

    // MARK: - 6. Media (High-Refresh Video Engine + Asset Management)
    private var mediaTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("High-Refresh-Rate GPU Video Playback (60 / 120 / 144 / 240 Hz)", icon: "gauge.with.dots.needle.67percent") {
                HStack(spacing: 12) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Display Refresh")
                            .font(.system(size: 10))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        Text("\(Int(round(store.playbackTelemetry.displayRefreshHz))) Hz")
                            .font(.system(size: 13, weight: .bold, design: .monospaced))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    }
                    Divider().frame(height: 26)
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Live FPS")
                            .font(.system(size: 10))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        Text(String(format: "%.1f fps", store.playbackTelemetry.measuredFps))
                            .font(.system(size: 13, weight: .bold, design: .monospaced))
                            .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    }
                    Divider().frame(height: 26)
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Dropped")
                            .font(.system(size: 10))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        Text("\(store.playbackTelemetry.droppedFrames)")
                            .font(.system(size: 13, weight: .bold, design: .monospaced))
                            .foregroundColor(store.playbackTelemetry.droppedFrames == 0 ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    }
                    Divider().frame(height: 26)
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Color / Decode Pipeline")
                            .font(.system(size: 10))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        Text("\(store.playbackTelemetry.pixelFormat) · \(store.playbackTelemetry.pacerMode)")
                            .font(.system(size: 11, weight: .semibold, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                            .lineLimit(1)
                    }
                    Spacer()
                }
                .padding(8)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(6)

                HStack {
                    Text("Target Output Refresh Rate")
                        .font(.system(size: 12))
                    Spacer()
                    Picker("", selection: Binding(
                        get: { store.videoConfig.targetRefreshHz },
                        set: { val in
                            var c = store.videoConfig
                            c.targetRefreshHz = val
                            store.updateVideoConfig(c)
                        }
                    )) {
                        Text("Auto (Match Display · \(Int(round(store.playbackTelemetry.displayRefreshHz))) Hz)").tag(0)
                        Text("60 Hz (Broadcast Standard)").tag(60)
                        Text("120 Hz (ProMotion / High-FPS LED)").tag(120)
                        Text("144 Hz (High-Refresh Monitor)").tag(144)
                        Text("240 Hz (Ultra-Low-Latency)").tag(240)
                    }
                    .labelsHidden()
                    .frame(width: 245)
                }

                Toggle("10-Bit HDR / Wide-Color Video Pipeline (P010 / ProRes / HEVC Main10)", isOn: Binding(
                    get: { store.videoConfig.highQuality10Bit },
                    set: { val in var c = store.videoConfig; c.highQuality10Bit = val; store.updateVideoConfig(c) }
                ))
                .toggleStyle(.switch)
                .font(.system(size: 12))

                Toggle("Tear-Free VSync Lock (CVDisplayLink + Triple-Buffered Swapchain)", isOn: Binding(
                    get: { store.videoConfig.vsyncEnabled },
                    set: { val in var c = store.videoConfig; c.vsyncEnabled = val; store.updateVideoConfig(c) }
                ))
                .toggleStyle(.switch)
                .font(.system(size: 12))

                Toggle("Hardware Zero-Copy Video Decode (Apple Media Engine / NVDEC / VCN / Quick Sync)", isOn: Binding(
                    get: { store.videoConfig.hwVideoDecode },
                    set: { val in var c = store.videoConfig; c.hwVideoDecode = val; store.updateVideoConfig(c) }
                ))
                .toggleStyle(.switch)
                .font(.system(size: 12))
            }

            settingsCard("Watch Folders & Smart Media Library", icon: "folder.badge.gearshape") {
                WatchFoldersMediaView(store: store, isCompact: true)
            }

            settingsCard("Media Management", icon: "film.stack") {
                Toggle("Manage Media Automatically (copy imported files into Prezent workspace)", isOn: $store.manageMediaAutomatically)
                    .toggleStyle(.switch)
                    .font(.system(size: 12))

                Text("Prevents missing media warnings if original files are moved or external drives are ejected.")
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
            }

            settingsCard("Media Search Paths (Auto-Relink)", icon: "folder.badge.questionmark") {
                HStack {
                    Text("Folders scanned automatically when relinking moved assets")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    Spacer()
                    BoothIconButton(systemImage: "plus.circle.fill", label: "Add Path", tooltip: "Add Media Search Folder", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                        let panel = NSOpenPanel()
                        panel.canChooseDirectories = true
                        panel.canChooseFiles = false
                        if panel.runModal() == .OK, let url = panel.url {
                            if !store.mediaSearchPaths.contains(url.path) {
                                store.mediaSearchPaths.append(url.path)
                            }
                        }
                    }
                }

                if store.mediaSearchPaths.isEmpty {
                    Text("No custom search paths configured.")
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                } else {
                    ForEach(store.mediaSearchPaths, id: \.self) { path in
                        HStack {
                            Image(systemName: "folder.fill")
                                .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            Text(path)
                                .font(.system(size: 11, design: .monospaced))
                                .lineLimit(1)
                            Spacer()
                            BoothIconButton(systemImage: "trash", tooltip: "Remove Search Path") {
                                store.mediaSearchPaths.removeAll { $0 == path }
                            }
                        }
                    }
                }
            }
        }
    }

    // MARK: - 7. Labels
    private var labelsTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("Group Labels & Arrangement Colors", icon: "tag.fill") {
                HStack(spacing: 8) {
                    TextField("New Group Label (e.g. Instrumental)", text: $newGroupName)
                        .textFieldStyle(.roundedBorder)
                    TextField("#HEX", text: $newGroupColor)
                        .textFieldStyle(.roundedBorder)
                        .font(.system(size: 11, design: .monospaced))
                        .frame(width: 82)
                    BoothIconButton(
                        systemImage: "plus.circle.fill",
                        label: "Add",
                        tooltip: "Add Group Label",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true,
                        disabled: newGroupName.trimmingCharacters(in: .whitespaces).isEmpty
                    ) {
                        store.groupLabels.append(GroupLabelModel(name: newGroupName, colorHex: newGroupColor))
                        newGroupName = ""
                    }
                }

                LazyVGrid(columns: [GridItem(.flexible()), GridItem(.flexible())], spacing: 6) {
                    ForEach(store.groupLabels) { label in
                        HStack(spacing: 8) {
                            RoundedRectangle(cornerRadius: 4)
                                .fill(colorFromHex(label.colorHex))
                                .frame(width: 14, height: 14)
                            Text(label.name)
                                .font(.system(size: 12, weight: .semibold))
                            Spacer()
                            Text(label.colorHex)
                                .font(.system(size: 10, design: .monospaced))
                                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        }
                        .padding(.horizontal, 10)
                        .padding(.vertical, 6)
                        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                        .cornerRadius(6)
                    }
                }
            }
        }
    }

    // MARK: - 8. Network
    private var networkTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("Phone Remote, Stage Display & OpenAPI (Wi-Fi QR)", icon: "qrcode") {
                PhoneRemoteQRPanelView(store: store, isPopover: false)

                if store.stageServerRunning {
                    Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)
                    RemoteAccessLinksView(store: store, compact: true)
                }
            }

            settingsCard("Network Link (Zero-Config LAN Multi-Machine Sync)", icon: "point.3.connected.trianglepath.dotted") {
                Text("Mirror live slides, blackout, timers, and SQLite song library/schedule changes across booth computers over LAN with the 128-bit access token.")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)

                HStack {
                    Text("Machine Role")
                        .font(.system(size: 12))
                        .frame(width: 110, alignment: .leading)
                    Picker("", selection: Binding(
                        get: { store.syncConfig.role },
                        set: { val in
                            var c = store.syncConfig
                            c.role = val
                            store.saveSyncConfig(c)
                        }
                    )) {
                        ForEach(SyncRoleOption.allCases) { r in
                            Text(r.title).tag(r)
                        }
                    }
                    .labelsHidden()
                }

                if store.syncConfig.role == .leader {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("Leader Endpoint (give this URL & token to Follower Macs/PCs):")
                            .font(.system(size: 10.5, weight: .semibold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        Text("http://\(store.stageServerHost.isEmpty ? "localhost" : store.stageServerHost):\(store.stageServerPort)")
                            .font(.system(size: 11, design: .monospaced))
                            .textSelection(.enabled)
                    }
                    .padding(8)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(6)
                }

                if store.syncConfig.role == .follower {
                    HStack {
                        Text("Leader URL")
                            .font(.system(size: 12))
                            .frame(width: 110, alignment: .leading)
                        TextField("http://192.168.1.25:48720", text: $store.syncConfig.leaderUrl)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(size: 11.5, design: .monospaced))
                    }
                    HStack {
                        Text("Access Token")
                            .font(.system(size: 12))
                            .frame(width: 110, alignment: .leading)
                        SecureField("Leader 128-bit Bearer Token", text: $store.syncConfig.accessToken)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(size: 11.5, design: .monospaced))
                    }
                    Toggle("Follow Leader Live Cues (auto-mirror slide, blackout, timers)", isOn: $store.syncConfig.mirrorLiveCues)
                        .toggleStyle(.switch)
                        .font(.system(size: 12))
                    Toggle("Sync Library & Schedule Deltas", isOn: $store.syncConfig.syncLibraryDeltas)
                        .toggleStyle(.switch)
                        .font(.system(size: 12))
                    HStack(spacing: 8) {
                        Button("Save Network Link") {
                            store.saveSyncConfig(store.syncConfig)
                        }
                        .buttonStyle(.borderedProminent)
                        .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        .controlSize(.small)

                        Button(store.isSyncingNow ? "Syncing…" : "Sync Library & Schedule Now") {
                            Task { await store.syncLibraryDeltaFromLeaderNow() }
                        }
                        .controlSize(.small)
                        .disabled(store.isSyncingNow || store.syncConfig.leaderUrl.isEmpty)

                        Spacer()
                        Text(store.syncConfig.lastStatus)
                            .font(.system(size: 10.5, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .lineLimit(1)
                    }
                }
            }
        }
    }

    // MARK: - 9. Devices (ProPresenter MIDI, Blackmagic DeckLink Key+Fill & ATEM, OSC, Art-Net DMX)
    private var devicesTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            // 1. ProPresenter-Exact MIDI Engine (CoreMIDI Virtual + Hardware + Network RTP-MIDI)
            settingsCard("MIDI — Ableton Live / MultiTracks / Lighting Control", icon: "pianokeys.inverse") {
                HStack(spacing: 10) {
                    Toggle("Enable MIDI Engine (CoreMIDI)", isOn: Binding(
                        get: { store.midiConfig.enabled },
                        set: { val in var c = store.midiConfig; c.enabled = val; store.updateMidiConfig(c) }
                    ))
                    .toggleStyle(.switch)
                    .font(.system(size: 12, weight: .semibold))

                    Spacer()

                    protocolBadge(
                        "Virtual Ports",
                        status: store.midiConfig.osBackendActive ? "Prezent MIDI In / Out" : "Offline",
                        ready: store.midiConfig.osBackendActive
                    )
                    BoothIconButton(systemImage: "arrow.clockwise", tooltip: "Refresh MIDI Ports") {
                        store.refreshMidi()
                    }
                }

                HStack(spacing: 12) {
                    HStack(spacing: 6) {
                        Text("Channel").font(.system(size: 11.5)).foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Picker("", selection: Binding(
                            get: { store.midiConfig.inputChannel },
                            set: { val in var c = store.midiConfig; c.inputChannel = val; store.updateMidiConfig(c) }
                        )) {
                            Text("Omni (All)").tag(0)
                            ForEach(1...16, id: \.self) { ch in
                                Text("Ch \(ch)").tag(ch)
                            }
                        }
                        .labelsHidden()
                        .frame(width: 96)
                    }

                    HStack(spacing: 6) {
                        Text("Note Offset").font(.system(size: 11.5)).foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Picker("", selection: Binding(
                            get: { store.midiConfig.noteOffset },
                            set: { val in var c = store.midiConfig; c.noteOffset = val; store.updateMidiConfig(c) }
                        )) {
                            Text("0 (ProPresenter C-2)").tag(0)
                            Text("+12 (Ableton C-1)").tag(12)
                            Text("-12 (Octave Down)").tag(-12)
                        }
                        .labelsHidden()
                        .frame(width: 165)
                    }

                    Spacer()

                    BoothIconButton(systemImage: "paperplane.fill", label: "Send Cue", tooltip: "Send Outbound MIDI Note On (Ch 1 · Note 60 · Vel 127)", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                        store.sendMidiTestCue(kind: 0, channel: 1, data1: 60, data2: 127)
                    }
                    BoothIconButton(systemImage: "arrow.counterclockwise", tooltip: "Reset ProPresenter Standard MIDI Map") {
                        store.resetMidiDefaults()
                    }
                }

                if !store.midiDevices.isEmpty {
                    VStack(alignment: .leading, spacing: 3) {
                        Text("Active MIDI Ports (\(store.midiDevices.count))")
                            .font(.system(size: 10.5, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        ForEach(store.midiDevices.prefix(6)) { dev in
                            HStack(spacing: 6) {
                                Image(systemName: dev.isInput ? "arrow.down.circle.fill" : "arrow.up.circle.fill")
                                    .font(.system(size: 10))
                                    .foregroundColor(dev.isInput ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                Text(dev.name)
                                    .font(.system(size: 11, design: .monospaced))
                                    .lineLimit(1)
                                Spacer()
                                Text(dev.isVirtual ? "Virtual" : (dev.isConnected ? "Connected" : "Available"))
                                    .font(.system(size: 9.5, weight: .semibold))
                                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                            }
                        }
                    }
                    .padding(8)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(6)
                }

                // ProPresenter Standard MIDI Map + 1-Click MIDI Learn
                VStack(alignment: .leading, spacing: 4) {
                    HStack {
                        Text("ProPresenter Standard MIDI Map (Velocity = Slide / Macro / Look #)")
                            .font(.system(size: 10.5, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Spacer()
                        if !store.armedMidiLearnAction.isEmpty {
                            Text("Listening for MIDI note -> \(store.armedMidiLearnAction)…")
                                .font(.system(size: 10, weight: .bold))
                                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        }
                    }
                    ScrollView {
                        VStack(spacing: 3) {
                            ForEach(store.midiMappings) { m in
                                let learning = store.armedMidiLearnAction == m.actionId
                                HStack(spacing: 8) {
                                    Text("Note \(m.noteOrCC)")
                                        .font(.system(size: 10.5, weight: .bold, design: .monospaced))
                                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                        .frame(width: 62, alignment: .leading)
                                    Text(m.label)
                                        .font(.system(size: 11))
                                        .lineLimit(1)
                                    Spacer()
                                    Button(learning ? "Listening…" : "Learn") {
                                        store.armMidiLearn(actionId: learning ? "" : m.actionId)
                                    }
                                    .buttonStyle(.bordered)
                                    .controlSize(.mini)
                                }
                                .padding(.horizontal, 8)
                                .padding(.vertical, 3)
                                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                                .cornerRadius(4)
                            }
                        }
                    }
                    .frame(height: 120)
                }
                .padding(8)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(6)

                // Real-Time MIDI Monitor
                if !store.midiLog.isEmpty {
                    VStack(alignment: .leading, spacing: 3) {
                        Text("Live MIDI Monitor")
                            .font(.system(size: 10.5, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        ForEach(store.midiLog.prefix(5)) { ev in
                            HStack(spacing: 8) {
                                Text(ev.isOutbound ? "OUT" : "IN")
                                    .font(.system(size: 9.5, weight: .bold, design: .monospaced))
                                    .foregroundColor(ev.isOutbound ? BrandTokens.BrandAccents.prismCoral.swiftUIColor : BrandTokens.Semantic.tallyPreview.swiftUIColor)
                                    .frame(width: 28, alignment: .leading)
                                Text("Ch \(ev.channel) · D1:\(ev.data1) · D2:\(ev.data2)")
                                    .font(.system(size: 10.5, design: .monospaced))
                                Spacer()
                                Text(ev.resolvedAction)
                                    .font(.system(size: 10.5, weight: .medium))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            }
                        }
                    }
                    .padding(8)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(6)
                }
            }

            // 2. Blackmagic Design DeckLink / UltraStudio SDI (Key & Fill / Internal Keyer) & ATEM Switcher
            settingsCard("Blackmagic Design — DeckLink / UltraStudio SDI & ATEM", icon: "tv.and.mediabox") {
                HStack(spacing: 10) {
                    Toggle("Enable Blackmagic SDI Output", isOn: Binding(
                        get: { store.deckLinkConfig.enabled },
                        set: { val in var c = store.deckLinkConfig; c.enabled = val; store.updateDeckLinkConfig(c) }
                    ))
                    .toggleStyle(.switch)
                    .font(.system(size: 12, weight: .semibold))

                    Spacer()

                    protocolBadge(
                        "Desktop Video",
                        status: store.deckLinkConfig.runtimeAvailable
                            ? (store.deckLinkDevices.isEmpty ? "Runtime Ready (0 Cards)" : "\(store.deckLinkDevices.count) Card(s) Ready")
                            : "Install Desktop Video",
                        ready: store.deckLinkConfig.runtimeAvailable && !store.deckLinkDevices.isEmpty
                    )
                }

                HStack(spacing: 10) {
                    Text("SDI Video Mode").font(.system(size: 11.5)).frame(width: 110, alignment: .leading)
                    Picker("", selection: Binding(
                        get: { store.deckLinkConfig.videoMode },
                        set: { val in var c = store.deckLinkConfig; c.videoMode = val; store.updateDeckLinkConfig(c) }
                    )) {
                        ForEach(["1080p23.98", "1080p29.97", "1080p30", "1080p59.94", "1080p60", "1080i59.94", "2160p29.97", "2160p30", "2160p59.94", "2160p60"], id: \.self) { m in
                            Text(m).tag(m)
                        }
                    }
                    .labelsHidden()
                    .frame(width: 130)

                    Spacer()

                    Text("Color").font(.system(size: 11.5))
                    Picker("", selection: Binding(
                        get: { store.deckLinkConfig.pixelFormat },
                        set: { val in var c = store.deckLinkConfig; c.pixelFormat = val; store.updateDeckLinkConfig(c) }
                    )) {
                        Text("8-bit BGRA (Alpha)").tag(0)
                        Text("10-bit YUV (v210)").tag(1)
                        Text("10-bit RGB (r210)").tag(2)
                    }
                    .labelsHidden()
                    .frame(width: 155)
                }

                HStack(spacing: 10) {
                    Text("Alpha Keying").font(.system(size: 11.5)).frame(width: 110, alignment: .leading)
                    Picker("", selection: Binding(
                        get: { store.deckLinkConfig.keyingMode },
                        set: { val in var c = store.deckLinkConfig; c.keyingMode = val; store.updateDeckLinkConfig(c) }
                    )) {
                        Text("Standard Single-Link SDI Program").tag(0)
                        Text("External Key + Fill (Dual-Link SDI for ATEM)").tag(1)
                        Text("Internal Hardware Keyer (DSK over SDI In)").tag(2)
                    }
                    .labelsHidden()
                }

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                HStack(spacing: 8) {
                    Text("ATEM Switcher IP")
                        .font(.system(size: 11.5, weight: .semibold))
                    TextField("192.168.10.240", text: Binding(
                        get: { store.atemConfig.ipAddress },
                        set: { val in var c = store.atemConfig; c.ipAddress = val; c.enabled = true; store.updateAtemConfig(c) }
                    ))
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 11.5, design: .monospaced))
                    .frame(width: 145)

                    BoothIconButton(
                        systemImage: store.atemConfig.connected ? "bolt.slash.fill" : "bolt.fill",
                        label: store.atemConfig.connected ? "Disconnect" : "Connect",
                        tooltip: "Open 3-way UDP session handshake with Blackmagic ATEM switcher on port 9910",
                        tint: store.atemConfig.connected ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true
                    ) {
                        if store.atemConfig.connected { store.disconnectAtem() } else { store.connectAtem() }
                    }

                    Spacer()
                    BoothIconButton(systemImage: "scissors", label: "Cut", tooltip: "Send ATEM M/E 1 Cut (DCut)") {
                        store.sendAtemCommand("cut")
                    }
                    BoothIconButton(systemImage: "arrow.left.arrow.right", label: "Auto", tooltip: "Send ATEM M/E 1 Auto Transition (DAut)") {
                        store.sendAtemCommand("auto")
                    }
                    BoothIconButton(
                        systemImage: "rectangle.stack.fill",
                        label: "DSK 1",
                        tooltip: "Toggle ATEM Downstream Key 1 On-Air (CDsL)",
                        tint: BrandTokens.Semantic.tallyLive.swiftUIColor,
                        isActive: store.atemConfig.dsk1OnAir
                    ) {
                        store.sendAtemCommand("dsk1", param: store.atemConfig.dsk1OnAir ? 0 : 1)
                    }
                }

                HStack(spacing: 6) {
                    Text("Quick Program Input:")
                        .font(.system(size: 10.5))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    ForEach(1...4, id: \.self) { cam in
                        BoothIconButton(
                            systemImage: "video.fill",
                            label: "Cam \(cam)",
                            tooltip: "Switch ATEM Program to Input \(cam)",
                            isActive: store.atemConfig.lastProgramInput == cam
                        ) {
                            store.sendAtemCommand("program", param: cam)
                        }
                    }
                    Spacer()
                    Text(store.atemConfig.lastStatus)
                        .font(.system(size: 10, design: .monospaced))
                        .foregroundColor(store.atemConfig.connected ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                        .lineLimit(1)
                }
            }

            settingsCard("OSC (Open Sound Control)", icon: "waveform.path.ecg") {
                HStack(spacing: 8) {
                    TextField("IPv4 Host", text: $store.oscTargetHost)
                        .textFieldStyle(.roundedBorder)
                        .frame(width: 150)
                    TextField("Port", value: $store.oscTargetPort, format: .number)
                        .textFieldStyle(.roundedBorder)
                        .frame(width: 80)
                    Spacer()
                    BoothIconButton(systemImage: "paperplane.fill", label: "Test OSC", tooltip: "Send /prezent/cue=1 via core OSC engine", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                        store.sendTestOsc()
                    }
                }
            }

            settingsCard("Art-Net DMX Lighting", icon: "lightbulb.max.fill") {
                HStack(spacing: 8) {
                    TextField("Art-Net Node IP", text: $store.dmxTargetHost)
                        .textFieldStyle(.roundedBorder)
                        .frame(width: 150)
                    Stepper("Universe \(store.dmxUniverse)", value: $store.dmxUniverse, in: 0...15)
                        .font(.system(size: 11.5, design: .monospaced))
                    Spacer()
                    BoothIconButton(systemImage: "bolt.fill", label: "Test DMX", tooltip: "Send Art-Net Ch 1 = 255", tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor, isProminent: true) {
                        store.sendTestDmx()
                    }
                }
            }

            settingsCard("External Protocol Bridges", icon: "cable.connector") {
                HStack(spacing: 12) {
                    protocolBadge("Stream Deck / Companion", status: store.stageServerRunning ? "Active /v1/*" : "Enable LAN", ready: store.stageServerRunning)
                    protocolBadge("CoreMIDI / RTP-MIDI", status: store.midiConfig.osBackendActive ? "Active" : "Standby", ready: store.midiConfig.osBackendActive)
                    protocolBadge(
                        "Blackmagic SDI / ATEM",
                        status: store.atemConfig.connected
                            ? "ATEM Live"
                            : (store.deckLinkConfig.runtimeAvailable ? "DeckLink Ready" : "Standby"),
                        ready: store.atemConfig.connected || (store.deckLinkConfig.runtimeAvailable && !store.deckLinkDevices.isEmpty)
                    )
                }
            }
        }
    }

    // MARK: - 10. Integrations (CCLI, PCO, Bible APIs, Plugins)
    private var integrationsTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("SongSelect & CCLI Usage Reporting", icon: "music.note.list") {
                HStack {
                    Text("Logged Songs: \(store.ccliEntries.count)")
                        .font(.system(size: 12, design: .monospaced))
                    Spacer()
                    BoothIconButton(systemImage: "globe", label: "SongSelect", tooltip: "Open SongSelect Drop-In") {
                        closeSettingsWindow()
                        store.showSongSelect = true
                    }
                    BoothIconButton(systemImage: "tablecells", label: "CSV", tooltip: "Export CCLI Usage CSV") {
                        saveCcliReport(format: "csv")
                    }
                    BoothIconButton(systemImage: "curlybraces", label: "JSON", tooltip: "Export CCLI Usage JSON") {
                        saveCcliReport(format: "json")
                    }
                }
            }

            settingsCard("Planning Center Online (PCO) — Live OAuth2 Sync", icon: "calendar.badge.checkmark") {
                HStack(spacing: 8) {
                    TextField("PCO OAuth Client ID", text: $store.pcoClientId)
                        .textFieldStyle(.roundedBorder)
                    if store.pcoConnected {
                        BoothIconButton(systemImage: "arrow.clockwise", label: "Load Plans", tooltip: "Fetch Service Types & Upcoming Plans", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                            Task { await store.fetchPcoServiceTypes() }
                        }
                        BoothIconButton(systemImage: "link.badge.minus", label: "Disconnect", tooltip: "Clear Keychain Token & Disconnect") {
                            store.disconnectPco()
                        }
                    } else {
                        BoothIconButton(
                            systemImage: "link",
                            label: store.pcoConnecting ? "Signing In…" : "Connect PCO",
                            tooltip: "Launch Planning Center OAuth 2.0 PKCE Login with Local Callback & macOS Keychain Storage",
                            tint: BrandTokens.Semantic.tallyPreview.swiftUIColor,
                            isProminent: true,
                            disabled: store.pcoConnecting
                        ) {
                            store.startPcoOAuthFlow()
                        }
                    }
                }

                if !store.pcoServiceTypes.isEmpty {
                    HStack(spacing: 8) {
                        Text("Service Type")
                            .font(.system(size: 11.5))
                        Picker("", selection: Binding(
                            get: { store.pcoSelectedServiceTypeId },
                            set: { newId in
                                Task { await store.fetchPcoPlans(serviceTypeId: newId) }
                            }
                        )) {
                            ForEach(store.pcoServiceTypes) { st in
                                Text(st.name).tag(st.id)
                            }
                        }
                        .labelsHidden()
                    }
                }

                if !store.pcoUpcomingPlans.isEmpty {
                    VStack(spacing: 4) {
                        ForEach(store.pcoUpcomingPlans) { plan in
                            HStack(spacing: 8) {
                                VStack(alignment: .leading, spacing: 1) {
                                    Text(plan.title)
                                        .font(.system(size: 11.5, weight: .semibold))
                                    if !plan.dates.isEmpty {
                                        Text(plan.dates)
                                            .font(.system(size: 10, design: .monospaced))
                                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                    }
                                }
                                Spacer()
                                BoothIconButton(systemImage: "square.and.arrow.down", label: "Import Plan", tooltip: "Import Plan into Active Schedule (auto-matches songs by CCLI #)", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                                    Task { await store.importPcoPlan(serviceTypeId: plan.serviceTypeId, planId: plan.id) }
                                }
                            }
                            .padding(.horizontal, 8)
                            .padding(.vertical, 5)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(6)
                        }
                    }
                }

                if !store.pcoStatusMessage.isEmpty {
                    Text(store.pcoStatusMessage)
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                }
            }

            settingsCard("BYOK Bible API Keys (ESV · NIV · NLT · NASB)", icon: "key.fill") {
                HStack {
                    Text("ESV (Crossway)").font(.system(size: 11.5)).frame(width: 135, alignment: .leading)
                    SecureField("api.esv.org token", text: $store.esvApiKey).textFieldStyle(.roundedBorder)
                }
                HStack {
                    Text("NIV / NASB (API.Bible)").font(.system(size: 11.5)).frame(width: 135, alignment: .leading)
                    SecureField("rest.api.bible api-key", text: $store.apiBibleKey).textFieldStyle(.roundedBorder)
                }
                HStack {
                    Text("NLT (Tyndale)").font(.system(size: 11.5)).frame(width: 135, alignment: .leading)
                    SecureField("Optional (defaults to TEST)", text: $store.nltApiKey).textFieldStyle(.roundedBorder)
                }
            }

            settingsCard("Native C ABI Plugins", icon: "puzzlepiece.extension.fill") {
                HStack {
                    Text("Loaded Plugins: \(store.productionStatus.loadedPluginsCount)")
                        .font(.system(size: 12, design: .monospaced))
                    Spacer()
                    BoothIconButton(systemImage: "plus.circle.fill", label: "Load Plugin…", tooltip: "Load Native .dylib / .so Extension") {
                        let panel = NSOpenPanel()
                        panel.canChooseFiles = true
                        if panel.runModal() == .OK, let url = panel.url {
                            store.loadPlugin(path: url.path)
                        }
                    }
                }
                ForEach(store.loadedPlugins) { plugin in
                    HStack(spacing: 8) {
                        Circle()
                            .fill(plugin.disabled ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.Semantic.tallyPreview.swiftUIColor)
                            .frame(width: 7, height: 7)
                        Text(plugin.name.isEmpty ? plugin.id : plugin.name)
                            .font(.system(size: 12, weight: .semibold))
                        if !plugin.version.isEmpty {
                            Text(plugin.version)
                                .font(.system(size: 11, design: .monospaced))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        }
                        Spacer()
                        // A plugin the core switched off stays listed; say so instead of showing it as healthy.
                        if plugin.disabled {
                            Text("Disabled after an error · \(plugin.failures) failure\(plugin.failures == 1 ? "" : "s")")
                                .font(.system(size: 11, weight: .bold))
                                .foregroundColor(BrandTokens.Semantic.tallyLive.swiftUIColor)
                        } else if plugin.failures > 0 {
                            Text("\(plugin.failures) failure\(plugin.failures == 1 ? "" : "s")")
                                .font(.system(size: 11, weight: .semibold))
                                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        }
                    }
                    .help(plugin.disabled
                          ? "This plugin raised an error and no longer receives events. Reload it (or restart Prezent) after fixing it."
                          : "\(plugin.eventsReceived) events received")
                }
            }
        }
    }

    // MARK: - 11. Backups & Schedules (.pztbackup, .pztsched, .pztpkg & Migrations)
    private var syncTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("Full Configuration Backup (.pztbackup)", icon: "externaldrive.badge.checkmark") {
                Text("Snapshot your entire Prezent configuration into a single portable archive — library songs, presentations, schedules, screens & warp geometry, looks, themes, macros, timers, props, stage layouts, CCLI history, and app preferences — in milliseconds, and restore live without restarting.")
                    .font(.system(size: 11.5))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)

                // Live configuration inventory strip
                HStack(spacing: 8) {
                    backupMetricPill(label: "Library", value: "\(store.libraryItems.count)")
                    backupMetricPill(label: "Schedule", value: "\(store.scheduleItems.count)")
                    backupMetricPill(label: "Screens", value: "\(store.screens.count)")
                    backupMetricPill(label: "Macros", value: "\(store.macros.count)")
                    backupMetricPill(label: "CCLI", value: "\(store.ccliEntries.count)")
                }

                Toggle(isOn: $store.backupIncludeMedia) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Include referenced slide media files")
                            .font(.system(size: 12, weight: .semibold))
                        Text("Leave off for instant configuration-only backups (typically under 1 MB). Turn on to embed background images and videos for moving to another machine.")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                    }
                }
                .toggleStyle(.switch)

                HStack(spacing: 10) {
                    BoothIconButton(
                        systemImage: "arrow.down.doc.fill",
                        label: store.isBackupInProgress ? "Working…" : "Back Up Full Configuration…",
                        tooltip: "Export full configuration snapshot as a single .pztbackup file",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true,
                        disabled: store.isBackupInProgress || !store.isLibraryOpen
                    ) {
                        store.promptCreateBackup()
                    }

                    BoothIconButton(
                        systemImage: "arrow.counterclockwise.circle.fill",
                        label: "Restore Backup…",
                        tooltip: "Inspect and atomically restore a .pztbackup archive live",
                        tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor,
                        disabled: store.isBackupInProgress || !store.isLibraryOpen
                    ) {
                        store.promptRestoreBackup()
                    }

                    Spacer()
                }

                if !store.lastBackupSummary.isEmpty {
                    HStack(spacing: 8) {
                        Image(systemName: "checkmark.circle.fill")
                            .font(.system(size: 12))
                            .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                        Text("Last backup: \(store.lastBackupSummary)")
                            .font(.system(size: 11, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .lineLimit(1)
                            .truncationMode(.middle)
                        Spacer()
                        if !store.lastBackupPath.isEmpty {
                            Button("Reveal") {
                                NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: store.lastBackupPath)])
                            }
                            .buttonStyle(.bordered)
                            .controlSize(.mini)
                        }
                    }
                    .padding(.horizontal, 10)
                    .padding(.vertical, 6)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(6)
                }
            }

            settingsCard("Schedules & Service Files (.pztsched · .pztpkg)", icon: "list.bullet.rectangle.portrait") {
                HStack(spacing: 8) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(store.currentScheduleDisplayName)
                            .font(.system(size: 12.5, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text(store.currentScheduleFilePath.isEmpty
                             ? "\(store.scheduleItems.count) item(s) in active schedule · unsaved"
                             : "\(store.scheduleItems.count) item(s) · \(URL(fileURLWithPath: store.currentScheduleFilePath).lastPathComponent)")
                            .font(.system(size: 10.5, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                            .lineLimit(1)
                            .truncationMode(.middle)
                    }
                    Spacer()
                    if !store.currentScheduleFilePath.isEmpty {
                        Button("Reveal") {
                            NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: store.currentScheduleFilePath)])
                        }
                        .buttonStyle(.bordered)
                        .controlSize(.mini)
                    }
                }
                .padding(.horizontal, 10)
                .padding(.vertical, 8)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(6)

                Text("Save lightweight .pztsched files for quick sharing, version control, and week-to-week reuse, or export a self-contained .pztpkg bundle with embedded media.")
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)

                HStack(spacing: 8) {
                    BoothIconButton(
                        systemImage: "square.and.arrow.down",
                        label: "Save Schedule",
                        tooltip: "Save current schedule to .pztsched (⌘S)",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true,
                        disabled: !store.isLibraryOpen
                    ) {
                        store.saveCurrentScheduleOrPrompt()
                    }
                    BoothIconButton(
                        systemImage: "doc.badge.arrow.up",
                        label: "Save As…",
                        tooltip: "Save a new .pztsched copy (⌥⌘S)",
                        disabled: !store.isLibraryOpen
                    ) {
                        store.promptSaveScheduleAs()
                    }
                    BoothIconButton(
                        systemImage: "shippingbox.fill",
                        label: "Export Bundle (.pztpkg)",
                        tooltip: "Export self-contained schedule bundle with embedded media",
                        disabled: !store.isLibraryOpen
                    ) {
                        store.promptExportScheduleBundle()
                    }
                }

                HStack(spacing: 8) {
                    BoothIconButton(
                        systemImage: "folder",
                        label: "Open Schedule…",
                        tooltip: "Open a .pztsched or .pztpkg file, replacing the active schedule (⌘O)",
                        disabled: !store.isLibraryOpen
                    ) {
                        store.promptOpenSchedule()
                    }
                    BoothIconButton(
                        systemImage: "text.badge.plus",
                        label: "Import (Append)…",
                        tooltip: "Append items from a .pztsched or .pztpkg file into the active schedule",
                        disabled: !store.isLibraryOpen
                    ) {
                        store.promptImportSchedule()
                    }
                    Spacer()
                    BoothIconButton(
                        systemImage: "trash",
                        label: "Clear Schedule",
                        tooltip: "Remove all items from the active schedule",
                        tint: BrandTokens.Semantic.tallyLive.swiftUIColor,
                        disabled: !store.isLibraryOpen || store.scheduleItems.isEmpty
                    ) {
                        store.clearSchedule()
                    }
                }
            }

            settingsCard("Ecosystem Migration & File Import", icon: "arrow.triangle.2.circlepath") {
                HStack(spacing: 8) {
                    BoothIconButton(systemImage: "doc.badge.plus", label: "Import File…", tooltip: "Import SongSelect, ChordPro, OpenLyrics, FreeShow, OpenLP, or PPTX") {
                        let panel = NSOpenPanel()
                        panel.canChooseFiles = true
                        if panel.runModal() == .OK, let url = panel.url {
                            store.importEcosystemFile(path: url.path)
                        }
                    }
                    BoothIconButton(systemImage: "wand.and.stars", label: "Migration Wizard…", tooltip: "Scan & Import ProPresenter / EasyWorship Libraries") {
                        closeSettingsWindow()
                        store.showOnboarding = true
                    }
                }
            }
        }
    }

    private func backupMetricPill(label: String, value: String) -> some View {
        VStack(alignment: .leading, spacing: 2) {
            Text(value)
                .font(.system(size: 13, weight: .bold, design: .monospaced))
                .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
            Text(label)
                .font(.system(size: 9.5, weight: .medium))
                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 6)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
        .cornerRadius(6)
    }

    // MARK: - 2b. Custom Stage Display Layout Editor (Tier 3.4)
    private var stageLayoutTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("Custom Stage Display Layout (HDMI + /stage Web Page)", icon: "rectangle.3.group.fill") {
                StageLayoutEditorView(store: store, isEmbeddedInSettings: true)
            }
        }
    }

    // MARK: - 12. Advanced (GPU, Live Captions, Key Mappings)
    private var advancedTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            settingsCard("GPU Hardware Acceleration", icon: "cpu") {
                if let gpu = store.activeGpu {
                    Text("\(gpu.name) • \(gpu.vendor) • \(gpu.backend)")
                        .font(.system(size: 12.5, weight: .semibold))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    Text("\(gpu.gpuFamily) • \(gpu.isUnifiedMemory ? "Unified \(gpu.sharedMemoryMb) MB" : "VRAM \(gpu.dedicatedVramMb) MB") • NV12 Zero-Copy: \(gpu.supportsNv12ZeroCopy ? "ON" : "OFF") • HAP BC1/BC3: \(gpu.supportsBcHapTextures ? "ON" : "OFF")")
                        .font(.system(size: 10.5, design: .monospaced))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    if store.gpuAdapters.count > 1 {
                        Picker("Graphics Module", selection: Binding(
                            get: { gpu.adapterIndex },
                            set: { store.selectGpuAdapter($0) }
                        )) {
                            ForEach(store.gpuAdapters) { adp in
                                Text("\(adp.name) (\(adp.vendor))").tag(adp.adapterIndex)
                            }
                        }
                    }
                }
            }

            settingsCard("Live Captions (Free Offline On-Device Speech + /captions Phone Reader)", icon: "captions.bubble.fill") {
                HStack {
                    Toggle("Enable Live Captions Overlay", isOn: Binding(
                        get: { store.productionStatus.liveCaptionsEnabled },
                        set: { store.setLiveCaptionsEnabled($0) }
                    ))
                    .toggleStyle(.switch)
                    .font(.system(size: 12))
                    Spacer()
                    Button("Open Live Captions & /captions QR…") {
                        closeSettingsWindow()
                        store.showLiveCaptionsSheet = true
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    .controlSize(.small)
                }

                HStack {
                    TextField("Test caption line…", text: $captionTestInput)
                        .textFieldStyle(.roundedBorder)
                    BoothIconButton(systemImage: "paperplane.fill", label: "Push", tooltip: "Push live caption text to output") {
                        store.pushLiveCaption(captionTestInput, isFinal: true)
                    }
                }
            }

            settingsCard("Keyboard Shortcuts & Build Info", icon: "keyboard") {
                HStack {
                    Text("Prezent v1.6 · Core ABI v16 · Zero Telemetry")
                        .font(.system(size: 11.5, design: .monospaced))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    Spacer()
                    BoothIconButton(systemImage: "keyboard", label: "Key Mappings…", tooltip: "View & Customize Keyboard Shortcuts", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor, isProminent: true) {
                        store.showKeyMappings = true
                    }
                }
            }
        }
    }

    // MARK: - Helpers
    private func settingsCard<Content: View>(_ title: String, icon: String, @ViewBuilder content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack(spacing: 6) {
                Image(systemName: icon)
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                Text(title.uppercased())
                    .font(.system(size: 10.5, weight: .bold))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
            }
            content()
        }
        .padding(12)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
        .cornerRadius(8)
        .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
    }

    private func protocolBadge(_ title: String, status: String, ready: Bool) -> some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack(spacing: 5) {
                Circle()
                    .fill(ready ? BrandTokens.Semantic.tallyPreview.swiftUIColor : .gray)
                    .frame(width: 6, height: 6)
                Text(title)
                    .font(.system(size: 11, weight: .semibold))
            }
            Text(status)
                .font(.system(size: 10, design: .monospaced))
                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
        }
        .padding(8)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
        .cornerRadius(6)
    }

    private func transitionRow(_ title: String, config: Binding<TransitionChannelConfig>) -> some View {
        HStack(spacing: 8) {
            Text(title)
                .font(.system(size: 11.5))
                .frame(width: 125, alignment: .leading)
            Picker("", selection: config.style) {
                Text("Cut").tag("Cut")
                Text("Dissolve").tag("Dissolve")
                Text("Fade").tag("Fade")
                Text("Slide Left").tag("Slide Left")
                Text("Push Up").tag("Push Up")
            }
            .labelsHidden()
            .frame(width: 120)
            Slider(value: config.durationSeconds, in: 0...2.0, step: 0.1)
            Text(String(format: "%.1fs", config.wrappedValue.durationSeconds))
                .font(.system(size: 11, design: .monospaced))
                .frame(width: 38, alignment: .trailing)
        }
    }

    private func saveCcliReport(format: String) {
        let panel = NSSavePanel()
        panel.nameFieldStringValue = "Prezent_CCLI_Report.\(format)"
        if panel.runModal() == .OK, let url = panel.url {
            store.exportCcliReport(to: url.path, format: format)
        }
    }
}

/// Settings > General > Software Updates. Observes the updater so the toggles and "available" note stay current.
private struct UpdatesSettingsContent: View {
    @ObservedObject var updater: AppUpdater

    var body: some View {
        Toggle("Check for updates automatically (once a day, never during a show)", isOn: $updater.automaticallyChecks)
            .toggleStyle(.switch)
            .font(.system(size: 12))
        Toggle("Download and install updates automatically when Prezent quits", isOn: $updater.automaticallyInstalls)
            .toggleStyle(.switch)
            .font(.system(size: 12))
            .disabled(!updater.automaticallyChecks)

        HStack(spacing: 8) {
            Image(systemName: updater.pendingUpdateVersion.isEmpty ? "checkmark.seal" : "arrow.down.circle.fill")
                .foregroundColor(
                    updater.pendingUpdateVersion.isEmpty
                        ? BrandTokens.Surface.textMuted.swiftUIColor
                        : BrandTokens.Semantic.tallyPreview.swiftUIColor
                )
            Text(
                updater.pendingUpdateVersion.isEmpty
                    ? "Prezent \(updater.currentVersion)"
                    : "Prezent \(updater.pendingUpdateVersion) is available (you have \(updater.currentVersion))."
            )
            .font(.system(size: 11))
            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
            Spacer()
            Button(updater.pendingUpdateVersion.isEmpty ? "Check Now" : "Install Update…") {
                updater.checkForUpdates()
            }
            .disabled(!updater.canCheckForUpdates)
        }
    }
}
