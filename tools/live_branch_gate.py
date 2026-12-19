#!/usr/bin/env python3
"""Release-gated `live` branch verification helpers (Issue #206).

Used by `.github/workflows/release-installers.yml` and `.github/workflows/promote-live.yml`
to ensure production Web/server deployments tracking `refs/heads/live` stay synchronized
with published Electron desktop installers and updater metadata whenever `kProtocolVersion`
changes.
"""
import argparse
import json
import os
import re
import sys

PROTOCOL_RE = re.compile(r"\bkProtocolVersion\s*=\s*(\d{1,5})\s*;")
SHA40_RE = re.compile(r"^[0-9a-f]{40}$")
TAG_RE = re.compile(r"^v[0-9]+\.[0-9]+\.[0-9]+$")

REQUIRED_MANIFESTS = ("latest.yml", "latest-mac.yml", "latest-linux.yml", "SHA256SUMS")
REQUIRED_EXTENSIONS = (".exe", ".dmg", ".zip", ".AppImage")


def parse_protocol_version(header_text):
    """Extract integer `kProtocolVersion` (1..65535) from `include/ants_net/protocol.hpp` text."""
    if not isinstance(header_text, str):
        return None
    m = PROTOCOL_RE.search(header_text)
    if not m:
        return None
    val = int(m.group(1))
    return val if 1 <= val <= 65535 else None


def validate_release_assets(release_data):
    """Verify a GitHub Release JSON payload is published (non-draft) and holds all desktop installers + manifests.

    Expects `gh release view --json isDraft,assets` output.
    Returns `(ok: bool, problems: list[str])`.
    """
    problems = []
    if not isinstance(release_data, dict):
        return False, ["release metadata must be a JSON object"]
    if release_data.get("isDraft") is True:
        problems.append("release is still a draft; publish it before advancing live")
    raw_assets = release_data.get("assets")
    if not isinstance(raw_assets, list):
        return False, problems + ["release metadata has no assets list"]
    names = []
    for item in raw_assets:
        if isinstance(item, dict) and isinstance(item.get("name"), str) and item["name"]:
            names.append(item["name"])
    name_set = set(names)
    for manifest in REQUIRED_MANIFESTS:
        if manifest not in name_set:
            problems.append("missing required release manifest: %s" % manifest)
    for ext in REQUIRED_EXTENSIONS:
        if not any(n.endswith(ext) for n in names):
            problems.append("missing required installer asset ending with %s" % ext)
    return len(problems) == 0, problems


def decide_hotfix_promotion(live_protocol, head_protocol, *, allow_protocol_change=False, release_verified=False):
    """Decide whether promoting `HEAD` to `live` is safe without waiting for `release-installers.yml`.

    Returns `(allowed: bool, message: str)`.
    """
    if head_protocol is None or not (1 <= int(head_protocol) <= 65535):
        return False, "could not resolve valid HEAD kProtocolVersion from include/ants_net/protocol.hpp"
    if live_protocol is None:
        return True, "live branch does not exist yet; initial bootstrap allowed at protocol v%d" % head_protocol
    if live_protocol == head_protocol:
        return True, "kProtocolVersion unchanged (v%d); non-protocol hotfix fast-forward allowed" % head_protocol
    if release_verified:
        return True, (
            "kProtocolVersion changed (v%d -> v%d) and published desktop installer release assets are verified"
            % (live_protocol, head_protocol)
        )
    if allow_protocol_change:
        return True, (
            "kProtocolVersion changed (v%d -> v%d); proceeding because allow_protocol_change=true was set"
            % (live_protocol, head_protocol)
        )
    return False, (
        "kProtocolVersion changed (v%d -> v%d): refusing to advance live ahead of desktop installers. "
        "Run 'Release installers' (publish=true, promote_live=true) first, or pass verify_release_tag for an already-published release."
        % (live_protocol, head_protocol)
    )


def decide_fast_forward(current_sha, target_sha, compare_status):
    """Decide how to update `refs/heads/live` strictly without force-pushing.

    Returns `(action: 'create'|'noop'|'advance'|'refuse', reason: str)`.
    """
    target = (target_sha or "").strip().lower()
    if not SHA40_RE.match(target):
        return "refuse", "target commit SHA is not a valid 40-char hex hash"
    current = (current_sha or "").strip().lower()
    if not current:
        return "create", "refs/heads/live does not exist yet; will create at %s" % target[:12]
    if not SHA40_RE.match(current):
        return "refuse", "current live commit SHA is not a valid 40-char hex hash"
    if current == target:
        return "noop", "refs/heads/live is already at %s" % target[:12]
    status = (compare_status or "").strip().lower()
    if status == "ahead":
        return "advance", "fast-forward verified (%s -> %s)" % (current[:12], target[:12])
    return "refuse", "refusing non-fast-forward update of refs/heads/live (%s -> %s, compare status=%s)" % (
        current[:12], target[:12], status or "unknown"
    )


def _cmd_parse_protocol(args):
    with open(args.header, "r", encoding="utf-8") as f:
        proto = parse_protocol_version(f.read())
    if proto is None:
        print("failed to parse kProtocolVersion from %s" % args.header, file=sys.stderr)
        return 1
    print(proto)
    return 0


def _cmd_check_release_assets(args):
    raw = sys.stdin.read() if args.file == "-" else open(args.file, "r", encoding="utf-8").read()
    try:
        data = json.loads(raw)
    except ValueError as exc:
        print("invalid release JSON: %s" % exc, file=sys.stderr)
        return 1
    ok, problems = validate_release_assets(data)
    if not ok:
        for p in problems:
            print("release asset check failed: %s" % p, file=sys.stderr)
        return 1
    print("release assets verified (%d assets)" % len(data.get("assets", [])))
    return 0


def _cmd_check_hotfix(args):
    live_proto = int(args.live_protocol) if args.live_protocol not in (None, "", "none") else None
    head_proto = int(args.head_protocol) if args.head_protocol not in (None, "", "none") else None
    allowed, msg = decide_hotfix_promotion(
        live_proto,
        head_proto,
        allow_protocol_change=args.allow_protocol_change,
        release_verified=args.release_verified,
    )
    print(msg, file=sys.stdout if allowed else sys.stderr)
    return 0 if allowed else 1


def _cmd_check_fast_forward(args):
    action, reason = decide_fast_forward(args.current_sha, args.target_sha, args.compare_status)
    print(action)
    print(reason, file=sys.stderr)
    return 0 if action != "refuse" else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description="Release-gated live branch verification helpers.")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_parse = sub.add_parser("parse-protocol", help="Print kProtocolVersion from a protocol.hpp header.")
    p_parse.add_argument("header", default=os.path.join("include", "ants_net", "protocol.hpp"), nargs="?")
    p_parse.set_defaults(func=_cmd_parse_protocol)

    p_rel = sub.add_parser("check-release-assets", help="Verify published release JSON has installers + updater manifests.")
    p_rel.add_argument("--file", default="-", help="Path to JSON file or '-' for stdin.")
    p_rel.set_defaults(func=_cmd_check_release_assets)

    p_hot = sub.add_parser("check-hotfix", help="Verify hotfix promotion respects kProtocolVersion gating.")
    p_hot.add_argument("--live-protocol", default="")
    p_hot.add_argument("--head-protocol", required=True)
    p_hot.add_argument("--allow-protocol-change", action="store_true")
    p_hot.add_argument("--release-verified", action="store_true")
    p_hot.set_defaults(func=_cmd_check_hotfix)

    p_ff = sub.add_parser("check-fast-forward", help="Verify refs/heads/live update is a strict fast-forward.")
    p_ff.add_argument("--current-sha", default="")
    p_ff.add_argument("--target-sha", required=True)
    p_ff.add_argument("--compare-status", default="")
    p_ff.set_defaults(func=_cmd_check_fast_forward)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
