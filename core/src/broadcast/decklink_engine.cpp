#include "broadcast/decklink_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <utility>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <windows.h>
  #include <objbase.h>
  #include <oleauto.h>
#else
  #include <arpa/inet.h>
  #include <dlfcn.h>
  #include <fcntl.h>
  #include <netinet/in.h>
  #include <poll.h>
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

constexpr uint32_t kMaxFrameDim = 8192; // 8K UHD is 7680 x 4320
constexpr auto kRescanInterval = std::chrono::seconds(10);
constexpr int32_t kMaxDeckLinkDevices = 64;

// Blackmagic DeckLink display mode FourCCs
uint32_t video_mode_fourcc(const std::string& mode) {
    auto fcc = [](char a, char b, char c, char d) -> uint32_t {
        return (static_cast<uint32_t>(static_cast<uint8_t>(a)) << 24) |
               (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 16) |
               (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 8) |
               static_cast<uint32_t>(static_cast<uint8_t>(d));
    };
    if (mode == "1080p23.98") return fcc('2', '3', 'p', 's');
    if (mode == "1080p29.97") return fcc('H', 'p', '2', '9');
    if (mode == "1080p30")    return fcc('H', 'p', '3', '0');
    if (mode == "1080p60")    return fcc('H', 'p', '6', '0');
    if (mode == "1080i59.94") return fcc('H', 'i', '5', '9');
    if (mode == "2160p30")    return fcc('4', 'k', '3', '0');
    if (mode == "2160p59.94") return fcc('4', 'k', '5', '9');
    if (mode == "2160p60")    return fcc('4', 'k', '6', '0');
    return fcc('H', 'p', '5', '9'); // default 1080p59.94
}

constexpr uint32_t kBmdFormat8BitBGRA = 0x42475241u; // 'BGRA'

#ifdef __APPLE__
std::string cf_to_std(CFStringRef s) {
    if (!s) return {};
    char buf[256]{};
    if (CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8)) {
        return std::string(buf);
    }
    return {};
}

using DeckLinkIid = CFUUIDBytes;
using DeckLinkResult = SInt32;

struct MinimalIUnknown {
    struct Vtbl {
        DeckLinkResult (*QueryInterface)(void* self, DeckLinkIid iid, void** ppv);
        UInt32 (*AddRef)(void* self);
        UInt32 (*Release)(void* self);
    };
    Vtbl* vtbl;
};

struct MinimalIDeckLink {
    struct Vtbl {
        DeckLinkResult (*QueryInterface)(void* self, DeckLinkIid iid, void** ppv);
        UInt32 (*AddRef)(void* self);
        UInt32 (*Release)(void* self);
        DeckLinkResult (*GetModelName)(void* self, CFStringRef* modelName);
        DeckLinkResult (*GetDisplayName)(void* self, CFStringRef* displayName);
    };
    Vtbl* vtbl;
};

struct MinimalIDeckLinkIterator {
    struct Vtbl {
        DeckLinkResult (*QueryInterface)(void* self, DeckLinkIid iid, void** ppv);
        UInt32 (*AddRef)(void* self);
        UInt32 (*Release)(void* self);
        DeckLinkResult (*Next)(void* self, MinimalIDeckLink** deckLinkInstance);
    };
    Vtbl* vtbl;
};

struct MinimalIDeckLinkKeyer {
    struct Vtbl {
        DeckLinkResult (*QueryInterface)(void* self, DeckLinkIid iid, void** ppv);
        UInt32 (*AddRef)(void* self);
        UInt32 (*Release)(void* self);
        DeckLinkResult (*Enable)(void* self, bool isExternal);
        DeckLinkResult (*SetLevel)(void* self, uint8_t level);
        DeckLinkResult (*RampUp)(void* self, uint32_t numberOfFrames);
        DeckLinkResult (*RampDown)(void* self, uint32_t numberOfFrames);
        DeckLinkResult (*Disable)(void* self);
    };
    Vtbl* vtbl;
};

struct MinimalIDeckLinkMutableVideoFrame {
    struct Vtbl {
        DeckLinkResult (*QueryInterface)(void* self, DeckLinkIid iid, void** ppv);
        UInt32 (*AddRef)(void* self);
        UInt32 (*Release)(void* self);
        long (*GetWidth)(void* self);
        long (*GetHeight)(void* self);
        long (*GetRowBytes)(void* self);
        uint32_t (*GetPixelFormat)(void* self);
        uint32_t (*GetFlags)(void* self);
        DeckLinkResult (*GetBytes)(void* self, void** buffer);
    };
    Vtbl* vtbl;
};

// Prefix of IDeckLinkOutput (Desktop Video 11.x / 12.x / 14.x macOS ABI):
// slots 3..9 match DeckLinkAPI.h declaration order up to DisplayVideoFrameSync.
struct MinimalIDeckLinkOutput {
    struct Vtbl {
        DeckLinkResult (*QueryInterface)(void* self, DeckLinkIid iid, void** ppv);
        UInt32 (*AddRef)(void* self);
        UInt32 (*Release)(void* self);
        DeckLinkResult (*DoesSupportVideoMode)(void* self, int64_t connection, uint32_t requestedMode, uint32_t requestedPixelFormat, uint32_t conversionMode, uint32_t flags, uint32_t* actualMode, bool* supported);
        DeckLinkResult (*GetDisplayMode)(void* self, uint32_t displayMode, void** resultDisplayMode);
        DeckLinkResult (*GetDisplayModeIterator)(void* self, void** iterator);
        DeckLinkResult (*SetScreenPreviewCallback)(void* self, void* previewCallback);
        DeckLinkResult (*EnableVideoOutput)(void* self, uint32_t displayMode, uint32_t flags);
        DeckLinkResult (*DisableVideoOutput)(void* self);
        DeckLinkResult (*CreateVideoFrame)(void* self, int32_t width, int32_t height, int32_t rowBytes, uint32_t pixelFormat, uint32_t flags, MinimalIDeckLinkMutableVideoFrame** outFrame);
        DeckLinkResult (*CreateVideoFrameWithBuffer)(void* self, int32_t width, int32_t height, int32_t rowBytes, uint32_t pixelFormat, uint32_t flags, void* buffer, MinimalIDeckLinkMutableVideoFrame** outFrame);
        DeckLinkResult (*RowBytesForPixelFormat)(void* self, uint32_t pixelFormat, int32_t width, int32_t* rowBytes);
        DeckLinkResult (*CreateAncillaryData)(void* self, uint32_t pixelFormat, void** outBuffer);
        DeckLinkResult (*DisplayVideoFrameSync)(void* self, MinimalIDeckLinkMutableVideoFrame* theFrame);
    };
    Vtbl* vtbl;
};

// IID_IDeckLinkKeyer = 89AFCAF5-65F8-421E-98F7-96FE5F5BFBA3
constexpr DeckLinkIid kIidDeckLinkKeyer = {
    0x89, 0xAF, 0xCA, 0xF5, 0x65, 0xF8, 0x42, 0x1E,
    0x98, 0xF7, 0x96, 0xFE, 0x5F, 0x5B, 0xFB, 0xA3
};

// IID_IDeckLinkOutput (SDK 12.x+) = BE2D9020-461E-442F-84B7-E949CB953B9D
constexpr DeckLinkIid kIidDeckLinkOutput = {
    0xBE, 0x2D, 0x90, 0x20, 0x46, 0x1E, 0x44, 0x2F,
    0x84, 0xB7, 0xE9, 0x49, 0xCB, 0x95, 0x3B, 0x9D
};

constexpr const char* kCreateIteratorSymbols[] = {
    "CreateDeckLinkIteratorInstance_0004",
    "CreateDeckLinkIteratorInstance_0003",
    "CreateDeckLinkIteratorInstance_0002",
};

template <typename T>
void com_release(T* obj) {
    if (obj && obj->vtbl && obj->vtbl->Release) obj->vtbl->Release(obj);
}

std::string com_string(MinimalIDeckLink* dev, DeckLinkResult (*getter)(void*, CFStringRef*)) {
    if (!getter) return {};
    CFStringRef cf = nullptr;
    if (getter(dev, &cf) != 0 || !cf) return {};
    std::string out = cf_to_std(cf);
    CFRelease(cf);
    return out;
}
#elif defined(_WIN32)
// Minimal Windows COM definitions for Blackmagic Desktop Video enumeration + Keyer probe.
static const CLSID kClsidDeckLinkIterator = {0xBA6C6F44, 0x6DA5, 0x4DCE, {0x94, 0xAA, 0xEE, 0x2D, 0x13, 0x72, 0xA6, 0x76}};
static const IID kIidWinDeckLinkIterator  = {0x50FB36CD, 0x3063, 0x4B73, {0xBD, 0xBB, 0x95, 0x80, 0x87, 0xF2, 0xD8, 0xBA}};
static const IID kIidWinDeckLinkKeyer     = {0x89AFCAF5, 0x65F8, 0x421E, {0x98, 0xF7, 0x96, 0xFE, 0x5F, 0x5B, 0xFB, 0xA3}};

struct WinIDeckLink : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetModelName(BSTR* modelName) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDisplayName(BSTR* displayName) = 0;
};

struct WinIDeckLinkIterator : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Next(WinIDeckLink** deckLinkInstance) = 0;
};

std::string bstr_to_utf8(BSTR b) {
    if (!b) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, b, SysStringLen(b), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, b, SysStringLen(b), out.data(), len, nullptr, nullptr);
    return out;
}
#endif

// ---- Blackmagic ATEM Binary UDP Protocol (Port 9910) ----
// 12-byte header:
//   bytes 0..1 : [flags(5 bits) << 11 | length(11 bits)]
//                Flags: 0x01=AckRequest (bit 11 -> 0x08 in byte 0), 0x02=Hello/SYN (0x10),
//                       0x04=Resend (0x20), 0x08=RequestNextAfter (0x40), 0x10=Ack (0x80)
//   bytes 2..3 : session_id (big-endian)
//   bytes 4..5 : ack_packet_id (big-endian)
//   bytes 6..9 : reserved / resend info
//   bytes 10..11: local_packet_id (big-endian)

constexpr uint8_t kAtemFlagAckReq = 0x08;
constexpr uint8_t kAtemFlagHello  = 0x10;
constexpr uint8_t kAtemFlagAck    = 0x80;

std::vector<uint8_t> build_atem_hello_packet(uint16_t client_sid) {
    std::vector<uint8_t> pkt(20, 0);
    pkt[0] = static_cast<uint8_t>(kAtemFlagHello | ((20u >> 8) & 0x07u));
    pkt[1] = 20u;
    pkt[2] = static_cast<uint8_t>((client_sid >> 8) & 0xFFu);
    pkt[3] = static_cast<uint8_t>(client_sid & 0xFFu);
    pkt[12] = 0x01; // Opcode 1 = Connect / SYN
    return pkt;
}

std::vector<uint8_t> build_atem_ack_packet(uint16_t session_id, uint16_t ack_pkt_id) {
    std::vector<uint8_t> pkt(12, 0);
    pkt[0] = static_cast<uint8_t>(kAtemFlagAck | ((12u >> 8) & 0x07u));
    pkt[1] = 12u;
    pkt[2] = static_cast<uint8_t>((session_id >> 8) & 0xFFu);
    pkt[3] = static_cast<uint8_t>(session_id & 0xFFu);
    pkt[4] = static_cast<uint8_t>((ack_pkt_id >> 8) & 0xFFu);
    pkt[5] = static_cast<uint8_t>(ack_pkt_id & 0xFFu);
    return pkt;
}

std::vector<uint8_t> build_atem_command_packet(
    uint16_t session_id,
    uint16_t local_pkt_id,
    const std::string& command_kind,
    int32_t param) {
    // 12-byte ATEM header + 12-byte command block (total 24 bytes)
    std::vector<uint8_t> pkt(24, 0);
    pkt[2] = static_cast<uint8_t>((session_id >> 8) & 0xFFu);
    pkt[3] = static_cast<uint8_t>(session_id & 0xFFu);
    pkt[10] = static_cast<uint8_t>((local_pkt_id >> 8) & 0xFFu);
    pkt[11] = static_cast<uint8_t>(local_pkt_id & 0xFFu);

    pkt[12] = 0x00;
    pkt[13] = 0x0C; // 12-byte command block
    const char* fourcc = "DCut";
    if (command_kind == "cut") {
        fourcc = "DCut";
        pkt[20] = 0; // M/E 0
    } else if (command_kind == "auto") {
        fourcc = "DAut";
        pkt[20] = 0;
    } else if (command_kind == "program") {
        fourcc = "CPgI";
        pkt[20] = 0;
        pkt[22] = static_cast<uint8_t>((param >> 8) & 0xFF);
        pkt[23] = static_cast<uint8_t>(param & 0xFF);
    } else if (command_kind == "preview") {
        fourcc = "CPvI";
        pkt[20] = 0;
        pkt[22] = static_cast<uint8_t>((param >> 8) & 0xFF);
        pkt[23] = static_cast<uint8_t>(param & 0xFF);
    } else if (command_kind == "dsk1" || command_kind == "dsk2") {
        fourcc = "CDsL";
        pkt[20] = (command_kind == "dsk2") ? 1 : 0;
        pkt[21] = (param != 0) ? 1 : 0;
    }
    std::memcpy(&pkt[16], fourcc, 4);
    const uint16_t total_len = static_cast<uint16_t>(pkt.size());
    pkt[0] = static_cast<uint8_t>(kAtemFlagAckReq | ((total_len >> 8) & 0x07u));
    pkt[1] = static_cast<uint8_t>(total_len & 0xFFu);
    return pkt;
}

bool make_sockaddr(const std::string& ip, uint16_t port, sockaddr_in& out_addr) {
    std::memset(&out_addr, 0, sizeof(out_addr));
    out_addr.sin_family = AF_INET;
    out_addr.sin_port = htons(port);
#ifdef _WIN32
    return InetPtonA(AF_INET, ip.c_str(), &out_addr.sin_addr) == 1;
#else
    return inet_pton(AF_INET, ip.c_str(), &out_addr.sin_addr) == 1;
#endif
}

bool wait_readable(intptr_t sock_fd, int timeout_ms) {
#ifdef _WIN32
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(static_cast<SOCKET>(sock_fd), &rfds);
    timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    return select(0, &rfds, nullptr, nullptr, &tv) > 0;
#else
    pollfd pfd{};
    pfd.fd = static_cast<int>(sock_fd);
    pfd.events = POLLIN;
    return poll(&pfd, 1, timeout_ms) > 0 && (pfd.revents & POLLIN) != 0;
#endif
}

} // namespace

DeckLinkEngine::~DeckLinkEngine() {
    std::lock_guard<std::mutex> lock(mu_);
    close_atem_socket_locked();
    release_decklink_output_locked();
    // The Desktop Video runtime is deliberately left loaded so vendor notification threads don't crash.
    dll_handle_ = nullptr;
}

void DeckLinkEngine::close_atem_socket_locked() {
    if (atem_sock_ != -1) {
#ifdef _WIN32
        closesocket(static_cast<SOCKET>(atem_sock_));
#else
        close(static_cast<int>(atem_sock_));
#endif
        atem_sock_ = -1;
    }
    atem_.connected = false;
    atem_.session_id = 0;
    atem_local_pkt_id_ = 1;
}

void DeckLinkEngine::release_decklink_output_locked() {
#ifdef __APPLE__
    if (active_dl_keyer_) {
        auto* k = static_cast<MinimalIDeckLinkKeyer*>(active_dl_keyer_);
        if (k->vtbl && k->vtbl->Disable) k->vtbl->Disable(k);
        com_release(k);
        active_dl_keyer_ = nullptr;
    }
    if (active_dl_output_) {
        auto* out = static_cast<MinimalIDeckLinkOutput*>(active_dl_output_);
        if (dl_video_enabled_ && out->vtbl && out->vtbl->DisableVideoOutput) {
            out->vtbl->DisableVideoOutput(out);
        }
        com_release(out);
        active_dl_output_ = nullptr;
    }
    if (active_dl_device_) {
        com_release(static_cast<MinimalIDeckLink*>(active_dl_device_));
        active_dl_device_ = nullptr;
    }
#endif
    dl_video_enabled_ = false;
}

void DeckLinkEngine::sync_decklink_output_locked() {
    release_decklink_output_locked();
    if (!config_.enabled || !loaded_ || devices_.empty()) return;

#ifdef __APPLE__
    if (!dll_handle_) return;
    using CreateIterFn = MinimalIDeckLinkIterator* (*)();
    CreateIterFn create_iter = nullptr;
    for (const char* sym : kCreateIteratorSymbols) {
        create_iter = reinterpret_cast<CreateIterFn>(dl_lookup(dll_handle_, sym));
        if (create_iter) break;
    }
    if (!create_iter) return;
    MinimalIDeckLinkIterator* iter = create_iter();
    if (!iter || !iter->vtbl || !iter->vtbl->Next) {
        com_release(iter);
        return;
    }

    MinimalIDeckLink* chosen = nullptr;
    for (int32_t idx = 0; idx < kMaxDeckLinkDevices; ++idx) {
        MinimalIDeckLink* dev = nullptr;
        if (iter->vtbl->Next(iter, &dev) != 0 || !dev) break;
        if (idx == config_.output_device_index) {
            chosen = dev;
            break;
        }
        com_release(dev);
    }
    com_release(iter);
    if (!chosen || !chosen->vtbl || !chosen->vtbl->QueryInterface) {
        com_release(chosen);
        return;
    }

    void* out_ptr = nullptr;
    if (chosen->vtbl->QueryInterface(chosen, kIidDeckLinkOutput, &out_ptr) == 0 && out_ptr) {
        auto* out = static_cast<MinimalIDeckLinkOutput*>(out_ptr);
        const uint32_t mode_fcc = video_mode_fourcc(config_.video_mode);
        if (out->vtbl && out->vtbl->EnableVideoOutput && out->vtbl->EnableVideoOutput(out, mode_fcc, 0) == 0) {
            active_dl_device_ = chosen;
            active_dl_output_ = out;
            dl_video_enabled_ = true;

            // Optional hardware keyer (External Key+Fill or Internal Key)
            if (config_.keying_mode != DeckLinkKeyingMode::None) {
                void* keyer_ptr = nullptr;
                if (chosen->vtbl->QueryInterface(chosen, kIidDeckLinkKeyer, &keyer_ptr) == 0 && keyer_ptr) {
                    auto* keyer = static_cast<MinimalIDeckLinkKeyer*>(keyer_ptr);
                    const bool is_ext = (config_.keying_mode == DeckLinkKeyingMode::ExternalKeyAndFill);
                    if (keyer->vtbl && keyer->vtbl->Enable) keyer->vtbl->Enable(keyer, is_ext);
                    if (keyer->vtbl && keyer->vtbl->SetLevel) keyer->vtbl->SetLevel(keyer, config_.key_level);
                    active_dl_keyer_ = keyer;
                }
            }
            return;
        }
        com_release(out);
    }
    com_release(chosen);
#endif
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
    if (loaded_) {
        const auto now = std::chrono::steady_clock::now();
        const bool rescan_due = devices_.empty() && (now - last_enumeration_ >= kRescanInterval);
        if (force || !enumerated_ || rescan_due) {
            enumerate_devices_locked();
            enumerated_ = true;
            last_enumeration_ = now;
        }
    }
    return loaded_;
}

void DeckLinkEngine::enumerate_devices_locked() {
    devices_.clear();
#ifdef __APPLE__
    if (!dll_handle_) return;
    using CreateIterFn = MinimalIDeckLinkIterator* (*)();
    CreateIterFn create_iter = nullptr;
    for (const char* sym : kCreateIteratorSymbols) {
        create_iter = reinterpret_cast<CreateIterFn>(dl_lookup(dll_handle_, sym));
        if (create_iter) break;
    }
    if (!create_iter) return;
    MinimalIDeckLinkIterator* iter = create_iter();
    if (!iter) return;
    if (!iter->vtbl || !iter->vtbl->Next) {
        com_release(iter);
        return;
    }

    for (int32_t idx = 0; idx < kMaxDeckLinkDevices; ++idx) {
        MinimalIDeckLink* dev = nullptr;
        if (iter->vtbl->Next(iter, &dev) != 0 || !dev) break;
        if (!dev->vtbl) break;

        DeckLinkDeviceInfo info;
        info.device_index = idx;
        info.model_name = com_string(dev, dev->vtbl->GetModelName);
        info.display_name = com_string(dev, dev->vtbl->GetDisplayName);
        if (info.display_name.empty()) info.display_name = info.model_name.empty() ? ("DeckLink Device #" + std::to_string(idx + 1)) : info.model_name;
        if (info.model_name.empty()) info.model_name = info.display_name;

        info.supports_output = true;
        info.supports_input = true;
        void* keyer = nullptr;
        if (dev->vtbl->QueryInterface &&
            dev->vtbl->QueryInterface(dev, kIidDeckLinkKeyer, &keyer) == 0 && keyer) {
            info.supports_internal_keying = true;
            info.supports_external_keying = true;
            com_release(static_cast<MinimalIUnknown*>(keyer));
        }
        info.is_active_output = config_.enabled && (config_.output_device_index == idx);
        devices_.push_back(std::move(info));
        com_release(dev);
    }
    com_release(iter);
#elif defined(_WIN32)
    const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    WinIDeckLinkIterator* iter = nullptr;
    if (SUCCEEDED(CoCreateInstance(kClsidDeckLinkIterator, nullptr, CLSCTX_ALL, kIidWinDeckLinkIterator, reinterpret_cast<void**>(&iter))) && iter) {
        for (int32_t idx = 0; idx < kMaxDeckLinkDevices; ++idx) {
            WinIDeckLink* dev = nullptr;
            if (iter->Next(&dev) != S_OK || !dev) break;

            DeckLinkDeviceInfo info;
            info.device_index = idx;
            BSTR bModel = nullptr;
            if (SUCCEEDED(dev->GetModelName(&bModel)) && bModel) {
                info.model_name = bstr_to_utf8(bModel);
                SysFreeString(bModel);
            }
            BSTR bDisp = nullptr;
            if (SUCCEEDED(dev->GetDisplayName(&bDisp)) && bDisp) {
                info.display_name = bstr_to_utf8(bDisp);
                SysFreeString(bDisp);
            }
            if (info.display_name.empty()) info.display_name = info.model_name.empty() ? ("DeckLink Device #" + std::to_string(idx + 1)) : info.model_name;
            if (info.model_name.empty()) info.model_name = info.display_name;

            info.supports_output = true;
            info.supports_input = true;
            IUnknown* keyer = nullptr;
            if (SUCCEEDED(dev->QueryInterface(kIidWinDeckLinkKeyer, reinterpret_cast<void**>(&keyer))) && keyer) {
                info.supports_internal_keying = true;
                info.supports_external_keying = true;
                keyer->Release();
            }
            info.is_active_output = config_.enabled && (config_.output_device_index == idx);
            devices_.push_back(std::move(info));
            dev->Release();
        }
        iter->Release();
    }
    if (com_hr == S_OK || com_hr == S_FALSE) CoUninitialize();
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
    sync_decklink_output_locked();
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
    if (width > kMaxFrameDim || height > kMaxFrameDim) return false;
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
            out_fill[off + 0] = static_cast<uint8_t>((static_cast<uint32_t>(c0) * a + 127u) / 255u);
            out_fill[off + 1] = static_cast<uint8_t>((static_cast<uint32_t>(c1) * a + 127u) / 255u);
            out_fill[off + 2] = static_cast<uint8_t>((static_cast<uint32_t>(c2) * a + 127u) / 255u);
        } else {
            out_fill[off + 0] = c0;
            out_fill[off + 1] = c1;
            out_fill[off + 2] = c2;
        }
        out_fill[off + 3] = 255;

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
    if (width > kMaxFrameDim || height > kMaxFrameDim) return false;
    if (config_.keying_mode == DeckLinkKeyingMode::ExternalKeyAndFill) {
        if (!split_alpha_to_fill_and_key(rgba, width, height, config_.premultiplied_alpha, fill_scratch_, key_scratch_)) {
            return false;
        }
    }

#ifdef __APPLE__
    if (dl_video_enabled_ && active_dl_output_) {
        auto* out = static_cast<MinimalIDeckLinkOutput*>(active_dl_output_);
        if (out->vtbl && out->vtbl->CreateVideoFrame && out->vtbl->DisplayVideoFrameSync) {
            MinimalIDeckLinkMutableVideoFrame* frame = nullptr;
            const int32_t row_bytes = static_cast<int32_t>(width) * 4;
            if (out->vtbl->CreateVideoFrame(out, static_cast<int32_t>(width), static_cast<int32_t>(height),
                                            row_bytes, kBmdFormat8BitBGRA, 0, &frame) == 0 && frame) {
                void* dst = nullptr;
                if (frame->vtbl && frame->vtbl->GetBytes && frame->vtbl->GetBytes(frame, &dst) == 0 && dst) {
                    auto* dst_u8 = static_cast<uint8_t*>(dst);
                    const size_t px_count = static_cast<size_t>(width) * static_cast<size_t>(height);
                    // Convert RGBA -> BGRA (premultiplied if configured for External Keyer)
                    for (size_t i = 0; i < px_count; ++i) {
                        const size_t o = i * 4;
                        uint8_t r = rgba[o + 0];
                        uint8_t g = rgba[o + 1];
                        uint8_t b = rgba[o + 2];
                        const uint8_t a = rgba[o + 3];
                        if (config_.premultiplied_alpha) {
                            r = static_cast<uint8_t>((static_cast<uint32_t>(r) * a + 127u) / 255u);
                            g = static_cast<uint8_t>((static_cast<uint32_t>(g) * a + 127u) / 255u);
                            b = static_cast<uint8_t>((static_cast<uint32_t>(b) * a + 127u) / 255u);
                        }
                        dst_u8[o + 0] = b;
                        dst_u8[o + 1] = g;
                        dst_u8[o + 2] = r;
                        dst_u8[o + 3] = a;
                    }
                    out->vtbl->DisplayVideoFrameSync(out, frame);
                }
                com_release(frame);
            }
        }
    }
#endif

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
    const bool endpoint_changed = (cfg.ip_address != atem_.ip_address || cfg.port != atem_.port || !cfg.enabled);
    const uint64_t prev_sent = atem_.commands_sent;
    const bool prev_conn = atem_.connected;
    const uint16_t prev_sid = atem_.session_id;
    atem_ = cfg;
    if (atem_.port == 0) atem_.port = 9910;
    atem_.commands_sent = prev_sent;
    if (endpoint_changed) {
        close_atem_socket_locked();
        atem_.last_status = atem_.enabled ? ("Ready (" + atem_.ip_address + ":" + std::to_string(atem_.port) + ")") : "Disabled";
    } else {
        atem_.connected = prev_conn;
        atem_.session_id = prev_sid;
    }
    return true;
}

bool DeckLinkEngine::handshake_atem_locked() {
    close_atem_socket_locked();
    if (atem_.ip_address.empty()) return false;
    const uint16_t port = atem_.port == 0 ? 9910 : atem_.port;

    sockaddr_in addr{};
    if (!make_sockaddr(atem_.ip_address, port, addr)) {
        atem_.last_status = "Invalid ATEM IP address: " + atem_.ip_address;
        return false;
    }

#ifdef _WIN32
    static const bool wsa_ok = []() {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    if (!wsa_ok) return false;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    if (connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return false;
    }
    atem_sock_ = static_cast<intptr_t>(s);
#else
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return false;
    fcntl(s, F_SETFL, O_NONBLOCK);
    if (connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(s);
        return false;
    }
    atem_sock_ = static_cast<intptr_t>(s);
#endif

    // Step 1: Send ATEM UDP SYN (Hello) with client-chosen initial session ID 0x53AB
    const uint16_t client_sid = 0x53AB;
    const auto syn = build_atem_hello_packet(client_sid);
    const auto sent = send(
#ifdef _WIN32
        static_cast<SOCKET>(atem_sock_), reinterpret_cast<const char*>(syn.data()), static_cast<int>(syn.size()), 0
#else
        static_cast<int>(atem_sock_), syn.data(), syn.size(), 0
#endif
    );
    if (sent <= 0) {
        close_atem_socket_locked();
        atem_.last_status = "ATEM send failed (" + atem_.ip_address + ")";
        return false;
    }

    // Step 2: Wait briefly (<= 160 ms) for switcher Hello reply containing server-assigned session_id
    if (!wait_readable(atem_sock_, 160)) {
        close_atem_socket_locked();
        atem_.last_status = "No ATEM reply at " + atem_.ip_address + ":" + std::to_string(port);
        return false;
    }

    uint8_t buf[2048]{};
    const auto n = recv(
#ifdef _WIN32
        static_cast<SOCKET>(atem_sock_), reinterpret_cast<char*>(buf), static_cast<int>(sizeof(buf)), 0
#else
        static_cast<int>(atem_sock_), buf, sizeof(buf), 0
#endif
    );
    if (n < 12) {
        close_atem_socket_locked();
        atem_.last_status = "Incomplete ATEM handshake from " + atem_.ip_address;
        return false;
    }

    const uint16_t assigned_sid = static_cast<uint16_t>((static_cast<uint16_t>(buf[2]) << 8) | buf[3]);
    const uint16_t remote_pkt_id = static_cast<uint16_t>((static_cast<uint16_t>(buf[10]) << 8) | buf[11]);

    // Step 3: Send ATEM ACK to finalize session
    const auto ack = build_atem_ack_packet(assigned_sid, remote_pkt_id);
    (void)send(
#ifdef _WIN32
        static_cast<SOCKET>(atem_sock_), reinterpret_cast<const char*>(ack.data()), static_cast<int>(ack.size()), 0
#else
        static_cast<int>(atem_sock_), ack.data(), ack.size(), 0
#endif
    );

    atem_.connected = true;
    atem_.session_id = assigned_sid;
    atem_local_pkt_id_ = 1;
    atem_.last_status = "Connected (ATEM session 0x" +
        ([](uint16_t v) {
            char hex[8];
            std::snprintf(hex, sizeof(hex), "%04X", v);
            return std::string(hex);
        })(assigned_sid) + " @ " + atem_.ip_address + ")";
    return true;
}

void DeckLinkEngine::drain_atem_replies_locked(int timeout_ms) {
    if (atem_sock_ == -1) return;
    for (int iter = 0; iter < 4; ++iter) {
        if (!wait_readable(atem_sock_, iter == 0 ? timeout_ms : 5)) break;
        uint8_t buf[2048]{};
        const auto n = recv(
#ifdef _WIN32
            static_cast<SOCKET>(atem_sock_), reinterpret_cast<char*>(buf), static_cast<int>(sizeof(buf)), 0
#else
            static_cast<int>(atem_sock_), buf, sizeof(buf), 0
#endif
        );
        if (n < 12) break;
        const uint8_t flags = static_cast<uint8_t>(buf[0] & 0xF8u);
        const uint16_t sid = static_cast<uint16_t>((static_cast<uint16_t>(buf[2]) << 8) | buf[3]);
        const uint16_t remote_pkt = static_cast<uint16_t>((static_cast<uint16_t>(buf[10]) << 8) | buf[11]);
        if (sid != 0) atem_.session_id = sid;
        // Acknowledge reliable packets / pings from the switcher so the session stays alive
        if ((flags & kAtemFlagAckReq) != 0 && remote_pkt != 0) {
            const auto ack = build_atem_ack_packet(atem_.session_id, remote_pkt);
            (void)send(
#ifdef _WIN32
                static_cast<SOCKET>(atem_sock_), reinterpret_cast<const char*>(ack.data()), static_cast<int>(ack.size()), 0
#else
                static_cast<int>(atem_sock_), ack.data(), ack.size(), 0
#endif
            );
        }
        // Parse any state feedback command blocks (PrgI, PrvI, DskS)
        size_t pos = 12;
        while (pos + 8 <= static_cast<size_t>(n)) {
            const uint16_t clen = static_cast<uint16_t>((static_cast<uint16_t>(buf[pos]) << 8) | buf[pos + 1]);
            if (clen < 8 || pos + clen > static_cast<size_t>(n)) break;
            const char* fcc = reinterpret_cast<const char*>(&buf[pos + 4]);
            if (std::memcmp(fcc, "PrgI", 4) == 0 && clen >= 12) {
                atem_.last_program_input = static_cast<int32_t>((static_cast<uint16_t>(buf[pos + 10]) << 8) | buf[pos + 11]);
            } else if (std::memcmp(fcc, "PrvI", 4) == 0 && clen >= 12) {
                atem_.last_preview_input = static_cast<int32_t>((static_cast<uint16_t>(buf[pos + 10]) << 8) | buf[pos + 11]);
            } else if (std::memcmp(fcc, "DskS", 4) == 0 && clen >= 10) {
                const uint8_t dsk = buf[pos + 8];
                const bool on_air = buf[pos + 9] != 0;
                if (dsk == 0) atem_.dsk1_on_air = on_air;
                else if (dsk == 1) atem_.dsk2_on_air = on_air;
            }
            pos += clen;
        }
    }
}

bool DeckLinkEngine::connect_atem() {
    std::lock_guard<std::mutex> lock(mu_);
    return handshake_atem_locked();
}

void DeckLinkEngine::disconnect_atem() {
    std::lock_guard<std::mutex> lock(mu_);
    close_atem_socket_locked();
    atem_.last_status = atem_.enabled ? "Disconnected" : "Disabled";
}

bool DeckLinkEngine::send_atem_command(const std::string& command_kind, int32_t param) {
    std::lock_guard<std::mutex> lock(mu_);
    if (atem_.ip_address.empty()) return false;

    if (command_kind == "program") atem_.last_program_input = param;
    else if (command_kind == "preview") atem_.last_preview_input = param;
    else if (command_kind == "dsk1") atem_.dsk1_on_air = (param != 0);
    else if (command_kind == "dsk2") atem_.dsk2_on_air = (param != 0);

    if (!atem_.connected || atem_sock_ == -1) {
        (void)handshake_atem_locked();
    }

    bool sent = false;
    if (atem_.connected && atem_sock_ != -1) {
        const auto pkt = build_atem_command_packet(atem_.session_id, atem_local_pkt_id_++, command_kind, param);
        sent = send(
#ifdef _WIN32
            static_cast<SOCKET>(atem_sock_), reinterpret_cast<const char*>(pkt.data()), static_cast<int>(pkt.size()), 0
#else
            static_cast<int>(atem_sock_), pkt.data(), pkt.size(), 0
#endif
        ) > 0;
        if (sent) {
            drain_atem_replies_locked(35);
        }
    }

    ++atem_.commands_sent;
    if (sent && atem_.connected) {
        atem_.last_status = "Sent ATEM " + command_kind + " (" + std::to_string(param) + ") -> " + atem_.ip_address;
    } else {
        atem_.last_status = "ATEM offline (" + command_kind + ") -> " + atem_.ip_address;
    }
    return true;
}

} // namespace prezent::broadcast
