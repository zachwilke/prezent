#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace prezent::broadcast {

enum class DeckLinkKeyingMode : uint8_t {
    None = 0,               // Standard Single-Link SDI Program output
    ExternalKeyAndFill = 1, // Dual-Link SDI Fill (Out 1) + Alpha Key (Out 2) for ATEM / Carbonite
    InternalHardwareKey = 2 // Hardware Internal Downstream Keyer over SDI In -> SDI Out
};

enum class DeckLinkPixelFormat : uint8_t {
    Bgra8 = 0,              // 8-bit BGRA (supports Alpha Keying)
    Yuv10BitV210 = 1,       // 10-bit 4:2:2 YUV (v210 broadcast master)
    Rgb10BitR210 = 2        // 10-bit 4:4:4 RGB (r210 HDR / wide gamut)
};

struct DeckLinkDeviceInfo {
    int32_t device_index = 0;
    std::string model_name;
    std::string display_name;
    bool supports_output = false;
    bool supports_input = false;
    bool supports_external_keying = false;
    bool supports_internal_keying = false;
    bool is_active_output = false;
};

struct DeckLinkOutputConfig {
    bool enabled = false;
    int32_t output_device_index = 0;
    int32_t input_device_index = -1;
    std::string video_mode = "1080p59.94"; // 1080p23.98 / 29.97 / 30 / 59.94 / 60 / 1080i59.94 / 2160p30 / 2160p59.94 / 2160p60
    DeckLinkPixelFormat pixel_format = DeckLinkPixelFormat::Bgra8;
    DeckLinkKeyingMode keying_mode = DeckLinkKeyingMode::ExternalKeyAndFill;
    uint8_t key_level = 255;               // 0..255 hardware keyer opacity
    bool premultiplied_alpha = true;
    bool reference_sync_enabled = true;    // Genlock / Tri-Level Sync
};

struct AtemSwitcherConfig {
    bool enabled = false;
    std::string ip_address = "192.168.10.240";
    uint16_t port = 9910;
    int32_t last_program_input = 1;
    int32_t last_preview_input = 2;
    bool dsk1_on_air = false;
    bool dsk2_on_air = false;
    uint64_t commands_sent = 0;
    std::string last_status = "Idle";
    bool connected = false;
    uint16_t session_id = 0;
};

// Production Blackmagic Design DeckLink / UltraStudio / ATEM Integration Engine
class DeckLinkEngine {
public:
    DeckLinkEngine() = default;
    ~DeckLinkEngine();

    DeckLinkEngine(const DeckLinkEngine&) = delete;
    DeckLinkEngine& operator=(const DeckLinkEngine&) = delete;

    // Runtime dynamic probe of Blackmagic Desktop Video (cached unless force=true to avoid per-frame dlopen!)
    // Devices are enumerated once; while none is attached the list is refreshed at most every 10 s.
    // force=true re-enumerates immediately (e.g. when the operator opens the device picker).
    bool probe(bool force = false);
    bool is_runtime_available() const;
    std::string library_path() const;

    // Enumerate connected DeckLink / UltraStudio devices
    std::vector<DeckLinkDeviceInfo> list_devices() const;

    // Configure SDI Output, Key & Fill Alpha Keyer, Pixel Format & Genlock
    DeckLinkOutputConfig config() const;
    bool set_config(const DeckLinkOutputConfig& cfg);

    // Pure pixel-accurate Dual-Link External Key & Fill Alpha Splitter (for ATEM / broadcast switchers)
    // Input: RGBA8 or BGRA8 (width * height * 4 bytes)
    // Output: Fill buffer (opaque RGB) + Luminance Key buffer (R=G=B=Alpha, A=255)
    static bool split_alpha_to_fill_and_key(
        const uint8_t* rgba_or_bgra,
        uint32_t width,
        uint32_t height,
        bool premultiplied_alpha,
        std::vector<uint8_t>& out_fill,
        std::vector<uint8_t>& out_key);

    // Submit a composited frame from GPU output to active DeckLink SDI output (and Key+Fill splitter)
    bool submit_rgba_frame(const uint8_t* rgba, uint32_t width, uint32_t height);
    uint64_t frames_submitted() const;

    // Blackmagic ATEM Switcher Control (Port 9910 UDP 3-way handshake + Cut, Auto, Program, Preview, DSK1, DSK2)
    AtemSwitcherConfig atem_config() const;
    bool set_atem_config(const AtemSwitcherConfig& cfg);
    bool connect_atem();
    void disconnect_atem();
    bool send_atem_command(const std::string& command_kind, int32_t param = 0);

private:
    void enumerate_devices_locked();
    void close_atem_socket_locked();
    bool handshake_atem_locked();
    void drain_atem_replies_locked(int timeout_ms);
    void release_decklink_output_locked();
    void sync_decklink_output_locked();

    mutable std::mutex mu_;
    void* dll_handle_ = nullptr;
    bool loaded_ = false;
    bool probed_ = false;
    bool enumerated_ = false;
    std::chrono::steady_clock::time_point last_enumeration_{};
    std::string library_path_;
    std::vector<DeckLinkDeviceInfo> devices_;
    DeckLinkOutputConfig config_{};
    AtemSwitcherConfig atem_{};
    intptr_t atem_sock_ = -1;
    uint16_t atem_local_pkt_id_ = 1;
    void* active_dl_device_ = nullptr;
    void* active_dl_output_ = nullptr;
    void* active_dl_keyer_ = nullptr;
    bool dl_video_enabled_ = false;
    std::vector<uint8_t> fill_scratch_;
    std::vector<uint8_t> key_scratch_;
    uint64_t frames_submitted_ = 0;
};

} // namespace prezent::broadcast
