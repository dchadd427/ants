# Fire Ant light and walkable shorelines

## #345

The glTF loader flags solar core and veil primitives and the procedural Fire Ant beam across LODs. The procedural model shares opaque materials with the body, so the override applies per primitive. Smoke, embers and sparkles retain their existing shading.

The blended pass uses the longest local position extent as the beam axis. Both faces contribute straight alpha weighted by vertex opacity, a smooth fade over the last 6.5% at each end and the absolute view-normal cosine raised to 2.4. The core and ends shift from amber toward warm white. The shared PBR clock animates streaks and glints even with desktop hyperrealism disabled. This approximates volume scattering on the existing mesh.

## #352

The simulation water flag drives both the stitched mask and the CPU pond bank. The atlas still supplies land materials. The displaced grid starts descending on land, places mixed corner vertices at −0.064 against the −0.055 water plane and drops to the bed at the first interior sample. The water and bed use the same optical depth. Classic and baked terrain cut land at half coverage, with the water fade completed just before that threshold. Shore debris stays inside walkable tiles.

## Verification

MSVC C++20 syntax checks passed for all three changed translation units. A temporary compiler harness linked eight programs each with OpenGL GLSL 330 and ANGLE GLSL ES 300, including PBR, mask, terrain and platform-specific bake or height passes. ANGLE initially rejected an unused vertex array sampler without a precision qualifier. Removing the declaration fixed the link checks. All 113 raw GLSL chunks in edited files are under 4,000 bytes.

No configured CMake build was available. GCC, Clang, browser gameplay and visual playtesting remain unverified. In playtests, inspect StartFire from above and at an oblique angle across LODs. Check a push across a straight shore, a corner and a one-tile channel with the grid visible. Compare the wet lip with the last walkable tile and the first drowning tile.
