# Fire Ant 3D VFX: taller flames + exact sunbeam alignment (#362)

**TL;DR:** FireWall / starter flames are ~1.42x taller (same footprint), and the Fire Ant magnifying-glass
beam is now a real world-space cone that lands dead-center on the target tile on all 8 facings and on ramps/plateaus.

## Taller flames
- `items_3d.cpp`: FireWall emitter `fhspan` x `1.42f` (width/footprint unchanged).
- `shaders_3d_vfx.inc` (hyperrealism): `hSpan` trim `0.84 -> 0.90`, `ySzMul` `0.82 -> 0.94` (taller, fuller, lively; smoke untouched).
- `vfx_3d_collect.cpp`: pre-ignition starter flame `hs` max `0.66 -> 0.94`; fallback (no pre-collected emitters) FireWall `h_span` `0.88 -> 1.25`.

## Sunbeam alignment
- The baked `fire_sunbeam` node and `solar veil` / `solar core` primitives are no longer baked into the Fire Ant draw batches
  (`gltf_asset.cpp`). Sparks, eyes, body and other primitives are unaffected.
- `emit_fire_preignition` (`UnitState::PlacingFire`) emits two `VfxLightningBeam3D` layers (warm golden veil + white-gold core),
  tapered from the raised lens (0.30 ahead of the ant along its facing, 0.64 high) to the target tile center
  `(tc + 0.5, ground + 0.03, tr + 0.5)`. They are NOT counted in `counts.lightning_beams` (storm-only stat).
- `fog_exempt = 2` marks a beam as ground-relative; `strike_x/z` carry the ant XZ. `renderer_3d.cpp` adds terrain height
  (`sample_hyper_height`) at the ant for the lens end and at the tile center for the ground end, so the beam stays attached on elevation.
- The hotspot disc and starter flame moved from `(tc + 0.4844, tr + 0.8019)` to `(tc + 0.5, tr + 0.5)`.
  `VfxFrameData::ground_fire_begin` marks collector-synthesized emitters (ground-relative Y); the renderer elevates only those, so
  starter flames never bury on plateaus (item-collected emitters already carry world Y).

## Tests
`test_vfx_3d` asserts beam endpoints (tile center, lens ahead of the ant, `fog_exempt`), `lightning_beams == 0` stat, and starter-flame centering.
