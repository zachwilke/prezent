#ifndef PREZENT_C_H
#define PREZENT_C_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
  #ifdef PREZENT_CORE_EXPORTS
    #define PREZENT_API __declspec(dllexport)
  #else
    #define PREZENT_API __declspec(dllimport)
  #endif
#else
  #define PREZENT_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define PREZENT_ABI_VERSION 12

typedef struct PrezentEngine PrezentEngine;

typedef enum PrezentStatus {
    PREZENT_OK = 0,
    PREZENT_ERR_INVALID_ARG = 1,
    PREZENT_ERR_DB = 2,        /* the library could not be written (locked, read-only, disk full). Create and
                                * import calls return it whenever one of their writes failed, even when part
                                * of an import was saved: see prezent_get_persistence_status() for the reason */
    PREZENT_ERR_NOT_FOUND = 3,
    PREZENT_ERR_PARSE = 4,
    PREZENT_ERR_IO = 5,
    PREZENT_ERR_INTERNAL = 6   /* unexpected internal failure, caught at the ABI boundary */
} PrezentStatus;

typedef enum PrezentWorkspaceMode {
    PREZENT_WORKSPACE_STUDIO = 0,   /* ProPresenter-familiar layout & direct-fire */
    PREZENT_WORKSPACE_CLASSIC = 1   /* EasyWorship-familiar layout & Preview->Go Live */
} PrezentWorkspaceMode;

typedef enum PrezentLayerFlags {
    PREZENT_LAYER_NONE          = 0,
    PREZENT_LAYER_SCREEN_COLOR  = 1 << 0,
    PREZENT_LAYER_VIDEO_INPUT   = 1 << 1,
    PREZENT_LAYER_MEDIA         = 1 << 2,
    PREZENT_LAYER_SLIDE         = 1 << 3,
    PREZENT_LAYER_ANNOUNCEMENTS = 1 << 4,
    PREZENT_LAYER_PROPS         = 1 << 5,
    PREZENT_LAYER_MESSAGES      = 1 << 6,
    PREZENT_LAYER_MASK          = 1 << 7,
    PREZENT_LAYER_ALL           = 0xFF
} PrezentLayerFlags;

typedef enum PrezentThemeLayoutStyle {
    PREZENT_THEME_FULLSCREEN  = 0,
    PREZENT_THEME_LOWER_THIRD = 1,
    PREZENT_THEME_SCRIPTURE   = 2
} PrezentThemeLayoutStyle;

typedef enum PrezentTimerKind {
    PREZENT_TIMER_COUNTDOWN = 0,
    PREZENT_TIMER_ELAPSED   = 1
} PrezentTimerKind;

typedef enum PrezentTimerState {
    PREZENT_TIMER_STOPPED = 0,
    PREZENT_TIMER_RUNNING = 1,
    PREZENT_TIMER_PAUSED  = 2
} PrezentTimerState;

typedef struct PrezentScriptureRef {
    int32_t book_num;
    int32_t chapter;
    int32_t verse_start;
    int32_t verse_end;
    char canonical_name[64];
} PrezentScriptureRef;

typedef struct PrezentScriptureSearchHit {
    char bible_abbrev[16];
    int32_t book_num;
    int32_t chapter;
    int32_t verse;
    char reference[96];
    char text[512];
} PrezentScriptureSearchHit;

typedef enum PrezentScriptureSuggestionKind {
    PREZENT_SCRIPTURE_SUGGEST_BOOK = 0,
    PREZENT_SCRIPTURE_SUGGEST_REFERENCE = 1,
    PREZENT_SCRIPTURE_SUGGEST_VERSE = 2
} PrezentScriptureSuggestionKind;

typedef struct PrezentScriptureSuggestion {
    int32_t kind;
    int32_t book_num;
    int32_t chapter;
    int32_t verse_start;
    int32_t verse_end;
    int32_t chapter_count;
    int32_t score;
    int32_t cached_in_active;
    char bible_abbrev[16];
    char completion[96];
    char display_ref[96];
    char match_hint[64];
    char snippet[384];
} PrezentScriptureSuggestion;

typedef struct PrezentLibraryItemSummary {
    char item_id[64];
    char library_name[64];
    char kind[24];
    char title[256];
    char author[128];
    char ccli_number[32];
    char source_origin[32];
} PrezentLibraryItemSummary;

typedef struct PrezentThemeSummary {
    char id[64];
    char name[128];
    PrezentThemeLayoutStyle layout_style;
    float font_size_ratio;
    uint8_t transparent_bg;
    uint8_t draw_shadow;
    char text_color[16];
    char scrim_color[16];
} PrezentThemeSummary;

typedef struct PrezentScreenSummary {
    char id[64];
    char name[128];
    char role[32];
    int32_t display_index;
    uint32_t width;
    uint32_t height;
} PrezentScreenSummary;

typedef struct PrezentLookSummary {
    char id[64];
    char name[128];
    uint8_t is_active;
} PrezentLookSummary;

typedef struct PrezentTimerSummary {
    char id[64];
    char name[128];
    PrezentTimerKind kind;
    PrezentTimerState state;
    int32_t duration_seconds;
    int32_t current_seconds; /* remaining for countdown (can be negative on overrun), elapsed for elapsed */
    uint8_t is_overrun;
    char formatted_time[32];
} PrezentTimerSummary;

typedef struct PrezentPropSummary {
    char id[64];
    char name[128];
    char text_content[256];
    char position[32];
    uint8_t is_active;
} PrezentPropSummary;

typedef struct PrezentMacroSummary {
    char id[64];
    char name[128];
    char color[16];
    int32_t action_count;
} PrezentMacroSummary;

typedef struct PrezentAudioBusSummary {
    char id[64];
    char name[128];
    int32_t channel_start;
    int32_t channel_count;
    float gain_db;
    uint8_t muted;
} PrezentAudioBusSummary;

typedef struct PrezentAudioTrackSummary {
    char id[64];
    char playlist_name[128];
    char title[128];
    char file_path[512];
    char bus_id[64];
    int32_t fade_ms;
    uint8_t loop_enabled;
    uint8_t is_playing;
} PrezentAudioTrackSummary;

typedef struct PrezentBroadcastStatus {
    uint8_t ndi_runtime_available;
    uint8_t ndi_sender_active;
    uint8_t decklink_runtime_available;
    uint8_t live_video_input_enabled;
    char ndi_source_name[128];
    char active_audio_track_path[512];
    char active_audio_bus_id[64];
    int32_t active_audio_channel_start;
} PrezentBroadcastStatus;

typedef struct PrezentStageSnapshot {
    char layout_name[128];
    char current_slide_text[2048];
    char current_group_label[64];
    char next_slide_text[2048];
    char next_group_label[64];
    char slide_notes[512];
    char stage_message[512];
    char system_clock[32];
    char primary_timer_text[32];
    uint8_t timer_is_overrun;
    uint8_t stage_server_running;
    uint16_t stage_server_port;
} PrezentStageSnapshot;

typedef struct PrezentMigrationScan {
    uint8_t found;
    int32_t presentations_count;
    int32_t libraries_count;
    int32_t playlists_count;
    int32_t themes_count;
    int32_t props_count;
    int32_t stage_layouts_count;
    int32_t media_count;
    char source_kind[32];
    char summary[512];
} PrezentMigrationScan;

typedef struct PrezentMigrationResult {
    uint8_t ok;
    int32_t items_imported;
    int32_t slides_imported;
    int32_t themes_imported;
    int32_t props_imported;
    int32_t stage_layouts_imported;
    int32_t warnings_count;
    char source_kind[32];
    char message[512];
} PrezentMigrationResult;

typedef struct PrezentBibleImportResult {
    uint8_t ok;
    int32_t verses_imported;
    char format_detected[32];
    char abbreviation[32];
    char message[256];
} PrezentBibleImportResult;

typedef struct PrezentFormatImportResult {
    uint8_t ok;
    int32_t items_imported;
    int32_t slides_imported;
    char format_detected[32];
    char first_item_id[64];
    char message[256];
} PrezentFormatImportResult;

typedef struct PrezentBundleResult {
    uint8_t ok;
    int32_t items_count;
    int32_t slides_count;
    int32_t media_files_count;
    char message[256];
} PrezentBundleResult;

typedef struct PrezentCcliEntry {
    char song_title[256];
    char author[128];
    char ccli_number[32];
    char service_date[16];
    int32_t display_count;
} PrezentCcliEntry;

typedef struct PrezentPcoSyncResult {
    uint8_t ok;
    int32_t items_imported;
    int32_t songs_imported;
    char plan_title[128];
    char message[256];
} PrezentPcoSyncResult;

typedef struct PrezentScreenWarpConfig {
    char screen_id[64];
    float tl_x, tl_y;
    float tr_x, tr_y;
    float br_x, br_y;
    float bl_x, bl_y;
    float blend_left;
    float blend_right;
    float blend_top;
    float blend_bottom;
    float blend_gamma;
    float black_level_lift;
    float led_crop_x;
    float led_crop_y;
    float led_crop_w;
    float led_crop_h;
} PrezentScreenWarpConfig;

typedef struct PrezentProductionStatus {
    uint8_t is_recording;
    uint8_t is_streaming_rtmp;
    uint8_t live_captions_enabled;
    uint8_t locale_is_rtl;
    uint64_t recorded_frames;
    uint32_t video_bitrate_kbps;
    uint8_t use_hevc;
    int32_t loaded_plugins_count;
    char active_locale[16];
    char recording_path[512];
    char rtmp_url[256];
    char active_caption_text[512];
} PrezentProductionStatus;

typedef struct PrezentPluginSummary {
    char id[64];
    char name[128];
    char version[32];
    char author[128];
    char path[512];
    uint32_t events_received;
    uint32_t failures;   /* exceptions/faults that escaped the plugin's event handler */
    uint8_t disabled;    /* 1 = stopped receiving events after a failure (stays listed) */
    uint8_t reserved[3];
} PrezentPluginSummary;

typedef struct PrezentOnlineSongHit {
    char provider[24];
    char external_id[64];
    char title[256];
    char author[128];
    char ccli_number[32];
    char copyright[256];
    uint8_t is_public_domain;
    char preview_lyrics[4096];
} PrezentOnlineSongHit;

typedef struct PrezentSmartPastePreview {
    uint8_t detected;
    char format_kind[32];
    char title[256];
    char author[128];
    char ccli_number[32];
    int32_t estimated_slides;
} PrezentSmartPastePreview;

typedef struct PrezentBibleTranslationSummary {
    char abbreviation[16];
    char name[128];
    char provider[24];             /* "offline", "esv", "nlt", "api_bible" */
    char default_api_bible_id[64]; /* Official API.Bible ID (e.g. NIV 78a9f6124f344018-01, NASB a761ca71e0b3ddcf-01) */
    char copyright_notice[256];
    uint8_t is_public_domain;
    uint8_t requires_api_key;
    int32_t cached_verse_count;
} PrezentBibleTranslationSummary;

typedef enum PrezentLyricFormatFlags {
    PREZENT_LYRIC_FMT_NONE               = 0,
    PREZENT_LYRIC_FMT_NORMALIZE_SECTIONS = 1 << 0,
    PREZENT_LYRIC_FMT_STRIP_CHORDS       = 1 << 1,
    PREZENT_LYRIC_FMT_STRIP_PUNCTUATION  = 1 << 2,
    PREZENT_LYRIC_FMT_TITLE_CASE_LINES   = 1 << 3,
    PREZENT_LYRIC_FMT_REFLOW_SLIDES      = 1 << 4,
    PREZENT_LYRIC_FMT_CLEAN_ALL          = 0x1F
} PrezentLyricFormatFlags;

typedef struct PrezentExtractedWebLyrics {
    uint8_t ok;
    uint8_t blocked_by_captcha;
    char title[256];
    char author[128];
    char ccli_number[32];
    char copyright[256];
    char source_host[128];
    char extraction_method[48];
    char message[256];
} PrezentExtractedWebLyrics;

typedef struct PrezentRenderSnapshot {
    uint64_t frame_revision;
    uint64_t media_revision;
    PrezentWorkspaceMode workspace_mode;
    bool is_blackout;
    bool is_logo_active;
    uint32_t active_layers_mask;      /* Effective 8-layer bitmask after Look routing */
    uint32_t transition_duration_ms;
    PrezentThemeLayoutStyle theme_style;
    bool transparent_background;
    bool mask_enabled;
    float bg_r;
    float bg_g;
    float bg_b;
    float bg_a;
    char screen_id[64];
    char active_look_id[64];
    char active_media_path[512];
    char live_item_id[64];
    int32_t live_slide_index;
    char live_group_label[64];
    char live_slide_text[2048];
    char live_reference[128];
    char announcement_text[1024];     /* Layer 5: Announcements */
    char active_props_text[512];      /* Layer 6: Props overlay text (token-resolved) */
    char active_message_text[512];    /* Layer 7: Real-time alert message */
    char preview_item_id[64];
    int32_t preview_slide_index;
    char preview_slide_text[2048];
} PrezentRenderSnapshot;

/* Lifecycle */
PREZENT_API uint32_t prezent_abi_version(void);
PREZENT_API const char* prezent_version_string(void);
/* Opens (creating or upgrading if needed) the library at db_path; only the literal ":memory:"
 * gives a private throw-away library (NULL or empty db_path is rejected). Returns NULL when the
 * library cannot be used for a show: unreadable or not a database, read-only, saved by a newer
 * Prezent, or already open in another running copy (an exclusive lock on "<db_path>.lock" is held
 * for the engine's lifetime). The reason is available from prezent_get_last_create_error(); callers
 * should show it rather than silently substitute another library. */
PREZENT_API PrezentEngine* prezent_engine_create(const char* db_path);
PREZENT_API void prezent_engine_destroy(PrezentEngine* engine);

/* Workspace Familiarity Switcher */
PREZENT_API PrezentWorkspaceMode prezent_get_workspace_mode(const PrezentEngine* engine);
PREZENT_API PrezentStatus prezent_set_workspace_mode(PrezentEngine* engine, PrezentWorkspaceMode mode);

/* Sample / Library / Schedule CRUD */
PREZENT_API PrezentStatus prezent_seed_demo_data(PrezentEngine* engine);
PREZENT_API int32_t prezent_get_schedule_item_count(const PrezentEngine* engine);
PREZENT_API PrezentStatus prezent_get_schedule_item_summary(
    const PrezentEngine* engine,
    int32_t index,
    char* out_item_id, size_t item_id_cap,
    char* out_title, size_t title_cap,
    char* out_kind, size_t kind_cap);

PREZENT_API PrezentStatus prezent_add_item_to_schedule(PrezentEngine* engine, const char* item_id, int32_t insert_index);
PREZENT_API PrezentStatus prezent_reorder_schedule_item(PrezentEngine* engine, int32_t from_index, int32_t to_index);
PREZENT_API PrezentStatus prezent_remove_schedule_item(PrezentEngine* engine, int32_t index);

PREZENT_API int32_t prezent_search_library_items(
    const PrezentEngine* engine,
    const char* query,
    PrezentLibraryItemSummary* out_items,
    int32_t max_items);

PREZENT_API PrezentStatus prezent_create_song_from_text(
    PrezentEngine* engine,
    const char* title,
    const char* author,
    const char* raw_lyrics_or_chordpro,
    char* out_item_id, size_t out_id_cap);

PREZENT_API PrezentStatus prezent_update_slide_text(
    PrezentEngine* engine,
    const char* item_id,
    int32_t slide_index,
    const char* new_plain_text);

PREZENT_API int32_t prezent_get_item_slide_count(const PrezentEngine* engine, const char* item_id);
PREZENT_API PrezentStatus prezent_get_item_slide_summary(
    const PrezentEngine* engine,
    const char* item_id,
    int32_t slide_index,
    char* out_group_label, size_t group_label_cap,
    char* out_group_color, size_t group_color_cap,
    char* out_text, size_t text_cap);

/* Dual-Deck Preview, Live Show Control & 8-Layer Operations */
PREZENT_API PrezentStatus prezent_select_preview(PrezentEngine* engine, const char* item_id, int32_t slide_index);
PREZENT_API PrezentStatus prezent_go_live_from_preview(PrezentEngine* engine);
PREZENT_API PrezentStatus prezent_fire_slide_live(PrezentEngine* engine, const char* item_id, int32_t slide_index);
PREZENT_API PrezentStatus prezent_set_active_media_background(PrezentEngine* engine, const char* media_path);
PREZENT_API PrezentStatus prezent_set_announcement_text(PrezentEngine* engine, const char* announcement_text);
PREZENT_API PrezentStatus prezent_set_mask_enabled(PrezentEngine* engine, bool enabled);
PREZENT_API PrezentStatus prezent_clear_layers(PrezentEngine* engine, uint32_t layer_mask);
PREZENT_API PrezentStatus prezent_set_blackout(PrezentEngine* engine, bool enabled);
PREZENT_API PrezentStatus prezent_set_logo(PrezentEngine* engine, bool enabled);

/* Phase 2: Multi-Screen, Audience Looks & Themes */
PREZENT_API int32_t prezent_list_screens(const PrezentEngine* engine, PrezentScreenSummary* out_screens, int32_t max_screens);
PREZENT_API int32_t prezent_list_looks(const PrezentEngine* engine, PrezentLookSummary* out_looks, int32_t max_looks);
PREZENT_API PrezentStatus prezent_set_active_look(PrezentEngine* engine, const char* look_id);
PREZENT_API int32_t prezent_list_themes(const PrezentEngine* engine, PrezentThemeSummary* out_themes, int32_t max_themes);
PREZENT_API PrezentStatus prezent_set_active_preview_screen(PrezentEngine* engine, const char* screen_id);

/* Phase 2: Timers, Props & Messages */
PREZENT_API int32_t prezent_list_timers(const PrezentEngine* engine, PrezentTimerSummary* out_timers, int32_t max_timers);
PREZENT_API PrezentStatus prezent_timer_control(PrezentEngine* engine, const char* timer_id, PrezentTimerState target_state);
PREZENT_API PrezentStatus prezent_timer_reset(PrezentEngine* engine, const char* timer_id, int32_t new_duration_seconds);

PREZENT_API int32_t prezent_list_props(const PrezentEngine* engine, PrezentPropSummary* out_props, int32_t max_props);
PREZENT_API PrezentStatus prezent_set_prop_active(PrezentEngine* engine, const char* prop_id, bool active);
PREZENT_API PrezentStatus prezent_create_prop(PrezentEngine* engine, const char* name, const char* text_content, const char* position, char* out_id, size_t out_cap);

PREZENT_API PrezentStatus prezent_fire_message(PrezentEngine* engine, const char* message_text, int32_t auto_clear_seconds);
PREZENT_API PrezentStatus prezent_clear_message(PrezentEngine* engine);

/* Phase 2: Stage Display & Embedded LAN Stage Web Server */
PREZENT_API PrezentStatus prezent_set_stage_message(PrezentEngine* engine, const char* stage_message);
PREZENT_API PrezentStatus prezent_get_stage_snapshot(const PrezentEngine* engine, PrezentStageSnapshot* out_stage);
PREZENT_API PrezentStatus prezent_start_stage_server(PrezentEngine* engine, uint16_t port, uint16_t* out_bound_port);
PREZENT_API PrezentStatus prezent_stop_stage_server(PrezentEngine* engine);

/* Phase 3: Slide Navigation, Macros, Slide Actions, Audio Routing, Broadcast I/O & OpenAPI REST */
PREZENT_API PrezentStatus prezent_next_slide(PrezentEngine* engine);
PREZENT_API PrezentStatus prezent_previous_slide(PrezentEngine* engine);

PREZENT_API int32_t prezent_list_macros(const PrezentEngine* engine, PrezentMacroSummary* out_macros, int32_t max_macros);
PREZENT_API PrezentStatus prezent_trigger_macro(PrezentEngine* engine, const char* macro_id);
PREZENT_API PrezentStatus prezent_attach_macro_to_slide(PrezentEngine* engine, const char* item_id, int32_t slide_index, const char* macro_id);

PREZENT_API int32_t prezent_list_audio_buses(const PrezentEngine* engine, PrezentAudioBusSummary* out_buses, int32_t max_buses);
PREZENT_API int32_t prezent_list_audio_tracks(const PrezentEngine* engine, PrezentAudioTrackSummary* out_tracks, int32_t max_tracks);
PREZENT_API PrezentStatus prezent_add_audio_track(
    PrezentEngine* engine,
    const char* title,
    const char* file_path,
    const char* bus_id,
    bool loop_enabled,
    char* out_track_id,
    size_t out_cap);
PREZENT_API PrezentStatus prezent_play_audio_track(PrezentEngine* engine, const char* track_id);
PREZENT_API PrezentStatus prezent_stop_audio(PrezentEngine* engine);

PREZENT_API PrezentStatus prezent_get_broadcast_status(PrezentEngine* engine, PrezentBroadcastStatus* out_status);
PREZENT_API PrezentStatus prezent_set_ndi_enabled(PrezentEngine* engine, bool enabled, const char* source_name);
PREZENT_API PrezentStatus prezent_submit_ndi_rgba_frame(
    PrezentEngine* engine,
    const uint8_t* rgba,
    uint32_t width,
    uint32_t height);
PREZENT_API PrezentStatus prezent_set_live_video_input_enabled(PrezentEngine* engine, bool enabled);

PREZENT_API PrezentStatus prezent_send_osc_int(const char* ipv4_host, uint16_t port, const char* address, int32_t value);
PREZENT_API PrezentStatus prezent_send_artnet_dmx_channel(const char* ipv4_host, uint16_t universe, uint16_t channel_1_based, uint8_t value);

/* Directly invokes the OpenAPI 3.1 REST / Companion router (also served over HTTP under /v1/ routes) */
PREZENT_API PrezentStatus prezent_dispatch_http_request(
    PrezentEngine* engine,
    const char* method,
    const char* path,
    int32_t* out_http_status,
    char* out_body,
    size_t body_cap);

/* Dynamic Linked-Text Token Resolver ({timer:countdown}, {clock:12h}, {slide:current}, {slide:next}, {scripture:ref}) */
PREZENT_API PrezentStatus prezent_resolve_linked_text(
    const PrezentEngine* engine,
    const char* input_template,
    char* out_resolved,
    size_t out_cap);

/* Render Frame Snapshots (default preview screen OR explicit screen_id for Look-routed multi-screen) */
PREZENT_API PrezentStatus prezent_get_render_snapshot(const PrezentEngine* engine, PrezentRenderSnapshot* out_snapshot);
PREZENT_API PrezentStatus prezent_get_screen_render_snapshot(
    const PrezentEngine* engine,
    const char* screen_id,
    PrezentRenderSnapshot* out_snapshot);

PREZENT_API bool prezent_has_deterministic_text_engine(const PrezentEngine* engine);

PREZENT_API PrezentStatus prezent_render_slide_bitmap(
    PrezentEngine* engine,
    const char* main_text,
    const char* reference_footer,
    uint32_t width,
    uint32_t height,
    uint8_t* out_rgba,
    size_t rgba_byte_cap,
    int32_t* out_lines_laid_out,
    float* out_final_font_size);

PREZENT_API PrezentStatus prezent_render_styled_overlay_bitmap(
    PrezentEngine* engine,
    const PrezentRenderSnapshot* snapshot,
    uint32_t width,
    uint32_t height,
    uint8_t* out_rgba,
    size_t rgba_byte_cap);

/* Scripture */
PREZENT_API PrezentStatus prezent_parse_scripture_ref(const char* query, PrezentScriptureRef* out_ref);
PREZENT_API PrezentStatus prezent_lookup_scripture_text(
    const PrezentEngine* engine,
    const char* bible_abbrev,
    const char* query,
    char* out_reference, size_t ref_cap,
    char* out_text, size_t text_cap);

PREZENT_API int32_t prezent_search_scripture_keyword(
    const PrezentEngine* engine,
    const char* bible_abbrev,
    const char* keyword_query,
    PrezentScriptureSearchHit* out_hits,
    int32_t max_hits);

PREZENT_API int32_t prezent_suggest_scripture(
    const PrezentEngine* engine,
    const char* bible_abbrev,
    const char* query,
    PrezentScriptureSuggestion* out_suggestions,
    int32_t max_suggestions);

PREZENT_API PrezentStatus prezent_add_scripture_to_schedule(
    PrezentEngine* engine,
    const char* bible_abbrev,
    const char* query,
    int32_t insert_index,
    char* out_new_item_id, size_t out_id_cap);

PREZENT_API PrezentStatus prezent_import_bible_file(
    PrezentEngine* engine,
    const char* path,
    const char* abbrev_override,
    const char* name_override,
    PrezentBibleImportResult* out_result);

/* Hardened ProPresenter & EasyWorship Onboarding / Migration */
PREZENT_API PrezentStatus prezent_scan_propresenter_workspace(const char* root_dir, PrezentMigrationScan* out_scan);
PREZENT_API PrezentStatus prezent_import_propresenter_workspace(PrezentEngine* engine, const char* root_dir, PrezentMigrationResult* out_result);
PREZENT_API PrezentStatus prezent_scan_easyworship_workspace(const char* root_dir, PrezentMigrationScan* out_scan);
PREZENT_API PrezentStatus prezent_import_easyworship_workspace(PrezentEngine* engine, const char* root_dir, PrezentMigrationResult* out_result);

/* Shared RTF Parser */
PREZENT_API PrezentStatus prezent_rtf_to_plain_text(
    const char* rtf_input, size_t rtf_len,
    char* out_text, size_t out_cap, size_t* out_written);

/* Phase 4: Ecosystem Format Importers (OpenLyrics, ChordPro, SongSelect, FreeShow, OpenLP, PPTX) */
PREZENT_API PrezentStatus prezent_import_format_file(
    PrezentEngine* engine,
    const char* file_path,
    PrezentFormatImportResult* out_result);

/* Phase 4: Self-Contained Portable .pztpkg Schedule/Show Bundles */
PREZENT_API PrezentStatus prezent_export_pztpkg(
    const PrezentEngine* engine,
    const char* dest_pztpkg_path,
    bool include_media,
    PrezentBundleResult* out_result);

PREZENT_API PrezentStatus prezent_import_pztpkg(
    PrezentEngine* engine,
    const char* src_pztpkg_path,
    const char* media_extract_dir,
    PrezentBundleResult* out_result);

/* Phase 4: CCLI Usage Auto-Reporting (CSV & JSON export) */
PREZENT_API int32_t prezent_list_ccli_usage(
    const PrezentEngine* engine,
    PrezentCcliEntry* out_entries,
    int32_t max_entries);

PREZENT_API PrezentStatus prezent_export_ccli_report(
    const PrezentEngine* engine,
    const char* dest_path,
    const char* format_csv_or_json);

/* Phase 4: Planning Center Services (PCO) OAuth 2.0 PKCE + JSON:API Plan Sync */
PREZENT_API PrezentStatus prezent_build_pco_oauth_url(
    const char* client_id,
    const char* redirect_uri,
    const char* code_challenge,
    const char* state,
    char* out_url,
    size_t url_cap);

PREZENT_API PrezentStatus prezent_import_pco_plan_json(
    PrezentEngine* engine,
    const char* pco_json,
    size_t pco_json_len,
    PrezentPcoSyncResult* out_result);

/* Phase 4: BYOK Bible API Connectors (Crossway ESV API & API.Bible) */
PREZENT_API PrezentStatus prezent_build_byok_bible_url(
    const char* provider,
    const char* bible_id,
    const char* reference_query,
    char* out_url,
    size_t url_cap);

PREZENT_API PrezentStatus prezent_ingest_byok_bible_json(
    PrezentEngine* engine,
    const char* provider,
    const char* bible_abbrev,
    const char* response_json,
    size_t json_len,
    PrezentBibleImportResult* out_result);

/* Phase 5: Multi-Projector Edge Blending, Corner-Pin Warping & LED Wall Pixel Mapping */
PREZENT_API PrezentStatus prezent_get_screen_warp(
    const PrezentEngine* engine,
    const char* screen_id,
    PrezentScreenWarpConfig* out_config);

PREZENT_API PrezentStatus prezent_set_screen_warp(
    PrezentEngine* engine,
    const PrezentScreenWarpConfig* config);

PREZENT_API PrezentStatus prezent_reset_screen_warp(
    PrezentEngine* engine,
    const char* screen_id);

/* Phase 5: Hardware Local Program Recording & RTMP Streaming */
PREZENT_API PrezentStatus prezent_start_program_recording(
    PrezentEngine* engine,
    const char* output_mp4_path,
    uint32_t bitrate_kbps,
    bool use_hevc);

PREZENT_API PrezentStatus prezent_stop_program_recording(PrezentEngine* engine);

PREZENT_API PrezentStatus prezent_set_rtmp_stream(
    PrezentEngine* engine,
    bool enabled,
    const char* rtmp_url,
    uint32_t bitrate_kbps);

PREZENT_API PrezentStatus prezent_report_recorded_frame(PrezentEngine* engine);

/* Phase 5: Live Captions (On-Device Whisper / Speech Bridge) & i18n / RTL Localization */
PREZENT_API PrezentStatus prezent_set_live_captions_enabled(PrezentEngine* engine, bool enabled);
PREZENT_API PrezentStatus prezent_push_live_caption(PrezentEngine* engine, const char* caption_text, bool is_final);

PREZENT_API PrezentStatus prezent_set_locale(PrezentEngine* engine, const char* locale_code);
PREZENT_API PrezentStatus prezent_translate_ui_key(
    const PrezentEngine* engine,
    const char* key,
    char* out_text,
    size_t out_cap);

/* Phase 5: Native C ABI Plugin Host */
PREZENT_API PrezentStatus prezent_load_plugin(PrezentEngine* engine, const char* library_path);
PREZENT_API int32_t prezent_list_plugins(
    const PrezentEngine* engine,
    PrezentPluginSummary* out_plugins,
    int32_t max_plugins);

PREZENT_API PrezentStatus prezent_get_production_status(
    const PrezentEngine* engine,
    PrezentProductionStatus* out_status);

/* SongSelect Drop-In: Smart Clipboard/Paste, Online Lyric Search (LRCLIB / Hymnary) & Offline Public-Domain Hymnal */
PREZENT_API PrezentStatus prezent_inspect_smart_paste(
    const char* raw_text,
    size_t raw_len,
    PrezentSmartPastePreview* out_preview);

PREZENT_API PrezentStatus prezent_import_smart_paste(
    PrezentEngine* engine,
    const char* raw_text,
    size_t raw_len,
    bool add_to_schedule,
    PrezentFormatImportResult* out_result);

PREZENT_API PrezentStatus prezent_build_online_song_search_url(
    const char* provider,
    const char* query,
    char* out_url,
    size_t url_cap);

PREZENT_API int32_t prezent_parse_online_song_search_json(
    const char* provider,
    const char* json,
    size_t json_len,
    PrezentOnlineSongHit* out_hits,
    int32_t max_hits);

PREZENT_API PrezentStatus prezent_import_online_song_hit(
    PrezentEngine* engine,
    const PrezentOnlineSongHit* hit,
    bool add_to_schedule,
    char* out_item_id,
    size_t out_id_cap);

PREZENT_API PrezentStatus prezent_seed_public_domain_hymnal(
    PrezentEngine* engine,
    int32_t* out_hymns_added);

/* First-Class Bible Translation Registry (BSB, ESV, NIV, NLT, NASB, WEB, KJV + Custom Imports) & Smart Scripture Paste */
PREZENT_API int32_t prezent_list_bible_translations(
    const PrezentEngine* engine,
    PrezentBibleTranslationSummary* out_bibles,
    int32_t max_bibles);

PREZENT_API PrezentStatus prezent_ingest_scripture_paste(
    PrezentEngine* engine,
    const char* bible_abbrev,
    const char* reference_hint,
    const char* raw_text,
    size_t raw_len,
    PrezentBibleImportResult* out_result);

/* Web URL Lyric Extractor & Interactive Lyric Editor (ABI v9) */
PREZENT_API PrezentStatus prezent_validate_public_url(
    const char* raw_url,
    char* out_normalized_url,
    size_t out_cap);

PREZENT_API PrezentStatus prezent_extract_lyrics_from_web_html(
    const char* source_url,
    const char* html_or_text,
    size_t html_len,
    PrezentExtractedWebLyrics* out_result,
    char* out_lyrics,
    size_t lyrics_cap);

PREZENT_API PrezentStatus prezent_format_lyrics(
    const char* raw_lyrics,
    size_t raw_len,
    uint32_t format_flags,
    int32_t max_lines_per_slide,
    char* out_formatted,
    size_t out_cap);

PREZENT_API PrezentStatus prezent_save_edited_song(
    PrezentEngine* engine,
    const char* title,
    const char* author,
    const char* copyright,
    const char* ccli_number,
    const char* source_origin,
    const char* lyrics_text,
    int32_t max_lines_per_slide,
    bool add_to_schedule,
    char* out_item_id,
    size_t out_id_cap);

/* ProPresenter-Compatible MIDI Engine & Blackmagic Design DeckLink / ATEM (ABI v10) */
typedef struct PrezentMidiConfig {
    uint8_t enabled;
    uint8_t auto_reconnect;
    uint8_t os_backend_active;
    int32_t input_channel;      /* 0 = Omni (All 1..16), 1..16 = specific channel */
    int32_t note_offset;        /* ProPresenter C-2 = 0 (default), Ableton C-1 = +12/-12 */
    int32_t input_device_index;
    int32_t output_device_index;
} PrezentMidiConfig;

typedef struct PrezentMidiDeviceInfo {
    int32_t index;
    uint8_t is_input;
    uint8_t is_virtual;
    uint8_t is_connected;
    char name[128];
} PrezentMidiDeviceInfo;

typedef struct PrezentMidiMappingInfo {
    int32_t note_or_cc;
    uint8_t message_kind;       /* 0 = NoteOn, 1 = NoteOff, 2 = CC, 3 = ProgramChange */
    char action_id[64];
    char label[128];
} PrezentMidiMappingInfo;

typedef struct PrezentMidiLogItem {
    uint64_t sequence;
    uint8_t is_outbound;
    uint8_t channel;            /* 1..16 */
    uint8_t message_kind;       /* 0 = NoteOn, 1 = NoteOff, 2 = CC, 3 = ProgramChange */
    uint8_t data1;
    uint8_t data2;
    char resolved_action[96];
} PrezentMidiLogItem;

typedef struct PrezentDeckLinkDeviceInfo {
    int32_t device_index;
    uint8_t supports_output;
    uint8_t supports_input;
    uint8_t supports_external_keying;
    uint8_t supports_internal_keying;
    uint8_t is_active_output;
    char model_name[128];
    char display_name[128];
} PrezentDeckLinkDeviceInfo;

typedef struct PrezentDeckLinkConfig {
    uint8_t enabled;
    uint8_t runtime_available;
    int32_t output_device_index;
    int32_t input_device_index;
    uint8_t pixel_format;       /* 0 = BGRA8 Alpha, 1 = 10-bit YUV v210, 2 = 10-bit RGB r210 */
    uint8_t keying_mode;        /* 0 = None (SDI Program), 1 = External Key+Fill (ATEM), 2 = Internal Hardware Key */
    uint8_t key_level;          /* 0..255 */
    uint8_t premultiplied_alpha;
    uint8_t reference_sync_enabled;
    uint64_t frames_submitted;
    char video_mode[32];        /* e.g. "1080p59.94", "1080p60", "2160p59.94", "2160p60" */
    char library_path[256];
} PrezentDeckLinkConfig;

typedef struct PrezentAtemConfig {
    uint8_t enabled;
    uint16_t port;              /* default 9910 */
    int32_t last_program_input;
    int32_t last_preview_input;
    uint8_t dsk1_on_air;
    uint8_t dsk2_on_air;
    uint64_t commands_sent;
    char ip_address[64];
    char last_status[128];
} PrezentAtemConfig;

/* Per-slide media background & speaker notes (for PowerPoint visual slides & Stage Display) */
PREZENT_API PrezentStatus prezent_get_item_slide_media_and_notes(
    const PrezentEngine* engine,
    const char* item_id,
    int32_t slide_index,
    char* out_media_path,
    size_t media_cap,
    char* out_notes,
    size_t notes_cap);

/* MIDI Engine API */
PREZENT_API int32_t prezent_midi_list_devices(
    const PrezentEngine* engine,
    PrezentMidiDeviceInfo* out_devices,
    int32_t max_devices);

PREZENT_API PrezentStatus prezent_midi_get_config(
    const PrezentEngine* engine,
    PrezentMidiConfig* out_config);

PREZENT_API PrezentStatus prezent_midi_set_config(
    PrezentEngine* engine,
    const PrezentMidiConfig* config);

PREZENT_API int32_t prezent_midi_list_mappings(
    const PrezentEngine* engine,
    PrezentMidiMappingInfo* out_mappings,
    int32_t max_mappings);

PREZENT_API PrezentStatus prezent_midi_reset_default_map(PrezentEngine* engine);

PREZENT_API PrezentStatus prezent_midi_arm_learn(
    PrezentEngine* engine,
    const char* action_id);

PREZENT_API PrezentStatus prezent_midi_get_armed_learn(
    const PrezentEngine* engine,
    char* out_action_id,
    size_t out_cap);

PREZENT_API PrezentStatus prezent_midi_process_incoming(
    PrezentEngine* engine,
    uint8_t status_byte,
    uint8_t data1,
    uint8_t data2);

PREZENT_API PrezentStatus prezent_midi_send_message(
    PrezentEngine* engine,
    uint8_t message_kind,
    uint8_t channel_1_to_16,
    uint8_t data1,
    uint8_t data2);

PREZENT_API int32_t prezent_midi_list_log(
    const PrezentEngine* engine,
    PrezentMidiLogItem* out_items,
    int32_t max_items);

/* Blackmagic Design DeckLink SDI / Key+Fill & ATEM Switcher API */
PREZENT_API int32_t prezent_decklink_list_devices(
    PrezentEngine* engine,
    PrezentDeckLinkDeviceInfo* out_devices,
    int32_t max_devices);

PREZENT_API PrezentStatus prezent_decklink_get_config(
    PrezentEngine* engine,
    PrezentDeckLinkConfig* out_config);

PREZENT_API PrezentStatus prezent_decklink_set_config(
    PrezentEngine* engine,
    const PrezentDeckLinkConfig* config);

PREZENT_API PrezentStatus prezent_decklink_submit_rgba_frame(
    PrezentEngine* engine,
    const uint8_t* rgba,
    uint32_t width,
    uint32_t height);

PREZENT_API PrezentStatus prezent_decklink_split_alpha_key_fill(
    const uint8_t* rgba,
    uint32_t width,
    uint32_t height,
    bool premultiplied_alpha,
    uint8_t* out_fill_rgba,
    size_t fill_cap,
    uint8_t* out_key_rgba,
    size_t key_cap);

PREZENT_API PrezentStatus prezent_atem_get_config(
    const PrezentEngine* engine,
    PrezentAtemConfig* out_config);

PREZENT_API PrezentStatus prezent_atem_set_config(
    PrezentEngine* engine,
    const PrezentAtemConfig* config);

PREZENT_API PrezentStatus prezent_atem_send_command(
    PrezentEngine* engine,
    const char* command_kind,
    int32_t param);

/* Slide transition timing (0 = instant Cut, 1..5000 = smooth GPU dissolve in ms) */
PREZENT_API PrezentStatus prezent_set_transition_duration_ms(
    PrezentEngine* engine,
    uint32_t duration_ms);

/* ---- ABI v11: persistence health, storage locations and LAN remote access control ---- */

typedef struct PrezentPersistenceStatus {
    uint8_t is_in_memory;        /* 1 = running on a throw-away in-memory database: nothing will be saved */
    uint8_t is_read_only;        /* 1 = database file cannot be written */
    uint8_t is_degraded;         /* 1 = at least one write has failed since launch and has not yet recovered */
    uint8_t reserved;
    int32_t failed_write_count;  /* total failed writes since launch */
    char db_path[512];
    char last_error[256];        /* most recent SQLite / filesystem error text, empty if none */
} PrezentPersistenceStatus;

PREZENT_API PrezentStatus prezent_get_persistence_status(const PrezentEngine* engine, PrezentPersistenceStatus* out_status);

/* Human-readable reason why the most recent prezent_engine_create() on this thread returned NULL
 * (corrupt file, unwritable directory, newer schema, another running instance, ...). */
PREZENT_API PrezentStatus prezent_get_last_create_error(char* out_message, size_t message_cap);

/* Stable classification of that failure, so a UI can decide which recovery to offer without
 * matching on message text. */
typedef enum PrezentCreateError {
    PREZENT_CREATE_OK = 0,
    PREZENT_CREATE_ERR_ALREADY_OPEN = 1,  /* another running copy holds the library: never move it aside */
    PREZENT_CREATE_ERR_READ_ONLY = 2,     /* file or folder is not writable */
    PREZENT_CREATE_ERR_NEWER_SCHEMA = 3,  /* saved by a newer Prezent: never move aside, update the app */
    PREZENT_CREATE_ERR_CORRUPT = 4,       /* not a database / failed integrity: safe to move aside */
    PREZENT_CREATE_ERR_IO = 5,            /* missing directory, disk error, anything else from the OS */
    PREZENT_CREATE_ERR_INTERNAL = 6
} PrezentCreateError;
PREZENT_API int32_t prezent_get_last_create_error_code(void);

/* Moves an unusable database file (and its -wal/-shm) aside as "<name>.corrupt-<timestamp>" so a
 * fresh on-disk library can be created without destroying evidence. Never deletes anything. */
PREZENT_API PrezentStatus prezent_quarantine_database(const char* db_path, char* out_new_path, size_t new_path_cap);

/* Durable directory (next to the database) where imported/extracted media must be stored.
 * Never the system temp directory, which the OS purges. Created on demand. */
PREZENT_API PrezentStatus prezent_get_media_storage_dir(const PrezentEngine* engine, char* out_dir, size_t dir_cap);

/* Shared secret required by the LAN remote / REST API for every state-changing request. */
PREZENT_API PrezentStatus prezent_get_remote_access_token(PrezentEngine* engine, char* out_token, size_t token_cap);
PREZENT_API PrezentStatus prezent_regenerate_remote_access_token(PrezentEngine* engine, char* out_token, size_t token_cap);

/* Monotonic counter that changes whenever anything affecting the rendered output changes,
 * including changes made off the UI thread (MIDI, LAN remote/REST, plugins, timed-alert expiry).
 * Cheap (one mutex, no I/O): poll it to know when a new frame must be presented. */
PREZENT_API uint64_t prezent_get_state_revision(const PrezentEngine* engine);

PREZENT_API uint32_t prezent_get_transition_duration_ms(
    const PrezentEngine* engine);

/* Stage-only slide destination: suppresses the Slide layer on Audience outputs while keeping
 * Stage Display showing current & next slides. */
PREZENT_API PrezentStatus prezent_set_stage_only_mode(PrezentEngine* engine, bool enabled);
PREZENT_API bool prezent_get_stage_only_mode(const PrezentEngine* engine);

/* ---- ABI v12: Fast Full-Configuration Backups (.pztbackup) & Portable Schedule Files (.pztsched) ---- */

typedef struct PrezentBackupResult {
    uint8_t ok;
    uint8_t includes_media;
    uint8_t reserved[2];
    int32_t items_count;
    int32_t schedules_count;
    int32_t screens_count;
    int32_t themes_count;
    int32_t macros_count;
    int32_t media_files_count;
    uint64_t total_bytes;
    char created_at[64];
    char message[256];
} PrezentBackupResult;

/* Creates a fast, transactionally consistent single-file .pztbackup archive containing a hot SQLite
 * snapshot of the entire Prezent database, optional UI preferences JSON, and optional media files. */
PREZENT_API PrezentStatus prezent_create_backup(
    const PrezentEngine* engine,
    const char* dest_backup_path,
    const char* ui_prefs_json,
    bool include_media,
    PrezentBackupResult* out_result);

/* Validates a .pztbackup archive and reads its summary metadata without altering the live library. */
PREZENT_API PrezentStatus prezent_inspect_backup(
    const char* src_backup_path,
    PrezentBackupResult* out_result);

/* Validates and atomically restores a .pztbackup archive into the live running engine.
 * On failure the live library is left untouched. Copies any embedded UI preferences JSON if requested. */
PREZENT_API PrezentStatus prezent_restore_backup(
    PrezentEngine* engine,
    const char* src_backup_path,
    const char* media_extract_dir,
    char* out_ui_prefs_json,
    size_t ui_prefs_cap,
    PrezentBackupResult* out_result);

typedef struct PrezentScheduleFileResult {
    uint8_t ok;
    uint8_t replaced_existing;
    uint8_t reserved[2];
    int32_t items_count;
    int32_t slides_count;
    int32_t media_files_count;
    char schedule_name[128];
    char message[256];
} PrezentScheduleFileResult;

/* Saves or exports the active schedule to a lightweight .pztsched file (or .pztpkg bundle if path ends with .pztpkg). */
PREZENT_API PrezentStatus prezent_save_schedule_file(
    const PrezentEngine* engine,
    const char* dest_path,
    const char* schedule_name_override,
    bool include_media,
    PrezentScheduleFileResult* out_result);

/* Opens (replace_existing = true) or imports/appends (replace_existing = false) a .pztsched or .pztpkg schedule file. */
PREZENT_API PrezentStatus prezent_load_schedule_file(
    PrezentEngine* engine,
    const char* src_path,
    const char* media_extract_dir,
    bool replace_existing,
    PrezentScheduleFileResult* out_result);

/* Removes all entries from the active schedule without deleting items from the library. */
PREZENT_API PrezentStatus prezent_clear_schedule(PrezentEngine* engine);

#ifdef __cplusplus
}
#endif

#endif /* PREZENT_C_H */
