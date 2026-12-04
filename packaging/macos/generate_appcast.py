#!/usr/bin/env python3
"""Generate a Sparkle 2 appcast.xml feed for signed macOS Prezent releases."""

from __future__ import annotations

import argparse
import email.utils
import hashlib
import xml.etree.ElementTree as ET
from datetime import datetime, timezone
from pathlib import Path

SPARKLE_NS = "http://www.andymatuschak.org/xml-namespaces/sparkle"
DC_NS = "http://purl.org/dc/elements/1.1/"

ET.register_namespace("sparkle", SPARKLE_NS)
ET.register_namespace("dc", DC_NS)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def build_appcast(
    version: str,
    download_url: str,
    dmg_path: Path,
    min_macos: str = "14.0",
    ed_signature: str = "",
    notes: str = "",
    channel_link: str = "https://github.com/prezent/prezent/releases",
) -> ET.ElementTree:
    file_size = dmg_path.stat().st_size
    digest = sha256_file(dmg_path)
    pub_date = email.utils.format_datetime(datetime.now(timezone.utc))

    rss = ET.Element("rss", {"version": "2.0"})
    channel = ET.SubElement(rss, "channel")
    ET.SubElement(channel, "title").text = "Prezent for macOS Updates"
    ET.SubElement(channel, "link").text = channel_link
    ET.SubElement(channel, "description").text = "Signed automatic updates for Prezent live worship & event presentation."
    ET.SubElement(channel, "language").text = "en"

    item = ET.SubElement(channel, "item")
    ET.SubElement(item, "title").text = f"Prezent {version}"
    ET.SubElement(item, "pubDate").text = pub_date
    ET.SubElement(item, f"{{{SPARKLE_NS}}}version").text = version
    ET.SubElement(item, f"{{{SPARKLE_NS}}}shortVersionString").text = version
    ET.SubElement(item, f"{{{SPARKLE_NS}}}minimumSystemVersion").text = min_macos

    desc = notes.strip() or (
        f"Prezent {version} for macOS (Apple Silicon & Intel). "
        f"SHA-256: {digest}"
    )
    ET.SubElement(item, "description").text = desc

    enc_attrs = {
        "url": download_url,
        "length": str(file_size),
        "type": "application/octet-stream",
    }
    if ed_signature.strip():
        enc_attrs[f"{{{SPARKLE_NS}}}edSignature"] = ed_signature.strip()
    ET.SubElement(item, "enclosure", enc_attrs)

    tree = ET.ElementTree(rss)
    ET.indent(tree, space="  ")
    return tree


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate Sparkle 2 appcast.xml for macOS Prezent DMG.")
    parser.add_argument("--version", required=True, help="Release version, e.g. 1.6.0")
    parser.add_argument("--dmg", required=True, type=Path, help="Path to the packaged .dmg artifact")
    parser.add_argument("--download-url", required=True, help="Public HTTPS download URL of the .dmg")
    parser.add_argument("--output", required=True, type=Path, help="Destination appcast.xml path")
    parser.add_argument("--min-macos", default="14.0", help="Minimum supported macOS version (default: 14.0)")
    parser.add_argument("--ed-signature", default="", help="Sparkle EdDSA signature of this DMG (sign_update -p); installed apps reject an item without one")
    parser.add_argument("--notes", default="", help="Optional release notes text")
    parser.add_argument("--channel-link", default="https://github.com/prezent/prezent/releases")
    args = parser.parse_args()

    if not args.dmg.is_file():
        raise SystemExit(f"DMG file not found: {args.dmg}")

    tree = build_appcast(
        version=args.version,
        download_url=args.download_url,
        dmg_path=args.dmg,
        min_macos=args.min_macos,
        ed_signature=args.ed_signature,
        notes=args.notes,
        channel_link=args.channel_link,
    )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    tree.write(args.output, encoding="utf-8", xml_declaration=True)
    print(f"Wrote Sparkle appcast to {args.output} (version={args.version}, bytes={args.dmg.stat().st_size})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
