# Compact desktop rooms (#513)

At 950x746 the single-column grid had only 63px left after the header and
chat. The seat panel needed 588px, yet the map began 24px below its top.
The grid could shrink while its children painted outside their rows.

The shared web and Electron renderer now lets the room stage scroll above
chat at widths of 769-1100px and heights above 500px. The seat and map
panels use their content height and wrap when a resized sidebar leaves too
little width. Expanded room chat uses at most 28% of the viewport height.
Saved splitter values remain unchanged.

The nested flex groups could wrap independently, making the header 136px
high at 1024px. At desktop room widths up to 1080px a grid now pairs the
title with the host and the code with the visibility and leave controls.
The header measured 92px at both 950x746 and 1024x768. The development
badge now shows DEV with the server address in its tooltip. Previously
the address and label shared a 58px cap.

The status region moved out of navigation. Desktop browsers with CSS
anchor positioning float it at bottom right, 8px above the visible chat
form. Its height is bounded by the space above that form in the dock.
With chat minimized, mobile layouts or no anchor support, it takes its
own row so it cannot cover seats.

## Verification

Run `python electron-client/tests/test_lobby_layout.py` with Python Playwright
and Chrome or Playwright Chromium. The fixture replaces network startup
with a two-player room and uses the real renderer. It checks host and guest
layouts at 11 sizes, including 950x746 and 1280x800, and repeats with both
splitters at their saved maxima. It compares panel rectangles and scrolls
controls into view to check clipping and hit targets.

The fixture checks the two header rows, DEV text and dimensions, a Ready Up
notification with click dismissal, and clearance above minimized chat.
The initial scroll fix matched the previous full desktop screenshots.
The later badge, header and toast changes intentionally alter those views.

Run the Electron suite with Node from the client directory using
`node --test --test-concurrency=3 tests/*.test.js`. All 383 passed with
the Python rendering dependencies available. Default concurrency produced
a 5.88ms cache hit against the separate 5ms preview test limit.
