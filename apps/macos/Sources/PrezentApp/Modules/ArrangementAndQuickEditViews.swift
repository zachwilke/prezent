import SwiftUI

/// Compact Song Arrangement Bar mounted in the Show Canvas header:
/// lets operators switch non-destructive song arrangements (Master vs. Sunday 9 AM / Acoustic)
/// or visually click section chips to build & reorder an arrangement live!
public struct SongArrangementBar: View {
    @ObservedObject var store: EngineStore

    @State private var isEditingArrangement: Bool = false
    @State private var editingId: String = ""
    @State private var editingName: String = "Sunday Arrangement"
    @State private var sequenceGroups: [String] = []

    private var activeArrangementName: String {
        if store.activeArrangementId.isEmpty { return "Master" }
        return store.selectedItemArrangements.first(where: { $0.id == store.activeArrangementId })?.name ?? "Master"
    }

    private var activeThemeName: String {
        if store.selectedItemThemeId.isEmpty { return "Default Theme" }
        return store.themeConfigs.first(where: { $0.id == store.selectedItemThemeId })?.name ?? "Default Theme"
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 8) {
                // Arrangement Picker Pill
                Menu {
                    Button {
                        store.setActiveArrangement("")
                        isEditingArrangement = false
                    } label: {
                        HStack {
                            Text("Master Slide Order")
                            if store.activeArrangementId.isEmpty { Image(systemName: "checkmark") }
                        }
                    }

                    if !store.selectedItemArrangements.isEmpty {
                        Divider()
                        ForEach(store.selectedItemArrangements) { arr in
                            Button {
                                store.setActiveArrangement(arr.id)
                                isEditingArrangement = false
                            } label: {
                                HStack {
                                    Text("\(arr.name) (\(arr.effectiveSlideCount) slides)")
                                    if store.activeArrangementId == arr.id { Image(systemName: "checkmark") }
                                }
                            }
                        }
                    }

                    Divider()
                    Button("New Arrangement…") {
                        editingId = ""
                        editingName = "Sunday Service"
                        sequenceGroups = store.selectedItemMasterGroups.map(\.label)
                        isEditingArrangement = true
                    }
                    if let current = store.selectedItemArrangements.first(where: { $0.id == store.activeArrangementId }) {
                        Button("Edit “\(current.name)”…") {
                            editingId = current.id
                            editingName = current.name
                            sequenceGroups = current.groups
                            isEditingArrangement = true
                        }
                        Button("Delete “\(current.name)”", role: .destructive) {
                            store.deleteArrangement(current.id)
                            isEditingArrangement = false
                        }
                    }
                } label: {
                    HStack(spacing: 5) {
                        Image(systemName: "arrow.triangle.branch")
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        Text(activeArrangementName)
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                            .lineLimit(1)
                        Image(systemName: "chevron.down")
                            .font(.system(size: 8.5, weight: .bold))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                    }
                    .padding(.horizontal, 8)
                    .padding(.vertical, 3.5)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(5)
                    .overlay(
                        RoundedRectangle(cornerRadius: 5)
                            .stroke(store.activeArrangementId.isEmpty
                                    ? BrandTokens.Surface.borderSubtle.swiftUIColor
                                    : BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.6),
                                    lineWidth: 1)
                    )
                }
                .menuStyle(.borderlessButton)
                .fixedSize()

                // Quick Edit Arrangements toggle button
                Button {
                    if isEditingArrangement {
                        isEditingArrangement = false
                    } else if let current = store.selectedItemArrangements.first(where: { $0.id == store.activeArrangementId }) {
                        editingId = current.id
                        editingName = current.name
                        sequenceGroups = current.groups
                        isEditingArrangement = true
                    } else {
                        editingId = ""
                        editingName = "Sunday Service"
                        sequenceGroups = store.selectedItemMasterGroups.map(\.label)
                        isEditingArrangement = true
                    }
                } label: {
                    Image(systemName: isEditingArrangement ? "chevron.up.circle.fill" : "slider.horizontal.3")
                        .font(.system(size: 11))
                        .foregroundColor(isEditingArrangement ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textSecondary.swiftUIColor)
                }
                .buttonStyle(.plain)
                .help("Arrange song sections (Verse / Chorus / Bridge sequence)")

                // Compact preview of current section flow when collapsed
                if !isEditingArrangement,
                   let current = store.selectedItemArrangements.first(where: { $0.id == store.activeArrangementId }) {
                    ScrollView(.horizontal, showsIndicators: false) {
                        HStack(spacing: 4) {
                            ForEach(Array(current.groups.enumerated()), id: \.offset) { _, lbl in
                                let hex = colorHex(forGroup: lbl)
                                Text(lbl)
                                    .font(.system(size: 9.5, weight: .bold))
                                    .foregroundColor(.white)
                                    .padding(.horizontal, 6)
                                    .padding(.vertical, 2)
                                    .background(colorFromHex(hex).opacity(0.88))
                                    .cornerRadius(4)
                            }
                        }
                    }
                }

                Spacer(minLength: 4)

                // Quick Theme Switcher / Designer Launcher Pill
                Menu {
                    Button {
                        store.applyThemeToCurrentItem("")
                    } label: {
                        HStack {
                            Text("Default Sanctuary Theme")
                            if store.selectedItemThemeId.isEmpty { Image(systemName: "checkmark") }
                        }
                    }
                    Divider()
                    ForEach(store.themeConfigs) { th in
                        Button {
                            store.applyThemeToCurrentItem(th.id)
                        } label: {
                            HStack {
                                Text(th.name)
                                if store.selectedItemThemeId == th.id { Image(systemName: "checkmark") }
                            }
                        }
                    }
                    Divider()
                    Button("Open Visual Theme Designer…") {
                        store.showThemeDesigner = true
                    }
                } label: {
                    HStack(spacing: 4) {
                        Image(systemName: "paintbrush.pointed.fill")
                            .font(.system(size: 9.5))
                            .foregroundColor(BrandTokens.BrandAccents.prismCoral.swiftUIColor)
                        Text(activeThemeName)
                            .font(.system(size: 10.5, weight: .medium))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .lineLimit(1)
                    }
                    .padding(.horizontal, 7)
                    .padding(.vertical, 3.5)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(5)
                    .overlay(RoundedRectangle(cornerRadius: 5).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                }
                .menuStyle(.borderlessButton)
                .fixedSize()
                .help("Assign a visual theme to this song or open the Theme Designer")

                // Quick Inline Slide Edit Button
                Button {
                    store.openQuickEditForCurrentSlide()
                } label: {
                    HStack(spacing: 4) {
                        Image(systemName: "pencil")
                            .font(.system(size: 10, weight: .semibold))
                        Text("Quick Edit")
                            .font(.system(size: 10.5, weight: .medium))
                    }
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .padding(.horizontal, 7)
                    .padding(.vertical, 3.5)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(5)
                    .overlay(RoundedRectangle(cornerRadius: 5).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                }
                .buttonStyle(.plain)
                .help("Quick Edit selected or live slide without leaving Show mode (⌘E)")
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 5)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor.opacity(0.65))

            if isEditingArrangement {
                VStack(alignment: .leading, spacing: 8) {
                    HStack(spacing: 8) {
                        Text("Name:")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        TextField("Arrangement Name", text: $editingName)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(size: 11.5))
                            .frame(maxWidth: 200)
                        Spacer()
                        Button("Cancel") { isEditingArrangement = false }
                            .controlSize(.small)
                        Button("Save Arrangement") {
                            store.saveArrangement(id: editingId, name: editingName, groups: sequenceGroups, setAsDefault: true)
                            isEditingArrangement = false
                        }
                        .controlSize(.small)
                        .buttonStyle(.borderedProminent)
                        .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        .disabled(sequenceGroups.isEmpty || editingName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                    }

                    // Row 1: Available Master Sections (click to append)
                    HStack(spacing: 6) {
                        Text("Add Section:")
                            .font(.system(size: 10.5, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        ScrollView(.horizontal, showsIndicators: false) {
                            HStack(spacing: 5) {
                                ForEach(store.selectedItemMasterGroups) { grp in
                                    Button {
                                        sequenceGroups.append(grp.label)
                                    } label: {
                                        HStack(spacing: 4) {
                                            Image(systemName: "plus")
                                                .font(.system(size: 8.5, weight: .bold))
                                            Text(grp.label)
                                                .font(.system(size: 10.5, weight: .semibold))
                                        }
                                        .foregroundColor(.white)
                                        .padding(.horizontal, 7)
                                        .padding(.vertical, 3)
                                        .background(colorFromHex(grp.colorHex))
                                        .cornerRadius(4)
                                    }
                                    .buttonStyle(.plain)
                                }
                            }
                        }
                    }

                    // Row 2: Active Ordered Sequence (click arrows to reorder, × to remove)
                    HStack(spacing: 6) {
                        Text("Play Order:")
                            .font(.system(size: 10.5, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                        ScrollView(.horizontal, showsIndicators: false) {
                            HStack(spacing: 5) {
                                ForEach(Array(sequenceGroups.enumerated()), id: \.offset) { idx, lbl in
                                    HStack(spacing: 3) {
                                        if idx > 0 {
                                            Button {
                                                sequenceGroups.swapAt(idx, idx - 1)
                                            } label: {
                                                Image(systemName: "chevron.left")
                                                    .font(.system(size: 8, weight: .bold))
                                                    .foregroundColor(.white.opacity(0.8))
                                            }
                                            .buttonStyle(.plain)
                                        }
                                        Text(lbl)
                                            .font(.system(size: 10.5, weight: .bold))
                                            .foregroundColor(.white)
                                        if idx + 1 < sequenceGroups.count {
                                            Button {
                                                sequenceGroups.swapAt(idx, idx + 1)
                                            } label: {
                                                Image(systemName: "chevron.right")
                                                    .font(.system(size: 8, weight: .bold))
                                                    .foregroundColor(.white.opacity(0.8))
                                            }
                                            .buttonStyle(.plain)
                                        }
                                        Button {
                                            sequenceGroups.remove(at: idx)
                                        } label: {
                                            Image(systemName: "xmark")
                                                .font(.system(size: 8, weight: .bold))
                                                .foregroundColor(.white.opacity(0.85))
                                        }
                                        .buttonStyle(.plain)
                                    }
                                    .padding(.horizontal, 7)
                                    .padding(.vertical, 3.5)
                                    .background(colorFromHex(colorHex(forGroup: lbl)))
                                    .cornerRadius(5)
                                }
                            }
                        }
                    }
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 8)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
            }

            Divider().overlay(BrandTokens.Surface.borderSubtle.swiftUIColor)
        }
        .onChange(of: store.selectedItemId) { _, _ in
            isEditingArrangement = false
        }
    }

    private func colorHex(forGroup label: String) -> String {
        store.selectedItemMasterGroups.first(where: { $0.label.caseInsensitiveCompare(label) == .orderedSame })?.colorHex ?? "#4F46E5"
    }
}

/// Fast Inline Slide Editor — fixes typos, section labels, badge colors, and stage notes live on air
/// without leaving Show mode. Edits the master slide so repeated sections in an arrangement sync automatically!
public struct QuickSlideEditSheet: View {
    @ObservedObject var store: EngineStore
    let slide: SlideModel
    @Environment(\.dismiss) private var dismiss

    @State private var text: String = ""
    @State private var secondaryText: String = ""
    @State private var chordsText: String = ""
    @State private var groupLabel: String = ""
    @State private var groupColorHex: String = "#4F46E5"
    @State private var notes: String = ""
    @State private var autoAdvanceSeconds: Int = 0
    @State private var hasTransitionOverride: Bool = false
    @State private var transitionKind: TransitionKindOption = .dissolve
    @State private var transitionDurationMs: Int = 220

    private let sectionPresets: [(label: String, hex: String)] = [
        ("Verse 1", "#4F46E5"),
        ("Verse 2", "#4F46E5"),
        ("Pre-Chorus", "#EC4899"),
        ("Chorus", "#10B981"),
        ("Bridge", "#F59E0B"),
        ("Tag", "#06B6D4"),
        ("Outro", "#8B5CF6"),
        ("Blank", "#475569"),
    ]

    public var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Image(systemName: "pencil.line")
                    .font(.system(size: 14, weight: .bold))
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                VStack(alignment: .leading, spacing: 1) {
                    Text("Quick Edit Slide #\(slide.index + 1)")
                        .font(.system(size: 13.5, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    Text("Updates live output and all repeated arrangement occurrences instantly")
                        .font(.system(size: 10.5))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }
                Spacer()
                Button("Cancel") { dismiss() }
                    .keyboardShortcut(.escape, modifiers: [])
            }

            // Section label & color preset chips
            HStack(spacing: 8) {
                TextField("Section Label", text: $groupLabel)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 12, weight: .semibold))
                    .frame(width: 145)

                ScrollView(.horizontal, showsIndicators: false) {
                    HStack(spacing: 4) {
                        ForEach(sectionPresets, id: \.label) { p in
                            Button {
                                groupLabel = p.label
                                groupColorHex = p.hex
                            } label: {
                                Text(p.label)
                                    .font(.system(size: 10, weight: .bold))
                                    .foregroundColor(.white)
                                    .padding(.horizontal, 6)
                                    .padding(.vertical, 3)
                                    .background(colorFromHex(p.hex).opacity(groupLabel == p.label ? 1.0 : 0.55))
                                    .cornerRadius(4)
                            }
                            .buttonStyle(.plain)
                        }
                    }
                }
            }

            ScrollView {
                VStack(alignment: .leading, spacing: 10) {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("Primary Slide Text")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        TextEditor(text: $text)
                            .font(.system(size: 14, weight: .medium))
                            .frame(minHeight: 86)
                            .padding(5)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(7)
                            .overlay(RoundedRectangle(cornerRadius: 7).stroke(BrandTokens.Surface.borderStrong.swiftUIColor, lineWidth: 1))
                    }

                    VStack(alignment: .leading, spacing: 4) {
                        Text("Secondary Language / Bilingual Translation (Optional)")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        TextEditor(text: $secondaryText)
                            .font(.system(size: 12.5))
                            .frame(minHeight: 54)
                            .padding(5)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(7)
                            .overlay(RoundedRectangle(cornerRadius: 7).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                    }

                    VStack(alignment: .leading, spacing: 4) {
                        HStack {
                            Text("Musician Chords (ChordPro e.g. [G]Amazing [C]grace — shown on /stage?mode=chords)")
                                .font(.system(size: 10.5, weight: .semibold))
                                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            Spacer()
                            if !chordsText.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
                                Text("Nashville: \(store.transposeChordPro(chordsText, semitones: 0, nashvilleMode: true).prefix(34))")
                                    .font(.system(size: 9.5, design: .monospaced))
                                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                                    .lineLimit(1)
                            }
                        }
                        TextEditor(text: $chordsText)
                            .font(.system(size: 12, design: .monospaced))
                            .frame(minHeight: 52)
                            .padding(5)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(7)
                            .overlay(RoundedRectangle(cornerRadius: 7).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                    }

                    VStack(alignment: .leading, spacing: 4) {
                        Text("Stage Display Speaker / Band Notes")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        TextField("e.g. Acoustic guitar + pad only, repeat chorus 2x…", text: $notes)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(size: 12))
                    }

                    HStack(spacing: 10) {
                        Image(systemName: "timer")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        Text("Auto-Advance:")
                            .font(.system(size: 11.5, weight: .semibold))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        Stepper(value: $autoAdvanceSeconds, in: 0...300) {
                            Text(autoAdvanceSeconds == 0 ? "Off" : "\(autoAdvanceSeconds)s")
                                .font(.system(size: 11.5, weight: .bold, design: .monospaced))
                                .foregroundColor(autoAdvanceSeconds > 0 ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                        }
                        Spacer()
                        Toggle("Custom Transition", isOn: $hasTransitionOverride)
                            .toggleStyle(.checkbox)
                            .font(.system(size: 11, weight: .semibold))
                    }
                    .padding(.horizontal, 10)
                    .padding(.vertical, 6)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(6)

                    if hasTransitionOverride {
                        HStack(spacing: 10) {
                            Picker("Effect", selection: $transitionKind) {
                                ForEach(TransitionKindOption.allCases) { opt in
                                    Text(opt.title).tag(opt)
                                }
                            }
                            .frame(width: 220)
                            .controlSize(.small)

                            Stepper("Duration: \(transitionDurationMs) ms", value: $transitionDurationMs, in: 0...3000, step: 50)
                                .font(.system(size: 11, design: .monospaced))
                        }
                        .padding(.horizontal, 10)
                        .padding(.vertical, 6)
                        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                        .cornerRadius(6)
                    }
                }
            }

            HStack {
                Button("Insert Blank Slide After") {
                    store.insertSlide(
                        itemId: slide.itemId,
                        atMasterIndex: slide.masterIndex + 1,
                        groupLabel: groupLabel,
                        groupColorHex: groupColorHex,
                        text: "",
                        notes: ""
                    )
                    dismiss()
                }
                .controlSize(.small)

                Spacer()

                Button {
                    saveAndClose()
                } label: {
                    Label("Update Live (⌘↩)", systemImage: "bolt.fill")
                }
                .buttonStyle(.borderedProminent)
                .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .keyboardShortcut(.return, modifiers: .command)
            }
        }
        .padding(16)
        .frame(width: 600, height: 560)
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
        .prezentAppearance(store: store)
        .onAppear {
            text = slide.text
            secondaryText = slide.secondaryText
            chordsText = slide.chordsText
            groupLabel = slide.groupLabel
            groupColorHex = slide.groupColorHex.isEmpty ? "#4F46E5" : slide.groupColorHex
            notes = slide.notes
            autoAdvanceSeconds = store.getSlideAutoAdvance(itemId: slide.itemId, masterSlideIndex: slide.masterIndex)
            hasTransitionOverride = slide.hasTransitionOverride
            transitionKind = TransitionKindOption(rawValue: slide.transitionKind) ?? store.transitionKind
            transitionDurationMs = slide.transitionDurationMs > 0 ? slide.transitionDurationMs : store.slideTransitionMs
        }
    }

    private func saveAndClose() {
        store.updateSlideDetails(
            itemId: slide.itemId,
            masterSlideIndex: slide.masterIndex,
            text: text,
            groupLabel: groupLabel,
            groupColorHex: groupColorHex,
            notes: notes
        )
        store.updateSlideBilingualAndChords(
            itemId: slide.itemId,
            masterSlideIndex: slide.masterIndex,
            secondaryText: secondaryText,
            chordsText: chordsText
        )
        store.setSlideAutoAdvance(
            itemId: slide.itemId,
            masterSlideIndex: slide.masterIndex,
            seconds: autoAdvanceSeconds
        )
        store.setSlideTransition(
            itemId: slide.itemId,
            masterSlideIndex: slide.masterIndex,
            hasOverride: hasTransitionOverride,
            kind: transitionKind,
            durationMs: transitionDurationMs
        )
        dismiss()
    }
}
