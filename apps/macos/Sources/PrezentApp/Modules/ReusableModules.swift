import AppKit
import AVFoundation
import CPrezentCore
import ImageIO
import QuartzCore
import SwiftUI
import UniformTypeIdentifiers

/// Async hardware-subsampled thumbnail engine with bounded 24 MB memory LRU + persistent disk cache.
/// Handles 100+ MP RAW/TIFF/PNG/JPEG images via CGImageSourceCreateThumbnailAtIndex (<0.5 MB RAM, ~8 ms)
/// and multi-GB 4K/8K videos via AVAssetImageGenerator completely off the main thread!
@MainActor
private final class PrezentThumbnailCache {
    static let shared = PrezentThumbnailCache()
    private let cache: NSCache<NSString, NSImage> = {
        let c = NSCache<NSString, NSImage>()
        c.countLimit = 64
        c.totalCostLimit = 24 * 1024 * 1024
        return c
    }()
    private var inFlight: [String: Task<NSImage?, Never>] = [:]

    nonisolated private static let videoExtensions: Set<String> = ["mp4", "mov", "m4v", "mxf", "ts", "mkv", "avi"]

    func cachedImage(forPath path: String) -> NSImage? {
        guard !path.isEmpty else { return nil }
        return cache.object(forKey: path as NSString)
    }

    func loadThumbnail(forPath path: String, maxPixelSize: Int = 384) async -> NSImage? {
        guard !path.isEmpty else { return nil }
        let key = path as NSString
        if let hit = cache.object(forKey: key) { return hit }
        if let existing = inFlight[path] {
            return await existing.value
        }

        let task = Task.detached(priority: .utility) { () -> NSImage? in
            Self.decodeSubsampledThumbnail(path: path, maxPixelSize: maxPixelSize)
        }
        inFlight[path] = task
        let result = await task.value
        inFlight.removeValue(forKey: path)
        if let img = result {
            let cost = max(1, Int(img.size.width * img.size.height * 4))
            cache.setObject(img, forKey: key, cost: cost)
        }
        return result
    }

    nonisolated private static func diskCacheUrl(forPath path: String, fileSize: UInt64, mtime: TimeInterval) -> URL? {
        guard let caches = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask).first else { return nil }
        let dir = caches.appendingPathComponent("Prezent/thumbs", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let sig = "\(path)|\(fileSize)|\(Int64(mtime))"
        var hash: UInt64 = 14695981039346656037
        for b in sig.utf8 {
            hash ^= UInt64(b)
            hash = hash &* 1099511628211
        }
        return dir.appendingPathComponent(String(format: "%016llx.jpg", hash))
    }

    nonisolated private static func decodeSubsampledThumbnail(path: String, maxPixelSize: Int) -> NSImage? {
        let url = URL(fileURLWithPath: path)
        guard FileManager.default.fileExists(atPath: path) else { return nil }

        let attrs = try? FileManager.default.attributesOfItem(atPath: path)
        let fsize = (attrs?[.size] as? NSNumber)?.uint64Value ?? 0
        let mtime = (attrs?[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0

        // 1. Instant hit from persistent JPEG thumbnail cache (< 1 ms, never touches multi-GB original!)
        let diskUrl = diskCacheUrl(forPath: path, fileSize: fsize, mtime: mtime)
        if let diskUrl, FileManager.default.fileExists(atPath: diskUrl.path),
           let cachedData = try? Data(contentsOf: diskUrl),
           let cachedImg = NSImage(data: cachedData) {
            return cachedImg
        }

        let ext = url.pathExtension.lowercased()
        var cgImage: CGImage?

        if videoExtensions.contains(ext) {
            // 2a. Multi-GB Video poster frame (constant-time moov open, capped to 384x216!)
            let asset = AVURLAsset(url: url, options: [AVURLAssetPreferPreciseDurationAndTimingKey: false])
            let gen = AVAssetImageGenerator(asset: asset)
            gen.appliesPreferredTrackTransform = true
            gen.maximumSize = CGSize(width: maxPixelSize, height: maxPixelSize)
            gen.requestedTimeToleranceBefore = CMTime(seconds: 1.0, preferredTimescale: 600)
            gen.requestedTimeToleranceAfter = CMTime(seconds: 2.0, preferredTimescale: 600)
            cgImage = try? gen.copyCGImage(at: CMTime(seconds: 0.5, preferredTimescale: 600), actualTime: nil)
        } else {
            // 2b. Hardware-subsampled ImageIO thumbnail (handles 100+ MP RAW/TIFF/PNG/JPEG/HEIC in ~8 ms!)
            let srcOpts: [CFString: Any] = [kCGImageSourceShouldCache: false]
            if let src = CGImageSourceCreateWithURL(url as CFURL, srcOpts as CFDictionary) {
                let thumbOpts: [CFString: Any] = [
                    kCGImageSourceCreateThumbnailFromImageAlways: true,
                    kCGImageSourceCreateThumbnailWithTransform: true,
                    kCGImageSourceThumbnailMaxPixelSize: maxPixelSize,
                    kCGImageSourceShouldCacheImmediately: true
                ]
                cgImage = CGImageSourceCreateThumbnailAtIndex(src, 0, thumbOpts as CFDictionary)
            }
        }

        guard let cg = cgImage else { return nil }

        // Persist lightweight JPEG thumbnail asynchronously to disk cache
        if let diskUrl, let dest = CGImageDestinationCreateWithURL(diskUrl as CFURL, UTType.jpeg.identifier as CFString, 1, nil) {
            let props: [CFString: Any] = [kCGImageDestinationLossyCompressionQuality: 0.78]
            CGImageDestinationAddImage(dest, cg, props as CFDictionary)
            CGImageDestinationFinalize(dest)
        }
        return NSImage(cgImage: cg, size: NSSize(width: cg.width, height: cg.height))
    }
}

/// Non-blocking SwiftUI thumbnail surface backed by PrezentThumbnailCache.
private struct PrezentAsyncThumbnailView: View {
    let path: String
    let dimForOverlayText: Bool
    @State private var image: NSImage?

    var body: some View {
        Group {
            if let img = image ?? PrezentThumbnailCache.shared.cachedImage(forPath: path) {
                Image(nsImage: img)
                    .resizable()
                    .aspectRatio(contentMode: .fill)
                    .frame(maxWidth: .infinity, minHeight: 74, maxHeight: 74)
                    .clipped()
                    .cornerRadius(4)
                    .overlay(Color.black.opacity(dimForOverlayText ? 0.42 : 0.0).cornerRadius(4))
            } else {
                RoundedRectangle(cornerRadius: 4)
                    .fill(BrandTokens.Surface.surfaceElevated.swiftUIColor.opacity(0.65))
                    .frame(maxWidth: .infinity, minHeight: 74, maxHeight: 74)
                    .overlay(
                        Image(systemName: "photo")
                            .font(.system(size: 16))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor.opacity(0.5))
                    )
            }
        }
        .task(id: path) {
            if image == nil || PrezentThumbnailCache.shared.cachedImage(forPath: path) == nil {
                image = await PrezentThumbnailCache.shared.loadThumbnail(forPath: path)
            }
        }
    }
}

public struct MetalLiveSurfaceView: NSViewRepresentable {
    @ObservedObject var store: EngineStore

    public func makeNSView(context: Context) -> MetalContainerNSView {
        let view = MetalContainerNSView()
        view.onLayerReady = { layer, size in
            Task { @MainActor in
                store.attachMetalLayer(layer, size: size)
            }
        }
        view.onWindowDisplayLinkSource = { hostView in
            Task { @MainActor in
                store.bindDisplayLink(to: hostView)
            }
        }
        return view
    }

    public func updateNSView(_ nsView: MetalContainerNSView, context: Context) {
        // NEVER reconfigure or resize CAMetalLayer on routine SwiftUI state updates (like slide clicks!) —
        // only attach once if not yet bound, using true Retina pixel dimensions!
        if !nsView.hasReportedLayer, let metalLayer = nsView.metalLayer, nsView.bounds.width > 0, nsView.bounds.height > 0 {
            let scale = nsView.window?.backingScaleFactor ?? NSScreen.main?.backingScaleFactor ?? 2.0
            let pixelSize = CGSize(width: max(1, nsView.bounds.width * scale), height: max(1, nsView.bounds.height * scale))
            nsView.hasReportedLayer = true
            nsView.lastReportedPixelSize = pixelSize
            store.attachMetalLayer(metalLayer, size: pixelSize)
        }
    }
}

public final class MetalContainerNSView: NSView {
    public var metalLayer: CAMetalLayer?
    public var onLayerReady: ((CAMetalLayer, CGSize) -> Void)?
    public var onWindowDisplayLinkSource: ((NSView) -> Void)?
    public var hasReportedLayer: Bool = false
    public var lastReportedPixelSize: CGSize = .zero

    public override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        let layer = CAMetalLayer()
        layer.pixelFormat = .bgra8Unorm
        layer.isOpaque = false
        layer.contentsScale = NSScreen.main?.backingScaleFactor ?? 2.0
        self.layer = layer
        self.metalLayer = layer
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) has not been implemented")
    }

    public override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        if window != nil {
            onWindowDisplayLinkSource?(self)
        }
    }

    public override func layout() {
        super.layout()
        guard let metalLayer else { return }
        metalLayer.frame = bounds
        let scale = window?.backingScaleFactor ?? NSScreen.main?.backingScaleFactor ?? 2.0
        metalLayer.contentsScale = scale
        let pixelSize = CGSize(
            width: max(1, round(bounds.width * scale)),
            height: max(1, round(bounds.height * scale))
        )
        if !hasReportedLayer || pixelSize != lastReportedPixelSize {
            hasReportedLayer = true
            lastReportedPixelSize = pixelSize
            onLayerReady?(metalLayer, pixelSize)
        }
    }
}

public struct SchedulePlaylistPanel: View {
    @ObservedObject var store: EngineStore
    let title: String
    @ObservedObject private var dragCoordinator = PrezentDragCoordinator.shared
    @State private var hoveredRowIndex: Int?
    private let rowHeight: CGFloat = 34
    private let listTopPadding: CGFloat = 4

    public var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text(title.uppercased())
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                Spacer()
                Text("\(store.scheduleItems.count)")
                    .font(.system(size: 11, weight: .medium, design: .monospaced))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)

            Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

            GeometryReader { geo in
                ScrollView {
                    // Fixed-geometry VStack + single container DropDelegate + overlay insertion bar:
                    // rows NEVER shift vertically during drag, completely eliminating jumpiness & seam flicker!
                    VStack(spacing: 0) {
                        ForEach(store.scheduleItems) { item in
                            scheduleRow(item)
                                .frame(height: rowHeight)
                                .onDrag {
                                    dragCoordinator.beginDrag(.scheduleRow(index: item.index, itemId: item.itemId))
                                }
                        }

                        // Fixed-height trailing drop hint (opacity-only toggle so layout height never shifts!)
                        HStack(spacing: 5) {
                            Image(systemName: "arrow.down.to.line")
                                .font(.system(size: 10))
                            Text("Drop songs, scriptures, or files here")
                                .font(.system(size: 10.5))
                        }
                        .foregroundColor(dragCoordinator.hoveredScheduleSlot == store.scheduleItems.count
                                         ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                         : BrandTokens.Surface.textMuted.swiftUIColor)
                        .padding(.top, 14)
                        .opacity((store.scheduleItems.isEmpty || dragCoordinator.isScheduleContainerHovered) ? 1.0 : 0.0)
                        .allowsHitTesting(false)

                        Spacer(minLength: 0)
                    }
                    .padding(.vertical, listTopPadding)
                    .frame(maxWidth: .infinity, minHeight: max(geo.size.height, CGFloat(store.scheduleItems.count) * rowHeight + 120), alignment: .top)
                    .contentShape(Rectangle())
                    .overlay(alignment: .top) {
                        if let slot = dragCoordinator.hoveredScheduleSlot {
                            ScheduleDropInsertionBar()
                                .offset(y: listTopPadding + CGFloat(slot) * rowHeight - 3.5)
                        }
                    }
                    .onDrop(
                        of: PrezentDragCoordinator.acceptedDropTypes,
                        delegate: ScheduleListDropDelegate(
                            rowHeight: rowHeight,
                            topPadding: listTopPadding,
                            store: store,
                            coordinator: dragCoordinator
                        )
                    )
                }
            }
            .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
            .overlay(
                RoundedRectangle(cornerRadius: 6)
                    .stroke(
                        dragCoordinator.isScheduleContainerHovered
                            ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.65)
                            : Color.clear,
                        lineWidth: 1.5
                    )
                    .padding(3)
                    .allowsHitTesting(false)
            )
        }
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
    }

    private func scheduleRow(_ item: ScheduleItemModel) -> some View {
        let isSelected = item.itemId == store.selectedItemId
        let isLive = item.itemId == store.liveItemId
        let isHovered = !dragCoordinator.isScheduleContainerHovered && hoveredRowIndex == item.index
        let isDraggedSource: Bool = {
            if case let .scheduleRow(dragIdx, _) = dragCoordinator.activePayload, dragCoordinator.isScheduleContainerHovered {
                return dragIdx == item.index
            }
            return false
        }()

        return HStack(spacing: 7) {
            Image(systemName: "line.3.horizontal")
                .font(.system(size: 10, weight: .semibold))
                .foregroundColor(isHovered ? BrandTokens.Surface.textSecondary.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor.opacity(0.45))
                .frame(width: 12)

            Circle()
                .fill(item.kind == "scripture"
                      ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                      : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .frame(width: 7, height: 7)

            Text(item.title)
                .font(.system(size: 12.5, weight: isSelected ? .semibold : .regular))
                .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                .lineLimit(1)

            Spacer(minLength: 4)

            if isLive {
                Text("LIVE")
                    .font(.system(size: 9, weight: .bold))
                    .padding(.horizontal, 5)
                    .padding(.vertical, 2)
                    .background(BrandTokens.Semantic.tallyLive.swiftUIColor)
                    .foregroundColor(.white)
                    .cornerRadius(3)
            }
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 5)
        .background(
            RoundedRectangle(cornerRadius: 5)
                .fill(
                    isSelected
                        ? BrandTokens.Surface.surfaceElevated.swiftUIColor
                        : (isHovered ? BrandTokens.Surface.surfaceElevated.swiftUIColor.opacity(0.45) : Color.clear)
                )
                .padding(.horizontal, 4)
        )
        .contentShape(Rectangle())
        .opacity(isDraggedSource ? 0.42 : 1.0)
        .onHover { hovering in
            guard !dragCoordinator.isScheduleContainerHovered else { return }
            hoveredRowIndex = hovering ? item.index : (hoveredRowIndex == item.index ? nil : hoveredRowIndex)
        }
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
            Button("Edit in Reflow / Lyric Editor") {
                store.openExistingSongInLyricEditor(itemId: item.itemId)
            }
            Divider()
            Button("Remove from \(store.workspaceMode.scheduleLabel)", role: .destructive) {
                store.removeScheduleItem(at: item.index)
            }
        }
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
            HStack(spacing: 8) {
                Text(headerTitle.uppercased())
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)

                if store.slideDestinationStageOnly {
                    Button(action: { store.slideDestinationStageOnly = false }) {
                        Text("STAGE ONLY")
                            .font(.system(size: 9.5, weight: .bold, design: .monospaced))
                            .padding(.horizontal, 6)
                            .padding(.vertical, 2)
                            .background(BrandTokens.Semantic.tallyLive.swiftUIColor)
                            .foregroundColor(.white)
                            .cornerRadius(4)
                    }
                    .buttonStyle(.plain)
                    .help("Slide Destination is Stage Only (⌘0) — click to restore Audience + Stage")
                }

                Spacer()

                // ProPresenter Slide View Mode Switcher (Grid / Table / Easy)
                HStack(spacing: 2) {
                    ForEach(SlideViewMode.allCases) { mode in
                        let active = store.slideViewMode == mode
                        Button(action: { store.slideViewMode = mode }) {
                            Image(systemName: mode.icon)
                                .font(.system(size: 10.5, weight: .semibold))
                                .frame(width: 24, height: 20)
                                .foregroundColor(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                                .background(active ? BrandTokens.Surface.surfaceCanvas.swiftUIColor : Color.clear)
                                .cornerRadius(4)
                        }
                        .buttonStyle(.plain)
                        .help("\(mode.rawValue) View")
                    }
                }
                .padding(2)
                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                .cornerRadius(5)

                Image(systemName: directFireLive ? "bolt.fill" : "eye.fill")
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(directFireLive
                                     ? BrandTokens.Semantic.tallyLive.swiftUIColor
                                     : BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    .help(directFireLive ? "1-Click Live Mode" : "Click to Preview Mode")
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 7)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)

            Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

            ScrollView {
                switch store.slideViewMode {
                case .grid:
                    LazyVGrid(columns: columns, spacing: 10) {
                        ForEach(slides) { slide in
                            slideCard(slide)
                        }
                    }
                    .padding(12)

                case .table:
                    LazyVStack(spacing: 6) {
                        ForEach(slides) { slide in
                            let isLive = slide.itemId == store.liveItemId && slide.index == store.liveSlideIndex
                            let isPreview = slide.itemId == store.previewItemId && slide.index == store.previewSlideIndex
                            HStack(spacing: 12) {
                                Text(slide.groupLabel)
                                    .font(.system(size: 10, weight: .bold))
                                    .foregroundColor(.white)
                                    .padding(.horizontal, 7)
                                    .padding(.vertical, 3)
                                    .background(colorFromHex(slide.groupColorHex))
                                    .cornerRadius(4)
                                    .frame(width: 78, alignment: .leading)
                                Text(slide.text.replacingOccurrences(of: "\n", with: " / "))
                                    .font(.system(size: 12.5, weight: .medium))
                                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                    .lineLimit(2)
                                Spacer()
                                Text("#\(slide.index + 1)")
                                    .font(.system(size: 10, design: .monospaced))
                                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                            }
                            .padding(.horizontal, 10)
                            .padding(.vertical, 8)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(6)
                            .overlay(
                                RoundedRectangle(cornerRadius: 6)
                                    .stroke(isLive ? BrandTokens.Semantic.tallyLive.swiftUIColor : (isPreview ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Surface.borderSubtle.swiftUIColor), lineWidth: (isLive || isPreview) ? 2 : 1)
                            )
                            .onTapGesture { triggerSlideTap(slide) }
                            .onTapGesture(count: 2) { store.fireSlideLive(itemId: slide.itemId, slideIndex: slide.index) }
                        }
                    }
                    .padding(12)

                case .easy:
                    LazyVStack(spacing: 10) {
                        ForEach(slides) { slide in
                            let isLive = slide.itemId == store.liveItemId && slide.index == store.liveSlideIndex
                            let isPreview = slide.itemId == store.previewItemId && slide.index == store.previewSlideIndex
                            VStack(alignment: .leading, spacing: 6) {
                                HStack {
                                    Text(slide.groupLabel)
                                        .font(.system(size: 10.5, weight: .bold))
                                        .foregroundColor(.white)
                                        .padding(.horizontal, 7)
                                        .padding(.vertical, 2)
                                        .background(colorFromHex(slide.groupColorHex))
                                        .cornerRadius(4)
                                    Spacer()
                                    Text("#\(slide.index + 1)")
                                        .font(.system(size: 10.5, design: .monospaced))
                                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                                }
                                Text(slide.text)
                                    .font(.system(size: 16, weight: .semibold))
                                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                    .frame(maxWidth: .infinity, alignment: .leading)
                            }
                            .padding(12)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(8)
                            .overlay(
                                RoundedRectangle(cornerRadius: 8)
                                    .stroke(isLive ? BrandTokens.Semantic.tallyLive.swiftUIColor : (isPreview ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Surface.borderSubtle.swiftUIColor), lineWidth: (isLive || isPreview) ? 2.5 : 1)
                            )
                            .onTapGesture { triggerSlideTap(slide) }
                        }
                    }
                    .padding(12)
                }
            }
        }
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
    }

    private func triggerSlideTap(_ slide: SlideModel) {
        // Immediate 0 ms click handling (no SwiftUI double-tap disambiguation freeze!)
        let clickCount = NSApp.currentEvent?.clickCount ?? 1
        if directFireLive || clickCount >= 2 {
            store.fireSlideLive(itemId: slide.itemId, slideIndex: slide.index)
        } else {
            store.handleSlideClick(itemId: slide.itemId, slideIndex: slide.index)
        }
    }

    private func slideCard(_ slide: SlideModel) -> some View {
        let isLive = slide.itemId == store.liveItemId && slide.index == store.liveSlideIndex
        let isPreview = slide.itemId == store.previewItemId && slide.index == store.previewSlideIndex

        return VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 4) {
                Text(slide.groupLabel)
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(.white)
                    .padding(.horizontal, 6)
                    .padding(.vertical, 2)
                    .background(colorFromHex(slide.groupColorHex))
                    .cornerRadius(4)
                if !slide.mediaPath.isEmpty {
                    Image(systemName: "photo.fill")
                        .font(.system(size: 9))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        .help("Embedded slide visual / PowerPoint graphic")
                }
                if !slide.notes.isEmpty {
                    Image(systemName: "text.bubble.fill")
                        .font(.system(size: 9))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        .help("Speaker notes: \(slide.notes)")
                }
                Spacer()
                Text("#\(slide.index + 1)")
                    .font(.system(size: 10, design: .monospaced))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
            }
            ZStack {
                if !slide.mediaPath.isEmpty {
                    PrezentAsyncThumbnailView(path: slide.mediaPath, dimForOverlayText: !slide.text.isEmpty)
                }
                if !slide.text.isEmpty {
                    Text(slide.text)
                        .font(.system(size: 12, weight: .medium))
                        .foregroundColor(!slide.mediaPath.isEmpty ? .white : BrandTokens.Surface.textPrimary.swiftUIColor)
                        .multilineTextAlignment(.center)
                        .frame(maxWidth: .infinity, minHeight: 74, alignment: .center)
                        .padding(.horizontal, 6)
                }
            }
        }
        .padding(8)
        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
        .cornerRadius(8)
        .overlay(
            RoundedRectangle(cornerRadius: 8)
                .stroke(
                    isLive ? BrandTokens.Semantic.tallyLive.swiftUIColor :
                    (isPreview ? BrandTokens.Semantic.tallyPreview.swiftUIColor :
                     BrandTokens.Surface.borderSubtle.swiftUIColor),
                    lineWidth: (isLive || isPreview) ? 2.5 : 1
                )
        )
        .onTapGesture { triggerSlideTap(slide) }
        .contextMenu {
            Button("Fire Slide Live") { store.fireSlideLive(itemId: slide.itemId, slideIndex: slide.index) }
            if !store.macros.isEmpty {
                Menu("Add Action (Attach Macro)") {
                    ForEach(store.macros) { macro in
                        Button(macro.name) {
                            store.attachMacroToSlide(itemId: slide.itemId, slideIndex: slide.index, macroId: macro.id)
                        }
                    }
                }
            }
            Divider()
            Button("Edit in Reflow / Lyric Editor") {
                store.openExistingSongInLyricEditor(itemId: slide.itemId)
            }
        }
    }
}

public struct ScriptureDockPanel: View {
    @ObservedObject var store: EngineStore
    @State private var showBibleSettingsPopover = false
    @State private var showBibleOptionsPopover = false
    @State private var pasteRefHint = ""
    @State private var pasteRawText = ""

    private var isRemoteTranslation: Bool {
        guard let meta = store.activeBibleTranslation else { return false }
        return meta.provider != "offline"
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 8) {
                Image(systemName: "book.closed.fill")
                    .font(.system(size: 13))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)

                Picker("", selection: $store.scriptureTranslation) {
                    if store.bibleTranslations.isEmpty {
                        Text("BSB (CC0)").tag("BSB")
                        Text("ESV · ESV API").tag("ESV")
                        Text("NIV · API.Bible").tag("NIV")
                        Text("NLT · Tyndale").tag("NLT")
                        Text("NASB · API.Bible").tag("NASB")
                        Text("WEB (PD)").tag("WEB")
                        Text("KJV · API.Bible").tag("KJV")
                    } else {
                        ForEach(store.bibleTranslations) { bible in
                            Text(bible.pickerLabel).tag(bible.abbreviation)
                        }
                    }
                }
                .labelsHidden()
                .frame(width: 142)
                .onChange(of: store.scriptureTranslation) { _, _ in store.lookupScripture() }

                TextField("Reference (jn 3:16-17) or keyword…", text: $store.scriptureQuery)
                    .textFieldStyle(.roundedBorder)
                    .onChange(of: store.scriptureQuery) { _, _ in store.lookupScripture() }
                    .onSubmit {
                        if !store.scripturePreviewRef.isEmpty {
                            store.addScriptureToSchedule()
                        } else if isRemoteTranslation {
                            store.fetchSelectedOnlineScripture()
                        }
                    }

                if store.scriptureFetchInProgress {
                    ProgressView()
                        .controlSize(.small)
                } else if isRemoteTranslation {
                    BoothIconButton(
                        systemImage: "arrow.down.circle.fill",
                        tooltip: "Fetch \(store.scriptureTranslation) online & cache locally",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor
                    ) {
                        store.fetchSelectedOnlineScripture()
                    }
                }

                BoothIconButton(
                    systemImage: "plus.circle.fill",
                    label: "Add",
                    tooltip: "Add Scripture to \(store.workspaceMode.scheduleLabel)",
                    tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor,
                    isProminent: true,
                    disabled: store.scripturePreviewRef.isEmpty
                ) {
                    store.addScriptureToSchedule()
                }

                BoothIconButton(
                    systemImage: "slider.horizontal.3",
                    tooltip: "Bible Display Options (Verse Numbers, Break on Verse, Reference, Parallel Translation)"
                ) {
                    showBibleOptionsPopover = true
                }
                .popover(isPresented: $showBibleOptionsPopover, arrowEdge: .top) {
                    VStack(alignment: .leading, spacing: 10) {
                        Label("Bible Options", systemImage: "book.closed.fill")
                            .font(.system(size: 12, weight: .bold))
                            .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)

                        Toggle("Show Verse Numbers", isOn: $store.bibleShowVerseNumbers)
                            .toggleStyle(.switch)
                            .font(.system(size: 11.5))

                        Toggle("Break on New Verse", isOn: $store.bibleBreakOnNewVerse)
                            .toggleStyle(.switch)
                            .font(.system(size: 11.5))

                        HStack {
                            Text("Reference Location").font(.system(size: 11.5))
                            Spacer()
                            Picker("", selection: $store.bibleReferenceMode) {
                                Text("Before Each Slide").tag("before_each")
                                Text("After Each Slide").tag("each")
                                Text("After Passage").tag("last")
                                Text("None").tag("none")
                            }
                            .labelsHidden()
                            .frame(width: 135)
                        }

                        Toggle("Show Complete Passage Reference", isOn: $store.bibleShowCompletePassage)
                            .toggleStyle(.switch)
                            .font(.system(size: 11.5))

                        Toggle("Abbreviate Book Names (e.g. Jn 3:16)", isOn: $store.bibleAbbreviateBookNames)
                            .toggleStyle(.switch)
                            .font(.system(size: 11.5))

                        Toggle("Show Reference Only (Hide Text)", isOn: $store.bibleShowReferenceOnly)
                            .toggleStyle(.switch)
                            .font(.system(size: 11.5))

                        HStack {
                            Text("Min Font Before Break").font(.system(size: 11.5))
                            Spacer()
                            Stepper("\(store.bibleMinFontSize) pt", value: $store.bibleMinFontSize, in: 18...72, step: 2)
                                .font(.system(size: 11, design: .monospaced))
                        }

                        Divider()

                        HStack {
                            Text("Parallel Translation (+)").font(.system(size: 11.5))
                            Spacer()
                            Picker("", selection: $store.bibleParallelTranslation) {
                                Text("Off").tag("")
                                Text("BSB").tag("BSB")
                                Text("ESV").tag("ESV")
                                Text("NIV").tag("NIV")
                                Text("NLT").tag("NLT")
                                Text("NASB").tag("NASB")
                                Text("KJV").tag("KJV")
                            }
                            .labelsHidden()
                            .frame(width: 90)
                        }
                    }
                    .padding(14)
                    .frame(width: 330)
                }

                BoothIconButton(
                    systemImage: "key.fill",
                    tooltip: "Bible API Keys (ESV / NIV / NLT / NASB), Smart Paste & Offline Import",
                    tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor
                ) {
                    pasteRefHint = store.scriptureQuery
                    showBibleSettingsPopover = true
                }
                .popover(isPresented: $showBibleSettingsPopover, arrowEdge: .top) {
                    VStack(alignment: .leading, spacing: 10) {
                        HStack {
                            Label("Bible Translations (ESV · NIV · NLT · NASB)", systemImage: "key.fill")
                                .font(.system(size: 12, weight: .bold))
                                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            Spacer()
                            Button("Import USFM/OSIS…") {
                                showBibleSettingsPopover = false
                                let panel = NSOpenPanel()
                                panel.canChooseFiles = true
                                panel.canChooseDirectories = true
                                panel.prompt = "Import USFM / OSIS / Zefania"
                                if panel.runModal() == .OK, let url = panel.url {
                                    store.importBibleFile(path: url.path)
                                }
                            }
                            .buttonStyle(.bordered)
                            .controlSize(.small)
                        }

                        Text("Official BYOK API keys are stored locally and cache every fetched passage in SQLite for instant offline Sundays.")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)

                        VStack(alignment: .leading, spacing: 6) {
                            HStack {
                                Text("ESV Key (Crossway)")
                                    .font(.system(size: 11, weight: .semibold))
                                    .frame(width: 145, alignment: .leading)
                                SecureField("api.esv.org Token", text: $store.esvApiKey)
                                    .textFieldStyle(.roundedBorder)
                                    .font(.system(size: 11))
                            }
                            HStack {
                                Text("NIV & NASB (API.Bible)")
                                    .font(.system(size: 11, weight: .semibold))
                                    .frame(width: 145, alignment: .leading)
                                SecureField("rest.api.bible api-key", text: $store.apiBibleKey)
                                    .textFieldStyle(.roundedBorder)
                                    .font(.system(size: 11))
                            }
                            HStack {
                                Text("NLT Key (Tyndale)")
                                    .font(.system(size: 11, weight: .semibold))
                                    .frame(width: 145, alignment: .leading)
                                SecureField("Optional (defaults to TEST)", text: $store.nltApiKey)
                                    .textFieldStyle(.roundedBorder)
                                    .font(.system(size: 11))
                            }
                        }

                        Divider()

                        Text("SMART SCRIPTURE PASTE → \(store.scriptureTranslation)")
                            .font(.system(size: 10.5, weight: .bold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)

                        TextField("Reference (e.g. John 3:16-17)", text: $pasteRefHint)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(size: 11))

                        TextEditor(text: $pasteRawText)
                            .font(.system(size: 11))
                            .frame(height: 82)
                            .overlay(RoundedRectangle(cornerRadius: 5).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))

                        HStack {
                            Button("Paste Clipboard") {
                                if let s = NSPasteboard.general.string(forType: .string) {
                                    pasteRawText = s
                                }
                            }
                            .buttonStyle(.bordered)
                            .controlSize(.small)

                            Spacer()

                            Button("Cache in \(store.scriptureTranslation) & Preview") {
                                if store.ingestScripturePaste(
                                    abbrev: store.scriptureTranslation,
                                    referenceHint: pasteRefHint,
                                    rawText: pasteRawText
                                ) {
                                    pasteRawText = ""
                                    showBibleSettingsPopover = false
                                }
                            }
                            .buttonStyle(.borderedProminent)
                            .tint(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            .controlSize(.small)
                            .disabled(pasteRawText.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                        }
                    }
                    .padding(14)
                    .frame(width: 440)
                }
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
                                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                    .lineLimit(2)
                            }
                            .frame(width: 240, alignment: .leading)
                            .padding(7)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(6)
                            .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                            .onTapGesture { store.addScriptureToSchedule(query: hit.reference) }
                            .onDrag {
                                PrezentDragCoordinator.shared.beginDrag(.scripture(abbrev: hit.bibleAbbrev, query: hit.reference))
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
                                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        }
                    }
                    Text(store.scripturePreviewText)
                        .font(.system(size: 12))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        .lineLimit(3)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(8)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(6)
                .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                .onDrag {
                    PrezentDragCoordinator.shared.beginDrag(.scripture(abbrev: store.scriptureTranslation, query: store.scriptureQuery))
                }
            }
        }
        .padding(10)
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
    }
}

public struct SongsResourcePanel: View {
    @ObservedObject var store: EngineStore

    public var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 8) {
                Image(systemName: "magnifyingglass")
                    .font(.system(size: 12))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                TextField("Search songs, lyrics, authors…", text: $store.librarySearchQuery)
                    .textFieldStyle(.roundedBorder)
                    .onChange(of: store.librarySearchQuery) { _, _ in store.refreshLibrary() }
                BoothIconButton(
                    systemImage: "globe",
                    label: "URL",
                    tooltip: "Import Song Lyrics from Public Website URL",
                    tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                    isProminent: true
                ) {
                    store.openLyricEditor()
                }
                BoothIconButton(
                    systemImage: "square.and.arrow.down",
                    tooltip: "Import ProPresenter / EasyWorship Library"
                ) {
                    store.showOnboarding = true
                }
            }
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 8) {
                    ForEach(store.libraryItems) { item in
                        VStack(alignment: .leading, spacing: 3) {
                            HStack {
                                Text(item.title)
                                    .font(.system(size: 12, weight: .semibold))
                                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                Spacer()
                                Text(item.sourceOrigin.uppercased())
                                    .font(.system(size: 9, weight: .bold))
                                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            }
                            Text(item.author.isEmpty ? item.libraryName : item.author)
                                .font(.system(size: 11))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        }
                        .frame(width: 210, alignment: .leading)
                        .padding(8)
                        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                        .cornerRadius(6)
                        .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                        .onTapGesture { store.addLibraryItemToSchedule(item.id) }
                        .onDrag { PrezentDragCoordinator.shared.beginDrag(.libraryItem(itemId: item.id)) }
                        .contextMenu {
                            Button("Add to \(store.workspaceMode.scheduleLabel)") {
                                store.addLibraryItemToSchedule(item.id)
                            }
                            Button("Open in Lyric Editor") {
                                store.openExistingSongInLyricEditor(itemId: item.id)
                            }
                        }
                    }
                }
            }
        }
        .padding(10)
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
    }
}

public struct MediaResourcePanel: View {
    @ObservedObject var store: EngineStore
    @ObservedObject private var dragCoordinator = PrezentDragCoordinator.shared

    public var body: some View {
        HStack(spacing: 12) {
            BoothIconButton(
                systemImage: "film",
                label: "Choose Media…",
                tooltip: "Choose 4K/8K Motion Loop, ProRes, HAP, RAW or High-Res Image (or drop files from Finder)",
                tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                isProminent: true
            ) {
                let panel = NSOpenPanel()
                var types: [UTType] = [.movie, .mpeg4Movie, .quickTimeMovie, .image, .png, .jpeg, .tiff, .heic, .rawImage]
                if let hap = UTType(filenameExtension: "hap") { types.append(hap) }
                panel.allowedContentTypes = types
                panel.prompt = "Set Live Background"
                if panel.runModal() == .OK, let url = panel.url {
                    store.setActiveMediaBackground(url.path)
                }
            }

            if store.isMediaBusy {
                HStack(spacing: 6) {
                    ProgressView().controlSize(.small)
                    Text("Streaming large media…")
                        .font(.system(size: 11, weight: .medium))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                }
            }

            if !store.activeMediaPath.isEmpty {
                VStack(alignment: .leading, spacing: 2) {
                    Text("Active: \(URL(fileURLWithPath: store.activeMediaPath).lastPathComponent)")
                        .font(.system(size: 12, weight: .medium))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        .lineLimit(1)
                    HStack(spacing: 6) {
                        if !store.activeMediaFileSizeText.isEmpty {
                            Text(store.activeMediaFileSizeText)
                                .font(.system(size: 10, weight: .semibold, design: .monospaced))
                                .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        }
                        if store.playbackTelemetry.videoWidth > 0 && store.playbackTelemetry.videoHeight > 0 {
                            Text("\(store.playbackTelemetry.videoWidth)×\(store.playbackTelemetry.videoHeight) · \(store.playbackTelemetry.pixelFormat)")
                                .font(.system(size: 10, design: .monospaced))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        }
                    }
                }
                BoothIconButton(systemImage: "xmark.circle", label: "Clear", tooltip: "Clear Media Layer (F3)") {
                    store.clearMediaLayer()
                }
            } else {
                Text("Drop 4K/8K .mp4/.mov/.hap videos or giant images from Finder right here (zero-copy streaming).")
                    .font(.system(size: 12))
                    .foregroundColor(dragCoordinator.isMediaTargetHovered
                                     ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                     : BrandTokens.Surface.textSecondary.swiftUIColor)
            }
            Spacer()
        }
        .padding(12)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(
            dragCoordinator.isMediaTargetHovered
                ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.12)
                : BrandTokens.Surface.surfacePanel.swiftUIColor
        )
        .overlay(
            RoundedRectangle(cornerRadius: 6)
                .stroke(
                    dragCoordinator.isMediaTargetHovered ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : Color.clear,
                    lineWidth: 2
                )
                .padding(4)
        )
        .onDrop(
            of: [.fileURL, .plainText],
            delegate: MediaFileDropDelegate(store: store, coordinator: dragCoordinator, isMonitor: false)
        )
    }
}

public struct ClearControlStrip: View {
    @ObservedObject var store: EngineStore

    public var body: some View {
        HStack(spacing: 4) {
            BoothIconButton(
                systemImage: "xmark.circle.fill",
                label: "Clear",
                tooltip: "Clear All Layers (F1)",
                tint: BrandTokens.Semantic.tallyLive.swiftUIColor,
                isProminent: true
            ) {
                store.clearAllLayers()
            }

            BoothIconButton(systemImage: "text.aligncenter", tooltip: "Clear Slide Layer (F2)") {
                store.clearSlideLayer()
            }

            BoothIconButton(systemImage: "photo", tooltip: "Clear Media / Video Input (F3)") {
                store.clearMediaLayer()
            }

            BoothIconButton(systemImage: "pin.slash", tooltip: "Clear Props (F4)") {
                store.clearPropsLayer()
            }

            BoothIconButton(systemImage: "speaker.slash", tooltip: "Clear Audio (F5)") {
                store.clearAudioLayer()
            }

            BoothIconButton(systemImage: "bell.slash", tooltip: "Clear Message (F6)") {
                store.clearMessageLayer()
            }

            BoothIconButton(systemImage: "megaphone", tooltip: "Clear Announcements (F7)") {
                store.clearAnnouncementsLayer()
            }

            BoothIconButton(
                systemImage: "moon.fill",
                tooltip: store.isBlackout ? "Disable Blackout" : "Blackout Screen",
                tint: BrandTokens.Semantic.tallyLive.swiftUIColor,
                isActive: store.isBlackout
            ) {
                store.toggleBlackout()
            }

            BoothIconButton(
                systemImage: "sparkles",
                tooltip: store.isLogoActive ? "Hide Logo" : "Clear to Logo",
                tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                isActive: store.isLogoActive
            ) {
                if store.isLogoActive { store.toggleLogo() } else { store.clearToLogo() }
            }

            Spacer()

            BoothIconButton(
                systemImage: store.isAudienceOutputOpen ? "tv.slash.fill" : "tv.fill",
                tooltip: store.isAudienceOutputOpen ? "Disable Audience Output (⌘1)" : "Enable Audience Output (⌘1)",
                tint: store.isAudienceOutputOpen
                    ? BrandTokens.Semantic.tallyLive.swiftUIColor
                    : BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                isActive: store.isAudienceOutputOpen
            ) {
                store.toggleAudienceOutput()
            }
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
