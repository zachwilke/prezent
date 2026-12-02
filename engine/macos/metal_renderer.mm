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
#include <chrono>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

@interface PrezentCameraCaptureDelegate : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
- (instancetype)initWithMetalDevice:(id<MTLDevice>)device;
- (BOOL)startCapture;
- (void)stopCapture;
- (id<MTLTexture>)currentTexture;
@end

@implementation PrezentCameraCaptureDelegate {
    AVCaptureSession* _session;
    dispatch_queue_t _captureQueue;
    CVMetalTextureCacheRef _textureCache;
    CVMetalTextureRef _currentCvTex;
    id<MTLTexture> _currentMtlTex;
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
    _currentMtlTex = nil;
    if (_currentCvTex) {
        CFRelease(_currentCvTex);
        _currentCvTex = nullptr;
    }
    if (_textureCache) {
        CFRelease(_textureCache);
        _textureCache = nullptr;
    }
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
    output.videoSettings = @{
        (NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA)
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
    _currentMtlTex = nil;
    if (_currentCvTex) {
        CFRelease(_currentCvTex);
        _currentCvTex = nullptr;
    }
}

- (id<MTLTexture>)currentTexture {
    std::lock_guard<std::mutex> lock(_texMutex);
    return _currentMtlTex;
}

- (void)captureOutput:(AVCaptureOutput*)output
didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
       fromConnection:(AVCaptureConnection*)connection {
    (void)output;
    (void)connection;
    if (!_textureCache || !sampleBuffer) return;

    CVImageBufferRef imageBuf = CMSampleBufferGetImageBuffer(sampleBuffer);
    if (!imageBuf) return;

    const size_t w = CVPixelBufferGetWidth(imageBuf);
    const size_t h = CVPixelBufferGetHeight(imageBuf);
    CVMetalTextureRef cvTex = nullptr;
    const CVReturn rc = CVMetalTextureCacheCreateTextureFromImage(
        kCFAllocatorDefault,
        _textureCache,
        imageBuf,
        nullptr,
        MTLPixelFormatBGRA8Unorm,
        w,
        h,
        0,
        &cvTex);
    if (rc == kCVReturnSuccess && cvTex) {
        std::lock_guard<std::mutex> lock(_texMutex);
        if (_currentCvTex) CFRelease(_currentCvTex);
        _currentCvTex = cvTex;
        _currentMtlTex = CVMetalTextureGetTexture(cvTex);
    }
}

@end

namespace {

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
    float pad;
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
    float blend = compute_blend_mask(in.uv, u);
    return float4(c.rgb * u.tint.rgb * blend, c.a * u.opacity * blend);
}
)MSL";

struct LayerUniforms {
    float tint[4];
    float opacity;
    float time_sec;
    float is_blackout;
    float pad;
    float corners_top[4];
    float corners_bot[4];
    float blend_edges[4];
    float led_crop[4];
    float blend_gamma;
    float black_lift;
    float pad2[2];
};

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
    uint32_t height) {
    if (!device || width == 0 || height == 0 || (width % 4) != 0 || (height % 4) != 0) return nil;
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
    desc.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
    [tex replaceRegion:MTLRegionMake2D(0, 0, width, height)
           mipmapLevel:0
             withBytes:decoded.dxt_blocks.data()
           bytesPerRow:blocks_x * block_bytes];
    return tex;
}

id<MTLTexture> load_still_image_texture(id<MTLDevice> device, const std::string& path) {
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nil);
    if (!src) return nil;
    CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, nil);
    CFRelease(src);
    if (!img) return nil;

    const size_t w = CGImageGetWidth(img);
    const size_t h = CGImageGetHeight(img);
    const size_t bytes_per_row = w * 4;
    std::vector<uint8_t> pixels(bytes_per_row * h, 0);

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(
        pixels.data(),
        w,
        h,
        8,
        bytes_per_row,
        cs,
        static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) | static_cast<uint32_t>(kCGBitmapByteOrder32Big));
    CGColorSpaceRelease(cs);
    if (!ctx) {
        CGImageRelease(img);
        return nil;
    }
    CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), img);
    CGContextRelease(ctx);
    CGImageRelease(img);

    MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                    width:w
                                                                                   height:h
                                                                                mipmapped:NO];
    desc.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
    [tex replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:bytes_per_row];
    return tex;
}

id<MTLTexture> load_hap_frame_file(id<MTLDevice> device, const std::string& path) {
    // Raw single-frame .hap helper (4-byte width LE, 4-byte height LE, followed by raw HAP packet)
    std::ifstream f(path, std::ios::binary);
    if (!f) return nil;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12) return nil;
    const uint32_t w = static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
                       (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
    const uint32_t h = static_cast<uint32_t>(bytes[4]) | (static_cast<uint32_t>(bytes[5]) << 8) |
                       (static_cast<uint32_t>(bytes[6]) << 16) | (static_cast<uint32_t>(bytes[7]) << 24);
    return upload_hap_packet_to_metal(device, std::span<const uint8_t>(bytes.data() + 8, bytes.size() - 8), w, h);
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
    if (!has_any_overlay) {
        return nil;
    }

    if (core && prezent_has_deterministic_text_engine(core)) {
        const size_t bytes_per_row = static_cast<size_t>(width) * 4;
        std::vector<uint8_t> pixels(bytes_per_row * height, 0);
        if (prezent_render_styled_overlay_bitmap(
                core, &snap, width, height, pixels.data(), pixels.size()) == PREZENT_OK) {
            MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                            width:width
                                                                                           height:height
                                                                                        mipmapped:NO];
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
        pixels.mutableBytes,
        width,
        height,
        8,
        bytes_per_row,
        cs,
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
    desc.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
    [tex replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0 withBytes:pixels.bytes bytesPerRow:bytes_per_row];
    return tex;
}

} // namespace

struct MacProgramRecorder {
    AVAssetWriter* writer = nil;
    AVAssetWriterInput* input = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
    std::string active_path;
    int64_t frame_index = 0;
    uint32_t width = 1280;
    uint32_t height = 720;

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
            (NSString*)kCVPixelBufferHeightKey: @(height)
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

    bool append_rgba_frame(const std::vector<uint8_t>& rgba, uint32_t src_w, uint32_t src_h) {
        if (!writer || !input || !adaptor || !input.readyForMoreMediaData) return false;
        if (src_w != width || src_h != height || rgba.size() < static_cast<size_t>(width) * height * 4) return false;

        CVPixelBufferRef pb = nullptr;
        if (CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, adaptor.pixelBufferPool, &pb) != kCVReturnSuccess || !pb) {
            return false;
        }
        CVPixelBufferLockBaseAddress(pb, 0);
        uint8_t* dst = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(pb));
        const size_t stride = CVPixelBufferGetBytesPerRow(pb);
        for (uint32_t y = 0; y < height; ++y) {
            const uint8_t* srow = rgba.data() + static_cast<size_t>(y) * width * 4;
            uint8_t* drow = dst + static_cast<size_t>(y) * stride;
            for (uint32_t x = 0; x < width; ++x) {
                drow[x * 4 + 0] = srow[x * 4 + 2]; // B
                drow[x * 4 + 1] = srow[x * 4 + 1]; // G
                drow[x * 4 + 2] = srow[x * 4 + 0]; // R
                drow[x * 4 + 3] = 255;             // A
            }
        }
        CVPixelBufferUnlockBaseAddress(pb, 0);
        const CMTime pts = CMTimeMake(frame_index++, 30);
        const BOOL ok = [adaptor appendPixelBuffer:pb withPresentationTime:pts];
        CVPixelBufferRelease(pb);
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

    ~MacProgramRecorder() { stop(); }
};

struct MacAudioPlaylistPlayer {
    AVAudioPlayer* player = nil;
    std::string active_path;
    int32_t active_channel_start = 1;

    void sync(const std::string& path, int32_t channel_start) {
        if (path == active_path && channel_start == active_channel_start) return;
        stop();
        active_channel_start = channel_start;
        if (path.empty()) return;

        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        if (![[NSFileManager defaultManager] fileExistsAtPath:url.path]) return;

        NSError* err = nil;
        AVAudioPlayer* p = [[AVAudioPlayer alloc] initWithContentsOfURL:url error:&err];
        if (p && !err) {
            [p prepareToPlay];
            [p play];
            player = p;
            active_path = path;
        }
    }

    void stop() {
        if (player) {
            [player stop];
            player = nil;
        }
        active_path.clear();
    }

    ~MacAudioPlaylistPlayer() {
        stop();
    }
};

struct ZeroCopyVideoPlayerMac {
    AVQueuePlayer* player = nil;
    AVPlayerLooper* looper = nil;
    AVPlayerItemVideoOutput* video_output = nil;
    CVMetalTextureCacheRef texture_cache = nullptr;
    CVMetalTextureRef current_cv_tex = nullptr;
    id<MTLTexture> current_mtl_tex = nil;
    std::string active_path;

    void init(id<MTLDevice> device) {
        CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device, nullptr, &texture_cache);
    }

    void stop() {
        if (player) [player pause];
        looper = nil;
        video_output = nil;
        player = nil;
        current_mtl_tex = nil;
        if (current_cv_tex) {
            CFRelease(current_cv_tex);
            current_cv_tex = nullptr;
        }
        active_path.clear();
    }

    bool load_looping_video(const std::string& path) {
        stop();
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        if (![[NSFileManager defaultManager] fileExistsAtPath:url.path]) return false;

        AVAsset* asset = [AVURLAsset URLAssetWithURL:url options:nil];
        AVPlayerItem* item = [AVPlayerItem playerItemWithAsset:asset];
        NSDictionary* attrs = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
            (NSString*)kCVPixelBufferMetalCompatibilityKey: @YES
        };
        video_output = [[AVPlayerItemVideoOutput alloc] initWithPixelBufferAttributes:attrs];
        [item addOutput:video_output];

        player = [AVQueuePlayer queuePlayerWithItems:@[]];
        player.muted = YES;
        looper = [AVPlayerLooper playerLooperWithPlayer:player templateItem:item];
        [player play];
        active_path = path;
        return true;
    }

    id<MTLTexture> acquire_current_frame() {
        if (!player || !video_output || !texture_cache) return current_mtl_tex;
        const CMTime now = [video_output itemTimeForHostTime:CACurrentMediaTime()];
        if ([video_output hasNewPixelBufferForItemTime:now]) {
            CVPixelBufferRef pb = [video_output copyPixelBufferForItemTime:now itemTimeForDisplay:nullptr];
            if (pb) {
                const size_t w = CVPixelBufferGetWidth(pb);
                const size_t h = CVPixelBufferGetHeight(pb);
                CVMetalTextureRef cvTex = nullptr;
                const CVReturn rc = CVMetalTextureCacheCreateTextureFromImage(
                    kCFAllocatorDefault,
                    texture_cache,
                    pb,
                    nullptr,
                    MTLPixelFormatBGRA8Unorm,
                    w,
                    h,
                    0,
                    &cvTex);
                CVPixelBufferRelease(pb);
                if (rc == kCVReturnSuccess && cvTex) {
                    if (current_cv_tex) CFRelease(current_cv_tex);
                    current_cv_tex = cvTex;
                    current_mtl_tex = CVMetalTextureGetTexture(cvTex);
                }
            }
        }
        return current_mtl_tex;
    }

    ~ZeroCopyVideoPlayerMac() {
        stop();
        if (texture_cache) CFRelease(texture_cache);
    }
};

struct PrezentRenderer {
    PrezentEngine* core = nullptr;
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLRenderPipelineState> backdrop_pso = nil;
    id<MTLRenderPipelineState> blit_pso = nil;
    id<MTLSamplerState> linear_sampler = nil;

    __weak CAMetalLayer* preview_layer = nil;
    uint32_t preview_w = 1280;
    uint32_t preview_h = 720;

    NSWindow* audience_window = nil;
    CAMetalLayer* audience_layer = nil;

    // Phase 3: Syphon / IOSurface zero-copy shared broadcast texture
    IOSurfaceRef syphon_iosurface = nullptr;
    id<MTLTexture> syphon_texture = nil;

    // Phase 3: Live Camera Capture (Layer 2) & Multi-Channel Audio Playlist Player
    PrezentCameraCaptureDelegate* camera_capture = nil;
    bool camera_active = false;
    MacAudioPlaylistPlayer audio_player;

    // Phase 5: Hardware H.264/HEVC Program Recorder & Screen Warp/Edge Blend
    MacProgramRecorder program_recorder;
    std::vector<uint8_t> rec_rgba_buf;
    PrezentScreenWarpConfig cached_warp{};

    // Phase 3: NDI Livestream alpha buffer
    std::vector<uint8_t> ndi_stream_rgba;
    uint64_t ndi_pushed_revision = 0;

    ZeroCopyVideoPlayerMac video_player;
    id<MTLTexture> still_bg_tex = nil;
    uint64_t cached_media_revision = 0;

    uint64_t cached_revision = 0;
    id<MTLTexture> prev_slide_tex = nil;
    id<MTLTexture> cached_slide_tex = nil;
    std::chrono::steady_clock::time_point transition_start{};
    float transition_duration_sec = 0.35f;

    ~PrezentRenderer() {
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
        if (syphon_iosurface || !device) return;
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

    bool init_metal() {
        cached_warp.tr_x = 1.0f; cached_warp.br_x = 1.0f; cached_warp.br_y = 1.0f; cached_warp.bl_y = 1.0f;
        cached_warp.blend_gamma = 2.2f; cached_warp.led_crop_w = 1.0f; cached_warp.led_crop_h = 1.0f;
        device = MTLCreateSystemDefaultDevice();
        if (!device) return false;
        queue = [device newCommandQueue];
        if (!queue) return false;
        video_player.init(device);
        camera_capture = [[PrezentCameraCaptureDelegate alloc] initWithMetalDevice:device];
        init_syphon_surface(1920, 1080);

        NSError* err = nil;
        NSString* src = [NSString stringWithUTF8String:kEmbeddedMetalShader];
        id<MTLLibrary> lib = [device newLibraryWithSource:src options:nil error:&err];
        if (!lib) return false;

        id<MTLFunction> vs = [lib newFunctionWithName:@"prezent_fullscreen_vs"];
        id<MTLFunction> fs_bg = [lib newFunctionWithName:@"prezent_backdrop_fs"];
        id<MTLFunction> fs_blit = [lib newFunctionWithName:@"prezent_layer_blit_fs"];

        MTLRenderPipelineDescriptor* bgDesc = [[MTLRenderPipelineDescriptor alloc] init];
        bgDesc.vertexFunction = vs;
        bgDesc.fragmentFunction = fs_bg;
        bgDesc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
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
        blit_pso = [device newRenderPipelineStateWithDescriptor:blitDesc error:&err];
        if (!blit_pso) return false;

        MTLSamplerDescriptor* sDesc = [[MTLSamplerDescriptor alloc] init];
        sDesc.minFilter = MTLSamplerMinMagFilterLinear;
        sDesc.magFilter = MTLSamplerMinMagFilterLinear;
        linear_sampler = [device newSamplerStateWithDescriptor:sDesc];
        return true;
    }

    void sync_media(const PrezentRenderSnapshot& snap) {
        if (snap.media_revision == cached_media_revision) return;
        cached_media_revision = snap.media_revision;
        const std::string path(snap.active_media_path);
        still_bg_tex = nil;
        video_player.stop();
        if (path.empty()) return;

        if (has_extension(path, {".hap"})) {
            still_bg_tex = load_hap_frame_file(device, path);
        } else if (has_extension(path, {".mp4", ".mov", ".m4v"})) {
            video_player.load_looping_video(path);
        } else if (has_extension(path, {".png", ".jpg", ".jpeg", ".heic", ".webp", ".tiff"})) {
            still_bg_tex = load_still_image_texture(device, path);
        }
    }

    void sync_broadcast_and_audio(const PrezentRenderSnapshot& snap) {
        PrezentBroadcastStatus bstatus{};
        if (prezent_get_broadcast_status(core, &bstatus) != PREZENT_OK) return;

        // Sync Multi-Channel Audio Playlist Player
        audio_player.sync(bstatus.active_audio_track_path, bstatus.active_audio_channel_start);

        // Sync Live Camera Capture (Layer 2)
        const bool want_camera = (bstatus.live_video_input_enabled != 0);
        if (want_camera && !camera_active && camera_capture) {
            camera_active = [camera_capture startCapture];
        } else if (!want_camera && camera_active && camera_capture) {
            [camera_capture stopCapture];
            camera_active = false;
        }

        // Push Livestream Alpha-Keyed RGBA overlay directly to NDI when sender is active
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

        // Phase 5: Sync Screen Warp/Edge-Blend config & Hardware Program Recorder
        prezent_get_screen_warp(core, snap.screen_id, &cached_warp);
        PrezentProductionStatus prod{};
        if (prezent_get_production_status(core, &prod) == PREZENT_OK) {
            if (prod.is_recording && program_recorder.active_path != prod.recording_path) {
                program_recorder.start(prod.recording_path, prod.video_bitrate_kbps, prod.use_hevc != 0);
            } else if (!prod.is_recording && !program_recorder.active_path.empty()) {
                program_recorder.stop();
            }
            if (prod.is_recording && !program_recorder.active_path.empty() && prezent_has_deterministic_text_engine(core)) {
                rec_rgba_buf.assign(static_cast<size_t>(program_recorder.width) * program_recorder.height * 4, 0);
                if (prezent_render_styled_overlay_bitmap(
                        core, &snap, program_recorder.width, program_recorder.height,
                        rec_rgba_buf.data(), rec_rgba_buf.size()) == PREZENT_OK) {
                    if (program_recorder.append_rgba_frame(rec_rgba_buf, program_recorder.width, program_recorder.height)) {
                        prezent_report_recorded_frame(core);
                    }
                }
            }
        }
    }

    void render_to_layer(
        CAMetalLayer* layer,
        const PrezentRenderSnapshot& snap,
        id<MTLTexture> camera_tex,
        id<MTLTexture> media_tex,
        float alpha_t) {
        if (!layer || !device || !queue) return;
        id<CAMetalDrawable> drawable = [layer nextDrawable];
        if (!drawable) return;

        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = drawable.texture;
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = snap.transparent_background
            ? MTLClearColorMake(0.0, 0.0, 0.0, 0.0)
            : MTLClearColorMake(0.0, 0.0, 0.0, 1.0);

        id<MTLCommandBuffer> cmd = [queue commandBuffer];
        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rp];

        // Layer 1: Screen Color Backdrop (with GPU Corner-Pin Warp, LED Crop & 4-Edge Projector Blend)
        LayerUniforms u{};
        apply_warp_uniforms(u, cached_warp);
        if (!snap.transparent_background && (snap.active_layers_mask & PREZENT_LAYER_SCREEN_COLOR) != 0) {
            u.tint[0] = snap.bg_r;
            u.tint[1] = snap.bg_g;
            u.tint[2] = snap.bg_b;
            u.tint[3] = snap.bg_a;
            u.opacity = 1.0f;
            u.is_blackout = snap.is_blackout ? 1.0f : 0.0f;

            [enc setRenderPipelineState:backdrop_pso];
            [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }

        // Layer 2: Live Video Input (AVCaptureSession Zero-Copy Metal Camera Texture)
        if (!snap.is_blackout && camera_tex && (snap.active_layers_mask & PREZENT_LAYER_VIDEO_INPUT) != 0) {
            u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
            u.opacity = 1.0f;
            [enc setRenderPipelineState:blit_pso];
            [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
            [enc setFragmentTexture:camera_tex atIndex:0];
            [enc setFragmentSamplerState:linear_sampler atIndex:0];
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }

        // Layer 3: Zero-Copy Hardware Video / HAP Alpha / Still Media Background
        if (!snap.is_blackout && media_tex && (snap.active_layers_mask & PREZENT_LAYER_MEDIA) != 0) {
            u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
            u.opacity = 1.0f;
            [enc setRenderPipelineState:blit_pso];
            [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
            [enc setFragmentTexture:media_tex atIndex:0];
            [enc setFragmentSamplerState:linear_sampler atIndex:0];
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }

        // Layers 4-8: Deterministic Slide, Announcements, Props, Messages & Mask (smooth crossfade)
        if (!snap.is_blackout) {
            if (prev_slide_tex && alpha_t < 0.999f) {
                u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
                u.opacity = 1.0f - alpha_t;
                [enc setRenderPipelineState:blit_pso];
                [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
                [enc setFragmentTexture:prev_slide_tex atIndex:0];
                [enc setFragmentSamplerState:linear_sampler atIndex:0];
                [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
            if (cached_slide_tex) {
                u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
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
        [cmd presentDrawable:drawable];
        [cmd commit];
    }
};

extern "C" {

PrezentRenderer* prezent_render_create(PrezentEngine* core) {
    if (!core) return nullptr;
    auto renderer = std::make_unique<PrezentRenderer>();
    renderer->core = core;
    if (!renderer->init_metal()) {
        return nullptr;
    }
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
    (void)renderer;
    return "Metal + AVFoundation + HAP/NDI (Zero-Copy)";
}

PrezentStatus prezent_render_attach_preview_surface(
    PrezentRenderer* renderer,
    void* native_surface_handle,
    uint32_t width,
    uint32_t height) {
    if (!renderer || !native_surface_handle) return PREZENT_ERR_INVALID_ARG;
    CAMetalLayer* layer = (__bridge CAMetalLayer*)native_surface_handle;
    layer.device = renderer->device;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = YES;
    if (width > 0 && height > 0) {
        layer.drawableSize = CGSizeMake(width, height);
        renderer->preview_w = width;
        renderer->preview_h = height;
    }
    renderer->preview_layer = layer;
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
        layer.device = renderer->device;
        layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        layer.framebufferOnly = YES;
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

PrezentStatus prezent_render_present_frame(PrezentRenderer* renderer) {
    if (!renderer || !renderer->core) return PREZENT_ERR_INVALID_ARG;
    PrezentRenderSnapshot snap{};
    if (prezent_get_render_snapshot(renderer->core, &snap) != PREZENT_OK) {
        return PREZENT_ERR_INVALID_ARG;
    }

    renderer->sync_media(snap);
    renderer->sync_broadcast_and_audio(snap);

    if (snap.frame_revision != renderer->cached_revision) {
        renderer->prev_slide_tex = renderer->cached_slide_tex;
        renderer->cached_slide_tex = rasterize_slide_overlay(renderer->core, renderer->device, snap, 1920, 1080);
        renderer->cached_revision = snap.frame_revision;
        renderer->transition_duration_sec = std::max(0.05f, static_cast<float>(snap.transition_duration_ms) / 1000.0f);
        renderer->transition_start = std::chrono::steady_clock::now();
    }

    float alpha_t = 1.0f;
    if (renderer->prev_slide_tex) {
        const float elapsed = std::chrono::duration<float>(
            std::chrono::steady_clock::now() - renderer->transition_start).count();
        alpha_t = std::clamp(elapsed / renderer->transition_duration_sec, 0.0f, 1.0f);
        if (alpha_t >= 1.0f) {
            renderer->prev_slide_tex = nil;
        }
    }

    id<MTLTexture> camera_tex = renderer->camera_active ? [renderer->camera_capture currentTexture] : nil;
    id<MTLTexture> media_tex = renderer->still_bg_tex
        ? renderer->still_bg_tex
        : renderer->video_player.acquire_current_frame();

    @autoreleasepool {
        if (CAMetalLayer* prev = renderer->preview_layer) {
            renderer->render_to_layer(prev, snap, camera_tex, media_tex, alpha_t);
        }
        if (renderer->audience_layer) {
            renderer->render_to_layer(renderer->audience_layer, snap, camera_tex, media_tex, alpha_t);
        }
    }
    return PREZENT_OK;
}

} // extern "C"
