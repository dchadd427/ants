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

#include "renderer_3d_world.inc"

}  // namespace ants::app::render3d
