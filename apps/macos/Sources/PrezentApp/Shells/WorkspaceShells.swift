import SwiftUI

/// Studio Shell — ProPresenter-Familiar Workspace:
/// Left: Library/Playlist Split | Center: Continuous 1-Click Slide Grid | Right: Live Metal Output + Clear Layers | Bottom: Dockable Scripture/Media Bin
public struct ProStudioShell: View {
    @ObservedObject var store: EngineStore
    @State private var activeBottomTab: String = "Scriptures"

    public var body: some View {
        VStack(spacing: 1) {
            HSplitView {
                // Left rail: Libraries & Playlists
                VStack(spacing: 1) {
                    VStack(alignment: .leading, spacing: 6) {
                        Text("LIBRARIES")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                        ForEach(["Worship Songs", "Scripture Readings", "Sunday Messages"], id: \.self) { lib in
                            HStack {
                                Image(systemName: "folder.fill")
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                Text(lib)
                                    .font(.system(size: 12))
                                    .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                                Spacer()
                            }
                            .padding(.vertical, 2)
                        }
                    }
                    .padding(10)
                    .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)

                    SchedulePlaylistPanel(store: store, title: "Playlist: Sunday Morning")
                }
                .frame(minWidth: 210, idealWidth: 245, maxWidth: 320)

                // Center: Wide 1-Click Direct-Fire Slide Canvas
                SlideDeckPanel(
                    store: store,
                    slides: store.selectedSlides,
                    headerTitle: "Show Canvas",
                    directFireLive: true
                )
                .frame(minWidth: 420)

                // Right rail: Live Metal Monitor (with Multi-Screen Preview Picker) + 8-Layer Clear Strip + Interactive Show Controls
                VStack(alignment: .leading, spacing: 10) {
                    HStack {
                        Circle()
                            .fill(BrandTokens.Semantic.tallyLive.swiftUIColor)
                            .frame(width: 8, height: 8)
                        Text("LIVE")
                            .font(.system(size: 10, weight: .bold))
                            .foregroundColor(BrandTokens.Semantic.tallyLive.swiftUIColor)
                        Picker("", selection: Binding(
                            get: { store.activePreviewScreenId },
                            set: { store.setActivePreviewScreen($0) }
                        )) {
                            ForEach(store.screens) { scr in
                                Text(scr.name).tag(scr.id)
                            }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                    }

                    MetalLiveSurfaceView(store: store)
                        .aspectRatio(16.0 / 9.0, contentMode: .fit)
                        .cornerRadius(6)
                        .overlay(
                            RoundedRectangle(cornerRadius: 6)
                                .stroke(BrandTokens.Semantic.tallyLive.swiftUIColor, lineWidth: 2)
                        )

                    ClearControlStrip(store: store)

                    Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

                    ShowControlPanel(store: store)

                    Spacer()
                }
                .padding(12)
                .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
                .frame(minWidth: 320, idealWidth: 380, maxWidth: 480)
            }

            // Collapsible Bottom Dock (Scripture | Songs | Media)
            VStack(spacing: 0) {
                HStack(spacing: 6) {
                    ForEach(["Scriptures", "Songs", "Media"], id: \.self) { tab in
                        Button(tab) { activeBottomTab = tab }
                            .buttonStyle(.plain)
                            .font(.system(size: 11, weight: activeBottomTab == tab ? .bold : .regular))
                            .padding(.horizontal, 10)
                            .padding(.vertical, 4)
                            .background(activeBottomTab == tab ? BrandTokens.BoothDark.surfaceElevated.swiftUIColor : Color.clear)
                            .foregroundColor(activeBottomTab == tab ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.BoothDark.textSecondary.swiftUIColor)
                            .cornerRadius(4)
                    }
                    Spacer()
                }
                .padding(.horizontal, 10)
                .padding(.vertical, 3)
                .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

                if activeBottomTab == "Scriptures" {
                    ScriptureDockPanel(store: store)
                } else if activeBottomTab == "Songs" {
                    SongsResourcePanel(store: store)
                } else {
                    MediaResourcePanel(store: store)
                }
            }
            .frame(height: 152)
        }
        .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
    }
}

/// Classic Shell — EasyWorship-Familiar Workspace:
/// Top: Schedule (Left) | Preview Deck + Go Live (Center) | Live Deck + Live Metal Monitor (Right)
/// Bottom: Persistent Tabbed Resource Area (Songs | Scriptures | Media | Themes)
public struct ClassicScheduleShell: View {
    @ObservedObject var store: EngineStore
    @State private var activeResourceTab: String = "Scriptures"

    public var body: some View {
        VSplitView {
            // Upper 3-Column Schedule / Preview / Live Deck
            HSplitView {
                SchedulePlaylistPanel(store: store, title: "Schedule")
                    .frame(minWidth: 210, idealWidth: 245, maxWidth: 320)

                // Center: Preview Deck + Go Live Action
                VStack(spacing: 8) {
                    HStack {
                        Circle()
                            .fill(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                            .frame(width: 8, height: 8)
                        Text("PREVIEW")
                            .font(.system(size: 11, weight: .bold))
                            .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                        Spacer()
                        Button(action: { store.goLiveFromPreview() }) {
                            Label("Go Live", systemImage: "play.fill")
                                .font(.system(size: 12, weight: .bold))
                        }
                        .buttonStyle(.borderedProminent)
                        .tint(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    }
                    .padding(.horizontal, 10)
                    .padding(.top, 8)

                    ZStack {
                        BrandTokens.BoothDark.surfaceCanvas.swiftUIColor
                        Text(store.previewSlideText.isEmpty ? "Select a schedule item to preview" : store.previewSlideText)
                            .font(.system(size: 13, weight: .semibold))
                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                            .multilineTextAlignment(.center)
                            .padding(12)
                    }
                    .aspectRatio(16.0 / 9.0, contentMode: .fit)
                    .cornerRadius(6)
                    .overlay(
                        RoundedRectangle(cornerRadius: 6)
                            .stroke(BrandTokens.Semantic.tallyPreview.swiftUIColor, lineWidth: 2)
                    )
                    .padding(.horizontal, 10)

                    SlideDeckPanel(
                        store: store,
                        slides: store.selectedSlides,
                        headerTitle: "Preview Slides",
                        directFireLive: false
                    )
                }
                .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
                .frame(minWidth: 310)

                // Right: Live Deck + Live GPU Output Monitor
                VStack(spacing: 8) {
                    HStack {
                        Circle()
                            .fill(BrandTokens.Semantic.tallyLive.swiftUIColor)
                            .frame(width: 8, height: 8)
                        Text("LIVE • \(store.backendName.uppercased())")
                            .font(.system(size: 11, weight: .bold))
                            .foregroundColor(BrandTokens.Semantic.tallyLive.swiftUIColor)
                        Spacer()
                    }
                    .padding(.horizontal, 10)
                    .padding(.top, 8)

                    MetalLiveSurfaceView(store: store)
                        .aspectRatio(16.0 / 9.0, contentMode: .fit)
                        .cornerRadius(6)
                        .overlay(
                            RoundedRectangle(cornerRadius: 6)
                                .stroke(BrandTokens.Semantic.tallyLive.swiftUIColor, lineWidth: 2)
                        )
                        .padding(.horizontal, 10)

                    ClearControlStrip(store: store)
                        .padding(.horizontal, 10)

                    SlideDeckPanel(
                        store: store,
                        slides: store.liveSlides,
                        headerTitle: "Live Slides",
                        directFireLive: true
                    )
                }
                .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
                .frame(minWidth: 320)
            }

            // Bottom Persistent Tabbed Resource Area (EasyWorship Signature UX + Broadcast Controls tab)
            VStack(spacing: 0) {
                HStack(spacing: 4) {
                    ForEach(["Songs", "Scriptures", "Media", "Themes", "Broadcast / Stage"], id: \.self) { tab in
                        Button(tab) { activeResourceTab = tab }
                            .buttonStyle(.plain)
                            .font(.system(size: 12, weight: activeResourceTab == tab ? .bold : .regular))
                            .padding(.horizontal, 12)
                            .padding(.vertical, 6)
                            .background(activeResourceTab == tab
                                        ? BrandTokens.BoothDark.surfaceElevated.swiftUIColor
                                        : Color.clear)
                            .foregroundColor(activeResourceTab == tab
                                             ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                             : BrandTokens.BoothDark.textSecondary.swiftUIColor)
                            .cornerRadius(5)
                    }
                    Spacer()
                }
                .padding(.horizontal, 10)
                .padding(.vertical, 4)
                .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

                if activeResourceTab == "Scriptures" {
                    ScriptureDockPanel(store: store)
                } else if activeResourceTab == "Songs" {
                    SongsResourcePanel(store: store)
                } else if activeResourceTab == "Media" {
                    MediaResourcePanel(store: store)
                } else if activeResourceTab == "Broadcast / Stage" {
                    ShowControlPanel(store: store)
                        .padding(8)
                } else {
                    HStack {
                        Text("\(activeResourceTab) Resource Browser — Drag items directly into the Schedule above.")
                            .font(.system(size: 12))
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                        Spacer()
                    }
                    .padding(14)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
                    .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
                }
            }
            .frame(minHeight: 145, idealHeight: 170)
        }
        .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
    }
}
