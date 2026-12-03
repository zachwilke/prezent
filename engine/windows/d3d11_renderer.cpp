#include "prezent_render_c.h"
#include "hap_decoder.hpp"

// NOMINMAX / WIN32_LEAN_AND_MEAN normally come from CMake; keep the file self-sufficient.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using Microsoft::WRL::ComPtr;

// Official hybrid-laptop GPU selection exports:
// Automatically requests discrete NVIDIA (Optimus) or AMD (PowerXpress) GPU when present!
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

namespace {

constexpr wchar_t kAudienceWindowClass[] = L"PrezentAudienceOutputWindow";

// Embedded HLSL matching engine/shaders/compositor.hlsl & engine/shaders/compositor.metal 1:1
constexpr const char* kEmbeddedHlslShader = R"HLSL(
cbuffer LayerUniforms : register(b0) {
    float4 tint;
    float opacity;
    float time_sec;
    float is_blackout;
    float color_mode;
    float4 corners_top;
    float4 corners_bot;
    float4 blend_edges;
    float4 led_crop;
    float blend_gamma;
    float black_lift;
    float2 pad2;
};

struct QuadVertexOut {
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
};

QuadVertexOut prezent_fullscreen_vs(uint vid : SV_VertexID) {
    static const float2 uv0[4] = {
        float2(0.0, 1.0),
        float2(1.0, 1.0),
        float2(0.0, 0.0),
        float2(1.0, 0.0)
    };
    float2 t = uv0[vid];
    float2 top_p = lerp(corners_top.xy, corners_top.zw, t.x);
    float2 bot_p = lerp(corners_bot.xy, corners_bot.zw, t.x);
    float2 norm_p = lerp(top_p, bot_p, t.y);
    float2 ndc = float2(norm_p.x * 2.0 - 1.0, 1.0 - norm_p.y * 2.0);

    QuadVertexOut o;
    o.position = float4(ndc, 0.0, 1.0);
    o.uv = float2(led_crop.x + t.x * led_crop.z, led_crop.y + t.y * led_crop.w);
    return o;
}

float edge_ramp(float dist, float width, float gamma) {
    if (width <= 0.0001 || dist >= width) return 1.0;
    float t = saturate(dist / width);
    float s = 0.5 - 0.5 * cos(t * 3.14159265);
    return pow(max(0.0, s), 1.0 / clamp(gamma, 0.5, 4.0));
}

float compute_blend_mask(float2 uv) {
    float m = 1.0;
    m *= edge_ramp(uv.x, blend_edges.x, blend_gamma);
    m *= edge_ramp(1.0 - uv.x, blend_edges.y, blend_gamma);
    m *= edge_ramp(uv.y, blend_edges.z, blend_gamma);
    m *= edge_ramp(1.0 - uv.y, blend_edges.w, blend_gamma);
    return m;
}

float4 prezent_backdrop_fs(QuadVertexOut i) : SV_Target {
    if (is_blackout > 0.5) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    float2 p = i.uv;
    float3 base = tint.rgb;
    float cyan_bloom = exp(-distance(p, float2(0.32, 0.42)) * 3.1) * 0.14;
    float coral_bloom = exp(-distance(p, float2(0.72, 0.64)) * 3.5) * 0.10;
    float3 col = base
        + float3(0.133, 0.827, 0.933) * cyan_bloom
        + float3(0.984, 0.573, 0.235) * coral_bloom;
    float blend = compute_blend_mask(p);
    col = col * blend + float3(black_lift, black_lift, black_lift) * (1.0 - blend);
    return float4(col, 1.0);
}

Texture2D layerTex : register(t0);
Texture2D uvTex    : register(t1);
SamplerState linearSamp : register(s0);

float4 prezent_layer_blit_fs(QuadVertexOut i) : SV_Target {
    float4 c = layerTex.Sample(linearSamp, i.uv);
    if (color_mode > 0.5) {
        float scale = 1.0 / ((255.0 / 8.0) * c.b + 1.0);
        float co = (c.r - 0.50196078) * scale;
        float cg = (c.g - 0.50196078) * scale;
        float y  = c.a;
        c = float4(saturate(float3(y + co - cg, y + cg, y - co - cg)), 1.0);
    }
    float blend = compute_blend_mask(i.uv);
    float alpha_scale = opacity * blend;
    return float4(c.rgb * tint.rgb * alpha_scale, c.a * alpha_scale);
}

float4 prezent_nv12_blit_fs(QuadVertexOut i) : SV_Target {
    float y_raw = layerTex.Sample(linearSamp, i.uv).r;
    float2 uv_raw = uvTex.Sample(linearSamp, i.uv).rg;
    float y  = 1.16438356 * max(0.0, y_raw - (16.0 / 255.0));
    float cb = uv_raw.x - 0.5;
    float cr = uv_raw.y - 0.5;
    float3 rgb = saturate(float3(
        y + 1.79274107 * cr,
        y - 0.21324861 * cb - 0.53290933 * cr,
        y + 2.11240179 * cb
    ));
    float blend = compute_blend_mask(i.uv);
    float alpha_scale = opacity * blend;
    return float4(rgb * tint.rgb * alpha_scale, alpha_scale);
}
)HLSL";

struct alignas(16) LayerUniforms {
    float tint[4];
    float opacity;
    float time_sec;
    float is_blackout;
    float color_mode;
    float corners_top[4];
    float corners_bot[4];
    float blend_edges[4];
    float led_crop[4];
    float blend_gamma;
    float black_lift;
    float pad2[2];
};

static_assert(sizeof(LayerUniforms) % 16 == 0, "D3D11 constant buffer must be 16-byte aligned");

void apply_warp_uniforms(LayerUniforms& u, const PrezentScreenWarpConfig& w) {
    u.corners_top[0] = w.tl_x; u.corners_top[1] = w.tl_y; u.corners_top[2] = w.tr_x; u.corners_top[3] = w.tr_y;
    u.corners_bot[0] = w.bl_x; u.corners_bot[1] = w.bl_y; u.corners_bot[2] = w.br_x; u.corners_bot[3] = w.br_y;
    u.blend_edges[0] = w.blend_left; u.blend_edges[1] = w.blend_right; u.blend_edges[2] = w.blend_top; u.blend_edges[3] = w.blend_bottom;
    u.led_crop[0] = w.led_crop_x; u.led_crop[1] = w.led_crop_y;
    u.led_crop[2] = w.led_crop_w > 0.01f ? w.led_crop_w : 1.0f;
    u.led_crop[3] = w.led_crop_h > 0.01f ? w.led_crop_h : 1.0f;
    u.blend_gamma = w.blend_gamma > 0.1f ? w.blend_gamma : 2.2f;
    u.black_lift = w.black_level_lift;
}

// Copies UTF-8 text into a fixed-size field. Text that does not fit is cut between code points,
// never inside one (the C# side decodes these fields as UTF-8).
void write_cstr(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    size_t n = std::min(cap - 1, src.size());
    if (n < src.size()) {
        // src[n] is the first byte left out: while it is a continuation byte the cut is mid-character.
        while (n > 0 && (static_cast<unsigned char>(src[n]) & 0xC0) == 0x80) --n;
    }
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string wide_to_utf8(const wchar_t* wide) {
    if (!wide || wide[0] == L'\0') return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(const char* utf8) {
    if (!utf8 || utf8[0] == '\0') return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out.data(), len);
    return out;
}

// Windows N / KN editions have no Media Foundation until the Media Feature Pack is installed. The
// engine delay-loads these DLLs (engine/CMakeLists.txt), so a missing one only matters at the first
// call into it, where it would end the process: this probe is what every such call is guarded by
// (PrezentRenderer::mf_started). The modules stay loaded for the life of the process on purpose.
bool media_foundation_present() {
    static const bool present = [] {
        for (const wchar_t* dll : {L"mfplat.dll", L"mfreadwrite.dll", L"mf.dll"}) {
            if (!LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) return false;
        }
        return true;
    }();
    return present;
}

// Every path handed over by the core is UTF-8. MSVC converts a narrow std::string through the ANSI
// code page when it builds a path, which throws or opens the wrong file for names like "あ.jpg".
std::filesystem::path path_from_utf8(const std::string& utf8) {
    return std::filesystem::path(utf8_to_wide(utf8.c_str()));
}

void log_line(const char* message) {
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
}

void log_caught(const char* func) {
    OutputDebugStringA("[prezent-engine] ");
    OutputDebugStringA(func);
    OutputDebugStringA(": caught exception\n");
}

// Notices name the file, not its folder: D:/Media/Welcome Loop.mp4 -> "Welcome Loop.mp4" (quotes included).
std::string quoted_file_name(const std::string& path) {
    const size_t slash = path.find_last_of("\\/");
    return "\"" + (slash == std::string::npos ? path : path.substr(slash + 1)) + "\"";
}

// Operator-facing problems (prezent_render_get_last_notice). The host polls a serial plus the latest
// text, so a notice it has not read yet is never overwritten: later ones wait their turn and a burst
// (device lost, then restored) reaches the operator in order.
class NoticeBoard {
public:
    // One notice per occurrence. `key` names the condition ("camera-open", "media"): while it stays
    // raised, raising it again posts nothing, so a check that runs every frame cannot flood the
    // operator. clear() re-arms it once the condition is over.
    void raise(const char* key, std::string text) {
        std::lock_guard<std::mutex> lk(mu_);
        if (raised_.insert(key).second) push(std::move(text));
    }

    // Returns whether the condition had been raised.
    bool clear(const char* key) {
        std::lock_guard<std::mutex> lk(mu_);
        return raised_.erase(key) != 0;
    }

    // For an event that is reported from the one place it happens.
    void post(std::string text) {
        std::lock_guard<std::mutex> lk(mu_);
        push(std::move(text));
    }

    // Returns the serial of the notice copied to `out` (0 = nothing reported yet).
    uint32_t read(char* out, size_t cap) {
        std::lock_guard<std::mutex> lk(mu_);
        if (current_read_ && !pending_.empty()) {
            current_ = std::move(pending_.front());
            pending_.pop_front();
            current_read_ = false;
            if (++serial_ == 0) serial_ = 1;
        }
        if (out && cap > 0) {
            write_cstr(out, cap, current_);
            current_read_ = true;
        }
        return serial_;
    }

private:
    void push(std::string text) {   // mu_ held
        log_line(("[prezent-engine] notice: " + text).c_str());
        if (pending_.size() >= 16) pending_.pop_front();   // nobody is reading: keep the newest
        pending_.push_back(std::move(text));
    }

    std::mutex mu_;
    std::unordered_set<std::string> raised_;
    std::deque<std::string> pending_;
    std::string current_;
    uint32_t serial_ = 0;
    bool current_read_ = true;   // "nothing published yet" counts as read
};

// Length-bounded view of a fixed-size C string field (never reads past the array).
template <size_t N>
std::string_view fixed_str(const char (&buf)[N]) {
    const void* nul = std::memchr(buf, 0, N);
    return std::string_view(buf, nul ? static_cast<size_t>(static_cast<const char*>(nul) - buf) : N);
}

uint64_t fnv1a64(const char* data, size_t len) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<unsigned char>(data[i]);
        h *= 1099511628211ull;
    }
    return h;
}

std::wstring hex64(uint64_t v) {
    static const wchar_t digits[] = L"0123456789abcdef";
    std::wstring s(16, L'0');
    for (size_t i = 16; i-- > 0;) {
        s[i] = digits[v & 0xF];
        v >>= 4;
    }
    return s;
}

bool has_ext(const std::string& path, std::initializer_list<const char*> exts) {
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = path.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* e : exts) {
        if (ext == e) return true;
    }
    return false;
}

const char* vendor_name_from_pci(UINT vendor_id, bool is_software) {
    if (is_software || vendor_id == 0x1414) return "Microsoft WARP";
    switch (vendor_id) {
        case 0x10DE: return "NVIDIA";
        case 0x1002:
        case 0x1022: return "AMD";
        case 0x8086: return "Intel";
        case 0x5143: return "Qualcomm";
        default:     return "Hardware GPU";
    }
}

const char* gpu_family_from_pci(UINT vendor_id, bool is_software) {
    if (is_software || vendor_id == 0x1414) return "D3D11 WARP (Software Fallback)";
    switch (vendor_id) {
        case 0x10DE: return "D3D11 FL 11_1 (NVIDIA NVDEC/NVENC)";
        case 0x1002:
        case 0x1022: return "D3D11 FL 11_1 (AMD VCN/AMF)";
        case 0x8086: return "D3D11 FL 11_1 (Intel Quick Sync / Xe)";
        case 0x5143: return "D3D11 FL 11_1 (Qualcomm Adreno)";
        default:     return "D3D11 FL 11_1 (DXVA Hardware)";
    }
}

struct EnumeratedDxgiAdapter {
    ComPtr<IDXGIAdapter1> adapter;
    PrezentGpuAdapterInfo info{};
};

std::vector<EnumeratedDxgiAdapter> enumerate_dxgi_adapters(IDXGIFactory1* factory1) {
    std::vector<EnumeratedDxgiAdapter> list;
    if (!factory1) return list;

    ComPtr<IDXGIFactory6> factory6;
    const bool has_f6 = SUCCEEDED(factory1->QueryInterface(IID_PPV_ARGS(&factory6)));

    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        HRESULT hr = has_f6
            ? factory6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter))
            : factory1->EnumAdapters1(i, &adapter);
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(hr) || !adapter) continue;

        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) continue;

        const bool is_sw = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 || desc.VendorId == 0x1414;
        EnumeratedDxgiAdapter entry;
        entry.adapter = adapter;
        entry.info.adapter_index = static_cast<int32_t>(list.size());
        entry.info.vendor_id = desc.VendorId;
        entry.info.device_id = desc.DeviceId;
        entry.info.dedicated_vram_mb = static_cast<uint64_t>(desc.DedicatedVideoMemory) / (1024ULL * 1024ULL);
        entry.info.shared_memory_mb = static_cast<uint64_t>(desc.SharedSystemMemory) / (1024ULL * 1024ULL);
        entry.info.is_hardware_accelerated = is_sw ? 0 : 1;
        entry.info.is_unified_memory = (!is_sw && entry.info.dedicated_vram_mb < 512 && entry.info.shared_memory_mb >= 1024) ? 1 : 0;
        entry.info.is_high_performance = (!is_sw && (list.empty() || entry.info.dedicated_vram_mb >= 1024)) ? 1 : 0;
        entry.info.supports_hw_video_decode = is_sw ? 0 : 1;
        entry.info.supports_hw_video_encode = 0;   // this backend has no encoder (program recording is not implemented)
        entry.info.supports_bc_hap_textures = 1;
        entry.info.supports_nv12_zero_copy = is_sw ? 0 : 1;
        write_cstr(entry.info.name, sizeof(entry.info.name), wide_to_utf8(desc.Description));
        write_cstr(entry.info.vendor, sizeof(entry.info.vendor), vendor_name_from_pci(desc.VendorId, is_sw));
        write_cstr(entry.info.backend, sizeof(entry.info.backend), "Direct3D 11.1");
        write_cstr(entry.info.gpu_family, sizeof(entry.info.gpu_family), gpu_family_from_pci(desc.VendorId, is_sw));
        list.push_back(std::move(entry));
    }
    return list;
}

struct DisplayTarget {
    RECT bounds{};
    std::wstring device_name;   // e.g. \\.\DISPLAY2: identifies the monitor across mode changes, unlike its enumeration index
    bool is_primary = false;
};

BOOL CALLBACK enum_monitors_proc(HMONITOR monitor, HDC, LPRECT, LPARAM lparam) {
    auto* list = reinterpret_cast<std::vector<DisplayTarget>*>(lparam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(monitor, &mi)) {
        try {
            list->push_back(DisplayTarget{mi.rcMonitor, mi.szDevice, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0});
        } catch (...) {
            return FALSE;   // never let an exception unwind through a Win32 callback
        }
    }
    return TRUE;
}

// "\\.\DISPLAY12" -> 12 (0 when the name carries no number). This is the display id the C API reports.
uint32_t display_number(const std::wstring& device_name) {
    uint32_t n = 0;
    for (const wchar_t c : device_name) {
        n = (c >= L'0' && c <= L'9') ? n * 10 + static_cast<uint32_t>(c - L'0') : 0;   // only the trailing digits count
    }
    return n;
}

// The attached displays, in the order the C API's display_index counts them: the primary first, then
// by device number. Everything that looks at displays (opening the output, following a display change,
// the output status, the display list) goes through here, so an index means the same display to all of
// them for as long as the set of displays is unchanged. EnumDisplayMonitors promises no order itself.
std::vector<DisplayTarget> enumerate_monitors() {
    std::vector<DisplayTarget> monitors;
    EnumDisplayMonitors(nullptr, nullptr, enum_monitors_proc, reinterpret_cast<LPARAM>(&monitors));
    std::sort(monitors.begin(), monitors.end(), [](const DisplayTarget& a, const DisplayTarget& b) {
        if (a.is_primary != b.is_primary) return a.is_primary;
        const uint32_t na = display_number(a.device_name), nb = display_number(b.device_name);
        return na != nb ? na < nb : a.device_name < b.device_name;
    });
    return monitors;
}

// The monitor's own name ("DELL U2720Q", "EPSON PJ") for a GDI device name, or empty when Windows has
// none (most built-in panels, some projectors).
std::wstring monitor_friendly_name(const std::wstring& device_name) {
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    // The display set can change between asking for the sizes and asking for the data: try again then.
    for (int attempt = 0;; ++attempt) {
        UINT32 path_count = 0, mode_count = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS ||
            path_count == 0 || mode_count == 0) {
            return {};
        }
        paths.resize(path_count);
        modes.resize(mode_count);
        const LONG rc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr);
        if (rc == ERROR_SUCCESS) {
            paths.resize(path_count);
            break;
        }
        if (rc != ERROR_INSUFFICIENT_BUFFER || attempt >= 2) return {};
    }
    for (const DISPLAYCONFIG_PATH_INFO& path : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = path.sourceInfo.adapterId;
        source.header.id = path.sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || device_name != source.viewGdiDeviceName) continue;

        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = path.targetInfo.adapterId;
        target.header.id = path.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS && target.monitorFriendlyDeviceName[0] != L'\0') {
            // Bounded: the field is a fixed array that the API is not required to terminate.
            const wchar_t* name = target.monitorFriendlyDeviceName;
            return std::wstring(name, wcsnlen(name, ARRAYSIZE(target.monitorFriendlyDeviceName)));
        }
    }
    return {};
}

// What the operator sees for a display: its friendly name, or the device name when it has none.
std::string display_label(const std::wstring& device_name) {
    const std::wstring friendly = monitor_friendly_name(device_name);
    return wide_to_utf8(friendly.empty() ? device_name.c_str() : friendly.c_str());
}

bool upload_hap_packet_to_d3d11(
    ID3D11Device* device,
    std::span<const uint8_t> hap_packet,
    uint32_t width,
    uint32_t height,
    ComPtr<ID3D11Texture2D>& out_tex,
    ComPtr<ID3D11ShaderResourceView>& out_srv,
    bool& out_is_ycocg) {
    out_tex.Reset();
    out_srv.Reset();
    out_is_ycocg = false;
    if (!device || width == 0 || height == 0 || (width % 4) != 0 || (height % 4) != 0) return false;
    prezent::media::HapDecodedFrame decoded;
    if (!prezent::media::hap_unpack_frame(hap_packet, decoded)) return false;

    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    UINT block_bytes = 0;
    if (decoded.format == prezent::media::HapTextureFormat::Dxt1Rgb) {
        fmt = DXGI_FORMAT_BC1_UNORM;
        block_bytes = 8;
    } else if (decoded.format == prezent::media::HapTextureFormat::Dxt5Rgba ||
               decoded.format == prezent::media::HapTextureFormat::Dxt5YCoCg) {
        fmt = DXGI_FORMAT_BC3_UNORM;
        block_bytes = 16;
        out_is_ycocg = (decoded.format == prezent::media::HapTextureFormat::Dxt5YCoCg);
    } else {
        return false;
    }

    const UINT blocks_x = width / 4;
    const UINT blocks_y = height / 4;
    if (decoded.dxt_blocks.size() < static_cast<size_t>(blocks_x) * blocks_y * block_bytes) return false;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = fmt;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = decoded.dxt_blocks.data();
    init.SysMemPitch = blocks_x * block_bytes;

    if (FAILED(device->CreateTexture2D(&desc, &init, &out_tex))) return false;
    if (FAILED(device->CreateShaderResourceView(out_tex.Get(), nullptr, &out_srv))) {
        out_tex.Reset();
        return false;
    }
    return true;
}

struct LoadedD3D11Still {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    uint32_t width = 0;
    uint32_t height = 0;
    size_t vram_bytes = 0;
    bool is_ycocg = false;
    bool subsampled = false;
};

// WIC Hardware-Subsampled Giant Image Loader:
// Inspects native dimensions first, then inserts IWICBitmapScaler (Fant) before CopyPixels
// so 50-150+ MP photos / ultra-wide LED graphics decode cleanly within GPU budget (<=4096 px, or <=8192 px ultra-wide)
// without ever allocating a 400 MB intermediate bitmap or exceeding D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION!
bool load_still_image_to_d3d11(
    ID3D11Device* device,
    const std::string& path,
    LoadedD3D11Still& out) {
    out = LoadedD3D11Still{};
    if (!device || path.empty()) return false;

    const std::wstring wpath = utf8_to_wide(path.c_str());
    if (wpath.empty()) return false;

    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(wpath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;

    UINT src_w = 0, src_h = 0;
    if (FAILED(frame->GetSize(&src_w, &src_h)) || src_w == 0 || src_h == 0) return false;

    const UINT min_dim = std::min(src_w, src_h);
    const UINT max_dim = std::max(src_w, src_h);
    const bool is_ultrawide = (min_dim > 0) && (static_cast<double>(max_dim) / static_cast<double>(min_dim) >= 2.5);
    const UINT max_allowed = std::min<UINT>(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION, is_ultrawide ? 8192u : 4096u);

    ComPtr<IWICBitmapSource> source = frame;
    UINT w = src_w;
    UINT h = src_h;
    bool subsampled = false;
    if (max_dim > max_allowed) {
        const double scale = static_cast<double>(max_allowed) / static_cast<double>(max_dim);
        w = std::max<UINT>(1u, static_cast<UINT>(src_w * scale + 0.5));
        h = std::max<UINT>(1u, static_cast<UINT>(src_h * scale + 0.5));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeFant))) {
            source = scaler;
            subsampled = true;
        } else {
            return false;
        }
    }

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(&conv))) return false;
    if (FAILED(conv->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }

    if (FAILED(conv->GetSize(&w, &h)) || w == 0 || h == 0 || w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
        return false;
    }

    const size_t total_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
    std::vector<uint8_t> pixels(total_bytes);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(pixels.size()), pixels.data()))) return false;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels.data();
    init.SysMemPitch = w * 4;

    if (FAILED(device->CreateTexture2D(&desc, &init, &out.tex))) return false;
    if (FAILED(device->CreateShaderResourceView(out.tex.Get(), nullptr, &out.srv))) {
        out.tex.Reset();
        return false;
    }
    out.width = w;
    out.height = h;
    out.vram_bytes = total_bytes;
    out.subsampled = subsampled;
    return true;
}

bool load_hap_file_to_d3d11(
    ID3D11Device* device,
    const std::string& path,
    LoadedD3D11Still& out) {
    out = LoadedD3D11Still{};
    if (!device || path.empty()) return false;
    const std::filesystem::path fs_path = path_from_utf8(path);
    std::error_code ec;
    const uint64_t fsize = std::filesystem::file_size(fs_path, ec);
    if (ec || fsize < 12 || fsize > (256ULL * 1024ULL * 1024ULL)) return false;

    std::ifstream f(fs_path, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> bytes(static_cast<size_t>(fsize));
    f.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(fsize));
    if (static_cast<uint64_t>(f.gcount()) != fsize) return false;

    const uint32_t w = static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
                       (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
    const uint32_t h = static_cast<uint32_t>(bytes[4]) | (static_cast<uint32_t>(bytes[5]) << 8) |
                       (static_cast<uint32_t>(bytes[6]) << 16) | (static_cast<uint32_t>(bytes[7]) << 24);
    if (!upload_hap_packet_to_d3d11(
            device, std::span<const uint8_t>(bytes.data() + 8, bytes.size() - 8),
            w, h, out.tex, out.srv, out.is_ycocg)) {
        return false;
    }
    out.width = w;
    out.height = h;
    out.vram_bytes = static_cast<size_t>(w) * static_cast<size_t>(h);
    return true;
}

bool upload_rgba_texture(
    ID3D11Device* device,
    const uint8_t* rgba,
    uint32_t w,
    uint32_t h,
    ComPtr<ID3D11Texture2D>& out_tex,
    ComPtr<ID3D11ShaderResourceView>& out_srv) {
    out_tex.Reset();
    out_srv.Reset();
    if (!device || !rgba || w == 0 || h == 0) return false;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgba;
    init.SysMemPitch = w * 4;

    if (FAILED(device->CreateTexture2D(&desc, &init, &out_tex))) return false;
    if (FAILED(device->CreateShaderResourceView(out_tex.Get(), nullptr, &out_srv))) {
        out_tex.Reset();
        return false;
    }
    return true;
}

// Bumped whenever Windows reports a display change; the renderer re-places its audience window
// the next time it presents.
std::atomic<uint32_t> g_display_epoch{0};

LRESULT CALLBACK audience_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            // The renderer owns this window. Alt+F4 or a stray WM_CLOSE must not destroy the HWND
            // behind its back (it would keep presenting to a dead window).
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;   // a click on the projector must not take focus from the operator
        case WM_DISPLAYCHANGE:
            g_display_epoch.fetch_add(1, std::memory_order_relaxed);
            break;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool ensure_window_class_registered() {
    static bool registered = false;
    if (registered) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = audience_wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kAudienceWindowClass;
    registered = (RegisterClassExW(&wc) != 0) || (GetLastError() == ERROR_CLASS_ALREADY_EXISTS);
    return registered;
}


int64_t file_mtime_ns(const std::string& path) {
    std::error_code ec;
    const auto ft = std::filesystem::last_write_time(path_from_utf8(path), ec);
    if (ec) return 0;
    return static_cast<int64_t>(ft.time_since_epoch().count());
}

// Shared between a worker thread and its owner. The worker co-owns it (shared_ptr) and never touches
// the renderer, so an owner that cannot wait any longer may abandon the thread safely.
struct WorkerSignal {
    std::mutex mu;
    std::condition_variable cv;
    bool stop = false;
    bool done = false;
};

// Last thing a worker does.
void mark_worker_done(WorkerSignal& signal) {
    {
        std::lock_guard<std::mutex> lk(signal.mu);
        signal.done = true;
    }
    signal.cv.notify_all();
}

// Asks a worker to stop and waits a bounded time for it. A worker stuck inside a blocking decode or
// file read (dead network share, hung camera driver) is detached instead of freezing the UI thread.
// Returns false when the thread had to be abandoned.
bool stop_worker(std::thread& thread, WorkerSignal& signal, std::chrono::milliseconds limit) {
    if (!thread.joinable()) return true;
    bool finished = false;
    {
        std::unique_lock<std::mutex> lk(signal.mu);
        signal.stop = true;
        signal.cv.notify_all();
        finished = signal.cv.wait_for(lk, limit, [&signal] { return signal.done; });
    }
    if (finished) {
        thread.join();
    } else {
        thread.detach();
        log_line("[prezent-engine] worker did not stop in time; abandoned");
    }
    return finished;
}

// Returns false when stop was requested before `when`.
bool worker_sleep_until(WorkerSignal& signal, std::chrono::steady_clock::time_point when) {
    std::unique_lock<std::mutex> lk(signal.mu);
    return !signal.cv.wait_until(lk, when, [&signal] { return signal.stop; });
}

// How the frames a reader delivers are laid out. Built on the reader thread from the reader's current
// media type and handed over together with each frame, so a mid-stream format change (a decoder that
// learns the real size from the first frame, a camera switching mode) is never applied to the wrong frame.
struct FrameFormat {
    DXGI_FORMAT pixel = DXGI_FORMAT_UNKNOWN;   // NV12, P010, or B8G8R8A8_UNORM for RGB32 (alpha undefined)
    uint32_t coded_w = 0;                      // size of the image held by a buffer, padding included
    uint32_t coded_h = 0;
    uint32_t crop_x = 0;                       // the part of it that is picture: 1080p H.264 is coded as
    uint32_t crop_y = 0;                       // 1920x1088 and the last 8 rows must not reach the screen
    uint32_t crop_w = 0;
    uint32_t crop_h = 0;
    LONG stride = 0;                           // system-memory buffers: bytes per row, negative = bottom-up
    double fps = 0.0;
    LONGLONG frame_duration_100ns = 166667;
};

// False when the reader's output is not something the compositor can draw.
bool read_frame_format(IMFSourceReader* reader, FrameFormat& out) {
    ComPtr<IMFMediaType> type;
    if (FAILED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &type)) || !type) return false;
    GUID sub{};
    if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &sub))) return false;

    FrameFormat f;
    LONG pixel_bytes = 1;   // per luma sample / BGRA pixel
    if (sub == MFVideoFormat_NV12) {
        f.pixel = DXGI_FORMAT_NV12;
    } else if (sub == MFVideoFormat_P010) {
        f.pixel = DXGI_FORMAT_P010;
        pixel_bytes = 2;
    } else if (sub == MFVideoFormat_RGB32) {
        f.pixel = DXGI_FORMAT_B8G8R8A8_UNORM;
        pixel_bytes = 4;
    } else {
        return false;
    }

    UINT32 w = 0, h = 0;
    if (FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h)) || w == 0 || h == 0 ||
        w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
        return false;
    }
    f.coded_w = w;
    f.coded_h = h;
    f.crop_w = w;
    f.crop_h = h;
    MFVideoArea area{};
    if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof(area), nullptr)) &&
        area.OffsetX.value >= 0 && area.OffsetY.value >= 0 && area.Area.cx > 0 && area.Area.cy > 0 &&
        static_cast<uint64_t>(area.OffsetX.value) + static_cast<uint64_t>(area.Area.cx) <= w &&
        static_cast<uint64_t>(area.OffsetY.value) + static_cast<uint64_t>(area.Area.cy) <= h) {
        f.crop_x = static_cast<uint32_t>(area.OffsetX.value);
        f.crop_y = static_cast<uint32_t>(area.OffsetY.value);
        f.crop_w = static_cast<uint32_t>(area.Area.cx);
        f.crop_h = static_cast<uint32_t>(area.Area.cy);
    }

    // Rows in a system-memory buffer are `stride` bytes apart, which can be more than the width and,
    // for RGB, negative (a bottom-up image). The media type says which; failing that Media Foundation
    // computes its default for the format; failing that the rows are assumed packed and top-down.
    const LONG packed = static_cast<LONG>(w) * pixel_bytes;
    UINT32 stride_attr = 0;
    LONG stride = 0;
    if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride_attr))) {
        stride = static_cast<LONG>(static_cast<INT32>(stride_attr));   // stored as the bits of a signed value
    } else if (FAILED(MFGetStrideForBitmapInfoHeader(sub.Data1, w, &stride))) {
        stride = 0;
    }
    const int64_t magnitude = stride < 0 ? -static_cast<int64_t>(stride) : static_cast<int64_t>(stride);
    if (magnitude < packed || magnitude > static_cast<int64_t>(packed) * 4 + 4096) stride = packed;
    if (stride < 0 && f.pixel != DXGI_FORMAT_B8G8R8A8_UNORM) stride = packed;   // only RGB is ever bottom-up
    f.stride = stride;

    UINT32 fps_n = 0, fps_d = 0;
    f.fps = (SUCCEEDED(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &fps_n, &fps_d)) && fps_n > 0 && fps_d > 0)
        ? static_cast<double>(fps_n) / static_cast<double>(fps_d)
        : 60.0;
    f.frame_duration_100ns = std::clamp<LONGLONG>(static_cast<LONGLONG>(10000000.0 / f.fps), 41666, 10000000);
    out = f;
    return true;
}

bool select_output_type(IMFSourceReader* reader, const GUID& subtype) {
    ComPtr<IMFMediaType> type;
    if (FAILED(MFCreateMediaType(&type)) ||
        FAILED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) ||
        FAILED(type->SetGUID(MF_MT_SUBTYPE, subtype))) {
        return false;
    }
    return SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, type.Get()));
}

// What a reader thread is asked to open. It owns its copy, including the reference on the device manager.
struct FrameSourceRequest {
    bool camera = false;                         // false: the video file at `path`, looped
    std::wstring path;
    ComPtr<IMFDXGIDeviceManager> dxgi_manager;   // null: decode / convert in software
    bool prefer_10bit = false;
    bool hw_decode = true;
};

// Creating a source reader blocks for as long as the disk, network share or codec takes (seconds on a
// dead share): reader thread only, never the UI thread.
bool open_video_reader(const FrameSourceRequest& req, ComPtr<IMFSourceReader>& reader, FrameFormat& format) {
    const bool hw = req.hw_decode && req.dxgi_manager;
    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 4)) ||
        FAILED(attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, req.hw_decode ? TRUE : FALSE)) ||
        FAILED(attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE)) ||
        FAILED(attrs->SetUINT32(MF_LOW_LATENCY, TRUE)) ||
        (hw && FAILED(attrs->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, req.dxgi_manager.Get())))) {
        return false;
    }
    if (FAILED(MFCreateSourceReaderFromURL(req.path.c_str(), attrs.Get(), &reader)) || !reader) return false;

    // Only the picture is read. A selected stream that nobody reads (the sound track) would be
    // buffered inside the reader for the whole clip.
    const DWORD video = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    if (FAILED(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE)) ||
        FAILED(reader->SetStreamSelection(video, TRUE))) {
        return false;   // also: a file with no video stream
    }

    // Prefer 10-bit P010 for 10-bit sources when enabled, then NV12, then RGB32.
    bool chosen = false;
    if (req.prefer_10bit) {
        ComPtr<IMFMediaType> native_type;
        GUID native_sub{};
        if (SUCCEEDED(reader->GetNativeMediaType(video, 0, &native_type)) && native_type &&
            SUCCEEDED(native_type->GetGUID(MF_MT_SUBTYPE, &native_sub)) &&
            (native_sub == MFVideoFormat_HEVC || native_sub == MFVideoFormat_P010)) {
            chosen = select_output_type(reader.Get(), MFVideoFormat_P010);
        }
    }
    if (!chosen) chosen = select_output_type(reader.Get(), MFVideoFormat_NV12);
    if (!chosen) chosen = select_output_type(reader.Get(), MFVideoFormat_RGB32);
    return chosen && read_frame_format(reader.Get(), format);
}

// Activating a capture device blocks while its driver starts (seconds for some devices): reader thread
// only. On failure the caller still owns `source` and shuts it down.
bool open_camera_reader(const FrameSourceRequest& req, ComPtr<IMFMediaSource>& source,
                        ComPtr<IMFSourceReader>& reader, FrameFormat& format) {
    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 1)) ||
        FAILED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))) {
        return false;
    }
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    if (FAILED(MFEnumDeviceSources(attrs.Get(), &devices, &count)) || !devices) return false;
    HRESULT hr = E_FAIL;
    if (count > 0) hr = devices[0]->ActivateObject(IID_PPV_ARGS(&source));
    for (UINT32 i = 0; i < count; ++i) devices[i]->Release();
    CoTaskMemFree(devices);
    if (FAILED(hr) || !source) return false;

    ComPtr<IMFAttributes> reader_attrs;
    if (FAILED(MFCreateAttributes(&reader_attrs, 3)) ||
        FAILED(reader_attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE)) ||
        FAILED(reader_attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE)) ||
        (req.dxgi_manager && FAILED(reader_attrs->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, req.dxgi_manager.Get())))) {
        return false;
    }
    if (FAILED(MFCreateSourceReaderFromMediaSource(source.Get(), reader_attrs.Get(), &reader)) || !reader) return false;
    if (!select_output_type(reader.Get(), MFVideoFormat_NV12) && !select_output_type(reader.Get(), MFVideoFormat_RGB32)) return false;
    return read_frame_format(reader.Get(), format);
}

struct FrameReaderState : WorkerSignal {
    bool opened = false;                 // the source is open; frames follow
    ComPtr<IMFMediaSource> source;       // camera, while open: lets the owner interrupt a blocked read
    ComPtr<IMFSample> latest;            // newest decoded frame the renderer has not taken yet
    FrameFormat latest_format;           // layout of `latest`
    std::atomic<uint64_t> dropped{0};
};

// IMFSourceReader::ReadSample is synchronous: it blocks for as long as the file, network share or
// camera takes. It therefore runs here, on a worker, and the UI thread only ever picks up the
// newest finished frame.
//   paced_loop = true : a video file, looped, each frame released at its presentation time
//                       (exact 1.0x speed whatever the display refresh rate)
//   paced_loop = false: a live source, each frame published as soon as it arrives
void frame_reader_loop(FrameReaderState& st, IMFSourceReader* reader, bool paced_loop, FrameFormat format) {
    using clock = std::chrono::steady_clock;
    using hns = std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>;   // Media Foundation's 100 ns units
    const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

    bool clock_started = false;
    clock::time_point start{};
    clock::time_point resume_at{};   // when the frame after the last one read is due
    LONGLONG first_pts = 0;
    int late_run = 0;
    int failures = 0;
    bool frame_since_seek = false;

    for (;;) {
        {
            std::lock_guard<std::mutex> lk(st.mu);
            if (st.stop) return;
        }

        DWORD flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> sample;
        const HRESULT hr = reader->ReadSample(stream, 0, nullptr, &flags, &ts, &sample);

        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR) != 0) {
            // A dead file or an unplugged camera: give up after a few tries instead of spinning.
            if (++failures >= 5) return;
            if (!worker_sleep_until(st, clock::now() + std::chrono::milliseconds(100))) return;
            continue;
        }
        if ((flags & (MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED | MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED)) != 0) {
            // From this sample on the frames have another size or layout. Give up if it is one the
            // compositor cannot draw.
            if (!read_frame_format(reader, format)) return;
        }
        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
            if (!paced_loop) return;                              // a live source ended
            if (!frame_since_seek && ++failures >= 5) return;     // nothing decodable in the file
            PROPVARIANT zero{};
            zero.vt = VT_I8;
            zero.hVal.QuadPart = 0;
            if (FAILED(reader->SetCurrentPosition(GUID_NULL, zero))) return;
            frame_since_seek = false;
            clock_started = false;
            continue;
        }
        if (!sample) continue;   // stream tick or format notification without a frame
        failures = 0;
        frame_since_seek = true;

        if (paced_loop) {
            const auto now = clock::now();
            if (!clock_started) {
                clock_started = true;
                // After the loop seek, the first frame waits until the last one has had its full time.
                start = std::max(now, resume_at);
                first_pts = ts;
                late_run = 0;
            }
            const auto due = std::chrono::time_point_cast<clock::duration>(start + hns(ts - first_pts));
            resume_at = due + std::chrono::duration_cast<clock::duration>(hns(format.frame_duration_100ns));
            if (now > due + hns(format.frame_duration_100ns * 2)) {
                if (late_run < 3) {
                    // More than two frames behind after a hitch: skip ahead to catch up.
                    ++late_run;
                    st.dropped.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                // Decoding cannot keep up at all: restart the clock here rather than drop for ever.
                start = now;
                first_pts = ts;
                late_run = 0;
            } else {
                late_run = 0;
                if (!worker_sleep_until(st, due)) return;
            }
        }

        std::lock_guard<std::mutex> lk(st.mu);
        if (st.stop) return;
        st.latest.Swap(sample);   // the frame it replaces is released after the lock is dropped
        st.latest_format = format;
    }
}

void frame_reader_main(std::shared_ptr<FrameReaderState> st, FrameSourceRequest req) {
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        ComPtr<IMFMediaSource> source;
        ComPtr<IMFSourceReader> reader;
        try {
            FrameFormat format;
            const bool ok = req.camera
                ? open_camera_reader(req, source, reader, format)
                : open_video_reader(req, reader, format);
            bool run = false;
            {
                std::lock_guard<std::mutex> lk(st->mu);
                // Stopped while it was still opening: nobody wants the frames any more.
                if (ok && !st->stop) {
                    st->source = source;
                    st->opened = true;
                    run = true;
                }
            }
            if (run) frame_reader_loop(*st, reader.Get(), !req.camera, format);
        } catch (...) {
            log_caught("frame reader thread");
        }
        {
            std::lock_guard<std::mutex> lk(st->mu);
            st->source.Reset();
            st->latest.Reset();
        }
        // A capture device that is released without Shutdown stays claimed (and its light stays on).
        if (source) source->Shutdown();
        reader.Reset();
        source.Reset();
        req.dxgi_manager.Reset();
    }
    if (SUCCEEDED(co_hr)) CoUninitialize();
    mark_worker_done(*st);
}

struct FrameReader {
    enum class Status { Idle, Opening, Running, OpenFailed, Ended };

    std::shared_ptr<FrameReaderState> state;
    std::thread thread;

    // Must be stopped (or never started) when called. Returns at once: the source is opened on the new
    // thread, and status() / take_latest() report how it went.
    void start(FrameSourceRequest req) {
        auto st = std::make_shared<FrameReaderState>();
        thread = std::thread(frame_reader_main, st, std::move(req));
        state = std::move(st);
    }

    // Returns false when the thread had to be abandoned (see stop_worker).
    bool stop() {
        if (!state) return true;
        ComPtr<IMFMediaSource> source;
        bool opened = false;
        {
            std::lock_guard<std::mutex> lk(state->mu);
            state->stop = true;   // set before `source` is read: the worker publishes it only while this is clear
            source = state->source;
            opened = state->opened;
        }
        if (source) source->Shutdown();   // makes a camera read the worker is blocked in return at once
        // A source that is still being opened cannot be interrupted, and may take seconds: the UI
        // thread does not wait for that.
        const bool clean = stop_worker(thread, *state, std::chrono::milliseconds(opened ? 500 : 50));
        state.reset();
        return clean;
    }

    Status status() const {
        if (!state) return Status::Idle;
        std::lock_guard<std::mutex> lk(state->mu);
        if (state->done) return state->opened ? Status::Ended : Status::OpenFailed;
        return state->opened ? Status::Running : Status::Opening;
    }

    // The newest frame not taken yet (null if none) and how it is laid out.
    ComPtr<IMFSample> take_latest(FrameFormat& format) {
        ComPtr<IMFSample> sample;
        if (state) {
            std::lock_guard<std::mutex> lk(state->mu);
            sample.Swap(state->latest);
            if (sample) format = state->latest_format;
        }
        return sample;
    }

    uint64_t dropped() const {
        return state ? state->dropped.load(std::memory_order_relaxed) : 0;
    }
};

// Background decode of large stills / HAP frames (a 100 MP WIC decode takes seconds).
struct MediaLoadJob {
    uint64_t gen = 0;
    std::string path;
    bool is_hap = false;
    ComPtr<ID3D11Device> dev;
};

struct MediaLoadResult {
    uint64_t gen = 0;
    std::string path;
    int64_t mtime_ns = 0;
    bool is_hap = false;
    LoadedD3D11Still still;   // empty when the load failed
};

struct MediaLoaderState : WorkerSignal {
    uint64_t current_gen = 0;             // results for any other generation are thrown away
    std::optional<MediaLoadJob> job;
    std::optional<MediaLoadResult> result;
};

void media_loader_main(std::shared_ptr<MediaLoaderState> st) {
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try {
        for (;;) {
            MediaLoadJob job;
            {
                std::unique_lock<std::mutex> lk(st->mu);
                st->cv.wait(lk, [&st] { return st->stop || st->job.has_value(); });
                if (st->stop) break;
                job = std::move(*st->job);
                st->job.reset();
                if (job.gen != st->current_gen) continue;   // superseded before it started
            }

            MediaLoadResult res;
            res.gen = job.gen;
            res.is_hap = job.is_hap;
            // A failed or throwing load (corrupt file, out of memory on a huge image) must still
            // publish a result, or the renderer would wait for it for ever.
            try {
                res.mtime_ns = file_mtime_ns(job.path);
                const bool ok = job.is_hap
                    ? load_hap_file_to_d3d11(job.dev.Get(), job.path, res.still)
                    : load_still_image_to_d3d11(job.dev.Get(), job.path, res.still);
                if (!ok) res.still = LoadedD3D11Still{};
            } catch (...) {
                log_caught("media loader");
                res.still = LoadedD3D11Still{};
            }
            res.path = std::move(job.path);
            job.dev.Reset();

            std::lock_guard<std::mutex> lk(st->mu);
            if (st->current_gen == res.gen) st->result = std::move(res);
        }
    } catch (...) {
        log_caught("media loader thread");
    }
    if (SUCCEEDED(co_hr)) CoUninitialize();
    mark_worker_done(*st);
}

} // namespace

// No C++ exception may cross the C ABI (the callers are C# and Swift, where it is a crash): every
// exported function below is a function-try-block ending in this handler.
#define PREZENT_ABI_CATCH(name, result) \
    catch (...) {                       \
        log_caught(name);               \
        return result;                  \
    }

// The texture(s) a video or camera frame is drawn from.
//  - Decoder surface on this device (DXVA): copied GPU-to-GPU into one texture of the same format.
//  - System-memory frame (software decode / conversion): copied row by row into CPU-writable textures,
//    BGRA or one texture per plane, so no driver has to support uploads into a planar format.
struct D3D11VideoSurface {
    ComPtr<ID3D11Texture2D> gpu_tex;       // the surface copy, or the BGRA / luma plane of a software frame
    ComPtr<ID3D11Texture2D> chroma_tex;    // software NV12 / P010 frames only
    ComPtr<ID3D11ShaderResourceView> y_or_bgra_srv;
    ComPtr<ID3D11ShaderResourceView> uv_srv;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint32_t width = 0;
    uint32_t height = 0;
    bool cpu_planes = false;   // allocated for system-memory frames
    bool is_nv12 = false;      // two planes (NV12 or P010): drawn with the YUV shader
    bool has_frame = false;

    void reset() {
        uv_srv.Reset();
        y_or_bgra_srv.Reset();
        chroma_tex.Reset();
        gpu_tex.Reset();
        format = DXGI_FORMAT_UNKNOWN;
        width = 0;
        height = 0;
        cpu_planes = false;
        is_nv12 = false;
        has_frame = false;
    }

    static bool create_texture(ID3D11Device* device, uint32_t w, uint32_t h, DXGI_FORMAT fmt, bool cpu_writable,
                               ComPtr<ID3D11Texture2D>& tex) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = fmt;
        desc.SampleDesc.Count = 1;
        desc.Usage = cpu_writable ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = cpu_writable ? static_cast<UINT>(D3D11_CPU_ACCESS_WRITE) : 0u;
        return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &tex));
    }

    static bool create_view(ID3D11Device* device, ID3D11Texture2D* tex, DXGI_FORMAT view_fmt,
                            ComPtr<ID3D11ShaderResourceView>& srv) {
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format = view_fmt;
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        desc.Texture2D.MipLevels = 1;
        return SUCCEEDED(device->CreateShaderResourceView(tex, &desc, &srv));
    }

    // `fmt`: NV12, P010, or a BGRA/BGRX format. `cpu`: see the struct comment.
    bool ensure_allocated(ID3D11Device* device, uint32_t w, uint32_t h, DXGI_FORMAT fmt, bool cpu) {
        if (!device || w == 0 || h == 0) return false;
        if (gpu_tex && width == w && height == h && format == fmt && cpu_planes == cpu) return true;
        reset();

        const bool yuv = (fmt == DXGI_FORMAT_NV12 || fmt == DXGI_FORMAT_P010);
        const DXGI_FORMAT luma_fmt = (fmt == DXGI_FORMAT_P010) ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
        const DXGI_FORMAT chroma_fmt = (fmt == DXGI_FORMAT_P010) ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
        bool ok = false;
        if (!yuv) {
            ok = create_texture(device, w, h, fmt, cpu, gpu_tex) &&
                 create_view(device, gpu_tex.Get(), fmt, y_or_bgra_srv);
        } else if (cpu) {
            // Chroma is half size, rounded up so an odd-sized picture keeps its last column and row.
            ok = create_texture(device, w, h, luma_fmt, true, gpu_tex) &&
                 create_view(device, gpu_tex.Get(), luma_fmt, y_or_bgra_srv) &&
                 create_texture(device, (w + 1) / 2, (h + 1) / 2, chroma_fmt, true, chroma_tex) &&
                 create_view(device, chroma_tex.Get(), chroma_fmt, uv_srv);
        } else {
            ok = create_texture(device, w, h, fmt, false, gpu_tex) &&
                 create_view(device, gpu_tex.Get(), luma_fmt, y_or_bgra_srv) &&
                 create_view(device, gpu_tex.Get(), chroma_fmt, uv_srv);
        }
        if (!ok) {
            reset();
            return false;
        }
        width = w;
        height = h;
        format = fmt;
        cpu_planes = cpu;
        is_nv12 = yuv;
        return true;
    }

    // Copies `rows` rows of `row_bytes` bytes into a CPU-writable texture at the pitch the driver
    // mapped it with. Source rows are `pitch` bytes apart (negative: the image is stored bottom-up).
    static bool fill_plane(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const BYTE* first_row, int64_t pitch,
                           uint32_t rows, size_t row_bytes, bool force_opaque) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(tex, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) || !mapped.pData) return false;
        const bool fits = mapped.RowPitch >= row_bytes;
        if (fits) {
            for (uint32_t y = 0; y < rows; ++y) {
                BYTE* dst = static_cast<BYTE*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch;
                std::memcpy(dst, first_row + static_cast<int64_t>(y) * pitch, row_bytes);
                // RGB32 leaves its fourth byte undefined (usually 0): as alpha that would make the
                // picture transparent or additive.
                if (force_opaque) {
                    for (size_t x = 3; x < row_bytes; x += 4) dst[x] = 0xFF;
                }
            }
        }
        ctx->Unmap(tex, 0);
        return fits;
    }

    // System-memory frame -> textures. `mem`/`mem_len` is the whole locked buffer, `row0_offset` where
    // the top image row starts in it and `pitch` the signed distance between rows. Every row that is
    // read is first checked to lie inside the buffer, so a buffer that does not match the announced
    // format is refused rather than read out of bounds.
    bool upload_from_memory(ID3D11Device* device, ID3D11DeviceContext* ctx, const FrameFormat& f,
                            const BYTE* mem, size_t mem_len, int64_t row0_offset, int64_t pitch) {
        const bool yuv = (f.pixel == DXGI_FORMAT_NV12 || f.pixel == DXGI_FORMAT_P010);
        if (!mem || f.crop_w == 0 || f.crop_h == 0 || pitch == 0 || (yuv && pitch < 0)) return false;
        const int64_t sample_bytes = (f.pixel == DXGI_FORMAT_P010) ? 2 : 1;
        const int64_t pixel_bytes = yuv ? sample_bytes : 4;
        const int64_t len = static_cast<int64_t>(mem_len);
        // First and last row decide for all the rows between them.
        auto rows_inside = [len, pitch](int64_t first, int64_t rows, int64_t row_bytes) {
            const int64_t last = first + (rows - 1) * pitch;
            return first >= 0 && last >= 0 && first + row_bytes <= len && last + row_bytes <= len;
        };

        const int64_t luma_first = row0_offset + static_cast<int64_t>(f.crop_y) * pitch + static_cast<int64_t>(f.crop_x) * pixel_bytes;
        const int64_t luma_row_bytes = static_cast<int64_t>(f.crop_w) * pixel_bytes;
        if (!rows_inside(luma_first, f.crop_h, luma_row_bytes)) return false;

        // 4:2:0: one interleaved chroma row per two luma rows, stored after the last coded luma row.
        const int64_t chroma_rows = (static_cast<int64_t>(f.crop_h) + 1) / 2;
        const int64_t chroma_row_bytes = ((static_cast<int64_t>(f.crop_w) + 1) / 2) * 2 * sample_bytes;
        const int64_t chroma_first = row0_offset + static_cast<int64_t>(f.coded_h) * pitch +
                                     static_cast<int64_t>(f.crop_y / 2) * pitch +
                                     static_cast<int64_t>(f.crop_x / 2) * 2 * sample_bytes;
        if (yuv && !rows_inside(chroma_first, chroma_rows, chroma_row_bytes)) return false;

        if (!ensure_allocated(device, f.crop_w, f.crop_h, f.pixel, true)) return false;
        if (!fill_plane(ctx, gpu_tex.Get(), mem + luma_first, pitch, f.crop_h, static_cast<size_t>(luma_row_bytes), !yuv)) return false;
        if (yuv && !fill_plane(ctx, chroma_tex.Get(), mem + chroma_first, pitch, static_cast<uint32_t>(chroma_rows),
                               static_cast<size_t>(chroma_row_bytes), false)) {
            return false;
        }
        return true;
    }

    // Puts a decoded Media Foundation frame on screen-ready textures. Returns false when this frame
    // could not be used (the previous one, if any, stays).
    bool update_from_mf_sample(ID3D11Device* device, ID3D11DeviceContext* ctx, IMFSample* sample, const FrameFormat& f) {
        if (!device || !ctx || !sample) return false;

        ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->GetBufferByIndex(0, &buf)) || !buf) return false;

        // Fast path: a decoder surface on this device (NVIDIA NVDEC / AMD VCN / Intel Quick Sync).
        ComPtr<IMFDXGIBuffer> dxgi_buf;
        if (SUCCEEDED(buf.As(&dxgi_buf))) {
            ComPtr<ID3D11Texture2D> src_tex;
            UINT subres = 0;
            if (SUCCEEDED(dxgi_buf->GetResource(IID_PPV_ARGS(&src_tex))) && src_tex &&
                SUCCEEDED(dxgi_buf->GetSubresourceIndex(&subres))) {
                D3D11_TEXTURE2D_DESC src_desc{};
                src_tex->GetDesc(&src_desc);
                const bool yuv = (src_desc.Format == DXGI_FORMAT_NV12 || src_desc.Format == DXGI_FORMAT_P010);
                // BGRX reads back alpha = 1. A BGRA surface does not (RGB32 leaves alpha undefined), so
                // it goes through the system-memory path below, which forces it opaque.
                if (yuv || src_desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM) {
                    // Only the picture area is copied; a 4:2:0 region must start and end on even texels.
                    uint32_t x = std::min(f.crop_x, src_desc.Width);
                    uint32_t y = std::min(f.crop_y, src_desc.Height);
                    uint32_t w = std::min(f.crop_w, src_desc.Width - x);
                    uint32_t h = std::min(f.crop_h, src_desc.Height - y);
                    if (w == 0 || h == 0) {   // the format does not describe this surface: show all of it
                        x = 0;
                        y = 0;
                        w = src_desc.Width;
                        h = src_desc.Height;
                    }
                    if (yuv) {
                        x &= ~1u;
                        y &= ~1u;
                        w = std::min((w + 1) & ~1u, (src_desc.Width - x) & ~1u);
                        h = std::min((h + 1) & ~1u, (src_desc.Height - y) & ~1u);
                    }
                    if (w != 0 && h != 0 && ensure_allocated(device, w, h, src_desc.Format, false)) {
                        const D3D11_BOX box{x, y, 0, x + w, y + h, 1};
                        ctx->CopySubresourceRegion(gpu_tex.Get(), 0, 0, 0, 0, src_tex.Get(), subres, &box);
                        has_frame = true;
                        return true;
                    }
                }
            }
        }

        // System-memory path (also reads a BGRA decoder surface back).
        ComPtr<IMFMediaBuffer> contig;
        if (FAILED(sample->ConvertToContiguousBuffer(&contig)) || !contig) return false;
        bool ok = false;
        // Preferred: the 2D lock reports where the top row is and the real pitch (negative for a
        // bottom-up image), plus the buffer bounds to check them against.
        ComPtr<IMF2DBuffer2> buf2d;
        BYTE* scan0 = nullptr;
        LONG pitch2d = 0;
        BYTE* start = nullptr;
        DWORD len2d = 0;
        if (SUCCEEDED(contig.As(&buf2d)) &&
            SUCCEEDED(buf2d->Lock2DSize(MF2DBuffer_LockFlags_Read, &scan0, &pitch2d, &start, &len2d))) {
            if (scan0 && start) ok = upload_from_memory(device, ctx, f, start, len2d, scan0 - start, pitch2d);
            buf2d->Unlock2D();
        } else {
            // Plain lock: the image is laid out with the media type's default stride. With a negative
            // stride the memory begins with the bottom row, so the top row is the last one in it.
            BYTE* ptr = nullptr;
            DWORD max_len = 0, cur_len = 0;
            if (FAILED(contig->Lock(&ptr, &max_len, &cur_len)) || !ptr) return false;
            const int64_t pitch = f.stride;
            const int64_t row0 = pitch >= 0 ? 0 : -pitch * (static_cast<int64_t>(f.coded_h) - 1);
            ok = upload_from_memory(device, ctx, f, ptr, cur_len, row0, pitch);
            contig->Unlock();
        }
        if (ok) has_frame = true;
        return ok;
    }
};

// A video file, looped. start() returns at once; the file is opened and decoded on a reader thread.
struct MediaFoundationVideoPlayer {
    FrameReader frames;
    D3D11VideoSurface surface;
    FrameFormat format;                     // of the frame last taken (zero until the first one)
    uint64_t dropped_before = 0;            // frames dropped by clips that have since been stopped
    std::string active_path;                // set from start() to stop(), while the file is still opening too
    std::chrono::steady_clock::time_point started_at{};

    // Returns false when the decode thread had to be abandoned (see stop_worker).
    bool stop() {
        dropped_before += frames.dropped();
        const bool clean = frames.stop();
        surface.reset();
        format = FrameFormat{};
        active_path.clear();
        return clean;
    }

    uint64_t dropped_video_frames() const { return dropped_before + frames.dropped(); }

    // Requires MFStartup to have succeeded. `dxgi_manager` may be null (software decode). Keep the
    // previous clip's last rendered texture alive until the new clip decodes its first frame so
    // switching video backgrounds never flashes the fallback backdrop.
    bool start(const std::string& path, IMFDXGIDeviceManager* dxgi_manager, bool prefer_10bit, bool hw_decode) {
        dropped_before += frames.dropped();
        const bool clean = frames.stop();
        format = FrameFormat{};
        FrameSourceRequest req;
        req.path = utf8_to_wide(path.c_str());
        req.dxgi_manager = dxgi_manager;
        req.prefer_10bit = prefer_10bit;
        req.hw_decode = hw_decode;
        frames.start(std::move(req));
        active_path = path;
        started_at = std::chrono::steady_clock::now();
        return clean;
    }

    // Uploads the newest decoded frame, if there is one. Never blocks: opening, decoding and the
    // presentation-time pacing happen on the reader thread. Returns false when a frame arrived and
    // could not be put on a texture.
    bool pump(ID3D11Device* device, ID3D11DeviceContext* ctx, bool* out_got_new_frame = nullptr) {
        if (out_got_new_frame) *out_got_new_frame = false;
        ComPtr<IMFSample> sample = frames.take_latest(format);
        if (!sample) return true;
        const bool ok = surface.update_from_mf_sample(device, ctx, sample.Get(), format);
        if (ok && out_got_new_frame) *out_got_new_frame = true;
        return ok;
    }

    ~MediaFoundationVideoPlayer() { stop(); }
};

// The first video capture device. start() returns at once; the device is opened on a reader thread.
struct MediaFoundationCameraInput {
    FrameReader frames;
    D3D11VideoSurface surface;
    FrameFormat format;
    bool active = false;   // from start() to stop(), while the device is still opening too

    // Requires MFStartup to have succeeded. `dxgi_manager` may be null (software conversion).
    void start(IMFDXGIDeviceManager* dxgi_manager) {
        if (active) return;
        FrameSourceRequest req;
        req.camera = true;
        req.dxgi_manager = dxgi_manager;
        frames.start(std::move(req));
        active = true;
    }

    // Returns false when the capture thread had to be abandoned (see stop_worker).
    bool stop() {
        const bool clean = frames.stop();
        surface.reset();
        format = FrameFormat{};
        active = false;
        return clean;
    }

    // Uploads the newest captured frame, if there is one. Never blocks.
    bool pump(ID3D11Device* device, ID3D11DeviceContext* ctx) {
        ComPtr<IMFSample> sample = frames.take_latest(format);
        return !sample || surface.update_from_mf_sample(device, ctx, sample.Get(), format);
    }

    ~MediaFoundationCameraInput() { stop(); }
};

struct OutputSwapChain {
    HWND hwnd = nullptr;
    bool owns_hwnd = false;
    bool allow_tearing = false;   // this chain was created with DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING
    ComPtr<IDXGISwapChain1> swap_chain;
    ComPtr<ID3D11Texture2D> back_buffer;
    ComPtr<ID3D11RenderTargetView> rtv;
    uint32_t width = 1280;
    uint32_t height = 720;

    void release_gpu_resources() {
        rtv.Reset();
        back_buffer.Reset();
        swap_chain.Reset();
        allow_tearing = false;
    }

    void reset() {
        release_gpu_resources();
        if (owns_hwnd && hwnd) DestroyWindow(hwnd);
        hwnd = nullptr;
        owns_hwnd = false;
    }
};

struct PrezentRenderer {
    PrezentEngine* core = nullptr;
    ComPtr<IDXGIFactory2> dxgi_factory;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    bool tearing_supported = false;

    // Device loss (driver update, TDR, GPU unplugged). While `device_lost` is set every present
    // retries the rebuild, backing off so a GPU that stays away is not hammered.
    bool device_lost = false;
    std::chrono::milliseconds recovery_backoff{0};
    std::chrono::steady_clock::time_point next_recovery_attempt{};
    bool resync_all = true;   // reload media and re-rasterise the slide on the next present

    // Operator-facing notices (prezent_render_get_last_notice, which takes a const renderer).
    mutable NoticeBoard notices;

    // Media Foundation: started once in prezent_render_create, shared by video and camera. Its DLLs are
    // delay-loaded and absent on Windows N/KN without the Media Feature Pack: nothing may call into
    // Media Foundation unless `mf_started` is set.
    bool mf_available = false;   // the DLLs are installed
    bool mf_started = false;
    bool mf_worker_abandoned = false;   // a decode thread was detached: MFShutdown is then skipped
    bool device_mt_protected = false;
    ComPtr<IMFDXGIDeviceManager> dxgi_manager;
    UINT dxgi_reset_token = 0;

    // Native D3D11 HLSL Compositor Pipeline (NVIDIA / AMD / Intel)
    ComPtr<ID3D11VertexShader> fullscreen_vs;
    ComPtr<ID3D11PixelShader> backdrop_ps;
    ComPtr<ID3D11PixelShader> blit_ps;
    ComPtr<ID3D11PixelShader> nv12_ps;
    ComPtr<ID3D11Buffer> uniform_cb;
    ComPtr<ID3D11SamplerState> linear_sampler;
    ComPtr<ID3D11BlendState> premul_blend;
    ComPtr<ID3D11BlendState> opaque_blend;
    ComPtr<ID3D11RasterizerState> no_cull_rs;

    // Enumerated GPU Adapters & Active GPU Telemetry
    std::vector<EnumeratedDxgiAdapter> adapters;
    int32_t active_adapter_index = -1;
    PrezentGpuAdapterInfo active_gpu{};
    std::string backend_name_cache = "Direct3D 11 + Media Foundation";

    // Zero-copy Spout2 / DXGI Shared Output Texture & Media GPU Textures
    // The Spout sender was never implemented: nothing creates `spout_shared_texture`, so it is always
    // null and the copy in render_target never runs. Whoever adds the sender must create it in
    // create_device_resources with the back buffer's exact size and format (CopyResource requires it).
    ComPtr<ID3D11Texture2D> spout_shared_texture;
    HANDLE spout_shared_handle = nullptr;
    ComPtr<ID3D11Texture2D> hap_gpu_texture;
    ComPtr<ID3D11ShaderResourceView> hap_srv;
    bool hap_is_ycocg = false;
    ComPtr<ID3D11Texture2D> still_bg_texture;
    ComPtr<ID3D11ShaderResourceView> still_bg_srv;
    uint32_t still_bg_w = 0;
    uint32_t still_bg_h = 0;
    bool still_bg_subsampled = false;
    bool clear_still_on_video_frame = false;

    // Bounded 128 MB VRAM LRU cache for decoded high-res still images & HAP frames
    struct CachedStillEntry {
        LoadedD3D11Still still;
        int64_t mtime_ns = 0;
        uint64_t last_used = 0;
    };
    static constexpr size_t kStillCacheMaxBytes = 128ULL * 1024ULL * 1024ULL;
    std::unordered_map<std::string, CachedStillEntry> still_cache;
    size_t still_cache_bytes = 0;
    uint64_t still_cache_tick = 0;

    // Non-blocking background worker for 100 MP WIC decodes & 8K HAP loads (zero UI thread freeze!)
    std::shared_ptr<MediaLoaderState> media_loader;
    std::thread media_thread;
    uint64_t media_load_gen = 0;
    bool media_load_in_flight = false;

    void request_media_load(const std::string& path, bool is_hap) {
        if (!media_loader) {
            auto st = std::make_shared<MediaLoaderState>();
            media_thread = std::thread(media_loader_main, st);
            media_loader = std::move(st);
        }
        {
            std::lock_guard<std::mutex> lk(media_loader->mu);
            media_loader->current_gen = media_load_gen;
            media_loader->result.reset();
            media_loader->job = MediaLoadJob{media_load_gen, path, is_hap, device};
        }
        media_loader->cv.notify_all();
        media_load_in_flight = true;
    }

    // Invalidates whatever the worker is doing or has finished. The thread itself keeps running.
    void cancel_media_load() {
        ++media_load_gen;
        media_load_in_flight = false;
        if (!media_loader) return;
        std::lock_guard<std::mutex> lk(media_loader->mu);
        media_loader->current_gen = media_load_gen;
        media_loader->job.reset();
        media_loader->result.reset();
    }

    void stop_media_worker() {
        cancel_media_load();
        if (!media_loader) return;
        // A decode in progress cannot be interrupted; give it a moment, then leave it to finish on
        // its own rather than hang the app on quit.
        stop_worker(media_thread, *media_loader, std::chrono::milliseconds(2000));
        media_loader.reset();
    }

    bool still_cache_lookup(const std::string& path, LoadedD3D11Still& out) {
        auto it = still_cache.find(path);
        if (it == still_cache.end()) return false;
        const int64_t mt = file_mtime_ns(path);
        if (mt != 0 && it->second.mtime_ns != mt) {
            still_cache_bytes -= std::min(still_cache_bytes, it->second.still.vram_bytes);
            still_cache.erase(it);
            return false;
        }
        it->second.last_used = ++still_cache_tick;
        out = it->second.still;
        return out.srv != nullptr;
    }

    void still_cache_insert(const std::string& path, int64_t mtime_ns, const LoadedD3D11Still& s) {
        if (!s.srv || s.vram_bytes == 0 || s.vram_bytes > kStillCacheMaxBytes) return;
        if (auto existing = still_cache.find(path); existing != still_cache.end()) {
            still_cache_bytes -= std::min(still_cache_bytes, existing->second.still.vram_bytes);
            still_cache.erase(existing);
        }
        while (!still_cache.empty() && (still_cache_bytes + s.vram_bytes > kStillCacheMaxBytes || still_cache.size() >= 12)) {
            auto oldest = still_cache.begin();
            for (auto it = still_cache.begin(); it != still_cache.end(); ++it) {
                if (it->second.last_used < oldest->second.last_used) oldest = it;
            }
            still_cache_bytes -= std::min(still_cache_bytes, oldest->second.still.vram_bytes);
            still_cache.erase(oldest);
        }
        still_cache[path] = CachedStillEntry{s, mtime_ns, ++still_cache_tick};
        still_cache_bytes += s.vram_bytes;
    }

    void still_cache_clear() {
        still_cache.clear();
        still_cache_bytes = 0;
    }

    ~PrezentRenderer() {
        // A destructor that throws ends the process: nothing below is worth that.
        try {
            stop_media_worker();
            release_device_resources();   // also stops the video / camera decode threads
            audience.reset();
            preview.reset();
            dxgi_manager.Reset();
            // Media Foundation must not be shut down under a decode thread that is still running.
            if (mf_started && !mf_worker_abandoned) MFShutdown();
        } catch (...) {
            log_caught("~PrezentRenderer");
        }
    }

    // Smooth GPU Crossfade Slide Textures (uploaded once per slide change)
    bool has_presented_slide = false;
    bool transition_active = false;
    ComPtr<ID3D11Texture2D> prev_slide_tex;
    ComPtr<ID3D11ShaderResourceView> prev_slide_srv;
    ComPtr<ID3D11Texture2D> slide_tex;
    ComPtr<ID3D11ShaderResourceView> slide_srv;
    std::chrono::steady_clock::time_point transition_start{};
    float transition_duration_sec = 0.35f;

    MediaFoundationVideoPlayer video_player;
    MediaFoundationCameraInput camera_input;
    std::chrono::steady_clock::time_point camera_retry_at{};
    bool camera_wanted = false;
    bool camera_problem = false;       // a camera notice is out; the next good frame reports the recovery
    // Requests this backend cannot serve, each reported once per request (see note_refused).
    bool audio_refused = false;
    bool recording_refused = false;
    bool rtmp_refused = false;
    OutputSwapChain preview;
    OutputSwapChain audience;

    // Audience output placement. The target is remembered by GDI device name ("\\.\DISPLAY2"),
    // friendly label, and companion displays so it follows a projector even if Windows assigns a
    // new DISPLAY number on hot-plug reconnect.
    std::wstring audience_device;
    std::string audience_label;            // what the operator calls that display ("DELL U2720Q"); kept while it is unplugged
    std::vector<std::wstring> audience_companions;
    bool audience_allow_primary = false;   // the caller explicitly asked for the primary display
    bool audience_parked = false;          // hidden because its display is gone
    uint32_t seen_display_epoch = 0;
    std::chrono::steady_clock::time_point display_settle_until{};
    std::chrono::steady_clock::time_point output_rebind_at{};         // next try at a swap chain that is missing
    std::chrono::steady_clock::time_point audience_vsync_present{};   // last audience present that waited for vblank

    uint64_t cached_media_revision = 0;
    uint64_t cached_revision = 0;
    uint64_t rendered_state_revision = UINT64_MAX;
    // The slide text could not be drawn (out of video memory, say): tried again once a second rather
    // than left off the output until the next slide change.
    bool slide_retry_owed = false;
    std::chrono::steady_clock::time_point slide_retry_at{};
    uint64_t ndi_pushed_revision = 0;
    bool ndi_was_active = false;
    bool decklink_was_active = false;
    std::vector<uint8_t> ndi_stream_rgba;
    std::vector<uint8_t> cached_slide_rgba;
    PrezentScreenWarpConfig cached_warp{};
    uint32_t slide_w = 1920;
    uint32_t slide_h = 1080;

    // High-Refresh-Rate Video Config & Live Telemetry
    PrezentVideoPlaybackConfig video_config{0, 1, 1, 1, 1};
    double display_refresh_hz = 60.0;
    double measured_fps = 60.0;
    uint64_t total_frames = 0;
    uint64_t dropped_frames = 0;
    uint64_t fps_window_frames = 0;
    std::chrono::steady_clock::time_point fps_window_start = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_frame_time{};

    // `device_name`: a GDI display name, or null for the primary display.
    static double detect_windows_refresh_hz(const wchar_t* device_name) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(device_name, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 24 && dm.dmDisplayFrequency <= 480) {
            return static_cast<double>(dm.dmDisplayFrequency);
        }
        return 60.0;
    }

    // The rate presents are paced to: the audience display's while the output is up (a 30 Hz projector
    // must not be fed at the operator monitor's 60 Hz), otherwise the primary display's.
    void update_display_refresh() {
        const bool on_audience = audience.hwnd && !audience_parked && !audience_device.empty();
        display_refresh_hz = detect_windows_refresh_hz(on_audience ? audience_device.c_str() : nullptr);
    }

    double target_refresh_hz() const {
        const double wanted = video_config.target_refresh_hz > 0
            ? static_cast<double>(video_config.target_refresh_hz)
            : display_refresh_hz;
        // With vsync nothing can be shown faster than the display refreshes.
        return video_config.vsync_enabled ? std::min(wanted, display_refresh_hz) : wanted;
    }

    void record_frame_presented() {
        const auto now = std::chrono::steady_clock::now();
        if (total_frames > 0) {
            const double dt = std::chrono::duration<double>(now - last_frame_time).count();
            const double budget = 1.0 / std::max(24.0, target_refresh_hz());
            if (dt > budget * 1.85 && dt < 0.5) ++dropped_frames;
        }
        last_frame_time = now;
        ++total_frames;
        ++fps_window_frames;
        const double win_sec = std::chrono::duration<double>(now - fps_window_start).count();
        if (win_sec >= 0.5) {
            measured_fps = static_cast<double>(fps_window_frames) / win_sec;
            fps_window_frames = 0;
            fps_window_start = now;
        }
    }

    void stop_video() {
        if (!video_player.stop()) mf_worker_abandoned = true;
    }

    void stop_camera() {
        if (!camera_input.stop()) mf_worker_abandoned = true;
    }

    const char* mf_missing_reason() const {
        return mf_available
            ? "Windows video support (Media Foundation) could not start."
            : "It needs the Windows Media Feature Pack.";
    }

    // One notice each time a request for something this backend cannot do appears.
    void note_refused(bool& noted, bool requested, const char* text) {
        if (requested && !noted) notices.post(text);
        noted = requested;
    }

    // The media layer changed: problems with the previous file are over, the new one reports its own.
    void clear_media_notices() {
        notices.clear("media");
        notices.clear("video");
        notices.clear("video-slow");
        notices.clear("video-frame");
    }

    void clear_still_media() {
        hap_srv.Reset();
        hap_gpu_texture.Reset();
        hap_is_ycocg = false;
        still_bg_srv.Reset();
        still_bg_texture.Reset();
        still_bg_w = 0;
        still_bg_h = 0;
        still_bg_subsampled = false;
        clear_still_on_video_frame = false;
    }

    // Uploads the newest video frame and tells the operator what the reader thread ran into.
    void pump_video() {
        if (video_player.active_path.empty()) return;
        const FrameReader::Status status = video_player.frames.status();
        if (status == FrameReader::Status::OpenFailed || status == FrameReader::Status::Ended) {
            notices.raise("video", quoted_file_name(video_player.active_path) +
                (status == FrameReader::Status::OpenFailed
                    ? " could not be opened. The file may be missing, damaged, or in a format Windows cannot play."
                    : " stopped playing: the file could no longer be read."));
            clear_still_on_video_frame = false;
            stop_video();   // nothing more will come: let the host stop redrawing for it
        } else if (status == FrameReader::Status::Opening) {
            if (std::chrono::steady_clock::now() - video_player.started_at > std::chrono::seconds(3)) {
                notices.raise("video-slow", quoted_file_name(video_player.active_path) + " is taking a long time to open.");
            }
        } else {
            bool got_new_frame = false;
            if (!video_player.pump(device.Get(), context.Get(), &got_new_frame)) {
                notices.raise("video-frame", quoted_file_name(video_player.active_path) + " is playing, but its picture could not be shown.");
            } else if (got_new_frame && clear_still_on_video_frame) {
                clear_still_media();
            }
        }
    }

    void camera_failed(const char* text, std::chrono::steady_clock::time_point now) {
        if (!camera_problem) {
            camera_problem = true;
            notices.post(text);
        }
        stop_camera();   // drops the frozen frame
        camera_retry_at = now + std::chrono::seconds(2);   // not every frame: each try starts a thread
    }

    void sync_camera(bool wanted) {
        const auto now = std::chrono::steady_clock::now();
        if (wanted != camera_wanted) {
            camera_wanted = wanted;
            camera_problem = false;
            camera_retry_at = {};
            if (!wanted) stop_camera();
            if (wanted && !mf_started) {
                notices.post(std::string("The live camera cannot be used. ") + mf_missing_reason());
            }
        }
        if (!wanted || !mf_started) return;
        if (!camera_input.active) {
            if (now >= camera_retry_at) camera_input.start(dxgi_manager.Get());
            return;
        }
        switch (camera_input.frames.status()) {
            case FrameReader::Status::OpenFailed:
                camera_failed("No camera could be opened. Check that one is connected and not in use by another app.", now);
                break;
            case FrameReader::Status::Ended:
                camera_failed("The live camera stopped sending video. Prezent reconnects when it is available.", now);
                break;
            case FrameReader::Status::Running:
                if (!camera_input.pump(device.Get(), context.Get())) {
                    camera_failed("The live camera sends a picture format Prezent cannot show.", now);
                } else if (camera_problem && camera_input.surface.has_frame) {
                    camera_problem = false;
                    notices.post("The live camera is working again.");
                }
                break;
            default:
                break;   // still opening
        }
    }

    bool compile_hlsl_pipelines() {
        // Persistent on-disk DXBC bytecode cache (%LocalAppData%\Prezent\shader_cache\) skips D3DCompile on repeat launches!
        std::wstring cache_dir;
        wchar_t local_app[MAX_PATH] = {};
        const DWORD local_app_len = GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, ARRAYSIZE(local_app));
        if (local_app_len > 0 && local_app_len < ARRAYSIZE(local_app)) {
            cache_dir = std::wstring(local_app) + L"\\Prezent\\shader_cache";
            CreateDirectoryW((std::wstring(local_app) + L"\\Prezent").c_str(), nullptr);
            CreateDirectoryW(cache_dir.c_str(), nullptr);
        }

        const size_t source_len = std::strlen(kEmbeddedHlslShader);
        // The cache key is the shader source itself: an update that changes the HLSL can never pick
        // up bytecode compiled from the old text.
        const std::wstring source_key = hex64(fnv1a64(kEmbeddedHlslShader, source_len));

        bool cache_rebuilt = false;
        // Builds one shader. `create` turns bytecode into the shader object and reports whether the
        // driver accepted it, which is the only real proof that a cached file is intact.
        auto build = [&](const char* entry, const char* target, auto&& create) -> bool {
            std::wstring cache_file;
            if (!cache_dir.empty()) {
                cache_file = cache_dir + L"\\" + source_key + L"_" + utf8_to_wide(entry) + L".dxbc";
                ComPtr<ID3DBlob> cached;
                if (SUCCEEDED(D3DReadFileToBlob(cache_file.c_str(), &cached)) && cached && cached->GetBufferSize() > 0) {
                    if (create(cached.Get())) return true;
                    // Truncated or corrupt (power loss mid-write, bad disk): drop it and recompile.
                    DeleteFileW(cache_file.c_str());
                    if (!cache_rebuilt) {
                        cache_rebuilt = true;
                        notices.post("A saved graphics shader file was damaged. Prezent is rebuilding it.");
                    }
                }
            }
            ComPtr<ID3DBlob> blob;
            ComPtr<ID3DBlob> err;
            const HRESULT hr = D3DCompile(
                kEmbeddedHlslShader,
                source_len,
                "prezent_compositor.hlsl",
                nullptr, nullptr,
                entry, target,
                D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0,
                &blob, &err);
            if (FAILED(hr) || !blob) return false;
            if (!create(blob.Get())) return false;
            if (!cache_file.empty()) {
                // Write beside the final name and rename over it, so a crash mid-write can never
                // leave a half-written cache entry behind.
                const std::wstring tmp_file = cache_file + L".tmp" + std::to_wstring(GetCurrentProcessId());
                if (FAILED(D3DWriteBlobToFile(blob.Get(), tmp_file.c_str(), TRUE)) ||
                    !MoveFileExW(tmp_file.c_str(), cache_file.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    DeleteFileW(tmp_file.c_str());
                }
            }
            return true;
        };

        if (!build("prezent_fullscreen_vs", "vs_5_0", [&](ID3DBlob* b) {
                return SUCCEEDED(device->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &fullscreen_vs));
            })) return false;
        if (!build("prezent_backdrop_fs", "ps_5_0", [&](ID3DBlob* b) {
                return SUCCEEDED(device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &backdrop_ps));
            })) return false;
        if (!build("prezent_layer_blit_fs", "ps_5_0", [&](ID3DBlob* b) {
                return SUCCEEDED(device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &blit_ps));
            })) return false;
        if (!build("prezent_nv12_blit_fs", "ps_5_0", [&](ID3DBlob* b) {
                return SUCCEEDED(device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &nv12_ps));
            })) return false;

        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth = sizeof(LayerUniforms);
        cb.Usage = D3D11_USAGE_DYNAMIC;
        cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&cb, nullptr, &uniform_cb))) return false;

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&sd, &linear_sampler))) return false;

        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device->CreateBlendState(&bd, &premul_blend))) return false;

        D3D11_BLEND_DESC obd{};
        obd.RenderTarget[0].BlendEnable = FALSE;
        obd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device->CreateBlendState(&obd, &opaque_blend))) return false;

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = FALSE;
        if (FAILED(device->CreateRasterizerState(&rd, &no_cull_rs))) return false;

        return true;
    }

    // Drops every reference the immediate context still holds on swap-chain buffers and makes the
    // deferred destruction happen now. Flip-model swap chains need this before ResizeBuffers and
    // before a new chain can be created for the same HWND.
    void flush_output_refs() {
        if (!context) return;
        context->ClearState();
        context->Flush();
    }

    // Releases everything that belongs to the current device, keeping only what is needed to rebuild
    // it (window handles and sizes, the adapter choice, the Media Foundation device manager).
    void release_device_resources() {
        cancel_media_load();      // an in-flight decode targets the old device: its result is dropped
        still_cache_clear();
        stop_video();             // their decode threads use the device
        stop_camera();
        if (context) context->ClearState();
        preview.release_gpu_resources();
        audience.release_gpu_resources();
        hap_srv.Reset(); hap_gpu_texture.Reset(); hap_is_ycocg = false;
        still_bg_srv.Reset(); still_bg_texture.Reset(); still_bg_w = 0; still_bg_h = 0; still_bg_subsampled = false;
        clear_still_on_video_frame = false;
        prev_slide_srv.Reset(); prev_slide_tex.Reset();
        slide_srv.Reset(); slide_tex.Reset();
        has_presented_slide = false;
        transition_active = false;
        rendered_state_revision = UINT64_MAX;
        spout_shared_texture.Reset(); spout_shared_handle = nullptr;
        fullscreen_vs.Reset(); backdrop_ps.Reset(); blit_ps.Reset(); nv12_ps.Reset();
        uniform_cb.Reset(); linear_sampler.Reset(); premul_blend.Reset(); opaque_blend.Reset(); no_cull_rs.Reset();
        if (context) context->Flush();
        context.Reset(); device.Reset(); dxgi_factory.Reset();
    }

    // Creates the device and everything that depends on it. On failure the caller releases again.
    bool create_device_resources(int32_t requested_adapter_index) {
        ComPtr<IDXGIFactory1> factory1;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory1)))) return false;
        factory1.As(&dxgi_factory);

        // Check variable refresh / low-latency tearing capability (DXGI 1.5+)
        tearing_supported = false;
        ComPtr<IDXGIFactory5> factory5;
        if (SUCCEEDED(factory1.As(&factory5))) {
            BOOL allow_tearing = FALSE;
            if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow_tearing, sizeof(allow_tearing)))) {
                tearing_supported = (allow_tearing == TRUE);
            }
        }

        adapters = enumerate_dxgi_adapters(factory1.Get());

        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        const UINT fallback_flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL obtained{};

        auto try_create_on_adapter = [&](IDXGIAdapter1* adp, D3D_DRIVER_TYPE drv_type) -> bool {
            HRESULT hr = D3D11CreateDevice(
                adp, drv_type, nullptr, flags, levels, ARRAYSIZE(levels),
                D3D11_SDK_VERSION, &device, &obtained, &context);
            if (FAILED(hr)) {
                hr = D3D11CreateDevice(
                    adp, drv_type, nullptr, fallback_flags, levels, ARRAYSIZE(levels),
                    D3D11_SDK_VERSION, &device, &obtained, &context);
            }
            return SUCCEEDED(hr) && device && context;
        };

        int32_t chosen = -1;
        // 1. Honor explicit user adapter choice if valid
        if (requested_adapter_index >= 0 && static_cast<size_t>(requested_adapter_index) < adapters.size()) {
            if (try_create_on_adapter(adapters[static_cast<size_t>(requested_adapter_index)].adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN)) {
                chosen = requested_adapter_index;
            }
        }
        // 2. Otherwise pick highest-performance hardware GPU (NVIDIA / AMD / Intel Arc / Iris Xe)
        if (chosen < 0) {
            for (size_t i = 0; i < adapters.size(); ++i) {
                if (adapters[i].info.is_hardware_accelerated &&
                    try_create_on_adapter(adapters[i].adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN)) {
                    chosen = static_cast<int32_t>(i);
                    break;
                }
            }
        }
        // 3. Final fallback: Microsoft WARP software adapter (headless CI / remote VM with no physical GPU)
        if (chosen < 0) {
            if (!try_create_on_adapter(nullptr, D3D_DRIVER_TYPE_WARP)) return false;
            for (size_t i = 0; i < adapters.size(); ++i) {
                if (!adapters[i].info.is_hardware_accelerated) {
                    chosen = static_cast<int32_t>(i);
                    break;
                }
            }
        }

        // REQUIRED by NVIDIA, AMD, and Intel Media Foundation DXVA decoders for thread-safe GPU sharing!
        // If the device cannot be protected, Media Foundation is not given it at all (software
        // decode on its own memory) rather than racing this thread on the immediate context.
        device_mt_protected = false;
        ComPtr<ID3D11Multithread> mt;
        if (FAILED(device.As(&mt))) context.As(&mt);
        if (mt) {
            mt->SetMultithreadProtected(TRUE);
            device_mt_protected = (mt->GetMultithreadProtected() != FALSE);
        }

        // Point Media Foundation at this device. Resetting the existing manager with its original
        // token is what tells the decoders that the previous device is gone.
        if (mf_started && device_mt_protected) {
            if (!dxgi_manager && FAILED(MFCreateDXGIDeviceManager(&dxgi_reset_token, &dxgi_manager))) {
                dxgi_manager.Reset();
            }
            if (dxgi_manager && FAILED(dxgi_manager->ResetDevice(device.Get(), dxgi_reset_token))) {
                dxgi_manager.Reset();
            }
        } else {
            dxgi_manager.Reset();
        }

        // Verify hardware D3D11 Video Device capability
        ComPtr<ID3D11VideoDevice> video_dev;
        const bool has_dxva_video = SUCCEEDED(device.As(&video_dev));

        // Ensure dxgi_factory matches the selected device's parent factory
        ComPtr<IDXGIDevice> dxgi_dev;
        if (SUCCEEDED(device.As(&dxgi_dev))) {
            ComPtr<IDXGIAdapter> adp;
            if (SUCCEEDED(dxgi_dev->GetAdapter(&adp))) {
                adp->GetParent(IID_PPV_ARGS(&dxgi_factory));
            }
        }
        if (!dxgi_factory) return false;

        active_adapter_index = chosen;
        for (size_t i = 0; i < adapters.size(); ++i) {
            adapters[i].info.is_active = (static_cast<int32_t>(i) == chosen) ? 1 : 0;
            if (static_cast<int32_t>(i) == chosen) {
                adapters[i].info.supports_hw_video_decode =
                    (adapters[i].info.is_hardware_accelerated && has_dxva_video && dxgi_manager != nullptr) ? 1 : 0;
                write_cstr(adapters[i].info.backend, sizeof(adapters[i].info.backend),
                           obtained >= D3D_FEATURE_LEVEL_11_1 ? "Direct3D 11.1" : "Direct3D 11.0");
                active_gpu = adapters[i].info;
            }
        }
        if (chosen < 0) {
            active_gpu = PrezentGpuAdapterInfo{};
            write_cstr(active_gpu.name, sizeof(active_gpu.name), "Microsoft Basic Render Driver (WARP)");
            write_cstr(active_gpu.vendor, sizeof(active_gpu.vendor), "Microsoft WARP");
            write_cstr(active_gpu.backend, sizeof(active_gpu.backend), "Direct3D 11");
            write_cstr(active_gpu.gpu_family, sizeof(active_gpu.gpu_family), "WARP Software Fallback");
            active_gpu.is_active = 1;
        }
        backend_name_cache = std::string(active_gpu.backend) + " (" + active_gpu.name + ") + DXVA/NV12 + HAP";

        if (!compile_hlsl_pipelines()) return false;
        update_display_refresh();

        // Re-bind any existing HWNDs (live GPU switching & device-loss recovery). A chain that cannot
        // be created does not fail the device: the other output keeps working and
        // rebind_missing_outputs keeps trying for this one.
        if (preview.hwnd) bind_swap_chain(preview, preview.hwnd, preview.width, preview.height, preview.owns_hwnd);
        if (audience.hwnd) bind_swap_chain(audience, audience.hwnd, audience.width, audience.height, audience.owns_hwnd);
        return true;
    }

    // (Re)creates the device and every device-dependent object. On failure nothing is left half
    // built (`device` is null) and the caller may simply try again later.
    bool init_d3d11(int32_t requested_adapter_index = -1) {
        cached_warp.tr_x = 1.0f; cached_warp.br_x = 1.0f; cached_warp.br_y = 1.0f; cached_warp.bl_y = 1.0f;
        cached_warp.blend_gamma = 2.2f; cached_warp.led_crop_w = 1.0f; cached_warp.led_crop_h = 1.0f;

        release_device_resources();
        if (!create_device_resources(requested_adapter_index)) {
            release_device_resources();
            return false;
        }
        resync_all = true;   // every texture is gone: reload media and re-rasterise the slide
        return true;
    }

    static constexpr const char* kDeviceLostNotice =
        "The graphics device was reset or removed. Prezent is restarting the outputs.";

    void mark_device_lost(const char* notice) {
        if (device_lost) return;
        device_lost = true;
        recovery_backoff = std::chrono::milliseconds(0);
        next_recovery_attempt = std::chrono::steady_clock::time_point{};   // first retry is immediate
        notices.post(notice);
    }

    // True when a usable device exists. After a driver reset, TDR or GPU removal it rebuilds the
    // device and everything on it, retrying with back-off (250 ms doubling to 5 s) while that fails.
    bool ensure_device() {
        if (device && !device_lost) {
            if (device->GetDeviceRemovedReason() == S_OK) return true;
            mark_device_lost(kDeviceLostNotice);
        }
        const auto now = std::chrono::steady_clock::now();
        if (now < next_recovery_attempt) return false;
        if (init_d3d11(active_adapter_index)) {
            device_lost = false;
            notices.clear("device-recovery");
            notices.post("The graphics device is working again.");
            return true;
        }
        device_lost = true;
        notices.raise("device-recovery", "The graphics device could not be restarted. The outputs stay frozen while Prezent keeps trying.");
        recovery_backoff = std::clamp(recovery_backoff * 2, std::chrono::milliseconds(250), std::chrono::milliseconds(5000));
        next_recovery_attempt = now + recovery_backoff;
        return false;
    }

    bool acquire_back_buffer(OutputSwapChain& target) {
        if (FAILED(target.swap_chain->GetBuffer(0, IID_PPV_ARGS(&target.back_buffer)))) return false;
        if (FAILED(device->CreateRenderTargetView(target.back_buffer.Get(), nullptr, &target.rtv))) {
            target.back_buffer.Reset();
            return false;
        }
        return true;
    }

    bool bind_swap_chain(OutputSwapChain& target, HWND hwnd, uint32_t w, uint32_t h, bool owns_hwnd) {
        if (target.hwnd != hwnd) target.reset();   // a different window: drop the old chain (and window, if ours)
        if (!hwnd || w == 0 || h == 0) return false;
        // Remembered even when creation fails below, so device recovery can try again for this window.
        target.hwnd = hwnd;
        target.owns_hwnd = owns_hwnd;
        target.width = w;
        target.height = h;
        if (!dxgi_factory || !device || !context) return false;

        if (target.swap_chain) {
            // Same window, new size: resize in place. Every reference to its buffers has to go first,
            // and the flags must be the ones the chain was created with.
            target.rtv.Reset();
            target.back_buffer.Reset();
            flush_output_refs();
            const UINT flags = target.allow_tearing ? static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) : 0u;
            if (SUCCEEDED(target.swap_chain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, flags)) &&
                acquire_back_buffer(target)) {
                return true;
            }
            target.release_gpu_resources();
        }
        // A second flip-model chain cannot be created for an HWND until the first is really gone.
        flush_output_refs();

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = w;
        desc.Height = h;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 3; // Triple-buffered Flip-Model for tear-free 60/120Hz presentation
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        desc.Flags = tearing_supported ? static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) : 0u;

        ComPtr<IDXGISwapChain1> sc;
        if (FAILED(dxgi_factory->CreateSwapChainForHwnd(device.Get(), hwnd, &desc, nullptr, nullptr, &sc))) {
            // Retry with 2 buffers without tearing flag on older virtual/RDP displays
            desc.BufferCount = 2;
            desc.Flags = 0;
            if (FAILED(dxgi_factory->CreateSwapChainForHwnd(device.Get(), hwnd, &desc, nullptr, nullptr, &sc))) {
                return false;
            }
        }
        dxgi_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

        target.swap_chain = sc;
        // Present may only pass ALLOW_TEARING to a chain that was created with the flag.
        target.allow_tearing = (desc.Flags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) != 0;
        if (!acquire_back_buffer(target)) {
            target.release_gpu_resources();
            return false;
        }
        return true;
    }

    // Keeps the audience window on its display. Called from present after Windows reported a display
    // change: follows the display if it moved or changed mode, hides the window ("parks" it) while
    // the display is unplugged so it cannot land on the operator's screen, and restores it when the
    // display comes back.
    void reconcile_audience_display() {
        const auto now = std::chrono::steady_clock::now();
        const uint32_t epoch = g_display_epoch.load(std::memory_order_relaxed);
        if (epoch != seen_display_epoch) {
            seen_display_epoch = epoch;
            // Windows settles a topology change over several messages; keep checking for a moment.
            display_settle_until = now + std::chrono::milliseconds(1500);
        } else if (now >= display_settle_until) {
            return;
        }
        update_display_refresh();
        if (!audience.hwnd) return;

        const std::vector<DisplayTarget> monitors = enumerate_monitors();
        const DisplayTarget* found = nullptr;
        for (const DisplayTarget& m : monitors) {
            if (m.device_name == audience_device) {
                found = &m;
                break;
            }
        }
        // Windows sometimes assigns a reconnected projector a new \\.\DISPLAYx index. Try matching
        // its friendly monitor name first, then adopt the single newly-appeared external display.
        if (!found && !audience_allow_primary && monitors.size() > 1) {
            if (!audience_label.empty() && audience_label.rfind("\\\\.\\DISPLAY", 0) != 0) {
                for (const DisplayTarget& m : monitors) {
                    if (m.is_primary) continue;
                    if (display_label(m.device_name) == audience_label) {
                        found = &m;
                        break;
                    }
                }
            }
            if (!found) {
                const DisplayTarget* candidate = nullptr;
                int newly_attached = 0;
                for (const DisplayTarget& m : monitors) {
                    if (m.is_primary) continue;
                    if (std::find(audience_companions.begin(), audience_companions.end(), m.device_name) != audience_companions.end()) {
                        continue;
                    }
                    candidate = &m;
                    ++newly_attached;
                }
                if (newly_attached == 1) found = candidate;
            }
            if (found) audience_device = found->device_name;
        }
        // With one display left, an output that was meant for the projector would cover the operator.
        const bool usable = found && (audience_allow_primary || monitors.size() > 1);
        if (!usable) {
            if (!audience_parked) {
                ShowWindow(audience.hwnd, SW_HIDE);
                audience_parked = true;
                notices.post("The audience display (" + audience_label + ") was disconnected. The output returns when it is plugged back in.");
            }
            return;
        }
        audience_companions.clear();
        for (const DisplayTarget& m : monitors) {
            if (m.device_name != found->device_name) audience_companions.push_back(m.device_name);
        }
        audience_label = display_label(found->device_name);   // a monitor reports its name a moment after it is attached

        const uint32_t w = static_cast<uint32_t>(found->bounds.right - found->bounds.left);
        const uint32_t h = static_cast<uint32_t>(found->bounds.bottom - found->bounds.top);
        RECT current{};
        GetWindowRect(audience.hwnd, &current);
        if (!EqualRect(&current, &found->bounds)) {
            SetWindowPos(audience.hwnd, HWND_TOPMOST, found->bounds.left, found->bounds.top,
                         static_cast<int>(w), static_cast<int>(h), SWP_NOACTIVATE);
        }
        if (w != audience.width || h != audience.height || !audience.swap_chain) {
            bind_swap_chain(audience, audience.hwnd, w, h, true);
        }
        if (audience_parked) {
            ShowWindow(audience.hwnd, SW_SHOWNOACTIVATE);
            audience_parked = false;
            update_display_refresh();
            notices.post("The audience display (" + audience_label + ") is back. The output is showing again.");
        }
    }

    bool output_chain_missing() const {
        return (preview.hwnd && !preview.swap_chain) || (audience.hwnd && !audience.swap_chain && !audience_parked);
    }

    // An output with a window but no swap chain (it could not be created, or Present stopped taking
    // frames) gets a new one, tried once a second. A window that no longer exists is forgotten.
    void rebind_missing_outputs() {
        if (!output_chain_missing()) return;
        const auto now = std::chrono::steady_clock::now();
        if (now < output_rebind_at) return;
        output_rebind_at = now + std::chrono::seconds(1);
        for (OutputSwapChain* target : {&preview, &audience}) {
            if (!target->hwnd || target->swap_chain) continue;
            const bool is_audience = (target == &audience);
            if (is_audience && audience_parked) continue;
            if (!IsWindow(target->hwnd)) {
                target->reset();
                if (is_audience) notices.post("The audience output window was closed by Windows. Open the output again.");
            } else if (bind_swap_chain(*target, target->hwnd, target->width, target->height, target->owns_hwnd)) {
                if (is_audience && notices.clear("audience-chain")) notices.post("The audience output is showing again.");
            } else if (is_audience) {
                notices.raise("audience-chain", "The audience output on " + audience_label + " could not be started. Prezent keeps trying.");
            }
        }
    }

    void consume_pending_async_media() {
        if (!media_loader || !media_load_in_flight) return;
        std::optional<MediaLoadResult> ready;
        {
            std::lock_guard<std::mutex> lk(media_loader->mu);
            ready.swap(media_loader->result);
        }
        if (!ready || ready->gen != media_load_gen) return;

        if (ready->still.srv) {
            stop_video();
            clear_still_media();
            if (ready->is_hap) {
                hap_gpu_texture = ready->still.tex;
                hap_srv = ready->still.srv;
                hap_is_ycocg = ready->still.is_ycocg;
            } else {
                still_bg_texture = ready->still.tex;
                still_bg_srv = ready->still.srv;
            }
            still_bg_w = ready->still.width;
            still_bg_h = ready->still.height;
            still_bg_subsampled = ready->still.subsampled;
            still_cache_insert(ready->path, ready->mtime_ns, ready->still);
        } else {
            notices.raise("media", quoted_file_name(ready->path) +
                " could not be loaded. The file may be missing, damaged, or in a format Prezent cannot read.");
        }
        media_load_in_flight = false;
    }

    void sync_media_and_slide(const PrezentRenderSnapshot& snap) {
        consume_pending_async_media();
        if (resync_all || snap.media_revision != cached_media_revision) {
            // Not after a device rebuild: the same file failing the same way is not news.
            if (snap.media_revision != cached_media_revision) clear_media_notices();
            cached_media_revision = snap.media_revision;
            cancel_media_load();

            const std::string path(fixed_str(snap.active_media_path));
            if (path.empty()) {
                stop_video();
                clear_still_media();
            } else {
                const bool is_hap = has_ext(path, {".hap"});
                const bool is_video = has_ext(path, {".mp4", ".mov", ".m4v", ".wmv", ".mkv", ".avi", ".ts", ".mxf"});
                const bool is_image = has_ext(path, {".png", ".jpg", ".jpeg", ".bmp", ".webp", ".tif", ".tiff", ".gif", ".heic", ".heif"});

                if (is_hap || is_image) {
                    LoadedD3D11Still hit{};
                    if (still_cache_lookup(path, hit)) {
                        stop_video();
                        clear_still_media();
                        if (is_hap) {
                            hap_gpu_texture = hit.tex;
                            hap_srv = hit.srv;
                            hap_is_ycocg = hit.is_ycocg;
                        } else {
                            still_bg_texture = hit.tex;
                            still_bg_srv = hit.srv;
                        }
                        still_bg_w = hit.width;
                        still_bg_h = hit.height;
                        still_bg_subsampled = hit.subsampled;
                    } else if (device) {
                        // Keep the current still/video frame visible until the new image finishes decoding.
                        request_media_load(path, is_hap);
                    }
                } else if (is_video && mf_started) {
                    clear_still_on_video_frame = (still_bg_srv != nullptr || hap_srv != nullptr);
                    if (!video_player.start(
                            path, dxgi_manager.Get(), video_config.high_quality_10bit != 0, video_config.hw_video_decode != 0)) {
                        mf_worker_abandoned = true;
                    }
                } else if (is_video) {
                    notices.raise("video", quoted_file_name(path) + " cannot be played. " + mf_missing_reason());
                } else {
                    notices.raise("media", quoted_file_name(path) + " is not a kind of file Prezent can show on Windows.");
                }
            }
        }

        const bool retry_slide = slide_retry_owed && std::chrono::steady_clock::now() >= slide_retry_at;
        if (resync_all || retry_slide || snap.frame_revision != cached_revision) {
            cached_revision = snap.frame_revision;
            slide_retry_owed = false;
            ComPtr<ID3D11Texture2D> previous_tex = slide_tex;
            ComPtr<ID3D11ShaderResourceView> previous_srv = slide_srv;
            slide_tex.Reset();
            slide_srv.Reset();
            cached_slide_rgba.clear();

            if (!snap.is_blackout && core && prezent_has_deterministic_text_engine(core)) {
                const bool has_any_overlay =
                    snap.is_logo_active ||
                    snap.live_slide_text[0] != '\0' ||
                    snap.announcement_text[0] != '\0' ||
                    snap.active_props_text[0] != '\0' ||
                    snap.active_message_text[0] != '\0' ||
                    snap.mask_enabled;
                if (has_any_overlay) {
                    cached_slide_rgba.resize(static_cast<size_t>(slide_w) * static_cast<size_t>(slide_h) * 4);
                    if (prezent_render_styled_overlay_bitmap(
                            core, &snap, slide_w, slide_h,
                            cached_slide_rgba.data(), cached_slide_rgba.size()) != PREZENT_OK ||
                        !upload_rgba_texture(device.Get(), cached_slide_rgba.data(), slide_w, slide_h, slide_tex, slide_srv)) {
                        cached_slide_rgba.clear();
                        notices.raise("slide", "The slide text could not be drawn. The output shows the background only while Prezent keeps trying.");
                        slide_retry_owed = true;
                        slide_retry_at = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                    }
                }
            }
            if (!slide_retry_owed) notices.clear("slide");   // drawn, or nothing to draw any more

            // Keep cold-start first slide instant; after that allow smooth crossfade, fade-out, and fade-in from blank.
            if (snap.transition_duration_ms == 0 || !has_presented_slide || (!previous_srv && !slide_srv)) {
                prev_slide_tex.Reset();
                prev_slide_srv.Reset();
                transition_active = false;
                transition_duration_sec = 0.0f;
            } else {
                prev_slide_tex = previous_tex;
                prev_slide_srv = previous_srv;
                transition_active = true;
                transition_duration_sec = static_cast<float>(snap.transition_duration_ms) / 1000.0f;
                transition_start = std::chrono::steady_clock::now();
            }
            has_presented_slide = true;
        }
        resync_all = false;
    }

    void sync_broadcast(const PrezentRenderSnapshot& snap) {
        PrezentBroadcastStatus bstatus{};
        if (prezent_get_broadcast_status(core, &bstatus) != PREZENT_OK) return;

        // Audio-track playback, program recording and RTMP streaming do not exist in this backend
        // (see prezent_render_get_capabilities). The operator app refuses them up front with these same
        // words; this covers requests that arrive another way (remote control, a restored session).
        note_refused(audio_refused, bstatus.active_audio_track_path[0] != '\0',
                     "Audio track playback is not supported on Windows yet.");
        PrezentProductionStatus prod{};
        if (prezent_get_production_status(core, &prod) == PREZENT_OK) {
            note_refused(recording_refused, prod.is_recording != 0,
                         "Program recording is not supported on Windows yet.");
            note_refused(rtmp_refused, prod.is_streaming_rtmp != 0,
                         "RTMP streaming is not supported on Windows yet.");
        }

        sync_camera(bstatus.live_video_input_enabled != 0);

        PrezentDeckLinkConfig dl_cfg{};
        const bool dl_active = (prezent_decklink_get_config(core, &dl_cfg) == PREZENT_OK && dl_cfg.enabled != 0);
        const bool ndi_active = (bstatus.ndi_sender_active != 0);
        const bool output_started = (ndi_active && !ndi_was_active) || (dl_active && !decklink_was_active);
        ndi_was_active = ndi_active;
        decklink_was_active = dl_active;
        if (!ndi_active && !dl_active) {
            std::vector<uint8_t>().swap(ndi_stream_rgba);
        } else if (output_started || ndi_pushed_revision != snap.frame_revision) {
            PrezentRenderSnapshot stream_snap{};
            if (prezent_get_screen_render_snapshot(core, "screen_livestream", &stream_snap) == PREZENT_OK &&
                prezent_has_deterministic_text_engine(core)) {
                constexpr uint32_t kNdiW = 1920;
                constexpr uint32_t kNdiH = 1080;
                ndi_stream_rgba.assign(static_cast<size_t>(kNdiW) * kNdiH * 4, 0);
                if (prezent_render_styled_overlay_bitmap(
                        core, &stream_snap, kNdiW, kNdiH,
                        ndi_stream_rgba.data(), ndi_stream_rgba.size()) == PREZENT_OK) {
                    if (bstatus.ndi_sender_active) {
                        prezent_submit_ndi_rgba_frame(core, ndi_stream_rgba.data(), kNdiW, kNdiH);
                    }
                    if (dl_active) {
                        prezent_decklink_submit_rgba_frame(core, ndi_stream_rgba.data(), kNdiW, kNdiH);
                    }
                    ndi_pushed_revision = snap.frame_revision;
                }
            }
        }

        prezent_get_screen_warp(core, snap.screen_id, &cached_warp);
    }

    void update_uniforms(const LayerUniforms& u) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(uniform_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &u, sizeof(u));
            context->Unmap(uniform_cb.Get(), 0);
        }
    }

    void draw_quad_srv(const LayerUniforms& u, ID3D11ShaderResourceView* srv0, ID3D11ShaderResourceView* srv1, ID3D11PixelShader* ps) {
        if (!srv0 || !ps) return;
        update_uniforms(u);
        ID3D11ShaderResourceView* srvs[2] = { srv0, srv1 };
        context->PSSetShader(ps, nullptr, 0);
        context->PSSetShaderResources(0, 2, srvs);
        context->Draw(4, 0);
        ID3D11ShaderResourceView* nulls[2] = { nullptr, nullptr };
        context->PSSetShaderResources(0, 2, nulls);
    }

    void render_target(OutputSwapChain& target, const PrezentRenderSnapshot& snap, float alpha_t, bool copy_to_spout) {
        if (!target.swap_chain || !target.rtv || !context) return;

        ID3D11RenderTargetView* rtv = target.rtv.Get();
        context->OMSetRenderTargets(1, &rtv, nullptr);

        const float clear_col[4] = { 0.0f, 0.0f, 0.0f, snap.transparent_background ? 0.0f : 1.0f };
        context->ClearRenderTargetView(rtv, clear_col);

        D3D11_VIEWPORT vp{};
        vp.Width = static_cast<float>(target.width);
        vp.Height = static_cast<float>(target.height);
        vp.MaxDepth = 1.0f;
        context->RSSetViewports(1, &vp);
        context->RSSetState(no_cull_rs.Get());
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->VSSetShader(fullscreen_vs.Get(), nullptr, 0);

        ID3D11Buffer* cbs[1] = { uniform_cb.Get() };
        context->VSSetConstantBuffers(0, 1, cbs);
        context->PSSetConstantBuffers(0, 1, cbs);
        ID3D11SamplerState* samps[1] = { linear_sampler.Get() };
        context->PSSetSamplers(0, 1, samps);

        LayerUniforms u{};
        apply_warp_uniforms(u, cached_warp);

        // Layer 1: Screen Color Backdrop (with GPU Corner-Pin Warp, LED Crop & 4-Edge Gamma Blend)
        if (!snap.transparent_background && (snap.active_layers_mask & PREZENT_LAYER_SCREEN_COLOR) != 0) {
            u.tint[0] = snap.bg_r; u.tint[1] = snap.bg_g; u.tint[2] = snap.bg_b; u.tint[3] = snap.bg_a;
            u.opacity = 1.0f;
            u.is_blackout = snap.is_blackout ? 1.0f : 0.0f;
            u.color_mode = 0.0f;
            context->OMSetBlendState(opaque_blend.Get(), nullptr, 0xFFFFFFFFu);
            update_uniforms(u);
            context->PSSetShader(backdrop_ps.Get(), nullptr, 0);
            context->Draw(4, 0);
        }

        context->OMSetBlendState(premul_blend.Get(), nullptr, 0xFFFFFFFFu);

        if (!snap.is_blackout) {
            // Layer 2: Zero-Copy Live Camera Input (Media Foundation DXVA NV12 / BGRA)
            if ((snap.active_layers_mask & PREZENT_LAYER_VIDEO_INPUT) != 0 && camera_input.surface.has_frame) {
                u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
                u.opacity = 1.0f; u.color_mode = 0.0f;
                draw_quad_srv(
                    u,
                    camera_input.surface.y_or_bgra_srv.Get(),
                    camera_input.surface.uv_srv.Get(),
                    camera_input.surface.is_nv12 ? nv12_ps.Get() : blit_ps.Get());
            }

            // Layer 3: Hardware HAP BC1/BC3/YCoCg OR Zero-Copy DXVA Video Background OR Still Image
            if ((snap.active_layers_mask & PREZENT_LAYER_MEDIA) != 0) {
                u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
                u.opacity = 1.0f;
                if (hap_srv) {
                    u.color_mode = hap_is_ycocg ? 1.0f : 0.0f;
                    draw_quad_srv(u, hap_srv.Get(), nullptr, blit_ps.Get());
                } else if (still_bg_srv) {
                    u.color_mode = 0.0f;
                    draw_quad_srv(u, still_bg_srv.Get(), nullptr, blit_ps.Get());
                } else if (video_player.surface.has_frame) {
                    u.color_mode = 0.0f;
                    draw_quad_srv(
                        u,
                        video_player.surface.y_or_bgra_srv.Get(),
                        video_player.surface.uv_srv.Get(),
                        video_player.surface.is_nv12 ? nv12_ps.Get() : blit_ps.Get());
                }
            }

            // Layers 4-8: Smooth GPU Crossfade Deterministic Slide / Announcements / Props / Captions / Mask
            u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
            u.color_mode = 0.0f;
            if (prev_slide_srv && alpha_t < 0.999f) {
                u.opacity = 1.0f - alpha_t;
                draw_quad_srv(u, prev_slide_srv.Get(), nullptr, blit_ps.Get());
            }
            if (slide_srv) {
                u.opacity = alpha_t;
                draw_quad_srv(u, slide_srv.Get(), nullptr, blit_ps.Get());
            }
        }

        // Copy live composited frame straight to zero-copy Spout2 DXGI shared texture when resolution matches
        if (copy_to_spout && spout_shared_texture && target.back_buffer && target.width == 1920 && target.height == 1080) {
            context->CopyResource(spout_shared_texture.Get(), target.back_buffer.Get());
        }

        // Tearing is only legal with sync interval 0, on a chain created with the tearing flag.
        const bool tear = !video_config.vsync_enabled && target.allow_tearing;
        // Present is called on the operator's UI thread, and with sync interval 1 it can wait for a
        // vertical blank. Only the audience output is allowed to, and at most once per refresh of its
        // display, so one call never waits for two. A flip-model present with interval 0 and no
        // tearing flag still does not tear: it replaces the frame that is queued.
        UINT sync_interval = 0;
        if (video_config.vsync_enabled && &target == &audience) {
            const auto now = std::chrono::steady_clock::now();
            const std::chrono::duration<double> refresh(1.0 / std::max(24.0, display_refresh_hz));
            if (now - audience_vsync_present >= refresh * 0.75) {
                sync_interval = 1;
                audience_vsync_present = now;
            }
        }
        const HRESULT hr = target.swap_chain->Present(sync_interval, tear ? DXGI_PRESENT_ALLOW_TEARING : 0u);
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            // The device is rebuilt at the top of the next present, never from inside a frame.
            mark_device_lost(kDeviceLostNotice);
        } else if (FAILED(hr)) {
            // This chain takes no more frames (its window went away, a mode switch went wrong).
            // Drop it; rebind_missing_outputs builds a new one.
            target.release_gpu_resources();
        }
    }
};

extern "C" {

PrezentRenderer* prezent_render_create(PrezentEngine* core) try {
    if (!core) return nullptr;
    auto renderer = std::make_unique<PrezentRenderer>();
    renderer->core = core;
    // Media Foundation is started once for the life of the renderer. Without it (not installed, or it
    // fails to start) stills and slides still work; video and camera do not.
    renderer->mf_available = media_foundation_present();
    if (!renderer->mf_available) {
        renderer->notices.post("Video playback needs the Windows Media Feature Pack. Slides and images work without it.");
    } else {
        renderer->mf_started = SUCCEEDED(MFStartup(MF_VERSION));
        if (!renderer->mf_started) {
            renderer->notices.post("Windows video support (Media Foundation) could not start. Video files and cameras are unavailable.");
        }
    }
    if (!renderer->init_d3d11(-1)) return nullptr;
    return renderer.release();
}
PREZENT_ABI_CATCH("prezent_render_create", nullptr)

void prezent_render_destroy(PrezentRenderer* renderer) try {
    delete renderer;
} catch (...) {
    log_caught("prezent_render_destroy");
}

const char* prezent_render_backend_name(const PrezentRenderer* renderer) try {
    if (!renderer) return "Direct3D 11 + Media Foundation (Win32)";
    return renderer->backend_name_cache.c_str();
}
PREZENT_ABI_CATCH("prezent_render_backend_name", "Direct3D 11")

int32_t prezent_render_list_gpu_adapters(
    const PrezentRenderer* renderer,
    PrezentGpuAdapterInfo* out_adapters,
    int32_t max_adapters) try {
    if (!renderer || !out_adapters || max_adapters <= 0) return 0;
    const int32_t n = std::min(static_cast<int32_t>(renderer->adapters.size()), max_adapters);
    for (int32_t i = 0; i < n; ++i) {
        out_adapters[i] = renderer->adapters[static_cast<size_t>(i)].info;
    }
    return n;
}
PREZENT_ABI_CATCH("prezent_render_list_gpu_adapters", 0)

PrezentStatus prezent_render_get_active_gpu_info(
    const PrezentRenderer* renderer,
    PrezentGpuAdapterInfo* out_info) try {
    if (!renderer || !out_info) return PREZENT_ERR_INVALID_ARG;
    *out_info = renderer->active_gpu;
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_active_gpu_info", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_select_gpu_adapter(
    PrezentRenderer* renderer,
    int32_t adapter_index) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    if (adapter_index < 0 || static_cast<size_t>(adapter_index) >= renderer->adapters.size()) {
        return PREZENT_ERR_INVALID_ARG;
    }
    if (renderer->init_d3d11(adapter_index)) {
        renderer->device_lost = false;
        return PREZENT_OK;
    }
    // No device at all now: present keeps trying to get one back.
    renderer->mark_device_lost("That graphics adapter could not be started. Prezent keeps trying.");
    return PREZENT_ERR_IO;
}
PREZENT_ABI_CATCH("prezent_render_select_gpu_adapter", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_attach_preview_surface(
    PrezentRenderer* renderer,
    void* native_surface_handle,
    uint32_t width,
    uint32_t height) try {
    if (!renderer || !native_surface_handle) return PREZENT_ERR_INVALID_ARG;
    HWND hwnd = reinterpret_cast<HWND>(native_surface_handle);
    return renderer->bind_swap_chain(renderer->preview, hwnd, width, height, false)
        ? PREZENT_OK
        : PREZENT_ERR_IO;
}
PREZENT_ABI_CATCH("prezent_render_attach_preview_surface", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_open_audience_output(
    PrezentRenderer* renderer,
    int32_t display_index) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    if (!ensure_window_class_registered()) return PREZENT_ERR_IO;

    const std::vector<DisplayTarget> monitors = enumerate_monitors();
    const DisplayTarget* chosen = nullptr;
    if (display_index >= 0 && static_cast<size_t>(display_index) < monitors.size()) {
        chosen = &monitors[static_cast<size_t>(display_index)];
    } else {
        // "Pick one for me" means the projector: the first display that is not the operator's.
        for (const DisplayTarget& m : monitors) {
            if (!m.is_primary) {
                chosen = &m;
                break;
            }
        }
    }
    // With a single display there is no projector. Falling back to it would put a topmost
    // fullscreen window over the operator's only screen.
    if (!chosen) return PREZENT_ERR_NOT_FOUND;

    const RECT r = chosen->bounds;
    const uint32_t w = static_cast<uint32_t>(r.right - r.left);
    const uint32_t h = static_cast<uint32_t>(r.bottom - r.top);

    // WS_EX_NOACTIVATE + SW_SHOWNOACTIVATE: opening the output must never take keyboard focus away
    // from the operator window mid-service.
    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kAudienceWindowClass,
        L"Prezent Audience Output",
        WS_POPUP,
        r.left, r.top, static_cast<int>(w), static_cast<int>(h),
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd) return PREZENT_ERR_IO;

    // From here the renderer owns the window (bind_swap_chain records it even when it fails).
    if (!renderer->bind_swap_chain(renderer->audience, hwnd, w, h, true)) {
        if (renderer->audience.hwnd != hwnd) DestroyWindow(hwnd);
        renderer->audience.reset();
        return PREZENT_ERR_IO;
    }
    renderer->audience_device = chosen->device_name;
    renderer->audience_label = display_label(chosen->device_name);
    renderer->audience_companions.clear();
    for (const DisplayTarget& m : monitors) {
        if (m.device_name != chosen->device_name) renderer->audience_companions.push_back(m.device_name);
    }
    renderer->audience_allow_primary = chosen->is_primary;
    renderer->audience_parked = false;
    renderer->seen_display_epoch = g_display_epoch.load(std::memory_order_relaxed);
    renderer->update_display_refresh();
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    // The output is open whatever this first frame does; a failed frame is retried by the next present.
    prezent_render_present_frame(renderer);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_open_audience_output", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_close_audience_output(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->audience.release_gpu_resources();
    renderer->flush_output_refs();
    renderer->audience.reset();
    renderer->audience_device.clear();
    renderer->audience_label.clear();
    renderer->audience_companions.clear();
    renderer->audience_allow_primary = false;
    renderer->audience_parked = false;
    renderer->notices.clear("audience-chain");
    renderer->update_display_refresh();
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_close_audience_output", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_get_output_status(
    const PrezentRenderer* renderer,
    PrezentRenderOutputStatus* out_status) try {
    if (!renderer || !out_status) return PREZENT_ERR_INVALID_ARG;
    // Asked of Windows every time rather than cached, so it is right even between presents.
    const std::vector<DisplayTarget> monitors = enumerate_monitors();
    PrezentRenderOutputStatus s{};
    s.display_count = static_cast<int32_t>(monitors.size());
    if (renderer->audience.hwnd) {
        s.is_open = 1;
        s.display_id = display_number(renderer->audience_device);
        write_cstr(s.display_name, sizeof(s.display_name), renderer->audience_label);
        for (const DisplayTarget& m : monitors) {
            if (m.device_name == renderer->audience_device) {
                s.display_connected = 1;
                s.is_on_primary = m.is_primary ? 1 : 0;
                break;
            }
        }
    }
    *out_status = s;
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_output_status", PREZENT_ERR_INTERNAL)

int32_t prezent_render_list_displays(
    const PrezentRenderer* renderer,
    PrezentRenderDisplayInfo* out_displays,
    int32_t max_displays) try {
    if (!renderer || !out_displays || max_displays <= 0) return 0;
    // Same list, same order as open_audience_output's display_index; same id and name as the output status.
    const std::vector<DisplayTarget> monitors = enumerate_monitors();
    const size_t n = std::min(monitors.size(), static_cast<size_t>(max_displays));
    for (size_t i = 0; i < n; ++i) {
        const DisplayTarget& m = monitors[i];
        PrezentRenderDisplayInfo info{};
        info.display_id = display_number(m.device_name);
        info.width = static_cast<int32_t>(m.bounds.right - m.bounds.left);
        info.height = static_cast<int32_t>(m.bounds.bottom - m.bounds.top);
        info.is_primary = m.is_primary ? 1 : 0;
        write_cstr(info.name, sizeof(info.name), display_label(m.device_name));   // cut between code points
        out_displays[i] = info;
    }
    return static_cast<int32_t>(n);
}
PREZENT_ABI_CATCH("prezent_render_list_displays", 0)

uint32_t prezent_render_get_capabilities(const PrezentRenderer* renderer) try {
    if (!renderer) return 0;
    // Audio tracks, program recording and RTMP streaming are not implemented in this backend. The
    // camera (like video files) needs Media Foundation.
    return renderer->mf_started ? PREZENT_RENDER_CAP_LIVE_CAMERA : 0u;
}
PREZENT_ABI_CATCH("prezent_render_get_capabilities", 0u)

uint32_t prezent_render_get_last_notice(const PrezentRenderer* renderer, char* out_message, size_t message_cap) try {
    if (out_message && message_cap > 0) out_message[0] = '\0';
    if (!renderer) return 0;
    return renderer->notices.read(out_message, message_cap);
}
PREZENT_ABI_CATCH("prezent_render_get_last_notice", 0u)

PrezentStatus prezent_render_get_recording_path(const PrezentRenderer* renderer, char* out_path, size_t path_cap) try {
    if (!renderer || !out_path || path_cap == 0) return PREZENT_ERR_INVALID_ARG;
    out_path[0] = '\0';   // this backend never records (see prezent_render_get_capabilities)
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_recording_path", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_set_video_config(
    PrezentRenderer* renderer,
    const PrezentVideoPlaybackConfig* config) try {
    if (!renderer || !config) return PREZENT_ERR_INVALID_ARG;
    PrezentVideoPlaybackConfig clean = *config;
    if (clean.target_refresh_hz > 0) {
        clean.target_refresh_hz = std::clamp<uint32_t>(clean.target_refresh_hz, 24, 240);
    }
    renderer->video_config = clean;
    renderer->update_display_refresh();
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_set_video_config", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_get_video_config(
    const PrezentRenderer* renderer,
    PrezentVideoPlaybackConfig* out_config) try {
    if (!renderer || !out_config) return PREZENT_ERR_INVALID_ARG;
    *out_config = renderer->video_config;
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_video_config", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_get_playback_telemetry(
    const PrezentRenderer* renderer,
    PrezentPlaybackTelemetry* out_telemetry) try {
    if (!renderer || !out_telemetry) return PREZENT_ERR_INVALID_ARG;
    PrezentPlaybackTelemetry t{};
    t.display_refresh_hz = renderer->display_refresh_hz;
    // What the frame on screen really is (all zero until a video has delivered its first frame).
    const FrameFormat& vf = renderer->video_player.format;
    const D3D11VideoSurface& vs = renderer->video_player.surface;
    t.target_refresh_hz = renderer->target_refresh_hz();
    t.measured_fps = renderer->measured_fps;
    t.video_fps = vf.fps;
    t.video_width = vf.crop_w > 0 ? vf.crop_w : renderer->still_bg_w;
    t.video_height = vf.crop_h > 0 ? vf.crop_h : renderer->still_bg_h;
    t.total_frames = renderer->total_frames;
    t.dropped_frames = renderer->dropped_frames + renderer->video_player.dropped_video_frames();
    t.vsync_locked = renderer->video_config.vsync_enabled ? 1 : 0;
    t.is_10bit_pipeline = (vf.pixel == DXGI_FORMAT_P010) ? 1 : 0;
    t.hw_decode_active = vs.has_frame
        ? (vs.cpu_planes ? 0 : 1)
        : ((renderer->video_config.hw_video_decode && renderer->active_gpu.supports_hw_video_decode) ? 1 : 0);
    const char* pix = "BGRA8";
    if (renderer->hap_srv && renderer->hap_is_ycocg) {
        pix = "HAP Q GPU";
    } else if (renderer->still_bg_srv && renderer->still_bg_subsampled) {
        pix = "BGRA8 Subsampled GPU";
    } else if (vf.pixel == DXGI_FORMAT_P010) {
        pix = "P010 10-bit HDR";
    } else if (vf.pixel == DXGI_FORMAT_NV12) {
        pix = vs.cpu_planes ? "NV12" : "NV12 Zero-Copy";
    }
    write_cstr(t.pixel_format, sizeof(t.pixel_format), pix);
    write_cstr(t.pacer_mode, sizeof(t.pacer_mode),
               renderer->video_config.vsync_enabled ? "DXGI Flip-Discard VSync" : "DXGI Flip-Discard VRR/Tearing");
    *out_telemetry = t;
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_playback_telemetry", PREZENT_ERR_INTERNAL)

bool prezent_render_needs_continuous_present(const PrezentRenderer* renderer) try {
    if (!renderer) return false;
    // A lost device and a pending display change are both resolved inside present, so the host must
    // keep calling it until they are.
    if (renderer->device_lost || !renderer->device) return true;
    if (renderer->output_chain_missing()) return true;   // retried from present
    if (renderer->audience.hwnd &&
        (g_display_epoch.load(std::memory_order_relaxed) != renderer->seen_display_epoch ||
         std::chrono::steady_clock::now() < renderer->display_settle_until)) {
        return true;
    }
    if (renderer->media_load_in_flight || renderer->slide_retry_owed) return true;
    if (!renderer->video_player.active_path.empty()) return true;
    // Also while a wanted camera is between tries: the reconnect happens inside present.
    if (renderer->camera_input.active || (renderer->camera_wanted && renderer->mf_started)) return true;
    if (renderer->transition_active || renderer->prev_slide_srv != nullptr) return true;
    if (!renderer->core) return false;
    // Match macOS parity: any core change (LAN remote, MIDI, timers, NDI/DeckLink/camera toggle)
    // requires a present even when no host UI action triggered one.
    if (prezent_get_state_revision(renderer->core) != renderer->rendered_state_revision) return true;
    PrezentBroadcastStatus bstatus{};
    if (prezent_get_broadcast_status(renderer->core, &bstatus) == PREZENT_OK) {
        if ((bstatus.live_video_input_enabled != 0) != renderer->camera_wanted) return true;
        if ((bstatus.ndi_sender_active != 0) != renderer->ndi_was_active) return true;
    }
    PrezentDeckLinkConfig dl_cfg{};
    if (prezent_decklink_get_config(renderer->core, &dl_cfg) == PREZENT_OK &&
        (dl_cfg.enabled != 0) != renderer->decklink_was_active) {
        return true;
    }
    return false;
}
PREZENT_ABI_CATCH("prezent_render_needs_continuous_present", false)

PrezentStatus prezent_render_present_frame(PrezentRenderer* renderer) try {
    if (!renderer || !renderer->core) return PREZENT_ERR_INVALID_ARG;
    // GPU gone (driver update, TDR, unplugged dock): report it, and try again on the next call.
    if (!renderer->ensure_device()) return PREZENT_ERR_IO;

    const uint64_t state_revision = prezent_get_state_revision(renderer->core);
    PrezentRenderSnapshot snap{};
    if (prezent_get_render_snapshot(renderer->core, &snap) != PREZENT_OK) {
        return PREZENT_ERR_INVALID_ARG;
    }
    renderer->reconcile_audience_display();
    renderer->rebind_missing_outputs();
    renderer->sync_media_and_slide(snap);
    renderer->sync_broadcast(snap);
    renderer->pump_video();

    float alpha_t = 1.0f;
    if (renderer->transition_active && renderer->transition_duration_sec > 0.001f) {
        const float elapsed = std::chrono::duration<float>(
            std::chrono::steady_clock::now() - renderer->transition_start).count();
        const float lin = std::clamp(elapsed / renderer->transition_duration_sec, 0.0f, 1.0f);
        alpha_t = lin * lin * (3.0f - 2.0f * lin);
        if (lin >= 1.0f) {
            renderer->prev_slide_srv.Reset();
            renderer->prev_slide_tex.Reset();
            renderer->transition_active = false;
            alpha_t = 1.0f;
        }
    } else {
        renderer->prev_slide_srv.Reset();
        renderer->prev_slide_tex.Reset();
        renderer->transition_active = false;
    }

    // Audience (projector) output FIRST: a stalled preview swap chain must never delay live output.
    if (!renderer->audience_parked) {
        renderer->render_target(renderer->audience, snap, alpha_t, true);
    }
    renderer->render_target(renderer->preview, snap, alpha_t, !renderer->audience.swap_chain);
    renderer->rendered_state_revision = renderer->device_lost ? UINT64_MAX : state_revision;
    renderer->record_frame_presented();
    // Present reported the device gone part-way through this frame: the frame did not reach the screen.
    return renderer->device_lost ? PREZENT_ERR_IO : PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_present_frame", PREZENT_ERR_INTERNAL)

} // extern "C"
