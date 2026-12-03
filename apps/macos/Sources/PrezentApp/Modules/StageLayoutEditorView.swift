import SwiftUI

/// Tier 3.4: Custom Stage Display Layout Editor — drag & resize widgets visually on a 16:9 stage canvas.
/// Saved layout drives BOTH the Native HDMI Stage Confidence Display and the LAN `/stage` web page live!
public struct StageLayoutEditorView: View {
    @ObservedObject var store: EngineStore
    var isEmbeddedInSettings: Bool = false
    @Environment(\.dismiss) private var dismiss

    @State private var draft = StageLayoutConfigModel()
    @State private var selectedWidgetId: String = "current_slide"
    @State private var dragStartRect: (x: Float, y: Float, w: Float, h: Float)? = nil

    public init(store: EngineStore, isEmbeddedInSettings: Bool = false) {
        self.store = store
        self.isEmbeddedInSettings = isEmbeddedInSettings
    }

    private var selectedIndex: Int? {
        draft.widgets.firstIndex(where: { $0.widgetId == selectedWidgetId })
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            if !isEmbeddedInSettings {
                HStack(spacing: 10) {
                    Image(systemName: "rectangle.3.group.fill")
                        .font(.system(size: 15, weight: .bold))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    VStack(alignment: .leading, spacing: 1) {
                        Text("Custom Stage Display Layout Editor")
                            .font(.system(size: 14, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        Text("Drag and resize stage boxes — updates both HDMI Stage Display and LAN /stage live")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                    Spacer()
                    Button("Done") { dismiss() }
                        .keyboardShortcut(.escape, modifiers: [])
                }
                PrezentBrandAccentLine()
            }

            HStack(spacing: 8) {
                TextField("Layout Name", text: $draft.name)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 12))
                    .frame(maxWidth: 230)
                Spacer()
                Button("Reset Default") {
                    store.resetStageLayoutToDefault()
                    draft = store.stageLayout
                }
                .controlSize(.small)
                Button {
                    store.saveStageLayout(draft)
                } label: {
                    Label("Save & Apply Live", systemImage: "checkmark.circle.fill")
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .controlSize(.small)
            }

            HStack(alignment: .top, spacing: 14) {
                // Visual 16:9 Stage Canvas
                GeometryReader { geo in
                    let cw = geo.size.width
                    let ch = geo.size.height
                    ZStack(alignment: .topLeading) {
                        RoundedRectangle(cornerRadius: 8)
                            .fill(Color(red: 7/255, green: 10/255, blue: 15/255))

                        ForEach(draft.widgets.indices, id: \.self) { idx in
                            let w = draft.widgets[idx]
                            if w.visible {
                                let isSel = w.widgetId == selectedWidgetId
                                let rx = CGFloat(w.x) * cw
                                let ry = CGFloat(w.y) * ch
                                let rw = max(36, CGFloat(w.w) * cw)
                                let rh = max(14, CGFloat(w.h) * ch)

                                ZStack(alignment: .bottomTrailing) {
                                    RoundedRectangle(cornerRadius: 5)
                                        .fill(colorFromHex(w.colorHex).opacity(isSel ? 0.22 : 0.12))
                                        .overlay(
                                            RoundedRectangle(cornerRadius: 5)
                                                .stroke(
                                                    isSel ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : colorFromHex(w.colorHex).opacity(0.65),
                                                    lineWidth: isSel ? 2 : 1
                                                )
                                        )
                                        .overlay(
                                            VStack(alignment: .leading, spacing: 2) {
                                                Text(w.displayTitle.uppercased())
                                                    .font(.system(size: 8.5, weight: .bold))
                                                    .foregroundColor(colorFromHex(w.colorHex))
                                                    .lineLimit(1)
                                                if rh > 28 {
                                                    Text(samplePreviewText(for: w.widgetId))
                                                        .font(.system(size: max(8, min(14, 10 * CGFloat(w.fontScale))), weight: .medium))
                                                        .foregroundColor(.white.opacity(0.85))
                                                        .lineLimit(2)
                                                }
                                            }
                                            .padding(5),
                                            alignment: .topLeading
                                        )
                                        .onTapGesture {
                                            selectedWidgetId = w.widgetId
                                        }
                                        .gesture(
                                            DragGesture()
                                                .onChanged { val in
                                                    selectedWidgetId = w.widgetId
                                                    if dragStartRect == nil {
                                                        dragStartRect = (w.x, w.y, w.w, w.h)
                                                    }
                                                    guard let start = dragStartRect else { return }
                                                    let dx = Float(val.translation.width / max(1, cw))
                                                    let dy = Float(val.translation.height / max(1, ch))
                                                    draft.widgets[idx].x = max(0.0, min(1.0 - start.w, start.x + dx))
                                                    draft.widgets[idx].y = max(0.0, min(1.0 - start.h, start.y + dy))
                                                }
                                                .onEnded { _ in dragStartRect = nil }
                                        )

                                    if isSel {
                                        Circle()
                                            .fill(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                                            .frame(width: 11, height: 11)
                                            .offset(x: 5, y: 5)
                                            .gesture(
                                                DragGesture()
                                                    .onChanged { val in
                                                        if dragStartRect == nil {
                                                            dragStartRect = (w.x, w.y, w.w, w.h)
                                                        }
                                                        guard let start = dragStartRect else { return }
                                                        let dw = Float(val.translation.width / max(1, cw))
                                                        let dh = Float(val.translation.height / max(1, ch))
                                                        draft.widgets[idx].w = max(0.08, min(1.0 - start.x, start.w + dw))
                                                        draft.widgets[idx].h = max(0.015, min(1.0 - start.y, start.h + dh))
                                                    }
                                                    .onEnded { _ in dragStartRect = nil }
                                            )
                                    }
                                }
                                .frame(width: rw, height: rh)
                                .offset(x: rx, y: ry)
                            }
                        }
                    }
                }
                .aspectRatio(16.0 / 9.0, contentMode: .fit)
                .frame(maxWidth: .infinity)
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderStrong.swiftUIColor, lineWidth: 1))

                // Right Widget Inspector
                VStack(alignment: .leading, spacing: 8) {
                    Text("STAGE WIDGETS")
                        .font(.system(size: 10, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)

                    ScrollView {
                        VStack(spacing: 4) {
                            ForEach(draft.widgets.indices, id: \.self) { idx in
                                let w = draft.widgets[idx]
                                let isSel = w.widgetId == selectedWidgetId
                                HStack(spacing: 6) {
                                    Toggle("", isOn: $draft.widgets[idx].visible)
                                        .labelsHidden()
                                        .toggleStyle(.checkbox)
                                    Button {
                                        selectedWidgetId = w.widgetId
                                    } label: {
                                        HStack {
                                            Circle()
                                                .fill(colorFromHex(w.colorHex))
                                                .frame(width: 8, height: 8)
                                            Text(w.displayTitle)
                                                .font(.system(size: 11, weight: isSel ? .bold : .regular))
                                                .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                                .lineLimit(1)
                                            Spacer()
                                        }
                                    }
                                    .buttonStyle(.plain)
                                }
                                .padding(.horizontal, 7)
                                .padding(.vertical, 4)
                                .background(isSel ? BrandTokens.Surface.surfaceElevated.swiftUIColor : Color.clear)
                                .cornerRadius(5)
                            }
                        }
                    }
                    .frame(maxHeight: 165)

                    if let idx = selectedIndex {
                        Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)
                        Text(draft.widgets[idx].displayTitle)
                            .font(.system(size: 11.5, weight: .bold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)

                        HStack {
                            Text("Font Scale")
                                .font(.system(size: 10.5))
                            Slider(value: $draft.widgets[idx].fontScale, in: 0.6...2.0)
                            Text(String(format: "%.1f×", draft.widgets[idx].fontScale))
                                .font(.system(size: 10, design: .monospaced))
                                .frame(width: 32, alignment: .trailing)
                        }

                        HStack(spacing: 6) {
                            Text("Color")
                                .font(.system(size: 10.5))
                            TextField("#HEX", text: $draft.widgets[idx].colorHex)
                                .textFieldStyle(.roundedBorder)
                                .font(.system(size: 10.5, design: .monospaced))
                        }

                        Text(String(format: "Pos: %.0f%%, %.0f%%  Size: %.0f%% × %.0f%%",
                                    draft.widgets[idx].x * 100, draft.widgets[idx].y * 100,
                                    draft.widgets[idx].w * 100, draft.widgets[idx].h * 100))
                            .font(.system(size: 9.5, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                    }
                }
                .padding(10)
                .frame(width: 230)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(8)
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
            }
        }
        .padding(isEmbeddedInSettings ? 0 : 16)
        .frame(width: isEmbeddedInSettings ? nil : 860, height: isEmbeddedInSettings ? nil : 470)
        .background(isEmbeddedInSettings ? Color.clear : BrandTokens.Surface.surfacePanel.swiftUIColor)
        .onAppear {
            store.refreshStageLayout()
            draft = store.stageLayout
            if let first = draft.widgets.first {
                selectedWidgetId = first.widgetId
            }
        }
    }

    private func samplePreviewText(for widgetId: String) -> String {
        switch widgetId {
        case "current_slide": return "Amazing grace, how sweet the sound"
        case "next_slide": return "I once was lost, but now am found"
        case "clock": return "10:15:30"
        case "timer": return "05:00"
        case "notes": return "Acoustic guitar + pad only"
        case "stage_message": return "Pastor ready on stage left"
        case "progress_bar": return ""
        default: return widgetId
        }
    }
}
