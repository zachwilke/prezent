#include "show/show_engine.hpp"

#include "importers/common/path_utf8.hpp"
#include "importers/common/utf8_sanitize.hpp"
#include "music/chord_transposer.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace prezent::show {

namespace {

void copy_str(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t n = importers::utf8_truncated_length(src, cap - 1);  // never cut a UTF-8 sequence in half
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string format_mm_ss(int32_t total_sec) {
    const bool neg = total_sec < 0;
    const int64_t abs_s = neg ? -int64_t{total_sec} : int64_t{total_sec};  // -INT32_MIN overflows int32
    const int32_t mins = static_cast<int32_t>(abs_s / 60);
    const int32_t secs = static_cast<int32_t>(abs_s % 60);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%s%02d:%02d", neg ? "-" : "", mins, secs);
    return std::string(buf);
}

// Integer payload of a stored macro action. atoi() is undefined for text that does not fit an
// int; strtol saturates, and the result is then pinned to int32.
int32_t payload_int(const std::string& payload) {
    return static_cast<int32_t>(std::clamp<long long>(std::strtoll(payload.c_str(), nullptr, 10), INT32_MIN, INT32_MAX));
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

std::atomic<int64_t> g_wall_clock_offset_ms{0};  // see testing::set_wall_clock_offset_ms()

int64_t wall_clock_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count() + g_wall_clock_offset_ms.load();
}

// The service date for CCLI reporting: the venue's LOCAL calendar day, taken when a song is shown
// rather than when its usage row finally reaches the disk. (UTC would file a Sunday-evening
// service in the Americas under Monday.)
std::string service_date_string(int64_t wall_ms) {
    const std::time_t t = static_cast<std::time_t>(wall_ms / 1000);
    std::tm utc{};
#ifdef _WIN32
    localtime_s(&utc, &t);
#else
    localtime_r(&t, &utc);
#endif
    char buf[16]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &utc);
    return buf;
}

// How often the retry thread re-checks a database that another connection has write-locked, and
// how long it backs off when the lock is free but the write still fails (disk full, I/O error).
constexpr auto kLockedRetryInterval = std::chrono::milliseconds(250);
constexpr auto kFailedRetryInterval = std::chrono::seconds(5);
// Restored journal values are untrusted: keep timer arithmetic far away from overflow.
constexpr int64_t kMaxRestoredTimerMs = 7LL * 24 * 3600 * 1000;
constexpr size_t kMaxCachedSlideDecks = 64;
// The most verses one upsert may write in a single transaction under mu_ (about a millisecond).
constexpr size_t kMaxVersesUnderEngineLock = 256;

std::string trim_copy(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

std::string lower_ascii_copy(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    }
    return out;
}

std::vector<std::string> split_csv_groups(std::string_view csv) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= csv.size()) {
        const size_t comma = csv.find(',', start);
        const size_t end = (comma == std::string_view::npos) ? csv.size() : comma;
        std::string item = trim_copy(csv.substr(start, end - start));
        if (!item.empty()) out.push_back(std::move(item));
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    return out;
}

std::string join_csv_groups(const std::vector<std::string>& groups) {
    std::string out;
    for (size_t i = 0; i < groups.size(); ++i) {
        if (i > 0) out += ",";
        out += groups[i];
    }
    return out;
}

bool parse_hex_rgb_norm(std::string_view hex, float& r, float& g, float& b) {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    if (hex.size() != 6 && hex.size() != 8) return false;
    auto nib = [](char c, bool& ok) -> uint8_t {
        if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(10 + (c - 'a'));
        if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(10 + (c - 'A'));
        ok = false;
        return 0;
    };
    bool ok = true;
    const uint8_t rv = static_cast<uint8_t>((nib(hex[0], ok) << 4) | nib(hex[1], ok));
    const uint8_t gv = static_cast<uint8_t>((nib(hex[2], ok) << 4) | nib(hex[3], ok));
    const uint8_t bv = static_cast<uint8_t>((nib(hex[4], ok) << 4) | nib(hex[5], ok));
    if (!ok) return false;
    r = static_cast<float>(rv) / 255.0f;
    g = static_cast<float>(gv) / 255.0f;
    b = static_cast<float>(bv) / 255.0f;
    return true;
}

PrezentThemeConfig theme_record_to_config(const db::ThemeRecord& rec) {
    PrezentThemeConfig cfg{};
    copy_str(cfg.id, sizeof(cfg.id), rec.id);
    copy_str(cfg.name, sizeof(cfg.name), rec.name);
    cfg.layout_style = rec.layout_style;
    cfg.text_align = rec.text_align;
    cfg.vertical_align = rec.vertical_align;
    cfg.font_weight = rec.font_weight;
    cfg.font_size_ratio = rec.font_size_ratio;
    cfg.line_spacing_ratio = rec.line_spacing_ratio;
    cfg.box_x = rec.box_x;
    cfg.box_y = rec.box_y;
    cfg.box_w = rec.box_w;
    cfg.box_h = rec.box_h;
    cfg.outline_width = rec.outline_width;
    cfg.shadow_offset_x = rec.shadow_offset_x;
    cfg.shadow_offset_y = rec.shadow_offset_y;
    cfg.transparent_bg = rec.transparent_bg ? 1 : 0;
    cfg.draw_shadow = rec.draw_shadow ? 1 : 0;
    cfg.uppercase = rec.uppercase ? 1 : 0;
    copy_str(cfg.font_family, sizeof(cfg.font_family), rec.font_family);
    copy_str(cfg.text_color, sizeof(cfg.text_color), rec.text_color);
    copy_str(cfg.outline_color, sizeof(cfg.outline_color), rec.outline_color);
    copy_str(cfg.shadow_color, sizeof(cfg.shadow_color), rec.shadow_color);
    copy_str(cfg.scrim_color, sizeof(cfg.scrim_color), rec.scrim_color);
    copy_str(cfg.background_color, sizeof(cfg.background_color), rec.background_color);
    copy_str(cfg.background_media_path, sizeof(cfg.background_media_path), rec.background_media_path);
    cfg.secondary_font_size_ratio = (rec.secondary_font_size_ratio >= 0.015f && rec.secondary_font_size_ratio <= 0.20f)
        ? rec.secondary_font_size_ratio
        : 0.044f;
    copy_str(cfg.secondary_text_color, sizeof(cfg.secondary_text_color),
             rec.secondary_text_color.empty() ? "#67E8F9" : rec.secondary_text_color);
    return cfg;
}

db::ThemeRecord theme_config_to_record(const PrezentThemeConfig& cfg) {
    auto field = [](const char* buf, size_t cap) -> std::string {
        return std::string(buf, strnlen(buf, cap));
    };
    db::ThemeRecord rec;
    rec.id = field(cfg.id, sizeof(cfg.id));
    rec.name = trim_copy(field(cfg.name, sizeof(cfg.name)));
    rec.layout_style = cfg.layout_style;
    rec.text_align = cfg.text_align;
    rec.vertical_align = cfg.vertical_align;
    rec.font_weight = (cfg.font_weight > 0) ? cfg.font_weight : 700;
    rec.font_size_ratio = (cfg.font_size_ratio > 0.005f) ? cfg.font_size_ratio : 0.062f;
    rec.line_spacing_ratio = (cfg.line_spacing_ratio > 0.5f) ? cfg.line_spacing_ratio : 1.28f;
    rec.box_x = cfg.box_x;
    rec.box_y = cfg.box_y;
    rec.box_w = (cfg.box_w > 0.05f) ? cfg.box_w : 0.82f;
    rec.box_h = (cfg.box_h > 0.05f) ? cfg.box_h : 0.76f;
    rec.outline_width = std::max(0.0f, cfg.outline_width);
    rec.shadow_offset_x = cfg.shadow_offset_x;
    rec.shadow_offset_y = cfg.shadow_offset_y;
    rec.transparent_bg = cfg.transparent_bg != 0;
    rec.draw_shadow = cfg.draw_shadow != 0;
    rec.uppercase = cfg.uppercase != 0;
    rec.font_family = field(cfg.font_family, sizeof(cfg.font_family));
    if (rec.font_family.empty()) rec.font_family = "System Sans";
    rec.text_color = field(cfg.text_color, sizeof(cfg.text_color));
    if (rec.text_color.empty()) rec.text_color = "#F8FAFC";
    rec.outline_color = field(cfg.outline_color, sizeof(cfg.outline_color));
    if (rec.outline_color.empty()) rec.outline_color = "#000000";
    rec.shadow_color = field(cfg.shadow_color, sizeof(cfg.shadow_color));
    if (rec.shadow_color.empty()) rec.shadow_color = "#000000B8";
    rec.scrim_color = field(cfg.scrim_color, sizeof(cfg.scrim_color));
    if (rec.scrim_color.empty()) rec.scrim_color = "#00000000";
    rec.background_color = field(cfg.background_color, sizeof(cfg.background_color));
    if (rec.background_color.empty()) rec.background_color = "#0B0D12";
    rec.background_media_path = field(cfg.background_media_path, sizeof(cfg.background_media_path));
    rec.secondary_font_size_ratio = (cfg.secondary_font_size_ratio >= 0.015f && cfg.secondary_font_size_ratio <= 0.20f)
        ? cfg.secondary_font_size_ratio
        : 0.044f;
    rec.secondary_text_color = field(cfg.secondary_text_color, sizeof(cfg.secondary_text_color));
    if (rec.secondary_text_color.empty()) rec.secondary_text_color = "#67E8F9";
    return rec;
}

} // namespace

void testing::set_wall_clock_offset_ms(int64_t offset_ms) { g_wall_clock_offset_ms = offset_ms; }

namespace {
// Database writes that failed inside ShowEngine calls made on this thread. Per thread, so a
// caller is not confused by the retry writer's or another thread's failures.
thread_local uint32_t t_storage_failures = 0;

// Runs one database write (mu_ held) and notes on this thread whether it failed.
template <class Fn>
auto noting_write_failure(const db::Database& db, Fn&& write) {
    const int32_t failures = db.failed_write_count();
    auto result = write();
    if (db.failed_write_count() != failures) ++t_storage_failures;
    return result;
}
} // namespace

// Importer writes reach db_ one call at a time under mu_. Parsing an import (seconds for a large
// or hostile file) therefore never holds the lock that render snapshots and live actions need.
// A whole Bible is the one write too large for that (31,000 verses kept mu_ for over 100 ms): on
// an on-disk library it goes through Database::store_bible_verses_detached(), without mu_.
class ShowEngine::LockedImportSink final : public db::ImportSink {
public:
    explicit LockedImportSink(ShowEngine& engine) : engine_(engine) {}

    std::optional<std::string> import_song_item(
        const std::string& library_name, const std::string& title, const std::string& author,
        const std::string& copyright, const std::string& ccli_number, const std::string& source_origin,
        const std::vector<db::SlideInput>& slides) override {
        std::lock_guard<std::mutex> lock(engine_.mu_);
        return noting_write_failure(engine_.db_, [&] { return engine_.db_.import_song_item(library_name, title, author, copyright, ccli_number, source_origin, slides); });
    }
    std::optional<std::string> find_item_id_by_ccli(const std::string& ccli_number) const override {
        std::lock_guard<std::mutex> lock(engine_.mu_);
        return engine_.db_.find_item_id_by_ccli(ccli_number);
    }
    bool add_item_to_schedule(const std::string& schedule_id, const std::string& item_id, int32_t insert_index) override {
        std::lock_guard<std::mutex> lock(engine_.mu_);
        return noting_write_failure(engine_.db_, [&] { return engine_.db_.add_item_to_schedule(schedule_id, item_id, insert_index); });
    }
    bool upsert_theme(const db::ThemeRecord& theme) override {
        std::lock_guard<std::mutex> lock(engine_.mu_);
        const bool ok = noting_write_failure(engine_.db_, [&] { return engine_.db_.upsert_theme(theme); });
        if (ok) engine_.invalidate_render_cache_locked();
        return ok;
    }
    std::optional<std::string> upsert_prop(const db::PropRecord& prop) override {
        std::lock_guard<std::mutex> lock(engine_.mu_);
        auto id = noting_write_failure(engine_.db_, [&] { return engine_.db_.upsert_prop(prop); });
        if (id) engine_.invalidate_render_cache_locked();
        return id;
    }
    bool upsert_stage_layout(const db::StageLayoutRecord& layout) override {
        std::lock_guard<std::mutex> lock(engine_.mu_);
        const bool ok = noting_write_failure(engine_.db_, [&] { return engine_.db_.upsert_stage_layout(layout); });
        if (ok) engine_.invalidate_render_cache_locked();
        return ok;
    }
    int32_t import_bible_verses(
        const std::string& abbreviation, const std::string& name, const std::string& language,
        const std::string& license, const std::string& copyright_notice,
        const std::vector<db::BibleVerseInput>& verses) override {
        return store_bible_verses(abbreviation, name, language, license, copyright_notice, verses, true);
    }
    int32_t upsert_bible_verses_incremental(
        const std::string& abbreviation, const std::string& name, const std::string& language,
        const std::string& license, const std::string& copyright_notice,
        const std::vector<db::BibleVerseInput>& verses) override {
        return store_bible_verses(abbreviation, name, language, license, copyright_notice, verses, false);
    }

private:
    int32_t store_bible_verses(
        const std::string& abbreviation, const std::string& name, const std::string& language,
        const std::string& license, const std::string& copyright_notice,
        const std::vector<db::BibleVerseInput>& verses, bool replace_existing) {
        // One Bible write at a time: a detached import swaps a translation's verses wholesale, and
        // an upsert that slipped in while it was running would be swapped away with the old ones.
        std::lock_guard<std::mutex> one_at_a_time(engine_.bible_write_mu_);
        // Replacing also deletes the previous verses, however few the new ones are.
        const bool brief = !replace_existing && verses.size() <= kMaxVersesUnderEngineLock;
        if (brief || engine_.db_.is_in_memory()) {  // an in-memory library has no second connection
            std::lock_guard<std::mutex> lock(engine_.mu_);
            return noting_write_failure(engine_.db_, [&] {
                return replace_existing
                    ? engine_.db_.import_bible_verses(abbreviation, name, language, license, copyright_notice, verses)
                    : engine_.db_.upsert_bible_verses_incremental(abbreviation, name, language, license, copyright_notice, verses);
            });
        }
        // Between two of its transactions the import queues for mu_ once: an engine call that is
        // waiting for the import's current transaction then always gets the write lock next.
        bool storage_failed = false;
        const int32_t stored = engine_.db_.store_bible_verses_detached(
            abbreviation, name, language, license, copyright_notice, verses, replace_existing,
            [this] { std::lock_guard<std::mutex> turn(engine_.mu_); }, &storage_failed);
        if (storage_failed) {
            ++t_storage_failures;
            std::lock_guard<std::mutex> lock(engine_.mu_);
            engine_.db_.note_external_write_error(SQLITE_IOERR, "detached Bible import failed to write to the library");
            engine_.persist_cv_.notify_one();
        }
        if (stored > 0) {
            std::lock_guard<std::mutex> lock(engine_.mu_);
            ++engine_.revision_;  // UIs polling the revision re-read the translation list
        }
        return stored;
    }

    ShowEngine& engine_;
};

uint32_t ShowEngine::storage_failures_on_this_thread() {
    return t_storage_failures;
}

ShowEngine::~ShowEngine() {
    // Ask any detached Bible import to stop promptly so teardown never blocks up to 10 s.
    db_.request_cancel_detached();
    midi_engine_.stop_os_ports();
    stage_server_.stop();
    pco_oauth_listener_.stop();
    // Shut plugins down while every member they can reach through the host API is still alive
    // (member destruction order would otherwise tear down caption/state members first).
    plugin_host_.unload_all();
    // Nothing can queue a write any more: stop the retry thread, then drain external locks.
    {
        std::lock_guard<std::mutex> lock(mu_);
        persist_stop_ = true;
    }
    persist_cv_.notify_all();
    if (persist_thread_.joinable()) persist_thread_.join();
    // Acquire outer locks in canonical lock order before flushing & letting members destruct.
    std::scoped_lock<std::mutex, std::mutex, std::mutex, std::mutex, std::mutex> shutdown_locks(
        bible_write_mu_, pptx_import_mu_, ndi_mu_, text_mu_, mu_);
    if (has_deferred_writes_locked()) {
        // The show is over, so waiting a little is now cheaper than losing the journal.
        db_.set_busy_timeout_ms(2000);
        flush_deferred_writes_locked();
    }
}

bool ShowEngine::initialize(const std::string& db_path) {
    std::string media_dir;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!db_.open(db_path)) {
            init_error_ = db_.open_error();
            init_error_code_ = db_.open_error_code();
            return false;
        }
        reload_runtime_state_from_db_locked();
        media_dir = media_dir_locked();
    }
    // Imported PPTX graphics must live next to the library, not in a temp directory the OS purges.
    importers::set_media_cache_root(importers::path_from_utf8(media_dir));
    if (!persist_thread_.joinable()) persist_thread_ = std::thread([this] { persist_retry_loop(); });
    midi_engine_.set_action_callback([this](const io::MidiActionCommand& cmd) {
        this->handle_midi_action(cmd);
    });
    midi_engine_.start_os_ports();
    return true;
}

void ShowEngine::reload_runtime_state_from_db_locked() {
    state_ = db::JournalState{};
    announcement_text_.clear();
    mask_enabled_ = false;
    live_video_input_enabled_ = false;
    active_message_text_.clear();
    has_message_expiry_ = false;
    runtime_timers_.clear();
    warp_cache_.clear();
    slide_cache_.clear();
    effective_slide_cache_.clear();
    slide_cache_epoch_ = 0;
    cached_item_titles_.clear();
    cached_item_meta_.clear();
    stage_message_.clear();
    live_captions_enabled_ = false;
    transition_duration_ms_ = 220;
    active_locale_ = "en";
    copyright_config_ = PrezentCopyrightConfig{PREZENT_COPYRIGHT_FIRST_SLIDE, 0.022f, 1, 1, 1, 1, ""};
    journal_dirty_ = false;
    pending_ccli_.clear();
    props_sync_pending_ = false;
    settings_dirty_ = false;
    unsaved_remote_token_.clear();

    if (auto journal = db_.load_journal()) {
        state_ = *journal;
        // Never trust restored integers verbatim (hand-edited or damaged journal row).
        state_.cleared_layers_mask &= static_cast<uint32_t>(PREZENT_LAYER_ALL);
        if (state_.active_schedule_id.empty() || !db_.schedule_exists(state_.active_schedule_id)) {
            state_.active_schedule_id = db_.get_default_schedule_id();
        }
        const auto clamp_index = [this](const std::string& item_id, int32_t index) -> int32_t {
            if (item_id.empty() || index < 0) return -1;
            const auto count = effective_slides_locked(item_id)->size();
            return static_cast<size_t>(index) < count ? index : -1;
        };
        state_.live_slide_index = clamp_index(state_.live_item_id, state_.live_slide_index);
        if (state_.live_slide_index < 0) state_.live_item_id.clear();
        state_.preview_slide_index = clamp_index(state_.preview_item_id, state_.preview_slide_index);
        if (state_.preview_slide_index < 0) state_.preview_item_id.clear();

        // Output state that used to be lost by a crash: what is on screen must come back.
        announcement_text_ = state_.announcement_text;
        mask_enabled_ = state_.mask_enabled;
        live_video_input_enabled_ = state_.live_video_input_enabled;
        const int64_t now_ms = wall_clock_ms();
        const auto now = std::chrono::steady_clock::now();
        const int64_t expires_ms = state_.message_expires_at_ms;
        if (expires_ms == 0 || expires_ms > now_ms) {  // an alert that expired while we were down stays gone
            active_message_text_ = state_.active_message_text;
            if (expires_ms != 0 && !active_message_text_.empty()) {
                has_message_expiry_ = true;
                message_expires_at_ = now + std::chrono::milliseconds(std::min(expires_ms - now_ms, kMaxRestoredTimerMs));
            }
        }
        std::istringstream timer_lines(state_.timers_state);
        for (std::string line; std::getline(timer_lines, line);) {
            int timer_state = 0;
            long long accumulated_ms = 0;
            long long started_wall_ms = 0;
            int id_offset = 0;
            if (std::sscanf(line.c_str(), "%d %lld %lld %n", &timer_state, &accumulated_ms, &started_wall_ms, &id_offset) != 3 ||
                id_offset <= 0) continue;
            const std::string timer_id = line.substr(static_cast<size_t>(id_offset));
            if (timer_state != PREZENT_TIMER_RUNNING && timer_state != PREZENT_TIMER_PAUSED) continue;
            if (!timer_exists_locked(timer_id)) continue;
            RuntimeTimer rt;
            rt.state = static_cast<PrezentTimerState>(timer_state);
            rt.accumulated_ms = std::clamp<int64_t>(accumulated_ms, 0, kMaxRestoredTimerMs);
            if (rt.state == PREZENT_TIMER_RUNNING) {
                // The countdown kept running in the room while the app was down.
                rt.accumulated_ms += std::clamp<int64_t>(now_ms - started_wall_ms, 0, kMaxRestoredTimerMs);
                rt.started_at = now;
            }
            runtime_timers_[timer_id] = rt;
        }
    } else {
        state_.workspace_mode = PREZENT_WORKSPACE_STUDIO;
    }
    // A journal written while the library had no schedule yet (or pointing at a deleted schedule)
    // falls back to the library's default schedule.
    if (state_.active_schedule_id.empty() || !db_.schedule_exists(state_.active_schedule_id)) {
        state_.active_schedule_id = db_.get_default_schedule_id();
    }
    // Restore auxiliary live settings persisted in app_settings.
    if (auto sm = db_.get_setting(kStageMessageSetting)) stage_message_ = *sm;
    if (auto lc = db_.get_setting(kLiveCaptionsSetting)) live_captions_enabled_ = (*lc == "1");
    if (auto td = db_.get_setting(kTransitionMsSetting); td && !td->empty()) {
        char* endp = nullptr;
        const unsigned long ms = std::strtoul(td->c_str(), &endp, 10);
        if (endp && endp != td->c_str()) transition_duration_ms_ = static_cast<uint32_t>(std::min<unsigned long>(ms, 5000ul));
    }
    if (auto loc = db_.get_setting(kActiveLocaleSetting); loc && !loc->empty()) {
        active_locale_ = loc->substr(0, 15);
    }
    if (auto cm = db_.get_setting(kCopyrightModeSetting); cm && !cm->empty()) {
        const int v = std::clamp(std::atoi(cm->c_str()), 0, 4);
        copyright_config_.mode = static_cast<PrezentCopyrightDisplayMode>(v);
    }
    if (auto cl = db_.get_setting(kCopyrightLicenseSetting)) {
        copy_str(copyright_config_.ccli_license_number, sizeof(copyright_config_.ccli_license_number), *cl);
    }
    if (auto cf = db_.get_setting(kCopyrightFlagsSetting); cf && !cf->empty()) {
        const int f = std::atoi(cf->c_str());
        copyright_config_.show_title = (f & 1) ? 1 : 0;
        copyright_config_.show_author = (f & 2) ? 1 : 0;
        copyright_config_.show_copyright = (f & 4) ? 1 : 0;
        copyright_config_.show_ccli = (f & 8) ? 1 : 0;
    }
    if (auto cr = db_.get_setting(kCopyrightFontRatioSetting); cr && !cr->empty()) {
        const float ratio = static_cast<float>(std::atof(cr->c_str()));
        if (ratio >= 0.012f && ratio <= 0.06f) copyright_config_.font_size_ratio = ratio;
    }
    if (auto ad = db_.get_setting(kAudioDelayMsSetting); ad && !ad->empty()) {
        audio_output_delay_ms_ = std::clamp(std::atoi(ad->c_str()), 0, 500);
    }
    if (auto sd = db_.get_setting(kStreamAudioDelayMsSetting); sd && !sd->empty()) {
        stream_audio_delay_ms_ = std::clamp(std::atoi(sd->c_str()), 0, 500);
    }
    for (const auto& scr : db_.list_screens()) {
        if (auto vd = db_.get_setting(kScreenVideoDelayPrefix + scr.id); vd && !vd->empty()) {
            const int32_t ms = std::clamp(std::atoi(vd->c_str()), 0, 500);
            if (ms > 0) screen_video_delay_ms_[scr.id] = ms;
        }
    }
    if (auto an = db_.get_setting(kAudioNdiEmbedSetting); an && !an->empty()) {
        audio_ndi_embed_ = (*an == "1" || *an == "true");
    }
    load_service_intervals_locked();
    load_phase_d_settings_locked();
    // Pre-warm the remote access token cache if one is already stored on disk (never generate
    // lazily here so tests locking the DB before first token request still exercise retry).
    {
        std::string stored_token;
        bool found = false;
        std::lock_guard<std::mutex> tlock(token_mu_);
        if (db_.get_setting_checked(kRemoteTokenSetting, stored_token, found) && found && !stored_token.empty()) {
            cached_remote_token_ = std::move(stored_token);
        } else {
            cached_remote_token_.clear();
        }
    }
    invalidate_render_cache_locked();
    ensure_render_cache_locked();
    ++revision_;
    ++media_revision_;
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
    return seed_starter_content(true);
}

PrezentStatus ShowEngine::seed_new_library(int32_t* hymns_added) {
    if (hymns_added) *hymns_added = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (db_.has_starter_content()) return PREZENT_OK;  // not new: leave the operator's library alone
    }
    const PrezentStatus status = seed_starter_content(false);
    if (status != PREZENT_OK) return status;
    const int32_t added = seed_public_domain_hymnal();
    if (hymns_added) *hymns_added = added;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::seed_starter_content(bool sample_service) {
    std::lock_guard<std::mutex> bible_lock(bible_write_mu_);
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_.seed_demo_data(sample_service)) return PREZENT_ERR_DB;
    invalidate_render_cache_locked();
    if (state_.active_schedule_id.empty() || !db_.schedule_exists(state_.active_schedule_id)) {
        state_.active_schedule_id = db_.get_default_schedule_id();
    }
    if (state_.preview_item_id.empty()) {
        auto entries = db_.list_schedule_entries(state_.active_schedule_id);
        if (!entries.empty()) {
            state_.preview_item_id = entries[0].item_id;
            state_.preview_slide_index = 0;
        }
    }
    if (sample_service && announcement_text_.empty()) {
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

namespace {
std::vector<db::SlideInput> slide_records_to_inputs(const std::vector<db::SlideRecord>& recs) {
    std::vector<db::SlideInput> out;
    out.reserve(recs.size());
    for (const auto& r : recs) {
        db::SlideInput in;
        in.group_label = r.group_label;
        in.group_color = r.group_color;
        in.plain_text = r.plain_text;
        in.notes = r.notes;
        in.background_media_path = r.background_media_path;
        in.auto_advance_seconds = r.auto_advance_seconds;
        in.secondary_text = r.secondary_text;
        in.chords_text = r.chords_text;
        in.has_transition_override = r.has_transition_override;
        in.transition_kind = r.transition_kind;
        in.transition_duration_ms = r.transition_duration_ms;
        out.push_back(std::move(in));
    }
    return out;
}
} // namespace

PrezentStatus ShowEngine::add_item_to_schedule(const std::string& item_id, int32_t insert_index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    const auto before = db_.list_schedule_entries(state_.active_schedule_id);
    const int32_t failures = db_.failed_write_count();
    const bool ok = db_.add_item_to_schedule(state_.active_schedule_id, item_id, insert_index);
    if (ok) {
        UndoEntry u;
        u.kind = UndoEntry::Kind::Schedule;
        u.label = "Add Item to Schedule";
        u.target_id = state_.active_schedule_id;
        u.schedule_before = before;
        u.schedule_after = db_.list_schedule_entries(state_.active_schedule_id);
        push_undo_locked(std::move(u));
    }
    return write_status_locked(ok, failures, PREZENT_ERR_NOT_FOUND);
}

PrezentStatus ShowEngine::reorder_schedule_item(int32_t from_index, int32_t to_index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    const auto before = db_.list_schedule_entries(state_.active_schedule_id);
    const int32_t failures = db_.failed_write_count();
    const bool ok = db_.reorder_schedule_item(state_.active_schedule_id, from_index, to_index);
    if (ok) {
        UndoEntry u;
        u.kind = UndoEntry::Kind::Schedule;
        u.label = "Reorder Schedule";
        u.target_id = state_.active_schedule_id;
        u.schedule_before = before;
        u.schedule_after = db_.list_schedule_entries(state_.active_schedule_id);
        push_undo_locked(std::move(u));
    }
    return write_status_locked(ok, failures, PREZENT_ERR_INVALID_ARG);
}

PrezentStatus ShowEngine::remove_schedule_item(int32_t index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    const auto before = db_.list_schedule_entries(state_.active_schedule_id);
    const int32_t failures = db_.failed_write_count();
    const bool ok = db_.remove_schedule_item(state_.active_schedule_id, index);
    if (ok) {
        UndoEntry u;
        u.kind = UndoEntry::Kind::Schedule;
        u.label = "Remove Schedule Item";
        u.target_id = state_.active_schedule_id;
        u.schedule_before = before;
        u.schedule_after = db_.list_schedule_entries(state_.active_schedule_id);
        push_undo_locked(std::move(u));
    }
    return write_status_locked(ok, failures, PREZENT_ERR_NOT_FOUND);
}

std::vector<db::LibraryItemRecord> ShowEngine::search_library_items(std::string_view query, int32_t max_items) const {
    std::lock_guard<std::mutex> lock(mu_);
    // Same reason as clamp_scripture_query(): a pasted page of text becomes thousands of FTS terms.
    return db_.search_library_items(query.substr(0, 256), max_items);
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

    LockedImportSink sink(*this);
    return sink.import_song_item("Worship Songs", parsed.title, parsed.author, parsed.copyright, parsed.ccli_number, "prezent", slides);
}

PrezentStatus ShowEngine::update_slide_text(const std::string& item_id, int32_t slide_index, std::string_view new_text) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    if (!db_.update_slide_text(item_id, slide_index, new_text)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    if (state_.live_item_id == item_id) ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::update_slide_details(
    const std::string& item_id,
    int32_t master_slide_index,
    std::string_view plain_text,
    std::string_view group_label,
    std::string_view group_color,
    std::string_view notes) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto before = slide_records_to_inputs(db_.list_item_slides(item_id));
    const int32_t failures = db_.failed_write_count();
    if (!db_.update_slide_details(item_id, master_slide_index, plain_text, group_label, group_color, notes)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    UndoEntry u;
    u.kind = UndoEntry::Kind::ItemSlides;
    u.label = "Edit Slide";
    u.target_id = item_id;
    u.slides_before = before;
    u.slides_after = slide_records_to_inputs(db_.list_item_slides(item_id));
    push_undo_locked(std::move(u));
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::insert_slide(
    const std::string& item_id,
    int32_t insert_at_master_index,
    std::string_view group_label,
    std::string_view group_color,
    std::string_view plain_text,
    std::string_view notes) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto before = slide_records_to_inputs(db_.list_item_slides(item_id));
    const int32_t failures = db_.failed_write_count();
    db::SlideInput input;
    input.group_label = std::string(group_label);
    input.group_color = group_color.empty() ? "#4F46E5" : std::string(group_color);
    input.plain_text = std::string(plain_text);
    input.notes = std::string(notes);
    if (!db_.insert_slide(item_id, insert_at_master_index, input)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    UndoEntry u;
    u.kind = UndoEntry::Kind::ItemSlides;
    u.label = "Insert Slide";
    u.target_id = item_id;
    u.slides_before = before;
    u.slides_after = slide_records_to_inputs(db_.list_item_slides(item_id));
    push_undo_locked(std::move(u));
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::delete_slide(const std::string& item_id, int32_t master_slide_index) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto before = slide_records_to_inputs(db_.list_item_slides(item_id));
    const int32_t failures = db_.failed_write_count();
    if (!db_.delete_slide(item_id, master_slide_index)) {
        return write_status_locked(false, failures, PREZENT_ERR_INVALID_ARG);
    }
    UndoEntry u;
    u.kind = UndoEntry::Kind::ItemSlides;
    u.label = "Delete Slide";
    u.target_id = item_id;
    u.slides_before = before;
    u.slides_after = slide_records_to_inputs(db_.list_item_slides(item_id));
    push_undo_locked(std::move(u));
    if (state_.live_item_id == item_id && state_.live_slide_index >= 0) {
        const int32_t eff_n = static_cast<int32_t>(effective_slides_locked(item_id)->size());
        if (eff_n <= 0) state_.live_slide_index = -1;
        else if (state_.live_slide_index >= eff_n) state_.live_slide_index = eff_n - 1;
    }
    if (state_.preview_item_id == item_id && state_.preview_slide_index >= 0) {
        const int32_t eff_n = static_cast<int32_t>(effective_slides_locked(item_id)->size());
        if (eff_n <= 0) state_.preview_slide_index = -1;
        else if (state_.preview_slide_index >= eff_n) state_.preview_slide_index = eff_n - 1;
    }
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

ShowEngine::SlideList ShowEngine::slides_locked(const std::string& item_id) const {
    const uint64_t epoch = db_.slides_epoch();
    if (epoch != slide_cache_epoch_) {
        slide_cache_.clear();
        effective_slide_cache_.clear();
        slide_cache_epoch_ = epoch;
    }
    if (auto it = slide_cache_.find(item_id); it != slide_cache_.end()) return it->second;
    auto slides = std::make_shared<const std::vector<db::SlideRecord>>(db_.list_item_slides(item_id));
    if (!slides->empty()) {
        if (slide_cache_.size() >= kMaxCachedSlideDecks) {
            auto victim = slide_cache_.begin();
            for (auto it = slide_cache_.begin(); it != slide_cache_.end(); ++it) {
                if (it->first != state_.live_item_id && it->first != state_.preview_item_id) {
                    victim = it;
                    break;
                }
            }
            slide_cache_.erase(victim);
        }
        slide_cache_.emplace(item_id, slides);
    }
    return slides;
}

ShowEngine::EffectiveSlideList ShowEngine::effective_slides_locked(const std::string& item_id) const {
    const uint64_t epoch = db_.slides_epoch();
    if (epoch != slide_cache_epoch_) {
        slide_cache_.clear();
        effective_slide_cache_.clear();
        slide_cache_epoch_ = epoch;
    }
    if (auto it = effective_slide_cache_.find(item_id); it != effective_slide_cache_.end()) return it->second;

    const auto master_ref = slides_locked(item_id);
    const auto& master = *master_ref;
    auto out = std::make_shared<std::vector<EffectiveSlideEntry>>();

    const std::string arr_id = db_.get_schedule_item_arrangement(state_.active_schedule_id, item_id);
    if (!arr_id.empty()) {
        if (auto arr = db_.get_arrangement(arr_id); arr && !arr->group_sequence.empty()) {
            for (const auto& grp : arr->group_sequence) {
                const std::string want = lower_ascii_copy(trim_copy(grp));
                if (want.empty()) continue;
                for (size_t m = 0; m < master.size(); ++m) {
                    if (lower_ascii_copy(trim_copy(master[m].group_label)) == want) {
                        EffectiveSlideEntry e;
                        e.effective_index = static_cast<int32_t>(out->size());
                        e.master_slide_index = static_cast<int32_t>(m);
                        e.slide = master[m];
                        out->push_back(std::move(e));
                    }
                }
            }
        }
    }

    if (out->empty()) {
        out->reserve(master.size());
        for (size_t m = 0; m < master.size(); ++m) {
            EffectiveSlideEntry e;
            e.effective_index = static_cast<int32_t>(m);
            e.master_slide_index = static_cast<int32_t>(m);
            e.slide = master[m];
            out->push_back(std::move(e));
        }
    }

    if (!out->empty()) {
        if (effective_slide_cache_.size() >= kMaxCachedSlideDecks) {
            auto victim = effective_slide_cache_.begin();
            for (auto it = effective_slide_cache_.begin(); it != effective_slide_cache_.end(); ++it) {
                if (it->first != state_.live_item_id && it->first != state_.preview_item_id) {
                    victim = it;
                    break;
                }
            }
            effective_slide_cache_.erase(victim);
        }
        effective_slide_cache_.emplace(item_id, out);
    }
    return out;
}

int32_t ShowEngine::item_slide_count(const std::string& item_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    return static_cast<int32_t>(slides_locked(item_id)->size());
}

std::optional<db::SlideRecord> ShowEngine::item_slide_at(const std::string& item_id, int32_t slide_index) const {
    std::lock_guard<std::mutex> lock(mu_);
    const auto slides_ref = slides_locked(item_id);
    const auto& slides = *slides_ref;
    if (slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return std::nullopt;
    return slides[static_cast<size_t>(slide_index)];
}

PrezentStatus ShowEngine::select_preview(const std::string& item_id, int32_t slide_index) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto slides_ref = effective_slides_locked(item_id);
    const auto& slides = *slides_ref;
    if (slides.empty() || slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return PREZENT_ERR_NOT_FOUND;
    state_.preview_item_id = item_id;
    state_.preview_slide_index = slide_index;
    persist_journal_locked();
    return PREZENT_OK;
}

void ShowEngine::record_ccli_locked(const std::string& item_id) {
    // A display that cannot be logged right now (database locked) is counted later, not dropped,
    // and under the date it happened on: the retry may only succeed after midnight.
    const std::string today = service_date_string(wall_clock_ms());
    if (db_.record_ccli_usage(item_id, today)) return;
    for (auto& p : pending_ccli_) {
        if (p.item_id == item_id && p.service_date == today) {
            ++p.count;
            return;
        }
    }
    pending_ccli_.push_back(PendingCcli{item_id, today, 1});
}

std::string ShowEngine::schedule_id_for_import() {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return state_.active_schedule_id;
}

// Never call this with mu_ held: the bridges take their own locks and talk to devices.
void ShowEngine::send_outbound(const std::vector<PendingOutbound>& outbound) {
    if (outbound.empty()) return;
    std::lock_guard<std::mutex> out_lock(outbound_mu_);
    for (const auto& o : outbound) {
        if (o.is_atem) decklink_engine_.send_atem_command(o.atem_command, o.atem_param);
        else midi_engine_.send_message(io::MidiMessageKind::NoteOn, o.midi_channel, o.midi_data1, o.midi_data2);
    }
}

// Plugins are told about every slide change, whichever control surface caused it. Never call
// this with mu_ held: a plugin may call straight back into the engine.
void ShowEngine::dispatch_slide_changed(const std::string& item_id, int32_t slide_index, const std::string& slide_text) {
    PrezentPluginEvent ev{};
    ev.kind = PREZENT_PLUGIN_EVENT_SLIDE_CHANGED;
    ev.primary_text = slide_text.c_str();
    ev.secondary_text = item_id.c_str();
    ev.numeric_value = slide_index;
    plugin_host_.dispatch_event(ev);
}

PrezentStatus ShowEngine::go_live_from_preview() {
    std::string item_id;
    std::string slide_text;
    int32_t slide_index = -1;
    std::vector<PendingOutbound> outbound;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (state_.preview_item_id.empty() || state_.preview_slide_index < 0) return PREZENT_ERR_NOT_FOUND;
        state_.live_item_id = state_.preview_item_id;
        state_.live_slide_index = state_.preview_slide_index;
        state_.is_blackout = false;
        state_.is_logo_active = false;
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
        record_ccli_locked(state_.live_item_id);
        fire_slide_actions_locked(state_.live_item_id, state_.live_slide_index, outbound);
        arm_auto_advance_locked();
        ++revision_;
        persist_journal_locked();
        item_id = state_.live_item_id;
        slide_index = state_.live_slide_index;
        const auto slides = effective_slides_locked(item_id);
        if (static_cast<size_t>(slide_index) < slides->size()) slide_text = (*slides)[static_cast<size_t>(slide_index)].slide.plain_text;
    }
    send_outbound(outbound);
    dispatch_slide_changed(item_id, slide_index, slide_text);
    return PREZENT_OK;
}

PrezentStatus ShowEngine::fire_slide_live(const std::string& item_id, int32_t slide_index) {
    std::string slide_text_for_plugin;
    std::vector<PendingOutbound> outbound;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const auto slides_ref = effective_slides_locked(item_id);
        const auto& slides = *slides_ref;
        if (slides.empty() || slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return PREZENT_ERR_NOT_FOUND;
        state_.live_item_id = item_id;
        state_.live_slide_index = slide_index;
        state_.is_blackout = false;
        state_.is_logo_active = false;
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
        slide_text_for_plugin = slides[static_cast<size_t>(slide_index)].slide.plain_text;
        record_ccli_locked(item_id);
        fire_slide_actions_locked(item_id, slide_index, outbound);
        arm_auto_advance_locked();
        ++revision_;
        persist_journal_locked();
    }
    send_outbound(outbound);
    dispatch_slide_changed(item_id, slide_index, slide_text_for_plugin);
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_active_media_background(std::string_view media_path) {
    return set_active_media_ex(media_path, false, PREZENT_MEDIA_END_HOLD);
}

PrezentStatus ShowEngine::set_active_media_ex(
    std::string_view media_path,
    bool is_foreground,
    PrezentMediaEndAction end_action) {
    std::lock_guard<std::mutex> lock(mu_);
    state_.active_media_path = std::string(media_path);
    media_is_foreground_ = !state_.active_media_path.empty() && is_foreground;
    media_end_action_ = end_action;
    if (!state_.active_media_path.empty()) {
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MEDIA);
        state_.is_blackout = false;
    }
    ++media_revision_;
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_slide_auto_advance(
    const std::string& item_id,
    int32_t master_slide_index,
    int32_t seconds) {
    if (item_id.empty() || master_slide_index < 0) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures_before = db_.failed_write_count();
    const bool ok = db_.set_slide_auto_advance(item_id, master_slide_index, seconds);
    if (!ok) return write_status_locked(false, failures_before, PREZENT_ERR_NOT_FOUND);
    invalidate_render_cache_locked();
    if (state_.live_item_id == item_id) {
        arm_auto_advance_locked();
    }
    ++revision_;
    return PREZENT_OK;
}

int32_t ShowEngine::get_slide_auto_advance(
    const std::string& item_id,
    int32_t master_slide_index) const {
    if (item_id.empty() || master_slide_index < 0) return 0;
    std::lock_guard<std::mutex> lock(mu_);
    const auto slides = slides_locked(item_id);
    if (static_cast<size_t>(master_slide_index) >= slides->size()) return 0;
    return (*slides)[static_cast<size_t>(master_slide_index)].auto_advance_seconds;
}

PrezentStatus ShowEngine::set_screen_display_assignment(const std::string& screen_id, int32_t display_index) {
    if (screen_id.empty()) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t clamped = display_index < -1 ? -1 : display_index;
    const int32_t failures_before = db_.failed_write_count();
    // Update screens table if it's a seeded DB screen; always store in app_settings too (covers "screen_stage"!).
    (void)db_.set_screen_display_index(screen_id, clamped);
    const bool ok = db_.set_setting("screen_display_assign:" + screen_id, std::to_string(clamped));
    if (!ok) return write_status_locked(false, failures_before, PREZENT_ERR_DB);
    ++revision_;
    return PREZENT_OK;
}

int32_t ShowEngine::get_screen_display_assignment(const std::string& screen_id) const {
    if (screen_id.empty()) return -1;
    std::lock_guard<std::mutex> lock(mu_);
    if (auto setting = db_.get_setting("screen_display_assign:" + screen_id); setting && !setting->empty()) {
        char* end = nullptr;
        const long val = std::strtol(setting->c_str(), &end, 10);
        if (end && end != setting->c_str()) return static_cast<int32_t>(val);
    }
    const auto screens = db_.list_screens();
    for (const auto& s : screens) {
        if (s.id == screen_id) return s.display_index;
    }
    return -1;
}

layout::RenderedBitmap ShowEngine::render_stage_display_bitmap(uint32_t width, uint32_t height) {
    const PrezentStageSnapshot stage = stage_snapshot();
    const PrezentStageLayoutConfig layout = active_stage_layout();
    const PrezentStageLayoutConfig* layout_ptr = layout.widget_count > 0 ? &layout : nullptr;
    std::lock_guard<std::mutex> lock(text_mu_);
    return text_renderer_.render_stage_display(stage, layout_ptr, width, height);
}

PrezentStatus ShowEngine::enqueue_media_command(PrezentMediaCommandKind kind, double value, bool flag) {
    if (kind == PREZENT_MEDIA_CMD_NONE) return PREZENT_ERR_INVALID_ARG;
    {
        std::lock_guard<std::mutex> lock(media_bridge_mu_);
        if (media_commands_.size() >= 32) media_commands_.pop_front();
        PrezentMediaCommand cmd{};
        cmd.sequence = ++media_command_seq_;
        cmd.kind = kind;
        cmd.flag = flag ? 1 : 0;
        cmd.value = value;
        media_commands_.push_back(cmd);
    }
    // Wake any idle host renderer loop so remote play/pause/seek executes immediately!
    std::lock_guard<std::mutex> lock(mu_);
    ++revision_;
    return PREZENT_OK;
}

bool ShowEngine::poll_media_command(PrezentMediaCommand& out_command) {
    std::lock_guard<std::mutex> lock(media_bridge_mu_);
    if (media_commands_.empty()) {
        out_command = PrezentMediaCommand{};
        return false;
    }
    out_command = media_commands_.front();
    media_commands_.pop_front();
    return true;
}

void ShowEngine::publish_media_telemetry(const PrezentCoreMediaTelemetry& telemetry) {
    std::lock_guard<std::mutex> lock(media_bridge_mu_);
    media_telemetry_ = telemetry;
}

PrezentCoreMediaTelemetry ShowEngine::media_telemetry() const {
    std::lock_guard<std::mutex> lock(media_bridge_mu_);
    return media_telemetry_;
}

// ---- ABI v15 (Phase C / Tier 2) ----

namespace {

bool parse_hex_rgba_simple(const char* hex, uint8_t& r, uint8_t& g, uint8_t& b, uint8_t& a) {
    if (!hex || hex[0] != '#') return false;
    const size_t len = std::strlen(hex);
    if (len != 7 && len != 9) return false;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    auto byte_at = [&](size_t i) -> int {
        const int hi = nib(hex[i]), lo = nib(hex[i + 1]);
        return (hi < 0 || lo < 0) ? -1 : ((hi << 4) | lo);
    };
    const int rr = byte_at(1), gg = byte_at(3), bb = byte_at(5);
    const int aa = (len == 9) ? byte_at(7) : 255;
    if (rr < 0 || gg < 0 || bb < 0 || aa < 0) return false;
    r = static_cast<uint8_t>(rr);
    g = static_cast<uint8_t>(gg);
    b = static_cast<uint8_t>(bb);
    a = static_cast<uint8_t>(aa);
    return true;
}

std::string escape_pipe_field(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (char c : in) {
        if (c == '|' || c == '\n' || c == '\r') out.push_back(' ');
        else out.push_back(c);
    }
    return out;
}

} // namespace

layout::RenderedBitmap ShowEngine::render_screen_preview_rgba(
    std::string_view screen_id,
    bool is_preview_deck,
    uint32_t width,
    uint32_t height) {
    layout::RenderedBitmap out;
    if (width == 0 || height == 0 || width > 4096 || height > 4096) return out;

    PrezentRenderSnapshot snap = render_snapshot_for_screen(screen_id.empty() ? "screen_main" : screen_id);
    if (is_preview_deck) {
        snap.is_blackout = false;
        snap.is_logo_active = false;
        snap.active_layers_mask |= PREZENT_LAYER_SLIDE;
        copy_str(snap.live_slide_text, sizeof(snap.live_slide_text), snap.preview_slide_text);
        copy_str(snap.live_secondary_text, sizeof(snap.live_secondary_text), snap.preview_secondary_text);
        snap.active_props_text[0] = '\0';
        snap.active_message_text[0] = '\0';
        snap.announcement_text[0] = '\0';
        snap.copyright_overlay_text[0] = '\0';
        // Apply preview item's default theme if assigned
        std::lock_guard<std::mutex> lock(mu_);
        if (snap.preview_item_id[0] != '\0') {
            ensure_render_cache_locked();
            if (auto meta = item_metadata_locked(snap.preview_item_id); meta && !meta->default_theme_id.empty()) {
                if (auto it = cached_themes_.find(meta->default_theme_id); it != cached_themes_.end()) {
                    const auto& th = it->second;
                    snap.theme_style = th.layout_style;
                    snap.transparent_background = th.transparent_bg;
                    snap.theme_font_size_ratio = th.font_size_ratio;
                    snap.theme_line_spacing_ratio = th.line_spacing_ratio;
                    snap.theme_box_x = th.box_x;
                    snap.theme_box_y = th.box_y;
                    snap.theme_box_w = th.box_w;
                    snap.theme_box_h = th.box_h;
                    snap.theme_outline_width = th.outline_width;
                    snap.theme_shadow_offset_x = th.shadow_offset_x;
                    snap.theme_shadow_offset_y = th.shadow_offset_y;
                    snap.theme_text_align = static_cast<int32_t>(th.text_align);
                    snap.theme_vertical_align = static_cast<int32_t>(th.vertical_align);
                    snap.theme_font_weight = th.font_weight;
                    snap.theme_uppercase = th.uppercase ? 1 : 0;
                    snap.theme_draw_shadow = th.draw_shadow ? 1 : 0;
                    copy_str(snap.theme_id, sizeof(snap.theme_id), th.id);
                    copy_str(snap.theme_font_family, sizeof(snap.theme_font_family), th.font_family);
                    copy_str(snap.theme_text_color, sizeof(snap.theme_text_color), th.text_color);
                    copy_str(snap.theme_outline_color, sizeof(snap.theme_outline_color), th.outline_color);
                    copy_str(snap.theme_shadow_color, sizeof(snap.theme_shadow_color), th.shadow_color);
                    copy_str(snap.theme_scrim_color, sizeof(snap.theme_scrim_color), th.scrim_color);
                    copy_str(snap.theme_background_color, sizeof(snap.theme_background_color), th.background_color);
                }
            }
        }
    }

    out.width = width;
    out.height = height;
    out.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0);

    // Fill backdrop: blackout -> pure black; transparent lower-third -> dark checkerboard; opaque -> theme background
    uint8_t bg_r = static_cast<uint8_t>(std::clamp(snap.bg_r, 0.0f, 1.0f) * 255.0f);
    uint8_t bg_g = static_cast<uint8_t>(std::clamp(snap.bg_g, 0.0f, 1.0f) * 255.0f);
    uint8_t bg_b = static_cast<uint8_t>(std::clamp(snap.bg_b, 0.0f, 1.0f) * 255.0f);
    uint8_t tmp_a = 255;
    if (snap.theme_background_color[0] == '#') {
        (void)parse_hex_rgba_simple(snap.theme_background_color, bg_r, bg_g, bg_b, tmp_a);
    }

    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const size_t o = (static_cast<size_t>(y) * width + x) * 4u;
            if (snap.is_blackout) {
                out.rgba[o + 0] = 0;
                out.rgba[o + 1] = 0;
                out.rgba[o + 2] = 0;
                out.rgba[o + 3] = 255;
            } else if (snap.is_logo_active) {
                out.rgba[o + 0] = 14;
                out.rgba[o + 1] = 19;
                out.rgba[o + 2] = 31;
                out.rgba[o + 3] = 255;
            } else if (snap.transparent_background) {
                const bool alt = (((x / 12) + (y / 12)) & 1u) != 0;
                out.rgba[o + 0] = alt ? 28 : 20;
                out.rgba[o + 1] = alt ? 34 : 25;
                out.rgba[o + 2] = alt ? 46 : 35;
                out.rgba[o + 3] = 255;
            } else {
                out.rgba[o + 0] = bg_r;
                out.rgba[o + 1] = bg_g;
                out.rgba[o + 2] = bg_b;
                out.rgba[o + 3] = 255;
            }
        }
    }

    if (snap.is_blackout) return out;

    layout::RenderedBitmap overlay;
    {
        std::lock_guard<std::mutex> lock(text_mu_);
        if (snap.is_logo_active) {
            layout::SlideRenderStyle st{};
            st.width = width;
            st.height = height;
            st.base_font_size = std::max(18.0f, static_cast<float>(height) * 0.14f);
            overlay = text_renderer_.render_slide("PREZENT", "LOGO OUTPUT ACTIVE", st);
        } else {
            overlay = text_renderer_.render_styled_overlay(snap, width, height);
        }
    }

    if (overlay.rgba.size() == out.rgba.size()) {
        const size_t px_count = static_cast<size_t>(width) * static_cast<size_t>(height);
        for (size_t i = 0; i < px_count; ++i) {
            const size_t o = i * 4u;
            const uint32_t sa = overlay.rgba[o + 3];
            if (sa == 0) continue;
            const uint32_t inv = 255u - sa;
            // overlay.rgba is premultiplied RGBA
            out.rgba[o + 0] = static_cast<uint8_t>(std::min<uint32_t>(255u, overlay.rgba[o + 0] + (out.rgba[o + 0] * inv + 127u) / 255u));
            out.rgba[o + 1] = static_cast<uint8_t>(std::min<uint32_t>(255u, overlay.rgba[o + 1] + (out.rgba[o + 1] * inv + 127u) / 255u));
            out.rgba[o + 2] = static_cast<uint8_t>(std::min<uint32_t>(255u, overlay.rgba[o + 2] + (out.rgba[o + 2] * inv + 127u) / 255u));
            out.rgba[o + 3] = 255;
        }
    }
    return out;
}

PrezentStatus ShowEngine::submit_ndi_audio_f32(
    const float* interleaved,
    int32_t sample_rate,
    int32_t channels,
    int32_t frames_per_channel) {
    if (!interleaved || frames_per_channel <= 0 || channels <= 0) return PREZENT_ERR_INVALID_ARG;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!audio_ndi_embed_ || !ndi_sender_active_) return PREZENT_OK;
    }
    std::lock_guard<std::mutex> ndi_lock(ndi_mu_);
    return ndi_bridge_.send_audio_f32_interleaved(interleaved, sample_rate, channels, frames_per_channel)
        ? PREZENT_OK
        : PREZENT_ERR_IO;
}

PrezentStatus ShowEngine::update_audio_bus(
    const std::string& bus_id,
    int32_t channel_start,
    int32_t channel_count,
    float gain_db,
    bool muted) {
    if (bus_id.empty()) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    if (!db_.update_audio_bus(bus_id, channel_start, channel_count, gain_db, muted)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    if (active_audio_bus_id_ == bus_id) {
        active_audio_channel_start_ = std::clamp(channel_start, 1, 64);
    }
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_audio_output_delay_ms(int32_t delay_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    audio_output_delay_ms_ = std::clamp(delay_ms, 0, 500);
    if (!db_.set_setting(kAudioDelayMsSetting, std::to_string(audio_output_delay_ms_))) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return PREZENT_OK;
}

int32_t ShowEngine::audio_output_delay_ms() const {
    std::lock_guard<std::mutex> lock(mu_);
    return audio_output_delay_ms_;
}

PrezentStatus ShowEngine::set_stream_audio_delay_ms(int32_t delay_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    stream_audio_delay_ms_ = std::clamp(delay_ms, 0, 500);
    if (!db_.set_setting(kStreamAudioDelayMsSetting, std::to_string(stream_audio_delay_ms_))) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return PREZENT_OK;
}

int32_t ShowEngine::stream_audio_delay_ms() const {
    std::lock_guard<std::mutex> lock(mu_);
    return stream_audio_delay_ms_;
}

PrezentStatus ShowEngine::set_screen_video_delay_ms(const std::string& screen_id, int32_t delay_ms) {
    if (screen_id.empty() || screen_id.size() > 63) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t ms = std::clamp(delay_ms, 0, 500);
    if (ms > 0) screen_video_delay_ms_[screen_id] = ms;
    else screen_video_delay_ms_.erase(screen_id);
    if (!db_.set_setting(kScreenVideoDelayPrefix + screen_id, std::to_string(ms))) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return PREZENT_OK;
}

int32_t ShowEngine::screen_video_delay_ms(const std::string& screen_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    const auto it = screen_video_delay_ms_.find(screen_id);
    return it == screen_video_delay_ms_.end() ? 0 : it->second;
}

PrezentStatus ShowEngine::set_audio_ndi_embed(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    audio_ndi_embed_ = enabled;
    if (!db_.set_setting(kAudioNdiEmbedSetting, enabled ? "1" : "0")) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return PREZENT_OK;
}

bool ShowEngine::audio_ndi_embed() const {
    std::lock_guard<std::mutex> lock(mu_);
    return audio_ndi_embed_;
}

PrezentStatus ShowEngine::start_worship_pad(
    const std::string& key_name,
    float volume,
    int32_t crossfade_ms,
    const std::string& bus_id) {
    if (!worship_pad_.start(key_name, volume, crossfade_ms, bus_id)) {
        return PREZENT_ERR_INVALID_ARG;
    }
    std::lock_guard<std::mutex> lock(mu_);
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::stop_worship_pad(int32_t fade_ms) {
    worship_pad_.stop(fade_ms);
    std::lock_guard<std::mutex> lock(mu_);
    ++revision_;
    return PREZENT_OK;
}

audio::WorshipPadStatus ShowEngine::worship_pad_status() const {
    return worship_pad_.status();
}

void ShowEngine::render_worship_pad_pcm(float* out_interleaved_stereo, int32_t frames, int32_t sample_rate) {
    worship_pad_.render_interleaved_stereo(out_interleaved_stereo, frames, sample_rate);
}

bool ShowEngine::start_pco_oauth_listener(const std::string& expected_state, uint16_t& out_bound_port) {
    return pco_oauth_listener_.start(expected_state, out_bound_port);
}

bool ShowEngine::poll_pco_oauth_code(std::string& out_code) const {
    return pco_oauth_listener_.poll_code(out_code);
}

void ShowEngine::stop_pco_oauth_listener() {
    pco_oauth_listener_.stop();
}

void ShowEngine::load_service_intervals_locked() {
    service_intervals_.clear();
    auto raw = db_.get_setting(kServiceIntervalsSetting);
    if (!raw || raw->empty()) return;

    size_t pos = 0;
    while (pos < raw->size()) {
        size_t nl = raw->find('\n', pos);
        if (nl == std::string::npos) nl = raw->size();
        const std::string_view line = std::string_view(*raw).substr(pos, nl - pos);
        pos = nl + 1;
        if (line.empty()) continue;

        // Format: id|name|weekday|hour|minute|enabled|action_kind|target_id
        std::vector<std::string_view> parts;
        size_t p = 0;
        while (p <= line.size()) {
            size_t bar = line.find('|', p);
            if (bar == std::string_view::npos) {
                parts.push_back(line.substr(p));
                break;
            }
            parts.push_back(line.substr(p, bar - p));
            p = bar + 1;
        }
        if (parts.size() < 8) continue;
        PrezentServiceInterval iv{};
        copy_str(iv.id, sizeof(iv.id), parts[0]);
        copy_str(iv.name, sizeof(iv.name), parts[1]);
        iv.weekday = std::clamp(std::atoi(std::string(parts[2]).c_str()), -1, 6);
        iv.hour_24 = std::clamp(std::atoi(std::string(parts[3]).c_str()), 0, 23);
        iv.minute = std::clamp(std::atoi(std::string(parts[4]).c_str()), 0, 59);
        iv.enabled = (parts[5] == "1") ? 1 : 0;
        copy_str(iv.action_kind, sizeof(iv.action_kind), parts[6]);
        copy_str(iv.target_id, sizeof(iv.target_id), parts[7]);
        if (iv.id[0] != '\0') service_intervals_.push_back(iv);
    }
}

bool ShowEngine::persist_service_intervals_locked() const {
    std::string serialized;
    for (const auto& iv : service_intervals_) {
        serialized += escape_pipe_field(iv.id);
        serialized.push_back('|');
        serialized += escape_pipe_field(iv.name);
        serialized.push_back('|');
        serialized += std::to_string(iv.weekday);
        serialized.push_back('|');
        serialized += std::to_string(iv.hour_24);
        serialized.push_back('|');
        serialized += std::to_string(iv.minute);
        serialized.push_back('|');
        serialized += iv.enabled ? "1" : "0";
        serialized.push_back('|');
        serialized += escape_pipe_field(iv.action_kind);
        serialized.push_back('|');
        serialized += escape_pipe_field(iv.target_id);
        serialized.push_back('\n');
    }
    return const_cast<db::Database&>(db_).set_setting(kServiceIntervalsSetting, serialized);
}

std::vector<PrezentServiceInterval> ShowEngine::list_service_intervals() const {
    std::lock_guard<std::mutex> lock(mu_);
    return service_intervals_;
}

std::optional<std::string> ShowEngine::save_service_interval(const PrezentServiceInterval& input) {
    std::lock_guard<std::mutex> lock(mu_);
    PrezentServiceInterval iv = input;
    iv.weekday = std::clamp(iv.weekday, -1, 6);
    iv.hour_24 = std::clamp(iv.hour_24, 0, 23);
    iv.minute = std::clamp(iv.minute, 0, 59);
    iv.enabled = iv.enabled ? 1 : 0;
    if (iv.name[0] == '\0') copy_str(iv.name, sizeof(iv.name), "Service Trigger");
    if (iv.action_kind[0] == '\0') copy_str(iv.action_kind, sizeof(iv.action_kind), "timer_start");

    std::string id(iv.id);
    if (id.empty()) {
        id = "iv_" + std::to_string(wall_clock_ms()) + "_" + std::to_string(service_intervals_.size() + 1);
        copy_str(iv.id, sizeof(iv.id), id);
    }

    bool replaced = false;
    for (auto& existing : service_intervals_) {
        if (std::strcmp(existing.id, iv.id) == 0) {
            existing = iv;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        if (service_intervals_.size() >= 64) return std::nullopt;
        service_intervals_.push_back(iv);
    }
    service_interval_last_min_.erase(id);
    if (!persist_service_intervals_locked()) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return id;
}

PrezentStatus ShowEngine::delete_service_interval(const std::string& interval_id) {
    if (interval_id.empty()) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    const auto before = service_intervals_.size();
    service_intervals_.erase(
        std::remove_if(service_intervals_.begin(), service_intervals_.end(),
                       [&](const PrezentServiceInterval& iv) { return interval_id == iv.id; }),
        service_intervals_.end());
    if (service_intervals_.size() == before) return PREZENT_ERR_NOT_FOUND;
    service_interval_last_min_.erase(interval_id);
    if (!persist_service_intervals_locked()) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return PREZENT_OK;
}

void ShowEngine::tick_service_intervals_locked() const {
    if (service_intervals_.empty()) return;
    const int64_t now_ms = wall_clock_ms();
    const std::time_t now_t = static_cast<std::time_t>(now_ms / 1000);
    std::tm local_tm{};
#ifdef _WIN32
    localtime_s(&local_tm, &now_t);
#else
    localtime_r(&now_t, &local_tm);
#endif
    const int64_t minute_key =
        static_cast<int64_t>(local_tm.tm_year + 1900) * 100000000LL +
        static_cast<int64_t>(local_tm.tm_mon + 1) * 1000000LL +
        static_cast<int64_t>(local_tm.tm_mday) * 10000LL +
        static_cast<int64_t>(local_tm.tm_hour) * 100LL +
        static_cast<int64_t>(local_tm.tm_min);

    for (const auto& iv : service_intervals_) {
        if (!iv.enabled) continue;
        if (iv.weekday >= 0 && iv.weekday != local_tm.tm_wday) continue;
        if (iv.hour_24 != local_tm.tm_hour || iv.minute != local_tm.tm_min) continue;

        auto it = service_interval_last_min_.find(iv.id);
        if (it != service_interval_last_min_.end() && it->second == minute_key) continue;
        service_interval_last_min_[iv.id] = minute_key;

        const std::string kind(iv.action_kind);
        const std::string target(iv.target_id);
        if (kind == "timer_start" && !target.empty()) {
            if (timer_exists_locked(target)) {
                auto& rt = runtime_timers_[target];
                if (rt.state != PREZENT_TIMER_RUNNING) {
                    rt.started_at = std::chrono::steady_clock::now();
                    rt.state = PREZENT_TIMER_RUNNING;
                    ++revision_;
                    journal_dirty_ = true;
                    persist_cv_.notify_one();
                }
            }
        } else if (kind == "timer_reset" && !target.empty()) {
            if (timer_exists_locked(target)) {
                runtime_timers_[target] = RuntimeTimer{};
                ++revision_;
                journal_dirty_ = true;
                persist_cv_.notify_one();
            }
        } else if (kind == "worship_pad") {
            if (target.empty() || target == "stop") {
                worship_pad_.stop(2000);
            } else {
                worship_pad_.start(target, 0.55f, 2000, "bus_foh");
            }
            ++revision_;
        } else if (kind == "macro" && !target.empty()) {
            std::vector<PendingOutbound> dummy_out;
            const_cast<ShowEngine*>(this)->execute_macro_locked(target, dummy_out);
            journal_dirty_ = true;
            persist_cv_.notify_one();
        }
    }
}

PrezentStatus ShowEngine::set_announcement_text(std::string_view text) {
    std::lock_guard<std::mutex> lock(mu_);
    announcement_text_ = std::string(text);
    state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_ANNOUNCEMENTS);
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_mask_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    mask_enabled_ = enabled;
    if (enabled) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MASK);
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::clear_layers(uint32_t layer_mask) {
    std::lock_guard<std::mutex> lock(mu_);
    state_.cleared_layers_mask |= layer_mask;
    if ((layer_mask & PREZENT_LAYER_VIDEO_INPUT) != 0) live_video_input_enabled_ = false;
    if ((layer_mask & PREZENT_LAYER_SLIDE) != 0) {
        state_.live_slide_index = -1;
        auto_advance_active_ = false;
        auto_advance_seconds_ = 0;
    }
    if ((layer_mask & PREZENT_LAYER_MEDIA) != 0) {
        state_.active_media_path.clear();
        media_is_foreground_ = false;
        media_end_action_ = PREZENT_MEDIA_END_HOLD;
        ++media_revision_;
    }
    if ((layer_mask & PREZENT_LAYER_ANNOUNCEMENTS) != 0) announcement_text_.clear();
    if ((layer_mask & PREZENT_LAYER_PROPS) != 0) {
        ensure_render_cache_locked();
        for (auto& p : cached_props_) p.is_active = false;
        if (!sync_props_to_db_locked()) props_sync_pending_ = true;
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

// Writes the authoritative in-memory prop active flags to SQLite. Returns false if any write
// failed (e.g. database write-locked); cached_props_ remains authoritative on screen until synced.
bool ShowEngine::sync_props_to_db_locked() {
    ensure_render_cache_locked();
    bool ok = true;
    for (const auto& p : cached_props_) {
        if (!db_.set_prop_active(p.id, p.is_active)) ok = false;
    }
    if (ok) props_sync_pending_ = false;
    return ok;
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

PrezentStatus ShowEngine::set_stage_only_mode(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    if (stage_only_mode_ != enabled) {
        stage_only_mode_ = enabled;
        ++revision_;
    }
    return PREZENT_OK;
}

bool ShowEngine::stage_only_mode() const {
    std::lock_guard<std::mutex> lock(mu_);
    return stage_only_mode_;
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
    const int32_t failures = db_.failed_write_count();
    if (!db_.set_active_look(look_id)) return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    cached_active_look_id_ = look_id;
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
        // 64-bit: a duration row holding a huge negative number must not overflow the subtraction.
        out_current_sec = static_cast<int32_t>(
            std::clamp<int64_t>(int64_t{rec.duration_seconds} - elapsed_sec, -INT32_MAX, INT32_MAX));
        if (!rec.allow_overrun && out_current_sec < 0) out_current_sec = 0;
        out_overrun = out_current_sec < 0;
    } else {
        out_current_sec = elapsed_sec;
        out_overrun = false;
    }
    return format_mm_ss(out_current_sec);
}

bool ShowEngine::timer_exists_locked(const std::string& timer_id) const {
    ensure_render_cache_locked();
    return std::any_of(cached_timers_.begin(), cached_timers_.end(), [&](const db::TimerRecord& t) { return t.id == timer_id; });
}

std::vector<PrezentTimerSummary> ShowEngine::list_timers() const {
    std::lock_guard<std::mutex> lock(mu_);
    ensure_render_cache_locked();
    std::vector<PrezentTimerSummary> out;
    out.reserve(cached_timers_.size());
    for (const auto& rec : cached_timers_) {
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
    // Reachable from the unauthenticated LAN API: never create map entries for unknown ids.
    if (!timer_exists_locked(timer_id)) return PREZENT_ERR_NOT_FOUND;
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
    persist_journal_locked();  // a running countdown must survive a crash
    return PREZENT_OK;
}

PrezentStatus ShowEngine::timer_reset(const std::string& timer_id, int32_t new_duration_seconds) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!timer_exists_locked(timer_id)) return PREZENT_ERR_NOT_FOUND;
    if (new_duration_seconds >= 0) {
        if (!db_.update_timer_duration(timer_id, new_duration_seconds)) {
            return PREZENT_ERR_DB;
        }
        for (auto& t : cached_timers_) {
            if (t.id == timer_id) t.duration_seconds = new_duration_seconds;
        }
    }
    runtime_timers_[timer_id] = RuntimeTimer{};
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

std::vector<db::PropRecord> ShowEngine::list_props() const {
    std::lock_guard<std::mutex> lock(mu_);
    ensure_render_cache_locked();
    return cached_props_;
}

PrezentStatus ShowEngine::set_prop_active(const std::string& prop_id, bool active) {
    std::lock_guard<std::mutex> lock(mu_);
    ensure_render_cache_locked();
    auto it = std::find_if(cached_props_.begin(), cached_props_.end(),
                           [&](const db::PropRecord& p) { return p.id == prop_id; });
    if (it == cached_props_.end()) return PREZENT_ERR_NOT_FOUND;
    // Flush any deferred prop clears first so un-clearing PREZENT_LAYER_PROPS cannot resurrect old props.
    flush_deferred_writes_locked();
    const int32_t failures = db_.failed_write_count();
    if (!db_.set_prop_active(prop_id, active)) return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    it->is_active = active;
    if (active) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_PROPS);
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

std::optional<std::string> ShowEngine::create_prop(const std::string& name, const std::string& text, const std::string& position) {
    std::lock_guard<std::mutex> lock(mu_);
    db::PropRecord p;
    p.name = name;
    p.text_content = text;
    p.position = position.empty() ? "bottom_left" : position;
    auto id = db_.upsert_prop(p);
    if (id) invalidate_render_cache_locked();
    return id;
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
    persist_journal_locked();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::clear_message() {
    std::lock_guard<std::mutex> lock(mu_);
    active_message_text_.clear();
    has_message_expiry_ = false;
    ++revision_;
    persist_journal_locked();  // otherwise a restart would bring the dismissed alert back
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_stage_message(std::string_view message) {
    std::lock_guard<std::mutex> lock(mu_);
    stage_message_ = std::string(message);
    if (!db_.set_setting(kStageMessageSetting, stage_message_)) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return PREZENT_OK;
}

PrezentStageSnapshot ShowEngine::stage_snapshot() const {
    std::lock_guard<std::mutex> lock(mu_);
    ensure_render_cache_locked();
    PrezentStageSnapshot s{};
    const db::StageLayoutRecord* active_layout = nullptr;
    for (const auto& l : cached_stage_layouts_) {
        if (l.is_active) {
            active_layout = &l;
            break;
        }
    }
    if (!active_layout && !cached_stage_layouts_.empty()) active_layout = &cached_stage_layouts_[0];
    copy_str(s.layout_name, sizeof(s.layout_name), active_layout ? active_layout->name : "Default Stage");

    const bool show_cur = !active_layout || active_layout->show_current_slide;
    const bool show_next = !active_layout || active_layout->show_next_slide;
    const bool show_notes = !active_layout || active_layout->show_notes;
    const bool show_clock = !active_layout || active_layout->show_clock;
    const bool show_timer = !active_layout || active_layout->show_timer;
    const bool show_msg = !active_layout || active_layout->show_stage_message;

    // Stage Display honors Blackout, Logo, and Cleared Slide Layer, while remaining visible in Stage-Only mode!
    const bool slide_visible_on_stage =
        !state_.is_blackout && !state_.is_logo_active &&
        (state_.cleared_layers_mask & PREZENT_LAYER_SLIDE) == 0 &&
        !state_.live_item_id.empty() && state_.live_slide_index >= 0;

    if (slide_visible_on_stage) {
        const auto slides_ref = effective_slides_locked(state_.live_item_id);
        const auto& slides = *slides_ref;
        const size_t idx = static_cast<size_t>(state_.live_slide_index);
        if (idx < slides.size()) {
            if (show_cur) {
                copy_str(s.current_slide_text, sizeof(s.current_slide_text), slides[idx].slide.plain_text);
                copy_str(s.current_group_label, sizeof(s.current_group_label), slides[idx].slide.group_label);
                copy_str(s.current_secondary_text, sizeof(s.current_secondary_text), slides[idx].slide.secondary_text);
                copy_str(s.current_chords_text, sizeof(s.current_chords_text), slides[idx].slide.chords_text);
            }
            if (show_notes) {
                copy_str(s.slide_notes, sizeof(s.slide_notes), slides[idx].slide.notes);
            }
            if (!slides[idx].slide.chords_text.empty()) {
                copy_str(s.song_key, sizeof(s.song_key), music::detect_chordpro_key(slides[idx].slide.chords_text));
            } else {
                for (const auto& entry : slides) {
                    if (!entry.slide.chords_text.empty()) {
                        copy_str(s.song_key, sizeof(s.song_key), music::detect_chordpro_key(entry.slide.chords_text));
                        break;
                    }
                }
            }
            s.slide_progress_0_to_1 = static_cast<float>(idx + 1) / static_cast<float>(std::max<size_t>(1, slides.size()));
        }
        if (show_next && idx + 1 < slides.size()) {
            copy_str(s.next_slide_text, sizeof(s.next_slide_text), slides[idx + 1].slide.plain_text);
            copy_str(s.next_group_label, sizeof(s.next_group_label), slides[idx + 1].slide.group_label);
            copy_str(s.next_chords_text, sizeof(s.next_chords_text), slides[idx + 1].slide.chords_text);
        }
    }

    if (show_msg) copy_str(s.stage_message, sizeof(s.stage_message), stage_message_);
    if (show_clock) copy_str(s.system_clock, sizeof(s.system_clock), current_clock_string(false));

    if (show_timer && !cached_timers_.empty()) {
        // Pick the most urgent timer: overrun > running > paused > first configured timer.
        const db::TimerRecord* chosen = &cached_timers_[0];
        std::string chosen_fmt;
        bool chosen_overrun = false;
        int best_priority = -1;
        for (const auto& t : cached_timers_) {
            int32_t cur = 0;
            bool overrun = false;
            PrezentTimerState st = PREZENT_TIMER_STOPPED;
            std::string fmt = format_timer_locked(t, cur, overrun, st);
            const int prio = overrun ? 3 : (st == PREZENT_TIMER_RUNNING ? 2 : (st == PREZENT_TIMER_PAUSED ? 1 : 0));
            if (prio > best_priority) {
                best_priority = prio;
                chosen = &t;
                chosen_fmt = std::move(fmt);
                chosen_overrun = overrun;
            }
        }
        (void)chosen;
        copy_str(s.primary_timer_text, sizeof(s.primary_timer_text), chosen_fmt);
        s.timer_is_overrun = chosen_overrun ? 1 : 0;
    }

    s.stage_server_running = stage_server_.is_running() ? 1 : 0;
    s.stage_server_port = stage_server_.bound_port();
    return s;
}

PrezentStatus ShowEngine::next_slide() {
    std::string item_id;
    std::string slide_text;
    int32_t slide_index = -1;
    std::vector<PendingOutbound> outbound;
    {
        std::lock_guard<std::mutex> lock(mu_);
        bool entered_new_item = false;
        if (state_.live_item_id.empty()) {
            auto entries = db_.list_schedule_entries(state_.active_schedule_id);
            if (entries.empty()) return PREZENT_ERR_NOT_FOUND;
            const auto first_slides = effective_slides_locked(entries[0].item_id);
            if (first_slides->empty()) return PREZENT_ERR_NOT_FOUND;
            state_.live_item_id = entries[0].item_id;
            state_.live_slide_index = 0;
            entered_new_item = true;
        } else {
            const auto cur_slides = effective_slides_locked(state_.live_item_id);
            if (state_.live_slide_index + 1 < static_cast<int32_t>(cur_slides->size())) {
                ++state_.live_slide_index;
            } else {
                return PREZENT_OK;
            }
        }
        state_.is_blackout = false;
        state_.is_logo_active = false;
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
        if (entered_new_item) record_ccli_locked(state_.live_item_id);
        fire_slide_actions_locked(state_.live_item_id, state_.live_slide_index, outbound);
        arm_auto_advance_locked();
        ++revision_;
        persist_journal_locked();
        item_id = state_.live_item_id;
        slide_index = state_.live_slide_index;
        const auto slides = effective_slides_locked(item_id);
        if (static_cast<size_t>(slide_index) < slides->size()) slide_text = (*slides)[static_cast<size_t>(slide_index)].slide.plain_text;
    }
    send_outbound(outbound);
    dispatch_slide_changed(item_id, slide_index, slide_text);
    return PREZENT_OK;
}

PrezentStatus ShowEngine::previous_slide() {
    std::string item_id;
    std::string slide_text;
    int32_t slide_index = -1;
    std::vector<PendingOutbound> outbound;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (state_.live_item_id.empty() || state_.live_slide_index <= 0) return PREZENT_OK;
        --state_.live_slide_index;
        state_.is_blackout = false;
        state_.is_logo_active = false;
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
        fire_slide_actions_locked(state_.live_item_id, state_.live_slide_index, outbound);
        arm_auto_advance_locked();
        ++revision_;
        persist_journal_locked();
        item_id = state_.live_item_id;
        slide_index = state_.live_slide_index;
        const auto slides = effective_slides_locked(item_id);
        if (static_cast<size_t>(slide_index) < slides->size()) slide_text = (*slides)[static_cast<size_t>(slide_index)].slide.plain_text;
    }
    send_outbound(outbound);
    dispatch_slide_changed(item_id, slide_index, slide_text);
    return PREZENT_OK;
}

std::vector<db::MacroRecord> ShowEngine::list_macros() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_macros();
}

void ShowEngine::execute_macro_locked(const std::string& macro_id, std::vector<PendingOutbound>& outbound) {
    auto macro = db_.get_macro(macro_id);
    if (!macro) return;

    for (const auto& act : macro->actions) {
        if (act.action_kind == "set_look") {
            if (db_.set_active_look(act.target_id)) {
                cached_active_look_id_ = act.target_id;
            }
        } else if (act.action_kind == "clear_layers") {
            const uint32_t mask = act.payload.empty() ? PREZENT_LAYER_ALL : static_cast<uint32_t>(std::strtoul(act.payload.c_str(), nullptr, 10));
            state_.cleared_layers_mask |= mask;
            if ((mask & PREZENT_LAYER_VIDEO_INPUT) != 0) live_video_input_enabled_ = false;
            if ((mask & PREZENT_LAYER_SLIDE) != 0) state_.live_slide_index = -1;
            if ((mask & PREZENT_LAYER_MEDIA) != 0) { state_.active_media_path.clear(); ++media_revision_; }
            if ((mask & PREZENT_LAYER_PROPS) != 0) {
                ensure_render_cache_locked();
                for (auto& p : cached_props_) p.is_active = false;
                if (!sync_props_to_db_locked()) props_sync_pending_ = true;
            }
            if ((mask & PREZENT_LAYER_MESSAGES) != 0) { active_message_text_.clear(); has_message_expiry_ = false; }
        } else if (act.action_kind == "set_prop") {
            const bool on = (act.payload == "1" || act.payload == "true");
            ensure_render_cache_locked();
            for (auto& p : cached_props_) {
                if (p.id == act.target_id) p.is_active = on;
            }
            if (!sync_props_to_db_locked()) props_sync_pending_ = true;
            if (on) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_PROPS);
        } else if (act.action_kind == "set_mask") {
            mask_enabled_ = (act.payload == "1" || act.payload == "true");
            if (mask_enabled_) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_MASK);
        } else if (act.action_kind == "timer_start") {
            if (!timer_exists_locked(act.target_id)) continue;
            auto& rt = runtime_timers_[act.target_id];
            if (rt.state != PREZENT_TIMER_RUNNING) {
                rt.started_at = std::chrono::steady_clock::now();
                rt.state = PREZENT_TIMER_RUNNING;
            }
        } else if (act.action_kind == "timer_reset") {
            if (!timer_exists_locked(act.target_id)) continue;
            // Same rule as timer_reset(): a negative duration is "keep the current one".
            if (!act.payload.empty() && payload_int(act.payload) >= 0) {
                const int32_t dur = payload_int(act.payload);
                if (db_.update_timer_duration(act.target_id, dur)) {
                    for (auto& t : cached_timers_) {
                        if (t.id == act.target_id) t.duration_seconds = dur;
                    }
                }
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
            // Queued per-caller, sent outside mu_ so concurrent triggers never steal or reorder cues.
            PendingOutbound out;
            out.midi_channel = static_cast<uint8_t>(std::clamp(ch, 1, 16));
            out.midi_data1 = static_cast<uint8_t>(std::clamp(d1, 0, 127));
            out.midi_data2 = static_cast<uint8_t>(std::clamp(d2, 0, 127));
            outbound.push_back(std::move(out));
        } else if (act.action_kind == "atem_cmd") {
            // target_id = "cut"|"auto"|"program"|"preview"|"dsk1"|"dsk2", payload = integer param
            PendingOutbound out;
            out.is_atem = true;
            out.atem_command = act.target_id;
            out.atem_param = payload_int(act.payload);
            outbound.push_back(std::move(out));
        } else if (act.action_kind == "worship_pad") {
            if (act.target_id.empty() || act.target_id == "stop") {
                worship_pad_.stop(2000);
            } else {
                worship_pad_.start(act.target_id, 0.55f, 2000, "bus_foh");
            }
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
    if (act == "toggle_stage_only") {
        bool cur = false;
        { std::lock_guard<std::mutex> lock(mu_); cur = stage_only_mode_; }
        set_stage_only_mode(!cur);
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

void ShowEngine::fire_slide_actions_locked(const std::string& item_id, int32_t slide_index, std::vector<PendingOutbound>& outbound) {
    // Auto-present per-slide background/graphic media (e.g., PowerPoint slide graphics or attached motion loops)
    const auto slides_ref = effective_slides_locked(item_id);
    const auto& slides = *slides_ref;
    int32_t master_idx = slide_index;
    if (slide_index >= 0 && static_cast<size_t>(slide_index) < slides.size()) {
        master_idx = slides[static_cast<size_t>(slide_index)].master_slide_index;
        const std::string& slide_media = slides[static_cast<size_t>(slide_index)].slide.background_media_path;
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

    for (const auto& mid : db_.list_slide_macro_ids(item_id, master_idx)) {
        execute_macro_locked(mid, outbound);
    }
}

PrezentStatus ShowEngine::trigger_macro(const std::string& macro_id) {
    std::vector<PendingOutbound> outbound;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!db_.get_macro(macro_id)) return PREZENT_ERR_NOT_FOUND;
        execute_macro_locked(macro_id, outbound);
        persist_journal_locked();
    }
    send_outbound(outbound);
    return PREZENT_OK;
}

PrezentStatus ShowEngine::attach_macro_to_slide(const std::string& item_id, int32_t slide_index, const std::string& macro_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    return write_status_locked(db_.attach_macro_to_slide(item_id, slide_index, macro_id), failures, PREZENT_ERR_INVALID_ARG);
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
    ++revision_;  // the renderer and UIs poll the revision to notice audio starting/stopping
    return PREZENT_OK;
}

PrezentStatus ShowEngine::stop_audio() {
    std::lock_guard<std::mutex> lock(mu_);
    active_audio_track_id_.clear();
    active_audio_path_.clear();
    ++revision_;
    return PREZENT_OK;
}

PrezentBroadcastStatus ShowEngine::broadcast_status() {
    // Probing loads vendor runtimes and enumerates capture hardware: never under mu_. If a frame
    // is being sent right now the NDI runtime is plainly loaded, so there is nothing to probe.
    if (std::unique_lock<std::mutex> ndi_lock(ndi_mu_, std::try_to_lock); ndi_lock.owns_lock()) {
        const bool available = ndi_bridge_.probe();
        std::lock_guard<std::mutex> lock(mu_);
        ndi_runtime_available_ = available;
    }
    const bool decklink_available = decklink_engine_.probe();  // has its own lock

    std::lock_guard<std::mutex> lock(mu_);
    PrezentBroadcastStatus st{};
    st.ndi_runtime_available = ndi_runtime_available_ ? 1 : 0;
    st.ndi_sender_active = ndi_sender_active_ ? 1 : 0;
    st.decklink_runtime_available = decklink_available ? 1 : 0;
    st.live_video_input_enabled = live_video_input_enabled_ ? 1 : 0;
    copy_str(st.ndi_source_name, sizeof(st.ndi_source_name), ndi_source_name_);
    copy_str(st.active_audio_track_path, sizeof(st.active_audio_track_path), active_audio_path_);
    copy_str(st.active_audio_bus_id, sizeof(st.active_audio_bus_id), active_audio_bus_id_);
    st.active_audio_channel_start = active_audio_channel_start_;
    return st;
}

void ShowEngine::note_output_config_changed() {
    std::lock_guard<std::mutex> lock(mu_);
    ++revision_;
}

PrezentStatus ShowEngine::set_ndi_enabled(bool enabled, std::string_view source_name) {
    std::lock_guard<std::mutex> ndi_lock(ndi_mu_);
    bool started = false;
    if (enabled) {
        started = ndi_bridge_.start_sender(source_name.empty() ? "Prezent Output" : std::string(source_name));
    } else {
        ndi_bridge_.stop_sender();
    }
    std::lock_guard<std::mutex> lock(mu_);
    ndi_runtime_available_ = ndi_bridge_.is_runtime_available();
    ndi_sender_active_ = ndi_bridge_.is_sender_active();
    ndi_source_name_ = ndi_bridge_.source_name();
    ++revision_;  // the renderer starts/stops its offscreen pass when an output is toggled
    return (!enabled || started) ? PREZENT_OK : PREZENT_ERR_NOT_FOUND;
}

PrezentStatus ShowEngine::submit_ndi_rgba_frame(const uint8_t* rgba, uint32_t width, uint32_t height) {
    if (!rgba || width == 0 || height == 0) return PREZENT_ERR_INVALID_ARG;
    // The send is synchronous (it copies or encodes the whole frame): ndi_mu_ only, never mu_.
    std::lock_guard<std::mutex> ndi_lock(ndi_mu_);
    if (!ndi_bridge_.is_sender_active()) return PREZENT_ERR_NOT_FOUND;
    return ndi_bridge_.send_rgba_frame(rgba, width, height) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus ShowEngine::set_live_video_input_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    live_video_input_enabled_ = enabled;
    if (enabled) state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_VIDEO_INPUT);
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

std::string ShowEngine::resolve_linked_text_locked(std::string_view input) const {
    std::string out(input);
    if (out.find('{') == std::string::npos) return out;
    ensure_render_cache_locked();

    replace_all(out, "{clock:12h}", current_clock_string(false));
    replace_all(out, "{clock:24h}", current_clock_string(true));

    for (const auto& t : cached_timers_) {
        int32_t cur = 0;
        bool overrun = false;
        PrezentTimerState st = PREZENT_TIMER_STOPPED;
        const std::string fmt = format_timer_locked(t, cur, overrun, st);
        replace_all(out, "{timer:" + t.id + "}", fmt);
        if (t.id == "timer_countdown") replace_all(out, "{timer:countdown}", fmt);
        if (t.id == "timer_sermon") replace_all(out, "{timer:sermon}", fmt);
    }

    if (!state_.live_item_id.empty() && state_.live_slide_index >= 0) {
        const auto slides_ref = effective_slides_locked(state_.live_item_id);
        const auto& slides = *slides_ref;
        const size_t idx = static_cast<size_t>(state_.live_slide_index);
        if (idx < slides.size()) replace_all(out, "{slide:current}", slides[idx].slide.plain_text);
        if (idx + 1 < slides.size()) replace_all(out, "{slide:next}", slides[idx + 1].slide.plain_text);
        const std::string title = item_title_locked(state_.live_item_id);
        if (!title.empty()) {
            replace_all(out, "{scripture:ref}", title);
        }
    }
    return out;
}

namespace {
// A pasted paragraph in the scripture box used to hold the engine mutex for seconds to minutes
// (and with it every render snapshot). No reference or keyword search needs more than this.
constexpr size_t kMaxScriptureQueryBytes = 256;
std::string_view clamp_scripture_query(std::string_view q) { return q.substr(0, kMaxScriptureQueryBytes); }
} // namespace

std::string ShowEngine::resolve_linked_text(std::string_view input) const {
    std::lock_guard<std::mutex> lock(mu_);
    return resolve_linked_text_locked(input);
}

std::optional<db::ScriptureLookupResult> ShowEngine::lookup_scripture(std::string_view bible_abbrev, std::string_view query) const {
    query = clamp_scripture_query(query);
    auto parsed = scripture::parse_reference(query);
    if (!parsed) return std::nullopt;
    std::lock_guard<std::mutex> lock(mu_);
    return db_.lookup_scripture(bible_abbrev, *parsed);
}

std::vector<db::ScriptureSearchHitRecord> ShowEngine::search_scripture_keyword(std::string_view bible_abbrev, std::string_view keyword_query, int32_t max_hits) const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.search_scripture_keyword(bible_abbrev, clamp_scripture_query(keyword_query), max_hits);
}

std::vector<scripture::ScriptureSuggestion> ShowEngine::suggest_scripture(std::string_view bible_abbrev, std::string_view query, int32_t max_suggestions) const {
    std::lock_guard<std::mutex> lock(mu_);
    return scripture::suggest_scripture(db_, bible_abbrev, clamp_scripture_query(query), max_suggestions);
}

std::optional<std::string> ShowEngine::add_scripture_to_schedule(std::string_view bible_abbrev, std::string_view query, int32_t insert_index) {
    query = clamp_scripture_query(query);
    auto parsed = scripture::parse_reference(query);
    if (!parsed) return std::nullopt;
    std::lock_guard<std::mutex> lock(mu_);
    auto lookup = db_.lookup_scripture(bible_abbrev, *parsed);
    if (!lookup) return std::nullopt;
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    return noting_write_failure(db_, [&] { return db_.insert_scripture_into_schedule(state_.active_schedule_id, *lookup, insert_index); });
}

// Every import below reads and parses its (untrusted, possibly huge or deliberately slow) input
// without mu_; LockedImportSink takes the lock for each database write only.
scripture::BibleImportReport ShowEngine::import_bible_file(const std::string& path, std::string_view abbrev_override, std::string_view name_override) {
    LockedImportSink sink(*this);
    return scripture::import_bible_from_path(sink, path, abbrev_override, name_override);
}

importers::MigrationImportReport ShowEngine::import_propresenter_workspace(const std::string& root_dir) {
    LockedImportSink sink(*this);
    return importers::import_propresenter_workspace(sink, root_dir);
}

importers::MigrationImportReport ShowEngine::import_easyworship_workspace(const std::string& root_dir) {
    LockedImportSink sink(*this);
    return importers::import_easyworship_workspace(sink, root_dir);
}

importers::FormatImportReport ShowEngine::import_format_file(const std::string& file_path) {
    LockedImportSink sink(*this);
    if (!importers::is_pptx_zip_file(file_path)) return importers::import_ecosystem_format_file(sink, file_path);

    // Graphics extracted by an import that has not committed yet are referenced by no slide, so
    // another import finishing first must not prune them: one PowerPoint import at a time.
    std::lock_guard<std::mutex> pptx_lock(pptx_import_mu_);
    std::string media_dir;
    {
        std::lock_guard<std::mutex> lock(mu_);
        media_dir = media_dir_locked();
    }
    // This engine's own Media folder: the process-wide default belongs to whichever engine started last.
    const auto unpacked = importers::unpack_pptx_presentation(file_path, importers::path_from_utf8(media_dir));
    const auto report = importers::commit_unpacked_pptx(sink, unpacked);
    prune_pptx_media_cache();
    return report;
}

// Every import of an edited deck extracts its graphics again under a new archive id; without this
// the cache only ever grows. Deletes nothing unless every possible reference is known.
void ShowEngine::prune_pptx_media_cache() {
    namespace fs = std::filesystem;
    std::vector<std::string> referenced;
    fs::path library;
    fs::path media_dir;
    {
        std::lock_guard<std::mutex> lock(mu_);
        // An in-memory library keeps its graphics in the system temp directory, shared with other processes.
        if (db_.is_in_memory() || !db_.list_slide_media_paths(referenced)) return;
        referenced.push_back(state_.active_media_path);  // may outlive its slide while it is on screen
        std::error_code abs_ec;
        library = fs::absolute(importers::path_from_utf8(db_.path()), abs_ec);
        media_dir = importers::path_from_utf8(media_dir_locked());
    }
    // The Media folder serves every library in this folder (a second library, a backup copy that
    // may be restored), and their slides are unknown here: prune only when this library is alone.
    // Ignore quarantined `.corrupt-*` backups so a past recovery does not disable pruning forever.
    std::error_code ec;
    for (fs::directory_iterator it(library.parent_path(), ec), end; it != end; it.increment(ec)) {
        if (ec) return;
        std::error_code entry_ec;
        if (it->path().filename() == library.filename() || !it->is_regular_file(entry_ec)) continue;
        const std::string fname = importers::path_to_utf8(it->path().filename());
        if (fname.find(".corrupt-") != std::string::npos) continue;
        std::ifstream f(it->path(), std::ios::binary);
        char magic[15]{};
        f.read(magic, sizeof(magic));
        if (f.gcount() == sizeof(magic) && std::string_view(magic, sizeof(magic)) == "SQLite format 3") return;
    }
    if (ec) return;
    importers::prune_pptx_media_cache(media_dir, referenced);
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
    // Unpack & stream multi-GB media, and parse the manifest, completely OUTSIDE mu_!
    const auto unpacked = bundle::unpack_pztpkg_archive(src_path, media_extract_dir);
    const std::string schedule_id = schedule_id_for_import();
    LockedImportSink sink(*this);
    return bundle::commit_unpacked_pztpkg(sink, schedule_id, unpacked);
}

PrezentStatus ShowEngine::clear_schedule() {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
    const auto before = db_.list_schedule_entries(sched_id);
    const int32_t failures_before = db_.failed_write_count();
    const bool ok = db_.clear_schedule(sched_id);
    if (ok) {
        if (!before.empty()) {
            UndoEntry u;
            u.kind = UndoEntry::Kind::Schedule;
            u.label = "Clear Schedule";
            u.target_id = sched_id;
            u.schedule_before = before;
            push_undo_locked(std::move(u));
        }
        ++revision_;
    }
    return write_status_locked(ok, failures_before, PREZENT_ERR_DB);
}

bundle::BackupReport ShowEngine::create_backup(
    const std::string& dest_backup_path,
    const std::string& ui_prefs_json,
    bool include_media) const {
    bundle::PreparedBackupSnapshot prep;
    {
        std::lock_guard<std::mutex> lock(mu_);
        prep = bundle::prepare_backup_snapshot(db_, ui_prefs_json, include_media);
    }
    // Pack manifest, SQLite snapshot, UI prefs, and optional media into .pztbackup OUTSIDE mu_!
    return bundle::write_prepared_backup(prep, dest_backup_path);
}

bundle::BackupReport ShowEngine::restore_backup(
    const std::string& src_backup_path,
    const std::string& media_extract_dir,
    std::string* out_ui_prefs_json) {
    namespace fs = std::filesystem;
    bundle::BackupReport rep;

    std::string effective_media_dir = media_extract_dir;
    if (effective_media_dir.empty()) {
        std::lock_guard<std::mutex> lock(mu_);
        effective_media_dir = media_dir_locked();
    }

    // Extract & validate the untrusted archive completely OUTSIDE mu_!
    auto unpacked = bundle::unpack_and_validate_backup(src_backup_path, effective_media_dir);
    struct TempCleanup {
        std::string path;
        ~TempCleanup() { bundle::cleanup_temp_sqlite(path); }
    } guard{unpacked.temp_sqlite_path};

    if (!unpacked.ok) {
        rep.message = unpacked.error;
        return rep;
    }

    // Canonical lock order: bible_write_mu_ -> mu_ so no detached Bible write overlaps the restore.
    {
        std::scoped_lock<std::mutex, std::mutex> locks(bible_write_mu_, mu_);
        std::string restore_err;
        if (!db_.restore_from_validated_file(unpacked.temp_sqlite_path, &restore_err)) {
            rep.message = restore_err.empty() ? "Failed to restore backup into live database." : restore_err;
            return rep;
        }
        if (!unpacked.restored_media_map.empty()) {
            db_.remap_missing_slide_media_paths(unpacked.restored_media_map);
        }
        reload_runtime_state_from_db_locked();
    }

    if (out_ui_prefs_json) *out_ui_prefs_json = unpacked.ui_prefs_json;

    std::error_code sz_ec;
    rep.ok = true;
    rep.includes_media = unpacked.includes_media;
    rep.items_count = unpacked.stats.items_count;
    rep.schedules_count = unpacked.stats.schedules_count;
    rep.screens_count = unpacked.stats.screens_count;
    rep.themes_count = unpacked.stats.themes_count;
    rep.macros_count = unpacked.stats.macros_count;
    rep.media_files_count = unpacked.media_files_count;
    rep.created_at = unpacked.created_at;
    rep.total_bytes = static_cast<uint64_t>(fs::file_size(importers::path_from_utf8(src_backup_path), sz_ec));
    rep.message = "Restored full configuration backup (" + std::to_string(rep.items_count) + " library items, " +
                  std::to_string(rep.schedules_count) + " schedule(s), " +
                  std::to_string(rep.screens_count) + " screen(s)).";
    return rep;
}

bundle::ScheduleFileReport ShowEngine::save_schedule_file(
    const std::string& dest_path,
    const std::string& schedule_name_override,
    bool include_media) const {
    if (bundle::is_zip_or_pztpkg_path(dest_path)) {
        const auto br = export_pztpkg(dest_path, include_media);
        bundle::ScheduleFileReport out;
        out.ok = br.ok;
        out.items_count = br.items_count;
        out.slides_count = br.slides_count;
        out.media_files_count = br.media_files_count;
        out.schedule_name = schedule_name_override;
        out.message = br.message;
        return out;
    }

    bundle::PreparedScheduleFileExport prep;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
        prep = bundle::prepare_schedule_file_export(db_, sched_id, schedule_name_override);
    }
    return bundle::write_prepared_schedule_file(prep, dest_path);
}

bundle::ScheduleFileReport ShowEngine::load_schedule_file(
    const std::string& src_path,
    const std::string& media_extract_dir,
    bool replace_existing) {
    bundle::ScheduleFileReport rep;
    rep.replaced_existing = replace_existing;

    // 1. Self-contained ZIP64 .pztpkg bundle
    if (bundle::is_zip_or_pztpkg_path(src_path)) {
        std::string effective_media = media_extract_dir;
        if (effective_media.empty()) {
            std::lock_guard<std::mutex> lock(mu_);
            effective_media = media_dir_locked();
        }
        const auto unpacked = bundle::unpack_pztpkg_archive(src_path, effective_media);
        if (!unpacked.ok) {
            rep.message = unpacked.error;
            return rep;
        }
        const std::string sched_id = schedule_id_for_import();
        if (replace_existing) {
            std::lock_guard<std::mutex> lock(mu_);
            db_.clear_schedule(sched_id);
        }
        LockedImportSink sink(*this);
        const auto br = bundle::commit_unpacked_pztpkg(sink, sched_id, unpacked);
        rep.ok = br.ok;
        rep.items_count = br.items_count;
        rep.slides_count = br.slides_count;
        rep.media_files_count = br.media_files_count;
        rep.schedule_name = importers::path_to_utf8(importers::path_from_utf8(src_path).stem());
        rep.message = br.message;
        if (rep.ok) {
            std::lock_guard<std::mutex> lock(mu_);
            ++revision_;
        }
        return rep;
    }

    // 2. Lightweight .pztsched JSON schedule file (parsed completely OUTSIDE mu_)
    const auto parsed = bundle::parse_schedule_file(src_path);
    if (!parsed.ok) {
        rep.message = parsed.error;
        return rep;
    }

    const std::string sched_id = schedule_id_for_import();
    rep.schedule_name = parsed.schedule_name;

    {
        std::lock_guard<std::mutex> lock(mu_);
        if (replace_existing) {
            if (!db_.clear_schedule(sched_id)) {
                rep.message = "Could not clear current schedule before opening file.";
                return rep;
            }
            if (!parsed.schedule_name.empty()) {
                db_.update_schedule_metadata(sched_id, parsed.schedule_name, parsed.service_date);
            }
        }

        for (const auto& item : parsed.items) {
            std::string target_item_id;
            if (!item.item_id.empty() && db_.item_exists_with_slides(item.item_id)) {
                target_item_id = item.item_id;
                rep.slides_count += static_cast<int32_t>(db_.list_item_slides(target_item_id).size());
            } else if (!item.slides.empty()) {
                const std::string lib_name = (item.kind == "scripture") ? "Scripture Readings" : "Imported Schedules";
                if (auto created = noting_write_failure(db_, [&] {
                        return db_.import_song_item(
                            lib_name,
                            item.title.empty() ? "Untitled" : item.title,
                            item.author,
                            item.copyright,
                            item.ccli_number,
                            "pztsched",
                            item.slides);
                    })) {
                    target_item_id = *created;
                    rep.slides_count += static_cast<int32_t>(item.slides.size());
                }
            }
            if (!target_item_id.empty()) {
                if (noting_write_failure(db_, [&] { return db_.add_item_to_schedule(sched_id, target_item_id, -1); })) {
                    rep.items_count += 1;
                }
            }
        }
        ++revision_;
    }

    rep.ok = true;
    rep.message = std::string(replace_existing ? "Opened schedule \"" : "Imported schedule \"") +
                  rep.schedule_name + "\" (" + std::to_string(rep.items_count) + " items, " +
                  std::to_string(rep.slides_count) + " slides).";
    return rep;
}

std::vector<db::CcliUsageRecord> ShowEngine::list_ccli_usage() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_ccli_usage();
}

bool ShowEngine::export_ccli_report(const std::string& dest_path, std::string_view format_csv_or_json) const {
    std::vector<db::CcliUsageRecord> rows;
    {
        std::lock_guard<std::mutex> lock(mu_);
        rows = db_.list_ccli_usage();
    }
    // The destination may be a slow or stalled disk (USB stick, network share): write it unlocked.
    return ecosystem::write_ccli_report(rows, dest_path, format_csv_or_json);
}

ecosystem::PcoSyncReport ShowEngine::import_pco_plan_json(std::string_view pco_json) {
    const std::string schedule_id = schedule_id_for_import();
    LockedImportSink sink(*this);
    return ecosystem::import_pco_plan_json(sink, schedule_id, pco_json);
}

scripture::BibleImportReport ShowEngine::ingest_byok_bible_json(
    std::string_view provider, std::string_view bible_abbrev, std::string_view response_json) {
    LockedImportSink sink(*this);
    return ecosystem::ingest_byok_bible_json(sink, provider, bible_abbrev, response_json);
}

PrezentScreenWarpConfig ShowEngine::get_screen_warp(const std::string& screen_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string key = screen_id.empty() ? active_preview_screen_id_ : screen_id;
    if (auto it = warp_cache_.find(key); it != warp_cache_.end()) {
        return it->second;
    }
    auto cfg = db_.get_screen_warp(key);
    production::sanitize_warp_config(cfg);  // rows stored by earlier versions were not validated
    warp_cache_[key] = cfg;
    return cfg;
}

PrezentStatus ShowEngine::set_screen_warp(const PrezentScreenWarpConfig& raw_cfg) {
    // Caller memory: screen_id may be unterminated and the floats anything at all (NaN, inf, negative sizes).
    PrezentScreenWarpConfig cfg = raw_cfg;
    production::sanitize_warp_config(cfg);
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    if (!db_.upsert_screen_warp(cfg)) return write_status_locked(false, failures, PREZENT_ERR_INVALID_ARG);
    const std::string key = cfg.screen_id[0] ? std::string(cfg.screen_id) : active_preview_screen_id_;
    warp_cache_[key] = cfg;
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::reset_screen_warp(const std::string& screen_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string key = screen_id.empty() ? active_preview_screen_id_ : screen_id;
    const int32_t failures = db_.failed_write_count();
    if (!db_.reset_screen_warp(key)) return write_status_locked(false, failures, PREZENT_ERR_INVALID_ARG);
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
    // The recording / streaming flags are part of what UIs and the renderer poll the revision
    // for; without the bump a start or a (self-)stop went unnoticed until the next slide change.
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::stop_program_recording() {
    std::lock_guard<std::mutex> lock(mu_);
    if (is_recording_) ++revision_;
    is_recording_ = false;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_rtmp_stream(bool enabled, const std::string& rtmp_url, uint32_t bitrate_kbps) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!enabled) {
        if (is_streaming_rtmp_) ++revision_;
        is_streaming_rtmp_ = false;
        return PREZENT_OK;
    }
    if (rtmp_url.rfind("rtmp://", 0) != 0 && rtmp_url.rfind("rtmps://", 0) != 0) {
        return PREZENT_ERR_INVALID_ARG;
    }
    rtmp_url_ = rtmp_url;
    if (bitrate_kbps > 0) video_bitrate_kbps_ = bitrate_kbps;
    is_streaming_rtmp_ = true;
    ++revision_;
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
    if (!db_.set_setting(kLiveCaptionsSetting, enabled ? "1" : "0")) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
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
    if (!db_.set_setting(kActiveLocaleSetting, active_locale_)) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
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
    const std::string schedule_id = schedule_id_for_import();
    LockedImportSink sink(*this);
    return ecosystem::import_smart_song_paste(sink, schedule_id, raw_text, add_to_schedule);
}

std::optional<std::string> ShowEngine::import_online_song_hit(const PrezentOnlineSongHit& hit, bool add_to_schedule) {
    const std::string schedule_id = schedule_id_for_import();
    LockedImportSink sink(*this);
    return ecosystem::import_online_song_hit(sink, schedule_id, hit, add_to_schedule);
}

int32_t ShowEngine::seed_public_domain_hymnal() {
    std::lock_guard<std::mutex> lock(mu_);
    return noting_write_failure(db_, [&] { return ecosystem::seed_public_domain_hymnal(db_); });
}

std::vector<PrezentBibleTranslationSummary> ShowEngine::list_bible_translations() const {
    std::lock_guard<std::mutex> lock(mu_);
    return ecosystem::list_bible_translations(db_);
}

scripture::BibleImportReport ShowEngine::ingest_scripture_paste(
    std::string_view bible_abbrev, std::string_view reference_hint, std::string_view raw_text) {
    LockedImportSink sink(*this);
    return ecosystem::ingest_scripture_paste(sink, bible_abbrev, reference_hint, raw_text);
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
    const std::string schedule_id = schedule_id_for_import();
    LockedImportSink sink(*this);
    return ecosystem::save_edited_song(
        sink, schedule_id, title, author, copyright, ccli_number,
        source_origin, lyrics_text, max_lines_per_slide, add_to_schedule);
}

bool ShowEngine::has_deterministic_text_engine() const {
    std::lock_guard<std::mutex> lock(text_mu_);
    return text_renderer_.is_available();
}

layout::RenderedBitmap ShowEngine::render_slide_bitmap(std::string_view main_text, std::string_view reference_footer, uint32_t width, uint32_t height) {
    std::lock_guard<std::mutex> lock(text_mu_);
    layout::SlideRenderStyle style;
    style.width = width;
    style.height = height;
    style.base_font_size = std::max(28.0f, static_cast<float>(height) * 0.062f);
    style.min_font_size = std::max(18.0f, static_cast<float>(height) * 0.028f);
    return text_renderer_.render_slide(main_text, reference_footer, style);
}

layout::RenderedBitmap ShowEngine::render_styled_overlay_bitmap(const PrezentRenderSnapshot& snap, uint32_t width, uint32_t height) {
    std::lock_guard<std::mutex> lock(text_mu_);
    return text_renderer_.render_styled_overlay(snap, width, height);
}

std::vector<PrezentThemeConfig> ShowEngine::list_theme_configs() const {
    std::lock_guard<std::mutex> lock(mu_);
    const auto list = db_.list_themes();
    std::vector<PrezentThemeConfig> out;
    out.reserve(list.size());
    for (const auto& t : list) out.push_back(theme_record_to_config(t));
    return out;
}

std::optional<PrezentThemeConfig> ShowEngine::get_theme_config(const std::string& theme_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto rec = db_.get_theme(theme_id);
    if (!rec) return std::nullopt;
    return theme_record_to_config(*rec);
}

std::optional<std::string> ShowEngine::save_theme_config(const PrezentThemeConfig& theme) {
    std::lock_guard<std::mutex> lock(mu_);
    auto rec = theme_config_to_record(theme);
    if (rec.name.empty()) return std::nullopt;
    const auto before = rec.id.empty() ? std::nullopt : db_.get_theme(rec.id);
    auto id = noting_write_failure(db_, [&] { return db_.upsert_theme_returning_id(rec); });
    if (id) {
        rec.id = *id;
        UndoEntry u;
        u.kind = UndoEntry::Kind::Theme;
        u.label = before ? ("Edit Theme " + rec.name) : ("Create Theme " + rec.name);
        u.target_id = *id;
        u.theme_before = before;
        u.theme_after = rec;
        push_undo_locked(std::move(u));
        invalidate_render_cache_locked();
        ++revision_;
    }
    return id;
}

PrezentStatus ShowEngine::delete_theme(const std::string& theme_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    if (!db_.delete_theme(theme_id)) {
        return write_status_locked(false, failures, PREZENT_ERR_INVALID_ARG);
    }
    invalidate_render_cache_locked();
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::apply_theme_to_item(const std::string& item_id, const std::string& theme_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    if (!db_.set_item_default_theme(item_id, theme_id)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    invalidate_render_cache_locked();
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::apply_theme_to_schedule(const std::string& theme_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
    const int32_t failures = db_.failed_write_count();
    if (!db_.set_schedule_items_theme(sched_id, theme_id)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    invalidate_render_cache_locked();
    ++revision_;
    return PREZENT_OK;
}

std::string ShowEngine::get_item_theme_id(const std::string& item_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto meta = item_metadata_locked(item_id);
    return meta ? meta->default_theme_id : std::string{};
}

std::vector<std::string> ShowEngine::available_font_families() const {
    std::lock_guard<std::mutex> lock(text_mu_);
    return text_renderer_.available_font_families();
}

layout::RenderedBitmap ShowEngine::render_theme_preview_bitmap(
    const PrezentThemeConfig& theme,
    std::string_view sample_text,
    std::string_view copyright_text,
    uint32_t width,
    uint32_t height) {
    std::lock_guard<std::mutex> lock(text_mu_);
    return text_renderer_.render_theme_preview(theme, sample_text, copyright_text, width, height);
}

PrezentCopyrightConfig ShowEngine::copyright_config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return copyright_config_;
}

PrezentStatus ShowEngine::set_copyright_config(const PrezentCopyrightConfig& cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    PrezentCopyrightConfig clean = cfg;
    const int mode_i = std::clamp(static_cast<int>(cfg.mode), 0, 4);
    clean.mode = static_cast<PrezentCopyrightDisplayMode>(mode_i);
    clean.font_size_ratio = (cfg.font_size_ratio >= 0.012f && cfg.font_size_ratio <= 0.06f) ? cfg.font_size_ratio : 0.022f;
    clean.show_title = cfg.show_title ? 1 : 0;
    clean.show_author = cfg.show_author ? 1 : 0;
    clean.show_copyright = cfg.show_copyright ? 1 : 0;
    clean.show_ccli = cfg.show_ccli ? 1 : 0;
    const std::string lic = trim_copy(std::string_view(cfg.ccli_license_number, strnlen(cfg.ccli_license_number, sizeof(cfg.ccli_license_number))));
    copy_str(clean.ccli_license_number, sizeof(clean.ccli_license_number), lic);
    copyright_config_ = clean;

    const int flags = (clean.show_title ? 1 : 0) | (clean.show_author ? 2 : 0) |
                      (clean.show_copyright ? 4 : 0) | (clean.show_ccli ? 8 : 0);
    bool ok = true;
    if (!db_.set_setting(kCopyrightModeSetting, std::to_string(mode_i))) ok = false;
    if (!db_.set_setting(kCopyrightLicenseSetting, lic)) ok = false;
    if (!db_.set_setting(kCopyrightFlagsSetting, std::to_string(flags))) ok = false;
    if (!db_.set_setting(kCopyrightFontRatioSetting, std::to_string(clean.font_size_ratio))) ok = false;
    if (!ok) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return PREZENT_OK;
}

std::vector<PrezentArrangementInfo> ShowEngine::list_item_arrangements(const std::string& item_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    const auto list = db_.list_item_arrangements(item_id);
    const auto master = slides_locked(item_id);
    std::vector<PrezentArrangementInfo> out;
    out.reserve(list.size());
    for (const auto& a : list) {
        PrezentArrangementInfo info{};
        copy_str(info.id, sizeof(info.id), a.id);
        copy_str(info.item_id, sizeof(info.item_id), a.item_id);
        copy_str(info.name, sizeof(info.name), a.name);
        info.is_default = a.is_default ? 1 : 0;
        copy_str(info.group_sequence_csv, sizeof(info.group_sequence_csv), join_csv_groups(a.group_sequence));
        int32_t eff_count = 0;
        for (const auto& grp : a.group_sequence) {
            const std::string want = lower_ascii_copy(trim_copy(grp));
            for (const auto& sl : *master) {
                if (lower_ascii_copy(trim_copy(sl.group_label)) == want) ++eff_count;
            }
        }
        info.effective_slide_count = eff_count > 0 ? eff_count : static_cast<int32_t>(master->size());
        out.push_back(info);
    }
    return out;
}

std::optional<std::string> ShowEngine::save_item_arrangement(
    const std::string& item_id,
    const std::string& arrangement_id,
    std::string_view name,
    std::string_view group_sequence_csv,
    bool set_as_default) {
    std::lock_guard<std::mutex> lock(mu_);
    db::SongArrangementRecord rec;
    rec.id = arrangement_id;
    rec.item_id = item_id;
    rec.name = trim_copy(name);
    rec.group_sequence = split_csv_groups(group_sequence_csv);
    rec.is_default = set_as_default;
    if (rec.item_id.empty() || rec.name.empty()) return std::nullopt;
    auto saved_id = noting_write_failure(db_, [&] { return db_.upsert_item_arrangement(rec); });
    if (saved_id) {
        if (set_as_default) {
            const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
            db_.set_schedule_item_arrangement(sched_id, item_id, *saved_id);
        }
        effective_slide_cache_.clear();
        ++revision_;
    }
    return saved_id;
}

PrezentStatus ShowEngine::delete_item_arrangement(const std::string& arrangement_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    if (!db_.delete_item_arrangement(arrangement_id)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    effective_slide_cache_.clear();
    if (!state_.live_item_id.empty() && state_.live_slide_index >= 0) {
        const int32_t n = static_cast<int32_t>(effective_slides_locked(state_.live_item_id)->size());
        if (n <= 0) state_.live_slide_index = -1;
        else if (state_.live_slide_index >= n) state_.live_slide_index = n - 1;
    }
    ++revision_;
    return PREZENT_OK;
}

PrezentStatus ShowEngine::set_active_item_arrangement(const std::string& item_id, const std::string& arrangement_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
    const int32_t failures = db_.failed_write_count();
    if (!db_.set_schedule_item_arrangement(sched_id, item_id, arrangement_id)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    effective_slide_cache_.clear();
    if (state_.live_item_id == item_id && state_.live_slide_index >= 0) {
        const int32_t n = static_cast<int32_t>(effective_slides_locked(item_id)->size());
        if (n <= 0) state_.live_slide_index = -1;
        else if (state_.live_slide_index >= n) state_.live_slide_index = n - 1;
    }
    if (state_.preview_item_id == item_id && state_.preview_slide_index >= 0) {
        const int32_t n = static_cast<int32_t>(effective_slides_locked(item_id)->size());
        if (n <= 0) state_.preview_slide_index = -1;
        else if (state_.preview_slide_index >= n) state_.preview_slide_index = n - 1;
    }
    ++revision_;
    persist_journal_locked();
    return PREZENT_OK;
}

std::string ShowEngine::get_active_item_arrangement(const std::string& item_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
    return db_.get_schedule_item_arrangement(sched_id, item_id);
}

std::vector<PrezentEffectiveSlideInfo> ShowEngine::list_effective_slides(const std::string& item_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    const auto list = effective_slides_locked(item_id);
    std::vector<PrezentEffectiveSlideInfo> out;
    out.reserve(list->size());
    for (const auto& e : *list) {
        PrezentEffectiveSlideInfo info{};
        info.effective_index = e.effective_index;
        info.master_slide_index = e.master_slide_index;
        copy_str(info.group_label, sizeof(info.group_label), e.slide.group_label);
        copy_str(info.group_color, sizeof(info.group_color), e.slide.group_color);
        copy_str(info.text, sizeof(info.text), e.slide.plain_text);
        copy_str(info.notes, sizeof(info.notes), e.slide.notes);
        copy_str(info.background_media_path, sizeof(info.background_media_path), e.slide.background_media_path);
        copy_str(info.secondary_text, sizeof(info.secondary_text), e.slide.secondary_text);
        copy_str(info.chords_text, sizeof(info.chords_text), e.slide.chords_text);
        info.transition_kind = e.slide.transition_kind;
        info.has_transition_override = e.slide.has_transition_override ? 1 : 0;
        info.transition_duration_ms = e.slide.transition_duration_ms;
        out.push_back(info);
    }
    return out;
}

void ShowEngine::invalidate_render_cache_locked() {
    render_cache_valid_ = false;
    cached_item_titles_.clear();
    cached_item_meta_.clear();
}

void ShowEngine::ensure_render_cache_locked() const {
    const uint64_t epoch = db_.slides_epoch();
    if (render_cache_valid_ && epoch == render_cache_epoch_) return;

    render_cache_epoch_ = epoch;
    render_cache_valid_ = true;
    cached_item_titles_.clear();
    cached_item_meta_.clear();

    cached_active_look_id_ = "look_worship";
    for (const auto& l : db_.list_looks()) {
        if (l.is_active) {
            cached_active_look_id_ = l.id;
            break;
        }
    }

    cached_look_rules_.clear();
    for (const auto& r : db_.list_look_rules()) {
        cached_look_rules_.emplace(r.look_id + '\x1f' + r.screen_id, r);
    }

    cached_themes_.clear();
    for (const auto& t : db_.list_themes()) {
        cached_themes_.emplace(t.id, t);
    }

    // Preserve authoritative in-memory active flags when a deferred prop clear/toggle is pending.
    if (props_sync_pending_) {
        std::unordered_map<std::string, bool> desired_active;
        for (const auto& p : cached_props_) desired_active.emplace(p.id, p.is_active);
        cached_props_ = db_.list_props();
        for (auto& p : cached_props_) {
            if (auto it = desired_active.find(p.id); it != desired_active.end()) {
                p.is_active = it->second;
            }
        }
    } else {
        cached_props_ = db_.list_props();
    }

    cached_timers_ = db_.list_timers();
    cached_stage_layouts_ = db_.list_stage_layouts();
}

std::string ShowEngine::item_title_locked(const std::string& item_id) const {
    if (item_id.empty()) return {};
    if (auto it = cached_item_titles_.find(item_id); it != cached_item_titles_.end()) return it->second;
    std::string title;
    if (auto m = item_metadata_locked(item_id)) title = m->title;
    if (cached_item_titles_.size() >= kMaxCachedSlideDecks) cached_item_titles_.clear();
    cached_item_titles_.emplace(item_id, title);
    return title;
}

std::optional<db::ItemMetadataRecord> ShowEngine::item_metadata_locked(const std::string& item_id) const {
    if (item_id.empty()) return std::nullopt;
    ensure_render_cache_locked();
    if (auto it = cached_item_meta_.find(item_id); it != cached_item_meta_.end()) return it->second;
    auto m = db_.get_item_metadata(item_id);
    if (!m) return std::nullopt;
    if (cached_item_meta_.size() >= kMaxCachedSlideDecks) cached_item_meta_.clear();
    cached_item_meta_.emplace(item_id, *m);
    return m;
}

std::string ShowEngine::format_copyright_overlay_locked(
    const db::ItemMetadataRecord& meta,
    int32_t slide_index,
    int32_t total_slides) const {
    if (copyright_config_.mode == PREZENT_COPYRIGHT_OFF) return {};
    if (meta.kind != "song" || total_slides <= 0 || slide_index < 0) return {};

    bool should_show = false;
    switch (copyright_config_.mode) {
        case PREZENT_COPYRIGHT_FIRST_SLIDE:    should_show = (slide_index == 0); break;
        case PREZENT_COPYRIGHT_LAST_SLIDE:     should_show = (slide_index == total_slides - 1); break;
        case PREZENT_COPYRIGHT_FIRST_AND_LAST: should_show = (slide_index == 0 || slide_index == total_slides - 1); break;
        case PREZENT_COPYRIGHT_ALL_SLIDES:     should_show = true; break;
        default: should_show = false; break;
    }
    if (!should_show) return {};

    const std::string lic(copyright_config_.ccli_license_number,
                          strnlen(copyright_config_.ccli_license_number, sizeof(copyright_config_.ccli_license_number)));
    std::string line1;
    if (copyright_config_.show_title && !meta.title.empty()) {
        line1 = "\"" + meta.title + "\"";
    }
    if (copyright_config_.show_author && !meta.author.empty()) {
        if (!line1.empty()) line1 += " — ";
        line1 += meta.author;
    }

    std::string line2;
    auto append_part = [&](const std::string& part) {
        if (part.empty()) return;
        if (!line2.empty()) line2 += "  •  ";
        line2 += part;
    };
    if (copyright_config_.show_copyright && !meta.copyright.empty()) {
        append_part(meta.copyright);
    }
    if (copyright_config_.show_ccli) {
        if (!meta.ccli_number.empty()) append_part("CCLI Song #" + meta.ccli_number);
        if (!lic.empty()) append_part("CCLI License #" + lic);
    }

    if (line1.empty()) return line2;
    if (line2.empty()) return line1;
    return line1 + "\n" + line2;
}

std::string ShowEngine::active_look_id_locked() const {
    ensure_render_cache_locked();
    return cached_active_look_id_.empty() ? "look_worship" : cached_active_look_id_;
}

PrezentRenderSnapshot ShowEngine::build_snapshot_locked(std::string_view screen_id_in) const {
    ensure_render_cache_locked();
    const std::string screen_id = screen_id_in.empty() ? active_preview_screen_id_ : std::string(screen_id_in);
    const std::string look_id = active_look_id_locked();

    uint32_t look_mask = PREZENT_LAYER_ALL;
    std::string resolved_theme_id;
    bool look_forces_specialized_theme = false;

    if (auto rule_it = cached_look_rules_.find(look_id + '\x1f' + screen_id); rule_it != cached_look_rules_.end()) {
        look_mask = rule_it->second.layers_mask;
        resolved_theme_id = rule_it->second.override_theme_id;
        // Specialized Look overrides (such as Livestream Lower-Third) take precedence over item themes;
        // the baseline sanctuary default ('theme_fullscreen' or empty) yields to an item's custom theme!
        if (!resolved_theme_id.empty() && resolved_theme_id != "theme_fullscreen") {
            look_forces_specialized_theme = true;
        }
    }

    std::optional<db::ItemMetadataRecord> live_meta;
    if (!state_.live_item_id.empty()) {
        live_meta = item_metadata_locked(state_.live_item_id);
        if (!look_forces_specialized_theme && live_meta && !live_meta->default_theme_id.empty() &&
            cached_themes_.find(live_meta->default_theme_id) != cached_themes_.end()) {
            resolved_theme_id = live_meta->default_theme_id;
        }
    }

    db::ThemeRecord resolved_theme;
    if (!resolved_theme_id.empty()) {
        if (auto tit = cached_themes_.find(resolved_theme_id); tit != cached_themes_.end()) {
            resolved_theme = tit->second;
        }
    } else if (auto tit = cached_themes_.find("theme_fullscreen"); tit != cached_themes_.end()) {
        resolved_theme = tit->second;
    }

    live_clock_token_ = false;
    live_timer_token_ = false;

    PrezentRenderSnapshot snap{};
    snap.frame_revision = revision_;
    snap.media_revision = media_revision_;
    snap.workspace_mode = state_.workspace_mode;
    snap.is_blackout = state_.is_blackout;
    snap.is_logo_active = state_.is_logo_active;
    snap.transition_duration_ms = transition_duration_ms_;
    snap.transition_kind = static_cast<uint8_t>(transition_kind_);
    snap.theme_style = resolved_theme.layout_style;
    snap.transparent_background = resolved_theme.transparent_bg;
    snap.mask_enabled = mask_enabled_;
    copy_str(snap.screen_id, sizeof(snap.screen_id), screen_id);
    copy_str(snap.active_look_id, sizeof(snap.active_look_id), look_id);

    snap.theme_font_size_ratio = resolved_theme.font_size_ratio;
    snap.theme_line_spacing_ratio = resolved_theme.line_spacing_ratio;
    snap.theme_box_x = resolved_theme.box_x;
    snap.theme_box_y = resolved_theme.box_y;
    snap.theme_box_w = resolved_theme.box_w;
    snap.theme_box_h = resolved_theme.box_h;
    snap.theme_outline_width = resolved_theme.outline_width;
    snap.theme_shadow_offset_x = resolved_theme.shadow_offset_x;
    snap.theme_shadow_offset_y = resolved_theme.shadow_offset_y;
    snap.theme_text_align = static_cast<int32_t>(resolved_theme.text_align);
    snap.theme_vertical_align = static_cast<int32_t>(resolved_theme.vertical_align);
    snap.theme_font_weight = resolved_theme.font_weight;
    snap.theme_uppercase = resolved_theme.uppercase ? 1 : 0;
    snap.theme_draw_shadow = resolved_theme.draw_shadow ? 1 : 0;
    copy_str(snap.theme_id, sizeof(snap.theme_id), resolved_theme.id);
    copy_str(snap.theme_font_family, sizeof(snap.theme_font_family), resolved_theme.font_family);
    copy_str(snap.theme_text_color, sizeof(snap.theme_text_color), resolved_theme.text_color);
    copy_str(snap.theme_outline_color, sizeof(snap.theme_outline_color), resolved_theme.outline_color);
    copy_str(snap.theme_shadow_color, sizeof(snap.theme_shadow_color), resolved_theme.shadow_color);
    copy_str(snap.theme_scrim_color, sizeof(snap.theme_scrim_color), resolved_theme.scrim_color);
    copy_str(snap.theme_background_color, sizeof(snap.theme_background_color), resolved_theme.background_color);
    snap.theme_secondary_font_size_ratio = (resolved_theme.secondary_font_size_ratio >= 0.015f && resolved_theme.secondary_font_size_ratio <= 0.20f)
        ? resolved_theme.secondary_font_size_ratio
        : 0.044f;
    copy_str(snap.theme_secondary_text_color, sizeof(snap.theme_secondary_text_color),
             resolved_theme.secondary_text_color.empty() ? "#67E8F9" : resolved_theme.secondary_text_color);

    float bgr = 0.043137f, bgg = 0.050980f, bgb = 0.070588f;
    parse_hex_rgb_norm(resolved_theme.background_color, bgr, bgg, bgb);
    snap.bg_r = bgr;
    snap.bg_g = bgg;
    snap.bg_b = bgb;
    snap.bg_a = resolved_theme.transparent_bg ? 0.0f : 1.0f;

    uint32_t active_mask = resolved_theme.transparent_bg ? PREZENT_LAYER_NONE : PREZENT_LAYER_SCREEN_COLOR;

    // Layer 2: Live Video Input (Camera / Capture / NDI)
    if (live_video_input_enabled_ && (state_.cleared_layers_mask & PREZENT_LAYER_VIDEO_INPUT) == 0) {
        active_mask |= PREZENT_LAYER_VIDEO_INPUT;
    }

    // Layer 3: Media (active slide/background media, or theme default background media)
    std::string eff_media = state_.active_media_path;
    if (eff_media.empty() && !resolved_theme.background_media_path.empty()) {
        eff_media = resolved_theme.background_media_path;
    }
    if (!eff_media.empty() && (state_.cleared_layers_mask & PREZENT_LAYER_MEDIA) == 0) {
        copy_str(snap.active_media_path, sizeof(snap.active_media_path), eff_media);
        active_mask |= PREZENT_LAYER_MEDIA;
        snap.media_is_foreground = (!state_.active_media_path.empty() && media_is_foreground_) ? 1 : 0;
        snap.media_end_action = static_cast<uint8_t>(media_end_action_);
    }
    snap.live_auto_advance_seconds = auto_advance_active_ ? auto_advance_seconds_ : 0;

    // Layer 4: Slide (Arrangement-Aware + Legal Copyright/CCLI Footer)
    copy_str(snap.live_item_id, sizeof(snap.live_item_id), state_.live_item_id);
    snap.live_slide_index = state_.live_slide_index;
    if (!state_.is_blackout && !state_.is_logo_active &&
        !state_.live_item_id.empty() && state_.live_slide_index >= 0 &&
        (state_.cleared_layers_mask & PREZENT_LAYER_SLIDE) == 0) {
        const auto slides_ref = effective_slides_locked(state_.live_item_id);
        const auto& slides = *slides_ref;
        if (static_cast<size_t>(state_.live_slide_index) < slides.size()) {
            const auto& sl = slides[static_cast<size_t>(state_.live_slide_index)].slide;
            active_mask |= PREZENT_LAYER_SLIDE;
            note_live_tokens_locked(sl.plain_text);
            copy_str(snap.live_group_label, sizeof(snap.live_group_label), sl.group_label);
            copy_str(snap.live_slide_text, sizeof(snap.live_slide_text), resolve_linked_text_locked(sl.plain_text));
            if (!sl.secondary_text.empty()) {
                copy_str(snap.live_secondary_text, sizeof(snap.live_secondary_text), resolve_linked_text_locked(sl.secondary_text));
            }
            if (sl.has_transition_override) {
                snap.transition_kind = sl.transition_kind;
                snap.transition_duration_ms = sl.transition_duration_ms;
            }
            const std::string title = live_meta ? live_meta->title : item_title_locked(state_.live_item_id);
            if (!title.empty()) {
                copy_str(snap.live_reference, sizeof(snap.live_reference), title);
            }
            if (live_meta) {
                const std::string copy_footer = format_copyright_overlay_locked(
                    *live_meta, state_.live_slide_index, static_cast<int32_t>(slides.size()));
                if (!copy_footer.empty()) {
                    copy_str(snap.copyright_overlay_text, sizeof(snap.copyright_overlay_text), copy_footer);
                }
            }
        }
    }

    // Layer 5: Announcements
    if (!announcement_text_.empty() && (state_.cleared_layers_mask & PREZENT_LAYER_ANNOUNCEMENTS) == 0) {
        note_live_tokens_locked(announcement_text_);
        copy_str(snap.announcement_text, sizeof(snap.announcement_text), resolve_linked_text_locked(announcement_text_));
        active_mask |= PREZENT_LAYER_ANNOUNCEMENTS;
    }

    // Layer 6: Props (authoritative in-memory props with linked-text token resolution!)
    if ((state_.cleared_layers_mask & PREZENT_LAYER_PROPS) == 0) {
        std::string combined_props;
        for (const auto& p : cached_props_) {
            if (!p.is_active) continue;
            if (!combined_props.empty()) combined_props += "  •  ";
            note_live_tokens_locked(p.text_content);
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
            note_live_tokens_locked(active_message_text_);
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
    if (stage_only_mode_) {
        snap.active_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
    }

    // Preview deck snapshot
    copy_str(snap.preview_item_id, sizeof(snap.preview_item_id), state_.preview_item_id);
    snap.preview_slide_index = state_.preview_slide_index;
    if (!state_.preview_item_id.empty() && state_.preview_slide_index >= 0) {
        const auto slides_ref = effective_slides_locked(state_.preview_item_id);
        const auto& slides = *slides_ref;
        if (static_cast<size_t>(state_.preview_slide_index) < slides.size()) {
            const auto& psl = slides[static_cast<size_t>(state_.preview_slide_index)].slide;
            copy_str(snap.preview_slide_text, sizeof(snap.preview_slide_text), psl.plain_text);
            copy_str(snap.preview_secondary_text, sizeof(snap.preview_secondary_text), psl.secondary_text);
        }
    }
    return snap;
}

void ShowEngine::expire_message_locked() const {
    if (has_message_expiry_ && std::chrono::steady_clock::now() >= message_expires_at_) {
        active_message_text_.clear();
        has_message_expiry_ = false;
        ++revision_;
    }
}

void ShowEngine::note_live_tokens_locked(std::string_view visible_text) const {
    if (visible_text.find("{clock:") != std::string_view::npos) live_clock_token_ = true;
    if (visible_text.find("{timer:") != std::string_view::npos) live_timer_token_ = true;
}

void ShowEngine::arm_auto_advance_locked() const {
    auto_advance_active_ = false;
    auto_advance_seconds_ = 0;
    auto_advance_due_ms_ = 0;
    if (state_.live_item_id.empty() || state_.live_slide_index < 0) return;
    const auto slides = effective_slides_locked(state_.live_item_id);
    if (!slides || static_cast<size_t>(state_.live_slide_index) >= slides->size()) return;
    const int32_t sec = (*slides)[static_cast<size_t>(state_.live_slide_index)].slide.auto_advance_seconds;
    if (sec > 0) {
        auto_advance_seconds_ = sec;
        auto_advance_due_ms_ = wall_clock_ms() + static_cast<int64_t>(sec) * 1000LL;
        auto_advance_active_ = true;
    }
}

// The renderer redraws its text overlay only when the revision changes. A clock or a running
// timer on screen changes without any state change, so the revision has to move with the
// wall-clock second (and no faster) while such a token is visible.
void ShowEngine::tick_live_tokens_locked() const {
    // Automated wall-clock Service Intervals (e.g., Sunday 8:45 AM countdown timer or pre-service macro)
    tick_service_intervals_locked();

    // Per-slide Go-to-Next auto-advance timer (announcement loops & timed presentations)
    if (auto_advance_active_ &&
        !state_.is_blackout && !state_.is_logo_active &&
        (state_.cleared_layers_mask & PREZENT_LAYER_SLIDE) == 0 &&
        !state_.live_item_id.empty() && state_.live_slide_index >= 0) {
        const int64_t now_ms = wall_clock_ms();
        if (now_ms >= auto_advance_due_ms_) {
            const auto slides = effective_slides_locked(state_.live_item_id);
            if (slides && slides->size() > 1) {
                const int32_t next_idx = (state_.live_slide_index + 1 < static_cast<int32_t>(slides->size()))
                    ? (state_.live_slide_index + 1)
                    : 0;
                state_.live_slide_index = next_idx;
                ++revision_;
                journal_dirty_ = true;
                persist_cv_.notify_one();
                arm_auto_advance_locked();
            } else {
                auto_advance_active_ = false;
                auto_advance_seconds_ = 0;
            }
        }
    }

    bool ticking = live_clock_token_;
    if (!ticking && live_timer_token_) {
        ticking = std::any_of(runtime_timers_.begin(), runtime_timers_.end(),
                              [](const auto& entry) { return entry.second.state == PREZENT_TIMER_RUNNING; });
    }
    if (!ticking) return;
    const int64_t second = wall_clock_ms() / 1000;
    if (second != last_token_tick_sec_) {
        last_token_tick_sec_ = second;
        ++revision_;
    }
}

PrezentRenderSnapshot ShowEngine::render_snapshot() const {
    std::lock_guard<std::mutex> lock(mu_);
    expire_message_locked();
    tick_live_tokens_locked();
    return build_snapshot_locked(active_preview_screen_id_);
}

PrezentRenderSnapshot ShowEngine::render_snapshot_for_screen(std::string_view screen_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    expire_message_locked();
    tick_live_tokens_locked();
    return build_snapshot_locked(screen_id);
}

void ShowEngine::set_transition_duration_ms(uint32_t duration_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    transition_duration_ms_ = std::min<uint32_t>(duration_ms, 5000u);
    if (!db_.set_setting(kTransitionMsSetting, std::to_string(transition_duration_ms_))) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
}

uint32_t ShowEngine::transition_duration_ms() const {
    std::lock_guard<std::mutex> lock(mu_);
    return transition_duration_ms_;
}

PrezentPersistenceStatus ShowEngine::persistence_status() const {
    std::lock_guard<std::mutex> lock(mu_);
    PrezentPersistenceStatus st{};
    st.is_in_memory = db_.is_in_memory() ? 1 : 0;
    st.is_read_only = db_.is_read_only() ? 1 : 0;
    st.is_degraded = (db_.last_write_failed() || has_deferred_writes_locked()) ? 1 : 0;
    st.failed_write_count = db_.failed_write_count();
    copy_str(st.db_path, sizeof(st.db_path), db_.path());
    copy_str(st.last_error, sizeof(st.last_error), db_.last_error());
    return st;
}

std::string ShowEngine::media_dir_locked() const {
    std::error_code ec;
    if (db_.is_in_memory()) return importers::path_to_utf8(std::filesystem::temp_directory_path(ec));
    const auto db_file = std::filesystem::absolute(importers::path_from_utf8(db_.path()), ec);
    return importers::path_to_utf8(db_file.parent_path() / "Media");
}

std::string ShowEngine::media_storage_dir() const {
    std::string dir;
    {
        std::lock_guard<std::mutex> lock(mu_);
        dir = media_dir_locked();
    }
    std::error_code ec;  // creating a folder on a slow share must not hold the engine
    std::filesystem::create_directories(importers::path_from_utf8(dir), ec);
    return dir;
}

uint64_t ShowEngine::state_revision() const {
    std::lock_guard<std::mutex> lock(mu_);
    expire_message_locked();
    tick_live_tokens_locked();
    return revision_ + media_revision_;  // both only ever increase, so the sum changes on any change
}

PrezentStatus ShowEngine::write_status_locked(bool ok, int32_t failures_before, PrezentStatus otherwise) const {
    if (ok) return PREZENT_OK;
    // "false" from the database means "no such row" unless a write really failed during the call.
    return db_.failed_write_count() != failures_before ? PREZENT_ERR_DB : otherwise;
}

// The crash journal: everything needed to put the same picture back on screen after a restart.
db::JournalState ShowEngine::journal_snapshot_locked() const {
    db::JournalState j = state_;
    const auto now = std::chrono::steady_clock::now();
    const int64_t now_ms = wall_clock_ms();
    const auto ms_between = [](auto from, auto to) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
    };
    j.announcement_text = announcement_text_;
    j.mask_enabled = mask_enabled_;
    j.live_video_input_enabled = live_video_input_enabled_;
    // Steady-clock deadlines mean nothing to the next process: store wall-clock time.
    const bool expired = has_message_expiry_ && now >= message_expires_at_;
    j.active_message_text = expired ? std::string{} : active_message_text_;
    j.message_expires_at_ms =
        (has_message_expiry_ && !j.active_message_text.empty()) ? now_ms + ms_between(now, message_expires_at_) : 0;
    j.timers_state.clear();
    for (const auto& [id, rt] : runtime_timers_) {
        if (rt.state == PREZENT_TIMER_STOPPED || id.find('\n') != std::string::npos) continue;
        const int64_t started_ms = rt.state == PREZENT_TIMER_RUNNING ? now_ms - ms_between(rt.started_at, now) : 0;
        j.timers_state += std::to_string(static_cast<int>(rt.state)) + " " + std::to_string(rt.accumulated_ms) + " " +
                          std::to_string(started_ms) + " " + id + "\n";
    }
    return j;
}

void ShowEngine::persist_journal_locked() {
    // Durable before the action returns in the normal case. When another connection holds the
    // write lock the action must not wait (mu_ is held and the render path needs it): the retry
    // thread writes the then-current state as soon as the lock is released.
    journal_dirty_ = !db_.save_journal(journal_snapshot_locked());
    if (has_deferred_writes_locked() || db_.needs_wal_checkpoint()) persist_cv_.notify_one();
}

void ShowEngine::persist_aux_settings_locked() {
    bool ok = true;
    if (!db_.set_setting(kStageMessageSetting, stage_message_)) ok = false;
    if (!db_.set_setting(kLiveCaptionsSetting, live_captions_enabled_ ? "1" : "0")) ok = false;
    if (!db_.set_setting(kTransitionMsSetting, std::to_string(transition_duration_ms_))) ok = false;
    if (!db_.set_setting(kActiveLocaleSetting, active_locale_)) ok = false;
    const int flags = (copyright_config_.show_title ? 1 : 0) | (copyright_config_.show_author ? 2 : 0) |
                      (copyright_config_.show_copyright ? 4 : 0) | (copyright_config_.show_ccli ? 8 : 0);
    if (!db_.set_setting(kCopyrightModeSetting, std::to_string(static_cast<int>(copyright_config_.mode)))) ok = false;
    if (!db_.set_setting(kCopyrightLicenseSetting, std::string_view(
            copyright_config_.ccli_license_number,
            strnlen(copyright_config_.ccli_license_number, sizeof(copyright_config_.ccli_license_number))))) ok = false;
    if (!db_.set_setting(kCopyrightFlagsSetting, std::to_string(flags))) ok = false;
    if (!db_.set_setting(kCopyrightFontRatioSetting, std::to_string(copyright_config_.font_size_ratio))) ok = false;
    // A/V delays: a write refused while another connection held the lock must still reach the disk.
    if (!db_.set_setting(kAudioDelayMsSetting, std::to_string(audio_output_delay_ms_))) ok = false;
    if (!db_.set_setting(kAudioNdiEmbedSetting, audio_ndi_embed_ ? "1" : "0")) ok = false;
    if (!db_.set_setting(kStreamAudioDelayMsSetting, std::to_string(stream_audio_delay_ms_))) ok = false;
    for (const auto& [sid, ms] : screen_video_delay_ms_) {
        if (!db_.set_setting(kScreenVideoDelayPrefix + sid, std::to_string(ms))) ok = false;
    }
    settings_dirty_ = !ok;
}

bool ShowEngine::has_deferred_writes_locked() const {
    return journal_dirty_ || props_sync_pending_ || !pending_ccli_.empty() ||
           !unsaved_remote_token_.empty() || settings_dirty_;
}

void ShowEngine::flush_deferred_writes_locked() {
    if (!db_.can_write_now()) return;
    db_.restore_fts_automerge_if_needed();
    if (!has_deferred_writes_locked()) return;

    // Flush each deferred category independently so a poisoned entry in one cannot head-of-line
    // block the crash journal or remote access token.
    if (journal_dirty_) {
        journal_dirty_ = !db_.save_journal(journal_snapshot_locked());
    }
    if (!unsaved_remote_token_.empty() && db_.set_setting(kRemoteTokenSetting, unsaved_remote_token_)) {
        unsaved_remote_token_.clear();
    }
    if (props_sync_pending_) {
        sync_props_to_db_locked();
    }
    if (settings_dirty_) {
        persist_aux_settings_locked();
    }
    while (!pending_ccli_.empty()) {
        auto& front = pending_ccli_.front();
        if (db_.record_ccli_usage(front.item_id, front.service_date, front.count)) {
            pending_ccli_.pop_front();
            continue;
        }
        const int primary = db_.last_error_rc() & 0xff;
        if (primary == SQLITE_BUSY || primary == SQLITE_LOCKED) break;
        ++front.permanent_failures;
        if (front.permanent_failures >= 5) {
            std::fprintf(stderr, "[prezent-core] dropping permanently failing CCLI entry for item '%s' after %d attempts: %s\n",
                         front.item_id.c_str(), front.permanent_failures, db_.last_error().c_str());
            pending_ccli_.pop_front();
        } else {
            break;
        }
    }
}

void ShowEngine::persist_retry_loop() {
    std::unique_lock<std::mutex> lock(mu_);
    while (!persist_stop_) {
        const bool need_ckpt = db_.needs_wal_checkpoint();
        const bool has_writes = has_deferred_writes_locked();
        if (!has_writes && !need_ckpt) {
            persist_cv_.wait(lock);
            continue;
        }
        bool ckpt_backoff = false;
        if (need_ckpt && !persist_stop_) {
            // Run passive WAL checkpoint (with F_FULLFSYNC) completely OUTSIDE mu_!
            lock.unlock();
            const bool ckpt_ok = db_.checkpoint_wal_detached();
            lock.lock();
            if (!ckpt_ok) ckpt_backoff = true;
            if (persist_stop_) break;
        }
        const int32_t failures = db_.failed_write_count();
        if (has_deferred_writes_locked()) {
            flush_deferred_writes_locked();
        }
        if (has_deferred_writes_locked()) {
            // Still locked: probing is free, so poll quickly. Lock free but the write failed anyway
            // (disk full, I/O error): back off instead of hammering a broken disk.
            const bool write_failed = db_.failed_write_count() != failures;
            persist_cv_.wait_for(lock, write_failed ? std::chrono::milliseconds(kFailedRetryInterval)
                                                    : kLockedRetryInterval);
        } else if (ckpt_backoff) {
            persist_cv_.wait_for(lock, std::chrono::seconds(1));
        }
    }
}

// ---- ABI v16 (Phase D / Tier 3 & Tier 4): Bilingual/Chords, Watch Folders, Undo/Redo, Stage Layout Editor, Transitions, LAN Sync, Booth Lock & Pre-Flight ----

namespace {

std::string d_json_escape(std::string_view s) {
    return network::StageServer::json_escape(s);
}

std::string d_json_str(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos) return {};
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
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

double d_json_num(std::string_view json, std::string_view key, double def_val) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return def_val;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos) return def_val;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (pos >= json.size()) return def_val;
    if (json.substr(pos, 4) == "true") return 1.0;
    if (json.substr(pos, 5) == "false") return 0.0;
    char* endp = nullptr;
    std::string tmp(json.substr(pos, std::min<size_t>(32, json.size() - pos)));
    const double val = std::strtod(tmp.c_str(), &endp);
    return (endp && endp != tmp.c_str()) ? val : def_val;
}

std::vector<std::string_view> d_json_array_objects(std::string_view json, std::string_view array_key) {
    std::vector<std::string_view> objs;
    const std::string needle = "\"" + std::string(array_key) + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return objs;
    pos = json.find('[', pos + needle.size());
    if (pos == std::string_view::npos) return objs;
    ++pos;
    bool in_str = false;
    int depth = 0;
    size_t obj_start = std::string_view::npos;
    for (size_t i = pos; i < json.size(); ++i) {
        const char c = json[i];
        if (in_str) {
            if (c == '\\' && i + 1 < json.size()) { ++i; continue; }
            if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '{') {
            if (depth == 0) obj_start = i;
            ++depth;
        } else if (c == '}') {
            if (depth > 0) --depth;
            if (depth == 0 && obj_start != std::string_view::npos) {
                objs.push_back(json.substr(obj_start, i - obj_start + 1));
                obj_start = std::string_view::npos;
            }
        } else if (c == ']' && depth == 0) {
            break;
        }
    }
    return objs;
}

PrezentStageLayoutConfig make_default_stage_layout() {
    PrezentStageLayoutConfig cfg{};
    copy_str(cfg.id, sizeof(cfg.id), "stage_default");
    copy_str(cfg.name, sizeof(cfg.name), "Default Confidence Stage");
    cfg.is_active = 1;
    auto add = [&](const char* wid, bool vis, float x, float y, float w, float h, float scale, const char* col) {
        if (cfg.widget_count >= 8) return;
        auto& r = cfg.widgets[cfg.widget_count++];
        copy_str(r.widget_id, sizeof(r.widget_id), wid);
        r.visible = vis ? 1 : 0;
        r.x = x; r.y = y; r.w = w; r.h = h;
        r.font_scale = scale;
        copy_str(r.color, sizeof(r.color), col);
    };
    add("timer",         true, 0.52f, 0.02f, 0.24f, 0.10f, 1.0f, "#F59E0B");
    add("clock",         true, 0.78f, 0.02f, 0.20f, 0.10f, 1.0f, "#F8FAFC");
    add("current_slide", true, 0.02f, 0.14f, 0.56f, 0.62f, 1.0f, "#F8FAFC");
    add("next_slide",    true, 0.60f, 0.14f, 0.38f, 0.62f, 1.0f, "#CBD5E1");
    add("progress_bar",  true, 0.02f, 0.77f, 0.96f, 0.02f, 1.0f, "#22D3EE");
    add("notes",         true, 0.02f, 0.81f, 0.47f, 0.17f, 1.0f, "#E2E8F0");
    add("stage_message", true, 0.51f, 0.81f, 0.47f, 0.17f, 1.0f, "#FDE047");
    return cfg;
}

std::string serialize_stage_layout_json(const PrezentStageLayoutConfig& cfg) {
    std::ostringstream oss;
    oss << "{\"widgets\":[";
    const int32_t n = std::clamp<int32_t>(cfg.widget_count, 0, 8);
    for (int32_t i = 0; i < n; ++i) {
        if (i > 0) oss << ",";
        const auto& w = cfg.widgets[i];
        oss << "{\"id\":\"" << d_json_escape(w.widget_id)
            << "\",\"visible\":" << (w.visible ? "true" : "false")
            << ",\"x\":" << w.x << ",\"y\":" << w.y
            << ",\"w\":" << w.w << ",\"h\":" << w.h
            << ",\"font_scale\":" << (w.font_scale > 0.01f ? w.font_scale : 1.0f)
            << ",\"color\":\"" << d_json_escape(w.color[0] ? w.color : "#F8FAFC") << "\"}";
    }
    oss << "]}";
    return oss.str();
}

bool parse_stage_layout_json(std::string_view json, PrezentStageLayoutConfig& out) {
    const auto objs = d_json_array_objects(json, "widgets");
    if (objs.empty()) return false;
    out.widget_count = 0;
    for (const auto obj : objs) {
        if (out.widget_count >= 8) break;
        const std::string wid = d_json_str(obj, "id");
        if (wid.empty()) continue;
        auto& w = out.widgets[out.widget_count++];
        copy_str(w.widget_id, sizeof(w.widget_id), wid);
        w.visible = d_json_num(obj, "visible", 1.0) >= 0.5 ? 1 : 0;
        w.x = std::clamp(static_cast<float>(d_json_num(obj, "x", 0.02)), 0.0f, 0.95f);
        w.y = std::clamp(static_cast<float>(d_json_num(obj, "y", 0.02)), 0.0f, 0.95f);
        w.w = std::clamp(static_cast<float>(d_json_num(obj, "w", 0.40)), 0.05f, 1.0f);
        w.h = std::clamp(static_cast<float>(d_json_num(obj, "h", 0.20)), 0.02f, 1.0f);
        w.font_scale = std::clamp(static_cast<float>(d_json_num(obj, "font_scale", 1.0)), 0.4f, 2.5f);
        const std::string col = d_json_str(obj, "color");
        copy_str(w.color, sizeof(w.color), col.empty() ? "#F8FAFC" : col);
    }
    return out.widget_count > 0;
}

std::string classify_media_kind(const std::string& ext_low) {
    if (ext_low == ".mp4" || ext_low == ".mov" || ext_low == ".m4v" || ext_low == ".mkv" ||
        ext_low == ".webm" || ext_low == ".avi" || ext_low == ".wmv") return "video";
    if (ext_low == ".png" || ext_low == ".jpg" || ext_low == ".jpeg" || ext_low == ".webp" ||
        ext_low == ".bmp" || ext_low == ".tif" || ext_low == ".tiff" || ext_low == ".heic") return "image";
    if (ext_low == ".mp3" || ext_low == ".wav" || ext_low == ".m4a" || ext_low == ".aac" ||
        ext_low == ".flac" || ext_low == ".ogg") return "audio";
    return {};
}

// Pure FIPS 180-4 SHA-256 for Booth Lock PIN hashing (never stored in plaintext)
std::string sha256_hex_raw(std::string_view input) {
    static constexpr uint32_t kK[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    auto rotr = [](uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); };
    uint32_t h[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    std::vector<uint8_t> msg(input.begin(), input.end());
    const uint64_t bit_len = static_cast<uint64_t>(msg.size()) * 8ULL;
    msg.push_back(0x80u);
    while ((msg.size() % 64) != 56) msg.push_back(0);
    for (int i = 7; i >= 0; --i) msg.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFFu));
    for (size_t off = 0; off < msg.size(); off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(msg[off + i * 4]) << 24) |
                   (static_cast<uint32_t>(msg[off + i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(msg[off + i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(msg[off + i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4], f=h[5], g=h[6], hh=h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (uint32_t v : h) {
        for (int s = 28; s >= 0; s -= 4) hex.push_back(kHex[(v >> s) & 0xFu]);
    }
    return hex;
}

} // namespace

std::string ShowEngine::hash_booth_pin(std::string_view pin) {
    if (pin.empty()) return {};
    return sha256_hex_raw(std::string("prezent-booth-pin-v1:") + std::string(pin));
}

void ShowEngine::load_phase_d_settings_locked() {
    if (auto tk = db_.get_setting(kTransitionKindSetting); tk && !tk->empty()) {
        const int v = std::clamp(std::atoi(tk->c_str()), 0, 5);
        transition_kind_ = static_cast<PrezentTransitionKind>(v);
    }
    if (auto sc = db_.get_setting(kSyncConfigSetting); sc && !sc->empty()) {
        sync_config_.role = std::clamp(static_cast<int32_t>(d_json_num(*sc, "role", 0.0)), 0, 2);
        sync_config_.mirror_live_cues = d_json_num(*sc, "mirror_live_cues", 1.0) >= 0.5 ? 1 : 0;
        sync_config_.sync_library_deltas = d_json_num(*sc, "sync_library_deltas", 1.0) >= 0.5 ? 1 : 0;
        copy_str(sync_config_.leader_url, sizeof(sync_config_.leader_url), d_json_str(*sc, "leader_url"));
        copy_str(sync_config_.access_token, sizeof(sync_config_.access_token), d_json_str(*sc, "access_token"));
        copy_str(sync_config_.last_status, sizeof(sync_config_.last_status), "Ready");
    } else {
        sync_config_ = PrezentSyncConfig{};
        sync_config_.mirror_live_cues = 1;
        sync_config_.sync_library_deltas = 1;
        copy_str(sync_config_.last_status, sizeof(sync_config_.last_status), "Off");
    }
    if (auto bl = db_.get_setting(kBoothLockLockedSetting); bl && !bl->empty()) {
        booth_locked_ = (*bl == "1" || *bl == "true");
    }
    if (auto bp = db_.get_setting(kBoothLockPinHashSetting); bp) {
        booth_pin_hash_ = *bp;
    }
}

PrezentStatus ShowEngine::update_slide_bilingual_and_chords(
    const std::string& item_id,
    int32_t master_slide_index,
    std::string_view secondary_text,
    std::string_view chords_text) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto before = slide_records_to_inputs(db_.list_item_slides(item_id));
    const int32_t failures = db_.failed_write_count();
    if (!db_.update_slide_bilingual_and_chords(item_id, master_slide_index, secondary_text, chords_text)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    UndoEntry u;
    u.kind = UndoEntry::Kind::ItemSlides;
    u.label = "Edit Bilingual / Chords";
    u.target_id = item_id;
    u.slides_before = before;
    u.slides_after = slide_records_to_inputs(db_.list_item_slides(item_id));
    push_undo_locked(std::move(u));
    ++revision_;
    return PREZENT_OK;
}

std::vector<db::WatchFolderRecord> ShowEngine::list_watch_folders() const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_watch_folders();
}

std::optional<std::string> ShowEngine::add_watch_folder(
    const std::string& folder_path,
    const std::string& label,
    const std::string& default_tag) {
    std::optional<std::string> id;
    {
        std::lock_guard<std::mutex> lock(mu_);
        id = noting_write_failure(db_, [&] { return db_.add_watch_folder(folder_path, label, default_tag); });
    }
    if (id) {
        int32_t count = 0;
        (void)scan_watch_folders(&count);
    }
    return id;
}

PrezentStatus ShowEngine::remove_watch_folder(const std::string& folder_id) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    return write_status_locked(db_.remove_watch_folder(folder_id), failures, PREZENT_ERR_NOT_FOUND);
}

PrezentStatus ShowEngine::scan_watch_folders(int32_t* out_total_assets) {
    namespace fs = std::filesystem;
    std::vector<db::WatchFolderRecord> folders;
    {
        std::lock_guard<std::mutex> lock(mu_);
        folders = db_.list_watch_folders();
    }

    // Walk disk completely OUTSIDE mu_ so live show presentation never stalls on slow NAS / cloud folders!
    struct ScannedFolder {
        std::string folder_id;
        std::vector<db::MediaAssetRecord> assets;
        std::vector<std::string> paths;
    };
    std::vector<ScannedFolder> results;
    for (const auto& f : folders) {
        if (!f.enabled || f.folder_path.empty()) continue;
        ScannedFolder sf;
        sf.folder_id = f.id;
        std::error_code ec;
        const fs::path root = importers::path_from_utf8(f.folder_path);
        if (fs::exists(root, ec) && fs::is_directory(root, ec)) {
            int visited = 0;
            for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end && visited < 2000;
                 it.increment(ec)) {
                ++visited;
                std::error_code st_ec;
                if (it->is_symlink(st_ec) || !it->is_regular_file(st_ec)) continue;
                const std::string fname = importers::path_to_utf8(it->path().filename());
                if (fname.empty() || fname[0] == '.') continue;
                std::string ext = lower_ascii_copy(importers::path_to_utf8(it->path().extension()));
                const std::string kind = classify_media_kind(ext);
                if (kind.empty()) continue;

                db::MediaAssetRecord rec;
                rec.folder_id = f.id;
                rec.file_path = importers::path_to_utf8(it->path());
                rec.title = importers::path_to_utf8(it->path().stem());
                rec.media_kind = kind;
                rec.tag = f.default_tag.empty() ? (kind == "image" ? "Stills" : "Motion") : f.default_tag;
                rec.file_size_bytes = static_cast<int64_t>(it->file_size(st_ec));
                const auto ftime = it->last_write_time(st_ec);
                rec.mtime_sec = static_cast<int64_t>(
                    std::chrono::duration_cast<std::chrono::seconds>(ftime.time_since_epoch()).count());
                sf.paths.push_back(rec.file_path);
                sf.assets.push_back(std::move(rec));
            }
        }
        results.push_back(std::move(sf));
    }

    int32_t total = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto& sf : results) {
            for (const auto& a : sf.assets) {
                (void)db_.upsert_media_asset(a);
                ++total;
            }
            (void)db_.prune_missing_folder_assets(sf.folder_id, sf.paths);
        }
    }
    if (out_total_assets) *out_total_assets = total;
    return PREZENT_OK;
}

std::vector<db::MediaAssetRecord> ShowEngine::list_media_assets(
    std::string_view tag_filter,
    std::string_view query,
    int32_t max_assets) const {
    std::lock_guard<std::mutex> lock(mu_);
    return db_.list_media_assets(tag_filter, query, max_assets);
}

PrezentStatus ShowEngine::set_media_asset_tag(const std::string& asset_id, std::string_view tag) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    return write_status_locked(db_.set_media_asset_tag(asset_id, tag), failures, PREZENT_ERR_NOT_FOUND);
}

void ShowEngine::push_undo_locked(UndoEntry entry) {
    redo_stack_.clear();
    if (undo_stack_.size() >= kMaxUndoDepth) undo_stack_.pop_front();
    undo_stack_.push_back(std::move(entry));
}

bool ShowEngine::apply_undo_entry_locked(const UndoEntry& entry, bool is_redo) {
    if (entry.kind == UndoEntry::Kind::Schedule) {
        const auto& target = is_redo ? entry.schedule_after : entry.schedule_before;
        if (!db_.replace_schedule_entries(entry.target_id, target)) return false;
        effective_slide_cache_.clear();
        ++revision_;
        return true;
    }
    if (entry.kind == UndoEntry::Kind::ItemSlides) {
        const auto& target = is_redo ? entry.slides_after : entry.slides_before;
        if (target.empty() || !db_.replace_item_slides(entry.target_id, target)) return false;
        effective_slide_cache_.clear();
        slide_cache_.clear();
        ++revision_;
        return true;
    }
    if (entry.kind == UndoEntry::Kind::Theme) {
        const auto& target = is_redo ? entry.theme_after : entry.theme_before;
        bool ok = false;
        if (target) ok = db_.upsert_theme(*target);
        else ok = db_.delete_theme(entry.target_id);
        if (ok) {
            invalidate_render_cache_locked();
            ++revision_;
        }
        return ok;
    }
    return false;
}

bool ShowEngine::can_undo() const {
    std::lock_guard<std::mutex> lock(mu_);
    return !undo_stack_.empty();
}

bool ShowEngine::can_redo() const {
    std::lock_guard<std::mutex> lock(mu_);
    return !redo_stack_.empty();
}

std::string ShowEngine::undo_label() const {
    std::lock_guard<std::mutex> lock(mu_);
    return undo_stack_.empty() ? std::string{} : undo_stack_.back().label;
}

std::string ShowEngine::redo_label() const {
    std::lock_guard<std::mutex> lock(mu_);
    return redo_stack_.empty() ? std::string{} : redo_stack_.back().label;
}

PrezentStatus ShowEngine::undo(std::string* out_label) {
    std::lock_guard<std::mutex> lock(mu_);
    if (undo_stack_.empty()) return PREZENT_ERR_NOT_FOUND;
    UndoEntry entry = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    if (!apply_undo_entry_locked(entry, false)) {
        undo_stack_.push_back(std::move(entry));
        return PREZENT_ERR_DB;
    }
    if (out_label) *out_label = entry.label;
    if (redo_stack_.size() >= kMaxUndoDepth) redo_stack_.pop_front();
    redo_stack_.push_back(std::move(entry));
    return PREZENT_OK;
}

PrezentStatus ShowEngine::redo(std::string* out_label) {
    std::lock_guard<std::mutex> lock(mu_);
    if (redo_stack_.empty()) return PREZENT_ERR_NOT_FOUND;
    UndoEntry entry = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    if (!apply_undo_entry_locked(entry, true)) {
        redo_stack_.push_back(std::move(entry));
        return PREZENT_ERR_DB;
    }
    if (out_label) *out_label = entry.label;
    if (undo_stack_.size() >= kMaxUndoDepth) undo_stack_.pop_front();
    undo_stack_.push_back(std::move(entry));
    return PREZENT_OK;
}

PrezentStageLayoutConfig ShowEngine::active_stage_layout_locked() const {
    ensure_render_cache_locked();
    const db::StageLayoutRecord* active = nullptr;
    for (const auto& l : cached_stage_layouts_) {
        if (l.is_active) { active = &l; break; }
    }
    if (!active && !cached_stage_layouts_.empty()) active = &cached_stage_layouts_[0];
    PrezentStageLayoutConfig cfg = make_default_stage_layout();
    if (active) {
        copy_str(cfg.id, sizeof(cfg.id), active->id);
        copy_str(cfg.name, sizeof(cfg.name), active->name);
        cfg.is_active = active->is_active ? 1 : 0;
        if (!active->layout_json.empty()) {
            (void)parse_stage_layout_json(active->layout_json, cfg);
        }
    }
    return cfg;
}

PrezentStageLayoutConfig ShowEngine::active_stage_layout() const {
    std::lock_guard<std::mutex> lock(mu_);
    return active_stage_layout_locked();
}

PrezentStatus ShowEngine::save_stage_layout(const PrezentStageLayoutConfig& layout) {
    std::lock_guard<std::mutex> lock(mu_);
    db::StageLayoutRecord rec;
    rec.id = layout.id[0] ? std::string(layout.id, strnlen(layout.id, sizeof(layout.id))) : "stage_default";
    rec.name = layout.name[0] ? std::string(layout.name, strnlen(layout.name, sizeof(layout.name))) : "Custom Stage Layout";
    rec.is_active = true;
    rec.show_current_slide = true;
    rec.show_next_slide = true;
    rec.show_notes = true;
    rec.show_clock = true;
    rec.show_timer = true;
    rec.show_stage_message = true;
    const int32_t n = std::clamp<int32_t>(layout.widget_count, 0, 8);
    for (int32_t i = 0; i < n; ++i) {
        const std::string_view wid(layout.widgets[i].widget_id, strnlen(layout.widgets[i].widget_id, sizeof(layout.widgets[i].widget_id)));
        const bool vis = layout.widgets[i].visible != 0;
        if (wid == "current_slide") rec.show_current_slide = vis;
        else if (wid == "next_slide") rec.show_next_slide = vis;
        else if (wid == "notes") rec.show_notes = vis;
        else if (wid == "clock") rec.show_clock = vis;
        else if (wid == "timer") rec.show_timer = vis;
        else if (wid == "stage_message") rec.show_stage_message = vis;
    }
    rec.layout_json = serialize_stage_layout_json(layout);
    const int32_t failures = db_.failed_write_count();
    const bool ok = db_.upsert_stage_layout(rec);
    if (ok) {
        invalidate_render_cache_locked();
        ++revision_;
    }
    return write_status_locked(ok, failures, PREZENT_ERR_DB);
}

PrezentStatus ShowEngine::reset_stage_layout_default() {
    return save_stage_layout(make_default_stage_layout());
}

PrezentStatus ShowEngine::set_transition_kind(PrezentTransitionKind kind) {
    const int k = static_cast<int>(kind);
    if (k < 0 || k > 5) return PREZENT_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(mu_);
    transition_kind_ = kind;
    if (!db_.set_setting(kTransitionKindSetting, std::to_string(k))) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    ++revision_;
    return PREZENT_OK;
}

PrezentTransitionKind ShowEngine::transition_kind() const {
    std::lock_guard<std::mutex> lock(mu_);
    return transition_kind_;
}

PrezentStatus ShowEngine::set_slide_transition(
    const std::string& item_id,
    int32_t master_slide_index,
    bool has_override,
    PrezentTransitionKind kind,
    uint32_t duration_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t failures = db_.failed_write_count();
    if (!db_.set_slide_transition(item_id, master_slide_index, has_override, kind, duration_ms)) {
        return write_status_locked(false, failures, PREZENT_ERR_NOT_FOUND);
    }
    ++revision_;
    return PREZENT_OK;
}

PrezentSyncConfig ShowEngine::sync_get_config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return sync_config_;
}

PrezentStatus ShowEngine::sync_set_config(const PrezentSyncConfig& config) {
    std::lock_guard<std::mutex> lock(mu_);
    sync_config_ = config;
    sync_config_.role = std::clamp<int32_t>(config.role, 0, 2);
    sync_config_.mirror_live_cues = config.mirror_live_cues ? 1 : 0;
    sync_config_.sync_library_deltas = config.sync_library_deltas ? 1 : 0;
    std::ostringstream oss;
    oss << "{\"role\":" << sync_config_.role
        << ",\"mirror_live_cues\":" << (sync_config_.mirror_live_cues ? 1 : 0)
        << ",\"sync_library_deltas\":" << (sync_config_.sync_library_deltas ? 1 : 0)
        << ",\"leader_url\":\"" << d_json_escape(sync_config_.leader_url)
        << "\",\"access_token\":\"" << d_json_escape(sync_config_.access_token) << "\"}";
    if (!db_.set_setting(kSyncConfigSetting, oss.str())) {
        settings_dirty_ = true;
        persist_cv_.notify_one();
    }
    return PREZENT_OK;
}

std::string ShowEngine::sync_export_leader_state_json() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::ostringstream oss;
    oss << "{"
        << "\"revision\":" << revision_
        << ",\"live_item_id\":\"" << d_json_escape(state_.live_item_id) << "\""
        << ",\"live_slide_index\":" << state_.live_slide_index
        << ",\"preview_item_id\":\"" << d_json_escape(state_.preview_item_id) << "\""
        << ",\"preview_slide_index\":" << state_.preview_slide_index
        << ",\"is_blackout\":" << (state_.is_blackout ? "true" : "false")
        << ",\"is_logo_active\":" << (state_.is_logo_active ? "true" : "false")
        << ",\"cleared_layers_mask\":" << state_.cleared_layers_mask
        << ",\"active_media_path\":\"" << d_json_escape(state_.active_media_path) << "\""
        << ",\"stage_message\":\"" << d_json_escape(stage_message_) << "\""
        << ",\"active_caption\":\"" << d_json_escape(caption_buffer_.formatted_two_line_window()) << "\""
        << ",\"live_captions_enabled\":" << (live_captions_enabled_ ? "true" : "false")
        << ",\"transition_kind\":" << static_cast<int>(transition_kind_)
        << ",\"transition_duration_ms\":" << transition_duration_ms_
        << "}";
    return oss.str();
}

PrezentStatus ShowEngine::sync_apply_leader_state_json(std::string_view json) {
    if (json.empty() || json.find('{') == std::string_view::npos) return PREZENT_ERR_PARSE;
    std::lock_guard<std::mutex> lock(mu_);
    const std::string live_item = d_json_str(json, "live_item_id");
    const int32_t live_idx = static_cast<int32_t>(d_json_num(json, "live_slide_index", -1.0));
    const std::string prev_item = d_json_str(json, "preview_item_id");
    const int32_t prev_idx = static_cast<int32_t>(d_json_num(json, "preview_slide_index", -1.0));
    const bool blackout = d_json_num(json, "is_blackout", 0.0) >= 0.5;
    const bool logo = d_json_num(json, "is_logo_active", 0.0) >= 0.5;
    const uint32_t cleared = static_cast<uint32_t>(std::max(0.0, d_json_num(json, "cleared_layers_mask", 0.0)));
    const std::string stage_msg = d_json_str(json, "stage_message");
    const bool caps_en = d_json_num(json, "live_captions_enabled", 0.0) >= 0.5;
    const std::string cap_txt = d_json_str(json, "active_caption");

    bool changed = false;
    if (state_.live_item_id != live_item || state_.live_slide_index != live_idx) {
        state_.live_item_id = live_item;
        state_.live_slide_index = live_idx;
        changed = true;
    }
    if (state_.preview_item_id != prev_item || state_.preview_slide_index != prev_idx) {
        state_.preview_item_id = prev_item;
        state_.preview_slide_index = prev_idx;
        changed = true;
    }
    if (state_.is_blackout != blackout || state_.is_logo_active != logo || state_.cleared_layers_mask != cleared) {
        state_.is_blackout = blackout;
        state_.is_logo_active = logo;
        state_.cleared_layers_mask = cleared;
        changed = true;
    }
    if (stage_message_ != stage_msg) {
        stage_message_ = stage_msg;
        changed = true;
    }
    if (live_captions_enabled_ != caps_en) {
        live_captions_enabled_ = caps_en;
        changed = true;
    }
    if (!cap_txt.empty() && cap_txt != caption_buffer_.formatted_two_line_window()) {
        caption_buffer_.push(cap_txt, true);
        changed = true;
    }
    copy_str(sync_config_.last_status, sizeof(sync_config_.last_status), "Synced live cue from Leader");
    if (changed) {
        ++revision_;
        persist_journal_locked();
    }
    return PREZENT_OK;
}

std::string ShowEngine::sync_export_delta_json(std::string_view since_iso) const {
    std::lock_guard<std::mutex> lock(mu_);
    const auto items = db_.list_items_modified_since(since_iso);
    const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
    const auto sched = db_.list_schedule_entries(sched_id);

    std::ostringstream oss;
    oss << "{\"items\":[";
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) oss << ",";
        const auto& it = items[i];
        oss << "{\"id\":\"" << d_json_escape(it.item_id)
            << "\",\"library\":\"" << d_json_escape(it.library_name)
            << "\",\"kind\":\"" << d_json_escape(it.kind)
            << "\",\"title\":\"" << d_json_escape(it.title)
            << "\",\"author\":\"" << d_json_escape(it.author)
            << "\",\"copyright\":\"" << d_json_escape(it.copyright)
            << "\",\"ccli\":\"" << d_json_escape(it.ccli_number)
            << "\",\"updated_at\":\"" << d_json_escape(it.updated_at)
            << "\",\"slides\":[";
        for (size_t s = 0; s < it.slides.size(); ++s) {
            if (s > 0) oss << ",";
            const auto& sl = it.slides[s];
            oss << "{\"group_label\":\"" << d_json_escape(sl.group_label)
                << "\",\"group_color\":\"" << d_json_escape(sl.group_color)
                << "\",\"plain_text\":\"" << d_json_escape(sl.plain_text)
                << "\",\"secondary_text\":\"" << d_json_escape(sl.secondary_text)
                << "\",\"chords_text\":\"" << d_json_escape(sl.chords_text)
                << "\",\"notes\":\"" << d_json_escape(sl.notes) << "\"}";
        }
        oss << "]}";
    }
    oss << "],\"schedule\":[";
    for (size_t i = 0; i < sched.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "{\"item_id\":\"" << d_json_escape(sched[i].item_id)
            << "\",\"title\":\"" << d_json_escape(sched[i].display_title)
            << "\",\"arrangement_id\":\"" << d_json_escape(sched[i].arrangement_id) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

PrezentSyncDeltaResult ShowEngine::sync_import_delta_json(std::string_view json) {
    PrezentSyncDeltaResult res{};
    if (json.empty() || json.find('{') == std::string_view::npos) {
        copy_str(res.message, sizeof(res.message), "Invalid sync delta JSON");
        return res;
    }

    const auto item_objs = d_json_array_objects(json, "items");
    const auto sched_objs = d_json_array_objects(json, "schedule");

    std::lock_guard<std::mutex> lock(mu_);
    for (const auto obj : item_objs) {
        const std::string id = d_json_str(obj, "id");
        const std::string title = d_json_str(obj, "title");
        const auto sl_objs = d_json_array_objects(obj, "slides");
        if (id.empty() || title.empty() || sl_objs.empty()) continue;
        std::vector<db::SlideInput> slides;
        slides.reserve(sl_objs.size());
        for (const auto so : sl_objs) {
            db::SlideInput in;
            in.group_label = d_json_str(so, "group_label");
            in.group_color = d_json_str(so, "group_color");
            if (in.group_color.empty()) in.group_color = "#4F46E5";
            in.plain_text = d_json_str(so, "plain_text");
            in.secondary_text = d_json_str(so, "secondary_text");
            in.chords_text = d_json_str(so, "chords_text");
            in.notes = d_json_str(so, "notes");
            slides.push_back(std::move(in));
        }
        if (db_.upsert_item_for_sync(
                id, d_json_str(obj, "library"), d_json_str(obj, "kind"), title,
                d_json_str(obj, "author"), d_json_str(obj, "copyright"),
                d_json_str(obj, "ccli"), d_json_str(obj, "updated_at"), slides)) {
            ++res.items_merged;
        }
    }

    if (!sched_objs.empty()) {
        const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
        std::vector<db::ScheduleEntry> entries;
        for (const auto so : sched_objs) {
            const std::string iid = d_json_str(so, "item_id");
            if (iid.empty() || !db_.item_exists_with_slides(iid)) continue;
            db::ScheduleEntry e;
            e.schedule_id = sched_id;
            e.item_id = iid;
            e.entry_kind = "item";
            e.display_title = d_json_str(so, "title");
            e.arrangement_id = d_json_str(so, "arrangement_id");
            entries.push_back(std::move(e));
        }
        if (!entries.empty() && db_.replace_schedule_entries(sched_id, entries)) {
            res.schedule_items_synced = static_cast<int32_t>(entries.size());
        }
    }

    res.ok = 1;
    effective_slide_cache_.clear();
    slide_cache_.clear();
    invalidate_render_cache_locked();
    ++revision_;
    const std::string msg = "Merged " + std::to_string(res.items_merged) + " item(s) and " +
                            std::to_string(res.schedule_items_synced) + " schedule entry(s).";
    copy_str(res.message, sizeof(res.message), msg);
    copy_str(sync_config_.last_status, sizeof(sync_config_.last_status), msg);
    return res;
}

PrezentStatus ShowEngine::set_booth_lock(bool locked, std::string_view optional_pin) {
    std::lock_guard<std::mutex> lock(mu_);
    booth_locked_ = locked;
    if (locked) {
        booth_pin_hash_ = optional_pin.empty() ? std::string{} : hash_booth_pin(optional_pin);
    } else {
        booth_pin_hash_.clear();
    }
    (void)db_.set_setting(kBoothLockLockedSetting, booth_locked_ ? "1" : "0");
    (void)db_.set_setting(kBoothLockPinHashSetting, booth_pin_hash_);
    return PREZENT_OK;
}

void ShowEngine::get_booth_lock_status(bool& out_locked, bool& out_has_pin) const {
    std::lock_guard<std::mutex> lock(mu_);
    out_locked = booth_locked_;
    out_has_pin = !booth_pin_hash_.empty();
}

PrezentStatus ShowEngine::unlock_booth(std::string_view pin) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!booth_locked_) return PREZENT_OK;
    if (!booth_pin_hash_.empty()) {
        const std::string presented = hash_booth_pin(pin);
        if (presented.size() != booth_pin_hash_.size()) return PREZENT_ERR_INVALID_ARG;
        volatile unsigned char diff = 0;
        for (size_t i = 0; i < booth_pin_hash_.size(); ++i) {
            diff = static_cast<unsigned char>(diff | (static_cast<unsigned char>(presented[i]) ^ static_cast<unsigned char>(booth_pin_hash_[i])));
        }
        if (diff != 0) return PREZENT_ERR_INVALID_ARG;
    }
    booth_locked_ = false;
    booth_pin_hash_.clear();
    (void)db_.set_setting(kBoothLockLockedSetting, "0");
    (void)db_.set_setting(kBoothLockPinHashSetting, "");
    return PREZENT_OK;
}

std::vector<PrezentPreflightCheckItem> ShowEngine::run_preflight_check() const {
    namespace fs = std::filesystem;
    std::lock_guard<std::mutex> lock(mu_);
    ensure_render_cache_locked();

    std::vector<PrezentPreflightCheckItem> checks;
    auto push = [&](const char* id, const char* cat, const char* title, const std::string& detail,
                    PrezentPreflightStatus status, const char* hint) {
        PrezentPreflightCheckItem c{};
        copy_str(c.id, sizeof(c.id), id);
        copy_str(c.category, sizeof(c.category), cat);
        copy_str(c.title, sizeof(c.title), title);
        copy_str(c.detail, sizeof(c.detail), detail);
        c.status = status;
        copy_str(c.action_hint, sizeof(c.action_hint), hint);
        checks.push_back(c);
    };

    // 1. Library persistence & writability
    if (db_.is_in_memory()) {
        push("library_health", "Library", "Library Persistence",
             "Running on a temporary in-memory library — edits will not be saved.",
             PREZENT_PREFLIGHT_WARN, "open_settings_general");
    } else if (db_.is_read_only() || db_.last_write_failed()) {
        push("library_health", "Library", "Library Persistence",
             db_.last_error().empty() ? "Library database is read-only or degraded." : db_.last_error(),
             PREZENT_PREFLIGHT_FAIL, "open_settings_backups");
    } else {
        push("library_health", "Library", "Library Persistence",
             "SQLite WAL library is healthy and writable.",
             PREZENT_PREFLIGHT_PASS, "");
    }

    // 2. Active schedule & missing media scan
    const std::string sched_id = state_.active_schedule_id.empty() ? db_.get_default_schedule_id() : state_.active_schedule_id;
    const auto entries = db_.list_schedule_entries(sched_id);
    if (entries.empty()) {
        push("schedule_ready", "Schedule", "Service Schedule",
             "Active schedule is empty — add songs, scriptures, or announcements before service.",
             PREZENT_PREFLIGHT_WARN, "open_songselect");
    } else {
        push("schedule_ready", "Schedule", "Service Schedule",
             std::to_string(entries.size()) + " item(s) queued in the active service schedule.",
             PREZENT_PREFLIGHT_PASS, "");
    }

    int missing_media = 0;
    std::string first_missing;
    auto check_path = [&](const std::string& p) {
        if (p.empty()) return;
        std::error_code ec;
        if (!fs::exists(importers::path_from_utf8(p), ec) || ec) {
            ++missing_media;
            if (first_missing.empty()) first_missing = fs::path(importers::path_from_utf8(p)).filename().string();
        }
    };
    for (const auto& e : entries) {
        const auto slides = slides_locked(e.item_id);
        for (const auto& sl : *slides) check_path(sl.background_media_path);
    }
    check_path(state_.active_media_path);
    if (missing_media > 0) {
        push("media_integrity", "Media", "Schedule Media Files",
             std::to_string(missing_media) + " missing media file(s) referenced (e.g. " + first_missing + ").",
             PREZENT_PREFLIGHT_FAIL, "open_media_folders");
    } else {
        push("media_integrity", "Media", "Schedule Media Files",
             "All referenced slide and background media files are present on disk.",
             PREZENT_PREFLIGHT_PASS, "");
    }

    // 3. CCLI license # & copyright compliance
    const std::string lic(copyright_config_.ccli_license_number,
                          strnlen(copyright_config_.ccli_license_number, sizeof(copyright_config_.ccli_license_number)));
    if (lic.empty()) {
        push("ccli_license", "Licensing", "CCLI License & Copyright Overlay",
             "No CCLI license number configured — add your church CCLI # in Settings → General.",
             PREZENT_PREFLIGHT_WARN, "open_settings_general");
    } else {
        push("ccli_license", "Licensing", "CCLI License & Copyright Overlay",
             "CCLI License #" + lic + " configured for automatic slide copyright & reporting.",
             PREZENT_PREFLIGHT_PASS, "");
    }

    // 4. Countdown timers ready (not stuck overrun)
    int overrun_count = 0;
    for (const auto& t : cached_timers_) {
        int32_t cur = 0;
        bool ov = false;
        PrezentTimerState st = PREZENT_TIMER_STOPPED;
        (void)format_timer_locked(t, cur, ov, st);
        if (ov) ++overrun_count;
    }
    if (overrun_count > 0) {
        push("timers_ready", "Timers", "Countdown Timers",
             std::to_string(overrun_count) + " timer(s) are currently overrun — reset before service.",
             PREZENT_PREFLIGHT_WARN, "reset_timers");
    } else {
        push("timers_ready", "Timers", "Countdown Timers",
             std::to_string(cached_timers_.size()) + " timer(s) ready and within bounds.",
             PREZENT_PREFLIGHT_PASS, "");
    }

    // 5. Output screens & display assignments
    const auto screens = db_.list_screens();
    int assigned = 0;
    for (const auto& sc : screens) {
        if (sc.display_index >= 0) ++assigned;
    }
    push("screens_routed", "Screens", "Audience & Stage Outputs",
         std::to_string(screens.size()) + " logical screen(s) configured (" + std::to_string(assigned) + " pinned to physical displays).",
         assigned > 0 ? PREZENT_PREFLIGHT_PASS : PREZENT_PREFLIGHT_WARN,
         assigned > 0 ? "" : "open_screens");

    // 6. Remote / Stage / LAN Sync server
    if (stage_server_.is_running()) {
        push("network_server", "Network", "Wi-Fi Stage, Captions & Remote Server",
             "Active on port " + std::to_string(stage_server_.bound_port()) + " (/stage, /remote, /captions).",
             PREZENT_PREFLIGHT_PASS, "");
    } else {
        push("network_server", "Network", "Wi-Fi Stage, Captions & Remote Server",
             "Server is off (enable if band tablets, phone remote, or congregational captions are needed).",
             PREZENT_PREFLIGHT_WARN, "enable_stage_server");
    }

    return checks;
}

std::vector<std::string> ShowEngine::caption_transcript_lines() const {
    std::lock_guard<std::mutex> lock(mu_);
    return caption_buffer_.recent_transcript_lines();
}

} // namespace prezent::show
