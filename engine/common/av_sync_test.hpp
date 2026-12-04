#ifndef PREZENT_ENGINE_AV_SYNC_TEST_HPP
#define PREZENT_ENGINE_AV_SYNC_TEST_HPP

#include "av_audio_sync.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace prezent::av {

// Industry-standard 1.000 Hz (60 BPM) EBU/SMPTE broadcast Audio/Video Sync Calibration Test.
//
// Physics & Synchronization Guarantee:
// - Both the GPU visual sweep/flash and the real-time audio pip share one monotonic steady_clock epoch (`epoch_ns`).
// - Audio synthesis pre-compensates the OS/hardware audio buffer+DAC latency (`output_latency_ns`) so when
//   `delay_ms == 0`, the 1000 Hz 20 ms reference pip reaches the speakers at exact integer seconds (`epoch_ns + N * 1.0 s`),
//   matching the exact 0 ms GPU white flash & vernier center-crossing.
// - The synthesized pip then passes through Prezent's real `AudioDelayLine` (`delay_ms` in 0..500 ms), so adjusting
//   the room audio delay slider shifts the audible beep live relative to the visual vernier bar with zero clicks.
//   The NDI/stream copy of the beep goes through the separate stream audio delay instead.
struct AvSyncVisualSample {
    double phase_ms = 0.0;        // Signed cycle offset in [-500.0, +500.0) ms (0.0 = exact beat)
    float flash_strength = 0.0f;  // 1.0 during the ~1-frame 0 ms flash window, 0.0 outside
    float frame_idx_60 = 0.0f;    // Discrete 60 fps frame index within the 1-second cycle [0..59]
    uint64_t beat_count = 0;      // Number of 1 Hz beats elapsed since epoch_ns
};

class AvSyncClock {
public:
    static constexpr double kPeriodSec = 1.0;
    static constexpr double kPeriodMs = 1000.0;
    static constexpr double kBeepFreqHz = 1000.0;
    static constexpr double kBeepDurationSec = 0.020; // 20 ms = 20 exact cycles of 1000 Hz (~1.2 frames at 60 fps)
    static constexpr double kBeepFadeSec = 0.002;     // 2 ms raised-cosine Hann attack/release (click-free)
    // -20 dBFS: close to the EBU R68 / SMPTE RP155 alignment level (-18/-20 dBFS). A calibration tone goes
    // to a live PA, so it must not be loud; the bus fader still scales it (it is mixed before the bus gain).
    static constexpr float  kBeepAmplitude = 0.10f;
    static constexpr double kTwoPi = 6.28318530717958647692;

    static int64_t now_ns() noexcept {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // `flash_hold_ms` > 0 selects measurement mode: instead of the short flash centred on the beat, the
    // flash rises sharply AT the beat and holds for that long, giving a camera a clean edge to time.
    static AvSyncVisualSample sample_visual(int64_t epoch_ns, int64_t target_present_ns, double flash_hold_ms = 0.0) noexcept {
        AvSyncVisualSample out{};
        if (epoch_ns <= 0) return out;
        const double elapsed_ms = static_cast<double>(target_present_ns - epoch_ns) * 1e-6;
        if (elapsed_ms < 0.0) {
            out.phase_ms = std::clamp(elapsed_ms, -500.0, 0.0);
            out.flash_strength = 0.0f;
            out.frame_idx_60 = 0.0f;
            out.beat_count = 0;
            return out;
        }
        const double beats = std::floor(elapsed_ms / kPeriodMs);
        out.beat_count = static_cast<uint64_t>(std::max(0.0, beats)) + 1u;
        double pos_ms = std::fmod(elapsed_ms, kPeriodMs);
        if (pos_ms < 0.0) pos_ms += kPeriodMs;
        // Signed [-500, +500): negative = approaching 0 ms beat, 0 = exact beat, positive = after beat.
        const double signed_ms = (pos_ms >= 500.0) ? (pos_ms - 1000.0) : pos_ms;
        out.phase_ms = signed_ms;

        // Sharp ~1-frame flash centered at 0 ms (+/- 12 ms full white, crisp ramp out by 24 ms so 30/60/120 Hz all catch it).
        const double abs_ms = std::fabs(signed_ms);
        if (flash_hold_ms > 0.0) {
            out.flash_strength = (pos_ms < std::min(flash_hold_ms, 900.0)) ? 1.0f : 0.0f;
        } else if (abs_ms <= 12.0) {
            out.flash_strength = 1.0f;
        } else if (abs_ms < 24.0) {
            out.flash_strength = static_cast<float>(1.0 - (abs_ms - 12.0) / 12.0);
        } else {
            out.flash_strength = 0.0f;
        }

        out.frame_idx_60 = static_cast<float>(std::clamp(std::floor(pos_ms * 0.06), 0.0, 59.0));
        return out;
    }

    // Evaluates the click-free 1000 Hz Hann-windowed pip at cycle phase `cyc_sec` in [0.0, 1.0).
    static float eval_pip_sample(double cyc_sec) noexcept {
        if (cyc_sec < 0.0 || cyc_sec >= kBeepDurationSec) return 0.0f;
        return static_cast<float>(pip_envelope(cyc_sec) * static_cast<double>(kBeepAmplitude) * std::sin(kTwoPi * kBeepFreqHz * cyc_sec));
    }

    // Amplitude envelope of the pip (0..1): raised-cosine attack and release around a flat middle.
    static double pip_envelope(double cyc_sec) noexcept {
        if (cyc_sec < 0.0 || cyc_sec >= kBeepDurationSec) return 0.0;
        double env = 1.0;
        if (cyc_sec < kBeepFadeSec) {
            env = 0.5 - 0.5 * std::cos(3.14159265358979323846 * (cyc_sec / kBeepFadeSec));
        } else if (cyc_sec > (kBeepDurationSec - kBeepFadeSec)) {
            const double tail = (kBeepDurationSec - cyc_sec) / kBeepFadeSec;
            env = 0.5 - 0.5 * std::cos(3.14159265358979323846 * std::clamp(tail, 0.0, 1.0));
        }
        return env;
    }
};

// Real-time audio-thread-safe 1 kHz Beep Synthesizer locked to `AvSyncClock::epoch_ns`.
// Uses sample-accurate continuous progression with off-beat PLL drift locking so callback jitter
// can never chop, click, double-trigger, or drift relative to VSync presentation.
class AvSyncAudioSynth {
public:
    void reset() noexcept {
        anchored_ = false;
        seen_epoch_ns_ = 0;
        stream_time_sec_ = 0.0;
    }

    // Generates `frames` interleaved stereo float samples into `out_stereo` (size >= frames * 2),
    // applies `delay_line` with `delay_ms` (0..500 ms), and returns peak amplitude for activity tracking.
    float render_stereo(
        float* out_stereo,
        size_t frames,
        double sample_rate,
        int64_t epoch_ns,
        int64_t callback_host_ns,
        int64_t output_latency_ns,
        int32_t delay_ms,
        AudioDelayLine& delay_line) noexcept {
        if (!out_stereo || frames == 0) return 0.0f;
        const double sr = (sample_rate >= 8000.0 && sample_rate <= 384000.0) ? sample_rate : 48000.0;

        if (epoch_ns <= 0) {
            std::memset(out_stereo, 0, frames * 2u * sizeof(float));
            reset();
            return 0.0f;
        }

        const int64_t clamped_lat_ns = std::clamp<int64_t>(output_latency_ns, 0LL, 250000000LL);
        const double expected_t_sec = static_cast<double>((callback_host_ns + clamped_lat_ns) - epoch_ns) * 1e-9;

        if (!anchored_ || seen_epoch_ns_ != epoch_ns) {
            seen_epoch_ns_ = epoch_ns;
            stream_time_sec_ = expected_t_sec;
            anchored_ = true;
        } else {
            const double err = expected_t_sec - stream_time_sec_;
            const double cyc_now = stream_time_sec_ - std::floor(stream_time_sec_);
            if (std::fabs(err) > 0.020) {
                // Hard re-lock after audio glitch, buffer underrun, or device hot-swap.
                stream_time_sec_ = expected_t_sec;
            } else if (cyc_now > 0.10 && cyc_now < 0.90) {
                // Gentle off-beat PLL nudge keeps audio sample clock locked < 0.5 ms to steady_clock without
                // ever disturbing phase continuity inside the 20 ms 1000 Hz pip window!
                stream_time_sec_ += err * 0.15;
            }
        }

        const double inv_sr = 1.0 / sr;
        for (size_t i = 0; i < frames; ++i) {
            const double t = stream_time_sec_ + static_cast<double>(i) * inv_sr;
            float s = 0.0f;
            if (t >= 0.0) {
                const double cyc = t - std::floor(t);
                s = AvSyncClock::eval_pip_sample(cyc);
            }
            out_stereo[i * 2u + 0u] = s;
            out_stereo[i * 2u + 1u] = s;
        }
        stream_time_sec_ += static_cast<double>(frames) * inv_sr;

        // Route directly through Prezent's click-free lip-sync delay line (0..500 ms).
        if (delay_line.ready()) {
            delay_line.process_interleaved(out_stereo, frames, delay_ms);
        }

        float peak = 0.0f;
        for (size_t i = 0; i < frames * 2u; ++i) {
            peak = std::max(peak, std::fabs(out_stereo[i]));
        }
        return peak;
    }

private:
    bool anchored_ = false;
    int64_t seen_epoch_ns_ = 0;
    double stream_time_sec_ = 0.0;
};

} // namespace prezent::av

#endif /* PREZENT_ENGINE_AV_SYNC_TEST_HPP */
