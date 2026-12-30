# CommanderBot in the Arena and Live Play

Issue #779 routes all live gameplay difficulties (`Easy`, `Medium`, and `Hard` via `make_bot()` in `src/ants_ai/bot.cpp`) to `CommanderBot`, keeping `StandardBot` strictly for internal `bot_arena` / `bot_watch` benchmarking and legacy `StandardBot`-specific unit tests.

## Phase 26.3 All-Difficulty Live Routing, Replay Dissection Fixes & 187 Human Fairness (Closes #779)

**TL;DR** Ships `CommanderBot` as the live opponent across `Easy`, `Medium`, and `Hard` (with Fog of War scouting via `ExploreTask` and alliance invitation handling via `team_up_answer`), fixes every root cause from the 1v2 staging replay and 1v1 human-rush playtests, enforces human-fair `Kills187` squad selection pacing, and splits Phases 18–22 into [CommanderBot Phases 18 to 22](COMMANDER_BOT_PHASES_18_22.md). All seven Phase 26 knobs at `0` remain bit-for-bit Phase 25 parity, and `StandardBot` remains untouched for Arena/Watch comparisons.

- **All-Difficulty Live Routing, FoW & Alliances (`bot.cpp`, `arena.cpp`, `commander_bot.cpp`, `commander_steps.cpp`, `commander_economy.cpp`, `commander_dispatch.cpp`, `tools/bot_arena.cpp`, `tools/bot_watch.cpp`):** Routes live `make_bot()` (`"standard"` at `Easy`, `Medium`, `Hard`) to `CommanderBot` while `bot_arena` and `bot_watch` continue instantiating `StandardBot` explicitly for `"standard"`. Adds Fog of War `ExploreTask` scouting (strictly gated on `v.fog_of_war()` — zero effect in open-vision matches) and `team_up_answer()` alliance accept/deny handling.
- **1v2 Staging & 1v1 Human-Rush Replay Dissection Fixes (`commander_survival.cpp`, `commander_torch.cpp`, `commander_squad.cpp`, `commander_bot.cpp`, `commander_routes.cpp`, `commander_roles.cpp`, `commander_support.cpp`, `commander_bomber.cpp`, `commander_combat_food.cpp`, `commander_thief_guard.cpp`, `commander_ring.cpp`, `commander_economy.cpp`, `commander_reflex.cpp`):**
  - **Late-game fire-cage hatch guard & trapped `CantGo` park:** Delegates fire-caged hatching through `strategic_hatch()` (`lead_safe || thief_raiding`, `3,600`-tick floor when 0 Fire Ants and no reachable Fire hat unless a Thief threatens), blocks unreachable moves/attacks across `fire_caged` rings (`"fire_cage"`), parks trapped `CantGo` non-Fire ants, and keeps `SetRallyPoint` inside the fire ring.
  - **Permanent fire-wall relight fix & 2v2 opportunistic lock:** Skips permanent (`timer == 0`) or outlasting walls in `relight_due()`, returns `true` on open occupied ring tiles, and enables 2v2 opportunistic mid-game enemy-hill fire locks after a confirmed enemy Fire Ant kill when holding `>= 2` team Fire Ants or a shut own east ring.
  - **All-in rush peel, Knockback continuation & anti-feeding:** Fixes `step_rush_peel()` to counter-focus-fire the lowest-HP invader on all-in multi-ant home rushes (`>= 55%` local power, `all_in_rush` fast re-order + `home_invasion_until`), keeps `SquadPhase::Engage` alive across victim `Knockback` flights instead of withdrawing, expands lone-defender `Defend` to `<= 10` tiles, adds vulnerable (`<= 6` HP) knockback-onto-enemy-bomb step-off, blocks `attack_ally` stacked-tile clicks (`0` filtered orders in 2v2), adds `hat_camped()` anti-camp/shoreline hat trap checks, lets repairing Fire Ants self-defend at `d <= 1`, mobilizes open-map specialists/carriers in `guard_hill()` when 0 fighters/workers are available, and adds 1-theft 0-ally-Fire `ally_ring` coverage.
- **Human-Fair `Kills187` Selection Pacing (`commander_steps.cpp`, `commander_bot.cpp`, `commander_dispatch.cpp`):** Stops wiping `next_focus` every tick once `battle_started` trips in `Kills187`, groups default brawls into cohesive 3–4 ant squads (`per_target = 3, crowd = 4`), preserves parent squad selection across same-squad mid-swing follow-ups, and enforces `focus_ticks / 2` (`400 ms` Hard / `1.1 s` Medium / `3.0 s` Easy) on every disjoint group switch.

### Phase 26.3 Benchmarks (`bot_arena`, Hard unless noted, mirrored seats, `0` filtered / `0` rejected)

| Matchup | Phase 26.2 | Phase 26.3 | Avg Score (Delta) |
| --- | ---: | ---: | ---: |
| `ISLANDS 1v1` vs P25 (40g, seeds 1–20) | 67.5% (+235) | **28W-0D-12L (70.0%)** | 2551.8 vs 2268.2 (**+283.6**) |
| `ISLANDS 1v1` vs `standard:hard` (40g) | 62.5% (+103) | **25W-0D-15L (62.5%)** | 2587.8 vs 2483.0 (**+104.8**) |
| `ISLANDS 2v2` vs P25 (24g, `--teams 0+3`) | 75.0% (+499) | **18W-0D-6L (75.0%)** | 3058.3 vs 2495.4 (**+562.9**) |
| `TREASURE 1v1` vs P25 (32g) | 62.5% (+185) | **20W-0D-12L (62.5%)** | 2535.2 vs 2425.2 (**+110.0**) |
| `TREASURE 2v2` vs P25 (24g, `--teams 0+3`) | 66.7% (+230) | **12W-0D-12L (50.0%)** | 4274.6 vs 4143.1 (**+131.5**) |
| `TREASURE 2v2` vs `standard:hard` (24g) | 62.5% (+442) | **17W-0D-7L (70.8%)** | 4434.4 vs 3837.5 (**+596.9**) |
| `SMALL 1v1` vs P25 (24g) | 54.2% | **16W-0D-8L (66.7%)** | 1556.0 vs 1495.0 (**+61.0**) |
| `TINY 1v1` vs P25 (24g) | 50.0% | **12W-0D-12L (50.0%)** | 1470.8 vs 1472.1 (-1.3) |
| `187` 4-map 1v1 vs P25 (80g, human-fair pacing) | 51.0% | **38W-2D-40L (48.8%)** | 7.5 vs 7.5 (**0.0**) |
| `cager:hard` [TREASURE] (16g) | 75.0% (+727) | **14W-0D-2L (87.5%)** | 1572.8 vs 456.2 (**+1116.6**) |
| `bombscreen:hard` [TREASURE] (16g) | 75.0% (+427) | **15W-0D-1L (93.8%)** | 1804.4 vs 938.4 (**+866.0**) |
| `rusher6:hard` [TREASURE] (16g) | 100.0% | **15W-0D-1L (93.8%)** | 1785.3 vs 166.9 (**+1618.4**) |
| `shover:hard` [TREASURE] (16g) | 87.5% | **13W-0D-3L (81.2%)** | 2152.5 vs 1429.7 (**+722.8**) |
| `rusher` / `aggressor` / `saboteur` / `gang` (64g) | 62-2 (96.9%) | **62W-0D-2L (96.9%)** | 16-0 / 16-0 / 16-0 / 14-2 |
| Difficulty Ladder: `Med vs Easy` / `Hard vs Med` (24g each) | — | **79.2% / 91.7%** | +273.7 / +592.5 |

Verification: strict GCC 15 (`0` warnings), strict Emscripten `em++` across 25 `ants_ai` translation units (`0` warnings), `test_ai` **911/911** (`939,784` assertions, `P26.1`–`P26.24`), `test_fog_bots` **9/9** (`4,458` assertions), `test_ai_islands` **3/3** (`109` assertions), `bot_arena --selftest` **193/193**, `test_server` **365/365** (`394,674` assertions), `test_replay` **54/54** (`14,923` assertions), `league.py --smoke` **11/11**, `check_hygiene.py` / `check_portable_paths.py` / `library_guard.py` / `test_hygiene.py` + `test_mutant_specs.py` (**78/78**), and LF `mutate.py --check` across all **11** touching mutant specs (**291/291** applied, `0` inapplicable).

## Phase 26.2 ISLANDS, 2v2 Deadlock/Tactics & Human-Exploit Bench Bots (Refs #724)

**TL;DR** Closes the two Phase 26 gaps (`TREASURE 2v2` and `ISLANDS 1v1`) and adds four scripted human-exploit Arena bench opponents (`cager`, `rusher6`, `shover`, `bombscreen`) using the existing Phase 26 knobs (all-0 remains bit-for-bit Phase 25 parity; `StandardBot` is byte-identical).

- **Four Human-Exploit Bench Opponents (`tools/bench_{cager,rusher6,shover,bombscreen}.hpp`, `bench_aggressor.hpp`, `bot_arena.cpp`):** Arena-only scripted adversaries reproducing fire-caging (`cager`), 6-Worker all-in rushing (`rusher6`), 4-tile water-shove drowning (`shover`), and staggered front-yard bomb screens (`bombscreen`).
- **2v2 Doorstep `heal_route()` Deadlock & Rush/Leash Calibration (`commander_routes.cpp`, `commander_team.cpp`, `commander_survival.cpp`, `commander_reflex.cpp`, `commander_squad.cpp`, `commander_steps.cpp`):** Short-circuits `heal_route()` within 4 tiles of `home.entrance` when zero foreign bombs lie within 4 tiles (eliminating a 10,300-tick circular deadlock with `GateTask::door_yield` when distant bombs existed) and tightens 2v2 rush/peel/leash/retreat thresholds so normal 2v2 traffic never stalls `squad_free()` or over-triggers 40-tick retreats, while keeping 1v1 anti-rush behavior intact.
- **ISLANDS Crew-First Swimmer Economy, Bridge-Aware Guard & Sealed Stability (`commander_strategy.cpp`, `commander_dispatch.cpp`, `commander_steps_open.cpp`, `commander_steps_bridged.cpp`, `commander_vault.cpp`, `commander_steps.cpp`, `commander_bot.cpp`, `commander_reflex.cpp`):** Latches `island_token_map` at tick 0 on water-sealed multi-token-row maps so temporary bridges never drop into open-ground harvest; runs `crew -> strip -> miners -> recruits -> link -> raiders -> (endraid) tokens -> deposit -> live-cell haul -> ferry`; replaces eaten-anchor `haul()` clicks with live food-cell true points-per-Swimmer-trip scoring + stranded carrier rescue; skips `step_finish`/`step_lockout_hold`/`step_free_thieves` on sealed token-row islands; fixes `step_cargo_guard` to intercept Thieves crossing completed bridges (`has_completed_bridge()`); and prevents `step_heal` click-starvation on unreachable non-Swimmers.

### Phase 26.2 Benchmarks (`bot_arena`, Hard, mirrored)

| Matchup | Phase 25 / 26.1 | Phase 26.2 | Avg Score (Delta) |
| --- | ---: | ---: | ---: |
| `ISLANDS 1v1` vs P25 (40g, seeds 1–20) | 41.7% (-200) | **27W-0D-13L (67.5%)** | 2522.2 vs 2287.2 (**+235.0**) |
| `ISLANDS 1v1` vs `standard:hard` (40g) | 31.2% (-229) | **25W-0D-15L (62.5%)** | 2590.8 vs 2488.0 (**+102.8**) |
| `ISLANDS 2v2` vs P25 (24g) | — | **18W-0D-6L (75.0%)** | 3020.0 vs 2521.2 (**+498.8**) |
| `TREASURE 2v2` vs P25 (24g) | 40.0% (-275) | **16W-0D-8L (66.7%)** | 4333.3 vs 4103.5 (**+229.8**) |
| `TREASURE 2v2` vs `standard:hard` (16g) | 62.5% | **10W-0D-6L (62.5%)** | 4426.9 vs 3985.0 (**+441.9**) |
| `TREASURE 1v1` vs P25 (24g) | 66.7% (+157) | **15W-0D-9L (62.5%)** | 2477.3 vs 2292.7 (**+184.6**) |
| `cager:hard` [TREASURE] (16g) | P25 25.0% (-818) | **12W-0D-4L (75.0%)** | 1271.9 vs 545.3 (**+726.6**) |
| `rusher6:hard` [TREASURE] (16g) | P25 87.5% (+932) | **16W-0D-0L (100.0%)** | 1575.3 vs 98.1 (**+1477.2**) |
| `shover:hard` [TREASURE / GAUNTLET] (16g) | P25 81.2% / 100% | **87.5% / 100.0%** | +851.9 / +608.1 |
| `bombscreen:hard` [TREASURE] (16g) | P25 56.2% (+105) | **12W-0D-4L (75.0%)** | 1592.5 vs 1165.3 (**+427.2**) |

Regression gates (mirrored): `SMALL 1v1` **54.2%** vs P25 / **50.0%** vs STD, `SMALL 2v2` **50.0% (+126.5)** vs P25, `TINY 1v1` **50.0% (+25.4)** vs P25 / **56.2%** vs STD, `187` (96g across 4 maps) **47W-4D-45L (51.0%)**, existing gauntlet (`rusher` 16-0, `aggressor` 16-0, `saboteur` 16-0, `gang` 14-2). Verification: strict GCC 15 (0 warnings), `test_ai` **902/902** (`P26.1`–`P26.15`), `test_ai_islands` **3/3**, `test_fog_bots` **9/9**, `bot_arena --selftest` **193/193**, `league.py --smoke` **11/11**, hygiene/size/portable/library_guard & LF mutant specs all PASS.

## Phase 26 Tier-1 Survival & Recovery (Refs #724)

**TL;DR** Seven opt-in survival and recovery pillars for Hard `CommanderBot` (`commander_survival.cpp` plus targeted fixes across `commander_bot.cpp`, `commander_reflex.cpp`, `commander_squad.cpp`, `commander_steps.cpp`, `commander_steps_bridged.cpp`, `commander_steps_open.cpp`, `commander_strategy.cpp`, `commander_team.cpp`, `commander_economy.cpp`, `commander_dispatch.cpp`, `commander_ring.cpp`, `commander_roles.cpp`, `commander_vault.cpp`, `commander_bomber.cpp`, `commander_drown.cpp`, `bot_view.cpp`, and `island_swarm.cpp`). Every pillar is gated behind a `0..1` `CommanderParams` knob enabled on Hard; setting all seven to `0` preserves bit-for-bit Phase 25 parity, and `StandardBot` self-play remains byte-identical. Hard APM, selection limits, and reaction delay are unchanged.

### Pillars

1. **Dynamic fire-cage separation, prevention, and breach (`cage_breach`):** Separates live `fire_caged` (map had reachable food without fire, but live walls seal `home.starts`) from tick-0 static `sealed` islands so `Budget{}` is never zeroed and `step_sealed` never starves combat/breaching/hatching. `step_cage_breach` focus-fires an enemy Fire Ant lighting `>= 2` hostile walls near `home.entrance`, extinguishes blocking/fresh cage walls with a living Fire Ant, breaks the Worker-only hat lock when `living_fire == 0` (also fixing hardcoded `Type::Bomber` in `vault_orders`), suppresses futile non-Fire banking while caged, and allows hatching while caged.
2. **Smarter click validation (`smart_clicks`):** Allows legal `GroupAttack` onto fire-wall tiles that have a walkable adjacent tile, substitutes safe `BombDetour` waypoints instead of dropping as `bomb_route`, filters emergency `GroupAttack` packs per member so one ineligible ant does not drop the whole pack, enforces `kSkipHats | kSkipMound` unconditionally in `pursue()` and single-defender `Defend`, and uses fast bomber perimeter sweep retries.
3. **Persistent chase memory & smart leash (`chase_leash`):** Tracks `{chase_target, chase_anchor, chase_leash, chase_started, chase_last_hit, retreat_until, shun_enemy, leash_until, ordered_move_until}` per ant on `Member::Memory`. `step_leash_chases` recalls bad targets, outnumbered deep chases `<= 7` tiles of an enemy hill (including untracked engine `0x0F` auto-engages), long kited chases, and 160-tick stale chases with a `Stop` fallback when `valid_click()` rejects a move.
4. **Anti-rush peel, carrier combat, symmetric `retaliate()`, and `m.recovering` fixes (`peel_defense`):** Expands `watch_rush()` to all ant types and all-game multi-ant rushes without needlessly flipping macro `ColonyGoal::Defend` on midfield skirmishes; adds Score-mode `step_rush_peel` mobilizing nearby Workers/carriers (`> 4` tiles from entrance) while letting close carriers bank first; heals wounded carriers in `step_heal()`; counts own helpers symmetrically within 2 tiles in `retaliate()` with `home.entrance` retreat + 40-tick lock (preserving healthy Assault pairs); clears `m.recovering` when home is unreachable or in a winning 1v1; and adds a dribble-break counter-punch.
5. **Four-tile self-drowning safety (`shore_safety`):** Reuses reverse `knock_flight()` at range 4 so non-Swimmers avoid shoreline knockback lines, dodge exposed edges to verified reachable safe tiles, and skip suicidal shoreline chases.
6. **ISLANDS survival & zero ghost bridges (`island_survival`):** Runs hatching, doorstep `cargo_guard` (expanded to all hostile intruder types on the home island), and `drown` alongside bridged-map ferry/economy without stalling Swimmer recruitment; early-outs `widen()`/`extend_crossing()` when zero non-Swimmers exist; gates `endraid` until Swimmers are staffed; caps surplus `SwarmTask` staging at 400 ticks once the Swimmer fleet is built; and filters unreachable non-Swimmer harvests cleanly.
7. **2v2 colony hygiene, individual score, Sole Fire VIP, and strategic hatching (`colony_hygiene`):** Adds `TeamRow::individual_score` / `BotView::individual_score()` so Thieves skip 0-point hills and `ally_ring` never abandons our own open/rich hill for a 0-point ally; detects enemy Fire siegers in `ally_defense()` + ally cage rescue; yields clearly closer safe ally home piles; keeps an unescorted sole living Fire Ant on safe home food (without aborting active enemy-hill locks/playbooks); and allows strategic replacement hatching down to 2,400 ticks left while respecting `team_hatch_cap` and `hatch_pays()`.

### Knobs (`CommanderParams`, `bot_arena commander+K=V`, `tools/league.py`)

| Knob | Default | Max | Off | Pillar |
| --- | ---: | ---: | ---: | --- |
| `cage_breach` | 1 | 1 | 0 | Dynamic fire-cage separation, prevention, breach, non-Worker Fire recovery |
| `smart_clicks` | 1 | 1 | 0 | Fire-tile `GroupAttack`, `BombDetour` waypoint emit, per-member filtering |
| `chase_leash` | 1 | 1 | 0 | Per-ant chase memory, `<= 7`-tile enemy-hill guard, anchor & 160-tick leash |
| `peel_defense` | 1 | 1 | 0 | All-game rush watch, `step_rush_peel`, symmetric `retaliate()`, `m.recovering` fixes |
| `shore_safety` | 1 | 1 | 0 | 4-tile directional water knockback exposure & safe-tile shore dodge |
| `island_survival` | 1 | 1 | 0 | Bridged-map hatching/combat, zero ghost bridges, `SwarmTask` staging cap |
| `colony_hygiene` | 1 | 1 | 0 | Individual hill score, ally Fire defense/yield, Sole Fire VIP, strategic hatching |

### Verification Summary

- **Benchmarks (`bot_arena`, Hard, mirrored seats):**
  - Phase 26 Hard vs Phase 25 Hard: TREASURE 1v1 **16W-0D-8L (66.7%, avg 2472 vs 2315)**, TREASURE 2v2 **8W-0D-12L (40.0%)**, ISLANDS 1v1 **10W-0D-14L (avg 2410 vs 2417)**, TINY 1v1 **12W-0D-12L (50.0%, avg 1474 vs 1448)**, SMALL 1v1 **13W-0D-11L (54.2%)**, SMALL 2v2 **10W-0D-10L (50.0%, avg 1944 vs 1884)**, 187 (4 maps) **23W-0D-25L (47.9%)**.
  - Adversarial survival gauntlet (TREASURE 1v1, 16 mirrored games): **16-0 vs `rusher:hard` (+1402)**, **16-0 vs `aggressor:hard` (+1780)**, **16-0 vs `saboteur:hard` (+2075)**, **14-2 vs `gang:hard` (+885)**.
  - Phase 26 Hard vs `standard:hard`: TREASURE 2v2 **7W-1D-4L (62.5%, avg 4522 vs 3774)**, TINY 1v1 **9W-0D-7L (56.2%)**, SMALL 1v1 **8W-0D-8L (50.0%)**.
- **Tests & checks:** 12 new `Commander P26.1`–`P26.12` unit/scenario tests (147/147 Commander tests passing), full `test_ai`, `test_fog_bots`, `test_ai_islands`, `tools/league.py --smoke`, strict GCC 15 (`-Wall -Wextra -Wconversion -Wsign-conversion -Wshadow -Woverlength-strings -Werror`, 0 warnings), and LF-normalized `tools/mutate.py --check` across all 6 touching mutant specs (0 inapplicable).

## Phase 25 hole rings kept alive: own hill, ally hill and lock (Issue #711)

**TL;DR** Three Fire Ant habits from David's 2v2 replay review, in `commander_ring.cpp`. (1) **Own hole ring**: a wall about to burn out is put out and lit again at once by the Fire Ant standing beside it. The hole is open for a single look instead of a burn-out plus the walk back. (2) **Ally hole ring** (2v2): when the ally has no Fire Ant near its hill, ours lights the ally's hole ring and keeps it. (3) The same put-out-and-relight keeps a **shut enemy-hill lock** from opening. Benchmarks against `standard:hard` showed that keeping a hole shut all the time *loses*. The burn-out gaps are bait: enemy Thieves walk in, `thief_guard` kills them, and the Thief hats they drop feed our own raids. So both hole rings are kept only after `ring_thefts` (4) thefts at that hole, when the bait has stopped working. TRUE 2v2 (`--teams 0+3`, 480 games): **342.5 = 342.5** (Phase 24.1), with the rings active in about one game in ten. 1v1 Score (240) and 187 (120) are hash-identical to Phase 24.1. Every knob at 0 is hash-identical to Phase 24.1. Also fixes the Clang `-Wc++20-extensions` warning in `commander_bomb_sites.cpp` (a lambda captured a structured binding).

### Engine rules this phase plays to (`ability_system.cpp`, `sim_engine_impl.hpp`)

- A Thief reaches a hill's raid tile only from the three `east_tiles`. A wall on each stops every raid, and the owner's ants still bank and hatch through the entrance (docs/BOT_TACTICS.md, "The thief hole"). So the hole ring never traps our own ants or shuts our own doorway.
- A Fire Ant's special order on a burning tile puts it out (1.2 s clip; the wall stands until the clip ends). On empty grass, sand or dirt it lights a wall, and the clip's placeholder is solid from its first tick. No special order may name a tile an ant stands on.
- A wall burns 3,600 ticks. A wall lit with 180 s or less of the match left never burns out (`arm_structure_lifetime`), so a late refresh closes the hole for good. A wall with no timer (that one, or the map's own) is never refreshed.

### Design

- **`plan_ring` (strategy look, after `plan_lock`).** Our own ring is due when `maintain_wall` has latched, at least `ring_thefts` thefts have hit our hole, every wall stands (`repair()` still lights an open one), no lock is active, and the first wall dies within `ring_refresh_ticks` plus the Fire Ant's walk (16 ticks a tile plus two cadences). The ally's ring is due when it has been robbed `ring_thefts` times (`watch_ally_hole`: the ally's score drops with an enemy Thief within 2 of its raid tile), no ally Fire Ant is within `ally_ring_far` of its raid tile, our ants can walk there, and no lock, repair, defence, breach or playbook wants our Fire Ant (`budget.fire` still 0). A due ring sets `budget.fire` and `ring_side`. `harvest_owner` returns the new `Owner::Ring` for that Fire Ant, and `step_specialists` leaves it alone.
- **`step_ring` / `ring_work` (every look, right after `repair`).** Three steps, in order: light every out wall (after our own put-out, a burn-out, or a wall never lit); beside the next wall to die, put it out once its life is under `ring_refresh_ticks`, but only while every other wall stands, nobody stands on it, and no enemy ant is within `ring_clear`; otherwise walk to the wall's outer side in time, never alone toward an enemy Combat Ant. The put-out sets `retry` to the next tick, so the re-light goes out at the following look, not after a cast's usual 40-tick retry.
- **One visit for all three walls (`ring_sync`).** Walls lit at different times die at different times. Once a visit has put one wall out, the Fire Ant refreshes every wall past a third of its life (2,400 ticks or less), so the ring dies together and the next visit serves all three. The visit ends when no wall is that tired; a strategy look that lands in a put-out's gap hands the re-light to `repair()` without ending it.
- **Lock (`ring_lock`).** `torch_standby` runs `ring_work` on the shut ring it holds. Against Standard it never fired: Standard's ants wait inside the ring, within `ring_clear` of every wall. Phase 24.1's stand-by and burn-out re-light still cover that case.

### Knobs (`CommanderParams`, `bot_arena commander+K=V`, `tools/league.py`, `champion_0.json`)

| Knob | Default | Max | Off | Meaning |
| --- | ---: | ---: | ---: | --- |
| `ring_keep` | 1 | 2 | 0 | refresh our own hole ring's dying walls: 1 2v2, 2 duels too |
| `ring_refresh_ticks` | 600 | 3000 | 0 | a kept wall with this little life left is put out and lit again |
| `ring_clear` | 4 | 20 | - | no put-out with an enemy ant this close to the wall |
| `ring_lock` | 1 | 2 | 0 | refresh a shut enemy-hill lock the same way: 1 2v2, 2 duels too |
| `ring_thefts` | 4 | 20 | - | a hole ring is kept only after this many thefts at that hole (0: at once; then the ally's ring is also wanted once any wall of it burned) |
| `ally_ring` | 1 | 1 | 0 | 2v2: light and keep the ally's hole ring while the ally has no Fire Ant near it |
| `ally_ring_far` | 12 | 60 | - | an ally Fire Ant this close to its raid tile keeps that ring itself |

In `tools/league.py` they are `TEAM_ONLY` (`ring_`, `ally_ring`), `ally_ring` is a `FLAG`, and `DUEL_CAPS` holds `ring_keep` and `ring_lock` at 1. The smoke check now asserts both caps. Counters: `ring_refreshes` (put-outs), `ring_lights` (ring walls lit) and `ally_ring_plans` (strategy looks that sent our Fire Ant to the ally's ring).

### Benchmarks (`bot_arena`, Hard, `standard:hard` opponents)

| Run | Phase 24.1 | Phase 25 |
| --- | ---: | ---: |
| TRUE 2v2 `--teams 0+3`, seeds 1-20 (240) | 170.0 | 170.0 |
| TRUE 2v2 `--teams 0+3`, seeds 31-50 (240) | 172.5 | 172.5 |
| TRUE 2v2, 480 games | 342.5 (71.4%) | **342.5 (71.4%)** |
| 1v1 Score, seeds 1-20 rotated (240) | 132.0 | 132.0 (hash-identical) |
| 1v1 187, seeds 1-10 rotated (120) | 43.0 | 43.0 (hash-identical) |

Per map, the 2v2 wins are the same on all six maps (TINY 71, SMALL 39, MEDIUM 79, GAUNTLET 79, TREASURE 61, ISLANDS 13.5 of 80). Across the 480 games the rings put out and re-lit 104 walls, lit 293, and planned the ally's ring on 706 strategy looks, mostly on MEDIUM, GAUNTLET and TREASURE. In duels, `ring_keep=2,ring_lock=2` scored 132.0 of 240 (no change), and with `ring_thefts=0` as well it scored **119.0** (TREASURE 25 to 17 of 40). So duels stay off (default 1, 2v2 only).

### Tried and left out (TREASURE 2v2, seeds 1-40, 80 games; Phase 24.1 won 58)

| Variant | TREASURE |
| --- | ---: |
| own and ally rings kept from the first wall, first build (own refresh could cancel a lock, an ally ring built for any Thief within 12) | 50 (seeds 1-20 of 40: 25 vs 32) |
| own ring kept from the first wall, lock first, one visit for all walls | 50 |
| the same, plus the ally's ring (wanted once any wall of it burned) | 49 |
| ally's ring only | 49 |
| own ring only, refreshed at 150 ticks left | 49 |
| lock refresh only | 58 (never fired) |
| rings kept after 1 theft | 55 |
| rings kept after 2 thefts | 56 (480-game 2v2: 336.5, MEDIUM 75 of 80) |
| **rings kept after 4 thefts (shipped)** | **57** (480-game 2v2: 342.5) |

- **Why a shut hole loses to Standard (measured).** With our own ring kept shut from the first wall, the enemy's steals barely moved (Top 286 to 299, Bottom 370 to 273 points a match), but ours collapsed (Top 179 to 129, Bottom 198 to 47) and `thief_guards` fell (97 to 80, 79 to 61). Enemy Thieves stopped walking into our guards, so no Thief hats dropped at our door for our Workers to take. A hole that is robbed again and again is bait that is not working; only then is it shut for good.
- **The first ally trigger was wrong.** Any enemy Thief within 12 of the ally's hill built a ring the ally never wanted. The ally's own CommanderBot then latched `maintain_wall` from that partial ring, and its Fire Ant became a wall keeper for the rest of the match.
- **The first own-ring version cancelled endgame locks.** A due own ring took the Fire Ant off a lock (Top `torch_locks` 0.7 to 0 a match). A lock now keeps its Fire Ant, and our ring falls back to `repair()`'s burn-out re-light.

### Checks

- `test_ai` 884/884. New tests P25.1-P25.7 (`tests/test_ai/test_ai_commander_p25.cpp`): knobs; our own ring's dying wall put out before tick 900 and lit again within 60 ticks while the Worker keeps banking (ring_keep 0 waits for the burn-out); no put-out with an enemy beside the wall, and a duel at ring_keep 1 proposes exactly what 0 does; a shut lock refreshed the same way; the ally's ring lit for an ally without a Fire Ant, left alone when one stands by and at ally_ring 0; all knobs 0 never put a wall out; `ring_thefts` holds both rings for an unrobbed hole.
- Hash parity: every Phase 25 knob at 0 against the Phase 24.1 binary (24 2v2, 48 duel, 24 187 games), and the defaults against Phase 24.1 in the 240 duel and 120 187 benchmark games: identical.
- MSVC Release `/WX`: 0 warnings. GCC 13 strict (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Woverlength-strings -Wunused -Werror`): 0 warnings, P25 7/7 on Linux. Emscripten clang (`-Wc++20-extensions -Wconversion -Wsign-conversion`) clean on every changed source; the old `commander_bomb_sites.cpp` reproduces the line 115 warning.
- `league.py --smoke` PASSED (11/11). `check_hygiene.py`, `check_version_consistency.py`, `check_portable_paths.py`: exit 0. LF mutant specs touching changed files (`bot_brawl` 38/0, `library_guard` 33/0); `test_mutant_specs` 8/8 on an LF checkout.

## Phase 24.1 Cheerio yardstick and Fire Ant re-light (David's TREASURE and MEDIUM 2v2 replays)

**TL;DR** Two bugs from the `v0.30.7` Phase 24 replays, both fixed in Issue #703 / PR #704. (1) A colony with Cheerios beside its hill never put the contested centre first: the Cheerios' tiny trip was the yardstick, and the centre scored 45% of it, under the 50% gate. The Cheerios now count at 60% in the yardstick, so the near centre goes first while far piles still wait. (2) A Fire Ant that shut an enemy hill's ring was released to the harvest and walked across the map, so the hill got out when the first wall burned down. It now comes back before the first wall goes out (`torch_relight_ticks` 1200), stands by 3 tiles off the ring and lights each wall again at once. TRUE 2v2 (`--teams 0+3`, 480 games against `standard:hard`): **340.5 to 342.5** (TREASURE 59 to 61 of 80). 1v1 Score (240) and 187 (120) are unchanged at 132.0 and 43.0.

### Bug 1: the Cheerios hid the centre (`commander_midfield.cpp`)

- **Root cause (measured on TREASURE, seed 1).** At the Cheerio hill the best home rate was the Cheerios (30 points, a 163-tick trip). The centre (25 points, 299 ticks) earned 45% of that, under `midfield_rate_percent` 50, so `first` was empty at every look of the match. Only the other hill of the pair (15-point home food, no Cheerios) ever had a midfield look.
- **Fix.** `reserve_pile` piles (safe, 30 or more a unit: the Cheerios) count in the yardstick at `kCheerioYardstick` = 60% of their points per trip. The centre then scores 76% and goes first. The far neutral piles (30 to 37%) still wait.
- **What eats the Cheerios early, measured.** Bites of the Cheerio hill's two piles before tick 1800 (16 games), counted by the ants holding food within 3 tiles at the next look: that hill's Fire Ants and Bombers 12 to 14 units (they harvest within 10 tiles of home), its Workers 8 to 9, its other specialists 2 to 3, and the ally's ants 19. HarvestTask's Workers were never the main eater. Most of the remaining units were taken with no ant in sight at the next look.
- **Tried and left out (TREASURE 2v2, seeds 1-60, 120 games; Phase 24 scored 85):**

  | Variant | TREASURE |
  | --- | ---: |
  | Cheerios at 60% in the yardstick (shipped) | **86** |
  | Cheerios at 80% | 85 |
  | Cheerios at 60% or 80%, plus the Cheerio reserve held while midfield goes first | 79 |
  | Cheerios out of the yardstick, priority piles ordered by points per trip, reserve held | 64 |
  | the same, reserve not held | 65 |
  | Phase 24's yardstick, priority piles ordered by points per trip | 78 |

  Cheerios out of the yardstick with the reserve held, in HarvestTask's own order, scored 67 against Phase 24's 78 on seeds 21-80. With the Cheerios out of the yardstick every far neutral pile went first. HarvestTask's `rank_by_remaining` then sent the Workers to the full far east pile, not the shrinking centre (the centre lasted longer: 8.5 units left at tick 1200 against 3.0). Ordering the priority piles by points per trip did not help either. Holding the Cheerios cost 6 to 7 games in every form. The leashed Fire Ants and Bombers had nothing else to harvest, and the Phase 16 finding repeats: a reserve that waits is food the rival can take. So the Cheerios are not frozen. Truly untouched Cheerios at the start lose games, which is why this is the design choice.

### Bug 2: the lock's Fire Ant walked away (`commander_torch.cpp`)

- **Root cause.** Once every tile of a hill's ring burned, `plan_lock` marked it shut and ended the lock. `budget.fire` dropped to 0, `allocate()` gave the Fire Ant back to the economy, and HarvestTask sent it 20 to 40 tiles away (logged on GAUNTLET, MEDIUM and TREASURE). A wall lives 3600 ticks. An endgame ring lit inside `torch_window_ticks` (4200) goes out with 600 ticks or less left, and the Fire Ant spent most of that walking back.
- **Fix.** `relight_due`: once the first wall of a shut ring has `torch_relight_ticks` (1200) or less to live (the engine grid's fire timer; bots may read it, see `bot_view.hpp`), or an ant stands on the last open tile, the lock keeps its Fire Ant (`lock_hold`, `budget.fire` 1, an escort while an enemy Combat Ant is within 8 of the entrance). `torch_standby` walks it to 3 tiles off the nearest ring tile on its own side, and never alone toward a guard. `harvest_owner` returns `Owner::Standby` for the Fire Ant of a lock whose ring already burns, so nothing else takes it. When a wall goes out, the ordinary lock path lights it. The Phase 19 escort wait is skipped only for a Fire Ant already at a burning ring with no enemy Combat Ant within 3 tiles: the ants inside the walls cannot reach it, and waiting would let the hill out. Before the first wall is due, the Fire Ant harvests as before.
- **Counters.** `torch_standbys` (stand-by walks) and `torch_relights` (lock walls we lit, lit again). Final 2v2 runs (480 games): 180 stand-bys and 937 re-lights, mostly on MEDIUM and GAUNTLET. Duels (240): 5 and 134.

### Knob

| Knob | Default | Max | Phase 24 value | Meaning |
| --- | ---: | ---: | ---: | --- |
| `torch_relight_ticks` | 1200 | 3600 | 0 | the Fire Ant stands by a shut lock from this long before its first wall goes out, 0 never |

It sits under `torch_lock` in `tools/league.py` (`GATED_BY` `torch_`), range 0 to 3600, step 300.

### Benchmarks (`bot_arena`, Hard, `standard:hard` opponents)

| Run | Phase 24 | Phase 24.1 |
| --- | ---: | ---: |
| TRUE 2v2 `--teams 0+3`, seeds 1-20 (240) | 170.0 | 170.0 |
| TRUE 2v2 `--teams 0+3`, seeds 31-50 (240) | 170.5 | **172.5** |
| TRUE 2v2, 480 games | 340.5 (70.9%) | **342.5 (71.4%)** |
| TREASURE 2v2 only, seeds 1-60 (120) | 85 | **86** |
| 1v1 Score, seeds 1-20 rotated (240) | 132.0 | 132.0 |
| 1v1 187, seeds 1-10 rotated (120) | 43.0 | 43.0 |

Per map over the 480 games (of 80): TINY 71 / 71, SMALL 39 / 39, MEDIUM 79 / 79, GAUNTLET 79 / 79, TREASURE 59 / **61**, ISLANDS 13.5 / 13.5. `torch_relight_ticks` on its own had no effect on TREASURE wins (seeds 1-60: 78 and 78 with it off and on).

**Bit identity.** Against the Phase 24 binary, `commander+midfield_first=0,torch_relight_ticks=0` (2v2, both Commander seats) matches `commander+midfield_first=0`, and duels at `torch_relight_ticks=0` match the default. In 187 the default matches too. That is 120 games over all six maps (24 2v2, 48 Score duels rotated, 48 187 duels rotated), with the same match hashes and scores.

### Checks

- `test_ai`: P24.7 (a 2v2 crew with Cheerios beside the hill sends every Worker to a centre pile at 43% of the Cheerios' rate, and keeps them home for one at 26%) and P24.8 (a ring wall going out at tick 900 is lit again within 120 ticks by a Fire Ant standing 6 tiles or less away; with every wall at 6000 ticks the Fire Ant never stands by). P24.1 adds the knob's default and bounds. P24.7 fails with the yardstick at 100% and P24.8 fails with `torch_relight_ticks` 0. Full suite: 877 cases, 943,717 assertions, 0 failures.
- MSVC Release `/WX`: 0 warnings. GCC 13 strict (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Woverlength-strings -Wunused -Werror`): 0 warnings, all 48 Commander P2x cases pass.
- LF-normalized mutant specs touching the changed files: `bot_brawl` 38 mutants and `library_guard` 33, 0 that cannot be applied. `test_mutant_specs` passes 8 of 8.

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

Phases 18 to 22 are in [CommanderBot Phases 18 to 22](COMMANDER_BOT_PHASES_18_22.md).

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

Phases 2 to 15, how to run the comparison and how to read the counters are in [CommanderBot early phases](COMMANDER_BOT_EARLY_PHASES.md).
