# Ctrl+1 - Ctrl+4 emotes and taunts (Issue #422)

**TL;DR.** `Ctrl+1` wave, `Ctrl+2` victory cheer, `Ctrl+3` class taunt, `Ctrl+4` silly dance. They act on the selected, idle ants of the local player, are seen by every player and spectator of the match, never change how the match plays, and end the instant the ant gets an order, is hit or moves.

## Keys

| Key | Emote | Body motion & 3D VFX | Cue sound |
|---|---|---|---|
| `Ctrl+1` | Wave / greet | rears up with raised waving arms, head tilts side to side, small bounces + warm gold halo | the ant's class "ready" voice |
| `Ctrl+2` | Victory cheer | two big celebratory jumps, crouch before, stretch in the air, a twist each + white-gold starburst | power-up chime |
| `Ctrl+3` | Class taunt | **Fire:** holds bare hand out front with a flickering flame dancing off his fingertip. **Bomber:** draws cup-bomb out front with sizzling fuse sparks and gunpowder smoke puffs. **Combat:** hulking double-bicep & chest-beat flex with crisp metallic impact glints and brawler ground ring. **Thief:** sneaky come-at-me beckon with mischievous gold-crumb sparkles. **Swimmer:** blows an arcing fountain jet of water bubbles & mist out of his snorkel + flipper splash tap. **Worker:** plucky mandible/antenna salute starbursts + energetic golden sparkle hop | the ant's class "attack" voice |
| `Ctrl+4` | Silly dance | side-to-side boogie, head bob, one full spin at the end + party-pink halo | score jingle |

A gold / white / red / pink halo with orbiting flash-stars floats over every emoting ant, so an emote reads from the tactical height as well as in the close-up zoom.

The keys are fixed: they cannot be rebound and no rebindable action can take them (`is_allowed_hotkey_chord`). The Controls tab lists them under the rebindable rows, and [`CONTROLS.md`](CONTROLS.md) has them in the hotkey table. In a recording they do nothing, and the plain `1` - `4` keys still choose the seat to follow (Shift+`1` - `4` the vision seat); with Ctrl held the replay ignores the digits.

## Rules (gameplay safety)

- Only the local player's **idle** ants take part (state Idle or Guard-idle, no walk; an idle swimmer afloat counts). An ant that walks, fights, carries out an ability, builds, eats, swims on or drowns is left out and never queued behind anything.
- It is **cosmetic**: no rule of the game reads it, and it is **not part of the state hash**, so it can never desync or change a result (`test_emotes_422` runs three engines, with and without emotes, and compares the hash every tick).
- It **ends at once**: a group move / attack / special, a Stop, a hit (lower hp), or any other change out of idle ends it. A command ends it in the same call (before the order is even carried out), so the ant behaves exactly as if there had been no emote, tick for tick.
- **Throttle**: a fresh press only (key repeat is ignored), the HUD sends at most one emote command per 0.4 s, and the simulation gives each ant a 0.4 s (8 tick) cooldown after it starts one. One command makes one cue sound, never a choir for a big selection.

Lengths: wave 1.8 s, cheer 1.5 s, taunt 2.0 s, dance 3.0 s.

## Where it lives

| Layer | Change |
|---|---|
| `ants_sim` | `include/ants_sim/emote.hpp` (kinds, lengths, cooldown); `CommandType::Emote = 13` (`Drop` stays 12, `Last = Emote`), the kind rides in `other_player`, the ants in the ordinary ant list (`has_ant_list`), a client command; `AntUnit` emote fields; `SimulationEngine::start_emote` / `cancel_emote` and a per-tick `tick_emotes`; `AntSnapshot::emote_kind` / `emote_elapsed_ticks`; the cue goes out as an ordinary audio event |
| `ants_net` / `ants_replay` | no new message: the command takes the existing command path (sequencer budget, vetting of the ant list, turns, recorder). A recording names it "emote" |
| `ants_app` | `HUD::emote_selected` and the `Ctrl+1..4` handler in `hud_keys.cpp`; `SceneAnt` carries the emote; `render3d/emote_pose_3d.hpp` (pure pose functions: yaw, pitch, roll, hop, squash-and-stretch per kind and ant class); `units_3d.cpp` applies it to the ant instance and keeps the shadow cache honest; `vfx_3d_collect.cpp` draws the halo and stars |

Compatibility: the wire layout of a command is unchanged (a new type number only), so recordings made before this change play as they were. A build that does not know type 13 refuses the command, so mixed old/new builds in one room should not be used; the protocol number was not bumped because nothing about the simulation's state or hash changed. Decide at release whether the next protocol bump should carry it.

## Tests

`test_emotes_422` (wire form, all four kinds on all six classes, expiry on the exact tick, hash neutrality, cancel by move / attack / ability / stop / damage with a tick-for-tick comparison against an engine that never emoted, cooldown, ownership, validation, HUD key dispatch incl. keypad digits, repeat, throttle, modifiers and no clash with any default hotkey, the procedural pose per class, the 3D cue), plus the existing `test_pointer_model`, `test_vfx_3d`, `test_scene_list`, `test_gl3d_smoke`, `test_slope_speed`, `test_app_integration` suites.

## Not done / limits

- The native SDL_GPU 3D path (`Gpu3DWorldRenderer`) draws ants from its own pose code and does not play the body motion yet; the sim, sound and the OpenGL 3D renderer do. The classic 2D renderer shows no emote (there is no art for it); the sound still plays.
- The pose signs (lean back vs forward) were tuned by eye on the stocky Combat Ant pack and the studio pack; other model packs with a different rest pose may want the amplitudes retuned in `emote_pose_3d.hpp`.
