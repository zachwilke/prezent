import SwiftUI

@main
struct PrezentMacApp: App {
    @StateObject private var store = EngineStore()

    var body: some Scene {
        WindowGroup("Prezent") {
            PrezentMainWindowContent(store: store)
        }
        .windowStyle(.titleBar)

        Settings {
            Form {
                Section("Workspace Familiarity Layer") {
                    Picker("Operator Interface Mode", selection: Binding(
                        get: { store.workspaceMode },
                        set: { store.setWorkspaceMode($0) }
                    )) {
                        ForEach(WorkspaceMode.allCases) { mode in
                            Text(mode.title).tag(mode)
                        }
                    }
                    .pickerStyle(.radioGroup)
                    Text("Switches layouts, terminology, and click-to-live semantics instantaneously without interrupting live outputs.")
                        .font(.caption)
                        .foregroundColor(.secondary)
                }
            }
            .padding(20)
            .frame(width: 440)
        }
    }
}

struct PrezentMainWindowContent: View {
    @ObservedObject var store: EngineStore
    @State private var showGpuPopover = false

    private func shortGpuLabel(_ name: String) -> String {
        name.replacingOccurrences(of: "Apple ", with: "")
            .replacingOccurrences(of: "NVIDIA GeForce ", with: "")
            .replacingOccurrences(of: "AMD Radeon ", with: "")
    }

    var body: some View {
        VStack(spacing: 0) {
            // Top Brand Bar: Luminous Prism Lockup | Compact Studio/Classic Mode Pill | Icon-First Actions
            HStack(spacing: 12) {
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
                                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                            }
                            .padding(.horizontal, 8)
                            .padding(.vertical, 4)
                            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)
                            .cornerRadius(6)
                            .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))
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
                                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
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
                        }
                    }
                }

                Spacer()

                // Compact Icon + 1-Word Familiarity Switcher
                HStack(spacing: 2) {
                    modeSegmentButton(mode: .studio, title: "Studio", icon: "square.grid.2x2")
                    modeSegmentButton(mode: .classic, title: "Classic", icon: "rectangle.split.3x1")
                }
                .padding(3)
                .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
                .cornerRadius(8)
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))

                Spacer()

                // Icon-First Top-Bar Actions (zero word clutter!)
                HStack(spacing: 7) {
                    BoothIconButton(
                        systemImage: "globe",
                        label: "URL",
                        tooltip: "Import Lyrics from Public Website URL & Lyric Editor",
                        tint: BrandTokens.BrandAccents.prismCoral.swiftUIColor
                    ) {
                        store.openLyricEditor()
                    }

                    BoothIconButton(
                        systemImage: "music.note.list",
                        label: "Songs",
                        tooltip: "SongSelect, Online Search & Offline Public-Domain Hymnal",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true
                    ) {
                        store.showSongSelect = true
                    }

                    BoothIconButton(
                        systemImage: "square.and.arrow.down",
                        tooltip: "Import ProPresenter / EasyWorship Library"
                    ) {
                        store.showOnboarding = true
                    }
                }
            }
            .padding(.horizontal, 14)
            .padding(.vertical, 8)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

            // Signature Luminous Prism Cyan -> Coral Brand Hairline
            PrezentBrandAccentLine()

            // Hot-Swappable Workspace Shell (same EngineStore + Metal GPU outputs!)
            Group {
                switch store.workspaceMode {
                case .studio:
                    ProStudioShell(store: store)
                case .classic:
                    ClassicScheduleShell(store: store)
                }
            }
        }
        .preferredColorScheme(.dark)
        .frame(minWidth: 1120, minHeight: 700)
        .sheet(isPresented: $store.showOnboarding) {
            OnboardingView(store: store)
        }
        .sheet(isPresented: $store.showSongSelect) {
            SongSelectPanel(store: store)
        }
        .sheet(isPresented: $store.showLyricEditor) {
            LyricEditorView(store: store)
        }
    }

    private func modeSegmentButton(mode: WorkspaceMode, title: String, icon: String) -> some View {
        let active = store.workspaceMode == mode
        return Button(action: { store.setWorkspaceMode(mode) }) {
            HStack(spacing: 5) {
                Image(systemName: icon)
                    .font(.system(size: 11, weight: .semibold))
                Text(title)
                    .font(.system(size: 11.5, weight: active ? .bold : .medium))
            }
            .foregroundColor(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.BoothDark.textSecondary.swiftUIColor)
            .padding(.horizontal, 12)
            .padding(.vertical, 4)
            .background(active ? BrandTokens.BoothDark.surfaceElevated.swiftUIColor : Color.clear)
            .cornerRadius(6)
        }
        .buttonStyle(.plain)
        .help(mode.title)
    }
}
