#pragma once

// Procedural body motion and skeletal clip accents of the Ctrl+1 .. Ctrl+4 emotes (Issue #422), shared by the 3D unit renderer,
// the 3D VFX collector, and tests. Pure functions of (kind, class, time): no GL, no state, deterministic. Every term is multiplied
// by an envelope that is 0 at both ends, so an emote starts and finishes with the ant exactly in its idle pose.
//
//   yaw / pitch / roll  radians added to the ant's heading and body tilt (pitch < 0 leans the head back, > 0 tips it forward)
//   hop                 vertical lift in units of one ant body length of the standard 1.4 ant scale (multiply by scale)
//   scale_mul           uniform squash-and-stretch factor (1 = none)
//   clip_key / clip_u   optional skeletal clip sample (u = 0 is the exact rest pose on every authored clip, so 0 -> u -> 0 never pops)

#include "ants_sim/ant_unit.hpp"
#include "ants_sim/emote.hpp"

#include <algorithm>
#include <cmath>

namespace ants::app::render3d {

struct EmotePose {
    float yaw{0.0f};
    float pitch{0.0f};
    float roll{0.0f};
    float hop{0.0f};
    float scale_mul{1.0f};
    const char* clip_key{nullptr};
    float clip_u{0.0f};
};

inline float emote_smooth01(float x) noexcept {
    const float c = std::clamp(x, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

/// Pose at `t` seconds after the emote started. Outside [0, duration] the pose is neutral.
inline EmotePose eval_emote_pose(ants::sim::EmoteKind kind, ants::sim::AntType type, float t) noexcept {
    EmotePose p;
    const float dur = static_cast<float>(ants::sim::emote_duration_ticks(kind)) * 0.05f;
    if (kind == ants::sim::EmoteKind::None || dur <= 0.0f || t <= 0.0f || t >= dur) return p;
    constexpr float kTau = 6.2831853f;
    const float env = std::min(emote_smooth01(t / 0.14f), emote_smooth01((dur - t) / 0.18f));
    switch (kind) {
        case ants::sim::EmoteKind::Wave: {
            // Rear up on the back legs with raised waving arms, head tilting side to side and a small bounce on each wave
            const float w = std::sin(kTau * 2.4f * t);
            p.pitch = (-0.32f + 0.05f * std::sin(kTau * 1.2f * t)) * env;
            p.roll = 0.17f * w * env;
            p.yaw = 0.10f * std::sin(kTau * 1.2f * t) * env;
            p.hop = 0.05f * std::fabs(w) * env;
            p.clip_key = "cantgo";
            p.clip_u = env * (0.16f + 0.14f * (0.5f + 0.5f * w));
            break;
        }
        case ants::sim::EmoteKind::Cheer: {
            // Two big celebratory jumps with a crouch before and a stretch in the air
            const float f = std::fmod(t / dur * 2.0f, 1.0f);
            const float h = 4.0f * f * (1.0f - f);
            p.hop = 0.62f * h;
            p.pitch = -0.38f * std::sin(3.14159265f * f) * env;
            p.yaw = ((t / dur < 0.5f) ? 0.45f : -0.45f) * std::sin(3.14159265f * f) * env;
            p.scale_mul = 1.0f + 0.06f * h - 0.05f * std::pow(1.0f - h, 8.0f) * env;
            p.clip_key = "cantgo";
            p.clip_u = env * (0.28f * h);
            break;
        }
        case ants::sim::EmoteKind::Taunt: {
            switch (type) {
                case ants::sim::AntType::Combat: {
                    // Hulking double-bicep / chest-beat flex: arms pump wide & curled while chest puffs out
                    const float beat = std::fabs(std::sin(kTau * 1.5f * t));
                    p.pitch = (-0.34f + 0.07f * beat) * env;
                    p.roll = 0.19f * std::sin(kTau * 1.5f * t) * env;
                    p.hop = 0.06f * beat * env;
                    p.scale_mul = 1.0f + 0.055f * beat * env;
                    p.clip_key = "cantgo";
                    p.clip_u = env * (0.20f + 0.22f * beat);
                    break;
                }
                case ants::sim::AntType::Bomber: {
                    // Showy spark-fuse mini-bomb swagger: draws cup-bomb from rucksack into both hands & glances left/right
                    const float sw = 0.5f - 0.5f * std::cos(kTau * 0.85f * t);
                    p.yaw = 0.28f * std::sin(kTau * 0.85f * t) * env;
                    p.roll = 0.13f * std::sin(kTau * 1.7f * t + 1.0f) * env;
                    p.hop = 0.08f * std::pow(std::sin(kTau * 0.85f * t), 2.0f) * env;
                    p.pitch = -0.11f * env;
                    p.clip_key = "plantbomb";
                    p.clip_u = env * (0.28f + 0.20f * sw);
                    break;
                }
                case ants::sim::AntType::Fire: {
                    // Cool pyromancer pose: holds bare hand/finger out steady in front with a flickering flame dancing off his fingertip
                    p.yaw = 0.10f * std::sin(kTau * 0.65f * t) * env;
                    p.pitch = (-0.14f + 0.03f * std::sin(kTau * 1.5f * t)) * env;
                    p.roll = -0.05f * env;
                    p.hop = 0.02f * std::fabs(std::sin(kTau * 1.3f * t)) * env;
                    p.scale_mul = 1.0f + 0.025f * env;
                    p.clip_key = "cantgo";
                    p.clip_u = env * (0.38f + 0.03f * std::sin(kTau * 1.3f * t));
                    break;
                }
                case ants::sim::AntType::Thief: {
                    // Sneaky come-at-me beckon with mischievous gold-crumb toss
                    p.pitch = (0.18f + 0.15f * std::sin(kTau * 2.0f * t)) * env;
                    p.yaw = 0.28f * std::sin(kTau * 1.0f * t) * env;
                    p.roll = 0.09f * std::sin(kTau * 2.0f * t + 1.5f) * env;
                    p.hop = 0.04f * std::fabs(std::sin(kTau * 2.0f * t)) * env;
                    p.clip_key = "cantgo";
                    p.clip_u = env * (0.20f + 0.22f * (0.5f + 0.5f * std::sin(kTau * 1.5f * t)));
                    break;
                }
                case ants::sim::AntType::Swimmer: {
                    // Flipper tap & playful snorkel nod blowing a jet of water bubbles & mist
                    const float s = std::sin(kTau * 1.5f * t);
                    p.hop = 0.13f * std::fabs(s) * env;
                    p.pitch = (-0.10f + 0.22f * s) * env;
                    p.roll = 0.10f * std::sin(kTau * 0.75f * t) * env;
                    p.clip_key = "cantgo";
                    p.clip_u = env * (0.16f + 0.18f * std::fabs(s));
                    break;
                }
                case ants::sim::AntType::Worker:
                default: {
                    // Plucky mandible/antenna salute + energetic sparkle hop
                    const float b = std::fabs(std::sin(kTau * 2.0f * t));
                    p.pitch = (-0.36f + 0.07f * std::sin(kTau * 3.0f * t)) * env;
                    p.roll = 0.11f * std::sin(kTau * 2.0f * t) * env;
                    p.hop = 0.18f * b * env;
                    p.scale_mul = 1.0f + 0.04f * b * env;
                    p.clip_key = "cantgo";
                    p.clip_u = env * (0.18f + 0.22f * (0.5f + 0.5f * std::sin(kTau * 2.0f * t)));
                    break;
                }
            }
            break;
        }
        case ants::sim::EmoteKind::Dance: {
            // Side-to-side boogie with a head bob, then one full spin that ends exactly where it began
            const float spin = kTau * emote_smooth01((t - 2.0f) / 0.85f);
            p.roll = 0.28f * std::sin(kTau * 2.0f * t) * env;
            p.yaw = 0.60f * std::sin(kTau * 1.0f * t) * env * (t < 2.0f ? 1.0f : 1.0f - emote_smooth01((t - 2.0f) / 0.3f)) + spin;
            p.pitch = 0.13f * std::sin(kTau * 4.0f * t) * env;
            p.hop = 0.08f * std::fabs(std::sin(kTau * 2.0f * t)) * env;
            p.clip_key = "cantgo";
            p.clip_u = env * (0.18f + 0.18f * (0.5f + 0.5f * std::sin(kTau * 2.0f * t)));
            break;
        }
        case ants::sim::EmoteKind::None:
            break;
    }
    return p;
}

}  // namespace ants::app::render3d
