# Corn dog progression and swivel arms

Issue #312 covers seven standalone studio props. Generated GLBs, source plates, backups and proof images stay outside Git. The game pack is unchanged.

## Rebuild

Use an empty working directory. Supply the seven original GLBs together in ORIGINALS and the 1071 by 778 corn dog photograph as PHOTO. The sheet SHA-256 is 518513584d076763d636f83ce05a7ec8f88e1e81cfe6c31a0807e0a5d3f619f0. The arm rebuild assumes the original 12,362-vertex mold topology with the shoulder equator at vertex 2458. Keep the originals separate from the build directory.

Use Python with NumPy, trimesh, SciPy and Pillow for packing. Use Python 3.11 with Blender bpy 4.5.3 and NumPy for sculpting and rendering. The proof uses the RTX 2070 OptiX device, a supplied TrueType font and 32 samples per pixel. Install the Khronos gltf-validator Node module. Set TOOLS to the fair_props tool directory and BPY to the Python executable with bpy.

~~~sh
python "$TOOLS/pack.py" "$ORIGINALS" "$PHOTO" . prep
"$BPY" "$TOOLS/sculpt.py"
python "$TOOLS/pack.py" "$ORIGINALS" "$PHOTO" .
node "$TOOLS/validate.cjs" .
"$BPY" "$TOOLS/render.py" 32 720 123456789
python "$TOOLS/sheet.py" corndog_and_doll_arms_proof.png "$FONT"
~~~

## Review notes

For the five food stages alone, skip prep and append --food-only to the sculpt and packing commands. Use the first-generation GLBs as the source. The plate from the earlier review has been replaced with a plain batter crop from the photograph. A second render prompted finer grain, lower normal contrast and more yellow cornmeal. The long rounded shell has a nominal 4.35 to 1 aspect ratio before fitting to game bounds. A rounded flat birch paddle runs through the center. The last stage has a cuff and crumbs. The original maps supply birch, crumb, frankfurter and vinyl. The five models keep the diagonal resting direction. The shoulder profiles replace the old ends and retain the two distinct hand poses. The swivels are static geometry.

The first validator pass flagged absent tangent frames. Exporting UV-derived tangents cleared those warnings. Portrait framing was corrected after a cropped preview. A second pass closed the crumb gap behind the first bite, softened the exposed meat and rounded the mustard ends. The earlier 3760 by 2174 sheet includes two additional swivel close-ups. Views are independently framed for inspection.

All seven installed exports matched all six original bounding coordinates exactly on reimport. Each minimum Y was zero. Khronos reported zero errors and zero warnings on each file.
