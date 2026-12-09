#!/usr/bin/env python3
"""Append a build-stamped ?v=<token> query parameter to local CSS/JS assets in HTML files.

Usage:
    python3 tools/stamp_web_assets.py --stamp <token> <html-file> [<html-file> ...]
    python3 tools/stamp_web_assets.py --auto-hash <asset-dir> [--auto-hash <dir2>] --root <html-dir>
"""

import argparse
import hashlib
import re
import sys
from pathlib import Path
from typing import Iterable, List, Tuple

STAMP_RE = re.compile(r"^[a-zA-Z0-9._-]{1,32}$")
EXTERNAL_PREFIXES = ("http://", "https://", "//", "data:", "blob:", "mailto:")

LINK_TAG_RE = re.compile(r"<link\b[^>]*>", re.IGNORECASE)
SCRIPT_TAG_RE = re.compile(r"<script\b[^>]*>", re.IGNORECASE)

HREF_ATTR_RE = re.compile(
    r"""(?P<prefix>\bhref\s*=\s*)(?P<quote>["']?)(?P<url>[^"'\s>]+)(?P=quote)""",
    re.IGNORECASE,
)
SRC_ATTR_RE = re.compile(
    r"""(?P<prefix>\bsrc\s*=\s*)(?P<quote>["']?)(?P<url>[^"'\s>]+)(?P=quote)""",
    re.IGNORECASE,
)


def validate_stamp(token: str) -> str:
    if not STAMP_RE.match(token):
        raise ValueError(
            f"Invalid stamp token {token!r}: must match {STAMP_RE.pattern}"
        )
    return token


def compute_asset_hash(dirs: Iterable[Path], length: int = 12) -> str:
    """Compute a deterministic SHA-256 hex digest over all .css and .js files in dirs."""
    hasher = hashlib.sha256()
    file_count = 0
    for idx, root in enumerate(dirs):
        if not root.is_dir():
            raise FileNotFoundError(f"Asset directory not found: {root}")
        files = sorted(
            (
                p
                for p in root.rglob("*")
                if p.is_file() and p.suffix.lower() in (".css", ".js")
            ),
            key=lambda p: p.relative_to(root).as_posix(),
        )
        for path in files:
            rel = path.relative_to(root).as_posix()
            hasher.update(f"{idx}:{rel}\n".encode("utf-8"))
            hasher.update(path.read_bytes())
            hasher.update(b"\n")
            file_count += 1
    if file_count == 0:
        raise ValueError("No .css or .js files found in --auto-hash directories")
    return hasher.hexdigest()[:length]


def _should_stamp_url(url: str, suffix: str) -> bool:
    if not url or "?" in url:
        return False
    lower = url.lower()
    if lower.startswith(EXTERNAL_PREFIXES):
        return False
    return lower.endswith(suffix)


def stamp_html(html: str, stamp: str) -> Tuple[str, int]:
    """Return (stamped_html, replacement_count) without reformatting surrounding HTML."""
    validate_stamp(stamp)
    count = 0

    def rewrite_attr(attr_re: re.Pattern, suffix: str):
        def _tag_repl(tag_match: re.Match) -> str:
            nonlocal count
            tag = tag_match.group(0)

            def _attr_repl(attr_match: re.Match) -> str:
                nonlocal count
                url = attr_match.group("url")
                if not _should_stamp_url(url, suffix):
                    return attr_match.group(0)
                count += 1
                quote = attr_match.group("quote")
                return f"{attr_match.group('prefix')}{quote}{url}?v={stamp}{quote}"

            return attr_re.sub(_attr_repl, tag, count=1)

        return _tag_repl

    result = LINK_TAG_RE.sub(rewrite_attr(HREF_ATTR_RE, ".css"), html)
    result = SCRIPT_TAG_RE.sub(rewrite_attr(SRC_ATTR_RE, ".js"), result)
    return result, count


def stamp_file(path: Path, stamp: str) -> int:
    with path.open("r", encoding="utf-8", newline="") as fh:
        original = fh.read()
    updated, count = stamp_html(original, stamp)
    if updated != original:
        with path.open("w", encoding="utf-8", newline="") as fh:
            fh.write(updated)
    return count


def collect_html_files(files: List[str], roots: List[str]) -> List[Path]:
    seen = set()
    targets: List[Path] = []
    for raw in files:
        p = Path(raw)
        if not p.is_file():
            raise FileNotFoundError(f"HTML file not found: {p}")
        resolved = p.resolve()
        if resolved not in seen:
            seen.add(resolved)
            targets.append(p)
    for raw_root in roots:
        root = Path(raw_root)
        if not root.is_dir():
            raise FileNotFoundError(f"HTML root directory not found: {root}")
        for p in sorted(root.rglob("*.html")):
            if p.is_file():
                resolved = p.resolve()
                if resolved not in seen:
                    seen.add(resolved)
                    targets.append(p)
    return targets


def main(argv: List[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Append ?v=<stamp> to local .css and .js references in HTML files."
    )
    parser.add_argument(
        "--stamp",
        help="Explicit cache-busting stamp token ([a-zA-Z0-9._-]{1,32}).",
    )
    parser.add_argument(
        "--auto-hash",
        action="append",
        default=[],
        metavar="DIR",
        help="Compute a 12-char SHA-256 stamp from all .css/.js files under DIR (repeatable).",
    )
    parser.add_argument(
        "--root",
        action="append",
        default=[],
        metavar="DIR",
        help="Recursively stamp all .html files under DIR (repeatable).",
    )
    parser.add_argument(
        "--quiet",
        action="store_true",
        help="Suppress summary output.",
    )
    parser.add_argument(
        "files",
        nargs="*",
        help="HTML files to stamp in place.",
    )
    args = parser.parse_args(argv)

    if bool(args.stamp) == bool(args.auto_hash):
        parser.error("Provide exactly one of --stamp or --auto-hash.")

    if args.stamp:
        stamp = validate_stamp(args.stamp)
    else:
        stamp = compute_asset_hash([Path(d) for d in args.auto_hash])

    targets = collect_html_files(args.files, args.root)
    if not targets:
        parser.error("No HTML files specified (pass positional files or --root).")

    total_replacements = 0
    for target in targets:
        total_replacements += stamp_file(target, stamp)

    if not args.quiet:
        print(
            f"Stamped {total_replacements} local CSS/JS references across {len(targets)} HTML files with ?v={stamp}"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
