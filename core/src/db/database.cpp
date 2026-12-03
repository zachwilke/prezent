#include "db/database.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <sstream>
#include <unordered_set>

namespace prezent::db {

namespace {

constexpr const char* kInitialSchemaSql = R"SQL(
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

INSERT OR IGNORE INTO schema_migrations(version) VALUES (1);
INSERT OR IGNORE INTO schema_migrations(version) VALUES (2);
INSERT OR IGNORE INTO schema_migrations(version) VALUES (3);
INSERT OR IGNORE INTO schema_migrations(version) VALUES (4);
INSERT OR IGNORE INTO schema_migrations(version) VALUES (5);
INSERT OR IGNORE INTO schema_migrations(version) VALUES (6);
)SQL";

std::string make_uid(const char* prefix) {
    static std::atomic<uint64_t> counter{1};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::string(prefix) + "_" + std::to_string(now) + "_" + std::to_string(counter.fetch_add(1));
}

std::string col_text(sqlite3_stmt* stmt, int idx) {
    const unsigned char* txt = sqlite3_column_text(stmt, idx);
    return txt ? reinterpret_cast<const char*>(txt) : std::string{};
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
    for (unsigned char c : raw) {
        if (std::isalnum(c)) {
            token.push_back(static_cast<char>(c));
        } else {
            flush();
        }
    }
    flush();
    return out;
}

} // namespace

Database::~Database() {
    close();
}

bool Database::open(const std::string& path) {
    close();
    const char* target = path.empty() ? ":memory:" : path.c_str();
    const int rc = sqlite3_open_v2(
        target,
        &db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
        nullptr);
    if (rc != SQLITE_OK) {
        close();
        return false;
    }
    sqlite3_busy_timeout(db_, 3000);
    // High-performance crash-safe SQLite configuration for sub-1s startup & low memory churn
    exec_sql(
        "PRAGMA journal_mode=WAL;"
        "PRAGMA synchronous=NORMAL;"
        "PRAGMA temp_store=MEMORY;"
        "PRAGMA mmap_size=67108864;"
        "PRAGMA cache_size=-16000;"
        "PRAGMA foreign_keys=ON;");
    return init_schema();
}

void Database::close() {
    if (db_) {
        sqlite3_close_v2(db_);
        db_ = nullptr;
    }
}

bool Database::exec_sql(const char* sql) {
    if (!db_) return false;
    char* err = nullptr;
    const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &err);
    if (err) {
        sqlite3_free(err);
    }
    return rc == SQLITE_OK;
}

bool Database::init_schema() {
    // Fast-path: skip 200+ lines of DDL & migration checks once schema v2 is already initialized!
    int32_t user_version = 0;
    {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db_, "PRAGMA user_version;", -1, &st, nullptr) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW) {
                user_version = sqlite3_column_int(st, 0);
            }
            sqlite3_finalize(st);
        }
    }
    if (user_version >= 2) {
        return true;
    }
    if (!exec_sql(kInitialSchemaSql)) return false;
    // Forward migration: add active_media_path to older Phase 0 databases if missing
    exec_sql("ALTER TABLE live_state_journal ADD COLUMN active_media_path TEXT NOT NULL DEFAULT '';");
    exec_sql("PRAGMA user_version = 2;");
    return true;
}

bool Database::seed_demo_data() {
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
                "(SELECT COUNT(*) FROM bible_verses WHERE bible_id = 'bible_bsb') >= 60;",
                -1, &st, nullptr) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW) {
                already_seeded = (sqlite3_column_int(st, 0) != 0);
                has_expanded_bsb = (sqlite3_column_int(st, 1) != 0);
            }
            sqlite3_finalize(st);
            if (already_seeded && has_expanded_bsb) return true;
        }
    }

    auto seed_starter_bsb = [&]() -> bool {
        const char* bsb_sql = R"SQL(
BEGIN IMMEDIATE;
INSERT OR IGNORE INTO bibles (id, abbreviation, name, language, license, copyright_notice) VALUES
    ('bible_bsb', 'BSB', 'Berean Standard Bible', 'en', 'CC0 Public Domain', 'Berean Standard Bible (BSB) — Public Domain (CC0)');

INSERT OR IGNORE INTO bible_verses (bible_id, book_num, chapter, verse, text) VALUES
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
    ('bible_bsb', 66, 21, 4, 'He will wipe away every tear from their eyes, and there will be no more death or mourning or crying or pain, for the former things have passed away.');

DELETE FROM bible_verses_fts WHERE bible_id = 'bible_bsb';
INSERT INTO bible_verses_fts (bible_id, book_num, chapter, verse, text)
    SELECT bible_id, book_num, chapter, verse, text FROM bible_verses WHERE bible_id = 'bible_bsb';
COMMIT;
)SQL";
        return exec_sql(bsb_sql);
    };

    if (already_seeded) {
        return seed_starter_bsb();
    }

    const char* sql = R"SQL(
BEGIN IMMEDIATE;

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

INSERT OR IGNORE INTO bibles (id, abbreviation, name, language, license, copyright_notice) VALUES
    ('bible_bsb', 'BSB', 'Berean Standard Bible', 'en', 'CC0 Public Domain', 'Berean Standard Bible (BSB) — Public Domain (CC0)'),
    ('bible_web', 'WEB', 'World English Bible', 'en', 'Public Domain', 'World English Bible (WEB) — Public Domain');

INSERT OR IGNORE INTO bible_verses (bible_id, book_num, chapter, verse, text) VALUES
    ('bible_bsb', 1, 1, 1, 'In the beginning God created the heavens and the earth.'),
    ('bible_bsb', 19, 23, 1, 'The LORD is my shepherd; I shall not want.'),
    ('bible_bsb', 19, 23, 2, 'He makes me lie down in green pastures; He leads me beside quiet waters.'),
    ('bible_bsb', 19, 23, 3, 'He restores my soul; He guides me in the paths of righteousness for the sake of His name.'),
    ('bible_bsb', 43, 3, 16, 'For God so loved the world that He gave His one and only Son, that everyone who believes in Him shall not perish but have eternal life.'),
    ('bible_bsb', 43, 3, 17, 'For God did not send His Son into the world to condemn the world, but to save the world through Him.'),
    ('bible_bsb', 45, 8, 28, 'And we know that God works all things together for the good of those who love Him, who are called according to His purpose.'),
    ('bible_bsb', 46, 13, 4, 'Love is patient, love is kind. It does not envy, it does not boast, it is not proud.'),
    ('bible_bsb', 46, 13, 5, 'It is not rude, it is not self-seeking, it is not easily angered, it keeps no account of wrongs.'),
    ('bible_web', 43, 3, 16, 'For God so loved the world, that he gave his only born Son, that whoever believes in him should not perish, but have eternal life.');

-- Synchronize FTS5 indexes for demo data when empty
DELETE FROM bible_verses_fts WHERE bible_id IN ('bible_bsb', 'bible_web');
INSERT INTO bible_verses_fts (bible_id, book_num, chapter, verse, text)
    SELECT bible_id, book_num, chapter, verse, text FROM bible_verses WHERE bible_id IN ('bible_bsb', 'bible_web');

DELETE FROM items_fts WHERE item_id IN ('item_amazing_grace', 'item_be_thou_my_vision', 'item_welcome');
INSERT INTO items_fts (item_id, title, author, lyrics)
    SELECT i.id, i.title, i.author, COALESCE(GROUP_CONCAT(s.plain_text, ' '), '')
    FROM items i LEFT JOIN slides s ON s.item_id = i.id
    WHERE i.id IN ('item_amazing_grace', 'item_be_thou_my_vision', 'item_welcome')
    GROUP BY i.id;

-- Phase 2 defaults: Themes, Multi-Screens, Audience Looks, Timers, Props & Stage Layout
INSERT OR IGNORE INTO themes (id, name, layout_style, font_size_ratio, text_color, scrim_color, transparent_bg, draw_shadow) VALUES
    ('theme_fullscreen', 'Sanctuary Full-Screen', 'fullscreen', 0.062, '#F8FAFC', '#00000000', 0, 1),
    ('theme_lower_third', 'Livestream Lower-Third (Alpha Key)', 'lower_third', 0.044, '#F8FAFC', '#0B0D12CC', 1, 1),
    ('theme_scripture', 'Scripture Editorial', 'scripture', 0.052, '#F8FAFC', '#0B0D1280', 0, 1);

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

INSERT OR IGNORE INTO props (id, name, text_content, position, is_active) VALUES
    ('prop_bug', 'Live Watermark Bug', 'PREZENT LIVE', 'top_right', 0),
    ('prop_countdown', 'Pre-Service Countdown Banner', 'Service begins in {timer:countdown}', 'bottom_left', 0);

INSERT OR IGNORE INTO stage_layouts (id, name, show_current_slide, show_next_slide, show_notes, show_clock, show_timer, show_stage_message, is_active) VALUES
    ('stage_worship', 'Worship & Band Confidence', 1, 1, 1, 1, 1, 1, 1);

-- Phase 3 defaults: Sunday-Ready Macros & Multi-Channel Audio Routing Buses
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

INSERT OR IGNORE INTO audio_buses (id, name, channel_start, channel_count, gain_db, muted) VALUES
    ('bus_foh', 'FOH Main L/R (Ch 1-2)', 1, 2, 0.0, 0),
    ('bus_stream', 'Livestream Mix-Minus (Ch 3-4)', 3, 2, 0.0, 0),
    ('bus_stage', 'Stage / In-Ears Guide (Ch 5-6)', 5, 2, -3.0, 0);

COMMIT;
)SQL";

    if (!exec_sql(sql)) return false;
    return seed_starter_bsb();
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
        sqlite3_step(stmt);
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

std::vector<ScheduleEntry> Database::list_schedule_entries(const std::string& schedule_id) const {
    std::vector<ScheduleEntry> entries;
    if (!db_ || schedule_id.empty()) return entries;

    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, schedule_id, COALESCE(item_id, ''), entry_kind, display_title, sort_order "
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
        entries.push_back(std::move(e));
    }
    sqlite3_finalize(stmt);
    return entries;
}

bool Database::add_item_to_schedule(const std::string& schedule_id, const std::string& item_id, int32_t insert_index) {
    if (!db_ || schedule_id.empty() || item_id.empty()) return false;
    auto title = get_item_title(item_id);
    if (!title) return false;

    if (!exec_sql("BEGIN IMMEDIATE;")) return false;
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
        ok = sqlite3_step(stmt) == SQLITE_DONE;
        sqlite3_finalize(stmt);
    }
    if (!ok) {
        exec_sql("ROLLBACK;");
        return false;
    }

    // Re-number strictly contiguous 0..N sort_order values to guarantee zero gaps or collisions
    ScheduleEntry inserted;
    inserted.id = sid;
    entries.insert(entries.begin() + target, std::move(inserted));
    sqlite3_stmt* upd = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE schedule_items SET sort_order = ?1 WHERE id = ?2;", -1, &upd, nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return false;
    }
    for (int32_t i = 0; i < static_cast<int32_t>(entries.size()); ++i) {
        sqlite3_reset(upd);
        sqlite3_bind_int(upd, 1, i);
        sqlite3_bind_text(upd, 2, entries[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(upd) != SQLITE_DONE) {
            sqlite3_finalize(upd);
            exec_sql("ROLLBACK;");
            return false;
        }
    }
    sqlite3_finalize(upd);
    return exec_sql("COMMIT;");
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

    if (!exec_sql("BEGIN IMMEDIATE;")) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE schedule_items SET sort_order = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return false;
    }
    for (int32_t i = 0; i < static_cast<int32_t>(entries.size()); ++i) {
        sqlite3_reset(stmt);
        sqlite3_bind_int(stmt, 1, i);
        sqlite3_bind_text(stmt, 2, entries[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            sqlite3_finalize(stmt);
            exec_sql("ROLLBACK;");
            return false;
        }
    }
    sqlite3_finalize(stmt);
    return exec_sql("COMMIT;");
}

bool Database::remove_schedule_item(const std::string& schedule_id, int32_t index) {
    if (!db_ || schedule_id.empty()) return false;
    auto entries = list_schedule_entries(schedule_id);
    if (index < 0 || static_cast<size_t>(index) >= entries.size()) return false;

    if (!exec_sql("BEGIN IMMEDIATE;")) return false;
    sqlite3_stmt* del = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM schedule_items WHERE id = ?1;", -1, &del, nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return false;
    }
    sqlite3_bind_text(del, 1, entries[static_cast<size_t>(index)].id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(del) == SQLITE_DONE;
    sqlite3_finalize(del);
    if (!ok) {
        exec_sql("ROLLBACK;");
        return false;
    }

    // Compact sort orders
    entries.erase(entries.begin() + index);
    sqlite3_stmt* upd = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE schedule_items SET sort_order = ?1 WHERE id = ?2;", -1, &upd, nullptr) == SQLITE_OK) {
        for (int32_t i = 0; i < static_cast<int32_t>(entries.size()); ++i) {
            sqlite3_reset(upd);
            sqlite3_bind_int(upd, 1, i);
            sqlite3_bind_text(upd, 2, entries[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(upd);
        }
        sqlite3_finalize(upd);
    }
    return exec_sql("COMMIT;");
}

std::vector<LibraryItemRecord> Database::search_library_items(std::string_view query, int32_t max_results) const {
    std::vector<LibraryItemRecord> out;
    if (!db_ || max_results <= 0) return out;

    const std::string fts = sanitize_fts_query(query);
    sqlite3_stmt* stmt = nullptr;
    if (fts.empty()) {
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

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        LibraryItemRecord r;
        r.item_id = col_text(stmt, 0);
        r.library_name = col_text(stmt, 1);
        r.kind = col_text(stmt, 2);
        r.title = col_text(stmt, 3);
        r.author = col_text(stmt, 4);
        r.ccli_number = col_text(stmt, 5);
        r.source_origin = col_text(stmt, 6);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<SlideRecord> Database::list_item_slides(const std::string& item_id) const {
    std::vector<SlideRecord> slides;
    if (!db_ || item_id.empty()) return slides;

    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, item_id, sort_order, group_label, group_color, plain_text, notes, background_media_path "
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

bool Database::update_slide_text(const std::string& item_id, int32_t slide_index, std::string_view new_text) {
    if (!db_ || item_id.empty()) return false;
    auto slides = list_item_slides(item_id);
    if (slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return false;

    const std::string slide_id = slides[static_cast<size_t>(slide_index)].id;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE slides SET plain_text = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, new_text.data(), static_cast<int>(new_text.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, slide_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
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

    if (!exec_sql("BEGIN IMMEDIATE;")) return std::nullopt;
    const std::string lib_id = ensure_library_id(library_name);
    const std::string item_id = make_uid("song");

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO items (id, library_id, kind, title, author, copyright, ccli_number, source_origin) "
            "VALUES (?1, ?2, 'song', ?3, ?4, ?5, ?6, ?7);",
            -1,
            &stmt,
            nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, lib_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, author.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, copyright.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, ccli_number.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, source_origin.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok_item = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    if (!ok_item) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }

    std::ostringstream all_lyrics;
    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO slides (id, item_id, sort_order, group_label, group_color, plain_text, notes, background_media_path) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8);",
            -1,
            &stmt,
            nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }

    for (size_t i = 0; i < slides.size(); ++i) {
        const auto& sl = slides[i];
        const std::string sid = make_uid("sl");
        sqlite3_reset(stmt);
        sqlite3_bind_text(stmt, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, static_cast<int>(i));
        sqlite3_bind_text(stmt, 4, sl.group_label.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, sl.group_color.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 6, sl.plain_text.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 7, sl.notes.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 8, sl.background_media_path.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            sqlite3_finalize(stmt);
            exec_sql("ROLLBACK;");
            return std::nullopt;
        }
        all_lyrics << sl.plain_text << " ";
    }
    sqlite3_finalize(stmt);

    // Index in items_fts for sub-millisecond search
    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO items_fts (item_id, title, author, lyrics) VALUES (?1, ?2, ?3, ?4);",
            -1,
            &stmt,
            nullptr) == SQLITE_OK) {
        const std::string lyrics = all_lyrics.str();
        sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, title.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, author.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, lyrics.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }

    if (!exec_sql("COMMIT;")) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }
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
    sqlite3_bind_int(stmt, 5, limit * 2); // headroom before cross-translation deduplication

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
    sqlite3_bind_int(stmt, 2, limit * 2);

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

int32_t Database::import_bible_verses(
    const std::string& abbreviation,
    const std::string& name,
    const std::string& language,
    const std::string& license,
    const std::string& copyright_notice,
    const std::vector<BibleVerseInput>& verses) {
    if (!db_ || abbreviation.empty() || verses.empty()) return 0;

    std::string upper_abbrev = abbreviation;
    std::transform(upper_abbrev.begin(), upper_abbrev.end(), upper_abbrev.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    const std::string bible_id = "bible_" + upper_abbrev;

    if (!exec_sql("BEGIN IMMEDIATE;")) return 0;

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO bibles (id, abbreviation, name, language, license, copyright_notice) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6) "
            "ON CONFLICT(abbreviation) DO UPDATE SET name = excluded.name, license = excluded.license;",
            -1,
            &stmt,
            nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return 0;
    }
    sqlite3_bind_text(stmt, 1, bible_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, upper_abbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, language.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, license.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, copyright_notice.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    // Fetch canonical bible_id (in case an existing abbreviation conflicted)
    std::string actual_id = bible_id;
    if (sqlite3_prepare_v2(db_, "SELECT id FROM bibles WHERE UPPER(abbreviation) = UPPER(?1);", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, upper_abbrev.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) actual_id = col_text(stmt, 0);
        sqlite3_finalize(stmt);
    }

    if (sqlite3_prepare_v2(db_, "DELETE FROM bible_verses WHERE bible_id = ?1;", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, actual_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    if (sqlite3_prepare_v2(db_, "DELETE FROM bible_verses_fts WHERE bible_id = ?1;", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, actual_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }

    sqlite3_stmt* ins_v = nullptr;
    sqlite3_stmt* ins_fts = nullptr;
    if (sqlite3_prepare_v2(
            db_,
            "INSERT OR REPLACE INTO bible_verses (bible_id, book_num, chapter, verse, text) VALUES (?1, ?2, ?3, ?4, ?5);",
            -1, &ins_v, nullptr) != SQLITE_OK ||
        sqlite3_prepare_v2(
            db_,
            "INSERT INTO bible_verses_fts (bible_id, book_num, chapter, verse, text) VALUES (?1, ?2, ?3, ?4, ?5);",
            -1, &ins_fts, nullptr) != SQLITE_OK) {
        if (ins_v) sqlite3_finalize(ins_v);
        if (ins_fts) sqlite3_finalize(ins_fts);
        exec_sql("ROLLBACK;");
        return 0;
    }

    int32_t count = 0;
    for (const auto& v : verses) {
        sqlite3_reset(ins_v);
        sqlite3_bind_text(ins_v, 1, actual_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins_v, 2, v.book_num);
        sqlite3_bind_int(ins_v, 3, v.chapter);
        sqlite3_bind_int(ins_v, 4, v.verse);
        sqlite3_bind_text(ins_v, 5, v.text.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(ins_v) == SQLITE_DONE) {
            sqlite3_reset(ins_fts);
            sqlite3_bind_text(ins_fts, 1, actual_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(ins_fts, 2, v.book_num);
            sqlite3_bind_int(ins_fts, 3, v.chapter);
            sqlite3_bind_int(ins_fts, 4, v.verse);
            sqlite3_bind_text(ins_fts, 5, v.text.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(ins_fts);
            ++count;
        }
    }
    sqlite3_finalize(ins_v);
    sqlite3_finalize(ins_fts);

    if (!exec_sql("COMMIT;")) {
        exec_sql("ROLLBACK;");
        return 0;
    }
    return count;
}

std::optional<std::string> Database::insert_scripture_into_schedule(
    const std::string& schedule_id,
    const ScriptureLookupResult& lookup,
    int32_t insert_index) {
    if (!db_ || schedule_id.empty() || lookup.verses.empty()) return std::nullopt;

    if (!exec_sql("BEGIN IMMEDIATE;")) return std::nullopt;

    const std::string item_id = make_uid("scr");
    const std::string sched_item_id = make_uid("si");

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO items (id, library_id, kind, title, author) VALUES (?1, 'lib_scripture', 'scripture', ?2, ?3);",
            -1,
            &stmt,
            nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, lookup.reference.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, lookup.bible_abbrev.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok_item = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    if (!ok_item) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }

    for (size_t i = 0; i < lookup.verses.size(); ++i) {
        const auto& [vnum, vtext] = lookup.verses[i];
        const std::string slide_id = make_uid("sl");
        const std::string label = "Scripture v" + std::to_string(vnum);
        const std::string formatted = std::to_string(vnum) + "  " + vtext;

        if (sqlite3_prepare_v2(
                db_,
                "INSERT INTO slides (id, item_id, sort_order, group_label, group_color, plain_text, notes) "
                "VALUES (?1, ?2, ?3, ?4, '#D97706', ?5, ?6);",
                -1,
                &stmt,
                nullptr) != SQLITE_OK) {
            exec_sql("ROLLBACK;");
            return std::nullopt;
        }
        sqlite3_bind_text(stmt, 1, slide_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, static_cast<int>(i));
        sqlite3_bind_text(stmt, 4, label.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, formatted.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 6, lookup.reference.c_str(), -1, SQLITE_TRANSIENT);
        const bool ok_sl = sqlite3_step(stmt) == SQLITE_DONE;
        sqlite3_finalize(stmt);
        if (!ok_sl) {
            exec_sql("ROLLBACK;");
            return std::nullopt;
        }
    }

    auto current = list_schedule_entries(schedule_id);
    int32_t target_order = static_cast<int32_t>(current.size());
    if (insert_index >= 0 && insert_index < target_order) {
        target_order = insert_index;
    }

    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO schedule_items (id, schedule_id, item_id, entry_kind, display_title, sort_order) "
            "VALUES (?1, ?2, ?3, 'scripture', ?4, ?5);",
            -1,
            &stmt,
            nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, sched_item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, schedule_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, lookup.reference.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 5, target_order);
    const bool ok_si = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    if (!ok_si) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }

    // Re-number contiguous 0..N sort_order values atomically
    ScheduleEntry inserted;
    inserted.id = sched_item_id;
    current.insert(current.begin() + target_order, std::move(inserted));
    sqlite3_stmt* upd = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE schedule_items SET sort_order = ?1 WHERE id = ?2;", -1, &upd, nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }
    for (int32_t i = 0; i < static_cast<int32_t>(current.size()); ++i) {
        sqlite3_reset(upd);
        sqlite3_bind_int(upd, 1, i);
        sqlite3_bind_text(upd, 2, current[static_cast<size_t>(i)].id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(upd) != SQLITE_DONE) {
            sqlite3_finalize(upd);
            exec_sql("ROLLBACK;");
            return std::nullopt;
        }
    }
    sqlite3_finalize(upd);

    if (!exec_sql("COMMIT;")) {
        exec_sql("ROLLBACK;");
        return std::nullopt;
    }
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
        " preview_item_id, preview_slide_index, active_media_path, cleared_layers_mask, is_blackout, is_logo_active, updated_at) "
        "VALUES (1, ?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, datetime('now')) "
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
        " updated_at = datetime('now');";

    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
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

    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::optional<JournalState> Database::load_journal() const {
    if (!db_) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT workspace_mode, active_schedule_id, live_item_id, live_slide_index, "
        "       preview_item_id, preview_slide_index, COALESCE(active_media_path, ''), "
        "       cleared_layers_mask, is_blackout, is_logo_active "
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

} // namespace

std::vector<ThemeRecord> Database::list_themes() const {
    std::vector<ThemeRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, name, layout_style, font_size_ratio, text_color, scrim_color, transparent_bg, draw_shadow, source_origin "
        "FROM themes ORDER BY name ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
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
        out.push_back(std::move(t));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::optional<ThemeRecord> Database::get_theme(const std::string& theme_id) const {
    if (!db_ || theme_id.empty()) return std::nullopt;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, name, layout_style, font_size_ratio, text_color, scrim_color, transparent_bg, draw_shadow, source_origin "
        "FROM themes WHERE id = ?1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_text(stmt, 1, theme_id.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<ThemeRecord> res;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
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
        res = std::move(t);
    }
    sqlite3_finalize(stmt);
    return res;
}

bool Database::upsert_theme(const ThemeRecord& theme) {
    if (!db_ || theme.name.empty()) return false;
    const std::string id = theme.id.empty() ? make_uid("theme") : theme.id;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO themes (id, name, layout_style, font_size_ratio, text_color, scrim_color, transparent_bg, draw_shadow, source_origin) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9) "
        "ON CONFLICT(id) DO UPDATE SET name = excluded.name, layout_style = excluded.layout_style, "
        "font_size_ratio = excluded.font_size_ratio, text_color = excluded.text_color, scrim_color = excluded.scrim_color, "
        "transparent_bg = excluded.transparent_bg, draw_shadow = excluded.draw_shadow;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, theme.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, layout_style_str(theme.layout_style), -1, SQLITE_STATIC);
    sqlite3_bind_double(stmt, 4, static_cast<double>(theme.font_size_ratio));
    sqlite3_bind_text(stmt, 5, theme.text_color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, theme.scrim_color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 7, theme.transparent_bg ? 1 : 0);
    sqlite3_bind_int(stmt, 8, theme.draw_shadow ? 1 : 0);
    sqlite3_bind_text(stmt, 9, theme.source_origin.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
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
    if (!exec_sql("BEGIN IMMEDIATE;")) return false;
    exec_sql("UPDATE audience_looks SET is_active = 0;");
    sqlite3_stmt* stmt = nullptr;
    bool ok = false;
    if (sqlite3_prepare_v2(db_, "UPDATE audience_looks SET is_active = 1 WHERE id = ?1;", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, look_id.c_str(), -1, SQLITE_TRANSIENT);
        ok = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db_) > 0;
        sqlite3_finalize(stmt);
    }
    return ok ? exec_sql("COMMIT;") : (exec_sql("ROLLBACK;"), false);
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
    if (sqlite3_prepare_v2(db_, "UPDATE timers SET duration_seconds = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, duration_seconds);
    sqlite3_bind_text(stmt, 2, timer_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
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
    if (sqlite3_prepare_v2(db_, "UPDATE props SET is_active = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, active ? 1 : 0);
    sqlite3_bind_text(stmt, 2, prop_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db_) > 0;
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
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, prop.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, prop.text_content.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, prop.position.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, prop.bg_color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, prop.text_color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 7, prop.is_active ? 1 : 0);
    sqlite3_bind_text(stmt, 8, prop.source_origin.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok ? std::optional<std::string>(id) : std::nullopt;
}

std::vector<StageLayoutRecord> Database::list_stage_layouts() const {
    std::vector<StageLayoutRecord> out;
    if (!db_) return out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT id, name, show_current_slide, show_next_slide, show_notes, show_clock, show_timer, show_stage_message, is_active, source_origin "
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
        "INSERT INTO stage_layouts (id, name, show_current_slide, show_next_slide, show_notes, show_clock, show_timer, show_stage_message, is_active, source_origin) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10) "
        "ON CONFLICT(id) DO UPDATE SET name = excluded.name;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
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
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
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
    for (auto& m : list_macros()) {
        if (m.id == macro_id) return m;
    }
    return std::nullopt;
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
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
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
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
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

int32_t Database::upsert_bible_verses_incremental(
    const std::string& abbreviation,
    const std::string& name,
    const std::string& language,
    const std::string& license,
    const std::string& copyright_notice,
    const std::vector<BibleVerseInput>& verses) {
    if (!db_ || abbreviation.empty() || verses.empty()) return 0;

    std::string upper_abbrev = abbreviation;
    std::transform(upper_abbrev.begin(), upper_abbrev.end(), upper_abbrev.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    const std::string bible_id = "bible_" + upper_abbrev;

    if (!exec_sql("BEGIN IMMEDIATE;")) return 0;

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(
            db_,
            "INSERT INTO bibles (id, abbreviation, name, language, license, copyright_notice) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6) "
            "ON CONFLICT(abbreviation) DO UPDATE SET name = excluded.name, license = excluded.license;",
            -1, &stmt, nullptr) != SQLITE_OK) {
        exec_sql("ROLLBACK;");
        return 0;
    }
    sqlite3_bind_text(stmt, 1, bible_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, upper_abbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, language.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, license.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, copyright_notice.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    std::string actual_id = bible_id;
    if (sqlite3_prepare_v2(db_, "SELECT id FROM bibles WHERE UPPER(abbreviation) = UPPER(?1);", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, upper_abbrev.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) actual_id = col_text(stmt, 0);
        sqlite3_finalize(stmt);
    }

    sqlite3_stmt* ins_v = nullptr;
    sqlite3_stmt* del_fts = nullptr;
    sqlite3_stmt* ins_fts = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT OR REPLACE INTO bible_verses (bible_id, book_num, chapter, verse, text) VALUES (?1, ?2, ?3, ?4, ?5);", -1, &ins_v, nullptr) != SQLITE_OK ||
        sqlite3_prepare_v2(db_, "DELETE FROM bible_verses_fts WHERE bible_id = ?1 AND book_num = ?2 AND chapter = ?3 AND verse = ?4;", -1, &del_fts, nullptr) != SQLITE_OK ||
        sqlite3_prepare_v2(db_, "INSERT INTO bible_verses_fts (bible_id, book_num, chapter, verse, text) VALUES (?1, ?2, ?3, ?4, ?5);", -1, &ins_fts, nullptr) != SQLITE_OK) {
        if (ins_v) sqlite3_finalize(ins_v);
        if (del_fts) sqlite3_finalize(del_fts);
        if (ins_fts) sqlite3_finalize(ins_fts);
        exec_sql("ROLLBACK;");
        return 0;
    }

    int32_t count = 0;
    for (const auto& v : verses) {
        sqlite3_reset(ins_v);
        sqlite3_bind_text(ins_v, 1, actual_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins_v, 2, v.book_num);
        sqlite3_bind_int(ins_v, 3, v.chapter);
        sqlite3_bind_int(ins_v, 4, v.verse);
        sqlite3_bind_text(ins_v, 5, v.text.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(ins_v) == SQLITE_DONE) {
            sqlite3_reset(del_fts);
            sqlite3_bind_text(del_fts, 1, actual_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(del_fts, 2, v.book_num);
            sqlite3_bind_int(del_fts, 3, v.chapter);
            sqlite3_bind_int(del_fts, 4, v.verse);
            sqlite3_step(del_fts);

            sqlite3_reset(ins_fts);
            sqlite3_bind_text(ins_fts, 1, actual_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(ins_fts, 2, v.book_num);
            sqlite3_bind_int(ins_fts, 3, v.chapter);
            sqlite3_bind_int(ins_fts, 4, v.verse);
            sqlite3_bind_text(ins_fts, 5, v.text.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(ins_fts);
            ++count;
        }
    }
    sqlite3_finalize(ins_v);
    sqlite3_finalize(del_fts);
    sqlite3_finalize(ins_fts);

    if (!exec_sql("COMMIT;")) {
        exec_sql("ROLLBACK;");
        return 0;
    }
    return count;
}

bool Database::record_ccli_usage(const std::string& item_id, const std::string& service_date_override) {
    if (!db_ || item_id.empty()) return false;
    auto item = get_library_item(item_id);
    if (!item || item->kind != "song") return false;

    const std::string id = make_uid("ccli");
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO ccli_usage_log (id, item_id, song_title, author, ccli_number, service_date, display_count) "
        "VALUES (?1, ?2, ?3, ?4, ?5, COALESCE(NULLIF(?6, ''), date('now')), 1) "
        "ON CONFLICT(item_id, service_date) DO UPDATE SET "
        "  display_count = display_count + 1, "
        "  song_title = excluded.song_title, "
        "  ccli_number = excluded.ccli_number, "
        "  last_displayed_at = datetime('now');";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, item->item_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, item->title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, item->author.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, item->ccli_number.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, service_date_override.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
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
    const size_t n = std::min(sizeof(cfg.screen_id) - 1, screen_id.size());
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
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::reset_screen_warp(const std::string& screen_id) {
    if (!db_ || screen_id.empty()) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM screen_warps WHERE screen_id = ?1;", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, screen_id.c_str(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

} // namespace prezent::db
