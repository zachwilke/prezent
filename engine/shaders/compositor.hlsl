// Prezent Compositor Shader Specification — HLSL (Windows Direct3D 11)
// Kept in strict visual parity with engine/shaders/compositor.metal (macOS Metal).

cbuffer LayerUniforms : register(b0) {
    float4 tint;
    float opacity;
    float time_sec;
    float is_blackout;
    float pad;
};

struct QuadVertexOut {
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
};

QuadVertexOut prezent_fullscreen_vs(uint vid : SV_VertexID) {
    static const float2 pos[4] = {
        float2(-1.0, -1.0),
        float2( 1.0, -1.0),
        float2(-1.0,  1.0),
        float2( 1.0,  1.0)
    };
    static const float2 uv[4] = {
        float2(0.0, 1.0),
        float2(1.0, 1.0),
        float2(0.0, 0.0),
        float2(1.0, 0.0)
    };
    QuadVertexOut o;
    o.position = float4(pos[vid], 0.0, 1.0);
    o.uv = uv[vid];
    return o;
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
    return float4(col, 1.0);
}

Texture2D layerTex : register(t0);
SamplerState linearSamp : register(s0);

float4 prezent_layer_blit_fs(QuadVertexOut i) : SV_Target {
    float4 c = layerTex.Sample(linearSamp, i.uv);
    return float4(c.rgb * tint.rgb, c.a * opacity);
}
