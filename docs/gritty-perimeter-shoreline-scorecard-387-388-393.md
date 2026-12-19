# Hyperrealism polish for the backyard and scorecard

## TL;DR

The playable rectangle now meets a low earthen ridge. Pond banks slope through damp mud into translucent shallows. Scorecard ants use the same weathered chitin and garden lighting as the match.

- **#387** The apron reuses its existing draw calls and triangle budget. Twenty triangles per section form a buried root. Mossy stones, gravel and windblown grass break up the silhouette. Side clamps keep tips outside the map. The apron stays out of picking, fog and the shadow atlas.
- **#388** The desktop heightmap uses a wide water average for the underwater slope and the tile contour for the waterline. Soil moisture follows height. Shallow absorption and submerged silt fade in gradually. The fallback renderer uses a wider five-ring bank. Movement and water ownership are unchanged.
- **#393** Both medallions and podium squads render live models. The direct-to-screen passes bind the garden environment and chitin maps, soften rim lighting and tone-map once. Perspective terrain uses the footprint mip and single parallax offset from #386. Orthographic gameplay keeps its existing texture filtering.

## Verification

The first apron exceeded the timing target. Selecting photo mips directly and restricting the second sample to the bank brought the entire apron to 0.135 ms on average, with a 0.137 ms peak over 85 warmed frames at the northwest corner of RAMPDEMO. This was a 1080p Ultra GPU query on an RTX 2070. The shoreline close-up also exposed a pale strip where mud ended too early. The final blend carries mud under the water until silt covers it.

All seven requested Release suites passed with the compact game pack. The static pan check needed both diagonal shadow padding and the static fixture from #386. The scorecard suite also renders a Hyperrealism victory frame. GCC and Clang conversion checks, GLSL chunk sizes and LF-normalized mutant checks passed.

The three 1080p proofs used the playtest models and 2K photo pack. With those larger models the smoke test failed its eyelid-angle check and the VFX test projected 541.9 MiB against a 512 MiB WebGL budget. Both assertions remain unchanged.
