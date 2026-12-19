# Issue #359 — Backyard menus and match HUD

The modern 3D interface keeps the original logo, sculpted plaques, button icons and live backdrop. Cedar grain and inset brass studs sit inside the plaques. Slate panels use mottled strata, chipped highlights and pockets of moss along their rims. The settings header and wide rails use a longer wood grain pattern. The setup screen, online room cards, replay dock and scorecard share these finishes.

## Rendering boundaries

- Paint only inside the existing rectangles, after the state fill and before the border, labels and interaction feedback. Leave the radar, team swatches, custom colors, portrait passes and text measurements to their existing renderers.
- Use only the 3D renderers and the 3D branches of the shared settings panel. Classic painting, input, layout, simulation and camera code stay unchanged.
- Four fixed RGBA buffers use about 1.06 MiB of CPU storage. Each initializes on first use. Stable slots and a nonzero revision let each renderer reuse its GPU textures across frames, hover changes and resizes. The new material draws require no per-frame buffer allocations. A backend without scaled RGBA support retains the base fill and border.

## Preview procedure

Use the native Release build with warnings as errors. Capture the 3D hyperrealism start screen at 90 frames and match views at 60 frames with a 1920 by 1080 window. The screenshot counter uses `--frames`. On RAMPDEMO.LVL, use `--select-base 0` to expose the selection panel, `--open-menu` for settings and `--scorecard` for results. Use `--map-select` separately for setup. Keep captures outside the repository.

## Review and validation

The first native captures showed bright flat sign-in bars and square white slider handles. The second pass added textured sign-in faces, warmer chat tabs, brass slider handles and olive tracks. All six PNGs were checked at 1920 by 1080. The selected view shows the green anthill and hatch command.

The live scorecard check needs a discoverable model pack. With the pack present, the setup test also exercised a metadata-only archive and exposed a missing refusal in the world-image renderer. The guard now follows the 3D setup fallback and leaves the Classic path alone. The separate map preview suite passed.

The Release build used MSVC with warnings as errors. GCC 13 and Clang 20 checked conversions, signedness and overlength strings. All 241 affected menu mutations applied after LF normalization. A 900-frame uncapped RAMPDEMO run without competing tests recorded 127.0 to 127.5 FPS over three sampling windows. This measures the updated build only.

All eight targeted CTest suites passed, including the model-backed OpenGL setup and scorecard cases. No tests were edited.
