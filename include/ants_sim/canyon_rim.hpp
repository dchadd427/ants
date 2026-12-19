#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "ants_sim/moving_platform.hpp"

// Visual samples only. Collision, picking and falls keep MovingPlatform::bank.
namespace ants::sim::canyon_rim {

constexpr int kSteps = 16;
constexpr int kSegments = 36 * kSteps;
constexpr float kWidth = 44.0f;

inline float lattice(int ix, int iz, int seed) noexcept {
    // Seeds 0 and 1 match the two components of grain() in the mask bake.
    uint32_t h = static_cast<uint32_t>(ix) * (seed == 1 ? 668265263u : 374761393u) +
                 static_cast<uint32_t>(iz) * (seed == 1 ? 3266489917u : 2246822519u);
    if (seed > 1) h += static_cast<uint32_t>(seed) * 2654435761u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return static_cast<float>(h >> 8u) / 16777216.0f;
}

inline float value_noise(float x, float z, int seed) noexcept {
    const float fx = std::floor(x);
    const float fz = std::floor(z);
    const int ix = static_cast<int>(fx);
    const int iz = static_cast<int>(fz);
    float tx = x - fx;
    float tz = z - fz;
    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = lattice(ix, iz, seed);
    const float b = lattice(ix + 1, iz, seed);
    const float c = lattice(ix, iz + 1, seed);
    const float d = lattice(ix + 1, iz + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * tz;
}

// Interpolate across the nearest row boundary and keep every tile centre and the full width of each berth intact.
inline float extent(int sample, int side) noexcept {
    const float z = static_cast<float>(sample) / static_cast<float>(kSteps);
    const int boundary = static_cast<int>(z + 0.5f);
    const float a = static_cast<float>(MovingPlatform::bank(std::max(0, boundary - 1)));
    const float b = static_cast<float>(MovingPlatform::bank(std::min(35, boundary)));
    float start = static_cast<float>(boundary) - 0.5f;
    float span = 1.0f;
    float fade = 1.0f;
    for (std::size_t lane = 0; lane < 3u; ++lane) {
        const int row = MovingPlatform::at(lane, 0).row;
        const int end = row + MovingPlatform::depth;
        const float distance = std::max(static_cast<float>(row) - z, z - static_cast<float>(end));
        if (distance <= 0.0f) return static_cast<float>(MovingPlatform::west);
        fade = std::min(fade, distance * 2.0f);
        if (boundary == end) {
            start = static_cast<float>(end);
            span = 0.5f;
        }
    }
    const float t = std::clamp((z - start) / span, 0.0f, 1.0f);
    // Through successive steps keep a common tangent instead of pausing
    // on each row. Local extrema still turn with a horizontal tangent.
    const float before = static_cast<float>(MovingPlatform::bank(std::max(0, boundary - 2)));
    const float after = static_cast<float>(MovingPlatform::bank(std::min(35, boundary + 1)));
    const float m0 = (a - before) * (b - a) > 0.0f ? 0.5f * (b - before) : 0.0f;
    const float m1 = (b - a) * (after - b) > 0.0f ? 0.5f * (after - a) : 0.0f;
    const float edge = a + (b - a) * t * t * (3.0f - 2.0f * t) +
                       span * t * (1.0f - t) * ((1.0f - t) * m0 - t * m1);
    const float chips = (value_noise(edge, z * 1.6f, 11 + side) - 0.5f) * 0.24f +
                        (value_noise(edge, z * 5.3f, 23 + side) - 0.5f) * 0.09f;
    return edge + fade * chips;
}

} // namespace ants::sim::canyon_rim
