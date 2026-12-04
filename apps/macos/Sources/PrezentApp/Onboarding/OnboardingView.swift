import AppKit
import SwiftUI

public struct OnboardingView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    @State private var chosenMode: WorkspaceMode = .studio
    @State private var showImportSection: Bool = false
    @State private var selectedSource: String = "propresenter"
    @State private var folderPath: String = FileManager.default.homeDirectoryForCurrentUser
        .appendingPathComponent("Documents/ProPresenter").path

    public var body: some View {
        VStack(spacing: 0) {
            // Luminous Prism Welcome Header
            HStack(spacing: 14) {
                PrezentPrismMark(size: 40)
                VStack(alignment: .leading, spacing: 2) {
                    Text("Welcome to Prezent")
                        .font(.system(size: 20, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    Text("Choose the booth layout your team already knows. You can switch anytime in Settings → General.")
                        .font(.system(size: 12))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }
                Spacer()
                if store.hasCompletedOnboarding {
                    BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
                }
            }
            .padding(18)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            VStack(alignment: .leading, spacing: 16) {
                // Visual Workspace Selector Cards (Studio vs Classic)
                HStack(spacing: 14) {
                    workspaceChoiceCard(
                        mode: .studio,
                        title: "Studio",
                        subtitle: "ProPresenter-Familiar",
                        accent: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        bullets: [
                            "Libraries, Playlists & 1-Click Live Slides",
                            "7-Tab Show Controls & F1–F7 Clear Groups",
                            "Configure Screens, 8-Layer Looks & Capture"
                        ]
                    )

                    workspaceChoiceCard(
                        mode: .classic,
                        title: "Classic",
                        subtitle: "EasyWorship-Familiar",
                        accent: BrandTokens.BrandAccents.prismCoral.swiftUIColor,
                        bullets: [
                            "Schedule, Preview + Go Live & Live Deck",
                            "Nursery/Message/Foldback Alerts & V#/C# Jump",
                            "5-Tab Songs, Scriptures, Media & Themes Dock"
                        ]
                    )
                }

                // Keep Computer & Displays Awake While Open (ON by default, toggleable here or in Settings)
                HStack(spacing: 12) {
                    ZStack {
                        RoundedRectangle(cornerRadius: 8)
                            .fill(
                                (store.preventSleepWhileOpen
                                    ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                    : BrandTokens.Surface.textMuted.swiftUIColor
                                ).opacity(0.14)
                            )
                            .frame(width: 34, height: 34)
                        Image(systemName: store.preventSleepWhileOpen ? "bolt.shield.fill" : "moon.zzz")
                            .font(.system(size: 15, weight: .semibold))
                            .foregroundColor(
                                store.preventSleepWhileOpen
                                    ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                    : BrandTokens.Surface.textMuted.swiftUIColor
                            )
                    }

                    VStack(alignment: .leading, spacing: 2) {
                        Text("Keep Computer & Displays Awake")
                            .font(.system(size: 12.5, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text("Prevents system sleep, screen dimming, and screensavers while Prezent is open. Toggle anytime in Settings → General.")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .fixedSize(horizontal: false, vertical: true)
                    }

                    Spacer()

                    Toggle("", isOn: $store.preventSleepWhileOpen)
                        .labelsHidden()
                        .toggleStyle(.switch)
                        .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                }
                .padding(12)
                .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                .cornerRadius(8)
                .overlay(
                    RoundedRectangle(cornerRadius: 8)
                        .stroke(
                            store.preventSleepWhileOpen
                                ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.35)
                                : BrandTokens.Surface.borderSubtle.swiftUIColor,
                            lineWidth: 1
                        )
                )

                // Anonymous usage statistics (on unless turned off here or in Settings → General)
                HStack(spacing: 12) {
                    ZStack {
                        RoundedRectangle(cornerRadius: 8)
                            .fill(BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(store.shareAnonymousUsage ? 0.14 : 0))
                            .frame(width: 34, height: 34)
                        Image(systemName: "chart.bar.xaxis")
                            .font(.system(size: 15, weight: .semibold))
                            .foregroundColor(
                                store.shareAnonymousUsage
                                    ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                    : BrandTokens.Surface.textMuted.swiftUIColor
                            )
                    }

                    VStack(alignment: .leading, spacing: 2) {
                        Text("Share Anonymous Usage Statistics")
                            .font(.system(size: 12.5, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text("Helps improve Prezent: your computer's hardware and macOS version, and which features get used. Never your songs, slides, file names or anything that identifies you or your church. Change anytime in Settings → General.")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .fixedSize(horizontal: false, vertical: true)
                    }

                    Spacer()

                    Toggle("", isOn: $store.shareAnonymousUsage)
                        .labelsHidden()
                        .toggleStyle(.switch)
                        .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                }
                .padding(12)
                .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                .cornerRadius(8)
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))

                // Optional Non-Destructive Library Migration (Collapsible)
                VStack(alignment: .leading, spacing: 10) {
                    Button(action: { withAnimation(.easeInOut(duration: 0.15)) { showImportSection.toggle() } }) {
                        HStack(spacing: 8) {
                            Image(systemName: showImportSection ? "chevron.down" : "chevron.right")
                                .font(.system(size: 11, weight: .semibold))
                                .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            Image(systemName: "square.and.arrow.down")
                                .font(.system(size: 12))
                                .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            Text("Migrate Existing ProPresenter or EasyWorship Library (Optional, Read-Only)")
                                .font(.system(size: 12, weight: .semibold))
                                .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                            Spacer()
                        }
                        .padding(10)
                        .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                        .cornerRadius(8)
                        .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                    }
                    .buttonStyle(.plain)

                    if showImportSection {
                        VStack(alignment: .leading, spacing: 10) {
                            Picker("", selection: $selectedSource) {
                                Text("ProPresenter (6 / 7 / 17–22)").tag("propresenter")
                                Text("EasyWorship (6 / 7 Folder)").tag("easyworship")
                            }
                            .pickerStyle(.segmented)
                            .onChange(of: selectedSource) { _, newVal in
                                chosenMode = (newVal == "easyworship") ? .classic : .studio
                                store.scanMigrationFolder(source: newVal, path: folderPath)
                            }

                            HStack(spacing: 8) {
                                TextField("Folder path", text: $folderPath)
                                    .textFieldStyle(.roundedBorder)
                                BoothIconButton(systemImage: "folder", label: "Browse", tooltip: "Select ProPresenter or EasyWorship folder") {
                                    let panel = NSOpenPanel()
                                    panel.canChooseFiles = false
                                    panel.canChooseDirectories = true
                                    if panel.runModal() == .OK, let url = panel.url {
                                        folderPath = url.path
                                        store.scanMigrationFolder(source: selectedSource, path: folderPath)
                                    }
                                }
                                BoothIconButton(systemImage: "magnifyingglass", label: "Scan", tooltip: "Scan folder read-only", disabled: store.migrationImportInProgress) {
                                    store.scanMigrationFolder(source: selectedSource, path: folderPath)
                                }
                                BoothIconButton(
                                    systemImage: "arrow.down.doc.fill",
                                    label: "Import",
                                    tooltip: "Run Read-Only Import",
                                    tint: BrandTokens.BrandAccents.prismCoral.swiftUIColor,
                                    isProminent: true,
                                    disabled: store.migrationImportInProgress
                                ) {
                                    store.runMigrationImport(source: selectedSource, path: folderPath)
                                }
                            }

                            // Scanning / importing a large library runs in the background; show that it is working.
                            if store.migrationScanInProgress || store.migrationImportInProgress {
                                HStack(spacing: 6) {
                                    ProgressView().controlSize(.small)
                                    Text(store.migrationImportInProgress ? "Importing… this can take a few minutes for a large library." : "Scanning folder…")
                                        .font(.system(size: 11.5))
                                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                }
                            }

                            if let scan = store.migrationScan {
                                HStack(spacing: 6) {
                                    Image(systemName: scan.found ? "checkmark.circle.fill" : "exclamationmark.triangle.fill")
                                        .foregroundColor(scan.found ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                                    Text(scan.summary)
                                        .font(.system(size: 11.5))
                                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                }
                            }

                            if !store.migrationStatusMessage.isEmpty {
                                Text(store.migrationStatusMessage)
                                    .font(.system(size: 11.5, weight: .semibold))
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            }
                        }
                        .padding(12)
                        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                        .cornerRadius(8)
                        .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                    }
                }

                // Bottom Action Row
                HStack {
                    HStack(spacing: 6) {
                        Image(systemName: "gearshape")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        Text("Change workspace anytime in Settings (⌘,) → General")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                    }

                    Spacer()

                    BoothIconButton(
                        systemImage: "arrow.right.circle.fill",
                        label: "Start in \(chosenMode == .studio ? "Studio" : "Classic") Mode",
                        tooltip: "Save workspace selection and enter Prezent",
                        tint: chosenMode == .studio
                            ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                            : BrandTokens.BrandAccents.prismCoral.swiftUIColor,
                        isProminent: true
                    ) {
                        store.completeOnboarding(selectedMode: chosenMode, preventSleep: store.preventSleepWhileOpen)
                        dismiss()
                    }
                }
            }
            .padding(18)
            .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
        }
        .prezentAppearance(store: store)
        .frame(width: 720)
        .onAppear {
            chosenMode = store.workspaceMode
            selectedSource = store.workspaceMode == .classic ? "easyworship" : "propresenter"
        }
    }

    private func workspaceChoiceCard(
        mode: WorkspaceMode,
        title: String,
        subtitle: String,
        accent: Color,
        bullets: [String]
    ) -> some View {
        let selected = chosenMode == mode
        return Button(action: {
            chosenMode = mode
            selectedSource = (mode == .classic) ? "easyworship" : "propresenter"
        }) {
            VStack(alignment: .leading, spacing: 12) {
                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(title)
                            .font(.system(size: 16, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text(subtitle)
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(accent)
                    }
                    Spacer()
                    Image(systemName: selected ? "checkmark.circle.fill" : "circle")
                        .font(.system(size: 18))
                        .foregroundColor(selected ? accent : BrandTokens.Surface.textMuted.swiftUIColor)
                }

                // Clean Visual Wireframe Preview
                wireframePreview(isStudio: mode == .studio, accent: accent)
                    .frame(height: 82)
                    .padding(6)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(6)
                    .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))

                VStack(alignment: .leading, spacing: 5) {
                    ForEach(bullets, id: \.self) { b in
                        HStack(spacing: 6) {
                            Circle().fill(accent).frame(width: 5, height: 5)
                            Text(b)
                                .font(.system(size: 11))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                .lineLimit(1)
                        }
                    }
                }
            }
            .padding(14)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(selected ? accent.opacity(0.08) : BrandTokens.Surface.surfaceElevated.swiftUIColor)
            .cornerRadius(10)
            .overlay(
                RoundedRectangle(cornerRadius: 10)
                    .stroke(selected ? accent : BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: selected ? 2 : 1)
            )
        }
        .buttonStyle(.plain)
    }

    private func wireframePreview(isStudio: Bool, accent: Color) -> some View {
        VStack(spacing: 4) {
            if isStudio {
                HStack(spacing: 4) {
                    RoundedRectangle(cornerRadius: 3).fill(BrandTokens.Surface.surfaceElevated.swiftUIColor).frame(width: 44)
                    VStack(spacing: 3) {
                        HStack(spacing: 3) {
                            RoundedRectangle(cornerRadius: 2).fill(BrandTokens.Semantic.tallyLive.swiftUIColor.opacity(0.6))
                            RoundedRectangle(cornerRadius: 2).fill(accent.opacity(0.35))
                            RoundedRectangle(cornerRadius: 2).fill(accent.opacity(0.35))
                        }
                        HStack(spacing: 3) {
                            RoundedRectangle(cornerRadius: 2).fill(accent.opacity(0.25))
                            RoundedRectangle(cornerRadius: 2).fill(accent.opacity(0.25))
                            RoundedRectangle(cornerRadius: 2).fill(accent.opacity(0.25))
                        }
                    }
                    VStack(spacing: 3) {
                        RoundedRectangle(cornerRadius: 2).fill(BrandTokens.Semantic.tallyLive.swiftUIColor.opacity(0.45)).frame(height: 28)
                        RoundedRectangle(cornerRadius: 2).fill(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                    }
                    .frame(width: 68)
                }
                RoundedRectangle(cornerRadius: 2).fill(BrandTokens.Surface.surfaceElevated.swiftUIColor).frame(height: 14)
            } else {
                HStack(spacing: 4) {
                    RoundedRectangle(cornerRadius: 3).fill(BrandTokens.Surface.surfaceElevated.swiftUIColor).frame(width: 44)
                    VStack(spacing: 3) {
                        RoundedRectangle(cornerRadius: 2).fill(BrandTokens.Semantic.tallyPreview.swiftUIColor.opacity(0.55)).frame(height: 26)
                        RoundedRectangle(cornerRadius: 2).fill(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                    }
                    VStack(spacing: 3) {
                        RoundedRectangle(cornerRadius: 2).fill(BrandTokens.Semantic.tallyLive.swiftUIColor.opacity(0.55)).frame(height: 26)
                        RoundedRectangle(cornerRadius: 2).fill(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                    }
                }
                RoundedRectangle(cornerRadius: 2).fill(accent.opacity(0.35)).frame(height: 16)
            }
        }
    }
}
