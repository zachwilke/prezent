// NOT an example. Deliberately misbehaving plugin used only by core/tests/test_bridges.cpp to
// prove the host survives one. What it does wrong is chosen at run time:
//   PREZENT_TEST_PLUGIN_MODE = long_id | null_name | bad_version   -> invalid descriptor
//                              init_fail | init_throw              -> init rejects / throws
//                              shutdown_throw                      -> shutdown throws
//   an event whose primary_text is "throw"                         -> on_event throws
#include "prezent/prezent_plugin_sdk.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

std::atomic<int32_t> g_events{0};
std::atomic<int32_t> g_inits{0};
std::atomic<int32_t> g_shutdowns{0};

bool mode_is(const char* mode) {
    const char* m = std::getenv("PREZENT_TEST_PLUGIN_MODE");
    return m && std::strcmp(m, mode) == 0;
}

const std::string kLongId(200, 'x');

} // namespace

extern "C" {

PREZENT_PLUGIN_EXPORT const PrezentPluginDescriptor* prezent_plugin_describe(void) {
    static PrezentPluginDescriptor desc;
    desc = {PREZENT_PLUGIN_API_VERSION, "org.prezent.test.faulty", "Faulty Test Plugin", "0.0.1", "tests", ""};
    if (mode_is("long_id")) desc.id = kLongId.c_str();
    if (mode_is("null_name")) desc.name = nullptr;
    if (mode_is("bad_version")) desc.api_version = 99;
    return &desc;
}

PREZENT_PLUGIN_EXPORT int32_t prezent_plugin_init(const PrezentPluginHostApi*) {
    if (mode_is("init_throw")) throw std::runtime_error("init failed");
    if (mode_is("init_fail")) return 1;
    ++g_inits;
    return 0;
}

PREZENT_PLUGIN_EXPORT void prezent_plugin_on_event(const PrezentPluginEvent* event) {
    ++g_events;
    if (event && event->primary_text && std::strcmp(event->primary_text, "throw") == 0) {
        throw std::runtime_error("plugin bug");
    }
}

PREZENT_PLUGIN_EXPORT void prezent_plugin_shutdown(void) {
    ++g_shutdowns;
    if (mode_is("shutdown_throw")) throw std::runtime_error("shutdown failed");
}

// Counters the test reads back through dlsym / GetProcAddress.
PREZENT_PLUGIN_EXPORT int32_t prezent_test_plugin_events(void) { return g_events.load(); }
PREZENT_PLUGIN_EXPORT int32_t prezent_test_plugin_inits(void) { return g_inits.load(); }
PREZENT_PLUGIN_EXPORT int32_t prezent_test_plugin_shutdowns(void) { return g_shutdowns.load(); }

} // extern "C"
