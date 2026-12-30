#!/usr/bin/env python3
"""The countdown's Fullscreen button (protocol 21; run by ./run_tests.sh --fast and by the CI). The game's countdown card (src/ants_app/hud.cpp, countdown_card.hpp) leaves a place for a Fullscreen
button, and the page lays a real button over it (web/countdown_button.js, called by web/shell.html), because a browser grants fullscreen only to the click of a real button. What the page can say
about it without a browser is checked:

  - the page: loads the script before the page's own code, calls it once with the pieces of the page that it needs, and has no button of its own (the script makes it, a child of the stage, not of the
    picture's box: it is not the game's touch, and it goes with the stage into the browser's fullscreen);
  - the script: RUNS with fakes for the page (node, when it is installed: tests/scripts/web_countdown_check.js): shown only while the game says that a countdown runs, over the game's place, kept inside
    the picture, one request for fullscreen per click, hidden in fullscreen, and the poll;
  - the exports: the page reads only the game's `_ants_probe`, whose codes 60 - 69 (the seconds left, the button's place, the lines of the chat log, the card's level, its bottom, the bottom of what is above the button, its width) the game answers;
  - the browser check (tests/scripts/web_countdown_check.py, opt-in: tests/scripts/test_web_countdown.sh): its command line and its skip without a page.
"""
import os
import re
import shutil
import subprocess
import sys
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from private_files import needs  # noqa: E402
SHELL = os.path.join(REPO, "web", "shell.html")
VIEWPORT = os.path.join(REPO, "web", "player_viewport.js")
SCRIPT = os.path.join(REPO, "web", "countdown_button.js")
CHECK_JS = os.path.join(REPO, "tests", "scripts", "web_countdown_check.js")
BROWSER_CHECK = os.path.join(REPO, "tests", "scripts", "web_countdown_check.py")
BROWSER_RUNNER = os.path.join(REPO, "tests", "scripts", "test_web_countdown.sh")
APPLICATION = os.path.join(REPO, "src", "ants_app", "application.cpp")


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


class ThePage(unittest.TestCase):
    def setUp(self):
        self.page = read(SHELL)
        self.viewport = read(VIEWPORT)

    def test_the_script_is_loaded_before_the_pages_own_code_and_called_once(self):
        self.assertEqual(len(re.findall(r'<script src="countdown_button\.js"></script>', self.page)), 1)
        self.assertEqual(len(re.findall(r"AntsCountdown\.forPage\(", self.viewport)), 1)
        self.assertLess(self.page.index('src="countdown_button.js"'), self.page.index('src="player_viewport.js"'))
        self.assertLess(self.page.index('src="countdown_button.js"'), self.page.index('src="player_boot.js"'))

    def test_the_page_has_no_button_of_its_own_the_script_makes_it_in_the_stage(self):
        self.assertNotIn("countdown-fs", self.page, "the button, its look and its place are the script's: the page only calls it")
        start = self.viewport.index("AntsCountdown.forPage(")
        call = self.viewport[start:self.viewport.index("});", start) + 3]
        for part in ("stage: stageElement", "canvas: canvas", "isFullscreen: isFullscreen", "enter: enterFullscreen", "isReadyToPlay"):
            self.assertIn(part, call)
        stage = self.page[self.page.index('<div id="game-stage"'):self.page.index('<div class="name-modal" id="name-step"')]
        self.assertIn('id="pseudo-exit"', stage)
        self.assertNotIn("countdown", stage)

    def test_only_the_probe_of_the_game_is_used(self):
        start = self.viewport.index("AntsCountdown.forPage(")
        call = self.viewport[start:self.viewport.index("});", start) + 3]
        self.assertEqual(set(re.findall(r"Module\.(_\w+)", call)), {"_ants_probe"})

    def test_a_click_on_the_game_captures_pointer_lock_immediately_during_countdown(self):
        # Clicking the canvas during the pre-match countdown captures pointer lock immediately so players can edge-scroll/look around right away;
        # clicking the DOM #countdown-fs button still works cleanly both before lock (separate DOM element) and while locked (forwarded via forwardLockedMouseEvent).
        self.assertIn("Module._ants_probe(60) >= 0", self.viewport)
        start = self.viewport.index("canvas.addEventListener('mousedown', function (e) {")
        handler = self.viewport[start:self.viewport.index("}, true);", start)]
        self.assertIn("Module._ants_match_running() === 1", handler)
        self.assertNotIn("!isInCountdown()", handler, "clicking the canvas during countdown must capture pointer lock immediately")
        self.assertIn("if (!isStageFullscreen() && !inMatch && !ANTS_REPLAY_MODE) return;", handler, "the browser's fullscreen takes the lock as ever")
        req_start = self.viewport.index("function requestLock(startAt) {")
        req_body = self.viewport[req_start:self.viewport.index("\n}", req_start)]
        self.assertNotIn("isInCountdown()", req_body, "requestLock must not reject during countdown")
        self.assertIn("isOverlayModalOpen()", req_body, "overlay modals still prevent pointer lock")
        fwd_start = self.viewport.index("function forwardLockedMouseEvent(e) {")
        fwd_body = self.viewport[fwd_start:self.viewport.index("\n}", fwd_start)]
        self.assertIn("document.getElementById('countdown-fs')", fwd_body, "a locked click over #countdown-fs still triggers fullscreen")
        self.assertIn("enterFullscreen();", fwd_body)

    def test_the_web_build_carries_the_script(self):
        self.assertIn('web/countdown_button.js" "${DIST_DIR}/"', read(os.path.join(REPO, "scripts/build_web.sh")))

    @needs("Dockerfile", ".github/workflows/ci.yml")
    def test_the_image_carries_the_script(self):
        dockerfile = re.sub(r"\\\r?\n", " ", read(os.path.join(REPO, "Dockerfile")))
        self.assertIn("COPY --from=web-stage /src/web_stage/html/ /usr/share/nginx/html/", dockerfile)
        stage_part = dockerfile[dockerfile.index("AS web-stage"):dockerfile.index("AS runner")]
        staged = [tok for cmd in stage_part.split("&&") if cmd.strip().startswith("cp -a ") and cmd.strip().split()[-1] == "/src/web_stage/html/" for tok in cmd.strip().split()[2:-1]]
        self.assertIn("/src/web/countdown_button.js", staged)
        self.assertIn("countdown_button.js changelog.html", read(os.path.join(REPO, ".github", "workflows", "ci.yml")))


class TheScript(unittest.TestCase):
    def setUp(self):
        self.script = read(SCRIPT)

    def test_it_makes_one_button_with_the_id_the_browser_check_knows(self):
        self.assertEqual(len(re.findall(r"createElement\(", self.script)), 1)
        self.assertIn("button.id = 'countdown-fs'", self.script)
        self.assertIn("page.stage.appendChild(button)", self.script)

    def test_the_click_is_the_headers_fullscreen_and_the_page_is_asked_before(self):
        self.assertIn("page.enter()", self.script)
        self.assertIn("page.isFullscreen()", self.script)

    def test_the_script_listens_to_nothing_but_the_button(self):
        self.assertEqual([m for m in re.findall(r"(\w+)\.addEventListener\(", self.script)], ["button"])

    def test_the_game_answers_the_probes_the_script_reads(self):
        source = read(APPLICATION)
        for code in range(60, 70):
            self.assertRegex(source, r"case %d:[^\n]*countdown_probe\(what\)" % code)
        net = read(os.path.join(REPO, "src", "ants_app", "application_net.cpp"))
        for code in range(60, 70):
            self.assertRegex(net, r"case %d: return " % code)
        for code in (60, 61, 62, 63, 64, 66, 67, 68, 69):
            self.assertRegex(self.script, r"ask\(%d\)" % code)


@unittest.skipUnless(shutil.which("node"), "node is not installed: the page's code for the countdown's button was NOT run (tests/scripts/web_countdown_check.js)")
class ThePagesOwnCode(unittest.TestCase):
    def test_the_button_with_fakes_for_the_page(self):
        done = subprocess.run([shutil.which("node"), CHECK_JS, SCRIPT], capture_output=True, text=True, timeout=120)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("0 failures", done.stdout)


@needs("tests/scripts/web_countdown_check.py", "tests/scripts/test_web_countdown.sh")          # (the check starts a game server: it is a part of the site's tree)
class TheBrowserCheck(unittest.TestCase):
    def test_a_missing_page_address_is_status_2(self):
        done = subprocess.run([sys.executable, BROWSER_CHECK], capture_output=True, text=True, timeout=60)
        self.assertEqual(done.returncode, 2, done.stdout + done.stderr)

    def test_the_runner_says_skip_without_a_page(self):
        env = dict(os.environ)
        env.pop("ANTS_WEB_URL", None)
        runner = os.path.relpath(BROWSER_RUNNER, REPO).replace(os.sep, "/")
        done = subprocess.run(["bash", runner], capture_output=True, text=True, timeout=60, env=env, cwd=REPO)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("SKIP", done.stdout)

    def test_the_check_names_its_probes_and_its_page(self):
        text = read(BROWSER_CHECK)
        for part in ("Module._ants_probe(60)", "Module._ants_probe(65)", "countdown-fs", "countdown_seconds"):
            self.assertIn(part, text)


if __name__ == "__main__":
    unittest.main()
