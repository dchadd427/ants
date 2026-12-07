#include "ants_app/render3d/start_backdrop_mood.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace ants::app::render3d {

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

struct MoodKeyframe {
    float phase;
    float sun_az_deg;
    float key_el_deg;
    float fill_el_deg;
    float rim_el_deg;
    float sky_sun_elev;

    float key_color[3];
    float fill_color[3];
    float sky_color[3];
    float ground_color[3];
    float rim_color[3];
    float env_key_tint[3];
    float env_fill_tint[3];
    float env_rim_tint[3];
    float light_mix[3];
    float shadow_strength;
    float shadow_softness;
    float rim_boost;

    float fog_color_srgb[3];

    float sky_zenith[3];
    float sky_mid[3];
    float horizon_cool[3];
    float horizon_warm[3];
    float sun_color[3];
    float cloud_lit[3];
    float cloud_shadow[3];
    float cloud_rim[3];
    float city_far_color[3];
    float city_near_color[3];
    float hill_color[3];
    float atmosphere_params[4];
};

// Five scenic cyclic keyframes: Bright Day -> Golden Hour -> Golden Sunset -> Twilight Dusk -> Warm Dawn -> Day.
// Azimuth sits near -158 deg (WNW) so on frame 1 the sun and hero downtown skyline frame cleanly in the open
// central sky window between the top-left `ants!` emblem and the right-side Lobby Chat card.
constexpr std::array<MoodKeyframe, 5> kKeyframes{{
    // 0.00: Bright Day (vivid cerulean sky, sculpted cream clouds, crisp hazy blue-gray skyline, bright pond sparkle)
    {
        kStartBackdropPhaseDay,
        -157.5f, 42.0f, 46.0f, 26.0f, 0.262f,
        {3.55f, 3.16f, 2.55f},
        {0.30f, 0.44f, 0.70f},
        {0.50f, 0.72f, 1.06f},
        {0.24f, 0.22f, 0.17f},
        {0.62f, 0.78f, 1.04f},
        {1.20f, 1.06f, 0.88f},
        {0.42f, 0.62f, 0.98f},
        {0.68f, 0.84f, 1.08f},
        {0.92f, 1.00f, 1.06f},
        0.74f, 1.05f, 0.96f,
        {0.78f, 0.85f, 0.90f},
        {0.032f, 0.155f, 0.560f},
        {0.110f, 0.340f, 0.780f},
        {0.340f, 0.520f, 0.720f},
        {0.760f, 0.720f, 0.600f},
        {1.42f, 1.30f, 1.04f},
        {1.16f, 1.13f, 1.08f},
        {0.16f, 0.27f, 0.49f},
        {1.42f, 1.32f, 1.12f},
        {0.23f, 0.35f, 0.48f},
        {0.15f, 0.24f, 0.35f},
        {0.18f, 0.32f, 0.22f},
        {1.00f, 0.00f, 0.00f, 0.72f},
    },
    // 0.24: Golden Hour (warm honey-amber transition descending toward the distant skyline)
    {
        kStartBackdropPhaseGoldenHour,
        -162.5f, 28.0f, 40.0f, 24.0f, 0.198f,
        {3.95f, 2.75f, 1.85f},
        {0.38f, 0.34f, 0.56f},
        {0.60f, 0.54f, 0.74f},
        {0.27f, 0.21f, 0.16f},
        {0.86f, 0.66f, 0.58f},
        {1.30f, 0.94f, 0.64f},
        {0.52f, 0.48f, 0.78f},
        {0.94f, 0.74f, 0.66f},
        {0.90f, 0.98f, 1.05f},
        0.72f, 1.35f, 1.04f,
        {0.84f, 0.75f, 0.64f},
        {0.055f, 0.105f, 0.350f},
        {0.330f, 0.245f, 0.390f},
        {0.540f, 0.365f, 0.340f},
        {1.080f, 0.660f, 0.285f},
        {1.62f, 1.12f, 0.56f},
        {1.22f, 0.80f, 0.50f},
        {0.15f, 0.12f, 0.26f},
        {1.56f, 1.04f, 0.46f},
        {0.33f, 0.25f, 0.22f},
        {0.20f, 0.15f, 0.16f},
        {0.20f, 0.20f, 0.11f},
        {1.02f, 0.04f, 0.00f, 0.82f},
    },
    // 0.40: Golden Sunset (radiant low sun behind skyline spires, violet-peach clouds, backlit golden city)
    {
        kStartBackdropPhaseSunset,
        -158.5f, 21.0f, 38.0f, 22.0f, 0.152f,
        {4.15f, 2.30f, 1.32f},
        {0.42f, 0.30f, 0.56f},
        {0.64f, 0.44f, 0.62f},
        {0.28f, 0.19f, 0.15f},
        {0.98f, 0.58f, 0.44f},
        {1.35f, 0.86f, 0.52f},
        {0.58f, 0.40f, 0.72f},
        {1.08f, 0.68f, 0.54f},
        {0.88f, 0.95f, 1.04f},
        0.70f, 1.55f, 1.08f,
        {0.85f, 0.71f, 0.55f},
        {0.088f, 0.048f, 0.195f},
        {0.480f, 0.215f, 0.255f},
        {0.610f, 0.315f, 0.235f},
        {1.320f, 0.720f, 0.240f},
        {1.72f, 1.12f, 0.48f},
        {1.28f, 0.70f, 0.36f},
        {0.12f, 0.068f, 0.185f},
        {1.70f, 1.00f, 0.38f},
        {0.37f, 0.25f, 0.16f},
        {0.21f, 0.14f, 0.11f},
        {0.20f, 0.15f, 0.08f},
        {1.05f, 0.16f, 0.03f, 0.90f},
    },
    // 0.64: Twilight Dusk (deep starry plum-indigo upper sky, rose-peach horizon glow, glowing amber city windows)
    {
        kStartBackdropPhaseTwilight,
        -158.0f, 24.0f, 40.0f, 25.0f, 0.058f,
        {2.60f, 1.72f, 1.92f},
        {0.34f, 0.34f, 0.74f},
        {0.38f, 0.36f, 0.76f},
        {0.17f, 0.14f, 0.23f},
        {0.80f, 0.62f, 1.08f},
        {1.10f, 0.76f, 0.86f},
        {0.46f, 0.46f, 0.90f},
        {0.88f, 0.70f, 1.14f},
        {0.84f, 0.92f, 0.99f},
        0.54f, 2.35f, 1.10f,
        {0.58f, 0.48f, 0.58f},
        {0.022f, 0.013f, 0.072f},
        {0.145f, 0.048f, 0.140f},
        {0.185f, 0.082f, 0.165f},
        {0.780f, 0.275f, 0.220f},
        {1.05f, 0.42f, 0.28f},
        {0.78f, 0.31f, 0.32f},
        {0.042f, 0.026f, 0.088f},
        {1.08f, 0.46f, 0.36f},
        {0.075f, 0.044f, 0.095f},
        {0.038f, 0.024f, 0.055f},
        {0.052f, 0.044f, 0.068f},
        {0.00f, 1.00f, 1.00f, 0.58f},
    },
    // 0.84: Warm Dawn (pastel coral-lavender morning brightening smoothly back into Bright Day)
    {
        kStartBackdropPhaseDawn,
        -151.0f, 26.0f, 43.0f, 25.0f, 0.168f,
        {3.45f, 2.75f, 2.25f},
        {0.34f, 0.42f, 0.70f},
        {0.50f, 0.60f, 0.92f},
        {0.22f, 0.20f, 0.19f},
        {0.82f, 0.70f, 0.96f},
        {1.22f, 0.96f, 0.78f},
        {0.46f, 0.56f, 0.92f},
        {0.84f, 0.76f, 1.04f},
        {0.89f, 0.96f, 1.03f},
        0.66f, 1.45f, 1.02f,
        {0.80f, 0.74f, 0.76f},
        {0.036f, 0.110f, 0.420f},
        {0.205f, 0.255f, 0.540f},
        {0.375f, 0.455f, 0.640f},
        {1.000f, 0.560f, 0.320f},
        {1.52f, 1.04f, 0.64f},
        {1.14f, 0.82f, 0.68f},
        {0.14f, 0.17f, 0.36f},
        {1.45f, 0.96f, 0.62f},
        {0.24f, 0.22f, 0.30f},
        {0.14f, 0.13f, 0.20f},
        {0.15f, 0.20f, 0.16f},
        {0.92f, 0.16f, 0.10f, 0.76f},
    },
}};

float hermite_smooth(float u) noexcept {
    const float t = std::clamp(u, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float lerpf(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

void lerp3(const float a[3], const float b[3], float t, float out[3]) noexcept {
    out[0] = lerpf(a[0], b[0], t);
    out[1] = lerpf(a[1], b[1], t);
    out[2] = lerpf(a[2], b[2], t);
}

void lerp4(const float a[4], const float b[4], float t, float out[4]) noexcept {
    out[0] = lerpf(a[0], b[0], t);
    out[1] = lerpf(a[1], b[1], t);
    out[2] = lerpf(a[2], b[2], t);
    out[3] = lerpf(a[3], b[3], t);
}

void normalize3(float v[3]) noexcept {
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-6f) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len;
    }
}

void dir_from_az_el_deg(float az_deg, float el_deg, float out[3]) noexcept {
    const float az = az_deg * kDegToRad;
    const float el = el_deg * kDegToRad;
    const float ce = std::cos(el);
    out[0] = std::cos(az) * ce;
    out[1] = std::sin(el);
    out[2] = std::sin(az) * ce;
    normalize3(out);
}

void dir_from_az_deg_and_elev(float az_deg, float sky_elev, float out[3]) noexcept {
    const float az = az_deg * kDegToRad;
    const float y = std::clamp(sky_elev, -0.5f, 0.95f);
    const float hz = std::sqrt(std::max(1.0f - y * y, 1e-5f));
    out[0] = std::cos(az) * hz;
    out[1] = y;
    out[2] = std::sin(az) * hz;
    normalize3(out);
}

}  // namespace

float wrap_start_backdrop_phase(float phase) noexcept {
    if (!std::isfinite(phase)) return 0.0f;
    float w = std::fmod(phase, 1.0f);
    if (w < 0.0f) w += 1.0f;
    if (w >= 1.0f) w = 0.0f;
    return w;
}

StartBackdropMood evaluate_start_backdrop_mood(float phase) noexcept {
    const float p = wrap_start_backdrop_phase(phase);
    const size_t n = kKeyframes.size();

    size_t i0 = n - 1u;
    size_t i1 = 0u;
    float span = 1.0f - kKeyframes[n - 1u].phase + kKeyframes[0u].phase;
    float dist = (p >= kKeyframes[n - 1u].phase) ? (p - kKeyframes[n - 1u].phase)
                                                 : (p + (1.0f - kKeyframes[n - 1u].phase));

    for (size_t i = 0u; i + 1u < n; ++i) {
        if (p >= kKeyframes[i].phase && p < kKeyframes[i + 1u].phase) {
            i0 = i;
            i1 = i + 1u;
            span = kKeyframes[i1].phase - kKeyframes[i0].phase;
            dist = p - kKeyframes[i0].phase;
            break;
        }
    }

    const float u = (span > 1e-6f) ? (dist / span) : 0.0f;
    const float t = hermite_smooth(u);
    const MoodKeyframe& a = kKeyframes[i0];
    const MoodKeyframe& b = kKeyframes[i1];

    StartBackdropMood out{};
    const float sun_az = lerpf(a.sun_az_deg, b.sun_az_deg, t);
    const float key_el = lerpf(a.key_el_deg, b.key_el_deg, t);
    const float fill_el = lerpf(a.fill_el_deg, b.fill_el_deg, t);
    const float rim_el = lerpf(a.rim_el_deg, b.rim_el_deg, t);
    const float sky_el = lerpf(a.sky_sun_elev, b.sky_sun_elev, t);

    dir_from_az_el_deg(sun_az, key_el, out.terrain.key_dir);
    dir_from_az_el_deg(sun_az + 148.0f, fill_el, out.terrain.fill_dir);
    dir_from_az_el_deg(sun_az - 158.0f, rim_el, out.rim_dir);
    dir_from_az_deg_and_elev(sun_az, sky_el, out.sun_dir);

    lerp3(a.key_color, b.key_color, t, out.terrain.key_color);
    lerp3(a.fill_color, b.fill_color, t, out.terrain.fill_color);
    lerp3(a.sky_color, b.sky_color, t, out.terrain.sky_color);
    lerp3(a.ground_color, b.ground_color, t, out.terrain.ground_color);
    lerp3(a.rim_color, b.rim_color, t, out.rim_color);
    lerp3(a.env_key_tint, b.env_key_tint, t, out.env_key_tint);
    lerp3(a.env_fill_tint, b.env_fill_tint, t, out.env_fill_tint);
    lerp3(a.env_rim_tint, b.env_rim_tint, t, out.env_rim_tint);

    lerp3(a.light_mix, b.light_mix, t, out.light_mix);
    out.light_mix[3] = 0.0f;
    for (int i = 0; i < 4; ++i) {
        out.terrain.light_mix[i] = out.light_mix[i];
    }
    out.terrain.shadow_strength = lerpf(a.shadow_strength, b.shadow_strength, t);
    out.terrain.shadow_softness = lerpf(a.shadow_softness, b.shadow_softness, t);
    out.rim_boost = lerpf(a.rim_boost, b.rim_boost, t);

    lerp3(a.fog_color_srgb, b.fog_color_srgb, t, out.fog_color_srgb);
    lerp3(a.sky_zenith, b.sky_zenith, t, out.sky_zenith);
    lerp3(a.sky_mid, b.sky_mid, t, out.sky_mid);
    lerp3(a.horizon_cool, b.horizon_cool, t, out.horizon_cool);
    lerp3(a.horizon_warm, b.horizon_warm, t, out.horizon_warm);
    lerp3(a.sun_color, b.sun_color, t, out.sun_color);
    lerp3(a.cloud_lit, b.cloud_lit, t, out.cloud_lit);
    lerp3(a.cloud_shadow, b.cloud_shadow, t, out.cloud_shadow);
    lerp3(a.cloud_rim, b.cloud_rim, t, out.cloud_rim);
    lerp3(a.city_far_color, b.city_far_color, t, out.city_far_color);
    lerp3(a.city_near_color, b.city_near_color, t, out.city_near_color);
    lerp3(a.hill_color, b.hill_color, t, out.hill_color);
    lerp4(a.atmosphere_params, b.atmosphere_params, t, out.atmosphere_params);

    return out;
}

}  // namespace ants::app::render3d
