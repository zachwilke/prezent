#include "prezent_render_c.h"
#include "av_audio_sync.hpp"
#include "av_sync_measure.hpp"
#include "av_sync_test.hpp"
#include "hap_decoder.hpp"
#include "overlay_cache.hpp"
#include "test_pattern_generator.hpp"
#include "video_delay_ring.hpp"

// NOMINMAX / WIN32_LEAN_AND_MEAN normally come from CMake; keep the file self-sufficient.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <ksmedia.h>
#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif
#include <codecapi.h>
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
#include <cmath>
#include <condition_variable>
#include <cstddef>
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
    float2 slide_offset;
    float4 avsync_params; // x = phase_ms [-500..+500], y = flash [0..1], z = frame_60 [0..59], w = 1 test, 2 measurement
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
    o.position = float4(ndc + slide_offset, 0.0, 1.0);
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
    // Automatic A/V measurement (w = 2): the whole picture is the flash, a sharp full-white hold the
    // camera can time. Black between beats.
    if (avsync_params.w > 1.5) {
        float hold = saturate(avsync_params.y);
        c = float4(hold, hold, hold, 1.0);
    }
    // A/V sync test: moving parts drawn per frame over the static plate (same geometry as the Metal shader).
    else if (avsync_params.w > 0.5) {
        float phase_ms = avsync_params.x;
        float flash = saturate(avsync_params.y);
        float2 uv = i.uv;
        if (flash > 0.01) {
            if (uv.x >= 0.344 && uv.x <= 0.656 && uv.y >= 0.206 && uv.y <= 0.414) {
                c.rgb = lerp(c.rgb, float3(1.0, 1.0, 1.0), flash);
            }
            if (uv.x < 0.011 || uv.x > 0.989 || uv.y < 0.018 || uv.y > 0.982) {
                c.rgb = lerp(c.rgb, float3(1.0, 1.0, 1.0), flash * 0.92);
            }
        }
        float u_bar = 0.5 + (clamp(phase_ms, -500.0, 500.0) / 500.0) * 0.42;
        if (uv.y >= 0.502 && uv.y <= 0.698) {
            float dx = abs(uv.x - u_bar);
            float core = 1.0 - smoothstep(0.0022, 0.0046, dx);
            float glow = (1.0 - smoothstep(0.004, 0.016, dx)) * 0.42;
            float3 bar_col = lerp(float3(0.133, 0.875, 0.985), float3(1.0, 0.96, 0.82), flash);
            c.rgb = lerp(c.rgb, bar_col, saturate(core + glow));
        }
        if (uv.y >= 0.486 && uv.y < 0.502) {
            float t = (0.502 - uv.y) / 0.016;
            if (abs(uv.x - u_bar) <= (0.002 + t * 0.009)) {
                c.rgb = lerp(float3(0.133, 0.875, 0.985), float3(1.0, 1.0, 1.0), flash);
            }
        }
        if (uv.x >= 0.08 && uv.x <= 0.92 && uv.y >= 0.774 && uv.y <= 0.846) {
            float norm_x = (uv.x - 0.08) / 0.84;
            float cell_idx = floor(norm_x * 30.0);
            float active_cell = floor(((phase_ms + 250.0) / 500.0) * 30.0);
            if (phase_ms >= -250.0 && phase_ms < 250.0 && abs(cell_idx - active_cell) < 0.5) {
                float cell_local = frac(norm_x * 30.0);
                if (cell_local > 0.10 && cell_local < 0.90) {
                    float3 cell_col = (abs(active_cell - 15.0) < 0.5)
                        ? float3(1.0, 0.92, 0.35)
                        : float3(0.133, 0.827, 0.933);
                    c.rgb = lerp(c.rgb, cell_col, 0.90);
                }
            }
        }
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
    float slide_offset[2];
    float avsync_params[4];   // HLSL float4: must start on a 16-byte register boundary
};

static_assert(sizeof(LayerUniforms) % 16 == 0, "D3D11 constant buffer must be 16-byte aligned");
static_assert(offsetof(LayerUniforms, avsync_params) == 112, "avsync_params must match the HLSL cbuffer offset");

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

bool upload_or_update_rgba_texture(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    const uint8_t* rgba,
    uint32_t w,
    uint32_t h,
    ComPtr<ID3D11Texture2D>& io_tex,
    ComPtr<ID3D11ShaderResourceView>& io_srv) {
    if (!dev || !ctx || !rgba || w == 0 || h == 0) return false;
    if (io_tex && io_srv) {
        D3D11_TEXTURE2D_DESC existing{};
        io_tex->GetDesc(&existing);
        if (existing.Width == w && existing.Height == h && existing.Usage == D3D11_USAGE_DEFAULT) {
            ctx->UpdateSubresource(io_tex.Get(), 0, nullptr, rgba, w * 4, 0);
            return true;
        }
    }
    io_tex.Reset();
    io_srv.Reset();
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgba;
    init.SysMemPitch = w * 4;
    if (FAILED(dev->CreateTexture2D(&desc, &init, &io_tex))) return false;
    if (FAILED(dev->CreateShaderResourceView(io_tex.Get(), nullptr, &io_srv))) {
        io_tex.Reset();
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

// Shared bridge between MediaFoundationVideoPlayer (video + audio decoders) and WinWasapiAudioEngine
// (hardware WASAPI output). Carries bounded float32 stereo PCM plus the hardware-audio master clock
// so Windows video playback has click-free audio locked to the DAC with zero long-term quartz drift.
struct VideoAudioBridge {
    prezent::av::StereoAudioPcmFifo fifo{48000};
    prezent::av::AudioMasterClock master_clock;
    std::atomic<uint64_t> epoch{1};
    std::atomic<bool> has_audio_stream{false};
    std::atomic<bool> audio_probed{false};
    std::atomic<bool> active{false};
    std::atomic<bool> playing{false};
    std::atomic<bool> audio_primed{false};
    std::atomic<bool> video_primed{false};
    std::atomic<float> target_gain{0.0f};
    std::atomic<uint32_t> target_sample_rate{48000};
    std::atomic<uint64_t> flush_epoch{0};
};

// What a reader thread is asked to open. It owns its copy, including the reference on the device manager.
struct FrameSourceRequest {
    bool camera = false;                         // false: the video file at `path`
    std::wstring path;
    ComPtr<IMFDXGIDeviceManager> dxgi_manager;   // null: decode / convert in software
    bool prefer_10bit = false;
    bool hw_decode = true;
    bool loop_enabled = true;
    std::shared_ptr<VideoAudioBridge> audio_bridge;
};

// Creating a source reader blocks for as long as the disk, network share or codec takes (seconds on a
// dead share): reader thread only, never the UI thread.
bool open_video_reader(const FrameSourceRequest& req, ComPtr<IMFSourceReader>& reader, FrameFormat& format, int64_t& out_duration_100ns) {
    out_duration_100ns = 0;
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

    PROPVARIANT dur_var{};
    PropVariantInit(&dur_var);
    if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &dur_var))) {
        if (dur_var.vt == VT_UI8) out_duration_100ns = static_cast<int64_t>(dur_var.uhVal.QuadPart);
        else if (dur_var.vt == VT_I8) out_duration_100ns = static_cast<int64_t>(dur_var.hVal.QuadPart);
    }
    PropVariantClear(&dur_var);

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
    // Tier 1.4: Media Playback Transport controls (shared with worker thread)
    std::atomic<bool> paused{false};
    std::atomic<bool> looping{true};
    std::atomic<bool> eof_stopped{false};
    std::atomic<bool> eof_notify_pending{false};
    std::atomic<int64_t> position_100ns{0};
    std::atomic<int64_t> duration_100ns{0};
    std::atomic<int64_t> trim_in_100ns{0};
    std::atomic<int64_t> trim_out_100ns{0};
    int64_t pending_seek_100ns = -1;       // guarded by `mu` (video stream)
    int64_t pending_audio_seek_100ns = -1; // guarded by `mu` (audio stream)
    std::shared_ptr<VideoAudioBridge> audio_bridge;
};

bool configure_mf_audio_pcm_type(IMFSourceReader* reader, uint32_t sample_rate) {
    ComPtr<IMFMediaType> pcm_type;
    if (FAILED(MFCreateMediaType(&pcm_type)) || !pcm_type) return false;
    if (FAILED(pcm_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
        FAILED(pcm_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float)) ||
        FAILED(pcm_type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2)) ||
        FAILED(pcm_type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sample_rate)) ||
        FAILED(pcm_type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32))) {
        return false;
    }
    return SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, pcm_type.Get()));
}

// Dedicated audio decoder thread for video files. Feeds float32 stereo PCM at the active WASAPI sample
// rate into VideoAudioBridge so slow 4K/8K video decode spikes or VFR frames can never starve audio.
void video_audio_reader_main(
    std::shared_ptr<WorkerSignal> audio_sig,
    std::shared_ptr<FrameReaderState> st,
    std::wstring path) {
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::shared_ptr<VideoAudioBridge> bridge = st ? st->audio_bridge : nullptr;
    {
        ComPtr<IMFSourceReader> reader;
        try {
            if (bridge && !path.empty()) {
                const DWORD audio_stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
                uint32_t cur_sr = std::max<uint32_t>(8000u, bridge->target_sample_rate.load(std::memory_order_acquire));
                const bool opened =
                    SUCCEEDED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader)) && reader &&
                    SUCCEEDED(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE)) &&
                    SUCCEEDED(reader->SetStreamSelection(audio_stream, TRUE)) &&
                    configure_mf_audio_pcm_type(reader.Get(), cur_sr);
                bridge->has_audio_stream.store(opened, std::memory_order_release);
                bridge->audio_probed.store(true, std::memory_order_release);
                if (!opened) {
                    bridge->audio_primed.store(true, std::memory_order_release);
                } else {
                    using clock = std::chrono::steady_clock;
                    bool audio_eof_waiting = false;
                    uint64_t local_epoch = bridge->epoch.load(std::memory_order_acquire);
                    clock::time_point prime_wait_start = clock::now();

                    for (;;) {
                        int64_t seek_req = -1;
                        bool should_stop = false;
                        {
                            std::lock_guard<std::mutex> slk(audio_sig->mu);
                            should_stop = audio_sig->stop;
                        }
                        if (should_stop) break;

                        {
                            std::lock_guard<std::mutex> lk(st->mu);
                            if (st->stop) break;
                            if (st->pending_audio_seek_100ns >= 0) {
                                seek_req = st->pending_audio_seek_100ns;
                                st->pending_audio_seek_100ns = -1;
                            }
                        }

                        if (seek_req >= 0) {
                            PROPVARIANT pos{};
                            pos.vt = VT_I8;
                            pos.hVal.QuadPart = seek_req;
                            if (SUCCEEDED(reader->SetCurrentPosition(GUID_NULL, pos))) {
                                audio_eof_waiting = false;
                                local_epoch = bridge->epoch.load(std::memory_order_acquire);
                                prime_wait_start = clock::now();
                            }
                        }

                        const uint64_t cur_ep = bridge->epoch.load(std::memory_order_acquire);
                        if (cur_ep != local_epoch) {
                            local_epoch = cur_ep;
                            prime_wait_start = clock::now();
                        }

                        const bool paused_or_done =
                            st->paused.load(std::memory_order_acquire) ||
                            st->eof_stopped.load(std::memory_order_acquire);
                        if (paused_or_done) {
                            bridge->playing.store(false, std::memory_order_release);
                            std::unique_lock<std::mutex> lk(audio_sig->mu);
                            audio_sig->cv.wait_for(lk, std::chrono::milliseconds(10), [&] { return audio_sig->stop; });
                            continue;
                        }

                        const uint32_t want_sr = std::max<uint32_t>(8000u, bridge->target_sample_rate.load(std::memory_order_acquire));
                        if (want_sr != cur_sr) {
                            if (configure_mf_audio_pcm_type(reader.Get(), want_sr)) {
                                cur_sr = want_sr;
                                bridge->fifo.reset(local_epoch);
                            }
                        }

                        if (!bridge->playing.load(std::memory_order_acquire) &&
                            bridge->audio_primed.load(std::memory_order_acquire)) {
                            const bool vid_ready = bridge->video_primed.load(std::memory_order_acquire);
                            const bool timed_out = (clock::now() - prime_wait_start) >= std::chrono::milliseconds(250);
                            if (vid_ready || timed_out) {
                                bridge->playing.store(true, std::memory_order_release);
                            }
                        }

                        const size_t target_fill = static_cast<size_t>(cur_sr) / 4u; // 250 ms bounded lookahead
                        if (audio_eof_waiting || bridge->fifo.buffered_frames() >= target_fill) {
                            bridge->audio_primed.store(true, std::memory_order_release);
                            std::unique_lock<std::mutex> lk(audio_sig->mu);
                            audio_sig->cv.wait_for(lk, std::chrono::milliseconds(6), [&] { return audio_sig->stop; });
                            continue;
                        }

                        DWORD flags = 0;
                        LONGLONG ts = 0;
                        ComPtr<IMFSample> sample;
                        const HRESULT hr = reader->ReadSample(audio_stream, 0, nullptr, &flags, &ts, &sample);
                        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR) != 0) {
                            audio_eof_waiting = true;
                            bridge->audio_primed.store(true, std::memory_order_release);
                            continue;
                        }
                        const int64_t trim_in = st->trim_in_100ns.load(std::memory_order_acquire);
                        const int64_t trim_out = st->trim_out_100ns.load(std::memory_order_acquire);
                        const bool hit_trim_out = sample && trim_out > trim_in + 1000000LL && ts >= trim_out;
                        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0 || hit_trim_out) {
                            audio_eof_waiting = true;
                            bridge->audio_primed.store(true, std::memory_order_release);
                            continue;
                        }
                        if (!sample) continue;

                        ComPtr<IMFMediaBuffer> buf;
                        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                            BYTE* ptr = nullptr;
                            DWORD cur_len = 0;
                            if (SUCCEEDED(buf->Lock(&ptr, nullptr, &cur_len)) && ptr && cur_len >= sizeof(float) * 2u) {
                                const size_t total_frames = static_cast<size_t>(cur_len) / (sizeof(float) * 2u);
                                const auto* fp = reinterpret_cast<const float*>(ptr);
                                size_t offset = 0;
                                while (offset < total_frames) {
                                    if (bridge->epoch.load(std::memory_order_acquire) != local_epoch) break;
                                    const int64_t chunk_pts = ts + prezent::av::StereoAudioPcmFifo::frames_to_100ns(offset, cur_sr);
                                    const size_t pushed = bridge->fifo.push(
                                        fp + offset * 2u, total_frames - offset, chunk_pts, cur_sr, local_epoch);
                                    if (pushed == 0) {
                                        std::unique_lock<std::mutex> lk(audio_sig->mu);
                                        if (audio_sig->stop) break;
                                        audio_sig->cv.wait_for(lk, std::chrono::milliseconds(5), [&] { return audio_sig->stop; });
                                        continue;
                                    }
                                    offset += pushed;
                                }
                                buf->Unlock();
                            }
                        }

                        const size_t prime_threshold = std::max<size_t>(512u, static_cast<size_t>(cur_sr) / 25u); // 40 ms
                        if (bridge->fifo.buffered_frames() >= prime_threshold) {
                            bridge->audio_primed.store(true, std::memory_order_release);
                        }
                    }
                }
            }
        } catch (...) {
            log_caught("video audio reader thread");
            if (bridge) {
                bridge->has_audio_stream.store(false, std::memory_order_release);
                bridge->audio_probed.store(true, std::memory_order_release);
                bridge->audio_primed.store(true, std::memory_order_release);
            }
        }
        if (bridge) {
            bridge->playing.store(false, std::memory_order_release);
        }
        reader.Reset();
    }
    if (SUCCEEDED(co_hr)) CoUninitialize();
    if (audio_sig) mark_worker_done(*audio_sig);
}

// IMFSourceReader::ReadSample is synchronous: it blocks for as long as the file, network share or
// camera takes. It therefore runs here, on a worker, and the UI thread only ever picks up the
// newest finished frame.
//   paced_loop = true : a video file, locked to the WASAPI hardware audio master clock (falling back
//                       to steady_clock for silent videos / headless devices), with pause/seek/trim/loop
//   paced_loop = false: a live source, each frame published as soon as it arrives
void frame_reader_loop(FrameReaderState& st, IMFSourceReader* reader, bool paced_loop, FrameFormat format) {
    using clock = std::chrono::steady_clock;
    using hns = std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>;   // Media Foundation's 100 ns units
    const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    std::shared_ptr<VideoAudioBridge> bridge = paced_loop ? st.audio_bridge : nullptr;

    bool clock_started = false;
    clock::time_point start{};
    clock::time_point resume_at{};   // when the frame after the last one read is due
    LONGLONG first_pts = 0;
    int late_run = 0;
    int failures = 0;
    bool frame_since_seek = false;

    for (;;) {
        int64_t seek_req = -1;
        {
            std::unique_lock<std::mutex> lk(st.mu);
            if (paced_loop) {
                st.cv.wait(lk, [&] {
                    return st.stop || st.pending_seek_100ns >= 0 || (!st.paused.load(std::memory_order_acquire) && !st.eof_stopped.load(std::memory_order_acquire));
                });
            }
            if (st.stop) return;
            if (st.pending_seek_100ns >= 0) {
                seek_req = st.pending_seek_100ns;
                st.pending_seek_100ns = -1;
            }
        }

        if (paced_loop && seek_req >= 0) {
            PROPVARIANT pos{};
            pos.vt = VT_I8;
            pos.hVal.QuadPart = seek_req;
            if (SUCCEEDED(reader->SetCurrentPosition(GUID_NULL, pos))) {
                st.position_100ns.store(seek_req, std::memory_order_release);
                st.eof_stopped.store(false, std::memory_order_release);
                frame_since_seek = false;
                clock_started = false;
                resume_at = clock::now();
            }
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
            if (!read_frame_format(reader, format)) return;
        }

        const int64_t trim_in = st.trim_in_100ns.load(std::memory_order_acquire);
        const int64_t trim_out = st.trim_out_100ns.load(std::memory_order_acquire);
        const bool hit_trim_out = paced_loop && sample && trim_out > trim_in + 1000000LL && ts >= trim_out;
        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0 || hit_trim_out) {
            if (!paced_loop) return;                              // a live source ended
            if (!frame_since_seek && !hit_trim_out && ++failures >= 5) return;
            if (st.looping.load(std::memory_order_acquire)) {
                if (bridge) {
                    const uint64_t next_ep = bridge->epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
                    bridge->playing.store(false, std::memory_order_release);
                    bridge->audio_primed.store(false, std::memory_order_release);
                    bridge->video_primed.store(false, std::memory_order_release);
                    bridge->fifo.reset(next_ep);
                    bridge->master_clock.invalidate(next_ep);
                    bridge->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
                    std::lock_guard<std::mutex> lk(st.mu);
                    st.pending_audio_seek_100ns = trim_in;
                }
                PROPVARIANT pos{};
                pos.vt = VT_I8;
                pos.hVal.QuadPart = trim_in;
                if (FAILED(reader->SetCurrentPosition(GUID_NULL, pos))) return;
                st.position_100ns.store(trim_in, std::memory_order_release);
                frame_since_seek = false;
                clock_started = false;
                st.cv.notify_all();
            } else {
                st.eof_stopped.store(true, std::memory_order_release);
                st.eof_notify_pending.store(true, std::memory_order_release);
                if (bridge) {
                    const uint64_t cur_ep = bridge->epoch.load(std::memory_order_acquire);
                    bridge->playing.store(false, std::memory_order_release);
                    bridge->master_clock.invalidate(cur_ep);
                }
                clock_started = false;
            }
            continue;
        }
        if (!sample) continue;   // stream tick or format notification without a frame
        failures = 0;
        const bool is_first_after_seek = !frame_since_seek;
        frame_since_seek = true;
        if (paced_loop && ts >= 0) {
            st.position_100ns.store(ts, std::memory_order_release);
        }

        // First decoded frame of a clip or seek: publish immediately so the display is never blank,
        // signal `video_primed` for the A/V preroll barrier, then wait briefly for audio prime.
        if (paced_loop && is_first_after_seek && bridge) {
            {
                std::lock_guard<std::mutex> lk(st.mu);
                if (st.stop) return;
                st.latest.Swap(sample);
                st.latest_format = format;
            }
            bridge->video_primed.store(true, std::memory_order_release);
            const auto barrier_deadline = clock::now() + std::chrono::milliseconds(250);
            while (clock::now() < barrier_deadline) {
                if (bridge->audio_probed.load(std::memory_order_acquire) &&
                    (!bridge->has_audio_stream.load(std::memory_order_acquire) ||
                     bridge->audio_primed.load(std::memory_order_acquire))) {
                    break;
                }
                if (!worker_sleep_until(st, clock::now() + std::chrono::milliseconds(5))) return;
            }
            clock_started = false;
            resume_at = clock::now();
            continue;
        }

        if (paced_loop) {
            const uint64_t cur_epoch = bridge ? bridge->epoch.load(std::memory_order_acquire) : 0;
            int64_t audio_pts_100ns = 0;
            const bool audio_locked = bridge &&
                                      bridge->has_audio_stream.load(std::memory_order_acquire) &&
                                      bridge->master_clock.query(clock::now(), cur_epoch, audio_pts_100ns);
            if (audio_locked) {
                // Hardware audio master-clock pacing: video stays locked to the WASAPI DAC clock with zero drift.
                bool drop_frame = false;
                for (;;) {
                    if (!bridge->master_clock.query(clock::now(), cur_epoch, audio_pts_100ns)) break;
                    const int64_t diff_100ns = ts - audio_pts_100ns;
                    if (diff_100ns > 0) {
                        late_run = 0;
                        const int64_t step_100ns = std::min<int64_t>(diff_100ns, 80000LL); // re-check every <= 8 ms
                        if (!worker_sleep_until(st, clock::now() + std::chrono::duration_cast<clock::duration>(hns(step_100ns)))) return;
                        if (st.paused.load(std::memory_order_acquire) || bridge->epoch.load(std::memory_order_acquire) != cur_epoch) break;
                        continue;
                    }
                    if (diff_100ns < -(format.frame_duration_100ns * 2) && (late_run < 4 || diff_100ns < -5000000LL)) {
                        ++late_run;
                        st.dropped.fetch_add(1, std::memory_order_relaxed);
                        drop_frame = true;
                    } else {
                        late_run = 0;
                    }
                    break;
                }
                clock_started = false; // keep steady_clock fallback seamlessly anchored if audio stops early
                if (drop_frame) continue;
            } else {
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
            int64_t duration_100ns = 0;
            const bool ok = req.camera
                ? open_camera_reader(req, source, reader, format)
                : open_video_reader(req, reader, format, duration_100ns);
            bool run = false;
            {
                std::lock_guard<std::mutex> lk(st->mu);
                // Stopped while it was still opening: nobody wants the frames any more.
                if (ok && !st->stop) {
                    st->source = source;
                    st->duration_100ns.store(duration_100ns, std::memory_order_release);
                    st->looping.store(req.loop_enabled, std::memory_order_release);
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
    std::shared_ptr<WorkerSignal> audio_signal;
    std::thread audio_thread;

    // Must be stopped (or never started) when called. Returns at once: the source is opened on the new
    // thread(s), and status() / take_latest() report how it went.
    void start(FrameSourceRequest req) {
        auto st = std::make_shared<FrameReaderState>();
        st->audio_bridge = req.audio_bridge;
        const bool start_audio = (!req.camera && req.audio_bridge != nullptr && !req.path.empty());
        std::wstring audio_path = start_audio ? req.path : std::wstring();
        thread = std::thread(frame_reader_main, st, std::move(req));
        if (start_audio) {
            auto asig = std::make_shared<WorkerSignal>();
            audio_thread = std::thread(video_audio_reader_main, asig, st, std::move(audio_path));
            audio_signal = std::move(asig);
        }
        state = std::move(st);
    }

    // Returns false when the thread had to be abandoned (see stop_worker).
    bool stop() {
        bool clean = true;
        if (audio_signal) {
            clean = stop_worker(audio_thread, *audio_signal, std::chrono::milliseconds(250)) && clean;
            audio_signal.reset();
        }
        if (!state) return clean;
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
        clean = stop_worker(thread, *state, std::chrono::milliseconds(opened ? 500 : 50)) && clean;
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

// ---- Automatic A/V sync measurement: capture devices ----
//
// Clock: AvSyncMeasureSession works on std::chrono::steady_clock (AvSyncClock::now_ns). Both capture
// timestamps used here are QueryPerformanceCounter time in 100 ns units:
//   - camera: MFSampleExtension_DeviceTimestamp ("MFTIME domain, sharing an epoch with QPC, always in
//     100 ns units"; IMFSample::GetSampleTime is relative to the start of streaming, so it is not used);
//   - microphone: WASAPI IAudioCaptureClient::GetBuffer's QPC position (100 ns units) of the first frame.
// MSVC's steady_clock is QPC scaled to ns from QPC = 0, but the offset is measured rather than assumed.

int64_t qpc_ticks_to_ns(int64_t ticks, int64_t freq) {
    if (freq <= 0) return 0;
    return (ticks / freq) * 1000000000LL + (ticks % freq) * 1000000000LL / freq;
}

// steady_clock ns minus QPC ns, measured now (normally ~0 on MSVC).
int64_t steady_minus_qpc_ns() {
    LARGE_INTEGER freq{};
    LARGE_INTEGER ctr{};
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return 0;
    const int64_t s0 = prezent::av::AvSyncClock::now_ns();
    QueryPerformanceCounter(&ctr);
    const int64_t s1 = prezent::av::AvSyncClock::now_ns();
    return s0 + (s1 - s0) / 2 - qpc_ticks_to_ns(ctr.QuadPart, freq.QuadPart);
}

struct CaptureDeviceEntry {
    std::string id;     // camera: symbolic link; microphone: MMDevice endpoint id
    std::string name;
    bool is_video = false;
};

// MF device enumeration. Requires MFStartup and COM on the calling thread. Cameras first.
void append_capture_devices(const GUID& source_type, const GUID& id_attr, bool is_video,
                            std::vector<CaptureDeviceEntry>& out) {
    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 1)) || FAILED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, source_type))) {
        return;
    }
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    if (FAILED(MFEnumDeviceSources(attrs.Get(), &devices, &count)) || !devices) return;
    for (UINT32 i = 0; i < count; ++i) {
        if (!devices[i]) continue;
        WCHAR* id = nullptr;
        UINT32 id_len = 0;
        WCHAR* name = nullptr;
        UINT32 name_len = 0;
        if (SUCCEEDED(devices[i]->GetAllocatedString(id_attr, &id, &id_len)) && id && id[0] != L'\0') {
            CaptureDeviceEntry e;
            e.id = wide_to_utf8(id);
            e.is_video = is_video;
            if (SUCCEEDED(devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &name_len)) && name) {
                e.name = wide_to_utf8(name);
            }
            if (e.name.empty()) e.name = is_video ? "Camera" : "Microphone";
            if (!e.id.empty()) out.push_back(std::move(e));
        }
        if (id) CoTaskMemFree(id);
        if (name) CoTaskMemFree(name);
    }
    for (UINT32 i = 0; i < count; ++i) {
        if (devices[i]) devices[i]->Release();
    }
    CoTaskMemFree(devices);
}

std::vector<CaptureDeviceEntry> enumerate_capture_devices() {
    std::vector<CaptureDeviceEntry> out;
    append_capture_devices(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID,
                           MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, true, out);
    append_capture_devices(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_AUDCAP_GUID,
                           MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_AUDCAP_ENDPOINT_ID, false, out);
    return out;
}

// COM for the duration of a call on a host thread. A thread the host already made STA keeps its
// apartment (RPC_E_CHANGED_MODE: COM is usable, and is not ours to uninitialize).
struct ScopedComInit {
    HRESULT hr;
    ScopedComInit() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ScopedComInit() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;
};

// One capture worker (camera or microphone). Co-owned by the worker, which never touches the renderer.
struct AvMeasureCaptureState : WorkerSignal {
    int open_state = 0;              // guarded by `mu`: 0 opening, 1 open, -1 failed
    ComPtr<IMFMediaSource> source;   // camera while open: Shutdown() interrupts a blocked ReadSample
};

void publish_capture_open(AvMeasureCaptureState& st, bool ok, const ComPtr<IMFMediaSource>& source, bool& run) {
    std::lock_guard<std::mutex> lk(st.mu);
    run = ok && !st.stop;
    st.open_state = run ? 1 : -1;
    if (run) st.source = source;
    st.cv.notify_all();
}

// Small, fast mode: highest frame rate, then smallest picture. The output is NV12 (luma read directly)
// or RGB32; the source reader inserts the decoder / converter for MJPG or YUY2 cameras.
bool open_measure_camera(const std::wstring& link, ComPtr<IMFMediaSource>& source,
                         ComPtr<IMFSourceReader>& reader, FrameFormat& format) {
    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 2)) ||
        FAILED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) ||
        FAILED(attrs->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str()))) {
        return false;
    }
    // Fails with E_ACCESSDENIED when Windows privacy settings block camera access for desktop apps.
    if (FAILED(MFCreateDeviceSource(attrs.Get(), &source)) || !source) return false;

    ComPtr<IMFAttributes> reader_attrs;
    if (FAILED(MFCreateAttributes(&reader_attrs, 1)) ||
        FAILED(reader_attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE))) {
        return false;
    }
    if (FAILED(MFCreateSourceReaderFromMediaSource(source.Get(), reader_attrs.Get(), &reader)) || !reader) return false;
    const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    if (FAILED(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE)) ||
        FAILED(reader->SetStreamSelection(stream, TRUE))) {
        return false;
    }

    ComPtr<IMFMediaType> best;
    double best_fps = 0.0;
    uint64_t best_area = 0;
    for (DWORD i = 0; i < 512; ++i) {
        ComPtr<IMFMediaType> t;
        if (FAILED(reader->GetNativeMediaType(stream, i, &t)) || !t) break;   // MF_E_NO_MORE_TYPES
        UINT32 w = 0, h = 0, num = 0, den = 0;
        if (FAILED(MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h)) || w == 0 || h == 0) continue;
        if (FAILED(MFGetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, &num, &den)) || num == 0 || den == 0) continue;
        const double fps = static_cast<double>(num) / static_cast<double>(den);
        const uint64_t area = static_cast<uint64_t>(w) * static_cast<uint64_t>(h);
        if (area < 160ull * 120ull || fps > 1000.0) continue;
        if (!best || fps > best_fps + 0.5 || (std::fabs(fps - best_fps) <= 0.5 && area < best_area)) {
            best = t;
            best_fps = fps;
            best_area = area;
        }
    }
    // Setting a native type picks the device mode; if the device refuses, its default mode is used.
    if (best) reader->SetCurrentMediaType(stream, nullptr, best.Get());
    if (!select_output_type(reader.Get(), MFVideoFormat_NV12) && !select_output_type(reader.Get(), MFVideoFormat_RGB32)) {
        return false;
    }
    return read_frame_format(reader.Get(), format);
}

// Mean brightness (0..1) of a system-memory NV12 / RGB32 frame, sampled on a 4-pixel grid.
bool measure_frame_brightness(IMFSample* sample, const FrameFormat& f, float& out) {
    if (!sample || f.coded_w == 0 || f.coded_h == 0 || f.crop_w == 0 || f.crop_h == 0) return false;
    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(sample->GetBufferByIndex(0, &buf)) || !buf) return false;
    const bool nv12 = (f.pixel == DXGI_FORMAT_NV12);
    if (!nv12 && f.pixel != DXGI_FORMAT_B8G8R8A8_UNORM) return false;
    const LONG pixel_bytes = nv12 ? 1 : 4;

    ComPtr<IMF2DBuffer> buf2d;
    const BYTE* row0 = nullptr;
    LONG pitch = 0;
    BYTE* locked = nullptr;
    bool locked_2d = false;
    if (SUCCEEDED(buf.As(&buf2d)) && buf2d && SUCCEEDED(buf2d->Lock2D(&locked, &pitch)) && locked) {
        locked_2d = true;
        row0 = locked;   // Lock2D: first row in display order, `pitch` may be negative
    } else {
        DWORD len = 0;
        if (FAILED(buf->Lock(&locked, nullptr, &len)) || !locked) return false;
        pitch = f.stride != 0 ? f.stride : static_cast<LONG>(f.coded_w) * pixel_bytes;
        const int64_t mag = pitch < 0 ? -static_cast<int64_t>(pitch) : static_cast<int64_t>(pitch);
        if (mag < static_cast<int64_t>(f.coded_w) * pixel_bytes ||
            static_cast<uint64_t>(mag) * f.coded_h > static_cast<uint64_t>(len)) {
            buf->Unlock();
            return false;
        }
        row0 = pitch < 0 ? locked + static_cast<size_t>(mag) * (f.coded_h - 1) : locked;
    }
    const int64_t abs_pitch = pitch < 0 ? -static_cast<int64_t>(pitch) : static_cast<int64_t>(pitch);
    bool ok = false;
    if (abs_pitch >= static_cast<int64_t>(f.crop_x + f.crop_w) * pixel_bytes) {
        uint64_t sum = 0;
        uint64_t n = 0;
        const uint32_t y_end = std::min(f.crop_y + f.crop_h, f.coded_h);
        const uint32_t x_end = std::min(f.crop_x + f.crop_w, f.coded_w);
        for (uint32_t y = f.crop_y; y < y_end; y += 4) {
            const BYTE* row = row0 + static_cast<ptrdiff_t>(y) * static_cast<ptrdiff_t>(pitch);
            for (uint32_t x = f.crop_x; x < x_end; x += 4) {
                if (nv12) {
                    sum += row[x];
                } else {
                    const BYTE* p = row + static_cast<size_t>(x) * 4u;   // B, G, R, X
                    sum += (static_cast<uint32_t>(p[2]) * 77u + static_cast<uint32_t>(p[1]) * 150u +
                            static_cast<uint32_t>(p[0]) * 29u) >> 8;
                }
                ++n;
            }
        }
        if (n > 0) {
            out = static_cast<float>(static_cast<double>(sum) / (static_cast<double>(n) * 255.0));
            ok = true;
        }
    }
    if (locked_2d) {
        buf2d->Unlock2D();
    } else {
        buf->Unlock();
    }
    return ok;
}

// Camera worker: frames' mean brightness, stamped on steady_clock, into the session until stopped.
void av_measure_camera_main(std::shared_ptr<AvMeasureCaptureState> st,
                            std::shared_ptr<prezent::av::AvSyncMeasureSession> session,
                            std::wstring link) {
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        ComPtr<IMFMediaSource> source;
        ComPtr<IMFSourceReader> reader;
        bool run = false;
        try {
            FrameFormat format;
            const bool ok = open_measure_camera(link, source, reader, format);
            publish_capture_open(*st, ok, source, run);
            const int64_t clock_offset_ns = steady_minus_qpc_ns();
            bool warned_timestamp = false;
            const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
            while (run) {
                DWORD flags = 0;
                LONGLONG ts = 0;
                ComPtr<IMFSample> sample;
                const HRESULT hr = reader->ReadSample(stream, 0, nullptr, &flags, &ts, &sample);
                const int64_t arrival_ns = prezent::av::AvSyncClock::now_ns();
                if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) != 0) break;
                if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0 && !read_frame_format(reader.Get(), format)) break;
                if (!sample) continue;
                float brightness = 0.0f;
                if (!measure_frame_brightness(sample.Get(), format, brightness)) continue;
                // Assumed to be the middle of the exposure (the driver's stamp; drivers differ). The
                // exposure is not known here: 0 lets the analyser use the frame interval.
                int64_t t_ns = arrival_ns;
                UINT64 dev_ts = 0;
                if (SUCCEEDED(sample->GetUINT64(MFSampleExtension_DeviceTimestamp, &dev_ts)) && dev_ts > 0 &&
                    dev_ts < (1ull << 62) / 100ull) {
                    const int64_t cand = static_cast<int64_t>(dev_ts) * 100 + clock_offset_ns;
                    if (cand <= arrival_ns + 5'000'000 && cand >= arrival_ns - 2'000'000'000LL) t_ns = cand;
                }
                if (t_ns == arrival_ns && !warned_timestamp) {
                    warned_timestamp = true;
                    log_line("[prezent-engine] A/V measurement: camera has no usable device timestamp; using arrival time");
                }
                std::lock_guard<std::mutex> lk(st->mu);   // no frame reaches the session once stop is set
                if (st->stop) break;
                session->add_video_frame(t_ns, 0, brightness);
            }
        } catch (...) {
            log_caught("A/V measurement camera thread");
            if (!run) publish_capture_open(*st, false, source, run);
        }
        {
            std::lock_guard<std::mutex> lk(st->mu);
            st->source.Reset();
        }
        reader.Reset();
        // A capture device that is released without Shutdown stays claimed (and its light stays on).
        if (source) source->Shutdown();
        source.Reset();
    }
    if (SUCCEEDED(co_hr)) CoUninitialize();
    mark_worker_done(*st);
}

// Microphone worker: WASAPI shared-mode capture of the endpoint (its QPC timestamps are exact), mixed
// to mono float, into the session until stopped.
void av_measure_mic_main(std::shared_ptr<AvMeasureCaptureState> st,
                         std::shared_ptr<prezent::av::AvSyncMeasureSession> session,
                         std::wstring endpoint_id) {
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        bool run = false;
        bool started = false;
        try {
            WAVEFORMATEX* fmt = nullptr;
            bool ok = SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) &&
                      SUCCEEDED(enumerator->GetDevice(endpoint_id.c_str(), &device)) && device &&
                      // E_ACCESSDENIED here or at Initialize: Windows privacy settings block the microphone.
                      SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                 reinterpret_cast<void**>(client.GetAddressOf()))) &&
                      SUCCEEDED(client->GetMixFormat(&fmt)) && fmt != nullptr;
            uint32_t channels = 0;
            uint32_t sample_rate = 0;
            uint32_t block_align = 0;
            uint32_t bits = 0;
            bool is_float = false;
            if (ok) {
                const WAVEFORMATEXTENSIBLE* ext = (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && fmt->cbSize >= 22)
                    ? reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt)
                    : nullptr;
                is_float = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || (ext && ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
                const bool is_pcm = fmt->wFormatTag == WAVE_FORMAT_PCM || (ext && ext->SubFormat == KSDATAFORMAT_SUBTYPE_PCM);
                channels = fmt->nChannels;
                sample_rate = fmt->nSamplesPerSec;
                block_align = fmt->nBlockAlign;
                bits = fmt->wBitsPerSample;
                const bool supported = channels >= 1 && channels <= 32 && sample_rate >= 8000 && sample_rate <= 384000 &&
                                       ((is_float && bits == 32) || (is_pcm && (bits == 16 || bits == 24 || bits == 32))) &&
                                       block_align == channels * (bits / 8u);
                ok = supported &&
                     SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000 /* 100 ms */, 0, fmt, nullptr)) &&
                     SUCCEEDED(client->GetService(IID_PPV_ARGS(&capture))) && capture &&
                     SUCCEEDED(client->Start());
                started = ok;
            }
            if (fmt) CoTaskMemFree(fmt);
            ComPtr<IMFMediaSource> no_source;
            publish_capture_open(*st, ok, no_source, run);

            const int64_t clock_offset_ns = steady_minus_qpc_ns();
            std::vector<float> mono;
            mono.reserve(static_cast<size_t>(sample_rate) / 5u + 64u);
            const uint32_t bytes_per_sample = bits / 8u;
            while (run) {
                {
                    std::unique_lock<std::mutex> lk(st->mu);
                    if (st->cv.wait_for(lk, std::chrono::milliseconds(5), [&st] { return st->stop; })) break;
                }
                bool failed = false;
                for (int guard = 0; guard < 64; ++guard) {
                    UINT32 packet = 0;
                    if (FAILED(capture->GetNextPacketSize(&packet))) { failed = true; break; }
                    if (packet == 0) break;
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    UINT64 dev_pos = 0;
                    UINT64 qpc_pos = 0;
                    if (FAILED(capture->GetBuffer(&data, &frames, &flags, &dev_pos, &qpc_pos))) { failed = true; break; }
                    const int64_t now_ns = prezent::av::AvSyncClock::now_ns();
                    mono.assign(frames, 0.0f);
                    if (data && (flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0) {
                        for (UINT32 i = 0; i < frames; ++i) {
                            const BYTE* frame = data + static_cast<size_t>(i) * block_align;
                            float acc = 0.0f;
                            for (uint32_t c = 0; c < channels; ++c) {
                                const BYTE* s = frame + static_cast<size_t>(c) * bytes_per_sample;
                                float v = 0.0f;
                                if (is_float) {
                                    std::memcpy(&v, s, sizeof(float));
                                } else if (bits == 16) {
                                    int16_t x = 0;
                                    std::memcpy(&x, s, sizeof(x));
                                    v = static_cast<float>(x) / 32768.0f;
                                } else if (bits == 24) {
                                    const int32_t x = static_cast<int32_t>((static_cast<uint32_t>(s[0]) << 8) |
                                                                           (static_cast<uint32_t>(s[1]) << 16) |
                                                                           (static_cast<uint32_t>(s[2]) << 24)) >> 8;
                                    v = static_cast<float>(x) / 8388608.0f;
                                } else {
                                    int32_t x = 0;
                                    std::memcpy(&x, s, sizeof(x));
                                    v = static_cast<float>(static_cast<double>(x) / 2147483648.0);
                                }
                                acc += std::isfinite(v) ? v : 0.0f;
                            }
                            mono[i] = acc / static_cast<float>(channels);
                        }
                    }
                    int64_t t_ns = now_ns - static_cast<int64_t>(frames) * 1000000000LL / static_cast<int64_t>(sample_rate);
                    if ((flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) == 0 && qpc_pos > 0 && qpc_pos < (1ull << 62) / 100ull) {
                        const int64_t cand = static_cast<int64_t>(qpc_pos) * 100 + clock_offset_ns;
                        if (cand <= now_ns + 5'000'000 && cand >= now_ns - 2'000'000'000LL) t_ns = cand;
                    }
                    if (FAILED(capture->ReleaseBuffer(frames))) { failed = true; break; }
                    std::lock_guard<std::mutex> lk(st->mu);   // no audio reaches the session once stop is set
                    if (st->stop) { run = false; break; }
                    if (frames > 0) session->add_audio(mono.data(), frames, static_cast<double>(sample_rate), t_ns);
                }
                if (failed) break;   // device unplugged / invalidated: the session reports missing sound
            }
        } catch (...) {
            log_caught("A/V measurement microphone thread");
            if (!run) {
                ComPtr<IMFMediaSource> no_source;
                publish_capture_open(*st, false, no_source, run);
            }
        }
        if (started && client) client->Stop();
        capture.Reset();
        client.Reset();
        device.Reset();
        enumerator.Reset();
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

// A video file with full Foreground/Background transport controls & WASAPI-locked A/V sync.
// start() returns at once; video & audio streams open and decode on dedicated reader threads.
struct MediaFoundationVideoPlayer {
    FrameReader frames;
    D3D11VideoSurface surface;
    FrameFormat format;                     // of the frame last taken (zero until the first one)
    uint64_t dropped_before = 0;            // frames dropped by clips that have since been stopped
    std::string active_path;                // set from start() to stop(), while the file is still opening too
    std::chrono::steady_clock::time_point started_at{};
    std::shared_ptr<VideoAudioBridge> audio_bridge = std::make_shared<VideoAudioBridge>();
    // Tier 1.4 Transport State
    bool is_foreground = false;
    bool is_looping = true;
    bool user_paused = false;
    bool user_muted = true;
    bool system_muted = false;
    float volume = 1.0f;
    double trim_in_sec = 0.0;
    double trim_out_sec = 0.0;
    uint8_t end_action = PREZENT_MEDIA_END_HOLD;

    void apply_audio_state(bool sys_mute) {
        system_muted = sys_mute;
        if (audio_bridge) {
            const float g = (system_muted || user_muted) ? 0.0f : volume;
            audio_bridge->target_gain.store(g, std::memory_order_release);
        }
    }

    // Returns false when the decode thread had to be abandoned (see stop_worker).
    bool stop() {
        if (audio_bridge) {
            const uint64_t next_ep = audio_bridge->epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
            audio_bridge->playing.store(false, std::memory_order_release);
            audio_bridge->active.store(false, std::memory_order_release);
            audio_bridge->has_audio_stream.store(false, std::memory_order_release);
            audio_bridge->audio_probed.store(false, std::memory_order_release);
            audio_bridge->audio_primed.store(false, std::memory_order_release);
            audio_bridge->video_primed.store(false, std::memory_order_release);
            audio_bridge->target_gain.store(0.0f, std::memory_order_release);
            audio_bridge->fifo.reset(next_ep);
            audio_bridge->master_clock.invalidate(next_ep);
            audio_bridge->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
        }
        dropped_before += frames.dropped();
        const bool clean = frames.stop();
        surface.reset();
        format = FrameFormat{};
        active_path.clear();
        is_foreground = false;
        is_looping = true;
        user_paused = false;
        user_muted = true;
        trim_in_sec = 0.0;
        trim_out_sec = 0.0;
        end_action = PREZENT_MEDIA_END_HOLD;
        return clean;
    }

    uint64_t dropped_video_frames() const { return dropped_before + frames.dropped(); }

    bool start(const std::string& path, IMFDXGIDeviceManager* dxgi_manager, bool prefer_10bit, bool hw_decode,
               bool foreground = false, uint8_t end_act = PREZENT_MEDIA_END_HOLD, bool initial_system_muted = false) {
        dropped_before += frames.dropped();
        const bool clean = frames.stop();
        format = FrameFormat{};
        is_foreground = foreground;
        is_looping = !foreground;
        user_paused = false;
        user_muted = !foreground;
        system_muted = initial_system_muted;
        trim_in_sec = 0.0;
        trim_out_sec = 0.0;
        end_action = end_act;

        if (audio_bridge) {
            const uint64_t next_ep = audio_bridge->epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
            audio_bridge->playing.store(false, std::memory_order_release);
            audio_bridge->has_audio_stream.store(false, std::memory_order_release);
            audio_bridge->audio_probed.store(false, std::memory_order_release);
            audio_bridge->audio_primed.store(false, std::memory_order_release);
            audio_bridge->video_primed.store(false, std::memory_order_release);
            audio_bridge->fifo.reset(next_ep);
            audio_bridge->master_clock.invalidate(next_ep);
            audio_bridge->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
            audio_bridge->active.store(true, std::memory_order_release);
            apply_audio_state(system_muted);
        }

        FrameSourceRequest req;
        req.path = utf8_to_wide(path.c_str());
        req.dxgi_manager = dxgi_manager;
        req.prefer_10bit = prefer_10bit;
        req.hw_decode = hw_decode;
        req.loop_enabled = is_looping;
        req.audio_bridge = audio_bridge;
        frames.start(std::move(req));
        active_path = path;
        started_at = std::chrono::steady_clock::now();
        return clean;
    }

    void play() {
        user_paused = false;
        if (auto st = frames.state) {
            if (st->eof_stopped.load(std::memory_order_acquire)) {
                seek(trim_in_sec);
            }
            if (audio_bridge) {
                audio_bridge->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
            }
            st->paused.store(false, std::memory_order_release);
            st->cv.notify_all();
        }
        if (frames.audio_signal) frames.audio_signal->cv.notify_all();
    }

    void pause() {
        user_paused = true;
        if (audio_bridge) {
            const uint64_t ep = audio_bridge->epoch.load(std::memory_order_acquire);
            audio_bridge->playing.store(false, std::memory_order_release);
            audio_bridge->master_clock.invalidate(ep);
        }
        if (auto st = frames.state) {
            st->paused.store(true, std::memory_order_release);
            st->cv.notify_all();
        }
        if (frames.audio_signal) frames.audio_signal->cv.notify_all();
    }

    void seek(double seconds) {
        double target = std::max(0.0, seconds);
        const double dur = duration_sec();
        if (dur > 0.0) target = std::min(target, dur);
        const int64_t target_100ns = static_cast<int64_t>(target * 10000000.0);
        if (audio_bridge) {
            const uint64_t next_ep = audio_bridge->epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
            audio_bridge->playing.store(false, std::memory_order_release);
            audio_bridge->audio_primed.store(false, std::memory_order_release);
            audio_bridge->video_primed.store(false, std::memory_order_release);
            audio_bridge->fifo.reset(next_ep);
            audio_bridge->master_clock.invalidate(next_ep);
            audio_bridge->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
        }
        if (auto st = frames.state) {
            {
                std::lock_guard<std::mutex> lk(st->mu);
                st->pending_seek_100ns = target_100ns;
                st->pending_audio_seek_100ns = target_100ns;
            }
            st->eof_stopped.store(false, std::memory_order_release);
            st->cv.notify_all();
        }
        if (frames.audio_signal) frames.audio_signal->cv.notify_all();
    }

    void set_volume(float v) {
        volume = std::clamp(v, 0.0f, 1.0f);
        apply_audio_state(system_muted);
    }

    void set_user_muted(bool m) {
        user_muted = m;
        apply_audio_state(system_muted);
    }

    void set_loop(bool l) {
        is_looping = l;
        if (auto st = frames.state) {
            st->looping.store(l, std::memory_order_release);
            if (l && st->eof_stopped.load(std::memory_order_acquire)) {
                seek(trim_in_sec);
            }
            st->cv.notify_all();
        }
    }

    void set_trim(double in_s, double out_s) {
        trim_in_sec = std::max(0.0, in_s);
        const double dur = duration_sec();
        if (dur > 0.0) trim_in_sec = std::min(trim_in_sec, std::max(0.0, dur - 0.1));
        trim_out_sec = (out_s > trim_in_sec + 0.1) ? (dur > 0.0 ? std::min(out_s, dur) : out_s) : 0.0;
        if (auto st = frames.state) {
            st->trim_in_100ns.store(static_cast<int64_t>(trim_in_sec * 10000000.0), std::memory_order_release);
            st->trim_out_100ns.store(static_cast<int64_t>(trim_out_sec * 10000000.0), std::memory_order_release);
        }
    }

    void set_end_action(uint8_t act) { end_action = std::min<uint8_t>(act, 2); }

    double position_sec() const {
        return frames.state ? static_cast<double>(frames.state->position_100ns.load(std::memory_order_acquire)) / 10000000.0 : 0.0;
    }

    double duration_sec() const {
        return frames.state ? static_cast<double>(frames.state->duration_100ns.load(std::memory_order_acquire)) / 10000000.0 : 0.0;
    }

    bool is_playing() const {
        if (active_path.empty() || user_paused) return false;
        if (frames.state && frames.state->eof_stopped.load(std::memory_order_acquire)) return false;
        return true;
    }

    bool consume_nonlooping_finished() {
        return frames.state && frames.state->eof_notify_pending.exchange(false, std::memory_order_acq_rel);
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

    // Deduplicated LRU GPU Overlay Texture Cache (shared across Preview + Sanctuary + Lobby + repeat slides)
    static constexpr size_t kOverlayCacheMaxEntries = 8;
    struct CachedOverlayEntry {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        uint64_t last_used = 0;
    };
    std::unordered_map<prezent::render::OverlayVisualKey, CachedOverlayEntry, prezent::render::OverlayVisualKeyHash> overlay_cache;
    uint64_t overlay_cache_tick = 0;
    std::vector<uint8_t> overlay_scratch_rgba;

    // Non-blocking background Stage Display rasterizer + triple-buffered reusable D3D11 texture ring
    static constexpr uint32_t kStageTexRingCount = 3;
    prezent::render::StageRasterWorker stage_worker;
    std::vector<uint8_t> stage_upload_rgba;
    ComPtr<ID3D11Texture2D> stage_tex_ring[kStageTexRingCount];
    ComPtr<ID3D11ShaderResourceView> stage_srv_ring[kStageTexRingCount];
    uint32_t stage_tex_slot = 0;
    uint64_t stage_tex_hash = 0;
    ComPtr<ID3D11Texture2D> stage_active_tex;
    ComPtr<ID3D11ShaderResourceView> stage_active_srv;

    // Broadcast Projector Alignment & Test Pattern State + Cached D3D11 Textures
    struct ScreenPatternSetting {
        int32_t pattern = PREZENT_TEST_PATTERN_NONE;
        std::string custom_path;
    };
    struct CachedTestPatternTex {
        std::string key;
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
    };
    ScreenPatternSetting global_test_pattern{};
    std::unordered_map<std::string, ScreenPatternSetting> screen_test_patterns;
    std::unordered_map<std::string, CachedTestPatternTex> test_pattern_tex_cache;
    std::vector<uint8_t> test_pattern_scratch_rgba;

    int64_t av_sync_epoch_ns = 0;

    bool is_av_sync_test_active() const {
        if (global_test_pattern.pattern == PREZENT_TEST_PATTERN_AV_SYNC) return true;
        for (const auto& [sid, st] : screen_test_patterns) {
            if (st.pattern == PREZENT_TEST_PATTERN_AV_SYNC) return true;
        }
        return false;
    }

    // One shared epoch for the flash and the beep: starts when the test first turns on anywhere.
    void update_av_sync_epoch() {
        const bool active = is_av_sync_test_active();
        if (active && av_sync_epoch_ns == 0) {
            av_sync_epoch_ns = prezent::av::AvSyncClock::now_ns();
        } else if (!active) {
            av_sync_epoch_ns = 0;
        }
    }

    // ---- Automatic A/V sync measurement (camera + microphone at an audience seat) ----
    // The session is co-owned by the capture and analysis threads, so a thread abandoned at shutdown
    // never touches freed memory. Invariant: a capture thread is joinable exactly while its state is set.
    std::shared_ptr<prezent::av::AvSyncMeasureSession> av_measure = std::make_shared<prezent::av::AvSyncMeasureSession>();
    std::string av_measure_screen;
    std::shared_ptr<AvMeasureCaptureState> av_cam_state;
    std::shared_ptr<AvMeasureCaptureState> av_mic_state;
    std::thread av_cam_thread;
    std::thread av_mic_thread;
    std::thread av_finish_thread;   // runs AvSyncMeasureSession::finish(); joined, never detached while we live

    bool av_measure_capture_running() const { return av_cam_state != nullptr || av_mic_state != nullptr; }

    void stop_av_measure_capture() {
        if (av_cam_state) {
            ComPtr<IMFMediaSource> source;
            bool opened = false;
            {
                std::lock_guard<std::mutex> lk(av_cam_state->mu);
                av_cam_state->stop = true;   // set before `source` is read: the worker publishes it only while clear
                source = av_cam_state->source;
                opened = av_cam_state->open_state == 1;
            }
            if (source) source->Shutdown();   // makes a ReadSample the worker is blocked in return at once
            // A camera still being opened cannot be interrupted: it is left to finish on its own.
            if (!stop_worker(av_cam_thread, *av_cam_state, std::chrono::milliseconds(opened ? 1000 : 100))) {
                mf_worker_abandoned = true;   // it may still call into Media Foundation
            }
            av_cam_state.reset();
        }
        if (av_mic_state) {
            stop_worker(av_mic_thread, *av_mic_state, std::chrono::milliseconds(500));
            av_mic_state.reset();
        }
    }

    void join_av_finish() {
        if (av_finish_thread.joinable()) av_finish_thread.join();
    }

    // Housekeeping, once per present (the A/V sync test keeps presents continuous). Never on the audio thread.
    void tick_av_measurement(const PrezentRenderSnapshot& snap) {
        if (av_finish_thread.joinable() && !av_measure->active()) av_finish_thread.join();   // already finished
        if (!av_measure_capture_running()) return;
        if (av_measure->collecting()) {
            const bool showing = av_sync_epoch_ns > 0 && !snap.is_blackout &&
                                 resolve_test_pattern_for_screen(av_measure_screen).pattern == PREZENT_TEST_PATTERN_AV_SYNC;
            const int32_t audio_ms = core ? prezent_get_audio_output_delay_ms(core) : 0;
            const int32_t video_ms = core ? prezent_get_screen_video_delay_ms(core, av_measure_screen.c_str()) : 0;
            if (av_measure->poll(prezent::av::AvSyncClock::now_ns(), audio_ms, video_ms, showing)) {
                join_av_finish();
                std::shared_ptr<prezent::av::AvSyncMeasureSession> session = av_measure;
                try {
                    av_finish_thread = std::thread([session] {
                        try {
                            session->finish();
                        } catch (...) {
                            log_caught("A/V measurement analysis");
                        }
                    });
                } catch (...) {
                    session->finish();   // no thread could be started: analyse here rather than stay RUNNING
                }
            }
        }
        if (!av_measure->collecting()) stop_av_measure_capture();   // done, failed or cancelled
    }

    PrezentStatus start_av_measurement(const std::string& sid, const std::string& cam_id, const std::string& mic_id, int32_t beats) {
        if (!core) return PREZENT_ERR_INVALID_ARG;
        update_av_sync_epoch();
        if (resolve_test_pattern_for_screen(sid).pattern != PREZENT_TEST_PATTERN_AV_SYNC || av_sync_epoch_ns <= 0) {
            return PREZENT_ERR_NOT_FOUND;
        }
        PrezentRenderSnapshot snap{};
        if (prezent_get_render_snapshot(core, &snap) == PREZENT_OK && snap.is_blackout) return PREZENT_ERR_NOT_FOUND;

        // Starting again replaces a measurement in progress.
        av_measure->cancel();
        stop_av_measure_capture();
        join_av_finish();
        if (!mf_started) return PREZENT_ERR_IO;

        std::vector<CaptureDeviceEntry> devices;
        {
            ScopedComInit com;
            devices = enumerate_capture_devices();
        }
        bool cam_known = false;
        bool mic_known = false;
        for (const CaptureDeviceEntry& d : devices) {
            if (d.is_video && d.id == cam_id) cam_known = true;
            if (!d.is_video && d.id == mic_id) mic_known = true;
        }
        if (!cam_known || !mic_known) return PREZENT_ERR_NOT_FOUND;

        auto cam_st = std::make_shared<AvMeasureCaptureState>();
        auto mic_st = std::make_shared<AvMeasureCaptureState>();
        try {
            av_cam_thread = std::thread(av_measure_camera_main, cam_st, av_measure, utf8_to_wide(cam_id.c_str()));
            av_cam_state = cam_st;
            av_mic_thread = std::thread(av_measure_mic_main, mic_st, av_measure, utf8_to_wide(mic_id.c_str()));
            av_mic_state = mic_st;
        } catch (...) {
            stop_av_measure_capture();
            return PREZENT_ERR_IO;
        }

        // Opening a device can take a moment (driver start, privacy check). Wait a bounded time; a device
        // still opening after that is left to the session's no-data timeout.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
        const auto wait_open = [&deadline](AvMeasureCaptureState& st) {
            std::unique_lock<std::mutex> lk(st.mu);
            st.cv.wait_until(lk, deadline, [&st] { return st.open_state != 0 || st.done; });
            return st.done && st.open_state == 0 ? -1 : st.open_state;
        };
        const int cam_open = wait_open(*cam_st);
        const int mic_open = wait_open(*mic_st);
        if (cam_open < 0 || mic_open < 0) {
            stop_av_measure_capture();
            return PREZENT_ERR_IO;   // missing, busy, or blocked by Windows privacy settings
        }

        // The picture delay is applied in steps of the rate presents run at (see update_video_delay).
        double hz = target_refresh_hz();
        if (auto it = screen_outputs.find(sid); it != screen_outputs.end() && it->second && it->second->swap.hwnd &&
                                                 !it->second->device_name.empty()) {
            hz = std::max(hz, detect_windows_refresh_hz(it->second->device_name.c_str()));
        }
        prezent::av::AvSyncMeasureSession::StartParams p;
        p.epoch_ns = av_sync_epoch_ns;
        p.now_ns = prezent::av::AvSyncClock::now_ns();
        p.beats = beats;
        p.audio_delay_ms = prezent_get_audio_output_delay_ms(core);
        p.video_delay_ms = prezent_get_screen_video_delay_ms(core, sid.c_str());
        p.frame_ms = 1000.0 / std::clamp(hz, 10.0, 500.0);
        av_measure_screen = sid;
        av_measure->start(p);
        rendered_state_revision = UINT64_MAX;
        return PREZENT_OK;
    }

    void clear_test_pattern_cache() {
        test_pattern_tex_cache.clear();
        std::vector<uint8_t>().swap(test_pattern_scratch_rgba);
    }

    ScreenPatternSetting resolve_test_pattern_for_screen(const std::string& screen_id) const {
        if (!screen_id.empty()) {
            if (auto it = screen_test_patterns.find(screen_id); it != screen_test_patterns.end()) {
                return it->second;
            }
        }
        return global_test_pattern;
    }

    ID3D11ShaderResourceView* acquire_test_pattern_srv(
        const std::string& screen_id,
        const ScreenPatternSetting& setting,
        uint32_t target_w,
        uint32_t target_h) {
        if (!device || setting.pattern == PREZENT_TEST_PATTERN_NONE) return nullptr;
        const uint32_t w = std::clamp<uint32_t>(target_w > 0 ? target_w : 1920u, 320u, 3840u);
        const uint32_t h = std::clamp<uint32_t>(target_h > 0 ? target_h : 1080u, 180u, 2160u);
        const std::string slot_id = screen_id.empty() ? std::string("screen_main") : screen_id;
        // The A/V sync plate prints the current audio delay, so a delay change rebuilds it.
        const int32_t delay_ms = (setting.pattern == PREZENT_TEST_PATTERN_AV_SYNC && core)
            ? prezent_get_audio_output_delay_ms(core)
            : 0;
        const std::string key = std::to_string(setting.pattern) + "|" + std::to_string(w) + "x" + std::to_string(h)
            + "|" + slot_id + "|" + setting.custom_path + "|d=" + std::to_string(delay_ms);
        if (auto it = test_pattern_tex_cache.find(slot_id); it != test_pattern_tex_cache.end() && it->second.key == key && it->second.srv) {
            return it->second.srv.Get();
        }

        ComPtr<ID3D11Texture2D> next_tex;
        ComPtr<ID3D11ShaderResourceView> next_srv;
        if (setting.pattern == PREZENT_TEST_PATTERN_CUSTOM_IMAGE) {
            if (!setting.custom_path.empty()) {
                LoadedD3D11Still loaded{};
                if (load_still_image_to_d3d11(device.Get(), setting.custom_path, loaded) && loaded.srv) {
                    next_tex = loaded.tex;
                    next_srv = loaded.srv;
                }
            }
        } else {
            // Live output: the shader draws the moving flash / needle / stepper over the static plate.
            if (prezent::calibration::generate_test_pattern_rgba(
                    setting.pattern, w, h, slot_id.c_str(), test_pattern_scratch_rgba,
                    delay_ms, /*av_sync_static_zero_ref=*/false)) {
                upload_rgba_texture(device.Get(), test_pattern_scratch_rgba.data(), w, h, next_tex, next_srv);
            }
        }
        if (next_srv) {
            test_pattern_tex_cache[slot_id] = CachedTestPatternTex{key, next_tex, next_srv};
            return next_srv.Get();
        }
        return nullptr;
    }

    void overlay_cache_clear() {
        overlay_cache.clear();
        overlay_cache_tick = 0;
        clear_test_pattern_cache();
        stage_worker.reset_pending();
        for (uint32_t i = 0; i < kStageTexRingCount; ++i) {
            stage_tex_ring[i].Reset();
            stage_srv_ring[i].Reset();
        }
        stage_tex_slot = 0;
        stage_tex_hash = 0;
        stage_active_tex.Reset();
        stage_active_srv.Reset();
    }

    bool acquire_overlay_texture(
        const PrezentRenderSnapshot& snap,
        uint32_t w,
        uint32_t h,
        ComPtr<ID3D11Texture2D>& out_tex,
        ComPtr<ID3D11ShaderResourceView>& out_srv) {
        out_tex.Reset();
        out_srv.Reset();
        if (!prezent::render::snapshot_has_any_overlay(snap)) return true;
        if (!core || !device || !prezent_has_deterministic_text_engine(core)) return true;

        const auto key = prezent::render::compute_overlay_visual_key(snap, w, h);
        if (auto it = overlay_cache.find(key); it != overlay_cache.end() && it->second.srv) {
            it->second.last_used = ++overlay_cache_tick;
            out_tex = it->second.tex;
            out_srv = it->second.srv;
            return true;
        }

        const size_t needed = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
        if (overlay_scratch_rgba.size() != needed) overlay_scratch_rgba.resize(needed);
        ComPtr<ID3D11Texture2D> next_tex;
        ComPtr<ID3D11ShaderResourceView> next_srv;
        if (prezent_render_styled_overlay_bitmap(core, &snap, w, h, overlay_scratch_rgba.data(), overlay_scratch_rgba.size()) != PREZENT_OK ||
            !upload_rgba_texture(device.Get(), overlay_scratch_rgba.data(), w, h, next_tex, next_srv)) {
            return false;
        }

        while (overlay_cache.size() >= kOverlayCacheMaxEntries) {
            auto oldest = overlay_cache.begin();
            for (auto it = overlay_cache.begin(); it != overlay_cache.end(); ++it) {
                if (it->second.last_used < oldest->second.last_used) oldest = it;
            }
            overlay_cache.erase(oldest);
        }
        overlay_cache[key] = CachedOverlayEntry{next_tex, next_srv, ++overlay_cache_tick};
        out_tex = next_tex;
        out_srv = next_srv;
        return true;
    }

    bool upload_stage_bitmap_to_ring(const uint8_t* rgba, uint32_t w, uint32_t h) {
        if (!device || !context || !rgba || w == 0 || h == 0) return false;
        const uint32_t slot = stage_tex_slot;
        if (!upload_or_update_rgba_texture(device.Get(), context.Get(), rgba, w, h, stage_tex_ring[slot], stage_srv_ring[slot])) {
            return false;
        }
        stage_active_tex = stage_tex_ring[slot];
        stage_active_srv = stage_srv_ring[slot];
        stage_tex_slot = (slot + 1u) % kStageTexRingCount;
        return true;
    }

    ~PrezentRenderer() {
        // A destructor that throws ends the process: nothing below is worth that.
        try {
            // Capture threads use Media Foundation and COM: stopped before anything else goes.
            av_measure->cancel();
            stop_av_measure_capture();
            join_av_finish();
            stop_media_worker();
            stage_worker.stop();
            wasapi_audio.stop();
            program_recorder.stop();
            release_device_resources();   // also stops the video / camera decode threads
            close_all_screen_outputs();
            preview.reset();
            dxgi_manager.Reset();
            // Media Foundation must not be shut down under a decode thread that is still running.
            if (mf_started && !mf_worker_abandoned) MFShutdown();
        } catch (...) {
            log_caught("~PrezentRenderer");
        }
        // A std::thread still joinable at destruction ends the process. These co-own everything they use.
        if (av_finish_thread.joinable()) av_finish_thread.detach();
        if (av_cam_thread.joinable()) av_cam_thread.detach();
        if (av_mic_thread.joinable()) av_mic_thread.detach();
    }

    // Tier 1.3: Per-Screen Physical Output Target (simultaneous Sanctuary, Stage Display, Livestream, Lobby!)
    struct ScreenOutputTarget {
        std::string screen_id;
        std::string role = "audience";
        OutputSwapChain swap;
        std::wstring device_name;
        std::string label;
        std::vector<std::wstring> companions;
        bool allow_primary = false;
        bool parked = false;
        // Per-screen overlay / stage cache & crossfade
        uint64_t cached_revision = 0;
        uint64_t cached_stage_hash = 0;
        bool has_presented_slide = false;
        bool transition_active = false;
        bool slide_retry_owed = false;
        std::chrono::steady_clock::time_point slide_retry_at{};
        ComPtr<ID3D11Texture2D> prev_slide_tex;
        ComPtr<ID3D11ShaderResourceView> prev_slide_srv;
        ComPtr<ID3D11Texture2D> slide_tex;
        ComPtr<ID3D11ShaderResourceView> slide_srv;
        std::chrono::steady_clock::time_point transition_start{};
        float transition_duration_sec = 0.35f;
        PrezentScreenWarpConfig warp{};

        // Per-screen picture delay: the final composed frames, time-stamped, held back on the GPU. The
        // newest frame overwrites the oldest; the one presented is the newest that is at least the delay old.
        struct DelaySlot {
            ComPtr<ID3D11Texture2D> tex;
            int64_t t_ns = 0;
            bool filled = false;
        };
        std::vector<DelaySlot> delay_slots;
        int32_t delay_requested_ms = 0;   // setting the ring was planned for
        int32_t delay_effective_ms = 0;   // delay actually applied (0 = none)
        uint32_t delay_w = 0;
        uint32_t delay_h = 0;
        double delay_ring_hz = 0.0;       // rate the ring was sized for
        double output_hz = 0.0;           // this display's refresh, re-read when Windows reports a change
        uint32_t output_hz_epoch = UINT32_MAX;

        void release_video_delay() {
            delay_slots.clear();
            delay_requested_ms = 0;
            delay_effective_ms = 0;
            delay_w = 0;
            delay_h = 0;
            delay_ring_hz = 0.0;
        }

        ScreenOutputTarget() {
            warp.tr_x = 1.0f; warp.br_x = 1.0f; warp.br_y = 1.0f; warp.bl_y = 1.0f;
            warp.blend_gamma = 2.2f; warp.led_crop_w = 1.0f; warp.led_crop_h = 1.0f;
        }

        void release_gpu() {
            swap.release_gpu_resources();
            prev_slide_srv.Reset(); prev_slide_tex.Reset();
            slide_srv.Reset(); slide_tex.Reset();
            cached_revision = 0;
            cached_stage_hash = 0;
            has_presented_slide = false;
            transition_active = false;
            release_video_delay();
        }
    };

    // Smooth GPU Crossfade Slide Textures for preview surface (uploaded once per slide change)
    bool has_presented_slide = false;
    bool transition_active = false;
    ComPtr<ID3D11Texture2D> prev_slide_tex;
    ComPtr<ID3D11ShaderResourceView> prev_slide_srv;
    ComPtr<ID3D11Texture2D> slide_tex;
    ComPtr<ID3D11ShaderResourceView> slide_srv;
    std::chrono::steady_clock::time_point transition_start{};
    float transition_duration_sec = 0.35f;

    static std::wstring utf8_to_wide_local(const std::string& s) {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
        return out;
    }

    // Tier 2.1 + 2.3: Real Windows WASAPI Multi-Bus Audio Track + Ambient Worship Pad + A/V Delay + NDI Audio Engine
    struct WinWasapiAudioEngine {
        struct BusParams {
            int32_t channel_start = 1;
            int32_t channel_count = 2;
            float gain_lin = 1.0f;
            bool muted = false;
        };

        std::mutex mu;
        std::thread worker;
        std::atomic<bool> stop_flag{false};
        std::atomic<bool> running{false};
        PrezentEngine* core = nullptr;
        bool mf_ready = false;

        std::string track_path;
        bool track_loop = true;
        BusParams track_bus{};
        bool pad_active = false;
        BusParams pad_bus{};
        std::shared_ptr<VideoAudioBridge> video_bridge;
        int32_t delay_ms = 0;
        int32_t stream_delay_ms = 0;   // NDI-embedded audio: its own delay, taken before the room delay
        bool ndi_embed = false;
        uint64_t track_generation = 0;
        bool av_sync_active = false;
        bool av_sync_blackout = false;
        int64_t av_sync_epoch_ns = 0;
        // Device output latency (IAudioClient::GetStreamLatency), refreshed whenever the stream opens.
        std::atomic<int64_t> output_latency_ns{12000000LL};

        double measured_output_latency_ms() const noexcept {
            return static_cast<double>(output_latency_ns.load(std::memory_order_acquire)) * 1e-6;
        }

        static BusParams resolve_bus(PrezentEngine* c, const char* bus_id) {
            BusParams out;
            if (!c || !bus_id || !bus_id[0]) return out;
            PrezentAudioBusSummary buses[16]{};
            const int32_t nb = prezent_list_audio_buses(c, buses, 16);
            for (int32_t i = 0; i < nb; ++i) {
                if (std::strcmp(buses[i].id, bus_id) == 0) {
                    out.channel_start = buses[i].channel_start;
                    out.channel_count = buses[i].channel_count;
                    out.gain_lin = std::pow(10.0f, std::clamp(buses[i].gain_db, -60.0f, 18.0f) / 20.0f);
                    out.muted = buses[i].muted != 0;
                    break;
                }
            }
            return out;
        }

        void sync(PrezentEngine* c, bool mf_ok, const PrezentBroadcastStatus& bstatus,
                  const std::shared_ptr<VideoAudioBridge>& vbridge = nullptr,
                  bool av_sync_on = false, int64_t av_sync_epoch = 0, bool blackout = false) {
            if (!c) return;
            PrezentWorshipPadState pad{};
            const bool have_pad = (prezent_get_worship_pad_state(c, &pad) == PREZENT_OK && pad.active != 0);
            const std::string want_track(bstatus.active_audio_track_path);
            const BusParams t_bus = resolve_bus(c, bstatus.active_audio_bus_id);
            const BusParams p_bus = resolve_bus(c, pad.bus_id);
            const int32_t d_ms = prezent_get_audio_output_delay_ms(c);
            const int32_t s_ms = prezent_get_stream_audio_delay_ms(c);
            const bool ndi = prezent_get_audio_ndi_embed(c);
            const bool have_video_audio = vbridge && vbridge->active.load(std::memory_order_acquire) &&
                                          (!vbridge->audio_probed.load(std::memory_order_acquire) ||
                                           vbridge->has_audio_stream.load(std::memory_order_acquire));

            bool should_run = false;
            {
                std::lock_guard<std::mutex> lock(mu);
                core = c;
                mf_ready = mf_ok;
                if (want_track != track_path) {
                    track_path = want_track;
                    ++track_generation;
                }
                track_bus = t_bus;
                pad_active = have_pad;
                pad_bus = p_bus;
                video_bridge = vbridge;
                delay_ms = d_ms;
                stream_delay_ms = s_ms;
                ndi_embed = ndi;
                av_sync_active = av_sync_on;
                av_sync_blackout = blackout;
                av_sync_epoch_ns = av_sync_on ? av_sync_epoch : 0;
                // The sync test beeps with nothing else playing, so it keeps the device open on its own.
                should_run = (!track_path.empty() || pad_active || have_video_audio || av_sync_on);
            }

            if (should_run && !running.load(std::memory_order_acquire)) {
                start_worker();
            } else if (!should_run && running.load(std::memory_order_acquire)) {
                stop();
            }
        }

        void start_worker() {
            stop();
            stop_flag.store(false, std::memory_order_release);
            running.store(true, std::memory_order_release);
            worker = std::thread([this]() { run_loop(); });
        }

        void stop() {
            stop_flag.store(true, std::memory_order_release);
            if (worker.joinable()) worker.join();
            running.store(false, std::memory_order_release);
        }

        ~WinWasapiAudioEngine() { stop(); }

    private:
        static void mix_stereo_onto_bus(
            const float* stereo, float* multi_out, uint32_t frames, uint32_t out_ch, const BusParams& bus) {
            if (bus.muted || out_ch == 0) return;
            int32_t start0 = std::max(0, bus.channel_start - 1);
            if (start0 >= static_cast<int32_t>(out_ch)) start0 = 0;
            const int32_t cnt = std::max(1, std::min<int32_t>(bus.channel_count, static_cast<int32_t>(out_ch) - start0));
            const float g = bus.gain_lin;
            for (uint32_t i = 0; i < frames; ++i) {
                const float l = stereo[i * 2 + 0] * g;
                const float r = stereo[i * 2 + 1] * g;
                float* dst = multi_out + static_cast<size_t>(i) * out_ch;
                if (cnt == 1) {
                    dst[start0] = prezent::av::soft_limit_sample(dst[start0] + 0.5f * (l + r));
                } else {
                    for (int32_t c = 0; c < cnt; ++c) {
                        dst[start0 + c] = prezent::av::soft_limit_sample(dst[start0 + c] + ((c % 2 == 0) ? l : r));
                    }
                }
            }
        }

        bool interruptible_sleep_ms(uint32_t total_ms) const {
            uint32_t slept = 0;
            while (slept < total_ms) {
                if (stop_flag.load(std::memory_order_acquire)) return false;
                const uint32_t step = std::min<uint32_t>(20u, total_ms - slept);
                Sleep(step);
                slept += step;
            }
            return !stop_flag.load(std::memory_order_acquire);
        }

        void run_loop() {
            const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

            // Elevate audio render thread to Windows MMCSS "Pro Audio" real-time priority (optional, dynamic load).
            using AvSetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
            using AvRevertFn = BOOL(WINAPI*)(HANDLE);
            HMODULE avrt_dll = LoadLibraryW(L"avrt.dll");
            AvRevertFn av_revert = nullptr;
            HANDLE mmcss_handle = nullptr;
            if (avrt_dll) {
                auto av_set = reinterpret_cast<AvSetFn>(GetProcAddress(avrt_dll, "AvSetMmThreadCharacteristicsW"));
                av_revert = reinterpret_cast<AvRevertFn>(GetProcAddress(avrt_dll, "AvRevertMmThreadCharacteristics"));
                if (av_set) {
                    DWORD task_idx = 0;
                    mmcss_handle = av_set(L"Pro Audio", &task_idx);
                }
            }

            // Outer hot-swap recovery loop: automatically reopens the new default audio device on
            // HDMI / USB / Bluetooth endpoint changes (AUDCLNT_E_DEVICE_INVALIDATED).
            while (!stop_flag.load(std::memory_order_acquire)) {
                ComPtr<IMMDeviceEnumerator> enumerator;
                ComPtr<IMMDevice> audio_device;
                ComPtr<IAudioClient> audio_client;
                ComPtr<IAudioRenderClient> render_client;

                WAVEFORMATEX* mix_fmt = nullptr;
                HRESULT ep_hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
                if (SUCCEEDED(ep_hr)) {
                    ep_hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &audio_device);
                }
                if (FAILED(ep_hr) || !audio_device) {
                    // No active audio endpoint (e.g. headless server / CI VM or all outputs unplugged):
                    // exit quietly if no device exists rather than spinning.
                    break;
                }
                bool ok = SUCCEEDED(audio_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(audio_client.GetAddressOf()))) &&
                          SUCCEEDED(audio_client->GetMixFormat(&mix_fmt)) && mix_fmt != nullptr;

                UINT32 buffer_frames = 0;
                uint32_t sample_rate = 48000;
                uint32_t out_channels = 2;
                DWORD ch_mask = 0;
                HANDLE buffer_event = nullptr;
                bool event_driven = false;

                if (ok) {
                    sample_rate = std::max<uint32_t>(8000u, mix_fmt->nSamplesPerSec);
                    out_channels = std::clamp<uint32_t>(mix_fmt->nChannels, 1u, 16u);
                    if (mix_fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix_fmt->cbSize >= 22) {
                        ch_mask = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix_fmt)->dwChannelMask;
                    }
                    // Explicitly request 32-bit IEEE float with WASAPI auto-conversion so 16/24-bit integer
                    // endpoints never corrupt or produce static when we write float samples.
                    WAVEFORMATEXTENSIBLE float_fmt{};
                    float_fmt.Format.wFormatTag = (out_channels <= 2u) ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_EXTENSIBLE;
                    float_fmt.Format.nChannels = static_cast<WORD>(out_channels);
                    float_fmt.Format.nSamplesPerSec = sample_rate;
                    float_fmt.Format.wBitsPerSample = 32;
                    float_fmt.Format.nBlockAlign = static_cast<WORD>(out_channels * 4u);
                    float_fmt.Format.nAvgBytesPerSec = sample_rate * float_fmt.Format.nBlockAlign;
                    float_fmt.Format.cbSize = (out_channels <= 2u) ? 0 : 22;
                    float_fmt.Samples.wValidBitsPerSample = 32;
                    float_fmt.dwChannelMask = ch_mask;
                    float_fmt.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

                    const REFERENCE_TIME hns_buf = 400000; // 40 ms shared low-latency buffer
                    const DWORD conv_flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                    buffer_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                    HRESULT init_hr = E_FAIL;
                    if (buffer_event) {
                        init_hr = audio_client->Initialize(
                            AUDCLNT_SHAREMODE_SHARED,
                            conv_flags | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            hns_buf, 0, &float_fmt.Format, nullptr);
                        if (SUCCEEDED(init_hr) && SUCCEEDED(audio_client->SetEventHandle(buffer_event))) {
                            event_driven = true;
                        } else {
                            CloseHandle(buffer_event);
                            buffer_event = nullptr;
                            audio_client.Reset();
                            if (SUCCEEDED(audio_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(audio_client.GetAddressOf())))) {
                                init_hr = audio_client->Initialize(AUDCLNT_SHAREMODE_SHARED, conv_flags, hns_buf, 0, &float_fmt.Format, nullptr);
                            }
                        }
                    } else {
                        init_hr = audio_client->Initialize(AUDCLNT_SHAREMODE_SHARED, conv_flags, hns_buf, 0, &float_fmt.Format, nullptr);
                    }
                    ok = SUCCEEDED(init_hr) &&
                         SUCCEEDED(audio_client->GetBufferSize(&buffer_frames)) &&
                         SUCCEEDED(audio_client->GetService(IID_PPV_ARGS(&render_client))) &&
                         SUCCEEDED(audio_client->Start());
                    if (ok) {
                        REFERENCE_TIME lat_hns = 0;
                        const bool lat_ok = SUCCEEDED(audio_client->GetStreamLatency(&lat_hns)) &&
                                            lat_hns >= 5000 && lat_hns <= 2500000;   // 0.5..250 ms
                        output_latency_ns.store(lat_ok ? static_cast<int64_t>(lat_hns) * 100 : 12000000LL,
                                                std::memory_order_release);
                    }
                }
                if (mix_fmt) CoTaskMemFree(mix_fmt);

                if (!ok || buffer_frames == 0) {
                    if (buffer_event) CloseHandle(buffer_event);
                    if (!interruptible_sleep_ms(200)) break;
                    continue;
                }

                ComPtr<IMFSourceReader> track_reader;
                uint64_t opened_gen = 0;
                std::deque<float> track_fifo;
                std::vector<float> video_stereo(static_cast<size_t>(buffer_frames) * 2u, 0.0f);
                std::vector<float> pad_stereo(static_cast<size_t>(buffer_frames) * 2u, 0.0f);
                std::vector<float> track_stereo(static_cast<size_t>(buffer_frames) * 2u, 0.0f);
                std::vector<float> ndi_mix(static_cast<size_t>(buffer_frames) * 2u, 0.0f);
                std::vector<float> sync_stereo(static_cast<size_t>(buffer_frames) * 2u, 0.0f);
                // NDI program audio: the same sources taken BEFORE the room delay, through their own
                // stream delay lines (the stream's picture has no projector latency to wait for).
                std::vector<float> video_ndi(static_cast<size_t>(buffer_frames) * 2u, 0.0f);
                std::vector<float> track_ndi(static_cast<size_t>(buffer_frames) * 2u, 0.0f);
                std::vector<float> pad_ndi(static_cast<size_t>(buffer_frames) * 2u, 0.0f);
                std::vector<float> sync_ndi(static_cast<size_t>(buffer_frames) * 2u, 0.0f);

                prezent::av::AudioDelayLine video_delay_line;
                prezent::av::AudioDelayLine track_delay_line;
                prezent::av::AudioDelayLine pad_delay_line;
                prezent::av::AudioDelayLine sync_delay_line;
                prezent::av::AudioDelayLine video_stream_line;
                prezent::av::AudioDelayLine track_stream_line;
                prezent::av::AudioDelayLine pad_stream_line;
                prezent::av::AudioDelayLine sync_stream_line;
                // Never prepared: the synth renders the pip undelayed into it (it skips a line that is not
                // ready), and the pip is then delayed separately for the room and for the stream.
                prezent::av::AudioDelayLine sync_no_delay;
                prezent::av::AvSyncAudioSynth sync_synth;
                prezent::av::SmoothGainRamp video_gain_ramp;
                video_delay_line.prepare(static_cast<double>(sample_rate), 2, 500);
                track_delay_line.prepare(static_cast<double>(sample_rate), 2, 500);
                pad_delay_line.prepare(static_cast<double>(sample_rate), 2, 500);
                sync_delay_line.prepare(static_cast<double>(sample_rate), 2, 500);
                video_stream_line.prepare(static_cast<double>(sample_rate), 2, 500);
                track_stream_line.prepare(static_cast<double>(sample_rate), 2, 500);
                pad_stream_line.prepare(static_cast<double>(sample_rate), 2, 500);
                sync_stream_line.prepare(static_cast<double>(sample_rate), 2, 500);
                video_gain_ramp.prepare(static_cast<double>(sample_rate), 15.0);
                video_gain_ramp.snap_to_zero();
                uint64_t seen_video_flush = 0;
                bool device_invalidated = false;
                bool ndi_was_on = false;
                bool sync_was_mixed = false;

                while (!stop_flag.load(std::memory_order_acquire)) {
                    if (event_driven && buffer_event) {
                        WaitForSingleObject(buffer_event, 35);
                        if (stop_flag.load(std::memory_order_acquire)) break;
                    }

                    UINT32 padding = 0;
                    const HRESULT pad_hr = audio_client->GetCurrentPadding(&padding);
                    if (FAILED(pad_hr)) {
                        device_invalidated = (pad_hr == AUDCLNT_E_DEVICE_INVALIDATED);
                        break;
                    }
                    const UINT32 avail = (buffer_frames > padding) ? (buffer_frames - padding) : 0;
                    if (avail < 64) {
                        if (!event_driven) Sleep(4);
                        continue;
                    }
                    // What we write now starts playing once the `padding` frames already queued have drained
                    // (device latency is added separately). steady_clock is QueryPerformanceCounter on Windows.
                    const int64_t buffer_start_ns = prezent::av::AvSyncClock::now_ns() +
                        static_cast<int64_t>(padding) * 1000000000LL / static_cast<int64_t>(sample_rate);

                    PrezentEngine* c = nullptr;
                    std::string want_path;
                    uint64_t want_gen = 0;
                    BusParams t_bus{}, p_bus{};
                    std::shared_ptr<VideoAudioBridge> vbridge;
                    bool want_pad = false;
                    bool want_ndi = false;
                    bool mf_ok = false;
                    int32_t d_ms = 0;
                    int32_t s_ms = 0;
                    bool sync_on = false;
                    bool sync_blackout = false;
                    int64_t sync_epoch = 0;
                    {
                        std::lock_guard<std::mutex> lock(mu);
                        c = core;
                        want_path = track_path;
                        want_gen = track_generation;
                        t_bus = track_bus;
                        p_bus = pad_bus;
                        vbridge = video_bridge;
                        want_pad = pad_active;
                        want_ndi = ndi_embed;
                        mf_ok = mf_ready;
                        d_ms = delay_ms;
                        s_ms = stream_delay_ms;
                        sync_on = av_sync_active;
                        sync_blackout = av_sync_blackout;
                        sync_epoch = av_sync_epoch_ns;
                    }

                    const size_t n2 = static_cast<size_t>(avail) * 2u;
                    const bool ndi_on = (c != nullptr) && want_ndi;
                    if (ndi_on && !ndi_was_on) {
                        // Stale audio from before the stream was last on must not reach it.
                        video_stream_line.clear();
                        track_stream_line.clear();
                        pad_stream_line.clear();
                        sync_stream_line.clear();
                    }
                    ndi_was_on = ndi_on;
                    if (ndi_on) {
                        video_ndi.assign(n2, 0.0f);
                        track_ndi.assign(n2, 0.0f);
                        pad_ndi.assign(n2, 0.0f);
                    }

                    // 1. Pull decoded video stereo PCM, publish hardware-locked master clock, apply delay & 15 ms ramp
                    video_stereo.assign(static_cast<size_t>(avail) * 2u, 0.0f);
                    bool have_video_audio_out = false;
                    if (vbridge) {
                        vbridge->target_sample_rate.store(sample_rate, std::memory_order_release);
                        const uint64_t vflush = vbridge->flush_epoch.load(std::memory_order_acquire);
                        if (vflush != seen_video_flush) {
                            seen_video_flush = vflush;
                            video_delay_line.clear();
                            video_stream_line.clear();
                            video_gain_ramp.snap_to_zero();
                        }
                        const bool v_playing = vbridge->playing.load(std::memory_order_acquire) &&
                                               vbridge->has_audio_stream.load(std::memory_order_acquire);
                        const float v_target_gain = v_playing ? vbridge->target_gain.load(std::memory_order_acquire) : 0.0f;
                        if (v_playing) {
                            const uint64_t cur_ep = vbridge->epoch.load(std::memory_order_acquire);
                            int64_t end_pts_100ns = 0;
                            bool has_pts = false;
                            const size_t popped = vbridge->fifo.pop(
                                video_stereo.data(), avail, sample_rate, cur_ep, end_pts_100ns, has_pts);
                            if (popped > 0 && has_pts) {
                                // Pre-delay PTS currently reaching the speakers (excluding the user's intentional lip-sync delay
                                // so video presentation leads the delayed speakers by exact `d_ms`!).
                                const int64_t queued_100ns = prezent::av::StereoAudioPcmFifo::frames_to_100ns(
                                    static_cast<size_t>(padding) + popped, sample_rate);
                                vbridge->master_clock.update(
                                    end_pts_100ns - queued_100ns, std::chrono::steady_clock::now(), cur_ep);
                            }
                            if (ndi_on) {
                                std::memcpy(video_ndi.data(), video_stereo.data(), n2 * sizeof(float));
                                video_stream_line.process_interleaved(video_ndi.data(), avail, s_ms);
                            }
                            video_delay_line.process_interleaved(video_stereo.data(), avail, d_ms);
                            have_video_audio_out = true;
                        } else if (video_gain_ramp.current() > 1e-4f) {
                            // Finish smooth 15 ms ramp-down to zero on pause/stop so pausing never clicks.
                            if (ndi_on) video_stream_line.process_interleaved(video_ndi.data(), avail, s_ms);
                            video_delay_line.process_interleaved(video_stereo.data(), avail, d_ms);
                            have_video_audio_out = true;
                        }
                        if (have_video_audio_out) {
                            // One gain ramp, applied to the room and the stream copies alike.
                            for (UINT32 i = 0; i < avail; ++i) {
                                const float g = video_gain_ramp.next(v_target_gain);
                                video_stereo[i * 2u + 0u] = prezent::av::soft_limit_sample(video_stereo[i * 2u + 0u] * g);
                                video_stereo[i * 2u + 1u] = prezent::av::soft_limit_sample(video_stereo[i * 2u + 1u] * g);
                                if (ndi_on) {
                                    video_ndi[i * 2u + 0u] = prezent::av::soft_limit_sample(video_ndi[i * 2u + 0u] * g);
                                    video_ndi[i * 2u + 1u] = prezent::av::soft_limit_sample(video_ndi[i * 2u + 1u] * g);
                                }
                            }
                        } else if (ndi_on) {
                            std::fill(video_ndi.begin(), video_ndi.begin() + static_cast<std::ptrdiff_t>(n2), 0.0f);
                        }
                    }

                    // 2. Open or close Media Foundation audio playlist track reader on track change
                    if (want_gen != opened_gen) {
                        opened_gen = want_gen;
                        track_reader.Reset();
                        track_fifo.clear();
                        track_delay_line.clear();
                        track_stream_line.clear();
                        if (mf_ok && !want_path.empty()) {
                            const std::wstring wpath = utf8_to_wide_local(want_path);
                            ComPtr<IMFSourceReader> sr;
                            if (SUCCEEDED(MFCreateSourceReaderFromURL(wpath.c_str(), nullptr, &sr)) && sr) {
                                if (configure_mf_audio_pcm_type(sr.Get(), sample_rate)) {
                                    track_reader = sr;
                                }
                            }
                        }
                    }

                    // Pull stereo PCM frames from Media Foundation audio playlist track
                    track_stereo.assign(static_cast<size_t>(avail) * 2u, 0.0f);
                    if (track_reader) {
                        while (track_fifo.size() < static_cast<size_t>(avail) * 2u) {
                            DWORD flags = 0;
                            ComPtr<IMFSample> sample;
                            if (FAILED(track_reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, nullptr, &flags, nullptr, &sample))) {
                                track_reader.Reset();
                                break;
                            }
                            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                                PROPVARIANT zero{};
                                zero.vt = VT_I8;
                                zero.hVal.QuadPart = 0;
                                if (FAILED(track_reader->SetCurrentPosition(GUID_NULL, zero))) {
                                    track_reader.Reset();
                                }
                                break;
                            }
                            if (!sample) break;
                            ComPtr<IMFMediaBuffer> buf;
                            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                                BYTE* ptr = nullptr;
                                DWORD len = 0;
                                if (SUCCEEDED(buf->Lock(&ptr, nullptr, &len)) && ptr && len >= sizeof(float) * 2u) {
                                    const size_t count = len / sizeof(float);
                                    const auto* fp = reinterpret_cast<const float*>(ptr);
                                    track_fifo.insert(track_fifo.end(), fp, fp + count);
                                    buf->Unlock();
                                }
                            }
                        }
                        const size_t take = std::min(track_fifo.size(), static_cast<size_t>(avail) * 2u);
                        for (size_t i = 0; i < take; ++i) {
                            track_stereo[i] = track_fifo.front();
                            track_fifo.pop_front();
                        }
                        if (ndi_on) {
                            std::memcpy(track_ndi.data(), track_stereo.data(), n2 * sizeof(float));
                            track_stream_line.process_interleaved(track_ndi.data(), avail, s_ms);
                        }
                        track_delay_line.process_interleaved(track_stereo.data(), avail, d_ms);
                    }

                    // 3. Synthesize ambient worship pad PCM directly from core + click-free delay
                    pad_stereo.assign(static_cast<size_t>(avail) * 2u, 0.0f);
                    if (c && want_pad) {
                        prezent_render_worship_pad_pcm(c, pad_stereo.data(), static_cast<int32_t>(avail), static_cast<int32_t>(sample_rate));
                        if (ndi_on) {
                            std::memcpy(pad_ndi.data(), pad_stereo.data(), n2 * sizeof(float));
                            pad_stream_line.process_interleaved(pad_ndi.data(), avail, s_ms);
                        }
                        pad_delay_line.process_interleaved(pad_stereo.data(), avail, d_ms);
                    }

                    // A/V sync calibration pip, through its own copy of the lip-sync delay, mixed into the pad
                    // bus BEFORE its gain/mute so the operator's fader and mute control it (as on macOS).
                    const bool sync_mixed = sync_on && !sync_blackout;
                    if (sync_mixed) {
                        // Synthesised once, undelayed; then delayed separately for the room and the stream.
                        sync_stereo.resize(n2);
                        sync_synth.render_stereo(
                            sync_stereo.data(), avail, static_cast<double>(sample_rate),
                            sync_epoch, buffer_start_ns, output_latency_ns.load(std::memory_order_acquire),
                            0, sync_no_delay);
                        if (ndi_on) {
                            sync_ndi.resize(n2);
                            std::memcpy(sync_ndi.data(), sync_stereo.data(), n2 * sizeof(float));
                            sync_stream_line.process_interleaved(sync_ndi.data(), avail, std::clamp(s_ms, 0, 500));
                            for (size_t i = 0; i < n2; ++i) pad_ndi[i] += sync_ndi[i];
                        }
                        sync_delay_line.process_interleaved(sync_stereo.data(), avail, std::clamp(d_ms, 0, 500));
                        for (size_t i = 0; i < n2; ++i) pad_stereo[i] += sync_stereo[i];
                    } else {
                        sync_synth.reset();
                        sync_delay_line.clear();
                        if (sync_was_mixed) sync_stream_line.clear();
                    }
                    sync_was_mixed = sync_mixed;

                    BYTE* out_bytes = nullptr;
                    const HRESULT buf_hr = render_client->GetBuffer(avail, &out_bytes);
                    if (SUCCEEDED(buf_hr) && out_bytes) {
                        auto* dst = reinterpret_cast<float*>(out_bytes);
                        std::memset(dst, 0, static_cast<size_t>(avail) * out_channels * sizeof(float));
                        if (have_video_audio_out) {
                            BusParams video_bus{};
                            video_bus.channel_start = 1;
                            video_bus.channel_count = 2;
                            video_bus.gain_lin = 1.0f;
                            video_bus.muted = false;
                            mix_stereo_onto_bus(video_stereo.data(), dst, avail, out_channels, video_bus);
                        }
                        if (track_reader || !track_fifo.empty()) {
                            mix_stereo_onto_bus(track_stereo.data(), dst, avail, out_channels, t_bus);
                        }
                        if (want_pad || sync_mixed) {
                            mix_stereo_onto_bus(pad_stereo.data(), dst, avail, out_channels, p_bus);
                        }
                        const HRESULT rel_hr = render_client->ReleaseBuffer(avail, 0);
                        if (FAILED(rel_hr)) {
                            device_invalidated = (rel_hr == AUDCLNT_E_DEVICE_INVALIDATED);
                            break;
                        }
                    } else if (FAILED(buf_hr)) {
                        device_invalidated = (buf_hr == AUDCLNT_E_DEVICE_INVALIDATED);
                        break;
                    }

                    if (ndi_on) {
                        ndi_mix.resize(n2);
                        for (size_t i = 0; i < n2; ++i) {
                            ndi_mix[i] = prezent::av::soft_limit_sample(video_ndi[i] + track_ndi[i] + pad_ndi[i]);
                        }
                        prezent_ndi_submit_audio_f32(c, ndi_mix.data(), static_cast<int32_t>(sample_rate), 2, static_cast<int32_t>(avail));
                    }
                }

                audio_client->Stop();
                track_reader.Reset();
                render_client.Reset();
                audio_client.Reset();
                audio_device.Reset();
                enumerator.Reset();
                if (buffer_event) CloseHandle(buffer_event);

                if (stop_flag.load(std::memory_order_acquire)) break;
                if (!device_invalidated) break;
                if (!interruptible_sleep_ms(150)) break;
            }

            if (mmcss_handle && av_revert) av_revert(mmcss_handle);
            if (avrt_dll) FreeLibrary(avrt_dll);
            running.store(false, std::memory_order_release);
            if (com_hr == S_OK || com_hr == S_FALSE) CoUninitialize();
        }
    };

    // Tier 2.1: Real Windows Media Foundation Hardware Program Recorder (IMFSinkWriter -> H.264 / HEVC MP4)
    struct WinProgramRecorder {
        ComPtr<IMFSinkWriter> writer;
        DWORD stream_index = 0;
        uint32_t width = 1920;
        uint32_t height = 1080;
        uint32_t fps = 30;
        int64_t frame_index = 0;
        bool active = false;
        std::string requested_path;
        std::string actual_path;
        std::vector<uint8_t> rgba_scratch;
        std::chrono::steady_clock::time_point last_frame_at{};

        static std::string make_unique_path(const std::string& raw) {
            std::filesystem::path p(utf8_to_wide_local(raw));
            std::error_code ec;
            if (!std::filesystem::exists(p, ec)) return raw;
            const auto stem = p.stem().wstring();
            const auto ext = p.extension().wstring();
            const auto dir = p.parent_path();
            for (int n = 2; n < 1000; ++n) {
                auto candidate = dir / (stem + L"-" + std::to_wstring(n) + ext);
                if (!std::filesystem::exists(candidate, ec)) {
                    const std::wstring w = candidate.wstring();
                    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
                    std::string out(static_cast<size_t>(std::max(0, len)), '\0');
                    if (len > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
                    return out;
                }
            }
            return raw;
        }

        bool start(const std::string& out_mp4_path, uint32_t bitrate_kbps, bool use_hevc, bool mf_ready) {
            stop();
            if (!mf_ready || out_mp4_path.empty()) return false;
            requested_path = out_mp4_path;
            actual_path = make_unique_path(out_mp4_path);
            const std::wstring wpath = utf8_to_wide_local(actual_path);

            ComPtr<IMFAttributes> attrs;
            if (SUCCEEDED(MFCreateAttributes(&attrs, 2))) {
                attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
                attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
            }
            if (FAILED(MFCreateSinkWriterFromURL(wpath.c_str(), nullptr, attrs.Get(), &writer)) || !writer) {
                actual_path.clear();
                return false;
            }

            ComPtr<IMFMediaType> out_type;
            if (FAILED(MFCreateMediaType(&out_type))) { stop(); return false; }
            out_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            out_type->SetGUID(MF_MT_SUBTYPE, use_hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264);
            out_type->SetUINT32(MF_MT_AVG_BITRATE, std::clamp(bitrate_kbps, 1000u, 80000u) * 1000u);
            out_type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            MFSetAttributeSize(out_type.Get(), MF_MT_FRAME_SIZE, width, height);
            MFSetAttributeRatio(out_type.Get(), MF_MT_FRAME_RATE, fps, 1);
            MFSetAttributeRatio(out_type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

            if (FAILED(writer->AddStream(out_type.Get(), &stream_index))) {
                // Fallback to H.264 if HEVC encoder MFT is not installed
                if (use_hevc) {
                    out_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
                    if (FAILED(writer->AddStream(out_type.Get(), &stream_index))) { stop(); return false; }
                } else {
                    stop();
                    return false;
                }
            }

            ComPtr<IMFMediaType> in_type;
            if (FAILED(MFCreateMediaType(&in_type))) { stop(); return false; }
            in_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            in_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            in_type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            in_type->SetUINT32(MF_MT_DEFAULT_STRIDE, width * 4);
            MFSetAttributeSize(in_type.Get(), MF_MT_FRAME_SIZE, width, height);
            MFSetAttributeRatio(in_type.Get(), MF_MT_FRAME_RATE, fps, 1);
            MFSetAttributeRatio(in_type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

            if (FAILED(writer->SetInputMediaType(stream_index, in_type.Get(), nullptr)) ||
                FAILED(writer->BeginWriting())) {
                stop();
                return false;
            }

            frame_index = 0;
            active = true;
            last_frame_at = std::chrono::steady_clock::time_point{};
            rgba_scratch.resize(static_cast<size_t>(width) * height * 4u, 0);
            return true;
        }

        void write_frame_from_core(PrezentEngine* c) {
            if (!active || !writer || !c) return;
            const auto now = std::chrono::steady_clock::now();
            if (frame_index > 0 && (now - last_frame_at) < std::chrono::milliseconds(30)) return;
            last_frame_at = now;

            if (prezent_render_screen_preview_rgba(c, "screen_main", false, width, height, rgba_scratch.data(), rgba_scratch.size()) != PREZENT_OK) {
                return;
            }

            const DWORD byte_len = width * height * 4u;
            ComPtr<IMFMediaBuffer> buf;
            if (FAILED(MFCreateMemoryBuffer(byte_len, &buf)) || !buf) return;
            BYTE* dst = nullptr;
            if (SUCCEEDED(buf->Lock(&dst, nullptr, nullptr)) && dst) {
                const size_t px_count = static_cast<size_t>(width) * height;
                for (size_t i = 0; i < px_count; ++i) {
                    const size_t o = i * 4u;
                    dst[o + 0] = rgba_scratch[o + 2]; // B
                    dst[o + 1] = rgba_scratch[o + 1]; // G
                    dst[o + 2] = rgba_scratch[o + 0]; // R
                    dst[o + 3] = 255;
                }
                buf->Unlock();
                buf->SetCurrentLength(byte_len);
            }

            ComPtr<IMFSample> sample;
            if (SUCCEEDED(MFCreateSample(&sample)) && sample) {
                const LONGLONG dur = 10000000LL / static_cast<LONGLONG>(fps);
                sample->AddBuffer(buf.Get());
                sample->SetSampleTime(frame_index * dur);
                sample->SetSampleDuration(dur);
                if (SUCCEEDED(writer->WriteSample(stream_index, sample.Get()))) {
                    ++frame_index;
                }
            }
        }

        void stop() {
            if (writer) {
                if (active) writer->Finalize();
                writer.Reset();
            }
            active = false;
            requested_path.clear();
            std::vector<uint8_t>().swap(rgba_scratch);
        }

        ~WinProgramRecorder() { stop(); }
    };

    MediaFoundationVideoPlayer video_player;
    MediaFoundationCameraInput camera_input;
    WinWasapiAudioEngine wasapi_audio;
    WinProgramRecorder program_recorder;
    std::chrono::steady_clock::time_point camera_retry_at{};
    bool camera_wanted = false;
    bool camera_problem = false;       // a camera notice is out; the next good frame reports the recovery
    bool rtmp_refused = false;
    OutputSwapChain preview;

    std::unordered_map<std::string, std::unique_ptr<ScreenOutputTarget>> screen_outputs;
    std::vector<std::string> output_order;
    std::string ndi_screen_id = "screen_livestream";
    uint64_t ndi_stage_hash = 0;
    int64_t last_stage_clock_sec = 0;
    std::chrono::steady_clock::time_point last_telemetry_publish{};

    uint32_t seen_display_epoch = 0;
    std::chrono::steady_clock::time_point display_settle_until{};
    std::chrono::steady_clock::time_point output_rebind_at{};         // next try at a swap chain that is missing
    std::chrono::steady_clock::time_point audience_vsync_present{};   // last audience present that waited for vblank

    static uint64_t stage_snapshot_hash(const PrezentStageSnapshot& s) {
        uint64_t h = 14695981039346656037ULL;
        auto mix = [&](const char* str, size_t max_len) {
            for (size_t i = 0; i < max_len && str[i] != '\0'; ++i) {
                h ^= static_cast<uint8_t>(str[i]);
                h *= 1099511628211ULL;
            }
            h ^= 0xFFu;
            h *= 1099511628211ULL;
        };
        mix(s.layout_name, sizeof(s.layout_name));
        mix(s.current_slide_text, sizeof(s.current_slide_text));
        mix(s.current_group_label, sizeof(s.current_group_label));
        mix(s.next_slide_text, sizeof(s.next_slide_text));
        mix(s.next_group_label, sizeof(s.next_group_label));
        mix(s.slide_notes, sizeof(s.slide_notes));
        mix(s.stage_message, sizeof(s.stage_message));
        mix(s.system_clock, sizeof(s.system_clock));
        mix(s.primary_timer_text, sizeof(s.primary_timer_text));
        h ^= s.timer_is_overrun;
        h *= 1099511628211ULL;
        return h;
    }

    static PrezentScreenWarpConfig identity_warp() {
        PrezentScreenWarpConfig w{};
        w.tr_x = 1.0f; w.br_x = 1.0f; w.br_y = 1.0f; w.bl_y = 1.0f;
        w.blend_gamma = 2.2f; w.led_crop_w = 1.0f; w.led_crop_h = 1.0f;
        return w;
    }

    static std::string infer_role(const std::string& screen_id, const char* explicit_role) {
        if (explicit_role && explicit_role[0] != '\0') return std::string(explicit_role);
        if (screen_id == "screen_stage") return "stage";
        if (screen_id == "screen_livestream") return "livestream";
        if (screen_id == "screen_lobby") return "lobby";
        return "audience";
    }

    ScreenOutputTarget* main_output() const {
        auto it = screen_outputs.find("screen_main");
        return it != screen_outputs.end() ? it->second.get() : nullptr;
    }

    void close_all_screen_outputs() {
        for (auto& [sid, target] : screen_outputs) {
            if (target) target->release_gpu();
        }
        flush_output_refs();
        for (auto& [sid, target] : screen_outputs) {
            if (target) target->swap.reset();
        }
        screen_outputs.clear();
        output_order.clear();
        notices.clear("audience-chain");
    }

    bool any_transition_active() const {
        if (transition_active || prev_slide_srv != nullptr) return true;
        for (const auto& [sid, tgt] : screen_outputs) {
            if (tgt && (tgt->transition_active || tgt->prev_slide_srv != nullptr)) return true;
        }
        return false;
    }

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
        const ScreenOutputTarget* main_out = main_output();
        const bool on_audience = main_out && main_out->swap.hwnd && !main_out->parked && !main_out->device_name.empty();
        display_refresh_hz = detect_windows_refresh_hz(on_audience ? main_out->device_name.c_str() : nullptr);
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
        overlay_cache_clear();
        still_cache_clear();
        stop_video();             // their decode threads use the device
        stop_camera();
        if (context) context->ClearState();
        preview.release_gpu_resources();
        for (auto& [sid, tgt] : screen_outputs) {
            if (tgt) tgt->release_gpu();
        }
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
        for (auto& [sid, tgt] : screen_outputs) {
            if (tgt && tgt->swap.hwnd) {
                bind_swap_chain(tgt->swap, tgt->swap.hwnd, tgt->swap.width, tgt->swap.height, tgt->swap.owns_hwnd);
            }
        }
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

    // Keeps every open screen output window on its physical display. Called from present after Windows
    // reports a display change: follows each display if it moved or changed mode, hides ("parks") the
    // window while unplugged so it never lands on the operator's screen, and restores it on reconnect.
    void reconcile_all_screen_displays() {
        const auto now = std::chrono::steady_clock::now();
        const uint32_t epoch = g_display_epoch.load(std::memory_order_relaxed);
        if (epoch != seen_display_epoch) {
            seen_display_epoch = epoch;
            display_settle_until = now + std::chrono::milliseconds(1500);
        } else if (now >= display_settle_until) {
            return;
        }
        update_display_refresh();
        if (screen_outputs.empty()) return;

        const std::vector<DisplayTarget> monitors = enumerate_monitors();
        for (const std::string& sid : output_order) {
            auto it = screen_outputs.find(sid);
            if (it == screen_outputs.end() || !it->second || !it->second->swap.hwnd) continue;
            ScreenOutputTarget& tgt = *it->second;

            const DisplayTarget* found = nullptr;
            for (const DisplayTarget& m : monitors) {
                if (m.device_name == tgt.device_name) {
                    found = &m;
                    break;
                }
            }
            if (!found && !tgt.allow_primary && monitors.size() > 1) {
                if (!tgt.label.empty() && tgt.label.rfind("\\\\.\\DISPLAY", 0) != 0) {
                    for (const DisplayTarget& m : monitors) {
                        if (m.is_primary) continue;
                        if (display_label(m.device_name) == tgt.label) {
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
                        if (std::find(tgt.companions.begin(), tgt.companions.end(), m.device_name) != tgt.companions.end()) {
                            continue;
                        }
                        candidate = &m;
                        ++newly_attached;
                    }
                    if (newly_attached == 1) found = candidate;
                }
                if (found) tgt.device_name = found->device_name;
            }
            const bool usable = found && (tgt.allow_primary || monitors.size() > 1);
            if (!usable) {
                if (!tgt.parked) {
                    ShowWindow(tgt.swap.hwnd, SW_HIDE);
                    tgt.parked = true;
                    notices.post("Display (" + tgt.label + ") for " + tgt.screen_id + " was disconnected. Output returns when plugged back in.");
                }
                continue;
            }
            tgt.companions.clear();
            for (const DisplayTarget& m : monitors) {
                if (m.device_name != found->device_name) tgt.companions.push_back(m.device_name);
            }
            tgt.label = display_label(found->device_name);

            const uint32_t w = static_cast<uint32_t>(found->bounds.right - found->bounds.left);
            const uint32_t h = static_cast<uint32_t>(found->bounds.bottom - found->bounds.top);
            RECT current{};
            GetWindowRect(tgt.swap.hwnd, &current);
            if (!EqualRect(&current, &found->bounds)) {
                SetWindowPos(tgt.swap.hwnd, HWND_TOPMOST, found->bounds.left, found->bounds.top,
                             static_cast<int>(w), static_cast<int>(h), SWP_NOACTIVATE);
            }
            if (w != tgt.swap.width || h != tgt.swap.height || !tgt.swap.swap_chain) {
                bind_swap_chain(tgt.swap, tgt.swap.hwnd, w, h, true);
            }
            if (tgt.parked) {
                ShowWindow(tgt.swap.hwnd, SW_SHOWNOACTIVATE);
                tgt.parked = false;
                update_display_refresh();
                notices.post("Display (" + tgt.label + ") is back. Output is showing again.");
            }
        }
    }

    bool output_chain_missing() const {
        if (preview.hwnd && !preview.swap_chain) return true;
        for (const auto& [sid, tgt] : screen_outputs) {
            if (tgt && tgt->swap.hwnd && !tgt->swap.swap_chain && !tgt->parked) return true;
        }
        return false;
    }

    void rebind_missing_outputs() {
        if (!output_chain_missing()) return;
        const auto now = std::chrono::steady_clock::now();
        if (now < output_rebind_at) return;
        output_rebind_at = now + std::chrono::seconds(1);
        if (preview.hwnd && !preview.swap_chain) {
            if (!IsWindow(preview.hwnd)) {
                preview.reset();
            } else {
                bind_swap_chain(preview, preview.hwnd, preview.width, preview.height, preview.owns_hwnd);
            }
        }
        for (const std::string& sid : output_order) {
            auto it = screen_outputs.find(sid);
            if (it == screen_outputs.end() || !it->second) continue;
            ScreenOutputTarget& tgt = *it->second;
            if (!tgt.swap.hwnd || tgt.swap.swap_chain || tgt.parked) continue;
            if (!IsWindow(tgt.swap.hwnd)) {
                tgt.swap.reset();
                notices.post("An output window (" + tgt.screen_id + ") was closed by Windows. Open the output again.");
            } else if (bind_swap_chain(tgt.swap, tgt.swap.hwnd, tgt.swap.width, tgt.swap.height, tgt.swap.owns_hwnd)) {
                if (notices.clear("audience-chain")) notices.post("The output on " + tgt.label + " is showing again.");
            } else {
                notices.raise("audience-chain", "The output on " + tgt.label + " could not be started. Prezent keeps trying.");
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
                    const bool initial_sys_mute = snap.is_blackout || snap.is_logo_active ||
                                                  (snap.active_layers_mask & PREZENT_LAYER_MEDIA) == 0;
                    if (!video_player.start(
                            path, dxgi_manager.Get(), video_config.high_quality_10bit != 0, video_config.hw_video_decode != 0,
                            snap.media_is_foreground != 0, snap.media_end_action, initial_sys_mute)) {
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

            if (!acquire_overlay_texture(snap, slide_w, slide_h, slide_tex, slide_srv)) {
                notices.raise("slide", "The slide text could not be drawn. The output shows the background only while Prezent keeps trying.");
                slide_retry_owed = true;
                slide_retry_at = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            }
            if (!slide_retry_owed) notices.clear("slide");   // drawn, or nothing to draw any more

            // Keep cold-start first slide instant; skip spurious crossfade if overlay pixels did not change.
            if (previous_srv.Get() == slide_srv.Get()) {
                // Visual overlay unchanged (e.g. media-only or timer revision bump).
            } else if (snap.transition_duration_ms == 0 || snap.transition_kind == PREZENT_TRANSITION_CUT || !has_presented_slide || (!previous_srv && !slide_srv)) {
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

        update_av_sync_epoch();
        wasapi_audio.sync(core, mf_started, bstatus, video_player.audio_bridge,
                          is_av_sync_test_active(), av_sync_epoch_ns, snap.is_blackout);

        PrezentProductionStatus prod{};
        if (prezent_get_production_status(core, &prod) == PREZENT_OK) {
            if (prod.is_recording != 0) {
                const std::string want_path(prod.recording_path);
                if (!program_recorder.active || program_recorder.requested_path != want_path) {
                    if (!program_recorder.start(want_path, prod.video_bitrate_kbps, prod.use_hevc != 0, mf_started)) {
                        notices.post("Program recording could not start. Check disk space and Media Foundation.");
                        prezent_stop_program_recording(core);
                    }
                }
            } else if (program_recorder.active) {
                program_recorder.stop();
            }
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
        } else if (prezent_has_deterministic_text_engine(core)) {
            constexpr uint32_t kNdiW = 1920;
            constexpr uint32_t kNdiH = 1080;
            if (ndi_screen_id == "screen_stage") {
                PrezentStageSnapshot st_snap{};
                if (prezent_get_stage_snapshot(core, &st_snap) == PREZENT_OK) {
                    const uint64_t sh = stage_snapshot_hash(st_snap);
                    if (output_started || ndi_stage_hash != sh) {
                        ndi_stream_rgba.assign(static_cast<size_t>(kNdiW) * kNdiH * 4, 0);
                        if (prezent_render_stage_display_bitmap(core, kNdiW, kNdiH, ndi_stream_rgba.data(), ndi_stream_rgba.size()) == PREZENT_OK) {
                            if (bstatus.ndi_sender_active) prezent_submit_ndi_rgba_frame(core, ndi_stream_rgba.data(), kNdiW, kNdiH);
                            if (dl_active) prezent_decklink_submit_rgba_frame(core, ndi_stream_rgba.data(), kNdiW, kNdiH);
                            ndi_stage_hash = sh;
                            ndi_pushed_revision = snap.frame_revision;
                        }
                    }
                }
            } else if (output_started || ndi_pushed_revision != snap.frame_revision) {
                PrezentRenderSnapshot stream_snap{};
                const char* target_ndi = ndi_screen_id.empty() ? "screen_livestream" : ndi_screen_id.c_str();
                if (prezent_get_screen_render_snapshot(core, target_ndi, &stream_snap) == PREZENT_OK) {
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
        }

        prezent_get_screen_warp(core, snap.screen_id, &cached_warp);
    }

    void drain_remote_media_commands() {
        if (!core) return;
        PrezentMediaCommand cmd{};
        while (prezent_poll_media_command(core, &cmd) == PREZENT_OK) {
            switch (cmd.kind) {
                case PREZENT_MEDIA_CMD_PLAY: video_player.play(); break;
                case PREZENT_MEDIA_CMD_PAUSE: video_player.pause(); break;
                case PREZENT_MEDIA_CMD_TOGGLE:
                    if (video_player.is_playing()) video_player.pause();
                    else video_player.play();
                    break;
                case PREZENT_MEDIA_CMD_RESTART:
                    video_player.seek(video_player.trim_in_sec);
                    video_player.play();
                    break;
                case PREZENT_MEDIA_CMD_SEEK: video_player.seek(cmd.value); break;
                case PREZENT_MEDIA_CMD_SET_MUTED: video_player.set_user_muted(cmd.flag != 0); break;
                case PREZENT_MEDIA_CMD_TOGGLE_MUTE: video_player.set_user_muted(!video_player.user_muted); break;
                case PREZENT_MEDIA_CMD_SET_VOLUME: video_player.set_volume(static_cast<float>(cmd.value)); break;
                case PREZENT_MEDIA_CMD_SET_LOOP: video_player.set_loop(cmd.flag != 0); break;
                default: break;
            }
        }
    }

    PrezentMediaTransportState build_media_transport_state() const {
        PrezentMediaTransportState st{};
        const bool has_video = !video_player.active_path.empty();
        const bool has_still = (still_bg_srv != nullptr || hap_srv != nullptr);
        st.has_media = (has_video || has_still) ? 1 : 0;
        st.is_video = has_video ? 1 : 0;
        st.is_foreground = video_player.is_foreground ? 1 : 0;
        st.is_looping = video_player.is_looping ? 1 : 0;
        st.is_muted = video_player.user_muted ? 1 : 0;
        st.end_action = video_player.end_action;
        st.trim_in_sec = video_player.trim_in_sec;
        st.trim_out_sec = video_player.trim_out_sec;
        st.volume = video_player.volume;
        if (has_video) {
            st.is_playing = video_player.is_playing() ? 1 : 0;
            st.position_sec = video_player.position_sec();
            st.duration_sec = video_player.duration_sec();
            write_cstr(st.media_path, sizeof(st.media_path), video_player.active_path);
        }
        return st;
    }

    void publish_core_media_telemetry(bool force = false) {
        if (!core) return;
        const auto now = std::chrono::steady_clock::now();
        if (!force && (now - last_telemetry_publish) < std::chrono::milliseconds(200)) return;
        last_telemetry_publish = now;
        const PrezentMediaTransportState st = build_media_transport_state();
        PrezentCoreMediaTelemetry ct{};
        ct.has_media = st.has_media;
        ct.is_video = st.is_video;
        ct.is_playing = st.is_playing;
        ct.is_foreground = st.is_foreground;
        ct.is_looping = st.is_looping;
        ct.is_muted = st.is_muted;
        ct.end_action = st.end_action;
        ct.position_sec = st.position_sec;
        ct.duration_sec = st.duration_sec;
        ct.volume = st.volume;
        write_cstr(ct.media_path, sizeof(ct.media_path), st.media_path);
        prezent_publish_media_telemetry(core, &ct);
    }

    float update_target_overlay(ScreenOutputTarget& tgt, const PrezentRenderSnapshot& scr_snap) {
        const auto now = std::chrono::steady_clock::now();
        const bool retry = tgt.slide_retry_owed && now >= tgt.slide_retry_at;
        if (retry || scr_snap.frame_revision != tgt.cached_revision) {
            tgt.cached_revision = scr_snap.frame_revision;
            tgt.slide_retry_owed = false;
            ComPtr<ID3D11Texture2D> previous_tex = tgt.slide_tex;
            ComPtr<ID3D11ShaderResourceView> previous_srv = tgt.slide_srv;
            tgt.slide_tex.Reset();
            tgt.slide_srv.Reset();

            if (!acquire_overlay_texture(scr_snap, slide_w, slide_h, tgt.slide_tex, tgt.slide_srv)) {
                tgt.slide_retry_owed = true;
                tgt.slide_retry_at = now + std::chrono::seconds(1);
            }
            if (previous_srv.Get() == tgt.slide_srv.Get()) {
                // Visual overlay unchanged (e.g. media-only or timer revision bump).
            } else if (scr_snap.transition_duration_ms == 0 || scr_snap.transition_kind == PREZENT_TRANSITION_CUT || !tgt.has_presented_slide || (!previous_srv && !tgt.slide_srv)) {
                tgt.prev_slide_tex.Reset();
                tgt.prev_slide_srv.Reset();
                tgt.transition_active = false;
                tgt.transition_duration_sec = 0.0f;
            } else {
                tgt.prev_slide_tex = previous_tex;
                tgt.prev_slide_srv = previous_srv;
                tgt.transition_active = true;
                tgt.transition_duration_sec = static_cast<float>(scr_snap.transition_duration_ms) / 1000.0f;
                tgt.transition_start = now;
            }
            tgt.has_presented_slide = true;
        }
        float alpha_t = 1.0f;
        if (tgt.transition_active && tgt.transition_duration_sec > 0.001f) {
            const float elapsed = std::chrono::duration<float>(now - tgt.transition_start).count();
            const float lin = std::clamp(elapsed / tgt.transition_duration_sec, 0.0f, 1.0f);
            alpha_t = lin * lin * (3.0f - 2.0f * lin);
            if (lin >= 1.0f) {
                tgt.prev_slide_srv.Reset();
                tgt.prev_slide_tex.Reset();
                tgt.transition_active = false;
                alpha_t = 1.0f;
            }
        } else {
            tgt.prev_slide_srv.Reset();
            tgt.prev_slide_tex.Reset();
            tgt.transition_active = false;
        }
        return alpha_t;
    }

    PrezentStatus open_screen_output(const std::string& screen_id, int32_t display_index, const std::string& role) {
        if (screen_id.empty()) return PREZENT_ERR_INVALID_ARG;
        if (!ensure_window_class_registered()) return PREZENT_ERR_IO;

        const std::vector<DisplayTarget> monitors = enumerate_monitors();
        const DisplayTarget* chosen = nullptr;
        if (display_index >= 0 && static_cast<size_t>(display_index) < monitors.size()) {
            chosen = &monitors[static_cast<size_t>(display_index)];
        } else {
            // Auto (-1): pick first external monitor NOT currently occupied by another open output
            for (const DisplayTarget& m : monitors) {
                if (m.is_primary) continue;
                bool in_use = false;
                for (const auto& [sid, tgt] : screen_outputs) {
                    if (sid != screen_id && tgt && tgt->swap.hwnd && !tgt->parked && tgt->device_name == m.device_name) {
                        in_use = true;
                        break;
                    }
                }
                if (!in_use) { chosen = &m; break; }
            }
            if (!chosen) {
                for (const DisplayTarget& m : monitors) {
                    if (!m.is_primary) { chosen = &m; break; }
                }
            }
        }
        if (!chosen) return PREZENT_ERR_NOT_FOUND;

        const RECT r = chosen->bounds;
        const uint32_t w = static_cast<uint32_t>(r.right - r.left);
        const uint32_t h = static_cast<uint32_t>(r.bottom - r.top);

        auto& slot = screen_outputs[screen_id];
        if (!slot) {
            slot = std::make_unique<ScreenOutputTarget>();
            slot->screen_id = screen_id;
            if (std::find(output_order.begin(), output_order.end(), screen_id) == output_order.end()) {
                if (screen_id == "screen_main") output_order.insert(output_order.begin(), screen_id);
                else output_order.push_back(screen_id);
            }
        }
        slot->role = role;
        slot->cached_revision = 0;
        slot->cached_stage_hash = 0;

        HWND hwnd = slot->swap.hwnd;
        if (!hwnd || !IsWindow(hwnd)) {
            const std::wstring title = L"Prezent Output — " + utf8_to_wide(screen_id.c_str());
            hwnd = CreateWindowExW(
                WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                kAudienceWindowClass,
                title.c_str(),
                WS_POPUP,
                r.left, r.top, static_cast<int>(w), static_cast<int>(h),
                nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!hwnd) return PREZENT_ERR_IO;
        } else {
            SetWindowPos(hwnd, HWND_TOPMOST, r.left, r.top, static_cast<int>(w), static_cast<int>(h), SWP_NOACTIVATE);
        }

        if (!bind_swap_chain(slot->swap, hwnd, w, h, true)) {
            if (slot->swap.hwnd != hwnd) DestroyWindow(hwnd);
            slot->swap.reset();
            return PREZENT_ERR_IO;
        }
        slot->device_name = chosen->device_name;
        slot->label = display_label(chosen->device_name);
        slot->companions.clear();
        for (const DisplayTarget& m : monitors) {
            if (m.device_name != chosen->device_name) slot->companions.push_back(m.device_name);
        }
        slot->allow_primary = chosen->is_primary;
        slot->parked = false;
        seen_display_epoch = g_display_epoch.load(std::memory_order_relaxed);
        update_display_refresh();
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        prezent_render_present_frame(this);
        return PREZENT_OK;
    }

    PrezentStatus close_screen_output(const std::string& screen_id) {
        auto it = screen_outputs.find(screen_id);
        if (it == screen_outputs.end()) return PREZENT_OK;
        if (it->second) {
            it->second->release_gpu();
            flush_output_refs();
            it->second->swap.reset();
        }
        screen_outputs.erase(it);
        output_order.erase(std::remove(output_order.begin(), output_order.end(), screen_id), output_order.end());
        if (screen_outputs.empty()) notices.clear("audience-chain");
        update_display_refresh();
        return PREZENT_OK;
    }

    void update_uniforms(const LayerUniforms& u) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(uniform_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &u, sizeof(u));
            context->Unmap(uniform_cb.Get(), 0);
        }
    }

    // ---- Per-screen picture delay ----

    // Sizes `tgt`'s delay ring for the screen's current setting. Cheap when nothing changed (one core
    // getter, like the warp read beside it). Allocation failure leaves the screen undelayed, never broken.
    void update_video_delay(ScreenOutputTarget& tgt) {
        const int32_t want = core ? std::clamp(prezent_get_screen_video_delay_ms(core, tgt.screen_id.c_str()), 0, 500) : 0;
        if (want == 0 || !device || !tgt.swap.back_buffer || tgt.swap.width == 0 || tgt.swap.height == 0) {
            if (!tgt.delay_slots.empty() || tgt.delay_effective_ms != 0 || tgt.delay_requested_ms != 0) {
                tgt.release_video_delay();
            }
            return;
        }
        const uint32_t epoch = g_display_epoch.load(std::memory_order_relaxed);
        if (tgt.output_hz_epoch != epoch || tgt.output_hz <= 0.0) {
            tgt.output_hz_epoch = epoch;
            tgt.output_hz = detect_windows_refresh_hz(tgt.device_name.empty() ? nullptr : tgt.device_name.c_str());
        }
        // The ring advances once per present, and presents are paced to target_refresh_hz(): size it for
        // whichever is faster so it always holds the whole delay.
        const double ring_hz = std::clamp(std::max(tgt.output_hz, target_refresh_hz()), 10.0, 500.0);
        const bool size_changed = tgt.swap.width != tgt.delay_w || tgt.swap.height != tgt.delay_h;
        if (want == tgt.delay_requested_ms && !size_changed && std::fabs(ring_hz - tgt.delay_ring_hz) < 0.5) return;

        if (size_changed) tgt.delay_slots.clear();   // old frames no longer match the back buffer
        tgt.delay_requested_ms = want;
        tgt.delay_w = tgt.swap.width;
        tgt.delay_h = tgt.swap.height;
        tgt.delay_ring_hz = ring_hz;
        const uint64_t bytes_per_frame = static_cast<uint64_t>(tgt.swap.width) * tgt.swap.height * 4u;
        const prezent::av::VideoDelayPlan plan = prezent::av::plan_video_delay(want, ring_hz, bytes_per_frame);
        if (plan.memory_capped) {
            log_line("[prezent-engine] picture delay capped by its GPU memory budget");
        }
        // Enough slots to span the delay given the store rule in apply_video_delay (video_delay_ring.hpp).
        const size_t slots = static_cast<size_t>(plan.slots);
        if (slots == 0) {
            tgt.delay_slots.clear();
            tgt.delay_effective_ms = 0;
            return;
        }
        // Shorter delay: drop the oldest frames.
        if (tgt.delay_slots.size() > slots) {
            std::sort(tgt.delay_slots.begin(), tgt.delay_slots.end(),
                      [](const auto& a, const auto& b) { return a.t_ns > b.t_ns; });
            tgt.delay_slots.resize(slots);
        }
        // Longer delay (or first use): new slots, filled from the oldest frame on the next present.
        D3D11_TEXTURE2D_DESC bb{};
        tgt.swap.back_buffer->GetDesc(&bb);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = bb.Width;
        desc.Height = bb.Height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = bb.Format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bool alloc_ok = true;
        while (tgt.delay_slots.size() < slots) {
            ScreenOutputTarget::DelaySlot slot;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, &slot.tex)) || !slot.tex) {
                alloc_ok = false;
                break;
            }
            tgt.delay_slots.push_back(std::move(slot));
        }
        if (!alloc_ok) {
            // Keeps delay_requested_ms: not retried every frame, only when the setting or size changes.
            tgt.delay_slots.clear();
            tgt.delay_effective_ms = 0;
            log_line("[prezent-engine] picture delay: out of video memory; the screen is shown undelayed");
            notices.raise("video-delay", "The picture delay on " + tgt.screen_id +
                                         " could not be applied (not enough video memory). The screen is shown without delay.");
            return;
        }
        notices.clear("video-delay");
        tgt.delay_effective_ms = plan.effective_ms;
    }

    // After the frame is composed into the back buffer: keeps it, and puts the delayed frame there instead.
    // Blackout is not delayed: the black frame goes out at once (and into the ring).
    void apply_video_delay(ScreenOutputTarget& tgt, OutputSwapChain& target, bool blackout_now) {
        if (tgt.delay_effective_ms <= 0 || tgt.delay_slots.empty() || !target.back_buffer || !context) return;
        if (target.width != tgt.delay_w || target.height != tgt.delay_h) return;   // re-planned next present
        const int64_t now = prezent::av::AvSyncClock::now_ns();
        auto& slots = tgt.delay_slots;
        context->OMSetRenderTargets(0, nullptr, nullptr);   // the back buffer is copied to and from below

        // New slots repeat the oldest frame held (or this frame, when there is no history yet).
        size_t oldest = slots.size();
        for (size_t i = 0; i < slots.size(); ++i) {
            if (slots[i].filled && (oldest == slots.size() || slots[i].t_ns < slots[oldest].t_ns)) oldest = i;
        }
        for (size_t i = 0; i < slots.size(); ++i) {
            if (slots[i].filled) continue;
            if (oldest < slots.size()) {
                context->CopyResource(slots[i].tex.Get(), slots[oldest].tex.Get());
                slots[i].t_ns = slots[oldest].t_ns;
            } else {
                context->CopyResource(slots[i].tex.Get(), target.back_buffer.Get());
                slots[i].t_ns = now;
            }
            slots[i].filled = true;
        }

        // This frame overwrites the oldest, unless it comes under 0.75 refresh after the newest stored one
        // (the host presents faster than the output): then it is not kept, so the slots keep spanning the
        // whole delay. Blackout frames are always kept, so the history after a blackout is black.
        size_t write = 0;
        size_t newest = 0;
        for (size_t i = 1; i < slots.size(); ++i) {
            if (slots[i].t_ns < slots[write].t_ns) write = i;
            if (slots[i].t_ns > slots[newest].t_ns) newest = i;
        }
        const bool store = blackout_now ||
                           prezent::av::video_delay_should_store(now, slots[newest].t_ns, tgt.delay_ring_hz);
        if (store) {
            context->CopyResource(slots[write].tex.Get(), target.back_buffer.Get());
            slots[write].t_ns = now;
        } else {
            write = slots.size();  // nothing written this present
        }
        if (blackout_now) return;

        // Show the newest frame that is at least the delay old (half a ring period of slack), else the oldest.
        const int64_t half_period = static_cast<int64_t>(5e8 / std::max(10.0, tgt.delay_ring_hz));
        const int64_t due = now - static_cast<int64_t>(tgt.delay_effective_ms) * 1000000LL + half_period;
        size_t show = slots.size();
        size_t oldest_now = 0;
        for (size_t i = 0; i < slots.size(); ++i) {
            if (slots[i].t_ns < slots[oldest_now].t_ns) oldest_now = i;
            if (slots[i].t_ns <= due && (show == slots.size() || slots[i].t_ns > slots[show].t_ns)) show = i;
        }
        if (show == slots.size()) show = oldest_now;
        if (show != write) context->CopyResource(target.back_buffer.Get(), slots[show].tex.Get());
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

    void render_target(
        OutputSwapChain& target,
        const PrezentRenderSnapshot& snap,
        const PrezentScreenWarpConfig& warp,
        ID3D11ShaderResourceView* cur_overlay_srv,
        ID3D11ShaderResourceView* prev_overlay_srv,
        float alpha_t,
        bool copy_to_spout,
        bool is_vsync_leader,
        bool stage_only_blit = false,
        const float* avsync_params = nullptr,
        ScreenOutputTarget* delay_target = nullptr,   // screen outputs only: never the operator preview
        bool blackout_now = false) {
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
        apply_warp_uniforms(u, warp);

        if (stage_only_blit) {
            context->OMSetBlendState(premul_blend.Get(), nullptr, 0xFFFFFFFFu);
            if (cur_overlay_srv) {
                u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
                u.opacity = 1.0f; u.color_mode = 0.0f;
                if (avsync_params) std::memcpy(u.avsync_params, avsync_params, sizeof(u.avsync_params));
                draw_quad_srv(u, cur_overlay_srv, nullptr, blit_ps.Get());
            }
        } else {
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

                // Layers 4-8: Deterministic Slide / Announcements / Props / Captions / Mask (6 GPU transition modes)
                u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
                u.color_mode = 0.0f;
                float prev_op = 1.0f - alpha_t;
                float cur_op = alpha_t;
                float prev_dx = 0.0f, prev_dy = 0.0f;
                float cur_dx = 0.0f, cur_dy = 0.0f;
                if (alpha_t < 0.999f) {
                    switch (snap.transition_kind) {
                        case PREZENT_TRANSITION_CUT:
                            prev_op = 0.0f; cur_op = 1.0f;
                            break;
                        case PREZENT_TRANSITION_FADE_BLACK:
                            if (alpha_t < 0.5f) {
                                prev_op = 1.0f - alpha_t * 2.0f;
                                cur_op = 0.0f;
                            } else {
                                prev_op = 0.0f;
                                cur_op = (alpha_t - 0.5f) * 2.0f;
                            }
                            break;
                        case PREZENT_TRANSITION_SLIDE_LEFT:
                            prev_dx = -2.0f * alpha_t;
                            cur_dx = 2.0f * (1.0f - alpha_t);
                            prev_op = 1.0f - alpha_t * 0.25f;
                            cur_op = 1.0f;
                            break;
                        case PREZENT_TRANSITION_SLIDE_RIGHT:
                            prev_dx = 2.0f * alpha_t;
                            cur_dx = -2.0f * (1.0f - alpha_t);
                            prev_op = 1.0f - alpha_t * 0.25f;
                            cur_op = 1.0f;
                            break;
                        case PREZENT_TRANSITION_PUSH_UP:
                            prev_dy = 2.0f * alpha_t;
                            cur_dy = -2.0f * (1.0f - alpha_t);
                            prev_op = 1.0f - alpha_t * 0.25f;
                            cur_op = 1.0f;
                            break;
                        default:
                            break;
                    }
                }
                if (prev_overlay_srv && alpha_t < 0.999f && prev_op > 0.001f) {
                    u.opacity = prev_op;
                    u.slide_offset[0] = prev_dx;
                    u.slide_offset[1] = prev_dy;
                    draw_quad_srv(u, prev_overlay_srv, nullptr, blit_ps.Get());
                }
                if (cur_overlay_srv && cur_op > 0.001f) {
                    u.opacity = cur_op;
                    u.slide_offset[0] = cur_dx;
                    u.slide_offset[1] = cur_dy;
                    draw_quad_srv(u, cur_overlay_srv, nullptr, blit_ps.Get());
                }
                u.slide_offset[0] = 0.0f;
                u.slide_offset[1] = 0.0f;
            }
        }

        // Per-screen picture delay: the final frame (after warp, blend and test pattern) goes into the ring
        // and the one from the delay ago is presented instead.
        if (delay_target) apply_video_delay(*delay_target, target, blackout_now);

        // Copy live composited frame straight to zero-copy Spout2 DXGI shared texture when resolution matches
        if (copy_to_spout && spout_shared_texture && target.back_buffer && target.width == 1920 && target.height == 1080) {
            context->CopyResource(spout_shared_texture.Get(), target.back_buffer.Get());
        }

        const bool tear = !video_config.vsync_enabled && target.allow_tearing;
        UINT sync_interval = 0;
        if (video_config.vsync_enabled && is_vsync_leader) {
            const auto now = std::chrono::steady_clock::now();
            const std::chrono::duration<double> refresh(1.0 / std::max(24.0, display_refresh_hz));
            if (now - audience_vsync_present >= refresh * 0.75) {
                sync_interval = 1;
                audience_vsync_present = now;
            }
        }
        const HRESULT hr = target.swap_chain->Present(sync_interval, tear ? DXGI_PRESENT_ALLOW_TEARING : 0u);
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            mark_device_lost(kDeviceLostNotice);
        } else if (FAILED(hr)) {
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
    return prezent_render_open_screen_output(renderer, "screen_main", display_index, "audience");
}
PREZENT_ABI_CATCH("prezent_render_open_audience_output", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_close_audience_output(PrezentRenderer* renderer) try {
    return prezent_render_close_screen_output(renderer, "screen_main");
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
    if (const PrezentRenderer::ScreenOutputTarget* main_out = renderer->main_output(); main_out && main_out->swap.hwnd) {
        s.is_open = 1;
        s.display_id = display_number(main_out->device_name);
        write_cstr(s.display_name, sizeof(s.display_name), main_out->label);
        for (const DisplayTarget& m : monitors) {
            if (m.device_name == main_out->device_name) {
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
    uint32_t caps = PREZENT_RENDER_CAP_AUDIO_PLAYBACK;
    if (renderer->mf_started) {
        caps |= PREZENT_RENDER_CAP_PROGRAM_RECORDING | PREZENT_RENDER_CAP_LIVE_CAMERA;
    }
    return caps;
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
    write_cstr(out_path, path_cap, renderer->program_recorder.actual_path);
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
    if (renderer->device_lost || !renderer->device) return true;
    if (renderer->is_av_sync_test_active()) return true;
    if (renderer->av_measure_capture_running()) return true;
    for (const auto& [sid, tgt] : renderer->screen_outputs) {
        // A delayed screen keeps presenting: its held-back frames are still to come out, and the delay
        // is counted in presents, so they have to keep the display's pace.
        if (tgt && !tgt->parked && tgt->swap.swap_chain && tgt->delay_effective_ms > 0) return true;
    }
    if (renderer->output_chain_missing()) return true;
    if (!renderer->screen_outputs.empty() &&
        (g_display_epoch.load(std::memory_order_relaxed) != renderer->seen_display_epoch ||
         std::chrono::steady_clock::now() < renderer->display_settle_until)) {
        return true;
    }
    if (renderer->media_load_in_flight || renderer->slide_retry_owed || renderer->stage_worker.has_work_or_ready()) return true;
    if (!renderer->video_player.active_path.empty() && renderer->video_player.is_playing()) return true;
    if (renderer->camera_input.active || (renderer->camera_wanted && renderer->mf_started)) return true;
    if (renderer->any_transition_active()) return true;
    if (renderer->program_recorder.active) return true;
    bool stage_active = (renderer->ndi_was_active && renderer->ndi_screen_id == "screen_stage");
    if (!stage_active) {
        for (const auto& [sid, tgt] : renderer->screen_outputs) {
            if (tgt && tgt->role == "stage" && !tgt->parked && tgt->swap.hwnd) { stage_active = true; break; }
        }
    }
    if (stage_active) {
        const int64_t now_sec = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (now_sec != renderer->last_stage_clock_sec) return true;
    }
    if (!renderer->core) return false;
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
    if (!renderer->ensure_device()) return PREZENT_ERR_IO;

    const uint64_t state_revision = prezent_get_state_revision(renderer->core);
    PrezentRenderSnapshot snap{};
    if (prezent_get_render_snapshot(renderer->core, &snap) != PREZENT_OK) {
        return PREZENT_ERR_INVALID_ARG;
    }
    renderer->reconcile_all_screen_displays();
    renderer->rebind_missing_outputs();
    renderer->sync_media_and_slide(snap);
    renderer->drain_remote_media_commands();
    const bool mute_video = snap.is_blackout || snap.is_logo_active ||
                            (snap.active_layers_mask & PREZENT_LAYER_MEDIA) == 0;
    renderer->video_player.apply_audio_state(mute_video);
    renderer->sync_broadcast(snap);
    renderer->tick_av_measurement(snap);
    renderer->pump_video();
    if (renderer->video_player.consume_nonlooping_finished() && renderer->core) {
        if (renderer->video_player.end_action == PREZENT_MEDIA_END_CLEAR) {
            prezent_clear_layers(renderer->core, PREZENT_LAYER_MEDIA);
        } else if (renderer->video_player.end_action == PREZENT_MEDIA_END_NEXT_SLIDE) {
            prezent_clear_layers(renderer->core, PREZENT_LAYER_MEDIA);
            prezent_next_slide(renderer->core);
        }
    }
    renderer->publish_core_media_telemetry();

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

    // 1. Render ALL open physical screen outputs FIRST (Sanctuary + Native Stage Display + Lobby/Livestream)
    {
        uint64_t ready_hash = 0;
        uint32_t ready_w = 0, ready_h = 0;
        if (renderer->stage_worker.consume_ready(ready_hash, ready_w, ready_h, renderer->stage_upload_rgba)) {
            if (renderer->upload_stage_bitmap_to_ring(renderer->stage_upload_rgba.data(), ready_w, ready_h)) {
                renderer->stage_tex_hash = ready_hash;
            }
        }
    }
    bool any_live_swap = false;
    bool has_stage_output = false;
    bool used_vsync_leader = false;
    // A/V sync test: one sample per present, taken at the approximate scan-out time (half a refresh ahead).
    const double hz_est = std::clamp(renderer->display_refresh_hz > 1.0 ? renderer->display_refresh_hz : 60.0, 24.0, 240.0);
    const int64_t vsync_lead_ns = static_cast<int64_t>(std::llround(0.5e9 / hz_est));
    const prezent::av::AvSyncVisualSample av_sample = renderer->is_av_sync_test_active()
        ? prezent::av::AvSyncClock::sample_visual(renderer->av_sync_epoch_ns, prezent::av::AvSyncClock::now_ns() + vsync_lead_ns)
        : prezent::av::AvSyncVisualSample{};
    const float avsync_vec[4] = {
        static_cast<float>(av_sample.phase_ms),
        av_sample.flash_strength,
        av_sample.frame_idx_60,
        1.0f
    };
    // Automatic A/V measurement: the measured screen alone shows the full-screen white hold (w = 2),
    // sampled for the same scan-out time as the test above.
    const bool av_measuring = renderer->av_sync_epoch_ns > 0 && renderer->av_measure->collecting();
    float measure_vec[4] = {0.0f, 0.0f, 0.0f, 2.0f};
    if (av_measuring) {
        const prezent::av::AvSyncVisualSample ms = prezent::av::AvSyncClock::sample_visual(
            renderer->av_sync_epoch_ns, prezent::av::AvSyncClock::now_ns() + vsync_lead_ns, prezent::av::kMeasureFlashHoldMs);
        measure_vec[0] = static_cast<float>(ms.phase_ms);
        measure_vec[1] = ms.flash_strength;
        measure_vec[2] = ms.frame_idx_60;
    }
    const auto avsync_for = [&](const std::string& screen_id) -> const float* {
        return (av_measuring && screen_id == renderer->av_measure_screen) ? measure_vec : avsync_vec;
    };
    for (const std::string& sid : renderer->output_order) {
        auto it = renderer->screen_outputs.find(sid);
        if (it == renderer->screen_outputs.end() || !it->second) continue;
        PrezentRenderer::ScreenOutputTarget& tgt = *it->second;
        if (tgt.parked || !tgt.swap.swap_chain) continue;
        any_live_swap = true;
        renderer->update_video_delay(tgt);
        const bool vsync_leader = !used_vsync_leader;
        used_vsync_leader = true;
        const bool is_main = (tgt.screen_id == "screen_main");
        if (tgt.role == "stage") {
            has_stage_output = true;
            const auto st_pat = renderer->resolve_test_pattern_for_screen(tgt.screen_id);
            if (!snap.is_blackout && st_pat.pattern != PREZENT_TEST_PATTERN_NONE) {
                if (ID3D11ShaderResourceView* pat_srv = renderer->acquire_test_pattern_srv(
                        tgt.screen_id, st_pat, tgt.swap.width, tgt.swap.height)) {
                    prezent_get_screen_warp(renderer->core, tgt.screen_id.c_str(), &tgt.warp);
                    PrezentRenderSnapshot pat_pass{};
                    renderer->render_target(tgt.swap, pat_pass, tgt.warp,
                                            pat_srv, nullptr, 1.0f, false, vsync_leader, true,
                                            st_pat.pattern == PREZENT_TEST_PATTERN_AV_SYNC ? avsync_for(tgt.screen_id) : nullptr,
                                            &tgt, false);
                    continue;
                }
            }
            PrezentStageSnapshot st_snap{};
            if (prezent_get_stage_snapshot(renderer->core, &st_snap) == PREZENT_OK) {
                const uint64_t sh = PrezentRenderer::stage_snapshot_hash(st_snap);
                if (renderer->stage_active_srv && renderer->stage_tex_hash == sh) {
                    tgt.slide_tex = renderer->stage_active_tex;
                    tgt.slide_srv = renderer->stage_active_srv;
                    tgt.cached_stage_hash = sh;
                } else if (!tgt.slide_srv) {
                    const size_t needed = static_cast<size_t>(renderer->slide_w) * renderer->slide_h * 4;
                    if (renderer->stage_upload_rgba.size() != needed) renderer->stage_upload_rgba.resize(needed);
                    if (prezent_render_stage_display_bitmap(renderer->core, renderer->slide_w, renderer->slide_h,
                                                            renderer->stage_upload_rgba.data(), renderer->stage_upload_rgba.size()) == PREZENT_OK &&
                        renderer->upload_stage_bitmap_to_ring(renderer->stage_upload_rgba.data(), renderer->slide_w, renderer->slide_h)) {
                        renderer->stage_tex_hash = sh;
                        tgt.slide_tex = renderer->stage_active_tex;
                        tgt.slide_srv = renderer->stage_active_srv;
                        tgt.cached_stage_hash = sh;
                    }
                } else if (sh != tgt.cached_stage_hash) {
                    renderer->stage_worker.request(renderer->core, sh, renderer->slide_w, renderer->slide_h);
                    if (renderer->stage_active_srv) {
                        tgt.slide_tex = renderer->stage_active_tex;
                        tgt.slide_srv = renderer->stage_active_srv;
                        tgt.cached_stage_hash = renderer->stage_tex_hash;
                    }
                }
                PrezentRenderSnapshot stage_pass{};
                renderer->render_target(tgt.swap, stage_pass, PrezentRenderer::identity_warp(),
                                        tgt.slide_srv.Get(), nullptr, 1.0f, false, vsync_leader, true,
                                        nullptr, &tgt, false);
            }
        } else {
            PrezentRenderSnapshot scr_snap{};
            if (prezent_get_screen_render_snapshot(renderer->core, tgt.screen_id.c_str(), &scr_snap) != PREZENT_OK) {
                scr_snap = snap;
            }
            prezent_get_screen_warp(renderer->core, tgt.screen_id.c_str(), &tgt.warp);
            const auto scr_pat = renderer->resolve_test_pattern_for_screen(tgt.screen_id);
            ID3D11ShaderResourceView* pat_srv = (!scr_snap.is_blackout && scr_pat.pattern != PREZENT_TEST_PATTERN_NONE)
                ? renderer->acquire_test_pattern_srv(tgt.screen_id, scr_pat, tgt.swap.width, tgt.swap.height)
                : nullptr;
            if (pat_srv) {
                PrezentRenderSnapshot pat_pass{};
                renderer->render_target(tgt.swap, pat_pass, tgt.warp,
                                        pat_srv, nullptr, 1.0f, is_main, vsync_leader, true,
                                        scr_pat.pattern == PREZENT_TEST_PATTERN_AV_SYNC ? avsync_for(tgt.screen_id) : nullptr,
                                        &tgt, false);
            } else {
                const float scr_alpha = renderer->update_target_overlay(tgt, scr_snap);
                renderer->render_target(tgt.swap, scr_snap, tgt.warp,
                                        tgt.slide_srv.Get(), tgt.prev_slide_srv.Get(), scr_alpha,
                                        is_main, vsync_leader, false,
                                        nullptr, &tgt, scr_snap.is_blackout);
            }
        }
    }
    if (has_stage_output || renderer->ndi_screen_id == "screen_stage") {
        renderer->last_stage_clock_sec = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // 2. Render embedded preview monitor & capture active program recording frame
    {
        const std::string prev_sid(snap.screen_id[0] ? snap.screen_id : "screen_main");
        const auto prev_pat = renderer->resolve_test_pattern_for_screen(prev_sid);
        if (!snap.is_blackout && prev_pat.pattern != PREZENT_TEST_PATTERN_NONE) {
            if (ID3D11ShaderResourceView* pat_srv = renderer->acquire_test_pattern_srv(
                    prev_sid, prev_pat, 1920u, 1080u)) {
                PrezentRenderSnapshot pat_pass{};
                renderer->render_target(renderer->preview, pat_pass, renderer->cached_warp,
                                        pat_srv, nullptr, 1.0f, !any_live_swap, false, true,
                                        prev_pat.pattern == PREZENT_TEST_PATTERN_AV_SYNC ? avsync_vec : nullptr);
            } else {
                renderer->render_target(renderer->preview, snap, renderer->cached_warp,
                                        renderer->slide_srv.Get(), renderer->prev_slide_srv.Get(), alpha_t,
                                        !any_live_swap, false, false);
            }
        } else {
            renderer->render_target(renderer->preview, snap, renderer->cached_warp,
                                    renderer->slide_srv.Get(), renderer->prev_slide_srv.Get(), alpha_t,
                                    !any_live_swap, false, false);
        }
    }
    if (renderer->program_recorder.active) {
        renderer->program_recorder.write_frame_from_core(renderer->core);
    }
    renderer->rendered_state_revision = renderer->device_lost ? UINT64_MAX : state_revision;
    renderer->record_frame_presented();
    return renderer->device_lost ? PREZENT_ERR_IO : PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_present_frame", PREZENT_ERR_INTERNAL)

/* ---- Tier 1.3: Multi-Output Physical & Virtual Screen API ---- */

PrezentStatus prezent_render_open_screen_output(
    PrezentRenderer* renderer,
    const char* screen_id,
    int32_t display_index,
    const char* role) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return PREZENT_ERR_INVALID_ARG;
    const std::string sid(screen_id);
    return renderer->open_screen_output(sid, display_index, PrezentRenderer::infer_role(sid, role));
}
PREZENT_ABI_CATCH("prezent_render_open_screen_output", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_close_screen_output(
    PrezentRenderer* renderer,
    const char* screen_id) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return PREZENT_ERR_INVALID_ARG;
    return renderer->close_screen_output(screen_id);
}
PREZENT_ABI_CATCH("prezent_render_close_screen_output", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_close_all_screen_outputs(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->close_all_screen_outputs();
    renderer->update_display_refresh();
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_close_all_screen_outputs", PREZENT_ERR_INTERNAL)

int32_t prezent_render_list_active_outputs(
    const PrezentRenderer* renderer,
    PrezentScreenOutputInfo* out_outputs,
    int32_t max_outputs) try {
    if (!renderer || !out_outputs || max_outputs <= 0) return 0;
    const std::vector<DisplayTarget> monitors = enumerate_monitors();
    int32_t count = 0;
    for (const std::string& sid : renderer->output_order) {
        if (count >= max_outputs) break;
        auto it = renderer->screen_outputs.find(sid);
        if (it == renderer->screen_outputs.end() || !it->second || !it->second->swap.hwnd) continue;
        const auto& tgt = *it->second;
        PrezentScreenOutputInfo info{};
        write_cstr(info.screen_id, sizeof(info.screen_id), tgt.screen_id);
        write_cstr(info.role, sizeof(info.role), tgt.role);
        info.display_index = -1;
        info.display_id = display_number(tgt.device_name);
        info.width = static_cast<int32_t>(tgt.swap.width);
        info.height = static_cast<int32_t>(tgt.swap.height);
        info.is_open = 1;
        for (size_t i = 0; i < monitors.size(); ++i) {
            if (monitors[i].device_name == tgt.device_name) {
                info.display_index = static_cast<int32_t>(i);
                info.display_connected = 1;
                info.is_on_primary = monitors[i].is_primary ? 1 : 0;
                break;
            }
        }
        write_cstr(info.display_name, sizeof(info.display_name), tgt.label);
        out_outputs[count++] = info;
    }
    return count;
}
PREZENT_ABI_CATCH("prezent_render_list_active_outputs", 0)

PrezentStatus prezent_render_set_ndi_screen_id(
    PrezentRenderer* renderer,
    const char* screen_id) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return PREZENT_ERR_INVALID_ARG;
    renderer->ndi_screen_id = screen_id;
    renderer->ndi_pushed_revision = 0;
    renderer->ndi_stage_hash = 0;
    renderer->rendered_state_revision = UINT64_MAX;
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_set_ndi_screen_id", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_get_ndi_screen_id(
    const PrezentRenderer* renderer,
    char* out_screen_id,
    size_t cap) try {
    if (!renderer || !out_screen_id || cap == 0) return PREZENT_ERR_INVALID_ARG;
    write_cstr(out_screen_id, cap, renderer->ndi_screen_id);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_ndi_screen_id", PREZENT_ERR_INTERNAL)

/* ---- Tier 1.4: Media Playback Transport API ---- */

PrezentStatus prezent_render_media_play(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.play();
    renderer->publish_core_media_telemetry(true);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_media_play", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_media_pause(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.pause();
    renderer->publish_core_media_telemetry(true);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_media_pause", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_media_seek(PrezentRenderer* renderer, double seconds) try {
    if (!renderer || !std::isfinite(seconds)) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.seek(seconds);
    renderer->rendered_state_revision = UINT64_MAX;
    renderer->publish_core_media_telemetry(true);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_media_seek", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_media_set_volume(PrezentRenderer* renderer, float volume_0_to_1) try {
    if (!renderer || !std::isfinite(volume_0_to_1)) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_volume(volume_0_to_1);
    renderer->publish_core_media_telemetry(true);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_media_set_volume", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_media_set_muted(PrezentRenderer* renderer, bool muted) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_user_muted(muted);
    renderer->publish_core_media_telemetry(true);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_media_set_muted", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_media_set_loop(PrezentRenderer* renderer, bool loop_enabled) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_loop(loop_enabled);
    renderer->publish_core_media_telemetry(true);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_media_set_loop", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_media_set_trim(PrezentRenderer* renderer, double in_sec, double out_sec) try {
    if (!renderer || !std::isfinite(in_sec) || !std::isfinite(out_sec)) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_trim(in_sec, out_sec);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_media_set_trim", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_media_set_end_action(PrezentRenderer* renderer, uint8_t end_action) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_end_action(end_action);
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_media_set_end_action", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_get_media_transport_state(
    const PrezentRenderer* renderer,
    PrezentMediaTransportState* out_state) try {
    if (!renderer || !out_state) return PREZENT_ERR_INVALID_ARG;
    *out_state = renderer->build_media_transport_state();
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_media_transport_state", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_set_test_pattern(
    PrezentRenderer* renderer,
    const char* screen_id,
    int32_t pattern,
    const char* custom_image_path) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    if (pattern < PREZENT_TEST_PATTERN_NONE || pattern > PREZENT_TEST_PATTERN_AV_SYNC) {
        return PREZENT_ERR_INVALID_ARG;
    }
    const std::string cpath = (custom_image_path && custom_image_path[0]) ? std::string(custom_image_path) : std::string();
    if (pattern == PREZENT_TEST_PATTERN_CUSTOM_IMAGE && cpath.empty()) {
        return PREZENT_ERR_INVALID_ARG;
    }
    if (!screen_id || screen_id[0] == '\0') {
        renderer->global_test_pattern = PrezentRenderer::ScreenPatternSetting{pattern, cpath};
        renderer->screen_test_patterns.clear();
    } else {
        const std::string sid(screen_id);
        if (pattern == PREZENT_TEST_PATTERN_NONE) {
            renderer->screen_test_patterns.erase(sid);
            if (renderer->global_test_pattern.pattern != PREZENT_TEST_PATTERN_NONE) {
                renderer->screen_test_patterns[sid] = PrezentRenderer::ScreenPatternSetting{PREZENT_TEST_PATTERN_NONE, {}};
            }
        } else {
            renderer->screen_test_patterns[sid] = PrezentRenderer::ScreenPatternSetting{pattern, cpath};
        }
    }
    if (renderer->global_test_pattern.pattern == PREZENT_TEST_PATTERN_NONE && renderer->screen_test_patterns.empty()) {
        renderer->clear_test_pattern_cache();
    }
    // The beep starts / stops on the next present (sync_broadcast), which the forced redraw below triggers.
    renderer->update_av_sync_epoch();
    renderer->rendered_state_revision = UINT64_MAX;
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_set_test_pattern", PREZENT_ERR_INTERNAL)

int32_t prezent_render_get_test_pattern(
    const PrezentRenderer* renderer,
    const char* screen_id) try {
    if (!renderer) return PREZENT_TEST_PATTERN_NONE;
    if (!screen_id || screen_id[0] == '\0') {
        return renderer->global_test_pattern.pattern;
    }
    return renderer->resolve_test_pattern_for_screen(std::string(screen_id)).pattern;
}
PREZENT_ABI_CATCH("prezent_render_get_test_pattern", PREZENT_TEST_PATTERN_NONE)

PrezentStatus prezent_render_get_av_sync_status(
    const PrezentRenderer* renderer,
    PrezentAvSyncStatus* out_status) try {
    if (!renderer || !out_status) return PREZENT_ERR_INVALID_ARG;
    PrezentAvSyncStatus st{};
    const bool active = renderer->is_av_sync_test_active();
    st.active = active ? 1u : 0u;
    st.delay_ms = renderer->core ? prezent_get_audio_output_delay_ms(renderer->core) : 0;
    st.audio_latency_ms = renderer->wasapi_audio.measured_output_latency_ms();
    if (active && renderer->av_sync_epoch_ns > 0) {
        const auto sample = prezent::av::AvSyncClock::sample_visual(
            renderer->av_sync_epoch_ns, prezent::av::AvSyncClock::now_ns());
        st.phase_ms = sample.phase_ms;
        st.flash_active = (sample.flash_strength > 0.5f) ? 1u : 0u;
        st.beat_count = sample.beat_count;
    }
    *out_status = st;
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_av_sync_status", PREZENT_ERR_INTERNAL)

int32_t prezent_render_get_effective_video_delay_ms(const PrezentRenderer* renderer, const char* screen_id) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return 0;
    auto it = renderer->screen_outputs.find(std::string(screen_id));
    if (it == renderer->screen_outputs.end() || !it->second) return 0;
    const PrezentRenderer::ScreenOutputTarget& tgt = *it->second;
    if (tgt.parked || !tgt.swap.swap_chain) return 0;
    return tgt.delay_effective_ms;
}
PREZENT_ABI_CATCH("prezent_render_get_effective_video_delay_ms", 0)

int32_t prezent_render_list_capture_devices(PrezentCaptureDeviceInfo* out_devices, int32_t capacity) try {
    // Windows N / KN without the Media Feature Pack: no Media Foundation, so no capture devices.
    if (!media_foundation_present()) return 0;
    ScopedComInit com;   // any host thread; an STA keeps its apartment
    if (FAILED(MFStartup(MF_VERSION))) return 0;   // reference-counted: balanced below
    std::vector<CaptureDeviceEntry> devices;
    try {
        devices = enumerate_capture_devices();
    } catch (...) {
        MFShutdown();
        throw;
    }
    MFShutdown();
    // An id that does not fit the field could never be opened again: such a device is not listed.
    devices.erase(std::remove_if(devices.begin(), devices.end(),
                                 [](const CaptureDeviceEntry& d) { return d.id.size() >= sizeof(PrezentCaptureDeviceInfo::unique_id); }),
                  devices.end());
    const size_t total = std::min<size_t>(devices.size(), 4096u);
    if (out_devices && capacity > 0) {
        const size_t n = std::min(total, static_cast<size_t>(capacity));
        for (size_t i = 0; i < n; ++i) {
            PrezentCaptureDeviceInfo info{};
            write_cstr(info.unique_id, sizeof(info.unique_id), devices[i].id);
            write_cstr(info.name, sizeof(info.name), devices[i].name);
            info.is_video = devices[i].is_video ? 1u : 0u;
            out_devices[i] = info;
        }
    }
    return static_cast<int32_t>(total);
}
PREZENT_ABI_CATCH("prezent_render_list_capture_devices", 0)

PrezentStatus prezent_render_start_av_sync_measurement(
    PrezentRenderer* renderer, const char* screen_id, const char* camera_unique_id,
    const char* microphone_unique_id, int32_t beats) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return PREZENT_ERR_INVALID_ARG;
    if (!camera_unique_id || camera_unique_id[0] == '\0' || !microphone_unique_id || microphone_unique_id[0] == '\0') {
        return PREZENT_ERR_NOT_FOUND;
    }
    return renderer->start_av_measurement(screen_id, camera_unique_id, microphone_unique_id, beats);
}
PREZENT_ABI_CATCH("prezent_render_start_av_sync_measurement", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_cancel_av_sync_measurement(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->av_measure->cancel();
    renderer->stop_av_measure_capture();
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_cancel_av_sync_measurement", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_get_av_sync_measurement(
    const PrezentRenderer* renderer, PrezentAvSyncMeasurement* out_measurement) try {
    if (!renderer || !out_measurement) return PREZENT_ERR_INVALID_ARG;
    *out_measurement = renderer->av_measure->snapshot(prezent::av::AvSyncClock::now_ns());
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_get_av_sync_measurement", PREZENT_ERR_INTERNAL)

PrezentStatus prezent_render_export_test_pattern_png(
    int32_t pattern,
    uint32_t width,
    uint32_t height,
    const char* label,
    const char* out_png_path) try {
    if (!out_png_path || out_png_path[0] == '\0') return PREZENT_ERR_INVALID_ARG;
    const bool valid = (pattern >= PREZENT_TEST_PATTERN_ALIGNMENT_GRID && pattern <= PREZENT_TEST_PATTERN_SAFE_AREAS) ||
                       (pattern == PREZENT_TEST_PATTERN_AV_SYNC);
    if (!valid) {
        return PREZENT_ERR_INVALID_ARG;
    }
    std::vector<uint8_t> rgba;
    // A file has no live overlay, so the exported A/V sync frame shows the 0 ms reference state.
    if (!prezent::calibration::generate_test_pattern_rgba(pattern, width, height, label, rgba, 0, true)) {
        return PREZENT_ERR_INVALID_ARG;
    }
    if (!prezent::calibration::write_rgba_png(std::string(out_png_path), width, height, rgba.data())) {
        return PREZENT_ERR_IO;
    }
    return PREZENT_OK;
}
PREZENT_ABI_CATCH("prezent_render_export_test_pattern_png", PREZENT_ERR_INTERNAL)

} // extern "C"
