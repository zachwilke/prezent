import SwiftUI

/// Resolution-independent vector rendering of Prezent's approved Luminous Prism emblem
/// (exact geometry & gradients from assets/brand/prezent-icon-app.svg).
public struct PrezentPrismMark: View {
    public let size: CGFloat
    public let showContainer: Bool

    public init(size: CGFloat = 28, showContainer: Bool = true) {
        self.size = size
        self.showContainer = showContainer
    }

    public var body: some View {
        Canvas { ctx, canvasSize in
            let s = min(canvasSize.width, canvasSize.height) / 1024.0
            func pt(_ x: CGFloat, _ y: CGFloat) -> CGPoint { CGPoint(x: x * s, y: y * s) }
            func poly(_ pts: [(CGFloat, CGFloat)]) -> Path {
                var p = Path()
                guard let first = pts.first else { return p }
                p.move(to: pt(first.0, first.1))
                for (x, y) in pts.dropFirst() { p.addLine(to: pt(x, y)) }
                p.closeSubpath()
                return p
            }

            if showContainer {
                let outer = Path(roundedRect: CGRect(x: 48 * s, y: 48 * s, width: 928 * s, height: 928 * s), cornerRadius: 214 * s)
                ctx.fill(outer, with: .linearGradient(
                    Gradient(colors: [
                        Color(red: 0.102, green: 0.125, blue: 0.180),
                        Color(red: 0.071, green: 0.086, blue: 0.125),
                        Color(red: 0.043, green: 0.055, blue: 0.082)
                    ]),
                    startPoint: pt(140, 80),
                    endPoint: pt(880, 944)
                ))
                ctx.stroke(outer, with: .linearGradient(
                    Gradient(colors: [
                        Color(red: 0.278, green: 0.333, blue: 0.412, opacity: 0.8),
                        Color(red: 0.133, green: 0.827, blue: 0.933, opacity: 0.35),
                        Color(red: 0.984, green: 0.573, blue: 0.235, opacity: 0.35)
                    ]),
                    startPoint: pt(120, 80),
                    endPoint: pt(900, 940)
                ), lineWidth: max(1.0, 22 * s))

                // Soft ambient stage glow behind the prism
                let cyanGlow = Path(ellipseIn: CGRect(x: 150 * s, y: 170 * s, width: 620 * s, height: 620 * s))
                ctx.fill(cyanGlow, with: .radialGradient(
                    Gradient(colors: [BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.24), .clear]),
                    center: pt(460, 480),
                    startRadius: 0,
                    endRadius: 310 * s
                ))
                let coralGlow = Path(ellipseIn: CGRect(x: 390 * s, y: 290 * s, width: 500 * s, height: 500 * s))
                ctx.fill(coralGlow, with: .radialGradient(
                    Gradient(colors: [BrandTokens.BrandAccents.prismCoral.swiftUIColor.opacity(0.20), .clear]),
                    center: pt(640, 540),
                    startRadius: 0,
                    endRadius: 250 * s
                ))
            }

            // Layer 1: Recessed Cyan Depth Ribbon
            let cyanRibbon = poly([(380, 318), (598, 318), (598, 398), (460, 398), (460, 726), (380, 792)])
            ctx.fill(cyanRibbon, with: .linearGradient(
                Gradient(colors: [
                    Color(red: 0.024, green: 0.714, blue: 0.831),
                    Color(red: 0.133, green: 0.827, blue: 0.933),
                    Color(red: 0.055, green: 0.647, blue: 0.914)
                ]),
                startPoint: pt(360, 260),
                endPoint: pt(540, 780)
            ))
            let cavity = poly([(460, 398), (598, 398), (598, 468), (460, 552)])
            ctx.fill(cavity, with: .color(Color(red: 0.043, green: 0.067, blue: 0.125, opacity: 0.45)))

            // Layer 2: Warm Coral-Amber Folded Right Facet
            let coralFacet = poly([(738, 352), (738, 552), (592, 652), (466, 652), (548, 584), (656, 508), (656, 398)])
            ctx.fill(coralFacet, with: .linearGradient(
                Gradient(colors: [
                    Color(red: 0.992, green: 0.729, blue: 0.455),
                    Color(red: 0.984, green: 0.573, blue: 0.235),
                    Color(red: 0.918, green: 0.345, blue: 0.047)
                ]),
                startPoint: pt(560, 360),
                endPoint: pt(730, 660)
            ))

            // Layer 3: Crisp Primary White Outer Stem & Top Header
            let topBeam = poly([(286, 224), (598, 224), (598, 308), (368, 308)])
            let outerStem = poly([(286, 244), (368, 324), (368, 572), (286, 634)])
            let whiteGrad = GraphicsContext.Shading.linearGradient(
                Gradient(colors: [.white, Color(red: 0.945, green: 0.961, blue: 0.976), Color(red: 0.796, green: 0.835, blue: 0.882)]),
                startPoint: pt(270, 220),
                endPoint: pt(560, 800)
            )
            ctx.fill(topBeam, with: whiteGrad)
            ctx.fill(outerStem, with: whiteGrad)

            // Layer 4: Diagonal Projection Beam slicing across the lower stem
            let projBeam = poly([(286, 656), (630, 400), (630, 486), (368, 682), (368, 746), (286, 812)])
            ctx.fill(projBeam, with: .linearGradient(
                Gradient(colors: [
                    .white,
                    Color(red: 0.878, green: 0.969, blue: 0.980),
                    Color(red: 0.647, green: 0.953, blue: 0.988)
                ]),
                startPoint: pt(280, 730),
                endPoint: pt(650, 410)
            ))

            // Layer 5: Frosted Translucent Prism Glass Facet + Refractive Rim
            let glassFacet = poly([(598, 224), (738, 352), (738, 552), (598, 648)])
            ctx.fill(glassFacet, with: .linearGradient(
                Gradient(colors: [
                    Color(red: 0.878, green: 0.949, blue: 0.996, opacity: 0.54),
                    Color(red: 0.404, green: 0.910, blue: 0.976, opacity: 0.30),
                    Color(red: 0.996, green: 0.843, blue: 0.667, opacity: 0.24)
                ]),
                startPoint: pt(570, 224),
                endPoint: pt(740, 575)
            ))
            ctx.stroke(glassFacet, with: .color(.white.opacity(0.55)), lineWidth: max(0.6, 12 * s))
        }
        .frame(width: size, height: size)
    }
}

/// Official Prezent Brand Lockup: Luminous Prism emblem + tight-tracked Prezent wordmark
public struct PrezentWordmarkLockup: View {
    @Environment(\.prezentPalette) private var palette
    public let iconSize: CGFloat
    public let fontSize: CGFloat

    public init(iconSize: CGFloat = 28, fontSize: CGFloat = 15) {
        self.iconSize = iconSize
        self.fontSize = fontSize
    }

    public var body: some View {
        HStack(spacing: 8) {
            PrezentPrismMark(size: iconSize, showContainer: true)
            Text("Prezent")
                .font(.system(size: fontSize, weight: .semibold, design: .default))
                .tracking(-0.5)
                .foregroundColor(palette.textPrimary.swiftUIColor)
        }
    }
}

/// Subtle Prism Cyan -> Coral signature brand accent hairline
public struct PrezentBrandAccentLine: View {
    @Environment(\.prezentPalette) private var palette
    public init() {}

    public var body: some View {
        let isLowLight = palette.mode == .lowLight
        LinearGradient(
            colors: isLowLight
                ? [
                    palette.accentPrimary.swiftUIColor.opacity(0.55),
                    palette.borderStrong.swiftUIColor.opacity(0.45),
                    palette.accentSecondary.swiftUIColor.opacity(0.55)
                ]
                : [
                    palette.accentPrimary.swiftUIColor.opacity(0.95),
                    BrandTokens.BrandAccents.prismIndigo.swiftUIColor.opacity(0.75),
                    palette.accentSecondary.swiftUIColor.opacity(0.95)
                ],
            startPoint: .leading,
            endPoint: .trailing
        )
        .frame(height: 2)
    }
}

/// Calm, icon-first booth control button with tooltip & optional active glow
public struct BoothIconButton: View {
    @Environment(\.prezentPalette) private var palette
    public let systemImage: String
    public let label: String?
    public let tooltip: String
    public let tint: Color?
    public let isActive: Bool
    public let isProminent: Bool
    public let disabled: Bool
    public let isLarge: Bool
    public let action: () -> Void

    public init(
        systemImage: String,
        label: String? = nil,
        tooltip: String,
        tint: Color? = nil,
        isActive: Bool = false,
        isProminent: Bool = false,
        disabled: Bool = false,
        isLarge: Bool = false,
        action: @escaping () -> Void
    ) {
        self.systemImage = systemImage
        self.label = label
        self.tooltip = tooltip
        self.tint = tint
        self.isActive = isActive
        self.isProminent = isProminent
        self.disabled = disabled
        self.isLarge = isLarge
        self.action = action
    }

    public var body: some View {
        let resolvedTint = tint ?? palette.textPrimary.swiftUIColor
        Button(action: action) {
            HStack(spacing: isLarge ? 7 : 5) {
                Image(systemName: systemImage)
                    .font(.system(size: isLarge ? 15 : 12, weight: .semibold))
                if let label, !label.isEmpty {
                    Text(label)
                        .font(.system(size: isLarge ? 14 : 11.5, weight: .semibold))
                }
            }
            .foregroundColor(
                disabled
                    ? palette.textMuted.swiftUIColor
                    : (isProminent
                       ? palette.onProminentText
                       : (isActive ? resolvedTint : palette.textPrimary.swiftUIColor))
            )
            .padding(.horizontal, isLarge ? 22 : (label == nil ? 8 : 10))
            .padding(.vertical, isLarge ? 8 : 5)
            .background(
                disabled
                    ? palette.surfaceElevated.swiftUIColor.opacity(0.45)
                    : (isProminent
                       ? resolvedTint
                       : (isActive
                          ? resolvedTint.opacity(palette.mode == .light ? 0.14 : 0.20)
                          : palette.surfaceElevated.swiftUIColor))
            )
            .cornerRadius(6)
            .overlay(
                RoundedRectangle(cornerRadius: 6)
                    .stroke(
                        isProminent
                            ? resolvedTint.opacity(0.85)
                            : (isActive ? resolvedTint.opacity(0.65) : palette.borderSubtle.swiftUIColor),
                        lineWidth: 1
                    )
            )
        }
        .buttonStyle(.plain)
        .disabled(disabled)
        .help(tooltip)
    }
}
