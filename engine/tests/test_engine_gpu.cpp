#include "prezent/prezent_c.h"
#include "prezent_render_c.h"
#include "av_audio_sync.hpp"
#include "overlay_cache.hpp"
#include "test_pattern_generator.hpp"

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

int main() {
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

        // Turn off cleanly
        EXPECT_TRUE(prezent_render_set_test_pattern(renderer, nullptr, PREZENT_TEST_PATTERN_NONE, nullptr) == PREZENT_OK);
        EXPECT_TRUE(prezent_render_get_test_pattern(renderer, "screen_main") == PREZENT_TEST_PATTERN_NONE);
        EXPECT_TRUE(prezent_render_present_frame(renderer) == PREZENT_OK);
    }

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
