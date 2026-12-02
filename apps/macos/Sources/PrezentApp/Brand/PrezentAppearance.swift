import AppKit
import SwiftUI

extension PrezentColorToken: Equatable {
    public static func == (lhs: PrezentColorToken, rhs: PrezentColorToken) -> Bool {
        lhs.hex == rhs.hex && lhs.alpha == rhs.alpha
    }
}

/// Three first-class Prezent console appearance modes:
/// - `dark`: Standard high-contrast broadcast booth console.
/// - `light`: Crisp daylight palette for daytime prep and bright rooms.
/// - `lowLight`: Stealth crowd mode — OLED-dark warm palette + adjustable dimming scrim
///   that dims ONLY the operator console so you never blind adjacent congregation seats,
///   while leaving Live Audience GPU outputs at 100% full brightness.
public enum PrezentAppearanceMode: String, CaseIterable, Identifiable, Sendable {
    case dark     = "dark"
    case light    = "light"
    case lowLight = "low_light"

    public var id: String { rawValue }

    public var title: String {
        switch self {
        case .dark:     return "Booth Dark"
        case .light:    return "Light Mode"
        case .lowLight: return "Low Light (Crowd)"
        }
    }

    public var shortLabel: String {
        switch self {
        case .dark:     return "Dark"
        case .light:    return "Light"
        case .lowLight: return "Low Light"
        }
    }

    public var icon: String {
        switch self {
        case .dark:     return "moon.stars.fill"
        case .light:    return "sun.max.fill"
        case .lowLight: return "eye.slash.fill"
        }
    }

    public var subtitle: String {
        switch self {
        case .dark:
            return "High-contrast dark console tuned for production booths."
        case .light:
            return "Bright daylight palette for sunlit rooms and service prep."
        case .lowLight:
            return "Dims & warms the console for running slides in the crowd without glare."
        }
    }

    public var preferredColorScheme: ColorScheme {
        self == .light ? .light : .dark
    }

    public var palette: PrezentSurfacePalette {
        switch self {
        case .dark:
            return PrezentSurfacePalette(
                mode: .dark,
                surfaceCanvas: BrandTokens.BoothDark.surfaceCanvas,
                surfacePanel: BrandTokens.BoothDark.surfacePanel,
                surfaceElevated: BrandTokens.BoothDark.surfaceElevated,
                surfaceHover: BrandTokens.BoothDark.surfaceHover,
                borderSubtle: BrandTokens.BoothDark.borderSubtle,
                borderStrong: BrandTokens.BoothDark.borderStrong,
                textPrimary: BrandTokens.BoothDark.textPrimary,
                textSecondary: BrandTokens.BoothDark.textSecondary,
                textMuted: BrandTokens.BoothDark.textMuted,
                accentPrimary: BrandTokens.BrandAccents.prismCyan,
                accentSecondary: BrandTokens.BrandAccents.prismCoral,
                onProminentText: Color(red: 0.043, green: 0.051, blue: 0.071)
            )
        case .light:
            return PrezentSurfacePalette(
                mode: .light,
                surfaceCanvas: BrandTokens.DaylightPrep.surfaceCanvas,
                surfacePanel: BrandTokens.DaylightPrep.surfacePanel,
                surfaceElevated: BrandTokens.DaylightPrep.surfaceElevated,
                surfaceHover: BrandTokens.DaylightPrep.surfaceHover,
                borderSubtle: BrandTokens.DaylightPrep.borderSubtle,
                borderStrong: BrandTokens.DaylightPrep.borderStrong,
                textPrimary: BrandTokens.DaylightPrep.textPrimary,
                textSecondary: BrandTokens.DaylightPrep.textSecondary,
                textMuted: BrandTokens.DaylightPrep.textMuted,
                accentPrimary: PrezentColorToken(red: 0.031, green: 0.569, blue: 0.698, alpha: 1.0, hex: "#0891B2"),
                accentSecondary: BrandTokens.BrandAccents.prismCoralDeep,
                onProminentText: Color.white
            )
        case .lowLight:
            return PrezentSurfacePalette(
                mode: .lowLight,
                surfaceCanvas: BrandTokens.LowLightCrowd.surfaceCanvas,
                surfacePanel: BrandTokens.LowLightCrowd.surfacePanel,
                surfaceElevated: BrandTokens.LowLightCrowd.surfaceElevated,
                surfaceHover: BrandTokens.LowLightCrowd.surfaceHover,
                borderSubtle: BrandTokens.LowLightCrowd.borderSubtle,
                borderStrong: BrandTokens.LowLightCrowd.borderStrong,
                textPrimary: BrandTokens.LowLightCrowd.textPrimary,
                textSecondary: BrandTokens.LowLightCrowd.textSecondary,
                textMuted: BrandTokens.LowLightCrowd.textMuted,
                accentPrimary: PrezentColorToken(red: 0.729, green: 0.545, blue: 0.345, alpha: 1.0, hex: "#BA8B58"),
                accentSecondary: PrezentColorToken(red: 0.667, green: 0.384, blue: 0.239, alpha: 1.0, hex: "#AA623D"),
                onProminentText: Color(red: 0.03, green: 0.03, blue: 0.04)
            )
        }
    }
}

public struct PrezentSurfacePalette: Equatable, Sendable {
    public let mode: PrezentAppearanceMode
    public let surfaceCanvas: PrezentColorToken
    public let surfacePanel: PrezentColorToken
    public let surfaceElevated: PrezentColorToken
    public let surfaceHover: PrezentColorToken
    public let borderSubtle: PrezentColorToken
    public let borderStrong: PrezentColorToken
    public let textPrimary: PrezentColorToken
    public let textSecondary: PrezentColorToken
    public let textMuted: PrezentColorToken
    public let accentPrimary: PrezentColorToken
    public let accentSecondary: PrezentColorToken
    public let onProminentText: Color
}

@MainActor
public final class PrezentThemeController {
    public static let shared = PrezentThemeController()
    public var activeMode: PrezentAppearanceMode = .dark
    public var activePalette: PrezentSurfacePalette { activeMode.palette }
}

public extension BrandTokens {
    /// Active UI surface tokens resolved dynamically for Booth Dark, Light Mode, or Low Light (Crowd).
    @MainActor
    enum Surface {
        public static var surfaceCanvas: PrezentColorToken   { PrezentThemeController.shared.activePalette.surfaceCanvas }
        public static var surfacePanel: PrezentColorToken    { PrezentThemeController.shared.activePalette.surfacePanel }
        public static var surfaceElevated: PrezentColorToken { PrezentThemeController.shared.activePalette.surfaceElevated }
        public static var surfaceHover: PrezentColorToken    { PrezentThemeController.shared.activePalette.surfaceHover }
        public static var borderSubtle: PrezentColorToken    { PrezentThemeController.shared.activePalette.borderSubtle }
        public static var borderStrong: PrezentColorToken    { PrezentThemeController.shared.activePalette.borderStrong }
        public static var textPrimary: PrezentColorToken     { PrezentThemeController.shared.activePalette.textPrimary }
        public static var textSecondary: PrezentColorToken   { PrezentThemeController.shared.activePalette.textSecondary }
        public static var textMuted: PrezentColorToken       { PrezentThemeController.shared.activePalette.textMuted }
        public static var accentPrimary: PrezentColorToken   { PrezentThemeController.shared.activePalette.accentPrimary }
        public static var accentSecondary: PrezentColorToken { PrezentThemeController.shared.activePalette.accentSecondary }
    }
}

private struct PrezentPaletteEnvironmentKey: EnvironmentKey {
    static let defaultValue: PrezentSurfacePalette = PrezentAppearanceMode.dark.palette
}

public extension EnvironmentValues {
    var prezentPalette: PrezentSurfacePalette {
        get { self[PrezentPaletteEnvironmentKey.self] }
        set { self[PrezentPaletteEnvironmentKey.self] = newValue }
    }
}

/// Applies the active Prezent color scheme, environment palette, and—when in Low Light (Crowd) mode—
/// a non-interactive stealth dimming scrim + optional warm sanctuary red-shift filter.
/// Operator console only: never affects external Live Audience GPU/Metal output windows.
public struct PrezentAppearanceModifier: ViewModifier {
    @ObservedObject var store: EngineStore

    public func body(content: Content) -> some View {
        let isLowLight = store.appearanceMode == .lowLight
        let clampedDim = min(max(store.lowLightDimLevel, 0.15), 0.78)

        content
            .environment(\.prezentPalette, store.palette)
            .preferredColorScheme(store.appearanceMode.preferredColorScheme)
            .saturation(isLowLight ? (store.lowLightWarmFilter ? 0.62 : 0.80) : 1.0)
            .overlay {
                if isLowLight {
                    ZStack {
                        if store.lowLightWarmFilter {
                            Color(red: 0.42, green: 0.14, blue: 0.01)
                                .opacity(0.14)
                        }
                        Color.black
                            .opacity(clampedDim)
                    }
                    .ignoresSafeArea()
                    .allowsHitTesting(false)
                }
            }
            .animation(.easeInOut(duration: 0.18), value: store.appearanceMode)
            .animation(.easeOut(duration: 0.08), value: store.lowLightDimLevel)
    }
}

public extension View {
    func prezentAppearance(store: EngineStore) -> some View {
        modifier(PrezentAppearanceModifier(store: store))
    }
}

/// Compact icon-only top-bar appearance button with quick Crowd Dimmer popover.
public struct PrezentAppearanceControlButton: View {
    @ObservedObject var store: EngineStore
    @State private var showPopover = false

    public init(store: EngineStore) {
        self.store = store
    }

    private var iconTint: Color {
        switch store.appearanceMode {
        case .dark:     return store.palette.textPrimary.swiftUIColor
        case .light:    return BrandTokens.BrandAccents.prismCoralDeep.swiftUIColor
        case .lowLight: return BrandTokens.Semantic.scriptureAmber.swiftUIColor
        }
    }

    private var tooltipText: String {
        switch store.appearanceMode {
        case .dark:
            return "Appearance: Booth Dark (Click to switch to Light or Low Light Crowd Mode · ⇧⌘L)"
        case .light:
            return "Appearance: Light Mode (Click to switch to Dark or Low Light Crowd Mode · ⇧⌘L)"
        case .lowLight:
            let pct = Int(round(store.lowLightDimLevel * 100))
            return "Low Light Crowd Mode (\(pct)% dimmed · Console Only · ⇧⌘L)"
        }
    }

    public var body: some View {
        BoothIconButton(
            systemImage: store.appearanceMode.icon,
            tooltip: tooltipText,
            tint: iconTint,
            isActive: store.appearanceMode == .lowLight
        ) {
            showPopover.toggle()
        }
        .popover(isPresented: $showPopover, arrowEdge: .bottom) {
            VStack(alignment: .leading, spacing: 12) {
                HStack(spacing: 8) {
                    Image(systemName: store.appearanceMode.icon)
                        .font(.system(size: 13, weight: .bold))
                        .foregroundColor(store.palette.accentPrimary.swiftUIColor)
                    Text("Console Appearance")
                        .font(.system(size: 12.5, weight: .bold))
                        .foregroundColor(store.palette.textPrimary.swiftUIColor)
                    Spacer()
                    Text("⇧⌘L")
                        .font(.system(size: 10, weight: .semibold, design: .monospaced))
                        .padding(.horizontal, 5)
                        .padding(.vertical, 2)
                        .background(store.palette.surfaceElevated.swiftUIColor)
                        .foregroundColor(store.palette.textSecondary.swiftUIColor)
                        .cornerRadius(4)
                }

                // 3-way Theme Mode Selector
                HStack(spacing: 6) {
                    ForEach(PrezentAppearanceMode.allCases) { mode in
                        let selected = store.appearanceMode == mode
                        Button(action: { store.setAppearanceMode(mode) }) {
                            VStack(spacing: 5) {
                                Image(systemName: mode.icon)
                                    .font(.system(size: 14, weight: .semibold))
                                Text(mode.shortLabel)
                                    .font(.system(size: 10.5, weight: selected ? .bold : .medium))
                            }
                            .frame(maxWidth: .infinity)
                            .padding(.vertical, 8)
                            .foregroundColor(selected ? store.palette.accentPrimary.swiftUIColor : store.palette.textSecondary.swiftUIColor)
                            .background(selected ? store.palette.surfaceElevated.swiftUIColor : store.palette.surfaceCanvas.swiftUIColor)
                            .cornerRadius(7)
                            .overlay(
                                RoundedRectangle(cornerRadius: 7)
                                    .stroke(selected ? store.palette.accentPrimary.swiftUIColor.opacity(0.75) : store.palette.borderSubtle.swiftUIColor, lineWidth: selected ? 1.5 : 1)
                            )
                        }
                        .buttonStyle(.plain)
                    }
                }

                Divider()

                // Crowd Stealth Dimmer Controls (activates Low Light automatically when adjusted)
                VStack(alignment: .leading, spacing: 6) {
                    HStack {
                        Image(systemName: "sun.min.fill")
                            .font(.system(size: 11))
                            .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                        Text("Crowd Dimmer")
                            .font(.system(size: 11.5, weight: .semibold))
                            .foregroundColor(store.palette.textPrimary.swiftUIColor)
                        Spacer()
                        Text("\(Int(round(store.lowLightDimLevel * 100)))% dim")
                            .font(.system(size: 10.5, weight: .semibold, design: .monospaced))
                            .foregroundColor(store.appearanceMode == .lowLight ? BrandTokens.Semantic.scriptureAmber.swiftUIColor : store.palette.textSecondary.swiftUIColor)
                    }

                    HStack(spacing: 8) {
                        Image(systemName: "sun.max")
                            .font(.system(size: 10))
                            .foregroundColor(store.palette.textMuted.swiftUIColor)
                        Slider(
                            value: Binding(
                                get: { store.lowLightDimLevel },
                                set: { val in
                                    store.lowLightDimLevel = val
                                    if store.appearanceMode != .lowLight {
                                        store.setAppearanceMode(.lowLight)
                                    }
                                }
                            ),
                            in: 0.15...0.78
                        )
                        Image(systemName: "moon.zzz.fill")
                            .font(.system(size: 10))
                            .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    }

                    Toggle(isOn: $store.lowLightWarmFilter) {
                        HStack(spacing: 5) {
                            Image(systemName: "flame.fill")
                                .font(.system(size: 10))
                                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                            Text("Warm Sanctuary Filter (Cut Blue Glow)")
                                .font(.system(size: 11))
                        }
                    }
                    .toggleStyle(.switch)
                    .controlSize(.small)
                }

                HStack(spacing: 6) {
                    Image(systemName: "checkmark.shield.fill")
                        .font(.system(size: 10.5))
                        .foregroundColor(BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    Text("Dims operator console only — Live Audience outputs stay full brightness.")
                        .font(.system(size: 10))
                        .foregroundColor(store.palette.textSecondary.swiftUIColor)
                        .fixedSize(horizontal: false, vertical: true)
                }
                .padding(7)
                .background(store.palette.surfaceElevated.swiftUIColor.opacity(0.65))
                .cornerRadius(6)
            }
            .padding(14)
            .frame(width: 295)
            .background(store.palette.surfacePanel.swiftUIColor)
            .environment(\.prezentPalette, store.palette)
            .preferredColorScheme(store.appearanceMode.preferredColorScheme)
        }
    }
}
