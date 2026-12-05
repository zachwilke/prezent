import AppKit
import SwiftUI
import WebKit

private struct SongSelectWebView: NSViewRepresentable {
    let url: URL
    let onDownloadedFile: (URL) -> Void
    @Binding var triggerReload: Bool

    final class Coordinator: NSObject, WKNavigationDelegate, WKDownloadDelegate {
        let onDownloadedFile: (URL) -> Void
        private var pendingDest: URL?

        init(onDownloadedFile: @escaping (URL) -> Void) {
            self.onDownloadedFile = onDownloadedFile
        }

        func webView(_ webView: WKWebView, decidePolicyFor navigationResponse: WKNavigationResponse,
                     decisionHandler: @escaping (WKNavigationResponsePolicy) -> Void) {
            if !navigationResponse.canShowMIMEType {
                decisionHandler(.download)
                return
            }
            if let fname = navigationResponse.response.suggestedFilename?.lowercased(),
               fname.hasSuffix(".txt") || fname.hasSuffix(".usr") || fname.hasSuffix(".cho") || fname.hasSuffix(".xml") {
                decisionHandler(.download)
                return
            }
            decisionHandler(.allow)
        }

        func webView(_ webView: WKWebView, navigationResponse: WKNavigationResponse, didBecome download: WKDownload) {
            download.delegate = self
        }

        func download(_ download: WKDownload, decideDestinationUsing response: URLResponse,
                      suggestedFilename: String, completionHandler: @escaping (URL?) -> Void) {
            let dest = FileManager.default.temporaryDirectory
                .appendingPathComponent("PrezentSongSelect_\(UUID().uuidString)_\(suggestedFilename)")
            pendingDest = dest
            completionHandler(dest)
        }

        func downloadDidFinish(_ download: WKDownload) {
            if let dest = pendingDest {
                DispatchQueue.main.async {
                    self.onDownloadedFile(dest)
                }
            }
        }
    }

    func makeCoordinator() -> Coordinator {
        Coordinator(onDownloadedFile: onDownloadedFile)
    }

    func makeNSView(context: Context) -> WKWebView {
        let config = WKWebViewConfiguration()
        config.websiteDataStore = .default() // Persists the church's SongSelect login across Sundays!
        let wv = WKWebView(frame: .zero, configuration: config)
        wv.navigationDelegate = context.coordinator
        wv.load(URLRequest(url: url))
        return wv
    }

    func updateNSView(_ nsView: WKWebView, context: Context) {
        if triggerReload {
            nsView.reload()
            DispatchQueue.main.async { triggerReload = false }
        }
    }
}

public struct SongSelectPanel: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    @State private var activeTab: String
    @State private var reloadWeb: Bool = false
    @State private var searchProvider: String = "lrclib"
    @State private var searchQuery: String = "Goodness of God"
    @State private var selectedHit: OnlineSongHitModel?
    @State private var ccliManualInput: String = ""
    @State private var hymnalFilter: String = ""
    @State private var smartPasteText: String = ""

    public init(store: EngineStore, initialTab: String = "SongSelect") {
        self.store = store
        self._activeTab = State(initialValue: initialTab)
    }

    public var body: some View {
        VStack(spacing: 0) {
            // Header Bar with Luminous Prism Brand Mark & Compact Icon Tabs
            HStack(spacing: 12) {
                PrezentPrismMark(size: 24)
                Text("Songs")
                    .font(.system(size: 15, weight: .bold))
                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)

                Spacer()

                HStack(spacing: 2) {
                    songTabPill(id: "SongSelect", title: "SongSelect", icon: "globe")
                    songTabPill(id: "OnlineSearch", title: "Search", icon: "magnifyingglass")
                    songTabPill(id: "Hymnal", title: "Hymnal", icon: "book.fill")
                    songTabPill(id: "SmartPaste", title: "Paste", icon: "doc.on.clipboard")
                }
                .padding(3)
                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
                .cornerRadius(8)
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))

                Spacer()

                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            // Live Smart Clipboard Auto-Capture Banner (fires instantly when Copy is clicked on SongSelect!)
            if let detected = store.detectedClipboardSong {
                HStack(spacing: 10) {
                    Image(systemName: "sparkles")
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    VStack(alignment: .leading, spacing: 1) {
                        Text("\(detected.formatKind): \"\(detected.title)\"")
                            .font(.system(size: 12, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text("\(detected.estimatedSlides) slides\(detected.ccliNumber.isEmpty ? "" : " • CCLI #\(detected.ccliNumber)")\(detected.author.isEmpty ? "" : " • \(detected.author)")")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    BoothIconButton(
                        systemImage: "plus.circle.fill",
                        label: "Import",
                        tooltip: "Import & Add to Schedule",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true
                    ) {
                        store.importSmartPaste(store.detectedClipboardRaw, addToSchedule: true)
                    }

                    BoothIconButton(systemImage: "tray.and.arrow.down", tooltip: "Import to Library Only") {
                        store.importSmartPaste(store.detectedClipboardRaw, addToSchedule: false)
                    }

                    BoothIconButton(systemImage: "xmark", tooltip: "Dismiss") {
                        store.dismissDetectedClipboardSong()
                    }
                }
                .padding(.horizontal, 14)
                .padding(.vertical, 8)
                .background(BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.14))
            }

            Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

            Group {
                switch activeTab {
                case "SongSelect":
                    songSelectBrowserView
                case "OnlineSearch":
                    onlineSearchView
                case "Hymnal":
                    offlineHymnalView
                default:
                    smartPasteView
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)

            if !store.statusBanner.isEmpty {
                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)
                HStack {
                    Text(store.statusBanner)
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    Spacer()
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 6)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
            }
        }
        .frame(minWidth: 940, minHeight: 660)
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
        .task {
            // One poll loop per appearance of the panel. The old `Timer.publish` stored property
            // was re-created (and re-subscribed) every time the view struct was rebuilt.
            while !Task.isCancelled {
                store.pollClipboardForSongSelect()
                try? await Task.sleep(nanoseconds: 800_000_000)
            }
        }
    }

    private var songSelectBrowserView: some View {
        VStack(spacing: 0) {
            HStack(spacing: 8) {
                Text("Sign in with your church's SongSelect account. Click Copy Lyrics or Download (.txt / .usr / .cho) — Prezent auto-imports title, verses, authors & CCLI # in 1 click.")
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                Spacer()
                Button("Reload") { reloadWeb = true }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 6)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)

            SongSelectWebView(
                url: URL(string: "https://songselect.ccli.com")!,
                onDownloadedFile: { fileUrl in
                    store.importEcosystemFile(path: fileUrl.path)
                },
                triggerReload: $reloadWeb
            )
        }
    }

    private var onlineSearchView: some View {
        VStack(spacing: 0) {
            HStack(spacing: 8) {
                Picker("Source", selection: $searchProvider) {
                    Text("LRCLIB (Contemporary + Hymns)").tag("lrclib")
                    Text("Hymnary.org (By Scripture Ref)").tag("hymnary")
                }
                .labelsHidden()
                .frame(width: 230)

                TextField(searchProvider == "lrclib" ? "Search song or artist (e.g. Goodness of God)…" : "Search scripture ref (e.g. John 3:16)…", text: $searchQuery)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit { store.searchOnlineSongs(provider: searchProvider, query: searchQuery) }

                Button(store.onlineSearchLoading ? "Searching…" : "Search") {
                    store.searchOnlineSongs(provider: searchProvider, query: searchQuery)
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .disabled(store.onlineSearchLoading)
            }
            .padding(12)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)

            HSplitView {
                List(store.onlineSongHits, selection: $selectedHit) { hit in
                    VStack(alignment: .leading, spacing: 2) {
                        Text(hit.title)
                            .font(.system(size: 12.5, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text("\(hit.author.isEmpty ? "Unknown Artist" : hit.author) • \(hit.provider.uppercased())")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    .padding(.vertical, 3)
                    .tag(hit)
                }
                .frame(minWidth: 310, maxWidth: 380)

                VStack(alignment: .leading, spacing: 10) {
                    if let hit = selectedHit {
                        HStack {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(hit.title)
                                    .font(.system(size: 16, weight: .bold))
                                Text(hit.author)
                                    .font(.system(size: 12))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            }
                            Spacer()
                            TextField("Optional CCLI #", text: $ccliManualInput)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 130)
                        }

                        ScrollView {
                            Text(hit.previewLyrics)
                                .font(.system(size: 13))
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .padding(10)
                        }
                        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                        .cornerRadius(6)

                        HStack {
                            Text(hit.isPublicDomain ? "Public Domain" : "Reminder: Projecting copyrighted lyrics requires your church's active CCLI license.")
                                .font(.system(size: 10.5))
                                .foregroundColor(hit.isPublicDomain ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            Spacer()
                            BoothIconButton(systemImage: "pencil", label: "Edit", tooltip: "Edit in Lyric Editor") {
                                dismiss()
                                store.openLyricEditor(
                                    title: hit.title,
                                    author: hit.author,
                                    ccli: ccliManualInput.isEmpty ? hit.ccliNumber : ccliManualInput,
                                    copyright: hit.copyright,
                                    sourceOrigin: hit.provider,
                                    lyrics: hit.previewLyrics
                                )
                            }
                            BoothIconButton(systemImage: "tray.and.arrow.down", tooltip: "Import to Library") {
                                store.importOnlineSongHit(hit, ccliOverride: ccliManualInput, addToSchedule: false)
                            }
                            BoothIconButton(
                                systemImage: "plus.circle.fill",
                                label: "Add",
                                tooltip: "Import & Add to Schedule",
                                tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                                isProminent: true
                            ) {
                                store.importOnlineSongHit(hit, ccliOverride: ccliManualInput, addToSchedule: true)
                            }
                        }
                    } else {
                        Text("Search LRCLIB or Hymnary.org above and select a song to preview lyrics and import cleanly formatted slides.")
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .frame(maxWidth: .infinity, maxHeight: .infinity)
                    }
                }
                .padding(14)
            }
        }
    }

    private var offlineHymnalView: some View {
        let hymns = store.libraryItems.filter {
            $0.sourceOrigin == "public_domain" &&
            (hymnalFilter.isEmpty ||
             $0.title.localizedCaseInsensitiveContains(hymnalFilter) ||
             $0.author.localizedCaseInsensitiveContains(hymnalFilter))
        }
        return VStack(spacing: 10) {
            HStack(spacing: 8) {
                Image(systemName: "magnifyingglass")
                    .font(.system(size: 12))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                TextField("Filter Public-Domain Hymnal…", text: $hymnalFilter)
                    .textFieldStyle(.roundedBorder)
                if hymns.isEmpty {
                    BoothIconButton(
                        systemImage: "arrow.down.circle.fill",
                        label: "Install Hymnal",
                        tooltip: "Add the built-in public-domain hymnal (about 275 hymns) to the offline library",
                        tint: BrandTokens.Semantic.tallyPreview.swiftUIColor,
                        isProminent: true
                    ) {
                        store.seedPublicDomainHymnal()
                    }
                } else {
                    BoothIconButton(
                        systemImage: "arrow.clockwise",
                        tooltip: "Add any built-in public-domain hymns that are missing (\(hymns.count) loaded)"
                    ) {
                        store.seedPublicDomainHymnal()
                    }
                }
            }
            .padding([.horizontal, .top], 12)

            List(hymns) { item in
                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(item.title)
                            .font(.system(size: 13, weight: .semibold))
                        Text(item.author)
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    BoothIconButton(
                        systemImage: "pencil",
                        tooltip: "Open in Lyric Editor"
                    ) {
                        dismiss()
                        store.openExistingSongInLyricEditor(itemId: item.id)
                    }
                    BoothIconButton(
                        systemImage: "plus.circle.fill",
                        tooltip: "Add to Schedule",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true
                    ) {
                        store.addLibraryItemToSchedule(item.id)
                    }
                }
                .padding(.vertical, 3)
            }
        }
    }

    private func songTabPill(id: String, title: String, icon: String) -> some View {
        let active = activeTab == id
        return Button(action: { activeTab = id }) {
            HStack(spacing: 5) {
                Image(systemName: icon)
                    .font(.system(size: 10.5, weight: .semibold))
                Text(title)
                    .font(.system(size: 11.5, weight: active ? .bold : .medium))
            }
            .foregroundColor(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textSecondary.swiftUIColor)
            .padding(.horizontal, 11)
            .padding(.vertical, 4)
            .background(active ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
            .cornerRadius(6)
        }
        .buttonStyle(.plain)
    }

    private var smartPasteView: some View {
        let preview = store.inspectSmartPaste(smartPasteText)
        return VStack(alignment: .leading, spacing: 10) {
            Text("Paste lyrics copied from CCLI SongSelect, ChordPro, OpenLyrics, or Planning Center:")
                .font(.system(size: 12, weight: .semibold))

            TextEditor(text: $smartPasteText)
                .font(.system(size: 12, design: .monospaced))
                .padding(6)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(6)
                .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))

            HStack {
                if preview.detected {
                    Text("Detected \(preview.formatKind): \"\(preview.title)\" • \(preview.estimatedSlides) slides\(preview.ccliNumber.isEmpty ? "" : " • CCLI #\(preview.ccliNumber)")")
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                } else {
                    Text("Waiting for lyrics…")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                }
                Spacer()
                Button("Paste from Clipboard") {
                    if let s = NSPasteboard.general.string(forType: .string) { smartPasteText = s }
                }
                .buttonStyle(.bordered)
                Button("Import & Add to Schedule") {
                    store.importSmartPaste(smartPasteText, addToSchedule: true)
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .disabled(!preview.detected)
            }
        }
        .padding(14)
    }
}
