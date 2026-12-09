#!/usr/bin/env python3
"""Tests for the web player leave-game warning modal and beforeunload guard (web/player_leave.js)."""
import os
import shutil
import subprocess
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
NODE = shutil.which("node")
CHECK = os.path.join(REPO, "tests", "scripts", "web_player_leave_check.js")


def read(*parts):
    with open(os.path.join(REPO, *parts), encoding="utf-8") as f:
        return f.read()


class PlayerLeaveWiring(unittest.TestCase):
    def test_shell_loads_player_leave_and_marks_guarded_nav_links(self):
        shell = read("web", "shell.html")
        self.assertIn('<script src="player_leave.js"></script>', shell)
        for nav_id in ('id="brandHome"', 'id="tabLobbies"', 'id="tabHistory"', 'id="tabMapMaker"'):
            self.assertIn(nav_id, shell)
        for removed_id in ('id="btnPlay"', 'id="tutorialNavPill"', 'id="btnNavTutorial"'):
            self.assertNotIn(removed_id, shell)
        self.assertIn('data-nav-href="/"', shell)
        self.assertIn('data-nav-href="/?view=history"', shell)
        # Non-navigation controls must not carry data-nav-href
        self.assertNotIn('id="btnOpenSettings" data-nav-href', shell)
        self.assertNotIn('id="fullscreen-btn" data-nav-href', shell)

    def test_beforeunload_never_calls_leave_match(self):
        src = read("web", "player_leave.js")
        self.assertIn("addEventListener('beforeunload'", src)
        beforeunload_block = src[src.index("addEventListener('beforeunload'"):]
        self.assertNotIn("antsLeaveMatch", beforeunload_block)
        self.assertNotIn("_ants_leave_match", beforeunload_block)


@unittest.skipUnless(NODE, "node is not installed")
class PlayerLeaveBehavior(unittest.TestCase):
    def test_verdicts_modal_and_beforeunload_run_in_node(self):
        done = subprocess.run([NODE, CHECK, os.path.join(REPO, "web", "player_leave.js")], capture_output=True, text=True, timeout=60, cwd=REPO)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertRegex(done.stdout, r"ok: \d+ checks")


if __name__ == "__main__":
    unittest.main()
