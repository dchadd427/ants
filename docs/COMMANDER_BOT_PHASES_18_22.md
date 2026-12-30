# CommanderBot Phases 18 to 22

Back to [CommanderBot in the Arena](COMMANDER_BOT.md), which holds Phase 23 onward, Phase 17 (the league) and Phase 16.

## Phase 22 human-playtest fixes

**TL;DR** Issue #691 fixes the gaps one live human 1v1 on TREASURE showed (`[bLiNd] dAwGy 2,840` against CommanderBot Phase 21's 1,675), plus the root causes behind CommanderBot's 2v2 losses on TINY and SMALL. CommanderBot now swarms an enemy Thief on every map before it steals. It fire-locks an enemy hill mid-game in a duel once that enemy has lost its Fire Ant. In duels it takes a Bomber hat when a Worker is already near it. In 2v2 on open ground it drops three team extras that cost a pure food race its trips. Benchmarks use **TRUE 2v2 Top vs Bottom** (`--teams 0+3`: Green+Black against Red+Blue, six shipped Score maps, against `standard:hard`). CommanderBot rose from **57/120 (47.5%) to 83.5/120 (69.6%)** on seeds 1-10, from **171.0/360 (47.5%) to 245.0/360 (68.1%)** on seeds 1-30, and from **171.5/360 (47.6%) to 241.5/360 (67.1%)** on fresh seeds 31-60. TINY went from 1/60 to 50.5/60 and 56/60. In 360-game 1v1 duels it went from 50.4% to **53.3%** against `standard:hard`, was flat against `rusher:hard` (67.4% to 67.2%), and beat Phase 21 head to head **189.5/360 (52.6%)**. On 1v1 TREASURE, Phase 21 took no Bomber hat in 60 games against Standard. Phase 22 took one in 60 of 60 and planted bombs in 55. Every new knob has a Phase 21 value, and with all of them set to it play is byte-identical to Phase 21 (`0c142f4e7`).

### What the human playtest showed, and the fix

1. **Thief spam on an open map.** Phase 21 answered a Thief at the raid entrance only on bridged maps, or only after a theft had already lowered the score (`update_defense`). On TREASURE the Workers kept eating while the bank drained. **`guard_hill`** (`thief_guard`) runs on every map in Score play while we have a bank, or the Thief carries loot. An enemy Thief within `thief_guard_radius` (8) of our raid tile (12 when carrying loot) is attacked by our free Combat Ants within `thief_guard_reach` (9). When no Combat Ant is within 4 tiles of it, up to `thief_guard_workers` (2) empty Workers with 3 HP or more join. They never walk into an escort that outweighs them. A Thief already on the raid tile (the mound cannot be attacked) is waited for at the exit. Pulled Workers are marked `Guard`, so the harvest leaves them alone for up to 200 ticks, then they go back to food. Ablation, 360 games each: duels against Standard 48.6% without the guard and 53.3% with it (TREASURE 23 to 33 of 60). 2v2 63.1% to 64.3%.
2. **No fire lock after killing the human's Fire Ant.** Phase 21 locked only in the last 3.5 minutes (`torch_window_ticks`). **`watch_torches`** counts every enemy team's living Fire Ants at each look. A drop means that team lost one (`torch_kills_seen`). **`torch_opening`** then allows the lock mid-game (`torch_opportunist`) under three conditions. The team has no Fire Ant left anywhere. No Fire hat lies within `torch_hat_radius` (8) of its hill. Our own Thief is not raiding that hill (it needs the door open). A team that never had a Fire Ant also counts once it banks after `torch_open_tick` (3600). Nobody there can put the wall out, so it holds its full 180 s. The endgame lock and the corridor burn are unchanged. Value 1 locks mid-game in duels only. In 2v2 the mid-game lock cost MEDIUM's Thief raids (seeds 31-90: 114/120 without it, 109.5 with it), so it takes value 2.
3. **No Bombers on 1v1 TREASURE.** Phase 21 took a duel Bomber hat only within 10 tiles of the hill (`bomb_duel_hat_reach`), and only with an idle Worker. TREASURE's hats lie farther out, and harvest Workers are rarely idle. **`grab_bomber`** (duels, three or more ants, no Bomber yet, after `bomb_duel_after` = 600 ticks) sends the nearest empty Worker within `bomb_duel_near` (8) of a Bomber hat, even mid-walk. The hat must lie within `bomb_duel_far` (24) of our hill. Under enemy pressure (a hostile bomb, an enemy Thief or Fire Ant alive, or a theft seen) the reach doubles. The Bomber then plays the Phase 21 meta: defusal, fight bombs and perimeter. Against Standard on TREASURE: Phase 21 had 0 hats and 0 bombs in 60 games. Phase 22 had 158 hats, 172 bombs (115 perimeter, 132 fight bombs, 82 defusals) and bombs in 55 of 60 games.

### 2v2 root causes (TINY and SMALL)

- **TINY is a pure food race.** Every seat keeps its 3 ants all match. Nobody hatches, fights or takes a power-up, and Standard banked about a fifth more food. Probing the team-only branches one at a time on TINY (60 games each) gave these results. `control()` off (pile-zone contests, pivots off conceded piles, column escorts) took TINY from 2 to 14.5. `assist()` off (free Workers walking up to 10 tiles to help an ally's skirmish) took it to 11. The hill queue and rally clicks off took it to 6. All three off took it to 42. Across all six maps the three together went from 178.5 to 230.5 of 360. New 2v2-only knobs: `team_control`, `team_assist` and `team_rally`, all 0 by default, with 1 playing Phase 21. Issue #701 removed all three and their open-ground branches (`control()` is gone). On bridged and sealed maps `assist()` and the rally clicks still run. There assist only answers raids on the ally's hill, and ISLANDS needs both (rally clicks over 120 games, seeds 31-90: 28 with them, 21 without, 26.5 for Phase 21).
- **SMALL `team_supplies`.** SMALL's lake gives it a water channel. On a channel map `team_supplies` ended every look on its own harvest click, before `drown`, `hunt_torch` and the Bomber meta ever ran. Letting the whole look run on instead (combat, pickup, island orders) cost SMALL a third of its wins (28 to 20 of 60). `team_supply_flow` (1) gives just those three fight reflexes the click first, then falls back to the Phase 21 harvest.
- **The fourth hatch.** `team_hatch_cap` (4) lets a 2v2 colony hatch while it has fewer than 4 ants, matching StandardBot (Phase 21: 3). In 720 2v2 games it never fired. On TINY nobody hatches, because the food left never repays the 200 points (`hatch_pays`). On MEDIUM and GAUNTLET, Standard hatches only while behind, and `hatch_pays` declines a hatch for a colony that leads with three ants. The cap was never the binding limit. The knob stays at StandardBot parity.
- **Tried and dropped.** Keeping denial-order harvest for small allied crews (TINY 42 to 50.5 without it). StandardBot Hard's harvest footrace parameters (no effect: the Hard plan does not arm the race).

### Knobs (`CommanderParams`, `bot_arena commander+K=V`, `tools/league.py`)

| Knob | Default | Max | Phase 21 value | Meaning |
| --- | ---: | ---: | ---: | --- |
| `thief_guard` | 1 | 1 | 0 | swarm an enemy Thief near our hill on every map |
| `thief_guard_radius` | 8 | 30 | | Thief distance to our raid tile (+4 carrying loot) |
| `thief_guard_reach` | 9 | 30 | | our ants this close to the Thief answer |
| `thief_guard_workers` | 2 | 5 | | empty Workers pulled when no Combat Ant is near, 0 never |
| `torch_opportunist` | 1 | 2 | 0 | mid-game lock after an enemy lost its Fire Ant: 1 duels, 2 teams too (league duel range 0-1, Phase 22.1) |
| `torch_open_tick` | 3600 | 100000 | | or from this tick for a banking team with none (0: only after a loss) |
| `torch_hat_radius` | 8 | 40 | | no mid-game lock with a Fire hat this close to the enemy hill |
| `bomb_duel_near` | 8 | 40 | 0 | duel: an empty Worker this close to a Bomber hat takes it, 0 never |
| `bomb_duel_far` | 24 | 200 | | that hat at most this far from our hill |
| `bomb_duel_after` | 600 | 100000 | | not before this tick |
| `team_supply_flow` | 1 | 1 | 0 | 2v2 channel maps: fight reflexes before the supply harvest click |
| `team_hatch_cap` | 4 | 8 | 3 | 2v2: hatch below this many ants |
| `team_control`, `team_assist`, `team_rally` | 0 | removed (#701) | 1 | 2v2 zone contests, open-ground assist, open-ground rally clicks: gone, accepted only at 0 |

Phase 21 play was `commander+thief_guard=0,torch_opportunist=0,bomb_duel_near=0,team_supply_flow=0,team_hatch_cap=3,team_control=1,team_assist=1,team_rally=1` (the last three are removed since #701, so 2v2 Phase 21 play can no longer be reproduced; duels can, without them). It was checked byte-identical against the `0c142f4e7` binary on 2v2 (6 maps x 3 seeds) and duels (3 maps x 3 seeds, rotated). In `tools/league.py`, `thief_guard` is a FLAG and its `thief_guard_*` knobs switch it on. Mutating `torch_open_tick` or `torch_hat_radius` sets `torch_opportunist` to 1. Every `team_*` knob is `TEAM_ONLY`, so 1v1 league mutations never draw it. The Arena reports `thief_guards`, `thief_guard_workers`, `torch_kills_seen`, `torch_opportunist_plans` and `duel_bomber_grabs` when they are nonzero.

### Benchmarks (`bot_arena`, Hard, against the Phase 21 binary built from `0c142f4e7`)

2v2 TRUE Top vs Bottom (`--teams 0+3`): Commander on seats 0+3 (Green+Black, Top) and on 1+2 (Red+Blue, Bottom), against `standard:hard`.

| Run | Phase 21 | Phase 22 | Delta |
| --- | ---: | ---: | ---: |
| seeds 1-10 (120 games) | 57.0, 47.5% (2,210 vs 2,080) | **83.5, 69.6%** (2,524 vs 2,092) | **+22.1 pp** |
| seeds 1-10, per map (of 20) | TINY 1, SMALL 9, MEDIUM 19, GAUNTLET 15, TREASURE 9, ISLANDS 4 | TINY 17.5, SMALL 10, MEDIUM 20, GAUNTLET 20, TREASURE 11, ISLANDS 5 | every map up |
| seeds 1-30 (360 games) | 171.0, 47.5% (team score 2,221 vs 2,113) | **245.0, 68.1%** (2,499 vs 2,103) | **+20.6 pp** |
| seeds 1-30, per map (of 60) | TINY 1, SMALL 28, MEDIUM 54, GAUNTLET 50.5, TREASURE 26, ISLANDS 11.5 | TINY 50.5, SMALL 30, MEDIUM 59, GAUNTLET 59, TREASURE 34.5, ISLANDS 12 | every map up |
| seeds 31-60 (360 games) | 171.5, 47.6% (2,258 vs 2,139) | **241.5, 67.1%** (2,484 vs 2,158) | **+19.4 pp** |
| seeds 31-60, per map (of 60) | TINY 1.5, SMALL 26, MEDIUM 56, GAUNTLET 41, TREASURE 33, ISLANDS 14 | TINY 56, SMALL 27.5, MEDIUM 55, GAUNTLET 59, TREASURE 29, ISLANDS 15 | TREASURE -4, MEDIUM -1, the rest up |
| 720 games | 342.5 (47.6%) | **486.5 (67.6%)** | **+20.0 pp** |

TREASURE swings by about ±8 of 60 with the seed range (see Phase 21), and over the 720 games it rose from 59 to 63.5 of 120. Side split over the 720 games: Top (0+3) 213.5 of 360, Bottom (1+2) 273 of 360. The ablations quoted above ran on intermediate builds of this phase with the same features.

1v1 Score duels (6 shipped maps, seeds 1-30, both seat orders, 360 games each):

| Opponent | Phase 21 | Phase 22 |
| --- | ---: | ---: |
| `rusher:hard` | 242.5 (67.4%) | 242.0 (67.2%) |
| `standard:hard` | 181.5 (50.4%) | **192.0 (53.3%)** |
| Phase 21 (knobs above) | | **189.5 (52.6%)** |

Duel ablations against Standard: without the Thief guard 175.0, without the Bomber grab 187.0, without the mid-game lock 192.0 (against Phase 21: 186.5 without it, 189.5 with it).

### Checks

- MSVC Release with `/WX` (`ANTS_WERROR=ON`): 0 warnings. WSL GCC 13 with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Woverlength-strings -Werror`: 0 warnings, and the 100 Commander cases pass under GCC.
- `test_ai`: 852 of 852 cases passed (943,528 assertions). New cases P22.1-P22.5 cover the knobs, the open-map Thief swarm before any theft (Workers only when no Combat Ant is near), the mid-game lock after an enemy Fire Ant dies (duel on, 2v2 only at 2, none with a Fire hat by the hill), the duel Bomber hat 16 tiles out, and SMALL 2v2's Fire Ant hunt ahead of the supply harvest click. Commander 24, 25 and 27 (Phase 20's ally assist) now pin `team_assist=1`.
- Phase 21 identity: the Phase 21 knob values above give byte-identical scores, kills and hatches to the `0c142f4e7` binary on 18 2v2 and 18 duel matches.
- `--replay-check --repeat 2`: 30 duels against `rusher:hard` (5 maps, seeds 1-3, rotated) and 18 TRUE 2v2 matches (`--teams 0+3`, 6 maps, seeds 1-3). Every check passed.
- `py tools/league.py --smoke` passed (9/9 checks, including that team-only knobs are never drawn in 1v1 mutations). `tools/check_portable_paths.py` passed. LF-normalized mutant specs touching the changed files (`bot_brawl`, `library_guard`) apply cleanly.

### Phase 22.1 refinement (Codex Astra, Gemini Carbon and David's review)

**TL;DR** Four review fixes on top of `f9ff1c335`. The Thief guard now reads the minimap the way a human does: it meets a Thief that is walking in from 18 tiles, and a pack of two or more raiders closing from 20. A Thief that only hovers or kites 7-8 tiles out gets Combat Ants and never pulls Workers off food. Kited Bombers and Fire Ants keep their jobs, a fire-sealed gate pulls no Workers, and a Thief on our raid tile is no longer pinned on the mound with its loot. Under Fog of War, an enemy Fire Ant that walks out of sight no longer counts as killed. A duel Worker skips a Bomber hat that an enemy Combat Ant camps. In `tools/league.py`, duel mutants can no longer produce `torch_opportunist=2`. Results are flat to slightly up against the `f9ff1c335` binary: 1v1 TREASURE 33/60, equal; 2v2 Top vs Bottom 115.0/160 against 114.5.

- **Approach radar (`track_approach`, `guard_hill`).** `State::radar` is a map ordered by ant id (no hash order), refreshed every look. For each visible enemy ant it keeps the Chebyshev distance to our raid tile, its tile, and whether its last step took it nearer. A sideways step, or 32 ticks without one, clears that flag. **Trigger A:** a Thief within 18 tiles that is closing, or one inside `thief_guard_radius` (+4 with loot) that carries loot or is within 4. Our bank must hold points unless the Thief carries loot. A Thief inside the radius that is not closing gets Combat Ants only. **Trigger B:** two or more enemy ants closing within 20 tiles and within 8 of each other. The target is the pack's Thief, else its closest ant. Counter: `raid_pack_guards`.
- **Packs in teams vs duels.** The first version let enemy Workers form a pack in 2v2. On TINY 2v2 their walks to the food beside our hill fired the guard 5,587 times, pulled our Workers 9,154 times for one kill, and TINY fell from 34 to 10 of 40. In teams, enemy Workers therefore make no pack, and only a bank threat (a Thief or loot in the pack) pulls our Workers. Duels keep both. TREASURE duels, seeds 1-60 (120 games): 62 with the duel rule, 45 with the team rule, 57 without packs, 61 for `f9ff1c335`. Five other maps, seeds 1-10 (100 games): 52, 52 without packs, 53 for `f9ff1c335`.
- **Sealed gate.** If none of the three `east_tiles` is Open or Bare (walls, bombs or rock shut them, the same test as `ThiefGuardTask`'s `gate_closed`), an empty-handed threat pulls no Worker.
- **Specialist bait.** The Worker fallback takes only `Type::Worker`. A kited Bomber, Fire Ant, Swimmer or Thief never joins.
- **Mound pin.** A Thief on our raid tile is awaited one tile east of the first open exit (`{t.x + 1, t.y}`, or `t` when that tile is blocked). Standing on the exit shut the hole and kept the Thief and its loot on the unattackable mound.
- **Fog of War (`watch_torches`, `torch_opening`).** With `BotView::fog_of_war()`, a drop in the count of visible enemy Fire Ants latches nothing, and no mid-game lock is planned. Zero seen is not zero alive.
- **Camped Bomber hat (`grab_bomber`).** A hat with an enemy Combat Ant within 2 tiles is skipped unless our own and our ally's fighters within 2 tiles match the campers' strength. Counter: `camped_hats_skipped`.
- **`tools/league.py`.** `torch_opportunist` is now a 0/1 flag in `SPACE` and `FLAGS`. In a duel 2 acts exactly as 1, and in teams it adds the 2v2 mid-game lock that cost MEDIUM (114 to 109.5 of 120). A duel mutant of a parent carrying 2 is clamped to 1 (`DUEL_CAPS`), and `--smoke` checks it (`duel_caps_ok`). A team run can still pass 2 through `--params`.

Benchmarks against the `f9ff1c335` binary (Hard, `standard:hard` opponents):

| Run | `f9ff1c335` | Phase 22.1 |
| --- | ---: | ---: |
| 1v1 TREASURE, seeds 1-30 rotated (60 games) | 33.0 (55.0%) | 33.0 (55.0%) |
| 1v1 TREASURE, seeds 31-60 (60 games, duel rule) | 28.0 | 29.0 |
| 2v2 TRUE Top vs Bottom (`--teams 0+3`), TINY/SMALL/MEDIUM/TREASURE, seeds 1-20 (160 games) | 114.5 (71.6%) | **115.0 (71.9%)** |
| per map (of 40) | TINY 34, SMALL 20, MEDIUM 39, TREASURE 21.5 | TINY 34, SMALL 20, MEDIUM 38, TREASURE 23 |

Checks: `test_ai` 859 of 859 cases passed (943,565 assertions; new cases P22.6-P22.12; P22.2's Thief now walks in, since a standing unlooted Thief 7 tiles out only hovers), `league.py --smoke` 10/10, MSVC `/WX` and WSL GCC 13 (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Woverlength-strings -Werror`) with 0 warnings on every changed C++ file, and LF-normalized `test_mutant_specs` passed.

## Phase 21 Bomber and Fire Ant meta

**TL;DR** Issue #689 teaches CommanderBot the veteran Bomber and Fire Ant game (now `commander_bomber.cpp`, `commander_bomb_sites.cpp` and `commander_torch.cpp`). It takes a near Bomber hat on open maps, defuses enemy bombs at its hill and on its harvest lanes, plants bombs in the middle of melees, and mines the enemy-facing outskirts of its hill without touching its own harvest lanes. In the last minutes of a match, a Fire Ant rings an enemy hill's exit with fire when that enemy has no Fire Ant near it. In **2v2 Top vs Bottom** (`--teams 0+1`, six shipped Score maps against `standard:hard`), CommanderBot rose from **58/120 (48.3%) to 63.5/120 (52.9%)** on seeds 1-10, and from **167.5/360 (46.5%) to 182.0/360 (50.6%)** on seeds 1-30. In 360-game 1v1 Score duels it is unchanged against `rusher:hard` (67.4%), up against `standard:hard` (50.0% to 50.3%), and wins 51.8% head to head against Phase 20. All features are on by default. With `bomber_meta=0,torch_lock=0`, play is byte-identical to Phase 20. A refinement pass after a two-consultant review fixed six bugs. Against Phase 20 head to head it rose from 51.8% to 53.2% (1v1). Across 720 2v2 games it went from 349.0 to 352.5, a statistical tie with a different spread over the maps (see "Phase 21 refinement" below).

### Engine rules this phase plays to

- **Bombs are walkable mines, not walls.** Every team sees every bomb (unless Fog of War is on). Enemy pathing does not route around them, so an enemy walking its shortest way steps on one: 2 HP and a 4 tile throw (80%), or 2 HP and a burn stun (20% dud). Bombs never dig terrain or break bridges.
- **Fire is a true wall.** Only a Fire Ant walks through it. Any other ant takes 1 HP and a 1 tile bounce, and cannot path through for up to 180 s unless a Fire Ant puts it out.
- All six classes walk and carry at the same speed (sand 480 ms/tile, ground 600, mud and dirt 720, Swimmer in water 480; grass is impassable).

### Bomber meta (`bomber_meta=1`, Score play, open ground, three or more ants)

- **Pick-up (`bomber_hat`).** With no Bomber of its own, a Worker takes a Bomber hat within `bomb_hat_reach` (24) tiles of the hill in teams, or within `bomb_duel_hat_reach` (10) in a duel. In duels the TREASURE hat (10-14 tiles out) cost more harvest than its Bomber won back: 27/60 against Standard with it, 35/60 without. In a team a hat an allied Worker is nearer to is left to the ally.
- **Counter-bomber defusal.** An enemy bomb within `bomb_defuse_radius` (10) of the hill, of our ally's hill when the ally has no Bomber of its own, or on one of our harvest lanes, is defused, nearest first. The lanes are mapped as if hostile mines were open ground, so a mined lane stays a lane. A defusal is skipped when the walk crosses another enemy bomb or an enemy can interrupt the clip (`cast_threatened`).
- **Mid-fight bombing.** A Bomber within `bomb_fight_reach` (6) of a melee (an enemy beside our ants, or two tiles from a Combat Ant) plants on a free tile next to the enemy fighters. The tile scores +10 per adjacent enemy and -8 per adjacent ant of ours or of our ally. Ties go to the side of the enemy's own hill, where a 1 HP engine retreat walks. It is never a tile an ant stands on, never on a lane, and never within 3 tiles of our entrance. At most one fight bomb per 60 ticks.
- **Base perimeter ("bombing up your base").** Up to `bomb_perimeter` (3) bombs lie `bomb_ring` (6) or 7 tiles from our entrance, on the tiles nearest every enemy's shortest walk to our raid tile, at least two tiles apart. Tiles within `bomb_lane_gap` (2) of the walks to our three cheapest piles, and of every pile our ants work, are never used. Each pick must also leave every one of those trips within 105% of its length once masked. The perimeter is replanned every 600 ticks, or when the pile count changes, and is planted only while the hill is quiet. Our mines still in the ring count against the cap, so a replan only refills slots whose mines went off.
- After a plant or a defusal the Bomber goes back to food: when it stands idle, is thrown (Knockback) or gets a can't-go. While it walks to a site, the same site is not clicked again.
- A colony of one or two ants keeps its Bomber on food. The older "a lone Bomber works food" tests (Commander 4b, 5 and 10) pin this.

### Fire Ant lockdown (`torch_lock=1`)

- **Endgame hill lock.** In the last `torch_window_ticks` (4200 ticks, 3.5 min; a wall lives 3600), an enemy team with living ants and no Fire Ant within `torch_far` (20) of its hill gets its exit ringed with fire. `lock_ring` takes the tiles one (else two) tiles around the hill's queue row. It is used only when fire can burn on every open tile of the ring and a path search with the ring lit proves the hill's ants reach nothing beyond it. The first version lit three tiles of a ring that mud left open, which stopped nobody. Lit tiles count as part of the ring. Once every ring tile burns, the hill is shut and the lock moves on to the next enemy hill (2v2) instead of burning a needless outer ring.
- **Why only the endgame.** A mid-match lock only delays enemy banking, which resumes when the walls go out. A hill with less banked score also yields less to our Thieves. On MEDIUM an always-on lock cut our raid haul from 818 to 562-607 points a game and won 80% instead of 97.5%. In the endgame, carriers locked outside never bank and the ants inside never come out.
- **Corridor cut fallback.** Without a hill to lock, the Fire Ant burns the Phase 18 burn site that cuts that enemy off its main food completely (burn score 1000 or more).
- The lock outranks a wall the quiet hill does not need yet, never a defense, a repair or a breach. It obeys the Phase 19 escort rule: a lock guarded by an enemy Combat Ant waits for `fire_escort_min` escorts (`fire_escort_waits`), and a Fire Ant at 5 HP or less with a fighter on it backs off home.
- **Fire Ant hunt (`torch_hunt_reach`, 6).** Free Combat Ants strike an enemy Fire Ant they outmatch, since it is the only ant that puts our walls out. In a duel this happens only on our half of the map or while we lock. Chasing a Fire Ant that keeps its own hill's wall pulled fighters into the enemy base (TREASURE against Phase 20: 19/60 to 31/60 with the rule). In teams the deep hunt pays: 47.8% without it and 50.6% with it over 360 games.

### Knobs (`CommanderParams`, `bot_arena commander+K=V`, `tools/league.py`)

| Knob | Default | Max | Meaning |
| --- | ---: | ---: | --- |
| `bomber_meta` | 1 | 1 | switch for the Bomber meta |
| `bomb_hat_reach` | 24 | 200 | team: Bomber hat reach from the hill |
| `bomb_duel_hat_reach` | 10 | 200 | duel: Bomber hat reach from the hill |
| `bomb_perimeter` | 3 | 8 | perimeter bombs, 0 none |
| `bomb_ring` | 6 | 20 | perimeter distance from the entrance |
| `bomb_lane_gap` | 2 | 6 | clear tiles either side of our lanes |
| `bomb_fight_reach` | 6 | 20 | Bomber reach to a melee, 0 never |
| `bomb_defuse_radius` | 10 | 40 | defusal radius round the hill, 0 never |
| `torch_lock` | 1 | 1 | switch for the lock and the Fire Ant hunt |
| `torch_far` | 20 | 200 | an enemy Fire Ant farther from its hill does not count |
| `torch_window_ticks` | 4200 | 100000 | lock only this close to the end, 0 any time |
| `torch_hunt_reach` | 6 | 20 | Combat reach to an enemy Fire Ant, 0 never |

In `tools/league.py`, `bomber_meta` and `torch_lock` are FLAGS. Mutating a `bomb_*` or `torch_*` knob switches its flag on (`GATED_BY`). League matches are 1v1 duels, so `mutate()` never draws the team-only knobs (`TEAM_ONLY`: every `team_*` knob and `bomb_hat_reach`, 8 of 70). These were about 11% of draws, and each produced a no-op child. They stay in `SPACE`, `FLAGS` and `--params`. The Arena reports `bomber_hats`, `perimeter_bombs`, `fight_bombs`, `defusals`, `torch_locks` and `torch_hunts` for a Commander seat only when they are nonzero. `champion_0.json` lacks these knobs, so it now plays the Phase 21 defaults. Phase 20 play is `commander+bomber_meta=0,torch_lock=0`. The `Routes` cost field moved from `commander_routes.cpp` into `commander_paths.hpp` unchanged, so the playbook sites and the perimeter share it.

### Benchmarks (`bot_arena`, Hard, every run against the Phase 20 binary built from `2de7c3638`)

2v2 Top vs Bottom (`--teams 0+1`): Commander on seats 0+1 (Top) and on 2+3 (Bottom), against `standard:hard`, on TINY, SMALL, MEDIUM, GAUNTLET, TREASURE and ISLANDS.

| Run | Phase 20 | Phase 21 | Delta |
| --- | ---: | ---: | ---: |
| seeds 1-10 (120 games) | 58W 0D 62L, 48.3% (team score 2,197 vs 2,119) | **63W 1D 56L, 52.9%** (2,200 vs 2,102) | **+4.6 pp** |
| seeds 1-30 (360 games) | 167.5, 46.5% (2,204 vs 2,124) | **182.0, 50.6%** (2,232 vs 2,102) | **+4.1 pp** |
| seeds 1-30, per map | TINY 6, SMALL 20, MEDIUM 59, GAUNTLET 44, TREASURE 30, ISLANDS 8.5 (of 60) | TINY 6, SMALL 22.5, MEDIUM 58, GAUNTLET 51, TREASURE 36, ISLANDS 8.5 | GAUNTLET +7, TREASURE +6 |

360-game ablations (seeds 1-30, the same 2v2): every piece pays. The full default scored 50.6%. Turning off one piece gave: perimeter off 50.1%, Fire Ant hunt off 48.1%, lock off 47.9%, fight bombs off 47.8%, defusal off 46.9%, hat pick-up off 46.9%, and the whole Bomber meta off 46.5%. Across 720 Phase 21 team seats there were 0 own-bomb deaths. TINY (no power-ups) and ISLANDS (sealed) play exactly as before.

1v1 Score duels (seeds 1-30, both seats, 360 games each):

| Opponent | Phase 20 | Phase 21 |
| --- | ---: | ---: |
| `rusher:hard` | 242.5/360 (67.4%) | **242.5/360 (67.4%)** |
| `standard:hard` | 180.0/360 (50.0%) | **181.0/360 (50.3%)** |
| Phase 20 (`commander+bomber_meta=0,torch_lock=0`) | — | **186.5/360 (51.8%)** |

### Checks

- MSVC Release `/WX` (`-DANTS_WERROR=ON`) builds `ants_ai`, `test_ai` and `bot_arena` with 0 warnings. WSL GCC 13 (`-std=c++20 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Woverlength-strings -Werror`) builds `test_ai` and `bot_arena` from an LF tree with 0 warnings.
- `test_ai` passed 847/847 cases after the refinement (842 before it), including P21.1-P21.12 in `tests/test_ai/test_ai_commander_meta.cpp`. They cover the knobs; hat reach in duels and teams; a perimeter that faces the enemy, keeps the lane trip within 105% and costs no Worker any HP; melee bombs never on our fighter's tile; defusal at the hill; a lock only without an enemy Fire Ant, only in the endgame window and never on an empty hill; and the hunt, spared at the enemy's hill in a duel.
- With `bomber_meta=0,torch_lock=0`, match hashes equal the Phase 20 binary on 36 duels and 12 Top-vs-Bottom games.
- `--repeat 2 --replay-check` passed on 15 Top-vs-Bottom matches and 30 duels against `rusher:hard`. `py tools/league.py --smoke` passed. `tools/check_portable_paths.py` passed. The LF mutant specs touching changed files (`bot_brawl`, `library_guard`) validate.

### Phase 21 refinement (Codex Astra and Gemini Carbon review)

Both reviewers returned REFINE_FIRST. The pass fixed these issues:

| # | Bug | Fix | Test |
| --- | --- | --- | --- |
| 1 | Every 600-tick replan picked `bomb_perimeter` *new* sites. Our surviving mines are walls in our own mask, so they were skipped and used no budget. The Bomber kept leaving food to mine more. | Our mines still in the ring fill their slots first. A replan only refills slots whose mines went off. | P21.8 |
| 2 | The lane mask was built on a field that prices bombs out. A mined lane was rerouted round the mines, so its bombs fell off the lane and were never defused beyond 10 tiles. | `Routes::ignore_bombs` maps the lanes as the walks we mean to take. The 105% safety check keeps the bomb-aware field. The ally's hill is defended too, when the ally has no Bomber. | P21.9, P21.12 |
| 3 | `lock_ring` skipped lit tiles, because fire is a wall in the mask. A finished r=1 ring looked empty, and the lock went on to burn a needless r=2 ring. | Lit tiles count as part of the ring. A shut hill makes the lock `continue` to the next enemy hill, so in 2v2 the second hill can be locked. | P21.10 |
| 4 | The meta Bomber kept `Action::Plant` after its plant, so `economy()` held it off food for good. It was also re-clicked on the same site after every retry while walking. | `Plant` resets to `Harvest` when the Bomber is idle, thrown or gets a can't-go (Economy role only, so the Phase 18 Cut-Off Bomber's Plant to Return flow is unchanged). No re-click while it walks to the same site. | P21.11 |
| 5 | Fight bombs ignored our ally's fighters. | -8 per adjacent ally ant. Ties go toward the enemy's own hill, where a 1 HP retreat walks. | P21.4 |
| 6 | `league.py` spent about 11% of 1v1 mutations on team-only knobs. | `duel_keys()` / `TEAM_ONLY`. The smoke check now asserts this. | `--smoke` |

Not done: a gap-free mine line across chokes of 3 tiles or less, against StandardBot's `BombDetour`, which weaves through 1-tile gaps. It is left for a later phase.

Paired benchmarks (Hard, `--no-wall-time`). "Before" is the Phase 21 binary at `61a18dcce` and "after" is this pass. 2v2 is Top vs Bottom (`--teams 0+1`) against `standard:hard` on the six shipped Score maps.

| Run | Before | After |
| --- | ---: | ---: |
| 2v2 seeds 1-10 (120) | 63.5 (52.9%) | 63.0 (52.5%) |
| 2v2 seeds 1-30 (360) | 182.0 (50.6%), team score 2,232 vs 2,102 | 176.5 (49.0%), 2,226 vs 2,119 |
| 2v2 seeds 1-30, per map (of 60) | TINY 6, SMALL 22.5, MEDIUM 58, GAUNTLET 51, TREASURE 36, ISLANDS 8.5 | TINY 6, SMALL 25, MEDIUM 58, GAUNTLET 51, TREASURE 28, ISLANDS 8.5 |
| 2v2 fresh seeds 31-60 (360) | 167.0 (46.4%) | **176.0 (48.9%)** |
| 2v2 seeds 31-60, per map (of 60) | TINY 9, SMALL 13.5, MEDIUM 53, GAUNTLET 45, TREASURE 36.5, ISLANDS 10 | TINY 9, SMALL 17.5, MEDIUM 54, GAUNTLET 44.5, TREASURE 41, ISLANDS 10 |
| 2v2 all 720 games | 349.0 (48.5%) | **352.5 (49.0%)** |
| 1v1 vs `rusher:hard` (360) | 242.5 (67.4%) | 242.5 (67.4%) |
| 1v1 vs `standard:hard` (360) | 181.0 (50.3%) | 181.5 (50.4%) |
| 1v1 vs Phase 20 (360) | 186.5 (51.8%) | **191.5 (53.2%)**, SMALL 34.5 to 38.5 |

TREASURE carries the swing in both directions: -8 on seeds 1-30 and +4.5 on seeds 31-60. A TREASURE ablation over 180 games (seeds 1-90) found no single fix behind the seeds 1-30 dip. Each fix moved the result within noise, about ±7 points on 180 games. The lane fix held up (90/180 with it off). The one consistent loss was ally-hill defusal while the ally had a Bomber of its own (98/180 with it off against 92/180 with it on). That case is now skipped. TINY and ISLANDS play the same as before.

Checks: MSVC Release `/WX` 0 warnings (`test_ai`, `bot_arena`). WSL GCC 13 strict (the flags above) 0 warnings. `test_ai` 847/847 (943,459 assertions). P21.8-P21.11 fail on the pre-refinement code. With `bomber_meta=0,torch_lock=0`, hashes equal the Phase 20 binary on 36 duels and 6 Top-vs-Bottom games. `--repeat 2 --replay-check` passed on 18 Top-vs-Bottom matches and 30 duels against `rusher:hard`. `league.py --smoke` passed 9/9. `check_portable_paths.py` passed. The LF mutant specs `bot_brawl`, `library_guard`, `bot_bombs` and `bot_homemines` validate (no changed file is a mutant target).

## Phase 20 2v2 team coordination and early rush guard

**TL;DR** Issue #683 adds 2v2 team coordination (`src/ants_ai/commander_team.cpp`, `team_coord=1`) and an early rush guard (`rush_guard=1`) to CommanderBot. In 2v2 teams (`--teams 0+2`, 120 games across the six shipped Score maps against `standard:hard`), CommanderBot rose from **58.0/120 (48.3%, avg team score 2,172 vs 2,154)** to **60.0/120 (50.0%, avg team score 2,239 vs 2,173, +49 net pts/game)**. In 1v1 Score duels (180 games across nine maps), win rate against `rusher:hard` jumped from **109.5/180 (60.8%)** to **117.0/180 (65.0%, +4.2 pp)** — with HELLRAISER rising from 55.0% to 92.5% — while holding **91.0/180 (50.6%)** against the Phase 19 baseline and **102.5/180 (56.9%)** against `standard:hard` (up from 102.0/180, 56.7%). Both features are on by default and exposed in `CommanderParams`, `bot_arena`, and `tools/league.py`.

### 2v2 team coordination (`commander_team.cpp`, active only with an ally)

- **Food de-confliction (`team_food`).** When an ally is already working a pile with no enemy present and the ally's walk is at most `team_yield_percent` (default 80%) of ours, CommanderBot yields that pile (`team_yields`) so both teammates do not race the same harvest route. If `team_pile_crowd` (default 3) or more allied ants are working a pile, CommanderBot caps its own crew there at 1. We always keep at least one open pile.
- **Power-up de-confliction (`ally_claims`).** When an allied Worker within 6 tiles is nearer to a power-up hat (lower seat breaks ties), CommanderBot yields the hat (`team_hat_yields`) instead of sending a second Worker to race it.
- **Ally hill defense (`ally_defense`).** When an enemy Combat Ant or Thief raids the ally's hill while our own hill is quiet, free Combat and Fire Ants within `team_defend_radius` (default 18) answer the raid (`ally_defenses`) once combined friendly strength matches the raiders.
- **Joint focus and regrouping (`team_focus`, `hunt`, `pursue`, `combat`).** Allied fighters within `team_focus_radius` (default 5) count toward local engagement odds, and enemies already engaged by an ally are prioritized first. If a squad would dive outnumbered while an allied Combat Ant is nearby, it regroups onto the ally instead (`team_regroups`).
- **Harvest-preserving micro (`assist`, `control`, `contact`, `hunt`).** In coordinated team play, Workers only assist an ally's melee within `team_assist_reach` (default 10) and leave empty enemy Workers at shared piles alone (`team_worker_fights=0`) so harvesting keeps running.

### Early rush guard (`watch_rush`, `punish_rush`, duels and teams)

- Before `rush_window_ticks` (default 3,600 ticks / 3 minutes), an enemy Combat Ant or Thief closing in on our hill within `rush_radius` (default 14) or standing within `rush_line_radius` (default 3) of the walk to our busiest pile triggers `rushes` and immediately replans (`next_plan = 0`) into `ColonyGoal::Defend` with `rush_defenders` (default 2) fighters.
- `punish_rush` strikes detected rushers near home with Combat Ants (and adjacent bystanders against a Thief) whenever local strength outweighs the enemy (`rush_punishes`), while Workers keep harvesting.

### New knobs

| Knob | Default | League range | What it does |
| --- | ---: | --- | --- |
| `team_coord` | 1 | 0/1 | Master switch for 2v2 team coordination (only acts with an ally) |
| `team_yield_percent` | 80 | 40-120 | Yield a pile the ally works when the ally's walk is at most this % of ours |
| `team_pile_crowd` | 3 | 0-6 | Cap our crew to 1 when this many allied ants work a pile |
| `team_defend_radius` | 18 | 6-30 | Own Combat and Fire Ants this close answer a raid on the ally's hill |
| `team_focus_radius` | 5 | 2-12 | Allied fighters this close count toward local combat odds |
| `team_assist_reach` | 10 | 2-14 | Max distance a Worker leaves harvesting to assist an ally's melee |
| `team_worker_fights` | 0 | 0/1 | 1 restores Phase 19 Worker brawling against empty enemy Workers in team play |
| `rush_guard` | 1 | 0/1 | Master switch for early rush detection and punishment |
| `rush_window_ticks` | 3600 | 1200-7200 | Early-game window during which rush detection is active |
| `rush_radius` | 14 | 6-24 | Distance from our hill at which a closing Combat Ant or Thief is a rusher |
| `rush_line_radius` | 3 | 1-6 | Distance from our busiest food line that triggers the rush guard |
| `rush_defenders` | 2 | 1-4 | Fighters held on Defend while a rush is active |

The Arena reports `team_yields`, `team_hat_yields`, `ally_defenses`, `team_regroups`, `rushes` and `rush_punishes` only when nonzero. In `tools/league.py`, `team_*` knobs are gated by `team_coord` and `rush_*` knobs by `rush_guard`.

### Results

All seats Hard, `--no-wall-time`. Phase 19 baseline is `commander+team_coord=0,rush_guard=0:hard`; Phase 20 is `commander:hard`. Points are 1 per win and 0.5 per draw.

**2v2 teams (`--teams 0+2`, six shipped Score maps, seeds 1-10 on both team seat pairs, 120 games per build):**

| Build | W-D-L | Points | Avg team score (Cmd vs Std) | Net score diff | Phase 20 counters |
| --- | --- | ---: | --- | ---: | --- |
| Phase 19 baseline | 57-2-61 | 58.0 / 120 (48.3%) | 2,172 vs 2,154 | +17 | all 0 |
| Phase 20 default | **59-2-59** | **60.0 / 120 (50.0%)** | **2,239 vs 2,173** | **+66** | yields 468, hats 96, ally def 533, regroups 7, rushes 315, punishes 3,245 |

Per-map 2v2 highlights: TINY 37.5% -> 42.5% (+179 avg pts), SMALL 25.0% -> 30.0%, ISLANDS 10.0% -> 15.0%, TREASURE 50.0% -> 52.5% (+201 avg pts), GAUNTLET net score +79 -> +225.

**1v1 Score duels (nine Score maps, seeds 1-10 rotated, 180 games per row):**

| Matchup | Phase 19 baseline | Phase 20 default | Delta |
| --- | ---: | ---: | ---: |
| vs `rusher:hard` | 109.5 / 180 (60.8%, avg +157) | **117.0 / 180 (65.0%, avg +186)** | **+4.2 pp** (HELLRAISER 55.0% -> 92.5%) |
| vs Phase 19 baseline | — | **91.0 / 180 (50.6%, avg +8)** | **+0.6 pp** |
| vs `standard:hard` | 102.0 / 180 (56.7%, avg +118) | **102.5 / 180 (56.9%, avg +100)** | **+0.2 pp** |

### Checks

- Five new `test_ai` cases (P20.1-P20.5) covering defaults/names, allied pile yielding, ally hill defense (and prioritizing own hill under threat), skipping empty enemy Worker brawls in team play, and early rush detection/punishment while Workers keep harvesting. Full `test_ai` suite passed **835/835** (939,818 assertions, 0 failed).
- MSVC Release `/WX` builds `ants_ai`, `test_ai`, and `bot_arena` with 0 warnings.
- WSL GCC 13 (`-std=c++20 -Wall -Wextra -Werror -Wconversion -Wsign-conversion -Wshadow -Wpedantic -Woverlength-strings`) checks all modified/added C++ files with 0 warnings.
- `--repeat 2 --replay-check` passed on 2v2 (`TINY,SMALL,TREASURE`, seeds 1-3, 9 matches x2) and 1v1 vs `rusher:hard` (`TINY,SMALL,GAUNTLET,TREASURE`, seeds 1-3 rotated, 24 matches x2).
- `py tools/league.py --smoke` passed all 9 checks (122 games in 14 s).

## Phase 19 escorted Fire Base-Burn, safer Bomber Cut-Off and an active league search

**TL;DR** Issue #681 fixes the three reasons League Run #3 (88,272 games) rated full `playbooks=1` candidates at 1458-1490 Elo, below champion_0 at 1500. (1) A Fire Ant no longer walks alone onto the enemy's half. It waits for a Combat Ant escort or a clear route, and it pulls back when a fighter closes in. (2) Bomber Cut-Off waits for the opening economy, needs a high-value chokepoint, never runs while we contest food or defend, and aborts home when an enemy Combat Ant threatens the Bomber. (3) `tools/league.py` now turns `playbooks` (or `cheerio_situational`) on whenever a mutation changes one of its knobs, so the search stops wasting children on no-op mutations. In 360 Score duels against champion_0, `playbooks=1` went from 175.0 (48.6%) to 180.5 (50.1%), which closes the gap to a tie without beating it. Commander losses fell about 12%. Defaults (`playbooks=0`) stay byte-identical to Phase 16/17/18.

### Escorted Fire Base-Burn (`commander_playbooks.cpp`, `firefighter` in `commander_roles.cpp`)

- A burn site is **deep** when it is nearer the target's hill entrance than ours.
- Before a Fire Ant is sent to a deep site, it needs `fire_escort_min` of our Combat Ants within `fire_escort_radius`. It may also go when the route is clear, meaning no enemy Combat Ant within `2 * fire_escort_radius + 2` of the site or of itself. Otherwise it **holds** (`fire_escort_waits`). On our half it keeps harvesting. In enemy ground it walks back to its nearest escort or the hill queue (`fire_retreats`).
- While FireBurn is active with a deep site, `allocate` casts up to `fire_escort_min` spare Combat Ants (after defense and the Assault squad) as **Escort** members. An Escort leaves harvesting and stays within half the escort radius of the Fire Ant. It strikes any enemy that is not a Worker and comes within `fire_escort_radius + 1` of the Fire Ant.
- On every think, a playbook Fire Ant walking to a deep site with no escort beside it and an enemy Combat Ant within `fire_escort_radius + 2` stops and falls back (`playbook_guard`).
- A guarded deep site that we cannot escort (too few Combat Ants or reachable Combat hats) scores half, so the colony prefers Eco or Raid there.
- `fire_escort_min = 0` plays the Phase 18 lone Fire Ant.

### Bomber Cut-Off timing and cohesion

- Cut-Off scores nothing before tick `cutoff_min_tick`, for a cut worth less than `cutoff_min_gain` (a percentage of the enemy's walk, where a full cut counts 1000), while the squad is contested, while Defend is active, or until `playbook_stall_ticks / 2` after an abort.
- On every think, a Bomber walking to the cut aborts to the hill queue when an enemy Combat Ant is within `cutoff_threat_radius` of it or of the site (`cutoff_aborts`). The cut then waits as above, so the playbook pivots.

### League search (`tools/league.py`)

- `GATED_BY` maps `playbooks` to every `playbook_*`, `fire_*` and `cutoff_*` knob, and maps `cheerio_situational` to `cheerio_tight_margin` and `cheerio_threat_radius`. When `mutate()` changes a gated knob, it sets the switch to 1, unless the same mutation flipped that switch itself.
- The five new knobs are in `SPACE`. `--smoke` also checks 300 mutants of an all-off parent for the gating.

### New knobs (active only with `playbooks=1`)

| Knob | Default | League range | What it does |
| --- | ---: | --- | --- |
| `fire_escort_min` | 1 | 0-3 | Combat escorts a Fire Ant needs before a deep site, 0 lone (Phase 18) |
| `fire_escort_radius` | 4 | 2-10 | An own Combat Ant this close escorts the Fire Ant |
| `cutoff_min_tick` | 900 | 0-3600 | No Cut-Off in the opening economy |
| `cutoff_min_gain` | 50 | 0-1000 | Detour % a cut must cause for the playbook (full cut 1000) |
| `cutoff_threat_radius` | 5 | 0-12 | A Bomber on its way to the cut aborts when an enemy Combat Ant comes this close |

The Arena reports `fire_escort_waits`, `fire_retreats` and `cutoff_aborts` only when they are nonzero.

### Results

All seats Hard, `--rotate --no-wall-time`, on the nine Score maps with seeds 1-20 (360 games per row). Points are 1 per win and 0.5 per draw, from the tuned Commander's side. Phase 18 is the `feat/commander-playbooks-674` build. `fire only` is `playbook_cutoff=0,playbook_raid=0,playbooks=1`.

| Seat | vs champion_0 | vs Standard | Losses (vs champion_0) | Fires lit (vs champion_0) | Escort waits / retreats |
| --- | ---: | ---: | ---: | ---: | ---: |
| Phase 18 `playbooks=1` | 175.0 (48.6%) | 199.5 (55.4%) | 506 | 1006 | - |
| Phase 19 `playbooks=1` | **180.5 (50.1%)** | **201.5 (56.0%)** | **447** | 441 | 1651 / 243 |
| Phase 18 fire only | 182.5 (50.7%) | 198.5 (55.1%) | 429 | 1405 | - |
| Phase 19 fire only | 178.0 (49.4%) | 195.0 (54.2%) | 424 | 549 | 2099 / 325 |

- Full playbooks: escorts cut Commander losses by 59 against champion_0 and 56 against Standard (484 to 428). Banked food rose (484,135 to 494,540 against champion_0). The win rate moved from 1.4 points under even to even, but that is within noise at 360 games (one standard error is about 2.6%).
- Fire only: the Fire Ant lights 61% fewer walls because it now waits. Losses barely move because Fire-only seats have few Combat Ants to escort with. The 4.5-point drop is within noise. The league should tune `fire_escort_radius` and `fire_escort_min` for this archetype.
- Cut-Off planted 0 bombs (Phase 18: 7 in 360). On the shipped Score maps no trench adds 50% or more to the enemy's walk (Phase 18 traces: 1-11%). Cut-Off now only runs where a real chokepoint exists, such as the P18.3 gap. The league can lower `cutoff_min_gain`.
- Phase 19 does not beat champion_0 outright. It removes the deficit, so the next league run explores the playbook space on even terms with the new gating.

### Checks

- With default knobs, Score reports (TINY, TREASURE and SMALL, seeds 1-3 rotated) and 187 reports (TINY and TREASURE, seeds 1-2) are byte-identical to the Phase 18 `bot_arena`.
- Four new `test_ai` cases. P19.1 checks defaults and names. P19.2 checks that every deep Ignite click leaves with the escort beside the Fire Ant, and that `fire_escort_min=0` walks in alone. P19.3 checks that a lone Fire Ant never enters a guarded enemy exit and records escort waits. P19.4 checks that Cut-Off waits for tick 900 and that a Bomber aborts home from a guarded gap without mining it. The full suite passed 830/830.
- MSVC Release `/WX` builds `ants_ai`, `bot_arena` and `test_ai` with zero warnings. GCC 13 builds `test_ai` and `bot_arena` from an LF tree with `-Werror -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Woverlength-strings`, also with zero warnings.
- MSVC and GCC 13 give identical match JSON with `playbooks=1,cheerio_situational=1` on TINY, GAUNTLET and SMALL, seeds 1-2 rotated.
- 24 matches with `playbooks=1,cheerio_situational=1` on TINY, SMALL, GAUNTLET and TREASURE, seeds 1-3 rotated, passed `--repeat 2 --replay-check`.
- `py tools/league.py --smoke` passed: 122 games in 14 s, all nine checks including the new gating check.
- On an LF tree, `bot_brawl_mutants.json` (38) and `library_guard_mutants.json` (33) validate with `--check`.

## Phase 18 adaptive playbooks and the situational Cheerio reserve

**TL;DR** CommanderBot can now play four playbooks instead of always sending three Combat Ants at the leader: Eco (contested food), Raid (the Phase 17 Combat raid), Fire Base-Burn and Bomber Food Cut-Off. Every strategy look scores them from the live map, the power-ups we hold or can reach, and each playbook's recent progress. It pivots when a playbook stalls or a raid trades badly. A situational Cheerio reserve holds the home Cheerios only under a threat or while the score is tight. All 16 new knobs are in `CommanderParams`, `bot_arena` and the league search space. They are **off by default**, so the default Commander is byte-identical to Phase 17. In Arena tests the playbooks were neutral without Fire Base-Burn and cost about 9 of 360 Score duels with it, so the league tunes them before any default changes.

### Playbooks (`src/ants_ai/commander_playbooks.cpp`)

- **Scoring.** Eco scores `playbook_eco` while food is left. Raid scores `playbook_raid` when we hold or can reach at least two Combat Ants. It gets +50 when the leader has banked `raid_min_loot` and +30 while the squad is contested. Fire Base-Burn scores `playbook_fire` when a Fire Ant or a reachable Fire hat and a burn site exist. Busy sites and sites at the enemy exit add up to +100, enemy traffic adds 10 per ant (up to +100), and an enemy Fire Ant, which can put the walls out, takes away 60. Cut-Off scores `playbook_cutoff` when a Bomber or a reachable Bomber hat and a cut site exist, plus up to 100 for the detour it causes. A setting of 0 turns a playbook off.
- **Selection.** The best score wins. An incumbent keeps the plan for `minimum_hold` ticks, and a challenger must reach `challenger_lead_percent` of its score, the same rule as the goals. Ties go in order Eco, Raid, FireBurn, Cutoff. No playbook uses the random stream, so seeds replay exactly.
- **Progress and pivot.** Eco progresses when our score rises. Raid progresses when an enemy ant dies or we gain a Combat Ant. FireBurn progresses when a fire it ordered is burning or we gain a Fire Ant. Cutoff progresses when a bomb it ordered appears or we gain a Bomber. A playbook with no progress for `playbook_stall_ticks` has stalled. So has a raid that loses two more Combat Ants than it kills. A stalled playbook keeps `playbook_pivot_percent` of its score for another `playbook_stall_ticks`, so the colony pivots to the next best one.
- **Effects.** Raid is the Phase 17 behavior. The other three keep the Combat Ants on food. They give the Raid goal no fighters unless the squad is contested, and they skip Combat hats unless there is an escort opening, a contest or a defense. Fire Base-Burn gives one Fire Ant the burn site once defense, the home wall and breaches have what they need. Cut-Off gives one Bomber the cut site and lets the colony take a Bomber hat for it. A fire or bomb that defense or the wall asks for always comes first. 187 games, sealed starts and minefields never use playbooks.

### Sites (`scan_sites` in `src/ants_ai/commander_routes.cpp`)

- The target is the leader, or else the first rival with a hill. Its main food is the pile with the most points per step of its walk that still holds `cutoff_min_food` points.
- The scan follows the enemy's cheapest walk from its hill exits to that pile. A **trench** is the narrowest row or column of the enemy's walkable ground through a path tile, at most `cutoff_trench_tiles` wide. Tiles we already mined stay in the trench but need no new bomb. Our bombs do not block the enemy's engine walk (rule R7), but bots detour around them. Wider ground is tested as a single tile. Each scan tests every narrow crossing first and fills up to eight tests with single tiles spread along the walk. It reruns every 200 ticks and at once when the last site burns or is mined.
- **Gain** is the percentage the trench adds to the enemy's walk. A full cut counts 1000. Cut-Off needs `cutoff_min_detour` and a cardinal tile beside the site that we can still walk to. Fire Base-Burn takes sites within `fire_base_radius` of an enemy hill exit, sites with `fire_min_traffic` enemy traffic, or sites that meet the detour threshold. It keeps the best four sites and lights the first one that no enemy is about to reach (`cast_threatened`). Otherwise the Fire Ant walks to five tiles short of the best site and waits there.
- **Safety against trapping ourselves.** A site must be open ground (`bomb_ground`, no fire, no bomb) at least 6 tiles from our hill entrance. With the whole trench blocked, our walk to the three cheapest piles on our side must stay within `cutoff_self_percent` of its length, and so must our walk to piles our ants work now and our cheapest food anywhere. Our own bombs block our ants (R7) and fire blocks everyone, so this check covers both. The Bomber plants from a cardinal tile on our side and then walks home as before. It never plants on a mined tile, which would defuse its own bomb.
- Bridges cannot be bombed. Only Swimmers remove them. A bridge crossing is cut at its narrow land approach when one exists.

### Situational Cheerio reserve (`hold_cheerios`)

The always-on `cheerio_reserve` switch was removed in #701. With `cheerio_situational = 1` the Phase 16 reserve (safe home piles worth 30 or more) is held only in these cases:

- **A threat.** Defend is active, or an enemy Thief or Combat Ant is within `cheerio_threat_radius` of our raid tile or entrance. Food on the map cannot be stolen from the bank.
- **A tight score.** The gap to the best rival is within `cheerio_tight_margin` in the second half of the match, which keeps the quickest food for the final bank.

It is spent freely when we lead by more than the margin, trail by more than it, or nothing threatens us. The Phase 16 releases still apply: the final bank timing, a short-handed hatch and heal bites.

### Knobs (all off or neutral by default)

| Knob | Default | League range | What it does |
| --- | ---: | --- | --- |
| `playbooks` | 0 | 0/1 | 1 scores and pivots between the four playbooks |
| `playbook_eco`, `playbook_raid` | 100, 100 | 40-200 | Base scores of Eco and Raid |
| `playbook_fire`, `playbook_cutoff` | 120, 120 | 0-250 | Base scores of Fire Base-Burn and Cut-Off, 0 never |
| `playbook_stall_ticks` | 1200 | 400-3600 | No progress for this long is a stall, and a stall lasts this long |
| `playbook_pivot_percent` | 40 | 0-100 | Share of its score a stalled playbook keeps |
| `fire_base_radius` | 4 | 0-10 | Burn sites this close to an enemy hill exit count as the base |
| `fire_min_traffic` | 2 | 1-10 | Enemy traffic near a corridor site that makes it worth burning (carriers count twice) |
| `cutoff_min_food` | 200 | 0-1000 | Points the enemy's main pile must still hold |
| `cutoff_min_detour` | 10 | 0-200 | Percentage a cut must add to the enemy's walk |
| `cutoff_self_percent` | 110 | 100-200 | Largest growth allowed in our own trips |
| `cutoff_trench_tiles` | 3 | 1-6 | Widest corridor that is trenched tile by tile |
| `cheerio_situational` | 0 | 0/1 | 1 holds the Cheerio reserve case by case |
| `cheerio_tight_margin` | 300 | 0-1000 | Score gap that counts as tight |
| `cheerio_threat_radius` | 10 | 2-20 | Distance from our hill at which an enemy Thief or Combat Ant is a threat |

`bot_arena --print-commander-params` prints all of them. `commander+playbooks=1,playbook_fire=60` tunes a seat. In `tools/league.py`, `playbooks` and `cheerio_situational` are flags that a mutation flips. Older Hall of Fame files that lack a knob get its default, which means Phase 17 play. The Gauntlet specialists `bomber_siege` and `fire_base_burner` now play their real playbooks (`playbooks=1` with the other attacking playbooks off) on top of the Siege and Thief styles. The Arena reports `playbook_switches`, `playbook_stalls`, `enemy_fires`, `cutoff_bombs` and `cheerio_holds` for a Commander seat only when they are nonzero, so default reports stay byte-identical.

### Results

All seats Hard, `--rotate --no-wall-time`, Commander against Standard. The duels use the nine Score maps (TINY, SMALL, MEDIUM, GAUNTLET, TREASURE, ISLANDS, Bombz Away, HELLRAISER and POPcOrN) on seeds 1-20 (360 games). The teams are 2v2 on TREASURE and TINY with seeds 1-10 (20 games).

| Commander seat | Score duels | Points (Commander : Standard) | Commander losses | Fires at the enemy | Cut bombs |
| --- | ---: | ---: | ---: | ---: | ---: |
| defaults (Phase 17) | 193/360 | 519,410 : 479,100 | 392 | 0 | 0 |
| `playbooks=1` | 184/360 | 498,405 : 475,460 | 484 | 552 | 7 |
| `playbooks=1,playbook_fire=0` | 193/360 | 515,500 : 481,120 | 433 | 0 | 7 |
| `playbooks=1,playbook_fire=60` | 192/360 | 512,955 : 479,575 | 453 | 60 | 7 |
| `playbooks=1,fire_base_radius=0,fire_min_traffic=4` | 186/360 | 508,645 : 480,925 | 452 | 196 | 7 |
| `cheerio_situational=1` | 188/360 | 518,325 : 477,825 | 393 | 0 | 0 |
| `playbooks=1,cheerio_situational=1` | 180/360 | 495,530 : 478,850 | 482 | 548 | 9 |

| 2v2 teams | Wins |
| --- | ---: |
| defaults | 7/20 |
| `playbooks=1` | 4/20 |
| `cheerio_situational=1` | 6/20 |
| `playbooks=1,cheerio_situational=1` | 4/20 |
| `playbooks=1,playbook_fire=0` | 9/20 |

- The Eco/Raid pivot and Cut-Off are neutral. Fire Base-Burn at full weight lit 552 fires near enemy hills and corridors, but its Fire Ants walked into enemy territory and died more often: about 0.25 more losses a game. At `playbook_fire=60` it rarely wins the plan and costs one game.
- Cut-Off finds real chokepoints only where the map has them. In the traced games a trench added between 1% and 11% to the enemy's walk (11% at the narrowest GAUNTLET crossing), so it planted only 7 cut bombs in 360 games. In the gap test (P18.3) the gap is the only way to the enemy's food, so the cut is total.
- The situational reserve held on 26,582 economy looks and changed 5 of 360 duels, a little worse than never holding.
- In 2v2 teams `playbooks=1,playbook_fire=0` won 9/20, against 7/20 for the defaults. Twenty games are too few to change a default, but this is a good start for the league.
- The defaults therefore stay at Phase 17. The next league run (`py tools/league.py --threads 8`) searches all 16 new knobs. A champion that turns a playbook on must pass the same promotion gate as any other.

### Checks

- With the default knobs, Score and 187 reports (TINY, TREASURE and SMALL, seeds 1-3 rotated, and 187 on TINY and TREASURE, seeds 1-2) are byte-identical to the Phase 17 `bot_arena`.
- Five new `test_ai` cases: P18.1 defaults and names, P18.2 Fire Base-Burn lights the enemy exit and never our side, P18.3 Cut-Off trenches the enemy's only gap but not when the gap is our own only way to food, P18.4 a stalled raid pivots to Eco and 187 never scores playbooks, P18.5 the situational reserve holds under a threat only.
- 24 Commander games with `playbooks=1,cheerio_situational=1` on TINY, SMALL, GAUNTLET and TREASURE, seeds 1-3 rotated, repeated deterministically and passed `--replay-check` (`--repeat 2`).
- MSVC and GCC 13 give identical match JSON with `playbooks=1,cheerio_situational=1` on TINY, GAUNTLET and SMALL, seeds 1-2 rotated (12 games).
- A clean MSVC Release build of `ants_ai`, `bot_arena` and `test_ai` with `/WX` had zero warnings, and the full suite passed (826 cases, 821 before this phase). GCC 13 built `test_ai` and `bot_arena` from an LF tree with `-Werror -Wconversion -Wsign-conversion -Wshadow -Wpedantic -Woverlength-strings` and zero warnings.
- `py tools/league.py --smoke` passed: 122 games in 12 s, with mutants drawn from the 41-knob space. On an LF tree, both mutant specs that touch the changed files (`bot_brawl_mutants.json` and `library_guard_mutants.json`) validate with `--check`.
