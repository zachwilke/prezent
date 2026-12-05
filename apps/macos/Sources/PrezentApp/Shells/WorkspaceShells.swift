import SwiftUI

/// Studio Shell — ProPresenter-Familiar Workspace:
/// Every section is independently sizable with persisted sizes and double-click-to-reset:
/// - Left Rail width + Libraries / Playlist vertical split
/// - Center Show Canvas (fluid)
/// - Right Rail width + Live Monitor / Show Controls vertical split
/// - Bottom Scripture / Songs / Media Dock height
public struct ProStudioShell: View {
    @ObservedObject var store: EngineStore
    @ObservedObject private var dragCoordinator = PrezentDragCoordinator.shared
    @ObservedObject private var layout = PrezentPanelLayoutPrefs.shared
    @State private var activeBottomTab: String = "Scriptures"

    private let handleThickness: CGFloat = PrezentResizeHandle.thickness

    public var body: some View {
        GeometryReader { outer in
            let maxBottomH = max(240, min(680, outer.size.height * 0.68))
            let bottomH = min(max(layout.studioBottomHeight, 120), maxBottomH)
            let topH = max(180, outer.size.height - bottomH - handleThickness)

            let maxLeftW = max(180, min(460, outer.size.width * 0.34))
            let leftW = min(max(layout.studioLeftWidth, 160), maxLeftW)
            let maxRightW = max(270, min(640, outer.size.width - leftW - 280 - handleThickness * 2))
            let rightW = min(max(layout.studioRightWidth, 260), maxRightW)

            let maxLibH = max(84, min(360, topH - 120))
            let libH = min(max(layout.studioLibrariesHeight, 72), maxLibH)

            let maxMonH = max(120, min(440, topH - 170))
            let monH = min(max(layout.studioLiveMonitorHeight, 110), maxMonH)

            VStack(spacing: 0) {
                HStack(spacing: 0) {
                    // Left Rail: Sizable Libraries (top) + Sizable Playlist (bottom)
                    VStack(spacing: 0) {
                        ScrollView {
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
                                            .lineLimit(1)
                                        Spacer()
                                    }
                                    .padding(.vertical, 2)
                                }
                            }
                            .padding(10)
                        }
                        .frame(height: libH)
                        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                        .clipped()

                        PrezentResizeHandle(
                            axis: .horizontal,
                            value: $layout.studioLibrariesHeight,
                            range: 72...maxLibH,
                            defaultValue: 122
                        )

                        SchedulePlaylistPanel(store: store, title: "Playlist")
                            .frame(maxHeight: .infinity)
                            .clipped()
                    }
                    .frame(width: leftW, height: topH)
                    .clipped()

                    PrezentResizeHandle(
                        axis: .vertical,
                        value: $layout.studioLeftWidth,
                        range: 160...maxLeftW,
                        defaultValue: 240
                    )

                    // Center: Fluid 1-Click Direct-Fire Slide Canvas
                    SlideDeckPanel(
                        store: store,
                        slides: store.selectedSlides,
                        headerTitle: "Show Canvas",
                        directFireLive: true
                    )
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .clipped()

                    PrezentResizeHandle(
                        axis: .vertical,
                        value: $layout.studioRightWidth,
                        range: 260...maxRightW,
                        defaultValue: 380,
                        inverted: true
                    )

                    // Right Rail: Sizable Live Metal Monitor + 8-Layer Clear Strip + Sizable Show Controls
                    VStack(alignment: .leading, spacing: 0) {
                        VStack(alignment: .leading, spacing: 8) {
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
                            .frame(maxWidth: .infinity, maxHeight: .infinity)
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
                                of: [.fileURL, .plainText, PrezentDragCoordinator.internalDragType],
                                delegate: MediaFileDropDelegate(store: store, coordinator: dragCoordinator, isMonitor: true)
                            )
                        }
                        .padding(.horizontal, 12)
                        .padding(.top, 10)
                        .padding(.bottom, 6)
                        .frame(height: monH)
                        .clipped()

                        MediaTransportBarView(store: store)
                            .padding(.horizontal, 12)
                            .padding(.bottom, 6)

                        ClearControlStrip(store: store)
                            .padding(.horizontal, 12)
                            .padding(.bottom, 6)

                        PrezentResizeHandle(
                            axis: .horizontal,
                            value: $layout.studioLiveMonitorHeight,
                            range: 110...maxMonH,
                            defaultValue: 205
                        )

                        ShowControlPanel(store: store)
                            .padding(.horizontal, 12)
                            .padding(.vertical, 8)
                            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
                            .clipped()
                    }
                    .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                    .frame(width: rightW, height: topH)
                    .clipped()
                }
                .frame(height: topH, alignment: .top)
                .clipped()
                .contentShape(Rectangle())

                PrezentResizeHandle(
                    axis: .horizontal,
                    value: $layout.studioBottomHeight,
                    range: 120...maxBottomH,
                    defaultValue: 240,
                    inverted: true
                )

                // Sizable Bottom Dock (Scriptures / Songs / Media)
                VStack(spacing: 0) {
                    HStack(spacing: 4) {
                        dockTabButton("Scriptures", icon: "book.closed.fill", tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        dockTabButton("Songs", icon: "music.note", tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        dockTabButton("Media", icon: "film", tint: BrandTokens.BrandAccents.prismCoral.swiftUIColor)
                        Spacer()
                        Button {
                            withAnimation(.easeInOut(duration: 0.16)) {
                                let tall = min(maxBottomH, max(360, outer.size.height * 0.44))
                                layout.studioBottomHeight = (bottomH >= tall - 20) ? 240 : tall
                            }
                        } label: {
                            Image(systemName: bottomH >= min(maxBottomH, max(360, outer.size.height * 0.44)) - 20 ? "chevron.down" : "chevron.up")
                                .font(.system(size: 10, weight: .semibold))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                .frame(width: 22, height: 18)
                                .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                                .cornerRadius(4)
                        }
                        .buttonStyle(.plain)
                        .help("Toggle expanded / standard dock height (or drag top divider)")
                    }
                    .padding(.horizontal, 10)
                    .padding(.vertical, 4)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)

                    Group {
                        if activeBottomTab == "Scriptures" {
                            ScriptureDockPanel(store: store)
                        } else if activeBottomTab == "Songs" {
                            SongsResourcePanel(store: store)
                        } else {
                            MediaResourcePanel(store: store)
                        }
                    }
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
                }
                .frame(height: bottomH, alignment: .top)
                .clipped()
                .contentShape(Rectangle())
            }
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
/// Every section is independently sizable with persisted sizes and double-click-to-reset:
/// - Left Schedule width
/// - Preview Deck vs Live Deck horizontal split
/// - Preview Monitor vs Preview Slides & Live Monitor vs Live Slides vertical splits
/// - Bottom 5-Tab Resource Area height
public struct ClassicScheduleShell: View {
    @ObservedObject var store: EngineStore
    @ObservedObject private var dragCoordinator = PrezentDragCoordinator.shared
    @ObservedObject private var layout = PrezentPanelLayoutPrefs.shared
    @State private var activeResourceTab: String = "Scriptures"
    @State private var mediaSubFilter: String = "All"
    @State private var liveJumpInput: String = ""

    private let handleThickness: CGFloat = PrezentResizeHandle.thickness

    public var body: some View {
        GeometryReader { outer in
            let maxBottomH = max(250, min(680, outer.size.height * 0.68))
            let bottomH = min(max(layout.classicBottomHeight, 128), maxBottomH)
            let topH = max(180, outer.size.height - bottomH - handleThickness)

            let maxLeftW = max(180, min(460, outer.size.width * 0.34))
            let leftW = min(max(layout.classicLeftWidth, 160), maxLeftW)
            let decksTotalW = max(360, outer.size.width - leftW - handleThickness)
            let splitDecksW = max(200, decksTotalW - handleThickness)
            let minDeckW = min(220, splitDecksW * 0.4)
            let previewW = max(minDeckW, min(splitDecksW - minDeckW, splitDecksW * layout.classicPreviewRatio))

            VStack(spacing: 0) {
                // Upper EasyWorship Schedule / Preview / Live Area
                HStack(spacing: 0) {
                    // Left: Sizable Schedule + Classic 3-View Layout Switcher
                    VStack(spacing: 0) {
                        HStack(spacing: 6) {
                            Text("SCHEDULE")
                                .font(.system(size: 11, weight: .semibold))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            Spacer()
                            HStack(spacing: 2) {
                                ForEach(ClassicViewLayout.allCases) { viewLayout in
                                    let active = store.classicViewLayout == viewLayout
                                    Button(action: { store.classicViewLayout = viewLayout }) {
                                        Image(systemName: viewLayout.icon)
                                            .font(.system(size: 10, weight: .semibold))
                                            .frame(width: 22, height: 19)
                                            .foregroundColor(active ? BrandTokens.BrandAccents.prismCoral.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                                            .background(active ? BrandTokens.Surface.surfaceCanvas.swiftUIColor : Color.clear)
                                            .cornerRadius(4)
                                    }
                                    .buttonStyle(.plain)
                                    .help("EasyWorship View: \(viewLayout.rawValue)")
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
                            .frame(maxHeight: .infinity)
                    }
                    .frame(width: leftW, height: topH)
                    .clipped()

                    PrezentResizeHandle(
                        axis: .vertical,
                        value: $layout.classicLeftWidth,
                        range: 160...maxLeftW,
                        defaultValue: 245
                    )

                    if store.classicViewLayout == .previewAndLive {
                        // Center: Sizable Preview Deck + Go Live
                        previewDeckPane(deckHeight: topH)
                            .frame(width: previewW, height: topH)
                            .clipped()

                        PrezentResizeHandle(
                            axis: .vertical,
                            value: $layout.classicPreviewRatio,
                            range: 0.25...0.75,
                            defaultValue: 0.48,
                            scaleFactor: 1.0 / max(1, splitDecksW)
                        )
                    }

                    // Right: Sizable Live Deck + Live Metal Output + Instant V#/C# Jump Bar
                    liveDeckPane(deckHeight: topH)
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                        .clipped()
                }
                .frame(height: topH, alignment: .top)
                .clipped()
                .contentShape(Rectangle())

                PrezentResizeHandle(
                    axis: .horizontal,
                    value: $layout.classicBottomHeight,
                    range: 128...maxBottomH,
                    defaultValue: 250,
                    inverted: true
                )

                // Sizable Bottom Persistent 5-Tab EasyWorship Resource Area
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

                        Button {
                            withAnimation(.easeInOut(duration: 0.16)) {
                                let tall = min(maxBottomH, max(370, outer.size.height * 0.45))
                                layout.classicBottomHeight = (bottomH >= tall - 20) ? 250 : tall
                            }
                        } label: {
                            Image(systemName: bottomH >= min(maxBottomH, max(370, outer.size.height * 0.45)) - 20 ? "chevron.down" : "chevron.up")
                                .font(.system(size: 10, weight: .semibold))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                .frame(width: 22, height: 18)
                                .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                                .cornerRadius(4)
                        }
                        .buttonStyle(.plain)
                        .help("Toggle expanded / standard resource area height (or drag top divider)")
                    }
                    .padding(.horizontal, 10)
                    .padding(.vertical, 4)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)

                    Group {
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
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
                }
                .frame(height: bottomH, alignment: .top)
                .clipped()
                .contentShape(Rectangle())
            }
        }
        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
    }

    private func previewDeckPane(deckHeight: CGFloat) -> some View {
        let maxMonH = max(110, min(380, deckHeight - 150))
        let monH = min(max(layout.classicPreviewMonitorHeight, 96), maxMonH)

        return VStack(spacing: 0) {
            VStack(spacing: 6) {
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
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .cornerRadius(6)
                .overlay(
                    RoundedRectangle(cornerRadius: 6)
                        .stroke(BrandTokens.Semantic.tallyPreview.swiftUIColor, lineWidth: 2)
                )
                .contentShape(Rectangle())
                .onTapGesture(count: 2) { store.goLiveFromPreview() }
                .help("Double-click to go live")
                .padding(.horizontal, 10)
                .padding(.bottom, 6)
            }
            .frame(height: monH)
            .clipped()

            PrezentResizeHandle(
                axis: .horizontal,
                value: $layout.classicPreviewMonitorHeight,
                range: 96...maxMonH,
                defaultValue: 176
            )

            SlideDeckPanel(
                store: store,
                slides: store.selectedSlides,
                headerTitle: "Preview Slides",
                directFireLive: false
            )
            .frame(maxHeight: .infinity)
        }
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
    }

    private func liveDeckPane(deckHeight: CGFloat) -> some View {
        let maxMonH = max(110, min(380, deckHeight - 190))
        let monH = min(max(layout.classicLiveMonitorHeight, 96), maxMonH)

        return VStack(spacing: 0) {
            VStack(spacing: 6) {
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
                .frame(maxWidth: .infinity, maxHeight: .infinity)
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
                    of: [.fileURL, .plainText, PrezentDragCoordinator.internalDragType],
                    delegate: MediaFileDropDelegate(store: store, coordinator: dragCoordinator, isMonitor: true)
                )
                .padding(.horizontal, 10)
                .padding(.bottom, 6)
            }
            .frame(height: monH)
            .clipped()

            MediaTransportBarView(store: store)
                .padding(.horizontal, 10)
                .padding(.bottom, 6)

            ClearControlStrip(store: store)
                .padding(.horizontal, 10)
                .padding(.bottom, 6)

            PrezentResizeHandle(
                axis: .horizontal,
                value: $layout.classicLiveMonitorHeight,
                range: 96...maxMonH,
                defaultValue: 176
            )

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
                .padding(.vertical, 5)
            }

            SlideDeckPanel(
                store: store,
                slides: store.classicViewLayout == .combined && store.liveSlides.isEmpty ? store.selectedSlides : store.liveSlides,
                headerTitle: store.classicViewLayout == .combined ? "Combined Preview / Live Slides" : "Live Slides",
                directFireLive: true
            )
            .frame(maxHeight: .infinity)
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
