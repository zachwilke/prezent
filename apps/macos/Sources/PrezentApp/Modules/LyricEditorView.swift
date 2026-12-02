import AppKit
import CPrezentCore
import SwiftUI
import UniformTypeIdentifiers

private struct EditorSlidePreviewItem: Identifiable {
    let id: Int
    let label: String
    let colorHex: String
    let text: String
    let lineCount: Int
}

public struct LyricEditorView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    private var previewSlides: [EditorSlidePreviewItem] {
        parsePreviewSlides(from: store.editorLyrics, maxLines: max(1, store.editorMaxLinesPerSlide))
    }

    private var wordCount: Int {
        store.editorLyrics.split { $0.isWhitespace || $0.isNewline }.count
    }

    public var body: some View {
        VStack(spacing: 0) {
            // Top Header with Luminous Prism Brand Mark
            HStack(spacing: 10) {
                PrezentPrismMark(size: 24)
                Text("Lyric Editor")
                    .font(.system(size: 15, weight: .bold))
                    .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                Spacer()
                HStack(spacing: 10) {
                    Label("\(previewSlides.count)", systemImage: "rectangle.stack")
                        .help("\(previewSlides.count) slides")
                    Label("\(wordCount)", systemImage: "text.word.spacing")
                        .help("\(wordCount) words")
                }
                .font(.system(size: 11, design: .monospaced))
                .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)

                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            // Public Website URL Grabber Bar (Icon-First)
            HStack(spacing: 8) {
                Image(systemName: "globe")
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                TextField(
                    "Paste public song lyrics URL (https://…)",
                    text: $store.editorUrlInput
                )
                .textFieldStyle(.roundedBorder)
                .onSubmit { store.fetchLyricsFromUrl(store.editorUrlInput) }

                BoothIconButton(systemImage: "doc.on.clipboard", tooltip: "Paste URL from Clipboard & Grab") {
                    if let str = NSPasteboard.general.string(forType: .string)?.trimmingCharacters(in: .whitespacesAndNewlines),
                       !str.isEmpty {
                        store.editorUrlInput = str
                        if str.contains(".") && !str.contains("\n") {
                            store.fetchLyricsFromUrl(str)
                        }
                    }
                }

                if store.editorFetchingUrl {
                    ProgressView()
                        .controlSize(.small)
                        .padding(.horizontal, 6)
                } else {
                    BoothIconButton(
                        systemImage: "arrow.down.doc.fill",
                        label: "Grab",
                        tooltip: "Fetch & Extract Song Lyrics from Public URL",
                        tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                        isProminent: true,
                        disabled: store.editorUrlInput.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
                    ) {
                        store.fetchLyricsFromUrl(store.editorUrlInput)
                    }
                }
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 9)
            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)

            // Status / CAPTCHA Guidance Strip
            if !store.editorStatusMessage.isEmpty {
                HStack(spacing: 8) {
                    Image(systemName: store.editorBlockedByCaptcha ? "exclamationmark.triangle.fill" : "info.circle.fill")
                        .foregroundColor(
                            store.editorBlockedByCaptcha
                                ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                                : BrandTokens.BrandAccents.prismCyan.swiftUIColor
                        )
                    Text(store.editorStatusMessage)
                        .font(.system(size: 11.5))
                        .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                        .lineLimit(2)
                    Spacer()
                    if store.editorBlockedByCaptcha {
                        Button("Paste Copied Lyrics") {
                            if let s = NSPasteboard.general.string(forType: .string), !s.isEmpty {
                                store.editorLyrics = s
                                store.editorBlockedByCaptcha = false
                                store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_NORMALIZE_SECTIONS.rawValue))
                            }
                        }
                        .buttonStyle(.borderedProminent)
                        .tint(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        .controlSize(.small)
                    }
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 6)
                .background(
                    (store.editorBlockedByCaptcha
                        ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                        : BrandTokens.BrandAccents.prismCyan.swiftUIColor).opacity(0.12)
                )
            }

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            // Song Metadata Row
            HStack(spacing: 8) {
                TextField("Song Title", text: $store.editorTitle)
                    .textFieldStyle(.roundedBorder)
                TextField("Author / Artist", text: $store.editorAuthor)
                    .textFieldStyle(.roundedBorder)
                    .frame(width: 210)
                TextField("CCLI #", text: $store.editorCcliNumber)
                    .textFieldStyle(.roundedBorder)
                    .frame(width: 100)
                TextField("Copyright", text: $store.editorCopyright)
                    .textFieldStyle(.roundedBorder)
                    .frame(width: 185)

                Picker("Lines", selection: $store.editorMaxLinesPerSlide) {
                    Text("2 / slide").tag(2)
                    Text("4 / slide").tag(4)
                    Text("6 / slide").tag(6)
                }
                .labelsHidden()
                .frame(width: 90)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
            .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)

            // Icon-First Lyric Improvement Toolbar (clean tooltips, zero word wall)
            HStack(spacing: 6) {
                BoothIconButton(
                    systemImage: "wand.and.stars",
                    label: "Auto-Clean",
                    tooltip: "Normalize Sections, Strip Chords, Clean Punctuation, Auto-Capitalize Worship Words & Reflow Slides",
                    tint: BrandTokens.Semantic.tallyPreview.swiftUIColor,
                    isProminent: true
                ) {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_CLEAN_ALL.rawValue))
                    store.applyWorshipAutoCapitalizationToEditor()
                }

                BoothIconButton(
                    systemImage: "guitars",
                    tooltip: "Strip Inline [G] & Overhead Guitar Chords",
                    tint: BrandTokens.BrandAccents.prismCoral.swiftUIColor
                ) {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_STRIP_CHORDS.rawValue))
                }

                BoothIconButton(
                    systemImage: "list.bullet.indent",
                    tooltip: "Normalize Section Headers (Verse, Chorus, Bridge)"
                ) {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_NORMALIZE_SECTIONS.rawValue))
                }

                BoothIconButton(
                    systemImage: "textformat.abc",
                    tooltip: "Remove Trailing Punctuation for Clean Projection"
                ) {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_STRIP_PUNCTUATION.rawValue))
                }

                BoothIconButton(
                    systemImage: "rectangle.split.1x2",
                    tooltip: "Reflow Stanzas to \(store.editorMaxLinesPerSlide) Lines per Slide"
                ) {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_REFLOW_SLIDES.rawValue))
                }

                Menu {
                    ForEach(["Verse 1", "Verse 2", "Verse 3", "Pre-Chorus", "Chorus", "Bridge", "Tag", "Ending"], id: \.self) { tag in
                        Button(tag) {
                            let prefix = store.editorLyrics.isEmpty ? "" : "\n\n"
                            store.editorLyrics += "\(prefix)\(tag)\n"
                        }
                    }
                } label: {
                    Image(systemName: "tag.fill")
                        .font(.system(size: 11.5, weight: .semibold))
                }
                .menuStyle(.borderlessButton)
                .frame(width: 30, height: 26)
                .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
                .cornerRadius(6)
                .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))
                .help("Insert Section Tag (Verse, Chorus, Bridge…)")

                Spacer()

                BoothIconButton(systemImage: "doc.on.clipboard", tooltip: "Paste Lyrics from Clipboard") {
                    if let s = NSPasteboard.general.string(forType: .string) {
                        store.editorLyrics = s
                    }
                }
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 6)
            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            // Split Workspace: Left Lyric Editor | Right Live Projection Slide Preview
            HSplitView {
                VStack(alignment: .leading, spacing: 4) {
                    HStack(spacing: 6) {
                        Image(systemName: "text.alignleft")
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                        Text("LYRICS")
                            .font(.system(size: 10, weight: .bold))
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                        Spacer()
                        Text(store.editorSourceOrigin)
                            .font(.system(size: 10, design: .monospaced))
                            .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                    }
                    .padding(.horizontal, 10)
                    .padding(.top, 8)

                    TextEditor(text: $store.editorLyrics)
                        .font(.system(size: 13, design: .monospaced))
                        .padding(6)
                        .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
                        .cornerRadius(6)
                        .overlay(
                            RoundedRectangle(cornerRadius: 6)
                                .stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1)
                        )
                        .onDrop(of: [.fileURL], isTargeted: nil) { providers in
                            for provider in providers where provider.hasItemConformingToTypeIdentifier(UTType.fileURL.identifier) {
                                provider.loadItem(forTypeIdentifier: UTType.fileURL.identifier, options: nil) { item, _ in
                                    var url: URL?
                                    if let data = item as? Data { url = URL(dataRepresentation: data, relativeTo: nil) }
                                    else if let u = item as? URL { url = u }
                                    guard let fileUrl = url, let raw = try? String(contentsOf: fileUrl, encoding: .utf8) else { return }
                                    Task { @MainActor in
                                        store.editorLyrics = raw
                                        if store.editorTitle.isEmpty {
                                            store.editorTitle = fileUrl.deletingPathExtension().lastPathComponent
                                        }
                                        store.editorSourceOrigin = fileUrl.pathExtension.lowercased()
                                        store.editorStatusMessage = "Loaded lyrics from \(fileUrl.lastPathComponent)"
                                    }
                                }
                            }
                            return true
                        }
                        .padding([.horizontal, .bottom], 10)
                }
                .frame(minWidth: 460)

                VStack(alignment: .leading, spacing: 6) {
                    HStack(spacing: 6) {
                        Image(systemName: "rectangle.stack.fill")
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        Text("SLIDES (\(previewSlides.count))")
                            .font(.system(size: 10, weight: .bold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        Spacer()
                        Text("\(store.editorMaxLinesPerSlide) lines max")
                            .font(.system(size: 10, design: .monospaced))
                            .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                    }
                    .padding(.horizontal, 10)
                    .padding(.top, 8)

                    ScrollView {
                        LazyVStack(spacing: 8) {
                            if previewSlides.isEmpty {
                                Text("Grab lyrics from a public URL above or type lyrics on the left to preview projection slides in real time.")
                                    .font(.system(size: 12))
                                    .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                                    .multilineTextAlignment(.center)
                                    .padding(28)
                            } else {
                                ForEach(previewSlides) { slide in
                                    VStack(alignment: .leading, spacing: 6) {
                                        HStack {
                                            Text(slide.label)
                                                .font(.system(size: 10, weight: .bold))
                                                .foregroundColor(.white)
                                                .padding(.horizontal, 6)
                                                .padding(.vertical, 2)
                                                .background(colorFromHex(slide.colorHex))
                                                .cornerRadius(4)
                                            Spacer()
                                            Text("Slide #\(slide.id + 1) • \(slide.lineCount)L")
                                                .font(.system(size: 10, design: .monospaced))
                                                .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                                        }
                                        Text(slide.text)
                                            .font(.system(size: 12.5, weight: .medium))
                                            .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                                            .multilineTextAlignment(.center)
                                            .frame(maxWidth: .infinity, minHeight: 54, alignment: .center)
                                            .padding(.horizontal, 6)
                                    }
                                    .padding(8)
                                    .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
                                    .cornerRadius(8)
                                    .overlay(
                                        RoundedRectangle(cornerRadius: 8)
                                            .stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1)
                                    )
                                }
                            }
                        }
                        .padding([.horizontal, .bottom], 10)
                    }
                }
                .frame(minWidth: 320, idealWidth: 380)
            }

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            // Footer Save Bar
            HStack(spacing: 10) {
                Label("CCLI license required for copyrighted projection", systemImage: "checkmark.shield")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                Spacer()
                BoothIconButton(
                    systemImage: "tray.and.arrow.down",
                    label: "Library",
                    tooltip: "Save Song to Library Only",
                    disabled: previewSlides.isEmpty
                ) {
                    if store.saveEditedSong(addToSchedule: false) {
                        dismiss()
                    }
                }

                BoothIconButton(
                    systemImage: "plus.circle.fill",
                    label: "Save & Add",
                    tooltip: "Save Song & Add to \(store.workspaceMode.scheduleLabel)",
                    tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                    isProminent: true,
                    disabled: previewSlides.isEmpty
                ) {
                    if store.saveEditedSong(addToSchedule: true) {
                        dismiss()
                    }
                }
            }
            .padding(12)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
        }
        .frame(minWidth: 960, minHeight: 680)
        .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
    }

    private func parsePreviewSlides(from text: String, maxLines: Int) -> [EditorSlidePreviewItem] {
        var result: [EditorSlidePreviewItem] = []
        var stanza: [String] = []
        var currentLabel = "Verse 1"
        var autoVerse = 1
        var explicitSections = false

        func sectionColor(_ label: String) -> String {
            let low = label.lowercased()
            if low.contains("chorus") { return "#0D9488" }
            if low.contains("bridge") { return "#7C3AED" }
            if low.contains("pre") { return "#0284C7" }
            if low.contains("tag") || low.contains("ending") || low.contains("outro") { return "#E11D48" }
            return "#4F46E5"
        }

        func detectSectionHeader(_ line: String) -> String? {
            var s = line.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !s.isEmpty, s.count <= 40 else { return nil }
            if (s.hasPrefix("[") && s.hasSuffix("]")) || (s.hasPrefix("(") && s.hasSuffix(")")) {
                s = String(s.dropFirst().dropLast()).trimmingCharacters(in: .whitespaces)
            }
            if s.hasSuffix(":") { s.removeLast() }
            let low = s.lowercased()
            let prefixes = ["pre-chorus", "pre chorus", "verse", "chorus", "bridge", "refrain", "tag", "ending", "outro", "intro", "interlude", "vamp"]
            for p in prefixes where low.hasPrefix(p) {
                if low.count == p.count { return s }
                let nextIdx = low.index(low.startIndex, offsetBy: p.count)
                let nextChar = low[nextIdx]
                if nextChar == " " || nextChar.isNumber { return s }
            }
            return nil
        }

        func flush() {
            guard !stanza.isEmpty else { return }
            let col = sectionColor(currentLabel)
            var idx = 0
            while idx < stanza.count {
                let end = min(stanza.count, idx + maxLines)
                let chunk = Array(stanza[idx..<end])
                let label = idx == 0 ? currentLabel : "\(currentLabel) (cont.)"
                result.append(EditorSlidePreviewItem(
                    id: result.count,
                    label: label,
                    colorHex: col,
                    text: chunk.joined(separator: "\n"),
                    lineCount: chunk.count
                ))
                idx = end
            }
            stanza.removeAll()
        }

        for rawLine in text.components(separatedBy: .newlines) {
            let t = rawLine.trimmingCharacters(in: .whitespacesAndNewlines)
            if t.isEmpty {
                flush()
                if !explicitSections && !result.isEmpty {
                    autoVerse += 1
                    currentLabel = "Verse \(autoVerse)"
                }
                continue
            }
            if let hdr = detectSectionHeader(t) {
                flush()
                explicitSections = true
                currentLabel = hdr
                continue
            }
            stanza.append(t)
        }
        flush()
        return result
    }
}
