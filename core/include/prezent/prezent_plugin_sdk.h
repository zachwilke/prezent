#ifndef PREZENT_PLUGIN_SDK_H
#define PREZENT_PLUGIN_SDK_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
  #define PREZENT_PLUGIN_EXPORT __declspec(dllexport)
#else
  #define PREZENT_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define PREZENT_PLUGIN_API_VERSION 1

/*
 * CONTRACT (read this before writing a plugin; docs/PLUGIN_SDK.md has the long form)
 *
 * Lifetime
 *   - The PrezentPluginHostApi pointer passed to prezent_plugin_init, and the table it points
 *     to, stay valid and unchanged from that call until prezent_plugin_shutdown returns. Keep
 *     the pointer or copy the struct, whichever you prefer. Do not use either after shutdown.
 *   - The plugin library is NEVER unloaded (no dlclose / FreeLibrary), not even after shutdown
 *     or a failed init. Its code and globals live until the process exits, so init may be called
 *     again later in the same process after a shutdown.
 *   - PrezentPluginEvent and every string in it are valid only for the duration of the
 *     prezent_plugin_on_event call. Copy what you need.
 *
 * Threads
 *   - prezent_plugin_on_event is called from the UI thread AND from the MIDI input thread,
 *     possibly at the same time. It must be thread-safe.
 *   - It runs synchronously on the path that puts a slide on screen: return quickly and hand
 *     slow work (network, disk) to a thread of your own.
 *   - The host API functions may be called from any thread, including threads the plugin owns.
 *     Stop and join those threads in prezent_plugin_shutdown.
 *
 * Re-entrancy
 *   - The host holds none of its locks while calling the plugin, so calling the host API from
 *     init, on_event or shutdown is allowed.
 *   - A host API call can trigger further events (trigger_macro may change the slide), which are
 *     delivered re-entrantly on the same thread before the host call returns. Do not hold a
 *     non-recursive lock of your own across a host API call.
 *
 * Errors
 *   - No C++ exception (or any other non-local exit) may leave a plugin function. The host
 *     catches what it can as a last resort, but a plugin whose on_event throws is DISABLED for
 *     the rest of the session and receives no further events.
 *   - A non-zero return from prezent_plugin_init rejects the plugin; shutdown is not called and
 *     the host API must not be used afterwards.
 *
 * Descriptor
 *   - id and name are required, NUL-terminated and at most 63 / 127 bytes; version and author are
 *     optional and truncated to 31 / 127 bytes. The descriptor must stay valid forever (make it
 *     static). A library or plugin id that is already loaded is rejected.
 */

typedef enum PrezentPluginEventKind {
    PREZENT_PLUGIN_EVENT_ENGINE_READY = 1,
    PREZENT_PLUGIN_EVENT_SLIDE_CHANGED = 2,
    PREZENT_PLUGIN_EVENT_LOOK_CHANGED = 3,
    PREZENT_PLUGIN_EVENT_CAPTION_UPDATED = 4
} PrezentPluginEventKind;

typedef struct PrezentPluginDescriptor {
    uint32_t api_version;
    const char* id;
    const char* name;
    const char* version;
    const char* author;
    const char* description;
} PrezentPluginDescriptor;

typedef struct PrezentPluginEvent {
    PrezentPluginEventKind kind;
    const char* primary_text;
    const char* secondary_text;
    int32_t numeric_value;
} PrezentPluginEvent;

typedef struct PrezentPluginHostApi {
    uint32_t api_version;
    void* host_context;

    void (*log_info)(void* host_context, const char* plugin_id, const char* message);
    int32_t (*trigger_macro)(void* host_context, const char* macro_id);
    int32_t (*push_live_caption)(void* host_context, const char* caption_text, uint8_t is_final);
} PrezentPluginHostApi;

/* Required symbol exports for every Prezent native C ABI plugin (.dylib / .dll / .so) */
typedef const PrezentPluginDescriptor* (*PrezentPluginDescribeFn)(void);
typedef int32_t (*PrezentPluginInitFn)(const PrezentPluginHostApi* host);
typedef void (*PrezentPluginOnEventFn)(const PrezentPluginEvent* event);
typedef void (*PrezentPluginShutdownFn)(void);

#ifdef __cplusplus
}
#endif

#endif /* PREZENT_PLUGIN_SDK_H */
