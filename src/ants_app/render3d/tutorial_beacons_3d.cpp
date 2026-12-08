#include "ants_app/render3d/tutorial_beacons_3d.hpp"

#include <algorithm>
#include <cmath>

namespace ants::app::render3d {

namespace {

constexpr float kTwoPi = 6.28318530718f;

struct BeaconPalette {
    float ring[3];
    float core[3];
    float glow[3];
};

BeaconPalette palette_for(TutorialBeaconStyle style) noexcept {
    switch (style) {
        case TutorialBeaconStyle::PrimaryGold:
            return BeaconPalette{
                {1.00f, 0.80f, 0.24f},
                {1.00f, 0.92f, 0.54f},
                {2.10f, 1.56f, 0.42f}
            };
        case TutorialBeaconStyle::ChainCyan:
            return BeaconPalette{
                {0.20f, 0.90f, 1.00f},
                {0.62f, 0.96f, 1.00f},
                {0.58f, 1.82f, 2.10f}
            };
        case TutorialBeaconStyle::AlertCrimson:
            return BeaconPalette{
                {1.00f, 0.28f, 0.24f},
                {1.00f, 0.58f, 0.46f},
                {2.15f, 0.52f, 0.36f}
            };
        case TutorialBeaconStyle::CompleteEmerald:
            return BeaconPalette{
                {0.18f, 0.94f, 0.52f},
                {0.58f, 1.00f, 0.74f},
                {0.48f, 2.04f, 1.10f}
            };
    }
    return BeaconPalette{{1.00f, 0.80f, 0.24f}, {1.00f, 0.92f, 0.54f}, {2.10f, 1.56f, 0.42f}};
}

}  // namespace

void collect_tutorial_beacons_vfx(const std::vector<TutorialBeacon3D>& beacons,
                                  float time_sec,
                                  VfxFrameData& out) {
    if (beacons.empty()) return;

    const float t = std::max(0.0f, time_sec);
    for (size_t i = 0; i < beacons.size(); ++i) {
        const TutorialBeacon3D& b = beacons[i];
        const BeaconPalette pal = palette_for(b.style);
        const float seed = std::fmod(0.17f * static_cast<float>(i + 1u) + 0.031f * b.tile_x + 0.053f * b.tile_y, 1.0f);
        const float phase = t + seed * 3.14159f;
        const float pulse = 0.5f + 0.5f * std::sin(phase * 3.4f);
        const float wave = std::fmod(t * 0.78f + seed, 1.0f);
        const float wave_alpha = (1.0f - wave) * (1.0f - wave);
        const float rad = std::clamp(b.radius, 0.38f, 2.40f);
        const float x = b.tile_x;
        const float z = b.tile_y;

        // 1. Rotating 4-arc rune halo on ground plane (depth-tested additive + subtle always-visible overlay).
        out.additive_discs.push_back(VfxGroundDisc3D{
            x, 0.032f, z, rad * (0.94f + 0.08f * pulse),
            0.35f, t * 1.35f + seed * kTwoPi, 0.13f, seed,
            pal.ring[0], pal.ring[1], pal.ring[2], 0.62f + 0.18f * pulse,
            3.0f, 0.0f, 0.0f, 1.0f
        });
        out.overlay_discs.push_back(VfxGroundDisc3D{
            x, 0.038f, z, rad * (0.90f + 0.06f * pulse),
            0.35f, -t * 0.85f + seed * kTwoPi, 0.10f, seed,
            pal.core[0], pal.core[1], pal.core[2], 0.28f + 0.10f * pulse,
            3.0f, 0.0f, 0.0f, 1.0f
        });

        // 2. Soft ground floor glow + expanding periodic radar ripple ring.
        out.additive_discs.push_back(VfxGroundDisc3D{
            x, 0.024f, z, rad * (0.78f + 0.12f * pulse),
            0.5f, 0.0f, 0.14f, seed,
            pal.core[0], pal.core[1], pal.core[2], 0.24f + 0.10f * pulse,
            5.0f, 0.0f, 0.0f, 1.0f
        });
        out.additive_discs.push_back(VfxGroundDisc3D{
            x, 0.028f, z, rad * (0.55f + 0.92f * wave),
            wave, t * 0.6f, 0.10f, seed,
            pal.ring[0], pal.ring[1], pal.ring[2], wave_alpha * 0.44f,
            5.0f, 1.0f, 0.0f, 1.0f
        });

        // 3. AlertCrimson adds a crisp xmarks reticle on ground for enemy targets & unreachable island tiles.
        if (b.style == TutorialBeaconStyle::AlertCrimson) {
            out.overlay_discs.push_back(VfxGroundDisc3D{
                x, 0.042f, z, rad * 0.62f,
                0.22f + 0.10f * pulse, 0.0f, 0.12f, seed,
                pal.ring[0], pal.ring[1], pal.ring[2], 0.56f + 0.16f * pulse,
                2.0f, 0.0f, 0.0f, 1.0f
            });
        }

        // 4. Optional vertical glowing beacon energy pillar + floating crown sparkle.
        if (b.pillar) {
            const float pillar_age = std::fmod(t * 0.55f + seed, 1.0f);
            out.additive_billboards.push_back(VfxBillboard3D{
                x, 0.86f + 0.08f * pulse, z, std::clamp(rad * 0.52f, 0.30f, 0.56f),
                pillar_age, 2.35f, 0.0f, seed,
                pal.ring[0], pal.ring[1], pal.ring[2], 0.36f + 0.12f * pulse,
                4.0f, 0.55f, 0.0f, 1.0f
            });
            out.additive_billboards.push_back(VfxBillboard3D{
                x, 1.48f + 0.14f * std::sin(phase * 2.6f), z, 0.24f + 0.06f * pulse,
                0.5f, 1.0f, t * 1.8f, seed,
                pal.core[0], pal.core[1], pal.core[2], 0.68f + 0.18f * pulse,
                2.0f, 6.0f, 0.52f, 1.0f
            });
        }

        // 5. Dynamic PBR terrain point-light so the 3D ground visibly illuminates under the beacon.
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{x, z, std::max(1.55f, rad * 2.35f), 0.72f + 0.18f * pulse,
                        pal.glow[0], pal.glow[1], pal.glow[2]},
            b.pillar ? 82.0f : 62.0f
        });
    }
}

}  // namespace ants::app::render3d
