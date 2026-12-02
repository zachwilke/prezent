#include "prezent/prezent_c.h"
#include "prezent_render_c.h"

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

namespace {

int g_failures = 0;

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
    // Mid-crossfade transition MUST request continuous VSync redraws!
    EXPECT_TRUE(prezent_render_needs_continuous_present(renderer) == true);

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
