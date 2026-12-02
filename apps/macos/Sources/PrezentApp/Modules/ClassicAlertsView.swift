import SwiftUI

/// EasyWorship-Mirrored 3-Tab Alerts Window (Ctrl+N / Ctrl+M / Ctrl+F):
/// 1. Nursery Alerts (code + auto-remove timer + position)
/// 2. Live Message Alerts (Main & Alternate Output scrolling ticker)
/// 3. Foldback Alerts (Private Stage messages + Foldback Clock)
public struct ClassicAlertsView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss
    @State private var messageTarget: String = "Main & Alternate"

    public var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                PrezentPrismMark(size: 24)
                Text("Alerts")
                    .font(.system(size: 15, weight: .bold))
                Spacer()
                HStack(spacing: 2) {
                    ForEach(ClassicAlertTab.allCases) { tab in
                        let active = store.activeAlertTab == tab
                        Button(action: { store.activeAlertTab = tab }) {
                            HStack(spacing: 5) {
                                Image(systemName: tab.icon)
                                    .font(.system(size: 10.5, weight: .semibold))
                                Text(tab.rawValue)
                                    .font(.system(size: 11.5, weight: active ? .bold : .medium))
                            }
                            .foregroundColor(active ? BrandTokens.Semantic.scriptureAmber.swiftUIColor : BrandTokens.BoothDark.textSecondary.swiftUIColor)
                            .padding(.horizontal, 10)
                            .padding(.vertical, 5)
                            .background(active ? BrandTokens.BoothDark.surfaceElevated.swiftUIColor : Color.clear)
                            .cornerRadius(6)
                        }
                        .buttonStyle(.plain)
                    }
                }
                .padding(3)
                .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
                .cornerRadius(8)
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1))

                Spacer()
                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            VStack(alignment: .leading, spacing: 14) {
                switch store.activeAlertTab {
                case .nursery:  nurseryTab
                case .message:  messageTab
                case .foldback: foldbackTab
                }
            }
            .padding(18)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
            .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)
        }
        .preferredColorScheme(.dark)
        .frame(width: 580, height: 340)
    }

    private var nurseryTab: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("NURSERY / PARENT CALLOUT (LAYER 7)")
                .font(.system(size: 10.5, weight: .bold))
                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)

            HStack(spacing: 10) {
                Text("Tag / Code #").font(.system(size: 12)).frame(width: 110, alignment: .leading)
                TextField("e.g. 104 or B-12", text: $store.nurseryAlertCode)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(size: 14, weight: .bold, design: .monospaced))
            }

            HStack(spacing: 10) {
                Text("Screen Location").font(.system(size: 12)).frame(width: 110, alignment: .leading)
                Picker("", selection: $store.nurseryAlertPosition) {
                    Text("Top Right").tag("Top Right")
                    Text("Top Left").tag("Top Left")
                    Text("Bottom Right").tag("Bottom Right")
                    Text("Bottom Left").tag("Bottom Left")
                }
                .labelsHidden()
                .frame(width: 150)

                Spacer()

                Text("Auto-Remove").font(.system(size: 11.5)).foregroundColor(BrandTokens.BoothDark.textSecondary.swiftUIColor)
                Picker("", selection: $store.nurseryAlertAutoRemoveSeconds) {
                    Text("00:15").tag(15)
                    Text("00:30").tag(30)
                    Text("00:45").tag(45)
                    Text("01:00").tag(60)
                    Text("Manual").tag(0)
                }
                .labelsHidden()
                .frame(width: 90)
            }

            Spacer()

            HStack {
                BoothIconButton(systemImage: "xmark.circle", label: "Clear Alert", tooltip: "Clear Active Nursery Alert (F6)") {
                    store.clearMessageLayer()
                }
                Spacer()
                BoothIconButton(
                    systemImage: "figure.and.child.holdinghands",
                    label: "Show Nursery #\(store.nurseryAlertCode)",
                    tooltip: "Display Nursery Tag on Audience Output",
                    tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor,
                    isProminent: true
                ) {
                    store.fireMessage("Nursery Alert: #\(store.nurseryAlertCode)", autoClearSeconds: Int32(store.nurseryAlertAutoRemoveSeconds))
                }
            }
        }
    }

    private var messageTab: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("LIVE MESSAGE ALERT (MAIN & ALTERNATE OUTPUT)")
                .font(.system(size: 10.5, weight: .bold))
                .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)

            TextField("Type announcement or parking notice…", text: $store.messageAlertText)
                .textFieldStyle(.roundedBorder)

            HStack(spacing: 10) {
                Text("Output Target").font(.system(size: 12)).frame(width: 105, alignment: .leading)
                Picker("", selection: $messageTarget) {
                    Text("Main Output").tag("Main Output")
                    Text("Alternate / Stream").tag("Alternate / Stream")
                    Text("Main & Alternate").tag("Main & Alternate")
                }
                .labelsHidden()
                .frame(width: 165)

                Spacer()

                Picker("", selection: $store.messageAlertPosition) {
                    Text("Bottom Banner").tag("Bottom Banner")
                    Text("Top Banner").tag("Top Banner")
                }
                .labelsHidden()
                .frame(width: 140)
            }

            HStack(spacing: 10) {
                Text("Scroll Speed").font(.system(size: 12)).frame(width: 105, alignment: .leading)
                Slider(value: $store.messageAlertScrollSpeed, in: 0.1...1.0)
                Text("\(Int(store.messageAlertScrollSpeed * 100))%")
                    .font(.system(size: 11, design: .monospaced))
                    .frame(width: 40, alignment: .trailing)
            }

            Spacer()

            HStack {
                BoothIconButton(systemImage: "xmark.circle", label: "Clear", tooltip: "Clear Message Alert (F6)") {
                    store.clearMessageLayer()
                }
                Spacer()
                BoothIconButton(
                    systemImage: "megaphone.fill",
                    label: "Show Message Alert",
                    tooltip: "Display Message Banner on Output",
                    tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                    isProminent: true
                ) {
                    store.fireMessage(store.messageAlertText, autoClearSeconds: 30)
                }
            }
        }
    }

    private var foldbackTab: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("FOLDBACK / STAGE DISPLAY PRIVATE ALERT")
                .font(.system(size: 10.5, weight: .bold))
                .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)

            TextField("Private note to worship team or speaker…", text: $store.foldbackAlertText)
                .textFieldStyle(.roundedBorder)

            HStack(spacing: 10) {
                Text("Foldback Clock").font(.system(size: 12)).frame(width: 105, alignment: .leading)
                Picker("", selection: $store.foldbackClockFormat) {
                    Text("12h (hh:mm am/pm)").tag("hh:mm am/pm")
                    Text("12h + Sec (hh:mm:ss)").tag("hh:mm:ss am/pm")
                    Text("24h (HH:mm)").tag("HH:mm")
                    Text("24h + Sec (HH:mm:ss)").tag("HH:mm:ss")
                }
                .labelsHidden()
                .frame(width: 185)
                Spacer()
                BoothIconButton(systemImage: "timer", label: "Intervals", tooltip: "Configure Service Intervals in Settings") {
                    dismiss()
                    store.openSettings(tab: .screens)
                }
            }

            Spacer()

            HStack {
                BoothIconButton(systemImage: "xmark.circle", label: "Clear Stage", tooltip: "Clear Private Foldback Alert") {
                    store.setStageMessage("")
                }
                Spacer()
                BoothIconButton(
                    systemImage: "paperplane.fill",
                    label: "Send to Foldback",
                    tooltip: "Display Private Alert on Stage / Foldback Screens Only",
                    tint: BrandTokens.Semantic.tallyPreview.swiftUIColor,
                    isProminent: true
                ) {
                    store.setStageMessage(store.foldbackAlertText)
                }
            }
        }
    }
}
