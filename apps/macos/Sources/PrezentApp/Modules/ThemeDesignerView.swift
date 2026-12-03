import AppKit
import SwiftUI

/// Visual Theme & Slide Designer — WYSIWYG preview rendered directly by the C++20 HarfBuzz + FreeType
/// deterministic text engine so macOS and Windows sanctuary/livestream outputs match pixel-for-pixel.
public struct ThemeDesignerView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    @State private var draft: ThemeConfigModel = ThemeConfigModel()
    @State private var previewImage: NSImage? = nil
    @State private var sampleText: String = "Amazing grace, how sweet the sound\nThat saved a wretch like me"
    @State private var showCopyrightPreview: Bool = true
    @State private var showBoxOverlay: Bool = true
    @State private var dragStartBox: (x: Float, y: Float, w: Float, h: Float)? = nil
    @State private var statusMessage: String = ""

    private let colorSwatches: [(name: String, hex: String)] = [
        ("Crisp White", "#F8FAFC"),
        ("Warm Ivory", "#FEF3C7"),
        ("Sanctuary Gold", "#FACC15"),
        ("Prism Cyan", "#22D3EE"),
        ("Soft Silver", "#CBD5E1"),
        ("Deep Slate", "#0B0D12"),
        ("Pure Black", "#000000"),
    ]

    private var previewCopyrightString: String {
        guard showCopyrightPreview else { return "" }
        let lic = store.copyrightConfig.ccliLicenseNumber.isEmpty ? "1234567" : store.copyrightConfig.ccliLicenseNumber
        return "\"Amazing Grace\" — John Newton\nPublic Domain  •  CCLI Song #22025  •  CCLI License #\(lic)"
    }

    public var body: some View {
        VStack(spacing: 0) {
            // Header
            HStack(spacing: 10) {
                Image(systemName: "paintbrush.pointed.fill")
                    .font(.system(size: 14, weight: .bold))
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                VStack(alignment: .leading, spacing: 1) {
                    Text("Visual Theme & Slide Designer")
                        .font(.system(size: 14, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    Text("Pixel-identical HarfBuzz + FreeType live preview · drag the text frame to position")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }
                Spacer()
                if !statusMessage.isEmpty {
                    Text(statusMessage)
                        .font(.system(size: 11, weight: .medium))
                        .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                        .padding(.horizontal, 8)
                        .padding(.vertical, 3)
                        .background(BrandTokens.Semantic.tallyPreview.swiftUIColor.opacity(0.14))
                        .cornerRadius(5)
                }
                Button("Done") { dismiss() }
                    .keyboardShortcut(.escape, modifiers: [])
            }
            .padding(.horizontal, 16)
            .padding(.vertical, 12)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)

            PrezentBrandAccentLine()

            HStack(spacing: 0) {
                // Left Rail: Saved Themes & Starter Templates
                VStack(alignment: .leading, spacing: 8) {
                    HStack {
                        Text("THEMES")
                            .font(.system(size: 10.5, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Spacer()
                        Button(action: createNewTheme) {
                            Image(systemName: "plus")
                                .font(.system(size: 11, weight: .bold))
                        }
                        .buttonStyle(.borderless)
                        .help("New Theme")
                    }

                    ScrollView {
                        VStack(alignment: .leading, spacing: 4) {
                            ForEach(store.themeConfigs) { theme in
                                let selected = theme.id == draft.id
                                Button(action: { selectTheme(theme) }) {
                                    HStack(spacing: 8) {
                                        RoundedRectangle(cornerRadius: 4)
                                            .fill(theme.transparentBg
                                                  ? Color.gray.opacity(0.35)
                                                  : colorFromHex(theme.backgroundColor))
                                            .frame(width: 28, height: 18)
                                            .overlay(
                                                Text("Aa")
                                                    .font(.system(size: 9, weight: .bold))
                                                    .foregroundColor(colorFromHex(theme.textColor))
                                            )
                                            .overlay(
                                                RoundedRectangle(cornerRadius: 4)
                                                    .stroke(BrandTokens.Surface.borderStrong.swiftUIColor, lineWidth: 0.7)
                                            )

                                        VStack(alignment: .leading, spacing: 1) {
                                            Text(theme.name)
                                                .font(.system(size: 11.5, weight: selected ? .semibold : .regular))
                                                .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                                .lineLimit(1)
                                            Text(layoutLabel(theme.layoutStyle))
                                                .font(.system(size: 9.5))
                                                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                                        }
                                        Spacer()
                                        if theme.id == store.selectedItemThemeId && !theme.id.isEmpty {
                                            Circle()
                                                .fill(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                                .frame(width: 6, height: 6)
                                                .help("Active on selected song")
                                        }
                                    }
                                    .padding(.horizontal, 8)
                                    .padding(.vertical, 6)
                                    .background(selected ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
                                    .cornerRadius(6)
                                    .overlay(
                                        RoundedRectangle(cornerRadius: 6)
                                            .stroke(selected ? BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.6) : Color.clear, lineWidth: 1)
                                    )
                                }
                                .buttonStyle(.plain)
                            }
                        }
                    }

                    Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                    Text("QUICK PRESETS")
                        .font(.system(size: 10, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)

                    VStack(spacing: 4) {
                        presetButton("Modern Worship Bold", icon: "sparkles") { applyPreset(.modernBold) }
                        presetButton("Warm Serif Scripture", icon: "book.closed") { applyPreset(.warmScripture) }
                        presetButton("Broadcast Lower-Third", icon: "rectangle.bottomthird.inset.filled") { applyPreset(.lowerThird) }
                        presetButton("High-Contrast Outline", icon: "textformat") { applyPreset(.highContrastOutline) }
                    }

                    HStack(spacing: 6) {
                        Button("Duplicate") { duplicateCurrentTheme() }
                            .controlSize(.small)
                            .frame(maxWidth: .infinity)
                        Button(role: .destructive) {
                            deleteCurrentTheme()
                        } label: {
                            Image(systemName: "trash")
                        }
                        .controlSize(.small)
                        .disabled(draft.id.isEmpty || draft.isSystemTheme)
                        .help(draft.isSystemTheme ? "Built-in system themes can be customized, not deleted" : "Delete Theme")
                    }
                }
                .padding(12)
                .frame(width: 225)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                // Center: Live 16:9 WYSIWYG Canvas + Draggable Bounding Box
                VStack(spacing: 10) {
                    HStack(spacing: 10) {
                        Toggle("Text Frame Guides", isOn: $showBoxOverlay)
                            .toggleStyle(.checkbox)
                            .font(.system(size: 11))
                        Toggle("Preview Copyright Footer", isOn: $showCopyrightPreview)
                            .toggleStyle(.checkbox)
                            .font(.system(size: 11))
                        Spacer()
                        Button("Center Box") {
                            draft.boxX = max(0.0, (1.0 - draft.boxW) * 0.5)
                            draft.boxY = max(0.0, (1.0 - draft.boxH) * 0.5)
                            renderPreview()
                        }
                        .controlSize(.small)
                    }

                    GeometryReader { geo in
                        let canvasW = geo.size.width
                        let canvasH = geo.size.height
                        ZStack(alignment: .topLeading) {
                            if let img = previewImage {
                                Image(nsImage: img)
                                    .resizable()
                                    .interpolation(.high)
                                    .frame(width: canvasW, height: canvasH)
                            } else {
                                Rectangle()
                                    .fill(colorFromHex(draft.backgroundColor))
                                    .frame(width: canvasW, height: canvasH)
                            }

                            if showBoxOverlay {
                                // Title-safe 5% guide
                                Rectangle()
                                    .stroke(Color.white.opacity(0.14), style: StrokeStyle(lineWidth: 1, dash: [4, 4]))
                                    .frame(width: canvasW * 0.90, height: canvasH * 0.90)
                                    .offset(x: canvasW * 0.05, y: canvasH * 0.05)
                                    .allowsHitTesting(false)

                                // Interactive Draggable + Resizable Text Bounding Box
                                let bx = CGFloat(draft.boxX) * canvasW
                                let by = CGFloat(draft.boxY) * canvasH
                                let bw = CGFloat(draft.boxW) * canvasW
                                let bh = CGFloat(draft.boxH) * canvasH

                                ZStack(alignment: .bottomTrailing) {
                                    Rectangle()
                                        .fill(Color.white.opacity(0.001))
                                        .overlay(
                                            Rectangle()
                                                .stroke(BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.85),
                                                        style: StrokeStyle(lineWidth: 1.5, dash: [6, 3]))
                                        )
                                        .gesture(
                                            DragGesture()
                                                .onChanged { val in
                                                    if dragStartBox == nil {
                                                        dragStartBox = (draft.boxX, draft.boxY, draft.boxW, draft.boxH)
                                                    }
                                                    guard let start = dragStartBox else { return }
                                                    let dx = Float(val.translation.width / max(1, canvasW))
                                                    let dy = Float(val.translation.height / max(1, canvasH))
                                                    var nx = max(0.0, min(1.0 - start.w, start.x + dx))
                                                    var ny = max(0.0, min(1.0 - start.h, start.y + dy))
                                                    // Magnetic snap to horizontal/vertical center
                                                    let cx = (1.0 - start.w) * 0.5
                                                    let cy = (1.0 - start.h) * 0.5
                                                    if abs(nx - cx) < 0.015 { nx = cx }
                                                    if abs(ny - cy) < 0.015 { ny = cy }
                                                    draft.boxX = nx
                                                    draft.boxY = ny
                                                    renderPreview()
                                                }
                                                .onEnded { _ in dragStartBox = nil }
                                        )

                                    // Bottom-Right Resize Handle
                                    Circle()
                                        .fill(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                        .frame(width: 12, height: 12)
                                        .overlay(Circle().stroke(Color.black.opacity(0.6), lineWidth: 1))
                                        .offset(x: 6, y: 6)
                                        .gesture(
                                            DragGesture()
                                                .onChanged { val in
                                                    if dragStartBox == nil {
                                                        dragStartBox = (draft.boxX, draft.boxY, draft.boxW, draft.boxH)
                                                    }
                                                    guard let start = dragStartBox else { return }
                                                    let dw = Float(val.translation.width / max(1, canvasW))
                                                    let dh = Float(val.translation.height / max(1, canvasH))
                                                    draft.boxW = max(0.18, min(1.0 - start.x, start.w + dw))
                                                    draft.boxH = max(0.10, min(1.0 - start.y, start.h + dh))
                                                    renderPreview()
                                                }
                                                .onEnded { _ in dragStartBox = nil }
                                        )
                                }
                                .frame(width: bw, height: bh)
                                .offset(x: bx, y: by)
                            }
                        }
                    }
                    .aspectRatio(16.0 / 9.0, contentMode: .fit)
                    .cornerRadius(8)
                    .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderStrong.swiftUIColor, lineWidth: 1))
                    .shadow(color: Color.black.opacity(0.35), radius: 10, y: 4)

                    // Sample text field for live WYSIWYG testing
                    VStack(alignment: .leading, spacing: 4) {
                        HStack {
                            Text("Preview Lyrics")
                                .font(.system(size: 10.5, weight: .semibold))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            Spacer()
                            Text(String(format: "Box: %.0f%% × %.0f%% @ (%.0f%%, %.0f%%)",
                                        draft.boxW * 100, draft.boxH * 100, draft.boxX * 100, draft.boxY * 100))
                                .font(.system(size: 10, design: .monospaced))
                                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        }
                        TextEditor(text: $sampleText)
                            .font(.system(size: 12))
                            .frame(height: 52)
                            .padding(4)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(6)
                            .overlay(RoundedRectangle(cornerRadius: 6).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                    }

                    Spacer(minLength: 0)
                }
                .padding(14)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(BrandTokens.Surface.surfacePanel.swiftUIColor)

                Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

                // Right Inspector: Typography, Alignment, Outline, Shadow, Scrim, Colors
                ScrollView {
                    VStack(alignment: .leading, spacing: 14) {
                        inspectorSection("IDENTITY & LAYOUT") {
                            TextField("Theme Name", text: $draft.name)
                                .textFieldStyle(.roundedBorder)
                                .font(.system(size: 12))

                            Picker("Layout Mode", selection: $draft.layoutStyle) {
                                Text("Full-Screen").tag(0)
                                Text("Lower-Third").tag(1)
                                Text("Scripture").tag(2)
                            }
                            .pickerStyle(.segmented)
                            .controlSize(.small)

                            Toggle("Transparent Background (Alpha Key / NDI)", isOn: $draft.transparentBg)
                                .toggleStyle(.switch)
                                .font(.system(size: 11.5))
                        }

                        inspectorSection("TYPOGRAPHY") {
                            HStack {
                                Text("Font")
                                    .font(.system(size: 11.5))
                                    .frame(width: 58, alignment: .leading)
                                Picker("", selection: $draft.fontFamily) {
                                    ForEach(store.availableFonts, id: \.self) { fam in
                                        Text(fam).tag(fam)
                                    }
                                }
                                .labelsHidden()
                            }

                            HStack {
                                Text("Weight")
                                    .font(.system(size: 11.5))
                                    .frame(width: 58, alignment: .leading)
                                Picker("", selection: $draft.fontWeight) {
                                    Text("Regular").tag(400)
                                    Text("SemiBold").tag(600)
                                    Text("Bold").tag(700)
                                }
                                .labelsHidden()
                                .pickerStyle(.segmented)
                                .controlSize(.small)
                            }

                            sliderRow("Size", value: $draft.fontSizeRatio, range: 0.025...0.14, format: { "\(Int(round($0 * 1080))) px" })
                            sliderRow("Spacing", value: $draft.lineSpacingRatio, range: 0.95...2.1, format: { String(format: "%.2f×", $0) })

                            HStack(spacing: 8) {
                                Picker("", selection: $draft.textAlign) {
                                    Image(systemName: "text.alignleft").tag(0)
                                    Image(systemName: "text.aligncenter").tag(1)
                                    Image(systemName: "text.alignright").tag(2)
                                }
                                .labelsHidden()
                                .pickerStyle(.segmented)
                                .controlSize(.small)

                                Picker("", selection: $draft.verticalAlign) {
                                    Text("Top").tag(0)
                                    Text("Mid").tag(1)
                                    Text("Bot").tag(2)
                                }
                                .labelsHidden()
                                .pickerStyle(.segmented)
                                .controlSize(.small)
                            }

                            Toggle("ALL CAPS Lyrics", isOn: $draft.uppercase)
                                .toggleStyle(.switch)
                                .font(.system(size: 11.5))
                        }

                        inspectorSection("TEXT COLOR & STROKE OUTLINE") {
                            colorRow("Text Color", hex: $draft.textColor, includeAlpha: false)

                            sliderRow("Outline", value: $draft.outlineWidth, range: 0.0...10.0, format: { $0 < 0.2 ? "Off" : String(format: "%.1f px", $0) })
                            if draft.outlineWidth >= 0.2 {
                                colorRow("Stroke Color", hex: $draft.outlineColor, includeAlpha: false)
                            }
                        }

                        inspectorSection("BILINGUAL SECONDARY LANGUAGE") {
                            sliderRow("Sec. Size", value: $draft.secondaryFontSizeRatio, range: 0.020...0.10, format: { "\(Int(round($0 * 1080))) px" })
                            colorRow("Sec. Color", hex: $draft.secondaryTextColor, includeAlpha: false)
                        }

                        inspectorSection("DROP SHADOW") {
                            Toggle("Enable Drop Shadow", isOn: $draft.drawShadow)
                                .toggleStyle(.switch)
                                .font(.system(size: 11.5))

                            if draft.drawShadow {
                                sliderRow("Offset X", value: $draft.shadowOffsetX, range: -12.0...12.0, format: { String(format: "%.0f px", $0) })
                                sliderRow("Offset Y", value: $draft.shadowOffsetY, range: -12.0...12.0, format: { String(format: "%.0f px", $0) })
                                colorRow("Shadow Color", hex: $draft.shadowColor, includeAlpha: true)
                            }
                        }

                        inspectorSection("SCRIM PLATE & BACKGROUND") {
                            colorRow("Text Box Scrim", hex: $draft.scrimColor, includeAlpha: true)
                            HStack(spacing: 6) {
                                Button("No Scrim") { draft.scrimColor = "#00000000" }.controlSize(.mini)
                                Button("Dark 55%") { draft.scrimColor = "#0B0D128C" }.controlSize(.mini)
                                Button("Broadcast 86%") { draft.scrimColor = "#0B0D12DC" }.controlSize(.mini)
                            }
                            if !draft.transparentBg {
                                colorRow("Slide Backdrop", hex: $draft.backgroundColor, includeAlpha: false)
                            }
                        }
                    }
                    .padding(14)
                }
                .frame(width: 310)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
            }

            Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)

            // Bottom Action Bar
            HStack(spacing: 10) {
                if !store.selectedItemId.isEmpty {
                    Button {
                        if let savedId = saveCurrentDraft() {
                            store.applyThemeToCurrentItem(savedId)
                            statusMessage = "Applied to current song"
                        }
                    } label: {
                        Label("Apply to Current Song", systemImage: "music.note")
                    }
                    .controlSize(.regular)
                }

                Button {
                    if let savedId = saveCurrentDraft() {
                        store.applyThemeToSchedule(savedId)
                        statusMessage = "Applied to entire schedule"
                    }
                } label: {
                    Label("Apply to Whole Schedule", systemImage: "list.bullet.rectangle")
                }
                .controlSize(.regular)

                Spacer()

                Button {
                    if saveCurrentDraft() != nil {
                        statusMessage = "Theme saved"
                    }
                } label: {
                    Label("Save Theme", systemImage: "checkmark.circle.fill")
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .keyboardShortcut("s", modifiers: .command)
            }
            .padding(.horizontal, 16)
            .padding(.vertical, 10)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
        }
        .prezentAppearance(store: store)
        .frame(minWidth: 1040, minHeight: 680)
        .onAppear {
            store.refreshThemesAndCopyright()
            if let active = store.themeConfigs.first(where: { $0.id == store.selectedItemThemeId }) ?? store.themeConfigs.first {
                draft = active
            }
            renderPreview()
        }
        .onChange(of: draft) { _, _ in renderPreview() }
        .onChange(of: sampleText) { _, _ in renderPreview() }
        .onChange(of: showCopyrightPreview) { _, _ in renderPreview() }
    }

    private func renderPreview() {
        previewImage = store.renderThemePreviewImage(
            theme: draft,
            sampleText: sampleText,
            copyrightText: previewCopyrightString,
            width: 768,
            height: 432
        )
    }

    private func selectTheme(_ theme: ThemeConfigModel) {
        draft = theme
        statusMessage = ""
        renderPreview()
    }

    private func createNewTheme() {
        var t = ThemeConfigModel()
        t.id = ""
        t.name = "Custom Theme \(store.themeConfigs.count + 1)"
        draft = t
        statusMessage = "New unsaved theme"
        renderPreview()
    }

    private func duplicateCurrentTheme() {
        var copy = draft
        copy.id = ""
        copy.name = "\(draft.name) Copy"
        draft = copy
        statusMessage = "Duplicated — click Save Theme"
        renderPreview()
    }

    private func deleteCurrentTheme() {
        guard !draft.id.isEmpty, !draft.isSystemTheme else { return }
        store.deleteThemeConfig(draft.id)
        if let first = store.themeConfigs.first {
            draft = first
        }
        statusMessage = "Deleted theme"
        renderPreview()
    }

    @discardableResult
    private func saveCurrentDraft() -> String? {
        if draft.name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
            draft.name = "Untitled Theme"
        }
        if let savedId = store.saveThemeConfig(draft) {
            draft.id = savedId
            return savedId
        }
        return nil
    }

    private enum StarterPreset { case modernBold, warmScripture, lowerThird, highContrastOutline }

    private func applyPreset(_ preset: StarterPreset) {
        var t = draft
        switch preset {
        case .modernBold:
            t.layoutStyle = 0
            t.fontFamily = store.availableFonts.contains("Avenir Next") ? "Avenir Next" : "System Sans"
            t.fontWeight = 700
            t.fontSizeRatio = 0.068
            t.lineSpacingRatio = 1.24
            t.textAlign = 1
            t.verticalAlign = 1
            t.boxX = 0.08; t.boxY = 0.14; t.boxW = 0.84; t.boxH = 0.72
            t.textColor = "#F8FAFC"
            t.outlineWidth = 0.0
            t.drawShadow = true
            t.shadowOffsetX = 3; t.shadowOffsetY = 4
            t.scrimColor = "#00000000"
            t.backgroundColor = "#0B0D12"
            t.transparentBg = false
            t.uppercase = true
        case .warmScripture:
            t.layoutStyle = 2
            t.fontFamily = store.availableFonts.contains("Georgia") ? "Georgia" : "System Sans"
            t.fontWeight = 400
            t.fontSizeRatio = 0.052
            t.lineSpacingRatio = 1.38
            t.textAlign = 0
            t.verticalAlign = 1
            t.boxX = 0.10; t.boxY = 0.14; t.boxW = 0.80; t.boxH = 0.72
            t.textColor = "#FEF3C7"
            t.outlineWidth = 0.0
            t.drawShadow = true
            t.shadowOffsetX = 2; t.shadowOffsetY = 3
            t.scrimColor = "#0B0D128C"
            t.backgroundColor = "#12131A"
            t.transparentBg = false
            t.uppercase = false
        case .lowerThird:
            t.layoutStyle = 1
            t.fontFamily = store.availableFonts.contains("Helvetica Neue") ? "Helvetica Neue" : "System Sans"
            t.fontWeight = 700
            t.fontSizeRatio = 0.042
            t.lineSpacingRatio = 1.22
            t.textAlign = 1
            t.verticalAlign = 1
            t.boxX = 0.06; t.boxY = 0.76; t.boxW = 0.88; t.boxH = 0.20
            t.textColor = "#F8FAFC"
            t.outlineWidth = 0.0
            t.drawShadow = true
            t.scrimColor = "#0B0D12DC"
            t.transparentBg = true
            t.uppercase = false
        case .highContrastOutline:
            t.layoutStyle = 0
            t.fontFamily = store.availableFonts.contains("Arial") ? "Arial" : "System Sans"
            t.fontWeight = 700
            t.fontSizeRatio = 0.066
            t.lineSpacingRatio = 1.26
            t.textAlign = 1
            t.verticalAlign = 1
            t.boxX = 0.08; t.boxY = 0.12; t.boxW = 0.84; t.boxH = 0.76
            t.textColor = "#FFFFFF"
            t.outlineColor = "#000000"
            t.outlineWidth = 3.5
            t.drawShadow = true
            t.shadowOffsetX = 4; t.shadowOffsetY = 5
            t.scrimColor = "#00000000"
            t.backgroundColor = "#0B0D12"
            t.transparentBg = false
            t.uppercase = false
        }
        draft = t
        statusMessage = "Preset applied — click Save Theme"
    }

    private func layoutLabel(_ style: Int) -> String {
        switch style {
        case 1: return "Lower-Third"
        case 2: return "Scripture"
        default: return "Full-Screen"
        }
    }

    private func presetButton(_ title: String, icon: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 6) {
                Image(systemName: icon)
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                Text(title)
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                Spacer()
            }
            .padding(.horizontal, 8)
            .padding(.vertical, 5)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
            .cornerRadius(5)
        }
        .buttonStyle(.plain)
    }

    private func inspectorSection<Content: View>(_ title: String, @ViewBuilder content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(title)
                .font(.system(size: 10, weight: .bold))
                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
            VStack(alignment: .leading, spacing: 8) {
                content()
            }
            .padding(10)
            .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
            .cornerRadius(8)
            .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
        }
    }

    private func sliderRow(_ label: String, value: Binding<Float>, range: ClosedRange<Float>, format: (Float) -> String) -> some View {
        HStack(spacing: 8) {
            Text(label)
                .font(.system(size: 11.5))
                .frame(width: 58, alignment: .leading)
            Slider(value: value, in: range)
            Text(format(value.wrappedValue))
                .font(.system(size: 10.5, weight: .medium, design: .monospaced))
                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                .frame(width: 48, alignment: .trailing)
        }
    }

    private func colorRow(_ label: String, hex: Binding<String>, includeAlpha: Bool) -> some View {
        HStack(spacing: 8) {
            Text(label)
                .font(.system(size: 11.5))
            Spacer()
            ColorPicker(
                "",
                selection: Binding(
                    get: { colorFromHex(hex.wrappedValue) },
                    set: { hex.wrappedValue = hexString(from: $0, includeAlpha: includeAlpha) }
                ),
                supportsOpacity: includeAlpha
            )
            .labelsHidden()
            TextField("#RRGGBB", text: hex)
                .textFieldStyle(.roundedBorder)
                .font(.system(size: 10.5, design: .monospaced))
                .frame(width: 82)
        }
    }

    private func hexString(from color: Color, includeAlpha: Bool) -> String {
        let ns = NSColor(color).usingColorSpace(.sRGB) ?? NSColor.white
        let r = Int(round(max(0, min(1, ns.redComponent)) * 255))
        let g = Int(round(max(0, min(1, ns.greenComponent)) * 255))
        let b = Int(round(max(0, min(1, ns.blueComponent)) * 255))
        let a = Int(round(max(0, min(1, ns.alphaComponent)) * 255))
        if includeAlpha {
            return String(format: "#%02X%02X%02X%02X", r, g, b, a)
        }
        return String(format: "#%02X%02X%02X", r, g, b)
    }
}
