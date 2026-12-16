#!/usr/bin/env python3
"""Filter and summarize deterministic --bot-trace JSONL telemetry files.

Usage:
    python3 tools/bot_trace_filter.py trace.jsonl --summary
    python3 tools/bot_trace_filter.py trace.jsonl --seat 0 --ant 12 --tick-min 200 --tick-max 800
    python3 tools/bot_trace_filter.py trace.jsonl --type command --reason filtered
    python3 tools/bot_trace_filter.py trace.jsonl --phase protect_lead --transitions-only
    python3 tools/bot_trace_filter.py trace.jsonl --seat 1 --format jsonl
"""
from __future__ import annotations

import argparse
from collections import Counter
import json
import sys
from typing import Any, Dict, Iterable, List, Optional, TextIO


def iter_records(stream: Iterable[str]) -> Iterable[Dict[str, Any]]:
    for lineno, raw in enumerate(stream, 1):
        line = raw.strip()
        if not line:
            continue
        try:
            obj = json.loads(line)
        except json.JSONDecodeError as exc:
            raise ValueError(f"line {lineno}: invalid JSON: {exc}") from exc
        if isinstance(obj, dict):
            yield obj


def record_matches(
    rec: Dict[str, Any],
    *,
    seat: Optional[int] = None,
    ant: Optional[int] = None,
    tick_min: Optional[int] = None,
    tick_max: Optional[int] = None,
    rec_type: Optional[str] = None,
    phase: Optional[str] = None,
    reason: Optional[str] = None,
    transitions_only: bool = False,
) -> bool:
    if seat is not None and rec.get("seat") != seat:
        return False
    tick = rec.get("tick")
    if tick_min is not None and (not isinstance(tick, int) or tick < tick_min):
        return False
    if tick_max is not None and (not isinstance(tick, int) or tick > tick_max):
        return False
    rtype = rec.get("type")
    if rec_type is not None and rtype != rec_type:
        return False
    if phase is not None:
        if rtype != "look" or phase not in (rec.get("phases") or ()):
            return False
    if transitions_only:
        if rtype != "look":
            return False
        trs = rec.get("transitions") or ()
        if ant is not None:
            if not any(t.get("ant") == ant for t in trs):
                return False
        elif not trs:
            return False
    if reason is not None:
        needle = reason.lower()
        r_val = str(rec.get("reason", "")).lower()
        f_val = str(rec.get("fate", "")).lower()
        s_val = str(rec.get("status", "")).lower()
        if needle not in r_val and needle not in f_val and needle not in s_val:
            return False
    if ant is not None:
        if rtype == "look":
            ants = rec.get("ants") or ()
            trs = rec.get("transitions") or ()
            props = rec.get("proposed") or ()
            in_ants = any(a.get("id") == ant for a in ants)
            in_trs = any(t.get("ant") == ant for t in trs)
            in_props = any(ant in (p.get("ants") or ()) for p in props)
            if not (in_ants or in_trs or in_props):
                return False
        else:
            if ant not in (rec.get("ants") or ()):
                return False
    return True


def format_record_line(rec: Dict[str, Any], ant: Optional[int] = None, show_ants: bool = False) -> str:
    rtype = rec.get("type", "?")
    tick = rec.get("tick", 0)
    seat = rec.get("seat", "?")
    if rtype == "look":
        phases = ",".join(rec.get("phases") or ()) or "-"
        st = rec.get("standing") or {}
        cands = rec.get("candidates") or {}
        trs = rec.get("transitions") or []
        if ant is not None:
            trs = [t for t in trs if t.get("ant") == ant]
        tr_text = " ".join(f"#{t['ant']}:{t['from']}->{t['to']}(hp={t['hp']})" for t in trs)
        props = rec.get("proposed") or []
        if ant is not None:
            props = [p for p in props if ant in (p.get("ants") or ())]
        prop_text = " ".join(f"{p['cmd']}{p.get('ants', [])}@({p['x']},{p['y']})" for p in props)
        parts = [
            f"t={tick:>5} s{seat} LOOK",
            f"score={rec.get('score', 0)}",
            f"war={st.get('war', 0)}",
        ]
        if st.get("pressure", 0):
            parts.append(f"pres={st['pressure']}%(-{st.get('deficit', 0)})")
        if st.get("guard"):
            parts.append("guard=1")
        parts.append(f"phases=[{phases}]")
        sig = []
        if cands.get("active_fights", 0):
            sig.append(f"fights={cands['active_fights']}")
        if cands.get("active_raids", 0):
            sig.append(f"raids={cands['active_raids']}")
        if cands.get("active_heals", 0):
            sig.append(f"heals={cands['active_heals']}")
        if cands.get("retreating_ants", 0):
            sig.append(f"retreat={cands['retreating_ants']}")
        if cands.get("fight_plan_skipped", 0):
            sig.append(f"fp_skip={cands['fight_plan_skipped']}")
        if cands.get("fight_plan_pulls", 0):
            sig.append(f"fp_pull={cands['fight_plan_pulls']}")
        if sig:
            parts.append("sig=[" + ",".join(sig) + "]")
        if show_ants:
            ants = rec.get("ants") or []
            if ant is not None:
                ants = [a for a in ants if a.get("id") == ant]
            if ants:
                parts.append(
                    "ants=["
                    + " ".join(f"#{a['id']}:{a['t']}/{a['task']}(hp={a['hp']}{',R' if a.get('retreat') else ''})" for a in ants)
                    + "]"
                )
        if tr_text:
            parts.append(f"tr=[{tr_text}]")
        if prop_text:
            parts.append(f"prop=[{prop_text}]")
        return " ".join(parts)
    if rtype == "suppress":
        return (
            f"t={tick:>5} s{seat} SUPPRESS reason={rec.get('reason', '?')} "
            f"cmd={rec.get('cmd', '?')} ants={rec.get('ants', [])} @({rec.get('x', 0)},{rec.get('y', 0)})"
        )
    if rtype == "command":
        return (
            f"t={tick:>5} s{seat} CMD fate={rec.get('fate', '?')} reason={rec.get('reason', '?')} "
            f"cmd={rec.get('cmd', '?')} ants={rec.get('ants', [])} @({rec.get('x', 0)},{rec.get('y', 0)})"
        )
    if rtype == "replay_cmd":
        return (
            f"t={tick:>5} s{seat} REPLAY_CMD status={rec.get('status', '?')} "
            f"cmd={rec.get('cmd', '?')} ants={rec.get('ants', [])} @({rec.get('x', 0)},{rec.get('y', 0)})"
        )
    return json.dumps(rec, separators=(",", ":"))


def summarize_records(records: Iterable[Dict[str, Any]]) -> Dict[int, Dict[str, Any]]:
    by_seat: Dict[int, Dict[str, Any]] = {}

    def bucket(seat_id: int) -> Dict[str, Any]:
        if seat_id not in by_seat:
            by_seat[seat_id] = {
                "looks": 0,
                "phases": Counter(),
                "transitions": Counter(),
                "fates": Counter(),
                "filter_reasons": Counter(),
                "suppress_reasons": Counter(),
                "replay_cmds": Counter(),
                "retreat_looks": 0,
                "first_tick": None,
                "last_tick": None,
            }
        return by_seat[seat_id]

    for rec in records:
        seat_id = int(rec.get("seat", 0))
        b = bucket(seat_id)
        tick = rec.get("tick")
        if isinstance(tick, int):
            if b["first_tick"] is None or tick < b["first_tick"]:
                b["first_tick"] = tick
            if b["last_tick"] is None or tick > b["last_tick"]:
                b["last_tick"] = tick
        rtype = rec.get("type")
        if rtype == "look":
            b["looks"] += 1
            for ph in rec.get("phases") or ():
                b["phases"][ph] += 1
            for tr in rec.get("transitions") or ():
                b["transitions"][f"{tr.get('from', '?')}->{tr.get('to', '?')}"] += 1
            cands = rec.get("candidates") or {}
            if cands.get("retreating_ants", 0) > 0:
                b["retreat_looks"] += 1
        elif rtype == "suppress":
            b["suppress_reasons"][rec.get("reason", "unknown")] += 1
        elif rtype == "command":
            fate = rec.get("fate", "unknown")
            b["fates"][fate] += 1
            if fate != "sent":
                b["filter_reasons"][f"{fate}:{rec.get('reason', 'unknown')}"] += 1
        elif rtype == "replay_cmd":
            b["replay_cmds"][rec.get("status", "unknown")] += 1
    return by_seat


def print_summary(summary: Dict[int, Dict[str, Any]], out: TextIO) -> None:
    if not summary:
        out.write("No matching trace records.\n")
        return
    for seat_id in sorted(summary):
        b = summary[seat_id]
        span = f"{b['first_tick']}..{b['last_tick']}" if b["first_tick"] is not None else "-"
        out.write(f"Seat {seat_id} (ticks {span}): looks={b['looks']} retreat_looks={b['retreat_looks']}\n")
        if b["phases"]:
            ph = ", ".join(f"{k}={v}" for k, v in b["phases"].most_common(8))
            out.write(f"  phases: {ph}\n")
        if b["fates"]:
            ft = ", ".join(f"{k}={v}" for k, v in b["fates"].most_common())
            out.write(f"  commands: {ft}\n")
        if b["filter_reasons"]:
            fr = ", ".join(f"{k}={v}" for k, v in b["filter_reasons"].most_common(8))
            out.write(f"  non-sent reasons: {fr}\n")
        if b["suppress_reasons"]:
            sr = ", ".join(f"{k}={v}" for k, v in b["suppress_reasons"].most_common(8))
            out.write(f"  suppressed: {sr}\n")
        if b["replay_cmds"]:
            rc = ", ".join(f"{k}={v}" for k, v in b["replay_cmds"].most_common())
            out.write(f"  replay_cmds: {rc}\n")
        if b["transitions"]:
            tr = ", ".join(f"{k}={v}" for k, v in b["transitions"].most_common(8))
            out.write(f"  top transitions: {tr}\n")


def parse_args(argv: Optional[List[str]] = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(description="Filter and summarize --bot-trace JSONL files.")
    p.add_argument("path", nargs="?", default="-", help="JSONL trace file path, or '-' for stdin")
    p.add_argument("--seat", type=int, default=None, help="Filter to seat 0..3")
    p.add_argument("--ant", type=int, default=None, help="Filter to ant id")
    p.add_argument("--tick-min", type=int, default=None, help="Minimum tick (inclusive)")
    p.add_argument("--tick-max", type=int, default=None, help="Maximum tick (inclusive)")
    p.add_argument("--type", dest="rec_type", choices=["look", "suppress", "command", "replay_cmd"], default=None, help="Filter by record type")
    p.add_argument("--phase", default=None, help="Filter looks containing a tactical phase (e.g. protect_lead)")
    p.add_argument("--reason", default=None, help="Substring filter on reason/fate/status (case-insensitive)")
    p.add_argument("--transitions-only", action="store_true", help="Only emit look records with ant task transitions")
    p.add_argument("--ants", action="store_true", help="Include every ant's assigned task, HP, and retreat flag on look lines")
    p.add_argument("--summary", action="store_true", help="Print per-seat summary instead of per-record lines")
    p.add_argument("--format", choices=["table", "jsonl"], default="table", help="Output format when not --summary")
    p.add_argument("--limit", type=int, default=0, help="Maximum records to print (0 = unlimited)")
    return p.parse_args(argv)


def run(argv: Optional[List[str]] = None, stdin: TextIO = sys.stdin, stdout: TextIO = sys.stdout) -> int:
    args = parse_args(argv)
    if args.path == "-":
        stream: Iterable[str] = stdin
        closer = None
    else:
        closer = open(args.path, "r", encoding="utf-8")
        stream = closer
    try:
        matched = [
            rec
            for rec in iter_records(stream)
            if record_matches(
                rec,
                seat=args.seat,
                ant=args.ant,
                tick_min=args.tick_min,
                tick_max=args.tick_max,
                rec_type=args.rec_type,
                phase=args.phase,
                reason=args.reason,
                transitions_only=args.transitions_only,
            )
        ]
    finally:
        if closer is not None:
            closer.close()

    if args.summary:
        print_summary(summarize_records(matched), stdout)
        return 0

    count = 0
    for rec in matched:
        if args.limit > 0 and count >= args.limit:
            break
        if args.format == "jsonl":
            stdout.write(json.dumps(rec, separators=(",", ":")) + "\n")
        else:
            stdout.write(format_record_line(rec, ant=args.ant, show_ants=args.ants) + "\n")
        count += 1
    return 0


def main() -> int:
    return run()


if __name__ == "__main__":
    sys.exit(main())
