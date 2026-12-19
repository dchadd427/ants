#pragma once

// VOLCANO.LVL (#418): the rounded, organic terrace rim. The simulation's rim is a per-row staircase
// (MovingPlatform::bank); the renderer draws the 0.5 iso-line of a smoothed rim field instead, so the
// terrace edge, the cliff walls and the debris all follow one curve with no square steps. The terrain shader
// computes the same field from the bilinear elevation texture (see shaders_3d_world.inc, u_hasSimElev == 3).

#include "ants_sim/moving_platform.hpp"

#include <algorithm>
#include <cmath>

namespace ants::app::render3d {

// 1 on a terrace cell, 0 over the caldera.
inline float volcano_rim_cell(int x, int z) noexcept {
    x = std::clamp(x, 0, 43);
    z = std::clamp(z, 0, 35);
    const int edge = ants::sim::MovingPlatform::bank(z);
    return (x < edge || x >= 44 - edge) ? 1.0f : 0.0f;
}

// Bilinear between cell centres (what GL_LINEAR returns), averaged over four taps that round the corners.
inline float volcano_rim_bilinear(float x, float z) noexcept {
    const float fx = x - 0.5f, fz = z - 0.5f;
    const float x0f = std::floor(fx), z0f = std::floor(fz);
    const int x0 = static_cast<int>(x0f), z0 = static_cast<int>(z0f);
    const float tx = fx - x0f, tz = fz - z0f;
    const float a = volcano_rim_cell(x0, z0) * (1.0f - tx) + volcano_rim_cell(x0 + 1, z0) * tx;
    const float b = volcano_rim_cell(x0, z0 + 1) * (1.0f - tx) + volcano_rim_cell(x0 + 1, z0 + 1) * tx;
    return a * (1.0f - tz) + b * tz;
}

inline constexpr float kVolcanoRimRound = 0.42f;

inline float volcano_rim_field(float x, float z) noexcept {
    constexpr float r = kVolcanoRimRound;
    return 0.25f * (volcano_rim_bilinear(x - r, z - r) + volcano_rim_bilinear(x + r, z - r) +
                    volcano_rim_bilinear(x - r, z + r) + volcano_rim_bilinear(x + r, z + r));
}

// X of the west rim edge at depth z (the east edge mirrors it: 44 - x).
inline float volcano_rim_x(float z) noexcept {
    float lo = 8.0f, hi = 22.0f;   // field(lo) = 1, field(hi) = 0
    for (int i = 0; i < 28; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (volcano_rim_field(mid, z) >= 0.5f) lo = mid; else hi = mid;
    }
    return 0.5f * (lo + hi);
}

}  // namespace ants::app::render3d
