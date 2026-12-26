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

// Ctrl+1..4 emote accents (Issue #422): zero additive bloom orbs, overhead halos, or ground light blobs so the 3D ant
// models and skeletal/procedural poses read 100% crisp and unwashed; Ctrl+3 adds only tight, realistically scaled physical
// class-trait accents where warranted (Fire Ant candle-sized fingertip flame, Bomber rucksack fuse pinprick sparks & faint
// smoke wisp, Swimmer translucent aqua snorkel droplets).
void emit_emote_cue(const SceneAnt& ant, float x, float z, float time_sec, VfxFrameData& out) {
    const uint8_t kind = ant.emote_kind;
    const float dur = static_cast<float>(ants::sim::emote_duration_ticks(static_cast<ants::sim::EmoteKind>(kind))) * 0.05f;
    if (dur <= 0.0f) return;
    const float age = static_cast<float>(ant.emote_elapsed_ticks) * 0.05f;
    const float env = std::min(smooth01(age / 0.18f), smooth01((dur - age) / 0.25f));
    if (env <= 0.01f || kind != 3u) return;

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
            // Small, tight, crisp candle-sized flame rising upward off Fire Ant's outstretched front-left fingertip (alpha-only: zero HDR bloom washout)
            float fx_w = 0.0f, fy_w = 0.0f, fz_w = 0.0f;
            to_world(0.296f, 0.352f, 0.152f, fx_w, fy_w, fz_w);
            const float flick = 0.90f + 0.10f * std::sin(time_sec * 19.0f + static_cast<float>(ant.id));
            out.alpha_billboards.push_back(VfxBillboard3D{
                fx_w, fy_w + 0.088f, fz_w, 0.076f * (0.45f + 0.55f * env) * flick,
                0.16f + 0.06f * std::sin(time_sec * 11.0f), 1.55f,
                std::sin(time_sec * 7.5f) * 0.08f, hash01(ant.id * 41u + 7u),
                1.00f, 0.68f, 0.14f, env * 0.94f,
                0.0f, 0.26f, 0.0f, 0.0f
            });
            for (int i = 0; i < 3; ++i) {
                const float cyc = std::fmod(time_sec * 2.3f + static_cast<float>(i) * 0.3333f, 1.0f);
                const float f_env = smooth01(cyc / 0.20f) * (1.0f - smooth01((cyc - 0.46f) / 0.54f)) * env;
                if (f_env <= 0.02f) continue;
                const float sway_x = std::sin(time_sec * 7.5f + cyc * 3.8f + static_cast<float>(i)) * 0.009f * cyc;
                const float sway_z = std::cos(time_sec * 6.8f + cyc * 3.4f + static_cast<float>(i)) * 0.007f * cyc;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    fx_w + sway_x, fy_w + 0.084f + cyc * 0.096f, fz_w + sway_z,
                    lerpf(0.082f, 0.056f, cyc) * (0.88f + 0.12f * flick),
                    cyc, 1.58f, std::sin(time_sec * 5.5f + static_cast<float>(i)) * 0.12f,
                    hash01(ant.id * 59u + static_cast<uint32_t>(i) * 13u),
                    1.00f, lerpf(0.66f, 0.26f, cyc), lerpf(0.12f, 0.02f, cyc), f_env * 0.92f,
                    0.0f, lerpf(0.22f, 0.05f, cyc), 0.0f, 0.0f
                });
            }
            break;
        }
        case ants::sim::AntType::Bomber: {
            // 2-3 tiny pinprick orange sparks & faint wisp of grey smoke right at the rucksack center bomb fuse tip (zero chest orb)
            float bx_w = 0.0f, by_w = 0.0f, bz_w = 0.0f;
            to_world(-0.005f, 0.674f, -0.324f, bx_w, by_w, bz_w);
            for (int i = 0; i < 3; ++i) {
                const float cyc = std::fmod(time_sec * 3.8f + static_cast<float>(i) * 0.3333f, 1.0f);
                const float s_env = smooth01(cyc / 0.12f) * (1.0f - cyc) * env;
                if (s_env <= 0.02f) continue;
                const float ang = static_cast<float>(i) * 2.094f + time_sec * 3.6f;
                const float rad = 0.012f + cyc * 0.064f;
                const float py = by_w + 0.010f + 0.072f * cyc - 0.088f * cyc * cyc;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    bx_w + std::cos(ang) * rad, py, bz_w + std::sin(ang) * rad,
                    0.042f * (1.0f - 0.28f * cyc), cyc, 1.75f, ang,
                    hash01(ant.id * 67u + static_cast<uint32_t>(i)),
                    1.00f, lerpf(0.52f, 0.24f, cyc), 0.03f, s_env * 0.94f,
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            }
            for (int i = 0; i < 2; ++i) {
                const float cyc = std::fmod(time_sec * 1.45f + static_cast<float>(i) * 0.50f, 1.0f);
                const float p_env = smooth01(cyc / 0.22f) * (1.0f - smooth01((cyc - 0.44f) / 0.56f)) * env;
                if (p_env <= 0.02f) continue;
                const float ang = static_cast<float>(i) * 3.14f + time_sec * 1.2f;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    bx_w + std::cos(ang) * (0.014f + cyc * 0.052f),
                    by_w + 0.036f + cyc * 0.175f,
                    bz_w + std::sin(ang) * (0.014f + cyc * 0.052f),
                    lerpf(0.056f, 0.110f, cyc), cyc, 0.98f, cyc * 1.3f,
                    hash01(ant.id * 73u + static_cast<uint32_t>(i)),
                    0.26f, 0.26f, 0.28f, p_env * 0.42f,
                    1.0f, 0.0f, 0.0f, 0.0f
                });
            }
            break;
        }
        case ants::sim::AntType::Swimmer: {
            // Small translucent aqua water droplets / subtle bubble beads arching out of Swimmer's orange snorkel tip
            float mx = 0.292f, my = 0.935f, mz = 0.195f;
            if (ep.clip_u <= 0.16f) {
                const float u = clamp01(ep.clip_u / 0.16f);
                mx = lerpf(0.292f, 0.405f, u);
                my = lerpf(0.935f, 0.848f, u);
                mz = lerpf(0.195f, 0.130f, u);
            } else {
                const float u = clamp01((ep.clip_u - 0.16f) / 0.18f);
                mx = lerpf(0.405f, 0.210f, u);
                my = lerpf(0.848f, 0.985f, u);
                mz = lerpf(0.130f, 0.210f, u);
            }
            const uint8_t fdir = ant.facing & 7u;
            const float hp = (!submerged && fdir == 4u) ? 0.244346f
                : ((!submerged && (fdir == 3u || fdir == 5u)) ? 0.200713f : 0.0f);
            if (hp > 0.0f) {
                const float ch = std::cos(hp), sh = std::sin(hp);
                const float dy = my - 0.513f, dz = mz - 0.017f;
                my = 0.513f + dy * ch + dz * sh;
                mz = 0.017f - dy * sh + dz * ch;
            }
            float sx_w = 0.0f, sy_w = 0.0f, sz_w = 0.0f;
            to_world(mx, my, mz, sx_w, sy_w, sz_w);
            const float cs = std::cos(yaw), sn = std::sin(yaw);
            for (int i = 0; i < 5; ++i) {
                const float cyc = std::fmod(time_sec * 2.1f + static_cast<float>(i) * 0.20f, 1.0f);
                const float b_env = smooth01(cyc / 0.16f) * (1.0f - smooth01((cyc - 0.48f) / 0.52f)) * env;
                if (b_env <= 0.02f) continue;
                const float lat = 0.018f + cyc * 0.19f;
                const float fwd = (static_cast<float>(i % 3) - 1.0f) * 0.038f * cyc;
                const float bx = sx_w + (lat * cs + fwd * sn);
                const float bz = sz_w + (-lat * sn + fwd * cs);
                const float by = sy_w + 0.024f + 0.24f * cyc - 0.22f * cyc * cyc;
                out.alpha_billboards.push_back(VfxBillboard3D{
                    bx, by, bz, lerpf(0.038f, 0.054f, cyc),
                    cyc, 1.08f, cyc * 1.6f, hash01(ant.id * 127u + static_cast<uint32_t>(i)),
                    0.18f, 0.76f, 0.96f, b_env * 0.60f,
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            }
            break;
        }
        case ants::sim::AntType::Combat:
        case ants::sim::AntType::Thief:
        case ants::sim::AntType::Worker:
        default:
            // Pure expressive 3D body animation with zero glowing orbs or light spots
            break;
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

#include "vfx_3d_getpow.inc"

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
