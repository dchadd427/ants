# CommanderBot in the Arena

Issue #528 keeps CommanderBot behind the headless Arena factory. The game and room registry reject `commander`. StandardBot remains the live opponent. Rollout requires a winning Arena comparison and David's playtest approval.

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
