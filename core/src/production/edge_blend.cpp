#include "production/edge_blend.hpp"

#include <algorithm>
#include <cmath>

namespace prezent::production {

namespace {

float smooth_edge_ramp(float dist, float width, float gamma) {
    if (width <= 0.0001f || dist >= width) return 1.0f;
    const float t = std::clamp(dist / width, 0.0f, 1.0f);
    // Raised cosine S-curve (0 -> 1) followed by inverse-gamma perceptual projector linearization
    const float s = 0.5f - 0.5f * std::cos(t * 3.14159265f);
    const float g = std::clamp(gamma, 0.5f, 4.0f);
    return std::pow(std::max(0.0f, s), 1.0f / g);
}

} // namespace

float compute_edge_blend_alpha(float u, float v, const PrezentScreenWarpConfig& cfg) {
    const float cu = std::clamp(u, 0.0f, 1.0f);
    const float cv = std::clamp(v, 0.0f, 1.0f);
    const float gamma = cfg.blend_gamma > 0.1f ? cfg.blend_gamma : 2.2f;

    float alpha = 1.0f;
    alpha *= smooth_edge_ramp(cu, cfg.blend_left, gamma);
    alpha *= smooth_edge_ramp(1.0f - cu, cfg.blend_right, gamma);
    alpha *= smooth_edge_ramp(cv, cfg.blend_top, gamma);
    alpha *= smooth_edge_ramp(1.0f - cv, cfg.blend_bottom, gamma);
    return std::clamp(alpha, 0.0f, 1.0f);
}

void map_corner_pin_position(float u, float v, const PrezentScreenWarpConfig& cfg, float& out_x, float& out_y) {
    const float cu = std::clamp(u, 0.0f, 1.0f);
    const float cv = std::clamp(v, 0.0f, 1.0f);
    // Bilinear interpolation across 4 user corner pins (top-left, top-right, bottom-right, bottom-left)
    const float top_x = cfg.tl_x + (cfg.tr_x - cfg.tl_x) * cu;
    const float top_y = cfg.tl_y + (cfg.tr_y - cfg.tl_y) * cu;
    const float bot_x = cfg.bl_x + (cfg.br_x - cfg.bl_x) * cu;
    const float bot_y = cfg.bl_y + (cfg.br_y - cfg.bl_y) * cu;
    out_x = top_x + (bot_x - top_x) * cv;
    out_y = top_y + (bot_y - top_y) * cv;
}

void map_led_crop_uv(float u, float v, const PrezentScreenWarpConfig& cfg, float& out_u, float& out_v) {
    const float w = cfg.led_crop_w > 0.01f ? cfg.led_crop_w : 1.0f;
    const float h = cfg.led_crop_h > 0.01f ? cfg.led_crop_h : 1.0f;
    out_u = std::clamp(cfg.led_crop_x + u * w, 0.0f, 1.0f);
    out_v = std::clamp(cfg.led_crop_y + v * h, 0.0f, 1.0f);
}

} // namespace prezent::production
