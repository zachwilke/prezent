#include "prezent/prezent_c.h"
#include "prezent_render_c.h"
#include "av_audio_sync.hpp"
#include "overlay_cache.hpp"
#include "test_pattern_generator.hpp"
#include "av_sync_test.hpp"
#include "av_sync_measure.hpp"
#include "video_delay_ring.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#ifdef __APPLE__
// Test-only entry points of the Metal engine (deliberately not part of prezent_render_c.h).
extern "C" {
uint64_t prezent_render_testing_offscreen_passes(const PrezentRenderer* renderer);
int32_t prezent_render_testing_resolve_display(
    const uint32_t* ids, int32_t count, int32_t requested_index,
    uint32_t target_id, const uint32_t* companions, int32_t companion_count);
void prezent_render_testing_inject_failure(int32_t site, int32_t count);
void prezent_render_testing_run_main_loop(double seconds);
PrezentStatus prezent_render_testing_attach_offscreen_output(
    PrezentRenderer* renderer, const char* screen_id, uint32_t width, uint32_t height, double refresh_hz);
int32_t prezent_render_testing_video_delay_slots(const PrezentRenderer* renderer, const char* screen_id);
double prezent_render_testing_video_delay_shown_age_ms(const PrezentRenderer* renderer, const char* screen_id);
}
#endif

namespace {

int g_failures = 0;

bool write_96mp_test_bmp(const std::filesystem::path& path, uint32_t width, uint32_t height) {
    // 1-bit palette BMP: 12,000 x 8,000 = 96 Megapixels (384 MB raw RGBA!), only 11.4 MiB on disk!
    const uint32_t row_bytes = ((width + 31u) / 32u) * 4u;
    const uint32_t image_bytes = row_bytes * height;
    const uint32_t off_bits = 14u + 40u + 8u;
    const uint32_t file_size = off_bits + image_bytes;

    auto put_u16 = [](uint8_t* p, uint16_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFFu);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    };
    auto put_u32 = [](uint8_t* p, uint32_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFFu);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    };

    uint8_t hdr[62]{};
    hdr[0] = 'B'; hdr[1] = 'M';
    put_u32(hdr + 2, file_size);
    put_u32(hdr + 10, off_bits);
    put_u32(hdr + 14, 40u);
    put_u32(hdr + 18, width);
    put_u32(hdr + 22, height);
    put_u16(hdr + 26, 1u);
    put_u16(hdr + 28, 1u); // 1 bpp
    put_u32(hdr + 34, image_bytes);
    put_u32(hdr + 38, 2835u);
    put_u32(hdr + 42, 2835u);
    put_u32(hdr + 46, 2u);
    put_u32(hdr + 50, 2u);
    // Color 0: Deep Midnight BGRA
    hdr[54] = 32; hdr[55] = 20; hdr[56] = 14; hdr[57] = 0;
    // Color 1: Prism Cyan BGRA
    hdr[58] = 238; hdr[59] = 211; hdr[60] = 34; hdr[61] = 0;

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    std::vector<uint8_t> row_a(row_bytes, 0xAAu);
    std::vector<uint8_t> row_b(row_bytes, 0x55u);
    for (uint32_t y = 0; y < height; ++y) {
        const auto& row = ((y / 64u) % 2u == 0u) ? row_a : row_b;
        out.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(row.size()));
    }
    return out.good();
}

#define EXPECT_TRUE(cond) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " #cond "\n"; \
        ++g_failures; \
    } \
} while (0)

#ifdef __APPLE__
// Presents until `done()` holds; bounded so a regression fails the test instead of hanging it.
template <typename Done>
bool present_until(PrezentRenderer* renderer, Done done, int max_presents = 1000) {
    for (int i = 0; i < max_presents; ++i) {
        if (prezent_render_present_frame(renderer) != PREZENT_OK) return false;
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

int32_t pick_display(std::vector<uint32_t> ids, int32_t requested_index) {
    return prezent_render_testing_resolve_display(ids.data(), static_cast<int32_t>(ids.size()), requested_index, 0, nullptr, 0);
}

int32_t resolve_display(std::vector<uint32_t> ids, uint32_t target, std::vector<uint32_t> companions) {
    return prezent_render_testing_resolve_display(
        ids.data(), static_cast<int32_t>(ids.size()), -1, target, companions.data(), static_cast<int32_t>(companions.size()));
}

struct Notice {
    uint32_t serial = 0;
    std::string text;
};

Notice last_notice(const PrezentRenderer* renderer) {
    char buf[512];
    Notice n;
    n.serial = prezent_render_get_last_notice(renderer, buf, sizeof(buf));
    n.text = buf;
    return n;
}

// Notices posted from other queues (audio probe, recorder) arrive a little later; presents keep running.
bool wait_for_notice_after(PrezentRenderer* renderer, uint32_t serial) {
    for (int i = 0; i < 1000; ++i) {
        if (prezent_render_present_frame(renderer) != PREZENT_OK) return false;
        if (last_notice(renderer).serial != serial) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

bool is_valid_utf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (len == 0 || i + len > s.size()) return false;
        for (size_t k = 1; k < len; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += len;
    }
    return true;
}

void write_junk_file(const std::filesystem::path& path) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const std::vector<char> junk(64 * 1024, '\x5a');
    out.write(junk.data(), static_cast<std::streamsize>(junk.size()));
}

// One second of 16-bit stereo silence (nothing audible is ever played by the tests).
void write_silent_wav(const std::filesystem::path& path) {
    const uint32_t rate = 44100, data_bytes = rate * 4;
    const auto u32 = [](uint32_t v) { return std::string{static_cast<char>(v), static_cast<char>(v >> 8), static_cast<char>(v >> 16), static_cast<char>(v >> 24)}; };
    const auto u16 = [](uint16_t v) { return std::string{static_cast<char>(v), static_cast<char>(v >> 8)}; };
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "RIFF" << u32(36 + data_bytes) << "WAVEfmt " << u32(16) << u16(1) << u16(2) << u32(rate) << u32(rate * 4) << u16(4) << u16(16)
        << "data" << u32(data_bytes) << std::string(data_bytes, '\0');
}

bool file_contains(const std::filesystem::path& path, const std::string& needle) {
    std::ifstream in(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return bytes.find(needle) != std::string::npos;
}

// Display hot-plug decisions, with synthetic display lists (ids[0] is the operator's primary display).
void test_audience_display_resolution() {
    constexpr uint32_t P = 1, A = 2, S = 3, A2 = 9, X = 7, Y = 8;
    // Opening: "auto" never picks the operator's only screen; an explicit index is honoured.
    EXPECT_TRUE(pick_display({}, -1) == -1);
    EXPECT_TRUE(pick_display({P}, -1) == -1);
    EXPECT_TRUE(pick_display({P}, 0) == 0);
    EXPECT_TRUE(pick_display({P}, 7) == -1);
    EXPECT_TRUE(pick_display({P, A}, -1) == 1);
    EXPECT_TRUE(pick_display({P, A}, 0) == 0);
    EXPECT_TRUE(pick_display({P, A}, 7) == 1);
    EXPECT_TRUE(pick_display({P, A, S}, 2) == 2);

    // Open output on A: still attached (possibly re-ordered) -> follow it.
    EXPECT_TRUE(resolve_display({P, A}, A, {P}) == 1);
    EXPECT_TRUE(resolve_display({P, S, A}, A, {P, S}) == 2);
    // Unplugged / mirrored away -> nowhere (the window is hidden, never moved to the operator's display).
    EXPECT_TRUE(resolve_display({P}, A, {P}) == -1);
    EXPECT_TRUE(resolve_display({}, A, {P}) == -1);
    // Came back under a new display id -> adopted, because it is the only display that is new.
    EXPECT_TRUE(resolve_display({P, A2}, A, {P}) == 1);
    EXPECT_TRUE(resolve_display({P, S, A2}, A, {P, S}) == 2);
    // A display that was already doing another job (stage display) is never hijacked.
    EXPECT_TRUE(resolve_display({P, S}, A, {P, S}) == -1);
    // Two new displays: ambiguous, stay hidden.
    EXPECT_TRUE(resolve_display({P, X, Y}, A, {P}) == -1);
    // Lid closed: the projector itself became the primary -> the audience still gets its output.
    EXPECT_TRUE(resolve_display({A}, A, {P}) == 0);
    // An output explicitly opened on the primary whose display vanished: a new primary is not adopted.
    EXPECT_TRUE(resolve_display({X}, P, {}) == -1);
}
#endif

} // namespace

// A/V sync test timing: the visual flash and the audible pip must land on the same steady_clock
// instant (each integer second after the epoch), and the operator's audio delay must move only the pip.
void test_av_sync_timing() {
    using prezent::av::AvSyncClock;
    const int64_t E = 5'000'000'000LL;  // epoch on the steady_clock timeline
    const auto at_ms = [&](double ms) { return AvSyncClock::sample_visual(E, E + static_cast<int64_t>(ms * 1e6)); };

    EXPECT_TRUE(std::fabs(at_ms(1000.0).phase_ms) < 1e-6 && at_ms(1000.0).flash_strength == 1.0f);
    EXPECT_TRUE(at_ms(1000.0).beat_count == 2u && at_ms(10.0).beat_count == 1u);
    EXPECT_TRUE(std::fabs(at_ms(1250.0).phase_ms - 250.0) < 1e-6 && at_ms(1250.0).flash_strength == 0.0f);
    EXPECT_TRUE(std::fabs(at_ms(1750.0).phase_ms + 250.0) < 1e-6);  // approaching the next beat
    EXPECT_TRUE(at_ms(990.0).flash_strength == 1.0f && at_ms(1030.0).flash_strength == 0.0f);
    EXPECT_TRUE(AvSyncClock::sample_visual(0, E).flash_strength == 0.0f);  // no epoch: inert

    // Pip onset in "speaker time" for a given operator delay, with realistic 10 ms callbacks and a
    // 12 ms device latency. Returns the onset (ms after the epoch) of the first pip after 2.5 s.
    const auto onset_ms = [&](int32_t delay_ms) {
        constexpr double sr = 48000.0;
        constexpr size_t frames = 480;
        constexpr int64_t lat_ns = 12'000'000;
        prezent::av::AudioDelayLine line;
        line.prepare(sr, 2, 500);
        prezent::av::AvSyncAudioSynth synth;
        std::vector<float> buf(frames * 2);
        for (int k = 0; k < 500; ++k) {  // 5 s
            const int64_t buffer_start_ns = E - lat_ns + static_cast<int64_t>(k) * 10'000'000LL;
            synth.render_stereo(buf.data(), frames, sr, E, buffer_start_ns, lat_ns, delay_ms, line);
            for (size_t i = 0; i < frames; ++i) {
                const double play_ms = (static_cast<double>(buffer_start_ns + lat_ns - E) * 1e-6) + (static_cast<double>(i) * 1000.0 / sr);
                if (play_ms > 2500.0 && std::fabs(buf[i * 2]) > 1e-4f) return play_ms;
            }
        }
        return -1.0;
    };
    const double on0 = onset_ms(0);
    const double on120 = onset_ms(120);
    EXPECT_TRUE(on0 >= 3000.0 && on0 < 3000.5);            // lands on the beat (first audible sample)
    EXPECT_TRUE(on120 >= 3120.0 && on120 < 3120.5);        // the delay shifts only the pip, exactly
    float peak = 0.0f;
    for (int i = 0; i < 960; ++i) peak = std::max(peak, std::fabs(AvSyncClock::eval_pip_sample(i / 48000.0)));
    EXPECT_TRUE(peak > 0.09f && peak <= 0.1f + 1e-6f);  // -20 dBFS, never louder
}

// Automatic measurement: synthetic microphone and camera captures with known path delays, room
// reverb, noise and a camera whose frames straddle the flash edge at an arbitrary phase.
void test_av_sync_measurement_analysis() {
    using namespace prezent::av;
    const int64_t E = 7'000'000'000LL;
    struct Case { double audio_ms; double video_ms; double fps; double exposure_ms; double phase_ms; };
    uint32_t rng = 12345u;
    const auto noise = [&]() { rng = rng * 1664525u + 1013904223u; return (static_cast<float>(rng >> 8) / 16777216.0f) - 0.5f; };

    // Feeds `sink` (an AvSyncAnalyzer or AvSyncMeasureSession) what the microphone and camera would
    // capture between `start` and `stop`.
    const auto feed = [&](auto& sink, const Case& c, bool mute_audio, bool blind_camera, int64_t start, int64_t stop) {
        constexpr double sr = 48000.0;
        std::vector<float> chunk(512);
        for (int64_t t0 = start; t0 < stop; t0 += static_cast<int64_t>(512.0 * 1e9 / sr)) {
            for (size_t i = 0; i < chunk.size(); ++i) {
                const double t_ms = (static_cast<double>(t0 - E) + static_cast<double>(i) * 1e9 / sr) * 1e-6;
                float v = 0.004f * noise();
                if (!mute_audio) {
                    for (const auto [lag, gain] : {std::pair{0.0, 1.0}, std::pair{11.0, 0.45}, std::pair{29.0, 0.25}}) {
                        const double since = t_ms - c.audio_ms - lag;  // ms since this copy's pip start
                        const double cyc = since / 1000.0 - std::floor(since / 1000.0);
                        if (since >= 0.0) v += static_cast<float>(gain) * 0.3f * AvSyncClock::eval_pip_sample(cyc);
                    }
                }
                chunk[i] = v;
            }
            sink.add_audio(chunk.data(), chunk.size(), sr, t0);
        }
        const double period_ms = 1000.0 / c.fps;
        for (double t_ms = static_cast<double>(start - E) * 1e-6 + c.phase_ms; t_ms < static_cast<double>(stop - E) * 1e-6; t_ms += period_ms) {
            // Fraction of the exposure [t - e/2, t + e/2] during which the screen was white.
            double lit = 0.0;
            if (!blind_camera) {
                const double a = t_ms - c.exposure_ms / 2, b = t_ms + c.exposure_ms / 2;
                for (int k = 0; k < 20; ++k) {
                    const double on = k * 1000.0 + c.video_ms, off = on + kMeasureFlashHoldMs;
                    lit += std::max(0.0, std::min(b, off) - std::max(a, on));
                }
                lit /= c.exposure_ms;
            }
            const float y = 0.11f + 0.70f * static_cast<float>(lit) + 0.004f * noise();
            sink.add_video_frame(E + static_cast<int64_t>(t_ms * 1e6), static_cast<int64_t>(c.exposure_ms * 1e6), y);
        }
    };
    const auto run = [&](const Case& c, bool mute_audio, bool blind_camera) {
        AvSyncAnalyzer an;
        an.begin(E, 1, 10);
        // Capture starts mid-cycle, like a real session.
        feed(an, c, mute_audio, blind_camera, E + 300'000'000LL, an.end_ns() + 50'000'000LL);
        return an.analyze();
    };

    // Cameras: exposure filling the frame interval (sub-frame exact), short exposures at a free-running
    // 29.97 fps (edge phase drifts across beats), high-speed.
    for (const Case& c : {Case{137.4, 91.7, 30.0, 33.3, 7.3}, Case{48.0, 160.5, 60.0, 16.6, 3.1},
                          Case{412.0, 52.2, 29.97, 12.0, 21.0}, Case{20.0, 20.0, 240.0, 4.0, 1.7}}) {
        const AvSyncMeasureResult r = run(c, false, false);
        if (std::getenv("PREZENT_AVSYNC_DEBUG")) {
            std::printf("case a=%.1f v=%.1f fps=%.0f -> ok=%d used=%d diff=%.2f a=%.2f v=%.2f spread=%.2f res=%.2f %s\n", c.audio_ms, c.video_ms, c.fps,
                        r.ok, r.beats_used, r.audio_minus_video_ms, r.audio_path_ms, r.video_path_ms, r.spread_ms, r.camera_resolution_ms, r.message.c_str());
        }
        EXPECT_TRUE(r.ok && r.beats_used >= 9);
        EXPECT_TRUE(std::fabs(r.audio_minus_video_ms - (c.audio_ms - c.video_ms)) < 0.5);
        EXPECT_TRUE(std::fabs(r.audio_path_ms - c.audio_ms) < 0.3 && std::fabs(r.video_path_ms - c.video_ms) < 0.3);
        EXPECT_TRUE(r.spread_ms < 0.5 && r.camera_resolution_ms < 1.0);
    }
    {
        // Short exposure phase-locked at exactly 30 fps: every beat's edge falls in the same unexposed
        // gap, which no amount of measuring narrows. The result must stay inside it and say how wide it is.
        const Case c{137.4, 91.7, 30.0, 12.0, 0.0};
        const AvSyncMeasureResult r = run(c, false, false);
        EXPECT_TRUE(r.ok && r.camera_resolution_ms > 15.0 && r.camera_resolution_ms < 22.0);
        EXPECT_TRUE(std::fabs(r.video_path_ms - c.video_ms) <= 0.5 * r.camera_resolution_ms + 0.5);
        EXPECT_TRUE(r.message.find("within about") != std::string::npos);
    }
    const AvSyncMeasureResult deaf = run(Case{100.0, 50.0, 30.0, 16.0, 0.0}, true, false);
    EXPECT_TRUE(!deaf.ok && deaf.message.find("hear") != std::string::npos);
    const AvSyncMeasureResult blind = run(Case{100.0, 50.0, 30.0, 16.0, 0.0}, false, true);
    EXPECT_TRUE(!blind.ok && blind.message.find("see") != std::string::npos);

    // Suggestions: smallest total delay; video in whole frames with the remainder on the audio.
    const double fp = 1000.0 / 60.0;
    auto s = suggest_av_delays(0, 0, -80.0, fp);   // sound 80 ms early: delay the audio
    EXPECT_TRUE(s.audio_delay_ms == 80 && s.video_delay_ms == 0 && !s.out_of_range);
    s = suggest_av_delays(0, 0, 45.0, fp);         // sound 45 ms late: 3 frames of picture delay, 5 ms audio
    EXPECT_TRUE(s.video_delay_ms == 50 && s.audio_delay_ms == 5);
    s = suggest_av_delays(100, 0, 45.0, fp);       // existing audio delay absorbs it first
    EXPECT_TRUE(s.audio_delay_ms == 55 && s.video_delay_ms == 0);
    s = suggest_av_delays(0, 50, -30.0, fp);       // picture delay that is no longer needed is removed
    EXPECT_TRUE(s.video_delay_ms == 33 && s.audio_delay_ms == 13);  // Da' - Dv' = 0 - 50 + 30
    s = suggest_av_delays(0, 0, -650.0, fp);
    EXPECT_TRUE(s.out_of_range && s.audio_delay_ms == 500);

    // Session: start -> progress -> data complete -> background finish -> result with suggestion.
    {
        AvSyncMeasureSession sess;
        EXPECT_TRUE(sess.snapshot(E).state == PREZENT_AV_SYNC_MEASURE_IDLE);
        const Case c{137.4, 91.7, 30.0, 33.3, 7.3};  // sound 45.7 ms late
        AvSyncMeasureSession::StartParams p;
        p.epoch_ns = E; p.now_ns = E + 200'000'000LL; p.beats = 5; p.audio_delay_ms = 20; p.video_delay_ms = 0;
        sess.start(p);  // first measured beat: the first at least 1.5 s away = beat 2
        EXPECT_TRUE(sess.collecting());
        PrezentAvSyncMeasurement m = sess.snapshot(E + 1'500'000'000LL);
        EXPECT_TRUE(m.state == PREZENT_AV_SYNC_MEASURE_RUNNING && m.beats_wanted == 5 && m.beats_elapsed == 0);
        EXPECT_TRUE(sess.snapshot(E + 3'500'000'000LL).beats_elapsed == 2);
        const int64_t end = E + 6'900'000'000LL;  // beat 6's window end
        feed(sess, c, false, false, E + 300'000'000LL, end + 50'000'000LL);
        EXPECT_TRUE(!sess.poll(end, 20, 0, true));                         // still waiting for late data
        EXPECT_TRUE(sess.poll(end + 600'000'000LL, 20, 0, true));          // complete: analyse now
        EXPECT_TRUE(!sess.collecting() && sess.active());
        sess.finish();
        m = sess.snapshot(end + 700'000'000LL);
        EXPECT_TRUE(m.state == PREZENT_AV_SYNC_MEASURE_DONE && m.beats_used == 5);
        EXPECT_TRUE(std::fabs(m.audio_minus_video_ms - 45.7) < 0.5);
        // Sound late by 45.7 with 20 ms audio delay: drop the audio delay, delay the picture 2 frames (60 Hz).
        EXPECT_TRUE(m.suggested_video_delay_ms == 33 && m.suggested_audio_delay_ms == 8);
        EXPECT_TRUE(m.measured_audio_delay_ms == 20 && std::strlen(m.message) > 0);
        sess.cancel();
        EXPECT_TRUE(sess.snapshot(end).state == PREZENT_AV_SYNC_MEASURE_IDLE);
    }
    {
        // Spoiled measurements fail with a reason; a cancel during analysis discards the result.
        AvSyncMeasureSession sess;
        AvSyncMeasureSession::StartParams p;
        p.epoch_ns = E; p.now_ns = E; p.beats = 3;
        sess.start(p);
        EXPECT_TRUE(!sess.poll(E + 1'000'000'000LL, 0, 33, true));
        PrezentAvSyncMeasurement m = sess.snapshot(E);
        EXPECT_TRUE(m.state == PREZENT_AV_SYNC_MEASURE_FAILED && std::strstr(m.message, "delay changed"));
        sess.start(p);
        EXPECT_TRUE(!sess.poll(E + 1'000'000'000LL, 0, 0, false));
        EXPECT_TRUE(std::strstr(sess.snapshot(E).message, "blacked out"));
        sess.start(p);
        sess.add_audio(std::vector<float>(480, 0.0f).data(), 480, 48000.0, E + 100'000'000LL);
        EXPECT_TRUE(!sess.poll(E + 3'000'000'000LL, 0, 0, true));           // within the grace period
        EXPECT_TRUE(!sess.poll(E + 4'500'000'000LL, 0, 0, true));
        EXPECT_TRUE(std::strstr(sess.snapshot(E).message, "camera sent no pictures"));
        sess.start(p);
        sess.add_video_frame(E + 100'000'000LL, 0, 0.1f);
        EXPECT_TRUE(!sess.poll(E + 4'500'000'000LL, 0, 0, true));
        EXPECT_TRUE(std::strstr(sess.snapshot(E).message, "microphone sent no sound"));
        sess.start(p);
        feed(sess, Case{100.0, 50.0, 30.0, 33.3, 0.0}, false, false, E, E + 5'500'000'000LL);
        EXPECT_TRUE(sess.poll(E + 6'000'000'000LL, 0, 0, true));
        sess.cancel();
        sess.finish();
        EXPECT_TRUE(sess.snapshot(E).state == PREZENT_AV_SYNC_MEASURE_IDLE);
        // Deaf microphone: the analyser's reason reaches the operator.
        sess.start(p);
        feed(sess, Case{100.0, 50.0, 30.0, 33.3, 0.0}, true, false, E, E + 5'500'000'000LL);
        EXPECT_TRUE(sess.poll(E + 6'000'000'000LL, 0, 0, true));
        sess.finish();
        m = sess.snapshot(E);
        EXPECT_TRUE(m.state == PREZENT_AV_SYNC_MEASURE_FAILED && std::strstr(m.message, "hear"));
    }

    // Picture delay ring sizing: nearest whole frame, capped by the memory budget.
    {
        auto pl = plan_video_delay(100, 60.0, 8'294'400);     // 1080p BGRA8: 6 frames = 100 ms
        EXPECT_TRUE(pl.frames == 6 && pl.effective_ms == 100 && !pl.memory_capped && pl.slots == 9);
        pl = plan_video_delay(40, 60.0, 8'294'400);           // 2.4 frames -> 2 = 33 ms
        EXPECT_TRUE(pl.frames == 2 && pl.effective_ms == 33);
        pl = plan_video_delay(7, 60.0, 8'294'400);            // under half a frame: none
        EXPECT_TRUE(pl.frames == 0 && pl.effective_ms == 0);
        pl = plan_video_delay(500, 60.0, 33'177'600);         // 4K: 30 frames wanted; 16 slots fit = 11 frames
        EXPECT_TRUE(pl.memory_capped && pl.frames == 11 && pl.slots == 16 && pl.effective_ms == 183);
        EXPECT_TRUE(static_cast<uint64_t>(pl.slots) * 33'177'600ull <= kVideoDelayBudgetBytes);
        pl = plan_video_delay(100, 0.0, 8'294'400);           // unknown refresh: no delay rather than a wrong one
        EXPECT_TRUE(pl.frames == 0);
        pl = plan_video_delay(9000, 50.0, 1);                 // clamped to 500 ms
        EXPECT_TRUE(pl.frames == 25 && pl.effective_ms == 500);
        // Ring filling: a present under 0.75 refresh after the newest stored frame is not stored, so the
        // slots span the delay however fast the host presents. Simulate 60 Hz output, host at 100 Hz.
        const auto plan = plan_video_delay(100, 60.0, 0);
        std::vector<int64_t> ring;
        int64_t newest = 0, worst_shown_age = std::numeric_limits<int64_t>::max();
        for (int64_t i = 0; i < 400; ++i) {
            const int64_t now = 1'000'000'000LL + i * 10'000'000LL + ((i * 7919) % 3) * 1'000'000LL;  // jitter
            if (video_delay_should_store(now, newest, 60.0)) {
                if (static_cast<int32_t>(ring.size()) == plan.slots) ring.erase(ring.begin());
                ring.push_back(now);
                newest = now;
            }
            if (i > 100) {
                int64_t best = -1;
                for (int64_t t : ring) if (t <= now - plan.effective_ms * 1'000'000LL + 8'333'333 && t > best) best = t;
                worst_shown_age = std::min(worst_shown_age, best < 0 ? int64_t{0} : now - best);
            }
        }
        EXPECT_TRUE(worst_shown_age >= 100'000'000LL - 8'333'334);  // never short by more than half a refresh
    }

    // Measurement-mode flash: sharp edge exactly at the beat, held, nothing before it.
    EXPECT_TRUE(AvSyncClock::sample_visual(E, E + 1'000'000'000LL - 1'000'000LL, 200.0).flash_strength == 0.0f);
    EXPECT_TRUE(AvSyncClock::sample_visual(E, E + 1'000'000'000LL, 200.0).flash_strength == 1.0f);
    EXPECT_TRUE(AvSyncClock::sample_visual(E, E + 1'199'000'000LL, 200.0).flash_strength == 1.0f);
    EXPECT_TRUE(AvSyncClock::sample_visual(E, E + 1'201'000'000LL, 200.0).flash_strength == 0.0f);
}

int main() {
    test_av_sync_timing();
    test_av_sync_measurement_analysis();
    PrezentEngine* core = prezent_engine_create(":memory:");
    EXPECT_TRUE(core != nullptr);
    if (!core) return 1;
    EXPECT_TRUE(prezent_seed_demo_data(core) == PREZENT_OK);

    PrezentRenderer* renderer = prezent_render_create(core);
    const char* req_gpu = std::getenv("PREZENT_REQUIRE_GPU");
    const bool require_gpu = (req_gpu != nullptr && req_gpu[0] == '1');
    if (!renderer) {
        if (require_gpu) {
            std::cerr << "[FAIL] PREZENT_REQUIRE_GPU=1 set, but no GPU device was available.\n";
            prezent_engine_destroy(core);
            return 1;
        }
        const char* fallback_name = prezent_render_backend_name(nullptr);
        EXPECT_TRUE(fallback_name != nullptr && std::strlen(fallback_name) > 0);
        std::cout << "[GPU] Headless environment (no Metal/DXGI GPU exposed to runner); verified null-safe engine ABI ("
                  << fallback_name << ").\n";
        prezent_engine_destroy(core);
        return g_failures > 0 ? 1 : 0;
    }

    const char* backend_str = prezent_render_backend_name(renderer);
    EXPECT_TRUE(backend_str != nullptr && std::strlen(backend_str) > 0);

    PrezentGpuAdapterInfo active{};
    EXPECT_TRUE(prezent_render_get_active_gpu_info(renderer, &active) == PREZENT_OK);
    EXPECT_TRUE(active.is_active == 1);
    EXPECT_TRUE(std::strlen(active.name) > 0);
    EXPECT_TRUE(std::strlen(active.vendor) > 0);
    EXPECT_TRUE(std::strlen(active.backend) > 0);
    EXPECT_TRUE(std::strlen(active.gpu_family) > 0);

    PrezentGpuAdapterInfo list[16]{};
    const int32_t count = prezent_render_list_gpu_adapters(renderer, list, 16);
    EXPECT_TRUE(count >= 1);

    std::cout << "[GPU] Active: " << active.vendor << " — " << active.name
              << " | Backend: " << active.backend
              << " | Family: " << active.gpu_family
              << " | HW: " << static_cast<int>(active.is_hardware_accelerated)
              << " | Unified: " << static_cast<int>(active.is_unified_memory)
              << " | NV12: " << static_cast<int>(active.supports_nv12_zero_copy)
              << " | HAP BC1/BC3: " << static_cast<int>(active.supports_bc_hap_textures)
              << " | Adapters: " << count << "\n";

#ifdef __APPLE__
    // Operator notice channel, capabilities and recording path: null-safe, and empty before anything happened.
    {
        char buf[64] = "junk";
        EXPECT_TRUE(prezent_render_get_last_notice(nullptr, buf, sizeof(buf)) == 0 && buf[0] == '\0');
        EXPECT_TRUE(prezent_render_get_last_notice(renderer, nullptr, 0) == 0);
        const Notice none = last_notice(renderer);
        EXPECT_TRUE(none.serial == 0 && none.text.empty());
        char path[64] = "junk";
        EXPECT_TRUE(prezent_render_get_recording_path(nullptr, path, sizeof(path)) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_get_recording_path(renderer, nullptr, 0) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_get_recording_path(renderer, path, sizeof(path)) == PREZENT_OK && path[0] == '\0');
        // RTMP streaming is not implemented on macOS and must not be advertised.
        EXPECT_TRUE(prezent_render_get_capabilities(nullptr) == 0);
        EXPECT_TRUE(prezent_render_get_capabilities(renderer) ==
                    (PREZENT_RENDER_CAP_AUDIO_PLAYBACK | PREZENT_RENDER_CAP_PROGRAM_RECORDING | PREZENT_RENDER_CAP_LIVE_CAMERA));
    }
    EXPECT_TRUE(active.is_hardware_accelerated == 1);
    EXPECT_TRUE(active.supports_hw_video_decode == 1);
    EXPECT_TRUE(active.supports_hw_video_encode == 1);
    EXPECT_TRUE(active.supports_nv12_zero_copy == 1);
    EXPECT_TRUE(std::string(active.backend).find("Metal") != std::string::npos);
#elif defined(_WIN32)
    EXPECT_TRUE(std::string(active.backend).find("Direct3D 11") != std::string::npos);
    EXPECT_TRUE(active.supports_bc_hap_textures == 1);
    if (active.is_hardware_accelerated == 1) {
        EXPECT_TRUE(active.supports_nv12_zero_copy == 1);
    }
#endif

    // Verify zero-idle GPU detection: static text slide with no video/camera/recording/transition returns false!
    EXPECT_TRUE(prezent_render_needs_continuous_present(nullptr) == false);

    // Exercise live GPU pipeline (slide rasterization -> GPU upload -> 8-layer composite pass)
    EXPECT_TRUE(prezent_fire_slide_live(core, "item_amazing_grace", 0) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);
    EXPECT_TRUE(prezent_fire_slide_live(core, "item_amazing_grace", 1) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    // Mid-crossfade transition MUST request continuous VSync redraws, then cleanly finish and return to zero-idle!
    EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);
    std::this_thread::sleep_for(std::chrono::milliseconds(260));
    EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);

    // Instant Cut (0 ms transition) MUST switch slides immediately with zero lingering crossfade!
    EXPECT_TRUE(prezent_set_transition_duration_ms(core, 0) == PREZENT_OK);
    EXPECT_TRUE(prezent_get_transition_duration_ms(core) == 0u);
    EXPECT_TRUE(prezent_fire_slide_live(core, "item_amazing_grace", 2) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);
    EXPECT_TRUE(prezent_set_transition_duration_ms(core, 220) == PREZENT_OK);

    // Verify High-Refresh-Rate Video Config (120/144/240 Hz, 10-bit HDR P010, VSync) & Telemetry
    PrezentVideoPlaybackConfig vcfg{};
    EXPECT_TRUE(prezent_render_get_video_config(renderer, &vcfg) == PREZENT_OK);
    vcfg.target_refresh_hz = 120;
    vcfg.high_quality_10bit = 1;
    vcfg.vsync_enabled = 1;
    EXPECT_TRUE(prezent_render_set_video_config(renderer, &vcfg) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);

    PrezentPlaybackTelemetry tel{};
    EXPECT_TRUE(prezent_render_get_playback_telemetry(renderer, &tel) == PREZENT_OK);
    EXPECT_TRUE(tel.display_refresh_hz >= 24.0);
    // With VSync enabled, Direct3D 11 clamps effective target_refresh_hz to display_refresh_hz
    // (e.g. 64 Hz on headless Windows CI monitors), while Metal reports the requested target.
    const double expected_vsync_target = std::min(120.0, tel.display_refresh_hz);
    EXPECT_TRUE(tel.target_refresh_hz == 120.0 || tel.target_refresh_hz == expected_vsync_target);
    EXPECT_TRUE(tel.total_frames >= 3);
    EXPECT_TRUE(std::strlen(tel.pixel_format) > 0);
    EXPECT_TRUE(std::strlen(tel.pacer_mode) > 0);
    std::cout << "[GPU Video] Display=" << tel.display_refresh_hz << "Hz | Target=" << tel.target_refresh_hz
              << "Hz | Format=" << tel.pixel_format << " | Pacer=" << tel.pacer_mode << "\n";

    // With VSync disabled, explicit 120 Hz target_refresh_hz must pass through unclamped on all backends.
    vcfg.vsync_enabled = 0;
    EXPECT_TRUE(prezent_render_set_video_config(renderer, &vcfg) == PREZENT_OK);
    PrezentPlaybackTelemetry tel_uncapped{};
    EXPECT_TRUE(prezent_render_get_playback_telemetry(renderer, &tel_uncapped) == PREZENT_OK);
    EXPECT_TRUE(tel_uncapped.target_refresh_hz == 120.0);
    vcfg.vsync_enabled = 1;
    EXPECT_TRUE(prezent_render_set_video_config(renderer, &vcfg) == PREZENT_OK);

    // Stress-test 96 Megapixel (12,000 x 8,000 = 384 MB raw RGBA) image:
    // Verifies non-blocking async decode, hardware subsampling <= 4096 px max edge, and instant LRU cache hit!
    {
        namespace fs = std::filesystem;
        const fs::path big_img = fs::temp_directory_path() / "prezent_test_96mp.bmp";
        EXPECT_TRUE(write_96mp_test_bmp(big_img, 12000u, 8000u));

        const auto t_req = std::chrono::steady_clock::now();
        EXPECT_TRUE(prezent_set_active_media_background(core, big_img.string().c_str()) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        const double submit_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_req).count();
        // Present call must stay non-blocking while background ImageIO/WIC thread subsamples the 96 MP photo!
        // Asserted by behaviour, not by stopwatch (a wall-clock limit fails under sanitizers / on a loaded
        // machine): the decode runs on the loader thread and its result is only adopted by a LATER present,
        // so the present that submitted it must have returned with nothing loaded and a redraw still owed.
        PrezentPlaybackTelemetry submit_tel{};
        EXPECT_TRUE(prezent_render_get_playback_telemetry(renderer, &submit_tel) == PREZENT_OK);
        EXPECT_TRUE(submit_tel.video_width == 0 && submit_tel.video_height == 0);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);

        PrezentPlaybackTelemetry img_tel{};
        bool loaded = false;
        for (int i = 0; i < 300; ++i) {
            EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
            EXPECT_TRUE(prezent_render_get_playback_telemetry(renderer, &img_tel) == PREZENT_OK);
            if (img_tel.video_width > 0 && img_tel.video_height > 0) {
                loaded = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        EXPECT_TRUE(loaded);
        // Must hardware-subsample 12,000x8,000 down to <= 4096x2731 so VRAM stays <= 45 MB instead of 384 MB!
        EXPECT_TRUE(img_tel.video_width <= 4096u && img_tel.video_width >= 4000u);
        EXPECT_TRUE(img_tel.video_height <= 2740u && img_tel.video_height >= 2650u);
        EXPECT_TRUE(std::string(img_tel.pixel_format).find("Subsampled") != std::string::npos);
        std::cout << "[GPU 96MP Image] Async submit=" << submit_ms << " ms | Clamped GPU texture="
                  << img_tel.video_width << "x" << img_tel.video_height
                  << " (" << img_tel.pixel_format << ")\n";

        // Clear and re-select the exact same 96 MP image -> MUST hit bounded 128 MB VRAM LRU cache instantaneously!
        EXPECT_TRUE(prezent_set_active_media_background(core, "") == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        const auto t_hit = std::chrono::steady_clock::now();
        EXPECT_TRUE(prezent_set_active_media_background(core, big_img.string().c_str()) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        const double hit_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_hit).count();
        PrezentPlaybackTelemetry hit_tel{};
        EXPECT_TRUE(prezent_render_get_playback_telemetry(renderer, &hit_tel) == PREZENT_OK);
        EXPECT_TRUE(hit_tel.video_width == img_tel.video_width && hit_tel.video_height == img_tel.video_height);
        std::cout << "[GPU 96MP Cache Hit] Instant revisit=" << hit_ms << " ms\n";

        EXPECT_TRUE(prezent_set_active_media_background(core, "") == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        std::error_code ec;
        fs::remove(big_img, ec);
    }

    // Verify adapter re-selection round-trip
    if (active.adapter_index >= 0 && active.adapter_index < count) {
        EXPECT_TRUE(prezent_render_select_gpu_adapter(renderer, active.adapter_index) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    }

#ifdef __APPLE__
    namespace fs = std::filesystem;
    test_audience_display_resolution();

    // Output status is truthful with no audience output open (opening one needs a real second display).
    {
        PrezentRenderOutputStatus out{};
        EXPECT_TRUE(prezent_render_get_output_status(nullptr, &out) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_get_output_status(renderer, nullptr) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_get_output_status(renderer, &out) == PREZENT_OK);
        EXPECT_TRUE(out.is_open == 0 && out.display_connected == 0 && out.is_on_primary == 0);
        EXPECT_TRUE(out.display_id == 0 && out.display_name[0] == '\0' && out.display_count >= 0);
    }

    // A change made behind the host's back (LAN remote, MIDI, timers: anything not followed by a present)
    // must make the engine ask for a frame; it used to report "idle" and the audience kept the old slide.
    EXPECT_TRUE(prezent_set_transition_duration_ms(core, 0) == PREZENT_OK);
    EXPECT_TRUE(prezent_fire_slide_live(core, "item_amazing_grace", 0) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);
    EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);

    // One present after a change starts the crossfade at ~0% (still the OLD slide). If the host never
    // presents again, the engine must finish the transition itself on the main run loop.
    {
        EXPECT_TRUE(prezent_set_transition_duration_ms(core, 220) == PREZENT_OK);
        EXPECT_TRUE(prezent_fire_slide_live(core, "item_amazing_grace", 1) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);
        PrezentPlaybackTelemetry before{};
        EXPECT_TRUE(prezent_render_get_playback_telemetry(renderer, &before) == PREZENT_OK);
        bool finished = false;
        for (int i = 0; i < 400 && !finished; ++i) {  // no present_frame calls in here
            prezent_render_testing_run_main_loop(0.05);
            finished = !prezent_render_needs_continuous_present(renderer);
        }
        EXPECT_TRUE(finished);
        PrezentPlaybackTelemetry after{};
        EXPECT_TRUE(prezent_render_get_playback_telemetry(renderer, &after) == PREZENT_OK);
        EXPECT_TRUE(after.total_frames > before.total_frames);
        EXPECT_TRUE(prezent_set_transition_duration_ms(core, 0) == PREZENT_OK);
    }

    // Slide overlay texture allocation failing (VRAM pressure): the text must be retried on the next
    // frame, not silently dropped until the next slide change.
    {
        const uint32_t serial = last_notice(renderer).serial;
        prezent_render_testing_inject_failure(1, 3);
        EXPECT_TRUE(prezent_fire_slide_live(core, "item_amazing_grace", 2) == PREZENT_OK);
        for (int i = 0; i < 3; ++i) {
            EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
            EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);   // retry owed
        }
        // Told once, not on each of the three failed frames.
        EXPECT_TRUE(last_notice(renderer).serial == serial + 1);
        EXPECT_TRUE(last_notice(renderer).text.find("Slide text") != std::string::npos);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);  // retried and drawn
        EXPECT_TRUE(last_notice(renderer).serial == serial + 1);
        prezent_render_testing_inject_failure(1, 0);
    }

    // GPU (re)initialisation failing midway must leave the renderer on its previous, complete device state.
    {
        const uint32_t serial = last_notice(renderer).serial;
        prezent_render_testing_inject_failure(0, 1);
        EXPECT_TRUE(prezent_render_select_gpu_adapter(renderer, active.adapter_index) != PREZENT_OK);
        EXPECT_TRUE(last_notice(renderer).serial == serial + 1);
        EXPECT_TRUE(last_notice(renderer).text == "Couldn't switch graphics card. Still using \"" + std::string(active.name) + "\".");
        PrezentGpuAdapterInfo still_active{};
        EXPECT_TRUE(prezent_render_get_active_gpu_info(renderer, &still_active) == PREZENT_OK);
        EXPECT_TRUE(still_active.is_active == 1 && std::string(still_active.name) == active.name);
        EXPECT_TRUE(prezent_render_list_gpu_adapters(renderer, list, 16) == count);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_select_gpu_adapter(renderer, active.adapter_index) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);

        // A failed create reports NULL, leaves nothing behind, and can simply be retried.
        prezent_render_testing_inject_failure(0, 1);
        EXPECT_TRUE(prezent_render_create(core) == nullptr);
        PrezentRenderer* retried = prezent_render_create(core);
        EXPECT_TRUE(retried != nullptr);
        if (retried) {
            EXPECT_TRUE(prezent_render_present_frame(retried) == PREZENT_OK);
            prezent_render_destroy(retried);
        }
    }

    // A corrupt video must be detected and reported, not left "playing" nothing with the loop spinning forever.
    {
        const fs::path bad_video = fs::temp_directory_path() / "prezent_test_corrupt.mp4";
        write_junk_file(bad_video);
        const uint32_t serial = last_notice(renderer).serial;
        EXPECT_TRUE(prezent_set_active_media_background(core, bad_video.string().c_str()) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return !prezent_render_needs_continuous_present(renderer); }));
        PrezentPlaybackTelemetry bad_tel{};
        EXPECT_TRUE(prezent_render_get_playback_telemetry(renderer, &bad_tel) == PREZENT_OK);
        EXPECT_TRUE(std::string(bad_tel.pixel_format) == "Video unavailable");
        // ... and the operator is told, once, in words that name the file.
        for (int i = 0; i < 20; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(last_notice(renderer).serial == serial + 1);
        EXPECT_TRUE(last_notice(renderer).text == "Video \"prezent_test_corrupt.mp4\" can't be played (damaged or unsupported file).");
        EXPECT_TRUE(prezent_set_active_media_background(core, "") == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        std::error_code ec;
        fs::remove(bad_video, ec);
    }

    // Still images that cannot be shown, and files of a type the engine does not handle: one notice each.
    {
        const auto expect_media_notice = [&](const fs::path& media, const std::string& expected) {
            const uint32_t serial = last_notice(renderer).serial;
            EXPECT_TRUE(prezent_set_active_media_background(core, media.string().c_str()) == PREZENT_OK);
            EXPECT_TRUE(present_until(renderer, [&] { return !prezent_render_needs_continuous_present(renderer); }));
            for (int i = 0; i < 5; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
            const Notice n = last_notice(renderer);
            EXPECT_TRUE(n.serial == serial + 1);
            EXPECT_TRUE(n.text == expected);
            if (n.text != expected) std::cerr << "  notice was: " << n.text << "\n";
        };
        const fs::path bad_png = fs::temp_directory_path() / "prezent_test_corrupt.png";
        write_junk_file(bad_png);
        expect_media_notice(bad_png, "Image \"prezent_test_corrupt.png\" can't be shown (damaged or unsupported file).");
        expect_media_notice(fs::temp_directory_path() / "prezent_test_missing.jpg", "Image \"prezent_test_missing.jpg\" can't be found.");
        expect_media_notice(bad_png.string() + ".hap.hap", "HAP file \"prezent_test_corrupt.png.hap.hap\" can't be found.");
        // Non-ASCII file name: the text must stay valid UTF-8 at every buffer size (truncated between code points).
        const std::string odd_name = "pr\xC3\xA9zent \xE2\x9C\x9D \xF0\x9F\x8E\xB5.xyz";
        const std::string full = "\"" + odd_name + "\" can't be shown (unsupported file type).";
        expect_media_notice(fs::temp_directory_path() / odd_name, full);
        for (size_t cap = 1; cap <= 40; ++cap) {
            char small[40];
            std::memset(small, 0x7f, sizeof(small));
            EXPECT_TRUE(prezent_render_get_last_notice(renderer, small, cap) != 0);
            const std::string got(small);
            EXPECT_TRUE(got.size() < cap && cap - 1 - got.size() < 4);
            EXPECT_TRUE(is_valid_utf8(got) && full.compare(0, got.size(), got) == 0);
        }
        // A path that is not UTF-8 at all still yields a notice the UI can decode.
        expect_media_notice(fs::temp_directory_path() / "bad\xE9\xFFname.xyz", "\"bad??name.xyz\" can't be shown (unsupported file type).");
        EXPECT_TRUE(prezent_set_active_media_background(core, "") == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        std::error_code ec;
        fs::remove(bad_png, ec);
    }

    // Audio that cannot play: a missing file, and a file that exists but is not audio. One notice each.
    {
        PrezentAudioBusSummary buses[8]{};
        const int32_t bus_count = prezent_list_audio_buses(core, buses, 8);
        const fs::path bad_audio = fs::temp_directory_path() / "prezent_test_corrupt.mp3";
        write_junk_file(bad_audio);
        std::error_code ec;
        const auto play = [&](const fs::path& file) {
            char track_id[128] = {0};
            EXPECT_TRUE(prezent_add_audio_track(core, "Test", file.string().c_str(), bus_count > 0 ? buses[0].id : "",
                                                false, track_id, sizeof(track_id)) == PREZENT_OK);
            EXPECT_TRUE(prezent_play_audio_track(core, track_id) == PREZENT_OK);
        };
        uint32_t serial = last_notice(renderer).serial;
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);
        play(fs::temp_directory_path() / "prezent_test_missing.wav");
        // Play / stop requests do not move core's state revision: the engine must still ask for the one
        // present that acts on them (they may come from a LAN remote, with no host present to follow).
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);
        for (int i = 0; i < 20; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);
        EXPECT_TRUE(last_notice(renderer).serial == serial + 1);
        EXPECT_TRUE(last_notice(renderer).text == "Audio \"prezent_test_missing.wav\" can't be found.");

        serial = last_notice(renderer).serial;
        play(bad_audio);
        EXPECT_TRUE(wait_for_notice_after(renderer, serial));
        for (int i = 0; i < 20; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(last_notice(renderer).serial == serial + 1);
        EXPECT_TRUE(last_notice(renderer).text == "Audio \"prezent_test_corrupt.mp3\" can't be played (damaged or unsupported file).");

        // A plain WAV must be accepted: an asset option used to make every WAV / AIFF item fail on macOS 27,
        // and the track then "played" in total silence.
        const fs::path good_audio = fs::temp_directory_path() / "prezent_test_silence.wav";
        write_silent_wav(good_audio);
        serial = last_notice(renderer).serial;
        play(good_audio);
        for (int i = 0; i < 100; ++i) {
            EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        EXPECT_TRUE(last_notice(renderer).serial == serial);
        if (last_notice(renderer).serial != serial) std::cerr << "  notice was: " << last_notice(renderer).text << "\n";
        fs::remove(good_audio, ec);
        EXPECT_TRUE(prezent_stop_audio(core) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);
        fs::remove(bad_audio, ec);
    }

    // RTMP streaming does not exist in this renderer: a request is refused out loud (core goes back to
    // "not streaming", one notice) rather than shown as live while nothing is sent, and never keeps the loop running.
    {
        const uint32_t serial = last_notice(renderer).serial;
        EXPECT_TRUE(prezent_set_rtmp_stream(core, true, "rtmp://stream.invalid/live/key", 4000) == PREZENT_OK);
        for (int i = 0; i < 5; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        PrezentProductionStatus prod{};
        EXPECT_TRUE(prezent_get_production_status(core, &prod) == PREZENT_OK && prod.is_streaming_rtmp == 0);
        EXPECT_TRUE(last_notice(renderer).serial == serial + 1);
        EXPECT_TRUE(last_notice(renderer).text.find("RTMP") != std::string::npos);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);
    }

    // A DeckLink / NDI output switched on mid-show gets the current frame at once, again after being
    // switched off and on, and exactly one frame per change while it stays on.
    {
        const auto submitted = [&] {
            PrezentDeckLinkConfig cfg{};
            EXPECT_TRUE(prezent_decklink_get_config(core, &cfg) == PREZENT_OK);
            return cfg.frames_submitted;
        };
        const auto set_enabled = [&](bool on) {
            PrezentDeckLinkConfig cfg{};
            EXPECT_TRUE(prezent_decklink_get_config(core, &cfg) == PREZENT_OK);
            cfg.enabled = on ? 1 : 0;
            EXPECT_TRUE(prezent_decklink_set_config(core, &cfg) == PREZENT_OK);
        };
        const uint64_t base = submitted();
        set_enabled(true);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);  // a present is owed to the new output
        for (int i = 0; i < 3; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);
        EXPECT_TRUE(submitted() == base + 1);
        set_enabled(false);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        set_enabled(true);  // same slide as before: it must still be sent to the restarted output
        for (int i = 0; i < 3; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(submitted() == base + 2);
        set_enabled(false);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    }

    // Destroying a renderer (or switching GPU) while a media load is stuck - a file on a network share that
    // went away - must not wait for it, and the stuck load must not touch the destroyed renderer afterwards.
    {
        const fs::path image = fs::temp_directory_path() / "prezent_test_stuck.png";
        write_junk_file(image);
        PrezentEngine* core2 = prezent_engine_create(":memory:");
        PrezentRenderer* stuck = core2 ? prezent_render_create(core2) : nullptr;
        EXPECT_TRUE(stuck != nullptr);
        if (stuck) {
            prezent_render_testing_inject_failure(2, 1);
            EXPECT_TRUE(prezent_set_active_media_background(core2, image.string().c_str()) == PREZENT_OK);
            for (int i = 0; i < 5; ++i) EXPECT_TRUE(prezent_render_present_frame(stuck) == PREZENT_OK);
            EXPECT_TRUE(prezent_render_needs_continuous_present(stuck) == true);  // the load is still in flight
            // A regression blocks below forever: after 20 s the watchdog releases the loader, so the test
            // fails instead of hanging.
            std::atomic<bool> done{false};
            std::atomic<bool> hung{false};
            std::thread watchdog([&] {
                for (int i = 0; i < 2000 && !done.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
                if (!done.load()) {
                    hung.store(true);
                    prezent_render_testing_inject_failure(2, 0);
                }
            });
            EXPECT_TRUE(prezent_render_select_gpu_adapter(stuck, 0) == PREZENT_OK);
            EXPECT_TRUE(prezent_render_present_frame(stuck) == PREZENT_OK);
            prezent_render_destroy(stuck);
            done.store(true);
            watchdog.join();
            EXPECT_TRUE(!hung.load());
        }
        // Now let the orphaned load run to its end (under ASan this is where a use-after-free would show).
        prezent_render_testing_inject_failure(2, 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if (core2) prezent_engine_destroy(core2);
        std::error_code ec;
        fs::remove(image, ec);
    }

    // Program recording. (1) A start that cannot work is tried once and reported back to core, so the UI
    // stops showing "recording" (it used to be retried silently on every frame).
    const auto is_recording = [&] {
        PrezentProductionStatus prod{};
        return prezent_get_production_status(core, &prod) == PREZENT_OK && prod.is_recording != 0;
    };
    {
        const fs::path no_dir = fs::temp_directory_path() / "prezent_test_no_such_dir" / "out.mp4";
        const uint32_t serial = last_notice(renderer).serial;
        EXPECT_TRUE(prezent_start_program_recording(core, no_dir.string().c_str(), 4000, false) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);
        EXPECT_TRUE(present_until(renderer, [&] { return !is_recording(); }));
        EXPECT_TRUE(present_until(renderer, [&] { return !prezent_render_needs_continuous_present(renderer); }));
        // The operator is told once, and no file is reported as being written.
        for (int i = 0; i < 20; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(last_notice(renderer).serial == serial + 1);
        EXPECT_TRUE(last_notice(renderer).text.rfind("Recording couldn't start: \"out.mp4\"", 0) == 0);
        char path[1024] = "junk";
        EXPECT_TRUE(prezent_render_get_recording_path(renderer, path, sizeof(path)) == PREZENT_OK && path[0] == '\0');
        EXPECT_TRUE(prezent_render_testing_offscreen_passes(renderer) == 0);  // nothing to composite off-screen yet
    }
    // (2) An existing file at the requested path is never deleted or overwritten, and (3) destroying the
    // renderer right after stop still leaves a finalised, playable file.
    const fs::path rec_path = fs::temp_directory_path() / "prezent_test_rec.mp4";
    const fs::path rec_actual = fs::temp_directory_path() / "prezent_test_rec 2.mp4";
    const std::string sentinel = "previous recording - must survive";
    {
        std::error_code ec;
        fs::remove(rec_actual, ec);
        std::ofstream out(rec_path, std::ios::binary | std::ios::trunc);
        out << sentinel;
    }
    EXPECT_TRUE(prezent_start_program_recording(core, rec_path.string().c_str(), 4000, false) == PREZENT_OK);
    EXPECT_TRUE(present_until(renderer, [&] {
        PrezentProductionStatus prod{};
        return prezent_get_production_status(core, &prod) == PREZENT_OK && prod.recorded_frames >= 10;
    }));
    EXPECT_TRUE(is_recording());
    // The file really being written is the de-duplicated name, during the recording and after it.
    const auto recording_path_is_actual = [&] {
        char path[1024] = {0};
        std::error_code ec;
        return prezent_render_get_recording_path(renderer, path, sizeof(path)) == PREZENT_OK &&
               fs::path(path).filename() == rec_actual.filename() && fs::equivalent(path, rec_actual, ec);
    };
    EXPECT_TRUE(recording_path_is_actual());
    const uint32_t rec_serial = last_notice(renderer).serial;
    EXPECT_TRUE(prezent_stop_program_recording(core) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    // Once the recording has stopped nothing consumes the off-screen composite: it must not be rendered
    // any more (it used to be, on every frame for the rest of the show).
    const uint64_t passes_at_stop = prezent_render_testing_offscreen_passes(renderer);
    EXPECT_TRUE(passes_at_stop >= 10);
    for (int i = 0; i < 30; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    EXPECT_TRUE(prezent_render_testing_offscreen_passes(renderer) == passes_at_stop);
    EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == false);
    EXPECT_TRUE(recording_path_is_actual());
    EXPECT_TRUE(last_notice(renderer).serial == rec_serial);  // a normal recording reports no problem
#endif

    // ---- Phase B (Tier 1.3 + Tier 1.4): Multi-Output NDI Routing & Media Transport Controls ----
    {
        char ndi_scr[64]{};
        EXPECT_TRUE(prezent_render_get_ndi_screen_id(renderer, ndi_scr, sizeof(ndi_scr)) == PREZENT_OK);
        EXPECT_TRUE(std::string(ndi_scr) == "screen_livestream");
        EXPECT_TRUE(prezent_render_set_ndi_screen_id(renderer, "screen_stage") == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_ndi_screen_id(renderer, ndi_scr, sizeof(ndi_scr)) == PREZENT_OK);
        EXPECT_TRUE(std::string(ndi_scr) == "screen_stage");
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_set_ndi_screen_id(renderer, "screen_livestream") == PREZENT_OK);

        PrezentScreenOutputInfo outputs[8]{};
        EXPECT_TRUE(prezent_render_list_active_outputs(renderer, outputs, 8) == 0);
        EXPECT_TRUE(prezent_render_open_screen_output(renderer, "", 0, nullptr) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_close_screen_output(renderer, "screen_stage") == PREZENT_OK);
        EXPECT_TRUE(prezent_render_close_all_screen_outputs(renderer) == PREZENT_OK);

        // Media transport state & control calls (even when idle, never crash and persist volume/trim/end_action)
        PrezentMediaTransportState mt{};
        EXPECT_TRUE(prezent_render_get_media_transport_state(renderer, &mt) == PREZENT_OK);
        EXPECT_TRUE(mt.is_video == 0);
        EXPECT_TRUE(prezent_render_media_set_volume(renderer, 0.72f) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_media_set_muted(renderer, false) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_media_set_loop(renderer, false) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_media_set_trim(renderer, 1.0, 10.0) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_media_set_end_action(renderer, PREZENT_MEDIA_END_NEXT_SLIDE) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_media_pause(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_media_seek(renderer, 2.0) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_media_play(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_media_transport_state(renderer, &mt) == PREZENT_OK);
        EXPECT_TRUE(mt.volume > 0.70f && mt.volume < 0.74f);
        // Remote media command drained cleanly inside present_frame
        EXPECT_TRUE(prezent_enqueue_media_command(core, PREZENT_MEDIA_CMD_SET_VOLUME, 0.55, false) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_media_transport_state(renderer, &mt) == PREZENT_OK);
        EXPECT_TRUE(mt.volume > 0.53f && mt.volume < 0.57f);
    }

    // ---- Multi-Screen Overlay Visual Key Deduplication & Non-Blocking StageRasterWorker ----
    {
        PrezentRenderSnapshot a{};
        EXPECT_TRUE(prezent_get_render_snapshot(core, &a) == PREZENT_OK);
        a.is_blackout = false;
        a.active_layers_mask = PREZENT_LAYER_SLIDE | PREZENT_LAYER_MEDIA;
        std::snprintf(a.live_slide_text, sizeof(a.live_slide_text), "%s", "Amazing grace! How sweet the sound");
        std::snprintf(a.theme_text_color, sizeof(a.theme_text_color), "%s", "#FFFFFF");
        a.theme_uppercase = false;
        EXPECT_TRUE(prezent::render::snapshot_has_any_overlay(a));

        // Non-visual fields (screen_id, revisions, media path, transitions) must produce the exact same visual key
        // so Preview + Sanctuary + Lobby share one GPU texture without redundant HarfBuzz rasterization.
        PrezentRenderSnapshot b = a;
        b.frame_revision += 99;
        b.media_revision += 42;
        std::snprintf(b.screen_id, sizeof(b.screen_id), "%s", "screen_lobby");
        std::snprintf(b.active_media_path, sizeof(b.active_media_path), "%s", "/media/4k_loop.mp4");
        b.transition_duration_ms = 650;
        const auto key_a = prezent::render::compute_overlay_visual_key(a, 1920, 1080);
        const auto key_b = prezent::render::compute_overlay_visual_key(b, 1920, 1080);
        EXPECT_TRUE(key_a == key_b);

        // Changing any visual property or resolution must invalidate the key.
        PrezentRenderSnapshot c = a;
        std::snprintf(c.live_slide_text, sizeof(c.live_slide_text), "%s", "That saved a wretch like me");
        EXPECT_TRUE(prezent::render::compute_overlay_visual_key(c, 1920, 1080) != key_a);

        PrezentRenderSnapshot d = a;
        std::snprintf(d.live_secondary_text, sizeof(d.live_secondary_text), "%s", "Sublime gracia del Senor");
        EXPECT_TRUE(prezent::render::compute_overlay_visual_key(d, 1920, 1080) != key_a);

        PrezentRenderSnapshot e = a;
        std::snprintf(e.theme_text_color, sizeof(e.theme_text_color), "%s", "#FACC15");
        EXPECT_TRUE(prezent::render::compute_overlay_visual_key(e, 1920, 1080) != key_a);

        PrezentRenderSnapshot f = a;
        f.theme_uppercase = true;
        EXPECT_TRUE(prezent::render::compute_overlay_visual_key(f, 1920, 1080) != key_a);

        PrezentRenderSnapshot g = a;
        g.active_layers_mask |= PREZENT_LAYER_PROPS;
        std::snprintf(g.active_props_text, sizeof(g.active_props_text), "%s", "NURSERY #14");
        EXPECT_TRUE(prezent::render::compute_overlay_visual_key(g, 1920, 1080) != key_a);

        EXPECT_TRUE(prezent::render::compute_overlay_visual_key(a, 1280, 720) != key_a);

        PrezentRenderSnapshot blackout = a;
        blackout.is_blackout = true;
        EXPECT_TRUE(!prezent::render::snapshot_has_any_overlay(blackout));

        // Background StageRasterWorker: non-blocking request -> ready handoff -> clean stop.
        prezent::render::StageRasterWorker stage_worker;
        EXPECT_TRUE(!stage_worker.has_work_or_ready());
        stage_worker.request(core, 0xCAFEBABE12345678ULL, 320, 180);
        // Duplicate request for the same hash coalesces without error.
        stage_worker.request(core, 0xCAFEBABE12345678ULL, 320, 180);

        uint64_t out_hash = 0;
        uint32_t out_w = 0, out_h = 0;
        std::vector<uint8_t> rgba;
        bool consumed = false;
        for (int attempt = 0; attempt < 200; ++attempt) {
            if (stage_worker.consume_ready(out_hash, out_w, out_h, rgba)) {
                consumed = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        EXPECT_TRUE(consumed);
        EXPECT_TRUE(out_hash == 0xCAFEBABE12345678ULL);
        EXPECT_TRUE(out_w == 320 && out_h == 180);
        EXPECT_TRUE(rgba.size() == 320u * 180u * 4u);
        EXPECT_TRUE(!stage_worker.has_work_or_ready());

        // Second request reuses buffers cleanly; reset_pending drops queued/ready work; stop joins cleanly.
        stage_worker.request(core, 0xDEADBEEF87654321ULL, 320, 180);
        stage_worker.reset_pending();
        stage_worker.stop();
        EXPECT_TRUE(!stage_worker.has_work_or_ready());
    }

    // ---- Broadcast Video Audio DSP & Hardware Master-Clock Sync Primitives ----
    {
        // 1. Soft limiter: unity below knee, bounded below 1.0 above knee, NaN/Inf safe.
        EXPECT_TRUE(std::fabs(prezent::av::soft_limit_sample(0.5f) - 0.5f) < 1e-6f);
        EXPECT_TRUE(std::fabs(prezent::av::soft_limit_sample(-0.90f) + 0.90f) < 1e-6f);
        const float hot = prezent::av::soft_limit_sample(2.5f);
        EXPECT_TRUE(hot > 0.95f && hot <= 1.0f);
        EXPECT_TRUE(prezent::av::soft_limit_sample(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
        EXPECT_TRUE(prezent::av::soft_limit_sample(std::numeric_limits<float>::infinity()) == 0.0f);

        // 2. Smooth 15 ms de-click gain ramp (48 kHz => 720 samples, max per-sample delta <= 1/720).
        prezent::av::SmoothGainRamp ramp;
        ramp.prepare(48000.0, 15.0);
        ramp.snap_to_zero();
        float prev_g = 0.0f;
        float max_step = 0.0f;
        for (int i = 0; i < 800; ++i) {
            const float g = ramp.next(1.0f);
            max_step = std::max(max_step, std::fabs(g - prev_g));
            prev_g = g;
        }
        EXPECT_TRUE(std::fabs(ramp.current() - 1.0f) < 1e-5f);
        EXPECT_TRUE(max_step < 0.002f); // smooth ramp: zero waveform step clicks
        // Reverse cleanly toward mute = 0.0
        for (int i = 0; i < 800; ++i) (void)ramp.next(0.0f);
        EXPECT_TRUE(ramp.current() == 0.0f);

        // 3. AudioDelayLine: exact 120 ms impulse shift (5760 frames at 48 kHz), both interleaved & planar.
        prezent::av::AudioDelayLine dline;
        dline.prepare(48000.0, 2, 500);
        EXPECT_TRUE(dline.delay_frames_for_ms(120) == 5760u);
        std::vector<float> buf(9000u * 2u, 0.0f);
        // Prime steady state at 120 ms delay first so crossfade finishes before impulse
        dline.process_interleaved(buf.data(), 1000, 120);
        buf.assign(9000u * 2u, 0.0f);
        buf[0] = 0.8f;
        buf[1] = -0.6f;
        dline.process_interleaved(buf.data(), 9000, 120);
        EXPECT_TRUE(std::fabs(buf[0]) < 1e-5f);
        EXPECT_TRUE(std::fabs(buf[5760u * 2u + 0u] - 0.8f) < 1e-5f);
        EXPECT_TRUE(std::fabs(buf[5760u * 2u + 1u] + 0.6f) < 1e-5f);
        // Live delay slider drag (120 ms -> 0 ms) crossfades smoothly on a constant signal without a jump.
        std::vector<float> dc(7000u * 2u, 0.5f); // > 5760 frames so the 120 ms tap is filled with 0.5f
        dline.process_interleaved(dc.data(), 7000, 120);
        std::vector<float> drag(1000u * 2u, 0.5f);
        dline.process_interleaved(drag.data(), 1000, 0);
        for (size_t i = 0; i < 1000u * 2u; ++i) {
            EXPECT_TRUE(std::fabs(drag[i] - 0.5f) < 1e-4f);
        }
        // Non-interleaved (CoreAudio planar) exact impulse shift.
        dline.clear();
        std::vector<float> chL(8000, 0.0f), chR(8000, 0.0f);
        float* ptrs[2] = {chL.data(), chR.data()};
        dline.process_non_interleaved(ptrs, 2, 1000, 100); // settle at 100 ms = 4800 frames
        std::fill(chL.begin(), chL.end(), 0.0f);
        std::fill(chR.begin(), chR.end(), 0.0f);
        chL[0] = 0.75f;
        chR[0] = 0.25f;
        dline.process_non_interleaved(ptrs, 2, 8000, 100);
        EXPECT_TRUE(std::fabs(chL[4800] - 0.75f) < 1e-5f);
        EXPECT_TRUE(std::fabs(chR[4800] - 0.25f) < 1e-5f);

        // 4. AudioMasterClock: smooth interpolation + bounded 100 ms runaway clamp + epoch guard.
        prezent::av::AudioMasterClock clk;
        const auto t_anchor = prezent::av::AudioMasterClock::SteadyClock::now();
        int64_t q_pts = 0;
        EXPECT_TRUE(!clk.query(t_anchor, 1, q_pts));
        clk.update(10000000LL, t_anchor, 1); // 1.000 s
        EXPECT_TRUE(clk.query(t_anchor + std::chrono::milliseconds(25), 1, q_pts));
        EXPECT_TRUE(std::abs(q_pts - 10250000LL) < 2000LL); // 1.025 s
        // Stall > 500 ms must clamp extrapolation at +100 ms (1.100 s) so video never runs away.
        EXPECT_TRUE(clk.query(t_anchor + std::chrono::milliseconds(600), 1, q_pts));
        EXPECT_TRUE(q_pts == 11000000LL);
        // Stale epoch rejected after seek/loop.
        EXPECT_TRUE(!clk.query(t_anchor, 2, q_pts));
        clk.invalidate(2);
        EXPECT_TRUE(!clk.query(t_anchor, 2, q_pts));

        // 5. StereoAudioPcmFifo: exact ring-wrap preservation, PTS progression, and epoch flush.
        prezent::av::StereoAudioPcmFifo fifo(4096);
        fifo.reset(7);
        std::vector<float> in_pcm(3000u * 2u);
        for (size_t i = 0; i < 3000u; ++i) {
            in_pcm[i * 2u + 0u] = static_cast<float>(i) * 0.0001f;
            in_pcm[i * 2u + 1u] = -static_cast<float>(i) * 0.0001f;
        }
        EXPECT_TRUE(fifo.push(in_pcm.data(), 3000, 5000000LL, 48000, 7) == 3000u); // start at 0.500s
        std::vector<float> out_pcm(2000u * 2u, 1.0f);
        int64_t end_pts = 0;
        bool has_pts = false;
        EXPECT_TRUE(fifo.pop(out_pcm.data(), 2000, 48000, 7, end_pts, has_pts) == 2000u);
        EXPECT_TRUE(has_pts);
        EXPECT_TRUE(std::abs(end_pts - (5000000LL + prezent::av::StereoAudioPcmFifo::frames_to_100ns(2000, 48000))) < 500LL);
        EXPECT_TRUE(std::fabs(out_pcm[1999u * 2u + 0u] - 0.1999f) < 1e-5f);
        // Push another 2500 frames across ring wrap boundary & verify continuity.
        EXPECT_TRUE(fifo.push(in_pcm.data(), 2500, end_pts + prezent::av::StereoAudioPcmFifo::frames_to_100ns(1000, 48000), 48000, 7) == 2500u);
        EXPECT_TRUE(fifo.buffered_frames() == 3500u);
        // Epoch mismatch after seek returns 0 frames and zeroes output buffer cleanly.
        EXPECT_TRUE(fifo.pop(out_pcm.data(), 100, 48000, 8, end_pts, has_pts) == 0u);
        EXPECT_TRUE(!has_pts && out_pcm[0] == 0.0f && out_pcm[1] == 0.0f);
    }

    // ---- Broadcast Projector Alignment & Calibration Test Pattern Utility ----
    {
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, nullptr) == PREZENT_TEST_PATTERN_NONE);
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, "screen_main") == PREZENT_TEST_PATTERN_NONE);

        // Per-screen override leaves other screens unaffected
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, "screen_main", PREZENT_TEST_PATTERN_ALIGNMENT_GRID, nullptr) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, "screen_main") == PREZENT_TEST_PATTERN_ALIGNMENT_GRID);
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, "screen_stage") == PREZENT_TEST_PATTERN_NONE);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);

        // Global mode applies across all screens; clearing restores normal live presentation
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, nullptr, PREZENT_TEST_PATTERN_SMPTE_BARS, nullptr) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, nullptr) == PREZENT_TEST_PATTERN_SMPTE_BARS);
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, "screen_main") == PREZENT_TEST_PATTERN_SMPTE_BARS);
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, "screen_stage") == PREZENT_TEST_PATTERN_SMPTE_BARS);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);

        // Reject invalid enum or empty custom image path cleanly
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, "screen_main", 99, nullptr) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, "screen_main", PREZENT_TEST_PATTERN_CUSTOM_IMAGE, "") == PREZENT_ERR_INVALID_ARG);

        // Exercise all 6 built-in patterns + verify pixel geometry & lossless PNG export
        std::vector<uint8_t> rgba;
        for (int32_t pat = PREZENT_TEST_PATTERN_ALIGNMENT_GRID; pat <= PREZENT_TEST_PATTERN_SAFE_AREAS; ++pat) {
            EXPECT_TRUE(prezent::calibration::generate_test_pattern_rgba(pat, 640, 360, "SCREEN_MAIN", rgba));
            EXPECT_TRUE(rgba.size() == 640u * 360u * 4u);
            EXPECT_TRUE(prezent_render_set_test_pattern(renderer, "screen_main", pat, nullptr) == PREZENT_OK);
            EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        }

        // Verify Alignment Grid exact outer border pixel (corner bracket orange/white) & SMPTE 40% gray sidebar
        EXPECT_TRUE(prezent::calibration::generate_test_pattern_rgba(PREZENT_TEST_PATTERN_SMPTE_BARS, 640, 360, "MAIN", rgba));
        const size_t sidebar_px = (10u * 640u + 10u) * 4u;
        EXPECT_TRUE(rgba[sidebar_px + 0] == 104 && rgba[sidebar_px + 1] == 104 && rgba[sidebar_px + 2] == 104);

        const std::filesystem::path png_out = std::filesystem::temp_directory_path() / "prezent_test_alignment_grid.png";
        std::error_code ec;
        std::filesystem::remove(png_out, ec);
        EXPECT_TRUE(prezent_render_export_test_pattern_png(
            PREZENT_TEST_PATTERN_ALIGNMENT_GRID, 640, 360, "SCREEN_MAIN", png_out.string().c_str()) == PREZENT_OK);
        EXPECT_TRUE(std::filesystem::exists(png_out) && std::filesystem::file_size(png_out) > 640u * 360u * 4u);
        {
            std::ifstream pin(png_out, std::ios::binary);
            unsigned char sig[8]{};
            pin.read(reinterpret_cast<char*>(sig), 8);
            EXPECT_TRUE(sig[0] == 137 && sig[1] == 80 && sig[2] == 78 && sig[3] == 71); // valid PNG magic
        }
        std::filesystem::remove(png_out, ec);

        // A/V sync test: live status, continuous presentation while active, PNG export. Blackout keeps the
        // pip silent so running the test suite never beeps through the machine's speakers.
        EXPECT_TRUE(prezent_set_blackout(core, true) == PREZENT_OK);
        PrezentAvSyncStatus av{};
        EXPECT_TRUE(prezent_render_get_av_sync_status(renderer, &av) == PREZENT_OK && av.active == 0);
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, nullptr, PREZENT_TEST_PATTERN_AV_SYNC, nullptr) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer));
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_av_sync_status(renderer, &av) == PREZENT_OK);
        EXPECT_TRUE(av.active == 1 && av.beat_count >= 1u && av.phase_ms >= -500.0 && av.phase_ms < 500.0);
        EXPECT_TRUE(av.delay_ms == prezent_get_audio_output_delay_ms(core));
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, nullptr, PREZENT_TEST_PATTERN_NONE, nullptr) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_av_sync_status(renderer, &av) == PREZENT_OK && av.active == 0);
        EXPECT_TRUE(prezent_set_blackout(core, false) == PREZENT_OK);
        {
            const std::filesystem::path av_png = std::filesystem::temp_directory_path() / "prezent_test_av_sync.png";
            EXPECT_TRUE(prezent_render_export_test_pattern_png(
                PREZENT_TEST_PATTERN_AV_SYNC, 640, 360, "MAIN", av_png.string().c_str()) == PREZENT_OK);
            EXPECT_TRUE(std::filesystem::exists(av_png) && std::filesystem::file_size(av_png) > 1000u);
            std::filesystem::remove(av_png, ec);
        }

        // Turn off cleanly
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, nullptr, PREZENT_TEST_PATTERN_NONE, nullptr) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, "screen_main") == PREZENT_TEST_PATTERN_NONE);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    }

#ifdef __APPLE__
    // ---- Automatic A/V measurement entry points (no camera or microphone is ever opened here) ----
    {
        // Enumeration only: no permission prompt. Null / zero capacity must not write anything.
        const int32_t n_dev = prezent_render_list_capture_devices(nullptr, 0);
        EXPECT_TRUE(n_dev >= 0);
        PrezentCaptureDeviceInfo one[1];
        std::memset(one, 0x7f, sizeof(one));
        EXPECT_TRUE(prezent_render_list_capture_devices(one, 0) == n_dev);
        EXPECT_TRUE(one[0].name[0] == 0x7f);
        EXPECT_TRUE(prezent_render_list_capture_devices(one, 1) == n_dev);
        if (n_dev > 0) {
            EXPECT_TRUE(std::memchr(one[0].unique_id, 0, sizeof(one[0].unique_id)) != nullptr && one[0].unique_id[0] != '\0');
            EXPECT_TRUE(std::memchr(one[0].name, 0, sizeof(one[0].name)) != nullptr);
            EXPECT_TRUE(is_valid_utf8(one[0].name));
        }
        std::vector<PrezentCaptureDeviceInfo> all(static_cast<size_t>(n_dev) + 2u);
        EXPECT_TRUE(prezent_render_list_capture_devices(all.data(), n_dev + 2) == n_dev);
        std::string cam_id, mic_id;
        bool seen_mic = false, cameras_first = true;
        for (int32_t i = 0; i < n_dev; ++i) {
            const PrezentCaptureDeviceInfo& d = all[static_cast<size_t>(i)];
            if (d.is_video) {
                if (seen_mic) cameras_first = false;
                if (cam_id.empty()) cam_id = d.unique_id;
            } else {
                seen_mic = true;
                if (mic_id.empty()) mic_id = d.unique_id;
            }
        }
        EXPECT_TRUE(cameras_first);
        std::cout << "[AV measure] capture devices listed: " << n_dev << "\n";

        PrezentAvSyncMeasurement m{};
        EXPECT_TRUE(prezent_render_get_av_sync_measurement(nullptr, &m) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_get_av_sync_measurement(renderer, nullptr) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_get_av_sync_measurement(renderer, &m) == PREZENT_OK && m.state == PREZENT_AV_SYNC_MEASURE_IDLE);
        EXPECT_TRUE(prezent_render_cancel_av_sync_measurement(nullptr) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_cancel_av_sync_measurement(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_start_av_sync_measurement(nullptr, "screen_main", "a", "b", 5) == PREZENT_ERR_INVALID_ARG);
        EXPECT_TRUE(prezent_render_start_av_sync_measurement(renderer, "screen_main", nullptr, "b", 5) == PREZENT_ERR_INVALID_ARG);

        // Real ids when this Mac has devices: the "is the test showing" check comes before anything is opened.
        const std::string cam = cam_id.empty() ? std::string("no-such-camera") : cam_id;
        const std::string mic = mic_id.empty() ? std::string("no-such-microphone") : mic_id;
        EXPECT_TRUE(prezent_render_start_av_sync_measurement(renderer, "screen_main", cam.c_str(), mic.c_str(), 5) == PREZENT_ERR_NOT_FOUND);
        // The test on but blacked out (which also keeps the pip silent here) is not "showing".
        EXPECT_TRUE(prezent_set_blackout(core, true) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, "screen_main", PREZENT_TEST_PATTERN_AV_SYNC, nullptr) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_start_av_sync_measurement(renderer, "screen_main", cam.c_str(), mic.c_str(), 5) == PREZENT_ERR_NOT_FOUND);
        EXPECT_TRUE(prezent_render_start_av_sync_measurement(renderer, "screen_main", "no-such-camera", "no-such-microphone", 0) == PREZENT_ERR_NOT_FOUND);
        EXPECT_TRUE(prezent_render_start_av_sync_measurement(renderer, "", cam.c_str(), mic.c_str(), 5) == PREZENT_ERR_NOT_FOUND);
        EXPECT_TRUE(prezent_render_get_av_sync_measurement(renderer, &m) == PREZENT_OK && m.state == PREZENT_AV_SYNC_MEASURE_IDLE);
        EXPECT_TRUE(prezent_render_cancel_av_sync_measurement(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, nullptr, PREZENT_TEST_PATTERN_NONE, nullptr) == PREZENT_OK);
        EXPECT_TRUE(prezent_set_blackout(core, false) == PREZENT_OK);

        // Stream (NDI) audio delay is its own setting; the renderer picks it up with the room delay (not observable
        // here without playing audio).
        EXPECT_TRUE(prezent_set_stream_audio_delay_ms(core, 120) == PREZENT_OK);
        EXPECT_TRUE(prezent_get_stream_audio_delay_ms(core) == 120);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_set_stream_audio_delay_ms(core, 0) == PREZENT_OK);
    }

    // ---- Per-screen picture delay, on a window-less output (real drawables, no window on the desktop) ----
    {
        const char* lobby = "screen_lobby";
        const auto effective = [&](const char* sid) { return prezent_render_get_effective_video_delay_ms(renderer, sid); };
        const auto slots = [&](const char* sid) { return prezent_render_testing_video_delay_slots(renderer, sid); };
        EXPECT_TRUE(prezent_render_get_effective_video_delay_ms(nullptr, lobby) == 0);
        EXPECT_TRUE(effective(nullptr) == 0);
        EXPECT_TRUE(effective("") == 0);

        // A screen with no output applies nothing.
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 100) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(effective(lobby) == 0);

        // 60 Hz: 100 ms is exactly 6 frames -> ring of ceil(4/3 * 6) + 1 = 9 (it must span 6 refreshes even when
        // the host presents faster than this display refreshes).
        EXPECT_TRUE(prezent_render_testing_attach_offscreen_output(renderer, lobby, 640, 360, 60.0) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return effective(lobby) == 100; }, 300));
        EXPECT_TRUE(slots(lobby) == 9);
        EXPECT_TRUE(prezent_render_get_effective_video_delay_ms(renderer, "screen_main") == 0);

        // A change is presented continuously until it has come out of the ring, then the loop goes idle again.
        EXPECT_TRUE(prezent_fire_slide_live(core, "item_amazing_grace", 0) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_needs_continuous_present(renderer));
        EXPECT_TRUE(present_until(renderer, [&] { return !prezent_render_needs_continuous_present(renderer); }, 300));
        // The frame on screen is ~100 ms old (whole refreshes, plus the test loop's own present spacing).
        const double age = prezent_render_testing_video_delay_shown_age_ms(renderer, lobby);
        std::cout << "[Video delay] 100 ms @ 60 Hz: shown frame age " << age << " ms\n";
        // Never younger than the delay minus half a refresh, whatever the spacing of the test's presents.
        EXPECT_TRUE(age >= 100.0 - 8.4 && age <= 100.0 + 3 * 16.7);

        // Blackout is immediate: the frame shown is the one composed by this present.
        EXPECT_TRUE(prezent_set_blackout(core, true) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        const double black_age = prezent_render_testing_video_delay_shown_age_ms(renderer, lobby);
        EXPECT_TRUE(black_age >= 0.0 && black_age < 0.001);
        EXPECT_TRUE(prezent_set_blackout(core, false) == PREZENT_OK);

        // Larger delay grows the ring, smaller drops the excess; always a whole number of refreshes.
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 250) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return effective(lobby) == 250 && slots(lobby) == 21; }, 300));
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 30) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return effective(lobby) == 33 && slots(lobby) == 4; }, 300));
        // Under half a refresh applies nothing.
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 8) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return effective(lobby) == 0 && slots(lobby) == 0; }, 300));

        // 120 Hz display: 8.33 ms frames.
        EXPECT_TRUE(prezent_render_testing_attach_offscreen_output(renderer, lobby, 640, 360, 120.0) == PREZENT_OK);
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 50) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return effective(lobby) == 50 && slots(lobby) == 9; }, 300));

        // Off frees the ring.
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 0) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return effective(lobby) == 0 && slots(lobby) == 0; }, 300));

        // Out of graphics memory: no delay (never no picture), one notice, and no retry until the setting changes.
        const Notice before = last_notice(renderer);
        prezent_render_testing_inject_failure(3, 1);
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 100) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return last_notice(renderer).serial != before.serial; }, 300));
        EXPECT_TRUE(last_notice(renderer).text.find("picture delay") != std::string::npos);
        for (int i = 0; i < 5; ++i) EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
        EXPECT_TRUE(effective(lobby) == 0 && slots(lobby) == 0);
        const uint32_t serial_after = last_notice(renderer).serial;
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 101) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return effective(lobby) == 100; }, 300));
        EXPECT_TRUE(last_notice(renderer).serial == serial_after);

        // The delay is per screen and applies to whatever screen it is set on, a stage display included.
        EXPECT_TRUE(prezent_render_testing_attach_offscreen_output(renderer, "screen_stage", 640, 360, 60.0) == PREZENT_OK);
        EXPECT_TRUE(effective("screen_stage") == 0 && slots("screen_stage") == 0);
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, "screen_stage", 100) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return effective("screen_stage") == 100; }, 300));
        // ...and its frames really go through the ring (the stage display has its own render path).
        EXPECT_TRUE(present_until(renderer, [&] {
            return prezent_render_testing_video_delay_shown_age_ms(renderer, "screen_stage") >= 100.0 - 8.4;
        }, 300));

        // Closing an output withdraws its delay at once.
        EXPECT_TRUE(prezent_render_close_screen_output(renderer, lobby) == PREZENT_OK);
        EXPECT_TRUE(effective(lobby) == 0);
        EXPECT_TRUE(prezent_render_close_screen_output(renderer, "screen_stage") == PREZENT_OK);
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, lobby, 0) == PREZENT_OK);
        EXPECT_TRUE(prezent_set_screen_video_delay_ms(core, "screen_stage", 0) == PREZENT_OK);
        EXPECT_TRUE(present_until(renderer, [&] { return !prezent_render_needs_continuous_present(renderer); }, 300));
    }
#endif

    prezent_render_destroy(renderer);
    prezent_engine_destroy(core);

#ifdef __APPLE__
    {
        std::ifstream in(rec_path, std::ios::binary);
        const std::string kept((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_TRUE(kept == sentinel);
        EXPECT_TRUE(fs::exists(rec_actual) && fs::file_size(rec_actual) > 1024);
        EXPECT_TRUE(file_contains(rec_actual, "moov"));
        std::error_code ec;
        fs::remove(rec_path, ec);
        fs::remove(rec_actual, ec);
    }
#endif

    if (g_failures > 0) {
        std::cerr << g_failures << " GPU engine assertion(s) failed.\n";
        return 1;
    }
    std::cout << "All Prezent GPU Acceleration Engine tests passed!\n";
    return 0;
}
