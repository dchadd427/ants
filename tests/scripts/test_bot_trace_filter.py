#!/usr/bin/env python3
"""Unit tests for tools/bot_trace_filter.py (--bot-trace JSONL CLI filter & summary)."""
import io
import json
import os
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools"))
import bot_trace_filter as btf  # noqa: E402


SAMPLE_RECORDS = [
    {
        "type": "look",
        "tick": 20,
        "seat": 0,
        "kind": "standard",
        "level": "hard",
        "style": "aggressive",
        "mode": "highest-score",
        "score": 120,
        "eggs": 3,
        "ticks_left": 5000,
        "surplus": 1,
        "phases": ["raid_pressure", "wall_demand"],
        "standing": {"leader": 1, "leader_score": 180, "behind": False, "ahead": False, "deficit": 60, "pressure": 20, "tier": 1, "war": 1, "guard": False},
        "wants": {"bomber": 1, "fire": 1, "thief": 1, "combat": 1, "swimmer": 0},
        "candidates": {"wall_keeper": 3, "raids_launching": True, "active_raids": 1, "active_fights": 0, "active_heals": 0, "active_thief_guards": 0, "active_opportunities": 0, "fight_plan_engagements": 0, "fight_plan_skipped": 1, "fight_plan_pulls": 0, "low_hp_ants": 0, "retreating_ants": 0},
        "ants": [{"id": 3, "t": "fire", "x": 10, "y": 12, "hp": 10, "hold": False, "task": "walls", "prev": "none", "retreat": False}],
        "transitions": [{"ant": 3, "from": "none", "to": "walls", "hp": 10, "x": 10, "y": 12}],
        "proposed": [{"cmd": "special", "prio": "normal", "ants": [3], "x": 11, "y": 12, "owner": "walls"}],
    },
    {
        "type": "suppress",
        "tick": 40,
        "seat": 0,
        "reason": "reach_guard",
        "cmd": "move",
        "ants": [5],
        "x": 20,
        "y": 21,
    },
    {
        "type": "command",
        "tick": 44,
        "seat": 0,
        "fate": "sent",
        "reason": "ok",
        "cmd": "special",
        "ants": [3],
        "x": 11,
        "y": 12,
    },
    {
        "type": "command",
        "tick": 60,
        "seat": 1,
        "fate": "filtered",
        "reason": "powerup_without_pickup",
        "cmd": "move",
        "ants": [9],
        "x": 14,
        "y": 15,
    },
    {
        "type": "look",
        "tick": 80,
        "seat": 1,
        "kind": "standard",
        "level": "hard",
        "style": "raider",
        "mode": "highest-score",
        "score": 400,
        "eggs": 2,
        "ticks_left": 900,
        "surplus": 0,
        "phases": ["protect_lead", "thief_guard"],
        "standing": {"leader": 0, "leader_score": 250, "behind": False, "ahead": True, "deficit": 0, "pressure": 0, "tier": 0, "war": 0, "guard": True},
        "wants": {"bomber": 0, "fire": 1, "thief": 0, "combat": 2, "swimmer": 0},
        "candidates": {"wall_keeper": 9, "raids_launching": False, "active_raids": 0, "active_fights": 0, "active_heals": 1, "active_thief_guards": 1, "active_opportunities": 0, "fight_plan_engagements": 2, "fight_plan_skipped": 0, "fight_plan_pulls": 1, "low_hp_ants": 1, "retreating_ants": 1},
        "ants": [{"id": 9, "t": "fire", "x": 45, "y": 40, "hp": 3, "hold": False, "task": "heal", "prev": "walls", "retreat": True}],
        "transitions": [{"ant": 9, "from": "walls", "to": "heal", "hp": 3, "x": 45, "y": 40}],
        "proposed": [],
    },
    {
        "type": "replay_cmd",
        "tick": 82,
        "seat": 1,
        "status": "applied",
        "cmd": "move",
        "ants": [9],
        "x": 42,
        "y": 40,
    },
]


class TestBotTraceFilter(unittest.TestCase):
    def setUp(self) -> None:
        self.jsonl = "\n".join(json.dumps(r, separators=(",", ":")) for r in SAMPLE_RECORDS) + "\n"

    def test_summary_aggregates_all_seats(self) -> None:
        out = io.StringIO()
        rc = btf.run(["--summary", "-"], stdin=io.StringIO(self.jsonl), stdout=out)
        self.assertEqual(rc, 0)
        text = out.getvalue()
        self.assertIn("Seat 0 (ticks 20..44): looks=1 retreat_looks=0", text)
        self.assertIn("suppressed: reach_guard=1", text)
        self.assertIn("Seat 1 (ticks 60..82): looks=1 retreat_looks=1", text)
        self.assertIn("protect_lead=1", text)
        self.assertIn("filtered:powerup_without_pickup=1", text)
        self.assertIn("replay_cmds: applied=1", text)
        self.assertIn("walls->heal=1", text)

    def test_filters_by_seat_ant_tick_phase_reason_and_jsonl(self) -> None:
        out = io.StringIO()
        rc = btf.run(["--seat", "1", "--phase", "protect_lead", "--transitions-only", "--format", "jsonl", "-"], stdin=io.StringIO(self.jsonl), stdout=out)
        self.assertEqual(rc, 0)
        lines = [json.loads(ln) for ln in out.getvalue().splitlines() if ln.strip()]
        self.assertEqual(len(lines), 1)
        self.assertEqual(lines[0]["tick"], 80)

        out2 = io.StringIO()
        rc2 = btf.run(["--reason", "reach_guard", "-"], stdin=io.StringIO(self.jsonl), stdout=out2)
        self.assertEqual(rc2, 0)
        self.assertIn("SUPPRESS reason=reach_guard", out2.getvalue())

        out3 = io.StringIO()
        rc3 = btf.run(["--ant", "9", "--tick-min", "50", "--tick-max", "70", "-"], stdin=io.StringIO(self.jsonl), stdout=out3)
        self.assertEqual(rc3, 0)
        self.assertIn("CMD fate=filtered reason=powerup_without_pickup", out3.getvalue())
        self.assertNotIn("LOOK", out3.getvalue())

    def test_reads_from_file_path(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            path = os.path.join(td, "sample.jsonl")
            with open(path, "w", encoding="utf-8", newline="\n") as fh:
                fh.write(self.jsonl)
            out = io.StringIO()
            rc = btf.run(["--type", "command", "--limit", "1", path], stdout=out)
            self.assertEqual(rc, 0)
            lines = [ln for ln in out.getvalue().splitlines() if ln.strip()]
            self.assertEqual(len(lines), 1)
            self.assertIn("CMD fate=sent", lines[0])

    def test_ants_and_replay_cmd_formatting(self) -> None:
        out = io.StringIO()
        rc = btf.run(["--seat", "1", "--ants", "-"], stdin=io.StringIO(self.jsonl), stdout=out)
        self.assertEqual(rc, 0)
        text = out.getvalue()
        self.assertIn("guard=1", text)
        self.assertIn("sig=[heals=1,retreat=1,fp_pull=1]", text)
        self.assertIn("ants=[#9:fire/heal(hp=3,R)]", text)
        self.assertIn("REPLAY_CMD status=applied cmd=move ants=[9] @(42,40)", text)


if __name__ == "__main__":
    unittest.main()
