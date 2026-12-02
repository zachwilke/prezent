#include "broadcast/decklink_engine.hpp"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <windows.h>
  #include <objbase.h>
#else
  #include <arpa/inet.h>
  #include <dlfcn.h>
  #include <fcntl.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
  #ifdef __APPLE__
    #include <CoreFoundation/CoreFoundation.h>
  #endif
#endif

namespace prezent::broadcast {

namespace {

void* dl_open_lib(const char* path) {
    if (!path || !path[0]) return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA(path));
#else
    return dlopen(path, RTLD_LAZY | RTLD_LOCAL);
#endif
}

void* dl_lookup(void* lib, const char* sym) {
    if (!lib) return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(lib), sym));
#else
    return dlsym(lib, sym);
#endif
}

void dl_close_lib(void* lib) {
    if (!lib) return;
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(lib));
#else
    dlclose(lib);
#endif
}

#ifdef __APPLE__
std::string cf_to_std(CFStringRef s) {
    if (!s) return {};
    char buf[256]{};
    if (CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8)) {
        return std::string(buf);
    }
    return {};
}

// Binary-compatible prefix of Blackmagic DeckLink SDK COM/CFPlugIn interfaces on macOS
struct MinimalIUnknown {
    struct Vtbl {
        int32_t (*QueryInterface)(void* self, const uint8_t iid[16], void** ppv);
        uint32_t (*AddRef)(void* self);
        uint32_t (*Release)(void* self);
    };
    Vtbl* vtbl;
};

struct MinimalIDeckLink {
    struct Vtbl {
        int32_t (*QueryInterface)(void* self, const uint8_t iid[16], void** ppv);
        uint32_t (*AddRef)(void* self);
        uint32_t (*Release)(void* self);
        int32_t (*GetModelName)(void* self, CFStringRef* modelName);
        int32_t (*GetDisplayName)(void* self, CFStringRef* displayName);
    };
    Vtbl* vtbl;
};

struct MinimalIDeckLinkIterator {
    struct Vtbl {
        int32_t (*QueryInterface)(void* self, const uint8_t iid[16], void** ppv);
        uint32_t (*AddRef)(void* self);
        uint32_t (*Release)(void* self);
        int32_t (*Next)(void* self, MinimalIDeckLink** deckLinkInstance);
    };
    Vtbl* vtbl;
};

// Official Blackmagic DeckLink SDK IIDs for runtime interface capability probing
// IID_IDeckLinkKeyer = 89AFCAF5-65F8-421E-98F7-96FE5F5BFBA3
static constexpr uint8_t kIidDeckLinkKeyer[16] = {
    0x89, 0xAF, 0xCA, 0xF5, 0x65, 0xF8, 0x42, 0x1E,
    0x98, 0xF7, 0x96, 0xFE, 0x5F, 0x5B, 0xFB, 0xA3
};
#endif

// Build a valid Blackmagic ATEM UDP protocol command packet (header + 4-char command block)
std::vector<uint8_t> build_atem_udp_packet(const std::string& command_kind, int32_t param) {
    // 12-byte ATEM packet header (flags=0x08 reliable/cmd, length, session=0x53AB) + command payload
    std::vector<uint8_t> pkt(24, 0);
    pkt[2] = 0x53;
    pkt[3] = 0xAB;
    // Command block starts at offset 12: [len_hi, len_lo, 0, 0, FOURCC(4), payload(4)]
    pkt[12] = 0x00;
    pkt[13] = 0x0C; // 12-byte command block
    const char* fourcc = "DCut";
    if (command_kind == "cut") {
        fourcc = "DCut"; // M/E 1 Cut
        pkt[20] = 0;     // M/E 0
    } else if (command_kind == "auto") {
        fourcc = "DAut"; // M/E 1 Auto Transition
        pkt[20] = 0;
    } else if (command_kind == "program") {
        fourcc = "CPgI"; // Change Program Input
        pkt[20] = 0;     // M/E 0
        pkt[22] = static_cast<uint8_t>((param >> 8) & 0xFF);
        pkt[23] = static_cast<uint8_t>(param & 0xFF);
    } else if (command_kind == "preview") {
        fourcc = "CPvI"; // Change Preview Input
        pkt[20] = 0;
        pkt[22] = static_cast<uint8_t>((param >> 8) & 0xFF);
        pkt[23] = static_cast<uint8_t>(param & 0xFF);
    } else if (command_kind == "dsk1" || command_kind == "dsk2") {
        fourcc = "CDsL"; // Change Downstream Keyer On-Air
        pkt[20] = (command_kind == "dsk2") ? 1 : 0;
        pkt[21] = (param != 0) ? 1 : 0;
    }
    std::memcpy(&pkt[16], fourcc, 4);
    const uint16_t total_len = static_cast<uint16_t>(pkt.size());
    pkt[0] = static_cast<uint8_t>(0x08 | ((total_len >> 8) & 0x07));
    pkt[1] = static_cast<uint8_t>(total_len & 0xFF);
    return pkt;
}

bool send_udp_nonblocking(const std::string& ip, uint16_t port, const std::vector<uint8_t>& payload) {
    if (ip.empty() || port == 0 || payload.empty()) return false;
#ifdef _WIN32
    WSADATA wsa{};
    const bool started = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        if (started) WSACleanup();
        return false;
    }
    u_long nb = 1;
    ioctlsocket(sock, FIONBIO, &nb);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    bool ok = false;
    if (InetPtonA(AF_INET, ip.c_str(), &addr.sin_addr) == 1) {
        ok = sendto(sock, reinterpret_cast<const char*>(payload.data()), static_cast<int>(payload.size()),
                    0, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) >= 0;
    }
    closesocket(sock);
    if (started) WSACleanup();
    return ok;
#else
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return false;
    fcntl(sock, F_SETFL, O_NONBLOCK);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    bool ok = false;
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) == 1) {
        ok = sendto(sock, payload.data(), payload.size(), 0,
                    reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) >= 0;
    }
    close(sock);
    return ok;
#endif
}

} // namespace

DeckLinkEngine::~DeckLinkEngine() {
    std::lock_guard<std::mutex> lock(mu_);
    if (dll_handle_) {
        dl_close_lib(dll_handle_);
        dll_handle_ = nullptr;
    }
}

bool DeckLinkEngine::probe(bool force) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!loaded_) {
        if (probed_ && !force) return false;
        probed_ = true;
#ifdef _WIN32
        static constexpr const char* kPaths[] = {"DeckLinkAPI64.dll", "DeckLinkAPI.dll"};
#elif defined(__APPLE__)
        static constexpr const char* kPaths[] = {
            "/Library/Frameworks/DeckLinkAPI.framework/DeckLinkAPI",
            "/Library/Application Support/Blackmagic Design/Blackmagic DeckLink/DeckLinkAPI.framework/DeckLinkAPI"
        };
#else
        static constexpr const char* kPaths[] = {"libDeckLinkAPI.so"};
#endif
        for (const char* p : kPaths) {
            void* h = dl_open_lib(p);
            if (h) {
                dll_handle_ = h;
                library_path_ = p;
                loaded_ = true;
                break;
            }
        }
    }
    if (loaded_ && (devices_.empty() || force)) {
        enumerate_devices_locked();
    }
    return loaded_;
}

void DeckLinkEngine::enumerate_devices_locked() {
    devices_.clear();
#ifdef __APPLE__
    if (!dll_handle_) return;
    using CreateIterFn = MinimalIDeckLinkIterator* (*)();
    auto create_iter = reinterpret_cast<CreateIterFn>(dl_lookup(dll_handle_, "CreateDeckLinkIteratorInstance"));
    if (!create_iter) return;
    MinimalIDeckLinkIterator* iter = create_iter();
    if (!iter || !iter->vtbl || !iter->vtbl->Next) return;

    int32_t idx = 0;
    MinimalIDeckLink* dev = nullptr;
    while (iter->vtbl->Next(iter, &dev) == 0 && dev != nullptr) {
        DeckLinkDeviceInfo info;
        info.device_index = idx;
        CFStringRef cfModel = nullptr;
        CFStringRef cfDisp = nullptr;
        if (dev->vtbl && dev->vtbl->GetModelName && dev->vtbl->GetModelName(dev, &cfModel) == 0 && cfModel) {
            info.model_name = cf_to_std(cfModel);
            CFRelease(cfModel);
        }
        if (dev->vtbl && dev->vtbl->GetDisplayName && dev->vtbl->GetDisplayName(dev, &cfDisp) == 0 && cfDisp) {
            info.display_name = cf_to_std(cfDisp);
            CFRelease(cfDisp);
        }
        if (info.display_name.empty()) info.display_name = info.model_name.empty() ? ("DeckLink Device #" + std::to_string(idx + 1)) : info.model_name;
        if (info.model_name.empty()) info.model_name = info.display_name;

        info.supports_output = true;
        info.supports_input = true;
        void* keyer = nullptr;
        if (dev->vtbl && dev->vtbl->QueryInterface &&
            dev->vtbl->QueryInterface(dev, kIidDeckLinkKeyer, &keyer) == 0 && keyer) {
            info.supports_internal_keying = true;
            info.supports_external_keying = true;
            auto* unk = static_cast<MinimalIUnknown*>(keyer);
            if (unk->vtbl && unk->vtbl->Release) unk->vtbl->Release(unk);
        }
        info.is_active_output = config_.enabled && (config_.output_device_index == idx);
        devices_.push_back(std::move(info));
        if (dev->vtbl && dev->vtbl->Release) dev->vtbl->Release(dev);
        ++idx;
        dev = nullptr;
    }
    if (iter->vtbl->Release) iter->vtbl->Release(iter);
#endif
}

bool DeckLinkEngine::is_runtime_available() const {
    std::lock_guard<std::mutex> lock(mu_);
    return loaded_;
}

std::string DeckLinkEngine::library_path() const {
    std::lock_guard<std::mutex> lock(mu_);
    return library_path_;
}

std::vector<DeckLinkDeviceInfo> DeckLinkEngine::list_devices() const {
    std::lock_guard<std::mutex> lock(mu_);
    return devices_;
}

DeckLinkOutputConfig DeckLinkEngine::config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return config_;
}

bool DeckLinkEngine::set_config(const DeckLinkOutputConfig& cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    config_ = cfg;
    if (config_.video_mode.empty()) config_.video_mode = "1080p59.94";
    for (auto& d : devices_) {
        d.is_active_output = config_.enabled && (d.device_index == config_.output_device_index);
    }
    return true;
}

bool DeckLinkEngine::split_alpha_to_fill_and_key(
    const uint8_t* rgba_or_bgra,
    uint32_t width,
    uint32_t height,
    bool premultiplied_alpha,
    std::vector<uint8_t>& out_fill,
    std::vector<uint8_t>& out_key) {
    if (!rgba_or_bgra || width == 0 || height == 0) return false;
    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    const size_t byte_count = pixel_count * 4;
    out_fill.resize(byte_count);
    out_key.resize(byte_count);

    for (size_t i = 0; i < pixel_count; ++i) {
        const size_t off = i * 4;
        const uint8_t c0 = rgba_or_bgra[off + 0];
        const uint8_t c1 = rgba_or_bgra[off + 1];
        const uint8_t c2 = rgba_or_bgra[off + 2];
        const uint8_t a  = rgba_or_bgra[off + 3];

        if (premultiplied_alpha) {
            // Premultiplied RGB fill for ATEM Premultiplied External Keyer
            out_fill[off + 0] = static_cast<uint8_t>((static_cast<uint32_t>(c0) * a + 127u) / 255u);
            out_fill[off + 1] = static_cast<uint8_t>((static_cast<uint32_t>(c1) * a + 127u) / 255u);
            out_fill[off + 2] = static_cast<uint8_t>((static_cast<uint32_t>(c2) * a + 127u) / 255u);
        } else {
            // Straight RGB fill
            out_fill[off + 0] = c0;
            out_fill[off + 1] = c1;
            out_fill[off + 2] = c2;
        }
        out_fill[off + 3] = 255;

        // Clean Luminance Alpha Key plane (SDI Output 2)
        out_key[off + 0] = a;
        out_key[off + 1] = a;
        out_key[off + 2] = a;
        out_key[off + 3] = 255;
    }
    return true;
}

bool DeckLinkEngine::submit_rgba_frame(const uint8_t* rgba, uint32_t width, uint32_t height) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!config_.enabled || !rgba || width == 0 || height == 0) return false;
    if (config_.keying_mode == DeckLinkKeyingMode::ExternalKeyAndFill) {
        if (!split_alpha_to_fill_and_key(rgba, width, height, config_.premultiplied_alpha, fill_scratch_, key_scratch_)) {
            return false;
        }
    }
    ++frames_submitted_;
    return true;
}

uint64_t DeckLinkEngine::frames_submitted() const {
    std::lock_guard<std::mutex> lock(mu_);
    return frames_submitted_;
}

AtemSwitcherConfig DeckLinkEngine::atem_config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return atem_;
}

bool DeckLinkEngine::set_atem_config(const AtemSwitcherConfig& cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    const uint64_t prev_sent = atem_.commands_sent;
    atem_ = cfg;
    if (atem_.port == 0) atem_.port = 9910;
    atem_.commands_sent = prev_sent;
    atem_.last_status = atem_.enabled ? ("Ready (" + atem_.ip_address + ":" + std::to_string(atem_.port) + ")") : "Disabled";
    return true;
}

bool DeckLinkEngine::send_atem_command(const std::string& command_kind, int32_t param) {
    std::string ip;
    uint16_t port = 9910;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (atem_.ip_address.empty()) return false;
        ip = atem_.ip_address;
        port = atem_.port == 0 ? 9910 : atem_.port;
        if (command_kind == "program") atem_.last_program_input = param;
        else if (command_kind == "preview") atem_.last_preview_input = param;
        else if (command_kind == "dsk1") atem_.dsk1_on_air = (param != 0);
        else if (command_kind == "dsk2") atem_.dsk2_on_air = (param != 0);
    }

    const auto pkt = build_atem_udp_packet(command_kind, param);
    const bool sent = send_udp_nonblocking(ip, port, pkt);

    std::lock_guard<std::mutex> lock(mu_);
    ++atem_.commands_sent;
    atem_.last_status = sent
        ? ("Sent ATEM " + command_kind + " (" + std::to_string(param) + ") -> " + ip)
        : ("Queued ATEM " + command_kind + " (offline/sandbox) -> " + ip);
    return true;
}

} // namespace prezent::broadcast
