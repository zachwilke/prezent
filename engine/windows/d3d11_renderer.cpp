#include "prezent_render_c.h"
#include "hap_decoder.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <audioclient.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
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

void write_cstr(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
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
        entry.info.supports_hw_video_encode = is_sw ? 0 : 1;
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

struct MonitorRect {
    RECT bounds;
};

BOOL CALLBACK enum_monitors_proc(HMONITOR, HDC, LPRECT rect, LPARAM lparam) {
    auto* list = reinterpret_cast<std::vector<MonitorRect>*>(lparam);
    list->push_back(MonitorRect{*rect});
    return TRUE;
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
    std::error_code ec;
    const uint64_t fsize = std::filesystem::file_size(path, ec);
    if (ec || fsize < 12 || fsize > (256ULL * 1024ULL * 1024ULL)) return false;

    std::ifstream f(path, std::ios::binary);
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

LRESULT CALLBACK audience_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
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

} // namespace

// Zero-Copy GPU Video Surface (supports both NV12 bi-planar DXVA & BGRA8 on NVIDIA/AMD/Intel)
struct D3D11VideoSurface {
    ComPtr<ID3D11Texture2D> gpu_tex;
    ComPtr<ID3D11ShaderResourceView> y_or_bgra_srv;
    ComPtr<ID3D11ShaderResourceView> uv_srv;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint32_t width = 0;
    uint32_t height = 0;
    bool is_nv12 = false;
    bool has_frame = false;

    void reset() {
        uv_srv.Reset();
        y_or_bgra_srv.Reset();
        gpu_tex.Reset();
        format = DXGI_FORMAT_UNKNOWN;
        width = 0;
        height = 0;
        is_nv12 = false;
        has_frame = false;
    }

    bool ensure_allocated(ID3D11Device* device, uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
        if (!device || w == 0 || h == 0) return false;
        if (gpu_tex && width == w && height == h && format == fmt) return true;
        reset();

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = fmt;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(device->CreateTexture2D(&desc, nullptr, &gpu_tex))) return false;

        if (fmt == DXGI_FORMAT_NV12 || fmt == DXGI_FORMAT_P010) {
            const bool is_10bit = (fmt == DXGI_FORMAT_P010);
            D3D11_SHADER_RESOURCE_VIEW_DESC y_desc{};
            y_desc.Format = is_10bit ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
            y_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            y_desc.Texture2D.MipLevels = 1;
            if (FAILED(device->CreateShaderResourceView(gpu_tex.Get(), &y_desc, &y_or_bgra_srv))) {
                reset();
                return false;
            }
            D3D11_SHADER_RESOURCE_VIEW_DESC uv_desc{};
            uv_desc.Format = is_10bit ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
            uv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            uv_desc.Texture2D.MipLevels = 1;
            if (FAILED(device->CreateShaderResourceView(gpu_tex.Get(), &uv_desc, &uv_srv))) {
                reset();
                return false;
            }
            is_nv12 = true;
        } else {
            D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc{};
            srv_desc.Format = fmt;
            srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srv_desc.Texture2D.MipLevels = 1;
            if (FAILED(device->CreateShaderResourceView(gpu_tex.Get(), &srv_desc, &y_or_bgra_srv))) {
                reset();
                return false;
            }
            is_nv12 = false;
        }

        width = w;
        height = h;
        format = fmt;
        return true;
    }

    // Pulls decoded Media Foundation sample straight onto VRAM (zero-copy GPU->GPU when DXVA active!)
    bool update_from_mf_sample(ID3D11Device* device, ID3D11DeviceContext* ctx, IMFSample* sample, uint32_t fallback_w, uint32_t fallback_h, bool prefer_nv12) {
        if (!device || !ctx || !sample) return false;

        ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->GetBufferByIndex(0, &buf)) || !buf) return false;

        // Fast Path: True Zero-Copy DXVA / D3D11 Hardware Surface (NVIDIA NVDEC / AMD VCN / Intel Quick Sync)
        ComPtr<IMFDXGIBuffer> dxgi_buf;
        if (SUCCEEDED(buf.As(&dxgi_buf))) {
            ComPtr<ID3D11Texture2D> src_tex;
            UINT subres = 0;
            if (SUCCEEDED(dxgi_buf->GetResource(IID_PPV_ARGS(&src_tex))) && src_tex &&
                SUCCEEDED(dxgi_buf->GetSubresourceIndex(&subres))) {
                D3D11_TEXTURE2D_DESC src_desc{};
                src_tex->GetDesc(&src_desc);
                const DXGI_FORMAT target_fmt =
                    (src_desc.Format == DXGI_FORMAT_P010) ? DXGI_FORMAT_P010 :
                    (src_desc.Format == DXGI_FORMAT_NV12) ? DXGI_FORMAT_NV12 :
                    DXGI_FORMAT_B8G8R8A8_UNORM;
                if (ensure_allocated(device, src_desc.Width, src_desc.Height, target_fmt)) {
                    ctx->CopySubresourceRegion(gpu_tex.Get(), 0, 0, 0, 0, src_tex.Get(), subres, nullptr);
                    has_frame = true;
                    return true;
                }
            }
        }

        // Fallback Path: Software codec buffer -> single GPU upload (still rendered on D3D11 HLSL shaders)
        ComPtr<IMFMediaBuffer> contig;
        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&contig)) && contig) {
            BYTE* ptr = nullptr;
            DWORD max_len = 0, cur_len = 0;
            if (SUCCEEDED(contig->Lock(&ptr, &max_len, &cur_len)) && ptr) {
                const DXGI_FORMAT fmt = prefer_nv12 ? DXGI_FORMAT_NV12 : DXGI_FORMAT_B8G8R8A8_UNORM;
                const UINT row_pitch = prefer_nv12 ? fallback_w : (fallback_w * 4);
                const size_t min_bytes = prefer_nv12
                    ? (static_cast<size_t>(fallback_w) * fallback_h * 3 / 2)
                    : (static_cast<size_t>(fallback_w) * fallback_h * 4);
                if (cur_len >= min_bytes && ensure_allocated(device, fallback_w, fallback_h, fmt)) {
                    ctx->UpdateSubresource(gpu_tex.Get(), 0, nullptr, ptr, row_pitch, 0);
                    has_frame = true;
                }
                contig->Unlock();
            }
        }
        return has_frame;
    }
};

struct MediaFoundationVideoPlayer {
    ComPtr<IMFDXGIDeviceManager> dxgi_manager;
    ComPtr<IMFSourceReader> reader;
    D3D11VideoSurface surface;
    UINT reset_token = 0;
    uint32_t video_w = 0;
    uint32_t video_h = 0;
    double video_fps = 0.0;
    bool using_nv12 = false;
    bool using_p010 = false;
    bool mf_started = false;
    bool pts_clock_started = false;
    std::chrono::steady_clock::time_point playback_start{};
    LONGLONG first_sample_pts_100ns = 0;
    LONGLONG last_presented_pts_100ns = 0;
    LONGLONG frame_duration_100ns = 166667; // default 60fps
    uint64_t dropped_video_frames = 0;
    std::string active_path;

    bool init(ID3D11Device* device) {
        if (!mf_started) {
            if (FAILED(MFStartup(MF_VERSION))) return false;
            mf_started = true;
        }
        dxgi_manager.Reset();
        if (device && SUCCEEDED(MFCreateDXGIDeviceManager(&reset_token, &dxgi_manager))) {
            dxgi_manager->ResetDevice(device, reset_token);
        }
        return true;
    }

    void stop() {
        reader.Reset();
        surface.reset();
        video_w = 0;
        video_h = 0;
        video_fps = 0.0;
        using_nv12 = false;
        using_p010 = false;
        pts_clock_started = false;
        first_sample_pts_100ns = 0;
        last_presented_pts_100ns = 0;
        active_path.clear();
    }

    bool load_looping_video(const std::string& path, bool prefer_10bit = true, bool hw_decode = true) {
        stop();
        const std::wstring wpath = utf8_to_wide(path.c_str());
        if (wpath.empty()) return false;

        ComPtr<IMFAttributes> attrs;
        if (FAILED(MFCreateAttributes(&attrs, 5))) return false;
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hw_decode ? TRUE : FALSE);
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
        attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
        if (hw_decode && dxgi_manager) {
            attrs->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, dxgi_manager.Get());
        }

        if (FAILED(MFCreateSourceReaderFromURL(wpath.c_str(), attrs.Get(), &reader))) {
            return false;
        }

        // Prefer 10-bit P010 for 10-bit HDR sources when enabled, then hardware NV12, then RGB32
        if (prefer_10bit) {
            ComPtr<IMFMediaType> native_type;
            if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &native_type))) {
                GUID nsub{};
                if (SUCCEEDED(native_type->GetGUID(MF_MT_SUBTYPE, &nsub)) &&
                    (nsub == MFVideoFormat_HEVC || nsub == MFVideoFormat_P010)) {
                    ComPtr<IMFMediaType> p010_type;
                    if (SUCCEEDED(MFCreateMediaType(&p010_type))) {
                        p010_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                        p010_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_P010);
                        if (SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, p010_type.Get()))) {
                            using_p010 = true;
                            using_nv12 = true;
                        }
                    }
                }
            }
        }
        if (!using_nv12) {
            ComPtr<IMFMediaType> nv12_type;
            if (SUCCEEDED(MFCreateMediaType(&nv12_type))) {
                nv12_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                nv12_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
                if (SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, nv12_type.Get()))) {
                    using_nv12 = true;
                }
            }
        }
        if (!using_nv12) {
            ComPtr<IMFMediaType> rgb_type;
            if (SUCCEEDED(MFCreateMediaType(&rgb_type))) {
                rgb_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                rgb_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
                reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, rgb_type.Get());
            }
        }

        ComPtr<IMFMediaType> actual;
        if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &actual))) {
            UINT32 w = 0, h = 0;
            if (SUCCEEDED(MFGetAttributeSize(actual.Get(), MF_MT_FRAME_SIZE, &w, &h))) {
                video_w = w;
                video_h = h;
            }
            UINT32 fps_n = 60, fps_d = 1;
            if (SUCCEEDED(MFGetAttributeRatio(actual.Get(), MF_MT_FRAME_RATE, &fps_n, &fps_d)) && fps_n > 0 && fps_d > 0) {
                video_fps = static_cast<double>(fps_n) / static_cast<double>(fps_d);
                frame_duration_100ns = std::max<LONGLONG>(41666, static_cast<LONGLONG>(10000000.0 / video_fps));
            } else {
                video_fps = 60.0;
                frame_duration_100ns = 166667;
            }
            GUID sub{};
            if (SUCCEEDED(actual->GetGUID(MF_MT_SUBTYPE, &sub))) {
                using_p010 = (sub == MFVideoFormat_P010);
                using_nv12 = (sub == MFVideoFormat_NV12 || using_p010);
            }
        }
        active_path = path;
        return video_w > 0 && video_h > 0;
    }

    // Wall-clock PTS-synced video reader: plays 24/30/60/120fps videos at exact 1.0x speed
    // even when the display & GPU transitions run at 120 Hz, 144 Hz, or 240 Hz!
    bool read_next_frame(ID3D11Device* device, ID3D11DeviceContext* ctx) {
        if (!reader || video_w == 0 || video_h == 0) return false;

        const auto now = std::chrono::steady_clock::now();
        if (pts_clock_started && surface.has_frame) {
            const LONGLONG elapsed_100ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(now - playback_start).count() / 100;
            const LONGLONG next_due_pts = (last_presented_pts_100ns - first_sample_pts_100ns) + frame_duration_100ns;
            if (elapsed_100ns + (frame_duration_100ns / 8) < next_due_pts) {
                // Display is refreshing faster than the video cadence (e.g. 144Hz/240Hz display, 60fps video) — hold crisp frame!
                return true;
            }
        }

        for (int tries = 0; tries < 4; ++tries) {
            DWORD flags = 0;
            LONGLONG ts = 0;
            ComPtr<IMFSample> sample;
            HRESULT hr = reader->ReadSample(
                static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                0, nullptr, &flags, &ts, &sample);

            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                PROPVARIANT zero{};
                zero.vt = VT_I8;
                zero.hVal.QuadPart = 0;
                reader->SetCurrentPosition(GUID_NULL, zero);
                PropVariantClear(&zero);
                pts_clock_started = false;
                return surface.has_frame;
            }
            if (!sample) return surface.has_frame;

            if (!pts_clock_started) {
                pts_clock_started = true;
                playback_start = now;
                first_sample_pts_100ns = ts;
            }

            const LONGLONG elapsed_100ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(now - playback_start).count() / 100;
            const LONGLONG sample_rel_100ns = ts - first_sample_pts_100ns;

            // Catch up cleanly if we fell behind by >2 frames during a system spike
            if (tries < 3 && sample_rel_100ns + (frame_duration_100ns * 2) < elapsed_100ns) {
                ++dropped_video_frames;
                continue;
            }

            last_presented_pts_100ns = ts;
            return surface.update_from_mf_sample(device, ctx, sample.Get(), video_w, video_h, using_nv12);
        }
        return surface.has_frame;
    }

    ~MediaFoundationVideoPlayer() {
        stop();
        dxgi_manager.Reset();
        if (mf_started) MFShutdown();
    }
};

struct MediaFoundationCameraInput {
    ComPtr<IMFMediaSource> source;
    ComPtr<IMFSourceReader> reader;
    D3D11VideoSurface surface;
    uint32_t cam_w = 0;
    uint32_t cam_h = 0;
    bool using_nv12 = false;
    bool active = false;

    bool start(IMFDXGIDeviceManager* dxgi_manager) {
        if (active) return true;
        ComPtr<IMFAttributes> attrs;
        if (FAILED(MFCreateAttributes(&attrs, 1))) return false;
        if (FAILED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))) {
            return false;
        }

        IMFActivate** devices = nullptr;
        UINT32 count = 0;
        if (FAILED(MFEnumDeviceSources(attrs.Get(), &devices, &count)) || count == 0) {
            return false;
        }

        HRESULT hr = devices[0]->ActivateObject(IID_PPV_ARGS(&source));
        for (UINT32 i = 0; i < count; ++i) devices[i]->Release();
        CoTaskMemFree(devices);
        if (FAILED(hr) || !source) return false;

        ComPtr<IMFAttributes> reader_attrs;
        if (SUCCEEDED(MFCreateAttributes(&reader_attrs, 3))) {
            reader_attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
            reader_attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
            if (dxgi_manager) {
                reader_attrs->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, dxgi_manager);
            }
        }
        if (FAILED(MFCreateSourceReaderFromMediaSource(source.Get(), reader_attrs.Get(), &reader))) {
            stop();
            return false;
        }

        ComPtr<IMFMediaType> nv12_type;
        if (SUCCEEDED(MFCreateMediaType(&nv12_type))) {
            nv12_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            nv12_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            if (SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, nv12_type.Get()))) {
                using_nv12 = true;
            }
        }
        if (!using_nv12) {
            ComPtr<IMFMediaType> out_type;
            if (SUCCEEDED(MFCreateMediaType(&out_type))) {
                out_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                out_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
                reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, out_type.Get());
            }
        }

        ComPtr<IMFMediaType> actual;
        if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &actual))) {
            UINT32 w = 0, h = 0;
            if (SUCCEEDED(MFGetAttributeSize(actual.Get(), MF_MT_FRAME_SIZE, &w, &h))) {
                cam_w = w;
                cam_h = h;
            }
            GUID sub{};
            if (SUCCEEDED(actual->GetGUID(MF_MT_SUBTYPE, &sub))) {
                using_nv12 = (sub == MFVideoFormat_NV12);
            }
        }
        active = (cam_w > 0 && cam_h > 0);
        if (!active) stop();
        return active;
    }

    void stop() {
        reader.Reset();
        if (source) {
            source->Shutdown();
            source.Reset();
        }
        surface.reset();
        cam_w = 0;
        cam_h = 0;
        using_nv12 = false;
        active = false;
    }

    void read_frame(ID3D11Device* device, ID3D11DeviceContext* ctx) {
        if (!active || !reader) return;
        DWORD flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &ts, &sample)) || !sample) {
            return;
        }
        surface.update_from_mf_sample(device, ctx, sample.Get(), cam_w, cam_h, using_nv12);
    }

    ~MediaFoundationCameraInput() { stop(); }
};

struct WasapiAudioController {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> audio_client;
    ComPtr<IMFSourceReader> audio_reader;
    std::string active_path;
    int32_t active_channel_start = 1;
    bool initialized = false;

    void init_wasapi() {
        if (initialized) return;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) return;
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) return;
        if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void**>(audio_client.GetAddressOf())))) {
            initialized = true;
        }
    }

    void sync(const std::string& path, int32_t channel_start) {
        if (path == active_path && channel_start == active_channel_start) return;
        stop();
        active_channel_start = channel_start;
        if (path.empty()) return;

        init_wasapi();
        const std::wstring wpath = utf8_to_wide(path.c_str());
        if (wpath.empty()) return;
        if (SUCCEEDED(MFCreateSourceReaderFromURL(wpath.c_str(), nullptr, &audio_reader))) {
            ComPtr<IMFMediaType> pcm_type;
            if (SUCCEEDED(MFCreateMediaType(&pcm_type))) {
                pcm_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                pcm_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
                audio_reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, pcm_type.Get());
            }
            active_path = path;
        }
    }

    void stop() {
        audio_reader.Reset();
        active_path.clear();
    }

    ~WasapiAudioController() {
        stop();
        audio_client.Reset();
        device.Reset();
        enumerator.Reset();
    }
};

struct OutputSwapChain {
    HWND hwnd = nullptr;
    bool owns_hwnd = false;
    ComPtr<IDXGISwapChain1> swap_chain;
    ComPtr<ID3D11Texture2D> back_buffer;
    ComPtr<ID3D11RenderTargetView> rtv;
    uint32_t width = 1280;
    uint32_t height = 720;

    void release_gpu_resources() {
        rtv.Reset();
        back_buffer.Reset();
        swap_chain.Reset();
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
    std::string backend_name_cache = "Direct3D 11 + Media Foundation + WASAPI";

    // Zero-copy Spout2 / DXGI Shared Output Texture & Media GPU Textures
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
    struct MediaLoadJob {
        uint64_t gen = 0;
        std::string path;
        bool is_hap = false;
        ComPtr<ID3D11Device> dev;
    };
    std::thread media_worker;
    std::mutex media_job_mutex;
    std::condition_variable media_job_cv;
    bool media_worker_stop = false;
    bool has_media_job = false;
    MediaLoadJob next_media_job{};
    std::atomic<uint64_t> media_load_gen{0};
    std::atomic<bool> media_load_in_flight{false};
    std::mutex pending_still_mutex;
    bool has_pending_still = false;
    uint64_t pending_still_gen = 0;
    std::string pending_still_path;
    int64_t pending_still_mtime_ns = 0;
    bool pending_still_is_hap = false;
    LoadedD3D11Still pending_still{};

    static int64_t file_mtime_ns(const std::string& path) {
        std::error_code ec;
        const auto ft = std::filesystem::last_write_time(path, ec);
        if (ec) return 0;
        return static_cast<int64_t>(ft.time_since_epoch().count());
    }

    void ensure_media_worker_started() {
        if (media_worker.joinable()) return;
        media_worker_stop = false;
        media_worker = std::thread([this]() {
            const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            for (;;) {
                MediaLoadJob job{};
                {
                    std::unique_lock<std::mutex> lk(media_job_mutex);
                    media_job_cv.wait(lk, [this]() { return media_worker_stop || has_media_job; });
                    if (media_worker_stop) break;
                    job = std::move(next_media_job);
                    has_media_job = false;
                }
                if (media_load_gen.load(std::memory_order_acquire) != job.gen || !job.dev) continue;
                const int64_t mt = file_mtime_ns(job.path);
                LoadedD3D11Still loaded{};
                const bool ok = job.is_hap
                    ? load_hap_file_to_d3d11(job.dev.Get(), job.path, loaded)
                    : load_still_image_to_d3d11(job.dev.Get(), job.path, loaded);
                std::lock_guard<std::mutex> lk(pending_still_mutex);
                if (media_load_gen.load(std::memory_order_acquire) == job.gen) {
                    pending_still = ok ? std::move(loaded) : LoadedD3D11Still{};
                    pending_still_path = std::move(job.path);
                    pending_still_mtime_ns = mt;
                    pending_still_gen = job.gen;
                    pending_still_is_hap = job.is_hap;
                    has_pending_still = true;
                }
            }
            if (SUCCEEDED(co_hr)) CoUninitialize();
        });
    }

    void stop_media_worker() {
        media_load_gen.fetch_add(1, std::memory_order_acq_rel);
        media_load_in_flight.store(false, std::memory_order_release);
        if (media_worker.joinable()) {
            {
                std::lock_guard<std::mutex> lk(media_job_mutex);
                media_worker_stop = true;
                has_media_job = false;
            }
            media_job_cv.notify_all();
            media_worker.join();
        }
        std::lock_guard<std::mutex> lk(pending_still_mutex);
        has_pending_still = false;
        pending_still = LoadedD3D11Still{};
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
        stop_media_worker();
        still_cache_clear();
    }

    // Smooth GPU Crossfade Slide Textures (uploaded once per slide change)
    ComPtr<ID3D11Texture2D> prev_slide_tex;
    ComPtr<ID3D11ShaderResourceView> prev_slide_srv;
    ComPtr<ID3D11Texture2D> slide_tex;
    ComPtr<ID3D11ShaderResourceView> slide_srv;
    std::chrono::steady_clock::time_point transition_start{};
    float transition_duration_sec = 0.35f;

    MediaFoundationVideoPlayer video_player;
    MediaFoundationCameraInput camera_input;
    WasapiAudioController audio_controller;
    OutputSwapChain preview;
    OutputSwapChain audience;

    uint64_t cached_media_revision = 0;
    uint64_t cached_revision = 0;
    uint64_t ndi_pushed_revision = 0;
    std::vector<uint8_t> ndi_stream_rgba;
    std::vector<uint8_t> cached_slide_rgba;
    PrezentScreenWarpConfig cached_warp{};
    ComPtr<IMFSinkWriter> sink_writer;
    DWORD sink_stream_idx = 0;
    std::string active_recording_path;
    LONGLONG recorded_pts_100ns = 0;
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

    static double detect_windows_refresh_hz() {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 24 && dm.dmDisplayFrequency <= 480) {
            return static_cast<double>(dm.dmDisplayFrequency);
        }
        return 60.0;
    }

    void record_frame_presented() {
        const auto now = std::chrono::steady_clock::now();
        if (total_frames > 0) {
            const double dt = std::chrono::duration<double>(now - last_frame_time).count();
            const double target_hz = video_config.target_refresh_hz > 0
                ? static_cast<double>(video_config.target_refresh_hz)
                : display_refresh_hz;
            const double budget = 1.0 / std::max(24.0, target_hz);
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

    bool compile_hlsl_pipelines() {
        // Persistent on-disk DXBC bytecode cache (%LocalAppData%\Prezent\shader_cache\) skips D3DCompile on repeat launches!
        std::wstring cache_dir;
        if (const wchar_t* local_app = _wgetenv(L"LOCALAPPDATA"); local_app && local_app[0]) {
            cache_dir = std::wstring(local_app) + L"\\Prezent\\shader_cache";
            CreateDirectoryW((std::wstring(local_app) + L"\\Prezent").c_str(), nullptr);
            CreateDirectoryW(cache_dir.c_str(), nullptr);
        }

        auto compile_or_load = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& blob) -> bool {
            std::wstring cache_file;
            if (!cache_dir.empty()) {
                cache_file = cache_dir + L"\\v2_" + utf8_to_wide(entry) + L".dxbc";
                std::ifstream in(cache_file, std::ios::binary | std::ios::ate);
                if (in) {
                    const std::streamsize sz = in.tellg();
                    if (sz > 16 && sz < 1024 * 1024) {
                        in.seekg(0, std::ios::beg);
                        if (SUCCEEDED(D3DCreateBlob(static_cast<SIZE_T>(sz), &blob)) && blob) {
                            if (in.read(static_cast<char*>(blob->GetBufferPointer()), sz)) {
                                return true;
                            }
                            blob.Reset();
                        }
                    }
                }
            }
            ComPtr<ID3DBlob> err;
            HRESULT hr = D3DCompile(
                kEmbeddedHlslShader,
                std::strlen(kEmbeddedHlslShader),
                "prezent_compositor.hlsl",
                nullptr, nullptr,
                entry, target,
                D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0,
                &blob, &err);
            if (FAILED(hr) || !blob) return false;
            if (!cache_file.empty()) {
                std::ofstream out(cache_file, std::ios::binary);
                if (out) {
                    out.write(static_cast<const char*>(blob->GetBufferPointer()),
                              static_cast<std::streamsize>(blob->GetBufferSize()));
                }
            }
            return true;
        };

        ComPtr<ID3DBlob> vs_blob, bg_blob, blit_blob, nv12_blob;
        if (!compile_or_load("prezent_fullscreen_vs", "vs_5_0", vs_blob)) return false;
        if (!compile_or_load("prezent_backdrop_fs",   "ps_5_0", bg_blob)) return false;
        if (!compile_or_load("prezent_layer_blit_fs", "ps_5_0", blit_blob)) return false;
        if (!compile_or_load("prezent_nv12_blit_fs",  "ps_5_0", nv12_blob)) return false;

        if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &fullscreen_vs))) return false;
        if (FAILED(device->CreatePixelShader(bg_blob->GetBufferPointer(), bg_blob->GetBufferSize(), nullptr, &backdrop_ps))) return false;
        if (FAILED(device->CreatePixelShader(blit_blob->GetBufferPointer(), blit_blob->GetBufferSize(), nullptr, &blit_ps))) return false;
        if (FAILED(device->CreatePixelShader(nv12_blob->GetBufferPointer(), nv12_blob->GetBufferSize(), nullptr, &nv12_ps))) return false;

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

    bool init_d3d11(int32_t requested_adapter_index = -1) {
        cached_warp.tr_x = 1.0f; cached_warp.br_x = 1.0f; cached_warp.br_y = 1.0f; cached_warp.bl_y = 1.0f;
        cached_warp.blend_gamma = 2.2f; cached_warp.led_crop_w = 1.0f; cached_warp.led_crop_h = 1.0f;

        // Release previous GPU objects if switching adapters or recovering from TDR
        stop_media_worker();
        still_cache_clear();
        preview.release_gpu_resources();
        audience.release_gpu_resources();
        video_player.stop();
        camera_input.stop();
        hap_srv.Reset(); hap_gpu_texture.Reset(); hap_is_ycocg = false;
        still_bg_srv.Reset(); still_bg_texture.Reset(); still_bg_w = 0; still_bg_h = 0; still_bg_subsampled = false;
        prev_slide_srv.Reset(); prev_slide_tex.Reset();
        slide_srv.Reset(); slide_tex.Reset();
        spout_shared_texture.Reset(); spout_shared_handle = nullptr;
        fullscreen_vs.Reset(); backdrop_ps.Reset(); blit_ps.Reset(); nv12_ps.Reset();
        uniform_cb.Reset(); linear_sampler.Reset(); premul_blend.Reset(); opaque_blend.Reset(); no_cull_rs.Reset();
        context.Reset(); device.Reset(); dxgi_factory.Reset();

        ComPtr<IDXGIFactory1> factory1;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory1)))) return false;
        factory1.As(&dxgi_factory);

        // Check variable refresh / low-latency tearing capability (DXGI 1.5+)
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
        ComPtr<ID3D11Multithread> mt;
        if (SUCCEEDED(device.As(&mt))) {
            mt->SetMultithreadProtected(TRUE);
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
                adapters[i].info.supports_hw_video_decode = (adapters[i].info.is_hardware_accelerated && has_dxva_video) ? 1 : 0;
                adapters[i].info.supports_hw_video_encode = (adapters[i].info.is_hardware_accelerated && has_dxva_video) ? 1 : 0;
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
        // Defer Media Foundation MFStartup & 8.3 MB Spout2 shared texture allocation until video/camera/audience starts!
        display_refresh_hz = detect_windows_refresh_hz();

        // Re-bind any existing HWNDs cleanly (supports live GPU switching & TDR device recovery!)
        if (preview.hwnd) {
            bind_swap_chain(preview, preview.hwnd, preview.width, preview.height, preview.owns_hwnd);
        }
        if (audience.hwnd) {
            bind_swap_chain(audience, audience.hwnd, audience.width, audience.height, audience.owns_hwnd);
        }
        cached_revision = 0;
        cached_media_revision = 0;
        return true;
    }

    bool bind_swap_chain(OutputSwapChain& target, HWND hwnd, uint32_t w, uint32_t h, bool owns_hwnd) {
        const bool same_hwnd = (target.hwnd == hwnd);
        if (!same_hwnd) {
            target.reset();
        } else {
            target.release_gpu_resources();
        }
        if (!hwnd || w == 0 || h == 0 || !dxgi_factory || !device) return false;

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = w;
        desc.Height = h;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 3; // Triple-buffered Flip-Model for tear-free 60/120Hz presentation
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        desc.Flags = tearing_supported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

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

        ComPtr<ID3D11Texture2D> bb;
        if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) return false;
        ComPtr<ID3D11RenderTargetView> rtv;
        if (FAILED(device->CreateRenderTargetView(bb.Get(), nullptr, &rtv))) return false;

        target.hwnd = hwnd;
        target.owns_hwnd = owns_hwnd;
        target.swap_chain = sc;
        target.back_buffer = bb;
        target.rtv = rtv;
        target.width = w;
        target.height = h;
        return true;
    }

    void consume_pending_async_media() {
        LoadedD3D11Still ready{};
        std::string ready_path;
        int64_t ready_mtime = 0;
        bool ready_is_hap = false;
        bool apply = false;
        const uint64_t cur_gen = media_load_gen.load(std::memory_order_acquire);
        {
            std::lock_guard<std::mutex> lk(pending_still_mutex);
            if (has_pending_still) {
                if (pending_still_gen == cur_gen) {
                    ready = std::move(pending_still);
                    ready_path = std::move(pending_still_path);
                    ready_mtime = pending_still_mtime_ns;
                    ready_is_hap = pending_still_is_hap;
                    apply = true;
                }
                pending_still = LoadedD3D11Still{};
                has_pending_still = false;
            }
        }
        if (apply) {
            if (ready_is_hap) {
                hap_gpu_texture = ready.tex;
                hap_srv = ready.srv;
                hap_is_ycocg = ready.is_ycocg;
            } else {
                still_bg_texture = ready.tex;
                still_bg_srv = ready.srv;
            }
            still_bg_w = ready.width;
            still_bg_h = ready.height;
            still_bg_subsampled = ready.subsampled;
            if (ready.srv) {
                still_cache_insert(ready_path, ready_mtime, ready);
            }
            media_load_in_flight.store(false, std::memory_order_release);
        }
    }

    void sync_media_and_slide(const PrezentRenderSnapshot& snap) {
        consume_pending_async_media();
        if (snap.media_revision != cached_media_revision) {
            cached_media_revision = snap.media_revision;
            const uint64_t gen = media_load_gen.fetch_add(1, std::memory_order_acq_rel) + 1;
            media_load_in_flight.store(false, std::memory_order_release);

            const std::string path(snap.active_media_path);
            video_player.stop();
            hap_srv.Reset(); hap_gpu_texture.Reset(); hap_is_ycocg = false;
            still_bg_srv.Reset(); still_bg_texture.Reset();
            still_bg_w = 0; still_bg_h = 0; still_bg_subsampled = false;

            const bool is_hap = !path.empty() && has_ext(path, {".hap"});
            const bool is_video = !path.empty() && has_ext(path, {".mp4", ".mov", ".m4v", ".wmv", ".mkv", ".avi", ".ts", ".mxf"});
            const bool is_image = !path.empty() && has_ext(path, {".png", ".jpg", ".jpeg", ".bmp", ".webp", ".tif", ".tiff", ".gif", ".heic", ".heif"});

            if (is_hap || is_image) {
                LoadedD3D11Still hit{};
                if (still_cache_lookup(path, hit)) {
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
                    ensure_media_worker_started();
                    media_load_in_flight.store(true, std::memory_order_release);
                    {
                        std::lock_guard<std::mutex> lk(media_job_mutex);
                        next_media_job = MediaLoadJob{gen, path, is_hap, device};
                        has_media_job = true;
                    }
                    media_job_cv.notify_one();
                }
            } else if (is_video) {
                if (!video_player.mf_started) video_player.init(device.Get());
                video_player.load_looping_video(path, video_config.high_quality_10bit != 0, video_config.hw_video_decode != 0);
            }
        }

        if (snap.frame_revision != cached_revision) {
            cached_revision = snap.frame_revision;
            ComPtr<ID3D11Texture2D> previous_tex = slide_tex;
            ComPtr<ID3D11ShaderResourceView> previous_srv = slide_srv;
            slide_tex.Reset();
            slide_srv.Reset();
            cached_slide_rgba.clear();
            if (snap.transition_duration_ms == 0 || !previous_srv) {
                prev_slide_tex.Reset();
                prev_slide_srv.Reset();
                transition_duration_sec = 0.0f;
            } else {
                prev_slide_tex = previous_tex;
                prev_slide_srv = previous_srv;
                transition_duration_sec = static_cast<float>(snap.transition_duration_ms) / 1000.0f;
                transition_start = std::chrono::steady_clock::now();
            }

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
                            cached_slide_rgba.data(), cached_slide_rgba.size()) == PREZENT_OK) {
                        upload_rgba_texture(device.Get(), cached_slide_rgba.data(), slide_w, slide_h, slide_tex, slide_srv);
                    } else {
                        cached_slide_rgba.clear();
                    }
                }
            }
        }
    }

    void sync_broadcast_and_audio(const PrezentRenderSnapshot& snap) {
        PrezentBroadcastStatus bstatus{};
        if (prezent_get_broadcast_status(core, &bstatus) != PREZENT_OK) return;

        audio_controller.sync(bstatus.active_audio_track_path, bstatus.active_audio_channel_start);

        if (bstatus.live_video_input_enabled && !camera_input.active) {
            if (!video_player.mf_started) video_player.init(device.Get());
            camera_input.start(video_player.dxgi_manager.Get());
        } else if (!bstatus.live_video_input_enabled && camera_input.active) {
            camera_input.stop();
        }
        if (camera_input.active) {
            camera_input.read_frame(device.Get(), context.Get());
        }

        PrezentDeckLinkConfig dl_cfg{};
        const bool dl_active = (prezent_decklink_get_config(core, &dl_cfg) == PREZENT_OK && dl_cfg.enabled != 0);
        if ((bstatus.ndi_sender_active || dl_active) && ndi_pushed_revision != snap.frame_revision) {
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
        PrezentProductionStatus prod{};
        if (prezent_get_production_status(core, &prod) == PREZENT_OK) {
            if (prod.is_recording && active_recording_path != prod.recording_path) {
                if (sink_writer) { sink_writer->Finalize(); sink_writer.Reset(); }
                const std::wstring wpath = utf8_to_wide(prod.recording_path);
                ComPtr<IMFAttributes> sw_attrs;
                if (SUCCEEDED(MFCreateAttributes(&sw_attrs, 3))) {
                    // Enables hardware NVENC (NVIDIA) / AMF (AMD) / Quick Sync (Intel) H.264/HEVC encoding!
                    sw_attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
                    if (video_player.dxgi_manager) {
                        sw_attrs->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, video_player.dxgi_manager.Get());
                    }
                }
                if (!wpath.empty() && SUCCEEDED(MFCreateSinkWriterFromURL(wpath.c_str(), nullptr, sw_attrs.Get(), &sink_writer))) {
                    ComPtr<IMFMediaType> out_mt;
                    if (SUCCEEDED(MFCreateMediaType(&out_mt))) {
                        out_mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                        out_mt->SetGUID(MF_MT_SUBTYPE, prod.use_hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264);
                        out_mt->SetUINT32(MF_MT_AVG_BITRATE, prod.video_bitrate_kbps * 1000);
                        out_mt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
                        MFSetAttributeSize(out_mt.Get(), MF_MT_FRAME_SIZE, 1280, 720);
                        MFSetAttributeRatio(out_mt.Get(), MF_MT_FRAME_RATE, 30, 1);
                        if (SUCCEEDED(sink_writer->AddStream(out_mt.Get(), &sink_stream_idx))) {
                            sink_writer->BeginWriting();
                            active_recording_path = prod.recording_path;
                            recorded_pts_100ns = 0;
                        } else {
                            sink_writer.Reset();
                        }
                    }
                }
            } else if (!prod.is_recording && sink_writer) {
                sink_writer->Finalize();
                sink_writer.Reset();
                active_recording_path.clear();
            }
        }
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

        const UINT sync_interval = video_config.vsync_enabled ? 1u : 0u;
        const UINT present_flags = (!video_config.vsync_enabled && tearing_supported) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
        HRESULT hr = target.swap_chain->Present(sync_interval, present_flags);
        // Automatic Sunday-morning TDR recovery if NVIDIA/AMD/Intel GPU driver resets mid-service!
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            init_d3d11(active_adapter_index);
        }
    }
};

extern "C" {

PrezentRenderer* prezent_render_create(PrezentEngine* core) {
    if (!core) return nullptr;
    auto renderer = std::make_unique<PrezentRenderer>();
    renderer->core = core;
    if (!renderer->init_d3d11(-1)) return nullptr;
    return renderer.release();
}

void prezent_render_destroy(PrezentRenderer* renderer) {
    if (!renderer) return;
    if (renderer->sink_writer) {
        renderer->sink_writer->Finalize();
        renderer->sink_writer.Reset();
    }
    renderer->audience.reset();
    renderer->preview.reset();
    delete renderer;
}

const char* prezent_render_backend_name(const PrezentRenderer* renderer) {
    if (!renderer) return "Direct3D 11 + Media Foundation + WASAPI (Win32)";
    return renderer->backend_name_cache.c_str();
}

int32_t prezent_render_list_gpu_adapters(
    const PrezentRenderer* renderer,
    PrezentGpuAdapterInfo* out_adapters,
    int32_t max_adapters) {
    if (!renderer || !out_adapters || max_adapters <= 0) return 0;
    const int32_t n = std::min(static_cast<int32_t>(renderer->adapters.size()), max_adapters);
    for (int32_t i = 0; i < n; ++i) {
        out_adapters[i] = renderer->adapters[static_cast<size_t>(i)].info;
    }
    return n;
}

PrezentStatus prezent_render_get_active_gpu_info(
    const PrezentRenderer* renderer,
    PrezentGpuAdapterInfo* out_info) {
    if (!renderer || !out_info) return PREZENT_ERR_INVALID_ARG;
    *out_info = renderer->active_gpu;
    return PREZENT_OK;
}

PrezentStatus prezent_render_select_gpu_adapter(
    PrezentRenderer* renderer,
    int32_t adapter_index) {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    if (adapter_index < 0 || static_cast<size_t>(adapter_index) >= renderer->adapters.size()) {
        return PREZENT_ERR_INVALID_ARG;
    }
    return renderer->init_d3d11(adapter_index) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_render_attach_preview_surface(
    PrezentRenderer* renderer,
    void* native_surface_handle,
    uint32_t width,
    uint32_t height) {
    if (!renderer || !native_surface_handle) return PREZENT_ERR_INVALID_ARG;
    HWND hwnd = reinterpret_cast<HWND>(native_surface_handle);
    return renderer->bind_swap_chain(renderer->preview, hwnd, width, height, false)
        ? PREZENT_OK
        : PREZENT_ERR_IO;
}

PrezentStatus prezent_render_open_audience_output(
    PrezentRenderer* renderer,
    int32_t display_index) {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    if (!ensure_window_class_registered()) return PREZENT_ERR_IO;

    std::vector<MonitorRect> monitors;
    EnumDisplayMonitors(nullptr, nullptr, enum_monitors_proc, reinterpret_cast<LPARAM>(&monitors));
    if (monitors.empty()) return PREZENT_ERR_NOT_FOUND;

    const size_t idx = (display_index >= 0 && static_cast<size_t>(display_index) < monitors.size())
        ? static_cast<size_t>(display_index)
        : (monitors.size() > 1 ? 1 : 0);

    const RECT r = monitors[idx].bounds;
    const uint32_t w = static_cast<uint32_t>(r.right - r.left);
    const uint32_t h = static_cast<uint32_t>(r.bottom - r.top);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kAudienceWindowClass,
        L"Prezent Audience Output",
        WS_POPUP | WS_VISIBLE,
        r.left, r.top, static_cast<int>(w), static_cast<int>(h),
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd) return PREZENT_ERR_IO;

    if (!renderer->bind_swap_chain(renderer->audience, hwnd, w, h, true)) {
        DestroyWindow(hwnd);
        return PREZENT_ERR_IO;
    }
    return prezent_render_present_frame(renderer);
}

PrezentStatus prezent_render_close_audience_output(PrezentRenderer* renderer) {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->audience.reset();
    return PREZENT_OK;
}

PrezentStatus prezent_render_set_video_config(
    PrezentRenderer* renderer,
    const PrezentVideoPlaybackConfig* config) {
    if (!renderer || !config) return PREZENT_ERR_INVALID_ARG;
    PrezentVideoPlaybackConfig clean = *config;
    if (clean.target_refresh_hz > 0) {
        clean.target_refresh_hz = std::clamp<uint32_t>(clean.target_refresh_hz, 24, 240);
    }
    renderer->video_config = clean;
    renderer->display_refresh_hz = PrezentRenderer::detect_windows_refresh_hz();
    return PREZENT_OK;
}

PrezentStatus prezent_render_get_video_config(
    const PrezentRenderer* renderer,
    PrezentVideoPlaybackConfig* out_config) {
    if (!renderer || !out_config) return PREZENT_ERR_INVALID_ARG;
    *out_config = renderer->video_config;
    return PREZENT_OK;
}

PrezentStatus prezent_render_get_playback_telemetry(
    const PrezentRenderer* renderer,
    PrezentPlaybackTelemetry* out_telemetry) {
    if (!renderer || !out_telemetry) return PREZENT_ERR_INVALID_ARG;
    PrezentPlaybackTelemetry t{};
    t.display_refresh_hz = renderer->display_refresh_hz;
    t.target_refresh_hz = renderer->video_config.target_refresh_hz > 0
        ? static_cast<double>(renderer->video_config.target_refresh_hz)
        : renderer->display_refresh_hz;
    t.measured_fps = renderer->measured_fps;
    t.video_fps = renderer->video_player.video_fps;
    t.video_width = renderer->video_player.video_width > 0 ? renderer->video_player.video_width : renderer->still_bg_w;
    t.video_height = renderer->video_player.video_height > 0 ? renderer->video_player.video_height : renderer->still_bg_h;
    t.total_frames = renderer->total_frames;
    t.dropped_frames = renderer->dropped_frames + renderer->video_player.dropped_video_frames;
    t.vsync_locked = renderer->video_config.vsync_enabled ? 1 : 0;
    t.is_10bit_pipeline = (renderer->video_config.high_quality_10bit && renderer->video_player.using_p010) ? 1 : 0;
    t.hw_decode_active = (renderer->video_config.hw_video_decode && renderer->active_gpu.supports_hw_video_decode) ? 1 : 0;
    const char* pix = "BGRA8";
    if (renderer->hap_srv && renderer->hap_is_ycocg) {
        pix = "HAP Q GPU";
    } else if (renderer->still_bg_srv && renderer->still_bg_subsampled) {
        pix = "BGRA8 Subsampled GPU";
    } else if (renderer->video_player.using_p010) {
        pix = "P010 10-bit HDR";
    } else if (!renderer->video_player.active_path.empty() && renderer->video_player.using_nv12) {
        pix = "NV12 Zero-Copy";
    }
    write_cstr(t.pixel_format, sizeof(t.pixel_format), pix);
    write_cstr(t.pacer_mode, sizeof(t.pacer_mode),
               renderer->video_config.vsync_enabled ? "DXGI Flip-Discard VSync" : "DXGI Flip-Discard VRR/Tearing");
    *out_telemetry = t;
    return PREZENT_OK;
}

bool prezent_render_needs_continuous_present(const PrezentRenderer* renderer) {
    if (!renderer) return false;
    if (renderer->media_load_in_flight.load(std::memory_order_acquire)) return true;
    if (!renderer->video_player.active_path.empty()) return true;
    if (renderer->camera_input.active) return true;
    if (renderer->prev_slide_srv != nullptr) return true;
    if (renderer->sink_writer != nullptr) return true;
    return false;
}

PrezentStatus prezent_render_present_frame(PrezentRenderer* renderer) {
    if (!renderer || !renderer->core) return PREZENT_ERR_INVALID_ARG;
    PrezentRenderSnapshot snap{};
    if (prezent_get_render_snapshot(renderer->core, &snap) != PREZENT_OK) {
        return PREZENT_ERR_INVALID_ARG;
    }
    renderer->sync_media_and_slide(snap);
    renderer->sync_broadcast_and_audio(snap);
    renderer->video_player.read_next_frame(renderer->device.Get(), renderer->context.Get());

    float alpha_t = 1.0f;
    if (renderer->prev_slide_srv && renderer->transition_duration_sec > 0.001f) {
        const float elapsed = std::chrono::duration<float>(
            std::chrono::steady_clock::now() - renderer->transition_start).count();
        const float lin = std::clamp(elapsed / renderer->transition_duration_sec, 0.0f, 1.0f);
        alpha_t = lin * lin * (3.0f - 2.0f * lin);
        if (lin >= 1.0f) {
            renderer->prev_slide_srv.Reset();
            renderer->prev_slide_tex.Reset();
            alpha_t = 1.0f;
        }
    } else {
        renderer->prev_slide_srv.Reset();
        renderer->prev_slide_tex.Reset();
    }

    renderer->render_target(renderer->preview, snap, alpha_t, !renderer->audience.swap_chain);
    renderer->render_target(renderer->audience, snap, alpha_t, true);
    renderer->record_frame_presented();
    return PREZENT_OK;
}

} // extern "C"
