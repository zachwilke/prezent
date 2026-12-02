import AppKit
import SwiftUI

public struct OnboardingView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    @State private var selectedSource: String = "propresenter"
    @State private var folderPath: String = FileManager.default.homeDirectoryForCurrentUser
        .appendingPathComponent("Documents/ProPresenter").path

    public var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack(spacing: 12) {
                RoundedRectangle(cornerRadius: 10)
                    .fill(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)
                    .frame(width: 44, height: 44)
                    .overlay(
                        Text("P")
                            .font(.system(size: 24, weight: .heavy))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    )
                VStack(alignment: .leading, spacing: 2) {
                    Text("Prezent Onboarding & Migration")
                        .font(.system(size: 20, weight: .bold))
                    Text("Choose your familiar workspace layout & migrate existing libraries read-only.")
                        .font(.system(size: 12))
                        .foregroundColor(.secondary)
                }
            }

            Divider()

            VStack(alignment: .leading, spacing: 8) {
                Text("1. Workspace Familiarity Mode (Hot-Switchable Anytime)")
                    .font(.system(size: 13, weight: .semibold))
                Picker("Workspace Mode", selection: Binding(
                    get: { store.workspaceMode },
                    set: { store.setWorkspaceMode($0) }
                )) {
                    ForEach(WorkspaceMode.allCases) { mode in
                        Text(mode.title).tag(mode)
                    }
                }
                .pickerStyle(.segmented)
            }

            VStack(alignment: .leading, spacing: 10) {
                Text("2. Non-Destructive Library Import (Strictly Read-Only)")
                    .font(.system(size: 13, weight: .semibold))

                Picker("Source", selection: $selectedSource) {
                    Text("ProPresenter (6 / 7 / 17–20+)").tag("propresenter")
                    Text("EasyWorship (6 / 7 Folder)").tag("easyworship")
                }
                .pickerStyle(.segmented)
                .onChange(of: selectedSource) { _, newVal in
                    store.setWorkspaceMode(newVal == "easyworship" ? .classic : .studio)
                    store.scanMigrationFolder(source: newVal, path: folderPath)
                }

                HStack {
                    TextField("Path to ProPresenter or EasyWorship folder", text: $folderPath)
                        .textFieldStyle(.roundedBorder)
                    Button("Browse…") {
                        let panel = NSOpenPanel()
                        panel.canChooseFiles = false
                        panel.canChooseDirectories = true
                        if panel.runModal() == .OK, let url = panel.url {
                            folderPath = url.path
                            store.scanMigrationFolder(source: selectedSource, path: folderPath)
                        }
                    }
                    Button("Scan") {
                        store.scanMigrationFolder(source: selectedSource, path: folderPath)
                    }
                }

                if let scan = store.migrationScan {
                    VStack(alignment: .leading, spacing: 4) {
                        HStack {
                            Image(systemName: scan.found ? "checkmark.circle.fill" : "exclamationmark.triangle.fill")
                                .foregroundColor(scan.found ? .green : .orange)
                            Text(scan.summary)
                                .font(.system(size: 12, weight: .medium))
                        }
                    }
                    .padding(10)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)
                    .cornerRadius(8)
                }

                if !store.migrationStatusMessage.isEmpty {
                    Text(store.migrationStatusMessage)
                        .font(.system(size: 12, weight: .semibold))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                }
            }

            HStack {
                Button("Run Read-Only Import") {
                    store.runMigrationImport(source: selectedSource, path: folderPath)
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.BrandAccents.prismCoral.swiftUIColor)

                Spacer()

                Button("Done") {
                    dismiss()
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
            }
        }
        .padding(22)
        .frame(width: 580)
        .onAppear {
            store.scanMigrationFolder(source: selectedSource, path: folderPath)
        }
    }
}
