import SwiftUI

@main
struct PrezentMacApp: App {
    @StateObject private var store = EngineStore()

    var body: some Scene {
        WindowGroup("Prezent") {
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
