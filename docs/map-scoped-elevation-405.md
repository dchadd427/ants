# Map-Scoped Elevation & Flat Classic Maps (#405)

**TL;DR:** Classic and original 1998 maps (`ISLANDS.LVL`, `SMALL.LVL`, `TREASURE.LVL`, etc.) now stay strictly 100% flat (`!grid.has_elevation()`) regardless of launcher flags, while custom 3D elevation auto-activates strictly on dedicated custom elevation maps (`RAMPDEMO.LVL` and `GRANDCANYON.LVL`) and resets cleanly on map transitions.

## Root Cause
Legacy CLI flags (`--ramp-demo`, `--hills`, `--elevation`) set sticky session-wide flags (`config_.ramp_demo`, `config_.rolling_hills`) that ran `generate_ramp_demo_elevation()` or `generate_procedural_elevation()` on every match loaded during the session, carving an unintended cliff across classic maps such as `ISLANDS.LVL`.

## Fix
- `src/ants_sim/grid.cpp`: `Grid::init_from_level` resets `has_elevation_ = false`, `canyon_ = false`, and `platforms_ = {}` on every level load, auto-activates canyon cliffs + moving platforms strictly when `level.description == "Grand Canyon"` (`44x36`), and auto-activates `generate_ramp_demo_elevation()` strictly when `level.description == "3D Plateau & Ramps Demo"`.
- `src/ants_app/application_args.cpp`, `src/ants_app/application.cpp`, `src/ants_app/application_match.cpp`: `--ramp-demo`, `--ramps`, `--hills`, and `--elevation` are accepted as harmless legacy launcher flags without enabling global elevation across classic maps; match loading only invokes `generate_ramp_demo_elevation()` as a filename fallback when the loaded file itself is named `*rampdemo*`.
- `src/ants_app/render3d/terrain_3d.cpp`: Clears cached `decks_` whenever `!canyon_`.
- `tests/test_sim/test_slope_speed.cpp`: Added `SS9` verifying `ISLANDS.LVL` and `SMALL.LVL` remain 100% flat both initially and when transitioning back from `RAMPDEMO.LVL` and `GRANDCANYON.LVL`.
