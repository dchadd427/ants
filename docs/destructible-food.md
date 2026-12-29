# Real-time food carving (#719)

The 3D client reads the existing food schedule and harvesting snapshots. It never writes to the simulation. A full food uses its ordinary stage-one draw without an atlas slot. A partial food uses the same model, with a negative instance phase selecting one of 64 tiles in a 256 by 256 R8 atlas. At zero units the level's final stage wins, including the 0x7FFE disappearance sentinel.

## Asset rules

- Rings, cereal, Skittles and PEZ keep their discrete stage meshes.
- Chicken, corn dogs, chocolate bars, lollipops and potted meat protect the inedible triangles. Compact combines the lollipop stick and candy into one material. The loader marks the connected handle geometry separately.
- Studio fish stages 1 through 5 depict a chocolate fish with a foil lining and sleeve. Only Cast is edible. Compact has a decorated chocolate fish.
- When repacking, check the stage-one material names in both packs against the loader and the smoke assertions. Animated foods use their rest pose during carving so the surface and cut wall coincide.

## Rendering and recovery

The renderer projects edible triangles into a height envelope and counts covered texels. Each update grows a connected retained region from the centre through the previous live mask, ranking the ant-facing edge last. Only the changed 32 by 32 tile is uploaded. A newly observed partial pile uses its anchor and remaining fraction. A snapshot cannot recover the historical order of ant contacts. Clock rewinds and refills reset stale state. Hidden anchors keep the scene's fog treatment. If all 64 slots are occupied, offscreen slots can be reclaimed and excess visible foods retain their level stages.

PBR and shadow depth share the same mask cutoff. Backfaces alone left gaps on sponge cake and stripes on pizza. The renderer now traces the bilinear contour against the edible height envelope and batches vertical walls into one extra draw per pass. Seven crumb billboards follow a ballistic arc, with three resting flecks until the next bite or removal. The atlas is 64 KiB, its uniform block is 2 KiB, and the variable wall buffer is accounted separately.

The large-map Compact VFX sweep initially exceeded its 256 MiB budget. Packing the two sampled glTF roughness and metallic channels into RG8 at the original resolution lowered the measured sweep from 262.9 to 254.1 MiB. The projected WebGL2 High 1080p figure was 247.5 MiB.

## Verification

Build the Release test_gl3d_smoke and test_vfx_3d targets with ANTS_WERROR enabled. From the repository root run the smoke executable with --require-gl for Compact and with --studio-models pointing to the Studio pack directory for Studio. Add --food-proof build/destructible_food_ingame_proof.png for the labeled gameplay-renderer readbacks. The fixture supplies controlled remaining counts and adjacent harvesting snapshots on a clean grid. Its rows are pizza, burger, sponge cake, potted meat and chicken.

The smoke test checks mask connectivity and loss of area, material protection, reconstruction, crumb lifetime, depletion, shadow updates and GL errors. Drivers supporting GL_ARB_ES3_compatibility also compile and link the preprocessed GLSL ES 300 PBR and shadow programs. This checks shader compatibility independently of a browser build.
