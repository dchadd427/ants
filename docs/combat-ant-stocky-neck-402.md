# Combat Ant close-up sculpt (#402, #424)

**TL;DR** Rebuild both Combat LODs from the clean studio masters. The head sits low over a rounded, body-mounted collar. The harness clears the upper body throughout all 19 authored clips. The eyes stay spherical while the lids rotate.

## Why the first pass changed

The #402 shear gave the neck an angular back edge. Its strap check sampled head rotations and tested vertices only. That missed the thorax, the moving collar and triangles spanning the shell. Widening the neck also exposed the original low-resolution eye whites and pointed iris mounts.

## Sculpt and rig

- The seat moves down 90 mm and forward 14 mm. The extra room lets the harness pass behind the head during turns. The thorax crown rolls down into the shoulders. The collar is a tilted 366 mm wide ellipsoid attached to the body, so it stays seated during head turns.
- Both shoulder loops follow the lower crown. The fit moves cloth, leather, canvas and brass together and keeps the upper pockets rigid. Neighboring points carry the original material normals and tangents through the deformation.
- The eye whites have a 75 mm radius. Iris and pupil caps share their center and rotate with the gaze. The lower rim stays seated. The upper lid follows the original closure timing on the renderer's local X hinge. Independent gameplay blinks replace synchronized Idle squashes. The Blink clip remains available.
- The patch rejects the #402 marker and an unexpected seat. Running it again on #424 returns the same bytes. Other ant entries and embedded textures stay intact. The three companion packs are copied separately.

## Rebuild and check

The tool needs NumPy and SciPy. Use a separate output directory. If restoring Combat from an older pack, first confirm that applying #402 to both clean entries reproduces the previous Combat bytes. Keep the current non-Combat entries.

```sh
python -m tools.ant_models.combat_neck_stocky --src-pack <clean-pack> --out <output>
python -m tools.ant_models.combat_neck_stocky --verify --src-pack <output>
python -m unittest tests.scripts.test_combat_neck_stocky
```

Set `COMBAT_PACK_DIR` to the output directory for the two-LOD integration test. Without it the suite uses a synthetic rig. Load the output with `--models-dir` for visual review.

The verifier builds a swept head hull from every neck rotation key and bounds the arcs between keys with a radius-based allowance. It checks the remaining relative transforms for unexpected motion. Each gear triangle must have all three corners beyond a common supporting plane for each obstacle. This bounds the entire triangle, including its interior.

| Minimum separation in mm, rounded down | LOD0 | LOD1 |
|---|---:|---:|
| Harness to swept head | 4.00 | 4.05 |
| Harness to thorax | 4.23 | 4.15 |
| Harness to collar | 8.11 | 12.01 |
| Harness to shoulder plates | 4.99 | 5.00 |
| Shoulder plates to swept head | 75.21 | 75.52 |

These bounds cover the authored GLB clips, including all four death variants. Additional camera-dependent poses applied by the renderer are outside this calculation. Review the front, three-quarter and rear views and full blink closure in the SDL3 podium renderer. Keep the captures and playtest packs outside Git.
