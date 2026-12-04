#ifndef PREZENT_ENGINE_VIDEO_DELAY_RING_HPP
#define PREZENT_ENGINE_VIDEO_DELAY_RING_HPP

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace prezent::av {

// Per-screen picture delay: the renderer holds back whole composed output frames in a ring of GPU
// textures and presents the newest one that is at least the delay old. This sizes that ring.
//
// Presents are not exactly one per output refresh (the host's frame timer jitters and may run faster), so
// the ring stores a frame only when it is at least kVideoDelayMinStoreGap refreshes after the newest stored
// one (video_delay_should_store) — a display could not show both anyway. With stores at least 0.75 refresh
// apart, spanning `frames` refreshes takes ceil(4/3 * frames) gaps, plus the slot being written.
struct VideoDelayPlan {
    int32_t frames = 0;        // refreshes held back (0 = no delay, no ring)
    int32_t slots = 0;         // textures the ring needs to hold that many
    int32_t effective_ms = 0;  // delay actually applied: frames * refresh period, rounded
    bool memory_capped = false;
};

constexpr double kVideoDelayMinStoreGap = 0.75;

inline int32_t video_delay_slots_for(int64_t frames) noexcept {
    return frames > 0 ? static_cast<int32_t>((4 * frames + 2) / 3 + 1) : 0;
}

// Whether a frame presented at `now_ns` goes into the ring, given when the newest stored frame was presented.
inline bool video_delay_should_store(int64_t now_ns, int64_t newest_stored_ns, double refresh_hz) noexcept {
    if (newest_stored_ns <= 0) return true;
    const double period_ns = 1e9 / std::clamp(refresh_hz, 10.0, 500.0);
    return static_cast<double>(now_ns - newest_stored_ns) >= kVideoDelayMinStoreGap * period_ns;
}

// Default GPU memory one screen's ring may use. 4K BGRA8 is ~33 MB a frame, so 500 ms at 60 Hz (30
// frames) would be ~1 GB; the cap keeps a large output from starving the GPU of memory mid-show.
constexpr uint64_t kVideoDelayBudgetBytes = 512ull * 1024ull * 1024ull;

inline VideoDelayPlan plan_video_delay(
    int32_t delay_ms,
    double refresh_hz,
    uint64_t bytes_per_frame,
    uint64_t budget_bytes = kVideoDelayBudgetBytes) noexcept {
    VideoDelayPlan out{};
    const int32_t d = std::clamp(delay_ms, 0, 500);
    if (d == 0 || !(refresh_hz >= 10.0 && refresh_hz <= 500.0)) return out;
    const double period_ms = 1000.0 / refresh_hz;
    // Nearest whole frame; a requested delay under half a frame applies none.
    int64_t frames = std::llround(static_cast<double>(d) / period_ms);
    if (bytes_per_frame > 0) {
        const uint64_t max_slots = budget_bytes / bytes_per_frame;
        const int64_t max_frames = max_slots >= 2 ? static_cast<int64_t>((3 * (max_slots - 1)) / 4) : 0;
        if (frames > max_frames) {
            frames = std::max<int64_t>(0, max_frames);
            out.memory_capped = true;
        }
    }
    out.frames = static_cast<int32_t>(frames);
    out.slots = video_delay_slots_for(frames);
    out.effective_ms = static_cast<int32_t>(std::lround(static_cast<double>(frames) * period_ms));
    return out;
}

}  // namespace prezent::av

#endif /* PREZENT_ENGINE_VIDEO_DELAY_RING_HPP */
