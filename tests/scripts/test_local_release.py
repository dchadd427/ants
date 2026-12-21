"""Local checks require neither a toolchain nor access to another machine."""
import contextlib
import hashlib
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.scripts.test_version_tools import make_tree
from tools import check_version_consistency as versions
from tools import local_release_verify as local
from tools import release


class LocalRelease(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def test_every_surface_blocks_preflight(self):
        make_tree(self.root)
        self.assertEqual(versions.check(self.root), [])
        for path in self.root.rglob("*"):
            if not path.is_file():
                continue
            original = path.read_text()
            for index in range(2 if path.name == "index.html" else 1):
                with self.subTest(file=path.name, index=index), patch.object(local, "ROOT", self.root):
                    start = original.index("1.2.3", original.index("1.2.3") + 1 if index else 0)
                    path.write_text(original[:start] + "2.0.0" + original[start+5:])
                    with self.assertRaises(ValueError):
                        local.main(["--dry-run"])
                    path.write_text(original)

    def test_partial_write_rolls_back(self):
        make_tree(self.root)
        old = {p.relative_to(self.root).as_posix(): p.read_text() for p in self.root.rglob("*") if p.is_file()}
        new = {name: text.replace("1.2.3", "2.0.0") for name, text in old.items()}
        replace = os.replace

        def fail_once(src, dst):
            if str(src).endswith("index.html.new"):
                raise OSError("simulated write failure")
            replace(src, dst)

        with patch.object(os, "replace", fail_once), self.assertRaises(OSError):
            release.write_release(self.root, old, new)
        for name, text in old.items():
            self.assertEqual((self.root / name).read_text(), text)

    def test_dry_run_never_builds_or_contacts_host(self):
        stream = io.StringIO()
        with patch.object(local, "run") as run, contextlib.redirect_stdout(stream):
            local.main(["--dry-run", "--linux-mode", "wsl", "--mac-host", "example",
                        "--output", str(self.root / "release")])
        run.assert_not_called()
        self.assertFalse(list(self.root.iterdir()))
        for label in ("updater_fallback", "nsis", "AppImage", "dmg", "zip", "SHA256SUMS"):
            self.assertIn(label, stream.getvalue())

    def test_windows_smoke_checks_packaged_commit_and_models(self):
        dist = self.root / "dist"
        resources = dist / "win-unpacked/resources"
        (resources / "bin").mkdir(parents=True)
        models = resources / "assets/models_3d"
        models.mkdir(parents=True)
        for name in local.PACKS:
            (models / name).write_bytes(b"pack")
        for name in ("ants.exe", "SDL2.dll", "SDL2_ttf.dll"):
            (resources / "bin" / name).write_bytes(b"binary")
        installer = dist / "Ants-and-Uncles-Setup-1.2.3.exe"
        installer.write_bytes(b"installer")
        manifest = dist / "latest.yml"
        manifest.write_text("version: 1.2.3\n")
        with patch.object(local, "CLIENT", self.root), patch.object(local, "run") as run, \
                patch.object(local.subprocess, "check_output", return_value="ants v1.2.3 build abc (protocol)"):
            self.assertEqual(local.smoke("win", "1.2.3", "abc"), [installer, manifest])
            run.assert_called_once_with("7z", "t", installer)
            with self.assertRaisesRegex(ValueError, "packaged build"):
                local.smoke("win", "1.2.3", "def")
            (models / local.PACKS[0]).unlink()
            with self.assertRaisesRegex(ValueError, "Missing"):
                local.smoke("win", "1.2.3", "abc")

    def test_checksums_match_c_sort_and_detect_tampering(self):
        for name in ("latest.yml", "A file.exe"):
            (self.root / name).write_bytes(b"abc")
        digest = hashlib.sha256(b"abc").hexdigest()
        manifest = self.root / "SHA256SUMS"
        manifest.write_bytes(local.sums(self.root))
        self.assertEqual(manifest.read_bytes(), f"{digest}  A file.exe\n{digest}  latest.yml\n".encode())
        local.verify(self.root)
        (self.root / "latest.yml").write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "mismatch"):
            local.verify(self.root)
