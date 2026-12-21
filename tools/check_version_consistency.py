#!/usr/bin/env python3
"""Checks that the places that NAME the current release agree with the one source of the version, the file VERSION.

Usage: check_version_consistency.py [--root DIR]

  VERSION        one line, MAJOR.MINOR.PATCH (the only place the version is written by hand; CMake generates the C++ header from it)
  electron-client/package.json, renderer/index.html (both labels), renderer/platform_bridge.js
  CHANGELOG.md   the top release heading (titled or bracketed, newest first) is the release in VERSION
  README.md      "Current version: vX.Y.Z" in the first paragraph

Exit code 0: all agree. Exit code 1: at least one disagrees or is missing; every problem is printed with the file that is wrong (and the line), so
the fix is obvious: change that file (or VERSION, when the version is what is wrong). Run by `./run_tests.sh --fast`, by the CI and by the release
procedure (docs/WORKFLOW.md). No dependencies beyond the standard library.
"""
import argparse
import json
from pathlib import Path
import os
import re
import sys

SEMVER = r"[0-9]+\.[0-9]+\.[0-9]+"


PACKAGE = "electron-client/package.json"
HTML = "electron-client/renderer/index.html"
BRIDGE = "electron-client/renderer/platform_bridge.js"
# Capture just the version so a bump preserves formatting and unrelated literals.
DESKTOP = {
    PACKAGE: [re.compile(r'"version"\s*:\s*"(' + SEMVER + r')"')],
    HTML: [re.compile(r'id="' + element + r'"[^>]*>v(' + SEMVER + r')<')
           for element in ("btnFooterVersion", "settingsAppVersion")],
    BRIDGE: [re.compile(r"const\s+APP_VERSION\s*=\s*'(" + SEMVER + r")'")],
}


def read_lines(path):
    with open(path, encoding="utf-8") as f:
        return f.read().splitlines()


def find_first(lines, pattern):
    """The first (line number, captured version, text) whose line matches pattern (one group: the version), else None."""
    rx = re.compile(pattern)
    for number, line in enumerate(lines, 1):
        m = rx.search(line)
        if m:
            return number, m.group(1), line.strip()
    return None


def check(root):
    """Returns the list of problems (empty: all agree)."""
    problems = []
    version_path = os.path.join(root, "VERSION")
    if not os.path.isfile(version_path):
        return ["VERSION: the file is missing (one line, MAJOR.MINOR.PATCH, for example 0.1.0)"]
    version_lines = read_lines(version_path)
    version = version_lines[0].strip() if version_lines else ""
    if not re.fullmatch(SEMVER, version):
        return ["VERSION: the first line must be MAJOR.MINOR.PATCH (digits only, for example 0.1.0), found %r" % version]
    if len([l for l in version_lines if l.strip()]) != 1:
        problems.append("VERSION: must hold exactly one line, found %d non-empty lines" % len([l for l in version_lines if l.strip()]))

    sources = [
        ("CHANGELOG.md", r"^##\s+(?:v|\[(?=[\d.]+\]))(%s)\b" % SEMVER, "a release heading starting with '## vX.Y.Z' or '## [X.Y.Z]' (the top one is the newest release)"),
        ("README.md", r"Current version:\s*\*{0,2}\s*v(%s)\b" % SEMVER, "the text 'Current version: vX.Y.Z' in the first paragraph"),
    ]
    for name, pattern, what in sources:
        path = os.path.join(root, name)
        if not os.path.isfile(path):
            problems.append("%s: the file is missing" % name)
            continue
        found = find_first(read_lines(path), pattern)
        if found is None:
            problems.append("%s: no %s was found" % (name, what))
            continue
        number, found_version, text = found
        if found_version != version:
            problems.append("%s: line %d says v%s but the file VERSION says %s (%s)" % (name, number, found_version, version, text[:100]))
    for name, patterns in DESKTOP.items():
        try:
            text = (Path(root) / name).read_text(encoding="utf-8")
            if name == PACKAGE and json.loads(text).get("version") != version:
                problems.append(f"{name}: expected top-level version {version}")
                continue
        except (OSError, ValueError, AttributeError) as error:
            problems.append(f"{name}: {error}")
            continue
        for pattern in patterns:
            found = pattern.findall(text)
            if found != [version]:
                problems.append(f"{name}: expected exactly one {version} for {pattern.pattern}, found {found}")
    return problems


def main(argv):
    parser = argparse.ArgumentParser(description="Checks that desktop files, CHANGELOG.md and README.md name the release that the file VERSION names.")
    parser.add_argument("--root", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."), help="the repository's root folder (default: this script's parent)")
    args = parser.parse_args(argv[1:])
    root = os.path.abspath(args.root)
    problems = check(root)
    if problems:
        sys.stderr.write("VERSION CONSISTENCY CHECK FAILED: the release is named differently in these files:\n")
        for problem in problems:
            sys.stderr.write("  - %s\n" % problem)
        sys.stderr.write("All release files must agree with VERSION.\n")
        return 1
    with open(os.path.join(root, "VERSION"), encoding="utf-8") as f:
        version = f.readline().strip()
    print("version consistency: VERSION, CHANGELOG.md, README.md and desktop files all name v%s" % version)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
