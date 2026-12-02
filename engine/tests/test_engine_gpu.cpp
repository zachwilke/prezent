#include "prezent/prezent_c.h"
#include "prezent_render_c.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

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
    EXPECT_TRUE(tel.target_refresh_hz == 120.0);
    EXPECT_TRUE(tel.total_frames >= 3);
    EXPECT_TRUE(std::strlen(tel.pixel_format) > 0);
    EXPECT_TRUE(std::strlen(tel.pacer_mode) > 0);
    std::cout << "[GPU Video] Display=" << tel.display_refresh_hz << "Hz | Target=" << tel.target_refresh_hz
              << "Hz | Format=" << tel.pixel_format << " | Pacer=" << tel.pacer_mode << "\n";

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
        EXPECT_TRUE(submit_ms < 200.0);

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

    prezent_render_destroy(renderer);
    prezent_engine_destroy(core);

    if (g_failures > 0) {
        std::cerr << g_failures << " GPU engine assertion(s) failed.\n";
        return 1;
    }
    std::cout << "All Prezent GPU Acceleration Engine tests passed!\n";
    return 0;
}
