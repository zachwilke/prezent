#include "production/edge_blend.hpp"

#include <algorithm>
#include <cmath>

namespace prezent::production {

namespace {

// The warp config is operator / database supplied and reaches the output path unvalidated.
// std::clamp passes NaN straight through, so every input is made finite before any math:
// one NaN blend width used to turn the whole frame black (alpha 0).
float finite_or(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

// Normalized coordinate in [0, 1]; NaN maps to 0.
float unit(float v) {
    return std::isnan(v) ? 0.0f : std::clamp(v, 0.0f, 1.0f);
}

// Corner pins are normalized; anything far outside the unit square is corrupt data.
float pin(float v, float identity) {
    return std::clamp(finite_or(v, identity), -4.0f, 5.0f);
}

// A blend zone is a fraction of the screen: NaN / inf / negative mean "no blend".
float blend_width(float w) {
    return (std::isfinite(w) && w > 0.0f) ? std::min(w, 1.0f) : 0.0f;
}

float blend_gamma(float g) {
    return g > 0.1f ? std::clamp(g, 0.5f, 4.0f) : 2.2f;  // NaN compares false -> 2.2
}

// LED crop size as a fraction of the frame. NaN compares false -> full size; an infinite size
// would make 0 * inf = NaN in the mapping.
float crop_size(float s) {
    return s > 0.01f ? std::min(s, 1.0f) : 1.0f;
}

float smooth_edge_ramp(float dist, float width, float gamma) {
    width = blend_width(width);
    if (width <= 0.0001f || dist >= width) return 1.0f;
    const float t = std::clamp(dist / width, 0.0f, 1.0f);
    // Raised cosine S-curve (0 -> 1) followed by inverse-gamma perceptual projector linearization
    const float s = 0.5f - 0.5f * std::cos(t * 3.14159265f);
    return std::pow(std::max(0.0f, s), 1.0f / blend_gamma(gamma));
}

} // namespace

void sanitize_warp_config(PrezentScreenWarpConfig& cfg) {
    cfg.screen_id[sizeof(cfg.screen_id) - 1] = '\0';
    cfg.tl_x = pin(cfg.tl_x, 0.0f); cfg.tl_y = pin(cfg.tl_y, 0.0f);
    cfg.tr_x = pin(cfg.tr_x, 1.0f); cfg.tr_y = pin(cfg.tr_y, 0.0f);
    cfg.br_x = pin(cfg.br_x, 1.0f); cfg.br_y = pin(cfg.br_y, 1.0f);
    cfg.bl_x = pin(cfg.bl_x, 0.0f); cfg.bl_y = pin(cfg.bl_y, 1.0f);
    cfg.blend_left = blend_width(cfg.blend_left);
    cfg.blend_right = blend_width(cfg.blend_right);
    cfg.blend_top = blend_width(cfg.blend_top);
    cfg.blend_bottom = blend_width(cfg.blend_bottom);
    cfg.blend_gamma = blend_gamma(cfg.blend_gamma);
    cfg.black_level_lift = unit(cfg.black_level_lift);
    cfg.led_crop_x = unit(cfg.led_crop_x);
    cfg.led_crop_y = unit(cfg.led_crop_y);
    cfg.led_crop_w = crop_size(cfg.led_crop_w);
    cfg.led_crop_h = crop_size(cfg.led_crop_h);
}

float compute_edge_blend_alpha(float u, float v, const PrezentScreenWarpConfig& cfg) {
    const float cu = unit(u);
    const float cv = unit(v);

    float alpha = 1.0f;
    alpha *= smooth_edge_ramp(cu, cfg.blend_left, cfg.blend_gamma);
    alpha *= smooth_edge_ramp(1.0f - cu, cfg.blend_right, cfg.blend_gamma);
    alpha *= smooth_edge_ramp(cv, cfg.blend_top, cfg.blend_gamma);
    alpha *= smooth_edge_ramp(1.0f - cv, cfg.blend_bottom, cfg.blend_gamma);
    return std::clamp(alpha, 0.0f, 1.0f);
}

void map_corner_pin_position(float u, float v, const PrezentScreenWarpConfig& cfg, float& out_x, float& out_y) {
    const float cu = unit(u);
    const float cv = unit(v);
    const float tl_x = pin(cfg.tl_x, 0.0f), tl_y = pin(cfg.tl_y, 0.0f);
    const float tr_x = pin(cfg.tr_x, 1.0f), tr_y = pin(cfg.tr_y, 0.0f);
    const float br_x = pin(cfg.br_x, 1.0f), br_y = pin(cfg.br_y, 1.0f);
    const float bl_x = pin(cfg.bl_x, 0.0f), bl_y = pin(cfg.bl_y, 1.0f);
    // Bilinear interpolation across 4 user corner pins (top-left, top-right, bottom-right, bottom-left)
    const float top_x = tl_x + (tr_x - tl_x) * cu;
    const float top_y = tl_y + (tr_y - tl_y) * cu;
    const float bot_x = bl_x + (br_x - bl_x) * cu;
    const float bot_y = bl_y + (br_y - bl_y) * cu;
    out_x = top_x + (bot_x - top_x) * cv;
    out_y = top_y + (bot_y - top_y) * cv;
}

void map_led_crop_uv(float u, float v, const PrezentScreenWarpConfig& cfg, float& out_u, float& out_v) {
    out_u = std::clamp(finite_or(cfg.led_crop_x, 0.0f) + finite_or(u, 0.0f) * crop_size(cfg.led_crop_w), 0.0f, 1.0f);
    out_v = std::clamp(finite_or(cfg.led_crop_y, 0.0f) + finite_or(v, 0.0f) * crop_size(cfg.led_crop_h), 0.0f, 1.0f);
}

} // namespace prezent::production
