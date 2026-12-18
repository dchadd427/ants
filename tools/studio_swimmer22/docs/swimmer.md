# Swimmer chest harness v22

Issue #336. Use the Batch 8 swimmer as input. The native GLB and proof stay in the studio. The build reuses the adjacent studio_batch8 GLB and grid helpers. Use Blender 4.5 bpy with NumPy, Pillow with Segoe UI for the sheet, and Node with three and gltf-validator. Run from a working directory with a swimmer22 subdirectory. Put the original in swimmer22/base.glb. The examples assume the tools directory is in that working directory.

    python tools/studio_swimmer22/build.py swimmer22/base.glb swimmer22/fixed.glb
    node tools/studio_swimmer22/poses.mjs swimmer22/base.glb
    python tools/studio_swimmer22/run.py swimmer22/base.glb original
    python tools/studio_swimmer22/result.py original
    node tools/studio_swimmer22/poses.mjs swimmer22/fixed.glb
    python tools/studio_swimmer22/run.py swimmer22/fixed.glb fixed
    python tools/studio_swimmer22/result.py fixed
    python tools/studio_swimmer22/clearance.py swimmer22/fixed.glb
    python tools/studio_swimmer22/faces.py swimmer22/fixed.glb
    python tools/studio_swimmer22/render.py 36 1440 swimmer22/fixed.glb
    python tools/studio_swimmer22/sheet.py swimmer22/proof.png

## Findings

The old test omitted Body_body. The original had 9,301 penetrating vertex indices at rest (54.228190 mm deepest) including 47 on the pad. Swim reached 12,909 (64.477682 mm). The first refit still had up to 247 contacts in Swim. Lowering the waist and changing the rear lifter bend cleared them.

The thorax and neck are a single rigid mesh. The pack inherits Move_body through an identity tank parent. Zero morph deltas on the contact bands and release preserve this exact attachment. Only the rear supports flex with the tank. Each cross section follows the actual shell across its width. Body-facing bands and trim measure 2.799 to 5.889 mm at vertices, 2.558 to 5.906 mm at sampled edge midpoints and face centers. Hardware, rear supports and tank retain their own stand-off.

Three.js evaluates all keys plus a 60 Hz grid across 26 clips. Blender BVH closest-point distances use the nearest triangle normal for sign after conservative bounds rejection. The test counts each glTF vertex index once per pose, including seams. It checks the torso, head, shoulder sockets, upper arms and four skinned legs. There were zero penetrating vertices in 5,196 visible samples including rest. Another 364 zero-scale samples have no measurable surface. This is sampled verification. Triangle overlap checks supplement the vertex test for the rigid straps and hardware against moving meshes and the bands against the torso.

Khronos reported zero errors and warnings. Rest minimum Y was zero. The OptiX proof uses three rest views and Walk at 0.20 seconds. Only the shovel is hidden in views two and three. The runtime pack is unchanged.
