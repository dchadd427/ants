#pragma once

// Exact 3D anthill surface heightfield (matching tools/ant_models/map_items/items_anthills.py)
// and slope-matched ambient colony ant trajectories crawling cleanly in/out of the top crater.

#include "ants_app/render3d/gltf_asset.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ants::app::render3d {

struct AnthillSurface {
    uint8_t team_id{0};
    int seed{248};
    float anchor_c{0.0f};
    float anchor_r{0.0f};
    float origin_x{0.0f};
    float origin_z{0.0f};
    float crater_wx{0.0f};
    float crater_wz{0.0f};
    float cap_wx{0.0f};
    float cap_wz{0.0f};
    bool studio{false};
    float rim_y{1.024f};
    float cap_y{0.0f};
    float ph_a{0.0f};
    float ph_b{0.0f};
};

inline constexpr float kHillScale = 4.0f;
inline constexpr float kHillCraterX = -0.140f;
inline constexpr float kHillCraterZ = 0.122f;
inline constexpr float kHillCapX = 0.365f;
inline constexpr float kHillCapZ = 0.158f;
inline constexpr float kHillCapRad = 0.112f;
inline constexpr float kHillCraterScale = 0.92f;
inline constexpr float kHillCraterRimR = 0.124f * kHillCraterScale;
inline constexpr float kHillCraterRimY = 0.256f * kHillScale;  // 1.024 tiles
inline constexpr float kHillSkirtR = 0.344f;
inline constexpr int kAmbientBugsPerHill = 13;
inline constexpr float kAmbientBugMinVisibleY = 0.38f;
inline constexpr float kAmbientBugHatchExclMul = 1.35f;
inline constexpr float kAmbientBugRoamSkirtMul = 0.88f;
// flags < -0.5 enables per-instance pitch (extra) & roll (phase) while keeping fog gating (v_fogExempt < 0.5).
inline constexpr float kInstanceFlagTiltFogGated = -1.0f;

namespace anthill_detail {

inline float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
inline float smooth01(float v) noexcept { const float c = clamp01(v); return c * c * (3.0f - 2.0f * c); }
inline float lerpf(float a, float b, float u) noexcept { return a + (b - a) * u; }

inline float ang_delta(float ang, float target) noexcept {
    return std::atan2(std::sin(ang - target), std::cos(ang - target));
}

inline float cap_azimuth() noexcept {
    return std::atan2(kHillCapZ - kHillCraterZ, kHillCapX - kHillCraterX);
}

inline float eval_profile_y(float r_orig, bool include_inner_crater) noexcept {
    // Exact mound_prof stations from tools/ant_models/map_items/items_anthills.py
    static constexpr float kProfR[16] = {
        0.000f,
        0.066f * kHillCraterScale,
        0.076f * kHillCraterScale,
        0.095f * kHillCraterScale,
        0.124f * kHillCraterScale,
        0.172f, 0.200f, 0.214f, 0.228f, 0.242f, 0.256f, 0.270f, 0.284f, 0.304f, 0.324f, 0.344f
    };
    static constexpr float kProfY[16] = {
        0.062f,
        0.064f,
        0.168f,
        0.242f,
        0.256f,
        0.214f, 0.175f, 0.1555f, 0.136f, 0.116f, 0.096f, 0.076f, 0.056f, 0.0355f, 0.015f, 0.000f
    };
    if (!include_inner_crater && r_orig <= kProfR[4]) {
        return kProfY[4];
    }
    if (r_orig <= kProfR[0]) {
        return kProfY[0];
    }
    const int start_idx = include_inner_crater ? 0 : 4;
    for (int i = start_idx; i < 15; ++i) {
        if (r_orig <= kProfR[i + 1]) {
            const float t = (r_orig - kProfR[i]) / std::max(1e-5f, kProfR[i + 1] - kProfR[i]);
            return lerpf(kProfY[i], kProfY[i + 1], t);
        }
    }
    return 0.0f;
}

}  // namespace anthill_detail

inline float anthill_shoulder_wobble(float ang, float r_orig, float ang_cap, float ph_a, float ph_b) noexcept {
    const float sw = anthill_detail::smooth01((r_orig - 0.112f) / (0.280f - 0.112f));
    const float d_cap = anthill_detail::ang_delta(ang, ang_cap);
    const float d_ne = anthill_detail::ang_delta(ang, -0.82f);
    const float d_se = anthill_detail::ang_delta(ang, 0.62f);
    const float east_lobe = 0.72f * std::exp(-(d_cap / 0.44f) * (d_cap / 0.44f)) * sw;
    const float se_blend = 0.25f * std::exp(-(d_se / 0.44f) * (d_se / 0.44f)) * sw;
    const float ne_trim = -0.05f * std::exp(-(d_ne / 0.46f) * (d_ne / 0.46f)) * sw;
    const float organic = (0.024f * std::sin(ang * 3.0f + ph_a) + 0.015f * std::cos(ang * 5.0f + ph_b)) *
                          (0.35f + 0.65f * sw);
    return 1.0f + east_lobe + se_blend + ne_trim + organic;
}

inline float anthill_shoulder_y_scale(float ang, float r_orig, float ang_cap) noexcept {
    const float sw = anthill_detail::smooth01((r_orig - 0.160f) / (0.305f - 0.160f));
    const float d_cap = anthill_detail::ang_delta(ang, ang_cap);
    return 1.0f - 0.38f * std::exp(-(d_cap / 0.42f) * (d_cap / 0.42f)) * sw;
}

/// Strictly monotone 16-step bisection inverting `r_world = r_orig * wobble(ang, r_orig)` on `[0, 0.344]`.
/// Returns a value > `kHillSkirtR` when `r_world` lies beyond the outer mound skirt.
inline float anthill_invert_r_orig(const AnthillSurface& h, float r_world, float ang, float ang_cap) noexcept {
    const float r_max = kHillSkirtR * anthill_shoulder_wobble(ang, kHillSkirtR, ang_cap, h.ph_a, h.ph_b);
    if (r_world >= r_max) {
        return kHillSkirtR + 1.0f;
    }
    if (r_world <= 0.0f) {
        return 0.0f;
    }
    float lo = 0.0f;
    float hi = kHillSkirtR;
    for (int iter = 0; iter < 16; ++iter) {
        const float mid = 0.5f * (lo + hi);
        if (mid * anthill_shoulder_wobble(ang, mid, ang_cap, h.ph_a, h.ph_b) < r_world) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return 0.5f * (lo + hi);
}

inline AnthillSurface make_anthill_surface(int32_t anchor_col, int32_t anchor_row, uint8_t team_id,
                                           bool studio = false) noexcept {
    static constexpr int kTeamHillSeed[4] = {248, 247, 246, 245};
    const int seed = kTeamHillSeed[team_id & 3u];
    const float ac = static_cast<float>(anchor_col);
    const float ar = static_cast<float>(anchor_row);
    AnthillSurface h{};
    h.team_id = team_id & 3u;
    h.seed = seed;
    h.anchor_c = ac;
    h.anchor_r = ar;
    h.origin_x = ac + 1.0f;
    h.origin_z = ar + 1.0f;
    h.crater_wx = h.origin_x + kHillCraterX * kHillScale;
    h.crater_wz = h.origin_z + kHillCraterZ * kHillScale;
    h.cap_wx = h.origin_x + kHillCapX * kHillScale;
    h.cap_wz = h.origin_z + kHillCapZ * kHillScale;
    if (studio) {
        // Model-space centers and lip heights fitted to the dark tunnel meshes.
        // The hinged crown is wider than the shaft and offset uphill.
        struct Openings { float crater_x, crater_z, rim_y, pit_x, pit_z, pit_y; };
        static constexpr Openings openings[] = {
            {-0.1106f, -0.0194f, 0.265f, 0.2502f, 0.1238f, 0.0707f}, // Green
            {-0.1403f, -0.0201f, 0.270f, 0.3312f, 0.1545f, 0.0729f}, // Red
            {-0.1408f, -0.0195f, 0.270f, 0.3097f, 0.1508f, 0.0891f}, // Blue
            {-0.1404f, -0.0191f, 0.270f, 0.3220f, 0.1844f, 0.0803f}, // Black
        };
        const auto& o = openings[h.team_id];
        h.studio = true;
        h.crater_wx = h.origin_x + o.crater_x * kHillScale;
        h.crater_wz = h.origin_z + o.crater_z * kHillScale;
        h.rim_y = o.rim_y * kHillScale;
        h.cap_wx = h.origin_x + o.pit_x * kHillScale;
        h.cap_wz = h.origin_z + o.pit_z * kHillScale;
        h.cap_y = o.pit_y * kHillScale;
    }
    h.ph_a = 0.4f + 0.7f * static_cast<float>(seed % 7);
    h.ph_b = -0.8f + 0.5f * static_cast<float>(seed % 5);
    return h;
}

/// Full sculpted anthill heightfield in world tiles (`include_inner_crater=true` models the steep inner
/// crater throat and carved bottlecap pocket for ambient ants; `false` stays rim-clamped for large Enter/Hatch ants).
inline float anthill_eval_height(const AnthillSurface& h,
                                 float wx,
                                 float wz,
                                 bool include_inner_crater,
                                 bool apply_hatch_pocket) noexcept {
    const float lx = (wx - h.origin_x) / kHillScale;
    const float lz = (wz - h.origin_z) / kHillScale;
    const float dx = lx - kHillCraterX;
    const float dz = lz - kHillCraterZ;
    const float r_world = std::hypot(dx, dz);
    if (r_world > 0.68f) {
        return 0.0f;
    }

    const float ang = std::atan2(dz, dx);
    const float ang_cap = anthill_detail::cap_azimuth();
    const float r_orig = anthill_invert_r_orig(h, r_world, ang, ang_cap);
    if (r_orig > kHillSkirtR) {
        return 0.0f;
    }

    const float prof_y = anthill_detail::eval_profile_y(r_orig, include_inner_crater);
    const float y_base = prof_y * anthill_shoulder_y_scale(ang, r_orig, ang_cap);

    // Match `_sculpt()` gullies + clods in `items_anthills.py`.
    const float mid_slope = anthill_detail::clamp01((r_orig - 0.10f) / 0.09f) *
                            anthill_detail::clamp01((0.33f - r_orig) / 0.08f);
    const float gullies = (0.010f * std::sin(ang * 9.0f + h.ph_a) +
                           0.006f * std::cos(ang * 15.0f - h.ph_b)) * mid_slope;
    const float clods = 0.008f * std::sin(dx * 38.0f + dz * 34.0f + static_cast<float>(h.seed)) *
                        std::cos(y_base * 42.0f);
    float y_mod = std::max(0.0f, y_base + (gullies + clods) * anthill_detail::clamp01(y_base / 0.028f));

    if (apply_hatch_pocket) {
        const float d_pkt = std::hypot(lx - kHillCapX, lz - kHillCapZ);
        constexpr float kPktIn = 1.00f * kHillCapRad;
        constexpr float kPktOut = 1.40f * kHillCapRad;
        const float w_pkt = anthill_detail::smooth01((d_pkt - kPktIn) / (kPktOut - kPktIn));
        const float pkt_floor = std::min(y_mod, 0.001f);
        y_mod = pkt_floor + (y_mod - pkt_floor) * w_pkt;
    }
    return std::max(0.0f, y_mod * kHillScale);
}

/// Rim-clamped anthill surface height in world tiles for large gameplay ants (Enter / Hatch / Raid / slope ride).
inline float anthill_surface_y(const AnthillSurface& h, float wx, float wz) noexcept {
    return anthill_eval_height(h, wx, wz, false, false);
}

/// Full inner-crater + sculpted exterior mound height in world tiles for slope-matched ambient colony ants.
inline float anthill_mound_y(const AnthillSurface& h, float wx, float wz) noexcept {
    return anthill_eval_height(h, wx, wz, true, true);
}

inline constexpr float kStudioPlungeFraction = 0.46f;

struct AnthillBurrowPose {
    float wx;
    float wz;
    float hill_y;
    float burrow_depth;
    float scale_mul{1.0f};
};

inline AnthillBurrowPose eval_anthill_burrow_pose(const AnthillSurface& hill, float tx, float tz,
                                                  float ground_anchor_z_offset, float clip_u,
                                                  bool is_hatch) noexcept {
    using anthill_detail::lerpf;
    using anthill_detail::smooth01;
    const float dist = std::hypot(tx - (hill.anchor_c + 0.5f), tz - (hill.anchor_r + 0.5f));
    const float climb = 1.0f - smooth01(dist / 1.40f);
    const float ax = lerpf(tx, hill.crater_wx, climb);
    const float az = lerpf(tz + ground_anchor_z_offset, hill.crater_wz, climb);
    const float arrival_y = lerpf(anthill_surface_y(hill, ax, az), hill.rim_y, climb) + 0.02f * climb;
    const float u = anthill_detail::clamp01(clip_u);
    const float phase = is_hatch ? 1.0f - u : std::min(u, 1.0f - u);
    const float center = smooth01(phase / (is_hatch ? 0.40f : 0.18f));
    if (hill.studio) {
        // Studio Enter only goes down. Hold below the throat across the heal
        // frame and use Hatch on the way out, without exposing either cut.
        const float plunge = is_hatch ? phase : phase / kStudioPlungeFraction;
        const float depth = smooth01((plunge - 0.32f) / 0.56f);
        return {lerpf(ax, hill.crater_wx, center), lerpf(az, hill.crater_wz, center),
                lerpf(arrival_y, hill.rim_y + 0.02f, center) - 0.38f * depth,
                depth, 1.0f - 0.26f * smooth01((plunge - 0.23f) / 0.32f)};
    }
    // The clip supplies the plunge. Seat it slightly lower and cull only at
    // depth > 0.94 (Enter ~0.427..0.573, Hatch through ~0.042).
    const float depth = is_hatch ? 1.0f - smooth01(u / 0.28f)
                                 : smooth01((phase - 0.24f) / 0.22f);
    return {lerpf(ax, hill.crater_wx, center), lerpf(az, hill.crater_wz, center),
            lerpf(arrival_y, kHillCraterRimY + 0.02f, center) - 0.12f * depth, depth};
}

struct AmbientBugPose {
    bool visible{false};
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
    float yaw{0.0f};
    float pitch{0.0f};
    float roll{0.0f};
    float scale{0.26f};
    float stride_phase{0.0f};
    float mound_y{0.0f};
    float surf_nx{0.0f};
    float surf_ny{1.0f};
    float surf_nz{0.0f};
    float r_orig{0.0f};
    float d_cap_model{0.0f};
};

/// Evaluates one deterministic slope-matched ambient colony ant crawling out of the dark top crater,
/// across the exterior dirt mound (strictly clear of the bottlecap hatch & outer skirt), and back
/// nose-down into the dark crater throat until hidden below `kAmbientBugMinVisibleY`.
inline AmbientBugPose eval_ambient_bug_pose(const AnthillSurface& hill, int bug_index, float time_sec) noexcept {
    constexpr float kTwoPi = 6.28318530718f;
    const uint32_t h = static_cast<uint32_t>(hill.team_id) * 131u + static_cast<uint32_t>(bug_index) * 37u + 17u;
    const float phase0 = static_cast<float>((h * 2654435761u) & 0xFFFFu) / 65536.0f;
    const float phase1 = static_cast<float>(((h + 19u) * 2246822519u) & 0xFFFFu) / 65536.0f;
    const float period = 7.4f + static_cast<float>(bug_index % 5) * 1.55f + phase1 * 1.15f;
    const float dir_sgn = ((bug_index & 1) == 0) ? 1.0f : -1.0f;
    const float base_ang = (static_cast<float>(bug_index) / static_cast<float>(kAmbientBugsPerHill)) * kTwoPi +
                           static_cast<float>(hill.team_id) * 0.91f;
    const float ang_cap = anthill_detail::cap_azimuth();
    // Stay strictly inside `0.88 * 0.344 = 0.30272` model radius on all azimuths.
    const float max_r_orig = anthill_detail::lerpf(0.205f, 0.292f, phase1);

    auto eval_path_model = [&](float t_eval, float& out_lx, float& out_lz, float& out_r_orig) noexcept {
        const float cyc = std::fmod(std::max(0.0f, t_eval / period + phase0), 1.0f);
        // Smooth radial out-and-back foraging loop: deep dark crater throat (0.0605) -> rim (0.114) -> mound -> back in.
        const float trip = 0.5f - 0.5f * std::cos(cyc * kTwoPi);
        const float r_raw = anthill_detail::lerpf(0.0605f, max_r_orig, std::pow(trip, 0.80f));
        // Freeze angular drift inside the crater throat & across the rim lip so ants climb/dive straight radially.
        const float ext_w = anthill_detail::smooth01((r_raw - 0.118f) / 0.055f);
        const float wander = dir_sgn * (0.50f * std::sin(cyc * kTwoPi) +
                                        0.12f * std::sin(cyc * kTwoPi * 2.0f + phase1 * kTwoPi));
        const float ang = base_ang + wander * ext_w;

        // Smoothly shorten east-facing foraging loops uphill of the bottlecap hatch so ants curve naturally around it.
        const float d_cap_ang = anthill_detail::ang_delta(ang, ang_cap);
        const float cap_align = std::exp(-(d_cap_ang / 0.44f) * (d_cap_ang / 0.44f));
        const float cap_trim = 1.0f - 0.32f * cap_align * anthill_detail::smooth01((r_raw - 0.120f) / 0.090f);
        const float r_eff = std::min(r_raw * cap_trim, kAmbientBugRoamSkirtMul * kHillSkirtR);

        const float r_w = r_eff * anthill_shoulder_wobble(ang, r_eff, ang_cap, hill.ph_a, hill.ph_b);
        float lx = kHillCraterX + std::cos(ang) * r_w;
        float lz = kHillCraterZ + std::sin(ang) * r_w;

        // Belt-and-suspenders smooth circular deflection guaranteeing `d_cap >= 1.38 * kHillCapRad` at every instant.
        constexpr float kExclR = 1.38f * kHillCapRad;
        constexpr float kSoftR = 1.80f * kHillCapRad;
        const float cdx = lx - kHillCapX;
        const float cdz = lz - kHillCapZ;
        const float d_cap = std::hypot(cdx, cdz);
        if (d_cap < kSoftR) {
            float ux = -std::cos(ang_cap);
            float uz = -std::sin(ang_cap);
            if (d_cap > 1e-4f) {
                ux = cdx / d_cap;
                uz = cdz / d_cap;
            }
            const float u = anthill_detail::clamp01(d_cap / kSoftR);
            const float target_d = kExclR + (kSoftR - kExclR) * (0.5f * anthill_detail::smooth01(u) + 0.5f * u);
            lx = kHillCapX + ux * target_d;
            lz = kHillCapZ + uz * target_d;
        }

        out_lx = lx;
        out_lz = lz;
        const float ddx = lx - kHillCraterX;
        const float ddz = lz - kHillCraterZ;
        out_r_orig = anthill_invert_r_orig(hill, std::hypot(ddx, ddz), std::atan2(ddz, ddx), ang_cap);
    };

    float lx0 = 0.0f, lz0 = 0.0f, r_orig0 = 0.0f;
    float lx1 = 0.0f, lz1 = 0.0f, r_orig1 = 0.0f;
    eval_path_model(time_sec, lx0, lz0, r_orig0);
    eval_path_model(time_sec + 0.03f, lx1, lz1, r_orig1);

    const float ax = hill.origin_x + lx0 * kHillScale;
    const float az = hill.origin_z + lz0 * kHillScale;
    const float nx = hill.origin_x + lx1 * kHillScale;
    const float nz = hill.origin_z + lz1 * kHillScale;
    const float mound_y = anthill_mound_y(hill, ax, az);

    AmbientBugPose pose{};
    pose.mound_y = mound_y;
    pose.r_orig = r_orig0;
    pose.d_cap_model = std::hypot(lx0 - kHillCapX, lz0 - kHillCapZ);

    const bool inside_crater = (r_orig0 < kHillCraterRimR);
    // Hide cleanly once deep inside the dark top crater throat (`y < 0.38` tiles);
    // bugs roaming the lower exterior dirt mound remain 100% visible!
    if (inside_crater && mound_y < kAmbientBugMinVisibleY) {
        pose.visible = false;
        return pose;
    }

    const float dx = nx - ax;
    const float dz = nz - az;
    const float seg_spd = std::hypot(dx, dz) / 0.03f;
    const float yaw_bug = (seg_spd > 1e-4f) ? std::atan2(dx, dz) : base_ang;

    // Exact surface tangent & normal via central finite differences of `anthill_mound_y`.
    constexpr float kGradEps = 0.040f;
    const float dydx = (anthill_mound_y(hill, ax + kGradEps, az) - anthill_mound_y(hill, ax - kGradEps, az)) /
                       (2.0f * kGradEps);
    const float dydz = (anthill_mound_y(hill, ax, az + kGradEps) - anthill_mound_y(hill, ax, az - kGradEps)) /
                       (2.0f * kGradEps);
    const float nlen = std::sqrt(dydx * dydx + 1.0f + dydz * dydz);
    const float snx = -dydx / nlen;
    const float sny = 1.0f / nlen;
    const float snz = -dydz / nlen;

    // Project surface normal into the bug's yaw frame (+Z forward = (sin(yaw), 0, cos(yaw)), +X left = (cos(yaw), 0, -sin(yaw))).
    const float cy = std::cos(yaw_bug);
    const float sy = std::sin(yaw_bug);
    const float nlx = snx * cy - snz * sy;
    const float nly = sny;
    const float nlz = snx * sy + snz * cy;
    // Positive pitch = nose up (climbing); negative pitch = nose down (descending / diving into crater).
    const float pitch_raw = std::atan2(-nlz, std::max(1e-4f, nly));
    const float roll_raw = std::atan2(-nlx, std::max(1e-4f, std::hypot(nly, nlz)));
    const float pitch_bug = std::clamp(pitch_raw, -1.361f, 1.361f);  // +-78 deg max inner-crater wall pitch
    const float roll_bug = std::clamp(roll_raw, -0.960f, 0.960f);

    const float throat_fade = inside_crater
        ? anthill_detail::smooth01((mound_y - kAmbientBugMinVisibleY) / 0.14f)
        : 1.0f;
    const float base_scale = 0.255f + 0.055f * static_cast<float>(bug_index % 3) * 0.5f;
    const float bug_scale = base_scale * anthill_detail::lerpf(0.76f, 1.0f, throat_fade);

    // Offset cleanly along the surface normal (+0.020 tiles) so feet & abdomen ride strictly above dirt on steep flanks & rim.
    constexpr float kNormalClearance = 0.020f;
    pose.visible = true;
    pose.x = ax + snx * kNormalClearance;
    pose.y = mound_y + sny * kNormalClearance;
    pose.z = az + snz * kNormalClearance;
    pose.yaw = yaw_bug;
    pose.pitch = pitch_bug;
    pose.roll = roll_bug;
    pose.scale = bug_scale;
    pose.stride_phase = std::fmod(std::max(0.0f, time_sec * (3.4f + seg_spd * 2.2f) + phase0), 1.0f);
    pose.surf_nx = snx;
    pose.surf_ny = sny;
    pose.surf_nz = snz;
    return pose;
}

}  // namespace ants::app::render3d
