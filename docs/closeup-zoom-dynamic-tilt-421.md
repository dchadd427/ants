# Close-up zoom and camera tilt (#421)

**TL;DR** Scroll over the map to frame one ant or see the whole battlefield. In Settings ? Video, choose Classic, Balanced, or Cinematic. Turn off Dynamic Zoom Tilt to hold the selected angle.

The default Balanced view starts at the familiar 0.707? and 53?. The wheel follows the pointer in log zoom space. Beyond 2?, a smoothstep lowers the pitch until 16?. Classic moves from 64? to 38?, Balanced from 53? to 13?, and Cinematic from 38? to 9?. The wide limit uses 72% of the map fit, subject to the renderer?s extent limit. Classic 2D retains its 2? cap.

The viewport previously rejected zoom above 2? even in 3D. The shared orthographic basis now scales the ground by the sine of the pitch and projects height using its cotangent. Both renderers use the resulting vertical span and depth range. Picking traces terrain toward the back of the scene and accounts for moving decks. The minimap follows the ground under the center of the view. Settings persist as `dynamic_zoom_tilt` and `camera_tilt`.

A northern cliff capture exposed a blank frame when the ground plane was offscreen. The 3D pass now uses the full viewport and extends object culling to include the near slope. OpenGL draws atmospheric sky beyond the distant northern lawn at low angles.

## Reproduction

Run `hyperrealism_preview --mode zoom421 --models-dir <pack> --out <output>` for the 1920?1080 Grand Canyon overview and a staged Combat Ant on the northern plateau at 14.5?. The camera, pointer, zoom, and menu tests cover the curve, bounds, projected hit boxes, elevation, and saved preferences.
