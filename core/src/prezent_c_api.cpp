#include "prezent/prezent_c.h"

#include "importers/common/rtf_parser.hpp"
#include "importers/propresenter/propresenter_importer.hpp"
#include "scripture/reference_parser.hpp"
#include "show/show_engine.hpp"

#include <algorithm>
#include <cstring>
#include <memory>

struct PrezentEngine {
    std::unique_ptr<prezent::show::ShowEngine> impl;
};

namespace {

void write_cstr(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

void fill_scan(const prezent::importers::MigrationScanSummary& src, PrezentMigrationScan* out) {
    if (!out) return;
    *out = PrezentMigrationScan{};
    out->found = src.found ? 1 : 0;
    out->presentations_count = src.song_or_presentation_count;
    out->libraries_count = src.library_count;
    out->playlists_count = src.playlist_or_schedule_count;
    out->themes_count = src.theme_count;
    out->props_count = src.prop_count;
    out->stage_layouts_count = src.stage_layout_count;
    out->media_count = src.media_count;
    write_cstr(out->source_kind, sizeof(out->source_kind), src.source_kind);
    write_cstr(out->summary, sizeof(out->summary), src.summary_note);
}

void fill_import(const prezent::importers::MigrationImportReport& src, PrezentMigrationResult* out) {
    if (!out) return;
    *out = PrezentMigrationResult{};
    out->ok = src.ok ? 1 : 0;
    out->items_imported = src.items_imported;
    out->slides_imported = src.slides_imported;
    out->themes_imported = src.themes_imported;
    out->props_imported = src.props_imported;
    out->stage_layouts_imported = src.stage_layouts_imported;
    out->warnings_count = src.warnings_count;
    write_cstr(out->source_kind, sizeof(out->source_kind), src.source_kind);
    if (!src.error_message.empty()) {
        write_cstr(out->message, sizeof(out->message), src.error_message);
    } else {
        const std::string msg = "Imported " + std::to_string(src.items_imported) + " items, " +
                                std::to_string(src.themes_imported) + " themes, " +
                                std::to_string(src.props_imported) + " props, " +
                                std::to_string(src.stage_layouts_imported) + " stage layouts (" +
                                std::to_string(src.warnings_count) + " warnings).";
        write_cstr(out->message, sizeof(out->message), msg);
    }
}

} // namespace

extern "C" {

uint32_t prezent_abi_version(void) { return PREZENT_ABI_VERSION; }
const char* prezent_version_string(void) { return "1.3.0-web-lyric-editor"; }

PrezentEngine* prezent_engine_create(const char* db_path) {
    auto engine = std::make_unique<PrezentEngine>();
    engine->impl = std::make_unique<prezent::show::ShowEngine>();
    if (!engine->impl->initialize(db_path ? std::string(db_path) : std::string{})) return nullptr;
    return engine.release();
}

void prezent_engine_destroy(PrezentEngine* engine) { delete engine; }

PrezentWorkspaceMode prezent_get_workspace_mode(const PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_WORKSPACE_STUDIO;
    return engine->impl->workspace_mode();
}

PrezentStatus prezent_set_workspace_mode(PrezentEngine* engine, PrezentWorkspaceMode mode) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_workspace_mode(mode);
}

PrezentStatus prezent_seed_demo_data(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->seed_demo_data();
}

int32_t prezent_get_schedule_item_count(const PrezentEngine* engine) {
    if (!engine || !engine->impl) return 0;
    return engine->impl->schedule_item_count();
}

PrezentStatus prezent_get_schedule_item_summary(
    const PrezentEngine* engine, int32_t index,
    char* out_item_id, size_t item_id_cap,
    char* out_title, size_t title_cap,
    char* out_kind, size_t kind_cap) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    auto entry = engine->impl->schedule_item_at(index);
    if (!entry) return PREZENT_ERR_NOT_FOUND;
    write_cstr(out_item_id, item_id_cap, entry->item_id);
    write_cstr(out_title, title_cap, entry->display_title);
    write_cstr(out_kind, kind_cap, entry->entry_kind);
    return PREZENT_OK;
}

PrezentStatus prezent_add_item_to_schedule(PrezentEngine* engine, const char* item_id, int32_t insert_index) {
    if (!engine || !engine->impl || !item_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->add_item_to_schedule(item_id, insert_index);
}

PrezentStatus prezent_reorder_schedule_item(PrezentEngine* engine, int32_t from_index, int32_t to_index) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->reorder_schedule_item(from_index, to_index);
}

PrezentStatus prezent_remove_schedule_item(PrezentEngine* engine, int32_t index) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->remove_schedule_item(index);
}

int32_t prezent_search_library_items(const PrezentEngine* engine, const char* query, PrezentLibraryItemSummary* out_items, int32_t max_items) {
    if (!engine || !engine->impl || !out_items || max_items <= 0) return 0;
    auto rows = engine->impl->search_library_items(query ? query : "", max_items);
    const int32_t n = std::min(static_cast<int32_t>(rows.size()), max_items);
    for (int32_t i = 0; i < n; ++i) {
        out_items[i] = PrezentLibraryItemSummary{};
        write_cstr(out_items[i].item_id, sizeof(out_items[i].item_id), rows[static_cast<size_t>(i)].item_id);
        write_cstr(out_items[i].library_name, sizeof(out_items[i].library_name), rows[static_cast<size_t>(i)].library_name);
        write_cstr(out_items[i].kind, sizeof(out_items[i].kind), rows[static_cast<size_t>(i)].kind);
        write_cstr(out_items[i].title, sizeof(out_items[i].title), rows[static_cast<size_t>(i)].title);
        write_cstr(out_items[i].author, sizeof(out_items[i].author), rows[static_cast<size_t>(i)].author);
        write_cstr(out_items[i].ccli_number, sizeof(out_items[i].ccli_number), rows[static_cast<size_t>(i)].ccli_number);
        write_cstr(out_items[i].source_origin, sizeof(out_items[i].source_origin), rows[static_cast<size_t>(i)].source_origin);
    }
    return n;
}

PrezentStatus prezent_create_song_from_text(
    PrezentEngine* engine, const char* title, const char* author,
    const char* raw_lyrics_or_chordpro, char* out_item_id, size_t out_id_cap) {
    if (!engine || !engine->impl || !raw_lyrics_or_chordpro) return PREZENT_ERR_INVALID_ARG;
    auto id = engine->impl->create_song_from_text(title ? title : "", author ? author : "", raw_lyrics_or_chordpro);
    if (!id) return PREZENT_ERR_PARSE;
    write_cstr(out_item_id, out_id_cap, *id);
    return PREZENT_OK;
}

PrezentStatus prezent_update_slide_text(PrezentEngine* engine, const char* item_id, int32_t slide_index, const char* new_plain_text) {
    if (!engine || !engine->impl || !item_id || !new_plain_text) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->update_slide_text(item_id, slide_index, new_plain_text);
}

int32_t prezent_get_item_slide_count(const PrezentEngine* engine, const char* item_id) {
    if (!engine || !engine->impl || !item_id) return 0;
    return engine->impl->item_slide_count(item_id);
}

PrezentStatus prezent_get_item_slide_summary(
    const PrezentEngine* engine, const char* item_id, int32_t slide_index,
    char* out_group_label, size_t group_label_cap,
    char* out_group_color, size_t group_color_cap,
    char* out_text, size_t text_cap) {
    if (!engine || !engine->impl || !item_id) return PREZENT_ERR_INVALID_ARG;
    auto slide = engine->impl->item_slide_at(item_id, slide_index);
    if (!slide) return PREZENT_ERR_NOT_FOUND;
    write_cstr(out_group_label, group_label_cap, slide->group_label);
    write_cstr(out_group_color, group_color_cap, slide->group_color);
    write_cstr(out_text, text_cap, slide->plain_text);
    return PREZENT_OK;
}

PrezentStatus prezent_select_preview(PrezentEngine* engine, const char* item_id, int32_t slide_index) {
    if (!engine || !engine->impl || !item_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->select_preview(item_id, slide_index);
}

PrezentStatus prezent_go_live_from_preview(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->go_live_from_preview();
}

PrezentStatus prezent_fire_slide_live(PrezentEngine* engine, const char* item_id, int32_t slide_index) {
    if (!engine || !engine->impl || !item_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->fire_slide_live(item_id, slide_index);
}

PrezentStatus prezent_set_active_media_background(PrezentEngine* engine, const char* media_path) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_active_media_background(media_path ? media_path : "");
}

PrezentStatus prezent_set_announcement_text(PrezentEngine* engine, const char* announcement_text) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_announcement_text(announcement_text ? announcement_text : "");
}

PrezentStatus prezent_set_mask_enabled(PrezentEngine* engine, bool enabled) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_mask_enabled(enabled);
}

PrezentStatus prezent_clear_layers(PrezentEngine* engine, uint32_t layer_mask) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->clear_layers(layer_mask);
}

PrezentStatus prezent_set_blackout(PrezentEngine* engine, bool enabled) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_blackout(enabled);
}

PrezentStatus prezent_set_logo(PrezentEngine* engine, bool enabled) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_logo(enabled);
}

int32_t prezent_list_screens(const PrezentEngine* engine, PrezentScreenSummary* out_screens, int32_t max_screens) {
    if (!engine || !engine->impl || !out_screens || max_screens <= 0) return 0;
    auto list = engine->impl->list_screens();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_screens);
    for (int32_t i = 0; i < n; ++i) {
        out_screens[i] = PrezentScreenSummary{};
        write_cstr(out_screens[i].id, sizeof(out_screens[i].id), list[static_cast<size_t>(i)].id);
        write_cstr(out_screens[i].name, sizeof(out_screens[i].name), list[static_cast<size_t>(i)].name);
        write_cstr(out_screens[i].role, sizeof(out_screens[i].role), list[static_cast<size_t>(i)].role);
        out_screens[i].display_index = list[static_cast<size_t>(i)].display_index;
        out_screens[i].width = list[static_cast<size_t>(i)].width;
        out_screens[i].height = list[static_cast<size_t>(i)].height;
    }
    return n;
}

int32_t prezent_list_looks(const PrezentEngine* engine, PrezentLookSummary* out_looks, int32_t max_looks) {
    if (!engine || !engine->impl || !out_looks || max_looks <= 0) return 0;
    auto list = engine->impl->list_looks();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_looks);
    for (int32_t i = 0; i < n; ++i) {
        out_looks[i] = PrezentLookSummary{};
        write_cstr(out_looks[i].id, sizeof(out_looks[i].id), list[static_cast<size_t>(i)].id);
        write_cstr(out_looks[i].name, sizeof(out_looks[i].name), list[static_cast<size_t>(i)].name);
        out_looks[i].is_active = list[static_cast<size_t>(i)].is_active ? 1 : 0;
    }
    return n;
}

PrezentStatus prezent_set_active_look(PrezentEngine* engine, const char* look_id) {
    if (!engine || !engine->impl || !look_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_active_look(look_id);
}

int32_t prezent_list_themes(const PrezentEngine* engine, PrezentThemeSummary* out_themes, int32_t max_themes) {
    if (!engine || !engine->impl || !out_themes || max_themes <= 0) return 0;
    auto list = engine->impl->list_themes();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_themes);
    for (int32_t i = 0; i < n; ++i) {
        out_themes[i] = PrezentThemeSummary{};
        write_cstr(out_themes[i].id, sizeof(out_themes[i].id), list[static_cast<size_t>(i)].id);
        write_cstr(out_themes[i].name, sizeof(out_themes[i].name), list[static_cast<size_t>(i)].name);
        out_themes[i].layout_style = list[static_cast<size_t>(i)].layout_style;
        out_themes[i].font_size_ratio = list[static_cast<size_t>(i)].font_size_ratio;
        out_themes[i].transparent_bg = list[static_cast<size_t>(i)].transparent_bg ? 1 : 0;
        out_themes[i].draw_shadow = list[static_cast<size_t>(i)].draw_shadow ? 1 : 0;
        write_cstr(out_themes[i].text_color, sizeof(out_themes[i].text_color), list[static_cast<size_t>(i)].text_color);
        write_cstr(out_themes[i].scrim_color, sizeof(out_themes[i].scrim_color), list[static_cast<size_t>(i)].scrim_color);
    }
    return n;
}

PrezentStatus prezent_set_active_preview_screen(PrezentEngine* engine, const char* screen_id) {
    if (!engine || !engine->impl || !screen_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_active_preview_screen(screen_id);
}

int32_t prezent_list_timers(const PrezentEngine* engine, PrezentTimerSummary* out_timers, int32_t max_timers) {
    if (!engine || !engine->impl || !out_timers || max_timers <= 0) return 0;
    auto list = engine->impl->list_timers();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_timers);
    for (int32_t i = 0; i < n; ++i) out_timers[i] = list[static_cast<size_t>(i)];
    return n;
}

PrezentStatus prezent_timer_control(PrezentEngine* engine, const char* timer_id, PrezentTimerState target_state) {
    if (!engine || !engine->impl || !timer_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->timer_control(timer_id, target_state);
}

PrezentStatus prezent_timer_reset(PrezentEngine* engine, const char* timer_id, int32_t new_duration_seconds) {
    if (!engine || !engine->impl || !timer_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->timer_reset(timer_id, new_duration_seconds);
}

int32_t prezent_list_props(const PrezentEngine* engine, PrezentPropSummary* out_props, int32_t max_props) {
    if (!engine || !engine->impl || !out_props || max_props <= 0) return 0;
    auto list = engine->impl->list_props();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_props);
    for (int32_t i = 0; i < n; ++i) {
        out_props[i] = PrezentPropSummary{};
        write_cstr(out_props[i].id, sizeof(out_props[i].id), list[static_cast<size_t>(i)].id);
        write_cstr(out_props[i].name, sizeof(out_props[i].name), list[static_cast<size_t>(i)].name);
        write_cstr(out_props[i].text_content, sizeof(out_props[i].text_content), list[static_cast<size_t>(i)].text_content);
        write_cstr(out_props[i].position, sizeof(out_props[i].position), list[static_cast<size_t>(i)].position);
        out_props[i].is_active = list[static_cast<size_t>(i)].is_active ? 1 : 0;
    }
    return n;
}

PrezentStatus prezent_set_prop_active(PrezentEngine* engine, const char* prop_id, bool active) {
    if (!engine || !engine->impl || !prop_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_prop_active(prop_id, active);
}

PrezentStatus prezent_create_prop(PrezentEngine* engine, const char* name, const char* text_content, const char* position, char* out_id, size_t out_cap) {
    if (!engine || !engine->impl || !name) return PREZENT_ERR_INVALID_ARG;
    auto id = engine->impl->create_prop(name, text_content ? text_content : "", position ? position : "bottom_left");
    if (!id) return PREZENT_ERR_DB;
    write_cstr(out_id, out_cap, *id);
    return PREZENT_OK;
}

PrezentStatus prezent_fire_message(PrezentEngine* engine, const char* message_text, int32_t auto_clear_seconds) {
    if (!engine || !engine->impl || !message_text) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->fire_message(message_text, auto_clear_seconds);
}

PrezentStatus prezent_clear_message(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->clear_message();
}

PrezentStatus prezent_set_stage_message(PrezentEngine* engine, const char* stage_message) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_stage_message(stage_message ? stage_message : "");
}

PrezentStatus prezent_get_stage_snapshot(const PrezentEngine* engine, PrezentStageSnapshot* out_stage) {
    if (!engine || !engine->impl || !out_stage) return PREZENT_ERR_INVALID_ARG;
    *out_stage = engine->impl->stage_snapshot();
    return PREZENT_OK;
}

PrezentStatus prezent_start_stage_server(PrezentEngine* engine, uint16_t port, uint16_t* out_bound_port) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->start_stage_server(port, out_bound_port);
}

PrezentStatus prezent_stop_stage_server(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->stop_stage_server();
}

PrezentStatus prezent_next_slide(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->next_slide();
}

PrezentStatus prezent_previous_slide(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->previous_slide();
}

int32_t prezent_list_macros(const PrezentEngine* engine, PrezentMacroSummary* out_macros, int32_t max_macros) {
    if (!engine || !engine->impl || !out_macros || max_macros <= 0) return 0;
    auto list = engine->impl->list_macros();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_macros);
    for (int32_t i = 0; i < n; ++i) {
        out_macros[i] = PrezentMacroSummary{};
        write_cstr(out_macros[i].id, sizeof(out_macros[i].id), list[static_cast<size_t>(i)].id);
        write_cstr(out_macros[i].name, sizeof(out_macros[i].name), list[static_cast<size_t>(i)].name);
        write_cstr(out_macros[i].color, sizeof(out_macros[i].color), list[static_cast<size_t>(i)].color);
        out_macros[i].action_count = static_cast<int32_t>(list[static_cast<size_t>(i)].actions.size());
    }
    return n;
}

PrezentStatus prezent_trigger_macro(PrezentEngine* engine, const char* macro_id) {
    if (!engine || !engine->impl || !macro_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->trigger_macro(macro_id);
}

PrezentStatus prezent_attach_macro_to_slide(PrezentEngine* engine, const char* item_id, int32_t slide_index, const char* macro_id) {
    if (!engine || !engine->impl || !item_id || !macro_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->attach_macro_to_slide(item_id, slide_index, macro_id);
}

int32_t prezent_list_audio_buses(const PrezentEngine* engine, PrezentAudioBusSummary* out_buses, int32_t max_buses) {
    if (!engine || !engine->impl || !out_buses || max_buses <= 0) return 0;
    auto list = engine->impl->list_audio_buses();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_buses);
    for (int32_t i = 0; i < n; ++i) {
        out_buses[i] = PrezentAudioBusSummary{};
        write_cstr(out_buses[i].id, sizeof(out_buses[i].id), list[static_cast<size_t>(i)].id);
        write_cstr(out_buses[i].name, sizeof(out_buses[i].name), list[static_cast<size_t>(i)].name);
        out_buses[i].channel_start = list[static_cast<size_t>(i)].channel_start;
        out_buses[i].channel_count = list[static_cast<size_t>(i)].channel_count;
        out_buses[i].gain_db = list[static_cast<size_t>(i)].gain_db;
        out_buses[i].muted = list[static_cast<size_t>(i)].muted ? 1 : 0;
    }
    return n;
}

int32_t prezent_list_audio_tracks(const PrezentEngine* engine, PrezentAudioTrackSummary* out_tracks, int32_t max_tracks) {
    if (!engine || !engine->impl || !out_tracks || max_tracks <= 0) return 0;
    auto list = engine->impl->list_audio_tracks();
    const std::string playing = engine->impl->active_audio_track_id();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_tracks);
    for (int32_t i = 0; i < n; ++i) {
        out_tracks[i] = PrezentAudioTrackSummary{};
        const auto& t = list[static_cast<size_t>(i)];
        write_cstr(out_tracks[i].id, sizeof(out_tracks[i].id), t.id);
        write_cstr(out_tracks[i].playlist_name, sizeof(out_tracks[i].playlist_name), t.playlist_name);
        write_cstr(out_tracks[i].title, sizeof(out_tracks[i].title), t.title);
        write_cstr(out_tracks[i].file_path, sizeof(out_tracks[i].file_path), t.file_path);
        write_cstr(out_tracks[i].bus_id, sizeof(out_tracks[i].bus_id), t.bus_id);
        out_tracks[i].fade_ms = t.fade_ms;
        out_tracks[i].loop_enabled = t.loop_enabled ? 1 : 0;
        out_tracks[i].is_playing = (!playing.empty() && playing == t.id) ? 1 : 0;
    }
    return n;
}

PrezentStatus prezent_add_audio_track(
    PrezentEngine* engine, const char* title, const char* file_path,
    const char* bus_id, bool loop_enabled, char* out_track_id, size_t out_cap) {
    if (!engine || !engine->impl || !title || !file_path) return PREZENT_ERR_INVALID_ARG;
    prezent::db::AudioTrackRecord rec;
    rec.title = title;
    rec.file_path = file_path;
    rec.bus_id = bus_id ? bus_id : "bus_foh";
    rec.loop_enabled = loop_enabled;
    auto id = engine->impl->add_audio_track(rec);
    if (!id) return PREZENT_ERR_DB;
    write_cstr(out_track_id, out_cap, *id);
    return PREZENT_OK;
}

PrezentStatus prezent_play_audio_track(PrezentEngine* engine, const char* track_id) {
    if (!engine || !engine->impl || !track_id) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->play_audio_track(track_id);
}

PrezentStatus prezent_stop_audio(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->stop_audio();
}

PrezentStatus prezent_get_broadcast_status(PrezentEngine* engine, PrezentBroadcastStatus* out_status) {
    if (!engine || !engine->impl || !out_status) return PREZENT_ERR_INVALID_ARG;
    *out_status = engine->impl->broadcast_status();
    return PREZENT_OK;
}

PrezentStatus prezent_set_ndi_enabled(PrezentEngine* engine, bool enabled, const char* source_name) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_ndi_enabled(enabled, source_name ? source_name : "Prezent Output");
}

PrezentStatus prezent_submit_ndi_rgba_frame(PrezentEngine* engine, const uint8_t* rgba, uint32_t width, uint32_t height) {
    if (!engine || !engine->impl || !rgba || width == 0 || height == 0) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->submit_ndi_rgba_frame(rgba, width, height);
}

PrezentStatus prezent_set_live_video_input_enabled(PrezentEngine* engine, bool enabled) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_live_video_input_enabled(enabled);
}

PrezentStatus prezent_send_osc_int(const char* ipv4_host, uint16_t port, const char* address, int32_t value) {
    if (!ipv4_host || !address) return PREZENT_ERR_INVALID_ARG;
    auto pkt = prezent::network::encode_osc_packet(address, value);
    return prezent::network::send_udp_datagram(ipv4_host, port, pkt) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_send_artnet_dmx_channel(const char* ipv4_host, uint16_t universe, uint16_t channel_1_based, uint8_t value) {
    if (!ipv4_host || channel_1_based < 1 || channel_1_based > 512) return PREZENT_ERR_INVALID_ARG;
    std::array<uint8_t, 512> dmx{};
    dmx[static_cast<size_t>(channel_1_based - 1)] = value;
    auto pkt = prezent::network::encode_artnet_dmx_packet(universe, 1, dmx);
    return prezent::network::send_udp_datagram(ipv4_host, 6454, pkt) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_dispatch_http_request(
    PrezentEngine* engine, const char* method, const char* path,
    int32_t* out_http_status, char* out_body, size_t body_cap) {
    if (!engine || !engine->impl || !method || !path) return PREZENT_ERR_INVALID_ARG;
    auto res = engine->impl->dispatch_http_request(method, path);
    if (out_http_status) *out_http_status = res.status_code;
    write_cstr(out_body, body_cap, res.body);
    return PREZENT_OK;
}

PrezentStatus prezent_resolve_linked_text(const PrezentEngine* engine, const char* input_template, char* out_resolved, size_t out_cap) {
    if (!engine || !engine->impl || !input_template || !out_resolved || out_cap == 0) return PREZENT_ERR_INVALID_ARG;
    write_cstr(out_resolved, out_cap, engine->impl->resolve_linked_text(input_template));
    return PREZENT_OK;
}

PrezentStatus prezent_get_render_snapshot(const PrezentEngine* engine, PrezentRenderSnapshot* out_snapshot) {
    if (!engine || !engine->impl || !out_snapshot) return PREZENT_ERR_INVALID_ARG;
    *out_snapshot = engine->impl->render_snapshot();
    return PREZENT_OK;
}

PrezentStatus prezent_get_screen_render_snapshot(const PrezentEngine* engine, const char* screen_id, PrezentRenderSnapshot* out_snapshot) {
    if (!engine || !engine->impl || !out_snapshot) return PREZENT_ERR_INVALID_ARG;
    *out_snapshot = engine->impl->render_snapshot_for_screen(screen_id ? screen_id : "");
    return PREZENT_OK;
}

bool prezent_has_deterministic_text_engine(const PrezentEngine* engine) {
    if (!engine || !engine->impl) return false;
    return engine->impl->has_deterministic_text_engine();
}

PrezentStatus prezent_render_slide_bitmap(
    PrezentEngine* engine, const char* main_text, const char* reference_footer,
    uint32_t width, uint32_t height, uint8_t* out_rgba, size_t rgba_byte_cap,
    int32_t* out_lines_laid_out, float* out_final_font_size) {
    if (!engine || !engine->impl || !out_rgba || width == 0 || height == 0) return PREZENT_ERR_INVALID_ARG;
    const size_t required = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    if (rgba_byte_cap < required) return PREZENT_ERR_INVALID_ARG;
    auto bmp = engine->impl->render_slide_bitmap(main_text ? main_text : "", reference_footer ? reference_footer : "", width, height);
    if (bmp.rgba.size() != required) return PREZENT_ERR_IO;
    std::memcpy(out_rgba, bmp.rgba.data(), required);
    if (out_lines_laid_out) *out_lines_laid_out = bmp.lines_laid_out;
    if (out_final_font_size) *out_final_font_size = bmp.final_font_size;
    return PREZENT_OK;
}

PrezentStatus prezent_render_styled_overlay_bitmap(
    PrezentEngine* engine, const PrezentRenderSnapshot* snapshot,
    uint32_t width, uint32_t height, uint8_t* out_rgba, size_t rgba_byte_cap) {
    if (!engine || !engine->impl || !snapshot || !out_rgba || width == 0 || height == 0) return PREZENT_ERR_INVALID_ARG;
    const size_t required = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    if (rgba_byte_cap < required) return PREZENT_ERR_INVALID_ARG;
    auto bmp = engine->impl->render_styled_overlay_bitmap(*snapshot, width, height);
    if (bmp.rgba.size() != required) return PREZENT_ERR_IO;
    std::memcpy(out_rgba, bmp.rgba.data(), required);
    return PREZENT_OK;
}

PrezentStatus prezent_parse_scripture_ref(const char* query, PrezentScriptureRef* out_ref) {
    if (!query || !out_ref) return PREZENT_ERR_INVALID_ARG;
    auto parsed = prezent::scripture::parse_reference(query);
    if (!parsed) return PREZENT_ERR_PARSE;
    out_ref->book_num = parsed->book_num;
    out_ref->chapter = parsed->chapter;
    out_ref->verse_start = parsed->verse_start;
    out_ref->verse_end = parsed->verse_end;
    write_cstr(out_ref->canonical_name, sizeof(out_ref->canonical_name), parsed->canonical_book);
    return PREZENT_OK;
}

PrezentStatus prezent_lookup_scripture_text(
    const PrezentEngine* engine, const char* bible_abbrev, const char* query,
    char* out_reference, size_t ref_cap, char* out_text, size_t text_cap) {
    if (!engine || !engine->impl || !query) return PREZENT_ERR_INVALID_ARG;
    auto res = engine->impl->lookup_scripture(bible_abbrev ? bible_abbrev : "BSB", query);
    if (!res) return PREZENT_ERR_NOT_FOUND;
    write_cstr(out_reference, ref_cap, res->reference);
    write_cstr(out_text, text_cap, res->combined_text);
    return PREZENT_OK;
}

int32_t prezent_search_scripture_keyword(
    const PrezentEngine* engine, const char* bible_abbrev, const char* keyword_query,
    PrezentScriptureSearchHit* out_hits, int32_t max_hits) {
    if (!engine || !engine->impl || !keyword_query || !out_hits || max_hits <= 0) return 0;
    auto hits = engine->impl->search_scripture_keyword(bible_abbrev ? bible_abbrev : "BSB", keyword_query, max_hits);
    const int32_t n = std::min(static_cast<int32_t>(hits.size()), max_hits);
    for (int32_t i = 0; i < n; ++i) {
        out_hits[i] = PrezentScriptureSearchHit{};
        write_cstr(out_hits[i].bible_abbrev, sizeof(out_hits[i].bible_abbrev), hits[static_cast<size_t>(i)].bible_abbrev);
        out_hits[i].book_num = hits[static_cast<size_t>(i)].book_num;
        out_hits[i].chapter = hits[static_cast<size_t>(i)].chapter;
        out_hits[i].verse = hits[static_cast<size_t>(i)].verse;
        write_cstr(out_hits[i].reference, sizeof(out_hits[i].reference), hits[static_cast<size_t>(i)].reference);
        write_cstr(out_hits[i].text, sizeof(out_hits[i].text), hits[static_cast<size_t>(i)].text);
    }
    return n;
}

int32_t prezent_suggest_scripture(
    const PrezentEngine* engine, const char* bible_abbrev, const char* query,
    PrezentScriptureSuggestion* out_suggestions, int32_t max_suggestions) {
    if (!engine || !engine->impl || !out_suggestions || max_suggestions <= 0) return 0;
    auto items = engine->impl->suggest_scripture(
        bible_abbrev ? bible_abbrev : "BSB",
        query ? query : "",
        max_suggestions);
    const int32_t n = std::min(static_cast<int32_t>(items.size()), max_suggestions);
    for (int32_t i = 0; i < n; ++i) {
        const auto& src = items[static_cast<size_t>(i)];
        auto& dst = out_suggestions[i];
        dst = PrezentScriptureSuggestion{};
        dst.kind = static_cast<int32_t>(src.kind);
        dst.book_num = src.book_num;
        dst.chapter = src.chapter;
        dst.verse_start = src.verse_start;
        dst.verse_end = src.verse_end;
        dst.chapter_count = src.chapter_count;
        dst.score = src.score;
        dst.cached_in_active = src.cached_in_active ? 1 : 0;
        write_cstr(dst.bible_abbrev, sizeof(dst.bible_abbrev), src.bible_abbrev);
        write_cstr(dst.completion, sizeof(dst.completion), src.completion);
        write_cstr(dst.display_ref, sizeof(dst.display_ref), src.display_ref);
        write_cstr(dst.match_hint, sizeof(dst.match_hint), src.match_hint);
        write_cstr(dst.snippet, sizeof(dst.snippet), src.snippet);
    }
    return n;
}

PrezentStatus prezent_add_scripture_to_schedule(
    PrezentEngine* engine, const char* bible_abbrev, const char* query,
    int32_t insert_index, char* out_new_item_id, size_t out_id_cap) {
    if (!engine || !engine->impl || !query) return PREZENT_ERR_INVALID_ARG;
    auto id = engine->impl->add_scripture_to_schedule(bible_abbrev ? bible_abbrev : "BSB", query, insert_index);
    if (!id) return PREZENT_ERR_NOT_FOUND;
    write_cstr(out_new_item_id, out_id_cap, *id);
    return PREZENT_OK;
}

PrezentStatus prezent_import_bible_file(
    PrezentEngine* engine, const char* path, const char* abbrev_override,
    const char* name_override, PrezentBibleImportResult* out_result) {
    if (!engine || !engine->impl || !path || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto res = engine->impl->import_bible_file(path, abbrev_override ? abbrev_override : "", name_override ? name_override : "");
    *out_result = PrezentBibleImportResult{};
    out_result->ok = res.ok ? 1 : 0;
    out_result->verses_imported = res.verses_imported;
    write_cstr(out_result->format_detected, sizeof(out_result->format_detected), res.format_detected);
    write_cstr(out_result->abbreviation, sizeof(out_result->abbreviation), res.abbreviation);
    write_cstr(out_result->message, sizeof(out_result->message),
               res.ok ? ("Imported " + std::to_string(res.verses_imported) + " verses.") : res.error_message);
    return res.ok ? PREZENT_OK : PREZENT_ERR_PARSE;
}

PrezentStatus prezent_scan_propresenter_workspace(const char* root_dir, PrezentMigrationScan* out_scan) {
    if (!root_dir || !out_scan) return PREZENT_ERR_INVALID_ARG;
    fill_scan(prezent::importers::scan_propresenter_workspace(root_dir), out_scan);
    return PREZENT_OK;
}

PrezentStatus prezent_import_propresenter_workspace(PrezentEngine* engine, const char* root_dir, PrezentMigrationResult* out_result) {
    if (!engine || !engine->impl || !root_dir || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->import_propresenter_workspace(root_dir);
    fill_import(rep, out_result);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_scan_easyworship_workspace(const char* root_dir, PrezentMigrationScan* out_scan) {
    if (!root_dir || !out_scan) return PREZENT_ERR_INVALID_ARG;
    fill_scan(prezent::importers::scan_easyworship_workspace(root_dir), out_scan);
    return PREZENT_OK;
}

PrezentStatus prezent_import_easyworship_workspace(PrezentEngine* engine, const char* root_dir, PrezentMigrationResult* out_result) {
    if (!engine || !engine->impl || !root_dir || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->import_easyworship_workspace(root_dir);
    fill_import(rep, out_result);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_rtf_to_plain_text(const char* rtf_input, size_t rtf_len, char* out_text, size_t out_cap, size_t* out_written) {
    if (!rtf_input || !out_text || out_cap == 0) return PREZENT_ERR_INVALID_ARG;
    const std::string plain = prezent::importers::rtf_to_plain_text(std::string_view(rtf_input, rtf_len));
    write_cstr(out_text, out_cap, plain);
    if (out_written) *out_written = std::min(out_cap - 1, plain.size());
    return PREZENT_OK;
}

PrezentStatus prezent_import_format_file(
    PrezentEngine* engine, const char* file_path, PrezentFormatImportResult* out_result) {
    if (!engine || !engine->impl || !file_path || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->import_format_file(file_path);
    *out_result = PrezentFormatImportResult{};
    out_result->ok = rep.ok ? 1 : 0;
    out_result->items_imported = rep.items_imported;
    out_result->slides_imported = rep.slides_imported;
    write_cstr(out_result->format_detected, sizeof(out_result->format_detected), rep.format_detected);
    write_cstr(out_result->first_item_id, sizeof(out_result->first_item_id), rep.first_item_id);
    write_cstr(out_result->message, sizeof(out_result->message), rep.message);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_PARSE;
}

PrezentStatus prezent_export_pztpkg(
    const PrezentEngine* engine, const char* dest_pztpkg_path, bool include_media, PrezentBundleResult* out_result) {
    if (!engine || !engine->impl || !dest_pztpkg_path || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->export_pztpkg(dest_pztpkg_path, include_media);
    *out_result = PrezentBundleResult{};
    out_result->ok = rep.ok ? 1 : 0;
    out_result->items_count = rep.items_count;
    out_result->slides_count = rep.slides_count;
    out_result->media_files_count = rep.media_files_count;
    write_cstr(out_result->message, sizeof(out_result->message), rep.message);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_import_pztpkg(
    PrezentEngine* engine, const char* src_pztpkg_path, const char* media_extract_dir, PrezentBundleResult* out_result) {
    if (!engine || !engine->impl || !src_pztpkg_path || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->import_pztpkg(src_pztpkg_path, media_extract_dir ? media_extract_dir : "");
    *out_result = PrezentBundleResult{};
    out_result->ok = rep.ok ? 1 : 0;
    out_result->items_count = rep.items_count;
    out_result->slides_count = rep.slides_count;
    out_result->media_files_count = rep.media_files_count;
    write_cstr(out_result->message, sizeof(out_result->message), rep.message);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_PARSE;
}

int32_t prezent_list_ccli_usage(const PrezentEngine* engine, PrezentCcliEntry* out_entries, int32_t max_entries) {
    if (!engine || !engine->impl || !out_entries || max_entries <= 0) return 0;
    auto rows = engine->impl->list_ccli_usage();
    const int32_t n = std::min(static_cast<int32_t>(rows.size()), max_entries);
    for (int32_t i = 0; i < n; ++i) {
        out_entries[i] = PrezentCcliEntry{};
        write_cstr(out_entries[i].song_title, sizeof(out_entries[i].song_title), rows[static_cast<size_t>(i)].song_title);
        write_cstr(out_entries[i].author, sizeof(out_entries[i].author), rows[static_cast<size_t>(i)].author);
        write_cstr(out_entries[i].ccli_number, sizeof(out_entries[i].ccli_number), rows[static_cast<size_t>(i)].ccli_number);
        write_cstr(out_entries[i].service_date, sizeof(out_entries[i].service_date), rows[static_cast<size_t>(i)].service_date);
        out_entries[i].display_count = rows[static_cast<size_t>(i)].display_count;
    }
    return n;
}

PrezentStatus prezent_export_ccli_report(const PrezentEngine* engine, const char* dest_path, const char* format_csv_or_json) {
    if (!engine || !engine->impl || !dest_path) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->export_ccli_report(dest_path, format_csv_or_json ? format_csv_or_json : "csv")
        ? PREZENT_OK
        : PREZENT_ERR_IO;
}

PrezentStatus prezent_build_pco_oauth_url(
    const char* client_id, const char* redirect_uri, const char* code_challenge, const char* state,
    char* out_url, size_t url_cap) {
    if (!client_id || !redirect_uri || !code_challenge || !state || !out_url || url_cap == 0) return PREZENT_ERR_INVALID_ARG;
    const std::string url = prezent::ecosystem::build_pco_oauth_authorize_url(client_id, redirect_uri, code_challenge, state);
    write_cstr(out_url, url_cap, url);
    return PREZENT_OK;
}

PrezentStatus prezent_import_pco_plan_json(
    PrezentEngine* engine, const char* pco_json, size_t pco_json_len, PrezentPcoSyncResult* out_result) {
    if (!engine || !engine->impl || !pco_json || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->import_pco_plan_json(std::string_view(pco_json, pco_json_len));
    *out_result = PrezentPcoSyncResult{};
    out_result->ok = rep.ok ? 1 : 0;
    out_result->items_imported = rep.items_imported;
    out_result->songs_imported = rep.songs_imported;
    write_cstr(out_result->plan_title, sizeof(out_result->plan_title), rep.plan_title);
    write_cstr(out_result->message, sizeof(out_result->message), rep.message);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_PARSE;
}

PrezentStatus prezent_build_byok_bible_url(
    const char* provider, const char* bible_id, const char* reference_query, char* out_url, size_t url_cap) {
    if (!provider || !reference_query || !out_url || url_cap == 0) return PREZENT_ERR_INVALID_ARG;
    const std::string url = prezent::ecosystem::build_byok_bible_url(provider, bible_id ? bible_id : "", reference_query);
    if (url.empty()) return PREZENT_ERR_INVALID_ARG;
    write_cstr(out_url, url_cap, url);
    return PREZENT_OK;
}

PrezentStatus prezent_ingest_byok_bible_json(
    PrezentEngine* engine, const char* provider, const char* bible_abbrev,
    const char* response_json, size_t json_len, PrezentBibleImportResult* out_result) {
    if (!engine || !engine->impl || !provider || !response_json || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->ingest_byok_bible_json(
        provider, bible_abbrev ? bible_abbrev : "", std::string_view(response_json, json_len));
    *out_result = PrezentBibleImportResult{};
    out_result->ok = rep.ok ? 1 : 0;
    out_result->verses_imported = rep.verses_imported;
    write_cstr(out_result->format_detected, sizeof(out_result->format_detected), rep.format_detected);
    write_cstr(out_result->abbreviation, sizeof(out_result->abbreviation), rep.abbreviation);
    write_cstr(out_result->message, sizeof(out_result->message),
               rep.ok ? ("Cached " + std::to_string(rep.verses_imported) + " BYOK verse(s).") : rep.error_message);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_PARSE;
}

PrezentStatus prezent_get_screen_warp(const PrezentEngine* engine, const char* screen_id, PrezentScreenWarpConfig* out_config) {
    if (!engine || !engine->impl || !out_config) return PREZENT_ERR_INVALID_ARG;
    *out_config = engine->impl->get_screen_warp(screen_id ? screen_id : "");
    return PREZENT_OK;
}

PrezentStatus prezent_set_screen_warp(PrezentEngine* engine, const PrezentScreenWarpConfig* config) {
    if (!engine || !engine->impl || !config) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_screen_warp(*config);
}

PrezentStatus prezent_reset_screen_warp(PrezentEngine* engine, const char* screen_id) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->reset_screen_warp(screen_id ? screen_id : "");
}

PrezentStatus prezent_start_program_recording(
    PrezentEngine* engine, const char* output_mp4_path, uint32_t bitrate_kbps, bool use_hevc) {
    if (!engine || !engine->impl || !output_mp4_path) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->start_program_recording(output_mp4_path, bitrate_kbps, use_hevc);
}

PrezentStatus prezent_stop_program_recording(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->stop_program_recording();
}

PrezentStatus prezent_set_rtmp_stream(
    PrezentEngine* engine, bool enabled, const char* rtmp_url, uint32_t bitrate_kbps) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_rtmp_stream(enabled, rtmp_url ? rtmp_url : "", bitrate_kbps);
}

PrezentStatus prezent_report_recorded_frame(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->report_recorded_frame();
}

PrezentStatus prezent_set_live_captions_enabled(PrezentEngine* engine, bool enabled) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_live_captions_enabled(enabled);
}

PrezentStatus prezent_push_live_caption(PrezentEngine* engine, const char* caption_text, bool is_final) {
    if (!engine || !engine->impl || !caption_text) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->push_live_caption(caption_text, is_final);
}

PrezentStatus prezent_set_locale(PrezentEngine* engine, const char* locale_code) {
    if (!engine || !engine->impl || !locale_code) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->set_locale(locale_code);
}

PrezentStatus prezent_translate_ui_key(const PrezentEngine* engine, const char* key, char* out_text, size_t out_cap) {
    if (!engine || !engine->impl || !key || !out_text || out_cap == 0) return PREZENT_ERR_INVALID_ARG;
    write_cstr(out_text, out_cap, engine->impl->translate_ui_key(key));
    return PREZENT_OK;
}

PrezentStatus prezent_load_plugin(PrezentEngine* engine, const char* library_path) {
    if (!engine || !engine->impl || !library_path) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->load_plugin(library_path);
}

int32_t prezent_list_plugins(const PrezentEngine* engine, PrezentPluginSummary* out_plugins, int32_t max_plugins) {
    if (!engine || !engine->impl || !out_plugins || max_plugins <= 0) return 0;
    auto list = engine->impl->list_plugins();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_plugins);
    for (int32_t i = 0; i < n; ++i) {
        out_plugins[i] = PrezentPluginSummary{};
        write_cstr(out_plugins[i].id, sizeof(out_plugins[i].id), list[static_cast<size_t>(i)].id);
        write_cstr(out_plugins[i].name, sizeof(out_plugins[i].name), list[static_cast<size_t>(i)].name);
        write_cstr(out_plugins[i].version, sizeof(out_plugins[i].version), list[static_cast<size_t>(i)].version);
        write_cstr(out_plugins[i].author, sizeof(out_plugins[i].author), list[static_cast<size_t>(i)].author);
        write_cstr(out_plugins[i].path, sizeof(out_plugins[i].path), list[static_cast<size_t>(i)].path);
        out_plugins[i].events_received = list[static_cast<size_t>(i)].events_received;
    }
    return n;
}

PrezentStatus prezent_get_production_status(const PrezentEngine* engine, PrezentProductionStatus* out_status) {
    if (!engine || !engine->impl || !out_status) return PREZENT_ERR_INVALID_ARG;
    *out_status = engine->impl->production_status();
    return PREZENT_OK;
}

PrezentStatus prezent_inspect_smart_paste(
    const char* raw_text, size_t raw_len, PrezentSmartPastePreview* out_preview) {
    if (!raw_text || !out_preview) return PREZENT_ERR_INVALID_ARG;
    *out_preview = PrezentSmartPastePreview{};
    auto parsed = prezent::ecosystem::parse_smart_song_paste(std::string_view(raw_text, raw_len));
    out_preview->detected = parsed.detected ? 1 : 0;
    if (parsed.detected) {
        write_cstr(out_preview->format_kind, sizeof(out_preview->format_kind), parsed.format_kind);
        write_cstr(out_preview->title, sizeof(out_preview->title), parsed.item.title);
        write_cstr(out_preview->author, sizeof(out_preview->author), parsed.item.author);
        write_cstr(out_preview->ccli_number, sizeof(out_preview->ccli_number), parsed.item.ccli_number);
        out_preview->estimated_slides = static_cast<int32_t>(parsed.item.slides.size());
    }
    return PREZENT_OK;
}

PrezentStatus prezent_import_smart_paste(
    PrezentEngine* engine, const char* raw_text, size_t raw_len, bool add_to_schedule, PrezentFormatImportResult* out_result) {
    if (!engine || !engine->impl || !raw_text || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->import_smart_paste(std::string_view(raw_text, raw_len), add_to_schedule);
    *out_result = PrezentFormatImportResult{};
    out_result->ok = rep.ok ? 1 : 0;
    out_result->items_imported = rep.items_imported;
    out_result->slides_imported = rep.slides_imported;
    write_cstr(out_result->format_detected, sizeof(out_result->format_detected), rep.format_detected);
    write_cstr(out_result->first_item_id, sizeof(out_result->first_item_id), rep.first_item_id);
    write_cstr(out_result->message, sizeof(out_result->message), rep.message);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_PARSE;
}

PrezentStatus prezent_build_online_song_search_url(
    const char* provider, const char* query, char* out_url, size_t url_cap) {
    if (!provider || !query || !out_url || url_cap == 0) return PREZENT_ERR_INVALID_ARG;
    const std::string url = prezent::ecosystem::build_online_song_search_url(provider, query);
    if (url.empty()) return PREZENT_ERR_INVALID_ARG;
    write_cstr(out_url, url_cap, url);
    return PREZENT_OK;
}

int32_t prezent_parse_online_song_search_json(
    const char* provider, const char* json, size_t json_len, PrezentOnlineSongHit* out_hits, int32_t max_hits) {
    if (!provider || !json || !out_hits || max_hits <= 0) return 0;
    auto hits = prezent::ecosystem::parse_online_song_search_json(provider, std::string_view(json, json_len));
    const int32_t n = std::min(static_cast<int32_t>(hits.size()), max_hits);
    for (int32_t i = 0; i < n; ++i) {
        out_hits[i] = hits[static_cast<size_t>(i)];
    }
    return n;
}

PrezentStatus prezent_import_online_song_hit(
    PrezentEngine* engine, const PrezentOnlineSongHit* hit, bool add_to_schedule, char* out_item_id, size_t out_id_cap) {
    if (!engine || !engine->impl || !hit) return PREZENT_ERR_INVALID_ARG;
    auto id = engine->impl->import_online_song_hit(*hit, add_to_schedule);
    if (!id) return PREZENT_ERR_PARSE;
    write_cstr(out_item_id, out_id_cap, *id);
    return PREZENT_OK;
}

PrezentStatus prezent_seed_public_domain_hymnal(PrezentEngine* engine, int32_t* out_hymns_added) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    const int32_t added = engine->impl->seed_public_domain_hymnal();
    if (out_hymns_added) *out_hymns_added = added;
    return PREZENT_OK;
}

int32_t prezent_list_bible_translations(
    const PrezentEngine* engine, PrezentBibleTranslationSummary* out_bibles, int32_t max_bibles) {
    if (!engine || !engine->impl || !out_bibles || max_bibles <= 0) return 0;
    auto list = engine->impl->list_bible_translations();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_bibles);
    for (int32_t i = 0; i < n; ++i) {
        out_bibles[i] = list[static_cast<size_t>(i)];
    }
    return n;
}

PrezentStatus prezent_ingest_scripture_paste(
    PrezentEngine* engine, const char* bible_abbrev, const char* reference_hint,
    const char* raw_text, size_t raw_len, PrezentBibleImportResult* out_result) {
    if (!engine || !engine->impl || !raw_text || !out_result) return PREZENT_ERR_INVALID_ARG;
    auto rep = engine->impl->ingest_scripture_paste(
        bible_abbrev ? bible_abbrev : "ESV",
        reference_hint ? reference_hint : "",
        std::string_view(raw_text, raw_len));
    *out_result = PrezentBibleImportResult{};
    out_result->ok = rep.ok ? 1 : 0;
    out_result->verses_imported = rep.verses_imported;
    write_cstr(out_result->format_detected, sizeof(out_result->format_detected), rep.format_detected);
    write_cstr(out_result->abbreviation, sizeof(out_result->abbreviation), rep.abbreviation);
    write_cstr(out_result->message, sizeof(out_result->message),
               rep.ok ? ("Cached " + std::to_string(rep.verses_imported) + " verse(s) in " + rep.abbreviation + ".") : rep.error_message);
    return rep.ok ? PREZENT_OK : PREZENT_ERR_PARSE;
}

PrezentStatus prezent_validate_public_url(const char* raw_url, char* out_normalized_url, size_t out_cap) {
    if (!raw_url || !out_normalized_url || out_cap == 0) return PREZENT_ERR_INVALID_ARG;
    auto norm = prezent::ecosystem::validate_public_lyric_url(raw_url);
    if (!norm) return PREZENT_ERR_INVALID_ARG;
    write_cstr(out_normalized_url, out_cap, *norm);
    return PREZENT_OK;
}

PrezentStatus prezent_extract_lyrics_from_web_html(
    const char* source_url, const char* html_or_text, size_t html_len,
    PrezentExtractedWebLyrics* out_result, char* out_lyrics, size_t lyrics_cap) {
    if (!html_or_text || !out_result) return PREZENT_ERR_INVALID_ARG;
    std::string lyrics;
    *out_result = prezent::ecosystem::extract_lyrics_from_web_html(
        source_url ? source_url : "",
        std::string_view(html_or_text, html_len),
        &lyrics);
    if (out_lyrics && lyrics_cap > 0) {
        write_cstr(out_lyrics, lyrics_cap, lyrics);
    }
    return out_result->ok ? PREZENT_OK : PREZENT_ERR_PARSE;
}

PrezentStatus prezent_format_lyrics(
    const char* raw_lyrics, size_t raw_len, uint32_t format_flags, int32_t max_lines_per_slide,
    char* out_formatted, size_t out_cap) {
    if (!raw_lyrics || !out_formatted || out_cap == 0) return PREZENT_ERR_INVALID_ARG;
    const std::string formatted = prezent::ecosystem::format_lyrics_text(
        std::string_view(raw_lyrics, raw_len), format_flags, max_lines_per_slide);
    write_cstr(out_formatted, out_cap, formatted);
    return PREZENT_OK;
}

PrezentStatus prezent_save_edited_song(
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
    size_t out_id_cap) {
    if (!engine || !engine->impl || !lyrics_text) return PREZENT_ERR_INVALID_ARG;
    auto id = engine->impl->save_edited_song(
        title ? title : "",
        author ? author : "",
        copyright ? copyright : "",
        ccli_number ? ccli_number : "",
        source_origin ? source_origin : "web_editor",
        lyrics_text,
        max_lines_per_slide,
        add_to_schedule);
    if (!id) return PREZENT_ERR_PARSE;
    write_cstr(out_item_id, out_id_cap, *id);
    return PREZENT_OK;
}

PrezentStatus prezent_get_item_slide_media_and_notes(
    const PrezentEngine* engine,
    const char* item_id,
    int32_t slide_index,
    char* out_media_path,
    size_t media_cap,
    char* out_notes,
    size_t notes_cap) {
    if (!engine || !engine->impl || !item_id) return PREZENT_ERR_INVALID_ARG;
    auto slide = engine->impl->item_slide_at(item_id, slide_index);
    if (!slide) return PREZENT_ERR_NOT_FOUND;
    if (out_media_path && media_cap > 0) write_cstr(out_media_path, media_cap, slide->background_media_path);
    if (out_notes && notes_cap > 0) write_cstr(out_notes, notes_cap, slide->notes);
    return PREZENT_OK;
}

int32_t prezent_midi_list_devices(
    const PrezentEngine* engine,
    PrezentMidiDeviceInfo* out_devices,
    int32_t max_devices) {
    if (!engine || !engine->impl || !out_devices || max_devices <= 0) return 0;
    const auto devs = engine->impl->midi_engine().list_devices();
    const int32_t n = std::min(static_cast<int32_t>(devs.size()), max_devices);
    for (int32_t i = 0; i < n; ++i) {
        out_devices[i] = PrezentMidiDeviceInfo{};
        out_devices[i].index = devs[static_cast<size_t>(i)].index;
        out_devices[i].is_input = devs[static_cast<size_t>(i)].is_input ? 1 : 0;
        out_devices[i].is_virtual = devs[static_cast<size_t>(i)].is_virtual ? 1 : 0;
        out_devices[i].is_connected = devs[static_cast<size_t>(i)].is_connected ? 1 : 0;
        write_cstr(out_devices[i].name, sizeof(out_devices[i].name), devs[static_cast<size_t>(i)].name);
    }
    return n;
}

PrezentStatus prezent_midi_get_config(
    const PrezentEngine* engine,
    PrezentMidiConfig* out_config) {
    if (!engine || !engine->impl || !out_config) return PREZENT_ERR_INVALID_ARG;
    const auto cfg = engine->impl->midi_engine().config();
    *out_config = PrezentMidiConfig{};
    out_config->enabled = cfg.enabled ? 1 : 0;
    out_config->auto_reconnect = cfg.auto_reconnect ? 1 : 0;
    out_config->os_backend_active = engine->impl->midi_engine().is_os_backend_active() ? 1 : 0;
    out_config->input_channel = cfg.input_channel;
    out_config->note_offset = cfg.note_offset;
    out_config->input_device_index = cfg.input_device_index;
    out_config->output_device_index = cfg.output_device_index;
    return PREZENT_OK;
}

PrezentStatus prezent_midi_set_config(
    PrezentEngine* engine,
    const PrezentMidiConfig* config) {
    if (!engine || !engine->impl || !config) return PREZENT_ERR_INVALID_ARG;
    prezent::io::MidiConfig cfg{};
    cfg.enabled = config->enabled != 0;
    cfg.auto_reconnect = config->auto_reconnect != 0;
    cfg.input_channel = config->input_channel;
    cfg.note_offset = config->note_offset;
    cfg.input_device_index = config->input_device_index;
    cfg.output_device_index = config->output_device_index;
    return engine->impl->midi_engine().set_config(cfg) ? PREZENT_OK : PREZENT_ERR_IO;
}

int32_t prezent_midi_list_mappings(
    const PrezentEngine* engine,
    PrezentMidiMappingInfo* out_mappings,
    int32_t max_mappings) {
    if (!engine || !engine->impl || !out_mappings || max_mappings <= 0) return 0;
    const auto list = engine->impl->midi_engine().list_mappings();
    const int32_t n = std::min(static_cast<int32_t>(list.size()), max_mappings);
    for (int32_t i = 0; i < n; ++i) {
        out_mappings[i] = PrezentMidiMappingInfo{};
        out_mappings[i].note_or_cc = list[static_cast<size_t>(i)].note_or_cc;
        out_mappings[i].message_kind = static_cast<uint8_t>(list[static_cast<size_t>(i)].kind);
        write_cstr(out_mappings[i].action_id, sizeof(out_mappings[i].action_id), list[static_cast<size_t>(i)].action_id);
        write_cstr(out_mappings[i].label, sizeof(out_mappings[i].label), list[static_cast<size_t>(i)].label);
    }
    return n;
}

PrezentStatus prezent_midi_reset_default_map(PrezentEngine* engine) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    engine->impl->midi_engine().reset_default_propresenter_map();
    return PREZENT_OK;
}

PrezentStatus prezent_midi_arm_learn(PrezentEngine* engine, const char* action_id) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    engine->impl->midi_engine().arm_midi_learn(action_id ? action_id : "");
    return PREZENT_OK;
}

PrezentStatus prezent_midi_get_armed_learn(const PrezentEngine* engine, char* out_action_id, size_t out_cap) {
    if (!engine || !engine->impl || !out_action_id || out_cap == 0) return PREZENT_ERR_INVALID_ARG;
    write_cstr(out_action_id, out_cap, engine->impl->midi_engine().armed_learn_action());
    return PREZENT_OK;
}

PrezentStatus prezent_midi_process_incoming(PrezentEngine* engine, uint8_t status_byte, uint8_t data1, uint8_t data2) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->midi_engine().process_incoming_bytes(status_byte, data1, data2) ? PREZENT_OK : PREZENT_ERR_NOT_FOUND;
}

PrezentStatus prezent_midi_send_message(PrezentEngine* engine, uint8_t message_kind, uint8_t channel_1_to_16, uint8_t data1, uint8_t data2) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    const auto kind = static_cast<prezent::io::MidiMessageKind>(std::min<uint8_t>(message_kind, 3));
    return engine->impl->midi_engine().send_message(kind, channel_1_to_16, data1, data2) ? PREZENT_OK : PREZENT_ERR_IO;
}

int32_t prezent_midi_list_log(const PrezentEngine* engine, PrezentMidiLogItem* out_items, int32_t max_items) {
    if (!engine || !engine->impl || !out_items || max_items <= 0) return 0;
    const auto items = engine->impl->midi_engine().recent_log(static_cast<size_t>(max_items));
    const int32_t n = std::min(static_cast<int32_t>(items.size()), max_items);
    for (int32_t i = 0; i < n; ++i) {
        out_items[i] = PrezentMidiLogItem{};
        out_items[i].sequence = items[static_cast<size_t>(i)].sequence;
        out_items[i].is_outbound = items[static_cast<size_t>(i)].is_outbound ? 1 : 0;
        out_items[i].channel = items[static_cast<size_t>(i)].channel;
        out_items[i].message_kind = static_cast<uint8_t>(items[static_cast<size_t>(i)].kind);
        out_items[i].data1 = items[static_cast<size_t>(i)].data1;
        out_items[i].data2 = items[static_cast<size_t>(i)].data2;
        write_cstr(out_items[i].resolved_action, sizeof(out_items[i].resolved_action), items[static_cast<size_t>(i)].resolved_action);
    }
    return n;
}

int32_t prezent_decklink_list_devices(PrezentEngine* engine, PrezentDeckLinkDeviceInfo* out_devices, int32_t max_devices) {
    if (!engine || !engine->impl || !out_devices || max_devices <= 0) return 0;
    engine->impl->decklink_engine().probe();
    const auto devs = engine->impl->decklink_engine().list_devices();
    const int32_t n = std::min(static_cast<int32_t>(devs.size()), max_devices);
    for (int32_t i = 0; i < n; ++i) {
        out_devices[i] = PrezentDeckLinkDeviceInfo{};
        out_devices[i].device_index = devs[static_cast<size_t>(i)].device_index;
        out_devices[i].supports_output = devs[static_cast<size_t>(i)].supports_output ? 1 : 0;
        out_devices[i].supports_input = devs[static_cast<size_t>(i)].supports_input ? 1 : 0;
        out_devices[i].supports_external_keying = devs[static_cast<size_t>(i)].supports_external_keying ? 1 : 0;
        out_devices[i].supports_internal_keying = devs[static_cast<size_t>(i)].supports_internal_keying ? 1 : 0;
        out_devices[i].is_active_output = devs[static_cast<size_t>(i)].is_active_output ? 1 : 0;
        write_cstr(out_devices[i].model_name, sizeof(out_devices[i].model_name), devs[static_cast<size_t>(i)].model_name);
        write_cstr(out_devices[i].display_name, sizeof(out_devices[i].display_name), devs[static_cast<size_t>(i)].display_name);
    }
    return n;
}

PrezentStatus prezent_decklink_get_config(PrezentEngine* engine, PrezentDeckLinkConfig* out_config) {
    if (!engine || !engine->impl || !out_config) return PREZENT_ERR_INVALID_ARG;
    engine->impl->decklink_engine().probe();
    const auto cfg = engine->impl->decklink_engine().config();
    *out_config = PrezentDeckLinkConfig{};
    out_config->enabled = cfg.enabled ? 1 : 0;
    out_config->runtime_available = engine->impl->decklink_engine().is_runtime_available() ? 1 : 0;
    out_config->output_device_index = cfg.output_device_index;
    out_config->input_device_index = cfg.input_device_index;
    out_config->pixel_format = static_cast<uint8_t>(cfg.pixel_format);
    out_config->keying_mode = static_cast<uint8_t>(cfg.keying_mode);
    out_config->key_level = cfg.key_level;
    out_config->premultiplied_alpha = cfg.premultiplied_alpha ? 1 : 0;
    out_config->reference_sync_enabled = cfg.reference_sync_enabled ? 1 : 0;
    out_config->frames_submitted = engine->impl->decklink_engine().frames_submitted();
    write_cstr(out_config->video_mode, sizeof(out_config->video_mode), cfg.video_mode);
    write_cstr(out_config->library_path, sizeof(out_config->library_path), engine->impl->decklink_engine().library_path());
    return PREZENT_OK;
}

PrezentStatus prezent_decklink_set_config(PrezentEngine* engine, const PrezentDeckLinkConfig* config) {
    if (!engine || !engine->impl || !config) return PREZENT_ERR_INVALID_ARG;
    prezent::broadcast::DeckLinkOutputConfig cfg{};
    cfg.enabled = config->enabled != 0;
    cfg.output_device_index = config->output_device_index;
    cfg.input_device_index = config->input_device_index;
    cfg.video_mode = config->video_mode;
    cfg.pixel_format = static_cast<prezent::broadcast::DeckLinkPixelFormat>(std::min<uint8_t>(config->pixel_format, 2));
    cfg.keying_mode = static_cast<prezent::broadcast::DeckLinkKeyingMode>(std::min<uint8_t>(config->keying_mode, 2));
    cfg.key_level = config->key_level;
    cfg.premultiplied_alpha = config->premultiplied_alpha != 0;
    cfg.reference_sync_enabled = config->reference_sync_enabled != 0;
    return engine->impl->decklink_engine().set_config(cfg) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_decklink_submit_rgba_frame(PrezentEngine* engine, const uint8_t* rgba, uint32_t width, uint32_t height) {
    if (!engine || !engine->impl || !rgba) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->decklink_engine().submit_rgba_frame(rgba, width, height) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_decklink_split_alpha_key_fill(
    const uint8_t* rgba, uint32_t width, uint32_t height, bool premultiplied_alpha,
    uint8_t* out_fill_rgba, size_t fill_cap, uint8_t* out_key_rgba, size_t key_cap) {
    if (!rgba || !out_fill_rgba || !out_key_rgba || width == 0 || height == 0) return PREZENT_ERR_INVALID_ARG;
    const size_t needed = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    if (fill_cap < needed || key_cap < needed) return PREZENT_ERR_INVALID_ARG;
    std::vector<uint8_t> fill, key;
    if (!prezent::broadcast::DeckLinkEngine::split_alpha_to_fill_and_key(rgba, width, height, premultiplied_alpha, fill, key)) {
        return PREZENT_ERR_INVALID_ARG;
    }
    std::memcpy(out_fill_rgba, fill.data(), needed);
    std::memcpy(out_key_rgba, key.data(), needed);
    return PREZENT_OK;
}

PrezentStatus prezent_atem_get_config(const PrezentEngine* engine, PrezentAtemConfig* out_config) {
    if (!engine || !engine->impl || !out_config) return PREZENT_ERR_INVALID_ARG;
    const auto cfg = engine->impl->decklink_engine().atem_config();
    *out_config = PrezentAtemConfig{};
    out_config->enabled = cfg.enabled ? 1 : 0;
    out_config->port = cfg.port;
    out_config->last_program_input = cfg.last_program_input;
    out_config->last_preview_input = cfg.last_preview_input;
    out_config->dsk1_on_air = cfg.dsk1_on_air ? 1 : 0;
    out_config->dsk2_on_air = cfg.dsk2_on_air ? 1 : 0;
    out_config->commands_sent = cfg.commands_sent;
    write_cstr(out_config->ip_address, sizeof(out_config->ip_address), cfg.ip_address);
    write_cstr(out_config->last_status, sizeof(out_config->last_status), cfg.last_status);
    return PREZENT_OK;
}

PrezentStatus prezent_atem_set_config(PrezentEngine* engine, const PrezentAtemConfig* config) {
    if (!engine || !engine->impl || !config) return PREZENT_ERR_INVALID_ARG;
    prezent::broadcast::AtemSwitcherConfig cfg{};
    cfg.enabled = config->enabled != 0;
    cfg.ip_address = config->ip_address;
    cfg.port = config->port;
    cfg.last_program_input = config->last_program_input;
    cfg.last_preview_input = config->last_preview_input;
    cfg.dsk1_on_air = config->dsk1_on_air != 0;
    cfg.dsk2_on_air = config->dsk2_on_air != 0;
    return engine->impl->decklink_engine().set_atem_config(cfg) ? PREZENT_OK : PREZENT_ERR_INVALID_ARG;
}

PrezentStatus prezent_atem_send_command(PrezentEngine* engine, const char* command_kind, int32_t param) {
    if (!engine || !engine->impl || !command_kind) return PREZENT_ERR_INVALID_ARG;
    return engine->impl->decklink_engine().send_atem_command(command_kind, param) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_set_transition_duration_ms(PrezentEngine* engine, uint32_t duration_ms) {
    if (!engine || !engine->impl) return PREZENT_ERR_INVALID_ARG;
    engine->impl->set_transition_duration_ms(duration_ms);
    return PREZENT_OK;
}

uint32_t prezent_get_transition_duration_ms(const PrezentEngine* engine) {
    if (!engine || !engine->impl) return 0;
    return engine->impl->transition_duration_ms();
}

} // extern "C"
