# The Hard bot's guards against four playtest blunders

Part of [Bots (computer players)](BOTS.md). The code is `include/ants_ai/tactics_guards.hpp` and `src/ants_ai/tactics_guards.cpp`; the tests are `AI66.1` to `AI66.6` in `tests/test_ai/test_ai_guards.cpp`; the mutants are `tests/data/bot_guards_mutants.json`.

All four guards are part of Hard's `r5_tactics` (the [Round 5 batch](BOT_FIGHT.md#hard-round-5-issue-142)); Easy and Medium are not changed. Every guard reads the bot's view and the map's analysis only and is deterministic (fixed iteration orders, no randomness), so replays stay the same.

## Pockets: a Bomber that seals itself in (#455)

**The blunder.** On TREASURE a Hard Bomber walked into the dead-end alcove at the top of the map and laid a mine in its only doorway, from the inside. The old check (`traps_tile` in `standard_tasks_build.cpp`) only refused a mine that left the Bomber's side with fewer than four open tiles, and looked at the four straight sides only; the alcove has about 35 tiles, so the Bomber sealed itself in for the rest of the match.

**The guard.** `seals_pocket` treats the planned mine as solid and walks the region of every one of the eight tiles round it (a bounded flood fill: at most 10 tiles from the mine, at most 160 tiles in all). A side is shut when its region is closed (it reaches neither the own hill's doorstep, within 3 tiles of the entrance, nor the edge of the window, nor 160 tiles) and the mine cut it off from more ground than it has (a room that is closed with or without the mine is not the mine's doing). A region of fewer than four tiles is shut as before. Every candidate filter of `MineTask` (piles, islands, gates, home, raids) and the last check before the order (the side the Bomber actually stands on) use it; the walk runs last in each filter because it is the costliest test.

**The cost.** A first version walked the region of each of the eight sides on its own, for every candidate tile, and raised a Hard look on SMALL, GAUNTLET and ISLANDS to 2 to 10 ms (`AI13.1`'s bound is 5 ms; 17 ms on a loaded Windows machine). `seals_any_side` (the candidate filters) now does two things, and gives the same answers as eight `seals_pocket` calls (`AI66.1` checks that for every tile round the alcove, with and without the shortcut):

- **No walk where the mine splits nothing.** `PocketGround` searches from candidate tiles only. It stops once it proves the region is large enough or reaches a tile with that proof. The cache resets each look, and the bot skips candidate collection when no Bomber can take the job. When the mine's ground sides all touch each other round it, the mine splits nothing: every side keeps its region, less the mine's tile. A closed walk has fewer than `kPocketCap` tiles, so in a region of more than `kPocketCap + 1` tiles no side can be shut and no walk is needed. On a connected island of 5 to 159 tiles, taking away one tile still leaves four or more. Restoring the tile cannot reach the 160-tile cutoff. The shortcut excludes the home exit, and only candidates that can enter the ranked shortlist need this check.
- **Shared walks.** Otherwise the eight walks share what they found: every tile's ground is looked up once, and a side in a region that an earlier side already found open is not walked again (the region is the same, so is the answer).

Measured with GCC 13 (WSL, Release, `AI13.1`, one sample each), Hard's look in µs (`main` / first version / now): SMALL 154 / 2,490 / 175, GAUNTLET 231 / 1,918 / 275, ISLANDS 147 / 10,067 / 437, TREASURE 189 / 207 / 91.

**The way out.** If a Bomber is boxed in anyway (a mine laid before the guard saw the pocket, a wall that changed), `MineTask::untrap` checks at most once every 30 ticks: a Bomber that stands still in a closed region with an own bomb at its edge whose removal opens the way out (`untrap_bomb`, the nearest such bomb) is given a special order onto that bomb (a defuse). The job is given up after 400 ticks; `MineTask::untraps()` counts the defuses that got a Bomber out.

## Solo charges (#456)

**The blunder.** Hard bots sent single ants, one after another, at an enemy group, and lost each of them.

**The guard.** After every task has spoken, `solo_charge_veto` (called in `StandardBot::think` after the survival veto) goes through the attack orders of the look and drops every attacker for which `solo_charge` holds:

- two or more enemies stand within 3 tiles of the target (a target that falls at the attacker's first blow is not counted, nor a carrier),
- they outnumber the attacker together with its support: the ants sent with it in the same order that are no further from the target than it is plus 4, the other own ants within 4 tiles of the target and the ally's ants within 4 tiles,
- and the enemy's fighting strength (hit points, a Combat Ant's counted double) is at least 1.25 times the support's.

It never drops an ant that already stands beside its target (it is in the fight), a fight within 8 tiles of the own hill (the defence of the hill), the survival task's lethal finishes, or an attack of a task that weighs the odds near its target itself against a number of its plan: the hunts and the skirmish (`FightTask`, `hunt_odds_percent` and the rest), the harassment squad (`harass_odds_percent`) and the strike (`strike_odds_percent`). Their numbers are tuned and a plan may take worse odds on purpose (Hard's aggressive squad goes at even odds, `AI11.9`; `AI12.1` and `AI20.5` pin plans that take any odds); a first version of the veto that overrode them broke those decisions. So the veto catches the attacks of the tasks that never look at the force round the target (the contact jobs, the quick kill, the fight plan, the brawl and the rest). An attacker that is dropped while it walks within 6 tiles of the target is stopped, so it waits where its friends can join it. `StandardBot::solo_charges_dropped()` counts the drops.

## The door: a critically hurt ant stuck in the queue (#457)

**The blunder.** A Hard ant with 1 to 3 hit points walked home to heal and stood beside the entrance for a long time: every entrance click of the gate guiding (for the carriers) claims the entrance, and the engine's waiting ring lets nobody in while another own ant heads for it, so the hurt ant never got its turn.

**The guard.** Three parts, all for an own ant with at most 3 hit points (`kDoorHp`):

- The gate guiding (`GateTask`, `Params::door_yield`, on with `r5_tactics`) holds its next entrance click while such an ant, not a carrier, not already on the entrance or in its enter clip, stands within 4 tiles of the entrance (`door_wanted`).
- The heal task (`HealTask`) clicks such an ant onto the entrance when it stands idle on the mound beside it (before, an ant on the mound was left to go in by itself).
- The survival task clicks such an ant at the doorstep in again after 24 ticks even while it moves (before: 80), because it may be waiting at the ring for a door that is free now.

## Hatches that do not pay (#460)

**The blunder.** A Hard bot in the lead lost one ant and hatched a replacement at once: the hatch costs 200 points, and late in a match a newborn cannot bank them back, so the reflex cost the lead.

**The guard.** `hatch_case` reads the seat's score, the best score of a team that is no ally, the seat's ants and the rival ants, the ticks left and the food left in the piles the seat walks to. `hatch_return` is the lesser of what the time left lets a newborn carry (one point per 40 ticks after a 600-tick start) and its share of the food left (shared with every ant on the field). `hatch_pays` needs that return to exceed 200; a seat in the lead with three ants or more never hatches, and one with fewer only when it stays in the lead after paying 200. Hard's hatch (`HatchTask`) weighs every wanted hatch this way, and when one is turned down it weighs it again 150 ticks later (`HatchTask::hatches_declined()` counts the refusals). The emergency hatch of a near-wiped seat is refused too when the newborn cannot earn its 200 points back. `AI62.25` pinned the old reflex (a Hard seat 400 points ahead with three ants hatched at once); it now checks both sides: behind with food left the seat hatches once, in the lead it does not and counts a refusal.

## What was measured

See the pull request for the arena runs of this change (Hard against Medium and the Hard bot with and without `r5_tactics`, several maps and seeds).
