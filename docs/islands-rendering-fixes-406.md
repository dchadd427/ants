# ISLANDS.LVL rendering fixes (issue #406)

**TL;DR** Three 3D rendering bugs seen on `ISLANDS.LVL` are fixed at their root cause:
power-ups no longer draw on top of tall props, foods no longer turn solid white once a session has loaded many
maps, and the Swimmer ant is clearly visible in the pond instead of only its snorkel and splash.

## 1. Power-ups drawn above tall props / foliage

**Symptom.** In the top-left corner of `ISLANDS.LVL` a power-up drew on top of tall scenery that stands in front of
it (pins, rocks, grass tufts) instead of being hidden by it.

**Root cause.** Pass 6a of `Renderer3D` draws ground props; pass 6b then punches a far-plane (`GL_ALWAYS`,
`depth_range(1,1)`) depth hole through *everything* already in the depth buffer wherever a power-up is drawn, so
power-ups sit cleanly on top of flat bolts. Only `flower*`, `dflower*` and `clover*` were tagged as overhead
(`is_canopy_`, drawn later in pass 6d with ordinary `GL_LESS` depth). Every other tall prop (all grass tufts,
mushrooms, big rocks, pins, toys, tall food) stayed in 6a and was erased by the hole.

**Fix.** `ItemsRenderer3D::is_overhead_prop(const ItemMetric&)` now classifies overhead props:

- every `flower*`, `dflower*`, `clover*`, `grass*` (all sizes) and `mush*` item;
- any other item at least `kOverheadMinHeight` (0.60 tiles) tall (`size.y * scale`).

Excluded on purpose: anthills and power-ups (own passes), bolts, screws, bridges, puddles and spills (flat ground
decals or hardware that power-ups intentionally sit on). Overhead props are drawn in 6d after the power-ups and
ants with normal depth testing, so they occlude whatever stands behind or beneath them, and the 6b hole only
ever covers low props.

## 2. Solid-white foods (textures falling back to layer 0)

**Symptom.** Food props on the left and right islands (skittles `fdskit*`, twinkies `fdtwink*`) rendered solid
white.

**Root cause.** `TextureLibrary3D` keeps three `GL_TEXTURE_2D_ARRAY` textures (base, normal, metallic-roughness) with a
*fixed* capacity (`textures_pack entries + 192`, 240 with the shipped pack). `create_png_layer` returned the
solid-white fallback layer 0 as soon as the array was full. Layers are never released, so one play session that
loads a few maps (each adds its own props) exhausted the arrays and every prop loaded afterwards lost its textures.
Measured: after TREASURE, TINY, SMALL, MEDIUM, GAUNTLET and ISLANDS the base array needs about 290 layers.

All food GLBs themselves are fine (8-bit RGB PNGs that decode correctly).

**Fix.** The arrays now grow on demand. When a texture needs a layer and the array is full,
`TextureLibrary3D::grow_array` allocates a larger array (+50 %, at least +64 layers, capped at the driver's
`GL_MAX_ARRAY_TEXTURE_LAYERS`, at most 2048), refills it from the stored source PNGs (layer indices do not
change, so existing materials keep working) and deletes the old one. `overflow_count()` counts any texture that
still could not get a layer (0 in every healthy run), `grow_count()` and `layers_used()` / `layer_capacity()` are
exposed for diagnostics and tests.

## 3. Swimmer invisible under water

**Symptom.** A swimming Swimmer showed only its snorkel and splash.

**Root cause.** The swim poses sank the body a full ant-height under the surface
(`kSwimmerSwimDepthFrac = -0.98`, hover `-0.92`), onto the pond bed, and the underwater shading then mixed up to
76 % of a dark deep blue into whatever was below the surface (hyperrealism path: `exp(-vec3(1.3, 0.4, 0) * depth)`),
while the water surface added up to 26 % opaque base alpha on top.

**Fix.**

- Swimmers ride just under the surface: swim and water-work `-0.40`, idle hover `-0.38`, idle head-peek `-0.16`,
  exit-water start `-0.30` (fractions of the scaled ant height). Body, oxygen tank, snorkel and flippers stay
  readable; the head and snorkel still break the surface.
- Underwater shading in `shaders_3d_pbr.inc` keeps a light aqua cast (max deep-blue mix 42 % instead of 76 %, and a
  gentler chromatic falloff `vec3(0.85, 0.30, 0)` in the hyperrealism path).
- Pond surface base alpha `mix(0.10, 0.20, ...)` (was `0.11 .. 0.26`) in `shaders_3d_world.inc`; reflection and
  specular terms are unchanged.

## Tests

`tests/test_app/test_islands_render_406.cpp` (suite 3.61 of `run_tests.sh`):

- *overhead occluder classification* (no GL needed): grass, flowers, clovers, mushrooms and tall props are overhead;
  low ground props, bolts, screws, bridges and decals are not;
- *texture arrays grow*: capacity growth math always makes progress and ends at the layer limit;
- *ISLANDS.LVL* (needs the 3D model packs, skipped under the dummy video driver): renders the map after five other
  maps, asserts `overflow_count() == 0`, that overhead groups exist and no power-up group is overhead, and that a
  Swimmer placed in the pond changes a solid patch of pixels compared to the empty pond.

`tests/test_app/test_gl3d_smoke.cpp`: the existing Swimmer pose assertions follow the new depths.

The ISLANDS.LVL case also writes the screenshots used for review when run with
`test_islands_render_406 --require-gl --dump-screenshots <dir>` (never committed).
