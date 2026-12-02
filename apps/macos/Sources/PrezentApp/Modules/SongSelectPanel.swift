import AppKit
import Combine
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
    private let clipboardTimer = Timer.publish(every: 0.8, on: .main, in: .common).autoconnect()

    public init(store: EngineStore, initialTab: String = "SongSelect") {
        self.store = store
        self._activeTab = State(initialValue: initialTab)
    }

    public var body: some View {
        VStack(spacing: 0) {
            // Header Bar
            HStack(spacing: 12) {
                Image(systemName: "music.note.list")
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                Text("SongSelect & Online Lyrics Drop-In")
                    .font(.system(size: 15, weight: .bold))
                    .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)

                Spacer()

                Picker("Provider", selection: $activeTab) {
                    Text("SongSelect Browser").tag("SongSelect")
                    Text("Instant Search (LRCLIB / Hymnary)").tag("OnlineSearch")
                    Text("Offline PD Hymnal").tag("Hymnal")
                    Text("Smart Paste").tag("SmartPaste")
                }
                .pickerStyle(.segmented)
                .frame(width: 520)

                Spacer()

                Button("Done") { dismiss() }
                    .buttonStyle(.bordered)
            }
            .padding(12)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

            // Live Smart Clipboard Auto-Capture Banner (fires instantly when Copy is clicked on SongSelect!)
            if let detected = store.detectedClipboardSong {
                HStack(spacing: 10) {
                    Image(systemName: "sparkles")
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    VStack(alignment: .leading, spacing: 1) {
                        Text("\(detected.formatKind) Detected on Clipboard: \"\(detected.title)\"")
                            .font(.system(size: 12, weight: .bold))
                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        Text("\(detected.estimatedSlides) slide(s)\(detected.ccliNumber.isEmpty ? "" : " • CCLI #\(detected.ccliNumber)")\(detected.author.isEmpty ? "" : " • \(detected.author)")")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    Button("Import & Add to Schedule") {
                        store.importSmartPaste(store.detectedClipboardRaw, addToSchedule: true)
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    .controlSize(.small)

                    Button("Library Only") {
                        store.importSmartPaste(store.detectedClipboardRaw, addToSchedule: false)
                    }
                    .buttonStyle(.bordered)
                    .controlSize(.small)

                    Button(action: { store.dismissDetectedClipboardSong() }) {
                        Image(systemName: "xmark")
                    }
                    .buttonStyle(.plain)
                }
                .padding(.horizontal, 14)
                .padding(.vertical, 8)
                .background(BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.14))
            }

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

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
                Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)
                HStack {
                    Text(store.statusBanner)
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    Spacer()
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 6)
                .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
            }
        }
        .frame(minWidth: 940, minHeight: 660)
        .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
        .onReceive(clipboardTimer) { _ in
            store.pollClipboardForSongSelect()
        }
    }

    private var songSelectBrowserView: some View {
        VStack(spacing: 0) {
            HStack(spacing: 8) {
                Text("Sign in with your church's SongSelect account. Click Copy Lyrics or Download (.txt / .usr / .cho) — Prezent auto-imports title, verses, authors & CCLI # in 1 click.")
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                Spacer()
                Button("Reload") { reloadWeb = true }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 6)
            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)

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
            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)

            HSplitView {
                List(store.onlineSongHits, selection: $selectedHit) { hit in
                    VStack(alignment: .leading, spacing: 2) {
                        Text(hit.title)
                            .font(.system(size: 12.5, weight: .semibold))
                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        Text("\(hit.author.isEmpty ? "Unknown Artist" : hit.author) • \(hit.provider.uppercased())")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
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
                                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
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
                        .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
                        .cornerRadius(6)

                        HStack {
                            Text(hit.isPublicDomain ? "Public Domain" : "Reminder: Projecting copyrighted lyrics requires your church's active CCLI license.")
                                .font(.system(size: 10.5))
                                .foregroundColor(hit.isPublicDomain ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            Spacer()
                            Button("Edit in Lyric Editor") {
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
                            .buttonStyle(.bordered)
                            Button("Import to Library") {
                                store.importOnlineSongHit(hit, ccliOverride: ccliManualInput, addToSchedule: false)
                            }
                            .buttonStyle(.bordered)
                            Button("Import & Add to Schedule") {
                                store.importOnlineSongHit(hit, ccliOverride: ccliManualInput, addToSchedule: true)
                            }
                            .buttonStyle(.borderedProminent)
                            .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        }
                    } else {
                        Text("Search LRCLIB or Hymnary.org above and select a song to preview lyrics and import cleanly formatted slides.")
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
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
                TextField("Filter offline Public-Domain Hymnal…", text: $hymnalFilter)
                    .textFieldStyle(.roundedBorder)
                Button("Load Built-In Hymnal Pack (25 Classic Hymns)") {
                    store.seedPublicDomainHymnal()
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.Semantic.tallyPreview.swiftUIColor)
            }
            .padding([.horizontal, .top], 12)

            List(hymns) { item in
                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(item.title)
                            .font(.system(size: 13, weight: .semibold))
                        Text("\(item.author) • 100% Public Domain (Offline FTS5)")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    Button("Add to Schedule") {
                        store.addLibraryItemToSchedule(item.id)
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    .controlSize(.small)
                }
                .padding(.vertical, 3)
            }
        }
    }

    private var smartPasteView: some View {
        let preview = store.inspectSmartPaste(smartPasteText)
        return VStack(alignment: .leading, spacing: 10) {
            Text("Paste lyrics copied from CCLI SongSelect, ChordPro, OpenLyrics, or Planning Center:")
                .font(.system(size: 12, weight: .semibold))

            TextEditor(text: $smartPasteText)
                .font(.system(size: 12, design: .monospaced))
                .padding(6)
                .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
                .cornerRadius(6)
                .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))

            HStack {
                if preview.detected {
                    Text("Detected \(preview.formatKind): \"\(preview.title)\" • \(preview.estimatedSlides) slides\(preview.ccliNumber.isEmpty ? "" : " • CCLI #\(preview.ccliNumber)")")
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                } else {
                    Text("Waiting for lyrics…")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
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
