#pragma once

// 100% original procedural 3D PBR body-matched Ant Skeleton assets (Standard + Combat)
// for Stage 2 of land-death animations (zero legacy 1998 sprites or ants.chd data).
//
// Builds a multi-material, 10-node articulated rigid-mesh BakedGltfCpu in upright ant
// local space (+Y up, +Z front face, +X ant's left) matching base_ant.py / ant_combat.py:
//   - 3 neutral PBR materials (team_slot = 0 everywhere; never team-tinted):
//       mat 0: sculpted warm ivory bone (cranium, ribs, limbs, teeth, antennae bulbs)
//       mat 1: deep matte charcoal (eye sockets, nasal cavity, teeth grooves, rib/gaster cores)
//       mat 2: warm shaded aged ivory (vertebrae spine, antennae stalks, joint knuckles/collars)
//   - 10 articulated rigid nodes:
//       0: ant skull + bony antennae      1: hinged bony mandible / lower jaw
//       2: thorax spine + 4 rib pairs     3: gaster tail spine + 4 rib rings
//       4..5: bony arms (L/R)             6..7: bony mid legs (L/R)
//       8..9: bony rear legs (L/R)
//   - 4 GPU pose clips at 30 fps (`death1`, `death2`, `death3`, `death4`) matching the exact
//     resting root poses of Death1..Death4 from gameplay_clips.py (with sky-facing +Y heads
//     on back-lying deaths, never upside down) followed by smooth ground absorption straight
//     into the earth (`sink_y = 0 -> <= -0.62`).

#include "ants_app/render3d/gltf_asset.hpp"

#include <cstdint>

namespace ants::app::render3d {

inline constexpr uint32_t kAntSkeletonNodeCount = 10u;
inline constexpr uint32_t kAntSkeletonMaterialCount = 3u;
inline constexpr uint32_t kAntSkeletonClipCount = 4u;
inline constexpr float kAntSkeletonMinSafeScale = 0.005f;

/// Builds the procedural 3D PBR Ant Skeleton (Standard when is_combat=false, broader
/// armored-gorilla silhouette when is_combat=true) and its 4 ground-absorption GPU clips.
BakedGltfCpu build_ant_skeleton_cpu(bool is_combat);

}  // namespace ants::app::render3d
