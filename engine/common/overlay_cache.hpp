#ifndef PREZENT_ENGINE_OVERLAY_CACHE_HPP
#define PREZENT_ENGINE_OVERLAY_CACHE_HPP

#include "prezent/prezent_c.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace prezent::render {

struct OverlayVisualKey {
    uint64_t hi = 0;
    uint64_t lo = 0;

    bool operator==(const OverlayVisualKey& o) const noexcept {
        return hi == o.hi && lo == o.lo;
    }
    bool operator!=(const OverlayVisualKey& o) const noexcept {
        return !(*this == o);
    }
};

struct OverlayVisualKeyHash {
    size_t operator()(const OverlayVisualKey& k) const noexcept {
        return static_cast<size_t>(k.hi ^ (k.lo * 0x9e3779b97f4a7c15ULL));
    }
};

inline bool snapshot_has_any_overlay(const PrezentRenderSnapshot& snap) noexcept {
    if (snap.is_blackout) return false;
    return snap.is_logo_active ||
           ((snap.active_layers_mask & PREZENT_LAYER_SLIDE) != 0 && snap.live_slide_text[0] != '\0') ||
           ((snap.active_layers_mask & PREZENT_LAYER_ANNOUNCEMENTS) != 0 && snap.announcement_text[0] != '\0') ||
           ((snap.active_layers_mask & PREZENT_LAYER_PROPS) != 0 && snap.active_props_text[0] != '\0') ||
           ((snap.active_layers_mask & PREZENT_LAYER_MESSAGES) != 0 && snap.active_message_text[0] != '\0') ||
           (snap.mask_enabled && (snap.active_layers_mask & PREZENT_LAYER_MASK) != 0);
}

// Computes a deterministic 128-bit visual key over every PrezentRenderSnapshot field consumed by
// DeterministicTextRenderer::render_styled_overlay(). Intentionally excludes screen_id,
// frame_revision, media_revision, active_media_path, preview_*, and transition_* so identical
// overlays across preview + Sanctuary + Lobby (and repeat slides like Chorus) share one GPU texture.
inline OverlayVisualKey compute_overlay_visual_key(
    const PrezentRenderSnapshot& snap,
    uint32_t width,
    uint32_t height) noexcept {
    uint64_t h1 = 14695981039346656037ULL;
    uint64_t h2 = 0x9e3779b97f4a7c15ULL;

    const auto mix_bytes = [&](const void* data, size_t len) noexcept {
        const auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < len; ++i) {
            h1 ^= static_cast<uint64_t>(p[i]);
            h1 *= 1099511628211ULL;
            h2 ^= static_cast<uint64_t>(p[i]) + 0x9e3779b97f4a7c15ULL + (h2 << 6) + (h2 >> 2);
        }
        // Domain separator after every field so adjacent strings cannot alias.
        h1 ^= 0xffULL;
        h1 *= 1099511628211ULL;
        h2 ^= 0x55ULL;
        h2 *= 0xbf58476d1ce4e5b9ULL;
    };

    const auto mix_pod = [&](const auto& v) noexcept {
        mix_bytes(&v, sizeof(v));
    };

    const auto mix_cstr = [&](const char* s, size_t cap) noexcept {
        size_t n = 0;
        while (n < cap && s[n] != '\0') ++n;
        mix_bytes(s, n);
    };

    mix_pod(width);
    mix_pod(height);
    mix_pod(snap.is_blackout);
    mix_pod(snap.is_logo_active);
    mix_pod(snap.active_layers_mask);
    mix_pod(snap.theme_style);
    mix_pod(snap.mask_enabled);

    if (snap.is_logo_active || (snap.active_layers_mask & PREZENT_LAYER_SLIDE) != 0) {
        mix_cstr(snap.live_slide_text, sizeof(snap.live_slide_text));
        mix_cstr(snap.live_secondary_text, sizeof(snap.live_secondary_text));
        mix_cstr(snap.live_reference, sizeof(snap.live_reference));
        mix_cstr(snap.copyright_overlay_text, sizeof(snap.copyright_overlay_text));

        mix_pod(snap.theme_font_size_ratio);
        mix_pod(snap.theme_line_spacing_ratio);
        mix_pod(snap.theme_box_x);
        mix_pod(snap.theme_box_y);
        mix_pod(snap.theme_box_w);
        mix_pod(snap.theme_box_h);
        mix_pod(snap.theme_outline_width);
        mix_pod(snap.theme_shadow_offset_x);
        mix_pod(snap.theme_shadow_offset_y);
        mix_pod(snap.theme_text_align);
        mix_pod(snap.theme_vertical_align);
        mix_pod(snap.theme_font_weight);
        mix_pod(snap.theme_uppercase);
        mix_pod(snap.theme_draw_shadow);
        mix_pod(snap.theme_secondary_font_size_ratio);

        mix_cstr(snap.theme_font_family, sizeof(snap.theme_font_family));
        mix_cstr(snap.theme_text_color, sizeof(snap.theme_text_color));
        mix_cstr(snap.theme_outline_color, sizeof(snap.theme_outline_color));
        mix_cstr(snap.theme_shadow_color, sizeof(snap.theme_shadow_color));
        mix_cstr(snap.theme_scrim_color, sizeof(snap.theme_scrim_color));
        mix_cstr(snap.theme_secondary_text_color, sizeof(snap.theme_secondary_text_color));
    }

    if ((snap.active_layers_mask & PREZENT_LAYER_ANNOUNCEMENTS) != 0) {
        mix_cstr(snap.announcement_text, sizeof(snap.announcement_text));
    }
    if ((snap.active_layers_mask & PREZENT_LAYER_PROPS) != 0) {
        mix_cstr(snap.active_props_text, sizeof(snap.active_props_text));
    }
    if ((snap.active_layers_mask & PREZENT_LAYER_MESSAGES) != 0) {
        mix_cstr(snap.active_message_text, sizeof(snap.active_message_text));
    }

    return OverlayVisualKey{h1, h2};
}

// Non-blocking background Stage Display rasterizer with reusable double buffers.
// Moves the 1-second Stage Display clock/timer HarfBuzz+FreeType 1920x1080 bitmap redraw off the
// GPU presentation thread so 60/120 Hz video playback never drops a frame when the clock ticks.
class StageRasterWorker {
public:
    StageRasterWorker() = default;
    ~StageRasterWorker() { stop(); }

    StageRasterWorker(const StageRasterWorker&) = delete;
    StageRasterWorker& operator=(const StageRasterWorker&) = delete;

    // Request a background rasterization for `stage_hash` (coalesces duplicate/in-flight hashes).
    void request(PrezentEngine* core, uint64_t stage_hash, uint32_t width, uint32_t height) {
        if (!core || width == 0 || height == 0) return;
        std::lock_guard<std::mutex> lock(mu_);
        if (stopping_) return;
        if (has_ready_ && ready_hash_ == stage_hash && ready_w_ == width && ready_h_ == height) return;
        if (pending_ && pending_hash_ == stage_hash && pending_w_ == width && pending_h_ == height) return;
        if (in_flight_ && in_flight_hash_ == stage_hash && in_flight_w_ == width && in_flight_h_ == height) return;

        pending_core_ = core;
        pending_hash_ = stage_hash;
        pending_w_ = width;
        pending_h_ = height;
        pending_ = true;
        active_flag_.store(true, std::memory_order_release);

        if (!worker_.joinable()) {
            worker_ = std::thread([this]() { run_loop(); });
        }
        cv_.notify_one();
    }

    // O(1) buffer swap of the latest completed Stage Display bitmap (returns false if none ready).
    bool consume_ready(uint64_t& out_hash, uint32_t& out_w, uint32_t& out_h, std::vector<uint8_t>& out_rgba) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!has_ready_) return false;
        out_hash = ready_hash_;
        out_w = ready_w_;
        out_h = ready_h_;
        out_rgba.swap(ready_rgba_);
        has_ready_ = false;
        update_active_flag_locked();
        return true;
    }

    bool has_work_or_ready() const noexcept {
        return active_flag_.load(std::memory_order_acquire);
    }

    void reset_pending() {
        std::lock_guard<std::mutex> lock(mu_);
        ++generation_;
        pending_ = false;
        has_ready_ = false;
        update_active_flag_locked();
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!worker_.joinable()) {
                pending_ = false;
                has_ready_ = false;
                active_flag_.store(false, std::memory_order_release);
                return;
            }
            stopping_ = true;
            pending_ = false;
            has_ready_ = false;
        }
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
        std::lock_guard<std::mutex> lock(mu_);
        stopping_ = false;
        std::vector<uint8_t>().swap(work_rgba_);
        std::vector<uint8_t>().swap(ready_rgba_);
        active_flag_.store(false, std::memory_order_release);
    }

private:
    void update_active_flag_locked() noexcept {
        active_flag_.store(pending_ || in_flight_ || has_ready_, std::memory_order_release);
    }

    void run_loop() {
        for (;;) {
            PrezentEngine* core = nullptr;
            uint64_t hash = 0;
            uint64_t job_gen = 0;
            uint32_t w = 0;
            uint32_t h = 0;
            {
                std::unique_lock<std::mutex> lock(mu_);
                cv_.wait(lock, [this]() { return stopping_ || pending_; });
                if (stopping_) break;
                core = pending_core_;
                hash = pending_hash_;
                job_gen = generation_;
                w = pending_w_;
                h = pending_h_;
                pending_ = false;
                in_flight_ = true;
                in_flight_hash_ = hash;
                in_flight_w_ = w;
                in_flight_h_ = h;
                update_active_flag_locked();
            }

            bool ok = false;
            try {
                const size_t needed = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
                if (work_rgba_.size() != needed) work_rgba_.resize(needed);
                ok = (prezent_render_stage_display_bitmap(core, w, h, work_rgba_.data(), work_rgba_.size()) == PREZENT_OK);
            } catch (...) {
                ok = false;
            }

            {
                std::lock_guard<std::mutex> lock(mu_);
                in_flight_ = false;
                if (ok && !stopping_ && job_gen == generation_) {
                    ready_rgba_.swap(work_rgba_);
                    ready_hash_ = hash;
                    ready_w_ = w;
                    ready_h_ = h;
                    has_ready_ = true;
                }
                update_active_flag_locked();
            }
        }
    }

    std::mutex mu_;
    std::condition_variable cv_;
    std::thread worker_;
    bool stopping_ = false;
    bool pending_ = false;
    bool in_flight_ = false;
    bool has_ready_ = false;
    uint64_t generation_ = 0;
    PrezentEngine* pending_core_ = nullptr;
    uint64_t pending_hash_ = 0;
    uint32_t pending_w_ = 0;
    uint32_t pending_h_ = 0;
    uint64_t in_flight_hash_ = 0;
    uint32_t in_flight_w_ = 0;
    uint32_t in_flight_h_ = 0;
    uint64_t ready_hash_ = 0;
    uint32_t ready_w_ = 0;
    uint32_t ready_h_ = 0;
    std::vector<uint8_t> work_rgba_;
    std::vector<uint8_t> ready_rgba_;
    std::atomic<bool> active_flag_{false};
};

} // namespace prezent::render

#endif /* PREZENT_ENGINE_OVERLAY_CACHE_HPP */
