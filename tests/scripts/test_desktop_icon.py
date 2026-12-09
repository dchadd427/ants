#!/usr/bin/env python3
"""The desktop game's icon files (src/ants_app/app_icon_data.inc and ants_3d.rc; docs/INSTALL_AS_APP.md, "The desktop game's icon"): run by ./run_tests.sh --fast and by the CI.

The window icon grid is drawn by tools/make_app_icons.py from the one grid that also draws the web icons. What this holds the committed files to, without a window (the window and the application are
tests/test_app/test_app_icon.cpp): the tool writes the data include byte for byte as committed, and the Windows resource script (src/ants_app/ants_3d.rc) names an icon file that exists relative to
src/ants_app/. The tool check needs Pillow in isolated Python (-I): it is skipped only on a machine where isolated Python lacks Pillow (CI's python legs install it).
"""
import os
import re
import subprocess
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DESKTOP = os.path.join(REPO, "src", "ants_app")


def has_isolated_pillow():
    try:
        return subprocess.run(
            [sys.executable, "-I", "-c", "import PIL"],
            capture_output=True,
            timeout=30,
        ).returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


HAS_ISOLATED_PIL = has_isolated_pillow()


class TheResourceScript(unittest.TestCase):
    def test_the_resource_script_names_an_icon_file_that_exists_relative_to_src_ants_app(self):
        with open(os.path.join(DESKTOP, "ants_3d.rc"), encoding="utf-8") as f:
            text = f.read()
        named = re.findall(r'^\s*\w+\s+ICON\s+"([^"]+)"', text, re.M)
        self.assertEqual(len(named), 1)
        self.assertTrue(os.path.isfile(os.path.normpath(os.path.join(DESKTOP, named[0]))), named[0])

    def test_the_resource_script_defines_valid_win32_version_info_for_game_detection(self):
        with open(os.path.join(DESKTOP, "ants_3d.rc"), encoding="utf-8") as f:
            text = f.read()
        self.assertIn("#include <winver.h>", text)
        self.assertIn("VS_VERSION_INFO VERSIONINFO", text)
        self.assertEqual(len(re.findall(r"\bBEGIN\b", text)), len(re.findall(r"\bEND\b", text)))
        self.assertGreaterEqual(len(re.findall(r"\bBEGIN\b", text)), 4)
        for field, expected in (
            ("ProductName", '"Ants & Uncles"'),
            ("FileDescription", '"Ants & Uncles"'),
            ("OriginalFilename", '"ants.exe"'),
            ("InternalName", '"ants"'),
        ):
            self.assertRegex(text, r'VALUE\s+"%s"\s*,\s*%s' % (field, re.escape(expected)))
        self.assertRegex(text, r'VALUE\s+"FileVersion"\s*,')
        self.assertRegex(text, r'VALUE\s+"ProductVersion"\s*,')
        self.assertRegex(text, r'BLOCK\s+"040904B0"')
        self.assertRegex(text, r'VALUE\s+"Translation"\s*,\s*0x0409\s*,\s*1200')
        rc_ver_in = os.path.join(REPO, "include", "ants_app", "rc_version.h.in")
        self.assertTrue(os.path.isfile(rc_ver_in), rc_ver_in)
        with open(rc_ver_in, encoding="utf-8") as f:
            tmpl = f.read()
        for macro in ("ANTS_RC_VER_MAJOR", "ANTS_RC_VER_MINOR", "ANTS_RC_VER_PATCH", "ANTS_RC_VER_STR"):
            self.assertIn(macro, tmpl)


@unittest.skipUnless(HAS_ISOLATED_PIL, "Pillow is needed in isolated Python (-I)")
class TheDesktopIconFiles(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        folders = {name: os.path.join(cls.tmp.name, name) for name in ("app", "web", "desktop")}
        done = subprocess.run([sys.executable, "-I", os.path.join(REPO, "tools", "make_app_icons.py"), "--out", folders["app"], "--favicon-dir", folders["web"],
                               "--desktop-dir", folders["desktop"], "--check"], capture_output=True, text=True, timeout=300)
        assert done.returncode == 0, done.stdout + done.stderr
        cls.made = folders["desktop"]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_tool_writes_only_the_data_include_of_the_desktop_game(self):
        self.assertEqual(sorted(os.listdir(self.made)), ["app_icon_data.inc"])

    def test_the_data_include_is_what_the_tool_writes(self):
        with open(os.path.join(self.made, "app_icon_data.inc"), encoding="utf-8") as made, open(os.path.join(DESKTOP, "app_icon_data.inc"), encoding="utf-8") as kept:
            self.assertEqual(made.read(), kept.read(), "src/ants_app/app_icon_data.inc is not what tools/make_app_icons.py writes (run it)")


if __name__ == "__main__":
    unittest.main()
