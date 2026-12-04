import AppKit
import CPrezentCore
import SwiftUI
import UniformTypeIdentifiers

@main
struct PrezentMacApp: App {
    @NSApplicationDelegateAdaptor(PrezentAppDelegate.self) private var appDelegate
    @StateObject private var store = EngineStore()
    @StateObject private var updater = AppUpdater()
    @StateObject private var telemetry = TelemetryReporter()

    var body: some Scene {
        WindowGroup("Prezent") {
            PrezentMainWindowContent(store: store)
                .onAppear {
                    appDelegate.store = store
                    updater.start { [weak store] in store?.isShowInProgress ?? false }
                    telemetry.start(store: store)
                }
        }
        .windowStyle(.titleBar)
        .commands {
            // App-menu items for the Settings window live here: that scene's own commands are removed.
            CommandGroup(replacing: .appSettings) {
                SettingsMenuItem(store: store)
            }
            CommandGroup(after: .appInfo) {
                CheckForUpdatesMenuItem(updater: updater)
            }
            CommandGroup(after: .appSettings) {
                Button("Key Mappings…") {
                    store.showKeyMappings = true
                }
            }

            CommandGroup(replacing: .newItem) {
                Button("New Song / Presentation…") {
                    store.openLyricEditor()
                }
                .keyboardShortcut("n", modifiers: .command)
                .disabled(!store.isLibraryOpen)

                Divider()

                Button("Import PowerPoint (.pptx)…") {
                    let panel = NSOpenPanel()
                    panel.canChooseFiles = true
                    if let pptxType = UTType(filenameExtension: "pptx") {
                        panel.allowedContentTypes = [pptxType]
                    }
                    if panel.runModal() == .OK, let url = panel.url {
                        store.importPowerPoint(path: url.path, addToSchedule: true)
                    }
                }
                .keyboardShortcut("p", modifiers: [.command, .shift])
                .disabled(!store.isLibraryOpen)

                Button("Import File (SongSelect, ChordPro, OpenLyrics, PPTX)…") {
                    let panel = NSOpenPanel()
                    panel.canChooseFiles = true
                    if panel.runModal() == .OK, let url = panel.url {
                        store.importEcosystemFile(path: url.path)
                    }
                }
                .keyboardShortcut("i", modifiers: [.command, .shift])
                .disabled(!store.isLibraryOpen)

                Button("Setup & Migration Wizard…") {
                    store.showOnboarding = true
                }
                .disabled(!store.isLibraryOpen)

                Divider()

                Button("Open Schedule…") {
                    store.promptOpenSchedule()
                }
                .keyboardShortcut("o", modifiers: .command)
                .disabled(!store.isLibraryOpen)

                Button("Save Schedule") {
                    store.saveCurrentScheduleOrPrompt()
                }
                .keyboardShortcut("s", modifiers: .command)
                .disabled(!store.isLibraryOpen)

                Button("Save Schedule As…") {
                    store.promptSaveScheduleAs()
                }
                .keyboardShortcut("s", modifiers: [.command, .option])
                .disabled(!store.isLibraryOpen)

                Button("Import Schedule (Append)…") {
                    store.promptImportSchedule()
                }
                .disabled(!store.isLibraryOpen)

                Button("Export Schedule Bundle (.pztpkg)…") {
                    store.promptExportScheduleBundle()
                }
                .disabled(!store.isLibraryOpen)

                Button("Clear Active Schedule") {
                    store.clearSchedule()
                }
                .disabled(!store.isLibraryOpen || store.scheduleItems.isEmpty || store.isBoothLocked)

                Divider()

                Button("Sunday Pre-Flight Check…") {
                    store.showPreflightCheck = true
                }
                .keyboardShortcut("k", modifiers: [.command, .shift])
                .disabled(!store.isLibraryOpen)

                Button("Watch Folders & Smart Media Library…") {
                    store.showWatchFoldersSheet = true
                }
                .disabled(!store.isLibraryOpen)

                Divider()

                Button("Back Up Full Configuration…") {
                    store.promptCreateBackup()
                }
                .disabled(!store.isLibraryOpen || store.isBackupInProgress || store.isBoothLocked)

                Button("Restore Configuration Backup…") {
                    store.promptRestoreBackup()
                }
                .disabled(!store.isLibraryOpen || store.isBackupInProgress || store.isBoothLocked)

                if store.showHouseOfWorshipIntegrations {
                    Divider()
                    Button("Export CCLI Usage Report (CSV)…") {
                        let panel = NSSavePanel()
                        panel.nameFieldStringValue = "Prezent_CCLI_Report.csv"
                        if panel.runModal() == .OK, let url = panel.url {
                            store.exportCcliReport(to: url.path, format: "csv")
                        }
                    }
                    .disabled(!store.isLibraryOpen)
                }
            }

            CommandGroup(replacing: .undoRedo) {
                Button(store.undoLabel.isEmpty ? "Undo" : "Undo \(store.undoLabel)") {
                    store.performUndo()
                }
                .keyboardShortcut("z", modifiers: .command)
                .disabled(!store.isLibraryOpen || !store.canUndo || store.isBoothLocked)

                Button(store.redoLabel.isEmpty ? "Redo" : "Redo \(store.redoLabel)") {
                    store.performRedo()
                }
                .keyboardShortcut("z", modifiers: [.command, .shift])
                .disabled(!store.isLibraryOpen || !store.canRedo || store.isBoothLocked)
            }

            CommandGroup(after: .textEditing) {
                Divider()
                Button("Quick Search / Find…") {
                    store.showQuickSearch = true
                }
                .keyboardShortcut("f", modifiers: .command)
                .disabled(!store.isLibraryOpen)
            }

            CommandMenu("Presentation") {
                Group {
                    Button("Next Slide") { store.nextSlide() }
                        .keyboardShortcut(.rightArrow, modifiers: [])
                    Button("Previous Slide") { store.previousSlide() }
                        .keyboardShortcut(.leftArrow, modifiers: [])
                    Button("Go Live from Preview") { store.goLiveFromPreview() }
                        .keyboardShortcut(.pageDown, modifiers: [])
                    Button("Next Schedule Item") { store.selectNextScheduleItem() }
                    Button("Previous Schedule Item") { store.selectPreviousScheduleItem() }

                    Divider()

                    Button("Quick Edit Slide…") { store.openQuickEditForCurrentSlide() }
                        .keyboardShortcut("e", modifiers: .command)
                        .disabled(store.isBoothLocked)
                    Button("Visual Theme & Slide Designer…") { store.showThemeDesigner = true }
                        .keyboardShortcut("t", modifiers: [.command, .shift])
                        .disabled(store.isBoothLocked)
                    Button("Stage Display Layout Editor…") { store.showStageLayoutEditor = true }
                        .disabled(store.isBoothLocked)
                    Button("Live Captions & /captions QR…") { store.showLiveCaptionsSheet = true }
                    Button(store.isBoothLocked ? "Unlock Volunteer Booth Mode…" : "Enable Volunteer Booth Lock…") {
                        store.showBoothLockSheet = true
                    }

                    Divider()

                    Button("Open Alerts (Nursery / Message / Foldback)…") { store.openAlerts(tab: .nursery) }
                        .keyboardShortcut("n", modifiers: .control)
                    Button("New Live Message Alert…") { store.openAlerts(tab: .message) }
                        .keyboardShortcut("m", modifiers: [.control, .shift])
                    Button("New Foldback Stage Alert…") { store.openAlerts(tab: .foldback) }
                        .keyboardShortcut("f", modifiers: .control)

                    Divider()

                    Button("Toggle Black Screen") { store.toggleBlackout() }
                        .keyboardShortcut("b", modifiers: [.command, .option])
                    Button("Toggle Logo") { store.toggleLogo() }
                        .keyboardShortcut("l", modifiers: [.command, .option])
                }
                .disabled(!store.isLibraryOpen)

                Divider()

                Group {
                    Button("Clear All Layers") { store.clearAllLayers() }
                        .keyboardShortcut(KeyEquivalent(Character(UnicodeScalar(NSF1FunctionKey)!)), modifiers: [])
                    Button("Clear Slide Layer") { store.clearSlideLayer() }
                        .keyboardShortcut(KeyEquivalent(Character(UnicodeScalar(NSF2FunctionKey)!)), modifiers: [])
                    Button("Clear Media Layer") { store.clearMediaLayer() }
                        .keyboardShortcut(KeyEquivalent(Character(UnicodeScalar(NSF3FunctionKey)!)), modifiers: [])
                    Button("Clear Props Layer") { store.clearPropsLayer() }
                        .keyboardShortcut(KeyEquivalent(Character(UnicodeScalar(NSF4FunctionKey)!)), modifiers: [])
                    Button("Clear Audio Layer") { store.clearAudioLayer() }
                        .keyboardShortcut(KeyEquivalent(Character(UnicodeScalar(NSF5FunctionKey)!)), modifiers: [])
                    Button("Clear Message Layer") { store.clearMessageLayer() }
                        .keyboardShortcut(KeyEquivalent(Character(UnicodeScalar(NSF6FunctionKey)!)), modifiers: [])
                    Button("Clear Announcements Layer") { store.clearAnnouncementsLayer() }
                        .keyboardShortcut(KeyEquivalent(Character(UnicodeScalar(NSF7FunctionKey)!)), modifiers: [])
                    Button("Clear to Logo") { store.clearToLogo() }

                    Divider()

                    Toggle("Show Slide on Stage Screens Only", isOn: $store.slideDestinationStageOnly)
                        .keyboardShortcut("0", modifiers: .command)
                }
                .disabled(!store.isLibraryOpen)
            }

            CommandMenu("Screens") {
                Button(store.isAudienceOutputOpen ? "Disable Audience Output Screens" : "Enable Audience Output Screens") {
                    store.toggleAudienceOutput()
                }
                .keyboardShortcut("1", modifiers: .command)
                .disabled(!store.isLibraryOpen)

                Button("Edit Looks…") {
                    store.showEditLooks = true
                }
                .keyboardShortcut("1", modifiers: [.command, .shift])
                .disabled(!store.isLibraryOpen)

                Button(store.isStageOutputEnabled ? "Disable Stage Display Screens" : "Enable Stage Display Screens") {
                    store.toggleStageOutput()
                }
                .keyboardShortcut("2", modifiers: .command)
                .disabled(!store.isLibraryOpen)

                Button("Phone Remote (Wi-Fi QR Code)…") {
                    store.showPhoneRemotePopover = true
                }
                .disabled(!store.isLibraryOpen)

                Divider()

                Button("Configure Screens…") {
                    store.showConfigureScreens = true
                }
                .keyboardShortcut("1", modifiers: [.command, .option])
                .disabled(!store.isLibraryOpen)

                Button("Capture Settings…") {
                    store.showCaptureSettings = true
                }
                .disabled(!store.isLibraryOpen)

                Button(store.productionStatus.isRecording || store.productionStatus.isStreamingRtmp ? "Stop Capture" : "Start Capture") {
                    store.toggleCaptureFromSettings()
                }
                // Starting needs a renderer that records; stopping must always stay possible.
                .disabled(!store.isLibraryOpen || (!store.canRecordProgram && !store.productionStatus.isRecording && !store.productionStatus.isStreamingRtmp))
            }

            CommandMenu("View") {
                Button("Show Mode") {
                    store.showLyricEditor = false
                    store.showSongSelect = false
                }
                .keyboardShortcut("s", modifiers: .control)

                Button("Reflow / URL Lyric Editor") {
                    store.openLyricEditor()
                }
                .keyboardShortcut("r", modifiers: .control)

                if store.showHouseOfWorshipIntegrations {
                    Button("SongSelect & Hymnal") {
                        store.showSongSelect = true
                    }
                    .keyboardShortcut("b", modifiers: .control)
                }

                Divider()

                Button("Macros") { store.activeShowControlTab = "Macros" }
                Button("Audio") { store.activeShowControlTab = "Audio" }
                Button("Timers") { store.activeShowControlTab = "Timers" }
                    .keyboardShortcut("c", modifiers: .control)
                Button("Messages") { store.activeShowControlTab = "Messages" }
                    .keyboardShortcut("m", modifiers: .control)
                Button("Props") { store.activeShowControlTab = "Props" }
                    .keyboardShortcut("p", modifiers: .control)
                Button("Stage Controls") { store.activeShowControlTab = "Stage" }
                    .keyboardShortcut("s", modifiers: [.command, .shift])

                Divider()

                Picker("Slide View", selection: $store.slideViewMode) {
                    ForEach(SlideViewMode.allCases) { mode in
                        Text("\(mode.rawValue) View").tag(mode)
                    }
                }
                Toggle("Slides by Group", isOn: $store.slidesByGroup)
                Toggle("Continuous Playlist", isOn: $store.continuousPlaylist)

                Divider()

                Button("Reset Panel Sizes") {
                    PrezentPanelLayoutPrefs.shared.resetAll()
                }
                .keyboardShortcut("0", modifiers: [.command, .option])

                Divider()

                Menu("Appearance") {
                    Button("Booth Dark") { store.setAppearanceMode(.dark) }
                    Button("Light Mode") { store.setAppearanceMode(.light) }
                    Button(store.appearanceMode == .lowLight ? "Exit Low Light Mode (Crowd)" : "Low Light Mode (Crowd)") {
                        store.toggleLowLightMode()
                    }
                    .keyboardShortcut("l", modifiers: [.command, .shift])

                    Divider()

                    Button("Crowd Dimmer: Darker") { store.adjustLowLightDim(delta: 0.10) }
                        .keyboardShortcut("-", modifiers: [.command, .option])
                    Button("Crowd Dimmer: Brighter") { store.adjustLowLightDim(delta: -0.10) }
                        .keyboardShortcut("=", modifiers: [.command, .option])
                    Toggle("Warm Sanctuary Filter", isOn: $store.lowLightWarmFilter)
                }

                Divider()

                Button("Test Patterns…") {
                    store.showTestPatterns = true
                }
            }
        }

        // Settings is a real window (standard close / minimize / zoom buttons), opened by ⌘, and by every
        // in-app Settings button (EngineStore.openSettings), never a sheet with a custom close button.
        Window("Settings", id: PrezentWindowID.settings) {
            ProPresenterSettingsView(store: store, updater: updater, telemetry: telemetry)
        }
        .defaultSize(width: 1100, height: 760)
        .commandsRemoved()   // not listed in the Window menu: Settings opens only through the lock-aware items
    }
}

enum PrezentWindowID {
    static let settings = "settings"
}

/// App menu "Settings…" (⌘,) for the Settings window scene. Unavailable while the volunteer booth is locked.
private struct SettingsMenuItem: View {
    @ObservedObject var store: EngineStore
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        Button("Settings…") { openWindow(id: PrezentWindowID.settings) }
            .keyboardShortcut(",", modifiers: .command)
            .disabled(store.isBoothLocked)
    }
}

/// App menu "Check for Updates…" (or "Update to <version>…" once one is waiting). Hidden in development builds.
private struct CheckForUpdatesMenuItem: View {
    @ObservedObject var updater: AppUpdater

    var body: some View {
        if updater.isAvailable {
            Button(updater.pendingUpdateVersion.isEmpty ? "Check for Updates…" : "Update to Prezent \(updater.pendingUpdateVersion)…") {
                updater.checkForUpdates()
            }
            .disabled(!updater.canCheckForUpdates)
        }
    }
}

struct PrezentMainWindowContent: View {
    @ObservedObject var store: EngineStore
    @Environment(\.openWindow) private var openWindow
    @Environment(\.dismissWindow) private var dismissWindow
    @State private var showGpuPopover = false
    @State private var showTelemetryNotice = false

    /// Installs that finished onboarding before usage statistics existed see the choice once, never mid-show.
    private func offerTelemetryNoticeIfNeeded() {
        guard store.hasCompletedOnboarding, !store.telemetryNoticeShown, !store.showOnboarding,
              !store.isShowInProgress, !showTelemetryNotice else { return }
        showTelemetryNotice = true
    }

    private var isCaptureActive: Bool {
        store.productionStatus.isRecording || store.productionStatus.isStreamingRtmp
    }

    private func shortGpuLabel(_ name: String) -> String {
        name.replacingOccurrences(of: "Apple ", with: "")
            .replacingOccurrences(of: "NVIDIA GeForce ", with: "")
            .replacingOccurrences(of: "AMD Radeon ", with: "")
    }

    var body: some View {
        VStack(spacing: 0) {
            // Top Brand Bar: Luminous Prism Lockup | Studio/Classic Pill | Calm Icon-First ProPresenter Toolbar
            HStack(spacing: 10) {
                HStack(spacing: 10) {
                    PrezentWordmarkLockup(iconSize: 30, fontSize: 16.5)

                    if let gpu = store.activeGpu {
                        Button(action: { showGpuPopover = true }) {
                            HStack(spacing: 5) {
                                Circle()
                                    .fill(gpu.isHardwareAccelerated
                                          ? BrandTokens.Semantic.tallyPreview.swiftUIColor
                                          : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                                    .frame(width: 6, height: 6)
                                Image(systemName: "cpu")
                                    .font(.system(size: 10, weight: .semibold))
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                Text(shortGpuLabel(gpu.name))
                                    .font(.system(size: 10.5, weight: .medium, design: .monospaced))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            }
                            .padding(.horizontal, 8)
                            .padding(.vertical, 4)
                            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                            .cornerRadius(6)
                            .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                        }
                        .buttonStyle(.plain)
                        .help("GPU Acceleration: \(gpu.name) (\(gpu.backend))")
                        .popover(isPresented: $showGpuPopover, arrowEdge: .bottom) {
                            VStack(alignment: .leading, spacing: 8) {
                                HStack(spacing: 8) {
                                    PrezentPrismMark(size: 20)
                                    Text("GPU Hardware Acceleration")
                                        .font(.system(size: 12.5, weight: .bold))
                                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                }
                                Text("\(gpu.name) (\(gpu.vendor) • \(gpu.backend))")
                                    .font(.system(size: 12, weight: .semibold))
                                Text(gpu.gpuFamily)
                                    .font(.system(size: 11))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                Divider()
                                HStack(spacing: 12) {
                                    Text(gpu.isUnifiedMemory ? "Unified: \(gpu.sharedMemoryMb) MB" : "VRAM: \(gpu.dedicatedVramMb) MB")
                                    Text("NV12 Zero-Copy: \(gpu.supportsNv12ZeroCopy ? "ON" : "OFF")")
                                }
                                .font(.system(size: 10.5, design: .monospaced))
                                HStack(spacing: 12) {
                                    Text("HW Decode/Encode: \(gpu.supportsHwVideoDecode ? "ON" : "OFF")")
                                    Text("HAP BC1/BC3: \(gpu.supportsBcHapTextures ? "ON" : "OFF")")
                                }
                                .font(.system(size: 10.5, design: .monospaced))
                                if store.gpuAdapters.count > 1 {
                                    Divider()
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
                            .padding(14)
                            .frame(width: 360)
                            .environment(\.prezentPalette, store.palette)
                            .preferredColorScheme(store.appearanceMode.preferredColorScheme)
                        }
                    }
                }

                Spacer()

                // Calm Icon-First Top Toolbar Actions (Workspace Mode lives cleanly in Onboarding & Settings > General)
                HStack(spacing: 6) {
                    if !store.noticeLog.isEmpty {
                        OperatorNoticeHistoryButton(store: store)
                    }

                    BoothIconButton(
                        systemImage: "magnifyingglass",
                        tooltip: "Quick Search Library & SongSelect (⌘F)",
                        disabled: !store.isLibraryOpen
                    ) {
                        store.showQuickSearch = true
                    }

                    BoothIconButton(
                        systemImage: "paintbrush.pointed.fill",
                        label: "Themes",
                        tooltip: "Visual Theme & Slide Designer (⇧⌘T)",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        disabled: !store.isLibraryOpen || store.isBoothLocked
                    ) {
                        store.showThemeDesigner = true
                    }

                    BoothIconButton(
                        systemImage: "globe",
                        label: "Reflow",
                        tooltip: "Reflow / Public URL Lyric Importer & Editor (⌃R)",
                        tint: BrandTokens.BrandAccents.prismCoral.swiftUIColor,
                        disabled: !store.isLibraryOpen || store.isBoothLocked
                    ) {
                        store.openLyricEditor()
                    }

                    if store.showHouseOfWorshipIntegrations {
                        BoothIconButton(
                            systemImage: "music.note.list",
                            label: "Songs",
                            tooltip: "SongSelect, Online Search & Offline Hymnal (⌃B)",
                            tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                            isProminent: true,
                            disabled: !store.isLibraryOpen
                        ) {
                            store.showSongSelect = true
                        }
                    }

                    BoothIconButton(
                        systemImage: "checkmark.shield.fill",
                        tooltip: "Sunday Pre-Flight Check (⇧⌘K)",
                        tint: BrandTokens.Semantic.tallyPreview.swiftUIColor,
                        disabled: !store.isLibraryOpen
                    ) {
                        store.showPreflightCheck = true
                    }

                    BoothIconButton(
                        systemImage: "captions.bubble.fill",
                        tooltip: "On-Device Live Captions & Congregational /captions Phone Reader",
                        tint: (store.productionStatus.liveCaptionsEnabled || store.liveCaptionsEngine.isListening)
                            ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                            : BrandTokens.Surface.textSecondary.swiftUIColor,
                        isActive: store.productionStatus.liveCaptionsEnabled || store.liveCaptionsEngine.isListening,
                        disabled: !store.isLibraryOpen
                    ) {
                        store.showLiveCaptionsSheet = true
                    }

                    BoothIconButton(
                        systemImage: store.isBoothLocked ? "lock.fill" : "lock.open",
                        label: store.isBoothLocked ? "Locked" : nil,
                        tooltip: store.isBoothLocked
                            ? "Volunteer Booth Lock ACTIVE — click to unlock destructive actions"
                            : "Enable Volunteer Booth Lock (Safe Operate Mode)",
                        tint: store.isBoothLocked
                            ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                            : BrandTokens.Surface.textSecondary.swiftUIColor,
                        isActive: store.isBoothLocked,
                        disabled: !store.isLibraryOpen
                    ) {
                        store.showBoothLockSheet = true
                    }

                    BoothIconButton(
                        systemImage: "bell.badge.fill",
                        tooltip: "Alerts (Nursery, Live Message & Foldback Alerts · ⌃N)",
                        tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor,
                        disabled: !store.isLibraryOpen
                    ) {
                        store.openAlerts(tab: .nursery)
                    }

                    BoothIconButton(
                        systemImage: "record.circle",
                        label: isCaptureActive ? "Live" : nil,
                        tooltip: "Capture Settings (Disk Recording & RTMP Streaming)",
                        tint: isCaptureActive ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.Surface.textSecondary.swiftUIColor,
                        isActive: isCaptureActive,
                        disabled: !store.isLibraryOpen
                    ) {
                        store.showCaptureSettings = true
                    }

                    PhoneRemoteToolbarButton(store: store)

                    Menu {
                        Button("Configure Screens… (⌥⌘1)") { store.showConfigureScreens = true }
                        Button("Stage Display Layout Editor…") { store.showStageLayoutEditor = true }
                            .disabled(store.isBoothLocked)
                        Button("Edit Looks… (⇧⌘1)") { store.showEditLooks = true }
                        Button("Test Patterns…") { store.showTestPatterns = true }
                        Divider()
                        Button(store.isAudienceOutputOpen ? "Disable Audience Output (⌘1)" : "Enable Audience Output (⌘1)") {
                            store.toggleAudienceOutput()
                        }
                        Button(store.isStageOutputEnabled ? "Disable Stage Output (⌘2)" : "Enable Stage Output (⌘2)") {
                            store.toggleStageOutput()
                        }
                    } label: {
                        Image(systemName: "display.2")
                            .font(.system(size: 11.5, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                            .frame(width: 28, height: 26)
                            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                            .cornerRadius(6)
                            .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                    }
                    .menuStyle(.borderlessButton)
                    .menuIndicator(.hidden)
                    .frame(width: 28, height: 26)
                    .disabled(!store.isLibraryOpen)
                    .opacity(store.isLibraryOpen ? 1.0 : 0.45)
                    .help("Screens, Looks & Test Patterns")

                    PrezentAppearanceControlButton(store: store)

                    BoothIconButton(
                        systemImage: "gearshape.fill",
                        tooltip: store.isBoothLocked ? "Settings locked in Volunteer Booth Mode" : "Prezent Settings (⌘,)",
                        disabled: store.isBoothLocked
                    ) {
                        store.openSettings(tab: .general)
                    }
                }
            }
            .padding(.horizontal, 14)
            .padding(.vertical, 8)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            // Signature Luminous Prism Cyan -> Coral Brand Hairline
            PrezentBrandAccentLine()

            // Not-saving / projector-lost / last-failure warnings: always in view, above the workspace.
            OperatorStatusBanners(store: store)

            // Hot-Swappable Workspace Shell (same EngineStore + Metal GPU outputs!)
            Group {
                if let failure = store.libraryOpenFailure {
                    // The library did not open: block the workspace until the operator decides.
                    LibraryOpenFailureView(store: store, failure: failure)
                } else {
                    switch store.workspaceMode {
                    case .studio:
                        ProStudioShell(store: store)
                    case .classic:
                        ClassicScheduleShell(store: store)
                    }
                }
            }
        }
        .prezentAppearance(store: store)
        // In-app Settings buttons request the Settings window through the store (EngineStore.openSettings).
        .onChange(of: store.showSettingsSheet) { _, requested in
            guard requested else { return }
            store.showSettingsSheet = false
            guard !store.isBoothLocked else { return }
            openWindow(id: PrezentWindowID.settings)
        }
        // Settings is its own window, so it can be open when the booth is locked: close it then.
        .onChange(of: store.isBoothLocked) { _, locked in
            if locked { dismissWindow(id: PrezentWindowID.settings) }
        }
        .onAppear {
            DispatchQueue.main.asyncAfter(deadline: .now() + 3) { offerTelemetryNoticeIfNeeded() }
        }
        .onChange(of: store.isAudienceOutputOpen) { _, open in
            if !open { offerTelemetryNoticeIfNeeded() }
        }
        .alert("Help Improve Prezent", isPresented: $showTelemetryNotice) {
            Button("OK") {
                store.telemetryNoticeShown = true
            }
            Button("Turn Off") {
                store.shareAnonymousUsage = false
                store.telemetryNoticeShown = true
            }
        } message: {
            Text("Prezent now shares anonymous usage statistics: your computer's hardware and macOS version, and once a day which features were used. Never your songs, slides, file names or anything that identifies you or your church.\n\nYou can see exactly what is sent, or turn it off, in Settings → General.")
        }
        .onAppear {
            NSApp?.appearance = NSAppearance(named: store.appearanceMode == .light ? .aqua : .darkAqua)
        }
        .frame(minWidth: 1120, minHeight: 700)
        .sheet(isPresented: $store.showOnboarding) {
            OnboardingView(store: store)
        }
        .sheet(isPresented: $store.showSongSelect) {
            SongSelectPanel(store: store)
                .prezentAppearance(store: store)
        }
        .sheet(isPresented: $store.showLyricEditor) {
            LyricEditorView(store: store)
                .prezentAppearance(store: store)
        }
        .sheet(isPresented: $store.showConfigureScreens) {
            ConfigureScreensView(store: store)
        }
        .sheet(isPresented: $store.showEditLooks) {
            EditLooksView(store: store)
        }
        .sheet(isPresented: $store.showCaptureSettings) {
            CaptureSettingsView(store: store)
        }
        .sheet(isPresented: $store.showTestPatterns) {
            TestPatternsView(store: store)
        }
        .sheet(isPresented: $store.showQuickSearch) {
            QuickSearchPaletteView(store: store)
        }
        .sheet(isPresented: $store.showKeyMappings) {
            KeyMappingsView(store: store)
        }
        .sheet(isPresented: $store.showClassicAlerts) {
            ClassicAlertsView(store: store)
        }
        .sheet(isPresented: $store.showThemeDesigner) {
            ThemeDesignerView(store: store)
        }
        .sheet(isPresented: $store.showPreflightCheck) {
            PreflightCheckView(store: store)
        }
        .sheet(isPresented: $store.showStageLayoutEditor) {
            StageLayoutEditorView(store: store)
                .prezentAppearance(store: store)
        }
        .sheet(isPresented: $store.showWatchFoldersSheet) {
            WatchFoldersMediaView(store: store)
                .prezentAppearance(store: store)
        }
        .sheet(isPresented: $store.showBoothLockSheet) {
            BoothLockSheetView(store: store)
        }
        .sheet(isPresented: $store.showLiveCaptionsSheet) {
            LiveCaptionsSheetView(store: store, captions: store.liveCaptionsEngine)
        }
        .sheet(item: $store.quickEditSlide) { slide in
            QuickSlideEditSheet(store: store, slide: slide)
        }
    }
}
