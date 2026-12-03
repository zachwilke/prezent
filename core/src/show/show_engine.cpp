#include "show/show_engine.hpp"

#include "importers/common/path_utf8.hpp"
#include "importers/common/utf8_sanitize.hpp"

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
    slide_cache_epoch_ = 0;
    cached_item_titles_.clear();
    stage_message_.clear();
    live_captions_enabled_ = false;
    transition_duration_ms_ = 220;
    active_locale_ = "en";
    journal_dirty_ = false;
    pending_ccli_.clear();
    props_sync_pending_ = false;
    settings_dirty_ = false;
    unsaved_remote_token_.clear();

    if (auto journal = db_.load_journal()) {
        state_ = *journal;
        // Never trust restored integers verbatim (hand-edited or damaged journal row).
        state_.cleared_layers_mask &= static_cast<uint32_t>(PREZENT_LAYER_ALL);
        const auto clamp_index = [this](const std::string& item_id, int32_t index) -> int32_t {
            if (item_id.empty() || index < 0) return -1;
            const auto count = db_.list_item_slides(item_id).size();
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
    std::lock_guard<std::mutex> bible_lock(bible_write_mu_);
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_.seed_demo_data()) return PREZENT_ERR_DB;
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
    const int32_t failures = db_.failed_write_count();
    return write_status_locked(db_.add_item_to_schedule(state_.active_schedule_id, item_id, insert_index),
                               failures, PREZENT_ERR_NOT_FOUND);
}

PrezentStatus ShowEngine::reorder_schedule_item(int32_t from_index, int32_t to_index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    const int32_t failures = db_.failed_write_count();
    return write_status_locked(db_.reorder_schedule_item(state_.active_schedule_id, from_index, to_index),
                               failures, PREZENT_ERR_INVALID_ARG);
}

PrezentStatus ShowEngine::remove_schedule_item(int32_t index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_.active_schedule_id.empty()) state_.active_schedule_id = db_.get_default_schedule_id();
    const int32_t failures = db_.failed_write_count();
    return write_status_locked(db_.remove_schedule_item(state_.active_schedule_id, index),
                               failures, PREZENT_ERR_NOT_FOUND);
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
    if (state_.live_item_id == item_id && state_.live_slide_index == slide_index) ++revision_;
    return PREZENT_OK;
}

ShowEngine::SlideList ShowEngine::slides_locked(const std::string& item_id) const {
    const uint64_t epoch = db_.slides_epoch();
    if (epoch != slide_cache_epoch_) {
        slide_cache_.clear();
        slide_cache_epoch_ = epoch;
    }
    if (auto it = slide_cache_.find(item_id); it != slide_cache_.end()) return it->second;
    auto slides = std::make_shared<const std::vector<db::SlideRecord>>(db_.list_item_slides(item_id));
    // Unknown ids arrive from the LAN API; only real decks are worth remembering.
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
    const auto slides_ref = slides_locked(item_id);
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
        ++revision_;
        persist_journal_locked();
        item_id = state_.live_item_id;
        slide_index = state_.live_slide_index;
        const auto slides = slides_locked(item_id);
        if (static_cast<size_t>(slide_index) < slides->size()) slide_text = (*slides)[static_cast<size_t>(slide_index)].plain_text;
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
        const auto slides_ref = slides_locked(item_id);
        const auto& slides = *slides_ref;
        if (slides.empty() || slide_index < 0 || static_cast<size_t>(slide_index) >= slides.size()) return PREZENT_ERR_NOT_FOUND;
        state_.live_item_id = item_id;
        state_.live_slide_index = slide_index;
        state_.is_blackout = false;
        state_.is_logo_active = false;
        state_.cleared_layers_mask &= ~static_cast<uint32_t>(PREZENT_LAYER_SLIDE);
        slide_text_for_plugin = slides[static_cast<size_t>(slide_index)].plain_text;
        record_ccli_locked(item_id);
        fire_slide_actions_locked(item_id, slide_index, outbound);
        ++revision_;
        persist_journal_locked();
    }
    send_outbound(outbound);
    dispatch_slide_changed(item_id, slide_index, slide_text_for_plugin);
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
    if ((layer_mask & PREZENT_LAYER_SLIDE) != 0) state_.live_slide_index = -1;
    if ((layer_mask & PREZENT_LAYER_MEDIA) != 0) {
        state_.active_media_path.clear();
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
        const auto slides_ref = slides_locked(state_.live_item_id);
        const auto& slides = *slides_ref;
        const size_t idx = static_cast<size_t>(state_.live_slide_index);
        if (idx < slides.size()) {
            if (show_cur) {
                copy_str(s.current_slide_text, sizeof(s.current_slide_text), slides[idx].plain_text);
                copy_str(s.current_group_label, sizeof(s.current_group_label), slides[idx].group_label);
            }
            if (show_notes) {
                copy_str(s.slide_notes, sizeof(s.slide_notes), slides[idx].notes);
            }
        }
        if (show_next && idx + 1 < slides.size()) {
            copy_str(s.next_slide_text, sizeof(s.next_slide_text), slides[idx + 1].plain_text);
            copy_str(s.next_group_label, sizeof(s.next_group_label), slides[idx + 1].group_label);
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
            const auto first_slides = slides_locked(entries[0].item_id);
            if (first_slides->empty()) return PREZENT_ERR_NOT_FOUND;
            state_.live_item_id = entries[0].item_id;
            state_.live_slide_index = 0;
            entered_new_item = true;
        } else {
            const auto cur_slides = slides_locked(state_.live_item_id);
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
        ++revision_;
        persist_journal_locked();
        item_id = state_.live_item_id;
        slide_index = state_.live_slide_index;
        const auto slides = slides_locked(item_id);
        if (static_cast<size_t>(slide_index) < slides->size()) slide_text = (*slides)[static_cast<size_t>(slide_index)].plain_text;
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
        ++revision_;
        persist_journal_locked();
        item_id = state_.live_item_id;
        slide_index = state_.live_slide_index;
        const auto slides = slides_locked(item_id);
        if (static_cast<size_t>(slide_index) < slides->size()) slide_text = (*slides)[static_cast<size_t>(slide_index)].plain_text;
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
    const auto slides_ref = slides_locked(item_id);
    const auto& slides = *slides_ref;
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
        const auto slides_ref = slides_locked(state_.live_item_id);
        const auto& slides = *slides_ref;
        const size_t idx = static_cast<size_t>(state_.live_slide_index);
        if (idx < slides.size()) replace_all(out, "{slide:current}", slides[idx].plain_text);
        if (idx + 1 < slides.size()) replace_all(out, "{slide:next}", slides[idx + 1].plain_text);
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
    const int32_t failures_before = db_.failed_write_count();
    const bool ok = db_.clear_schedule(sched_id);
    if (ok) ++revision_;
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

void ShowEngine::invalidate_render_cache_locked() {
    render_cache_valid_ = false;
    cached_item_titles_.clear();
}

void ShowEngine::ensure_render_cache_locked() const {
    const uint64_t epoch = db_.slides_epoch();
    if (render_cache_valid_ && epoch == render_cache_epoch_) return;

    render_cache_epoch_ = epoch;
    render_cache_valid_ = true;
    cached_item_titles_.clear();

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
    if (auto t = db_.get_item_title(item_id)) title = std::move(*t);
    if (cached_item_titles_.size() >= kMaxCachedSlideDecks) cached_item_titles_.clear();
    cached_item_titles_.emplace(item_id, title);
    return title;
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
    PrezentThemeLayoutStyle theme_style = PREZENT_THEME_FULLSCREEN;
    bool transparent_bg = false;

    if (auto rule_it = cached_look_rules_.find(look_id + '\x1f' + screen_id); rule_it != cached_look_rules_.end()) {
        look_mask = rule_it->second.layers_mask;
        if (!rule_it->second.override_theme_id.empty()) {
            if (auto theme_it = cached_themes_.find(rule_it->second.override_theme_id); theme_it != cached_themes_.end()) {
                theme_style = theme_it->second.layout_style;
                transparent_bg = theme_it->second.transparent_bg;
            }
        }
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
        const auto slides_ref = slides_locked(state_.live_item_id);
        const auto& slides = *slides_ref;
        if (static_cast<size_t>(state_.live_slide_index) < slides.size()) {
            const auto& sl = slides[static_cast<size_t>(state_.live_slide_index)];
            active_mask |= PREZENT_LAYER_SLIDE;
            note_live_tokens_locked(sl.plain_text);
            copy_str(snap.live_group_label, sizeof(snap.live_group_label), sl.group_label);
            copy_str(snap.live_slide_text, sizeof(snap.live_slide_text), resolve_linked_text_locked(sl.plain_text));
            const std::string title = item_title_locked(state_.live_item_id);
            if (!title.empty()) {
                copy_str(snap.live_reference, sizeof(snap.live_reference), title);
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
        const auto slides_ref = slides_locked(state_.preview_item_id);
        const auto& slides = *slides_ref;
        if (static_cast<size_t>(state_.preview_slide_index) < slides.size()) {
            copy_str(snap.preview_slide_text, sizeof(snap.preview_slide_text),
                     slides[static_cast<size_t>(state_.preview_slide_index)].plain_text);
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

// The renderer redraws its text overlay only when the revision changes. A clock or a running
// timer on screen changes without any state change, so the revision has to move with the
// wall-clock second (and no faster) while such a token is visible.
void ShowEngine::tick_live_tokens_locked() const {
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

} // namespace prezent::show
