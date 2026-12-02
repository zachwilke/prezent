// AUTO-GENERATED from assets/brand/tokens.json — DO NOT EDIT DIRECTLY.
import AppKit
import SwiftUI

public struct PrezentColorToken: Sendable {
    public let red: Double
    public let green: Double
    public let blue: Double
    public let alpha: Double
    public let hex: String

    public var swiftUIColor: Color { Color(red: red, green: green, blue: blue, opacity: alpha) }
    public var nsColor: NSColor { NSColor(srgbRed: red, green: green, blue: blue, alpha: alpha) }
}

public enum BrandTokens {
    public enum BoothDark {
        public static let surfaceCanvas = PrezentColorToken(red: 0.043137, green: 0.050980, blue: 0.070588, alpha: 1.000000, hex: "#0B0D12")
        public static let surfacePanel = PrezentColorToken(red: 0.070588, green: 0.086275, blue: 0.125490, alpha: 1.000000, hex: "#121620")
        public static let surfaceElevated = PrezentColorToken(red: 0.101961, green: 0.125490, blue: 0.180392, alpha: 1.000000, hex: "#1A202E")
        public static let surfaceHover = PrezentColorToken(red: 0.133333, green: 0.164706, blue: 0.231373, alpha: 1.000000, hex: "#222A3B")
        public static let borderSubtle = PrezentColorToken(red: 0.145098, green: 0.172549, blue: 0.239216, alpha: 1.000000, hex: "#252C3D")
        public static let borderStrong = PrezentColorToken(red: 0.200000, green: 0.254902, blue: 0.333333, alpha: 1.000000, hex: "#334155")
        public static let textPrimary = PrezentColorToken(red: 0.956863, green: 0.964706, blue: 0.980392, alpha: 1.000000, hex: "#F4F6FA")
        public static let textSecondary = PrezentColorToken(red: 0.580392, green: 0.639216, blue: 0.721569, alpha: 1.000000, hex: "#94A3B8")
        public static let textMuted = PrezentColorToken(red: 0.392157, green: 0.454902, blue: 0.545098, alpha: 1.000000, hex: "#64748B")
    }
    public enum DaylightPrep {
        public static let surfaceCanvas = PrezentColorToken(red: 0.945098, green: 0.960784, blue: 0.976471, alpha: 1.000000, hex: "#F1F5F9")
        public static let surfacePanel = PrezentColorToken(red: 1.000000, green: 1.000000, blue: 1.000000, alpha: 1.000000, hex: "#FFFFFF")
        public static let surfaceElevated = PrezentColorToken(red: 0.972549, green: 0.980392, blue: 0.988235, alpha: 1.000000, hex: "#F8FAFC")
        public static let surfaceHover = PrezentColorToken(red: 0.886275, green: 0.909804, blue: 0.941176, alpha: 1.000000, hex: "#E2E8F0")
        public static let borderSubtle = PrezentColorToken(red: 0.796078, green: 0.835294, blue: 0.882353, alpha: 1.000000, hex: "#CBD5E1")
        public static let borderStrong = PrezentColorToken(red: 0.580392, green: 0.639216, blue: 0.721569, alpha: 1.000000, hex: "#94A3B8")
        public static let textPrimary = PrezentColorToken(red: 0.058824, green: 0.090196, blue: 0.164706, alpha: 1.000000, hex: "#0F172A")
        public static let textSecondary = PrezentColorToken(red: 0.278431, green: 0.333333, blue: 0.411765, alpha: 1.000000, hex: "#475569")
        public static let textMuted = PrezentColorToken(red: 0.392157, green: 0.454902, blue: 0.545098, alpha: 1.000000, hex: "#64748B")
    }
    public enum LowLightCrowd {
        public static let surfaceCanvas = PrezentColorToken(red: 0.011765, green: 0.015686, blue: 0.023529, alpha: 1.000000, hex: "#030406")
        public static let surfacePanel = PrezentColorToken(red: 0.027451, green: 0.031373, blue: 0.043137, alpha: 1.000000, hex: "#07080B")
        public static let surfaceElevated = PrezentColorToken(red: 0.050980, green: 0.058824, blue: 0.078431, alpha: 1.000000, hex: "#0D0F14")
        public static let surfaceHover = PrezentColorToken(red: 0.078431, green: 0.086275, blue: 0.113725, alpha: 1.000000, hex: "#14161D")
        public static let borderSubtle = PrezentColorToken(red: 0.098039, green: 0.109804, blue: 0.141176, alpha: 1.000000, hex: "#191C24")
        public static let borderStrong = PrezentColorToken(red: 0.156863, green: 0.172549, blue: 0.211765, alpha: 1.000000, hex: "#282C36")
        public static let textPrimary = PrezentColorToken(red: 0.721569, green: 0.658824, blue: 0.580392, alpha: 1.000000, hex: "#B8A894")
        public static let textSecondary = PrezentColorToken(red: 0.478431, green: 0.435294, blue: 0.388235, alpha: 1.000000, hex: "#7A6F63")
        public static let textMuted = PrezentColorToken(red: 0.301961, green: 0.274510, blue: 0.247059, alpha: 1.000000, hex: "#4D463F")
    }
    public enum BrandAccents {
        public static let prismCyan = PrezentColorToken(red: 0.133333, green: 0.827451, blue: 0.933333, alpha: 1.000000, hex: "#22D3EE")
        public static let prismCyanDeep = PrezentColorToken(red: 0.023529, green: 0.713725, blue: 0.831373, alpha: 1.000000, hex: "#06B6D4")
        public static let prismCoral = PrezentColorToken(red: 0.984314, green: 0.572549, blue: 0.235294, alpha: 1.000000, hex: "#FB923C")
        public static let prismCoralDeep = PrezentColorToken(red: 0.917647, green: 0.345098, blue: 0.047059, alpha: 1.000000, hex: "#EA580C")
        public static let prismIndigo = PrezentColorToken(red: 0.388235, green: 0.400000, blue: 0.945098, alpha: 1.000000, hex: "#6366F1")
    }
    public enum Semantic {
        public static let tallyLive = PrezentColorToken(red: 0.937255, green: 0.266667, blue: 0.266667, alpha: 1.000000, hex: "#EF4444")
        public static let tallyPreview = PrezentColorToken(red: 0.062745, green: 0.725490, blue: 0.505882, alpha: 1.000000, hex: "#10B981")
        public static let scriptureAmber = PrezentColorToken(red: 0.960784, green: 0.619608, blue: 0.043137, alpha: 1.000000, hex: "#F59E0B")
        public static let warningOrange = PrezentColorToken(red: 0.976471, green: 0.450980, blue: 0.086275, alpha: 1.000000, hex: "#F97316")
        public static let infoSky = PrezentColorToken(red: 0.219608, green: 0.741176, blue: 0.972549, alpha: 1.000000, hex: "#38BDF8")
    }
    public enum SlideGroups {
        public static let verse = PrezentColorToken(red: 0.309804, green: 0.274510, blue: 0.898039, alpha: 1.000000, hex: "#4F46E5")
        public static let chorus = PrezentColorToken(red: 0.050980, green: 0.580392, blue: 0.533333, alpha: 1.000000, hex: "#0D9488")
        public static let preChorus = PrezentColorToken(red: 0.007843, green: 0.517647, blue: 0.780392, alpha: 1.000000, hex: "#0284C7")
        public static let bridge = PrezentColorToken(red: 0.486275, green: 0.227451, blue: 0.929412, alpha: 1.000000, hex: "#7C3AED")
        public static let tagOutro = PrezentColorToken(red: 0.882353, green: 0.113725, blue: 0.282353, alpha: 1.000000, hex: "#E11D48")
        public static let introInstrumental = PrezentColorToken(red: 0.278431, green: 0.333333, blue: 0.411765, alpha: 1.000000, hex: "#475569")
        public static let scripture = PrezentColorToken(red: 0.850980, green: 0.466667, blue: 0.023529, alpha: 1.000000, hex: "#D97706")
    }
}
