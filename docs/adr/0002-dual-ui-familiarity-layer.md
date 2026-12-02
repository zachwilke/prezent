# ADR 0002: Dual-UI Familiarity Layer (Studio ↔ Classic Switcher)

- **Status:** Accepted
- **Date:** 2026-12-02

## Context
Volunteers switching from ProPresenter expect a Library/Playlist left rail, wide slide grid with 1-click live firing, right-side Live output + Clear Layer strip, and collapsible Media Bin. Volunteers switching from EasyWorship expect a flat Schedule pane, side-by-side Preview → Go Live → Live dual decks, and a persistent tabbed bottom Resource Area (Songs, Scriptures, Media, Presentations, Themes).

## Decision
Both native UI applications (`apps/macos` and `apps/windows`) separate reusable **UI Modules** from thin **Workspace Shells**:
- **Modules:** Built once per platform (`SchedulePlaylistView`, `SlideDeckGridView`, `MonitorPreviewView`, `ScriptureBrowserView`, `MediaBinView`, `ClearLayersStripView`, `ShowControlTabsView`).
- **Shells:** `ProStudioShell` (*Studio / ProPresenter-familiar*) and `ClassicScheduleShell` (*Classic / EasyWorship-familiar*).
- **Core Support:** `prezent-core` natively stores `WorkspaceProfile` (`mode`, `click_behavior`, `terminology_pack`, `keymap_preset`) and maintains dual `PreviewTarget` and `LiveTarget` pointers over a single unified Schedule/Playlist model.
- **Hot-Switching:** Changing modes in Settings re-parents existing UI module instances without restarting the app or dropping a single output frame.

## Consequences
- Zero code duplication of feature panels across layouts.
- Teams with mixed backgrounds can prep in Classic mode and run Sunday morning in Studio mode (or vice versa) on the exact same database.
