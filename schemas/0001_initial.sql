-- Prezent Core Initial Schema (SQLite 3 WAL + FTS5)
-- Unified data model shared seamlessly between Studio (ProPresenter-familiar)
-- and Classic (EasyWorship-familiar) workspace shells.

PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;
PRAGMA synchronous = NORMAL;

CREATE TABLE IF NOT EXISTS schema_migrations (
    version INTEGER PRIMARY KEY,
    applied_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE IF NOT EXISTS workspace_settings (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS libraries (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    kind TEXT NOT NULL DEFAULT 'songs', -- songs | presentations | media | announcements
    sort_order INTEGER NOT NULL DEFAULT 0,
    created_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE IF NOT EXISTS items (
    id TEXT PRIMARY KEY,
    library_id TEXT NOT NULL REFERENCES libraries(id) ON DELETE CASCADE,
    kind TEXT NOT NULL,                 -- song | presentation | scripture | media
    title TEXT NOT NULL,
    author TEXT NOT NULL DEFAULT '',
    copyright TEXT NOT NULL DEFAULT '',
    ccli_number TEXT NOT NULL DEFAULT '',
    default_theme_id TEXT NOT NULL DEFAULT '',
    source_origin TEXT NOT NULL DEFAULT 'prezent', -- prezent | propresenter | easyworship
    created_at TEXT NOT NULL DEFAULT (datetime('now')),
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE IF NOT EXISTS slides (
    id TEXT PRIMARY KEY,
    item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,
    sort_order INTEGER NOT NULL,
    group_label TEXT NOT NULL DEFAULT '',   -- Verse 1, Chorus, Bridge, Scripture, etc.
    group_color TEXT NOT NULL DEFAULT '#4F46E5',
    plain_text TEXT NOT NULL DEFAULT '',
    rich_text_json TEXT NOT NULL DEFAULT '{}',
    notes TEXT NOT NULL DEFAULT '',         -- Stage Display notes
    background_media_path TEXT NOT NULL DEFAULT '',
    disabled INTEGER NOT NULL DEFAULT 0
);

CREATE VIRTUAL TABLE IF NOT EXISTS items_fts USING fts5(
    item_id UNINDEXED,
    title,
    author,
    lyrics,
    tokenize = 'unicode61'
);

-- Unified Schedule (EasyWorship) / Playlist (ProPresenter) table
CREATE TABLE IF NOT EXISTS schedules (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    folder_path TEXT NOT NULL DEFAULT '',
    service_date TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL DEFAULT (datetime('now')),
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE IF NOT EXISTS schedule_items (
    id TEXT PRIMARY KEY,
    schedule_id TEXT NOT NULL REFERENCES schedules(id) ON DELETE CASCADE,
    item_id TEXT REFERENCES items(id) ON DELETE SET NULL,
    entry_kind TEXT NOT NULL DEFAULT 'item', -- item | header | scripture | media
    display_title TEXT NOT NULL,
    payload_json TEXT NOT NULL DEFAULT '{}', -- scripture ref/translation or media override
    sort_order INTEGER NOT NULL
);

-- Offline-first Scripture Store (Public Domain BSB/WEB/KJV + OSIS/USFM/Zefania imports)
CREATE TABLE IF NOT EXISTS bibles (
    id TEXT PRIMARY KEY,
    abbreviation TEXT NOT NULL UNIQUE,      -- BSB, WEB, KJV, etc.
    name TEXT NOT NULL,
    language TEXT NOT NULL DEFAULT 'en',
    license TEXT NOT NULL DEFAULT 'Public Domain',
    copyright_notice TEXT NOT NULL DEFAULT ''
);

CREATE TABLE IF NOT EXISTS bible_verses (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    bible_id TEXT NOT NULL REFERENCES bibles(id) ON DELETE CASCADE,
    book_num INTEGER NOT NULL,              -- 1..66 canonical order
    chapter INTEGER NOT NULL,
    verse INTEGER NOT NULL,
    text TEXT NOT NULL,
    UNIQUE(bible_id, book_num, chapter, verse)
);

CREATE INDEX IF NOT EXISTS idx_bible_verses_lookup
    ON bible_verses(bible_id, book_num, chapter, verse);

CREATE VIRTUAL TABLE IF NOT EXISTS bible_verses_fts USING fts5(
    bible_id UNINDEXED,
    book_num UNINDEXED,
    chapter UNINDEXED,
    verse UNINDEXED,
    text,
    tokenize = 'unicode61'
);

-- Sunday-morning crash-recovery live state journal
CREATE TABLE IF NOT EXISTS live_state_journal (
    slot INTEGER PRIMARY KEY CHECK (slot = 1),
    workspace_mode TEXT NOT NULL DEFAULT 'studio',
    active_schedule_id TEXT NOT NULL DEFAULT '',
    live_item_id TEXT NOT NULL DEFAULT '',
    live_slide_index INTEGER NOT NULL DEFAULT -1,
    preview_item_id TEXT NOT NULL DEFAULT '',
    preview_slide_index INTEGER NOT NULL DEFAULT -1,
    cleared_layers_mask INTEGER NOT NULL DEFAULT 0,
    is_blackout INTEGER NOT NULL DEFAULT 0,
    is_logo_active INTEGER NOT NULL DEFAULT 0,
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
);
