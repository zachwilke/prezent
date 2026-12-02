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

PREZENT_ENGINE_API PrezentRenderer* prezent_render_create(PrezentEngine* core);
PREZENT_ENGINE_API void prezent_render_destroy(PrezentRenderer* renderer);
PREZENT_ENGINE_API const char* prezent_render_backend_name(const PrezentRenderer* renderer);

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
