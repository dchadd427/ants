# Hard bots: the quick kill, fights that can be reached, chores that are worth it, and hits without pauses

The Hard computer player ([BOTS.md](BOTS.md)) took too few chances to kill an ant, and stood around on many maps. This page says what was found, what the Hard player does now, and what was measured. Easy and Medium are not changed (except for the counters of the section on hazards on another hill's ground, which Medium shares).

## Hard Round 6.2

Issues #180 and #184. The shipped Hard plan uses visible positions, hit points, wall ages and orders. All distances below are Chebyshev distances. The simulation and the bench opponents are unchanged.

- Fighters resolve nearby targets at 1-2 HP first, then those at 3-4 HP. A healthy partner already beside a vulnerable enemy can strike as soon as the hit clip ends. At range the partner closes directly, choosing a flank when the opener is within two tiles. A failed stage stays marked until a direct attack replaces it, including failures after the normal 24-tick refusal window. Defenders keep chasing a reachable wounded target within 14 tiles of the hill unless a water push or their own health makes it unsafe.
- Hard compares successive sightings near the thief hole. A closing pair of empty Thieves or a Thief and Fire escort can trigger the alarm at 20 tiles. Inside 14 tiles the pair need not still be moving. A lone Fire Ant must close within 16 tiles of an open hole, away from a food pickup. The keeper tends missing or expiring walls and a healthy Combat or Fire Ant returns to cover. The squad can be intercepted at 14 tiles. A lone Thief at a pile does not pin a keeper behind a closed wall.
- On TREASURE the route estimate for every available pile excluded nearly all open ground on both approaches. The early anti-raid search now keeps a second set of candidates with at least five open neighbors, away from the entrance, queue, east wall, guard posts, piles and visible carrier routes. It uses that set only if the stricter search is empty. In a duel with food to bank the Bomber aims for two defensive plants and returns to other work. Open ground is favored early and direct east coverage with eight minutes or less remaining. An exposed away job cools the surrounding six tiles for 1,800 ticks and the Bomber for 400 ticks. In the optional alternating schedule, choosing the safer side of a pile avoids losing the next trip to that cooldown.
- The combined gate, carrier aid and harvest orders preserve timed mud walks. A stop, hit, stun or rescue allows a fresh route. New carrier chains stop within three tiles of the entrance. Replacement eggs require 2,400 ticks left and 500 ticks between orders. The solo and allied thresholds are 400 and 800 points, falling to 200 with at most two ants. A fourth order requires 700 ticks since the third, at least 600 points and at most two ants, or three ants with 3,600 ticks left. Four is the limit.

AI62.43-46 cover an adjacent kill with a decoy, an 18-tile recall, replayed mine sites on both TREASURE seats with a separate exposed-pile retry, and gate orders during a delivery plus hatch timing and reserves. AI62.38 now advances through the longer cooldowns. The older optional fight-only hatch plan retains its own trigger.

Full matches, seeds 1 through 4, both seat orders, four threads and replay checking. Scores are means per game. W-D-L is from Standard Hard's side.

| Opponent | Map | W-D-L | Standard | Opponent | Prolonged CantGo loops |
| --- | --- | --- | ---: | ---: | ---: |
| Human Hard | TREASURE | 5-0-3 | 2263.75 | 2262.50 | 0 |
| Human Hard | SMALL | 7-0-1 | 1813.75 | 1656.25 | 0 |
| Human Hard | Both | 12-0-4 | 2038.75 | 1959.38 | 0 |
| Predator Hard | TREASURE | 8-0-0 | 1684.38 | 431.88 | 0 |
| Predator Hard | SMALL | 7-0-1 | 1535.00 | 1209.38 | 0 |
| Predator Hard | Both | 15-0-1 | 1609.69 | 820.63 | 0 |

All 32 replays matched with zero filtered or rejected orders. Short refusals still occur. The arena separately counted two carriers without an order against Predator and seven blocked spans across both sides against Human. The only Predator loss was SMALL seed 4, Standard in seat 0, 635 to 1100. Earlier placement trials produced prolonged loops on Predator's side on TREASURE seed 3 and on Standard's side on SMALL seed 2. A later staging failure in TREASURE seed 2 needed the longer refusal check. These seeds were used for tuning, so the results are a regression comparison.

The Human result has the requested 12 wins but one more loss than the 12-1-3 target. Skipping a fifth ant after food ran out made no difference. Delaying that replacement while ahead or within 200 points of the leader cost wins. Preferring closer mines or narrowing the strict lane also lost wins. Giving open ground extra weight on the late east approach brought back a loop on SMALL seed 4. None of these trials is in the final build.

The full suite exposed two interactions. A plan with no defenders now leaves squad recalls disabled, preserving the Turtle wall and mine schedule. On ISLANDS, a healing ant approaching an expiring bridge yields to the island guard before stepping onto the span.

Release verification passed with warnings treated as errors. AI62 passed 46 cases (1,826 assertions), included in the full AI run of 410 and 331 cases (903,459 assertions total). Worker (23), fog (6), history details (31), history deaths (37), replay (48) and match report (25) all passed. The arena self-test passed 191 checks. Strict Clang checks passed on all changed translation units, and 553 mutations across 19 affected specifications still matched after LF normalization.

## Hard Round 6.1 (#184)

The TREASURE replay behind #180 and #184 showed a defender receiving an escape and a later stop on the same look. Hard now drops stale recalls, tracks the actual send time of a flank, and gives returning defenders up to 60 ticks to disengage. A new intrusion inside the base can still call them back. Defenders within five tiles of home return to work. A closed east hole or a Thief carrying food no longer ties up a keeper.

Hard checks deflected knockbacks and nearby attackers before valuing a water kill. Only a local wall justifies a fire flank. One fighter opens while a partner approaches a separate tile. Wounded specialists withdraw earlier, and an aborted mining trip sends the Bomber home with a 160-tick mining cooldown. Loaded Thieves check newly visible bombs and take a homeward escape arc under pursuit. Survival retains the carrier for 40 ticks so the gate cannot immediately reverse the turn.

With no opposing Fire Ant or reachable Fire Hat, one healthy Fire Ant can siege even with three ants left. It approaches a safe casting stand, lights dry ground, waits for visible fire, then follows a cardinal route to the gate ring. A blocked branch can leave it waiting on fire. A lit wall is never clicked with a special order, which would extinguish it. The caster relights gaps after expiry. Enemy Fire capability and nearby Bombers interrupt the plan. With eggs, an open hill and at least 1,800 ticks left, Hard can order up to six replacement hatches to rebuild to five ants, or six when at least 500 behind. The score threshold is 400 solo or 800 allied, falling to 200 with three ants or fewer.

Mud movement uses timed HUD clicks. Fighters close across mud and switch to an attack in reach. Harvest, delivery, pickup, raid, siege and escape walks can start a chain after leaving grass. The last click preserves the destination. Hard limits chains across the team and skips routine chains during urgent orders or a home fire. AI62.36-42 exercise these decisions.

A first run exposed a command budget overrun. Timed mud follow-ups now wait for available clicks and expire if they miss their window. In AI62.42 the timed crossing took 136 ticks versus 141 walking. The fixture also starts a pickup on grass, checks the switch on mud, and checks that combat suppresses routine trips. AI11.9 and AI20.2 count the full draft separately from the opener's attack. AI62.33 places the threat at the new eight-tile boundary.

The first complete run exposed seven failures in Part 2. AI25.9 showed that a flanked three-worker hunt needed to release its finishers after the first hits. In AI34.5 the guards walked across an incoming Thief's path. With an open hole they now cover the approach and wait until the moving target is within two tiles. Both styles landed three blows before the fourth raid.

AI31.4b counts both flank moves and attack orders from the far shore. AI36.11 checks the healing lock until the Worker recovers to full health. The original AI39 and AI58.6 tests exposed two more problems. An aborted pile trip could block the next home mine in the alternating schedule. With that option enabled, the Bomber avoids a two-tile area around the aborted pile approach for 600 ticks. Applying the area cooldown to all mining hurt the TREASURE result. Only the individual 160-tick retreat cooldown applies to every abort. When mining on a carrier route is allowed, the bot also keeps clear of depleted pile cells.

On islands, launching before returning to the home island cost Thieves their deposits. A loaded Thief now checks whether a pursuer can reach it across water. Without a bomb or knockback hazard, it only changes course for an escape tile closer to home. Both the mining and endgame island comparisons retain their original settings and thresholds.

Full matches on seeds 1-4The final Release run passed AI62 (42/42 using ANTS_TEST_FILTER), Part 1 (406/406) and Part 2 (331/331). AI62 is included in Part 1. Fog bots passed 6/6, AI worker 23/23, history details 31/31, history deaths 37/37, replay application 48/48, match report 25/25 and arena self-tests 191/191. Strict Clang checks and the LF-normalized check of 1,975 mutations in 58 matching specs passed.

Full matches on seeds 1-4 with rotated seats and four threads gave the following results by score. All 32 replays matched.

| Hard opponent | Map | Wins-draws-losses | Standard score | Opponent score |
|---|---|---|---:|---:|
| Human | TREASURE | 7-0-1 | 20765 | 16580 |
| Human | SMALL | 5-1-2 | 14830 | 13450 |
| Predator | TREASURE | 5-0-3 | 12355 | 7375 |
| Predator | SMALL | 5-0-3 | 10795 | 10175 |

The results against Predator fell from the previous round's 8-0-0 and 7-0-1. The arena still recorded two prolonged can't-go loops across the Predator matches. The two-defender fixture covers the opening orders only.

## Hard Round 6 (#180)

The TREASURE replay showed a solo Bomber repeatedly walking past a defended hill, defenders abandoning a wounded target or chasing a runner, and a late push breaking up for food.

With `r5_tactics`, Hard aims for four mines on the home and thief-hole approaches before mining enemy routes. Within 14 tiles of a hill with two live enemies, a Bomber needs two nearby Combat escorts. Hard seeks a replacement Bomber when home coverage is thin or raids threaten.

A healthy defender can finish a reachable opponent at five HP or less within 14 tiles of home. A mobile target above three HP that takes no damage for 90 ticks can be ignored for 160 ticks. Hard keeps a defender near a threatened hole and recalls pursuers while enemies remain nearby.

With two to seven minutes left, a deficit of 600 points (500 with four ants or fewer) can trigger a hatch. From tick 4,800, a 600-point deficit can launch a three-ant wave that retargets after contact. Styled Hard openings vary by seed and seat between home mining, Combat pressure, early raids and a Fire-led economy. AI62.31-35 cover these decisions. Both styles now strike the Thief before the fourth raid in AI34.5, so the former known failure is a required check.

A pinned Raider keeps Fire before Thief. Random Hard seats can draw all four leads. A wave keeps its live target while closing, and the comeback trigger respects the war setting so it leaves the separate catch-up strike available. A survival sidestep avoids a bridge with fewer than 160 observed ticks left after an ISLANDS run exposed a collapse during escape.

The first mining fixture found that carrier routes could exclude every short approach. Hard now searches wider before giving up. The pursuit fixture uses real walking clips because an enemy movement order alone is invisible. The wave fixture spawns its targets after the clock advances to avoid idle movement during setup.

The home-only Turtle benchmark keeps its own mining schedule. In AI40.7 the new opening caused a counter at (53,27) against seat 2's mine to count as a trip to seat 0. Limiting the radius also lost historical trips. The fixture instead uses `without_score_batch()` for both sets of challengers and retains the original seeds, trip measurement and assertions.

The parallel AI run reported four failures among 399 cases in Part 1 and two among 331 in Part 2. All six passed on focused reruns after corrections (AI11.7, AI13.2, AI20.9, AI54.18, AI34.5 and AI40.7). The full halves were run once. AI62 passed all 35 cases. The worker, history details, death history, replay application and match report suites passed 23, 31, 37, 48 and 25 cases respectively. All 191 arena self-checks passed.

On full matches with seeds 1-4 and both seat assignments, Hard scored 7-0-1 on TREASURE and 5-1-2 on SMALL against Human, then 8-0-0 and 7-0-1 against Predator (wins-draws-losses by score). All 32 replays matched.

## What the engine does with a blow

A blow throws the victim away from the attacker, in a straight line through the victim's tile: one tile for a worker's blow, four for a Combat Ant's punch (`src/ants_sim/combat_system.cpp`: `knock_dir`, `landing_ok`, `start_knock_flight`). Where the ant lands decides what the blow does:

| landing | what happens |
|---|---|
| water | the victim drowns (a Swimmer does not) |
| a bomb | it loses 2 more hit points and is thrown again, four tiles |
| a fire wall | it loses 1 more hit point |
| anywhere else | it is on its feet again, with the hit point the blow took (1; a Combat Ant's punch takes 2) |

When the line is shut (a rock, the edge of the map) the engine tries the direction next to it (+1, -1, +2, -2 steps of 45 degrees) before the blow lands the ant on the spot. An ant cannot be attacked from, or on, a water tile, so a victim at the water's edge is only reached from the land side, and the throw goes into the water only when the attacker stands on the side away from it.

So an enemy that stands next to water dies of ONE blow from the right side, and lives through the same blow from any other. An ordinary attack order lets the ant walk its own way and strike from wherever it arrives, which is why the earlier hunt (`water_hunt`, `water_push_blows`) only worked when an ant happened to stand in line.

`include/ants_ai/knock.hpp` has these rules as pure functions of the grid (`knock_flight`, `kill_shot`); the test AI31.1 plays 240 random grounds against the engine itself and the model must agree with it every time.

## The quick kill (`OpportunityTask`)

Rank 5, looked at before the fights and before every chore. For each enemy ant it tries the eight tiles round it as the tile to strike from, and asks `kill_shot`: does ONE blow from there kill it (water for an ant that cannot swim, a bomb or a fire wall with the hit points left, or a victim that has no more hit points than the blow takes)? The nearest ant that is free, or does a chore (the economy, a guard, mines, counters of bombs), walks to that tile with a plain move, then strikes. Water is worth most, a bomb or a fire wall less, a plain finish least; a farther striker is worth less (`worth - 25 * distance`).

Left alone: ants of a pick-up, a raid, the expedition or a fight, Fire Ants, Bombers, Thieves, Swimmers, and any ant that carries food. An enemy that is walking is only struck by an ant that already stands on the right tile. No job where three other enemy ants stand close to the tile.

A trip has to be worth it. Measured over 4,600 jobs of the first version, 7 in 10 ended with no blow: the enemy had stopped for a moment and walked on before the striker arrived. So the Hard player goes only
- for an enemy that has stood on its tile for one second (`opportunity_still`, 20 ticks), unless an ant already stands on the right tile, which strikes at once;
- not for a Combat Ant at rest (`opportunity_skip_guard`; its reflex meets the striker on the way: 1 or 2 jobs in 100 ended in a kill);
- with an ant of the economy (the harvesters) only for a kill that is two tiles away (`opportunity_harvest_d`); free ants and ants that do a chore go up to eight tiles. The walk is asked of the map as it is now (fire walls and bombs lit after the start count), at most half the job's clock. A job ends when the target is gone, has moved, no longer dies of the blow, or after 240 ticks (12 seconds); an enemy that moved away before the blow is not tried again for 40 ticks, one that was struck at (or whose job ran out) not for 300 ticks. At most two jobs run at a time. A striker that the walk of the moment does not take to a tile in time is not searched again for that tile for 100 ticks, and one look makes at most two searches of the whole map. The last ants of a seat (the reserve of a fight) go only for a kill that drowns, and not even that while food lies beyond water or behind a gate or a field: they are the crews of that work. The player does not look at anything the other players cannot (no fog of war is involved: bots are not played with fog, [BOTS.md](BOTS.md) rule 8).

## Fights that can be reached (`reach_fights`)

Over the 534 maps of the library, 30.7 percent of all orders of four Hard players were refused by the engine with "Can't go there": the free ants and the defenders were sent to an enemy on the other side of water that no walk crosses. The ant then stands in its can't-go clip and nothing is struck. Now an ant is only picked for a fight when the start analysis ([BOTS.md](BOTS.md)) says that a walk takes it next to the enemy (`walk_reaches`).

## Fights when there is nothing else to do (`idle_hunt`)

A fight ends, and none starts, while the seat has no more ants than a reserve (`fight_reserve`, one more without eggs). On the arena maps with three ants and no food (AntsTournament) the whole seat was reserve and it never moved in 8 minutes. Now, when no pile is within reach of the seat's hill on foot and there is nothing to bank, the reserve is one ant. Not when food lies beyond water (the Swimmers have that work: the island play) or behind a gate or a field (the gate goals have it): there the ants do not go hunting.

## Fire walls only when they are worth it (`chore_worth`)

The ring of fire round an enemy gate (the sabotage, `SabotageTask`) is lit only while that team has food to bank: a pile its hill reaches, or an ant that carries food. Without the rule the ring was lit round hills that had nothing to gain from the gate; measured, switching the whole sabotage off changed the points of a Hard player by +9 (plus or minus 40) over 300 matches. The walls of the player's own hill (`WallTask`) are not touched: they are worth a lot (on TREASURE 1,808 points).

## Hazards on another hill's ground (`own_ground_counters`)

The counters (BOT_TACTICS.md, "Defence") put out an enemy's fire wall with the bot's Fire Ant and defuse an enemy's bomb with its Bomber, or set it off with a worker, wherever it lies within 10 tiles of the bot's own hill or within 4 tiles of a pile's tile (the pile radius 3, plus one) that its hill reaches. They did not ask whose ground that was. A bomb hurts only the ant that steps on it, a fire wall only the ant that walks into it, and neither changes any score: a hazard in another team's base costs the bot nothing until the bot walks there. Trips into such a base cost ants (the walk crosses the other bombs of the yard) and took the Fire Ant that keeps the walls of the bot's own thief hole away from home. A team that shut its hole with fire and mined its yard had the Fire Ant and the Bomber of every other bot walking across the map to it.

Medium and Hard now ask where a hazard lies (`hazard_ground`, `src/ants_ai/tactics.cpp`). It is

- **own** within 6 tiles of the bot's hill, and on any tile that no other hill walks to for less than the bot's hill does (the walking costs of the map analysis; the ally's hill and the hill of a team that dropped out are not other hills);
- **claimed** beside a pile with food (within 4 tiles of the pile's tile) that the bot has a claim to: its walk there costs at most 170 percent of the cheapest walk of any hill, or one of its ants carries food or harvests within 4 tiles of the pile. The work does not count within 10 tiles of another team's hill (`counter_rival_yard`): there only the walking cost makes a pile the bot's, so a bot that harvests the pile beside a rival's hill does not send its Bomber into that yard;
- **foreign** everywhere else, and always on the three tiles in front of another team's thief hole and on the ring round its gate. A team that dropped out is no rival: its yard is nobody's.

The bot clears a hazard only where the old rule found it in the way and `hazard_ground` says own or claimed. A bomb that no team owns (the map's own bombs of the walled maps) is not asked where it lies (it has no yard), but the rest of the rule below holds for it too. A bot that helps its ally (Medium, Defensive style) asks the same question for the ally's hill: the ally's own ground and the piles the ally has a claim to by walking cost are answered, a third team's yard never. The rest of the rule:

- a Bomber goes for a bomb with at least 5 hit points (two blasts take 4, and the way there may cross a second bomb); a worker that sets a bomb off needs 8, as before; the Fire Ant that keeps the walls is chosen with 3 hit points and answers an enemy wall with the same 3, because a fire wall burns the ant that walks into it and does not throw it onto a second bomb (a rule of 5 for it was measured on Ghetto and cost points, so it is not made);
- a worker sets a bomb off on purpose only on the bot's own ground and never as one of the last ants (`Tactics::reserve_of`); the Bomber and the Fire Ant do not go to a hazard beside a pile, off the own ground, when only the last ants are left;
- while the walls of its own thief hole are wanted, the Fire Ant that keeps them goes for no enemy wall farther than 12 tiles from the bot's hill. The leash and the rule of the last ants hold for a hazard in the ally's yard as well (that yard is not the bot's own ground).

The numbers are in `LevelPlan` (`counter_home_radius` 6, `counter_claim_percent` 170, `counter_work_tiles` 4, `counter_rival_yard` 10, `counter_keeper_leash` 12, `counter_bomber_hp` 5). Easy keeps the old counters. `bot_arena --tune ownground=0` plays the old counters exactly (the same state hash in every match); `grhome=`, `grclaim=`, `grwork=`, `grrival=` (0: the work claim reaches everywhere), `grleash=` and `grhp=` set the numbers.

**The bench bot `turtle`** (`tools/bench_turtle.hpp`, a seat for `bot_arena` and `bot_watch`, not a bot of the game) is the standard bot of Hard with every task switched off that sends an ant out of its own part of the map, and the mines round the hill on: it takes the Bomber and Fire power-ups of its side, keeps fire walls on its three hole tiles, lays bombs five to nine tiles round its hill, harvests its nearest piles, and never clears, raids or fights. `bot_watch` counts, for every seat, the defusals begun and the fires put out on ground that lies nearer another team's hill than its own, and the own ants that were blown up there (`defuses_at`, `outs_at`, `blasts_at`, by the team whose hill is nearest).

**The intruder audit** (a report from play, 2026-12-11: an enemy Fire Ant puts out the walls of the bot's thief hole, or fires its gate in, and the bot relights or puts out the fires and never fights the ant). `bot_arena` counts per seat the enemy Fire and Bomber Ants that come within 6 tiles of the hill's box (`IntruderTally`, report format 11, `intruders`: intrusions, their ticks, the ones killed there; the counter changes nothing in a match). The bench bot `doser` (`tools/bench_doser.hpp`) takes a Fire and a Thief power-up, puts out every wall on the victim's three hole tiles, waits two tiles east of them, and raids when the hole is open. The baseline, one bench seat against one standard bot, two idle seats, the six shipped maps, seeds 1 to 6:

| against | level | ticks an intruder stays | killed in the base |
| --- | --- | --- | --- |
| doser | Easy | 10,622 (Easy lights no wall: the Fire Ant stands there all match) | 0 percent |
| doser | Medium | 2,069 | 36 percent |
| doser | Hard | 438 | 31 percent |
| saboteur | Easy | 1,035 | 2 percent |
| saboteur | Medium | 665 | 23 percent |
| saboteur | Hard | 398 | 35 percent |

`bot_arena --map shipped --seeds 1..6 --seat 0=doser --seat 1=hard --seat 2=idle --seat 3=idle` repeats a row.

**The fight of an intruder** (phase 1, every level; `LevelPlan::intruder_defence`, `--tune intruders=0|1`). An enemy ant that lights or puts out fire, or plants or defuses a bomb, within 2 tiles of the own hole or gate ring, or a Fire or Bomber Ant that stands on one of those tiles, is fought (`intruder_post`, `FightTask::start_intruder_fights`), outside the one-fire-hunt cap and its odds check, with the level's defenders and the keeper of the walls when the intruder works at the hole. The rules, as requested after play:

- It is chased out of the base and no further: pursued while it is within 6 tiles of the hill box (`in_base`, the tiles the intruder tally counts), walking or not; the fight ends when it has left (or after 1,200 ticks).
- At every look the fight weighs its chances: once its force has gathered, it goes on while the force has at least half the strength of the intruder and the enemy ants within 3 tiles of it (`Strength`); a target with 1 or 2 hit points is finished unless the ants round it outweigh the force by those odds. A fight that is called off leaves the ant alone for 300 ticks. Even odds (100 percent) called off one-on-one fights of a wounded defender and lost 49 points a match at Medium against the saboteur.
- No free hit: the keeper cannot break off its clip, so no wall of the hole is lit while an enemy works at the hole, or while an enemy Fire Ant that was seen putting one out is still in the base (unless a Thief is within 6 tiles of the raid tile), and never on a tile with an enemy ant standing within 2 tiles that carries nothing. Holding the walls for any enemy Fire Ant in the base, or for ants that walk past, left the hole open in matches of four bots (AI51.9, AI58.7).

Against the same benches, seeds 1 to 30 (180 matches a row), the bot's score per match, new minus old (standard error):

| against | Easy | Medium | Hard |
| --- | --- | --- | --- |
| doser | +0.9 (0.9) | -2.3 (5.9) | +5.5 (5.4) |
| saboteur | -10 (18) | -10 (14) | -10 (13) |

No row moves beyond its noise, and neither do kills in the base or the ticks an intruder stays: these bench bots never fight back and rarely stand still at the hole, and the doser never works against Easy, which lights no wall.

**The rival** (`tools/bench_rival.hpp`, kind `rival`): the scripts above never harvest or never fight back, a person does both. The rival is the standard bot of Hard with a style drawn per match (plain; doser, one Fire Ant puts out the victim's hole walls; fire-in, one lights the victim's gate ring; bunker, one Bomber bombs the tiles in front of its own hole), and its script's ant strikes back when struck. A script that took the team's only Fire Ant left its own hole unwalled, and the Hard bots raided nearly all it banked: it takes a second Fire Ant only. With it the rival scores like a Hard bot on the same seat. `bot_arena --map shipped --seeds 1..30 --seat 0=rival:hard --seat 1=hard --seat 2=hard --seat 3=hard --tune intruders=0|1` (180 matches): the Hard bots' score per match moves -0.5 (4.9), the rival's -18 (17), the ticks an intruder stays 218 to 204, the intruders killed in the base 4.4 to 4.7 percent. Three Hard bots against each of the other benches (aggressor, aggressor2, gang, gang2, rusher, doser, saboteur; 180 matches each) move no further than two standard errors either way.

**The breach** (phase 2, Hard: `LevelPlan::breach`, `--tune breach=0|1`; a report from play: a player bombs the tiles in front of the own thief hole and no bot raids that hill again). The raid task left a hole with no open tile alone, and the counters leave the bombs on another hill's ground alone. Now, while the bot has a Thief, the hole of the hill with the most in its box (at least `raid_min_loot`) is opened in one of two ways, by whichever ant stands nearer to it (`RaidTask::breach_team`, `breach_by_thief`; a tie goes to the Bomber):

- the Thief (6 hit points or more) steps on a bomb of the hole: the original's landing rule sets it off (docs/GAME_REVERSE_ENGINEERING.md, "Landing blocks"), the Thief loses 2 hit points, is thrown and stunned, and is ordered on at the first look at which a player could order it (the order ends the stun, as a click does), then raids the open hole (requested after play: play no different from a human);
- an own Bomber walks to a tile beside a bomb over no other bomb and defuses it: the bomb task's last job, after the bombs that harm the own economy, the ally's and a busy route.

Not when two enemy ants that could strike stand within 3 tiles of the hole. Against the rival (seeds 1 to 60, 360 matches) only its bunker matches change (66), new minus old per match:

| breach | bunker raided of | bunker's score | Hard bots' score |
| --- | --- | --- | --- |
| Bomber only | +13.6 (6.5) | -54 (23) | -7 (10) |
| Bomber or Thief | +22.0 (9.8) | -43 (23) | -23 (14) |
| Bomber or Thief, the Thief ordered on in its stun | +20.5 (7.7) | -25 (15) | -4 (7) |

The Thief's way opens the hole more often. While the Thief waited out its stun (about 52 ticks) and a hold of 120 ticks it cost the Hard bots a little of their own score; ordered on in its stun, as a player would, that cost is gone. The turtle shuts its hole with fire walls, not bombs, and plays as before: a breach of walls is not built.

### What was measured for the counters

`bot_arena` (the old counters are `--tune ownground=0`: the same state hash as the build before the change in 192 matches). Four Hard bots of the same plan play each map (seeds 1 to 60; 1 to 180 on TREASURE); the table gives the mean score of a seat with its standard error, the scores of the four seats added (new minus old, per match, with the standard error over the matches), and the seats that ended under 800 points.

| four Hard bots | matches | score of a seat, old | new | four seats added, new minus old | seats under 800, old / new |
|---|---|---|---|---|---|
| TINY | 60 | 1189 (6) | 1189 (6) | +0 (0) | 0 / 0 of 240 |
| SMALL | 60 | 974 (9) | 976 (8) | +8 (17) | 17 / 14 of 240 |
| MEDIUM | 60 | 1127 (25) | 1133 (24) | +25 (21) | 40 / 42 of 240 |
| GAUNTLET | 60 | 268 (16) | 266 (15) | -9 (24) | 227 / 231 of 240 |
| ISLANDS | 60 | 1401 (9) | 1401 (9) | +0 (0) | 0 / 0 of 240 |
| TREASURE | 180 | 1950 (19) | 2026 (16) | +303 (70) | 34 / 11 of 720 |
| Dustbin | 60 | 190 (13) | 187 (14) | -12 (57) | 234 / 232 of 240 |
| Ghetto | 60 | 763 (72) | 955 (87) | +768 (269) | 153 / 146 of 240 |
| all eight maps | 600 | 1176 (16) | 1218 (17) | +169 (36) | 705 / 676 of 2400 |

On TINY and ISLANDS every match is the same as before. Nothing got worse: the two maps that lose a little (GAUNTLET, Dustbin) are inside one standard error. Ghetto and Dustbin are two of the walled maps ([BOT_GATES.md](BOT_GATES.md)); the map's own bombs there are asked as before. Four Medium bots (60 seeds each):

| four Medium bots | matches | score of a seat, old | new | four seats added, new minus old | seats under 800, old / new |
|---|---|---|---|---|---|
| TREASURE | 60 | 1995 (25) | 2045 (21) | +201 (73) | 5 / 3 of 240 |
| SMALL | 60 | 942 (10) | 942 (10) | +0 (7) | 53 / 51 of 240 |
| MEDIUM | 60 | 1195 (13) | 1194 (13) | -4 (6) | 4 / 4 of 240 |
| all three maps | 180 | 1377 (19) | 1394 (20) | +66 (25) | 62 / 58 of 720 |

Two new seats and two old seats in one match (every arrangement of the four over the seats, TREASURE, SMALL and MEDIUM, 30 seeds each, Hard): one of the two new seats wins 0.511 (standard error 0.021; TREASURE 0.544, SMALL 0.489, MEDIUM 0.500), the four scores of a seat pair 36 (standard error 18) points higher for the new seats of the 540 matches (even is 0.500). The same with Medium bots (15 seeds each, 270 matches): 0.498 (0.030; TREASURE 0.539, SMALL 0.478, MEDIUM 0.478), 40 (18) points higher.

The bench bot `turtle` on seat 0 against three Hard bots (100 seeds a map; per bot and match; `bot_watch`):

| turtle against three Hard bots | seeds | trips into the turtle's base (defusals and fires put out, old -> new) | own ants blown up in its yard | ants lost | score of a bot | bots under 800 |
|---|---|---|---|---|---|---|
| TREASURE | 100 | 3.15 (0.22) -> 0.02 (0.01) | 2.02 (0.12) -> 2.11 (0.13) | 1.84 (0.07) -> 1.74 (0.07) | 1841 (26) -> 1988 (20) | 11 -> 0 of 300 |
| SMALL | 100 | 0.02 (0.01) -> 0.01 (0.01) | 0.11 (0.03) -> 0.08 (0.02) | 1.20 (0.06) -> 1.21 (0.05) | 1038 (8) -> 1045 (8) | 10 -> 5 of 300 |
| MEDIUM | 100 | 0.06 (0.02) -> 0.02 (0.01) | 0.31 (0.07) -> 0.21 (0.06) | 3.03 (0.09) -> 3.01 (0.09) | 1230 (21) -> 1235 (21) | 19 -> 20 of 300 |

On TREASURE the turtle's hill lies in reach of every bot and each of the three went into its base about three times a match; with the rule none does (one trip in 50 bot-matches). The ants of the bots that are blown up in the turtle's yard are as many as before: this rule does not change where they walk.

## Hits without pauses (`hit_in_clip`, `hit_follow_up`)

Players saw the Hard ants hit with long pauses, so a struck ant walked away between two blows. The engine allows no more than this: one attack order is one blow (`GAMEPLAY.md`, "Combat & Knock-back"), the attacker plays its attack clip for about 10 ticks and takes no order, the struck ant plays its hit clip for 21 to 26 ticks and cannot be attacked, and then it may walk away at once; the attacker's walk to the victim's new tile takes 17 to 19 ticks. A person who clicks again the moment his ant is free lands a blow every 28 to 30 ticks (1.4 to 1.5 s) on a standing ant, and the ant cannot get away (its clip and its own reaction are shorter than that gap); a slower attacker lets it go. The old Hard player's median gap between two blows of one ant on one victim was 45 to 51 ticks in 187 and 67 to 97 in the food game (means 71 to 116), because

- `FightTask` ordered the next blow only when the target's hit clip was over, and then paid the look (every 4 ticks), the reaction time (8 ticks, plus or minus a quarter) and the room's latency: the order was applied about 39 ticks after the blow and the blow landed 21 ticks later (`BrawlTask`, the 187 fight, never waited for the clip: it treats a struck ant as standing);
- every click paid the level's reaction time, also the click of an ant that had just struck and had its victim in front of it.

Hard now does two things, each with its own switch (both off in a plan made by hand and at Easy and Medium):

- **The next blow is ordered during the hit clip** (`LevelPlan::hit_in_clip`). An ant that struck and stands two tiles or more from the target (Chebyshev, `kInClipDistance`) is clicked at it while the target plays its clip: the walk takes 17 ticks or more, so the contact comes when the clip is over and the order is not refused. An ant that stands next to the target waits for the end of the clip, as before: its blow would be refused ("Can't do that") and it would stand in the can't-go clip. `FightTask` only. With either rule on, a refusal that comes while the target plays a hit clip, or after a blow has landed since the order, no longer ends the fight and shuns the target for 45 s (the existing rule for a target that no walk reaches): the ants of one fight come faster now and meet in the clip of one blow, and the ant is simply ordered again when it is free.
- **A follow-up click leaves sooner** (`LevelPlan::hit_follow_up`). `FightTask` and `BrawlTask` mark the next click of an ant that struck and is idle again (`Orders::attack(..., follow_up)`, `Intent::follow_up`; never the first click of an ant or of a pack that was just formed). The controller releases such a click `Profile::follow_up_reaction` ticks after the look (Hard 4 = 200 ms; Medium and Easy 0: no lane, the click waits the level's reaction time as before) instead of after the reaction delay. It is a person's repeated click on an ant that he has on a victim, and it keeps the rules of the door ([BOTS.md](BOTS.md), "How fast a bot acts"): only a `GroupAttack` is eligible, only when every ant of the click had an attack click released within `kFollowUpWindow` (200 ticks, 10 s), it costs a token like every command (3 a second and a burst of 10 at Hard: the commands released per second fell from 0.97 to 0.80 on TINY 187 and from 1.2 to 1.1 on SMALL 187, and stayed between 0.4 and 0.8 in the food game; no command expired for want of a token in 187, and at most 0.1 a seat and match did in the food game, as before), it never leaves before an older click that names one of its ants, and the newest click of an ant still wins.

**Tried and left out: finishing a wounded target.** Some fights ended with the victim alive and the last attacker standing idle within two tiles of it for 1.5 s or more (of the sequences that ended with the victim alive: 42 percent on SMALL and 37 percent on TINY 187 with the old Hard player, 19 and 28 percent with the two rules). A third rule kept a fight on a target of at most 4 (or 6) hit points up whatever the strength said, as long as a defender stood within two tiles of it, also through the target's hit clip. Played by two seats against two seats that had the two rules only (as first built, without the rule on refusals; 30 seeds, both arrangements) it changed nothing: kills per seat 0.88 and 0.88 on TINY, 1.66 and 1.66 on SMALL, 3.19 and 3.15 on MEDIUM, 3.83 and 3.80 on GAUNTLET, 2.12 and 2.07 on TREASURE (6 hit points: 0.89 and 0.88, 1.68 and 1.62, 3.09 and 3.16 on the first three), points inside the noise. The fights that end that way end because the enemy near the target is stronger, or because the victim walked off, and the cadence rules above had already cut the idle share; the rule is not in the code.

**What was measured.** Four Hard bots, 30 seeds per map, the shipped maps, the food game and 187 (TINY and SMALL), the new Hard player against the old one (`--tune hit=0`) in two ways: all four seats old and then all four new (the gaps between blows, the sequences, the refusals), and two new seats against two old seats in the same match in both arrangements (60 matches per map: kills, losses, points). The gap is the time from one blow of an ant on a victim to its next blow on the same victim (within 300 ticks), median (mean) in ticks of 50 ms:

| map | gap, old | gap, new | blows per sequence, old / new | sequences that ended with a kill, old / new |
|---|---|---|---|---|
| TINY 187 | 51 (78) | 42 (69) | 2.3 / 2.5 | 23 / 25 percent |
| SMALL 187 | 45 (71) | 40 (63) | 2.5 / 2.8 | 22 / 23 percent |
| TINY | 89 (107) | 55 (81) | 2.8 / 3.5 | 13 / 18 percent |
| SMALL | 67 (88) | 39 (52) | 3.1 / 4.7 | 10 / 23 percent |
| MEDIUM | 90 (108) | 44 (76) | 2.2 / 3.0 | 4 / 10 percent |
| GAUNTLET | 97 (115) | 62 (85) | 2.0 / 2.5 | 5 / 12 percent |
| TREASURE | 96 (116) | 49 (79) | 1.9 / 2.5 | 3 / 11 percent |
| ISLANDS | 72 (86) | 42 (52) | 2.0 / 2.0 | 12 / 16 percent |

The gap of a person who clicks at once is 28 to 30 ticks; the new Hard is at 39 to 62 (it still pays the look every 200 ms, the 4 ticks of the lane, the latency of the room and the walk; a lane of 3 ticks gave 2 to 3 ticks less). Two new seats against two old seats, per seat and match (kills new / old and the paired difference with its standard error over the matches; losses new / old): TINY 187 7.88 / 3.23 (+4.66 plus or minus 0.34; 5.2 / 5.9 lost; the new seats scored more in 57 of 60 matches), SMALL 187 8.00 / 2.82 (+5.18 plus or minus 0.40; 4.9 / 6.0 lost; 53 of 60), TINY 1.18 / 0.67 (+0.51 plus or minus 0.15), SMALL 2.12 / 1.09 (+1.03 plus or minus 0.19; 1.5 / 1.8 lost), MEDIUM 3.39 / 2.73 (+0.67 plus or minus 0.30; 3.0 / 3.2 lost), GAUNTLET 4.48 / 2.83 (+1.65 plus or minus 0.38; 3.4 / 3.9 lost), TREASURE 2.67 / 1.51 (+1.16 plus or minus 0.23; 1.9 / 2.3 lost), ISLANDS 0.78 / 0.61 (hardly any fights there). The seat's points in the food game did not fall beyond what the maps' noise allows (TINY -5 plus or minus 9, SMALL -2 plus or minus 19, MEDIUM +11 plus or minus 43, GAUNTLET +58 plus or minus 36, TREASURE +26 plus or minus 59, ISLANDS +7 plus or minus 31): an ant that hits more often kills more and loses fewer ants, and the food is not what it spends the time on. In 187 the kills are the score, and a new Hard seat beats an old one: the Hard player is clearly stronger in a fight than before, which is what the change is for. Against a scripted person (3 ants against 3 on TINY 187, 10 seeds, 4,000 ticks) the Hard ants land more blows: against a person who re-clicks every 6 ticks 26 against 12 and 1.6 kills against none, against one who runs away 24 against 17 and 1.6 kills against 0.6, against one who strikes once and runs 30 against 19 and 2.3 kills against 0.7; the person who re-clicks every 6 ticks still lands 55 blows (60 before) against the bot's 26.

Waste, per seat and match, four old seats against four new (food game): the fights that ended in the 45-second shun of their target fell from 1.0 to 0.16 on TINY, 1.05 to 0.15 on SMALL, 0.49 to 0.09 on MEDIUM, 0.44 to 0.15 on GAUNTLET and 0.68 to 0.17 on TREASURE; the "Can't go there" reactions fell 32 and 36 percent on SMALL and GAUNTLET and stayed about where they were elsewhere. "Can't do that" (an order that arrived while the victim was in a hit clip: nearly all are the second ant of one fight arriving in the clip of the first one's blow) rose: TINY 3.7 to 4.5 (+23 percent), SMALL 5.0 to 5.6 (+11), MEDIUM 2.1 to 3.4 (+65), GAUNTLET 2.1 to 2.8 (+37), TREASURE 3.9 to 4.6 (+17), and fell on ISLANDS; in 187 +7 and +12 percent. That is about one more refused order per seat in a match, and it is accepted: the refused ant plays the can't-go clip and is ordered again, kills rise and losses fall, and the budget is far from binding (nothing expired for want of a token). The limit is written per blow that landed, as the number of refused orders for each blow, and it is at most +31 percent: TINY 0.20 to 0.24 (+19), SMALL 0.25 to 0.27 (+9), MEDIUM 0.17 to 0.23 (+31), GAUNTLET 0.18 to 0.23 (+29), TREASURE 0.28 to 0.29 (+1), TINY 187 0.055 to 0.059 (+7), SMALL 187 0.080 to 0.095 (+19). The cause is the cadence itself (a victim is in a hit clip a larger share of the time, and every ant that arrives meets one): guards that were tried (the order in the clip only for the ant that struck, one order in the clip at a time for a fight, no tolerance of refusals) did not bring MEDIUM under +40 percent, and each gave back kills or the shuns on some map. If it is to be lowered, the lever is spacing the arrivals of the ants of one fight (one blow lands per clip however many arrive), which is not part of this change. The orders per match fell by a fifth in 187 (319 to 250, 329 to 266).

**ISLANDS.** The faster fights changed the matches on ISLANDS enough that in 3 of 40 seeds a bridge of the planner's went under an ant (none in the 40 before). The cause was not a fight: an ant that walks home over a bridge that has too little life left for the walk, and a carrier that the island guard holds at a bridge that goes and that the gate's click sent over it again and again; both are fixed in the bridge code (`docs/BOTS.md`, "Return"), and 140 seeds of four Hard bots now lose no ant to a bridge (`AI55.11`). The points, kills and the share of ant time standing still of the bots on ISLANDS did not move (four bots 1,401 a seat before and after, 1,868 with three, 2,802 and 2,777 for the two pairs; standing 0.61 and 0.22 before and after); the median gap between blows there went from 78 to 41 ticks.

**The struck ant.** In the scene of AI34.4 (a hurt Bomber that a worker strikes again and again, three workers near it) the Bomber is ordered at the worker as often as before (68 of 80 runs over 40 seeds and both styles; in the other 12 another task of the bot holds it, with either plan) but lands a blow itself in 29 of the 80 runs (45 before): the workers of the new Hard strike the worker 8.6 times in 440 ticks (5.5 before), keep it in its hit clip, and a click of the Bomber that comes in that clip is refused. The worker ends the scene with 1.4 hit points on average (4.5 before) and the Bomber with as many as before. The group answers a blow harder and the struck ant itself less often; AI55.9 plays the 40 seeds.

**Switches.** `bot_arena --tune hit=0` plays the old Hard player exactly (the same state hash in every match: checked on the six maps and 187, 36 matches); `hitclip=0` and `hitquick=0` take one rule out; the controller's lane belongs to the profile, so Medium and Easy seats can never use it (their matches have the same hashes as before in the food game and in 187, 180 matches). The tests are AI55 in `tests/test_ai/test_ai_hits.cpp` and their mutants `tests/data/bot_hits_mutants.json`.

## Switches and measuring

All four are in the Hard plan only (`LevelPlan::opportunity`, `reach_fights`, `idle_hunt`, `chore_worth`; `opportunity_reach` 8, `opportunity_jobs` 2, `opportunity_ticks` 240, `opportunity_still` 20, `opportunity_skip_guard`, `opportunity_harvest_d` 2). `bot_arena --tune kill=0` takes all four out and plays the old Hard player exactly (the same state hash in every match); `opp=0`, `reach=0`, `idlehunt=0`, `worth=0` take one out; `oppreach=`, `oppjobs=`, `oppticks=`, `oppstill=`, `oppguard=`, `oppharv=` set the numbers. Medium and Easy are not changed (they still send orders at enemies across water; that is the same fault, left for a later change).

`bot_watch` (`tools/bot_watch.cpp`, target `bot_watch`) plays matches like `bot_arena`, and counts per seat and per minute what the bots do badly, from outside the state: idle ants and how long, ants that do not get anywhere, orders the engine refuses, enemy ants that stood where a blow from the far side would have killed them while a free ant of the seat stood near (and whether the seat took the chance), carriers that were passed, walls and rings of fire, bombs that hit the seat's own ants. It reads the engine and the orders and never writes back. `--out FILE` writes a JSON report (the counts of every seat, per minute, and the worst scenes); `--replay FILE` counts the same over recordings. A match under watch ends on the same state hash as the same match in `bot_arena`. It also counts, for every seat, the numbers by which a player is compared with people (hitting back and helping, deaths that could have walked home, heals, Fire Ants, mines round the own hill, focus on a victim), and seats the bench bot `gang`: [BOT_PEOPLE.md](BOT_PEOPLE.md).

## What was measured

Every figure is from `bot_watch` or `bot_arena` matches of 8 minutes, the new Hard player against the old one (`kill=0`) in the same matches: four players, two of each, every arrangement of the seats (or two players, both orders); a figure is a difference with its 95 percent interval (normal approximation over the matches). "Win" is the share of matches in which the seat scores more than the best seat of the other kind (ties count a half). Maps: the 6 shipped ones; 9 community maps that the work was tuned on (water, fire walls, bombs: !!!BLOCKADES!!!, !-Midz-!, !SpY VS sPy!, Alley Ants, Ants World, Arena101, Bomb Island, CRAZY 1, ant party); 10 community maps that were first held out (!!!Bridges v4!!!, A&E, ALL IN ONE !, ANT ZONE, ARMIES OF FATE, Acid Blood, Ant's Island, Bunker, aNtS_oF_1998, anthology grid; the first version lost on them, and the rules above were made for it, so they are no longer held out); and all 534 maps of the library, one seed each, two arrangements (the last check, on maps that were mostly never looked at).

| | matches | kills per seat (old, new) | enemy ants drowned in a water chance, last damage by this seat (old, new) | win, new minus old | points, new minus old |
|---|---|---|---|---|---|
| four players, shipped maps | 576 | 1.77, 1.81 | 0.18, 0.21 | -0.007 +-0.059 | +3 +-25 |
| four players, 9 tuned maps | 648 | 2.75, 3.62 | 0.38, 0.84 | +0.034 +-0.043 | +3 +-37 |
| four players, 10 first held-out maps | 960 | 5.10, 7.12 | 1.55, 2.66 | -0.015 +-0.034 | -32 +-49 |
| four players, 534 maps of the library (the final code) | 1,068 | 2.82, 3.24 | 0.32, 0.52 | +0.013 +-0.019 | (see the text) |
| two players, shipped maps | 360 | 1.05, 0.98 | 0.08, 0.08 | -0.008 +-0.103 | -34 +-70 |
| two players, 9 tuned maps | 432 | 1.85, 2.14 | 0.19, 0.37 | +0.134 +-0.070 | +338 +-139 |
| two players, 10 first held-out maps | 320 | 4.39, 5.64 | 1.23, 1.68 | +0.062 +-0.081 | +100 +-224 |

So the player kills more (a seventh more over the library in the last run, a quarter in the review's, a third to two fifths more on the community maps), more of the enemy ants that drown do so by its last blow, and it loses fewer ants of its own (3.44 to 3.34 per seat over the library). The column "drowned" counts the enemy ants that drowned in a water chance (an enemy beside water within reach of a free ant, for a second) with this seat's team as the last to damage them; it does not say that the quick kill did it (a Combat Ant's punch or a bomb can do it too). **It is not a stronger player:** the points do not change where the whole field plays (four players) and a duel is level too. An independent run of the review with other seeds (4,404 four-player matches over the shipped maps, 20 fresh community maps, the library and the worst maps) found the win share at 0.506 +-0.011 (level), kills +24 percent (3.06 to 3.81 per seat), refused orders 22.8 to 13.2 percent, duels 49.2 of 100 on the shipped maps and 47.8 of 100 on 20 fresh community maps. The +0.134 of the table's duel row is the nine maps the work was tuned on (!!!BLOCKADES!!! and Arena101 carry it), and does not hold on fresh ones. Over the library the points of a few maps with huge negative scores decide the mean, so the win share is the figure: 147 maps went better, 160 worse and 38 equal by points, among the 345 where anyone scores. Against the Medium player the new Hard wins as the old one did: in a duel 0.583 +-0.103 (old 0.567) on the shipped maps, 0.176 +-0.099 (old 0.157) on the tuned maps, 0.308 +-0.084 (old 0.325) on the others.

**Maps that got worse.** Acid Blood (four hills on one island, two ants each, food only over the water): in the first version the new Hard scored 115 against 221 for the old one in the same matches (192 seats), and the review found the same (128 to 69). The only cause was the quick kill. Each seat has two ants, which the island play needs as crews, and the free one went from kill to kill (one seat started 6 jobs in 2,500 ticks on the same target) instead of waiting for the work. Now the last ants of a seat do not go for a kill while food lies beyond water, behind a gate or a field (`far_work`), and Acid Blood plays as the old Hard does (nobody banks anything in either: 0 points for all four seats). A few thief maps lean slightly worse in the review (DEATHTREZ -0.125 +-0.10 and -0.056 +-0.061, Differetini, Fuels war), not provably.

The first version of the quick kill (every still enemy, 8 tiles, any Combat Ant) lost: -0.077 +-0.034 on the first held-out maps and -0.027 +-0.020 over the library. The lesson is in the numbers of its jobs: of 4,600 jobs 7 in 10 ended with no blow because the enemy had only stopped for a moment, and a fifth of the ants taken for them were the economy's. The three rules of "A trip has to be worth it" and the hunting rule for food beyond water made it break even; the points of the pairs are noise at this size (a map is +-150 points with 100 matches), so nothing finer than that is claimed.

What did not improve: the share of ant time spent standing idle did not fall, it rose (37 percent to 47 percent over the library). The orders that the engine refused fell from 30.7 to 19.1 percent of all orders, the ants in the can't-go clip from 4.5 to 2.7 percent of their time and the stuck ants from 6.3 to 4.2 percent, but an ant that is no longer sent to an enemy across the water stands. Of the idle time, nearly all is on maps where nothing can be done (no food that the ants reach, no enemy they can walk to, or the last ants of a decided match): the idle time with a pile that the hill reaches on foot is 2.6 percent (old) and 3.1 percent (new) of the ant time, 63 maps over 5 percent in both, mostly maps with a pond or a gate. Those are the work of the island play and the gate goals ([BOT_GATES.md](BOT_GATES.md)), not of this change.

Two more things that did not change much. An enemy that stands beside the water within three tiles of a free own ant is still left alone about 7 times in 10 (the review: attacked 29 of 100 on the shipped maps, 27 before; 28 of 100 over the library, 17 before): the rules of "A trip has to be worth it" are deliberate, because the first version, which went for every chance, lost matches. And the fire walls: Hard builds and puts out as many as before (4.9 to 4.6 built per seat on the shipped maps); only the ring round an enemy gate is skipped when that team has no food to bank, which changes little (the ring is worth about nothing, +9 +-40 points when switched off).

## Enemy-base chase recall, active-carrier strength & retreat hysteresis (Issue #72)

Playtest analysis on `TREASURE.LVL` showed a lone Combat Ant locking onto a fleeing enemy via `GroupAttack`, chasing all the way into the enemy base after `FightTask` released the ledger without cancelling the in-flight walk, and then oscillating `move -> re-attack 6 ticks later` until death while food-carrying enemy Thieves punched it (previously ignored by `enemy_strength`):

- **Chase cancellation (`FightTask`):** Under `score_discipline && idle_swap`, `FightTask::run_fight` ends defence/offence/fire fights that pursue a non-one-shot target into an enemy base (`in_base(enemy_hill)`) without a clear strength advantage, sets `recall = true`, shuns the target for 300 ticks, and either hands defenders in enemy bases to `RetreatTask` or issues `stop()` to cancel the engine's auto-tracking `GroupAttack`.
- **Active-carrier strength (`defence.cpp`):** `enemy_strength` accepts an optional `strikers` map (`tactics_.strikers`, recorded from `Memory::hits()` under `score_discipline`) so enemy carriers that are actively `Attacking` or struck an own ant within 120 ticks count toward enemy combat strength while idle carriers remain excluded.
- **Disengage hysteresis (`RetreatTask`, `kRankFight`):** Registered at `kRankFight` immediately after `HealTask`, `RetreatTask` holds wounded (`hp <= 5`) or isolated outnumbered non-Thief ants escaping an enemy base and walks them back to the own hill (`queue` or `entrance` to heal) until safe (`>= 240` ticks and `kBaseTiles + 4` tiles clear of the enemy hill with no nearby enemy strikers, or arrived home). Holding at `kRankFight` prevents `FightTask`, `OpportunityTask`, `ContactTask`, and `FightPlanTask` from overriding the escape 6 ticks later.
- **Regression test & benchmark:** `AI62.9` in `tests/test_ai/test_ai_human_bench.cpp`; 24 rotated `bot_arena` games `standard:hard` vs `human:hard` on `TREASURE` & `SMALL` (seeds `1..6`): `12/12` on `TREASURE` (`+939` avg score), `7/12` on `SMALL` (`+152` avg score), `24/24` replay-verified.
- **Related HUD pointer QoL (`src/ants_app/hud_input.cpp`):** Deliberate quality-of-life departure from the 1998 pointer-tile hill check in the narrow hitbox overlap band: when an enemy ant stands off the hill immediately adjacent to an own or enemy hill (e.g. directly left or south of own hill), clicking the pixels of its hitbox overlapping the adjacent hill tile now shows `CursorType::Attack` instead of `CursorType::Move`, while own/allied ants overlapping the own hill edge still leave the hill clickable as `Move` (banking) and ants actually standing on a hill tile still resolve as `Move` (`tests/test_app/test_pointer_model.cpp`).

## Round 3 tactical discipline (`r3_tactics`, Issue #81)

Live replay diagnostics from Round 2 playtesting on `TREASURE.LVL` (`ants-TREASURE-20261215-135505.antsrep`) revealed six tactical gaps on Hard  -  all implemented cleanly under `LevelPlan::r3_tactics` (Hard-only, cleared in `without_score_batch()` so legacy `score_batch=0` fixtures stay bit-identical):

1. **Multi-ant chase leash & base-guard strength (`FightTask`, `defence.cpp`):** `base_guard_strength()` counts food-carrying defenders standing inside their own base (`in_base`), and `FightTask::run_fight` tracks `prev_target_hill_d` to abort & recall any pursuing pack (not just isolated ants) being baited by a fleeing runner into the enemy hill perimeter unless landing an adjacent one-blow kill or holding a decisive breach odds margin (`110%` assault / `150%` defence vs `base_guard_strength`).
2. **Full-HP gate & pre-sabotage healing (`SabotageTask`):** Wounded Fire Ants (`hp < 10`) are never sent across the map for offensive sabotage  -  when the own hill is enterable and unsealed, `SabotageTask` routes the Fire Ant home into `healing_` until `hp == 10` before launching (`heals_started()`). When the home hill is unenterable/sealed, sabotage requires `hp >= 8`.
3. **Protect-the-lead score-lead discipline (`tactics.cpp`, `SabotageTask`, `HarassTask`, `FightTask`):** `standing_of()` computes `lead`, `lead_pct`, and `lead_tier` (`0` normal, `1` comfortable lead past opening, `2` commanding lead). At tier 1, lone sabotage requires Combat escorts, `HarassTask` avoids enemy bases and far-half targets, and assaults/skirmishes demand `+30%` higher odds; at tier 2, offensive sabotage/harass/assaults pause to lock down the lead while keeping aggressive pressure when tied, behind, or early game.
4. **Vulnerable special-cast threat guard (`standard_tasks_shared.hpp`, `WallTask`, `SabotageTask`, `BombTask`, `MineTask`, `IslandTask`, `FlowerLinkTask`):** Before starting any interruptible cast (`Fire` ignite/extinguish, `Bomber` plant/defuse, or land-side `Swimmer` bridge dig), `cast_threatened()` checks both caster tile and target tile against nearby enemies in actionable melee states (`Idle`, `GuardIdle`, `Walking`, `Attacking`, `CantGo`). Underwater `Swimmer` bridge digging (`kTerrainWater`) is invulnerable to melee and is **never** blocked.
5. **Sealed-in activity (`StandardBot`, `MineTask`, `FightTask`):** `tactics_.sealed_in` flags when the own hill is fire-sealed; `MineTask` keeps Bombers laying defensive home mines around the sealed base even at zero surplus, low ant count (`<= 2`), or before `mine_home_after`, and `FightTask::start_intruder_fights` engages walking enemy Fire/Thief ants inside the sealed base.
6. **Self-defence under reserve, stun-cancel & HUD-parity mud humping (`FightTask`, `RetreatTask`, `defence.cpp`, `standard_tasks_shared.hpp`):** Struck ants at the last-ant reserve (`<= reserve_of`) and struck `wall_keeper` Fire Ants now self-defend or sidestep away from water (`water_push_danger` / `safe_escape_tile`), cancel `UnitState::Stunned` (action 3, accepted by `can_take_user_order`) immediately instead of waiting out the stun, and execute rhythmic `Orders::chain` mud-humping (100% HUD-parity `GroupMove` clicks, saving 10.5%-18.8% across mud) in `RetreatTask`.
- **Regression tests & benchmark:** `AI62.10`-`AI62.15` in `tests/test_ai/test_ai_human_bench.cpp`; 24 rotated `bot_arena` games `standard:hard` vs `human:hard` on `TREASURE` & `SMALL` (seeds `1..6`): `19/24` wins, `12/12` on `TREASURE` (`2,982` avg score, `+334` pts/game over Round 2 baseline `2,648`), `7/12` on `SMALL` (`1,825` vs `1,729` avg), can't-go reactions `-28.3%` (`495 -> 355`), refused orders `-22.2%` (`99 -> 77`, `3.3` per 1,000), `24/24` replay-verified with `0` filtered / `0` rejected orders.

## Hard Round 5 (issue #142)

Hard enables `r5_tactics`. Compare seats with `standard+r5=1:hard` and `standard+r5=0:hard`. Easy, Medium and `without_score_batch()` leave it off.

- Survival runs first, below gate objectives and above combat. Critical ants return from any reachable distance. At 3 HP they return within 18 steps or under pressure. Near home, Fire and Combat ants top up through 6 HP and Bombers and Thieves through 4 HP. The final order check protects 1 HP ants and blocks specials through 3 HP.
- Landing checks try the engine's five directions and account for water, fire blasts and a Fire Ant's six-tick recovery on fire. A stunned ant can counter immediately or sidestep. Outside home, fight odds count defenders within six tiles. Outnumbered leaders regroup with backups.
- A lit gate or a Fire Ant threatening the gate ring takes priority over distant work and decoy chases. Repeated attack clicks retain pursuit progress. Temporary Thief interception leaves room for three walls. Egg spending is counted when incubation starts.
- Beyond six tiles, cast checks compare the clip plus six ticks of margin with the earliest enemy contact at the approach tile. Within six tiles they include terrain travel and cancel unsafe walk-ins for 24 ticks. A clip already in progress runs to completion. Saboteurs need spare Fire ants and escorts against a defended base. Unsupported Bombers avoid occupied enemy bases.
- During an active siege, one free Combat Ant or Worker with at least 6 HP can step onto an open gate-ring tile to deny ignition, even when the caster stands on fire. The bot checks knockback from the proposed tile, leaves the east thief-hole walls clear and respects survival orders. A safe blocker stays on its tile while a caster threatens it within two steps. Attacks and Thief interception take priority at every look.
- Replacement hatching requires a score of 400 solo or 800 allied, with a 400-tick cooldown and three-click cap. The arena-only `predator:hard` exercises focus attacks, paired Fire pressure and successive Thief raids. AI62.17 and AI62.19 through AI62.26 cover these decisions.

The first rotated comparison against `standard+r5=0:hard` exposed a wasted trip on TREASURE. Escorts could leave before the caster had any safe ignition. Checking for a viable cast before recruiting and releasing the group when no target remains improved the mean TREASURE margin from -311.67 to +54.17 points. The rerun still lost eight of twelve games there. Across TREASURE, SMALL and ISLANDS the result was 18-18. Against Human and Predator on the first two maps, Hard won 18 and 20 of 24 respectively, with one draw against Human. All 84 full games replayed successfully (seeds 1-6, both seat orders, four threads).

AI25.8 now runs both TREASURE diagonals. Widening the search did not produce safe mines on seats 0/2, and allowing mines in carrier lanes risked blocking food deliveries. With the route filter intact, seats 1/3 planted 65 mines across eight games. The test requires at least eight mines across 16 games and checks hunts and banking on each diagonal. AI58.17 keeps the ferry on for ISLANDS seed 1 and turns it off for seed 10 so the guard has a stranded load to release. Both seeds check the 600-tick rule on and off and replay both games. The Release run passed 721 AI cases, 23 worker cases, 25 match-report cases and 191 arena self-checks.

### Round 5b replay follow-up (PR #169)

The TREASURE playtest exposed a conflict between protecting the gate and contesting the east hole. Hard now answers hole raids even with only a keeper and a Combat Ant left. Non-fighting Thieves at the hole no longer inflate the escort's strength. A nearby Thief suppresses passive fire refuge. A Fire Ant can still harvest locally under pressure, and a distant trip is stopped only after an observed step away from home. A sidestep keeps its claim for 24 ticks while the pursuer remains within three tiles.

Hard skips offensive pile mining in the last 3,000 ticks while food remains. In the last 5,400 ticks or beyond 24 tiles from home, it requires enemy activity within ten tiles of the pile unless the pile is within 22 tiles of home. A bounded flood fill rejects mine placements that leave an approach in a pocket of fewer than four tiles. AI62.26 through AI62.30 cover the gate, raids, mining, long casts, escape and harvest orders.

All 84 full matches passed replay checks with seeds 1-6, rotated seats and four threads. Results are Hard wins, losses and draws. Margins are mean points per game.

| Opponent | TREASURE | SMALL | ISLANDS | Total | Margin |
| --- | --- | --- | --- | --- | ---: |
| Human Hard | 11-1-0 | 9-2-1 | N/A | 20-3-1 | +347.29 |
| Predator Hard | 9-3-0 | 10-2-0 | N/A | 19-5-0 | +366.88 |
| Hard with `r5=0` | 5-7-0 | 9-3-0 | 6-6-0 | 20-16-0 | +14.31 |

Three historical comparisons use the pre-Round-5 plan on both sides, with their original seeds and thresholds. AI22.10 measured 354 versus 398 refused orders with the older movement fixes on and off. With Round 5 enabled the counts were 317 versus 330, below the required 10% improvement. AI25.8 saw no gate hunts on one diagonal with Round 5 enabled. Its gate-hunt counter excludes direct intrusion responses. The isolated comparison recorded 56 and 60 hunts and 200 mines across both diagonals. AI62.27 checks the actual Hard attack orders at the hole. AI58.7 isolates the original Fire Hat bridge comparison after the combined plan fell below three return tiles. AI53.10 now checks the shipped Hard seats in the arena on TREASURE seeds 1 and 6. The island fixture disables idle tactics and failed the 2,000-tick wall check on seed 1, while the full plan completed all three walls for all four seats on both seeds.

The rotated comparison still lost TREASURE by 52.92 points per game. A separate replay check of Human seed 6 on TREASURE traced a long movement loop to a Combat Ant receiving 90 moves from (22,33) to (22,30).

Release verification with warnings as errors passed all 725 AI cases (394 + 331), 23 worker cases, 31 history details, 37 death history, 48 replay app, 25 match report and 191 arena self-checks. Clang passed conversion, sign-conversion, shadow and overlength-string checks across the changed C++ translation units.
