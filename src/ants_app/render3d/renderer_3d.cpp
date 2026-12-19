#define ANTS_DEFINE_WEB_GPU_TIMER_IMPL
#include "ants_sim/canyon_rim.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/render3d/start_backdrop_mood.hpp"
#include "ants_app/canvas_layout.hpp"
#include "shaders_3d_pbr.inc"
#include "shaders_3d_sky.inc"
#include "shaders_3d_podium.inc"
#include "volcano_rim.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <vector>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ants::app::render3d {

namespace {

#include "canyon_3d.inc"
#include "volcano_3d.inc"

constexpr uint32_t kTeamUboBinding = 1u;
constexpr uint32_t kMaterialUboBinding = 2u;

struct PbrLightingPreset {
    TerrainLighting terrain{};
    float rim_dir[3]{0.5205f, 0.4204f, -0.7432f};
    float rim_color[3]{0.62f, 0.78f, 1.04f};
    float env_key_tint[3]{1.20f, 1.06f, 0.88f};
    float env_fill_tint[3]{0.42f, 0.62f, 0.98f};
    float env_rim_tint[3]{0.68f, 0.84f, 1.08f};
    float spot_params[3]{0.82f, 1.18f, 1.35f};
    float light_mix[4]{0.86f, 0.94f, 1.06f, 0.0f};
    float rim_boost{0.96f};
};

void normalize3(float v[3]) noexcept {
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-6f) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len;
    }
}

void set3(float dst[3], float x, float y, float z) noexcept {
    dst[0] = x;
    dst[1] = y;
    dst[2] = z;
}

void set4(float dst[4], float x, float y, float z, float w) noexcept {
    dst[0] = x;
    dst[1] = y;
    dst[2] = z;
    dst[3] = w;
}

void dir_from_az_el_deg(float az_deg, float el_deg, float out[3]) noexcept {
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float az = az_deg * kDegToRad;
    const float el = el_deg * kDegToRad;
    const float ce = std::cos(el);
    out[0] = std::cos(az) * ce;
    out[1] = std::sin(el);
    out[2] = std::sin(az) * ce;
    normalize3(out);
}

void sync_fill_and_rim_from_key(PbrLightingPreset& p, float key_az_deg, float fill_el_deg, float rim_el_deg) noexcept {
    // Complementary cool sky fill ~148 deg opposite sun, crisp backlight rim ~162 deg opposite
    dir_from_az_el_deg(key_az_deg + 148.0f, fill_el_deg, p.terrain.fill_dir);
    dir_from_az_el_deg(key_az_deg - 158.0f, rim_el_deg, p.rim_dir);
}

/// Builds one of the 5 lighting presets with a distinct solar/lunar direction AND smooth
/// dynamic time-of-day solar arc (`progress` in `[0, 1]` across the match duration) so
/// shadows, specular highlights, and warm/cool atmosphere evolve naturally as a match plays out.
PbrLightingPreset make_lighting_preset(LightingPreset preset, float progress) noexcept {
    const float u = std::clamp(progress, 0.0f, 1.0f);
    PbrLightingPreset p{};
    switch (preset) {
        case LightingPreset::Day: {
            // Morning East-Southeast -> High Midday Sun -> Warm Late Afternoon West-Southwest
            const float az = 128.0f + 98.0f * u;  // 128 deg (ESE) -> 226 deg (SW)
            const float el = 41.0f + 16.0f * std::sin(u * 3.14159265f) - 7.0f * u;  // 41 -> 53 -> 34 deg
            dir_from_az_el_deg(az, el, p.terrain.key_dir);
            sync_fill_and_rim_from_key(p, az, 46.0f, 26.0f);
            // Subtle warm late-afternoon golden shift as match nears finish
            const float warm = u * u;
            p.terrain.key_color[0] *= (1.0f + 0.08f * warm);
            p.terrain.key_color[1] *= (1.0f - 0.03f * warm);
            p.terrain.key_color[2] *= (1.0f - 0.14f * warm);
            return p;
        }
        case LightingPreset::Sunset: {
            // Dramatic low Western Golden Hour sinking smoothly toward deep amber horizon
            const float az = 212.0f + 46.0f * u;  // 212 deg (WSW) -> 258 deg (W)
            const float el = 27.0f - 9.0f * u;    // 27 deg -> 18 deg long dramatic shadows
            dir_from_az_el_deg(az, el, p.terrain.key_dir);
            sync_fill_and_rim_from_key(p, az, 38.0f, 22.0f);
            set3(p.terrain.key_color, 4.10f + 0.25f * u, 2.35f - 0.30f * u, 1.38f - 0.30f * u);
            set3(p.terrain.fill_color, 0.42f, 0.30f, 0.56f + 0.08f * u);
            set3(p.terrain.sky_color, 0.62f - 0.08f * u, 0.44f - 0.06f * u, 0.64f + 0.06f * u);
            set3(p.terrain.ground_color, 0.28f, 0.19f, 0.15f);
            p.terrain.shadow_strength = 0.70f;
            p.terrain.shadow_softness = 1.50f;
            set3(p.rim_color, 0.96f, 0.58f, 0.44f);
            set3(p.env_key_tint, 1.35f, 0.86f, 0.52f);
            set3(p.env_fill_tint, 0.58f, 0.40f, 0.72f);
            set3(p.env_rim_tint, 1.08f, 0.68f, 0.54f);
            p.rim_boost = 1.08f;
            return p;
        }
        case LightingPreset::Night: {
            // Crisp silver-blue full moon arcing from Northeast -> North-Northwest
            const float az = -32.0f - 62.0f * u;  // -32 deg (NE) -> -94 deg (N/NNW)
            const float el = 38.0f + 13.0f * std::sin(u * 3.14159265f);  // 38 -> 51 -> 38 deg
            dir_from_az_el_deg(az, el, p.terrain.key_dir);
            sync_fill_and_rim_from_key(p, az, 34.0f, 28.0f);
            set3(p.terrain.key_color, 1.25f, 1.55f, 2.35f);
            set3(p.terrain.fill_color, 0.14f, 0.20f, 0.42f);
            set3(p.terrain.sky_color, 0.14f, 0.24f, 0.50f);
            set3(p.terrain.ground_color, 0.08f, 0.10f, 0.16f);
            set4(p.terrain.light_mix, 0.72f, 0.88f, 0.92f, 0.0f);
            set4(p.light_mix, 0.72f, 0.88f, 0.92f, 0.0f);
            set3(p.terrain.grid_color, 0.18f, 0.24f, 0.36f);
            p.terrain.shadow_strength = 0.50f;
            p.terrain.shadow_softness = 2.70f;
            set3(p.rim_color, 0.48f, 0.68f, 1.14f);
            set3(p.env_key_tint, 0.58f, 0.72f, 1.12f);
            set3(p.env_fill_tint, 0.20f, 0.30f, 0.62f);
            set3(p.env_rim_tint, 0.54f, 0.74f, 1.18f);
            p.rim_boost = 1.22f;
            return p;
        }
        case LightingPreset::Twilight: {
            // Rose-violet dusk light sweeping across the Northwest horizon toward indigo blue hour
            const float az = -126.0f - 44.0f * u;  // -126 deg (WNW) -> -170 deg (W)
            const float el = 29.0f - 8.0f * u;     // 29 deg -> 21 deg
            dir_from_az_el_deg(az, el, p.terrain.key_dir);
            sync_fill_and_rim_from_key(p, az, 40.0f, 25.0f);
            set3(p.terrain.key_color, 2.65f - 0.35f * u, 1.75f - 0.15f * u, 1.85f + 0.20f * u);
            set3(p.terrain.fill_color, 0.32f, 0.34f, 0.72f);
            set3(p.terrain.sky_color, 0.36f - 0.06f * u, 0.36f - 0.04f * u, 0.74f);
            set3(p.terrain.ground_color, 0.16f, 0.14f, 0.22f);
            set4(p.terrain.light_mix, 0.82f, 0.92f, 0.98f, 0.0f);
            set4(p.light_mix, 0.82f, 0.92f, 0.98f, 0.0f);
            p.terrain.shadow_strength = 0.54f;
            p.terrain.shadow_softness = 2.35f;
            set3(p.rim_color, 0.78f, 0.62f, 1.06f);
            set3(p.env_key_tint, 1.08f, 0.76f, 0.84f);
            set3(p.env_fill_tint, 0.44f, 0.46f, 0.88f);
            set3(p.env_rim_tint, 0.86f, 0.70f, 1.12f);
            p.rim_boost = 1.10f;
            return p;
        }
        case LightingPreset::Overcast: {
            // High diffused southern-to-southeastern cloud break drifting softly overhead
            const float az = 48.0f + 58.0f * u;   // 48 deg (SE) -> 106 deg (S)
            const float el = 56.0f + 8.0f * std::sin(u * 3.14159265f);  // 56 -> 64 -> 56 deg
            dir_from_az_el_deg(az, el, p.terrain.key_dir);
            sync_fill_and_rim_from_key(p, az, 52.0f, 34.0f);
            set3(p.terrain.key_color, 2.35f, 2.48f, 2.62f);
            set3(p.terrain.fill_color, 0.48f, 0.58f, 0.72f);
            set3(p.terrain.sky_color, 0.68f, 0.78f, 0.90f);
            set3(p.terrain.ground_color, 0.25f, 0.26f, 0.27f);
            set4(p.terrain.light_mix, 1.05f, 0.88f, 1.02f, 0.0f);
            set4(p.light_mix, 1.05f, 0.88f, 1.02f, 0.0f);
            p.terrain.shadow_strength = 0.38f;
            p.terrain.shadow_softness = 3.20f;
            set3(p.rim_color, 0.68f, 0.78f, 0.90f);
            set3(p.env_key_tint, 0.94f, 0.98f, 1.04f);
            set3(p.env_fill_tint, 0.58f, 0.68f, 0.80f);
            set3(p.env_rim_tint, 0.76f, 0.84f, 0.94f);
            p.rim_boost = 0.78f;
            return p;
        }
        case LightingPreset::Storm: {
            // Moody cool steel-blue storm overcast: dark wet earth while colony colors, food & bottlecaps pop vividly
            const float az = -148.0f + 36.0f * u;
            const float el = 52.0f + 6.0f * std::sin(u * 3.14159265f);
            dir_from_az_el_deg(az, el, p.terrain.key_dir);
            sync_fill_and_rim_from_key(p, az, 46.0f, 30.0f);
            set3(p.terrain.key_color, 1.68f, 1.94f, 2.44f);
            set3(p.terrain.fill_color, 0.30f, 0.42f, 0.66f);
            set3(p.terrain.sky_color, 0.34f, 0.48f, 0.72f);
            set3(p.terrain.ground_color, 0.12f, 0.14f, 0.19f);
            set4(p.terrain.light_mix, 0.94f, 1.06f, 0.94f, 0.0f);
            set4(p.light_mix, 0.94f, 1.06f, 0.94f, 0.0f);
            set3(p.terrain.grid_color, 0.15f, 0.21f, 0.29f);
            p.terrain.shadow_strength = 0.44f;
            p.terrain.shadow_softness = 2.95f;
            set3(p.rim_color, 0.86f, 1.02f, 1.38f);
            set3(p.env_key_tint, 0.80f, 0.92f, 1.18f);
            set3(p.env_fill_tint, 0.38f, 0.52f, 0.80f);
            set3(p.env_rim_tint, 0.88f, 1.04f, 1.38f);
            p.rim_boost = 1.28f;
            return p;
        }
        case LightingPreset::Snow: {
            // Crisp arctic winter snow storm: bright pale glacial blue-white key, cool winter sky fill, soft blue shadows
            const float az = -112.0f + 44.0f * u;
            const float el = 44.0f + 7.0f * std::sin(u * 3.14159265f);
            dir_from_az_el_deg(az, el, p.terrain.key_dir);
            sync_fill_and_rim_from_key(p, az, 48.0f, 32.0f);
            set3(p.terrain.key_color, 2.78f, 3.04f, 3.48f);
            set3(p.terrain.fill_color, 0.46f, 0.64f, 0.94f);
            set3(p.terrain.sky_color, 0.68f, 0.84f, 1.12f);
            set3(p.terrain.ground_color, 0.30f, 0.36f, 0.44f);
            set4(p.terrain.light_mix, 0.98f, 1.00f, 1.02f, 0.0f);
            set4(p.light_mix, 0.98f, 1.00f, 1.02f, 0.0f);
            set3(p.terrain.grid_color, 0.18f, 0.25f, 0.35f);
            p.terrain.shadow_strength = 0.48f;
            p.terrain.shadow_softness = 2.60f;
            set3(p.rim_color, 0.96f, 1.16f, 1.48f);
            set3(p.env_key_tint, 0.96f, 1.08f, 1.24f);
            set3(p.env_fill_tint, 0.52f, 0.70f, 1.02f);
            set3(p.env_rim_tint, 0.94f, 1.14f, 1.44f);
            p.rim_boost = 1.14f;
            return p;
        }
    }
    return p;
}

uint32_t storm_hash_u32(uint32_t s) noexcept {
    s += 0x6D2B79F5u;
    s = (s ^ (s >> 15)) * (1u | s);
    s = (s + ((s ^ (s >> 7)) * (61u | s))) ^ s;
    return s ^ (s >> 14);
}

float storm_hash01(uint32_t s) noexcept {
    return static_cast<float>(storm_hash_u32(s)) / 4294967296.0f;
}

bool is_storm_ground_strike_cycle(uint32_t cycle, uint32_t session_seed) noexcept {
    // Partition cycles into 3-cycle blocks, placing exactly 1 ground strike at local offset 1 or 2 (never 0).
    // Guarantees: cycle 0 is sheet lightning; first ground strike lands on cycle 1 or 2 (~12-23 s);
    // ~1-in-3 average (~27 s mean); gaps strictly in {2, 3, 4} cycles (never two consecutive cycles).
    const uint32_t block = cycle / 3u;
    const uint32_t rem = cycle % 3u;
    if (rem == 0u) return false;
    const uint32_t block_key = session_seed ^ (block * 0x85EBCA6Bu + 0xC2B2AE35u);
    const uint32_t slot = 1u + (storm_hash_u32(block_key) & 1u);
    return rem == slot;
}

void cross3(const float a[3], const float b[3], float out[3]) noexcept {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

float dot3(const float a[3], const float b[3]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void build_shadow_light_vp(const float key_dir[3],
                           float cx, float cz,
                           float shadow_half,
                           int32_t shadow_size,
                           float out_m[16]) noexcept {
    float fwd[3]{-key_dir[0], -key_dir[1], -key_dir[2]};
    normalize3(fwd);
    const float world_up[3]{0.0f, 1.0f, 0.0f};
    float right[3]{};
    cross3(fwd, world_up, right);
    normalize3(right);
    float up[3]{};
    cross3(right, fwd, up);
    normalize3(up);

    const float sh = std::max(shadow_half, 8.0f);
    const float depth_half = std::max(sh * 1.6f, 28.0f);
    const float target[3]{cx, 0.0f, cz};

    const float texel_world = (2.0f * sh) / static_cast<float>(std::max(1, shadow_size));
    const float snap_x = std::floor(dot3(target, right) / texel_world) * texel_world;
    const float snap_y = std::floor(dot3(target, up) / texel_world) * texel_world;
    const float center_z = dot3(target, fwd);

    out_m[0] = right[0] / sh;  out_m[1] = up[0] / sh;  out_m[2] = fwd[0] / depth_half;  out_m[3] = 0.0f;
    out_m[4] = right[1] / sh;  out_m[5] = up[1] / sh;  out_m[6] = fwd[1] / depth_half;  out_m[7] = 0.0f;
    out_m[8] = right[2] / sh;  out_m[9] = up[2] / sh;  out_m[10] = fwd[2] / depth_half; out_m[11] = 0.0f;
    out_m[12] = -snap_x / sh;  out_m[13] = -snap_y / sh; out_m[14] = -center_z / depth_half; out_m[15] = 1.0f;
}

}  // namespace

float Renderer3D::shadow_half_extent(float half_w, float half_h) noexcept {
    // A rotated light basis can project the full viewport diagonal onto one axis.
    // The cache accepts motion on both axes at once, including diagonal flyovers.
    return std::max(8.0f, std::hypot(half_w + kMaxShadowPanPad, half_h + kMaxShadowPanPad) + kShadowEdgeGuard);
}

Renderer3D::~Renderer3D() {
    shutdown();
}

const char* Renderer3D::start_backdrop_sky_vs_source() noexcept { return kAtmosphereSkyVs; }
const char* Renderer3D::start_backdrop_sky_fs_source() noexcept { return kStartBackdropSkyFs; }
const char* Renderer3D::pbr_fs_source() noexcept { return pbrInstancedFs(); }
const char* Renderer3D::fxaa_fs_source() noexcept { return kSceneFxaaFs; }
const char* Renderer3D::shadow_vs_source() noexcept { return kShadowInstancedVs; }
const char* Renderer3D::shadow_fs_source() noexcept { return kShadowInstancedFs; }

StormLightningSample evaluate_storm_lightning(float time_sec, uint32_t session_seed) noexcept {
    StormLightningSample out{};
    if (!std::isfinite(time_sec) || time_sec <= 0.0f) return out;
    constexpr float kWindowSec = 9.0f;
    const double raw_cycle = std::floor(static_cast<double>(time_sec) / static_cast<double>(kWindowSec));
    const uint32_t cycle = static_cast<uint32_t>(std::clamp(raw_cycle, 0.0, 400000000.0));
    const uint32_t key = session_seed ^ (cycle * 0x9E3779B9u + 0x51F7A23Bu);
    const float h_time = storm_hash01(key);
    const float h_amp = storm_hash01(key + 17u);
    const float h_delay = storm_hash01(key + 41u);
    // Strike lands in [9k + 3, 9k + 5] -> inter-strike interval strictly in [7.0, 11.0] s, first strike ~3-5 s.
    // Full 1.50 s ground-strike lifetime ends by 9k + 6.50 s, safely before the next cycle boundary.
    const float strike_t = static_cast<float>(cycle) * kWindowSec + 3.0f + 2.0f * h_time;
    const float dt = time_sec - strike_t;
    out.strike_index = (dt >= 0.0f) ? (cycle + 1u) : cycle;

    const bool cycle_is_ground = is_storm_ground_strike_cycle(cycle, session_seed);
    if (cycle_is_ground) {
        out.thunder_delay_sec = 0.25f + 0.30f * h_delay;
        out.thunder_intensity = 0.85f + 0.15f * h_amp;
        if (dt >= 0.0f && dt < 1.50f) {
            out.is_ground_strike = true;
            out.strike_age_sec = dt;
            const uint32_t raw_seed = key ^ 0xA3C59AC3u;
            out.strike_seed = (raw_seed != 0u) ? raw_seed : 1u;
            out.strike_u = storm_hash01(key + 73u);
            out.strike_v = storm_hash01(key + 109u);
            if (dt < 0.78f) {
                const float onset = std::clamp(dt / 0.015f, 0.0f, 1.0f);
                const float p1 = (dt < 0.055f) ? 1.0f : std::exp(-(dt - 0.055f) / 0.085f);
                const float d2 = (dt - 0.185f) / 0.048f;
                const float p2 = 0.88f * std::exp(-d2 * d2);
                const float d3 = (dt - 0.340f) / 0.045f;
                const float p3 = 0.34f * std::exp(-d3 * d3);
                const float tail = 1.0f - std::clamp((dt - 0.580f) / 0.200f, 0.0f, 1.0f);
                const float env = std::max(p1, std::max(p2, p3));
                out.flash = std::clamp(env * onset * tail * (0.92f + 0.08f * h_amp), 0.0f, 1.0f);
            }
            if (dt < 0.48f) {
                const float onset = std::clamp(dt / 0.012f, 0.0f, 1.0f);
                const float s1 = (dt < 0.055f) ? 1.0f : std::exp(-(dt - 0.055f) / 0.068f);
                const float ds2 = (dt - 0.185f) / 0.042f;
                const float s2 = 0.92f * std::exp(-ds2 * ds2);
                const float ds3 = (dt - 0.310f) / 0.036f;
                const float s3 = 0.38f * std::exp(-ds3 * ds3);
                const float cutoff = 1.0f - std::clamp((dt - 0.380f) / 0.100f, 0.0f, 1.0f);
                out.bolt_intensity = std::clamp(std::max(s1, std::max(s2, s3)) * onset * cutoff, 0.0f, 1.0f);
            }
        }
    } else {
        out.thunder_delay_sec = 0.75f + 0.65f * h_delay;
        out.thunder_intensity = 0.45f + 0.27f * h_amp;
        if (dt > 0.0f && dt < 0.68f) {
            const float onset = std::clamp(dt / 0.020f, 0.0f, 1.0f);
            const float p1 = (dt < 0.050f) ? 1.0f : std::exp(-(dt - 0.050f) / 0.100f);
            const float d2 = (dt - 0.220f) / 0.055f;
            const float p2 = 0.56f * std::exp(-d2 * d2);
            const float tail = 1.0f - std::clamp((dt - 0.520f) / 0.160f, 0.0f, 1.0f);
            out.flash = std::clamp(std::max(p1, p2) * onset * tail * (0.75f + 0.18f * h_amp), 0.0f, 1.0f);
        }
    }
    return out;
}

bool Renderer3D::init(const std::string& data_root,
                      const std::string& override_dir,
                      std::string* error_out) {
    shutdown();
    if (!gl::loaded()) {
        if (error_out != nullptr) *error_out = "OpenGL 3.3 Core / WebGL2 entry points are not loaded";
        return false;
    }

    const std::string models_dir = discover_models_3d_dir(data_root, override_dir);
    if (models_dir.empty()) {
        if (error_out != nullptr) *error_out = "assets/models_3d/ directory not found";
        return false;
    }

#if defined(__EMSCRIPTEN__)
    // Emscripten preloaded index.data is already size-checked; skip synchronous 63 MB SHA-256 on browser main thread.
    constexpr bool kVerifyPackHashes = false;
#else
    constexpr bool kVerifyPackHashes = true;
#endif
    if (!bundle_.load_from_dir(models_dir, kVerifyPackHashes, error_out)) {
        shutdown();
        return false;
    }

    if (!pbr_prog_.compile("pbr_instanced", pbrInstancedVs(), pbrInstancedFs(), error_out) ||
        !shadow_prog_.compile("shadow_instanced", kShadowInstancedVs, kShadowInstancedFs, error_out) ||
        !contact_shadow_prog_.compile("contact_shadow", kContactShadowVs, kContactShadowFs, error_out) ||
        !sky_prog_.compile("atmosphere_sky", kAtmosphereSkyVs, kAtmosphereSkyFs, error_out) ||
        !start_sky_prog_.compile("start_backdrop_sky", kAtmosphereSkyVs, kStartBackdropSkyFs, error_out) ||
        !canyon_prog_.compile("canyon", kCanyonVs, kCanyonFs, error_out) ||
        !volcano_prog_.compile("volcano", kVolcanoVs, volcano_fs(), error_out) ||
        !lava_fx_prog_.compile("lava_fx", kLavaFxVs, lava_fx_fs(), error_out) ||
        !apron_prog_.compile("meadow_apron", kMeadowApronVs, kMeadowApronFs, error_out) ||
        (!use_glsl_es300() && !podium_ground_prog_.compile("podium_ground", kPodiumVs, kPodiumFs, error_out)) ||
        !fxaa_prog_.compile("scene_fxaa", kSceneFxaaVs, kSceneFxaaFs, error_out) ||
        !fsr1_prog_.compile("scene_fsr1", kSceneFxaaVs, kWebFsr1Fs, error_out)) {
        shutdown();
        return false;
    }
    gl::gen_vertex_arrays(1, &sky_vao_);

    pbr_prog_.bind_uniform_block("TeamColorBlock", kTeamUboBinding);
    pbr_prog_.bind_uniform_block("MaterialBlock", kMaterialUboBinding);

    pbr_prog_.use();
    pbr_prog_.set_int("u_baseArray", 0);
    pbr_prog_.set_int("u_normalArray", 1);
    pbr_prog_.set_int("u_mrArray", 2);
    pbr_prog_.set_int("u_shadowMap", 3);
    pbr_prog_.set_int("u_poseTex", 4);
    pbr_prog_.set_int("u_fogTex", 5);
#if defined(__EMSCRIPTEN__)
    pbr_prog_.set_int("u_shadowDynMap", 6);
#else
    pbr_prog_.set_int("u_hdriTex", 7);
    pbr_prog_.set_int("u_photoAlbedoArr", 8);
    pbr_prog_.set_int("u_photoNormalArr", 9);
    pbr_prog_.set_int("u_photoRhArr", 10);
    pbr_prog_.set_int("u_pbrNoiseTex", 11);
    pbr_prog_.set_int("u_hasNoiseTex", 0);
#endif
    pbr_prog_.set_float("u_blinkAngle", 0.0f);
    pbr_prog_.set_int("u_lidCount", 0);
    pbr_prog_.set_int("u_weatherGear", 0);
#if !defined(__EMSCRIPTEN__)
    {
        std::string fast_err;
        const std::string hyper_vs = std::string("#define PBR_CLIP_UNDERWATER 1\n") + pbrInstancedVs();
        const std::string hyper_fs = std::string("#define PBR_NO_DISCARD 1\n#define PBR_HYPER_ONLY 1\n") + pbrInstancedFs();
        if (pbr_hyper_prog_.compile("pbr_hyper_fast", hyper_vs.c_str(), hyper_fs.c_str(), &fast_err)) {
            pbr_hyper_prog_.bind_uniform_block("TeamColorBlock", kTeamUboBinding);
            pbr_hyper_prog_.bind_uniform_block("MaterialBlock", kMaterialUboBinding);
            pbr_hyper_prog_.use();
            pbr_hyper_prog_.set_int("u_baseArray", 0);
            pbr_hyper_prog_.set_int("u_normalArray", 1);
            pbr_hyper_prog_.set_int("u_mrArray", 2);
            pbr_hyper_prog_.set_int("u_shadowMap", 3);
            pbr_hyper_prog_.set_int("u_poseTex", 4);
            pbr_hyper_prog_.set_int("u_fogTex", 5);
            pbr_hyper_prog_.set_int("u_hdriTex", 7);
            pbr_hyper_prog_.set_int("u_photoAlbedoArr", 8);
            pbr_hyper_prog_.set_int("u_photoNormalArr", 9);
            pbr_hyper_prog_.set_int("u_photoRhArr", 10);
            pbr_hyper_prog_.set_int("u_pbrNoiseTex", 11);
            pbr_hyper_prog_.set_int("u_hasNoiseTex", 0);
            pbr_hyper_prog_.set_float("u_blinkAngle", 0.0f);
            pbr_hyper_prog_.set_int("u_lidCount", 0);
            pbr_hyper_prog_.set_int("u_weatherGear", 0);
        } else {
            pbr_hyper_prog_.destroy();
        }
    }
#endif

    shadow_prog_.use();
    shadow_prog_.set_int("u_poseTex", 4);
    shadow_prog_.set_int("u_weatherGear", 0);
#if defined(__EMSCRIPTEN__)
    shadow_prog_.set_int("u_fogTex", 5);
    shadow_prog_.set_int("u_prepassMode", 0);
#endif

    contact_shadow_prog_.use();
    contact_shadow_prog_.set_int("u_fogTex", 5);
    contact_shadow_prog_.set_int("u_elevTex", 6);

    fxaa_prog_.use();
    fxaa_prog_.set_int("u_sceneTex", 0);
    fsr1_prog_.use();
    fsr1_prog_.set_int("u_sceneTex", 0);
    gl::use_program(0u);

    gl::gen_buffers(1, &instance_vbo_);
    if (instance_vbo_ == 0u) {
        if (error_out != nullptr) *error_out = "failed to allocate 3D instance VBO";
        shutdown();
        return false;
    }
    instance_vbo_cap_ = 512u;
    gl::bind_buffer(gl::kArrayBuffer, instance_vbo_);
    gl::buffer_data(gl::kArrayBuffer,
                    static_cast<gl::GLsizeiptr>(instance_vbo_cap_ * sizeof(InstanceData3D)),
                    nullptr, gl::kDynamicDraw);
    gl::bind_buffer(gl::kArrayBuffer, 0u);

    static constexpr float kContactQuad[12] = {
        -1.0f, -1.0f,   1.0f,  1.0f,   1.0f, -1.0f,
        -1.0f, -1.0f,  -1.0f,  1.0f,   1.0f,  1.0f
    };
    gl::gen_vertex_arrays(1, &contact_vao_);
    gl::gen_buffers(1, &contact_vbo_);
    gl::bind_vertex_array(contact_vao_);
    gl::bind_buffer(gl::kArrayBuffer, contact_vbo_);
    gl::buffer_data(gl::kArrayBuffer, sizeof(kContactQuad), kContactQuad, gl::kStaticDraw);
    gl::enable_vertex_attrib_array(0u);
    gl::vertex_attrib_pointer(0u, 2, gl::kFloat, gl::kFalse, 0, nullptr);
    gl::bind_buffer(gl::kArrayBuffer, instance_vbo_);
    const gl::GLsizei cstride = static_cast<gl::GLsizei>(sizeof(InstanceData3D));
    gl::enable_vertex_attrib_array(5u);
    gl::vertex_attrib_pointer(5u, 4, gl::kFloat, gl::kFalse, cstride,
                              reinterpret_cast<const void*>(offsetof(InstanceData3D, x)));
    gl::vertex_attrib_divisor(5u, 1u);
    gl::enable_vertex_attrib_array(6u);
    gl::vertex_attrib_pointer(6u, 4, gl::kFloat, gl::kFalse, cstride,
                              reinterpret_cast<const void*>(offsetof(InstanceData3D, pose_row)));
    gl::vertex_attrib_divisor(6u, 1u);
    gl::enable_vertex_attrib_array(7u);
    gl::vertex_attrib_pointer(7u, 4, gl::kFloat, gl::kFalse, cstride,
                              reinterpret_cast<const void*>(offsetof(InstanceData3D, team_id)));
    gl::vertex_attrib_divisor(7u, 1u);
    gl::bind_vertex_array(0u);
    gl::bind_buffer(gl::kArrayBuffer, 0u);

    if (!tex_lib_.init(&bundle_.textures_pack())) {
        if (error_out != nullptr) *error_out = "failed to initialize 3D texture library";
        shutdown();
        return false;
    }

    if (!terrain_.init(bundle_.terrain_pack(), error_out)) {
        shutdown();
        return false;
    }

    if (!units_.init(bundle_.ants_pack(), tex_lib_, instance_vbo_, error_out)) {
        shutdown();
        return false;
    }
    units_.set_team_colors(custom_team_colors_);

    if (!items_.init(bundle_, tex_lib_, instance_vbo_)) {
        if (error_out != nullptr) *error_out = "failed to initialize 3D item renderer";
        shutdown();
        return false;
    }

    if (!vfx_.init(error_out)) {
        shutdown();
        return false;
    }

    // Always initialize the 1x1 depth-compare fallback texture so sampler2DShadow stays valid when shadows are disabled.
    init_shadow_fallback();

    gl::GLint hw_max_samples = 0;
    gl::get_integerv(gl::kMaxSamples, &hw_max_samples);
    max_msaa_samples_ = std::max<int32_t>(0, static_cast<int32_t>(hw_max_samples));

#if !defined(__EMSCRIPTEN__)
    // Shadow map is optional: if an exotic driver rejects depth-only FBO, proceed gracefully without shadows.
    // On Emscripten, shadows default OFF so shadow_fbo_ / shadow_tex_ are lazy-allocated in render_world() only when enabled.
    std::string shadow_err;
    if (!init_shadow_target(shadow_map_size_for(kDefaultGraphicsQuality, web_is_mobile_gpu()), &shadow_err)) {
        destroy_shadow_target();
    }
#endif

    web_gpu_timer_.init();
    initialized_ = true;
    return true;
}

// The hazard phases advance at 20 Hz; the fraction of a tick since the last change smooths the VFX in between.
float Renderer3D::hazard_tick_frac(const ants::sim::Grid& grid, float time_sec) {
    uint64_t key = 1469598103934665603ull;
    const auto& hz = grid.hazards();
    for (size_t i = 0; i < hz.vent_count(); ++i) {
        const auto& s = hz.vent(i);
        key = (key ^ (static_cast<uint64_t>(static_cast<uint32_t>(s.phase_tick)) |
                      (static_cast<uint64_t>(s.phase) << 32u) | (static_cast<uint64_t>(s.eruption) << 40u))) *
              1099511628211ull;
    }
    if (key != hazard_clock_key_) {
        hazard_clock_key_ = key;
        hazard_clock_t0_ = time_sec;
    }
    return std::clamp((time_sec - hazard_clock_t0_) * 20.0f, 0.0f, 0.999f);
}

void Renderer3D::shutdown() noexcept {
    initialized_ = false;
    vfx_.shutdown();
    items_.shutdown();
    units_.shutdown();
    terrain_.shutdown();
    tex_lib_.shutdown();
    destroy_shadow_target();
    destroy_scene_fbo();
    destroy_scene_msaa_fbo();
#if defined(__EMSCRIPTEN__)
    destroy_scene_fxaa_fbo();
#endif
    web_gpu_timer_.shutdown();
    pbr_prog_.destroy();
    pbr_hyper_prog_.destroy();
    active_pbr_prog_ = &pbr_prog_;
    shadow_prog_.destroy();
    contact_shadow_prog_.destroy();
    sky_prog_.destroy();
    start_sky_prog_.destroy();
    apron_prog_.destroy();
    podium_ground_prog_.destroy();
    canyon_prog_.destroy();
    volcano_prog_.destroy();
    lava_fx_prog_.destroy();
    if (gl::loaded()) {
        if (canyon_vao_) gl::delete_vertex_arrays(1, &canyon_vao_);
        if (canyon_vbo_) gl::delete_buffers(1, &canyon_vbo_);
        if (volcano_vao_) gl::delete_vertex_arrays(1, &volcano_vao_);
        if (volcano_vbo_) gl::delete_buffers(1, &volcano_vbo_);
        if (lava_fx_vao_) gl::delete_vertex_arrays(1, &lava_fx_vao_);
        if (lava_fx_vbo_) gl::delete_buffers(1, &lava_fx_vbo_);
    }
    canyon_vao_ = canyon_vbo_ = 0;
    volcano_vao_ = volcano_vbo_ = lava_fx_vao_ = lava_fx_vbo_ = 0;
    destroy_hyper_hdr_fbo();
    destroy_hyper_photo_and_debris();
    hyper_bloom_prog_.destroy();
    hyper_tone_prog_.destroy();
    hyper_post_prog_.destroy();
    hyper_debris_prog_.destroy();
    hyper_debris_shadow_prog_.destroy();
    fxaa_prog_.destroy();
    fsr1_prog_.destroy();
    web_dyn_res_.reset();
    if (gl::loaded()) {
        if (shadow_fallback_tex_ != 0u) gl::delete_textures(1, &shadow_fallback_tex_);
        if (sky_vao_ != 0u) gl::delete_vertex_arrays(1, &sky_vao_);
        if (contact_vbo_ != 0u) gl::delete_buffers(1, &contact_vbo_);
        if (contact_vao_ != 0u) gl::delete_vertex_arrays(1, &contact_vao_);
        if (instance_vbo_ != 0u) gl::delete_buffers(1, &instance_vbo_);
    }
    shadow_fallback_tex_ = 0u;
    sky_vao_ = contact_vbo_ = contact_vao_ = instance_vbo_ = 0u;
    instance_vbo_cap_ = 0u;
    combined_instances_.clear();
    vfx_data_.clear();
    storm_lightning_anchor_ = StormLightningAnchor{};
    bundle_.clear();
    shadow_valid_ = shadow_target_failed_ = false;
    failed_shadow_size_ = 0;
    last_shadow_time_sec_ = -1e9f;
    level_items_preloaded_ = level_grid_items_preloaded_ = false;
    frame_id_ = 0u;
    stats_ = Render3DStats{};
}

void Renderer3D::on_level_changed() noexcept {
    terrain_.invalidate_map();
    units_.reset_flight_tracks();
    level_items_preloaded_ = level_grid_items_preloaded_ = false;
    shadow_valid_ = false;
    shadow_static_valid_ = false;
    last_static_hash_ = 0u;
    last_shadow_cx_ = last_shadow_cz_ = -1e9f;
    last_shadow_half_ = -1.0f;
    last_shadow_match_ms_ = UINT32_MAX;
    last_shadow_time_sec_ = -1e9f;
    last_shadow_fog_ = last_shadow_grass_ = false;
    last_shadow_hud_team_ = 255u;
    last_shadow_lighting_ = LightingPreset::Day;
    last_shadow_quality_ = kDefaultGraphicsQuality;
    last_shadow_units_ = last_shadow_items_ = 0u;
    last_shadow_pose_hash_ = 0u;
#if defined(__EMSCRIPTEN__)
    shadow_dyn_valid_ = false;
    last_shadow_dyn_time_sec_ = -1e9f;
#endif
    storm_lightning_anchor_ = StormLightningAnchor{};
}

size_t Renderer3D::preload_level(const SceneLevelCache& level_cache,
                                 const ants::assets::AssetArchive* archive,
                                 const ants::sim::Grid* grid) {
    if (!initialized_) return 0u;
    const size_t loaded = items_.preload_for_level(bundle_, tex_lib_, instance_vbo_, level_cache, archive, grid);
    level_items_preloaded_ = true;
    if (grid != nullptr) level_grid_items_preloaded_ = true;
    return loaded;
}

void Renderer3D::set_team_colors(const CustomTeamColors& overrides) {
    custom_team_colors_ = overrides;
    units_.set_team_colors(overrides);
}

uint64_t Renderer3D::approx_vram_bytes() const noexcept {
    uint64_t total = terrain_.approx_vram_bytes()
                   + units_.approx_vram_bytes()
                   + items_.approx_vram_bytes()
                   + vfx_.approx_vram_bytes()
                   + tex_lib_.approx_vram_bytes()
                   + instance_vbo_cap_ * sizeof(InstanceData3D);
    if (shadow_tex_ != 0u) {
        total += static_cast<uint64_t>(shadow_map_size_) * static_cast<uint64_t>(shadow_map_size_) * 4u;
    }
    if (shadow_static_tex_ != 0u) {
        total += static_cast<uint64_t>(shadow_map_size_) * static_cast<uint64_t>(shadow_map_size_) * 4u;
    }
    total += static_cast<uint64_t>(hyper_w_) * static_cast<uint64_t>(hyper_h_) * 20u
           + static_cast<uint64_t>((hyper_w_ + 1) / 2) * static_cast<uint64_t>((hyper_h_ + 1) / 2) * 16u;
    if (hyper_upscale_fbo_ != 0u && hyper_upscale_w_ > 0 && hyper_upscale_h_ > 0) {
        total += static_cast<uint64_t>(hyper_upscale_w_) * static_cast<uint64_t>(hyper_upscale_h_) * 4u;
    }
    if (scene_fbo_ != 0u && scene_fbo_w_ > 0 && scene_fbo_h_ > 0) {
        total += static_cast<uint64_t>(scene_fbo_w_) * static_cast<uint64_t>(scene_fbo_h_) * 8u;
    }
    if (scene_msaa_fbo_ != 0u) {
        total += web_msaa_fbo_vram_bytes(scene_msaa_fbo_w_, scene_msaa_fbo_h_, scene_msaa_fbo_samples_);
    }
#if defined(__EMSCRIPTEN__)
    if (shadow_dyn_tex_ != 0u) total += web_dyn_shadow_vram_bytes();
    if (scene_fxaa_fbo_ != 0u && scene_fxaa_fbo_w_ > 0 && scene_fxaa_fbo_h_ > 0) {
        total += static_cast<uint64_t>(scene_fxaa_fbo_w_) * static_cast<uint64_t>(scene_fxaa_fbo_h_) * 4u;
    }
#endif
    return total;
}

void Renderer3D::upload_instances(size_t& items_offset_out) {
    const auto& unit_inst = units_.instances();
    const auto& item_inst = items_.instances();
    items_offset_out = unit_inst.size();
    const size_t total = items_offset_out + item_inst.size();
    combined_instances_.resize(total);
    if (!unit_inst.empty()) {
        std::memcpy(combined_instances_.data(), unit_inst.data(), unit_inst.size() * sizeof(InstanceData3D));
    }
    if (!item_inst.empty()) {
        std::memcpy(combined_instances_.data() + items_offset_out, item_inst.data(), item_inst.size() * sizeof(InstanceData3D));
    }
    if (total == 0u) return;

    gl::bind_buffer(gl::kArrayBuffer, instance_vbo_);
    // Exact-size glBufferData(GL_STREAM_DRAW) orphans cleanly per frame, eliminating ANGLE/D3D11/Metal/macOS stalls on offset-0 buffer_sub_data.
    if (total > instance_vbo_cap_) {
        instance_vbo_cap_ = std::max(total, instance_vbo_cap_ * 2u);
    }
    gl::buffer_data(gl::kArrayBuffer,
                    static_cast<gl::GLsizeiptr>(total * sizeof(InstanceData3D)),
                    combined_instances_.data(), gl::kStreamDraw);
    gl::bind_buffer(gl::kArrayBuffer, 0u);
}

void Renderer3D::bind_instance_attribs(const GlModelAsset& asset, uint32_t base_instance) {
    gl::bind_vertex_array(asset.vao());
    gl::bind_buffer(gl::kArrayBuffer, instance_vbo_);
    const gl::GLsizei istride = static_cast<gl::GLsizei>(sizeof(InstanceData3D));
    const size_t base_bytes = static_cast<size_t>(base_instance) * sizeof(InstanceData3D);
    gl::vertex_attrib_pointer(5u, 4, gl::kFloat, gl::kFalse, istride,
                              reinterpret_cast<const void*>(base_bytes + offsetof(InstanceData3D, x)));
    gl::vertex_attrib_pointer(6u, 4, gl::kFloat, gl::kFalse, istride,
                              reinterpret_cast<const void*>(base_bytes + offsetof(InstanceData3D, pose_row)));
    gl::vertex_attrib_pointer(7u, 4, gl::kFloat, gl::kFalse, istride,
                              reinterpret_cast<const void*>(base_bytes + offsetof(InstanceData3D, team_id)));
}

void Renderer3D::draw_model_pass(const GlModelAsset& asset,
                                 uint32_t base_instance,
                                 uint32_t instance_count,
                                 bool blend_pass,
                                 bool is_jello,
                                 float time_sec,
                                 uint32_t& draw_calls_io) {
    if (!asset.valid() || instance_count == 0u) return;
    if (blend_pass && !asset.has_blend()) return;

    bool any_matching = false;
    for (const GlDrawBatch& b : asset.batches()) {
        if (b.is_blend == blend_pass) {
            any_matching = true;
            break;
        }
    }
    if (!any_matching) return;

    asset.material_ubo().bind_base(kMaterialUboBinding);
    GlShaderProgram& prog = active_pbr();
    const uint32_t pose_rows = asset.pose_rows();
    prog.set_int("u_poseRows", static_cast<int32_t>(pose_rows));
    prog.set_float("u_blinkAngle", asset.eyelid_closed_angle());
    upload_eyelid_uniforms(asset);
    prog.set_vec3("u_headPivot", asset.head_pivot().data());
    if (is_jello) {
        const float w = time_sec * 4.2f;
        const float sx = std::sin(w) * 0.042f + std::sin(w * 2.13f + 0.7f) * 0.015f;
        const float sz = std::cos(w * 0.91f) * 0.036f;
        const float bulge = std::sin(w * 1.82f) * 0.025f;
        prog.set_vec4("u_jelloWobble", sx, sz, bulge, 1.0f);
    } else {
        prog.set_vec4("u_jelloWobble", 0.0f, 0.0f, 0.0f, 0.0f);
    }

    gl::active_texture(gl::kTexture4);
    gl::bind_texture(gl::kTexture2D,
                     (pose_rows > 0u && asset.pose_tex() != 0u) ? asset.pose_tex() : tex_lib_.fallback_white());

    bind_instance_attribs(asset, base_instance);
    ++stats_.instance_attrib_binds;

    for (const GlDrawBatch& b : asset.batches()) {
        if (b.is_blend != blend_pass || b.index_count == 0u) continue;
        stats_.main_triangles += static_cast<uint64_t>(b.index_count / 3u) * instance_count;
        if (b.double_sided) {
            gl::disable(gl::kCullFace);
        } else {
            gl::enable(gl::kCullFace);
            gl::cull_face(gl::kBack);
        }

        gl::draw_elements_instanced(
            gl::kTriangles,
            static_cast<gl::GLsizei>(b.index_count),
            gl::kUnsignedInt,
            reinterpret_cast<const void*>(static_cast<size_t>(b.first_index) * sizeof(uint32_t)),
            static_cast<gl::GLsizei>(instance_count));
        ++draw_calls_io;
    }
}

void Renderer3D::draw_shadow_pass(size_t items_offset,
                                  const float light_view_proj[16],
                                  bool include_grass,
                                  bool high_detail_units,
                                  ShadowPassMode mode) {
    const gl::GLuint target_fbo = (mode == ShadowPassMode::Static) ? shadow_static_fbo_ : shadow_fbo_;
    if (target_fbo == 0u || shadow_tex_ == 0u) return;

    gl::bind_framebuffer(gl::kFramebuffer, target_fbo);
    gl::viewport(0, 0, shadow_map_size_, shadow_map_size_);
    gl::disable(gl::kScissorTest);
    gl::disable(gl::kBlend);
    gl::enable(gl::kCullFace);
    gl::cull_face(gl::kBack);
    gl::enable(gl::kDepthTest);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    gl::enable(gl::kPolygonOffsetFill);
    gl::polygon_offset(1.1f, 1.5f);
    gl::color_mask(gl::kFalse, gl::kFalse, gl::kFalse, gl::kFalse);
    if (mode != ShadowPassMode::Dynamic) {  // Dynamic draws on top of the blitted static depth
        gl::clear_depth(1.0f);
        gl::clear(gl::kDepthBufferBit);
    }

    shadow_prog_.use();
    shadow_prog_.set_mat4("u_lightViewProj", light_view_proj);
#if defined(__EMSCRIPTEN__)
    shadow_prog_.set_int("u_prepassMode", 0);
#endif

    bool cull_on = true;
    auto draw_asset_shadow = [&](const GlModelAsset& asset, uint32_t base_inst, uint32_t count) {
        if (!asset.valid() || count == 0u) return;
        const uint32_t pose_rows = asset.pose_rows();
        shadow_prog_.set_int("u_poseRows", static_cast<int32_t>(pose_rows));
        shadow_prog_.set_vec3("u_headPivot", asset.head_pivot().data());
        gl::active_texture(gl::kTexture4);
        gl::bind_texture(gl::kTexture2D,
                         (pose_rows > 0u && asset.pose_tex() != 0u) ? asset.pose_tex() : tex_lib_.fallback_white());
        bind_instance_attribs(asset, base_inst);
        ++stats_.instance_attrib_binds;
        bool any_double = false;
        for (const GlDrawBatch& b : asset.batches()) {
            if (!b.is_blend && b.double_sided) { any_double = true; break; }
        }
        const bool want_cull = !any_double;
        if (want_cull != cull_on) {
            if (want_cull) { gl::enable(gl::kCullFace); gl::cull_face(gl::kBack); }
            else { gl::disable(gl::kCullFace); }
            cull_on = want_cull;
        }
        if (asset.opaque_index_count() > 0u) {
            gl::draw_elements_instanced(
                gl::kTriangles,
                static_cast<gl::GLsizei>(asset.opaque_index_count()),
                gl::kUnsignedInt,
                nullptr,
                static_cast<gl::GLsizei>(count));
            ++stats_.shadow_draw_calls;
            stats_.shadow_triangles += static_cast<uint64_t>(asset.opaque_index_count() / 3u) * count;
            return;
        }
        for (const GlDrawBatch& b : asset.batches()) {
            if (b.is_blend || b.index_count == 0u) continue;
            stats_.shadow_triangles += static_cast<uint64_t>(b.index_count / 3u) * count;
            gl::draw_elements_instanced(
                gl::kTriangles,
                static_cast<gl::GLsizei>(b.index_count),
                gl::kUnsignedInt,
                reinterpret_cast<const void*>(static_cast<size_t>(b.first_index) * sizeof(uint32_t)),
                static_cast<gl::GLsizei>(count));
            ++stats_.shadow_draw_calls;
        }
    };

#if defined(__EMSCRIPTEN__)
    if (shadow_dyn_fbo_ == 0u || shadow_dyn_tex_ == 0u) {
        for (const auto& g : units_.draw_groups()) {
            if (!high_detail_units && g.is_ambient_bug) continue;
            const GlModelAsset* shadow_model = (high_detail_units || g.shadow_asset == nullptr) ? g.asset : g.shadow_asset;
            if (shadow_model != nullptr) draw_asset_shadow(*shadow_model, g.base_instance, g.instance_count);
        }
    }
#else
    (void)high_detail_units;
    if (mode != ShadowPassMode::Static) {
        for (const auto& g : units_.draw_groups()) {
            if (g.asset != nullptr) {
                draw_asset_shadow(*g.asset, g.base_instance, g.instance_count);
            }
        }
    }
#endif
#if defined(__EMSCRIPTEN__)
    const bool skip_dyn_items = (shadow_dyn_fbo_ != 0u && shadow_dyn_tex_ != 0u);
#else
    const bool skip_dyn_items = false;
#endif
    for (const auto& g : items_.draw_groups()) {
        if (g.asset != nullptr && !g.skip_shadow && (!skip_dyn_items || !g.is_dynamic_shadow) &&
            (include_grass || !g.is_grass) &&
            (mode == ShadowPassMode::Combined || (mode == ShadowPassMode::Dynamic) == g.is_dynamic_shadow)) {
            draw_asset_shadow(*g.asset,
                              static_cast<uint32_t>(items_offset) + g.base_instance,
                              g.instance_count);
        }
    }

    if (hyperrealism_preview_) {
        // Static = pebbles, twigs, clods (never move). Dynamic = grass tufts (they sway with u_time).
        const uint32_t kind_mask = (mode == ShadowPassMode::Static) ? 0x0Bu : (mode == ShadowPassMode::Dynamic ? 0x04u : 0x0Fu);
        draw_hyper_debris_shadow(light_view_proj, last_shadow_time_sec_ > 0.0f ? last_shadow_time_sec_ : 0.0f,
                                 kind_mask, shadow_cull_rect_);
    }
    gl::disable(gl::kPolygonOffsetFill);
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    if (mode == ShadowPassMode::Static) {
        shadow_static_valid_ = true;
    } else {
        shadow_valid_ = true;
    }
}

void Renderer3D::perf_log_begin_frame() noexcept {
    if (!perf_log_.checked) {
        perf_log_.checked = true;
#if !defined(__EMSCRIPTEN__)
        const char* env = std::getenv("ANTS_PERF_LOG");
        perf_log_.enabled = env != nullptr && env[0] != '\0' && env[0] != '0';
#endif
    }
#if !defined(__EMSCRIPTEN__)
    web_gpu_timer_.set_enabled(perf_log_.enabled);
#endif
}

void Renderer3D::perf_log_end_frame(double render_cpu_ms) noexcept {
#if !defined(__EMSCRIPTEN__)
    if (!perf_log_.enabled) return;
    const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    if (perf_log_.window_start_ns == 0) perf_log_.window_start_ns = now_ns;
    perf_log_.cpu_ms_sum += render_cpu_ms;
    ++perf_log_.frames;
    const double elapsed_s = static_cast<double>(now_ns - perf_log_.window_start_ns) * 1e-9;
    if (elapsed_s < 2.0) return;
    const WebGpuTimings& t = web_gpu_timer_.timings();
    gl::GLint vram_free_kb = -1;
    gl::GLint vram_total_kb = -1;
    while (gl::get_error() != gl::kNoError) {}
    gl::get_integerv(0x9049, &vram_free_kb);   // GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX
    gl::get_integerv(0x9048, &vram_total_kb);  // GL_GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX
    if (gl::get_error() != gl::kNoError) { vram_free_kb = -1; vram_total_kb = -1; }
    const double frames = static_cast<double>(std::max(1u, perf_log_.frames));
    const double vram_used_mb = (vram_free_kb >= 0 && vram_total_kb >= 0)
        ? static_cast<double>(vram_total_kb - vram_free_kb) / 1024.0 : -1.0;
    std::fprintf(stderr,
        "[perf] fps %.1f | render-cpu %.2fms | gpu %.2fms (sh %.2f g %.2f m %.2f sky %.2f w %.2f bl %.2f v %.2f p %.2f h %.2f)"
        " | draws %u (sh %u terr %u ant %u item %u vfx %u) | tris main %.0fk shadow %.0fk | attrib-binds %u"
        " | inst ants %u items %u | shadow-rebuilt %d | vram-used %.0fMB (app-est %.0fMB)\n",
        frames / elapsed_s, perf_log_.cpu_ms_sum / frames,
        static_cast<double>(t.total_ms), static_cast<double>(t.shadow_ms), static_cast<double>(t.ground_ms),
        static_cast<double>(t.models_ms), static_cast<double>(t.sky_ms), static_cast<double>(t.water_ms),
        static_cast<double>(t.blended_ms), static_cast<double>(t.vfx_ms), static_cast<double>(t.post_ms),
        static_cast<double>(t.hud_ms),
        stats_.draw_calls, stats_.shadow_draw_calls, stats_.terrain_draw_calls, stats_.unit_draw_calls,
        stats_.item_draw_calls, stats_.vfx_draw_calls,
        static_cast<double>(stats_.main_triangles + stats_.terrain_triangles) / 1000.0,
        static_cast<double>(stats_.shadow_triangles) / 1000.0, stats_.instance_attrib_binds,
        stats_.ant_instances, stats_.item_instances, stats_.shadow_updated_this_frame ? 1 : 0,
        vram_used_mb, static_cast<double>(stats_.approx_vram_bytes) / 1048576.0);
    std::fflush(stderr);
    perf_log_.window_start_ns = now_ns;
    perf_log_.cpu_ms_sum = 0.0;
    perf_log_.frames = 0;
#else
    (void)render_cpu_ms;
#endif
}

void Renderer3D::render_world(const ants::sim::WorldState& world,
                              const ants::sim::Grid& grid,
                              const ants::assets::AssetArchive* archive,
                              const SceneLevelCache& level_cache,
                              const SceneList& scene,
                              const Render3DViewParams& view) {
    stats_ = Render3DStats{};
    if (!initialized_ || view.covered.w <= 0 || view.covered.h <= 0 ||
        view.viewport_w <= 0 || view.viewport_h <= 0 ||
        view.output_w <= 0 || view.output_h <= 0) {
        return;
    }

    ++frame_id_;
    const auto perf_cpu_t0 = std::chrono::steady_clock::now();
    perf_log_begin_frame();

    // Compute exact backing-pixel viewport (full camera view) and hard GL scissor (map_view_rect).
    const int32_t log_w = std::max(1, view.canvas_w);
    const int32_t log_h = std::max(1, view.canvas_h);
    const CanvasFit fit = CanvasLayout{log_w, log_h}.fit(view.output_w, view.output_h);

    const double view_lx0 = static_cast<double>(view.picture.x + view.view_x);
    const double view_ly0 = static_cast<double>(view.picture.y + view.view_y);
    const int32_t vp_x0 = fit.viewport.x + static_cast<int32_t>(std::floor(view_lx0 * fit.scale));
    const int32_t vp_y0 = fit.viewport.y + static_cast<int32_t>(std::floor(view_ly0 * fit.scale));
    const int32_t vp_x1 = fit.viewport.x + static_cast<int32_t>(std::floor((view_lx0 + static_cast<double>(view.viewport_w)) * fit.scale));
    const int32_t vp_y1 = fit.viewport.y + static_cast<int32_t>(std::floor((view_ly0 + static_cast<double>(view.viewport_h)) * fit.scale));
    const int32_t gl_vp_x = vp_x0;
    const int32_t gl_vp_y = view.output_h - vp_y1;
    const int32_t gl_vp_w = std::max(1, vp_x1 - vp_x0);
    const int32_t gl_vp_h = std::max(1, vp_y1 - vp_y0);

    // Scissor strictly to the full 3D map viewport (clamped inside canvas fit), so the grassy meadow
    // perimeter apron fills seamlessly outside map edges on zoomed-out / small maps without bleeding into HUD chrome.
    const int32_t sc_x0 = std::clamp(vp_x0, fit.viewport.x, fit.viewport.right());
    const int32_t sc_y0 = std::clamp(vp_y0, fit.viewport.y, fit.viewport.bottom());
    const int32_t sc_x1 = std::clamp(vp_x1, fit.viewport.x, fit.viewport.right());
    const int32_t sc_y1 = std::clamp(vp_y1, fit.viewport.y, fit.viewport.bottom());
    const int32_t sc_w = std::max(0, sc_x1 - sc_x0);
    const int32_t sc_h = std::max(0, sc_y1 - sc_y0);
    if (sc_w <= 0 || sc_h <= 0) return;

    const bool flyover = view.flyover.active;
    const float map_w = static_cast<float>(std::max<uint32_t>(1u, grid.width()));
    const float map_h = static_cast<float>(std::max<uint32_t>(1u, grid.height()));

    // Fixed 53-degree oblique orthographic Camera3D for gameplay, OR optional perspective FlyoverCamera3D for menus.
    Camera3D cam3d{};
    FlyoverFrame3D fly_frame{};
    float z = 1.0f, half_w = 15.0f, half_h = 10.0f, cx = map_w * 0.5f, cz = map_h * 0.5f;
    float min_tx = 0.0f, max_tx = map_w, min_tz = 0.0f, max_tz = map_h;
    const float* view_proj = nullptr;
    float view_dir[3]{0.0f, kSinTheta, kCosTheta};
    float cam_right[3]{1.0f, 0.0f, 0.0f};
    float cam_up[3]{0.0f, kCosTheta, -kSinTheta};
    float camera_pos[3]{cx, 20.0f * kSinTheta, cz + 20.0f * kCosTheta};
    int32_t is_ortho = Camera3D::is_ortho();

    if (flyover) {
        const float aspect = static_cast<float>(gl_vp_w) / static_cast<float>(std::max(1, gl_vp_h));
        fly_frame = build_flyover_frame(view.flyover, aspect);
        view_proj = fly_frame.view_proj.data();
        for (int i = 0; i < 3; ++i) {
            cam_right[i] = fly_frame.cam_right[i];
            cam_up[i] = fly_frame.cam_up[i];
            view_dir[i] = fly_frame.view_dir[i];
            camera_pos[i] = view.flyover.eye[i];
        }
        cx = view.flyover.target[0];
        cz = view.flyover.target[2];
        z = 1.25f;
        is_ortho = 0;
        if (grid.width() <= 128u && grid.height() <= 128u) {
            min_tx = 0.0f; max_tx = map_w; min_tz = 0.0f; max_tz = map_h;
        } else {
            const float mid_x = 0.5f * (view.flyover.eye[0] + view.flyover.target[0]);
            const float mid_z = 0.5f * (view.flyover.eye[2] + view.flyover.target[2]);
            min_tx = std::max(0.0f, mid_x - 36.0f); max_tx = std::min(map_w, mid_x + 36.0f);
            min_tz = std::max(0.0f, mid_z - 36.0f); max_tz = std::min(map_h, mid_z + 36.0f);
        }
        // Concentrate the menu shadow atlas on the focal colony. Beyond this
        // range the perspective pass already blends into atmospheric haze.
        half_w = half_h = view.flyover.start_backdrop.enabled && hyperrealism_preview_ ? 9.5f : 18.0f;
    } else {
        cam3d = Camera3D::from_2d(static_cast<double>(view.cam_x_px), static_cast<double>(view.cam_y_px),
                                  view.zoom, LayoutRect{view.view_x, view.view_y, view.viewport_w, view.viewport_h}, view.tilt);
        z = cam3d.zoom;
        half_w = static_cast<float>(cam3d.half_w_tiles); half_h = static_cast<float>(cam3d.half_h_tiles);
        cx = static_cast<float>(cam3d.center_x_tiles);   cz = static_cast<float>(cam3d.center_z_tiles);
        min_tx = cx - half_w; max_tx = cx + half_w; min_tz = cz - half_h; max_tz = cz + half_h;
        // Elevated objects on the near side project north into the view.
        const float extra = 6.0f * std::max(0.0f, cam3d.lift() - kLift);
        max_tz += extra;
        half_h += extra;
        view_proj = cam3d.vp_world.data();
        overlay_ = {cam3d, {vp_x0 - fit.viewport.x, vp_y0 - fit.viewport.y, gl_vp_w, gl_vp_h},
                    static_cast<float>(log_w) / static_cast<float>(std::max(1, fit.viewport.w)),
                    static_cast<float>(log_h) / static_cast<float>(std::max(1, fit.viewport.h))};
        const Vec3f vd = cam3d.view_dir();
        cam_up[1] = vd.z; cam_up[2] = -vd.y;
        view_dir[0] = vd.x; view_dir[1] = vd.y; view_dir[2] = vd.z;
        camera_pos[0] = cx; camera_pos[1] = 20.0f * vd.y; camera_pos[2] = cz + 20.0f * vd.z;
    }

    // 1. Sync map/fog & collect visible fog-gated 3D instances and VFX
    terrain_.sync_map_and_fog(grid, world, level_cache.tile_anim_id, level_cache.valid, view.hud_team_id);
    terrain_.prepare_visible_chunks(min_tx, max_tx, min_tz, max_tz, frame_id_, 0u, hyperrealism_preview_ && !use_glsl_es300());

    glows_.clear();
    ripples_.clear();
    carried_lunchboxes_.clear();

    if (!level_grid_items_preloaded_) {
        preload_level(level_cache, archive, &grid);
    }

    const bool is_mobile_web = web_is_mobile_gpu();
    const TerrainRenderer3D* hyper_terrain_ptr = (!use_glsl_es300() && hyperrealism_preview_) ? &terrain_ : nullptr;
    const TerrainRenderer3D* ground_terrain_ptr = (hyper_terrain_ptr != nullptr || terrain_.has_sim_elevation()) ? &terrain_ : nullptr;
    if (hyper_terrain_ptr != nullptr) ensure_hyper_debris_for_level(grid);
    units_.collect(scene, z, min_tx, max_tx, min_tz, max_tz, view.time_sec, ripples_, carried_lunchboxes_, &grid,
                   static_cast<int32_t>(view.graphics_quality), is_mobile_web, ground_terrain_ptr, !flyover);
    items_.collect(bundle_, tex_lib_, instance_vbo_, world, archive, scene, view.hud_team_id,
                   min_tx, max_tx, min_tz, max_tz, view.time_sec, carried_lunchboxes_, ground_terrain_ptr, !flyover);

    const bool is_gameplay_storm = !flyover && (view.lighting_preset == LightingPreset::Storm);
    const bool is_gameplay_snow = !flyover && (view.lighting_preset == LightingPreset::Snow);
    const StormLightningSample storm_lightning = is_gameplay_storm
        ? evaluate_storm_lightning(view.time_sec, view.storm_seed)
        : StormLightningSample{};
    const float snow_wind_gust = is_gameplay_snow
        ? std::clamp(0.5f + 0.5f * std::sin(view.time_sec * 0.43f + static_cast<float>(view.storm_seed & 255u) * 0.11f) *
                                   std::cos(view.time_sec * 0.19f + 0.7f), 0.0f, 1.0f)
        : 0.0f;
    collect_vfx_frame(scene, &world, min_tx, max_tx, min_tz, max_tz, view.time_sec,
                      &items_.fire_emitters(), &items_.spark_emitters(), vfx_data_,
                      !is_gameplay_storm && !is_gameplay_snow,
                      static_cast<int32_t>(view.graphics_quality), view.hud_team_id);
    if (is_gameplay_storm) {
        collect_storm_rain_vfx(min_tx, max_tx, min_tz, max_tz, map_w, map_h, view.time_sec,
                               static_cast<int32_t>(view.graphics_quality), storm_lightning.flash, &world, vfx_data_,
                               &storm_lightning, &storm_lightning_anchor_);
    } else {
        storm_lightning_anchor_ = StormLightningAnchor{};
        if (is_gameplay_snow) {
            collect_snow_storm_vfx(min_tx, max_tx, min_tz, max_tz, map_w, map_h, view.time_sec,
                                   static_cast<int32_t>(view.graphics_quality), snow_wind_gust, &world, vfx_data_);
        }
    }
    if (!flyover && view.tutorial_beacons != nullptr && !view.tutorial_beacons->empty()) {
        collect_tutorial_beacons_vfx(*view.tutorial_beacons, view.time_sec, vfx_data_);
    }
    if (!flyover && grid.volcano()) {
        collect_volcano_vfx(grid, &world, view.time_sec, hazard_tick_frac(grid, view.time_sec), vfx_data_);
    }
    {
        // Ground-relative collector emitters (pre-ignition starter flames / fallback walls) + Fire Ant solar beams
        // follow terrain so they never bury on plateaus/ramps; pre-collected item emitters are already world-Y.
        for (size_t i = vfx_data_.ground_fire_begin; i < vfx_data_.fire_emitters.size(); ++i) {
            FireEmitter3D& e = vfx_data_.fire_emitters[i];
            e.min_y += terrain_.sample_hyper_height(e.cx, e.cz);
        }
        for (VfxLightningBeam3D& bm : vfx_data_.lightning_beams) {
            if (bm.fog_exempt < 1.5f) continue;
            bm.y0 += terrain_.sample_hyper_height(bm.strike_x, bm.strike_z);
            bm.y1 += terrain_.sample_hyper_height(bm.x1, bm.z1);
        }
    }
    if (terrain_.has_sim_elevation()) {
        for (VfxGroundDisc3D& d : vfx_data_.alpha_discs) {
            d.y += terrain_.sample_sim_elevation(d.x, d.z);
        }
        for (VfxGroundDisc3D& d : vfx_data_.additive_discs) {
            if (d.kind == 5.0f && d.param0 == 1.0f) {
                // Follow the local ramp plane. A cliff discontinuity is not a ramp.
                float gx = 0.0f, gz = 0.0f;
                terrain_.sample_slope_gradient(d.x, d.z, gx, gz);
                d.y += terrain_.sample_hyper_height(d.x, d.z);
                if (std::hypot(gx, gz) < 1.99f) {
                    // Two signed slopes in one exact 24-bit float integer.
                    d.param1 = std::round(gx * 1024.0f) + 2048.0f +
                               (std::round(gz * 1024.0f) + 2048.0f) * 4096.0f;
                }
            } else {
                d.y += terrain_.sample_sim_elevation(d.x, d.z);
            }
        }
        for (VfxGroundDisc3D& d : vfx_data_.overlay_discs) {
            d.y += terrain_.sample_sim_elevation(d.x, d.z);
        }
        for (VfxBillboard3D& b : vfx_data_.alpha_billboards) {
            if (b.kind < 4.5f) b.y += terrain_.sample_sim_elevation(b.x, b.z);
        }
        for (VfxBillboard3D& b : vfx_data_.additive_billboards) {
            if (b.kind < 4.5f) b.y += terrain_.sample_sim_elevation(b.x, b.z);
        }
    }
    // Issue #369: cliff impact dust already carries the full terrain height (sample_hyper_height -> imp.y),
    // so collect it after the sim-elevation lift loop to avoid double-elevating elevated landings.
    if (!units_.cliff_impacts().empty()) {
        collect_cliff_impact_vfx(units_.cliff_impacts(), min_tx, max_tx, min_tz, max_tz, &world, vfx_data_);
    }
    if (!vfx_data_.fire_emitters.empty()) {
        collect_extinguisher_spray(scene, &world, ground_terrain_ptr, view.time_sec, vfx_data_);
    }
    select_top_terrain_glows(vfx_data_.glows, cx, cz, 8u, glows_);

    // Merge splash ripples with active swimmer wakes, keeping the 8 closest to camera center
    ripples_.insert(ripples_.end(), vfx_data_.ripples.begin(), vfx_data_.ripples.end());
    if (ripples_.size() > 8u) {
        std::partial_sort(ripples_.begin(), ripples_.begin() + 8, ripples_.end(),
                          [&](const WaterRipple& a, const WaterRipple& b) {
                              const float da = (a.x - cx) * (a.x - cx) + (a.z - cz) * (a.z - cz);
                              const float db = (b.x - cx) * (b.x - cx) + (b.z - cz) * (b.z - cz);
                              return da < db;
                          });
        ripples_.resize(8u);
    }

    size_t items_offset = 0u;
    upload_instances(items_offset);

    // Track match start duration to smoothly arc the sun/moon across the sky as the match progresses.
    float solar_progress = 0.0f;
    if (world.match_time_remaining_ms > 0u) {
        if (world.match_time_remaining_ms > match_start_ms_) {
            match_start_ms_ = world.match_time_remaining_ms;
        }
        const uint32_t denom = std::max<uint32_t>(match_start_ms_, 60000u);
        solar_progress = std::clamp(
            1.0f - static_cast<float>(world.match_time_remaining_ms) / static_cast<float>(denom),
            0.0f, 1.0f);
    } else if (view.time_sec > 0.0f) {
        // Gentle slow breathing cycle in menus / zero-timer showcase views
        solar_progress = 0.5f - 0.5f * std::cos(view.time_sec * 0.015f);
    }
    const bool use_start_backdrop = flyover && view.flyover.start_backdrop.enabled;
    StartBackdropMood sb_mood{};
    PbrLightingPreset preset{};
    if (use_start_backdrop) {
        sb_mood = evaluate_start_backdrop_mood(view.flyover.start_backdrop.diurnal_phase);
        preset.terrain = sb_mood.terrain;
        if (hyper_terrain_ptr != nullptr) {
            preset.terrain.shadow_strength = std::min(0.86f, preset.terrain.shadow_strength * 1.12f);
            preset.terrain.shadow_softness *= 0.78f;
        }
        std::memcpy(preset.rim_dir, sb_mood.rim_dir, sizeof(preset.rim_dir));
        std::memcpy(preset.rim_color, sb_mood.rim_color, sizeof(preset.rim_color));
        std::memcpy(preset.env_key_tint, sb_mood.env_key_tint, sizeof(preset.env_key_tint));
        std::memcpy(preset.env_fill_tint, sb_mood.env_fill_tint, sizeof(preset.env_fill_tint));
        std::memcpy(preset.env_rim_tint, sb_mood.env_rim_tint, sizeof(preset.env_rim_tint));
        std::memcpy(preset.spot_params, sb_mood.spot_params, sizeof(preset.spot_params));
        std::memcpy(preset.light_mix, sb_mood.light_mix, sizeof(preset.light_mix));
        preset.rim_boost = sb_mood.rim_boost;
    } else {
        preset = make_lighting_preset(view.lighting_preset, solar_progress);
        if (!use_glsl_es300() && hyperrealism_preview_ && view.lighting_preset == LightingPreset::Day) {
            // Phase 5.2: Raking ~33 deg afternoon sun + crisp neutral ~5800K daylight so 3D soil relief & pebbles pop!
            const float raking_az = 136.0f + 78.0f * solar_progress;
            dir_from_az_el_deg(raking_az, 33.0f, preset.terrain.key_dir);
            sync_fill_and_rim_from_key(preset, raking_az, 44.0f, 24.0f);
            set3(preset.terrain.key_color, 3.42f, 3.30f, 3.12f);
            preset.terrain.shadow_strength = 0.80f;
        }
        if (view.lighting_preset == LightingPreset::Storm) {
            // Sheet-lightning & ground-strike flashes modulate ONLY color/rim/ambient uniforms (never key_dir -> zero 4K shadow map busts!).
            const float fl = is_gameplay_storm ? storm_lightning.flash : 0.0f;
            const float gs_boost = (is_gameplay_storm && storm_lightning.is_ground_strike)
                ? (storm_lightning.bolt_intensity * 0.28f)
                : 0.0f;
            const float fl_eff = std::clamp(fl * 1.18f + gs_boost, 0.0f, 1.38f);
            const float fl_wet = std::clamp(fl * 1.12f + gs_boost * 0.65f, 0.0f, 1.0f);
            preset.terrain.key_color[0] += fl_eff * 0.56f; preset.terrain.key_color[1] += fl_eff * 0.70f; preset.terrain.key_color[2] += fl_eff * 1.00f;
            preset.terrain.fill_color[0] += fl_eff * 0.44f; preset.terrain.fill_color[1] += fl_eff * 0.56f; preset.terrain.fill_color[2] += fl_eff * 0.84f;
            preset.terrain.sky_color[0] += fl_eff * 0.58f; preset.terrain.sky_color[1] += fl_eff * 0.74f; preset.terrain.sky_color[2] += fl_eff * 1.06f;
            preset.rim_color[0] += fl_eff * 0.96f; preset.rim_color[1] += fl_eff * 1.20f; preset.rim_color[2] += fl_eff * 1.66f;
            preset.env_rim_tint[0] += fl_eff * 0.76f; preset.env_rim_tint[1] += fl_eff * 0.94f; preset.env_rim_tint[2] += fl_eff * 1.34f;
            preset.env_key_tint[0] += fl_eff * 0.36f; preset.env_key_tint[1] += fl_eff * 0.46f; preset.env_key_tint[2] += fl_eff * 0.68f;
            preset.rim_boost += fl_eff * 0.56f;
            preset.terrain.light_mix[2] += fl_eff * 0.13f;
            preset.light_mix[2] += fl_eff * 0.13f;
            set4(preset.terrain.storm_params, 1.0f, fl_wet, view.time_sec, is_gameplay_storm ? 1.0f : 0.65f);
        } else if (view.lighting_preset == LightingPreset::Snow) {
            set4(preset.terrain.snow_params, 1.0f, snow_wind_gust, view.time_sec, is_gameplay_snow ? 1.0f : 0.0f);
        }
    }
    if (!flyover && grid.volcano()) {
        // VOLCANO.LVL (#418): the sun burns dim and amber through the ash plume, the sky light turns smoky and the
        // fill becomes the caldera's red bounce light.
        const float key_tint[3] = {0.78f, 0.58f, 0.42f};
        const float sky_tint[3] = {0.52f, 0.40f, 0.34f};
        for (int i = 0; i < 3; ++i) {
            preset.terrain.key_color[i] *= key_tint[i];
            preset.terrain.sky_color[i] *= sky_tint[i];
            preset.rim_color[i] *= key_tint[i];
        }
        set3(preset.terrain.fill_color, 0.78f, 0.25f, 0.06f);
        set3(preset.terrain.ground_color, 0.30f, 0.10f, 0.04f);
    }
    preset.terrain.grid_alpha = view.show_tile_grid ? 0.30f : 0.0f;
    const int32_t weather_gear = use_start_backdrop
        ? 0
        : ((view.lighting_preset == LightingPreset::Snow)
               ? 1
               : ((view.lighting_preset == LightingPreset::Storm) ? 2 : 0));

    // 2. Camera- and sim-tick-cached, strictly fog-gated shadow depth pass (gated by quality & shadows toggle)
    const int32_t quality_int = std::clamp(static_cast<int32_t>(view.graphics_quality), 0, 3);
#if defined(__EMSCRIPTEN__)
    // Prebaked detail LUT keeps u_quality = 1 fast enough for Desktop & Mobile Web Medium while Low stays 0.
    const int32_t terrain_quality = quality_int;
#else
    const int32_t terrain_quality = (is_mobile_web && quality_int == 1) ? 0 : quality_int;
#endif
    const bool include_grass_shadows = (view.graphics_quality >= GraphicsQuality::High);
    const bool high_detail_unit_shadows = (view.graphics_quality >= GraphicsQuality::High);
    if (view.shadows_enabled) {
        const int32_t requested = shadow_map_size_for(view.graphics_quality, is_mobile_web);
        const int32_t desired_shadow_size = use_start_backdrop && hyper_terrain_ptr != nullptr
            ? std::min(requested, 2048) : requested;
        const bool failed_this_size = shadow_target_failed_ && failed_shadow_size_ == desired_shadow_size;
        if (!failed_this_size && (shadow_fbo_ == 0u || shadow_tex_ == 0u || shadow_map_size_ != desired_shadow_size)) {
            std::string shadow_err;
            if (!init_shadow_target(desired_shadow_size, &shadow_err)) {
                destroy_shadow_target();
            }
        }
#if defined(__EMSCRIPTEN__)
        if (shadow_fbo_ != 0u && shadow_tex_ != 0u && shadow_dyn_fbo_ == 0u && !shadow_dyn_failed_) {
            init_shadow_dyn_target();
        }
#endif
    }
#if defined(__EMSCRIPTEN__)
    const bool web_dyn_res_active = (view.graphics_quality >= GraphicsQuality::High) &&
                                    (web_target_w_ <= 0 || web_target_h_ <= 0) &&
                                    web_gpu_timer_.timings().supported;
    web_gpu_timer_.set_enabled(view.show_gpu_timings || web_dyn_res_active);
#else
    const bool adapt_menu = use_start_backdrop && hyper_terrain_ptr && fsr1_prog_ && view.render_scale >= 0.999f;
    web_gpu_timer_.set_enabled(perf_log_.enabled || adapt_menu);
#endif
    const float shadow_half = shadow_half_extent(half_w, half_h);
    if (view.shadows_enabled && shadow_fbo_ != 0u && shadow_tex_ != 0u) {
        const size_t unit_count = units_.instances().size();
        const size_t item_count = items_.instances().size();
        const uint64_t pose_hash = combine_shadow_pose_hashes(
            units_.shadow_pose_hash(), items_.dynamic_shadow_pose_hash());
        const bool dynamic_moved = (pose_hash != last_shadow_pose_hash_);
        const float sun_delta =
            std::fabs(preset.terrain.key_dir[0] - last_shadow_key_dir_[0]) +
            std::fabs(preset.terrain.key_dir[1] - last_shadow_key_dir_[1]) +
            std::fabs(preset.terrain.key_dir[2] - last_shadow_key_dir_[2]);
        // Stay inside the collectors' caster margins and the cached light square, even on
        // diagonal pans. Use its actual size since small zoom changes may reuse the cache.
        const float pan_dx = std::fabs(cx - last_shadow_cx_);
        const float pan_dz = std::fabs(cz - last_shadow_cz_);
        const bool within_shadow_pad = pan_dx <= kMaxShadowPanPad && pan_dz <= kMaxShadowPanPad &&
            std::hypot(half_w + pan_dx, half_h + pan_dz) + kShadowEdgeGuard <= last_shadow_half_;
        const bool is_panning = (pan_dx > 0.01f) || (pan_dz > 0.01f);
#if defined(__EMSCRIPTEN__)
        // Split WebGL2 shadows: static shadow_tex_ (props, static items, grass) stays cached while
        // within_shadow_pad is true (rebuilt only on leaving the pad); 1024^2 shadow_dyn_tex_ renders ants,
        // anthills, carried lunchboxes, and spinning power-ups every frame without baking stale shadows.
        const bool split_dyn = (shadow_dyn_fbo_ != 0u && shadow_dyn_tex_ != 0u);
        const size_t dyn_item_count = items_.dynamic_shadow_instance_count();
        const size_t static_item_count = split_dyn
            ? (item_count >= dyn_item_count ? (item_count - dyn_item_count) : 0u)
            : item_count;
        const size_t dyn_unit_count = split_dyn ? (unit_count + dyn_item_count) : unit_count;
        const float web_shadow_dt = web_shadow_cadence_for(view.graphics_quality, web_is_mobile_gpu());
        const float time_since_dyn = std::fabs(view.time_sec - last_shadow_dyn_time_sec_);
        const bool web_motion_ok = !dynamic_moved || (web_shadow_dt > 0.0f && time_since_dyn < web_shadow_dt);
        const bool static_unchanged =
            shadow_valid_ && !flyover && within_shadow_pad &&
            (is_panning || static_item_count == last_shadow_items_) &&
            world.fog_of_war_enabled == last_shadow_fog_ && view.hud_team_id == last_shadow_hud_team_ &&
            view.lighting_preset == last_shadow_lighting_ && view.graphics_quality == last_shadow_quality_ &&
            include_grass_shadows == last_shadow_grass_ && sun_delta <= 0.003f &&
            std::fabs(shadow_half - last_shadow_half_) <= 0.08f;
        const bool dyn_unchanged =
            static_unchanged && (!split_dyn || shadow_dyn_valid_) && web_motion_ok &&
            (is_panning || dyn_unit_count == last_shadow_units_);
        if (!static_unchanged || (!split_dyn && !dyn_unchanged)) {
            web_gpu_timer_.begin_frame();
            {
                WebGpuPassScope shadow_timer(web_gpu_timer_, WebGpuPass::Shadow);
                const int32_t snap_size = shadow_snap_resolution_for(shadow_map_size_, kWebDynShadowMapSize, split_dyn);
                build_shadow_light_vp(preset.terrain.key_dir, cx, cz, shadow_half, snap_size, cached_light_vp_);
                shadow_prog_.use();
                shadow_prog_.set_int("u_weatherGear", weather_gear);
                draw_shadow_pass(items_offset, cached_light_vp_, include_grass_shadows, high_detail_unit_shadows);
                if (split_dyn) draw_shadow_dyn_pass(items_offset, cached_light_vp_, high_detail_unit_shadows, weather_gear);
            }
            last_shadow_cx_ = cx; last_shadow_cz_ = cz; last_shadow_half_ = shadow_half;
            last_shadow_frame_ = frame_id_; last_shadow_match_ms_ = world.match_time_remaining_ms;
            last_shadow_time_sec_ = view.time_sec; last_shadow_dyn_time_sec_ = view.time_sec;
            last_shadow_key_dir_[0] = preset.terrain.key_dir[0];
            last_shadow_key_dir_[1] = preset.terrain.key_dir[1];
            last_shadow_key_dir_[2] = preset.terrain.key_dir[2];
            last_shadow_fog_ = world.fog_of_war_enabled; last_shadow_hud_team_ = view.hud_team_id;
            last_shadow_lighting_ = view.lighting_preset; last_shadow_quality_ = view.graphics_quality;
            last_shadow_grass_ = include_grass_shadows; last_shadow_units_ = dyn_unit_count;
            last_shadow_items_ = static_item_count; last_shadow_pose_hash_ = pose_hash;
            stats_.shadow_updated_this_frame = true;
        } else if (split_dyn && !dyn_unchanged) {
            web_gpu_timer_.begin_frame();
            {
                WebGpuPassScope shadow_timer(web_gpu_timer_, WebGpuPass::Shadow);
                draw_shadow_dyn_pass(items_offset, cached_light_vp_, high_detail_unit_shadows, weather_gear);
            }
            last_shadow_dyn_time_sec_ = view.time_sec;
            last_shadow_units_ = dyn_unit_count;
            last_shadow_pose_hash_ = pose_hash;
            stats_.shadow_updated_this_frame = true;
        }
#else
        const bool throttle_pan = is_panning && within_shadow_pad;
        const float time_since_shadow = std::fabs(view.time_sec - last_shadow_time_sec_);
        const uint32_t match_delta_ms = (world.match_time_remaining_ms > last_shadow_match_ms_)
            ? (world.match_time_remaining_ms - last_shadow_match_ms_)
            : (last_shadow_match_ms_ - world.match_time_remaining_ms);
        const bool pan_dt_ok = throttle_pan && time_since_shadow < 0.100f;
        // Throttle 4K shadow rebuilds to ~10 Hz (100 ms) during active panning inside shadow padding
        // only while visible units, anthills and spinning power-ups keep the same pose.
        const bool sim_unchanged = !dynamic_moved && ((world.match_time_remaining_ms > 0u)
            ? (last_shadow_match_ms_ != UINT32_MAX &&
               (throttle_pan ? (match_delta_ms < 100u && pan_dt_ok)
                             : (world.match_time_remaining_ms == last_shadow_match_ms_)))
            : (last_shadow_match_ms_ == 0u));
        const bool counts_unchanged =
            is_panning || (unit_count == last_shadow_units_ && item_count == last_shadow_items_);
        const bool shadow_unchanged =
            shadow_valid_ && !flyover && sim_unchanged && counts_unchanged && within_shadow_pad &&
            world.fog_of_war_enabled == last_shadow_fog_ && view.hud_team_id == last_shadow_hud_team_ &&
            view.lighting_preset == last_shadow_lighting_ && view.graphics_quality == last_shadow_quality_ &&
            include_grass_shadows == last_shadow_grass_ && sun_delta <= 0.003f &&
            std::fabs(shadow_half - last_shadow_half_) <= 0.08f;
        const bool use_static_cache = shadow_static_fbo_ != 0u && shadow_static_tex_ != 0u;
        // Light-box footprint on the ground (tiles), used to cull debris draws. The ortho box is +-shadow_half wide
        // across the sun's azimuth and stretched by 1/sin(elevation) along it.
        auto compute_shadow_cull_rect = [&]() {
            const float ky = std::max(preset.terrain.key_dir[1], 0.25f);
            const float hlen = std::max(std::hypot(preset.terrain.key_dir[0], preset.terrain.key_dir[2]), 1e-4f);
            const float hx = preset.terrain.key_dir[0] / hlen;
            const float hz = preset.terrain.key_dir[2] / hlen;
            const float ext_x = shadow_half * (std::fabs(hz) + std::fabs(hx) / ky) + 2.0f;
            const float ext_z = shadow_half * (std::fabs(hx) + std::fabs(hz) / ky) + 2.0f;
            shadow_cull_rect_[0] = cx - ext_x; shadow_cull_rect_[1] = cx + ext_x;
            shadow_cull_rect_[2] = cz - ext_z; shadow_cull_rect_[3] = cz + ext_z;
        };
        auto record_shadow_state = [&](bool full) {
            last_shadow_match_ms_ = world.match_time_remaining_ms;
            last_shadow_time_sec_ = view.time_sec;
            last_shadow_units_ = unit_count;
            last_shadow_items_ = item_count; last_shadow_pose_hash_ = pose_hash;
            last_shadow_frame_ = frame_id_;
            if (full) {
                last_shadow_cx_ = cx; last_shadow_cz_ = cz; last_shadow_half_ = shadow_half;
                last_shadow_key_dir_[0] = preset.terrain.key_dir[0];
                last_shadow_key_dir_[1] = preset.terrain.key_dir[1];
                last_shadow_key_dir_[2] = preset.terrain.key_dir[2];
                last_shadow_fog_ = world.fog_of_war_enabled; last_shadow_hud_team_ = view.hud_team_id;
                last_shadow_lighting_ = view.lighting_preset; last_shadow_quality_ = view.graphics_quality;
                last_shadow_grass_ = include_grass_shadows;
            }
        };
        if (use_static_cache) {
            // Static shadow cache: rebuild the (expensive) static map only when the sun, view box, props or terrain
            // change; every time an ant moves just blit it into the live map and overlay the dynamic casters.
            const uint64_t static_key = items_.static_shadow_hash(include_grass_shadows) ^
                (terrain_.height_revision() * UINT64_C(0x9E3779B97F4A7C15)) ^
                (hyper_debris_grid_hash_ * UINT64_C(0xD6E8FEB86659FD93)) ^
                (hyperrealism_preview_ ? UINT64_C(0xA5A5A5A5) : UINT64_C(0));
            const bool static_unchanged =
                shadow_static_valid_ && shadow_valid_ && (!flyover || use_start_backdrop) && within_shadow_pad &&
                ((!flyover && is_panning) || static_key == last_static_hash_) &&
                world.fog_of_war_enabled == last_shadow_fog_ && view.hud_team_id == last_shadow_hud_team_ &&
                view.lighting_preset == last_shadow_lighting_ && view.graphics_quality == last_shadow_quality_ &&
                include_grass_shadows == last_shadow_grass_ && sun_delta <= 0.003f &&
                std::fabs(shadow_half - last_shadow_half_) <= 0.08f;
            // A swaying canopy can move while the simulation tick and camera
            // stay fixed. Refresh only the live depth, even on a repeated pose.
            const bool canopy_advanced = view.time_sec != last_shadow_time_sec_ &&
                std::any_of(items_.draw_groups().begin(), items_.draw_groups().end(), [](const auto& group) {
                    return group.is_dynamic_shadow && group.is_canopy && !group.is_grass;
                });
            const bool dyn_counts_unchanged = is_panning || unit_count == last_shadow_units_;
            const bool overlay_needed = !static_unchanged || flyover || canopy_advanced ||
                                        !sim_unchanged || !dyn_counts_unchanged;
            if (!static_unchanged) {
                web_gpu_timer_.begin_frame();
                WebGpuPassScope shadow_timer(web_gpu_timer_, WebGpuPass::Shadow);
                build_shadow_light_vp(preset.terrain.key_dir, cx, cz, shadow_half, shadow_map_size_, cached_light_vp_);
                compute_shadow_cull_rect();
                shadow_prog_.use();
                shadow_prog_.set_int("u_weatherGear", weather_gear);
                last_shadow_time_sec_ = view.time_sec;
                draw_shadow_pass(items_offset, cached_light_vp_, include_grass_shadows, high_detail_unit_shadows,
                                 ShadowPassMode::Static);
                last_static_hash_ = static_key;
                record_shadow_state(true);
                stats_.shadow_static_rebuilt_this_frame = true;
            }
            if (overlay_needed) {
                if (static_unchanged) web_gpu_timer_.begin_frame();
                WebGpuPassScope shadow_timer(web_gpu_timer_, WebGpuPass::Shadow);
                gl::disable(gl::kScissorTest);
                gl::bind_framebuffer(gl::kReadFramebuffer, shadow_static_fbo_);
                gl::bind_framebuffer(gl::kDrawFramebuffer, shadow_fbo_);
                gl::blit_framebuffer(0, 0, shadow_map_size_, shadow_map_size_, 0, 0, shadow_map_size_, shadow_map_size_,
                                     gl::kDepthBufferBit, gl::kNearest);
                shadow_prog_.use();
                shadow_prog_.set_int("u_weatherGear", weather_gear);
                last_shadow_time_sec_ = view.time_sec;
                draw_shadow_pass(items_offset, cached_light_vp_, include_grass_shadows, high_detail_unit_shadows,
                                 ShadowPassMode::Dynamic);
                record_shadow_state(false);
                stats_.shadow_updated_this_frame = true;
            }
        } else if (!shadow_unchanged) {
            web_gpu_timer_.begin_frame();
            {
                WebGpuPassScope shadow_timer(web_gpu_timer_, WebGpuPass::Shadow);
                build_shadow_light_vp(preset.terrain.key_dir, cx, cz, shadow_half, shadow_map_size_, cached_light_vp_);
                compute_shadow_cull_rect();
                shadow_prog_.use();
                shadow_prog_.set_int("u_weatherGear", weather_gear);
                last_shadow_time_sec_ = view.time_sec;
                draw_shadow_pass(items_offset, cached_light_vp_, include_grass_shadows, high_detail_unit_shadows);
            }
            record_shadow_state(true);
            stats_.shadow_updated_this_frame = true;
        }
#endif
    }

    // 3. Configure main viewport & hard GL scissor (or lazy offscreen scene FBO / WebGL2 MSAA FBO)
    if (!stats_.shadow_updated_this_frame) web_gpu_timer_.begin_frame();
#if !defined(__EMSCRIPTEN__)
    float req_render_scale = std::isfinite(view.render_scale) ? std::clamp(view.render_scale, 0.5f, 1.0f) : 1.0f;
    if (adapt_menu) {
        // The flyover timer ends before the full-resolution lobby and menu draw.
        // Reserve 6 ms for them in the shared controller's 14 ms GPU budget.
        const auto& timing = web_gpu_timer_.timings();
        req_render_scale = web_dyn_res_.update(timing.total_ms + 6.0f, timing.valid);
    } else {
        web_dyn_res_.reset();
    }
    const int32_t scaled_vp_w = (req_render_scale < 0.999f)
        ? std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(gl_vp_w) * static_cast<double>(req_render_scale))), 64, gl_vp_w)
        : gl_vp_w;
    const int32_t scaled_vp_h = (req_render_scale < 0.999f)
        ? std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(gl_vp_h) * static_cast<double>(req_render_scale))), 64, gl_vp_h)
        : gl_vp_h;
#else
    const int32_t scaled_vp_w = gl_vp_w;
    const int32_t scaled_vp_h = gl_vp_h;
#endif
    const bool hyper = !use_glsl_es300() && hyperrealism_preview_ && ensure_hyper_hdr_fbo(scaled_vp_w, scaled_vp_h);
    hyper_active_ = hyper;
    bool use_scene_fbo = false;
    bool use_scene_msaa_fbo = false;
    int32_t scene_render_w = hyper ? scaled_vp_w : gl_vp_w;
    int32_t scene_render_h = hyper ? scaled_vp_h : gl_vp_h;
#if defined(__EMSCRIPTEN__)
    {
        const bool is_mobile = web_is_mobile_gpu();
        if (view.graphics_quality != last_web_dyn_quality_) {
            web_dyn_res_.reset();
            last_web_dyn_quality_ = view.graphics_quality;
        }
        const float dyn_scale = web_dyn_res_active
            ? web_dyn_res_.update(web_gpu_timer_.timings().total_ms, web_gpu_timer_.timings().valid)
            : 1.0f;
        const SceneFboTarget fbo = compute_web_scaled_fbo_target(
            gl_vp_w, gl_vp_h, view.output_w, view.output_h,
            view.graphics_quality, is_mobile, web_target_w_, web_target_h_,
            dyn_scale, web_gpu_timer_.timings().supported);
        const uint64_t cur_msaa_bytes = (scene_msaa_fbo_ != 0u)
            ? web_msaa_fbo_vram_bytes(scene_msaa_fbo_w_, scene_msaa_fbo_h_, scene_msaa_fbo_samples_) : 0ull;
        const uint64_t non_msaa_vram = approx_vram_bytes() - cur_msaa_bytes;
        const int32_t msaa_samples = web_msaa_samples_for_vram_budget(
            static_cast<uint8_t>(view.graphics_quality), is_mobile,
            fbo.width, fbo.height, max_msaa_samples_, non_msaa_vram);
        if (msaa_samples >= 2 && ensure_scene_msaa_fbo(fbo.width, fbo.height, msaa_samples)) {
            use_scene_msaa_fbo = true;
            scene_render_w = fbo.width;
            scene_render_h = fbo.height;
            if (scene_fbo_ != 0u) destroy_scene_fbo();
        } else {
            if (scene_msaa_fbo_ != 0u) destroy_scene_msaa_fbo();
            if (fbo.use_fbo || web_use_fxaa_for(view.graphics_quality)) {
                if (ensure_scene_fbo(fbo.width, fbo.height)) {
                    use_scene_fbo = true;
                    scene_render_w = fbo.width;
                    scene_render_h = fbo.height;
                }
            } else if (scene_fbo_ != 0u) {
                destroy_scene_fbo();
            }
        }
    }
#elif defined(__APPLE__)
    {
        const int64_t vp_pixels = static_cast<int64_t>(gl_vp_w) * static_cast<int64_t>(gl_vp_h);
        int64_t pixel_budget = 0;  // 0 = bypass scene_fbo_ (render directly to full-res FBO 0 with MSAA)
        switch (view.graphics_quality) {
            case GraphicsQuality::Low:    pixel_budget = 1200000; break;
            case GraphicsQuality::Medium: pixel_budget = 1750000; break;
            case GraphicsQuality::High:   pixel_budget = 2400000; break;
            case GraphicsQuality::Ultra:  pixel_budget = 0; break;
        }
        if (!hyper && pixel_budget > 0 && vp_pixels > pixel_budget) {
            const double scale = std::sqrt(static_cast<double>(pixel_budget) / static_cast<double>(vp_pixels));
            const int32_t target_w = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(gl_vp_w) * scale)), 64, gl_vp_w);
            const int32_t target_h = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(gl_vp_h) * scale)), 64, gl_vp_h);
            if (ensure_scene_fbo(target_w, target_h)) {
                use_scene_fbo = true;
                scene_render_w = target_w;
                scene_render_h = target_h;
            }
        }
    }
#endif
#if !defined(__EMSCRIPTEN__)
    if (!hyper && !use_scene_fbo && (scaled_vp_w < gl_vp_w || scaled_vp_h < gl_vp_h)) {
        if (ensure_scene_fbo(scaled_vp_w, scaled_vp_h)) {
            use_scene_fbo = true;
            scene_render_w = scaled_vp_w;
            scene_render_h = scaled_vp_h;
        }
    }
#endif
    if (hyper || use_scene_msaa_fbo || use_scene_fbo) {
        gl::bind_framebuffer(gl::kFramebuffer, hyper ? hyper_fbo_ : (use_scene_msaa_fbo ? scene_msaa_fbo_ : scene_fbo_));
        gl::viewport(0, 0, scene_render_w, scene_render_h);
        gl::enable(gl::kScissorTest);
        gl::scissor(0, 0, scene_render_w, scene_render_h);
        gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
        gl::depth_mask(gl::kTrue);
        gl::clear_color(0.0f, 0.0f, 0.0f, 1.0f);
        gl::clear_depth(1.0f);
        gl::clear(gl::kColorBufferBit | gl::kDepthBufferBit);
    } else {
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
        gl::viewport(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
        gl::enable(gl::kScissorTest);
        gl::scissor(sc_x0, view.output_h - sc_y1, sc_w, sc_h);
        gl::clear_depth(1.0f);
        gl::clear(gl::kDepthBufferBit);
    }

    gl::enable(gl::kDepthTest);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);

    const float shadow_texel = 1.0f / static_cast<float>(std::max(1, shadow_map_size_));
    const float shadow_res_scale = static_cast<float>(std::max(1, shadow_map_size_)) / 2048.0f;
    preset.terrain.shadow_softness = 1.0f + std::max(0.0f, preset.terrain.shadow_softness - 1.0f) * shadow_res_scale;
    const float contact_shadow_alpha = std::clamp(0.20f + 0.21f * preset.terrain.shadow_strength, 0.24f, 0.36f);
    const bool use_shadow = view.shadows_enabled && shadow_valid_ && shadow_tex_ != 0u;
    const gl::GLuint shadow_bind_tex = use_shadow
        ? shadow_tex_
        : (shadow_fallback_tex_ != 0u ? shadow_fallback_tex_ : tex_lib_.fallback_white());
#if defined(__EMSCRIPTEN__)
    const bool use_shadow_dyn = use_shadow && shadow_dyn_valid_ && shadow_dyn_tex_ != 0u;
    const float shadow_dyn_texel = 1.0f / static_cast<float>(kWebDynShadowMapSize);
    const gl::GLuint shadow_dyn_bind_tex = use_shadow_dyn
        ? shadow_dyn_tex_
        : (shadow_fallback_tex_ != 0u ? shadow_fallback_tex_ : tex_lib_.fallback_white());
#else
    const bool use_shadow_dyn = false;
    const float shadow_dyn_texel = 1.0f / static_cast<float>(kWebDynShadowMapSize);
    const gl::GLuint shadow_dyn_bind_tex = 0u;
#endif
    const bool fog_enabled = world.fog_of_war_enabled;
    const gl::GLuint fog_tex = terrain_.fog_tex() != 0u ? terrain_.fog_tex() : tex_lib_.fallback_white();

    TerrainFlyoverParams terrain_fly{};
    constexpr float kSkyMistRgb[3]{0.76f, 0.86f, 0.95f};
    if (flyover) {
        terrain_fly.active = true;
        for (int i = 0; i < 3; ++i) {
            terrain_fly.camera_pos[i] = camera_pos[i];
            terrain_fly.fog_color[i] = use_start_backdrop
                ? sb_mood.fog_color_srgb[i]
                : (view.flyover.fog_color[i] * 0.62f + kSkyMistRgb[i] * 0.38f);
        }
        terrain_fly.fog_start = view.flyover.fog_start;
        terrain_fly.fog_end = view.flyover.fog_end;
        terrain_fly.edge_fade_tiles = view.flyover.edge_fade_tiles;
    }
    const TerrainFlyoverParams* fly_ptr = flyover ? &terrain_fly : nullptr;
    const float fly_fog4[4]{
        flyover ? terrain_fly.fog_color[0] : 0.0f,
        flyover ? terrain_fly.fog_color[1] : 0.0f,
        flyover ? terrain_fly.fog_color[2] : 0.0f,
        flyover ? 1.0f : 0.0f,
    };
    const float fly_dist3[3]{
        flyover ? view.flyover.fog_start : 18.0f,
        flyover ? view.flyover.fog_end : 48.0f,
        flyover ? view.flyover.edge_fade_tiles : 5.5f,
    };

    // 5. Shared PBR program setup (binds texture arrays ONCE per pass!)
#if !defined(__EMSCRIPTEN__)
    const bool use_hyper_pbr = hyper && !fog_enabled && static_cast<bool>(pbr_hyper_prog_);
#else
    const bool use_hyper_pbr = false;
#endif
    const auto setup_pbr_program = [&]() {
        active_pbr_prog_ = use_hyper_pbr ? &pbr_hyper_prog_ : &pbr_prog_;
        GlShaderProgram& prog = active_pbr();
        prog.use();
        prog.set_int("u_hyperrealism", hyper ? 1 : 0);
#if !defined(__EMSCRIPTEN__)
        if (hyper) prog.set_float("u_waterY", kHyperWaterY);
#endif
        bind_hyper_pbr_extras(hyper, view.time_sec);
        prog.set_mat4("u_viewProj", view_proj);
        prog.set_mat4("u_lightViewProj", cached_light_vp_);
        prog.set_vec3("u_cameraPos", camera_pos);
        prog.set_vec3("u_viewDir", view_dir);
        prog.set_vec3("u_keyDir", preset.terrain.key_dir);
        prog.set_vec3("u_fillDir", preset.terrain.fill_dir);
        prog.set_vec3("u_rimDir", preset.rim_dir);
        prog.set_vec3("u_skyColor", preset.terrain.sky_color);
        prog.set_vec3("u_groundColor", preset.terrain.ground_color);
        prog.set_vec3("u_keyColor", preset.terrain.key_color);
        prog.set_vec3("u_fillColor", preset.terrain.fill_color);
        prog.set_vec3("u_rimColor", preset.rim_color);
        prog.set_vec3("u_envKeyTint", preset.env_key_tint);
        prog.set_vec3("u_envFillTint", preset.env_fill_tint);
        prog.set_vec3("u_envRimTint", preset.env_rim_tint);
        prog.set_vec3("u_spotParams", preset.spot_params);
        prog.set_vec4("u_lightMix", preset.light_mix[0], preset.light_mix[1], preset.light_mix[2], preset.light_mix[3]);
        prog.set_float("u_rimBoost", preset.rim_boost);
        prog.set_float("u_shadowTexel", shadow_texel);
        prog.set_float("u_shadowStrength", preset.terrain.shadow_strength);
        prog.set_float("u_shadowSoftness", preset.terrain.shadow_softness);
        prog.set_int("u_isOrtho", is_ortho);
        prog.set_int("u_useShadowMap", use_shadow ? 1 : 0);
        prog.set_int("u_quality", quality_int);
        prog.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        prog.set_vec2("u_mapSize", map_w, map_h);
        prog.set_vec4("u_flyoverFog", fly_fog4);
        prog.set_vec3("u_flyoverFogDist", fly_dist3);
        prog.set_vec4("u_stormParams", preset.terrain.storm_params);
        prog.set_vec4("u_snowParams", preset.terrain.snow_params);
        prog.set_int("u_weatherGear", weather_gear);

        units_.team_ubo().bind_base(kTeamUboBinding);
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2DArray, tex_lib_.base_array());
        gl::active_texture(gl::kTexture1);
        gl::bind_texture(gl::kTexture2DArray, tex_lib_.normal_array());
        gl::active_texture(gl::kTexture2);
        gl::bind_texture(gl::kTexture2DArray, tex_lib_.mr_array());
        gl::active_texture(gl::kTexture3);
        gl::bind_texture(gl::kTexture2D, shadow_bind_tex);
        gl::active_texture(gl::kTexture5);
        gl::bind_texture(gl::kTexture2D, fog_tex);
#if defined(__EMSCRIPTEN__)
        prog.set_float("u_shadowDynTexel", shadow_dyn_texel);
        prog.set_int("u_useShadowDynMap", use_shadow_dyn ? 1 : 0);
        gl::active_texture(gl::kTexture6);
        gl::bind_texture(gl::kTexture2D, shadow_dyn_bind_tex);
#endif
    };

    // 6. Opaque 3D Items + Power-Ups (top prop layer under ants) + Opaque 3D Ants
    const auto draw_opaque_models = [&]() {
    if (!items_.draw_groups().empty() || !units_.draw_groups().empty()) {
        WebGpuPassScope models_timer(web_gpu_timer_, WebGpuPass::Models);
        gl::disable(gl::kBlend);
        gl::enable(gl::kDepthTest);
        gl::depth_mask(gl::kTrue);
#if defined(__EMSCRIPTEN__)
        gl::depth_func(gl::kLequal);
#else
        gl::depth_func(gl::kLess);
#endif
        setup_pbr_program();
#if !defined(__EMSCRIPTEN__)
        if (use_hyper_pbr) gl::enable(gl::kClipDistance0);
#endif

        // 6a. Ground/static props & structures (bolts, food, hills, grass, bombs, firewall, lunchboxes)
        bool has_powerups = false;
        bool has_canopy = false;
        for (const auto& g : items_.draw_groups()) {
            if (g.asset == nullptr || g.main_instance_count == 0u) continue;
            if (g.is_powerup) {
                has_powerups = true;
                continue;
            }
            if (g.is_canopy) {
                has_canopy = true;
                continue;
            }
            draw_model_pass(*g.asset, static_cast<uint32_t>(items_offset) + g.base_instance,
                            g.main_instance_count, false, g.is_jello, view.time_sec, stats_.item_draw_calls);
        }

        // 6b. Power-ups: punch a far-plane depth hole strictly over the LOW 6a ground props (bolts, screws, pebbles,
        // flat food), then render at real depth so power-ups sit cleanly above them. Everything tall (grass, flowers,
        // rocks, toys; see ItemsRenderer3D::is_overhead_prop) skipped 6a and is drawn in 6d, so the hole can never
        // erase it and a power-up can never be drawn over a tuft or prop that stands in front of it.
        if (has_powerups) {
            gl::color_mask(gl::kFalse, gl::kFalse, gl::kFalse, gl::kFalse);
            gl::depth_mask(gl::kTrue);
            gl::depth_func(gl::kAlways);
            gl::depth_range(1.0f, 1.0f);
            uint32_t punch_draws = 0u;
            for (const auto& g : items_.draw_groups()) {
                if (g.asset != nullptr && g.is_powerup && g.main_instance_count > 0u) {
                    draw_model_pass(*g.asset, static_cast<uint32_t>(items_offset) + g.base_instance,
                                    g.main_instance_count, false, g.is_jello, view.time_sec, punch_draws);
                }
            }
            gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
#if defined(__EMSCRIPTEN__)
            gl::depth_func(gl::kLequal);
#else
            gl::depth_func(gl::kLess);
#endif
            gl::depth_range(0.0f, 1.0f);
            for (const auto& g : items_.draw_groups()) {
                if (g.asset != nullptr && g.is_powerup && g.main_instance_count > 0u) {
                    draw_model_pass(*g.asset, static_cast<uint32_t>(items_offset) + g.base_instance,
                                    g.main_instance_count, false, g.is_jello, view.time_sec, stats_.item_draw_calls);
                }
            }
        }

        // 6c. Opaque 3D Ants (win depth over power-ups while occluding normally against hills/walls;
        //     zero static-prop snow frost dusting so living ants' helmets, flippers & class gear stay vivid)
        if (!units_.draw_groups().empty()) {
            active_pbr().set_vec4("u_snowParams", 0.0f, preset.terrain.snow_params[1],
                                  preset.terrain.snow_params[2], preset.terrain.snow_params[3]);
            for (const auto& g : units_.draw_groups()) {
                if (g.asset != nullptr && g.main_instance_count > 0u) {
                    draw_model_pass(*g.asset, g.base_instance, g.main_instance_count, false, false, view.time_sec, stats_.unit_draw_calls);
                }
            }
        }

        // 6d. Tall overhead props (all grass, flowers, clovers, mushrooms, tall plants, rocks and big toys) with
        //     normal GL_LESS depth so they occlude ground power-ups & ants standing behind or beneath them like a
        //     true 3D canopy while stems sort naturally.
        if (has_canopy) {
            active_pbr().set_vec4("u_snowParams", preset.terrain.snow_params);
            for (const auto& g : items_.draw_groups()) {
                if (g.asset != nullptr && g.is_canopy && g.main_instance_count > 0u) {
                    draw_model_pass(*g.asset, static_cast<uint32_t>(items_offset) + g.base_instance,
                                    g.main_instance_count, false, g.is_jello, view.time_sec, stats_.item_draw_calls);
                }
            }
        }
#if defined(__EMSCRIPTEN__)
        gl::depth_func(gl::kLess);
#else
        if (use_hyper_pbr) gl::disable(gl::kClipDistance0);
#endif
        active_pbr_prog_ = &pbr_prog_;
    }
    };

#if !defined(__EMSCRIPTEN__)
    // Desktop early-Z: the opaque props, power-ups, ants and canopy are depth-written before the terrain, whose heavy
    // procedural shader then only runs on ground fragments that survive the depth test.
    draw_opaque_models();
#endif

    // 4. Early-Z depth prepass (WebGL2; desktop draws all opaque models + debris first instead) + Terrain Pass 0 (opaque land Y=0) + Pass 1 (pond bed) + outer meadow apron
    web_gpu_timer_.begin_pass(WebGpuPass::Ground);
#if defined(__EMSCRIPTEN__)
    draw_earlyz_prepass(items_offset, view_proj, weather_gear, fog_enabled, fog_tex, map_w, map_h);
#endif
    if (hyper) {
        // Opaque debris is drawn before the (expensive) terrain shader so early-Z rejects covered ground fragments.
        float debris_rect[4]{min_tx - 1.0f, max_tx + 1.0f, min_tz - 1.0f, max_tz + 1.0f};
        if (use_start_backdrop) {
            // Beyond the focus range individual pebbles are subpixel.
            debris_rect[0] = camera_pos[0] - 24.0f;
            debris_rect[1] = camera_pos[0] + 24.0f;
            debris_rect[2] = camera_pos[2] - 24.0f;
            debris_rect[3] = camera_pos[2] + 24.0f;
        }
        draw_hyper_debris(view_proj, cached_light_vp_, camera_pos, preset.terrain.key_dir, preset.terrain.key_color,
                          preset.terrain.fill_dir, preset.terrain.fill_color, preset.terrain.sky_color,
                          preset.terrain.ground_color, shadow_texel, preset.terrain.shadow_strength,
                          use_shadow, shadow_bind_tex, view.time_sec, debris_rect);
    }
    bind_hyper_terrain_textures(hyper);
    const bool has_photo = hyper && hyper_photo_albedo_ != 0u && hyper_photo_normal_ != 0u && hyper_photo_rh_ != 0u;
    const bool has_hdri = hyper && hyper_hdri_tex_ != 0u;
    stats_.terrain_draw_calls += terrain_.draw_pass(
        0, view_proj, cached_light_vp_, view_dir, preset.terrain, shadow_bind_tex, shadow_texel, use_shadow,
        fog_enabled, view.time_sec, glows_, ripples_, fly_ptr, terrain_quality, shadow_dyn_bind_tex, shadow_dyn_texel, use_shadow_dyn, hyper, has_photo, has_hdri);
    stats_.terrain_draw_calls += terrain_.draw_pass(
        1, view_proj, cached_light_vp_, view_dir, preset.terrain, shadow_bind_tex, shadow_texel, use_shadow,
        fog_enabled, view.time_sec, glows_, ripples_, fly_ptr, terrain_quality, shadow_dyn_bind_tex, shadow_dyn_texel, use_shadow_dyn, hyper, has_photo, has_hdri);

    if (grid.canyon() && grid.volcano()) {
        // VOLCANO.LVL (#418): molten caldera, basalt cliffs, iron decks and vent cones; then the hazard decals.
        if (!volcano_vao_) {
            const auto mesh = volcano_mesh();
            volcano_count_ = static_cast<gl::GLsizei>(mesh.size());
            gl::gen_vertex_arrays(1, &volcano_vao_);
            gl::gen_buffers(1, &volcano_vbo_);
            gl::bind_vertex_array(volcano_vao_);
            gl::bind_buffer(gl::kArrayBuffer, volcano_vbo_);
            gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(mesh.size() * sizeof(CanyonVertex)),
                            mesh.data(), gl::kStaticDraw);
            for (unsigned a = 0; a < 2; ++a) {
                gl::enable_vertex_attrib_array(a);
                gl::vertex_attrib_pointer(a, 3, gl::kFloat, gl::kFalse, sizeof(CanyonVertex),
                                          reinterpret_cast<const void*>(a * 3u * sizeof(float)));
            }
        }
        const float tick_frac = hazard_tick_frac(grid, view.time_sec);
        gl::disable(gl::kCullFace);
        gl::disable(gl::kBlend);
        gl::enable(gl::kDepthTest);
        gl::depth_mask(gl::kTrue);
        gl::depth_func(gl::kLess);
        volcano_prog_.use();
        volcano_prog_.set_mat4("u_viewProj", view_proj);
        volcano_prog_.set_int("u_fog", 4);
        volcano_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        volcano_prog_.set_float("u_time", view.time_sec);
        const auto& decks = grid.platforms();
        volcano_prog_.set_vec3("u_decks", static_cast<float>(decks[0].x256)/256.0f,
                               static_cast<float>(decks[1].x256)/256.0f, static_cast<float>(decks[2].x256)/256.0f);
        float vents[16]{};
        const auto& hz = grid.hazards();
        for (size_t i = 0; i < hz.vent_count() && i < 4u; ++i) {
            const auto& st = hz.vent(i);
            const float u = std::clamp((static_cast<float>(st.phase_tick) + tick_frac) /
                                       static_cast<float>(std::max(1, st.phase_length)), 0.0f, 1.0f);
            float heat = 0.0f;
            if (st.phase == sim::HazardPhase::Warning) heat = u * u * (3.0f - 2.0f * u);
            else if (st.phase == sim::HazardPhase::Erupting) heat = 1.0f;
            else if (st.phase == sim::HazardPhase::ActiveLava) heat = 0.6f * (1.0f - u);
            vents[i * 4u + 0u] = static_cast<float>(hz.vent_layout(i).cone.x) + 1.0f;
            vents[i * 4u + 1u] = static_cast<float>(hz.vent_layout(i).cone.y) + 1.0f;
            vents[i * 4u + 2u] = heat;
        }
        volcano_prog_.set_vec4_array("u_vents", 4, vents);
        gl::bind_vertex_array(volcano_vao_);
        gl::draw_arrays(gl::kTriangles, 0, volcano_count_);
        ++stats_.terrain_draw_calls;

        std::vector<LavaFxVertex> fx;
        build_lava_fx(grid, tick_frac, fx);
        if (!fx.empty()) {
            if (!lava_fx_vao_) {
                gl::gen_vertex_arrays(1, &lava_fx_vao_);
                gl::gen_buffers(1, &lava_fx_vbo_);
                gl::bind_vertex_array(lava_fx_vao_);
                gl::bind_buffer(gl::kArrayBuffer, lava_fx_vbo_);
                const gl::GLint sizes[3] = {3, 4, 1};
                size_t offset = 0;
                for (unsigned a = 0; a < 3; ++a) {
                    gl::enable_vertex_attrib_array(a);
                    gl::vertex_attrib_pointer(a, sizes[a], gl::kFloat, gl::kFalse, sizeof(LavaFxVertex),
                                              reinterpret_cast<const void*>(offset));
                    offset += static_cast<size_t>(sizes[a]) * sizeof(float);
                }
            }
            gl::bind_vertex_array(lava_fx_vao_);
            gl::bind_buffer(gl::kArrayBuffer, lava_fx_vbo_);
            gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(fx.size() * sizeof(LavaFxVertex)),
                            fx.data(), gl::kDynamicDraw);
            gl::enable(gl::kBlend);
            gl::blend_func_separate(gl::kOne, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::depth_mask(gl::kFalse);
            lava_fx_prog_.use();
            lava_fx_prog_.set_mat4("u_viewProj", view_proj);
            lava_fx_prog_.set_float("u_time", view.time_sec);
            lava_fx_prog_.set_int("u_fog", 4);
            lava_fx_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
            gl::draw_arrays(gl::kTriangles, 0, static_cast<gl::GLsizei>(fx.size()));
            ++stats_.terrain_draw_calls;
            gl::depth_mask(gl::kTrue);
            gl::disable(gl::kBlend);
        }
    } else if (grid.canyon()) {
        if (!canyon_vao_) {
            const auto mesh = canyon_mesh();
            canyon_count_ = static_cast<gl::GLsizei>(mesh.size());
            gl::gen_vertex_arrays(1, &canyon_vao_);
            gl::gen_buffers(1, &canyon_vbo_);
            gl::bind_vertex_array(canyon_vao_);
            gl::bind_buffer(gl::kArrayBuffer, canyon_vbo_);
            gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(mesh.size() * sizeof(CanyonVertex)),
                            mesh.data(), gl::kStaticDraw);
            for (unsigned a = 0; a < 2; ++a) {
                gl::enable_vertex_attrib_array(a);
                gl::vertex_attrib_pointer(a, 3, gl::kFloat, gl::kFalse, sizeof(CanyonVertex),
                                          reinterpret_cast<const void*>(a * 3u * sizeof(float)));
            }
        }
        gl::disable(gl::kCullFace);
        gl::disable(gl::kBlend);
        gl::enable(gl::kDepthTest);
        gl::depth_mask(gl::kTrue);
        gl::depth_func(gl::kLess);
        canyon_prog_.use();
        canyon_prog_.set_mat4("u_viewProj", view_proj);
        canyon_prog_.set_int("u_photo", has_photo ? 8 : 6);
        canyon_prog_.set_int("u_photos", has_photo ? 1 : 0);
        canyon_prog_.set_int("u_fog", 4);
        canyon_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        const auto& decks = grid.platforms();
        canyon_prog_.set_vec3("u_decks", static_cast<float>(decks[0].x256)/256.0f,
                              static_cast<float>(decks[1].x256)/256.0f, static_cast<float>(decks[2].x256)/256.0f);
        gl::bind_vertex_array(canyon_vao_);
        gl::draw_arrays(gl::kTriangles, 0, canyon_count_);
        ++stats_.terrain_draw_calls;
    }

    // Keep the near lawn solid. Move the distant edge in from beyond the
    // visible ground continuously as the camera lowers toward the hedge.
    const float horizon = !flyover && sky_prog_ && cam3d.pitch.sine < 0.42f
        ? 10.0f + 0.5f / (0.42f - cam3d.pitch.sine) : 0.0f;
    auto draw_meadow_apron = [&](float span_tiles, bool alpha_feather) {
        if (!apron_prog_ || sky_vao_ == 0u) return;
        if (alpha_feather) {
            gl::enable(gl::kBlend);
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::depth_mask(gl::kFalse);
        } else {
            gl::disable(gl::kBlend);
            gl::depth_mask(gl::kTrue);
        }
        gl::enable(gl::kDepthTest);
        gl::depth_func(gl::kLess);
        gl::disable(gl::kCullFace);
        apron_prog_.use();
        apron_prog_.set_int("u_hyperrealism", hyper ? 1 : 0);
        apron_prog_.set_int("u_volcano", grid.volcano() ? 1 : 0);
        apron_prog_.set_mat4("u_viewProj", view_proj);
        apron_prog_.set_vec2("u_mapSize", map_w, map_h);
        apron_prog_.set_float("u_apronSpan", span_tiles);
        apron_prog_.set_float("u_groundLift", flyover ? 0.0f : cam3d.lift());
        apron_prog_.set_float("u_horizon", horizon);
        apron_prog_.set_float("u_time", view.time_sec);
        apron_prog_.set_vec3("u_cameraPos", camera_pos);
        apron_prog_.set_vec4("u_flyoverFog", fly_fog4);
        apron_prog_.set_vec3("u_flyoverFogDist", fly_dist3);
        apron_prog_.set_vec3("u_keyDir", preset.terrain.key_dir);
        apron_prog_.set_vec3("u_fillDir", preset.terrain.fill_dir);
        apron_prog_.set_vec3("u_keyColor", preset.terrain.key_color);
        apron_prog_.set_vec3("u_fillColor", preset.terrain.fill_color);
        apron_prog_.set_vec3("u_skyColor", preset.terrain.sky_color);
        apron_prog_.set_vec4("u_lightMix", preset.terrain.light_mix);
        apron_prog_.set_vec4("u_snowParams", preset.terrain.snow_params);
        gl::bind_vertex_array(sky_vao_);
        // Terrain leaves the repeating detail LUT on unit 6 and optional grass photos on 8.
        apron_prog_.set_int("u_turf", has_photo ? 8 : 6);
        apron_prog_.set_int("u_photo", has_photo ? 1 : 0);
        const bool scenic = alpha_feather && use_start_backdrop && hyper;
        if (alpha_feather && !scenic) {
            gl::draw_arrays(gl::kTriangles, 0, 24);
        } else {
            apron_prog_.set_int("u_vista", 1);
            // Each side carries a 96 x 32 lawn strip and one 32 x 32 corner.
            gl::draw_arrays_instanced(gl::kTriangles, 0, 128 * 32 * 6, 4);

            // Projected bounds are axis aligned. Submit only visible one-tile sections plus
            // padding for the widest crowns and their vertical lift at the screen margins.
            const auto draw_side = [&](int side, float lo, float hi, float length) {
                // A 22-tile hedge plus jitter spans up to 23 sections past
                // either end. Bending the arc pulls anchors inward by up to 7.
                constexpr float extent = 23.0f;
                const float start = std::floor(lo - 4.0f);
                const float stop = std::ceil(hi + 8.0f);
                const float first = std::max(-extent, start < 0.0f ? start - 7.0f : start);
                const float end = std::min(length + extent, stop > length ? stop + 7.0f : stop);
                if (first >= end) return;
                apron_prog_.set_int("u_vista", 2 + side);
                apron_prog_.set_float("u_first", first);
                // 96 blades/petals, 32 stone, 20 root, 96 shrub and 244 deep-yard triangles (mound, rocks, clover, hedges, twigs, leaves).
                gl::draw_arrays_instanced(gl::kTriangles, 0, 488 * 3, static_cast<gl::GLsizei>(end - first));
                ++stats_.terrain_draw_calls;
            };
            // Flyover bounds are clamped to the map. Include the rim at equality and
            // limit distant submissions to the camera's atmospheric range.
            if (scenic) {
                const float reach = view.flyover.fog_end;
                const auto rim = [&](int side, float distance, float along, float length) {
                    if (distance < reach) draw_side(side, along - reach, along + reach, length);
                };
                gl::depth_mask(gl::kTrue);
                rim(0, camera_pos[2], camera_pos[0], map_w);
                rim(1, map_h - camera_pos[2], camera_pos[0], map_w);
                rim(2, camera_pos[0], camera_pos[2], map_h);
                rim(3, map_w - camera_pos[0], camera_pos[2], map_h);
            }
            if (min_tz < 0.0f) draw_side(0, min_tx, max_tx, map_w);
            if (max_tz > map_h) draw_side(1, min_tx, max_tx, map_w);
            if (min_tx < 0.0f) draw_side(2, min_tz, max_tz, map_h);
            if (max_tx > map_w) draw_side(3, min_tz, max_tz, map_h);
            apron_prog_.set_int("u_vista", 0); // shared by showcase and flyover
        }
        apron_prog_.set_float("u_horizon", 0.0f);
        apron_prog_.set_float("u_groundLift", 0.0f);
        ++stats_.terrain_draw_calls;
        gl::bind_vertex_array(0u);
        if (alpha_feather) { gl::depth_mask(gl::kTrue); gl::disable(gl::kBlend); }
    };

    // 4a. Gameplay mode: opaque sunlit grassy backyard perimeter apron outside [0..map_w, 0..map_h]
    if (!flyover && (min_tx < 0.05f || max_tx > map_w - 0.05f || min_tz < 0.05f || max_tz > map_h - 0.05f)) {
        draw_meadow_apron(std::max({64.0f, -min_tx, max_tx - map_w, -min_tz, max_tz - map_h}) + 3.0f, false);
    }

    // 4b. Soft grounded contact shadow AO directly beneath visible ants (1 instanced draw call)
    if (!units_.instances().empty() && contact_shadow_prog_ && contact_vao_ != 0u) {
        gl::enable(gl::kBlend);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::enable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::depth_func(gl::kLess);
        gl::disable(gl::kCullFace);

        contact_shadow_prog_.use();
        contact_shadow_prog_.set_mat4("u_viewProj", view_proj);
        contact_shadow_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        contact_shadow_prog_.set_vec2("u_mapSize", map_w, map_h);
        contact_shadow_prog_.set_float("u_contactAlpha", contact_shadow_alpha);
        contact_shadow_prog_.set_int("u_hasSimElev", terrain_.has_sim_elevation() ? 1 : 0);
        gl::active_texture(gl::kTexture5);
        gl::bind_texture(gl::kTexture2D, fog_tex);
        gl::active_texture(gl::kTexture6);
        gl::bind_texture(gl::kTexture2D, terrain_.elev_tex() != 0u ? terrain_.elev_tex() : fog_tex);

        gl::bind_vertex_array(contact_vao_);
        gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(units_.instances().size()));
        ++stats_.unit_draw_calls;
        gl::bind_vertex_array(0u);
        gl::depth_mask(gl::kTrue);
        gl::disable(gl::kBlend);
    }
    web_gpu_timer_.end_pass(WebGpuPass::Ground);

#if defined(__EMSCRIPTEN__)
    draw_opaque_models();
#endif

    // 6b. Late-Z Physical Rayleigh+Mie Atmospheric Skybox + Drifting Cumulus Clouds (early-Z skips covered terrain!)
    if ((flyover || (horizon > 0.0f && min_tz < -horizon)) && sky_prog_ && sky_vao_ != 0u) {
        WebGpuPassScope sky_timer(web_gpu_timer_, WebGpuPass::Sky);
        gl::enable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::depth_func(gl::kLequal);
        gl::disable(gl::kCullFace);
        gl::disable(gl::kBlend);
        constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
        const float cam_fwd[3]{-view_dir[0], -view_dir[1], -view_dir[2]};
        const float tan_half_fov = std::tan(std::clamp(view.flyover.fov_y_deg, 20.0f, 80.0f) * 0.5f * kDegToRad);
        const float aspect = static_cast<float>(gl_vp_w) / static_cast<float>(std::max(1, gl_vp_h));
        const bool use_start_sky = use_start_backdrop && static_cast<bool>(start_sky_prog_);
        if (use_start_sky) {
            start_sky_prog_.use();
            start_sky_prog_.set_int("u_hyperrealism", hyper ? 1 : 0);
            start_sky_prog_.set_vec3("u_camRight", cam_right);
            start_sky_prog_.set_vec3("u_camUp", cam_up);
            start_sky_prog_.set_vec3("u_camFwd", cam_fwd);
            start_sky_prog_.set_float("u_tanHalfFov", tan_half_fov);
            start_sky_prog_.set_float("u_aspect", aspect);
            start_sky_prog_.set_float("u_time", view.flyover.start_backdrop.cloud_time_sec);
            start_sky_prog_.set_int("u_quality", quality_int);
            start_sky_prog_.set_vec3("u_skyHorizon", flyover ? terrain_fly.fog_color : kSkyMistRgb);
            start_sky_prog_.set_vec3("u_zenithColor", sb_mood.sky_zenith);
            start_sky_prog_.set_vec3("u_midSkyColor", sb_mood.sky_mid);
            start_sky_prog_.set_vec3("u_horizonCool", sb_mood.horizon_cool);
            start_sky_prog_.set_vec3("u_horizonWarm", sb_mood.horizon_warm);
            start_sky_prog_.set_vec3("u_sunDir", sb_mood.sun_dir);
            start_sky_prog_.set_vec3("u_sunColor", sb_mood.sun_color);
            start_sky_prog_.set_vec3("u_cloudLit", sb_mood.cloud_lit);
            start_sky_prog_.set_vec3("u_cloudShadow", sb_mood.cloud_shadow);
            start_sky_prog_.set_vec3("u_cloudRim", sb_mood.cloud_rim);
            start_sky_prog_.set_vec3("u_cityFarColor", sb_mood.city_far_color);
            start_sky_prog_.set_vec3("u_cityNearColor", sb_mood.city_near_color);
            start_sky_prog_.set_vec3("u_hillColor", sb_mood.hill_color);
            start_sky_prog_.set_vec4("u_atmosphere", sb_mood.atmosphere_params);
        } else {
            sky_prog_.use();
            sky_prog_.set_int("u_hyperrealism", hyper ? 1 : 0);
            sky_prog_.set_vec3("u_camRight", cam_right);
            sky_prog_.set_vec3("u_camUp", cam_up);
            sky_prog_.set_vec3("u_camFwd", cam_fwd);
            sky_prog_.set_float("u_tanHalfFov", tan_half_fov);
            sky_prog_.set_float("u_aspect", aspect);
            sky_prog_.set_vec3("u_keyDir", preset.terrain.key_dir);
            sky_prog_.set_float("u_time", view.time_sec);
            sky_prog_.set_vec3("u_skyTop", view.flyover.sky_top);
            sky_prog_.set_vec3("u_skyHorizon", flyover ? terrain_fly.fog_color : kSkyMistRgb);
        }
        gl::bind_vertex_array(sky_vao_);
        gl::draw_arrays(gl::kTriangles, 0, 3);
        gl::bind_vertex_array(0u);
        gl::depth_func(gl::kLess);
        gl::depth_mask(gl::kTrue);
        // Feather scenic backyard lawn apron seamlessly over the atmospheric sky & distant meadow hills
        if (flyover) draw_meadow_apron(14.0f, true);
    }

    // 7. Translucent water over the pond bed and swimmers.
    {
        WebGpuPassScope water_timer(web_gpu_timer_, WebGpuPass::Water);
        bind_hyper_terrain_textures(hyper);
        stats_.terrain_draw_calls += terrain_.draw_pass(
            2, view_proj, cached_light_vp_, view_dir, preset.terrain, shadow_bind_tex, shadow_texel, use_shadow,
            fog_enabled, view.time_sec, glows_, ripples_, fly_ptr, terrain_quality, shadow_dyn_bind_tex, shadow_dyn_texel, use_shadow_dyn, hyper, has_photo, has_hdri);
    }

    // 8. Blend 3D Ants + Blend 3D Items (glass, translucent jelly)
    if (!combined_instances_.empty()) {
        bool any_blend = false;
        for (const auto& g : units_.draw_groups()) {
            if (g.asset != nullptr && g.main_instance_count > 0u && g.asset->has_blend()) { any_blend = true; break; }
        }
        if (!any_blend) {
            for (const auto& g : items_.draw_groups()) {
                if (g.asset != nullptr && g.main_instance_count > 0u && g.asset->has_blend()) { any_blend = true; break; }
            }
        }
        if (any_blend) {
            WebGpuPassScope blended_timer(web_gpu_timer_, WebGpuPass::Blended);
            gl::enable(gl::kBlend);
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::enable(gl::kDepthTest);
            gl::depth_mask(gl::kFalse);
            gl::depth_func(gl::kLess);
            setup_pbr_program();
#if !defined(__EMSCRIPTEN__)
            if (use_hyper_pbr) gl::enable(gl::kClipDistance0);
#endif

            if (!units_.draw_groups().empty()) {
                active_pbr().set_vec4("u_snowParams", 0.0f, preset.terrain.snow_params[1],
                                      preset.terrain.snow_params[2], preset.terrain.snow_params[3]);
                for (const auto& g : units_.draw_groups()) {
                    if (g.asset != nullptr && g.main_instance_count > 0u && g.asset->has_blend()) {
                        draw_model_pass(*g.asset, g.base_instance, g.main_instance_count, true, false, view.time_sec, stats_.unit_draw_calls);
                    }
                }
                active_pbr().set_vec4("u_snowParams", preset.terrain.snow_params);
            }
            for (const auto& g : items_.draw_groups()) {
                if (g.asset != nullptr && g.main_instance_count > 0u && g.asset->has_blend()) {
                    draw_model_pass(*g.asset, static_cast<uint32_t>(items_offset) + g.base_instance,
                                    g.main_instance_count, true, g.is_jello, view.time_sec, stats_.item_draw_calls);
                }
            }
#if !defined(__EMSCRIPTEN__)
            if (use_hyper_pbr) gl::disable(gl::kClipDistance0);
#endif
            active_pbr_prog_ = &pbr_prog_;
        }
    }

    // 9. Instanced 3D VFX pass (fire walls <= 2 draws, bomb sparks <= 2 draws, explosions, GAP-2 effects, power-up rings)
    {
        WebGpuPassScope vfx_timer(web_gpu_timer_, WebGpuPass::Vfx);
        stats_.vfx_draw_calls = vfx_.draw(
            vfx_data_, view_proj, cam_right, cam_up, fog_tex, map_w, map_h, fog_enabled,
            &stats_.fire_spark_draw_calls, hyper);
    }

    // 9b. Resolve offscreen MSAA FBO (GL_RGBA8 -> matching single-sampled GL_RGBA8 resolve FBO with scissor disabled,
    //     then blit single-sampled resolve FBO -> FBO 0) or composite scene FBO into FBO 0 (never using FXAA as an upscaler on WebGL2)
    if (hyper) {
        WebGpuPassScope hyper_post_timer(web_gpu_timer_, WebGpuPass::Post);
        composite_hyper_hdr(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h, {sc_x0, view.output_h - sc_y1, sc_w, sc_h},
                            flyover ? 0.0f : 2.0f * cam3d.depth_r, view.flyover.near_plane, view.flyover.far_plane,
                            std::clamp(6.0f * z, 4.0f, 18.0f), view_proj, cx, cz, preset.terrain.key_dir, view.time_sec);
    } else if (use_scene_msaa_fbo) {
        WebGpuPassScope post_timer(web_gpu_timer_, WebGpuPass::Post);
        gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
        gl::disable(gl::kBlend);
        gl::disable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::disable(gl::kCullFace);
        gl::disable(gl::kScissorTest);
        gl::bind_framebuffer(gl::kReadFramebuffer, scene_msaa_fbo_);
        gl::bind_framebuffer(gl::kDrawFramebuffer, scene_msaa_resolve_fbo_);
        gl::blit_framebuffer(0, 0, scene_render_w, scene_render_h,
                             0, 0, scene_render_w, scene_render_h,
                             gl::kColorBufferBit, gl::kNearest);
        gl::enable(gl::kScissorTest);
        gl::scissor(sc_x0, view.output_h - sc_y1, sc_w, sc_h);
#if defined(__EMSCRIPTEN__)
        if ((scene_render_w < gl_vp_w || scene_render_h < gl_vp_h) && fsr1_prog_ && sky_vao_ != 0u && scene_msaa_resolve_tex_ != 0u) {
            draw_fsr1_upscale(scene_msaa_resolve_tex_, scene_render_w, scene_render_h, gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
        } else {
#endif
        gl::bind_framebuffer(gl::kReadFramebuffer, scene_msaa_resolve_fbo_);
        gl::bind_framebuffer(gl::kDrawFramebuffer, 0u);
        gl::blit_framebuffer(0, 0, scene_render_w, scene_render_h,
                             gl_vp_x, gl_vp_y, gl_vp_x + gl_vp_w, gl_vp_y + gl_vp_h,
                             gl::kColorBufferBit, gl::kNearest);
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
        gl::viewport(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
#if defined(__EMSCRIPTEN__)
        }
#endif
    } else if (use_scene_fbo) {
        WebGpuPassScope post_timer(web_gpu_timer_, WebGpuPass::Post);
        gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
        gl::disable(gl::kBlend);
        gl::disable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::disable(gl::kCullFace);
        gl::enable(gl::kScissorTest);
        gl::scissor(sc_x0, view.output_h - sc_y1, sc_w, sc_h);
        const bool use_fxaa = fxaa_prog_ && sky_vao_ != 0u
#if defined(__EMSCRIPTEN__)
            && web_use_fxaa_for(view.graphics_quality)
#endif
            ;
#if defined(__EMSCRIPTEN__)
        const bool is_upscaling = (scene_render_w < gl_vp_w || scene_render_h < gl_vp_h);
        if (use_fxaa && !is_upscaling) {
            gl::bind_framebuffer(gl::kFramebuffer, 0u);
            gl::viewport(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
            fxaa_prog_.use();
            fxaa_prog_.set_vec2("u_invTexSize",
                                1.0f / static_cast<float>(std::max(1, scene_render_w)),
                                1.0f / static_cast<float>(std::max(1, scene_render_h)));
            gl::active_texture(gl::kTexture0);
            gl::bind_texture(gl::kTexture2D, scene_color_tex_);
            gl::bind_vertex_array(sky_vao_);
            gl::draw_arrays(gl::kTriangles, 0, 3);
            gl::bind_texture(gl::kTexture2D, 0u);
            gl::use_program(0u);
        } else {
            gl::GLuint blit_src_fbo = scene_fbo_;
            gl::GLuint blit_src_tex = scene_color_tex_;
            if (use_fxaa && ensure_scene_fxaa_fbo(scene_render_w, scene_render_h)) {
                gl::bind_framebuffer(gl::kFramebuffer, scene_fxaa_fbo_);
                gl::viewport(0, 0, scene_render_w, scene_render_h);
                gl::disable(gl::kScissorTest);
                fxaa_prog_.use();
                fxaa_prog_.set_vec2("u_invTexSize",
                                    1.0f / static_cast<float>(std::max(1, scene_render_w)),
                                    1.0f / static_cast<float>(std::max(1, scene_render_h)));
                gl::active_texture(gl::kTexture0);
                gl::bind_texture(gl::kTexture2D, scene_color_tex_);
                gl::bind_vertex_array(sky_vao_);
                gl::draw_arrays(gl::kTriangles, 0, 3);
                gl::bind_texture(gl::kTexture2D, 0u);
                gl::use_program(0u);
                gl::enable(gl::kScissorTest);
                gl::scissor(sc_x0, view.output_h - sc_y1, sc_w, sc_h);
                blit_src_fbo = scene_fxaa_fbo_;
                blit_src_tex = scene_fxaa_color_tex_;
            }
            if (is_upscaling && fsr1_prog_ && sky_vao_ != 0u && blit_src_tex != 0u) {
                draw_fsr1_upscale(blit_src_tex, scene_render_w, scene_render_h, gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
            } else {
                gl::bind_framebuffer(gl::kReadFramebuffer, blit_src_fbo);
                gl::bind_framebuffer(gl::kDrawFramebuffer, 0u);
                gl::blit_framebuffer(0, 0, scene_render_w, scene_render_h,
                                     gl_vp_x, gl_vp_y, gl_vp_x + gl_vp_w, gl_vp_y + gl_vp_h,
                                     gl::kColorBufferBit, gl::kLinear);
                gl::bind_framebuffer(gl::kFramebuffer, 0u);
                gl::viewport(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
            }
        }
#else
        const bool is_upscaling = (scene_render_w < gl_vp_w || scene_render_h < gl_vp_h);
        if (is_upscaling && fsr1_prog_ && sky_vao_ != 0u && scene_color_tex_ != 0u) {
            draw_fsr1_upscale(scene_color_tex_, scene_render_w, scene_render_h, gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
        } else if (use_fxaa) {
            gl::bind_framebuffer(gl::kFramebuffer, 0u);
            gl::viewport(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
            fxaa_prog_.use();
            fxaa_prog_.set_vec2("u_invTexSize",
                                1.0f / static_cast<float>(std::max(1, scene_render_w)),
                                1.0f / static_cast<float>(std::max(1, scene_render_h)));
            gl::active_texture(gl::kTexture0);
            gl::bind_texture(gl::kTexture2D, scene_color_tex_);
            gl::bind_vertex_array(sky_vao_);
            gl::draw_arrays(gl::kTriangles, 0, 3);
            gl::bind_texture(gl::kTexture2D, 0u);
            gl::use_program(0u);
        } else {
            gl::bind_framebuffer(gl::kReadFramebuffer, scene_fbo_);
            gl::bind_framebuffer(gl::kDrawFramebuffer, 0u);
            gl::blit_framebuffer(0, 0, scene_render_w, scene_render_h,
                                 gl_vp_x, gl_vp_y, gl_vp_x + gl_vp_w, gl_vp_y + gl_vp_h,
                                 gl::kColorBufferBit, gl::kLinear);
            gl::bind_framebuffer(gl::kFramebuffer, 0u);
            gl::viewport(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
        }
#endif
    }
    if (!view.defer_gpu_timer_end) web_gpu_timer_.end_frame();

    // 10. Cleanly restore GL state for subsequent 2D overlays & HUD
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::depth_range(0.0f, 1.0f);
    gl::disable(gl::kDepthTest);
    gl::disable(gl::kCullFace);
    gl::disable(gl::kPolygonOffsetFill);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    gl::disable(gl::kBlend);
    gl::disable(gl::kScissorTest);
#if !defined(__EMSCRIPTEN__)
    gl::disable(gl::kClipDistance0);
#endif
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    gl::bind_vertex_array(0u);
    gl::bind_buffer(gl::kArrayBuffer, 0u);
    gl::use_program(0u);
#if defined(__EMSCRIPTEN__)
    gl::active_texture(gl::kTexture8); gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture7); gl::bind_texture(gl::kTexture2DArray, 0u);
    gl::active_texture(gl::kTexture6); gl::bind_texture(gl::kTexture2DArray, 0u); gl::bind_texture(gl::kTexture2D, 0u);
#endif
    gl::active_texture(gl::kTexture5); gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture4); gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture3); gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture2); gl::bind_texture(gl::kTexture2DArray, 0u);
    gl::active_texture(gl::kTexture1); gl::bind_texture(gl::kTexture2DArray, 0u); gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture0); gl::bind_texture(gl::kTexture2DArray, 0u); gl::bind_texture(gl::kTexture2D, 0u);

    stats_.terrain_chunks_drawn = terrain_.visible_chunk_count();
    stats_.ant_instances = static_cast<uint32_t>(units_.instances().size());
    stats_.item_instances = static_cast<uint32_t>(items_.instances().size());
    stats_.active_lod = units_.active_lod();
    stats_.draw_calls = stats_.shadow_draw_calls + stats_.terrain_draw_calls +
                        stats_.unit_draw_calls + stats_.item_draw_calls + stats_.vfx_draw_calls;
    stats_.approx_vram_bytes = approx_vram_bytes();
    perf_log_end_frame(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - perf_cpu_t0).count());
}

}  // namespace ants::app::render3d
