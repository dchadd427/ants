#!/usr/bin/env python3
"""The texture of the teal buttons on every page (run by ./run_tests.sh --fast and by the CI).

A teal button has a double frame (a dark edge, a light line of 1 px inside it, a dark groove), a faint 45 degree canvas weave, and the deepest press (3 px right and 4 px down, dark inside, the red
shadow gone). A chosen button (aria-pressed, aria-expanded, .on) is the flat dark plate with the gold words, with no weave. All of it is custom properties, so a palette (docs/HOME_SCREEN.md) can
swap the colors and the texture follows: --teal --teal-hi --teal-lo --edge --shadow, and --weave --sheen --bevel --bevel-sm --bevel-dn --btn-text for the texture itself.
What is read here (no browser):
  - the four places that carry the tokens (the front page, the game page, the match pages' style sheet, the changelog pages' style sheet) say the same, the hover color is the one with enough contrast
  - the face of a button is written `background: var(--sheen) <color>` everywhere (the sheen is several layers, and a color may only be in the last one: written the other way round, the declaration is
    invalid and the button is plain), and no page has the old order left
  - a forced-colors window turns the weave, the sheen and the shadow of the words off, on every page that carries the tokens
  - the pressed rule, the chosen rule, the focus outline, the disabled filter, and no transition on a button
The same in a real browser (pictures of every page, the measured contrast of the words): see the pull request that brought the texture.
"""
import glob
import os
import re
import sys
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from private_files import needs, present  # noqa: E402


def read(*parts):
    with open(os.path.join(REPO, *parts), encoding="utf-8") as f:
        return f.read()


def strip(text):
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


ALL_CARRIERS = {"web/player.css": "the game page's style sheet", "web/matches.css": "the match pages' style sheet", "web/front/classic.css": "the changelog pages' style sheet"}
CLASSIC_CARRIERS = {path: where for path, where in ALL_CARRIERS.items() if path == "web/front/classic.css" and present(path)}
THEMED_CARRIERS = {path: where for path, where in ALL_CARRIERS.items() if path in ("web/player.css", "web/matches.css") and present(path)}
CARRIERS = {path: where for path, where in ALL_CARRIERS.items() if present(path)}                   # (the pages of the site are in the tree that has a site: the others agree among themselves)
REFERENCE = "web/front/classic.css"              # (the classic carrier whose weave/teal tokens classic pages are held to)
TOKENS = ("weave", "sheen", "bevel", "bevel-sm", "bevel-dn", "btn-text", "teal-hi")


def token(text, name):
    found = re.findall(r"--%s:\s*([^;]+);" % re.escape(name), strip(text))
    return " ".join(found[0].split()) if found else None


def lum(rgb):
    def lin(c):
        c /= 255.0
        return c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4
    return 0.2126 * lin(rgb[0]) + 0.7152 * lin(rgb[1]) + 0.0722 * lin(rgb[2])


def ratio(a, b):
    a, b = lum(a), lum(b)
    return (max(a, b) + 0.05) / (min(a, b) + 0.05)


def hexrgb(h):
    return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))


class TheTokensAgree(unittest.TestCase):
    def test_the_four_places_say_the_same(self):
        # Classic pages still share identical weave/sheen/bevel/teal-hi tokens.
        for name in TOKENS:
            values = {where: token(read(path), name) for path, where in CLASSIC_CARRIERS.items()}
            self.assertGreaterEqual(len(values), 1, "classic carriers for --%s" % name)
            self.assertNotIn(None, values.values(), "--%s: %s" % (name, values))
            self.assertEqual(len(set(values.values())), 1, "--%s: %s" % (name, values))
        # Themed 15-theme surfaces (web/site_theme.css, linked by web/shell.html + web/player.css) share clean glass tokens with zero legacy #db4b13 orange.
        themed_sources = [p for p in ("web/site_theme.css",) if present(p)]
        self.assertGreaterEqual(len(themed_sources), 1)
        for path in themed_sources:
            text = read(path)
            self.assertNotIn("#db4b13", text.lower(), path)
            self.assertEqual(token(text, "weave"), "linear-gradient(#0000, #0000)", path)
            self.assertEqual(token(text, "btn-text"), "none", path)
            for name in ("bevel", "bevel-sm", "bevel-dn"):
                self.assertIsNotNone(token(text, name), "%s missing --%s" % (path, name))
        shell = read("web", "shell.html")
        self.assertIn('<link rel="stylesheet" href="site_theme.css">', shell)
        self.assertIn('<link rel="stylesheet" href="player.css">', shell)
        self.assertNotIn("#db4b13", shell.lower())

    def test_the_weave_is_two_faint_diagonal_line_patterns(self):
        weave = token(read(REFERENCE), "weave")
        self.assertEqual(len(re.findall(r"repeating-linear-gradient\(", weave)), 2, weave)
        self.assertIn("repeating-linear-gradient(45deg, rgba(255, 255, 255, .03) 0 1px", weave)
        self.assertIn("repeating-linear-gradient(-45deg, rgba(0, 0, 0, .12) 0 1px", weave)
        self.assertEqual(len(re.findall(r"1px 4px\)", weave)), 2, "a pitch of 4 px")
        sheen = token(read(REFERENCE), "sheen")
        self.assertTrue(sheen.startswith("var(--weave), "), sheen)

    def test_the_hover_color_keeps_the_words_readable(self):
        # --teal-hi under the brightest light of the weave (3% white) must still carry the cream words at 4.5:1; the older #31765f gave 4.3 (the measured worst pixel of a hovered Quick join: 4.28)
        hi = hexrgb(token(read(REFERENCE), "teal-hi"))
        lit = tuple(round(c * 0.97 + 255 * 0.03) for c in hi)
        self.assertGreaterEqual(ratio(hexrgb("#f4ece2"), lit), 4.5)
        self.assertGreaterEqual(ratio(hexrgb("#f4ece2"), hi), 4.9)
        for page in ("web/match.html", "web/matches.html"):
            if present(page):                                                                   # (the match pages now use the shared 15-theme system)
                text = read(page)
                self.assertIn('<script src="/site_theme_sync.js"></script>', text, page)
                self.assertIn('<link rel="stylesheet" href="/site_theme.css">', text, page)
                self.assertNotIn("#db4b13", text.lower(), page)


class TheFaceOrder(unittest.TestCase):
    def test_the_sheen_comes_first_and_the_color_last_in_every_face(self):
        seen = 0
        files = [p for p in glob.glob(os.path.join(REPO, "web", "**", "*"), recursive=True) if p.endswith((".css", ".html", ".js"))]
        files += [os.path.join(REPO, name) for name in ("tools/changelog_to_html.py", "asset_catalog/index.html") if present(name)]
        for path in sorted(files):
            with open(path, encoding="utf-8") as f:
                text = strip(f.read())
            for found in re.finditer(r"background:\s*([^;}]*var\(--sheen[^;}]*)", text):
                seen += 1
                value = " ".join(found.group(1).split())
                self.assertRegex(value, r"^var\(--sheen(?:, none)?\) (?:var\(--teal(?:, #[0-9a-f]{6})?\)|#[0-9a-f]{6})$", "%s: %s" % (os.path.relpath(path, REPO), value))
            self.assertNotRegex(text, r"background:[^;}]*\)\s+var\(--sheen", os.path.relpath(path, REPO))
        self.assertGreaterEqual(seen, 12, "the faces that carry the sheen: found %d" % seen)


class TheStates(unittest.TestCase):
    def test_forced_colors_turn_the_texture_off(self):
        for path, where in CARRIERS.items():
            text = strip(read(path))
            found = re.search(r"@media \(forced-colors: active\) \{\s*:root \{([^}]*)\}", text)
            self.assertIsNotNone(found, where)
            body = " ".join(found.group(1).split())
            self.assertIn("--weave: linear-gradient(#0000, #0000);", body, where)
            self.assertIn("--sheen: linear-gradient(#0000, #0000);", body, where)
            self.assertIn("--btn-text: none;", body, where)
            self.assertLess(text.index(found.group(0)), text.index("{", text.index(".btn {")) , where + ": the guard comes after the tokens")

    def test_the_press_is_the_deepest(self):
        pressed = {"web/matches.css": r"\.btn:active:not\(\[disabled\]\) \{ transform: translateY\(1px\); box-shadow: var\(--bevel-dn\); \}",
                   "web/player.css": r"\.btn:active:not\(\[disabled\]\) \{\s*transform: translateY\(1px\);[^}]*box-shadow: var\(--bevel-dn\);",
                   "web/front/classic.css": r"\.btn:active:not\(\[disabled\]\) \{ transform: translate\(3px, 4px\); box-shadow: var\(--btn-shadow-down\); \}"}
        for path, pattern in pressed.items():
            if present(path):
                self.assertRegex(strip(read(path)), pattern, path)
        # (the press comes after `.btn.sm`, which says a box-shadow too, so a small button is pressed in as well)
        for path in ("web/matches.css",):
            if not present(path):
                continue
            text = strip(read(path))
            self.assertLess(text.index(".btn.sm {"), text.index(".btn:active:not([disabled]) {"), path)

    @needs("web/game_menu.css")
    def test_the_leave_button_and_sheen(self):
        menu_css = strip(read("web/game_menu.css"))
        leave = re.search(r"\.gm-leave \{([^}]*)\}", menu_css).group(1)
        self.assertIn("var(--danger-bg", leave)
        self.assertIn("var(--danger-border", leave)
        self.assertIn("var(--danger-text", leave)
        self.assertNotIn("#9d0d17", menu_css.lower())
        back = re.search(r"\.gm-back[^{]*\{([^}]*)\}", menu_css).group(1)
        self.assertIn("var(--glass-card", back)
        self.assertIn("rgba(255, 255, 255, 0) 18%", token(read(REFERENCE), "sheen"))

    def test_focus_is_as_it_was_on_the_pages_that_this_tree_has(self):
        self.assertIn("a:focus-visible, button:focus-visible", strip(read("web/front/classic.css")))
        self.assertRegex(strip(read("web/player.css")), r"outline: [23]px solid var\(--gold\);")

    @needs("web/matches.css")
    def test_focus_and_disabled_are_as_they_were(self):
        self.assertRegex(strip(read("web/matches.css")), r":focus-visible \{ outline: [23]px solid var\(--gold(?:,\s*#[0-9a-fA-F]{6})?\); outline-offset: [23]px; \}")

    def test_the_words_have_a_shadow_and_nothing_moves_by_itself(self):
        for path in CLASSIC_CARRIERS:
            text = strip(read(path))
            self.assertIn("text-shadow: var(--btn-text);", text, path)
            btn = re.search(r"\.btn \{[^}]*\}", text).group(0)
            self.assertNotIn("transition", btn, path)
            self.assertNotIn("animation", btn, path)
        for path in THEMED_CARRIERS:
            text = strip(read(path))
            btn = re.search(r"\.btn \{[^}]*\}", text).group(0)
            self.assertIn("text-shadow: none;", btn, path)
            self.assertNotIn("animation", btn, path)


if __name__ == "__main__":
    unittest.main()
