#!/usr/bin/env python3
"""The game's sound after the page was away (web/player_boot.js, "Web Audio autoplay unlock"; docs/PLAY_IN_BROWSER.md; run by ./run_tests.sh --fast and by the CI).

A browser may stop the page's Web Audio context while the tab is hidden or the window minimised. tests/scripts/web_audio_unlock_check.js runs the page's own block (between ANTS_UNLOCK_BEGIN and
ANTS_UNLOCK_END) on a page of fakes: a stopped context is resumed when the page is shown again, a hidden page or a running or closed context is left alone, a refused resume is made by the next press.
"""
import os
import shutil
import subprocess
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CHECK = os.path.join(REPO, "tests", "scripts", "web_audio_unlock_check.js")
NODE = shutil.which("node")


@unittest.skipUnless(NODE, "node is not installed: the game page's sound after a hidden tab was NOT run (tests/scripts/web_audio_unlock_check.js)")
class TheCodeRuns(unittest.TestCase):
    def test_the_sound_is_resumed_when_the_page_is_shown_again(self):
        done = subprocess.run([NODE, CHECK, os.path.join(REPO, "web", "player_boot.js")], capture_output=True, text=True, timeout=120, cwd=REPO)
        self.assertEqual(done.returncode, 0, done.stdout[-4000:] + done.stderr[-2000:])
        self.assertRegex(done.stdout, r"audio_unlock: \d+ checks, 0 failed")


if __name__ == "__main__":
    unittest.main()
