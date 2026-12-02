#!/usr/bin/env python3
"""
Prezent Open-Domain Bible Pack Builder.
Compiles official public-domain Scripture sources (Berean Standard Bible [CC0],
World English Bible [PD], King James Version [PD]) from USFM/Zefania XML into
Prezent's offline SQLite FTS5 format.

Usage:
  python3 assets/bibles/build_open_bibles.py --usfm-dir ./bsb_usfm --abbrev BSB --name "Berean Standard Bible" --out ./bsb.pztbible
"""

from __future__ import annotations

import argparse
import re
import sqlite3
from pathlib import Path

USFM_BOOKS = {
    "GEN": 1, "EXO": 2, "LEV": 3, "NUM": 4, "DEU": 5, "JOS": 6, "JDG": 7, "RUT": 8,
    "1SA": 9, "2SA": 10, "1KI": 11, "2KI": 12, "1CH": 13, "2CH": 14, "EZR": 15, "NEH": 16,
    "EST": 17, "JOB": 18, "PSA": 19, "PRO": 20, "ECC": 21, "SNG": 22, "ISA": 23, "JER": 24,
    "LAM": 25, "EZK": 26, "DAN": 27, "HOS": 28, "JOL": 29, "AMO": 30, "OBA": 31, "JON": 32,
    "MIC": 33, "NAM": 34, "HAB": 35, "ZEP": 36, "HAG": 37, "ZEC": 38, "MAL": 39,
    "MAT": 40, "MRK": 41, "LUK": 42, "JHN": 43, "ACT": 44, "ROM": 45, "1CO": 46, "2CO": 47,
    "GAL": 48, "EPH": 49, "PHP": 50, "COL": 51, "1TH": 52, "2TH": 53, "1TI": 54, "2TI": 55,
    "TIT": 56, "PHM": 57, "HEB": 58, "JAS": 59, "1PE": 60, "2PE": 61, "1JN": 62, "2JN": 63,
    "3JN": 64, "JUD": 65, "REV": 66,
}

FOOTNOTE_RE = re.compile(r"\\(?:f|fe|x)\b.*?\\(?:f|fe|x)\*", re.DOTALL)
MARKER_RE = re.compile(r"\\\+?[a-zA-Z0-9]+\*?\s?")


def clean_usfm(text: str) -> str:
    text = FOOTNOTE_RE.sub("", text)
    text = re.sub(r"\|[^\\]+", "", text)
    text = MARKER_RE.sub("", text)
    return " ".join(text.split())


def parse_usfm_dir(usfm_dir: Path) -> list[tuple[int, int, int, str]]:
    verses: list[tuple[int, int, int, str]] = []
    files = sorted([p for p in usfm_dir.rglob("*") if p.suffix.lower() in {".usfm", ".sfm"}])
    for file in files:
        book = 0
        chap = 0
        vnum = 0
        buf: list[str] = []

        def flush() -> None:
            nonlocal vnum, buf
            if book > 0 and chap > 0 and vnum > 0 and buf:
                cleaned = clean_usfm(" ".join(buf))
                if cleaned:
                    verses.append((book, chap, vnum, cleaned))
            vnum = 0
            buf = []

        for raw_line in file.read_text(encoding="utf-8", errors="replace").splitlines():
            line = raw_line.strip()
            if not line:
                continue
            if line.startswith("\\id "):
                flush()
                parts = line.split()
                book = USFM_BOOKS.get(parts[1].upper(), 0) if len(parts) > 1 else 0
                chap = 0
            elif line.startswith("\\c "):
                flush()
                m = re.match(r"\\c\s+(\d+)", line)
                chap = int(m.group(1)) if m else 0
            elif line.startswith("\\v "):
                flush()
                m = re.match(r"\\v\s+(\d+)(?:-\d+)?\s*(.*)", line)
                if m:
                    vnum = int(m.group(1))
                    if m.group(2):
                        buf.append(m.group(2))
            elif vnum > 0 and (line.startswith(("\\p", "\\q", "\\m", "\\li")) or not line.startswith("\\")):
                body = line.split(" ", 1)[1] if line.startswith("\\") and " " in line else ("" if line.startswith("\\") else line)
                if body:
                    buf.append(body)
        flush()
    return verses


def main() -> None:
    parser = argparse.ArgumentParser(description="Compile USFM open-domain Bible into Prezent SQLite FTS5 pack.")
    parser.add_argument("--usfm-dir", type=Path, required=True)
    parser.add_argument("--abbrev", required=True)
    parser.add_argument("--name", required=True)
    parser.add_argument("--license", default="CC0 Public Domain")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()

    verses = parse_usfm_dir(args.usfm_dir)
    if not verses:
        raise SystemExit(f"No USFM verses found in {args.usfm_dir}")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    conn = sqlite3.connect(args.out)
    conn.executescript(
        """
        PRAGMA journal_mode = WAL;
        CREATE TABLE IF NOT EXISTS bibles (
            id TEXT PRIMARY KEY, abbreviation TEXT NOT NULL UNIQUE, name TEXT NOT NULL,
            language TEXT NOT NULL DEFAULT 'en', license TEXT NOT NULL DEFAULT 'Public Domain',
            copyright_notice TEXT NOT NULL DEFAULT ''
        );
        CREATE TABLE IF NOT EXISTS bible_verses (
            id INTEGER PRIMARY KEY AUTOINCREMENT, bible_id TEXT NOT NULL,
            book_num INTEGER NOT NULL, chapter INTEGER NOT NULL, verse INTEGER NOT NULL, text TEXT NOT NULL,
            UNIQUE(bible_id, book_num, chapter, verse)
        );
        CREATE VIRTUAL TABLE IF NOT EXISTS bible_verses_fts USING fts5(
            bible_id UNINDEXED, book_num UNINDEXED, chapter UNINDEXED, verse UNINDEXED, text, tokenize = 'unicode61'
        );
        """
    )
    bible_id = f"bible_{args.abbrev.lower()}"
    conn.execute(
        "INSERT OR REPLACE INTO bibles (id, abbreviation, name, language, license, copyright_notice) VALUES (?, ?, ?, 'en', ?, ?)",
        (bible_id, args.abbrev.upper(), args.name, args.license, f"{args.name} ({args.abbrev.upper()}) — {args.license}"),
    )
    conn.execute("DELETE FROM bible_verses WHERE bible_id = ?", (bible_id,))
    conn.execute("DELETE FROM bible_verses_fts WHERE bible_id = ?", (bible_id,))
    conn.executemany(
        "INSERT OR REPLACE INTO bible_verses (bible_id, book_num, chapter, verse, text) VALUES (?, ?, ?, ?, ?)",
        [(bible_id, b, c, v, t) for b, c, v, t in verses],
    )
    conn.executemany(
        "INSERT INTO bible_verses_fts (bible_id, book_num, chapter, verse, text) VALUES (?, ?, ?, ?, ?)",
        [(bible_id, b, c, v, t) for b, c, v, t in verses],
    )
    conn.commit()
    conn.close()
    print(f"Compiled {len(verses)} verses for {args.name} ({args.abbrev}) -> {args.out}")


if __name__ == "__main__":
    main()
