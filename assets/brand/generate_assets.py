#!/usr/bin/env python3
"""
Prezent Brand Asset & Design Token Generator.
- Generates BrandTokens.swift (macOS) and BrandTokens.g.cs (Windows) from tokens.json.
- Rasterizes prezent-icon-app.svg into macOS AppIcon.appiconset + Prezent.icns
  and Windows Prezent.ico + WinUI 3 Fluent PNG assets when rsvg-convert/iconutil/magick exist.
"""

from __future__ import annotations

import json
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BRAND_DIR = ROOT / "assets" / "brand"
GEN_DIR = BRAND_DIR / "generated"
TOKENS_PATH = BRAND_DIR / "tokens.json"
APP_ICON_SVG = BRAND_DIR / "prezent-icon-app.svg"


def hex_to_rgba(hex_str: str) -> tuple[int, int, int, int]:
    h = hex_str.lstrip("#")
    if len(h) == 6:
        return int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), 255
    if len(h) == 8:
        return int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), int(h[6:8], 16)
    raise ValueError(f"Invalid hex color: {hex_str}")


def generate_swift_tokens(tokens: dict) -> str:
    lines = [
        "// AUTO-GENERATED from assets/brand/tokens.json — DO NOT EDIT DIRECTLY.",
        "import AppKit",
        "import SwiftUI",
        "",
        "public struct PrezentColorToken: Sendable {",
        "    public let red: Double",
        "    public let green: Double",
        "    public let blue: Double",
        "    public let alpha: Double",
        "    public let hex: String",
        "",
        "    public var swiftUIColor: Color { Color(red: red, green: green, blue: blue, opacity: alpha) }",
        "    public var nsColor: NSColor { NSColor(srgbRed: red, green: green, blue: blue, alpha: alpha) }",
        "}",
        "",
        "public enum BrandTokens {",
    ]

    def emit_group(name: str, mapping: dict[str, str], indent: str = "    ") -> None:
        lines.append(f"{indent}public enum {name} {{")
        for key, value in mapping.items():
            r, g, b, a = hex_to_rgba(value)
            lines.append(
                f'{indent}    public static let {key} = PrezentColorToken('
                f'red: {r / 255.0:.6f}, green: {g / 255.0:.6f}, blue: {b / 255.0:.6f}, '
                f'alpha: {a / 255.0:.6f}, hex: "{value}")'
            )
        lines.append(f"{indent}}}")

    emit_group("BoothDark", tokens["themes"]["boothDark"])
    emit_group("DaylightPrep", tokens["themes"]["daylightPrep"])
    emit_group("LowLightCrowd", tokens["themes"]["lowLightCrowd"])
    emit_group("BrandAccents", tokens["brandAccents"])
    emit_group("Semantic", tokens["semantic"])
    emit_group("SlideGroups", tokens["slideGroups"])
    lines.append("}")
    lines.append("")
    return "\n".join(lines)


def generate_csharp_tokens(tokens: dict) -> str:
    lines = [
        "// AUTO-GENERATED from assets/brand/tokens.json — DO NOT EDIT DIRECTLY.",
        "namespace Prezent.Windows.Brand;",
        "",
        "public readonly record struct BrandColor(byte R, byte G, byte B, byte A, string Hex);",
        "",
        "public static class BrandTokens",
        "{",
    ]

    def pascal(name: str) -> str:
        return name[0].upper() + name[1:]

    def emit_group(name: str, mapping: dict[str, str]) -> None:
        lines.append(f"    public static class {name}")
        lines.append("    {")
        for key, value in mapping.items():
            r, g, b, a = hex_to_rgba(value)
            lines.append(
                f'        public static readonly BrandColor {pascal(key)} = new({r}, {g}, {b}, {a}, "{value}");'
            )
        lines.append("    }")

    emit_group("BoothDark", tokens["themes"]["boothDark"])
    emit_group("DaylightPrep", tokens["themes"]["daylightPrep"])
    emit_group("LowLightCrowd", tokens["themes"]["lowLightCrowd"])
    emit_group("BrandAccents", tokens["brandAccents"])
    emit_group("Semantic", tokens["semantic"])
    emit_group("SlideGroups", tokens["slideGroups"])
    lines.append("}")
    lines.append("")
    return "\n".join(lines)


def rasterize_svg(svg_path: Path, out_png: Path, width: int, height: int | None = None) -> None:
    height = height or width
    out_png.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        ["rsvg-convert", "-w", str(width), "-h", str(height), str(svg_path), "-o", str(out_png)],
        check=True,
    )


def write_icns_from_iconset(iconset_dir: Path, out_icns: Path) -> None:
    """Build the .icns with Apple's iconutil on macOS; elsewhere, a PNG-only .icns written here."""
    out_icns.parent.mkdir(parents=True, exist_ok=True)
    iconutil = shutil.which("iconutil")
    if iconutil:
        subprocess.run([iconutil, "-c", "icns", "-o", str(out_icns), str(iconset_dir)], check=True)
        return
    # PNG-backed chunks only. The 16 and 32 pixel slots (icp4 / icp5) are left out: Finder decodes PNG
    # data there as raw pixels and shows noise in list view; it scales ic11 / ic12 down instead.
    chunk_map = [
        (b"ic11", "icon_16x16@2x.png"),
        (b"ic12", "icon_32x32@2x.png"),
        (b"ic07", "icon_128x128.png"),
        (b"ic13", "icon_128x128@2x.png"),
        (b"ic08", "icon_256x256.png"),
        (b"ic14", "icon_256x256@2x.png"),
        (b"ic09", "icon_512x512.png"),
        (b"ic10", "icon_512x512@2x.png"),
    ]
    chunks = bytearray()
    for ostype, fname in chunk_map:
        png_bytes = (iconset_dir / fname).read_bytes()
        chunks += ostype + struct.pack(">I", len(png_bytes) + 8) + png_bytes

    header = b"icns" + struct.pack(">I", len(chunks) + 8)
    out_icns.write_bytes(header + chunks)


def generate_icons() -> None:
    rsvg = shutil.which("rsvg-convert")
    if not rsvg:
        print("Skipping icon rasterization (rsvg-convert not found).", file=sys.stderr)
        return

    # 1. macOS .iconset + AppIcon.appiconset + Prezent.icns
    iconset_dir = GEN_DIR / "macos" / "Prezent.iconset"
    iconset_dir.mkdir(parents=True, exist_ok=True)
    mac_sizes = [
        (16, "icon_16x16.png"),
        (32, "icon_16x16@2x.png"),
        (32, "icon_32x32.png"),
        (64, "icon_32x32@2x.png"),
        (128, "icon_128x128.png"),
        (256, "icon_128x128@2x.png"),
        (256, "icon_256x256.png"),
        (512, "icon_256x256@2x.png"),
        (512, "icon_512x512.png"),
        (1024, "icon_512x512@2x.png"),
    ]
    for px, fname in mac_sizes:
        rasterize_svg(APP_ICON_SVG, iconset_dir / fname, px)

    write_icns_from_iconset(iconset_dir, GEN_DIR / "macos" / "Prezent.icns")

    # Xcode Asset Catalog (AppIcon.appiconset)
    appiconset_dir = GEN_DIR / "macos" / "AppIcon.appiconset"
    appiconset_dir.mkdir(parents=True, exist_ok=True)
    xc_images = []
    for base_pt, scale, fname in [
        (16, 1, "icon_16x16.png"),
        (16, 2, "icon_16x16@2x.png"),
        (32, 1, "icon_32x32.png"),
        (32, 2, "icon_32x32@2x.png"),
        (128, 1, "icon_128x128.png"),
        (128, 2, "icon_128x128@2x.png"),
        (256, 1, "icon_256x256.png"),
        (256, 2, "icon_256x256@2x.png"),
        (512, 1, "icon_512x512.png"),
        (512, 2, "icon_512x512@2x.png"),
    ]:
        shutil.copy2(iconset_dir / fname, appiconset_dir / fname)
        xc_images.append(
            {
                "filename": fname,
                "idiom": "mac",
                "scale": f"{scale}x",
                "size": f"{base_pt}x{base_pt}",
            }
        )
    (appiconset_dir / "Contents.json").write_text(
        json.dumps({"images": xc_images, "info": {"author": "prezent", "version": 1}}, indent=2) + "\n",
        encoding="utf-8",
    )

    # Preview renders for quick inspection
    rasterize_svg(APP_ICON_SVG, GEN_DIR / "previews" / "prezent-icon-512.png", 512)
    rasterize_svg(BRAND_DIR / "prezent-wordmark-dark.svg", GEN_DIR / "previews" / "prezent-wordmark-dark.png", 1280, 320)

    # 2. Windows multi-size .ico + Fluent MSIX PNGs
    win_dir = GEN_DIR / "windows"
    win_dir.mkdir(parents=True, exist_ok=True)
    ico_pngs = []
    for px in [16, 24, 32, 48, 64, 128, 256]:
        p = win_dir / f"icon_{px}.png"
        rasterize_svg(APP_ICON_SVG, p, px)
        ico_pngs.append(str(p))

    rasterize_svg(APP_ICON_SVG, win_dir / "Square44x44Logo.png", 44)
    rasterize_svg(APP_ICON_SVG, win_dir / "Square150x150Logo.png", 150)
    rasterize_svg(APP_ICON_SVG, win_dir / "StoreLogo.png", 50)
    rasterize_svg(BRAND_DIR / "prezent-wordmark-dark.svg", win_dir / "SplashScreen.png", 620, 300)

    magick = shutil.which("magick")
    if magick:
        subprocess.run([magick, *ico_pngs, str(win_dir / "Prezent.ico")], check=True)


def main() -> None:
    tokens = json.loads(TOKENS_PATH.read_text(encoding="utf-8"))

    swift_out = ROOT / "apps" / "macos" / "Sources" / "PrezentApp" / "Brand" / "BrandTokens.swift"
    swift_out.parent.mkdir(parents=True, exist_ok=True)
    swift_out.write_text(generate_swift_tokens(tokens), encoding="utf-8")

    cs_out = ROOT / "apps" / "windows" / "Prezent.App" / "Brand" / "BrandTokens.g.cs"
    cs_out.parent.mkdir(parents=True, exist_ok=True)
    cs_out.write_text(generate_csharp_tokens(tokens), encoding="utf-8")

    generate_icons()
    print("Generated Prezent brand tokens and platform icon assets successfully.")


if __name__ == "__main__":
    main()
