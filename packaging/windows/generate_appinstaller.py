#!/usr/bin/env python3
"""Generate the Windows MSIX .appinstaller file Prezent installs and updates from.

Updates are managed by Prezent itself (Settings > General > Updates), never by Windows on its own: the file has
no UpdateSettings, so App Installer does not check or update in the background. Prezent reads this file at its
stable URL, compares MainPackage/@Version with its own version and, when the operator allows it, stages the
update with PackageManager.AddPackageByAppInstallerFileAsync so it applies when Prezent is closed."""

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

    tree = ET.ElementTree(root)
    ET.indent(tree, space="  ")
    return tree


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate Prezent.appinstaller XML (install source and in-app update feed).")
    parser.add_argument("--version", required=True, help="Release version, e.g. 1.6.0 or 1.6.0.0")
    parser.add_argument("--appinstaller-uri", required=True, help="Stable public HTTPS URL of Prezent.appinstaller (releases/latest/download/...)")
    parser.add_argument("--msix-uri", required=True, help="Public HTTPS URL where the .msix package is hosted")
    parser.add_argument("--output", required=True, type=Path, help="Destination .appinstaller path")
    parser.add_argument("--package-name", default="Prezent.App")
    parser.add_argument("--publisher", default="CN=Prezent")
    parser.add_argument("--arch", default="x64")
    args = parser.parse_args()

    tree = build_appinstaller(
        version=args.version,
        appinstaller_uri=args.appinstaller_uri,
        msix_uri=args.msix_uri,
        package_name=args.package_name,
        publisher=args.publisher,
        architecture=args.arch,
    )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    tree.write(args.output, encoding="utf-8", xml_declaration=True)
    print(f"Wrote Windows AppInstaller manifest to {args.output} (version={normalize_msix_version(args.version)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
