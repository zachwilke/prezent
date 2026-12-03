-- GENERATED FILE, DO NOT EDIT. Reference dump of a freshly created Prezent library.
-- The schema is defined only by the versioned steps in core/src/db/database.cpp
-- (Database::init_schema); this file exists so the result can be read and diffed.
-- prezent_test_persistence fails when it is out of date; regenerate it with
--   PREZENT_UPDATE_SCHEMA_DUMP=1 ./prezent_test_persistence
-- PRAGMA user_version = 5

CREATE TABLE app_settings (key TEXT PRIMARY KEY, value TEXT NOT NULL);

CREATE TABLE audience_looks (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    is_active INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE audio_buses (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    channel_start INTEGER NOT NULL DEFAULT 1,
    channel_count INTEGER NOT NULL DEFAULT 2,
    gain_db REAL NOT NULL DEFAULT 0.0,
    muted INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE audio_tracks (
    id TEXT PRIMARY KEY,
    playlist_name TEXT NOT NULL DEFAULT 'Pre-Service Music',
    title TEXT NOT NULL,
    file_path TEXT NOT NULL,
    bus_id TEXT NOT NULL DEFAULT 'bus_foh' REFERENCES audio_buses(id),
    fade_ms INTEGER NOT NULL DEFAULT 800,
    loop_enabled INTEGER NOT NULL DEFAULT 0,
    sort_order INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE bible_verses (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    bible_id TEXT NOT NULL REFERENCES bibles(id) ON DELETE CASCADE,
    book_num INTEGER NOT NULL,
    chapter INTEGER NOT NULL,
    verse INTEGER NOT NULL,
    text TEXT NOT NULL,
    UNIQUE(bible_id, book_num, chapter, verse)
);

CREATE VIRTUAL TABLE bible_verses_fts USING fts5(    bible_id UNINDEXED, book_num UNINDEXED, chapter UNINDEXED, verse UNINDEXED, text, tokenize = 'unicode61');

CREATE TABLE bibles (
    id TEXT PRIMARY KEY,
    abbreviation TEXT NOT NULL UNIQUE,
    name TEXT NOT NULL,
    language TEXT NOT NULL DEFAULT 'en',
    license TEXT NOT NULL DEFAULT 'Public Domain',
    copyright_notice TEXT NOT NULL DEFAULT ''
);

CREATE TABLE ccli_usage_log (
    id TEXT PRIMARY KEY,
    item_id TEXT NOT NULL,
    song_title TEXT NOT NULL,
    author TEXT NOT NULL DEFAULT '',
    ccli_number TEXT NOT NULL DEFAULT '',
    service_date TEXT NOT NULL,
    display_count INTEGER NOT NULL DEFAULT 1,
    first_displayed_at TEXT NOT NULL DEFAULT (datetime('now')),
    last_displayed_at TEXT NOT NULL DEFAULT (datetime('now')),
    UNIQUE(item_id, service_date)
);

CREATE TABLE ecosystem_settings (
    provider_key TEXT PRIMARY KEY,
    config_json TEXT NOT NULL DEFAULT '{}',
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE INDEX idx_bible_verses_lookup
    ON bible_verses(bible_id, book_num, chapter, verse);

CREATE INDEX idx_media_library_folder ON media_library_items(folder_id);

CREATE INDEX idx_media_library_tag ON media_library_items(tag);

CREATE INDEX idx_song_arrangements_item
    ON song_arrangements(item_id, sort_order);

CREATE TABLE items (
    id TEXT PRIMARY KEY,
    library_id TEXT NOT NULL REFERENCES libraries(id) ON DELETE CASCADE,
    kind TEXT NOT NULL,
    title TEXT NOT NULL,
    author TEXT NOT NULL DEFAULT '',
    copyright TEXT NOT NULL DEFAULT '',
    ccli_number TEXT NOT NULL DEFAULT '',
    default_theme_id TEXT NOT NULL DEFAULT '',
    source_origin TEXT NOT NULL DEFAULT 'prezent',
    created_at TEXT NOT NULL DEFAULT (datetime('now')),
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE VIRTUAL TABLE items_fts USING fts5(item_id UNINDEXED, title, author, lyrics, tokenize = 'unicode61');

CREATE TABLE libraries (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    kind TEXT NOT NULL DEFAULT 'songs',
    sort_order INTEGER NOT NULL DEFAULT 0,
    created_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE live_state_journal (
    slot INTEGER PRIMARY KEY CHECK (slot = 1),
    workspace_mode TEXT NOT NULL DEFAULT 'studio',
    active_schedule_id TEXT NOT NULL DEFAULT '',
    live_item_id TEXT NOT NULL DEFAULT '',
    live_slide_index INTEGER NOT NULL DEFAULT -1,
    preview_item_id TEXT NOT NULL DEFAULT '',
    preview_slide_index INTEGER NOT NULL DEFAULT -1,
    active_media_path TEXT NOT NULL DEFAULT '',
    cleared_layers_mask INTEGER NOT NULL DEFAULT 0,
    is_blackout INTEGER NOT NULL DEFAULT 0,
    is_logo_active INTEGER NOT NULL DEFAULT 0,
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
, announcement_text TEXT NOT NULL DEFAULT '', active_message_text TEXT NOT NULL DEFAULT '', message_expires_at_ms INTEGER NOT NULL DEFAULT 0, mask_enabled INTEGER NOT NULL DEFAULT 0, live_video_input_enabled INTEGER NOT NULL DEFAULT 0, timers_state TEXT NOT NULL DEFAULT '');

CREATE TABLE look_screen_rules (
    look_id TEXT NOT NULL REFERENCES audience_looks(id) ON DELETE CASCADE,
    screen_id TEXT NOT NULL REFERENCES screens(id) ON DELETE CASCADE,
    layers_mask INTEGER NOT NULL DEFAULT 255,
    override_theme_id TEXT NOT NULL DEFAULT '',
    PRIMARY KEY (look_id, screen_id)
);

CREATE TABLE macro_actions (
    id TEXT PRIMARY KEY,
    macro_id TEXT NOT NULL REFERENCES macros(id) ON DELETE CASCADE,
    sort_order INTEGER NOT NULL DEFAULT 0,
    action_kind TEXT NOT NULL,
    target_id TEXT NOT NULL DEFAULT '',
    payload TEXT NOT NULL DEFAULT ''
);

CREATE TABLE macros (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    color TEXT NOT NULL DEFAULT '#22D3EE',
    hotkey TEXT NOT NULL DEFAULT '',
    sort_order INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE media_library_items (
    id TEXT PRIMARY KEY,
    file_path TEXT NOT NULL UNIQUE,
    folder_id TEXT NOT NULL DEFAULT '',
    title TEXT NOT NULL DEFAULT '',
    media_kind TEXT NOT NULL DEFAULT 'video',
    tag TEXT NOT NULL DEFAULT 'Motion',
    file_size_bytes INTEGER NOT NULL DEFAULT 0,
    mtime_sec INTEGER NOT NULL DEFAULT 0,
    created_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE media_watch_folders (
    id TEXT PRIMARY KEY,
    folder_path TEXT NOT NULL UNIQUE,
    label TEXT NOT NULL DEFAULT '',
    default_tag TEXT NOT NULL DEFAULT 'Motion',
    enabled INTEGER NOT NULL DEFAULT 1,
    created_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE props (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    text_content TEXT NOT NULL DEFAULT '',
    position TEXT NOT NULL DEFAULT 'bottom_left',
    bg_color TEXT NOT NULL DEFAULT '#0F172AE6',
    text_color TEXT NOT NULL DEFAULT '#F8FAFC',
    is_active INTEGER NOT NULL DEFAULT 0,
    source_origin TEXT NOT NULL DEFAULT 'prezent'
);

CREATE TABLE schedule_items (
    id TEXT PRIMARY KEY,
    schedule_id TEXT NOT NULL REFERENCES schedules(id) ON DELETE CASCADE,
    item_id TEXT REFERENCES items(id) ON DELETE SET NULL,
    entry_kind TEXT NOT NULL DEFAULT 'item',
    display_title TEXT NOT NULL,
    payload_json TEXT NOT NULL DEFAULT '{}',
    sort_order INTEGER NOT NULL
, arrangement_id TEXT NOT NULL DEFAULT '');

CREATE TABLE schedules (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    folder_path TEXT NOT NULL DEFAULT '',
    service_date TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL DEFAULT (datetime('now')),
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE screen_warps (
    screen_id TEXT PRIMARY KEY REFERENCES screens(id) ON DELETE CASCADE,
    tl_x REAL NOT NULL DEFAULT 0.0,
    tl_y REAL NOT NULL DEFAULT 0.0,
    tr_x REAL NOT NULL DEFAULT 1.0,
    tr_y REAL NOT NULL DEFAULT 0.0,
    br_x REAL NOT NULL DEFAULT 1.0,
    br_y REAL NOT NULL DEFAULT 1.0,
    bl_x REAL NOT NULL DEFAULT 0.0,
    bl_y REAL NOT NULL DEFAULT 1.0,
    blend_left REAL NOT NULL DEFAULT 0.0,
    blend_right REAL NOT NULL DEFAULT 0.0,
    blend_top REAL NOT NULL DEFAULT 0.0,
    blend_bottom REAL NOT NULL DEFAULT 0.0,
    blend_gamma REAL NOT NULL DEFAULT 2.2,
    black_level_lift REAL NOT NULL DEFAULT 0.0,
    led_crop_x REAL NOT NULL DEFAULT 0.0,
    led_crop_y REAL NOT NULL DEFAULT 0.0,
    led_crop_w REAL NOT NULL DEFAULT 1.0,
    led_crop_h REAL NOT NULL DEFAULT 1.0
);

CREATE TABLE screens (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    role TEXT NOT NULL DEFAULT 'audience',
    display_index INTEGER NOT NULL DEFAULT -1,
    width INTEGER NOT NULL DEFAULT 1920,
    height INTEGER NOT NULL DEFAULT 1080,
    sort_order INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE slide_actions (
    id TEXT PRIMARY KEY,
    item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,
    slide_index INTEGER NOT NULL,
    macro_id TEXT NOT NULL REFERENCES macros(id) ON DELETE CASCADE
);

CREATE TABLE slides (
    id TEXT PRIMARY KEY,
    item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,
    sort_order INTEGER NOT NULL,
    group_label TEXT NOT NULL DEFAULT '',
    group_color TEXT NOT NULL DEFAULT '#4F46E5',
    plain_text TEXT NOT NULL DEFAULT '',
    rich_text_json TEXT NOT NULL DEFAULT '{}',
    notes TEXT NOT NULL DEFAULT '',
    background_media_path TEXT NOT NULL DEFAULT '',
    disabled INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE song_arrangements (
    id TEXT PRIMARY KEY,
    item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    group_sequence_json TEXT NOT NULL DEFAULT '[]',
    is_default INTEGER NOT NULL DEFAULT 0,
    sort_order INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE stage_layouts (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    show_current_slide INTEGER NOT NULL DEFAULT 1,
    show_next_slide INTEGER NOT NULL DEFAULT 1,
    show_notes INTEGER NOT NULL DEFAULT 1,
    show_clock INTEGER NOT NULL DEFAULT 1,
    show_timer INTEGER NOT NULL DEFAULT 1,
    show_stage_message INTEGER NOT NULL DEFAULT 1,
    is_active INTEGER NOT NULL DEFAULT 0,
    source_origin TEXT NOT NULL DEFAULT 'prezent'
, layout_json TEXT NOT NULL DEFAULT '');

CREATE TABLE themes (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    layout_style TEXT NOT NULL DEFAULT 'fullscreen',
    font_size_ratio REAL NOT NULL DEFAULT 0.062,
    text_color TEXT NOT NULL DEFAULT '#F8FAFC',
    scrim_color TEXT NOT NULL DEFAULT '#00000000',
    transparent_bg INTEGER NOT NULL DEFAULT 0,
    draw_shadow INTEGER NOT NULL DEFAULT 1,
    source_origin TEXT NOT NULL DEFAULT 'prezent'
, font_family TEXT NOT NULL DEFAULT 'System Sans', font_weight INTEGER NOT NULL DEFAULT 700, text_align TEXT NOT NULL DEFAULT 'center', vertical_align TEXT NOT NULL DEFAULT 'middle', line_spacing_ratio REAL NOT NULL DEFAULT 1.28, box_x REAL NOT NULL DEFAULT 0.09, box_y REAL NOT NULL DEFAULT 0.12, box_w REAL NOT NULL DEFAULT 0.82, box_h REAL NOT NULL DEFAULT 0.76, outline_color TEXT NOT NULL DEFAULT '#000000', outline_width REAL NOT NULL DEFAULT 0.0, shadow_color TEXT NOT NULL DEFAULT '#000000B8', shadow_offset_x REAL NOT NULL DEFAULT 3.0, shadow_offset_y REAL NOT NULL DEFAULT 4.0, background_color TEXT NOT NULL DEFAULT '#0B0D12', background_media_path TEXT NOT NULL DEFAULT '', uppercase INTEGER NOT NULL DEFAULT 0, secondary_font_size_ratio REAL NOT NULL DEFAULT 0.044, secondary_text_color TEXT NOT NULL DEFAULT '#67E8F9');

CREATE TABLE timers (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    kind TEXT NOT NULL DEFAULT 'countdown',
    duration_seconds INTEGER NOT NULL DEFAULT 300,
    allow_overrun INTEGER NOT NULL DEFAULT 1
);

CREATE TABLE workspace_settings (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
