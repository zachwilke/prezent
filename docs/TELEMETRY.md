# Anonymous Usage Statistics

Prezent can share a small amount of **anonymous** information about the computers it runs on and which features
get used, so we know what hardware to test on and which features matter. It is on unless turned off, and the
choice is always shown first:

- **New installs:** a switch on the welcome (onboarding) screen.
- **Installs that finished onboarding earlier:** a one-time notice with **OK** / **Turn Off** (never shown while
  the audience output is live, recording or streaming).
- **Any time:** *Settings › General › Anonymous Usage Statistics*, which also has **Show what's sent**: the exact
  JSON this computer sends.

Nothing is sent before the choice has been shown, nothing is sent by development builds, and turning sharing off
also deletes the random ID.

## What is sent

Every event carries a random ID created on the computer (a UUID; not derived from hardware, the user or the
library) and Prezent's version.

**`app_started`** — once per launch:

| Field | Example |
| --- | --- |
| `$os`, `$os_version` | `macOS`, `15.2.0` / `Windows`, `10.0.22631.0` |
| `cpu_arch`, `cpu_model`, `cpu_cores` | `arm64`, `Apple M2`, `8` |
| `ram_gb` | `16` (rounded) |
| `machine_model` (macOS only) | `Mac14,2` (model class, not a serial number) |
| `gpu_model` | `Apple M2` / `NVIDIA GeForce RTX 3060` |
| `display_count`, `displays` | `2`, `["2560x1664@60", "1920x1080@60"]` (sizes only, never names) |
| `app_language` | `en` (language only, no region) |
| `workspace_mode` | `studio` / `classic` |

**`daily_usage`** — at most once a day, for the previous day:

| Field | Example |
| --- | --- |
| `used_audience_output`, `used_stage_output`, `used_lan_stage_display_or_remote`, `used_ndi_output`, `used_recording`, `used_rtmp_streaming`, `used_live_captions`, `used_live_video_input` | `true` / `false` |
| `max_open_screens` | `2` |
| `library_size` | `0`, `1-49`, `50-199`, `200-499`, `500-999` or `1000+` |

The exact field lists are enforced by tests (`TelemetryTests.swift`, `Prezent.CoreInterop.Tests`), so adding a
field means changing the tests and this page.

## What is never sent

Song, slide, scripture or media content and titles; schedules; file names or paths; computer, display, camera or
microphone names; IP addresses, hostnames or network details; CCLI or licence numbers; API keys or account details.

## Where it goes

PostHog (US cloud), project **Prezent**, through its public write-only key (it can add events, not read them):

- Events are sent with `$process_person_profile: false` (no person profiles) and `$geoip_disable: true` (no
  location lookup).
- The project has **Discard client IP data** turned on, so the sender's IP address is not stored.

Code: `apps/macos/Sources/PrezentApp/Support/Telemetry.swift`, `apps/windows/Prezent.CoreInterop/Telemetry.cs`
and `apps/windows/Prezent.App/MainWindow.Telemetry.cs`.
