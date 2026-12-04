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

typedef struct PrezentVideoPlaybackConfig {
    uint32_t target_refresh_hz;        /* 0 = Auto (Match Display: 60/120/144/240 Hz), or explicit 60/120/144/240 */
    uint8_t high_quality_10bit;        /* 1 = Enable 10-bit P010 HDR / Wide-Color video pipeline when supported */
    uint8_t vsync_enabled;             /* 1 = Tear-free VSync lock; 0 = Ultra-low-latency VRR/AllowTearing */
    uint8_t hw_video_decode;           /* 1 = Apple Media Engine / NVIDIA NVDEC / AMD VCN / Intel Quick Sync */
    uint8_t low_latency_triple_buffer; /* 1 = 3-in-flight GPU swapchain drawables */
} PrezentVideoPlaybackConfig;

typedef struct PrezentPlaybackTelemetry {
    double display_refresh_hz;         /* Detected monitor max refresh rate (e.g. 60, 120, 144, 240 Hz) */
    double target_refresh_hz;          /* Effective target frame rate */
    double measured_fps;               /* Live rolling presented FPS */
    double video_fps;                  /* Active video asset nominal FPS */
    uint32_t video_width;
    uint32_t video_height;
    uint64_t total_frames;
    uint64_t dropped_frames;
    uint8_t vsync_locked;
    uint8_t is_10bit_pipeline;
    uint8_t hw_decode_active;
    char pixel_format[32];             /* e.g. "P010 10-bit HDR", "NV12 Zero-Copy", "HAP Q GPU", "BGRA8" */
    char pacer_mode[48];               /* e.g. "CVDisplayLink VSync", "DXGI Flip-Discard Waitable" */
} PrezentPlaybackTelemetry;

/* High-Quality / High-Refresh-Rate Video Engine Config & Live Telemetry */
PREZENT_ENGINE_API PrezentStatus prezent_render_set_video_config(
    PrezentRenderer* renderer,
    const PrezentVideoPlaybackConfig* config);

PREZENT_ENGINE_API PrezentStatus prezent_render_get_video_config(
    const PrezentRenderer* renderer,
    PrezentVideoPlaybackConfig* out_config);

PREZENT_ENGINE_API PrezentStatus prezent_render_get_playback_telemetry(
    const PrezentRenderer* renderer,
    PrezentPlaybackTelemetry* out_telemetry);

/* Audience (projector) output health, for the operator UI. Poll it a few times per second (UI thread).
 * When the output's display is unplugged the output stays open (is_open = 1, display_connected = 0) but is
 * hidden - it is never moved onto the operator's display - and reappears by itself when the display returns. */
typedef struct PrezentRenderOutputStatus {
    uint8_t is_open;            /* an audience output window exists */
    uint8_t display_connected;  /* the display it was opened on is currently attached */
    uint8_t is_on_primary;      /* 1 = it covers the operator's own (only) display */
    uint8_t reserved;
    int32_t display_count;      /* displays currently attached */
    uint32_t display_id;        /* platform display id the output targets (0 if none) */
    char display_name[128];
} PrezentRenderOutputStatus;

PREZENT_ENGINE_API PrezentStatus prezent_render_get_output_status(const PrezentRenderer* renderer, PrezentRenderOutputStatus* out_status);

/* Displays an audience output can be opened on, in the order prezent_render_open_audience_output's
 * display_index counts them (index 0 = the operator's primary display). Returns the number written. */
typedef struct PrezentRenderDisplayInfo {
    uint32_t display_id;   /* same id PrezentRenderOutputStatus.display_id reports */
    int32_t width;         /* pixels */
    int32_t height;
    uint8_t is_primary;
    uint8_t reserved[3];
    char name[128];        /* friendly name, UTF-8 */
} PrezentRenderDisplayInfo;
PREZENT_ENGINE_API int32_t prezent_render_list_displays(const PrezentRenderer* renderer, PrezentRenderDisplayInfo* out_displays, int32_t max_displays);

/* What this platform's renderer really implements, so a UI can disable controls instead of offering
 * something that silently does nothing. */
#define PREZENT_RENDER_CAP_AUDIO_PLAYBACK    0x1u
#define PREZENT_RENDER_CAP_PROGRAM_RECORDING 0x2u
#define PREZENT_RENDER_CAP_LIVE_CAMERA       0x4u
#define PREZENT_RENDER_CAP_RTMP_STREAM       0x8u
PREZENT_ENGINE_API uint32_t prezent_render_get_capabilities(const PrezentRenderer* renderer);

/* Operator-facing problems the renderer hit on its own (video file unplayable, camera lost, recording
 * stopped because the disk filled, ...). Returns a serial that increases with every new notice and
 * copies the latest text; 0 means nothing has been reported. Poll it with the output status and show
 * the text when the serial changes. */
PREZENT_ENGINE_API uint32_t prezent_render_get_last_notice(const PrezentRenderer* renderer, char* out_message, size_t message_cap);

/* The file the current (or most recent) program recording is really being written to - it can differ
 * from the requested path because an existing file is never overwritten. Empty if none. */
PREZENT_ENGINE_API PrezentStatus prezent_render_get_recording_path(const PrezentRenderer* renderer, char* out_path, size_t path_cap);

/* Returns true only when video, live camera, active slide crossfade, or recording requires continuous VSync redraws.
 * When false (static slide / idle booth), host apps can pause continuous display-link ticks for ~0% idle GPU & cool silent fans. */
PREZENT_ENGINE_API bool prezent_render_needs_continuous_present(
    const PrezentRenderer* renderer);

/* Render one composited frame from prezent-core's current RenderSnapshot */
PREZENT_ENGINE_API PrezentStatus prezent_render_present_frame(PrezentRenderer* renderer);

/* ---- Tier 1.3: True Multi-Output Physical & Virtual Screens Simultaneously + Native HDMI Stage Display ---- */

typedef struct PrezentScreenOutputInfo {
    char screen_id[64];
    char role[32];              /* "audience", "stage", "livestream", "lobby" */
    int32_t display_index;      /* index in prezent_render_list_displays, or -1 if disconnected */
    uint32_t display_id;        /* platform display id (0 if disconnected) */
    int32_t width;              /* drawable pixel width */
    int32_t height;             /* drawable pixel height */
    uint8_t is_open;            /* 1 = output window is logically open */
    uint8_t display_connected;  /* 1 = target physical display is attached */
    uint8_t is_on_primary;      /* 1 = rendered onto primary console display */
    uint8_t reserved;
    char display_name[128];
} PrezentScreenOutputInfo;

/* Opens (or moves) a physical fullscreen output window for `screen_id` ("screen_main", "screen_stage",
 * "screen_livestream", "screen_lobby") on `display_index` (-1 = auto first free external display).
 * `role` may be NULL (inferred from screen_id: "screen_stage" -> "stage", else "audience"). */
PREZENT_ENGINE_API PrezentStatus prezent_render_open_screen_output(
    PrezentRenderer* renderer,
    const char* screen_id,
    int32_t display_index,
    const char* role);

PREZENT_ENGINE_API PrezentStatus prezent_render_close_screen_output(
    PrezentRenderer* renderer,
    const char* screen_id);

PREZENT_ENGINE_API PrezentStatus prezent_render_close_all_screen_outputs(
    PrezentRenderer* renderer);

PREZENT_ENGINE_API int32_t prezent_render_list_active_outputs(
    const PrezentRenderer* renderer,
    PrezentScreenOutputInfo* out_outputs,
    int32_t max_outputs);

/* Selects which logical screen feeds NDI / DeckLink broadcast output (default: "screen_livestream").
 * Supports "screen_livestream" (transparent Alpha Lower-Third), "screen_main", "screen_lobby", or "screen_stage". */
PREZENT_ENGINE_API PrezentStatus prezent_render_set_ndi_screen_id(
    PrezentRenderer* renderer,
    const char* screen_id);

PREZENT_ENGINE_API PrezentStatus prezent_render_get_ndi_screen_id(
    const PrezentRenderer* renderer,
    char* out_screen_id,
    size_t cap);

/* ---- Tier 1.4: Foreground Video & Media Playback Transport Controls ---- */

typedef struct PrezentMediaTransportState {
    uint8_t has_media;
    uint8_t is_video;
    uint8_t is_playing;
    uint8_t is_foreground;
    uint8_t is_looping;
    uint8_t is_muted;
    uint8_t end_action;         /* PrezentMediaEndAction: 0=Clear, 1=Hold, 2=NextSlide */
    uint8_t reserved;
    double position_sec;
    double duration_sec;
    double trim_in_sec;
    double trim_out_sec;        /* 0.0 = full clip duration */
    float volume;               /* 0.0 .. 1.0 */
    char media_path[512];
} PrezentMediaTransportState;

PREZENT_ENGINE_API PrezentStatus prezent_render_media_play(PrezentRenderer* renderer);
PREZENT_ENGINE_API PrezentStatus prezent_render_media_pause(PrezentRenderer* renderer);
PREZENT_ENGINE_API PrezentStatus prezent_render_media_seek(PrezentRenderer* renderer, double seconds);
PREZENT_ENGINE_API PrezentStatus prezent_render_media_set_volume(PrezentRenderer* renderer, float volume_0_to_1);
PREZENT_ENGINE_API PrezentStatus prezent_render_media_set_muted(PrezentRenderer* renderer, bool muted);
PREZENT_ENGINE_API PrezentStatus prezent_render_media_set_loop(PrezentRenderer* renderer, bool loop_enabled);
PREZENT_ENGINE_API PrezentStatus prezent_render_media_set_trim(PrezentRenderer* renderer, double in_sec, double out_sec);
PREZENT_ENGINE_API PrezentStatus prezent_render_media_set_end_action(PrezentRenderer* renderer, uint8_t end_action);
PREZENT_ENGINE_API PrezentStatus prezent_render_get_media_transport_state(
    const PrezentRenderer* renderer,
    PrezentMediaTransportState* out_state);

/* ---- Broadcast Projector Alignment & Screen Calibration Test Pattern Utility ---- */

typedef enum PrezentTestPattern {
    PREZENT_TEST_PATTERN_NONE           = 0,
    PREZENT_TEST_PATTERN_ALIGNMENT_GRID = 1, /* 16:9 Keystone Grid, Aspect Circle, Diagonals, Safe Zones & Corner Labels */
    PREZENT_TEST_PATTERN_SMPTE_BARS     = 2, /* Rec.709 SMPTE RP 219 HD Color Bars + PLUGE + Luminance Ramp */
    PREZENT_TEST_PATTERN_EDGE_BLEND     = 3, /* Multi-Projector Overlap Rulers (0-50%), Phase Chevrons & 50% Gamma Field */
    PREZENT_TEST_PATTERN_FOCUS_LED_MAP  = 4, /* 1px/2px Optical Lens Focus Gratings + Numbered LED Cabinet Tile Grid */
    PREZENT_TEST_PATTERN_GRAYSCALE_RGB  = 5, /* 16-Step Luminance Ramp + Primary/Secondary Color Purity Patches */
    PREZENT_TEST_PATTERN_SAFE_AREAS     = 6, /* Broadcast Action/Title Safe, 4:3, 2.39:1 Scope, Thirds & Lower-Third Band */
    PREZENT_TEST_PATTERN_CUSTOM_IMAGE   = 7, /* Custom user-supplied PNG/JPG calibration chart or LED wall pixel map */
    PREZENT_TEST_PATTERN_AV_SYNC        = 8  /* Live Hardware-Locked 1 Hz Beep-Flash + Sweeping Millisecond Vernier A/V Sync Test */
} PrezentTestPattern;

typedef struct PrezentAvSyncStatus {
    uint8_t  active;           /* 1 while the A/V Sync calibration test is active on any output */
    uint8_t  flash_active;     /* 1 during the exact 0 ms visual flash window */
    int32_t  delay_ms;         /* Current audio output delay applied to the 1 kHz pip (0..500 ms) */
    double   phase_ms;         /* Signed beat offset in [-500.0, +500.0) ms (0.0 = exact flash/beep) */
    double   audio_latency_ms; /* Measured hardware audio DAC output latency reported by CoreAudio / WASAPI */
    uint64_t beat_count;       /* Total 1 Hz reference beats elapsed since start */
} PrezentAvSyncStatus;

/* Projects a calibration test pattern through the live screen warp / edge-blend / LED crop pipeline.
 * Pass `screen_id == NULL` or `""` to apply globally across ALL screens (including Preview).
 * Pass a specific `screen_id` (e.g. "screen_main", "screen_stage") to override that screen only.
 * `custom_image_path` is used only when `pattern == PREZENT_TEST_PATTERN_CUSTOM_IMAGE`. */
PREZENT_ENGINE_API PrezentStatus prezent_render_set_test_pattern(
    PrezentRenderer* renderer,
    const char* screen_id,
    int32_t pattern,
    const char* custom_image_path);

/* Returns the active PrezentTestPattern enum value for `screen_id` (NULL/"" queries global setting). */
PREZENT_ENGINE_API int32_t prezent_render_get_test_pattern(
    const PrezentRenderer* renderer,
    const char* screen_id);

/* Reads live telemetry from the built-in Audio/Video Sync Calibration Test. */
PREZENT_ENGINE_API PrezentStatus prezent_render_get_av_sync_status(
    const PrezentRenderer* renderer,
    PrezentAvSyncStatus* out_status);

/* ---- Per-screen picture delay ----
 * The delay itself is a show setting (prezent_set_screen_video_delay_ms in the core). The renderer holds
 * whole display frames back, so the delay it actually applies is a multiple of the screen's refresh period
 * and may be capped by GPU memory on very large outputs. This returns what is actually applied (0 when the
 * screen is not shown or the delay is off). */
PREZENT_ENGINE_API int32_t prezent_render_get_effective_video_delay_ms(
    const PrezentRenderer* renderer,
    const char* screen_id);

/* ---- Automatic A/V sync measurement (camera + microphone at an audience seat) ----
 * While the A/V Sync test pattern is showing on `screen_id` (not blacked out), the screen turns fully white
 * at each beat and the capture devices time the light and the beep as they arrive. The result is the
 * offset an audience member there experiences, with suggested room-audio and screen-picture delays that
 * cancel it. The camera and microphone permission must already be granted (the app asks the OS). */
typedef struct PrezentCaptureDeviceInfo {
    char    unique_id[256];  /* pass to prezent_render_start_av_sync_measurement */
    char    name[128];       /* human-readable, e.g. "FaceTime HD Camera", "iPhone Microphone" */
    uint8_t is_video;        /* 1 = camera, 0 = microphone */
    uint8_t reserved[7];
} PrezentCaptureDeviceInfo;

/* Fills up to `capacity` devices (cameras first) and returns how many there are in total. */
PREZENT_ENGINE_API int32_t prezent_render_list_capture_devices(
    PrezentCaptureDeviceInfo* out_devices,
    int32_t capacity);

typedef enum PrezentAvSyncMeasureState {
    PREZENT_AV_SYNC_MEASURE_IDLE    = 0,
    PREZENT_AV_SYNC_MEASURE_RUNNING = 1,
    PREZENT_AV_SYNC_MEASURE_DONE    = 2,  /* result fields are valid */
    PREZENT_AV_SYNC_MEASURE_FAILED  = 3   /* `message` says why */
} PrezentAvSyncMeasureState;

typedef struct PrezentAvSyncMeasurement {
    int32_t state;                    /* PrezentAvSyncMeasureState */
    int32_t beats_wanted;
    int32_t beats_elapsed;            /* progress while RUNNING */
    int32_t beats_used;               /* beats both heard and seen */
    double  audio_minus_video_ms;     /* > 0: sound arrives after the picture; < 0: before it */
    double  spread_ms;                /* robust spread across beats */
    double  audio_path_ms;            /* beep emission -> microphone */
    double  video_path_ms;            /* flash emission -> camera */
    double  camera_resolution_ms;     /* how finely the camera could place the light edge (0 = exact) */
    int32_t measured_audio_delay_ms;  /* room audio delay that was active while measuring */
    int32_t measured_video_delay_ms;  /* this screen's picture delay that was active while measuring */
    int32_t suggested_audio_delay_ms; /* set with prezent_set_audio_output_delay_ms */
    int32_t suggested_video_delay_ms; /* set with prezent_set_screen_video_delay_ms */
    uint8_t out_of_range;             /* the correction needs more than 500 ms on one side */
    uint8_t reserved[7];
    char    message[256];             /* operator-facing summary or failure reason (UTF-8) */
} PrezentAvSyncMeasurement;

/* Starts a measurement of `beats` beats (3..30; 0 = 10). PREZENT_ERR_NOT_FOUND: the A/V Sync test is not
 * showing on `screen_id`, or a device id is unknown. PREZENT_ERR_IO: a device could not be opened (including
 * no permission). Starting again replaces a measurement in progress. */
PREZENT_ENGINE_API PrezentStatus prezent_render_start_av_sync_measurement(
    PrezentRenderer* renderer,
    const char* screen_id,
    const char* camera_unique_id,
    const char* microphone_unique_id,
    int32_t beats);

/* Stops capture and returns to IDLE. Safe to call in any state (NULL renderer: PREZENT_ERR_INVALID_ARG). */
PREZENT_ENGINE_API PrezentStatus prezent_render_cancel_av_sync_measurement(PrezentRenderer* renderer);

PREZENT_ENGINE_API PrezentStatus prezent_render_get_av_sync_measurement(
    const PrezentRenderer* renderer,
    PrezentAvSyncMeasurement* out_measurement);

/* Exports any built-in calibration test pattern (1..6, or 8 for the A/V Sync reference frame) as a lossless
 * RGBA PNG at `width`x`height` for USB sticks, LED wall processors (Novastar/Brompton), or switchers (ATEM). */
PREZENT_ENGINE_API PrezentStatus prezent_render_export_test_pattern_png(
    int32_t pattern,
    uint32_t width,
    uint32_t height,
    const char* label,
    const char* out_png_path);

#ifdef __cplusplus
}
#endif

#endif /* PREZENT_RENDER_C_H */
