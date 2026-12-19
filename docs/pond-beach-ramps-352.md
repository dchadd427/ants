# Pond Walkable Beach Shoreline (#352) & 3D Ramp Demo (`RAMPDEMO.LVL`)

## Summary

1. **1-Tile Outward Walkable Pond Beach (`#352`):**
   - Lowered `kHyperWaterY` from `-0.055f` to `-0.145f` so the hyperrealism pond surface sits smoothly below a natural 1-tile-wide sloping backyard beach instead of an abrupt cliff edge.
   - Rebuilt `kHyperHeightFs` in `shaders_3d_world.inc` to sample 3 radial rings across the final walkable land tile (`0.34`, `0.68`, `1.02` tiles inland) so walkable mud/dirt gently slopes down to `-0.136` right at the shoreline edge, crosses `kHyperWaterY` (`-0.145`) precisely at the lethal water-tile boundary (`wShore = 0.5`), and continues smoothly into the `-0.46` pond basin with zero vertical stair-step cliff.
   - Softened `wShore` corner sampling (`smoothstep(0.18, 0.82, sides)`) and widened the glistening wet-beach sheen (`beachDamp` / `slick`) across the walkable sloping shore so ants visually walk right down to the water's edge and only enter water when stepping onto a `TERRAIN_WATER` tile.
2. **Playable 3D Ramp & High-Ground Plateau Demo (`RAMPDEMO.LVL`, `--ramp-demo`):**
   - Added deterministic `Grid::generate_ramp_demo_elevation()` and `assets/maps/RAMPDEMO.LVL` featuring a `+1.90`-tile central high-ground plateau, boulder-rimmed impassable cliff walls, four wide slate-flagstone walkable ramps, and two `+1.32`-tile elevated corner bases with choke-point ramps.
   - Added stratified cliff shading (`u_hasSimElev`) in both `land_prog_` and the fast `hyper_land_prog_` path, raised `kElevMaxTiles` to `1.92f` with 1-pass smoothing for steep cliffs, and wired elevation generation into direct `--map` and Play Again paths in `application.cpp` as well as `application_match.cpp`.
