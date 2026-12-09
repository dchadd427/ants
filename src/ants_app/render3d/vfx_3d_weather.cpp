#include "ants_app/render3d/vfx_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ants::app::render3d {

namespace {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
float smooth01(float v) noexcept { const float c = clamp01(v); return c * c * (3.0f - 2.0f * c); }
float lerpf(float a, float b, float u) noexcept { return a + (b - a) * u; }

float hash01(uint32_t seed) noexcept {
    uint32_t s = seed + 0x6D2B79F5u;
    s = (s ^ (s >> 15)) * (1u | s);
    s = (s + ((s ^ (s >> 7)) * (61u | s))) ^ s;
    return static_cast<float>((s ^ (s >> 14))) / 4294967296.0f;
}

bool tile_visible(const ants::sim::WorldState* world, float wx, float wz) noexcept {
    if (world == nullptr || !world->fog_of_war_enabled) return true;
    return world->is_tile_revealed(static_cast<int32_t>(std::floor(wx)),
                                   static_cast<int32_t>(std::floor(wz)));
}

}  // namespace

namespace {

uint32_t weather_cell_seed(int32_t cx, int32_t cz, uint32_t idx, uint32_t salt) noexcept {
    const uint32_t ux = static_cast<uint32_t>(cx);
    const uint32_t uz = static_cast<uint32_t>(cz);
    return (ux * 73856093u) ^ (uz * 19349663u) ^ (idx * 83492791u) ^ salt;
}

void clamp_cell_range(int32_t& c0, int32_t& c1, int32_t max_span) noexcept {
    if (c1 - c0 > max_span) {
        const int32_t mid = c0 + (c1 - c0) / 2;
        const int32_t half = max_span / 2;
        c0 = mid - half;
        c1 = c0 + max_span;
    }
}

bool is_water_tile(const ants::sim::WorldState* world, float wx, float wz) noexcept {
    if (world == nullptr || world->width == 0u || world->height == 0u || world->cells.empty()) return false;
    const int32_t tx = static_cast<int32_t>(std::floor(wx));
    const int32_t tz = static_cast<int32_t>(std::floor(wz));
    if (tx < 0 || tz < 0 ||
        static_cast<uint32_t>(tx) >= world->width ||
        static_cast<uint32_t>(tz) >= world->height) {
        return false;
    }
    const size_t idx = static_cast<size_t>(tz) * static_cast<size_t>(world->width) + static_cast<size_t>(tx);
    if (idx >= world->cells.size()) return false;
    const auto& cell = world->cells[idx];
    return (cell.terrain_type == ants::sim::TERRAIN_WATER || cell.surface_type == ants::sim::SurfaceType::Water) &&
           !cell.has_any_bridge();
}

void emit_storm_ground_lightning(float lo_x, float hi_x,
                                 float lo_z, float hi_z,
                                 float map_w, float map_h,
                                 int32_t quality,
                                 const StormLightningSample* lightning_strike,
                                 const ants::sim::WorldState* world_fog_guard,
                                 VfxFrameData& out,
                                 StormLightningAnchor* lightning_anchor) {
    if (lightning_strike == nullptr || !lightning_strike->is_ground_strike) {
        if (lightning_anchor != nullptr) *lightning_anchor = StormLightningAnchor{};
        return;
    }
    const StormLightningSample& strike = *lightning_strike;
    const float age = strike.strike_age_sec;
    if (!std::isfinite(age) || age < 0.0f || age >= 1.45f) {
        if (lightning_anchor != nullptr) *lightning_anchor = StormLightningAnchor{};
        return;
    }

    const uint32_t seed = (strike.strike_seed != 0u) ? strike.strike_seed : 0x51A7BEEFu;
    const float bolt_int = clamp01(strike.bolt_intensity);

    StormLightningAnchor local_anchor{};
    StormLightningAnchor& anchor = (lightning_anchor != nullptr) ? *lightning_anchor : local_anchor;

    if (!anchor.valid || anchor.strike_index != strike.strike_index || anchor.strike_seed != strike.strike_seed) {
        anchor = StormLightningAnchor{};
        anchor.valid = true;
        anchor.strike_index = strike.strike_index;
        anchor.strike_seed = strike.strike_seed;

        const float mw = std::max(1.0f, map_w);
        const float mh = std::max(1.0f, map_h);
        if (std::min(hi_x, mw) > std::max(lo_x, 0.0f) && std::min(hi_z, mh) > std::max(lo_z, 0.0f)) {
            const float half_w = std::max(1.0f, 0.5f * (hi_x - lo_x));
            const float half_h = std::max(1.0f, 0.5f * (hi_z - lo_z));
            const float cam_cx = 0.5f * (lo_x + hi_x);
            const float cam_cz = 0.5f * (lo_z + hi_z);

            const float pad_x = std::min(1.5f, mw * 0.15f);
            const float pad_z = std::min(1.5f, mh * 0.15f);
            const float vis_x0 = std::max(lo_x + half_w * 0.16f, pad_x);
            const float vis_x1 = std::min(hi_x - half_w * 0.16f, mw - pad_x);
            // Keep ground contact below the top strip of the viewport so the full jagged bolt sweeps visibly from sky to earth.
            const float vis_z0 = std::max(lo_z + half_h * 0.24f, pad_z);
            const float vis_z1 = std::min(hi_z - half_h * 0.16f, mh - pad_z);
            const float bx0 = (vis_x0 <= vis_x1) ? vis_x0 : std::clamp(cam_cx, pad_x, mw - pad_x);
            const float bx1 = (vis_x0 <= vis_x1) ? vis_x1 : bx0;
            const float bz0 = (vis_z0 <= vis_z1) ? vis_z0 : std::clamp(cam_cz, pad_z, mh - pad_z);
            const float bz1 = (vis_z0 <= vis_z1) ? vis_z1 : bz0;

            // Choose a deterministic off-center strike position (15%-45% of view extent), preferring solid ground & FoW-visible tiles.
            const float ang0 = clamp01(strike.strike_u) * kTwoPi;
            const float r0 = 0.30f + 0.36f * clamp01(strike.strike_v);
            float latched_x = cam_cx;
            float latched_z = cam_cz;
            bool found_any = false;
            bool latched_water = false;
            for (uint32_t attempt = 0u; attempt < 10u; ++attempt) {
                const float ang = (attempt == 0u) ? ang0 : (ang0 + static_cast<float>(attempt) * 2.39996323f);
                const float r_frac = (attempt == 0u) ? r0 : (0.24f + 0.44f * hash01(seed + attempt * 37u + 11u));
                const float cand_x = std::clamp(cam_cx + std::cos(ang) * half_w * r_frac, bx0, bx1);
                const float cand_z = std::clamp(cam_cz + std::sin(ang) * half_h * r_frac + half_h * 0.08f, bz0, bz1);
                if (!tile_visible(world_fog_guard, cand_x, cand_z)) continue;
                const bool water = is_water_tile(world_fog_guard, cand_x, cand_z);
                if (!found_any) {
                    latched_x = cand_x;
                    latched_z = cand_z;
                    found_any = true;
                    latched_water = water;
                }
                if (!water) {
                    latched_x = cand_x;
                    latched_z = cand_z;
                    latched_water = false;
                    break;
                }
            }

            if (found_any) {
                const float latched_view_scale = std::clamp(half_h / 10.5f, 0.68f, 1.85f);
                const float depth_r = std::max(half_h * kCosTheta + 16.0f, 32.0f);
                const float dz_ctr = latched_z - cam_cz;
                const float latched_lean_z = -(1.4f + 2.4f * hash01(seed + 19u));
                const float needed_y = (1.16f * half_h + dz_ctr + latched_lean_z) / kLift;
                const float max_safe_y = (0.90f * depth_r - std::max(0.0f, (latched_z + latched_lean_z) - cam_cz) * kCosTheta) / kSinTheta;
                const float base_h = 18.5f + 5.5f * hash01(seed + 23u);
                const float latched_bolt_h = std::clamp(std::max(base_h, needed_y), 18.0f, std::max(18.5f, std::min(31.0f, max_safe_y)));
                const float latched_y_vis_top = std::clamp((half_h * 0.94f + dz_ctr) / kLift, 6.0f, latched_bolt_h * 0.88f);
                const float latched_fork_scale = std::clamp(latched_y_vis_top / 12.0f, 0.72f, 1.48f);

                anchor.has_target = true;
                anchor.sx = latched_x;
                anchor.sz = latched_z;
                anchor.ground_y = latched_water ? 0.006f : 0.0f;
                anchor.landed_on_water = latched_water;
                anchor.view_scale = latched_view_scale;
                anchor.bolt_h = latched_bolt_h;
                anchor.y_vis_top = latched_y_vis_top;
                anchor.fork_scale = latched_fork_scale;
            }
        }
    }

    if (!anchor.has_target) return;

    const float sx = anchor.sx;
    const float sz = anchor.sz;
    const float ground_y = anchor.ground_y;
    const bool landed_on_water = anchor.landed_on_water;
    const float view_scale = anchor.view_scale;
    const float bolt_h = anchor.bolt_h;
    const float y_vis_top = anchor.y_vis_top;
    const float fork_scale = anchor.fork_scale;

    if (!tile_visible(world_fog_guard, sx, sz)) return;
    if (sx < lo_x - 14.0f || sx > hi_x + 14.0f ||
        sz < lo_z - 10.0f || sz > hi_z + bolt_h * kLift + 6.0f) {
        return;
    }

    ++out.counts.lightning_strikes;

    // 1. Towering 3D Jagged Cloud-to-Ground Bolt + 2-4 Secondary Forks (0..0.48 s)
    if (age < 0.48f && bolt_int > 0.015f) {
        struct Pt3 {
            float x{0.0f};
            float y{0.0f};
            float z{0.0f};
        };
        const float lean_sign = (hash01(seed + 13u) >= 0.5f) ? 1.0f : -1.0f;
        const float lean_x = lean_sign * (1.8f + 3.0f * hash01(seed + 17u)) * std::clamp(view_scale, 0.75f, 1.55f);
        const float lean_z = -(1.4f + 2.4f * hash01(seed + 19u));

        constexpr size_t kMaxPts = 17u;
        std::array<Pt3, kMaxPts> trunk{};
        const size_t n_seg = (quality <= 0) ? 8u : 16u;
        trunk[0] = Pt3{sx + lean_x, ground_y + bolt_h, sz + lean_z};
        trunk[n_seg] = Pt3{sx, ground_y, sz};

        const float disp_scale = std::clamp(bolt_h / 20.0f, 0.85f, 1.45f) * std::clamp(view_scale, 0.75f, 1.45f);
        float amp_x = 2.05f * disp_scale;
        float amp_z = 0.85f * disp_scale;
        uint32_t disp_salt = 101u;
        for (size_t step = n_seg; step >= 2u; step /= 2u) {
            const size_t half_step = step / 2u;
            for (size_t i = 0u; i < n_seg; i += step) {
                const size_t mid = i + half_step;
                const Pt3& a = trunk[i];
                const Pt3& b = trunk[i + step];
                const float jx = (hash01(seed + disp_salt + static_cast<uint32_t>(mid) * 19u) * 2.0f - 1.0f) * amp_x;
                const float jz = (hash01(seed + disp_salt + static_cast<uint32_t>(mid) * 31u + 7u) * 2.0f - 1.0f) * amp_z;
                const float jy = (hash01(seed + disp_salt + static_cast<uint32_t>(mid) * 43u + 13u) - 0.5f) * (amp_z * 0.28f);
                trunk[mid] = Pt3{
                    0.5f * (a.x + b.x) + jx,
                    std::max(ground_y + 0.14f, 0.5f * (a.y + b.y) + jy),
                    0.5f * (a.z + b.z) + jz
                };
            }
            amp_x *= 0.54f;
            amp_z *= 0.54f;
            disp_salt += 137u;
        }

        const size_t reserve_beams = (quality <= 0) ? 20u : ((quality == 1) ? 64u : 84u);
        out.lightning_beams.reserve(out.lightning_beams.size() + reserve_beams);

        auto emit_bolt_seg = [&](const Pt3& p0, const Pt3& p1,
                                 float core_w0, float core_w1,
                                 float halo_w0, float halo_w1,
                                 float intensity,
                                 bool is_fork) {
            if (intensity < 0.015f) return;
            // Layer 1: Wide soft electric cyan-violet atmospheric corona halo
            out.lightning_beams.push_back(VfxLightningBeam3D{
                p0.x, p0.y, p0.z, halo_w0,
                p1.x, p1.y, p1.z, halo_w1,
                is_fork ? 0.44f : 0.34f,
                is_fork ? 0.58f : 0.70f,
                1.00f,
                clamp01(intensity * (is_fork ? 0.44f : 0.56f)),
                2.35f, sx, sz, 0.0f
            });
            // Layer 2: Thin blazing incandescent white-blue plasma core
            out.lightning_beams.push_back(VfxLightningBeam3D{
                p0.x, p0.y, p0.z, core_w0,
                p1.x, p1.y, p1.z, core_w1,
                is_fork ? 0.80f : 0.92f,
                is_fork ? 0.90f : 0.97f,
                1.00f,
                clamp01(intensity * (is_fork ? 0.84f : 1.00f)),
                is_fork ? 9.5f : 11.5f, sx, sz, 0.0f
            });
            out.counts.lightning_beams += 2u;
        };

        // Main jagged sky-to-ground trunk (gentle taper near ground contact)
        for (size_t i = 0u; i < n_seg; ++i) {
            const float u0 = static_cast<float>(i) / static_cast<float>(n_seg);
            const float u1 = static_cast<float>(i + 1u) / static_cast<float>(n_seg);
            const float core_w0 = lerpf(0.155f, 0.112f, u0) * view_scale;
            const float core_w1 = lerpf(0.155f, 0.112f, u1) * view_scale;
            const float halo_w0 = lerpf(0.58f, 0.44f, u0) * view_scale;
            const float halo_w1 = lerpf(0.58f, 0.44f, u1) * view_scale;
            emit_bolt_seg(trunk[i], trunk[i + 1u], core_w0, core_w1, halo_w0, halo_w1, bolt_int, false);
        }

        // Secondary downward fork branches (Medium: 3 forks, High: 4 forks + 2 fine sub-twigs)
        if (quality >= 1) {
            const float fork_fade = 1.0f - smooth01((age - 0.24f) / 0.18f);
            const float fork_base_int = bolt_int * fork_fade;
            if (fork_base_int > 0.02f) {
                const size_t fork_count = (quality >= 2) ? 4u : 3u;
                static constexpr float kForkFracY[4] = {0.74f, 0.54f, 0.36f, 0.88f};
                std::array<size_t, 4> used_nodes{};
                size_t used_count = 0u;

                for (size_t f = 0u; f < fork_count; ++f) {
                    const uint32_t fseed = seed + 701u + static_cast<uint32_t>(f) * 97u;
                    const float target_y = ground_y + y_vis_top * std::clamp(kForkFracY[f] + (hash01(fseed) - 0.5f) * 0.08f, 0.24f, 0.92f);
                    size_t best_idx = 2u;
                    float best_err = 1e9f;
                    for (size_t idx = 2u; idx + 2u < n_seg; ++idx) {
                        bool taken = false;
                        for (size_t u = 0u; u < used_count; ++u) {
                            if (used_nodes[u] == idx) { taken = true; break; }
                        }
                        if (taken) continue;
                        const float err = std::fabs(trunk[idx].y - target_y);
                        if (err < best_err) {
                            best_err = err;
                            best_idx = idx;
                        }
                    }
                    used_nodes[used_count++] = best_idx;

                    const Pt3 root = trunk[best_idx];
                    const float side = (((f & 1u) == 0u) ? -1.0f : 1.0f) * lean_sign;
                    const float reach_x = side * (2.1f + 2.6f * hash01(fseed + 11u)) * fork_scale;
                    const float drop_y = (2.6f + 3.2f * hash01(fseed + 19u)) * fork_scale;
                    const float reach_z = (hash01(fseed + 29u) * 2.0f - 1.0f) * 1.4f * fork_scale;
                    const Pt3 tip{
                        root.x + reach_x,
                        std::max(ground_y + 0.55f, root.y - drop_y),
                        root.z + reach_z
                    };

                    std::array<Pt3, 5> fpts{};
                    fpts[0] = root;
                    fpts[4] = tip;
                    float famp_x = 0.72f * fork_scale;
                    float famp_z = 0.36f * fork_scale;
                    uint32_t fsalt = 31u;
                    for (size_t step = 4u; step >= 2u; step /= 2u) {
                        const size_t hstep = step / 2u;
                        for (size_t i = 0u; i < 4u; i += step) {
                            const size_t mid = i + hstep;
                            const float jx = (hash01(fseed + fsalt + static_cast<uint32_t>(mid) * 17u) * 2.0f - 1.0f) * famp_x;
                            const float jz = (hash01(fseed + fsalt + static_cast<uint32_t>(mid) * 23u + 5u) * 2.0f - 1.0f) * famp_z;
                            fpts[mid] = Pt3{
                                0.5f * (fpts[i].x + fpts[i + step].x) + jx,
                                std::max(ground_y + 0.45f, 0.5f * (fpts[i].y + fpts[i + step].y)),
                                0.5f * (fpts[i].z + fpts[i + step].z) + jz
                            };
                        }
                        famp_x *= 0.52f;
                        famp_z *= 0.52f;
                        fsalt += 67u;
                    }

                    const float fi = fork_base_int * (0.68f + 0.22f * hash01(fseed + 41u));
                    for (size_t i = 0u; i < 4u; ++i) {
                        const float u0 = static_cast<float>(i) * 0.25f;
                        const float u1 = static_cast<float>(i + 1u) * 0.25f;
                        const float cw0 = lerpf(0.090f, 0.024f, u0) * view_scale;
                        const float cw1 = lerpf(0.090f, 0.024f, u1) * view_scale;
                        const float hw0 = lerpf(0.32f, 0.095f, u0) * view_scale;
                        const float hw1 = lerpf(0.32f, 0.095f, u1) * view_scale;
                        emit_bolt_seg(fpts[i], fpts[i + 1u], cw0, cw1, hw0, hw1, fi * lerpf(1.0f, 0.55f, u0), true);
                    }

                    // High quality: delicate 2-segment sub-twig splitting off the first 2 main forks
                    if (quality >= 2 && f < 2u) {
                        const Pt3 sroot = fpts[2];
                        const Pt3 stip{
                            sroot.x + side * (1.0f + 1.1f * hash01(fseed + 59u)) * fork_scale,
                            std::max(ground_y + 0.50f, sroot.y - (1.4f + 1.2f * hash01(fseed + 67u)) * fork_scale),
                            sroot.z + (hash01(fseed + 73u) * 2.0f - 1.0f) * 0.65f * fork_scale
                        };
                        const Pt3 smid{
                            0.5f * (sroot.x + stip.x) + (hash01(fseed + 79u) * 2.0f - 1.0f) * 0.34f * fork_scale,
                            std::max(ground_y + 0.45f, 0.5f * (sroot.y + stip.y)),
                            0.5f * (sroot.z + stip.z) + (hash01(fseed + 83u) * 2.0f - 1.0f) * 0.18f * fork_scale
                        };
                        const float sfi = fi * 0.68f;
                        emit_bolt_seg(sroot, smid, 0.048f * view_scale, 0.030f * view_scale,
                                      0.18f * view_scale, 0.11f * view_scale, sfi, true);
                        emit_bolt_seg(smid, stip, 0.030f * view_scale, 0.016f * view_scale,
                                      0.11f * view_scale, 0.06f * view_scale, sfi * 0.65f, true);
                    }
                }
            }
        }
    }

    // 2. Ground Impact Core Bloom right at bolt-ground contact (0..0.38 s)
    if (age < 0.38f) {
        const float bu = clamp01(age / 0.38f);
        const float b_env = smooth01(age / 0.015f) * (1.0f - std::pow(bu, 1.35f)) * (0.45f + 0.55f * bolt_int);
        if (b_env > 0.02f) {
            const float b_scale = std::clamp(view_scale, 0.80f, 1.35f);
            const float outer_sz = lerpf(0.95f, 2.05f, smooth01(bu / 0.14f)) * (1.0f - 0.48f * bu) * b_scale;
            out.additive_billboards.push_back(VfxBillboard3D{
                sx, ground_y + 0.24f, sz, outer_sz,
                bu, 1.0f, bu * 2.4f, hash01(seed + 151u),
                0.48f, 0.84f, 1.00f, clamp01(b_env * 0.96f),
                2.0f, 8.0f, 0.36f, 0.0f
            });
            out.additive_billboards.push_back(VfxBillboard3D{
                sx, ground_y + 0.26f, sz, outer_sz * 0.56f,
                bu, 1.0f, -bu * 3.1f, hash01(seed + 167u),
                0.92f, 0.97f, 1.00f, clamp01(b_env * 0.98f),
                2.0f, 6.0f, 0.60f, 0.0f
            });
            if (quality >= 1) {
                out.additive_discs.push_back(VfxGroundDisc3D{
                    sx, ground_y + 0.045f, sz,
                    lerpf(0.55f, 1.65f, smooth01(bu / 0.16f)) * (1.0f - 0.32f * bu),
                    bu, bu * 1.8f, 0.20f, hash01(seed + 179u),
                    0.44f, 0.84f, 1.00f, clamp01(b_env * 0.86f),
                    5.0f, 0.0f, 0.0f, 0.0f
                });
            }
        }
    }

    // 3. Expanding Horizontal Electric Shockwave / Plasma Ring hugging terrain (0..0.52 s)
    if (age < 0.52f) {
        const float ru = clamp01(age / 0.52f);
        const float ra = smooth01(ru / 0.07f) * std::pow(1.0f - smooth01((ru - 0.22f) / 0.78f), 1.25f);
        if (ra > 0.02f) {
            out.additive_discs.push_back(VfxGroundDisc3D{
                sx, ground_y + 0.12f, sz, lerpf(0.38f, 3.15f, std::pow(ru, 0.56f)),
                ru, -ru * 1.6f, lerpf(0.18f, 0.065f, ru), hash01(seed + 193u),
                0.50f, 0.88f, 1.00f, clamp01(ra * 0.94f),
                4.0f, 0.0f, 0.0f, 0.0f
            });
            if (quality >= 1 && age < 0.44f) {
                const float ru2 = clamp01(age / 0.44f);
                const float ra2 = smooth01(ru2 / 0.08f) * std::pow(1.0f - smooth01((ru2 - 0.18f) / 0.82f), 1.30f);
                if (ra2 > 0.02f) {
                    out.additive_discs.push_back(VfxGroundDisc3D{
                        sx, ground_y + 0.115f, sz, lerpf(0.24f, 2.25f, std::pow(ru2, 0.64f)),
                        ru2, ru2 * 2.1f, lerpf(0.15f, 0.055f, ru2), hash01(seed + 211u),
                        0.76f, 0.92f, 1.00f, clamp01(ra2 * 0.76f),
                        4.0f, 0.0f, 0.0f, 0.0f
                    });
                }
            }
        }
    }

    // 4. Deterministic Radial Upward Electric Sparks / Hot Embers under gravity (0..0.65 s, Medium/High)
    if (quality >= 1 && age < 0.65f) {
        const uint32_t spark_count = (quality >= 2) ? 18u : 12u;
        const float su = clamp01(age / 0.65f);
        const float dt_s = age;
        const float drag_t = (1.0f - std::exp(-dt_s * 1.55f)) / 1.55f;
        const float drag_v = std::exp(-dt_s * 1.55f);
        const float spark_fade = smooth01(su / 0.06f) * (1.0f - std::pow(su, 1.35f));
        if (spark_fade > 0.02f) {
            for (uint32_t i = 0u; i < spark_count; ++i) {
                const uint32_t ss = seed + 313u + i * 23u;
                const float ang = (static_cast<float>(i) / static_cast<float>(spark_count)) * kTwoPi +
                                  (hash01(ss) - 0.5f) * 0.36f;
                const float spd_h = 2.6f + 3.4f * hash01(ss + 1u);
                const float spd_y = 3.8f + 3.8f * hash01(ss + 2u);
                const float rh = 0.14f + spd_h * drag_t;
                float py = ground_y + 0.14f + spd_y * dt_s - 6.25f * dt_s * dt_s;
                float vy = spd_y - 12.5f * dt_s;
                if (py < ground_y + 0.05f) {
                    py = ground_y + 0.05f + std::fabs(py - (ground_y + 0.05f)) * 0.32f;
                    vy = std::fabs(vy) * 0.32f;
                }
                const float vh = spd_h * drag_v;
                const float vx = std::cos(ang) * vh;
                const float vz = std::sin(ang) * vh;
                const float vel_r = vx;
                const float vel_u = vy * kCosTheta - vz * kSinTheta;
                const float spin = std::atan2(-vel_r, vel_u);
                const bool pale_violet = ((i % 3u) == 0u);
                out.additive_billboards.push_back(VfxBillboard3D{
                    sx + std::cos(ang) * rh, py, sz + std::sin(ang) * rh,
                    (0.085f + 0.035f * hash01(ss + 3u)) * (0.45f + 0.55f * spark_fade),
                    su, 2.75f, spin, hash01(ss + 5u),
                    pale_violet ? 0.84f : 0.56f,
                    pale_violet ? 0.90f : 0.90f,
                    1.00f,
                    clamp01(spark_fade * 0.94f),
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            }
        }
        // High quality: brief electric crackle pop glints right around the ground contact point
        if (quality >= 2 && age < 0.28f) {
            const float cu = clamp01(age / 0.28f);
            for (uint32_t i = 0u; i < 3u; ++i) {
                const uint32_t cs = seed + 521u + i * 29u;
                const float ang = hash01(cs) * kTwoPi + cu * 1.4f;
                const float rad = lerpf(0.32f, 1.05f, hash01(cs + 3u)) * (0.45f + 0.55f * cu);
                const float pop = std::sin(clamp01((cu - static_cast<float>(i) * 0.14f) / 0.65f) * kPi);
                if (pop < 0.05f) continue;
                out.additive_billboards.push_back(VfxBillboard3D{
                    sx + std::cos(ang) * rad, ground_y + 0.18f + hash01(cs + 7u) * 0.36f, sz + std::sin(ang) * rad,
                    0.22f * pop, cu, 1.0f, ang * 2.0f, hash01(cs + 11u),
                    0.66f, 0.90f, 1.00f, clamp01(pop * 0.86f),
                    2.0f, 5.0f, 0.55f, 0.0f
                });
            }
        }
    }

    // 5. Residual Ground Scorch / Hot Ember Glow + Subtle Sizzling Steam Wisps (0..1.44 s, Medium/High)
    if (quality >= 1) {
        const float sc_in = smooth01(age / 0.07f);
        const float sc_out = 1.0f - smooth01((age - 0.55f) / 0.87f);
        const float sc_a = sc_in * sc_out;
        if (sc_a > 0.02f) {
            const float ember = (age < 1.15f) ? (1.0f - smooth01(age / 1.15f)) : 0.0f;
            out.alpha_discs.push_back(VfxGroundDisc3D{
                sx, ground_y + 0.020f, sz, lerpf(0.58f, 1.38f, smooth01(age / 0.20f)),
                clamp01(age / 1.42f), hash01(seed + 601u) * kTwoPi, 0.22f, hash01(seed + 607u),
                0.04f, 0.045f, 0.06f, clamp01(sc_a * (landed_on_water ? 0.22f : 0.72f)),
                0.0f, ember * (landed_on_water ? 0.35f : 1.25f), 0.0f, 0.0f
            });
        }
        if (age < 1.15f) {
            const float gu = clamp01(age / 1.15f);
            const float ga = smooth01(age / 0.05f) * (1.0f - smooth01((age - 0.15f) / 1.00f));
            if (ga > 0.02f) {
                out.additive_discs.push_back(VfxGroundDisc3D{
                    sx, ground_y + 0.032f, sz, lerpf(1.40f, 0.75f, gu),
                    gu, gu * 1.5f, 0.22f, hash01(seed + 613u),
                    0.36f, 0.78f, 1.00f, clamp01(ga * 0.54f),
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            }
        }
        if (age >= 0.06f && age < 1.18f) {
            const uint32_t wisp_count = (quality >= 2) ? 4u : 3u;
            const float wu = clamp01((age - 0.06f) / 1.12f);
            const float w_env = smooth01(wu / 0.20f) * (1.0f - smooth01((wu - 0.35f) / 0.65f));
            if (w_env > 0.03f) {
                for (uint32_t i = 0u; i < wisp_count; ++i) {
                    const uint32_t ws = seed + 641u + i * 19u;
                    const float ang = (static_cast<float>(i) / static_cast<float>(wisp_count)) * kTwoPi +
                                      hash01(ws) * 0.7f;
                    const float rad = lerpf(0.14f, 0.78f, std::pow(wu, 0.70f));
                    const float py = ground_y + lerpf(0.18f, 1.35f + hash01(ws + 3u) * 0.45f, std::pow(wu, 0.76f));
                    out.alpha_billboards.push_back(VfxBillboard3D{
                        sx + std::cos(ang) * rad, py, sz + std::sin(ang) * rad,
                        lerpf(0.28f, 0.64f, wu), wu, 1.05f,
                        (((i & 1u) == 0u) ? 1.0f : -1.0f) * wu * 1.1f, hash01(ws + 7u),
                        0.58f, 0.70f, 0.84f, clamp01(w_env * 0.28f),
                        1.0f, 0.0f, 0.0f, 0.0f
                    });
                }
            }
        }
    }

    // 6. Localized Dynamic Radial Ground Illumination (TerrainGlow) + Water Strike Ripple
    if (age < 0.48f || bolt_int > 0.02f) {
        const float flash_g = std::max(bolt_int * 2.75f,
                                       (age < 0.45f) ? ((1.0f - age / 0.45f) * 1.45f) : 0.0f);
        if (flash_g > 0.03f) {
            out.glows.push_back(VfxGlowCandidate{
                TerrainGlow{sx, sz, lerpf(6.8f, 4.4f, clamp01(age / 0.48f)), flash_g, 1.35f, 1.98f, 3.15f},
                200.0f
            });
        }
    } else if (age < 1.40f) {
        const float ember_g = (1.0f - smooth01((age - 0.48f) / 0.92f)) * 0.72f;
        if (ember_g > 0.03f) {
            out.glows.push_back(VfxGlowCandidate{
                TerrainGlow{sx, sz, 2.3f, ember_g, 0.92f, 1.42f, 2.10f},
                95.0f
            });
        }
    }
    if (landed_on_water && age < 0.65f && out.ripples.size() < 16u) {
        out.ripples.push_back(WaterRipple{sx, sz, clamp01(age / 0.65f) * 0.65f, 1.85f});
    }
}

}  // namespace

void collect_storm_rain_vfx(float min_tx, float max_tx,
                            float min_tz, float max_tz,
                            float map_w, float map_h,
                            float time_sec,
                            int32_t quality,
                            float lightning_flash,
                            const ants::sim::WorldState* world_fog_guard,
                            VfxFrameData& out,
                            const StormLightningSample* lightning_strike,
                            StormLightningAnchor* lightning_anchor) {
    const int32_t q = std::clamp(quality, 0, 3);
#if defined(__EMSCRIPTEN__)
    const int drops_per_cell = (q == 0) ? 4 : ((q == 1) ? 7 : 18);
    const int max_drops = (q == 0) ? 190 : ((q == 1) ? 350 : 960);
    const int splashes_per_cell = (q == 0) ? 1 : ((q == 1) ? 2 : 5);
    const int max_splashes = (q == 0) ? 34 : ((q == 1) ? 58 : 150);
#else
    const int drops_per_cell = (q == 0) ? 6 : ((q == 1) ? 11 : 18);
    const int max_drops = (q == 0) ? 320 : ((q == 1) ? 580 : 960);
    const int splashes_per_cell = (q == 0) ? 2 : ((q == 1) ? 3 : 5);
    const int max_splashes = (q == 0) ? 56 : ((q == 1) ? 96 : 150);
#endif
    const float flash = clamp01(lightning_flash);
    const float t = std::isfinite(time_sec) ? time_sec : 0.0f;

    const float lo_x = std::min(min_tx, max_tx);
    const float hi_x = std::max(min_tx, max_tx);
    const float lo_z = std::min(min_tz, max_tz);
    const float hi_z = std::max(min_tz, max_tz);

    // Fixed world-space grid cells: zooming in/out keeps steady world density and zero drop jumping/teleporting.
    constexpr float kCell = 6.0f;
    constexpr float kBoxH = 10.5f;
    const float vx0 = lo_x - 2.0f;
    const float vx1 = hi_x + 2.0f;
    const float vz0 = lo_z - 2.0f;
    const float vz1 = hi_z + 4.5f;

    const float vis_area = std::max(1.0f, (vx1 - vx0) * (vz1 - vz0));
    const float est_drops = (vis_area / (kCell * kCell)) * static_cast<float>(drops_per_cell);
    const float drop_keep = (est_drops > static_cast<float>(max_drops))
        ? (static_cast<float>(max_drops) / est_drops)
        : 1.0f;
    const uint32_t drop_hard_cap = static_cast<uint32_t>(max_drops + max_drops / 4);

    // Pad upwind cell bounds (+X for vx < 0, -Z for vz > 0) so ballistic drops drifting into view never clip at borders.
    int32_t cx0 = static_cast<int32_t>(std::floor(vx0 / kCell));
    int32_t cx1 = static_cast<int32_t>(std::floor((vx1 + 4.0f) / kCell));
    int32_t cz0 = static_cast<int32_t>(std::floor((vz0 - 1.5f) / kCell));
    int32_t cz1 = static_cast<int32_t>(std::floor(vz1 / kCell));
    clamp_cell_range(cx0, cx1, 44);
    clamp_cell_range(cz0, cz1, 44);

    const size_t reserve_drops = static_cast<size_t>(
        std::min<float>(static_cast<float>(drop_hard_cap), std::ceil(est_drops)));
    out.alpha_billboards.reserve(out.alpha_billboards.size() + reserve_drops);

    for (int32_t cz = cz0; cz <= cz1; ++cz) {
        for (int32_t cx = cx0; cx <= cx1; ++cx) {
            for (int k = 0; k < drops_per_cell; ++k) {
                const uint32_t base_s = weather_cell_seed(cx, cz, static_cast<uint32_t>(k), 0x52A10001u);
                if (drop_keep < 0.999f && hash01(base_s + 43u) > drop_keep) continue;

                const float h1 = hash01(base_s + 7u);
                const float h3 = hash01(base_s + 19u);
                const float h4 = hash01(base_s + 29u);
                const float vy = -(13.5f + 4.5f * h3);
                const float vx = -(3.5f + 0.9f * h3);
                const float vz = 0.65f + 0.25f * h3;
                const float fall_dur = kBoxH / (-vy);

                const float raw_cyc = t / fall_dur + h1;
                const float fl_cyc = std::floor(raw_cyc);
                const uint32_t cyc_id = static_cast<uint32_t>(static_cast<int32_t>(fl_cyc));
                const float u = raw_cyc - fl_cyc;
                const float py = kBoxH * (1.0f - u);
                const float h_fade = smooth01(py / 0.85f) * smooth01((kBoxH - py) / 1.40f);
                if (h_fade < 0.03f) continue;

                const uint32_t cs = base_s ^ (cyc_id * 0x9E3779B9u);
                const float h0 = hash01(cs + 1u);
                const float h2 = hash01(cs + 13u);
                const float travel_t = u * fall_dur;
                const float wx = (static_cast<float>(cx) + h0) * kCell + vx * travel_t;
                const float wz = (static_cast<float>(cz) + h2) * kCell + vz * travel_t;
                if (wx < vx0 || wx > vx1 || wz < vz0 || wz > vz1) continue;
                if (!tile_visible(world_fog_guard, wx, wz)) continue;
                if (out.counts.rain_drops >= drop_hard_cap) continue;

                const float alpha = (0.28f + 0.22f * h4 + 0.12f * flash) * h_fade;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    wx, py, wz, 0.020f + 0.011f * h4,
                    0.0f, 22.0f + 12.0f * h3, -0.34f - 0.04f * h4, h0,
                    0.76f + 0.18f * flash, 0.87f + 0.11f * flash, 0.99f, alpha,
                    5.0f, 0.0f, 0.0f, 0.0f
                });
                ++out.counts.rain_drops;
            }
        }
    }

    const float mw = std::max(1.0f, map_w);
    const float mh = std::max(1.0f, map_h);
    const float sx0 = std::max(0.25f, lo_x - 1.0f);
    const float sx1 = std::min(mw - 0.25f, hi_x + 1.0f);
    const float sz0 = std::max(0.25f, lo_z - 1.0f);
    const float sz1 = std::min(mh - 0.25f, hi_z + 1.0f);
    if (sx1 > sx0 && sz1 > sz0) {
        const float splash_area = (sx1 - sx0) * (sz1 - sz0);
        const float est_splashes = (splash_area / (kCell * kCell)) * static_cast<float>(splashes_per_cell);
        const float splash_keep = (est_splashes > static_cast<float>(max_splashes))
            ? (static_cast<float>(max_splashes) / est_splashes)
            : 1.0f;
        const uint32_t splash_hard_cap = static_cast<uint32_t>(max_splashes + max_splashes / 4);

        int32_t scx0 = static_cast<int32_t>(std::floor(sx0 / kCell));
        int32_t scx1 = static_cast<int32_t>(std::floor(sx1 / kCell));
        int32_t scz0 = static_cast<int32_t>(std::floor(sz0 / kCell));
        int32_t scz1 = static_cast<int32_t>(std::floor(sz1 / kCell));
        clamp_cell_range(scx0, scx1, 44);
        clamp_cell_range(scz0, scz1, 44);

        const size_t reserve_splashes = static_cast<size_t>(
            std::min<float>(static_cast<float>(splash_hard_cap), std::ceil(est_splashes)));
        out.alpha_discs.reserve(out.alpha_discs.size() + reserve_splashes);

        for (int32_t cz = scz0; cz <= scz1; ++cz) {
            for (int32_t cx = scx0; cx <= scx1; ++cx) {
                for (int j = 0; j < splashes_per_cell; ++j) {
                    const uint32_t base_s = weather_cell_seed(cx, cz, static_cast<uint32_t>(j), 0x52B70003u);
                    if (splash_keep < 0.999f && hash01(base_s + 47u) > splash_keep) continue;

                    const float per = 0.44f + 0.28f * hash01(base_s + 3u);
                    const float ph = hash01(base_s + 11u);
                    const float raw_cyc = t / per + ph;
                    const float fl_cyc = std::floor(raw_cyc);
                    const uint32_t cyc_id = static_cast<uint32_t>(static_cast<int32_t>(fl_cyc));
                    const float u = raw_cyc - fl_cyc;
                    if (u >= 0.78f) continue;
                    const float su = u / 0.78f;

                    const uint32_t cs = base_s ^ (cyc_id * 0x9E3779B9u);
                    const float sx = (static_cast<float>(cx) + hash01(cs + 5u)) * kCell;
                    const float sz = (static_cast<float>(cz) + hash01(cs + 17u)) * kCell;
                    if (sx < sx0 || sx > sx1 || sz < sz0 || sz > sz1) continue;
                    if (!tile_visible(world_fog_guard, sx, sz)) continue;
                    const float env = smooth01(su / 0.16f) * (1.0f - smooth01((su - 0.26f) / 0.74f));
                    if (env < 0.03f) continue;
                    if (out.counts.rain_splashes >= splash_hard_cap) continue;

                    const float max_r = 0.22f + 0.11f * hash01(cs + 23u);
                    out.alpha_discs.push_back(VfxGroundDisc3D{
                        sx, 0.04f, sz, lerpf(0.055f, max_r, std::pow(su, 0.65f)),
                        su, hash01(cs + 31u) * kTwoPi, lerpf(0.16f, 0.07f, su), hash01(cs + 37u),
                        0.76f + 0.16f * flash, 0.89f + 0.09f * flash, 1.00f, env * (0.42f + 0.16f * flash),
                        4.0f, 0.0f, 0.0f, 0.0f
                    });
                    ++out.counts.rain_splashes;
                }
            }
        }
    }

    emit_storm_ground_lightning(lo_x, hi_x, lo_z, hi_z, map_w, map_h, q,
                                lightning_strike, world_fog_guard, out, lightning_anchor);
}

void collect_snow_storm_vfx(float min_tx, float max_tx,
                            float min_tz, float max_tz,
                            float map_w, float map_h,
                            float time_sec,
                            int32_t quality,
                            float wind_gust,
                            const ants::sim::WorldState* world_fog_guard,
                            VfxFrameData& out) {
    const int32_t q = std::clamp(quality, 0, 3);
#if defined(__EMSCRIPTEN__)
    const int flakes_per_cell = (q == 0) ? 3 : ((q == 1) ? 6 : 17);
    const int max_flakes = (q == 0) ? 170 : ((q == 1) ? 310 : 880);
    const int puffs_per_cell = (q == 0) ? 1 : ((q == 1) ? 1 : 3);
    const int max_puffs = (q == 0) ? 22 : ((q == 1) ? 40 : 108);
#else
    const int flakes_per_cell = (q == 0) ? 5 : ((q == 1) ? 10 : 17);
    const int max_flakes = (q == 0) ? 280 : ((q == 1) ? 520 : 880);
    const int puffs_per_cell = (q == 0) ? 1 : ((q == 1) ? 2 : 3);
    const int max_puffs = (q == 0) ? 36 : ((q == 1) ? 64 : 108);
#endif
    const float gust = clamp01(wind_gust);
    const float t = std::isfinite(time_sec) ? time_sec : 0.0f;

    const float lo_x = std::min(min_tx, max_tx);
    const float hi_x = std::max(min_tx, max_tx);
    const float lo_z = std::min(min_tz, max_tz);
    const float hi_z = std::max(min_tz, max_tz);

    // Fixed world-space grid cells: zooming in/out preserves steady snow density and zero flake teleporting.
    constexpr float kCell = 6.0f;
    constexpr float kBoxH = 10.5f;
    const float vx0 = lo_x - 2.0f;
    const float vx1 = hi_x + 2.0f;
    const float vz0 = lo_z - 2.0f;
    const float vz1 = hi_z + 4.5f;

    const float vis_area = std::max(1.0f, (vx1 - vx0) * (vz1 - vz0));
    const float est_flakes = (vis_area / (kCell * kCell)) * static_cast<float>(flakes_per_cell);
    const float flake_keep = (est_flakes > static_cast<float>(max_flakes))
        ? (static_cast<float>(max_flakes) / est_flakes)
        : 1.0f;
    const uint32_t flake_hard_cap = static_cast<uint32_t>(max_flakes + max_flakes / 4);

    // Pad upwind cell bounds to cover slow drifting flakes + sinusoidal wind flutter entering the viewport.
    int32_t cx0 = static_cast<int32_t>(std::floor((vx0 - 1.5f) / kCell));
    int32_t cx1 = static_cast<int32_t>(std::floor((vx1 + 10.8f) / kCell));
    int32_t cz0 = static_cast<int32_t>(std::floor((vz0 - 4.8f) / kCell));
    int32_t cz1 = static_cast<int32_t>(std::floor((vz1 + 1.5f) / kCell));
    clamp_cell_range(cx0, cx1, 48);
    clamp_cell_range(cz0, cz1, 48);

    const size_t reserve_flakes = static_cast<size_t>(
        std::min<float>(static_cast<float>(flake_hard_cap), std::ceil(est_flakes)));
    out.alpha_billboards.reserve(out.alpha_billboards.size() + reserve_flakes);

    const float swirl_amp = 0.44f + 0.32f * gust;
    for (int32_t cz = cz0; cz <= cz1; ++cz) {
        for (int32_t cx = cx0; cx <= cx1; ++cx) {
            for (int k = 0; k < flakes_per_cell; ++k) {
                const uint32_t base_s = weather_cell_seed(cx, cz, static_cast<uint32_t>(k), 0x534E0001u);
                if (flake_keep < 0.999f && hash01(base_s + 53u) > flake_keep) continue;

                const float h1 = hash01(base_s + 7u);
                const float h3 = hash01(base_s + 19u);
                const float h4 = hash01(base_s + 29u);
                const float h5 = hash01(base_s + 37u);
                const float vy = -(1.55f + 1.05f * h3);
                const float vx = -(0.95f + 0.35f * h3);
                const float vz = 0.32f + 0.18f * h4;
                const float fall_dur = kBoxH / (-vy);

                const float raw_cyc = t / fall_dur + h1;
                const float fl_cyc = std::floor(raw_cyc);
                const uint32_t cyc_id = static_cast<uint32_t>(static_cast<int32_t>(fl_cyc));
                const float u = raw_cyc - fl_cyc;
                const float py = kBoxH * (1.0f - u);
                const float h_fade = smooth01(py / 0.70f) * smooth01((kBoxH - py) / 1.40f);
                if (h_fade < 0.03f) continue;

                const uint32_t cs = base_s ^ (cyc_id * 0x9E3779B9u);
                const float h0 = hash01(cs + 1u);
                const float h2 = hash01(cs + 13u);
                const float travel_t = u * fall_dur;
                const float swirl_x = std::sin(t * (1.25f + 1.10f * h4) + h0 * kTwoPi) * swirl_amp
                                    - gust * 0.55f * (1.0f - u);
                const float swirl_z = std::cos(t * (1.05f + 0.95f * h5) + h2 * kTwoPi) * (swirl_amp * 0.78f)
                                    + gust * 0.22f * (1.0f - u);
                const float wx = (static_cast<float>(cx) + h0) * kCell + vx * travel_t + swirl_x;
                const float wz = (static_cast<float>(cz) + h2) * kCell + vz * travel_t + swirl_z;
                if (wx < vx0 || wx > vx1 || wz < vz0 || wz > vz1) continue;
                if (!tile_visible(world_fog_guard, wx, wz)) continue;
                if (out.counts.snow_flakes >= flake_hard_cap) continue;

                const float size = 0.055f + 0.068f * (h4 * h4);
                const float spin = t * (0.75f + 1.25f * h5) * (((k & 1) != 0) ? 1.0f : -1.0f) + h0 * kTwoPi;
                const float alpha = (0.44f + 0.38f * h4) * h_fade;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    wx, py, wz, size,
                    0.0f, 1.0f, spin, h0,
                    0.88f + 0.10f * h5, 0.94f + 0.05f * h5, 1.00f, alpha,
                    6.0f, 0.0f, 0.0f, 0.0f
                });
                ++out.counts.snow_flakes;
            }
        }
    }

    const float mw = std::max(1.0f, map_w);
    const float mh = std::max(1.0f, map_h);
    const float sx0 = std::max(0.25f, lo_x - 1.0f);
    const float sx1 = std::min(mw - 0.25f, hi_x + 1.0f);
    const float sz0 = std::max(0.25f, lo_z - 1.0f);
    const float sz1 = std::min(mh - 0.25f, hi_z + 1.0f);
    if (sx1 <= sx0 || sz1 <= sz0) return;

    const float puff_area = (sx1 - sx0) * (sz1 - sz0);
    const float est_puffs = (puff_area / (kCell * kCell)) * static_cast<float>(puffs_per_cell);
    const float puff_keep = (est_puffs > static_cast<float>(max_puffs))
        ? (static_cast<float>(max_puffs) / est_puffs)
        : 1.0f;
    const uint32_t puff_hard_cap = static_cast<uint32_t>(max_puffs + max_puffs / 4);

    int32_t scx0 = static_cast<int32_t>(std::floor(sx0 / kCell));
    int32_t scx1 = static_cast<int32_t>(std::floor((sx1 + 1.2f) / kCell));
    int32_t scz0 = static_cast<int32_t>(std::floor((sz0 - 0.6f) / kCell));
    int32_t scz1 = static_cast<int32_t>(std::floor(sz1 / kCell));
    clamp_cell_range(scx0, scx1, 44);
    clamp_cell_range(scz0, scz1, 44);

    const size_t reserve_puffs = static_cast<size_t>(
        std::min<float>(static_cast<float>(puff_hard_cap), std::ceil(est_puffs)));
    out.alpha_discs.reserve(out.alpha_discs.size() + reserve_puffs);

    for (int32_t cz = scz0; cz <= scz1; ++cz) {
        for (int32_t cx = scx0; cx <= scx1; ++cx) {
            for (int j = 0; j < puffs_per_cell; ++j) {
                const uint32_t base_s = weather_cell_seed(cx, cz, static_cast<uint32_t>(j), 0x53500003u);
                if (puff_keep < 0.999f && hash01(base_s + 59u) > puff_keep) continue;

                const float per = 1.80f + 1.30f * hash01(base_s + 3u);
                const float ph = hash01(base_s + 11u);
                const float raw_cyc = t / per + ph;
                const float fl_cyc = std::floor(raw_cyc);
                const uint32_t cyc_id = static_cast<uint32_t>(static_cast<int32_t>(fl_cyc));
                const float u = raw_cyc - fl_cyc;
                if (u >= 0.84f) continue;
                const float su = u / 0.84f;

                const uint32_t cs = base_s ^ (cyc_id * 0x9E3779B9u);
                const float sx = (static_cast<float>(cx) + hash01(cs + 5u)) * kCell - (0.35f + 0.45f * gust) * su;
                const float sz = (static_cast<float>(cz) + hash01(cs + 17u)) * kCell + (0.14f + 0.18f * gust) * su;
                if (sx < sx0 || sx > sx1 || sz < sz0 || sz > sz1) continue;
                if (!tile_visible(world_fog_guard, sx, sz)) continue;
                const float env = smooth01(su / 0.28f) * (1.0f - smooth01((su - 0.32f) / 0.68f));
                if (env < 0.03f) continue;
                if (out.counts.snow_puffs >= puff_hard_cap) continue;

                const float max_r = 0.44f + 0.24f * hash01(cs + 23u);
                out.alpha_discs.push_back(VfxGroundDisc3D{
                    sx, 0.035f, sz, lerpf(0.16f, max_r, std::pow(su, 0.70f)),
                    su, hash01(cs + 31u) * kTwoPi, 0.24f, hash01(cs + 37u),
                    0.86f, 0.93f, 1.00f, env * (0.20f + 0.14f * gust),
                    6.0f, 0.0f, 0.0f, 0.0f
                });
                ++out.counts.snow_puffs;
            }
        }
    }
}

}  // namespace ants::app::render3d
