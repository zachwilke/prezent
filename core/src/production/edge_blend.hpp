#pragma once

#include "prezent/prezent_c.h"

namespace prezent::production {

// Evaluates perceptual gamma-corrected 4-edge multi-projector blend attenuation in [0.0, 1.0].
float compute_edge_blend_alpha(float u, float v, const PrezentScreenWarpConfig& cfg);

// Maps normalized quad coordinates (u, v) in [0,1]^2 through 4-corner warp & LED crop slice.
void map_corner_pin_position(float u, float v, const PrezentScreenWarpConfig& cfg, float& out_x, float& out_y);

void map_led_crop_uv(float u, float v, const PrezentScreenWarpConfig& cfg, float& out_u, float& out_v);

} // namespace prezent::production
