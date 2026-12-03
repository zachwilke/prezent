#pragma once

#include "broadcast/decklink_engine.hpp"
#include "broadcast/ndi_dynamic.hpp"
#include "bundle/pztpkg.hpp"
#include "db/database.hpp"
#include "ecosystem/byok_bible.hpp"
#include "ecosystem/ccli_reporter.hpp"
#include "ecosystem/pco_sync.hpp"
#include "ecosystem/public_domain_hymnal.hpp"
#include "ecosystem/song_providers.hpp"
#include "ecosystem/web_lyric_extractor.hpp"
#include "importers/formats/ecosystem_importers.hpp"
#include "importers/propresenter/propresenter_importer.hpp"
#include "io/midi_engine.hpp"
#include "layout/text_layout.hpp"
#include "network/osc_dmx.hpp"
#include "network/stage_server.hpp"
#include "plugins/plugin_host.hpp"
#include "prezent/prezent_c.h"
#include "production/captions_i18n.hpp"
#include "production/edge_blend.hpp"
#include "scripture/bible_importer.hpp"
#include "scripture/scripture_search.hpp"

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace prezent::show {

struct RuntimeTimer {
    PrezentTimerState state = PREZENT_TIMER_STOPPED;
    int64_t accumulated_ms = 0;
    std::chrono::steady_clock::time_point started_at{};
};

class ShowEngine {
public:
    ShowEngine() = default;
    ~ShowEngine();

    bool initialize(const std::string& db_path);

    PrezentWorkspaceMode workspace_mode() const;
    PrezentStatus set_workspace_mode(PrezentWorkspaceMode mode);

    PrezentStatus seed_demo_data();
    int32_t schedule_item_count() const;
    std::optional<db::ScheduleEntry> schedule_item_at(int32_t index) const;
    PrezentStatus add_item_to_schedule(const std::string& item_id, int32_t insert_index);
    PrezentStatus reorder_schedule_item(int32_t from_index, int32_t to_index);
    PrezentStatus remove_schedule_item(int32_t index);

    std::vector<db::LibraryItemRecord> search_library_items(std::string_view query, int32_t max_items) const;
    std::optional<std::string> create_song_from_text(
        std::string_view title,
        std::string_view author,
        std::string_view raw_lyrics);
    PrezentStatus update_slide_text(const std::string& item_id, int32_t slide_index, std::string_view new_text);

    int32_t item_slide_count(const std::string& item_id) const;
    std::optional<db::SlideRecord> item_slide_at(const std::string& item_id, int32_t slide_index) const;

    PrezentStatus select_preview(const std::string& item_id, int32_t slide_index);
    PrezentStatus go_live_from_preview();
    PrezentStatus fire_slide_live(const std::string& item_id, int32_t slide_index);
    PrezentStatus set_active_media_background(std::string_view media_path);
    PrezentStatus set_announcement_text(std::string_view text);
    PrezentStatus set_mask_enabled(bool enabled);

    PrezentStatus clear_layers(uint32_t layer_mask);
    PrezentStatus set_blackout(bool enabled);
    PrezentStatus set_logo(bool enabled);

    // Phase 2: Multi-Screen, Looks & Themes
    std::vector<db::ScreenRecord> list_screens() const;
    std::vector<db::LookRecord> list_looks() const;
    PrezentStatus set_active_look(const std::string& look_id);
    std::vector<db::ThemeRecord> list_themes() const;
    PrezentStatus set_active_preview_screen(const std::string& screen_id);

    // Phase 2: Timers, Props & Messages
    std::vector<PrezentTimerSummary> list_timers() const;
    PrezentStatus timer_control(const std::string& timer_id, PrezentTimerState target_state);
    PrezentStatus timer_reset(const std::string& timer_id, int32_t new_duration_seconds);

    std::vector<db::PropRecord> list_props() const;
    PrezentStatus set_prop_active(const std::string& prop_id, bool active);
    std::optional<std::string> create_prop(const std::string& name, const std::string& text, const std::string& position);

    PrezentStatus fire_message(std::string_view text, int32_t auto_clear_seconds);
    PrezentStatus clear_message();

    // Phase 2: Stage Display & Embedded LAN Web Server
    PrezentStatus set_stage_message(std::string_view message);
    PrezentStageSnapshot stage_snapshot() const;
    PrezentStatus start_stage_server(uint16_t port, uint16_t* out_bound_port);
    PrezentStatus stop_stage_server();

    // Phase 3: Slide Navigation, Macros, Slide Actions, Audio Routing, Broadcast I/O & OpenAPI REST
    PrezentStatus next_slide();
    PrezentStatus previous_slide();

    std::vector<db::MacroRecord> list_macros() const;
    PrezentStatus trigger_macro(const std::string& macro_id);
    PrezentStatus attach_macro_to_slide(const std::string& item_id, int32_t slide_index, const std::string& macro_id);

    std::vector<db::AudioBusRecord> list_audio_buses() const;
    std::vector<db::AudioTrackRecord> list_audio_tracks() const;
    std::string active_audio_track_id() const;
    std::optional<std::string> add_audio_track(const db::AudioTrackRecord& track);
    PrezentStatus play_audio_track(const std::string& track_id);
    PrezentStatus stop_audio();

    PrezentBroadcastStatus broadcast_status();
    PrezentStatus set_ndi_enabled(bool enabled, std::string_view source_name);
    PrezentStatus submit_ndi_rgba_frame(const uint8_t* rgba, uint32_t width, uint32_t height);
    PrezentStatus set_live_video_input_enabled(bool enabled);

    network::HttpResponse dispatch_http_request(std::string_view method, std::string_view path);

    // Dynamic linked-text interpolation
    std::string resolve_linked_text(std::string_view input) const;

    // Scripture & Importers
    std::optional<db::ScriptureLookupResult> lookup_scripture(std::string_view bible_abbrev, std::string_view query) const;
    std::vector<db::ScriptureSearchHitRecord> search_scripture_keyword(std::string_view bible_abbrev, std::string_view keyword_query, int32_t max_hits) const;
    std::vector<scripture::ScriptureSuggestion> suggest_scripture(std::string_view bible_abbrev, std::string_view query, int32_t max_suggestions) const;
    std::optional<std::string> add_scripture_to_schedule(std::string_view bible_abbrev, std::string_view query, int32_t insert_index);
    scripture::BibleImportReport import_bible_file(const std::string& path, std::string_view abbrev_override, std::string_view name_override);
    importers::MigrationImportReport import_propresenter_workspace(const std::string& root_dir);
    importers::MigrationImportReport import_easyworship_workspace(const std::string& root_dir);

    // Phase 4: Ecosystem Formats, .pztpkg Bundles, CCLI Reporting, PCO Sync & BYOK Bible APIs
    importers::FormatImportReport import_format_file(const std::string& file_path);
    bundle::BundleReport export_pztpkg(const std::string& dest_path, bool include_media) const;
    bundle::BundleReport import_pztpkg(const std::string& src_path, const std::string& media_extract_dir);
    std::vector<db::CcliUsageRecord> list_ccli_usage() const;
    bool export_ccli_report(const std::string& dest_path, std::string_view format_csv_or_json) const;
    ecosystem::PcoSyncReport import_pco_plan_json(std::string_view pco_json);
    scripture::BibleImportReport ingest_byok_bible_json(
        std::string_view provider, std::string_view bible_abbrev, std::string_view response_json);

    // Phase 5: Multi-Projector Edge Blend/Warp, Program Recording/RTMP, Live Captions, RTL/i18n & C ABI Plugin Host
    PrezentScreenWarpConfig get_screen_warp(const std::string& screen_id) const;
    PrezentStatus set_screen_warp(const PrezentScreenWarpConfig& cfg);
    PrezentStatus reset_screen_warp(const std::string& screen_id);

    PrezentStatus start_program_recording(const std::string& output_mp4_path, uint32_t bitrate_kbps, bool use_hevc);
    PrezentStatus stop_program_recording();
    PrezentStatus set_rtmp_stream(bool enabled, const std::string& rtmp_url, uint32_t bitrate_kbps);
    PrezentStatus report_recorded_frame();

    PrezentStatus set_live_captions_enabled(bool enabled);
    PrezentStatus push_live_caption(std::string_view text, bool is_final);

    PrezentStatus set_locale(std::string_view locale_code);
    std::string translate_ui_key(std::string_view key) const;

    PrezentStatus load_plugin(const std::string& library_path);
    std::vector<plugins::LoadedPluginInfo> list_plugins() const;
    PrezentProductionStatus production_status() const;

    // SongSelect Drop-In: Smart Paste, Online Song Hits & Offline Public-Domain Hymnal
    importers::FormatImportReport import_smart_paste(std::string_view raw_text, bool add_to_schedule);
    std::optional<std::string> import_online_song_hit(const PrezentOnlineSongHit& hit, bool add_to_schedule);
    int32_t seed_public_domain_hymnal();

    // First-Class Bible Translation Registry (BSB, ESV, NIV, NLT, NASB, WEB, KJV + Custom Imports)
    std::vector<PrezentBibleTranslationSummary> list_bible_translations() const;
    scripture::BibleImportReport ingest_scripture_paste(
        std::string_view bible_abbrev, std::string_view reference_hint, std::string_view raw_text);

    // Web URL Lyric Extractor & Interactive Lyric Editor
    std::optional<std::string> save_edited_song(
        std::string_view title,
        std::string_view author,
        std::string_view copyright,
        std::string_view ccli_number,
        std::string_view source_origin,
        std::string_view lyrics_text,
        int32_t max_lines_per_slide,
        bool add_to_schedule);

    bool has_deterministic_text_engine() const;
    layout::RenderedBitmap render_slide_bitmap(std::string_view main_text, std::string_view reference_footer, uint32_t width, uint32_t height);
    layout::RenderedBitmap render_styled_overlay_bitmap(const PrezentRenderSnapshot& snap, uint32_t width, uint32_t height);

    // ProPresenter-Compatible MIDI Engine & Blackmagic Design DeckLink / ATEM (ABI v10)
    io::MidiEngine& midi_engine() { return midi_engine_; }
    const io::MidiEngine& midi_engine() const { return midi_engine_; }
    broadcast::DeckLinkEngine& decklink_engine() { return decklink_engine_; }
    const broadcast::DeckLinkEngine& decklink_engine() const { return decklink_engine_; }
    void handle_midi_action(const io::MidiActionCommand& cmd);

    PrezentRenderSnapshot render_snapshot() const;
    PrezentRenderSnapshot render_snapshot_for_screen(std::string_view screen_id) const;
    void set_transition_duration_ms(uint32_t duration_ms);
    uint32_t transition_duration_ms() const;

private:
    void persist_journal_locked();
    void execute_macro_locked(const std::string& macro_id);
    void fire_slide_actions_locked(const std::string& item_id, int32_t slide_index);
    PrezentRenderSnapshot build_snapshot_locked(std::string_view screen_id) const;
    std::string resolve_linked_text_locked(std::string_view input) const;
    std::string format_timer_locked(const db::TimerRecord& rec, int32_t& out_current_sec, bool& out_overrun, PrezentTimerState& out_state) const;
    std::string active_look_id_locked() const;

    mutable std::mutex mu_;
    db::Database db_;
    db::JournalState state_;
    layout::DeterministicTextRenderer text_renderer_;
    network::StageServer stage_server_;
    broadcast::NdiDynamicBridge ndi_bridge_;
    broadcast::DeckLinkEngine decklink_engine_;
    io::MidiEngine midi_engine_;
    plugins::PluginHost plugin_host_;
    production::LiveCaptionBuffer caption_buffer_;

    // Phase 5 Production state
    bool is_recording_ = false;
    bool is_streaming_rtmp_ = false;
    bool live_captions_enabled_ = false;
    uint64_t recorded_frames_ = 0;
    uint32_t video_bitrate_kbps_ = 8000;
    bool use_hevc_ = false;
    std::string active_locale_ = "en";
    std::string recording_path_;
    std::string rtmp_url_;

    std::string active_preview_screen_id_ = "screen_main";
    uint32_t transition_duration_ms_ = 220;
    std::string announcement_text_;
    std::string active_message_text_;
    std::chrono::steady_clock::time_point message_expires_at_{};
    bool has_message_expiry_ = false;
    bool mask_enabled_ = false;
    bool live_video_input_enabled_ = false;
    std::string active_audio_track_id_;
    std::string active_audio_path_;
    std::string active_audio_bus_id_;
    int32_t active_audio_channel_start_ = 1;
    std::string stage_message_;
    std::unordered_map<std::string, RuntimeTimer> runtime_timers_;
    mutable std::unordered_map<std::string, PrezentScreenWarpConfig> warp_cache_;

    uint64_t revision_ = 1;
    uint64_t media_revision_ = 1;
};

} // namespace prezent::show
