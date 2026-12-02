// Prezent Compositor Shader Specification — HLSL (Windows Direct3D 11 — NVIDIA, AMD, Intel)
// Strict visual & mathematical parity with engine/shaders/compositor.metal (macOS Metal).
// Supports: 4-corner keystone warp, LED wall pixel crop, perceptual gamma 4-edge blend,
// premultiplied alpha crossfade, HAP BC1/BC3/YCoCg, and zero-copy DXVA NV12 BT.709 video!

cbuffer LayerUniforms : register(b0) {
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
        // Scaled YCoCg (HAP Q) -> RGB on GPU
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

// Zero-copy DXVA2/D3D11 NV12 Hardware Video Decoder (NVIDIA NVDEC / AMD VCN / Intel Quick Sync)
// Video-range BT.709 Y (R8_UNORM) + interleaved UV (R8G8_UNORM) -> RGB directly in fragment shader!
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
