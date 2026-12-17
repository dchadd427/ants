#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ants::app::render3d::ant_blink {

/// Stateless, per-ant human-like blink scheduler for the GPU eyelid overlay.
///
/// Each ant owns a private phase and a private pseudo-random sequence (seeded by its entity id), so ants never blink
/// mechanically or in unison. The timeline is cut into 5.4 s slots holding one blink whose start is jittered by up to
/// 2.8 s, which makes consecutive blinks 2.6 s .. 8.2 s apart. About 15% of blinks are followed by a quick double blink
/// 0.26 s later.
inline constexpr float kBlinkSec = 0.24f;
inline constexpr float kDoubleBlinkGapSec = 0.26f;
inline constexpr float kDoubleBlinkChance = 0.15f;
inline constexpr float kJitterSec = 2.8f;
inline constexpr double kSlotSec = 5.4;

inline uint32_t hash_u32(uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

/// Uniform value in [0, 1) derived from (a, b).
inline float hash01(uint32_t a, uint32_t b) noexcept {
    return static_cast<float>(hash_u32(a * 0x9E3779B1U + hash_u32(b)) >> 8) * (1.0f / 16777216.0f);
}

/// Smooth close (50 ms), crisp closed hold (130 ms) and smooth reopen (60 ms) over normalized u in [0, 1].
inline float envelope(float u) noexcept {
    const float c = std::clamp(u, 0.0f, 1.0f);
    if (c < 0.21f) {
        const float t = c / 0.21f;
        return t * t * (3.0f - 2.0f * t);
    }
    if (c <= 0.75f) return 1.0f;
    const float t = (c - 0.75f) / 0.25f;
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

/// Eyelid closure weight in [0, 1] for the ant identified by `seed` at `time_sec`.
inline float weight(uint32_t seed, float time_sec) noexcept {
    const double t = std::max(0.0, static_cast<double>(time_sec)) + static_cast<double>(hash01(seed, 0xB11Cu)) * kSlotSec;
    const double slot = std::floor(t / kSlotSec);
    const float local = static_cast<float>(t - slot * kSlotSec);
    const uint32_t k = static_cast<uint32_t>(static_cast<uint64_t>(slot) & 0xFFFFFFFFu);
    const float start = kJitterSec * hash01(seed, k * 2u + 1u);
    float d = local - start;
    if (d >= 0.0f && d < kBlinkSec) return envelope(d / kBlinkSec);
    if (hash01(seed, k * 2u + 2u) < kDoubleBlinkChance) {
        d = local - start - kDoubleBlinkGapSec;
        if (d >= 0.0f && d < kBlinkSec) return envelope(d / kBlinkSec);
    }
    return 0.0f;
}

}  // namespace ants::app::render3d::ant_blink
