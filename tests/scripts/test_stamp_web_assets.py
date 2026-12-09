#!/usr/bin/env python3
"""Unit tests for tools/stamp_web_assets.py and nginx query-string compatibility."""

import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import stamp_web_assets  # noqa: E402


class TestStampWebAssets(unittest.TestCase):
    def test_stamps_local_css_and_js_and_preserves_quotes(self):
        html = (
            '<!DOCTYPE html>\n'
            '<head>\n'
            '  <link rel="stylesheet" href="styles.css" />\n'
            "  <link rel='stylesheet' href='../../web/front/topnav.css'>\n"
            '  <script src="/site_theme_sync.js"></script>\n'
            '  <script src=app.js defer></script>\n'
            '</head>\n'
        )
        out, count = stamp_web_assets.stamp_html(html, "abc123def456")
        self.assertEqual(count, 4)
        self.assertIn('href="styles.css?v=abc123def456"', out)
        self.assertIn("href='../../web/front/topnav.css?v=abc123def456'", out)
        self.assertIn('src="/site_theme_sync.js?v=abc123def456"', out)
        self.assertIn("src=app.js?v=abc123def456 defer", out)

    def test_skips_external_and_non_asset_urls(self):
        html = (
            '<link rel="stylesheet" href="https://cdn.example.com/a.css">\n'
            '<link rel="stylesheet" href="http://example.com/b.css">\n'
            '<link rel="stylesheet" href="//cdn.example.com/c.css">\n'
            '<link rel="icon" href="/favicon.png">\n'
            '<script src="https://cdn.example.com/x.js"></script>\n'
            '<script src="data:text/javascript,alert(1)"></script>\n'
            '<script src="blob:https://example.com/123"></script>\n'
            '<a href="mailto:test@example.com">mail</a>\n'
        )
        out, count = stamp_web_assets.stamp_html(html, "deadbeef1234")
        self.assertEqual(count, 0)
        self.assertEqual(out, html)

    def test_idempotent_on_already_stamped_urls(self):
        html = (
            '<link rel="stylesheet" href="styles.css">\n'
            '<script src="index.js?v=1700000000"></script>\n'
            '<script src="app.js"></script>\n'
        )
        first, count1 = stamp_web_assets.stamp_html(html, "build42")
        self.assertEqual(count1, 2)
        self.assertIn('href="styles.css?v=build42"', first)
        self.assertIn('src="index.js?v=1700000000"', first)
        self.assertIn('src="app.js?v=build42"', first)

        second, count2 = stamp_web_assets.stamp_html(first, "build99")
        self.assertEqual(count2, 0)
        self.assertEqual(second, first)

    def test_validate_stamp_rejects_invalid_tokens(self):
        for bad in ("", "a b", "a?b=1", "a/b", "x" * 33):
            with self.assertRaises(ValueError):
                stamp_web_assets.validate_stamp(bad)
        self.assertEqual(stamp_web_assets.validate_stamp("v0.24.5-abc_123"), "v0.24.5-abc_123")

    def test_real_repo_html_pages_and_csp_preservation(self):
        pages = [
            "electron-client/renderer/index.html",
            "web/matches.html",
            "web/match.html",
            "web/admin.html",
            "web/shell.html",
        ]
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            copied = []
            for rel in pages:
                src = REPO_ROOT / rel
                self.assertTrue(src.is_file(), f"Missing repo file: {rel}")
                dst = tmp_dir / Path(rel).name
                shutil.copy2(src, dst)
                copied.append((rel, src, dst))

            rc = stamp_web_assets.main(
                ["--quiet", "--stamp", "teststamp01", *[str(d) for _, _, d in copied]]
            )
            self.assertEqual(rc, 0)

            for rel, src, dst in copied:
                orig_text = src.read_text(encoding="utf-8")
                new_text = dst.read_text(encoding="utf-8")
                self.assertIn("?v=teststamp01", new_text, f"Expected stamp in {rel}")

                # Verify CSP meta tag (if present) is byte-for-byte unchanged
                orig_csp = re.findall(r'<meta[^>]*Content-Security-Policy[^>]*>', orig_text)
                new_csp = re.findall(r'<meta[^>]*Content-Security-Policy[^>]*>', new_text)
                self.assertEqual(orig_csp, new_csp, f"CSP changed in {rel}")

            # Verify lobby relative links were stamped cleanly
            lobby_text = (tmp_dir / "index.html").read_text(encoding="utf-8")
            self.assertIn('href="../../web/front/topnav.css?v=teststamp01"', lobby_text)
            self.assertIn('href="styles.css?v=teststamp01"', lobby_text)
            self.assertIn('src="app.js?v=teststamp01"', lobby_text)
            self.assertIn('src="../src/lobby_pool.js?v=teststamp01"', lobby_text)

            # Running a second time must be a complete no-op
            rc2 = stamp_web_assets.main(
                ["--quiet", "--stamp", "teststamp02", *[str(d) for _, _, d in copied]]
            )
            self.assertEqual(rc2, 0)
            for rel, _, dst in copied:
                self.assertNotIn("?v=teststamp02", dst.read_text(encoding="utf-8"), rel)

    def test_auto_hash_is_deterministic_and_sensitive_to_changes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            css = root / "a.css"
            js = root / "b.js"
            css.write_text("body { color: red; }\n", encoding="utf-8")
            js.write_text("console.log(1);\n", encoding="utf-8")

            h1 = stamp_web_assets.compute_asset_hash([root])
            h2 = stamp_web_assets.compute_asset_hash([root])
            self.assertEqual(h1, h2)
            self.assertRegex(h1, r"^[0-9a-f]{12}$")

            js.write_text("console.log(2);\n", encoding="utf-8")
            h3 = stamp_web_assets.compute_asset_hash([root])
            self.assertNotEqual(h1, h3)

    def test_nginx_conf_allows_query_strings_on_css_and_js(self):
        nginx_conf = (REPO_ROOT / "docker" / "nginx.conf").read_text(encoding="utf-8")
        m = re.search(
            r"location\s+~\*\s+\\\.\(html\|css\|js\)\$\s*\{([^}]*)\}",
            nginx_conf,
            re.DOTALL,
        )
        self.assertIsNotNone(m, "Missing location ~* \\.(html|css|js)$ in docker/nginx.conf")
        block = m.group(1)
        self.assertNotIn("$is_args", block)
        self.assertIn('Cache-Control "no-cache, must-revalidate"', block)


if __name__ == "__main__":
    unittest.main()
