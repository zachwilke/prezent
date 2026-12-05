#include "db/database.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <thread>
#include <unordered_set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace prezent::db {

namespace {

// Schema version 2: the shape every released build created. Every statement is idempotent so the
// same script also recreates tables that have gone missing. Later versions are separate steps in
// Database::init_schema(); schemas/schema.sql is a generated dump of the result, not an input.
constexpr const char* kBaselineSchemaSql = R"SQL(
CREATE TABLE IF NOT EXISTS workspace_settings (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS libraries (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    kind TEXT NOT NULL DEFAULT 'songs',
    sort_order INTEGER NOT NULL DEFAULT 0,
    created_at TEXT NOT NULL DEFAULT (datetime('now'))
);

CREATE TABLE IF NOT EXISTS items (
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

CREATE TABLE IF NOT EXISTS slides (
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

CREATE VIRTUAL TABLE IF NOT EXISTS items_fts USING fts5(
    item_id UNINDEXED,
    title,
    author,
    lyrics,
    tokenize = 'unicode61'
);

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
    entry_kind TEXT NOT NULL DEFAULT 'item',
    display_title TEXT NOT NULL,
    payload_json TEXT NOT NULL DEFAULT '{}',
    sort_order INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS bibles (
    id TEXT PRIMARY KEY,
    abbreviation TEXT NOT NULL UNIQUE,
    name TEXT NOT NULL,
    language TEXT NOT NULL DEFAULT 'en',
    license TEXT NOT NULL DEFAULT 'Public Domain',
    copyright_notice TEXT NOT NULL DEFAULT ''
);

CREATE TABLE IF NOT EXISTS bible_verses (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    bible_id TEXT NOT NULL REFERENCES bibles(id) ON DELETE CASCADE,
    book_num INTEGER NOT NULL,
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

CREATE TABLE IF NOT EXISTS live_state_journal (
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

CREATE TABLE IF NOT EXISTS themes (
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

CREATE TABLE IF NOT EXISTS screens (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    role TEXT NOT NULL DEFAULT 'audience',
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
    layers_mask INTEGER NOT NULL DEFAULT 255,
    override_theme_id TEXT NOT NULL DEFAULT '',
    PRIMARY KEY (look_id, screen_id)
);

CREATE TABLE IF NOT EXISTS timers (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    kind TEXT NOT NULL DEFAULT 'countdown',
    duration_seconds INTEGER NOT NULL DEFAULT 300,
    allow_overrun INTEGER NOT NULL DEFAULT 1
);

CREATE TABLE IF NOT EXISTS props (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    text_content TEXT NOT NULL DEFAULT '',
    position TEXT NOT NULL DEFAULT 'bottom_left',
    bg_color TEXT NOT NULL DEFAULT '#0F172AE6',
    text_color TEXT NOT NULL DEFAULT '#F8FAFC',
    is_active INTEGER NOT NULL DEFAULT 0,
    source_origin TEXT NOT NULL DEFAULT 'prezent'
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
    action_kind TEXT NOT NULL,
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
    channel_start INTEGER NOT NULL DEFAULT 1,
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
)SQL";

// Every table the code queries. One missing table used to make each query touching it fail
// silently for the whole session.
constexpr const char* kRequiredTables[] = {
    "workspace_settings", "libraries", "items", "slides", "items_fts", "schedules", "schedule_items",
    "bibles", "bible_verses", "bible_verses_fts", "live_state_journal", "themes", "screens",
    "audience_looks", "look_screen_rules", "timers", "props", "stage_layouts", "macros",
    "macro_actions", "slide_actions", "audio_buses", "audio_tracks", "ccli_usage_log",
    "ecosystem_settings", "screen_warps", "app_settings", "song_arrangements",
    "media_watch_folders", "media_library_items",
};

// items_fts row(s) rebuilt from the base tables. Scripture schedule entries are not library items
// and have never been indexed.
constexpr const char* kItemsFtsInsertSql =
    "INSERT INTO items_fts (item_id, title, author, lyrics) "
    "SELECT i.id, i.title, i.author, COALESCE((SELECT GROUP_CONCAT(plain_text, ' ') FROM "
    "  (SELECT plain_text FROM slides WHERE item_id = i.id ORDER BY sort_order ASC)), '') "
    "FROM items i WHERE i.kind != 'scripture'";

// Rows the engine and the UIs look up by fixed id, and without which nothing can be added to a
// library: default schedule, song / scripture libraries, themes, screens, looks, timers, stage
// layout, audio buses. Structure only: sample songs, verses, props and macros are seed_demo_data().
// kEssentialRowsPresentSql must name every row inserted here (it lets an open stay read-only).
constexpr const char* kEssentialRowsSql = R"SQL(
INSERT INTO libraries (id, name, kind, sort_order)
    SELECT 'lib_worship', 'Worship Songs', 'songs', 0
    WHERE NOT EXISTS (SELECT 1 FROM libraries WHERE id = 'lib_worship' OR LOWER(name) = 'worship songs');
INSERT OR IGNORE INTO libraries (id, name, kind, sort_order) VALUES
    ('lib_scripture', 'Scripture Readings', 'presentations', 1);

INSERT INTO schedules (id, name, folder_path, service_date)
    SELECT 'sched_sunday', 'Sunday Morning Service', '2026', '2026-12-06'
    WHERE NOT EXISTS (SELECT 1 FROM schedules);

INSERT OR IGNORE INTO themes (id, name, layout_style, font_size_ratio, text_color, scrim_color, transparent_bg, draw_shadow, box_x, box_y, box_w, box_h) VALUES
    ('theme_fullscreen', 'Sanctuary Full-Screen', 'fullscreen', 0.062, '#F8FAFC', '#00000000', 0, 1, 0.09, 0.12, 0.82, 0.76),
    ('theme_lower_third', 'Livestream Lower-Third (Alpha Key)', 'lower_third', 0.042, '#F8FAFC', '#0B0D12DC', 1, 1, 0.06, 0.76, 0.88, 0.20),
    ('theme_scripture', 'Scripture Editorial', 'scripture', 0.052, '#F8FAFC', '#0B0D1280', 0, 1, 0.10, 0.14, 0.80, 0.72);

INSERT OR IGNORE INTO screens (id, name, role, display_index, width, height, sort_order) VALUES
    ('screen_main', 'Main Sanctuary', 'audience', -1, 1920, 1080, 0),
    ('screen_livestream', 'Livestream Lower-Third', 'livestream', -1, 1920, 1080, 1),
    ('screen_lobby', 'Lobby Announcements', 'lobby', -1, 1920, 1080, 2);

INSERT OR IGNORE INTO audience_looks (id, name, is_active) VALUES
    ('look_worship', 'Worship (Full + Stream Lower-Third)', 1),
    ('look_sermon', 'Sermon (Full-Screen Everywhere)', 0),
    ('look_clean', 'Clean Lyrics (No Background Media)', 0);

-- Layer bitmasks: ScreenColor(1) VideoIn(2) Media(4) Slide(8) Announce(16) Props(32) Messages(64) Mask(128)
INSERT OR IGNORE INTO look_screen_rules (look_id, screen_id, layers_mask, override_theme_id) VALUES
    ('look_worship', 'screen_main', 239, 'theme_fullscreen'),
    ('look_worship', 'screen_livestream', 104, 'theme_lower_third'),
    ('look_worship', 'screen_lobby', 49, 'theme_fullscreen'),
    ('look_sermon', 'screen_main', 239, 'theme_fullscreen'),
    ('look_sermon', 'screen_livestream', 239, 'theme_fullscreen'),
    ('look_sermon', 'screen_lobby', 49, 'theme_fullscreen'),
    ('look_clean', 'screen_main', 233, 'theme_fullscreen'),
    ('look_clean', 'screen_livestream', 104, 'theme_lower_third'),
    ('look_clean', 'screen_lobby', 49, 'theme_fullscreen');

INSERT OR IGNORE INTO timers (id, name, kind, duration_seconds, allow_overrun) VALUES
    ('timer_countdown', 'Service Countdown', 'countdown', 300, 1),
    ('timer_sermon', 'Sermon Timer', 'elapsed', 0, 1);

INSERT OR IGNORE INTO stage_layouts (id, name, show_current_slide, show_next_slide, show_notes, show_clock, show_timer, show_stage_message, is_active) VALUES
    ('stage_worship', 'Worship & Band Confidence', 1, 1, 1, 1, 1, 1, 1);

INSERT OR IGNORE INTO audio_buses (id, name, channel_start, channel_count, gain_db, muted) VALUES
    ('bus_foh', 'FOH Main L/R (Ch 1-2)', 1, 2, 0.0, 0),
    ('bus_stream', 'Livestream Mix-Minus (Ch 3-4)', 3, 2, 0.0, 0),
    ('bus_stage', 'Stage / In-Ears Guide (Ch 5-6)', 5, 2, -3.0, 0);
)SQL";

constexpr const char* kEssentialRowsPresentSql =
    "SELECT EXISTS (SELECT 1 FROM libraries WHERE id = 'lib_worship' OR LOWER(name) = 'worship songs')"
    " AND EXISTS (SELECT 1 FROM libraries WHERE id = 'lib_scripture')"
    " AND EXISTS (SELECT 1 FROM schedules)"
    " AND (SELECT COUNT(*) FROM themes WHERE id IN ('theme_fullscreen', 'theme_lower_third', 'theme_scripture')) = 3"
    " AND (SELECT COUNT(*) FROM screens WHERE id IN ('screen_main', 'screen_livestream', 'screen_lobby')) = 3"
    " AND (SELECT COUNT(*) FROM audience_looks WHERE id IN ('look_worship', 'look_sermon', 'look_clean')) = 3"
    " AND (SELECT COUNT(*) FROM look_screen_rules WHERE look_id IN ('look_worship', 'look_sermon', 'look_clean')"
    "      AND screen_id IN ('screen_main', 'screen_livestream', 'screen_lobby')) = 9"
    " AND (SELECT COUNT(*) FROM timers WHERE id IN ('timer_countdown', 'timer_sermon')) = 2"
    " AND EXISTS (SELECT 1 FROM stage_layouts WHERE id = 'stage_worship')"
    " AND (SELECT COUNT(*) FROM audio_buses WHERE id IN ('bus_foh', 'bus_stream', 'bus_stage')) = 3;";

// Startup may wait for another connection (nothing is on screen yet). Once the show is running no
// write may wait for another program: every write happens under the engine mutex, so a wait
// freezes the render path (see Database::on_busy() for the one bounded exception).
constexpr int kStartupBusyTimeoutMs = 3000;

// store_bible_verses_detached(): how much one of its transactions writes (each stays well under
// a millisecond), how long a write on the library connection waits for one, and how long the
// import itself waits for the write lock.
constexpr int kDetachedTxnVerses = 128;
constexpr auto kDetachedTxnBudget = std::chrono::microseconds(500);
constexpr const char* kDetachedMergeStepSql = "INSERT INTO bible_verses_fts(bible_verses_fts, rank) VALUES('merge', 32);";
constexpr const char* kFtsAutomergeOffSql = "INSERT INTO bible_verses_fts(bible_verses_fts, rank) VALUES('automerge', 0);";
constexpr const char* kFtsAutomergeOnSql = "INSERT INTO bible_verses_fts(bible_verses_fts, rank) VALUES('automerge', 4);";  // FTS5's default
constexpr auto kMaxWaitForDetachedTxn = std::chrono::milliseconds(2);
constexpr auto kDetachedLockTimeout = std::chrono::seconds(10);
constexpr int kWalCheckpointFrames = 1000;  // SQLite's own default for wal_autocheckpoint

// Durability settings of every connection to a library; the reasons are in Database::open().
#ifdef __APPLE__
#define PREZENT_SQLITE_SYNCHRONOUS "FULL"
#else
#define PREZENT_SQLITE_SYNCHRONOUS "NORMAL"
#endif
constexpr const char* kDurabilityPragmas =
    "PRAGMA synchronous=" PREZENT_SQLITE_SYNCHRONOUS ";"
    "PRAGMA checkpoint_fullfsync=ON;"
    "PRAGMA temp_store=MEMORY;"
    "PRAGMA mmap_size=0;";
#undef PREZENT_SQLITE_SYNCHRONOUS

std::filesystem::path utf8_path(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

// Which recovery a failed open should offer, from the SQLite result code that stopped it.
PrezentCreateError classify_sqlite_failure(int rc) {
    switch (rc & 0xff) {
        case SQLITE_NOTADB:
        case SQLITE_CORRUPT:
            return PREZENT_CREATE_ERR_CORRUPT;
        case SQLITE_READONLY:
        case SQLITE_PERM:
            return PREZENT_CREATE_ERR_READ_ONLY;
        default:
            return PREZENT_CREATE_ERR_IO;
    }
}

// Takes the exclusive advisory lock on "<canonical_parent>/<filename>.lock". Returns -1 with
// `error` and `code` set when another process holds it or the lock file cannot be created. The
// lock dies with the process, so a crash never leaves the library locked.
intptr_t lock_library(const std::string& db_path, std::string& error, PrezentCreateError& code) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path raw_fs = utf8_path(db_path);
    if (fs::is_directory(raw_fs, ec)) {
        error = "cannot open library '" + db_path + "': path is a directory";
        code = PREZENT_CREATE_ERR_IO;
        return -1;
    }
    // Canonicalize the parent directory so symlinks to the same library file resolve to the same lock.
    fs::path abs_fs = fs::absolute(raw_fs, ec);
    if (!ec && abs_fs.has_parent_path()) {
        std::error_code can_ec;
        fs::path can_parent = fs::weakly_canonical(abs_fs.parent_path(), can_ec);
        if (!can_ec && !can_parent.empty()) abs_fs = can_parent / abs_fs.filename();
    }
    const auto u8_abs = abs_fs.u8string();
    const std::string canonical_db = u8_abs.empty() ? db_path : std::string(u8_abs.begin(), u8_abs.end());
    const std::string lock_path = canonical_db + ".lock";
    const std::string held = "library '" + db_path + "' is already open in another running copy of Prezent";
#ifdef _WIN32
    const HANDLE h = CreateFileW(utf8_path(lock_path).c_str(), GENERIC_READ | GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD os_error = GetLastError();
        error = "cannot create lock file '" + lock_path + "' (Windows error " + std::to_string(os_error) +
                "); the library folder must be writable";
        code = (os_error == ERROR_ACCESS_DENIED || os_error == ERROR_WRITE_PROTECT) ? PREZENT_CREATE_ERR_READ_ONLY
                                                                                    : PREZENT_CREATE_ERR_IO;
        return -1;
    }
    // Only "someone else holds it" refuses the open (see the POSIX branch). A lock request that
    // cannot be granted immediately fails with ERROR_LOCK_VIOLATION, or ERROR_IO_PENDING on a
    // handle the filesystem treats as asynchronous.
    OVERLAPPED ov{};
    if (!LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &ov)) {
        const DWORD os_error = GetLastError();
        if (os_error == ERROR_LOCK_VIOLATION || os_error == ERROR_IO_PENDING) {
            error = held;
            code = PREZENT_CREATE_ERR_ALREADY_OPEN;
            CloseHandle(h);
            return -1;
        }
    }
    return reinterpret_cast<intptr_t>(h);
#else
    const int fd = ::open(lock_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) {
        const int os_error = errno;
        error = "cannot create lock file '" + lock_path + "': " + std::strerror(os_error) +
                "; the library folder must be writable";
        code = (os_error == EACCES || os_error == EPERM || os_error == EROFS) ? PREZENT_CREATE_ERR_READ_ONLY
                                                                             : PREZENT_CREATE_ERR_IO;
        return -1;
    }
    // Only "someone else holds it" refuses the open: a filesystem without flock support must not
    // lock the operator out of their own library. Retry EINTR so signals never drop the lock check.
    int flock_rc = 0;
    do {
        flock_rc = ::flock(fd, LOCK_EX | LOCK_NB);
    } while (flock_rc != 0 && errno == EINTR);
    if (flock_rc != 0 && (errno == EWOULDBLOCK || errno == EAGAIN)) {
        error = held;
        code = PREZENT_CREATE_ERR_ALREADY_OPEN;
        ::close(fd);
        return -1;
    }
    return fd;
#endif
}

void unlock_library(intptr_t handle) {
#ifdef _WIN32
    CloseHandle(reinterpret_cast<HANDLE>(handle));
#else
    ::close(static_cast<int>(handle));
#endif
}

// `limit * 2` overflowed (undefined behaviour) for limits above INT32_MAX / 2.
int32_t doubled_limit(int32_t limit) {
    return limit > std::numeric_limits<int32_t>::max() / 2 ? std::numeric_limits<int32_t>::max() : limit * 2;
}

std::string make_uid(const char* prefix) {
    static std::atomic<uint64_t> counter{1};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::string(prefix) + "_" + std::to_string(now) + "_" + std::to_string(counter.fetch_add(1));
}

std::string col_text(sqlite3_stmt* stmt, int idx) {
    const unsigned char* txt = sqlite3_column_text(stmt, idx);
    return txt ? reinterpret_cast<const char*>(txt) : std::string{};
}

bool is_unicode_separator_cp(uint32_t cp) {
    // Common non-ASCII punctuation / spaces that unicode61 treats as separators:
    // U+00A0..U+00BF (NBSP, ©, «, », ·, etc.), U+2000..U+206F (en/em dash, smart quotes, bullet, ellipsis),
    // U+3000..U+303F (CJK punctuation), U+FE50..U+FE6F, U+FF00..U+FF0F / FF1A..FF20 / FF3B..FF40 / FF5B..FF65.
    if (cp >= 0x00A0u && cp <= 0x00BFu) return true;
    if (cp >= 0x2000u && cp <= 0x206Fu) return true;
    if (cp >= 0x3000u && cp <= 0x303Fu) return true;
    if (cp >= 0xFE50u && cp <= 0xFE6Fu) return true;
    return false;
}

std::string sanitize_fts_query(std::string_view raw) {
    std::string out;
    std::string token;
    auto flush = [&]() {
        if (!token.empty()) {
            if (!out.empty()) out += " ";
            out += "\"" + token + "\"*";
            token.clear();
        }
    };
    for (size_t i = 0; i < raw.size();) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c < 0x80) {
            if (std::isalnum(c)) token.push_back(static_cast<char>(c));
            else flush();
            ++i;
            continue;
        }
        // Decode UTF-8 sequence so Unicode letters ("Señor", "Großer", CJK) stay intact while
        // Unicode punctuation (em-dash, smart quotes, bullets, copyright) cleanly splits tokens.
        auto is_cont = [&](size_t idx) {
            return (static_cast<unsigned char>(raw[idx]) & 0xC0u) == 0x80u;
        };
        size_t len = 1;
        uint32_t cp = 0;
        if ((c & 0xE0u) == 0xC0u && i + 1 < raw.size() && is_cont(i + 1)) {
            len = 2;
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(raw[i + 1]) & 0x3Fu);
        } else if ((c & 0xF0u) == 0xE0u && i + 2 < raw.size() && is_cont(i + 1) && is_cont(i + 2)) {
            len = 3;
            cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(raw[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(raw[i + 2]) & 0x3Fu);
        } else if ((c & 0xF8u) == 0xF0u && i + 3 < raw.size() && is_cont(i + 1) && is_cont(i + 2) && is_cont(i + 3)) {
            len = 4;
            cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(raw[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(raw[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(raw[i + 3]) & 0x3Fu);
        } else {
            flush();
            ++i;
            continue;
        }
        if (is_unicode_separator_cp(cp)) {
            flush();
        } else {
            token.append(raw.data() + i, len);
        }
        i += len;
    }
    flush();
    return out;
}

} // namespace

Database::~Database() {
    close();
}

// Rolls the transaction back on every exit path that does not reach a successful commit().
class Database::Transaction {
public:
    explicit Transaction(Database& db) : db_(db), open_(db.exec_sql("BEGIN IMMEDIATE;")) {}
    ~Transaction() {
        // SQLite has already rolled back by itself after some errors (disk full, I/O error).
        if (open_ && sqlite3_get_autocommit(db_.db_) == 0) {
            sqlite3_exec(db_.db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        }
    }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;

    explicit operator bool() const { return open_; }
    bool commit() {
        if (!open_) return false;
        open_ = false;  // exec_sql rolls a failed COMMIT back itself
        return db_.exec_sql("COMMIT;");
    }

private:
    Database& db_;
    bool open_;
};

bool Database::open(const std::string& path) {
    close();
    open_error_.clear();
    open_error_code_ = PREZENT_CREATE_OK;
    failed_writes_ = 0;
    last_write_failed_ = false;
    last_error_.clear();
    last_error_rc_ = 0;
    slides_generation_ = 0;
    detached_txn_not_waited_for_ = 0;
    detached_.wal_frames_checkpointed.store(0, std::memory_order_relaxed);
    detached_.wal_frames_pending.store(0, std::memory_order_relaxed);
    detached_.cancel_requested.store(false, std::memory_order_relaxed);
    detached_.automerge_restore_needed.store(false, std::memory_order_relaxed);
    if (path.empty()) {
        return fail_open(PREZENT_CREATE_ERR_IO,
                         "cannot open library: path is empty (pass ':memory:' for a throw-away library)");
    }
    in_memory_ = (path == ":memory:");
    path_ = path;
    if (!in_memory_) {
        std::error_code ec;
        const auto folder = std::filesystem::absolute(utf8_path(path), ec).parent_path();
        if (!std::filesystem::is_directory(folder, ec)) {
            return fail_open(PREZENT_CREATE_ERR_IO, "cannot open library '" + path + "': its folder does not exist");
        }
        // Two running copies on one library overwrite each other's crash journal and block each
        // other's writes. The second one must fail fast and say why.
        PrezentCreateError lock_code = PREZENT_CREATE_ERR_IO;
        instance_lock_ = lock_library(path, open_error_, lock_code);
        if (instance_lock_ == -1) {
            open_error_code_ = lock_code;
            return false;
        }
        // Refuse non-SQLite files BEFORE sqlite3_open_v2 so SQLite 3.54.1+ cannot delete or alter
        // any adjacent -wal/-shm sidecar evidence prior to prezent_quarantine_database().
        const auto db_fs_path = utf8_path(path);
        std::error_code sz_ec;
        if (std::filesystem::is_regular_file(db_fs_path, sz_ec) && !sz_ec) {
            const auto sz = std::filesystem::file_size(db_fs_path, sz_ec);
            if (!sz_ec && sz > 0) {
                std::ifstream probe(db_fs_path, std::ios::binary);
                if (probe.is_open()) {
                    static constexpr char kSqliteMagic[16] = "SQLite format 3";
                    char hdr[16]{};
                    probe.read(hdr, sizeof(hdr));
                    if (probe.gcount() < 16 || std::memcmp(hdr, kSqliteMagic, 16) != 0) {
                        return fail_open(PREZENT_CREATE_ERR_CORRUPT,
                                         "cannot use '" + path_ + "' as a Prezent library: file is not a database");
                    }
                }
            }
        }
    }
    const int rc = sqlite3_open_v2(
        path_.c_str(),
        &db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
        nullptr);
    if (rc != SQLITE_OK) {
        return fail_open(classify_sqlite_failure(rc),
                         "cannot open library '" + path_ + "': " + (db_ ? sqlite3_errmsg(db_) : sqlite3_errstr(rc)));
    }
    // SQLite silently falls back to a read-only handle; a show run on it would save nothing.
    if (sqlite3_db_readonly(db_, "main") == 1) {
        return fail_open(PREZENT_CREATE_ERR_READ_ONLY,
                         "library '" + path_ + "' is read-only (check the file's permissions); nothing could be saved");
    }
    sqlite3_busy_timeout(db_, kStartupBusyTimeoutMs);
    // Verify WAL mode actually took effect on on-disk libraries (SQLite returns the active journal
    // mode row; on read-only/network filesystems it can silently stay in "delete").
    {
        sqlite3_stmt* jm = nullptr;
        const int jm_rc = sqlite3_prepare_v2(db_, "PRAGMA journal_mode=WAL;", -1, &jm, nullptr);
        if (jm_rc != SQLITE_OK) {
            std::string message = "cannot use '" + path_ + "' as a Prezent library: " + sqlite3_errmsg(db_);
            return fail_open(classify_sqlite_failure(jm_rc), std::move(message));
        }
        std::string mode;
        const int step_rc = sqlite3_step(jm);
        if (step_rc == SQLITE_ROW) mode = col_text(jm, 0);
        sqlite3_finalize(jm);
        if (step_rc != SQLITE_ROW && step_rc != SQLITE_DONE) {
            std::string message = "cannot use '" + path_ + "' as a Prezent library: " + sqlite3_errmsg(db_);
            return fail_open(classify_sqlite_failure(step_rc), std::move(message));
        }
        if (!in_memory_ && mode != "wal" && mode != "WAL") {
            return fail_open(PREZENT_CREATE_ERR_IO,
                             "library '" + path_ + "' could not enable WAL journal mode (SQLite reported '" + mode + "')");
        }
    }
    char* err = nullptr;
    const std::string pragmas = std::string(kDurabilityPragmas) +
                                "PRAGMA cache_size=-16000;"
                                "PRAGMA foreign_keys=ON;";
    const int pragma_rc = sqlite3_exec(db_, pragmas.c_str(), nullptr, nullptr, &err);
    if (pragma_rc != SQLITE_OK) {
        std::string message = "cannot use '" + path_ + "' as a Prezent library: " + (err ? err : sqlite3_errmsg(db_));
        sqlite3_free(err);
        return fail_open(classify_sqlite_failure(pragma_rc), std::move(message));
    }
    // Catch damaged B-tree pages on startup before the show begins (sub-millisecond on typical
    // church libraries; returns a single row "ok" on healthy databases).
    if (!in_memory_) {
        sqlite3_stmt* qc = nullptr;
        const int qc_rc = sqlite3_prepare_v2(db_, "PRAGMA quick_check(1);", -1, &qc, nullptr);
        if (qc_rc != SQLITE_OK) {
            return fail_open(classify_sqlite_failure(qc_rc),
                             "cannot verify library '" + path_ + "': " + sqlite3_errmsg(db_));
        }
        std::string qc_res;
        const int qc_step = sqlite3_step(qc);
        if (qc_step == SQLITE_ROW) qc_res = col_text(qc, 0);
        sqlite3_finalize(qc);
        if (qc_step != SQLITE_ROW) {
            return fail_open(classify_sqlite_failure(qc_step),
                             "cannot verify library '" + path_ + "': " + sqlite3_errmsg(db_));
        }
        if (qc_res != "ok") {
            return fail_open(PREZENT_CREATE_ERR_CORRUPT,
                             "library '" + path_ + "' failed integrity check: " + qc_res);
        }
    }
    // A writable file is not the whole story: in a folder that cannot be written SQLite cannot
    // create the -wal/-shm files, so reads work and every write of the session would be lost.
    // (A write lock held by someone else is not a reason to refuse or to wait: that passes.)
    sqlite3_busy_timeout(db_, 0);
    const int probe_rc = in_memory_ ? SQLITE_OK : sqlite3_exec(db_, "BEGIN IMMEDIATE; ROLLBACK;", nullptr, nullptr, nullptr);
    sqlite3_busy_timeout(db_, kStartupBusyTimeoutMs);
    const int probe_primary = probe_rc & 0xff;
    if (probe_primary == SQLITE_READONLY || probe_primary == SQLITE_CANTOPEN) {
        return fail_open(PREZENT_CREATE_ERR_READ_ONLY,
                         "library '" + path_ + "' cannot be written (check the permissions of its folder): " +
                             sqlite3_errmsg(db_));
    }
    if (probe_primary == SQLITE_FULL || probe_primary == SQLITE_IOERR || probe_primary == SQLITE_CORRUPT || probe_primary == SQLITE_NOTADB) {
        return fail_open(classify_sqlite_failure(probe_rc),
                         "library '" + path_ + "' failed writeability probe: " + sqlite3_errmsg(db_));
    }
    if (!init_schema()) {
        close();
        return false;
    }
    finish_interrupted_bible_import();
    if (!ensure_essential_rows()) {
        return fail_open(classify_sqlite_failure(last_error_rc_),
                         "library '" + path_ + "' has no default schedule, screens or themes and they could not be created: " + last_error_);
    }
    sqlite3_busy_handler(db_, &Database::on_busy, this);
    sqlite3_wal_hook(db_, &Database::on_wal_commit, this);
    return true;
}

// Records why open() failed and releases everything it had acquired.
bool Database::fail_open(PrezentCreateError code, std::string message) {
    open_error_ = std::move(message);
    open_error_code_ = code;
    close();
    return false;
}

void Database::close() {
    if (db_) {
        sqlite3_close_v2(db_);
        db_ = nullptr;
    }
    if (instance_lock_ != -1) {
        unlock_library(instance_lock_);
        instance_lock_ = -1;
    }
}

bool Database::is_read_only() const {
    return db_ && sqlite3_db_readonly(db_, "main") == 1;
}

bool Database::quarantine(const std::string& path, std::string* out_new_path, std::string* out_error) {
    namespace fs = std::filesystem;
    const auto fail = [&](std::string message) {
        if (out_error) *out_error = std::move(message);
        return false;
    };
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(utf8_path(path), ec)) return fail("'" + path + "' is not a file");
    // Never pull a library out from under a running engine.
    std::string lock_error;
    PrezentCreateError lock_code = PREZENT_CREATE_ERR_IO;
    const intptr_t lock = lock_library(path, lock_error, lock_code);
    if (lock == -1) return fail(lock_error);

    const std::time_t now = std::time(nullptr);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char stamp[32]{};
    std::strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", &utc);
    // The -wal/-shm/-journal sidecars must travel with the file: a stale WAL or rollback journal
    // left behind would be replayed into the fresh library created at the old path.
    const char* const suffixes[] = {"", "-wal", "-shm", "-journal"};
    const auto target_collides = [&](const std::string& base) {
        for (const char* suf : suffixes) {
            std::error_code ex_ec;
            if (fs::exists(utf8_path(base + suf), ex_ec)) return true;
        }
        return false;
    };
    std::string target = path + ".corrupt-" + stamp;
    // rename() replaces an existing file: never overwrite an earlier quarantine or sidecar from the same second.
    for (int n = 2; target_collides(target); ++n) {
        target = path + ".corrupt-" + stamp + "-" + std::to_string(n);
    }

    size_t moved = 0;
    ec.clear();
    for (; moved < 4; ++moved) {
        const fs::path from = utf8_path(path + suffixes[moved]);
        std::error_code exists_ec;
        if (!fs::exists(from, exists_ec)) continue;
        fs::rename(from, utf8_path(target + suffixes[moved]), ec);
        if (ec) break;
    }
    if (ec) {
        const std::string reason = ec.message();
        for (size_t i = 0; i < moved; ++i) {  // put back what was already moved
            std::error_code undo_ec;
            fs::rename(utf8_path(target + suffixes[i]), utf8_path(path + suffixes[i]), undo_ec);
        }
        unlock_library(lock);
        return fail("cannot move '" + path + suffixes[moved] + "' aside: " + reason);
    }
    unlock_library(lock);
    if (out_new_path) *out_new_path = target;
    return true;
}

void Database::note_write_result(int rc) {
    if (rc == SQLITE_OK || rc == SQLITE_DONE) {
        last_write_failed_ = false;
        return;
    }
    // Rejected input (duplicate key, dangling reference, oversized value) says nothing about
    // whether the library can still be saved.
    const int primary = rc & 0xff;
    if (primary == SQLITE_CONSTRAINT || primary == SQLITE_TOOBIG) return;
    ++failed_writes_;
    last_write_failed_ = true;
    last_error_ = sqlite3_errmsg(db_);
    last_error_rc_ = rc;
}

void Database::note_external_write_error(int rc, std::string message) {
    const int primary = rc & 0xff;
    if (rc == SQLITE_OK || rc == SQLITE_DONE || primary == SQLITE_CONSTRAINT || primary == SQLITE_TOOBIG) return;
    ++failed_writes_;
    last_write_failed_ = true;
    last_error_ = std::move(message);
    last_error_rc_ = rc;
}

bool Database::prepare_write(const char* sql, sqlite3_stmt** out) {
    if (!db_) return false;
    const int rc = sqlite3_prepare_v2(db_, sql, -1, out, nullptr);
    if (rc != SQLITE_OK) {
        note_write_result(rc);
        return false;
    }
    return true;
}

bool Database::step_done(sqlite3_stmt* stmt) {
    const int rc = sqlite3_step(stmt);
    note_write_result(rc);
    return rc == SQLITE_DONE;
}

bool Database::can_write_now() {
    if (!db_ || sqlite3_exec(db_, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
    sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
    return true;
}

void Database::set_busy_timeout_ms(int32_t ms) {
    if (db_) sqlite3_busy_timeout(db_, ms);
}

// SQLite calls this when a write on the library connection finds the write lock taken. Another
// program holding it is never waited for (the caller holds the engine mutex). Our own detached
// Bible import holds it for one short transaction at a time, and waiting for that one, briefly,
// is what lets an edit made during an import succeed instead of failing with SQLITE_BUSY.
int Database::on_busy(void* self, int attempts) {
    Database& db = *static_cast<Database*>(self);
    if (!db.detached_.active || attempts >= 3) return 0;
    const uint64_t txn = db.detached_.txn_seq;
    if (txn == db.detached_txn_not_waited_for_) return 0;  // a slow one costs the live path one wait, not one per write
    if (db.detached_.txn_mu.try_lock_for(kMaxWaitForDetachedTxn)) {
        db.detached_.txn_mu.unlock();
        return 1;
    }
    db.detached_txn_not_waited_for_ = txn;
    return 0;
}

// Never checkpoint synchronously inside the commit hook (it runs under ShowEngine::mu_ on live
// slide changes and calls F_FULLFSYNC on macOS). Record the WAL size here and let ShowEngine's
// background retry thread run SQLITE_CHECKPOINT_PASSIVE on a separate connection outside mu_.
int Database::on_wal_commit(void* self, sqlite3*, const char*, int wal_frames) {
    DetachedWriteState& shared = static_cast<Database*>(self)->detached_;
    if (shared.active.load(std::memory_order_relaxed)) return SQLITE_OK;
    if (wal_frames < shared.wal_frames_checkpointed.load(std::memory_order_relaxed)) {
        shared.wal_frames_checkpointed.store(0, std::memory_order_relaxed);
    }
    shared.wal_frames_pending.store(wal_frames, std::memory_order_relaxed);
    return SQLITE_OK;
}

bool Database::needs_wal_checkpoint() const {
    if (in_memory_ || path_.empty() || detached_.active.load(std::memory_order_relaxed)) return false;
    const int pending = detached_.wal_frames_pending.load(std::memory_order_relaxed);
    const int ckpt = detached_.wal_frames_checkpointed.load(std::memory_order_relaxed);
    return pending >= kWalCheckpointFrames && (pending - ckpt) >= kWalCheckpointFrames;
}

bool Database::checkpoint_wal_detached() {
    if (!needs_wal_checkpoint()) return true;
    sqlite3* ckpt_db = nullptr;
    int rc = sqlite3_open_v2(path_.c_str(), &ckpt_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOMUTEX, nullptr);
    if (rc != SQLITE_OK || !ckpt_db) {
        if (ckpt_db) sqlite3_close(ckpt_db);
        return false;
    }
    sqlite3_busy_timeout(ckpt_db, 0);
    sqlite3_exec(ckpt_db, "PRAGMA checkpoint_fullfsync=ON;", nullptr, nullptr, nullptr);
    int log_frames = 0;
    int ckpt_frames = 0;
    rc = sqlite3_wal_checkpoint_v2(ckpt_db, nullptr, SQLITE_CHECKPOINT_PASSIVE, &log_frames, &ckpt_frames);
    sqlite3_close(ckpt_db);
    if (rc != SQLITE_OK) return false;
    detached_.wal_frames_checkpointed.store(std::max(0, ckpt_frames), std::memory_order_relaxed);
    if (log_frames <= ckpt_frames) {
        detached_.wal_frames_pending.store(std::max(0, ckpt_frames), std::memory_order_relaxed);
        return true;
    }
    // A reader pinned older frames; keep pending updated so the caller backs off and retries later.
    detached_.wal_frames_pending.store(log_frames, std::memory_order_relaxed);
    return false;
}

bool Database::restore_fts_automerge_if_needed() {
    if (!detached_.automerge_restore_needed.load(std::memory_order_acquire)) return true;
    if (!db_) return false;
    if (exec_sql(kFtsAutomergeOnSql)) {
        detached_.automerge_restore_needed.store(false, std::memory_order_release);
        return true;
    }
    return false;
}

uint64_t Database::slides_epoch() const {
    uint64_t foreign_commits = 0;
    sqlite3_stmt* st = nullptr;
    if (db_ && sqlite3_prepare_v2(db_, "PRAGMA data_version;", -1, &st, nullptr) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW) {
        foreign_commits = static_cast<uint64_t>(sqlite3_column_int64(st, 0));
    }
    sqlite3_finalize(st);
    return foreign_commits + slides_generation_;  // both only ever increase
}

bool Database::exec_sql(const char* sql) {
    if (!db_) return false;
    const bool was_autocommit = sqlite3_get_autocommit(db_) != 0;
    const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, nullptr);
    // Record the reason before the rollback below replaces the connection's error message.
    // (Success is not recorded here: a BEGIN or ROLLBACK that works proves nothing was saved.)
    if (rc != SQLITE_OK) note_write_result(rc);
    // sqlite3_exec stops at the first failing statement. If this script opened a transaction
    // (BEGIN ... COMMIT) or was a COMMIT that failed, the connection is left inside a transaction
    // that nothing will ever commit: every later write would appear to succeed and then vanish
    // when the app exits. Always leave the connection in autocommit mode on failure.
    if (rc != SQLITE_OK && sqlite3_get_autocommit(db_) == 0 &&
        (was_autocommit || std::strncmp(sql, "COMMIT", 6) == 0)) {
        sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    return rc == SQLITE_OK;
}

bool Database::add_column_if_missing(const char* table, const char* column, const char* declaration) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT 1 FROM pragma_table_info(?1) WHERE name = ?2;", -1, &st, nullptr) != SQLITE_OK) {
        note_write_result(sqlite3_errcode(db_));
        return false;
    }
    sqlite3_bind_text(st, 1, table, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, column, -1, SQLITE_STATIC);
    const bool present = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    if (present) return true;
    const std::string sql = std::string("ALTER TABLE ") + table + " ADD COLUMN " + column + " " + declaration + ";";
    return exec_sql(sql.c_str());
}

bool Database::apply_schema_v2() {
    // Phase 0 databases predate live_state_journal.active_media_path.
    return exec_sql(kBaselineSchemaSql) &&
           add_column_if_missing("live_state_journal", "active_media_path", "TEXT NOT NULL DEFAULT ''");
}

// Idempotent part of version 3, shared by the migration and by the missing-table repair.
bool Database::ensure_v3_objects() {
    // app_settings used to be created lazily by get_setting()/set_setting().
    return exec_sql("CREATE TABLE IF NOT EXISTS app_settings (key TEXT PRIMARY KEY, value TEXT NOT NULL);") &&
           add_column_if_missing("live_state_journal", "announcement_text", "TEXT NOT NULL DEFAULT ''") &&
           add_column_if_missing("live_state_journal", "active_message_text", "TEXT NOT NULL DEFAULT ''") &&
           add_column_if_missing("live_state_journal", "message_expires_at_ms", "INTEGER NOT NULL DEFAULT 0") &&
           add_column_if_missing("live_state_journal", "mask_enabled", "INTEGER NOT NULL DEFAULT 0") &&
           add_column_if_missing("live_state_journal", "live_video_input_enabled", "INTEGER NOT NULL DEFAULT 0") &&
           add_column_if_missing("live_state_journal", "timers_state", "TEXT NOT NULL DEFAULT ''");
}

// Both FTS indexes are derived data. bible_verses_fts rows carry rowid == bible_verses.id so a
// verse's index row can be replaced without scanning the whole index.
bool Database::rebuild_search_indexes() {
    const std::string sql = std::string(
        "DROP TABLE IF EXISTS bible_verses_fts;"
        "CREATE VIRTUAL TABLE bible_verses_fts USING fts5("
        "    bible_id UNINDEXED, book_num UNINDEXED, chapter UNINDEXED, verse UNINDEXED, text, tokenize = 'unicode61');"
        "INSERT INTO bible_verses_fts (rowid, bible_id, book_num, chapter, verse, text) "
        "    SELECT id, bible_id, book_num, chapter, verse, text FROM bible_verses;"
        "DROP TABLE IF EXISTS items_fts;"
        "CREATE VIRTUAL TABLE items_fts USING fts5(item_id UNINDEXED, title, author, lyrics, tokenize = 'unicode61');") +
        kItemsFtsInsertSql + ";";
    return exec_sql(sql.c_str());
}

bool Database::apply_schema_v3() {
    // schema_migrations was written and never read; PRAGMA user_version is the only version record.
    // Rebuilding the indexes aligns verse rowids and drops lyrics left stale by old slide edits.
    return ensure_v3_objects() && exec_sql("DROP TABLE IF EXISTS schema_migrations;") && rebuild_search_indexes();
}

// Idempotent part of version 4: rich visual theme designer columns + non-destructive song arrangements.
bool Database::ensure_v4_objects() {
    const char* kArrangementsSql = R"SQL(
CREATE TABLE IF NOT EXISTS song_arrangements (
    id TEXT PRIMARY KEY,
    item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    group_sequence_json TEXT NOT NULL DEFAULT '[]',
    is_default INTEGER NOT NULL DEFAULT 0,
    sort_order INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX IF NOT EXISTS idx_song_arrangements_item
    ON song_arrangements(item_id, sort_order);
)SQL";
    return exec_sql(kArrangementsSql) &&
           add_column_if_missing("schedule_items", "arrangement_id", "TEXT NOT NULL DEFAULT ''") &&
           add_column_if_missing("themes", "font_family", "TEXT NOT NULL DEFAULT 'System Sans'") &&
           add_column_if_missing("themes", "font_weight", "INTEGER NOT NULL DEFAULT 700") &&
           add_column_if_missing("themes", "text_align", "TEXT NOT NULL DEFAULT 'center'") &&
           add_column_if_missing("themes", "vertical_align", "TEXT NOT NULL DEFAULT 'middle'") &&
           add_column_if_missing("themes", "line_spacing_ratio", "REAL NOT NULL DEFAULT 1.28") &&
           add_column_if_missing("themes", "box_x", "REAL NOT NULL DEFAULT 0.09") &&
           add_column_if_missing("themes", "box_y", "REAL NOT NULL DEFAULT 0.12") &&
           add_column_if_missing("themes", "box_w", "REAL NOT NULL DEFAULT 0.82") &&
           add_column_if_missing("themes", "box_h", "REAL NOT NULL DEFAULT 0.76") &&
           add_column_if_missing("themes", "outline_color", "TEXT NOT NULL DEFAULT '#000000'") &&
           add_column_if_missing("themes", "outline_width", "REAL NOT NULL DEFAULT 0.0") &&
           add_column_if_missing("themes", "shadow_color", "TEXT NOT NULL DEFAULT '#000000B8'") &&
           add_column_if_missing("themes", "shadow_offset_x", "REAL NOT NULL DEFAULT 3.0") &&
           add_column_if_missing("themes", "shadow_offset_y", "REAL NOT NULL DEFAULT 4.0") &&
           add_column_if_missing("themes", "background_color", "TEXT NOT NULL DEFAULT '#0B0D12'") &&
           add_column_if_missing("themes", "background_media_path", "TEXT NOT NULL DEFAULT ''") &&
           add_column_if_missing("themes", "uppercase", "INTEGER NOT NULL DEFAULT 0");
}

bool Database::apply_schema_v4() {
    if (!ensure_v4_objects()) return false;
    // Give built-in Lower-Third and Scripture themes crisp default bounding boxes when upgrading from v3.
    exec_sql(
        "UPDATE themes SET box_x = 0.06, box_y = 0.76, box_w = 0.88, box_h = 0.20, scrim_color = '#0B0D12DC' "
        "WHERE id = 'theme_lower_third' AND box_y < 0.5;");
    exec_sql(
        "UPDATE themes SET box_x = 0.10, box_y = 0.14, box_w = 0.80, box_h = 0.72 "
        "WHERE id = 'theme_scripture' AND box_x < 0.095;");
    return true;
}

// Idempotent part of version 5: Media Watch Folders, Smart Media Library, Custom Stage Layout JSON & Bilingual Theme Styling.
bool Database::ensure_v5_objects() {
    const char* kMediaWatchSql = R"SQL(
CREATE TABLE IF NOT EXISTS media_watch_folders (
    id TEXT PRIMARY KEY,
    folder_path TEXT NOT NULL UNIQUE,
    label TEXT NOT NULL DEFAULT '',
    default_tag TEXT NOT NULL DEFAULT 'Motion',
    enabled INTEGER NOT NULL DEFAULT 1,
    created_at TEXT NOT NULL DEFAULT (datetime('now'))
);
CREATE TABLE IF NOT EXISTS media_library_items (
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
CREATE INDEX IF NOT EXISTS idx_media_library_folder ON media_library_items(folder_id);
CREATE INDEX IF NOT EXISTS idx_media_library_tag ON media_library_items(tag);
)SQL";
    return exec_sql(kMediaWatchSql) &&
           add_column_if_missing("stage_layouts", "layout_json", "TEXT NOT NULL DEFAULT ''") &&
           add_column_if_missing("themes", "secondary_font_size_ratio", "REAL NOT NULL DEFAULT 0.044") &&
           add_column_if_missing("themes", "secondary_text_color", "TEXT NOT NULL DEFAULT '#67E8F9'");
}

bool Database::apply_schema_v5() {
    return ensure_v5_objects();
}

bool Database::init_schema() {
    int32_t user_version = -1;
    {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db_, "PRAGMA user_version;", -1, &st, nullptr) == SQLITE_OK &&
            sqlite3_step(st) == SQLITE_ROW) {
            user_version = sqlite3_column_int(st, 0);
        }
        sqlite3_finalize(st);
    }
    if (user_version < 0) {
        open_error_code_ = classify_sqlite_failure(sqlite3_errcode(db_));
        open_error_ = "cannot read library '" + path_ + "': " + sqlite3_errmsg(db_);
        return false;
    }
    // A newer build may have changed tables this build writes to; running on it would corrupt
    // the library or silently lose every write.
    if (user_version > kSchemaVersion) {
        open_error_code_ = PREZENT_CREATE_ERR_NEWER_SCHEMA;
        open_error_ = "library '" + path_ + "' was saved by a newer version of Prezent (schema " +
                      std::to_string(user_version) + ", this build supports up to " +
                      std::to_string(kSchemaVersion) + "); update Prezent to open it";
        return false;
    }

    struct Step {
        int32_t version;
        bool (Database::*apply)();
    };
    static constexpr Step kSteps[] = {
        {2, &Database::apply_schema_v2},
        {3, &Database::apply_schema_v3},
        {4, &Database::apply_schema_v4},
        {5, &Database::apply_schema_v5},
    };
    // Each step commits together with its version number: a crash mid-upgrade leaves the library
    // at the previous version, never half-migrated.
    for (const Step& step : kSteps) {
        if (user_version >= step.version) continue;
        const std::string set_version = "PRAGMA user_version = " + std::to_string(step.version) + ";";
        Transaction txn(*this);
        if (!txn || !(this->*step.apply)() || !exec_sql(set_version.c_str()) || !txn.commit()) {
            open_error_code_ = classify_sqlite_failure(last_error_rc_);
            open_error_ = "cannot upgrade library '" + path_ + "' to schema " + std::to_string(step.version) +
                          ": " + last_error_;
            return false;
        }
        user_version = step.version;
    }

    // The version number alone does not prove the tables exist (damaged file, external tool).
    std::string names;
    for (const char* table : kRequiredTables) {
        names += names.empty() ? "'" : ",'";
        names += table;
        names += "'";
    }
    const std::string count_sql = "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name IN (" + names + ");";
    int present = -1;
    {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db_, count_sql.c_str(), -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
            present = sqlite3_column_int(st, 0);
        }
        sqlite3_finalize(st);
    }
    if (present < 0) {
        open_error_code_ = classify_sqlite_failure(sqlite3_errcode(db_));
        open_error_ = "cannot read library '" + path_ + "': " + sqlite3_errmsg(db_);
        return false;
    }
    if (present != static_cast<int>(std::size(kRequiredTables))) {
        Transaction txn(*this);
        if (!txn || !exec_sql(kBaselineSchemaSql) || !ensure_v3_objects() || !ensure_v4_objects() || !ensure_v5_objects() || !rebuild_search_indexes() || !txn.commit()) {
            open_error_code_ = classify_sqlite_failure(last_error_rc_);
            open_error_ = "library '" + path_ + "' is missing tables that could not be recreated: " + last_error_;
            return false;
        }
    }
    ++slides_generation_;
    return true;
}

// Every opened library can have songs created, scheduled and shown without seed_demo_data().
// Adds what is missing and never changes a row that exists.
bool Database::ensure_essential_rows() {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, kEssentialRowsPresentSql, -1, &st, nullptr) != SQLITE_OK) {
        note_write_result(sqlite3_errcode(db_));
        return false;
    }
    const bool present = sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) != 0;
    sqlite3_finalize(st);
    if (present) return true;  // the usual case: no write, so no write lock is needed to open
    Transaction txn(*this);
    return txn && exec_sql(kEssentialRowsSql) && txn.commit();
}

bool Database::seed_demo_data(bool sample_service) {
    if (!db_) return false;

    // Fast-path: on returning launches, avoid write lock & FTS5 index rebuild (< 0.05 ms check)
    bool already_seeded = false;
    bool has_expanded_bsb = false;
    {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(
                db_,
                "SELECT (SELECT COUNT(*) FROM schedules) > 0 "
                "AND (SELECT COUNT(*) FROM themes) > 0 "
                "AND (SELECT COUNT(*) FROM bible_verses) > 0 "
                "AND (SELECT COUNT(*) FROM macros) > 0, "
                "(SELECT COUNT(*) FROM bible_verses WHERE bible_id = (SELECT id FROM bibles WHERE abbreviation = 'BSB')) >= 60;",
                -1, &st, nullptr) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW) {
                already_seeded = (sqlite3_column_int(st, 0) != 0);
                has_expanded_bsb = (sqlite3_column_int(st, 1) != 0);
            }
            sqlite3_finalize(st);
            if (already_seeded && has_expanded_bsb) return true;
        }
    }

    // A translation's verses live under whatever id its `bibles` row holds (an import through
    // store_bible_verses_detached() gives it a new one), so the rows below are filed by
    // abbreviation; their first column only says which translation they belong to.
    auto seed_starter_bsb = [&]() -> bool {
        const char* bsb_sql = R"SQL(
BEGIN IMMEDIATE;
INSERT OR IGNORE INTO bibles (id, abbreviation, name, language, license, copyright_notice) VALUES
    ('bible_bsb', 'BSB', 'Berean Standard Bible', 'en', 'CC0 Public Domain', 'Berean Standard Bible (BSB) — Public Domain (CC0)');

INSERT OR IGNORE INTO bible_verses (bible_id, book_num, chapter, verse, text)
SELECT (SELECT id FROM bibles WHERE abbreviation = 'BSB'), column2, column3, column4, column5 FROM (VALUES
    ('bible_bsb', 1, 1, 1, 'In the beginning God created the heavens and the earth.'),
    ('bible_bsb', 1, 1, 2, 'Now the earth was formless and void, and darkness was over the surface of the deep. And the Spirit of God was hovering over the surface of the waters.'),
    ('bible_bsb', 1, 1, 3, 'And God said, "Let there be light," and there was light.'),
    ('bible_bsb', 1, 1, 27, 'So God created man in His own image; in the image of God He created him; male and female He created them.'),
    ('bible_bsb', 2, 14, 14, 'The LORD will fight for you; you need only to be still.'),
    ('bible_bsb', 4, 6, 24, 'The LORD bless you and keep you;'),
    ('bible_bsb', 4, 6, 25, 'the LORD cause His face to shine upon you and be gracious to you;'),
    ('bible_bsb', 4, 6, 26, 'the LORD lift up His countenance toward you and give you peace.'),
    ('bible_bsb', 6, 1, 9, 'Have I not commanded you to be strong and courageous? Do not be afraid; do not be discouraged, for the LORD your God is with you wherever you go.'),
    ('bible_bsb', 19, 23, 1, 'The LORD is my shepherd; I shall not want.'),
    ('bible_bsb', 19, 23, 2, 'He makes me lie down in green pastures; He leads me beside quiet waters.'),
    ('bible_bsb', 19, 23, 3, 'He restores my soul; He guides me in the paths of righteousness for the sake of His name.'),
    ('bible_bsb', 19, 23, 4, 'Even though I walk through the valley of the shadow of death, I will fear no evil, for You are with me; Your rod and Your staff, they comfort me.'),
    ('bible_bsb', 19, 23, 5, 'You prepare a table before me in the presence of my enemies. You anoint my head with oil; my cup overflows.'),
    ('bible_bsb', 19, 23, 6, 'Surely goodness and mercy will follow me all the days of my life, and I will dwell in the house of the LORD forever.'),
    ('bible_bsb', 19, 27, 1, 'The LORD is my light and my salvation; whom shall I fear? The LORD is the stronghold of my life; of whom shall I be afraid?'),
    ('bible_bsb', 19, 46, 1, 'God is our refuge and strength, an ever-present help in times of trouble.'),
    ('bible_bsb', 19, 46, 10, 'Be still and know that I am God; I will be exalted among the nations, I will be exalted over the earth.'),
    ('bible_bsb', 19, 91, 1, 'He who dwells in the shelter of the Most High will abide in the shadow of the Almighty.'),
    ('bible_bsb', 19, 91, 2, 'I will say to the LORD, "You are my refuge and my fortress, my God, in whom I trust."'),
    ('bible_bsb', 19, 100, 1, 'Make a joyful noise to the LORD, all the earth.'),
    ('bible_bsb', 19, 100, 2, 'Serve the LORD with gladness; come into His presence with joyful songs.'),
    ('bible_bsb', 19, 100, 4, 'Enter His gates with thanksgiving and His courts with praise; give thanks to Him and bless His name.'),
    ('bible_bsb', 19, 100, 5, 'For the LORD is good, and His loving devotion endures forever; His faithfulness continues to all generations.'),
    ('bible_bsb', 19, 118, 24, 'This is the day that the LORD has made; we will rejoice and be glad in it.'),
    ('bible_bsb', 19, 119, 105, 'Your word is a lamp to my feet and a light to my path.'),
    ('bible_bsb', 19, 121, 1, 'I lift up my eyes to the hills. From where does my help come?'),
    ('bible_bsb', 19, 121, 2, 'My help comes from the LORD, the Maker of heaven and earth.'),
    ('bible_bsb', 19, 139, 14, 'I praise You, for I am fearfully and wonderfully made. Marvelous are Your works, and I know this very well.'),
    ('bible_bsb', 20, 3, 5, 'Trust in the LORD with all your heart, and lean not on your own understanding;'),
    ('bible_bsb', 20, 3, 6, 'in all your ways acknowledge Him, and He will make your paths straight.'),
    ('bible_bsb', 23, 9, 6, 'For unto us a child is born, unto us a son is given, and the government will be upon His shoulders. And He will be called Wonderful Counselor, Mighty God, Everlasting Father, Prince of Peace.'),
    ('bible_bsb', 23, 40, 31, 'But those who wait upon the LORD will renew their strength; they will mount up with wings like eagles; they will run and not grow weary, they will walk and not faint.'),
    ('bible_bsb', 23, 41, 10, 'Do not fear, for I am with you; do not be afraid, for I am your God. I will strengthen you; I will surely help you; I will uphold you with My right hand of righteousness.'),
    ('bible_bsb', 23, 53, 5, 'But He was pierced for our transgressions, He was crushed for our iniquities; the punishment that brought us peace was upon Him, and by His stripes we are healed.'),
    ('bible_bsb', 24, 29, 11, 'For I know the plans I have for you, declares the LORD, plans to prosper you and not to harm you, to give you a future and a hope.'),
    ('bible_bsb', 25, 3, 22, 'Because of the loving devotion of the LORD we are not consumed, for His mercies never fail.'),
    ('bible_bsb', 25, 3, 23, 'They are new every morning; great is Your faithfulness!'),
    ('bible_bsb', 40, 5, 14, 'You are the light of the world. A city on a hill cannot be hidden.'),
    ('bible_bsb', 40, 5, 16, 'In the same way, let your light shine before men, that they may see your good deeds and glorify your Father in heaven.'),
    ('bible_bsb', 40, 6, 33, 'But seek first the kingdom of God and His righteousness, and all these things will be added unto you.'),
    ('bible_bsb', 40, 11, 28, 'Come to Me, all you who are weary and burdened, and I will give you rest.'),
    ('bible_bsb', 40, 11, 29, 'Take My yoke upon you and learn from Me; for I am gentle and humble in heart, and you will find rest for your souls.'),
    ('bible_bsb', 40, 28, 19, 'Therefore go and make disciples of all nations, baptizing them in the name of the Father, and of the Son, and of the Holy Spirit,'),
    ('bible_bsb', 40, 28, 20, 'and teaching them to obey all that I have commanded you. And surely I am with you always, even to the end of the age.'),
    ('bible_bsb', 43, 1, 1, 'In the beginning was the Word, and the Word was with God, and the Word was God.'),
    ('bible_bsb', 43, 1, 14, 'The Word became flesh and made His dwelling among us. We have seen His glory, the glory of the one and only Son from the Father, full of grace and truth.'),
    ('bible_bsb', 43, 3, 16, 'For God so loved the world that He gave His one and only Son, that everyone who believes in Him shall not perish but have eternal life.'),
    ('bible_bsb', 43, 3, 17, 'For God did not send His Son into the world to condemn the world, but to save the world through Him.'),
    ('bible_bsb', 43, 10, 10, 'The thief comes only to steal and kill and destroy. I have come that they may have life, and have it in all its fullness.'),
    ('bible_bsb', 43, 14, 6, 'Jesus answered, "I am the way and the truth and the life. No one comes to the Father except through Me."'),
    ('bible_bsb', 43, 14, 27, 'Peace I leave with you; My peace I give to you. I do not give to you as the world gives. Do not let your hearts be troubled; do not be afraid.'),
    ('bible_bsb', 43, 15, 5, 'I am the vine and you are the branches. The one who remains in Me, and I in him, will bear much fruit. Apart from Me you can do nothing.'),
    ('bible_bsb', 44, 1, 8, 'But you will receive power when the Holy Spirit comes upon you, and you will be My witnesses in Jerusalem, and in all Judea and Samaria, and to the ends of the earth.'),
    ('bible_bsb', 45, 3, 23, 'for all have sinned and fall short of the glory of God,'),
    ('bible_bsb', 45, 5, 8, 'But God proves His love for us in this: While we were still sinners, Christ died for us.'),
    ('bible_bsb', 45, 6, 23, 'For the wages of sin is death, but the gift of God is eternal life in Christ Jesus our Lord.'),
    ('bible_bsb', 45, 8, 1, 'Therefore there is now no condemnation for those who are in Christ Jesus.'),
    ('bible_bsb', 45, 8, 28, 'And we know that God works all things together for the good of those who love Him, who are called according to His purpose.'),
    ('bible_bsb', 45, 8, 38, 'For I am convinced that neither death nor life, neither angels nor principalities, neither the present nor the future, nor any powers,'),
    ('bible_bsb', 45, 8, 39, 'neither height nor depth, nor anything else in all creation, will be able to separate us from the love of God that is in Christ Jesus our Lord.'),
    ('bible_bsb', 45, 12, 1, 'Therefore I urge you, brothers, on account of God''s mercy, to offer your bodies as living sacrifices, holy and pleasing to God, which is your spiritual service of worship.'),
    ('bible_bsb', 45, 12, 2, 'Do not be conformed to this world, but be transformed by the renewing of your mind. Then you will be able to test and approve what is the good, pleasing, and perfect will of God.'),
    ('bible_bsb', 46, 10, 13, 'No temptation has seized you except what is common to man. And God is faithful; He will not let you be tempted beyond what you can bear.'),
    ('bible_bsb', 46, 13, 4, 'Love is patient, love is kind. It does not envy, it does not boast, it is not proud.'),
    ('bible_bsb', 46, 13, 5, 'It is not rude, it is not self-seeking, it is not easily angered, it keeps no account of wrongs.'),
    ('bible_bsb', 46, 13, 6, 'Love takes no pleasure in evil, but rejoices in the truth.'),
    ('bible_bsb', 46, 13, 7, 'It bears all things, believes all things, hopes all things, endures all things.'),
    ('bible_bsb', 47, 5, 17, 'Therefore if anyone is in Christ, he is a new creation. The old has passed away. Behold, the new has come!'),
    ('bible_bsb', 47, 12, 9, 'But He said to me, "My grace is sufficient for you, for My power is perfected in weakness."'),
    ('bible_bsb', 48, 2, 20, 'I have been crucified with Christ, and I no longer live, but Christ lives in me. The life I live in the body, I live by faith in the Son of God, who loved me and gave Himself up for me.'),
    ('bible_bsb', 48, 5, 22, 'But the fruit of the Spirit is love, joy, peace, patience, kindness, goodness, faithfulness,'),
    ('bible_bsb', 48, 5, 23, 'gentleness, and self-control. Against such things there is no law.'),
    ('bible_bsb', 49, 2, 8, 'For it is by grace you have been saved through faith, and this not from yourselves; it is the gift of God,'),
    ('bible_bsb', 49, 2, 9, 'not by works, so that no one can boast.'),
    ('bible_bsb', 49, 2, 10, 'For we are God''s workmanship, created in Christ Jesus to do good works, which God prepared in advance as our way of life.'),
    ('bible_bsb', 49, 3, 20, 'Now to Him who is able to do immeasurably more than all we ask or imagine, according to His power that is at work within us,'),
    ('bible_bsb', 50, 4, 6, 'Be anxious for nothing, but in everything, by prayer and petition, with thanksgiving, present your requests to God.'),
    ('bible_bsb', 50, 4, 7, 'And the peace of God, which surpasses all understanding, will guard your hearts and your minds in Christ Jesus.'),
    ('bible_bsb', 50, 4, 8, 'Finally, brothers, whatever is true, whatever is honorable, whatever is right, whatever is pure, whatever is lovely, whatever is admirable—if anything is excellent or praiseworthy—think on these things.'),
    ('bible_bsb', 50, 4, 13, 'I can do all things through Christ who gives me strength.'),
    ('bible_bsb', 50, 4, 19, 'And my God will supply all your needs according to His glorious riches in Christ Jesus.'),
    ('bible_bsb', 51, 3, 23, 'Whatever you do, work at it with your whole being, for the Lord and not for men,'),
    ('bible_bsb', 55, 1, 7, 'For God has not given us a spirit of fear, but of power, love, and self-control.'),
    ('bible_bsb', 58, 4, 12, 'For the word of God is living and active. Sharper than any double-edged sword, it pierces even to dividing soul and spirit, joints and marrow.'),
    ('bible_bsb', 58, 11, 1, 'Now faith is the assurance of what we hope for and the certainty of what we do not see.'),
    ('bible_bsb', 58, 12, 2, 'Let us fix our eyes on Jesus, the author and perfecter of our faith, who for the joy set before Him endured the cross, scorning its shame, and sat down at the right hand of the throne of God.'),
    ('bible_bsb', 59, 1, 5, 'Now if any of you lacks wisdom, he should ask God, who gives generously to all without finding fault, and it will be given to him.'),
    ('bible_bsb', 60, 5, 7, 'Cast all your anxiety on Him, because He cares for you.'),
    ('bible_bsb', 62, 1, 9, 'If we confess our sins, He is faithful and just to forgive us our sins and to cleanse us from all unrighteousness.'),
    ('bible_bsb', 62, 4, 8, 'Whoever does not love does not know God, because God is love.'),
    ('bible_bsb', 62, 4, 19, 'We love because He first loved us.'),
    ('bible_bsb', 66, 21, 4, 'He will wipe away every tear from their eyes, and there will be no more death or mourning or crying or pain, for the former things have passed away.'));

DELETE FROM bible_verses_fts WHERE rowid IN (SELECT id FROM bible_verses WHERE bible_id = (SELECT id FROM bibles WHERE abbreviation = 'BSB'));
INSERT INTO bible_verses_fts (rowid, bible_id, book_num, chapter, verse, text)
    SELECT id, bible_id, book_num, chapter, verse, text FROM bible_verses WHERE bible_id = (SELECT id FROM bibles WHERE abbreviation = 'BSB');
COMMIT;
)SQL";
        return exec_sql(bsb_sql);
    };

    ++slides_generation_;
    if (already_seeded) {
        return seed_starter_bsb();
    }
    if (!ensure_essential_rows()) return false;  // the sample rows below refer to them

    // The sample service: two hymns and a welcome slide in a "Sunday Morning Service" schedule.
    const char* sample_service_sql = R"SQL(
INSERT OR IGNORE INTO libraries (id, name, kind, sort_order) VALUES
    ('lib_worship', 'Worship Songs', 'songs', 0),
    ('lib_scripture', 'Scripture Readings', 'presentations', 1),
    ('lib_sermon', 'Sunday Messages', 'presentations', 2);

INSERT OR IGNORE INTO items (id, library_id, kind, title, author, copyright, ccli_number) VALUES
    ('item_amazing_grace', 'lib_worship', 'song', 'Amazing Grace', 'John Newton', 'Public Domain', '22025'),
    ('item_be_thou_my_vision', 'lib_worship', 'song', 'Be Thou My Vision', 'Eleanor Hull', 'Public Domain', '30639'),
    ('item_welcome', 'lib_sermon', 'presentation', 'Sunday Welcome', 'Media Team', '', '');

INSERT OR IGNORE INTO slides (id, item_id, sort_order, group_label, group_color, plain_text, notes) VALUES
    ('sl_ag_1', 'item_amazing_grace', 0, 'Verse 1', '#4F46E5',
     'Amazing grace, how sweet the sound' || char(10) || 'That saved a wretch like me' || char(10) || 'I once was lost, but now am found' || char(10) || 'Was blind, but now I see',
     'Acoustic guitar + pad intro'),
    ('sl_ag_2', 'item_amazing_grace', 1, 'Verse 2', '#4F46E5',
     '''Twas grace that taught my heart to fear' || char(10) || 'And grace my fears relieved' || char(10) || 'How precious did that grace appear' || char(10) || 'The hour I first believed',
     'Full band enters softly'),
    ('sl_ag_3', 'item_amazing_grace', 2, 'Verse 3', '#0D9488',
     'Through many dangers, toils, and snares' || char(10) || 'I have already come' || char(10) || '''Tis grace hath brought me safe thus far' || char(10) || 'And grace will lead me home',
     'Build on final line'),
    ('sl_btmv_1', 'item_be_thou_my_vision', 0, 'Verse 1', '#4F46E5',
     'Be Thou my Vision, O Lord of my heart' || char(10) || 'Naught be all else to me, save that Thou art' || char(10) || 'Thou my best thought, by day or by night' || char(10) || 'Waking or sleeping, Thy presence my light',
     'Keys solo'),
    ('sl_btmv_2', 'item_be_thou_my_vision', 1, 'Verse 2', '#4F46E5',
     'Be Thou my Wisdom, and Thou my true Word' || char(10) || 'I ever with Thee and Thou with me, Lord' || char(10) || 'Thou my great Father, and I Thy true son' || char(10) || 'Thou in me dwelling, and I with Thee one',
     'Add rhythm section'),
    ('sl_wel_1', 'item_welcome', 0, 'Title', '#7C3AED',
     'Welcome Home' || char(10) || 'Sunday Morning Gathering',
     'Pre-service walk-in slide');

INSERT OR IGNORE INTO schedules (id, name, folder_path, service_date) VALUES
    ('sched_sunday', 'Sunday Morning Service', '2026', '2026-12-06');

INSERT OR IGNORE INTO schedule_items (id, schedule_id, item_id, entry_kind, display_title, sort_order) VALUES
    ('si_1', 'sched_sunday', 'item_welcome', 'item', 'Sunday Welcome', 0),
    ('si_2', 'sched_sunday', 'item_amazing_grace', 'item', 'Amazing Grace', 1),
    ('si_3', 'sched_sunday', 'item_be_thou_my_vision', 'item', 'Be Thou My Vision', 2);

)SQL";
    const char* sample_service_fts_sql = R"SQL(
DELETE FROM items_fts WHERE item_id IN ('item_amazing_grace', 'item_be_thou_my_vision', 'item_welcome');
INSERT INTO items_fts (item_id, title, author, lyrics)
    SELECT i.id, i.title, i.author, COALESCE(GROUP_CONCAT(s.plain_text, ' '), '')
    FROM items i LEFT JOIN slides s ON s.item_id = i.id
    WHERE i.id IN ('item_amazing_grace', 'item_be_thou_my_vision', 'item_welcome')
    GROUP BY i.id;

)SQL";
    const char* bible_sql = R"SQL(
INSERT OR IGNORE INTO bibles (id, abbreviation, name, language, license, copyright_notice) VALUES
    ('bible_bsb', 'BSB', 'Berean Standard Bible', 'en', 'CC0 Public Domain', 'Berean Standard Bible (BSB) — Public Domain (CC0)'),
    ('bible_web', 'WEB', 'World English Bible', 'en', 'Public Domain', 'World English Bible (WEB) — Public Domain');

INSERT OR IGNORE INTO bible_verses (bible_id, book_num, chapter, verse, text)
SELECT (SELECT id FROM bibles WHERE abbreviation = UPPER(SUBSTR(column1, 7))), column2, column3, column4, column5 FROM (VALUES
    ('bible_bsb', 1, 1, 1, 'In the beginning God created the heavens and the earth.'),
    ('bible_bsb', 19, 23, 1, 'The LORD is my shepherd; I shall not want.'),
    ('bible_bsb', 19, 23, 2, 'He makes me lie down in green pastures; He leads me beside quiet waters.'),
    ('bible_bsb', 19, 23, 3, 'He restores my soul; He guides me in the paths of righteousness for the sake of His name.'),
    ('bible_bsb', 43, 3, 16, 'For God so loved the world that He gave His one and only Son, that everyone who believes in Him shall not perish but have eternal life.'),
    ('bible_bsb', 43, 3, 17, 'For God did not send His Son into the world to condemn the world, but to save the world through Him.'),
    ('bible_bsb', 45, 8, 28, 'And we know that God works all things together for the good of those who love Him, who are called according to His purpose.'),
    ('bible_bsb', 46, 13, 4, 'Love is patient, love is kind. It does not envy, it does not boast, it is not proud.'),
    ('bible_bsb', 46, 13, 5, 'It is not rude, it is not self-seeking, it is not easily angered, it keeps no account of wrongs.'),
    ('bible_web', 43, 3, 16, 'For God so loved the world, that he gave his only born Son, that whoever believes in him should not perish, but have eternal life.'));

-- Synchronize FTS5 indexes for demo data when empty
DELETE FROM bible_verses_fts WHERE rowid IN (SELECT id FROM bible_verses WHERE bible_id IN (SELECT id FROM bibles WHERE abbreviation IN ('BSB', 'WEB')));
INSERT INTO bible_verses_fts (rowid, bible_id, book_num, chapter, verse, text)
    SELECT id, bible_id, book_num, chapter, verse, text FROM bible_verses WHERE bible_id IN (SELECT id FROM bibles WHERE abbreviation IN ('BSB', 'WEB'));

)SQL";
    const char* props_sql = R"SQL(
-- Sample props and Sunday-ready macros (themes, screens, looks, timers, the stage layout and the
-- audio buses they refer to are kEssentialRowsSql)
INSERT OR IGNORE INTO props (id, name, text_content, position, is_active) VALUES
    ('prop_bug', 'Live Watermark Bug', 'PREZENT LIVE', 'top_right', 0),
    ('prop_countdown', 'Pre-Service Countdown Banner', 'Service begins in {timer:countdown}', 'bottom_left', 0);

INSERT OR IGNORE INTO macros (id, name, color, sort_order) VALUES
    ('macro_worship_mode', 'Worship + Stream Lower-Third', '#22D3EE', 0),
    ('macro_sermon_mode', 'Sermon Full-Screen + Start Timer', '#FB923C', 1),
    ('macro_preservice', 'Pre-Service Countdown Walk-In', '#F59E0B', 2),
    ('macro_emergency_clear', 'Emergency Clear All', '#EF4444', 3);

INSERT OR IGNORE INTO macro_actions (id, macro_id, sort_order, action_kind, target_id, payload) VALUES
    ('ma_1', 'macro_worship_mode', 0, 'set_look', 'look_worship', ''),
    ('ma_2', 'macro_worship_mode', 1, 'set_prop', 'prop_countdown', '0'),
    ('ma_3', 'macro_worship_mode', 2, 'set_mask', '', '0'),
    ('ma_4', 'macro_sermon_mode', 0, 'set_look', 'look_sermon', ''),
    ('ma_5', 'macro_sermon_mode', 1, 'timer_start', 'timer_sermon', ''),
    ('ma_6', 'macro_sermon_mode', 2, 'set_prop', 'prop_bug', '1'),
    ('ma_7', 'macro_preservice', 0, 'set_look', 'look_worship', ''),
    ('ma_8', 'macro_preservice', 1, 'timer_reset', 'timer_countdown', '300'),
    ('ma_9', 'macro_preservice', 2, 'timer_start', 'timer_countdown', ''),
    ('ma_10', 'macro_preservice', 3, 'set_prop', 'prop_countdown', '1'),
    ('ma_11', 'macro_emergency_clear', 0, 'clear_layers', '', '255'),
    ('ma_12', 'macro_emergency_clear', 1, 'audio_stop', '', '');

COMMIT;
)SQL";

    std::string sql = "BEGIN IMMEDIATE;\n";
    if (sample_service) sql += sample_service_sql;
    sql += bible_sql;
    if (sample_service) sql += sample_service_fts_sql;
    sql += props_sql;

    if (!exec_sql(sql.c_str())) return false;
    return seed_starter_bsb();
}

bool Database::has_starter_content() const {
    if (!db_) return false;
    sqlite3_stmt* st = nullptr;
    bool seeded = false;
    if (sqlite3_prepare_v2(
            db_,
            "SELECT (SELECT COUNT(*) FROM schedules) > 0 AND (SELECT COUNT(*) FROM themes) > 0 "
            "AND (SELECT COUNT(*) FROM bible_verses) > 0 AND (SELECT COUNT(*) FROM macros) > 0;",
            -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) seeded = sqlite3_column_int(st, 0) != 0;
        sqlite3_finalize(st);
    }
    return seeded;
}

std::string Database::ensure_library_id(const std::string& library_name) {
    const std::string name = library_name.empty() ? "Worship Songs" : library_name;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id FROM libraries WHERE LOWER(name) = LOWER(?1) LIMIT 1;", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, name.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            std::string existing = col_text(stmt, 0);
            sqlite3_finalize(stmt);
            return existing;
        }
        sqlite3_finalize(stmt);
    }

    const std::string new_id = make_uid("lib");
    if (sqlite3_prepare_v2(db_, "INSERT INTO libraries (id, name, kind, sort_order) VALUES (?1, ?2, 'songs', 10);", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, new_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, name.c_str(), -1, SQLITE_TRANSIENT);
        step_done(stmt);
        sqlite3_finalize(stmt);
    }
    return new_id;
}

std::string Database::get_default_schedule_id() const {
    if (!db_) return {};
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id FROM schedules ORDER BY created_at ASC LIMIT 1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return {};
    }
    std::string id;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        id = col_text(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return id;
}

bool Database::schedule_exists(const std::string& schedule_id) const {
    if (!db_ || schedule_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT 1 FROM schedules WHERE id = ?1 LIMIT 1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool found = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return found;
}

std::vector<ScheduleEntry> Database::list_schedule_entries(const std::string& schedule_id) const {
    std::vector<ScheduleEntry> entries;
    if (!db_ || schedule_id.empty()) return entries;

    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, schedule_id, COALESCE(item_id, ''), entry_kind, display_title, sort_order, COALESCE(arrangement_id, '') "
        "FROM schedule_items WHERE schedule_id = ?1 ORDER BY sort_order ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return entries;
    }
    sqlite3_bind_text(stmt, 1, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ScheduleEntry e;
        e.id = col_text(stmt, 0);
        e.schedule_id = col_text(stmt, 1);
        e.item_id = col_text(stmt, 2);
        e.entry_kind = col_text(stmt, 3);
        e.display_title = col_text(stmt, 4);
        e.sort_order = sqlite3_column_int(stmt, 5);
        e.arrangement_id = col_text(stmt, 6);
        entries.push_back(std::move(e));
    }
    sqlite3_finalize(stmt);
    return entries;
}

bool Database::add_item_to_schedule(const std::string& schedule_id, const std::string& item_id, int32_t insert_index) {
    if (!db_ || schedule_id.empty() || item_id.empty()) return false;
    auto title = get_item_title(item_id);
    if (!title) return false;

    Transaction txn(*this);
    if (!txn) return false;
    auto entries = list_schedule_entries(schedule_id);
    int32_t target = static_cast<int32_t>(entries.size());
    if (insert_index >= 0 && insert_index < target) {
        target = insert_index;
    }

    const std::string sid = make_uid("si");
    sqlite3_stmt* stmt = nullptr;
    bool ok = false;
    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO schedule_items (id, schedule_id, item_id, entry_kind, display_title, sort_order) "
            "VALUES (?1, ?2, ?3, 'item', ?4, ?5);",
            -1,
            &stmt,
            nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, title->c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 5, target);
        ok = step_done(stmt);
        sqlite3_finalize(stmt);
    }
    if (!ok) return false;

    // Re-number strictly contiguous 0..N sort_order values to guarantee zero gaps or collisions
    ScheduleEntry inserted;
    inserted.id = sid;
    entries.insert(entries.begin() + target, std::move(inserted));
    sqlite3_stmt* upd = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE schedule_items SET sort_order = ?1 WHERE id = ?2;", -1, &upd, nullptr) != SQLITE_OK) {
        return false;
    }
    for (int32_t i = 0; ok && i < static_cast<int32_t>(entries.size()); ++i) {
        sqlite3_reset(upd);
        sqlite3_bind_int(upd, 1, i);
        sqlite3_bind_text(upd, 2, entries[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(upd);
    }
    sqlite3_finalize(upd);
    return ok && txn.commit();
}

bool Database::reorder_schedule_item(const std::string& schedule_id, int32_t from_index, int32_t to_index) {
    if (!db_ || schedule_id.empty()) return false;
    auto entries = list_schedule_entries(schedule_id);
    const int32_t n = static_cast<int32_t>(entries.size());
    if (from_index < 0 || from_index >= n || to_index < 0 || to_index >= n) return false;
    if (from_index == to_index) return true;

    ScheduleEntry moved = entries[static_cast<size_t>(from_index)];
    entries.erase(entries.begin() + from_index);
    entries.insert(entries.begin() + to_index, std::move(moved));

    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE schedule_items SET sort_order = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    bool ok = true;
    for (int32_t i = 0; ok && i < static_cast<int32_t>(entries.size()); ++i) {
        sqlite3_reset(stmt);
        sqlite3_bind_int(stmt, 1, i);
        sqlite3_bind_text(stmt, 2, entries[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(stmt);
    }
    sqlite3_finalize(stmt);
    return ok && txn.commit();
}

bool Database::remove_schedule_item(const std::string& schedule_id, int32_t index) {
    if (!db_ || schedule_id.empty()) return false;
    auto entries = list_schedule_entries(schedule_id);
    if (index < 0 || static_cast<size_t>(index) >= entries.size()) return false;

    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* del = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM schedule_items WHERE id = ?1;", -1, &del, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(del, 1, entries[static_cast<size_t>(index)].id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = step_done(del);
    sqlite3_finalize(del);
    if (!ok) return false;

    // Compact sort orders
    entries.erase(entries.begin() + index);
    sqlite3_stmt* upd = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE schedule_items SET sort_order = ?1 WHERE id = ?2;", -1, &upd, nullptr) != SQLITE_OK) {
        return false;
    }
    for (int32_t i = 0; ok && i < static_cast<int32_t>(entries.size()); ++i) {
        sqlite3_reset(upd);
        sqlite3_bind_int(upd, 1, i);
        sqlite3_bind_text(upd, 2, entries[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(upd);
    }
    sqlite3_finalize(upd);
    return ok && txn.commit();
}

std::vector<LibraryItemRecord> Database::search_library_items(std::string_view query, int32_t max_results) const {
    std::vector<LibraryItemRecord> out;
    if (!db_ || max_results <= 0) return out;

    // Appends the statement's rows, skipping items the first `known` entries of `out` already hold.
    auto append_rows = [&](sqlite3_stmt* stmt, size_t known) {
        while (out.size() < static_cast<size_t>(max_results) && sqlite3_step(stmt) == SQLITE_ROW) {
            LibraryItemRecord r;
            r.item_id = col_text(stmt, 0);
            r.library_name = col_text(stmt, 1);
            r.kind = col_text(stmt, 2);
            r.title = col_text(stmt, 3);
            r.author = col_text(stmt, 4);
            r.ccli_number = col_text(stmt, 5);
            r.source_origin = col_text(stmt, 6);
            const auto known_end = out.begin() + static_cast<std::ptrdiff_t>(known);
            if (std::none_of(out.begin(), known_end, [&](const LibraryItemRecord& o) { return o.item_id == r.item_id; })) {
                out.push_back(std::move(r));
            }
        }
        sqlite3_finalize(stmt);
    };

    // A CCLI song number ("22025", "#22025") is not in the full-text index, which covers title,
    // author and lyrics only: match items.ccli_number first, the exact number before longer ones.
    std::string_view number = query;
    while (!number.empty() && (number.front() == ' ' || number.front() == '#')) number.remove_prefix(1);
    while (!number.empty() && number.back() == ' ') number.remove_suffix(1);
    const bool is_number = !number.empty() && std::all_of(number.begin(), number.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    sqlite3_stmt* stmt = nullptr;
    if (is_number) {
        const char* sql =
            "SELECT i.id, l.name, i.kind, i.title, i.author, i.ccli_number, i.source_origin "
            "FROM items i JOIN libraries l ON l.id = i.library_id "
            "WHERE i.ccli_number LIKE ?1 || '%' "
            "ORDER BY (i.ccli_number = ?1) DESC, i.title ASC LIMIT ?2;";
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
        sqlite3_bind_text(stmt, 1, number.data(), static_cast<int>(number.size()), SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, max_results);
        append_rows(stmt, 0);
        stmt = nullptr;
    }
    const size_t ccli_matches = out.size();

    const bool query_blank = std::all_of(query.begin(), query.end(), [](unsigned char c) { return std::isspace(c) != 0; });
    const std::string fts = sanitize_fts_query(query);
    if (fts.empty()) {
        if (!query_blank) return out;
        const char* sql =
            "SELECT i.id, l.name, i.kind, i.title, i.author, i.ccli_number, i.source_origin "
            "FROM items i JOIN libraries l ON l.id = i.library_id "
            "ORDER BY i.title ASC LIMIT ?1;";
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
        sqlite3_bind_int(stmt, 1, max_results);
    } else {
        const char* sql =
            "SELECT i.id, l.name, i.kind, i.title, i.author, i.ccli_number, i.source_origin "
            "FROM items_fts f "
            "JOIN items i ON i.id = f.item_id "
            "JOIN libraries l ON l.id = i.library_id "
            "WHERE items_fts MATCH ?1 "
            "ORDER BY bm25(items_fts) LIMIT ?2;";
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
        sqlite3_bind_text(stmt, 1, fts.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, max_results);
    }
    append_rows(stmt, ccli_matches);
    return out;
}

namespace {

std::string json_escape_rich(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c >= 0x20) out.push_back(static_cast<char>(c));
                break;
        }
    }
    return out;
}

std::string json_extract_string_field(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos) return {};
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (pos >= json.size() || json[pos] != '"') return {};
    ++pos;
    std::string out;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '\\' && pos < json.size()) {
            char e = json[pos++];
            switch (e) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                default: out.push_back(e); break;
            }
        } else if (c == '"') {
            break;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

int64_t json_extract_int_field(std::string_view json, std::string_view key, int64_t def_val) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return def_val;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos) return def_val;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    bool neg = false;
    if (pos < json.size() && json[pos] == '-') { neg = true; ++pos; }
    int64_t val = 0;
    bool any = false;
    while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9') {
        any = true;
        val = val * 10 + (json[pos] - '0');
        ++pos;
    }
    if (!any) return def_val;
    return neg ? -val : val;
}

void parse_slide_rich_json(std::string_view json, SlideRecord& s) {
    s.auto_advance_seconds = static_cast<int32_t>(
        std::clamp<int64_t>(json_extract_int_field(json, "auto_advance_sec", 0), 0, 3600));
    s.secondary_text = json_extract_string_field(json, "secondary_text");
    s.chords_text = json_extract_string_field(json, "chords_text");
    s.has_transition_override = json_extract_int_field(json, "has_transition_override", 0) != 0;
    s.transition_kind = static_cast<uint8_t>(
        std::clamp<int64_t>(json_extract_int_field(json, "transition_kind", PREZENT_TRANSITION_DISSOLVE), 0, 5));
    s.transition_duration_ms = static_cast<uint32_t>(
        std::clamp<int64_t>(json_extract_int_field(json, "transition_duration_ms", 350), 0, 5000));
}

std::string serialize_slide_rich_json(
    int32_t auto_advance_sec,
    std::string_view secondary_text,
    std::string_view chords_text,
    bool has_transition_override,
    uint8_t transition_kind,
    uint32_t transition_duration_ms) {
    std::string out = "{";
    bool first = true;
    auto sep = [&]() {
        if (!first) out += ",";
        first = false;
    };
    if (auto_advance_sec > 0) {
        sep();
        out += "\"auto_advance_sec\":" + std::to_string(std::clamp<int32_t>(auto_advance_sec, 0, 3600));
    }
    if (!secondary_text.empty()) {
        sep();
        out += "\"secondary_text\":\"" + json_escape_rich(secondary_text) + "\"";
    }
    if (!chords_text.empty()) {
        sep();
        out += "\"chords_text\":\"" + json_escape_rich(chords_text) + "\"";
    }
    if (has_transition_override) {
        sep();
        out += "\"has_transition_override\":1";
        sep();
        out += "\"transition_kind\":" + std::to_string(std::min<uint8_t>(transition_kind, 5));
        sep();
        out += "\"transition_duration_ms\":" + std::to_string(std::min<uint32_t>(transition_duration_ms, 5000));
    }
    out += "}";
    return out;
}

} // namespace

std::vector<SlideRecord> Database::list_item_slides(const std::string& item_id) const {
    std::vector<SlideRecord> slides;
    if (!db_ || item_id.empty()) return slides;

    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, item_id, sort_order, group_label, group_color, plain_text, notes, background_media_path, COALESCE(rich_text_json, '') "
        "FROM slides WHERE item_id = ?1 AND disabled = 0 ORDER BY sort_order ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return slides;
    }
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        SlideRecord s;
        s.id = col_text(stmt, 0);
        s.item_id = col_text(stmt, 1);
        s.sort_order = sqlite3_column_int(stmt, 2);
        s.group_label = col_text(stmt, 3);
        s.group_color = col_text(stmt, 4);
        s.plain_text = col_text(stmt, 5);
        s.notes = col_text(stmt, 6);
        s.background_media_path = col_text(stmt, 7);
        parse_slide_rich_json(col_text(stmt, 8), s);
        slides.push_back(std::move(s));
    }
    sqlite3_finalize(stmt);
    return slides;
}

std::optional<std::string> Database::get_item_title(const std::string& item_id) const {
    if (!db_ || item_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT title FROM items WHERE id = ?1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<std::string> title;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        title = col_text(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return title;
}

std::optional<ItemMetadataRecord> Database::get_item_metadata(const std::string& item_id) const {
    if (!db_ || item_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, kind, title, author, copyright, ccli_number, COALESCE(default_theme_id, '') "
        "FROM items WHERE id = ?1 LIMIT 1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<ItemMetadataRecord> out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        ItemMetadataRecord m;
        m.item_id = col_text(stmt, 0);
        m.kind = col_text(stmt, 1);
        m.title = col_text(stmt, 2);
        m.author = col_text(stmt, 3);
        m.copyright = col_text(stmt, 4);
        m.ccli_number = col_text(stmt, 5);
        m.default_theme_id = col_text(stmt, 6);
        out = std::move(m);
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::update_slide_details(
    const std::string& item_id,
    int32_t slide_index,
    std::string_view plain_text,
    std::string_view group_label,
    std::string_view group_color,
    std::string_view notes) {
    if (!db_ || item_id.empty()) return false;
    auto slides = list_item_slides(item_id);
    if (slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return false;

    const auto& cur = slides[static_cast<size_t>(slide_index)];
    const std::string label = group_label.empty() ? cur.group_label : std::string(group_label);
    const std::string color = group_color.empty() ? cur.group_color : std::string(group_color);

    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write(
            "UPDATE slides SET plain_text = ?1, group_label = ?2, group_color = ?3, notes = ?4 WHERE id = ?5;",
            &stmt)) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, plain_text.data(), static_cast<int>(plain_text.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, label.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, notes.data(), static_cast<int>(notes.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, cur.id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    ++slides_generation_;
    return ok && refresh_item_fts(item_id) && txn.commit();
}

bool Database::set_slide_auto_advance(const std::string& item_id, int32_t slide_index, int32_t seconds) {
    if (!db_ || item_id.empty()) return false;
    auto slides = list_item_slides(item_id);
    if (slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return false;

    const auto& cur = slides[static_cast<size_t>(slide_index)];
    const int32_t clamped = std::clamp<int32_t>(seconds, 0, 3600);
    const std::string json = serialize_slide_rich_json(
        clamped, cur.secondary_text, cur.chords_text,
        cur.has_transition_override, cur.transition_kind, cur.transition_duration_ms);

    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE slides SET rich_text_json = ?1 WHERE id = ?2;", &stmt)) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, json.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, cur.id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    ++slides_generation_;
    return ok && txn.commit();
}

bool Database::update_slide_bilingual_and_chords(
    const std::string& item_id,
    int32_t slide_index,
    std::string_view secondary_text,
    std::string_view chords_text) {
    if (!db_ || item_id.empty()) return false;
    auto slides = list_item_slides(item_id);
    if (slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return false;

    const auto& cur = slides[static_cast<size_t>(slide_index)];
    const std::string json = serialize_slide_rich_json(
        cur.auto_advance_seconds, secondary_text, chords_text,
        cur.has_transition_override, cur.transition_kind, cur.transition_duration_ms);

    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE slides SET rich_text_json = ?1 WHERE id = ?2;", &stmt)) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, json.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, cur.id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    if (ok) {
        sqlite3_stmt* ts = nullptr;
        if (prepare_write("UPDATE items SET updated_at = datetime('now') WHERE id = ?1;", &ts)) {
            sqlite3_bind_text(ts, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
            (void)step_done(ts);
            sqlite3_finalize(ts);
        }
    }
    ++slides_generation_;
    return ok && txn.commit();
}

bool Database::set_slide_transition(
    const std::string& item_id,
    int32_t slide_index,
    bool has_override,
    PrezentTransitionKind kind,
    uint32_t duration_ms) {
    if (!db_ || item_id.empty()) return false;
    auto slides = list_item_slides(item_id);
    if (slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return false;

    const auto& cur = slides[static_cast<size_t>(slide_index)];
    const std::string json = serialize_slide_rich_json(
        cur.auto_advance_seconds, cur.secondary_text, cur.chords_text,
        has_override, static_cast<uint8_t>(std::clamp<int>(static_cast<int>(kind), 0, 5)),
        std::min<uint32_t>(duration_ms, 5000));

    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE slides SET rich_text_json = ?1 WHERE id = ?2;", &stmt)) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, json.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, cur.id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    ++slides_generation_;
    return ok && txn.commit();
}

bool Database::replace_item_slides(const std::string& item_id, const std::vector<SlideInput>& slides) {
    if (!db_ || item_id.empty() || slides.empty()) return false;
    if (!get_item_title(item_id)) return false;

    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* del = nullptr;
    if (!prepare_write("DELETE FROM slides WHERE item_id = ?1;", &del)) return false;
    sqlite3_bind_text(del, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = step_done(del);
    sqlite3_finalize(del);
    if (!ok) return false;

    sqlite3_stmt* ins = nullptr;
    if (!prepare_write(
            "INSERT INTO slides (id, item_id, sort_order, group_label, group_color, plain_text, rich_text_json, notes, background_media_path) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9);",
            &ins)) {
        return false;
    }
    for (size_t i = 0; ok && i < slides.size(); ++i) {
        const auto& sl = slides[i];
        const std::string sid = make_uid("sl");
        const std::string label = sl.group_label.empty() ? "Slide" : sl.group_label;
        const std::string color = sl.group_color.empty() ? "#4F46E5" : sl.group_color;
        const std::string rich = serialize_slide_rich_json(
            sl.auto_advance_seconds, sl.secondary_text, sl.chords_text,
            sl.has_transition_override, sl.transition_kind, sl.transition_duration_ms);
        sqlite3_reset(ins);
        sqlite3_bind_text(ins, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins, 3, static_cast<int>(i));
        sqlite3_bind_text(ins, 4, label.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 5, color.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 6, sl.plain_text.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 7, rich.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 8, sl.notes.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 9, sl.background_media_path.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(ins);
    }
    sqlite3_finalize(ins);
    if (ok) {
        sqlite3_stmt* ts = nullptr;
        if (prepare_write("UPDATE items SET updated_at = datetime('now') WHERE id = ?1;", &ts)) {
            sqlite3_bind_text(ts, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
            (void)step_done(ts);
            sqlite3_finalize(ts);
        }
    }
    ++slides_generation_;
    return ok && refresh_item_fts(item_id) && txn.commit();
}

bool Database::replace_schedule_entries(const std::string& schedule_id, const std::vector<ScheduleEntry>& entries) {
    if (!db_ || schedule_id.empty()) return false;
    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* del = nullptr;
    if (!prepare_write("DELETE FROM schedule_items WHERE schedule_id = ?1;", &del)) return false;
    sqlite3_bind_text(del, 1, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = step_done(del);
    sqlite3_finalize(del);
    if (!ok) return false;

    sqlite3_stmt* ins = nullptr;
    if (!prepare_write(
            "INSERT INTO schedule_items (id, schedule_id, item_id, entry_kind, display_title, sort_order, arrangement_id) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7);",
            &ins)) {
        return false;
    }
    for (size_t i = 0; ok && i < entries.size(); ++i) {
        const auto& e = entries[i];
        const std::string row_id = e.id.empty() ? make_uid("si") : e.id;
        sqlite3_reset(ins);
        sqlite3_bind_text(ins, 1, row_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 2, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
        if (e.item_id.empty()) sqlite3_bind_null(ins, 3);
        else sqlite3_bind_text(ins, 3, e.item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 4, e.entry_kind.empty() ? "item" : e.entry_kind.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 5, e.display_title.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins, 6, static_cast<int>(i));
        sqlite3_bind_text(ins, 7, e.arrangement_id.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(ins);
    }
    sqlite3_finalize(ins);
    ++slides_generation_;
    return ok && txn.commit();
}

bool Database::insert_slide(const std::string& item_id, int32_t insert_index, const SlideInput& slide) {
    if (!db_ || item_id.empty()) return false;
    if (!get_item_title(item_id)) return false;

    auto slides = list_item_slides(item_id);
    int32_t target = static_cast<int32_t>(slides.size());
    if (insert_index >= 0 && insert_index < target) target = insert_index;

    const std::string sid = make_uid("sl");
    const std::string label = slide.group_label.empty() ? "Slide" : slide.group_label;
    const std::string color = slide.group_color.empty() ? "#4F46E5" : slide.group_color;
    const std::string rich = serialize_slide_rich_json(
        slide.auto_advance_seconds, slide.secondary_text, slide.chords_text,
        slide.has_transition_override, slide.transition_kind, slide.transition_duration_ms);

    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write(
            "INSERT INTO slides (id, item_id, sort_order, group_label, group_color, plain_text, rich_text_json, notes, background_media_path) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9);",
            &stmt)) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, target);
    sqlite3_bind_text(stmt, 4, label.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, slide.plain_text.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, rich.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, slide.notes.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 9, slide.background_media_path.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok) return false;

    SlideRecord inserted;
    inserted.id = sid;
    slides.insert(slides.begin() + target, std::move(inserted));

    sqlite3_stmt* upd = nullptr;
    if (!prepare_write("UPDATE slides SET sort_order = ?1 WHERE id = ?2;", &upd)) return false;
    for (int32_t i = 0; ok && i < static_cast<int32_t>(slides.size()); ++i) {
        sqlite3_reset(upd);
        sqlite3_bind_int(upd, 1, i);
        sqlite3_bind_text(upd, 2, slides[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(upd);
    }
    sqlite3_finalize(upd);
    ++slides_generation_;
    return ok && refresh_item_fts(item_id) && txn.commit();
}

bool Database::delete_slide(const std::string& item_id, int32_t slide_index) {
    if (!db_ || item_id.empty()) return false;
    auto slides = list_item_slides(item_id);
    // Keep at least one slide on every item so schedule entries never become unplayable.
    if (slides.size() <= 1 || slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return false;

    const std::string slide_id = slides[static_cast<size_t>(slide_index)].id;
    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* del = nullptr;
    if (!prepare_write("DELETE FROM slides WHERE id = ?1;", &del)) return false;
    sqlite3_bind_text(del, 1, slide_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = step_done(del);
    sqlite3_finalize(del);
    if (!ok) return false;

    slides.erase(slides.begin() + slide_index);
    sqlite3_stmt* upd = nullptr;
    if (!prepare_write("UPDATE slides SET sort_order = ?1 WHERE id = ?2;", &upd)) return false;
    for (int32_t i = 0; ok && i < static_cast<int32_t>(slides.size()); ++i) {
        sqlite3_reset(upd);
        sqlite3_bind_int(upd, 1, i);
        sqlite3_bind_text(upd, 2, slides[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(upd);
    }
    sqlite3_finalize(upd);
    ++slides_generation_;
    return ok && refresh_item_fts(item_id) && txn.commit();
}

bool Database::refresh_item_fts(const std::string& item_id) {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM items_fts WHERE item_id = ?1;", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok) return false;

    const std::string insert_sql = std::string(kItemsFtsInsertSql) + " AND i.id = ?1;";
    if (sqlite3_prepare_v2(db_, insert_sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::update_slide_text(const std::string& item_id, int32_t slide_index, std::string_view new_text) {
    if (!db_ || item_id.empty()) return false;
    auto slides = list_item_slides(item_id);
    if (slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return false;

    const std::string slide_id = slides[static_cast<size_t>(slide_index)].id;
    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE slides SET plain_text = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, new_text.data(), static_cast<int>(new_text.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, slide_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    ++slides_generation_;
    // The search index must change with the text: edited lyrics used to stay unsearchable while
    // the old words still matched.
    return ok && refresh_item_fts(item_id) && txn.commit();
}

std::optional<std::string> Database::import_song_item(
    const std::string& library_name,
    const std::string& title,
    const std::string& author,
    const std::string& copyright,
    const std::string& ccli_number,
    const std::string& source_origin,
    const std::vector<SlideInput>& slides) {
    if (!db_ || title.empty() || slides.empty()) return std::nullopt;

    Transaction txn(*this);
    if (!txn) return std::nullopt;
    const std::string lib_id = ensure_library_id(library_name);
    const std::string item_id = make_uid("song");

    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write(
            "INSERT INTO items (id, library_id, kind, title, author, copyright, ccli_number, source_origin) "
            "VALUES (?1, ?2, 'song', ?3, ?4, ?5, ?6, ?7);",
            &stmt)) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, lib_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, author.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, copyright.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, ccli_number.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, source_origin.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok_item = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok_item) return std::nullopt;

    std::ostringstream all_lyrics;
    if (!prepare_write(
            "INSERT INTO slides (id, item_id, sort_order, group_label, group_color, plain_text, rich_text_json, notes, background_media_path) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9);",
            &stmt)) {
        return std::nullopt;
    }

    for (size_t i = 0; i < slides.size(); ++i) {
        const auto& sl = slides[i];
        const std::string sid = make_uid("sl");
        const std::string rich = serialize_slide_rich_json(
            sl.auto_advance_seconds, sl.secondary_text, sl.chords_text,
            sl.has_transition_override, sl.transition_kind, sl.transition_duration_ms);
        sqlite3_reset(stmt);
        sqlite3_bind_text(stmt, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, static_cast<int>(i));
        sqlite3_bind_text(stmt, 4, sl.group_label.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, sl.group_color.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 6, sl.plain_text.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 7, rich.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 8, sl.notes.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 9, sl.background_media_path.c_str(), -1, SQLITE_TRANSIENT);
        if (!step_done(stmt)) {
            sqlite3_finalize(stmt);
            return std::nullopt;
        }
        all_lyrics << sl.plain_text << " ";
    }
    sqlite3_finalize(stmt);

    // Index in items_fts for sub-millisecond search
    if (!prepare_write(
            "INSERT INTO items_fts (item_id, title, author, lyrics) VALUES (?1, ?2, ?3, ?4);",
            &stmt)) {
        return std::nullopt;
    }
    const std::string lyrics = all_lyrics.str();
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, author.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, lyrics.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok_fts = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok_fts) return std::nullopt;

    if (!txn.commit()) return std::nullopt;
    ++slides_generation_;
    return item_id;
}

std::optional<ScriptureLookupResult> Database::lookup_scripture(
    std::string_view bible_abbrev,
    const scripture::ParsedReference& ref) const {
    if (!db_) return std::nullopt;

    const std::string abbrev = bible_abbrev.empty() ? "BSB" : std::string(bible_abbrev);
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT b.abbreviation, v.verse, v.text "
        "FROM bible_verses v "
        "JOIN bibles b ON b.id = v.bible_id "
        "WHERE UPPER(b.abbreviation) = UPPER(?1) "
        "  AND v.book_num = ?2 AND v.chapter = ?3 "
        "  AND (?4 = 0 OR (v.verse >= ?4 AND v.verse <= ?5)) "
        "ORDER BY v.verse ASC;";

    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, abbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, ref.book_num);
    sqlite3_bind_int(stmt, 3, ref.chapter);
    sqlite3_bind_int(stmt, 4, ref.verse_start);
    sqlite3_bind_int(stmt, 5, ref.verse_end);

    ScriptureLookupResult out;
    std::ostringstream oss;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (out.bible_abbrev.empty()) {
            out.bible_abbrev = col_text(stmt, 0);
        }
        const int32_t vnum = sqlite3_column_int(stmt, 1);
        const std::string vtxt = col_text(stmt, 2);
        if (!out.verses.empty()) oss << " ";
        oss << vnum << " " << vtxt;
        out.verses.emplace_back(vnum, vtxt);
    }
    sqlite3_finalize(stmt);

    if (out.verses.empty()) return std::nullopt;

    out.reference = ref.format() + " (" + out.bible_abbrev + ")";
    out.combined_text = oss.str();
    return out;
}

std::vector<ScriptureSearchHitRecord> Database::search_scripture_keyword(
    std::string_view bible_abbrev,
    std::string_view keyword_query,
    int32_t max_hits) const {
    std::vector<ScriptureSearchHitRecord> hits;
    if (!db_ || max_hits <= 0) return hits;

    const std::string fts = sanitize_fts_query(keyword_query);
    if (fts.empty()) return hits;

    const std::string abbrev = bible_abbrev.empty() ? "BSB" : std::string(bible_abbrev);
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT b.abbreviation, f.book_num, f.chapter, f.verse, f.text "
        "FROM bible_verses_fts f "
        "JOIN bibles b ON b.id = f.bible_id "
        "WHERE bible_verses_fts MATCH ?1 "
        "  AND (?2 = '*' OR UPPER(b.abbreviation) = UPPER(?2)) "
        "ORDER BY bm25(bible_verses_fts) LIMIT ?3;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return hits;

    sqlite3_bind_text(stmt, 1, fts.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, abbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, max_hits);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ScriptureSearchHitRecord h;
        h.bible_abbrev = col_text(stmt, 0);
        h.book_num = sqlite3_column_int(stmt, 1);
        h.chapter = sqlite3_column_int(stmt, 2);
        h.verse = sqlite3_column_int(stmt, 3);
        h.text = col_text(stmt, 4);
        const std::string_view book = scripture::canonical_book_name(h.book_num);
        h.reference = std::string(book) + " " + std::to_string(h.chapter) + ":" + std::to_string(h.verse);
        hits.push_back(std::move(h));
    }
    sqlite3_finalize(stmt);
    return hits;
}

int32_t Database::count_cached_verses_for_book(std::string_view bible_abbrev, int32_t book_num) const {
    if (!db_ || book_num < 1 || book_num > 66) return 0;
    const std::string abbrev = bible_abbrev.empty() ? "BSB" : std::string(bible_abbrev);
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT COUNT(*) FROM bible_verses v "
        "JOIN bibles b ON b.id = v.bible_id "
        "WHERE UPPER(b.abbreviation) = UPPER(?1) AND v.book_num = ?2;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    sqlite3_bind_text(stmt, 1, abbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, book_num);
    int32_t count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return count;
}

std::vector<ScriptureSearchHitRecord> Database::list_verses_for_book_chapter(
    std::string_view bible_abbrev,
    int32_t book_num,
    int32_t chapter_or_zero,
    int32_t limit,
    bool include_other_translations) const {
    std::vector<ScriptureSearchHitRecord> hits;
    if (!db_ || book_num < 1 || book_num > 66 || limit <= 0) return hits;

    const std::string abbrev = bible_abbrev.empty() ? "BSB" : std::string(bible_abbrev);
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT b.abbreviation, v.book_num, v.chapter, v.verse, v.text "
        "FROM bible_verses v "
        "JOIN bibles b ON b.id = v.bible_id "
        "WHERE v.book_num = ?2 "
        "  AND (?3 = 0 OR v.chapter = ?3) "
        "  AND (?4 = 1 OR UPPER(b.abbreviation) = UPPER(?1)) "
        "ORDER BY CASE WHEN UPPER(b.abbreviation) = UPPER(?1) THEN 0 ELSE 1 END, "
        "         v.chapter ASC, v.verse ASC "
        "LIMIT ?5;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return hits;

    sqlite3_bind_text(stmt, 1, abbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, book_num);
    sqlite3_bind_int(stmt, 3, chapter_or_zero);
    sqlite3_bind_int(stmt, 4, include_other_translations ? 1 : 0);
    sqlite3_bind_int(stmt, 5, doubled_limit(limit)); // headroom before cross-translation deduplication

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ScriptureSearchHitRecord h;
        h.bible_abbrev = col_text(stmt, 0);
        h.book_num = sqlite3_column_int(stmt, 1);
        h.chapter = sqlite3_column_int(stmt, 2);
        h.verse = sqlite3_column_int(stmt, 3);
        h.text = col_text(stmt, 4);
        const std::string_view book = scripture::canonical_book_name(h.book_num);
        h.reference = std::string(book) + " " + std::to_string(h.chapter) + ":" + std::to_string(h.verse);
        hits.push_back(std::move(h));
    }
    sqlite3_finalize(stmt);
    return hits;
}

std::vector<ScriptureSearchHitRecord> Database::query_fuzzy_verse_candidates(
    std::string_view bible_abbrev,
    const std::vector<std::string>& tokens,
    const std::vector<int32_t>& book_filter,
    int32_t chapter_filter,
    int32_t max_candidates) const {
    std::vector<ScriptureSearchHitRecord> out;
    if (!db_ || max_candidates <= 0) return out;

    const std::string abbrev = bible_abbrev.empty() ? "BSB" : std::string(bible_abbrev);
    std::unordered_set<std::string> seen;

    auto append_row = [&](sqlite3_stmt* stmt) {
        if (static_cast<int32_t>(out.size()) >= max_candidates) return;
        ScriptureSearchHitRecord h;
        h.bible_abbrev = col_text(stmt, 0);
        h.book_num = sqlite3_column_int(stmt, 1);
        h.chapter = sqlite3_column_int(stmt, 2);
        h.verse = sqlite3_column_int(stmt, 3);
        h.text = col_text(stmt, 4);
        std::string key = h.bible_abbrev + ":" + std::to_string(h.book_num) + ":" +
                          std::to_string(h.chapter) + ":" + std::to_string(h.verse);
        if (!seen.insert(key).second) return;
        const std::string_view book = scripture::canonical_book_name(h.book_num);
        h.reference = std::string(book) + " " + std::to_string(h.chapter) + ":" + std::to_string(h.verse);
        out.push_back(std::move(h));
    };

    // 1. If scoped to specific book(s), pull verses directly from those book(s) (indexed O(log N))
    if (!book_filter.empty()) {
        std::string in_list;
        for (size_t i = 0; i < book_filter.size(); ++i) {
            if (i > 0) in_list += ",";
            in_list += std::to_string(book_filter[i]);
        }
        std::string sql =
            "SELECT b.abbreviation, v.book_num, v.chapter, v.verse, v.text "
            "FROM bible_verses v JOIN bibles b ON b.id = v.bible_id "
            "WHERE v.book_num IN (" + in_list + ") "
            "  AND (?2 = 0 OR v.chapter = ?2) "
            "ORDER BY CASE WHEN UPPER(b.abbreviation) = UPPER(?1) THEN 0 ELSE 1 END, "
            "         v.book_num ASC, v.chapter ASC, v.verse ASC "
            "LIMIT ?3;";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, abbrev.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(stmt, 2, chapter_filter);
            sqlite3_bind_int(stmt, 3, max_candidates);
            while (sqlite3_step(stmt) == SQLITE_ROW) append_row(stmt);
            sqlite3_finalize(stmt);
        }
        if (static_cast<int32_t>(out.size()) >= max_candidates) return out;
    }

    // Build FTS5 AND and OR prefix queries across meaningful tokens
    std::string fts_and;
    std::string fts_or;
    for (const auto& t : tokens) {
        if (t.empty()) continue;
        if (!fts_and.empty()) fts_and += " ";
        fts_and += "\"" + t + "\"*";
        if (t.size() >= 2) {
            if (!fts_or.empty()) fts_or += " OR ";
            fts_or += "\"" + t + "\"*";
        }
    }

    auto run_fts = [&](const std::string& fts_expr, int32_t lim) {
        if (fts_expr.empty() || lim <= 0) return;
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "SELECT b.abbreviation, f.book_num, f.chapter, f.verse, f.text "
            "FROM bible_verses_fts f "
            "JOIN bibles b ON b.id = f.bible_id "
            "WHERE bible_verses_fts MATCH ?1 "
            "ORDER BY CASE WHEN UPPER(b.abbreviation) = UPPER(?2) THEN 0 ELSE 1 END, "
            "         bm25(bible_verses_fts) "
            "LIMIT ?3;";
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return;
        sqlite3_bind_text(stmt, 1, fts_expr.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, abbrev.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, lim);
        while (sqlite3_step(stmt) == SQLITE_ROW) append_row(stmt);
        sqlite3_finalize(stmt);
    };

    // 2. FTS5 AND prefix recall
    run_fts(fts_and, max_candidates);

    // 3. FTS5 OR prefix recall (handles typos in 1+ tokens or extra words)
    if (static_cast<int32_t>(out.size()) < std::min(max_candidates, 40) && tokens.size() > 1) {
        run_fts(fts_or, max_candidates - static_cast<int32_t>(out.size()));
    }

    // 4. Typo-resilient fallback when every token missed FTS5 (e.g. "shepard", "patint", "strenghtens")
    if (static_cast<int32_t>(out.size()) < 12 && !tokens.empty()) {
        int32_t total_rows = 0;
        {
            sqlite3_stmt* cst = nullptr;
            if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM bible_verses;", -1, &cst, nullptr) == SQLITE_OK) {
                if (sqlite3_step(cst) == SQLITE_ROW) total_rows = sqlite3_column_int(cst, 0);
                sqlite3_finalize(cst);
            }
        }

        if (total_rows > 0 && total_rows <= 3000) {
            // Small/starter corpus: full in-memory scan is < 0.4 ms and guarantees 100% typo recall
            sqlite3_stmt* stmt = nullptr;
            const char* sql =
                "SELECT b.abbreviation, v.book_num, v.chapter, v.verse, v.text "
                "FROM bible_verses v JOIN bibles b ON b.id = v.bible_id "
                "ORDER BY CASE WHEN UPPER(b.abbreviation) = UPPER(?1) THEN 0 ELSE 1 END, "
                "         v.book_num ASC, v.chapter ASC, v.verse ASC;";
            if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
                sqlite3_bind_text(stmt, 1, abbrev.c_str(), -1, SQLITE_TRANSIENT);
                while (sqlite3_step(stmt) == SQLITE_ROW) {
                    // Allow scanning all rows of a small DB so fuzzy scorer sees every candidate
                    ScriptureSearchHitRecord h;
                    h.bible_abbrev = col_text(stmt, 0);
                    h.book_num = sqlite3_column_int(stmt, 1);
                    h.chapter = sqlite3_column_int(stmt, 2);
                    h.verse = sqlite3_column_int(stmt, 3);
                    h.text = col_text(stmt, 4);
                    std::string key = h.bible_abbrev + ":" + std::to_string(h.book_num) + ":" +
                                      std::to_string(h.chapter) + ":" + std::to_string(h.verse);
                    if (!seen.insert(key).second) continue;
                    const std::string_view book = scripture::canonical_book_name(h.book_num);
                    h.reference = std::string(book) + " " + std::to_string(h.chapter) + ":" + std::to_string(h.verse);
                    out.push_back(std::move(h));
                }
                sqlite3_finalize(stmt);
            }
        } else if (total_rows > 3000) {
            // Large imported full Bible (31k+ verses): use 2-3 char FTS prefix / LIKE anchor to keep < 4 ms
            std::string longest_tok;
            for (const auto& t : tokens) {
                if (t.size() > longest_tok.size()) longest_tok = t;
            }
            if (longest_tok.size() >= 3) {
                const std::string prefix2 = longest_tok.substr(0, 2);
                const std::string suffix2 = longest_tok.substr(longest_tok.size() - 2);
                const std::string like_p = "%" + prefix2 + "%";
                const std::string like_s = "%" + suffix2 + "%";
                sqlite3_stmt* stmt = nullptr;
                const char* sql =
                    "SELECT b.abbreviation, v.book_num, v.chapter, v.verse, v.text "
                    "FROM bible_verses v JOIN bibles b ON b.id = v.bible_id "
                    "WHERE LOWER(v.text) LIKE ?2 AND LOWER(v.text) LIKE ?3 "
                    "ORDER BY CASE WHEN UPPER(b.abbreviation) = UPPER(?1) THEN 0 ELSE 1 END "
                    "LIMIT ?4;";
                if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
                    sqlite3_bind_text(stmt, 1, abbrev.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_text(stmt, 2, like_p.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_text(stmt, 3, like_s.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_int(stmt, 4, std::max(60, max_candidates));
                    while (sqlite3_step(stmt) == SQLITE_ROW) append_row(stmt);
                    sqlite3_finalize(stmt);
                }
            }
        }
    }

    return out;
}

std::vector<ScriptureSearchHitRecord> Database::list_quick_starter_verses(
    std::string_view bible_abbrev,
    int32_t limit) const {
    std::vector<ScriptureSearchHitRecord> out;
    if (!db_ || limit <= 0) return out;
    const std::string abbrev = bible_abbrev.empty() ? "BSB" : std::string(bible_abbrev);

    // Prioritize verses already cached in the active translation, then iconic starter passages
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT b.abbreviation, v.book_num, v.chapter, v.verse, v.text "
        "FROM bible_verses v JOIN bibles b ON b.id = v.bible_id "
        "WHERE UPPER(b.abbreviation) = UPPER(?1) "
        "   OR (v.book_num = 43 AND v.chapter = 3 AND v.verse = 16) "
        "   OR (v.book_num = 19 AND v.chapter = 23 AND v.verse = 1) "
        "   OR (v.book_num = 20 AND v.chapter = 3 AND v.verse = 5) "
        "   OR (v.book_num = 50 AND v.chapter = 4 AND v.verse = 13) "
        "   OR (v.book_num = 45 AND v.chapter = 8 AND v.verse = 28) "
        "   OR (v.book_num = 46 AND v.chapter = 13 AND v.verse = 4) "
        "   OR (v.book_num = 23 AND v.chapter = 41 AND v.verse = 10) "
        "   OR (v.book_num = 24 AND v.chapter = 29 AND v.verse = 11) "
        "ORDER BY CASE WHEN UPPER(b.abbreviation) = UPPER(?1) THEN 0 ELSE 1 END, "
        "         v.book_num ASC, v.chapter ASC, v.verse ASC "
        "LIMIT ?2;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_text(stmt, 1, abbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, doubled_limit(limit));

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ScriptureSearchHitRecord h;
        h.bible_abbrev = col_text(stmt, 0);
        h.book_num = sqlite3_column_int(stmt, 1);
        h.chapter = sqlite3_column_int(stmt, 2);
        h.verse = sqlite3_column_int(stmt, 3);
        h.text = col_text(stmt, 4);
        const std::string_view book = scripture::canonical_book_name(h.book_num);
        h.reference = std::string(book) + " " + std::to_string(h.chapter) + ":" + std::to_string(h.verse);
        out.push_back(std::move(h));
    }
    sqlite3_finalize(stmt);
    return out;
}

namespace {

// One verse and its index row. The verse keeps its id when it already exists, and its index row
// lives at rowid == id, so replacing it is two primary-key operations. (Deleting index rows by
// their UNINDEXED columns scanned every verse of every installed Bible, once per verse.)
class VerseWriter {
public:
    explicit VerseWriter(sqlite3* db) : db_(db) {
        ready_ =
            sqlite3_prepare_v2(
                db_,
                "INSERT INTO bible_verses (bible_id, book_num, chapter, verse, text) VALUES (?1, ?2, ?3, ?4, ?5) "
                "ON CONFLICT(bible_id, book_num, chapter, verse) DO UPDATE SET text = excluded.text;",
                -1, &ins_v_, nullptr) == SQLITE_OK &&
            sqlite3_prepare_v2(
                db_, "SELECT id FROM bible_verses WHERE bible_id = ?1 AND book_num = ?2 AND chapter = ?3 AND verse = ?4;",
                -1, &sel_id_, nullptr) == SQLITE_OK &&
            sqlite3_prepare_v2(db_, "DELETE FROM bible_verses_fts WHERE rowid = ?1;", -1, &del_fts_, nullptr) == SQLITE_OK &&
            sqlite3_prepare_v2(
                db_,
                "INSERT INTO bible_verses_fts (rowid, bible_id, book_num, chapter, verse, text) VALUES (?1, ?2, ?3, ?4, ?5, ?6);",
                -1, &ins_fts_, nullptr) == SQLITE_OK;
    }
    ~VerseWriter() {
        sqlite3_finalize(ins_v_);
        sqlite3_finalize(sel_id_);
        sqlite3_finalize(del_fts_);
        sqlite3_finalize(ins_fts_);
    }
    VerseWriter(const VerseWriter&) = delete;
    VerseWriter& operator=(const VerseWriter&) = delete;

    bool ready() const { return ready_; }

    // SQLITE_OK, or the result code of the statement that failed.
    int write(const std::string& bible_id, const BibleVerseInput& v) {
        sqlite3_set_last_insert_rowid(db_, 0);  // stays 0 when the verse existed and was updated
        sqlite3_reset(ins_v_);
        sqlite3_bind_text(ins_v_, 1, bible_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins_v_, 2, v.book_num);
        sqlite3_bind_int(ins_v_, 3, v.chapter);
        sqlite3_bind_int(ins_v_, 4, v.verse);
        sqlite3_bind_text(ins_v_, 5, v.text.c_str(), -1, SQLITE_TRANSIENT);
        if (const int rc = sqlite3_step(ins_v_); rc != SQLITE_DONE) return rc;

        sqlite3_int64 verse_id = sqlite3_last_insert_rowid(db_);
        if (verse_id == 0) {
            sqlite3_reset(sel_id_);
            sqlite3_bind_text(sel_id_, 1, bible_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(sel_id_, 2, v.book_num);
            sqlite3_bind_int(sel_id_, 3, v.chapter);
            sqlite3_bind_int(sel_id_, 4, v.verse);
            if (const int rc = sqlite3_step(sel_id_); rc != SQLITE_ROW) return rc == SQLITE_DONE ? SQLITE_CORRUPT : rc;
            verse_id = sqlite3_column_int64(sel_id_, 0);
            sqlite3_reset(sel_id_);

            sqlite3_reset(del_fts_);
            sqlite3_bind_int64(del_fts_, 1, verse_id);
            if (const int rc = sqlite3_step(del_fts_); rc != SQLITE_DONE) return rc;
        }

        sqlite3_reset(ins_fts_);
        sqlite3_bind_int64(ins_fts_, 1, verse_id);
        sqlite3_bind_text(ins_fts_, 2, bible_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins_fts_, 3, v.book_num);
        sqlite3_bind_int(ins_fts_, 4, v.chapter);
        sqlite3_bind_int(ins_fts_, 5, v.verse);
        sqlite3_bind_text(ins_fts_, 6, v.text.c_str(), -1, SQLITE_TRANSIENT);
        const int rc = sqlite3_step(ins_fts_);
        return rc == SQLITE_DONE ? SQLITE_OK : rc;
    }

private:
    sqlite3* db_;
    sqlite3_stmt* ins_v_ = nullptr;
    sqlite3_stmt* sel_id_ = nullptr;
    sqlite3_stmt* del_fts_ = nullptr;
    sqlite3_stmt* ins_fts_ = nullptr;
    bool ready_ = false;
};

// Runs one statement with text parameters ?1.. bound. SQLITE_OK, or the code that stopped it.
// With `first_column`, a SELECT's first row is returned there (left untouched when there is none).
int run_sql(sqlite3* db, const char* sql, std::initializer_list<std::string_view> args, std::string* first_column = nullptr) {
    sqlite3_stmt* st = nullptr;
    int rc = sqlite3_prepare_v2(db, sql, -1, &st, nullptr);
    if (rc != SQLITE_OK) return rc;
    int index = 0;
    for (const std::string_view arg : args) {
        sqlite3_bind_text(st, ++index, arg.data(), static_cast<int>(arg.size()), SQLITE_TRANSIENT);
    }
    rc = sqlite3_step(st);
    if (rc == SQLITE_ROW && first_column) *first_column = col_text(st, 0);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE || rc == SQLITE_ROW ? SQLITE_OK : rc;
}

// Bible ids that verses are filed under although no `bibles` row has them: what a detached import
// stages, what it has replaced, and what it leaves behind when the process is killed. Every query
// joins `bibles`, so such verses are invisible. (One index probe per id, not a scan of the verses.)
std::vector<std::string> unreferenced_bible_ids(sqlite3* db) {
    std::vector<std::string> ids;
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "WITH RECURSIVE used(id) AS ("
        "  SELECT MIN(bible_id) FROM bible_verses"
        "  UNION ALL"
        "  SELECT (SELECT MIN(bible_id) FROM bible_verses WHERE bible_id > used.id) FROM used WHERE used.id IS NOT NULL) "
        "SELECT id FROM used WHERE id IS NOT NULL AND id NOT IN (SELECT id FROM bibles);";
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) ids.push_back(col_text(st, 0));
    }
    sqlite3_finalize(st);
    return ids;
}

// Deletes up to `limit` verses filed under `bible_id`, with their index rows, in the caller's
// transaction. *deleted says how many there were.
int delete_verses(sqlite3* db, const std::string& bible_id, int limit, int* deleted) {
    std::vector<sqlite3_int64> verse_ids;
    sqlite3_stmt* st = nullptr;
    int rc = sqlite3_prepare_v2(db, "SELECT id FROM bible_verses WHERE bible_id = ?1 LIMIT ?2;", -1, &st, nullptr);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(st, 1, bible_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 2, limit);
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) verse_ids.push_back(sqlite3_column_int64(st, 0));
        if (rc == SQLITE_DONE) rc = SQLITE_OK;
    }
    sqlite3_finalize(st);
    *deleted = static_cast<int>(verse_ids.size());

    for (const char* sql : {"DELETE FROM bible_verses_fts WHERE rowid = ?1;", "DELETE FROM bible_verses WHERE id = ?1;"}) {
        if (rc != SQLITE_OK) break;
        rc = sqlite3_prepare_v2(db, sql, -1, &st, nullptr);
        for (size_t i = 0; rc == SQLITE_OK && i < verse_ids.size(); ++i) {
            sqlite3_reset(st);
            sqlite3_bind_int64(st, 1, verse_ids[i]);
            rc = sqlite3_step(st) == SQLITE_DONE ? SQLITE_OK : sqlite3_errcode(db);
        }
        sqlite3_finalize(st);
    }
    return rc;
}

// The second connection of Database::store_bible_verses_detached(), and the rules every one of
// its transactions follows so that the library connection is never kept waiting for long.
class DetachedWriter {
public:
    DetachedWriter(DetachedWriteState& shared, const std::function<void()>& between_transactions)
        : shared_(shared), between_transactions_(between_transactions) {}
    ~DetachedWriter() {
        if (!db_) return;
        // Leave nothing for the library connection's own (under-the-engine-mutex) checkpoint.
        checkpoint();
        sqlite3_close(db_);
    }
    DetachedWriter(const DetachedWriter&) = delete;
    DetachedWriter& operator=(const DetachedWriter&) = delete;

    sqlite3* db() const { return db_; }

    // No CREATE, no schema work and no instance lock: the engine has the library open already.
    int open(const std::string& path) {
        int rc = sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX, nullptr);
        if (rc != SQLITE_OK) return rc;
        // foreign_keys stays OFF on this connection: staged verses belong to no `bibles` row
        // until the final transaction hands their id to one.
        rc = sqlite3_exec(db_, (std::string(kDurabilityPragmas) + "PRAGMA foreign_keys=OFF;").c_str(), nullptr, nullptr, nullptr);
        // Takes the place of wal_autocheckpoint, which checkpoints inside COMMIT: that would
        // count against txn_mu.
        sqlite3_wal_hook(db_, [](void* self, sqlite3*, const char*, int frames) {
            static_cast<DetachedWriter*>(self)->wal_frames_ = frames;
            return SQLITE_OK;
        }, this);
        return rc;
    }

    // Runs `body` (returning an SQLite result code) in one transaction and commits it. txn_mu is
    // held exactly while this connection holds SQLite's write lock, and never while waiting for
    // it: the library connection's short writes, or another program, may have it right now.
    template <class Body>
    int transaction(Body&& body, std::chrono::milliseconds timeout = std::chrono::duration_cast<std::chrono::milliseconds>(kDetachedLockTimeout), bool honor_cancel = true) {
        if (honor_cancel && shared_.cancel_requested.load(std::memory_order_acquire)) return SQLITE_INTERRUPT;
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        std::unique_lock<std::timed_mutex> held(shared_.txn_mu);
        int rc = SQLITE_OK;
        while ((rc = sqlite3_exec(db_, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr)) != SQLITE_OK) {
            held.unlock();
            if (honor_cancel && shared_.cancel_requested.load(std::memory_order_acquire)) return SQLITE_INTERRUPT;
            if ((rc & 0xff) != SQLITE_BUSY || std::chrono::steady_clock::now() >= deadline) return rc;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            held.lock();
        }
        ++shared_.txn_seq;
        rc = body();
        if (rc == SQLITE_OK) rc = sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, nullptr);
        if (sqlite3_get_autocommit(db_) == 0) sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        held.unlock();

        if (wal_frames_ < shared_.wal_frames_checkpointed.load(std::memory_order_relaxed)) {
            shared_.wal_frames_checkpointed.store(0, std::memory_order_relaxed);
        }
        if (wal_frames_ - shared_.wal_frames_checkpointed.load(std::memory_order_relaxed) >= kWalCheckpointFrames) checkpoint();
        between_transactions_();
        return rc;
    }

    // Rows written to the search index, then one bounded piece of the merging that FTS5 would
    // otherwise do inside some of those commits, several milliseconds at a time (automerge is off
    // while this connection works; see store_bible_verses_detached()).
    template <class Body>
    int index_transaction(Body&& body) {
        const int rc = transaction(body);
        return rc == SQLITE_OK ? merge_step(nullptr) : rc;
    }

    int merge_step(bool* merged_something) {
        const int changes = sqlite3_total_changes(db_);
        const int rc = transaction([&] { return sqlite3_exec(db_, kDetachedMergeStepSql, nullptr, nullptr, nullptr); });
        // FTS5's documented way to tell: a 'merge' that found work changes at least two rows.
        if (merged_something) *merged_something = rc == SQLITE_OK && sqlite3_total_changes(db_) - changes >= 2;
        return rc;
    }

private:
    void checkpoint() {
        int log_frames = 0;
        int ckpt_frames = 0;
        const int rc = sqlite3_wal_checkpoint_v2(db_, nullptr, SQLITE_CHECKPOINT_PASSIVE, &log_frames, &ckpt_frames);
        if (rc == SQLITE_OK) {
            shared_.wal_frames_checkpointed.store(std::max(0, ckpt_frames), std::memory_order_relaxed);
            shared_.wal_frames_pending.store(log_frames <= ckpt_frames ? std::max(0, ckpt_frames) : log_frames, std::memory_order_relaxed);
        }
    }

    DetachedWriteState& shared_;
    const std::function<void()>& between_transactions_;
    sqlite3* db_ = nullptr;
    int wal_frames_ = 0;  // size of the WAL after this connection's last commit
};

// Removes every verse no `bibles` row names, a short transaction at a time.
int remove_unreferenced_verses(DetachedWriter& writer) {
    for (const std::string& bible_id : unreferenced_bible_ids(writer.db())) {
        for (int deleted = kDetachedTxnVerses; deleted == kDetachedTxnVerses;) {
            const int rc = writer.index_transaction([&] { return delete_verses(writer.db(), bible_id, kDetachedTxnVerses, &deleted); });
            if (rc != SQLITE_OK) return rc;
        }
    }
    return SQLITE_OK;
}

// Files `verses` under `bible_id`, a short transaction at a time.
int stage_verses(DetachedWriter& writer, VerseWriter& rows, const std::string& bible_id, const std::vector<BibleVerseInput>& verses) {
    for (size_t next = 0; next < verses.size();) {
        const int rc = writer.index_transaction([&] {
            const auto started = std::chrono::steady_clock::now();
            for (int n = 1; next < verses.size() && n <= kDetachedTxnVerses; ++n, ++next) {
                if (const int rc = rows.write(bible_id, verses[next]); rc != SQLITE_OK) return rc;
                if (n % 16 == 0 && std::chrono::steady_clock::now() - started >= kDetachedTxnBudget) {
                    ++next;
                    break;
                }
            }
            return SQLITE_OK;
        });
        if (rc != SQLITE_OK) return rc;
    }
    return SQLITE_OK;
}

} // namespace

// What a detached import leaves behind when the process is killed in the middle of it: verses no
// `bibles` row names (see unreferenced_bible_ids()) and FTS5's automerge switched off.
void Database::finish_interrupted_bible_import() {
    std::string automerge_off;
    run_sql(db_, "SELECT 1 FROM bible_verses_fts_config WHERE k = 'automerge' AND v = 0;", {}, &automerge_off);
    if (!automerge_off.empty()) exec_sql(kFtsAutomergeOnSql);

    const std::vector<std::string> bible_ids = unreferenced_bible_ids(db_);
    if (bible_ids.empty()) return;
    Transaction txn(*this);
    if (!txn) return;
    for (const std::string& bible_id : bible_ids) {
        int deleted = 0;
        if (delete_verses(db_, bible_id, std::numeric_limits<int>::max(), &deleted) != SQLITE_OK) return;
    }
    txn.commit();
}

int32_t Database::store_bible_verses_detached(
    const std::string& abbreviation,
    const std::string& name,
    const std::string& language,
    const std::string& license,
    const std::string& copyright_notice,
    const std::vector<BibleVerseInput>& verses,
    bool replace_existing,
    const std::function<void()>& between_transactions,
    bool* out_storage_failed) {
    *out_storage_failed = false;
    if (in_memory_ || abbreviation.empty() || verses.empty()) return 0;

    std::string upper_abbrev = abbreviation;
    std::transform(upper_abbrev.begin(), upper_abbrev.end(), upper_abbrev.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

    detached_.active = true;
    const struct Finished {
        std::atomic<bool>& active;
        ~Finished() { active = false; }
    } finished{detached_.active};  // declared first: reset only after the writer's last checkpoint
    DetachedWriter writer(detached_, between_transactions);
    int rc = writer.open(path_);
    if (rc != SQLITE_OK) {
        *out_storage_failed = true;
        return 0;
    }
    // FTS5 merges index segments inside whichever commit crosses its threshold, 4-6 ms at a time
    // with a few Bibles installed, far too long to keep the write lock. Until the end of this
    // function the same merging is done by index_transaction(), a few pages per transaction.
    rc = writer.transaction([&] { return sqlite3_exec(writer.db(), kFtsAutomergeOffSql, nullptr, nullptr, nullptr); });
    if (rc == SQLITE_OK) rc = remove_unreferenced_verses(writer);  // from here on only this import's rows are unreferenced

    // An incremental upsert keeps the translation's other verses: they are staged first and the
    // new ones laid over them.
    std::vector<BibleVerseInput> kept;
    if (rc == SQLITE_OK && !replace_existing) {
        sqlite3_stmt* st = nullptr;
        rc = sqlite3_prepare_v2(
            writer.db(),
            "SELECT v.book_num, v.chapter, v.verse, v.text FROM bible_verses v JOIN bibles b ON b.id = v.bible_id "
            "WHERE UPPER(b.abbreviation) = UPPER(?1);",
            -1, &st, nullptr);
        if (rc == SQLITE_OK) {
            sqlite3_bind_text(st, 1, upper_abbrev.c_str(), -1, SQLITE_TRANSIENT);
            while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
                kept.push_back({sqlite3_column_int(st, 0), sqlite3_column_int(st, 1), sqlite3_column_int(st, 2), col_text(st, 3)});
            }
            if (rc == SQLITE_DONE) rc = SQLITE_OK;
        }
        sqlite3_finalize(st);
    }

    std::string staged_id;
    for (std::string taken = "1"; rc == SQLITE_OK && !taken.empty();) {
        staged_id = make_uid("bibleset");  // never "bible_<ABBREV>", the id the direct path and the seed use
        taken.clear();
        rc = run_sql(writer.db(), "SELECT 1 FROM bibles WHERE id = ?1 UNION ALL SELECT 1 FROM bible_verses WHERE bible_id = ?1 LIMIT 1;",
                     {staged_id}, &taken);
    }

    if (rc == SQLITE_OK) {
        VerseWriter rows(writer.db());
        rc = rows.ready() ? SQLITE_OK : sqlite3_errcode(writer.db());
        if (rc == SQLITE_OK) rc = stage_verses(writer, rows, staged_id, kept);
        if (rc == SQLITE_OK) rc = stage_verses(writer, rows, staged_id, verses);
    }

    // The switch: the translation's row takes the staged id, which makes the staged verses the
    // translation and its previous verses unreferenced, both at once.
    if (rc == SQLITE_OK) {
        rc = writer.transaction([&] {
            std::string current_id;
            const int found = run_sql(writer.db(), "SELECT id FROM bibles WHERE UPPER(abbreviation) = UPPER(?1);", {upper_abbrev}, &current_id);
            if (found != SQLITE_OK) return found;
            if (current_id.empty()) {
                return run_sql(writer.db(),
                               "INSERT INTO bibles (id, abbreviation, name, language, license, copyright_notice) "
                               "VALUES (?1, ?2, ?3, ?4, ?5, ?6);",
                               {staged_id, upper_abbrev, name, language, license, copyright_notice});
            }
            return run_sql(writer.db(),
                           "UPDATE bibles SET id = ?1, abbreviation = ?2, name = ?3, language = ?4, license = ?5, copyright_notice = ?6 WHERE id = ?7;",
                           {staged_id, upper_abbrev, name, language, license, copyright_notice, current_id});
        });
    }

    // Cleanup & FTS5 automerge restoration: never leak automerge=0 permanently after SQLITE_BUSY.
    if ((rc & 0xff) != SQLITE_BUSY && rc != SQLITE_INTERRUPT) {
        remove_unreferenced_verses(writer);
        for (bool merged = true; merged;) writer.merge_step(&merged);
    }
    const int restore_rc = writer.transaction(
        [&] { return sqlite3_exec(writer.db(), kFtsAutomergeOnSql, nullptr, nullptr, nullptr); },
        std::chrono::milliseconds(50),
        false);
    if (restore_rc != SQLITE_OK) {
        detached_.automerge_restore_needed.store(true, std::memory_order_release);
    }

    const int primary = rc & 0xff;
    *out_storage_failed = rc != SQLITE_OK && rc != SQLITE_INTERRUPT && primary != SQLITE_CONSTRAINT && primary != SQLITE_TOOBIG;
    return rc == SQLITE_OK ? static_cast<int32_t>(verses.size()) : 0;
}

int32_t Database::import_bible_verses(
    const std::string& abbreviation,
    const std::string& name,
    const std::string& language,
    const std::string& license,
    const std::string& copyright_notice,
    const std::vector<BibleVerseInput>& verses) {
    return store_bible_verses(abbreviation, name, language, license, copyright_notice, verses, true);
}

int32_t Database::upsert_bible_verses_incremental(
    const std::string& abbreviation,
    const std::string& name,
    const std::string& language,
    const std::string& license,
    const std::string& copyright_notice,
    const std::vector<BibleVerseInput>& verses) {
    return store_bible_verses(abbreviation, name, language, license, copyright_notice, verses, false);
}

// All or nothing: after a hard error SQLite may already have rolled the transaction back, and
// carrying on would commit the remaining verses one by one into a half-imported Bible.
int32_t Database::store_bible_verses(
    const std::string& abbreviation,
    const std::string& name,
    const std::string& language,
    const std::string& license,
    const std::string& copyright_notice,
    const std::vector<BibleVerseInput>& verses,
    bool replace_existing) {
    if (!db_ || abbreviation.empty() || verses.empty()) return 0;

    std::string upper_abbrev = abbreviation;
    std::transform(upper_abbrev.begin(), upper_abbrev.end(), upper_abbrev.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    const std::string bible_id = "bible_" + upper_abbrev;

    Transaction txn(*this);
    if (!txn) return 0;

    // Runs one statement bound to (?1 = text) and finalizes it.
    const auto run = [this](const char* sql, const std::string& arg) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return false;
        sqlite3_bind_text(st, 1, arg.c_str(), -1, SQLITE_TRANSIENT);
        const bool ok = step_done(st);
        sqlite3_finalize(st);
        return ok;
    };

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO bibles (id, abbreviation, name, language, license, copyright_notice) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6) "
            "ON CONFLICT(abbreviation) DO UPDATE SET name = excluded.name, license = excluded.license;",
            -1,
            &stmt,
            nullptr) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_text(stmt, 1, bible_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, upper_abbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, language.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, license.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, copyright_notice.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok_bible = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok_bible) return 0;

    // Fetch canonical bible_id (in case an existing abbreviation conflicted)
    std::string actual_id = bible_id;
    if (sqlite3_prepare_v2(db_, "SELECT id FROM bibles WHERE UPPER(abbreviation) = UPPER(?1);", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, upper_abbrev.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) actual_id = col_text(stmt, 0);
        sqlite3_finalize(stmt);
    }

    if (replace_existing &&
        (!run("DELETE FROM bible_verses_fts WHERE rowid IN (SELECT id FROM bible_verses WHERE bible_id = ?1);", actual_id) ||
         !run("DELETE FROM bible_verses WHERE bible_id = ?1;", actual_id))) {
        return 0;
    }

    VerseWriter writer(db_);
    bool ok = writer.ready();
    int32_t count = 0;
    for (size_t i = 0; ok && i < verses.size(); ++i) {
        const int rc = writer.write(actual_id, verses[i]);
        note_write_result(rc);
        ok = rc == SQLITE_OK;
        ++count;
    }

    return ok && txn.commit() ? count : 0;
}

std::optional<std::string> Database::insert_scripture_into_schedule(
    const std::string& schedule_id,
    const ScriptureLookupResult& lookup,
    int32_t insert_index) {
    if (!db_ || schedule_id.empty() || lookup.verses.empty()) return std::nullopt;

    Transaction txn(*this);
    if (!txn) return std::nullopt;

    const std::string item_id = make_uid("scr");
    const std::string sched_item_id = make_uid("si");

    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write(
            "INSERT INTO items (id, library_id, kind, title, author) VALUES (?1, 'lib_scripture', 'scripture', ?2, ?3);",
            &stmt)) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, lookup.reference.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, lookup.bible_abbrev.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok_item = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok_item) return std::nullopt;

    if (!prepare_write(
            "INSERT INTO slides (id, item_id, sort_order, group_label, group_color, plain_text, notes) "
            "VALUES (?1, ?2, ?3, ?4, '#D97706', ?5, ?6);",
            &stmt)) {
        return std::nullopt;
    }
    for (size_t i = 0; i < lookup.verses.size(); ++i) {
        const auto& [vnum, vtext] = lookup.verses[i];
        const std::string slide_id = make_uid("sl");
        const std::string label = "Scripture v" + std::to_string(vnum);
        const std::string formatted = std::to_string(vnum) + "  " + vtext;

        sqlite3_reset(stmt);
        sqlite3_bind_text(stmt, 1, slide_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, static_cast<int>(i));
        sqlite3_bind_text(stmt, 4, label.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, formatted.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 6, lookup.reference.c_str(), -1, SQLITE_TRANSIENT);
        if (!step_done(stmt)) {
            sqlite3_finalize(stmt);
            return std::nullopt;
        }
    }
    sqlite3_finalize(stmt);

    auto current = list_schedule_entries(schedule_id);
    int32_t target_order = static_cast<int32_t>(current.size());
    if (insert_index >= 0 && insert_index < target_order) {
        target_order = insert_index;
    }

    if (!prepare_write(
            "INSERT INTO schedule_items (id, schedule_id, item_id, entry_kind, display_title, sort_order) "
            "VALUES (?1, ?2, ?3, 'scripture', ?4, ?5);",
            &stmt)) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, sched_item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, lookup.reference.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 5, target_order);
    const bool ok_si = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok_si) return std::nullopt;

    // Re-number contiguous 0..N sort_order values atomically
    ScheduleEntry inserted;
    inserted.id = sched_item_id;
    current.insert(current.begin() + target_order, std::move(inserted));
    sqlite3_stmt* upd = nullptr;
    if (!prepare_write("UPDATE schedule_items SET sort_order = ?1 WHERE id = ?2;", &upd)) {
        return std::nullopt;
    }
    for (int32_t i = 0; i < static_cast<int32_t>(current.size()); ++i) {
        sqlite3_reset(upd);
        sqlite3_bind_int(upd, 1, i);
        sqlite3_bind_text(upd, 2, current[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        if (!step_done(upd)) {
            sqlite3_finalize(upd);
            return std::nullopt;
        }
    }
    sqlite3_finalize(upd);

    if (!txn.commit()) return std::nullopt;
    ++slides_generation_;
    return item_id;
}

std::vector<InstalledBibleRecord> Database::list_installed_bibles() const {
    std::vector<InstalledBibleRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT b.abbreviation, b.name, b.license, b.copyright_notice, COUNT(v.id) "
        "FROM bibles b LEFT JOIN bible_verses v ON v.bible_id = b.id "
        "GROUP BY b.id ORDER BY b.rowid ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        InstalledBibleRecord r;
        r.abbreviation = col_text(stmt, 0);
        r.name = col_text(stmt, 1);
        r.license = col_text(stmt, 2);
        r.copyright_notice = col_text(stmt, 3);
        r.verse_count = sqlite3_column_int(stmt, 4);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::save_journal(const JournalState& state) {
    if (!db_) return false;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO live_state_journal "
        "(slot, workspace_mode, active_schedule_id, live_item_id, live_slide_index, "
        " preview_item_id, preview_slide_index, active_media_path, cleared_layers_mask, is_blackout, is_logo_active, "
        " announcement_text, active_message_text, message_expires_at_ms, mask_enabled, live_video_input_enabled, "
        " timers_state, updated_at) "
        "VALUES (1, ?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16, datetime('now')) "
        "ON CONFLICT(slot) DO UPDATE SET "
        " workspace_mode = excluded.workspace_mode, "
        " active_schedule_id = excluded.active_schedule_id, "
        " live_item_id = excluded.live_item_id, "
        " live_slide_index = excluded.live_slide_index, "
        " preview_item_id = excluded.preview_item_id, "
        " preview_slide_index = excluded.preview_slide_index, "
        " active_media_path = excluded.active_media_path, "
        " cleared_layers_mask = excluded.cleared_layers_mask, "
        " is_blackout = excluded.is_blackout, "
        " is_logo_active = excluded.is_logo_active, "
        " announcement_text = excluded.announcement_text, "
        " active_message_text = excluded.active_message_text, "
        " message_expires_at_ms = excluded.message_expires_at_ms, "
        " mask_enabled = excluded.mask_enabled, "
        " live_video_input_enabled = excluded.live_video_input_enabled, "
        " timers_state = excluded.timers_state, "
        " updated_at = datetime('now');";

    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        note_write_result(sqlite3_errcode(db_));
        return false;
    }
    const char* mode_str = (state.workspace_mode == PREZENT_WORKSPACE_CLASSIC) ? "classic" : "studio";
    sqlite3_bind_text(stmt, 1, mode_str, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, state.active_schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, state.live_item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, state.live_slide_index);
    sqlite3_bind_text(stmt, 5, state.preview_item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 6, state.preview_slide_index);
    sqlite3_bind_text(stmt, 7, state.active_media_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 8, static_cast<int>(state.cleared_layers_mask));
    sqlite3_bind_int(stmt, 9, state.is_blackout ? 1 : 0);
    sqlite3_bind_int(stmt, 10, state.is_logo_active ? 1 : 0);
    sqlite3_bind_text(stmt, 11, state.announcement_text.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 12, state.active_message_text.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 13, state.message_expires_at_ms);
    sqlite3_bind_int(stmt, 14, state.mask_enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 15, state.live_video_input_enabled ? 1 : 0);
    sqlite3_bind_text(stmt, 16, state.timers_state.c_str(), -1, SQLITE_TRANSIENT);

    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

std::optional<JournalState> Database::load_journal() const {
    if (!db_) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT workspace_mode, active_schedule_id, live_item_id, live_slide_index, "
        "       preview_item_id, preview_slide_index, COALESCE(active_media_path, ''), "
        "       cleared_layers_mask, is_blackout, is_logo_active, "
        "       announcement_text, active_message_text, message_expires_at_ms, mask_enabled, "
        "       live_video_input_enabled, timers_state "
        "FROM live_state_journal WHERE slot = 1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    std::optional<JournalState> res;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        JournalState s;
        s.workspace_mode = (col_text(stmt, 0) == "classic") ? PREZENT_WORKSPACE_CLASSIC : PREZENT_WORKSPACE_STUDIO;
        s.active_schedule_id = col_text(stmt, 1);
        s.live_item_id = col_text(stmt, 2);
        s.live_slide_index = sqlite3_column_int(stmt, 3);
        s.preview_item_id = col_text(stmt, 4);
        s.preview_slide_index = sqlite3_column_int(stmt, 5);
        s.active_media_path = col_text(stmt, 6);
        s.cleared_layers_mask = static_cast<uint32_t>(sqlite3_column_int(stmt, 7));
        s.is_blackout = sqlite3_column_int(stmt, 8) != 0;
        s.is_logo_active = sqlite3_column_int(stmt, 9) != 0;
        s.announcement_text = col_text(stmt, 10);
        s.active_message_text = col_text(stmt, 11);
        s.message_expires_at_ms = sqlite3_column_int64(stmt, 12);
        s.mask_enabled = sqlite3_column_int(stmt, 13) != 0;
        s.live_video_input_enabled = sqlite3_column_int(stmt, 14) != 0;
        s.timers_state = col_text(stmt, 15);
        res = std::move(s);
    }
    sqlite3_finalize(stmt);
    return res;
}

namespace {

PrezentThemeLayoutStyle parse_layout_style(const std::string& s) {
    if (s == "lower_third") return PREZENT_THEME_LOWER_THIRD;
    if (s == "scripture") return PREZENT_THEME_SCRIPTURE;
    return PREZENT_THEME_FULLSCREEN;
}

const char* layout_style_str(PrezentThemeLayoutStyle st) {
    if (st == PREZENT_THEME_LOWER_THIRD) return "lower_third";
    if (st == PREZENT_THEME_SCRIPTURE) return "scripture";
    return "fullscreen";
}

PrezentTextAlign parse_text_align(const std::string& s) {
    if (s == "left") return PREZENT_TEXT_ALIGN_LEFT;
    if (s == "right") return PREZENT_TEXT_ALIGN_RIGHT;
    return PREZENT_TEXT_ALIGN_CENTER;
}

const char* text_align_str(PrezentTextAlign a) {
    if (a == PREZENT_TEXT_ALIGN_LEFT) return "left";
    if (a == PREZENT_TEXT_ALIGN_RIGHT) return "right";
    return "center";
}

PrezentVerticalAlign parse_valign(const std::string& s) {
    if (s == "top") return PREZENT_VALIGN_TOP;
    if (s == "bottom") return PREZENT_VALIGN_BOTTOM;
    return PREZENT_VALIGN_MIDDLE;
}

const char* valign_str(PrezentVerticalAlign a) {
    if (a == PREZENT_VALIGN_TOP) return "top";
    if (a == PREZENT_VALIGN_BOTTOM) return "bottom";
    return "middle";
}

ThemeRecord read_theme_row(sqlite3_stmt* stmt) {
    ThemeRecord t;
    t.id = col_text(stmt, 0);
    t.name = col_text(stmt, 1);
    t.layout_style = parse_layout_style(col_text(stmt, 2));
    t.font_size_ratio = static_cast<float>(sqlite3_column_double(stmt, 3));
    t.text_color = col_text(stmt, 4);
    t.scrim_color = col_text(stmt, 5);
    t.transparent_bg = sqlite3_column_int(stmt, 6) != 0;
    t.draw_shadow = sqlite3_column_int(stmt, 7) != 0;
    t.source_origin = col_text(stmt, 8);
    t.font_family = col_text(stmt, 9);
    if (t.font_family.empty()) t.font_family = "System Sans";
    t.font_weight = sqlite3_column_int(stmt, 10);
    if (t.font_weight <= 0) t.font_weight = 700;
    t.text_align = parse_text_align(col_text(stmt, 11));
    t.vertical_align = parse_valign(col_text(stmt, 12));
    t.line_spacing_ratio = static_cast<float>(sqlite3_column_double(stmt, 13));
    if (t.line_spacing_ratio <= 0.1f) t.line_spacing_ratio = 1.28f;
    t.box_x = static_cast<float>(sqlite3_column_double(stmt, 14));
    t.box_y = static_cast<float>(sqlite3_column_double(stmt, 15));
    t.box_w = static_cast<float>(sqlite3_column_double(stmt, 16));
    t.box_h = static_cast<float>(sqlite3_column_double(stmt, 17));
    if (t.box_w <= 0.05f) { t.box_x = 0.09f; t.box_w = 0.82f; }
    if (t.box_h <= 0.05f) { t.box_y = 0.12f; t.box_h = 0.76f; }
    t.outline_color = col_text(stmt, 18);
    if (t.outline_color.empty()) t.outline_color = "#000000";
    t.outline_width = static_cast<float>(sqlite3_column_double(stmt, 19));
    t.shadow_color = col_text(stmt, 20);
    if (t.shadow_color.empty()) t.shadow_color = "#000000B8";
    t.shadow_offset_x = static_cast<float>(sqlite3_column_double(stmt, 21));
    t.shadow_offset_y = static_cast<float>(sqlite3_column_double(stmt, 22));
    t.background_color = col_text(stmt, 23);
    if (t.background_color.empty()) t.background_color = "#0B0D12";
    t.background_media_path = col_text(stmt, 24);
    t.uppercase = sqlite3_column_int(stmt, 25) != 0;
    const double sec_ratio = sqlite3_column_double(stmt, 26);
    t.secondary_font_size_ratio = (sec_ratio >= 0.015 && sec_ratio <= 0.20)
        ? static_cast<float>(sec_ratio)
        : 0.044f;
    t.secondary_text_color = col_text(stmt, 27);
    if (t.secondary_text_color.empty()) t.secondary_text_color = "#67E8F9";
    return t;
}

std::string serialize_group_sequence_json(const std::vector<std::string>& groups) {
    std::string out = "[";
    for (size_t i = 0; i < groups.size(); ++i) {
        if (i > 0) out += ",";
        out += "\"";
        for (char c : groups[i]) {
            if (c == '"' || c == '\\') out.push_back('\\');
            if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
        }
        out += "\"";
    }
    out += "]";
    return out;
}

std::vector<std::string> parse_group_sequence_json(const std::string& json) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < json.size()) {
        while (i < json.size() && json[i] != '"') ++i;
        if (i >= json.size()) break;
        ++i;
        std::string item;
        while (i < json.size()) {
            char c = json[i++];
            if (c == '\\' && i < json.size()) {
                item.push_back(json[i++]);
            } else if (c == '"') {
                break;
            } else {
                item.push_back(c);
            }
        }
        if (!item.empty()) out.push_back(std::move(item));
    }
    return out;
}

constexpr const char* kThemeSelectColumns =
    "id, name, layout_style, font_size_ratio, text_color, scrim_color, transparent_bg, draw_shadow, source_origin, "
    "font_family, font_weight, text_align, vertical_align, line_spacing_ratio, box_x, box_y, box_w, box_h, "
    "outline_color, outline_width, shadow_color, shadow_offset_x, shadow_offset_y, background_color, background_media_path, uppercase, "
    "secondary_font_size_ratio, secondary_text_color";

} // namespace

std::vector<ThemeRecord> Database::list_themes() const {
    std::vector<ThemeRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const std::string sql = std::string("SELECT ") + kThemeSelectColumns + " FROM themes ORDER BY name ASC;";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        out.push_back(read_theme_row(stmt));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::optional<ThemeRecord> Database::get_theme(const std::string& theme_id) const {
    if (!db_ || theme_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    const std::string sql = std::string("SELECT ") + kThemeSelectColumns + " FROM themes WHERE id = ?1;";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_text(stmt, 1, theme_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<ThemeRecord> res;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        res = read_theme_row(stmt);
    }
    sqlite3_finalize(stmt);
    return res;
}

std::optional<std::string> Database::upsert_theme_returning_id(const ThemeRecord& theme) {
    if (!db_ || theme.name.empty()) return std::nullopt;
    const std::string id = theme.id.empty() ? make_uid("theme") : theme.id;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO themes ("
        "id, name, layout_style, font_size_ratio, text_color, scrim_color, transparent_bg, draw_shadow, source_origin, "
        "font_family, font_weight, text_align, vertical_align, line_spacing_ratio, box_x, box_y, box_w, box_h, "
        "outline_color, outline_width, shadow_color, shadow_offset_x, shadow_offset_y, background_color, background_media_path, uppercase, "
        "secondary_font_size_ratio, secondary_text_color"
        ") VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19,?20,?21,?22,?23,?24,?25,?26,?27,?28) "
        "ON CONFLICT(id) DO UPDATE SET "
        "name=excluded.name, layout_style=excluded.layout_style, font_size_ratio=excluded.font_size_ratio, "
        "text_color=excluded.text_color, scrim_color=excluded.scrim_color, transparent_bg=excluded.transparent_bg, "
        "draw_shadow=excluded.draw_shadow, font_family=excluded.font_family, font_weight=excluded.font_weight, "
        "text_align=excluded.text_align, vertical_align=excluded.vertical_align, line_spacing_ratio=excluded.line_spacing_ratio, "
        "box_x=excluded.box_x, box_y=excluded.box_y, box_w=excluded.box_w, box_h=excluded.box_h, "
        "outline_color=excluded.outline_color, outline_width=excluded.outline_width, shadow_color=excluded.shadow_color, "
        "shadow_offset_x=excluded.shadow_offset_x, shadow_offset_y=excluded.shadow_offset_y, "
        "background_color=excluded.background_color, background_media_path=excluded.background_media_path, uppercase=excluded.uppercase, "
        "secondary_font_size_ratio=excluded.secondary_font_size_ratio, secondary_text_color=excluded.secondary_text_color;";
    if (!prepare_write(sql, &stmt)) return std::nullopt;
    const std::string ff = theme.font_family.empty() ? "System Sans" : theme.font_family;
    const std::string tc = theme.text_color.empty() ? "#F8FAFC" : theme.text_color;
    const std::string oc = theme.outline_color.empty() ? "#000000" : theme.outline_color;
    const std::string shc = theme.shadow_color.empty() ? "#000000B8" : theme.shadow_color;
    const std::string sc = theme.scrim_color.empty() ? "#00000000" : theme.scrim_color;
    const std::string bgc = theme.background_color.empty() ? "#0B0D12" : theme.background_color;
    const std::string sec_tc = theme.secondary_text_color.empty() ? "#67E8F9" : theme.secondary_text_color;
    const float sec_ratio = (theme.secondary_font_size_ratio >= 0.015f && theme.secondary_font_size_ratio <= 0.20f)
        ? theme.secondary_font_size_ratio
        : 0.044f;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, theme.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, layout_style_str(theme.layout_style), -1, SQLITE_STATIC);
    sqlite3_bind_double(stmt, 4, static_cast<double>(std::clamp(theme.font_size_ratio, 0.015f, 0.25f)));
    sqlite3_bind_text(stmt, 5, tc.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, sc.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 7, theme.transparent_bg ? 1 : 0);
    sqlite3_bind_int(stmt, 8, theme.draw_shadow ? 1 : 0);
    sqlite3_bind_text(stmt, 9, theme.source_origin.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 10, ff.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 11, std::clamp(theme.font_weight, 100, 900));
    sqlite3_bind_text(stmt, 12, text_align_str(theme.text_align), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 13, valign_str(theme.vertical_align), -1, SQLITE_STATIC);
    sqlite3_bind_double(stmt, 14, static_cast<double>(std::clamp(theme.line_spacing_ratio, 0.8f, 2.8f)));
    sqlite3_bind_double(stmt, 15, static_cast<double>(std::clamp(theme.box_x, 0.0f, 0.90f)));
    sqlite3_bind_double(stmt, 16, static_cast<double>(std::clamp(theme.box_y, 0.0f, 0.90f)));
    sqlite3_bind_double(stmt, 17, static_cast<double>(std::clamp(theme.box_w, 0.10f, 1.0f)));
    sqlite3_bind_double(stmt, 18, static_cast<double>(std::clamp(theme.box_h, 0.08f, 1.0f)));
    sqlite3_bind_text(stmt, 19, oc.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 20, static_cast<double>(std::clamp(theme.outline_width, 0.0f, 16.0f)));
    sqlite3_bind_text(stmt, 21, shc.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 22, static_cast<double>(std::clamp(theme.shadow_offset_x, -24.0f, 24.0f)));
    sqlite3_bind_double(stmt, 23, static_cast<double>(std::clamp(theme.shadow_offset_y, -24.0f, 24.0f)));
    sqlite3_bind_text(stmt, 24, bgc.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 25, theme.background_media_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 26, theme.uppercase ? 1 : 0);
    sqlite3_bind_double(stmt, 27, static_cast<double>(sec_ratio));
    sqlite3_bind_text(stmt, 28, sec_tc.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok) return std::nullopt;
    ++slides_generation_;
    return id;
}

bool Database::upsert_theme(const ThemeRecord& theme) {
    return upsert_theme_returning_id(theme).has_value();
}

bool Database::delete_theme(const std::string& theme_id) {
    if (!db_ || theme_id.empty()) return false;
    // Essential built-in themes cannot be deleted so Looks and defaults always stay valid.
    if (theme_id == "theme_fullscreen" || theme_id == "theme_lower_third" || theme_id == "theme_scripture") {
        return false;
    }
    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* st = nullptr;
    if (prepare_write("UPDATE items SET default_theme_id = '' WHERE default_theme_id = ?1;", &st)) {
        sqlite3_bind_text(st, 1, theme_id.c_str(), -1, SQLITE_TRANSIENT);
        step_done(st);
        sqlite3_finalize(st);
    }
    if (prepare_write("UPDATE look_screen_rules SET override_theme_id = 'theme_fullscreen' WHERE override_theme_id = ?1;", &st)) {
        sqlite3_bind_text(st, 1, theme_id.c_str(), -1, SQLITE_TRANSIENT);
        step_done(st);
        sqlite3_finalize(st);
    }
    if (!prepare_write("DELETE FROM themes WHERE id = ?1;", &st)) return false;
    sqlite3_bind_text(st, 1, theme_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(st) && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    if (!ok) return false;
    ++slides_generation_;
    return txn.commit();
}

bool Database::set_item_default_theme(const std::string& item_id, const std::string& theme_id) {
    if (!db_ || item_id.empty()) return false;
    if (!theme_id.empty() && !get_theme(theme_id).has_value()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE items SET default_theme_id = ?1, updated_at = datetime('now') WHERE id = ?2;", &stmt)) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, theme_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt) && sqlite3_changes(db_) > 0;
    sqlite3_finalize(stmt);
    if (ok) ++slides_generation_;
    return ok;
}

bool Database::set_schedule_items_theme(const std::string& schedule_id, const std::string& theme_id) {
    if (!db_ || schedule_id.empty()) return false;
    if (!theme_id.empty() && !get_theme(theme_id).has_value()) return false;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "UPDATE items SET default_theme_id = ?1, updated_at = datetime('now') "
        "WHERE id IN (SELECT item_id FROM schedule_items WHERE schedule_id = ?2 AND item_id IS NOT NULL);";
    if (!prepare_write(sql, &stmt)) return false;
    sqlite3_bind_text(stmt, 1, theme_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    if (ok) ++slides_generation_;
    return ok;
}

std::vector<SongArrangementRecord> Database::list_item_arrangements(const std::string& item_id) const {
    std::vector<SongArrangementRecord> out;
    if (!db_ || item_id.empty()) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, item_id, name, group_sequence_json, is_default, sort_order "
        "FROM song_arrangements WHERE item_id = ?1 ORDER BY sort_order ASC, name ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        SongArrangementRecord r;
        r.id = col_text(stmt, 0);
        r.item_id = col_text(stmt, 1);
        r.name = col_text(stmt, 2);
        r.group_sequence = parse_group_sequence_json(col_text(stmt, 3));
        r.is_default = sqlite3_column_int(stmt, 4) != 0;
        r.sort_order = sqlite3_column_int(stmt, 5);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::optional<SongArrangementRecord> Database::get_arrangement(const std::string& arrangement_id) const {
    if (!db_ || arrangement_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, item_id, name, group_sequence_json, is_default, sort_order "
        "FROM song_arrangements WHERE id = ?1 LIMIT 1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_text(stmt, 1, arrangement_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<SongArrangementRecord> out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        SongArrangementRecord r;
        r.id = col_text(stmt, 0);
        r.item_id = col_text(stmt, 1);
        r.name = col_text(stmt, 2);
        r.group_sequence = parse_group_sequence_json(col_text(stmt, 3));
        r.is_default = sqlite3_column_int(stmt, 4) != 0;
        r.sort_order = sqlite3_column_int(stmt, 5);
        out = std::move(r);
    }
    sqlite3_finalize(stmt);
    return out;
}

std::optional<std::string> Database::upsert_item_arrangement(const SongArrangementRecord& arr) {
    if (!db_ || arr.item_id.empty() || arr.name.empty()) return std::nullopt;
    if (!get_item_title(arr.item_id)) return std::nullopt;
    const std::string id = arr.id.empty() ? make_uid("arr") : arr.id;
    const std::string seq_json = serialize_group_sequence_json(arr.group_sequence);

    Transaction txn(*this);
    if (!txn) return std::nullopt;
    if (arr.is_default) {
        sqlite3_stmt* clr = nullptr;
        if (prepare_write("UPDATE song_arrangements SET is_default = 0 WHERE item_id = ?1;", &clr)) {
            sqlite3_bind_text(clr, 1, arr.item_id.c_str(), -1, SQLITE_TRANSIENT);
            step_done(clr);
            sqlite3_finalize(clr);
        }
    }
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO song_arrangements (id, item_id, name, group_sequence_json, is_default, sort_order) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6) "
        "ON CONFLICT(id) DO UPDATE SET name = excluded.name, group_sequence_json = excluded.group_sequence_json, "
        "is_default = excluded.is_default, sort_order = excluded.sort_order;";
    if (!prepare_write(sql, &stmt)) return std::nullopt;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, arr.item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, arr.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, seq_json.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 5, arr.is_default ? 1 : 0);
    sqlite3_bind_int(stmt, 6, arr.sort_order);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok || !txn.commit()) return std::nullopt;
    ++slides_generation_;
    return id;
}

bool Database::delete_item_arrangement(const std::string& arrangement_id) {
    if (!db_ || arrangement_id.empty()) return false;
    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* st = nullptr;
    if (prepare_write("UPDATE schedule_items SET arrangement_id = '' WHERE arrangement_id = ?1;", &st)) {
        sqlite3_bind_text(st, 1, arrangement_id.c_str(), -1, SQLITE_TRANSIENT);
        step_done(st);
        sqlite3_finalize(st);
    }
    if (!prepare_write("DELETE FROM song_arrangements WHERE id = ?1;", &st)) return false;
    sqlite3_bind_text(st, 1, arrangement_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(st) && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    if (!ok || !txn.commit()) return false;
    ++slides_generation_;
    return true;
}

bool Database::set_schedule_item_arrangement(
    const std::string& schedule_id,
    const std::string& item_id,
    const std::string& arrangement_id) {
    if (!db_ || item_id.empty()) return false;
    if (!arrangement_id.empty()) {
        auto arr = get_arrangement(arrangement_id);
        if (!arr || arr->item_id != item_id) return false;
    }
    Transaction txn(*this);
    if (!txn) return false;
    // Update active schedule row if this item is in the schedule
    if (!schedule_id.empty()) {
        sqlite3_stmt* st = nullptr;
        if (prepare_write(
                "UPDATE schedule_items SET arrangement_id = ?1 WHERE schedule_id = ?2 AND item_id = ?3;",
                &st)) {
            sqlite3_bind_text(st, 1, arrangement_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 2, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 3, item_id.c_str(), -1, SQLITE_TRANSIENT);
            step_done(st);
            sqlite3_finalize(st);
        }
    }
    // Also update is_default on song_arrangements so library-level previews & restarts honor the selection!
    {
        sqlite3_stmt* clr = nullptr;
        if (prepare_write("UPDATE song_arrangements SET is_default = 0 WHERE item_id = ?1;", &clr)) {
            sqlite3_bind_text(clr, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
            step_done(clr);
            sqlite3_finalize(clr);
        }
        if (!arrangement_id.empty()) {
            sqlite3_stmt* setd = nullptr;
            if (prepare_write("UPDATE song_arrangements SET is_default = 1 WHERE id = ?1;", &setd)) {
                sqlite3_bind_text(setd, 1, arrangement_id.c_str(), -1, SQLITE_TRANSIENT);
                step_done(setd);
                sqlite3_finalize(setd);
            }
        }
    }
    ++slides_generation_;
    return txn.commit();
}

std::string Database::get_schedule_item_arrangement(const std::string& schedule_id, const std::string& item_id) const {
    if (!db_ || item_id.empty()) return {};
    if (!schedule_id.empty()) {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(
                db_,
                "SELECT COALESCE(arrangement_id, '') FROM schedule_items "
                "WHERE schedule_id = ?1 AND item_id = ?2 AND arrangement_id != '' LIMIT 1;",
                -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
            std::string found;
            if (sqlite3_step(stmt) == SQLITE_ROW) found = col_text(stmt, 0);
            sqlite3_finalize(stmt);
            if (!found.empty()) return found;
        }
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(
            db_,
            "SELECT id FROM song_arrangements WHERE item_id = ?1 AND is_default = 1 LIMIT 1;",
            -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
        std::string found;
        if (sqlite3_step(stmt) == SQLITE_ROW) found = col_text(stmt, 0);
        sqlite3_finalize(stmt);
        return found;
    }
    return {};
}

std::vector<ScreenRecord> Database::list_screens() const {
    std::vector<ScreenRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, name, role, display_index, width, height FROM screens ORDER BY sort_order ASC;", -1, &stmt, nullptr) != SQLITE_OK) {
        return out;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ScreenRecord s;
        s.id = col_text(stmt, 0);
        s.name = col_text(stmt, 1);
        s.role = col_text(stmt, 2);
        s.display_index = sqlite3_column_int(stmt, 3);
        s.width = static_cast<uint32_t>(sqlite3_column_int(stmt, 4));
        s.height = static_cast<uint32_t>(sqlite3_column_int(stmt, 5));
        out.push_back(std::move(s));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::set_screen_display_index(const std::string& screen_id, int32_t display_index) {
    if (!db_ || screen_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE screens SET display_index = ?1 WHERE id = ?2;", &stmt)) {
        return false;
    }
    sqlite3_bind_int(stmt, 1, display_index);
    sqlite3_bind_text(stmt, 2, screen_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    const int changes = sqlite3_changes(db_);
    sqlite3_finalize(stmt);
    return ok && changes > 0;
}

std::vector<LookRecord> Database::list_looks() const {
    std::vector<LookRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, name, is_active FROM audience_looks ORDER BY rowid ASC;", -1, &stmt, nullptr) != SQLITE_OK) {
        return out;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        LookRecord l;
        l.id = col_text(stmt, 0);
        l.name = col_text(stmt, 1);
        l.is_active = sqlite3_column_int(stmt, 2) != 0;
        out.push_back(std::move(l));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::set_active_look(const std::string& look_id) {
    if (!db_ || look_id.empty()) return false;
    Transaction txn(*this);
    if (!txn || !exec_sql("UPDATE audience_looks SET is_active = 0;")) return false;
    sqlite3_stmt* stmt = nullptr;
    bool ok = false;
    if (prepare_write("UPDATE audience_looks SET is_active = 1 WHERE id = ?1;", &stmt)) {
        sqlite3_bind_text(stmt, 1, look_id.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(stmt) && sqlite3_changes(db_) > 0;
        sqlite3_finalize(stmt);
    }
    return ok && txn.commit();
}

std::optional<LookScreenRuleRecord> Database::get_look_rule(const std::string& look_id, const std::string& screen_id) const {
    if (!db_ || look_id.empty() || screen_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT look_id, screen_id, layers_mask, override_theme_id "
        "FROM look_screen_rules WHERE look_id = ?1 AND screen_id = ?2;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_text(stmt, 1, look_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, screen_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<LookScreenRuleRecord> res;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        LookScreenRuleRecord r;
        r.look_id = col_text(stmt, 0);
        r.screen_id = col_text(stmt, 1);
        r.layers_mask = static_cast<uint32_t>(sqlite3_column_int(stmt, 2));
        r.override_theme_id = col_text(stmt, 3);
        res = std::move(r);
    }
    sqlite3_finalize(stmt);
    return res;
}

std::vector<LookScreenRuleRecord> Database::list_look_rules() const {
    std::vector<LookScreenRuleRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT look_id, screen_id, layers_mask, override_theme_id FROM look_screen_rules;", -1, &stmt, nullptr) != SQLITE_OK) {
        return out;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        LookScreenRuleRecord r;
        r.look_id = col_text(stmt, 0);
        r.screen_id = col_text(stmt, 1);
        r.layers_mask = static_cast<uint32_t>(sqlite3_column_int(stmt, 2));
        r.override_theme_id = col_text(stmt, 3);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<TimerRecord> Database::list_timers() const {
    std::vector<TimerRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, name, kind, duration_seconds, allow_overrun FROM timers ORDER BY rowid ASC;", -1, &stmt, nullptr) != SQLITE_OK) {
        return out;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        TimerRecord t;
        t.id = col_text(stmt, 0);
        t.name = col_text(stmt, 1);
        t.kind = (col_text(stmt, 2) == "elapsed") ? PREZENT_TIMER_ELAPSED : PREZENT_TIMER_COUNTDOWN;
        t.duration_seconds = sqlite3_column_int(stmt, 3);
        t.allow_overrun = sqlite3_column_int(stmt, 4) != 0;
        out.push_back(std::move(t));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::update_timer_duration(const std::string& timer_id, int32_t duration_seconds) {
    if (!db_ || timer_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE timers SET duration_seconds = ?1 WHERE id = ?2;", &stmt)) return false;
    sqlite3_bind_int(stmt, 1, duration_seconds);
    sqlite3_bind_text(stmt, 2, timer_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<PropRecord> Database::list_props() const {
    std::vector<PropRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT id, name, text_content, position, bg_color, text_color, is_active, source_origin FROM props ORDER BY rowid ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        PropRecord p;
        p.id = col_text(stmt, 0);
        p.name = col_text(stmt, 1);
        p.text_content = col_text(stmt, 2);
        p.position = col_text(stmt, 3);
        p.bg_color = col_text(stmt, 4);
        p.text_color = col_text(stmt, 5);
        p.is_active = sqlite3_column_int(stmt, 6) != 0;
        p.source_origin = col_text(stmt, 7);
        out.push_back(std::move(p));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::set_prop_active(const std::string& prop_id, bool active) {
    if (!db_ || prop_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE props SET is_active = ?1 WHERE id = ?2;", &stmt)) return false;
    sqlite3_bind_int(stmt, 1, active ? 1 : 0);
    sqlite3_bind_text(stmt, 2, prop_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt) && sqlite3_changes(db_) > 0;
    sqlite3_finalize(stmt);
    return ok;
}

std::optional<std::string> Database::upsert_prop(const PropRecord& prop) {
    if (!db_ || prop.name.empty()) return std::nullopt;
    const std::string id = prop.id.empty() ? make_uid("prop") : prop.id;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO props (id, name, text_content, position, bg_color, text_color, is_active, source_origin) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8) "
        "ON CONFLICT(id) DO UPDATE SET name = excluded.name, text_content = excluded.text_content, "
        "position = excluded.position, is_active = excluded.is_active;";
    if (!prepare_write(sql, &stmt)) return std::nullopt;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, prop.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, prop.text_content.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, prop.position.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, prop.bg_color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, prop.text_color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 7, prop.is_active ? 1 : 0);
    sqlite3_bind_text(stmt, 8, prop.source_origin.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok ? std::optional<std::string>(id) : std::nullopt;
}

std::vector<StageLayoutRecord> Database::list_stage_layouts() const {
    std::vector<StageLayoutRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, name, show_current_slide, show_next_slide, show_notes, show_clock, show_timer, show_stage_message, is_active, source_origin, COALESCE(layout_json, '') "
        "FROM stage_layouts ORDER BY rowid ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        StageLayoutRecord l;
        l.id = col_text(stmt, 0);
        l.name = col_text(stmt, 1);
        l.show_current_slide = sqlite3_column_int(stmt, 2) != 0;
        l.show_next_slide = sqlite3_column_int(stmt, 3) != 0;
        l.show_notes = sqlite3_column_int(stmt, 4) != 0;
        l.show_clock = sqlite3_column_int(stmt, 5) != 0;
        l.show_timer = sqlite3_column_int(stmt, 6) != 0;
        l.show_stage_message = sqlite3_column_int(stmt, 7) != 0;
        l.is_active = sqlite3_column_int(stmt, 8) != 0;
        l.source_origin = col_text(stmt, 9);
        l.layout_json = col_text(stmt, 10);
        out.push_back(std::move(l));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::upsert_stage_layout(const StageLayoutRecord& layout) {
    if (!db_ || layout.name.empty()) return false;
    const std::string id = layout.id.empty() ? make_uid("stage") : layout.id;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO stage_layouts (id, name, show_current_slide, show_next_slide, show_notes, show_clock, show_timer, show_stage_message, is_active, source_origin, layout_json) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11) "
        "ON CONFLICT(id) DO UPDATE SET name = excluded.name, show_current_slide = excluded.show_current_slide, "
        "show_next_slide = excluded.show_next_slide, show_notes = excluded.show_notes, show_clock = excluded.show_clock, "
        "show_timer = excluded.show_timer, show_stage_message = excluded.show_stage_message, is_active = excluded.is_active, "
        "layout_json = excluded.layout_json;";
    if (!prepare_write(sql, &stmt)) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, layout.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, layout.show_current_slide ? 1 : 0);
    sqlite3_bind_int(stmt, 4, layout.show_next_slide ? 1 : 0);
    sqlite3_bind_int(stmt, 5, layout.show_notes ? 1 : 0);
    sqlite3_bind_int(stmt, 6, layout.show_clock ? 1 : 0);
    sqlite3_bind_int(stmt, 7, layout.show_timer ? 1 : 0);
    sqlite3_bind_int(stmt, 8, layout.show_stage_message ? 1 : 0);
    sqlite3_bind_int(stmt, 9, layout.is_active ? 1 : 0);
    sqlite3_bind_text(stmt, 10, layout.source_origin.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 11, layout.layout_json.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<MacroRecord> Database::list_macros() const {
    std::vector<MacroRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, name, color FROM macros ORDER BY sort_order ASC, rowid ASC;", -1, &stmt, nullptr) != SQLITE_OK) {
        return out;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        MacroRecord m;
        m.id = col_text(stmt, 0);
        m.name = col_text(stmt, 1);
        m.color = col_text(stmt, 2);
        out.push_back(std::move(m));
    }
    sqlite3_finalize(stmt);

    for (auto& m : out) {
        if (sqlite3_prepare_v2(
                db_,
                "SELECT id, macro_id, sort_order, action_kind, target_id, payload "
                "FROM macro_actions WHERE macro_id = ?1 ORDER BY sort_order ASC;",
                -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, m.id.c_str(), -1, SQLITE_TRANSIENT);
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                MacroActionRecord a;
                a.id = col_text(stmt, 0);
                a.macro_id = col_text(stmt, 1);
                a.sort_order = sqlite3_column_int(stmt, 2);
                a.action_kind = col_text(stmt, 3);
                a.target_id = col_text(stmt, 4);
                a.payload = col_text(stmt, 5);
                m.actions.push_back(std::move(a));
            }
            sqlite3_finalize(stmt);
        }
    }
    return out;
}

std::optional<MacroRecord> Database::get_macro(const std::string& macro_id) const {
    if (!db_ || macro_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, name, color FROM macros WHERE id = ?1 LIMIT 1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, macro_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<MacroRecord> out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        MacroRecord m;
        m.id = col_text(stmt, 0);
        m.name = col_text(stmt, 1);
        m.color = col_text(stmt, 2);
        out = std::move(m);
    }
    sqlite3_finalize(stmt);
    if (!out) return std::nullopt;

    if (sqlite3_prepare_v2(
            db_,
            "SELECT id, macro_id, sort_order, action_kind, target_id, payload "
            "FROM macro_actions WHERE macro_id = ?1 ORDER BY sort_order ASC;",
            -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, out->id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            MacroActionRecord a;
            a.id = col_text(stmt, 0);
            a.macro_id = col_text(stmt, 1);
            a.sort_order = sqlite3_column_int(stmt, 2);
            a.action_kind = col_text(stmt, 3);
            a.target_id = col_text(stmt, 4);
            a.payload = col_text(stmt, 5);
            out->actions.push_back(std::move(a));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

bool Database::attach_macro_to_slide(const std::string& item_id, int32_t slide_index, const std::string& macro_id) {
    if (!db_ || item_id.empty() || slide_index < 0 || macro_id.empty()) return false;
    const std::string id = make_uid("sa");
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT INTO slide_actions (id, item_id, slide_index, macro_id) VALUES (?1, ?2, ?3, ?4);", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, slide_index);
    sqlite3_bind_text(stmt, 4, macro_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<std::string> Database::list_slide_macro_ids(const std::string& item_id, int32_t slide_index) const {
    std::vector<std::string> ids;
    if (!db_ || item_id.empty() || slide_index < 0) return ids;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT macro_id FROM slide_actions WHERE item_id = ?1 AND slide_index = ?2 ORDER BY rowid ASC;", -1, &stmt, nullptr) != SQLITE_OK) {
        return ids;
    }
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, slide_index);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ids.push_back(col_text(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return ids;
}

bool Database::list_slide_media_paths(std::vector<std::string>& out) const {
    if (!db_) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT DISTINCT background_media_path FROM slides WHERE background_media_path <> '';", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    int rc = SQLITE_ROW;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        out.push_back(col_text(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

std::vector<AudioBusRecord> Database::list_audio_buses() const {
    std::vector<AudioBusRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, name, channel_start, channel_count, gain_db, muted FROM audio_buses ORDER BY channel_start ASC;", -1, &stmt, nullptr) != SQLITE_OK) {
        return out;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        AudioBusRecord b;
        b.id = col_text(stmt, 0);
        b.name = col_text(stmt, 1);
        b.channel_start = sqlite3_column_int(stmt, 2);
        b.channel_count = sqlite3_column_int(stmt, 3);
        b.gain_db = static_cast<float>(sqlite3_column_double(stmt, 4));
        b.muted = sqlite3_column_int(stmt, 5) != 0;
        out.push_back(std::move(b));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::update_audio_bus(
    const std::string& bus_id,
    int32_t channel_start,
    int32_t channel_count,
    float gain_db,
    bool muted) {
    if (!db_ || bus_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write(
            "UPDATE audio_buses SET channel_start = ?, channel_count = ?, gain_db = ?, muted = ? WHERE id = ?;",
            &stmt)) {
        return false;
    }
    sqlite3_bind_int(stmt, 1, std::clamp(channel_start, 1, 64));
    sqlite3_bind_int(stmt, 2, std::clamp(channel_count, 1, 16));
    sqlite3_bind_double(stmt, 3, static_cast<double>(std::clamp(gain_db, -60.0f, 18.0f)));
    sqlite3_bind_int(stmt, 4, muted ? 1 : 0);
    sqlite3_bind_text(stmt, 5, bus_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok && sqlite3_changes(db_) > 0;
}

std::optional<std::string> Database::find_item_id_by_ccli(const std::string& ccli_number) const {
    if (!db_ || ccli_number.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(
            db_,
            "SELECT id FROM items WHERE ccli_number = ? AND ccli_number <> '' ORDER BY updated_at DESC LIMIT 1;",
            -1,
            &stmt,
            nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, ccli_number.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<std::string> found;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        found = col_text(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return found;
}

std::vector<AudioTrackRecord> Database::list_audio_tracks() const {
    std::vector<AudioTrackRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT id, playlist_name, title, file_path, bus_id, fade_ms, loop_enabled FROM audio_tracks ORDER BY sort_order ASC, rowid ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        AudioTrackRecord t;
        t.id = col_text(stmt, 0);
        t.playlist_name = col_text(stmt, 1);
        t.title = col_text(stmt, 2);
        t.file_path = col_text(stmt, 3);
        t.bus_id = col_text(stmt, 4);
        t.fade_ms = sqlite3_column_int(stmt, 5);
        t.loop_enabled = sqlite3_column_int(stmt, 6) != 0;
        out.push_back(std::move(t));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::optional<AudioTrackRecord> Database::get_audio_track(const std::string& track_id) const {
    for (auto& t : list_audio_tracks()) {
        if (t.id == track_id) return t;
    }
    return std::nullopt;
}

std::optional<std::string> Database::add_audio_track(const AudioTrackRecord& track) {
    if (!db_ || track.title.empty() || track.file_path.empty()) return std::nullopt;
    const std::string id = track.id.empty() ? make_uid("aud") : track.id;
    const std::string bus = track.bus_id.empty() ? "bus_foh" : track.bus_id;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO audio_tracks (id, playlist_name, title, file_path, bus_id, fade_ms, loop_enabled) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7);";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, track.playlist_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, track.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, track.file_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, bus.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 6, track.fade_ms);
    sqlite3_bind_int(stmt, 7, track.loop_enabled ? 1 : 0);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok ? std::optional<std::string>(id) : std::nullopt;
}

std::optional<LibraryItemRecord> Database::get_library_item(const std::string& item_id) const {
    if (!db_ || item_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT i.id, COALESCE(l.name, 'Songs'), i.kind, i.title, i.author, i.ccli_number, i.source_origin "
        "FROM items i LEFT JOIN libraries l ON l.id = i.library_id WHERE i.id = ?1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<LibraryItemRecord> out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        LibraryItemRecord r;
        r.item_id = col_text(stmt, 0);
        r.library_name = col_text(stmt, 1);
        r.kind = col_text(stmt, 2);
        r.title = col_text(stmt, 3);
        r.author = col_text(stmt, 4);
        r.ccli_number = col_text(stmt, 5);
        r.source_origin = col_text(stmt, 6);
        out = std::move(r);
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::record_ccli_usage(const std::string& item_id, const std::string& service_date_override, int32_t count) {
    if (!db_) return false;
    if (item_id.empty() || count <= 0) return true;

    // Distinguish "item does not exist / is not a song" (nothing to log -> true) from a SQLite
    // read error (I/O error, busy -> false so the caller retries later rather than dropping usage).
    sqlite3_stmt* lookup_stmt = nullptr;
    const int prep_rc = sqlite3_prepare_v2(
        db_,
        "SELECT id, kind, title, author, ccli_number FROM items WHERE id = ?1;",
        -1, &lookup_stmt, nullptr);
    if (prep_rc != SQLITE_OK) {
        note_write_result(prep_rc);
        return false;
    }
    sqlite3_bind_text(lookup_stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    const int step_rc = sqlite3_step(lookup_stmt);
    if (step_rc != SQLITE_ROW) {
        sqlite3_finalize(lookup_stmt);
        if (step_rc == SQLITE_DONE) return true;  // item does not exist
        note_write_result(step_rc);
        return false;
    }
    const std::string actual_id = col_text(lookup_stmt, 0);
    const std::string kind = col_text(lookup_stmt, 1);
    const std::string title = col_text(lookup_stmt, 2);
    const std::string author = col_text(lookup_stmt, 3);
    const std::string ccli_number = col_text(lookup_stmt, 4);
    sqlite3_finalize(lookup_stmt);
    if (kind != "song") return true;

    const std::string id = make_uid("ccli");
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO ccli_usage_log (id, item_id, song_title, author, ccli_number, service_date, display_count) "
        "VALUES (?1, ?2, ?3, ?4, ?5, COALESCE(NULLIF(?6, ''), date('now', 'localtime')), ?7) "
        "ON CONFLICT(item_id, service_date) DO UPDATE SET "
        "  display_count = display_count + excluded.display_count, "
        "  song_title = excluded.song_title, "
        "  ccli_number = excluded.ccli_number, "
        "  last_displayed_at = datetime('now');";
    if (!prepare_write(sql, &stmt)) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, actual_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, author.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, ccli_number.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, service_date_override.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 7, count);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<CcliUsageRecord> Database::list_ccli_usage() const {
    std::vector<CcliUsageRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT item_id, song_title, author, ccli_number, service_date, display_count "
        "FROM ccli_usage_log ORDER BY service_date DESC, last_displayed_at DESC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        CcliUsageRecord r;
        r.item_id = col_text(stmt, 0);
        r.song_title = col_text(stmt, 1);
        r.author = col_text(stmt, 2);
        r.ccli_number = col_text(stmt, 3);
        r.service_date = col_text(stmt, 4);
        r.display_count = sqlite3_column_int(stmt, 5);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

PrezentScreenWarpConfig Database::get_screen_warp(const std::string& screen_id) const {
    PrezentScreenWarpConfig cfg{};
    const size_t n = importers::utf8_truncated_length(screen_id, sizeof(cfg.screen_id) - 1);
    std::memcpy(cfg.screen_id, screen_id.data(), n);
    cfg.screen_id[n] = '\0';
    cfg.tl_x = 0.0f; cfg.tl_y = 0.0f;
    cfg.tr_x = 1.0f; cfg.tr_y = 0.0f;
    cfg.br_x = 1.0f; cfg.br_y = 1.0f;
    cfg.bl_x = 0.0f; cfg.bl_y = 1.0f;
    cfg.blend_gamma = 2.2f;
    cfg.led_crop_w = 1.0f;
    cfg.led_crop_h = 1.0f;

    if (!db_ || screen_id.empty()) return cfg;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT tl_x, tl_y, tr_x, tr_y, br_x, br_y, bl_x, bl_y, "
        "       blend_left, blend_right, blend_top, blend_bottom, blend_gamma, black_level_lift, "
        "       led_crop_x, led_crop_y, led_crop_w, led_crop_h "
        "FROM screen_warps WHERE screen_id = ?1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return cfg;
    sqlite3_bind_text(stmt, 1, screen_id.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        cfg.tl_x = static_cast<float>(sqlite3_column_double(stmt, 0));
        cfg.tl_y = static_cast<float>(sqlite3_column_double(stmt, 1));
        cfg.tr_x = static_cast<float>(sqlite3_column_double(stmt, 2));
        cfg.tr_y = static_cast<float>(sqlite3_column_double(stmt, 3));
        cfg.br_x = static_cast<float>(sqlite3_column_double(stmt, 4));
        cfg.br_y = static_cast<float>(sqlite3_column_double(stmt, 5));
        cfg.bl_x = static_cast<float>(sqlite3_column_double(stmt, 6));
        cfg.bl_y = static_cast<float>(sqlite3_column_double(stmt, 7));
        cfg.blend_left = static_cast<float>(sqlite3_column_double(stmt, 8));
        cfg.blend_right = static_cast<float>(sqlite3_column_double(stmt, 9));
        cfg.blend_top = static_cast<float>(sqlite3_column_double(stmt, 10));
        cfg.blend_bottom = static_cast<float>(sqlite3_column_double(stmt, 11));
        cfg.blend_gamma = static_cast<float>(sqlite3_column_double(stmt, 12));
        cfg.black_level_lift = static_cast<float>(sqlite3_column_double(stmt, 13));
        cfg.led_crop_x = static_cast<float>(sqlite3_column_double(stmt, 14));
        cfg.led_crop_y = static_cast<float>(sqlite3_column_double(stmt, 15));
        cfg.led_crop_w = static_cast<float>(sqlite3_column_double(stmt, 16));
        cfg.led_crop_h = static_cast<float>(sqlite3_column_double(stmt, 17));
    }
    sqlite3_finalize(stmt);
    return cfg;
}

bool Database::upsert_screen_warp(const PrezentScreenWarpConfig& cfg) {
    if (!db_ || cfg.screen_id[0] == '\0') return false;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO screen_warps ("
        " screen_id, tl_x, tl_y, tr_x, tr_y, br_x, br_y, bl_x, bl_y, "
        " blend_left, blend_right, blend_top, blend_bottom, blend_gamma, black_level_lift, "
        " led_crop_x, led_crop_y, led_crop_w, led_crop_h) "
        "VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19) "
        "ON CONFLICT(screen_id) DO UPDATE SET "
        " tl_x=excluded.tl_x, tl_y=excluded.tl_y, tr_x=excluded.tr_x, tr_y=excluded.tr_y, "
        " br_x=excluded.br_x, br_y=excluded.br_y, bl_x=excluded.bl_x, bl_y=excluded.bl_y, "
        " blend_left=excluded.blend_left, blend_right=excluded.blend_right, "
        " blend_top=excluded.blend_top, blend_bottom=excluded.blend_bottom, "
        " blend_gamma=excluded.blend_gamma, black_level_lift=excluded.black_level_lift, "
        " led_crop_x=excluded.led_crop_x, led_crop_y=excluded.led_crop_y, "
        " led_crop_w=excluded.led_crop_w, led_crop_h=excluded.led_crop_h;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, cfg.screen_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 2, cfg.tl_x);
    sqlite3_bind_double(stmt, 3, cfg.tl_y);
    sqlite3_bind_double(stmt, 4, cfg.tr_x);
    sqlite3_bind_double(stmt, 5, cfg.tr_y);
    sqlite3_bind_double(stmt, 6, cfg.br_x);
    sqlite3_bind_double(stmt, 7, cfg.br_y);
    sqlite3_bind_double(stmt, 8, cfg.bl_x);
    sqlite3_bind_double(stmt, 9, cfg.bl_y);
    sqlite3_bind_double(stmt, 10, cfg.blend_left);
    sqlite3_bind_double(stmt, 11, cfg.blend_right);
    sqlite3_bind_double(stmt, 12, cfg.blend_top);
    sqlite3_bind_double(stmt, 13, cfg.blend_bottom);
    sqlite3_bind_double(stmt, 14, cfg.blend_gamma > 0.1f ? cfg.blend_gamma : 2.2f);
    sqlite3_bind_double(stmt, 15, cfg.black_level_lift);
    sqlite3_bind_double(stmt, 16, cfg.led_crop_x);
    sqlite3_bind_double(stmt, 17, cfg.led_crop_y);
    sqlite3_bind_double(stmt, 18, cfg.led_crop_w > 0.01f ? cfg.led_crop_w : 1.0f);
    sqlite3_bind_double(stmt, 19, cfg.led_crop_h > 0.01f ? cfg.led_crop_h : 1.0f);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::reset_screen_warp(const std::string& screen_id) {
    if (!db_ || screen_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM screen_warps WHERE screen_id = ?1;", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, screen_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::get_setting_checked(std::string_view key, std::string& out_value, bool& out_found) const {
    out_value.clear();
    out_found = false;
    if (!db_) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT value FROM app_settings WHERE key = ?1", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, key.data(), static_cast<int>(key.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        const unsigned char* txt = sqlite3_column_text(stmt, 0);
        out_value = txt ? std::string(reinterpret_cast<const char*>(txt)) : std::string{};
        out_found = true;
        sqlite3_finalize(stmt);
        return true;
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

std::optional<std::string> Database::get_setting(std::string_view key) const {
    std::string val;
    bool found = false;
    if (get_setting_checked(key, val, found) && found) return val;
    return std::nullopt;
}

bool Database::set_setting(std::string_view key, std::string_view value) {
    if (!db_) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("INSERT INTO app_settings(key, value) VALUES(?1, ?2) ON CONFLICT(key) DO UPDATE SET value = excluded.value", &stmt)) return false;
    sqlite3_bind_text(stmt, 1, key.data(), static_cast<int>(key.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, value.data(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

std::optional<std::pair<std::string, std::string>> Database::get_schedule_metadata(const std::string& schedule_id) const {
    if (!db_ || schedule_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT name, service_date FROM schedules WHERE id = ?1 LIMIT 1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<std::pair<std::string, std::string>> out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        out = std::make_pair(col_text(stmt, 0), col_text(stmt, 1));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::update_schedule_metadata(const std::string& schedule_id, const std::string& name, const std::string& service_date) {
    if (!db_ || schedule_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE schedules SET name = ?1, service_date = ?2, updated_at = datetime('now') WHERE id = ?3;", &stmt)) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, service_date.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::clear_schedule(const std::string& schedule_id) {
    if (!db_ || schedule_id.empty()) return false;
    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("DELETE FROM schedule_items WHERE schedule_id = ?1;", &stmt)) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok && txn.commit();
}

bool Database::item_exists_with_slides(const std::string& item_id) const {
    if (!db_ || item_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT 1 FROM items i WHERE i.id = ?1 "
        "AND EXISTS (SELECT 1 FROM slides s WHERE s.item_id = i.id) LIMIT 1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool found = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return found;
}

namespace {

int32_t count_table_rows(sqlite3* db, const char* table) {
    if (!db) return 0;
    const std::string sql = std::string("SELECT COUNT(*) FROM ") + table + ";";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
    int32_t count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = static_cast<int32_t>(sqlite3_column_int64(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return count;
}

Database::BackupStats query_stats_on(sqlite3* db) {
    Database::BackupStats stats;
    if (!db) return stats;
    stats.items_count = count_table_rows(db, "items");
    stats.schedules_count = count_table_rows(db, "schedules");
    stats.screens_count = count_table_rows(db, "screens");
    stats.themes_count = count_table_rows(db, "themes");
    stats.macros_count = count_table_rows(db, "macros");
    return stats;
}

} // namespace

Database::BackupStats Database::query_backup_stats() const {
    return query_stats_on(db_);
}

bool Database::snapshot_to_file(const std::string& dest_sqlite_path, std::string* out_error) const {
    namespace fs = std::filesystem;
    const auto fail = [&](std::string msg) {
        if (out_error) *out_error = std::move(msg);
        return false;
    };
    if (!db_ || dest_sqlite_path.empty()) return fail("Database is not open or destination path is empty.");

    std::error_code ec;
    fs::remove(utf8_path(dest_sqlite_path), ec);
    fs::remove(utf8_path(dest_sqlite_path + "-wal"), ec);
    fs::remove(utf8_path(dest_sqlite_path + "-shm"), ec);

    sqlite3* dest = nullptr;
    const int open_rc = sqlite3_open_v2(
        dest_sqlite_path.c_str(),
        &dest,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
        nullptr);
    if (open_rc != SQLITE_OK || !dest) {
        std::string err = dest ? sqlite3_errmsg(dest) : sqlite3_errstr(open_rc);
        if (dest) sqlite3_close_v2(dest);
        return fail("Could not create temporary backup snapshot: " + err);
    }

    // Single-file DELETE journal + synchronous=OFF on the temporary snapshot keeps page copy blazingly fast
    // and guarantees no -wal/-shm sidecars are left behind when the file is packed into .pztbackup.
    sqlite3_exec(dest, "PRAGMA journal_mode=DELETE; PRAGMA synchronous=OFF; PRAGMA temp_store=MEMORY;", nullptr, nullptr, nullptr);

    sqlite3_backup* bk = sqlite3_backup_init(dest, "main", db_, "main");
    if (!bk) {
        std::string err = sqlite3_errmsg(dest);
        sqlite3_close_v2(dest);
        fs::remove(utf8_path(dest_sqlite_path), ec);
        return fail("Failed to initialize SQLite backup: " + err);
    }

    const int step_rc = sqlite3_backup_step(bk, -1);
    const int fin_rc = sqlite3_backup_finish(bk);
    const bool ok = (step_rc == SQLITE_DONE && fin_rc == SQLITE_OK);
    std::string err = ok ? "" : std::string(sqlite3_errmsg(dest));
    if (ok) {
        // sqlite3_backup copies raw header pages (including WAL mode flags 2,2) from the live DB;
        // switch the standalone snapshot back to DELETE mode AFTER copying so it opens read-only
        // anywhere with zero -wal/-shm sidecar files!
        sqlite3_exec(dest, "PRAGMA journal_mode=DELETE;", nullptr, nullptr, nullptr);
    }
    sqlite3_close_v2(dest);
    fs::remove(utf8_path(dest_sqlite_path + "-wal"), ec);
    fs::remove(utf8_path(dest_sqlite_path + "-shm"), ec);
    if (!ok) {
        fs::remove(utf8_path(dest_sqlite_path), ec);
        return fail("SQLite backup failed: " + err);
    }
    return true;
}

bool Database::validate_backup_sqlite_file(
    const std::string& src_sqlite_path,
    BackupStats* out_stats,
    std::string* out_error) {
    const auto fail = [&](std::string msg) {
        if (out_error) *out_error = std::move(msg);
        return false;
    };
    if (src_sqlite_path.empty()) return fail("Backup snapshot path is empty.");

    sqlite3* src = nullptr;
    const int open_rc = sqlite3_open_v2(src_sqlite_path.c_str(), &src, SQLITE_OPEN_READONLY, nullptr);
    if (open_rc != SQLITE_OK || !src) {
        std::string err = src ? sqlite3_errmsg(src) : sqlite3_errstr(open_rc);
        if (src) sqlite3_close_v2(src);
        return fail("Backup contains an unreadable SQLite database: " + err);
    }

    // Prevent untrusted/hostile SQLite triggers or extensions from running during validation.
    sqlite3_db_config(src, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
    sqlite3_db_config(src, SQLITE_DBCONFIG_ENABLE_TRIGGER, 0, nullptr);
    sqlite3_db_config(src, SQLITE_DBCONFIG_ENABLE_VIEW, 0, nullptr);

    int32_t user_ver = 0;
    {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(src, "PRAGMA user_version;", -1, &stmt, nullptr) != SQLITE_OK) {
            std::string err = sqlite3_errmsg(src);
            sqlite3_close_v2(src);
            return fail("Backup database header is corrupt: " + err);
        }
        if (sqlite3_step(stmt) == SQLITE_ROW) user_ver = sqlite3_column_int(stmt, 0);
        sqlite3_finalize(stmt);
    }
    if (user_ver > kSchemaVersion) {
        sqlite3_close_v2(src);
        return fail("This backup was created by a newer version of Prezent (schema v" +
                    std::to_string(user_ver) + "). Update Prezent before restoring it.");
    }

    {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(src, "PRAGMA quick_check(1);", -1, &stmt, nullptr) != SQLITE_OK) {
            std::string err = sqlite3_errmsg(src);
            sqlite3_close_v2(src);
            return fail("Backup integrity check failed: " + err);
        }
        std::string check_res;
        if (sqlite3_step(stmt) == SQLITE_ROW) check_res = col_text(stmt, 0);
        sqlite3_finalize(stmt);
        if (check_res != "ok") {
            sqlite3_close_v2(src);
            return fail("Backup database failed integrity check (" + check_res + ").");
        }
    }

    static constexpr const char* kCoreTables[] = {"items", "slides", "schedules", "schedule_items", "screens", "screen_warps"};
    for (const char* tbl : kCoreTables) {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(src, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?1 LIMIT 1;", -1, &stmt, nullptr) != SQLITE_OK) {
            sqlite3_close_v2(src);
            return fail("Backup database schema could not be inspected.");
        }
        sqlite3_bind_text(stmt, 1, tbl, -1, SQLITE_STATIC);
        const bool exists = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
        if (!exists) {
            sqlite3_close_v2(src);
            return fail(std::string("Backup database is missing required table '") + tbl + "'.");
        }
    }

    if (out_stats) *out_stats = query_stats_on(src);
    sqlite3_close_v2(src);
    return true;
}

bool Database::restore_from_validated_file(const std::string& src_sqlite_path, std::string* out_error) {
    const auto fail = [&](std::string msg) {
        if (out_error) *out_error = std::move(msg);
        return false;
    };
    if (!db_) return fail("Live library is not open.");
    if (is_read_only()) return fail("Cannot restore a backup into a read-only library.");

    if (!validate_backup_sqlite_file(src_sqlite_path, nullptr, out_error)) {
        return false;
    }

    sqlite3* src = nullptr;
    const int open_rc = sqlite3_open_v2(src_sqlite_path.c_str(), &src, SQLITE_OPEN_READONLY, nullptr);
    if (open_rc != SQLITE_OK || !src) {
        std::string err = src ? sqlite3_errmsg(src) : sqlite3_errstr(open_rc);
        if (src) sqlite3_close_v2(src);
        return fail("Could not open validated backup snapshot: " + err);
    }

    // Atomically replace the entire live SQLite database using SQLite's online backup API while preserving
    // the live connection handle and exclusive instance lock.
    sqlite3_backup* bk = sqlite3_backup_init(db_, "main", src, "main");
    if (!bk) {
        std::string err = sqlite3_errmsg(db_);
        sqlite3_close_v2(src);
        return fail("Could not start live database restore: " + err);
    }

    const int step_rc = sqlite3_backup_step(bk, -1);
    const int fin_rc = sqlite3_backup_finish(bk);
    sqlite3_close_v2(src);

    if (step_rc != SQLITE_DONE || fin_rc != SQLITE_OK) {
        note_write_result(fin_rc != SQLITE_OK ? fin_rc : step_rc);
        return fail(std::string("Failed to restore database pages: ") + sqlite3_errmsg(db_));
    }

    // Re-apply durability / WAL / foreign-key pragmas and ensure schema upgrades & essential rows exist.
    exec_sql("PRAGMA foreign_keys=ON;");
    if (!in_memory_) {
        exec_sql("PRAGMA journal_mode=WAL;");
        exec_sql(kDurabilityPragmas);
    }
    if (!init_schema()) {
        return fail("Restored backup could not be upgraded to the current schema.");
    }
    ++slides_generation_;
    return true;
}

void Database::remap_missing_slide_media_paths(const std::unordered_map<std::string, std::string>& old_to_new) {
    namespace fs = std::filesystem;
    if (!db_ || old_to_new.empty()) return;
    Transaction txn(*this);
    if (!txn) return;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE slides SET background_media_path = ?1 WHERE background_media_path = ?2;", &stmt)) return;
    for (const auto& [orig, extracted] : old_to_new) {
        if (orig.empty() || extracted.empty()) continue;
        std::error_code ec;
        if (fs::is_regular_file(utf8_path(orig), ec) && !ec) continue;  // original still exists on this machine
        sqlite3_reset(stmt);
        sqlite3_bind_text(stmt, 1, extracted.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, orig.c_str(), -1, SQLITE_TRANSIENT);
        step_done(stmt);
    }
    sqlite3_finalize(stmt);
    txn.commit();
}

// ---- Phase D (Schema v5 / ABI v16): Watch Folders, Smart Media Library & LAN Sync Delta Helpers ----

std::vector<WatchFolderRecord> Database::list_watch_folders() const {
    std::vector<WatchFolderRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT f.id, f.folder_path, f.label, f.default_tag, f.enabled, "
        "(SELECT COUNT(*) FROM media_library_items m WHERE m.folder_id = f.id) "
        "FROM media_watch_folders f ORDER BY f.created_at ASC, f.rowid ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        WatchFolderRecord r;
        r.id = col_text(stmt, 0);
        r.folder_path = col_text(stmt, 1);
        r.label = col_text(stmt, 2);
        r.default_tag = col_text(stmt, 3);
        r.enabled = sqlite3_column_int(stmt, 4) != 0;
        r.item_count = sqlite3_column_int(stmt, 5);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::optional<std::string> Database::add_watch_folder(
    const std::string& folder_path,
    const std::string& label,
    const std::string& default_tag) {
    if (!db_ || folder_path.empty()) return std::nullopt;
    // Return existing ID if path is already registered
    {
        sqlite3_stmt* chk = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT id FROM media_watch_folders WHERE folder_path = ?1 LIMIT 1;", -1, &chk, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(chk, 1, folder_path.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(chk) == SQLITE_ROW) {
                std::string existing = col_text(chk, 0);
                sqlite3_finalize(chk);
                return existing;
            }
            sqlite3_finalize(chk);
        }
    }
    const std::string id = make_uid("wf");
    const std::string resolved_label = label.empty()
        ? std::filesystem::path(utf8_path(folder_path)).filename().string()
        : label;
    const std::string tag = default_tag.empty() ? "Motion" : default_tag;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write(
            "INSERT INTO media_watch_folders (id, folder_path, label, default_tag, enabled) VALUES (?1, ?2, ?3, ?4, 1);",
            &stmt)) {
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, folder_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, resolved_label.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, tag.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok ? std::optional<std::string>(id) : std::nullopt;
}

bool Database::remove_watch_folder(const std::string& folder_id) {
    if (!db_ || folder_id.empty()) return false;
    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* s1 = nullptr;
    if (!prepare_write("DELETE FROM media_library_items WHERE folder_id = ?1;", &s1)) return false;
    sqlite3_bind_text(s1, 1, folder_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = step_done(s1);
    sqlite3_finalize(s1);
    if (!ok) return false;

    sqlite3_stmt* s2 = nullptr;
    if (!prepare_write("DELETE FROM media_watch_folders WHERE id = ?1;", &s2)) return false;
    sqlite3_bind_text(s2, 1, folder_id.c_str(), -1, SQLITE_TRANSIENT);
    ok = step_done(s2);
    sqlite3_finalize(s2);
    return ok && txn.commit();
}

bool Database::upsert_media_asset(const MediaAssetRecord& asset) {
    if (!db_ || asset.file_path.empty()) return false;
    const std::string id = asset.id.empty() ? make_uid("med") : asset.id;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO media_library_items (id, file_path, folder_id, title, media_kind, tag, file_size_bytes, mtime_sec) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8) "
        "ON CONFLICT(file_path) DO UPDATE SET "
        "folder_id = excluded.folder_id, title = excluded.title, media_kind = excluded.media_kind, "
        "file_size_bytes = excluded.file_size_bytes, mtime_sec = excluded.mtime_sec;";
    if (!prepare_write(sql, &stmt)) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, asset.file_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, asset.folder_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, asset.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, asset.media_kind.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, asset.tag.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 7, asset.file_size_bytes);
    sqlite3_bind_int64(stmt, 8, asset.mtime_sec);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::prune_missing_folder_assets(const std::string& folder_id, const std::vector<std::string>& active_paths) {
    if (!db_ || folder_id.empty()) return false;
    std::unordered_set<std::string> keep(active_paths.begin(), active_paths.end());
    std::vector<std::string> to_delete;
    {
        sqlite3_stmt* q = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT id, file_path FROM media_library_items WHERE folder_id = ?1;", -1, &q, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(q, 1, folder_id.c_str(), -1, SQLITE_TRANSIENT);
            while (sqlite3_step(q) == SQLITE_ROW) {
                const std::string id = col_text(q, 0);
                const std::string path = col_text(q, 1);
                if (keep.find(path) == keep.end()) to_delete.push_back(id);
            }
            sqlite3_finalize(q);
        }
    }
    if (to_delete.empty()) return true;
    Transaction txn(*this);
    if (!txn) return false;
    sqlite3_stmt* del = nullptr;
    if (!prepare_write("DELETE FROM media_library_items WHERE id = ?1;", &del)) return false;
    bool ok = true;
    for (const auto& id : to_delete) {
        sqlite3_reset(del);
        sqlite3_bind_text(del, 1, id.c_str(), -1, SQLITE_TRANSIENT);
        ok = ok && step_done(del);
    }
    sqlite3_finalize(del);
    return ok && txn.commit();
}

std::vector<MediaAssetRecord> Database::list_media_assets(
    std::string_view tag_filter,
    std::string_view query,
    int32_t max_assets) const {
    std::vector<MediaAssetRecord> out;
    if (!db_ || max_assets <= 0) return out;
    const std::string tag_s(tag_filter);
    const std::string like_q = query.empty() ? "" : ("%" + std::string(query) + "%");
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, file_path, folder_id, title, media_kind, tag, file_size_bytes, mtime_sec "
        "FROM media_library_items "
        "WHERE (?1 = '' OR LOWER(tag) = LOWER(?1)) "
        "  AND (?2 = '' OR LOWER(title) LIKE LOWER(?2) OR LOWER(file_path) LIKE LOWER(?2)) "
        "ORDER BY mtime_sec DESC, title ASC LIMIT ?3;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_text(stmt, 1, tag_s.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, like_q.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, max_assets);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        MediaAssetRecord m;
        m.id = col_text(stmt, 0);
        m.file_path = col_text(stmt, 1);
        m.folder_id = col_text(stmt, 2);
        m.title = col_text(stmt, 3);
        m.media_kind = col_text(stmt, 4);
        m.tag = col_text(stmt, 5);
        m.file_size_bytes = sqlite3_column_int64(stmt, 6);
        m.mtime_sec = sqlite3_column_int64(stmt, 7);
        out.push_back(std::move(m));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::set_media_asset_tag(const std::string& asset_id, std::string_view tag) {
    if (!db_ || asset_id.empty() || tag.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare_write("UPDATE media_library_items SET tag = ?1 WHERE id = ?2;", &stmt)) return false;
    sqlite3_bind_text(stmt, 1, tag.data(), static_cast<int>(tag.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, asset_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<Database::SyncItemRow> Database::list_items_modified_since(std::string_view since_iso) const {
    std::vector<SyncItemRow> out;
    if (!db_) return out;
    const std::string since_s(since_iso);
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT i.id, COALESCE(l.name, 'Worship Songs'), i.kind, i.title, i.author, i.copyright, i.ccli_number, i.updated_at "
        "FROM items i LEFT JOIN libraries l ON l.id = i.library_id "
        "WHERE (?1 = '' OR i.updated_at >= ?1) "
        "ORDER BY i.updated_at ASC LIMIT 250;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_text(stmt, 1, since_s.c_str(), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        SyncItemRow r;
        r.item_id = col_text(stmt, 0);
        r.library_name = col_text(stmt, 1);
        r.kind = col_text(stmt, 2);
        r.title = col_text(stmt, 3);
        r.author = col_text(stmt, 4);
        r.copyright = col_text(stmt, 5);
        r.ccli_number = col_text(stmt, 6);
        r.updated_at = col_text(stmt, 7);
        r.slides = list_item_slides(r.item_id);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool Database::upsert_item_for_sync(
    const std::string& item_id,
    const std::string& library_name,
    const std::string& kind,
    const std::string& title,
    const std::string& author,
    const std::string& copyright,
    const std::string& ccli_number,
    const std::string& updated_at,
    const std::vector<SlideInput>& slides) {
    if (!db_ || item_id.empty() || title.empty() || slides.empty()) return false;

    // Conflict-safe timestamp check: if local item is strictly newer, keep local version
    if (!updated_at.empty()) {
        sqlite3_stmt* chk = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT updated_at FROM items WHERE id = ?1 LIMIT 1;", -1, &chk, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(chk, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(chk) == SQLITE_ROW) {
                const std::string local_ts = col_text(chk, 0);
                sqlite3_finalize(chk);
                if (!local_ts.empty() && local_ts > updated_at) {
                    return true;  // Local edit is newer; skip safely
                }
            } else {
                sqlite3_finalize(chk);
            }
        }
    }

    Transaction txn(*this);
    if (!txn) return false;
    const std::string lib_id = ensure_library_id(library_name.empty() ? "Worship Songs" : library_name);
    const std::string resolved_kind = kind.empty() ? "song" : kind;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO items (id, library_id, kind, title, author, copyright, ccli_number, source_origin, updated_at) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, 'lan_sync', COALESCE(NULLIF(?8, ''), datetime('now'))) "
        "ON CONFLICT(id) DO UPDATE SET "
        "title = excluded.title, author = excluded.author, copyright = excluded.copyright, "
        "ccli_number = excluded.ccli_number, updated_at = excluded.updated_at;";
    if (!prepare_write(sql, &stmt)) return false;
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, lib_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, resolved_kind.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, author.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, copyright.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, ccli_number.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, updated_at.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = step_done(stmt);
    sqlite3_finalize(stmt);
    if (!ok) return false;

    sqlite3_stmt* del = nullptr;
    if (!prepare_write("DELETE FROM slides WHERE item_id = ?1;", &del)) return false;
    sqlite3_bind_text(del, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    ok = step_done(del);
    sqlite3_finalize(del);
    if (!ok) return false;

    sqlite3_stmt* ins = nullptr;
    if (!prepare_write(
            "INSERT INTO slides (id, item_id, sort_order, group_label, group_color, plain_text, rich_text_json, notes, background_media_path) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9);",
            &ins)) {
        return false;
    }
    for (size_t i = 0; ok && i < slides.size(); ++i) {
        const auto& sl = slides[i];
        const std::string sid = make_uid("sl");
        const std::string rich = serialize_slide_rich_json(
            sl.auto_advance_seconds, sl.secondary_text, sl.chords_text,
            sl.has_transition_override, sl.transition_kind, sl.transition_duration_ms);
        sqlite3_reset(ins);
        sqlite3_bind_text(ins, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins, 3, static_cast<int>(i));
        sqlite3_bind_text(ins, 4, sl.group_label.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 5, sl.group_color.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 6, sl.plain_text.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 7, rich.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 8, sl.notes.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 9, sl.background_media_path.c_str(), -1, SQLITE_TRANSIENT);
        ok = step_done(ins);
    }
    sqlite3_finalize(ins);
    ++slides_generation_;
    return ok && refresh_item_fts(item_id) && txn.commit();
}

} // namespace prezent::db
