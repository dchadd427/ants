#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/render3d/units_3d.hpp"
#include "ants_sim/effect_specs.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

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

bool eq_ci(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool tile_visible(const ants::sim::WorldState* world, float wx, float wz) noexcept {
    if (world == nullptr || !world->fog_of_war_enabled) return true;
    return world->is_tile_revealed(static_cast<int32_t>(std::floor(wx)),
                                   static_cast<int32_t>(std::floor(wz)));
}

void powerup_ring_rgb(uint8_t ptype, float out_rgb[3]) noexcept {
    // 1=Bomber, 2=Fire, 3=Thief, 4=Combat, 5=Swimmer
    switch (ptype) {
        case 1u: out_rgb[0] = 1.00f; out_rgb[1] = 0.34f; out_rgb[2] = 0.12f; break;
        case 2u: out_rgb[0] = 1.00f; out_rgb[1] = 0.72f; out_rgb[2] = 0.14f; break;
        case 3u: out_rgb[0] = 0.24f; out_rgb[1] = 0.96f; out_rgb[2] = 0.56f; break;
        case 4u: out_rgb[0] = 1.00f; out_rgb[1] = 0.24f; out_rgb[2] = 0.42f; break;
        case 5u: out_rgb[0] = 0.20f; out_rgb[1] = 0.84f; out_rgb[2] = 1.00f; break;
        default: out_rgb[0] = 1.00f; out_rgb[1] = 0.86f; out_rgb[2] = 0.30f; break;
    }
}

void emit_bomb_explosion(float x, float z, uint32_t elapsed_ms, uint32_t duration_ms, VfxFrameData& out) {
    const float dur = static_cast<float>(duration_ms > 0u ? duration_ms : ants::sim::effect_spec::kBombexMs);
    const float u = clamp01(static_cast<float>(elapsed_ms) / dur);
    if (u >= 1.0f) return;

    const uint32_t base_seed = static_cast<uint32_t>(std::lround(x * 73.0f)) ^
                               (static_cast<uint32_t>(std::lround(z * 131.0f)) << 11);

    // Ground scorch crater + molten ember veins
    const float sc_in = smooth01(u / 0.14f);
    const float sc_out = 1.0f - smooth01((u - 0.65f) / 0.35f);
    const float sc_a = sc_in * sc_out;
    if (sc_a > 0.02f) {
        const float ember = (u < 0.65f) ? (1.0f - smooth01(u / 0.65f)) : 0.0f;
        out.alpha_discs.push_back(VfxGroundDisc3D{
            x, 0.018f, z, lerpf(0.65f, 1.55f, smooth01(u / 0.26f)),
            u, hash01(base_seed + 3u) * kTwoPi, 0.22f, hash01(base_seed + 5u),
            0.05f, 0.035f, 0.028f, sc_a * 0.86f,
            0.0f, ember * 1.15f, 0.0f, 0.0f
        });
    }

    // Supersonic fiery ground shockwave ring
    if (u > 0.02f && u < 0.78f) {
        const float ru = (u - 0.02f) / 0.76f;
        const float ra = smooth01(ru / 0.10f) * std::pow(1.0f - smooth01((ru - 0.24f) / 0.76f), 1.25f);
        if (ra > 0.02f) {
            out.additive_discs.push_back(VfxGroundDisc3D{
                x, 0.030f, z, lerpf(0.45f, 2.35f, std::pow(ru, 0.56f)),
                ru, -ru * 1.1f, lerpf(0.18f, 0.09f, ru), hash01(base_seed + 11u),
                1.00f, lerpf(0.56f, 0.18f, ru), lerpf(0.12f, 0.01f, ru), ra * 0.92f,
                1.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }

    // Stage 1: blinding flash core + radial starburst spikes
    if (u < 0.36f) {
        const float fu = u / 0.36f;
        const float fs = (fu < 0.28f) ? lerpf(0.42f, 1.48f, smooth01(fu / 0.28f))
                                      : lerpf(1.48f, 0.18f, (fu - 0.28f) / 0.72f);
        const float fa = 1.0f - std::pow(fu, 1.35f);
        out.additive_billboards.push_back(VfxBillboard3D{
            x, 0.36f + fu * 0.38f, z, fs,
            fu, 1.0f, fu * 2.2f, hash01(base_seed + 17u),
            1.00f, lerpf(0.92f, 0.45f, fu), lerpf(0.55f, 0.05f, fu), fa * 0.98f,
            2.0f, 10.0f, 0.42f, 0.0f
        });
    }

    // Stage 4: volumetric billowing cauliflower hollow smoke ring + rising crown (drawn beneath hot fireball core)
    if (u > 0.12f) {
        const float su = clamp01((u - 0.12f) / 0.88f);
        for (int i = 0; i < 12; ++i) {
            const uint32_t s = base_seed + 401u + static_cast<uint32_t>(i) * 13u;
            const float ang = (static_cast<float>(i) / 12.0f) * kTwoPi + (hash01(s) - 0.5f) * 0.22f;
            const float r = lerpf(0.55f, 1.88f + hash01(s + 1u) * 0.38f, std::pow(su, 0.64f));
            const float py = lerpf(0.24f, 1.15f + hash01(s + 2u) * 0.45f, std::pow(su, 0.76f));
            const float env = smooth01(su / 0.22f) * std::pow(1.0f - smooth01((su - 0.36f) / 0.64f), 1.35f);
            if (env < 0.03f) continue;
            const float tone = lerpf(0.24f, 0.42f, hash01(s + 3u));
            out.alpha_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang) * r, py, z + std::sin(ang) * r, (0.56f + hash01(s + 4u) * 0.22f) * (0.42f + 0.72f * env),
                su, 0.96f, (i % 2 == 0 ? 1.0f : -1.0f) * su * 1.3f, hash01(s + 5u),
                tone * 1.05f, tone, tone * 0.96f, env * 0.58f,
                1.0f, std::max(0.0f, 1.0f - su * 2.2f), 0.0f, 0.0f
            });
        }
        for (int i = 0; i < 4; ++i) {
            const float ang = (static_cast<float>(i) / 4.0f) * kTwoPi + 0.45f;
            const float r = lerpf(0.36f, 0.96f, std::pow(su, 0.72f));
            const float py = lerpf(0.65f, 2.05f + static_cast<float>(i) * 0.14f, std::pow(su, 0.78f));
            const float env = smooth01(su / 0.25f) * std::pow(1.0f - smooth01((su - 0.34f) / 0.66f), 1.35f);
            if (env < 0.03f) continue;
            out.alpha_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang) * r, py, z + std::sin(ang) * r, 0.60f * (0.45f + 0.70f * env),
                su, 1.05f, su * 0.9f, hash01(base_seed + 607u + static_cast<uint32_t>(i)),
                0.36f, 0.34f, 0.33f, env * 0.54f,
                1.0f, std::max(0.0f, 0.8f - su * 2.0f), 0.0f, 0.0f
            });
        }
    }

    // Multi-lobe volcanic FBM fireball plumes (blazing brightly out of the smoke ring, clear core for blasted-ant readability)
    if (u < 0.72f) {
        for (int i = 0; i < 10; ++i) {
            const float delay = static_cast<float>(i % 3) * 0.035f;
            if (u < delay) continue;
            const float pu = clamp01((u - delay) / (0.66f - delay));
            const float ang = (static_cast<float>(i) / 10.0f) * kTwoPi + hash01(base_seed + 31u + static_cast<uint32_t>(i)) * 0.5f;
            const bool inner = (i < 4);
            const float rad = lerpf(inner ? 0.20f : 0.30f, inner ? 0.74f : 1.36f, std::pow(pu, 0.62f));
            const float py = lerpf(0.26f, inner ? 1.48f : 1.02f, std::pow(pu, 0.74f));
            const float env = (pu < 0.30f) ? smooth01(pu / 0.30f) : (1.0f - std::pow((pu - 0.30f) / 0.70f, 1.25f));
            const float sz = (inner ? 0.70f : 0.64f) * (0.35f + 0.85f * env);
            if (sz < 0.08f) continue;
            out.alpha_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang) * rad, py, z + std::sin(ang) * rad, sz,
                pu, inner ? 1.18f : 0.95f, ang * 0.3f + pu * 1.4f, hash01(base_seed + 71u + static_cast<uint32_t>(i) * 7u),
                1.00f, inner ? 0.88f : 0.54f, inner ? 0.34f : 0.08f, env * 0.76f,
                0.0f, inner ? 0.65f : 0.18f, 0.0f, 0.0f
            });
        }
    }

    // Ballistic golden spark shower
    if (u > 0.01f && u < 0.92f) {
        const float dt = u * 0.75f;
        for (int i = 0; i < 16; ++i) {
            const uint32_t s = base_seed + 211u + static_cast<uint32_t>(i) * 19u;
            const float ang = (static_cast<float>(i) / 16.0f) * kTwoPi + (hash01(s) - 0.5f) * 0.30f;
            const float spd_h = 2.4f + hash01(s + 1u) * 3.4f;
            const float spd_y = 2.5f + hash01(s + 2u) * 3.0f;
            const float drag_t = (1.0f - std::exp(-dt * 1.3f)) / 1.3f;
            const float rh = 0.16f + spd_h * drag_t;
            float py = 0.28f + spd_y * dt - 5.2f * dt * dt;
            float vy = spd_y - 10.4f * dt;
            if (py < 0.05f) { py = 0.05f + std::fabs(py - 0.05f) * 0.35f; vy = std::fabs(vy) * 0.35f; }
            const float fade = 1.0f - std::pow(u, 1.4f);
            const float vh = spd_h * std::exp(-dt * 1.3f);
            const float spin = std::atan2(std::cos(ang) * vh, vy * 0.8f - std::sin(ang) * vh * 0.6f);
            out.additive_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang) * rh, py, z + std::sin(ang) * rh, 0.11f * (0.45f + 0.55f * fade),
                u, 2.8f, spin, hash01(s + 3u),
                1.00f, lerpf(0.88f, 0.35f, u), lerpf(0.32f, 0.02f, u), fade * 0.94f,
                3.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }

    // Bright warm explosion illumination on surrounding ground & water
    if (u < 0.75f) {
        const float g_int = (1.0f - smooth01(u / 0.75f)) * 2.35f;
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{x, z, lerpf(2.8f, 4.4f, u), g_int, 2.40f, 0.92f, 0.22f},
            100.0f
        });
    }
}

void emit_dud_sputter(float x, float z, uint32_t elapsed_ms, uint32_t duration_ms, VfxFrameData& out) {
    const float dur = static_cast<float>(duration_ms > 0u ? duration_ms : ants::sim::effect_spec::kBsputterMs);
    const float u = clamp01(static_cast<float>(elapsed_ms) / dur);
    if (u >= 1.0f) return;

    const uint32_t base_seed = static_cast<uint32_t>(std::lround(x * 59.0f)) ^
                               (static_cast<uint32_t>(std::lround(z * 107.0f)) << 11);

    const float sc_a = smooth01(u / 0.12f) * (1.0f - smooth01((u - 0.62f) / 0.38f));
    if (sc_a > 0.02f) {
        out.alpha_discs.push_back(VfxGroundDisc3D{
            x, 0.017f, z, lerpf(0.30f, 0.78f, smooth01(u / 0.24f)),
            u, 0.4f, 0.2f, hash01(base_seed + 2u),
            0.06f, 0.055f, 0.055f, sc_a * 0.68f,
            0.0f, 0.0f, 0.0f, 0.0f
        });
    }

    if (u < 0.22f) {
        const float fu = u / 0.22f;
        out.additive_billboards.push_back(VfxBillboard3D{
            x, 0.28f, z, lerpf(0.20f, 0.56f, std::sin(fu * kPi)),
            fu, 1.0f, fu * 4.5f, hash01(base_seed + 9u),
            1.00f, 0.58f, 0.14f, (1.0f - fu) * 0.85f,
            2.0f, 6.0f, 0.55f, 0.0f
        });
    }

    static constexpr float kDelays[9] = {0.02f, 0.06f, 0.14f, 0.20f, 0.30f, 0.36f, 0.46f, 0.52f, 0.60f};
    for (int i = 0; i < 9; ++i) {
        const float dt = u - kDelays[i];
        const float life = 0.44f;
        if (dt <= 0.0f || dt >= life) continue;
        const float pu = dt / life;
        const float ang = static_cast<float>(i) * 2.15f + 0.35f;
        const float r = lerpf(0.08f, 0.46f + static_cast<float>(i % 4) * 0.14f, std::pow(pu, 0.66f));
        const float py = 0.34f + (1.35f + static_cast<float>(i) * 0.09f) * std::pow(pu, 0.78f);
        const float sway = std::sin(pu * 5.0f + kDelays[i] * 9.0f) * 0.12f;
        const float env = (pu < 0.24f) ? smooth01(pu / 0.24f) : std::pow(1.0f - smooth01((pu - 0.34f) / 0.66f), 1.35f);
        out.alpha_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * r + sway, py, z + std::sin(ang) * r, (0.34f + static_cast<float>(i % 3) * 0.09f) * (0.35f + 0.85f * env),
            pu, 0.95f, pu * 2.1f, hash01(base_seed + 31u + static_cast<uint32_t>(i)),
            0.22f, 0.21f, 0.23f, env * 0.78f,
            1.0f, 0.0f, 0.0f, 0.0f
        });
    }

    for (int i = 0; i < 8; ++i) {
        const float delay = static_cast<float>(i % 3) * 0.11f;
        const float dt = u - delay;
        if (dt <= 0.0f || dt >= 0.44f) continue;
        const float pu = dt / 0.44f;
        const float ang = (static_cast<float>(i) / 8.0f) * kTwoPi + 0.4f;
        const float spd_h = 1.15f + hash01(base_seed + 101u + static_cast<uint32_t>(i)) * 0.95f;
        const float spd_y = 1.75f + hash01(base_seed + 131u + static_cast<uint32_t>(i)) * 1.15f;
        const float t = dt * 1.2f;
        const float py = std::max(0.06f, 0.26f + spd_y * t - 4.8f * t * t);
        out.additive_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * spd_h * t * 0.75f, py, z + std::sin(ang) * spd_h * t * 0.75f,
            0.09f * (1.0f - pu * 0.6f), pu, 2.3f, ang, hash01(base_seed + 163u + static_cast<uint32_t>(i)),
            1.00f, 0.56f, 0.10f, (1.0f - pu) * 0.92f,
            3.0f, 0.0f, 0.0f, 0.0f
        });
    }

    if (u < 0.45f) {
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{x, z, 2.1f, (1.0f - u / 0.45f) * 1.05f, 1.90f, 0.72f, 0.14f},
            65.0f
        });
    }
}

void emit_battle_cloud(float x, float z, uint32_t elapsed_ms, VfxFrameData& out) {
    const float t = static_cast<float>(elapsed_ms) * 0.001f;
    const uint32_t base_seed = static_cast<uint32_t>(std::lround(x * 41.0f)) ^
                               (static_cast<uint32_t>(std::lround(z * 83.0f)) << 11);

    for (int i = 0; i < 7; ++i) {
        const float ang = (static_cast<float>(i) / 7.0f) * kTwoPi + t * (i % 2 == 0 ? 5.2f : -4.4f);
        const float rad = (i == 0) ? 0.08f : (0.28f + 0.12f * std::sin(t * 7.5f + static_cast<float>(i) * 1.7f));
        const float py = 0.34f + 0.16f * std::abs(std::sin(t * 6.2f + static_cast<float>(i) * 1.3f));
        const float sz = (i == 0) ? 0.52f : (0.36f + 0.08f * std::sin(t * 9.0f + static_cast<float>(i)));
        out.alpha_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * rad, py, z + std::sin(ang) * rad, sz,
            std::fmod(t * 1.4f + static_cast<float>(i) * 0.19f, 1.0f), 0.94f, ang,
            hash01(base_seed + static_cast<uint32_t>(i) * 17u),
            0.90f, 0.84f, 0.72f, 0.84f,
            1.0f, 0.10f, 0.0f, 0.0f
        });
    }

    for (int i = 0; i < 3; ++i) {
        const float cyc = std::fmod(t * 3.7f + static_cast<float>(i) * 0.33f, 1.0f);
        if (cyc > 0.52f) continue;
        const float pu = cyc / 0.52f;
        const float ang = std::floor(t * 3.7f + static_cast<float>(i) * 0.33f) * 2.4f + static_cast<float>(i) * 2.1f;
        const float rad = 0.32f + pu * 0.34f;
        const float py = 0.42f + pu * 0.35f;
        const float a = std::sin(pu * kPi);
        out.additive_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * rad, py, z + std::sin(ang) * rad, 0.24f * (0.55f + 0.65f * a),
            pu, 1.0f, pu * 3.0f, hash01(base_seed + 97u + static_cast<uint32_t>(i)),
            1.00f, 0.92f, 0.38f, a * 0.94f,
            2.0f, 5.0f, 0.65f, 0.0f
        });
    }
}

void emit_sputter_steam(float x, float z, uint32_t elapsed_ms, uint32_t duration_ms, VfxFrameData& out) {
    const float dur = static_cast<float>(duration_ms > 0u ? duration_ms : ants::sim::effect_spec::kSputterMs);
    const float u = clamp01(static_cast<float>(elapsed_ms) / dur);
    if (u >= 1.0f) return;

    const uint32_t base_seed = static_cast<uint32_t>(std::lround(x * 53.0f)) ^
                               (static_cast<uint32_t>(std::lround(z * 97.0f)) << 11);

    for (int i = 0; i < 8; ++i) {
        const float delay = static_cast<float>(i) * 0.045f;
        if (u <= delay) continue;
        const float pu = clamp01((u - delay) / (1.0f - delay));
        const float ang = (static_cast<float>(i) / 8.0f) * kTwoPi + 0.3f;
        const float rad = lerpf(0.08f, 0.56f, std::pow(pu, 0.72f));
        const float py = lerpf(0.18f, 1.45f + hash01(base_seed + static_cast<uint32_t>(i)) * 0.40f, std::pow(pu, 0.80f));
        const float env = smooth01(pu / 0.18f) * (1.0f - smooth01((pu - 0.35f) / 0.65f));
        out.alpha_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * rad, py, z + std::sin(ang) * rad, lerpf(0.24f, 0.62f, pu),
            pu, 1.05f, (i % 2 == 0 ? 1.0f : -1.0f) * pu * 1.4f, hash01(base_seed + 19u + static_cast<uint32_t>(i)),
            0.88f, 0.92f, 0.96f, env * 0.66f,
            1.0f, 0.0f, 0.0f, 0.0f
        });
    }

    if (u < 0.65f) {
        const float eu = u / 0.65f;
        for (int i = 0; i < 5; ++i) {
            const float ang = static_cast<float>(i) * 1.25f + 0.2f;
            const float py = 0.20f + eu * (0.95f + static_cast<float>(i % 3) * 0.22f);
            out.additive_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang + eu * 2.0f) * (0.18f + eu * 0.35f), py,
                z + std::sin(ang + eu * 2.0f) * (0.18f + eu * 0.35f),
                0.08f * (1.0f - eu * 0.5f), eu, 1.8f, ang, hash01(base_seed + 77u + static_cast<uint32_t>(i)),
                1.00f, 0.52f, 0.10f, (1.0f - eu) * 0.82f,
                3.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }
}

void emit_water_splash(float x, float z, uint32_t elapsed_ms, uint32_t duration_ms, VfxFrameData& out,
                       float scale = 1.0f, uint32_t seed_salt = 0u) {
    const float dur = static_cast<float>(duration_ms > 0u ? duration_ms : ants::sim::effect_spec::kDsplashMs);
    const float u = clamp01(static_cast<float>(elapsed_ms) / dur);
    if (u >= 1.0f) return;

    const uint32_t base_seed = static_cast<uint32_t>(std::lround(x * 61.0f)) ^
                               (static_cast<uint32_t>(std::lround(z * 113.0f)) << 11) ^ seed_salt;

    // 1. Primary crisp white-foam expanding splash ring on water surface
    const float ra = smooth01(u / 0.10f) * (1.0f - smooth01((u - 0.28f) / 0.72f));
    if (ra > 0.02f) {
        out.alpha_discs.push_back(VfxGroundDisc3D{
            x, 0.024f, z, lerpf(0.28f, 1.38f, std::pow(u, 0.62f)) * scale,
            u, u * 0.9f, lerpf(0.16f, 0.06f, u), hash01(base_seed + 1u),
            0.88f, 0.97f, 1.00f, ra * 0.94f,
            4.0f, 0.0f, 0.0f, 0.0f
        });
    }
    // 2. Trailing secondary ripple ring (slightly delayed for realistic multi-wave splash)
    if (u > 0.14f) {
        const float u2 = clamp01((u - 0.14f) / 0.86f);
        const float ra2 = smooth01(u2 / 0.14f) * (1.0f - smooth01((u2 - 0.25f) / 0.75f));
        if (ra2 > 0.02f) {
            out.alpha_discs.push_back(VfxGroundDisc3D{
                x, 0.022f, z, lerpf(0.18f, 1.05f, std::pow(u2, 0.68f)) * scale,
                u2, u2 * 0.7f, lerpf(0.12f, 0.05f, u2), hash01(base_seed + 9u),
                0.78f, 0.94f, 1.00f, ra2 * 0.76f,
                4.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }

    // 3. Upward central splash crown plume right at impact (first 55% of splash)
    if (u < 0.58f) {
        const float cu = clamp01(u / 0.58f);
        const float env = std::sin(cu * kPi);
        for (int k = 0; k < 4; ++k) {
            const float ang = static_cast<float>(k) * (kPi * 0.5f) + hash01(base_seed + 5u + static_cast<uint32_t>(k)) * 0.5f;
            const float rad = (0.08f + cu * 0.26f) * scale;
            const float py = (0.14f + env * 0.44f) * scale;
            out.alpha_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang) * rad, py, z + std::sin(ang) * rad,
                (0.18f + 0.14f * env) * scale, cu, 1.55f, ang * 0.25f, hash01(base_seed + 13u + static_cast<uint32_t>(k)),
                0.88f, 0.96f, 1.00f, env * 0.84f,
                3.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }

    // 4. High-arcing ballistic water droplets fanning outward in 360 degrees
    const float t = u * 0.56f;
    for (int i = 0; i < 14; ++i) {
        const float ang = (static_cast<float>(i) / 14.0f) * kTwoPi + hash01(base_seed + 17u + static_cast<uint32_t>(i)) * 0.38f;
        const float spd_h = (0.85f + hash01(base_seed + 37u + static_cast<uint32_t>(i)) * 1.15f) * scale;
        const float spd_y = (2.35f + hash01(base_seed + 53u + static_cast<uint32_t>(i)) * 1.65f) * scale;
        const float py = 0.06f + spd_y * t - 5.6f * t * t;
        if (py < 0.01f) continue;
        const float vy = spd_y - 11.2f * t;
        const float spin = std::atan2(std::cos(ang) * spd_h, vy);
        out.alpha_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * spd_h * t, py, z + std::sin(ang) * spd_h * t,
            (0.14f + 0.04f * hash01(base_seed + 97u + static_cast<uint32_t>(i))) * (1.0f - u * 0.32f) * scale,
            u, 1.95f, spin, hash01(base_seed + 71u + static_cast<uint32_t>(i)),
            0.84f, 0.96f, 1.00f, (1.0f - u * 0.72f) * 0.95f,
            3.0f, 0.0f, 0.0f, 0.0f
        });
    }

    if (out.ripples.size() < 16u) {
        out.ripples.push_back(WaterRipple{x, z, u * 0.5f, 1.18f * scale});
    }
}

void emit_drowning_thrash_splash(const SceneAnt& ant, float x, float z, VfxFrameData& out) {
    const uint32_t ms = ant.clip_elapsed_ms;
    // 1. Immediate dramatic impact splash when ant hits the water (knocked/blown/dropped in)
    if (ms < 580u) {
        emit_water_splash(x, z, ms, 580u, out, 1.15f, ant.id * 37u + 101u);
    }
    // 2. Rhythmic frantic thrashing bursts & foaming ripples as the ant struggles and sinks
    constexpr uint32_t kBurstPeriodMs = 340u;
    if (ms >= 220u && ms < 1380u) {
        const uint32_t rel = ms - 220u;
        const uint32_t cycle = rel / kBurstPeriodMs;
        const uint32_t local_ms = rel % kBurstPeriodMs;
        const float decay = clamp01(1.0f - static_cast<float>(ms - 220u) / 1180.0f);
        const float bu = clamp01(static_cast<float>(local_ms) / static_cast<float>(kBurstPeriodMs));
        const uint32_t bseed = ant.id * 97u + cycle * 43u + 503u;
        const float jx = (hash01(bseed) - 0.5f) * 0.24f;
        const float jz = (hash01(bseed + 3u) - 0.5f) * 0.24f;

        const float ra = smooth01(bu / 0.14f) * (1.0f - smooth01((bu - 0.30f) / 0.70f)) * (0.55f + 0.45f * decay);
        if (ra > 0.02f) {
            out.alpha_discs.push_back(VfxGroundDisc3D{
                x + jx, 0.025f, z + jz, lerpf(0.22f, 0.96f, std::pow(bu, 0.65f)) * (0.75f + 0.25f * decay),
                bu, bu * 0.9f, lerpf(0.15f, 0.06f, bu), hash01(bseed + 7u),
                0.86f, 0.96f, 1.00f, ra * 0.88f,
                4.0f, 0.0f, 0.0f, 0.0f
            });
        }
        const float t = bu * 0.38f;
        for (int i = 0; i < 7; ++i) {
            const float ang = (static_cast<float>(i) / 7.0f) * kTwoPi + hash01(bseed + 19u + static_cast<uint32_t>(i)) * 0.55f;
            const float spd_h = 0.65f + hash01(bseed + 31u + static_cast<uint32_t>(i)) * 0.85f;
            const float spd_y = (1.65f + hash01(bseed + 47u + static_cast<uint32_t>(i)) * 1.15f) * (0.65f + 0.35f * decay);
            const float py = 0.05f + spd_y * t - 5.8f * t * t;
            if (py < 0.01f) continue;
            const float vy = spd_y - 11.6f * t;
            const float spin = std::atan2(std::cos(ang) * spd_h, vy);
            out.alpha_billboards.push_back(VfxBillboard3D{
                x + jx + std::cos(ang) * spd_h * t, py, z + jz + std::sin(ang) * spd_h * t,
                0.12f * (1.0f - bu * 0.35f) * (0.70f + 0.30f * decay), bu, 1.85f, spin,
                hash01(bseed + 61u + static_cast<uint32_t>(i)),
                0.84f, 0.96f, 1.00f, (1.0f - bu * 0.72f) * 0.88f * (0.60f + 0.40f * decay),
                3.0f, 0.0f, 0.0f, 0.0f
            });
        }
        if (out.ripples.size() < 16u) {
            out.ripples.push_back(WaterRipple{x + jx, z + jz, bu * 0.45f, 0.95f * decay});
        }
    }
}

void emit_bump_spark(float x, float z, uint32_t elapsed_ms, uint32_t duration_ms, VfxFrameData& out) {
    const float dur = static_cast<float>(duration_ms > 0u ? std::min(duration_ms, 380u) : 320u);
    const float u = clamp01(static_cast<float>(elapsed_ms) / dur);
    if (u >= 1.0f) return;

    const float env = std::sin(u * kPi);
    out.additive_billboards.push_back(VfxBillboard3D{
        x, 0.42f + u * 0.18f, z, lerpf(0.18f, 0.42f, env),
        u, 1.0f, u * 2.6f, 0.42f,
        1.00f, 0.94f, 0.52f, env * 0.92f,
        2.0f, 6.0f, 0.55f, 0.0f
    });
    for (int i = 0; i < 4; ++i) {
        const float ang = static_cast<float>(i) * (kPi * 0.5f) + 0.4f;
        out.additive_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * (0.12f + u * 0.32f), 0.36f + u * 0.22f, z + std::sin(ang) * (0.12f + u * 0.32f),
            0.08f * (1.0f - u * 0.5f), u, 2.0f, ang, 0.17f * static_cast<float>(i),
            1.00f, 0.82f, 0.24f, (1.0f - u) * 0.86f,
            3.0f, 0.0f, 0.0f, 0.0f
        });
    }
}

void emit_burn_overlay(float x, float z, uint32_t ant_id, uint32_t elapsed_ms, VfxFrameData& out) {
    const float t = static_cast<float>(elapsed_ms) * 0.001f;
    const float ph = hash01(ant_id * 37u + 11u);
    for (int i = 0; i < 4; ++i) {
        const float cyc = std::fmod(t * (1.6f + static_cast<float>(i) * 0.25f) + ph + static_cast<float>(i) * 0.27f, 1.0f);
        const float ang = static_cast<float>(i) * 1.57f + t * 2.2f;
        const float rad = 0.14f * (1.0f - cyc * 0.5f);
        const float py = 0.24f + cyc * 0.72f;
        const float env = smooth01(cyc / 0.15f) * (1.0f - smooth01((cyc - 0.35f) / 0.65f));
        out.alpha_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * rad, py, z + std::sin(ang) * rad, 0.36f * (0.6f + 0.6f * env),
            cyc, 1.38f, std::sin(t * 5.0f + static_cast<float>(i)) * 0.22f, ph + static_cast<float>(i) * 0.19f,
            1.00f, 0.64f, 0.12f, env * 0.88f,
            0.0f, 0.35f, 0.0f, 0.0f
        });
    }
    const float scyc = std::fmod(t * 1.05f + ph, 1.0f);
    out.alpha_billboards.push_back(VfxBillboard3D{
        x + std::sin(t * 2.4f + ph * 6.0f) * 0.10f, 0.58f + scyc * 0.88f, z,
        lerpf(0.22f, 0.48f, scyc), scyc, 1.0f, scyc * 1.4f, ph,
        0.16f, 0.14f, 0.14f, smooth01(scyc / 0.2f) * (1.0f - scyc) * 0.58f,
        1.0f, 0.0f, 0.0f, 0.0f
    });
    out.glows.push_back(VfxGlowCandidate{
        TerrainGlow{x, z, 1.85f, 0.88f, 2.00f, 0.72f, 0.16f},
        55.0f
    });
}

void emit_death_burst(const SceneAnt& ant, float x, float z, VfxFrameData& out) {
    const uint32_t variant = (ant.loco_clip >= 102u && ant.loco_clip <= 105u)
        ? (ant.loco_clip - 102u) : (ant.id & 3u);
    const float dur = static_cast<float>(ants::sim::effect_spec::kDeathMs[variant & 3u]);
    const float u = clamp01(static_cast<float>(ant.clip_elapsed_ms) / dur);
    if (u >= 1.0f) return;

    // Stage 1 (u = 0.00..0.30): super subtle low ground kick-up dust as the ant lays down
    // so the player clearly watches the ant collapse without visual clutter.
    if (u < 0.30f) {
        const float ku = u / 0.30f;
        const float env = smooth01(ku / 0.22f) * (1.0f - smooth01((ku - 0.45f) / 0.55f));
        for (int i = 0; i < 3; ++i) {
            const float ang = (static_cast<float>(i) / 3.0f) * kTwoPi +
                              hash01(ant.id * 17u + static_cast<uint32_t>(i)) * 0.9f;
            const float rad = lerpf(0.06f, 0.28f, std::pow(ku, 0.70f));
            out.alpha_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang) * rad, 0.08f + ku * 0.09f, z + std::sin(ang) * rad,
                lerpf(0.10f, 0.20f, ku), ku, 1.0f, ang + ku * 1.4f,
                hash01(ant.id * 29u + static_cast<uint32_t>(i)),
                0.66f, 0.60f, 0.52f, env * 0.34f,
                1.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }

    // Main transformation burst (u = 0.32..0.50): warm amber-gold fiery rim flash + soft
    // white-grey smoke puff + warm TerrainGlow masking the fallen ant -> 3D Ant Skeleton morph!
    if (u >= 0.32f && u < 0.50f) {
        const float mu = clamp01((u - 0.32f) / 0.18f);
        const float flash_env = std::sin(mu * kPi);
        const float smoke_env = smooth01(mu / 0.18f) * (1.0f - smooth01((mu - 0.42f) / 0.58f));

        // Crisp warm amber-gold fiery rim flash + warm gold core pop right at the handoff
        out.additive_billboards.push_back(VfxBillboard3D{
            x, 0.32f, z, lerpf(0.32f, 0.84f, flash_env),
            mu, 1.0f, mu * 2.4f, hash01(ant.id + 5u),
            1.00f, 0.56f, 0.14f, flash_env * 0.68f,
            2.0f, 8.0f, 0.42f, 0.0f
        });
        out.additive_billboards.push_back(VfxBillboard3D{
            x, 0.34f, z, lerpf(0.18f, 0.48f, flash_env),
            mu, 1.0f, -mu * 1.8f, hash01(ant.id + 11u),
            1.00f, 0.82f, 0.42f, flash_env * 0.46f,
            2.0f, 6.0f, 0.34f, 0.0f
        });

        // Soft warm-white / light-grey transformation smoke puff ring wrapping the morph
        for (int i = 0; i < 6; ++i) {
            const float ang = (static_cast<float>(i) / 6.0f) * kTwoPi +
                              hash01(ant.id * 19u + static_cast<uint32_t>(i)) * 0.45f;
            const float rad = lerpf(0.10f, 0.54f, std::pow(mu, 0.65f));
            const float py = 0.18f + std::sin(mu * kPi) * (0.24f + static_cast<float>(i % 3) * 0.08f);
            const float shade = lerpf(0.86f, 0.72f, mu);
            out.alpha_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang) * rad, py, z + std::sin(ang) * rad,
                lerpf(0.24f, 0.42f, mu), mu, 1.0f, ang + mu * 2.2f,
                hash01(ant.id * 31u + static_cast<uint32_t>(i)),
                shade, shade * 0.98f, shade * 0.94f, smoke_env * 0.74f,
                1.0f, 0.0f, 0.0f, 0.0f
            });
        }

        // Brief warm orange-gold ground glow lighting the terrain beneath the morph burst
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{x, z, 1.55f, flash_env * 0.82f, 1.65f, 0.94f, 0.30f},
            42.0f
        });
    }

    // Ground absorption seam dust (u = 0.58..0.98): soft warm earthy/sandy dust puffs curling
    // low around the skeleton's ground perimeter (y ~ 0.06..0.16) as it sinks into the earth.
    if (u >= 0.58f && u < 0.98f) {
        const float su = clamp01((u - 0.58f) / 0.40f);
        const float env = smooth01(su / 0.22f) * (1.0f - smooth01((su - 0.52f) / 0.48f));
        const float ring_scale = (ant.type == ants::sim::AntType::Combat) ? 1.24f : 1.00f;
        for (int i = 0; i < 6; ++i) {
            const float ph = hash01(ant.id * 41u + static_cast<uint32_t>(i) * 13u);
            const float ang = (static_cast<float>(i) / 6.0f) * kTwoPi + ph * 0.65f + su * 0.45f;
            const float rad = lerpf(0.24f, 0.54f, std::pow(su, 0.72f)) * ring_scale;
            const float curl_y = 0.06f + std::sin(clamp01(su * 1.15f - ph * 0.15f) * kPi) * 0.10f;
            const float warm = lerpf(0.76f, 0.68f, ph);
            out.alpha_billboards.push_back(VfxBillboard3D{
                x + std::cos(ang) * rad, curl_y, z + std::sin(ang) * rad,
                lerpf(0.16f, 0.32f, su) * (0.90f + 0.20f * ph),
                su, 1.0f, ang + su * 1.8f, ph,
                warm, warm * 0.91f, warm * 0.77f, env * 0.56f,
                1.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }
}

void emit_getpow_cocoon(const SceneAnt& ant, float x, float z, VfxFrameData& out) {
    const float u = clamp01(static_cast<float>(ant.clip_elapsed_ms) / static_cast<float>(kGetPowDurationMs));
    const float peak = std::exp(-std::pow((u - 0.50f) / 0.16f, 2.0f));
    const float env = smooth01(u / 0.12f) * (1.0f - smooth01((u - 0.76f) / 0.24f));

    out.additive_discs.push_back(VfxGroundDisc3D{
        x, 0.028f, z, lerpf(0.42f, 0.82f, std::sin(u * kPi)) + peak * 0.16f,
        u, u * 4.5f, 0.13f, hash01(ant.id + 7u),
        1.00f, 0.80f, 0.20f, (0.42f * env + 0.30f * peak) * 0.78f,
        5.0f, 0.0f, 0.0f, 0.0f
    });

    out.additive_billboards.push_back(VfxBillboard3D{
        x, 0.58f + peak * 0.16f, z, 0.42f + peak * 0.20f,
        u, 1.85f + peak * 0.45f, 0.0f, hash01(ant.id + 13u),
        1.00f, 0.82f, 0.22f, clamp01(env * 0.58f + peak * 0.28f),
        4.0f, peak, 0.0f, 0.0f
    });

    if (peak > 0.15f) {
        out.additive_billboards.push_back(VfxBillboard3D{
            x, 0.56f, z, 0.64f * peak,
            u, 1.0f, u * 5.0f, hash01(ant.id + 23u),
            1.00f, 0.90f, 0.44f, peak * 0.68f,
            2.0f, 8.0f, 0.35f, 0.0f
        });
    }

    for (int i = 0; i < 8; ++i) {
        const float ang = (static_cast<float>(i) / 8.0f) * kTwoPi + u * 6.5f;
        const float r = (u < 0.5f) ? lerpf(0.62f, 0.18f, u * 2.0f) : lerpf(0.18f, 0.88f, (u - 0.5f) * 2.0f);
        const float py = 0.22f + std::fmod(u * 1.8f + static_cast<float>(i) * 0.14f, 1.0f) * 1.15f;
        out.additive_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * r, py, z + std::sin(ang) * r, 0.12f * (0.5f + 0.5f * env),
            u, 1.7f, ang, hash01(ant.id * 11u + static_cast<uint32_t>(i)),
            1.00f, 0.90f, 0.32f, env * 0.92f,
            3.0f, 0.0f, 0.0f, 0.0f
        });
    }

    out.glows.push_back(VfxGlowCandidate{
        TerrainGlow{x, z, 2.4f, (0.75f + 1.10f * peak) * env, 2.15f, 1.65f, 0.38f},
        75.0f
    });
}

// 8-way compass tile step matching ants_sim/movement_tables.hpp (0=N..7=NW)
constexpr int32_t kFacingDx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr int32_t kFacingDz[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

void emit_swim_wake(const SceneAnt& ant, float x, float z, float time_sec, VfxFrameData& out) {
    const size_t dir = static_cast<size_t>(ant.facing & 7u);
    float fx = static_cast<float>(kFacingDx[dir]);
    float fz = static_cast<float>(kFacingDz[dir]);
    const float flen = std::hypot(fx, fz);
    if (flen > 1e-4f) {
        fx /= flen;
        fz /= flen;
    } else {
        fz = 1.0f;
    }
    const float rx = -fz;
    const float rz = fx;
    const float phase = hash01(ant.id * 53u + 17u);

    // Subtle trailing V-wake foam & surface bubbles behind an actively swimming Swimmer (0.48 s stroke rhythm)
    for (int i = 0; i < 4; ++i) {
        const float u = std::fmod(std::max(0.0f, time_sec * 2.08f + phase + static_cast<float>(i) * 0.25f), 1.0f);
        const float side = ((i & 1) == 0) ? 1.0f : -1.0f;
        const float back = lerpf(0.16f, 0.66f, u);
        const float lat = side * lerpf(0.06f, 0.22f, u);
        const float env = smooth01(u / 0.16f) * (1.0f - smooth01((u - 0.35f) / 0.65f));
        if (env <= 0.02f) continue;
        const float bx = x - fx * back + rx * lat;
        const float bz = z - fz * back + rz * lat;
        out.alpha_billboards.push_back(VfxBillboard3D{
            bx, 0.024f + std::sin(u * kPi) * 0.026f, bz,
            lerpf(0.085f, 0.165f, u), u, 1.0f, u * 1.4f + side * 0.5f,
            hash01(ant.id * 29u + static_cast<uint32_t>(i) * 11u),
            0.86f, 0.96f, 1.00f, env * 0.50f,
            1.0f, 0.0f, 0.0f, 0.0f
        });
    }

    // Gentle trailing surface foam ring right behind the kicking flippers
    const float ru = std::fmod(std::max(0.0f, time_sec * 1.65f + phase), 1.0f);
    const float ra = smooth01(ru / 0.16f) * (1.0f - smooth01((ru - 0.28f) / 0.72f));
    if (ra > 0.02f) {
        out.alpha_discs.push_back(VfxGroundDisc3D{
            x - fx * lerpf(0.14f, 0.36f, ru), 0.020f, z - fz * lerpf(0.14f, 0.36f, ru),
            lerpf(0.16f, 0.50f, std::pow(ru, 0.68f)),
            ru, ru * 0.8f, lerpf(0.13f, 0.05f, ru), phase,
            0.84f, 0.96f, 1.00f, ra * 0.44f,
            4.0f, 0.0f, 0.0f, 0.0f
        });
    }
}

void emit_swimmer_head_peek_ripple(const SceneAnt& ant, float x, float z, float time_sec, VfxFrameData& out) {
    const float clip_u = UnitsRenderer3D::swimmer_idle_water_clip_u(ant.id, time_sec);
    const float local_t = clip_u * UnitsRenderer3D::kSwimmerIdleWaterDurationSec;
    const uint32_t seed = ant.id * 71u + 313u;

    // Surfacing head-peek ring + tiny water droplets as head & goggles break above Y = +0.004 (2.88..3.42 s)
    if (local_t >= 2.880f && local_t < 3.420f) {
        const float u = clamp01((local_t - 2.880f) / 0.540f);
        const float ra = smooth01(u / 0.14f) * (1.0f - smooth01((u - 0.30f) / 0.70f));
        if (ra > 0.02f) {
            out.alpha_discs.push_back(VfxGroundDisc3D{
                x, 0.022f, z, lerpf(0.20f, 0.82f, std::pow(u, 0.65f)),
                u, u * 0.7f, lerpf(0.14f, 0.05f, u), hash01(seed + 1u),
                0.86f, 0.97f, 1.00f, ra * 0.72f,
                4.0f, 0.0f, 0.0f, 0.0f
            });
        }
        if (u < 0.75f) {
            const float dt = u * 0.42f;
            for (int i = 0; i < 4; ++i) {
                const float ang = (static_cast<float>(i) / 4.0f) * kTwoPi +
                                  hash01(seed + 11u + static_cast<uint32_t>(i)) * 0.7f;
                const float spd_h = 0.42f + hash01(seed + 23u + static_cast<uint32_t>(i)) * 0.36f;
                const float spd_y = 1.25f + hash01(seed + 37u + static_cast<uint32_t>(i)) * 0.45f;
                const float py = 0.08f + spd_y * dt - 5.2f * dt * dt;
                if (py < 0.02f) continue;
                const float vy = spd_y - 10.4f * dt;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    x + std::cos(ang) * spd_h * dt, py, z + std::sin(ang) * spd_h * dt,
                    0.075f * (1.0f - u * 0.35f), u, 1.65f, std::atan2(std::cos(ang) * spd_h, vy),
                    hash01(seed + 53u + static_cast<uint32_t>(i)),
                    0.86f, 0.97f, 1.00f, (1.0f - u / 0.75f) * 0.74f,
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            }
        }
    } else if (local_t >= 4.185f) {
        // Gentle closing collar ring when the Swimmer ducks back beneath the water
        const float u = clamp01((local_t - 4.185f) / 0.180f);
        const float ra = smooth01(u / 0.22f) * (1.0f - smooth01((u - 0.38f) / 0.62f));
        if (ra > 0.02f) {
            out.alpha_discs.push_back(VfxGroundDisc3D{
                x, 0.021f, z, lerpf(0.18f, 0.56f, std::pow(u, 0.70f)),
                u, u * 0.6f, lerpf(0.12f, 0.05f, u), hash01(seed + 71u),
                0.82f, 0.95f, 1.00f, ra * 0.48f,
                4.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }
}

void emit_fire_preignition(const SceneAnt& ant,
                           float fx, float fz,
                           float time_sec,
                           int32_t target_col, int32_t target_row,
                           VfxFrameData& out) {
    // Original afsf clip duration is 1760 ms (S) / 1810 ms (N/E).
    const float u = clamp01(static_cast<float>(ant.clip_elapsed_ms) / 1760.0f);
    if (u < 0.22f) return;

    const uint32_t base_seed = static_cast<uint32_t>(target_col * 79 + target_row * 137) ^ (ant.id * 19u);

    // 1. Focused golden sunbeam hotspot on the target tile (tightening & brightening as glass focuses)
    const float beam_in = smooth01((u - 0.22f) / 0.16f);
    const float beam_out = 1.0f - smooth01((u - 0.72f) / 0.22f);
    const float beam_a = beam_in * beam_out;
    if (beam_a > 0.02f) {
        const float focus = smooth01((u - 0.22f) / 0.48f);
        out.additive_discs.push_back(VfxGroundDisc3D{
            fx, 0.024f, fz, lerpf(0.46f, 0.22f, focus),
            u, time_sec * 3.2f, 0.18f, hash01(base_seed + 3u),
            1.00f, lerpf(0.92f, 0.72f, focus), lerpf(0.42f, 0.14f, focus), beam_a * 0.92f,
            5.0f, 0.0f, 0.0f, 0.0f
        });
    }

    // 2. Growing scorch mark with glowing ember veins (connects directly into wallup04 charcoal bed)
    if (u >= 0.32f) {
        const float su = smooth01((u - 0.32f) / 0.68f);
        out.alpha_discs.push_back(VfxGroundDisc3D{
            fx, 0.016f, fz, lerpf(0.16f, 0.56f, su),
            su, hash01(base_seed + 7u) * kTwoPi, 0.20f, hash01(base_seed + 11u),
            0.06f, 0.04f, 0.03f, su * 0.78f,
            0.0f, su * 1.10f, 0.0f, 0.0f
        });
    }

    // 3. Rising smoke wisps & sizzling starter embers before full flame catches
    if (u >= 0.34f) {
        const float sm = clamp01((u - 0.34f) / 0.66f);
        for (int i = 0; i < 4; ++i) {
            const float cyc = std::fmod(sm * 1.65f + static_cast<float>(i) * 0.25f, 1.0f);
            const float ang = static_cast<float>(i) * 1.57f + time_sec * 1.8f;
            const float rad = lerpf(0.04f, 0.20f, cyc);
            const float py = 0.08f + cyc * (0.48f + sm * 0.42f);
            const float env = smooth01(cyc / 0.18f) * (1.0f - smooth01((cyc - 0.40f) / 0.60f));
            out.alpha_billboards.push_back(VfxBillboard3D{
                fx + std::cos(ang) * rad, py, fz + std::sin(ang) * rad,
                lerpf(0.16f, 0.34f, cyc), cyc, 1.0f, cyc * 1.5f,
                hash01(base_seed + 29u + static_cast<uint32_t>(i)),
                0.38f, 0.35f, 0.33f, env * (0.48f - 0.18f * sm),
                1.0f, 0.25f * sm, 0.0f, 0.0f
            });
        }
        for (int i = 0; i < 5; ++i) {
            const float cyc = std::fmod(sm * 2.4f + static_cast<float>(i) * 0.21f, 1.0f);
            const float ang = static_cast<float>(i) * 1.256f + hash01(base_seed + 53u + static_cast<uint32_t>(i)) * 0.5f;
            const float rad = 0.05f + cyc * 0.24f;
            const float py = 0.06f + cyc * (0.42f + 0.30f * sm) - 0.16f * cyc * cyc;
            const float env = smooth01(cyc / 0.12f) * (1.0f - cyc);
            out.additive_billboards.push_back(VfxBillboard3D{
                fx + std::cos(ang) * rad, std::max(0.04f, py), fz + std::sin(ang) * rad,
                0.085f * (0.6f + 0.4f * sm), cyc, 2.2f, ang,
                hash01(base_seed + 71u + static_cast<uint32_t>(i)),
                1.00f, lerpf(0.90f, 0.46f, cyc), lerpf(0.32f, 0.04f, cyc), env * 0.90f,
                3.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }

    // 4. Golden ignition flash star right as the focused sunbeam ignites the tinder
    if (u >= 0.56f && u <= 0.92f) {
        const float fu = (u - 0.56f) / 0.36f;
        const float env = std::sin(fu * kPi);
        out.additive_billboards.push_back(VfxBillboard3D{
            fx, 0.20f + fu * 0.18f, fz, lerpf(0.18f, 0.54f, env),
            fu, 1.0f, fu * 3.4f, hash01(base_seed + 97u),
            1.00f, 0.86f, 0.34f, env * 0.84f,
            2.0f, 7.0f, 0.48f, 0.0f
        });
    }

    // 5. Smoothly rising volumetric FireEmitter3D (same shader & phase as wallup04 for zero-snap handoff!)
    if (u >= 0.48f) {
        const float fu = smooth01((u - 0.48f) / 0.52f);
        const float phase = std::fmod(static_cast<float>(target_col * 5 + target_row * 11) * 0.31f, 2.0f);
        const float sc = lerpf(0.22f, 0.72f, fu);
        const float hx = lerpf(0.08f, 0.20f, fu);
        const float hs = lerpf(0.16f, 0.66f, fu);
        const float hz = lerpf(0.07f, 0.16f, fu);
        out.fire_emitters.push_back(FireEmitter3D{fx, 0.04f, fz, sc, hx, hs, hz, time_sec + phase});
    }

    // 6. Warm growing ground glow under the ignition spot
    const float glow_u = smooth01((u - 0.22f) / 0.78f);
    out.glows.push_back(VfxGlowCandidate{
        TerrainGlow{fx, fz, lerpf(1.10f, 2.15f, glow_u), lerpf(0.28f, 0.80f, glow_u), 2.05f, 0.78f, 0.18f},
        52.0f
    });
}

}  // namespace

ants::sim::AntType resolve_getpow_render_class(ants::sim::AntType prev_type,
                                               ants::sim::AntType new_type,
                                               uint32_t elapsed_ms) noexcept {
    return (elapsed_ms < kGetPowSwapMs) ? prev_type : new_type;
}

float clamp_flower_dropper_time_sec(uint32_t elapsed_ms) noexcept {
    return std::clamp(static_cast<float>(elapsed_ms) * 0.001f, 0.0f, kFlowerDropperClampSec);
}

bool vfx_3d_handles_effect(std::string_view anim_name) noexcept {
    return eq_ci(anim_name, "bombex") ||
           eq_ci(anim_name, "bsputter") ||
           eq_ci(anim_name, "battle") ||
           eq_ci(anim_name, "sputter") ||
           eq_ci(anim_name, "dsplash") ||
           eq_ci(anim_name, "bump");
}

void VfxFrameData::clear() noexcept {
    fire_emitters.clear();
    spark_emitters.clear();
    alpha_billboards.clear();
    additive_billboards.clear();
    lightning_beams.clear();
    alpha_discs.clear();
    additive_discs.clear();
    overlay_discs.clear();
    glows.clear();
    ripples.clear();
    counts = VfxFrameStats{};
}

void collect_vfx_frame(const SceneList& scene,
                       const ants::sim::WorldState* world_fog_guard,
                       float min_tx, float max_tx,
                       float min_tz, float max_tz,
                       float time_sec,
                       const std::vector<FireEmitter3D>* pre_fire,
                       const std::vector<SparkEmitter3D>* pre_sparks,
                       VfxFrameData& out,
                       bool include_pollen) {
    out.clear();
    constexpr float kMargin = 3.5f;
    auto in_view = [&](float wx, float wz) noexcept {
        return wx >= min_tx - kMargin && wx <= max_tx + kMargin &&
               wz >= min_tz - kMargin && wz <= max_tz + kMargin;
    };

    // 1. Fire wall emitters + Bomb fuse spark emitters
    if (pre_fire != nullptr) {
        for (const FireEmitter3D& fe : *pre_fire) {
            if (!in_view(fe.cx, fe.cz) || !tile_visible(world_fog_guard, fe.cx, fe.cz)) continue;
            out.fire_emitters.push_back(fe);
            ++out.counts.fire_walls;
            out.glows.push_back(VfxGlowCandidate{
                TerrainGlow{fe.cx, fe.cz, 2.25f, 0.82f, 1.95f, 0.70f, 0.16f},
                40.0f
            });
        }
    } else {
        for (const SceneStructure& s : scene.structures) {
            if (s.kind != SceneStructureKind::FireWall) continue;
            const float wx = static_cast<float>(s.anchor_col) + 0.48f;
            const float wz = static_cast<float>(s.anchor_row) + 0.62f;
            if (!in_view(wx, wz) || !tile_visible(world_fog_guard, wx, wz)) continue;
            const float phase = std::fmod(static_cast<float>(s.anchor_col * 5 + s.anchor_row * 11) * 0.31f, 2.0f);
            out.fire_emitters.push_back(FireEmitter3D{wx, 0.04f, wz, 0.88f, 0.24f, 0.88f, 0.19f, time_sec + phase});
            ++out.counts.fire_walls;
            out.glows.push_back(VfxGlowCandidate{
                TerrainGlow{wx, wz, 2.25f, 0.82f, 1.95f, 0.70f, 0.16f},
                40.0f
            });
        }
    }

    if (pre_sparks != nullptr) {
        for (const SparkEmitter3D& se : *pre_sparks) {
            if (!in_view(se.x, se.z) || !tile_visible(world_fog_guard, se.x, se.z)) continue;
            out.spark_emitters.push_back(se);
            ++out.counts.bomb_sparks;
            // Subtle warm crackling fuse glint cast onto ground around each armed bomb
            const float flk = 0.78f + 0.22f * std::sin(time_sec * 27.0f + se.seed * 61.0f);
            out.glows.push_back(VfxGlowCandidate{
                TerrainGlow{se.x, se.z, 1.05f, 0.48f * flk, 1.75f, 0.82f, 0.20f},
                18.0f
            });
        }
    } else {
        for (const SceneStructure& s : scene.structures) {
            if (s.kind != SceneStructureKind::Bomb) continue;
            const float wx = static_cast<float>(s.anchor_col) + 0.54f;
            const float wz = static_cast<float>(s.anchor_row) + 0.72f;
            if (!in_view(wx, wz) || !tile_visible(world_fog_guard, wx, wz)) continue;
            const float seed = hash01(static_cast<uint32_t>(s.anchor_col * 31 + s.anchor_row * 73));
            out.spark_emitters.push_back(SparkEmitter3D{wx, 0.58f, wz, 0.095f, time_sec, seed, 1.45f, 0.0f});
            ++out.counts.bomb_sparks;
            const float flk = 0.78f + 0.22f * std::sin(time_sec * 27.0f + seed * 61.0f);
            out.glows.push_back(VfxGlowCandidate{
                TerrainGlow{wx, wz, 1.05f, 0.48f * flk, 1.75f, 0.82f, 0.20f},
                18.0f
            });
        }
    }

    // 2. Instanced Power-Up ground glow rings (1 draw across all visible power-ups!)
    for (const SceneStructure& s : scene.structures) {
        if (s.kind != SceneStructureKind::PowerUp) continue;
        const float wx = static_cast<float>(s.anchor_col) + 0.50f;
        const float wz = static_cast<float>(s.anchor_row) + 0.50f;
        if (!in_view(wx, wz) || !tile_visible(world_fog_guard, wx, wz)) continue;
        float rgb[3]{};
        powerup_ring_rgb(s.team_or_kind, rgb);
        const float phase = std::fmod(static_cast<float>(s.anchor_col * 11 + s.anchor_row * 17) * 0.71f, kTwoPi);
        const float pulse = 0.78f + 0.22f * std::sin(time_sec * 3.4f + phase);
        out.additive_discs.push_back(VfxGroundDisc3D{
            wx, 0.022f, wz, 0.52f + 0.05f * std::sin(time_sec * 2.8f + phase),
            0.0f, time_sec * 1.1f + phase, 0.12f, phase * 0.15f,
            rgb[0], rgb[1], rgb[2], 0.74f * pulse,
            3.0f, 0.0f, 0.0f, 0.0f
        });
        ++out.counts.powerup_rings;
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{wx, wz, 1.45f, 0.42f * pulse, rgb[0] * 1.4f, rgb[1] * 1.4f, rgb[2] * 1.4f},
            15.0f
        });
    }

    // 3. Flower-dropper landing nectar glow halo (clamped strictly to 0.78 s one-shot)
    for (const SceneFlowerDropper& fd : scene.flower_droppers) {
        const float wx = static_cast<float>(fd.drop_col) + 0.50f;
        const float wz = static_cast<float>(fd.drop_row) + 0.50f;
        if (!in_view(wx, wz) || !tile_visible(world_fog_guard, wx, wz)) continue;
        const float t = clamp_flower_dropper_time_sec(fd.elapsed_ms);
        if (t >= 0.46f) {
            const float lu = clamp01((t - 0.46f) / (kFlowerDropperClampSec - 0.46f));
            const float env = std::sin(lu * kPi);
            out.additive_discs.push_back(VfxGroundDisc3D{
                wx, 0.025f, wz, lerpf(0.24f, 0.72f, lu),
                lu, lu * 2.0f, 0.13f, 0.2f,
                1.00f, 0.86f, 0.22f, env * 0.84f,
                5.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }

    // 4. SceneList visual effects (strictly fog-gated!)
    for (const SceneEffect& se : scene.effects) {
        const bool is_battle = eq_ci(se.anim_name, "battle");
        const float wx = static_cast<float>(se.px) / 32.0f + (is_battle ? 0.0f : 0.5f);
        const float wz = static_cast<float>(se.py) / 32.0f + (is_battle ? 0.0f : 0.5f);
        if (!in_view(wx, wz) || !tile_visible(world_fog_guard, wx, wz)) continue;

        if (eq_ci(se.anim_name, "bombex")) {
            emit_bomb_explosion(wx, wz, se.elapsed_ms, se.duration_ms, out);
            ++out.counts.explosions;
        } else if (eq_ci(se.anim_name, "bsputter")) {
            emit_dud_sputter(wx, wz, se.elapsed_ms, se.duration_ms, out);
            ++out.counts.dud_sputters;
        } else if (is_battle) {
            emit_battle_cloud(wx, wz, se.elapsed_ms, out);
            ++out.counts.battles;
        } else if (eq_ci(se.anim_name, "sputter")) {
            emit_sputter_steam(wx, wz, se.elapsed_ms, se.duration_ms, out);
            ++out.counts.sputters;
        } else if (eq_ci(se.anim_name, "dsplash")) {
            emit_water_splash(wx, wz, se.elapsed_ms, se.duration_ms, out);
            ++out.counts.dsplashes;
        } else if (eq_ci(se.anim_name, "bump")) {
            emit_bump_spark(wx, wz, se.elapsed_ms, se.duration_ms, out);
            ++out.counts.bumps;
        }
    }

    // 5. Dud-bomb burning ant flame overlays (`a?bu301`, fog-gated by SceneList)
    for (const SceneBurnOverlay& bo : scene.burn_overlays) {
        const float wx = static_cast<float>(bo.px) / 32.0f;
        const float wz = static_cast<float>(bo.py) / 32.0f;
        if (!in_view(wx, wz) || !tile_visible(world_fog_guard, wx, wz)) continue;
        emit_burn_overlay(wx, wz, bo.ant_id, bo.elapsed_ms, out);
        ++out.counts.burns;
    }

    // 6. Visible ant morph (`getpow`, CHD 55) and death (`death1..4`, CHD 102..105)
    for (const SceneAnt& ant : scene.ants) {
        if (ant.frozen) continue;
        const float wx = static_cast<float>(ant.draw_x) / 32.0f;
        const float wz = static_cast<float>(ant.draw_y) / 32.0f;
        if (!in_view(wx, wz) || !tile_visible(world_fog_guard, wx, wz)) continue;
        if (ant.is_powering_up()) {
            emit_getpow_cocoon(ant, wx, wz, out);
            ++out.counts.getpows;
        } else if ((ant.state == ants::sim::UnitState::Dead ||
                    (ant.loco_clip >= 102u && ant.loco_clip <= 105u)) &&
                   !ant.is_drowning && ant.state != ants::sim::UnitState::Drowning) {
            emit_death_burst(ant, wx, wz, out);
            ++out.counts.deaths;
        } else if (ant.state == ants::sim::UnitState::Drowning || ant.is_drowning) {
            // Impact plunge splash + frantic thrashing water bursts when knocked/dropped into water
            emit_drowning_thrash_splash(ant, wx, wz, out);
            ++out.counts.dsplashes;
        } else if (ant.state == ants::sim::UnitState::DivingInWater) {
            // Swimmer leaping/diving into the pond: crisp plunge splash right as swimmer breaks surface
            constexpr uint32_t kDiveSplashDelayMs = 80u;
            if (ant.clip_elapsed_ms >= kDiveSplashDelayMs && ant.clip_elapsed_ms < kDiveSplashDelayMs + 560u) {
                emit_water_splash(wx, wz, ant.clip_elapsed_ms - kDiveSplashDelayMs, 560u, out, 1.05f, ant.id * 29u + 7u);
                ++out.counts.dsplashes;
            }
        } else if (ant.state == ants::sim::UnitState::ExitingWater) {
            // Swimmer climbing/bursting back out of water onto shore: crisp trailing water splash
            if (ant.clip_elapsed_ms < 460u) {
                emit_water_splash(wx, wz, ant.clip_elapsed_ms, 460u, out, 0.84f, ant.id * 41u + 19u);
                ++out.counts.dsplashes;
            }
        } else if (ant.state == ants::sim::UnitState::Walking && ant.is_swimming) {
            const auto shore = UnitsRenderer3D::compute_shoreline_clearance(world_fog_guard, wx, wz);
            emit_swim_wake(ant, wx + shore.nudge_x, wz + shore.nudge_z, time_sec, out);
        } else if (ant.state == ants::sim::UnitState::Swimming ||
                   ((ant.state == ants::sim::UnitState::Idle || ant.state == ants::sim::UnitState::GuardIdle) &&
                    ant.is_swimming)) {
            const auto shore = UnitsRenderer3D::compute_shoreline_clearance(world_fog_guard, wx, wz);
            emit_swimmer_head_peek_ripple(ant, wx + shore.nudge_x, wz + shore.nudge_z, time_sec, out);
        } else if (ant.state == ants::sim::UnitState::PlacingFire) {
            const uint8_t dir = ant.facing & 7u;
            const int32_t tc = ant.tile_x + kFacingDx[dir];
            const int32_t tr = ant.tile_y + kFacingDz[dir];
            const float fx = static_cast<float>(tc) + 0.4844f;
            const float fz = static_cast<float>(tr) + 0.8019f;
            if (in_view(fx, fz) && tile_visible(world_fog_guard, fx, fz)) {
                emit_fire_preignition(ant, fx, fz, time_sec, tc, tr, out);
                ++out.counts.fire_preignitions;
            }
        }
    }

    // 7. Crisp 3D ground target ring/cross (`xmarks` click indicator; fog-exempt client feedback)
    for (const SceneTransientSprite& ts : scene.transient_sprites) {
        if (!eq_ci(ts.anim_name, "xmarks")) continue;
        const float wx = static_cast<float>(ts.px) / 32.0f;
        const float wz = static_cast<float>(ts.py) / 32.0f;
        if (!in_view(wx, wz)) continue;
        const float u = clamp01(static_cast<float>(ts.elapsed_ms) / 420.0f);
        if (u >= 1.0f) continue;
        const float alpha = smooth01(u / 0.12f) * (1.0f - smooth01((u - 0.55f) / 0.45f));
        out.overlay_discs.push_back(VfxGroundDisc3D{
            wx, 0.0f, wz, lerpf(0.62f, 0.44f, u),
            u, 0.0f, 0.12f, 0.0f,
            1.00f, 0.88f, 0.24f, alpha * 0.94f,
            2.0f, 0.0f, 0.0f, 1.0f
        });
        ++out.counts.xmarks;
    }

    // 8. Subtle sunlit floating golden pollen / dust motes drifting softly over visible terrain (strictly Fog-of-War gated!)
    if (!include_pollen) return;
    const float span_x = std::max(1.0f, max_tx - min_tx), span_z = std::max(1.0f, max_tz - min_tz);
    const float cell = std::clamp(std::sqrt(span_x * span_z) * 0.24f, 3.5f, 10.0f);
    const float map_w = (scene.map_width > 0u) ? static_cast<float>(scene.map_width) : 1024.0f;
    const float map_h = (scene.map_height > 0u) ? static_cast<float>(scene.map_height) : 1024.0f;
    const int32_t cx0 = static_cast<int32_t>(std::floor(std::max(0.0f, min_tx) / cell));
    const int32_t cx1 = static_cast<int32_t>(std::floor(std::min(map_w, max_tx) / cell));
    const int32_t cz0 = static_cast<int32_t>(std::floor(std::max(0.0f, min_tz) / cell));
    const int32_t cz1 = static_cast<int32_t>(std::floor(std::min(map_h, max_tz) / cell));
    int emitted_motes = 0;
    for (int32_t cz = cz0; cz <= cz1 && emitted_motes < 18; ++cz) {
        for (int32_t cx = cx0; cx <= cx1 && emitted_motes < 18; ++cx) {
            const uint32_t seed = static_cast<uint32_t>(cx * 73856093) ^ static_cast<uint32_t>(cz * 19349663) ^ 0x51A7u;
            const float h0 = hash01(seed), h1 = hash01(seed + 11u), h2 = hash01(seed + 29u), h3 = hash01(seed + 53u);
            const float fx = std::fmod(h0 + time_sec * (0.045f + h2 * 0.025f) + 100.0f, 1.0f);
            const float fz = std::fmod(h1 + time_sec * (0.022f + h3 * 0.015f) + 100.0f, 1.0f);
            const float wx = (static_cast<float>(cx) + fx) * cell;
            const float wz = (static_cast<float>(cz) + fz) * cell;
            if (wx < 0.5f || wz < 0.5f || wx > map_w - 0.5f || wz > map_h - 0.5f || !tile_visible(world_fog_guard, wx, wz)) continue;
            const float edge_fade = std::sin(fx * kPi) * std::sin(fz * kPi);
            const float twinkle = 0.55f + 0.45f * std::sin(time_sec * (1.4f + h2 * 1.6f) + h3 * kTwoPi);
            const float alpha = clamp01(edge_fade * 1.45f) * twinkle * 0.28f;
            if (alpha < 0.03f) continue;
            const float py = 0.48f + h2 * 1.15f + 0.16f * std::sin(time_sec * 1.1f + h0 * kTwoPi);
            out.additive_billboards.push_back(VfxBillboard3D{
                wx, py, wz, 0.055f + h3 * 0.035f, 0.0f, 1.0f, time_sec * 0.4f + h1 * kTwoPi, h0,
                1.00f, 0.94f, 0.72f, alpha, 2.0f, 4.0f, 0.0f, 0.0f
            });
            ++emitted_motes;
        }
    }
}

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
                                 const StormLightningSample& strike,
                                 const ants::sim::WorldState* world_fog_guard,
                                 VfxFrameData& out) {
    if (!strike.is_ground_strike) return;
    const float age = strike.strike_age_sec;
    if (!std::isfinite(age) || age < 0.0f || age >= 1.45f) return;

    const float mw = std::max(1.0f, map_w);
    const float mh = std::max(1.0f, map_h);
    if (std::min(hi_x, mw) <= std::max(lo_x, 0.0f) || std::min(hi_z, mh) <= std::max(lo_z, 0.0f)) return;

    const float half_w = std::max(1.0f, 0.5f * (hi_x - lo_x));
    const float half_h = std::max(1.0f, 0.5f * (hi_z - lo_z));
    const float cam_cx = 0.5f * (lo_x + hi_x);
    const float cam_cz = 0.5f * (lo_z + hi_z);
    const uint32_t seed = (strike.strike_seed != 0u) ? strike.strike_seed : 0x51A7BEEFu;
    const float bolt_int = clamp01(strike.bolt_intensity);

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
    float sx = cam_cx;
    float sz = cam_cz;
    bool found_land = false;
    bool found_any = false;
    bool landed_on_water = false;
    for (uint32_t attempt = 0u; attempt < 10u; ++attempt) {
        const float ang = (attempt == 0u) ? ang0 : (ang0 + static_cast<float>(attempt) * 2.39996323f);
        const float r_frac = (attempt == 0u) ? r0 : (0.24f + 0.44f * hash01(seed + attempt * 37u + 11u));
        const float cand_x = std::clamp(cam_cx + std::cos(ang) * half_w * r_frac, bx0, bx1);
        const float cand_z = std::clamp(cam_cz + std::sin(ang) * half_h * r_frac + half_h * 0.08f, bz0, bz1);
        if (!tile_visible(world_fog_guard, cand_x, cand_z)) continue;
        const bool water = is_water_tile(world_fog_guard, cand_x, cand_z);
        if (!found_any) {
            sx = cand_x;
            sz = cand_z;
            found_any = true;
            landed_on_water = water;
        }
        if (!water) {
            sx = cand_x;
            sz = cand_z;
            found_land = true;
            landed_on_water = false;
            break;
        }
    }
    if (!found_any) return;
    (void)found_land;

    ++out.counts.lightning_strikes;
    const float ground_y = landed_on_water ? 0.006f : 0.0f;
    const float view_scale = std::clamp(half_h / 10.5f, 0.68f, 1.85f);

    // 1. Towering 3D Jagged Cloud-to-Ground Bolt + 2-4 Secondary Forks (0..0.48 s)
    if (age < 0.48f && bolt_int > 0.015f) {
        struct Pt3 {
            float x{0.0f};
            float y{0.0f};
            float z{0.0f};
        };
        const float depth_r = std::max(half_h * kCosTheta + 16.0f, 32.0f);
        const float dz_ctr = sz - cam_cz;
        const float lean_sign = (hash01(seed + 13u) >= 0.5f) ? 1.0f : -1.0f;
        const float lean_x = lean_sign * (1.8f + 3.0f * hash01(seed + 17u)) * std::clamp(view_scale, 0.75f, 1.55f);
        const float lean_z = -(1.4f + 2.4f * hash01(seed + 19u));
        const float needed_y = (1.16f * half_h + dz_ctr + lean_z) / kLift;
        const float max_safe_y = (0.90f * depth_r - std::max(0.0f, (sz + lean_z) - cam_cz) * kCosTheta) / kSinTheta;
        const float base_h = 18.5f + 5.5f * hash01(seed + 23u);
        const float bolt_h = std::clamp(std::max(base_h, needed_y), 18.0f, std::max(18.5f, std::min(31.0f, max_safe_y)));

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
                const float y_vis_top = std::clamp((half_h * 0.94f + dz_ctr) / kLift, 6.0f, bolt_h * 0.88f);
                const size_t fork_count = (quality >= 2) ? 4u : 3u;
                static constexpr float kForkFracY[4] = {0.74f, 0.54f, 0.36f, 0.88f};
                std::array<size_t, 4> used_nodes{};
                size_t used_count = 0u;
                const float fork_scale = std::clamp(y_vis_top / 12.0f, 0.72f, 1.48f);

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
                            const StormLightningSample* lightning_strike) {
    const int32_t q = std::clamp(quality, 0, 2);
    const int drops_per_cell = (q == 0) ? 6 : ((q == 1) ? 11 : 18);
    const int max_drops = (q == 0) ? 320 : ((q == 1) ? 580 : 960);
    const int splashes_per_cell = (q == 0) ? 2 : ((q == 1) ? 3 : 5);
    const int max_splashes = (q == 0) ? 56 : ((q == 1) ? 96 : 150);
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
    if (sx1 <= sx0 || sz1 <= sz0) return;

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

    if (lightning_strike != nullptr && lightning_strike->is_ground_strike) {
        emit_storm_ground_lightning(lo_x, hi_x, lo_z, hi_z, map_w, map_h, q, *lightning_strike, world_fog_guard, out);
    }
}

void collect_snow_storm_vfx(float min_tx, float max_tx,
                            float min_tz, float max_tz,
                            float map_w, float map_h,
                            float time_sec,
                            int32_t quality,
                            float wind_gust,
                            const ants::sim::WorldState* world_fog_guard,
                            VfxFrameData& out) {
    const int32_t q = std::clamp(quality, 0, 2);
    const int flakes_per_cell = (q == 0) ? 5 : ((q == 1) ? 10 : 17);
    const int max_flakes = (q == 0) ? 280 : ((q == 1) ? 520 : 880);
    const int puffs_per_cell = (q == 0) ? 1 : ((q == 1) ? 2 : 3);
    const int max_puffs = (q == 0) ? 36 : ((q == 1) ? 64 : 108);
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

void select_top_terrain_glows(const std::vector<VfxGlowCandidate>& candidates,
                              float cam_cx, float cam_cz,
                              size_t max_glows,
                              std::vector<TerrainGlow>& out) {
    out.clear();
    if (candidates.empty() || max_glows == 0u) return;
    std::vector<size_t> order(candidates.size());
    for (size_t i = 0; i < candidates.size(); ++i) order[i] = i;
    auto score = [&](size_t idx) noexcept {
        const auto& c = candidates[idx];
        const float d2 = (c.glow.x - cam_cx) * (c.glow.x - cam_cx) + (c.glow.z - cam_cz) * (c.glow.z - cam_cz);
        return c.priority - d2 * 0.04f;
    };
    const size_t keep = std::min(max_glows, order.size());
    std::partial_sort(order.begin(), order.begin() + static_cast<ptrdiff_t>(keep), order.end(),
                      [&](size_t a, size_t b) { return score(a) > score(b); });
    out.reserve(keep);
    for (size_t i = 0; i < keep; ++i) {
        out.push_back(candidates[order[i]].glow);
    }
}

}  // namespace ants::app::render3d
