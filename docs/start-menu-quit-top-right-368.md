# 3D start menu Quit button (#368)

**TL;DR** Quit sits at the right edge of the account row. Options ends the left stack.

The menu reserves a 100-pixel plaque for Quit and leaves 10 pixels between it and the Discord pill. The pill grows leftward as the display name changes. Sign out stays inside the pill, and chat starts 10 pixels below the row. The same Quit rectangle drives drawing and mouse input even when the hub is disabled.

Quit stays after Options in keyboard order. It uses the existing secondary plaque, brass studs, exit icon in slot 4, terracotta hover treatment and a terracotta focus outline.

The 3D button regression test checks guest and signed-in layouts at 1280×720, 1920×1080, 2560×1440 and 3840×2160. It checks the old click target, the new target, keyboard wrapping and activation.

The Release build and 34 menu and UI suites passed. GCC and Clang checked conversions, signedness and overlength strings. No mutant specifications reference the changed files. The signed-in 1920×1080 capture confirmed clear spacing above chat with Sign out visible.
