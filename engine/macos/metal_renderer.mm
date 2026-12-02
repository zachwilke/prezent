#import "prezent_render_c.h"
#import "hap_decoder.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <ImageIO/ImageIO.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct MetalVideoFrame {
    id<MTLTexture> y_or_bgra = nil;
    id<MTLTexture> uv = nil;
    bool is_nv12 = false;
};

@interface PrezentCameraCaptureDelegate : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
- (instancetype)initWithMetalDevice:(id<MTLDevice>)device;
- (BOOL)startCapture;
- (void)stopCapture;
- (MetalVideoFrame)currentFrame;
- (void)flushCache;
@end

@implementation PrezentCameraCaptureDelegate {
    AVCaptureSession* _session;
    dispatch_queue_t _captureQueue;
    CVMetalTextureCacheRef _textureCache;
    CVMetalTextureRef _currentCvY;
    CVMetalTextureRef _currentCvUV;
    id<MTLTexture> _currentMtlY;
    id<MTLTexture> _currentMtlUV;
    BOOL _currentIsNv12;
    std::mutex _texMutex;
    BOOL _running;
}

- (instancetype)initWithMetalDevice:(id<MTLDevice>)device {
    self = [super init];
    if (self) {
        _captureQueue = dispatch_queue_create("com.prezent.camera.capture", DISPATCH_QUEUE_SERIAL);
        if (device) {
            CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device, nullptr, &_textureCache);
        }
    }
    return self;
}

- (void)dealloc {
    [self stopCapture];
    std::lock_guard<std::mutex> lock(_texMutex);
    _currentMtlY = nil;
    _currentMtlUV = nil;
    if (_currentCvY) { CFRelease(_currentCvY); _currentCvY = nullptr; }
    if (_currentCvUV) { CFRelease(_currentCvUV); _currentCvUV = nullptr; }
    if (_textureCache) { CFRelease(_textureCache); _textureCache = nullptr; }
}

- (BOOL)startCapture {
    if (_running) return YES;
    AVCaptureDevice* device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
    if (!device) return NO;

    NSError* err = nil;
    AVCaptureDeviceInput* input = [AVCaptureDeviceInput deviceInputWithDevice:device error:&err];
    if (!input || err) return NO;

    AVCaptureSession* session = [[AVCaptureSession alloc] init];
    if ([session canSetSessionPreset:AVCaptureSessionPreset1280x720]) {
        session.sessionPreset = AVCaptureSessionPreset1280x720;
    }
    if (![session canAddInput:input]) return NO;
    [session addInput:input];

    AVCaptureVideoDataOutput* output = [[AVCaptureVideoDataOutput alloc] init];
    // Native Apple Silicon Media Engine bi-planar NV12 (50% less memory bandwidth than BGRA)
    output.videoSettings = @{
        (NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)
    };
    output.alwaysDiscardsLateVideoFrames = YES;
    [output setSampleBufferDelegate:self queue:_captureQueue];
    if (![session canAddOutput:output]) return NO;
    [session addOutput:output];

    _session = session;
    _running = YES;
    [_session startRunning];
    return YES;
}

- (void)stopCapture {
    if (!_running) return;
    _running = NO;
    if (_session) {
        [_session stopRunning];
        _session = nil;
    }
    std::lock_guard<std::mutex> lock(_texMutex);
    _currentMtlY = nil;
    _currentMtlUV = nil;
    _currentIsNv12 = NO;
    if (_currentCvY) { CFRelease(_currentCvY); _currentCvY = nullptr; }
    if (_currentCvUV) { CFRelease(_currentCvUV); _currentCvUV = nullptr; }
}

- (MetalVideoFrame)currentFrame {
    std::lock_guard<std::mutex> lock(_texMutex);
    return MetalVideoFrame{ _currentMtlY, _currentMtlUV, _currentIsNv12 == YES };
}

- (void)flushCache {
    if (_textureCache) {
        CVMetalTextureCacheFlush(_textureCache, 0);
    }
}

- (void)captureOutput:(AVCaptureOutput*)output
didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
       fromConnection:(AVCaptureConnection*)connection {
    (void)output;
    (void)connection;
    if (!_textureCache || !sampleBuffer) return;

    CVImageBufferRef imageBuf = CMSampleBufferGetImageBuffer(sampleBuffer);
    if (!imageBuf) return;

    const OSType pixFmt = CVPixelBufferGetPixelFormatType(imageBuf);
    if (pixFmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        pixFmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) {
        const size_t yW = CVPixelBufferGetWidthOfPlane(imageBuf, 0);
        const size_t yH = CVPixelBufferGetHeightOfPlane(imageBuf, 0);
        const size_t uvW = CVPixelBufferGetWidthOfPlane(imageBuf, 1);
        const size_t uvH = CVPixelBufferGetHeightOfPlane(imageBuf, 1);

        CVMetalTextureRef cvY = nullptr;
        CVMetalTextureRef cvUV = nullptr;
        const CVReturn r0 = CVMetalTextureCacheCreateTextureFromImage(
            kCFAllocatorDefault, _textureCache, imageBuf, nullptr, MTLPixelFormatR8Unorm, yW, yH, 0, &cvY);
        const CVReturn r1 = CVMetalTextureCacheCreateTextureFromImage(
            kCFAllocatorDefault, _textureCache, imageBuf, nullptr, MTLPixelFormatRG8Unorm, uvW, uvH, 1, &cvUV);
        if (r0 == kCVReturnSuccess && r1 == kCVReturnSuccess && cvY && cvUV) {
            std::lock_guard<std::mutex> lock(_texMutex);
            if (_currentCvY) CFRelease(_currentCvY);
            if (_currentCvUV) CFRelease(_currentCvUV);
            _currentCvY = cvY;
            _currentCvUV = cvUV;
            _currentMtlY = CVMetalTextureGetTexture(cvY);
            _currentMtlUV = CVMetalTextureGetTexture(cvUV);
            _currentIsNv12 = YES;
        } else {
            if (cvY) CFRelease(cvY);
            if (cvUV) CFRelease(cvUV);
        }
        return;
    }

    const size_t w = CVPixelBufferGetWidth(imageBuf);
    const size_t h = CVPixelBufferGetHeight(imageBuf);
    CVMetalTextureRef cvTex = nullptr;
    const CVReturn rc = CVMetalTextureCacheCreateTextureFromImage(
        kCFAllocatorDefault, _textureCache, imageBuf, nullptr, MTLPixelFormatBGRA8Unorm, w, h, 0, &cvTex);
    if (rc == kCVReturnSuccess && cvTex) {
        std::lock_guard<std::mutex> lock(_texMutex);
        if (_currentCvY) CFRelease(_currentCvY);
        if (_currentCvUV) { CFRelease(_currentCvUV); _currentCvUV = nullptr; }
        _currentCvY = cvTex;
        _currentMtlY = CVMetalTextureGetTexture(cvTex);
        _currentMtlUV = nil;
        _currentIsNv12 = NO;
    }
}

@end

namespace {

// Strict visual & mathematical parity with engine/shaders/compositor.hlsl & engine/shaders/compositor.metal
constexpr const char* kEmbeddedMetalShader = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct QuadVertexOut {
    float4 position [[position]];
    float2 uv;
};

struct LayerUniforms {
    float4 tint;
    float opacity;
    float time_sec;
    float is_blackout;
    float color_mode;     // 0 = standard RGBA/BGRA, 1 = HAP Q YCoCg DXT5
    float4 corners_top;   // tl_x, tl_y, tr_x, tr_y
    float4 corners_bot;   // bl_x, bl_y, br_x, br_y
    float4 blend_edges;   // left, right, top, bottom
    float4 led_crop;      // crop_x, crop_y, crop_w, crop_h
    float blend_gamma;
    float black_lift;
    float2 pad2;
};

vertex QuadVertexOut prezent_fullscreen_vs(
    uint vid [[vertex_id]],
    constant LayerUniforms& u [[buffer(0)]]) {
    const float2 uv0[4] = {
        float2(0.0, 1.0),
        float2(1.0, 1.0),
        float2(0.0, 0.0),
        float2(1.0, 0.0)
    };
    float2 t = uv0[vid];
    float2 top_p = mix(u.corners_top.xy, u.corners_top.zw, t.x);
    float2 bot_p = mix(u.corners_bot.xy, u.corners_bot.zw, t.x);
    float2 norm_p = mix(top_p, bot_p, t.y);
    float2 ndc = float2(norm_p.x * 2.0 - 1.0, 1.0 - norm_p.y * 2.0);

    QuadVertexOut out;
    out.position = float4(ndc, 0.0, 1.0);
    out.uv = float2(u.led_crop.x + t.x * u.led_crop.z, u.led_crop.y + t.y * u.led_crop.w);
    return out;
}

float edge_ramp(float dist, float width, float gamma) {
    if (width <= 0.0001 || dist >= width) return 1.0;
    float t = clamp(dist / width, 0.0, 1.0);
    float s = 0.5 - 0.5 * cos(t * 3.14159265);
    return pow(max(0.0, s), 1.0 / clamp(gamma, 0.5, 4.0));
}

float compute_blend_mask(float2 uv, constant LayerUniforms& u) {
    float m = 1.0;
    m *= edge_ramp(uv.x, u.blend_edges.x, u.blend_gamma);
    m *= edge_ramp(1.0 - uv.x, u.blend_edges.y, u.blend_gamma);
    m *= edge_ramp(uv.y, u.blend_edges.z, u.blend_gamma);
    m *= edge_ramp(1.0 - uv.y, u.blend_edges.w, u.blend_gamma);
    return m;
}

fragment float4 prezent_backdrop_fs(
    QuadVertexOut in [[stage_in]],
    constant LayerUniforms& u [[buffer(0)]]) {
    if (u.is_blackout > 0.5) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    float2 p = in.uv;
    float3 base = u.tint.rgb;
    float cyan_bloom = exp(-distance(p, float2(0.32, 0.42)) * 3.1) * 0.14;
    float coral_bloom = exp(-distance(p, float2(0.72, 0.64)) * 3.5) * 0.10;
    float3 col = base
        + float3(0.133, 0.827, 0.933) * cyan_bloom
        + float3(0.984, 0.573, 0.235) * coral_bloom;
    float blend = compute_blend_mask(p, u);
    col = col * blend + float3(u.black_lift) * (1.0 - blend);
    return float4(col, 1.0);
}

fragment float4 prezent_layer_blit_fs(
    QuadVertexOut in [[stage_in]],
    texture2d<float> layerTex [[texture(0)]],
    sampler linearSamp [[sampler(0)]],
    constant LayerUniforms& u [[buffer(0)]]) {
    float4 c = layerTex.sample(linearSamp, in.uv);
    if (u.color_mode > 0.5) {
        float scale = 1.0 / ((255.0 / 8.0) * c.b + 1.0);
        float co = (c.r - 0.50196078) * scale;
        float cg = (c.g - 0.50196078) * scale;
        float y  = c.a;
        c = float4(clamp(float3(y + co - cg, y + cg, y - co - cg), 0.0, 1.0), 1.0);
    }
    float blend = compute_blend_mask(in.uv, u);
    // Premultiplied alpha pipeline (SRC=ONE, DST=ONE_MINUS_SRC_ALPHA): scale BOTH rgb and a by opacity!
    float alpha_scale = u.opacity * blend;
    return float4(c.rgb * u.tint.rgb * alpha_scale, c.a * alpha_scale);
}

fragment float4 prezent_nv12_blit_fs(
    QuadVertexOut in [[stage_in]],
    texture2d<float> yTex [[texture(0)]],
    texture2d<float> uvTex [[texture(1)]],
    sampler linearSamp [[sampler(0)]],
    constant LayerUniforms& u [[buffer(0)]]) {
    float y_raw = yTex.sample(linearSamp, in.uv).r;
    float2 uv_raw = uvTex.sample(linearSamp, in.uv).rg;
    float y  = 1.16438356 * max(0.0, y_raw - (16.0 / 255.0));
    float cb = uv_raw.x - 0.5;
    float cr = uv_raw.y - 0.5;
    float3 rgb = clamp(float3(
        y + 1.79274107 * cr,
        y - 0.21324861 * cb - 0.53290933 * cr,
        y + 2.11240179 * cb
    ), 0.0, 1.0);
    float blend = compute_blend_mask(in.uv, u);
    float alpha_scale = u.opacity * blend;
    return float4(rgb * u.tint.rgb * alpha_scale, alpha_scale);
}
)MSL";

struct LayerUniforms {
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

void write_cstr(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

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

// Apple Silicon Unified Memory uses zero-copy MTLStorageModeShared; discrete Intel/AMD GPUs use Managed
MTLStorageMode preferred_upload_storage_mode(id<MTLDevice> device) {
    return (device && device.hasUnifiedMemory) ? MTLStorageModeShared : MTLStorageModeManaged;
}

struct EnumeratedMetalDevice {
    id<MTLDevice> device = nil;
    PrezentGpuAdapterInfo info{};
};

PrezentGpuAdapterInfo inspect_metal_device(id<MTLDevice> dev, int32_t index) {
    PrezentGpuAdapterInfo info{};
    info.adapter_index = index;
    if (!dev) return info;

    NSString* nsName = dev.name ?: @"Apple GPU";
    const std::string name_str([nsName UTF8String]);
    std::string lower_name = name_str;
    std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    const BOOL isAppleGpu =
        [dev supportsFamily:MTLGPUFamilyApple7] ||
        [dev supportsFamily:MTLGPUFamilyApple6] ||
        (lower_name.find("apple") != std::string::npos);

    const char* vendor = "Apple";
    uint32_t vendor_id = 0x106B;
    if (!isAppleGpu) {
        if (lower_name.find("amd") != std::string::npos || lower_name.find("radeon") != std::string::npos) {
            vendor = "AMD";
            vendor_id = 0x1002;
        } else if (lower_name.find("intel") != std::string::npos) {
            vendor = "Intel";
            vendor_id = 0x8086;
        } else if (lower_name.find("nvidia") != std::string::npos) {
            vendor = "NVIDIA";
            vendor_id = 0x10DE;
        }
    }

    const char* family = "Apple Graphics Module";
    if ([dev supportsFamily:MTLGPUFamilyApple9]) {
        family = "Apple9+ (M3/M4/M5+ Unified Memory + Media Engine)";
    } else if ([dev supportsFamily:MTLGPUFamilyApple8]) {
        family = "Apple8 (M2 Unified Memory + Media Engine)";
    } else if ([dev supportsFamily:MTLGPUFamilyApple7]) {
        family = "Apple7 (M1 Unified Memory + Media Engine)";
    } else if ([dev supportsFamily:MTLGPUFamilyApple6]) {
        family = "Apple6 (Apple Silicon GPU)";
    } else if ([dev supportsFamily:MTLGPUFamilyMac2]) {
        family = "Mac2 (Discrete / Integrated Metal GPU)";
    }

    const char* backend = [dev supportsFamily:MTLGPUFamilyMetal3] ? "Metal 3" : "Metal 2";
    const uint64_t mem_mb = static_cast<uint64_t>(dev.recommendedMaxWorkingSetSize) / (1024ULL * 1024ULL);

    info.vendor_id = vendor_id;
    info.device_id = static_cast<uint32_t>(dev.registryID & 0xFFFFFFFFu);
    info.dedicated_vram_mb = dev.hasUnifiedMemory ? 0 : mem_mb;
    info.shared_memory_mb = mem_mb;
    info.is_hardware_accelerated = 1;
    info.is_unified_memory = dev.hasUnifiedMemory ? 1 : 0;
    info.is_high_performance = (isAppleGpu || !dev.isLowPower) ? 1 : 0;
    info.supports_hw_video_decode = 1; // Apple VideoToolbox / Media Engine
    info.supports_hw_video_encode = 1; // Apple VideoToolbox H.264/HEVC
    info.supports_bc_hap_textures = dev.supportsBCTextureCompression ? 1 : 0;
    info.supports_nv12_zero_copy = 1;  // CVMetalTextureCache bi-planar NV12
    write_cstr(info.name, sizeof(info.name), name_str);
    write_cstr(info.vendor, sizeof(info.vendor), vendor);
    write_cstr(info.backend, sizeof(info.backend), backend);
    write_cstr(info.gpu_family, sizeof(info.gpu_family), family);
    return info;
}

std::vector<EnumeratedMetalDevice> enumerate_metal_devices() {
    std::vector<EnumeratedMetalDevice> list;
    NSArray<id<MTLDevice>>* all = MTLCopyAllDevices();
    if (all.count == 0) {
        if (id<MTLDevice> def = MTLCreateSystemDefaultDevice()) {
            all = @[def];
        }
    }

    // Sort high-performance / Apple Silicon GPUs first
    std::vector<id<MTLDevice>> ordered;
    for (id<MTLDevice> d in all) ordered.push_back(d);
    std::stable_sort(ordered.begin(), ordered.end(), [](id<MTLDevice> a, id<MTLDevice> b) {
        const bool a_hp = a.hasUnifiedMemory || !a.isLowPower;
        const bool b_hp = b.hasUnifiedMemory || !b.isLowPower;
        if (a_hp != b_hp) return a_hp;
        return a.recommendedMaxWorkingSetSize > b.recommendedMaxWorkingSetSize;
    });

    for (size_t i = 0; i < ordered.size(); ++i) {
        EnumeratedMetalDevice entry;
        entry.device = ordered[i];
        entry.info = inspect_metal_device(ordered[i], static_cast<int32_t>(i));
        list.push_back(std::move(entry));
    }
    return list;
}

double detect_macos_display_refresh_hz(NSWindow* preferred_window = nil) {
    NSScreen* screen = preferred_window ? preferred_window.screen : [NSScreen mainScreen];
    if (!screen) {
        NSArray<NSScreen*>* screens = [NSScreen screens];
        if (screens.count > 0) screen = screens[0];
    }
    if (screen) {
        if (@available(macOS 12.0, *)) {
            const NSInteger maxFps = screen.maximumFramesPerSecond;
            if (maxFps >= 24 && maxFps <= 480) {
                return static_cast<double>(maxFps);
            }
        }
    }
    return 60.0;
}

void configure_metal_layer(CAMetalLayer* layer, id<MTLDevice> device, const PrezentVideoPlaybackConfig* cfg = nullptr) {
    if (!layer || !device) return;
    layer.device = device;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = YES;
    layer.maximumDrawableCount = (!cfg || cfg->low_latency_triple_buffer) ? 3 : 2;
    layer.displaySyncEnabled = (!cfg || cfg->vsync_enabled) ? YES : NO;
    layer.allowsNextDrawableTimeout = NO;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName((cfg && cfg->high_quality_10bit) ? kCGColorSpaceDisplayP3 : kCGColorSpaceSRGB);
    if (cs) {
        layer.colorspace = cs;
        CGColorSpaceRelease(cs);
    }
}

bool has_extension(const std::string& path, std::initializer_list<const char*> exts) {
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = path.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* e : exts) {
        if (ext == e) return true;
    }
    return false;
}

id<MTLTexture> upload_hap_packet_to_metal(
    id<MTLDevice> device,
    std::span<const uint8_t> hap_packet,
    uint32_t width,
    uint32_t height,
    bool* out_is_ycocg) {
    if (out_is_ycocg) *out_is_ycocg = false;
    if (!device || !device.supportsBCTextureCompression || width == 0 || height == 0 || (width % 4) != 0 || (height % 4) != 0) {
        return nil;
    }
    prezent::media::HapDecodedFrame decoded;
    if (!prezent::media::hap_unpack_frame(hap_packet, decoded)) return nil;

    MTLPixelFormat fmt = MTLPixelFormatInvalid;
    size_t block_bytes = 0;
    if (decoded.format == prezent::media::HapTextureFormat::Dxt1Rgb) {
        fmt = MTLPixelFormatBC1_RGBA;
        block_bytes = 8;
    } else if (decoded.format == prezent::media::HapTextureFormat::Dxt5Rgba ||
               decoded.format == prezent::media::HapTextureFormat::Dxt5YCoCg) {
        fmt = MTLPixelFormatBC3_RGBA;
        block_bytes = 16;
        if (out_is_ycocg) *out_is_ycocg = (decoded.format == prezent::media::HapTextureFormat::Dxt5YCoCg);
    } else {
        return nil;
    }

    const size_t blocks_x = width / 4;
    const size_t blocks_y = height / 4;
    if (decoded.dxt_blocks.size() < blocks_x * blocks_y * block_bytes) return nil;

    MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt
                                                                                    width:width
                                                                                   height:height
                                                                                mipmapped:NO];
    desc.storageMode = preferred_upload_storage_mode(device);
    desc.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
    [tex replaceRegion:MTLRegionMake2D(0, 0, width, height)
           mipmapLevel:0
             withBytes:decoded.dxt_blocks.data()
           bytesPerRow:blocks_x * block_bytes];
    return tex;
}

struct LoadedStillTexture {
    id<MTLTexture> tex = nil;
    uint32_t width = 0;
    uint32_t height = 0;
    size_t vram_bytes = 0;
    bool is_ycocg = false;
    bool subsampled = false;
};

// Hardware-subsampled giant image loader:
// Decodes 50–150+ MP photos / ultra-wide LED graphics directly at GPU display budget via ImageIO
// (<= 4096 px max edge, or <= 8192 px for ultra-wide LED aspect ratios > 2.5:1) with EXIF transform
// so we NEVER allocate a 400 MB intermediate bitmap or crash Metal's max texture dimension!
LoadedStillTexture load_still_image_texture(id<MTLDevice> device, const std::string& path) {
    LoadedStillTexture res{};
    if (!device || path.empty()) return res;

    @autoreleasepool {
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        NSDictionary* srcOpts = @{ (id)kCGImageSourceShouldCache: @NO };
        CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, (__bridge CFDictionaryRef)srcOpts);
        if (!src) return res;

        // Inspect header dimensions first (sub-millisecond, zero pixel decode)
        size_t srcW = 0, srcH = 0;
        CFDictionaryRef props = CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr);
        if (props) {
            NSNumber* pw = (__bridge NSNumber*)CFDictionaryGetValue(props, kCGImagePropertyPixelWidth);
            NSNumber* ph = (__bridge NSNumber*)CFDictionaryGetValue(props, kCGImagePropertyPixelHeight);
            if (pw) srcW = pw.unsignedLongValue;
            if (ph) srcH = ph.unsignedLongValue;
            CFRelease(props);
        }

        // Standard screens cap cleanly at 4096 px (4K); ultra-wide LED walls (> 2.5:1) allow up to 8192 px
        const size_t minDim = std::min(srcW, srcH);
        const size_t maxDim = std::max(srcW, srcH);
        const bool isUltraWide = (minDim > 0) && (static_cast<double>(maxDim) / static_cast<double>(minDim) >= 2.5);
        const size_t maxAllowedEdge = isUltraWide ? 8192 : 4096;

        CGImageRef img = nullptr;
        if (maxDim > maxAllowedEdge || maxDim == 0) {
            NSDictionary* thumbOpts = @{
                (id)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
                (id)kCGImageSourceCreateThumbnailWithTransform: @YES,
                (id)kCGImageSourceThumbnailMaxPixelSize: @(maxAllowedEdge),
                (id)kCGImageSourceShouldCacheImmediately: @NO,
                (id)kCGImageSourceShouldCache: @NO
            };
            img = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)thumbOpts);
            res.subsampled = (maxDim > maxAllowedEdge);
        } else {
            // Even when <= 4096 px, ThumbnailWithTransform handles EXIF rotation cleanly without caching raw file data
            NSDictionary* thumbOpts = @{
                (id)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
                (id)kCGImageSourceCreateThumbnailWithTransform: @YES,
                (id)kCGImageSourceThumbnailMaxPixelSize: @(maxDim),
                (id)kCGImageSourceShouldCacheImmediately: @NO,
                (id)kCGImageSourceShouldCache: @NO
            };
            img = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)thumbOpts);
        }
        CFRelease(src);
        if (!img) return res;

        const size_t w = CGImageGetWidth(img);
        const size_t h = CGImageGetHeight(img);
        if (w == 0 || h == 0 || w > 16384 || h > 16384) {
            CGImageRelease(img);
            return res;
        }
        const size_t bytes_per_row = w * 4;
        std::vector<uint8_t> pixels(bytes_per_row * h, 0);

        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(
            pixels.data(), w, h, 8, bytes_per_row, cs,
            static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) | static_cast<uint32_t>(kCGBitmapByteOrder32Big));
        CGColorSpaceRelease(cs);
        if (!ctx) {
            CGImageRelease(img);
            return res;
        }
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), img);
        CGContextRelease(ctx);
        CGImageRelease(img);

        MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                        width:w
                                                                                       height:h
                                                                                    mipmapped:NO];
        desc.storageMode = preferred_upload_storage_mode(device);
        desc.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
        if (!tex) return res;
        [tex replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:bytes_per_row];

        res.tex = tex;
        res.width = static_cast<uint32_t>(w);
        res.height = static_cast<uint32_t>(h);
        res.vram_bytes = bytes_per_row * h;
        return res;
    }
}

LoadedStillTexture load_hap_frame_file(id<MTLDevice> device, const std::string& path) {
    LoadedStillTexture res{};
    if (!device || path.empty()) return res;
    std::error_code ec;
    const uint64_t fsize = std::filesystem::file_size(path, ec);
    // Single HAP frame safety bound (256 MiB covers up to 16K LED wall HAP Q / Alpha frames)
    if (ec || fsize < 12 || fsize > (256ULL * 1024ULL * 1024ULL)) return res;

    std::ifstream f(path, std::ios::binary);
    if (!f) return res;
    std::vector<uint8_t> bytes(static_cast<size_t>(fsize));
    f.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(fsize));
    if (static_cast<uint64_t>(f.gcount()) != fsize) return res;

    const uint32_t w = static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
                       (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
    const uint32_t h = static_cast<uint32_t>(bytes[4]) | (static_cast<uint32_t>(bytes[5]) << 8) |
                       (static_cast<uint32_t>(bytes[6]) << 16) | (static_cast<uint32_t>(bytes[7]) << 24);
    bool ycocg = false;
    id<MTLTexture> tex = upload_hap_packet_to_metal(
        device, std::span<const uint8_t>(bytes.data() + 8, bytes.size() - 8), w, h, &ycocg);
    if (!tex) return res;
    res.tex = tex;
    res.width = w;
    res.height = h;
    res.is_ycocg = ycocg;
    res.vram_bytes = static_cast<size_t>(w) * static_cast<size_t>(h); // DXT1=0.5B/px, DXT5=1B/px
    return res;
}

id<MTLTexture> rasterize_slide_overlay(
    PrezentEngine* core,
    id<MTLDevice> device,
    const PrezentRenderSnapshot& snap,
    uint32_t width,
    uint32_t height) {
    if (width == 0 || height == 0 || snap.is_blackout) return nil;

    const char* main_txt = snap.is_logo_active ? "PREZENT" : snap.live_slide_text;
    const bool has_any_overlay =
        snap.is_logo_active ||
        (snap.live_slide_text[0] != '\0') ||
        (snap.announcement_text[0] != '\0') ||
        (snap.active_props_text[0] != '\0') ||
        (snap.active_message_text[0] != '\0') ||
        snap.mask_enabled;
    if (!has_any_overlay) return nil;

    if (core && prezent_has_deterministic_text_engine(core)) {
        const size_t bytes_per_row = static_cast<size_t>(width) * 4;
        std::vector<uint8_t> pixels(bytes_per_row * height, 0);
        if (prezent_render_styled_overlay_bitmap(
                core, &snap, width, height, pixels.data(), pixels.size()) == PREZENT_OK) {
            MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                            width:width
                                                                                           height:height
                                                                                        mipmapped:NO];
            desc.storageMode = preferred_upload_storage_mode(device);
            desc.usage = MTLTextureUsageShaderRead;
            id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
            [tex replaceRegion:MTLRegionMake2D(0, 0, width, height)
                   mipmapLevel:0
                     withBytes:pixels.data()
                   bytesPerRow:bytes_per_row];
            return tex;
        }
    }

    const size_t bytes_per_row = static_cast<size_t>(width) * 4;
    NSMutableData* pixels = [NSMutableData dataWithLength:bytes_per_row * height];
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(
        pixels.mutableBytes, width, height, 8, bytes_per_row, cs,
        static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) | static_cast<uint32_t>(kCGBitmapByteOrder32Big));
    CGColorSpaceRelease(cs);
    if (!ctx) return nil;

    CGContextClearRect(ctx, CGRectMake(0, 0, width, height));
    NSGraphicsContext* prev = [NSGraphicsContext currentContext];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO]];

    NSString* mainText = [NSString stringWithUTF8String:main_txt];
    const CGFloat fontSize = snap.is_logo_active ? (height * 0.11) : (height * 0.062);
    NSMutableParagraphStyle* para = [[NSMutableParagraphStyle alloc] init];
    para.alignment = NSTextAlignmentCenter;
    NSDictionary* attrs = @{
        NSFontAttributeName: [NSFont systemFontOfSize:fontSize weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:0.97 green:0.98 blue:1.0 alpha:1.0],
        NSParagraphStyleAttributeName: para
    };
    const CGFloat marginX = width * 0.09;
    CGRect bounds = [mainText boundingRectWithSize:CGSizeMake(width - marginX * 2, height * 0.75)
                                           options:NSStringDrawingUsesLineFragmentOrigin
                                        attributes:attrs];
    [mainText drawWithRect:CGRectMake(marginX, (height - bounds.size.height) * 0.5, width - marginX * 2, bounds.size.height + 16)
                   options:NSStringDrawingUsesLineFragmentOrigin
                attributes:attrs];

    [NSGraphicsContext setCurrentContext:prev];
    CGContextRelease(ctx);

    MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                    width:width
                                                                                   height:height
                                                                                mipmapped:NO];
    desc.storageMode = preferred_upload_storage_mode(device);
    desc.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
    [tex replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0 withBytes:pixels.bytes bytesPerRow:bytes_per_row];
    return tex;
}

} // namespace

// Zero-Copy Apple Media Engine (VideoToolbox H.264/HEVC) GPU Program Recorder:
// Renders full 8-layer Metal composite directly into an IOSurface-backed CVPixelBuffer (ZERO CPU copy!)
struct MacProgramRecorder {
    AVAssetWriter* writer = nil;
    AVAssetWriterInput* input = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
    CVMetalTextureCacheRef tex_cache = nullptr;
    std::string active_path;
    int64_t frame_index = 0;
    uint32_t width = 1280;
    uint32_t height = 720;

    void init_device(id<MTLDevice> device) {
        if (tex_cache) { CFRelease(tex_cache); tex_cache = nullptr; }
        if (device) {
            CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device, nullptr, &tex_cache);
        }
    }

    bool is_ready() const {
        return writer && input && adaptor && tex_cache && input.readyForMoreMediaData;
    }

    void start(const std::string& path, uint32_t bitrate_kbps, bool use_hevc) {
        stop();
        if (path.empty()) return;
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        [[NSFileManager defaultManager] removeItemAtURL:url error:nil];

        NSError* err = nil;
        AVAssetWriter* w = [AVAssetWriter assetWriterWithURL:url fileType:AVFileTypeMPEG4 error:&err];
        if (!w || err) return;

        AVVideoCodecType codec = use_hevc ? AVVideoCodecTypeHEVC : AVVideoCodecTypeH264;
        NSDictionary* settings = @{
            AVVideoCodecKey: codec,
            AVVideoWidthKey: @(width),
            AVVideoHeightKey: @(height),
            AVVideoCompressionPropertiesKey: @{
                AVVideoAverageBitRateKey: @(static_cast<NSUInteger>(bitrate_kbps) * 1000)
            }
        };
        AVAssetWriterInput* inp = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
        inp.expectsMediaDataInRealTime = YES;
        NSDictionary* pbAttrs = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
            (NSString*)kCVPixelBufferWidthKey: @(width),
            (NSString*)kCVPixelBufferHeightKey: @(height),
            (NSString*)kCVPixelBufferMetalCompatibilityKey: @YES,
            (NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}
        };
        AVAssetWriterInputPixelBufferAdaptor* adp =
            [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:inp
                                                                             sourcePixelBufferAttributes:pbAttrs];
        if (![w canAddInput:inp]) return;
        [w addInput:inp];
        if (![w startWriting]) return;
        [w startSessionAtSourceTime:kCMTimeZero];

        writer = w;
        input = inp;
        adaptor = adp;
        active_path = path;
        frame_index = 0;
    }

    bool acquire_gpu_render_target(CVPixelBufferRef* out_pb, CVMetalTextureRef* out_cv_tex, id<MTLTexture>* out_mtl_tex) {
        if (!is_ready() || !out_pb || !out_cv_tex || !out_mtl_tex) return false;
        CVPixelBufferRef pb = nullptr;
        if (CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, adaptor.pixelBufferPool, &pb) != kCVReturnSuccess || !pb) {
            return false;
        }
        CVMetalTextureRef cvTex = nullptr;
        const CVReturn rc = CVMetalTextureCacheCreateTextureFromImage(
            kCFAllocatorDefault, tex_cache, pb, nullptr, MTLPixelFormatBGRA8Unorm, width, height, 0, &cvTex);
        if (rc != kCVReturnSuccess || !cvTex) {
            CVPixelBufferRelease(pb);
            return false;
        }
        *out_pb = pb;
        *out_cv_tex = cvTex;
        *out_mtl_tex = CVMetalTextureGetTexture(cvTex);
        return true;
    }

    bool commit_gpu_frame(CVPixelBufferRef pb, CVMetalTextureRef cvTex) {
        bool ok = false;
        if (writer && input && adaptor && pb && input.readyForMoreMediaData) {
            const CMTime pts = CMTimeMake(frame_index++, 30);
            ok = [adaptor appendPixelBuffer:pb withPresentationTime:pts] == YES;
        }
        if (cvTex) CFRelease(cvTex);
        if (pb) CVPixelBufferRelease(pb);
        if (tex_cache) CVMetalTextureCacheFlush(tex_cache, 0);
        return ok;
    }

    void stop() {
        if (writer) {
            [input markAsFinished];
            [writer finishWritingWithCompletionHandler:^{}];
        }
        adaptor = nil;
        input = nil;
        writer = nil;
        active_path.clear();
        frame_index = 0;
    }

    ~MacProgramRecorder() {
        stop();
        if (tex_cache) { CFRelease(tex_cache); tex_cache = nullptr; }
    }
};

// Streaming Multi-GB Audio Player (AVPlayer with bounded 2s lookahead):
// Plays multi-hour 24-bit/96kHz WAV/AIFF/FLAC/MP3 tracks directly from disk in ~2 MB constant RAM!
struct MacAudioPlaylistPlayer {
    AVPlayer* player = nil;
    std::string active_path;
    int32_t active_channel_start = 1;

    void sync(const std::string& path, int32_t channel_start) {
        if (path == active_path && channel_start == active_channel_start) return;
        stop();
        active_channel_start = channel_start;
        if (path.empty()) return;

        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        if (![[NSFileManager defaultManager] fileExistsAtPath:url.path]) return;

        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetPreferPreciseDurationAndTimingKey: @NO}];
        AVPlayerItem* item = [AVPlayerItem playerItemWithAsset:asset];
        if (@available(macOS 10.12, *)) {
            item.preferredForwardBufferDuration = 2.0;
        }
        AVPlayer* p = [AVPlayer playerWithPlayerItem:item];
        p.automaticallyWaitsToMinimizeStalling = NO;
        [p play];
        player = p;
        active_path = path;
    }

    void stop() {
        if (player) {
            [player pause];
            [player replaceCurrentItemWithPlayerItem:nil];
            player = nil;
        }
        active_path.clear();
    }

    ~MacAudioPlaylistPlayer() { stop(); }
};

struct PreparedMacVideo {
    std::string path;
    AVURLAsset* asset = nil;
    double video_fps = 60.0;
    uint32_t video_width = 0;
    uint32_t video_height = 0;
    bool prefers_10bit = false;
    bool valid = false;
};

PreparedMacVideo prepare_video_asset_background(const std::string& path, bool enable_10bit) {
    PreparedMacVideo out{};
    out.path = path;
    @autoreleasepool {
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        if (![[NSFileManager defaultManager] fileExistsAtPath:url.path]) return out;

        // Instant constant-time moov header open even on 50 GB+ ProRes / HEVC / network files!
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetPreferPreciseDurationAndTimingKey: @NO}];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray<AVAssetTrack*>* vtracks = [asset tracksWithMediaType:AVMediaTypeVideo];
#pragma clang diagnostic pop
        if (vtracks.count > 0) {
            AVAssetTrack* trk = vtracks[0];
            out.video_fps = trk.nominalFrameRate > 0.0f ? static_cast<double>(trk.nominalFrameRate) : 60.0;
            const CGSize nat = trk.naturalSize;
            out.video_width = static_cast<uint32_t>(std::abs(nat.width));
            out.video_height = static_cast<uint32_t>(std::abs(nat.height));
            if (enable_10bit && trk.formatDescriptions.count > 0) {
                CMFormatDescriptionRef fdesc = (__bridge CMFormatDescriptionRef)trk.formatDescriptions[0];
                const FourCharCode codec = CMFormatDescriptionGetMediaSubType(fdesc);
                if (codec == kCMVideoCodecType_HEVC || codec == kCMVideoCodecType_AppleProRes422 ||
                    codec == kCMVideoCodecType_AppleProRes422HQ || codec == kCMVideoCodecType_AppleProRes4444) {
                    out.prefers_10bit = true;
                }
            }
        }
        out.asset = asset;
        out.valid = (asset != nil);
    }
    return out;
}

struct ZeroCopyVideoPlayerMac {
    AVQueuePlayer* player = nil;
    AVPlayerLooper* looper = nil;
    AVPlayerItemVideoOutput* video_output = nil;
    CVMetalTextureCacheRef texture_cache = nullptr;
    CVMetalTextureRef current_cv_y = nullptr;
    CVMetalTextureRef current_cv_uv = nullptr;
    MetalVideoFrame current_frame{};
    std::string active_path;
    double video_fps = 0.0;
    uint32_t video_width = 0;
    uint32_t video_height = 0;
    bool is_10bit_p010 = false;
    bool prefer_10bit = true;

    void init(id<MTLDevice> device) {
        if (texture_cache) { CFRelease(texture_cache); texture_cache = nullptr; }
        if (device) {
            CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device, nullptr, &texture_cache);
        }
    }

    void stop() {
        if (player) {
            [player pause];
            [player removeAllItems];
        }
        looper = nil;
        video_output = nil;
        player = nil;
        current_frame = MetalVideoFrame{};
        if (current_cv_y) { CFRelease(current_cv_y); current_cv_y = nullptr; }
        if (current_cv_uv) { CFRelease(current_cv_uv); current_cv_uv = nullptr; }
        if (texture_cache) {
            CVMetalTextureCacheFlush(texture_cache, 0);
        }
        active_path.clear();
        video_fps = 0.0;
        video_width = 0;
        video_height = 0;
        is_10bit_p010 = false;
    }

    bool attach_prepared(id<MTLDevice> dev, const PreparedMacVideo& prep, bool enable_10bit) {
        stop();
        if (!prep.valid || !prep.asset) return false;
        if (!texture_cache && dev) {
            init(dev);
        }
        prefer_10bit = enable_10bit;
        video_fps = prep.video_fps;
        video_width = prep.video_width;
        video_height = prep.video_height;

        AVPlayerItem* item = [AVPlayerItem playerItemWithAsset:prep.asset];
        // Bound forward RAM read-ahead to 2 seconds so 50–100 GB 4K/8K videos never hoard Unified Memory!
        if (@available(macOS 10.12, *)) {
            item.preferredForwardBufferDuration = 2.0;
        }
        item.canUseNetworkResourcesForLiveStreamingWhilePaused = NO;

        // Native Apple Media Engine bi-planar P010 (10-bit HDR) or NV12 (8-bit 420v) with IOSurface + Metal zero-copy!
        const OSType reqFmt = (enable_10bit && prep.prefers_10bit)
            ? kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange
            : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
        NSDictionary* attrs = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey: @(reqFmt),
            (NSString*)kCVPixelBufferMetalCompatibilityKey: @YES,
            (NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}
        };
        video_output = [[AVPlayerItemVideoOutput alloc] initWithPixelBufferAttributes:attrs];
        video_output.suppressesPlayerRendering = YES;
        [item addOutput:video_output];

        player = [AVQueuePlayer queuePlayerWithItems:@[]];
        player.muted = YES;
        player.automaticallyWaitsToMinimizeStalling = NO;
        looper = [AVPlayerLooper playerLooperWithPlayer:player templateItem:item];
        [player play];
        active_path = prep.path;
        return true;
    }

    bool load_looping_video(id<MTLDevice> dev, const std::string& path, bool enable_10bit = true) {
        const PreparedMacVideo prep = prepare_video_asset_background(path, enable_10bit);
        return attach_prepared(dev, prep, enable_10bit);
    }

    MetalVideoFrame acquire_current_frame() {
        if (!player || !video_output || !texture_cache) return current_frame;
        const CMTime now = [video_output itemTimeForHostTime:CACurrentMediaTime()];
        if ([video_output hasNewPixelBufferForItemTime:now]) {
            CVPixelBufferRef pb = [video_output copyPixelBufferForItemTime:now itemTimeForDisplay:nullptr];
            if (pb) {
                const OSType fmt = CVPixelBufferGetPixelFormatType(pb);
                const bool is_p010 =
                    (fmt == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange ||
                     fmt == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange);
                const bool is_nv12 =
                    (fmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
                     fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange);
                if (is_nv12 || is_p010) {
                    const size_t yW = CVPixelBufferGetWidthOfPlane(pb, 0);
                    const size_t yH = CVPixelBufferGetHeightOfPlane(pb, 0);
                    const size_t uvW = CVPixelBufferGetWidthOfPlane(pb, 1);
                    const size_t uvH = CVPixelBufferGetHeightOfPlane(pb, 1);
                    const MTLPixelFormat yFmt = is_p010 ? MTLPixelFormatR16Unorm : MTLPixelFormatR8Unorm;
                    const MTLPixelFormat uvFmt = is_p010 ? MTLPixelFormatRG16Unorm : MTLPixelFormatRG8Unorm;
                    CVMetalTextureRef cvY = nullptr;
                    CVMetalTextureRef cvUV = nullptr;
                    const CVReturn r0 = CVMetalTextureCacheCreateTextureFromImage(
                        kCFAllocatorDefault, texture_cache, pb, nullptr, yFmt, yW, yH, 0, &cvY);
                    const CVReturn r1 = CVMetalTextureCacheCreateTextureFromImage(
                        kCFAllocatorDefault, texture_cache, pb, nullptr, uvFmt, uvW, uvH, 1, &cvUV);
                    if (r0 == kCVReturnSuccess && r1 == kCVReturnSuccess && cvY && cvUV) {
                        if (current_cv_y) CFRelease(current_cv_y);
                        if (current_cv_uv) CFRelease(current_cv_uv);
                        current_cv_y = cvY;
                        current_cv_uv = cvUV;
                        video_width = static_cast<uint32_t>(yW);
                        video_height = static_cast<uint32_t>(yH);
                        is_10bit_p010 = is_p010;
                        current_frame = MetalVideoFrame{ CVMetalTextureGetTexture(cvY), CVMetalTextureGetTexture(cvUV), true };
                    } else {
                        if (cvY) CFRelease(cvY);
                        if (cvUV) CFRelease(cvUV);
                    }
                } else {
                    const size_t w = CVPixelBufferGetWidth(pb);
                    const size_t h = CVPixelBufferGetHeight(pb);
                    CVMetalTextureRef cvTex = nullptr;
                    const CVReturn rc = CVMetalTextureCacheCreateTextureFromImage(
                        kCFAllocatorDefault, texture_cache, pb, nullptr, MTLPixelFormatBGRA8Unorm, w, h, 0, &cvTex);
                    if (rc == kCVReturnSuccess && cvTex) {
                        if (current_cv_y) CFRelease(current_cv_y);
                        if (current_cv_uv) { CFRelease(current_cv_uv); current_cv_uv = nullptr; }
                        current_cv_y = cvTex;
                        video_width = static_cast<uint32_t>(w);
                        video_height = static_cast<uint32_t>(h);
                        is_10bit_p010 = false;
                        current_frame = MetalVideoFrame{ CVMetalTextureGetTexture(cvTex), nil, false };
                    }
                }
                CVPixelBufferRelease(pb);
                CVMetalTextureCacheFlush(texture_cache, 0);
            }
        }
        return current_frame;
    }

    ~ZeroCopyVideoPlayerMac() {
        stop();
        if (texture_cache) CFRelease(texture_cache);
    }
};

struct PrezentRenderer {
    PrezentEngine* core = nullptr;
    std::vector<EnumeratedMetalDevice> adapters;
    int32_t active_adapter_index = 0;
    PrezentGpuAdapterInfo active_gpu{};
    std::string backend_name_cache = "Metal + Apple Media Engine (Zero-Copy)";

    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLRenderPipelineState> backdrop_pso = nil;
    id<MTLRenderPipelineState> blit_pso = nil;
    id<MTLRenderPipelineState> nv12_pso = nil;
    id<MTLSamplerState> linear_sampler = nil;
    dispatch_semaphore_t in_flight_sem = nil;

    __weak CAMetalLayer* preview_layer = nil;
    uint32_t preview_w = 1280;
    uint32_t preview_h = 720;

    NSWindow* audience_window = nil;
    CAMetalLayer* audience_layer = nil;

    // Zero-copy Syphon / IOSurface shared broadcast texture
    IOSurfaceRef syphon_iosurface = nullptr;
    id<MTLTexture> syphon_texture = nil;

    // Live Camera Capture (Layer 2) & Multi-Channel Audio Playlist Player
    PrezentCameraCaptureDelegate* camera_capture = nil;
    bool camera_active = false;
    MacAudioPlaylistPlayer audio_player;

    // Zero-Copy Apple Media Engine Program Recorder & Screen Warp/Edge Blend
    MacProgramRecorder program_recorder;
    PrezentScreenWarpConfig cached_warp{};

    // NDI Livestream alpha buffer
    std::vector<uint8_t> ndi_stream_rgba;
    uint64_t ndi_pushed_revision = 0;

    ZeroCopyVideoPlayerMac video_player;
    id<MTLTexture> still_bg_tex = nil;
    uint32_t still_bg_w = 0;
    uint32_t still_bg_h = 0;
    bool still_bg_is_ycocg = false;
    bool still_bg_subsampled = false;
    uint64_t cached_media_revision = 0;

    // Bounded 128 MB VRAM LRU cache for decoded high-res still images & HAP frames
    struct CachedStillEntry {
        LoadedStillTexture tex;
        int64_t mtime_ns = 0;
        uint64_t last_used = 0;
    };
    static constexpr size_t kStillCacheMaxBytes = 128ULL * 1024ULL * 1024ULL;
    std::unordered_map<std::string, CachedStillEntry> still_cache;
    size_t still_cache_bytes = 0;
    uint64_t still_cache_tick = 0;

    // Non-blocking background media loader (prevents UI/live hitches on 50 GB videos or 100 MP images!)
    dispatch_queue_t media_loader_queue = nil;
    std::atomic<uint64_t> media_load_gen{0};
    std::atomic<bool> media_load_in_flight{false};
    std::mutex pending_media_mutex;
    bool has_pending_still = false;
    uint64_t pending_still_gen = 0;
    std::string pending_still_path;
    int64_t pending_still_mtime_ns = 0;
    LoadedStillTexture pending_still{};
    bool has_pending_video = false;
    uint64_t pending_video_gen = 0;
    PreparedMacVideo pending_video{};

    static int64_t file_mtime_ns(const std::string& path) {
        std::error_code ec;
        const auto ft = std::filesystem::last_write_time(path, ec);
        if (ec) return 0;
        return static_cast<int64_t>(ft.time_since_epoch().count());
    }

    bool still_cache_lookup(const std::string& path, LoadedStillTexture& out) {
        auto it = still_cache.find(path);
        if (it == still_cache.end()) return false;
        const int64_t mt = file_mtime_ns(path);
        if (mt != 0 && it->second.mtime_ns != mt) {
            still_cache_bytes -= std::min(still_cache_bytes, it->second.tex.vram_bytes);
            still_cache.erase(it);
            return false;
        }
        it->second.last_used = ++still_cache_tick;
        out = it->second.tex;
        return out.tex != nil;
    }

    void still_cache_insert(const std::string& path, int64_t mtime_ns, const LoadedStillTexture& tex) {
        if (!tex.tex || tex.vram_bytes == 0 || tex.vram_bytes > kStillCacheMaxBytes) return;
        if (auto existing = still_cache.find(path); existing != still_cache.end()) {
            still_cache_bytes -= std::min(still_cache_bytes, existing->second.tex.vram_bytes);
            still_cache.erase(existing);
        }
        while (!still_cache.empty() && (still_cache_bytes + tex.vram_bytes > kStillCacheMaxBytes || still_cache.size() >= 12)) {
            auto oldest = still_cache.begin();
            for (auto it = still_cache.begin(); it != still_cache.end(); ++it) {
                if (it->second.last_used < oldest->second.last_used) oldest = it;
            }
            still_cache_bytes -= std::min(still_cache_bytes, oldest->second.tex.vram_bytes);
            still_cache.erase(oldest);
        }
        still_cache[path] = CachedStillEntry{tex, mtime_ns, ++still_cache_tick};
        still_cache_bytes += tex.vram_bytes;
    }

    void still_cache_clear() {
        still_cache.clear();
        still_cache_bytes = 0;
    }

    void drain_media_loader() {
        media_load_gen.fetch_add(1, std::memory_order_acq_rel);
        media_load_in_flight.store(false, std::memory_order_release);
        if (media_loader_queue) {
            dispatch_sync(media_loader_queue, ^{});
        }
        std::lock_guard<std::mutex> lock(pending_media_mutex);
        has_pending_still = false;
        pending_still = LoadedStillTexture{};
        has_pending_video = false;
        pending_video = PreparedMacVideo{};
    }

    uint64_t cached_revision = 0;
    id<MTLTexture> prev_slide_tex = nil;
    id<MTLTexture> cached_slide_tex = nil;
    std::chrono::steady_clock::time_point transition_start{};
    float transition_duration_sec = 0.35f;

    // High-Refresh-Rate Video Config & Live Telemetry
    PrezentVideoPlaybackConfig video_config{0, 1, 1, 1, 1};
    double display_refresh_hz = 60.0;
    double measured_fps = 60.0;
    uint64_t total_frames = 0;
    uint64_t dropped_frames = 0;
    uint64_t fps_window_frames = 0;
    std::chrono::steady_clock::time_point fps_window_start = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_frame_time{};

    void record_frame_presented() {
        const auto now = std::chrono::steady_clock::now();
        if (total_frames > 0) {
            const double dt = std::chrono::duration<double>(now - last_frame_time).count();
            const double target_hz = video_config.target_refresh_hz > 0
                ? static_cast<double>(video_config.target_refresh_hz)
                : display_refresh_hz;
            const double budget = 1.0 / std::max(24.0, target_hz);
            if (dt > budget * 1.85 && dt < 0.5) {
                ++dropped_frames;
            }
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

    ~PrezentRenderer() {
        drain_media_loader();
        still_cache_clear();
        if (camera_capture) {
            [camera_capture stopCapture];
            camera_capture = nil;
        }
        syphon_texture = nil;
        if (syphon_iosurface) {
            CFRelease(syphon_iosurface);
            syphon_iosurface = nullptr;
        }
    }

    void init_syphon_surface(uint32_t w, uint32_t h) {
        syphon_texture = nil;
        if (syphon_iosurface) {
            CFRelease(syphon_iosurface);
            syphon_iosurface = nullptr;
        }
        if (!device) return;
        NSDictionary* props = @{
            (NSString*)kIOSurfaceWidth: @(w),
            (NSString*)kIOSurfaceHeight: @(h),
            (NSString*)kIOSurfaceBytesPerElement: @(4),
            (NSString*)kIOSurfacePixelFormat: @(kCVPixelFormatType_32BGRA)
        };
        syphon_iosurface = IOSurfaceCreate((__bridge CFDictionaryRef)props);
        if (syphon_iosurface) {
            MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                            width:w
                                                                                           height:h
                                                                                        mipmapped:NO];
            desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            syphon_texture = [device newTextureWithDescriptor:desc iosurface:syphon_iosurface plane:0];
        }
    }

    bool init_metal(int32_t requested_adapter_index = -1) {
        cached_warp.tr_x = 1.0f; cached_warp.br_x = 1.0f; cached_warp.br_y = 1.0f; cached_warp.bl_y = 1.0f;
        cached_warp.blend_gamma = 2.2f; cached_warp.led_crop_w = 1.0f; cached_warp.led_crop_h = 1.0f;

        drain_media_loader();
        still_cache_clear();
        if (!media_loader_queue) {
            dispatch_queue_attr_t qattr = dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0);
            media_loader_queue = dispatch_queue_create("com.prezent.media.loader", qattr);
        }
        if (camera_capture) {
            [camera_capture stopCapture];
            camera_capture = nil;
            camera_active = false;
        }
        video_player.stop();
        still_bg_tex = nil;
        still_bg_w = 0;
        still_bg_h = 0;
        still_bg_is_ycocg = false;
        still_bg_subsampled = false;
        prev_slide_tex = nil;
        cached_slide_tex = nil;
        cached_revision = 0;
        cached_media_revision = 0;

        adapters = enumerate_metal_devices();
        if (adapters.empty()) {
            std::fprintf(stderr, "[prezent_engine] No Metal GPU devices returned by MTLCopyAllDevices/MTLCreateSystemDefaultDevice.\n");
            return false;
        }

        int32_t chosen = 0;
        if (requested_adapter_index >= 0 && static_cast<size_t>(requested_adapter_index) < adapters.size()) {
            chosen = requested_adapter_index;
        }
        active_adapter_index = chosen;
        device = adapters[static_cast<size_t>(chosen)].device;
        if (!device) return false;

        for (size_t i = 0; i < adapters.size(); ++i) {
            adapters[i].info.is_active = (static_cast<int32_t>(i) == chosen) ? 1 : 0;
        }
        active_gpu = adapters[static_cast<size_t>(chosen)].info;
        backend_name_cache = std::string(active_gpu.backend) + " (" + active_gpu.name + ") + Media Engine NV12 + HAP";

        queue = [device newCommandQueue];
        if (!queue) {
            std::fprintf(stderr, "[prezent_engine] Failed to create MTLCommandQueue.\n");
            return false;
        }
        in_flight_sem = dispatch_semaphore_create(3);

        // Lazy-allocate video texture cache, AVCapture camera delegate & 8.3 MB Syphon IOSurface
        // ONLY when video/camera/recording actually activates -> faster cold launch & leaner RAM!
        program_recorder.init_device(device);

        // Load or create persistent Metal Binary Archive to skip GPU pipeline compilation on repeat launches!
        id<MTLBinaryArchive> binArchive = nil;
        NSURL* archiveUrl = nil;
        bool archiveLoadedFromDisk = false;
        if (@available(macOS 11.0, *)) {
            NSArray<NSURL*>* caches = [[NSFileManager defaultManager] URLsForDirectory:NSCachesDirectory inDomains:NSUserDomainMask];
            if (caches.count > 0) {
                NSURL* dir = [caches[0] URLByAppendingPathComponent:@"Prezent" isDirectory:YES];
                [[NSFileManager defaultManager] createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil];
                archiveUrl = [dir URLByAppendingPathComponent:@"metal_pipelines_v2.binarchive"];
                MTLBinaryArchiveDescriptor* archDesc = [[MTLBinaryArchiveDescriptor alloc] init];
                if ([[NSFileManager defaultManager] fileExistsAtPath:archiveUrl.path]) {
                    archDesc.url = archiveUrl;
                    archiveLoadedFromDisk = true;
                }
                NSError* archErr = nil;
                binArchive = [device newBinaryArchiveWithDescriptor:archDesc error:&archErr];
                if (!binArchive && archiveLoadedFromDisk) {
                    // Corrupted or GPU-driver-mismatched archive -> rebuild cleanly
                    archiveLoadedFromDisk = false;
                    archDesc.url = nil;
                    binArchive = [device newBinaryArchiveWithDescriptor:archDesc error:nil];
                }
            }
        }

        NSError* err = nil;
        NSString* src = [NSString stringWithUTF8String:kEmbeddedMetalShader];
        MTLCompileOptions* opts = [[MTLCompileOptions alloc] init];
        id<MTLLibrary> lib = [device newLibraryWithSource:src options:opts error:&err];
        if (!lib) {
            std::fprintf(stderr, "[prezent_engine] Metal shader compilation failed: %s\n",
                         err ? [[err localizedDescription] UTF8String] : "unknown");
            return false;
        }

        id<MTLFunction> vs = [lib newFunctionWithName:@"prezent_fullscreen_vs"];
        id<MTLFunction> fs_bg = [lib newFunctionWithName:@"prezent_backdrop_fs"];
        id<MTLFunction> fs_blit = [lib newFunctionWithName:@"prezent_layer_blit_fs"];
        id<MTLFunction> fs_nv12 = [lib newFunctionWithName:@"prezent_nv12_blit_fs"];

        MTLRenderPipelineDescriptor* bgDesc = [[MTLRenderPipelineDescriptor alloc] init];
        bgDesc.vertexFunction = vs;
        bgDesc.fragmentFunction = fs_bg;
        bgDesc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        if (binArchive) bgDesc.binaryArchives = @[binArchive];
        backdrop_pso = [device newRenderPipelineStateWithDescriptor:bgDesc error:&err];
        if (!backdrop_pso) return false;

        MTLRenderPipelineDescriptor* blitDesc = [[MTLRenderPipelineDescriptor alloc] init];
        blitDesc.vertexFunction = vs;
        blitDesc.fragmentFunction = fs_blit;
        blitDesc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        blitDesc.colorAttachments[0].blendingEnabled = YES;
        blitDesc.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
        blitDesc.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
        blitDesc.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
        blitDesc.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        blitDesc.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
        blitDesc.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        if (binArchive) blitDesc.binaryArchives = @[binArchive];
        blit_pso = [device newRenderPipelineStateWithDescriptor:blitDesc error:&err];
        if (!blit_pso) return false;

        MTLRenderPipelineDescriptor* nv12Desc = [blitDesc copy];
        nv12Desc.fragmentFunction = fs_nv12;
        if (binArchive) nv12Desc.binaryArchives = @[binArchive];
        nv12_pso = [device newRenderPipelineStateWithDescriptor:nv12Desc error:&err];
        if (!nv12_pso) return false;

        // Persist newly compiled binary archive asynchronously so future launches skip PSO compile
        if (binArchive && archiveUrl && !archiveLoadedFromDisk) {
            if (@available(macOS 11.0, *)) {
                [binArchive addRenderPipelineFunctionsWithDescriptor:bgDesc error:nil];
                [binArchive addRenderPipelineFunctionsWithDescriptor:blitDesc error:nil];
                [binArchive addRenderPipelineFunctionsWithDescriptor:nv12Desc error:nil];
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                    [binArchive serializeToURL:archiveUrl error:nil];
                });
            }
        }

        MTLSamplerDescriptor* sDesc = [[MTLSamplerDescriptor alloc] init];
        sDesc.minFilter = MTLSamplerMinMagFilterLinear;
        sDesc.magFilter = MTLSamplerMinMagFilterLinear;
        sDesc.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sDesc.tAddressMode = MTLSamplerAddressModeClampToEdge;
        linear_sampler = [device newSamplerStateWithDescriptor:sDesc];

        display_refresh_hz = detect_macos_display_refresh_hz(audience_window);
        if (CAMetalLayer* prev = preview_layer) configure_metal_layer(prev, device, &video_config);
        if (audience_layer) configure_metal_layer(audience_layer, device, &video_config);
        return true;
    }

    void consume_pending_async_media() {
        LoadedStillTexture ready_still{};
        std::string ready_still_path;
        int64_t ready_still_mtime = 0;
        bool apply_still = false;

        PreparedMacVideo ready_video{};
        bool apply_video = false;

        const uint64_t cur_gen = media_load_gen.load(std::memory_order_acquire);
        {
            std::lock_guard<std::mutex> lock(pending_media_mutex);
            if (has_pending_still) {
                if (pending_still_gen == cur_gen) {
                    ready_still = pending_still;
                    ready_still_path = std::move(pending_still_path);
                    ready_still_mtime = pending_still_mtime_ns;
                    apply_still = true;
                }
                pending_still = LoadedStillTexture{};
                has_pending_still = false;
            }
            if (has_pending_video) {
                if (pending_video_gen == cur_gen) {
                    ready_video = pending_video;
                    apply_video = true;
                }
                pending_video = PreparedMacVideo{};
                has_pending_video = false;
            }
        }

        if (apply_still) {
            still_bg_tex = ready_still.tex;
            still_bg_w = ready_still.width;
            still_bg_h = ready_still.height;
            still_bg_is_ycocg = ready_still.is_ycocg;
            still_bg_subsampled = ready_still.subsampled;
            if (ready_still.tex) {
                still_cache_insert(ready_still_path, ready_still_mtime, ready_still);
            }
            media_load_in_flight.store(false, std::memory_order_release);
        }
        if (apply_video) {
            if (ready_video.valid) {
                video_player.attach_prepared(device, ready_video, video_config.high_quality_10bit != 0);
            }
            media_load_in_flight.store(false, std::memory_order_release);
        }
    }

    void sync_media(const PrezentRenderSnapshot& snap) {
        consume_pending_async_media();
        if (snap.media_revision == cached_media_revision) return;
        cached_media_revision = snap.media_revision;
        const uint64_t gen = media_load_gen.fetch_add(1, std::memory_order_acq_rel) + 1;
        media_load_in_flight.store(false, std::memory_order_release);

        const std::string path(snap.active_media_path);
        still_bg_tex = nil;
        still_bg_w = 0;
        still_bg_h = 0;
        still_bg_is_ycocg = false;
        still_bg_subsampled = false;
        video_player.stop();
        if (path.empty() || !device) return;

        const bool is_hap = has_extension(path, {".hap"});
        const bool is_video = has_extension(path, {".mp4", ".mov", ".m4v", ".mxf", ".ts", ".mkv", ".avi"});
        const bool is_image = has_extension(path, {".png", ".jpg", ".jpeg", ".heic", ".heif", ".webp", ".tif", ".tiff", ".bmp", ".gif", ".dng", ".cr2", ".nef", ".arw"});

        if (is_hap || is_image) {
            // Instant 0 ms LRU cache hit for recently visited graphic slides!
            LoadedStillTexture hit{};
            if (still_cache_lookup(path, hit)) {
                still_bg_tex = hit.tex;
                still_bg_w = hit.width;
                still_bg_h = hit.height;
                still_bg_is_ycocg = hit.is_ycocg;
                still_bg_subsampled = hit.subsampled;
                return;
            }
            // Asynchronous hardware-subsampled decode off the main/render thread!
            media_load_in_flight.store(true, std::memory_order_release);
            id<MTLDevice> dev = device;
            const std::string path_copy = path;
            dispatch_async(media_loader_queue, ^{
                if (this->media_load_gen.load(std::memory_order_acquire) != gen) return;
                const int64_t mt = file_mtime_ns(path_copy);
                LoadedStillTexture loaded = is_hap
                    ? load_hap_frame_file(dev, path_copy)
                    : load_still_image_texture(dev, path_copy);
                std::lock_guard<std::mutex> lock(this->pending_media_mutex);
                if (this->media_load_gen.load(std::memory_order_acquire) == gen) {
                    this->pending_still = loaded;
                    this->pending_still_path = path_copy;
                    this->pending_still_mtime_ns = mt;
                    this->pending_still_gen = gen;
                    this->has_pending_still = true;
                }
            });
        } else if (is_video) {
            // Asynchronous constant-time moov header open + 10-bit codec probe for multi-GB 4K/8K videos!
            media_load_in_flight.store(true, std::memory_order_release);
            const std::string path_copy = path;
            const bool want_10bit = (video_config.high_quality_10bit != 0);
            dispatch_async(media_loader_queue, ^{
                if (this->media_load_gen.load(std::memory_order_acquire) != gen) return;
                PreparedMacVideo prep = prepare_video_asset_background(path_copy, want_10bit);
                std::lock_guard<std::mutex> lock(this->pending_media_mutex);
                if (this->media_load_gen.load(std::memory_order_acquire) == gen) {
                    this->pending_video = prep;
                    this->pending_video_gen = gen;
                    this->has_pending_video = true;
                }
            });
        }
    }

    void sync_broadcast_and_audio(const PrezentRenderSnapshot& snap) {
        PrezentBroadcastStatus bstatus{};
        if (prezent_get_broadcast_status(core, &bstatus) != PREZENT_OK) return;

        audio_player.sync(bstatus.active_audio_track_path, bstatus.active_audio_channel_start);

        const bool want_camera = (bstatus.live_video_input_enabled != 0);
        if (want_camera && !camera_active) {
            if (!camera_capture && device) {
                camera_capture = [[PrezentCameraCaptureDelegate alloc] initWithMetalDevice:device];
            }
            if (camera_capture) {
                camera_active = [camera_capture startCapture];
            }
        } else if (!want_camera && camera_active && camera_capture) {
            [camera_capture stopCapture];
            camera_active = false;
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
            if (prod.is_recording && program_recorder.active_path != prod.recording_path) {
                if (!syphon_texture) init_syphon_surface(1920, 1080);
                program_recorder.start(prod.recording_path, prod.video_bitrate_kbps, prod.use_hevc != 0);
            } else if (!prod.is_recording && !program_recorder.active_path.empty()) {
                program_recorder.stop();
            }
        }
    }

    void encode_composite_pass(
        id<MTLCommandBuffer> cmd,
        id<MTLTexture> target_tex,
        const PrezentRenderSnapshot& snap,
        const MetalVideoFrame& camera_frame,
        const MetalVideoFrame& media_frame,
        bool media_is_ycocg,
        float alpha_t) {
        if (!cmd || !target_tex) return;

        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = target_tex;
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = snap.transparent_background
            ? MTLClearColorMake(0.0, 0.0, 0.0, 0.0)
            : MTLClearColorMake(0.0, 0.0, 0.0, 1.0);

        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rp];

        LayerUniforms u{};
        apply_warp_uniforms(u, cached_warp);

        // Layer 1: Screen Color Backdrop (with GPU Corner-Pin Warp, LED Crop & 4-Edge Gamma Blend)
        if (!snap.transparent_background && (snap.active_layers_mask & PREZENT_LAYER_SCREEN_COLOR) != 0) {
            u.tint[0] = snap.bg_r; u.tint[1] = snap.bg_g; u.tint[2] = snap.bg_b; u.tint[3] = snap.bg_a;
            u.opacity = 1.0f;
            u.is_blackout = snap.is_blackout ? 1.0f : 0.0f;
            u.color_mode = 0.0f;

            [enc setRenderPipelineState:backdrop_pso];
            [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }

        auto draw_video_frame = [&](const MetalVideoFrame& vf, bool is_ycocg) {
            if (!vf.y_or_bgra) return;
            u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
            u.opacity = 1.0f;
            u.color_mode = is_ycocg ? 1.0f : 0.0f;
            if (vf.is_nv12 && vf.uv) {
                [enc setRenderPipelineState:nv12_pso];
                [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
                [enc setFragmentTexture:vf.y_or_bgra atIndex:0];
                [enc setFragmentTexture:vf.uv atIndex:1];
                [enc setFragmentSamplerState:linear_sampler atIndex:0];
                [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            } else {
                [enc setRenderPipelineState:blit_pso];
                [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
                [enc setFragmentTexture:vf.y_or_bgra atIndex:0];
                [enc setFragmentSamplerState:linear_sampler atIndex:0];
                [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
        };

        // Layer 2: Live Video Input (AVCaptureSession Zero-Copy Apple Media Engine NV12 / BGRA)
        if (!snap.is_blackout && camera_frame.y_or_bgra && (snap.active_layers_mask & PREZENT_LAYER_VIDEO_INPUT) != 0) {
            draw_video_frame(camera_frame, false);
        }

        // Layer 3: Zero-Copy Hardware NV12 Video / HAP BC1/BC3/YCoCg / Still Media Background
        if (!snap.is_blackout && media_frame.y_or_bgra && (snap.active_layers_mask & PREZENT_LAYER_MEDIA) != 0) {
            draw_video_frame(media_frame, media_is_ycocg);
        }

        // Layers 4-8: Deterministic Slide, Announcements, Props, Messages & Mask (smooth GPU crossfade)
        if (!snap.is_blackout) {
            u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
            u.color_mode = 0.0f;
            if (prev_slide_tex && alpha_t < 0.999f) {
                u.opacity = 1.0f - alpha_t;
                [enc setRenderPipelineState:blit_pso];
                [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
                [enc setFragmentTexture:prev_slide_tex atIndex:0];
                [enc setFragmentSamplerState:linear_sampler atIndex:0];
                [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
            if (cached_slide_tex) {
                u.opacity = alpha_t;
                [enc setRenderPipelineState:blit_pso];
                [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
                [enc setFragmentTexture:cached_slide_tex atIndex:0];
                [enc setFragmentSamplerState:linear_sampler atIndex:0];
                [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
        }

        [enc endEncoding];
    }

    void render_to_layer(
        CAMetalLayer* layer,
        const PrezentRenderSnapshot& snap,
        const MetalVideoFrame& camera_frame,
        const MetalVideoFrame& media_frame,
        bool media_is_ycocg,
        float alpha_t) {
        if (!layer || !device || !queue) return;
        dispatch_semaphore_wait(in_flight_sem, DISPATCH_TIME_FOREVER);

        id<CAMetalDrawable> drawable = [layer nextDrawable];
        if (!drawable) {
            dispatch_semaphore_signal(in_flight_sem);
            return;
        }

        id<MTLCommandBuffer> cmd = [queue commandBuffer];
        dispatch_semaphore_t sem = in_flight_sem;
        [cmd addCompletedHandler:^(__unused id<MTLCommandBuffer> cb) {
            dispatch_semaphore_signal(sem);
        }];

        encode_composite_pass(cmd, drawable.texture, snap, camera_frame, media_frame, media_is_ycocg, alpha_t);
        [cmd presentDrawable:drawable];
        [cmd commit];
    }
};

extern "C" {

PrezentRenderer* prezent_render_create(PrezentEngine* core) {
    if (!core) return nullptr;
    auto renderer = std::make_unique<PrezentRenderer>();
    renderer->core = core;
    if (!renderer->init_metal(-1)) return nullptr;
    return renderer.release();
}

void prezent_render_destroy(PrezentRenderer* renderer) {
    if (!renderer) return;
    if (renderer->audience_window) {
        NSWindow* win = renderer->audience_window;
        dispatch_async(dispatch_get_main_queue(), ^{
            [win orderOut:nil];
        });
    }
    delete renderer;
}

const char* prezent_render_backend_name(const PrezentRenderer* renderer) {
    if (!renderer) return "Metal + Apple Media Engine (Zero-Copy)";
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
    return renderer->init_metal(adapter_index) ? PREZENT_OK : PREZENT_ERR_IO;
}

PrezentStatus prezent_render_attach_preview_surface(
    PrezentRenderer* renderer,
    void* native_surface_handle,
    uint32_t width,
    uint32_t height) {
    if (!renderer || !native_surface_handle) return PREZENT_ERR_INVALID_ARG;
    CAMetalLayer* layer = (__bridge CAMetalLayer*)native_surface_handle;
    CAMetalLayer* existing = renderer->preview_layer;
    // Only reconfigure CAMetalLayer when layer or device changes — avoids flushing drawables mid-transition!
    if (existing != layer || layer.device != renderer->device) {
        configure_metal_layer(layer, renderer->device, &renderer->video_config);
        renderer->preview_layer = layer;
    }
    if (width > 0 && height > 0 && (renderer->preview_w != width || renderer->preview_h != height ||
                                    static_cast<uint32_t>(layer.drawableSize.width) != width ||
                                    static_cast<uint32_t>(layer.drawableSize.height) != height)) {
        layer.drawableSize = CGSizeMake(width, height);
        renderer->preview_w = width;
        renderer->preview_h = height;
    }
    return PREZENT_OK;
}

PrezentStatus prezent_render_open_audience_output(
    PrezentRenderer* renderer,
    int32_t display_index) {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;

    NSArray<NSScreen*>* screens = [NSScreen screens];
    if (screens.count == 0) return PREZENT_ERR_NOT_FOUND;

    NSUInteger idx = (display_index >= 0 && static_cast<NSUInteger>(display_index) < screens.count)
        ? static_cast<NSUInteger>(display_index)
        : (screens.count > 1 ? 1 : 0);

    NSScreen* screen = screens[idx];
    NSRect frame = screen.frame;

    if (!renderer->audience_window) {
        NSWindow* win = [[NSWindow alloc] initWithContentRect:frame
                                                    styleMask:NSWindowStyleMaskBorderless
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        win.level = CGShieldingWindowLevel();
        win.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
                                 NSWindowCollectionBehaviorFullScreenAuxiliary |
                                 NSWindowCollectionBehaviorStationary;
        win.backgroundColor = [NSColor blackColor];
        win.opaque = YES;
        win.hasShadow = NO;

        NSView* content = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
        content.wantsLayer = YES;
        CAMetalLayer* layer = [CAMetalLayer layer];
        configure_metal_layer(layer, renderer->device, &renderer->video_config);
        layer.frame = content.bounds;
        layer.contentsScale = screen.backingScaleFactor;
        content.layer = layer;
        win.contentView = content;

        renderer->audience_window = win;
        renderer->audience_layer = layer;
    }

    [renderer->audience_window setFrame:frame display:YES];
    [renderer->audience_window orderFrontRegardless];
    return prezent_render_present_frame(renderer);
}

PrezentStatus prezent_render_close_audience_output(PrezentRenderer* renderer) {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    if (renderer->audience_window) {
        [renderer->audience_window orderOut:nil];
        renderer->audience_window = nil;
        renderer->audience_layer = nil;
    }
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
    renderer->display_refresh_hz = detect_macos_display_refresh_hz(renderer->audience_window);
    if (CAMetalLayer* prev = renderer->preview_layer) {
        configure_metal_layer(prev, renderer->device, &renderer->video_config);
    }
    if (renderer->audience_layer) {
        configure_metal_layer(renderer->audience_layer, renderer->device, &renderer->video_config);
    }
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
    t.dropped_frames = renderer->dropped_frames;
    t.vsync_locked = renderer->video_config.vsync_enabled ? 1 : 0;
    t.is_10bit_pipeline = (renderer->video_config.high_quality_10bit && renderer->video_player.is_10bit_p010) ? 1 : 0;
    t.hw_decode_active = (renderer->video_config.hw_video_decode && renderer->active_gpu.supports_hw_video_decode) ? 1 : 0;
    const char* pix = "BGRA8";
    if (renderer->still_bg_tex && renderer->still_bg_is_ycocg) {
        pix = "HAP Q GPU";
    } else if (renderer->still_bg_tex && renderer->still_bg_subsampled) {
        pix = "RGBA8 Subsampled GPU";
    } else if (renderer->video_player.is_10bit_p010) {
        pix = "P010 10-bit HDR";
    } else if (!renderer->video_player.active_path.empty()) {
        pix = "NV12 Zero-Copy";
    }
    std::snprintf(t.pixel_format, sizeof(t.pixel_format), "%s", pix);
    std::snprintf(t.pacer_mode, sizeof(t.pacer_mode), "%s",
                  renderer->video_config.vsync_enabled ? "CVDisplayLink VSync (Triple-Buf)" : "Metal Immediate Low-Latency");
    *out_telemetry = t;
    return PREZENT_OK;
}

bool prezent_render_needs_continuous_present(const PrezentRenderer* renderer) {
    if (!renderer) return false;
    if (renderer->media_load_in_flight.load(std::memory_order_acquire)) return true;
    if (!renderer->video_player.active_path.empty()) return true;
    if (renderer->camera_active) return true;
    if (renderer->prev_slide_tex != nil) return true;
    if (renderer->program_recorder.is_ready()) return true;
    return false;
}

PrezentStatus prezent_render_present_frame(PrezentRenderer* renderer) {
    if (!renderer || !renderer->core) return PREZENT_ERR_INVALID_ARG;
    PrezentRenderSnapshot snap{};
    if (prezent_get_render_snapshot(renderer->core, &snap) != PREZENT_OK) {
        return PREZENT_ERR_INVALID_ARG;
    }

    renderer->sync_media(snap);
    renderer->sync_broadcast_and_audio(snap);

    if (snap.frame_revision != renderer->cached_revision) {
        id<MTLTexture> previous = renderer->cached_slide_tex;
        renderer->cached_slide_tex = rasterize_slide_overlay(renderer->core, renderer->device, snap, 1920, 1080);
        renderer->cached_revision = snap.frame_revision;
        if (snap.transition_duration_ms == 0 || previous == nil) {
            renderer->prev_slide_tex = nil;
            renderer->transition_duration_sec = 0.0f;
        } else {
            renderer->prev_slide_tex = previous;
            renderer->transition_duration_sec = static_cast<float>(snap.transition_duration_ms) / 1000.0f;
            renderer->transition_start = std::chrono::steady_clock::now();
        }
    }

    float alpha_t = 1.0f;
    if (renderer->prev_slide_tex && renderer->transition_duration_sec > 0.001f) {
        const float elapsed = std::chrono::duration<float>(
            std::chrono::steady_clock::now() - renderer->transition_start).count();
        const float lin = std::clamp(elapsed / renderer->transition_duration_sec, 0.0f, 1.0f);
        // Smoothstep S-curve for silky broadcast dissolve
        alpha_t = lin * lin * (3.0f - 2.0f * lin);
        if (lin >= 1.0f) {
            renderer->prev_slide_tex = nil;
            alpha_t = 1.0f;
        }
    } else {
        renderer->prev_slide_tex = nil;
    }

    const MetalVideoFrame camera_frame = renderer->camera_active
        ? [renderer->camera_capture currentFrame]
        : MetalVideoFrame{};
    const MetalVideoFrame media_frame = renderer->still_bg_tex
        ? MetalVideoFrame{ renderer->still_bg_tex, nil, false }
        : renderer->video_player.acquire_current_frame();
    const bool media_is_ycocg = renderer->still_bg_tex ? renderer->still_bg_is_ycocg : false;

    @autoreleasepool {
        if (CAMetalLayer* prev = renderer->preview_layer) {
            renderer->render_to_layer(prev, snap, camera_frame, media_frame, media_is_ycocg, alpha_t);
        }
        if (renderer->audience_layer) {
            renderer->render_to_layer(renderer->audience_layer, snap, camera_frame, media_frame, media_is_ycocg, alpha_t);
        }

        // Render full 8-layer GPU composite into zero-copy IOSurface (Syphon) AND Apple Media Engine recorder!
        if (renderer->syphon_texture && renderer->queue) {
            id<MTLCommandBuffer> offCmd = [renderer->queue commandBuffer];
            renderer->encode_composite_pass(offCmd, renderer->syphon_texture, snap, camera_frame, media_frame, media_is_ycocg, alpha_t);

            CVPixelBufferRef recPb = nullptr;
            CVMetalTextureRef recCvTex = nullptr;
            id<MTLTexture> recMtlTex = nil;
            const bool recording_frame = renderer->program_recorder.is_ready() &&
                renderer->program_recorder.acquire_gpu_render_target(&recPb, &recCvTex, &recMtlTex);
            if (recording_frame) {
                renderer->encode_composite_pass(offCmd, recMtlTex, snap, camera_frame, media_frame, media_is_ycocg, alpha_t);
            }
            [offCmd commit];
            if (recording_frame) {
                [offCmd waitUntilCompleted];
                if (renderer->program_recorder.commit_gpu_frame(recPb, recCvTex)) {
                    prezent_report_recorded_frame(renderer->core);
                }
            }
        }
        if (renderer->camera_active && renderer->camera_capture) {
            [renderer->camera_capture flushCache];
        }
    }
    renderer->record_frame_presented();
    return PREZENT_OK;
}

} // extern "C"
