import AppKit
import CPrezentCore
import QuartzCore
import SwiftUI
import UniformTypeIdentifiers

public struct MetalLiveSurfaceView: NSViewRepresentable {
    @ObservedObject var store: EngineStore

    public func makeNSView(context: Context) -> MetalContainerNSView {
        let view = MetalContainerNSView()
        view.onLayerReady = { layer, size in
            Task { @MainActor in
                store.attachMetalLayer(layer, size: size)
            }
        }
        return view
    }

    public func updateNSView(_ nsView: MetalContainerNSView, context: Context) {
        if let metalLayer = nsView.metalLayer {
            store.attachMetalLayer(metalLayer, size: nsView.bounds.size)
        }
    }
}

public final class MetalContainerNSView: NSView {
    public var metalLayer: CAMetalLayer?
    public var onLayerReady: ((CAMetalLayer, CGSize) -> Void)?

    public override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        let layer = CAMetalLayer()
        layer.pixelFormat = .bgra8Unorm
        layer.contentsScale = NSScreen.main?.backingScaleFactor ?? 2.0
        self.layer = layer
        self.metalLayer = layer
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) has not been implemented")
    }

    public override func layout() {
        super.layout()
        guard let metalLayer else { return }
        metalLayer.frame = bounds
        let scale = window?.backingScaleFactor ?? 2.0
        metalLayer.contentsScale = scale
        let pixelSize = CGSize(width: max(1, bounds.width * scale), height: max(1, bounds.height * scale))
        onLayerReady?(metalLayer, pixelSize)
    }
}

public struct SchedulePlaylistPanel: View {
    @ObservedObject var store: EngineStore
    let title: String
    @State private var isDropTargeted = false

    public var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text(title.uppercased())
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                Spacer()
                Text("\(store.scheduleItems.count)")
                    .font(.system(size: 11, weight: .medium, design: .monospaced))
                    .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            List {
                ForEach(store.scheduleItems) { item in
                    HStack(spacing: 8) {
                        Circle()
                            .fill(item.kind == "scripture"
                                  ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                                  : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            .frame(width: 7, height: 7)
                        Text(item.title)
                            .font(.system(size: 13, weight: item.itemId == store.selectedItemId ? .semibold : .regular))
                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        Spacer()
                        if item.itemId == store.liveItemId {
                            Text("LIVE")
                                .font(.system(size: 9, weight: .bold))
                                .padding(.horizontal, 5)
                                .padding(.vertical, 2)
                                .background(BrandTokens.Semantic.tallyLive.swiftUIColor)
                                .foregroundColor(.white)
                                .cornerRadius(3)
                        }
                    }
                    .padding(.vertical, 3)
                    .contentShape(Rectangle())
                    .onTapGesture {
                        store.selectScheduleItem(item.itemId)
                    }
                    .contextMenu {
                        if item.index > 0 {
                            Button("Move Up") { store.moveScheduleItem(from: item.index, to: item.index - 1) }
                        }
                        if item.index + 1 < store.scheduleItems.count {
                            Button("Move Down") { store.moveScheduleItem(from: item.index, to: item.index + 1) }
                        }
                        Divider()
                        Button("Remove from \(store.workspaceMode.scheduleLabel)", role: .destructive) {
                            store.removeScheduleItem(at: item.index)
                        }
                    }
                }
            }
            .listStyle(.plain)
            .scrollContentBackground(.hidden)
            .background(isDropTargeted
                        ? BrandTokens.Semantic.scriptureAmber.swiftUIColor.opacity(0.14)
                        : BrandTokens.BoothDark.surfacePanel.swiftUIColor)
            .overlay(
                RoundedRectangle(cornerRadius: 6)
                    .stroke(BrandTokens.Semantic.scriptureAmber.swiftUIColor, lineWidth: isDropTargeted ? 2 : 0)
                    .padding(4)
            )
            .onDrop(of: [.plainText], isTargeted: $isDropTargeted) { providers in
                for provider in providers {
                    provider.loadObject(ofClass: NSString.self) { obj, _ in
                        guard let raw = obj as? String else { return }
                        if raw.hasPrefix("prezent-scripture:") {
                            let parts = raw.replacingOccurrences(of: "prezent-scripture:", with: "").split(separator: "|", maxSplits: 1)
                            if parts.count == 2 {
                                Task { @MainActor in
                                    store.scriptureTranslation = String(parts[0])
                                    store.addScriptureToSchedule(query: String(parts[1]))
                                }
                            }
                        } else if raw.hasPrefix("prezent-item:") {
                            let itemId = raw.replacingOccurrences(of: "prezent-item:", with: "")
                            Task { @MainActor in
                                store.addLibraryItemToSchedule(itemId)
                            }
                        }
                    }
                }
                return true
            }
        }
        .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
    }
}

public struct SlideDeckPanel: View {
    @ObservedObject var store: EngineStore
    let slides: [SlideModel]
    let headerTitle: String
    let directFireLive: Bool

    private let columns = [GridItem(.adaptive(minimum: 175, maximum: 260), spacing: 10)]

    public var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text(headerTitle.uppercased())
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                Spacer()
                Text(directFireLive ? "1-Click Live" : "Click to Preview")
                    .font(.system(size: 10, weight: .medium))
                    .foregroundColor(directFireLive
                                     ? BrandTokens.Semantic.tallyLive.swiftUIColor
                                     : BrandTokens.Semantic.tallyPreview.swiftUIColor)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            ScrollView {
                LazyVGrid(columns: columns, spacing: 10) {
                    ForEach(slides) { slide in
                        let isLive = slide.itemId == store.liveItemId && slide.index == store.liveSlideIndex
                        let isPreview = slide.itemId == store.previewItemId && slide.index == store.previewSlideIndex

                        VStack(alignment: .leading, spacing: 6) {
                            HStack {
                                Text(slide.groupLabel)
                                    .font(.system(size: 10, weight: .bold))
                                    .foregroundColor(.white)
                                    .padding(.horizontal, 6)
                                    .padding(.vertical, 2)
                                    .background(colorFromHex(slide.groupColorHex))
                                    .cornerRadius(4)
                                Spacer()
                                Text("#\(slide.index + 1)")
                                    .font(.system(size: 10, design: .monospaced))
                                    .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                            }
                            Text(slide.text)
                                .font(.system(size: 12, weight: .medium))
                                .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                                .multilineTextAlignment(.center)
                                .frame(maxWidth: .infinity, minHeight: 74, alignment: .center)
                                .padding(.horizontal, 6)
                        }
                        .padding(8)
                        .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
                        .cornerRadius(8)
                        .overlay(
                            RoundedRectangle(cornerRadius: 8)
                                .stroke(
                                    isLive ? BrandTokens.Semantic.tallyLive.swiftUIColor :
                                    (isPreview ? BrandTokens.Semantic.tallyPreview.swiftUIColor :
                                     BrandTokens.BoothDark.borderSubtle.swiftUIColor),
                                    lineWidth: (isLive || isPreview) ? 2.5 : 1
                                )
                        )
                        .onTapGesture {
                            if directFireLive {
                                store.fireSlideLive(itemId: slide.itemId, slideIndex: slide.index)
                            } else {
                                store.handleSlideClick(itemId: slide.itemId, slideIndex: slide.index)
                            }
                        }
                        .onTapGesture(count: 2) {
                            store.fireSlideLive(itemId: slide.itemId, slideIndex: slide.index)
                        }
                    }
                }
                .padding(12)
            }
        }
        .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
    }
}

public struct ScriptureDockPanel: View {
    @ObservedObject var store: EngineStore

    public var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 8) {
                Label("SCRIPTURE", systemImage: "book.closed.fill")
                    .font(.system(size: 11, weight: .bold))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)

                Picker("", selection: $store.scriptureTranslation) {
                    Text("BSB (CC0)").tag("BSB")
                    Text("WEB (PD)").tag("WEB")
                }
                .labelsHidden()
                .frame(width: 110)
                .onChange(of: store.scriptureTranslation) { _, _ in store.lookupScripture() }

                TextField("Reference (jn 3:16-17) or keyword (shepherd, patient)", text: $store.scriptureQuery)
                    .textFieldStyle(.roundedBorder)
                    .onChange(of: store.scriptureQuery) { _, _ in store.lookupScripture() }
                    .onSubmit { store.addScriptureToSchedule() }

                Button("Add to \(store.workspaceMode.scheduleLabel)") {
                    store.addScriptureToSchedule()
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                .disabled(store.scripturePreviewRef.isEmpty)

                Button("Import Bible…") {
                    let panel = NSOpenPanel()
                    panel.canChooseFiles = true
                    panel.canChooseDirectories = true
                    panel.prompt = "Import USFM / OSIS / Zefania"
                    if panel.runModal() == .OK, let url = panel.url {
                        store.importBibleFile(path: url.path)
                    }
                }
                .buttonStyle(.bordered)
            }

            if !store.scriptureKeywordHits.isEmpty {
                ScrollView(.horizontal, showsIndicators: false) {
                    HStack(spacing: 8) {
                        ForEach(store.scriptureKeywordHits) { hit in
                            VStack(alignment: .leading, spacing: 3) {
                                Text("\(hit.reference) (\(hit.bibleAbbrev))")
                                    .font(.system(size: 11, weight: .bold))
                                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                                Text(hit.text)
                                    .font(.system(size: 11))
                                    .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                                    .lineLimit(2)
                            }
                            .frame(width: 240, alignment: .leading)
                            .padding(7)
                            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
                            .cornerRadius(6)
                            .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))
                            .onTapGesture { store.addScriptureToSchedule(query: hit.reference) }
                            .onDrag {
                                NSItemProvider(object: "prezent-scripture:\(hit.bibleAbbrev)|\(hit.reference)" as NSString)
                            }
                        }
                    }
                }
            } else {
                VStack(alignment: .leading, spacing: 4) {
                    if !store.scripturePreviewRef.isEmpty {
                        HStack {
                            Text(store.scripturePreviewRef)
                                .font(.system(size: 12, weight: .bold))
                                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            Text("• Drag onto \(store.workspaceMode.scheduleLabel)")
                                .font(.system(size: 11))
                                .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                        }
                    }
                    Text(store.scripturePreviewText)
                        .font(.system(size: 12))
                        .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        .lineLimit(3)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(8)
                .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
                .cornerRadius(6)
                .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))
                .onDrag {
                    NSItemProvider(object: "prezent-scripture:\(store.scriptureTranslation)|\(store.scriptureQuery)" as NSString)
                }
            }
        }
        .padding(10)
        .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
    }
}

public struct SongsResourcePanel: View {
    @ObservedObject var store: EngineStore

    public var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                TextField("Search songs, lyrics, authors (FTS5)…", text: $store.librarySearchQuery)
                    .textFieldStyle(.roundedBorder)
                    .onChange(of: store.librarySearchQuery) { _, _ in store.refreshLibrary() }
                Button("Import ProPresenter / EW") {
                    store.showOnboarding = true
                }
                .buttonStyle(.bordered)
            }
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 8) {
                    ForEach(store.libraryItems) { item in
                        VStack(alignment: .leading, spacing: 3) {
                            HStack {
                                Text(item.title)
                                    .font(.system(size: 12, weight: .semibold))
                                    .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                                Spacer()
                                Text(item.sourceOrigin.uppercased())
                                    .font(.system(size: 9, weight: .bold))
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            }
                            Text(item.author.isEmpty ? item.libraryName : item.author)
                                .font(.system(size: 11))
                                .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                        }
                        .frame(width: 210, alignment: .leading)
                        .padding(8)
                        .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
                        .cornerRadius(6)
                        .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))
                        .onTapGesture { store.addLibraryItemToSchedule(item.id) }
                        .onDrag { NSItemProvider(object: "prezent-item:\(item.id)" as NSString) }
                    }
                }
            }
        }
        .padding(10)
        .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
    }
}

public struct MediaResourcePanel: View {
    @ObservedObject var store: EngineStore

    public var body: some View {
        HStack(spacing: 12) {
            Button("Choose Motion Loop / Image Background…") {
                let panel = NSOpenPanel()
                panel.allowedContentTypes = [.movie, .mpeg4Movie, .quickTimeMovie, .image, .png, .jpeg]
                panel.prompt = "Set Live Background"
                if panel.runModal() == .OK, let url = panel.url {
                    store.setActiveMediaBackground(url.path)
                }
            }
            .buttonStyle(.borderedProminent)
            .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)

            if !store.activeMediaPath.isEmpty {
                Text("Active: \(URL(fileURLWithPath: store.activeMediaPath).lastPathComponent)")
                    .font(.system(size: 12, weight: .medium))
                    .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                Button("Clear Media") {
                    store.clearLayers(UInt32(PREZENT_LAYER_MEDIA.rawValue))
                }
                .buttonStyle(.bordered)
            } else {
                Text("Select an .mp4 / .mov loop or still image for zero-copy Metal playback.")
                    .font(.system(size: 12))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
            }
            Spacer()
        }
        .padding(12)
        .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
    }
}

public struct ClearControlStrip: View {
    @ObservedObject var store: EngineStore

    public var body: some View {
        HStack(spacing: 6) {
            Button("Clear All") { store.clearLayers(UInt32(PREZENT_LAYER_ALL.rawValue)) }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.Semantic.tallyLive.swiftUIColor)

            Button("Slide") { store.clearLayers(UInt32(PREZENT_LAYER_SLIDE.rawValue)) }
                .buttonStyle(.bordered)

            Button("Media") { store.clearLayers(UInt32(PREZENT_LAYER_MEDIA.rawValue)) }
                .buttonStyle(.bordered)

            Button(store.isBlackout ? "Unblack" : "Black") { store.toggleBlackout() }
                .buttonStyle(.bordered)
                .tint(store.isBlackout ? .red : .secondary)

            Button(store.isLogoActive ? "Hide Logo" : "Logo") { store.toggleLogo() }
                .buttonStyle(.bordered)
                .tint(store.isLogoActive ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : .secondary)

            Spacer()

            Button(store.isAudienceOutputOpen ? "Close Output" : "Audience") {
                store.toggleAudienceOutput()
            }
            .buttonStyle(.bordered)
            .tint(store.isAudienceOutputOpen ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
        }
    }
}

func colorFromHex(_ hex: String) -> Color {
    let cleaned = hex.trimmingCharacters(in: CharacterSet.alphanumerics.inverted)
    var int: UInt64 = 0
    Scanner(string: cleaned).scanHexInt64(&int)
    let r = Double((int >> 16) & 0xFF) / 255.0
    let g = Double((int >> 8) & 0xFF) / 255.0
    let b = Double(int & 0xFF) / 255.0
    return Color(red: r, green: g, blue: b)
}
