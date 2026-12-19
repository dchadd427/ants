// VOLCANO.LVL hazard VFX (#418): crater fire and embers, warning plumes and ground sparks, molten globule arcs,
// splash bursts, burning ants, steam over cooling crust, thermal glow under the flying decks and the warm
// terrain lights of every vent and pool. Pure CPU; every Y is ground-relative (the renderer lifts it).
#include "ants_app/render3d/vfx_3d.hpp"

#include <algorithm>
#include <cmath>

namespace ants::app::render3d {

namespace {

constexpr float kTwoPi = 6.28318530718f;

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
float smooth01(float v) noexcept { const float c = clamp01(v); return c * c * (3.0f - 2.0f * c); }
float lerpf(float a, float b, float u) noexcept { return a + (b - a) * u; }
float hash01(uint32_t s) noexcept {
    s ^= s >> 16u;
    s *= 0x7feb352du;
    s ^= s >> 15u;
    s *= 0x846ca68bu;
    s ^= s >> 16u;
    return static_cast<float>(s & 0x00ffffffu) / static_cast<float>(0x01000000u);
}

void billboard(std::vector<VfxBillboard3D>& out, float x, float y, float z, float size, float age, float aspect,
               float spin, float seed, float r, float g, float b, float a, float kind, float p0 = 0.0f, float p1 = 0.0f) {
    out.push_back(VfxBillboard3D{x, y, z, size, age, aspect, spin, seed, r, g, b, a, kind, p0, p1, 0.0f});
}

// Smoke column from a crater or a cooling pool: `density` 0..1, `dark` 0 = white steam, 1 = black ash.
void smoke_column(VfxFrameData& out, float x, float y0, float z, float time_sec, uint32_t seed, int count,
                  float rise, float width, float density, float dark) {
    for (int i = 0; i < count; ++i) {
        const uint32_t s = seed * 131u + static_cast<uint32_t>(i) * 17u;
        const float cyc = std::fmod(time_sec * (0.22f + 0.08f * hash01(s)) + hash01(s + 1u), 1.0f);
        const float env = smooth01(cyc / 0.18f) * (1.0f - smooth01((cyc - 0.45f) / 0.55f));
        if (env * density < 0.02f) continue;
        const float drift = std::sin(time_sec * 0.4f + hash01(s + 2u) * kTwoPi) * 0.35f * cyc;
        const float tone = lerpf(0.62f, 0.10f, dark) * (0.85f + 0.3f * hash01(s + 3u));
        billboard(out.alpha_billboards, x + drift + (hash01(s + 4u) - 0.5f) * 0.3f, y0 + cyc * rise,
                  z + (hash01(s + 5u) - 0.5f) * 0.3f - cyc * 0.25f, width * (0.45f + 0.9f * cyc), cyc, 1.0f,
                  cyc * (hash01(s + 6u) > 0.5f ? 1.2f : -1.2f), hash01(s + 7u),
                  tone * 1.04f, tone, tone * 0.97f, env * density * 0.62f, 1.0f, dark * 0.6f);
    }
}

// Embers drifting up out of a hot spot.
void embers(VfxFrameData& out, float x, float y0, float z, float time_sec, uint32_t seed, int count, float spread,
            float rise, float intensity) {
    for (int i = 0; i < count; ++i) {
        const uint32_t s = seed * 977u + static_cast<uint32_t>(i) * 29u;
        const float cyc = std::fmod(time_sec * (0.55f + 0.5f * hash01(s)) + hash01(s + 1u), 1.0f);
        const float ang = hash01(s + 2u) * kTwoPi;
        const float rad = spread * std::sqrt(hash01(s + 3u)) + cyc * 0.18f;
        const float a = (1.0f - cyc) * smooth01(cyc / 0.1f) * intensity;
        if (a < 0.02f) continue;
        billboard(out.additive_billboards, x + std::cos(ang) * rad + std::sin(time_sec * 2.0f + ang) * 0.06f,
                  y0 + cyc * rise, z + std::sin(ang) * rad, 0.035f + 0.03f * hash01(s + 4u), cyc, 2.6f,
                  std::sin(ang) * 0.3f, hash01(s + 5u), 1.0f, lerpf(0.75f, 0.28f, cyc), 0.08f, a, 3.0f);
    }
}

// A molten globule flying from the crater to its landing spot, with a fading trail.
// `bend` swings the path sideways (tiles) so the arc reads even from the near top-down gameplay camera.
void globule(VfxFrameData& out, float x0, float y0, float z0, float x1, float z1, float peak, float bend, float u,
             uint32_t seed) {
    const float len = std::max(std::hypot(x1 - x0, z1 - z0), 1e-3f);
    const float nx = -(z1 - z0) / len, nz = (x1 - x0) / len;
    for (int k = 0; k < 9; ++k) {
        const float t = u - static_cast<float>(k) * 0.022f;
        if (t < 0.0f || t > 1.0f) continue;
        const float swing = bend * std::sin(3.14159265f * t);
        const float x = lerpf(x0, x1, t) + nx * swing;
        const float z = lerpf(z0, z1, t) + nz * swing;
        const float y = lerpf(y0, 0.05f, t) + 4.0f * peak * t * (1.0f - t);
        const float tail = 1.0f - static_cast<float>(k) * 0.1f;
        billboard(out.additive_billboards, x, y, z, (0.30f + 0.10f * hash01(seed)) * tail, 0.15f + 0.2f * t, 1.0f,
                  t * 3.0f, hash01(seed + static_cast<uint32_t>(k)), 1.0f, 0.62f, 0.18f, 0.95f * tail, 0.0f, 1.0f);
        if (k == 0) {
            billboard(out.additive_billboards, x, y, z, 0.55f, t, 1.0f, 0.0f, hash01(seed + 9u),
                      1.0f, 0.55f, 0.12f, 0.6f, 2.0f, 6.0f, 0.4f);
        }
    }
}

void burning_ant(VfxFrameData& out, float x, float z, uint32_t id, float time_sec) {
    const float ph = hash01(id * 37u + 11u);
    for (int i = 0; i < 4; ++i) {
        const float cyc = std::fmod(time_sec * (1.7f + static_cast<float>(i) * 0.25f) + ph + static_cast<float>(i) * 0.27f, 1.0f);
        const float ang = static_cast<float>(i) * 1.57f + time_sec * 2.2f;
        const float rad = 0.15f * (1.0f - cyc * 0.5f);
        const float env = smooth01(cyc / 0.15f) * (1.0f - smooth01((cyc - 0.35f) / 0.65f));
        billboard(out.alpha_billboards, x + std::cos(ang) * rad, 0.18f + cyc * 0.8f, z + std::sin(ang) * rad,
                  0.38f * (0.6f + 0.6f * env), cyc, 1.4f, std::sin(time_sec * 5.0f + static_cast<float>(i)) * 0.22f,
                  ph + static_cast<float>(i) * 0.19f, 1.0f, 0.6f, 0.1f, env * 0.9f, 0.0f, 0.45f);
    }
    const float scyc = std::fmod(time_sec * 1.1f + ph, 1.0f);
    billboard(out.alpha_billboards, x + std::sin(time_sec * 2.4f + ph * 6.0f) * 0.1f, 0.55f + scyc * 1.1f, z,
              lerpf(0.22f, 0.55f, scyc), scyc, 1.0f, scyc * 1.4f, ph, 0.12f, 0.11f, 0.11f,
              smooth01(scyc / 0.2f) * (1.0f - scyc) * 0.62f, 1.0f);
    embers(out, x, 0.25f, z, time_sec, id + 401u, 4, 0.15f, 0.9f, 0.9f);
    out.glows.push_back(VfxGlowCandidate{TerrainGlow{x, z, 1.6f, 0.9f, 2.0f, 0.62f, 0.12f}, 58.0f});
}

}  // namespace

void collect_volcano_vfx(const ants::sim::Grid& grid,
                         const ants::sim::WorldState* world,
                         float time_sec,
                         float tick_frac,
                         VfxFrameData& out) {
    using ants::sim::HazardPhase;
    const auto& hz = grid.hazards();
    if (!grid.volcano() || !hz.active()) return;
    tick_frac = clamp01(tick_frac);
    constexpr float kCraterY = kVolcanoConeHeight - 0.18f;
    for (size_t i = 0; i < hz.vent_count(); ++i) {
        const auto& layout = hz.vent_layout(i);
        const auto& st = hz.vent(i);
        const float cx = static_cast<float>(layout.cone.x) + 1.0f;
        const float cz = static_cast<float>(layout.cone.y) + 1.0f;
        const float tx = static_cast<float>(st.target.x) + 0.5f;
        const float tz = static_cast<float>(st.target.y) + 0.5f;
        const uint32_t seed = static_cast<uint32_t>(i) * 7919u + st.eruption * 104729u;
        const float len = static_cast<float>(std::max(1, st.phase_length));
        const float u = clamp01((static_cast<float>(st.phase_tick) + tick_frac) / len);

        // Every crater simmers: a low flame, a thin ash column, embers and a warm light on the terrace.
        const bool hot = st.phase == HazardPhase::Warning || st.phase == HazardPhase::Erupting;
        const float heat = st.phase == HazardPhase::Warning ? smooth01(u) : (st.phase == HazardPhase::Erupting ? 1.0f : 0.0f);
        out.fire_emitters.push_back(FireEmitter3D{cx, kCraterY - 0.12f, cz, 0.85f + 0.55f * heat, 0.20f + 0.08f * heat,
                                                  0.45f + 0.9f * heat, 0.20f + 0.08f * heat, time_sec + static_cast<float>(i) * 1.7f});
        smoke_column(out, cx, kCraterY + 0.2f, cz, time_sec, seed + 1u, hot ? 9 : 5, hot ? 5.5f : 3.6f,
                     hot ? 1.1f : 0.75f, hot ? 0.55f + 0.45f * heat : 0.4f, hot ? 0.85f : 0.55f);
        embers(out, cx, kCraterY, cz, time_sec, seed + 2u, hot ? 14 : 5, 0.3f, hot ? 2.6f : 1.4f, hot ? 1.0f : 0.6f);
        out.glows.push_back(VfxGlowCandidate{TerrainGlow{cx, cz, 2.4f + 1.4f * heat, 0.75f + 0.5f * heat, 1.9f, 0.55f, 0.12f},
                                             40.0f + 30.0f * heat});

        if (st.phase == HazardPhase::Warning) {
            // The crater boils white-hot and a pulsing flare rises; sparks and heat smoke leave the target patch.
            const float pulse = 0.5f + 0.5f * std::sin(time_sec * lerpf(5.0f, 15.0f, u));
            billboard(out.additive_billboards, cx, kCraterY + 0.25f + 0.35f * u, cz, lerpf(0.6f, 1.4f, u) * (0.8f + 0.2f * pulse),
                      u, 1.0f, time_sec * 0.6f, hash01(seed + 3u), 1.0f, lerpf(0.55f, 0.85f, u), lerpf(0.12f, 0.45f, u),
                      (0.35f + 0.5f * u) * (0.7f + 0.3f * pulse), 2.0f, 8.0f, 0.5f);
            embers(out, tx, 0.04f, tz, time_sec, seed + 4u, 10 + static_cast<int>(u * 14.0f), 1.35f, 1.1f + u, 0.55f + 0.45f * u);
            smoke_column(out, tx, 0.1f, tz, time_sec, seed + 5u, 4, 1.6f, 0.6f, 0.25f + 0.35f * u, 0.35f);
            out.glows.push_back(VfxGlowCandidate{TerrainGlow{tx, tz, 1.8f + 0.8f * u, 0.35f + 0.55f * u * pulse, 2.0f, 0.42f, 0.06f}, 62.0f});
        } else if (st.phase == HazardPhase::Erupting) {
            // A fountain of incandescent globules arcs from the crater onto the target patch.
            billboard(out.additive_billboards, cx, kCraterY + 0.5f, cz, 1.6f, u, 1.0f, u * 2.0f, hash01(seed + 6u),
                      1.0f, 0.82f, 0.4f, 0.9f * (1.0f - 0.4f * u), 2.0f, 10.0f, 0.4f);
            for (int g = 0; g < 11; ++g) {
                const uint32_t gs = seed + 50u + static_cast<uint32_t>(g) * 13u;
                const float start = static_cast<float>(g) / 11.0f * 0.45f;
                const float gu = (u - start) / 0.55f;
                if (gu < 0.0f || gu > 1.05f) continue;
                const float lx = tx + (hash01(gs) - 0.5f) * 2.4f;
                const float lz = tz + (hash01(gs + 1u) - 0.5f) * 2.4f;
                globule(out, cx + (hash01(gs + 2u) - 0.5f) * 0.3f, kCraterY + 0.2f, cz, lx, lz,
                        2.4f + 1.4f * hash01(gs + 3u), (hash01(gs + 4u) - 0.5f) * 5.0f, std::min(gu, 1.0f), gs);
            }
            smoke_column(out, cx, kCraterY + 0.3f, cz, time_sec, seed + 7u, 6, 6.0f, 1.5f, 0.8f, 1.0f);
            out.glows.push_back(VfxGlowCandidate{TerrainGlow{tx, tz, 2.4f, 0.9f, 2.1f, 0.6f, 0.1f}, 75.0f});
        } else if (st.phase == HazardPhase::ActiveLava) {
            // Splash burst on impact, then bubbling pops, heat shimmer smoke and a strong warm light.
            if (u < 0.16f) {
                const float s = u / 0.16f;
                billboard(out.additive_billboards, tx, 0.3f + 0.2f * s, tz, lerpf(1.2f, 2.6f, s), s, 1.0f, s,
                          hash01(seed + 8u), 1.0f, 0.62f, 0.16f, (1.0f - s) * 0.95f, 2.0f, 9.0f, 0.45f);
                out.additive_discs.push_back(VfxGroundDisc3D{tx, 0.04f, tz, lerpf(0.8f, 2.6f, std::sqrt(s)), s, -s,
                                                             lerpf(0.2f, 0.08f, s), hash01(seed + 9u), 1.0f, 0.5f, 0.1f,
                                                             (1.0f - s) * 0.9f, 1.0f, 0.0f, 0.0f, 0.0f});
                for (int d = 0; d < 16; ++d) {
                    const uint32_t ds = seed + 300u + static_cast<uint32_t>(d) * 7u;
                    const float ang = hash01(ds) * kTwoPi;
                    const float sp = 0.8f + 1.4f * hash01(ds + 1u);
                    const float x = tx + std::cos(ang) * sp * s * 1.3f;
                    const float z = tz + std::sin(ang) * sp * s * 1.3f;
                    const float y = 0.1f + (2.2f * hash01(ds + 2u) + 0.6f) * s * (1.0f - s) * 2.0f;
                    billboard(out.additive_billboards, x, y, z, 0.09f, s, 2.2f, ang, hash01(ds + 3u),
                              1.0f, 0.55f, 0.1f, (1.0f - s) * 0.95f, 3.0f);
                }
            }
            for (int b = 0; b < 6; ++b) {
                const uint32_t bs = seed + 500u + static_cast<uint32_t>(b) * 31u;
                const float cyc = std::fmod(time_sec * (0.9f + 0.6f * hash01(bs)) + hash01(bs + 1u), 1.0f);
                if (cyc > 0.22f) continue;
                const float bx = tx + (hash01(bs + 2u) - 0.5f) * 2.2f * (1.0f - 0.6f * u);
                const float bz = tz + (hash01(bs + 3u) - 0.5f) * 2.2f * (1.0f - 0.6f * u);
                embers(out, bx, 0.03f, bz, time_sec, bs + 4u, 3, 0.06f, 0.55f, (1.0f - cyc / 0.22f) * (1.0f - 0.7f * u));
            }
            smoke_column(out, tx, 0.15f, tz, time_sec, seed + 10u, 5, 2.4f, 0.9f, 0.35f + 0.2f * u, 0.45f);
            out.glows.push_back(VfxGlowCandidate{TerrainGlow{tx, tz, 2.6f, 0.75f - 0.3f * u, 2.2f, 0.5f, 0.08f}, 80.0f});
        } else if (st.phase == HazardPhase::Cooling) {
            smoke_column(out, tx, 0.1f, tz, time_sec, seed + 11u, 6, 2.0f, 0.85f, 0.55f * (1.0f - u), 0.15f);
            out.glows.push_back(VfxGlowCandidate{TerrainGlow{tx, tz, 2.0f, 0.45f * (1.0f - u), 1.6f, 0.32f, 0.05f}, 45.0f});
        }
    }

    // Ants that stand in a molten pool catch fire.
    if (world != nullptr) {
        for (const auto& ant : world->ants) {
            if (!hz.lava_at(ant.tile_x, ant.tile_y)) continue;
            burning_ant(out, static_cast<float>(ant.px) / 32.0f, static_cast<float>(ant.py) / 32.0f, ant.id, time_sec);
        }
    }

    // Thermal updraft under every flying deck and heat sparks rising out of the caldera.
    for (size_t d = 0; d < grid.platforms().size(); ++d) {
        const auto& p = grid.platforms()[d];
        const float x = static_cast<float>(p.x256) / 256.0f + 2.0f;
        const float z = static_cast<float>(p.row) + 1.5f;
        const float flicker = 0.85f + 0.15f * std::sin(time_sec * 3.1f + static_cast<float>(d) * 2.0f);
        billboard(out.additive_billboards, x, -0.62f, z + 1.2f, 2.6f, 0.5f, 0.45f, 0.0f, 0.3f + static_cast<float>(d) * 0.2f,
                  1.0f, 0.42f, 0.08f, 0.30f * flicker, 2.0f, 4.0f, 0.2f);
    }
    for (int s = 0; s < 26; ++s) {
        const uint32_t ss = 9001u + static_cast<uint32_t>(s) * 53u;
        const float cyc = std::fmod(time_sec * (0.16f + 0.12f * hash01(ss)) + hash01(ss + 1u), 1.0f);
        const float x = 17.6f + 8.8f * hash01(ss + 2u) + std::sin(time_sec * 0.7f + static_cast<float>(s)) * 0.2f;
        const float z = 1.0f + 34.0f * hash01(ss + 3u);
        if (grid.deck_at({static_cast<int32_t>(x), static_cast<int32_t>(z)}) != nullptr) continue;
        const float a = smooth01(cyc / 0.1f) * (1.0f - cyc);
        billboard(out.additive_billboards, x, 0.15f + cyc * 6.5f, z, 0.05f, cyc, 2.4f, 0.0f, hash01(ss + 4u),
                  1.0f, lerpf(0.7f, 0.3f, cyc), 0.08f, a * 0.85f, 3.0f);
    }
}

}  // namespace ants::app::render3d
