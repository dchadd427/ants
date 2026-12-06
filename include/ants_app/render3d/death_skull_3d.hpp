#pragma once

// 100% original procedural 3D PBR Skull & Crossbones asset for Stage 2 of land-death
// animations (zero legacy 1998 sprites or ants.chd data).
//
// Builds a multi-material, 8-node articulated rigid-mesh BakedGltfCpu with:
//   - 3 neutral PBR materials (team_slot = 0 everywhere; never team-tinted):
//       mat 0: warm ivory bone (cranium, brow, cheekbones, maxilla, teeth, shards)
//       mat 1: deep matte charcoal-black cavities (eye sockets, nasal cavity, mouth grooves)
//       mat 2: warm shaded ivory (crossed femurs behind/below skull + shaded jaw underside)
//   - 8 articulated rigid nodes:
//       0: cranium + upper face/teeth    1: articulated mandible / lower jaw
//       2: crossed femur A (/)           3: crossed femur B (\)
//       4..7: four bone shards tucked at center at rest and scattered on disintegration
//   - 4 GPU pose clips at 30 fps (`death1`, `death2`, `death3`, `death4`) covering Stage 2
//     normalized skull progress s in [0, 1] (elastic pop-in -> bold camera-facing hold ->
//     four distinct disintegration/vanish endings).

#include "ants_app/render3d/gltf_asset.hpp"

#include <cstdint>

namespace ants::app::render3d {

inline constexpr uint32_t kDeathSkullNodeCount = 8u;
inline constexpr uint32_t kDeathSkullMaterialCount = 3u;
inline constexpr uint32_t kDeathSkullClipCount = 4u;
inline constexpr float kDeathSkullMinSafeScale = 0.005f;

/// Builds the complete procedural 3D PBR Skull & Crossbones mesh and its 4 baked GPU pose clips.
BakedGltfCpu build_death_skull_cpu();

}  // namespace ants::app::render3d
