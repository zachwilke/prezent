import SwiftUI

/// Tier 4.5: 1-Click Sunday Pre-Flight Check — calm, actionable readiness checklist covering SQLite library health,
/// schedule & missing media scan, CCLI license #, timers, screens, displays, sleep protection, and LAN firewall.
public struct PreflightCheckView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    private var failCount: Int { store.preflightChecks.filter { $0.status == .fail }.count }
    private var warnCount: Int { store.preflightChecks.filter { $0.status == .warn }.count }

    public var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack(spacing: 10) {
                Image(systemName: failCount > 0 ? "exclamationmark.triangle.fill" : (warnCount > 0 ? "checkmark.shield" : "checkmark.seal.fill"))
                    .font(.system(size: 18, weight: .bold))
                    .foregroundColor(failCount > 0
                                     ? BrandTokens.Semantic.tallyLive.swiftUIColor
                                     : (warnCount > 0 ? BrandTokens.Semantic.scriptureAmber.swiftUIColor : BrandTokens.Semantic.tallyPreview.swiftUIColor))
                VStack(alignment: .leading, spacing: 2) {
                    Text("Sunday Pre-Flight Check")
                        .font(.system(size: 15, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    Text(summaryLine)
                        .font(.system(size: 11.5))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }
                Spacer()
                Button {
                    store.runPreflightCheck()
                } label: {
                    Label("Re-Run", systemImage: "arrow.clockwise")
                }
                .controlSize(.small)

                Button("Done") { dismiss() }
                    .keyboardShortcut(.escape, modifiers: [])
            }

            PrezentBrandAccentLine()

            ScrollView {
                VStack(spacing: 8) {
                    ForEach(store.preflightChecks) { item in
                        HStack(alignment: .center, spacing: 12) {
                            Image(systemName: statusIcon(item.status))
                                .font(.system(size: 15, weight: .bold))
                                .foregroundColor(statusColor(item.status))
                                .frame(width: 22)

                            VStack(alignment: .leading, spacing: 2) {
                                HStack(spacing: 6) {
                                    Text(item.category.uppercased())
                                        .font(.system(size: 9, weight: .bold))
                                        .padding(.horizontal, 5)
                                        .padding(.vertical, 1.5)
                                        .background(statusColor(item.status).opacity(0.16))
                                        .foregroundColor(statusColor(item.status))
                                        .cornerRadius(4)
                                    Text(item.title)
                                        .font(.system(size: 12.5, weight: .semibold))
                                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                                }
                                Text(item.detail)
                                    .font(.system(size: 11))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                    .fixedSize(horizontal: false, vertical: true)
                            }

                            Spacer()

                            if !item.actionHint.isEmpty && item.status != .pass {
                                Button(actionLabel(for: item.actionHint)) {
                                    store.handlePreflightAction(item.actionHint)
                                }
                                .controlSize(.small)
                                .buttonStyle(.borderedProminent)
                                .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            }
                        }
                        .padding(10)
                        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                        .cornerRadius(8)
                        .overlay(
                            RoundedRectangle(cornerRadius: 8)
                                .stroke(item.status == .fail
                                        ? BrandTokens.Semantic.tallyLive.swiftUIColor.opacity(0.5)
                                        : BrandTokens.Surface.borderSubtle.swiftUIColor,
                                        lineWidth: 1)
                        )
                    }
                }
            }
        }
        .padding(16)
        .frame(width: 680, height: 470)
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
        .prezentAppearance(store: store)
        .onAppear {
            store.runPreflightCheck()
        }
    }

    private var summaryLine: String {
        if failCount == 0 && warnCount == 0 {
            return "All systems green — ready for worship!"
        }
        return "\(failCount) critical issue\(failCount == 1 ? "" : "s"), \(warnCount) advisory warning\(warnCount == 1 ? "" : "s")"
    }

    private func statusIcon(_ s: PreflightStatusLevel) -> String {
        switch s {
        case .pass: return "checkmark.circle.fill"
        case .warn: return "exclamationmark.triangle.fill"
        case .fail: return "xmark.octagon.fill"
        }
    }

    private func statusColor(_ s: PreflightStatusLevel) -> Color {
        switch s {
        case .pass: return BrandTokens.Semantic.tallyPreview.swiftUIColor
        case .warn: return BrandTokens.Semantic.scriptureAmber.swiftUIColor
        case .fail: return BrandTokens.Semantic.tallyLive.swiftUIColor
        }
    }

    private func actionLabel(for hint: String) -> String {
        switch hint {
        case "open_screens": return "Configure Screens…"
        case "open_settings_general": return "Open Settings…"
        case "open_network": return "Network Settings…"
        case "enable_keep_awake": return "Enable Keep-Awake"
        case "reset_timers": return "Reset Timers"
        case "fix_firewall": return "Open Firewall…"
        default: return "Inspect"
        }
    }
}

/// Tier 4.4: Volunteer Booth Lock / Safe Operate Mode Dialog (SHA-256 salted PIN protection)
public struct BoothLockSheetView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss

    @State private var pinInput: String = ""
    @State private var errorMessage: String = ""

    public var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack(spacing: 10) {
                Image(systemName: store.isBoothLocked ? "lock.shield.fill" : "lock.open.fill")
                    .font(.system(size: 18, weight: .bold))
                    .foregroundColor(store.isBoothLocked
                                     ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                                     : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                VStack(alignment: .leading, spacing: 2) {
                    Text(store.isBoothLocked ? "Unlock Volunteer Booth Mode" : "Enable Volunteer Booth Lock")
                        .font(.system(size: 14, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    Text(store.isBoothLocked
                         ? "Enter the booth PIN to re-enable destructive schedule, song, and theme edits."
                         : "Hides destructive delete/clear/settings buttons so volunteers can safely fire slides and timers.")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }

            if !store.isBoothLocked || store.boothLockHasPin {
                SecureField(store.isBoothLocked ? "Enter Booth PIN" : "Optional 4-6 digit PIN (leave empty for 1-click lock)", text: $pinInput)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit { performAction() }
            }

            if !errorMessage.isEmpty {
                Text(errorMessage)
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(BrandTokens.Semantic.tallyLive.swiftUIColor)
            }

            HStack {
                Button("Cancel") { dismiss() }
                    .keyboardShortcut(.escape, modifiers: [])
                Spacer()
                Button(store.isBoothLocked ? "Unlock Booth" : "Lock Booth") {
                    performAction()
                }
                .buttonStyle(.borderedProminent)
                .tint(store.isBoothLocked
                      ? BrandTokens.Semantic.tallyPreview.swiftUIColor
                      : BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                .keyboardShortcut(.return, modifiers: [])
            }
        }
        .padding(16)
        .frame(width: 420)
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
        .prezentAppearance(store: store)
    }

    private func performAction() {
        errorMessage = ""
        if store.isBoothLocked {
            if store.unlockBooth(pin: pinInput) {
                dismiss()
            } else {
                errorMessage = "Incorrect PIN. Please try again."
            }
        } else {
            store.lockBooth(pin: pinInput)
            dismiss()
        }
    }
}
