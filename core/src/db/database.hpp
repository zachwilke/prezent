#pragma once

#include "prezent/prezent_c.h"
#include "scripture/reference_parser.hpp"

#include <sqlite3.h>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::db {

struct SlideRecord {
    std::string id;
    std::string item_id;
    int32_t sort_order = 0;
    std::string group_label;
    std::string group_color;
    std::string plain_text;
    std::string notes;
    std::string background_media_path;
};

struct SlideInput {
    std::string group_label;
    std::string group_color = "#4F46E5";
    std::string plain_text;
    std::string notes;
    std::string background_media_path;
};

struct LibraryItemRecord {
    std::string item_id;
    std::string library_name;
    std::string kind;
    std::string title;
    std::string author;
    std::string ccli_number;
    std::string source_origin;
};

struct ScheduleEntry {
    std::string id;
    std::string schedule_id;
    std::string item_id;
    std::string entry_kind;
    std::string display_title;
    int32_t sort_order = 0;
};

struct JournalState {
    PrezentWorkspaceMode workspace_mode = PREZENT_WORKSPACE_STUDIO;
    std::string active_schedule_id;
    std::string live_item_id;
    int32_t live_slide_index = -1;
    std::string preview_item_id;
    int32_t preview_slide_index = -1;
    std::string active_media_path;
    uint32_t cleared_layers_mask = 0;
    bool is_blackout = false;
    bool is_logo_active = false;
};

struct ScriptureLookupResult {
    std::string reference;
    std::string bible_abbrev;
    std::string combined_text;
    std::vector<std::pair<int32_t, std::string>> verses;
};

struct ScriptureSearchHitRecord {
    std::string bible_abbrev;
    int32_t book_num = 0;
    int32_t chapter = 0;
    int32_t verse = 0;
    std::string reference;
    std::string text;
};

struct BibleVerseInput {
    int32_t book_num = 0;
    int32_t chapter = 0;
    int32_t verse = 0;
    std::string text;
};

struct InstalledBibleRecord {
    std::string abbreviation;
    std::string name;
    std::string license;
    std::string copyright_notice;
    int32_t verse_count = 0;
};

struct ThemeRecord {
    std::string id;
    std::string name;
    PrezentThemeLayoutStyle layout_style = PREZENT_THEME_FULLSCREEN;
    float font_size_ratio = 0.062f;
    std::string text_color = "#F8FAFC";
    std::string scrim_color = "#00000000";
    bool transparent_bg = false;
    bool draw_shadow = true;
    std::string source_origin = "prezent";
};

struct ScreenRecord {
    std::string id;
    std::string name;
    std::string role = "audience";
    int32_t display_index = -1;
    uint32_t width = 1920;
    uint32_t height = 1080;
};

struct LookScreenRuleRecord {
    std::string look_id;
    std::string screen_id;
    uint32_t layers_mask = PREZENT_LAYER_ALL;
    std::string override_theme_id;
};

struct LookRecord {
    std::string id;
    std::string name;
    bool is_active = false;
};

struct TimerRecord {
    std::string id;
    std::string name;
    PrezentTimerKind kind = PREZENT_TIMER_COUNTDOWN;
    int32_t duration_seconds = 300;
    bool allow_overrun = true;
};

struct PropRecord {
    std::string id;
    std::string name;
    std::string text_content;
    std::string position = "bottom_left";
    std::string bg_color = "#0F172AE6";
    std::string text_color = "#F8FAFC";
    bool is_active = false;
    std::string source_origin = "prezent";
};

struct StageLayoutRecord {
    std::string id;
    std::string name;
    bool show_current_slide = true;
    bool show_next_slide = true;
    bool show_notes = true;
    bool show_clock = true;
    bool show_timer = true;
    bool show_stage_message = true;
    bool is_active = false;
    std::string source_origin = "prezent";
};

struct MacroActionRecord {
    std::string id;
    std::string macro_id;
    int32_t sort_order = 0;
    std::string action_kind;
    std::string target_id;
    std::string payload;
};

struct MacroRecord {
    std::string id;
    std::string name;
    std::string color = "#22D3EE";
    std::vector<MacroActionRecord> actions;
};

struct AudioBusRecord {
    std::string id;
    std::string name;
    int32_t channel_start = 1;
    int32_t channel_count = 2;
    float gain_db = 0.0f;
    bool muted = false;
};

struct AudioTrackRecord {
    std::string id;
    std::string playlist_name = "Pre-Service Music";
    std::string title;
    std::string file_path;
    std::string bus_id = "bus_foh";
    int32_t fade_ms = 800;
    bool loop_enabled = false;
};

struct CcliUsageRecord {
    std::string item_id;
    std::string song_title;
    std::string author;
    std::string ccli_number;
    std::string service_date;
    int32_t display_count = 1;
};

class Database {
public:
    Database() = default;
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    bool open(const std::string& path);
    void close();
    bool is_open() const { return db_ != nullptr; }

    bool seed_demo_data();

    // Schedule / Playlist operations
    std::string get_default_schedule_id() const;
    std::vector<ScheduleEntry> list_schedule_entries(const std::string& schedule_id) const;
    bool add_item_to_schedule(const std::string& schedule_id, const std::string& item_id, int32_t insert_index);
    bool reorder_schedule_item(const std::string& schedule_id, int32_t from_index, int32_t to_index);
    bool remove_schedule_item(const std::string& schedule_id, int32_t index);

    // Library / Songs / Slides CRUD
    std::vector<LibraryItemRecord> search_library_items(std::string_view query, int32_t max_results) const;
    std::optional<LibraryItemRecord> get_library_item(const std::string& item_id) const;
    std::vector<SlideRecord> list_item_slides(const std::string& item_id) const;
    std::optional<std::string> get_item_title(const std::string& item_id) const;
    bool update_slide_text(const std::string& item_id, int32_t slide_index, std::string_view new_text);

    std::optional<std::string> import_song_item(
        const std::string& library_name,
        const std::string& title,
        const std::string& author,
        const std::string& copyright,
        const std::string& ccli_number,
        const std::string& source_origin,
        const std::vector<SlideInput>& slides);

    // Scripture lookup, FTS5 keyword search & bulk import
    std::optional<ScriptureLookupResult> lookup_scripture(
        std::string_view bible_abbrev,
        const scripture::ParsedReference& ref) const;

    std::vector<ScriptureSearchHitRecord> search_scripture_keyword(
        std::string_view bible_abbrev,
        std::string_view keyword_query,
        int32_t max_hits) const;

    // Fuzzy search & autocomplete helpers over indexed SQLite bible_verses + bible_verses_fts
    int32_t count_cached_verses_for_book(std::string_view bible_abbrev, int32_t book_num) const;

    std::vector<ScriptureSearchHitRecord> list_verses_for_book_chapter(
        std::string_view bible_abbrev,
        int32_t book_num,
        int32_t chapter_or_zero,
        int32_t limit,
        bool include_other_translations = true) const;

    std::vector<ScriptureSearchHitRecord> query_fuzzy_verse_candidates(
        std::string_view bible_abbrev,
        const std::vector<std::string>& tokens,
        const std::vector<int32_t>& book_filter,
        int32_t chapter_filter,
        int32_t max_candidates) const;

    std::vector<ScriptureSearchHitRecord> list_quick_starter_verses(
        std::string_view bible_abbrev,
        int32_t limit) const;

    int32_t import_bible_verses(
        const std::string& abbreviation,
        const std::string& name,
        const std::string& language,
        const std::string& license,
        const std::string& copyright_notice,
        const std::vector<BibleVerseInput>& verses);

    int32_t upsert_bible_verses_incremental(
        const std::string& abbreviation,
        const std::string& name,
        const std::string& language,
        const std::string& license,
        const std::string& copyright_notice,
        const std::vector<BibleVerseInput>& verses);

    std::optional<std::string> insert_scripture_into_schedule(
        const std::string& schedule_id,
        const ScriptureLookupResult& lookup,
        int32_t insert_index);

    std::vector<InstalledBibleRecord> list_installed_bibles() const;

    // Crash-safe Sunday-morning journal
    bool save_journal(const JournalState& state);
    std::optional<JournalState> load_journal() const;

    // Phase 2: Themes, Screens, Audience Looks, Timers, Props & Stage Layouts
    std::vector<ThemeRecord> list_themes() const;
    std::optional<ThemeRecord> get_theme(const std::string& theme_id) const;
    bool upsert_theme(const ThemeRecord& theme);

    std::vector<ScreenRecord> list_screens() const;
    std::vector<LookRecord> list_looks() const;
    bool set_active_look(const std::string& look_id);
    std::optional<LookScreenRuleRecord> get_look_rule(const std::string& look_id, const std::string& screen_id) const;

    std::vector<TimerRecord> list_timers() const;
    bool update_timer_duration(const std::string& timer_id, int32_t duration_seconds);

    std::vector<PropRecord> list_props() const;
    bool set_prop_active(const std::string& prop_id, bool active);
    std::optional<std::string> upsert_prop(const PropRecord& prop);

    std::vector<StageLayoutRecord> list_stage_layouts() const;
    bool upsert_stage_layout(const StageLayoutRecord& layout);

    // Phase 3: Macros, Slide Actions & Multi-Channel Audio Buses/Playlists
    std::vector<MacroRecord> list_macros() const;
    std::optional<MacroRecord> get_macro(const std::string& macro_id) const;
    bool attach_macro_to_slide(const std::string& item_id, int32_t slide_index, const std::string& macro_id);
    std::vector<std::string> list_slide_macro_ids(const std::string& item_id, int32_t slide_index) const;

    std::vector<AudioBusRecord> list_audio_buses() const;
    std::vector<AudioTrackRecord> list_audio_tracks() const;
    std::optional<AudioTrackRecord> get_audio_track(const std::string& track_id) const;
    std::optional<std::string> add_audio_track(const AudioTrackRecord& track);

    // Phase 4: CCLI Auto-Reporting & Ecosystem Settings
    bool record_ccli_usage(const std::string& item_id, const std::string& service_date_override = "");
    std::vector<CcliUsageRecord> list_ccli_usage() const;

    // Phase 5: Per-Screen Edge Blend, Corner-Pin Warping & LED Pixel Mapping
    PrezentScreenWarpConfig get_screen_warp(const std::string& screen_id) const;
    bool upsert_screen_warp(const PrezentScreenWarpConfig& cfg);
    bool reset_screen_warp(const std::string& screen_id);

private:
    bool exec_sql(const char* sql);
    bool init_schema();
    std::string ensure_library_id(const std::string& library_name);

    sqlite3* db_ = nullptr;
};

} // namespace prezent::db
