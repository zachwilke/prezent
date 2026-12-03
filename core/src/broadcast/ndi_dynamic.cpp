#include "broadcast/ndi_dynamic.hpp"

#include <cstddef>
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

// Mirrors of the two structs this bridge passes to the NDI runtime, field for field as declared
// in the public NDI SDK headers (Processing.NDI.Send.h / Processing.NDI.structs.h).

// NDIlib_send_create_t
struct NdiSendCreate {
    const char* p_ndi_name; // source name, NUL-terminated UTF-8
    const char* p_groups;   // NULL = default groups
    bool clock_video;       // true makes send_send_video_v2 block to pace frames; we never want that
    bool clock_audio;
};

// NDIlib_video_frame_v2_t
struct NdiVideoFrameV2 {
    int32_t xres;
    int32_t yres;
    uint32_t FourCC;               // NDIlib_FourCC_video_type_e (an int-sized enum)
    int32_t frame_rate_N;
    int32_t frame_rate_D;
    float picture_aspect_ratio;    // 0 = square pixels
    int32_t frame_format_type;     // NDIlib_frame_format_type_e: 1 = progressive
    int64_t timecode;              // 100 ns units, or NDIlib_send_timecode_synthesize
    uint8_t* p_data;
    int32_t line_stride_in_bytes;  // union with data_size_in_bytes
    const char* p_metadata;        // NULL = none
    int64_t timestamp;             // filled in by the receiver; ignored when sending
};

// NDIlib_audio_frame_v3_t (planar 32-bit float PCM)
struct NdiAudioFrameV3 {
    int32_t sample_rate;
    int32_t no_channels;
    int32_t no_samples;
    int64_t timecode;
    uint32_t FourCC;               // NDIlib_FourCC_audio_type_FLTP = 'FLTp'
    uint8_t* p_data;
    int32_t channel_stride_in_bytes;
    const char* p_metadata;
    int64_t timestamp;
};

constexpr uint32_t kNdiFourccRgba = 0x41424752u;       // NDI_LIB_FOURCC('R','G','B','A')
constexpr uint32_t kNdiFourccFltp = 0x70544C46u;       // NDI_LIB_FOURCC('F','L','T','p')
constexpr int32_t kNdiFrameFormatProgressive = 1;      // NDIlib_frame_format_type_progressive
constexpr int64_t kNdiSendTimecodeSynthesize = INT64_MAX; // NDIlib_send_timecode_synthesize

// Every platform NDI ships for is LP64 / LLP64 with these exact layouts.
static_assert(sizeof(void*) != 8 || sizeof(NdiSendCreate) == 24, "NDIlib_send_create_t layout");
static_assert(sizeof(void*) != 8 || offsetof(NdiSendCreate, clock_video) == 16, "NDIlib_send_create_t layout");
static_assert(sizeof(void*) != 8 || sizeof(NdiVideoFrameV2) == 72, "NDIlib_video_frame_v2_t layout");
static_assert(offsetof(NdiVideoFrameV2, FourCC) == 8, "NDIlib_video_frame_v2_t layout");
static_assert(offsetof(NdiVideoFrameV2, picture_aspect_ratio) == 20, "NDIlib_video_frame_v2_t layout");
static_assert(offsetof(NdiVideoFrameV2, timecode) == 32, "NDIlib_video_frame_v2_t layout");
static_assert(sizeof(void*) != 8 || offsetof(NdiVideoFrameV2, p_data) == 40, "NDIlib_video_frame_v2_t layout");
static_assert(sizeof(void*) != 8 || offsetof(NdiVideoFrameV2, line_stride_in_bytes) == 48, "NDIlib_video_frame_v2_t layout");
static_assert(sizeof(void*) != 8 || offsetof(NdiVideoFrameV2, p_metadata) == 56, "NDIlib_video_frame_v2_t layout");
static_assert(sizeof(void*) != 8 || offsetof(NdiVideoFrameV2, timestamp) == 64, "NDIlib_video_frame_v2_t layout");
static_assert(sizeof(void*) != 8 || sizeof(NdiAudioFrameV3) == 64, "NDIlib_audio_frame_v3_t layout");
static_assert(sizeof(void*) != 8 || offsetof(NdiAudioFrameV3, p_data) == 32, "NDIlib_audio_frame_v3_t layout");
static_assert(sizeof(void*) != 8 || offsetof(NdiAudioFrameV3, channel_stride_in_bytes) == 40, "NDIlib_audio_frame_v3_t layout");

constexpr uint32_t kMaxFrameDim = 16384; // keeps xres / yres / stride comfortably inside int32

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

// The documented exported C entry points, resolved one by one by name. The NDIlib_v5_load()
// function table is deliberately not used: reaching these through hand-counted slot offsets
// calls the wrong function (with our stack struct as its argument) if the count is off by one.
struct NdiDynamicBridge::Api {
    bool (*initialize)(void) = nullptr;                              // NDIlib_initialize
    void (*destroy)(void) = nullptr;                                 // NDIlib_destroy
    void* (*send_create)(const NdiSendCreate*) = nullptr;            // NDIlib_send_create
    void (*send_destroy)(void*) = nullptr;                           // NDIlib_send_destroy
    void (*send_send_video_v2)(void*, const NdiVideoFrameV2*) = nullptr; // NDIlib_send_send_video_v2
    void (*send_send_audio_v3)(void*, const NdiAudioFrameV3*) = nullptr; // optional: NDIlib_send_send_audio_v3
};

NdiDynamicBridge::~NdiDynamicBridge() {
    stop_sender();
    if (api_) {
        api_->destroy();
        delete api_;
        api_ = nullptr;
    }
    // The runtime stays loaded: its worker threads may still be winding down after
    // NDIlib_destroy, and unmapping the library under them would crash at engine teardown.
    dll_handle_ = nullptr;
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
        Api api;
        api.initialize = reinterpret_cast<decltype(api.initialize)>(lookup_sym(h, "NDIlib_initialize"));
        api.destroy = reinterpret_cast<decltype(api.destroy)>(lookup_sym(h, "NDIlib_destroy"));
        api.send_create = reinterpret_cast<decltype(api.send_create)>(lookup_sym(h, "NDIlib_send_create"));
        api.send_destroy = reinterpret_cast<decltype(api.send_destroy)>(lookup_sym(h, "NDIlib_send_destroy"));
        api.send_send_video_v2 = reinterpret_cast<decltype(api.send_send_video_v2)>(lookup_sym(h, "NDIlib_send_send_video_v2"));
        api.send_send_audio_v3 = reinterpret_cast<decltype(api.send_send_audio_v3)>(lookup_sym(h, "NDIlib_send_send_audio_v3"));
        // All or nothing: a library missing any entry point is not a usable NDI runtime, and
        // nothing in it is called. NDIlib_initialize itself returns false on an unsupported CPU.
        if (api.initialize && api.destroy && api.send_create && api.send_destroy && api.send_send_video_v2 &&
            api.initialize()) {
            dll_handle_ = h;
            api_ = new Api(api);
            library_path_ = c;
            loaded_ = true;
            return true;
        }
        close_lib(h); // nothing was started in it
    }
    return false;
}

bool NdiDynamicBridge::start_sender(const std::string& source_name) {
    if (!loaded_ && !probe()) return false;
    stop_sender();
    if (!api_) return false;

    source_name_ = source_name.empty() ? "Prezent Output" : source_name;
    NdiSendCreate cfg{};
    cfg.p_ndi_name = source_name_.c_str();
    cfg.p_groups = nullptr;
    cfg.clock_video = false;
    cfg.clock_audio = false;
    sender_ = api_->send_create(&cfg);
    return sender_ != nullptr;
}

void NdiDynamicBridge::stop_sender() {
    if (sender_ && api_) api_->send_destroy(sender_);
    sender_ = nullptr;
}

bool NdiDynamicBridge::send_rgba_frame(const uint8_t* rgba, uint32_t width, uint32_t height, int32_t fps_n, int32_t fps_d) {
    if (!sender_ || !api_ || !rgba || width == 0 || height == 0) return false;
    if (width > kMaxFrameDim || height > kMaxFrameDim) return false;
    if (fps_n <= 0 || fps_d <= 0) {
        fps_n = 60;
        fps_d = 1;
    }

    NdiVideoFrameV2 frame{};
    frame.xres = static_cast<int32_t>(width);
    frame.yres = static_cast<int32_t>(height);
    frame.FourCC = kNdiFourccRgba; // preserves the full 8-bit alpha channel for lower-thirds
    frame.frame_rate_N = fps_n;
    frame.frame_rate_D = fps_d;
    frame.picture_aspect_ratio = static_cast<float>(width) / static_cast<float>(height);
    frame.frame_format_type = kNdiFrameFormatProgressive;
    // A constant 0 would stamp every frame with the same timecode; let the runtime generate it.
    frame.timecode = kNdiSendTimecodeSynthesize;
    frame.p_data = const_cast<uint8_t*>(rgba);
    frame.line_stride_in_bytes = static_cast<int32_t>(width * 4);
    api_->send_send_video_v2(sender_, &frame);
    return true;
}

bool NdiDynamicBridge::send_audio_f32_interleaved(
    const float* interleaved,
    int32_t sample_rate,
    int32_t channels,
    int32_t num_samples) {
    if (!sender_ || !api_ || !api_->send_send_audio_v3 || !interleaved) return false;
    if (sample_rate < 8000 || sample_rate > 192000 || channels <= 0 || channels > 16 || num_samples <= 0 || num_samples > 65536) {
        return false;
    }
    std::vector<float> planar(static_cast<size_t>(channels) * static_cast<size_t>(num_samples));
    for (int32_t ch = 0; ch < channels; ++ch) {
        float* dst = planar.data() + static_cast<size_t>(ch) * static_cast<size_t>(num_samples);
        for (int32_t i = 0; i < num_samples; ++i) {
            dst[i] = interleaved[static_cast<size_t>(i) * static_cast<size_t>(channels) + static_cast<size_t>(ch)];
        }
    }
    NdiAudioFrameV3 af{};
    af.sample_rate = sample_rate;
    af.no_channels = channels;
    af.no_samples = num_samples;
    af.timecode = kNdiSendTimecodeSynthesize;
    af.FourCC = kNdiFourccFltp;
    af.p_data = reinterpret_cast<uint8_t*>(planar.data());
    af.channel_stride_in_bytes = num_samples * static_cast<int32_t>(sizeof(float));
    af.p_metadata = nullptr;
    af.timestamp = 0;
    api_->send_send_audio_v3(sender_, &af);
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
