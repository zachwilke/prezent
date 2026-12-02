-- Prezent Phase 3 Schema Extension:
-- Multi-action Macros, per-Slide Automation Actions, Multi-Channel Audio Buses & Playlists,
-- and Broadcast Output Profiles (NDI, DeckLink SDI Key+Fill, Syphon/Spout).

CREATE TABLE IF NOT EXISTS macros (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    color TEXT NOT NULL DEFAULT '#22D3EE',
    hotkey TEXT NOT NULL DEFAULT '',
    sort_order INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS macro_actions (
    id TEXT PRIMARY KEY,
    macro_id TEXT NOT NULL REFERENCES macros(id) ON DELETE CASCADE,
    sort_order INTEGER NOT NULL DEFAULT 0,
    action_kind TEXT NOT NULL,  -- set_look | clear_layers | set_prop | fire_message | timer_start | timer_reset | set_mask | send_osc | send_dmx | audio_play | audio_stop
    target_id TEXT NOT NULL DEFAULT '',
    payload TEXT NOT NULL DEFAULT ''
);

CREATE TABLE IF NOT EXISTS slide_actions (
    id TEXT PRIMARY KEY,
    item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,
    slide_index INTEGER NOT NULL,
    macro_id TEXT NOT NULL REFERENCES macros(id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS audio_buses (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    channel_start INTEGER NOT NULL DEFAULT 1, -- 1-based hardware output channel
    channel_count INTEGER NOT NULL DEFAULT 2,
    gain_db REAL NOT NULL DEFAULT 0.0,
    muted INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS audio_tracks (
    id TEXT PRIMARY KEY,
    playlist_name TEXT NOT NULL DEFAULT 'Pre-Service Music',
    title TEXT NOT NULL,
    file_path TEXT NOT NULL,
    bus_id TEXT NOT NULL DEFAULT 'bus_foh' REFERENCES audio_buses(id),
    fade_ms INTEGER NOT NULL DEFAULT 800,
    loop_enabled INTEGER NOT NULL DEFAULT 0,
    sort_order INTEGER NOT NULL DEFAULT 0
);

INSERT OR IGNORE INTO schema_migrations(version) VALUES (4);
