#!/usr/bin/env python3
"""
Prezent Public-Domain Hymnal Pack Builder.
Converts open-hymnal JSON files (e.g., open-hymnal-json / CC0 public-domain hymn collections)
into OpenLyrics XML files ready for bulk import into Prezent's offline SQLite FTS5 library.

Usage:
  python3 assets/hymns/build_public_domain_hymnal.py input_hymns.json output_dir/
"""

from __future__ import annotations

import json
import re
import sys
import xml.sax.saxutils as sax
from pathlib import Path


def slugify(name: str) -> str:
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")[:64] or "hymn"


def hymn_to_openlyrics(hymn: dict) -> str:
    title = sax.escape(str(hymn.get("title") or hymn.get("name") or "Untitled Hymn"))
    author = sax.escape(str(hymn.get("author") or "Public Domain"))
    verses = hymn.get("verses") or hymn.get("stanzas") or []

    verse_xml: list[str] = []
    for idx, v in enumerate(verses, start=1):
        text = v.get("text", "") if isinstance(v, dict) else str(v)
        lines = [sax.escape(ln.strip()) for ln in text.splitlines() if ln.strip()]
        if not lines:
            continue
        verse_xml.append(f'    <verse name="v{idx}"><lines>{"<br/>".join(lines)}</lines></verse>')

    chorus = hymn.get("chorus") or hymn.get("refrain")
    if chorus:
        clines = [sax.escape(ln.strip()) for ln in str(chorus).splitlines() if ln.strip()]
        if clines:
            verse_xml.append(f'    <verse name="c1"><lines>{"<br/>".join(clines)}</lines></verse>')

    return "\n".join([
        '<?xml version="1.0" encoding="UTF-8"?>',
        '<song xmlns="http://openlyrics.info/namespace/2009/song" version="0.8">',
        "  <properties>",
        f"    <titles><title>{title}</title></titles>",
        f"    <authors><author>{author}</author></authors>",
        "    <copyright>Public Domain</copyright>",
        "  </properties>",
        "  <lyrics>",
        *verse_xml,
        "  </lyrics>",
        "</song>",
        "",
    ])


def main() -> int:
    if len(sys.argv) != 3:
        print("Usage: build_public_domain_hymnal.py <input.json> <output_dir>")
        return 1
    src = Path(sys.argv[1])
    out_dir = Path(sys.argv[2])
    out_dir.mkdir(parents=True, exist_ok=True)
    data = json.loads(src.read_text(encoding="utf-8"))
    items = data if isinstance(data, list) else data.get("hymns", [])
    written = 0
    for idx, h in enumerate(items, start=1):
        xml = hymn_to_openlyrics(h)
        if "<verse" not in xml:
            continue
        fname = f"{idx:04d}_{slugify(str(h.get('title') or 'hymn'))}.xml"
        (out_dir / fname).write_text(xml, encoding="utf-8")
        written += 1
    print(f"Generated {written} Public-Domain OpenLyrics XML files in {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
