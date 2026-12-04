#ifndef PREZENT_ENGINE_AV_AUDIO_SYNC_HPP
#define PREZENT_ENGINE_AV_AUDIO_SYNC_HPP

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace prezent::av {

// Transparent unity gain up to |x| <= 0.95, smooth hyperbolic soft-knee limiting above 0.95
// so summing video + worship pads + hot masters never produces harsh digital hard-clipping.
inline float soft_limit_sample(float x) noexcept {
    if (!std::isfinite(x)) return 0.0f;
    constexpr float kKnee = 0.95f;
    constexpr float kHeadroom = 0.05f;
    const float ax = std::fabs(x);
    if (ax <= kKnee) return x;
    const float shaped = kKnee + kHeadroom * std::tanh((ax - kKnee) / kHeadroom);
    return (x < 0.0f) ? -shaped : shaped;
}

// Click-free per-sample linear gain/mute smoother (default 15 ms full-scale slew time).
// Eliminates audible pops on mute/unmute, blackout/logo cut, seek/resume, and volume drags.
class SmoothGainRamp {
public:
    void prepare(double sample_rate, double ramp_ms = 15.0) noexcept {
        const double sr = (sample_rate >= 8000.0 && sample_rate <= 384000.0) ? sample_rate : 48000.0;
        const double ms = std::clamp(ramp_ms, 1.0, 250.0);
        const double ramp_samples = sr * (ms * 0.001);
        step_ = static_cast<float>(1.0 / std::max(1.0, ramp_samples));
    }

    void snap_to_zero() noexcept { current_ = 0.0f; }
    void snap_to(float gain) noexcept { current_ = std::clamp(gain, 0.0f, 2.0f); }
    float current() const noexcept { return current_; }

    float next(float target) noexcept {
        const float clamped = std::clamp(target, 0.0f, 2.0f);
        const float diff = clamped - current_;
        if (std::fabs(diff) <= step_) {
            current_ = clamped;
        } else {
            current_ += (diff > 0.0f) ? step_ : -step_;
        }
        return current_;
    }

private:
    float current_ = 0.0f;
    float step_ = 1.0f / 720.0f; // 15 ms at 48 kHz
};

// Allocation-free multi-channel 0..500 ms A/V lip-sync delay ring buffer.
// Crossfades smoothly over ~15 ms whenever delay_ms changes live so dragging the delay slider never clicks.
class AudioDelayLine {
public:
    void prepare(double sample_rate, uint32_t channels, int32_t max_delay_ms = 500) {
        sample_rate_ = (sample_rate >= 8000.0 && sample_rate <= 384000.0) ? sample_rate : 48000.0;
        channels_ = std::clamp<uint32_t>(channels, 1u, 8u);
        max_delay_ms_ = std::clamp<int32_t>(max_delay_ms, 10, 1000);
        max_delay_frames_ = static_cast<size_t>(std::ceil(sample_rate_ * (static_cast<double>(max_delay_ms_) * 0.001))) + 64u;
        ring_frames_ = max_delay_frames_ + 64u;
        ring_.assign(ring_frames_ * channels_, 0.0f);
        write_pos_ = 0;
        active_delay_frames_ = 0;
        prev_delay_frames_ = 0;
        xfade_remaining_ = 0;
        xfade_total_ = std::max<size_t>(64u, static_cast<size_t>(sample_rate_ * 0.015));
    }

    void clear() noexcept {
        if (!ring_.empty()) {
            std::memset(ring_.data(), 0, ring_.size() * sizeof(float));
        }
        write_pos_ = 0;
        prev_delay_frames_ = active_delay_frames_;
        xfade_remaining_ = 0;
    }

    bool ready() const noexcept { return !ring_.empty() && ring_frames_ > 1 && channels_ > 0; }
    uint32_t channels() const noexcept { return channels_; }
    double sample_rate() const noexcept { return sample_rate_; }

    size_t delay_frames_for_ms(int32_t delay_ms) const noexcept {
        if (ring_frames_ <= 1) return 0;
        const int32_t clamped = std::clamp<int32_t>(delay_ms, 0, max_delay_ms_);
        const size_t frames = static_cast<size_t>(std::llround(sample_rate_ * (static_cast<double>(clamped) * 0.001)));
        return std::min<size_t>(frames, max_delay_frames_);
    }

    // In-place processing on interleaved float buffers (frames * channels).
    void process_interleaved(float* data, size_t frames, int32_t target_delay_ms) noexcept {
        if (!data || frames == 0 || !ready()) return;
        update_delay_target(target_delay_ms);

        // Fast bypass when settled at 0 ms delay: still keep write_pos advancing with input so
        // enabling delay later crossfades from real audio rather than stale zeros.
        for (size_t f = 0; f < frames; ++f) {
            float* frame_ptr = data + f * channels_;
            const size_t w_base = write_pos_ * channels_;
            for (uint32_t ch = 0; ch < channels_; ++ch) {
                ring_[w_base + ch] = frame_ptr[ch];
            }
            if (active_delay_frames_ > 0 || xfade_remaining_ > 0) {
                const size_t r_cur = ((write_pos_ + ring_frames_ - active_delay_frames_) % ring_frames_) * channels_;
                if (xfade_remaining_ > 0) {
                    const size_t r_prev = ((write_pos_ + ring_frames_ - prev_delay_frames_) % ring_frames_) * channels_;
                    const float t = 1.0f - (static_cast<float>(xfade_remaining_) / static_cast<float>(xfade_total_));
                    const float inv = 1.0f - t;
                    for (uint32_t ch = 0; ch < channels_; ++ch) {
                        frame_ptr[ch] = ring_[r_prev + ch] * inv + ring_[r_cur + ch] * t;
                    }
                    --xfade_remaining_;
                } else {
                    for (uint32_t ch = 0; ch < channels_; ++ch) {
                        frame_ptr[ch] = ring_[r_cur + ch];
                    }
                }
            }
            write_pos_ = (write_pos_ + 1u) % ring_frames_;
        }
    }

    // In-place processing on non-interleaved float channel pointers (`channel_ptrs[ch][frame]`).
    void process_non_interleaved(float* const* channel_ptrs, uint32_t num_channels, size_t frames, int32_t target_delay_ms) noexcept {
        if (!channel_ptrs || num_channels == 0 || frames == 0 || !ready()) return;
        const uint32_t ch_count = std::min<uint32_t>(num_channels, channels_);
        update_delay_target(target_delay_ms);

        for (size_t f = 0; f < frames; ++f) {
            const size_t w_base = write_pos_ * channels_;
            for (uint32_t ch = 0; ch < ch_count; ++ch) {
                ring_[w_base + ch] = channel_ptrs[ch] ? channel_ptrs[ch][f] : 0.0f;
            }
            if (active_delay_frames_ > 0 || xfade_remaining_ > 0) {
                const size_t r_cur = ((write_pos_ + ring_frames_ - active_delay_frames_) % ring_frames_) * channels_;
                if (xfade_remaining_ > 0) {
                    const size_t r_prev = ((write_pos_ + ring_frames_ - prev_delay_frames_) % ring_frames_) * channels_;
                    const float t = 1.0f - (static_cast<float>(xfade_remaining_) / static_cast<float>(xfade_total_));
                    const float inv = 1.0f - t;
                    for (uint32_t ch = 0; ch < ch_count; ++ch) {
                        if (channel_ptrs[ch]) {
                            channel_ptrs[ch][f] = ring_[r_prev + ch] * inv + ring_[r_cur + ch] * t;
                        }
                    }
                    --xfade_remaining_;
                } else {
                    for (uint32_t ch = 0; ch < ch_count; ++ch) {
                        if (channel_ptrs[ch]) {
                            channel_ptrs[ch][f] = ring_[r_cur + ch];
                        }
                    }
                }
            }
            write_pos_ = (write_pos_ + 1u) % ring_frames_;
        }
    }

private:
    void update_delay_target(int32_t target_delay_ms) noexcept {
        const size_t desired = delay_frames_for_ms(target_delay_ms);
        if (desired != active_delay_frames_) {
            prev_delay_frames_ = active_delay_frames_;
            active_delay_frames_ = desired;
            xfade_remaining_ = xfade_total_;
        }
    }

    double sample_rate_ = 48000.0;
    uint32_t channels_ = 2;
    int32_t max_delay_ms_ = 500;
    size_t max_delay_frames_ = 0;
    size_t ring_frames_ = 0;
    std::vector<float> ring_;
    size_t write_pos_ = 0;
    size_t active_delay_frames_ = 0;
    size_t prev_delay_frames_ = 0;
    size_t xfade_remaining_ = 0;
    size_t xfade_total_ = 720;
};

// Thread-safe hardware-audio master clock (100 ns units, matching Media Foundation timestamps).
// Re-anchored on every audio output quantum so video frames stay sample-locked to the audio DAC
// with zero quartz drift, while smoothly interpolating sub-millisecond positions between quanta.
class AudioMasterClock {
public:
    using SteadyClock = std::chrono::steady_clock;

    void update(int64_t media_pts_100ns, SteadyClock::time_point host_now, uint64_t epoch) noexcept {
        std::lock_guard<std::mutex> lock(mu_);
        anchor_pts_100ns_ = media_pts_100ns;
        anchor_host_ = host_now;
        epoch_ = epoch;
        valid_ = true;
    }

    void invalidate(uint64_t new_epoch) noexcept {
        std::lock_guard<std::mutex> lock(mu_);
        valid_ = false;
        epoch_ = new_epoch;
    }

    bool query(SteadyClock::time_point host_now, uint64_t expected_epoch, int64_t& out_pts_100ns) const noexcept {
        std::lock_guard<std::mutex> lock(mu_);
        if (!valid_ || epoch_ != expected_epoch) return false;
        const auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(host_now - anchor_host_).count();
        // Clamp extrapolation to [0, 100 ms] so an audio stall or device swap never causes video to run away.
        const int64_t clamped_100ns = std::clamp<int64_t>(elapsed_ns / 100LL, 0LL, 1000000LL);
        out_pts_100ns = anchor_pts_100ns_ + clamped_100ns;
        return true;
    }

private:
    mutable std::mutex mu_;
    int64_t anchor_pts_100ns_ = 0;
    SteadyClock::time_point anchor_host_{};
    uint64_t epoch_ = 0;
    bool valid_ = false;
};

// Bounded stereo float32 PCM ring buffer with continuous media-PTS tracking.
// Connects a Media Foundation audio decoder thread to the real-time WASAPI render thread.
class StereoAudioPcmFifo {
public:
    explicit StereoAudioPcmFifo(size_t capacity_frames = 48000)
        : capacity_frames_(std::max<size_t>(4096u, capacity_frames)),
          buf_(capacity_frames_ * 2u, 0.0f) {}

    void reset(uint64_t new_epoch) noexcept {
        std::lock_guard<std::mutex> lock(mu_);
        read_pos_ = 0;
        count_frames_ = 0;
        epoch_ = new_epoch;
        has_pts_ = false;
        head_pts_100ns_ = 0;
    }

    uint64_t epoch() const noexcept {
        std::lock_guard<std::mutex> lock(mu_);
        return epoch_;
    }

    size_t buffered_frames() const noexcept {
        std::lock_guard<std::mutex> lock(mu_);
        return count_frames_;
    }

    size_t free_frames() const noexcept {
        std::lock_guard<std::mutex> lock(mu_);
        return capacity_frames_ - count_frames_;
    }

    // Pushes up to `frames` stereo samples. Returns the number of frames accepted.
    size_t push(const float* stereo, size_t frames, int64_t sample_pts_100ns, uint32_t sample_rate, uint64_t expected_epoch) noexcept {
        if (!stereo || frames == 0 || sample_rate == 0) return 0;
        std::lock_guard<std::mutex> lock(mu_);
        if (epoch_ != expected_epoch) return 0;
        const size_t space = capacity_frames_ - count_frames_;
        const size_t take = std::min(frames, space);
        if (take == 0) return 0;

        if (!has_pts_ || count_frames_ == 0) {
            head_pts_100ns_ = sample_pts_100ns;
            has_pts_ = true;
        } else {
            // Re-sync head PTS gently if container discontinuity exceeds 25 ms (e.g. edit list / sparse packets).
            const int64_t expected_tail = head_pts_100ns_ + frames_to_100ns(count_frames_, sample_rate);
            const int64_t drift = sample_pts_100ns - expected_tail;
            if (drift > 250000LL || drift < -250000LL) {
                head_pts_100ns_ = sample_pts_100ns - frames_to_100ns(count_frames_, sample_rate);
            }
        }

        size_t write_pos = (read_pos_ + count_frames_) % capacity_frames_;
        const size_t first = std::min(take, capacity_frames_ - write_pos);
        std::memcpy(buf_.data() + write_pos * 2u, stereo, first * 2u * sizeof(float));
        if (take > first) {
            std::memcpy(buf_.data(), stereo + first * 2u, (take - first) * 2u * sizeof(float));
        }
        count_frames_ += take;
        return take;
    }

    // Pops up to `requested_frames` stereo samples (zero-filling any shortfall).
    // Returns frames actually pulled from the FIFO, and writes the stream PTS at the end of those frames.
    size_t pop(float* out_stereo, size_t requested_frames, uint32_t sample_rate, uint64_t expected_epoch,
               int64_t& out_end_pts_100ns, bool& out_has_pts) noexcept {
        out_has_pts = false;
        out_end_pts_100ns = 0;
        if (!out_stereo || requested_frames == 0 || sample_rate == 0) return 0;
        std::lock_guard<std::mutex> lock(mu_);
        if (epoch_ != expected_epoch || count_frames_ == 0) {
            std::memset(out_stereo, 0, requested_frames * 2u * sizeof(float));
            return 0;
        }
        const size_t take = std::min(requested_frames, count_frames_);
        const size_t first = std::min(take, capacity_frames_ - read_pos_);
        std::memcpy(out_stereo, buf_.data() + read_pos_ * 2u, first * 2u * sizeof(float));
        if (take > first) {
            std::memcpy(out_stereo + first * 2u, buf_.data(), (take - first) * 2u * sizeof(float));
        }
        if (take < requested_frames) {
            std::memset(out_stereo + take * 2u, 0, (requested_frames - take) * 2u * sizeof(float));
        }
        read_pos_ = (read_pos_ + take) % capacity_frames_;
        count_frames_ -= take;
        if (has_pts_) {
            head_pts_100ns_ += frames_to_100ns(take, sample_rate);
            out_end_pts_100ns = head_pts_100ns_;
            out_has_pts = true;
        }
        return take;
    }

    static int64_t frames_to_100ns(size_t frames, uint32_t sample_rate) noexcept {
        if (sample_rate == 0) return 0;
        return static_cast<int64_t>((static_cast<uint64_t>(frames) * 10000000ULL) / static_cast<uint64_t>(sample_rate));
    }

private:
    mutable std::mutex mu_;
    size_t capacity_frames_ = 48000;
    std::vector<float> buf_;
    size_t read_pos_ = 0;
    size_t count_frames_ = 0;
    uint64_t epoch_ = 0;
    bool has_pts_ = false;
    int64_t head_pts_100ns_ = 0;
};

} // namespace prezent::av

#endif /* PREZENT_ENGINE_AV_AUDIO_SYNC_HPP */
