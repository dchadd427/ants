# Start menu text spacing (issue #190, part 2)

The Rejoin button uses `room_code_display`. Group exactly six ASCII letters or digits into two triples for reading aloud. Preserve case and leave punctuation intact. The previous length-only check inserted a literal space before the `m` in `room-1`. The hosting tests cover both separators allowed in room names, and the 3D layout test checks the complete button label.

The Discord pill, chat sender, online list, footer and signed-in panel labels pass the name through as a string. The pill test checks the complete verified label. The renderer measures and rasterizes a whole line, halves its dimensions with rounding up, and caches the texture. A width limit compresses the entire quad. The menu uses linear filtering with full texture coordinates and no mipmaps. The separate dialog, number and native floating-label paths do not draw these names. The bitmap fallback advances by the ink width plus one column for both `m` and `g`. Its width estimate uses six columns per byte, which can affect alignment but cannot insert a space inside a name.

## Windows pixel checks

With bundled Libre Franklin Medium, SDL_ttf 2.22.0, FreeType 2.13.2 and HarfBuzz 8.1.1, the measured cell ratio was 1.215. Cells 10, 12, 14, 18, 20, 24, 27 and 35 opened at 16, 20, 23, 30, 33, 40, 44 and 58 points. At 20 points the advances for `m g o n a i r - 1` were 18, 12, 12, 12, 11, 5, 8, 8 and 10 source pixels. The font has GPOS and no legacy kern table. Toggling kerning left the pixels of both reported strings unchanged under normal, light, light subpixel and no hinting. Hinting changed some edges and widths without exposing a consistent excess advance.

To compare spacing, draw white on black and count consecutive interior columns whose brightest pixel is below 64 out of 255. Read back the GL framebuffer at 0.8, 1, 1.25, 1.5 and 2 times logical size, with full width and with width capped at 75%. At full width every size and scale had a smaller maximum gap in `imgonna` than in `im g onna`. At 75% width two Px10 cases tied. At Px12 and 1x the full-width gaps were one and three columns respectively. The renderer measured 41 and 45 logical pixels, and 72 versus 74 for `Rejoin (room-1)` versus `Rejoin (roo m-1)`. Cached and uncached draws at the measured width matched pixel for pixel.

The reported player-name gap remains unconfirmed. Keep the existing font settings. For a recurrence, compare a native-resolution crop, the exact input code points, the loaded face and the logical and drawable sizes against these controls.
