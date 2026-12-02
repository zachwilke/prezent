#ifndef PREZENT_RENDER_C_H
#define PREZENT_RENDER_C_H

#include "prezent/prezent_c.h"
#include <stdint.h>

#ifdef _WIN32
  #ifdef PREZENT_ENGINE_EXPORTS
    #define PREZENT_ENGINE_API __declspec(dllexport)
  #else
    #define PREZENT_ENGINE_API __declspec(dllimport)
  #endif
#else
  #define PREZENT_ENGINE_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PrezentRenderer PrezentRenderer;

typedef struct PrezentGpuAdapterInfo {
    int32_t adapter_index;
    uint32_t vendor_id;            /* 0x106B Apple, 0x10DE NVIDIA, 0x1002/0x1022 AMD, 0x8086 Intel */
    uint32_t device_id;
    uint64_t dedicated_vram_mb;
    uint64_t shared_memory_mb;
    uint8_t is_hardware_accelerated;
    uint8_t is_unified_memory;
    uint8_t is_high_performance;
    uint8_t supports_hw_video_decode;
    uint8_t supports_hw_video_encode;
    uint8_t supports_bc_hap_textures;
    uint8_t supports_nv12_zero_copy;
    uint8_t is_active;
    char name[128];                /* e.g. "Apple M3 Max", "NVIDIA GeForce RTX 4070", "AMD Radeon RX 7800 XT", "Intel Arc A770" */
    char vendor[32];               /* "Apple", "NVIDIA", "AMD", "Intel", "Microsoft WARP" */
    char backend[32];              /* "Metal 3", "Direct3D 11.1" */
    char gpu_family[64];           /* e.g. "Apple9 (M3/M4)", "D3D11 FL 11_1 (DXVA/NVDEC)" */
} PrezentGpuAdapterInfo;

PREZENT_ENGINE_API PrezentRenderer* prezent_render_create(PrezentEngine* core);
PREZENT_ENGINE_API void prezent_render_destroy(PrezentRenderer* renderer);
PREZENT_ENGINE_API const char* prezent_render_backend_name(const PrezentRenderer* renderer);

/* GPU Hardware Discovery & Multi-Vendor Adapter Selection (NVIDIA / AMD / Intel / Apple Silicon) */
PREZENT_ENGINE_API int32_t prezent_render_list_gpu_adapters(
    const PrezentRenderer* renderer,
    PrezentGpuAdapterInfo* out_adapters,
    int32_t max_adapters);

PREZENT_ENGINE_API PrezentStatus prezent_render_get_active_gpu_info(
    const PrezentRenderer* renderer,
    PrezentGpuAdapterInfo* out_info);

PREZENT_ENGINE_API PrezentStatus prezent_render_select_gpu_adapter(
    PrezentRenderer* renderer,
    int32_t adapter_index);

/* Attach an embedded preview surface (CAMetalLayer* on macOS, HWND on Windows) */
PREZENT_ENGINE_API PrezentStatus prezent_render_attach_preview_surface(
    PrezentRenderer* renderer,
    void* native_surface_handle,
    uint32_t width,
    uint32_t height);

/* Dedicated decoupled fullscreen Audience output window (NSWindow on macOS, Win32 HWND on Windows) */
PREZENT_ENGINE_API PrezentStatus prezent_render_open_audience_output(
    PrezentRenderer* renderer,
    int32_t display_index);

PREZENT_ENGINE_API PrezentStatus prezent_render_close_audience_output(
    PrezentRenderer* renderer);

/* Render one composited frame from prezent-core's current RenderSnapshot */
PREZENT_ENGINE_API PrezentStatus prezent_render_present_frame(PrezentRenderer* renderer);

#ifdef __cplusplus
}
#endif

#endif /* PREZENT_RENDER_C_H */
