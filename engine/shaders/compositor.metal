// Prezent Compositor Shader Specification — Metal Shading Language (macOS)
// Kept in strict visual parity with engine/shaders/compositor.hlsl (Windows Direct3D 11).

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
};

vertex QuadVertexOut prezent_fullscreen_vs(uint vid [[vertex_id]]) {
    const float2 pos[4] = {
        float2(-1.0, -1.0),
        float2( 1.0, -1.0),
        float2(-1.0,  1.0),
        float2( 1.0,  1.0)
    };
    const float2 uv[4] = {
        float2(0.0, 1.0),
        float2(1.0, 1.0),
        float2(0.0, 0.0),
        float2(1.0, 0.0)
    };
    QuadVertexOut out;
    out.position = float4(pos[vid], 0.0, 1.0);
    out.uv = uv[vid];
    return out;
}

fragment float4 prezent_backdrop_fs(
    QuadVertexOut in [[stage_in]],
    constant LayerUniforms& u [[buffer(0)]]) {
    if (u.is_blackout > 0.5) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    // Subtle luminous booth gradient (deep obsidian + restrained cyan/coral ambient bloom)
    float2 p = in.uv;
    float3 base = u.tint.rgb;
    float cyan_bloom = exp(-distance(p, float2(0.32, 0.42)) * 3.1) * 0.14;
    float coral_bloom = exp(-distance(p, float2(0.72, 0.64)) * 3.5) * 0.10;
    float3 col = base
        + float3(0.133, 0.827, 0.933) * cyan_bloom
        + float3(0.984, 0.573, 0.235) * coral_bloom;
    return float4(col, 1.0);
}

fragment float4 prezent_layer_blit_fs(
    QuadVertexOut in [[stage_in]],
    texture2d<float> layerTex [[texture(0)]],
    sampler linearSamp [[sampler(0)]],
    constant LayerUniforms& u [[buffer(0)]]) {
    float4 c = layerTex.sample(linearSamp, in.uv);
    return float4(c.rgb * u.tint.rgb, c.a * u.opacity);
}
