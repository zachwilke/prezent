# ADR 0003: Permissive Licensing, Broadcast SDKs & Legal Scripture Strategy

- **Status:** Accepted
- **Date:** 2026-12-02

## Context
Prezent must be genuinely open-source and permissively licensed, distribute cleanly via GitHub, macOS notarized bundles, and Windows installers, interop with industry broadcast runtimes (NDI, DeckLink, LGPL FFmpeg), and deliver rich offline drag-and-drop Scripture without infringing Bible copyrights.

## Decision
1. **License:** Apache License 2.0 (`LICENSE`) — permissive with explicit patent grant.
2. **Broadcast Runtimes:** Syphon (BSD) and Spout2 (BSD) link directly; NDI and Blackmagic DeckLink load dynamically at runtime (`dlopen`/`LoadLibrary`) when installed by the user; optional extended codec support uses LGPL-only FFmpeg (`--disable-gpl`) loaded dynamically.
3. **Scripture:**
   - Bundle/index public-domain translations offline (**Berean Standard Bible [CC0]**, **World English Bible**, **KJV**, **ASV**, **OEB [CC0]**) in SQLite FTS5.
   - Support universal open formats (**USFM/USX**, **OSIS XML**, **Zefania XML**, **OpenSong XML**).
   - Provide **BYOK** (Bring-Your-Own-Key) connectors for copyrighted APIs (**Crossway ESV API**, **API.Bible**) with compliant volatile caching and automatic copyright attribution footers.
4. **Migration Boundary:** ProPresenter & EasyWorship importers open source directories strictly read-only and never circumvent proprietary Bible DRM.
