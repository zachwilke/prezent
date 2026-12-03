#pragma once

#include <cstdint>
#include <string>

namespace prezent::broadcast {

struct BroadcastRuntimeStatus {
    bool ndi_runtime_available = false;
    bool ndi_sender_active = false;
    std::string ndi_library_path;
    std::string ndi_source_name;

    bool decklink_runtime_available = false;
    bool decklink_key_fill_enabled = false;
    std::string decklink_library_path;
};

// Apache-2.0-safe runtime loader for Vizrt NDI (loads libndi.dylib / Processing.NDI.Lib.x64.dll via dlopen/LoadLibrary).
class NdiDynamicBridge {
public:
    NdiDynamicBridge() = default;
    ~NdiDynamicBridge();

    NdiDynamicBridge(const NdiDynamicBridge&) = delete;
    NdiDynamicBridge& operator=(const NdiDynamicBridge&) = delete;

    // Not thread-safe: the owner (ShowEngine) serialises every call under ndi_mu_, a mutex of
    // its own, because a send or a library load may block and must not hold the engine lock.
    bool probe(bool force = false);
    bool start_sender(const std::string& source_name);
    void stop_sender();
    bool send_rgba_frame(const uint8_t* rgba, uint32_t width, uint32_t height, int32_t fps_n = 60, int32_t fps_d = 1);
    bool send_audio_f32_interleaved(const float* interleaved, int32_t sample_rate, int32_t channels, int32_t num_samples);

    bool is_runtime_available() const { return loaded_; }
    bool is_sender_active() const { return sender_ != nullptr; }
    const std::string& library_path() const { return library_path_; }
    const std::string& source_name() const { return source_name_; }

private:
    struct Api; // NDIlib_* entry points resolved by name (ndi_dynamic.cpp)

    void* dll_handle_ = nullptr;
    Api* api_ = nullptr; // owned; set only when every entry point resolved and NDIlib_initialize() succeeded
    void* sender_ = nullptr;
    bool loaded_ = false;
    bool probed_ = false;
    std::string library_path_;
    std::string source_name_;
};

// Apache-2.0-safe runtime probe for Blackmagic Desktop Video / DeckLink SDI (with Hardware Key + Fill capability).
class DeckLinkDynamicBridge {
public:
    DeckLinkDynamicBridge() = default;
    ~DeckLinkDynamicBridge();

    DeckLinkDynamicBridge(const DeckLinkDynamicBridge&) = delete;
    DeckLinkDynamicBridge& operator=(const DeckLinkDynamicBridge&) = delete;

    bool probe();
    bool is_runtime_available() const { return loaded_; }
    const std::string& library_path() const { return library_path_; }

private:
    void* dll_handle_ = nullptr;
    bool loaded_ = false;
    std::string library_path_;
};

} // namespace prezent::broadcast
