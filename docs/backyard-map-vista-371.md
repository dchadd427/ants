# Backyard map vista (#371)

The gameplay camera keeps its existing pan limits. A beveled cedar rim starts at the exact tile rectangle. Beyond it, four mitered strips form a rolling lawn. Normal 3D uses the terrain detail texture and procedural grass. Hyperrealism adds the grass photo when loaded. Both paths use the scene lighting, snow coverage and a warm distance fade.

Visible sides draw seeded, one-tile instances containing grass, flowers, stones, twigs, fence boards and shrubs. The north and south gardens fill the corners. The south height cap keeps foliage beyond the rim after camera projection. Contact shading stays in the lawn shader. The vista adds no simulation objects, pick targets, fog samples or shadow casters. Flyover and showcase views keep their original apron.

## Verification

- Pan to all four corners at close and wide zoom. Check the first and last rows and columns, especially where the south rim meets each side.
- An isolated 1080p GPU timer comparison on an RTX 2070 measured about 0.16 to 0.37 ms extra for two corner views. This measures the apron pass alone, with a stand-in texture. Actual frame costs vary by view and device.
- Desktop GL and WebGL2 rendered the shaders. Checks of 2,218,752 generated prop vertices across three map sizes and three animation times found no prop inside the playable rectangle before or after projection.
- Release camera, pointer, scene-list and VFX tests passed. The live GL smoke test failed the center-pan shadow-cache check with the standard pack and the eyelid check with the playtest pack. Both failures reproduced on the unchanged base (74ecc7725).
