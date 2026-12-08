#pragma once

// Pure-CPU 3D world beacon emitter for Interactive Tutorial Mode.
// Appends instanced ground rings, luminous vertical pillars, target reticles,
// and dynamic terrain point-lights directly into VfxFrameData (zero new shaders,
// zero extra draw calls, strictly zero 1998 sprites).

#include "ants_app/render3d/vfx_3d.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace ants::app::render3d {

enum class TutorialBeaconStyle : uint8_t {
    PrimaryGold = 0,      // Main objective waypoint / target tile / power-up / action pad
    ChainCyan = 1,        // Sequential walk-over chain step or secondary staging tile
    AlertCrimson = 2,     // Enemy target, unreachable island, enemy bomb, or hazard to clear
    CompleteEmerald = 3   // Celebration / completed objective / sandbox waypoint
};

struct TutorialBeacon3D {
    float tile_x{0.0f};   // World X in tile units (e.g. tx + 0.5f)
    float tile_y{0.0f};   // World Z in tile units (e.g. ty + 0.5f)
    float radius{0.66f};  // Ground ring radius in tile units
    TutorialBeaconStyle style{TutorialBeaconStyle::PrimaryGold};
    bool pillar{true};    // Emit vertical glowing energy pillar & crown sparkle
    uint8_t step_number{0};  // Optional 1..9 sequence badge drawn by TutorialOverlay3D
    std::string label;    // Optional short screen-space callout pill
};

/// Appends 3D ground rings, optional vertical light pillars, and dynamic terrain glow
/// for every active tutorial beacon directly into `out` (always `fog_exempt = 1.0f`).
void collect_tutorial_beacons_vfx(const std::vector<TutorialBeacon3D>& beacons,
                                  float time_sec,
                                  VfxFrameData& out);

}  // namespace ants::app::render3d
