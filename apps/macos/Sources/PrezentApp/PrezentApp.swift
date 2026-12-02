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

    var body: some View {
        VStack(spacing: 0) {
                // Top Brand & Live Familiarity Switcher Bar
                HStack(spacing: 12) {
                    HStack(spacing: 8) {
                        RoundedRectangle(cornerRadius: 6)
                            .fill(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)
                            .frame(width: 24, height: 24)
                            .overlay(
                                Text("P")
                                    .font(.system(size: 14, weight: .black))
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            )
                        Text("Prezent")
                            .font(.system(size: 14, weight: .semibold))
                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)

                        if let gpu = store.activeGpu {
                            Button(action: { showGpuPopover = true }) {
                                HStack(spacing: 5) {
                                    Circle()
                                        .fill(gpu.isHardwareAccelerated
                                              ? BrandTokens.Semantic.tallyPreview.swiftUIColor
                                              : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                                        .frame(width: 6, height: 6)
                                    Text("\(gpu.name) • \(gpu.backend)")
                                        .font(.system(size: 10.5, weight: .medium, design: .monospaced))
                                        .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                                }
                                .padding(.horizontal, 8)
                                .padding(.vertical, 3)
                                .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)
                                .cornerRadius(5)
                            }
                            .buttonStyle(.plain)
                            .popover(isPresented: $showGpuPopover, arrowEdge: .bottom) {
                                VStack(alignment: .leading, spacing: 8) {
                                    Label("GPU Hardware Acceleration", systemImage: "cpu.fill")
                                        .font(.system(size: 12.5, weight: .bold))
                                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                    Text("\(gpu.name) (\(gpu.vendor))")
                                        .font(.system(size: 12, weight: .semibold))
                                    Text(gpu.gpuFamily)
                                        .font(.system(size: 11))
                                        .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                                    Divider()
                                    HStack(spacing: 12) {
                                        Text(gpu.isUnifiedMemory ? "Unified Mem: \(gpu.sharedMemoryMb) MB" : "VRAM: \(gpu.dedicatedVramMb) MB")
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

                    Picker("Layout", selection: Binding(
                        get: { store.workspaceMode },
                        set: { store.setWorkspaceMode($0) }
                    )) {
                        ForEach(WorkspaceMode.allCases) { mode in
                            Text(mode.title).tag(mode)
                        }
                    }
                    .labelsHidden()
                    .pickerStyle(.segmented)
                    .frame(width: 340)

                    Spacer()

                    Button("URL / Lyric Editor") {
                        store.openLyricEditor()
                    }
                    .buttonStyle(.bordered)

                    Button("SongSelect / Online Songs") {
                        store.showSongSelect = true
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)

                    Button("Import / Onboarding") {
                        store.showOnboarding = true
                    }
                    .buttonStyle(.bordered)
                }
                .padding(.horizontal, 14)
                .padding(.vertical, 8)
                .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

                Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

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
    }
