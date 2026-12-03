#include "plugins/plugin_host.hpp"

#include "importers/common/path_utf8.hpp"

#include <cstring>
#include <utility>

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
    // The path is UTF-8; LoadLibraryA would read it in the ANSI code page and miss any plugin
    // under a non-ASCII folder (a user profile named in Cyrillic, CJK, ...).
    return reinterpret_cast<void*>(LoadLibraryW(importers::path_from_utf8(path).c_str()));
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

// No close_lib on purpose: a plugin image is NEVER unloaded (dlclose / FreeLibrary).
// Unmapping it right after shutdown() pulls code out from under any thread the plugin started
// and has not finished joining, leaves its atexit / thread-local destructors pointing at
// unmapped memory, and under AddressSanitizer leaves stale shadow for the unloaded image that
// surfaces later as a bogus global-buffer-overflow in whatever library is mapped at that address
// next. Unloading only ever happens when the engine is being destroyed (the process is about to
// exit), so keeping the image mapped costs nothing.

// Descriptor strings come from third-party code: never trust them to be terminated or short.
// The caps match the fixed-size fields of PrezentPluginSummary.
constexpr size_t kMaxIdLen = 63;
constexpr size_t kMaxNameLen = 127;
constexpr size_t kMaxVersionLen = 31;
constexpr size_t kMaxAuthorLen = 127;

// Returns false when the string is missing, empty or longer than `cap` bytes.
bool bounded_copy(const char* s, size_t cap, std::string& out) {
    if (!s) return false;
    const size_t len = strnlen(s, cap + 1);
    if (len == 0 || len > cap) return false;
    out.assign(s, len);
    return true;
}

std::string bounded_or(const char* s, size_t cap, const char* fallback) {
    if (!s) return fallback;
    return std::string(s, strnlen(s, cap));
}

} // namespace

PluginHost::~PluginHost() {
    unload_all();
}

bool PluginHost::load_plugin(const std::string& library_path, const PrezentPluginHostApi& host_api) {
    if (library_path.empty()) return false;
    // One load at a time, so the duplicate check below and the plugin's init are atomic. Not mu_:
    // init may call back into the host, and events must keep flowing while a plugin initialises.
    std::lock_guard<std::mutex> load_lock(load_mu_);
    // Opening an already-loaded image returns the same handle (also through a symlink or a
    // different spelling of the path), which is how a second load of the same library is detected.
    void* handle = open_lib(library_path);
    if (!handle) return false;

    auto describe_fn = reinterpret_cast<PrezentPluginDescribeFn>(lookup_sym(handle, "prezent_plugin_describe"));
    auto init_fn = reinterpret_cast<PrezentPluginInitFn>(lookup_sym(handle, "prezent_plugin_init"));
    auto event_fn = reinterpret_cast<PrezentPluginOnEventFn>(lookup_sym(handle, "prezent_plugin_on_event"));
    auto shutdown_fn = reinterpret_cast<PrezentPluginShutdownFn>(lookup_sym(handle, "prezent_plugin_shutdown"));
    if (!describe_fn || !init_fn) return false;

    HandleEntry entry;
    entry.dll_handle = handle;
    entry.on_event = event_fn;
    entry.shutdown = shutdown_fn;
    entry.info.path = library_path;
    try {
        const PrezentPluginDescriptor* desc = describe_fn();
        if (!desc || desc->api_version != PREZENT_PLUGIN_API_VERSION) return false;
        if (!bounded_copy(desc->id, kMaxIdLen, entry.info.id)) return false;
        if (!bounded_copy(desc->name, kMaxNameLen, entry.info.name)) return false;
        entry.info.version = bounded_or(desc->version, kMaxVersionLen, "1.0.0");
        entry.info.author = bounded_or(desc->author, kMaxAuthorLen, "");
    } catch (...) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mu_);
        if (unloading_) return false;
        // Loading a library twice would run init twice on one set of plugin globals and deliver
        // every event twice.
        for (const auto& p : plugins_) {
            if (p.dll_handle == handle || p.info.id == entry.info.id) return false;
        }
        // Plugins may keep the pointer and read the table from their own threads, so it is
        // written exactly once and stays immutable for the lifetime of this host.
        if (!host_api_set_) {
            host_api_ = host_api;
            host_api_set_ = true;
        }
    }
    int32_t init_rc = 1;
    try {
        init_rc = init_fn(&host_api_);
    } catch (...) {
        init_rc = 1;
    }
    if (init_rc != 0) return false;

    std::lock_guard<std::mutex> lock(mu_);
    if (unloading_) return false;
    plugins_.push_back(std::move(entry));
    return true;
}

void PluginHost::dispatch_event(const PrezentPluginEvent& event) {
    // Snapshot under the lock, call outside it: a plugin may re-enter the host (trigger_macro,
    // push_live_caption) and events arrive from both the UI thread and the MIDI thread.
    struct Target {
        void* dll_handle;
        PrezentPluginOnEventFn on_event;
    };
    std::vector<Target> targets;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (unloading_) return;
        targets.reserve(plugins_.size());
        for (auto& p : plugins_) {
            if (p.on_event && !p.info.disabled) {
                p.info.events_received += 1;
                targets.push_back(Target{p.dll_handle, p.on_event});
            }
        }
        if (targets.empty()) return;
        ++active_dispatches_;
    }
    struct DispatchGuard {
        std::mutex& mu;
        std::condition_variable& cv;
        size_t& active;
        ~DispatchGuard() {
            std::lock_guard<std::mutex> lock(mu);
            --active;
            if (active == 0) cv.notify_all();
        }
    } guard{mu_, dispatch_cv_, active_dispatches_};

    for (const auto& t : targets) {
        // A faulty third-party plugin must not take the live output down with it.
        try {
            t.on_event(&event);
        } catch (...) {
            // An exception that escaped a C ABI callback leaves the plugin in an unknown state:
            // stop sending it events for the rest of the session instead of failing on every slide.
            std::lock_guard<std::mutex> lock(mu_);
            for (auto& p : plugins_) {
                if (p.dll_handle == t.dll_handle) {
                    p.info.failures += 1;
                    p.info.disabled = true;
                }
            }
        }
    }
}

void PluginHost::unload_all() {
    std::lock_guard<std::mutex> load_lock(load_mu_);
    std::vector<HandleEntry> doomed;
    {
        std::unique_lock<std::mutex> lock(mu_);
        unloading_ = true;
        // Wait for any in-flight dispatch_event() calls to finish before invoking plugin shutdown().
        dispatch_cv_.wait(lock, [this] { return active_dispatches_ == 0; });
        doomed.swap(plugins_);
    }
    for (auto& p : doomed) {
        if (p.shutdown) {
            try {
                p.shutdown();
            } catch (...) {
            }
        }
        // The image stays mapped; see the note at the top of this file.
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        unloading_ = false;
    }
}

std::vector<LoadedPluginInfo> PluginHost::list_plugins() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<LoadedPluginInfo> out;
    out.reserve(plugins_.size());
    for (const auto& p : plugins_) out.push_back(p.info);
    return out;
}

int32_t PluginHost::plugin_count() const {
    std::lock_guard<std::mutex> lock(mu_);
    return static_cast<int32_t>(plugins_.size());
}

} // namespace prezent::plugins
