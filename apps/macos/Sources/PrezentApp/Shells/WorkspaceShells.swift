import SwiftUI

/// Studio Shell — ProPresenter-Familiar Workspace:
/// Left: Library/Playlist Split | Center: Continuous 1-Click Slide Grid | Right: Live Metal Output + Clear Layers | Bottom: Dockable Scripture/Media Bin
public struct ProStudioShell: View {
    @ObservedObject var store: EngineStore
    @ObservedObject private var dragCoordinator = PrezentDragCoordinator.shared
    @State private var activeBottomTab: String = "Scriptures"

    public var body: some View {
        VStack(spacing: 1) {
            HSplitView {
                // Left rail: Libraries & Playlists
                VStack(spacing: 1) {
                    VStack(alignment: .leading, spacing: 6) {
                        Text("LIBRARIES")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        ForEach(["Worship Songs", "Scripture Readings", "Sunday Messages"], id: \.self) { lib in
                            HStack {
                                Image(systemName: "folder.fill")
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                Text(lib)
                                    .font(.system(size: 12))
                                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                Spacer()
                            }
                            .padding(.vertical, 2)
                        }
                    }
                    .padding(10)
                    .background(BrandTokens.Surface.surfacePanel.swiftUIColor)

                    SchedulePlaylistPanel(store: store, title: "Playlist")
                }
                .frame(minWidth: 210, idealWidth: 240, maxWidth: 300)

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

                    ZStack {
                        LinearGradient(
                            colors: [
                                Color(red: 13/255, green: 21/255, blue: 36/255),
                                BrandTokens.BoothDark.surfaceCanvas.swiftUIColor,
                                Color(red: 22/255, green: 19/255, blue: 26/255)
                            ],
                            startPoint: .topLeading,
                            endPoint: .bottomTrailing
                        )
                        if !store.isBlackout && !store.liveSlideText.isEmpty {
                            Text(store.liveSlideText)
                                .font(.system(size: 13.5, weight: .semibold))
                                .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                                .multilineTextAlignment(.center)
                                .padding(12)
                        }
                        if store.activeGpu != nil {
                            MetalLiveSurfaceView(store: store)
                        }
                    }
                    .aspectRatio(16.0 / 9.0, contentMode: .fit)
                        .cornerRadius(6)
                        .overlay(
                            RoundedRectangle(cornerRadius: 6)
                                .stroke(
                                    dragCoordinator.isMonitorTargetHovered
                                        ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                        : BrandTokens.Semantic.tallyLive.swiftUIColor,
                                    lineWidth: dragCoordinator.isMonitorTargetHovered ? 3 : 2
                                )
                        )
                        .onDrop(
                            of: [.fileURL, .plainText],
                            delegate: MediaFileDropDelegate(store: store, coordinator: dragCoordinator, isMonitor: true)
                        )

                    ClearControlStrip(store: store)

                    Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                    ShowControlPanel(store: store)

                    Spacer()
                }
                .padding(12)
                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                .frame(minWidth: 320, idealWidth: 380, maxWidth: 480)
            }

            // Collapsible Bottom Dock (Icon + 1-Word Tabs)
            VStack(spacing: 0) {
                HStack(spacing: 4) {
                    dockTabButton("Scriptures", icon: "book.closed.fill", tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    dockTabButton("Songs", icon: "music.note", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    dockTabButton("Media", icon: "film", tint: BrandTokens.BrandAccents.prismCoral.swiftUIColor)
                    Spacer()
                }
                .padding(.horizontal, 10)
                .padding(.vertical, 4)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

                if activeBottomTab == "Scriptures" {
                    ScriptureDockPanel(store: store)
                } else if activeBottomTab == "Songs" {
                    SongsResourcePanel(store: store)
                } else {
                    MediaResourcePanel(store: store)
                }
            }
            .frame(height: 146)
        }
        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
    }

    private func dockTabButton(_ tab: String, icon: String, tint: Color) -> some View {
        let active = activeBottomTab == tab
        return Button(action: { activeBottomTab = tab }) {
            HStack(spacing: 5) {
                Image(systemName: icon)
                    .font(.system(size: 10.5, weight: .semibold))
                Text(tab)
                    .font(.system(size: 11, weight: active ? .bold : .medium))
            }
            .padding(.horizontal, 10)
            .padding(.vertical, 4)
            .background(active ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
            .foregroundColor(active ? tint : BrandTokens.Surface.textSecondary.swiftUIColor)
            .cornerRadius(5)
        }
        .buttonStyle(.plain)
    }
}

/// Classic Shell — EasyWorship 7-Familiar Workspace:
/// Supports all 3 EasyWorship layouts (Preview & Live, Combined, Live + Resource Preview),
/// Instant V#/C#/# Live Jump Bar, Advance Schedule after Go Live, Alerts, and 5-Tab Resource Area.
public struct ClassicScheduleShell: View {
    @ObservedObject var store: EngineStore
    @ObservedObject private var dragCoordinator = PrezentDragCoordinator.shared
    @State private var activeResourceTab: String = "Scriptures"
    @State private var mediaSubFilter: String = "All"
    @State private var liveJumpInput: String = ""

    public var body: some View {
        VSplitView {
            // Upper EasyWorship Schedule / Preview / Live Area
            HSplitView {
                // Left: Schedule + Classic 3-View Layout Switcher
                VStack(spacing: 0) {
                    HStack(spacing: 6) {
                        Text("SCHEDULE")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Spacer()
                        HStack(spacing: 2) {
                            ForEach(ClassicViewLayout.allCases) { layout in
                                let active = store.classicViewLayout == layout
                                Button(action: { store.classicViewLayout = layout }) {
                                    Image(systemName: layout.icon)
                                        .font(.system(size: 10, weight: .semibold))
                                        .frame(width: 22, height: 19)
                                        .foregroundColor(active ? BrandTokens.BrandAccents.prismCoral.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                                        .background(active ? BrandTokens.Surface.surfaceCanvas.swiftUIColor : Color.clear)
                                        .cornerRadius(4)
                                }
                                .buttonStyle(.plain)
                                .help("EasyWorship View: \(layout.rawValue)")
                            }
                        }
                        .padding(2)
                        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                        .cornerRadius(5)
                    }
                    .padding(.horizontal, 10)
                    .padding(.vertical, 6)
                    .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)

                    SchedulePlaylistPanel(store: store, title: "Items")
                }
                .frame(minWidth: 215, idealWidth: 245, maxWidth: 320)

                // Center: Preview Deck + Go Live (shown in Preview & Live default mode)
                if store.classicViewLayout == .previewAndLive {
                    previewDeckPane
                        .frame(minWidth: 300)
                }

                // Right: Live Deck + Live Metal Output + Instant V#/C# Jump Bar
                liveDeckPane
                    .frame(minWidth: 330)
            }

            // Bottom Persistent 5-Tab EasyWorship Resource Area (Songs | Scriptures | Media | Presentations | Themes | Controls)
            VStack(spacing: 0) {
                HStack(spacing: 4) {
                    classicTabButton("Songs", icon: "music.note", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    if store.showHouseOfWorshipIntegrations {
                        classicTabButton("Scriptures", icon: "book.closed.fill", tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    }
                    classicTabButton("Media", icon: "film", tint: BrandTokens.BrandAccents.prismCoral.swiftUIColor)
                    classicTabButton("Presentations", icon: "rectangle.stack.fill", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    classicTabButton("Themes", icon: "paintpalette.fill", tint: BrandTokens.BrandAccents.prismIndigo.swiftUIColor)
                    classicTabButton("Controls", icon: "slider.horizontal.3", tint: BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    Spacer()

                    if store.classicViewLayout == .liveResourcePreview {
                        BoothIconButton(
                            systemImage: "play.fill",
                            label: "Go Live",
                            tooltip: "Send Resource Preview Live (Page Down)",
                            tint: BrandTokens.Semantic.tallyPreview.swiftUIColor,
                            isProminent: true
                        ) { store.goLiveFromPreview() }
                    }
                }
                .padding(.horizontal, 10)
                .padding(.vertical, 4)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

                if activeResourceTab == "Scriptures" && store.showHouseOfWorshipIntegrations {
                    ScriptureDockPanel(store: store)
                } else if activeResourceTab == "Songs" {
                    SongsResourcePanel(store: store)
                } else if activeResourceTab == "Media" {
                    VStack(spacing: 0) {
                        HStack(spacing: 6) {
                            ForEach(["All", "Videos", "Images", "Feeds", "Audio"], id: \.self) { sub in
                                Button(sub) { mediaSubFilter = sub }
                                    .buttonStyle(.plain)
                                    .font(.system(size: 10.5, weight: mediaSubFilter == sub ? .bold : .medium))
                                    .foregroundColor(mediaSubFilter == sub ? BrandTokens.BrandAccents.prismCoral.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                                    .padding(.horizontal, 7)
                                    .padding(.vertical, 2)
                                    .background(mediaSubFilter == sub ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
                                    .cornerRadius(4)
                            }
                            Spacer()
                        }
                        .padding(.horizontal, 12)
                        .padding(.top, 6)
                        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                        MediaResourcePanel(store: store)
                    }
                } else if activeResourceTab == "Presentations" {
                    HStack(spacing: 10) {
                        BoothIconButton(
                            systemImage: "doc.badge.plus",
                            label: "Import PPTX / Presentation",
                            tooltip: "Import PowerPoint (.pptx) or ProPresenter / FreeShow presentation",
                            tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                            isProminent: true
                        ) {
                            let panel = NSOpenPanel()
                            panel.canChooseFiles = true
                            if panel.runModal() == .OK, let url = panel.url {
                                store.importEcosystemFile(path: url.path)
                            }
                        }
                        Text("Import .pptx sermon decks or custom announcement loops directly into your Schedule.")
                            .font(.system(size: 12))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Spacer()
                    }
                    .padding(14)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
                    .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                } else if activeResourceTab == "Controls" {
                    ShowControlPanel(store: store)
                        .padding(8)
                } else {
                    HStack(spacing: 10) {
                        Image(systemName: "paintpalette.fill")
                            .foregroundColor(BrandTokens.BrandAccents.prismIndigo.swiftUIColor)
                        Text("Compose: Drag a Song, Scripture, or Presentation Theme onto Preview to style on the fly (or configure Alternate Lower-Thirds in Edit Looks).")
                            .font(.system(size: 12))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Spacer()
                        BoothIconButton(systemImage: "eye.fill", label: "Alt Theme / Looks", tooltip: "Configure Main vs Alternate Output Themes (Edit Looks)") {
                            store.showEditLooks = true
                        }
                    }
                    .padding(14)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
                    .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                }
            }
            .frame(minHeight: 148, idealHeight: 168)
        }
        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
    }

    private var previewDeckPane: some View {
        VStack(spacing: 8) {
            HStack(spacing: 6) {
                Circle()
                    .fill(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    .frame(width: 8, height: 8)
                Text("PREVIEW")
                    .font(.system(size: 11, weight: .bold))
                    .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                Spacer()
                BoothIconButton(
                    systemImage: "arrow.right.to.line",
                    tooltip: store.advanceScheduleAfterGoLive
                        ? "Advance Schedule after Go Live: ON"
                        : "Advance Schedule after Go Live: OFF",
                    tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                    isActive: store.advanceScheduleAfterGoLive
                ) {
                    store.advanceScheduleAfterGoLive.toggle()
                }
                BoothIconButton(
                    systemImage: "play.fill",
                    label: "Go Live",
                    tooltip: "Commit Preview Slide to Live Output (Page Down)",
                    tint: BrandTokens.Semantic.tallyPreview.swiftUIColor,
                    isProminent: true
                ) {
                    store.goLiveFromPreview()
                }
            }
            .padding(.horizontal, 10)
            .padding(.top, 8)

            ZStack {
                LinearGradient(
                    colors: [
                        Color(red: 13/255, green: 21/255, blue: 36/255),
                        BrandTokens.BoothDark.surfaceCanvas.swiftUIColor,
                        Color(red: 22/255, green: 19/255, blue: 26/255)
                    ],
                    startPoint: .topLeading,
                    endPoint: .bottomTrailing
                )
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
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
    }

    private var liveDeckPane: some View {
        VStack(spacing: 8) {
            HStack(spacing: 6) {
                Circle()
                    .fill(BrandTokens.Semantic.tallyLive.swiftUIColor)
                    .frame(width: 8, height: 8)
                Text("LIVE")
                    .font(.system(size: 11, weight: .bold))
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

                Spacer()

                if store.classicViewLayout != .previewAndLive {
                    BoothIconButton(
                        systemImage: "play.fill",
                        label: "Go Live",
                        tooltip: "Go Live from Selected Schedule Item (Page Down)",
                        tint: BrandTokens.Semantic.tallyPreview.swiftUIColor,
                        isProminent: true
                    ) { store.goLiveFromPreview() }
                }

                BoothIconButton(
                    systemImage: "bell.badge.fill",
                    label: "Alerts",
                    tooltip: "Open Nursery / Message / Foldback Alerts (⌃N)",
                    tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor
                ) { store.openAlerts(tab: .nursery) }
            }
            .padding(.horizontal, 10)
            .padding(.top, 8)

            ZStack {
                LinearGradient(
                    colors: [
                        Color(red: 13/255, green: 21/255, blue: 36/255),
                        BrandTokens.BoothDark.surfaceCanvas.swiftUIColor,
                        Color(red: 22/255, green: 19/255, blue: 26/255)
                    ],
                    startPoint: .topLeading,
                    endPoint: .bottomTrailing
                )
                if !store.isBlackout && !store.liveSlideText.isEmpty {
                    Text(store.liveSlideText)
                        .font(.system(size: 13.5, weight: .semibold))
                        .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        .multilineTextAlignment(.center)
                        .padding(12)
                }
                if store.activeGpu != nil {
                    MetalLiveSurfaceView(store: store)
                }
            }
            .aspectRatio(16.0 / 9.0, contentMode: .fit)
                .cornerRadius(6)
                .overlay(
                    RoundedRectangle(cornerRadius: 6)
                        .stroke(
                            dragCoordinator.isMonitorTargetHovered
                                ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                : BrandTokens.Semantic.tallyLive.swiftUIColor,
                            lineWidth: dragCoordinator.isMonitorTargetHovered ? 3 : 2
                        )
                )
                .onDrop(
                    of: [.fileURL, .plainText],
                    delegate: MediaFileDropDelegate(store: store, coordinator: dragCoordinator, isMonitor: true)
                )
                .padding(.horizontal, 10)

            ClearControlStrip(store: store)
                .padding(.horizontal, 10)

            // EasyWorship Instant Live Jump Bar (V1, V2, C, B pills + quick V#/C#/# input!)
            if !store.liveSlides.isEmpty {
                HStack(spacing: 5) {
                    ScrollView(.horizontal, showsIndicators: false) {
                        HStack(spacing: 4) {
                            ForEach(store.liveSlides) { sl in
                                let isLive = sl.itemId == store.liveItemId && sl.index == store.liveSlideIndex
                                Button(action: { store.fireSlideLive(itemId: sl.itemId, slideIndex: sl.index) }) {
                                    Text(shortJumpCode(sl.groupLabel, index: sl.index))
                                        .font(.system(size: 10, weight: .bold, design: .monospaced))
                                        .padding(.horizontal, 7)
                                        .padding(.vertical, 3)
                                        .background(isLive ? BrandTokens.Semantic.tallyLive.swiftUIColor : colorFromHex(sl.groupColorHex).opacity(store.appearanceMode == .light ? 0.18 : 0.28))
                                        .foregroundColor(isLive ? .white : BrandTokens.Surface.textPrimary.swiftUIColor)
                                        .overlay(
                                            RoundedRectangle(cornerRadius: 4)
                                                .stroke(isLive ? Color.clear : colorFromHex(sl.groupColorHex).opacity(0.45), lineWidth: 1)
                                        )
                                        .cornerRadius(4)
                                }
                                .buttonStyle(.plain)
                                .help("Jump Live to \(sl.groupLabel)")
                            }
                        }
                    }

                    TextField("V2 / C1 / #", text: $liveJumpInput)
                        .textFieldStyle(.roundedBorder)
                        .font(.system(size: 10.5, design: .monospaced))
                        .frame(width: 94)
                        .onSubmit {
                            if store.jumpToLiveSlide(command: liveJumpInput) {
                                liveJumpInput = ""
                            }
                        }
                        .help("EasyWorship Jump Hotkey: Type V2, C1, B, or slide # and press Enter")
                }
                .padding(.horizontal, 10)
            }

            SlideDeckPanel(
                store: store,
                slides: store.classicViewLayout == .combined && store.liveSlides.isEmpty ? store.selectedSlides : store.liveSlides,
                headerTitle: store.classicViewLayout == .combined ? "Combined Preview / Live Slides" : "Live Slides",
                directFireLive: true
            )
        }
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
    }

    private func shortJumpCode(_ label: String, index: Int) -> String {
        let up = label.uppercased()
        if up.hasPrefix("VERSE ") { return "V" + up.replacingOccurrences(of: "VERSE ", with: "") }
        if up == "VERSE" { return "V" }
        if up.hasPrefix("CHORUS ") { return "C" + up.replacingOccurrences(of: "CHORUS ", with: "") }
        if up == "CHORUS" { return "C" }
        if up.hasPrefix("PRE-CHORUS") { return "PC" }
        if up.hasPrefix("BRIDGE") { return "B" }
        if up.hasPrefix("TAG") { return "T" }
        return "#\(index + 1)"
    }

    private func classicTabButton(_ tab: String, icon: String, tint: Color) -> some View {
        let active = activeResourceTab == tab
        return Button(action: { activeResourceTab = tab }) {
            HStack(spacing: 5) {
                Image(systemName: icon)
                    .font(.system(size: 10.5, weight: .semibold))
                Text(tab)
                    .font(.system(size: 11.5, weight: active ? .bold : .medium))
            }
            .padding(.horizontal, 10)
            .padding(.vertical, 5)
            .background(active ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
            .foregroundColor(active ? tint : BrandTokens.Surface.textSecondary.swiftUIColor)
            .cornerRadius(5)
        }
        .buttonStyle(.plain)
    }
}
