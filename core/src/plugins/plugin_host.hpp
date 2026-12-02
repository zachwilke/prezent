#pragma once

#include "prezent/prezent_plugin_sdk.h"

#include <cstdint>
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
};

class PluginHost {
public:
    PluginHost() = default;
    ~PluginHost();

    PluginHost(const PluginHost&) = delete;
    PluginHost& operator=(const PluginHost&) = delete;

    bool load_plugin(const std::string& library_path, const PrezentPluginHostApi& host_api);
    void dispatch_event(const PrezentPluginEvent& event);
    void unload_all();

    std::vector<LoadedPluginInfo> list_plugins() const;
    int32_t plugin_count() const { return static_cast<int32_t>(plugins_.size()); }

private:
    struct HandleEntry {
        void* dll_handle = nullptr;
        PrezentPluginOnEventFn on_event = nullptr;
        PrezentPluginShutdownFn shutdown = nullptr;
        LoadedPluginInfo info;
    };
    std::vector<HandleEntry> plugins_;
};

} // namespace prezent::plugins
