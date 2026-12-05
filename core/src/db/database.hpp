#pragma once

#include "prezent/prezent_c.h"
#include "scripture/reference_parser.hpp"

#include <sqlite3.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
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
    int32_t auto_advance_seconds = 0;
    std::string secondary_text;
    std::string chords_text;
    bool has_transition_override = false;
    uint8_t transition_kind = PREZENT_TRANSITION_DISSOLVE;
    uint32_t transition_duration_ms = 350;
};

struct SlideInput {
    std::string group_label;
    std::string group_color = "#4F46E5";
    std::string plain_text;
    std::string notes;
    std::string background_media_path;
    int32_t auto_advance_seconds = 0;
    std::string secondary_text;
    std::string chords_text;
    bool has_transition_override = false;
    uint8_t transition_kind = PREZENT_TRANSITION_DISSOLVE;
    uint32_t transition_duration_ms = 350;

    SlideInput() = default;
    SlideInput(std::string lbl, std::string col, std::string txt, std::string n = "", std::string media = "")
        : group_label(std::move(lbl)),
          group_color(std::move(col)),
          plain_text(std::move(txt)),
          notes(std::move(n)),
          background_media_path(std::move(media)) {}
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
    std::string arrangement_id;
};

struct ItemMetadataRecord {
    std::string item_id;
    std::string kind;
    std::string title;
    std::string author;
    std::string copyright;
    std::string ccli_number;
    std::string default_theme_id;
};

struct SongArrangementRecord {
    std::string id;
    std::string item_id;
    std::string name;
    std::vector<std::string> group_sequence;
    bool is_default = false;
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
    // Output state that used to live only in memory and was lost by a crash (schema v3).
    std::string announcement_text;
    std::string active_message_text;
    int64_t message_expires_at_ms = 0;   // wall-clock unix ms; 0 = message has no expiry
    bool mask_enabled = false;
    bool live_video_input_enabled = false;
    // One line per non-stopped timer: "<state> <accumulated_ms> <wall-clock start unix ms> <timer id>".
    std::string timers_state;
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
    PrezentTextAlign text_align = PREZENT_TEXT_ALIGN_CENTER;
    PrezentVerticalAlign vertical_align = PREZENT_VALIGN_MIDDLE;
    int32_t font_weight = 700;
    float font_size_ratio = 0.062f;
    float line_spacing_ratio = 1.28f;
    float box_x = 0.09f;
    float box_y = 0.12f;
    float box_w = 0.82f;
    float box_h = 0.76f;
    float outline_width = 0.0f;
    float shadow_offset_x = 3.0f;
    float shadow_offset_y = 4.0f;
    std::string font_family = "System Sans";
    std::string text_color = "#F8FAFC";
    std::string outline_color = "#000000";
    std::string shadow_color = "#000000B8";
    std::string scrim_color = "#00000000";
    std::string background_color = "#0B0D12";
    std::string background_media_path;
    bool transparent_bg = false;
    bool draw_shadow = true;
    bool uppercase = false;
    std::string source_origin = "prezent";
    float secondary_font_size_ratio = 0.044f;
    std::string secondary_text_color = "#67E8F9";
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
    std::string layout_json;
};

struct WatchFolderRecord {
    std::string id;
    std::string folder_path;
    std::string label;
    std::string default_tag = "Motion";
    bool enabled = true;
    int32_t item_count = 0;
};

struct MediaAssetRecord {
    std::string id;
    std::string file_path;
    std::string folder_id;
    std::string title;
    std::string media_kind = "video";
    std::string tag = "Motion";
    int64_t file_size_bytes = 0;
    int64_t mtime_sec = 0;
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

// The library writes bulk importers perform. Importers parse untrusted files for seconds (a
// hostile SQLite file runs to its 15 s deadline); they are handed this instead of the Database so
// the engine can take its mutex around each single write rather than around the whole import.
class ImportSink {
public:
    virtual ~ImportSink() = default;

    virtual std::optional<std::string> import_song_item(
        const std::string& library_name,
        const std::string& title,
        const std::string& author,
        const std::string& copyright,
        const std::string& ccli_number,
        const std::string& source_origin,
        const std::vector<SlideInput>& slides) = 0;
    virtual std::optional<std::string> find_item_id_by_ccli(const std::string& ccli_number) const {
        (void)ccli_number;
        return std::nullopt;
    }
    virtual bool add_item_to_schedule(const std::string& schedule_id, const std::string& item_id, int32_t insert_index) = 0;
    virtual bool upsert_theme(const ThemeRecord& theme) = 0;
    virtual std::optional<std::string> upsert_prop(const PropRecord& prop) = 0;
    virtual bool upsert_stage_layout(const StageLayoutRecord& layout) = 0;
    virtual int32_t import_bible_verses(
        const std::string& abbreviation,
        const std::string& name,
        const std::string& language,
        const std::string& license,
        const std::string& copyright_notice,
        const std::vector<BibleVerseInput>& verses) = 0;
    virtual int32_t upsert_bible_verses_incremental(
        const std::string& abbreviation,
        const std::string& name,
        const std::string& language,
        const std::string& license,
        const std::string& copyright_notice,
        const std::vector<BibleVerseInput>& verses) = 0;
};

// What the connection of Database::store_bible_verses_detached() shares with the library connection.
struct DetachedWriteState {
    std::atomic<bool> active{false};
    // Held exactly while the detached connection holds SQLite's write lock (one short transaction
    // at a time), so a write on the library connection can wait for that instead of failing.
    std::timed_mutex txn_mu;
    std::atomic<uint64_t> txn_seq{0};
    std::atomic<int> wal_frames_checkpointed{0};  // WAL frames actually checkpointed so far
    std::atomic<int> wal_frames_pending{0};       // Latest WAL size reported by commit hook
    std::atomic<bool> cancel_requested{false};    // Set during engine teardown so detached imports stop promptly
    std::atomic<bool> automerge_restore_needed{false};
};

class Database final : public ImportSink {
public:
    Database() = default;
    ~Database() override;

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    // Newest PRAGMA user_version this build understands; open() refuses anything newer.
    static constexpr int32_t kSchemaVersion = 5;

    bool open(const std::string& path);
    void close();
    bool is_open() const { return db_ != nullptr; }
    // Why the most recent open() returned false (what failed and the SQLite / OS reason).
    const std::string& open_error() const { return open_error_; }
    // Stable classification of that failure (a PrezentCreateError), recorded where it is detected.
    int32_t open_error_code() const { return open_error_code_; }
    bool is_in_memory() const { return in_memory_; }
    bool is_read_only() const;
    const std::string& path() const { return path_; }

    // Moves `path` and its -wal/-shm aside as "<path>.corrupt-<UTC timestamp>[-wal|-shm]".
    // Never deletes or overwrites; refuses while a running engine holds the library lock.
    static bool quarantine(const std::string& path, std::string* out_new_path, std::string* out_error);

    // Write health. A "failed write" is a statement SQLite could not persist (locked, I/O error,
    // disk full, read-only); rejected input such as a constraint violation is not counted.
    int32_t failed_write_count() const { return failed_writes_; }
    bool last_write_failed() const { return last_write_failed_; }
    const std::string& last_error() const { return last_error_; }
    int last_error_rc() const { return last_error_rc_; }
    void note_external_write_error(int rc, std::string message);
    // True when the write lock can be taken right now. Never waits and never counts as a failure.
    bool can_write_now();
    void set_busy_timeout_ms(int32_t ms);
    // WAL checkpointing moved off the live commit path onto a background thread (lock-free w.r.t. mu_).
    bool needs_wal_checkpoint() const;
    bool checkpoint_wal_detached();
    void request_cancel_detached() { detached_.cancel_requested.store(true, std::memory_order_release); }
    bool restore_fts_automerge_if_needed();
    // Changes whenever slides or items may have changed: bumped by every writer on this connection
    // and by any commit made through another connection.
    uint64_t slides_epoch() const;

    // Starter content for a library: themes' companions (props, macros), the starter BSB verses and,
    // with sample_service, a sample service (two hymns and a welcome slide in the first schedule).
    // Does nothing on a library that already has it.
    bool seed_demo_data(bool sample_service = true);
    // True once seed_demo_data() has run on this library (in either form).
    bool has_starter_content() const;

    // Schedule / Playlist operations
    std::string get_default_schedule_id() const;
    bool schedule_exists(const std::string& schedule_id) const;
    std::optional<std::pair<std::string, std::string>> get_schedule_metadata(const std::string& schedule_id) const;
    bool update_schedule_metadata(const std::string& schedule_id, const std::string& name, const std::string& service_date);
    std::vector<ScheduleEntry> list_schedule_entries(const std::string& schedule_id) const;
    bool add_item_to_schedule(const std::string& schedule_id, const std::string& item_id, int32_t insert_index) override;
    bool reorder_schedule_item(const std::string& schedule_id, int32_t from_index, int32_t to_index);
    bool remove_schedule_item(const std::string& schedule_id, int32_t index);
    bool clear_schedule(const std::string& schedule_id);
    bool item_exists_with_slides(const std::string& item_id) const;

    // Fast hot SQLite backup & validated atomic live restore (SQLite online backup API)
    struct BackupStats {
        int32_t items_count = 0;
        int32_t schedules_count = 0;
        int32_t screens_count = 0;
        int32_t themes_count = 0;
        int32_t macros_count = 0;
    };
    BackupStats query_backup_stats() const;
    bool snapshot_to_file(const std::string& dest_sqlite_path, std::string* out_error = nullptr) const;
    bool restore_from_validated_file(const std::string& src_sqlite_path, std::string* out_error = nullptr);
    void remap_missing_slide_media_paths(const std::unordered_map<std::string, std::string>& old_to_new);
    static bool validate_backup_sqlite_file(
        const std::string& src_sqlite_path,
        BackupStats* out_stats = nullptr,
        std::string* out_error = nullptr);

    // Library / Songs / Slides CRUD
    std::vector<LibraryItemRecord> search_library_items(std::string_view query, int32_t max_results) const;
    std::optional<LibraryItemRecord> get_library_item(const std::string& item_id) const;
    std::optional<ItemMetadataRecord> get_item_metadata(const std::string& item_id) const;
    std::vector<SlideRecord> list_item_slides(const std::string& item_id) const;
    std::optional<std::string> get_item_title(const std::string& item_id) const;
    bool update_slide_text(const std::string& item_id, int32_t slide_index, std::string_view new_text);
    bool update_slide_details(
        const std::string& item_id,
        int32_t slide_index,
        std::string_view plain_text,
        std::string_view group_label,
        std::string_view group_color,
        std::string_view notes);
    bool insert_slide(const std::string& item_id, int32_t insert_index, const SlideInput& slide);
    bool delete_slide(const std::string& item_id, int32_t slide_index);
    bool set_slide_auto_advance(const std::string& item_id, int32_t slide_index, int32_t seconds);
    bool update_slide_bilingual_and_chords(
        const std::string& item_id,
        int32_t slide_index,
        std::string_view secondary_text,
        std::string_view chords_text);
    bool set_slide_transition(
        const std::string& item_id,
        int32_t slide_index,
        bool has_override,
        PrezentTransitionKind kind,
        uint32_t duration_ms);
    bool replace_item_slides(const std::string& item_id, const std::vector<SlideInput>& slides);
    bool replace_schedule_entries(const std::string& schedule_id, const std::vector<ScheduleEntry>& entries);
    bool upsert_item_for_sync(
        const std::string& item_id,
        const std::string& library_name,
        const std::string& kind,
        const std::string& title,
        const std::string& author,
        const std::string& copyright,
        const std::string& ccli_number,
        const std::string& updated_at,
        const std::vector<SlideInput>& slides);
    struct SyncItemRow {
        std::string item_id;
        std::string library_name;
        std::string kind;
        std::string title;
        std::string author;
        std::string copyright;
        std::string ccli_number;
        std::string updated_at;
        std::vector<SlideRecord> slides;
    };
    std::vector<SyncItemRow> list_items_modified_since(std::string_view since_iso) const;

    // Tier 3.2: Media Watch Folders & Smart Media Library
    std::vector<WatchFolderRecord> list_watch_folders() const;
    std::optional<std::string> add_watch_folder(
        const std::string& folder_path,
        const std::string& label,
        const std::string& default_tag);
    bool remove_watch_folder(const std::string& folder_id);
    bool upsert_media_asset(const MediaAssetRecord& asset);
    bool prune_missing_folder_assets(const std::string& folder_id, const std::vector<std::string>& active_paths);
    std::vector<MediaAssetRecord> list_media_assets(
        std::string_view tag_filter,
        std::string_view query,
        int32_t max_assets) const;
    bool set_media_asset_tag(const std::string& asset_id, std::string_view tag);

    // ABI v13: Item/Schedule Theme Assignment & Non-Destructive Song Arrangements
    bool set_item_default_theme(const std::string& item_id, const std::string& theme_id);
    bool set_schedule_items_theme(const std::string& schedule_id, const std::string& theme_id);
    bool delete_theme(const std::string& theme_id);
    std::optional<std::string> upsert_theme_returning_id(const ThemeRecord& theme);

    std::vector<SongArrangementRecord> list_item_arrangements(const std::string& item_id) const;
    std::optional<SongArrangementRecord> get_arrangement(const std::string& arrangement_id) const;
    std::optional<std::string> upsert_item_arrangement(const SongArrangementRecord& arr);
    bool delete_item_arrangement(const std::string& arrangement_id);
    bool set_schedule_item_arrangement(
        const std::string& schedule_id,
        const std::string& item_id,
        const std::string& arrangement_id);
    std::string get_schedule_item_arrangement(const std::string& schedule_id, const std::string& item_id) const;

    std::optional<std::string> import_song_item(
        const std::string& library_name,
        const std::string& title,
        const std::string& author,
        const std::string& copyright,
        const std::string& ccli_number,
        const std::string& source_origin,
        const std::vector<SlideInput>& slides) override;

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
        const std::vector<BibleVerseInput>& verses) override;

    int32_t upsert_bible_verses_incremental(
        const std::string& abbreviation,
        const std::string& name,
        const std::string& language,
        const std::string& license,
        const std::string& copyright_notice,
        const std::vector<BibleVerseInput>& verses) override;

    // import_bible_verses / upsert_bible_verses_incremental for a library that is on screen: the
    // same result, written through a second connection in many short transactions. Call it
    // WITHOUT the lock that guards this object, and one call at a time. The verses are staged
    // under a new bible id that no `bibles` row names (so no query can see them) and become the
    // translation in one final short transaction: a failure or a kill before that leaves the
    // previous content untouched. `between_transactions` runs after each transaction, no SQLite
    // lock held. On-disk libraries only. *out_storage_failed: SQLite could not write (not bad input).
    int32_t store_bible_verses_detached(
        const std::string& abbreviation,
        const std::string& name,
        const std::string& language,
        const std::string& license,
        const std::string& copyright_notice,
        const std::vector<BibleVerseInput>& verses,
        bool replace_existing,
        const std::function<void()>& between_transactions,
        bool* out_storage_failed);

    std::optional<std::string> insert_scripture_into_schedule(
        const std::string& schedule_id,
        const ScriptureLookupResult& lookup,
        int32_t insert_index);

    std::vector<InstalledBibleRecord> list_installed_bibles() const;

    // Crash-safe Sunday-morning journal
    bool save_journal(const JournalState& state);
    std::optional<JournalState> load_journal() const;
    // Small persistent key/value store for app-level settings (e.g. the LAN remote access token).
    std::optional<std::string> get_setting(std::string_view key) const;
    // Distinguishes "row does not exist" (returns true, out_found = false) from a SQLite read error
    // (returns false), so callers never mistake a transient I/O or lock error for a missing setting.
    bool get_setting_checked(std::string_view key, std::string& out_value, bool& out_found) const;
    bool set_setting(std::string_view key, std::string_view value);

    // Phase 2: Themes, Screens, Audience Looks, Timers, Props & Stage Layouts
    std::vector<ThemeRecord> list_themes() const;
    std::optional<ThemeRecord> get_theme(const std::string& theme_id) const;
    bool upsert_theme(const ThemeRecord& theme) override;

    std::vector<ScreenRecord> list_screens() const;
    bool set_screen_display_index(const std::string& screen_id, int32_t display_index);
    std::vector<LookRecord> list_looks() const;
    bool set_active_look(const std::string& look_id);
    std::optional<LookScreenRuleRecord> get_look_rule(const std::string& look_id, const std::string& screen_id) const;
    std::vector<LookScreenRuleRecord> list_look_rules() const;

    std::vector<TimerRecord> list_timers() const;
    bool update_timer_duration(const std::string& timer_id, int32_t duration_seconds);

    std::vector<PropRecord> list_props() const;
    bool set_prop_active(const std::string& prop_id, bool active);
    std::optional<std::string> upsert_prop(const PropRecord& prop) override;

    std::vector<StageLayoutRecord> list_stage_layouts() const;
    bool upsert_stage_layout(const StageLayoutRecord& layout) override;

    // Phase 3: Macros, Slide Actions & Multi-Channel Audio Buses/Playlists
    std::vector<MacroRecord> list_macros() const;
    std::optional<MacroRecord> get_macro(const std::string& macro_id) const;
    bool attach_macro_to_slide(const std::string& item_id, int32_t slide_index, const std::string& macro_id);
    std::vector<std::string> list_slide_macro_ids(const std::string& item_id, int32_t slide_index) const;
    // Every non-empty slides.background_media_path. False when the list could not be read (the
    // caller must then assume any file may be referenced).
    bool list_slide_media_paths(std::vector<std::string>& out) const;

    std::vector<AudioBusRecord> list_audio_buses() const;
    bool update_audio_bus(const std::string& bus_id, int32_t channel_start, int32_t channel_count, float gain_db, bool muted);
    std::optional<std::string> find_item_id_by_ccli(const std::string& ccli_number) const override;
    std::vector<AudioTrackRecord> list_audio_tracks() const;
    std::optional<AudioTrackRecord> get_audio_track(const std::string& track_id) const;
    std::optional<std::string> add_audio_track(const AudioTrackRecord& track);

    // Phase 4: CCLI Auto-Reporting & Ecosystem Settings
    // Returns false only when the write failed; an item that is not a song is nothing to record.
    bool record_ccli_usage(const std::string& item_id, const std::string& service_date_override = "", int32_t count = 1);
    std::vector<CcliUsageRecord> list_ccli_usage() const;

    // Phase 5: Per-Screen Edge Blend, Corner-Pin Warping & LED Pixel Mapping
    PrezentScreenWarpConfig get_screen_warp(const std::string& screen_id) const;
    bool upsert_screen_warp(const PrezentScreenWarpConfig& cfg);
    bool reset_screen_warp(const std::string& screen_id);

private:
    class Transaction;

    bool exec_sql(const char* sql);
    bool prepare_write(const char* sql, sqlite3_stmt** out);
    bool fail_open(PrezentCreateError code, std::string message);
    bool step_done(sqlite3_stmt* stmt);
    void note_write_result(int rc);
    bool init_schema();
    bool apply_schema_v2();
    bool apply_schema_v3();
    bool apply_schema_v4();
    bool apply_schema_v5();
    bool ensure_v3_objects();
    bool ensure_v4_objects();
    bool ensure_v5_objects();
    bool add_column_if_missing(const char* table, const char* column, const char* declaration);
    bool rebuild_search_indexes();
    bool ensure_essential_rows();
    void finish_interrupted_bible_import();
    static int on_busy(void* self, int attempts);
    static int on_wal_commit(void* self, sqlite3* db, const char* schema, int wal_frames);
    bool refresh_item_fts(const std::string& item_id);
    int32_t store_bible_verses(
        const std::string& abbreviation,
        const std::string& name,
        const std::string& language,
        const std::string& license,
        const std::string& copyright_notice,
        const std::vector<BibleVerseInput>& verses,
        bool replace_existing);
    std::string ensure_library_id(const std::string& library_name);

    sqlite3* db_ = nullptr;
    std::string path_;
    std::string open_error_;
    int32_t open_error_code_ = PREZENT_CREATE_OK;
    bool in_memory_ = false;
    intptr_t instance_lock_ = -1;   // "<db>.lock" held for the lifetime of the connection

    int32_t failed_writes_ = 0;
    bool last_write_failed_ = false;
    std::string last_error_;
    int last_error_rc_ = 0;         // SQLite result code that produced last_error_
    uint64_t slides_generation_ = 0;

    DetachedWriteState detached_;
    uint64_t detached_txn_not_waited_for_ = 0;  // the one on_busy() gave up on (see there)
};

} // namespace prezent::db
