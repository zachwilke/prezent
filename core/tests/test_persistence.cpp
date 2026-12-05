// Reliability regression tests for SQLite persistence and the show engine.
// Every database lives in a private temp directory; nothing here touches a real library.
#include "db/database.hpp"
#include "importers/common/utf8_sanitize.hpp"
#include "importers/formats/ecosystem_importers.hpp"
#include "prezent/prezent_c.h"
#include "show/show_engine.hpp"
#include "test_support.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <filesystem>
#include <fstream>
#include <new>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using prezent::db::Database;

namespace {

// The exact schema released builds created at PRAGMA user_version = 2 (dumped from a database
// written by the last build before versioned migrations existed). Do not "tidy" it: the upgrade
// test must start from what is really on users' disks.
const char* const kSchemaV2Fixture = R"FIXTURE(
CREATE TABLE schema_migrations (
    version INTEGER PRIMARY KEY,
    applied_at TEXT NOT NULL DEFAULT (datetime('now'))
);
CREATE TABLE workspace_settings (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
CREATE TABLE libraries (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    kind TEXT NOT NULL DEFAULT 'songs',
    sort_order INTEGER NOT NULL DEFAULT 0,
    created_at TEXT NOT NULL DEFAULT (datetime('now'))
);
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
CREATE VIRTUAL TABLE items_fts USING fts5(
    item_id UNINDEXED,
    title,
    author,
    lyrics,
    tokenize = 'unicode61'
);
CREATE TABLE schedules (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    folder_path TEXT NOT NULL DEFAULT '',
    service_date TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL DEFAULT (datetime('now')),
    updated_at TEXT NOT NULL DEFAULT (datetime('now'))
);
CREATE TABLE schedule_items (
    id TEXT PRIMARY KEY,
    schedule_id TEXT NOT NULL REFERENCES schedules(id) ON DELETE CASCADE,
    item_id TEXT REFERENCES items(id) ON DELETE SET NULL,
    entry_kind TEXT NOT NULL DEFAULT 'item',
    display_title TEXT NOT NULL,
    payload_json TEXT NOT NULL DEFAULT '{}',
    sort_order INTEGER NOT NULL
);
CREATE TABLE bibles (
    id TEXT PRIMARY KEY,
    abbreviation TEXT NOT NULL UNIQUE,
    name TEXT NOT NULL,
    language TEXT NOT NULL DEFAULT 'en',
    license TEXT NOT NULL DEFAULT 'Public Domain',
    copyright_notice TEXT NOT NULL DEFAULT ''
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
CREATE INDEX idx_bible_verses_lookup
    ON bible_verses(bible_id, book_num, chapter, verse);
CREATE VIRTUAL TABLE bible_verses_fts USING fts5(
    bible_id UNINDEXED,
    book_num UNINDEXED,
    chapter UNINDEXED,
    verse UNINDEXED,
    text,
    tokenize = 'unicode61'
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
);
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
CREATE TABLE audience_looks (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    is_active INTEGER NOT NULL DEFAULT 0
);
CREATE TABLE look_screen_rules (
    look_id TEXT NOT NULL REFERENCES audience_looks(id) ON DELETE CASCADE,
    screen_id TEXT NOT NULL REFERENCES screens(id) ON DELETE CASCADE,
    layers_mask INTEGER NOT NULL DEFAULT 255,
    override_theme_id TEXT NOT NULL DEFAULT '',
    PRIMARY KEY (look_id, screen_id)
);
CREATE TABLE timers (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    kind TEXT NOT NULL DEFAULT 'countdown',
    duration_seconds INTEGER NOT NULL DEFAULT 300,
    allow_overrun INTEGER NOT NULL DEFAULT 1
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
);
CREATE TABLE macros (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    color TEXT NOT NULL DEFAULT '#22D3EE',
    hotkey TEXT NOT NULL DEFAULT '',
    sort_order INTEGER NOT NULL DEFAULT 0
);
CREATE TABLE macro_actions (
    id TEXT PRIMARY KEY,
    macro_id TEXT NOT NULL REFERENCES macros(id) ON DELETE CASCADE,
    sort_order INTEGER NOT NULL DEFAULT 0,
    action_kind TEXT NOT NULL,
    target_id TEXT NOT NULL DEFAULT '',
    payload TEXT NOT NULL DEFAULT ''
);
CREATE TABLE slide_actions (
    id TEXT PRIMARY KEY,
    item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,
    slide_index INTEGER NOT NULL,
    macro_id TEXT NOT NULL REFERENCES macros(id) ON DELETE CASCADE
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
)FIXTURE";

fs::path g_dir;

// Set to make the next operator new on this thread throw std::bad_alloc (see the bottom of the file).
thread_local bool g_fail_next_allocation = false;

std::string db_path(const char* name) {
    const fs::path p = g_dir / name;
    std::error_code ec;
    for (const char* suffix : {"", "-wal", "-shm", ".lock"}) fs::remove(p.string() + suffix, ec);
    return p.string();
}

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool raw_exec(sqlite3* c, const char* sql) {
    char* err = nullptr;
    const int rc = sqlite3_exec(c, sql, nullptr, nullptr, &err);
    if (err) {
        std::cerr << "  [raw sql] " << err << "\n";
        sqlite3_free(err);
    }
    return rc == SQLITE_OK;
}

// First column of the first row through a separate connection ("<norow>" / "<err>" otherwise).
std::string raw_scalar(const std::string& path, const char* sql) {
    sqlite3* c = nullptr;
    std::string out = "<err>";
    if (sqlite3_open_v2(path.c_str(), &c, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(c, sql, -1, &st, nullptr) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW) {
                const unsigned char* t = sqlite3_column_text(st, 0);
                out = t ? reinterpret_cast<const char*>(t) : "<null>";
            } else {
                out = "<norow>";
            }
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(c);
    return out;
}

std::string last_create_error() {
    char buf[1024]{};
    EXPECT_EQ(prezent_get_last_create_error(buf, sizeof(buf)), PREZENT_OK);
    return buf;
}

bool contains(const std::string& haystack, const char* needle) {
    return haystack.find(needle) != std::string::npos;
}

PrezentPersistenceStatus status_of(const PrezentEngine* e) {
    PrezentPersistenceStatus st{};
    EXPECT_EQ(prezent_get_persistence_status(e, &st), PREZENT_OK);
    return st;
}

std::string slide_text(const PrezentEngine* e, const char* item_id, int32_t index) {
    char label[64]{}, color[16]{}, text[2048]{};
    if (prezent_get_item_slide_summary(e, item_id, index, label, sizeof(label), color, sizeof(color), text, sizeof(text)) != PREZENT_OK) {
        return "<none>";
    }
    return text;
}

int32_t library_hits(const PrezentEngine* e, const char* query) {
    PrezentLibraryItemSummary items[32]{};
    return prezent_search_library_items(e, query, items, 32);
}

// ---------------------------------------------------------------------------------------------
// 1 + 4: a foreign connection holding the write lock must not freeze live actions or lose them.
// ---------------------------------------------------------------------------------------------
void test_live_actions_never_wait_for_a_foreign_write_lock() {
    const std::string path = db_path("busy.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_fire_slide_live(e, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_set_prop_active(e, "prop_bug", true), PREZENT_OK);
    EXPECT_EQ(status_of(e).is_degraded, 0);
    EXPECT_EQ(status_of(e).failed_write_count, 0);

    // The display link keeps asking for snapshots while the operator works.
    std::atomic<bool> stop{false};
    std::atomic<double> worst_snapshot_ms{0};
    std::thread render([&] {
        while (!stop) {
            const double t0 = now_ms();
            PrezentRenderSnapshot s{};
            prezent_get_render_snapshot(e, &s);
            const double dt = now_ms() - t0;
            if (dt > worst_snapshot_ms) worst_snapshot_ms = dt;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });

    sqlite3* other = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &other), SQLITE_OK);
    EXPECT_TRUE(raw_exec(other, "BEGIN IMMEDIATE; UPDATE timers SET duration_seconds = duration_seconds;"));

    double worst_action_ms = 0;
    const auto run = [&](const char* what, PrezentStatus (*fn)(PrezentEngine*)) {
        const double t0 = now_ms();
        const PrezentStatus status = fn(e);
        const double dt = now_ms() - t0;
        EXPECT_EQ(status, PREZENT_OK);
        if (dt > worst_action_ms) worst_action_ms = dt;
        if (dt >= 50.0) std::cerr << "  " << what << " took " << dt << " ms with the database locked\n";
    };
    run("fire_slide_live", [](PrezentEngine* x) { return prezent_fire_slide_live(x, "item_amazing_grace", 2); });
    run("set_blackout", [](PrezentEngine* x) { return prezent_set_blackout(x, true); });
    run("clear_layers", [](PrezentEngine* x) { return prezent_clear_layers(x, PREZENT_LAYER_ALL); });
    run("select_preview", [](PrezentEngine* x) { return prezent_select_preview(x, "item_be_thou_my_vision", 0); });
    run("go_live_from_preview", [](PrezentEngine* x) { return prezent_go_live_from_preview(x); });
    run("next_slide", [](PrezentEngine* x) { return prezent_next_slide(x); });
    run("previous_slide", [](PrezentEngine* x) { return prezent_previous_slide(x); });
    run("fire_slide_live", [](PrezentEngine* x) { return prezent_fire_slide_live(x, "item_amazing_grace", 1); });
    run("set_logo", [](PrezentEngine* x) { return prezent_set_logo(x, true); });
    EXPECT_TRUE(worst_action_ms < 50.0);

    // The condition is visible, and a write that cannot be deferred says "database", not "not found".
    PrezentPersistenceStatus st = status_of(e);
    EXPECT_EQ(st.is_degraded, 1);
    EXPECT_TRUE(st.failed_write_count > 0);
    EXPECT_TRUE(contains(st.last_error, "locked"));
    EXPECT_EQ(st.is_in_memory, 0);
    EXPECT_EQ(st.is_read_only, 0);
    EXPECT_EQ(std::string(st.db_path), path);
    EXPECT_EQ(prezent_add_item_to_schedule(e, "item_welcome", 0), PREZENT_ERR_DB);
    EXPECT_EQ(prezent_add_item_to_schedule(e, "no_such_item", 0), PREZENT_ERR_NOT_FOUND);

    // Nothing reached the disk yet (the other connection sees the pre-lock journal).
    {
        sqlite3_stmt* q = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(other, "SELECT live_slide_index, is_logo_active FROM live_state_journal;", -1, &q, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(q), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_int(q, 0), 0);
        EXPECT_EQ(sqlite3_column_int(q, 1), 0);
        sqlite3_finalize(q);
    }

    EXPECT_TRUE(raw_exec(other, "ROLLBACK;"));
    sqlite3_close(other);

    // Once the lock is gone everything lands without any further operator action.
    const double deadline = now_ms() + 5000;
    while (status_of(e).is_degraded != 0 && now_ms() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    stop = true;
    render.join();
    EXPECT_TRUE(worst_snapshot_ms < 50.0);
    EXPECT_EQ(status_of(e).is_degraded, 0);

    EXPECT_EQ(raw_scalar(path, "SELECT live_item_id FROM live_state_journal"), "item_amazing_grace");
    EXPECT_EQ(raw_scalar(path, "SELECT live_slide_index FROM live_state_journal"), "1");
    EXPECT_EQ(raw_scalar(path, "SELECT is_logo_active FROM live_state_journal"), "1");
    EXPECT_EQ(raw_scalar(path, "SELECT is_blackout FROM live_state_journal"), "0");
    // 1 display before the lock + 2 fires while locked; the other song went live once while locked.
    EXPECT_EQ(raw_scalar(path, "SELECT display_count FROM ccli_usage_log WHERE item_id = 'item_amazing_grace'"), "3");
    EXPECT_EQ(raw_scalar(path, "SELECT display_count FROM ccli_usage_log WHERE item_id = 'item_be_thou_my_vision'"), "1");
    // Clear All while locked must still switch the prop off on disk, or it returns with the layer.
    EXPECT_EQ(raw_scalar(path, "SELECT is_active FROM props WHERE id = 'prop_bug'"), "0");
    prezent_engine_destroy(e);
}

bool wait_until_saved(const PrezentEngine* e) {
    const double deadline = now_ms() + 5000;
    while (status_of(e).is_degraded != 0 && now_ms() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return status_of(e).is_degraded == 0;
}

// A create / import that fails because the library cannot be written must say "database": the
// operator was told their lyrics could not be parsed, or that a verse does not exist.
void test_storage_failures_are_not_reported_as_bad_input() {
    const std::string path = db_path("storage_status.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);

    sqlite3* other = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &other), SQLITE_OK);
    EXPECT_TRUE(raw_exec(other, "BEGIN IMMEDIATE; UPDATE timers SET duration_seconds = duration_seconds;"));

    char id[64]{};
    const char* const song = "Verse 1\nline one\nline two\n";
    EXPECT_EQ(prezent_create_song_from_text(e, "Locked", "A", song, id, sizeof(id)), PREZENT_ERR_DB);
    EXPECT_EQ(prezent_save_edited_song(e, "Locked", "A", "", "", nullptr, song, 4, false, id, sizeof(id)), PREZENT_ERR_DB);
    PrezentFormatImportResult paste{};
    const std::string pasted = std::string("Locked Paste\n\n") + song;
    EXPECT_EQ(prezent_import_smart_paste(e, pasted.data(), pasted.size(), false, &paste), PREZENT_ERR_DB);
    PrezentOnlineSongHit hit{};
    std::strcpy(hit.provider, "lrclib");
    std::strcpy(hit.title, "Locked Hit");
    std::strcpy(hit.preview_lyrics, song);
    EXPECT_EQ(prezent_import_online_song_hit(e, &hit, false, id, sizeof(id)), PREZENT_ERR_DB);
    EXPECT_EQ(prezent_add_scripture_to_schedule(e, "BSB", "Psalm 23:1", -1, id, sizeof(id)), PREZENT_ERR_DB);
    int32_t hymns = -1;
    EXPECT_EQ(prezent_seed_public_domain_hymnal(e, &hymns), PREZENT_ERR_DB);
    const fs::path chordpro = g_dir / "locked.cho";
    std::ofstream(chordpro) << "{title: Locked File}\n[G]Amazing [C]grace\n";
    PrezentFormatImportResult file{};
    EXPECT_EQ(prezent_import_format_file(e, chordpro.string().c_str(), &file), PREZENT_ERR_DB);

    // Bad input is still bad input while the library is locked.
    EXPECT_EQ(prezent_create_song_from_text(e, "Empty", "A", "", id, sizeof(id)), PREZENT_ERR_PARSE);
    EXPECT_EQ(prezent_add_scripture_to_schedule(e, "BSB", "Hezekiah 99:1", -1, id, sizeof(id)), PREZENT_ERR_NOT_FOUND);

    EXPECT_TRUE(raw_exec(other, "ROLLBACK;"));
    sqlite3_close(other);
    EXPECT_EQ(prezent_create_song_from_text(e, "Unlocked", "A", song, id, sizeof(id)), PREZENT_OK);
    EXPECT_EQ(status_of(e).is_degraded, 0);
    EXPECT_EQ(prezent_seed_public_domain_hymnal(e, &hymns), PREZENT_OK);
    EXPECT_TRUE(hymns > 0);
    prezent_engine_destroy(e);
}

// CCLI usage that could not be written when the song was shown belongs to the day it was shown,
// not to the day the library became writable again.
void test_deferred_ccli_usage_keeps_the_day_it_was_shown() {
    const std::string path = db_path("ccli_date.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);

    sqlite3* other = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &other), SQLITE_OK);
    EXPECT_TRUE(raw_exec(other, "BEGIN IMMEDIATE; UPDATE timers SET duration_seconds = duration_seconds;"));

    const std::string shown_on = raw_scalar(path, "SELECT date('now', 'localtime', '-3 days')");  // the engine's day is local
    prezent::show::testing::set_wall_clock_offset_ms(-3LL * 24 * 3600 * 1000);  // the service was three days ago
    EXPECT_EQ(prezent_fire_slide_live(e, "item_amazing_grace", 0), PREZENT_OK);
    prezent::show::testing::set_wall_clock_offset_ms(0);
    const std::string shown_on_after = raw_scalar(path, "SELECT date('now', 'localtime', '-3 days')");  // differs across midnight only

    EXPECT_TRUE(raw_exec(other, "ROLLBACK;"));
    sqlite3_close(other);
    EXPECT_TRUE(wait_until_saved(e));
    EXPECT_EQ(raw_scalar(path, "SELECT count(*) FROM ccli_usage_log WHERE item_id = 'item_amazing_grace'"), "1");
    const std::string logged = raw_scalar(path, "SELECT service_date FROM ccli_usage_log WHERE item_id = 'item_amazing_grace'");
    EXPECT_TRUE(logged == shown_on || logged == shown_on_after);
    prezent_engine_destroy(e);
}

void test_av_delays_persist_per_output() {
    const std::string path = db_path("av_delays.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_get_stream_audio_delay_ms(e), 0);
    EXPECT_EQ(prezent_get_screen_video_delay_ms(e, "screen_main"), 0);
    EXPECT_EQ(prezent_set_audio_output_delay_ms(e, 140), PREZENT_OK);
    EXPECT_EQ(prezent_set_stream_audio_delay_ms(e, 900), PREZENT_OK);         // clamped to 500
    EXPECT_EQ(prezent_set_screen_video_delay_ms(e, "screen_main", 83), PREZENT_OK);
    EXPECT_EQ(prezent_set_screen_video_delay_ms(e, "screen_stage", -5), PREZENT_OK);  // clamped to 0
    EXPECT_EQ(prezent_set_screen_video_delay_ms(e, "", 10), PREZENT_ERR_INVALID_ARG);
    // Independent outputs: changing one never moves another.
    EXPECT_EQ(prezent_get_audio_output_delay_ms(e), 140);
    EXPECT_EQ(prezent_get_stream_audio_delay_ms(e), 500);
    EXPECT_EQ(prezent_get_screen_video_delay_ms(e, "screen_main"), 83);
    EXPECT_EQ(prezent_get_screen_video_delay_ms(e, "screen_stage"), 0);
    const uint64_t rev = prezent_get_state_revision(e);
    EXPECT_EQ(prezent_set_screen_video_delay_ms(e, "screen_main", 100), PREZENT_OK);
    EXPECT_TRUE(prezent_get_state_revision(e) != rev);  // renderers notice the change
    prezent_engine_destroy(e);

    e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_get_audio_output_delay_ms(e), 140);
    EXPECT_EQ(prezent_get_stream_audio_delay_ms(e), 500);
    EXPECT_EQ(prezent_get_screen_video_delay_ms(e, "screen_main"), 100);
    EXPECT_EQ(prezent_get_screen_video_delay_ms(e, "screen_stage"), 0);
    prezent_engine_destroy(e);
}

void test_deferred_writes_are_flushed_when_the_engine_is_destroyed() {
    const std::string path = db_path("flush_on_destroy.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);

    sqlite3* other = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &other), SQLITE_OK);
    EXPECT_TRUE(raw_exec(other, "BEGIN IMMEDIATE; UPDATE timers SET duration_seconds = duration_seconds;"));
    EXPECT_EQ(prezent_fire_slide_live(e, "item_amazing_grace", 2), PREZENT_OK);
    EXPECT_EQ(status_of(e).is_degraded, 1);

    // The lock is released ~150 ms into the destructor: shutdown has to wait for it, not give up.
    std::thread release([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        raw_exec(other, "ROLLBACK;");
    });
    prezent_engine_destroy(e);
    release.join();
    sqlite3_close(other);
    EXPECT_EQ(raw_scalar(path, "SELECT live_slide_index FROM live_state_journal"), "2");
    EXPECT_EQ(raw_scalar(path, "SELECT display_count FROM ccli_usage_log WHERE item_id = 'item_amazing_grace'"), "1");
}

// ---------------------------------------------------------------------------------------------
// 2 + 3: single instance, loud open failures, quarantine.
// ---------------------------------------------------------------------------------------------
void test_second_engine_on_the_same_library_fails_fast() {
    const std::string path = db_path("single_instance.sqlite3");
    PrezentEngine* first = prezent_engine_create(path.c_str());
    EXPECT_TRUE(first != nullptr);
    EXPECT_EQ(last_create_error(), "");

    const double t0 = now_ms();
    PrezentEngine* second = prezent_engine_create(path.c_str());
    EXPECT_TRUE(second == nullptr);
    EXPECT_TRUE(now_ms() - t0 < 1000.0);
    EXPECT_TRUE(contains(last_create_error(), "already open"));
    if (second) prezent_engine_destroy(second);

    // The lock belongs to the engine, not to the file: it is free again after destroy.
    prezent_engine_destroy(first);
    PrezentEngine* again = prezent_engine_create(path.c_str());
    EXPECT_TRUE(again != nullptr);
    EXPECT_EQ(last_create_error(), "");
    prezent_engine_destroy(again);

    // In-memory libraries are private to their engine and never locked.
    PrezentEngine* m1 = prezent_engine_create(":memory:");
    PrezentEngine* m2 = prezent_engine_create(":memory:");
    EXPECT_TRUE(m1 != nullptr && m2 != nullptr);
    EXPECT_EQ(status_of(m1).is_in_memory, 1);
    prezent_engine_destroy(m1);
    prezent_engine_destroy(m2);
}

void test_open_failures_are_explained_and_quarantine_keeps_the_evidence() {
    // Not a database at all.
    const std::string garbage = db_path("garbage.sqlite3");
    {
        std::ofstream f(garbage, std::ios::binary);
        for (int i = 0; i < 8192; ++i) f.put(static_cast<char>(i * 131 + 7));
    }
    { std::ofstream wal(garbage + "-wal", std::ios::binary); wal << "stale wal bytes"; }
    EXPECT_TRUE(prezent_engine_create(garbage.c_str()) == nullptr);
    EXPECT_TRUE(contains(last_create_error(), "not a database"));
    EXPECT_TRUE(contains(last_create_error(), "garbage.sqlite3"));

    // Folder does not exist.
    const std::string nowhere = (g_dir / "no_such_folder" / "lib.sqlite3").string();
    EXPECT_TRUE(prezent_engine_create(nowhere.c_str()) == nullptr);
    EXPECT_TRUE(contains(last_create_error(), "does not exist"));

    // Saved by a newer build: refuse, and leave the file exactly as it was.
    const std::string newer = db_path("newer.sqlite3");
    {
        Database d;
        EXPECT_TRUE(d.open(newer));
    }
    {
        sqlite3* c = nullptr;
        sqlite3_open(newer.c_str(), &c);
        EXPECT_TRUE(raw_exec(c, "PRAGMA user_version = 99;"));
        sqlite3_close(c);
    }
    EXPECT_TRUE(prezent_engine_create(newer.c_str()) == nullptr);
    EXPECT_TRUE(contains(last_create_error(), "newer version"));
    EXPECT_EQ(raw_scalar(newer, "PRAGMA user_version"), "99");

#ifndef _WIN32
    // Read-only file: a show run on it would save nothing, so it must not start.
    if (::geteuid() != 0) {
        const std::string readonly = db_path("readonly.sqlite3");
        {
            PrezentEngine* e = prezent_engine_create(readonly.c_str());
            EXPECT_TRUE(e != nullptr);
            EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
            prezent_engine_destroy(e);
        }
        fs::permissions(readonly, fs::perms::owner_read | fs::perms::group_read | fs::perms::others_read);
        EXPECT_TRUE(prezent_engine_create(readonly.c_str()) == nullptr);
        EXPECT_TRUE(contains(last_create_error(), "read-only"));
        fs::permissions(readonly, fs::perms::owner_read | fs::perms::owner_write);
    }
#endif

    // Quarantine moves the unusable file and its sidecars aside; nothing is deleted.
    char moved_to[1024]{};
    EXPECT_EQ(prezent_quarantine_database(garbage.c_str(), moved_to, sizeof(moved_to)), PREZENT_OK);
    const std::string moved = moved_to;
    EXPECT_TRUE(contains(moved, "garbage.sqlite3.corrupt-"));
    EXPECT_TRUE(!fs::exists(garbage));
    EXPECT_TRUE(!fs::exists(garbage + "-wal"));
    EXPECT_EQ(fs::file_size(moved), static_cast<std::uintmax_t>(8192));
    EXPECT_TRUE(fs::exists(moved + "-wal"));
    // ... so a fresh library can be created where the broken one was.
    PrezentEngine* fresh = prezent_engine_create(garbage.c_str());
    EXPECT_TRUE(fresh != nullptr);
    EXPECT_EQ(last_create_error(), "");

    // A library that an engine has open is never pulled out from under it.
    EXPECT_EQ(prezent_quarantine_database(garbage.c_str(), moved_to, sizeof(moved_to)), PREZENT_ERR_IO);
    EXPECT_TRUE(fs::exists(garbage));
    prezent_engine_destroy(fresh);
    EXPECT_EQ(prezent_quarantine_database(nowhere.c_str(), moved_to, sizeof(moved_to)), PREZENT_ERR_IO);

    // Two quarantines within one second must not overwrite each other.
    char moved_again[1024]{};
    { std::ofstream f(garbage + "-wal"); f << "x"; }
    EXPECT_EQ(prezent_quarantine_database(garbage.c_str(), moved_again, sizeof(moved_again)), PREZENT_OK);
    EXPECT_TRUE(moved != std::string(moved_again));
    EXPECT_EQ(fs::file_size(moved), static_cast<std::uintmax_t>(8192));
}

// prezent_get_last_create_error_code() used to answer "I/O error" for every failure, so the UI
// could not tell "quit the other copy" from "move the damaged file aside".
void test_create_error_codes_classify_every_failure() {
    const auto create_code = [](const std::string& path) {
        PrezentEngine* e = prezent_engine_create(path.c_str());
        EXPECT_TRUE(e == nullptr);
        if (e) prezent_engine_destroy(e);
        return prezent_get_last_create_error_code();
    };
    const auto make_library = [](const std::string& path) {
        PrezentEngine* e = prezent_engine_create(path.c_str());
        EXPECT_TRUE(e != nullptr);
        EXPECT_EQ(prezent_get_last_create_error_code(), static_cast<int32_t>(PREZENT_CREATE_OK));
        if (e) prezent_engine_destroy(e);
    };

    // Already open in another engine.
    const std::string held = db_path("code_held.sqlite3");
    PrezentEngine* first = prezent_engine_create(held.c_str());
    EXPECT_TRUE(first != nullptr);
    EXPECT_EQ(create_code(held), static_cast<int32_t>(PREZENT_CREATE_ERR_ALREADY_OPEN));
    prezent_engine_destroy(first);

    // Not a database at all, and a real database whose pages were overwritten.
    const std::string garbage = db_path("code_garbage.sqlite3");
    {
        std::ofstream f(garbage, std::ios::binary);
        for (int i = 0; i < 8192; ++i) f.put(static_cast<char>(i * 131 + 7));
    }
    EXPECT_EQ(create_code(garbage), static_cast<int32_t>(PREZENT_CREATE_ERR_CORRUPT));
    const std::string damaged = db_path("code_damaged.sqlite3");
    make_library(damaged);
    {
        // Keep the 100-byte header (still "a database"), destroy the schema pages behind it.
        std::fstream f(damaged, std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(100);
        for (int i = 0; i < 16000; ++i) f.put(static_cast<char>(0xA5));
    }
    fs::remove(damaged + "-wal");
    fs::remove(damaged + "-shm");
    EXPECT_EQ(create_code(damaged), static_cast<int32_t>(PREZENT_CREATE_ERR_CORRUPT));

    // Saved by a newer build.
    const std::string newer = db_path("code_newer.sqlite3");
    make_library(newer);
    {
        sqlite3* c = nullptr;
        sqlite3_open(newer.c_str(), &c);
        EXPECT_TRUE(raw_exec(c, "PRAGMA user_version = 99;"));
        sqlite3_close(c);
    }
    EXPECT_EQ(create_code(newer), static_cast<int32_t>(PREZENT_CREATE_ERR_NEWER_SCHEMA));

    // Missing folder: nothing to repair or move aside, plain I/O.
    EXPECT_EQ(create_code((g_dir / "code_no_such_folder" / "lib.sqlite3").string()),
              static_cast<int32_t>(PREZENT_CREATE_ERR_IO));

#ifndef _WIN32
    if (::geteuid() != 0) {
        // Read-only file in a writable folder.
        const std::string readonly = db_path("code_readonly.sqlite3");
        make_library(readonly);
        fs::permissions(readonly, fs::perms::owner_read);
        EXPECT_EQ(create_code(readonly), static_cast<int32_t>(PREZENT_CREATE_ERR_READ_ONLY));
        fs::permissions(readonly, fs::perms::owner_read | fs::perms::owner_write);

        // Read-only folder, with and without an existing library and lock file in it.
        const fs::path locked_dir = g_dir / "code_readonly_dir";
        fs::remove_all(locked_dir);
        fs::create_directories(locked_dir);
        const std::string inside = (locked_dir / "lib.sqlite3").string();
        make_library(inside);
        // Without its -wal/-shm the library can still be read there, but no write can ever land.
        fs::remove(inside + "-wal");
        fs::remove(inside + "-shm");
        fs::permissions(locked_dir, fs::perms::owner_read | fs::perms::owner_exec);
        EXPECT_EQ(create_code(inside), static_cast<int32_t>(PREZENT_CREATE_ERR_READ_ONLY));
        EXPECT_EQ(create_code((locked_dir / "new.sqlite3").string()), static_cast<int32_t>(PREZENT_CREATE_ERR_READ_ONLY));
        fs::permissions(locked_dir, fs::perms::owner_all);
    }
#endif

    // An exception inside the core (here: out of memory on the first allocation).
    g_fail_next_allocation = true;
    PrezentEngine* e = prezent_engine_create(":memory:");
    g_fail_next_allocation = false;
    EXPECT_TRUE(e == nullptr);
    if (e) prezent_engine_destroy(e);
    EXPECT_EQ(prezent_get_last_create_error_code(), static_cast<int32_t>(PREZENT_CREATE_ERR_INTERNAL));
    EXPECT_TRUE(contains(last_create_error(), "internal error"));

    // The code is per thread and is reset by the next successful create.
    std::thread([] { EXPECT_EQ(prezent_get_last_create_error_code(), static_cast<int32_t>(PREZENT_CREATE_OK)); }).join();
    make_library(db_path("code_ok.sqlite3"));
}

// ---------------------------------------------------------------------------------------------
// 5: everything that is on screen survives a crash.
// ---------------------------------------------------------------------------------------------
// The disk image a kill -9 leaves behind: the database and its WAL, copied while the engine is
// still alive (it never gets to shut down cleanly in the copy).
std::string crash_copy(const std::string& path, const char* name) {
    const std::string copy = db_path(name);
    fs::copy_file(path, copy);
    if (fs::exists(path + "-wal")) fs::copy_file(path + "-wal", copy + "-wal");
    return copy;
}

void test_crash_journal_restores_everything_on_screen() {
    const std::string path = db_path("journal.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_fire_slide_live(e, "item_amazing_grace", 1), PREZENT_OK);
    EXPECT_EQ(prezent_set_active_look(e, "look_sermon"), PREZENT_OK);
    EXPECT_EQ(prezent_set_announcement_text(e, "Baptism class after service"), PREZENT_OK);
    EXPECT_EQ(prezent_fire_message(e, "Parent of child #214 please come to the nursery", 3600), PREZENT_OK);
    EXPECT_EQ(prezent_set_mask_enabled(e, true), PREZENT_OK);
    EXPECT_EQ(prezent_set_live_video_input_enabled(e, true), PREZENT_OK);
    EXPECT_EQ(prezent_timer_reset(e, "timer_countdown", 300), PREZENT_OK);
    EXPECT_EQ(prezent_timer_control(e, "timer_countdown", PREZENT_TIMER_RUNNING), PREZENT_OK);
    EXPECT_EQ(prezent_timer_control(e, "timer_sermon", PREZENT_TIMER_RUNNING), PREZENT_OK);
    EXPECT_EQ(prezent_timer_control(e, "timer_sermon", PREZENT_TIMER_PAUSED), PREZENT_OK);

    PrezentRenderSnapshot main_before{}, lobby_before{};
    EXPECT_EQ(prezent_get_screen_render_snapshot(e, "screen_main", &main_before), PREZENT_OK);
    EXPECT_EQ(prezent_get_screen_render_snapshot(e, "screen_lobby", &lobby_before), PREZENT_OK);
    EXPECT_TRUE((main_before.active_layers_mask & PREZENT_LAYER_MESSAGES) != 0);
    EXPECT_TRUE((main_before.active_layers_mask & PREZENT_LAYER_VIDEO_INPUT) != 0);
    EXPECT_EQ(std::string(lobby_before.announcement_text), "Baptism class after service");

    const std::string copy = crash_copy(path, "journal_crash.sqlite3");
    PrezentEngine* r = prezent_engine_create(copy.c_str());
    EXPECT_TRUE(r != nullptr);
    if (r) {
        PrezentRenderSnapshot main_after{}, lobby_after{};
        EXPECT_EQ(prezent_get_screen_render_snapshot(r, "screen_main", &main_after), PREZENT_OK);
        EXPECT_EQ(prezent_get_screen_render_snapshot(r, "screen_lobby", &lobby_after), PREZENT_OK);
        EXPECT_EQ(main_after.active_layers_mask, main_before.active_layers_mask);
        EXPECT_EQ(lobby_after.active_layers_mask, lobby_before.active_layers_mask);
        EXPECT_EQ(std::string(main_after.active_message_text), std::string(main_before.active_message_text));
        EXPECT_EQ(std::string(lobby_after.announcement_text), std::string(lobby_before.announcement_text));
        EXPECT_EQ(main_after.mask_enabled, main_before.mask_enabled);
        EXPECT_EQ(std::string(main_after.live_item_id), "item_amazing_grace");
        EXPECT_EQ(main_after.live_slide_index, 1);
        PrezentBroadcastStatus bs{};
        EXPECT_EQ(prezent_get_broadcast_status(r, &bs), PREZENT_OK);
        EXPECT_EQ(bs.live_video_input_enabled, 1);

        PrezentTimerSummary timers[4]{};
        EXPECT_EQ(prezent_list_timers(r, timers, 4), 2);
        EXPECT_EQ(std::string(timers[0].id), "timer_countdown");
        EXPECT_EQ(timers[0].state, PREZENT_TIMER_RUNNING);
        EXPECT_TRUE(timers[0].current_seconds <= 300 && timers[0].current_seconds >= 295);
        EXPECT_EQ(timers[1].state, PREZENT_TIMER_PAUSED);
        prezent_engine_destroy(r);
    }

    // A dismissed alert stays dismissed, a stopped timer stays stopped ...
    EXPECT_EQ(prezent_clear_message(e), PREZENT_OK);
    EXPECT_EQ(prezent_timer_control(e, "timer_countdown", PREZENT_TIMER_STOPPED), PREZENT_OK);
    // ... and an alert whose time ran out while the app was down does not come back.
    EXPECT_EQ(prezent_fire_message(e, "Short alert", 1), PREZENT_OK);
    const std::string copy2 = crash_copy(path, "journal_crash2.sqlite3");
    EXPECT_EQ(prezent_clear_message(e), PREZENT_OK);
    const std::string copy3 = crash_copy(path, "journal_crash3.sqlite3");
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    for (const std::string& image : {copy2, copy3}) {
        PrezentEngine* r2 = prezent_engine_create(image.c_str());
        EXPECT_TRUE(r2 != nullptr);
        if (!r2) continue;
        PrezentRenderSnapshot snap{};
        EXPECT_EQ(prezent_get_screen_render_snapshot(r2, "screen_main", &snap), PREZENT_OK);
        EXPECT_EQ(std::string(snap.active_message_text), "");
        PrezentTimerSummary timers[4]{};
        EXPECT_EQ(prezent_list_timers(r2, timers, 4), 2);
        EXPECT_EQ(timers[0].state, PREZENT_TIMER_STOPPED);
        prezent_engine_destroy(r2);
    }
    prezent_engine_destroy(e);
}

// ---------------------------------------------------------------------------------------------
// 6: versioned migrations.
// ---------------------------------------------------------------------------------------------
void make_v2_library(const std::string& path, bool with_lazy_app_settings) {
    sqlite3* c = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &c), SQLITE_OK);
    EXPECT_TRUE(raw_exec(c, "PRAGMA journal_mode = WAL;"));
    EXPECT_TRUE(raw_exec(c, kSchemaV2Fixture));
    EXPECT_TRUE(raw_exec(c, R"SQL(
        INSERT INTO schema_migrations(version) VALUES (1),(2),(3),(4),(5),(6);
        INSERT INTO libraries (id, name) VALUES ('lib_worship', 'Worship Songs');
        INSERT INTO items (id, library_id, kind, title, author, ccli_number) VALUES
            ('song_1', 'lib_worship', 'song', 'Old Library Song', 'Somebody', '12345');
        INSERT INTO slides (id, item_id, sort_order, group_label, plain_text, notes) VALUES
            ('sl_1', 'song_1', 0, 'Verse 1', 'first slide newword', 'note one'),
            ('sl_2', 'song_1', 1, 'Chorus', 'second slide', '');
        -- the index row an old build left behind after the slide was edited from "oldword"
        INSERT INTO items_fts (item_id, title, author, lyrics) VALUES ('song_1', 'Old Library Song', 'Somebody', 'first slide oldword second slide');
        INSERT INTO schedules (id, name) VALUES ('sched_1', 'Sunday');
        INSERT INTO schedule_items (id, schedule_id, item_id, display_title, sort_order) VALUES ('si_1', 'sched_1', 'song_1', 'Old Library Song', 0);
        INSERT INTO bibles (id, abbreviation, name) VALUES ('bible_KJV', 'KJV', 'King James');
        INSERT INTO bible_verses (bible_id, book_num, chapter, verse, text) VALUES
            ('bible_KJV', 43, 3, 15, 'placeholder'), ('bible_KJV', 43, 3, 16, 'For God so loved the world');
        DELETE FROM bible_verses WHERE verse = 15;
        -- old builds never aligned index rowids with verse ids
        INSERT INTO bible_verses_fts (rowid, bible_id, book_num, chapter, verse, text) VALUES (901, 'bible_KJV', 43, 3, 16, 'For God so loved the world');
        INSERT INTO timers (id, name, kind, duration_seconds) VALUES ('timer_countdown', 'Countdown', 'countdown', 300);
        INSERT INTO props (id, name, text_content, is_active) VALUES ('prop_1', 'Bug', 'LIVE', 1);
        INSERT INTO ccli_usage_log (id, item_id, song_title, service_date, display_count) VALUES ('ccli_1', 'song_1', 'Old Library Song', '2026-11-29', 7);
        INSERT INTO live_state_journal (slot, workspace_mode, active_schedule_id, live_item_id, live_slide_index, preview_item_id, preview_slide_index, cleared_layers_mask)
            VALUES (1, 'classic', 'sched_1', 'song_1', 1, 'song_1', 0, 16);
        PRAGMA user_version = 2;
    )SQL"));
    if (with_lazy_app_settings) {
        EXPECT_TRUE(raw_exec(c, "CREATE TABLE IF NOT EXISTS app_settings (key TEXT PRIMARY KEY, value TEXT NOT NULL);"
                                "INSERT INTO app_settings VALUES ('remote.token', 'secret-token');"));
    }
    sqlite3_close(c);
}

void test_v2_library_upgrades_in_place_without_losing_data() {
    for (const bool lazy_settings : {true, false}) {
        const std::string path = db_path(lazy_settings ? "v2_with_settings.sqlite3" : "v2.sqlite3");
        make_v2_library(path, lazy_settings);
        {
            Database d;
            EXPECT_TRUE(d.open(path));
            EXPECT_EQ(d.open_error(), "");

            const auto slides = d.list_item_slides("song_1");
            EXPECT_EQ(slides.size(), static_cast<size_t>(2));
            if (slides.size() == 2) {
                EXPECT_EQ(slides[0].plain_text, "first slide newword");
                EXPECT_EQ(slides[0].notes, "note one");
                EXPECT_EQ(slides[1].group_label, "Chorus");
            }
            EXPECT_EQ(d.list_schedule_entries("sched_1").size(), static_cast<size_t>(1));
            const auto usage = d.list_ccli_usage();
            EXPECT_EQ(usage.size(), static_cast<size_t>(1));
            if (!usage.empty()) EXPECT_EQ(usage[0].display_count, 7);
            const auto props = d.list_props();
            EXPECT_EQ(props.size(), static_cast<size_t>(1));
            if (!props.empty()) EXPECT_TRUE(props[0].is_active);

            // The old journal row is still readable; the new columns start empty.
            const auto journal = d.load_journal();
            EXPECT_TRUE(journal.has_value());
            if (journal) {
                EXPECT_EQ(journal->workspace_mode, PREZENT_WORKSPACE_CLASSIC);
                EXPECT_EQ(journal->live_item_id, "song_1");
                EXPECT_EQ(journal->live_slide_index, 1);
                EXPECT_EQ(journal->cleared_layers_mask, 16u);
                EXPECT_EQ(journal->announcement_text, "");
                EXPECT_EQ(journal->timers_state, "");
                EXPECT_TRUE(!journal->mask_enabled);
            }

            // Settings written through the lazily created table survive; the table now always exists.
            EXPECT_EQ(d.get_setting("remote.token").value_or("<none>"), lazy_settings ? "secret-token" : "<none>");
            EXPECT_TRUE(d.set_setting("k", "v"));
            EXPECT_EQ(d.get_setting("k").value_or(""), "v");

            // Search indexes were rebuilt from the real data.
            EXPECT_EQ(d.search_library_items("newword", 10).size(), static_cast<size_t>(1));
            EXPECT_EQ(d.search_library_items("oldword", 10).size(), static_cast<size_t>(0));
            EXPECT_EQ(d.search_scripture_keyword("KJV", "loved", 10).size(), static_cast<size_t>(1));
            // ... and incremental upserts work on the realigned index (no duplicate hit, old text gone).
            EXPECT_EQ(d.upsert_bible_verses_incremental("KJV", "King James", "en", "PD", "", {{43, 3, 16, "For God so cherished the world"}}), 1);
            EXPECT_EQ(d.search_scripture_keyword("KJV", "loved", 10).size(), static_cast<size_t>(0));
            EXPECT_EQ(d.search_scripture_keyword("KJV", "cherished", 10).size(), static_cast<size_t>(1));
        }
        EXPECT_EQ(raw_scalar(path, "PRAGMA user_version"), std::to_string(Database::kSchemaVersion));
        EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM sqlite_master WHERE name = 'schema_migrations'"), "0");
        EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM pragma_table_info('live_state_journal') WHERE name IN "
                                   "('announcement_text','active_message_text','message_expires_at_ms','mask_enabled',"
                                   "'live_video_input_enabled','timers_state')"), "6");
        EXPECT_EQ(raw_scalar(path, "SELECT rowid = (SELECT id FROM bible_verses WHERE verse = 16) FROM bible_verses_fts"), "1");
        EXPECT_EQ(raw_scalar(path, "PRAGMA integrity_check"), "ok");

        // Opening again is a no-op, and the whole engine runs on the upgraded library.
        PrezentEngine* e = prezent_engine_create(path.c_str());
        EXPECT_TRUE(e != nullptr);
        if (e) {
            PrezentRenderSnapshot snap{};
            EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
            EXPECT_EQ(std::string(snap.live_item_id), "song_1");
            EXPECT_EQ(snap.live_slide_index, 1);
            EXPECT_EQ(prezent_fire_slide_live(e, "song_1", 0), PREZENT_OK);
            EXPECT_EQ(status_of(e).failed_write_count, 0);
            prezent_engine_destroy(e);
        }
        EXPECT_EQ(raw_scalar(path, "SELECT live_slide_index FROM live_state_journal"), "0");
        EXPECT_EQ(raw_scalar(path, "SELECT display_count FROM ccli_usage_log WHERE service_date = '2026-11-29'"), "7");
    }
}

void test_missing_tables_are_recreated() {
    const std::string path = db_path("missing_tables.sqlite3");
    {
        Database d;
        EXPECT_TRUE(d.open(path));
        EXPECT_TRUE(d.seed_demo_data());
    }
    {
        sqlite3* c = nullptr;
        sqlite3_open(path.c_str(), &c);
        EXPECT_TRUE(raw_exec(c, "DROP TABLE live_state_journal; DROP TABLE ccli_usage_log; DROP TABLE app_settings; DROP TABLE items_fts;"));
        sqlite3_close(c);
    }
    Database d;
    EXPECT_TRUE(d.open(path));
    prezent::db::JournalState state;
    state.live_item_id = "item_amazing_grace";
    state.live_slide_index = 2;
    state.announcement_text = "hello";
    EXPECT_TRUE(d.save_journal(state));
    const auto loaded = d.load_journal();
    EXPECT_TRUE(loaded && loaded->live_slide_index == 2 && loaded->announcement_text == "hello");
    EXPECT_TRUE(d.record_ccli_usage("item_amazing_grace"));
    EXPECT_EQ(d.list_ccli_usage().size(), static_cast<size_t>(1));
    EXPECT_TRUE(d.set_setting("a", "b"));
    EXPECT_EQ(d.search_library_items("wretch", 10).size(), static_cast<size_t>(1));  // index rebuilt from the slides
    EXPECT_EQ(d.failed_write_count(), 0);
}

std::string dump_schema(const std::string& path) {
    std::ostringstream out;
    out << "-- GENERATED FILE, DO NOT EDIT. Reference dump of a freshly created Prezent library.\n"
           "-- The schema is defined only by the versioned steps in core/src/db/database.cpp\n"
           "-- (Database::init_schema); this file exists so the result can be read and diffed.\n"
           "-- prezent_test_persistence fails when it is out of date; regenerate it with\n"
           "--   PREZENT_UPDATE_SCHEMA_DUMP=1 ./prezent_test_persistence\n"
           "-- PRAGMA user_version = " << raw_scalar(path, "PRAGMA user_version") << "\n";
    sqlite3* c = nullptr;
    sqlite3_open_v2(path.c_str(), &c, SQLITE_OPEN_READONLY, nullptr);
    sqlite3_stmt* st = nullptr;
    // FTS5 shadow tables and SQLite's own bookkeeping tables are implementation details.
    const char* sql = "SELECT sql FROM sqlite_master WHERE sql IS NOT NULL AND name NOT LIKE 'sqlite_%' "
                      "AND name NOT LIKE '%\\_fts\\_%' ESCAPE '\\' ORDER BY name;";
    if (sqlite3_prepare_v2(c, sql, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            out << "\n" << reinterpret_cast<const char*>(sqlite3_column_text(st, 0)) << ";\n";
        }
    }
    sqlite3_finalize(st);
    sqlite3_close(c);
    return out.str();
}

// schemas/schema.sql is documentation, and documentation of a schema drifts unless a test holds it.
void test_schema_reference_dump_is_current() {
    const std::string path = db_path("schema_dump.sqlite3");
    {
        Database d;
        EXPECT_TRUE(d.open(path));
    }
    const std::string dump = dump_schema(path);
    const fs::path reference = fs::path(__FILE__).parent_path().parent_path().parent_path() / "schemas" / "schema.sql";
    if (std::getenv("PREZENT_UPDATE_SCHEMA_DUMP")) {
        std::ofstream(reference, std::ios::binary) << dump;
    }
    std::ifstream in(reference, std::ios::binary);
    if (!in) {
        std::cout << "(schemas/schema.sql not found next to the sources; schema dump check skipped)\n";
        return;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    std::string on_disk = buffer.str();
    on_disk.erase(std::remove(on_disk.begin(), on_disk.end(), '\r'), on_disk.end());  // CRLF checkouts
    EXPECT_EQ(on_disk, dump);
}

// ---------------------------------------------------------------------------------------------
// 7: a failing statement undoes the whole operation.
// ---------------------------------------------------------------------------------------------
void test_failed_bulk_writes_roll_back_completely() {
    const std::string path = db_path("txn.sqlite3");
    Database d;
    EXPECT_TRUE(d.open(path));
    EXPECT_TRUE(d.seed_demo_data());
    {
        // Make the 7th verse of any import, and any schedule renumbering, fail inside SQLite.
        sqlite3* c = nullptr;
        sqlite3_open(path.c_str(), &c);
        EXPECT_TRUE(raw_exec(c,
            "CREATE TRIGGER fail_verse AFTER INSERT ON bible_verses WHEN NEW.verse = 7 AND NEW.bible_id = 'bible_TST' "
            "BEGIN SELECT RAISE(ABORT, 'injected failure'); END;"
            "CREATE TRIGGER fail_renumber BEFORE UPDATE OF sort_order ON schedule_items WHEN NEW.sort_order = 1 "
            "BEGIN SELECT RAISE(ABORT, 'injected failure'); END;"));
        sqlite3_close(c);
    }
    std::vector<prezent::db::BibleVerseInput> verses;
    for (int v = 1; v <= 12; ++v) verses.push_back({1, 1, v, "verse text number " + std::to_string(v)});

    // Used to skip the failing verse and commit the other eleven as if the import had worked.
    EXPECT_EQ(d.import_bible_verses("TST", "Test", "en", "PD", "", verses), 0);
    EXPECT_EQ(d.upsert_bible_verses_incremental("TST", "Test", "en", "PD", "", verses), 0);
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses WHERE bible_id = 'bible_TST'"), "0");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses_fts WHERE bible_id = 'bible_TST'"), "0");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bibles WHERE id = 'bible_TST'"), "0");

    // Used to delete the entry and commit with the remaining rows left un-renumbered.
    const std::string schedule = d.get_default_schedule_id();
    EXPECT_EQ(d.list_schedule_entries(schedule).size(), static_cast<size_t>(3));
    EXPECT_TRUE(!d.remove_schedule_item(schedule, 0));
    EXPECT_TRUE(!d.add_item_to_schedule(schedule, "item_welcome", 0));
    EXPECT_TRUE(!d.reorder_schedule_item(schedule, 0, 2));
    const auto entries = d.list_schedule_entries(schedule);
    EXPECT_EQ(entries.size(), static_cast<size_t>(3));
    for (size_t i = 0; i < entries.size(); ++i) EXPECT_EQ(entries[i].sort_order, static_cast<int32_t>(i));

    // The connection is back in autocommit and fully usable afterwards.
    verses.resize(6);
    EXPECT_EQ(d.import_bible_verses("TST", "Test", "en", "PD", "", verses), 6);
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses_fts WHERE bible_id = 'bible_TST'"), "6");

    // Huge limits used to overflow `limit * 2` (undefined behaviour, reported by UBSan).
    const int32_t huge = 2147483647;
    EXPECT_TRUE(!d.list_quick_starter_verses("BSB", huge).empty());
    EXPECT_TRUE(!d.list_verses_for_book_chapter("BSB", 19, 23, huge).empty());
}

// ---------------------------------------------------------------------------------------------
// 8: search.
// ---------------------------------------------------------------------------------------------
void test_search_handles_non_ascii_and_follows_slide_edits() {
    PrezentEngine* e = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    char id[64]{};
    EXPECT_EQ(prezent_create_song_from_text(e, "Se\xc3\xb1or Te Necesito", "Autor", "Verse 1\nSe\xc3\xb1or te necesito\nCoraz\xc3\xb3n abierto\n", id, sizeof(id)), PREZENT_OK);
    EXPECT_EQ(prezent_create_song_from_text(e, "Gro\xc3\x9f" "er Gott", "Autor", "Verse 1\nGro\xc3\x9f" "er Gott wir loben dich\n", id, sizeof(id)), PREZENT_OK);
    EXPECT_EQ(prezent_create_song_from_text(e, "\xe4\xb8\xbb\xe3\x81\xae\xe7\xa5\x88\xe3\x82\x8a", "Autor", "Verse 1\n\xe5\xa4\xa9\xe3\x81\xab\xe3\x81\xbe\xe3\x81\x97\xe3\x81\xbe\xe3\x81\x99\n", id, sizeof(id)), PREZENT_OK);

    EXPECT_EQ(library_hits(e, "Se\xc3\xb1or"), 1);                 // used to find nothing
    EXPECT_EQ(library_hits(e, "Senor"), 1);
    EXPECT_EQ(library_hits(e, "Gro\xc3\x9f" "er"), 1);             // used to find nothing
    EXPECT_EQ(library_hits(e, "\xe4\xb8\xbb\xe3\x81\xae\xe7\xa5\x88\xe3\x82\x8a"), 1);  // used to return the whole library
    EXPECT_EQ(library_hits(e, "\xff\xfe \xc3"), 0);                // broken UTF-8 is a query that matches nothing

    EXPECT_EQ(library_hits(e, "wretch"), 1);
    EXPECT_EQ(library_hits(e, "zebra"), 0);
    EXPECT_EQ(prezent_update_slide_text(e, "item_amazing_grace", 0, "Completely rewritten zebra lyric"), PREZENT_OK);
    EXPECT_EQ(library_hits(e, "zebra"), 1);    // edited lyrics are searchable ...
    EXPECT_EQ(library_hits(e, "wretch"), 0);   // ... and the replaced words no longer match
    EXPECT_EQ(library_hits(e, "dangers"), 1);  // the item's other slides are still indexed
    prezent_engine_destroy(e);
}

void test_search_finds_ccli_numbers() {
    PrezentEngine* e = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    char exact[64]{}, longer[64]{}, in_lyrics[64]{};
    EXPECT_EQ(prezent_save_edited_song(e, "Longer Number", "A", "", "76543210", nullptr, "Verse 1\nwords\n", 4, false, longer, sizeof(longer)), PREZENT_OK);
    EXPECT_EQ(prezent_save_edited_song(e, "Zion Song", "A", "", "7654321", nullptr, "Verse 1\nwords\n", 4, false, exact, sizeof(exact)), PREZENT_OK);
    EXPECT_EQ(prezent_save_edited_song(e, "Number In Lyrics", "A", "", "", nullptr, "Verse 1\ncall 7654321 now\n", 4, false, in_lyrics, sizeof(in_lyrics)), PREZENT_OK);

    PrezentLibraryItemSummary hits[8]{};
    // The exact number first, then numbers that start with it, then ordinary text matches.
    EXPECT_EQ(prezent_search_library_items(e, "7654321", hits, 8), 3);
    EXPECT_EQ(std::string(hits[0].item_id), std::string(exact));
    EXPECT_EQ(std::string(hits[1].item_id), std::string(longer));
    EXPECT_EQ(std::string(hits[2].item_id), std::string(in_lyrics));
    EXPECT_EQ(prezent_search_library_items(e, " #7654321 ", hits, 8), 3);
    EXPECT_EQ(std::string(hits[0].item_id), std::string(exact));
    EXPECT_EQ(prezent_search_library_items(e, "76543", hits, 8), 3);   // prefix of both numbers, and of the lyric word
    EXPECT_EQ(prezent_search_library_items(e, "7654321", hits, 1), 1);  // the caller's capacity still holds
    EXPECT_EQ(std::string(hits[0].item_id), std::string(exact));
    EXPECT_EQ(prezent_search_library_items(e, "22025", hits, 8), 1);    // Amazing Grace, from the demo library
    EXPECT_EQ(std::string(hits[0].item_id), std::string("item_amazing_grace"));
    EXPECT_EQ(library_hits(e, "99999999"), 0);
    prezent_engine_destroy(e);
}

bool is_valid_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const size_t n = prezent::importers::utf8_sequence_length(s, i);
        if (n == 0) return false;
        i += n;
    }
    return true;
}

// Text copied into a caller's fixed buffer used to be cut at a byte count, leaving half a
// character at the end (invalid UTF-8: Swift then shows nothing, C# shows U+FFFD).
void test_fixed_buffers_cut_on_code_point_boundaries() {
    PrezentEngine* e = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    std::string long_line;
    for (int i = 0; i < 1500; ++i) long_line += "\xc3\xa9";  // 3000 bytes of 'é'
    const std::string title = long_line.substr(0, 600);
    char id[64]{};
    EXPECT_EQ(prezent_save_edited_song(e, title.c_str(), "A", "", "", nullptr, ("Verse 1\n" + long_line + "\n").c_str(), 4, false, id, sizeof(id)), PREZENT_OK);

    // C API out-parameters (write_cstr): an even cap leaves room for an odd number of bytes.
    char label[64]{}, color[16]{}, text[8]{};
    EXPECT_EQ(prezent_get_item_slide_summary(e, id, 0, label, sizeof(label), color, sizeof(color), text, sizeof(text)), PREZENT_OK);
    EXPECT_EQ(std::string(text), std::string("\xc3\xa9\xc3\xa9\xc3\xa9"));
    PrezentLibraryItemSummary hits[4]{};
    EXPECT_EQ(prezent_search_library_items(e, title.substr(0, 20).c_str(), hits, 4), 1);
    EXPECT_TRUE(std::strlen(hits[0].title) >= sizeof(hits[0].title) - 2 && is_valid_utf8(hits[0].title));

    // Engine snapshots (copy_str): live_slide_text holds 2047 bytes.
    EXPECT_EQ(prezent_fire_slide_live(e, id, 0), PREZENT_OK);
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
    EXPECT_EQ(std::strlen(snap.live_slide_text), sizeof(snap.live_slide_text) - 2);
    EXPECT_TRUE(is_valid_utf8(snap.live_slide_text));

    // Database rows copied into structs: a 64-byte screen id made of 3-byte characters.
    std::string screen_id;
    for (int i = 0; i < 30; ++i) screen_id += "\xe4\xb8\xbb";
    PrezentScreenWarpConfig warp{};
    EXPECT_EQ(prezent_get_screen_warp(e, screen_id.c_str(), &warp), PREZENT_OK);
    EXPECT_EQ(std::strlen(warp.screen_id), size_t{63});
    EXPECT_TRUE(is_valid_utf8(warp.screen_id));
    prezent_engine_destroy(e);
}

// Structs handed in by the apps are caller memory: strings may lack their terminator and floats
// may be anything. Nothing may be read past a field, and nothing invalid may be stored.
void test_caller_structs_are_bounded_and_validated() {
    const std::string path = db_path("caller_structs.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    const std::string stored_id(63, 'A');
    {   // A warp belongs to a screen; there is no "add screen" call, so a second connection adds one.
        sqlite3* other = nullptr;
        EXPECT_EQ(sqlite3_open(path.c_str(), &other), SQLITE_OK);
        sqlite3_busy_timeout(other, 5000);
        EXPECT_TRUE(raw_exec(other, ("INSERT INTO screens (id, name, role, display_index, width, height, sort_order) VALUES ('" +
                                     stored_id + "', 'Side', 'audience', -1, 1920, 1080, 9);").c_str()));
        sqlite3_close(other);
    }
    PrezentScreenWarpConfig warp{};
    std::memset(warp.screen_id, 'A', sizeof(warp.screen_id));  // no terminator
    warp.tl_x = nan; warp.tl_y = -inf; warp.tr_x = inf; warp.tr_y = 1e30f;
    warp.br_x = 1.0f; warp.br_y = 1.0f; warp.bl_x = 0.25f; warp.bl_y = nan;
    warp.blend_left = nan; warp.blend_right = -0.5f; warp.blend_top = inf; warp.blend_bottom = 0.2f;
    warp.blend_gamma = inf; warp.black_level_lift = nan;
    warp.led_crop_x = -inf; warp.led_crop_y = nan; warp.led_crop_w = 0.0f; warp.led_crop_h = inf;
    EXPECT_EQ(prezent_set_screen_warp(e, &warp), PREZENT_OK);

    PrezentScreenWarpConfig got{};
    EXPECT_EQ(prezent_get_screen_warp(e, stored_id.c_str(), &got), PREZENT_OK);
    EXPECT_EQ(std::string(got.screen_id), stored_id);
    const float* const first = &got.tl_x;
    for (const float* f = first; f <= &got.led_crop_h; ++f) EXPECT_TRUE(std::isfinite(*f));
    EXPECT_EQ(got.tl_x, 0.0f);                // NaN corner -> where an unwarped corner sits
    EXPECT_EQ(got.bl_y, 1.0f);
    EXPECT_EQ(got.bl_x, 0.25f);               // valid values are kept as they are
    EXPECT_TRUE(got.tr_y <= 5.0f && got.tl_y >= -4.0f);
    EXPECT_EQ(got.blend_left, 0.0f);          // NaN / negative / infinite overlap -> no blend
    EXPECT_EQ(got.blend_right, 0.0f);
    EXPECT_EQ(got.blend_top, 0.0f);
    EXPECT_EQ(got.blend_bottom, 0.2f);
    EXPECT_EQ(got.blend_gamma, 4.0f);
    EXPECT_EQ(got.black_level_lift, 0.0f);
    EXPECT_EQ(got.led_crop_x, 0.0f);
    EXPECT_EQ(got.led_crop_w, 1.0f);          // zero-size crop -> full frame
    EXPECT_EQ(got.led_crop_h, 1.0f);
    // The same values are on disk (NaN used to be stored as NULL, infinities as themselves).
    const std::string where = " FROM screen_warps WHERE screen_id = '" + stored_id + "'";
    EXPECT_EQ(raw_scalar(path, ("SELECT typeof(tl_x) || typeof(blend_left) || typeof(led_crop_h)" + where).c_str()), "realrealreal");
    EXPECT_EQ(raw_scalar(path, ("SELECT blend_top = 0 AND blend_gamma = 4 AND led_crop_h = 1" + where).c_str()), "1");

    // Unterminated strings in the other input structs (ASan reports the old over-read).
    PrezentDeckLinkConfig decklink{};
    std::memset(decklink.video_mode, 'x', sizeof(decklink.video_mode));
    std::memset(decklink.library_path, 'x', sizeof(decklink.library_path));
    EXPECT_EQ(prezent_decklink_set_config(e, &decklink), PREZENT_OK);
    PrezentDeckLinkConfig decklink_got{};
    EXPECT_EQ(prezent_decklink_get_config(e, &decklink_got), PREZENT_OK);
    EXPECT_EQ(std::string(decklink_got.video_mode), std::string(31, 'x'));

    PrezentAtemConfig atem{};
    std::memset(atem.ip_address, '9', sizeof(atem.ip_address));
    std::memset(atem.last_status, 'x', sizeof(atem.last_status));
    EXPECT_EQ(prezent_atem_set_config(e, &atem), PREZENT_OK);
    PrezentAtemConfig atem_got{};
    EXPECT_EQ(prezent_atem_get_config(e, &atem_got), PREZENT_OK);
    EXPECT_EQ(std::string(atem_got.ip_address), std::string(63, '9'));

    PrezentOnlineSongHit hit{};
    std::memset(hit.provider, 'p', sizeof(hit.provider));
    std::memset(hit.external_id, 'i', sizeof(hit.external_id));
    std::memset(hit.title, 't', sizeof(hit.title));
    std::memset(hit.author, 'a', sizeof(hit.author));
    std::memset(hit.ccli_number, '1', sizeof(hit.ccli_number));
    std::memset(hit.copyright, 'c', sizeof(hit.copyright));
    std::memset(hit.preview_lyrics, 'l', sizeof(hit.preview_lyrics));
    char id[64]{};
    EXPECT_EQ(prezent_import_online_song_hit(e, &hit, false, id, sizeof(id)), PREZENT_OK);
    PrezentLibraryItemSummary found[2]{};
    EXPECT_EQ(prezent_search_library_items(e, std::string(31, '1').c_str(), found, 2), 1);
    EXPECT_EQ(std::string(found[0].author), std::string(127, 'a'));

    PrezentRenderSnapshot snap{};
    std::memset(snap.live_slide_text, 'x', sizeof(snap.live_slide_text));
    std::memset(snap.live_reference, 'x', sizeof(snap.live_reference));
    std::memset(snap.announcement_text, 'x', sizeof(snap.announcement_text));
    std::memset(snap.active_props_text, 'x', sizeof(snap.active_props_text));
    std::memset(snap.active_message_text, 'x', sizeof(snap.active_message_text));
    std::memset(snap.preview_slide_text, 'x', sizeof(snap.preview_slide_text));
    snap.active_layers_mask = PREZENT_LAYER_ALL;
    std::vector<uint8_t> rgba(64 * 36 * 4);
    const PrezentStatus rendered = prezent_render_styled_overlay_bitmap(e, &snap, 64, 36, rgba.data(), rgba.size());
    EXPECT_TRUE(rendered == PREZENT_OK || rendered == PREZENT_ERR_IO);  // no text engine on this platform
    prezent_engine_destroy(e);
}

// Recording / streaming are part of what UIs poll the revision for: a start or a stop (the
// renderer stops by itself when the encoder fails) went unnoticed until the next slide change.
// Timer rows and macro payloads are read back from the library file: extreme values must not
// overflow the countdown arithmetic or be taken as a duration.
void test_timer_values_from_the_library_cannot_overflow() {
    const std::string path = db_path("timer_extremes.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    sqlite3* other = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &other), SQLITE_OK);
    auto countdown = [&] {
        PrezentTimerSummary timers[4]{};
        EXPECT_EQ(prezent_list_timers(e, timers, 4), 2);
        EXPECT_EQ(std::string(timers[0].id), "timer_countdown");
        return timers[0];
    };

    EXPECT_TRUE(raw_exec(other, "UPDATE timers SET duration_seconds = -2147483648, allow_overrun = 1 "
                                "WHERE id = 'timer_countdown';"));
    EXPECT_EQ(countdown().current_seconds, -std::numeric_limits<int32_t>::max());
    EXPECT_EQ(std::string(countdown().formatted_time), "-35791394:07");

    // A negative payload keeps the duration, as prezent_timer_reset(-1) does ...
    EXPECT_TRUE(raw_exec(other, "UPDATE timers SET duration_seconds = 300 WHERE id = 'timer_countdown';"
                                "UPDATE macro_actions SET payload = '-5' WHERE id = 'ma_8';"));
    EXPECT_EQ(prezent_trigger_macro(e, "macro_preservice"), PREZENT_OK);
    EXPECT_EQ(countdown().duration_seconds, 300);
    // ... and one too large for an int saturates instead of wrapping to an arbitrary number.
    EXPECT_TRUE(raw_exec(other, "UPDATE macro_actions SET payload = '99999999999' WHERE id = 'ma_8';"));
    EXPECT_EQ(prezent_trigger_macro(e, "macro_preservice"), PREZENT_OK);
    EXPECT_EQ(countdown().duration_seconds, std::numeric_limits<int32_t>::max());

    sqlite3_close(other);
    prezent_engine_destroy(e);
}

void test_recording_and_stream_flags_advance_the_revision() {
    PrezentEngine* e = prezent_engine_create(":memory:");
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    const std::string mp4 = (g_dir / "program.mp4").string();
    uint64_t rev = prezent_get_state_revision(e);
    auto advanced = [&] {
        const uint64_t now = prezent_get_state_revision(e);
        const bool changed = now > rev;
        rev = now;
        return changed;
    };
    EXPECT_EQ(prezent_start_program_recording(e, mp4.c_str(), 8000, false), PREZENT_OK);
    EXPECT_TRUE(advanced());
    EXPECT_EQ(prezent_stop_program_recording(e), PREZENT_OK);
    EXPECT_TRUE(advanced());
    EXPECT_EQ(prezent_stop_program_recording(e), PREZENT_OK);  // already stopped: nothing changed
    EXPECT_TRUE(!advanced());
    EXPECT_EQ(prezent_set_rtmp_stream(e, true, "rtmp://example.invalid/live/key", 4500), PREZENT_OK);
    EXPECT_TRUE(advanced());
    EXPECT_EQ(prezent_set_rtmp_stream(e, false, "", 0), PREZENT_OK);
    EXPECT_TRUE(advanced());
    EXPECT_EQ(prezent_set_rtmp_stream(e, false, "", 0), PREZENT_OK);
    EXPECT_TRUE(!advanced());
    EXPECT_EQ(prezent_set_rtmp_stream(e, true, "http://example.invalid/", 0), PREZENT_ERR_INVALID_ARG);
    EXPECT_TRUE(!advanced());
    prezent_engine_destroy(e);
}

void test_incremental_verse_upsert_replaces_its_index_row() {
    Database d;
    EXPECT_TRUE(d.open(":memory:"));
    std::vector<prezent::db::BibleVerseInput> verses;
    for (int v = 1; v <= 40; ++v) verses.push_back({19, 23, v, "common words here marker" + std::to_string(v)});
    verses.push_back({19, 23, 5, "duplicate reference inside one import wins lastdup"});
    EXPECT_EQ(d.import_bible_verses("TST", "Test", "en", "PD", "", verses), 41);
    EXPECT_EQ(d.search_scripture_keyword("TST", "marker5", 10).size(), static_cast<size_t>(0));
    EXPECT_EQ(d.search_scripture_keyword("TST", "lastdup", 10).size(), static_cast<size_t>(1));

    for (const char* text : {"first revision alpha", "second revision beta"}) {
        EXPECT_EQ(d.upsert_bible_verses_incremental("TST", "Test", "en", "PD", "", {{19, 23, 9, text}, {19, 23, 99, "brand new verse gamma"}}), 2);
    }
    EXPECT_EQ(d.search_scripture_keyword("TST", "marker9", 10).size(), static_cast<size_t>(0));
    EXPECT_EQ(d.search_scripture_keyword("TST", "alpha", 10).size(), static_cast<size_t>(0));
    EXPECT_EQ(d.search_scripture_keyword("TST", "beta", 10).size(), static_cast<size_t>(1));
    EXPECT_EQ(d.search_scripture_keyword("TST", "gamma", 10).size(), static_cast<size_t>(1));
    EXPECT_EQ(d.search_scripture_keyword("TST", "common", 100).size(), static_cast<size_t>(38));
    EXPECT_EQ(d.count_cached_verses_for_book("TST", 19), 41);

    // Re-importing the translation replaces verses and index rows alike.
    verses.resize(3);
    EXPECT_EQ(d.import_bible_verses("TST", "Test", "en", "PD", "", verses), 3);
    EXPECT_EQ(d.search_scripture_keyword("TST", "common", 100).size(), static_cast<size_t>(3));
    EXPECT_EQ(d.search_scripture_keyword("TST", "beta", 10).size(), static_cast<size_t>(0));
}

// ---------------------------------------------------------------------------------------------
// 9: the per-item slide cache never serves stale slides.
// ---------------------------------------------------------------------------------------------
void test_slide_cache_follows_every_kind_of_write() {
    const std::string path = db_path("slide_cache.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_slide_count(e, "item_amazing_grace"), 3);
    EXPECT_TRUE(contains(slide_text(e, "item_amazing_grace", 0), "Amazing grace"));
    EXPECT_EQ(prezent_fire_slide_live(e, "item_amazing_grace", 0), PREZENT_OK);

    // An edit is visible to the very next read, and on the live output.
    EXPECT_EQ(prezent_update_slide_text(e, "item_amazing_grace", 0, "Edited first slide"), PREZENT_OK);
    EXPECT_EQ(slide_text(e, "item_amazing_grace", 0), "Edited first slide");
    EXPECT_TRUE(contains(slide_text(e, "item_amazing_grace", 1), "grace that taught"));
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.live_slide_text), "Edited first slide");

    // Unknown ids are not remembered as "no slides": an item created later is found.
    EXPECT_EQ(prezent_get_item_slide_count(e, "no_such_item"), 0);
    char id[64]{};
    EXPECT_EQ(prezent_create_song_from_text(e, "New Song", "A", "Verse 1\nline a\nline b\n\nChorus\nline c\n", id, sizeof(id)), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_slide_count(e, id), 2);
    EXPECT_TRUE(contains(slide_text(e, id, 1), "line c"));
    EXPECT_EQ(prezent_get_item_slide_count(e, "item_amazing_grace"), 3);

    // A scripture item added to the schedule is readable at once.
    char scripture_id[64]{};
    EXPECT_EQ(prezent_add_scripture_to_schedule(e, "BSB", "Psalm 23:1-3", -1, scripture_id, sizeof(scripture_id)), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_slide_count(e, scripture_id), 3);

    // Even a change made by another program (DB browser, sync tool) is picked up.
    {
        sqlite3* other = nullptr;
        EXPECT_EQ(sqlite3_open(path.c_str(), &other), SQLITE_OK);
        EXPECT_TRUE(raw_exec(other, "UPDATE slides SET plain_text = 'Changed elsewhere' WHERE id = 'sl_ag_2';"
                                    "DELETE FROM slides WHERE id = 'sl_ag_3';"));
        sqlite3_close(other);
    }
    EXPECT_EQ(slide_text(e, "item_amazing_grace", 1), "Changed elsewhere");
    EXPECT_EQ(prezent_get_item_slide_count(e, "item_amazing_grace"), 2);
    EXPECT_EQ(prezent_fire_slide_live(e, "item_amazing_grace", 2), PREZENT_ERR_NOT_FOUND);
    prezent_engine_destroy(e);
}

// ---------------------------------------------------------------------------------------------
// 10: a clock or running timer on screen keeps the revision moving, once per second.
// ---------------------------------------------------------------------------------------------
// How many times the revision changes while polled like a display link for `ms` milliseconds.
int revision_changes_over(PrezentEngine* e, int ms, bool via_snapshot) {
    const auto read = [&]() -> uint64_t {
        if (!via_snapshot) return prezent_get_state_revision(e);
        PrezentRenderSnapshot s{};
        prezent_get_render_snapshot(e, &s);
        return s.frame_revision;
    };
    int changes = 0;
    uint64_t last = read();
    const double end = now_ms() + ms;
    while (now_ms() < end) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const uint64_t now = read();
        if (now != last) ++changes;
        last = now;
    }
    return changes;
}

void test_live_clock_and_timer_tokens_advance_the_revision() {
    PrezentEngine* e = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_set_active_look(e, "look_sermon"), PREZENT_OK);
    PrezentRenderSnapshot snap{};

    // Static text: nothing moves.
    EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
    EXPECT_EQ(revision_changes_over(e, 1300, false), 0);

    // "Service begins in {timer:countdown}" on screen, timer stopped: still nothing to redraw.
    EXPECT_EQ(prezent_set_prop_active(e, "prop_countdown", true), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
    EXPECT_TRUE(contains(snap.active_props_text, "05:00"));
    EXPECT_EQ(revision_changes_over(e, 1300, false), 0);

    // Timer running: the revision moves about once per second, through both read paths.
    EXPECT_EQ(prezent_timer_control(e, "timer_countdown", PREZENT_TIMER_RUNNING), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
    int changes = revision_changes_over(e, 2300, false);
    EXPECT_TRUE(changes >= 2 && changes <= 3);
    changes = revision_changes_over(e, 2300, true);
    EXPECT_TRUE(changes >= 2 && changes <= 3);
    EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
    EXPECT_TRUE(!contains(snap.active_props_text, "05:00"));

    // Token no longer on screen: quiet again, even though the timer keeps running.
    EXPECT_EQ(prezent_set_prop_active(e, "prop_countdown", false), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
    EXPECT_EQ(revision_changes_over(e, 1300, false), 0);

    // A clock in an alert ticks without any timer.
    EXPECT_EQ(prezent_fire_message(e, "Time now {clock:24h}", 0), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
    changes = revision_changes_over(e, 2300, false);
    EXPECT_TRUE(changes >= 2 && changes <= 3);
    prezent_engine_destroy(e);
}

// ---------------------------------------------------------------------------------------------
// 11 + 12 + 13.
// ---------------------------------------------------------------------------------------------
void test_media_is_stored_next_to_the_library() {
    const std::string path = db_path("media_owner.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    const fs::path expected = g_dir / "Media";
    std::error_code ec;
    fs::remove_all(expected, ec);
    EXPECT_TRUE(fs::equivalent(prezent::importers::media_cache_root().parent_path(), g_dir, ec));
    EXPECT_EQ(prezent::importers::media_cache_root().filename().string(), "Media");
    char dir[1024]{};
    EXPECT_EQ(prezent_get_media_storage_dir(e, dir, sizeof(dir)), PREZENT_OK);
    EXPECT_TRUE(fs::is_directory(dir));  // created on demand
    EXPECT_TRUE(fs::equivalent(dir, expected, ec));
    prezent_engine_destroy(e);

    // Only a throw-away in-memory library may use the temp directory.
    PrezentEngine* m = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_get_media_storage_dir(m, dir, sizeof(dir)), PREZENT_OK);
    EXPECT_TRUE(fs::equivalent(dir, fs::temp_directory_path(), ec));
    prezent_engine_destroy(m);
}

void test_oversized_text_bodies_are_rejected() {
    PrezentEngine* e = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    const size_t cap = 4u * 1024u * 1024u;
    const std::string big(cap + 1, 'a');
    const std::string ok = "Amazing Grace\n\nVerse 1\nAmazing grace how sweet the sound\n";

    PrezentBibleImportResult bible{};
    PrezentPcoSyncResult pco{};
    PrezentFormatImportResult fmt{};
    PrezentExtractedWebLyrics web{};
    char id[64]{};
    EXPECT_EQ(prezent_ingest_byok_bible_json(e, "esv", "ESV", big.data(), big.size(), &bible), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_import_pco_plan_json(e, big.data(), big.size(), &pco), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_ingest_scripture_paste(e, "ESV", "John 3:16", big.data(), big.size(), &bible), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_import_smart_paste(e, big.data(), big.size(), false, &fmt), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_extract_lyrics_from_web_html("https://example.org/x", big.data(), big.size(), &web, nullptr, 0), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_save_edited_song(e, "T", "A", "", "", "test", big.c_str(), 4, false, id, sizeof(id)), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(library_hits(e, "aaaa"), 0);

    // Ordinary input still goes through the same entry points.
    EXPECT_EQ(prezent_ingest_scripture_paste(e, "ESV", "John 3:16", "For God so loved the world", 26, &bible), PREZENT_OK);
    EXPECT_EQ(prezent_save_edited_song(e, "Small Song", "A", "", "", "test", ok.c_str(), 4, false, id, sizeof(id)), PREZENT_OK);
    prezent_engine_destroy(e);
}

// Runs last: the engine unloads (dlclose) the sample plugin when it is destroyed.
void test_every_slide_change_reaches_plugins() {
    PrezentEngine* e = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_load_plugin(e, PREZENT_SAMPLE_PLUGIN_PATH), PREZENT_OK);
    const auto events = [&] {
        PrezentPluginSummary plugins[2]{};
        EXPECT_EQ(prezent_list_plugins(e, plugins, 2), 1);
        return plugins[0].events_received;
    };
    EXPECT_EQ(events(), 0u);
    EXPECT_EQ(prezent_fire_slide_live(e, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(events(), 1u);
    EXPECT_EQ(prezent_next_slide(e), PREZENT_OK);              // used to be silent
    EXPECT_EQ(events(), 2u);
    EXPECT_EQ(prezent_previous_slide(e), PREZENT_OK);          // used to be silent
    EXPECT_EQ(events(), 3u);
    EXPECT_EQ(prezent_select_preview(e, "item_be_thou_my_vision", 1), PREZENT_OK);
    EXPECT_EQ(events(), 3u);
    EXPECT_EQ(prezent_go_live_from_preview(e), PREZENT_OK);    // used to be silent
    EXPECT_EQ(events(), 4u);
    // No slide change, no event: already on the last slide / already on the first slide.
    EXPECT_EQ(prezent_next_slide(e), PREZENT_OK);
    EXPECT_EQ(events(), 4u);
    EXPECT_EQ(prezent_fire_slide_live(e, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_previous_slide(e), PREZENT_OK);
    EXPECT_EQ(events(), 5u);
    prezent_engine_destroy(e);
}

// ---------------------------------------------------------------------------------------------
// 10: importing a whole Bible neither holds up the show nor leaves half a translation behind.
// ---------------------------------------------------------------------------------------------

// A USFM translation of `books` books x 20 chapters x 30 verses; every verse starts with `word`.
std::string write_usfm(const char* name, int books, const char* word) {
    static const char* const kBooks[] = {"GEN", "EXO", "LEV", "NUM", "DEU", "JOS", "JDG", "RUT", "1SA", "2SA",
                                         "1KI", "2KI", "1CH", "2CH", "EZR", "NEH", "EST", "JOB", "PSA", "PRO"};
    const fs::path p = g_dir / name;
    std::ofstream out(p);
    for (int b = 0; b < books; ++b) {
        out << "\\id " << kBooks[b] << " Test\n";
        for (int c = 1; c <= 20; ++c) {
            out << "\\c " << c << "\n";
            for (int v = 1; v <= 30; ++v) {
                out << "\\v " << v << " " << word << " shepherd green pastures still waters book" << b << " chapter" << c << " verse" << v << ".\n";
            }
        }
    }
    return p.string();
}

int32_t scripture_hits(const PrezentEngine* e, const char* query) {
    PrezentScriptureSearchHit hits[8]{};
    return prezent_search_scripture_keyword(e, "TST", query, hits, 8);
}

std::string verse_text(const PrezentEngine* e, const char* query) {
    char reference[128]{}, text[2048]{};
    if (prezent_lookup_scripture_text(e, "TST", query, reference, sizeof(reference), text, sizeof(text)) != PREZENT_OK) return "<none>";
    return text;
}

// The translation's verses and their index rows, plus what must never be there: verses that
// belong to no translation (a half-finished import) and a search index left in import mode.
void expect_one_whole_translation(const std::string& path, const char* verses) {
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses v JOIN bibles b ON b.id = v.bible_id WHERE b.abbreviation = 'TST'"), verses);
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses_fts f JOIN bibles b ON b.id = f.bible_id WHERE b.abbreviation = 'TST'"), verses);
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses WHERE bible_id NOT IN (SELECT id FROM bibles)"), "0");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses_fts WHERE bible_id NOT IN (SELECT id FROM bibles)"), "0");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses_fts_config WHERE k = 'automerge' AND v = 0"), "0");
    EXPECT_EQ(raw_scalar(path, "PRAGMA integrity_check"), "ok");
    sqlite3* c = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &c), SQLITE_OK);
    EXPECT_TRUE(raw_exec(c, "INSERT INTO bible_verses_fts(bible_verses_fts) VALUES('integrity-check');"));
    sqlite3_close(c);
}

// The import used to write every verse in one transaction under the engine mutex: Go Live waited
// ~100 ms for it on a fast Mac. Now the operator keeps working, and loses nothing, while it runs.
void test_bible_import_does_not_hold_up_the_operator() {
    const std::string path = db_path("bible_import.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    char song[64]{};
    EXPECT_EQ(prezent_create_song_from_text(e, "Edited Meanwhile", "A", "Verse 1\nline one\nline two\n", song, sizeof(song)), PREZENT_OK);
    const int32_t scheduled_before = prezent_get_schedule_item_count(e);
    const std::string usfm = write_usfm("whole.usfm", 20, "newtext");  // 12,000 verses

    std::atomic<bool> done{false};
    double import_ms = 0;
    PrezentBibleImportResult imported{};
    PrezentStatus import_status = PREZENT_ERR_INTERNAL;
    std::thread importer([&] {
        const double t0 = now_ms();
        import_status = prezent_import_bible_file(e, usfm.c_str(), "TST", "Test Bible", &imported);
        import_ms = now_ms() - t0;
        done = true;
    });

    double worst_ms = 0;
    const auto timed = [&](auto&& action) {
        const double t0 = now_ms();
        const PrezentStatus status = action();
        worst_ms = std::max(worst_ms, now_ms() - t0);
        return status;
    };
    int32_t edits = 0, adds = 0, refused = 0;
    std::string last_edit = "line one\nline two";
    for (int round = 0; !done; ++round) {
        EXPECT_EQ(timed([&] { return prezent_fire_slide_live(e, round % 2 ? "item_amazing_grace" : "item_be_thou_my_vision", 0); }), PREZENT_OK);
        EXPECT_EQ(timed([&] { return prezent_next_slide(e); }), PREZENT_OK);
        EXPECT_EQ(timed([&] { return prezent_previous_slide(e); }), PREZENT_OK);
        EXPECT_EQ(timed([&] { PrezentRenderSnapshot s{}; return prezent_get_render_snapshot(e, &s); }), PREZENT_OK);
        if (round % 4 == 1) EXPECT_EQ(timed([&] { return prezent_clear_layers(e, PREZENT_LAYER_SLIDE); }), PREZENT_OK);
        // An edit cannot be deferred the way a live action's bookkeeping is: when the library is
        // busy for too long it is refused out loud. What it may never be is accepted and lost.
        if (round % 4 == 2) {
            const std::string text = "edit number " + std::to_string(round);
            const PrezentStatus status = timed([&] { return prezent_update_slide_text(e, song, 0, text.c_str()); });
            if (status == PREZENT_OK) {
                last_edit = text;
                ++edits;
            } else {
                EXPECT_EQ(status, PREZENT_ERR_DB);
                ++refused;
            }
        }
        if (round % 8 == 3) {
            const PrezentStatus status = timed([&] { return prezent_add_item_to_schedule(e, song, -1); });
            if (status == PREZENT_OK) {
                ++adds;
            } else {
                EXPECT_EQ(status, PREZENT_ERR_DB);
                ++refused;
            }
        }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    importer.join();

    // 1-3 ms in practice. The old single transaction was two thirds of the import's own duration.
    if (worst_ms >= 50.0) std::cerr << "  a live action took " << worst_ms << " ms during a " << import_ms << " ms Bible import\n";
    EXPECT_TRUE(worst_ms < 250.0);
    EXPECT_TRUE(worst_ms < import_ms / 3);

    EXPECT_TRUE(edits > 0);
    EXPECT_TRUE(refused * 10 <= edits + adds);
    EXPECT_EQ(slide_text(e, song, 0), last_edit);
    EXPECT_EQ(prezent_get_schedule_item_count(e), scheduled_before + adds);
    EXPECT_TRUE(wait_until_saved(e));
    EXPECT_EQ(raw_scalar(path, ("SELECT plain_text FROM slides WHERE sort_order = 0 AND item_id = '" + std::string(song) + "'").c_str()), last_edit);
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM schedule_items"), std::to_string(scheduled_before + adds));

    EXPECT_EQ(import_status, PREZENT_OK);
    EXPECT_EQ(imported.verses_imported, 12000);
    expect_one_whole_translation(path, "12000");
    EXPECT_TRUE(contains(verse_text(e, "Genesis 1:1"), "newtext"));
    EXPECT_TRUE(contains(verse_text(e, "Proverbs 20:30"), "verse30"));
    EXPECT_TRUE(scripture_hits(e, "book19 chapter20 verse30") > 0);

    // Replacing it replaces all of it, index included.
    const std::string shorter = write_usfm("shorter.usfm", 2, "replacement");
    EXPECT_EQ(prezent_import_bible_file(e, shorter.c_str(), "TST", "Test Bible", &imported), PREZENT_OK);
    expect_one_whole_translation(path, "1200");
    EXPECT_TRUE(contains(verse_text(e, "Genesis 1:1"), "replacement"));
    EXPECT_EQ(verse_text(e, "Proverbs 20:30"), "<none>");
    EXPECT_EQ(scripture_hits(e, "newtext"), 0);
    EXPECT_TRUE(scripture_hits(e, "replacement") > 0);
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bibles WHERE abbreviation = 'TST'"), "1");
    prezent_engine_destroy(e);
}

void test_failed_bible_import_keeps_the_previous_translation() {
    const std::string path = db_path("bible_import_fails.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    PrezentBibleImportResult imported{};
    const std::string before = write_usfm("before.usfm", 2, "oldtext");
    EXPECT_EQ(prezent_import_bible_file(e, before.c_str(), "TST", "Test Bible", &imported), PREZENT_OK);
    expect_one_whole_translation(path, "1200");

    // The very last verse of the new text fails, long after most of it has been written.
    sqlite3* c = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &c), SQLITE_OK);
    EXPECT_TRUE(raw_exec(c, "CREATE TRIGGER fail_last_verse AFTER INSERT ON bible_verses "
                            "WHEN NEW.book_num = 3 AND NEW.chapter = 20 AND NEW.verse = 30 "
                            "BEGIN SELECT RAISE(ABORT, 'injected failure'); END;"));
    const std::string after = write_usfm("after.usfm", 3, "newtext");
    EXPECT_TRUE(prezent_import_bible_file(e, after.c_str(), "TST", "Test Bible", &imported) != PREZENT_OK);
    EXPECT_EQ(imported.ok, 0);
    expect_one_whole_translation(path, "1200");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses"), "1200");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses_fts"), "1200");
    EXPECT_TRUE(contains(verse_text(e, "Genesis 1:1"), "oldtext"));
    EXPECT_EQ(verse_text(e, "Leviticus 1:1"), "<none>");
    EXPECT_EQ(scripture_hits(e, "newtext"), 0);
    EXPECT_TRUE(scripture_hits(e, "oldtext") > 0);

    EXPECT_TRUE(raw_exec(c, "DROP TRIGGER fail_last_verse;"));
    sqlite3_close(c);
    EXPECT_EQ(prezent_import_bible_file(e, after.c_str(), "TST", "Test Bible", &imported), PREZENT_OK);
    expect_one_whole_translation(path, "1800");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses"), "1800");
    EXPECT_TRUE(contains(verse_text(e, "Leviticus 1:1"), "newtext"));
    EXPECT_EQ(scripture_hits(e, "oldtext"), 0);
    prezent_engine_destroy(e);
}

// What kill -9 in the middle of an import leaves in the file: verses under an id no translation
// has, and the search index still in import mode.
void test_interrupted_bible_import_is_cleaned_up_at_the_next_open() {
    const std::string path = db_path("bible_import_killed.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    PrezentBibleImportResult imported{};
    const std::string before = write_usfm("before.usfm", 2, "oldtext");
    EXPECT_EQ(prezent_import_bible_file(e, before.c_str(), "TST", "Test Bible", &imported), PREZENT_OK);
    prezent_engine_destroy(e);

    sqlite3* c = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &c), SQLITE_OK);
    EXPECT_TRUE(raw_exec(c,
        "INSERT INTO bible_verses (bible_id, book_num, chapter, verse, text) "
        "    SELECT 'bibleset_killed', book_num, chapter, verse, 'halfdone ' || text FROM bible_verses LIMIT 700;"
        "INSERT INTO bible_verses_fts (rowid, bible_id, book_num, chapter, verse, text) "
        "    SELECT id, bible_id, book_num, chapter, verse, text FROM bible_verses WHERE bible_id = 'bibleset_killed';"
        "INSERT INTO bible_verses_fts(bible_verses_fts, rank) VALUES('automerge', 0);"));
    sqlite3_close(c);
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses"), "1900");

    e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    expect_one_whole_translation(path, "1200");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses"), "1200");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses_fts"), "1200");
    EXPECT_EQ(scripture_hits(e, "halfdone"), 0);
    EXPECT_TRUE(contains(verse_text(e, "Genesis 1:1"), "oldtext"));
    prezent_engine_destroy(e);
}

// An upsert too large to write under the engine mutex goes the same way as a whole import, and
// still only adds to the translation.
void test_large_incremental_upsert_keeps_the_other_verses() {
    const std::string path = db_path("bible_upsert.sqlite3");
    Database d;
    EXPECT_TRUE(d.open(path));
    std::vector<prezent::db::BibleVerseInput> verses;
    for (int v = 1; v <= 400; ++v) verses.push_back({19, 119, v, "kept words original" + std::to_string(v)});
    bool storage_failed = true;
    EXPECT_EQ(d.store_bible_verses_detached("TST", "Test", "en", "PD", "", verses, true, [] {}, &storage_failed), 400);
    EXPECT_TRUE(!storage_failed);

    verses.clear();
    for (int v = 301; v <= 600; ++v) verses.push_back({19, 119, v, "kept words revised" + std::to_string(v)});
    EXPECT_EQ(d.store_bible_verses_detached("TST", "Test", "en", "PD", "", verses, false, [] {}, &storage_failed), 300);
    EXPECT_TRUE(!storage_failed);
    EXPECT_EQ(d.count_cached_verses_for_book("TST", 19), 600);
    EXPECT_EQ(d.search_scripture_keyword("TST", "kept", 1000).size(), static_cast<size_t>(600));
    EXPECT_EQ(d.search_scripture_keyword("TST", "original300", 10).size(), static_cast<size_t>(1));
    EXPECT_EQ(d.search_scripture_keyword("TST", "original301", 10).size(), static_cast<size_t>(0));
    EXPECT_EQ(d.search_scripture_keyword("TST", "revised301", 10).size(), static_cast<size_t>(1));
    EXPECT_EQ(d.search_scripture_keyword("TST", "revised600", 10).size(), static_cast<size_t>(1));
    expect_one_whole_translation(path, "600");
    EXPECT_EQ(raw_scalar(path, "SELECT COUNT(*) FROM bible_verses"), "600");
}

// ---------------------------------------------------------------------------------------------
// 11: a library is usable without the demo data, and the demo data still goes on top of it.
// ---------------------------------------------------------------------------------------------

// "table=rows" for every table, search index internals included.
std::string row_counts(const std::string& path) {
    sqlite3* c = nullptr;
    std::vector<std::string> tables;
    std::string out;
    if (sqlite3_open_v2(path.c_str(), &c, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(c, "SELECT name FROM sqlite_master WHERE type = 'table' ORDER BY name;", -1, &st, nullptr) == SQLITE_OK) {
            while (sqlite3_step(st) == SQLITE_ROW) tables.emplace_back(reinterpret_cast<const char*>(sqlite3_column_text(st, 0)));
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(c);
    for (const std::string& table : tables) {
        out += table + "=" + raw_scalar(path, ("SELECT COUNT(*) FROM \"" + table + "\"").c_str()) + "\n";
    }
    return out;
}

// The apps used to refuse an unseeded library ("this session has no schedule yet"): there was no
// schedule to add to, no screen to show on and no timer to start.
void test_unseeded_library_is_usable(const std::string& path) {
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_get_schedule_item_count(e), 0);

    char song[64]{};
    EXPECT_EQ(prezent_create_song_from_text(e, "First Song", "Us", "Verse 1\nline one\nline two\n", song, sizeof(song)), PREZENT_OK);
    EXPECT_EQ(prezent_add_item_to_schedule(e, song, -1), PREZENT_OK);
    EXPECT_EQ(prezent_get_schedule_item_count(e), 1);
    EXPECT_EQ(prezent_fire_slide_live(e, song, 0), PREZENT_OK);
    PrezentRenderSnapshot shown{};
    EXPECT_EQ(prezent_get_render_snapshot(e, &shown), PREZENT_OK);
    EXPECT_EQ(std::string(shown.live_item_id), std::string(song));
    EXPECT_TRUE(contains(shown.live_slide_text, "line one"));
    EXPECT_EQ(std::string(shown.active_look_id), "look_worship");
    EXPECT_TRUE((shown.active_layers_mask & PREZENT_LAYER_SLIDE) != 0);

    PrezentTimerSummary timers[8]{};
    EXPECT_EQ(prezent_list_timers(e, timers, 8), 2);
    EXPECT_EQ(prezent_timer_control(e, "timer_countdown", PREZENT_TIMER_RUNNING), PREZENT_OK);
    EXPECT_EQ(prezent_timer_control(e, "timer_sermon", PREZENT_TIMER_RUNNING), PREZENT_OK);
    EXPECT_EQ(prezent_list_timers(e, timers, 8), 2);
    EXPECT_EQ(timers[0].state, PREZENT_TIMER_RUNNING);
    EXPECT_EQ(timers[1].state, PREZENT_TIMER_RUNNING);

    PrezentScreenSummary screens[8]{};
    PrezentLookSummary looks[8]{};
    PrezentThemeSummary themes[8]{};
    PrezentAudioBusSummary buses[8]{};
    EXPECT_EQ(prezent_list_screens(e, screens, 8), 3);
    EXPECT_EQ(prezent_list_looks(e, looks, 8), 3);
    EXPECT_EQ(prezent_list_themes(e, themes, 8), 3);
    EXPECT_EQ(prezent_list_audio_buses(e, buses, 8), 3);
    EXPECT_EQ(prezent_set_active_look(e, "look_sermon"), PREZENT_OK);

    // Scripture goes into its own library, which has to exist as well.
    PrezentBibleImportResult pasted{};
    const char* const verse = "For God so loved the world that he gave his one and only Son.";
    EXPECT_EQ(prezent_ingest_scripture_paste(e, "TST", "John 3:16", verse, std::strlen(verse), &pasted), PREZENT_OK);
    char reading[64]{};
    EXPECT_EQ(prezent_add_scripture_to_schedule(e, "TST", "John 3:16", -1, reading, sizeof(reading)), PREZENT_OK);
    EXPECT_EQ(prezent_get_schedule_item_count(e), 2);

    // Structure only: nobody's library starts with sample songs, verses, props or macros in it.
    PrezentPropSummary props[4]{};
    PrezentMacroSummary macros[4]{};
    EXPECT_EQ(prezent_list_props(e, props, 4), 0);
    EXPECT_EQ(prezent_list_macros(e, macros, 4), 0);
    EXPECT_EQ(library_hits(e, "grace"), 0);
    EXPECT_EQ(library_hits(e, "first"), 1);
    char reference[128]{}, text[256]{};
    EXPECT_EQ(prezent_lookup_scripture_text(e, "BSB", "Psalm 23:1", reference, sizeof(reference), text, sizeof(text)), PREZENT_ERR_NOT_FOUND);

    // The demo data still goes on top, once.
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_list_timers(e, timers, 8), 2);
    EXPECT_EQ(prezent_list_screens(e, screens, 8), 3);
    EXPECT_EQ(prezent_list_themes(e, themes, 8), 3);
    EXPECT_EQ(prezent_list_macros(e, macros, 4), 4);
    EXPECT_EQ(prezent_get_schedule_item_count(e), 5);
    EXPECT_EQ(library_hits(e, "grace"), 1);
    EXPECT_EQ(prezent_lookup_scripture_text(e, "BSB", "Psalm 23:1", reference, sizeof(reference), text, sizeof(text)), PREZENT_OK);
    EXPECT_EQ(slide_text(e, song, 0), "line one\nline two");
    prezent_engine_destroy(e);
}

void test_essential_rows_never_touch_an_existing_library() {
    const std::string path = db_path("essentials.sqlite3");
    const auto reopen = [&] {
        PrezentEngine* e = prezent_engine_create(path.c_str());
        EXPECT_TRUE(e != nullptr);
        prezent_engine_destroy(e);
    };
    reopen();
    const std::string fresh = row_counts(path);
    EXPECT_EQ(raw_scalar(path, "SELECT (SELECT COUNT(*) FROM items) + (SELECT COUNT(*) FROM slides) + (SELECT COUNT(*) FROM schedule_items) "
                               "+ (SELECT COUNT(*) FROM bible_verses) + (SELECT COUNT(*) FROM props) + (SELECT COUNT(*) FROM macros)"), "0");

    // Each of them comes back when it is missing (and nothing else is added while doing so).
    sqlite3* c = nullptr;
    EXPECT_EQ(sqlite3_open(path.c_str(), &c), SQLITE_OK);
    int restored = 0;
    for (const char* table : {"libraries", "schedules", "themes", "screens", "audience_looks", "look_screen_rules", "timers", "stage_layouts", "audio_buses"}) {
        const int rows = std::atoi(raw_scalar(path, (std::string("SELECT COUNT(*) FROM ") + table).c_str()).c_str());
        EXPECT_TRUE(rows > 0);
        for (int row = 0; row < rows; ++row) {
            const std::string remove = std::string("DELETE FROM ") + table + " WHERE rowid = (SELECT rowid FROM " + table +
                                       " ORDER BY rowid LIMIT 1 OFFSET " + std::to_string(row) + ");";
            EXPECT_TRUE(raw_exec(c, remove.c_str()));
            EXPECT_TRUE(row_counts(path) != fresh);
            reopen();
            EXPECT_EQ(row_counts(path), fresh);
            ++restored;
        }
    }
    EXPECT_EQ(restored, 27);

    // What the operator made of them stays as it is: nothing is reset, renamed back or doubled.
    EXPECT_TRUE(raw_exec(c,
        "UPDATE themes SET name = 'Ours', font_size_ratio = 0.09 WHERE id = 'theme_fullscreen';"
        "UPDATE timers SET name = 'Pre-roll', duration_seconds = 900 WHERE id = 'timer_countdown';"
        "UPDATE screens SET name = 'Chapel', width = 1280, height = 720 WHERE id = 'screen_main';"
        "UPDATE audience_looks SET is_active = (id = 'look_sermon');"
        "UPDATE look_screen_rules SET layers_mask = 8 WHERE look_id = 'look_clean';"
        "UPDATE audio_buses SET gain_db = -6.0, muted = 1 WHERE id = 'bus_stage';"
        "UPDATE libraries SET id = 'lib_ours' WHERE id = 'lib_worship';"
        "UPDATE schedules SET id = 'sched_ours', name = 'Easter' WHERE id = 'sched_sunday';"));
    sqlite3_close(c);
    const char* const customised =
        "SELECT (SELECT name || font_size_ratio FROM themes WHERE id = 'theme_fullscreen') || (SELECT name || duration_seconds FROM timers WHERE id = 'timer_countdown')"
        " || (SELECT name || width || height FROM screens WHERE id = 'screen_main') || (SELECT group_concat(id || is_active) FROM audience_looks)"
        " || (SELECT group_concat(layers_mask) FROM look_screen_rules) || (SELECT gain_db || muted FROM audio_buses WHERE id = 'bus_stage')"
        " || (SELECT group_concat(id) FROM libraries) || (SELECT group_concat(id || name) FROM schedules)";
    const std::string made_ours = raw_scalar(path, customised);
    reopen();
    EXPECT_EQ(raw_scalar(path, customised), made_ours);
    EXPECT_EQ(row_counts(path), fresh);

    // A library full of content opens, and re-seeds, without a single row added or removed.
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    prezent_engine_destroy(e);
    const std::string seeded = row_counts(path);
    EXPECT_TRUE(seeded != fresh);
    reopen();
    EXPECT_EQ(row_counts(path), seeded);
    e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    prezent_engine_destroy(e);
    EXPECT_EQ(row_counts(path), seeded);
}

// A library opened for the first time: an empty schedule, the starter content and the full
// public-domain hymnal; an existing library is left exactly as it is.
void test_new_library_starts_empty_with_the_hymnal(const std::string& path) {
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    int32_t hymns = -1;
    const auto t0 = std::chrono::steady_clock::now();
    EXPECT_EQ(prezent_seed_new_library(e, &hymns), PREZENT_OK);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  new library seeded with %d hymns in %lld ms (%s)\n", hymns, static_cast<long long>(ms), path.c_str());
    EXPECT_TRUE(hymns >= 250);
    EXPECT_EQ(prezent_get_schedule_item_count(e), 0);  // nothing scheduled
    PrezentMacroSummary macros[8]{};
    EXPECT_EQ(prezent_list_macros(e, macros, 8), 4);   // the starter content is there
    char reference[128]{}, text[256]{};
    EXPECT_EQ(prezent_lookup_scripture_text(e, "BSB", "Psalm 23:1", reference, sizeof(reference), text, sizeof(text)), PREZENT_OK);
    EXPECT_TRUE(library_hits(e, "wretch") >= 1);          // Amazing Grace, full text
    EXPECT_TRUE(library_hits(e, "Bethlehem") >= 3);       // and the carols
    EXPECT_EQ(library_hits(e, "Coffee"), 0);              // none of the sample service
    PrezentRenderSnapshot shown{};
    EXPECT_EQ(prezent_get_render_snapshot(e, &shown), PREZENT_OK);
    EXPECT_EQ(std::string(shown.preview_item_id), std::string());

    // Every launch calls it: the second time adds nothing, even after the operator empties a library.
    EXPECT_EQ(prezent_seed_new_library(e, &hymns), PREZENT_OK);
    EXPECT_EQ(hymns, 0);
    // The hymnal button adds nothing that is already there.
    EXPECT_EQ(prezent_seed_public_domain_hymnal(e, &hymns), PREZENT_OK);
    EXPECT_EQ(hymns, 0);
    prezent_engine_destroy(e);

    // A library that already had the demo data keeps its schedule and gets no hymns added.
    const std::string old = db_path("demo_then_new.sqlite3");
    PrezentEngine* d = prezent_engine_create(old.c_str());
    EXPECT_TRUE(d != nullptr);
    if (!d) return;
    EXPECT_EQ(prezent_seed_demo_data(d), PREZENT_OK);
    const int32_t scheduled = prezent_get_schedule_item_count(d);
    EXPECT_TRUE(scheduled > 0);
    EXPECT_EQ(prezent_seed_new_library(d, &hymns), PREZENT_OK);
    EXPECT_EQ(hymns, 0);
    EXPECT_EQ(prezent_get_schedule_item_count(d), scheduled);
    EXPECT_EQ(library_hits(d, "wretch"), 1);
    prezent_engine_destroy(d);
}

// The demo data on a new library is what it always was: one of everything it lists.
void test_demo_data_is_unchanged_by_the_essential_rows() {
    const std::string path = db_path("seeded.sqlite3");
    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    prezent_engine_destroy(e);
    EXPECT_EQ(raw_scalar(path,
        "SELECT (SELECT COUNT(*) FROM libraries) || ' ' || (SELECT COUNT(*) FROM items) || ' ' || (SELECT COUNT(*) FROM slides)"
        " || ' ' || (SELECT COUNT(*) FROM schedules) || ' ' || (SELECT COUNT(*) FROM schedule_items) || ' ' || (SELECT COUNT(*) FROM bibles)"
        " || ' ' || (SELECT COUNT(*) FROM bible_verses) || ' ' || (SELECT COUNT(*) FROM bible_verses_fts) || ' ' || (SELECT COUNT(*) FROM themes)"
        " || ' ' || (SELECT COUNT(*) FROM screens) || ' ' || (SELECT COUNT(*) FROM audience_looks) || ' ' || (SELECT COUNT(*) FROM look_screen_rules)"
        " || ' ' || (SELECT COUNT(*) FROM timers) || ' ' || (SELECT COUNT(*) FROM stage_layouts) || ' ' || (SELECT COUNT(*) FROM audio_buses)"
        " || ' ' || (SELECT COUNT(*) FROM props) || ' ' || (SELECT COUNT(*) FROM macros) || ' ' || (SELECT COUNT(*) FROM macro_actions)"),
        "3 3 6 1 3 2 94 94 3 3 3 9 2 1 3 2 4 12");
    EXPECT_EQ(raw_scalar(path, "SELECT group_concat(item_id) FROM (SELECT item_id FROM schedule_items ORDER BY sort_order)"),
              "item_welcome,item_amazing_grace,item_be_thou_my_vision");

    // A translation imported before the demo data keeps its id and its text; the sample verses
    // are filed under it rather than under a second 'BSB'.
    const std::string own = db_path("seeded_after_import.sqlite3");
    e = prezent_engine_create(own.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    PrezentBibleImportResult imported{};
    const std::string usfm = write_usfm("own_bsb.usfm", 1, "ourtext");
    EXPECT_EQ(prezent_import_bible_file(e, usfm.c_str(), "BSB", "Our BSB", &imported), PREZENT_OK);
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
    char reference[128]{}, text[512]{};
    EXPECT_EQ(prezent_lookup_scripture_text(e, "BSB", "Genesis 1:1", reference, sizeof(reference), text, sizeof(text)), PREZENT_OK);
    EXPECT_TRUE(contains(text, "ourtext"));
    EXPECT_EQ(prezent_lookup_scripture_text(e, "BSB", "John 3:16", reference, sizeof(reference), text, sizeof(text)), PREZENT_OK);
    EXPECT_TRUE(contains(text, "so loved the world"));
    prezent_engine_destroy(e);
    EXPECT_EQ(raw_scalar(own, "SELECT COUNT(*) FROM bibles WHERE abbreviation = 'BSB'"), "1");
    EXPECT_EQ(raw_scalar(own, "SELECT COUNT(*) FROM bible_verses WHERE bible_id NOT IN (SELECT id FROM bibles)"), "0");
    EXPECT_EQ(raw_scalar(own, "SELECT (SELECT COUNT(*) FROM bible_verses) - (SELECT COUNT(*) FROM bible_verses_fts)"), "0");
}

void test_empty_path_rejected_and_aux_state_and_prop_clear_persist() {
    // NULL / empty paths must never silently degrade into a throw-away ':memory:' database.
    EXPECT_TRUE(prezent_engine_create(nullptr) == nullptr);
    EXPECT_EQ(prezent_get_last_create_error_code(), PREZENT_CREATE_ERR_IO);
    EXPECT_TRUE(prezent_engine_create("") == nullptr);
    EXPECT_EQ(prezent_get_last_create_error_code(), PREZENT_CREATE_ERR_IO);

    // Oversized bitmap API requests are rejected cleanly without integer overflow.
    uint8_t tiny[16]{};
    EXPECT_EQ(prezent_decklink_split_alpha_key_fill(tiny, 65536, 65536, true, tiny, sizeof(tiny), tiny, sizeof(tiny)),
              PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_decklink_split_alpha_key_fill(tiny, 9000, 1, true, tiny, sizeof(tiny), tiny, sizeof(tiny)),
              PREZENT_ERR_INVALID_ARG);

    const std::string path = db_path("aux_and_props.sqlite3");
    {
        PrezentEngine* e = prezent_engine_create(path.c_str());
        EXPECT_TRUE(e != nullptr);
        if (!e) return;
        EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);
        EXPECT_EQ(prezent_render_slide_bitmap(e, "Hi", "", 65536, 65536, tiny, sizeof(tiny), nullptr, nullptr),
                  PREZENT_ERR_INVALID_ARG);

        // Auxiliary live settings must survive a clean restart.
        EXPECT_EQ(prezent_set_stage_message(e, "Sound check at 9:30"), PREZENT_OK);
        EXPECT_EQ(prezent_set_live_captions_enabled(e, true), PREZENT_OK);
        EXPECT_EQ(prezent_set_transition_duration_ms(e, 450), PREZENT_OK);
        EXPECT_EQ(prezent_set_locale(e, "es"), PREZENT_OK);

        // Create and activate a prop, then lock the DB and clear props: the cached prop state
        // must stay cleared instead of resurrecting stale SQLite rows on render/flush.
        char prop_id[64]{};
        EXPECT_EQ(prezent_create_prop(e, "Banner", "LIVE", "bottom_left", prop_id, sizeof(prop_id)), PREZENT_OK);
        EXPECT_EQ(prezent_set_prop_active(e, prop_id, true), PREZENT_OK);
        PrezentRenderSnapshot snap{};
        EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
        EXPECT_TRUE(contains(snap.active_props_text, "LIVE"));

        sqlite3* locker = nullptr;
        EXPECT_EQ(sqlite3_open(path.c_str(), &locker), SQLITE_OK);
        EXPECT_EQ(sqlite3_exec(locker, "BEGIN IMMEDIATE; CREATE TABLE IF NOT EXISTS prop_lock (x);", nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_EQ(prezent_clear_layers(e, PREZENT_LAYER_PROPS), PREZENT_OK);
        EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
        EXPECT_EQ(std::string(snap.active_props_text), "");
        EXPECT_EQ(sqlite3_exec(locker, "ROLLBACK;", nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(locker);

        prezent_engine_destroy(e);
    }

    {
        PrezentEngine* e = prezent_engine_create(path.c_str());
        EXPECT_TRUE(e != nullptr);
        if (!e) return;
        EXPECT_EQ(prezent_get_transition_duration_ms(e), 450u);
        PrezentProductionStatus prod{};
        EXPECT_EQ(prezent_get_production_status(e, &prod), PREZENT_OK);
        EXPECT_EQ(prod.live_captions_enabled, 1);
        EXPECT_EQ(std::string(prod.active_locale), "es");
        PrezentStageSnapshot stage{};
        EXPECT_EQ(prezent_get_stage_snapshot(e, &stage), PREZENT_OK);
        EXPECT_EQ(std::string(stage.stage_message), "Sound check at 9:30");
        PrezentRenderSnapshot snap{};
        EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
        EXPECT_EQ(std::string(snap.active_props_text), "");
        prezent_engine_destroy(e);
    }
}

void test_full_config_backup_inspect_and_live_restore() {
    const std::string path = db_path("backup_restore.sqlite3");
    const std::string backup_file = db_path("booth_full.pztbackup");
    const std::string bogus_file = db_path("not_a_backup.pztbackup");
    const std::string prefs_json = R"({"appearance":"low_light","lowLightDim":0.52,"keepAwake":true})";

    PrezentEngine* e = prezent_engine_create(path.c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);

    // Customize full booth configuration: song, schedule, screen warp, transition, workspace mode, stage message.
    char song_id[64]{};
    EXPECT_EQ(prezent_create_song_from_text(e, "Backup Anthem", "Test Author", "Line one\nLine two", song_id, sizeof(song_id)), PREZENT_OK);
    EXPECT_EQ(prezent_add_item_to_schedule(e, song_id, 0), PREZENT_OK);
    EXPECT_EQ(prezent_set_workspace_mode(e, PREZENT_WORKSPACE_CLASSIC), PREZENT_OK);
    EXPECT_EQ(prezent_set_transition_duration_ms(e, 640), PREZENT_OK);
    EXPECT_EQ(prezent_set_stage_message(e, "Communion after chorus"), PREZENT_OK);

    PrezentScreenWarpConfig warp{};
    EXPECT_EQ(prezent_get_screen_warp(e, "screen_main", &warp), PREZENT_OK);
    warp.tl_x = 0.08f;
    warp.tr_y = 0.04f;
    warp.blend_left = 0.18f;
    warp.blend_gamma = 2.6f;
    warp.led_crop_w = 0.5f;
    EXPECT_EQ(prezent_set_screen_warp(e, &warp), PREZENT_OK);

    const int32_t expected_sched_count = prezent_get_schedule_item_count(e);
    EXPECT_TRUE(expected_sched_count >= 4);

    // 1. Create single-file full configuration backup.
    PrezentBackupResult bres{};
    EXPECT_EQ(prezent_create_backup(e, backup_file.c_str(), prefs_json.c_str(), false, &bres), PREZENT_OK);
    EXPECT_EQ(bres.ok, 1);
    EXPECT_TRUE(bres.total_bytes > 0);
    EXPECT_TRUE(bres.items_count >= 4);
    EXPECT_TRUE(bres.screens_count >= 3);
    EXPECT_TRUE(std::string(bres.created_at).size() >= 19);

    // 2. Inspect backup without touching the live engine.
    PrezentBackupResult inspect{};
    EXPECT_EQ(prezent_inspect_backup(backup_file.c_str(), &inspect), PREZENT_OK);
    EXPECT_EQ(inspect.ok, 1);
    EXPECT_EQ(inspect.items_count, bres.items_count);
    EXPECT_EQ(inspect.screens_count, bres.screens_count);

    // 3. Mutate the live engine drastically.
    EXPECT_EQ(prezent_clear_schedule(e), PREZENT_OK);
    EXPECT_EQ(prezent_get_schedule_item_count(e), 0);
    EXPECT_EQ(prezent_reset_screen_warp(e, "screen_main"), PREZENT_OK);
    EXPECT_EQ(prezent_set_workspace_mode(e, PREZENT_WORKSPACE_STUDIO), PREZENT_OK);
    EXPECT_EQ(prezent_set_transition_duration_ms(e, 100), PREZENT_OK);
    EXPECT_EQ(prezent_set_stage_message(e, "Changed"), PREZENT_OK);

    // 4. Refusing an invalid backup must leave the live engine untouched.
    {
        std::ofstream bad(bogus_file, std::ios::binary);
        bad << "this is not a backup archive";
    }
    PrezentBackupResult bad_res{};
    EXPECT_TRUE(prezent_restore_backup(e, bogus_file.c_str(), nullptr, nullptr, 0, &bad_res) != PREZENT_OK);
    EXPECT_EQ(bad_res.ok, 0);
    EXPECT_EQ(prezent_get_schedule_item_count(e), 0);
    EXPECT_EQ(prezent_get_transition_duration_ms(e), 100u);

    // 5. Live atomic restore brings everything + UI preferences back immediately without restart.
    char restored_prefs[1024]{};
    PrezentBackupResult rres{};
    EXPECT_EQ(prezent_restore_backup(e, backup_file.c_str(), nullptr, restored_prefs, sizeof(restored_prefs), &rres), PREZENT_OK);
    EXPECT_EQ(rres.ok, 1);
    EXPECT_EQ(std::string(restored_prefs), prefs_json);
    EXPECT_EQ(prezent_get_schedule_item_count(e), expected_sched_count);
    EXPECT_EQ(prezent_get_workspace_mode(e), PREZENT_WORKSPACE_CLASSIC);
    EXPECT_EQ(prezent_get_transition_duration_ms(e), 640u);

    PrezentScreenWarpConfig restored_warp{};
    EXPECT_EQ(prezent_get_screen_warp(e, "screen_main", &restored_warp), PREZENT_OK);
    EXPECT_TRUE(std::abs(restored_warp.tl_x - 0.08f) < 0.001f);
    EXPECT_TRUE(std::abs(restored_warp.blend_left - 0.18f) < 0.001f);
    EXPECT_TRUE(std::abs(restored_warp.blend_gamma - 2.6f) < 0.001f);
    EXPECT_TRUE(std::abs(restored_warp.led_crop_w - 0.5f) < 0.001f);

    PrezentStageSnapshot stage{};
    EXPECT_EQ(prezent_get_stage_snapshot(e, &stage), PREZENT_OK);
    EXPECT_EQ(std::string(stage.stage_message), "Communion after chorus");
    prezent_engine_destroy(e);

    // 6. Re-opening from disk confirms restored WAL database persisted cleanly.
    PrezentEngine* reopened = prezent_engine_create(path.c_str());
    EXPECT_TRUE(reopened != nullptr);
    if (!reopened) return;
    EXPECT_EQ(prezent_get_schedule_item_count(reopened), expected_sched_count);
    EXPECT_EQ(prezent_get_transition_duration_ms(reopened), 640u);
    PrezentScreenWarpConfig disk_warp{};
    EXPECT_EQ(prezent_get_screen_warp(reopened, "screen_main", &disk_warp), PREZENT_OK);
    EXPECT_TRUE(std::abs(disk_warp.tl_x - 0.08f) < 0.001f);
    prezent_engine_destroy(reopened);
}

void test_schedule_file_save_open_import_and_dedup() {
    const std::string sched_path = db_path("sunday_morning.pztsched");
    const std::string pkg_path = db_path("sunday_bundle.pztpkg");

    PrezentEngine* e = prezent_engine_create(":memory:");
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    EXPECT_EQ(prezent_seed_demo_data(e), PREZENT_OK);

    char custom_id[64]{};
    EXPECT_EQ(prezent_create_song_from_text(e, "Living Hope", "Phil Wickham", "How great the chasm\n\nHallelujah praise the One", custom_id, sizeof(custom_id)), PREZENT_OK);
    EXPECT_EQ(prezent_add_item_to_schedule(e, custom_id, -1), PREZENT_OK);
    const int32_t orig_sched = prezent_get_schedule_item_count(e);
    EXPECT_EQ(orig_sched, 4);

    PrezentLibraryItemSummary lib_buf[64]{};
    const int32_t lib_before = prezent_search_library_items(e, "", lib_buf, 64);

    // 1. Save lightweight .pztsched schedule file.
    PrezentScheduleFileResult sres{};
    EXPECT_EQ(prezent_save_schedule_file(e, sched_path.c_str(), "Easter Morning", false, &sres), PREZENT_OK);
    EXPECT_EQ(sres.ok, 1);
    EXPECT_EQ(sres.items_count, orig_sched);
    EXPECT_TRUE(sres.slides_count >= 6);
    EXPECT_EQ(std::string(sres.schedule_name), "Easter Morning");

    // 2. Clear schedule, then Open (replace) from .pztsched — must restore exact items without duplicating library songs!
    EXPECT_EQ(prezent_clear_schedule(e), PREZENT_OK);
    EXPECT_EQ(prezent_get_schedule_item_count(e), 0);

    PrezentScheduleFileResult open_res{};
    EXPECT_EQ(prezent_load_schedule_file(e, sched_path.c_str(), nullptr, true, &open_res), PREZENT_OK);
    EXPECT_EQ(open_res.ok, 1);
    EXPECT_EQ(open_res.replaced_existing, 1);
    EXPECT_EQ(open_res.items_count, orig_sched);
    EXPECT_EQ(prezent_get_schedule_item_count(e), orig_sched);
    EXPECT_EQ(prezent_search_library_items(e, "", lib_buf, 64), lib_before);

    // 3. Import (append) adds all items without replacing existing entries.
    PrezentScheduleFileResult imp_res{};
    EXPECT_EQ(prezent_load_schedule_file(e, sched_path.c_str(), nullptr, false, &imp_res), PREZENT_OK);
    EXPECT_EQ(imp_res.ok, 1);
    EXPECT_EQ(imp_res.replaced_existing, 0);
    EXPECT_EQ(prezent_get_schedule_item_count(e), orig_sched * 2);

    // 4. Open .pztsched into a completely fresh empty library — imports items automatically!
    PrezentEngine* clean = prezent_engine_create(":memory:");
    EXPECT_TRUE(clean != nullptr);
    if (clean) {
        EXPECT_EQ(prezent_get_schedule_item_count(clean), 0);
        PrezentScheduleFileResult fresh_res{};
        EXPECT_EQ(prezent_load_schedule_file(clean, sched_path.c_str(), nullptr, true, &fresh_res), PREZENT_OK);
        EXPECT_EQ(fresh_res.ok, 1);
        EXPECT_EQ(fresh_res.items_count, orig_sched);
        EXPECT_EQ(prezent_get_schedule_item_count(clean), orig_sched);
        prezent_engine_destroy(clean);
    }

    // 5. Save & Open portable .pztpkg schedule bundle through the same unified schedule file API.
    EXPECT_EQ(prezent_clear_schedule(e), PREZENT_OK);
    EXPECT_EQ(prezent_load_schedule_file(e, sched_path.c_str(), nullptr, true, &open_res), PREZENT_OK);
    PrezentScheduleFileResult pkg_save{};
    EXPECT_EQ(prezent_save_schedule_file(e, pkg_path.c_str(), "Sunday Bundle", false, &pkg_save), PREZENT_OK);
    EXPECT_EQ(pkg_save.ok, 1);
    EXPECT_EQ(pkg_save.items_count, orig_sched);

    PrezentScheduleFileResult pkg_load{};
    EXPECT_EQ(prezent_load_schedule_file(e, pkg_path.c_str(), nullptr, true, &pkg_load), PREZENT_OK);
    EXPECT_EQ(pkg_load.ok, 1);
    EXPECT_EQ(pkg_load.replaced_existing, 1);
    EXPECT_EQ(prezent_get_schedule_item_count(e), orig_sched);

    prezent_engine_destroy(e);
}

} // namespace

int main() {
    EXPECT_EQ(prezent_abi_version(), static_cast<uint32_t>(PREZENT_ABI_VERSION));

    std::error_code ec;
#ifdef _WIN32
    const std::string unique = "prezent_test_persistence";
#else
    const std::string unique = "prezent_test_persistence_" + std::to_string(::getpid());
#endif
    g_dir = fs::temp_directory_path() / unique;
    fs::remove_all(g_dir, ec);
    fs::create_directories(g_dir);

    test_live_actions_never_wait_for_a_foreign_write_lock();
    test_storage_failures_are_not_reported_as_bad_input();
    test_deferred_ccli_usage_keeps_the_day_it_was_shown();
    test_deferred_writes_are_flushed_when_the_engine_is_destroyed();
    test_av_delays_persist_per_output();
    test_second_engine_on_the_same_library_fails_fast();
    test_open_failures_are_explained_and_quarantine_keeps_the_evidence();
    test_create_error_codes_classify_every_failure();
    test_crash_journal_restores_everything_on_screen();
    test_v2_library_upgrades_in_place_without_losing_data();
    test_missing_tables_are_recreated();
    test_schema_reference_dump_is_current();
    test_failed_bulk_writes_roll_back_completely();
    test_search_handles_non_ascii_and_follows_slide_edits();
    test_search_finds_ccli_numbers();
    test_fixed_buffers_cut_on_code_point_boundaries();
    test_caller_structs_are_bounded_and_validated();
    test_timer_values_from_the_library_cannot_overflow();
    test_recording_and_stream_flags_advance_the_revision();
    test_incremental_verse_upsert_replaces_its_index_row();
    test_slide_cache_follows_every_kind_of_write();
    test_live_clock_and_timer_tokens_advance_the_revision();
    test_media_is_stored_next_to_the_library();
    test_oversized_text_bodies_are_rejected();
    test_every_slide_change_reaches_plugins();
    test_bible_import_does_not_hold_up_the_operator();
    test_failed_bible_import_keeps_the_previous_translation();
    test_interrupted_bible_import_is_cleaned_up_at_the_next_open();
    test_large_incremental_upsert_keeps_the_other_verses();
    test_unseeded_library_is_usable(":memory:");
    test_unseeded_library_is_usable(db_path("unseeded.sqlite3"));
    test_essential_rows_never_touch_an_existing_library();
    test_demo_data_is_unchanged_by_the_essential_rows();
    test_new_library_starts_empty_with_the_hymnal(":memory:");
    test_new_library_starts_empty_with_the_hymnal(db_path("new_library.sqlite3"));
    test_empty_path_rejected_and_aux_state_and_prop_clear_persist();
    test_full_config_backup_inspect_and_live_restore();
    test_schedule_file_save_open_import_and_dedup();

    fs::remove_all(g_dir, ec);
    return PREZENT_TEST_MAIN_RESULT();
}

// Replacement allocation functions for this test executable only: the one way to make the core
// throw on demand (std::bad_alloc) without adding a test hook to the shipped library.
void* operator new(std::size_t size) {
    if (g_fail_next_allocation) {
        g_fail_next_allocation = false;
        throw std::bad_alloc();
    }
    if (void* p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
