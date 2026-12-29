# Studio model packs for OpenGL and WebGL2 (#697)

**TL;DR** The default build still produces the compact game packs. To package the studio models, supply the native GLB exports explicitly. Keep the outputs separate and stage the four raw packs and their matching manifest together.

## Build

Run from the repository root with NumPy and Pillow installed.

```sh
python -m tools.ant_models.build_game_pack
python -m tools.ant_models.build_game_pack --web --out build/web-models
```

For the studio build, also install SciPy and meshoptimizer (tested with 0.2.30a0). Point STUDIO_EXPORTS at the directory containing all six hyper_ant_*_pbr.glb masters and the hyper_*.glb item files. A directory containing only hill variants fails the master check. The masters are read-only inputs and are outside the repository.

```sh
python -m tools.ant_models.build_game_pack --studio-exports "$STUDIO_EXPORTS" --out "$STUDIO_PACK_DIR"
```

To reuse a standalone build and tune the texture or triangle targets, run the repacker directly.

```sh
python tools/ant_models/repack_hyperreal_pack.py --src-pack assets/models_3d --exports "$STUDIO_EXPORTS" --out "$STUDIO_PACK_DIR"
```

The standalone 28 MiB compressed budget applies only to the compact set. Each studio pack must fit the existing 256 MiB reader limit. The packer regenerates gzip companions, checksums, per-LOD statistics and totals. Use the raw files for desktop packaging. No release workflow fetches the masters.

## Worker, Swimmer and ISLANDS checks

Rebuild the client and both Studio model packs together. Keep their regenerated manifest and gzip files with them. The compact food generator and native export files are unchanged.

- Compare Worker Idle, Walk, CarryWalk and the blink overlay from the front, three-quarter view and profile at both LODs. The original shell was smooth before simplification. The old LOD1 left just 15 vertices on one eye white. Per-part triangle floors keep the brow, eyes, lids and jaws rounded. The first hidden lid key now sits at the socket. Moving the lid alone left a white sliver late in the blink, so the eye layers also contract toward that socket. Growing the closed eye through the open eye caused overlap during the transition. The renderer now switches the complete lid on at 75% closure. Check both sides of that threshold.
- Inspect the Swimmer from the front, three-quarter view, profile and 53° gameplay pitch at both LODs. Assigning glass to the silicone skirt left only the rim visible. Restoring the full-depth skirt hid the eyes at gameplay pitch. The fitted skirt retains its yellow finish and moves the rim and window back 0.085 model units, leaving the rear strap and mouthpiece in place. Only the lens uses single-sided glass at 0.08 alpha without the grazing opacity boost.
- The 139,108-triangle tank left just 76 triangles for the LOD0 bezel. Limit the tank simplification targets and protect the face and dive kit from pruning. A 720-triangle hose still had spikes between ribs. Keep all 2,912 hose triangles at LOD0 and 1,456 at LOD1. The bezel and skirt each use 1,560 and 760 triangles respectively across the two levels. The optical eyes use 1,000 and 460.
- Check both teddy props from above and at gameplay pitch. Guard fibers and flyaways consumed most of the triangle budget, and component pruning removed arms, pads and stitches. The packer drops those strands from the mixed plush meshes before budgeting and disables pruning for the remaining surfaces on every pass. At the default 5,000-triangle prop target, the body retains 5,519 triangles and the head 5,363, both within the 12% tolerance. Check the four pads, both ears, eyes, neck stuffing and crown seam.
- ISLANDS starts with `fdtwink1` on its right side. Animation metadata maps IDs 382–384 to sprites 551–553. The three Studio stages use the same rounded crown, toasted crust and matte crumb. The intact loaf exposes its three cream plugs above the crust. Check the bite and remaining crumbs at stages 2 and 3. ID 385 starts a different food.

Set `STUDIO_PACK_DIR` to the rebuilt directory and run `python -m unittest tests.scripts.test_hyperreal_pack`. Run `test_gl3d_smoke --studio-models <directory> --require-gl` from the same branch as the renderer.

## Compatibility decisions

- Main replaced the older procedural pickups in #470, #562 and #595. The standalone build keeps the sculpted GLBs, harness, belt textures and placement metrics. The studio build maps Combat, Thief, Bomber, Swimmer and Fire exports to the five existing pickup IDs. It keeps the original models where there is no matching export and retains the gameplay fire wall. The studio wall uses only morph animation and lacks the gameplay emitter. Refitting Green Hill broke the four-tile entrance and fire-wall alignment, so all hill scales stay fixed.
- The studio build refreshes Worker, Bomber, Combat, Fire, Swimmer and Thief at both LODs. Combat receives the low neck, rounded shoulders, fitted harness and recessed hinged eyes after simplification. Bomber walk clips must loop one stride. The fitted Fire helmet band is protected.
- The first simplification pass could prune entire parts and fall back to the full geometry. Retrying without pruning restores the smaller LOD. Swimmer tank morph deltas use the same surviving vertex indices as the mesh. Triangle targets are approximate because seams, fit, per-part floors and error limits constrain simplification.
- Both render paths use the existing zoom selection and alpha blending. Skin joints extend the pose texture for legs and accessories. The studio eye clips use local transforms except for Combat's hinge. Embedded PNGs share growing texture arrays. Material tables cover 64 slots. The renderer preserves rigid assets and does not animate morph weights. The studio masters contain no winter jackets or rain ponchos. The standalone smoke test requires the outfits and the studio smoke test requires unchanged silhouettes under weather lighting.

## Cereal rings (#712)

The seven single-tile foods `fdfrl1` through `fdfrl7` correspond to tile IDs 280 through 286 and sprites 436 through 442 (`fl01.bmp` through `fl07.bmp`). They are separate variants. TREASURE uses 280, 281, 283, 284 and 285, each followed by the empty tile. Keep each map's food schedule intact. The spilled bowl has its own three stages at 1331 through 1333.

The native set lacks `hyper_frl_s1.glb`. Assigning `hyper_sour_rings.glb` to that slot put a lime and peach gummy pair in place of one coral ring. The repacker now fits the neutral third grain master to the first slot and preserves its own golden oval in the third. If the grain master is absent the compact ring remains available. All seven fits preserve the original UVs and tile spans. The pack reader checks its 256 MiB limit before converting the read length to the WebGL2 stream size.

Compare all seven at the 53-degree camera angle and 32 pixels per tile. Check the coral ring, violet ring with pink flecks, golden oval, left-open gold crescent, wide green oval, berry arc with a detached lower-left piece and small tilted green oval. The first fit enlarged the holes and flattened the grain. V2 reduces radial expansion and restores height. The berry fragment needs slightly more clearance than the crescent to keep its diagonal gap open.

The table compares projected silhouettes at 32 pixels per tile. Radius is the largest circle that fits inside the visible grain, in pixels. Hole ratio is the square root of enclosed hole area divided by filled silhouette area, expressed as a percentage. Both measurements are approximate because the sprite edges include pixel shadows. Each column lists **1998 / v1 / v2**.

| Variant | Grain radius (px) | Hole ratio (%) |
| --- | --- | --- |
| Coral | 3.6 / 3.1 / 3.9 | 38 / 50 / 37 |
| Violet | 3.0 / 2.8 / 3.4 | 43 / 50 / 37 |
| Gold | 2.7 / 2.5 / 3.1 | 41 / 50 / 36 |
| Gold crescent | 3.1 / 2.8 / 3.7 | Open |
| Wide green | 3.0 / 2.9 / 3.4 | 40 / 50 / 39 |
| Berry pieces | 3.6 / 3.0 / 3.4 | Open |
| Tilted green | 2.7 / 2.3 / 2.8 | 35 / 48 / 36 |

V3 adds matte oat dust to all seven loose rings and the Oat primitive of `fdcer1` through `fdcer3`. The bowl retains 42, 20 and 7 rings through depletion. A small outward normal offset thickens each tilted ring while preserving the lowest point. The milk, steel and stoneware retain their own materials. Lighten upward-facing grain and scatter pale flecks on the raised areas of the original plates. Keep the pores dark and the broken pieces separate.

The repacker stamps three sizes of air pocket into the existing grain plates at final texture resolution. A shared height field aligns dark centers, raised rims, tangent normals and occlusion. Roughness ranges from 218 to 242 on the 8-bit green channel. The material has no clearcoat or metal. Broader toasted patches use vertex color to survive mip filtering. Set `STUDIO_PACK_DIR` when running `tests.scripts.test_hyperreal_pack` to check packed roughness, height, apertures, fragment gaps and tangent frames.

## Combat pickup belt and Steak Whiz tip (#716, #713)

The 1998 Combat sprites show diagonal rows of pockets. The first brawler
pass put four bags at the waist and one on each shoulder, leaving the leather
straps mostly bare at 53 degrees. Each strap now has three clasped pouches
on the chest and three on the back. The waist keeps its belt and brass buckle.
The pickup and #610 nod are unchanged. The earlier saddle-brown finish
made the pockets difficult to distinguish in shadow. Studio now uses the
pickup's warm ochre webbing, gold flaps and brass hardware with bronze
stitching. Compact and web tint the gold cloth. Both rigs darken the
outer vertices of each strap ring for edge piping without extra triangles.
There are no ammunition meshes.

The upright fit reduces the upper chest's forward offset from 0.067 to
0.030 in Studio and from 0.070 to 0.032 at the front of the compact shell.
Keep the rounded back and the grounded waist. Tilting the whole compact
torso caught a rear leg during Walk and CarryWalk. Raising the compact
head clears the shoulder bags in Stunned. A 23-degree Studio lift caught
the left jaw during Attack. The 18-degree seat lifts the eyes while leaving
room for the hooked tips.

The shallow front crossing in bb1281af1 read as a collar. Both gold
ribbons now rise diagonally from opposing hips through chest center.
Depth follows the shell. The rear X and buckle keep their original controls.
Both LODs use the same pouch tangents. Raising
the crossing alone pinched the ribbon under the chin and caught a feeler
in Idle. Lifting the Studio face clears the upper bags. The compact neck
collar and trim sit farther back to clear the new diagonal. Moving the
compact arms inward caught the bow in Drown, so compact scales the whole
rig after fitting. Studio brings each arm in 0.033 before scaling all
roots together and compensates the fit margin to preserve 0.004 clearance.

The former front samples 24, 31, 39 and rear samples 72, 64, 56 left
bags on the shoulder arches. Each diagonal now carries two bags above
the X and one below it, using front samples 5, 25, 31 and rear samples
91, 73, 65 in all three packs. Front samples 9 and 6 crowded the buckle
and rear sample 75 put the inner bags in contact. Studio fits the waist
and brass buckle against the original strap and bag dimensions at reference
seats 30, 40, 50 and 72, 64, 56. Fitting them against the wider straps
also moved the waist and changed the buckle shading.

The 0.162-wide flaps overhung the old 0.122-wide diagonals. The new flaps
span 0.133 on 0.172-wide webbing and the pouch depth multiplier drops from
1.14 to 0.84. Both X paths retain their control points and taper back to
0.122 across the bare arches. Uniform widening left the upper front bags
over the lower edge after Studio fitting, so the webbing extends under
those four clasps. The compact LOD0 rear tip tapers into the waist to
clear the body in Idle. Check each fitted ring along the pouch width axis
and sample all 19 clips at both LODs in Studio, compact and web.

### Combat shoulder and leather fit (#716, #697)

The arches in `7c2cede56` tilted up beside the neck. Lower the bare span
between stations 32 and 65 and turn the cross-section upward over the
deltoid. Keep the original spline for all twelve pouch frames and for the
waist reference. A 0.090 drop touched the compact body in Idle, so the
compact and web rigs use 0.074. Studio uses 0.071 before contact fitting.

Lowering the crown alone left grass visible behind the upper back in
profile. Shape the inner face along the back while keeping the outer face
under the clasps. The four-point Studio LOD1 section needs extra reach
under the crown and rear crossing. Check both sides in front and back
views, then check the silhouette in profile at both detail levels.

The worn Studio harness uses the pickup's leather grain with 12% more
roughness in the green channel, darker cognac dye, brown seams and
brighter brass. The ground pickup stays unchanged. Compact and web use
vertex tints on the existing materials. Shade the turned edges and the
area under each flap in pouch space before rotating the bags.

### Combat neck review (#716, #697)

In `4830d6308` the Studio collar ended below the broad part of the skull.
The exposed underside formed a V behind the head. The new nape curves
forward into the skull and stays attached to the torso during head turns.
Keep the original collar for harness fitting, then replace its surface.
The first wider trial crossed the right strap. The final surface clears
the harness by at least 0.015 model units on both Studio LODs. All other
Studio mesh and animation streams match the baseline. Check facial parts
separately from the harness. Early trials reached the Studio eye sockets
in BlownUp and Drown and the procedural jaws in Harvest. The upper curve
now rolls back, with the procedural neck seated farther behind the jaw.

`test_combat_neck_stocky` slices the neck at 21 heights from the traps
into the lower skull. Minimum widths in local coordinates are 0.31 for
Studio and 0.24 / 0.20 for procedural LOD0 / LOD1. Minimum depth is 0.18.
The old Studio mesh fails at height 0.82. Web LOD1 uses the compact
LOD1 neck because a single equatorial ring restored the pointed taper. Check the packed back and profile
views alongside the front, game camera and shared-scale Worker lineup.
The harness contact sweep found no intersections at keys or quarter intervals
in the 19 clips on either LOD in Studio, compact or web.

### Combat size review (#716, #697)

LOD0 rest bounds in model units, rounded to three decimals, include
outstretched arms, antennae and gear. Studio uses the same source rig
with each revision's gear pass. Compact uses the procedural builder.

| Pack | 2bf4d2847 W/H/D | bb1281af1 W/H/D | Front X W/H/D | Worker W/H/D |
| --- | --- | --- | --- | --- |
| Studio | 1.392/1.086/0.940 | 1.709/1.219/1.143 | 1.380/1.105/0.965 | 0.505/1.003/0.592 |
| Compact | 1.093/1.058/0.688 | 1.463/1.242/0.830 | 1.287/1.093/0.730 | 0.495/1.003/0.523 |

The pack loader leaves class sizing to UnitsRenderer3D. Normal gameplay
uses 1.40 times 1.015 for Worker and 1.40 times 0.945 for Combat. That puts
Combat about 2.6% taller than Worker in Studio and 1.6% taller in compact.
Compare the first Idle frame in daylight against aaf4c352b and the 1998
sprites at front, 53 degrees, profile and back. The fifth row uses a shared
ground line and pixels per tile with both class multipliers applied.

Both rigs shorten face depth by 16 percent. Studio groups the eyes, lids,
feelers, shell and jaws below the animated face and extends the hooked tips
from their existing roots. Reducing the tip extension from 0.148 to 0.094
cuts projection beyond the shell by about a third at both detail levels.
The packed Studio test bounds that projection after face scaling. Compact
pulls the tips back from 0.299 to 0.259, trims the claw radii and moves
the teeth with the curve before scaling the whole head.

For both LODs, compare front, profile, rear and 53-degree gameplay views.
Check triangles at keys and quarter intervals of all 19 clips. Earlier fits grazed the
compact forearm and head, the tucked arms in Enter and Hatch, and the knees
during Drown. The wider arm seats, raised shoulder pockets and reduced dive
tuck clear those poses. Retain extra samples on the compact shoulder curves
to keep the low-detail chords outside the shell. Verify the #610 walking
sweep separately with the GL smoke tests.

The diagonal rows cleared the sampled poses on both LODs in Studio, compact
and low-poly web. GL smoke passed on all three. Use normal pack discovery for
web. The Studio flag expects skinned meshes, and the native showcase pack test
expects more than 16 materials on Fire and Bomber. Neither condition applies to
the low-poly preset. The 256 MiB VFX check passes with the web preset. The
compact preset exceeded it before and after this pass (262.7 and 262.9 MiB).
The native fog visibility assertion also failed with both Combat versions.

Only the Ivory primitive changes on Steak Whiz. Four slots cut through a tapered rim into a hollow bore on the original nozzle axis. Keep the socket and outlet at local X coordinates -0.427 and -0.485. Keep the map anchor, width and rotation in the existing shared placement code. Applying these details after simplification protects the thin lip at the item triangle budget.

## Combat walk (#610)

The six-frame, 360 ms southbound walk (`acgf301`) swings a broad face between heavy shoulders. In both 3D rigs the authored head and torso turns largely cancel. The shared OpenGL and WebGL2 pose baker adds one sinusoidal sweep per distance-driven stride in `Walk` and `CarryWalk`. Local yaw reaches 17 degrees on each side with 4 degrees of opposite roll and two 3-degree nods. The existing stride clock keeps the motion aligned with the feet across speeds.

The compact rig uses `head_group`. Studio uses `Neck pivot` under `Combat neck seat`. At the 53-degree camera angle the crown hid the eyes, so Studio raises the walking gaze 18 degrees before the nod. The neck stays anchored and the jaw, antennae and eyelid hinges follow. Idle, attack, death and blink retain their original clips. Repack both detail levels after changing the head mesh.

The #610 smoke case checks both eyelid axes at opposite quarter strides and the loop seam for both walking clips and both LODs. Run it with each pack set.

## Thief hatch timing

The compact hills animate their cap hinge in `Raid`. Studio hills group the cap parts under `ThiefDoorPivot`. Their first clip, `Idle`, keeps the cap shut, so a missing `Raid` used to leave the Thief diving through metal. `ThiefDoorOpen` holds a fixed pose. The moving clip, `ThiefDoorCycle`, lasts 7.2 seconds.

The shared OpenGL and WebGL2 pose baker exposes that cycle as `Raid` for the 3.51-second `Steal` action. Only the pivot rotation changes speed. It opens from 1.62 to 1.86 seconds, stays up through the dive and emergence, then shuts from 3.38 to 3.51 seconds. Flags and workers retain their original speed. Ordinary entry and hatching use the crater. Existing packs work without regeneration.

The CPU smoke test checks for `Raid` on all four hills and compares the Studio hinge motion with the closed and open reference poses at the item renderer's 24 Hz bake rate.

### Playtest alignment (#697)

The compact heightfield used one pair of openings for all four hills. Studio uses different meshes. In the original OpenGL sequence the Thief sank beside the open hatch and the Worker crossed the crater lip before being culled. The old pitch table matched compact Steal. Studio rotates around the feet, and stripping horizontal root travel displaced the Worker head by up to 0.65 model units. Studio Enter only descends, so playing its second half after the hidden interval also left the ant underground.

These are model-space fits to the packed dark tunnel boundaries. Fit a circle in XZ to the mouth and a plane through the sloping bottlecap lip. Green uses the outer ring of its closed dark insert. Apply the manifest origin and scale of four to get tile coordinates. The main rim height is the standing surface above the dark lining.

| Hill | Crater X, Z | Standing Y | Hatch X, Z | Hatch lip Y at center |
| --- | --- | ---: | --- | ---: |
| Green | -0.1106, -0.0194 | 0.265 | 0.2502, 0.1238 | 0.0707 |
| Red | -0.1403, -0.0201 | 0.270 | 0.3312, 0.1545 | 0.0729 |
| Blue | -0.1408, -0.0195 | 0.270 | 0.3097, 0.1508 | 0.0891 |
| Black | -0.1404, -0.0191 | 0.270 | 0.3220, 0.1844 | 0.0803 |

The matching Studio ant pack is identified by its articulated stance root. At load time the renderer centers each burrow pose on the head, then the thorax. Centering alone swept the abdomen across the rim, so the final turn also pitches around that point. A carrying entry uses the embedded CarryIdle box until release. Hatch brings the ant back empty-handed. Compact keeps its external box and original clips.

For visual checks use the carrying Worker action clip on TREASURE.LVL at 4% intervals through 28% of Enter, then check the reverse passage during Hatch. Inspect the Thief around 2.46–2.60 s and 3.23–3.37 s on each hill. The smoke test checks both LODs for embedded boxes and verifies Studio draw positions, hidden intervals and clip selection.

## Verify

Set STUDIO_PACK_DIR and COMBAT_PACK_DIR to the same repacked output for the integration cases. Run the smoke executable from the Release build twice.

```sh
python -m unittest tests.scripts.test_ant_models tests.scripts.test_combat_neck_stocky tests.scripts.test_hyperreal_pack -v
test_gl3d_smoke --require-gl
test_gl3d_smoke --studio-models "$STUDIO_PACK_DIR"
```

## Validation on the native export set

The compact packs total 18.95 MiB compressed. The separate low-poly web preset totals 13.65 MiB. Use the module commands above so all builders share the same LOD profile. Launching by filename with the repository root on the Python path loaded separate profile modules and produced identical ant triangle counts at both LODs. Check the manifest before staging. The studio run replaced 201 of 221 item models. Both sets have 12 ant entries and 127 clips across the six LOD0 models. The studio ant and item packs are 176.2 and 186.4 MiB respectively before gzip. All six LOD1 models have fewer triangles than LOD0. The first Swimmer pass left the tank intact at over 150,000 triangles for the whole ant. Remapping the morph deltas reduced the totals to 16,651 and 10,306. Restoring face and dive kit detail brought the reviewed totals to 26,195 and 16,250.
