#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/render3d/emote_pose_3d.hpp"
#include "ants_app/render3d/units_3d.hpp"
#include "ants_sim/effect_specs.hpp"
#include "ants_sim/emote.hpp"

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
    return world->is_tile_visible(static_cast<int32_t>(std::floor(wx)),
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

// Ctrl+1..4 emote cue (Issue #422): an overhead comic halo with orbiting flash-stars (wave gold, cheer white, taunt class-tinted, dance pink),
// plus bespoke 3D class-trait taunt VFX on Ctrl+3 (Fire Ant fingertip flame, Bomber fuse sparkler & powder puffs, Combat double-bicep flex glints,
// Thief mischievous gold-crumb sparkles, Swimmer snorkel water-bubble jet & flipper splash, Worker antenna salute starbursts & hop halo).
void emit_emote_cue(const SceneAnt& ant, float x, float z, float time_sec, VfxFrameData& out) {
    const uint8_t kind = ant.emote_kind;
    const float dur = static_cast<float>(ants::sim::emote_duration_ticks(static_cast<ants::sim::EmoteKind>(kind))) * 0.05f;
    if (dur <= 0.0f) return;
    const float age = static_cast<float>(ant.emote_elapsed_ticks) * 0.05f;
    const float env = std::min(smooth01(age / 0.18f), smooth01((dur - age) / 0.25f));
    if (env <= 0.01f) return;
    float rgb[3] = {1.0f, 0.86f, 0.30f};
    int stars = 4;
    switch (kind) {
        case 1: break;                                                              // wave: warm gold
        case 2: rgb[0] = 1.0f; rgb[1] = 0.97f; rgb[2] = 0.74f; stars = 6; break;    // cheer: bright white-gold burst
        case 3:
            switch (ant.type) {
                case ants::sim::AntType::Fire:    rgb[0] = 1.00f; rgb[1] = 0.56f; rgb[2] = 0.12f; break;
                case ants::sim::AntType::Bomber:  rgb[0] = 1.00f; rgb[1] = 0.44f; rgb[2] = 0.16f; break;
                case ants::sim::AntType::Combat:  rgb[0] = 1.00f; rgb[1] = 0.26f; rgb[2] = 0.36f; break;
                case ants::sim::AntType::Thief:   rgb[0] = 1.00f; rgb[1] = 0.86f; rgb[2] = 0.22f; break;
                case ants::sim::AntType::Swimmer: rgb[0] = 0.32f; rgb[1] = 0.90f; rgb[2] = 1.00f; break;
                default:                          rgb[0] = 1.00f; rgb[1] = 0.84f; rgb[2] = 0.28f; break;
            }
            stars = 3;
            break;
        default: rgb[0] = 1.0f; rgb[1] = 0.45f; rgb[2] = 0.86f; stars = 5; break;   // dance: party pink
    }
    const float bob = 0.04f * std::sin(time_sec * 7.0f + hash01(ant.id * 13u + 5u) * 6.28f);
    const float head_y = 1.18f + bob;
    out.additive_billboards.push_back(VfxBillboard3D{
        x, head_y, z, 0.32f * (0.7f + 0.3f * env),
        age, 1.0f, 0.0f, hash01(ant.id * 29u + 3u),
        rgb[0], rgb[1], rgb[2], 0.30f * env,
        2.0f, 6.0f, 0.55f, 0.0f
    });
    for (int i = 0; i < stars; ++i) {
        const float ang = time_sec * (kind == 4 ? 5.2f : 3.1f) + static_cast<float>(i) * (6.2831853f / static_cast<float>(stars));
        const float rad = 0.26f + 0.05f * std::sin(time_sec * 4.0f + static_cast<float>(i));
        const float tw = 0.5f + 0.5f * std::sin(time_sec * 9.0f + static_cast<float>(i) * 1.7f);
        out.additive_billboards.push_back(VfxBillboard3D{
            x + std::cos(ang) * rad, head_y + 0.05f * std::sin(ang * 2.0f), z + std::sin(ang) * rad,
            0.10f + 0.06f * tw, age, 2.0f, ang, 0.17f * static_cast<float>(i),
            rgb[0], rgb[1], rgb[2], env * (0.52f + 0.4f * tw),
            3.0f, 0.0f, 0.0f, 0.0f
        });
    }

    if (kind != 3u) return;

    // Exact 3D model-to-world anchor transform matching UnitsRenderer3D::collect (roll -> pitch -> yaw -> scale -> translate)
    static constexpr float kFacingYaw[8] = {
        3.14159265f, 2.35619449f, 1.57079633f, 0.78539816f,
        0.00000000f, -0.78539816f, -1.57079633f, -2.35619449f
    };
    static constexpr float kClassMul[UnitsRenderer3D::kAntClassCount] = {
        1.015f, 0.985f, 0.960f, 0.985f, 0.945f, 0.960f
    };
    const size_t cls_idx = static_cast<size_t>(ant.type) < UnitsRenderer3D::kAntClassCount
        ? static_cast<size_t>(ant.type) : 0u;
    const EmotePose ep = eval_emote_pose(ants::sim::EmoteKind::Taunt, ant.type, age);
    const float base_scale = UnitsRenderer3D::kAntScale * kClassMul[cls_idx];
    const float ant_scale = base_scale * ep.scale_mul;
    const float yaw = kFacingYaw[ant.facing & 7u] + ep.yaw;
    const bool submerged = ant.is_swimming || ant.state == ants::sim::UnitState::Swimming;
    const float anchor_z = submerged ? 0.0f : UnitsRenderer3D::kGroundAnchorZOffset;
    const float base_y = (submerged ? (UnitsRenderer3D::kSwimmerIdleHoverDepthFrac * base_scale) : 0.0f) + ep.hop * base_scale;

    auto to_world = [&](float mx, float my, float mz, float& ox, float& oy, float& oz) noexcept {
        const float bcr = std::cos(ep.roll), bsr = std::sin(ep.roll);
        const float xr = mx * bcr - my * bsr;
        const float yr = mx * bsr + my * bcr;
        const float bcp = std::cos(ep.pitch), bsp = std::sin(ep.pitch);
        const float yp = yr * bcp + mz * bsp;
        const float zp = -yr * bsp + mz * bcp;
        const float cs = std::cos(yaw), sn = std::sin(yaw);
        ox = x + (xr * cs + zp * sn) * ant_scale;
        oy = base_y + yp * ant_scale;
        oz = (z + anchor_z) + (-xr * sn + zp * cs) * ant_scale;
    };

    switch (ant.type) {
        case ants::sim::AntType::Fire: {
            // Flickering pyromancer flame dancing right off Fire Ant's outstretched front-left fingertip
            float fx_w = 0.0f, fy_w = 0.0f, fz_w = 0.0f;
            to_world(0.215f, 0.495f, 0.195f, fx_w, fy_w, fz_w);
            const float flick = 0.88f + 0.12f * std::sin(time_sec * 23.0f + static_cast<float>(ant.id));
            // Hot bright golden-white inner flame core right on the fingertip
            out.additive_billboards.push_back(VfxBillboard3D{
                fx_w, fy_w + 0.055f, fz_w, 0.22f * env * flick,
                std::fmod(time_sec * 2.4f, 1.0f), 1.45f, std::sin(time_sec * 9.0f) * 0.16f,
                hash01(ant.id * 41u + 7u),
                1.00f, 0.94f, 0.56f, env * 0.98f,
                2.0f, 4.0f, 0.72f, 0.0f
            });
            // Layered curling FBM flame tongues dancing upward off his fingertip
            for (int i = 0; i < 5; ++i) {
                const float cyc = std::fmod(time_sec * (2.5f + static_cast<float>(i) * 0.32f) + static_cast<float>(i) * 0.20f, 1.0f);
                const float f_env = smooth01(cyc / 0.16f) * (1.0f - smooth01((cyc - 0.38f) / 0.62f)) * env;
                const float sway_x = std::sin(time_sec * 8.5f + cyc * 4.2f + static_cast<float>(i)) * 0.026f * cyc;
                const float sway_z = std::cos(time_sec * 7.3f + cyc * 3.8f + static_cast<float>(i)) * 0.020f * cyc;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    fx_w + sway_x, fy_w + 0.035f + cyc * 0.25f, fz_w + sway_z,
                    lerpf(0.18f, 0.26f, cyc) * (0.70f + 0.30f * flick),
                    cyc, 1.52f, std::sin(time_sec * 6.0f + static_cast<float>(i)) * 0.22f,
                    hash01(ant.id * 59u + static_cast<uint32_t>(i) * 13u),
                    1.00f, lerpf(0.86f, 0.34f, cyc), lerpf(0.28f, 0.03f, cyc), f_env * 0.96f,
                    0.0f, lerpf(0.72f, 0.24f, cyc), 0.0f, 0.0f
                });
            }
            // Tiny golden micro-sparks drifting off the flame tip
            for (int i = 0; i < 4; ++i) {
                const float cyc = std::fmod(time_sec * 2.9f + static_cast<float>(i) * 0.25f, 1.0f);
                const float ang = static_cast<float>(i) * 1.57f + time_sec * 3.2f;
                const float s_env = smooth01(cyc / 0.14f) * (1.0f - cyc) * env;
                out.additive_billboards.push_back(VfxBillboard3D{
                    fx_w + std::cos(ang) * (0.028f + cyc * 0.08f),
                    fy_w + 0.10f + cyc * 0.28f,
                    fz_w + std::sin(ang) * (0.028f + cyc * 0.08f),
                    0.065f * (1.0f - 0.35f * cyc), cyc, 2.2f, ang,
                    hash01(ant.id * 83u + static_cast<uint32_t>(i)),
                    1.00f, 0.80f, 0.22f, s_env * 0.94f,
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            }
            out.glows.push_back(VfxGlowCandidate{
                TerrainGlow{fx_w, fz_w, 1.55f, 0.62f * env * flick, 1.90f, 0.78f, 0.18f},
                62.0f
            });
            break;
        }
        case ants::sim::AntType::Bomber: {
            // Showy spark-fuse mini-bomb & comic gunpowder smoke puffs right on Bomber's held cup-bomb
            const float hold_env = smooth01((ep.clip_u - 0.08f) / 0.14f) * env;
            if (hold_env > 0.02f) {
                float bx_w = 0.0f, by_w = 0.0f, bz_w = 0.0f;
                to_world(0.015f, 0.545f, 0.285f, bx_w, by_w, bz_w);
                const float sizzle = 0.80f + 0.20f * std::sin(time_sec * 37.0f + static_cast<float>(ant.id));
                out.additive_billboards.push_back(VfxBillboard3D{
                    bx_w, by_w, bz_w, 0.22f * hold_env * sizzle,
                    std::fmod(time_sec * 4.0f, 1.0f), 1.0f, time_sec * 8.5f,
                    hash01(ant.id * 47u + 11u),
                    1.00f, 0.86f, 0.32f, hold_env * 0.96f,
                    2.0f, 8.0f, 0.48f, 0.0f
                });
                for (int i = 0; i < 6; ++i) {
                    const float cyc = std::fmod(time_sec * 4.4f + static_cast<float>(i) * 0.17f, 1.0f);
                    const float ang = static_cast<float>(i) * 1.047f + time_sec * 5.0f;
                    const float dt = cyc * 0.22f;
                    const float py = by_w + 0.55f * dt - 3.6f * dt * dt;
                    out.additive_billboards.push_back(VfxBillboard3D{
                        bx_w + std::cos(ang) * (0.03f + cyc * 0.16f),
                        py,
                        bz_w + std::sin(ang) * (0.03f + cyc * 0.16f),
                        0.068f * (1.0f - 0.45f * cyc), cyc, 2.4f, ang,
                        hash01(ant.id * 67u + static_cast<uint32_t>(i)),
                        1.00f, lerpf(0.92f, 0.42f, cyc), 0.12f, (1.0f - cyc) * hold_env * 0.92f,
                        3.0f, 0.0f, 0.0f, 0.0f
                    });
                }
                for (int i = 0; i < 4; ++i) {
                    const float cyc = std::fmod(time_sec * 1.85f + static_cast<float>(i) * 0.25f, 1.0f);
                    const float p_env = smooth01(cyc / 0.18f) * (1.0f - smooth01((cyc - 0.35f) / 0.65f)) * hold_env;
                    const float ang = static_cast<float>(i) * 1.57f + time_sec * 1.9f;
                    out.alpha_billboards.push_back(VfxBillboard3D{
                        bx_w + std::cos(ang) * (0.04f + cyc * 0.14f),
                        by_w + 0.04f + cyc * 0.36f,
                        bz_w + std::sin(ang) * (0.04f + cyc * 0.14f),
                        lerpf(0.14f, 0.28f, cyc), cyc, 0.96f, cyc * 1.8f,
                        hash01(ant.id * 73u + static_cast<uint32_t>(i)),
                        0.34f, 0.32f, 0.33f, p_env * 0.64f,
                        1.0f, std::max(0.0f, 0.45f - cyc), 0.0f, 0.0f
                    });
                }
                out.glows.push_back(VfxGlowCandidate{
                    TerrainGlow{bx_w, bz_w, 1.35f, 0.42f * hold_env * sizzle, 1.80f, 0.68f, 0.16f},
                    58.0f
                });
            }
            break;
        }
        case ants::sim::AntType::Combat: {
            // Hulking double-bicep & chest-beat flex with crisp metallic impact glints and brawler ground ring
            const float beat = std::fabs(std::sin(kTwoPi * 1.5f * age));
            const float glint = std::pow(beat, 2.2f) * env;
            const float anchors[3][3] = {{-0.39f, 0.58f, 0.14f}, {0.39f, 0.58f, 0.14f}, {0.0f, 0.52f, 0.24f}};
            for (int k = 0; k < 3; ++k) {
                float gx = 0.0f, gy = 0.0f, gz = 0.0f;
                to_world(anchors[k][0], anchors[k][1], anchors[k][2], gx, gy, gz);
                const float sz = (k == 2 ? 0.26f : 0.21f) * (0.35f + 0.65f * glint);
                out.additive_billboards.push_back(VfxBillboard3D{
                    gx, gy, gz, sz,
                    age, 1.0f, time_sec * (k == 1 ? -3.2f : 3.2f) + static_cast<float>(k),
                    hash01(ant.id * 97u + static_cast<uint32_t>(k) * 17u),
                    1.00f, k == 2 ? 0.42f : 0.88f, k == 2 ? 0.48f : 0.44f, (0.28f + 0.70f * glint) * env,
                    2.0f, 6.0f, 0.44f, 0.0f
                });
            }
            const float ring_u = std::fmod(age * 1.5f, 1.0f);
            const float ring_a = smooth01(ring_u / 0.14f) * (1.0f - smooth01((ring_u - 0.26f) / 0.74f)) * env;
            if (ring_a > 0.02f) {
                out.additive_discs.push_back(VfxGroundDisc3D{
                    x, 0.024f, z + anchor_z, lerpf(0.28f, 0.82f, std::pow(ring_u, 0.62f)),
                    ring_u, -ring_u * 1.2f, lerpf(0.14f, 0.06f, ring_u), hash01(ant.id * 103u),
                    1.00f, 0.36f, 0.44f, ring_a * 0.66f,
                    1.0f, 0.0f, 0.0f, 0.0f
                });
            }
            break;
        }
        case ants::sim::AntType::Thief: {
            // Sneaky beckon with mischievous tossing gold-crumb & coin-glint sparkles
            for (int i = 0; i < 5; ++i) {
                const float cyc = std::fmod(time_sec * 1.9f + static_cast<float>(i) * 0.20f, 1.0f);
                const float side = ((i & 1) == 0) ? 1.0f : -1.0f;
                const float mx = side * lerpf(0.19f, 0.06f, cyc);
                const float my = 0.44f + 0.34f * std::sin(cyc * kPi);
                const float mz = 0.22f + 0.06f * std::sin(cyc * kTwoPi);
                float cx_w = 0.0f, cy_w = 0.0f, cz_w = 0.0f;
                to_world(mx, my, mz, cx_w, cy_w, cz_w);
                const float g_env = std::sin(cyc * kPi) * env;
                out.additive_billboards.push_back(VfxBillboard3D{
                    cx_w, cy_w, cz_w, (0.13f + 0.05f * g_env),
                    cyc, 1.0f, time_sec * 4.5f + static_cast<float>(i),
                    hash01(ant.id * 113u + static_cast<uint32_t>(i)),
                    1.00f, 0.88f, 0.24f, g_env * 0.94f,
                    2.0f, 4.0f, 0.50f, 0.0f
                });
            }
            break;
        }
        case ants::sim::AntType::Swimmer: {
            // Playful arcing fountain jet of glistening water bubbles & mist out of Swimmer's snorkel + flipper splash ring
            float sx_w = 0.0f, sy_w = 0.0f, sz_w = 0.0f;
            to_world(0.145f, 0.96f, 0.045f, sx_w, sy_w, sz_w);
            const float cs = std::cos(yaw), sn = std::sin(yaw);
            for (int i = 0; i < 7; ++i) {
                const float cyc = std::fmod(time_sec * 2.5f + static_cast<float>(i) * 0.143f, 1.0f);
                const float spread = (static_cast<float>(i % 3) - 1.0f) * 0.11f;
                const float fwd = 0.04f + cyc * 0.26f;
                const float lat = spread * cyc;
                const float bx = sx_w + (lat * cs + fwd * sn);
                const float bz = sz_w + (-lat * sn + fwd * cs);
                const float by = sy_w + 0.48f * cyc - 0.34f * cyc * cyc;
                const float b_env = smooth01(cyc / 0.14f) * (1.0f - smooth01((cyc - 0.45f) / 0.55f)) * env;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    bx, by, bz, lerpf(0.085f, 0.145f, cyc),
                    cyc, 1.25f, cyc * 2.4f, hash01(ant.id * 127u + static_cast<uint32_t>(i)),
                    0.82f, 0.96f, 1.00f, b_env * 0.90f,
                    3.0f, 0.0f, 0.0f, 0.0f
                });
                out.additive_billboards.push_back(VfxBillboard3D{
                    bx, by + 0.015f, bz, 0.075f * b_env,
                    cyc, 1.0f, time_sec * 3.0f, hash01(ant.id * 131u + static_cast<uint32_t>(i)),
                    0.72f, 0.96f, 1.00f, b_env * 0.65f,
                    2.0f, 4.0f, 0.62f, 0.0f
                });
            }
            const float tap_u = std::fmod(age * 1.5f, 1.0f);
            const float tap_a = smooth01(tap_u / 0.14f) * (1.0f - smooth01((tap_u - 0.28f) / 0.72f)) * env;
            if (tap_a > 0.02f) {
                out.alpha_discs.push_back(VfxGroundDisc3D{
                    x, 0.022f, z + anchor_z, lerpf(0.20f, 0.68f, std::pow(tap_u, 0.65f)),
                    tap_u, tap_u * 0.8f, lerpf(0.13f, 0.05f, tap_u), hash01(ant.id * 137u),
                    0.82f, 0.96f, 1.00f, tap_a * 0.74f,
                    4.0f, 0.0f, 0.0f, 0.0f
                });
            }
            break;
        }
        case ants::sim::AntType::Worker:
        default: {
            // Plucky mandible/antenna salute starbursts + energetic golden sparkle hop halo
            for (int side = -1; side <= 1; side += 2) {
                float ax = 0.0f, ay = 0.0f, az = 0.0f;
                to_world(static_cast<float>(side) * 0.125f, 0.92f, 0.18f, ax, ay, az);
                const float tw = 0.55f + 0.45f * std::sin(time_sec * 11.0f + static_cast<float>(side));
                out.additive_billboards.push_back(VfxBillboard3D{
                    ax, ay, az, 0.16f * tw * env,
                    age, 1.0f, time_sec * 4.0f * static_cast<float>(side),
                    hash01(ant.id * 149u + static_cast<uint32_t>(side + 2)),
                    1.00f, 0.90f, 0.34f, env * (0.65f + 0.30f * tw),
                    2.0f, 5.0f, 0.50f, 0.0f
                });
            }
            const float hop_u = std::fmod(age * 2.0f, 1.0f);
            const float hop_a = smooth01(hop_u / 0.16f) * (1.0f - smooth01((hop_u - 0.30f) / 0.70f)) * env;
            if (hop_a > 0.02f) {
                out.additive_discs.push_back(VfxGroundDisc3D{
                    x, 0.022f, z + anchor_z, lerpf(0.22f, 0.64f, std::pow(hop_u, 0.65f)),
                    hop_u, time_sec * 2.5f, 0.16f, hash01(ant.id * 151u),
                    1.00f, 0.88f, 0.30f, hop_a * 0.68f,
                    5.0f, 0.0f, 0.0f, 0.0f
                });
            }
            break;
        }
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

struct GetPowPalette {
    float aura[3];        // Warm-gold-blended main aura / cocoon tint
    float accent[3];      // Vibrant class-themed accent (rune ring, helix B, shockwave)
    float spark_gold[3];  // Classic warm-gold transformation sparkles
    float spark_class[3]; // Class-themed burst sparkles & 4-point star flares
    float glow[3];        // Dynamic HDR TerrainGlow color beneath the morphing ant
};

GetPowPalette getpow_palette_for(ants::sim::AntType type) noexcept {
    using ants::sim::AntType;
    switch (type) {
        case AntType::Combat:
            // Warm brass with a white-gold specular glint.
            return GetPowPalette{
                {1.00f, 0.84f, 0.28f}, {1.00f, 0.62f, 0.10f},
                {1.00f, 0.90f, 0.34f}, {1.00f, 0.98f, 0.74f}, {2.25f, 1.54f, 0.62f}
            };
        case AntType::Bomber:
            return GetPowPalette{
                {1.00f, 0.56f, 0.12f}, {1.00f, 0.34f, 0.04f},
                {1.00f, 0.72f, 0.12f}, {1.00f, 0.46f, 0.06f}, {2.18f, 0.94f, 0.18f}
            };
        case AntType::Fire:
            // Bright solar orange-gold + crimson ember sparks
            return GetPowPalette{
                {1.00f, 0.74f, 0.22f},
                {1.00f, 0.40f, 0.08f},
                {1.00f, 0.84f, 0.24f},
                {1.00f, 0.24f, 0.08f},
                {2.35f, 1.26f, 0.26f}
            };
        case AntType::Thief:
            return GetPowPalette{
                {0.49f, 0.25f, 0.82f}, {0.34f, 0.09f, 0.64f},
                {0.66f, 0.45f, 0.96f}, {0.44f, 0.16f, 0.86f}, {0.68f, 0.19f, 1.28f}
            };
        case AntType::Swimmer:
            // Vivid aqua-cyan + sunlit gold shimmer
            return GetPowPalette{
                {0.48f, 0.94f, 0.96f},
                {0.16f, 0.88f, 1.00f},
                {1.00f, 0.90f, 0.34f},
                {0.24f, 0.92f, 1.00f},
                {1.06f, 1.94f, 2.18f}
            };
        case AntType::Worker:
        default:
            // Radiant golden-white
            return GetPowPalette{
                {1.00f, 0.92f, 0.56f},
                {1.00f, 0.84f, 0.30f},
                {1.00f, 0.92f, 0.42f},
                {1.00f, 0.97f, 0.82f},
                {2.18f, 1.88f, 0.88f}
            };
    }
}

void emit_getpow_cocoon(const SceneAnt& ant, float x, float z, int32_t quality, VfxFrameData& out) {
    const float u = clamp01(static_cast<float>(ant.clip_elapsed_ms) / static_cast<float>(kGetPowDurationMs));
    // Smooth zero at exact start (u == 0) and exact end (u >= 1) — zero abrupt pop-in or cutoff!
    if (u <= 0.001f || u >= 1.0f) return;

    const int32_t q = std::clamp(quality, 0, 2);
    const GetPowPalette pal = getpow_palette_for(ant.type);

    // Anchor directly beneath the 3D ant model's feet and track its heroic vertical morph lift.
    const float cx = x;
    const float cz = z + UnitsRenderer3D::kGroundAnchorZOffset;
    const float lift_y = 0.14f * std::sin(kPi * u);
    const float body_y = 0.62f + lift_y;

    // ------------------------------------------------------------------------
    // Phase 1 — Rising Glowing Morph Aura (u in [0.00, 0.52], brisk fade by 0.68 so emerged ant is crisp!)
    // ------------------------------------------------------------------------
    const float aura_in = smooth01(u / 0.14f);
    const float charge = smooth01(u / 0.50f);
    const float aura_out = 1.0f - smooth01((u - 0.48f) / 0.22f);
    const float aura_env = aura_in * aura_out;
    const float charge_int = aura_env * (0.38f + 0.62f * charge);

    // Crisp asymmetric metamorphosis flash envelope over u in [0.42, 0.58], peaking sharply at u = 0.50 (385 ms!)
    float flash_env = 0.0f;
    if (u > 0.42f && u < 0.58f) {
        flash_env = (u <= 0.50f)
            ? smooth01((u - 0.42f) / 0.08f)
            : (1.0f - smooth01((u - 0.50f) / 0.08f));
    }

    if (charge_int > 0.01f) {
        // 1A. Expanding rotating ground rune halo ring beneath the spinning ant (balanced alpha: no white-out!)
        const float ring_r = lerpf(0.38f, 0.88f, std::pow(charge, 0.75f)) +
                             smooth01((u - 0.50f) / 0.24f) * 0.08f + flash_env * 0.06f;
        const float ring_a = clamp01(charge_int * 0.44f + flash_env * 0.10f);
        out.additive_discs.push_back(VfxGroundDisc3D{
            cx, 0.026f, cz, ring_r,
            u, u * kTwoPi * 1.15f, lerpf(0.13f, 0.09f, charge), hash01(ant.id + 7u),
            lerpf(pal.accent[0], pal.spark_gold[0], 0.25f),
            lerpf(pal.accent[1], pal.spark_gold[1], 0.25f),
            lerpf(pal.accent[2], pal.spark_gold[2], 0.25f),
            ring_a,
            3.0f, 0.0f, 0.0f, 0.0f
        });

        // Subtle warm-class inner floor glow (Medium / High)
        if (q >= 1) {
            out.additive_discs.push_back(VfxGroundDisc3D{
                cx, 0.024f, cz, lerpf(0.26f, 0.64f, charge) + flash_env * 0.06f,
                u, -u * 3.2f, 0.12f, hash01(ant.id + 11u),
                pal.aura[0], pal.aura[1], pal.aura[2], clamp01(charge_int * 0.20f + flash_env * 0.06f),
                5.0f, 0.0f, 0.0f, 0.0f
            });
        }

        // 1B. Vertical luminous morphing helical ribbon cocoon wrapping the ant
        const float cocoon_w = lerpf(0.34f, 0.50f, charge) + flash_env * 0.08f;
        const float cocoon_aspect = 1.72f + flash_env * 0.18f;
        const float cocoon_a = clamp01(charge_int * 0.44f + flash_env * 0.10f);
        out.additive_billboards.push_back(VfxBillboard3D{
            cx, body_y + 0.06f, cz, cocoon_w,
            u, cocoon_aspect, 0.0f, hash01(ant.id + 13u),
            lerpf(pal.aura[0], pal.accent[0], 0.35f),
            lerpf(pal.aura[1], pal.accent[1], 0.35f),
            lerpf(pal.aura[2], pal.accent[2], 0.35f),
            cocoon_a,
            4.0f, clamp01(charge * 0.65f + flash_env * 0.35f), 0.0f, 0.0f
        });

        // Delicate translucent rim aura veil (orthographic camera-ward depth bias so ant glows cleanly from within)
        if (q >= 1) {
            constexpr float kVeilBias = 0.36f;
            const float veil_a = clamp01(charge_int * 0.20f);
            if (veil_a > 0.01f) {
                out.additive_billboards.push_back(VfxBillboard3D{
                    cx, (body_y + 0.04f) + kVeilBias * kSinTheta, cz + kVeilBias * kCosTheta,
                    lerpf(0.34f, 0.56f, charge),
                    u, 1.32f, 0.0f, hash01(ant.id + 17u),
                    lerpf(pal.aura[0], pal.accent[0], 0.42f),
                    lerpf(pal.aura[1], pal.accent[1], 0.42f),
                    lerpf(pal.aura[2], pal.accent[2], 0.42f),
                    veil_a,
                    4.0f, charge * 0.55f, 1.0f, 0.0f
                });
            }
        }
    }

    // 1C. Twin counter-rotating 3D helical light ribbons / rising energy orbs spiraling cleanly around the ant
    const float helix_env = smooth01(u / 0.10f) * (1.0f - smooth01((u - 0.48f) / 0.20f));
    if (helix_env > 0.01f) {
        const int per_strand = (q == 0) ? 3 : ((q == 1) ? 5 : 6);
        const float r_base = lerpf(0.66f, 0.44f, charge) + smooth01((u - 0.48f) / 0.20f) * 0.26f;
        for (int s = 0; s < 2; ++s) {
            const float dir = (s == 0) ? 1.0f : -1.0f;
            const float* scol = (s == 0) ? pal.spark_gold : pal.accent;
            for (int k = 0; k < per_strand; ++k) {
                const float frac = static_cast<float>(k) / static_cast<float>(per_strand);
                const float h_prog = std::fmod(u * 1.95f + frac + static_cast<float>(s) * 0.17f, 1.0f);
                const float h_fade = std::sin(h_prog * kPi);
                const float orb_a = helix_env * h_fade * (0.54f + 0.20f * charge);
                if (orb_a < 0.015f) continue;

                const float waist = 0.88f + 0.22f * h_fade;
                const float rad = r_base * waist;
                const float ang = dir * (h_prog * kTwoPi * 1.45f + u * kTwoPi * 2.10f) + static_cast<float>(s) * kPi;
                const float px = cx + std::cos(ang) * rad;
                const float py = 0.08f + lift_y + h_prog * 1.32f;
                const float pz = cz + std::sin(ang) * rad;
                const uint32_t hseed = ant.id * 29u + static_cast<uint32_t>(s * 31 + k * 7);

                if ((k & 1) == 0) {
                    // Glowing rising energy orb / mini 4-point sparkle
                    out.additive_billboards.push_back(VfxBillboard3D{
                        px, py, pz, (0.125f + 0.035f * charge) * (0.60f + 0.45f * h_fade),
                        u, 1.0f, dir * u * 5.2f + frac * kTwoPi, hash01(hseed),
                        scol[0], scol[1], scol[2], clamp01(orb_a),
                        2.0f, 4.0f, 0.68f, 0.0f
                    });
                } else {
                    // Velocity-aligned helical light ribbon streak tangent to the rising 3D spiral
                    const float vx = -std::sin(ang) * rad * dir * 8.5f;
                    const float vy = 2.6f;
                    const float vz = std::cos(ang) * rad * dir * 8.5f;
                    const float vel_r = vx;
                    const float vel_u = vy * kCosTheta - vz * kSinTheta;
                    const float spin = std::atan2(-vel_r, vel_u);
                    out.additive_billboards.push_back(VfxBillboard3D{
                        px, py, pz, (0.095f + 0.025f * charge) * (0.55f + 0.45f * h_fade),
                        u, 2.25f, spin, hash01(hseed),
                        scol[0], scol[1], scol[2], clamp01(orb_a * 0.88f),
                        3.0f, 0.0f, 0.0f, 0.0f
                    });
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // Phase 2 — Peak Morph Flash (u in [0.42, 0.58], crisp diamond burst at u = 0.50!)
    //           + Expanding Horizontal Energy Shockwave Ring (u in [0.48, 0.92])
    // ------------------------------------------------------------------------
    if (flash_env > 0.01f) {
        // Orthographic camera-ward depth bias (+0.44 along kViewDir = zero screen-space drift)
        // so the crisp metamorphosis starburst sits cleanly over the exact class-swap frame without clipping white!
        constexpr float kFlashBias = 0.44f;
        const float fx = cx;
        const float fy = (body_y + 0.08f) + kFlashBias * kSinTheta;
        const float fz = cz + kFlashBias * kCosTheta;

        // 2A. Vivid class-colored translucent rim metamorphosis shell
        out.additive_billboards.push_back(VfxBillboard3D{
            fx, fy, fz, lerpf(0.36f, 0.68f, flash_env),
            u, 1.12f, 0.0f, hash01(ant.id + 19u),
            lerpf(pal.aura[0], pal.accent[0], 0.45f),
            lerpf(pal.aura[1], pal.accent[1], 0.45f),
            lerpf(pal.aura[2], pal.accent[2], 0.45f),
            clamp01(flash_env * 0.28f),
            4.0f, flash_env, 1.0f, 0.0f
        });

        // 2B. Crisp golden-class 8-ray metamorphosis starburst
        out.additive_billboards.push_back(VfxBillboard3D{
            fx, fy, fz, lerpf(0.26f, 0.68f, std::pow(flash_env, 0.75f)),
            u, 1.0f, (u - 0.50f) * 3.8f + hash01(ant.id + 23u) * kTwoPi, hash01(ant.id + 29u),
            lerpf(pal.spark_gold[0], 1.00f, 0.45f),
            lerpf(pal.spark_gold[1], 0.96f, 0.45f),
            lerpf(pal.spark_gold[2], 0.72f, 0.45f),
            clamp01(flash_env * 0.56f),
            2.0f, 8.0f, 0.74f, 0.0f
        });

        // 2C. Long needle-sharp 4-point diamond hero cross-flare right at the swap instant (Medium / High)
        if (q >= 1) {
            const float cross_a = flash_env * flash_env * 0.64f;
            if (cross_a > 0.015f) {
                out.additive_billboards.push_back(VfxBillboard3D{
                    fx, fy, fz, lerpf(0.40f, 1.12f, flash_env),
                    u, 1.0f, (u - 0.50f) * 1.6f, hash01(ant.id + 31u),
                    lerpf(1.00f, pal.accent[0], 0.35f),
                    lerpf(0.98f, pal.accent[1], 0.35f),
                    lerpf(0.88f, pal.accent[2], 0.35f),
                    clamp01(cross_a),
                    2.0f, 4.0f, 0.94f, 0.0f
                });
            }
        }
    }

    // 2D. Crisp expanding horizontal energy shockwave ring pulsing along the ground (u in [0.48, 0.92])
    if (u > 0.48f && u < 0.92f) {
        const float sw_u = clamp01((u - 0.48f) / 0.44f);
        const float sw_a = smooth01(sw_u / 0.08f) * std::pow(1.0f - smooth01((sw_u - 0.16f) / 0.84f), 1.25f);
        if (sw_a > 0.015f) {
            out.additive_discs.push_back(VfxGroundDisc3D{
                cx, 0.036f, cz, lerpf(0.46f, 1.72f, std::pow(sw_u, 0.55f)),
                sw_u, -sw_u * 1.8f, lerpf(0.11f, 0.045f, sw_u), hash01(ant.id + 37u),
                lerpf(pal.accent[0], pal.spark_gold[0], 0.22f),
                lerpf(pal.accent[1], pal.spark_gold[1], 0.22f),
                lerpf(pal.accent[2], pal.spark_gold[2], 0.22f),
                clamp01(sw_a * 0.68f),
                5.0f, 1.0f, 0.0f, 0.0f
            });
        }
        // Secondary inner golden harmonic pulse ring (Medium / High)
        if (q >= 1 && u > 0.51f && u < 0.88f) {
            const float sw2_u = clamp01((u - 0.51f) / 0.37f);
            const float sw2_a = smooth01(sw2_u / 0.10f) * std::pow(1.0f - smooth01((sw2_u - 0.16f) / 0.84f), 1.30f);
            if (sw2_a > 0.015f) {
                out.additive_discs.push_back(VfxGroundDisc3D{
                    cx, 0.034f, cz, lerpf(0.30f, 1.24f, std::pow(sw2_u, 0.62f)),
                    sw2_u, sw2_u * 2.2f, lerpf(0.095f, 0.045f, sw2_u), hash01(ant.id + 41u),
                    pal.spark_gold[0], pal.spark_gold[1], pal.spark_gold[2],
                    clamp01(sw2_a * 0.42f),
                    5.0f, 1.0f, 0.0f, 0.0f
                });
            }
        }
    }

    // ------------------------------------------------------------------------
    // Phase 3 — Celebratory Particle Burst (u in [0.46, 1.00], wide sparkling bloom fading smoothly to 0)
    // ------------------------------------------------------------------------
    if (u > 0.46f) {
        const int burst_count = (q == 0) ? 12 : ((q == 1) ? 16 : 20);
        const uint32_t bseed = ant.id * 131u + 0x507Au;
        const float clip_sec = static_cast<float>(kGetPowDurationMs) * 0.001f;

        for (int i = 0; i < burst_count; ++i) {
            const uint32_t ps = bseed + static_cast<uint32_t>(i) * 29u;
            const float delay = hash01(ps + 1u) * 0.030f;
            const float start_u = 0.46f + delay;
            if (u <= start_u) continue;
            const float span_u = std::max(0.18f, 1.0f - start_u);
            const float bu = clamp01((u - start_u) / span_u);
            if (bu >= 1.0f) continue;

            const float env = smooth01(bu / 0.08f) * std::pow(1.0f - smooth01((bu - 0.34f) / 0.66f), 1.30f);
            if (env < 0.015f) continue;

            const float h2 = hash01(ps + 2u);
            const float h3 = hash01(ps + 3u);
            const float h4 = hash01(ps + 4u);
            const float h5 = hash01(ps + 5u);
            const float h6 = hash01(ps + 6u);

            const float sector = kTwoPi / static_cast<float>(burst_count);
            const float ang = static_cast<float>(i) * sector + (h2 - 0.5f) * sector * 0.60f;
            using ants::sim::AntType;
            const int pkind = ant.type == AntType::Bomber ? 1 :
                              ant.type == AntType::Combat ? 0 : i % 3;  // 0: 4-point star flare, 1: tapered spark streak, 2: fluttering mote

            float spd_h = 2.45f + 1.45f * h3;
            float spd_y = 2.40f + 1.55f * h4;
            float grav = 3.4f;
            float drag = 2.5f;
            if (pkind == 1) {
                spd_h = 3.15f + 1.85f * h3;
                spd_y = 2.75f + 1.65f * h4;
                grav = 4.8f;
                drag = 2.2f;
            } else if (pkind == 2) {
                spd_h = 1.85f + 1.25f * h3;
                spd_y = 1.90f + 1.25f * h4;
                grav = 2.1f;
                drag = 3.1f;
            }

            if (ant.type == AntType::Swimmer) {
                grav = 25.0f;
                spd_y = 2.8f + h4 * 1.6f;
            }
            const float dt = bu * span_u * clip_sec;
            const float drag_t = (1.0f - std::exp(-dt * drag)) / drag;
            const float drag_v = std::exp(-dt * drag);
            const float flutter_phase = dt * (9.5f + 5.5f * h5) + h6 * kTwoPi;
            const float flutter_amp = (pkind == 2 ? 0.060f : 0.025f) * smooth01(bu / 0.25f);
            const float fl_x = std::cos(flutter_phase) * flutter_amp;
            const float fl_z = std::sin(flutter_phase * 0.85f) * flutter_amp;

            const float rh = 0.34f + spd_h * drag_t;
            const float px = cx + std::cos(ang) * rh + fl_x;
            const float pz = cz + std::sin(ang) * rh + fl_z;
            float py = (0.56f + lift_y + (h4 - 0.30f) * 0.28f) + spd_y * dt - 0.5f * grav * dt * dt;
            float vy = spd_y - grav * dt;
            if (py < 0.08f) {
                py = 0.08f + std::fabs(py - 0.08f) * 0.25f;
                vy = std::fabs(vy) * 0.25f;
            }

            const float twinkle = (pkind == 1)
                ? (0.84f + 0.16f * std::sin(bu * 18.0f + h6 * kTwoPi))
                : (0.72f + 0.28f * std::sin(bu * 22.0f + h6 * kTwoPi));
            const float base_a = (pkind == 0) ? 0.86f : ((pkind == 1) ? 0.82f : 0.78f);
            const float alpha = clamp01(env * twinkle * base_a);
            if (alpha < 0.015f) continue;

            const float* bcol = ((i & 1) == 0) ? pal.spark_class : pal.spark_gold;
            const float hot_launch = (1.0f - smooth01(bu / 0.20f)) * 0.18f;
            const float cr = lerpf(bcol[0], 1.00f, hot_launch);
            const float cg = lerpf(bcol[1], 0.98f, hot_launch);
            const float cb = lerpf(bcol[2], 0.86f, hot_launch);

            if (ant.type == AntType::Thief) {
                out.alpha_billboards.push_back(VfxBillboard3D{
                    px, py, pz, 0.28f + 0.52f * bu, bu, 1.1f, ang + bu, h6,
                    0.19f, 0.07f, 0.32f, alpha * 0.86f, 1.0f, 0.0f, 0.0f, 0.0f
                });
            } else if (ant.type == AntType::Swimmer) {
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py, pz, 0.12f + 0.08f * h5, bu, 1.35f, std::atan2(-std::cos(ang), vy), h6,
                    0.35f, 0.86f, 1.0f, alpha, 3.0f, 0.0f, 0.0f, 0.0f
                });
            } else if (ant.type == AntType::Fire) {
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py + bu * 0.35f, pz, 0.11f + 0.08f * h5, bu, 1.45f, fl_x, h6,
                    cr, cg, cb, alpha, 0.0f, 0.0f, 0.0f, 0.0f
                });
            } else if (pkind == 0) {
                // Shimmering mini 4-point star flare
                const float spin = (((i & 2) == 0) ? 1.0f : -1.0f) * bu * 2.4f + h6 * kPi;
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py, pz, (0.175f + 0.065f * h5) * (0.50f + 0.60f * env),
                    bu, 1.0f, spin, h6,
                    cr, cg, cb, alpha,
                    2.0f, 4.0f, 0.86f, 0.0f
                });
            } else if (pkind == 1) {
                // Velocity-aligned glowing spark comet streak
                const float vh = spd_h * drag_v;
                const float vel_r = std::cos(ang) * vh;
                const float vel_u = vy * kCosTheta - std::sin(ang) * vh * kSinTheta;
                const float spin = std::atan2(-vel_r, vel_u);
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py, pz, (0.095f + 0.035f * h5) * (0.50f + 0.55f * env),
                    bu, 2.60f, spin, h6,
                    cr, cg, cb, alpha,
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            } else {
                // Soft glowing fairy-dust sparkle mote
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py, pz, (0.120f + 0.045f * h5) * (0.50f + 0.55f * env),
                    bu, 1.0f, bu * 1.8f + h6 * kTwoPi, h6,
                    cr, cg, cb, alpha,
                    2.0f, 4.0f, 0.30f, 0.0f
                });
            }
        }
    }

    // Dynamic class-themed ground illumination peaking cleanly at u = 0.50 and fading smoothly to 0 at u = 1.00
    const float glow_fade = smooth01(u / 0.14f) * (1.0f - smooth01((u - 0.56f) / 0.44f));
    const float glow_int = glow_fade * (0.28f + 0.24f * charge + 0.44f * flash_env);
    if (glow_int > 0.02f) {
        const float glow_rad = lerpf(1.60f, 2.45f, charge) + flash_env * 0.35f;
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{
                cx, cz, glow_rad, glow_int,
                pal.glow[0] * 0.82f,
                pal.glow[1] * 0.82f,
                pal.glow[2] * 0.82f
            },
            78.0f
        });
    }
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

    // Gentle surfacing ring + subtle water droplets as head & goggles smoothly rise through Y = 0
    if (local_t >= 2.740f && local_t < 3.380f) {
        const float u = clamp01((local_t - 2.740f) / 0.640f);
        const float ra = smooth01(u / 0.18f) * (1.0f - smooth01((u - 0.34f) / 0.66f));
        if (ra > 0.02f) {
            out.alpha_discs.push_back(VfxGroundDisc3D{
                x, 0.022f, z, lerpf(0.18f, 0.78f, std::pow(u, 0.68f)),
                u, u * 0.7f, lerpf(0.13f, 0.045f, u), hash01(seed + 1u),
                0.86f, 0.97f, 1.00f, ra * 0.62f,
                4.0f, 0.0f, 0.0f, 0.0f
            });
        }
        if (u < 0.70f) {
            const float dt = u * 0.38f;
            for (int i = 0; i < 3; ++i) {
                const float ang = (static_cast<float>(i) / 3.0f) * kTwoPi +
                                  hash01(seed + 11u + static_cast<uint32_t>(i)) * 0.7f;
                const float spd_h = 0.34f + hash01(seed + 23u + static_cast<uint32_t>(i)) * 0.28f;
                const float spd_y = 0.95f + hash01(seed + 37u + static_cast<uint32_t>(i)) * 0.35f;
                const float py = 0.07f + spd_y * dt - 4.8f * dt * dt;
                if (py < 0.02f) continue;
                const float vy = spd_y - 9.6f * dt;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    x + std::cos(ang) * spd_h * dt, py, z + std::sin(ang) * spd_h * dt,
                    0.062f * (1.0f - u * 0.35f), u, 1.50f, std::atan2(std::cos(ang) * spd_h, vy),
                    hash01(seed + 53u + static_cast<uint32_t>(i)),
                    0.86f, 0.97f, 1.00f, (1.0f - u / 0.70f) * 0.58f,
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            }
        }
    } else if (local_t >= 3.860f && local_t < 4.340f) {
        // Gentle closing collar ring when the Swimmer eases smoothly back beneath the water
        const float u = clamp01((local_t - 3.860f) / 0.480f);
        const float ra = smooth01(u / 0.24f) * (1.0f - smooth01((u - 0.40f) / 0.60f));
        if (ra > 0.02f) {
            out.alpha_discs.push_back(VfxGroundDisc3D{
                x, 0.021f, z, lerpf(0.18f, 0.56f, std::pow(u, 0.72f)),
                u, u * 0.6f, lerpf(0.12f, 0.045f, u), hash01(seed + 71u),
                0.82f, 0.95f, 1.00f, ra * 0.44f,
                4.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }
}

void emit_swimmer_bridge_work(const SceneAnt& ant,
                              float wx, float wz,
                              const ants::sim::WorldState* world_fog_guard,
                              VfxFrameData& out) {
    const bool is_build = (ant.state == ants::sim::UnitState::BuildingBridge);
    const bool is_water = ant.is_swimming ||
                          ant.loco_clip == 1035u || ant.loco_clip == 1036u || ant.loco_clip == 1037u ||
                          ant.loco_clip == 1039u || ant.loco_clip == 1040u || ant.loco_clip == 1041u;
    const uint32_t dur_ms = is_water ? 500u : 480u;
    const uint32_t cycle = ant.clip_elapsed_ms / dur_ms;
    const float u = static_cast<float>(ant.clip_elapsed_ms % dur_ms) / static_cast<float>(dur_ms);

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
    const uint32_t base_seed = ant.id * 97u + cycle * 193u + (is_build ? 17u : 53u);

    // Target bridge tile sits one step forward along facing; verify fog visibility before emitting there.
    const float bridge_x = wx + fx * 0.96f;
    const float bridge_z = wz + fz * 0.96f;
    const bool bridge_vis = tile_visible(world_fog_guard, bridge_x, bridge_z);

    // Shovel-surface water collar ripple while the yellow shovel surges out of the pond (`asbbw`/`asdbw`).
    if (is_water && u >= 0.16f && u <= 0.88f) {
        const float ru = clamp01((u - 0.16f) / 0.72f);
        const float ra = smooth01(ru / 0.18f) * (1.0f - smooth01((ru - 0.36f) / 0.64f));
        if (ra > 0.02f) {
            const float sx = wx + fx * (is_build ? 0.24f : 0.36f);
            const float sz = wz + fz * (is_build ? 0.24f : 0.36f);
            out.alpha_discs.push_back(VfxGroundDisc3D{
                sx, 0.022f, sz, lerpf(0.18f, 0.68f, std::pow(ru, 0.66f)),
                ru, ru * 0.7f, lerpf(0.14f, 0.05f, ru), hash01(base_seed + 3u),
                0.84f, 0.96f, 1.00f, ra * 0.68f,
                4.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }

    // Ballistic throw / scoop window synced to CHD shovelgravel.wav (240 ms) / shovelwater.wav (180 ms).
    const float u_start = is_water ? 0.24f : 0.34f;
    const float u_span = is_water ? 0.70f : 0.62f;
    if (u < u_start || u > u_start + u_span) return;
    const float pu = clamp01((u - u_start) / u_span);

    // Build throws dirt/mud FORWARD (+f) from swimmer onto bridge; Remove digs bridge & scoops BACKWARD (-f).
    const float start_fwd = is_build ? 0.22f : 0.92f;
    const float end_fwd = is_build ? 1.04f : -0.36f;
    const float start_lat = is_build ? -0.16f : -0.06f;
    const float end_lat = is_build ? 0.00f : -0.26f;

    // 1. Ballistic flying dirt/mud clods arcing along the throw or scoop-back trajectory.
    const int n_clods = is_water ? 5 : 7;
    for (int i = 0; i < n_clods; ++i) {
        const uint32_t s = base_seed + 29u + static_cast<uint32_t>(i) * 19u;
        const float delay = hash01(s) * 0.14f;
        if (pu <= delay) continue;
        const float tu = clamp01((pu - delay) / std::max(0.20f, 1.0f - delay));
        if (tu >= 1.0f) continue;

        const float spread_f = (hash01(s + 1u) - 0.5f) * 0.28f;
        const float spread_l = (hash01(s + 2u) - 0.5f) * 0.34f;
        const float fwd = lerpf(start_fwd, end_fwd + spread_f, tu);
        const float lat = lerpf(start_lat, end_lat + spread_l, tu);
        const float px = wx + fx * fwd + rx * lat;
        const float pz = wz + fz * fwd + rz * lat;
        if (!tile_visible(world_fog_guard, px, pz)) continue;

        const float arc_h = (is_water ? 0.56f : 0.64f) + hash01(s + 3u) * 0.22f;
        const float y0 = is_water ? 0.18f : 0.22f;
        const float y1 = 0.05f;
        const float py = lerpf(y0, y1, tu) + 4.0f * arc_h * tu * (1.0f - tu);
        const float env = smooth01(tu / 0.12f) * (1.0f - smooth01((tu - 0.72f) / 0.28f));
        if (env < 0.03f) continue;

        const float shade = lerpf(0.76f, 1.12f, hash01(s + 4u));
        const float cr = (is_water ? 0.42f : 0.54f) * shade;
        const float cg = (is_water ? 0.29f : 0.38f) * shade;
        const float cb = (is_water ? 0.16f : 0.21f) * shade;
        out.alpha_billboards.push_back(VfxBillboard3D{
            px, std::max(0.03f, py), pz,
            (0.095f + hash01(s + 5u) * 0.055f) * (1.0f - 0.25f * tu),
            tu, 0.92f, tu * (i % 2 == 0 ? 4.2f : -3.8f) + hash01(s + 6u) * kTwoPi,
            hash01(s + 7u),
            cr, cg, cb, env * 0.90f,
            1.0f, 0.0f, 0.0f, 0.0f
        });
    }

    // 2. Water spray droplets (in water) or dusty gravel puffs (on land) synced to the scoop/impact.
    if (is_water) {
        for (int i = 0; i < 6; ++i) {
            const uint32_t s = base_seed + 211u + static_cast<uint32_t>(i) * 23u;
            const float delay = hash01(s) * 0.12f;
            if (pu <= delay) continue;
            const float tu = clamp01((pu - delay) / std::max(0.20f, 1.0f - delay));
            if (tu >= 1.0f) continue;
            const float fwd = lerpf(start_fwd, end_fwd + (hash01(s + 1u) - 0.5f) * 0.42f, tu);
            const float lat = lerpf(start_lat, end_lat + (hash01(s + 2u) - 0.5f) * 0.46f, tu);
            const float px = wx + fx * fwd + rx * lat;
            const float pz = wz + fz * fwd + rz * lat;
            if (!tile_visible(world_fog_guard, px, pz)) continue;
            const float peak_h = 0.62f + hash01(s + 3u) * 0.26f;
            const float py = lerpf(0.14f, 0.04f, tu) + 4.0f * peak_h * tu * (1.0f - tu);
            const float dfwd = end_fwd - start_fwd;
            const float vy = (0.04f - 0.14f) + 4.0f * peak_h * (1.0f - 2.0f * tu);
            const float spin = std::atan2(fx * dfwd, vy);
            out.alpha_billboards.push_back(VfxBillboard3D{
                px, std::max(0.03f, py), pz,
                (0.105f + hash01(s + 4u) * 0.045f) * (1.0f - 0.35f * tu),
                tu, 1.85f, spin, hash01(s + 5u),
                0.84f, 0.96f, 1.00f, (1.0f - tu * 0.78f) * 0.88f,
                3.0f, 0.0f, 0.0f, 0.0f
            });
        }
    } else if (bridge_vis) {
        // Warm tan dust puffs kicking up at the bridge tile (on landing for Build, on dig-out for Remove).
        const float dust_u = is_build ? clamp01((pu - 0.42f) / 0.58f) : clamp01(pu / 0.72f);
        if (dust_u > 0.0f && dust_u < 1.0f) {
            const float env = smooth01(dust_u / 0.18f) * (1.0f - smooth01((dust_u - 0.35f) / 0.65f));
            for (int i = 0; i < 3; ++i) {
                const uint32_t s = base_seed + 317u + static_cast<uint32_t>(i) * 17u;
                const float ang = static_cast<float>(i) * 2.094f + hash01(s) * 0.8f;
                const float rad = lerpf(0.05f, 0.26f, dust_u);
                out.alpha_billboards.push_back(VfxBillboard3D{
                    bridge_x + std::cos(ang) * rad, 0.08f + dust_u * 0.28f, bridge_z + std::sin(ang) * rad,
                    lerpf(0.14f, 0.32f, dust_u), dust_u, 1.0f, dust_u * 1.4f, hash01(s + 1u),
                    0.76f, 0.64f, 0.46f, env * 0.58f,
                    1.0f, 0.0f, 0.0f, 0.0f
                });
            }
        }
    }

    // 3. Landing water ripple ring when thrown dirt/spray hits the water/bridge target (or falls behind in water).
    if (pu >= 0.54f) {
        const float lu = clamp01((pu - 0.54f) / 0.46f);
        const float la = smooth01(lu / 0.18f) * (1.0f - smooth01((lu - 0.35f) / 0.65f));
        const float hit_x = wx + fx * end_fwd + rx * end_lat;
        const float hit_z = wz + fz * end_fwd + rz * end_lat;
        if (la > 0.02f && (is_build || is_water) && tile_visible(world_fog_guard, hit_x, hit_z)) {
            out.alpha_discs.push_back(VfxGroundDisc3D{
                hit_x, 0.022f, hit_z, lerpf(0.14f, 0.54f, std::pow(lu, 0.68f)),
                lu, lu * 0.6f, lerpf(0.12f, 0.05f, lu), hash01(base_seed + 409u),
                0.82f, 0.94f, 1.00f, la * 0.58f,
                4.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }
}

void emit_fire_preignition(const SceneAnt& ant,
                           float ant_x, float ant_z,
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

        // True world-space tapered solar cone from the raised magnifying-glass lens straight down to the exact
        // target tile center (identical on all 8 facings; renderer adds terrain height to both endpoints so it
        // stays aligned across ramps/plateaus). Not counted in `lightning_beams` (storm-only stat).
        // `fog_exempt = 2` marks it ground-relative; strike_x/z carry the lens-holder XZ for ground sampling.
        const size_t dir = static_cast<size_t>(ant.facing & 7u);
        float dx = static_cast<float>(kFacingDx[dir]);
        float dz = static_cast<float>(kFacingDz[dir]);
        const float dlen = std::hypot(dx, dz);
        if (dlen > 1e-4f) {
            dx /= dlen;
            dz /= dlen;
        }
        constexpr float kLensReach = 0.30f;
        constexpr float kLensHeight = 0.64f;
        const float lens_x = ant_x + dx * kLensReach;
        const float lens_z = ant_z + dz * kLensReach;
        const float flick = 0.94f + 0.06f * std::sin(time_sec * 31.0f + static_cast<float>(ant.id));
        out.lightning_beams.push_back(VfxLightningBeam3D{
            lens_x, kLensHeight, lens_z, lerpf(0.095f, 0.070f, focus),
            fx, 0.03f, fz, lerpf(0.050f, 0.030f, focus),
            1.00f, 0.80f, 0.30f, beam_a * 0.46f * flick,
            2.4f, ant_x, ant_z, 2.0f
        });
        out.lightning_beams.push_back(VfxLightningBeam3D{
            lens_x, kLensHeight, lens_z, lerpf(0.038f, 0.026f, focus),
            fx, 0.03f, fz, lerpf(0.020f, 0.012f, focus),
            1.00f, 0.96f, 0.72f, beam_a * 0.95f * flick,
            10.0f, ant_x, ant_z, 2.0f
        });
    }

    // 2. Warm golden-amber heat shimmer directly on the terrain (zero black scorch base under flames)
    if (u >= 0.32f) {
        const float su = smooth01((u - 0.32f) / 0.68f);
        out.additive_discs.push_back(VfxGroundDisc3D{
            fx, 0.018f, fz, lerpf(0.14f, 0.44f, su),
            su, hash01(base_seed + 7u) * kTwoPi, 0.22f, hash01(base_seed + 11u),
            1.00f, 0.62f, 0.16f, su * 0.44f,
            5.0f, 1.0f, 0.0f, 0.0f
        });
    }

    // 3. Rising smoke wisps & sizzling starter embers before full flame catches
    if (u >= 0.34f) {
        const float sm = clamp01((u - 0.34f) / 0.66f);
        for (int i = 0; i < 4; ++i) {
            const float cyc = std::fmod(sm * 2.25f + static_cast<float>(i) * 0.25f, 1.0f);
            const float ang = static_cast<float>(i) * 1.57f + time_sec * 2.6f + cyc * 2.0f;
            const float rad = lerpf(0.0f, 0.16f, cyc);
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
            const float cyc = std::fmod(sm * 3.8f + static_cast<float>(i) * 0.21f, 1.0f);
            const float ang = static_cast<float>(i) * 1.256f + hash01(base_seed + 53u + static_cast<uint32_t>(i)) * 0.5f;
            const float rad = cyc * 0.26f;
            const float py = 0.04f + cyc * (0.68f + 0.28f * sm) - 0.64f * cyc * cyc;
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
    if (u >= 0.68f && u <= 0.90f) {
        const float fu = (u - 0.68f) / 0.22f;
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
        const float hs = lerpf(0.16f, 0.94f, fu);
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

void emit_bomb_defuse(const SceneAnt& ant, float bx, float bz, float time_sec, VfxFrameData& out) {
    const float u = clamp01(static_cast<float>(ant.clip_elapsed_ms) / 1100.0f);
    if (u >= 0.98f) return;
    const uint32_t seed = ant.id * 97u + 311u;
    if (u >= 0.18f && u < 0.58f) {
        const float pu = (u - 0.18f) / 0.40f;
        for (int i = 0; i < 4; ++i) {
            const float cyc = std::fmod(pu * 2.8f + static_cast<float>(i) * 0.25f, 1.0f);
            const float ang = static_cast<float>(i) * 1.57f + time_sec * 4.2f + hash01(seed + static_cast<uint32_t>(i)) * 0.8f;
            const float r = 0.05f + cyc * 0.24f;
            const float py = 0.36f + cyc * 0.30f - 0.22f * cyc * cyc;
            out.additive_billboards.push_back(VfxBillboard3D{
                bx + std::cos(ang) * r, std::max(0.08f, py), bz + std::sin(ang) * r,
                0.085f * (1.0f - 0.45f * cyc), cyc, 2.2f, ang, hash01(seed + 19u + static_cast<uint32_t>(i)),
                1.00f, lerpf(0.92f, 0.48f, cyc), lerpf(0.36f, 0.06f, cyc), (1.0f - cyc) * 0.92f, 3.0f, 0.0f, 0.0f, 0.0f
            });
        }
        const float flk = 0.72f + 0.28f * std::sin(time_sec * 34.0f + static_cast<float>(ant.id));
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{bx, bz, 1.25f, 0.65f * flk * (1.0f - 0.35f * pu), 1.95f, 0.88f, 0.22f}, 28.0f
        });
    }
    if (u >= 0.54f && u <= 0.96f) {
        const float su = (u - 0.54f) / 0.42f;
        const float ring_a = smooth01(su / 0.16f) * (1.0f - smooth01((su - 0.48f) / 0.52f));
        if (ring_a > 0.02f) {
            out.overlay_discs.push_back(VfxGroundDisc3D{
                bx, 0.024f, bz, lerpf(0.24f, 0.76f, smooth01(su / 0.65f)),
                su, time_sec * 2.4f, 0.13f, hash01(seed + 41u),
                0.24f, 0.96f, 0.78f, ring_a * 0.88f, 3.0f, 0.0f, 0.0f, 0.0f
            });
            out.glows.push_back(VfxGlowCandidate{
                TerrainGlow{bx, bz, lerpf(1.05f, 1.85f, su), ring_a * 0.85f, 0.28f, 1.15f, 0.92f}, 36.0f
            });
        }
        for (int i = 0; i < 6; ++i) {
            const float pu = clamp01((su - static_cast<float>(i % 3) * 0.07f) / 0.86f);
            if (pu <= 0.0f || pu >= 1.0f) continue;
            const float ang = static_cast<float>(i) * 1.047f + hash01(seed + 61u + static_cast<uint32_t>(i)) * 0.6f;
            const float r = lerpf(0.05f, 0.34f + static_cast<float>(i % 2) * 0.10f, std::pow(pu, 0.70f));
            const float py = 0.16f + (0.72f + static_cast<float>(i % 3) * 0.12f) * std::pow(pu, 0.82f);
            const float env = smooth01(pu / 0.18f) * (1.0f - smooth01((pu - 0.38f) / 0.62f));
            out.alpha_billboards.push_back(VfxBillboard3D{
                bx + std::cos(ang) * r, py, bz + std::sin(ang) * r, lerpf(0.18f, 0.42f, pu),
                pu, 0.95f, pu * 1.8f, hash01(seed + 83u + static_cast<uint32_t>(i)),
                0.84f, 0.88f, 0.92f, env * 0.72f, 1.0f, 0.0f, 0.0f, 0.0f
            });
        }
        for (int i = 0; i < 6; ++i) {
            const float pu = clamp01(su / 0.68f);
            if (pu >= 1.0f) break;
            const float ang = static_cast<float>(i) * 1.047f + 0.32f;
            const float rad = lerpf(0.06f, 0.46f + hash01(seed + 113u + static_cast<uint32_t>(i)) * 0.18f, pu);
            const float py = std::max(0.06f, 0.24f + 0.56f * pu - 0.62f * pu * pu);
            out.additive_billboards.push_back(VfxBillboard3D{
                bx + std::cos(ang) * rad, py, bz + std::sin(ang) * rad, 0.08f * (1.0f - 0.5f * pu),
                pu, 2.3f, ang, hash01(seed + 137u + static_cast<uint32_t>(i)),
                1.00f, lerpf(0.84f, 0.36f, pu), lerpf(0.28f, 0.04f, pu), (1.0f - pu) * 0.90f, 3.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }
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
    ground_fire_begin = 0u;
    alpha_discs.clear();
    additive_discs.clear();
    overlay_discs.clear();
    glows.clear();
    ripples.clear();
    counts = VfxFrameStats{};
}

void collect_extinguisher_spray(const SceneList& scene, const ants::sim::WorldState* world,
                                const TerrainRenderer3D* terrain, float time_sec, VfxFrameData& out) {
    for (const SceneAnt& ant : scene.ants) {
        if (ant.frozen || ant.state != ants::sim::UnitState::ExtinguishingFire) continue;
        const float x = static_cast<float>(ant.draw_x) / 32.0f;
        const float z = static_cast<float>(ant.draw_y) / 32.0f;
        if (!tile_visible(world, x, z)) continue;
        const size_t dir = ant.facing & 7u;
        const float tx = static_cast<float>(ant.tile_x + kFacingDx[dir]);
        const float tz = static_cast<float>(ant.tile_y + kFacingDz[dir]);
        const auto it = std::find_if(out.fire_emitters.begin(), out.fire_emitters.end(),
            [tx, tz](const FireEmitter3D& e) { return std::floor(e.cx) == tx && std::floor(e.cz) == tz; });
        if (it == out.fire_emitters.end() || !tile_visible(world, it->cx, it->cz)) continue;

        const float az = z + UnitsRenderer3D::kGroundAnchorZOffset;
        const float dx = it->cx - x, dz = it->cz - az;
        const float reach = 0.38f / std::max(0.40f, std::hypot(dx, dz));
        const float nozzle = 0.78f + (terrain ? terrain->sample_hyper_height(x, az) : 0.0f);
        // h_span already includes the tall wall multiplier. Keep the plume in
        // the upper third even when the two feet are on different terraces.
        const float impact = it->min_y + 0.82f * it->h_span;
        const float arc = 0.28f + 0.50f * std::abs(impact - nozzle);
        for (uint32_t i = 0; i < 24u; ++i) {
            const float u = (static_cast<float>(i) + std::fmod(time_sec * 96.0f, 1.0f)) / 24.0f;
            const float seed = hash01(ant.id * 31u + i);
            const float spread = (0.012f + 0.19f * u * u) * seed;
            const float a = seed * kTwoPi + time_sec * 13.0f;
            const float t = lerpf(reach, 1.0f, u);
            const float px = x + dx * t + spread * std::cos(a);
            const float pz = az + dz * t + spread * std::sin(a);
            const float py = lerpf(nozzle, impact, u) + 4.0f * arc * u * (1.0f - u);
            out.alpha_billboards.push_back(VfxBillboard3D{
                px, py, pz, 0.055f + 0.105f * u, u, 1.0f, a, seed,
                0.83f, 0.95f, 1.0f, 0.82f, 3.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }
}

void collect_vfx_frame(const SceneList& scene,
                       const ants::sim::WorldState* world_fog_guard,
                       float min_tx, float max_tx,
                       float min_tz, float max_tz,
                       float time_sec,
                       const std::vector<FireEmitter3D>* pre_fire,
                       const std::vector<SparkEmitter3D>* pre_sparks,
                       VfxFrameData& out,
                       bool include_pollen,
                       int32_t quality,
                       uint8_t viewer_team_id) {
    out.clear();
    constexpr float kMargin = 6.0f;
    auto in_view = [&](float wx, float wz) noexcept {
        return wx >= min_tx - kMargin && wx <= max_tx + kMargin &&
               wz >= min_tz - kMargin && wz <= max_tz + kMargin;
    };

    // Apply the same footprint policy to model emitters and SceneList fallbacks.
    const auto allied_owner = [&](uint8_t owner) {
        return owner < ants::sim::MAX_PLAYERS && world_fog_guard != nullptr &&
               world_fog_guard->are_allies(viewer_team_id, owner);
    };
    const auto emitters_allowed = [&](int32_t tx, int32_t tz, bool allow_shroud, bool& shrouded) {
        shrouded = world_fog_guard != nullptr && world_fog_guard->fog_of_war_enabled &&
                   !world_fog_guard->is_tile_visible(tx, tz);
        return !shrouded || (allow_shroud && world_fog_guard->is_tile_revealed(tx, tz));
    };
    const auto add_fire = [&](const FireEmitter3D& fe, int32_t tx, int32_t tz) {
        bool shrouded = false;
        if (!in_view(fe.cx, fe.cz) || !emitters_allowed(tx, tz, fe.allows_shroud(), shrouded)) return;
        out.fire_emitters.push_back(fe);
        ++out.counts.fire_walls;
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{fe.cx, fe.cz, shrouded ? 1.85f : 2.25f, shrouded ? 0.48f : 0.82f, 1.95f, 0.70f, 0.16f},
            40.0f
        });
    };
    if (pre_fire != nullptr) {
        for (const FireEmitter3D& fe : *pre_fire) {
            add_fire(fe, static_cast<int32_t>(std::floor(fe.cx)), static_cast<int32_t>(std::floor(fe.cz)));
        }
        // Pre-collected emitters already carry world-space Y; everything appended later is ground-relative.
        out.ground_fire_begin = out.fire_emitters.size();
    } else {
        for (const SceneStructure& s : scene.structures) {
            if (s.kind != SceneStructureKind::FireWall) continue;
            const float wx = static_cast<float>(s.anchor_col) + 0.48f;
            const float wz = static_cast<float>(s.anchor_row) + 0.62f;
            const float phase = std::fmod(static_cast<float>(s.anchor_col * 5 + s.anchor_row * 11) * 0.31f, 2.0f);
            const float scale = allied_owner(s.team_or_kind) ? -0.88f : 0.88f;
            add_fire(FireEmitter3D{wx, 0.04f, wz, scale, 0.24f, 1.25f, 0.19f, time_sec + phase},
                     s.anchor_col, s.anchor_row);
        }
    }

    const auto add_spark = [&](const SparkEmitter3D& se, int32_t tx, int32_t tz) {
        bool shrouded = false;
        if (!in_view(se.x, se.z) || !emitters_allowed(tx, tz, se.allow_shroud >= 0.5f, shrouded)) return;
        out.spark_emitters.push_back(se);
        ++out.counts.bomb_sparks;
        const float flk = 0.78f + 0.22f * std::sin(time_sec * 27.0f + se.seed * 61.0f);
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{se.x, se.z, 1.05f, (shrouded ? 0.30f : 0.48f) * flk, 1.75f, 0.82f, 0.20f},
            18.0f
        });
    };
    if (pre_sparks != nullptr) {
        for (const SparkEmitter3D& se : *pre_sparks) {
            add_spark(se, static_cast<int32_t>(std::floor(se.x)), static_cast<int32_t>(std::floor(se.z)));
        }
    } else {
        for (const SceneStructure& s : scene.structures) {
            if (s.kind != SceneStructureKind::Bomb) continue;
            const float wx = static_cast<float>(s.anchor_col) + 0.54f;
            const float wz = static_cast<float>(s.anchor_row) + 0.72f;
            const float seed = hash01(static_cast<uint32_t>(s.anchor_col * 31 + s.anchor_row * 73));
            const float allow_shroud = allied_owner(s.team_or_kind) ? 1.0f : 0.0f;
            add_spark(SparkEmitter3D{wx, 0.58f, wz, 0.095f, time_sec, seed, 1.45f, allow_shroud},
                      s.anchor_col, s.anchor_row);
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
            emit_getpow_cocoon(ant, wx, wz, quality, out);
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
            // Swimmer leaping/diving into the pond: crisp plunge splash right as swimmer breaks surface (`asdi` f9 ~560-620 ms)
            constexpr uint32_t kDiveSplashDelayMs = 560u;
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
        } else if (ant.state == ants::sim::UnitState::BuildingBridge ||
                   ant.state == ants::sim::UnitState::DemolishingBridge) {
            emit_swimmer_bridge_work(ant, wx, wz, world_fog_guard, out);
        } else if (ant.state == ants::sim::UnitState::PlacingFire) {
            const uint8_t dir = ant.facing & 7u;
            const int32_t tc = ant.tile_x + kFacingDx[dir];
            const int32_t tr = ant.tile_y + kFacingDz[dir];
            const float fx = static_cast<float>(tc) + 0.5f;
            const float fz = static_cast<float>(tr) + 0.5f;
            if (in_view(fx, fz) && tile_visible(world_fog_guard, fx, fz)) {
                emit_fire_preignition(ant, wx, wz, fx, fz, time_sec, tc, tr, out);
                ++out.counts.fire_preignitions;
            }
        } else if (ant.state == ants::sim::UnitState::DefusingBomb) {
            const uint8_t dir = ant.facing & 7u;
            const float bx = static_cast<float>(ant.tile_x + kFacingDx[dir]) + 0.52f;
            const float bz = static_cast<float>(ant.tile_y + kFacingDz[dir]) + 0.62f;
            if (in_view(bx, bz) && tile_visible(world_fog_guard, bx, bz)) {
                emit_bomb_defuse(ant, bx, bz, time_sec, out);
            }
        }
    }

    // 6b. Ctrl+1..4 emote cues over the ant's head (Issue #422)
    for (const SceneAnt& ant : scene.ants) {
        if (ant.emote_kind == 0 || ant.frozen) continue;
        const float wx = static_cast<float>(ant.draw_x) / 32.0f;
        const float wz = static_cast<float>(ant.draw_y) / 32.0f;
        if (!in_view(wx, wz) || !tile_visible(world_fog_guard, wx, wz)) continue;
        emit_emote_cue(ant, wx, wz, time_sec, out);
        ++out.counts.emotes;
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

void collect_cliff_impact_vfx(const std::vector<CliffImpactVfx>& impacts,
                              float min_tx, float max_tx,
                              float min_tz, float max_tz,
                              const ants::sim::WorldState* world_fog_guard,
                              VfxFrameData& out) {
    constexpr float kDurationSec = 0.72f;
    constexpr float kMargin = 3.5f;
    for (const CliffImpactVfx& imp : impacts) {
        if (imp.elapsed < 0.0f || imp.elapsed >= kDurationSec) continue;
        if (imp.x < min_tx - kMargin || imp.x > max_tx + kMargin ||
            imp.z < min_tz - kMargin || imp.z > max_tz + kMargin) {
            continue;
        }
        if (!tile_visible(world_fog_guard, imp.x, imp.z)) continue;

        const float u = clamp01(imp.elapsed / kDurationSec);
        // Issue #369: dust scales smoothly with the real drop (a ramp hop kicks a small puff, a sheer cliff a big burst)
        // and sits on the actual landing height so it never hides under elevated terrain.
        const float scale = std::clamp(0.55f + imp.drop_h * 0.20f, 0.62f, 1.48f);
        const uint32_t seed = (imp.ant_id * 73u + static_cast<uint32_t>(std::lround(imp.x * 29.0f))) ^
                              (static_cast<uint32_t>(std::lround(imp.z * 53.0f)) << 9u);

        // 1. Expanding earthy ground impact dust shockwave ring (crisp immediate slam punch at u = 0)
        const float ring_a = smooth01((u + 0.03f) / 0.10f) * std::pow(1.0f - smooth01((u - 0.24f) / 0.76f), 1.25f);
        if (ring_a > 0.02f) {
            out.alpha_discs.push_back(VfxGroundDisc3D{
                imp.x, imp.y + 0.024f, imp.z, lerpf(0.26f, 1.32f, std::pow(u, 0.56f)) * scale,
                u, u * 0.7f, lerpf(0.18f, 0.07f, u), hash01(seed + 3u),
                0.76f, 0.67f, 0.53f, ring_a * 0.84f,
                1.0f, 0.0f, 0.0f, 0.0f
            });
        }
        // 2. Crisp brief bright rim shockwave right at slam touchdown
        if (u < 0.46f) {
            const float ru = u / 0.46f;
            const float ra = smooth01((ru + 0.04f) / 0.14f) * (1.0f - smooth01((ru - 0.25f) / 0.75f));
            if (ra > 0.02f) {
                out.additive_discs.push_back(VfxGroundDisc3D{
                    imp.x, imp.y + 0.028f, imp.z, lerpf(0.24f, 1.18f, std::pow(ru, 0.52f)) * scale,
                    ru, -ru * 0.9f, lerpf(0.14f, 0.06f, ru), hash01(seed + 11u),
                    0.96f, 0.80f, 0.56f, ra * 0.48f,
                    1.0f, 0.0f, 0.0f, 0.0f
                });
            }
        }
        // 3. Radial billowing dirt dust cloud puffs fanning outward in 360 deg
        for (int i = 0; i < 14; ++i) {
            const uint32_t s = seed + 37u + static_cast<uint32_t>(i) * 17u;
            const float ang = (static_cast<float>(i) / 14.0f) * kTwoPi + (hash01(s) - 0.5f) * 0.34f;
            const float rad = lerpf(0.24f * scale, (0.95f + hash01(s + 1u) * 0.32f) * scale, std::pow(u, 0.60f));
            const float py = imp.y + 0.12f + (0.44f + hash01(s + 2u) * 0.24f) * std::sin(clamp01(u * 1.08f) * kPi * 0.78f);
            const float env = smooth01((u + 0.04f) / 0.16f) * std::pow(1.0f - smooth01((u - 0.34f) / 0.66f), 1.30f);
            if (env < 0.025f) continue;
            const float tone = lerpf(0.64f, 0.80f, hash01(s + 3u));
            out.alpha_billboards.push_back(VfxBillboard3D{
                imp.x + std::cos(ang) * rad, py, imp.z + std::sin(ang) * rad,
                (0.24f + hash01(s + 4u) * 0.18f) * lerpf(0.55f, 1.25f, u) * scale,
                u, 0.94f, (i % 2 == 0 ? 1.0f : -1.0f) * u * 1.9f + ang, hash01(s + 5u),
                tone, tone * 0.88f, tone * 0.72f, env * 0.74f,
                1.0f, 0.0f, 0.0f, 0.0f
            });
        }
        // 4. Ballistic dirt clod pebbles kicking up around impact crater
        const float dt = u * kDurationSec;
        for (int i = 0; i < 10; ++i) {
            const uint32_t s = seed + 211u + static_cast<uint32_t>(i) * 19u;
            const float ang = (static_cast<float>(i) / 10.0f) * kTwoPi + hash01(s) * 0.55f;
            const float spd_h = (1.15f + hash01(s + 1u) * 1.15f) * scale;
            const float spd_y = (1.85f + hash01(s + 2u) * 1.15f) * scale;
            const float rel_py = 0.08f + spd_y * dt - 5.4f * dt * dt;
            if (rel_py < 0.02f) continue;
            const float py = imp.y + rel_py;
            const float vy = spd_y - 10.8f * dt;
            const float spin = std::atan2(std::cos(ang) * spd_h, vy);
            out.alpha_billboards.push_back(VfxBillboard3D{
                imp.x + std::cos(ang) * spd_h * dt, py, imp.z + std::sin(ang) * spd_h * dt,
                (0.06f + 0.06f * hash01(s + 4u)) * (1.0f - 0.35f * u) * scale, u, 1.65f, spin, hash01(s + 3u),
                0.56f, 0.45f, 0.34f, (1.0f - u * 0.75f) * 0.90f,
                3.0f, 0.0f, 0.0f, 0.0f
            });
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
