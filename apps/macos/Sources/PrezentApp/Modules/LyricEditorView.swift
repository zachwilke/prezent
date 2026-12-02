import AppKit
import CPrezentCore
import SwiftUI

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
            // Top Header
            HStack(spacing: 10) {
                Image(systemName: "globe.badge.chevron.backward")
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                Text("URL Lyric Importer & Lyric Editor")
                    .font(.system(size: 15, weight: .bold))
                    .foregroundColor(BrandTokens.BoothDark.textPrimary.swiftUIColor)
                Spacer()
                Text("\(previewSlides.count) slide(s) • \(wordCount) words")
                    .font(.system(size: 11, design: .monospaced))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                Button("Done") { dismiss() }
                    .buttonStyle(.bordered)
            }
            .padding(12)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            // Public Website URL Grabber Bar
            HStack(spacing: 8) {
                Image(systemName: "link")
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                TextField(
                    "Paste public song lyrics URL (e.g. https://hymnary.org/text/... or any lyric page)",
                    text: $store.editorUrlInput
                )
                .textFieldStyle(.roundedBorder)
                .onSubmit { store.fetchLyricsFromUrl(store.editorUrlInput) }

                Button("Paste URL") {
                    if let str = NSPasteboard.general.string(forType: .string)?.trimmingCharacters(in: .whitespacesAndNewlines),
                       !str.isEmpty {
                        store.editorUrlInput = str
                        if str.contains(".") && !str.contains("\n") {
                            store.fetchLyricsFromUrl(str)
                        }
                    }
                }
                .buttonStyle(.bordered)

                if store.editorFetchingUrl {
                    ProgressView()
                        .controlSize(.small)
                        .padding(.horizontal, 6)
                } else {
                    Button(action: { store.fetchLyricsFromUrl(store.editorUrlInput) }) {
                        Label("Grab Lyrics", systemImage: "arrow.down.doc.fill")
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    .disabled(store.editorUrlInput.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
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

            // One-Click Lyric Improvement Toolbar
            HStack(spacing: 6) {
                Text("IMPROVE:")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)

                Button(action: {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_CLEAN_ALL.rawValue))
                }) {
                    Label("Auto-Clean All", systemImage: "wand.and.stars")
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                .controlSize(.small)

                Button("Strip Chords") {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_STRIP_CHORDS.rawValue))
                }
                .buttonStyle(.bordered)
                .controlSize(.small)

                Button("Normalize Sections") {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_NORMALIZE_SECTIONS.rawValue))
                }
                .buttonStyle(.bordered)
                .controlSize(.small)

                Button("Clean Punctuation") {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_STRIP_PUNCTUATION.rawValue))
                }
                .buttonStyle(.bordered)
                .controlSize(.small)

                Button("Reflow Slides") {
                    store.applyLyricFormatting(flags: UInt32(PREZENT_LYRIC_FMT_REFLOW_SLIDES.rawValue))
                }
                .buttonStyle(.bordered)
                .controlSize(.small)

                Menu("+ Insert Tag") {
                    ForEach(["Verse 1", "Verse 2", "Verse 3", "Pre-Chorus", "Chorus", "Bridge", "Tag", "Ending"], id: \.self) { tag in
                        Button(tag) {
                            let prefix = store.editorLyrics.isEmpty ? "" : "\n\n"
                            store.editorLyrics += "\(prefix)\(tag)\n"
                        }
                    }
                }
                .controlSize(.small)
                .frame(width: 112)

                Spacer()

                Button("Paste Clipboard") {
                    if let s = NSPasteboard.general.string(forType: .string) {
                        store.editorLyrics = s
                    }
                }
                .buttonStyle(.bordered)
                .controlSize(.small)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 6)
            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)

            Divider().overlay(BrandTokens.BoothDark.borderSubtle.swiftUIColor)

            // Split Workspace: Left Lyric Editor | Right Live Projection Slide Preview
            HSplitView {
                VStack(alignment: .leading, spacing: 4) {
                    HStack {
                        Text("LYRIC EDITOR (BLANK LINE = NEW SLIDE)")
                            .font(.system(size: 10, weight: .bold))
                            .foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                        Spacer()
                        Text("Source: \(store.editorSourceOrigin)")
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
                        .padding([.horizontal, .bottom], 10)
                }
                .frame(minWidth: 460)

                VStack(alignment: .leading, spacing: 6) {
                    HStack {
                        Text("LIVE SLIDE PREVIEW (\(previewSlides.count))")
                            .font(.system(size: 10, weight: .bold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        Spacer()
                        Text("Max \(store.editorMaxLinesPerSlide) lines/slide")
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
                Text("Tip: Only project copyrighted songs covered by your church's active CCLI license.")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                Spacer()
                Button("Save to Library") {
                    if store.saveEditedSong(addToSchedule: false) {
                        dismiss()
                    }
                }
                .buttonStyle(.bordered)
                .disabled(previewSlides.isEmpty)

                Button("Save & Add to \(store.workspaceMode.scheduleLabel)") {
                    if store.saveEditedSong(addToSchedule: true) {
                        dismiss()
                    }
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .disabled(previewSlides.isEmpty)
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
