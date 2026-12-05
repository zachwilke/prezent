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
    <img src="https://github.com/zachwilke/prezent/actions/workflows/ci.yml/badge.svg?branch=main" alt="Cross-Platform CI" />
  </a>
  <a href="https://github.com/zachwilke/prezent/actions/workflows/release.yml">
    <img src="https://img.shields.io/badge/Releases-Signed_DMG_%2B_MSIX-6366F1.svg?style=flat&logo=githubactions&logoColor=white" alt="Signed Releases: macOS DMG + Windows MSIX" />
  </a>
  <a href="LICENSE">
    <img src="https://img.shields.io/badge/License-Apache_2.0-22D3EE.svg?style=flat&logo=apache&logoColor=white" alt="License: Apache 2.0" />
  </a>
  <img src="https://img.shields.io/badge/macOS-14%2B_Swift_%2B_Metal_3-0B0D12.svg?style=flat&logo=apple&logoColor=white" alt="macOS 14+ Swift + Metal 3" />
  <img src="https://img.shields.io/badge/Windows-11_C%23_%2B_D3D11-0078D4.svg?style=flat&logo=windows&logoColor=white" alt="Windows 11 C# + Direct3D 11" />
  <img src="https://img.shields.io/badge/Core-C%2B%2B20_%7C_C_ABI_v16-FB923C.svg?style=flat&logo=cplusplus&logoColor=white" alt="Core: C++20 | C ABI v16" />
  <a href="CONTRIBUTING.md">
    <img src="https://img.shields.io/badge/PRs-Welcome-10B981.svg?style=flat" alt="PRs Welcome" />
  </a>
</p>

<p>
  <a href="#screenshots">Screenshots</a> &bull;
  <a href="#why-prezent">Why Prezent?</a> &bull;
  <a href="#dual-ui-familiarity-layer">Dual-UI Switcher</a> &bull;
  <a href="#feature-overview">Features</a> &bull;
  <a href="#architecture">Architecture</a> &bull;
  <a href="#build--run">Build &amp; Run</a> &bull;
  <a href="#native-plugin-sdk">Plugin SDK</a> &bull;
  <a href="#licensing--permitted-use">Licensing &amp; Use</a> &bull;
  <a href="#contributing">Contributing</a>
</p>

<br />

<img src="docs/screenshots/studio-mode.png" alt="Prezent Studio Mode — ProPresenter-familiar workspace with 1-click live slide grid, Live Monitor, Macros, and Scripture Dock" width="100%" />
<p><sub><strong>Studio Mode (ProPresenter-Familiar)</strong> — 1-click live slide grid, Metal/Direct3D 11 live monitor, show macros, schedule file controls, and drag-and-drop Scripture dock.</sub></p>

</div>

---

## Why Prezent?

Churches, schools, and live-event production teams shouldn't have to choose between expensive per-seat subscription lock-in and sluggish browser-wrapped apps that stutter on Sunday morning.

- **Truly Native & Ultra-Lean:** Shared **C++20** engine powering native **Metal 3 + Apple Silicon Unified Memory + Media Engine NV12 + Swift** on macOS and **Direct3D 11.1 + Multi-Vendor GPU Acceleration (NVIDIA Optimus/NVDEC/NVENC, AMD PowerXpress/VCN/AMF, Intel Quick Sync/Iris Xe/Arc) + WASAPI + Media Foundation + decoupled Win32 flip-model HWNDs + C# / WinUI 3** on Windows. Sub-second cold launch, zero-idle GPU pacing, no Electron, no Chromium memory tax.
- **Zero Retraining Required:** Toggle instantly between **Studio Mode** (ProPresenter-familiar) and **Classic Mode** (EasyWorship-familiar) on the exact same backend — even mid-service with zero dropped frames. Every pane is cleanly resizable on both macOS and Windows.
- **Built to Leapfrog Legacy Booth Tools:** Includes a **WYSIWYG Visual Theme & Slide Designer**, **simultaneous multi-screen HDMI + Native Stage + NDI Alpha**, **12-key Ambient Worship Pads**, **live Planning Center OAuth2 sync**, **Bilingual dual-language slides**, **free offline on-device Live Captions + `/captions` phone reader**, **live Musician Chords with per-device transpose & Nashville numbers**, **Zero-Config LAN Multi-Machine Sync**, **Volunteer Booth Lock**, and a **1-click Sunday Pre-Flight Check**.
- **Bring Your Existing Library Safely:** Strictly **read-only** migration engines import your existing ProPresenter and EasyWorship databases, slides, themes, props, and stage layouts without ever mutating your legacy files.
- **Sunday-Morning Crash Safety & Instant Backups:** SQLite WAL-mode storage (schema v5) + 50-step Undo/Redo + live-state crash journal automatically restores active schedules and outputs, paired with **millisecond single-file `.pztbackup` full configuration snapshots**, **live atomic restore**, keep-awake power assertions (default ON), fuzz-hardened parsers, and bounded-VRAM GPU pipelines.
- **100% Open Source, Forever Free:** Permissively licensed under **Apache-2.0** with zero telemetry, zero watermarks, and zero paywalled broadcast features.

---

## Screenshots

<p align="center">
  <img src="docs/screenshots/phone-remote.png" alt="Prezent Wi-Fi Phone Remote — Scan the QR code on macOS or Windows to control your show live from any phone or tablet browser" width="96%" />
  <br />
  <sub><strong>Wi-Fi Phone Remote &amp; QR Pairing (Off by Default)</strong> — Turn on, scan with any phone camera on local Wi-Fi, and control slides, schedule, blackout, looks, macros, timers, and alerts with built-in macOS &amp; Windows firewall detection.</sub>
</p>

| **Classic Mode** *(EasyWorship-Familiar Dual Preview + Go Live)* | **Interactive Screen Positioning Studio** *(macOS &amp; Windows)* |
| :---: | :---: |
| <img src="docs/screenshots/classic-mode.png" alt="Prezent Classic Mode — EasyWorship-familiar Schedule, Preview deck with Go Live, Live deck, and tabbed Resource area" width="100%" /> | <img src="docs/screenshots/screen-positioning.png" alt="Prezent Interactive Screen Positioning Studio — Multi-display arrangement stage with magnetic snapping, 4-corner keystone warp, edge blending, and LED crop" width="100%" /> |
| **Full Configuration Backups &amp; Schedule Files** *(Settings &rarr; Backups)* | **LAN Stage Display** *(Confidence Monitor at `/stage`)* |
| <img src="docs/screenshots/backups-schedules.png" alt="Prezent Backups & Schedules — Single-file .pztbackup full configuration snapshots with live restore and .pztsched / .pztpkg schedule file controls" width="100%" /> | <img src="docs/screenshots/stage-display.png" alt="Prezent LAN Stage Display — Live confidence monitor showing Current Slide, Next Slide, Countdown Timer, Clock, Slide Notes, and Stage Message" width="100%" /> |
| **A/V Sync Calibration &amp; Automatic Measurement** *(Screen Positioning &rarr; Projector Calibration)* | **A/V Sync Test Pattern** *(1 Hz flash + 1 kHz beep, millisecond vernier)* |
| <img src="docs/screenshots/av-sync-calibration.png" alt="Prezent A/V Sync Calibration — room audio delay, per-screen picture delay, separate stream/NDI audio delay, and an automatic camera + microphone measurement with a one-click Apply" width="100%" /> | <img src="docs/screenshots/av-sync-test-pattern.png" alt="Prezent A/V Sync Test Pattern — white flash and 1 kHz beep on every beat, with a ±500 ms vernier and frame strip showing whether the sound is early or late" width="100%" /> |

---

## Dual-UI Familiarity Layer

Choose your preferred booth layout during first-launch onboarding or switch anytime in **Settings &rarr; General**. Both modes share the exact same SQLite database, show state machine, GPU compositor, resizable split-pane layout, and reusable UI modules — live outputs never drop a frame during a switch.

| Capability | **Studio Mode** *(ProPresenter-Familiar)* | **Classic Mode** *(EasyWorship-Familiar)* |
| :--- | :--- | :--- |
| **Operator Layout** | Left Library/Playlist &bull; Center Continuous Slide Grid &bull; Right Live Monitor &amp; Show Controls &bull; Collapsible Bottom Media/Scripture Dock | Left Schedule &bull; Center Preview Deck + **Go Live** &bull; Right Live Deck &amp; Output Monitor &bull; Bottom Tabbed Resource Area *(Songs / Scripture / Media / Themes)* |
| **Slide Firing** | 1-click direct-to-live slide grid with color-coded group headers *(Verse, Chorus, Bridge)* | Staged Preview-then-Live dual-deck workflow with explicit **Go Live** commit |
| **Drag &amp; Drop** | Drag Scripture, Songs, PowerPoint, `.pztsched`, or Motion Backgrounds straight into exact Playlist slots | Drag Scripture, Songs, PowerPoint, `.pztsched`, or Media straight into the Schedule or Preview deck |
| **Appearance &amp; Comfort** | **Booth Dark**, **Light Mode**, and **Low Light (Crowd)** stealth console dimmer with Warm Sanctuary Filter *(dims operator console only — live outputs stay at 100%)* | Identical Dark / Light / Low Light stealth dimming + **Keep Computer &amp; Displays Awake** while open |
| **Terminology &amp; Hotkeys** | Playlist, Looks, Props, Clear All/Slide/Media (`F1–F7`) | Schedule, Go Live (`Page Down`), Alerts, Black, Logo, Clear |

---

## Feature Overview

### Visual Theme &amp; Slide Designer, Bilingual Slides &amp; Song Arrangements
- **WYSIWYG Theme &amp; Slide Designer (`⇧⌘T` / `Ctrl+Shift+T`):** Design reusable sanctuary, scripture, and transparent lower-third themes with a live **HarfBuzz + FreeType** preview canvas — drag and resize text bounding boxes with magnetic snapping, customize font family/weight/size/spacing, stroke outline width &amp; color, drop shadow X/Y offset, scrim bars, ALL CAPS, and transparent alpha backgrounds. Apply to a single song or the entire schedule in 1 click.
- **Legal Copyright &amp; CCLI Footer Overlay:** Automatically renders song title, author, copyright notice, CCLI Song #, and your church's CCLI License # on the **First**, **Last**, **First &amp; Last**, or **All** slides.
- **Bilingual / Dual-Language Slides:** Add optional secondary-language lyrics per slide with independent secondary font size &amp; color on Themes (e.g., English white top + Spanish cyan bottom) — supported natively in the deterministic renderer, Stage Display, and `.pztsched` files.
- **Non-Destructive Song Arrangements &amp; Quick Inline Slide Edit (`⌘E` / `Ctrl+E`):** Build custom section playback orders (`Verse 1 -> Chorus -> Bridge -> Chorus`) per service without duplicating slides, and fix typos, speaker notes, bilingual text, musician chords, auto-advance timers, or per-slide transitions live on air — repeated sections sync immediately.
- **6 GPU Slide Transitions &amp; 50-Step Undo / Redo (`⌘Z`/`⇧⌘Z`, `Ctrl+Z`/`Ctrl+Y`):** Hardware-accelerated **Cut**, **Dissolve**, **Fade Through Black**, **Slide Left**, **Slide Right**, and **Push Up** transitions (global or per-slide override) in both Metal 3 and Direct3D 11, backed by a bounded 50-step Undo/Redo command stack covering schedule, slide, and theme edits.

### Show Control, Simultaneous Multi-Output Screens &amp; Custom Stage Display
- **8 Independent Render Layers:** Screen Color (L1) &rarr; Live Camera / Video Input (L2) &rarr; Media Background (L3) &rarr; Slide (L4) &rarr; Announcements (L5) &rarr; Persistent Props (L6) &rarr; Real-Time Alerts / Live Captions (L7) &rarr; Cinema / Architectural Mask (L8).
- **Simultaneous Multi-Output Screens &amp; Native HDMI Stage Display:** Assign independent physical HDMI/DisplayPort displays to **Main Sanctuary**, **Native HDMI Stage Display**, **Livestream Lower-Third**, and **Lobby Announcements** simultaneously — alongside live NDI alpha output — with pixel-identical Live &amp; Preview monitor rendering on both macOS and Windows.
- **Custom Stage Display Layout Editor:** Visually drag, resize, toggle, scale, and color-code stage widgets (`Current Slide`, `Next Slide`, `Wall Clock`, `Countdown Timer`, `Speaker / Band Notes`, `Stage Message`, `Slide Progress Bar`) — saved layouts update **both** physical HDMI Stage Displays and the LAN `/stage` web page live.
- **Foreground Media Transport &amp; Watch Folders / Smart Media Library:** Distinct **Background Loop** (muted looping behind lyrics) vs. **Foreground Video** (play-once with audio, scrubbable timeline, volume/mute, in/out trim markers, and end actions: `Clear`, `Hold Last Frame`, `Next Slide`), per-slide **Go-to-Next Auto-Advance** announcement loops, and auto-watched local/cloud media folders (`FSEvents` on macOS, `FileSystemWatcher` on Windows) with tag filtering (`Motion`, `Stills`, `Announcements`, `Videos`).
- **Pixel-Identical Cross-Platform Typography:** Deterministic **HarfBuzz + FreeType** shaping and rasterization ensures identical line breaks, auto-fit scaling, drop shadows, and **automatic RTL shaping** (Arabic, Hebrew, Syriac, Thaana) across macOS and Windows.
- **Linked-Text Tokens, Timers, Props, Alerts &amp; Macros:** Live countdown/elapsed timers with overrun indicators, persistent corner props, nursery/parking alerts with auto-clear, dynamic tokens (`{timer:countdown}`, `{clock:12h}`, `{slide:current}`, `{slide:next}`, `{scripture:ref}`), one-click colored show macros, and **Automated Wall-Clock Service Intervals**.

### Sunday-Morning Safety &amp; Leapfrog Differentiators
- **Zero-Config LAN Multi-Machine Sync ("Network Link"):** Pair a primary booth machine with a backup laptop or dedicated livestream computer over LAN using the 128-bit Bearer token — supports **Follow Leader** live cue mirroring (`/v1/sync/state`) and conflict-safe SQLite **Library &amp; Schedule Delta Sync** (`/v1/sync/delta`).
- **Free Offline On-Device Live Captions + `/captions` Phone Reader:** Built-in zero-cost, zero-cloud live transcription (**Apple `SFSpeechRecognizer` + `AVAudioEngine`** on macOS; local **`whisper.cpp` CLI bridge** + manual push on Windows) feeding Layer 7 lower-third captions AND a WCAG AAA high-contrast congregational `/captions` web page with adjustable font size and scannable QR code.
- **Musician Stage View with Live Chords &amp; Per-Device Transpose (`/stage?mode=chords`):** ChordPro imports preserve inline chords (`[G]`, `[C/E]`, `[Dsus4]`) alongside clean congregation lyrics. Every band member on their own iPad/phone independently toggles **Chords**, **Transpose (`-6` to `+6` semitones)**, or **Nashville Number System (`1-4-5`)** — persisted per device while following the live slide automatically.
- **Volunteer Booth Lock / Safe Operate Mode:** One-click lock toggle with optional **SHA-256 salted PIN** that hides/disables destructive actions (Clear Schedule, Delete, Settings, Theme/Stage edits) so Sunday volunteers can confidently fire slides, timers, and alerts without risk.
- **1-Click Sunday Pre-Flight Check (`⇧⌘K` / `Ctrl+Shift+K`):** Sub-second pre-service checklist auditing SQLite library health, active schedule &amp; missing media scan, CCLI license #, timer readiness, external displays/screens, keep-awake assertion, and OS firewall status with 1-click fixes.

### Scripture Engine (Drag &amp; Drop — BSB, ESV, NIV, NLT, NASB, WEB, KJV)
- **First-Class Translation Selection:** Built-in translation registry exposing **BSB (CC0)**, **ESV**, **NIV**, **NLT**, **NASB**, **WEB**, and **KJV** (plus any user-imported local Bible) directly in the macOS and Windows Scripture Docks.
- **Official BYOK Live API Connectors + Offline SQLite Cache:** Cache-first lookups (`< 1 ms` offline) with live automatic fetch &amp; incremental SQLite/FTS5 caching via **Crossway ESV API** (`api.esv.org`), **Tyndale NLT API** (`api.nlt.to`, ready out-of-the-box with `TEST` or your key), and **API.Bible** (`rest.api.bible`, pre-wired with official **NIV** `78a9f6124f344018-01` &amp; **NASB** `a761ca71e0b3ddcf-01` IDs).
- **Smart Scripture Paste &amp; Offline Importers:** Paste any copied passage directly into **ESV, NIV, NLT, or NASB** to cache offline for Sunday morning, or import full **USFM**, **OSIS XML**, and **Zefania XML** Bible files.
- **Instant Reference Parser, Fuzzy Search &amp; Autocomplete:** Type `jn 3:16-17`, `ps 23`, `1 cor 13:4-5`, partial book names, or multi-word keywords (`green pastures`, `love patient`) for sub-millisecond fuzzy FTS5 search with live autocomplete and drag-and-drop straight into any schedule.

### Backups &amp; Portable Schedule Files (`.pztbackup`, `.pztsched`, `.pztpkg`)
- **Instant Single-File Full Configuration Backups (`.pztbackup`):** Export your entire Prezent setup in milliseconds from **Settings &rarr; Backups** or the **File** menu using the SQLite Online Backup API + streaming ZIP — capturing library songs &amp; presentations, schedules, screen geometry &amp; warp calibration, looks, themes, macros, timers, props, stage layouts, CCLI history, UI preferences, and optional embedded slide media.
- **Live Atomic Restore (Zero Restart):** Pre-inspects any `.pztbackup` archive (showing creation timestamp, item/screen/theme/macro/media counts, and file size), verifies SQLite integrity (`PRAGMA quick_check`) before touching live state, atomically replaces the running database in place, remaps bundled media paths across machines, and refreshes the live UI immediately.
- **Save, Open, Import &amp; Export Schedules (`.pztsched` &amp; `.pztpkg`):**
  - Save lightweight human-readable UTF-8 JSON **`.pztsched`** schedule files (`⌘S` / `Ctrl+S`, Save As, Open/Replace `⌘O` / `Ctrl+O`, Import/Append, or drag-and-drop onto the Schedule) with automatic library deduplication and missing-item recreation when opened on another computer.
  - Export self-contained **`.pztpkg`** ZIP64 service bundles with embedded slide and background media for full offline portability.
  - Quick Save, Open, and file-action controls live directly in the Schedule / Playlist header, the **File** menu, and **Settings &rarr; Backups**.

### Wi-Fi Phone Remote (QR Code Pairing) &amp; Desktop Firewall Helper
- **Off by Default, Instant QR Pairing:** Enable Phone Remote from the top-bar **QR code button**, **Settings &rarr; Network** (`Audio & Network` on Windows), or the **Screens** menu. Prezent displays a crisp scannable QR code (native CoreImage on macOS; zero-dependency ISO/IEC 18004 vector QR encoder on Windows) embedding a 128-bit access token that is saved to `sessionStorage` and immediately scrubbed from the phone browser URL bar.
- **Touch-First Locally Hosted Web Remote (`/remote`):** Control your show from any iPhone, Android phone, or tablet on your local Wi-Fi — no app store download or internet required:
  - **Show:** Live On-Air card with Up Next preview and swipe left/right navigation, quick horizontal schedule switcher, and 2-column tap-to-fire slide deck.
  - **Schedule:** Full service playlist with slide counts, live badge, and 1-tap Go.
  - **Controls:** Live **Blackout**, **Logo**, and **Stage Only** toggles, layer clears (`Clear All / Slide / Media / Props / Alert`), **Go Live Preview**, **Looks**, **Macros**, and **Props**.
  - **Stage:** Live ticking **Timers** (`Start / Pause / Reset`), private **Stage Confidence Messages**, and **Live Audience Alerts / Nursery Codes**.
  - **4-Mode QR Pairing Switcher:** Switch the scannable QR code between **Phone Remote** (`/remote`), **Stage Display** (`/stage`), **Musician Chords** (`/stage?mode=chords`), and **Live Captions** (`/captions`), or rotate the access code anytime to disconnect previously paired devices.
- **Local Firewall Detection &amp; 1-Click Official Fix:** Automatically checks **macOS Application Firewall (`socketfilterfw`)** and **Windows Defender Firewall (`netsh advfirewall`)** plus a live LAN reachability probe whenever Phone Remote is turned on. If incoming connections are blocked (e.g., Block-All mode, hidden Windows block rules, or missing allow rules), Prezent alerts you right in the GUI and provides an official OS-elevated (macOS administrator prompt / Windows UAC) **Allow in Firewall…** button that adds a scoped allow rule and re-verifies connectivity.

### Interactive Screen Positioning Studio (macOS &amp; Windows)
- **Visual Display Arrangement Stage:** Drag-and-drop physical monitors with magnetic edge/corner alignment snapping, flush non-overlapping contact resolution, live full-screen **Identify Displays** overlays, and direct OS topology sync (`CGConfigureDisplayOrigin` on macOS; `SetDisplayConfig` CCD API on Windows).
- **Interactive Projection Geometry &amp; Calibration:** Real-time 4-corner keystone warp canvas with magnetic snapping, quad pan &amp; uniform scale controls, perceptual cosine-gamma 4-edge blending sliders, visual LED wall pixel-crop dragging, and one-click presets synced live to the Metal / Direct3D 11 shader pipeline.
- **Projector Calibration Test Patterns:** Alignment grid, SMPTE HD color bars, edge-blend overlap rulers, focus / LED cabinet map, grayscale &amp; color purity, broadcast safe areas, or your own chart — projected through the live warp / blend / LED-crop pipeline on one screen or all of them, and exportable as lossless PNGs for LED processors and switchers.
- **A/V Sync Test:** A white flash and a 1 kHz beep on every beat from one shared clock, with a sweeping ±500 ms vernier that shows whether the sound arrives early or late. The beep is pre-compensated for the audio device's own output latency and plays at a safe −20 dBFS through the program bus fader.
- **Automatic A/V Sync Measurement:** Put a webcam or an iPhone (via Continuity Camera) at an audience seat, point it at the screen, and press **Measure**. Prezent times the light and the sound as they actually arrive over 10 beats, reports something like *"Sound arrives 46 ms after the picture ±1 ms"*, and suggests the smallest audio and picture delays that cancel it — applied in one click. Confirm the first measurement on a new rig by eye and ear: capture devices can add a small fixed offset of their own.
- **Per-Screen Picture Delay &amp; Separate Stream Audio Delay:** Hold any screen's picture back by `0–500 ms` (whole frames, GPU-memory capped, never the operator preview; blackout always immediate) for rooms where the sound is late, and give NDI / livestream audio its own delay so the stream stays in sync independently of the room speakers.

### SongSelect Drop-In, URL Lyric Editor &amp; Worship Ecosystem
- **Public URL Lyric Importer &amp; Interactive Lyric Editor:** Paste any public webpage URL containing song lyrics — Prezent extracts title, artist, CCLI #, copyright, and clean stanzas via Schema.org JSON-LD, semantic lyric containers, or lyric-density heuristics (with transparent CAPTCHA/bot-wall detection) and opens them in a live side-by-side **Lyric Editor** featuring one-click **Auto-Clean**, **Strip Chords** (inline `[G]` &amp; overhead chord charts), **Normalize Sections**, **Clean Punctuation**, and **2/4/6-Line Slide Reflow**.
- **Built-In SongSelect Browser + 1-Click Auto-Capture:** Native `WKWebView` / `WebView2` tab signed into your church's own `songselect.ccli.com` account — clicking **Copy Lyrics** or **Download (`.txt`/`.usr`/`.cho`)** automatically captures Title, Verses/Chorus (auto-paginated to 4 lines/slide), Authors, Copyright, and `CCLI Song #` in 1 click.
- **Instant Online Search (`LRCLIB` + `Hymnary.org`):** Free, zero-API-key lyric search across contemporary songs (`lrclib.net`) and scripture-indexed hymns (`hymnary.org`) with 1-click import &amp; schedule insertion.
- **Built-In Offline Public-Domain Hymnal:** about 275 public-domain hymns and carols with every verse (Amazing Grace, Be Thou My Vision, Holy, Holy, Holy, O Come, All Ye Faithful…) in every new library, searchable by title or lyrics. Most come from the [Open Hymnal Project](http://openhymnal.org/), converted by [`tools/hymnal/build_open_hymnal.py`](tools/hymnal/build_open_hymnal.py); a bulk `open-hymnal-json` converter is in [`assets/hymns/build_public_domain_hymnal.py`](assets/hymns/build_public_domain_hymnal.py).
- **ProPresenter (6 / 7 / 17–20+):** Schema-tolerant Protobuf &amp; XML reader importing `.pro`, `.pro6`, `.proTheme`, `.proProps`, and `.proStage` files.
- **EasyWorship (6 / 7):** Strictly read-only SQLite importer for `Songs.db`, `SongWords.db`, and `Themes.db` with a shared fuzz-tested RTF-to-RichText parser.
- **6 Additional Ecosystem Importers:** **OpenLyrics XML** (`.xml`), **ChordPro** (`.cho`/`.chopro`/`.crd` — preserves chords for Musician Stage View while displaying clean lyrics to the congregation), **CCLI SongSelect** (`.usr` &amp; `.txt`), **FreeShow** (`.show`/`.json`), **OpenLP** (`songs.sqlite` read-only), and visual **PowerPoint** (`.pptx` with embedded slide graphics, notes, and streaming ZIP64 support).
- **Live Planning Center Online (Services v2):** Built-in RFC 7636 PKCE loopback OAuth 2.0 sign-in with **macOS Keychain** &amp; **Windows DPAPI** encrypted token storage, live Service Type &amp; upcoming Plan browser, CCLI # library deduplication, and 1-click plan import.
- **CCLI Usage Auto-Reporter:** Automatically logs live song displays (deduplicated per song per service date) and exports RFC 4180 **CSV** or **JSON** compliance reports.

### Broadcast I/O, Multi-Bus Audio, Ambient Worship Pads &amp; Multi-Vendor GPU
- **Multi-Vendor Hardware GPU Acceleration:**
  - **Windows (NVIDIA, AMD, Intel):** Automatic discrete high-performance adapter selection (`IDXGIFactory6` + `NvOptimusEnablement` + `AmdPowerXpressRequestHighPerformance`), live multi-GPU adapter selector, native D3D11.1 HLSL 8-layer compositor with 6 slide transitions, zero-copy DXVA2/NV12 hardware video decode, WASAPI audio + Media Foundation hardware H.264/HEVC `.mp4` recording, 60–240 Hz flip-model VSync pacing, bounded-VRAM handling for giant videos &amp; 100MP+ images, and automatic GPU TDR (`DEVICE_REMOVED`) recovery.
  - **macOS (Apple Silicon M1–M5+ &amp; Mac GPUs):** Apple GPU family detection (`Apple7`/`Apple8`/`Apple9+` + `Metal 3`), zero-copy **`MTLStorageModeShared`** Unified Memory textures, native bi-planar `420v` **NV12** Apple Media Engine VideoToolbox decode (`CVMetalTextureCache` with per-frame flushing), 60–240 Hz ProMotion / `CADisplayLink` pacing, 6 GPU slide transitions, and zero-copy `IOSurface` GPU compositing for Syphon &amp; hardware `AVAssetWriter` recording.
- **Zero-Copy Video &amp; GPU Alpha Media:** Built-in zero-dependency **HAP / HAP Alpha / HAP Q (YCoCg) + Snappy** BC1/BC3 GPU texture decoder running in native HLSL &amp; Metal shaders.
- **Live Inputs &amp; Texture Sharing:** `AVCaptureSession` (macOS) and Media Foundation (Windows) live camera Layer 2, plus **IOSurface / Syphon** (macOS) and **DXGI Shared Texture / Spout2** (Windows).
- **Dynamic Broadcast Studio Bridges (Apache-2.0 Clean):** Runtime-loaded (`dlopen` / `LoadLibrary`) **NDI** alpha video + embedded 32-bit float PCM audio output, **Blackmagic DeckLink** SDI external Key+Fill submission, and a real **Blackmagic ATEM UDP protocol** 3-way handshake &amp; program/preview/DSK controller — zero proprietary SDK binaries bundled.
- **Multi-Bus Audio Routing &amp; 12-Key Ambient Worship Pads:** Route audio playlists and pads to discrete stereo channel pairs (`FOH`, `Livestream`, `Stage`) with per-bus gain/mute, a `0–500 ms` room-speaker A/V sync delay, NDI audio embedding with its own separate `0–500 ms` stream delay, and a built-in zero-allocation **12-key Ambient Worship Pad synthesizer** (`C` through `B`) with smooth equal-power crossfades controllable from the UI or REST API (`/v1/pad/*`).
- **ProPresenter-Compatible MIDI &amp; External Control:** CoreMIDI (macOS) &amp; WinMM (Windows) MIDI engine with 1-click **MIDI Learn**, **OpenAPI 3.1 REST / Bitfocus Companion API (`/v1/*`, [`schemas/openapi.yaml`](schemas/openapi.yaml))**, plus pure C++20 **OSC 1.0** and **Art-Net 4 DMX512** UDP senders.
- **Hardware Program Recording, Captions &amp; i18n:** Hardware H.264/HEVC **Local Program Recording** (`AVAssetWriter` on macOS, Media Foundation on Windows), rolling **Live Captions** pipeline, and 8-language UI localization (`en`, `es`, `pt`, `fr`, `de`, `ko`, `ar`, `he`).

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

    subgraph T1["Tier 1 — Shared Portable Core (C++20 · Versioned C ABI v16)"]
        CORE["prezent-core<br/>SQLite WAL v5 + FTS5 · 8-Layer Show Engine · HarfBuzz + FreeType Bilingual/RTL<br/>Themes · Arrangements · Undo/Redo · Watch Folders · Worship Pad Synth · ChordPro Transposer<br/>Backups (.pztbackup) &amp; Schedules (.pztsched/.pztpkg) · LAN Sync · /remote · /stage · /captions"]
        PLUGINS["Native C ABI Plugin Host<br/>dlopen / LoadLibrary (prezent_plugin_sdk.h)"]
        BCAST["Dynamic Broadcast Bridges<br/>NDI Video+Audio · DeckLink SDI Key+Fill · ATEM UDP"]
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
├── core/               # Tier 1: Shared portable C++20 core (prezent-core) & C ABI v16 headers
│   ├── include/prezent/# prezent_c.h (Core C ABI v16) & prezent_plugin_sdk.h (Plugin SDK v1)
│   ├── src/            # db (schema v5), show, scripture, layout, audio (worship pads), music (ChordPro/Nashville), importers, bundle, ecosystem (PCO), network, broadcast, production, plugins
│   └── tests/          # Unit, golden migration, fuzzing, WAL crash-recovery, backup/schedule, LAN sync & remote API tests
├── engine/             # Tier 2: Metal 3/AVFoundation (macos/), D3D11/Win32/WASAPI/MF (windows/), HAP decoder (common/)
├── apps/
│   ├── macos/          # Tier 3: Native Swift + SwiftUI operator app (Studio/Classic, Theme/Stage Editors, SFSpeech Captions, Watch Folders, Booth Lock & Pre-Flight)
│   └── windows/        # Tier 3: C# (.NET 10) [LibraryImport] CoreInterop, tests & WinUI 3 operator app (1:1 feature parity)
├── examples/           # Reference Apache-2.0 native C ABI sample plugin (hello_plugin.cpp)
├── schemas/            # SQLite schema reference dump (schema.sql, schema v5) & OpenAPI 3.1 Companion spec
├── assets/brand/       # Master Luminous Prism SVGs, tokens.json & Swift/C#/icon codegen
├── packaging/          # Signed macOS .dmg + Sparkle appcast.xml & Windows MSIX + .appinstaller generators
├── .github/workflows/  # Cross-platform CI (ci.yml) & signed auto-updating releases (release.yml)
└── docs/               # ADRs, Screenshots & Native C ABI Plugin SDK guide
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

# Build, test & run the native macOS Swift operator app
swift build --package-path apps/macos
swift test --package-path apps/macos
swift run --package-path apps/macos
```

### Windows (Windows 11 x64)

```powershell
# Install native C++ dependencies via vcpkg
vcpkg install "sqlite3[fts5]:x64-windows" harfbuzz:x64-windows freetype:x64-windows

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

### Release Packaging, Authoritative Signing &amp; Auto-Updates

- **Automated Signed Releases (`.github/workflows/release.yml`):** Pushing a version tag (`v*.*.*`) enforces strict authoritative code signing (`PREZENT_REQUIRE_SIGNING=1`) and publishes **Developer ID signed + dual-notarized/offline-stapled** macOS `.dmg` + Sparkle 2 `appcast.xml`, **Microsoft Azure Artifact Signing** Windows x64 `.msix` + `Prezent.appinstaller` + portable `.zip` (every Prezent and vcpkg PE binary Authenticode-signed &amp; RFC 3161 timestamped), `SHA256SUMS.txt`, and **GitHub SLSA Build Provenance attestations**. See [`docs/RELEASE_SIGNING.md`](docs/RELEASE_SIGNING.md) for the complete macOS &amp; Azure Artifact Signing setup and antivirus zero-false-positive checklist.
- **Anonymous Usage Statistics (opt-out):** Hardware, OS and feature-usage yes/no only, never library content or anything identifying; the choice is shown at onboarding and can be changed (with a "Show what's sent" view) in *Settings › General*. See [`docs/TELEMETRY.md`](docs/TELEMETRY.md).
- **Optional In-App Updates:** Both apps check the latest GitHub release once a day and tell the operator (macOS via Sparkle 2 with EdDSA-signed DMGs; Windows by staging the signed MSIX). Automatic download-and-install is opt-in in *Settings › General › Software Updates*, never checks or prompts while the audience output is live, recording or streaming, and only installs when Prezent quits. *Check for Updates…* is in the Prezent menu (macOS) and the Edit menu (Windows).
- **macOS Local Packager (`.app` + Hardened Runtime `codesign` + dual `notarytool`/`stapler` + `.dmg`):** `./packaging/macos/build_dmg.sh 1.6.0` (plus `packaging/macos/generate_appcast.py` for Sparkle 2 feeds)
- **Windows Local Packager (Self-Contained WinUI 3 + Azure Artifact Signing / `signtool` + MSIX):** `pwsh ./packaging/windows/package_msix.ps1 -Version 1.6.0` (plus `packaging/windows/generate_appinstaller.py` for MSIX auto-updates)

---

## Operating Notes

### Library Files, Backups &amp; Schedules

- **Built-in Full Configuration Backups (`.pztbackup`):** Use **Settings &rarr; Backups** (or **File &rarr; Back Up Full Configuration…**) for an instant, consistent snapshot of the live SQLite database, preferences, and (optionally) referenced slide media — safe to run while Prezent is open. **Restore Backup…** validates integrity first and restores live without restarting.
- **Portable Schedule Files (`.pztsched` &amp; `.pztpkg`):** Use **File &rarr; Save Schedule** (`⌘S` / `Ctrl+S`), **Open Schedule…** (`⌘O` / `Ctrl+O`), **Import Schedule (Append)…**, or **Export Schedule Bundle (.pztpkg)…** (or the quick buttons on the Schedule / Playlist header) to save, share, and reuse service schedules cleanly across machines.
- **One library = one SQLite file** (WAL mode, schema v5; older libraries are upgraded seamlessly in place when opened). [`schemas/schema.sql`](schemas/schema.sql) is the reference dump of the current schema, checked by the test suite. While the library is open, `<library>-wal` and `<library>-shm` sit next to it and belong to it.
- **`<library>.lock` is a single-instance lock**, not data: a second copy of Prezent that opens the same library is refused instead of corrupting it. External backup/sync tools should **skip `*.lock`** and copy `-wal` alongside the database (or use Prezent's built-in `.pztbackup` export).
- **`Media/` next to the library** holds graphics extracted from imported PowerPoint decks (`Media/prezent_pptx_media/`). Move and back it up together with the library file (or enable **Include referenced slide media files** when exporting a `.pztbackup`). Graphics that no slide uses any more are removed at the next PowerPoint import, unless another SQLite file shares the folder.
- A library that cannot be opened is never deleted: the app can move it aside as `<library>.corrupt-<UTC timestamp>` and start a fresh one.

### LAN Remote Access &amp; Desktop Firewalls

- **Off by default:** No HTTP listener runs until you turn on **Phone Remote** from the top-bar QR icon, **Settings &rarr; Network** (`Audio & Network` on Windows), or the **Screens** menu.
- **QR Code Pairing &amp; Token Security:** The passive confidence monitor (`/`, `/stage`, `/stage?mode=chords`) and congregational live captions reader (`/captions`) are open to the local LAN. The phone remote (`/remote`), Network Link sync (`/v1/sync/*`), and the entire `/v1/*` REST API require the 128-bit **remote access token** embedded in the QR code (`http://<ip>:<port>/remote?token=<token>`). On load, `/remote` saves the token to `sessionStorage`, strips `?token=` from the browser URL bar, and sends `X-Prezent-Token` headers. Rotating the access code locks out previously paired devices immediately.
- **Desktop Firewall Helper:** When enabled, Prezent checks macOS Application Firewall (`socketfilterfw`) or Windows Defender Firewall (`netsh advfirewall`) and runs a local LAN reachability probe. If incoming connections are blocked, Prezent displays a warning banner with a 1-click **Allow in Firewall…** button (using the standard macOS administrator or Windows UAC consent dialog).
- **Bitfocus Companion / Scripts / Multi-Machine Sync:** Send `Authorization: Bearer <token>` or `X-Prezent-Token: <token>` with every `/v1` request (`?token=<token>` also works). Includes `/v1/state`, `/v1/schedule`, `/v1/item/{id}/slides`, `/v1/item/{id}/slide/{idx}/live`, `/v1/blackout/{on|off|toggle}`, `/v1/logo/{on|off|toggle}`, `/v1/stage_only/toggle`, `/v1/prop/{id}/toggle`, `/v1/message/fire`, `/v1/stage_message`, `/v1/media/*` (transport controls), `/v1/pad/*` (worship pads), `/v1/sync/state` &amp; `/v1/sync/delta` (LAN multi-machine sync), plus all slide/look/macro/timer endpoints. See [`schemas/openapi.yaml`](schemas/openapi.yaml).
- Transport is plain HTTP: use it on a trusted local production Wi-Fi network.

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
