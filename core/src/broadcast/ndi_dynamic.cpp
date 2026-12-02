#include "broadcast/ndi_dynamic.hpp"

#include <cstdlib>
#include <vector>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
#else
  #include <dlfcn.h>
#endif

namespace prezent::broadcast {

namespace {

// Minimal binary-compatible subset of the NDI v5 C ABI function table (MIT-compatible header layout)
struct NdiSendCreateV2 {
    const char* p_ndi_name;
    const char* p_groups;
    bool clock_video;
    bool clock_audio;
};

struct NdiVideoFrameV2 {
    int32_t xres;
    int32_t yres;
    uint32_t FourCC; // 'RGBA' = 0x41424752
    int32_t frame_rate_N;
    int32_t frame_rate_D;
    float picture_aspect_ratio;
    int32_t frame_format_type;
    int64_t timecode;
    uint8_t* p_data;
    int32_t line_stride_in_bytes;
    const char* p_metadata;
    int64_t timestamp;
};

struct NdiV5TablePrefix {
    bool (*initialize)(void);
    void (*destroy)(void);
    void* reserved_find[7];
    void* (*send_create)(const NdiSendCreateV2*);
    void (*send_destroy)(void*);
    void (*send_send_video_v2)(void*, const NdiVideoFrameV2*);
};

void* try_open_lib(const char* path) {
    if (!path || path[0] == '\0') return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA(path));
#else
    return dlopen(path, RTLD_LAZY | RTLD_LOCAL);
#endif
}

void* lookup_sym(void* lib, const char* name) {
    if (!lib) return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(lib), name));
#else
    return dlsym(lib, name);
#endif
}

void close_lib(void* lib) {
    if (!lib) return;
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(lib));
#else
    dlclose(lib);
#endif
}

} // namespace

NdiDynamicBridge::~NdiDynamicBridge() {
    stop_sender();
    if (ndi_vtable_) {
        auto* vt = static_cast<const NdiV5TablePrefix*>(ndi_vtable_);
        if (vt->destroy) vt->destroy();
        ndi_vtable_ = nullptr;
    }
    if (dll_handle_) {
        close_lib(dll_handle_);
        dll_handle_ = nullptr;
    }
}

bool NdiDynamicBridge::probe(bool force) {
    if (loaded_) return true;
    if (probed_ && !force) return false;
    probed_ = true;

    std::vector<std::string> candidates;
#ifdef _WIN32
    if (const char* v6 = std::getenv("NDI_RUNTIME_DIR_V6")) candidates.push_back(std::string(v6) + "\\Processing.NDI.Lib.x64.dll");
    if (const char* v5 = std::getenv("NDI_RUNTIME_DIR_V5")) candidates.push_back(std::string(v5) + "\\Processing.NDI.Lib.x64.dll");
    candidates.push_back("Processing.NDI.Lib.x64.dll");
#elif defined(__APPLE__)
    candidates.push_back("/Library/NDI SDK for Apple/lib/macOS/libndi.dylib");
    candidates.push_back("/usr/local/lib/libndi.dylib");
    candidates.push_back("libndi.dylib");
#else
    candidates.push_back("libndi.so.6");
    candidates.push_back("libndi.so.5");
    candidates.push_back("libndi.so");
#endif

    for (const auto& c : candidates) {
        void* h = try_open_lib(c.c_str());
        if (!h) continue;
        using LoadFn = const NdiV5TablePrefix* (*)(void);
        auto fn = reinterpret_cast<LoadFn>(lookup_sym(h, "NDIlib_v5_load"));
        if (!fn) fn = reinterpret_cast<LoadFn>(lookup_sym(h, "NDIlib_v4_load"));
        if (fn) {
            const NdiV5TablePrefix* vt = fn();
            if (vt && vt->initialize && vt->initialize()) {
                dll_handle_ = h;
                ndi_vtable_ = vt;
                library_path_ = c;
                loaded_ = true;
                return true;
            }
        }
        close_lib(h);
    }
    return false;
}

bool NdiDynamicBridge::start_sender(const std::string& source_name) {
    if (!loaded_ && !probe()) return false;
    stop_sender();
    auto* vt = static_cast<const NdiV5TablePrefix*>(ndi_vtable_);
    if (!vt || !vt->send_create) return false;

    source_name_ = source_name.empty() ? "Prezent Output" : source_name;
    NdiSendCreateV2 cfg{};
    cfg.p_ndi_name = source_name_.c_str();
    cfg.p_groups = nullptr;
    cfg.clock_video = false;
    cfg.clock_audio = false;
    sender_ = vt->send_create(&cfg);
    return sender_ != nullptr;
}

void NdiDynamicBridge::stop_sender() {
    if (sender_ && ndi_vtable_) {
        auto* vt = static_cast<const NdiV5TablePrefix*>(ndi_vtable_);
        if (vt->send_destroy) vt->send_destroy(sender_);
        sender_ = nullptr;
    }
}

bool NdiDynamicBridge::send_rgba_frame(const uint8_t* rgba, uint32_t width, uint32_t height, int32_t fps_n, int32_t fps_d) {
    if (!sender_ || !ndi_vtable_ || !rgba || width == 0 || height == 0) return false;
    auto* vt = static_cast<const NdiV5TablePrefix*>(ndi_vtable_);
    if (!vt->send_send_video_v2) return false;

    NdiVideoFrameV2 frame{};
    frame.xres = static_cast<int32_t>(width);
    frame.yres = static_cast<int32_t>(height);
    frame.FourCC = 0x41424752u; // 'RGBA' (preserves full 8-bit alpha channel for lower-thirds!)
    frame.frame_rate_N = fps_n;
    frame.frame_rate_D = fps_d;
    frame.picture_aspect_ratio = static_cast<float>(width) / static_cast<float>(height);
    frame.frame_format_type = 1; // Progressive
    frame.p_data = const_cast<uint8_t*>(rgba);
    frame.line_stride_in_bytes = static_cast<int32_t>(width * 4);
    vt->send_send_video_v2(sender_, &frame);
    return true;
}

DeckLinkDynamicBridge::~DeckLinkDynamicBridge() {
    if (dll_handle_) {
        close_lib(dll_handle_);
        dll_handle_ = nullptr;
    }
}

bool DeckLinkDynamicBridge::probe() {
    if (loaded_) return true;
#ifdef _WIN32
    static constexpr const char* kPaths[] = { "DeckLinkAPI64.dll", "DeckLinkAPI.dll" };
#elif defined(__APPLE__)
    static constexpr const char* kPaths[] = {
        "/Library/Frameworks/DeckLinkAPI.framework/DeckLinkAPI",
        "/Library/Application Support/Blackmagic Design/Blackmagic DeckLink/DeckLinkAPI.framework/DeckLinkAPI"
    };
#else
    static constexpr const char* kPaths[] = { "libDeckLinkAPI.so" };
#endif
    for (const char* p : kPaths) {
        void* h = try_open_lib(p);
        if (h) {
            dll_handle_ = h;
            library_path_ = p;
            loaded_ = true;
            return true;
        }
    }
    return false;
}

} // namespace prezent::broadcast
