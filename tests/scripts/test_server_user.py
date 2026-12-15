#!/usr/bin/env python3
"""The game server runs as the user ants, which owns /results; no compose file runs a service as root or adds unapproved capabilities.

Read as text: Dockerfile.server makes the user ants, gives it the results folder and switches to it; every docker-compose*.yml
has no `user:` of root, gives non-web services zero `cap_add`, and limits nginx web services (`ants-beta`, `ants-web`, with
`cap_drop: [ALL]`) to the minimal capabilities nginx needs to bind port 80 and drop to the `nginx` user.
"""
import glob
import os
import re
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
WEB_ALLOWED_CAPS = frozenset({"CHOWN", "SETUID", "SETGID", "NET_BIND_SERVICE"})


def code(path):
    with open(os.path.join(REPO, path), encoding="utf-8") as f:
        return "\n".join(l for l in f.read().splitlines() if not l.lstrip().startswith("#"))


def service_blocks(text):
    """Return {service_name: block_text} for every top-level entry under `services:`."""
    blocks = {}
    in_services = False
    current = None
    buf = []
    for line in text.splitlines():
        if re.match(r"^[A-Za-z0-9_-]+:\s*$", line):
            if current is not None:
                blocks[current] = "\n".join(buf)
                current, buf = None, []
            in_services = line.strip() == "services:"
            continue
        if not in_services:
            continue
        m = re.match(r"^  ([A-Za-z0-9_-]+):\s*$", line)
        if m:
            if current is not None:
                blocks[current] = "\n".join(buf)
            current, buf = m.group(1), []
        elif current is not None:
            buf.append(line)
    if current is not None:
        blocks[current] = "\n".join(buf)
    return blocks


def yaml_list_items(block, key):
    """Parse an inline (`key: [A, B]`) or block (`key:\n  - A`) YAML list inside a service block."""
    items = []
    lines = block.splitlines()
    for i, line in enumerate(lines):
        m = re.match(r"^(\s*)%s:\s*(.*)$" % re.escape(key), line)
        if not m:
            continue
        indent = len(m.group(1))
        rest = m.group(2).strip()
        if rest.startswith("[") and rest.endswith("]"):
            for part in rest[1:-1].split(","):
                part = part.strip().strip("'\"")
                if part:
                    items.append(part)
        elif not rest:
            for sub in lines[i + 1:]:
                if not sub.strip():
                    continue
                sub_indent = len(sub) - len(sub.lstrip())
                if sub_indent <= indent:
                    break
                sm = re.match(r"^\s*-\s*(.+?)\s*$", sub)
                if sm:
                    items.append(sm.group(1).strip("'\""))
    return items


class TheServerUser(unittest.TestCase):
    def test_the_image_makes_the_user_ants_and_gives_it_the_results_folder(self):
        text = code("Dockerfile.server")
        self.assertRegex(text, r"useradd [^\n]*\bants\b")
        self.assertRegex(text, r"chown ants /results\b")
        self.assertRegex(text, r"(?m)^USER ants\s*$")

    def test_no_compose_file_runs_a_service_as_root_or_adds_capabilities(self):
        files = sorted(glob.glob(os.path.join(REPO, "docker-compose*.yml")))
        self.assertGreaterEqual(len(files), 3)
        for path in files:
            text = code(os.path.relpath(path, REPO))
            self.assertNotRegex(text, r"(?m)^\s*user:\s*[\"']?(0|root)\b", path)
            services = service_blocks(text)
            self.assertTrue(services, path)
            for name, block in services.items():
                if name in ("ants", "ants-beta", "ants-web"):
                    if "cap_add" in block:
                        dropped = set(yaml_list_items(block, "cap_drop"))
                        added = set(yaml_list_items(block, "cap_add"))
                        self.assertIn("ALL", dropped, (path, name, dropped))
                        self.assertTrue(added and added <= WEB_ALLOWED_CAPS, (path, name, added))
                else:
                    self.assertNotIn("cap_add", block, (path, name))


if __name__ == "__main__":
    unittest.main()
