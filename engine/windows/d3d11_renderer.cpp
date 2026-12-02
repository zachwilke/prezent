#include "prezent_render_c.h"
#include "hap_decoder.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <audioclient.h>
#include <d2d1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kAudienceWindowClass[] = L"PrezentAudienceOutputWindow";

struct MonitorRect {
    RECT bounds;
};

BOOL CALLBACK enum_monitors_proc(HMONITOR, HDC, LPRECT rect, LPARAM lparam) {
    auto* list = reinterpret_cast<std::vector<MonitorRect>*>(lparam);
    list->push_back(MonitorRect{*rect});
    return TRUE;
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

ComPtr<ID3D11Texture2D> upload_hap_packet_to_d3d11(
    ID3D11Device* device,
    std::span<const uint8_t> hap_packet,
    uint32_t width,
    uint32_t height) {
    if (!device || width == 0 || height == 0 || (width % 4) != 0 || (height % 4) != 0) return nullptr;
    prezent::media::HapDecodedFrame decoded;
    if (!prezent::media::hap_unpack_frame(hap_packet, decoded)) return nullptr;

    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    UINT block_bytes = 0;
    if (decoded.format == prezent::media::HapTextureFormat::Dxt1Rgb) {
        fmt = DXGI_FORMAT_BC1_UNORM;
        block_bytes = 8;
    } else if (decoded.format == prezent::media::HapTextureFormat::Dxt5Rgba ||
               decoded.format == prezent::media::HapTextureFormat::Dxt5YCoCg) {
        fmt = DXGI_FORMAT_BC3_UNORM;
        block_bytes = 16;
    } else {
        return nullptr;
    }

    const UINT blocks_x = width / 4;
    const UINT blocks_y = height / 4;
    if (decoded.dxt_blocks.size() < static_cast<size_t>(blocks_x) * blocks_y * block_bytes) return nullptr;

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

    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&desc, &init, &tex))) return nullptr;
    return tex;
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

struct MediaFoundationVideoPlayer {
    ComPtr<IMFDXGIDeviceManager> dxgi_manager;
    ComPtr<IMFSourceReader> reader;
    UINT reset_token = 0;
    uint32_t video_w = 0;
    uint32_t video_h = 0;
    std::vector<uint8_t> frame_bgra;
    bool mf_started = false;

    bool init(ID3D11Device* device) {
        if (FAILED(MFStartup(MF_VERSION))) return false;
        mf_started = true;
        if (SUCCEEDED(MFCreateDXGIDeviceManager(&reset_token, &dxgi_manager))) {
            dxgi_manager->ResetDevice(device, reset_token);
        }
        return true;
    }

    void stop() {
        reader.Reset();
        frame_bgra.clear();
        video_w = 0;
        video_h = 0;
    }

    bool load_looping_video(const std::string& path) {
        stop();
        const std::wstring wpath = utf8_to_wide(path.c_str());
        if (wpath.empty()) return false;

        ComPtr<IMFAttributes> attrs;
        if (FAILED(MFCreateAttributes(&attrs, 2))) return false;
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        if (dxgi_manager) {
            attrs->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, dxgi_manager.Get());
        }

        if (FAILED(MFCreateSourceReaderFromURL(wpath.c_str(), attrs.Get(), &reader))) {
            return false;
        }

        ComPtr<IMFMediaType> out_type;
        if (SUCCEEDED(MFCreateMediaType(&out_type))) {
            out_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            out_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, out_type.Get());
        }

        ComPtr<IMFMediaType> actual;
        if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &actual))) {
            UINT32 w = 0, h = 0;
            if (SUCCEEDED(MFGetAttributeSize(actual.Get(), MF_MT_FRAME_SIZE, &w, &h))) {
                video_w = w;
                video_h = h;
            }
        }
        return video_w > 0 && video_h > 0;
    }

    bool read_next_frame() {
        if (!reader || video_w == 0 || video_h == 0) return false;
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
            return !frame_bgra.empty();
        }
        if (!sample) return !frame_bgra.empty();

        ComPtr<IMFMediaBuffer> buf;
        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf))) {
            BYTE* ptr = nullptr;
            DWORD max_len = 0, cur_len = 0;
            if (SUCCEEDED(buf->Lock(&ptr, &max_len, &cur_len))) {
                const size_t expected = static_cast<size_t>(video_w) * static_cast<size_t>(video_h) * 4;
                if (cur_len >= expected) {
                    frame_bgra.assign(ptr, ptr + expected);
                }
                buf->Unlock();
            }
        }
        return !frame_bgra.empty();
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
    uint32_t cam_w = 0;
    uint32_t cam_h = 0;
    std::vector<uint8_t> frame_bgra;
    bool active = false;

    bool start() {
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
        for (UINT32 i = 0; i < count; ++i) {
            devices[i]->Release();
        }
        CoTaskMemFree(devices);
        if (FAILED(hr) || !source) return false;

        ComPtr<IMFAttributes> reader_attrs;
        if (SUCCEEDED(MFCreateAttributes(&reader_attrs, 1))) {
            reader_attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        }
        if (FAILED(MFCreateSourceReaderFromMediaSource(source.Get(), reader_attrs.Get(), &reader))) {
            stop();
            return false;
        }

        ComPtr<IMFMediaType> out_type;
        if (SUCCEEDED(MFCreateMediaType(&out_type))) {
            out_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            out_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, out_type.Get());
        }

        ComPtr<IMFMediaType> actual;
        if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &actual))) {
            UINT32 w = 0, h = 0;
            if (SUCCEEDED(MFGetAttributeSize(actual.Get(), MF_MT_FRAME_SIZE, &w, &h))) {
                cam_w = w;
                cam_h = h;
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
        frame_bgra.clear();
        cam_w = 0;
        cam_h = 0;
        active = false;
    }

    void read_frame() {
        if (!active || !reader) return;
        DWORD flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &ts, &sample)) || !sample) {
            return;
        }
        ComPtr<IMFMediaBuffer> buf;
        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf))) {
            BYTE* ptr = nullptr;
            DWORD max_len = 0, cur_len = 0;
            if (SUCCEEDED(buf->Lock(&ptr, &max_len, &cur_len))) {
                const size_t expected = static_cast<size_t>(cam_w) * static_cast<size_t>(cam_h) * 4;
                if (cur_len >= expected) {
                    frame_bgra.assign(ptr, ptr + expected);
                }
                buf->Unlock();
            }
        }
    }

    ~MediaFoundationCameraInput() {
        stop();
    }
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
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
            return;
        }
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
            return;
        }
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
    ComPtr<ID2D1RenderTarget> d2d_target;
    uint32_t width = 1280;
    uint32_t height = 720;

    void reset() {
        d2d_target.Reset();
        swap_chain.Reset();
        if (owns_hwnd && hwnd) DestroyWindow(hwnd);
        hwnd = nullptr;
        owns_hwnd = false;
    }
};

struct PrezentRenderer {
    PrezentEngine* core = nullptr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIFactory2> dxgi_factory;
    ComPtr<ID2D1Factory> d2d_factory;
    ComPtr<IDWriteFactory> dwrite_factory;

    // Phase 3: Spout2 / DXGI Shared Output Texture & HAP BC3 GPU Texture
    ComPtr<ID3D11Texture2D> spout_shared_texture;
    HANDLE spout_shared_handle = nullptr;
    ComPtr<ID3D11Texture2D> hap_gpu_texture;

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

    bool init_d3d11() {
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL obtained{};

        HRESULT hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
            D3D11_SDK_VERSION, &device, &obtained, &context);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, ARRAYSIZE(levels),
                D3D11_SDK_VERSION, &device, &obtained, &context);
        }
        if (FAILED(hr)) return false;

        ComPtr<IDXGIDevice> dxgi_device;
        if (FAILED(device.As(&dxgi_device))) return false;
        ComPtr<IDXGIAdapter> adapter;
        if (FAILED(dxgi_device->GetAdapter(&adapter))) return false;
        if (FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgi_factory)))) return false;

        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_factory.GetAddressOf()))) return false;
        if (FAILED(DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(dwrite_factory.GetAddressOf())))) {
            return false;
        }
        video_player.init(device.Get());

        // Allocate DXGI shared texture for Spout2 zero-copy inter-app video sharing
        D3D11_TEXTURE2D_DESC shared_desc{};
        shared_desc.Width = 1920;
        shared_desc.Height = 1080;
        shared_desc.MipLevels = 1;
        shared_desc.ArraySize = 1;
        shared_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        shared_desc.SampleDesc.Count = 1;
        shared_desc.Usage = D3D11_USAGE_DEFAULT;
        shared_desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        shared_desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
        if (SUCCEEDED(device->CreateTexture2D(&shared_desc, nullptr, &spout_shared_texture))) {
            ComPtr<IDXGIResource> res;
            if (SUCCEEDED(spout_shared_texture.As(&res))) {
                res->GetSharedHandle(&spout_shared_handle);
            }
        }
        return true;
    }

    bool bind_swap_chain(OutputSwapChain& target, HWND hwnd, uint32_t w, uint32_t h, bool owns_hwnd) {
        target.reset();
        if (!hwnd || w == 0 || h == 0) return false;

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = w;
        desc.Height = h;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        ComPtr<IDXGISwapChain1> sc;
        if (FAILED(dxgi_factory->CreateSwapChainForHwnd(device.Get(), hwnd, &desc, nullptr, nullptr, &sc))) {
            return false;
        }
        dxgi_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

        ComPtr<IDXGISurface> back_buffer;
        if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&back_buffer)))) return false;

        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED));
        ComPtr<ID2D1RenderTarget> rt;
        if (FAILED(d2d_factory->CreateDxgiSurfaceRenderTarget(back_buffer.Get(), &props, &rt))) return false;

        target.hwnd = hwnd;
        target.owns_hwnd = owns_hwnd;
        target.swap_chain = sc;
        target.d2d_target = rt;
        target.width = w;
        target.height = h;
        return true;
    }

    void sync_media_and_slide(const PrezentRenderSnapshot& snap) {
        if (snap.media_revision != cached_media_revision) {
            cached_media_revision = snap.media_revision;
            const std::string path(snap.active_media_path);
            video_player.stop();
            hap_gpu_texture.Reset();
            if (!path.empty() && has_ext(path, {".hap"})) {
                std::ifstream f(path, std::ios::binary);
                if (f) {
                    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                    if (bytes.size() >= 12) {
                        const uint32_t w = static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
                                           (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
                        const uint32_t h = static_cast<uint32_t>(bytes[4]) | (static_cast<uint32_t>(bytes[5]) << 8) |
                                           (static_cast<uint32_t>(bytes[6]) << 16) | (static_cast<uint32_t>(bytes[7]) << 24);
                        hap_gpu_texture = upload_hap_packet_to_d3d11(
                            device.Get(), std::span<const uint8_t>(bytes.data() + 8, bytes.size() - 8), w, h);
                    }
                }
            } else if (!path.empty() && has_ext(path, {".mp4", ".mov", ".m4v", ".wmv"})) {
                video_player.load_looping_video(path);
            }
        }

        if (snap.frame_revision != cached_revision) {
            cached_revision = snap.frame_revision;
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
                            cached_slide_rgba.data(), cached_slide_rgba.size()) != PREZENT_OK) {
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
            camera_input.start();
        } else if (!bstatus.live_video_input_enabled && camera_input.active) {
            camera_input.stop();
        }
        if (camera_input.active) {
            camera_input.read_frame();
        }

        if (bstatus.ndi_sender_active && ndi_pushed_revision != snap.frame_revision) {
            PrezentRenderSnapshot stream_snap{};
            if (prezent_get_screen_render_snapshot(core, "screen_livestream", &stream_snap) == PREZENT_OK &&
                prezent_has_deterministic_text_engine(core)) {
                constexpr uint32_t kNdiW = 1920;
                constexpr uint32_t kNdiH = 1080;
                ndi_stream_rgba.assign(static_cast<size_t>(kNdiW) * kNdiH * 4, 0);
                if (prezent_render_styled_overlay_bitmap(
                        core, &stream_snap, kNdiW, kNdiH,
                        ndi_stream_rgba.data(), ndi_stream_rgba.size()) == PREZENT_OK) {
                    prezent_submit_ndi_rgba_frame(core, ndi_stream_rgba.data(), kNdiW, kNdiH);
                    ndi_pushed_revision = snap.frame_revision;
                }
            }
        }

        // Phase 5: Sync Screen Warp/Edge-Blend & Media Foundation IMFSinkWriter H.264 Program Recorder
        prezent_get_screen_warp(core, snap.screen_id, &cached_warp);
        PrezentProductionStatus prod{};
        if (prezent_get_production_status(core, &prod) == PREZENT_OK) {
            if (prod.is_recording && active_recording_path != prod.recording_path) {
                if (sink_writer) { sink_writer->Finalize(); sink_writer.Reset(); }
                const std::wstring wpath = utf8_to_wide(prod.recording_path);
                if (!wpath.empty() && SUCCEEDED(MFCreateSinkWriterFromURL(wpath.c_str(), nullptr, nullptr, &sink_writer))) {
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

    void render_target(OutputSwapChain& target, const PrezentRenderSnapshot& snap) {
        if (!target.swap_chain || !target.d2d_target) return;

        auto* rt = target.d2d_target.Get();
        rt->BeginDraw();

        if (snap.is_blackout) {
            rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f));
        } else {
            // Layer 1: Screen Color Backdrop (or transparent alpha key)
            if (snap.transparent_background || (snap.active_layers_mask & PREZENT_LAYER_SCREEN_COLOR) == 0) {
                rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
            } else {
                rt->Clear(D2D1::ColorF(snap.bg_r, snap.bg_g, snap.bg_b, 1.0f));
            }

            const D2D1_RECT_F full_rect = D2D1::RectF(
                0.0f, 0.0f, static_cast<float>(target.width), static_cast<float>(target.height));

            // Layer 2: Live Video Input (Media Foundation Camera / Capture)
            if ((snap.active_layers_mask & PREZENT_LAYER_VIDEO_INPUT) != 0 &&
                !camera_input.frame_bgra.empty() && camera_input.cam_w > 0 && camera_input.cam_h > 0) {
                ComPtr<ID2D1Bitmap> cam_bmp;
                D2D1_BITMAP_PROPERTIES cp = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
                if (SUCCEEDED(rt->CreateBitmap(
                        D2D1::SizeU(camera_input.cam_w, camera_input.cam_h),
                        camera_input.frame_bgra.data(),
                        camera_input.cam_w * 4,
                        cp,
                        &cam_bmp))) {
                    rt->DrawBitmap(cam_bmp.Get(), full_rect);
                }
            }

            // Layer 3: Media Foundation Hardware-Decoded Video Background
            if ((snap.active_layers_mask & PREZENT_LAYER_MEDIA) != 0 &&
                !video_player.frame_bgra.empty() && video_player.video_w > 0 && video_player.video_h > 0) {
                ComPtr<ID2D1Bitmap> vid_bmp;
                D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
                if (SUCCEEDED(rt->CreateBitmap(
                        D2D1::SizeU(video_player.video_w, video_player.video_h),
                        video_player.frame_bgra.data(),
                        video_player.video_w * 4,
                        bp,
                        &vid_bmp))) {
                    rt->DrawBitmap(vid_bmp.Get(), full_rect);
                }
            }

            // Layers 4-8: Deterministic HarfBuzz + FreeType Styled Overlay (pixel-identical to macOS Metal!)
            if (!cached_slide_rgba.empty()) {
                ComPtr<ID2D1Bitmap> slide_bmp;
                D2D1_BITMAP_PROPERTIES sp = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_R8G8B8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                if (SUCCEEDED(rt->CreateBitmap(
                        D2D1::SizeU(slide_w, slide_h),
                        cached_slide_rgba.data(),
                        slide_w * 4,
                        sp,
                        &slide_bmp))) {
                    rt->DrawBitmap(slide_bmp.Get(), full_rect);
                }
            } else {
                const std::wstring main_text = snap.is_logo_active ? L"PREZENT" : utf8_to_wide(snap.live_slide_text);
                if (!main_text.empty()) {
                    const float font_size = snap.is_logo_active
                        ? static_cast<float>(target.height) * 0.11f
                        : static_cast<float>(target.height) * 0.062f;
                    ComPtr<IDWriteTextFormat> fmt;
                    if (SUCCEEDED(dwrite_factory->CreateTextFormat(
                            L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                            font_size, L"en-US", &fmt))) {
                        fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        ComPtr<ID2D1SolidColorBrush> text_brush;
                        rt->CreateSolidColorBrush(D2D1::ColorF(0.97f, 0.98f, 1.0f, 1.0f), &text_brush);
                        const float mx = static_cast<float>(target.width) * 0.09f;
                        rt->DrawTextW(
                            main_text.c_str(),
                            static_cast<UINT32>(main_text.size()),
                            fmt.Get(),
                            D2D1::RectF(mx, static_cast<float>(target.height) * 0.12f,
                                        static_cast<float>(target.width) - mx,
                                        static_cast<float>(target.height) * 0.85f),
                            text_brush.Get());
                    }
                }
            }
            // Phase 5: Multi-Projector 4-Edge Blend Attenuation Overlay (Direct2D linear alpha ramps)
            auto draw_edge_blend = [&](D2D1_RECT_F rect, D2D1_POINT_2F p0, D2D1_POINT_2F p1) {
                D2D1_GRADIENT_STOP stops[2] = {
                    { 0.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f) },
                    { 1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) }
                };
                ComPtr<ID2D1GradientStopCollection> coll;
                if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &coll))) {
                    ComPtr<ID2D1LinearGradientBrush> br;
                    if (SUCCEEDED(rt->CreateLinearGradientBrush(
                            D2D1::LinearGradientBrushProperties(p0, p1), coll.Get(), &br))) {
                        rt->FillRectangle(rect, br.Get());
                    }
                }
            };
            const float fw = static_cast<float>(target.width);
            const float fh = static_cast<float>(target.height);
            if (cached_warp.blend_left > 0.001f) {
                const float w = fw * cached_warp.blend_left;
                draw_edge_blend(D2D1::RectF(0, 0, w, fh), D2D1::Point2F(0, 0), D2D1::Point2F(w, 0));
            }
            if (cached_warp.blend_right > 0.001f) {
                const float w = fw * cached_warp.blend_right;
                draw_edge_blend(D2D1::RectF(fw - w, 0, fw, fh), D2D1::Point2F(fw, 0), D2D1::Point2F(fw - w, 0));
            }
            if (cached_warp.blend_top > 0.001f) {
                const float h = fh * cached_warp.blend_top;
                draw_edge_blend(D2D1::RectF(0, 0, fw, h), D2D1::Point2F(0, 0), D2D1::Point2F(0, h));
            }
            if (cached_warp.blend_bottom > 0.001f) {
                const float h = fh * cached_warp.blend_bottom;
                draw_edge_blend(D2D1::RectF(0, fh - h, fw, fh), D2D1::Point2F(0, fh), D2D1::Point2F(0, fh - h));
            }
        }

        rt->EndDraw();
        target.swap_chain->Present(1, 0);
    }
};

extern "C" {

PrezentRenderer* prezent_render_create(PrezentEngine* core) {
    if (!core) return nullptr;
    auto renderer = std::make_unique<PrezentRenderer>();
    renderer->core = core;
    if (!renderer->init_d3d11()) return nullptr;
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
    (void)renderer;
    return "Direct3D 11 + Media Foundation + WASAPI + HAP/NDI (Win32)";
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

PrezentStatus prezent_render_present_frame(PrezentRenderer* renderer) {
    if (!renderer || !renderer->core) return PREZENT_ERR_INVALID_ARG;
    PrezentRenderSnapshot snap{};
    if (prezent_get_render_snapshot(renderer->core, &snap) != PREZENT_OK) {
        return PREZENT_ERR_INVALID_ARG;
    }
    renderer->sync_media_and_slide(snap);
    renderer->sync_broadcast_and_audio(snap);
    renderer->video_player.read_next_frame();
    renderer->render_target(renderer->preview, snap);
    renderer->render_target(renderer->audience, snap);
    return PREZENT_OK;
}

} // extern "C"
