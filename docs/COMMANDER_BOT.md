# CommanderBot in the Arena

Issue #528 keeps CommanderBot behind the headless Arena factory. The game and room registry reject `commander`. StandardBot remains the live opponent. Rollout requires a winning Arena comparison and David's playtest approval.

## Phase 24 contested-midfield-first harvesting

**TL;DR** Issue #703 is a veteran meta: every unit of contested midfield food is a two-fold swing (ours, and denied to the rival), while the food behind our own hill waits for us. With `midfield_first` (`commander_midfield.cpp`), once the opening crew is hatched, a 2v2 colony eats neutral-zone food before its safe home food. A midfield pile goes first only while it earns at least half (`midfield_rate_percent` 50) of the best home pile's points per trip. Workers never take a midfield pile that more enemy Combat Ants guard than we escort; those piles are left to the Combat Ants' `contest_pile`. In TRUE 2v2 Top vs Bottom (`--teams 0+3`, six maps, 480 games against `standard:hard`) CommanderBot went from **333.5 (69.5%) to 340.5 (70.9%)**. TREASURE went from 52 to **59** of 80, and no map lost a point. Duels lost TREASURE with the feature on (25 to 20 of 40), so the default `1` acts only with an ally. In 1v1 and in 187 the default is byte-identical to #701.

### Design

- **One ranking, three modules.** Midfield and home come from `assess_food`'s zones (`commander_strategy.cpp`): midfield is `z.neutral` (distance ratio 55 to 145) and `z.open` (not conceded); home is a ratio under 55. Its `limits` still hold, so a pile conceded to an army or yielded to the ally (limit 0) is never midfield.
- **Ordering, not clicks.** `HarvestTask::set_priority_piles` (`tasks.cpp`) puts the chosen piles in tier 0 and moves every other pile one tier back; within a tier, points per trip still decide. `economy()` sets it after `harvest_owner()` has stamped every `m.owner`, so nothing reads a stale owner (the `kLook` invariant from #701). No click is ever suppressed: a priority pile that is full, limited or excluded for an ant leaves that ant to the next pile on the same look. Zero idle holds without a `contest_skip_until` of its own.
- **Workers and Combat Ants agree (`pile_forces`).** One count of enemy non-fighters, enemy Combat Ants and our and the ally's Combat Ants within `combat_contest_radius` (6) of a pile serves both sides. A midfield pile is hot when its guards outnumber our escorts. Escorts are those Combat Ants plus the ones `contest_harvest` is walking there. A hot pile gets limit 0 for `HarvestTask` (`midfield_hot_skips`). `contest_pile` (rewritten on the same count, behavior unchanged) still sends a free Combat Ant there while the guards number at most ours plus itself. A lone enemy Combat Ant (opposition 20) is below `assess_food`'s concession bar of 30, yet it kills Workers; this is the case the hot rule exists for.
- **Gate (`midfield_on`).** The knob's seats (1: with an ally, 2: duels too). Score play, not 187. Open land only: not `sealed`, `connected`, `long_haul` or an active crossing, so ISLANDS and bridged maps are untouched. Post-hatch: the colony has its full opening crew (`team_hatch_cap` 4 in 2v2, 3 in duels), so the TINY and SMALL hatch tempo is untouched. The look also needs home food to save, and enough clock to bank it afterwards (`reserve_released`'s rate: 600 ticks plus 60 a unit).

### Knobs (`CommanderParams`, `bot_arena commander+K=V`, `tools/league.py`)

| Knob | Default | Max | #701 value | Meaning |
| --- | ---: | ---: | ---: | --- |
| `midfield_first` | 1 | 2 | 0 | neutral-zone food before the safe home food once the crew is hatched: 1 2v2, 2 duels too |
| `midfield_rate_percent` | 50 | 200 | | a midfield pile goes first while it earns this % of the best home pile's points per trip |

`commander+midfield_first=0` plays #701 byte for byte. Fixed-seed captures (1v1 Score, 1v1 187 and TRUE 2v2 `--teams 0+3`, all six maps, 132 games): every report is byte-identical, and every replay is byte-identical apart from the embedded commit id and its header CRC. Both knobs are `TEAM_ONLY` in `tools/league.py`, `DUEL_CAPS` caps `midfield_first` at 1, and `--smoke` asserts the cap. The Arena reports `midfield_looks` (looks that put midfield first) and `midfield_hot_skips` (guarded midfield piles left to the Combat Ants).

### Benchmarks (`bot_arena`, Hard, `standard:hard` opponents)

TRUE 2v2 Top vs Bottom (`--teams 0+3`), Commander on 0+3 and on 1+2, six Score maps, 240 games per row:

| Seeds | #701 (`midfield_first=0`) | Phase 24 (default 1) |
| --- | ---: | ---: |
| 1-20 | 164.0 (68.3%) | **170.0 (70.8%)** |
| 31-50 | 169.5 (70.6%) | **170.5 (71.0%)** |
| 480 games | 333.5 (69.5%) | **340.5 (70.9%)** |

Per map over the 480 games (of 80), #701 against Phase 24: TINY 71 / 71, SMALL 39 / 39, MEDIUM 79 / 79, GAUNTLET 79 / 79, TREASURE 52 / **59**, ISLANDS 13.5 / 13.5. Over the four 240-game sides, `midfield_looks` were almost all on TREASURE (117,000 looks); SMALL had 160 and the others none. `midfield_hot_skips` came to 4,384 on TREASURE and 239 on MEDIUM.

1v1 against `standard:hard`, six maps, seeds 1-20 rotated (240 games): #701 and the default both scored **132.0** (same games). With `midfield_first=2` the score was 126.0, with TREASURE falling from 25 to 20 of 40 and TINY from 20 to 19. 1v1 187 (120 games): 43.0 at every setting, because the feature never acts in 187.

### Tried and left out

- **Midfield strictly first (a trip budget of 300% of the nearest home pile, no rate check):** 2v2 seeds 1-20 scored 162.0 against #701's 164.0 (MEDIUM 40 to 37), and duels 123.5 against 132.0 (TREASURE 25 to 17.5). Putting thin midfield food ahead of rich home food overrides the denial order's points-per-trip weights, which already price the swing.
- **Ablations on TINY, MEDIUM and TREASURE** (1v1: 120 games, #701 66.0; 2v2 MEDIUM and TREASURE: 80 games, #701 66):

  | Variant | 1v1 | 2v2 |
  | --- | ---: | ---: |
  | priority at rate 50 plus hot caps (shipped) | 60.0 | **72** |
  | priority at rate 50, no hot caps | 57.0 | 68 |
  | hot caps only | 67.0 | 70 |
  | priority at rate 100 plus hot caps | 67.0 | 63 |
  | priority at rate 30 plus hot caps | 56.5 | 64.5 |

  In duels every priority setting lost TREASURE, so duels stay off at the default. Hot caps alone gained 1 duel point, which is noise at 120 games, so the feature stays a single switch.

### Checks

- `test_ai`: P24.1 to P24.6 are new. They cover the knobs and their bounds, midfield before home once the crew is hatched (duel at 2, 2v2 at 1; not at 0, and not in a duel at 1), an untouched opening (two Workers: the same orders at 0 and 2), Workers leaving a guarded pile while an escort lets them go (including a pile that Phase 16's contested order alone would send them into), zero idle (six Workers all ordered within the first looks), and 0 and 1-in-duels giving identical orders. Each fix, reverted alone, fails a case: no hot caps (P24.4), no crew gate (P24.3), no priority (P24.2, P24.4, P24.5), no escort count (P24.4), mode 1 acting in duels (P24.2, P24.6). The full suite runs 875 cases with 0 failures.
- MSVC Release `/WX`: 0 warnings. GCC 13 strict (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Woverlength-strings -Wunused -Werror`): 0 warnings, all 46 Commander P2x cases pass.
- `py tools/league.py --smoke` passed 11 of 11 checks. LF-normalized mutant specs touching the changed files (`bot_homemines`, `powerup_gate_cap`, `docker_layers`, `lvl_core`, `bot_bombs`, `bot_defence`, `bot_fight`, `bot_food`, `bot_gone`, `bot_hits`, `bots_kill`, `bot_brawl`, `library_guard`) all apply, and `test_mutant_specs` passes 8 of 8.
- New and changed modules stay small: `commander_midfield.cpp` is 126 lines, `commander_combat_food.cpp` 122 and `commander_economy.cpp` 146.

## Issue #701 architectural cleanup (behavior-preserving)

**TL;DR** CommanderBot was restructured without changing a single decision. `State::run()` is now an explicit priority table, every module reads enemies from one shared per-look snapshot, `economy()` gives each ant exactly one named owner, the two 1,100-line files are split into single-purpose modules, and four losing switches are gone (`cheerio_reserve`, `team_control`, `team_assist`, `team_rally`). Fixed-seed replays from before and after the change are **bit-identical** on all six shipped maps: 132 games in total, covering 1v1 Score duels (rotated), 1v1 187 duels and TRUE 2v2 Top vs Bottom (`--teams 0+3`, both sides).

### What changed

- **Priority table (`commander_steps.cpp`).** `run()` first refreshes what every step reads, then walks `kLook`. This is a table of named steps (`heal`, `lost_target`, `brawl`, `hop`, `repair_first`, ... `pickup`, `economy`), one per block of the old early-return chain, in the same order. A step returns true when it issued the look's click or owns the rest of the look (a 187 brawl, a pilot's launch site, a bridged map, a lockout, a sealed island). Bridged maps run their own table, `kConnected`, in `commander_steps_bridged.cpp`. The open-ground and sealed-island steps are in `commander_steps_open.cpp`.
- **Shared threat snapshot (`commander_threats.cpp`).** `run()` takes the enemy ants (not ours, not the ally's) once, in `v.others()` order, so every first match and every tie is unchanged. Modules ask `enemies(v)`, `enemy_near(v, tile, radius, filter)` or `any_enemy(v, pred)` with an explicit `ThreatFilter`: `kFighters`, `kSkipHats`, `kSkipEntering`, `kSkipMound`, or `kTargetable` (the last three together). 49 inline enemy loops across 16 modules now use it. Loops that also count allies, or that name one enemy team, are unchanged. The snapshot checks that it belongs to the current view and tick, and refreshes itself if not.
- **One owner per ant (`commander_economy.cpp`).** The 11-term flag expression in `economy()` (`contesting`, `squad_hold`, `freed`, `fetching`, ...) is now `harvest_owner()`. It returns one `Owner`: `Harvest`, `Repair`, `Recovery`, `Contest`, `MineSafe`, `Lockout`, `Pursuit`, `Squad`, `Escort`, `Order` or `Fetch`. Carriers are `Carrier`, and ants a ledger task holds are `Task`. Every owner except `Harvest` reserves the ant from `HarvestTask`. The tests are pure, so the order only names the owner. The ant is reserved exactly when the old expression reserved it. The owner is stored in `Member::owner` at each harvest step.
- **Per-ant memory in `Member`.** The State-level maps `snack`, `peeled`, `contest_skip` and `forage` are now `Member::memory` fields. They die with the ant (ids are never reused) and survive a role change (`allocate()` keeps `memory` across `m = Member{}`), just as the maps did. `flights`, `struck` and `observed` stay as maps.
- **Retired switches.** `cheerio_reserve` (Phase 16: every timing lost TREASURE to Standard) and `team_control`, `team_assist` and `team_rally` (Phase 22: TINY 2v2 won 1 of 60 with them on) are gone, along with their branches, `control()` and `CommanderBot::set_cheerio_reserve`. `set_commander_param` still accepts the four names at 0, their old default, so older `--params` files and Hall of Fame entries load. Any other value is an error. `tools/league.py` no longer mutates them, and `champion_0.json` no longer lists `cheerio_reserve`. Bridged and sealed maps keep `assist()` and the hill rally clicks, as before. The situational reserve (`cheerio_situational`) is unchanged.

### Module map (`src/ants_ai/`)

| Module | Lines | Job |
| --- | ---: | --- |
| `commander_bot.cpp` | 343 | construction, click validation and issue, command fates, `think()` |
| `commander_steps.cpp` | 324 | `run()`: the look's refresh, the `kLook` table, the common steps |
| `commander_steps_open.cpp` | 132 | open-ground and sealed-island steps |
| `commander_steps_bridged.cpp` | 89 | the `kConnected` table and its steps |
| `commander_threats.cpp` | 43 | the per-look enemy snapshot and its filters |
| `commander_economy.cpp` | 144 | `harvest_owner()`, `economy()`, the Cheerio reserve |
| `commander_dispatch.cpp` | 162 | the ledger role of an ant, island orders, the doorway, task proposals |
| `commander_reflex.cpp` | 210 | hits taken, retaliation, adjacent contact, hat claims, the hunt |
| `commander_squad.cpp` | 329 | damage and recovery, pursuit, the squad fight |
| `commander_drown.cpp` | 108 | water knockback strikes |
| `commander_support.cpp` | 244 | the 187 joint opening, ally assist, supply drops, utility hats |
| `commander_roles.cpp` | 231 | the wall keeper, casts, Thief, Fire Ant, Swimmer, Bomber, hat pickups |
| `commander_bomber.cpp` | 225 | the Bomber meta and the duel Bomber hat |
| `commander_bomb_sites.cpp` | 173 | our lanes, perimeter sites, fight-bomb tiles |
| `commander_base_bomb.cpp` | 149 | Phase 23 enemy-doorway mines and their abort |
| `commander_torch.cpp` | 271 | the Fire Ant lock, the Fire Ant hunt, the mid-game lock |
| `commander_thief_guard.cpp` | 212 | the approach radar and the Thief guard |
| `commander_combat_food.cpp` | 131 | Phase 23 zero-idle Combat Ants |
| `commander_util.hpp` | 31 | `occupied`, `power`, `centroid` (previously private copies in three files) |

`commander_strategy.cpp` (587), `commander_routes.cpp` (603), `commander_vault.cpp` (765), `commander_playbooks.cpp` (327) and `commander_team.cpp` (286) kept their jobs. Before the change, `commander_meta.cpp` had 1,110 lines, `commander_micro.cpp` 1,180 and `commander_bot.cpp` 970. Every module now has 350 lines or fewer, except the three older ones above, which this change did not split. In total the CommanderBot sources grew from 6,260 to 6,657 lines. The additions are file headers, the step wrappers and the owner enum. `control()` (85 lines) was removed.

### Verification

- **Bit-identical replays.** Before and after binaries were built from `4320abc06`. `bot_arena --no-wall-time --save-replays` was run with `commander:hard` against `standard:hard` on TINY, SMALL, MEDIUM, GAUNTLET, TREASURE and ISLANDS. Runs covered 1v1 Score seeds 1-3 rotated (36 games), 1v1 187 seeds 1-2 rotated (24), and TRUE 2v2 `--teams 0+3` seeds 1-6 with Commander as Top and as Bottom (72). Every report JSON and every `.antsrep` replay file had the same SHA-256 (replay content is deterministic; only the file name carries the wall clock).
- `test_ai` passed. Commander 24, 25 and 27 pinned the removed open-ground assist and are retired. P16.8 now covers the situational reserve under threat. P701.1 covers the retired switches and P701.2 covers the open-ground 2v2 assist staying off.
- MSVC `/WX` and the GCC 13 strict build (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Woverlength-strings -Wunused -Werror`) both completed with 0 warnings. `league.py --smoke` passed, and the LF-normalized mutant specs (`bot_brawl`, `library_guard`, `test_mutant_specs.py`) passed.

## Phase 23 zero-idle Combat Ants and offensive base mines

**TL;DR** Issue #699 comes from David's review of a Phase 22.1 TREASURE replay. It found Combat Ants standing or walking empty-handed for long spans, and no Bomber pressure on enemy hills. Two 2v2 features answer it. **Zero-idle Combat Ants** (`combat_harvest`): a squad Combat Ant with no enemy within `combat_leash` (5) of it harvests, going first to the pile the enemy is working. It peels off for a carrier, Thief or specialist on its leash and returns to food afterwards. **Offensive base mines** (`base_bomb`): once our perimeter is laid, a healthy Bomber mines the doorway of an undefended enemy hill, the tiles every enemy trip crosses. It turns home if an enemy Combat Ant closes in. In TRUE 2v2 Top vs Bottom (`--teams 0+3`, six Score maps, against `standard:hard`, 480 games) CommanderBot went from **321.5 (67.0%) to 325.5 (67.8%)**. TREASURE rose from 43 to 48 of 80, MEDIUM fell from 77 to 75, and there were **0 own-bomb deaths**. Both features act only with an ally (value 1). In 1v1 the defaults are byte-identical to Phase 22.1. On TREASURE against Standard, both features lost duels (see below), so they are opt-in there (value 2).

### What the replay showed (measured)

New Arena counters sample every living Combat Ant at every look. `combat_carrying` counts looks with food. `combat_idle` counts looks empty-handed with no enemy within 3 tiles. `combat_stand` is the part of `combat_idle` with no order and no walk. Phase 22.1 on 1v1 TREASURE against Standard (60 games): carrying **5.3%**, idle 55.4%, standing 12.5%. The "idle" spans are mostly squad walks after far enemies (`pursue` chases any enemy on the map) and the walk home after `Withdraw`.

### Zero-idle Combat Ants (`combat_harvest`, `commander_combat_food.cpp`, `commander_squad.cpp`, `commander_reflex.cpp`)

- **Engine fact.** A Combat Ant carries food at Worker speed. A walking Combat Ant that got no order for 2 s strikes any enemy within 2 tiles, then resumes its saved order, including a harvest loop (`auto_engage_check`, `combat_system.cpp`). A harvesting Combat Ant therefore still fights at close range.
- **Release (`squad_free`).** An `Assault` Combat Ant is released to food while no enemy (not on a mound, not entering a base) is within `combat_leash` of it. Exceptions: our Defend window (`defend_until`), recovery and heal walks. `economy()` no longer reserves it, and `combat()` leaves it out of the squad.
- **Leash squad.** The Combat Ants an enemy came near strike it where they stand: no rally walk and no walk home. `pursue` only takes prey within the leash. A lone one is left to `hunt` and the engine reflex. A pack already walking at its prey is not clicked again. The first version re-clicked every look, used up the 100-click APM window and froze the colony (found by P23.2).
- **Peel (`hunt`).** A Combat Ant walking to food may be sent at a carrier, Thief or non-Worker within the leash (the odds check is unchanged). It gets a 60-tick no-repeat window (`Member::memory.peel_until`).
- **Contested food (`contest_pile`, `contest_harvest`).** A free Combat Ant goes to the pile with enemy ants within `combat_contest_radius` (6) of it: most enemy ants (a carrier counts twice) per trip, and never into more enemy Combat Ants than ours there. One already looping on a quiet pile is moved at most every 200 ticks, because the engine's harvest loop never makes it idle. With no contested pile, `HarvestTask` takes it like a Worker.

### Offensive base mines (`base_bomb`, `bomber_meta` step 4)

- **Gate.** Score play on open ground (`meta_bombs`), three or more ants, Bomber HP 6 or more. Every perimeter site must already hold a bomb, there must be no defusal or fight bomb to make (steps 1 and 2 come first), and the hill must be quiet (`defend_until`).
- **Site (`base_site`).** For each enemy team, `Routes(v, enemy)` maps its walks from its queue row (`HillInfo::starts`) to its three cheapest piles and to every pile it works. A worked pile has an enemy ant within 3 tiles of it, or an enemy carrier within 6 (Phase 23.1: before, any carrier anywhere marked every pile worked), and counts 3 times. The best tile 1 to 3 tiles outside the queue row carries the most trips (the doorway, ×100). The second choice is a tile within 2 of a worked pile's end (a food choke, ×60). Skipped: a hill farther than `base_bomb_reach` (40) from the Bomber. Under Fog of War, a hill whose entrance is not in Active Vision. A hill with a threat (`commander_base_threat`: an enemy Combat Ant or Fire Ant, or three other enemy ants not carrying and not entering their hill) within `base_bomb_guard` (6) of its entrance or of the site. A hill our Thief is within 12 of, because a throw could land it on our own mine. A hill that already has `base_bomb_count` (2) of our mines within 4 of its door. Tiles on the mound, on our lanes (`on_lane`), within 2 of the raid tile, beside our or our ally's ants, or beside another bomb.
- **Abort (`base_abort`).** Runs before the three-ant check (`bomber_free`), so a colony that shrank mid-walk still pulls its Bomber back. A threat within `base_bomb_guard` of the Bomber itself turns it home (`Return`, `base_bomb_aborts`). A threat only at the far site stops the Bomber where it stands, and `HarvestTask` puts it on the nearest food (`base_bomb_redirects`) instead of an empty-handed walk home across the map. No new site is chosen for 600 ticks.
- **Self-bomb safety.** Our own and allied bombs are walls to our own paths, so only a knockback or throw can land one of ours on our mine. Over the 480 validation games: 0 own-bomb deaths.

### Knobs (`CommanderParams`, `bot_arena commander+K=V`, `tools/league.py`)

| Knob | Default | Max | Phase 22.1 value | Meaning |
| --- | ---: | ---: | ---: | --- |
| `combat_harvest` | 1 | 2 | 0 | squad Combat Ants harvest while no enemy is on their leash: 1 2v2, 2 duels too |
| `combat_leash` | 5 | 20 | | an enemy this close pulls a Combat Ant off food |
| `combat_contest_radius` | 6 | 20 | | enemy ants this close to a pile make it the Combat Ants' pile |
| `base_bomb` | 1 | 2 | 0 | a healthy Bomber mines an undefended enemy doorway: 1 2v2, 2 duels too |
| `base_bomb_count` | 2 | 6 | | our live mines at one enemy door at most |
| `base_bomb_guard` | 6 | 20 | | an enemy Combat Ant this close to the hill, site or walking Bomber calls it off |
| `base_bomb_reach` | 40 | 200 | | the enemy hill lies at most this far from the Bomber |

`commander+combat_harvest=0,base_bomb=0` plays Phase 22.1. In 1v1 the defaults already do: 240 duels each against `standard:hard` (132.0) and `rusher:hard` (156.5), seeds 1-20 on all six maps, gave the same points and average scores as `combat_harvest=0`. All seven knobs are `TEAM_ONLY` in `tools/league.py`, because the league plays duels, where value 1 changes nothing. The Arena reports `combat_samples`, `combat_carrying`, `combat_idle`, `combat_stand`, `combat_harvests` (contested-pile clicks), `base_bombs`, `base_bomb_aborts` and `base_bomb_redirects`. `tools/league.py` caps `combat_harvest` and `base_bomb` at 1 in duel mutants (`DUEL_CAPS`), so a parent from a team run never carries 2 into a duel.

### Benchmarks (`bot_arena`, Hard, `standard:hard` opponents)

TRUE 2v2 Top vs Bottom (`--teams 0+3`), Commander on 0+3 and on 1+2, six Score maps, 240 games per row:

| Seeds | Phase 22.1 | `combat_harvest` only | `base_bomb` only | Phase 23 (both) |
| --- | ---: | ---: | ---: | ---: |
| 1-20 | 160.0 | 158.0 | 166.0 | 160.0 |
| 31-50 | 161.5 | 165.5 | 159.5 | 165.5 |
| 480 games | 321.5 (67.0%) | 323.5 | 325.5 | **325.5 (67.8%)** |

Per map over the 480 games (of 80), Phase 22.1 against Phase 23: TINY 71 / 71, SMALL 38 / 39, MEDIUM 77 / 75, GAUNTLET 79 / 79, TREASURE 43 / **48**, ISLANDS 13.5 / 13.5. Phase 23 counters per 240-game side: 120-157 doorway mines, 103-180 aborts, 0 own-bomb deaths. Combat Ants carried food on 9.1% of looks instead of 7.1%, with about 4% fewer kills.

### Duels, and what was tried

Against Standard on 1v1 TREASURE, Phase 22.1's Combat Ant "idling" is mostly a squad hunting Standard's Workers across the map: 156 kills for 49 losses in 60 games. Kills deny more than a Combat Ant's harvest earns:

- **Plain release, 60 games (seeds 1-30):** Phase 22.1 scored 33/60. Release to `HarvestTask` scored 19 to 20.5. Leash 8 scored 21, leash 12 23.5, leash 16 22.5 and leash 20 22. Ablation: the release alone scored 20.5. The leash squad without the release collapsed to 5. The peel alone changed nothing.
- **Contested-pile harvest, 120 games (seeds 1-60):** Phase 22.1 scored 62. Radius 6 scored 54 and radius 12 scored 58.5. A latch that freed only Combat Ants standing still did not help and was removed. After the APM fix, `combat_harvest=2` scores **60/120** (average 2,657 vs 2,676). The other five maps and Rusher did not move (240-game runs).
- **`base_bomb=2`, 120 games:** 55 against 62. Variants: reach 20 scored 52, reach 20 with guard 10 scored 54, guard 12 scored 56.5. The Bomber's walks (and frequent aborts) cost harvest that a duel colony cannot spare.

### Checks

- MSVC Release with `/WX` (`ANTS_WERROR=ON`): 0 warnings. GCC 13 strict (`-Werror`, including `-Wconversion`, `-Wsign-conversion`, `-Woverlength-strings`): 0 warnings, 112 Commander cases pass.
- `test_ai`: 864 cases, 0 failed (known-fail cases unchanged). New cases P23.1-P23.5 cover the knobs and ranges, 2v2 Combat Ants carrying food (and none at 0 or in a default duel, some in a duel at 2), the leash peel (a Thief 4 tiles out is struck, one 9 tiles out is not), the doorway mine (2v2 yes, `base_bomb=0` no, a guarded hill no, a default duel no, a duel at 2 yes, at most 2, no HP lost) and the abort.
- `--replay-check --repeat 2`: 30 duels against `rusher:hard` (5 maps, seeds 1-3, rotated) and 18 TRUE 2v2 matches (`--teams 0+3`, 6 maps, seeds 1-3). Every check passed.
- `py tools/league.py --smoke` passed 10 of 10 checks. LF-normalized mutant specs touching the changed files (`bot_brawl` 38, `library_guard` 33) apply cleanly.

### Phase 23.1 refinement (Codex Astra and Gemini Carbon review)

Both reviewers returned `REFINE_FIRST` with five fixes, all applied:

1. **Bounded traffic.** `base_site` counted a pile as worked when any enemy anywhere carried food, so every pile was worked. A carrier now counts only within 6 tiles of the pile (`commander_pile_worked`).
2. **`base_abort`.** Runs before `bomber_free`. It turns the Bomber home only for a threat at the Bomber; a threat only at the far site gives a Stop and a harvest in place. A threat now includes enemy Fire Ants and a crowd of three (`commander_base_threat`). Under fog, a shrouded doorway is never a target.
3. **`contest_harvest`.** It asks `MapInfo::approach_now` when the pile has shrunk or any fire wall or bomb is on the map, and never clicks a power-up tile. When it cannot click an idle Combat Ant, it backs off that ant for 40 ticks (`contest_skip`). `economy()` stops reserving the ant, so `HarvestTask` takes it at once. Before, the ant stayed idle and reserved.
4. **Leash.** An enemy on a power-up tile never leashes a Combat Ant or becomes `pursue` prey. On the leash, each fighter joins the attack pack only for prey within its own `combat_leash`.
5. **`tools/league.py`.** `DUEL_CAPS` adds `combat_harvest: 1` and `base_bomb: 1`, and `--smoke` asserts all three caps.

TRUE 2v2 Top vs Bottom (`--teams 0+3`, six maps, seeds 1-20, 240 games against `standard:hard`): **160.0 to 164.0 (66.7% to 68.3%)**. MEDIUM went from 38 to **40**/40, TREASURE from 23 to **26**, SMALL from 20 to 19, and the other maps were unchanged. Base-mine walks home fell from **283 to 134**, with 258 stop-and-harvest redirects. Doorway mines fell from 252 to 105, because crowded and Fire-guarded doors are now skipped. There were 0 own-bomb deaths. 1v1 duels against `standard:hard` and `rusher:hard` (240 each, seeds 1-20) gave identical scores in every game. New tests P23.6 to P23.11 each fail when their fix is reverted.

Checks: `test_ai` 870 cases, 0 failed (118 Commander cases). MSVC Release `/WX` and GCC 13 strict (`-Wconversion`, `-Wsign-conversion`, `-Woverlength-strings`, `-Werror`): 0 warnings. `py tools/league.py --smoke` passed 10 of 10 checks. The LF-normalized mutant specs (`test_mutant_specs` 8/8, `bot_brawl` 38, `library_guard` 33) apply cleanly.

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

## Phase 17 tuning knobs and the Hall-of-Fame league

**TL;DR** CommanderBot's hand-set tuning numbers are now 24 named knobs in `CommanderParams` plus the existing `cheerio_reserve` switch. Their defaults are the Phase 16 numbers, and every Phase 16 report is byte-identical. `bot_arena` can seat a tuned Commander (`commander+K=V`), pin a Commander style (`commander:hard:siege`) or load knobs from a JSON file (`--params`). `tools/league.py` mutates the newest champion, plays mirrored seats, rates everyone with Elo and proposes a new champion only if it passes a strict gate. It never changes the shipped defaults. A person reviews every proposal and ports it.

### Knobs

All knobs are unsigned integers. `commander_knobs()` lists them with their upper bounds, and `bot_arena --print-commander-params` prints the defaults as JSON.

| Group | Knob | Default | What it does |
| --- | --- | ---: | --- |
| Goals | `goal_economy`, `goal_defend`, `goal_raid`, `goal_breach`, `goal_island`, `goal_endgame`, `goal_decisive` | 100, 240, 140, 160, 135, 180, 400 | The score of each colony goal when its condition holds. The highest score wins the plan. |
| Goals | `raid_min_loot` | 50 | The leader's bank that makes Raid a goal. |
| Goals | `challenger_lead_percent` | 125 | A new goal must score this percentage of the current goal to replace it. 125 is the old 5/4 rule. |
| Goals | `defend_ticks`, `contested_ticks` | 240, 240 | How long a threat keeps Defend up and how long contact keeps the squad contested. |
| Goals | `contested_fighters` | 3 | Squad size while contested. |
| Styles | `eco_bonus`, `siege_breach_bonus`, `siege_bomber_pickup` | 55, 45, 3 | The Eco bonus to Economy and the Siege bonus to Breach. Siege also ranks Bomber hats this many tiles nearer. |
| Harvest | `contested_trip_percent` | 300 | Contested food goes first while its trip is within this percentage of the shortest safe trip. |
| 187 packs | `pack_per_target`, `pack_crowd`, `pack_hp_weight`, `pack_regap_ticks`, `chase_timeout_ticks`, `retaliate_ticks` | 2, 3, 30, 8, 160, 0 | The BrawlParams that Commander gives its packs. |
| Micro | `drown_aim_tiles` | 1 | The longest step to a water knockback tile. |
| Micro | `rejoin_reach` | 8 | An idle fighter strikes an enemy this close, otherwise it walks to a mate. |
| Switch | `cheerio_reserve` | 0 | The Phase 16 reserve. Removed in #701 (accepted only at 0). |

The level timing (`cadence`, `minimum_hold`, `noise`, `apm`, `focus_ticks`) stays with `for_level` and is not tunable.

### Arena seats

```sh
bot_arena --seat 0=commander+pack_crowd=4,goal_raid=150:hard --seat 1=commander:hard --rotate
bot_arena --seat 0=commander:hard:siege --seat 1=standard:hard            # styles: auto balanced raider eco powerup siege thief
bot_arena --params tools/league_hof/champion_0.json --seat 0=commander:hard --seat 1=standard:hard
bot_arena --print-commander-params
```

`--params` takes a flat JSON object of knobs or an object with a `params` member, like the champion files. It applies to every Commander seat, and a seat's own `commander+K=V` goes over it. An unknown knob or an out of range value is refused when the options are read. A style becomes part of the kind (`commander+style=siege`), so reports name it. Before this phase the Arena factory dropped the style and every Commander drew its own.

Styles change fewer games than expected. With the same seeds, Siege, Eco, Powerup and Thief differ from each other on only 1 to 4 of 15 Score games. The reason is that Phase 16 turns the style bonuses off during escort openings, which most maps have.

### The league (`tools/league.py`)

- **Hall of Fame.** `tools/league_hof/champion_N.json` holds the frozen champions. `champion_0.json` is the Phase 16 defaults, written from `--print-commander-params`. The newest file is the current champion.
- **Mirrored seats.** Every pairing runs with `--rotate --no-wall-time --threads N`, so both seat orders play the same seed. Score runs use TREASURE, SMALL, MEDIUM, GAUNTLET, TINY, ISLANDS, Bombz Away, HELLRAISER and POPcOrN. 187 runs leave out POPcOrN, HELLRAISER and ISLANDS because no walk joins their hills.
- **Specialist Gauntlet.** The opponents are `standard`, `aggressor`, `rusher`, `saboteur`, `doser`, `turtle`, `predator` and `gang` at Hard, plus four Commander styles at the defaults. Those are Bomber Siege (`siege`), Fire Base-Burner (`thief`), Combat Rush (`raider`) and Eco Greedy (`eco`). Since Phase 18, Bomber Siege and Fire Base-Burner also turn on their own playbook.
- **Successive halving.** Sixteen mutants of the champion each change one to three knobs within the league's search ranges. All of them play the champion on seeds 1-4. The better half plays seeds 5-16. The best four play seeds 17-48 and the Gauntlet on seeds 17-24. Search seeds stay below 1000. `--quick` shrinks every stage for a shorter run.
- **Promotion gate.** It runs on held-out seeds 1000-1029, and the best finalist must pass all four checks:
  1. The Wilson 95% lower bound of its points rate against the champion is above 50%. A draw counts as half a point.
  2. Against every older champion and every specialist, it scores no more than 2 points (percent) worse than the champion does.
  3. Every gate match passes `--replay-check`.
  4. StandardBot self-play gives byte-identical JSON with and without the candidate's `--params`.
- **Output.** `report.md` and `ratings.json` go to `--out` (a temp folder by default). Elo comes from a Bradley-Terry fit with `champion_0` anchored at 1500. A passing candidate becomes `champion_N.json` with `"status": "proposed"`, its gate numbers and its changed knobs. The block below is refreshed, and `--no-docs` skips that.

```sh
py tools/league.py --smoke                    # the whole pipeline on TINY and SMALL; touches neither hof nor docs
py tools/league.py --benchmark                # games per hour on this machine
py tools/league.py --threads 8 --rng-seed 7    # report.md and ratings.json go to a new temp folder
```

### Speed and checks

On the 8-thread Windows desktop, `--benchmark` played 80 full-length Commander vs Standard games in 8.1 s. That is about 21,400 Score games and 107,000 187 games an hour, or 35,700 overall. `--smoke` played 122 games and passed every check in 12 s. A default full run plays about 29,000 games, about 25,600 of them Score games. Most of those are the Gauntlet in the gate, which also replays every match, so expect one and a half to two hours.

- Commander vs Standard Score duels and 187 duels on the shipped maps, Score 2v2, Commander at Medium and Easy, and Standard self-play in Score and 187 all match Phase 16 byte for byte. That covers six JSON reports and 96 games. The same holds with `--params tools/league_hof/champion_0.json` and with every default spelled out as `commander+K=V`, which matched every hash and score.
- Three new `test_ai` cases cover the defaults, setting knobs by name with refusal of bad keys and values, style names, and the 125% lead rule against the old 5/4 integer rule.
- MSVC Release built `bot_arena` and `test_ai` with `/WX` and zero warnings, and the full suite passed (821 cases). GCC 13 built both targets from an LF tree with `-Werror -Wconversion -Wsign-conversion -Wshadow -Wpedantic` and zero warnings. Its Score and 187 duel reports match the MSVC Phase 16 reports byte for byte (66 games).
- GCC found a Phase 16 test that looped over `mine()` of a temporary `BotView`. That reference dangles in C++17. The test now names the view first.
- The eight mutant specs that touch the changed files give the same `--check` result before and after this change. Their anchors that fail had already drifted on this branch, in files this phase did not touch.

### League standings

<!-- league:begin -->
| Champion | Status | Elo | Source |
| --- | --- | ---: | --- |
| champion_0 | shipped | 1500 | Phase 16 defaults |
<!-- league:end -->

## Phase 16 coaching fixes from the TREASURE replay

**TL;DR** Four of David's five fixes ship: hill queue priority, contested food first, a squad that keeps moving, and drowning enemies by knocking them into water. They change how Commander plays without changing its win rate. Score duels stayed at 112/200, Score teams went from 16/40 to 17/40, and 187 is unchanged at 62/200 duels and 8/60 teams. The Cheerio reserve is built and tested but off by default. Every timing tried lost games to Standard. Commander stays Arena-only. StandardBot output is byte-identical.

### Results

All seats Hard, latency 3. Score duels and 187 duels use TINY, SMALL, MEDIUM, GAUNTLET and TREASURE with seeds 1-20 and both arrangements. Team rows use seeds 1-10 and both seat arrangements. 187 runs only on maps with walking routes between hills. POPcOrN, HELLRAISER and ISLANDS are excluded.

| Schedule | Phase 15 | Phase 16 |
| --- | ---: | ---: |
| Score duels, five maps | 112/200 | 112/200 |
| Score duels, TREASURE seeds 1-60 | 77/120 | 76/120 |
| Score 2v2, TREASURE and TINY | 16/40 | 17/40 |
| 187 duels, five maps | 62/200 | 62/200 |
| 187 2v2, TREASURE, TINY and SMALL | 8/60 | 8/60 |

### What changed

- **Hill queue priority** (`GateTask::Params::honor_queue`, Commander only). The engine keeps a queue at the waiting ring. Ants that a click sent there go first, then others in arrival order. The gate now clicks the ant that holds that place. It never moves a queued ant off the ring, and it treats an ant the engine sends in from the ring as the gate user. Before, it clicked the nearest carrier. The engine then sent that ant to the ring behind the queued one, which wasted the click.
- **Contested food first** (`HarvestTask::Params::contested_trip_percent = 300`). With the denial order, a pile that an enemy competes for is worked before every other pile when two conditions hold. It is worth at least as much per unit, and its trip is no more than three times the shortest uncontested trip. Pile caps still send extra ants to the safe piles.
- **No idle fighters.** When fewer than two fighters can join the pack, `pursue()` used to return with nobody ordered. Now a ready fighter attacks the nearest enemy within eight tiles, or else walks to the mate closest to the prey. In a test with three Combat Ants chasing scattered carriers, the fighters were idle in 17 of 2,700 samples.
- **Water knockback in Score play.** A blow throws its victim away from the attacker, one tile for a worker and four for a Combat Ant. A non-Swimmer that lands in unbridged water drowns at any HP. Commander strikes at once from a tile that throws the victim into water. It also takes a single step to such a tile if one is adjacent. It skips any tile where another enemy's blow would throw our ant into water. Score duels recorded 251 drowning strikes and 497 aim steps in 200 games.
- **Cheerio reserve** (`HarvestTask::Params::reserve_value = 30`; the always-on switch `cheerio_reserve` was removed in #701, and `cheerio_situational` now drives it). When enabled, uncontested home piles worth 30 or more per unit wait while any other food is reachable. They are released for a heal bite, when two or fewer ants cannot afford a hatch, and for the final bank. Final bank timing allows 600 ticks plus 60 per unit left. An ant that loops back to a reserve pile after banking gets a single Stop.

### Tried and left out

TREASURE Score duels, seeds 1-60, both arrangements (120 games). No reserve scored 76.

- Strict reserve released only for the final bank: 33/120. Released with 300 or 500 ticks per unit left: 67 and 69. With 400: 72/120, but TREASURE 2v2 fell from 12/20 to 6/20. The reserve also waited while any contested food remained, and in another variant it was released once a rival came within 12 or 20 tiles. Neither variant helped. With the reserve held, Standard averaged about 200 more points and Commander about 300 fewer. The undefended bank feeds the rival, and both seats eat from the same finite food.
- Aiming at water from up to six tiles in Score play: 74/120 with drowning off and 69/120 with it on. Most aims never turned into a strike. One-step aims scored 76.
- Drowning in 187, through the brawl and the duel assemble path: 187 duels on MEDIUM, TREASURE and SMALL fell from 42/120 to 23/120 with long aims and to 26/120 with one-step aims. The extra clicks broke up focus fire. This matches Phase 15's finding on water knockback ranking.
- Without the queue rule, TREASURE Score duels scored 66/120 against 69/120 with it. Contested-first and the idle rejoin each moved the result by one win at most.

### Checks

Standard self-play on the shipped maps with seeds 1-2 produced byte-identical JSON in Score and 187. Four Standard seats on TREASURE and TINY did too. 70 Commander matches repeated deterministically and passed `--replay-check`. Peak load was 100 releases per rolling 1,200 ticks, with zero simultaneous releases, focus collisions or own-bomb deaths. Eight new tests cover queue priority, the engine's own entry, the reserve, contested-first, water strikes and aims, exposed tiles, squad idle time and the reserve switch. On an LF-normalized tree all 13 mutant specs that touch the changed files validate. MSVC Release built `bot_arena` and `test_ai` with zero warnings. The changed lines were audited for `-Wconversion` and `-Wsign-conversion`.

## Phase 15 click economy in 187 and duel pacing

**TL;DR** 187 duels rose from 21/90 to 33/90 on the Phase 14 schedule and from 69/280 to 114/280 on seeds 1-20 (75 to 98 on held-out seeds 21-40). Score duels rose from 361/720 to 383/720 over seeds 1-40. Score teams are unchanged. Commander stays Arena-only. Neither mode reaches the 65% target.

### Results

All seats Hard, latency 3, both arrangements. The schedule rows match the Phase 14 commands. The wider rows drop ISLANDS and HELLRAISER from 187 because no walk joins the hills and every game there is a 0-0 draw.

| Schedule | Phase 14 | Phase 15 |
| --- | ---: | ---: |
| 187 duels, nine maps, seeds 1-5 | 21/90 | 33/90 |
| 187 TREASURE teams, seeds 1-5 | 3/10 | 1/10 |
| Score duels, nine maps, seeds 1-5 | 51/90 | 43/90 |
| Score teams, nine maps, seeds 1-5 | 47/90 | 47/90 |
| 187 duels, seven joined maps, seeds 1-20 | 69/280 | 114/280 |
| 187 duels, seven joined maps, seeds 21-40 | 75/280 | 98/280 |
| 187 teams, TREASURE, MEDIUM and GAUNTLET, seeds 1-20 | 13/120 | 23/120 |
| 187 teams, same maps, seeds 21-40 | 11/120 | 16/120 |
| Score duels, nine maps, seeds 1-20 | 179/360 | 193/360 |
| Score duels, nine maps, seeds 21-40 | 182/360 | 190/360 |

Five-seed rows are noisy. Over seeds 1-40 the baseline's five-seed blocks of Score duels ranged from 41 to 51 wins. Phase 15 won five of the eight blocks, tied one and lost two. The 1-5 block was the baseline's best, so the schedule row falls while the 40-seed total rises. The ten-game 187 team row is equally noisy. On the 120-game team rows Phase 15 gains in both seed ranges.

### Root causes found

- **187 seat order.** In Standard self-play seat 0 won 76 of 100 187 duels on the five joined shipped maps, including 19/20 on GAUNTLET and SMALL. Commander wins about half its games from seat 0 but only 16/100 from seat 1. Part of the deficit is the seat, not the bot.
- **187 clicks per kill.** Each blow needs a fresh click because the engine clears an attack order at the strike. Standard spent 29 attack clicks per kill and Commander 41. Commander peaks at its 100-release cap in a fight. Raising the cap to 200 as a diagnostic only reached 121/280, so the single-click attention model rather than the cap limits it.
- **POPcOrN 187 squad never assembled.** The Combat Ants start in separate walk components. Every rally click was refused as unreachable, so Commander sent zero orders in most games.
- **Wasted 187 clicks.** Commander answered every hit (40-tick retaliation lock) and sent about 19 rally point clicks per game at a closed hill.
- **Score duel pacing.** Duels waited a full release interval and focus window between clicks while team play already ran at controller speed under the same limits.
- **Duel contesting.** `control()` re-orders ants assigned to a conceded pile on every look, including ants already walking to the fallback. In duels `control()` and the contact reflex cost more score than they saved.

### What changed

- 187 packs no longer retaliate (`retaliate_ticks = 0`). BrawlTask keeps the feature for other callers.
- No hill point clicks in 187.
- A 187 duel squad split across walk components fights pack by pack at once instead of trying to assemble.
- Score play runs at controller speed in duels too. The rolling 100-release minute, single pending order and selection rules still apply.
- Duels skip `control()` and the contact reflex. Allied play keeps both.

### Tried and left out

Seeds 1-20 unless noted. 187 values are duel wins out of 280. Score values are out of 360 against 179.

- 187: pack size 1 or 3, crowd 2 or 5, solo threshold 4, HP weight 10 or 60, regap 4 or 16, no follow-up lane, no chase timeout or a 300-tick one, holding position instead of marching, squad-only focus fire (37), team squad openings and click ranking by victim HP, water knockback, victim state or pack size. All stayed within 100-114 of the improved base or fell.
- Score: harvest gap, ants per look, quiet banking, denial order and pile caps changed nothing. Disabling deposit guidance, concession, loss tracking, the pivot or allied features did not help teams. TINY teams stay at about 7/20 with each Commander seat banking 200-400 less than the Standard seat in its place. The cause remains open.
- POPcOrN and HELLRAISER score openings and ISLANDS seat 0 were not addressed.

### Checks

Standard self-play on the shipped maps with seeds 1-2 produced byte-identical JSON before and after, in score and in 187. The 187 duel, score duel and 187 team schedules repeated deterministically and passed `--replay-check` (185 games). Commander peaked at 100 releases per rolling 1,200 ticks with zero simultaneous releases, focus collisions or own-bomb deaths. All 201 mutant specs validate on an LF-normalized tree. No spec touches Commander files. MSVC Release built `bot_arena` and `test_ai` with zero warnings. The changed lines only compare `int32_t` components and booleans.

## Phase 14 combat, attention and hill orders

**Arena only.** The desktop seat selection matches main. This branch takes the hill order interfaces from #636 and leaves StandardBot's policies alone. Both new BrawlParams fields default to zero. The Phase 14 comparison uses #532 rebased onto `5f0489f43` as the baseline. P2 remains on hold.

### Results

All seats played Hard with three ticks of latency. Each nine-map row covers seeds 1-5 and both arrangements. The extended sets overlap those seeds. We count wins by comparing sums of individual scores on each side, with ties excluded from wins.

| Schedule | Before | Phase 14 |
| --- | ---: | ---: |
| 187 duels | 11/90 | 21/90 |
| 187 TREASURE teams | 0/10 | 3/10 |
| Score duels | 54/90 | 51/90 |
| Score teams | 49/90 | 47/90 |
| Score TREASURE, seeds 1-50 | 30/100 | 54/100 |
| Score Bombz Away, seeds 1-10 | 19/20 | 20/20 |
| Worker, Aggressor and Rusher, six shipped maps | 143/180 | 144/180 |

**Open regressions.** Score duels cleared 47 wins but missed the rebased baseline. ISLANDS fell from six wins to four and POPcOrN from three to one. Each exceeds the one-win per-map allowance. Score teams lost two wins overall. The longer TREASURE series improved but remains below the historical 66 wins. Against the individual bench opponents, Worker fell from 51 to 48, Aggressor rose from 57 to 60 and Rusher rose from 35 to 36. The results support continued Arena testing.

### Behavior and checks

- Each look records HP losses before attention can block orders. A nearby enemy at the previous position is a possible attacker, even after knockback. Attribution is an estimate. A loss with no nearby enemy creates no entry.
- Commander uses a 40-tick switch lock and a 160-tick chase timeout. A wounded ant can finish a weak adjacent enemy, retreat or change targets. A lost proposal never starts the switch lock. The controller still accounts for reaction and camera delay. Team play and active brawls can use short bursts within the rolling limit.
- The hill gets spare clicks after urgent work. The queue check uses the live waiting tile and a walk from the hill. The rally check favors defense, contested food, crossing approaches, 187 formations and then harvest traffic. Each hill order goes through the same pending selection as an ant order.
- Across the six Commander versus Standard rows, Hard peaked at 100 releases per rolling 1,200 ticks. No two commands left together. Reflexes accounted for 6,980 of 175,311 releases and at most 27.8% for any seat. Arena counted 5,270 retaliations, 3,541 tunnel breaks and 5,349 hill clicks. These counters record actions and timeouts. They cannot prove every attacker was identified.
- GCC and Clang matched on all 190 hashes for the two duel schedules and the 187 teams. All 100 187 games repeated deterministically and passed command replay. Hard Standard self-play on the shipped maps with seeds 1-2 produced byte-identical JSON before and after, including the interface port, using `--no-wall-time`.

MSVC also matched the 90 GCC 187 duel hashes and all 12 Standard self-play hashes. The occupied-gate fixture in AI57.12 failed on the rebased baseline because rally rules clear idle ants from the entrance. That single scenario now disables automatic clearing and checks the blocker is still at the entrance before testing the original wait threshold.

### Reproduction

Run from the repository root with the Release Arena executable on PATH. For score duels, omit the game mode flag. For teams, swap both pairs of seat specifications for the other arrangement. For the bench, rotate Commander against each of `worker:hard`, `aggressor:hard` and `rusher:hard` on `shipped`.

```sh
maps="TREASURE,SMALL,MEDIUM,ISLANDS,GAUNTLET,TINY,Community-Maps/Bombz Away.lvl,Community-Maps/HELLRAISER.lvl,Community-Maps/POPcOrN.lvl"
bot_arena --no-wall-time --map shipped --seeds 1..2 --seat 0=standard:hard --seat 1=standard:hard --out standard.json
bot_arena --no-wall-time --map "$maps" --seeds 1..5 --rotate --seat 0=commander:hard --seat 1=standard:hard --game-mode 187 --repeat 2 --replay-check --threads 8 --out duels187.json
bot_arena --no-wall-time --map TREASURE --seeds 1..5 --teams 0+2 --seat 0=commander:hard --seat 1=standard:hard --seat 2=commander:hard --seat 3=standard:hard --game-mode 187 --repeat 2 --replay-check --out teams187.json
```

## Phase 9 delivery, bridge traffic and team play

**TL;DR** Commander won 51/90 score duels, 8/20 on the comparable island schedule and 17/50 team games. It remains Arena-only. Team 187 is still a loss in both starting arrangements.

| Hard vs Standard Hard | Phase 8 | Phase 9 |
|---|---:|---:|
| Nine score maps | 50/90 | 51/90 |
| TREASURE | 66/100 | 66/100 |
| Bombz Away | 19/20 | 19/20 |
| HELLRAISER | 6/10 | 6/10 |
| ISLANDS | 7/20 | 8/20 |
| Teams on TREASURE | 1/10 | 2/10 |
| Teams on SMALL | 3/10 | 4/10 |
| Teams on MEDIUM | 9/10 | 10/10 |
| Teams on ISLANDS | 0/10 | 1/10 |
| Teams in 187 on TREASURE | 0/10 | 0/10 |

Use the Phase 8 schedule below. The nine-map duel wins in order were TINY 5, SMALL 6, MEDIUM 5, GAUNTLET 6, TREASURE 7, ISLANDS 4, HELLRAISER 6, POPcOrN 3 and Bombz Away 9. Draws stay in the denominator. The longer rows overlap the first five seeds.

The wider duel check won 96/180 across ten distinct seeds per map, playing both seats. Selecting just one seat per seed and alternating from seat 0 gives 41/90. The inverse schedule gives 55/90. On ISLANDS, seeds 1 through 20 in both seats gave 11/40. The alternating schedules gave 1/20 and 10/20 respectively. The 8/20 comparison uses the Phase 8 schedule and the improvement did not carry through the second ten seeds.

### What changed

* A rank-10 reservation follows each pilot through the flight and hat change. Two launch components can target separate Swimmers. Pilots can act during stun. While a pilot travels, harvesting and deposits continue without another expedition trying to take the same launch. A planted hop and a timed row retain focus.
* Idle ants compare local strength before attacking, ignore protected mound targets and prefer Thieves. A short attack skips the long bomb detour check. Adjacent pickup claims belong to tiles. An assigned land delivery, escort formation or dedicated allied supply run can keep its existing job.
* Allies use approach costs and seat order to split covered food. A contested frontier stays open to help. Allied 187 uses BrawlTask from the opening. Duel squads assemble before handing off follow-up attacks. Refused and expired proposals feed back to the tasks.
* A loaded Thief has a direct bank order when stalled. Empty blockers yield first. On narrow crossings returning loads take priority over new outbound groups. Spare Swimmers can widen the span. Commander uses its own pile limits. A queue on consecutive bridge tiles can leave a carrier idle with no order. After ten seconds a distant walker can retry the entrance. Normal ferry loops and moving loaded walkers keep their orders.

### Trials and remaining gaps

Unrestricted yielding let competing flight plans stall the first bridge. Broad hat diversions cut the duel result to 36/90. Individual contact clicks interrupted the escort and dropped the extended duel to 63/100. Staging workers before the bridge opened, delaying widening, cutting distant opponent bridges and buying extra workers early all failed to improve the relevant comparisons reliably. A blast chain changed direction after launch and killed a pilot on a friendly mine. The launch check now examines the clockwise fallback at each link. No shared task defaults changed.

The final builds passed all 39 Commander cases, including stun cancellation, separate Swimmer claims, protected targets, yielding for cargo and two simultaneous routes. Across 390 benchmark entries and four replay checks, Commander recorded zero simultaneous releases, focus collisions or own-bomb deaths. The entries include overlapping seed ranges. The replay checks verified the final hashes and seat labels.

The team goal of 25/50 remains open. Neither increasing the attack pack size nor prioritizing a single enemy closed the 187 gap under the click budget. Further tests should measure how long separated members wait to rejoin a fight.

## Phase 8 team support, utility hats and bridge hauling

**TL;DR** Commander Hard won 50/90 score duels and 13/50 team games against Standard Hard. The island and team goals remain open. Keep Commander in the Arena.

| Schedule | Phase 7 | Phase 8 |
|---|---:|---:|
| Nine maps, both seats | 49/90 | 50/90 |
| TREASURE | 66/100 | 66/100 |
| SMALL | 6/10 | 6/10 |
| Bombz Away | 19/20 | 19/20 |
| HELLRAISER | 6/10 | 6/10 |
| ISLANDS | 4/20 | 7/20 |
| Teams on TREASURE | 1/10 | 1/10 |
| Teams on SMALL | 1/10 | 3/10 |
| Teams on MEDIUM | 2/10 | 9/10 |
| Teams on ISLANDS | 0/10 | 0/10 |
| Teams in 187 on TREASURE | 0/10 | 0/10 |

Full matches used three ticks of latency. Ten games means seeds 1 through 5 in both arrangements. Longer duel rows extend the same seeds and overlap the nine-map row. For teams use `--teams 0+2` and four Hard seats alternating Commander and Standard. Repeat with the bot kinds swapped, keeping the teams fixed. Count the shared score once per side. In 187 the surviving side wins. The Phase 7 team comparison reruns the prior revision on this schedule.

* **Support.** A threatened ally or a raid can draw one group within ten tiles. Empty ants help while carriers and patients stay on their routes. A nearby Fire Ant can wall the raid approach. When the Thief enters the mound, responders cover the exits. Tests 24, 25 and 27 cover these decisions.
* **Utility.** A passing worker can take an adjacent hat. Idle workers look farther afield after a minute with no specialists. Promoted ants remain eligible for food. Test 26 checks a deposit for each of four classes. All ten SMALL duels recorded pickups. A wider opening search cost two wins in ten.
* **Hauling.** The first bridge already carried workers. Staging every return through GateTask interrupted repeat trips and won only once in 20. Keep working loops intact, open a short extra link to food, prioritize valuable bites for free Swimmers and repair a broken span when cargo stalls. GateTask helps stalled walkers near the queue in the last third. Test 23 now requires orders across the span for both workers.
* **Remaining gaps.** Contested flower drops improved MEDIUM. Whole-squad attacks and a defensive rally failed to win team 187. Unconditional bridge repairs diverted Swimmers from food. The next comparison needs eight island wins in 20 and 25 team wins in 50.

## Phase 7 bridge opening and escorts

**TL;DR** Hard won 49/90 against Standard Hard, up from 38/90 in Phase 6 and 47/90 in Phase 5. The median deposit gap held at 56 ticks. The bridge opened reliably in the traced starts, but the colony still lost too many long hauling races. Keep the experiment in the Arena.

* **Breakout.** Search occupied starting components for one safe flight to a Swimmer, including a straight token row. Rank routes by walking distance, launch direction and the water tiles needed to link back to the hill. A stepping stone can shorten the crossing. Keep one pilot through takeoff, conversion and bridge construction. Cancel on a lost pilot, blocked target or timeout. Send the next worker over the link and let the ferry repeat trips without staging clicks. Check the walking route before sending ordinary workers. In seed 1 the two seats took the hat by ticks 497 and 482, then finished the four-tile link by 945 and 1,014. The launch started on an occupied satellite because the hill had no direct shot.
* **Pressure.** Recruit a pair when Combat hats are accessible. Reserve attackers while the enemy contests frontier food, carries loot or closes on the pair. Reassemble when a member heals or banks cargo. Fire covers the raid lane. Let unneeded fighters harvest. Permanent reservations, independent pursuit, forcing first contact with a distant carrier and changing the order of gate and combat clicks did not give a consistent advantage.
* **Healing.** Look for a bite beside the safe return path that brings the ant closer to home. A nearby enemy cancels the stop. Commander tests 22 and 23 cover chased and safe healing, conversion, bridge use by workers and banking.
* **Replay review.** Arena exports name each bot by kind. The comparison header labels Commander as `[NEW] CommanderBot` and Standard as `[OLD] StandardBot` in either seat. Re-run a winning seed in its original seat with `--replay-check --save-replays DIR` and compare the simulation hash with the rotated run.
* **Matched score games.** Seeds 1 through 5 in both seats gave TINY 5, SMALL 6, MEDIUM 5, GAUNTLET 6, TREASURE 7, ISLANDS 3, HELLRAISER 6, POPcOrN 2 and Bombz Away 9 wins out of ten each. When all food trips are long, a scout can now take a Thief once there is loot to raid. Reserving the scout until endgame cost two GAUNTLET wins.
* **Extended checks.** With both seats over seeds 1 through 50, TREASURE recovered from 4 to 66 wins out of 100. Kills rose from 1.07 to 3.97 per game. With seeds 1 through 10, Bombz Away held 19/20. The two-ferry limit after bridge completion lifted ISLANDS from 3 to 4 wins out of 20. Idle empty Bomber samples fell from 65.09% in Phase 6 to 17.17%. Refusals fell from 17.20 to 4.10 per game, still above Phase 5's 2.65. The 55/90, 70/100 and 7/20 goals remain open.
* **Trials.** Changing pilot priority, suppressing pocket collection and delaying field work did not improve the minefield results. Extra Bomber launches, forced Thief conversions, shorter links, different flower staging limits and ferry staffing were tested. The remaining island deficit is mainly food income. On the measured 20 games Standard took more flower drops and spent less time idle.

## Phase 6 doorway, routing and combat

**TL;DR** Hard matched Standard's median deposit gap in the queue test. It won fewer duels. Keep Commander in the Arena. Reliable minefield scoring and island returns remain open.

* **Banking.** Hard runs GateTask through the same single-click dispatcher as every other task. Admit the entrance first and let the task reconsider the remaining proposals. Forecast focus and reaction time for closely spaced trips. Applying that forecast everywhere cut nine-map wins to 27/90. In the eight-worker GateScene with one pile, seed 5, fixed Hard timing and 14,400 ticks, the median gap after the first 1,200 ticks fell from 109 to 56 ticks. Standard measured 56. The 47-tick setting is a target.
* **Food and defense.** Trace enemy approaches to the hill and inspect all eight entry neighbors. Economy can use unthreatened specialists. A blocked Thief looks for a useful token or food. Refresh gates when obstacles change, release the breach crew when a live pile opens and let idle ants retry after two reaction delays. Pocket workers can take local tokens. If breach and banking offer no click, try pickup and harvest.
* **Crossings.** Use staffing and active ferry assignments to schedule flights. Keep a loaded pilot's return route when no Swimmer serves that island. Request three Swimmers while food remains across water. Run bridge conflict and stripping tasks. Trials varied ferry staffing, pilot priority, mine returns and field work. Discarded independent launches and field variants that caused own-bomb deaths.
* **Combat.** Exclude healing and carrying ants individually. Pick targets by pack distance and HP, vary retreat thresholds from two to four HP and finish adjacent weakened targets. Step away from hazards after a kill. Hunt locally vulnerable enemies without the opening wait in 187.
* **Matched Hard duels.** Seeds 1-5, both seats, latency 3. Score wins fell from 47/90 to 38/90. SMALL rose from 2/10 to 6/10. Across the same nine maps in 187, wins fell from 14/90 to 9/90. On the extended sets TREASURE fell from 69/100 to 4/100 and ISLANDS from 5/20 to 1/20. Empty Bomber idle samples rose from 42.66% to 65.09% on ISLANDS. POPcOrN scored in 9/20 games, up from 7/20, but mean points fell from 365 to 30. Check pilot survival and return routes before rollout.
* **Safety.** Across 310 score games, 90 in 187 and six team games, Commander recorded zero simultaneous releases, focus collisions or accidental own-bomb deaths. Six repeated replay hashes matched between compilers.

## Phase 5 food control and score defense

**TL;DR** In matched Hard duels, Commander won 47/90 on nine maps, up from 43/90. The six shipped maps went from 24/60 to 27/60. The opening on POPcOrN still needs work.

* **Food.** At each planning look, compare Chebyshev distances from the pile to home and to the closest opposing hill. Group duplicate footprints by bite index. Score the 0.65–1.25 frontier by value per walking cost and escort the deployed harvesters on the enemy side. The existing denial order still handles trip efficiency. A funded first wave prioritizes the frontier. Below 0.55, keep a reserve unless a short trip, an existing crew or a need for early income justifies using it. Above 1.45, allow one opportunist for an undefended valuable bite or a low-risk late trip. Two allied harvesters leave the flank to the ally when another route is available.
* **Contact.** Weight Combat HP twice. A decisive local disadvantage or two nearby losses in 27 seconds closes a contested pile for 27 seconds. Redirect empty workers and fight over drops and neutral bites with a single selection. Fall back when overmatched. The controller accepts only pickup orders on a power-up tile.
* **Endgame.** At three units or 10% of initial stock, compare the team score boxes. Ahead, trace a live route to an opposing hill, cut a completed bridge nearest home and guard the shore and queue. Only Swimmers can demolish bridges. An available Thief can take a Swimmer token if needed. Behind, bridge toward the highest scoring enemy and send a Thief to its mound. Ties keep ordinary goal selection. The separate 187 path stays intact.
* **Openings.** A lost pilot on a fire-blocked minefield can leave the gate task waiting 90 seconds before the colony can afford a hatch. Below 200 points, retry after 25 seconds without progress and give the remaining crew more attempts. Earlier healing, sending spare pilots independently, taking food before Fire and immediate retreat all fared worse. One rejected launch variant incurred an own-bomb death. Longer intervals between large land deposits leave room for escort orders. Swimmers now retry stalled cargo sooner and may open longer links after five minutes.

### Matched score games

Both rotations, latency 3, full games, StandardBot Hard as opponent. Draws count in the denominator. The extended sets include seeds 1–5.

| Map | Seeds | Phase 4 wins | Phase 5 wins |
|---|---:|---:|---:|
| TINY and TREASURE | 1–50 | 117/200 | 120/200 |
| ISLANDS | 1–10 | 3/20 | 5/20 |
| POPcOrN | 1–10 | 5/20 | 6/20 |
| Bombz Away | 1–10 | 20/20 | 20/20 |
| HELLRAISER | 1–10 | 9/20 | 9/20 |
| SMALL | 1–5 | 2/10 | 2/10 |
| GAUNTLET | 1–5 | 4/10 | 4/10 |
| MEDIUM | 1–5 | 4/10 | 4/10 |

POPcOrN scored in 7/20, up from 6/20. Thirteen scoreless games remain. The final 376-game set had no Commander own-bomb deaths, focus collisions or simultaneous releases. TINY, Bombz Away, SMALL, MEDIUM and GAUNTLET held their win counts but lost mean score. Commander tests 12–16 cover a live flower, losses and expiry, bridge removal, leader selection, allied saturation, fortification and a raid across newly bridged water.

## Phase 4 harvest routes and recovery

On foot, Bombers search from the worker and back from the hill. They compare pile approaches by mine crossings first, then by walking cost relative to bite value. A clean trip wins over a mined shortcut. One pilot handles the next obstruction from a cardinal neighbour. The next look replans after the defuse. The engine walk check limits detours to safe waypoints. Trying to choose a shared corridor from the hill first stalled workers on the approach.

A score-mode ant at two HP or less may deliberately trigger an adjacent lethal enemy or neutral mine. The check excludes cargo, fog, alliances, pending moves, a busy hatch, insufficient time, missing eggs and balances below the hatch price. It searches for home, food and useful pickups and allows for class-specific escapes. The hatch follows the death. Arena counts a tactical reset only on a matching lethal blast after a sent order. Commander tests 10 and 11 exercise the route, hatch, telemetry and negative cases including 187.

### What the matches showed

- Bombz Away went from 2 wins to 20 in 20 mirrored Hard games. The idle metric alone misses the cost of clearing irrelevant mines.
- ISLANDS had loaded ants waiting for transport. On seeds 1?5, carrier stalls dropped from 31 to 7, bridge orders rose from 86 to 137 and average banked points rose from 1,981 to 2,130. Timed token pickups lock focus on one pilot. The expedition gets a spare and more Swimmer recruitment before independent flights resume. Immediate flights stranded carriers, while waiting indefinitely left spare Bombers unused. Empty Bomber idle rose from 12.99% to 41.99%. The second five seeds still had no wins.
- POPcOrN scored in 6 of 20 games, up from 3. Discarding stale unsafe launch plans and taking spare pickups helped. Changing launch timing, pickup priority and early attacks did not reliably protect the opening pilot. No benchmark game triggered a funded reset. Zero-score traps still need a viable opening before the hatch rule can help.
- TINY and TREASURE together kept 60/100 wins on seeds 1?25 and 57/100 on 26?50. By map that is 51/100 and 66/100 respectively. HELLRAISER held 5 of 10 on seeds 1?5. No Commander own-bomb deaths, simultaneous violations or focus collisions in 310 score games and 60 games of 187.

## Phase 3 — vaults and relays

The commander classifies the opening using hill access, pile approaches, gates and flight components. It preserves takeoff geometry while a planted bomb occupies its site. On mixed maps it can switch from walking to a round trip after local piles run out. A minefield can require a gate breach before the first pickup.

Squads reserve expedition, gate, bridge and ferry work. Bomber micro stages a plant and a separate hop, selects a return flight with cargo, or sets up a carrier relay. At the last click, `issue()` admits a deliberate hop only for an eligible stationary ant beside the bomb. It recomputes the chain, requires HP above the total cost and checks landings again. Ordinary avoidance, the pending order limit and focus timing still apply outside this exception. Commander tests cover both wall and water returns, carrier launch, lethal damage and a flooded landing.

### What the trials changed

* Timed token clicks missed the focus window. Reserve pickups against harvest reassignment and let a scout reach an adjacent Thief. On long walks, unrestricted recruiting won 6/10 on GAUNTLET against Standard and 0/10 against Rusher. Waiting for enemy specialists won 0/10 and 4/10. Proximity triggers were inconsistent. A six-second opening followed by recruitment in response to visible specialists won 4/10 and 6/10.
* One or three early Swimmers, spare expedition crews, sending free workers over new bridges and sweeping deposit delays from 25 to 110 ticks did not solve island congestion. Start with two Swimmers and divert bridge effort to loaded ants after tick 8,000. Immediate returns can waste HP. Waiting for a link can strand cargo, so allow a late self-return. An earlier 10.5% idle trial left carriers waiting. Empty-handed idle alone cannot measure delivery.
* Remote launches on a minefield could exhaust bombs and isolate the crew. Gate routing and flower recruitment help, but POPcOrN still has scoreless openings. Keep timed chain tricks disabled.

Hard score duels against Standard, seeds 1–5 in both seats, improved from 15 to 22 wins in 60 official games. SMALL gained two wins, GAUNTLET four and ISLANDS one. The two TINY/TREASURE blocks retained 60 and 57 wins per 100 games. HELLRAISER finished 5 wins, 2 draws and 3 losses. POPcOrN finished 2 wins, 3 draws and 5 losses. ISLANDS Bomber idle fell from 83.74% to 12.99%, while average score fell from 1,963 to 1,841 against Standard's 2,852. Prioritize carrier wait time and POPcOrN startup reliability before considering promotion.

## Run the comparison

Build `bot_arena` and `test_ai` with CMake. From a Release build, run the following with the executables on the path.

```sh
bot_arena --map TINY,TREASURE --seeds 1..25 --rotate --seat 0=commander:hard --seat 1=standard:hard --threads 5 --no-wall-time --out duel.json
bot_arena --map TINY,TREASURE --seeds 1..5 --rotate --seat 0=commander:hard --seat 1=standard:hard --game-mode 187 --repeat 2 --replay-check --out brawl.json
ANTS_TEST_FILTER=Commander test_ai
```

For the bench comparison use the first command with maps `TINY,TREASURE,ISLANDS` and seeds 1..5 and each of `worker:hard`, `aggressor:hard` and `rusher:hard` in seat 1. Repeat with `standard:hard` in seat 0 for the controls. Count a win only when the final score is strictly higher. Include ties in the denominator. The issue sets a 52% win target against StandardBot and a maximum two percentage point drop against each bench opponent.

## Decisions and ownership

* The controller supplies BotView, the seat's MapInfo and the existing FogMemory path when fog applies. The commander scores Economy, Defend, Raid, Breach, Island and Endgame. The first decision establishes the baseline. A challenger needs a 25% lead after the minimum term. Threats near the thief hole keep defense active for another 240 ticks.
* Each plan reserves current members before filling vacancies. The remaining ants harvest. The assault squad rallies within three tiles of its leader, marches toward one victim, checks cohesion again and attacks as a group. It withdraws when the target disappears with no replacement or the force falls below two. A sole survivor in 187 can duel. Healing retains squad membership.
* The Thief targets an open hill, Fire handles walls, the Swimmer extends a channel crossing, and the Bomber approaches a cardinal neighbor, plants or defuses, then returns. Without a viable assignment the economy uses HarvestTask for all classes. The first smoke games exposed missed raids while specialists walked harvest routes. Empty-handed specialists can now leave a route when assigned, and the colony protects the approach with mines and fire.
* Every proposal goes through `issue()`. ReachGuard rejects an unreachable destination before spending attention. This lets the economy propose an accessible pile during the same look. A click that needs a bomb waypoint or split is rejected so its owner can reconsider. Rejected harvest proposals clear pending records without marking a pile bad. BotTrace records suppression reasons. Acceptance means the click entered the controller. Death, expiry and simulation refusal are still possible. The next click waits for the controller callback, including camera delays, then observes both cooldowns.

| Level | Look interval | Base reaction | Strategy interval | Minimum term | Score noise | APM ceiling | Focus change |
|---|---:|---:|---:|---:|---:|---:|---:|
| Easy | 100 | 60 | 100 | 400 | 0–18 | 12 | 120 |
| Medium | 20 | 24 | 40 | 200 | 0–9 | 40 | 44 |
| Hard | 4 | 8 | 20 | 120 | 0–3 | 100 | 16 |

Times are simulation ticks at 20 Hz. The controller adds reaction jitter and camera time. The APM ceiling bounds releases. Changing the selected ants incurs the focus cooldown even on the same screen.

## Read the counters

Commander seat JSON includes raw counts. For pooled rates divide total `owner_flips` or `goal_switches` by total match ticks divided by 1,200. The ownership metric counts changes of role across all ants, excluding first assignment. `solo_engagements` counts single-ant engagements at release, including last survivors. Follow-up attacks by the same ant on the same victim within 200 ticks count once. A group attack ends the streak. `simultaneous_violations` counts extra releases on a tick. One group click has one destination and counts once.

`bomber_idle_percent` is 100 times idle empty-handed Bomber observations without a pending path divided by all Bomber observations at controller looks. Pool the raw `bomber_idle` and `bomber_samples` counts across matches. The percentage is absent when no Bomber was observed. This includes reaction time, waiting for attention and periods without work. The fallback test requires a real deposit when a reachable pile exists.

## Phase 2 results

**TL;DR** In the original 100 score games, Commander won 60 against Standard Hard, up from 6. A second run on seeds 26 through 50 gave 57 wins. The Arena gate is still closed. Worker and Rusher exceed the two-point regression limit on the expanded six-map schedule. The 187 and island results remain weak.

| Hard opponent or mode | Standard control | Phase 1 | Phase 2 |
|---|---:|---:|---:|
| Standard on TINY | 24/50 | 5/50 | 26/50 |
| Standard on TREASURE | 16/50 | 1/50 | 34/50 |
| Standard on ISLANDS | 10/10 | 0/10 | 0/10 |
| Standard in 187 on TINY and TREASURE | 15/20 | 0/20 | 4/20 |
| Worker on all three | 25/30 | 10/30 | 25/30 |
| Aggressor on all three | 26/30 | 12/30 | 28/30 |
| Rusher on all three | 22/30 | 10/30 | 15/30 |

For equal map weights, add SMALL, MEDIUM and GAUNTLET and use seeds 1 through 5 on all six maps. Commander won 15/60 score games (Phase 1 won 6/60) and 8/60 in 187 (Phase 1 won none). SMALL and GAUNTLET had no Phase 2 score wins. Enabling generic pickups during island expeditions failed to improve the three additional maps' combined win count. Against Worker, Aggressor and Rusher the six-map wins were 38, 57 and 26 of 60, respectively, against Standard controls of 50, 55 and 42.

Standard is the opposing seat in Phase 2 duels, or a separate control playing the same bench bot. Each ISLANDS and bench row uses seeds 1 through 5, both rotations. All ten ISLANDS 187 games drew in each phase. Repeats check determinism and count once. Add `--save-replays DIR` for native `.antsrep` files.

### What changed and what failed

* **Economy.** TINY had almost no idle time but low income. Denial weighting, fire-aware routing and one entrance click for the best nearby carrier raised average score from 1,520 to 1,729. A tile of travel costs ten cargo points in the ranking. Group deposits, queue staging, early mass hatching, distant pile restrictions and alternate pile limits were less reliable. Buying two early workers spent 400 points without recovering the cost. Replacement hatches now need fewer than three survivors and a positive payback check. The TINY seat split is still severe, with 1/25 wins from seat 0 and 25/25 from seat 1.
* **Pressure.** A remote mine, static blockade and repeated fire attacks on the opposing gate lost workers or tied up attention. Instead, Fire covers the thief approaches before raids start. A squad of two or three Combat Ants can fight while workers stay on food. Once assembled, ready attackers favor wounded targets and carriers after knockback. TREASURE losses to raids fell from 429 to 82 points per game. Kills rose from 2.06 to 4.98.
* **187.** Full regrouping after every hit, splitting into independent fights and a tight chase radius lost damage opportunities. Wait for contact against multiple enemies for up to a minute, then allow one follow-up at a time, including single ready members in a melee. The first attack still requires assembly. A missing hit point is worth two tiles. The wider seeds 1 through 25 produced only 9 wins in 100. The same reaction, focus and APM gates apply throughout.
* **Islands.** The flight crew may enter its own adjacent bomb with more than two hit points. A token-row expedition, flower recruitment, bridge links and ferry trips use the same ledger and issue gate as harvesting. Timed click chains stay off. The first ferry trial averaged 1,310 points. With flower recruitment and spare crew release, average score reached 1,963 from zero in Phase 1. Bomber idle remained 83.74% against Standard on ISLANDS. Getting stranded specialists back to useful work is still open.

### Comparing seats

The Arena records `focus_collisions` on applied group orders. A change of selected ants on the same tick adds one. A single group order never counts. The original Commander release counter also catches repeated orders to the same group. Both stayed at zero for Commander. Standard registered 3,555 selection changes on the same tick over the primary 100 Phase 2 games.

For a common four-tick sample use `idle_bomber_looks / bomber_looks` and omit the rate for zero observations. `own_bomb_deaths` counts distinct zero-HP ants observed in an own-team bomb blast, excluding later drowning. `role_changes` counts changes between assigned ledger tasks for Standard, ignoring free intervals, and changes of effective role for Commander, including flight, recruitment, links and ferry duty. The two ownership models differ. Use counts per simulated minute as a churn indicator.

In score mode estimate food points with `banked - idle.steal_points`. The score ledger corrects for hatches and can net simultaneous gains and losses. Use the final score to decide wins. In 187 use kills and losses only for combat comparisons.
