import AppKit
import SwiftUI

/// Tier 3.2: Watch Folders & Smart Media Library — auto-scans local folders recursively, tags assets
/// (`Motion`, `Stills`, `Announcements`, `Videos`), and fires Background Loop vs Foreground Play in 1 click.
public struct WatchFoldersMediaView: View {
    @ObservedObject var store: EngineStore
    var isCompact: Bool = false
    @Environment(\.dismiss) private var dismiss

    @State private var selectedTag: String = ""
    @State private var searchText: String = ""
    @State private var newFolderTag: String = "Motion"

    private let tags: [(id: String, title: String)] = [
        ("", "All"),
        ("Motion", "Motion"),
        ("Stills", "Stills"),
        ("Announcements", "Announcements"),
        ("Videos", "Videos")
    ]

    public init(store: EngineStore, isCompact: Bool = false) {
        self.store = store
        self.isCompact = isCompact
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            if !isCompact {
                HStack(spacing: 10) {
                    Image(systemName: "folder.badge.gearshape")
                        .font(.system(size: 15, weight: .bold))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    VStack(alignment: .leading, spacing: 1) {
                        Text("Watch Folders & Smart Media Library")
                            .font(.system(size: 14, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text("Drop videos, motion loops, or stills into a watched folder — Prezent indexes them automatically")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    Button("Done") { dismiss() }
                        .keyboardShortcut(.escape, modifiers: [])
                }
                PrezentBrandAccentLine()
            }

            // Watch folders strip
            VStack(alignment: .leading, spacing: 8) {
                HStack(spacing: 8) {
                    Text("WATCHED FOLDERS")
                        .font(.system(size: 10, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                    Spacer()
                    Picker("Default Tag", selection: $newFolderTag) {
                        Text("Motion").tag("Motion")
                        Text("Stills").tag("Stills")
                        Text("Announcements").tag("Announcements")
                        Text("Videos").tag("Videos")
                    }
                    .labelsHidden()
                    .frame(width: 130)
                    .controlSize(.small)

                    Button {
                        let panel = NSOpenPanel()
                        panel.canChooseDirectories = true
                        panel.canChooseFiles = false
                        panel.prompt = "Watch Folder"
                        if panel.runModal() == .OK, let url = panel.url {
                            store.addWatchFolder(path: url.path, label: url.lastPathComponent, defaultTag: newFolderTag)
                        }
                    } label: {
                        Label("Add Watch Folder…", systemImage: "folder.badge.plus")
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    .controlSize(.small)

                    Button {
                        store.scanWatchFolders()
                    } label: {
                        Label("Rescan", systemImage: "arrow.clockwise")
                    }
                    .controlSize(.small)
                }

                if store.watchFolders.isEmpty {
                    Text("No watch folders added yet. Click “Add Watch Folder…” to index your church's motion backgrounds, sermon slides, or bumper videos.")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                } else {
                    ScrollView(.horizontal, showsIndicators: false) {
                        HStack(spacing: 8) {
                            ForEach(store.watchFolders) { folder in
                                HStack(spacing: 6) {
                                    Image(systemName: "folder.fill")
                                        .font(.system(size: 11))
                                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                    VStack(alignment: .leading, spacing: 1) {
                                        Text(folder.label)
                                            .font(.system(size: 11, weight: .semibold))
                                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                        Text("\(folder.defaultTag) • \(folder.itemCount) files")
                                            .font(.system(size: 9.5, design: .monospaced))
                                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                                    }
                                    if !store.isBoothLocked {
                                        Button {
                                            store.removeWatchFolder(id: folder.id)
                                        } label: {
                                            Image(systemName: "xmark.circle.fill")
                                                .font(.system(size: 11))
                                                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                                        }
                                        .buttonStyle(.plain)
                                        .help("Stop watching this folder")
                                    }
                                }
                                .padding(.horizontal, 9)
                                .padding(.vertical, 5)
                                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                                .cornerRadius(6)
                                .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                            }
                        }
                    }
                }
            }
            .padding(10)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor.opacity(0.6))
            .cornerRadius(8)

            // Filter Pills + Search Bar
            HStack(spacing: 8) {
                HStack(spacing: 4) {
                    ForEach(tags, id: \.id) { t in
                        let active = selectedTag == t.id
                        Button {
                            selectedTag = t.id
                            store.mediaAssetTagFilter = t.id
                            store.refreshMediaAssets(tagFilter: selectedTag, query: searchText)
                        } label: {
                            Text(t.title)
                                .font(.system(size: 10.5, weight: active ? .bold : .medium))
                                .padding(.horizontal, 9)
                                .padding(.vertical, 4)
                                .background(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                                .foregroundColor(active ? .black : BrandTokens.Surface.textSecondary.swiftUIColor)
                                .cornerRadius(5)
                        }
                        .buttonStyle(.plain)
                    }
                }
                Spacer()
                TextField("Filter media…", text: $searchText)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 11.5))
                    .frame(width: 190)
                    .onChange(of: searchText) { _, val in
                        store.mediaAssetSearchQuery = val
                        store.refreshMediaAssets(tagFilter: selectedTag, query: val)
                    }
            }

            // Smart Media Grid
            if store.mediaAssets.isEmpty {
                VStack(spacing: 8) {
                    Image(systemName: "film.stack")
                        .font(.system(size: 26))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                    Text("No indexed media matches this filter.")
                        .font(.system(size: 11.5))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }
                .frame(maxWidth: .infinity, minHeight: isCompact ? 110 : 220)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(8)
            } else {
                ScrollView {
                    LazyVGrid(columns: [GridItem(.adaptive(minimum: 195), spacing: 10)], spacing: 10) {
                        ForEach(store.mediaAssets) { asset in
                            VStack(alignment: .leading, spacing: 6) {
                                HStack(spacing: 6) {
                                    Image(systemName: iconForKind(asset.mediaKind))
                                        .font(.system(size: 13, weight: .semibold))
                                        .foregroundColor(asset.mediaKind == "video"
                                                         ? BrandTokens.BrandAccents.prismCoral.swiftUIColor
                                                         : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                    Text(asset.title)
                                        .font(.system(size: 11.5, weight: .semibold))
                                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                        .lineLimit(1)
                                    Spacer()
                                }

                                HStack(spacing: 6) {
                                    Text(asset.tag)
                                        .font(.system(size: 9.5, weight: .bold))
                                        .padding(.horizontal, 6)
                                        .padding(.vertical, 2)
                                        .background(BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.16))
                                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                        .cornerRadius(4)
                                    Text(ByteCountFormatter.string(fromByteCount: asset.fileSizeBytes, countStyle: .file))
                                        .font(.system(size: 9.5, design: .monospaced))
                                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                                    Spacer()
                                    Menu {
                                        ForEach(["Motion", "Stills", "Announcements", "Videos"], id: \.self) { t in
                                            Button("Tag: \(t)") {
                                                store.setMediaAssetTag(assetId: asset.id, tag: t)
                                            }
                                        }
                                    } label: {
                                        Image(systemName: "tag")
                                            .font(.system(size: 10))
                                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                    }
                                    .menuStyle(.borderlessButton)
                                    .fixedSize()
                                }

                                HStack(spacing: 6) {
                                    Button {
                                        store.setActiveMedia(asset.filePath, foreground: false, endAction: 1)
                                    } label: {
                                        Label("Background", systemImage: "repeat")
                                            .font(.system(size: 10, weight: .semibold))
                                            .frame(maxWidth: .infinity)
                                    }
                                    .controlSize(.mini)
                                    .buttonStyle(.borderedProminent)
                                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)

                                    Button {
                                        store.setActiveMedia(asset.filePath, foreground: true, endAction: 0)
                                    } label: {
                                        Label("Foreground", systemImage: "play.fill")
                                            .font(.system(size: 10, weight: .semibold))
                                            .frame(maxWidth: .infinity)
                                    }
                                    .controlSize(.mini)
                                    .buttonStyle(.bordered)
                                }
                            }
                            .padding(9)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(7)
                            .overlay(
                                RoundedRectangle(cornerRadius: 7)
                                    .stroke(store.activeMediaPath == asset.filePath
                                            ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                            : BrandTokens.Surface.borderSubtle.swiftUIColor,
                                            lineWidth: store.activeMediaPath == asset.filePath ? 1.5 : 1)
                            )
                        }
                    }
                }
                .frame(maxHeight: isCompact ? 180 : .infinity)
            }
        }
        .padding(isCompact ? 0 : 16)
        .frame(width: isCompact ? nil : 820, height: isCompact ? nil : 520)
        .background(isCompact ? Color.clear : BrandTokens.Surface.surfacePanel.swiftUIColor)
        .onAppear {
            store.refreshWatchFolders()
            store.refreshMediaAssets(tagFilter: selectedTag, query: searchText)
        }
    }

    private func iconForKind(_ kind: String) -> String {
        switch kind {
        case "video": return "film.fill"
        case "audio": return "waveform"
        default: return "photo.fill"
        }
    }
}
