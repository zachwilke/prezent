# ADR 0001: 3-Tier Native Hybrid Architecture

- **Status:** Accepted
- **Date:** 2026-12-02

## Context
Live presentation software for churches and broadcast events requires rock-solid 60 fps multi-display output, zero-copy hardware video playback, sub-120 MB baseline memory, and zero garbage-collection stutters — while delivering first-class native desktop ergonomics on both macOS and Windows without duplicating domain logic.

## Decision
Prezent adopts a 3-tier native hybrid architecture:

1. **Tier 1 — `prezent-core` (C++20 + C ABI `prezent_c.h`):**
   Owns SQLite WAL/FTS5 persistence, unified Schedule/Playlist & Song models, `PreviewTarget` / `LiveTarget` dual-deck state, 8-layer show engine, Scripture parser & index, HarfBuzz/FreeType deterministic slide text layout, hardened ProPresenter/EasyWorship importers (with shared RTF parser), and control APIs.
2. **Tier 2 — Platform-Native Real-Time GPU & Media Engines:**
   - **macOS (`engine/macos`):** Objective-C++ + Metal (`CAMetalLayer`), `AVFoundation`/`VideoToolbox` + `CVMetalTextureCache` zero-copy decode, `CoreAudio`, `Syphon`, and shielding-level borderless `NSWindow` outputs.
   - **Windows (`engine/windows`):** C++20 + Direct3D 11 (`IDXGISwapChain1` flip-model), Media Foundation (`IMFDXGIDeviceManager`) zero-copy decode, `WASAPI`, `Spout2`, and pure Win32 `HWND` fullscreen outputs decoupled from the XAML UI thread.
3. **Tier 3 — Native Operator UIs:**
   - **macOS (`apps/macos`):** Swift + AppKit/SwiftUI consuming `prezent-core` directly via C interop.
   - **Windows (`apps/windows`):** C# (.NET 8/9/10) + WinUI 3 consuming `prezent-core` via `[LibraryImport]` P/Invoke and delegating fullscreen output windows to `engine/windows`.

## Consequences
- Zero Electron/Chromium memory bloat and zero GC pauses in live output rendering.
- Fullscreen outputs on Windows remain immune to WinUI `SwapChainPanel` mixed-DPI and UI-thread stalls.
- Business logic, importers, and slide layout are written and fuzz-tested once in C++20.
