# CommanderBot in the Arena

Issue #528 keeps CommanderBot behind the headless Arena factory. The game and room registry reject `commander`. StandardBot remains the live opponent. Rollout requires a winning Arena comparison and David's playtest approval.

## Run the comparison

Build `bot_arena` and `test_ai` with CMake. From a Release build, run the following with the executables on the path.

```sh
bot_arena --map TINY,TREASURE --seeds 1..25 --rotate --seat 0=commander:hard --seat 1=standard:hard --threads 5 --no-wall-time --out duel.json
bot_arena --map TINY,TREASURE --seeds 1..5 --rotate --seat 0=commander:hard --seat 1=standard:hard --game-mode 187 --repeat 2 --replay-check --out brawl.json
ANTS_TEST_FILTER=Commander test_ai
```

For the bench comparison use the first command with seeds 1..5 and each of `worker:hard`, `aggressor:hard` and `rusher:hard` in seat 1. Repeat with `standard:hard` in seat 0 for the controls. Count a win only when the final score is strictly higher. Include ties in the denominator. The issue sets a 52% win target against StandardBot and a maximum two percentage point drop against each bench opponent.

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

## Phase 1 limits

A busy striker used to stall the whole group. Ready members may now attack together after the formation check. A lone ready member waits unless it is the only ant left in 187. The first measurement counted every repeat click. The encounter counter now groups follow-ups as described above.

In the Easy versus Medium smoke check on SMALL and ISLANDS (seeds 1 and 2, rotated), adding reach validation reduced refused orders from 130 to 1. Medium built bridges on SMALL. Both levels scored zero on ISLANDS. The current Swimmer can work a channel when available, but the commander lacks the multi-step bomb flight to obtain one there. No-work time on isolated terrain remains visible in Bomber idle sampling.
