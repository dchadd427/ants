# Backyard props, batch 2

Issue #314 covers six standalone studio exports. The PR contains the build and review tools. Keep originals, source plates, renders and generated GLBs outside version control. No game pack or collision data changes.

## Rebuild

Set ORIG to the four pre-edit native GLBs, OUT to a separate output directory and PLATES to the supplied JPEGs. Use one matching plate per prefix. The teddy plate is 1024 by 1024, elvished is 1344 by 756 and roadside is 1152 by 864. Crops and portrait landmarks assume these exact compositions. Use Python with NumPy, SciPy and Pillow, Node with gltf-validator and a separate Python with bpy 4.5.3 and NumPy. Run in an empty working directory with the scripts on hand.

1. Run python build.py. The seed and generation order are fixed.
2. Run node validate.cjs. This checks Khronos diagnostics, reads float positions directly and compares bounds against ORIG within 0.0000001.
3. Run the bpy interpreter with render.py 36 1280 123456 on the RTX 2070 OptiX device.
4. Run python sheet.py FONT OUTPUT with a TrueType font and a PNG destination. Each view is framed independently.

## Review record

- Compared the original short pile to the caramel swatch. Mirrored the swatch edges, derived fiber normals and roughness, then lengthened the directional fringe after the first render. The second safety eye replaces the stitched cross. The nose has a separate matte finish. Crown stitches follow the median plane of the plush.
- Built the figurine from front landmarks with a sculpted depth profile, recessed lids, swept hair, a folded collar and a reclined pose. The profile pass prompted a softer nose, a closed hair lip and narrower lower face. The pose is reconstructed by eye. The bounds test measures extents only.
- Checked the projected 41 by 33 lunchbox sprite in mapmaker atlas entry 356. Shortened two straight spans by a combined 0.15664. Raised ribs and lid hardware move rigidly. Height changed from 0.712 to 0.55536. Combat clearance still needs an in-game check.
- Added two capsule grips, oval rims, dust, loose strands and individual nylon pins. Revised the first clean finish with rim wear and lifted the cracked variant's pad. Dark recesses simulate empty sockets. The worn brush spans 0.816 by 0.328 and the broken pair spans about 0.6175 by 0.4832.
- All six passed Khronos validation with zero errors and warnings and minimum Y exactly zero. All four replacements retained their original X and Z bounds. Review the cost of the individual plush fibers before runtime integration.

## Figurine profile revision for #314

The first profile stretched the frontal paint around a shallow skull. The new atlas blends frontal landmarks into side cheek and jaw samples from the same turnaround. The jaw gains moderate width, the chin rounds underneath and the neck has paired tapered muscle ridges. The ears have a raised rim, inner folds, a recessed bowl and lobes. Side waves turn into the nape and the sideburns follow the cheek surface.

The first review showed a pointed chin, dark ear edges and a duplicate painted curl. Adjusted the lower profile and paint sampling and removed the extra curl from the atlas. Keeping a small radius at each sideburn tip eliminated two zero normals. Reviewed the front, three-quarter, rear and both strict profiles in Cycles OptiX. The 594,220-triangle standalone mesh retained the original bounds and zero minimum Y with zero Khronos errors and warnings. Check rendering cost before runtime integration.

For an isolated build set PLATES and OUT as above and run python -c "import build; build.bust()" from the script directory. This seeds the surface wear independently of the brush builds.
