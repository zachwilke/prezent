#include "plugins/plugin_host.hpp"

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
#else
  #include <dlfcn.h>
#endif

namespace prezent::plugins {

namespace {

void* open_lib(const std::string& path) {
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA(path.c_str()));
#else
    return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void* lookup_sym(void* handle, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}

void close_lib(void* handle) {
    if (!handle) return;
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

} // namespace

PluginHost::~PluginHost() {
    unload_all();
}

bool PluginHost::load_plugin(const std::string& library_path, const PrezentPluginHostApi& host_api) {
    if (library_path.empty()) return false;
    void* handle = open_lib(library_path);
    if (!handle) return false;

    auto describe_fn = reinterpret_cast<PrezentPluginDescribeFn>(lookup_sym(handle, "prezent_plugin_describe"));
    auto init_fn = reinterpret_cast<PrezentPluginInitFn>(lookup_sym(handle, "prezent_plugin_init"));
    auto event_fn = reinterpret_cast<PrezentPluginOnEventFn>(lookup_sym(handle, "prezent_plugin_on_event"));
    auto shutdown_fn = reinterpret_cast<PrezentPluginShutdownFn>(lookup_sym(handle, "prezent_plugin_shutdown"));

    if (!describe_fn || !init_fn) {
        close_lib(handle);
        return false;
    }

    const PrezentPluginDescriptor* desc = describe_fn();
    if (!desc || desc->api_version != PREZENT_PLUGIN_API_VERSION || !desc->id || !desc->name) {
        close_lib(handle);
        return false;
    }

    if (init_fn(&host_api) != 0) {
        close_lib(handle);
        return false;
    }

    HandleEntry entry;
    entry.dll_handle = handle;
    entry.on_event = event_fn;
    entry.shutdown = shutdown_fn;
    entry.info.id = desc->id;
    entry.info.name = desc->name;
    entry.info.version = desc->version ? desc->version : "1.0.0";
    entry.info.author = desc->author ? desc->author : "";
    entry.info.path = library_path;
    plugins_.push_back(std::move(entry));
    return true;
}

void PluginHost::dispatch_event(const PrezentPluginEvent& event) {
    for (auto& p : plugins_) {
        if (p.on_event) {
            p.info.events_received += 1;
            p.on_event(&event);
        }
    }
}

void PluginHost::unload_all() {
    for (auto& p : plugins_) {
        if (p.shutdown) p.shutdown();
        close_lib(p.dll_handle);
    }
    plugins_.clear();
}

std::vector<LoadedPluginInfo> PluginHost::list_plugins() const {
    std::vector<LoadedPluginInfo> out;
    out.reserve(plugins_.size());
    for (const auto& p : plugins_) out.push_back(p.info);
    return out;
}

} // namespace prezent::plugins
