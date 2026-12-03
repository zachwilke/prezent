#include "prezent/prezent_plugin_sdk.h"

#include <atomic>
#include <string>

namespace {

// on_event is called from the UI thread and the MIDI thread, possibly at the same time.
// g_host is written only in init (before any event) and is read-only afterwards.
PrezentPluginHostApi g_host{};
std::atomic<bool> g_initialized{false};

const PrezentPluginDescriptor kDescriptor = {
    PREZENT_PLUGIN_API_VERSION,
    "org.prezent.sample.caption_echo",
    "Prezent Sample Caption Echo Plugin",
    "1.0.0",
    "Prezent Open Source Contributors",
    "Reference Apache-2.0 C ABI plugin demonstrating live slide event hooks and host callbacks."
};

} // namespace

extern "C" {

PREZENT_PLUGIN_EXPORT const PrezentPluginDescriptor* prezent_plugin_describe(void) {
    return &kDescriptor;
}

PREZENT_PLUGIN_EXPORT int32_t prezent_plugin_init(const PrezentPluginHostApi* host) {
    if (!host || host->api_version != PREZENT_PLUGIN_API_VERSION) return -1;
    g_host = *host;
    g_initialized = true;
    if (g_host.log_info) {
        g_host.log_info(g_host.host_context, kDescriptor.id, "Sample C ABI plugin initialized.");
    }
    return 0;
}

PREZENT_PLUGIN_EXPORT void prezent_plugin_on_event(const PrezentPluginEvent* event) {
    if (!g_initialized || !event) return;
    // No exception may cross the C ABI: a plugin that throws is disabled by the host.
    try {
        if (event->kind == PREZENT_PLUGIN_EVENT_SLIDE_CHANGED && event->primary_text && g_host.push_live_caption) {
            std::string first_line(event->primary_text);
            const size_t nl = first_line.find('\n');
            if (nl != std::string::npos) first_line.resize(nl);
            std::string echoed = "[Plugin] " + first_line;
            g_host.push_live_caption(g_host.host_context, echoed.c_str(), 1);
        }
    } catch (...) {
    }
}

PREZENT_PLUGIN_EXPORT void prezent_plugin_shutdown(void) {
    // The host API must not be used after this returns. The library stays loaded, so an event
    // still in flight on another thread keeps running valid code and sees g_host unchanged.
    g_initialized = false;
}

} // extern "C"
