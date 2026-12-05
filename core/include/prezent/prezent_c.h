#ifndef PREZENT_C_H
#define PREZENT_C_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
  #if defined(PREZENT_CORE_STATIC)
    #define PREZENT_API
  #elif defined(PREZENT_CORE_EXPORTS)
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

#define PREZENT_ABI_VERSION 16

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
    /* ABI v16: Bilingual Secondary Text, Musician Chords & Slide Progress */
    char current_secondary_text[2048];
    char current_chords_text[2048];
    char next_chords_text[2048];
    char song_key[16];
    float slide_progress_0_to_1;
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
    /* ABI v13: Resolved Visual Theme & Legal Copyright/CCLI Footer Overlay */
    float theme_font_size_ratio;
    float theme_line_spacing_ratio;
    float theme_box_x;
    float theme_box_y;
    float theme_box_w;
    float theme_box_h;
    float theme_outline_width;
    float theme_shadow_offset_x;
    float theme_shadow_offset_y;
    int32_t theme_text_align;         /* PrezentTextAlign: 0=Left, 1=Center, 2=Right */
    int32_t theme_vertical_align;     /* PrezentVerticalAlign: 0=Top, 1=Middle, 2=Bottom */
    int32_t theme_font_weight;        /* 400=Regular, 600=SemiBold, 700=Bold */
    uint8_t theme_uppercase;
    uint8_t theme_draw_shadow;
    uint8_t reserved_theme[2];
    char theme_id[64];
    char theme_font_family[64];
    char theme_text_color[16];
    char theme_outline_color[16];
    char theme_shadow_color[16];
    char theme_scrim_color[16];
    char theme_background_color[16];
    char copyright_overlay_text[512];
    /* ABI v14: Foreground Media Mode & Per-Slide Auto-Advance */
    uint8_t media_is_foreground;       /* 0 = Looping background, 1 = Foreground play-once w/ audio */
    uint8_t media_end_action;          /* PrezentMediaEndAction: 0=Clear, 1=Hold, 2=NextSlide */
    uint8_t reserved_media[2];
    int32_t live_auto_advance_seconds; /* > 0 if active slide auto-advances on a Go-to-Next timer */
    /* ABI v16: Per-Slide Transitions & Bilingual Secondary Language Overlay */
    uint8_t transition_kind;           /* PrezentTransitionKind: 0=Cut,1=Dissolve,2=FadeBlack,3=SlideLeft,4=SlideRight,5=PushUp */
    uint8_t reserved_v16[3];
    float theme_secondary_font_size_ratio;
    char theme_secondary_text_color[16];
    char live_secondary_text[2048];
    char preview_secondary_text[2048];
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
/* A library opened for the first time: the starter content (props, macros, starter Bible verses) with
   an empty schedule, plus the public-domain hymnal. Does nothing on a library that already has starter
   content, so the apps call it on every launch. out_hymns_added may be NULL. */
PREZENT_API PrezentStatus prezent_seed_new_library(PrezentEngine* engine, int32_t* out_hymns_added);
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
    /* ABI v15: Live ATEM UDP session state */
    uint8_t connected;
    uint8_t reserved_atem;
    uint16_t session_id;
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

/* ---- ABI v13: Visual Theme & Slide Designer, Legal Copyright/CCLI Overlay, Song Arrangements & Inline Slide Edit ---- */

typedef enum PrezentTextAlign {
    PREZENT_TEXT_ALIGN_LEFT   = 0,
    PREZENT_TEXT_ALIGN_CENTER = 1,
    PREZENT_TEXT_ALIGN_RIGHT  = 2
} PrezentTextAlign;

typedef enum PrezentVerticalAlign {
    PREZENT_VALIGN_TOP    = 0,
    PREZENT_VALIGN_MIDDLE = 1,
    PREZENT_VALIGN_BOTTOM = 2
} PrezentVerticalAlign;

typedef enum PrezentCopyrightDisplayMode {
    PREZENT_COPYRIGHT_OFF            = 0,
    PREZENT_COPYRIGHT_FIRST_SLIDE    = 1,
    PREZENT_COPYRIGHT_LAST_SLIDE     = 2,
    PREZENT_COPYRIGHT_FIRST_AND_LAST = 3,
    PREZENT_COPYRIGHT_ALL_SLIDES     = 4
} PrezentCopyrightDisplayMode;

typedef struct PrezentThemeConfig {
    char id[64];
    char name[128];
    PrezentThemeLayoutStyle layout_style;
    PrezentTextAlign text_align;
    PrezentVerticalAlign vertical_align;
    int32_t font_weight;              /* 400 = Regular, 600 = SemiBold, 700 = Bold */
    float font_size_ratio;            /* e.g. 0.062 (6.2% of canvas height) */
    float line_spacing_ratio;         /* e.g. 1.28 */
    float box_x;                      /* Normalized 0..1 left edge */
    float box_y;                      /* Normalized 0..1 top edge */
    float box_w;                      /* Normalized 0..1 width */
    float box_h;                      /* Normalized 0..1 height */
    float outline_width;              /* Stroke outline width in 1080p-scaled px (0 = off) */
    float shadow_offset_x;            /* Drop-shadow X offset in 1080p-scaled px */
    float shadow_offset_y;            /* Drop-shadow Y offset in 1080p-scaled px */
    uint8_t transparent_bg;
    uint8_t draw_shadow;
    uint8_t uppercase;
    uint8_t reserved;
    char font_family[64];             /* e.g. "System Sans", "Georgia", "Avenir Next", "Helvetica Neue", "Segoe UI" */
    char text_color[16];              /* #RRGGBB or #RRGGBBAA */
    char outline_color[16];
    char shadow_color[16];
    char scrim_color[16];
    char background_color[16];
    char background_media_path[512];
    /* ABI v16: Bilingual Secondary Language Styling */
    float secondary_font_size_ratio;  /* Default 0.044 (4.4% of canvas height) */
    char secondary_text_color[16];    /* Default "#67E8F9" */
} PrezentThemeConfig;

typedef struct PrezentCopyrightConfig {
    PrezentCopyrightDisplayMode mode;
    float font_size_ratio;            /* Default 0.022 (2.2% of canvas height) */
    uint8_t show_title;
    uint8_t show_author;
    uint8_t show_copyright;
    uint8_t show_ccli;
    char ccli_license_number[32];
} PrezentCopyrightConfig;

typedef struct PrezentArrangementInfo {
    char id[64];
    char item_id[64];
    char name[128];
    int32_t effective_slide_count;
    uint8_t is_default;
    uint8_t reserved[3];
    char group_sequence_csv[1024];    /* Ordered comma-separated group labels, e.g. "Verse 1,Chorus,Verse 2,Chorus" */
} PrezentArrangementInfo;

typedef struct PrezentEffectiveSlideInfo {
    int32_t effective_index;          /* Index in the active arrangement (used for fire_slide_live / select_preview) */
    int32_t master_slide_index;       /* Master slide index (used when editing lyrics/labels/notes) */
    char group_label[64];
    char group_color[16];
    char text[2048];
    char notes[512];
    char background_media_path[512];
    /* ABI v16: Bilingual Secondary Text, Musician Chords & Per-Slide Transition */
    char secondary_text[2048];
    char chords_text[2048];
    uint8_t transition_kind;
    uint8_t has_transition_override;
    uint8_t reserved_v16[2];
    uint32_t transition_duration_ms;
} PrezentEffectiveSlideInfo;

/* Visual Theme CRUD, Assignment & Deterministic Preview */
PREZENT_API int32_t prezent_list_theme_configs(
    const PrezentEngine* engine,
    PrezentThemeConfig* out_themes,
    int32_t max_themes);

PREZENT_API PrezentStatus prezent_get_theme_config(
    const PrezentEngine* engine,
    const char* theme_id,
    PrezentThemeConfig* out_theme);

PREZENT_API PrezentStatus prezent_save_theme_config(
    PrezentEngine* engine,
    const PrezentThemeConfig* theme,
    char* out_theme_id,
    size_t out_id_cap);

PREZENT_API PrezentStatus prezent_delete_theme(
    PrezentEngine* engine,
    const char* theme_id);

PREZENT_API PrezentStatus prezent_apply_theme_to_item(
    PrezentEngine* engine,
    const char* item_id,
    const char* theme_id);

PREZENT_API PrezentStatus prezent_apply_theme_to_schedule(
    PrezentEngine* engine,
    const char* theme_id);

PREZENT_API PrezentStatus prezent_get_item_theme_id(
    const PrezentEngine* engine,
    const char* item_id,
    char* out_theme_id,
    size_t out_cap);

PREZENT_API PrezentStatus prezent_render_theme_preview_rgba(
    PrezentEngine* engine,
    const PrezentThemeConfig* theme,
    const char* sample_text,
    const char* copyright_text,
    uint32_t width,
    uint32_t height,
    uint8_t* out_rgba,
    size_t rgba_byte_cap);

/* Lists system font families available to the deterministic HarfBuzz/FreeType renderer (newline-delimited). */
PREZENT_API PrezentStatus prezent_list_available_fonts(
    const PrezentEngine* engine,
    char* out_fonts_newlines,
    size_t out_cap);

/* Legal Copyright / CCLI Footer Overlay Configuration */
PREZENT_API PrezentStatus prezent_get_copyright_config(
    const PrezentEngine* engine,
    PrezentCopyrightConfig* out_config);

PREZENT_API PrezentStatus prezent_set_copyright_config(
    PrezentEngine* engine,
    const PrezentCopyrightConfig* config);

/* Non-Destructive Song Arrangements & Effective Slide Resolution */
PREZENT_API int32_t prezent_list_item_arrangements(
    const PrezentEngine* engine,
    const char* item_id,
    PrezentArrangementInfo* out_arrangements,
    int32_t max_arrangements);

PREZENT_API PrezentStatus prezent_save_item_arrangement(
    PrezentEngine* engine,
    const char* item_id,
    const char* arrangement_id_or_empty,
    const char* name,
    const char* group_sequence_csv,
    bool set_as_default,
    char* out_arrangement_id,
    size_t out_id_cap);

PREZENT_API PrezentStatus prezent_delete_item_arrangement(
    PrezentEngine* engine,
    const char* arrangement_id);

/* Selects an arrangement for an item on the active schedule (empty string = Master slide order). */
PREZENT_API PrezentStatus prezent_set_active_item_arrangement(
    PrezentEngine* engine,
    const char* item_id,
    const char* arrangement_id_or_empty);

PREZENT_API PrezentStatus prezent_get_active_item_arrangement(
    const PrezentEngine* engine,
    const char* item_id,
    char* out_arrangement_id,
    size_t out_cap);

/* Lists the ordered playback slides for an item after applying its active arrangement. */
PREZENT_API int32_t prezent_list_effective_slides(
    const PrezentEngine* engine,
    const char* item_id,
    PrezentEffectiveSlideInfo* out_slides,
    int32_t max_slides);

/* Quick Inline Slide Editing (operates on master_slide_index so repeated sections update everywhere live!) */
PREZENT_API PrezentStatus prezent_update_slide_details(
    PrezentEngine* engine,
    const char* item_id,
    int32_t master_slide_index,
    const char* plain_text,
    const char* group_label,
    const char* group_color,
    const char* notes);

PREZENT_API PrezentStatus prezent_insert_slide(
    PrezentEngine* engine,
    const char* item_id,
    int32_t insert_at_master_index,
    const char* group_label,
    const char* group_color,
    const char* plain_text,
    const char* notes);

PREZENT_API PrezentStatus prezent_delete_slide(
    PrezentEngine* engine,
    const char* item_id,
    int32_t master_slide_index);

/* ---- ABI v14: Multi-Output Screen Assignments, Native HDMI Stage Display, Foreground Media & Auto-Advance ---- */

typedef enum PrezentMediaEndAction {
    PREZENT_MEDIA_END_CLEAR      = 0,
    PREZENT_MEDIA_END_HOLD       = 1,
    PREZENT_MEDIA_END_NEXT_SLIDE = 2
} PrezentMediaEndAction;

typedef enum PrezentMediaCommandKind {
    PREZENT_MEDIA_CMD_NONE        = 0,
    PREZENT_MEDIA_CMD_PLAY        = 1,
    PREZENT_MEDIA_CMD_PAUSE       = 2,
    PREZENT_MEDIA_CMD_TOGGLE      = 3,
    PREZENT_MEDIA_CMD_RESTART     = 4,
    PREZENT_MEDIA_CMD_SEEK        = 5,
    PREZENT_MEDIA_CMD_SET_MUTED   = 6,
    PREZENT_MEDIA_CMD_TOGGLE_MUTE = 7,
    PREZENT_MEDIA_CMD_SET_VOLUME  = 8,
    PREZENT_MEDIA_CMD_SET_LOOP    = 9
} PrezentMediaCommandKind;

typedef struct PrezentMediaCommand {
    uint64_t sequence;
    PrezentMediaCommandKind kind;
    uint8_t flag;
    uint8_t reserved[3];
    double value;
} PrezentMediaCommand;

typedef struct PrezentCoreMediaTelemetry {
    uint8_t has_media;
    uint8_t is_video;
    uint8_t is_playing;
    uint8_t is_foreground;
    uint8_t is_looping;
    uint8_t is_muted;
    uint8_t end_action;
    uint8_t reserved;
    double position_sec;
    double duration_sec;
    float volume;
    char media_path[512];
} PrezentCoreMediaTelemetry;

/* Sets active Layer 3 media with explicit Foreground (play-once w/ audio + end action) vs Background (looping) mode. */
PREZENT_API PrezentStatus prezent_set_active_media_ex(
    PrezentEngine* engine,
    const char* media_path,
    bool is_foreground,
    PrezentMediaEndAction end_action);

/* Persists a physical display_index assignment (-1 = unassigned/auto) for any logical screen ("screen_main", "screen_stage", "screen_livestream", "screen_lobby"). */
PREZENT_API PrezentStatus prezent_set_screen_display_assignment(
    PrezentEngine* engine,
    const char* screen_id,
    int32_t display_index);

PREZENT_API PrezentStatus prezent_get_screen_display_assignment(
    const PrezentEngine* engine,
    const char* screen_id,
    int32_t* out_display_index);

/* Renders the deterministic Native HDMI Stage Confidence Display (Current Slide, Next Slide, Countdown, Clock, Notes, Stage Message). */
PREZENT_API PrezentStatus prezent_render_stage_display_bitmap(
    PrezentEngine* engine,
    uint32_t width,
    uint32_t height,
    uint8_t* out_rgba,
    size_t rgba_byte_cap);

/* Per-slide Go-to-Next auto-advance timer (0 = off, 1..3600 = seconds; wraps on last slide for announcement loops). */
PREZENT_API PrezentStatus prezent_set_slide_auto_advance(
    PrezentEngine* engine,
    const char* item_id,
    int32_t master_slide_index,
    int32_t seconds);

PREZENT_API PrezentStatus prezent_get_slide_auto_advance(
    const PrezentEngine* engine,
    const char* item_id,
    int32_t master_slide_index,
    int32_t* out_seconds);

/* Bridge between LAN/REST Remote Media Controls and the active GPU Video Player. */
PREZENT_API PrezentStatus prezent_enqueue_media_command(
    PrezentEngine* engine,
    PrezentMediaCommandKind kind,
    double value,
    bool flag);

PREZENT_API PrezentStatus prezent_poll_media_command(
    PrezentEngine* engine,
    PrezentMediaCommand* out_command);

PREZENT_API PrezentStatus prezent_publish_media_telemetry(
    PrezentEngine* engine,
    const PrezentCoreMediaTelemetry* telemetry);

PREZENT_API PrezentStatus prezent_get_media_telemetry(
    const PrezentEngine* engine,
    PrezentCoreMediaTelemetry* out_telemetry);

/* ---- ABI v15 (Phase C / Tier 2): Live Preview Render, Real ATEM/DeckLink/NDI Audio, Multi-Bus Audio & Worship Pads, Live PCO & Service Intervals ---- */

/* Renders a full composited RGBA bitmap for either a Live logical screen (is_preview_deck=0)
 * or the Preview deck (is_preview_deck=1) using the deterministic theme + copyright renderer.
 * Powers pixel-identical Live & Preview monitors on Windows WinUI 3 and macOS. */
PREZENT_API PrezentStatus prezent_render_screen_preview_rgba(
    PrezentEngine* engine,
    const char* screen_id,
    bool is_preview_deck,
    uint32_t width,
    uint32_t height,
    uint8_t* out_rgba,
    size_t rgba_byte_cap);

/* Real Blackmagic ATEM UDP 3-way handshake (SYN -> Hello/SessionID -> ACK) & disconnect */
PREZENT_API PrezentStatus prezent_atem_connect(PrezentEngine* engine);
PREZENT_API PrezentStatus prezent_atem_disconnect(PrezentEngine* engine);

/* Submits interleaved 32-bit float PCM audio to the active NDI sender when NDI audio embedding is enabled. */
PREZENT_API PrezentStatus prezent_ndi_submit_audio_f32(
    PrezentEngine* engine,
    const float* interleaved_samples,
    int32_t sample_rate,
    int32_t channels,
    int32_t frames_per_channel);

/* Multi-Bus Audio Routing, A/V Sync Delay & Ambient Worship Pads */
typedef struct PrezentWorshipPadState {
    uint8_t active;
    uint8_t reserved[3];
    float volume;               /* 0.0 .. 1.0 */
    int32_t crossfade_ms;       /* default 2000 */
    char key_name[8];           /* "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" */
    char bus_id[64];            /* e.g. "bus_foh", "bus_stream" */
} PrezentWorshipPadState;

PREZENT_API PrezentStatus prezent_update_audio_bus(
    PrezentEngine* engine,
    const char* bus_id,
    int32_t channel_start,
    int32_t channel_count,
    float gain_db,
    bool muted);

PREZENT_API PrezentStatus prezent_set_audio_output_delay_ms(PrezentEngine* engine, int32_t delay_ms);
PREZENT_API int32_t prezent_get_audio_output_delay_ms(const PrezentEngine* engine);

/* Delay (0..500 ms) of the audio embedded in the NDI program feed. Separate from the room-speaker delay
 * above, which compensates projector/LED latency the stream's video does not have. Default 0. */
PREZENT_API PrezentStatus prezent_set_stream_audio_delay_ms(PrezentEngine* engine, int32_t delay_ms);
PREZENT_API int32_t prezent_get_stream_audio_delay_ms(const PrezentEngine* engine);

/* Per-screen picture delay (0..500 ms): holds that screen's output back, e.g. to wait for a slow sound
 * system or to match a fast lobby TV to a slower projector. The operator preview is never delayed.
 * Renderers apply it in whole display frames; the remainder is best taken up by the audio delay. */
PREZENT_API PrezentStatus prezent_set_screen_video_delay_ms(PrezentEngine* engine, const char* screen_id, int32_t delay_ms);
PREZENT_API int32_t prezent_get_screen_video_delay_ms(const PrezentEngine* engine, const char* screen_id);

PREZENT_API PrezentStatus prezent_set_audio_ndi_embed(PrezentEngine* engine, bool enabled);
PREZENT_API bool prezent_get_audio_ndi_embed(const PrezentEngine* engine);

PREZENT_API PrezentStatus prezent_start_worship_pad(
    PrezentEngine* engine,
    const char* key_name,
    float volume_0_to_1,
    int32_t crossfade_ms,
    const char* bus_id);

PREZENT_API PrezentStatus prezent_stop_worship_pad(PrezentEngine* engine, int32_t fade_ms);

PREZENT_API PrezentStatus prezent_get_worship_pad_state(
    const PrezentEngine* engine,
    PrezentWorshipPadState* out_state);

/* Real-time zero-allocation Worship Pad PCM synthesizer (interleaved float32 stereo, rendered identically on macOS & Windows). */
PREZENT_API PrezentStatus prezent_render_worship_pad_pcm(
    PrezentEngine* engine,
    float* out_interleaved_stereo,
    int32_t frames,
    int32_t sample_rate);

/* Live Planning Center Online (PCO) PKCE Generator, Loopback OAuth Listener & Service Type / Plan Parsers */
typedef struct PrezentPcoServiceType {
    char id[64];
    char name[128];
} PrezentPcoServiceType;

typedef struct PrezentPcoPlanSummary {
    char id[64];
    char service_type_id[64];
    char title[128];
    char dates[64];
    char sort_date[32];
} PrezentPcoPlanSummary;

PREZENT_API PrezentStatus prezent_pco_generate_pkce(
    char* out_verifier,
    size_t verifier_cap,
    char* out_challenge,
    size_t challenge_cap,
    char* out_state,
    size_t state_cap);

PREZENT_API PrezentStatus prezent_pco_start_oauth_listener(
    PrezentEngine* engine,
    const char* expected_state,
    uint16_t* out_bound_port);

PREZENT_API PrezentStatus prezent_pco_poll_oauth_code(
    PrezentEngine* engine,
    char* out_code,
    size_t code_cap,
    uint8_t* out_ready);

PREZENT_API PrezentStatus prezent_pco_stop_oauth_listener(PrezentEngine* engine);

PREZENT_API int32_t prezent_pco_parse_service_types_json(
    const char* json,
    size_t json_len,
    PrezentPcoServiceType* out_types,
    int32_t max_types);

PREZENT_API int32_t prezent_pco_parse_plans_json(
    const char* service_type_id,
    const char* json,
    size_t json_len,
    PrezentPcoPlanSummary* out_plans,
    int32_t max_plans);

/* Automated Wall-Clock Service Intervals Scheduler */
typedef struct PrezentServiceInterval {
    char id[64];
    char name[128];
    int32_t weekday;            /* -1 = Every day, 0 = Sunday .. 6 = Saturday */
    int32_t hour_24;            /* 0 .. 23 */
    int32_t minute;             /* 0 .. 59 */
    uint8_t enabled;
    uint8_t reserved[3];
    char action_kind[32];       /* "timer_start", "timer_reset", "macro", "worship_pad" */
    char target_id[64];         /* timer_id, macro_id, or musical key */
} PrezentServiceInterval;

PREZENT_API int32_t prezent_list_service_intervals(
    const PrezentEngine* engine,
    PrezentServiceInterval* out_intervals,
    int32_t max_intervals);

PREZENT_API PrezentStatus prezent_save_service_interval(
    PrezentEngine* engine,
    const PrezentServiceInterval* interval,
    char* out_id,
    size_t out_id_cap);

PREZENT_API PrezentStatus prezent_delete_service_interval(
    PrezentEngine* engine,
    const char* interval_id);

/* ---- ABI v16 (Phase D / Tier 3 & Tier 4): Bilingual, Watch Folders, Undo/Redo, Stage Layout Editor, Transitions, LAN Sync, Captions, Chords, Booth Lock & Pre-Flight ---- */

typedef enum PrezentTransitionKind {
    PREZENT_TRANSITION_CUT        = 0,
    PREZENT_TRANSITION_DISSOLVE   = 1,
    PREZENT_TRANSITION_FADE_BLACK = 2,
    PREZENT_TRANSITION_SLIDE_LEFT = 3,
    PREZENT_TRANSITION_SLIDE_RIGHT= 4,
    PREZENT_TRANSITION_PUSH_UP    = 5
} PrezentTransitionKind;

/* Tier 3.1 & 4.3: Bilingual Secondary Text + ChordPro Musician Chords & Transpose */
PREZENT_API PrezentStatus prezent_update_slide_bilingual_and_chords(
    PrezentEngine* engine,
    const char* item_id,
    int32_t master_slide_index,
    const char* secondary_text,
    const char* chords_text);

PREZENT_API PrezentStatus prezent_transpose_chordpro(
    const char* chordpro,
    int32_t semitones,
    bool nashville_mode,
    const char* song_key_or_empty,
    char* out_text,
    size_t out_cap);

/* Tier 3.2: Media Watch Folders & Smart Media Library */
typedef struct PrezentWatchFolderInfo {
    char id[64];
    char folder_path[512];
    char label[128];
    char default_tag[32];      /* "Motion", "Stills", "Announcements", "Videos" */
    uint8_t enabled;
    uint8_t reserved[3];
    int32_t item_count;
} PrezentWatchFolderInfo;

typedef struct PrezentMediaAssetInfo {
    char id[64];
    char file_path[512];
    char folder_id[64];
    char title[128];
    char media_kind[16];       /* "video", "image", "audio" */
    char tag[32];              /* "Motion", "Stills", "Announcements", "Videos" */
    int64_t file_size_bytes;
    int64_t mtime_sec;
} PrezentMediaAssetInfo;

PREZENT_API int32_t prezent_list_watch_folders(
    const PrezentEngine* engine,
    PrezentWatchFolderInfo* out_folders,
    int32_t max_folders);

PREZENT_API PrezentStatus prezent_add_watch_folder(
    PrezentEngine* engine,
    const char* folder_path,
    const char* label,
    const char* default_tag,
    char* out_id,
    size_t out_id_cap);

PREZENT_API PrezentStatus prezent_remove_watch_folder(
    PrezentEngine* engine,
    const char* folder_id);

PREZENT_API PrezentStatus prezent_scan_watch_folders(
    PrezentEngine* engine,
    int32_t* out_total_assets);

PREZENT_API int32_t prezent_list_media_assets(
    const PrezentEngine* engine,
    const char* tag_filter_or_empty,
    const char* query_or_empty,
    PrezentMediaAssetInfo* out_assets,
    int32_t max_assets);

PREZENT_API PrezentStatus prezent_set_media_asset_tag(
    PrezentEngine* engine,
    const char* asset_id,
    const char* tag);

/* Tier 3.3: Bounded 50-Step Undo / Redo Command Stack */
PREZENT_API bool prezent_can_undo(const PrezentEngine* engine);
PREZENT_API bool prezent_can_redo(const PrezentEngine* engine);

PREZENT_API PrezentStatus prezent_get_undo_label(
    const PrezentEngine* engine,
    char* out_label,
    size_t label_cap);

PREZENT_API PrezentStatus prezent_get_redo_label(
    const PrezentEngine* engine,
    char* out_label,
    size_t label_cap);

PREZENT_API PrezentStatus prezent_undo(
    PrezentEngine* engine,
    char* out_label,
    size_t label_cap);

PREZENT_API PrezentStatus prezent_redo(
    PrezentEngine* engine,
    char* out_label,
    size_t label_cap);

/* Tier 3.4: Custom Stage Display Layout Editor (drives both HDMI Stage Display & /stage web page) */
typedef struct PrezentStageWidgetRect {
    char widget_id[32];        /* "current_slide", "next_slide", "clock", "timer", "notes", "stage_message", "progress_bar" */
    uint8_t visible;
    uint8_t reserved[3];
    float x;                   /* Normalized 0..1 */
    float y;
    float w;
    float h;
    float font_scale;          /* 0.5 .. 2.5 (default 1.0) */
    char color[16];            /* Hex color e.g. "#F8FAFC" */
} PrezentStageWidgetRect;

typedef struct PrezentStageLayoutConfig {
    char id[64];
    char name[128];
    uint8_t is_active;
    uint8_t reserved[3];
    int32_t widget_count;
    PrezentStageWidgetRect widgets[8];
} PrezentStageLayoutConfig;

PREZENT_API PrezentStatus prezent_get_active_stage_layout(
    const PrezentEngine* engine,
    PrezentStageLayoutConfig* out_layout);

PREZENT_API PrezentStatus prezent_save_stage_layout(
    PrezentEngine* engine,
    const PrezentStageLayoutConfig* layout);

PREZENT_API PrezentStatus prezent_reset_stage_layout_default(PrezentEngine* engine);

/* Tier 3.5: Global & Per-Slide Transitions */
PREZENT_API PrezentStatus prezent_set_transition_kind(
    PrezentEngine* engine,
    PrezentTransitionKind kind);

PREZENT_API PrezentTransitionKind prezent_get_transition_kind(
    const PrezentEngine* engine);

PREZENT_API PrezentStatus prezent_set_slide_transition(
    PrezentEngine* engine,
    const char* item_id,
    int32_t master_slide_index,
    bool has_override,
    PrezentTransitionKind kind,
    uint32_t duration_ms);

/* Tier 4.1: Zero-Config LAN Multi-Machine Sync ("Network Link") */
typedef enum PrezentSyncRole {
    PREZENT_SYNC_OFF      = 0,
    PREZENT_SYNC_LEADER   = 1,
    PREZENT_SYNC_FOLLOWER = 2
} PrezentSyncRole;

typedef struct PrezentSyncConfig {
    int32_t role;              /* PrezentSyncRole */
    uint8_t mirror_live_cues;
    uint8_t sync_library_deltas;
    uint8_t reserved[2];
    char leader_url[256];      /* e.g. "http://192.168.1.25:48720" */
    char access_token[128];
    char last_status[256];
} PrezentSyncConfig;

typedef struct PrezentSyncDeltaResult {
    uint8_t ok;
    uint8_t reserved[3];
    int32_t items_merged;
    int32_t schedule_items_synced;
    char message[256];
} PrezentSyncDeltaResult;

PREZENT_API PrezentStatus prezent_sync_get_config(
    const PrezentEngine* engine,
    PrezentSyncConfig* out_config);

PREZENT_API PrezentStatus prezent_sync_set_config(
    PrezentEngine* engine,
    const PrezentSyncConfig* config);

PREZENT_API PrezentStatus prezent_sync_export_leader_state_json(
    const PrezentEngine* engine,
    char* out_json,
    size_t out_cap);

PREZENT_API PrezentStatus prezent_sync_apply_leader_state_json(
    PrezentEngine* engine,
    const char* json,
    size_t json_len);

PREZENT_API PrezentStatus prezent_sync_export_delta_json(
    const PrezentEngine* engine,
    const char* since_iso_or_empty,
    char* out_json,
    size_t out_cap);

PREZENT_API PrezentStatus prezent_sync_import_delta_json(
    PrezentEngine* engine,
    const char* json,
    size_t json_len,
    PrezentSyncDeltaResult* out_result);

/* Tier 4.4: Volunteer Booth Lock / Safe Operate Mode (SHA-256 salted PIN) */
PREZENT_API PrezentStatus prezent_set_booth_lock(
    PrezentEngine* engine,
    bool locked,
    const char* optional_pin_or_empty);

PREZENT_API PrezentStatus prezent_get_booth_lock_status(
    const PrezentEngine* engine,
    uint8_t* out_locked,
    uint8_t* out_has_pin);

PREZENT_API PrezentStatus prezent_unlock_booth(
    PrezentEngine* engine,
    const char* pin_or_empty);

/* Tier 4.5: 1-Click Sunday Pre-Flight Check */
typedef enum PrezentPreflightStatus {
    PREZENT_PREFLIGHT_PASS = 0,
    PREZENT_PREFLIGHT_WARN = 1,
    PREZENT_PREFLIGHT_FAIL = 2
} PrezentPreflightStatus;

typedef struct PrezentPreflightCheckItem {
    char id[64];
    char category[32];         /* "Library", "Schedule", "Media", "Licensing", "Timers", "Screens", "Network" */
    char title[128];
    char detail[256];
    PrezentPreflightStatus status;
    char action_hint[64];      /* e.g. "open_screens", "open_settings_general", "reset_timers", "fix_firewall" */
} PrezentPreflightCheckItem;

PREZENT_API int32_t prezent_run_preflight_check(
    const PrezentEngine* engine,
    PrezentPreflightCheckItem* out_checks,
    int32_t max_checks);

#ifdef __cplusplus
}
#endif

#endif /* PREZENT_C_H */
