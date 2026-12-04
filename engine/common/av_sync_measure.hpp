#ifndef PREZENT_ENGINE_AV_SYNC_MEASURE_HPP
#define PREZENT_ENGINE_AV_SYNC_MEASURE_HPP

#include "av_sync_test.hpp"
#include "prezent_render_c.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace prezent::av {

// Automatic A/V sync measurement from a camera and a microphone at the audience position.
//
// While the A/V sync test runs in measurement mode, every beat k (emitted at epoch + k s) turns the
// screen fully white for kMeasureFlashHoldMs with a sharp rising edge, and plays the 1 kHz pip. The
// platform layer feeds this class (a) microphone samples and (b) per-frame mean brightness of the camera
// image, both stamped on the std::chrono::steady_clock timeline. For each beat this class finds
//   A_k = when the pip arrived at the microphone   (matched filter on the known pip, sub-sample peak)
//   V_k = when the light arrived at the camera      (rising edge, sub-frame from the partially lit frame)
// relative to the emission time, and reports the median of A_k - V_k: positive = sound arrives after the
// picture, negative = sound arrives first. Both paths are measured against the same clock, so speaker,
// projector, processing and air delays are all included, exactly as the audience experiences them.
//
// Not included: any fixed timestamp bias of the capture devices themselves (how a camera stamps its
// frames). That is why the spread over several beats is reported and the result should be confirmed by
// eye/ear on the test pattern.

constexpr double kMeasureFlashHoldMs = 200.0;

struct AvSyncMeasureResult {
    bool ok = false;
    int32_t beats_used = 0;
    double audio_minus_video_ms = 0.0;  // median; > 0 = audio late, < 0 = audio early
    double spread_ms = 0.0;             // robust spread (1.4826 * median absolute deviation)
    double audio_path_ms = 0.0;         // median pip arrival after emission
    double video_path_ms = 0.0;         // light arrival after emission
    double camera_resolution_ms = 0.0;  // how finely the camera could place the light edge (exposure gaps)
    int32_t beats_heard = 0;
    int32_t beats_seen = 0;
    std::string message;                // operator-facing summary or the reason it failed
};

struct AvSyncDelaySuggestion {
    int32_t audio_delay_ms = 0;  // room-speaker audio delay to set
    int32_t video_delay_ms = 0;  // this screen's picture delay to set
    bool out_of_range = false;   // the correction needed more than 500 ms on one side
};

// Smallest total delay that cancels the measured offset. `current_*` are the delays that were active
// while measuring; `frame_ms` is the display refresh period (video delay is applied in whole frames, so
// any remainder goes to the audio delay, which is sample-accurate).
inline AvSyncDelaySuggestion suggest_av_delays(
    int32_t current_audio_delay_ms,
    int32_t current_video_delay_ms,
    double audio_minus_video_ms,
    double frame_ms) {
    AvSyncDelaySuggestion out{};
    // Audio arrival - video arrival = (Da + a) - (Dv + v); we want Da' - Dv' = Da - Dv - X.
    const double target = static_cast<double>(current_audio_delay_ms) - static_cast<double>(current_video_delay_ms) -
                          audio_minus_video_ms;
    double audio = 0.0;
    double video = 0.0;
    if (target >= 0.0) {
        audio = target;
    } else {
        const double fp = (frame_ms > 1.0 && frame_ms < 100.0) ? frame_ms : 1000.0 / 60.0;
        video = std::ceil((-target - 0.5) / fp) * fp;  // whole frames, never less than needed (0.5 ms grace)
        audio = std::max(0.0, video + target);
    }
    if (audio > 500.0 || video > 500.0) out.out_of_range = true;
    out.audio_delay_ms = static_cast<int32_t>(std::lround(std::clamp(audio, 0.0, 500.0)));
    out.video_delay_ms = static_cast<int32_t>(std::lround(std::clamp(video, 0.0, 500.0)));
    return out;
}

class AvSyncAnalyzer {
public:
    // Beats epoch + first_beat .. epoch + first_beat + beats - 1 seconds are measured.
    void begin(int64_t epoch_ns, int64_t first_beat, int32_t beats) {
        epoch_ns_ = epoch_ns;
        first_beat_ = std::max<int64_t>(0, first_beat);
        beats_ = std::clamp<int32_t>(beats, 1, 60);
        audio_.clear();
        audio_samples_ = 0;
        frames_.clear();
    }

    int64_t epoch_ns() const noexcept { return epoch_ns_; }
    int64_t first_beat() const noexcept { return first_beat_; }
    int32_t beats() const noexcept { return beats_; }

    // Last instant whose data is needed: the end of the last beat's search window.
    int64_t end_ns() const noexcept { return beat_ns(first_beat_ + beats_ - 1) + window_after_ns(); }

    // Mono microphone samples; `first_sample_ns` is when the first sample reached the microphone.
    void add_audio(const float* mono, size_t count, double sample_rate, int64_t first_sample_ns) {
        if (!mono || count == 0 || !(sample_rate >= 8000.0 && sample_rate <= 384000.0)) return;
        if (audio_samples_ + count > kMaxAudioSamples) return;
        // Only keep what a beat window can use.
        const int64_t last_ns = first_sample_ns + static_cast<int64_t>(static_cast<double>(count) * 1e9 / sample_rate);
        if (last_ns < beat_ns(first_beat_) - window_before_ns() || first_sample_ns > end_ns()) return;
        audio_.push_back(AudioChunk{first_sample_ns, sample_rate, std::vector<float>(mono, mono + count)});
        audio_samples_ += count;
    }

    // One camera frame: mean brightness (0..1) of the image, the frame's timestamp (taken as the middle
    // of its exposure) and the exposure duration (0 = unknown: the frame interval is used).
    void add_video_frame(int64_t mid_exposure_ns, int64_t exposure_ns, float brightness) {
        if (frames_.size() >= kMaxFrames || !std::isfinite(brightness)) return;
        if (mid_exposure_ns < beat_ns(first_beat_) - window_before_ns() || mid_exposure_ns > end_ns()) return;
        frames_.push_back(Frame{mid_exposure_ns, std::max<int64_t>(0, exposure_ns), std::clamp(brightness, 0.0f, 1.0f)});
    }

    bool has_all_data(int64_t now_ns) const noexcept { return now_ns > end_ns(); }

    AvSyncMeasureResult analyze() const {
        AvSyncMeasureResult r{};
        std::vector<double> a_paths;
        std::vector<int64_t> heard_beats;
        std::vector<std::pair<double, double>> v_spans;  // per seen beat: [early, late] ms
        std::vector<int64_t> seen_beats;
        std::vector<Frame> frames = frames_;
        std::sort(frames.begin(), frames.end(), [](const Frame& x, const Frame& y) { return x.t_ns < y.t_ns; });
        const int64_t frame_interval = median_interval(frames);

        for (int64_t k = first_beat_; k < first_beat_ + beats_; ++k) {
            const int64_t e = beat_ns(k);
            double a_ms = 0.0, v_early = 0.0, v_late = 0.0;
            if (find_pip(e, a_ms)) { ++r.beats_heard; a_paths.push_back(a_ms); heard_beats.push_back(k); }
            if (find_flash(frames, frame_interval, e, v_early, v_late)) {
                ++r.beats_seen;
                v_spans.emplace_back(v_early, v_late);
                seen_beats.push_back(k);
            }
        }

        const int32_t needed = std::max<int32_t>(3, (beats_ * 6 + 9) / 10);  // 60% of the beats
        if (r.beats_heard < needed) {
            r.message = "Couldn't hear the beep clearly (" + std::to_string(r.beats_heard) + " of " + std::to_string(beats_) +
                        " beats). Check the audio output is unmuted, raise the level, or move the microphone closer.";
            return r;
        }
        if (r.beats_seen < needed) {
            r.message = "Couldn't see the white flash (" + std::to_string(r.beats_seen) + " of " + std::to_string(beats_) +
                        " beats). Point the camera at the screen so it fills most of the picture.";
            return r;
        }
        // The light path is the same every beat; each beat only bounds it. Take the value inside the most
        // beats' bounds (a robust intersection: one bad beat cannot empty it), centred in that region.
        // A free-running camera's phase drifts, so the bounds of different beats overlap less and less.
        const VideoEstimate vid = intersect_spans(v_spans);
        r.video_path_ms = vid.value_ms;
        r.camera_resolution_ms = vid.width_ms;
        std::vector<double> diffs;
        for (size_t i = 0, j = 0; i < heard_beats.size(); ++i) {
            while (j < seen_beats.size() && seen_beats[j] < heard_beats[i]) ++j;
            if (j == seen_beats.size() || seen_beats[j] != heard_beats[i]) continue;
            // This beat's own light arrival: the common estimate, as far as this beat's bounds allow.
            const double v = std::clamp(vid.value_ms, v_spans[j].first, v_spans[j].second);
            diffs.push_back(a_paths[i] - v);
        }
        if (static_cast<int32_t>(diffs.size()) < needed) {
            r.message = "Too few beats were both heard and seen. Run the measurement again.";
            return r;
        }
        r.beats_used = static_cast<int32_t>(diffs.size());
        r.audio_minus_video_ms = median(diffs);
        std::vector<double> dev;
        dev.reserve(diffs.size());
        for (double d : diffs) dev.push_back(std::fabs(d - r.audio_minus_video_ms));
        r.spread_ms = 1.4826 * median(dev);
        r.audio_path_ms = median(a_paths);
        r.ok = true;
        if (r.spread_ms > 20.0) {
            r.message = "Measured, but the beats disagree by about " + std::to_string(static_cast<int>(std::lround(r.spread_ms))) +
                        " ms. Steady the camera, reduce room noise, and measure again before applying.";
        } else {
            r.message = "Measured over " + std::to_string(r.beats_used) + " beats.";
            if (r.camera_resolution_ms > 4.0) {
                r.message += " The camera could only place the picture to within about " +
                             std::to_string(static_cast<int>(std::lround(r.camera_resolution_ms))) +
                             " ms (short exposure); measuring longer narrows this.";
            }
        }
        return r;
    }

private:
    struct AudioChunk {
        int64_t t0_ns;
        double sample_rate;
        std::vector<float> samples;
    };
    struct Frame {
        int64_t t_ns;
        int64_t exposure_ns;
        float brightness;
    };

    // Bounded memory: a 30-beat run (~32 s of windows) at up to 384 kHz, ~50 MB worst case.
    static constexpr size_t kMaxAudioSamples = 384000u * 33u;
    static constexpr size_t kMaxFrames = 240u * 70u;

    int64_t epoch_ns_ = 0;
    int64_t first_beat_ = 0;
    int32_t beats_ = 0;
    std::vector<AudioChunk> audio_;
    size_t audio_samples_ = 0;
    std::vector<Frame> frames_;

    // Arrivals are searched from 100 ms before to 900 ms after emission: every path is physically late
    // (up to 500 ms set delay + device/air latency), and the window never overlaps the next beat's.
    static constexpr int64_t window_before_ns() { return 100'000'000; }
    static constexpr int64_t window_after_ns() { return 900'000'000; }
    int64_t beat_ns(int64_t k) const noexcept { return epoch_ns_ + k * 1'000'000'000LL; }

    static double median(std::vector<double> v) {
        if (v.empty()) return 0.0;
        const size_t mid = v.size() / 2;
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid), v.end());
        double m = v[mid];
        if (v.size() % 2 == 0) {
            const double lower = *std::max_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid));
            m = 0.5 * (m + lower);
        }
        return m;
    }

    struct VideoEstimate {
        double value_ms = 0.0;
        double width_ms = 0.0;
    };
    static VideoEstimate intersect_spans(const std::vector<std::pair<double, double>>& spans) {
        constexpr double kTol = 1.0;  // ms of slack per bound for timestamp jitter
        std::vector<std::pair<double, int>> ev;
        for (const auto& s : spans) {
            ev.emplace_back(s.first - kTol, +1);
            ev.emplace_back(s.second + kTol, -1);
        }
        std::sort(ev.begin(), ev.end(), [](const auto& a, const auto& b) {
            return a.first < b.first || (a.first == b.first && a.second > b.second);  // opens before closes
        });
        int depth = 0, best = 0;
        double best_lo = 0.0, best_hi = 0.0;
        for (size_t i = 0; i < ev.size(); ++i) {
            depth += ev[i].second;
            if (depth > best && i + 1 < ev.size()) {
                best = depth;
                best_lo = ev[i].first;
                best_hi = ev[i + 1].first;
            }
        }
        VideoEstimate out;
        out.value_ms = 0.5 * (best_lo + best_hi);
        out.width_ms = std::max(0.0, best_hi - best_lo - 2.0 * kTol);
        return out;
    }

    static int64_t median_interval(const std::vector<Frame>& frames) {
        std::vector<double> d;
        for (size_t i = 1; i < frames.size(); ++i) {
            const int64_t g = frames[i].t_ns - frames[i - 1].t_ns;
            if (g > 0 && g < 200'000'000) d.push_back(static_cast<double>(g));
        }
        return d.empty() ? 33'333'333 : static_cast<int64_t>(median(d));
    }

    // Matched filter on the known pip (1 kHz under its envelope). The magnitude of the quadrature
    // correlation is a smooth hump with no 1 ms tone ambiguity. Room echoes arrive after the direct sound
    // and pile onto the hump's top and trailing side, so the arrival is taken from its LEADING edge: a line
    // fitted to the 15-45 % part of the rise, extrapolated to zero. The same estimator run on a clean pip
    // gives the constant offset between that intercept and the pip's true start.
    struct PipCorrelator {
        double sr = 0.0;
        size_t L = 0;
        std::vector<float> win;
        std::vector<float> br, bi;

        explicit PipCorrelator(double sample_rate) : sr(sample_rate) {
            L = static_cast<size_t>(std::lround(AvSyncClock::kBeepDurationSec * sr));
            win.resize(L);
            for (size_t j = 0; j < L; ++j) win[j] = static_cast<float>(AvSyncClock::pip_envelope(static_cast<double>(j) / sr));
        }
        void load(const std::vector<float>& x) {
            // Baseband: |sum_j x[i+j] env[j] e^{-i w (i+j)}| = |sum_j b[i+j] env[j]| with b = x e^{-i w n}.
            const double w = AvSyncClock::kTwoPi * AvSyncClock::kBeepFreqHz / sr;
            br.resize(x.size());
            bi.resize(x.size());
            for (size_t n = 0; n < x.size(); ++n) {
                br[n] = static_cast<float>(x[n] * std::cos(w * static_cast<double>(n)));
                bi[n] = static_cast<float>(-x[n] * std::sin(w * static_cast<double>(n)));
            }
        }
        size_t lags() const { return br.size() > L ? br.size() - L : 0; }
        double mag(size_t i) const {
            double re = 0.0, im = 0.0;
            for (size_t j = 0; j < L; ++j) {
                re += static_cast<double>(br[i + j]) * win[j];
                im += static_cast<double>(bi[i + j]) * win[j];
            }
            return std::sqrt(re * re + im * im);
        }
        // Peak (coarse scan then refine), then the leading-edge intercept as a fractional lag.
        bool locate(double& intercept, double& peak_out, double& floor_out) const {
            const size_t n = lags();
            if (L < 16 || n < L * 2) return false;
            const size_t stride = std::max<size_t>(1, static_cast<size_t>(sr / 12000.0));
            std::vector<double> coarse;
            coarse.reserve(n / stride + 1);
            size_t best = 0;
            double best_m = -1.0;
            for (size_t i = 0; i < n; i += stride) {
                const double m = mag(i);
                coarse.push_back(m);
                if (m > best_m) { best_m = m; best = i; }
            }
            floor_out = median(coarse);
            const size_t lo = best > stride ? best - stride : 0;
            const size_t hi = std::min(n - 1, best + stride);
            for (size_t i = lo; i <= hi; ++i) {
                const double m = mag(i);
                if (m > best_m) { best_m = m; best = i; }
            }
            peak_out = best_m;
            // Walk back down the rise at full resolution.
            double sx = 0, sy = 0, sxx = 0, sxy = 0;
            int cnt = 0;
            const size_t stop = best > 2 * L ? best - 2 * L : 0;
            for (size_t i = best; i > stop; --i) {
                const double m = mag(i - 1);
                const double r = m / best_m;
                if (r < 0.15) break;
                if (r <= 0.45) {
                    const double x = static_cast<double>(i - 1);
                    sx += x; sy += m; sxx += x * x; sxy += x * m; ++cnt;
                }
            }
            if (cnt < 3) return false;
            const double den = cnt * sxx - sx * sx;
            if (std::fabs(den) < 1e-12) return false;
            const double a = (cnt * sxy - sx * sy) / den;
            const double b = (sy - a * sx) / cnt;
            if (a <= 0.0) return false;
            intercept = -b / a;
            return true;
        }
    };

    // Offset between the estimator's intercept and the true start of a clean pip, in samples.
    static double pip_estimator_offset(double sr) {
        PipCorrelator c(sr);
        std::vector<float> x(c.L * 6, 0.0f);
        const size_t start = c.L * 2;
        for (size_t j = 0; j < c.L; ++j) x[start + j] = AvSyncClock::eval_pip_sample(static_cast<double>(j) / sr);
        c.load(x);
        double icpt = 0.0, pk = 0.0, fl = 0.0;
        if (!c.locate(icpt, pk, fl)) return -static_cast<double>(c.L);
        return icpt - static_cast<double>(start);
    }

    bool find_pip(int64_t emission_ns, double& arrival_ms) const {
        const int64_t lo = emission_ns - window_before_ns();
        const int64_t hi = emission_ns + window_after_ns() + 25'000'000;  // + pip length
        std::vector<float> x;
        int64_t t_first = 0;
        double sr = 0.0;
        for (const AudioChunk& c : audio_) {
            const double step_ns = 1e9 / c.sample_rate;
            const int64_t c_end = c.t0_ns + static_cast<int64_t>(static_cast<double>(c.samples.size()) * step_ns);
            if (c_end < lo || c.t0_ns > hi) continue;
            if (sr == 0.0) sr = c.sample_rate;
            if (std::fabs(c.sample_rate - sr) > 1.0) continue;  // device switched rate mid-measurement
            for (size_t i = 0; i < c.samples.size(); ++i) {
                const int64_t ti = c.t0_ns + static_cast<int64_t>(static_cast<double>(i) * step_ns);
                if (ti < lo || ti > hi) continue;
                if (x.empty()) t_first = ti;
                x.push_back(c.samples[i]);
            }
        }
        if (sr == 0.0) return false;
        PipCorrelator corr(sr);
        corr.load(x);
        double icpt = 0.0, peak = 0.0, floor_m = 0.0;
        if (!corr.locate(icpt, peak, floor_m)) return false;
        double energy = 0.0;
        for (float v : corr.win) energy += static_cast<double>(v) * v;
        // The pip must stand well clear of this window's noise floor, and not be digital silence.
        if (peak < std::max(6.0 * floor_m, 1e-4 * std::sqrt(energy))) return false;
        const double start_samples = icpt - pip_estimator_offset(sr);
        // Samples are taken as contiguous from the first one in the window (capture chunks are).
        const double arrival_ns = static_cast<double>(t_first) + start_samples * 1e9 / sr;
        arrival_ms = (arrival_ns - static_cast<double>(emission_ns)) * 1e-6;
        return true;
    }

    // Rising edge of the full-screen white hold. A frame whose exposure straddles the edge is lit for
    // part of it: its brightness fraction f places the edge inside that exposure (end - f * exposure).
    // Returns the interval [early_ms, late_ms] the edge must lie in: a single point when some frame was
    // partly lit, otherwise the unexposed gap between the last dark frame and the first lit one.
    bool find_flash(const std::vector<Frame>& frames, int64_t interval, int64_t emission_ns, double& early_ms,
                    double& late_ms) const {
        const int64_t lo = emission_ns - window_before_ns();
        const int64_t hi = emission_ns + window_after_ns();
        std::vector<const Frame*> w;
        for (const Frame& f : frames) {
            if (f.t_ns >= lo && f.t_ns <= hi) w.push_back(&f);
        }
        if (w.size() < 6) return false;
        std::vector<double> lum;
        lum.reserve(w.size());
        for (const Frame* f : w) lum.push_back(f->brightness);
        std::vector<double> sorted = lum;
        std::sort(sorted.begin(), sorted.end());
        const double base = sorted[sorted.size() / 10];
        const double peak = sorted[sorted.size() - 1 - sorted.size() / 20];
        const double range = peak - base;
        if (range < 0.04) return false;  // the camera does not see the screen change

        size_t j = w.size();
        for (size_t i = 0; i < w.size(); ++i) {
            if (lum[i] > base + 0.5 * range) { j = i; break; }
        }
        if (j == w.size() || j == 0) return false;  // no edge inside the window, or lit from its start
        // The partially lit frame is the one before the first clearly lit frame, if it is lit at all.
        const auto exposure_of = [&](size_t i) {
            return static_cast<double>(w[i]->exposure_ns > 0 ? std::min(w[i]->exposure_ns, interval) : interval);
        };
        // A frame lit for fraction f of its exposure places the edge f * exposure before that exposure ended.
        const auto edge_in = [&](size_t i, double f) {
            const double e = exposure_of(i);
            return static_cast<double>(w[i]->t_ns) + 0.5 * e - f * e;
        };
        double early_ns = 0.0, late_ns = 0.0;
        const double f_prev = std::clamp((lum[j - 1] - base) / range, 0.0, 1.0);
        const double f_cur = std::clamp((lum[j] - base) / range, 0.0, 1.0);
        if (f_prev > 0.05) {
            early_ns = late_ns = edge_in(j - 1, f_prev);  // frame j-1 straddles the edge
        } else if (f_cur < 0.99) {
            early_ns = late_ns = edge_in(j, f_cur);       // frame j straddles the edge
        } else {
            // Dark frame, then fully lit frame: the edge fell between their exposures (when exposure is
            // shorter than the frame interval). Only the gap is known from this beat.
            late_ns = edge_in(j, f_cur);
            early_ns = std::min(late_ns, static_cast<double>(w[j - 1]->t_ns) + 0.5 * exposure_of(j - 1));
        }
        early_ms = (early_ns - static_cast<double>(emission_ns)) * 1e-6;
        late_ms = (late_ns - static_cast<double>(emission_ns)) * 1e-6;
        return true;
    }
};

// One measurement from start to result, shared by the platform renderers. Thread-safe: capture callbacks
// feed it from their own queues, a housekeeping tick polls it, and the slow analysis runs on a background
// thread via finish(). The platform layer only has to own the capture devices and the full-screen flash.
class AvSyncMeasureSession {
public:
    struct StartParams {
        int64_t epoch_ns = 0;          // the running A/V sync test's epoch
        int64_t now_ns = 0;
        int32_t beats = 10;            // 3..30; 0 = 10
        int32_t audio_delay_ms = 0;    // room audio delay in effect
        int32_t video_delay_ms = 0;    // this screen's picture delay setting
        double frame_ms = 1000.0 / 60.0;  // this screen's refresh period
    };

    // Measurement starts at the first beat at least kWarmupNs away, so the devices are streaming by then.
    static constexpr int64_t kWarmupNs = 1'500'000'000;
    // Capture data reaches us a little after it happened; wait this long past the last beat's window.
    static constexpr int64_t kDeliverySlackNs = 500'000'000;
    // Devices that have sent nothing this long after start are reported as not working.
    static constexpr int64_t kNoDataTimeoutNs = 4'000'000'000;

    void start(const StartParams& p) {
        std::lock_guard<std::mutex> lk(mu_);
        ++generation_;
        const int32_t beats = (p.beats == 0) ? 10 : std::clamp(p.beats, 3, 30);
        const int64_t since = p.now_ns + kWarmupNs - p.epoch_ns;
        const int64_t first = std::max<int64_t>(1, (since + 999'999'999) / 1'000'000'000);
        analyzer_ = AvSyncAnalyzer{};
        analyzer_.begin(p.epoch_ns, first, beats);
        params_ = p;
        params_.beats = beats;
        start_ns_ = p.now_ns;
        audio_chunks_ = 0;
        video_frames_ = 0;
        result_ = AvSyncMeasureResult{};
        suggestion_ = AvSyncDelaySuggestion{};
        message_.clear();
        state_ = State::Collecting;
    }

    void cancel() {
        std::lock_guard<std::mutex> lk(mu_);
        ++generation_;
        analyzer_ = AvSyncAnalyzer{};
        state_ = State::Idle;
        message_.clear();
    }

    // True while the screen must show the measurement flash and the devices must capture.
    bool collecting() const {
        std::lock_guard<std::mutex> lk(mu_);
        return state_ == State::Collecting;
    }
    bool active() const {
        std::lock_guard<std::mutex> lk(mu_);
        return state_ == State::Collecting || state_ == State::Analyzing;
    }

    void add_audio(const float* mono, size_t count, double sample_rate, int64_t first_sample_ns) {
        std::lock_guard<std::mutex> lk(mu_);
        if (state_ != State::Collecting) return;
        ++audio_chunks_;
        analyzer_.add_audio(mono, count, sample_rate, first_sample_ns);
    }

    void add_video_frame(int64_t mid_exposure_ns, int64_t exposure_ns, float brightness) {
        std::lock_guard<std::mutex> lk(mu_);
        if (state_ != State::Collecting) return;
        ++video_frames_;
        analyzer_.add_video_frame(mid_exposure_ns, exposure_ns, brightness);
    }

    // Housekeeping tick. `*_delay_ms` are the delays in effect now (a change spoils the measurement), and
    // `test_showing` is false once the A/V sync test stops or is blacked out. Returns true when the data is
    // complete: the caller must then run finish() on a background thread (never the render/audio thread).
    bool poll(int64_t now_ns, int32_t audio_delay_ms, int32_t video_delay_ms, bool test_showing) {
        std::lock_guard<std::mutex> lk(mu_);
        if (state_ != State::Collecting) return false;
        if (!test_showing) {
            fail_locked("The A/V sync test stopped or was blacked out during the measurement.");
            return false;
        }
        if (audio_delay_ms != params_.audio_delay_ms || video_delay_ms != params_.video_delay_ms) {
            fail_locked("The audio or picture delay changed during the measurement. Measure again.");
            return false;
        }
        if (now_ns - start_ns_ > kNoDataTimeoutNs) {
            if (video_frames_ == 0) {
                fail_locked("The camera sent no pictures. Check it is connected and not in use by another app.");
                return false;
            }
            if (audio_chunks_ == 0) {
                fail_locked("The microphone sent no sound. Check it is connected and not in use by another app.");
                return false;
            }
        }
        if (now_ns > analyzer_.end_ns() + kDeliverySlackNs) {
            state_ = State::Analyzing;
            return true;
        }
        return false;
    }

    // Analyses the captured data (a few hundred ms of CPU) and stores the result.
    void finish() {
        AvSyncAnalyzer job;
        StartParams p;
        uint64_t gen = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (state_ != State::Analyzing) return;
            job = std::move(analyzer_);
            analyzer_ = AvSyncAnalyzer{};
            p = params_;
            gen = generation_;
        }
        const AvSyncMeasureResult r = job.analyze();
        const AvSyncDelaySuggestion s = r.ok
            ? suggest_av_delays(p.audio_delay_ms, p.video_delay_ms, r.audio_minus_video_ms, p.frame_ms)
            : AvSyncDelaySuggestion{};
        std::lock_guard<std::mutex> lk(mu_);
        if (gen != generation_ || state_ != State::Analyzing) return;  // cancelled or restarted meanwhile
        result_ = r;
        suggestion_ = s;
        message_ = r.message;
        if (r.ok && s.out_of_range) {
            message_ += " The correction needed is more than the 500 ms the delays allow; the suggestion is capped.";
        }
        state_ = r.ok ? State::Done : State::Failed;
    }

    PrezentAvSyncMeasurement snapshot(int64_t now_ns) const {
        std::lock_guard<std::mutex> lk(mu_);
        PrezentAvSyncMeasurement m{};
        switch (state_) {
            case State::Idle: m.state = PREZENT_AV_SYNC_MEASURE_IDLE; break;
            case State::Collecting:
            case State::Analyzing: m.state = PREZENT_AV_SYNC_MEASURE_RUNNING; break;
            case State::Done: m.state = PREZENT_AV_SYNC_MEASURE_DONE; break;
            case State::Failed: m.state = PREZENT_AV_SYNC_MEASURE_FAILED; break;
        }
        if (state_ == State::Idle) return m;
        m.beats_wanted = params_.beats;
        if (state_ == State::Collecting) {
            const int64_t first_ns = params_.epoch_ns + analyzer_.first_beat() * 1'000'000'000LL;
            const int64_t done = now_ns < first_ns ? 0 : (now_ns - first_ns) / 1'000'000'000LL + 1;
            m.beats_elapsed = static_cast<int32_t>(std::clamp<int64_t>(done, 0, params_.beats));
        } else {
            m.beats_elapsed = params_.beats;
        }
        m.measured_audio_delay_ms = params_.audio_delay_ms;
        m.measured_video_delay_ms = params_.video_delay_ms;
        if (state_ == State::Done || state_ == State::Failed) {
            m.beats_used = result_.beats_used;
            m.audio_minus_video_ms = result_.audio_minus_video_ms;
            m.spread_ms = result_.spread_ms;
            m.audio_path_ms = result_.audio_path_ms;
            m.video_path_ms = result_.video_path_ms;
            m.camera_resolution_ms = result_.camera_resolution_ms;
        }
        if (state_ == State::Done) {
            m.suggested_audio_delay_ms = suggestion_.audio_delay_ms;
            m.suggested_video_delay_ms = suggestion_.video_delay_ms;
            m.out_of_range = suggestion_.out_of_range ? 1u : 0u;
        }
        const size_t n = std::min(message_.size(), sizeof(m.message) - 1);
        std::memcpy(m.message, message_.data(), n);
        m.message[n] = '\0';
        return m;
    }

private:
    enum class State { Idle, Collecting, Analyzing, Done, Failed };

    void fail_locked(const char* why) {
        ++generation_;
        analyzer_ = AvSyncAnalyzer{};
        message_ = why;
        state_ = State::Failed;
    }

    mutable std::mutex mu_;
    State state_ = State::Idle;
    uint64_t generation_ = 0;
    AvSyncAnalyzer analyzer_;
    StartParams params_;
    int64_t start_ns_ = 0;
    uint64_t audio_chunks_ = 0;
    uint64_t video_frames_ = 0;
    AvSyncMeasureResult result_;
    AvSyncDelaySuggestion suggestion_;
    std::string message_;
};

}  // namespace prezent::av

#endif /* PREZENT_ENGINE_AV_SYNC_MEASURE_HPP */
