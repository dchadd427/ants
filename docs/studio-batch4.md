# Native studio batch 4

Issue #318 covers twelve native exports. The studio retains the source GLBs, generated files and Cycles sheet. This change contains the builders and inspection tools. No runtime pack changes.

## Fit and animation

- The Swimmer uses the original pre-gear source for the rig, team materials and 26 clips. The cylinder rests about seven degrees from vertical. A contoured pad, twin cam bands, load lifters, steel hardware and waist straps support it. The old spacer is gone. A fixed upright tank touched the head during swimming. Neck-driven displacement gives the cylinder clearance and flexes the straps. The regulator follows the mouth, with more hose slack in action clips. The first lower cinches hit the legs. Raised cinches and additional shoulder and forearm rotation tracks clear the arm sweep, including water shoveling.
- A continuous drawn wire winds through a pitched spring with tangent leads. The formed hood rolls back under the tapered point. Two crimp bands grip the fixed shaft. Unique UV strips use the original brushed tank steel plate with reduced surface relief, localized discoloration and clamped sampling. The original oversize surface noise and repeating UVs are gone. This is a closed visual model without mechanical simulation.
- Gelatin and fruit share height-weighted shear and squash targets. The bottom stays fixed. The gummy body and sugar share two traveling waves. The existing cola FizzBubbles clip became Idle with staggered rise, collapse and froth motion. Liquid alpha is 0.84 for bubble visibility. Paired flame layers and rising cinders sit along the masonry faces to preserve the original height. All food loops run three seconds. Fire runs 2.5 seconds.

## Reproduction

From the studio root, create a batch4 directory and copy tools/studio_batch4 into it so the scripts are directly under batch4. Use the original pre-gear swimmer in sculpt/tmp_backups and the twelve pre-batch exports in sculpt/tmp_backups_batch4. Keep these inputs separate. The builder writes to batch4. Use NumPy, SciPy and Pillow plus Node with three, three-mesh-bvh and gltf-validator. Use Blender 4.5 bpy with Cycles OptiX for the panels and Segoe UI for the sheet.

1. Run each builder separately with Python in the order living.py, fire.py, pin.py and swim.py.
2. Run `node batch4/check.mjs`, `python batch4/bounds.py` and `node batch4/audit.mjs 60`. The first two accept an alternate output directory for installed-file checks.
3. Run `python batch4/render.py 32 1500 012345678` with bpy and `python batch4/sheet.py proof.png` with Pillow.

All twelve installed files reproduced byte for byte. Khronos reported zero errors and warnings. All rest minima were zero. The pin and ten animated props matched their source rest envelopes. The ten Idle clips had equal endpoint keys and stayed inside the source bounds at every key. The Swimmer audit checked the original clip channels, material definitions, source binary prefix and 5,559 poses across key times and a 60 Hz grid. No unexpected gear intersections with the tested head, mask, jaws, abdomen and limbs were detected. The mouthpiece socket is an intentional contact. These samples do not guarantee continuous collision freedom. Runtime playback and team color switching still need integration testing.

