<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/brand/prezent-wordmark-dark.svg" />
  <source media="(prefers-color-scheme: light)" srcset="assets/brand/prezent-wordmark-light.svg" />
  <img src="assets/brand/prezent-wordmark-dark.svg" alt="Prezent — Open-Source Worship & Live Presentation Software" width="460" />
</picture>

<h3>Ultra-Lean, Native Open-Source Worship &amp; Live Presentation Software for macOS &amp; Windows</h3>

<p>
  <strong>Built for Sunday-morning reliability.</strong> Full-featured, permissively licensed (Apache-2.0) native replacement for ProPresenter &amp; EasyWorship — with a live-switchable familiarity UI, zero Electron bloat, first-class data migration, and broadcast-grade GPU compositing.
</p>

<p>
  <a href="https://github.com/zachwilke/prezent/actions/workflows/ci.yml">
    <img src="https://github.com/zachwilke/prezent/actions/workflows/ci.yml/badge.svg" alt="Cross-Platform CI" />
  </a>
  <a href="LICENSE">
    <img src="https://img.shields.io/badge/License-Apache_2.0-22D3EE.svg?style=flat&logo=apache&logoColor=white" alt="License: Apache 2.0" />
  </a>
  <img src="https://img.shields.io/badge/macOS-14%2B_Swift_%2B_Metal-0B0D12.svg?style=flat&logo=apple&logoColor=white" alt="macOS 14+ Swift + Metal" />
  <img src="https://img.shields.io/badge/Windows-11_C%23_%2B_D3D11-0078D4.svg?style=flat&logo=windows&logoColor=white" alt="Windows 11 C# + Direct3D 11" />
  <img src="https://img.shields.io/badge/Core-C%2B%2B20_%7C_C_ABI_v11-FB923C.svg?style=flat&logo=cplusplus&logoColor=white" alt="Core: C++20 | C ABI v11" />
  <a href="CONTRIBUTING.md">
    <img src="https://img.shields.io/badge/PRs-Welcome-10B981.svg?style=flat" alt="PRs Welcome" />
  </a>
</p>

<p>
  <a href="#why-prezent">Why Prezent?</a> &bull;
  <a href="#dual-ui-familiarity-layer">Dual-UI Switcher</a> &bull;
  <a href="#feature-overview">Features</a> &bull;
  <a href="#architecture">Architecture</a> &bull;
  <a href="#build--run">Build &amp; Run</a> &bull;
  <a href="#native-plugin-sdk">Plugin SDK</a> &bull;
  <a href="#licensing--permitted-use">Licensing &amp; Use</a> &bull;
  <a href="#contributing">Contributing</a>
</p>

</div>

---

## Why Prezent?

Churches, schools, and live-event production teams shouldn't have to choose between expensive per-seat subscription lock-in and sluggish browser-wrapped apps that stutter on Sunday morning.

- **Truly Native & Ultra-Lean:** Shared **C++20** engine powering native **Metal 3 + Apple Silicon Unified Memory + Media Engine NV12 + Swift** on macOS and **Direct3D 11.1 + Multi-Vendor GPU Acceleration (NVIDIA Optimus/NVDEC/NVENC, AMD PowerXpress/VCN/AMF, Intel Quick Sync/Iris Xe/Arc) + DXVA NV12 + decoupled Win32 flip-model HWNDs + C# / WinUI 3** on Windows. No Electron, no Chromium memory tax.
- **Zero Retraining Required:** Toggle instantly between **Studio Mode** (ProPresenter-familiar) and **Classic Mode** (EasyWorship-familiar) on the exact same backend — even mid-service with zero dropped frames.
- **Bring Your Existing Library Safely:** Strictly **read-only** migration engines import your existing ProPresenter and EasyWorship databases, slides, themes, props, and stage layouts without ever mutating your legacy files.
- **Sunday-Morning Crash Safety:** SQLite WAL-mode storage + live-state crash journal automatically restores active schedules and outputs, paired with fuzz-hardened parsers and zero-copy GPU video pipelines.
- **100% Open Source, Forever Free:** Permissively licensed under **Apache-2.0** with zero telemetry, zero watermarks, and zero paywalled broadcast features.

---

## Dual-UI Familiarity Layer

Switch workspaces anytime in **Settings** or the top toolbar. Both modes share the exact same SQLite database, show state machine, GPU compositor, and reusable UI modules — live outputs never drop a frame during a switch.

| Capability | **Studio Mode** *(ProPresenter-Familiar)* | **Classic Mode** *(EasyWorship-Familiar)* |
| :--- | :--- | :--- |
| **Operator Layout** | Left Library/Playlist &bull; Center Continuous Slide Grid &bull; Right Live Monitor &amp; Show Controls &bull; Collapsible Bottom Media/Scripture Dock | Left Schedule &bull; Center Preview Deck + **Go Live** &bull; Right Live Deck &amp; Output Monitor &bull; Bottom Tabbed Resource Area *(Songs / Scripture / Media / Themes)* |
| **Slide Firing** | 1-click direct-to-live slide grid with color-coded group headers *(Verse, Chorus, Bridge)* | Staged Preview-then-Live dual-deck workflow with explicit **Go Live** commit |
| **Drag &amp; Drop** | Drag Scripture, Songs, or Motion Backgrounds straight into the Playlist or onto slides | Drag Scripture, Songs, or Media straight into the Schedule or Preview deck |
| **Terminology &amp; Hotkeys** | Playlist, Looks, Props, Clear All/Slide/Media | Schedule, Go Live, Black, Logo, Clear |

---

## Feature Overview

### Show Control &amp; 8-Layer Broadcast Compositor
- **8 Independent Render Layers:** Screen Color (L1) &rarr; Live Camera / Video Input (L2) &rarr; Media Background (L3) &rarr; Slide (L4) &rarr; Announcements (L5) &rarr; Persistent Props (L6) &rarr; Real-Time Alerts / Live Captions (L7) &rarr; Cinema / Architectural Mask (L8).
- **Per-Screen Audience Looks:** Drive unlimited logical outputs simultaneously with independent routing rules and theme overrides (e.g., full-screen sanctuary projector with motion video + alpha-keyed transparent **Lower-Third** livestream output + lobby announcement display).
- **Pixel-Identical Cross-Platform Typography:** Deterministic **HarfBuzz + FreeType** shaping and rasterization ensures identical line breaks, auto-fit scaling, drop shadows, and **automatic RTL shaping** (Arabic, Hebrew, Syriac, Thaana) across macOS and Windows.
- **Linked-Text Tokens, Timers, Props &amp; Alerts:** Live countdown/elapsed timers with overrun indicators, persistent corner watermarks/props, nursery/parking alerts with auto-clear, and dynamic tokens (`{timer:countdown}`, `{clock:12h}`, `{slide:current}`, `{slide:next}`, `{scripture:ref}`).
- **Macros &amp; Slide Actions:** One-click colored show macros (`Worship Mode`, `Sermon Mode`, `Pre-Service`, `Emergency Clear`) and per-slide action triggers that fire automatically on slide advance.

### Scripture Engine (Drag &amp; Drop — BSB, ESV, NIV, NLT, NASB, WEB, KJV)
- **First-Class Translation Selection:** Built-in translation registry exposing **BSB (CC0)**, **ESV**, **NIV**, **NLT**, **NASB**, **WEB**, and **KJV** (plus any user-imported local Bible) directly in the macOS and Windows Scripture Docks.
- **Official BYOK Live API Connectors + Offline SQLite Cache:** Cache-first lookups (`< 1 ms` offline) with live automatic fetch &amp; incremental SQLite/FTS5 caching via **Crossway ESV API** (`api.esv.org`), **Tyndale NLT API** (`api.nlt.to`, ready out-of-the-box with `TEST` or your key), and **API.Bible** (`rest.api.bible`, pre-wired with official **NIV** `78a9f6124f344018-01` &amp; **NASB** `a761ca71e0b3ddcf-01` IDs).
- **Smart Scripture Paste &amp; Offline Importers:** Paste any copied passage directly into **ESV, NIV, NLT, or NASB** to cache offline for Sunday morning, or import full **USFM**, **OSIS XML**, and **Zefania XML** Bible files.
- **Instant Reference Parser &amp; FTS5 Search:** Type `jn 3:16-17`, `ps 23`, `1 cor 13:4-5`, or any keyword (`shepherd`, `grace`) for sub-millisecond full-text search and drag-and-drop straight into any schedule.

### SongSelect Drop-In, URL Lyric Editor &amp; Worship Ecosystem
- **Public URL Lyric Importer &amp; Interactive Lyric Editor:** Paste any public webpage URL containing song lyrics — Prezent extracts title, artist, CCLI #, copyright, and clean stanzas via Schema.org JSON-LD, semantic lyric containers, or lyric-density heuristics (with transparent CAPTCHA/bot-wall detection) and opens them in a live side-by-side **Lyric Editor** featuring one-click **Auto-Clean**, **Strip Chords** (inline `[G]` &amp; overhead chord charts), **Normalize Sections**, **Clean Punctuation**, and **2/4/6-Line Slide Reflow**.
- **Built-In SongSelect Browser + 1-Click Auto-Capture:** Native `WKWebView` / `WebView2` tab signed into your church's own `songselect.ccli.com` account — clicking **Copy Lyrics** or **Download (`.txt`/`.usr`/`.cho`)** automatically captures Title, Verses/Chorus (auto-paginated to 4 lines/slide), Authors, Copyright, and `CCLI Song #` in 1 click.
- **Instant Online Search (`LRCLIB` + `Hymnary.org`):** Free, zero-API-key lyric search across contemporary songs (`lrclib.net`) and scripture-indexed hymns (`hymnary.org`) with 1-click import &amp; schedule insertion.
- **Built-In Offline Public-Domain Hymnal:** 25 beloved classic sanctuary hymns pre-packaged offline in SQLite FTS5 (`< 1 ms` search, 100% Public Domain) + bulk `open-hymnal-json` converter ([`assets/hymns/build_public_domain_hymnal.py`](assets/hymns/build_public_domain_hymnal.py)).
- **ProPresenter (6 / 7 / 17–20+):** Schema-tolerant Protobuf &amp; XML reader importing `.pro`, `.pro6`, `.proTheme`, `.proProps`, and `.proStage` files.
- **EasyWorship (6 / 7):** Strictly read-only SQLite importer for `Songs.db`, `SongWords.db`, and `Themes.db` with a shared fuzz-tested RTF-to-RichText parser.
- **6 Additional Ecosystem Importers:** **OpenLyrics XML** (`.xml`), **ChordPro** (`.cho`/`.chopro`/`.crd` with automatic chord stripping), **CCLI SongSelect** (`.usr` &amp; `.txt`), **FreeShow** (`.show`/`.json`), **OpenLP** (`songs.sqlite` read-only), and **PowerPoint** (`.pptx`).
- **Portable `.pztpkg` Service Bundles:** Export and import complete self-contained schedules, slides, and media as standard inspectable ZIP archives.
- **Planning Center Services (PCO):** RFC 7636 PKCE OAuth 2.0 URL builder + JSON:API v2 plan/song/arrangement sync.
- **CCLI Usage Auto-Reporter:** Automatically logs live song displays (deduplicated per song per service date) and exports RFC 4180 **CSV** or **JSON** compliance reports.

### Broadcast I/O, Multi-Vendor GPU Acceleration, Audio &amp; Advanced Production
- **Multi-Vendor Hardware GPU Acceleration:**
  - **Windows (NVIDIA, AMD, Intel):** Automatic discrete high-performance adapter selection (`IDXGIFactory6` + `NvOptimusEnablement` + `AmdPowerXpressRequestHighPerformance`), live multi-GPU adapter selector, native D3D11.1 HLSL 8-layer compositor, zero-copy DXVA2/NV12 hardware video decode &amp; hardware H.264/HEVC encode (**NVDEC/NVENC**, **AMD VCN/AMF**, **Intel Quick Sync**), triple-buffered Flip-Model swap chains, and automatic GPU TDR (`DEVICE_REMOVED`) recovery.
  - **macOS (Apple Silicon M1–M4 &amp; Mac GPUs):** Apple GPU family detection (`Apple7`/`Apple8`/`Apple9` + `Metal 3`), zero-copy **`MTLStorageModeShared`** Unified Memory textures, native bi-planar `420v` **NV12** Apple Media Engine VideoToolbox decode (`CVMetalTextureCache` with per-frame flushing), triple-buffered ProMotion pacing, and zero-copy `IOSurface` GPU compositing for Syphon &amp; hardware `AVAssetWriter` recording.
- **Zero-Copy Video &amp; GPU Alpha Media:** Built-in zero-dependency **HAP / HAP Alpha / HAP Q (YCoCg) + Snappy** BC1/BC3 GPU texture decoder running in native HLSL &amp; Metal shaders.
- **Live Inputs &amp; Texture Sharing:** `AVCaptureSession` (macOS) and Media Foundation (Windows) live camera Layer 2, plus **IOSurface / Syphon** (macOS) and **DXGI Shared Texture / Spout2** (Windows).
- **Dynamic Broadcast Plugins (Apache-2.0 Clean):** Runtime-loaded (`dlopen` / `LoadLibrary`) **NDI** alpha output and **Blackmagic DeckLink** SDI probes — zero proprietary SDK binaries bundled.
- **Multi-Channel Audio Routing:** Discrete audio buses (`FOH Ch 1–2`, `Stream Ch 3–4`, `Stage Ch 5–6`) synced to CoreAudio / `AVAudioPlayer` (macOS) and WASAPI (Windows).
- **External Control &amp; LAN Web Apps:** Built-in **LAN Stage Display (`/stage`)**, **Mobile Wi-Fi Remote (`/remote`)**, **OpenAPI 3.1 REST / Bitfocus Companion API (`/v1/*`, [`schemas/openapi.yaml`](schemas/openapi.yaml))**, plus pure C++20 **OSC 1.0** and **Art-Net 4 DMX512** UDP senders.
- **Multi-Projector Edge Blending, Recording, Live Captions &amp; i18n:** GPU 4-corner keystone warping, perceptual gamma 4-edge blending, LED wall custom pixel-crop mapping, hardware H.264/HEVC **Local Program Recording** (`AVAssetWriter` / `IMFSinkWriter`) &amp; **RTMP** stream controller, rolling 2-line **Live Captions** pipeline, and 8-language UI localization (`en`, `es`, `pt`, `fr`, `de`, `ko`, `ar`, `he`).

---

## Architecture

```mermaid
flowchart TB
    subgraph T3["Tier 3 — Native Operator UIs (Hot-Swappable Studio & Classic Shells)"]
        MACUI["macOS Operator App<br/>Swift · AppKit / SwiftUI"]
        WINUI["Windows Operator App<br/>C# .NET 10 · WinUI 3 ([LibraryImport])"]
    end

    subgraph T2["Tier 2 — Platform-Native GPU, Media & Audio Engines"]
        MACENG["prezent-engine (macOS Obj-C++)<br/>Metal · AVFoundation · CoreAudio · IOSurface · AVAssetWriter"]
        WINENG["prezent-engine (Windows C++20)<br/>Direct3D 11 · Win32 DXGI HWNDs · Media Foundation · WASAPI · Spout2"]
    end

    subgraph T1["Tier 1 — Shared Portable Core (C++20 · Versioned C ABI v11)"]
        CORE["prezent-core<br/>SQLite WAL + FTS5 · 8-Layer Show Engine · HarfBuzz + FreeType RTL<br/>Scripture &amp; Migration Importers · .pztpkg · OpenAPI/OSC/DMX · Edge Blend"]
        PLUGINS["Native C ABI Plugin Host<br/>dlopen / LoadLibrary (prezent_plugin_sdk.h)"]
        BCAST["Dynamic Broadcast Bridges<br/>NDI &amp; DeckLink Runtime Probes"]
    end

    MACUI --> MACENG
    MACUI --> CORE
    WINUI --> WINENG
    WINUI --> CORE
    MACENG --> CORE
    WINENG --> CORE
    CORE <--> PLUGINS
    CORE --> BCAST
```

### Repository Structure

```text
prezent/
├── core/               # Tier 1: Shared portable C++20 core (prezent-core) & C ABI v11 headers
│   ├── include/prezent/# prezent_c.h (Core C ABI) & prezent_plugin_sdk.h (Plugin SDK v1)
│   ├── src/            # db, show, scripture, layout, importers, bundle, ecosystem, network, broadcast, production, plugins
│   └── tests/          # Unit, golden migration, fuzzing, WAL crash-recovery soak & live plugin tests
├── engine/             # Tier 2: Metal/AVFoundation (macos/), D3D11/Win32 (windows/), HAP decoder (common/)
├── apps/
│   ├── macos/          # Tier 3: Native Swift + AppKit/SwiftUI operator app (Studio & Classic shells)
│   └── windows/        # Tier 3: C# (.NET 10) [LibraryImport] CoreInterop, tests & WinUI 3 operator app
├── examples/           # Reference Apache-2.0 native C ABI sample plugin (hello_plugin.cpp)
├── schemas/            # SQLite schema reference dump (schema.sql, schema v3) & OpenAPI 3.1 Companion spec
├── assets/brand/       # Master Luminous Prism SVGs, tokens.json & Swift/C#/icon codegen
├── packaging/          # Signed macOS .dmg & Windows MSIX/Authenticode release packagers
└── docs/               # ADRs & Native C ABI Plugin SDK guide
```

---

## Build &amp; Run

### macOS (Apple Silicon / Intel, macOS 14+)

```bash
# Install build dependencies
brew install cmake pkg-config sqlite harfbuzz freetype

# Clone the repository
git clone https://github.com/zachwilke/prezent.git
cd prezent

# Build C++20 core, Metal engine, sample C ABI plugin & run full test/fuzz/soak suite
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
ctest --test-dir build --output-on-failure -V

# Build & run the native macOS Swift operator app
swift build --package-path apps/macos
swift run --package-path apps/macos
```

### Windows (Windows 11 x64)

```powershell
# Install native C++ dependencies via vcpkg
vcpkg install sqlite3:x64-windows harfbuzz:x64-windows freetype:x64-windows

# Clone the repository
git clone https://github.com/zachwilke/prezent.git
cd prezent

# Build C++20 core, Direct3D 11/Win32 engine & sample C ABI plugin
cmake -S . -B build -A x64 -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build --config Release --parallel

# Run C++20 unit/fuzz/soak tests & C# (.NET 10) [LibraryImport] P/Invoke verification
$env:PATH = "$PWD\build\core\Release;$env:VCPKG_ROOT\installed\x64-windows\bin;$env:PATH"
ctest --test-dir build -C Release --output-on-failure
dotnet run --project apps\windows\Prezent.CoreInterop.Tests\Prezent.CoreInterop.Tests.csproj -c Release

# Build native Windows WinUI 3 operator app
dotnet build apps\windows\Prezent.App\Prezent.App.csproj -c Release -p:Platform=x64
```

### Release Packaging

- **macOS (`.app` + Hardened Runtime `codesign` + `notarytool` + `.dmg`):** `./packaging/macos/build_dmg.sh 1.0.0`
- **Windows (Self-Contained WinUI 3 + Authenticode `signtool`):** `pwsh ./packaging/windows/package_msix.ps1 -Version 1.0.0`

---

## Operating Notes

### Library Files &amp; Backups

- **One library = one SQLite file** (WAL mode, schema v3; older libraries are upgraded in place when opened). [`schemas/schema.sql`](schemas/schema.sql) is the reference dump of the current schema, checked by the test suite. While the library is open, `<library>-wal` and `<library>-shm` sit next to it and belong to it.
- **`<library>.lock` is a single-instance lock**, not data: a second copy of Prezent that opens the same library is refused instead of corrupting it. Backup and sync tools should **skip `*.lock`**, and should copy the `-wal` file together with the database (or run while Prezent is closed).
- **`Media/` next to the library** holds graphics extracted from imported PowerPoint decks (`Media/prezent_pptx_media/`). Move and back it up together with the library file. Graphics that no slide uses any more are removed at the next PowerPoint import, unless another SQLite file (a second library, a backup copy) shares the folder.
- A library that cannot be opened is never deleted: the app can move it aside as `<library>.corrupt-<UTC timestamp>` and start a fresh one.

### LAN Remote Access

- The stage display (`/`, `/stage`) is open to the LAN as a passive confidence monitor. The Wi-Fi remote and the whole `/v1` REST API require the **remote access token** shown in the app; regenerating it there locks out every device that holds the old one immediately.
- Remote URL: `http://<ip>:<port>/remote?token=<token>`
- Bitfocus Companion / scripts: send `Authorization: Bearer <token>` or `X-Prezent-Token: <token>` with every `/v1` request (`?token=<token>` also works). A missing or wrong token gets `401`; a route called with the wrong method gets `405` with an `Allow` header. See [`schemas/openapi.yaml`](schemas/openapi.yaml).
- Transport is plain HTTP: use it on a trusted production network.

### Import Limits

Imported files are untrusted input; anything over these limits is refused or cut off with a message instead of exhausting memory or time.

| Source | Limit |
| :--- | :--- |
| Song text files (ChordPro, SongSelect, OpenLyrics, FreeShow) | 64 MiB per file |
| ProPresenter documents (`.pro`, `.pro6`, themes, props, stage) | 128 MiB per file |
| PowerPoint (`.pptx`) | 2,000 slides · 64 KiB of text per slide · 16 MiB per XML part, 256 MiB in total · 32 GiB of media |
| OpenLP / EasyWorship SQLite databases | 250,000 rows per query · 8 MiB per value, 256 MiB in total · 15 s of query time |
| Bible files (USFM, OSIS, Zefania) | 256 MiB per file or USFM folder · 200,000 verses |
| `.pztpkg` bundles | 100,000 archive entries; every entry is size- and CRC-checked |
| Pasted or fetched text (Smart Paste, web lyrics, PCO plans, BYOK passages) | 4 MiB per request |
| Migration folder scans | 500,000 files |

---

## Native Plugin SDK

Build native extensions in **C, C++, Rust, Zig, or Swift** against Prezent's stable, Apache-2.0 **C ABI Plugin SDK** ([`core/include/prezent/prezent_plugin_sdk.h`](core/include/prezent/prezent_plugin_sdk.h)) — no recompilation of Prezent required.

- Read the full developer guide: **[`docs/PLUGIN_SDK.md`](docs/PLUGIN_SDK.md)**
- Inspect the compiled reference plugin: **[`examples/sample_plugin/hello_plugin.cpp`](examples/sample_plugin/hello_plugin.cpp)**
- A loaded plugin library is **never unloaded** (no `dlclose` / `FreeLibrary`), and a plugin whose event handler throws is disabled for the rest of the session — the guide lists every lifetime and threading rule.

---

## Brand Identity &amp; Design System

Prezent uses the **Luminous Prism** visual system designed for dark projection booths and bright rehearsal prep:

| Token | Hex | Role |
| :--- | :--- | :--- |
| **Booth Canvas** | `#0B0D12` | Primary dark-room operator canvas (minimizes booth screen glare) |
| **Prism Cyan** | `#22D3EE` | Primary brand accent, active controls &amp; lower-third hairline |
| **Prism Coral** | `#FB923C` | Secondary brand prism &amp; announcements accent |
| **Tally Live** | `#EF4444` | Unmistakable red Live Output / Recording tally indicator |
| **Tally Preview** | `#10B981` | Emerald Preview / Ready / Online status indicator |
| **Scripture Amber** | `#F59E0B` | Scripture dock, verse references &amp; real-time alert highlights |

Master vectors live in [`assets/brand/`](assets/brand/) and single-source design tokens live in [`assets/brand/tokens.json`](assets/brand/tokens.json) (run `python3 assets/brand/generate_assets.py` to regenerate Swift, C#, `.icns`, and `.ico` assets).

---

## Licensing &amp; Permitted Use

Prezent is free and open-source software licensed under the **[Apache License, Version 2.0](LICENSE)** (see also [`NOTICE`](NOTICE)).

### What You Can Do (Plain-English Summary)

| Permission / Requirement | Status | Details |
| :--- | :---: | :--- |
| **Church, Ministry, School &amp; Nonprofit Use** | **Allowed** | Free to install on unlimited sanctuary, youth room, lobby, and volunteer computers — forever, with zero seats or subscriptions. |
| **Commercial &amp; Enterprise Live Events** | **Allowed** | Free to use for concerts, conferences, broadcast studios, and commercial AV production. |
| **Modify, Fork &amp; Redistribute** | **Allowed** | You may customize Prezent for your venue, fork it, or bundle it in hardware/software appliances. |
| **Build Open or Proprietary Plugins** | **Allowed** | You may author and distribute open-source or commercial closed-source plugins using [`prezent_plugin_sdk.h`](core/include/prezent/prezent_plugin_sdk.h). |
| **Patent Grant** | **Included** | Contributors grant an express patent license covering their contributions under Section 3 of Apache-2.0. |
| **Attribution &amp; Notice Retention** | **Required** | Redistributed source or binary builds must retain the [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE) files and state significant modifications. |
| **Warranty &amp; Liability** | **None** | Provided *"AS IS"* without warranties of any kind (see Sections 7–8 of [`LICENSE`](LICENSE)). |

> **Important Clarifications on Third-Party Integrations &amp; Trademarks**
> - **Zero-GPL Cleanroom Boundary:** Prezent never statically links GPL/AGPL dependencies or bundles proprietary vendor SDK binaries. Optional broadcast runtimes (**NDI Tools Runtime** and **Blackmagic Desktop Video / DeckLink**) are dynamically probed at runtime only if installed by the user.
> - **Scripture Copyright Compliance:** Offline Bible packs bundled or generated with Prezent use strictly Public Domain / CC0 translations (**BSB CC0**, **WEB**, **KJV**). Copyrighted translations (e.g., ESV, NIV, NLT, CSB) are accessed strictly through **Bring Your Own Key (BYOK)** official APIs under each user's own API terms.
> - **Trademarks:** *ProPresenter* is a registered trademark of Renewed Vision, LLC. *EasyWorship* is a registered trademark of Softouch Development, Inc. *NDI* is a registered trademark of Vizrt NDI AB. *DeckLink* is a registered trademark of Blackmagic Design Pty. Ltd. Prezent is an independent open-source project and is not affiliated with, endorsed by, or sponsored by any of these organizations.

---

## Contributing

We love contributions from church tech volunteers, broadcast engineers, native macOS/Windows developers, translators, and designers!

### Quick Contribution Flow

1. **Fork &amp; Clone:** Fork [zachwilke/prezent](https://github.com/zachwilke/prezent) and create a feature or fix branch from `main`.
2. **Build &amp; Test Locally:** Run `ctest`, `swift build` (macOS), and `dotnet run` on `Prezent.CoreInterop.Tests` (macOS/Windows) to confirm zero compiler warnings and 100% green tests.
3. **Open a Pull Request:** Describe your change using our [PR template](.github/PULL_REQUEST_TEMPLATE.md) and ensure both macOS and Windows CI checks pass.

### High-Impact Areas to Jump Into

- **Migration Corpus &amp; Edge Cases:** Share anonymized ProPresenter / EasyWorship / OpenLP / PowerPoint edge cases to expand our golden importer tests.
- **GPU Shaders &amp; Hardware Testing:** Test multi-display projector setups, NDI alpha feeds, Blackmagic DeckLink key+fill cards, Syphon/Spout2, and multi-channel audio interfaces.
- **Dual-UI Polish:** Refine Studio Mode &amp; Classic Mode keyboard workflows, slide/theme visual editors, and Windows WinUI 3 panels.
- **Translations &amp; RTL:** Add or verify languages in `core/src/production/captions_i18n.cpp`.
- **Community Plugins:** Build on-device Whisper speech-to-text bridges, lighting console integrations, or ATEM switcher triggers with [`docs/PLUGIN_SDK.md`](docs/PLUGIN_SDK.md).

Read the full contributor guide, build setup, and Apache-2.0 inbound=outbound policy in **[`CONTRIBUTING.md`](CONTRIBUTING.md)**, review our **[`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md)**, and report security issues privately via **[`SECURITY.md`](SECURITY.md)**.
