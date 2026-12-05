#!/usr/bin/env python3
"""Builds Prezent's built-in hymnal from the Open Hymnal Project's ABC files.

    python3 tools/hymnal/build_open_hymnal.py <openhymnal checkout> [--report]

Source: https://github.com/mzealey/openhymnal (a copy of openhymnal.org). Only scores whose header says
"copyright: public domain." are used. Lyrics come from the ABC `w:` lines (syllables under the notes) and
`W:` lines (extra verses printed below the music); poetic lines are split by the hymn's meter
(%OHMETRICAL, syllables per line) when the syllable count matches, otherwise at punctuation.

Writes core/src/ecosystem/open_hymnal_data.inc, which public_domain_hymnal.cpp includes.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "core/src/ecosystem/open_hymnal_data.inc"
MAX_LINES_PER_SLIDE = 4
MAX_LINE_CHARS = 52

# Scores without %OHMETRICAL: syllables per line, verse lines then refrain lines.
METER_OVERRIDES = {
    "The First Noel": [9, 11, 9, 10, 8, 8],
    "O Come, All Ye Faithful": [6, 6, 10, 5, 6, 7, 7, 7, 3],
    "In The Bleak MidWinter": [6, 5, 6, 5, 6, 5, 6, 5],
}
WEAK_LINE_ENDS = {"and", "the", "a", "an", "to", "of", "in", "with", "but", "or", "for", "my", "thy", "his", "our"}
# Echo or overlapping parts that do not read as one line of text.
SKIP_TITLES = {"Christ Arose", "Though in the Midst of Life We Be", "God the Father Be Our Stay"}


@dataclass
class Syl:
    text: str
    word_end: bool  # a word boundary follows this syllable


@dataclass
class Hymn:
    title: str
    author: str
    source: str
    slides: list[tuple[str, str]] = field(default_factory=list)  # (group label, text)


def tokenize_w(line: str) -> list[Syl]:
    """One ABC `w:` line -> syllables (one per note); `*` skips a note, `_` holds, `|` is a bar."""
    line = re.sub(r"^\s*\d+\.\s*~?", "", line)          # verse number "1.~"
    line = line.replace("\\-", "\x00")                    # literal hyphen
    syls: list[Syl] = []
    buf = ""

    def flush(word_end: bool) -> None:
        nonlocal buf
        if buf:
            syls.append(Syl(buf.replace("~", " ").replace("\x00", "-"), word_end))
            buf = ""
        elif word_end and syls:
            syls[-1].word_end = True

    after_hyphen = False  # "A- maz- ing": spaces after a hyphen do not end the word
    for ch in line:
        if ch == "-":
            flush(False)
            after_hyphen = True
        elif ch.isspace():
            if not after_hyphen:
                flush(True)
        elif ch in "*_|":
            flush(not after_hyphen)
        else:
            buf += ch
            after_hyphen = False
    if after_hyphen:
        flush(False)  # "a-" at the end of a system: the word goes on in the next one
    else:
        flush(True)
        if syls:
            syls[-1].word_end = True
    return syls


def join_words(syls: list[Syl]) -> list[tuple[str, int]]:
    """Syllables -> (word, syllable count)."""
    words: list[tuple[str, int]] = []
    cur, n = "", 0
    for s in syls:
        cur += s.text
        n += 1
        if s.word_end:
            words.append((cur, n))
            cur, n = "", 0
    if cur:
        words.append((cur, n))
    return words


def split_by_meter(words: list[tuple[str, int]], meter: list[int]) -> list[str] | None:
    """Lines of the meter's syllable counts. The meter may also list a refrain's lines, so a verse that
    covers only the first k lines (or the last k, for the refrain) is matched too."""
    total = sum(n for _, n in words)
    if not meter or total == 0:
        return None
    candidates = []
    if total % sum(meter) == 0:
        candidates.append(meter * (total // sum(meter)))
    for k in range(len(meter) - 1, 0, -1):
        if sum(meter[:k]) == total:
            candidates.append(meter[:k])
        if sum(meter[k:]) == total:
            candidates.append(meter[k:])
    for pattern in candidates:
        lines = _split(words, pattern)
        if lines is not None:
            return lines
    return None


def _split(words: list[tuple[str, int]], pattern: list[int]) -> list[str] | None:
    lines, cur, count, i = [], [], 0, 0
    for w, n in words:
        cur.append(w)
        count += n
        if count == pattern[i]:
            lines.append(" ".join(cur))
            cur, count, i = [], 0, i + 1
        elif count > pattern[i]:
            return None
    return lines if not cur else None


def fit_to_meter(words: list[tuple[str, int]], meter: list[int]) -> list[str] | None:
    """Closest fit when the syllables do not match the meter exactly (elisions, slurs, alleluias):
    breaks between words so each line is near its meter length, preferring breaks after punctuation."""
    total = sum(n for _, n in words)
    if not meter or total == 0:
        return None
    patterns = []
    reps = max(1, round(total / sum(meter)))
    patterns.append(meter * reps)
    for k in range(1, len(meter)):
        patterns += [meter[:k], meter[k:]]
    if any(w.lower().startswith("alleluia") for w, _ in words):
        # Meters leave out sung "Alleluia!" lines (4 syllables) after each line.
        for r in {1, reps}:
            patterns.append([x for line in meter * r for x in (line, 4)])
    best: tuple[float, list[str]] | None = None
    for pattern in patterns:
        if abs(sum(pattern) - total) > max(3, 0.15 * total) or len(pattern) > len(words):
            continue
        result = _fit(words, pattern)
        if result and (best is None or result[0] < best[0]):
            best = result
    return best[1] if best else None


def _fit(words: list[tuple[str, int]], pattern: list[int]) -> tuple[float, list[str]] | None:
    n, m = len(words), len(pattern)
    prefix = [0]
    for _, c in words:
        prefix.append(prefix[-1] + c)
    INF = float("inf")
    cost = [[INF] * (m + 1) for _ in range(n + 1)]
    back = [[-1] * (m + 1) for _ in range(n + 1)]
    cost[0][0] = 0.0
    for j in range(1, m + 1):
        for i in range(1, n + 1):
            for k in range(j - 1, i):
                if cost[k][j - 1] == INF:
                    continue
                syll = prefix[i] - prefix[k]
                c = abs(syll - pattern[j - 1]) * 2.0
                if i < n and words[i - 1][0][-1] not in ",;:.!?":
                    c += 1.5
                if i < n and words[i - 1][0].lower() in WEAK_LINE_ENDS:
                    c += 2.0
                if k > 0 and words[k][0][-1] in ",;:.!?" and words[k][1] == 1:
                    c += 1.5  # "Him," opening a line belongs to the line before
                total = cost[k][j - 1] + c
                if total < cost[i][j]:
                    cost[i][j], back[i][j] = total, k
    if cost[n][m] == INF:
        return None
    lines, i = [], n
    for j in range(m, 0, -1):
        k = back[i][j]
        lines.append(" ".join(w for w, _ in words[k:i]))
        i = k
    return cost[n][m], lines[::-1]


def split_by_punctuation(words: list[tuple[str, int]]) -> list[str]:
    lines, cur, count = [], [], 0
    for w, n in words:
        cur.append(w)
        count += n
        if (w[-1] in ",;:.!?" and count >= 5) or count >= 10:
            lines.append(" ".join(cur))
            cur, count = [], 0
    if cur:
        lines.append(" ".join(cur))
    return lines


def tidy(line: str) -> str:
    line = re.sub(r"\s+", " ", line).strip()
    line = re.sub(r"\s+([,;:.!?])", r"\1", line)
    line = re.sub(r"([,;:.!?])-+", r"\1", line)
    line = re.sub(r"\s*-+$", "\u2014", line)  # a dash ending the line
    return line[:1].upper() + line[1:] if line else line


def split_long(line: str) -> list[str]:
    """A line too wide to read from the back row splits at the comma nearest its middle."""
    if len(line) <= MAX_LINE_CHARS:
        return [line]
    cuts = [m.end() for m in re.finditer(r"[,;:!?] ", line)]
    if not cuts:
        return [line]
    cut = min(cuts, key=lambda c: abs(c - len(line) / 2))
    return [line[:cut].strip(), tidy(line[cut:])]


def to_slides(label: str, lines: list[str]) -> list[tuple[str, str]]:
    lines = [part for l in lines if l.strip() for part in split_long(tidy(l))]
    if not lines:
        return []
    count = -(-len(lines) // (MAX_LINES_PER_SLIDE + 1))  # slides of at most 5 lines, as even as possible
    size, extra = divmod(len(lines), count)
    chunks, start = [], 0
    for i in range(count):
        end = start + size + (1 if i < extra else 0)
        chunks.append(lines[start:end])
        start = end
    return [(label, "\n".join(c)) for c in chunks]


def author_of(c_lines: list[str]) -> str:
    for c in c_lines:
        m = re.match(r"\s*Words(?: and Music)?:\s*(.+)", c)
        if m:
            text = m.group(1).strip()
            text = re.split(r"\.\s{2,}|\.\s+(?=[A-Z][a-z]+:)", text)[0].strip().rstrip(".")
            return text[:160]
    return ""


def parse(path: Path, report: list[str]) -> Hymn | None:
    raw = path.read_bytes().decode("utf-8", errors="strict") if _is_utf8(path) else path.read_bytes().decode("latin-1")
    lines = raw.splitlines()
    title = next((l[2:].strip() for l in lines if l.startswith("T:")), "")
    c_lines = [l[2:].strip() for l in lines if l.startswith("C:")]
    copyright_line = next((c for c in c_lines if c.lower().startswith("copyright:")), "")
    if not re.match(r"copyright:\s*public domain\.", copyright_line, re.I):
        report.append(f"skip (not public domain): {path.name}: {copyright_line[:80]}")
        return None
    meter_line = next((l for l in lines if l.startswith("%OHMETRICAL")), "")
    meter = [int(x) for x in re.findall(r"\d+", meter_line)] or METER_OVERRIDES.get(title, [])
    if title in SKIP_TITLES:
        report.append(f"skip (listed): {path.name}")
        return None

    # Consecutive w: lines form a block (one staff system); the music between blocks separates them.
    blocks: list[list[str]] = []
    in_block = False
    extra: list[str] = []
    for l in lines:
        if l.startswith("w:"):
            if not in_block:
                blocks.append([])
                in_block = True
            blocks[-1].append(l[2:])
        else:
            if l.startswith("W:"):
                extra.append(l[2:])
            if l.strip() and not l.startswith("%"):
                in_block = False
    if not blocks:
        report.append(f"skip (no lyrics): {path.name}")
        return None

    n_verses = max(len(b) for b in blocks)
    verses: list[list[Syl]] = [[] for _ in range(n_verses)]
    refrain: list[Syl] = []
    refrain_started = False
    for b in blocks:
        if len(b) == n_verses and not refrain_started:
            for i, wl in enumerate(b):
                verses[i] += tokenize_w(wl)
        elif len(b) == 1 and n_verses > 1:
            refrain_started = True
            refrain += tokenize_w(b[0])
        elif len(b) == n_verses:  # verse text after a refrain section: treat as more refrain on line 1
            refrain += tokenize_w(b[0])
        else:
            for i, wl in enumerate(b):
                verses[min(i, n_verses - 1)] += tokenize_w(wl)

    # A refrain's first line printed under every verse ("O come, let us a- | dore Him"): the identical
    # ending of all verses moves to the start of the refrain.
    if refrain and n_verses > 1 and all(verses):
        common = 0
        while common < min(len(v) for v in verses) and \
                len({(v[-1 - common].text, v[-1 - common].word_end) for v in verses}) == 1:
            common += 1
        if common >= 3 and not verses[0][-1].word_end:
            tail = verses[0][-common:]
            # start the moved part at a word boundary
            while tail and len(verses[0]) - len(tail) > 0 and not verses[0][-len(tail) - 1].word_end:
                tail = verses[0][-len(tail) - 1:]
            refrain = [Syl(t.text, t.word_end) for t in tail] + refrain
            verses = [v[:-len(tail)] for v in verses]
            for v in verses:
                if v:
                    v[-1].word_end = True
        elif verses[0][-1].text[-1] not in ",;:.!?" and \
                sum(v[-1].text[-1] in ",;:.!?" for v in verses[1:]) * 2 >= len(verses) - 1:
            # Printed under verse 1 only (the other verses hold rests there): verse 1's text after its last
            # punctuation mark.
            v0 = verses[0]
            last_stop = max((j for j, t in enumerate(v0) if t.word_end and t.text[-1] in ";:.!?"), default=-1)
            lead_in = len(v0) - last_stop - 1 if last_stop >= 0 else 0
            if 0 < lead_in <= 16:
                refrain = [Syl(t.text, t.word_end) for t in verses[0][-lead_in:]] + refrain
                verses[0] = verses[0][:-lead_in]
                verses[0][-1].word_end = True

    hymn = Hymn(title=title, author=author_of(c_lines), source=path.parent.name)
    refrain_lines: list[str] = []
    if refrain:
        rw = join_words(refrain)
        refrain_lines = split_by_meter(rw, meter) or fit_to_meter(rw, meter) or split_by_punctuation(rw)

    def add_verse(number: int, lines_: list[str]) -> None:
        hymn.slides.extend(to_slides(f"Verse {number}", lines_))
        if refrain_lines:
            hymn.slides.extend(to_slides("Chorus", refrain_lines))

    for i, v in enumerate(verses):
        words = join_words(v)
        if not words:
            continue
        verse_lines = split_by_meter(words, meter)
        if verse_lines is None:
            if n_verses == 1 and not refrain:
                # Through-composed single stanza: meter may cover the whole thing only loosely.
                pass
            verse_lines = fit_to_meter(words, meter)
            if verse_lines is None:
                report.append(f"punctuation split: {title} verse {i + 1} ({sum(n for _, n in words)} syllables, meter {meter})")
                verse_lines = split_by_punctuation(words)
        add_verse(i + 1, verse_lines)

    # W: verses: plain text, already in lines, numbered "6.".
    stanza: list[str] = []
    number = len([v for v in verses if v])

    def flush_stanza() -> None:
        nonlocal stanza, number
        if stanza:
            number += 1
            add_verse(number, stanza)
            stanza = []

    for l in extra:
        t = l.strip()
        if not t:
            flush_stanza()
            continue
        m = re.match(r"^(\d+)\.\s*(.*)", t)
        if m:
            flush_stanza()
            t = m.group(2)
        stanza.append(t)
    flush_stanza()

    if not hymn.slides:
        report.append(f"skip (empty): {path.name}")
        return None
    return hymn


def _is_utf8(path: Path) -> bool:
    try:
        path.read_bytes().decode("utf-8")
        return True
    except UnicodeDecodeError:
        return False


def c_string(s: str) -> str:
    out = s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    return f'"{out}"'


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("checkout", type=Path)
    ap.add_argument("--report", action="store_true", help="print skipped files and punctuation-split verses")
    args = ap.parse_args()
    complete = args.checkout / "Complete"
    commit = subprocess.run(["git", "-C", str(args.checkout), "rev-parse", "HEAD"],
                            capture_output=True, text=True).stdout.strip() or "unknown"

    report: list[str] = []
    hymns: dict[str, Hymn] = {}
    for path in sorted(complete.rglob("*.abc")):
        h = parse(path, report)
        if h is None:
            continue
        key = re.sub(r"[^a-z]", "", h.title.lower())
        if key in hymns:  # same text to another tune: keep the first
            report.append(f"duplicate title: {h.title} ({path.name})")
            continue
        hymns[key] = h

    ordered = sorted(hymns.values(), key=lambda h: h.title.lower())
    out = [
        "// Generated by tools/hymnal/build_open_hymnal.py — do not edit by hand.",
        f"// Source: The Open Hymnal Project (openhymnal.org), via github.com/mzealey/openhymnal @ {commit}.",
        "// Only scores marked \"copyright: public domain.\" are included.",
        "// clang-format off",
    ]
    for h in ordered:
        slides = ", ".join(f"{{{c_string(lbl)}, {c_string(txt)}}}" for lbl, txt in h.slides)
        out.append(f"{{{c_string(h.title)}, {c_string(h.author)}, {{{slides}}}}},")
    out.append("// clang-format on")
    OUTPUT.write_text("\n".join(out) + "\n", encoding="utf-8")
    if args.report:
        print("\n".join(report))
    print(f"Wrote {len(ordered)} hymns to {OUTPUT.relative_to(ROOT)}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
