import AppKit
import SwiftUI

/// Always-visible warnings under the top bar: library not being saved, projector lost, and the
/// result of the last action that failed. The first two cannot be dismissed while they are true.
public struct OperatorStatusBanners: View {
    @ObservedObject var store: EngineStore

    public var body: some View {
        VStack(spacing: 0) {
            if !store.persistenceWarning.isEmpty {
                bannerRow(
                    icon: "externaldrive.badge.exclamationmark",
                    text: store.persistenceWarning,
                    background: BrandTokens.Semantic.tallyLive.swiftUIColor,
                    // Starter content only enters a temporary session when the operator asks for it.
                    actionTitle: store.canLoadSampleContent ? "Load sample content" : nil,
                    action: { store.loadSampleContentIntoTemporarySession() }
                )
            }
            if !store.rendererWarning.isEmpty {
                bannerRow(
                    icon: "display.trianglebadge.exclamationmark",
                    text: store.rendererWarning,
                    background: BrandTokens.Semantic.tallyLive.swiftUIColor
                )
            }
            if !store.audienceOutputWarning.isEmpty {
                bannerRow(
                    icon: "tv.slash.fill",
                    text: store.audienceOutputWarning,
                    background: BrandTokens.Semantic.warningOrange.swiftUIColor
                )
            }
            if store.stageServerRunning && store.firewallDiagnosis.isBlocking {
                bannerRow(
                    icon: "exclamationmark.shield.fill",
                    text: store.firewallDiagnosis.summary,
                    background: BrandTokens.Semantic.warningOrange.swiftUIColor,
                    actionTitle: store.firewallDiagnosis.canAutoFix
                        ? (store.isFixingFirewall ? "Updating Firewall…" : "Allow in Firewall…")
                        : "Firewall Settings…",
                    action: {
                        if store.firewallDiagnosis.canAutoFix {
                            store.fixFirewallForPhoneRemote()
                        } else {
                            store.openSystemFirewallSettings()
                        }
                    }
                )
            }
            if !store.operatorNotice.isEmpty {
                bannerRow(
                    icon: "exclamationmark.bubble.fill",
                    text: store.operatorNotice,
                    background: BrandTokens.BrandAccents.prismIndigo.swiftUIColor,
                    actionTitle: store.operatorNoticeRevealPath.isEmpty ? nil : "Reveal in Finder",
                    action: { store.revealInFinder(store.operatorNoticeRevealPath) },
                    onDismiss: { store.operatorNotice = "" }
                )
            }
        }
    }

    private func bannerRow(
        icon: String,
        text: String,
        background: Color,
        actionTitle: String? = nil,
        action: @escaping () -> Void = {},
        onDismiss: (() -> Void)? = nil
    ) -> some View {
        HStack(alignment: .firstTextBaseline, spacing: 8) {
            Image(systemName: icon)
                .font(.system(size: 12, weight: .bold))
            Text(text)
                .font(.system(size: 12, weight: .semibold))
                .fixedSize(horizontal: false, vertical: true)
                .textSelection(.enabled)
            Spacer(minLength: 8)
            if let actionTitle {
                Button(actionTitle, action: action)
                    .buttonStyle(.plain)
                    .font(.system(size: 11, weight: .bold))
                    .padding(.horizontal, 8)
                    .padding(.vertical, 2)
                    .background(Color.white.opacity(0.22))
                    .cornerRadius(4)
            }
            if let onDismiss {
                Button(action: onDismiss) {
                    Image(systemName: "xmark")
                        .font(.system(size: 10, weight: .bold))
                }
                .buttonStyle(.plain)
                .help("Dismiss")
            }
        }
        .foregroundColor(.white)
        .padding(.horizontal, 14)
        .padding(.vertical, 6)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(background)
    }
}

/// Shown instead of the workspace when the library could not be opened at launch. Nothing else
/// in the window is reachable until the operator picks one of the options.
public struct LibraryOpenFailureView: View {
    @ObservedObject var store: EngineStore
    let failure: LibraryOpenFailureModel

    public var body: some View {
        VStack(spacing: 18) {
            Image(systemName: "externaldrive.badge.exclamationmark")
                .font(.system(size: 44, weight: .semibold))
                .foregroundColor(BrandTokens.Semantic.tallyLive.swiftUIColor)

            Text("Prezent could not open your library")
                .font(.system(size: 22, weight: .bold))
                .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)

            VStack(alignment: .leading, spacing: 8) {
                Text(failure.reason)
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    .fixedSize(horizontal: false, vertical: true)
                    .textSelection(.enabled)
                if !failure.guidance.isEmpty {
                    Text(failure.guidance)
                        .font(.system(size: 12.5))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                }
                if !failure.path.isEmpty {
                    Text(failure.path)
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                        .textSelection(.enabled)
                }
            }
            .padding(14)
            .frame(maxWidth: 620, alignment: .leading)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
            .cornerRadius(8)
            .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Semantic.tallyLive.swiftUIColor.opacity(0.6), lineWidth: 1))

            Text("Your songs, schedules and settings live in this file. Nothing has been changed or deleted. Choose how to continue:")
                .font(.system(size: 12))
                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                .multilineTextAlignment(.center)
                .frame(maxWidth: 620)

            VStack(alignment: .leading, spacing: 12) {
                choiceRow(
                    title: "Quit Prezent",
                    detail: "Fix the problem described above, then open Prezent again.",
                    systemImage: "power",
                    tint: BrandTokens.BrandAccents.prismCyan.swiftUIColor
                ) {
                    NSApplication.shared.terminate(nil)
                }

                if failure.canQuarantine {
                    choiceRow(
                        title: failure.quarantineWarning.isEmpty
                            ? "Move the damaged library aside and start a new one"
                            : "Move the library aside and start a new one (last resort)",
                        detail: (failure.quarantineWarning.isEmpty ? "" : "WARNING: \(failure.quarantineWarning) ")
                            + "The current file is kept next to the new one, renamed “….corrupt-<date>”. You start with an empty library that saves normally.",
                        systemImage: "tray.and.arrow.up.fill",
                        tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor
                    ) {
                        store.quarantineLibraryAndStartNew()
                    }
                }

                choiceRow(
                    title: "Continue without saving (temporary session)",
                    detail: "Start empty: your library is not loaded and nothing from this session is kept when Prezent quits. A red warning stays visible the whole time; built-in sample content can be loaded from it if you want something to show.",
                    systemImage: "exclamationmark.triangle.fill",
                    tint: BrandTokens.Semantic.tallyLive.swiftUIColor
                ) {
                    store.continueWithTemporarySession()
                }
            }
            .frame(maxWidth: 620)
        }
        .padding(32)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
    }

    private func choiceRow(title: String, detail: String, systemImage: String, tint: Color, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(alignment: .top, spacing: 12) {
                Image(systemName: systemImage)
                    .font(.system(size: 16, weight: .semibold))
                    .foregroundColor(tint)
                    .frame(width: 24)
                VStack(alignment: .leading, spacing: 3) {
                    Text(title)
                        .font(.system(size: 13.5, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    Text(detail)
                        .font(.system(size: 11.5))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                        .multilineTextAlignment(.leading)
                }
                Spacer(minLength: 0)
            }
            .padding(12)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
            .cornerRadius(8)
            .overlay(RoundedRectangle(cornerRadius: 8).stroke(tint.opacity(0.55), lineWidth: 1))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }
}

/// Stage display + phone remote links for the running LAN server, with the access code the
/// remote and /v1 API now require.
public struct RemoteAccessLinksView: View {
    @ObservedObject var store: EngineStore
    var compact: Bool = false

    public var body: some View {
        if store.stageServerRunning {
            VStack(alignment: .leading, spacing: 5) {
                linkRow(label: "Stage display", url: store.stageDisplayURL, copyTooltip: "Copy stage display link")
                if store.remoteControlURL.isEmpty {
                    Text("Remote access code unavailable — phone remotes and the /v1 API cannot connect.")
                        .font(.system(size: 10.5, weight: .semibold))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                } else {
                    linkRow(label: "Phone remote", url: store.remoteControlURL, copyTooltip: "Copy remote link (includes the access code)")
                }
                HStack(spacing: 6) {
                    // The link is plain http: the code can be read by anyone on the same network.
                    Text(compact
                         ? "The code is sent unencrypted on the local network — generate a new one if it leaks."
                         : "Anyone with the remote link can control the show; the /v1 API uses the same code. The code travels unencrypted over the local network — use “Generate new code” if it leaks.")
                        .font(.system(size: compact ? 9.5 : 10.5))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                    Spacer(minLength: 4)
                    if compact {
                        BoothIconButton(
                            systemImage: "qrcode",
                            label: "QR",
                            tooltip: "Show scannable Phone Remote QR code"
                        ) {
                            store.showPhoneRemotePopover = true
                        }
                    }
                    BoothIconButton(
                        systemImage: "arrow.triangle.2.circlepath",
                        label: "Generate new code",
                        tooltip: "Replace the remote access code (disconnects existing remotes)",
                        disabled: store.stageServerBusy
                    ) {
                        store.confirmAndRegenerateRemoteAccessToken()
                    }
                }
            }
        }
    }

    private func linkRow(label: String, url: String, copyTooltip: String) -> some View {
        HStack(spacing: 6) {
            Text(label)
                .font(.system(size: 10.5, weight: .semibold))
                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                .frame(width: compact ? 78 : 96, alignment: .leading)
            Text(url)
                .font(.system(size: compact ? 10 : 11, design: .monospaced))
                .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .lineLimit(1)
                .truncationMode(.middle)
                .textSelection(.enabled)
            Spacer(minLength: 4)
            BoothIconButton(systemImage: "doc.on.doc", tooltip: copyTooltip) {
                store.copyToClipboard(url)
            }
        }
    }
}

/// Top-bar access to the last notices (failed actions, renderer problems, import results, where a
/// recording was saved), so a banner that was dismissed or replaced can still be read.
public struct OperatorNoticeHistoryButton: View {
    @ObservedObject var store: EngineStore
    @State private var showHistory = false

    private static let timeFormatter: DateFormatter = {
        let formatter = DateFormatter()
        formatter.dateStyle = .none
        formatter.timeStyle = .medium
        return formatter
    }()

    public var body: some View {
        BoothIconButton(
            systemImage: "list.bullet.rectangle",
            label: "\(store.noticeLog.count)",
            tooltip: "Recent notices (last \(OperatorSafety.noticeHistoryLimit))"
        ) {
            showHistory = true
        }
        .popover(isPresented: $showHistory, arrowEdge: .bottom) {
            VStack(alignment: .leading, spacing: 8) {
                Text("Recent notices")
                    .font(.system(size: 12.5, weight: .bold))
                ScrollView {
                    VStack(alignment: .leading, spacing: 8) {
                        ForEach(store.noticeLog.reversed()) { entry in
                            VStack(alignment: .leading, spacing: 2) {
                                Text(Self.timeFormatter.string(from: entry.date))
                                    .font(.system(size: 10, weight: .semibold, design: .monospaced))
                                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                Text(entry.text)
                                    .font(.system(size: 11.5))
                                    .fixedSize(horizontal: false, vertical: true)
                                    .textSelection(.enabled)
                                if !entry.revealPath.isEmpty {
                                    Button("Reveal in Finder") { store.revealInFinder(entry.revealPath) }
                                        .font(.system(size: 11))
                                }
                            }
                            .frame(maxWidth: .infinity, alignment: .leading)
                        }
                    }
                }
                .frame(maxHeight: 320)
            }
            .padding(14)
            .frame(width: 420)
            .environment(\.prezentPalette, store.palette)
            .preferredColorScheme(store.appearanceMode.preferredColorScheme)
        }
    }
}
