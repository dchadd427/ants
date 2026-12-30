#!/usr/bin/env python3
"""CommanderBot Hall-of-Fame Elo league and parameter tuner (Issue #672, docs/COMMANDER_BOT.md "Phase 17").

usage: league.py [--smoke | --benchmark] [--arena EXE] [--threads N] [--hof DIR] [--out DIR] [--candidates N] [--rng-seed N]
                 [--no-docs] [--quick]

Every match is a CommanderBot seat against one opponent, played by bot_arena with --rotate (both seat orders on the
same seed: seat 0 wins most 187 duels, so a one-sided schedule is not a measurement) and --no-wall-time (reports are
bit-reproducible). The tuner never changes the shipped defaults: it only writes a *proposed* hof/champion_N.json for a
human to review and port into CommanderParams.

Pipeline of a full run:
  1. Load the Hall of Fame (hof/champion_*.json). champion_0.json is the Phase 16 defaults (bot_arena --print-commander-params).
  2. Successive halving: N mutants of the newest champion play the champion on screen seeds, the better half plays more
     seeds, the finalists play the most seeds plus the Specialist Gauntlet. Search seeds are below 1000.
  3. Promotion gate for the best finalist, on held-out seeds 1000+:
       - Wilson 95% lower bound of its points rate against the champion > 50% (score maps and 187 maps; POPcOrN,
         HELLRAISER and ISLANDS are left out of 187 because no walk joins their hills),
       - no league member or specialist against which it scores more than 2 points (percent) worse than the champion,
       - every gate match passes --replay-check,
       - StandardBot self-play is byte-identical with and without the candidate's --params file.
  4. Elo (Bradley-Terry fit, champion_0 = 1500) over every game of the run; report.md and ratings.json in --out.
  5. A passing candidate becomes hof/champion_N.json with "status": "proposed", and the league block of
     docs/COMMANDER_BOT.md is refreshed (--no-docs skips that).

--smoke runs the same pipeline on TINY and SMALL with full matches in well under two minutes and checks the mechanics (reports parse,
replay check, StandardBot identity, Elo, proposal writer, docs block writer on a scratch copy). Nothing in hof/ or docs/
is touched. --benchmark plays a fixed full-length Commander vs Standard schedule and prints games per hour.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_HOF = ROOT / "tools" / "league_hof"
DOC = ROOT / "docs" / "COMMANDER_BOT.md"
DOC_BEGIN = "<!-- league:begin -->"
DOC_END = "<!-- league:end -->"

SCORE_MAPS = ["TREASURE", "SMALL", "MEDIUM", "GAUNTLET", "TINY", "ISLANDS",
              "Community-Maps/Bombz Away.lvl", "Community-Maps/HELLRAISER.lvl", "Community-Maps/POPcOrN.lvl"]
# 187 needs a walk between the hills: every game on these maps is a 0-0 draw.
NO_187 = {"ISLANDS", "Community-Maps/HELLRAISER.lvl", "Community-Maps/POPcOrN.lvl"}
K187_MAPS = [m for m in SCORE_MAPS if m not in NO_187]

# The Specialist Gauntlet: the live opponent, the bench bots and Commander styles pinned at the Phase 16 defaults.
GAUNTLET = {
    "standard": "standard:hard",
    "aggressor": "aggressor:hard",
    "rusher": "rusher:hard",
    "saboteur": "saboteur:hard",
    "doser": "doser:hard",
    "turtle": "turtle:hard",
    "predator": "predator:hard",
    "gang": "gang:hard",
    # Phase 18: the two playbook specialists play their own playbook (and nothing else besides Eco).
    "bomber_siege": "commander+playbook_fire=0,playbook_raid=0,playbooks=1,style=siege:hard",
    "fire_base_burner": "commander+playbook_cutoff=0,playbook_raid=0,playbooks=1,style=thief:hard",
    "combat_rush": "commander:hard:raider",
    "eco_greedy": "commander:hard:eco",
}

# Knobs removed in #701: legacy Hall of Fame JSONs that carry them at their old default (0)
# still load cleanly; nonzero values fail loudly just like C++ set_commander_param().
RETIRED_KNOBS = frozenset({"cheerio_reserve", "team_control", "team_assist", "team_rally"})

# Search space: (low, high, step). Bounds sit inside the C++ limits of commander_knobs().
SPACE = {
    "goal_economy": (60, 160, 10),
    "goal_defend": (120, 400, 20),
    "goal_raid": (60, 260, 10),
    "raid_min_loot": (0, 200, 10),
    "goal_breach": (80, 300, 10),
    "goal_island": (60, 260, 10),
    "goal_endgame": (100, 300, 10),
    "goal_decisive": (200, 800, 25),
    "challenger_lead_percent": (100, 200, 5),
    "defend_ticks": (60, 600, 20),
    "contested_ticks": (60, 600, 20),
    "contested_fighters": (1, 5, 1),
    "eco_bonus": (0, 150, 5),
    "siege_breach_bonus": (0, 150, 5),
    "siege_bomber_pickup": (0, 10, 1),
    "contested_trip_percent": (0, 600, 25),
    "pack_per_target": (1, 4, 1),
    "pack_crowd": (1, 6, 1),
    "pack_hp_weight": (0, 100, 5),
    "pack_regap_ticks": (0, 40, 2),
    "chase_timeout_ticks": (0, 600, 20),
    "retaliate_ticks": (0, 120, 10),
    "drown_aim_tiles": (0, 6, 1),
    "rejoin_reach": (0, 20, 1),
    # Phase 18 adaptive playbooks and the situational Cheerio reserve.
    "playbooks": (0, 1, 1),
    "playbook_eco": (40, 200, 10),
    "playbook_raid": (40, 200, 10),
    "playbook_fire": (0, 250, 10),
    "playbook_cutoff": (0, 250, 10),
    "playbook_stall_ticks": (400, 3600, 100),
    "playbook_pivot_percent": (0, 100, 5),
    "fire_base_radius": (0, 10, 1),
    "fire_min_traffic": (1, 10, 1),
    "cutoff_min_food": (0, 1000, 50),
    "cutoff_min_detour": (0, 200, 5),
    "cutoff_self_percent": (100, 200, 5),
    "cutoff_trench_tiles": (1, 6, 1),
    "cheerio_situational": (0, 1, 1),
    "cheerio_tight_margin": (0, 1000, 50),
    "cheerio_threat_radius": (2, 20, 1),
    # Phase 19 escorted Fire Base-Burn and Bomber Cut-Off timing.
    "fire_escort_min": (0, 3, 1),
    "fire_escort_radius": (2, 10, 1),
    "cutoff_min_tick": (0, 3600, 150),
    "cutoff_min_gain": (0, 1000, 25),
    "cutoff_threat_radius": (0, 12, 1),
    # Phase 20 2v2 team coordination and early rush guard.
    "team_coord": (0, 1, 1),
    "team_yield_percent": (40, 120, 10),
    "team_pile_crowd": (0, 6, 1),
    "team_defend_radius": (6, 30, 2),
    "team_focus_radius": (2, 12, 1),
    "team_assist_reach": (2, 14, 2),
    "team_worker_fights": (0, 1, 1),
    "rush_guard": (0, 1, 1),
    "rush_window_ticks": (1200, 7200, 600),
    "rush_radius": (6, 24, 2),
    "rush_line_radius": (1, 6, 1),
    "rush_defenders": (1, 4, 1),
    # Phase 21 Bomber and Fire Ant meta.
    "bomber_meta": (0, 1, 1),
    "bomb_hat_reach": (8, 40, 4),
    "bomb_duel_hat_reach": (0, 30, 2),
    "bomb_perimeter": (0, 6, 1),
    "bomb_ring": (3, 10, 1),
    "bomb_lane_gap": (1, 4, 1),
    "bomb_fight_reach": (0, 10, 1),
    "bomb_defuse_radius": (0, 20, 2),
    "torch_lock": (0, 1, 1),
    "torch_far": (8, 40, 4),
    "torch_window_ticks": (0, 9600, 600),
    "torch_hunt_reach": (0, 10, 1),
    # Phase 22 human-playtest fixes (#691). The team_* ones act only with an ally (TEAM_ONLY).
    "thief_guard": (0, 1, 1),
    "thief_guard_radius": (3, 16, 1),
    "thief_guard_reach": (4, 16, 1),
    "thief_guard_workers": (0, 4, 1),
    # 0/1 only: in a duel 2 acts exactly as 1, and in a team run it adds the 2v2 mid-game lock that cost MEDIUM
    # (114 -> 109.5 of 120). A team run may still pass torch_opportunist=2 through --params.
    "torch_opportunist": (0, 1, 1),
    "torch_open_tick": (0, 9600, 600),
    "torch_hat_radius": (0, 16, 2),
    "bomb_duel_near": (0, 16, 1),
    "bomb_duel_far": (10, 40, 2),
    "bomb_duel_after": (0, 3600, 300),
    "team_supply_flow": (0, 1, 1),
    "team_hatch_cap": (2, 6, 1),
    # Phase 23 (#699): zero-idle Combat Ants and offensive base mines. 1 acts only with an ally and 2 adds duels, so they
    # are TEAM_ONLY: a duel mutant at 1 would change nothing, and 2 lost TREASURE duels to Standard (docs/COMMANDER_BOT.md).
    "combat_harvest": (0, 2, 1),
    "combat_leash": (2, 10, 1),
    "combat_contest_radius": (3, 12, 1),
    "base_bomb": (0, 2, 1),
    "base_bomb_count": (1, 4, 1),
    "base_bomb_guard": (3, 12, 1),
    "base_bomb_reach": (10, 60, 5),
    # Phase 24 (#703): contested-midfield-first harvesting. 1 acts only with an ally and 2 adds duels, so they are
    # TEAM_ONLY too: 2 lost TREASURE duels to Standard (25 -> 20 of 40, docs/COMMANDER_BOT.md).
    "midfield_first": (0, 2, 1),
    "midfield_rate_percent": (20, 100, 10),
    # Phase 24.1: a shut lock keeps its Fire Ant from this long before its first wall goes out (torch_ gates torch_lock).
    "torch_relight_ticks": (0, 3600, 300),
    # Phase 25 (#711): hole rings kept alive. ring_keep / ring_lock at 1 and ally_ring act only with an ally (2 adds
    # duels), so they are TEAM_ONLY with ring_keep / ring_lock capped at 1 in duels like the Phase 23/24 switches.
    "ring_keep": (0, 2, 1),
    "ring_refresh_ticks": (0, 3000, 150),
    "ring_clear": (1, 12, 1),
    "ring_lock": (0, 2, 1),
    "ring_thefts": (0, 8, 1),
    "ally_ring": (0, 1, 1),
    "ally_ring_far": (4, 30, 2),
    # Phase 26 (#724): Hard CommanderBot Tier-1 survival & recovery.
    "cage_breach": (0, 1, 1),
    "smart_clicks": (0, 1, 1),
    "chase_leash": (0, 1, 1),
    "peel_defense": (0, 1, 1),
    "shore_safety": (0, 1, 1),
    "island_survival": (0, 1, 1),
    "colony_hygiene": (0, 1, 1),
}
# On/off switches: a mutation flips them (15% of the times one is drawn) instead of stepping.
# cheerio_reserve, team_control, team_assist and team_rally were removed (#701): their non-default play lost.
FLAGS = {"playbooks", "cheerio_situational", "team_coord", "team_worker_fights", "rush_guard",
         "bomber_meta", "torch_lock", "thief_guard", "torch_opportunist", "team_supply_flow", "ally_ring",
         "cage_breach", "smart_clicks", "chase_leash", "peel_defense", "shore_safety", "island_survival",
         "colony_hygiene"}
# A knob that only acts under a switch turns the switch on when a mutation changes it (#681): otherwise a
# mutated playbook or situational-reserve knob is a no-op while its switch is 0 and the search wastes the child.
GATED_BY = {
    "playbooks": ("playbook_", "fire_", "cutoff_"),
    "cheerio_situational": ("cheerio_tight_margin", "cheerio_threat_radius"),
    "team_coord": ("team_",),
    "rush_guard": ("rush_",),
    "bomber_meta": ("bomb_",),
    "torch_lock": ("torch_",),
    "thief_guard": ("thief_guard_",),
    "torch_opportunist": ("torch_open_tick", "torch_hat_radius"),
}


# Knobs that only act with an ally. Every league match is a 1v1 duel, so mutating one is a no-op that wastes the child
# (about 12% of draws before Phase 21's refinement). They stay in SPACE, FLAGS and --params so a team run can set them.
TEAM_ONLY = ("team_", "bomb_hat_reach", "combat_", "base_bomb", "midfield_", "ring_", "ally_ring")


# The largest value a 1v1 mutant may carry: torch_opportunist=2 only adds the losing 2v2 lock (#691), and
# combat_harvest=2 / base_bomb=2 switch the Phase 23 2v2 features on in duels, where TREASURE lost (#699), and
# midfield_first=2 does the same for Phase 24's midfield-first harvest (#703), and ring_keep=2 / ring_lock=2 for Phase
# 25's hole rings (#711).
DUEL_CAPS = {"torch_opportunist": 1, "combat_harvest": 1, "base_bomb": 1, "midfield_first": 1, "ring_keep": 1, "ring_lock": 1}


def duel_keys() -> list:
    """The SPACE knobs a 1v1 mutation may draw."""
    return sorted(k for k in SPACE if not k.startswith(TEAM_ONLY))


def gate_switches(child: dict, changed: set) -> dict:
    """Turns on the switch of every gated knob in `changed` (a switch the mutation itself flipped stays as flipped)."""
    for switch, prefixes in GATED_BY.items():
        if switch not in changed and any(k != switch and k.startswith(prefixes) for k in changed):
            child[switch] = 1
    return child


@dataclass
class Schedule:
    score_maps: list
    k187_maps: list
    ticks: int = 0                      # 0: full matches
    gauntlet: dict = field(default_factory=dict)


@dataclass
class Stage:
    name: str
    seeds: str
    keep: int
    gauntlet_seeds: str = ""            # the last stage also plays the Specialist Gauntlet on these seeds (Elo)


@dataclass
class Config:
    schedule: Schedule
    stages: list
    gate_seeds: str
    gate_gauntlet: dict
    candidates: int
    max_regression: float = 2.0
    smoke: bool = False


def full_config(candidates: int, quick: bool) -> Config:
    if quick:
        stages = [Stage("screen", "1..2", max(2, candidates // 2)), Stage("mid", "3..6", max(1, candidates // 4)),
                  Stage("final", "7..14", 1, "7..8")]
        return Config(Schedule(SCORE_MAPS, K187_MAPS, 0, GAUNTLET), stages, "1000..1009", GAUNTLET, candidates)
    stages = [Stage("screen", "1..4", max(2, candidates // 2)), Stage("mid", "5..16", max(1, candidates // 4)),
              Stage("final", "17..48", 1, "17..24")]
    return Config(Schedule(SCORE_MAPS, K187_MAPS, 0, GAUNTLET), stages, "1000..1029", GAUNTLET, candidates)


def smoke_config() -> Config:
    gauntlet = {"standard": "standard:hard", "rusher": "rusher:hard", "bomber_siege": GAUNTLET["bomber_siege"]}
    stages = [Stage("screen", "1", 2), Stage("mid", "2", 1), Stage("final", "3", 1, "3")]
    return Config(Schedule(["TINY", "SMALL"], ["TINY"], 0, gauntlet), stages, "1000..1001", gauntlet, 4, smoke=True)


# ----------------------------------------------------------------------------------------------------------------------
# bot_arena
# ----------------------------------------------------------------------------------------------------------------------

def find_arena(given: str | None) -> Path:
    if given:
        p = Path(given)
        if not p.is_file():
            sys.exit(f"league: no bot_arena at {p}")
        return p.resolve()
    for rel in ("build/Release/bot_arena.exe", "build/bot_arena.exe", "build/bot_arena", "build/RelWithDebInfo/bot_arena.exe",
                "build-release/bot_arena", "build/Debug/bot_arena.exe"):
        p = ROOT / rel
        if p.is_file():
            return p
    sys.exit("league: bot_arena not found; build it (cmake --build build --config Release --target bot_arena) or pass --arena")


class Arena:
    def __init__(self, exe: Path, threads: int, scratch: Path):
        self.exe = exe
        self.threads = threads
        self.scratch = scratch
        self.games = 0
        self.seconds = 0.0
        self.runs = 0

    def defaults(self) -> dict:
        out = subprocess.run([str(self.exe), "--print-commander-params"], cwd=ROOT, capture_output=True, text=True, check=True)
        return json.loads(out.stdout)

    def play(self, maps: list, seeds: str, seats: list, mode187: bool = False, ticks: int = 0, replay_check: bool = False,
             extra: list | None = None) -> dict:
        self.runs += 1
        report = self.scratch / f"run_{self.runs:05d}.json"
        cmd = [str(self.exe), "--no-wall-time", "--quiet", "--threads", str(self.threads), "--map", ",".join(maps),
               "--seeds", seeds, "--out", str(report)]
        if len(seats) > 1:
            cmd.append("--rotate")
        for i, spec in enumerate(seats):
            cmd += ["--seat", f"{i}={spec}"]
        if mode187:
            cmd += ["--game-mode", "187"]
        if ticks:
            cmd += ["--ticks", str(ticks)]
        if replay_check:
            cmd.append("--replay-check")
        cmd += extra or []
        start = time.monotonic()
        proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        self.seconds += time.monotonic() - start
        if proc.returncode not in (0, 1) or not report.is_file():
            raise RuntimeError(f"bot_arena failed ({proc.returncode}): {' '.join(cmd)}\n{proc.stderr[-2000:]}")
        data = json.loads(report.read_text(encoding="utf-8"))
        report.unlink()
        data["_exit"] = proc.returncode
        self.games += len(data.get("matches", []))
        return data


def spec_of(params: dict, defaults: dict, style: str | None = None) -> str:
    """The seat kind of a parameter set: only the knobs that differ from the defaults, in a fixed order."""
    diff = [f"{k}={int(params[k])}" for k in sorted(params) if k in defaults and int(params[k]) != int(defaults[k])]
    if style:
        diff.append(f"style={style}")
    return ("commander+" + ",".join(diff) if diff else "commander") + ":hard"


@dataclass
class Tally:
    points: float = 0.0
    games: int = 0
    replay_bad: int = 0
    replay_checked: int = 0

    def add(self, other: "Tally") -> None:
        self.points += other.points
        self.games += other.games
        self.replay_bad += other.replay_bad
        self.replay_checked += other.replay_checked

    @property
    def rate(self) -> float:
        return self.points / self.games if self.games else 0.0


def score_head_to_head(report: dict, mine: str) -> Tally:
    """Points of the seat whose bot text is `mine`: 1 a win, 0.5 a draw, per match."""
    t = Tally()
    for m in report.get("matches", []):
        if not m.get("ok", True):
            continue
        seats = m.get("seats", [])
        own = [s for s in seats if s.get("bot") == mine]
        other = [s for s in seats if s.get("bot") != mine]
        if len(own) != 1 or len(other) != 1:
            continue
        a, b = own[0]["score"], other[0]["score"]
        t.points += 1.0 if a > b else 0.5 if a == b else 0.0
        t.games += 1
        if "replay" in m:
            t.replay_checked += 1
            if not m["replay"].get("ok", False):
                t.replay_bad += 1
    return t


def wilson_lower(points: float, n: int, z: float = 1.96) -> float:
    if n == 0:
        return 0.0
    p = points / n
    denom = 1 + z * z / n
    centre = p + z * z / (2 * n)
    margin = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n))
    return (centre - margin) / denom


# ----------------------------------------------------------------------------------------------------------------------
# Elo
# ----------------------------------------------------------------------------------------------------------------------

class Ledger:
    """Pairwise points between named players; Elo from a Bradley-Terry fit."""

    def __init__(self):
        self.pairs: dict = {}

    def add(self, a: str, b: str, t: Tally) -> None:
        if not t.games:
            return
        key = (a, b)
        pa, n = self.pairs.get(key, (0.0, 0))
        self.pairs[key] = (pa + t.points, n + t.games)

    def players(self) -> list:
        names = set()
        for a, b in self.pairs:
            names.update((a, b))
        return sorted(names)

    def elo(self, anchor: str, iterations: int = 400) -> dict:
        names = self.players()
        if not names:
            return {}
        wins = {n: 0.0 for n in names}
        games = {n: {} for n in names}
        for (a, b), (pa, n) in self.pairs.items():
            wins[a] += pa
            wins[b] += n - pa
            games[a][b] = games[a].get(b, 0) + n
            games[b][a] = games[b].get(a, 0) + n
        # One virtual draw against every opponent keeps an unbeaten or winless player finite.
        gamma = {n: 1.0 for n in names}
        for _ in range(iterations):
            new = {}
            for i in names:
                denom = 0.0
                w = wins[i]
                for j, n in games[i].items():
                    denom += (n + 1) / (gamma[i] + gamma[j])
                    w += 0.5
                new[i] = w / denom if denom else gamma[i]
            norm = math.exp(sum(math.log(v) for v in new.values()) / len(new))
            gamma = {k: v / norm for k, v in new.items()}
        base = gamma.get(anchor, 1.0)
        return {n: round(1500 + 400 * math.log10(gamma[n] / base), 1) for n in names}


# ----------------------------------------------------------------------------------------------------------------------
# Hall of Fame
# ----------------------------------------------------------------------------------------------------------------------

def load_hof(hof: Path) -> list:
    out = []
    for p in hof.glob("champion_*.json"):
        m = re.fullmatch(r"champion_(\d+)\.json", p.name)
        if m:
            data = json.loads(p.read_text(encoding="utf-8"))
            data["_index"] = int(m.group(1))
            data["_path"] = p
            out.append(data)
    out.sort(key=lambda d: d["_index"])
    return out


def write_json(path: Path, data: dict) -> None:
    clean = {k: v for k, v in data.items() if not k.startswith("_")}
    path.write_text(json.dumps(clean, indent=2) + "\n", encoding="utf-8", newline="\n")


def seed_hof(hof: Path, defaults: dict) -> None:
    hof.mkdir(parents=True, exist_ok=True)
    if not (hof / "champion_0.json").exists():
        write_json(hof / "champion_0.json", {"name": "champion_0", "status": "shipped", "source": "Phase 16 defaults",
                                             "params": defaults})


# ----------------------------------------------------------------------------------------------------------------------
# Search
# ----------------------------------------------------------------------------------------------------------------------

def mutate(parent: dict, rng: random.Random, seen: set) -> dict:
    keys = duel_keys()
    for _ in range(200):
        child = dict(parent)
        changed = set()
        for key in rng.sample(keys, rng.choice((1, 1, 2, 2, 3))):
            low, high, step = SPACE[key]
            if key in FLAGS:
                if rng.random() < 0.15:
                    child[key] = 0 if int(child.get(key, 0)) else 1
                    changed.add(key)
                continue
            span = max(1, (high - low) // step)
            jump = rng.choice((-1, 1)) * max(1, int(abs(rng.gauss(0, span / 6)) + 0.5))
            child[key] = min(high, max(low, int(child[key]) + jump * step))
            if child[key] != parent.get(key):
                changed.add(key)
        gate_switches(child, changed)
        # A parent from a team run may carry a value past a duel's range (torch_opportunist=2): clamp it back.
        for key, cap in DUEL_CAPS.items():
            if key in child and int(child[key]) > cap:
                child[key] = cap
        sig = tuple(sorted(child.items()))
        if child != parent and sig not in seen:
            seen.add(sig)
            return child
    raise RuntimeError("league: could not find a fresh mutant")


def head_to_head(arena: Arena, sched: Schedule, seeds: str, mine: str, theirs: str, replay: bool = False) -> Tally:
    total = Tally()
    if sched.score_maps:
        total.add(score_head_to_head(arena.play(sched.score_maps, seeds, [mine, theirs], False, sched.ticks, replay), mine))
    if sched.k187_maps:
        total.add(score_head_to_head(arena.play(sched.k187_maps, seeds, [mine, theirs], True, sched.ticks, replay), mine))
    return total


def gauntlet_run(arena: Arena, sched: Schedule, seeds: str, mine: str, gauntlet: dict, replay: bool = False) -> dict:
    out = {}
    for name, spec in gauntlet.items():
        if spec == mine:
            continue
        out[name] = score_head_to_head(arena.play(sched.score_maps, seeds, [mine, spec], False, sched.ticks, replay), mine)
    return out


def log(msg: str) -> None:
    print(f"[league] {msg}", flush=True)


def search(arena: Arena, cfg: Config, champion: dict, defaults: dict, rng: random.Random, ledger: Ledger) -> list:
    champ_spec = spec_of(champion["params"], defaults)
    seen = {tuple(sorted(champion["params"].items()))}
    pool = [{"name": f"cand_{i}", "params": mutate(champion["params"], rng, seen)} for i in range(cfg.candidates)]
    for c in pool:
        c["tally"] = Tally()
    for stage in cfg.stages:
        for c in pool:
            spec = spec_of(c["params"], defaults)
            t = head_to_head(arena, cfg.schedule, stage.seeds, spec, champ_spec)
            c["tally"].add(t)
            ledger.add(c["name"], champion["name"], t)
            if stage is cfg.stages[-1] and stage.gauntlet_seeds:
                for name, g in gauntlet_run(arena, cfg.schedule, stage.gauntlet_seeds, spec, cfg.schedule.gauntlet).items():
                    ledger.add(c["name"], name, g)
                    c.setdefault("gauntlet", {})[name] = g
        pool.sort(key=lambda c: (-c["tally"].rate, c["name"]))
        log(f"{stage.name}: " + ", ".join(f"{c['name']} {c['tally'].points:g}/{c['tally'].games}" for c in pool))
        pool = pool[:stage.keep]
    return pool


@dataclass
class GateResult:
    passed: bool
    reasons: list
    vs_champion: Tally
    wilson: float
    regressions: dict
    standard_identical: bool


def standard_identity(arena: Arena, params: dict, sched: Schedule, scratch: Path) -> bool:
    """StandardBot self-play must not see the candidate's --params file."""
    pfile = scratch / "candidate_params.json"
    pfile.write_text(json.dumps({"params": params}), encoding="utf-8")
    seats = ["standard:hard", "standard:hard"]
    maps = sched.score_maps[:3]
    plain = arena.play(maps, "1..2", seats, False, sched.ticks)
    tuned = arena.play(maps, "1..2", seats, False, sched.ticks, extra=["--params", str(pfile)])
    plain.pop("_exit", None)
    tuned.pop("_exit", None)
    return json.dumps(plain, sort_keys=True) == json.dumps(tuned, sort_keys=True)


def gate(arena: Arena, cfg: Config, cand: dict, champion: dict, members: list, defaults: dict, ledger: Ledger,
         scratch: Path) -> GateResult:
    mine = spec_of(cand["params"], defaults)
    champ = spec_of(champion["params"], defaults)
    reasons = []
    vs = head_to_head(arena, cfg.schedule, cfg.gate_seeds, mine, champ, replay=True)
    if vs.replay_checked != vs.games:
        reasons.append(f"only {vs.replay_checked} of {vs.games} gate matches were replay-checked")
    ledger.add(cand["name"], champion["name"], vs)
    lb = wilson_lower(vs.points, vs.games)
    if lb <= 0.5:
        reasons.append(f"Wilson lower bound {lb:.3f} vs {champion['name']} is not above 0.5 ({vs.points:g}/{vs.games})")
    replay_bad = vs.replay_bad
    # Every older champion and every specialist: the candidate may not fall more than max_regression points below the champion.
    opponents = dict(cfg.gate_gauntlet)
    for m in members:
        if m["name"] != champion["name"]:
            opponents[m["name"]] = spec_of(m["params"], defaults)
    regressions = {}
    for name, spec in opponents.items():
        c = score_head_to_head(arena.play(cfg.schedule.score_maps, cfg.gate_seeds, [mine, spec], False, cfg.schedule.ticks, True), mine)
        if spec == champ:
            b = Tally(c.games - c.points, c.games, 0)   # the champion plays itself here only when a specialist equals it
        else:
            b = score_head_to_head(arena.play(cfg.schedule.score_maps, cfg.gate_seeds, [champ, spec], False, cfg.schedule.ticks, True), champ)
        ledger.add(cand["name"], name, c)
        ledger.add(champion["name"], name, b)
        replay_bad += c.replay_bad + b.replay_bad
        drop = 100.0 * (b.rate - c.rate)
        regressions[name] = round(drop, 2)
        if drop > cfg.max_regression:
            reasons.append(f"{name}: {100 * c.rate:.1f}% vs the champion's {100 * b.rate:.1f}% ({drop:.1f} points worse)")
    if replay_bad:
        reasons.append(f"{replay_bad} match(es) failed --replay-check")
    identical = standard_identity(arena, cand["params"], cfg.schedule, scratch)
    if not identical:
        reasons.append("StandardBot self-play changed with --params")
    return GateResult(not reasons, reasons, vs, lb, regressions, identical)


# ----------------------------------------------------------------------------------------------------------------------
# Reports
# ----------------------------------------------------------------------------------------------------------------------

def changed_knobs(params: dict, base: dict) -> dict:
    return {k: [base.get(k), v] for k, v in sorted(params.items()) if base.get(k) != v}


def report_md(cfg: Config, champion: dict, finalists: list, result: GateResult | None, ratings: dict, arena: Arena,
              proposal: Path | None) -> str:
    lines = ["# Commander league run", ""]
    gph = 3600.0 * arena.games / arena.seconds if arena.seconds else 0.0
    lines.append(f"Champion: {champion['name']}. {arena.games} games in {arena.seconds:.0f} s ({gph:.0f} games/hour, {arena.threads} threads).")
    lines.append("")
    if finalists:
        best = finalists[0]
        lines.append(f"Best finalist {best['name']}: {best['tally'].points:g}/{best['tally'].games} against the champion in the search.")
        for k, (old, new) in changed_knobs(best["params"], champion["params"]).items():
            lines.append(f"- `{k}`: {old} -> {new}")
        lines.append("")
    if result:
        lines.append(f"Gate: {'PASSED' if result.passed else 'FAILED'}. Held-out {result.vs_champion.points:g}/{result.vs_champion.games}, "
                     f"Wilson lower bound {result.wilson:.3f}. StandardBot identical: {result.standard_identical}.")
        for r in result.reasons:
            lines.append(f"- {r}")
        lines.append("")
        if result.regressions:
            lines.append("| Opponent | Points below the champion |")
            lines.append("| --- | ---: |")
            for name, drop in sorted(result.regressions.items()):
                lines.append(f"| {name} | {drop:+.1f} |")
            lines.append("")
    if proposal:
        lines.append(f"Proposed: `{proposal.name}` (review before porting into CommanderParams).")
        lines.append("")
    lines.append("| Player | Elo |")
    lines.append("| --- | ---: |")
    for name, r in sorted(ratings.items(), key=lambda kv: -kv[1]):
        lines.append(f"| {name} | {r:.0f} |")
    lines.append("")
    return "\n".join(lines)


def update_doc_block(doc: Path, hof_entries: list, ratings: dict) -> None:
    text = doc.read_text(encoding="utf-8", errors="surrogateescape")
    rows = ["| Champion | Status | Elo | Source |", "| --- | --- | ---: | --- |"]
    for h in hof_entries:
        elo = ratings.get(h["name"], h.get("elo"))
        rows.append(f"| {h['name']} | {h.get('status', '')} | {'' if elo is None else f'{elo:.0f}'} | {h.get('source', '')} |")
    block = DOC_BEGIN + "\n" + "\n".join(rows) + "\n" + DOC_END
    if DOC_BEGIN in text and DOC_END in text:
        text = re.sub(re.escape(DOC_BEGIN) + r".*?" + re.escape(DOC_END), lambda _: block, text, flags=re.S)
    else:
        text = text.rstrip("\n") + "\n\n" + block + "\n"
    doc.write_text(text, encoding="utf-8", errors="surrogateescape", newline="\n")


# ----------------------------------------------------------------------------------------------------------------------
# Modes
# ----------------------------------------------------------------------------------------------------------------------

def normalize_hof_params(params: dict, defaults: dict, source_name: str) -> dict:
    cleaned = {}
    unknown = []
    for k, v in params.items():
        if k in RETIRED_KNOBS:
            if int(v) != 0:
                raise SystemExit(
                    f"league: {source_name} sets retired knob {k}={v} (#701): only 0, its old default, is accepted"
                )
            continue
        if k not in defaults:
            unknown.append(k)
            continue
        cleaned[k] = v
    if unknown:
        raise SystemExit(f"league: {source_name} has unknown knobs {sorted(unknown)}")
    # A champion from before a knob existed played its default (Phase 18 knobs default to Phase 17 play).
    return {**defaults, **cleaned}


def run_league(args, cfg: Config, hof: Path, out: Path, doc: Path | None) -> int:
    arena = Arena(find_arena(args.arena), args.threads, out / "scratch")
    arena.scratch.mkdir(parents=True, exist_ok=True)
    defaults = arena.defaults()
    seed_hof(hof, defaults)
    members = load_hof(hof)
    for m in members:
        m["params"] = normalize_hof_params(m["params"], defaults, m["_path"].name)
    champion = members[-1]
    log(f"bot_arena {arena.exe.name}, {args.threads} threads, champion {champion['name']}, {len(members)} hall of fame member(s)")
    rng = random.Random(args.rng_seed)
    ledger = Ledger()
    finalists = search(arena, cfg, champion, defaults, rng, ledger)
    result = gate(arena, cfg, finalists[0], champion, members, defaults, ledger, arena.scratch)
    ratings = ledger.elo(members[0]["name"])
    proposal = None
    if result.passed or cfg.smoke:
        index = members[-1]["_index"] + 1
        proposal = hof / f"champion_{index}.json"
        entry = {"name": f"champion_{index}", "status": "smoke" if cfg.smoke else "proposed",
                 "source": f"league.py rng-seed {args.rng_seed} from {champion['name']}",
                 "elo": ratings.get(finalists[0]["name"]), "gate": {
                     "vs_champion": [result.vs_champion.points, result.vs_champion.games], "wilson_lower": round(result.wilson, 4),
                     "regressions": result.regressions, "standard_identical": result.standard_identical, "passed": result.passed},
                 "changed": changed_knobs(finalists[0]["params"], champion["params"]), "params": finalists[0]["params"]}
        write_json(proposal, entry)
        members = load_hof(hof)
        for m in members:
            if m["name"] == entry["name"]:
                ratings.setdefault(m["name"], ratings.get(finalists[0]["name"], 1500.0))
    md = report_md(cfg, champion, finalists, result, ratings, arena, proposal)
    (out / "report.md").write_text(md, encoding="utf-8", newline="\n")
    (out / "ratings.json").write_text(json.dumps(ratings, indent=2) + "\n", encoding="utf-8", newline="\n")
    if doc is not None and (result.passed or cfg.smoke):
        update_doc_block(doc, members, ratings)
    gph = 3600.0 * arena.games / arena.seconds if arena.seconds else 0.0
    log(f"gate {'PASSED' if result.passed else 'failed'}: " + ("; ".join(result.reasons) or "all checks clean"))
    log(f"{arena.games} games in {arena.seconds:.0f} s ({gph:.0f} games/hour); report {out / 'report.md'}")
    shutil.rmtree(arena.scratch, ignore_errors=True)
    args._result = (result, ratings, arena, proposal, members)
    return 0


def mutation_gates_ok() -> bool:
    """Every mutant of an all-off parent that changed a gated knob has the knob's switch on (#681)."""
    parent = {k: (0 if k in FLAGS else low) for k, (low, _high, _step) in SPACE.items()}
    rng, seen = random.Random(681), set()
    for _ in range(300):
        child = mutate(parent, rng, seen)
        changed = {k for k in child if child[k] != parent[k]}
        for switch, prefixes in GATED_BY.items():
            if switch not in changed and any(k.startswith(prefixes) for k in changed if k != switch) and child[switch] != 1:
                return False
        if any(k.startswith(TEAM_ONLY) for k in changed):
            return False
    gated = gate_switches(dict(parent), {"cutoff_min_tick", "cheerio_threat_radius"})
    return (gated["playbooks"] == 1 and gated["cheerio_situational"] == 1 and "bomb_duel_hat_reach" in duel_keys() and
            "bomb_duel_near" in duel_keys() and "thief_guard" in duel_keys() and
            not any(k.startswith("team_") for k in duel_keys()))


def duel_caps_ok() -> bool:
    """No duel mutant carries torch_opportunist, combat_harvest, base_bomb, midfield_first, ring_keep or ring_lock > 1,
    whether its parent had 0, 1 or a team run's 2 (#691, #699, #703, #711)."""
    if SPACE["torch_opportunist"][1] != 1 or "torch_opportunist" not in FLAGS:
        return False
    for key in ("torch_opportunist", "combat_harvest", "base_bomb", "midfield_first", "ring_keep", "ring_lock"):
        if DUEL_CAPS.get(key) != 1:
            return False
        for start in (0, 1, 2):
            parent = {k: (0 if k in FLAGS else low) for k, (low, _high, _step) in SPACE.items()}
            parent[key] = start
            rng, seen = random.Random(691 + start), set()
            for _ in range(300):
                if not 0 <= int(mutate(parent, rng, seen)[key]) <= 1:
                    return False
    return True


def retired_hof_compat_ok(defaults: dict) -> bool:
    legacy = {**defaults, **{k: 0 for k in RETIRED_KNOBS}}
    loaded = normalize_hof_params(legacy, defaults, "legacy_zero.json")
    if loaded != defaults or any(k in loaded for k in RETIRED_KNOBS):
        return False
    for k in RETIRED_KNOBS:
        try:
            normalize_hof_params({**defaults, k: 1}, defaults, "legacy_nonzero.json")
            return False
        except SystemExit as exc:
            if "#701" not in str(exc):
                return False
    return True


def run_smoke(args) -> int:
    start = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="league_smoke_") as tmp:
        tmp = Path(tmp)
        hof, out, doc = tmp / "hof", tmp / "out", tmp / "COMMANDER_BOT.md"
        out.mkdir()
        shutil.copyfile(DOC, doc)
        run_league(args, smoke_config(), hof, out, doc)
        result, ratings, arena, proposal, members = args._result
        checks = {
            "champion_0 seeded with the defaults": (hof / "champion_0.json").is_file(),
            "games were played and parsed": arena.games > 0 and result.vs_champion.games > 0,
            "replay check ran and is clean": result.vs_champion.replay_checked == result.vs_champion.games > 0 and
                                             not any("replay" in r for r in result.reasons),
            "StandardBot identical with --params": result.standard_identical,
            "Elo computed for champion_0": ratings.get("champion_0") == 1500.0,
            "proposal written": proposal is not None and proposal.is_file() and "params" in json.loads(proposal.read_text()),
            "docs block written": DOC_BEGIN in doc.read_text(encoding="utf-8", errors="surrogateescape"),
            "report written": (out / "report.md").is_file(),
            "gated knob mutations switch playbooks / cheerio_situational on, never draw team-only knobs": mutation_gates_ok(),
            "duel mutants never carry torch_opportunist, combat_harvest, base_bomb, midfield_first, ring_keep or ring_lock > 1": duel_caps_ok(),
            "legacy HoF JSONs with retired #701 knobs at 0 load cleanly and reject nonzero": retired_hof_compat_ok(arena.defaults()),
        }
    elapsed = time.monotonic() - start
    for name, ok in checks.items():
        log(f"smoke {'ok  ' if ok else 'FAIL'} {name}")
    gph = 3600.0 * arena.games / arena.seconds if arena.seconds else 0.0
    log(f"smoke {'PASSED' if all(checks.values()) else 'FAILED'} in {elapsed:.0f} s ({arena.games} games, {gph:.0f} games/hour at {arena.threads} threads)")
    return 0 if all(checks.values()) else 1


def run_benchmark(args) -> int:
    with tempfile.TemporaryDirectory(prefix="league_bench_") as tmp:
        arena = Arena(find_arena(args.arena), args.threads, Path(tmp))
        maps = ["TREASURE", "SMALL", "MEDIUM", "GAUNTLET", "TINY"]
        arena.play(maps, "1..4", ["commander:hard", "standard:hard"])
        score = (arena.games, arena.seconds)
        arena.play(maps, "1..4", ["commander:hard", "standard:hard"], mode187=True)
    gph = 3600.0 * arena.games / arena.seconds
    log(f"benchmark: {arena.games} full-length games in {arena.seconds:.1f} s at {arena.threads} threads")
    log(f"benchmark: score {3600.0 * score[0] / score[1]:.0f} games/hour, 187 {3600.0 * (arena.games - score[0]) / (arena.seconds - score[1]):.0f} games/hour, overall {gph:.0f} games/hour")
    return 0


def main(argv: list | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--smoke", action="store_true", help="a two-minute check of the whole pipeline (touches nothing)")
    ap.add_argument("--benchmark", action="store_true", help="measure games per hour on this machine")
    ap.add_argument("--arena", help="the bot_arena executable (default: the build folder)")
    ap.add_argument("--threads", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--hof", type=Path, default=DEFAULT_HOF, help="the Hall of Fame folder (champion_N.json)")
    ap.add_argument("--out", type=Path, help="run folder for report.md and ratings.json (default: a new temp folder)")
    ap.add_argument("--candidates", type=int, default=16)
    ap.add_argument("--rng-seed", type=int, default=1)
    ap.add_argument("--quick", action="store_true", help="fewer seeds per stage (an overnight run should leave this off)")
    ap.add_argument("--no-docs", action="store_true", help="do not refresh the league block of docs/COMMANDER_BOT.md")
    args = ap.parse_args(argv)
    if args.threads < 1:
        ap.error("--threads must be at least 1")
    if args.smoke:
        return run_smoke(args)
    if args.benchmark:
        return run_benchmark(args)
    out = args.out or Path(tempfile.mkdtemp(prefix="league_run_"))
    out.mkdir(parents=True, exist_ok=True)
    return run_league(args, full_config(max(2, args.candidates), args.quick), args.hof, out, None if args.no_docs else DOC)


if __name__ == "__main__":
    sys.exit(main())
