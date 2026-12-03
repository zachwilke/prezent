#pragma once

#include "prezent/prezent_plugin_sdk.h"

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace prezent::plugins {

struct LoadedPluginInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string path;
    uint32_t events_received = 0;
    uint32_t failures = 0;  // exceptions that escaped prezent_plugin_on_event
    bool disabled = false;  // set after a failure: the plugin stays listed but gets no more events
};

class PluginHost {
public:
    PluginHost() = default;
    ~PluginHost();

    PluginHost(const PluginHost&) = delete;
    PluginHost& operator=(const PluginHost&) = delete;

    // Fails (false) for a missing/invalid library, a bad descriptor, a non-zero or throwing init,
    // and for a library or plugin id that is already loaded.
    bool load_plugin(const std::string& library_path, const PrezentPluginHostApi& host_api);
    void dispatch_event(const PrezentPluginEvent& event);
    // Calls every plugin's shutdown hook and forgets it. The library itself is never unmapped.
    void unload_all();

    std::vector<LoadedPluginInfo> list_plugins() const;
    int32_t plugin_count() const;

private:
    struct HandleEntry {
        void* dll_handle = nullptr;
        PrezentPluginOnEventFn on_event = nullptr;
        PrezentPluginShutdownFn shutdown = nullptr;
        LoadedPluginInfo info;
    };
    std::mutex load_mu_; // serialises load_plugin and unload_all; never held while dispatching events
    mutable std::mutex mu_;
    std::condition_variable dispatch_cv_;
    size_t active_dispatches_ = 0;
    bool unloading_ = false;
    std::vector<HandleEntry> plugins_;
    PrezentPluginHostApi host_api_{};
    bool host_api_set_ = false;
};

} // namespace prezent::plugins
