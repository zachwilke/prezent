-- Prezent Phase 4 Schema Migration (v5)
-- CCLI Auto-Reporting & Worship Ecosystem Settings

CREATE TABLE IF NOT EXISTS ccli_usage_log (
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

CREATE TABLE IF NOT EXISTS ecosystem_settings (
    provider_key TEXT PRIMARY KEY,
    config_json TEXT NOT NULL DEFAULT '{}',
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
);

INSERT OR IGNORE INTO schema_migrations(version) VALUES (5);
