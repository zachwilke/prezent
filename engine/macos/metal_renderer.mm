#import "prezent_render_c.h"
#import "av_audio_sync.hpp"
#import "av_sync_test.hpp"
#import "av_sync_measure.hpp"
#import "video_delay_ring.hpp"
#include <mach/mach_time.h>
#import "hap_decoder.hpp"
#import "overlay_cache.hpp"
#import "test_pattern_generator.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <MediaToolbox/MediaToolbox.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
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
    id backing = nil;  // PrezentVideoFrameBacking for CoreVideo-backed frames
};

// Owns the CoreVideo objects behind a video / camera / recorder frame. Every command buffer that
// touches the frame retains this until it completes: releasing the CVMetalTexture when the *next*
// frame arrives lets CoreVideo recycle the IOSurface while up to three in-flight command buffers
// still sample it (torn frames).
@interface PrezentVideoFrameBacking : NSObject
// Retains `pixelBuffer` and `cache`; takes ownership of the two CVMetalTextures (either may be NULL).
// Retaining `cache` guarantees CVMetalTextureCacheRef outlives every CVMetalTextureRef still held by
// in-flight Metal command buffers during shutdown or GPU adapter switches.
- (instancetype)initWithPixelBuffer:(CVPixelBufferRef)pixelBuffer
                              cache:(CVMetalTextureCacheRef)cache
                                cvY:(CVMetalTextureRef)cvY
                               cvUV:(CVMetalTextureRef)cvUV;
- (CVPixelBufferRef)pixelBuffer;
@end

@implementation PrezentVideoFrameBacking {
    CVPixelBufferRef _pixelBuffer;
    CVMetalTextureCacheRef _cache;
    CVMetalTextureRef _cvY;
    CVMetalTextureRef _cvUV;
}

- (instancetype)initWithPixelBuffer:(CVPixelBufferRef)pixelBuffer
                              cache:(CVMetalTextureCacheRef)cache
                                cvY:(CVMetalTextureRef)cvY
                               cvUV:(CVMetalTextureRef)cvUV {
    self = [super init];
    if (self) {
        _pixelBuffer = pixelBuffer ? CVPixelBufferRetain(pixelBuffer) : nullptr;
        _cache = cache ? reinterpret_cast<CVMetalTextureCacheRef>(const_cast<void*>(CFRetain(cache))) : nullptr;
        _cvY = cvY;
        _cvUV = cvUV;
    } else {
        if (cvY) CFRelease(cvY);
        if (cvUV) CFRelease(cvUV);
    }
    return self;
}

- (CVPixelBufferRef)pixelBuffer {
    return _pixelBuffer;
}

- (void)dealloc {
    if (_cvY) CFRelease(_cvY);
    if (_cvUV) CFRelease(_cvUV);
    if (_pixelBuffer) CVPixelBufferRelease(_pixelBuffer);
    if (_cache) CFRelease(_cache);
}

@end

// Wraps one decoded pixel buffer (NV12 / P010 bi-planar or BGRA) as zero-copy Metal textures.
// Returns a frame with y_or_bgra == nil when CoreVideo cannot map it.
static MetalVideoFrame prezent_wrap_pixel_buffer(CVMetalTextureCacheRef cache, CVPixelBufferRef pb, bool* out_is_p010 = nullptr) {
    MetalVideoFrame frame{};
    if (out_is_p010) *out_is_p010 = false;
    if (!cache || !pb) return frame;

    const OSType fmt = CVPixelBufferGetPixelFormatType(pb);
    const bool is_p010 =
        (fmt == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange ||
         fmt == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange);
    const bool is_nv12 =
        (fmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
         fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange);
    CVMetalTextureRef cvY = nullptr;
    CVMetalTextureRef cvUV = nullptr;
    if (is_nv12 || is_p010) {
        const CVReturn r0 = CVMetalTextureCacheCreateTextureFromImage(
            kCFAllocatorDefault, cache, pb, nullptr, is_p010 ? MTLPixelFormatR16Unorm : MTLPixelFormatR8Unorm,
            CVPixelBufferGetWidthOfPlane(pb, 0), CVPixelBufferGetHeightOfPlane(pb, 0), 0, &cvY);
        const CVReturn r1 = CVMetalTextureCacheCreateTextureFromImage(
            kCFAllocatorDefault, cache, pb, nullptr, is_p010 ? MTLPixelFormatRG16Unorm : MTLPixelFormatRG8Unorm,
            CVPixelBufferGetWidthOfPlane(pb, 1), CVPixelBufferGetHeightOfPlane(pb, 1), 1, &cvUV);
        if (r0 != kCVReturnSuccess || r1 != kCVReturnSuccess || !cvY || !cvUV) {
            if (cvY) CFRelease(cvY);
            if (cvUV) CFRelease(cvUV);
            return frame;
        }
    } else {
        const CVReturn rc = CVMetalTextureCacheCreateTextureFromImage(
            kCFAllocatorDefault, cache, pb, nullptr, MTLPixelFormatBGRA8Unorm,
            CVPixelBufferGetWidth(pb), CVPixelBufferGetHeight(pb), 0, &cvY);
        if (rc != kCVReturnSuccess || !cvY) return frame;
    }
    frame.y_or_bgra = CVMetalTextureGetTexture(cvY);
    frame.uv = cvUV ? CVMetalTextureGetTexture(cvUV) : nil;
    frame.is_nv12 = (cvUV != nullptr);
    frame.backing = [[PrezentVideoFrameBacking alloc] initWithPixelBuffer:pb cache:cache cvY:cvY cvUV:cvUV];
    if (out_is_p010) *out_is_p010 = is_p010;
    return frame;
}

// What the operator must be told (prezent_render_get_last_notice) plus the real recording file name.
// Held by shared_ptr: the capture, loader and writer queues post from their own threads and can outlive
// the renderer.
struct PrezentOperatorFeedback {
    std::mutex mutex;
    uint32_t notice_serial = 0;         // 0 = nothing reported yet
    std::string notice_text;
    std::string recording_path;         // file the current / most recent recording is really written to
    std::atomic<bool> gpu_erroring{false};  // the last command buffer failed (one notice per streak)

    // Call once per occurrence, never once per frame: every call is a new notice for the UI.
    void post(std::string text) {
        std::fprintf(stderr, "[prezent_engine] notice: %s\n", text.c_str());
        std::lock_guard<std::mutex> lock(mutex);
        if (++notice_serial == 0) notice_serial = 1;
        notice_text = std::move(text);
    }

    void set_recording_path(std::string path) {
        std::lock_guard<std::mutex> lock(mutex);
        recording_path = std::move(path);
    }
};
using PrezentFeedbackRef = std::shared_ptr<PrezentOperatorFeedback>;

// Notices name the file, not its folder: ".../Media/Welcome Loop.mov" -> "\"Welcome Loop.mov\"".
static std::string prezent_quoted_file_name(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    // Paths from core are arbitrary bytes, but a notice must always be valid UTF-8 for the UI.
    if (![NSString stringWithUTF8String:name.c_str()]) {
        for (char& c : name) {
            if (static_cast<unsigned char>(c) >= 0x80) c = '?';
        }
    }
    return "\"" + name + "\"";
}

static std::string prezent_error_text(NSError* err, const char* fallback) {
    const char* text = err ? [[err localizedDescription] UTF8String] : nullptr;
    return (text && text[0] != '\0') ? std::string(text) : std::string(fallback);
}

// Live camera input. Every AVCaptureSession call that can block (device/session setup,
// startRunning, stopRunning) runs on a private serial queue, never on the main/render thread.
@interface PrezentCameraCaptureDelegate : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
- (instancetype)initWithMetalDevice:(id<MTLDevice>)device feedback:(PrezentFeedbackRef)feedback;
- (void)setWanted:(BOOL)wanted;   // non-blocking; call setWanted:NO before releasing
- (MetalVideoFrame)currentFrame;
@end

@implementation PrezentCameraCaptureDelegate {
    dispatch_queue_t _sessionQueue;   // serial: session setup / start / stop / recovery
    dispatch_queue_t _captureQueue;   // serial: sample buffer delivery
    CVMetalTextureCacheRef _textureCache;
    std::mutex _texMutex;
    MetalVideoFrame _current;         // guarded by _texMutex
    // Everything below is touched on _sessionQueue only.
    AVCaptureSession* _session;
    AVCaptureVideoDataOutput* _output;
    NSMutableArray* _observers;       // per-session notification tokens
    id _connectObserver;
    BOOL _wanted;
    uint32_t _retryAttempt;
    uint64_t _retryGen;
    PrezentFeedbackRef _feedback;
    BOOL _problemNoticed;             // the operator was told the camera is not working (cleared when it is)
}

- (instancetype)initWithMetalDevice:(id<MTLDevice>)device feedback:(PrezentFeedbackRef)feedback {
    self = [super init];
    if (self) {
        _feedback = feedback;
        _sessionQueue = dispatch_queue_create("com.prezent.camera.session", DISPATCH_QUEUE_SERIAL);
        _captureQueue = dispatch_queue_create("com.prezent.camera.capture", DISPATCH_QUEUE_SERIAL);
        _observers = [NSMutableArray array];
        if (device) {
            CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device, nullptr, &_textureCache);
        }
        // A camera plugged (back) in while we are backing off: try again now instead of in up to 30 s.
        _connectObserver = [self observe:AVCaptureDeviceWasConnectedNotification object:nil
                                 handler:^(PrezentCameraCaptureDelegate* me) {
                                     if (!me->_wanted || me->_session) return;
                                     me->_retryAttempt = 0;
                                     ++me->_retryGen;
                                     [me startOnSessionQueue];
                                 }];
    }
    return self;
}

- (void)dealloc {
    // Session-queue blocks retain self, so by now the session is torn down (setWanted:NO ran).
    [[NSNotificationCenter defaultCenter] removeObserver:_connectObserver];
    if (_textureCache) { CFRelease(_textureCache); _textureCache = nullptr; }
}

- (void)setWanted:(BOOL)wanted {
    dispatch_async(_sessionQueue, ^{
        @autoreleasepool {
            if (self->_wanted == wanted) return;
            self->_wanted = wanted;
            self->_problemNoticed = NO;
            self->_retryAttempt = 0;
            ++self->_retryGen;  // cancels any scheduled retry
            if (wanted) {
                [self startOnSessionQueue];
            } else {
                [self teardownOnSessionQueue];
            }
        }
    });
}

- (MetalVideoFrame)currentFrame {
    std::lock_guard<std::mutex> lock(_texMutex);
    return _current;
}

- (void)startOnSessionQueue {
    if (!_wanted || _session) return;

    AVCaptureDevice* device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
    NSError* err = nil;
    AVCaptureDeviceInput* input = device ? [AVCaptureDeviceInput deviceInputWithDevice:device error:&err] : nil;
    AVCaptureSession* session = input ? [[AVCaptureSession alloc] init] : nil;
    AVCaptureVideoDataOutput* output = nil;
    if (session) {
        if ([session canSetSessionPreset:AVCaptureSessionPreset1280x720]) {
            session.sessionPreset = AVCaptureSessionPreset1280x720;
        }
        output = [[AVCaptureVideoDataOutput alloc] init];
        // Native Apple Silicon Media Engine bi-planar NV12 (50% less memory bandwidth than BGRA)
        output.videoSettings = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)
        };
        output.alwaysDiscardsLateVideoFrames = YES;
        if ([session canAddInput:input] && [session canAddOutput:output]) {
            [session addInput:input];
            [session addOutput:output];
            [output setSampleBufferDelegate:self queue:_captureQueue];
        } else {
            session = nil;
        }
    }
    if (!session) {
        // No device / no permission / device busy.
        std::fprintf(stderr, "[prezent_engine] Live video input unavailable: %s\n",
                     err ? [[err localizedDescription] UTF8String] : (device ? "cannot configure capture session" : "no camera"));
        const AVAuthorizationStatus auth = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo];
        if (auth == AVAuthorizationStatusDenied || auth == AVAuthorizationStatusRestricted) {
            [self noticeProblem:"Camera access is turned off. Allow Prezent in System Settings > Privacy & Security > Camera."];
        } else if (!device) {
            [self noticeProblem:"No camera found."];
        } else {
            [self noticeProblem:"The camera can't be used (" + prezent_error_text(err, "it may be in use by another app") + ")."];
        }
        [self scheduleRetryOnSessionQueue];
        return;
    }

    _session = session;
    _output = output;
    // Without these an unplugged USB camera leaves its last frame up and the render loop spinning forever.
    [_observers addObject:[self observe:AVCaptureSessionRuntimeErrorNotification object:session
                                handler:^(PrezentCameraCaptureDelegate* me) { [me inputLostOnSessionQueue]; }]];
    [_observers addObject:[self observe:AVCaptureDeviceWasDisconnectedNotification object:device
                                handler:^(PrezentCameraCaptureDelegate* me) { [me inputLostOnSessionQueue]; }]];
    [_observers addObject:[self observe:AVCaptureSessionWasInterruptedNotification object:session
                                handler:^(PrezentCameraCaptureDelegate* me) { [me interruptedOnSessionQueue]; }]];
    [_observers addObject:[self observe:AVCaptureSessionInterruptionEndedNotification object:session
                                handler:^(PrezentCameraCaptureDelegate* me) { [me interruptionEndedOnSessionQueue]; }]];

    [session startRunning];  // blocks until running or failed
    if (!session.isRunning) {
        [self inputLostOnSessionQueue];
        return;
    }
    _retryAttempt = 0;
    [self noticeRecovered];
}

// One notice per outage: the retries that follow (every 0.5 - 30 s) stay silent.
- (void)noticeProblem:(std::string)text {
    if (_problemNoticed) return;
    _problemNoticed = YES;
    if (_feedback) _feedback->post(std::move(text));
}

- (void)noticeRecovered {
    if (!_problemNoticed) return;
    _problemNoticed = NO;
    if (_feedback) _feedback->post("The camera is working again.");
}

- (void)teardownOnSessionQueue {
    for (id token in _observers) {
        [[NSNotificationCenter defaultCenter] removeObserver:token];
    }
    [_observers removeAllObjects];
    if (_session) {
        [_output setSampleBufferDelegate:nil queue:nullptr];
        [_session stopRunning];
        dispatch_sync(_captureQueue, ^{});  // let an in-flight sample callback finish before the frame is cleared
        _session = nil;
        _output = nil;
    }
    // Never leave a stale last frame on the output.
    std::lock_guard<std::mutex> lock(_texMutex);
    _current = MetalVideoFrame{};
}

// Runtime error or unplugged device: drop the session and keep trying to get the input back.
- (void)inputLostOnSessionQueue {
    if (!_session) return;
    std::fprintf(stderr, "[prezent_engine] Live video input lost; retrying in the background.\n");
    [self noticeProblem:"The camera was disconnected."];
    [self teardownOnSessionQueue];
    [self scheduleRetryOnSessionQueue];
}

// Another client took the device: AVFoundation resumes the session itself when the interruption ends.
- (void)interruptedOnSessionQueue {
    [self noticeProblem:"The camera was interrupted by another app."];
    std::lock_guard<std::mutex> lock(_texMutex);
    _current = MetalVideoFrame{};
}

- (void)interruptionEndedOnSessionQueue {
    // If it did not resume by itself, rebuild it like any other lost input.
    if (_session && !_session.isRunning) {
        [self inputLostOnSessionQueue];
    } else if (_session) {
        [self noticeRecovered];
    }
}

// Exponential backoff (0.5 s, 1 s, 2 s ... capped at 30 s): a missing or unauthorised camera must
// not cost a full device + session setup on every presented frame.
- (void)scheduleRetryOnSessionQueue {
    if (!_wanted) return;
    const double delay = std::min(30.0, 0.5 * static_cast<double>(1u << std::min<uint32_t>(_retryAttempt, 6)));
    ++_retryAttempt;
    const uint64_t gen = ++_retryGen;
    __weak PrezentCameraCaptureDelegate* weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(delay * NSEC_PER_SEC)), _sessionQueue, ^{
        @autoreleasepool {
            PrezentCameraCaptureDelegate* strongSelf = weakSelf;
            if (!strongSelf || strongSelf->_retryGen != gen) return;
            [strongSelf startOnSessionQueue];
        }
    });
}

// Notifications arrive on arbitrary threads: hop to the session queue (weakly: self owns the token).
- (id)observe:(NSNotificationName)name object:(id)object handler:(void (^)(PrezentCameraCaptureDelegate*))handler {
    __weak PrezentCameraCaptureDelegate* weakSelf = self;
    dispatch_queue_t queue = _sessionQueue;
    return [[NSNotificationCenter defaultCenter]
        addObserverForName:name
                    object:object
                     queue:nil
                usingBlock:^(__unused NSNotification* note) {
                    dispatch_async(queue, ^{
                        @autoreleasepool {
                            PrezentCameraCaptureDelegate* strongSelf = weakSelf;
                            if (strongSelf) handler(strongSelf);
                        }
                    });
                }];
}

- (void)captureOutput:(AVCaptureOutput*)output
didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
       fromConnection:(AVCaptureConnection*)connection {
    (void)output;
    (void)connection;
    if (!_textureCache || !sampleBuffer) return;

    @autoreleasepool {
        const MetalVideoFrame frame = prezent_wrap_pixel_buffer(_textureCache, CMSampleBufferGetImageBuffer(sampleBuffer));
        if (frame.y_or_bgra) {
            std::lock_guard<std::mutex> lock(_texMutex);
            _current = frame;
        }
        // Create and flush on the same queue; frames still referenced by in-flight command buffers survive the flush.
        CVMetalTextureCacheFlush(_textureCache, 0);
    }
}

@end

// Returns nil (never throws) when `path` is empty or not valid UTF-8.
static NSURL* prezent_file_url_from_utf8(const std::string& path) {
    if (path.empty()) return nil;
    NSString* str = [NSString stringWithUTF8String:path.c_str()];
    if (!str) return nil;
    return [NSURL fileURLWithPath:str];
}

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
    float2 slide_offset;
    float4 avsync_params; // x = phase_ms [-500..+500], y = flash [0..1], z = frame_60 [0..59], w = 1 test / 2 measurement flash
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
    out.position = float4(ndc + u.slide_offset, 0.0, 1.0);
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
    if (u.avsync_params.w > 1.5) {
        // Automatic A/V measurement: the whole picture is black, or white at the flash strength, so a camera
        // sees one sharp edge per beat (no plate, no vernier).
        c = float4(float3(clamp(u.avsync_params.y, 0.0, 1.0)), 1.0);
    } else if (u.avsync_params.w > 0.5) {
        float phase_ms = u.avsync_params.x;
        float flash = clamp(u.avsync_params.y, 0.0, 1.0);
        float2 uv = in.uv;
        // 1. Center 0 ms optical flash target box + outer screen strobe border
        if (flash > 0.01) {
            if (uv.x >= 0.344 && uv.x <= 0.656 && uv.y >= 0.206 && uv.y <= 0.414) {
                c.rgb = mix(c.rgb, float3(1.0, 1.0, 1.0), flash);
            }
            if (uv.x < 0.011 || uv.x > 0.989 || uv.y < 0.018 || uv.y > 0.982) {
                c.rgb = mix(c.rgb, float3(1.0, 1.0, 1.0), flash * 0.92);
            }
        }
        // 2. Sweeping sub-pixel millisecond vernier bar (-500 ms .. +500 ms -> UV x: 0.08 .. 0.92)
        float u_bar = 0.5 + (clamp(phase_ms, -500.0, 500.0) / 500.0) * 0.42;
        if (uv.y >= 0.502 && uv.y <= 0.698) {
            float dx = abs(uv.x - u_bar);
            float core = 1.0 - smoothstep(0.0022, 0.0046, dx);
            float glow = (1.0 - smoothstep(0.004, 0.016, dx)) * 0.42;
            float3 bar_col = mix(float3(0.133, 0.875, 0.985), float3(1.0, 0.96, 0.82), flash);
            c.rgb = mix(c.rgb, bar_col, clamp(core + glow, 0.0, 1.0));
        }
        // Top & bottom vernier pointer carets
        if (uv.y >= 0.486 && uv.y < 0.502) {
            float t = (0.502 - uv.y) / 0.016;
            if (abs(uv.x - u_bar) <= (0.002 + t * 0.009)) {
                c.rgb = mix(float3(0.133, 0.875, 0.985), float3(1.0, 1.0, 1.0), flash);
            }
        }
        // 3. 60 fps discrete frame-stepper cell highlight (-250 ms .. +250 ms -> 30 cells)
        if (uv.x >= 0.08 && uv.x <= 0.92 && uv.y >= 0.774 && uv.y <= 0.846) {
            float norm_x = (uv.x - 0.08) / 0.84;
            float cell_idx = floor(norm_x * 30.0);
            float active_cell = floor(((phase_ms + 250.0) / 500.0) * 30.0);
            if (phase_ms >= -250.0 && phase_ms < 250.0 && abs(cell_idx - active_cell) < 0.5) {
                float cell_local = fract(norm_x * 30.0);
                if (cell_local > 0.10 && cell_local < 0.90) {
                    float3 cell_col = (abs(active_cell - 15.0) < 0.5)
                        ? float3(1.0, 0.92, 0.35)
                        : float3(0.133, 0.827, 0.933);
                    c.rgb = mix(c.rgb, cell_col, 0.90);
                }
            }
        }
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
    float slide_offset[2];
    float avsync_params[4];
};

void write_cstr(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    size_t n = std::min(cap - 1, src.size());
    // Truncate on a UTF-8 code-point boundary: half a character makes the whole string undecodable for the UI.
    if (n < src.size()) {
        while (n > 0 && (static_cast<unsigned char>(src[n]) & 0xC0) == 0x80) --n;
    }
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
    // YES: nextDrawable returns nil after ~1 s instead of blocking the main thread (UI + both outputs) forever.
    layer.allowsNextDrawableTimeout = YES;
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
    // Same ceiling as the still-image path: Metal's descriptor validation aborts (not fails) above the device limit.
    if (width > 16384 || height > 16384) return nil;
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
    if (!tex) return nil;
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
        NSURL* url = prezent_file_url_from_utf8(path);
        if (!url) return res;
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

// ---- Audience display resolution (pure: unit-tested with synthetic display lists) ----
// `ids` are the attached displays in NSScreen order, so ids[0] is the operator's primary display.

// Which display a newly opened audience output goes to; -1 = none.
int32_t pick_audience_display(const std::vector<uint32_t>& ids, int32_t requested_index) {
    const int32_t n = static_cast<int32_t>(ids.size());
    if (requested_index >= 0 && requested_index < n) return requested_index;  // an explicit choice is honoured, even the primary
    // Auto: the first external display. With a single display the only place for a shielding-level
    // borderless window is over the operator's own screen, so refuse.
    return n > 1 ? 1 : -1;
}

// Where an open audience output belongs after the display configuration changed; -1 = its display is gone.
// `companions` are the other displays that were attached while the output was last on its display.
int32_t resolve_audience_display(const std::vector<uint32_t>& ids, uint32_t target_id, const std::vector<uint32_t>& companions) {
    for (size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] == target_id) return static_cast<int32_t>(i);
    }
    // A projector can come back under a new display id. Adopt an external display only if it is the single
    // one that was not there before: never the primary, never a display that was already doing another job.
    int32_t adopted = -1;
    for (size_t i = 1; i < ids.size(); ++i) {
        if (std::find(companions.begin(), companions.end(), ids[i]) != companions.end()) continue;
        if (adopted >= 0) return -1;
        adopted = static_cast<int32_t>(i);
    }
    return adopted;
}

#ifdef PREZENT_ENABLE_TEST_HOOKS
// Test-only fault injection (see prezent_render_testing_inject_failure): remaining forced failures per site.
enum { kFaultInitMetal = 0, kFaultOverlayTexture = 1, kFaultLoaderStall = 2, kFaultDelayRing = 3, kFaultSiteCount = 4 };
std::atomic<int32_t> g_injected_faults[kFaultSiteCount];

// Test-only: keeps a media load "in flight" the way a file on a dead network share does.
void stall_while_injected() {
    while (g_injected_faults[kFaultLoaderStall].load(std::memory_order_acquire) > 0) usleep(2000);
}

bool has_injected_fault(int site) {
    return g_injected_faults[site].load(std::memory_order_acquire) > 0;
}

bool consume_injected_fault(int site) {
    int32_t left = g_injected_faults[site].load(std::memory_order_acquire);
    while (left > 0) {
        if (g_injected_faults[site].compare_exchange_weak(left, left - 1, std::memory_order_acq_rel)) return true;
    }
    return false;
}
#else
enum { kFaultInitMetal = 0, kFaultOverlayTexture = 1, kFaultLoaderStall = 2, kFaultDelayRing = 3, kFaultSiteCount = 4 };
inline void stall_while_injected() {}
inline bool has_injected_fault(int) { return false; }
inline bool consume_injected_fault(int) { return false; }
#endif

id<MTLTexture> new_overlay_texture(id<MTLDevice> device, uint32_t width, uint32_t height, const void* rgba, size_t bytes_per_row) {
    if (consume_injected_fault(kFaultOverlayTexture)) return nil;
    MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                    width:width
                                                                                   height:height
                                                                                mipmapped:NO];
    desc.storageMode = preferred_upload_storage_mode(device);
    desc.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
    // nil under VRAM pressure: messaging nil would silently drop the slide text.
    if (!tex) return nil;
    [tex replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0 withBytes:rgba bytesPerRow:bytes_per_row];
    return tex;
}

// Returns false only when the overlay could not be produced (texture allocation failed): the caller must
// retry on the next frame. *out_tex == nil with a true return means "nothing to draw".
bool rasterize_slide_overlay(
    PrezentEngine* core,
    id<MTLDevice> device,
    const PrezentRenderSnapshot& snap,
    uint32_t width,
    uint32_t height,
    id<MTLTexture> __strong* out_tex,
    std::vector<uint8_t>* scratch_rgba = nullptr) {
    *out_tex = nil;
    if (width == 0 || height == 0 || !prezent::render::snapshot_has_any_overlay(snap)) return true;

    const char* main_txt = snap.is_logo_active ? "PREZENT" : snap.live_slide_text;

    if (core && prezent_has_deterministic_text_engine(core)) {
        const size_t bytes_per_row = static_cast<size_t>(width) * 4;
        const size_t total_bytes = bytes_per_row * height;
        std::vector<uint8_t> local_pixels;
        std::vector<uint8_t>& pixels = scratch_rgba ? *scratch_rgba : local_pixels;
        if (pixels.size() != total_bytes) pixels.resize(total_bytes);
        if (prezent_render_styled_overlay_bitmap(
                core, &snap, width, height, pixels.data(), pixels.size()) == PREZENT_OK) {
            *out_tex = new_overlay_texture(device, width, height, pixels.data(), bytes_per_row);
            return *out_tex != nil;
        }
    }

    const size_t bytes_per_row = static_cast<size_t>(width) * 4;
    NSMutableData* pixels = [NSMutableData dataWithLength:bytes_per_row * height];
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(
        pixels.mutableBytes, width, height, 8, bytes_per_row, cs,
        static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) | static_cast<uint32_t>(kCGBitmapByteOrder32Big));
    CGColorSpaceRelease(cs);
    if (!ctx) return false;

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

    *out_tex = new_overlay_texture(device, width, height, pixels.bytes, bytes_per_row);
    return *out_tex != nil;
}

} // namespace

// Never overwrite or delete an existing recording: "Service.mp4" -> "Service 2.mp4", "Service 3.mp4", ...
static NSURL* prezent_non_colliding_file_url(NSURL* url) {
    NSFileManager* fm = [NSFileManager defaultManager];
    if (![fm fileExistsAtPath:url.path]) return url;
    NSString* base = [url.path stringByDeletingPathExtension];
    NSString* ext = url.pathExtension;
    for (int n = 2; n < 10000; ++n) {
        NSString* candidate = [NSString stringWithFormat:@"%@ %d", base, n];
        if (ext.length > 0) candidate = [candidate stringByAppendingPathExtension:ext];
        if (![fm fileExistsAtPath:candidate]) return [NSURL fileURLWithPath:candidate];
    }
    return nil;
}

// Why a recording stopped, in the operator's words.
static std::string prezent_recording_error_reason(NSError* err) {
    for (NSError* e = err; e; e = e.userInfo[NSUnderlyingErrorKey]) {
        if (([e.domain isEqualToString:AVFoundationErrorDomain] && e.code == AVErrorDiskFull) ||
            ([e.domain isEqualToString:NSCocoaErrorDomain] && e.code == NSFileWriteOutOfSpaceError) ||
            ([e.domain isEqualToString:NSPOSIXErrorDomain] && e.code == ENOSPC)) {
            return "the disk is full";
        }
    }
    return prezent_error_text(err, "unknown error");
}

// One recording (one output file). Shared with GPU completion handlers and its own writer queue, so
// it outlives stop() / the renderer until its last rendered frame is appended and the file is finalised.
struct MacRecordingSession {
    PrezentFeedbackRef feedback;
    std::string file_label;                // quoted file name for notices; written before `started` / on the writer queue
    AVAssetWriter* writer = nil;
    AVAssetWriterInput* input = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
    dispatch_queue_t queue = nil;          // serial: startWriting, every append, finishWriting
    dispatch_group_t finish_group = nil;   // entered at creation, left once the file is finalised (or failed)
    std::atomic<bool> started{false};      // startWriting succeeded: the pixel buffer pool exists
    std::atomic<bool> failed{false};       // start failed, or the writer failed mid-recording (disk full, volume gone)
    std::atomic<bool> ready_for_more{true}; // mirrored from writer queue: main thread never reads AVAssetWriterInput directly
    std::atomic<bool> ready_probe_queued{false};
    std::atomic<int32_t> in_flight{0};     // frames rendering on the GPU / waiting to be appended
    std::atomic<uint64_t> appended{0};     // appended since the main thread last collected the count
    double first_frame_host_time = 0.0;    // main thread only
    // Writer queue only:
    CMTime last_pts = kCMTimeInvalid;
    CMTime end_time = kCMTimeInvalid;      // valid once stop was requested
    bool finish_started = false;

    // `notice` is the operator-facing sentence up to the reason, e.g. "Recording couldn't start".
    void mark_failed(const char* what, const std::string& notice) {
        if (failed.exchange(true)) return;
        std::fprintf(stderr, "[prezent_engine] Program recording %s: %s\n", what,
                     writer.error ? [[writer.error localizedDescription] UTF8String] : "unknown error");
        if (feedback) feedback->post(notice + " (" + prezent_recording_error_reason(writer.error) + ").");
    }

    void mark_stopped_by_itself() {
        mark_failed("failed", "Recording to " + file_label + " stopped by itself");
    }

    void finish_if_drained() {
        if (finish_started || CMTIME_IS_INVALID(end_time) || in_flight.load(std::memory_order_acquire) > 0) return;
        finish_started = true;
        dispatch_group_t group = finish_group;
        if (writer.status != AVAssetWriterStatusWriting) {
            // Never cancelWriting: it deletes the file, and the fragments already on disk are playable.
            dispatch_group_leave(group);
            return;
        }
        [input markAsFinished];
        if (CMTIME_IS_VALID(last_pts) && CMTimeCompare(end_time, last_pts) > 0) {
            [writer endSessionAtSourceTime:end_time];  // the last frame lasts until stop, not one guessed frame period
        }
        AVAssetWriter* w = writer;
        PrezentFeedbackRef fb = feedback;
        const std::string label = file_label;
        [w finishWritingWithCompletionHandler:^{
            if (w.status != AVAssetWriterStatusCompleted) {
                std::fprintf(stderr, "[prezent_engine] Program recording could not be finalised: %s\n",
                             w.error ? [[w.error description] UTF8String] : "unknown error");
                if (fb) fb->post("Recording " + label + " may be incomplete (" + prezent_recording_error_reason(w.error) + ").");
            }
            dispatch_group_leave(group);
        }];
    }
};

// Zero-Copy Apple Media Engine (VideoToolbox H.264/HEVC) GPU Program Recorder:
// Renders full 8-layer Metal composite directly into an IOSurface-backed CVPixelBuffer (ZERO CPU copy!)
struct MacProgramRecorder {
    PrezentFeedbackRef feedback;
    std::shared_ptr<MacRecordingSession> session;
    dispatch_group_t finish_group = dispatch_group_create();  // every session still writing its file
    CVMetalTextureCacheRef tex_cache = nullptr;
    std::string requested_path;  // what core asked for: one start attempt per request
    uint32_t width = 1920;
    uint32_t height = 1080;

    void set_target_dimensions(uint32_t target_w, uint32_t target_h) {
        if (target_w == 0 || target_h == 0) {
            width = 1920;
            height = 1080;
            return;
        }
        // Preserve aspect ratio within 1920x1080 HD cap, aligned to even pixels for H.264/HEVC 4:2:0.
        double scale = 1.0;
        if (target_w > 1920) scale = std::min(scale, 1920.0 / static_cast<double>(target_w));
        if (target_h > 1080) scale = std::min(scale, 1080.0 / static_cast<double>(target_h));
        uint32_t w = static_cast<uint32_t>(static_cast<double>(target_w) * scale) & ~1u;
        uint32_t h = static_cast<uint32_t>(static_cast<double>(target_h) * scale) & ~1u;
        width = std::clamp<uint32_t>(w, 640u, 1920u);
        height = std::clamp<uint32_t>(h, 360u, 1080u);
    }

    void init_device(id<MTLDevice> device) {
        if (tex_cache) { CFRelease(tex_cache); tex_cache = nullptr; }
        if (device) {
            CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device, nullptr, &tex_cache);
        }
    }

    bool is_active() const { return session != nullptr; }
    // Main thread, every frame. Disk full / volume unplugged / encoder error: the writer goes Failed on its
    // own, between appends, and from then on merely reports "not ready" - so poll its status here.
    bool has_failed() const {
        MacRecordingSession* s = session.get();
        if (!s) return false;
        if (s->started.load(std::memory_order_acquire) && s->writer.status == AVAssetWriterStatusFailed) {
            s->mark_stopped_by_itself();
        }
        return s->failed.load(std::memory_order_acquire);
    }

    // Non-blocking: the file and the hardware encoder are opened on the writer queue (tens of ms that used
    // to stall the render thread). A failure - bad path, unwritable folder, rejected settings - surfaces
    // through has_failed() a few frames later.
    void start(const std::string& path, uint32_t bitrate_kbps, bool use_hevc) {
        stop();
        requested_path = path;

        auto s = std::make_shared<MacRecordingSession>();
        s->feedback = feedback;
        s->file_label = prezent_quoted_file_name(path);
        if (feedback) feedback->set_recording_path({});  // unknown until the writer queue has picked the real name
        s->queue = dispatch_queue_create("com.prezent.recorder.writer", DISPATCH_QUEUE_SERIAL);
        s->finish_group = finish_group;
        dispatch_group_enter(finish_group);
        session = s;

        const std::string path_copy = path;  // blocks capture C++ references as references
        const uint32_t w_px = width;
        const uint32_t h_px = height;
        dispatch_async(s->queue, ^{
            @autoreleasepool {
                NSURL* url = prezent_file_url_from_utf8(path_copy);
                if (url) url = prezent_non_colliding_file_url(url);
                NSError* err = nil;
                AVAssetWriter* w = url ? [AVAssetWriter assetWriterWithURL:url fileType:AVFileTypeMPEG4 error:&err] : nil;
                if (!w) {
                    s->failed.store(true, std::memory_order_release);
                    std::fprintf(stderr, "[prezent_engine] Program recording cannot open %s: %s\n", path_copy.c_str(),
                                 err ? [[err localizedDescription] UTF8String] : "invalid path");
                    if (s->feedback) {
                        s->feedback->post("Recording couldn't start: " + s->file_label + " can't be created (" +
                                          prezent_error_text(err, "the file name or folder is not valid") + ").");
                    }
                    return;
                }
                const std::string actual_path([url.path UTF8String] ?: "");
                s->file_label = prezent_quoted_file_name(actual_path);  // may be "name 2.mp4"
                // Fragmented MP4: without this the moov atom is only written by finishWriting, so a crash, power
                // loss or quit mid-recording leaves an unplayable file. Now at most the last fragment is lost.
                w.movieFragmentInterval = CMTimeMake(10, 1);
                w.initialMovieFragmentInterval = CMTimeMake(1, 1);

                AVVideoCodecType codec = use_hevc ? AVVideoCodecTypeHEVC : AVVideoCodecTypeH264;
                NSDictionary* settings = @{
                    AVVideoCodecKey: codec,
                    AVVideoWidthKey: @(w_px),
                    AVVideoHeightKey: @(h_px),
                    AVVideoCompressionPropertiesKey: @{
                        AVVideoAverageBitRateKey: @(static_cast<NSUInteger>(bitrate_kbps) * 1000),
                        // No B-frames: with real (irregular) presentation times the encoder's reordered decode
                        // timestamps can become invalid and finishWriting then fails with -16341 (seen 1 in 4 runs).
                        AVVideoAllowFrameReorderingKey: @NO
                    }
                };
                AVAssetWriterInput* inp = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
                inp.expectsMediaDataInRealTime = YES;
                NSDictionary* pbAttrs = @{
                    (NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
                    (NSString*)kCVPixelBufferWidthKey: @(w_px),
                    (NSString*)kCVPixelBufferHeightKey: @(h_px),
                    (NSString*)kCVPixelBufferMetalCompatibilityKey: @YES,
                    (NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}
                };
                AVAssetWriterInputPixelBufferAdaptor* adp =
                    [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:inp
                                                                                     sourcePixelBufferAttributes:pbAttrs];
                s->writer = w;
                s->input = inp;
                s->adaptor = adp;
                if (![w canAddInput:inp]) {
                    s->failed.store(true, std::memory_order_release);
                    std::fprintf(stderr, "[prezent_engine] Program recording: encoder settings rejected for %s\n", path_copy.c_str());
                    if (s->feedback) {
                        s->feedback->post(std::string("Recording couldn't start (") + (use_hevc ? "HEVC" : "H.264") +
                                          " encoding not supported on this Mac).");
                    }
                    return;
                }
                [w addInput:inp];
                if (![w startWriting]) {
                    s->mark_failed("could not start", "Recording couldn't start: " + s->file_label + " can't be created");
                    return;
                }
                [w startSessionAtSourceTime:kCMTimeZero];
                s->ready_for_more.store(inp.readyForMoreMediaData ? true : false, std::memory_order_release);
                if (s->feedback) s->feedback->set_recording_path(actual_path);
                s->started.store(true, std::memory_order_release);
            }
        });
    }

    // Main thread. Hands out a pooled IOSurface-backed render target, or nothing if this frame must be skipped.
    PrezentVideoFrameBacking* acquire_gpu_render_target(id<MTLTexture>* out_mtl_tex) {
        std::shared_ptr<MacRecordingSession> s = session;
        if (!s || !tex_cache || !out_mtl_tex) return nil;
        if (!s->started.load(std::memory_order_acquire) || s->failed.load(std::memory_order_acquire)) return nil;
        // Encoder or GPU falling behind: drop this frame instead of queueing pixel buffers without bound.
        if (s->in_flight.load(std::memory_order_acquire) >= 3) return nil;
        if (!s->ready_for_more.load(std::memory_order_acquire)) {
            if (!s->ready_probe_queued.exchange(true, std::memory_order_acq_rel)) {
                dispatch_async(s->queue, ^{
                    @autoreleasepool {
                        const bool ready = (s->writer.status == AVAssetWriterStatusWriting && s->input.readyForMoreMediaData);
                        s->ready_for_more.store(ready, std::memory_order_release);
                        s->ready_probe_queued.store(false, std::memory_order_release);
                    }
                });
            }
            return nil;
        }
        CVMetalTextureCacheFlush(tex_cache, 0);
        CVPixelBufferRef pb = nullptr;
        if (CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, s->adaptor.pixelBufferPool, &pb) != kCVReturnSuccess || !pb) {
            return nil;
        }
        CVMetalTextureRef cvTex = nullptr;
        const CVReturn rc = CVMetalTextureCacheCreateTextureFromImage(
            kCFAllocatorDefault, tex_cache, pb, nullptr, MTLPixelFormatBGRA8Unorm, width, height, 0, &cvTex);
        if (rc != kCVReturnSuccess || !cvTex) {
            CVPixelBufferRelease(pb);
            return nil;
        }
        *out_mtl_tex = CVMetalTextureGetTexture(cvTex);
        PrezentVideoFrameBacking* target = [[PrezentVideoFrameBacking alloc] initWithPixelBuffer:pb cache:tex_cache cvY:cvTex cvUV:nullptr];
        CVPixelBufferRelease(pb);
        return target;
    }

    // Main thread, before committing `cmd` (which renders into `target`). The frame is appended from the
    // command buffer's completion handler, so the render thread never waits for the GPU or the encoder.
    void append_when_rendered(id<MTLCommandBuffer> cmd, PrezentVideoFrameBacking* target) {
        std::shared_ptr<MacRecordingSession> s = session;
        if (!s || !cmd || !target) return;
        // Host-time presentation timestamps: the file plays back at wall-clock speed whatever the present
        // rate is (a fixed frame_index/30 made a 60 s recording 96 s long, and 4x slow motion at 120 Hz).
        const double now = CACurrentMediaTime();
        if (s->first_frame_host_time == 0.0) s->first_frame_host_time = now;
        const CMTime pts = CMTimeMakeWithSeconds(now - s->first_frame_host_time, 90000);
        s->in_flight.fetch_add(1, std::memory_order_acq_rel);
        [cmd addCompletedHandler:^(id<MTLCommandBuffer> cb) {
            const bool rendered = (cb.status == MTLCommandBufferStatusCompleted);
            dispatch_async(s->queue, ^{
                @autoreleasepool {
                    MacRecordingSession& rs = *s;
                    if (rendered && !rs.failed.load(std::memory_order_acquire) &&
                        rs.writer.status == AVAssetWriterStatusWriting && rs.input.readyForMoreMediaData &&
                        (CMTIME_IS_INVALID(rs.last_pts) || CMTimeCompare(pts, rs.last_pts) > 0)) {
                        if ([rs.adaptor appendPixelBuffer:[target pixelBuffer] withPresentationTime:pts]) {
                            rs.last_pts = pts;
                            rs.appended.fetch_add(1, std::memory_order_acq_rel);
                        }
                    }
                    if (rs.writer.status == AVAssetWriterStatusFailed) rs.mark_stopped_by_itself();
                    rs.ready_for_more.store(
                        rs.writer.status == AVAssetWriterStatusWriting && rs.input.readyForMoreMediaData,
                        std::memory_order_release);
                    rs.in_flight.fetch_sub(1, std::memory_order_acq_rel);
                    rs.finish_if_drained();
                }
            });
        }];
    }

    // Main thread: frames appended since the last call (reported to core from here, not from the writer queue).
    uint64_t take_appended_count() {
        return session ? session->appended.exchange(0, std::memory_order_acq_rel) : 0;
    }

    // Non-blocking: the file is finalised on the writer queue once the frames still on the GPU are appended.
    // The destructor (or wait_until_finished) waits for it, so stop-then-quit still leaves a complete file.
    void stop() {
        requested_path.clear();
        std::shared_ptr<MacRecordingSession> s = std::move(session);
        session.reset();
        if (!s) return;
        const CMTime end = (s->first_frame_host_time > 0.0)
            ? CMTimeMakeWithSeconds(CACurrentMediaTime() - s->first_frame_host_time, 90000)
            : kCMTimeZero;
        dispatch_async(s->queue, ^{
            @autoreleasepool {
                s->end_time = end;
                s->finish_if_drained();
            }
        });
    }

    bool wait_until_finished(double timeout_sec) {
        return dispatch_group_wait(finish_group, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(timeout_sec * NSEC_PER_SEC))) == 0;
    }

    ~MacProgramRecorder() {
        stop();
        // Bounded: a dead volume must not hang app shutdown, but a healthy one gets its moov atom written.
        if (!wait_until_finished(5.0)) {
            std::fprintf(stderr, "[prezent_engine] Program recording did not finish within 5 s; the last fragment may be missing.\n");
        }
        if (tex_cache) { CFRelease(tex_cache); tex_cache = nullptr; }
    }
};

// Streaming Multi-GB Audio Player (AVPlayer with bounded 2s lookahead):
// Plays multi-hour 24-bit/96kHz WAV/AIFF/FLAC/MP3 tracks directly from disk in ~2 MB constant RAM!
struct MacAudioPlaylistPlayer {
    PrezentFeedbackRef feedback;
    AVPlayer* player = nil;
    id end_observer = nil;  // AVPlayerItemDidPlayToEndTime token
    std::shared_ptr<std::atomic<bool>> ended;  // set by end_observer: a finished track is not resumed
    std::string active_path;  // last requested path, playable or not: one attempt per change, not one per frame
    int32_t active_channel_start = 1;
    float last_gain_db = 0.0f;
    bool last_muted = false;

    void apply_bus_gain(float gain_db, bool muted) {
        last_gain_db = gain_db;
        last_muted = muted;
        if (player) {
            const float lin = std::clamp(std::pow(10.0f, std::clamp(gain_db, -60.0f, 18.0f) / 20.0f), 0.0f, 2.0f);
            player.volume = std::min(1.0f, lin);
            player.muted = muted ? YES : NO;
        }
    }

    void sync(const std::string& path, int32_t channel_start, float bus_gain_db = 0.0f, bool bus_muted = false) {
        if (path == active_path && channel_start == active_channel_start) {
            if (std::fabs(bus_gain_db - last_gain_db) > 0.05f || bus_muted != last_muted) {
                apply_bus_gain(bus_gain_db, bus_muted);
            }
            // Nothing in the engine pauses this player, but sleep / wake or a lost audio device does:
            // resume, or the track stays silent for the rest of the service.
            if (player && player.rate == 0.0f && player.currentItem.status == AVPlayerItemStatusReadyToPlay &&
                !ended->load(std::memory_order_acquire)) {
                [player play];
            }
            return;
        }
        stop();
        active_path = path;
        active_channel_start = channel_start;
        last_gain_db = bus_gain_db;
        last_muted = bus_muted;
        if (path.empty()) return;

        NSURL* url = prezent_file_url_from_utf8(path);
        if (!url || ![[NSFileManager defaultManager] fileExistsAtPath:url.path]) {
            std::fprintf(stderr, "[prezent_engine] Audio track not found: %s\n", path.c_str());
            if (feedback) feedback->post("Audio " + prezent_quoted_file_name(path) + " can't be found.");
            return;
        }

        // No AVURLAssetPreferPreciseDurationAndTimingKey: passing it, even as NO (the default), makes WAV /
        // AIFF / CAF items fail with -11800 / -17770 on macOS 27 - the track "played" in total silence.
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:nil];
        // The file exists but may not be audio at all: AVPlayer just stays silent. Report it (off this thread).
        PrezentFeedbackRef fb = feedback;
        const std::string label = prezent_quoted_file_name(path);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [asset loadValuesAsynchronouslyForKeys:@[@"playable"] completionHandler:^{
            if ([asset statusOfValueForKey:@"playable" error:nil] == AVKeyValueStatusLoaded && asset.isPlayable) return;
            std::fprintf(stderr, "[prezent_engine] Audio track cannot be played: %s\n", label.c_str());
            if (fb) fb->post("Audio " + label + " can't be played (damaged or unsupported file).");
        }];
#pragma clang diagnostic pop
        AVPlayerItem* item = [AVPlayerItem playerItemWithAsset:asset];
        if (@available(macOS 10.12, *)) {
            item.preferredForwardBufferDuration = 2.0;
        }
        AVPlayer* p = [AVPlayer playerWithPlayerItem:item];
        p.automaticallyWaitsToMinimizeStalling = NO;
        std::shared_ptr<std::atomic<bool>> ended_flag = std::make_shared<std::atomic<bool>>(false);
        ended = ended_flag;
        end_observer = [[NSNotificationCenter defaultCenter]
            addObserverForName:AVPlayerItemDidPlayToEndTimeNotification
                        object:item
                         queue:nil
                    usingBlock:^(__unused NSNotification* note) {
                        ended_flag->store(true, std::memory_order_release);
                    }];
        player = p;
        apply_bus_gain(bus_gain_db, bus_muted);
        [p play];
    }

    void stop() {
        if (end_observer) {
            [[NSNotificationCenter defaultCenter] removeObserver:end_observer];
            end_observer = nil;
        }
        if (player) {
            [player pause];
            [player replaceCurrentItemWithPlayerItem:nil];
            player = nil;
        }
        active_path.clear();
    }

    ~MacAudioPlaylistPlayer() { stop(); }
};

// Converts a host time (mach_absolute_time ticks: CoreAudio mHostTime, CMClockGetHostTimeClock, CVTimeStamp)
// to the std::chrono::steady_clock timeline in ns. They are NOT the same clock: libc++'s steady_clock on Apple
// is mach_continuous_time, which keeps counting while the Mac sleeps, and host time does not, so after any
// sleep since boot the two differ by the total time asleep. Real-time safe (two commpage reads).
static int64_t mac_host_time_to_steady_ns(uint64_t host_time, uint64_t timebase_numer, uint64_t timebase_denom) noexcept {
    const uint64_t host_now = mach_absolute_time();
    const int64_t steady_now = prezent::av::AvSyncClock::now_ns();
    if (timebase_denom == 0) return steady_now;
    const __int128 dt_ticks = static_cast<__int128>(host_time) - static_cast<__int128>(host_now);
    return steady_now + static_cast<int64_t>((dt_ticks * static_cast<__int128>(timebase_numer)) /
                                             static_cast<__int128>(timebase_denom));
}

// Tier 2.3: Real-Time CoreAudio (AVAudioEngine) Multi-Bus Worship Pad + A/V Delay + Optional NDI Audio Output
// Boots lazily ONLY when a worship pad is active and shuts down after fade-out completes (~0% idle CPU).
struct MacWorshipPadAudioEngine {
    struct SharedRenderState {
        std::atomic<PrezentEngine*> core{nullptr};
        std::atomic<int32_t> channel_start{1};
        std::atomic<int32_t> channel_count{2};
        std::atomic<float> gain_lin{1.0f};
        std::atomic<bool> muted{false};
        std::atomic<int32_t> delay_ms{0};         // room speakers
        std::atomic<int32_t> stream_delay_ms{0};  // NDI-embedded copy
        std::atomic<bool> ndi_embed{false};
        std::atomic<bool> pad_active{false};
        std::atomic<bool> av_sync_active{false};
        std::atomic<bool> av_sync_blackout{false};
        std::atomic<int64_t> av_sync_epoch_ns{0};
        std::atomic<int64_t> output_latency_ns{12000000LL};
        std::atomic<uint32_t> silent_callbacks{0};
        // Audio-thread-only delay ring buffers & scratch (zero allocations after init)
        // The NDI copy is tapped BEFORE the room delay and gets its own (stream) delay: the stream's picture
        // has none of the projector latency the room delay compensates.
        prezent::av::AudioDelayLine delay_line;              // pads -> room
        prezent::av::AudioDelayLine stream_delay_line;       // pads -> NDI
        prezent::av::AudioDelayLine sync_delay_line;         // pip -> room
        prezent::av::AudioDelayLine sync_stream_delay_line;  // pip -> NDI
        prezent::av::AudioDelayLine sync_no_delay;           // never prepared: the synth then skips its own delay
        prezent::av::AvSyncAudioSynth sync_synth;
        prezent::av::SmoothGainRamp gain_ramp;
        std::vector<float> stereo_scratch;
        std::vector<float> ndi_scratch;
        std::vector<float> sync_scratch;
        std::vector<float> sync_stream_scratch;
        bool ndi_was_on = false;   // audio thread only
        bool sync_was_on = false;  // audio thread only
        std::atomic<bool> config_changed{false};
    };

    AVAudioEngine* engine = nil;
    AVAudioSourceNode* source_node = nil;
    id config_observer = nil;
    std::shared_ptr<SharedRenderState> state = std::make_shared<SharedRenderState>();
    bool running = false;

    double measured_output_latency_ms() const noexcept {
        return static_cast<double>(state->output_latency_ns.load(std::memory_order_acquire)) * 1e-6;
    }

    void sync(PrezentEngine* core, bool av_sync_on = false, int64_t av_sync_epoch = 0, bool blackout = false) {
        if (!core) return;
        PrezentWorshipPadState pad{};
        const bool have_pad = (prezent_get_worship_pad_state(core, &pad) == PREZENT_OK && pad.active != 0);

        int32_t ch_start = 1, ch_count = 2;
        float gain_db = 0.0f;
        bool muted = false;
        PrezentAudioBusSummary buses[16]{};
        const int32_t n_buses = prezent_list_audio_buses(core, buses, 16);
        for (int32_t i = 0; i < n_buses; ++i) {
            if (std::strcmp(buses[i].id, pad.bus_id) == 0) {
                ch_start = buses[i].channel_start;
                ch_count = buses[i].channel_count;
                gain_db = buses[i].gain_db;
                muted = buses[i].muted != 0;
                break;
            }
        }

        state->core.store(core, std::memory_order_release);
        state->channel_start.store(ch_start, std::memory_order_release);
        state->channel_count.store(ch_count, std::memory_order_release);
        state->gain_lin.store(std::pow(10.0f, std::clamp(gain_db, -60.0f, 18.0f) / 20.0f), std::memory_order_release);
        state->muted.store(muted, std::memory_order_release);
        state->delay_ms.store(prezent_get_audio_output_delay_ms(core), std::memory_order_release);
        state->stream_delay_ms.store(prezent_get_stream_audio_delay_ms(core), std::memory_order_release);
        state->ndi_embed.store(prezent_get_audio_ndi_embed(core), std::memory_order_release);
        state->pad_active.store(have_pad, std::memory_order_release);
        state->av_sync_active.store(av_sync_on, std::memory_order_release);
        state->av_sync_blackout.store(blackout, std::memory_order_release);
        state->av_sync_epoch_ns.store(av_sync_on ? av_sync_epoch : 0, std::memory_order_release);

        const bool want_running = have_pad || av_sync_on;

        // Hot-swap recovery: rebuild AVAudioEngine cleanly if hardware device or sample rate changed.
        if (running && state->config_changed.exchange(false, std::memory_order_acq_rel)) {
            stop();
            if (want_running) start();
            return;
        }

        if (want_running) {
            state->silent_callbacks.store(0, std::memory_order_release);
            if (!running) start();
        } else if (running && state->silent_callbacks.load(std::memory_order_acquire) > 120) {
            stop();
        }
    }

    void start() {
        if (running) return;
        @autoreleasepool {
            AVAudioEngine* eng = [[AVAudioEngine alloc] init];
            AVAudioFormat* outFmt = [eng.outputNode outputFormatForBus:0];
            if (!outFmt || outFmt.sampleRate <= 0 || outFmt.channelCount == 0) {
                return;
            }
            const double sr = outFmt.sampleRate;
            const uint32_t out_ch = static_cast<uint32_t>(outFmt.channelCount);
            const double lat_sec = [eng.outputNode presentationLatency];
            const int64_t lat_ns = (lat_sec > 0.0005 && lat_sec < 0.25)
                ? static_cast<int64_t>(std::llround(lat_sec * 1e9))
                : 12000000LL;
            state->output_latency_ns.store(lat_ns, std::memory_order_release);
            state->delay_line.prepare(sr, 2, 500);
            state->stream_delay_line.prepare(sr, 2, 500);
            state->sync_delay_line.prepare(sr, 2, 500);
            state->sync_stream_delay_line.prepare(sr, 2, 500);
            state->sync_synth.reset();
            state->gain_ramp.prepare(sr, 15.0);
            state->gain_ramp.snap_to_zero();
            state->stereo_scratch.assign(4096 * 2, 0.0f);
            state->ndi_scratch.assign(4096 * 2, 0.0f);
            state->sync_scratch.assign(4096 * 2, 0.0f);
            state->sync_stream_scratch.assign(4096 * 2, 0.0f);
            state->ndi_was_on = false;
            state->sync_was_on = false;
            state->config_changed.store(false, std::memory_order_release);

            std::shared_ptr<SharedRenderState> st = state;
            mach_timebase_info_data_t tb{};
            mach_timebase_info(&tb);
            const uint64_t timebase_numer = tb.numer;
            const uint64_t timebase_denom = tb.denom;
            AVAudioSourceNode* node = [[AVAudioSourceNode alloc]
                initWithFormat:outFmt
                   renderBlock:^OSStatus(BOOL* isSilence,
                                         const AudioTimeStamp* timestamp,
                                         AVAudioFrameCount frameCount,
                                         AudioBufferList* outputData) {
                if (!outputData || frameCount == 0) return noErr;
                PrezentEngine* c = st->core.load(std::memory_order_acquire);
                const int32_t frames = static_cast<int32_t>(std::min<uint32_t>(frameCount, 4096u));
                if (!c || frames <= 0) {
                    if (isSilence) *isSilence = YES;
                    return noErr;
                }

                float* stereo = st->stereo_scratch.data();
                prezent_render_worship_pad_pcm(c, stereo, frames, static_cast<int32_t>(sr));
                const size_t n_samples = static_cast<size_t>(frames) * 2u;

                const int32_t d_ms = std::clamp(st->delay_ms.load(std::memory_order_acquire), 0, 500);
                const int32_t s_ms = std::clamp(st->stream_delay_ms.load(std::memory_order_acquire), 0, 500);
                const bool want_ndi = st->ndi_embed.load(std::memory_order_acquire);
                float* ndi = st->ndi_scratch.data();
                if (want_ndi) {
                    std::memcpy(ndi, stereo, n_samples * sizeof(float));
                    st->stream_delay_line.process_interleaved(ndi, static_cast<size_t>(frames), s_ms);
                } else if (st->ndi_was_on) {
                    // Off: nothing stale may be sent when it comes back on.
                    st->stream_delay_line.clear();
                    st->sync_stream_delay_line.clear();
                }
                st->ndi_was_on = want_ndi;
                st->delay_line.process_interleaved(stereo, static_cast<size_t>(frames), d_ms);

                // A/V sync calibration pip, through its own copies of the room and stream delays, mixed in BEFORE
                // the bus gain so the operator's fader and mute control it like any other program audio.
                const bool sync_on = st->av_sync_active.load(std::memory_order_acquire);
                const bool sync_blackout = st->av_sync_blackout.load(std::memory_order_acquire);
                if (sync_on && !sync_blackout) {
                    const int64_t ep = st->av_sync_epoch_ns.load(std::memory_order_acquire);
                    const int64_t hw_lat_ns = st->output_latency_ns.load(std::memory_order_acquire);
                    // The render timestamp says when this buffer starts playing (before device latency); fall
                    // back to "now" when the host time is not valid.
                    int64_t buffer_host_ns = prezent::av::AvSyncClock::now_ns();
                    if (timestamp && (timestamp->mFlags & kAudioTimeStampHostTimeValid) != 0) {
                        buffer_host_ns = mac_host_time_to_steady_ns(timestamp->mHostTime, timebase_numer, timebase_denom);
                    }
                    // Rendered ONCE per callback (the synth advances its clock), undelayed, then delayed per path.
                    float* sync_buf = st->sync_scratch.data();
                    st->sync_synth.render_stereo(
                        sync_buf, static_cast<size_t>(frames), sr,
                        ep, buffer_host_ns, hw_lat_ns, 0, st->sync_no_delay);
                    if (want_ndi) {
                        float* sync_stream = st->sync_stream_scratch.data();
                        std::memcpy(sync_stream, sync_buf, n_samples * sizeof(float));
                        st->sync_stream_delay_line.process_interleaved(sync_stream, static_cast<size_t>(frames), s_ms);
                        for (size_t i = 0; i < n_samples; ++i) ndi[i] += sync_stream[i];
                    }
                    st->sync_delay_line.process_interleaved(sync_buf, static_cast<size_t>(frames), d_ms);
                    for (size_t i = 0; i < n_samples; ++i) stereo[i] += sync_buf[i];
                    st->sync_was_on = true;
                } else if (st->sync_was_on) {
                    st->sync_synth.reset();
                    st->sync_delay_line.clear();
                    st->sync_stream_delay_line.clear();
                    st->sync_was_on = false;
                }

                // One gain value per sample for both paths: the stream hears exactly what the room hears.
                const bool is_muted = st->muted.load(std::memory_order_acquire);
                const float target_gain = is_muted ? 0.0f : st->gain_lin.load(std::memory_order_acquire);
                float peak = 0.0f;
                float ndi_peak = 0.0f;
                for (int32_t i = 0; i < frames; ++i) {
                    const float g = st->gain_ramp.next(target_gain);
                    const float l = prezent::av::soft_limit_sample(stereo[i * 2 + 0] * g);
                    const float r = prezent::av::soft_limit_sample(stereo[i * 2 + 1] * g);
                    stereo[i * 2 + 0] = l;
                    stereo[i * 2 + 1] = r;
                    peak = std::max(peak, std::max(std::fabs(l), std::fabs(r)));
                    if (want_ndi) {
                        const float nl = prezent::av::soft_limit_sample(ndi[i * 2 + 0] * g);
                        const float nr = prezent::av::soft_limit_sample(ndi[i * 2 + 1] * g);
                        ndi[i * 2 + 0] = nl;
                        ndi[i * 2 + 1] = nr;
                        ndi_peak = std::max(ndi_peak, std::max(std::fabs(nl), std::fabs(nr)));
                    }
                }

                // The stream's delayed tail still counts as activity.
                if (std::max(peak, ndi_peak) < 1e-5f && !st->pad_active.load(std::memory_order_acquire) && !sync_on) {
                    st->silent_callbacks.fetch_add(1, std::memory_order_relaxed);
                } else {
                    st->silent_callbacks.store(0, std::memory_order_relaxed);
                }

                int32_t start0 = std::max(0, st->channel_start.load(std::memory_order_acquire) - 1);
                if (start0 >= static_cast<int32_t>(out_ch)) start0 = 0;
                const int32_t bus_cnt = std::max(1, std::min<int32_t>(st->channel_count.load(std::memory_order_acquire), static_cast<int32_t>(out_ch) - start0));

                const bool non_interleaved = (outputData->mNumberBuffers == out_ch);
                if (non_interleaved) {
                    for (uint32_t ch = 0; ch < outputData->mNumberBuffers; ++ch) {
                        float* dst = static_cast<float*>(outputData->mBuffers[ch].mData);
                        if (!dst) continue;
                        const int32_t rel = static_cast<int32_t>(ch) - start0;
                        if (rel >= 0 && rel < bus_cnt) {
                            const int src_ch = (bus_cnt == 1) ? -1 : (rel % 2);
                            for (int32_t i = 0; i < frames; ++i) {
                                dst[i] = (src_ch < 0)
                                    ? 0.5f * (stereo[i * 2] + stereo[i * 2 + 1])
                                    : stereo[i * 2 + src_ch];
                            }
                            for (uint32_t i = static_cast<uint32_t>(frames); i < frameCount; ++i) dst[i] = 0.0f;
                        } else {
                            std::memset(dst, 0, frameCount * sizeof(float));
                        }
                    }
                } else if (outputData->mNumberBuffers >= 1 && outputData->mBuffers[0].mData) {
                    float* dst = static_cast<float*>(outputData->mBuffers[0].mData);
                    std::memset(dst, 0, frameCount * out_ch * sizeof(float));
                    for (int32_t i = 0; i < frames; ++i) {
                        for (int32_t c = 0; c < bus_cnt; ++c) {
                            dst[static_cast<size_t>(i) * out_ch + static_cast<size_t>(start0 + c)] =
                                (bus_cnt == 1) ? 0.5f * (stereo[i * 2] + stereo[i * 2 + 1]) : stereo[i * 2 + (c % 2)];
                        }
                    }
                }

                if (want_ndi && ndi_peak > 1e-5f) {
                    prezent_ndi_submit_audio_f32(c, ndi, static_cast<int32_t>(sr), 2, frames);
                }
                return noErr;
            }];

            [eng attachNode:node];
            [eng connect:node to:eng.mainMixerNode format:outFmt];
            NSError* err = nil;
            if ([eng startAndReturnError:&err]) {
                engine = eng;
                source_node = node;
                config_observer = [[NSNotificationCenter defaultCenter]
                    addObserverForName:AVAudioEngineConfigurationChangeNotification
                                object:eng
                                 queue:nil
                            usingBlock:^(__unused NSNotification* note) {
                                st->config_changed.store(true, std::memory_order_release);
                            }];
                running = true;
            }
        }
    }

    void stop() {
        state->core.store(nullptr, std::memory_order_release);
        if (config_observer) {
            [[NSNotificationCenter defaultCenter] removeObserver:config_observer];
            config_observer = nil;
        }
        if (engine) {
            [engine stop];
            if (source_node) {
                [engine detachNode:source_node];
                source_node = nil;
            }
            engine = nil;
        }
        running = false;
    }

    ~MacWorshipPadAudioEngine() { stop(); }
};

struct PreparedMacVideo {
    std::string path;
    AVURLAsset* asset = nil;
    double video_fps = 60.0;
    double duration_sec = 0.0;
    uint32_t video_width = 0;
    uint32_t video_height = 0;
    bool prefers_10bit = false;
    bool has_audio = false;
    bool is_foreground = false;
    uint8_t end_action = PREZENT_MEDIA_END_HOLD;
    bool valid = false;
    const char* error = "";  // why !valid (static string, shown to the operator)
};

PreparedMacVideo prepare_video_asset_background(
    const std::string& path,
    bool enable_10bit,
    bool is_foreground = false,
    uint8_t end_action = PREZENT_MEDIA_END_HOLD) {
    PreparedMacVideo out{};
    out.path = path;
    out.is_foreground = is_foreground;
    out.end_action = end_action;
    @autoreleasepool {
        NSURL* url = prezent_file_url_from_utf8(path);
        if (!url || ![[NSFileManager defaultManager] fileExistsAtPath:url.path]) {
            out.error = "file not found";
            return out;
        }

        // Precise duration & sample-accurate timing for video containers (MP4/MOV/M4V) prevents VBR AAC seek drift.
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetPreferPreciseDurationAndTimingKey: @YES}];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray<AVAssetTrack*>* vtracks = [asset tracksWithMediaType:AVMediaTypeVideo];
        // Corrupt, audio-only or undecodable (e.g. Xvid / VP9) files never deliver a frame: reject them here
        // instead of attaching a player that keeps the render loop spinning on nothing.
        if (vtracks.count == 0) {
            out.error = "damaged or unsupported file";
            return out;
        }
        AVAssetTrack* trk = vtracks[0];
        if (!trk.isDecodable || !asset.isPlayable) {
            out.error = "unsupported format";
            return out;
        }
        out.has_audio = ([asset tracksWithMediaType:AVMediaTypeAudio].count > 0);
        const CMTime dur = asset.duration;
        if (CMTIME_IS_NUMERIC(dur)) {
            const double sec = CMTimeGetSeconds(dur);
            if (std::isfinite(sec) && sec > 0.0) out.duration_sec = sec;
        }
#pragma clang diagnostic pop
        out.video_fps = trk.nominalFrameRate > 0.0f ? static_cast<double>(trk.nominalFrameRate) : 60.0;
        const CGSize nat = trk.naturalSize;
        // A damaged header can carry NaN / absurd sizes; converting those to an integer is undefined.
        const auto to_px = [](CGFloat v) { v = std::abs(v); return (v <= 65535.0) ? static_cast<uint32_t>(v) : 0u; };
        out.video_width = to_px(nat.width);
        out.video_height = to_px(nat.height);
        if (enable_10bit && trk.formatDescriptions.count > 0) {
            CMFormatDescriptionRef fdesc = (__bridge CMFormatDescriptionRef)trk.formatDescriptions[0];
            const FourCharCode codec = CMFormatDescriptionGetMediaSubType(fdesc);
            if (codec == kCMVideoCodecType_HEVC || codec == kCMVideoCodecType_AppleProRes422 ||
                codec == kCMVideoCodecType_AppleProRes422HQ || codec == kCMVideoCodecType_AppleProRes4444) {
                out.prefers_10bit = true;
            }
        }
        out.asset = asset;
        out.valid = true;
    }
    return out;
}

// Lock-free control block shared between the render thread and per-item MTAudioProcessingTap instances.
// Each tap owns its own DSP delay/ramp instance so overlapping gapless loop handoffs are 100% data-race-free.
struct MacVideoAudioControl {
    std::atomic<float> target_gain{0.0f};
    std::atomic<int32_t> delay_ms{0};         // room speakers
    std::atomic<int32_t> stream_delay_ms{0};  // NDI-embedded copy
    std::atomic<bool> ndi_embed{false};
    std::atomic<PrezentEngine*> core{nullptr};
    std::atomic<uint64_t> flush_epoch{0};
    // Live audio-render telemetry (also enables deterministic A/V lip-sync verification).
    std::atomic<uint64_t> processed_frames{0};
    std::atomic<double> sample_rate{48000.0};
    std::atomic<float> last_peak{0.0f};
    std::atomic<double> last_loud_host_time{0.0};
    std::atomic<double> last_loud_pts_sec{-1.0};
};

struct MacVideoAudioTapInstance {
    std::shared_ptr<MacVideoAudioControl> control;
    bool is_loop_continuation = false;
    bool is_float = false;
    bool is_non_interleaved = true;
    uint32_t channels = 2;
    double sample_rate = 48000.0;
    uint64_t seen_flush_epoch = 0;
    bool prev_loud_burst = false;
    prezent::av::AudioDelayLine delay_line;      // room
    prezent::av::AudioDelayLine ndi_delay_line;  // stereo NDI copy, tapped before the room delay
    bool ndi_was_on = false;
    prezent::av::SmoothGainRamp gain_ramp;
    std::vector<float> ndi_stereo;
};

static void mac_video_tap_init(MTAudioProcessingTapRef tap, void* clientInfo, void** tapStorageOut) {
    (void)tap;
    *tapStorageOut = clientInfo;
}

static void mac_video_tap_finalize(MTAudioProcessingTapRef tap) {
    auto* inst = static_cast<MacVideoAudioTapInstance*>(MTAudioProcessingTapGetStorage(tap));
    delete inst;
}

static void mac_video_tap_prepare(
    MTAudioProcessingTapRef tap,
    CMItemCount maxFrames,
    const AudioStreamBasicDescription* processingFormat) {
    auto* inst = static_cast<MacVideoAudioTapInstance*>(MTAudioProcessingTapGetStorage(tap));
    if (!inst || !processingFormat) return;
    inst->sample_rate = (processingFormat->mSampleRate >= 8000.0 && processingFormat->mSampleRate <= 384000.0)
        ? processingFormat->mSampleRate : 48000.0;
    inst->channels = std::clamp<uint32_t>(processingFormat->mChannelsPerFrame, 1u, 8u);
    inst->is_float = ((processingFormat->mFormatFlags & kAudioFormatFlagIsFloat) != 0) &&
                     (processingFormat->mBitsPerChannel == 32);
    inst->is_non_interleaved = ((processingFormat->mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0);
    inst->delay_line.prepare(inst->sample_rate, inst->channels, 500);
    inst->ndi_delay_line.prepare(inst->sample_rate, 2, 500);
    inst->ndi_was_on = false;
    inst->gain_ramp.prepare(inst->sample_rate, 15.0);
    if (inst->control) {
        inst->seen_flush_epoch = inst->control->flush_epoch.load(std::memory_order_acquire);
        inst->control->sample_rate.store(inst->sample_rate, std::memory_order_release);
        if (inst->is_loop_continuation) {
            inst->gain_ramp.snap_to(inst->control->target_gain.load(std::memory_order_acquire));
        } else {
            inst->gain_ramp.snap_to_zero();
        }
    } else {
        inst->gain_ramp.snap_to_zero();
    }
    const size_t cap = std::max<size_t>(static_cast<size_t>(std::max<CMItemCount>(maxFrames, 512)), 4096u);
    inst->ndi_stereo.assign(cap * 2u, 0.0f);
}

static void mac_video_tap_unprepare(MTAudioProcessingTapRef tap) {
    auto* inst = static_cast<MacVideoAudioTapInstance*>(MTAudioProcessingTapGetStorage(tap));
    if (!inst) return;
    inst->delay_line.clear();
    inst->ndi_delay_line.clear();
}

static void mac_video_tap_process(
    MTAudioProcessingTapRef tap,
    CMItemCount numberFrames,
    MTAudioProcessingTapFlags flags,
    AudioBufferList* bufferListInOut,
    CMItemCount* numberFramesOut,
    MTAudioProcessingTapFlags* flagsOut) {
    (void)flags;
    CMTimeRange timeRange = kCMTimeRangeInvalid;
    const OSStatus st = MTAudioProcessingTapGetSourceAudio(
        tap, numberFrames, bufferListInOut, flagsOut, &timeRange, numberFramesOut);
    if (st != noErr || !bufferListInOut || !numberFramesOut || *numberFramesOut <= 0) return;

    auto* inst = static_cast<MacVideoAudioTapInstance*>(MTAudioProcessingTapGetStorage(tap));
    if (!inst || !inst->control || !inst->is_float) return;

    const size_t frames = static_cast<size_t>(*numberFramesOut);
    const uint64_t cur_flush = inst->control->flush_epoch.load(std::memory_order_acquire);
    if (cur_flush != inst->seen_flush_epoch) {
        inst->seen_flush_epoch = cur_flush;
        inst->prev_loud_burst = false;
        inst->delay_line.clear();
        inst->ndi_delay_line.clear();
        inst->gain_ramp.snap_to_zero();
    }

    const int32_t d_ms = std::clamp(inst->control->delay_ms.load(std::memory_order_acquire), 0, 500);
    const int32_t s_ms = std::clamp(inst->control->stream_delay_ms.load(std::memory_order_acquire), 0, 500);
    const float target_gain = inst->control->target_gain.load(std::memory_order_acquire);
    const bool want_ndi = inst->control->ndi_embed.load(std::memory_order_acquire);
    PrezentEngine* core_ptr = want_ndi ? inst->control->core.load(std::memory_order_acquire) : nullptr;
    const size_t ndi_frames = (core_ptr && !inst->ndi_stereo.empty())
        ? std::min(frames, inst->ndi_stereo.size() / 2u) : 0u;
    if (ndi_frames == 0 && inst->ndi_was_on) inst->ndi_delay_line.clear();  // nothing stale when it comes back
    inst->ndi_was_on = (ndi_frames > 0);
    float* ndi = inst->ndi_stereo.data();

    float quantum_peak = 0.0f;
    float ndi_peak = 0.0f;
    size_t loud_frame_idx = frames;

    if (inst->is_non_interleaved) {
        const uint32_t num_ch = std::min<uint32_t>(bufferListInOut->mNumberBuffers, inst->channels);
        float* ch_ptrs[8]{};
        for (uint32_t ch = 0; ch < num_ch; ++ch) {
            ch_ptrs[ch] = static_cast<float*>(bufferListInOut->mBuffers[ch].mData);
        }
        // The NDI copy is taken before the room delay and runs through the stream delay instead.
        if (ndi_frames > 0) {
            for (size_t f = 0; f < ndi_frames; ++f) {
                const float l = (num_ch >= 1 && ch_ptrs[0]) ? ch_ptrs[0][f] : 0.0f;
                const float r = (num_ch >= 2 && ch_ptrs[1]) ? ch_ptrs[1][f] : l;
                ndi[f * 2u + 0u] = l;
                ndi[f * 2u + 1u] = r;
            }
            inst->ndi_delay_line.process_interleaved(ndi, ndi_frames, s_ms);
        }
        inst->delay_line.process_non_interleaved(ch_ptrs, num_ch, frames, d_ms);

        for (size_t f = 0; f < frames; ++f) {
            const float g = inst->gain_ramp.next(target_gain);
            float f_raw_peak = 0.0f;
            float f_peak = 0.0f;
            for (uint32_t ch = 0; ch < num_ch; ++ch) {
                if (!ch_ptrs[ch]) continue;
                const float raw = ch_ptrs[ch][f];
                f_raw_peak = std::max(f_raw_peak, std::fabs(raw));
                const float v = prezent::av::soft_limit_sample(raw * g);
                ch_ptrs[ch][f] = v;
                f_peak = std::max(f_peak, std::fabs(v));
            }
            if (f < ndi_frames) {
                const float l = prezent::av::soft_limit_sample(ndi[f * 2u + 0u] * g);
                const float r = prezent::av::soft_limit_sample(ndi[f * 2u + 1u] * g);
                ndi[f * 2u + 0u] = l;
                ndi[f * 2u + 1u] = r;
                ndi_peak = std::max(ndi_peak, std::max(std::fabs(l), std::fabs(r)));
            }
            if (f_peak > quantum_peak) quantum_peak = f_peak;
            if (!inst->prev_loud_burst && f_raw_peak > 0.25f) {
                inst->prev_loud_burst = true;
                if (loud_frame_idx == frames) loud_frame_idx = f;
            } else if (inst->prev_loud_burst && f_raw_peak < 0.02f) {
                inst->prev_loud_burst = false;
            }
        }
    } else if (bufferListInOut->mNumberBuffers >= 1 && bufferListInOut->mBuffers[0].mData) {
        auto* data = static_cast<float*>(bufferListInOut->mBuffers[0].mData);
        const uint32_t num_ch = inst->channels;
        if (ndi_frames > 0) {
            for (size_t f = 0; f < ndi_frames; ++f) {
                const float* fp = data + f * num_ch;
                const float l = (num_ch >= 1) ? fp[0] : 0.0f;
                const float r = (num_ch >= 2) ? fp[1] : l;
                ndi[f * 2u + 0u] = l;
                ndi[f * 2u + 1u] = r;
            }
            inst->ndi_delay_line.process_interleaved(ndi, ndi_frames, s_ms);
        }
        inst->delay_line.process_interleaved(data, frames, d_ms);

        for (size_t f = 0; f < frames; ++f) {
            const float g = inst->gain_ramp.next(target_gain);
            float* fp = data + f * num_ch;
            float f_raw_peak = 0.0f;
            float f_peak = 0.0f;
            for (uint32_t ch = 0; ch < num_ch; ++ch) {
                const float raw = fp[ch];
                f_raw_peak = std::max(f_raw_peak, std::fabs(raw));
                const float v = prezent::av::soft_limit_sample(raw * g);
                fp[ch] = v;
                f_peak = std::max(f_peak, std::fabs(v));
            }
            if (f < ndi_frames) {
                const float l = prezent::av::soft_limit_sample(ndi[f * 2u + 0u] * g);
                const float r = prezent::av::soft_limit_sample(ndi[f * 2u + 1u] * g);
                ndi[f * 2u + 0u] = l;
                ndi[f * 2u + 1u] = r;
                ndi_peak = std::max(ndi_peak, std::max(std::fabs(l), std::fabs(r)));
            }
            if (f_peak > quantum_peak) quantum_peak = f_peak;
            if (!inst->prev_loud_burst && f_raw_peak > 0.25f) {
                inst->prev_loud_burst = true;
                if (loud_frame_idx == frames) loud_frame_idx = f;
            } else if (inst->prev_loud_burst && f_raw_peak < 0.02f) {
                inst->prev_loud_burst = false;
            }
        }
    }

    inst->control->processed_frames.fetch_add(frames, std::memory_order_relaxed);
    inst->control->last_peak.store(quantum_peak, std::memory_order_relaxed);
    if (loud_frame_idx < frames) {
        const double host_now = CACurrentMediaTime() + (static_cast<double>(loud_frame_idx) / inst->sample_rate);
        inst->control->last_loud_host_time.store(host_now, std::memory_order_release);
        if (CMTIME_IS_NUMERIC(timeRange.start)) {
            const double pts = CMTimeGetSeconds(timeRange.start) + (static_cast<double>(loud_frame_idx) / inst->sample_rate);
            if (std::isfinite(pts)) {
                inst->control->last_loud_pts_sec.store(pts, std::memory_order_release);
            }
        }
    }

    if (ndi_frames > 0 && core_ptr && ndi_peak > 1e-5f) {
        prezent_ndi_submit_audio_f32(
            core_ptr, ndi,
            static_cast<int32_t>(inst->sample_rate), 2, static_cast<int32_t>(ndi_frames));
    }
}

static AVMutableAudioMix* build_video_audio_mix(
    AVAsset* asset,
    const std::shared_ptr<MacVideoAudioControl>& control,
    bool is_loop_continuation,
    bool* out_tap_attached) {
    if (out_tap_attached) *out_tap_attached = false;
    if (!asset || !control) return nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    NSArray<AVAssetTrack*>* atracks = [asset tracksWithMediaType:AVMediaTypeAudio];
#pragma clang diagnostic pop
    if (atracks.count == 0) return nil;

    NSMutableArray<AVAudioMixInputParameters*>* params_list = [NSMutableArray arrayWithCapacity:atracks.count];
    for (AVAssetTrack* track in atracks) {
        auto* inst = new MacVideoAudioTapInstance();
        inst->control = control;
        inst->is_loop_continuation = is_loop_continuation;

        MTAudioProcessingTapCallbacks callbacks{};
        callbacks.version = kMTAudioProcessingTapCallbacksVersion_0;
        callbacks.clientInfo = inst;
        callbacks.init = mac_video_tap_init;
        callbacks.finalize = mac_video_tap_finalize;
        callbacks.prepare = mac_video_tap_prepare;
        callbacks.unprepare = mac_video_tap_unprepare;
        callbacks.process = mac_video_tap_process;

        MTAudioProcessingTapRef tap = nullptr;
        const OSStatus err = MTAudioProcessingTapCreate(
            kCFAllocatorDefault, &callbacks, kMTAudioProcessingTapCreationFlag_PostEffects, &tap);
        if (err != noErr || !tap) {
            delete inst;
            continue;
        }
        AVMutableAudioMixInputParameters* input_params = [AVMutableAudioMixInputParameters audioMixInputParametersWithTrack:track];
        input_params.audioTapProcessor = tap;
        CFRelease(tap);
        [params_list addObject:input_params];
    }
    if (params_list.count == 0) return nil;
    AVMutableAudioMix* mix = [AVMutableAudioMix audioMix];
    mix.inputParameters = params_list;
    if (out_tap_attached) *out_tap_attached = true;
    return mix;
}

struct ZeroCopyVideoPlayerMac {
    struct QueuedVideoItem {
        AVPlayerItem* item = nil;
        AVPlayerItemVideoOutput* output = nil;
    };

    PrezentFeedbackRef feedback;
    AVQueuePlayer* player = nil;
    AVURLAsset* cached_asset = nil;
    AVPlayerItem* item = nil;
    AVPlayerItemVideoOutput* video_output = nil;
    std::vector<QueuedVideoItem> queued_items;
    std::shared_ptr<MacVideoAudioControl> audio_control = std::make_shared<MacVideoAudioControl>();
    bool tap_attached = false;
    bool has_audio = false;
    bool system_muted = false;

    id loop_observer = nil;  // AVPlayerItemDidPlayToEndTime token
    id fail_observer = nil;  // AVPlayerItemFailedToPlayToEndTime token
    id stall_observer = nil; // AVPlayerItemPlaybackStalled token
    std::shared_ptr<std::atomic<bool>> eof_reached;   // set by loop_observer on item end
    std::shared_ptr<std::atomic<bool>> play_failed;   // set by fail_observer (which may fire after stop())
    std::shared_ptr<std::atomic<bool>> play_stalled;  // set by stall_observer, consumed by the next frame
    std::shared_ptr<std::atomic<int>> seek_state;     // 0=idle, 1=in_flight, 2=completed
    bool has_pending_seek = false;
    double pending_seek_sec = 0.0;

    CVMetalTextureCacheRef texture_cache = nullptr;
    MetalVideoFrame current_frame{};  // owns its CoreVideo backing: held across the loop seam and stalls
    std::string active_path;
    bool failed = false;  // the requested video cannot be played (surfaced through telemetry)
    bool has_delivered_frame = false;  // true once the current clip has produced at least one decoded frame
    double video_fps = 0.0;
    uint32_t video_width = 0;
    uint32_t video_height = 0;
    bool is_10bit_p010 = false;
    bool prefer_10bit = true;
    bool prefers_10bit_source = false;

    // Tier 1.4: Foreground vs Background Transport State
    bool is_foreground = false;
    bool is_looping = true;
    bool user_paused = false;
    bool user_muted = false;
    float volume = 1.0f;
    double duration_sec = 0.0;
    double position_sec = 0.0;
    double trim_in_sec = 0.0;
    double trim_out_sec = 0.0;
    uint8_t end_action = PREZENT_MEDIA_END_HOLD;
    bool end_action_triggered = false;

    // Drops the texture cache too (it belongs to one MTLDevice); it is re-created lazily on the next attach.
    void reset_device() {
        stop();
        if (texture_cache) { CFRelease(texture_cache); texture_cache = nullptr; }
    }

    void init(id<MTLDevice> device) {
        if (texture_cache) { CFRelease(texture_cache); texture_cache = nullptr; }
        if (device) {
            CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device, nullptr, &texture_cache);
        }
    }

    void detach_core() {
        if (audio_control) {
            audio_control->core.store(nullptr, std::memory_order_release);
        }
    }

    void sync_audio_routing(PrezentEngine* core) {
        if (!audio_control) return;
        audio_control->core.store(core, std::memory_order_release);
        if (core) {
            audio_control->delay_ms.store(prezent_get_audio_output_delay_ms(core), std::memory_order_release);
            audio_control->stream_delay_ms.store(prezent_get_stream_audio_delay_ms(core), std::memory_order_release);
            audio_control->ndi_embed.store(prezent_get_audio_ndi_embed(core), std::memory_order_release);
        }
    }

    void remove_item_observers() {
        if (loop_observer) {
            [[NSNotificationCenter defaultCenter] removeObserver:loop_observer];
            loop_observer = nil;
        }
        if (fail_observer) {
            [[NSNotificationCenter defaultCenter] removeObserver:fail_observer];
            fail_observer = nil;
        }
        if (stall_observer) {
            [[NSNotificationCenter defaultCenter] removeObserver:stall_observer];
            stall_observer = nil;
        }
    }

    void bind_item_observers(AVPlayerItem* target_item) {
        remove_item_observers();
        if (!target_item) return;

        std::shared_ptr<std::atomic<bool>> eof_flag = std::make_shared<std::atomic<bool>>(false);
        eof_reached = eof_flag;
        loop_observer = [[NSNotificationCenter defaultCenter]
            addObserverForName:AVPlayerItemDidPlayToEndTimeNotification
                        object:target_item
                         queue:nil
                    usingBlock:^(__unused NSNotification* note) {
                        eof_flag->store(true, std::memory_order_release);
                    }];
        std::shared_ptr<std::atomic<bool>> failed_flag = std::make_shared<std::atomic<bool>>(false);
        play_failed = failed_flag;
        fail_observer = [[NSNotificationCenter defaultCenter]
            addObserverForName:AVPlayerItemFailedToPlayToEndTimeNotification
                        object:target_item
                         queue:nil
                    usingBlock:^(__unused NSNotification* note) {
                        failed_flag->store(true, std::memory_order_release);
                    }];
        std::shared_ptr<std::atomic<bool>> stalled_flag = std::make_shared<std::atomic<bool>>(false);
        play_stalled = stalled_flag;
        stall_observer = [[NSNotificationCenter defaultCenter]
            addObserverForName:AVPlayerItemPlaybackStalledNotification
                        object:target_item
                         queue:nil
                    usingBlock:^(__unused NSNotification* note) {
                        stalled_flag->store(true, std::memory_order_release);
                    }];
    }

    QueuedVideoItem make_player_item(AVURLAsset* asset, bool is_loop_continuation) {
        QueuedVideoItem q{};
        if (!asset) return q;
        AVPlayerItem* pi = [AVPlayerItem playerItemWithAsset:asset];
        // Bound forward RAM read-ahead to 2 seconds so 50–100 GB 4K/8K videos never hoard Unified Memory!
        if (@available(macOS 10.12, *)) {
            pi.preferredForwardBufferDuration = 2.0;
        }
        pi.canUseNetworkResourcesForLiveStreamingWhilePaused = NO;

        // Native Apple Media Engine bi-planar P010 (10-bit HDR) or NV12 (8-bit 420v) with IOSurface + Metal zero-copy!
        const OSType reqFmt = (prefer_10bit && prefers_10bit_source)
            ? kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange
            : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
        NSDictionary* attrs = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey: @(reqFmt),
            (NSString*)kCVPixelBufferMetalCompatibilityKey: @YES,
            (NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}
        };
        AVPlayerItemVideoOutput* vo = [[AVPlayerItemVideoOutput alloc] initWithPixelBufferAttributes:attrs];
        vo.suppressesPlayerRendering = YES;
        [pi addOutput:vo];

        if (has_audio) {
            bool attached = false;
            AVMutableAudioMix* mix = build_video_audio_mix(asset, audio_control, is_loop_continuation, &attached);
            if (mix && attached) {
                pi.audioMix = mix;
                if (!is_loop_continuation) tap_attached = true;
            }
        }
        q.item = pi;
        q.output = vo;
        return q;
    }

    bool can_use_gapless_queue() const {
        return is_looping && trim_in_sec <= 0.001 && trim_out_sec <= 0.001 && cached_asset != nil;
    }

    void sync_loop_queue() {
        if (!player || !item) return;
        if (can_use_gapless_queue()) {
            player.actionAtItemEnd = AVPlayerActionAtItemEndAdvance;
            if (queued_items.size() < 2) {
                QueuedVideoItem next_q = make_player_item(cached_asset, true);
                if (next_q.item) {
                    [player insertItem:next_q.item afterItem:item];
                    queued_items.push_back(next_q);
                }
            }
        } else {
            player.actionAtItemEnd = AVPlayerActionAtItemEndNone;
            while (queued_items.size() > 1) {
                AVPlayerItem* extra = queued_items.back().item;
                if (extra) [player removeItem:extra];
                queued_items.pop_back();
            }
        }
    }

    void release_player() {
        remove_item_observers();
        eof_reached.reset();
        play_failed.reset();
        play_stalled.reset();
        seek_state.reset();
        has_pending_seek = false;
        pending_seek_sec = 0.0;
        if (audio_control) {
            audio_control->target_gain.store(0.0f, std::memory_order_release);
            audio_control->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
        }
        if (player) {
            [player pause];
            [player removeAllItems];
        }
        queued_items.clear();
        video_output = nil;
        item = nil;
        cached_asset = nil;
        player = nil;
        tap_attached = false;
        has_audio = false;
        active_path.clear();
    }

    void stop() {
        release_player();
        failed = false;
        has_delivered_frame = false;
        current_frame = MetalVideoFrame{};
        if (texture_cache) {
            CVMetalTextureCacheFlush(texture_cache, 0);
        }
        video_fps = 0.0;
        video_width = 0;
        video_height = 0;
        is_10bit_p010 = false;
        prefers_10bit_source = false;
        is_foreground = false;
        is_looping = true;
        user_paused = false;
        user_muted = false;
        duration_sec = 0.0;
        position_sec = 0.0;
        trim_in_sec = 0.0;
        trim_out_sec = 0.0;
        end_action = PREZENT_MEDIA_END_HOLD;
        end_action_triggered = false;
    }

    void apply_audio_state(bool sys_mute) {
        system_muted = sys_mute;
        const bool effectively_muted = (system_muted || user_muted);
        const float desired_gain = effectively_muted ? 0.0f : volume;
        if (audio_control) {
            audio_control->target_gain.store(desired_gain, std::memory_order_release);
        }
        if (player) {
            if (tap_attached) {
                // Keep AVPlayer's hardware audio graph continuous & click-free; MTAudioProcessingTap ramps gain/mute smoothly!
                if (std::abs(player.volume - 1.0f) > 0.001f) player.volume = 1.0f;
                if (player.muted != NO) player.muted = NO;
            } else {
                if (std::abs(player.volume - volume) > 0.001f) player.volume = volume;
                const BOOL target = effectively_muted ? YES : NO;
                if (player.muted != target) player.muted = target;
            }
        }
    }

    void set_muted(bool muted) {
        apply_audio_state(muted);
    }

    void play() {
        user_paused = false;
        if (end_action_triggered) {
            end_action_triggered = false;
            seek(trim_in_sec);
            return;
        }
        if (player) {
            if (audio_control) audio_control->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
            if (!seek_state || seek_state->load(std::memory_order_acquire) == 0) {
                [player play];
            }
        }
    }

    void pause() {
        user_paused = true;
        if (player) {
            [player pause];
        }
    }

    void launch_seek(double target) {
        if (!player) return;
        if (audio_control) {
            audio_control->last_loud_host_time.store(0.0, std::memory_order_release);
            audio_control->last_loud_pts_sec.store(-1.0, std::memory_order_release);
            audio_control->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
        }
        [player pause];

        // Remove any pre-queued next-loop replica before seeking the current item; restored on completion.
        while (queued_items.size() > 1) {
            AVPlayerItem* extra = queued_items.back().item;
            if (extra) [player removeItem:extra];
            queued_items.pop_back();
        }
        player.actionAtItemEnd = AVPlayerActionAtItemEndNone;

        std::shared_ptr<std::atomic<int>> ss = std::make_shared<std::atomic<int>>(1);
        seek_state = ss;
        const CMTime t = CMTimeMakeWithSeconds(target, 600);
        [player seekToTime:t
           toleranceBefore:kCMTimeZero
            toleranceAfter:kCMTimeZero
         completionHandler:^(__unused BOOL finished) {
             ss->store(2, std::memory_order_release);
         }];
    }

    void seek(double seconds) {
        double target = std::max(0.0, seconds);
        if (duration_sec > 0.0) target = std::min(target, duration_sec);
        position_sec = target;
        end_action_triggered = false;
        if (!player) return;
        if (seek_state && seek_state->load(std::memory_order_acquire) == 1) {
            pending_seek_sec = target;
            has_pending_seek = true;
            return;
        }
        has_pending_seek = false;
        launch_seek(target);
    }

    void set_volume(float vol) {
        volume = std::clamp(vol, 0.0f, 1.0f);
        apply_audio_state(system_muted);
    }

    void set_user_muted(bool m) {
        user_muted = m;
        apply_audio_state(system_muted);
    }

    void set_loop(bool l) {
        is_looping = l;
        if (l) end_action_triggered = false;
        sync_loop_queue();
    }

    void set_trim(double in_sec, double out_sec) {
        trim_in_sec = std::max(0.0, in_sec);
        if (duration_sec > 0.0) trim_in_sec = std::min(trim_in_sec, std::max(0.0, duration_sec - 0.1));
        if (out_sec > trim_in_sec + 0.1) {
            trim_out_sec = duration_sec > 0.0 ? std::min(out_sec, duration_sec) : out_sec;
        } else {
            trim_out_sec = 0.0;
        }
        sync_loop_queue();
    }

    void set_end_action(uint8_t act) {
        end_action = std::min<uint8_t>(act, 2);
    }

    bool is_playing() const {
        if (!player || user_paused || end_action_triggered) return false;
        return player.rate > 0.0f ||
               player.timeControlStatus == AVPlayerTimeControlStatusWaitingToPlayAtSpecifiedRate ||
               item.status == AVPlayerItemStatusUnknown ||
               (seek_state && seek_state->load(std::memory_order_acquire) != 0);
    }

    bool needs_present() const {
        if (is_playing()) return true;
        // Even while paused, keep presenting until an in-flight scrub seek finishes and renders its new frame.
        return player && seek_state && seek_state->load(std::memory_order_acquire) != 0;
    }

    // The video cannot (or can no longer) be played: stop asking for continuous redraws, keep the last good
    // frame (if any) on screen rather than dropping the background mid-service, and report it.
    void fail(const std::string& path, const char* reason, bool was_playing = false) {
        std::fprintf(stderr, "[prezent_engine] Video background failed (%s): %s\n", path.c_str(), reason ? reason : "unknown error");
        if (feedback) {
            feedback->post("Video " + prezent_quoted_file_name(path) + (was_playing ? " stopped playing (" : " can't be played (") +
                           (reason ? reason : "unknown error") + ").");
        }
        release_player();
        failed = true;
    }

    bool attach_prepared(id<MTLDevice> dev, const PreparedMacVideo& prep, bool enable_10bit, bool initial_system_muted = false) {
        // Keep `current_frame` from the previous video alive until the new clip produces its first
        // decoded frame so switching video loops never flashes the backdrop.
        release_player();
        failed = false;
        has_delivered_frame = false;
        if (!prep.valid || !prep.asset) {
            fail(prep.path, prep.error);
            return false;
        }
        if (!texture_cache && dev) {
            init(dev);
        }
        prefer_10bit = enable_10bit;
        prefers_10bit_source = prep.prefers_10bit;
        has_audio = prep.has_audio;
        video_fps = prep.video_fps;
        video_width = prep.video_width;
        video_height = prep.video_height;
        duration_sec = prep.duration_sec;
        position_sec = 0.0;
        trim_in_sec = 0.0;
        trim_out_sec = 0.0;
        is_foreground = prep.is_foreground;
        is_looping = !prep.is_foreground;
        user_paused = false;
        user_muted = !prep.is_foreground;  // Foreground videos play with audio; background loops start quietly muted
        system_muted = initial_system_muted;
        end_action = prep.end_action;
        end_action_triggered = false;

        if (audio_control) {
            audio_control->processed_frames.store(0, std::memory_order_relaxed);
            audio_control->last_peak.store(0.0f, std::memory_order_relaxed);
            audio_control->last_loud_host_time.store(0.0, std::memory_order_release);
            audio_control->last_loud_pts_sec.store(-1.0, std::memory_order_release);
            audio_control->target_gain.store((system_muted || user_muted) ? 0.0f : volume, std::memory_order_release);
            audio_control->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
        }

        cached_asset = prep.asset;
        QueuedVideoItem first_q = make_player_item(cached_asset, false);
        item = first_q.item;
        video_output = first_q.output;
        queued_items.push_back(first_q);

        player = [AVQueuePlayer queuePlayerWithItems:@[item]];
        // Keep automaticallyWaitsToMinimizeStalling = YES so AVFoundation aligns audio & VideoToolbox readiness.
        player.automaticallyWaitsToMinimizeStalling = YES;
        apply_audio_state(system_muted);
        bind_item_observers(item);
        sync_loop_queue();

        active_path = prep.path;
        // With automaticallyWaitsToMinimizeStalling = YES, [player play] enters WaitingToPlayAtSpecifiedRate
        // and aligns VideoToolbox + CoreAudio buffers atomically before advancing the clock from t=0.
        [player play];
        return true;
    }

    bool load_looping_video(id<MTLDevice> dev, const std::string& path, bool enable_10bit = true) {
        const PreparedMacVideo prep = prepare_video_asset_background(path, enable_10bit, false, PREZENT_MEDIA_END_HOLD);
        return attach_prepared(dev, prep, enable_10bit, system_muted);
    }

    MetalVideoFrame acquire_current_frame(
        bool* out_got_new_frame = nullptr,
        bool* out_finished_nonlooping = nullptr,
        double display_refresh_hz = 60.0) {
        if (out_got_new_frame) *out_got_new_frame = false;
        if (out_finished_nonlooping) *out_finished_nonlooping = false;
        if (!player || !video_output || !texture_cache) return current_frame;

        // Gapless loop handoff: AVQueuePlayer advanced on the exact sample boundary to our pre-buffered next item.
        if (can_use_gapless_queue() && player.currentItem != nil && player.currentItem != item && queued_items.size() >= 2 &&
            player.currentItem == queued_items[1].item) {
            queued_items.erase(queued_items.begin());
            item = queued_items[0].item;
            video_output = queued_items[0].output;
            bind_item_observers(item);
            sync_loop_queue();
        }

        // A corrupt / unsupported item used to stay "active" forever with no frames and no error.
        if (item.status == AVPlayerItemStatusFailed || player.status == AVPlayerStatusFailed ||
            (play_failed && play_failed->load(std::memory_order_acquire))) {
            NSError* err = item.error ?: player.error;
            const std::string reason = err ? std::string([[err localizedDescription] UTF8String]) : std::string("playback stopped before the end");
            const std::string path = active_path;
            fail(path, reason.c_str(), true);
            return current_frame;
        }
        if (play_stalled && play_stalled->exchange(false, std::memory_order_acq_rel) && feedback) {
            feedback->post("Video " + prezent_quoted_file_name(active_path) + " stalled (slow disk or network).");
        }

        // 1. Handle completion-gated coalesced seeking (never let audio outrun VideoToolbox keyframe decode).
        if (seek_state) {
            const int st = seek_state->load(std::memory_order_acquire);
            if (st == 2) {
                seek_state->store(0, std::memory_order_release);
                if (has_pending_seek) {
                    const double next_target = pending_seek_sec;
                    has_pending_seek = false;
                    launch_seek(next_target);
                } else {
                    if (audio_control) audio_control->flush_epoch.fetch_add(1, std::memory_order_acq_rel);
                    sync_loop_queue();
                    if (!user_paused && !end_action_triggered) {
                        [player play];
                    }
                }
            }
        }
        const bool seeking = (seek_state && seek_state->load(std::memory_order_acquire) == 1);

        const CMTime cur_t = player.currentTime;
        if (CMTIME_IS_NUMERIC(cur_t)) {
            const double sec = CMTimeGetSeconds(cur_t);
            if (std::isfinite(sec) && sec >= 0.0) position_sec = sec;
        }
        const CMTime item_dur = item.duration;
        if (CMTIME_IS_NUMERIC(item_dur)) {
            const double d = CMTimeGetSeconds(item_dur);
            if (std::isfinite(d) && d > 0.0) duration_sec = d;
        }

        // 2. Enforce Trim-In / Trim-Out & End-of-Clip Looping vs Play-Once End Action
        if (!seeking) {
            bool reached_end = eof_reached && eof_reached->exchange(false, std::memory_order_acq_rel);
            if (!reached_end && !user_paused && !end_action_triggered &&
                trim_out_sec > trim_in_sec + 0.1 && position_sec >= trim_out_sec) {
                reached_end = true;
            }
            if (reached_end) {
                if (is_looping) {
                    if (!can_use_gapless_queue()) {
                        launch_seek(trim_in_sec);
                        position_sec = trim_in_sec;
                    }
                } else if (!end_action_triggered) {
                    end_action_triggered = true;
                    [player pause];
                    if (out_finished_nonlooping) *out_finished_nonlooping = true;
                }
            }
        }

        // 3. Resume after sleep/wake or stall ONLY when paused unexpectedly (never while seeking or buffering).
        if (!seeking && !user_paused && !end_action_triggered &&
            player.rate == 0.0f && item.status == AVPlayerItemStatusReadyToPlay &&
            player.timeControlStatus == AVPlayerTimeControlStatusPaused) {
            [player play];
        }

        // 5. Query the video frame aligned with the NEXT VSync scanout timestamp (eliminates 1-frame video lag).
        const double lead_sec = (player.rate > 0.0f && display_refresh_hz >= 24.0 && display_refresh_hz <= 240.0)
            ? (1.0 / display_refresh_hz) : 0.0;
        CMTime query_t = [video_output itemTimeForHostTime:(CACurrentMediaTime() + lead_sec)];
        bool has_new = [video_output hasNewPixelBufferForItemTime:query_t];
        if (!has_new && (!has_delivered_frame || player.rate == 0.0f)) {
            const CMTime fallback_t = (player.rate == 0.0f && CMTIME_IS_NUMERIC(cur_t))
                ? cur_t
                : [video_output itemTimeForHostTime:CACurrentMediaTime()];
            if ([video_output hasNewPixelBufferForItemTime:fallback_t]) {
                query_t = fallback_t;
                has_new = true;
            }
        }
        if (has_new) {
            CVPixelBufferRef pb = [video_output copyPixelBufferForItemTime:query_t itemTimeForDisplay:nullptr];
            if (pb) {
                bool is_p010 = false;
                const MetalVideoFrame frame = prezent_wrap_pixel_buffer(texture_cache, pb, &is_p010);
                if (frame.y_or_bgra) {
                    // The previous frame is not released here: command buffers still sampling it hold its backing.
                    current_frame = frame;
                    has_delivered_frame = true;
                    if (out_got_new_frame) *out_got_new_frame = true;
                    video_width = static_cast<uint32_t>(frame.y_or_bgra.width);
                    video_height = static_cast<uint32_t>(frame.y_or_bgra.height);
                    is_10bit_p010 = is_p010;
                }
                CVPixelBufferRelease(pb);
                CVMetalTextureCacheFlush(texture_cache, 0);
            }
        }
        return current_frame;
    }

    ~ZeroCopyVideoPlayerMac() {
        detach_core();
        stop();
        if (texture_cache) CFRelease(texture_cache);
    }
};

// ---- Automatic A/V sync measurement: camera + microphone at an audience seat ----

// Mean luma (0..1) of the central half of a camera frame, subsampled to at most ~160 x 90 samples.
static bool prezent_center_luma(CVPixelBufferRef pb, float* out_luma) {
    if (!pb || !out_luma) return false;
    const OSType fmt = CVPixelBufferGetPixelFormatType(pb);
    const bool biplanar = fmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
                          fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange;
    const bool bgra = fmt == kCVPixelFormatType_32BGRA;
    const bool uyvy = fmt == kCVPixelFormatType_422YpCbCr8;       // '2vuy': Cb Y0 Cr Y1
    const bool yuyv = fmt == kCVPixelFormatType_422YpCbCr8_yuvs;  // 'yuvs': Y0 Cb Y1 Cr
    if (!biplanar && !bgra && !uyvy && !yuyv) return false;
    if (CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return false;
    const auto* base = static_cast<const uint8_t*>(
        biplanar ? CVPixelBufferGetBaseAddressOfPlane(pb, 0) : CVPixelBufferGetBaseAddress(pb));
    const size_t w = biplanar ? CVPixelBufferGetWidthOfPlane(pb, 0) : CVPixelBufferGetWidth(pb);
    const size_t h = biplanar ? CVPixelBufferGetHeightOfPlane(pb, 0) : CVPixelBufferGetHeight(pb);
    const size_t stride = biplanar ? CVPixelBufferGetBytesPerRowOfPlane(pb, 0) : CVPixelBufferGetBytesPerRow(pb);
    bool ok = false;
    if (base && w >= 8 && h >= 8) {
        const size_t x0 = w / 4, x1 = w - w / 4, y0 = h / 4, y1 = h - h / 4;
        const size_t sx = std::max<size_t>(1, (x1 - x0) / 160);
        const size_t sy = std::max<size_t>(1, (y1 - y0) / 90);
        uint64_t sum = 0, n = 0;
        for (size_t y = y0; y < y1; y += sy) {
            const uint8_t* row = base + y * stride;
            for (size_t x = x0; x < x1; x += sx) {
                uint32_t v = 0;
                if (biplanar) {
                    v = row[x];
                } else if (uyvy) {
                    v = row[x * 2 + 1];
                } else if (yuyv) {
                    v = row[x * 2];
                } else {
                    const uint8_t* p = row + x * 4;  // B G R A, Rec.709 weights
                    v = (19u * p[0] + 183u * p[1] + 54u * p[2]) >> 8;
                }
                sum += v;
                ++n;
            }
        }
        if (n > 0) {
            const double mean = static_cast<double>(sum) / static_cast<double>(n);
            const bool full_range = bgra || fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange;
            const double luma = full_range ? mean / 255.0 : (mean - 16.0) / 219.0;
            *out_luma = static_cast<float>(std::clamp(luma, 0.0, 1.0));
            ok = true;
        }
    }
    CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
    return ok;
}

// Exposure time of a camera frame when the driver attaches EXIF metadata (many Mac cameras do not; 0 = unknown).
static int64_t prezent_frame_exposure_ns(CMSampleBufferRef sb) {
    CFTypeRef exif = CMGetAttachment(sb, kCGImagePropertyExifDictionary, nullptr);
    if (!exif || CFGetTypeID(exif) != CFDictionaryGetTypeID()) return 0;
    CFTypeRef v = CFDictionaryGetValue(static_cast<CFDictionaryRef>(exif), kCGImagePropertyExifExposureTime);
    double sec = 0.0;
    if (!v || CFGetTypeID(v) != CFNumberGetTypeID() || !CFNumberGetValue(static_cast<CFNumberRef>(v), kCFNumberDoubleType, &sec)) {
        return 0;
    }
    return (sec > 0.0 && sec < 1.0) ? static_cast<int64_t>(std::llround(sec * 1e9)) : 0;
}

// One measurement's capture: ONE AVCaptureSession with the camera and the microphone. Owns a reference to the
// measurement session, so its callbacks stay valid after the renderer is gone. Every blocking AVCaptureSession
// call runs on the private session queue.
@interface PrezentAvSyncCapture : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate, AVCaptureAudioDataOutputSampleBufferDelegate>
- (instancetype)initWithMeasurement:(std::shared_ptr<prezent::av::AvSyncMeasureSession>)measurement;
- (void)startWithCamera:(AVCaptureDeviceInput*)camera microphone:(AVCaptureDeviceInput*)microphone;
- (void)stop;  // non-blocking; safe to call more than once
@end

@implementation PrezentAvSyncCapture {
    std::shared_ptr<prezent::av::AvSyncMeasureSession> _measure;
    dispatch_queue_t _sessionQueue;
    dispatch_queue_t _videoQueue;
    dispatch_queue_t _audioQueue;
    AVCaptureSession* _session;         // session queue only
    AVCaptureVideoDataOutput* _videoOut;
    AVCaptureAudioDataOutput* _audioOut;
    BOOL _stopped;                      // session queue only
    std::mutex _clockMutex;
    CMClockRef _syncClock;              // retained; guarded by _clockMutex
    uint64_t _tbNumer;
    uint64_t _tbDenom;
    std::vector<float> _mono;           // audio queue only
    std::vector<uint8_t> _ablStorage;   // audio queue only
}

- (instancetype)initWithMeasurement:(std::shared_ptr<prezent::av::AvSyncMeasureSession>)measurement {
    self = [super init];
    if (self) {
        _measure = std::move(measurement);
        _sessionQueue = dispatch_queue_create("com.prezent.avsync.session", DISPATCH_QUEUE_SERIAL);
        _videoQueue = dispatch_queue_create("com.prezent.avsync.video", DISPATCH_QUEUE_SERIAL);
        _audioQueue = dispatch_queue_create("com.prezent.avsync.audio", DISPATCH_QUEUE_SERIAL);
        mach_timebase_info_data_t tb{};
        mach_timebase_info(&tb);
        _tbNumer = tb.numer;
        _tbDenom = tb.denom;
    }
    return self;
}

- (void)dealloc {
    if (_syncClock) CFRelease(_syncClock);
}

- (void)startWithCamera:(AVCaptureDeviceInput*)camera microphone:(AVCaptureDeviceInput*)microphone {
    dispatch_async(_sessionQueue, ^{
        @autoreleasepool {
            @try {
                [self runOnSessionQueueWithCamera:camera microphone:microphone];
            } @catch (NSException* e) {
                // A failed start shows up as "the camera/microphone sent nothing" through the measurement's timeout.
                std::fprintf(stderr, "[prezent_engine] A/V measurement capture failed to start: %s\n",
                             e.reason ? [e.reason UTF8String] : "unknown");
                [self teardownOnSessionQueue];
            }
        }
    });
}

- (void)stop {
    dispatch_async(_sessionQueue, ^{
        @autoreleasepool {
            self->_stopped = YES;
            @try {
                [self teardownOnSessionQueue];
            } @catch (NSException* e) {
                std::fprintf(stderr, "[prezent_engine] A/V measurement capture stop: %s\n", e.reason ? [e.reason UTF8String] : "unknown");
            }
        }
    });
}

// Highest frame rate up to 240 fps at a modest size: more frames per second place the light edge more finely.
+ (void)configureFastestFormat:(AVCaptureDevice*)device {
    AVCaptureDeviceFormat* best = nil;
    AVFrameRateRange* best_range = nil;
    double best_fps = 0.0;
    int64_t best_area = 0;
    for (AVCaptureDeviceFormat* f in device.formats) {
        const CMVideoDimensions d = CMVideoFormatDescriptionGetDimensions(f.formatDescription);
        if (d.width < 320 || d.height < 180 || d.width > 1920 || d.height > 1080) continue;
        const int64_t area = static_cast<int64_t>(d.width) * d.height;
        for (AVFrameRateRange* r in f.videoSupportedFrameRateRanges) {
            const double fps = std::min(r.maxFrameRate, 240.0);
            if (fps > best_fps + 0.5 || (std::fabs(fps - best_fps) <= 0.5 && area < best_area)) {
                best = f;
                best_range = r;
                best_fps = fps;
                best_area = area;
            }
        }
    }
    if (!best || best_fps < 1.0) return;
    NSError* err = nil;
    if (![device lockForConfiguration:&err]) return;
    @try {
        device.activeFormat = best;
        // A fixed rate: auto-exposure must not halve it in a dark room.
        const CMTime dur = (best_range.maxFrameRate <= 240.0) ? best_range.minFrameDuration : CMTimeMake(1, 240);
        device.activeVideoMinFrameDuration = dur;
        device.activeVideoMaxFrameDuration = dur;
    } @catch (NSException* e) {
        std::fprintf(stderr, "[prezent_engine] A/V measurement: camera format not applied (%s)\n", e.reason ? [e.reason UTF8String] : "unknown");
    }
    [device unlockForConfiguration];
}

- (void)runOnSessionQueueWithCamera:(AVCaptureDeviceInput*)camera microphone:(AVCaptureDeviceInput*)microphone {
    if (_stopped || _session || !camera || !microphone) return;
    AVCaptureSession* session = [[AVCaptureSession alloc] init];
    [session beginConfiguration];
    AVCaptureVideoDataOutput* vout = [[AVCaptureVideoDataOutput alloc] init];
    // Luma is all that is needed: bi-planar 4:2:0 hands it over as one plane, no conversion.
    const OSType want = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    const OSType fmt = [vout.availableVideoCVPixelFormatTypes containsObject:@(want)] ? want : kCVPixelFormatType_32BGRA;
    vout.videoSettings = @{(NSString*)kCVPixelBufferPixelFormatTypeKey: @(fmt)};
    vout.alwaysDiscardsLateVideoFrames = YES;
    AVCaptureAudioDataOutput* aout = [[AVCaptureAudioDataOutput alloc] init];
    @try {
        aout.audioSettings = @{
            AVFormatIDKey: @(kAudioFormatLinearPCM),
            AVLinearPCMIsFloatKey: @YES,
            AVLinearPCMBitDepthKey: @32,
            AVLinearPCMIsBigEndianKey: @NO,
            AVLinearPCMIsNonInterleaved: @NO,
            AVNumberOfChannelsKey: @1,
        };
    } @catch (NSException*) {
        aout.audioSettings = nil;  // native format; converted to mono float per buffer
    }
    bool ok = [session canAddInput:camera];
    if (ok) { [session addInput:camera]; ok = [session canAddInput:microphone]; }
    if (ok) { [session addInput:microphone]; ok = [session canAddOutput:vout]; }
    if (ok) { [session addOutput:vout]; ok = [session canAddOutput:aout]; }
    if (!ok) {
        [session commitConfiguration];
        std::fprintf(stderr, "[prezent_engine] A/V measurement: the camera and microphone can't be combined in one capture session.\n");
        return;
    }
    [session addOutput:aout];
    [vout setSampleBufferDelegate:self queue:_videoQueue];
    [aout setSampleBufferDelegate:self queue:_audioQueue];
    [PrezentAvSyncCapture configureFastestFormat:camera.device];
    [session commitConfiguration];
    _session = session;
    _videoOut = vout;
    _audioOut = aout;
    [session startRunning];  // blocks until running or failed
    if (CMClockRef clk = session.synchronizationClock) {
        std::lock_guard<std::mutex> lock(_clockMutex);
        if (_syncClock) CFRelease(_syncClock);
        _syncClock = static_cast<CMClockRef>(const_cast<void*>(CFRetain(clk)));
    }
    if (!session.isRunning) {
        std::fprintf(stderr, "[prezent_engine] A/V measurement: capture session did not start.\n");
    }
}

- (void)teardownOnSessionQueue {
    if (!_session) return;
    [_videoOut setSampleBufferDelegate:nil queue:nullptr];
    [_audioOut setSampleBufferDelegate:nil queue:nullptr];
    [_session stopRunning];
    // Let in-flight sample callbacks finish (they never wait on the session queue, so this cannot deadlock).
    dispatch_sync(_videoQueue, ^{});
    dispatch_sync(_audioQueue, ^{});
    _session = nil;
    _videoOut = nil;
    _audioOut = nil;
}

// Capture timestamps are on the session's synchronization clock (the host time clock on macOS in practice);
// host time is mach_absolute_time, which must be mapped onto steady_clock (see mac_host_time_to_steady_ns).
- (bool)steadyNs:(CMTime)t out:(int64_t*)out_ns {
    if (!CMTIME_IS_NUMERIC(t)) return false;
    CMClockRef host = CMClockGetHostTimeClock();
    CMClockRef clk = nullptr;
    {
        std::lock_guard<std::mutex> lock(_clockMutex);
        if (_syncClock) clk = static_cast<CMClockRef>(const_cast<void*>(CFRetain(_syncClock)));
    }
    CMTime ht = t;
    if (clk) {
        if (!CFEqual(clk, host)) ht = CMSyncConvertTime(t, clk, host);
        CFRelease(clk);
    }
    if (!CMTIME_IS_NUMERIC(ht)) return false;
    *out_ns = mac_host_time_to_steady_ns(CMClockConvertHostTimeToSystemUnits(ht), _tbNumer, _tbDenom);
    return true;
}

- (void)captureOutput:(AVCaptureOutput*)output
didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
       fromConnection:(AVCaptureConnection*)connection {
    (void)connection;
    if (!sampleBuffer) return;
    @autoreleasepool {
        try {
            if ([output isKindOfClass:[AVCaptureAudioDataOutput class]]) {
                [self handleAudio:sampleBuffer];
            } else {
                [self handleVideo:sampleBuffer];
            }
        } catch (...) {
            // Never let anything escape into AVFoundation's queue.
        }
    }
}

// The frame's timestamp is used as the middle of its exposure. Apple does not document whether a Mac camera's
// PTS marks the start, middle or end of exposure (UVC cameras are generally stamped when the frame arrives,
// i.e. after it was exposed); any such fixed bias shows up unchanged in the result, which is why the operator
// is asked to confirm it by eye. Exposure time comes from the frame's EXIF attachment when present, else 0
// (the analyzer then uses the frame interval). AVCaptureDevice.exposureDuration is not available on macOS.
- (void)handleVideo:(CMSampleBufferRef)sb {
    if (!CMSampleBufferDataIsReady(sb)) return;
    int64_t t_ns = 0;
    if (![self steadyNs:CMSampleBufferGetPresentationTimeStamp(sb) out:&t_ns]) return;
    float luma = 0.0f;
    if (!prezent_center_luma(CMSampleBufferGetImageBuffer(sb), &luma)) return;
    _measure->add_video_frame(t_ns, prezent_frame_exposure_ns(sb), luma);
}

- (void)handleAudio:(CMSampleBufferRef)sb {
    if (!CMSampleBufferDataIsReady(sb)) return;
    const AudioStreamBasicDescription* asbd =
        CMAudioFormatDescriptionGetStreamBasicDescription(CMSampleBufferGetFormatDescription(sb));
    if (!asbd || asbd->mFormatID != kAudioFormatLinearPCM || (asbd->mFormatFlags & kAudioFormatFlagIsBigEndian) != 0) return;
    const bool is_float = (asbd->mFormatFlags & kAudioFormatFlagIsFloat) != 0;
    const uint32_t bits = asbd->mBitsPerChannel;
    if (!(is_float ? bits == 32 : (bits == 16 || bits == 32))) return;
    const uint32_t channels = asbd->mChannelsPerFrame;
    const bool planar = (asbd->mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    const CMItemCount count = CMSampleBufferGetNumSamples(sb);
    if (channels == 0 || channels > 64 || count <= 0 || count > 1 << 20) return;
    int64_t t0 = 0;
    if (![self steadyNs:CMSampleBufferGetPresentationTimeStamp(sb) out:&t0]) return;

    size_t abl_size = 0;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(sb, &abl_size, nullptr, 0, nullptr, nullptr, 0, nullptr) != noErr ||
        abl_size == 0) {
        return;
    }
    if (_ablStorage.size() < abl_size) _ablStorage.resize(abl_size);
    auto* abl = reinterpret_cast<AudioBufferList*>(_ablStorage.data());
    CMBlockBufferRef block = nullptr;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sb, nullptr, abl, abl_size, nullptr, nullptr, kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment, &block) != noErr) {
        return;
    }
    const size_t frames = static_cast<size_t>(count);
    _mono.assign(frames, 0.0f);
    const size_t bytes = bits / 8u;
    const auto sample_at = [&](const void* data, size_t idx) -> float {
        if (is_float) return static_cast<const float*>(data)[idx];
        if (bits == 16) return static_cast<float>(static_cast<const int16_t*>(data)[idx]) / 32768.0f;
        return static_cast<float>(static_cast<double>(static_cast<const int32_t*>(data)[idx]) / 2147483648.0);
    };
    bool ok = true;
    if (planar) {
        const uint32_t nbuf = std::min<uint32_t>(abl->mNumberBuffers, channels);
        for (uint32_t c = 0; c < nbuf && ok; ++c) {
            const AudioBuffer& b = abl->mBuffers[c];
            if (!b.mData || b.mDataByteSize < frames * bytes) { ok = false; break; }
            for (size_t i = 0; i < frames; ++i) _mono[i] += sample_at(b.mData, i);
        }
        if (ok && nbuf > 1) for (float& v : _mono) v /= static_cast<float>(nbuf);
        ok = ok && nbuf > 0;
    } else {
        const AudioBuffer& b = abl->mBuffers[0];
        ok = abl->mNumberBuffers >= 1 && b.mData && b.mDataByteSize >= frames * channels * bytes;
        if (ok) {
            for (size_t i = 0; i < frames; ++i) {
                float acc = 0.0f;
                for (uint32_t c = 0; c < channels; ++c) acc += sample_at(b.mData, i * channels + c);
                _mono[i] = acc / static_cast<float>(channels);
            }
        }
    }
    if (block) CFRelease(block);
    if (ok) _measure->add_audio(_mono.data(), frames, asbd->mSampleRate, t0);
}

@end

struct PrezentRenderer {
    PrezentEngine* core = nullptr;
    PrezentFeedbackRef feedback = std::make_shared<PrezentOperatorFeedback>();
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
    // Separate per-target pipelining semaphores so a stalled preview drawable can never block live outputs.
    dispatch_semaphore_t preview_in_flight_sem = nil;

    __weak CAMetalLayer* preview_layer = nil;
    uint32_t preview_w = 1280;
    uint32_t preview_h = 720;

    // Cleared by the destructor; captured by main-queue blocks that may still be queued when it runs.
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    bool transition_pump_scheduled = false;

    // A layer that cannot hand out a drawable (display asleep, window server or GPU stalled) costs up to a
    // second of main thread per attempt. After a miss it is left alone for a while (0.5 s, doubling to 4 s)
    // instead of stalling every present: the UI and the other output keep running.
    struct LayerPacing {
        double retry_at = 0.0;  // CACurrentMediaTime()
        uint32_t misses = 0;
        void missed() {
            misses = std::min<uint32_t>(misses + 1, 4);
            retry_at = CACurrentMediaTime() + 0.25 * static_cast<double>(1u << misses);
        }
    };

    // Tier 1.3: Per-Screen Physical Output Target (simultaneous Sanctuary, Stage Display, Livestream, Lobby!)
    struct ScreenOutputTarget {
        std::string screen_id;
        std::string role = "audience";
        NSWindow* window = nil;
        CAMetalLayer* layer = nil;
        dispatch_semaphore_t in_flight_sem = nil;
        LayerPacing pacing;
        // Display hot-plug: each output tracks its own physical display independently.
        uint32_t display_id = 0;
        int32_t display_index = -1;
        std::vector<uint32_t> companion_ids;
        bool display_connected = false;
        std::string display_name;
        id window_screen_observer = nil;
        // Independent per-screen overlay / stage cache & GPU crossfade state
        uint64_t cached_revision = 0;
        uint64_t cached_stage_hash = 0;
        bool has_presented_slide = false;
        bool transition_active = false;
        id<MTLTexture> prev_slide_tex = nil;
        id<MTLTexture> cached_slide_tex = nil;
        std::chrono::steady_clock::time_point transition_start{};
        float transition_duration_sec = 0.35f;
        PrezentScreenWarpConfig warp{};
        double refresh_hz = 60.0;  // of the display it is on

        // Per-screen picture delay: the final composed frame (after warp / blend / test pattern) goes into this
        // ring, and the drawable gets the one composed `delay` earlier (see route_through_delay_ring). Selection
        // is by timestamp, not by count, because presents are paced by the operator's display, not this one.
        struct DelayedFrame {
            id<MTLTexture> tex = nil;
            int64_t stamp_ns = 0;  // steady_clock time it was composed
            bool valid = false;
        };
        std::vector<DelayedFrame> delay_ring;      // plan_video_delay(...).slots textures while a delay is applied
        uint32_t delay_w = 0;                      // drawable size the ring was made for
        uint32_t delay_h = 0;
        int32_t delay_setting_ms = 0;              // core setting (re-read when the state revision moves)
        uint64_t delay_alloc_gen = 0;              // != 0: textures are being allocated in the background
        int32_t delay_failed_ms = -1;              // allocation failed for this setting at this size: run undelayed
        int64_t delay_settle_until_ns = 0;         // until then, frames newer than the shown one are in the ring
        int32_t delay_published_ms = 0;            // last value published to prezent_render_get_effective_video_delay_ms
        int64_t delay_shown_stamp_ns = 0;          // test telemetry: the frame shown by the last present
        int64_t delay_shown_at_ns = 0;

        double period_ns() const { return 1e9 / std::clamp(refresh_hz, 10.0, 500.0); }
        // Ring writes are at least 0.75 refresh apart (see route_through_delay_ring), so spanning `frames`
        // refreshes takes ceil(4/3 * frames) gaps, plus the slot being written.
        // Inverse of prezent::av::video_delay_slots_for: the delay (in refreshes) this ring can hold.
        int32_t delay_frames() const {
            return delay_ring.size() >= 2 ? static_cast<int32_t>((3 * (delay_ring.size() - 1)) / 4) : 0;
        }
        // Same rounding as plan_video_delay, from the ring actually in use.
        int32_t effective_delay_ms() const {
            const int32_t f = delay_frames();
            return f > 0 ? static_cast<int32_t>(std::lround(static_cast<double>(f) * period_ns() * 1e-6)) : 0;
        }

        ScreenOutputTarget() {
            warp.tr_x = 1.0f; warp.br_x = 1.0f; warp.br_y = 1.0f; warp.bl_y = 1.0f;
            warp.blend_gamma = 2.2f; warp.led_crop_w = 1.0f; warp.led_crop_h = 1.0f;
        }
    };

    std::unordered_map<std::string, std::unique_ptr<ScreenOutputTarget>> screen_outputs;
    std::vector<std::string> output_order;
    id app_screen_observer = nil;
    int64_t last_stage_clock_sec = 0;

    LayerPacing preview_pacing;
    uint64_t offscreen_passes = 0;  // off-screen (recorder) composites encoded; read by the tests

    // Live Camera Capture (Layer 2) & Multi-Channel Audio Playlist Player
    PrezentCameraCaptureDelegate* camera_capture = nil;
    bool camera_wanted = false;
    MacAudioPlaylistPlayer audio_player;
    MacWorshipPadAudioEngine worship_pad_audio;

    // Zero-Copy Apple Media Engine Program Recorder & Screen Warp/Edge Blend
    MacProgramRecorder program_recorder;
    PrezentScreenWarpConfig cached_warp{};

    // Simultaneous Virtual / Offscreen NDI & DeckLink Output (independent of physical HDMI screens!)
    std::string ndi_screen_id = "screen_livestream";
    std::vector<uint8_t> ndi_stream_rgba;
    uint64_t ndi_pushed_revision = 0;
    uint64_t ndi_stage_hash = 0;
    bool ndi_was_active = false;
    bool decklink_was_active = false;
    bool overlay_failure_noticed = false;
    double last_telemetry_publish_time = 0.0;

    ZeroCopyVideoPlayerMac video_player;
    id<MTLTexture> still_bg_tex = nil;
    uint32_t still_bg_w = 0;
    uint32_t still_bg_h = 0;
    bool still_bg_is_ycocg = false;
    bool still_bg_subsampled = false;
    bool clear_still_on_video_frame = false;  // keeps old still visible until new video delivers frame 0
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
    // The loader blocks share this mailbox and never touch the renderer itself, so nothing (destructor,
    // GPU switch) ever has to wait for a load - one stuck on a dead network share can take minutes.
    struct MediaMailbox {
        std::atomic<uint64_t> gen{0};       // bumped per request: results of older generations are dropped
        std::atomic<bool> in_flight{false};
        // Caps concurrent blocked media loads (e.g. dead SMB shares) so they cannot exhaust GCD's worker pool.
        dispatch_semaphore_t loader_sem = dispatch_semaphore_create(4);
        std::mutex mutex;                   // guards everything below
        bool has_pending_still = false;
        uint64_t pending_still_gen = 0;
        std::string pending_still_path;
        int64_t pending_still_mtime_ns = 0;
        LoadedStillTexture pending_still{};
        bool has_pending_video = false;
        uint64_t pending_video_gen = 0;
        PreparedMacVideo pending_video{};
    };
    dispatch_queue_t media_loader_queue = nil;
    std::shared_ptr<MediaMailbox> media = std::make_shared<MediaMailbox>();
    double media_load_started = 0.0;   // CACurrentMediaTime() of the load in flight
    bool slow_load_noticed = false;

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

    // Deduplicated LRU GPU Overlay Texture Cache (shared across Preview + Sanctuary + Lobby + repeat slides)
    static constexpr size_t kOverlayCacheMaxEntries = 8;
    struct CachedOverlayEntry {
        id<MTLTexture> tex = nil;
        uint64_t last_used = 0;
    };
    std::unordered_map<prezent::render::OverlayVisualKey, CachedOverlayEntry, prezent::render::OverlayVisualKeyHash> overlay_cache;
    uint64_t overlay_cache_tick = 0;
    std::vector<uint8_t> overlay_scratch_rgba;

    // Non-blocking background Stage Display rasterizer + triple-buffered reusable Metal texture ring
    static constexpr uint32_t kStageTexRingCount = 3;
    prezent::render::StageRasterWorker stage_worker;
    std::vector<uint8_t> stage_upload_rgba;
    id<MTLTexture> stage_tex_ring[kStageTexRingCount] = {nil, nil, nil};
    uint32_t stage_tex_slot = 0;
    uint64_t stage_tex_hash = 0;
    id<MTLTexture> stage_active_tex = nil;

    // Broadcast Projector Alignment & Test Pattern State + Cached GPU Textures
    struct ScreenPatternSetting {
        int32_t pattern = PREZENT_TEST_PATTERN_NONE;
        std::string custom_path;
    };
    struct CachedTestPatternTex {
        std::string key;
        id<MTLTexture> tex = nil;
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

    void update_av_sync_epoch_and_audio(bool blackout = false) {
        const bool active = is_av_sync_test_active();
        if (active && av_sync_epoch_ns == 0) {
            av_sync_epoch_ns = prezent::av::AvSyncClock::now_ns();
        } else if (!active) {
            av_sync_epoch_ns = 0;
        }
        if (core) {
            worship_pad_audio.sync(core, active, av_sync_epoch_ns, blackout);
        }
    }

    // ---- Per-screen picture delay ----

    // Ring textures are allocated on a background queue (a 4K ring can be ~1 GB) and picked up by the next present.
    struct DelayAllocMailbox {
        struct Done {
            std::string screen_id;
            uint64_t gen = 0;
            std::vector<id<MTLTexture>> textures;
            bool ok = false;
        };
        std::mutex mutex;
        std::vector<Done> done;
    };
    std::shared_ptr<DelayAllocMailbox> delay_alloc = std::make_shared<DelayAllocMailbox>();
    uint64_t delay_alloc_counter = 0;
    uint64_t delay_settings_revision = UINT64_MAX;  // state revision the delay settings were last read at
    // What prezent_render_get_effective_video_delay_ms reports (any thread). Written by the render thread on change.
    mutable std::mutex delay_pub_mutex;
    std::unordered_map<std::string, int32_t> delay_published;

    static bool delays_output(const ScreenOutputTarget& t) {
        // Any shown screen output whose delay the operator set (same as Windows); the operator preview is not a
        // ScreenOutputTarget, so it is never held back.
        return t.layer != nil && t.display_connected;
    }

    void release_delay_ring(ScreenOutputTarget& t) {
        t.delay_ring.clear();  // in-flight command buffers keep their own references
        t.delay_alloc_gen = 0;  // a pending allocation is dropped when it arrives
        t.delay_settle_until_ns = 0;
    }

    void request_delay_textures(ScreenOutputTarget& t, size_t count) {
        const uint64_t gen = ++delay_alloc_counter;
        t.delay_alloc_gen = gen;
        id<MTLDevice> dev = device;
        std::shared_ptr<DelayAllocMailbox> box = delay_alloc;  // the block must not capture `this`
        const std::string sid = t.screen_id;
        const uint32_t w = t.delay_w;
        const uint32_t h = t.delay_h;
        const bool injected_failure = consume_injected_fault(kFaultDelayRing);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            @autoreleasepool {
                try {
                    DelayAllocMailbox::Done done;
                    done.screen_id = sid;
                    done.gen = gen;
                    done.ok = !injected_failure && dev && w > 0 && h > 0 && w <= 16384 && h <= 16384;
                    if (done.ok) {
                        MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                                        width:w
                                                                                                       height:h
                                                                                                    mipmapped:NO];
                        desc.storageMode = MTLStorageModePrivate;
                        desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                        done.textures.reserve(count);
                        for (size_t i = 0; i < count; ++i) {
                            id<MTLTexture> tex = [dev newTextureWithDescriptor:desc];
                            if (!tex) { done.ok = false; break; }
                            done.textures.push_back(tex);
                        }
                    }
                    if (!done.ok) done.textures.clear();
                    std::lock_guard<std::mutex> lock(box->mutex);
                    box->done.push_back(std::move(done));
                } catch (...) {
                    // Out of memory even for the bookkeeping: the request stays pending and the screen undelayed.
                }
            }
        });
    }

    void collect_delay_textures() {
        std::vector<DelayAllocMailbox::Done> done;
        {
            std::lock_guard<std::mutex> lock(delay_alloc->mutex);
            if (delay_alloc->done.empty()) return;
            done.swap(delay_alloc->done);
        }
        for (DelayAllocMailbox::Done& d : done) {
            auto it = screen_outputs.find(d.screen_id);
            if (it == screen_outputs.end() || !it->second || it->second->delay_alloc_gen != d.gen) continue;  // stale
            ScreenOutputTarget& t = *it->second;
            t.delay_alloc_gen = 0;
            if (!d.ok) {
                // No delay is better than no picture: run undelayed until the setting or the screen size changes.
                t.delay_failed_ms = t.delay_setting_ms;
                release_delay_ring(t);
                std::fprintf(stderr, "[prezent_engine] Picture delay for \"%s\" (%d ms at %ux%u) could not be allocated; running undelayed.\n",
                             t.screen_id.c_str(), t.delay_setting_ms, t.delay_w, t.delay_h);
                feedback->post("The picture delay for " + t.screen_id + " is off: not enough graphics memory.");
                continue;
            }
            // New slots hold nothing yet: until they are written, the oldest real frame is shown (no black flash).
            for (id<MTLTexture> tex : d.textures) t.delay_ring.push_back(ScreenOutputTarget::DelayedFrame{tex, 0, false});
        }
    }

    // Brings one output's ring in line with its delay setting, display refresh and drawable size.
    void update_delay_ring(ScreenOutputTarget& t) {
        const CGSize sz = t.layer.drawableSize;
        const uint32_t w = static_cast<uint32_t>(std::clamp(sz.width, 0.0, 16384.0));
        const uint32_t h = static_cast<uint32_t>(std::clamp(sz.height, 0.0, 16384.0));
        if (w != t.delay_w || h != t.delay_h) {
            release_delay_ring(t);  // a new size needs new textures; the history restarts from the next frame
            t.delay_w = w;
            t.delay_h = h;
            t.delay_failed_ms = -1;
        }
        // Whole refreshes and the slot count (GPU memory cap included) from the shared planner.
        const uint64_t bytes_per_frame = static_cast<uint64_t>(w) * h * 4u;
        const prezent::av::VideoDelayPlan plan =
            prezent::av::plan_video_delay(t.delay_setting_ms, t.refresh_hz, bytes_per_frame);
        const size_t want = (w > 0 && h > 0) ? static_cast<size_t>(plan.slots) : 0u;
        if (want == 0) {
            if (!t.delay_ring.empty() || t.delay_alloc_gen != 0) release_delay_ring(t);
            t.delay_failed_ms = -1;
            return;
        }
        if (t.delay_failed_ms == t.delay_setting_ms) return;
        if (t.delay_ring.size() > want) {
            // Smaller delay: drop the excess history (empty slots first, then the oldest frames).
            while (t.delay_ring.size() > want) {
                size_t drop = 0;
                for (size_t i = 0; i < t.delay_ring.size(); ++i) {
                    const auto& a = t.delay_ring[i];
                    const auto& b = t.delay_ring[drop];
                    if (!a.valid && b.valid) { drop = i; continue; }
                    if (a.valid == b.valid && a.stamp_ns < b.stamp_ns) drop = i;
                }
                t.delay_ring.erase(t.delay_ring.begin() + static_cast<std::ptrdiff_t>(drop));
            }
        } else if (t.delay_ring.size() < want && t.delay_alloc_gen == 0) {
            request_delay_textures(t, want - t.delay_ring.size());
        }
    }

    // Picks where this frame is composed and which earlier frame goes to the drawable. False = ring not in use.
    // `compose_tex` comes back nil when this present adds nothing to the ring: presents less than 0.75 refresh
    // after the newest frame are folded (this display could not show both anyway), which is what lets
    // plan_video_delay's slot count always spans the delay however fast the host presents.
    bool route_through_delay_ring(
        ScreenOutputTarget& t,
        id<MTLTexture> drawable_tex,
        bool bypass,
        int64_t now_ns,
        id<MTLTexture> __strong* compose_tex,
        id<MTLTexture> __strong* show_tex) {
        const int32_t frames = t.delay_frames();
        if (frames <= 0 || !drawable_tex) return false;
        auto& ring = t.delay_ring;
        if (!ring[0].tex || ring[0].tex.width != drawable_tex.width || ring[0].tex.height != drawable_tex.height) return false;
        const double period = t.period_ns();
        int newest = -1;
        for (size_t i = 0; i < ring.size(); ++i) {
            if (ring[i].valid && (newest < 0 || ring[i].stamp_ns > ring[static_cast<size_t>(newest)].stamp_ns)) newest = static_cast<int>(i);
        }
        const bool write = bypass || newest < 0 ||
                           prezent::av::video_delay_should_store(now_ns, ring[static_cast<size_t>(newest)].stamp_ns, t.refresh_hz);
        int written = -1;
        *compose_tex = nil;
        if (write) {
            for (size_t i = 0; i < ring.size() && written < 0; ++i) {
                if (!ring[i].valid) written = static_cast<int>(i);
            }
            if (written < 0) {
                written = 0;
                for (size_t i = 1; i < ring.size(); ++i) {
                    if (ring[i].stamp_ns < ring[static_cast<size_t>(written)].stamp_ns) written = static_cast<int>(i);
                }
            }
            ring[static_cast<size_t>(written)].stamp_ns = now_ns;
            ring[static_cast<size_t>(written)].valid = true;
            *compose_tex = ring[static_cast<size_t>(written)].tex;
        }
        int shown = -1;
        if (bypass) {
            shown = written;  // blackout is a safety control: it is shown now, never `delay` later
        } else {
            // The newest frame at least `frames` refreshes old (to the nearest refresh); while the history is
            // shorter than that (just enabled or grown), the oldest one there is: the picture holds still.
            const int64_t due = now_ns - std::llround((static_cast<double>(frames) - 0.5) * period);
            int oldest = -1;
            for (size_t i = 0; i < ring.size(); ++i) {
                if (!ring[i].valid) continue;
                const int64_t st = ring[i].stamp_ns;
                if (oldest < 0 || st < ring[static_cast<size_t>(oldest)].stamp_ns) oldest = static_cast<int>(i);
                if (st <= due && (shown < 0 || st > ring[static_cast<size_t>(shown)].stamp_ns)) shown = static_cast<int>(i);
            }
            if (shown < 0) shown = oldest;
        }
        if (shown < 0) return false;
        *show_tex = ring[static_cast<size_t>(shown)].tex;
        t.delay_shown_stamp_ns = ring[static_cast<size_t>(shown)].stamp_ns;
        t.delay_shown_at_ns = now_ns;
        return true;
    }

    // Copies a composed ring frame to the drawable unchanged (exact size, identity geometry, no blending effect:
    // drawn over a transparent clear with the premultiplied pipeline).
    void encode_texture_copy(id<MTLCommandBuffer> cmd, id<MTLTexture> src, id<MTLTexture> dst) {
        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = dst;
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rp];
        if (!enc) return;
        LayerUniforms u{};
        apply_warp_uniforms(u, identity_warp());
        u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
        u.opacity = 1.0f;
        [enc setRenderPipelineState:blit_pso];
        [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
        [enc setFragmentTexture:src atIndex:0];
        [enc setFragmentSamplerState:linear_sampler atIndex:0];
        [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [enc endEncoding];
    }

    // Per present: settings (only when the state revision moved), background allocations, ring sizes, and the
    // values reported to the host.
    void prepare_delay_rings(uint64_t state_revision, int64_t now_ns) {
        if (state_revision != delay_settings_revision) {
            delay_settings_revision = state_revision;
            for (auto& [sid, t] : screen_outputs) {
                if (t) t->delay_setting_ms = std::clamp(prezent_get_screen_video_delay_ms(core, sid.c_str()), 0, 500);
            }
        }
        collect_delay_textures();
        bool any_ring = false;
        bool changed = false;
        for (auto& [sid, tp] : screen_outputs) {
            if (!tp) continue;
            ScreenOutputTarget& t = *tp;
            if (delays_output(t)) {
                update_delay_ring(t);
            } else if (!t.delay_ring.empty() || t.delay_alloc_gen != 0) {
                release_delay_ring(t);
            }
            any_ring = any_ring || t.delay_frames() > 0;
            const int32_t eff = delays_output(t) ? t.effective_delay_ms() : 0;
            if (eff != t.delay_published_ms) {
                t.delay_published_ms = eff;
                changed = true;
            }
        }
        if (changed) publish_effective_delays();
        // A frame composed now reaches the screen `delay` later: keep presenting until it has, even when
        // nothing else moves. A present that only flushes the ring does not extend this.
        if (any_ring && content_needs_present()) {
            for (auto& [sid, tp] : screen_outputs) {
                if (!tp || tp->delay_frames() <= 0) continue;
                const double period = tp->period_ns();
                tp->delay_settle_until_ns =
                    now_ns + std::llround((static_cast<double>(tp->delay_frames()) + 2.0) * period);
            }
        }
    }

    void publish_effective_delays() {
        std::lock_guard<std::mutex> lock(delay_pub_mutex);
        delay_published.clear();
        for (const auto& [sid, t] : screen_outputs) {
            if (t && t->delay_published_ms > 0) delay_published[sid] = t->delay_published_ms;
        }
    }

    bool delay_needs_present(int64_t now_ns) const {
        for (const auto& [sid, t] : screen_outputs) {
            if (!t) continue;
            if (t->delay_alloc_gen != 0) return true;  // picked up by the next present
            if (t->delay_frames() > 0 && now_ns < t->delay_settle_until_ns) return true;
        }
        return false;
    }

    // Something may look different from the last present (everything except the picture-delay ring flushing).
    bool content_needs_present() const {
        if (is_av_sync_test_active()) return true;
        if (media->in_flight.load(std::memory_order_acquire)) return true;
        if (stage_worker.has_work_or_ready()) return true;
        if (!video_player.active_path.empty() && video_player.needs_present()) return true;
        // Also while the camera is still starting, interrupted or being retried: its frames arrive from another
        // queue, so only a running loop shows them the moment it (re)appears. A lost camera costs a plain present.
        if (camera_wanted) return true;
        if (any_transition_active()) return true;
        if (program_recorder.is_active()) return true;
        // Refresh native Stage Display / Stage NDI once per second as wall-clock & timers advance.
        bool stage_active = (ndi_was_active && ndi_screen_id == "screen_stage");
        if (!stage_active) {
            for (const auto& [sid, tgt] : screen_outputs) {
                if (tgt && tgt->role == "stage" && tgt->display_connected) { stage_active = true; break; }
            }
        }
        if (stage_active) {
            const int64_t now_sec = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            if (now_sec != last_stage_clock_sec) return true;
        }
        if (!core) return false;
        // Self-consistent with core: whatever changed the output since the last rendered frame (LAN remote,
        // MIDI, timers, a failed overlay upload) still needs a present, whoever caused it.
        if (prezent_get_state_revision(core) != rendered_state_revision) return true;
        // Recording requests do not move the state revision; one present is needed to act on them.
        PrezentProductionStatus prod{};
        if (prezent_get_production_status(core, &prod) == PREZENT_OK && prod.is_recording) return true;
        // Neither do audio play / stop and switching the NDI / DeckLink outputs (possibly from a LAN remote or
        // MIDI, with no host present to follow): the track kept playing after "stop" until the next slide change.
        PrezentBroadcastStatus bstatus{};
        if (prezent_get_broadcast_status(core, &bstatus) == PREZENT_OK) {
            if (audio_player.active_path != bstatus.active_audio_track_path ||
                audio_player.active_channel_start != bstatus.active_audio_channel_start) return true;
            if ((bstatus.ndi_sender_active != 0) != ndi_was_active) return true;
        }
        PrezentDeckLinkConfig dl_cfg{};
        if (prezent_decklink_get_config(core, &dl_cfg) == PREZENT_OK &&
            (dl_cfg.enabled != 0) != decklink_was_active) return true;
        return false;
    }

    // NDI / DeckLink frames of a delayed screen are sent `delay` later (exact ms: they have no refresh grid).
    struct DelayedStreamFrame {
        int64_t due_ns = 0;
        std::vector<uint8_t> rgba;
        bool to_ndi = false;
        bool to_decklink = false;
    };
    static constexpr size_t kMaxDelayedStreamFrames = 8;  // 1080p RGBA: 8 MB each
    static constexpr uint32_t kStreamW = 1920;
    static constexpr uint32_t kStreamH = 1080;
    std::deque<DelayedStreamFrame> delayed_stream_frames;

    void submit_stream_frame_now(const uint8_t* rgba, bool to_ndi, bool to_decklink) {
        if (to_ndi) prezent_submit_ndi_rgba_frame(core, rgba, kStreamW, kStreamH);
        if (to_decklink) prezent_decklink_submit_rgba_frame(core, rgba, kStreamW, kStreamH);
    }

    void flush_delayed_stream_frames(int64_t now_ns) {
        while (!delayed_stream_frames.empty() && delayed_stream_frames.front().due_ns <= now_ns) {
            const DelayedStreamFrame& f = delayed_stream_frames.front();
            submit_stream_frame_now(f.rgba.data(), f.to_ndi, f.to_decklink);
            delayed_stream_frames.pop_front();
        }
    }

    void send_stream_frame(bool to_ndi, bool to_decklink, int32_t delay_ms) {
        if (delay_ms <= 0) {
            flush_delayed_stream_frames(INT64_MAX);  // keep the order when the delay is switched off
            submit_stream_frame_now(ndi_stream_rgba.data(), to_ndi, to_decklink);
            return;
        }
        if (delayed_stream_frames.size() >= kMaxDelayedStreamFrames) {
            const DelayedStreamFrame& f = delayed_stream_frames.front();  // bounded memory: send the oldest early
            submit_stream_frame_now(f.rgba.data(), f.to_ndi, f.to_decklink);
            delayed_stream_frames.pop_front();
        }
        delayed_stream_frames.push_back(DelayedStreamFrame{
            prezent::av::AvSyncClock::now_ns() + static_cast<int64_t>(std::clamp(delay_ms, 0, 500)) * 1'000'000LL,
            ndi_stream_rgba, to_ndi, to_decklink});
    }

    // ---- Automatic A/V sync measurement ----

    std::shared_ptr<prezent::av::AvSyncMeasureSession> measure = std::make_shared<prezent::av::AvSyncMeasureSession>();
    PrezentAvSyncCapture* measure_capture = nil;
    std::string measure_screen_id;

    void stop_measure_capture() {
        if (measure_capture) {
            [measure_capture stop];  // async on its own queue; the capture object keeps the session alive
            measure_capture = nil;
        }
    }

    // The A/V sync test is on `sid` (directly or globally) and not blacked out.
    bool av_sync_showing_on(const std::string& sid, bool global_blackout) const {
        if (!core || global_blackout || av_sync_epoch_ns <= 0) return false;
        if (resolve_test_pattern_for_screen(sid).pattern != PREZENT_TEST_PATTERN_AV_SYNC) return false;
        PrezentRenderSnapshot ss{};
        if (prezent_get_screen_render_snapshot(core, sid.c_str(), &ss) == PREZENT_OK && ss.is_blackout) return false;
        return true;
    }

    // Picture delay actually applied to `sid` and its refresh period (ms).
    std::pair<int32_t, double> screen_delay_and_period(const std::string& sid) const {
        auto it = screen_outputs.find(sid);
        if (it == screen_outputs.end() || !it->second) {
            return {0, 1000.0 / std::clamp(display_refresh_hz, 10.0, 500.0)};
        }
        const ScreenOutputTarget& t = *it->second;
        return {delays_output(t) ? t.effective_delay_ms() : 0, t.period_ns() * 1e-6};
    }

    bool current_blackout() const {
        PrezentRenderSnapshot snap{};
        return core && prezent_get_render_snapshot(core, &snap) == PREZENT_OK && snap.is_blackout;
    }

    // Housekeeping tick (render thread, never the audio thread): ends the capture once the data is complete or the
    // measurement failed, and hands the analysis to a background queue.
    void measurement_housekeeping(bool global_blackout) {
        if (!measure_capture) return;
        if (measure->collecting()) {
            const int64_t now = prezent::av::AvSyncClock::now_ns();
            const int32_t video_delay = screen_delay_and_period(measure_screen_id).first;
            const bool showing = av_sync_showing_on(measure_screen_id, global_blackout);
            if (measure->poll(now, prezent_get_audio_output_delay_ms(core), video_delay, showing)) {
                std::shared_ptr<prezent::av::AvSyncMeasureSession> sess = measure;
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                    try {
                        sess->finish();
                    } catch (...) {
                        std::fprintf(stderr, "[prezent-engine] A/V measurement analysis: caught exception\n");
                    }
                });
            }
        }
        if (!measure->collecting()) stop_measure_capture();
    }

    PrezentStatus start_measurement(const std::string& sid, const char* camera_id, const char* mic_id, int32_t beats) {
        if (!av_sync_showing_on(sid, current_blackout())) return PREZENT_ERR_NOT_FOUND;
        NSString* cam_uid = [NSString stringWithUTF8String:camera_id];
        NSString* mic_uid = [NSString stringWithUTF8String:mic_id];
        AVCaptureDevice* cam = cam_uid.length ? [AVCaptureDevice deviceWithUniqueID:cam_uid] : nil;
        AVCaptureDevice* mic = mic_uid.length ? [AVCaptureDevice deviceWithUniqueID:mic_uid] : nil;
        if (!cam || ![cam hasMediaType:AVMediaTypeVideo] || !mic || ![mic hasMediaType:AVMediaTypeAudio]) {
            return PREZENT_ERR_NOT_FOUND;
        }
        // Never ask here: the app requests access. Asking would also open an OS prompt mid-show.
        if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] != AVAuthorizationStatusAuthorized ||
            [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] != AVAuthorizationStatusAuthorized) {
            return PREZENT_ERR_IO;
        }
        NSError* err = nil;
        AVCaptureDeviceInput* cam_in = [AVCaptureDeviceInput deviceInputWithDevice:cam error:&err];
        AVCaptureDeviceInput* mic_in = cam_in ? [AVCaptureDeviceInput deviceInputWithDevice:mic error:&err] : nil;
        if (!cam_in || !mic_in) {
            std::fprintf(stderr, "[prezent_engine] A/V measurement: device can't be opened: %s\n",
                         prezent_error_text(err, "unknown error").c_str());
            return PREZENT_ERR_IO;
        }
        stop_measure_capture();
        const auto [video_delay, frame_ms] = screen_delay_and_period(sid);
        prezent::av::AvSyncMeasureSession::StartParams p;
        p.epoch_ns = av_sync_epoch_ns;
        p.now_ns = prezent::av::AvSyncClock::now_ns();
        p.beats = beats;
        p.audio_delay_ms = prezent_get_audio_output_delay_ms(core);
        p.video_delay_ms = video_delay;
        p.frame_ms = frame_ms;
        measure->start(p);
        measure_screen_id = sid;
        measure_capture = [[PrezentAvSyncCapture alloc] initWithMeasurement:measure];
        [measure_capture startWithCamera:cam_in microphone:mic_in];
        rendered_state_revision = UINT64_MAX;
        return PREZENT_OK;
    }

    void cancel_measurement() {
        stop_measure_capture();
        measure->cancel();
        rendered_state_revision = UINT64_MAX;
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

    id<MTLTexture> acquire_test_pattern_texture(
        const std::string& screen_id,
        const ScreenPatternSetting& setting,
        uint32_t target_w,
        uint32_t target_h) {
        if (!device || setting.pattern == PREZENT_TEST_PATTERN_NONE) return nil;
        const uint32_t w = std::clamp<uint32_t>(target_w > 0 ? target_w : 1920u, 320u, 3840u);
        const uint32_t h = std::clamp<uint32_t>(target_h > 0 ? target_h : 1080u, 180u, 2160u);
        const std::string slot_id = screen_id.empty() ? std::string("screen_main") : screen_id;
        const int32_t delay_ms = (setting.pattern == PREZENT_TEST_PATTERN_AV_SYNC && core)
            ? prezent_get_audio_output_delay_ms(core)
            : 0;
        const std::string key = std::to_string(setting.pattern) + "|" + std::to_string(w) + "x" + std::to_string(h)
            + "|" + slot_id + "|" + setting.custom_path + "|d=" + std::to_string(delay_ms);
        if (auto it = test_pattern_tex_cache.find(slot_id); it != test_pattern_tex_cache.end() && it->second.key == key && it->second.tex != nil) {
            return it->second.tex;
        }

        id<MTLTexture> tex = nil;
        if (setting.pattern == PREZENT_TEST_PATTERN_CUSTOM_IMAGE) {
            if (!setting.custom_path.empty()) {
                const LoadedStillTexture loaded = load_still_image_texture(device, setting.custom_path);
                tex = loaded.tex;
            }
        } else {
            if (prezent::calibration::generate_test_pattern_rgba(
                    setting.pattern, w, h, slot_id.c_str(), test_pattern_scratch_rgba,
                    delay_ms, /*av_sync_static_zero_ref=*/false)) {
                tex = new_overlay_texture(device, w, h, test_pattern_scratch_rgba.data(), static_cast<size_t>(w) * 4u);
            }
        }
        if (tex) {
            test_pattern_tex_cache[slot_id] = CachedTestPatternTex{key, tex};
        }
        return tex;
    }

    void overlay_cache_clear() {
        overlay_cache.clear();
        overlay_cache_tick = 0;
        clear_test_pattern_cache();
        stage_worker.reset_pending();
        for (uint32_t i = 0; i < kStageTexRingCount; ++i) stage_tex_ring[i] = nil;
        stage_tex_slot = 0;
        stage_tex_hash = 0;
        stage_active_tex = nil;
    }

    bool acquire_overlay_texture(
        const PrezentRenderSnapshot& snap,
        uint32_t width,
        uint32_t height,
        id<MTLTexture> __strong* out_tex) {
        *out_tex = nil;
        if (width == 0 || height == 0 || !prezent::render::snapshot_has_any_overlay(snap)) return true;

        const auto key = prezent::render::compute_overlay_visual_key(snap, width, height);
        const bool bypass_cache = has_injected_fault(kFaultOverlayTexture);
        if (!bypass_cache) {
            if (auto it = overlay_cache.find(key); it != overlay_cache.end() && it->second.tex != nil) {
                it->second.last_used = ++overlay_cache_tick;
                *out_tex = it->second.tex;
                return true;
            }
        }

        id<MTLTexture> next = nil;
        if (!rasterize_slide_overlay(core, device, snap, width, height, &next, &overlay_scratch_rgba)) {
            return false;
        }
        if (next != nil) {
            while (overlay_cache.size() >= kOverlayCacheMaxEntries) {
                auto oldest = overlay_cache.begin();
                for (auto it = overlay_cache.begin(); it != overlay_cache.end(); ++it) {
                    if (it->second.last_used < oldest->second.last_used) oldest = it;
                }
                overlay_cache.erase(oldest);
            }
            overlay_cache[key] = CachedOverlayEntry{next, ++overlay_cache_tick};
        }
        *out_tex = next;
        return true;
    }

    id<MTLTexture> upload_stage_bitmap_to_ring(const uint8_t* rgba, uint32_t w, uint32_t h) {
        if (!device || !rgba || w == 0 || h == 0) return nil;
        const uint32_t slot = stage_tex_slot;
        id<MTLTexture> tex = stage_tex_ring[slot];
        if (!tex || tex.width != w || tex.height != h) {
            tex = new_overlay_texture(device, w, h, rgba, static_cast<size_t>(w) * 4);
            if (!tex) return nil;
            stage_tex_ring[slot] = tex;
        } else {
            [tex replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:rgba bytesPerRow:static_cast<size_t>(w) * 4];
        }
        stage_tex_slot = (slot + 1u) % kStageTexRingCount;
        stage_active_tex = tex;
        return tex;
    }

    // Forgets every queued or running load without waiting for it: its result is of an older generation.
    void drain_media_loader() {
        media->gen.fetch_add(1, std::memory_order_acq_rel);
        media->in_flight.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(media->mutex);
        media->has_pending_still = false;
        media->pending_still = LoadedStillTexture{};
        media->has_pending_video = false;
        media->pending_video = PreparedMacVideo{};
    }

    uint64_t cached_revision = 0;
    // prezent_get_state_revision() as of the last fully rendered frame; UINT64_MAX = a redraw is owed.
    uint64_t rendered_state_revision = UINT64_MAX;
    bool has_presented_slide = false;
    bool transition_active = false;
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

    void release_camera() {
        if (camera_capture) {
            [camera_capture setWanted:NO];  // session teardown runs on its own queue, which keeps the object alive
            camera_capture = nil;
        }
        camera_wanted = false;
    }

    void stop_observing_screens() {
        if (app_screen_observer) {
            [[NSNotificationCenter defaultCenter] removeObserver:app_screen_observer];
            app_screen_observer = nil;
        }
        for (auto& [sid, target] : screen_outputs) {
            if (target && target->window_screen_observer) {
                [[NSNotificationCenter defaultCenter] removeObserver:target->window_screen_observer];
                target->window_screen_observer = nil;
            }
        }
    }

    ScreenOutputTarget* main_output() const {
        auto it = screen_outputs.find("screen_main");
        return it != screen_outputs.end() ? it->second.get() : nullptr;
    }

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

    PrezentRenderer() {
        program_recorder.feedback = feedback;
        audio_player.feedback = feedback;
        video_player.feedback = feedback;
    }

    ~PrezentRenderer() {
        alive->store(false, std::memory_order_release);
        stop_observing_screens();
        video_player.detach_core();
        video_player.stop();
        worship_pad_audio.stop();
        stage_worker.stop();
        drain_media_loader();
        overlay_cache_clear();
        still_cache_clear();
        release_camera();
        // Capture callbacks and a running analysis hold their own reference to the session: nothing waits here.
        stop_measure_capture();
        measure->cancel();
    }

    // ---- Multi-Output Window Placement & Display Hot-Plug (main thread) ----

    static uint32_t display_id_of(NSScreen* screen) {
        NSNumber* num = screen.deviceDescription[@"NSScreenNumber"];
        return num ? num.unsignedIntValue : 0;
    }

    static std::vector<uint32_t> attached_display_ids(NSArray<NSScreen*>* screens) {
        std::vector<uint32_t> ids;
        for (NSScreen* screen in screens) ids.push_back(display_id_of(screen));
        return ids;
    }

    void remember_target_display(ScreenOutputTarget& target, NSArray<NSScreen*>* screens, NSUInteger idx) {
        NSScreen* screen = screens[idx];
        target.display_id = display_id_of(screen);
        target.display_index = static_cast<int32_t>(idx);
        target.companion_ids.clear();
        for (NSUInteger i = 0; i < screens.count; ++i) {
            if (i != idx) target.companion_ids.push_back(display_id_of(screens[i]));
        }
        target.display_name = screen.localizedName ? std::string([screen.localizedName UTF8String]) : std::string();
        target.display_connected = true;
        target.refresh_hz = 60.0;
        if (@available(macOS 12.0, *)) {
            const NSInteger max_fps = screen.maximumFramesPerSecond;
            if (max_fps >= 24 && max_fps <= 480) target.refresh_hz = static_cast<double>(max_fps);
        }
    }

    void place_target_window(ScreenOutputTarget& target, NSArray<NSScreen*>* screens, NSUInteger idx) {
        remember_target_display(target, screens, idx);
        NSScreen* screen = screens[idx];
        const NSRect frame = screen.frame;
        const CGFloat scale = screen.backingScaleFactor;
        target.pacing = LayerPacing{};
        [target.window setFrame:frame display:YES];
        target.layer.contentsScale = scale;
        target.layer.drawableSize = CGSizeMake(frame.size.width * scale, frame.size.height * scale);
        [target.window orderFrontRegardless];
        if (target.screen_id == "screen_main" || screen_outputs.size() == 1) {
            display_refresh_hz = detect_macos_display_refresh_hz(target.window);
        }
    }

    void sync_all_screen_displays() {
        if (screen_outputs.empty()) return;
        NSArray<NSScreen*>* screens = [NSScreen screens];
        const std::vector<uint32_t> ids = attached_display_ids(screens);
        bool any_changed = false;
        for (const std::string& sid : output_order) {
            auto it = screen_outputs.find(sid);
            if (it == screen_outputs.end() || !it->second || !it->second->window) continue;
            ScreenOutputTarget& target = *it->second;
            const int32_t idx = resolve_audience_display(ids, target.display_id, target.companion_ids);
            if (idx < 0) {
                if (target.display_connected) {
                    std::fprintf(stderr, "[prezent_engine] Output \"%s\" display \"%s\" disconnected; hidden until it returns.\n",
                                 target.screen_id.c_str(), target.display_name.c_str());
                    feedback->post("Display \"" + target.display_name + "\" (" + target.screen_id + ") was disconnected.");
                }
                target.display_connected = false;
                target.display_index = -1;
                [target.window orderOut:nil];
                continue;
            }
            const bool was_connected = target.display_connected;
            NSScreen* screen = screens[static_cast<NSUInteger>(idx)];
            if (was_connected && display_id_of(screen) == target.display_id &&
                NSEqualRects(target.window.frame, screen.frame) &&
                target.layer.contentsScale == screen.backingScaleFactor) {
                remember_target_display(target, screens, static_cast<NSUInteger>(idx));
                if (target.screen_id == "screen_main") {
                    display_refresh_hz = detect_macos_display_refresh_hz(target.window);
                }
                continue;
            }
            place_target_window(target, screens, static_cast<NSUInteger>(idx));
            if (!was_connected) {
                std::fprintf(stderr, "[prezent_engine] Output \"%s\" display \"%s\" connected; restored.\n",
                             target.screen_id.c_str(), target.display_name.c_str());
                feedback->post("Display \"" + target.display_name + "\" is connected again.");
            }
            any_changed = true;
        }
        if (any_changed) {
            rendered_state_revision = UINT64_MAX;
            prezent_render_present_frame(this);
        }
    }

    void ensure_app_screen_observer() {
        if (app_screen_observer) return;
        std::shared_ptr<std::atomic<bool>> token = alive;
        PrezentRenderer* renderer = this;
        app_screen_observer = [[NSNotificationCenter defaultCenter]
            addObserverForName:NSApplicationDidChangeScreenParametersNotification
                        object:nil
                         queue:[NSOperationQueue mainQueue]
                    usingBlock:^(__unused NSNotification* note) {
                        if (!token->load(std::memory_order_acquire)) return;
                        try {
                            renderer->sync_all_screen_displays();
                        } catch (...) {
                            std::fprintf(stderr, "[prezent-engine] screen change handler: caught exception\n");
                        }
                    }];
    }

    int32_t pick_display_for_screen(const std::vector<uint32_t>& ids, const std::string& screen_id, int32_t requested_index) const {
        if (requested_index >= 0) {
            return pick_audience_display(ids, requested_index);
        }
        // Auto mode (-1): choose the first external display NOT currently used by another open screen output!
        for (size_t i = 1; i < ids.size(); ++i) {
            bool in_use = false;
            for (const auto& [sid, tgt] : screen_outputs) {
                if (sid != screen_id && tgt && tgt->display_connected && tgt->display_id == ids[i]) {
                    in_use = true;
                    break;
                }
            }
            if (!in_use) return static_cast<int32_t>(i);
        }
        return pick_audience_display(ids, -1);
    }

    PrezentStatus open_screen_output(const std::string& screen_id, int32_t display_index, const std::string& role) {
        if (screen_id.empty()) return PREZENT_ERR_INVALID_ARG;
        NSArray<NSScreen*>* screens = [NSScreen screens];
        const std::vector<uint32_t> ids = attached_display_ids(screens);
        const int32_t idx = pick_display_for_screen(ids, screen_id, display_index);
        if (idx < 0) return PREZENT_ERR_NOT_FOUND;

        NSScreen* screen = screens[static_cast<NSUInteger>(idx)];
        const NSRect frame = screen.frame;

        auto& slot = screen_outputs[screen_id];
        if (!slot) {
            slot = std::make_unique<ScreenOutputTarget>();
            slot->screen_id = screen_id;
            slot->in_flight_sem = dispatch_semaphore_create(3);
            if (std::find(output_order.begin(), output_order.end(), screen_id) == output_order.end()) {
                if (screen_id == "screen_main") {
                    output_order.insert(output_order.begin(), screen_id);
                } else {
                    output_order.push_back(screen_id);
                }
            }
        }
        slot->role = role;
        slot->cached_revision = 0;
        slot->cached_stage_hash = 0;

        if (!slot->window) {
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
            win.canHide = NO;
            win.hidesOnDeactivate = NO;

            NSView* content = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
            content.wantsLayer = YES;
            CAMetalLayer* layer = [CAMetalLayer layer];
            configure_metal_layer(layer, device, &video_config);
            layer.frame = content.bounds;
            content.layer = layer;
            win.contentView = content;

            slot->window = win;
            slot->layer = layer;

            std::shared_ptr<std::atomic<bool>> token = alive;
            PrezentRenderer* renderer = this;
            slot->window_screen_observer = [[NSNotificationCenter defaultCenter]
                addObserverForName:NSWindowDidChangeScreenNotification
                            object:win
                             queue:[NSOperationQueue mainQueue]
                        usingBlock:^(__unused NSNotification* note) {
                            if (!token->load(std::memory_order_acquire)) return;
                            try {
                                renderer->sync_all_screen_displays();
                            } catch (...) {}
                        }];
        }

        place_target_window(*slot, screens, static_cast<NSUInteger>(idx));
        ensure_app_screen_observer();
        delay_settings_revision = UINT64_MAX;
        rendered_state_revision = UINT64_MAX;
        return prezent_render_present_frame(this);
    }

    PrezentStatus close_screen_output(const std::string& screen_id) {
        auto it = screen_outputs.find(screen_id);
        if (it == screen_outputs.end()) return PREZENT_OK;
        if (it->second) {
            if (it->second->window_screen_observer) {
                [[NSNotificationCenter defaultCenter] removeObserver:it->second->window_screen_observer];
                it->second->window_screen_observer = nil;
            }
            if (it->second->window) {
                [it->second->window orderOut:nil];
                it->second->window = nil;
                it->second->layer = nil;
            }
        }
        screen_outputs.erase(it);
        output_order.erase(std::remove(output_order.begin(), output_order.end(), screen_id), output_order.end());
        publish_effective_delays();
        if (screen_outputs.empty() && app_screen_observer) {
            [[NSNotificationCenter defaultCenter] removeObserver:app_screen_observer];
            app_screen_observer = nil;
        }
        return PREZENT_OK;
    }

    void close_all_screen_outputs() {
        stop_observing_screens();
        for (auto& [sid, target] : screen_outputs) {
            if (target && target->window) {
                [target->window orderOut:nil];
                target->window = nil;
                target->layer = nil;
            }
        }
        screen_outputs.clear();
        output_order.clear();
        publish_effective_delays();
    }

    // Everything that belongs to one MTLDevice. Built completely before any of it replaces the live state.
    struct DeviceState {
        std::vector<EnumeratedMetalDevice> adapters;
        int32_t adapter_index = 0;
        id<MTLDevice> device = nil;
        id<MTLCommandQueue> queue = nil;
        id<MTLRenderPipelineState> backdrop_pso = nil;
        id<MTLRenderPipelineState> blit_pso = nil;
        id<MTLRenderPipelineState> nv12_pso = nil;
        id<MTLSamplerState> linear_sampler = nil;
    };

    // On failure the renderer is left exactly as it was (still rendering on the previous device, if any).
    bool init_metal(int32_t requested_adapter_index = -1) {
        DeviceState next;
        if (!build_device_state(requested_adapter_index, next)) return false;

        // Commit: drop every resource created with the previous device before switching, so nothing made
        // by one device is ever used with another device's command queue.
        cached_warp.tr_x = 1.0f; cached_warp.br_x = 1.0f; cached_warp.br_y = 1.0f; cached_warp.bl_y = 1.0f;
        cached_warp.blend_gamma = 2.2f; cached_warp.led_crop_w = 1.0f; cached_warp.led_crop_h = 1.0f;
        drain_media_loader();
        overlay_cache_clear();
        still_cache_clear();
        if (!media_loader_queue) {
            // Concurrent: a load stuck on an unreachable volume must not hold up every later background
            // (results are ordered by generation, not by completion).
            dispatch_queue_attr_t qattr = dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_CONCURRENT, QOS_CLASS_USER_INITIATED, 0);
            media_loader_queue = dispatch_queue_create("com.prezent.media.loader", qattr);
        }
        release_camera();
        video_player.reset_device();
        still_bg_tex = nil;
        still_bg_w = 0;
        still_bg_h = 0;
        still_bg_is_ycocg = false;
        still_bg_subsampled = false;
        clear_still_on_video_frame = false;
        prev_slide_tex = nil;
        cached_slide_tex = nil;
        has_presented_slide = false;
        transition_active = false;
        cached_revision = 0;
        cached_media_revision = 0;
        rendered_state_revision = UINT64_MAX;

        adapters = std::move(next.adapters);
        active_adapter_index = next.adapter_index;
        for (size_t i = 0; i < adapters.size(); ++i) {
            adapters[i].info.is_active = (static_cast<int32_t>(i) == active_adapter_index) ? 1 : 0;
        }
        active_gpu = adapters[static_cast<size_t>(active_adapter_index)].info;
        backend_name_cache = std::string(active_gpu.backend) + " (" + active_gpu.name + ") + Media Engine NV12 + HAP";
        device = next.device;
        queue = next.queue;
        backdrop_pso = next.backdrop_pso;
        blit_pso = next.blit_pso;
        nv12_pso = next.nv12_pso;
        linear_sampler = next.linear_sampler;
        // In-flight command buffers of the old queue keep (and signal) the old semaphores.
        preview_in_flight_sem = dispatch_semaphore_create(3);

        // Lazy-allocate video texture cache & AVCapture camera delegate
        // ONLY when video/camera/recording actually activates -> faster cold launch & leaner RAM!
        program_recorder.init_device(device);
        preview_pacing = LayerPacing{};

        for (auto& [sid, target] : screen_outputs) {
            if (!target) continue;
            target->prev_slide_tex = nil;
            target->cached_slide_tex = nil;
            target->cached_revision = 0;
            target->cached_stage_hash = 0;
            target->has_presented_slide = false;
            target->transition_active = false;
            target->in_flight_sem = dispatch_semaphore_create(3);
            target->pacing = LayerPacing{};
            release_delay_ring(*target);  // its textures belong to the previous device; rebuilt on the next present
            target->delay_w = 0;
            target->delay_h = 0;
            if (target->layer) configure_metal_layer(target->layer, device, &video_config);
        }

        ScreenOutputTarget* main_out = main_output();
        display_refresh_hz = detect_macos_display_refresh_hz(main_out ? main_out->window : nil);
        if (CAMetalLayer* prev = preview_layer) configure_metal_layer(prev, device, &video_config);
        return true;
    }

    static bool build_device_state(int32_t requested_adapter_index, DeviceState& out) {
        out.adapters = enumerate_metal_devices();
        if (out.adapters.empty()) {
            std::fprintf(stderr, "[prezent_engine] No Metal GPU devices returned by MTLCopyAllDevices/MTLCreateSystemDefaultDevice.\n");
            return false;
        }

        int32_t chosen = 0;
        if (requested_adapter_index >= 0 && static_cast<size_t>(requested_adapter_index) < out.adapters.size()) {
            chosen = requested_adapter_index;
        }
        out.adapter_index = chosen;
        id<MTLDevice> device = out.adapters[static_cast<size_t>(chosen)].device;
        if (!device) return false;
        out.device = device;

        out.queue = [device newCommandQueue];
        if (!out.queue) {
            std::fprintf(stderr, "[prezent_engine] Failed to create MTLCommandQueue.\n");
            return false;
        }
        if (consume_injected_fault(kFaultInitMetal)) {
            std::fprintf(stderr, "[prezent_engine] Metal init failed (injected test fault).\n");
            return false;
        }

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
        out.backdrop_pso = [device newRenderPipelineStateWithDescriptor:bgDesc error:&err];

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
        out.blit_pso = [device newRenderPipelineStateWithDescriptor:blitDesc error:&err];

        MTLRenderPipelineDescriptor* nv12Desc = [blitDesc copy];
        nv12Desc.fragmentFunction = fs_nv12;
        if (binArchive) nv12Desc.binaryArchives = @[binArchive];
        out.nv12_pso = [device newRenderPipelineStateWithDescriptor:nv12Desc error:&err];
        if (!out.backdrop_pso || !out.blit_pso || !out.nv12_pso) {
            std::fprintf(stderr, "[prezent_engine] Metal pipeline creation failed: %s\n",
                         err ? [[err localizedDescription] UTF8String] : "unknown");
            return false;
        }

        // Persist newly compiled binary archive asynchronously so future launches skip PSO compile
        if (binArchive && archiveUrl && !archiveLoadedFromDisk) {
            if (@available(macOS 11.0, *)) {
                [binArchive addRenderPipelineFunctionsWithDescriptor:bgDesc error:nil];
                [binArchive addRenderPipelineFunctionsWithDescriptor:blitDesc error:nil];
                [binArchive addRenderPipelineFunctionsWithDescriptor:nv12Desc error:nil];
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                    @autoreleasepool {
                        [binArchive serializeToURL:archiveUrl error:nil];
                    }
                });
            }
        }

        MTLSamplerDescriptor* sDesc = [[MTLSamplerDescriptor alloc] init];
        sDesc.minFilter = MTLSamplerMinMagFilterLinear;
        sDesc.magFilter = MTLSamplerMinMagFilterLinear;
        sDesc.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sDesc.tAddressMode = MTLSamplerAddressModeClampToEdge;
        out.linear_sampler = [device newSamplerStateWithDescriptor:sDesc];
        if (!out.linear_sampler) {
            std::fprintf(stderr, "[prezent_engine] Failed to create MTLSamplerState.\n");
            return false;
        }
        return true;
    }

    void consume_pending_async_media(bool initial_system_muted) {
        LoadedStillTexture ready_still{};
        std::string ready_still_path;
        int64_t ready_still_mtime = 0;
        bool apply_still = false;

        PreparedMacVideo ready_video{};
        bool apply_video = false;

        const uint64_t cur_gen = media->gen.load(std::memory_order_acquire);
        {
            MediaMailbox& box = *media;
            std::lock_guard<std::mutex> lock(box.mutex);
            if (box.has_pending_still) {
                if (box.pending_still_gen == cur_gen) {
                    ready_still = box.pending_still;
                    ready_still_path = std::move(box.pending_still_path);
                    ready_still_mtime = box.pending_still_mtime_ns;
                    apply_still = true;
                }
                box.pending_still = LoadedStillTexture{};
                box.has_pending_still = false;
            }
            if (box.has_pending_video) {
                if (box.pending_video_gen == cur_gen) {
                    ready_video = box.pending_video;
                    apply_video = true;
                }
                box.pending_video = PreparedMacVideo{};
                box.has_pending_video = false;
            }
        }

        if (apply_still) {
            clear_still_on_video_frame = false;
            if (ready_still.tex) {
                video_player.stop();
                still_bg_tex = ready_still.tex;
                still_bg_w = ready_still.width;
                still_bg_h = ready_still.height;
                still_bg_is_ycocg = ready_still.is_ycocg;
                still_bg_subsampled = ready_still.subsampled;
                still_cache_insert(ready_still_path, ready_still_mtime, ready_still);
            } else {
                // mtime 0: the loader could not even stat it.
                const bool is_hap = has_extension(ready_still_path, {".hap"});
                std::fprintf(stderr, "[prezent_engine] Media background failed to load: %s\n", ready_still_path.c_str());
                feedback->post(std::string(is_hap ? "HAP file " : "Image ") + prezent_quoted_file_name(ready_still_path) +
                               (ready_still_mtime == 0 ? " can't be found." : " can't be shown (damaged or unsupported file)."));
            }
            media->in_flight.store(false, std::memory_order_release);
        }
        if (apply_video) {
            // An unplayable file is recorded as failed inside attach_prepared (no player, no continuous redraw).
            video_player.sync_audio_routing(core);
            const bool attached = video_player.attach_prepared(
                device, ready_video, video_config.high_quality_10bit != 0, initial_system_muted);
            clear_still_on_video_frame = attached && (still_bg_tex != nil);
            media->in_flight.store(false, std::memory_order_release);
        }
    }

    void clear_all_media() {
        still_bg_tex = nil;
        still_bg_w = 0;
        still_bg_h = 0;
        still_bg_is_ycocg = false;
        still_bg_subsampled = false;
        clear_still_on_video_frame = false;
        video_player.stop();
    }

    void sync_media(const PrezentRenderSnapshot& snap, bool initial_system_muted) {
        consume_pending_async_media(initial_system_muted);
        if (snap.media_revision == cached_media_revision) {
            // No answer for 10 s (unreachable network share, dying disk): the operator sees nothing happen.
            if (!slow_load_noticed && media->in_flight.load(std::memory_order_acquire) &&
                CACurrentMediaTime() - media_load_started > 10.0) {
                slow_load_noticed = true;
                feedback->post(prezent_quoted_file_name(snap.active_media_path) + " is taking very long to load (disk or network unreachable?).");
            }
            return;
        }
        cached_media_revision = snap.media_revision;
        media_load_started = CACurrentMediaTime();
        slow_load_noticed = false;
        const uint64_t gen = media->gen.fetch_add(1, std::memory_order_acq_rel) + 1;
        media->in_flight.store(false, std::memory_order_release);
        std::shared_ptr<MediaMailbox> box = media;  // the loader blocks must not capture `this`

        const std::string path(snap.active_media_path);
        if (path.empty() || !device) {
            clear_all_media();
            return;
        }

        const bool is_hap = has_extension(path, {".hap"});
        const bool is_video = has_extension(path, {".mp4", ".mov", ".m4v", ".mxf", ".ts", ".mkv", ".avi"});
        const bool is_image = has_extension(path, {".png", ".jpg", ".jpeg", ".heic", ".heif", ".webp", ".tif", ".tiff", ".bmp", ".gif", ".dng", ".cr2", ".nef", ".arw"});

        if (is_hap || is_image) {
            // Instant 0 ms LRU cache hit for recently visited graphic slides!
            LoadedStillTexture hit{};
            if (still_cache_lookup(path, hit)) {
                video_player.stop();
                clear_still_on_video_frame = false;
                still_bg_tex = hit.tex;
                still_bg_w = hit.width;
                still_bg_h = hit.height;
                still_bg_is_ycocg = hit.is_ycocg;
                still_bg_subsampled = hit.subsampled;
                return;
            }
            // Keep the previous media background visible while the new image decodes off-thread so
            // switching graphics never flashes the fallback backdrop.
            media->in_flight.store(true, std::memory_order_release);
            id<MTLDevice> dev = device;
            const std::string path_copy = path;
            dispatch_async(media_loader_queue, ^{
                @autoreleasepool {
                    if (box->gen.load(std::memory_order_acquire) != gen) return;
                    dispatch_semaphore_wait(box->loader_sem, DISPATCH_TIME_FOREVER);
                    struct SemRelease {
                        dispatch_semaphore_t sem;
                        ~SemRelease() { dispatch_semaphore_signal(sem); }
                    } release_guard{box->loader_sem};
                    if (box->gen.load(std::memory_order_acquire) != gen) return;
                    stall_while_injected();
                    const int64_t mt = file_mtime_ns(path_copy);
                    // Loader thread: nothing (C++ or NSException) may escape a dispatch block.
                    LoadedStillTexture loaded{};
                    try {
                        loaded = is_hap
                            ? load_hap_frame_file(dev, path_copy)
                            : load_still_image_texture(dev, path_copy);
                    } catch (...) {
                        loaded = LoadedStillTexture{};
                    }
                    std::lock_guard<std::mutex> lock(box->mutex);
                    if (box->gen.load(std::memory_order_acquire) == gen) {
                        box->pending_still = loaded;
                        box->pending_still_path = path_copy;
                        box->pending_still_mtime_ns = mt;
                        box->pending_still_gen = gen;
                        box->has_pending_still = true;
                    }
                }
            });
        } else if (is_video) {
            // Asynchronous constant-time moov header open + 10-bit codec probe for multi-GB 4K/8K videos!
            // Keep the previous media visible until the new video attaches and decodes its first frame.
            media->in_flight.store(true, std::memory_order_release);
            const std::string path_copy = path;
            const bool want_10bit = (video_config.high_quality_10bit != 0);
            const bool is_fg = (snap.media_is_foreground != 0);
            const uint8_t end_act = snap.media_end_action;
            dispatch_async(media_loader_queue, ^{
                @autoreleasepool {
                    if (box->gen.load(std::memory_order_acquire) != gen) return;
                    dispatch_semaphore_wait(box->loader_sem, DISPATCH_TIME_FOREVER);
                    struct SemRelease {
                        dispatch_semaphore_t sem;
                        ~SemRelease() { dispatch_semaphore_signal(sem); }
                    } release_guard{box->loader_sem};
                    if (box->gen.load(std::memory_order_acquire) != gen) return;
                    stall_while_injected();
                    PreparedMacVideo prep{};
                    try {
                        prep = prepare_video_asset_background(path_copy, want_10bit, is_fg, end_act);
                    } catch (...) {
                        prep = PreparedMacVideo{};
                        prep.path = path_copy;
                        prep.error = "the file could not be opened";
                    }
                    std::lock_guard<std::mutex> lock(box->mutex);
                    if (box->gen.load(std::memory_order_acquire) == gen) {
                        box->pending_video = prep;
                        box->pending_video_gen = gen;
                        box->has_pending_video = true;
                    }
                }
            });
        } else {
            std::fprintf(stderr, "[prezent_engine] Media background has an unsupported file type: %s\n", path.c_str());
            feedback->post(prezent_quoted_file_name(path) + " can't be shown (unsupported file type).");
        }
    }

    void sync_broadcast_and_audio(const PrezentRenderSnapshot& snap) {
        PrezentBroadcastStatus bstatus{};
        if (prezent_get_broadcast_status(core, &bstatus) != PREZENT_OK) return;

        float track_gain_db = 0.0f;
        bool track_muted = false;
        if (bstatus.active_audio_bus_id[0] != '\0') {
            PrezentAudioBusSummary buses[16]{};
            const int32_t nb = prezent_list_audio_buses(core, buses, 16);
            for (int32_t i = 0; i < nb; ++i) {
                if (std::strcmp(buses[i].id, bstatus.active_audio_bus_id) == 0) {
                    track_gain_db = buses[i].gain_db;
                    track_muted = buses[i].muted != 0;
                    break;
                }
            }
        }
        audio_player.sync(bstatus.active_audio_track_path, bstatus.active_audio_channel_start, track_gain_db, track_muted);
        update_av_sync_epoch_and_audio(snap.is_blackout);

        // Non-blocking: the capture object starts, stops, retries (with backoff) and recovers on its own queue.
        const bool want_camera = (bstatus.live_video_input_enabled != 0);
        if (want_camera != camera_wanted) {
            if (want_camera && !camera_capture && device) {
                camera_capture = [[PrezentCameraCaptureDelegate alloc] initWithMetalDevice:device feedback:feedback];
            }
            [camera_capture setWanted:want_camera ? YES : NO];
            camera_wanted = want_camera;
        }

        PrezentDeckLinkConfig dl_cfg{};
        const bool dl_active = (prezent_decklink_get_config(core, &dl_cfg) == PREZENT_OK && dl_cfg.enabled != 0);
        const bool ndi_active = (bstatus.ndi_sender_active != 0);
        // An output switched on mid-show gets the current frame now, not at the next slide change (it used
        // to stay empty when the revision had already been pushed to the other output or before a restart).
        const bool output_started = (ndi_active && !ndi_was_active) || (dl_active && !decklink_was_active);
        ndi_was_active = ndi_active;
        decklink_was_active = dl_active;
        if (!ndi_active && !dl_active) {
            std::vector<uint8_t>().swap(ndi_stream_rgba);  // both off: give the 8 MB frame buffer back
            delayed_stream_frames.clear();
        } else if (prezent_has_deterministic_text_engine(core)) {
            flush_delayed_stream_frames(prezent::av::AvSyncClock::now_ns());
            constexpr uint32_t kNdiW = kStreamW;
            constexpr uint32_t kNdiH = kStreamH;
            if (ndi_screen_id == "screen_stage") {
                PrezentStageSnapshot st_snap{};
                if (prezent_get_stage_snapshot(core, &st_snap) == PREZENT_OK) {
                    const uint64_t sh = stage_snapshot_hash(st_snap);
                    if (output_started || ndi_stage_hash != sh) {
                        ndi_stream_rgba.assign(static_cast<size_t>(kNdiW) * kNdiH * 4, 0);
                        if (prezent_render_stage_display_bitmap(core, kNdiW, kNdiH, ndi_stream_rgba.data(), ndi_stream_rgba.size()) == PREZENT_OK) {
                            if (ndi_active) prezent_submit_ndi_rgba_frame(core, ndi_stream_rgba.data(), kNdiW, kNdiH);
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
                        // Carries the picture delay of the screen it shows (the stage feed is never delayed).
                        send_stream_frame(ndi_active, dl_active,
                                          std::clamp(prezent_get_screen_video_delay_ms(core, target_ndi), 0, 500));
                        ndi_pushed_revision = snap.frame_revision;
                    }
                }
            }
        }

        prezent_get_screen_warp(core, snap.screen_id, &cached_warp);
        PrezentProductionStatus prod{};
        if (prezent_get_production_status(core, &prod) == PREZENT_OK) {
            for (uint64_t n = program_recorder.take_appended_count(); n > 0; --n) {
                prezent_report_recorded_frame(core);
            }
            if (!prod.is_recording) {
                program_recorder.stop();
            } else if (program_recorder.requested_path != prod.recording_path) {
                // One attempt per request (a failed start used to be retried, silently, on every presented frame).
                ScreenOutputTarget* main_out = main_output();
                if (main_out && main_out->layer && main_out->display_connected &&
                    main_out->layer.drawableSize.width >= 2.0 && main_out->layer.drawableSize.height >= 2.0) {
                    program_recorder.set_target_dimensions(
                        static_cast<uint32_t>(main_out->layer.drawableSize.width),
                        static_cast<uint32_t>(main_out->layer.drawableSize.height));
                } else {
                    program_recorder.set_target_dimensions(1920, 1080);
                }
                program_recorder.start(prod.recording_path, prod.video_bitrate_kbps, prod.use_hevc != 0);
            } else if (program_recorder.has_failed()) {
                // Could not start, or the writer died mid-recording (disk full, volume unplugged): tell core,
                // so the UI stops showing "recording".
                program_recorder.stop();
                prezent_stop_program_recording(core);
            }
            // RTMP streaming is not implemented by this renderer (see prezent_render_get_capabilities). Refuse
            // the request out loud instead of letting the UI show "streaming" while nothing is sent.
            if (prod.is_streaming_rtmp) {
                prezent_set_rtmp_stream(core, false, nullptr, 0);
                feedback->post("RTMP streaming isn't available on Mac. Nothing is being streamed.");
            }
        }
    }

    void encode_composite_pass(
        id<MTLCommandBuffer> cmd,
        id<MTLTexture> target_tex,
        const PrezentRenderSnapshot& snap,
        const PrezentScreenWarpConfig& warp,
        const MetalVideoFrame& camera_frame,
        const MetalVideoFrame& media_frame,
        bool media_is_ycocg,
        id<MTLTexture> cur_overlay_tex,
        id<MTLTexture> prev_overlay_tex,
        float alpha_t,
        const float* avsync_override = nullptr) {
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
        apply_warp_uniforms(u, warp);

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

        auto draw_video_frame = [&](const MetalVideoFrame& vf, bool is_ycocg, const float* avsync_p = nullptr) {
            if (!vf.y_or_bgra) return;
            u.tint[0] = 1.0f; u.tint[1] = 1.0f; u.tint[2] = 1.0f; u.tint[3] = 1.0f;
            u.opacity = 1.0f;
            u.color_mode = is_ycocg ? 1.0f : 0.0f;
            if (avsync_p) {
                u.avsync_params[0] = avsync_p[0];
                u.avsync_params[1] = avsync_p[1];
                u.avsync_params[2] = avsync_p[2];
                u.avsync_params[3] = avsync_p[3];
            } else {
                u.avsync_params[0] = 0.0f; u.avsync_params[1] = 0.0f;
                u.avsync_params[2] = 0.0f; u.avsync_params[3] = 0.0f;
            }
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

        // Layer 3: Zero-Copy Hardware NV12 Video / HAP BC1/BC3/YCoCg / Still Media Background / Test Pattern
        if (!snap.is_blackout && media_frame.y_or_bgra && (snap.active_layers_mask & PREZENT_LAYER_MEDIA) != 0) {
            draw_video_frame(media_frame, media_is_ycocg, avsync_override);
        }
        u.avsync_params[0] = 0.0f; u.avsync_params[1] = 0.0f;
        u.avsync_params[2] = 0.0f; u.avsync_params[3] = 0.0f;

        // Layers 4-8: Deterministic Slide, Announcements, Props, Messages & Mask (6 GPU transition modes)
        if (!snap.is_blackout) {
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
                    default: // PREZENT_TRANSITION_DISSOLVE
                        break;
                }
            }

            if (prev_overlay_tex && alpha_t < 0.999f && prev_op > 0.001f) {
                u.opacity = prev_op;
                u.slide_offset[0] = prev_dx;
                u.slide_offset[1] = prev_dy;
                [enc setRenderPipelineState:blit_pso];
                [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
                [enc setFragmentTexture:prev_overlay_tex atIndex:0];
                [enc setFragmentSamplerState:linear_sampler atIndex:0];
                [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
            if (cur_overlay_tex && cur_op > 0.001f) {
                u.opacity = cur_op;
                u.slide_offset[0] = cur_dx;
                u.slide_offset[1] = cur_dy;
                [enc setRenderPipelineState:blit_pso];
                [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
                [enc setFragmentTexture:cur_overlay_tex atIndex:0];
                [enc setFragmentSamplerState:linear_sampler atIndex:0];
                [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
            u.slide_offset[0] = 0.0f;
            u.slide_offset[1] = 0.0f;
        }

        [enc endEncoding];
    }

    // Returns false when the frame did not reach the layer and is still owed to it.
    bool render_to_layer(
        CAMetalLayer* layer,
        dispatch_semaphore_t in_flight_sem,
        LayerPacing& pacing,
        const PrezentRenderSnapshot& snap,
        const PrezentScreenWarpConfig& warp,
        const MetalVideoFrame& camera_frame,
        const MetalVideoFrame& media_frame,
        bool media_is_ycocg,
        id<MTLTexture> cur_overlay_tex,
        id<MTLTexture> prev_overlay_tex,
        float alpha_t,
        const float* avsync_override = nullptr,
        ScreenOutputTarget* delay_target = nullptr,
        bool delay_bypass = false,
        int64_t now_ns = 0) {
        if (!layer || !device || !queue || !in_flight_sem) return true;
        // Minimised / collapsed view: there is nothing to draw into (nextDrawable would fail on every frame).
        const CGSize size = layer.drawableSize;
        if (size.width < 1.0 || size.height < 1.0) return true;
        if (pacing.misses > 0 && CACurrentMediaTime() < pacing.retry_at) return false;
        // Bounded: with three frames stuck on a hung GPU this used to block the main thread forever.
        if (dispatch_semaphore_wait(in_flight_sem, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)) != 0) {
            pacing.missed();
            return false;
        }

        id<CAMetalDrawable> drawable = [layer nextDrawable];  // nil after ~1 s when none becomes available
        if (!drawable) {
            dispatch_semaphore_signal(in_flight_sem);
            pacing.missed();
            return false;
        }

        id<MTLCommandBuffer> cmd = [queue commandBuffer];
        if (!cmd) {
            dispatch_semaphore_signal(in_flight_sem);  // never leak an in-flight slot (three leaks = deadlock)
            return false;
        }
        pacing.misses = 0;
        dispatch_semaphore_t sem = in_flight_sem;
        PrezentFeedbackRef fb = feedback;
        // The handler also keeps the sampled CoreVideo frames alive until the GPU is done with them.
        id camera_backing = camera_frame.backing;
        id media_backing = media_frame.backing;
        [cmd addCompletedHandler:^(id<MTLCommandBuffer> cb) {
            (void)camera_backing;
            (void)media_backing;
            if (cb.status != MTLCommandBufferStatusError) {
                fb->gpu_erroring.store(false, std::memory_order_release);
            } else if (!fb->gpu_erroring.exchange(true, std::memory_order_acq_rel)) {
                std::fprintf(stderr, "[prezent_engine] GPU command buffer failed: %s\n",
                             cb.error ? [[cb.error description] UTF8String] : "unknown error");
                const bool removed = [cb.error.domain isEqualToString:MTLCommandBufferErrorDomain] &&
                                     cb.error.code == MTLCommandBufferErrorDeviceRemoved;
                fb->post(removed
                    ? std::string("The graphics card was disconnected. Choose another one.")
                    : "Graphics error (" + prezent_error_text(cb.error, "unknown error") + "). The output may have frozen.");
            }
            dispatch_semaphore_signal(sem);
        }];

        // Picture delay: compose into the ring, show an earlier ring frame. Same queue, so Metal's hazard tracking
        // orders this copy before any later present overwrites that slot.
        id<MTLTexture> compose_tex = drawable.texture;
        id<MTLTexture> show_tex = nil;
        if (delay_target) {
            id<MTLTexture> ring_compose = nil;
            id<MTLTexture> ring_show = nil;
            if (route_through_delay_ring(*delay_target, drawable.texture, delay_bypass, now_ns, &ring_compose, &ring_show)) {
                compose_tex = ring_compose;
                show_tex = ring_show;
            } else {
                delay_target->delay_shown_at_ns = 0;
            }
        }
        if (compose_tex) {
            encode_composite_pass(cmd, compose_tex, snap, warp, camera_frame, media_frame, media_is_ycocg, cur_overlay_tex, prev_overlay_tex, alpha_t, avsync_override);
        }
        if (show_tex) encode_texture_copy(cmd, show_tex, drawable.texture);
        [cmd presentDrawable:drawable];
        [cmd commit];
        return true;
    }

    bool any_transition_active() const {
        if (transition_active || prev_slide_tex != nil) return true;
        for (const auto& [sid, tgt] : screen_outputs) {
            if (tgt && (tgt->transition_active || tgt->prev_slide_tex != nil)) return true;
        }
        return false;
    }

    // A crossfade is completed by later presents. If the host presents once after a change and then goes
    // back to idle, the audience would be left on that first frame - blended ~0%, i.e. still the OLD
    // slide. While a transition is in progress, present on the main queue ourselves whenever nobody else did.
    void schedule_transition_pump() {
        if (!any_transition_active() || transition_pump_scheduled) return;
        transition_pump_scheduled = true;
        std::shared_ptr<std::atomic<bool>> token = alive;
        PrezentRenderer* renderer = this;
        const uint64_t frames_then = total_frames;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 60), dispatch_get_main_queue(), ^{
            if (!token->load(std::memory_order_acquire)) return;
            renderer->transition_pump_scheduled = false;
            if (!renderer->any_transition_active()) return;
            if (renderer->total_frames == frames_then) {
                prezent_render_present_frame(renderer);  // re-arms the pump while the transition lasts
            } else {
                renderer->schedule_transition_pump();    // the host is presenting: just keep watching
            }
        });
    }

    void drain_remote_media_commands() {
        if (!core) return;
        PrezentMediaCommand cmd{};
        while (prezent_poll_media_command(core, &cmd) == PREZENT_OK) {
            switch (cmd.kind) {
                case PREZENT_MEDIA_CMD_PLAY:
                    video_player.play();
                    break;
                case PREZENT_MEDIA_CMD_PAUSE:
                    video_player.pause();
                    break;
                case PREZENT_MEDIA_CMD_TOGGLE:
                    if (video_player.is_playing()) video_player.pause();
                    else video_player.play();
                    break;
                case PREZENT_MEDIA_CMD_RESTART:
                    video_player.seek(video_player.trim_in_sec);
                    video_player.play();
                    break;
                case PREZENT_MEDIA_CMD_SEEK:
                    video_player.seek(cmd.value);
                    break;
                case PREZENT_MEDIA_CMD_SET_MUTED:
                    video_player.set_user_muted(cmd.flag != 0);
                    break;
                case PREZENT_MEDIA_CMD_TOGGLE_MUTE:
                    video_player.set_user_muted(!video_player.user_muted);
                    break;
                case PREZENT_MEDIA_CMD_SET_VOLUME:
                    video_player.set_volume(static_cast<float>(cmd.value));
                    break;
                case PREZENT_MEDIA_CMD_SET_LOOP:
                    video_player.set_loop(cmd.flag != 0);
                    break;
                default:
                    break;
            }
        }
    }

    PrezentMediaTransportState build_media_transport_state() const {
        PrezentMediaTransportState st{};
        const bool has_video = !video_player.active_path.empty();
        const bool has_still = (still_bg_tex != nil);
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
            st.position_sec = video_player.position_sec;
            st.duration_sec = video_player.duration_sec;
            write_cstr(st.media_path, sizeof(st.media_path), video_player.active_path);
        }
        return st;
    }

    void publish_core_media_telemetry() {
        if (!core) return;
        const double now = CACurrentMediaTime();
        if (now - last_telemetry_publish_time < 0.20) return;
        last_telemetry_publish_time = now;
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

    bool update_screen_overlay(
        const PrezentRenderSnapshot& snap,
        uint64_t& cur_rev,
        bool& has_presented,
        bool& trans_active,
        id<MTLTexture> __strong& prev_tex,
        id<MTLTexture> __strong& cur_tex,
        std::chrono::steady_clock::time_point& trans_start,
        float& trans_dur_sec,
        float& out_alpha) {
        bool ok = true;
        if (snap.frame_revision != cur_rev) {
            id<MTLTexture> next = nil;
            ok = acquire_overlay_texture(snap, 1920, 1080, &next);
            if (!ok && !overlay_failure_noticed) {
                feedback->post("Slide text couldn't be drawn (graphics memory full?).");
            }
            overlay_failure_noticed = !ok;
            if (ok) {
                id<MTLTexture> previous = cur_tex;
                cur_tex = next;
                cur_rev = snap.frame_revision;
                if (previous == next) {
                    // Overlay pixels did not change (e.g. media-only or timer revision bump): keep existing transition state untouched.
                } else if (snap.transition_duration_ms == 0 || snap.transition_kind == PREZENT_TRANSITION_CUT || !has_presented || (previous == nil && next == nil)) {
                    prev_tex = nil;
                    trans_active = false;
                    trans_dur_sec = 0.0f;
                } else {
                    prev_tex = previous;
                    trans_active = true;
                    trans_dur_sec = static_cast<float>(snap.transition_duration_ms) / 1000.0f;
                    trans_start = std::chrono::steady_clock::now();
                }
                has_presented = true;
            }
        }

        out_alpha = 1.0f;
        if (trans_active && trans_dur_sec > 0.001f) {
            const float elapsed = std::chrono::duration<float>(
                std::chrono::steady_clock::now() - trans_start).count();
            const float lin = std::clamp(elapsed / trans_dur_sec, 0.0f, 1.0f);
            out_alpha = lin * lin * (3.0f - 2.0f * lin);
            if (lin >= 1.0f) {
                prev_tex = nil;
                trans_active = false;
                out_alpha = 1.0f;
            }
        } else {
            prev_tex = nil;
            trans_active = false;
        }
        return ok;
    }

    PrezentStatus present() {
        // Read before the snapshot: a change landing in between is at worst drawn twice, never missed.
        const uint64_t state_revision = prezent_get_state_revision(core);
        PrezentRenderSnapshot snap{};
        if (prezent_get_render_snapshot(core, &snap) != PREZENT_OK) {
            return PREZENT_ERR_INVALID_ARG;
        }

        const bool mute_video = snap.is_blackout || snap.is_logo_active ||
                                (snap.active_layers_mask & PREZENT_LAYER_MEDIA) == 0;
        sync_media(snap, mute_video);
        drain_remote_media_commands();
        sync_broadcast_and_audio(snap);
        measurement_housekeeping(snap.is_blackout);

        video_player.sync_audio_routing(core);
        video_player.apply_audio_state(mute_video);

        // 1. Decode Camera + Video ONCE per frame (shared across all simultaneous physical outputs + preview + recorder!)
        const MetalVideoFrame camera_frame = (camera_wanted && camera_capture)
            ? [camera_capture currentFrame]
            : MetalVideoFrame{};
        bool video_got_new_frame = false;
        bool video_finished_nonlooping = false;
        const double effective_hz = (video_config.target_refresh_hz > 0)
            ? static_cast<double>(video_config.target_refresh_hz)
            : display_refresh_hz;
        const MetalVideoFrame video_frame = video_player.acquire_current_frame(
            &video_got_new_frame, &video_finished_nonlooping, effective_hz);
        if (video_got_new_frame && clear_still_on_video_frame) {
            still_bg_tex = nil;
            still_bg_w = 0;
            still_bg_h = 0;
            still_bg_is_ycocg = false;
            still_bg_subsampled = false;
            clear_still_on_video_frame = false;
        }
        if (video_finished_nonlooping && core) {
            if (video_player.end_action == PREZENT_MEDIA_END_CLEAR) {
                prezent_clear_layers(core, PREZENT_LAYER_MEDIA);
            } else if (video_player.end_action == PREZENT_MEDIA_END_NEXT_SLIDE) {
                prezent_clear_layers(core, PREZENT_LAYER_MEDIA);
                prezent_next_slide(core);
            }
        }
        publish_core_media_telemetry();

        const bool use_still = (still_bg_tex != nil) &&
                               (clear_still_on_video_frame || video_player.active_path.empty());
        const MetalVideoFrame media_frame = use_still
            ? MetalVideoFrame{ still_bg_tex, nil, false }
            : video_frame;
        const bool media_is_ycocg = use_still ? still_bg_is_ycocg : false;

        // 2. Preview screen overlay update
        float preview_alpha = 1.0f;
        bool overlay_ok = update_screen_overlay(
            snap, cached_revision, has_presented_slide, transition_active,
            prev_slide_tex, cached_slide_tex, transition_start, transition_duration_sec, preview_alpha);

        // 3. Render ALL open physical display outputs FIRST (Sanctuary HDMI + Native Stage HDMI + Lobby/Livestream HDMI!)
        // Consume any completed background Stage Display rasterization into the double-buffered Metal texture ring.
        {
            uint64_t ready_hash = 0;
            uint32_t ready_w = 0, ready_h = 0;
            if (stage_worker.consume_ready(ready_hash, ready_w, ready_h, stage_upload_rgba)) {
                if (upload_stage_bitmap_to_ring(stage_upload_rgba.data(), ready_w, ready_h) != nil) {
                    stage_tex_hash = ready_hash;
                }
            }
        }
        bool outputs_ok = true;
        bool has_stage_output = false;
        const MetalVideoFrame empty_vf{};
        const int64_t present_now_ns = prezent::av::AvSyncClock::now_ns();
        prepare_delay_rings(state_revision, present_now_ns);
        const double hz_est = std::clamp(display_refresh_hz > 1.0 ? display_refresh_hz : 60.0, 24.0, 240.0);
        const int64_t vsync_lead_ns = static_cast<int64_t>(std::llround(0.5e9 / hz_est));
        const bool av_sync_on = is_av_sync_test_active();
        const prezent::av::AvSyncVisualSample av_sample = av_sync_on
            ? prezent::av::AvSyncClock::sample_visual(av_sync_epoch_ns, present_now_ns + vsync_lead_ns)
            : prezent::av::AvSyncVisualSample{};
        const float avsync_vec[4] = {
            static_cast<float>(av_sample.phase_ms),
            av_sample.flash_strength,
            av_sample.frame_idx_60,
            1.0f
        };
        // Automatic measurement: the measured screen alone shows the full-screen flash with a sharp rising edge,
        // timed exactly like the test's own flash (same target present time).
        const bool measuring = av_sync_on && measure_capture != nil && measure->collecting();
        const prezent::av::AvSyncVisualSample measure_sample = measuring
            ? prezent::av::AvSyncClock::sample_visual(av_sync_epoch_ns, present_now_ns + vsync_lead_ns, prezent::av::kMeasureFlashHoldMs)
            : prezent::av::AvSyncVisualSample{};
        const float measure_vec[4] = {
            static_cast<float>(measure_sample.phase_ms),
            measure_sample.flash_strength,
            measure_sample.frame_idx_60,
            2.0f
        };
        const auto av_vec_for = [&](const std::string& screen_id) -> const float* {
            return (measuring && screen_id == measure_screen_id) ? measure_vec : avsync_vec;
        };
        for (const std::string& sid : output_order) {
            auto it = screen_outputs.find(sid);
            if (it == screen_outputs.end() || !it->second) continue;
            ScreenOutputTarget& target = *it->second;
            if (!target.layer || !target.display_connected) continue;
            if (target.display_id != 0 && CGDisplayIsAsleep(target.display_id)) {
                outputs_ok = false;
                continue;
            }
            if (target.role == "stage") {
                has_stage_output = true;
                const ScreenPatternSetting st_pat = resolve_test_pattern_for_screen(target.screen_id);
                id<MTLTexture> st_pat_tex = nil;
                if (!snap.is_blackout && st_pat.pattern != PREZENT_TEST_PATTERN_NONE) {
                    const CGSize dsz = target.layer.drawableSize;
                    st_pat_tex = acquire_test_pattern_texture(
                        target.screen_id, st_pat,
                        static_cast<uint32_t>(std::max(1.0, dsz.width)),
                        static_cast<uint32_t>(std::max(1.0, dsz.height)));
                }
                if (st_pat_tex != nil) {
                    PrezentRenderSnapshot pat_snap{};
                    pat_snap.active_layers_mask = PREZENT_LAYER_MEDIA;
                    pat_snap.is_blackout = false;
                    const MetalVideoFrame pat_vf{st_pat_tex, nil, false, nil};
                    prezent_get_screen_warp(core, target.screen_id.c_str(), &target.warp);
                    const bool ok = render_to_layer(
                        target.layer, target.in_flight_sem, target.pacing,
                        pat_snap, target.warp, empty_vf, pat_vf, false,
                        nil, nil, 1.0f,
                        st_pat.pattern == PREZENT_TEST_PATTERN_AV_SYNC ? av_vec_for(target.screen_id) : nullptr,
                        &target, /*delay_bypass=*/false, present_now_ns);
                    outputs_ok = ok && outputs_ok;
                    continue;
                }
                PrezentStageSnapshot st_snap{};
                if (prezent_get_stage_snapshot(core, &st_snap) == PREZENT_OK) {
                    const uint64_t sh = stage_snapshot_hash(st_snap);
                    constexpr uint32_t kStageW = 1920;
                    constexpr uint32_t kStageH = 1080;
                    if (stage_active_tex != nil && stage_tex_hash == sh) {
                        target.cached_slide_tex = stage_active_tex;
                        target.cached_stage_hash = sh;
                    } else if (!target.cached_slide_tex) {
                        // First Stage Display frame: rasterize once synchronously so initial output is never blank.
                        const size_t needed = static_cast<size_t>(kStageW) * kStageH * 4;
                        if (stage_upload_rgba.size() != needed) stage_upload_rgba.resize(needed);
                        if (prezent_render_stage_display_bitmap(core, kStageW, kStageH, stage_upload_rgba.data(), stage_upload_rgba.size()) == PREZENT_OK) {
                            id<MTLTexture> tex = upload_stage_bitmap_to_ring(stage_upload_rgba.data(), kStageW, kStageH);
                            if (tex) {
                                stage_tex_hash = sh;
                                target.cached_slide_tex = tex;
                                target.cached_stage_hash = sh;
                            }
                        }
                    } else if (sh != target.cached_stage_hash) {
                        // Subsequent 1-second clock/timer/slide updates run off the GPU presentation thread.
                        stage_worker.request(core, sh, kStageW, kStageH);
                        if (stage_active_tex != nil) {
                            target.cached_slide_tex = stage_active_tex;
                            target.cached_stage_hash = stage_tex_hash;
                        }
                    }
                    PrezentRenderSnapshot stage_pass_snap{};
                    stage_pass_snap.active_layers_mask = PREZENT_LAYER_SLIDE;
                    stage_pass_snap.transparent_background = false;
                    stage_pass_snap.is_blackout = false;
                    const bool ok = render_to_layer(
                        target.layer, target.in_flight_sem, target.pacing,
                        stage_pass_snap, identity_warp(), empty_vf, empty_vf, false,
                        target.cached_slide_tex, nil, 1.0f,
                        nullptr, &target, /*delay_bypass=*/false, present_now_ns);
                    outputs_ok = ok && outputs_ok;
                }
            } else {
                PrezentRenderSnapshot scr_snap{};
                if (prezent_get_screen_render_snapshot(core, target.screen_id.c_str(), &scr_snap) != PREZENT_OK) {
                    scr_snap = snap;
                }
                prezent_get_screen_warp(core, target.screen_id.c_str(), &target.warp);
                const ScreenPatternSetting scr_pat = resolve_test_pattern_for_screen(target.screen_id);
                id<MTLTexture> scr_pat_tex = nil;
                if (!scr_snap.is_blackout && scr_pat.pattern != PREZENT_TEST_PATTERN_NONE) {
                    const CGSize dsz = target.layer.drawableSize;
                    scr_pat_tex = acquire_test_pattern_texture(
                        target.screen_id, scr_pat,
                        static_cast<uint32_t>(std::max(1.0, dsz.width)),
                        static_cast<uint32_t>(std::max(1.0, dsz.height)));
                }
                if (scr_pat_tex != nil) {
                    PrezentRenderSnapshot pat_snap{};
                    pat_snap.active_layers_mask = PREZENT_LAYER_MEDIA;
                    pat_snap.is_blackout = false;
                    const MetalVideoFrame pat_vf{scr_pat_tex, nil, false, nil};
                    const bool ok = render_to_layer(
                        target.layer, target.in_flight_sem, target.pacing,
                        pat_snap, target.warp, empty_vf, pat_vf, false,
                        nil, nil, 1.0f,
                        scr_pat.pattern == PREZENT_TEST_PATTERN_AV_SYNC ? av_vec_for(target.screen_id) : nullptr,
                        &target, /*delay_bypass=*/false, present_now_ns);
                    outputs_ok = ok && outputs_ok;
                } else {
                    float scr_alpha = 1.0f;
                    const bool scr_overlay_ok = update_screen_overlay(
                        scr_snap, target.cached_revision, target.has_presented_slide, target.transition_active,
                        target.prev_slide_tex, target.cached_slide_tex, target.transition_start, target.transition_duration_sec, scr_alpha);
                    overlay_ok = overlay_ok && scr_overlay_ok;
                    const bool ok = render_to_layer(
                        target.layer, target.in_flight_sem, target.pacing,
                        scr_snap, target.warp, camera_frame, media_frame, media_is_ycocg,
                        target.cached_slide_tex, target.prev_slide_tex, scr_alpha,
                        nullptr, &target, /*delay_bypass=*/scr_snap.is_blackout, present_now_ns);
                    outputs_ok = ok && outputs_ok;
                }
            }
        }
        if (has_stage_output || ndi_screen_id == "screen_stage") {
            last_stage_clock_sec = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
        }

        // 4. Embedded Live Monitor preview surface
        if (CAMetalLayer* prev = preview_layer) {
            if (CGDisplayIsAsleep(CGMainDisplayID())) {
                outputs_ok = false;
            } else {
                const std::string prev_sid(snap.screen_id[0] ? snap.screen_id : "screen_main");
                const ScreenPatternSetting prev_pat = resolve_test_pattern_for_screen(prev_sid);
                id<MTLTexture> prev_pat_tex = (!snap.is_blackout && prev_pat.pattern != PREZENT_TEST_PATTERN_NONE)
                    ? acquire_test_pattern_texture(prev_sid, prev_pat, 1920u, 1080u)
                    : nil;
                if (prev_pat_tex != nil) {
                    PrezentRenderSnapshot pat_snap{};
                    pat_snap.active_layers_mask = PREZENT_LAYER_MEDIA;
                    pat_snap.is_blackout = false;
                    const MetalVideoFrame pat_vf{prev_pat_tex, nil, false, nil};
                    outputs_ok = render_to_layer(
                        prev, preview_in_flight_sem, preview_pacing,
                        pat_snap, cached_warp, empty_vf, pat_vf, false,
                        nil, nil, 1.0f,
                        prev_pat.pattern == PREZENT_TEST_PATTERN_AV_SYNC ? avsync_vec : nullptr) && outputs_ok;
                } else {
                    outputs_ok = render_to_layer(
                        prev, preview_in_flight_sem, preview_pacing,
                        snap, cached_warp, camera_frame, media_frame, media_is_ycocg,
                        cached_slide_tex, prev_slide_tex, preview_alpha) && outputs_ok;
                }
            }
        }

        // 5. Zero-Copy Program Recorder offscreen pass
        id<MTLTexture> recMtlTex = nil;
        PrezentVideoFrameBacking* recTarget = queue ? program_recorder.acquire_gpu_render_target(&recMtlTex) : nil;
        if (id<MTLCommandBuffer> offCmd = recTarget ? [queue commandBuffer] : nil) {
            encode_composite_pass(offCmd, recMtlTex, snap, cached_warp, camera_frame, media_frame, media_is_ycocg,
                                  cached_slide_tex, prev_slide_tex, preview_alpha);
            ++offscreen_passes;
            program_recorder.append_when_rendered(offCmd, recTarget);
            id camera_backing = camera_frame.backing;
            id media_backing = media_frame.backing;
            [offCmd addCompletedHandler:^(__unused id<MTLCommandBuffer> cb) {
                (void)camera_backing;
                (void)media_backing;
            }];
            [offCmd commit];
        }

        // A frame an output could not take (no drawable) stays owed, so it is drawn as soon as it can.
        rendered_state_revision = (overlay_ok && outputs_ok) ? state_revision : UINT64_MAX;
        record_frame_presented();
        schedule_transition_pump();
        return PREZENT_OK;
    }
};

extern "C" {

// Returns NULL when no usable Metal device / pipeline could be created (the reason is logged to stderr).
// Nothing is left behind, so the host may simply call it again later (e.g. after a GPU or display change).
PrezentRenderer* prezent_render_create(PrezentEngine* core) try {
    if (!core) return nullptr;
    auto renderer = std::make_unique<PrezentRenderer>();
    renderer->core = core;
    if (!renderer->init_metal(-1)) {
        std::fprintf(stderr, "[prezent_engine] prezent_render_create failed: GPU renderer unavailable.\n");
        return nullptr;
    }
    return renderer.release();
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return nullptr; }

void prezent_render_destroy(PrezentRenderer* renderer) try {
    if (!renderer) return;
    // Mark dead first so any queued main-thread screen/transition blocks bail out before teardown.
    renderer->alive->store(false, std::memory_order_release);
    if (!renderer->screen_outputs.empty() || renderer->app_screen_observer) {
        auto teardown_ui = ^{
            renderer->close_all_screen_outputs();
        };
        if ([NSThread isMainThread]) {
            teardown_ui();
        } else {
            dispatch_sync(dispatch_get_main_queue(), teardown_ui);
        }
    }
    delete renderer;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return; }

const char* prezent_render_backend_name(const PrezentRenderer* renderer) try {
    if (!renderer) return "Metal + Apple Media Engine (Zero-Copy)";
    return renderer->backend_name_cache.c_str();
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return "Metal"; }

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
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return 0; }

PrezentStatus prezent_render_get_active_gpu_info(
    const PrezentRenderer* renderer,
    PrezentGpuAdapterInfo* out_info) try {
    if (!renderer || !out_info) return PREZENT_ERR_INVALID_ARG;
    *out_info = renderer->active_gpu;
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_select_gpu_adapter(
    PrezentRenderer* renderer,
    int32_t adapter_index) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    if (adapter_index < 0 || static_cast<size_t>(adapter_index) >= renderer->adapters.size()) {
        return PREZENT_ERR_INVALID_ARG;
    }
    if (renderer->init_metal(adapter_index)) return PREZENT_OK;
    renderer->feedback->post("Couldn't switch graphics card. Still using \"" + std::string(renderer->active_gpu.name) + "\".");
    return PREZENT_ERR_IO;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_attach_preview_surface(
    PrezentRenderer* renderer,
    void* native_surface_handle,
    uint32_t width,
    uint32_t height) try {
    if (!renderer || !native_surface_handle) return PREZENT_ERR_INVALID_ARG;
    CAMetalLayer* layer = (__bridge CAMetalLayer*)native_surface_handle;
    if (![layer isKindOfClass:[CAMetalLayer class]]) return PREZENT_ERR_INVALID_ARG;
    CAMetalLayer* existing = renderer->preview_layer;
    bool changed = false;
    // Only reconfigure CAMetalLayer when layer or device changes — avoids flushing drawables mid-transition!
    if (existing != layer || layer.device != renderer->device) {
        configure_metal_layer(layer, renderer->device, &renderer->video_config);
        renderer->preview_layer = layer;
        changed = true;
    }
    if (width > 0 && height > 0 && (renderer->preview_w != width || renderer->preview_h != height ||
                                    static_cast<uint32_t>(layer.drawableSize.width) != width ||
                                    static_cast<uint32_t>(layer.drawableSize.height) != height)) {
        layer.drawableSize = CGSizeMake(width, height);
        renderer->preview_w = width;
        renderer->preview_h = height;
        changed = true;
    }
    if (changed) {
        // A new or resized surface (e.g. back from a zero-sized, minimised view) is owed a frame even when
        // nothing else changed.
        renderer->preview_pacing = PrezentRenderer::LayerPacing{};
        renderer->rendered_state_revision = UINT64_MAX;
    }
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_open_audience_output(
    PrezentRenderer* renderer,
    int32_t display_index) try {
    return prezent_render_open_screen_output(renderer, "screen_main", display_index, "audience");
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_close_audience_output(PrezentRenderer* renderer) try {
    return prezent_render_close_screen_output(renderer, "screen_main");
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_set_video_config(
    PrezentRenderer* renderer,
    const PrezentVideoPlaybackConfig* config) try {
    if (!renderer || !config) return PREZENT_ERR_INVALID_ARG;
    PrezentVideoPlaybackConfig clean = *config;
    if (clean.target_refresh_hz > 0) {
        clean.target_refresh_hz = std::clamp<uint32_t>(clean.target_refresh_hz, 24, 240);
    }
    renderer->video_config = clean;
    PrezentRenderer::ScreenOutputTarget* main_out = renderer->main_output();
    renderer->display_refresh_hz = detect_macos_display_refresh_hz(main_out ? main_out->window : nil);
    if (CAMetalLayer* prev = renderer->preview_layer) {
        configure_metal_layer(prev, renderer->device, &renderer->video_config);
    }
    for (auto& [sid, target] : renderer->screen_outputs) {
        if (target && target->layer) {
            configure_metal_layer(target->layer, renderer->device, &renderer->video_config);
        }
    }
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_get_video_config(
    const PrezentRenderer* renderer,
    PrezentVideoPlaybackConfig* out_config) try {
    if (!renderer || !out_config) return PREZENT_ERR_INVALID_ARG;
    *out_config = renderer->video_config;
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_get_playback_telemetry(
    const PrezentRenderer* renderer,
    PrezentPlaybackTelemetry* out_telemetry) try {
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
    } else if (renderer->video_player.failed) {
        pix = "Video unavailable";  // corrupt / unsupported / vanished file (details on stderr)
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
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

bool prezent_render_needs_continuous_present(const PrezentRenderer* renderer) try {
    if (!renderer) return false;
    if (renderer->content_needs_present()) return true;
    if (renderer->measure_capture) return true;              // capture and analysis are driven by presents
    if (!renderer->delayed_stream_frames.empty()) return true;  // NDI / DeckLink frames waiting for their delay
    return renderer->delay_needs_present(prezent::av::AvSyncClock::now_ns());
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return false; }

PrezentStatus prezent_render_present_frame(PrezentRenderer* renderer) try {
    if (!renderer || !renderer->core) return PREZENT_ERR_INVALID_ARG;
    // One pool per frame: the caller is not guaranteed to drain one between presents.
    @autoreleasepool {
        return renderer->present();
    }
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_get_output_status(const PrezentRenderer* renderer, PrezentRenderOutputStatus* out_status) try {
    if (!renderer || !out_status) return PREZENT_ERR_INVALID_ARG;
    PrezentRenderOutputStatus st{};
    const std::vector<uint32_t> ids = PrezentRenderer::attached_display_ids([NSScreen screens]);
    st.display_count = static_cast<int32_t>(ids.size());
    if (const PrezentRenderer::ScreenOutputTarget* main_out = renderer->main_output(); main_out && main_out->window) {
        st.is_open = 1;
        st.display_connected = main_out->display_connected ? 1 : 0;
        st.is_on_primary = (st.display_connected && !ids.empty() && ids[0] == main_out->display_id) ? 1 : 0;
        st.display_id = main_out->display_id;
        write_cstr(st.display_name, sizeof(st.display_name), main_out->display_name);
    }
    *out_status = st;
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

/* ---- Tier 1.3: Multi-Output Physical & Virtual Screen API ---- */

PrezentStatus prezent_render_open_screen_output(
    PrezentRenderer* renderer,
    const char* screen_id,
    int32_t display_index,
    const char* role) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return PREZENT_ERR_INVALID_ARG;
    const std::string sid(screen_id);
    const std::string resolved_role = PrezentRenderer::infer_role(sid, role);
    return renderer->open_screen_output(sid, display_index, resolved_role);
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_close_screen_output(
    PrezentRenderer* renderer,
    const char* screen_id) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return PREZENT_ERR_INVALID_ARG;
    return renderer->close_screen_output(screen_id);
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_close_all_screen_outputs(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->close_all_screen_outputs();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

int32_t prezent_render_list_active_outputs(
    const PrezentRenderer* renderer,
    PrezentScreenOutputInfo* out_outputs,
    int32_t max_outputs) try {
    if (!renderer || !out_outputs || max_outputs <= 0) return 0;
    const std::vector<uint32_t> ids = PrezentRenderer::attached_display_ids([NSScreen screens]);
    int32_t count = 0;
    for (const std::string& sid : renderer->output_order) {
        if (count >= max_outputs) break;
        auto it = renderer->screen_outputs.find(sid);
        if (it == renderer->screen_outputs.end() || !it->second || !it->second->window) continue;
        const auto& tgt = *it->second;
        PrezentScreenOutputInfo info{};
        write_cstr(info.screen_id, sizeof(info.screen_id), tgt.screen_id);
        write_cstr(info.role, sizeof(info.role), tgt.role);
        info.display_index = tgt.display_index;
        info.display_id = tgt.display_id;
        if (tgt.layer) {
            info.width = static_cast<int32_t>(tgt.layer.drawableSize.width);
            info.height = static_cast<int32_t>(tgt.layer.drawableSize.height);
        }
        info.is_open = 1;
        info.display_connected = tgt.display_connected ? 1 : 0;
        info.is_on_primary = (tgt.display_connected && !ids.empty() && ids[0] == tgt.display_id) ? 1 : 0;
        write_cstr(info.display_name, sizeof(info.display_name), tgt.display_name);
        out_outputs[count++] = info;
    }
    return count;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return 0; }

PrezentStatus prezent_render_set_ndi_screen_id(
    PrezentRenderer* renderer,
    const char* screen_id) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return PREZENT_ERR_INVALID_ARG;
    renderer->ndi_screen_id = screen_id;
    renderer->delayed_stream_frames.clear();  // frames of the previous source must not follow the new one
    renderer->ndi_pushed_revision = 0;
    renderer->ndi_stage_hash = 0;
    renderer->rendered_state_revision = UINT64_MAX;
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_get_ndi_screen_id(
    const PrezentRenderer* renderer,
    char* out_screen_id,
    size_t cap) try {
    if (!renderer || !out_screen_id || cap == 0) return PREZENT_ERR_INVALID_ARG;
    write_cstr(out_screen_id, cap, renderer->ndi_screen_id);
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

/* ---- Tier 1.4: Media Playback Transport API ---- */

PrezentStatus prezent_render_media_play(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.play();
    renderer->last_telemetry_publish_time = 0.0;
    renderer->publish_core_media_telemetry();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_media_pause(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.pause();
    renderer->last_telemetry_publish_time = 0.0;
    renderer->publish_core_media_telemetry();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_media_seek(PrezentRenderer* renderer, double seconds) try {
    if (!renderer || !std::isfinite(seconds)) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.seek(seconds);
    renderer->rendered_state_revision = UINT64_MAX;
    renderer->last_telemetry_publish_time = 0.0;
    renderer->publish_core_media_telemetry();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_media_set_volume(PrezentRenderer* renderer, float volume_0_to_1) try {
    if (!renderer || !std::isfinite(volume_0_to_1)) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_volume(volume_0_to_1);
    renderer->last_telemetry_publish_time = 0.0;
    renderer->publish_core_media_telemetry();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_media_set_muted(PrezentRenderer* renderer, bool muted) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_user_muted(muted);
    renderer->last_telemetry_publish_time = 0.0;
    renderer->publish_core_media_telemetry();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_media_set_loop(PrezentRenderer* renderer, bool loop_enabled) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_loop(loop_enabled);
    renderer->last_telemetry_publish_time = 0.0;
    renderer->publish_core_media_telemetry();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_media_set_trim(PrezentRenderer* renderer, double in_sec, double out_sec) try {
    if (!renderer || !std::isfinite(in_sec) || !std::isfinite(out_sec)) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_trim(in_sec, out_sec);
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_media_set_end_action(PrezentRenderer* renderer, uint8_t end_action) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->video_player.set_end_action(end_action);
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_get_media_transport_state(
    const PrezentRenderer* renderer,
    PrezentMediaTransportState* out_state) try {
    if (!renderer || !out_state) return PREZENT_ERR_INVALID_ARG;
    *out_state = renderer->build_media_transport_state();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

// No PREZENT_RENDER_CAP_RTMP_STREAM: nothing in this renderer encodes for or connects to an RTMP server
// (a core request to stream is refused with a notice in sync_broadcast_and_audio).
uint32_t prezent_render_get_capabilities(const PrezentRenderer* renderer) try {
    if (!renderer) return 0;
    return PREZENT_RENDER_CAP_AUDIO_PLAYBACK | PREZENT_RENDER_CAP_PROGRAM_RECORDING | PREZENT_RENDER_CAP_LIVE_CAMERA;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return 0; }

uint32_t prezent_render_get_last_notice(const PrezentRenderer* renderer, char* out_message, size_t message_cap) try {
    if (out_message && message_cap > 0) out_message[0] = '\0';
    if (!renderer) return 0;
    PrezentOperatorFeedback& fb = *renderer->feedback;
    std::lock_guard<std::mutex> lock(fb.mutex);
    write_cstr(out_message, message_cap, fb.notice_text);
    return fb.notice_serial;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return 0; }

PrezentStatus prezent_render_get_recording_path(const PrezentRenderer* renderer, char* out_path, size_t path_cap) try {
    if (!renderer || !out_path || path_cap == 0) return PREZENT_ERR_INVALID_ARG;
    PrezentOperatorFeedback& fb = *renderer->feedback;
    std::lock_guard<std::mutex> lock(fb.mutex);
    write_cstr(out_path, path_cap, fb.recording_path);
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

int32_t prezent_render_list_displays(const PrezentRenderer* renderer, PrezentRenderDisplayInfo* out_displays, int32_t max_displays) try {
    if (!renderer || !out_displays || max_displays <= 0) return 0;
    @autoreleasepool {
        // Same list, same order as open_audience_output's display_index.
        NSArray<NSScreen*>* screens = [NSScreen screens];
        const std::vector<uint32_t> ids = PrezentRenderer::attached_display_ids(screens);
        const int32_t n = static_cast<int32_t>(std::min<size_t>({ids.size(), static_cast<size_t>(screens.count), static_cast<size_t>(max_displays)}));
        for (int32_t i = 0; i < n; ++i) {
            NSScreen* screen = screens[static_cast<NSUInteger>(i)];
            PrezentRenderDisplayInfo info{};
            info.display_id = ids[static_cast<size_t>(i)];
            const CGFloat scale = screen.backingScaleFactor > 0 ? screen.backingScaleFactor : 1.0;
            info.width = static_cast<int32_t>(screen.frame.size.width * scale);
            info.height = static_cast<int32_t>(screen.frame.size.height * scale);
            info.is_primary = i == 0 ? 1 : 0;
            write_cstr(info.name, sizeof(info.name), screen.localizedName ? std::string([screen.localizedName UTF8String]) : std::string());
            out_displays[i] = info;
        }
        return n;
    }
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return 0; }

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
    bool blackout = false;
    if (renderer->core) {
        PrezentRenderSnapshot snap{};
        if (prezent_get_render_snapshot(renderer->core, &snap) == PREZENT_OK) {
            blackout = snap.is_blackout;
        }
    }
    renderer->update_av_sync_epoch_and_audio(blackout);
    renderer->measurement_housekeeping(blackout);  // a measurement whose test was switched off fails now
    renderer->rendered_state_revision = UINT64_MAX;
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

int32_t prezent_render_get_test_pattern(
    const PrezentRenderer* renderer,
    const char* screen_id) try {
    if (!renderer) return PREZENT_TEST_PATTERN_NONE;
    if (!screen_id || screen_id[0] == '\0') {
        return renderer->global_test_pattern.pattern;
    }
    return renderer->resolve_test_pattern_for_screen(std::string(screen_id)).pattern;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_TEST_PATTERN_NONE; }

PrezentStatus prezent_render_get_av_sync_status(
    const PrezentRenderer* renderer,
    PrezentAvSyncStatus* out_status) try {
    if (!renderer || !out_status) return PREZENT_ERR_INVALID_ARG;
    PrezentAvSyncStatus st{};
    const bool active = renderer->is_av_sync_test_active();
    st.active = active ? 1u : 0u;
    st.delay_ms = renderer->core ? prezent_get_audio_output_delay_ms(renderer->core) : 0;
    st.audio_latency_ms = renderer->worship_pad_audio.measured_output_latency_ms();
    if (active && renderer->av_sync_epoch_ns > 0) {
        const auto sample = prezent::av::AvSyncClock::sample_visual(
            renderer->av_sync_epoch_ns, prezent::av::AvSyncClock::now_ns());
        st.phase_ms = sample.phase_ms;
        st.flash_active = (sample.flash_strength > 0.5f) ? 1u : 0u;
        st.beat_count = sample.beat_count;
    }
    *out_status = st;
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

// ---- Per-screen picture delay + automatic A/V sync measurement ----

int32_t prezent_render_get_effective_video_delay_ms(const PrezentRenderer* renderer, const char* screen_id) try {
    if (!renderer || !screen_id || screen_id[0] == '\0') return 0;
    std::lock_guard<std::mutex> lock(renderer->delay_pub_mutex);
    const auto it = renderer->delay_published.find(screen_id);
    return it == renderer->delay_published.end() ? 0 : it->second;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return 0; }

// Enumeration only: no device is opened, so no permission prompt.
int32_t prezent_render_list_capture_devices(PrezentCaptureDeviceInfo* out_devices, int32_t capacity) try {
    @autoreleasepool {
        NSMutableArray<AVCaptureDeviceType>* video_types = [NSMutableArray arrayWithObject:AVCaptureDeviceTypeBuiltInWideAngleCamera];
        NSArray<AVCaptureDeviceType>* audio_types = nil;
        if (@available(macOS 14.0, *)) {
            // Continuity Camera is only reported as its own type when the app opts in (Info.plist
            // NSCameraUseContinuityCameraDeviceType); otherwise it appears as a wide-angle camera.
            [video_types addObject:AVCaptureDeviceTypeExternal];
            [video_types addObject:AVCaptureDeviceTypeContinuityCamera];
            audio_types = @[AVCaptureDeviceTypeMicrophone];
        } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            [video_types addObject:AVCaptureDeviceTypeExternalUnknown];
            audio_types = @[AVCaptureDeviceTypeBuiltInMicrophone];
#pragma clang diagnostic pop
        }
        NSArray<AVCaptureDevice*>* cams = [AVCaptureDeviceDiscoverySession
            discoverySessionWithDeviceTypes:video_types mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionUnspecified].devices;
        NSArray<AVCaptureDevice*>* mics = [AVCaptureDeviceDiscoverySession
            discoverySessionWithDeviceTypes:audio_types mediaType:AVMediaTypeAudio position:AVCaptureDevicePositionUnspecified].devices;
        int32_t total = 0;
        const auto add = [&](AVCaptureDevice* dev, bool is_video) {
            if (out_devices && total < capacity) {
                PrezentCaptureDeviceInfo info{};
                write_cstr(info.unique_id, sizeof(info.unique_id), dev.uniqueID ? std::string([dev.uniqueID UTF8String] ?: "") : std::string());
                write_cstr(info.name, sizeof(info.name), dev.localizedName ? std::string([dev.localizedName UTF8String] ?: "") : std::string());
                info.is_video = is_video ? 1u : 0u;
                out_devices[total] = info;
            }
            ++total;
        };
        for (AVCaptureDevice* d in cams) add(d, true);
        for (AVCaptureDevice* d in mics) add(d, false);
        return total;
    }
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return 0; }

PrezentStatus prezent_render_start_av_sync_measurement(
    PrezentRenderer* renderer, const char* screen_id, const char* camera_unique_id,
    const char* microphone_unique_id, int32_t beats) try {
    if (!renderer || !screen_id || !camera_unique_id || !microphone_unique_id) return PREZENT_ERR_INVALID_ARG;
    if (screen_id[0] == '\0') return PREZENT_ERR_NOT_FOUND;
    @autoreleasepool {
        return renderer->start_measurement(screen_id, camera_unique_id, microphone_unique_id, beats);
    }
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_cancel_av_sync_measurement(PrezentRenderer* renderer) try {
    if (!renderer) return PREZENT_ERR_INVALID_ARG;
    renderer->cancel_measurement();
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

PrezentStatus prezent_render_get_av_sync_measurement(
    const PrezentRenderer* renderer, PrezentAvSyncMeasurement* out_measurement) try {
    if (!renderer || !out_measurement) return PREZENT_ERR_INVALID_ARG;
    *out_measurement = renderer->measure->snapshot(prezent::av::AvSyncClock::now_ns());
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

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
    if (!prezent::calibration::generate_test_pattern_rgba(pattern, width, height, label, rgba, 0, true)) {
        return PREZENT_ERR_INVALID_ARG;
    }
    if (!prezent::calibration::write_rgba_png(std::string(out_png_path), width, height, rgba.data())) {
        return PREZENT_ERR_IO;
    }
    return PREZENT_OK;
} catch (...) { std::fprintf(stderr, "[prezent-engine] %s: caught exception\n", __func__); return PREZENT_ERR_INTERNAL; }

#ifdef PREZENT_ENABLE_TEST_HOOKS
// ---- Test-only entry points: declared by engine/tests, deliberately absent from prezent_render_c.h ----

// target_id == 0: where a new output would open for `requested_index`; otherwise where an open output
// targeting `target_id` belongs now. Returns an index into `ids`, or -1.
PREZENT_ENGINE_API int32_t prezent_render_testing_resolve_display(
    const uint32_t* ids, int32_t count, int32_t requested_index,
    uint32_t target_id, const uint32_t* companions, int32_t companion_count) try {
    const std::vector<uint32_t> list(ids, ids + std::max(0, count));
    if (target_id == 0) return pick_audience_display(list, requested_index);
    return resolve_audience_display(list, target_id, std::vector<uint32_t>(companions, companions + std::max(0, companion_count)));
} catch (...) { return -1; }

// site 0: the next `count` Metal (re)initialisations fail midway; site 1: the next `count` slide overlay
// texture allocations fail; site 2: media loads hang while `count` > 0.
PREZENT_ENGINE_API void prezent_render_testing_inject_failure(int32_t site, int32_t count) {
    if (site >= 0 && site < kFaultSiteCount) g_injected_faults[site].store(count, std::memory_order_release);
}

// Off-screen (recorder) composites encoded so far: must stand still when nothing is being recorded.
PREZENT_ENGINE_API uint64_t prezent_render_testing_offscreen_passes(const PrezentRenderer* renderer) {
    return renderer ? renderer->offscreen_passes : 0;
}

// A window-less output for `screen_id`: an off-screen CAMetalLayer of width x height on a display refreshing at
// `refresh_hz`, so the per-screen output paths (picture delay) run headless. Close it with
// prezent_render_close_screen_output.
PREZENT_ENGINE_API PrezentStatus prezent_render_testing_attach_offscreen_output(
    PrezentRenderer* renderer, const char* screen_id, uint32_t width, uint32_t height, double refresh_hz) try {
    if (!renderer || !screen_id || screen_id[0] == '\0' || width == 0 || height == 0) return PREZENT_ERR_INVALID_ARG;
    const std::string sid(screen_id);
    auto& slot = renderer->screen_outputs[sid];
    if (!slot) {
        slot = std::make_unique<PrezentRenderer::ScreenOutputTarget>();
        slot->screen_id = sid;
        slot->in_flight_sem = dispatch_semaphore_create(3);
        renderer->output_order.push_back(sid);
    }
    slot->role = PrezentRenderer::infer_role(sid, nullptr);
    CAMetalLayer* layer = [CAMetalLayer layer];
    configure_metal_layer(layer, renderer->device, &renderer->video_config);
    layer.drawableSize = CGSizeMake(width, height);
    slot->layer = layer;
    slot->display_connected = true;
    slot->display_id = 0;
    slot->refresh_hz = refresh_hz;
    renderer->delay_settings_revision = UINT64_MAX;
    renderer->rendered_state_revision = UINT64_MAX;
    return PREZENT_OK;
} catch (...) { return PREZENT_ERR_INTERNAL; }

// Picture-delay ring of an output: its slot count, and how old (ms) the frame shown by the last present was when
// it was presented (-1: the last present did not go through the ring).
PREZENT_ENGINE_API int32_t prezent_render_testing_video_delay_slots(const PrezentRenderer* renderer, const char* screen_id) {
    if (!renderer || !screen_id) return -1;
    auto it = renderer->screen_outputs.find(screen_id);
    return (it == renderer->screen_outputs.end() || !it->second) ? -1 : static_cast<int32_t>(it->second->delay_ring.size());
}

PREZENT_ENGINE_API double prezent_render_testing_video_delay_shown_age_ms(const PrezentRenderer* renderer, const char* screen_id) {
    if (!renderer || !screen_id) return -1.0;
    auto it = renderer->screen_outputs.find(screen_id);
    if (it == renderer->screen_outputs.end() || !it->second || it->second->delay_shown_at_ns == 0) return -1.0;
    const auto& t = *it->second;
    return static_cast<double>(t.delay_shown_at_ns - t.delay_shown_stamp_ns) * 1e-6;
}

// Runs the main run loop (main-queue blocks, notifications) for `seconds`; the C++ tests have no run loop.
PREZENT_ENGINE_API void prezent_render_testing_run_main_loop(double seconds) {
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, false);
}
#endif // PREZENT_ENABLE_TEST_HOOKS

} // extern "C"
