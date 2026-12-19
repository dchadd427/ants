# Live 3D menu and scorecard backdrops (#386)

## TL;DR

Desktop Hyperrealism now puts the live menu match on rolling ground and the celebrating squads on a textured backyard knoll. Both use garden lighting, real shadows, AgX tone mapping and depth-aware blur. The existing models and photo pack supply the assets.

## Rendering

- The start demo generates elevation before bot warmup. Its camera sees the backyard perimeter through distance haze. The renderer reuses static shadows while animated casters keep updating. The shadow projection now covers simultaneous horizontal and vertical pans.
- Profiling exposed expensive texture filtering at grazing angles. The flyover selects photo mip levels from the pixel footprint, uses a single parallax offset and simplifies materials beyond the focal band. GPU timings drive FSR1 scaling of the menu scene only, leaving UI resolution and lower user-selected scales intact.
- The podium uses a level center for foot contact, sloping edges, soil and turf normal and roughness maps, instanced stones, sticks, grass and clover. It ignores elevation from the previous match. The non-HDR fallback remains available.

## Verification

The Release start menu, scorecard 3D, GL smoke and scene list suites passed. The smoke test exercises the HDR flyover, allied victory and defeat. The static pan fixture excludes animated food and ants so their moving shadows cannot invalidate its cache assertions.

At 1920 by 1080 on an RTX 2070 with Ultra quality, the uncapped menu averaged 64 FPS across six two-second samples (48–75 FPS). It did not sustain 60 FPS throughout. Captures used the playtest models and 2K garden photos, with start sky phase 0.03 at frame 135 and the allied scorecard at frame 42. Proofs stay outside version control.
