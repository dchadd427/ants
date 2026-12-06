#!/usr/bin/env python3
"""Every page of the site is in the Classic look of the front page (run by ./run_tests.sh --fast and by the CI).

The site's pages are found, not listed: the html files of web/ (the front page and the game page: the Dockerfile copies the folder, the image serves them at "/", /lobby.html, /index.html and
/play), every html file of asset_catalog/ (Sprites and sounds, copied whole), and the page that the Dockerfile generates from the changelog with tools/changelog_to_html.py (built
here the way the image builds it). A page is in the Classic look when it links the shared stylesheet, /front/classic.css, or, for the two pages that keep an inline copy of it
(lobby.html and shell.html), defines the same colors as that stylesheet. A page that is not fails the test by name, so that a new page, or an old one that is redone, cannot be
forgotten when the look moves on.

  - PENDING names the pages that are known not to be there yet. The test needs them to stay that way: when one is restyled the test fails and says to remove it from the list.
  - the colors of the inline copies are the stylesheet's (the three places cannot drift apart)
  - everything a Classic page loads from /front/ is in web/front/ (and so in the image)
  - the checks themselves are tried on made-up pages, one in the old look and one in the new
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
FRONT = os.path.join(REPO, "web", "front")

# Pages that are not in the Classic look yet. A line is removed when the branch that restyles that page is merged (this test then says so).
PENDING = {
}

# Pages migrated to the shared 15-theme system (/site_theme_sync.js + /site_theme.css, or inline 15-theme tokens on web/shell.html) with zero legacy #db4b13 orange.
THEMED = {
    "web/404.html",
    "web/50x.html",
    "web/admin.html",
    "web/legal.html",
    "web/mapmaker.html",
    "web/match.html",
    "web/matches.html",
    "web/shell.html",
}

# The colors that a page must share with the stylesheet to be in the look without linking it (the names of the front page's own :root).
TOKENS = ("clay", "ink", "teal", "teal-hi", "teal-lo", "edge", "cream", "inset", "frame", "frame-hi", "frame-lo", "shadow", "gold", "bad-bg", "bad-ink", "bad-edge")
LINK = re.compile(r'<link\b(?=[^>]*\brel="stylesheet")(?=[^>]*\bhref="/front/classic\.css")[^>]*>')
THEME_CSS_LINK = re.compile(r'<link\b(?=[^>]*\brel="stylesheet")(?=[^>]*\bhref="/site_theme\.css")[^>]*>')
THEME_SYNC_SCRIPT = re.compile(r'<script\b[^>]*\bsrc="/site_theme_sync\.js"[^>]*>')
LEGACY_HEX = ("#db4b13", "#9d0d17", "#2b5f43")


def read(*parts):
    with open(os.path.join(REPO, *parts), encoding="utf-8") as f:
        return f.read()


def tokens_of(css):
    """{name: value} of the colors that a stylesheet or a page's inline style defines ("--clay: #db4b13;")."""
    return {m.group(1): m.group(2).lower() for m in re.finditer(r"--([a-z-]+):\s*(#[0-9a-fA-F]{6})\s*;", css)}


def is_themed(page, name=""):
    """(True, how) when a 15-theme migrated page obeys the new theme contract (zero legacy orange, synced 15-theme tokens), else (False, why)."""
    clean = re.sub(r"<!--.*?-->", "", page, flags=re.S)
    low = clean.lower()
    for bad in LEGACY_HEX:
        if bad in low:
            return False, "still contains legacy color %s" % bad
    sync_js = read("web", "site_theme_sync.js")
    theme_ids = re.findall(r"'([a-z]+-[a-z]+)':\s*\{", sync_js)
    if len(theme_ids) != 15:
        return False, "web/site_theme_sync.js defines %d themes instead of 15" % len(theme_ids)
    if name == "web/shell.html":
        missing_css = [tid for tid in theme_ids if ('[data-theme="%s"]' % tid) not in clean]
        missing_js = [tid for tid in theme_ids if ("'%s':" % tid) not in clean]
        if missing_css or missing_js:
            return False, "inline 15-theme shell is missing themes (css=%s js=%s)" % (missing_css[:3], missing_js[:3])
        return True, "it carries all 15 inline themes with zero legacy orange"
    if not THEME_SYNC_SCRIPT.search(clean):
        return False, "missing <script src=\"/site_theme_sync.js\">"
    if not THEME_CSS_LINK.search(clean):
        return False, "missing <link rel=\"stylesheet\" href=\"/site_theme.css\">"
    return True, "it links /site_theme_sync.js and /site_theme.css with zero legacy orange"


def is_classic(page):
    """(True, how) when the page links the shared stylesheet or carries all of its colors, else (False, why)."""
    page = re.sub(r"<!--.*?-->", "", page, flags=re.S)                    # (a link in a comment is no link)
    if LINK.search(page):
        return True, "it links /front/classic.css"
    own = tokens_of("\n".join(re.findall(r"<style\b[^>]*>(.*?)</style>", page, re.S)))
    shared = tokens_of(read("web", "front", "classic.css"))
    missing = [t for t in TOKENS if own.get(t) != shared[t]]
    if not missing:
        return True, "it carries the colors of the stylesheet"
    return False, "it neither links /front/classic.css nor carries its colors (missing or different: %s)" % ", ".join(missing[:6])


def generated_pages():
    """{page name: text}: the page that the Dockerfile builds from the changelog, made here with the same tool and the same arguments."""
    dockerfile = read("Dockerfile")
    calls = re.findall(r"python3 changelog_to_html\.py (\S+) (\S+\.html)", dockerfile)
    pages = {}
    with tempfile.TemporaryDirectory() as tmp:
        for source, target in calls:
            if source != "CHANGELOG.md":
                raise AssertionError("the Dockerfile builds a page from %s: this test does not know where that file is" % source)
            args = [sys.executable, os.path.join(REPO, "tools", "changelog_to_html.py"), os.path.join(REPO, source), os.path.join(tmp, target), "--version", "v0.0.0", "--build-id", "0000000"]
            done = subprocess.run(args, capture_output=True, text=True)
            if done.returncode != 0:
                raise AssertionError("tools/changelog_to_html.py failed for %s: %s" % (source, done.stderr))
            with open(os.path.join(tmp, target), encoding="utf-8") as f:
                pages[target + " (generated from " + source + ")"] = f.read()
    return pages


def site_pages():
    pages = {}
    for folder in ("web", "asset_catalog"):
        for root, _, files in os.walk(os.path.join(REPO, folder)):
            for name in files:
                if name.endswith((".html", ".htm")):
                    path = os.path.join(root, name)
                    with open(path, encoding="utf-8") as f:
                        pages[os.path.relpath(path, REPO).replace(os.sep, "/")] = f.read()
    pages.update(generated_pages())
    return pages


PAGES = None


def pages():
    global PAGES
    if PAGES is None:
        PAGES = site_pages()
    return PAGES


class TheSitesPages(unittest.TestCase):
    def test_the_pages_are_the_ones_that_the_image_serves(self):
        found = sorted(pages())
        self.assertEqual(found, ["asset_catalog/index.html", "changelog.html (generated from CHANGELOG.md)", "web/404.html", "web/50x.html", "web/admin.html", "web/legal.html", "web/lobby.html", "web/map_pages/page.html", "web/mapmaker.html", "web/match.html", "web/matches.html", "web/shell.html"],
                         "the site has a page that this list does not name (or lost one): a new page needs the Classic look too (link /front/classic.css), then name it here")

    def test_every_page_is_in_the_classic_look_but_the_pending_ones(self):
        for name, page in sorted(pages().items()):
            if name in PENDING:
                continue
            if name in THEMED:
                ok, why = is_themed(page, name)
                self.assertTrue(ok, "%s breaks the 15-theme contract: %s" % (name, why))
                continue
            ok, why = is_classic(page)
            self.assertTrue(ok, "%s is not in the Classic look: %s. Link /front/classic.css (see web/front/classic.css), or add the page to PENDING with the reason." % (name, why))

    def test_a_pending_page_is_still_pending(self):
        for name, reason in PENDING.items():
            self.assertIn(name, pages(), "%s is in PENDING but is not a page of the site any more: remove it" % name)
            ok, why = is_classic(pages()[name])
            self.assertFalse(ok, "%s is in the Classic look now (%s): remove it from PENDING in tests/scripts/test_web_pages_classic.py (%s)" % (name, why, reason))


class TheReleasePlates(unittest.TestCase):
    def test_a_release_plate_has_the_corners_and_the_sheen_of_the_buttons(self):
        # "v0.8.1" on a changelog page is a teal plate with the buttons' bevel: it is cut and lit like them (requested on 2026-10-05: a little more round, less flat)
        classic = re.sub(r"/\*.*?\*/", "", read("web", "front", "classic.css"), flags=re.S)
        button = re.search(r"\.btn, \.banner \{([^}]*)\}", classic).group(1)
        radius = re.search(r"border-radius: (\d+px);", button).group(1)
        face = re.search(r"background: ([^;]+);", button).group(1)
        self.assertEqual(face, "var(--sheen) var(--teal)")       # (the color goes last: the sheen is several layers, and a color may only be in the last)
        found = 0
        for name, page in sorted(pages().items()):
            if "generated" not in name:
                continue
            plate = re.search(r"\.rel \{([^}]*)\}", page)
            self.assertIsNotNone(plate, name)
            self.assertIn("border-radius: " + radius + ";", plate.group(1), name)
            self.assertIn("background: " + face.replace("var(--sheen)", "var(--sheen, none)") + ";", plate.group(1), name)       # (the plate takes the token from the style sheet: flat teal, not transparent, with an older one)
            found += 1
        self.assertEqual(found, 1)


class TheInlineCopies(unittest.TestCase):
    def test_the_front_pages_colors_are_the_stylesheets(self):
        shared = tokens_of(read("web", "front", "classic.css"))
        lobby = read("web", "lobby.html")
        own = tokens_of(lobby[:lobby.index("</style>")])
        for name in TOKENS:
            self.assertEqual(own.get(name), shared[name], "--%s of web/lobby.html is not the stylesheet's" % name)

    def test_a_page_that_links_the_stylesheet_does_not_make_colors_of_its_own(self):
        shared = tokens_of(read("web", "front", "classic.css"))
        for name, page in sorted(pages().items()):
            if not LINK.search(page):
                continue
            own = tokens_of("\n".join(re.findall(r"<style\b[^>]*>(.*?)</style>", page, re.S)))
            for token, value in own.items():
                if token in shared:
                    self.assertEqual(value, shared[token], "%s redefines --%s: the colors are the stylesheet's" % (name, token))


class TheFilesOfTheLook(unittest.TestCase):
    def test_everything_a_classic_page_loads_from_front_is_in_the_folder(self):
        in_folder = set(os.listdir(FRONT))
        for name, page in sorted(pages().items()):
            if name in PENDING or not LINK.search(page):
                continue
            wanted = set(re.findall(r'(?:href|src)="/front/([^"?#]+)"', page))
            self.assertTrue({"classic.css"} <= wanted, name)
            self.assertEqual(wanted - in_folder, set(), "%s loads files that web/front/ does not have" % name)


class TheCheckItself(unittest.TestCase):
    OLD = '<!DOCTYPE html><html><head><title>x</title><style>:root { --bg:#121513; --panel:#1c231e; --green:#48b870; --gold:#e6b830; }</style></head><body><h1>x</h1></body></html>'
    NEW = '<!DOCTYPE html><html><head><title>x</title><link rel="stylesheet" href="/front/classic.css"></head><body></body></html>'
    NEW_REVERSED = '<!DOCTYPE html><html><head><link href="/front/classic.css" rel="stylesheet"></head><body></body></html>'

    def test_a_page_in_the_old_look_fails_and_says_why(self):
        ok, why = is_classic(self.OLD)
        self.assertFalse(ok)
        self.assertIn("clay", why)

    def test_a_page_that_links_the_stylesheet_passes_in_either_order_of_the_attributes(self):
        self.assertTrue(is_classic(self.NEW)[0])
        self.assertTrue(is_classic(self.NEW_REVERSED)[0])

    def test_a_page_that_names_the_stylesheet_in_a_comment_or_with_another_address_fails(self):
        self.assertFalse(is_classic('<!-- <link rel="stylesheet" href="/front/classic.css"> --><link rel="preload" href="/front/classic.css" as="style">')[0])
        self.assertFalse(is_classic('<link rel="stylesheet" href="/front/classic2.css">')[0])
        self.assertFalse(is_classic('<link rel="stylesheet" href="https://example.com/front/classic.css">')[0])

    def test_a_page_with_the_colors_but_one_changed_fails(self):
        shared = tokens_of(read("web", "front", "classic.css"))
        root = " ".join("--%s: %s;" % (t, shared[t]) for t in TOKENS)
        self.assertTrue(is_classic("<style>:root { %s }</style>" % root)[0])
        self.assertFalse(is_classic("<style>:root { %s }</style>" % root.replace(shared["gold"], "#e6b830"))[0])

    def test_the_15_theme_check_catches_missing_sync_css_or_legacy_orange(self):
        good = '<!DOCTYPE html><html><head><script src="/site_theme_sync.js"></script><link rel="stylesheet" href="/site_theme.css"></head><body></body></html>'
        self.assertTrue(is_themed(good, "web/legal.html")[0])
        self.assertFalse(is_themed(good.replace("/site_theme_sync.js", "/other.js"), "web/legal.html")[0])
        self.assertFalse(is_themed(good.replace("/site_theme.css", "/other.css"), "web/legal.html")[0])
        self.assertFalse(is_themed(good + "<style>body { background: #db4b13; }</style>", "web/legal.html")[0])


class TheThemeSyncScript(unittest.TestCase):
    def test_site_theme_sync_is_csp_safe_and_handles_query_and_postmessage(self):
        src = read("web", "site_theme_sync.js")
        for bad in ("eval(", "new Function", ".innerHTML", "document.write", "insertAdjacentHTML", "setAttribute('style'", 'setAttribute("style"'):
            self.assertNotIn(bad, src, bad)
        theme_ids = re.findall(r"'([a-z]+-[a-z]+)':\s*\{", src)
        self.assertEqual(len(theme_ids), 15)
        css = read("web", "site_theme.css")
        for tid in theme_ids:
            self.assertIn('[data-theme="%s"]' % tid, css, tid)
        node = shutil.which("node")
        if not node:
            return
        check = r"""
const fs = require('fs'), vm = require('vm');
const code = fs.readFileSync(process.argv[1], 'utf8');
function run(search, stored) {
  const listeners = {}, meta = { content: '' };
  const doc = { documentElement: { dataset: {} }, querySelector: (s) => s === 'meta[name="theme-color"]' ? { setAttribute: (k, v) => { if (k === 'content') meta.content = v; } } : null };
  const parentWin = {}, win = { location: { search }, localStorage: { getItem: () => stored }, addEventListener: (ev, fn) => { listeners[ev] = fn; }, parent: parentWin, opener: null };
  vm.runInNewContext(code, { window: win, document: doc, URLSearchParams });
  return { doc, meta, listeners, parentWin };
}
let e = run('?theme=sunlit-sandstone', JSON.stringify({ theme: 'crimson-swarm' }));
if (e.doc.documentElement.dataset.theme !== 'sunlit-sandstone' || e.doc.documentElement.dataset.themeMode !== 'light' || e.meta.content !== '#f5efe2') process.exit(1);
e = run('?theme=__proto__', JSON.stringify({ theme: 'emerald-canopy' }));
if (e.doc.documentElement.dataset.theme !== 'emerald-canopy' || e.doc.documentElement.dataset.themeMode !== 'dark') process.exit(2);
e.listeners.message({ source: e.parentWin, data: { type: 'ants-theme', theme: 'lavender-mist' } });
if (e.doc.documentElement.dataset.theme !== 'lavender-mist' || e.doc.documentElement.dataset.themeMode !== 'light' || e.meta.content !== '#f6f3fb') process.exit(3);
e.listeners.message({ source: e.parentWin, data: { type: 'ants-theme', theme: 'constructor' } });
if (e.doc.documentElement.dataset.theme !== 'lavender-mist') process.exit(4);
e.listeners.message({ source: {}, data: { type: 'ants-theme', theme: 'neon-cyber' } });
if (e.doc.documentElement.dataset.theme !== 'lavender-mist') process.exit(5);
"""
        done = subprocess.run([node, "-e", check, os.path.join(REPO, "web", "site_theme_sync.js")], capture_output=True, text=True, timeout=30)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)


if __name__ == "__main__":
    unittest.main()
