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

The original two-player fixture omitted the connected client's host
actions. With those enabled, DevAlice had 0px at 1280x800 and 42px at
950x746. The occupant bar now wraps actions below the name when needed.
Swatches move to their own row when less than 240px would remain for
the bar. Chrome measured 57px and 258px for the name at those sizes.

## Verification

Run `python electron-client/tests/test_lobby_layout.py` with Python Playwright
and Chrome or Playwright Chromium. The fixture replaces network startup
with a two-player room and uses the real renderer. It checks host and guest
layouts at 11 sizes, including 950x746 and 1280x800, and repeats with both
splitters at their saved maxima. It compares panel rectangles and scrolls
controls into view to check clipping and hit targets.
The host fixture requires the full DevAlice label, at least 48px wide,
and checks for overlap with all four player actions and five color buttons.

The fixture checks the two header rows, DEV text and dimensions, a Ready Up
notification with click dismissal, and clearance above minimized chat.
The initial scroll fix matched the previous full desktop screenshots.
The later badge, header and toast changes intentionally alter those views.

Run the Electron suite with Node from the client directory using
`node --test --test-concurrency=3 tests/*.test.js`. All 383 passed with
the Python rendering dependencies available and a short local drive mapping.
The separate preview cache test exceeded its 5ms limit on the longer path
even with one worker. The timing threshold is unchanged.

## Mobile landscape regression checks (#609)

With Playwright and Chromium installed, run `node --test tests/scripts/mobile_landscape.js`
from the repository root. Set `NODE_PATH` if Playwright is installed outside the
project. The test checks 844×390 and 932×430 viewports, including the room,
Host a Game, guest welcome, name and settings dialogs. It loads the shared
markup without scripts to isolate layout from connection and account state.
For a live browser session, see [browser admission and registration](TURNSTILE.md).
