import AppKit
import CoreImage
import SwiftUI

/// Renders crisp, pixel-snapped ISO/IEC 18004 QR codes locally using Apple's built-in CoreImage filter
/// (zero network calls, zero third-party dependencies).
public enum PrezentQRCodeGenerator {
    private static let context = CIContext(options: [.useSoftwareRenderer: false])

    public static func makeQRImage(for text: String, size: CGFloat = 220) -> NSImage? {
        guard !text.isEmpty,
              let data = text.data(using: .utf8),
              let filter = CIFilter(name: "CIQRCodeGenerator") else {
            return nil
        }
        filter.setValue(data, forKey: "inputMessage")
        filter.setValue("M", forKey: "inputCorrectionLevel")
        guard let output = filter.outputImage else { return nil }

        let extent = output.extent.integral
        guard extent.width > 0, extent.height > 0 else { return nil }
        let targetPx = max(64.0, size * 2.0)
        let scale = max(1.0, floor(targetPx / max(extent.width, extent.height)))
        let scaled = output.transformed(by: CGAffineTransform(scaleX: scale, y: scale))
        guard let cgImage = context.createCGImage(scaled, from: scaled.extent) else { return nil }

        let img = NSImage(cgImage: cgImage, size: NSSize(width: size, height: size))
        img.isTemplate = false
        return img
    }
}

public enum PhoneRemoteQRTarget: String, CaseIterable, Identifiable {
    case remote = "Phone Remote"
    case stage = "Stage Display"
    case chords = "Chords"
    case captions = "Captions"

    public var id: String { rawValue }
}

/// Interactive Wi-Fi Phone Remote & Stage Display QR pairing card.
/// Off by default — starts the local LAN HTTP server only when the operator turns it on.
public struct PhoneRemoteQRPanelView: View {
    @ObservedObject var store: EngineStore
    var isPopover: Bool = false

    @State private var target: PhoneRemoteQRTarget = .remote
    @State private var copiedFeedback: Bool = false

    public init(store: EngineStore, isPopover: Bool = false) {
        self.store = store
        self.isPopover = isPopover
    }

    private var activeURL: String {
        switch target {
        case .remote:   return store.remoteControlURL
        case .stage:    return store.stageDisplayURL
        case .chords:   return store.musicianChordsURL
        case .captions: return store.liveCaptionsURL
        }
    }

    private var hasLanHost: Bool {
        let h = store.stageServerHost.trimmingCharacters(in: .whitespacesAndNewlines)
        return !h.isEmpty && h != "localhost" && h != "127.0.0.1"
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            // Header row with server state & primary on/off switch
            HStack(spacing: 8) {
                Image(systemName: "qrcode")
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundColor(store.stageServerRunning
                                     ? BrandTokens.BrandAccents.prismCyan.swiftUIColor
                                     : BrandTokens.Surface.textSecondary.swiftUIColor)
                VStack(alignment: .leading, spacing: 1) {
                    Text("Phone Remote (Local Wi-Fi)")
                        .font(.system(size: 12.5, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    HStack(spacing: 5) {
                        Circle()
                            .fill(store.stageServerRunning ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                            .frame(width: 6, height: 6)
                        Text(store.stageServerRunning
                             ? "Active on port \(store.stageServerPort)"
                             : "Off by default")
                            .font(.system(size: 10.5, weight: .medium, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    }
                }
                Spacer()
                BoothIconButton(
                    systemImage: store.stageServerRunning ? "stop.fill" : "play.fill",
                    label: store.stageServerBusy ? "…" : (store.stageServerRunning ? "Turn Off" : "Enable"),
                    tooltip: store.stageServerRunning
                        ? "Stop the local Wi-Fi remote server"
                        : "Start the local Wi-Fi remote server and show scannable QR code",
                    tint: store.stageServerRunning
                        ? BrandTokens.Semantic.tallyLive.swiftUIColor
                        : BrandTokens.BrandAccents.prismCyan.swiftUIColor,
                    isProminent: true,
                    disabled: store.stageServerBusy || !store.isLibraryOpen
                ) {
                    store.toggleStageServer()
                }
            }

            if !store.stageServerRunning {
                VStack(alignment: .leading, spacing: 8) {
                    Text("Turn on to host a mobile remote website directly from this Mac over your local Wi-Fi network. Scan the QR code with any iPhone, Android phone, or tablet to control slides, schedule items, blackout, looks, timers, and alerts.")
                        .font(.system(size: 11.5))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                    HStack(spacing: 6) {
                        Image(systemName: "lock.shield")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        Text("Protected by a unique 128-bit access code embedded in the QR link. No cloud or internet required.")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                }
                .padding(10)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(8)
            } else {
                Picker("", selection: $target) {
                    ForEach(PhoneRemoteQRTarget.allCases) { mode in
                        Text(mode.rawValue).tag(mode)
                    }
                }
                .pickerStyle(.segmented)
                .labelsHidden()

                if !hasLanHost {
                    HStack(alignment: .top, spacing: 7) {
                        Image(systemName: "wifi.exclamationmark")
                            .font(.system(size: 12, weight: .semibold))
                            .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        Text("No active Wi-Fi or Ethernet IPv4 address was detected (using localhost). Connect this Mac and your phone to the same local network, then restart Phone Remote.")
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                    .padding(8)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .background(BrandTokens.Semantic.scriptureAmber.swiftUIColor.opacity(0.12))
                    .cornerRadius(6)
                }

                firewallStatusBanner

                if isPopover {
                    VStack(spacing: 10) {
                        qrBadgeView(url: activeURL, size: 176)
                        detailsColumn
                    }
                } else {
                    HStack(alignment: .top, spacing: 16) {
                        qrBadgeView(url: activeURL, size: 158)
                        detailsColumn
                    }
                }
            }
        }
    }

    @ViewBuilder
    private func qrBadgeView(url: String, size: CGFloat) -> some View {
        if let qrImage = PrezentQRCodeGenerator.makeQRImage(for: url, size: size) {
            Image(nsImage: qrImage)
                .interpolation(.none)
                .resizable()
                .scaledToFit()
                .frame(width: size, height: size)
                .padding(12)
                .background(Color.white)
                .cornerRadius(10)
                .overlay(RoundedRectangle(cornerRadius: 10).stroke(Color.black.opacity(0.15), lineWidth: 1))
                .accessibilityLabel("QR code for \(target.rawValue)")
        } else {
            VStack(spacing: 6) {
                Image(systemName: "exclamationmark.triangle")
                    .font(.system(size: 20))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                Text("Access code unavailable")
                    .font(.system(size: 11, weight: .semibold))
            }
            .frame(width: size + 24, height: size + 24)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
            .cornerRadius(10)
        }
    }

    private var detailsColumn: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(target == .remote
                 ? "Point your phone's camera at this QR code to open the touch remote control in Safari or Chrome."
                 : "Scan on a stage tablet or phone to open the live confidence display (current slide, next slide, timer & notes).")
                .font(.system(size: 11.5))
                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                .fixedSize(horizontal: false, vertical: true)

            if !activeURL.isEmpty {
                HStack(spacing: 6) {
                    Text(activeURL)
                        .font(.system(size: 10.5, design: .monospaced))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        .lineLimit(1)
                        .truncationMode(.middle)
                        .textSelection(.enabled)
                    Spacer(minLength: 4)
                }
                .padding(.horizontal, 8)
                .padding(.vertical, 6)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(6)

                HStack(spacing: 6) {
                    BoothIconButton(
                        systemImage: copiedFeedback ? "checkmark" : "doc.on.doc",
                        label: copiedFeedback ? "Copied" : "Copy Link",
                        tooltip: "Copy URL to clipboard",
                        tint: copiedFeedback ? BrandTokens.Semantic.tallyPreview.swiftUIColor : BrandTokens.Surface.textSecondary.swiftUIColor
                    ) {
                        store.copyToClipboard(activeURL)
                        copiedFeedback = true
                        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { copiedFeedback = false }
                    }

                    BoothIconButton(
                        systemImage: "safari",
                        label: "Open",
                        tooltip: "Test in browser on this Mac"
                    ) {
                        if let u = URL(string: activeURL) {
                            NSWorkspace.shared.open(u)
                        }
                    }

                    Spacer(minLength: 0)

                    if target == .remote {
                        BoothIconButton(
                            systemImage: "key.radiowaves.forward",
                            label: "New Code",
                            tooltip: "Rotate access code (immediately disconnects previous phones)",
                            disabled: store.stageServerBusy
                        ) {
                            store.confirmAndRegenerateRemoteAccessToken()
                        }
                    }
                }
            }

            Text("Local HTTP over Wi-Fi only — rotate the access code anytime to lock out previously connected devices.")
                .font(.system(size: 10))
                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                .fixedSize(horizontal: false, vertical: true)
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    @ViewBuilder
    private var firewallStatusBanner: some View {
        let diag = store.firewallDiagnosis
        if diag.isBlocking {
            VStack(alignment: .leading, spacing: 7) {
                HStack(alignment: .top, spacing: 7) {
                    Image(systemName: "exclamationmark.shield.fill")
                        .font(.system(size: 13, weight: .semibold))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Firewall Blocking Phone Remote")
                            .font(.system(size: 11.5, weight: .bold))
                            .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        Text(diag.detail)
                            .font(.system(size: 10.5))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                }
                HStack(spacing: 6) {
                    if diag.canAutoFix {
                        BoothIconButton(
                            systemImage: "checkmark.shield.fill",
                            label: store.isFixingFirewall ? "Updating…" : diag.fixButtonTitle,
                            tooltip: "Prompt macOS administrator access to allow Prezent through macOS Firewall",
                            tint: BrandTokens.Semantic.scriptureAmber.swiftUIColor,
                            isProminent: true,
                            disabled: store.isFixingFirewall
                        ) {
                            store.fixFirewallForPhoneRemote()
                        }
                    }
                    BoothIconButton(
                        systemImage: "gearshape",
                        label: "Settings",
                        tooltip: "Open macOS Firewall settings"
                    ) {
                        store.openSystemFirewallSettings()
                    }
                    BoothIconButton(
                        systemImage: "arrow.clockwise",
                        tooltip: "Re-check local firewall status",
                        disabled: store.isCheckingFirewall
                    ) {
                        store.refreshFirewallStatus()
                    }
                }
            }
            .padding(9)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(BrandTokens.Semantic.scriptureAmber.swiftUIColor.opacity(0.12))
            .cornerRadius(8)
            .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Semantic.scriptureAmber.swiftUIColor.opacity(0.45), lineWidth: 1))
        } else if diag.isAllowed {
            HStack(spacing: 6) {
                Image(systemName: "checkmark.shield.fill")
                    .font(.system(size: 11))
                    .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                Text(diag.summary)
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                    .lineLimit(2)
                Spacer(minLength: 4)
                Button(action: { store.refreshFirewallStatus() }) {
                    Image(systemName: "arrow.clockwise")
                        .font(.system(size: 10, weight: .semibold))
                        .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                }
                .buttonStyle(.plain)
                .help("Re-check macOS Firewall status")
                .disabled(store.isCheckingFirewall)
            }
            .padding(.horizontal, 9)
            .padding(.vertical, 6)
            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
            .cornerRadius(6)
        } else if store.isCheckingFirewall {
            HStack(spacing: 6) {
                ProgressView().controlSize(.mini)
                Text("Checking macOS Firewall…")
                    .font(.system(size: 10.5))
                    .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
            }
        }
    }
}

/// Top-bar QR Remote button that opens the instant Phone Remote pairing popover.
public struct PhoneRemoteToolbarButton: View {
    @ObservedObject var store: EngineStore

    public init(store: EngineStore) {
        self.store = store
    }

    private var isFirewallBlocked: Bool {
        store.stageServerRunning && store.firewallDiagnosis.isBlocking
    }

    public var body: some View {
        BoothIconButton(
            systemImage: isFirewallBlocked ? "exclamationmark.shield.fill" : "qrcode",
            label: store.stageServerRunning ? (isFirewallBlocked ? "Blocked" : "Remote") : nil,
            tooltip: isFirewallBlocked
                ? "Phone Remote is running but blocked by macOS Firewall — Click to allow"
                : (store.stageServerRunning
                    ? "Phone Remote Active (Port \(store.stageServerPort)) — Click to show QR code"
                    : "Phone Remote (Off) — Scan QR code from your phone over Wi-Fi"),
            tint: isFirewallBlocked
                ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                : (store.stageServerRunning
                    ? BrandTokens.Semantic.tallyPreview.swiftUIColor
                    : BrandTokens.Surface.textSecondary.swiftUIColor),
            isActive: store.stageServerRunning,
            disabled: !store.isLibraryOpen
        ) {
            store.showPhoneRemotePopover.toggle()
            if store.stageServerRunning {
                store.refreshFirewallStatus()
            }
        }
        .popover(isPresented: $store.showPhoneRemotePopover, arrowEdge: .bottom) {
            PhoneRemoteQRPanelView(store: store, isPopover: true)
                .padding(14)
                .frame(width: 356)
                .environment(\.prezentPalette, store.palette)
                .preferredColorScheme(store.appearanceMode.preferredColorScheme)
        }
    }
}
