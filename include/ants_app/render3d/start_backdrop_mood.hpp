#pragma once

// Pure C++17 cyclic diurnal mood evaluator for the Start Menu 3D backdrop ONLY.
//
// Evaluates a smooth continuous ~3.7-minute cycle:
//   Bright Day (0.00) -> Golden Hour (0.24) -> Golden Sunset (0.40)
//   -> Twilight Dusk (0.64) -> Warm Dawn (0.84) -> Bright Day (1.00)
// skipping pitch-black night so foreground colonies, ants, and UI stay luminous and readable.
//
// Drives BOTH synchronized PBR/terrain/water/apron/shadow/fog lighting AND the Start Menu
// procedural skybox uniforms in lockstep with C1 Hermite interpolation and strict convex bounds.

#include "ants_app/render3d/terrain_3d.hpp"

#include <cstdint>

namespace ants::app::render3d {

/// Complete synchronized world-lighting + sky-dome mood state for one instant of the Start Menu diurnal cycle.
struct StartBackdropMood {
    // Synchronized PBR / terrain / water / meadow apron / shadow lighting
    TerrainLighting terrain{};
    float rim_dir[3]{0.5205f, 0.4204f, -0.7432f};
    float rim_color[3]{0.62f, 0.78f, 1.04f};
    float env_key_tint[3]{1.20f, 1.06f, 0.88f};
    float env_fill_tint[3]{0.42f, 0.62f, 0.98f};
    float env_rim_tint[3]{0.68f, 0.84f, 1.08f};
    float spot_params[3]{0.82f, 1.18f, 1.35f};
    float light_mix[4]{0.92f, 1.00f, 1.06f, 0.0f};
    float rim_boost{0.96f};

    // Synchronized sRGB horizon mist (applied to terrain_fly.fog_color and u_skyHorizon in lockstep)
    float fog_color_srgb[3]{0.79f, 0.85f, 0.89f};

    // Procedural Start Menu skybox uniforms (linear RGB unless noted)
    float sky_zenith[3]{0.075f, 0.200f, 0.560f};
    float sky_mid[3]{0.195f, 0.370f, 0.760f};
    float horizon_cool[3]{0.420f, 0.540f, 0.680f};
    float horizon_warm[3]{0.780f, 0.720f, 0.580f};
    float sun_dir[3]{-0.893f, 0.260f, -0.369f};    // Unit sky-dome sun direction in (x, sky_elev, z) space
    float sun_color[3]{1.45f, 1.32f, 1.05f};       // Linear HDR solar disc/corona tint
    float cloud_lit[3]{1.12f, 1.09f, 1.03f};       // Sunlit cumulus/cirrus highlight tint
    float cloud_shadow[3]{0.26f, 0.36f, 0.56f};    // Cloud underside shadow tint
    float cloud_rim[3]{1.35f, 1.25f, 1.06f};       // Forward-scattered silver/gold/rose rim tint
    float city_far_color[3]{0.31f, 0.42f, 0.54f};  // Distant city skyline tier tint
    float city_near_color[3]{0.20f, 0.29f, 0.40f}; // Closer city skyline tier tint
    float hill_color[3]{0.24f, 0.37f, 0.28f};      // Rolling distant park treeline tint

    // x: sun_disc_strength [0..1.2], y: twilight_city_lights [0..1],
    // z: star_visibility [0..1],     w: haze_and_ray_strength [0..1]
    float atmosphere_params[4]{1.0f, 0.0f, 0.0f, 0.72f};
};

// Canonical phase anchors in [0, 1) for deterministic testing and screenshot verification.
inline constexpr float kStartBackdropPhaseDay = 0.00f;
inline constexpr float kStartBackdropPhaseGoldenHour = 0.24f;
inline constexpr float kStartBackdropPhaseSunset = 0.40f;
inline constexpr float kStartBackdropPhaseTwilight = 0.64f;
inline constexpr float kStartBackdropPhaseDawn = 0.84f;

/// Wraps any finite phase value smoothly into [0, 1); non-finite inputs clamp to 0.
float wrap_start_backdrop_phase(float phase) noexcept;

/// Evaluates the synchronized Start Menu lighting and sky mood at cyclic `phase` in [0, 1).
/// Uses C1 Hermite interpolation across the 5 cyclic keyframes with strict convex bounds.
StartBackdropMood evaluate_start_backdrop_mood(float phase) noexcept;

}  // namespace ants::app::render3d
