-- Prezent Phase 5 Schema Migration (v6)
-- Multi-Projector Edge Blending / Corner-Pin Warping, LED Pixel Mapping & Locale Settings

CREATE TABLE IF NOT EXISTS screen_warps (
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

INSERT OR IGNORE INTO schema_migrations(version) VALUES (6);
