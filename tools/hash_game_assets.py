#!/usr/bin/env python3
"""Compute content hashes for the heavy WebAssembly game assets, optionally emit
content-addressed hardlinks/copies under assets/<sha8>/, and stamp HTML pages.

Outputs:
  <dir>/assets/<data_sha8>/index.data  (and .gz when present)
  <dir>/assets/<wasm_sha8>/index.wasm  (and .gz when present)
  <dir>/assets/<js_sha8>/index.js      (and .gz when present)

Stamps into each --html file:
  @@DATA_HASH@@    -> 8 lowercase hex chars of SHA-256(index.data)
  @@WASM_HASH@@    -> 8 lowercase hex chars of SHA-256(index.wasm)
  @@JS_HASH@@      -> 8 lowercase hex chars of SHA-256(index.js)
  @@ASSET_ORIGIN@@ -> validated http(s)://host[:port] or "" (same-origin default)

Stdlib-only; safe to run during both Docker builds and local build_web.sh builds.
"""
import argparse
import hashlib
import ipaddress
import json
import os
import re
import shutil
import sys

ASSETS = (
    ("data", "index.data", "@@DATA_HASH@@"),
    ("wasm", "index.wasm", "@@WASM_HASH@@"),
    ("js", "index.js", "@@JS_HASH@@"),
)

_ORIGIN_RE = re.compile(
    r"^(https?)://(\[[0-9A-Fa-f:.]+\]|[A-Za-z0-9.-]+)(?::([1-9][0-9]{0,4}))?$"
)
_LABEL_RE = re.compile(r"^[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?$")


def validate_asset_origin(raw: str) -> str:
    """Validate an optional asset origin (empty or strict http(s)://host[:port]).

    Rejects trailing slashes, paths, queries, fragments, credentials, whitespace,
    invalid ports, invalid IP literals, and any characters that could break HTML
    attributes, nginx config, or CSP directives.
    """
    if raw is None or raw == "":
        return ""
    if not isinstance(raw, str):
        raise ValueError("ANTS_ASSET_ORIGIN must be a string")
    if any(ch.isspace() for ch in raw) or "\n" in raw or "\r" in raw:
        raise ValueError("ANTS_ASSET_ORIGIN must not contain whitespace")
    m = _ORIGIN_RE.match(raw)
    if not m:
        raise ValueError(
            "ANTS_ASSET_ORIGIN must be empty or http(s)://host[:port] with no path/query/trailing slash"
        )
    scheme, host, port_s = m.group(1), m.group(2), m.group(3)
    if port_s is not None:
        port = int(port_s)
        if port < 1 or port > 65535:
            raise ValueError("ANTS_ASSET_ORIGIN port out of range (1..65535)")
    if host.startswith("["):
        if not host.endswith("]"):
            raise ValueError("ANTS_ASSET_ORIGIN has malformed IPv6 literal")
        inner = host[1:-1]
        try:
            ipaddress.IPv6Address(inner)
        except ValueError as exc:
            raise ValueError("ANTS_ASSET_ORIGIN has invalid IPv6 address") from exc
    elif re.fullmatch(r"[0-9.]+", host):
        octets = host.split(".")
        if len(octets) != 4:
            raise ValueError("ANTS_ASSET_ORIGIN has invalid IPv4 address")
        for octet in octets:
            if not octet or (len(octet) > 1 and octet.startswith("0")) or int(octet) > 255:
                raise ValueError("ANTS_ASSET_ORIGIN has invalid IPv4 address")
    else:
        if len(host) > 253 or host.startswith(".") or host.endswith(".") or ".." in host:
            raise ValueError("ANTS_ASSET_ORIGIN has invalid hostname")
        for label in host.split("."):
            if not _LABEL_RE.match(label):
                raise ValueError("ANTS_ASSET_ORIGIN has invalid hostname label")
    return f"{scheme}://{host}" + (f":{port_s}" if port_s is not None else "")


def sha8_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()[:8]


def compute_hashes(asset_dir: str) -> dict:
    hashes = {}
    for key, filename, _placeholder in ASSETS:
        full = os.path.join(asset_dir, filename)
        if not os.path.isfile(full) or os.path.getsize(full) == 0:
            raise FileNotFoundError(f"missing or empty game asset: {full}")
        hashes[key] = sha8_file(full)
    return hashes


def _link_or_copy(src: str, dst: str) -> None:
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if os.path.lexists(dst):
        os.unlink(dst)
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)


def emit_hashed_assets(asset_dir: str, hashes: dict) -> list:
    emitted = []
    for key, filename, _placeholder in ASSETS:
        digest = hashes[key]
        src = os.path.join(asset_dir, filename)
        dst = os.path.join(asset_dir, "assets", digest, filename)
        _link_or_copy(src, dst)
        emitted.append(dst)
        gz_src = src + ".gz"
        if os.path.isfile(gz_src) and os.path.getsize(gz_src) > 0:
            gz_dst = dst + ".gz"
            _link_or_copy(gz_src, gz_dst)
            emitted.append(gz_dst)
    return emitted


def stamp_html_file(html_path: str, hashes: dict, asset_origin: str) -> None:
    with open(html_path, "r", encoding="utf-8") as f:
        text = f.read()
    for key, _filename, placeholder in ASSETS:
        text = text.replace(placeholder, hashes[key])
    text = text.replace("@@ASSET_ORIGIN@@", asset_origin)
    for leftover in ("@@DATA_HASH@@", "@@WASM_HASH@@", "@@JS_HASH@@", "@@ASSET_ORIGIN@@"):
        if leftover in text:
            raise RuntimeError(f"placeholder {leftover} left in {html_path}")
    with open(html_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description="Hash WebAssembly game assets into /assets/<sha8>/ and stamp HTML pages."
    )
    parser.add_argument("--dir", required=True, help="Directory holding index.{data,wasm,js}")
    parser.add_argument(
        "--html",
        action="append",
        default=[],
        help="HTML file to stamp (may be repeated)",
    )
    parser.add_argument(
        "--asset-origin",
        default="",
        help="Optional http(s)://host[:port] asset origin (empty for same-origin)",
    )
    parser.add_argument(
        "--no-emit",
        action="store_true",
        help="Compute hashes and stamp HTML without creating assets/<sha8>/ files",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Print JSON summary of computed hashes and origin to stdout",
    )
    args = parser.parse_args(argv)

    try:
        origin = validate_asset_origin(args.asset_origin)
    except ValueError as exc:
        print(f"hash_game_assets.py: {exc}", file=sys.stderr)
        return 2

    try:
        hashes = compute_hashes(args.dir)
        emitted = [] if args.no_emit else emit_hashed_assets(args.dir, hashes)
        for html_path in args.html:
            stamp_html_file(html_path, hashes, origin)
    except (OSError, RuntimeError) as exc:
        print(f"hash_game_assets.py: {exc}", file=sys.stderr)
        return 1

    if args.json:
        print(json.dumps({"hashes": hashes, "asset_origin": origin, "emitted": emitted}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
