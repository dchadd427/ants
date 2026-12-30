#!/usr/bin/env python3
"""Mine decided human vs bot matches from Match History JSON or verified recordings."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
import subprocess
import sys


def records(path, engine, maps):
    if path.is_dir():
        for file in sorted(path.rglob("*.antsrep")):
            yield from records(file, engine, maps)
    elif path.suffix.lower() == ".antsrep":
        command = [engine, str(path)] + ([maps] if maps else [])
        result = subprocess.run(command, capture_output=True, encoding="utf-8")
        if result.returncode:
            print(f"Skipping {path.name} (unverified recording)", file=sys.stderr)
            return
        yield dict(json.loads(result.stdout), file=path.name, id=path.stem)
    else:
        data = json.loads(path.read_text(encoding="utf-8-sig"))
        if isinstance(data, list):
            yield from data
        elif isinstance(data, dict):
            yield from data.get("history", data.get("items", [data]))
        else:
            raise ValueError("Expected a history page, record, or list")


def cell(value):
    return " ".join(str(value).split()).replace("|", "&#124;").replace("<", "&lt;")


def summary(matches):
    totals = defaultdict(list)
    victories = []
    seen = set()
    for match in matches:
        if not isinstance(match, dict) or match.get("result", "decided") != "decided":
            continue
        seats = match.get("seats")
        if not isinstance(seats, list) or not all(isinstance(s, dict) for s in seats):
            continue
        humans = [s for s in seats if not s.get("bot")]
        bots = [s for s in seats if s.get("bot")]
        fmt = f"{len(humans)}v{len(bots)}"
        if fmt not in ("1v1", "1v2", "2v2") or match.get("finished") is False or match.get("draw"):
            continue
        # Ordinary history calls a pair against a solo player 2v1, irrespective of which side is human.
        if len(seats) > 2:
            sides = {frozenset(s.get("seat") for s in team) for team in (humans, bots)}
            rows = match.get("rows", [])
            if (len(rows) != 2 or len({s.get("seat") for s in seats}) != len(seats)
                    or sides != {frozenset(r["seats"]) for r in rows}):
                continue
        won = match.get("human_won", humans[0].get("winner"))
        if (type(won) is not bool or any(s.get("winner", won) is not won for s in humans)
                or any(s.get("winner", not won) is not (not won) for s in bots)):
            continue
        mid = match.get("id") or Path(match.get("file", "")).stem
        if not mid or mid in seen:
            continue
        seen.add(mid)
        key = (cell(match.get("map", "?")), cell(match.get("mode", "?")), fmt)
        totals[key].append(won)
        if won:
            margin = sum(s["score"] for s in humans) - sum(s["score"] for s in bots)
            tiers = " + ".join(sorted({cell(s["bot"]) for s in bots}))
            seconds = int(match.get("seconds", match.get("turns", 0) // 20))
            file = match.get("file") or ("removed" if match.get("recording") == "removed" else mid + ".antsrep")
            victories.append(f"| {cell(mid)} | {key[0]} | {key[1]} | {fmt} | {tiers} | {margin:+d} | "
                             f"{seconds // 60}:{seconds % 60:02d} | {cell(file)} |")
    lines = ["# Human victories against bots", "", "| Map | Mode | Format | Wins / matches | Win rate |", "|---|---|---|---:|---:|"]
    for (name, mode, fmt), results in sorted(totals.items()):
        lines.append(f"| {name} | {mode} | {fmt} | {sum(results)} / {len(results)} | {sum(results)/len(results):.1%} |")
    lines.extend(["", f"## Winning replays ({len(victories)})", "",
                  "| Match | Map | Mode | Format | Bot | Margin | Duration | Replay |", "|---|---|---|---|---|---:|---:|---|"])
    return "\n".join(lines + victories)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inputs", nargs="+", type=Path)
    parser.add_argument("--engine", default="replay_history", help="Path to the replay_history executable")
    parser.add_argument("--maps", help="Map directory for raw recordings")
    args = parser.parse_args()
    try:
        print(summary(row for path in args.inputs for row in records(path, args.engine, args.maps)))
    except (OSError, ValueError, KeyError, TypeError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
