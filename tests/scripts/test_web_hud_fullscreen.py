#!/usr/bin/env python3
"""The HUD's Fullscreen button on the web page (run by ./run_tests.sh --fast and by the CI). The game draws the button right of Quit and the page does the fullscreen (web/hud_fullscreen.js, called by
web/shell.html), because a browser grants fullscreen only inside the handler of a real click. What the page can say about it without a browser is checked:

  - the page: loads the script before its own code and calls it once with the pieces of the page that it needs (the stage, the page's own enter and leave, and the game's probe and export);
  - the script: RUNS with fakes for the page (node, when it is installed: tests/scripts/web_hud_fullscreen_check.js): one click on the stage, the game's own pointer decides, one request per click, the
    page's own enter and leave, the game told whoever changes the fullscreen;
  - the game: answers the probes 70 - 76 and takes the page's fullscreen (src/ants_app/application.cpp);
  - the image and the pages that the web build writes carry the script.
"""
import os
import re
import shutil
import subprocess
import sys
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SHELL = os.path.join(REPO, "web", "shell.html")
SCRIPT = os.path.join(REPO, "web", "hud_fullscreen.js")
CHECK_JS = os.path.join(REPO, "tests", "scripts", "web_hud_fullscreen_check.js")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from private_files import needs  # noqa: E402


def read(*path):
    with open(os.path.join(REPO, *path), encoding="utf-8") as f:
        return f.read()


class ThePage(unittest.TestCase):
    def setUp(self):
        self.page = read("web", "shell.html")
        self.viewport = read("web", "player_viewport.js")

    def test_the_script_is_loaded_before_the_pages_own_code_and_called_once(self):
        self.assertEqual(len(re.findall(r'<script src="hud_fullscreen\.js"></script>', self.page)), 1)
        self.assertEqual(len(re.findall(r"AntsHudFullscreen\.forPage\(", self.viewport)), 1)
        self.assertLess(self.page.index('src="hud_fullscreen.js"'), self.page.index('src="player_viewport.js"'))
        self.assertLess(self.page.index('src="hud_fullscreen.js"'), self.page.index('src="player_boot.js"'))

    def test_the_call_gives_the_pages_own_fullscreen_and_the_games_two_functions(self):
        start = self.viewport.index("AntsHudFullscreen.forPage(")
        call = self.viewport[start:self.viewport.index("});", start) + 3]
        for part in ("stage: stageElement", "isFullscreen: isFullscreen", "enter: enterFullscreen", "leave: leaveFullscreen", "ready: function () { return isReadyToPlay; }"):
            self.assertIn(part, call)
        self.assertEqual(set(re.findall(r"Module\.(_\w+)", call)), {"_ants_probe", "_ants_set_page_fullscreen"})

    def test_the_game_answers_the_probes_and_takes_the_pages_fullscreen(self):
        source = read("src", "ants_app", "application.cpp")
        self.assertRegex(source, r"case 70: case 71: case 72: case 73: case 74: case 75: case 76: return g_web_app->hud_probe\(what\);")
        self.assertIn("ants_set_page_fullscreen(int on)", source)
        net = read("src", "ants_app", "application_net.cpp")
        for code in range(70, 77):
            self.assertRegex(net, r"case %d: return " % code)

    def test_the_web_build_carries_the_script(self):
        self.assertIn('web/hud_fullscreen.js" "${DIST_DIR}/"', read("scripts/build_web.sh"))

    @needs("Dockerfile", ".github/workflows/ci.yml")
    def test_the_image_carries_the_script(self):
        dockerfile = re.sub(r"\\\r?\n", " ", read("Dockerfile"))
        self.assertIn("COPY --from=web-stage /src/web_stage/html/ /usr/share/nginx/html/", dockerfile)
        stage_part = dockerfile[dockerfile.index("AS web-stage"):dockerfile.index("AS runner")]
        staged = [tok for cmd in stage_part.split("&&") if cmd.strip().startswith("cp -a ") and cmd.strip().split()[-1] == "/src/web_stage/html/" for tok in cmd.strip().split()[2:-1]]
        self.assertIn("/src/web/hud_fullscreen.js", staged)
        self.assertIn("hud_fullscreen.js wake_lock.js", read(".github", "workflows", "ci.yml"))


@unittest.skipUnless(shutil.which("node"), "node is not installed: the page's code for the HUD's Fullscreen button was NOT run (tests/scripts/web_hud_fullscreen_check.js)")
class ThePagesOwnCode(unittest.TestCase):
    def test_the_button_with_fakes_for_the_page(self):
        done = subprocess.run([shutil.which("node"), CHECK_JS, SCRIPT], capture_output=True, text=True, timeout=120)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("0 failures", done.stdout)


class EmscriptenFullscreenNoop(unittest.TestCase):
    """Web fullscreen is page-owned on #game-stage (web/player_viewport.js). SDL3's Emscripten backend
    unconditionally calls emscripten_exit_fullscreen() on SDL_EVENT_WINDOW_SHOWN (window creation and
    visibilitychange) and emscripten_request_fullscreen_strategy() on #canvas when restoring pending
    fullscreen flags (#737). src/ants_app/emscripten_fullscreen_noop.js overrides those HTML5 library
    hooks at link time so the page never loses or yields #game-stage fullscreen."""

    NOOP_JS = os.path.join(REPO, "src", "ants_app", "emscripten_fullscreen_noop.js")

    def test_cmake_wires_js_library_and_link_depends_under_emscripten(self):
        self.assertTrue(os.path.isfile(self.NOOP_JS), self.NOOP_JS)
        cmake = read("src", "ants_app", "CMakeLists.txt")
        block = re.search(
            r"if\(EMSCRIPTEN\)\s*\n(?:(?!endif\(\)).)*?emscripten_fullscreen_noop\.js(?:(?!endif\(\)).)*?endif\(\)",
            cmake,
            re.S,
        )
        self.assertIsNotNone(block, "emscripten_fullscreen_noop.js must be configured inside if(EMSCRIPTEN)")
        text = block.group(0)
        self.assertIn("--js-library=${CMAKE_CURRENT_SOURCE_DIR}/emscripten_fullscreen_noop.js", text)
        self.assertIn("LINK_DEPENDS", text)

    def test_no_cpp_source_calls_emscripten_fullscreen_directly(self):
        for root, _, names in os.walk(os.path.join(REPO, "src")):
            for name in names:
                if not name.endswith((".c", ".cc", ".cpp", ".h", ".hpp")):
                    continue
                path = os.path.join(root, name)
                with open(path, encoding="utf-8") as f:
                    body = f.read()
                self.assertNotRegex(body, r"\bemscripten_(?:exit|request)_fullscreen\w*\s*\(", path)

    @unittest.skipUnless(shutil.which("node"), "node is not installed")
    def test_noop_library_returns_safe_codes_without_touching_dom(self):
        script = (
            "const fs = require('fs'), vm = require('vm');\n"
            "let registered = null, domTouched = false;\n"
            "const ctx = {\n"
            "  addToLibrary: (obj) => { registered = obj; },\n"
            "  document: {\n"
            "    fullscreenElement: { id: 'game-stage' },\n"
            "    exitFullscreen: () => { domTouched = true; throw new Error('exitFullscreen called'); },\n"
            "  },\n"
            "};\n"
            "vm.runInNewContext(fs.readFileSync(process.argv[1], 'utf8'), ctx);\n"
            "if (!registered) throw new Error('addToLibrary was not called');\n"
            "const checks = [\n"
            "  ['emscripten_exit_fullscreen', 0],\n"
            "  ['emscripten_request_fullscreen', -1],\n"
            "  ['emscripten_request_fullscreen_strategy', -1],\n"
            "];\n"
            "for (const [name, expected] of checks) {\n"
            "  if (typeof registered[name] !== 'function') throw new Error('missing ' + name);\n"
            "  if (!Array.isArray(registered[name + '__deps']) || registered[name + '__deps'].length !== 0) {\n"
            "    throw new Error('expected empty __deps for ' + name);\n"
            "  }\n"
            "  const rc = registered[name]('#canvas', 1, 0);\n"
            "  if (rc !== expected) throw new Error(name + ' returned ' + rc + ', expected ' + expected);\n"
            "}\n"
            "if (domTouched) throw new Error('DOM fullscreen API was touched');\n"
            "console.log('emscripten_fullscreen_noop OK');\n"
        )
        done = subprocess.run([shutil.which("node"), "-e", script, self.NOOP_JS], capture_output=True, text=True, timeout=60)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("emscripten_fullscreen_noop OK", done.stdout)


if __name__ == "__main__":
    unittest.main()
