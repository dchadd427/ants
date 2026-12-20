# Compact desktop rooms (#513)

At 950x746 the single-column grid had only 63px left after the header and
chat. The seat panel needed 588px, yet the map began 24px below its top.
The grid could shrink while its children painted outside their rows.

The shared web and Electron renderer now lets the room stage scroll above
chat at widths of 769-1100px and heights above 500px. The seat and map
panels use their content height and wrap when a resized sidebar leaves too
little width. Expanded room chat uses at most 28% of the viewport height.
The existing HTML and saved splitter values remain unchanged.

## Verification

Run `python electron-client/tests/test_lobby_layout.py` with Python Playwright
and Chrome or Playwright Chromium. The fixture replaces network startup
with a two-player room and uses the real renderer. It checks host and guest
layouts at 11 sizes, including 950x746 and 1280x800, and repeats with both
splitters at their saved maxima. It compares panel rectangles and scrolls
controls into view to check clipping and hit targets.

The test reproduced the overlap with the original stylesheet. With the
compact rule enabled, all sizes passed. At 1280x800, 1440x900 and 1920x1080,
all element bounds and software-rendered Chrome screenshots matched with
the rule toggled off and on.
