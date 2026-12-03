#!/usr/bin/env python3
"""Generate a Windows MSIX .appinstaller manifest for automatic WinUI 3 updates."""

from __future__ import annotations

import argparse
import re
import xml.etree.ElementTree as ET
from pathlib import Path

APPINSTALLER_NS = "http://schemas.microsoft.com/appx/appinstaller/2018"
ET.register_namespace("", APPINSTALLER_NS)


def normalize_msix_version(version: str) -> str:
    clean = version.strip().lstrip("vV")
    if not re.fullmatch(r"\d+\.\d+\.\d+(\.\d+)?", clean):
        raise ValueError(f"Version must be a.b.c or a.b.c.d, got '{version}'")
    parts = clean.split(".")
    if len(parts) == 3:
        parts.append("0")
    return ".".join(parts)


def build_appinstaller(
    version: str,
    appinstaller_uri: str,
    msix_uri: str,
    package_name: str = "Prezent.App",
    publisher: str = "CN=Prezent",
    architecture: str = "x64",
    hours_between_checks: int = 24,
) -> ET.ElementTree:
    msix_ver = normalize_msix_version(version)
    root = ET.Element(
        f"{{{APPINSTALLER_NS}}}AppInstaller",
        {
            "Uri": appinstaller_uri,
            "Version": msix_ver,
        },
    )
    ET.SubElement(
        root,
        f"{{{APPINSTALLER_NS}}}MainPackage",
        {
            "Name": package_name,
            "Publisher": publisher,
            "Version": msix_ver,
            "ProcessorArchitecture": architecture,
            "Uri": msix_uri,
        },
    )
    update_settings = ET.SubElement(root, f"{{{APPINSTALLER_NS}}}UpdateSettings")
    ET.SubElement(
        update_settings,
        f"{{{APPINSTALLER_NS}}}OnLaunch",
        {
            "HoursBetweenUpdateChecks": str(max(0, min(255, hours_between_checks))),
            "ShowPrompt": "true",
            "UpdateBlocksActivation": "false",
        },
    )
    ET.SubElement(update_settings, f"{{{APPINSTALLER_NS}}}AutomaticBackgroundTask")

    tree = ET.ElementTree(root)
    ET.indent(tree, space="  ")
    return tree


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate Prezent.appinstaller XML for Windows MSIX auto-updates.")
    parser.add_argument("--version", required=True, help="Release version, e.g. 1.6.0 or 1.6.0.0")
    parser.add_argument("--appinstaller-uri", required=True, help="Public HTTPS URL where Prezent.appinstaller is hosted")
    parser.add_argument("--msix-uri", required=True, help="Public HTTPS URL where the .msix package is hosted")
    parser.add_argument("--output", required=True, type=Path, help="Destination .appinstaller path")
    parser.add_argument("--package-name", default="Prezent.App")
    parser.add_argument("--publisher", default="CN=Prezent")
    parser.add_argument("--arch", default="x64")
    parser.add_argument("--hours", type=int, default=24)
    args = parser.parse_args()

    tree = build_appinstaller(
        version=args.version,
        appinstaller_uri=args.appinstaller_uri,
        msix_uri=args.msix_uri,
        package_name=args.package_name,
        publisher=args.publisher,
        architecture=args.arch,
        hours_between_checks=args.hours,
    )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    tree.write(args.output, encoding="utf-8", xml_declaration=True)
    print(f"Wrote Windows AppInstaller manifest to {args.output} (version={normalize_msix_version(args.version)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
