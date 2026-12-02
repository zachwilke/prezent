-- Prezent Phase 2 Schema Extension:
-- Global & Alternate Themes, Multi-Screen Audience Looks, Timers, Props,
-- Real-time Messages, Announcements Layer, and Stage Display Layouts.

CREATE TABLE IF NOT EXISTS themes (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    layout_style TEXT NOT NULL DEFAULT 'fullscreen', -- fullscreen | lower_third | scripture
    vertical_align TEXT NOT NULL DEFAULT 'center',   -- top | center | bottom
    font_size_ratio REAL NOT NULL DEFAULT 0.062,
    text_color TEXT NOT NULL DEFAULT '#F8FAFC',
    scrim_color TEXT NOT NULL DEFAULT '#00000000',   -- RGBA hex for lower-third bar / box fill
    transparent_bg INTEGER NOT NULL DEFAULT 0,
    draw_shadow INTEGER NOT NULL DEFAULT 1,
    source_origin TEXT NOT NULL DEFAULT 'prezent'
);

CREATE TABLE IF NOT EXISTS screens (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    role TEXT NOT NULL DEFAULT 'audience', -- audience | livestream | lobby | stage
    display_index INTEGER NOT NULL DEFAULT -1,
    width INTEGER NOT NULL DEFAULT 1920,
    height INTEGER NOT NULL DEFAULT 1080,
    sort_order INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS audience_looks (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    is_active INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS look_screen_rules (
    look_id TEXT NOT NULL REFERENCES audience_looks(id) ON DELETE CASCADE,
    screen_id TEXT NOT NULL REFERENCES screens(id) ON DELETE CASCADE,
    layers_mask INTEGER NOT NULL DEFAULT 255, -- Bitmask of PrezentLayerFlags enabled on this screen
    override_theme_id TEXT NOT NULL DEFAULT '',
    PRIMARY KEY (look_id, screen_id)
);

CREATE TABLE IF NOT EXISTS timers (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    kind TEXT NOT NULL DEFAULT 'countdown', -- countdown | elapsed
    duration_seconds INTEGER NOT NULL DEFAULT 300,
    allow_overrun INTEGER NOT NULL DEFAULT 1
);

CREATE TABLE IF NOT EXISTS props (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    text_content TEXT NOT NULL DEFAULT '',
    position TEXT NOT NULL DEFAULT 'bottom_left', -- top_left | top_right | bottom_left | bottom_right | lower_third
    bg_color TEXT NOT NULL DEFAULT '#0F172AE6',
    text_color TEXT NOT NULL DEFAULT '#F8FAFC',
    is_active INTEGER NOT NULL DEFAULT 0,
    source_origin TEXT NOT NULL DEFAULT 'prezent'
);

CREATE TABLE IF NOT EXISTS messages (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    template_text TEXT NOT NULL,
    auto_clear_seconds INTEGER NOT NULL DEFAULT 30
);

CREATE TABLE IF NOT EXISTS stage_layouts (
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
);

INSERT OR IGNORE INTO schema_migrations(version) VALUES (3);
