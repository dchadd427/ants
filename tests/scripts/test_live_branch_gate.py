#!/usr/bin/env python3
"""Tests of tools/live_branch_gate.py (Issue #206: release-gated `live` branch promotion)."""
import json
import os
import subprocess
import sys
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools"))
import live_branch_gate as gate  # noqa: E402


def complete_release(is_draft=False):
    return {
        "isDraft": is_draft,
        "assets": [
            {"name": "Ants-and-Uncles-Setup-0.28.1.exe"},
            {"name": "Ants-and-Uncles-Setup-0.28.1.exe.blockmap"},
            {"name": "Ants-and-Uncles-0.28.1-universal.dmg"},
            {"name": "Ants-and-Uncles-0.28.1-universal-mac.zip"},
            {"name": "Ants-and-Uncles-0.28.1.AppImage"},
            {"name": "latest.yml"},
            {"name": "latest-mac.yml"},
            {"name": "latest-linux.yml"},
            {"name": "SHA256SUMS"},
        ],
    }


class LiveBranchGateTests(unittest.TestCase):
    def test_parse_protocol_version_reads_real_header_and_rejects_bad_text(self):
        real_header = os.path.join(REPO, "include", "ants_net", "protocol.hpp")
        with open(real_header, "r", encoding="utf-8") as f:
            proto = gate.parse_protocol_version(f.read())
        self.assertIsInstance(proto, int)
        self.assertGreaterEqual(proto, 36)
        self.assertEqual(gate.parse_protocol_version("inline constexpr uint16_t kProtocolVersion = 37;"), 37)
        self.assertIsNone(gate.parse_protocol_version("inline constexpr uint16_t kProtocolVersion = 0;"))
        self.assertIsNone(gate.parse_protocol_version("no protocol here"))
        self.assertIsNone(gate.parse_protocol_version(None))

    def test_validate_release_assets_accepts_complete_release_and_rejects_draft_or_missing_files(self):
        ok, problems = gate.validate_release_assets(complete_release())
        self.assertTrue(ok, problems)
        self.assertEqual(problems, [])

        ok_draft, draft_problems = gate.validate_release_assets(complete_release(is_draft=True))
        self.assertFalse(ok_draft)
        self.assertTrue(any("draft" in p for p in draft_problems))

        for missing in ("latest.yml", "latest-mac.yml", "latest-linux.yml", "SHA256SUMS", "Ants-and-Uncles-Setup-0.28.1.exe", "Ants-and-Uncles-0.28.1.AppImage"):
            rel = complete_release()
            rel["assets"] = [a for a in rel["assets"] if a["name"] != missing]
            ok_part, probs = gate.validate_release_assets(rel)
            self.assertFalse(ok_part, "should reject release missing %s" % missing)
            self.assertTrue(probs)

    def test_decide_hotfix_promotion_blocks_protocol_bumps_unless_verified_or_overridden(self):
        # Bootstrap when live branch does not yet exist
        allowed, _ = gate.decide_hotfix_promotion(None, 36)
        self.assertTrue(allowed)

        # Non-protocol hotfix allowed immediately
        allowed, msg = gate.decide_hotfix_promotion(36, 36)
        self.assertTrue(allowed)
        self.assertIn("unchanged", msg)

        # Protocol bump refused by default
        allowed, msg = gate.decide_hotfix_promotion(36, 37)
        self.assertFalse(allowed)
        self.assertIn("36 -> v37", msg)

        # Protocol bump allowed when published desktop release assets were verified
        allowed, _ = gate.decide_hotfix_promotion(36, 37, release_verified=True)
        self.assertTrue(allowed)

        # Protocol bump allowed when explicit override is passed
        allowed, _ = gate.decide_hotfix_promotion(36, 37, allow_protocol_change=True)
        self.assertTrue(allowed)

        # Missing HEAD protocol always fails closed
        allowed, _ = gate.decide_hotfix_promotion(36, None)
        self.assertFalse(allowed)

    def test_decide_fast_forward_enforces_strict_ff_only(self):
        a = "1" * 40
        b = "2" * 40
        self.assertEqual(gate.decide_fast_forward("", b, "")[0], "create")
        self.assertEqual(gate.decide_fast_forward(b, b, "identical")[0], "noop")
        self.assertEqual(gate.decide_fast_forward(a, b, "ahead")[0], "advance")
        self.assertEqual(gate.decide_fast_forward(a, b, "diverged")[0], "refuse")
        self.assertEqual(gate.decide_fast_forward(a, b, "behind")[0], "refuse")
        self.assertEqual(gate.decide_fast_forward(a, "not-a-sha", "ahead")[0], "refuse")

    def test_cli_subcommands(self):
        script = os.path.join(REPO, "tools", "live_branch_gate.py")
        p = subprocess.run(
            [sys.executable, script, "check-release-assets", "--file", "-"],
            input=json.dumps(complete_release()),
            text=True,
            capture_output=True,
            check=False,
        )
        self.assertEqual(p.returncode, 0, p.stderr)

        blocked = subprocess.run(
            [sys.executable, script, "check-hotfix", "--live-protocol", "36", "--head-protocol", "37"],
            text=True,
            capture_output=True,
            check=False,
        )
        self.assertNotEqual(blocked.returncode, 0)

        ff = subprocess.run(
            [sys.executable, script, "check-fast-forward", "--current-sha", "a" * 40, "--target-sha", "b" * 40, "--compare-status", "ahead"],
            text=True,
            capture_output=True,
            check=False,
        )
        self.assertEqual(ff.returncode, 0, ff.stderr)
        self.assertEqual(ff.stdout.strip(), "advance")


if __name__ == "__main__":
    unittest.main()
