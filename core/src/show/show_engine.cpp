#include "show/show_engine.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace prezent::show {

namespace {

void copy_str(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string format_mm_ss(int32_t total_sec) {
    const bool neg = total_sec < 0;
    const int32_t abs_s = neg ? -total_sec : total_sec;
    const int32_t mins = abs_s / 60;
    const int32_t secs = abs_s % 60;
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%s%02d:%02d", neg ? "-" : "", mins, secs);
    return std::string(buf);
}

std::string current_clock_string(bool twenty_four_hour) {
    const std::time_t now = std::time(nullptr);
    std::tm local_tm{};
#ifdef _WIN32
    localtime_s(&local_tm, &now);
#else
    localtime_r(&now, &local_tm);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), twenty_four_hour ? "%H:%M:%S" : "%I:%M %p", &local_tm);
    return std::string(buf);
}

void replace_all(std::string& s, std::string_view from, std::string_view to) {
    if (from.empty()) return;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
}

} // namespace

ShowEngine::~ShowEngine() {
    midi_engine_.stop_os_ports();
    stage_server_.stop();
}

bool ShowEngine::initialize(const std::string& db_path) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!db_.open(db_path)) return false;
        if (auto journal = db_.load_journal()) {
            state_ = *journal;
        } else {
            state_.workspace_mode = PREZENT_WORKSPACE_STUDIO;
            state_.active_schedule_id = db_.get_default_schedule_id();
        }
    }
    midi_engine_.set_action_callback([this](const io::MidiActionCommand& cmd) {
        this->handle_midi_action(cmd);
    });
    midi_engine_.start_os_ports();
    return true;
}

PrezentWorkspaceMode ShowEngine::workspace_mode() const {
    std::lock_guard<std::mutex> lock(mu_);
    return state_.workspace_mode;
}

PrezentStatus ShowEngine::set_workspace_mode(PrezentWorkspaceMode mode) {
    if (mode != PREZENT_WORKSPACE_STUDIO && mode != PREZENT_WORKSPACE_CLASSIC) {
        return PREZENT_ERR_INVALID_ARG;
    }
    std::lock_guard<std::mutex> lock(mu_);
    // Hot-switching workspace mode updates UI profile only — frame_revision & Live output stay untouched!
    state_.workspace_mode = mode;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::seed_demo_data() {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_.seed_demo_data()) return PREZENT_ERR_DB;
    if (state_.active_schedule_id.empty()) {
        state_.active_schedule_id = db_.get_default_schedule_id();
    }
    if (state_.preview_item_id.empty()) {
        auto entries = db_.list_schedule_entries(state_.active_schedule_id);
        if (!entries.empty()) {
            state_.preview_item_id = entries[0].item_id;
            state_.preview_slide_index = 0;
        }
    }
    if (announcement_text_.empty()) {
        announcement_text_ = "Welcome to Sunday Worship\nCoffee & Fellowship in the Lobby at 10:15 AM";
    }
    persist_journal_locked();
    return PREZENT_OK;
}

int32_t ShowEngine::schedule_item_count() const {
    std::lock_guard<std::mutex> lock(mu_);
    return static_cast<int32_t>(db_.list_schedule_entries(state_.active_schedule_id).size());
}

std::optional<db::ScheduleEntry> ShowEngine::schedule_item_at(int32_t index) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto entries = db_.list_schedule_entries(state_.active_schedule_id);
    if (index < 0 || static_cast<size_t>(index) >= entries.size()) return std::nullopt;
    return entries[static_cast<size_t>(index)];
}

PrezentStatus ShowEngine::add_item_to_schedule(const std::string& item_id, int32_t insert_index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return db_.add_item_to_schedule(state_.active_schedule_id, item_id, insert_index)
        ? PREZENT_OK : PREZENT_ERR_NOT_FOUND;
}

PrezentStatus ShowEngine::reorder_schedule_item(int32_t from_index, int32_t to_index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return db_.reorder_schedule_item(state_.active_schedule_id, from_index, to_index)
        ? PREZENT_OK : PREZENT_ERR_INVALID_ARG;
}

PrezentStatus ShowEngine::remove_schedule_item(int32_t index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return db_.remove_schedule_item(state_.active_schedule_id, index)
        ? PREZENT_OK : PREZENT_ERR_NOT_FOUND;
}

std::vector<db::LibraryItemRecord> ShowEngine::search_library_items(std::string_view query, int32_t max_items) const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.search_library_items(query, max_items);
}

std::optional<std::string> ShowEngine::create_song_from_text(
    std::string_view title, std::string_view author, std::string_view raw_lyrics) {
    auto parsed = importers::parse_songselect_or_chordpro(raw_lyrics, title.empty() ? "Untitled Song" : title);
    if (!title.empty()) parsed.title = std::string(title);
    if (!author.empty()) parsed.author = std::string(author);
    if (parsed.slides.empty()) return std::nullopt;

    std::vector<db::SlideInput> slides;
    slides.reserve(parsed.slides.size());
    for (const auto& s : parsed.slides) {
        slides.push_back(db::SlideInput{s.group_label, s.group_color, s.plain_text, s.notes, ""});
    }

    std::lock_guard<std::mutex> lock(mu_);
    return db_.import_song_item("Worship Songs", parsed.title, parsed.author, parsed.copyright, parsed.ccli_number, "prezent", slides);
}

PrezentStatus ShowEngine::update_slide_text(const std::string& item_id, int32_t slide_index, std::string_view new_text) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_.update_slide_text(item_id, slide_index, new_text)) return PREZENT_ERR_NOT_FOUND;
    if (state_.live_item_id == item_id && state_.live_slide_index == slide_index) ++revision_;
    return PREZENT_OK;
}

int32_t ShowEngine::item_slide_count(const std::string& item_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    return static_cast<int32_t>(db_.list_item_slides(item_id).size());
}

std::optional<db::SlideRecord> ShowEngine::item_slide_at(const std::string& item_id, int32_t slide_index) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto slides = db_.list_item_slides(item_id);
    if (slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return std::nullopt;
    return slides[static_cast<size_t>(slide_index)];
}

PrezentStatus ShowEngine::select_preview(const std::string& item_id, int32_t slide_index) {
    std::lock_guard<std::mutex> lock(mu_);
    auto slides = db_.list_item_slides(item_id);
    if (slides.empty() || slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return PREZENT_ERR_NOT_FOUND;
    state_.preview_item_id = item_id;
    state_.preview_slide_index = slide_index;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::go_live_from_preview() {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.preview_item_id.empty() || state_.preview_slide_index < 0) return PREZENT_ERR_NOT_FOUND;
    state_.live_item_id = state_.preview_item_id;
    state_.live_slide_index = state_.preview_slide_index;
    state_.is_blackout = false;
    state_.is_logo_active = false;
    state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
    db_.record_ccli_usage(state_.live_item_id);
    fire_slide_actions_locked(state_.live_item_id, state_.live_slide_index);
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::fire_slide_live(const std::string& item_id, int32_t slide_index) {
    std::string slide_text_for_plugin;
    {
        std::lock_guard<std::mutex> lock(mu_);
        auto slides = db_.list_item_slides(item_id);
        if (slides.empty() || slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return PREZENT_ERR_NOT_FOUND;
        state_.live_item_id = item_id;
        state_.live_slide_index = slide_index;
        state_.is_blackout = false;
        state_.is_logo_active = false;
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
        slide_text_for_plugin = slides[static_cast<size_t>(slide_index)].plain_text;
        db_.record_ccli_usage(item_id);
        fire_slide_actions_locked(item_id, slide_index);
        ++revision_;
        persist_journal_locked();
    }
    PrezentPluginEvent ev{};
    ev.kind = PREZENT_PLUGIN_EVENT_SLIDE_CHANGED;
    ev.primary_text = slide_text_for_plugin.c_str();
    ev.secondary_text = item_id.c_str();
    ev.numeric_value = slide_index;
    plugin_host_.dispatch_event(ev);
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_active_media_background(std::string_view media_path) {
    std::lock_guard<std::mutex> lock(mu_);
    state_.active_media_path = std::string(media_path);
    if (!state_.active_media_path.empty()) {
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MEDIA);
        state_.is_blackout = false;
    }
    ++media_revision_;
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_announcement_text(std::string_view text) {
    std::lock_guard<std::mutex> lock(mu_);
    announcement_text_ = std::string(text);
    state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_ANNOUNCEMENTS);
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_mask_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    mask_enabled_ = enabled;
    if (enabled) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MASK);
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::clear_layers(uint32_t layer_mask) {
    std::lock_guard<std::mutex> lock(mu_);
    state_.cleared_layers_mask |= layer_mask;
    if ((layer_mask & PREZENT_LAYER_SLIDE) != 0) state_.live_slide_index = -1;
    if ((layer_mask & PREZENT_LAYER_MEDIA) != 0) {
        state_.active_media_path.clear();
        ++media_revision_;
    }
    if ((layer_mask & PREZENT_LAYER_ANNOUNCEMENTS) != 0) announcement_text_.clear();
    if ((layer_mask & PREZENT_LAYER_PROPS) != 0) {
        for (const auto& p : db_.list_props()) {
            if (p.is_active) db_.set_prop_active(p.id, false);
        }
    }
    if ((layer_mask & PREZENT_LAYER_MESSAGES) != 0) {
        active_message_text_.clear();
        has_message_expiry_ = false;
    }
    if ((layer_mask & PREZENT_LAYER_MASK) != 0) mask_enabled_ = false;
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_blackout(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    state_.is_blackout = enabled;
    if (enabled) state_.is_logo_active = false;
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_logo(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    state_.is_logo_active = enabled;
    if (enabled) state_.is_blackout = false;
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

std::vector<db::ScreenRecord> ShowEngine::list_screens() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_screens();
}

std::vector<db::LookRecord> ShowEngine::list_looks() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_looks();
}

PrezentStatus ShowEngine::set_active_look(const std::string& look_id) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_.set_active_look(look_id)) return PREZENT_ERR_NOT_FOUND;
    ++revision_;
    return PREZENT_OK;
}

std::vector<db::ThemeRecord> ShowEngine::list_themes() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_themes();
}

PrezentStatus ShowEngine::set_active_preview_screen(const std::string& screen_id) {
    std::lock_guard<std::mutex> lock(mu_);
    active_preview_screen_id_ = screen_id.empty() ? "screen_main" : screen_id;
    ++revision_;
    return PREZENT_OK;
}

std::string ShowEngine::format_timer_locked(
    const db::TimerRecord& rec,
    int32_t& out_current_sec,
    bool& out_overrun,
    PrezentTimerState& out_state) const {
    int64_t elapsed_ms = 0;
    out_state = PREZENT_TIMER_STOPPED;
    if (auto it = runtime_timers_.find(rec.id); it != runtime_timers_.end()) {
        out_state = it->second.state;
        elapsed_ms = it->second.accumulated_ms;
        if (it->second.state == PREZENT_TIMER_RUNNING) {
            elapsed_ms += std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - it->second.started_at).count();
        }
    }
    const int32_t elapsed_sec = static_cast<int32_t>(elapsed_ms / 1000);
    if (rec.kind == PREZENT_TIMER_COUNTDOWN) {
        out_current_sec = rec.duration_seconds - elapsed_sec;
        if (!rec.allow_overrun && out_current_sec < 0) out_current_sec = 0;
        out_overrun = out_current_sec < 0;
    } else {
        out_current_sec = elapsed_sec;
        out_overrun = false;
    }
    return format_mm_ss(out_current_sec);
}

std::vector<PrezentTimerSummary> ShowEngine::list_timers() const {
    std::lock_guard<std::mutex> lock(mu_);
    auto recs = db_.list_timers();
    std::vector<PrezentTimerSummary> out;
    out.reserve(recs.size());
    for (const auto& rec : recs) {
        PrezentTimerSummary s{};
        copy_str(s.id, sizeof(s.id), rec.id);
        copy_str(s.name, sizeof(s.name), rec.name);
        s.kind = rec.kind;
        s.duration_seconds = rec.duration_seconds;
        int32_t cur = 0;
        bool overrun = false;
        PrezentTimerState st = PREZENT_TIMER_STOPPED;
        const std::string fmt = format_timer_locked(rec, cur, overrun, st);
        s.state = st;
        s.current_seconds = cur;
        s.is_overrun = overrun ? 1 : 0;
        copy_str(s.formatted_time, sizeof(s.formatted_time), fmt);
        out.push_back(s);
    }
    return out;
}

PrezentStatus ShowEngine::timer_control(const std::string& timer_id, PrezentTimerState target_state) {
    std::lock_guard<std::mutex> lock(mu_);
    auto& rt = runtime_timers_[timer_id];
    const auto now = std::chrono::steady_clock::now();

    if (target_state == PREZENT_TIMER_RUNNING) {
        if (rt.state != PREZENT_TIMER_RUNNING) {
            rt.started_at = now;
            rt.state = PREZENT_TIMER_RUNNING;
        }
    } else if (target_state == PREZENT_TIMER_PAUSED) {
        if (rt.state == PREZENT_TIMER_RUNNING) {
            rt.accumulated_ms += std::chrono::duration_cast<std::chrono::milliseconds>(now - rt.started_at).count();
            rt.state = PREZENT_TIMER_PAUSED;
        }
    } else {
        rt.accumulated_ms = 0;
        rt.state = PREZENT_TIMER_STOPPED;
    }
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::timer_reset(const std::string& timer_id, int32_t new_duration_seconds) {
    std::lock_guard<std::mutex> lock(mu_);
    if (new_duration_seconds >= 0) {
        db_.update_timer_duration(timer_id, new_duration_seconds);
    }
    runtime_timers_[timer_id] = RuntimeTimer{};
    ++revision_;
    return PREZENT_OK;
}

std::vector<db::PropRecord> ShowEngine::list_props() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_props();
}

PrezentStatus ShowEngine::set_prop_active(const std::string& prop_id, bool active) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_.set_prop_active(prop_id, active)) return PREZENT_ERR_NOT_FOUND;
    if (active) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_PROPS);
    ++revision_;
    return PREZENT_OK;
}

std::optional<std::string> ShowEngine::create_prop(const std::string& name, const std::string& text, const std::string& position) {
    std::lock_guard<std::mutex> lock(mu_);
    db::PropRecord p;
    p.name = name;
    p.text_content = text;
    p.position = position.empty() ? "bottom_left" : position;
    return db_.upsert_prop(p);
}

PrezentStatus ShowEngine::fire_message(std::string_view text, int32_t auto_clear_seconds) {
    std::lock_guard<std::mutex> lock(mu_);
    active_message_text_ = std::string(text);
    state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MESSAGES);
    if (auto_clear_seconds > 0) {
        has_message_expiry_ = true;
        message_expires_at_ = std::chrono::steady_clock::now() + std::chrono::seconds(auto_clear_seconds);
    } else {
        has_message_expiry_ = false;
    }
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::clear_message() {
    std::lock_guard<std::mutex> lock(mu_);
    active_message_text_.clear();
    has_message_expiry_ = false;
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_stage_message(std::string_view message) {
    std::lock_guard<std::mutex> lock(mu_);
    stage_message_ = std::string(message);
    return PREZENT_OK;
}

PrezentStageSnapshot ShowEngine::stage_snapshot() const {
    std::lock_guard<std::mutex> lock(mu_);
    PrezentStageSnapshot s{};
    auto layouts = db_.list_stage_layouts();
    copy_str(s.layout_name, sizeof(s.layout_name), layouts.empty() ? "Default Stage" : layouts[0].name);

    if (!state_.live_item_id.empty() && state_.live_slide_index >= 0) {
        auto slides = db_.list_item_slides(state_.live_item_id);
        const size_t idx = static_cast<size_t>(state_.live_slide_index);
        if (idx < slides.size()) {
            copy_str(s.current_slide_text, sizeof(s.current_slide_text), slides[idx].plain_text);
            copy_str(s.current_group_label, sizeof(s.current_group_label), slides[idx].group_label);
            copy_str(s.slide_notes, sizeof(s.slide_notes), slides[idx].notes);
        }
        if (idx + 1 < slides.size()) {
            copy_str(s.next_slide_text, sizeof(s.next_slide_text), slides[idx + 1].plain_text);
            copy_str(s.next_group_label, sizeof(s.next_group_label), slides[idx + 1].group_label);
        }
    }

    copy_str(s.stage_message, sizeof(s.stage_message), stage_message_);
    copy_str(s.system_clock, sizeof(s.system_clock), current_clock_string(false));

    auto timers = db_.list_timers();
    if (!timers.empty()) {
        int32_t cur = 0;
        bool overrun = false;
        PrezentTimerState st = PREZENT_TIMER_STOPPED;
        const std::string fmt = format_timer_locked(timers[0], cur, overrun, st);
        copy_str(s.primary_timer_text, sizeof(s.primary_timer_text), fmt);
        s.timer_is_overrun = overrun ? 1 : 0;
    }

    s.stage_server_running = stage_server_.is_running() ? 1 : 0;
    s.stage_server_port = stage_server_.bound_port();
    return s;
}

PrezentStatus ShowEngine::start_stage_server(uint16_t port, uint16_t* out_bound_port) {
    const bool ok = stage_server_.start(port, [this](std::string_view m, std::string_view p) {
        return this->dispatch_http_request(m, p);
    });
    if (!ok) return PREZENT_ERR_IO;
    if (out_bound_port) *out_bound_port = stage_server_.bound_port();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::stop_stage_server() {
    stage_server_.stop();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::next_slide() {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.live_item_id.empty()) {
        auto entries = db_.list_schedule_entries(state_.active_schedule_id);
        if (entries.empty()) return PREZENT_ERR_NOT_FOUND;
        state_.live_item_id = entries[0].item_id;
        state_.live_slide_index = 0;
    } else {
        auto slides = db_.list_item_slides(state_.live_item_id);
        if (state_.live_slide_index + 1 < static_cast<int32_t>(slides.size())) {
            ++state_.live_slide_index;
        } else {
            return PREZENT_OK;
        }
    }
    state_.is_blackout = false;
    state_.is_logo_active = false;
    state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
    fire_slide_actions_locked(state_.live_item_id, state_.live_slide_index);
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::previous_slide() {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.live_item_id.empty() || state_.live_slide_index <= 0) return PREZENT_OK;
    --state_.live_slide_index;
    state_.is_blackout = false;
    state_.is_logo_active = false;
    state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
    fire_slide_actions_locked(state_.live_item_id, state_.live_slide_index);
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

std::vector<db::MacroRecord> ShowEngine::list_macros() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_macros();
}

void ShowEngine::execute_macro_locked(const std::string& macro_id) {
    auto macro = db_.get_macro(macro_id);
    if (!macro) return;

    for (const auto& act : macro->actions) {
        if (act.action_kind == "set_look") {
            db_.set_active_look(act.target_id);
        } else if (act.action_kind == "clear_layers") {
            const uint32_t mask = act.payload.empty() ? PREZENT_LAYER_ALL : static_cast<uint32_t>(std::strtoul(act.payload.c_str(), nullptr, 10));
            state_.cleared_layers_mask |= mask;
            if ((mask & PREZENT_LAYER_SLIDE) != 0) state_.live_slide_index = -1;
            if ((mask & PREZENT_LAYER_MEDIA) != 0) { state_.active_media_path.clear(); ++media_revision_; }
            if ((mask & PREZENT_LAYER_PROPS) != 0) {
                for (const auto& p : db_.list_props()) if (p.is_active) db_.set_prop_active(p.id, false);
            }
            if ((mask & PREZENT_LAYER_MESSAGES) != 0) { active_message_text_.clear(); has_message_expiry_ = false; }
        } else if (act.action_kind == "set_prop") {
            const bool on = (act.payload == "1" || act.payload == "true");
            db_.set_prop_active(act.target_id, on);
            if (on) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_PROPS);
        } else if (act.action_kind == "set_mask") {
            mask_enabled_ = (act.payload == "1" || act.payload == "true");
            if (mask_enabled_) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MASK);
        } else if (act.action_kind == "timer_start") {
            auto& rt = runtime_timers_[act.target_id];
            if (rt.state != PREZENT_TIMER_RUNNING) {
                rt.started_at = std::chrono::steady_clock::now();
                rt.state = PREZENT_TIMER_RUNNING;
            }
        } else if (act.action_kind == "timer_reset") {
            if (!act.payload.empty()) {
                db_.update_timer_duration(act.target_id, std::atoi(act.payload.c_str()));
            }
            runtime_timers_[act.target_id] = RuntimeTimer{};
        } else if (act.action_kind == "fire_message") {
            active_message_text_ = act.payload;
            state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MESSAGES);
            has_message_expiry_ = false;
        } else if (act.action_kind == "audio_stop") {
            active_audio_track_id_.clear();
            active_audio_path_.clear();
        } else if (act.action_kind == "midi_send") {
            // Payload format: "ch,note,vel" (1-based channel 1..16)
            int ch = 1, d1 = 60, d2 = 127;
            std::sscanf(act.payload.c_str(), "%d,%d,%d", &ch, &d1, &d2);
            midi_engine_.send_message(io::MidiMessageKind::NoteOn,
                                      static_cast<uint8_t>(std::clamp(ch, 1, 16)),
                                      static_cast<uint8_t>(std::clamp(d1, 0, 127)),
                                      static_cast<uint8_t>(std::clamp(d2, 0, 127)));
        } else if (act.action_kind == "atem_cmd") {
            // target_id = "cut"|"auto"|"program"|"preview"|"dsk1"|"dsk2", payload = integer param
            decklink_engine_.send_atem_command(act.target_id, std::atoi(act.payload.c_str()));
        }
    }
    ++revision_;
}

void ShowEngine::handle_midi_action(const io::MidiActionCommand& cmd) {
    const std::string& act = cmd.action_id;
    const int32_t vel = cmd.velocity_param;

    if (act == "clear_all") { clear_layers(PREZENT_LAYER_ALL); return; }
    if (act == "clear_slide") { clear_layers(PREZENT_LAYER_SLIDE); return; }
    if (act == "clear_media") { clear_layers(PREZENT_LAYER_MEDIA | PREZENT_LAYER_VIDEO_INPUT); return; }
    if (act == "clear_props") { clear_layers(PREZENT_LAYER_PROPS); return; }
    if (act == "clear_audio") { stop_audio(); return; }
    if (act == "clear_messages") { clear_layers(PREZENT_LAYER_MESSAGES); return; }
    if (act == "clear_announcements") { clear_layers(PREZENT_LAYER_ANNOUNCEMENTS); return; }
    if (act == "clear_to_logo") { clear_layers(PREZENT_LAYER_ALL); set_logo(true); return; }
    if (act == "next_slide") { next_slide(); return; }
    if (act == "prev_slide") { previous_slide(); return; }
    if (act == "go_live") { go_live_from_preview(); return; }
    if (act == "audio_stop") { stop_audio(); return; }
    if (act == "toggle_blackout") {
        bool cur = false;
        { std::lock_guard<std::mutex> lock(mu_); cur = state_.is_blackout; }
        set_blackout(!cur);
        return;
    }
    if (act == "toggle_logo") {
        bool cur = false;
        { std::lock_guard<std::mutex> lock(mu_); cur = state_.is_logo_active; }
        set_logo(!cur);
        return;
    }

    if (act == "trigger_slide") {
        // ProPresenter MIDI Standard: Velocity 1..127 -> 0-based slide index (vel - 1) on active live/schedule item
        const int32_t idx = std::max(0, vel - 1);
        std::string target_item;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
            target_item = !state_.live_item_id.empty() ? state_.live_item_id : state_.preview_item_id;
            if (target_item.empty()) {
                auto entries = db_.list_schedule_entries(state_.active_schedule_id);
                if (!entries.empty()) target_item = entries[0].item_id;
            }
        }
        if (!target_item.empty()) {
            fire_slide_live(target_item, idx);
        }
        return;
    }

    if (act == "select_playlist_item" || act == "next_playlist_item" || act == "prev_playlist_item") {
        std::string next_item;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
            auto entries = db_.list_schedule_entries(state_.active_schedule_id);
            if (entries.empty()) return;
            if (act == "select_playlist_item") {
                const size_t i = static_cast<size_t>(std::clamp(vel - 1, 0, static_cast<int32_t>(entries.size()) - 1));
                next_item = entries[i].item_id;
            } else {
                int32_t cur = 0;
                for (size_t i = 0; i < entries.size(); ++i) {
                    if (entries[i].item_id == state_.live_item_id) { cur = static_cast<int32_t>(i); break; }
                }
                const int32_t target = (act == "next_playlist_item")
                    ? std::min(cur + 1, static_cast<int32_t>(entries.size()) - 1)
                    : std::max(cur - 1, 0);
                next_item = entries[static_cast<size_t>(target)].item_id;
            }
        }
        if (!next_item.empty()) {
            fire_slide_live(next_item, 0);
        }
        return;
    }

    if (act == "trigger_macro") {
        auto macros = list_macros();
        if (!macros.empty()) {
            const size_t i = static_cast<size_t>(std::clamp(vel - 1, 0, static_cast<int32_t>(macros.size()) - 1));
            trigger_macro(macros[i].id);
        }
        return;
    }

    if (act == "trigger_look") {
        auto looks = list_looks();
        if (!looks.empty()) {
            const size_t i = static_cast<size_t>(std::clamp(vel - 1, 0, static_cast<int32_t>(looks.size()) - 1));
            set_active_look(looks[i].id);
        }
        return;
    }

    if (act == "timer_start" || act == "timer_stop" || act == "timer_reset") {
        auto timers = list_timers();
        if (!timers.empty()) {
            const size_t i = static_cast<size_t>(std::clamp(vel - 1, 0, static_cast<int32_t>(timers.size()) - 1));
            if (act == "timer_start") timer_control(timers[i].id, PREZENT_TIMER_RUNNING);
            else if (act == "timer_stop") timer_control(timers[i].id, PREZENT_TIMER_STOPPED);
            else timer_reset(timers[i].id, -1);
        }
        return;
    }

    if (act == "trigger_audio") {
        auto tracks = list_audio_tracks();
        if (!tracks.empty()) {
            const size_t i = static_cast<size_t>(std::clamp(vel - 1, 0, static_cast<int32_t>(tracks.size()) - 1));
            play_audio_track(tracks[i].id);
        }
        return;
    }
}

void ShowEngine::fire_slide_actions_locked(const std::string& item_id, int32_t slide_index) {
    // Auto-present per-slide background/graphic media (e.g., PowerPoint slide graphics or attached motion loops)
    const auto slides = db_.list_item_slides(item_id);
    if (slide_index >= 0 && static_cast<size_t>(slide_index) < slides.size()) {
        const std::string& slide_media = slides[static_cast<size_t>(slide_index)].background_media_path;
        if (!slide_media.empty()) {
            if (state_.active_media_path != slide_media) {
                state_.active_media_path = slide_media;
                ++media_revision_;
            }
            state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MEDIA);
        } else if (state_.active_media_path.find("prezent_pptx_media") != std::string::npos) {
            // Leaving a graphic PowerPoint slide for a text-only slide clears the prior PPTX graphic cleanly
            state_.active_media_path.clear();
            ++media_revision_;
        }
    }

    for (const auto& mid : db_.list_slide_macro_ids(item_id, slide_index)) {
        execute_macro_locked(mid);
    }
}

PrezentStatus ShowEngine::trigger_macro(const std::string& macro_id) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_.get_macro(macro_id)) return PREZENT_ERR_NOT_FOUND;
    execute_macro_locked(macro_id);
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::attach_macro_to_slide(const std::string& item_id, int32_t slide_index, const std::string& macro_id) {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.attach_macro_to_slide(item_id, slide_index, macro_id) ? PREZENT_OK : PREZENT_ERR_INVALID_ARG;
}

std::vector<db::AudioBusRecord> ShowEngine::list_audio_buses() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_audio_buses();
}

std::vector<db::AudioTrackRecord> ShowEngine::list_audio_tracks() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_audio_tracks();
}

std::string ShowEngine::active_audio_track_id() const {
    std::lock_guard<std::mutex> lock(mu_);
    return active_audio_track_id_;
}

std::optional<std::string> ShowEngine::add_audio_track(const db::AudioTrackRecord& track) {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.add_audio_track(track);
}

PrezentStatus ShowEngine::play_audio_track(const std::string& track_id) {
    std::lock_guard<std::mutex> lock(mu_);
    auto track = db_.get_audio_track(track_id);
    if (!track) return PREZENT_ERR_NOT_FOUND;
    active_audio_track_id_ = track->id;
    active_audio_path_ = track->file_path;
    active_audio_bus_id_ = track->bus_id;
    active_audio_channel_start_ = 1;
    for (const auto& b : db_.list_audio_buses()) {
        if (b.id == track->bus_id) {
            active_audio_channel_start_ = b.channel_start;
            break;
        }
    }
    return PREZENT_OK;
}

PrezentStatus ShowEngine::stop_audio() {
    std::lock_guard<std::mutex> lock(mu_);
    active_audio_track_id_.clear();
    active_audio_path_.clear();
    return PREZENT_OK;
}

PrezentBroadcastStatus ShowEngine::broadcast_status() {
    std::lock_guard<std::mutex> lock(mu_);
    ndi_bridge_.probe();
    decklink_engine_.probe();
    PrezentBroadcastStatus st{};
    st.ndi_runtime_available = ndi_bridge_.is_runtime_available() ? 1 : 0;
    st.ndi_sender_active = ndi_bridge_.is_sender_active() ? 1 : 0;
    st.decklink_runtime_available = decklink_engine_.is_runtime_available() ? 1 : 0;
    st.live_video_input_enabled = live_video_input_enabled_ ? 1 : 0;
    copy_str(st.ndi_source_name, sizeof(st.ndi_source_name), ndi_bridge_.source_name());
    copy_str(st.active_audio_track_path, sizeof(st.active_audio_track_path), active_audio_path_);
    copy_str(st.active_audio_bus_id, sizeof(st.active_audio_bus_id), active_audio_bus_id_);
    st.active_audio_channel_start = active_audio_channel_start_;
    return st;
}

PrezentStatus ShowEngine::set_ndi_enabled(bool enabled, std::string_view source_name) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!enabled) {
        ndi_bridge_.stop_sender();
        return PREZENT_OK;
    }
    return ndi_bridge_.start_sender(source_name.empty() ? "Prezent Output" : std::string(source_name))
        ? PREZENT_OK
        : PREZENT_ERR_NOT_FOUND;
}

PrezentStatus ShowEngine::submit_ndi_rgba_frame(const uint8_t* rgba, uint32_t width, uint32_t height) {
    if (!rgba || width == 0 || height == 0) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    if (!ndi_bridge_.is_sender_active()) return PREZENT_ERR_NOT_FOUND;
    return ndi_bridge_.send_rgba_frame(rgba, width, height) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus ShowEngine::set_live_video_input_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    live_video_input_enabled_ = enabled;
    if (enabled) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_VIDEO_INPUT);
    ++revision_;
    return PREZENT_OK;
}

network::HttpResponse ShowEngine::dispatch_http_request(std::string_view method, std::string_view path) {
    using network::HttpResponse;
    using network::StageServer;

    if (method == "OPTIONS") {
        return HttpResponse{200, "text/plain", ""};
    }

    if (path == "/" || path == "/stage") {
        return HttpResponse{200, "text/html; charset=utf-8", StageServer::stage_html()};
    }
    if (path == "/remote") {
        return HttpResponse{200, "text/html; charset=utf-8", StageServer::remote_html()};
    }
    if (path == "/api/stage/state" || path == "/v1/stage/state") {
        const PrezentStageSnapshot s = stage_snapshot();
        std::string json = "{";
        json += "\"layout\":\"" + StageServer::json_escape(s.layout_name) + "\",";
        json += "\"current_slide\":\"" + StageServer::json_escape(s.current_slide_text) + "\",";
        json += "\"current_group\":\"" + StageServer::json_escape(s.current_group_label) + "\",";
        json += "\"next_slide\":\"" + StageServer::json_escape(s.next_slide_text) + "\",";
        json += "\"next_group\":\"" + StageServer::json_escape(s.next_group_label) + "\",";
        json += "\"notes\":\"" + StageServer::json_escape(s.slide_notes) + "\",";
        json += "\"stage_message\":\"" + StageServer::json_escape(s.stage_message) + "\",";
        json += "\"clock\":\"" + StageServer::json_escape(s.system_clock) + "\",";
        json += "\"timer\":\"" + StageServer::json_escape(s.primary_timer_text) + "\",";
        json += "\"timer_overrun\":" + std::string(s.timer_is_overrun ? "true" : "false") + "}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/status") {
        const PrezentRenderSnapshot snap = render_snapshot();
        std::string json = "{";
        json += "\"version\":\"1.3.0-web-lyric-editor\",";
        json += "\"active_look_id\":\"" + StageServer::json_escape(snap.active_look_id) + "\",";
        json += "\"screen_id\":\"" + StageServer::json_escape(snap.screen_id) + "\",";
        json += "\"live_item_id\":\"" + StageServer::json_escape(snap.live_item_id) + "\",";
        json += "\"live_slide_index\":" + std::to_string(snap.live_slide_index) + ",";
        json += "\"live_slide_text\":\"" + StageServer::json_escape(snap.live_slide_text) + "\",";
        json += "\"active_layers_mask\":" + std::to_string(snap.active_layers_mask) + "}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/looks") {
        auto looks = list_looks();
        std::string json = "{\"looks\":[";
        for (size_t i = 0; i < looks.size(); ++i) {
            if (i > 0) json += ",";
            json += "{\"id\":\"" + StageServer::json_escape(looks[i].id) + "\",\"name\":\"" +
                    StageServer::json_escape(looks[i].name) + "\",\"is_active\":" +
                    (looks[i].is_active ? "true" : "false") + "}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/macros") {
        auto macros = list_macros();
        std::string json = "{\"macros\":[";
        for (size_t i = 0; i < macros.size(); ++i) {
            if (i > 0) json += ",";
            json += "{\"id\":\"" + StageServer::json_escape(macros[i].id) + "\",\"name\":\"" +
                    StageServer::json_escape(macros[i].name) + "\",\"actions\":" +
                    std::to_string(macros[i].actions.size()) + "}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/timers") {
        auto timers = list_timers();
        std::string json = "{\"timers\":[";
        for (size_t i = 0; i < timers.size(); ++i) {
            if (i > 0) json += ",";
            json += "{\"id\":\"" + StageServer::json_escape(timers[i].id) + "\",\"name\":\"" +
                    StageServer::json_escape(timers[i].name) + "\",\"time\":\"" +
                    StageServer::json_escape(timers[i].formatted_time) + "\"}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/production") {
        const PrezentProductionStatus st = production_status();
        std::string json = "{";
        json += "\"is_recording\":" + std::string(st.is_recording ? "true" : "false") + ",";
        json += "\"is_streaming_rtmp\":" + std::string(st.is_streaming_rtmp ? "true" : "false") + ",";
        json += "\"live_captions_enabled\":" + std::string(st.live_captions_enabled ? "true" : "false") + ",";
        json += "\"locale\":\"" + StageServer::json_escape(st.active_locale) + "\",";
        json += "\"loaded_plugins\":" + std::to_string(st.loaded_plugins_count) + ",";
        json += "\"caption\":\"" + StageServer::json_escape(st.active_caption_text) + "\"}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (method == "POST") {
        if (path == "/v1/slide/next") { next_slide(); return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"}; }
        if (path == "/v1/slide/previous") { previous_slide(); return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"}; }
        if (path == "/v1/go_live") { go_live_from_preview(); return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"}; }
        if (path == "/v1/clear/all") { clear_layers(PREZENT_LAYER_ALL); return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"}; }
        if (path == "/v1/clear/slide") { clear_layers(PREZENT_LAYER_SLIDE); return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"}; }
        if (path == "/v1/clear/media") { clear_layers(PREZENT_LAYER_MEDIA); return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"}; }
        if (path == "/v1/clear/props") { clear_layers(PREZENT_LAYER_PROPS); return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"}; }
        if (path == "/v1/clear/messages") { clear_layers(PREZENT_LAYER_MESSAGES); return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"}; }

        if (path.rfind("/v1/macro/", 0) == 0 && path.ends_with("/trigger")) {
            const std::string id(path.substr(10, path.size() - 10 - 8));
            const bool ok = trigger_macro(id) == PREZENT_OK;
            return HttpResponse{ok ? 200 : 404, "application/json; charset=utf-8", ok ? "{\"ok\":true}" : "{\"error\":\"macro not found\"}"};
        }
        if (path.rfind("/v1/look/", 0) == 0 && path.ends_with("/trigger")) {
            const std::string id(path.substr(9, path.size() - 9 - 8));
            const bool ok = set_active_look(id) == PREZENT_OK;
            return HttpResponse{ok ? 200 : 404, "application/json; charset=utf-8", ok ? "{\"ok\":true}" : "{\"error\":\"look not found\"}"};
        }
        if (path.rfind("/v1/timer/", 0) == 0) {
            const std::string_view rest = path.substr(10);
            const size_t slash = rest.find('/');
            if (slash != std::string_view::npos) {
                const std::string id(rest.substr(0, slash));
                const std::string_view op = rest.substr(slash + 1);
                if (op == "start") timer_control(id, PREZENT_TIMER_RUNNING);
                else if (op == "pause") timer_control(id, PREZENT_TIMER_PAUSED);
                else if (op == "stop") timer_control(id, PREZENT_TIMER_STOPPED);
                else if (op == "reset") timer_reset(id, -1);
                else return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"unknown timer op\"}"};
                return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"};
            }
        }
    }

    return HttpResponse{404, "application/json; charset=utf-8", "{\"error\":\"not found\"}"};
}

std::string ShowEngine::resolve_linked_text_locked(std::string_view input) const {
    std::string out(input);
    if (out.find('{') == std::string::npos) return out;

    replace_all(out, "{clock:12h}", current_clock_string(false));
    replace_all(out, "{clock:24h}", current_clock_string(true));

    auto timers = db_.list_timers();
    for (const auto& t : timers) {
        int32_t cur = 0;
        bool overrun = false;
        PrezentTimerState st = PREZENT_TIMER_STOPPED;
        const std::string fmt = format_timer_locked(t, cur, overrun, st);
        replace_all(out, "{timer:" + t.id + "}", fmt);
        if (t.id == "timer_countdown") replace_all(out, "{timer:countdown}", fmt);
        if (t.id == "timer_sermon") replace_all(out, "{timer:sermon}", fmt);
    }

    if (!state_.live_item_id.empty() && state_.live_slide_index >= 0) {
        auto slides = db_.list_item_slides(state_.live_item_id);
        const size_t idx = static_cast<size_t>(state_.live_slide_index);
        if (idx < slides.size()) replace_all(out, "{slide:current}", slides[idx].plain_text);
        if (idx + 1 < slides.size()) replace_all(out, "{slide:next}", slides[idx + 1].plain_text);
        if (auto title = db_.get_item_title(state_.live_item_id)) {
            replace_all(out, "{scripture:ref}", *title);
        }
    }
    return out;
}

std::string ShowEngine::resolve_linked_text(std::string_view input) const {
    std::lock_guard<std::mutex> lock(mu_);
    return resolve_linked_text_locked(input);
}

std::optional<db::ScriptureLookupResult> ShowEngine::lookup_scripture(std::string_view bible_abbrev, std::string_view query) const {
    auto parsed = scripture::parse_reference(query);
    if (!parsed) return std::nullopt;
    std::lock_guard<std::mutex> lock(mu_);
    return db_.lookup_scripture(bible_abbrev, *parsed);
}

std::vector<db::ScriptureSearchHitRecord> ShowEngine::search_scripture_keyword(std::string_view bible_abbrev, std::string_view keyword_query, int32_t max_hits) const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.search_scripture_keyword(bible_abbrev, keyword_query, max_hits);
}

std::vector<scripture::ScriptureSuggestion> ShowEngine::suggest_scripture(std::string_view bible_abbrev, std::string_view query, int32_t max_suggestions) const {
    std::lock_guard<std::mutex> lock(mu_);
    return scripture::suggest_scripture(db_, bible_abbrev, query, max_suggestions);
}

std::optional<std::string> ShowEngine::add_scripture_to_schedule(std::string_view bible_abbrev, std::string_view query, int32_t insert_index) {
    auto parsed = scripture::parse_reference(query);
    if (!parsed) return std::nullopt;
    std::lock_guard<std::mutex> lock(mu_);
    auto lookup = db_.lookup_scripture(bible_abbrev, *parsed);
    if (!lookup) return std::nullopt;
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return db_.insert_scripture_into_schedule(state_.active_schedule_id, *lookup, insert_index);
}

scripture::BibleImportReport ShowEngine::import_bible_file(const std::string& path, std::string_view abbrev_override, std::string_view name_override) {
    std::lock_guard<std::mutex> lock(mu_);
    return scripture::import_bible_from_path(db_, path, abbrev_override, name_override);
}

importers::MigrationImportReport ShowEngine::import_propresenter_workspace(const std::string& root_dir) {
    std::lock_guard<std::mutex> lock(mu_);
    return importers::import_propresenter_workspace(db_, root_dir);
}

importers::MigrationImportReport ShowEngine::import_easyworship_workspace(const std::string& root_dir) {
    std::lock_guard<std::mutex> lock(mu_);
    return importers::import_easyworship_workspace(db_, root_dir);
}

importers::FormatImportReport ShowEngine::import_format_file(const std::string& file_path) {
    // Stream multi-GB .pptx ZIP64 media extraction completely OUTSIDE mu_ so live 120 Hz rendering never stalls!
    if (importers::is_pptx_zip_file(file_path)) {
        const auto unpacked = importers::unpack_pptx_presentation(file_path);
        std::lock_guard<std::mutex> lock(mu_);
        return importers::commit_unpacked_pptx(db_, unpacked);
    }
    std::lock_guard<std::mutex> lock(mu_);
    return importers::import_ecosystem_format_file(db_, file_path);
}

bundle::BundleReport ShowEngine::export_pztpkg(const std::string& dest_path, bool include_media) const {
    bundle::PreparedPztpkgExport prep;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
        prep = bundle::prepare_schedule_pztpkg(db_, sched_id, include_media);
    }
    // Stream multi-GB media into ZIP64 .pztpkg completely OUTSIDE mu_!
    return bundle::write_prepared_pztpkg(prep, dest_path);
}

bundle::BundleReport ShowEngine::import_pztpkg(const std::string& src_path, const std::string& media_extract_dir) {
    // Unpack & stream multi-GB media completely OUTSIDE mu_!
    const auto unpacked = bundle::unpack_pztpkg_archive(src_path, media_extract_dir);
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return bundle::commit_unpacked_pztpkg(db_, state_.active_schedule_id, unpacked);
}

std::vector<db::CcliUsageRecord> ShowEngine::list_ccli_usage() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_ccli_usage();
}

bool ShowEngine::export_ccli_report(const std::string& dest_path, std::string_view format_csv_or_json) const {
    std::lock_guard<std::mutex> lock(mu_);
    return ecosystem::export_ccli_report(db_, dest_path, format_csv_or_json);
}

ecosystem::PcoSyncReport ShowEngine::import_pco_plan_json(std::string_view pco_json) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return ecosystem::import_pco_plan_json(db_, state_.active_schedule_id, pco_json);
}

scripture::BibleImportReport ShowEngine::ingest_byok_bible_json(
    std::string_view provider, std::string_view bible_abbrev, std::string_view response_json) {
    std::lock_guard<std::mutex> lock(mu_);
    return ecosystem::ingest_byok_bible_json(db_, provider, bible_abbrev, response_json);
}

PrezentScreenWarpConfig ShowEngine::get_screen_warp(const std::string& screen_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string key = screen_id.empty() ? active_preview_screen_id_ : screen_id;
    if (auto it = warp_cache_.find(key); it != warp_cache_.end()) {
        return it->second;
    }
    const auto cfg = db_.get_screen_warp(key);
    warp_cache_[key] = cfg;
    return cfg;
}

PrezentStatus ShowEngine::set_screen_warp(const PrezentScreenWarpConfig& cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_.upsert_screen_warp(cfg)) return PREZENT_ERR_INVALID_ARG;
    const std::string key = cfg.screen_id[0] ? std::string(cfg.screen_id) : active_preview_screen_id_;
    warp_cache_[key] = cfg;
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::reset_screen_warp(const std::string& screen_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string key = screen_id.empty() ? active_preview_screen_id_ : screen_id;
    if (!db_.reset_screen_warp(key)) return PREZENT_ERR_INVALID_ARG;
    warp_cache_.erase(key);
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::start_program_recording(const std::string& output_mp4_path, uint32_t bitrate_kbps, bool use_hevc) {
    if (output_mp4_path.empty()) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    recording_path_ = output_mp4_path;
    video_bitrate_kbps_ = bitrate_kbps > 0 ? bitrate_kbps : 8000;
    use_hevc_ = use_hevc;
    recorded_frames_ = 0;
    is_recording_ = true;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::stop_program_recording() {
    std::lock_guard<std::mutex> lock(mu_);
    is_recording_ = false;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_rtmp_stream(bool enabled, const std::string& rtmp_url, uint32_t bitrate_kbps) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!enabled) {
        is_streaming_rtmp_ = false;
        return PREZENT_OK;
    }
    if (rtmp_url.rfind("rtmp://", 0) != 0 && rtmp_url.rfind("rtmps://", 0) != 0) {
        return PREZENT_ERR_INVALID_ARG;
    }
    rtmp_url_ = rtmp_url;
    if (bitrate_kbps > 0) video_bitrate_kbps_ = bitrate_kbps;
    is_streaming_rtmp_ = true;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::report_recorded_frame() {
    std::lock_guard<std::mutex> lock(mu_);
    if (is_recording_) ++recorded_frames_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_live_captions_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    live_captions_enabled_ = enabled;
    if (!enabled) caption_buffer_.clear();
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::push_live_caption(std::string_view text, bool is_final) {
    std::lock_guard<std::mutex> lock(mu_);
    caption_buffer_.push(text, is_final);
    if (live_captions_enabled_) {
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MESSAGES);
        ++revision_;
    }
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_locale(std::string_view locale_code) {
    if (locale_code.empty()) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    active_locale_ = std::string(locale_code.substr(0, 15));
    return PREZENT_OK;
}

std::string ShowEngine::translate_ui_key(std::string_view key) const {
    std::lock_guard<std::mutex> lock(mu_);
    return production::translate_ui_key(active_locale_, key);
}

PrezentStatus ShowEngine::load_plugin(const std::string& library_path) {
    PrezentPluginHostApi api{};
    api.api_version = PREZENT_PLUGIN_API_VERSION;
    api.host_context = this;
    api.log_info = [](void*, const char*, const char*) {};
    api.trigger_macro = [](void* ctx, const char* macro_id) -> int32_t {
        if (!ctx || !macro_id) return 1;
        return static_cast<int32_t>(static_cast<ShowEngine*>(ctx)->trigger_macro(macro_id));
    };
    api.push_live_caption = [](void* ctx, const char* text, uint8_t is_final) -> int32_t {
        if (!ctx || !text) return 1;
        return static_cast<int32_t>(static_cast<ShowEngine*>(ctx)->push_live_caption(text, is_final != 0));
    };
    return plugin_host_.load_plugin(library_path, api) ? PREZENT_OK : PREZENT_ERR_IO;
}

std::vector<plugins::LoadedPluginInfo> ShowEngine::list_plugins() const {
    return plugin_host_.list_plugins();
}

PrezentProductionStatus ShowEngine::production_status() const {
    std::lock_guard<std::mutex> lock(mu_);
    PrezentProductionStatus st{};
    st.is_recording = is_recording_ ? 1 : 0;
    st.is_streaming_rtmp = is_streaming_rtmp_ ? 1 : 0;
    st.live_captions_enabled = live_captions_enabled_ ? 1 : 0;
    st.locale_is_rtl = production::is_rtl_locale(active_locale_) ? 1 : 0;
    st.recorded_frames = recorded_frames_;
    st.video_bitrate_kbps = video_bitrate_kbps_;
    st.use_hevc = use_hevc_ ? 1 : 0;
    st.loaded_plugins_count = plugin_host_.plugin_count();
    copy_str(st.active_locale, sizeof(st.active_locale), active_locale_);
    copy_str(st.recording_path, sizeof(st.recording_path), recording_path_);
    copy_str(st.rtmp_url, sizeof(st.rtmp_url), rtmp_url_);
    copy_str(st.active_caption_text, sizeof(st.active_caption_text), caption_buffer_.formatted_two_line_window());
    return st;
}

importers::FormatImportReport ShowEngine::import_smart_paste(std::string_view raw_text, bool add_to_schedule) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return ecosystem::import_smart_song_paste(db_, state_.active_schedule_id, raw_text, add_to_schedule);
}

std::optional<std::string> ShowEngine::import_online_song_hit(const PrezentOnlineSongHit& hit, bool add_to_schedule) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return ecosystem::import_online_song_hit(db_, state_.active_schedule_id, hit, add_to_schedule);
}

int32_t ShowEngine::seed_public_domain_hymnal() {
    std::lock_guard<std::mutex> lock(mu_);
    return ecosystem::seed_public_domain_hymnal(db_);
}

std::vector<PrezentBibleTranslationSummary> ShowEngine::list_bible_translations() const {
    std::lock_guard<std::mutex> lock(mu_);
    return ecosystem::list_bible_translations(db_);
}

scripture::BibleImportReport ShowEngine::ingest_scripture_paste(
    std::string_view bible_abbrev, std::string_view reference_hint, std::string_view raw_text) {
    std::lock_guard<std::mutex> lock(mu_);
    return ecosystem::ingest_scripture_paste(db_, bible_abbrev, reference_hint, raw_text);
}

std::optional<std::string> ShowEngine::save_edited_song(
    std::string_view title,
    std::string_view author,
    std::string_view copyright,
    std::string_view ccli_number,
    std::string_view source_origin,
    std::string_view lyrics_text,
    int32_t max_lines_per_slide,
    bool add_to_schedule) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return ecosystem::save_edited_song(
        db_, state_.active_schedule_id, title, author, copyright, ccli_number,
        source_origin, lyrics_text, max_lines_per_slide, add_to_schedule);
}

bool ShowEngine::has_deterministic_text_engine() const {
    std::lock_guard<std::mutex> lock(mu_);
    return text_renderer_.is_available();
}

layout::RenderedBitmap ShowEngine::render_slide_bitmap(std::string_view main_text, std::string_view reference_footer, uint32_t width, uint32_t height) {
    std::lock_guard<std::mutex> lock(mu_);
    layout::SlideRenderStyle style;
    style.width = width;
    style.height = height;
    style.base_font_size = std::max(28.0f, static_cast<float>(height) * 0.062f);
    style.min_font_size = std::max(18.0f, static_cast<float>(height) * 0.028f);
    return text_renderer_.render_slide(main_text, reference_footer, style);
}

layout::RenderedBitmap ShowEngine::render_styled_overlay_bitmap(const PrezentRenderSnapshot& snap, uint32_t width, uint32_t height) {
    std::lock_guard<std::mutex> lock(mu_);
    return text_renderer_.render_styled_overlay(snap, width, height);
}

std::string ShowEngine::active_look_id_locked() const {
    for (const auto& l : db_.list_looks()) {
        if (l.is_active) return l.id;
    }
    return "look_worship";
}

PrezentRenderSnapshot ShowEngine::build_snapshot_locked(std::string_view screen_id_in) const {
    const std::string screen_id = screen_id_in.empty() ? active_preview_screen_id_ : std::string(screen_id_in);
    const std::string look_id = active_look_id_locked();

    uint32_t look_mask = PREZENT_LAYER_ALL;
    PrezentThemeLayoutStyle theme_style = PREZENT_THEME_FULLSCREEN;
    bool transparent_bg = false;

    if (auto rule = db_.get_look_rule(look_id, screen_id)) {
        look_mask = rule->layers_mask;
        if (!rule->override_theme_id.empty()) {
            if (auto theme = db_.get_theme(rule->override_theme_id)) {
                theme_style = theme->layout_style;
                transparent_bg = theme->transparent_bg;
            }
        }
    }

    PrezentRenderSnapshot snap{};
    snap.frame_revision = revision_;
    snap.media_revision = media_revision_;
    snap.workspace_mode = state_.workspace_mode;
    snap.is_blackout = state_.is_blackout;
    snap.is_logo_active = state_.is_logo_active;
    snap.transition_duration_ms = transition_duration_ms_;
    snap.theme_style = theme_style;
    snap.transparent_background = transparent_bg;
    snap.mask_enabled = mask_enabled_;
    copy_str(snap.screen_id, sizeof(snap.screen_id), screen_id);
    copy_str(snap.active_look_id, sizeof(snap.active_look_id), look_id);

    snap.bg_r = 0.043137f;
    snap.bg_g = 0.050980f;
    snap.bg_b = 0.070588f;
    snap.bg_a = transparent_bg ? 0.0f : 1.0f;

    uint32_t active_mask = transparent_bg ? PREZENT_LAYER_NONE : PREZENT_LAYER_SCREEN_COLOR;

    // Layer 2: Live Video Input (Camera / Capture / NDI)
    if (live_video_input_enabled_ && (state_.cleared_layers_mask & PREZENT_LAYER_VIDEO_INPUT) == 0) {
        active_mask |= PREZENT_LAYER_VIDEO_INPUT;
    }

    // Layer 3: Media
    if (!state_.active_media_path.empty() && (state_.cleared_layers_mask & PREZENT_LAYER_MEDIA) == 0) {
        copy_str(snap.active_media_path, sizeof(snap.active_media_path), state_.active_media_path);
        active_mask |= PREZENT_LAYER_MEDIA;
    }

    // Layer 4: Slide
    copy_str(snap.live_item_id, sizeof(snap.live_item_id), state_.live_item_id);
    snap.live_slide_index = state_.live_slide_index;
    if (!state_.is_blackout && !state_.is_logo_active &&
        !state_.live_item_id.empty() && state_.live_slide_index >= 0 &&
        (state_.cleared_layers_mask & PREZENT_LAYER_SLIDE) == 0) {
        auto slides = db_.list_item_slides(state_.live_item_id);
        if (static_cast<size_t>(state_.live_slide_index) < slides.size()) {
            const auto& sl = slides[static_cast<size_t>(state_.live_slide_index)];
            active_mask |= PREZENT_LAYER_SLIDE;
            copy_str(snap.live_group_label, sizeof(snap.live_group_label), sl.group_label);
            copy_str(snap.live_slide_text, sizeof(snap.live_slide_text), resolve_linked_text_locked(sl.plain_text));
            if (auto title = db_.get_item_title(state_.live_item_id)) {
                copy_str(snap.live_reference, sizeof(snap.live_reference), *title);
            }
        }
    }

    // Layer 5: Announcements
    if (!announcement_text_.empty() && (state_.cleared_layers_mask & PREZENT_LAYER_ANNOUNCEMENTS) == 0) {
        copy_str(snap.announcement_text, sizeof(snap.announcement_text), resolve_linked_text_locked(announcement_text_));
        active_mask |= PREZENT_LAYER_ANNOUNCEMENTS;
    }

    // Layer 6: Props (join active props with linked-text token resolution!)
    if ((state_.cleared_layers_mask & PREZENT_LAYER_PROPS) == 0) {
        std::string combined_props;
        for (const auto& p : db_.list_props()) {
            if (!p.is_active) continue;
            if (!combined_props.empty()) combined_props += "  •  ";
            combined_props += resolve_linked_text_locked(p.text_content);
        }
        if (!combined_props.empty()) {
            copy_str(snap.active_props_text, sizeof(snap.active_props_text), combined_props);
            active_mask |= PREZENT_LAYER_PROPS;
        }
    }

    // Layer 7: Real-Time Messages (Nursery Alert takes priority; falls back to Live Captions when enabled)
    if ((state_.cleared_layers_mask & PREZENT_LAYER_MESSAGES) == 0) {
        const bool expired = has_message_expiry_ && (std::chrono::steady_clock::now() >= message_expires_at_);
        if (!active_message_text_.empty() && !expired) {
            copy_str(snap.active_message_text, sizeof(snap.active_message_text), resolve_linked_text_locked(active_message_text_));
            active_mask |= PREZENT_LAYER_MESSAGES;
        } else if (live_captions_enabled_) {
            const std::string cap = caption_buffer_.formatted_two_line_window();
            if (!cap.empty()) {
                copy_str(snap.active_message_text, sizeof(snap.active_message_text), cap);
                active_mask |= PREZENT_LAYER_MESSAGES;
            }
        }
    }

    // Layer 8: Mask
    if (mask_enabled_ && (state_.cleared_layers_mask & PREZENT_LAYER_MASK) == 0) {
        active_mask |= PREZENT_LAYER_MASK;
    }

    // Apply per-screen Audience Look routing mask!
    snap.active_layers_mask = (active_mask & look_mask) & ~state_.cleared_layers_mask;

    // Preview deck snapshot
    copy_str(snap.preview_item_id, sizeof(snap.preview_item_id), state_.preview_item_id);
    snap.preview_slide_index = state_.preview_slide_index;
    if (!state_.preview_item_id.empty() && state_.preview_slide_index >= 0) {
        auto slides = db_.list_item_slides(state_.preview_item_id);
        if (static_cast<size_t>(state_.preview_slide_index) < slides.size()) {
            copy_str(snap.preview_slide_text, sizeof(snap.preview_slide_text),
                     slides[static_cast<size_t>(state_.preview_slide_index)].plain_text);
        }
    }
    return snap;
}

PrezentRenderSnapshot ShowEngine::render_snapshot() const {
    std::lock_guard<std::mutex> lock(mu_);
    return build_snapshot_locked(active_preview_screen_id_);
}

PrezentRenderSnapshot ShowEngine::render_snapshot_for_screen(std::string_view screen_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    return build_snapshot_locked(screen_id);
}

void ShowEngine::set_transition_duration_ms(uint32_t duration_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    transition_duration_ms_ = std::min<uint32_t>(duration_ms, 5000u);
}

uint32_t ShowEngine::transition_duration_ms() const {
    std::lock_guard<std::mutex> lock(mu_);
    return transition_duration_ms_;
}

void ShowEngine::persist_journal_locked() {
    db_.save_journal(state_);
}

} // namespace prezent::show
