# Contributing to Prezent

Thank you for your interest in contributing to **Prezent**! Whether you are a worship tech volunteer reporting a Sunday-morning edge case, a C++/Metal/Direct3D engineer, a Swift or C#/WinUI developer, a designer, a translator, or a plugin author, you are welcome here.

---

## Ways to Contribute

| Area | How You Can Help |
| :--- | :--- |
| **Bug Reports & Sunday-Morning Edge Cases** | Open a [Bug Report](https://github.com/zachwilke/prezent/issues/new?template=bug_report.md) with OS version, display setup, reproduction steps, and (when possible) anonymized sample files. |
| **Core Engine (C++20)** | Improve SQLite schema/FTS5 queries, HarfBuzz text shaping, HAP/media decoding, OSC/DMX/OpenAPI endpoints, or fuzz/soak test coverage in `core/`. |
| **Migration & Format Importers** | Expand coverage and golden test fixtures for ProPresenter (`.pro`, `.pro6`, `.proTheme`), EasyWorship (`Songs.db`, `.ews`/`.ewsx`), OpenLP, FreeShow, ChordPro, OpenLyrics, SongSelect, and `.pptx`. |
| **Native GPU Engines** | Optimize Metal / AVFoundation / CoreAudio (`engine/macos/`) or Direct3D 11 / Media Foundation / WASAPI / Win32 outputs (`engine/windows/`). |
| **Native Operator UIs** | Polish **Studio Mode** and **Classic Mode** UX, accessibility, keyboard shortcuts, and drag-and-drop workflows in Swift (`apps/macos/`) and C# / WinUI 3 (`apps/windows/`). |
| **Localization (i18n & RTL)** | Add or refine UI translations in `core/src/production/captions_i18n.cpp` and test RTL layouts (Arabic, Hebrew, Farsi, Urdu). |
| **Native C ABI Plugins** | Build community integrations (lighting desks, streaming switchers, on-device Whisper speech bridges, hardware controllers) using [`docs/PLUGIN_SDK.md`](docs/PLUGIN_SDK.md). |
| **Documentation & Testing** | Write setup guides for volunteers, add hardware test reports (projectors, capture cards, DeckLink/NDI setups), or expand unit/integration tests. |

---

## Architectural Guardrails

Before submitting code, please keep Prezent's core engineering rules in mind:

1. **Sunday-Morning Reliability First:** Live audience outputs must never freeze, drop frames, or crash on malformed input files, disconnected displays, or mid-service Studio ↔ Classic UI switches. All migration importers must open user source databases **strictly read-only**.
2. **Strict Apache-2.0 License Hygiene:** Do **not** statically link GPL/AGPL libraries or commit proprietary vendor SDK binaries (such as NDI or Blackmagic DeckLink SDK files) into this repository. Proprietary broadcast runtimes must be loaded dynamically at runtime (`dlopen` / `LoadLibrary`).
3. **Copyrighted Scripture Policy:** Never commit copyrighted Bible translations (e.g., NIV, ESV, NLT, CSB, NASB) into the repository. Offline bundles must be strictly Public Domain / CC0 (`BSB`, `WEB`, `KJV`); licensed translations belong in the BYOK API layer (`core/src/ecosystem/byok_bible.cpp`).
4. **Shared Core, Native Shells:** Put business logic, state machines, parsers, and text layout into `core/` behind `core/include/prezent/prezent_c.h` so both macOS and Windows benefit identically. Keep all C ABI structs blittable (`uint8_t` flags rather than C# marshalled `bool`) so `.NET` `[LibraryImport]` zero-marshalling stays intact.
5. **Dual-UI Parity:** Any new operator capability should work seamlessly across both **Studio Mode** (ProPresenter-familiar) and **Classic Mode** (EasyWorship-familiar).

---

## Development Setup

### Prerequisites

- **macOS (Apple Silicon / Intel, macOS 14+):**
  ```bash
  brew install cmake pkg-config sqlite harfbuzz freetype
  # Optional (for running C# P/Invoke interop tests locally on macOS):
  brew install --cask dotnet-sdk
  ```
- **Windows 11 (x64):**
  - Visual Studio 2022 (Desktop Development with C++ + Windows App SDK / WinUI 3)
  - CMake 3.24+, vcpkg (`vcpkg install sqlite3:x64-windows harfbuzz:x64-windows freetype:x64-windows`)
  - .NET 10 SDK

### Build & Verify Locally

```bash
# 1. Build C++20 core, native GPU engine, sample C ABI plugin, and run all unit/fuzz/soak tests
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
ctest --test-dir build --output-on-failure -V

# 2. Build native macOS Swift app (on macOS)
swift build --package-path apps/macos

# 3. Run C# (.NET 10) [LibraryImport] P/Invoke interop suite (macOS & Windows)
dotnet run --project apps/windows/Prezent.CoreInterop.Tests/Prezent.CoreInterop.Tests.csproj

# 4. Build native Windows WinUI 3 app (on Windows)
dotnet build apps/windows/Prezent.App/Prezent.App.csproj -c Release -p:Platform=x64
```

### Brand Design Tokens

Color and typography tokens live in [`assets/brand/tokens.json`](assets/brand/tokens.json). If you update any brand token or master SVG, regenerate Swift & C# token bindings and icons with:

```bash
python3 assets/brand/generate_assets.py
```

---

## Pull Request Workflow

1. **Fork** [zachwilke/prezent](https://github.com/zachwilke/prezent) and create a focused branch from `main` (e.g., `feat/pco-live-timers` or `fix/rtf-unicode-escape`).
2. **Keep PRs focused and tested:** Add C++ unit/regression tests in `core/tests/test_core.cpp` (and C# P/Invoke checks in `apps/windows/Prezent.CoreInterop.Tests/Program.cs` whenever the C ABI changes).
3. **Compile warning-free:** C++ builds must pass cleanly with `-Wall -Wextra -Wpedantic` (Clang) and `/W4 /permissive-` (MSVC).
4. **Open a Pull Request** against `main` using the PR template and ensure both macOS (`macos-15`) and Windows (`windows-2022`) GitHub Actions CI checks pass.

---

## Contributor License Agreement (Apache-2.0 Inbound = Outbound)

Prezent uses the standard **Apache-2.0 inbound = outbound** contribution model (Section 5 of the [Apache License 2.0](LICENSE)). By submitting a pull request, issue patch, or other contribution to this repository, you agree that your contribution is licensed under the **Apache License 2.0** without any additional terms or conditions, and that you have the right to submit it.

---

## Code of Conduct

All participants in issues, discussions, pull requests, and community channels are expected to uphold our [Code of Conduct](CODE_OF_CONDUCT.md).
