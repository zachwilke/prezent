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
