# Interactive Tutorial

The offline 3D **Interactive Tutorial** teaches new and returning players core controls, special-ant multi-tile painting, team pings, and classic 1998 high-level techniques on `assets/tutorial/TUTORIAL.LVL`. It runs locally through the standard `SimulationEngine` and `HUD` with zero network calls and zero changes to normal match rules.

## Launching

- **Start Menu / Lobby:** Select **Interactive Tutorial** (below **Single Player** on desktop, or from the lobby tutorial banner).
- **Command Line:** Run `ants --tutorial` (mutually exclusive with `--host`, `--join`, `--replay`, `--bot`, `--start-menu`, `--alone`, and `--play`; see [`COMMAND_LINE.md`](COMMAND_LINE.md)).

## Curriculum

### Basic Track (9 Lessons)

1. **Select & Move:** Single selection, movement waypoints, and `Left-Drag` marquee selection.
2. **Food, Hatch & Heal:** Food harvesting, anthill Rally Point & Base Queue placement, egg hatching, and anthill healing (plus 1-HP auto-return behavior).
3. **Pick Up Power-Ups:** Morphing a Worker into a Combat Ant.
4. **Combat & Dropped Food:** 4-tile pier knockback drown KO and retrieving a dropped 50-point lunchbox.
5. **Bomber Ant:**
   - Single `Right-Click` to plant a bomb on open ground.
   - `Left-Click` or `Right-Click` with a lone Bomber to safely defuse an enemy bomb.
   - **Multi-Tile Bomb Painting:** Hold **`Right-Click & Drag`** to paint a freehand bomb path or **`Shift + Right-Drag`** for a filled 2x2 bomb box (plus **`Ctrl + Right-Click/Drag`** to add/erase tiles and **`Ctrl + Left-Click`** to promote a planned tile next).
6. **Fire Ant:**
   - Single `Right-Click` to ignite a blocking firewall.
   - Single `Right-Click` on a flame to extinguish it.
   - **Multi-Tile Firewall Painting:** Hold **`Right-Click & Drag`** across multiple tiles to paint a firewall line (or **`Shift + Right-Drag`** for a filled box; **`Right-Drag`** over existing flames extinguishes multiple flames too, and **`Ctrl + Right-Click/Drag`** / **`Ctrl + Left-Click`** edit or promote tiles).
7. **Swimmer Rescue:**
   - Swim across water to the island.
   - Single `Right-Click` on water to build a rescue bridge.
   - `Left-Drag` to select and evacuate stranded Workers across the bridge.
   - Single `Right-Click` on a bridge to demolish it behind them.
   - **Multi-Tile Bridge Painting:** Hold **`Right-Click & Drag`** across the 2-tile North water channel (or **`Shift + Right-Drag`** / **`Ctrl + Right-Click/Drag`**) to queue a multi-tile bridge; Swimmers automatically build shore-first across deeper water.
8. **Thief Heist:** Infiltrating the Red anthill bottlecap and banking stolen food.
9. **Teammate Pings:** Sending **Danger**, **Assist**, and **Attack** pings via the 5-way team ping wheel (`Alt + Click` or custom Quick Ping hotkey).

### Advanced Tech Track (8 Pro 1998 Drills)

1. **Walk Over Power-Ups:** Chaining mid-step clicks across 3 mud power-ups without morphing.
2. **Stand On Power-Up:** Locking a power-up tile via an unreachable `"Can't go there."` click.
3. **Guide Ants to Eat:** 3v3 doorstep-guiding race against guided Blue to 300 points.
4. **Lunchbox Duplication:** Lining up 4 adjacent Workers to harvest one lunchbox simultaneously.
5. **Islands Bomb-Jump:** `Shift + Left-Drag` group-of-1 self-bomb jumps across water with food round-trip and 20% dud recovery.
6. **2v1 Worker Ping-Pong:** Strict 10-hit alternating opposing regular-Worker volley KO.
7. **Mud Humping:** Alternating two-tile clicks with a Thief to outpace a fleeing Worker through mud.
8. **Fire In Enemy Base:** Sealing all 8 gate-ring tiles (including the SW diagonal) around Red's anthill.

### Free-Practice Sandbox & 187 Practice

- **Free-Practice Sandbox:** Spawns all 6 ant classes plus an auto-healing Red practice dummy and active props across every zone.
- **187 Fight vs Easy Bots:** One-click offline 187 skirmish on `TINY.LVL` against Easy bots directly from the graduation bar or lesson drawer.

## Multi-Tile Painting Detection & Soft-Lock Safety

During the multi-tile painting steps in Lessons 5, 6, and 7, `Application::update_tutorial()` forwards live `HUD::special_paint()` and `HUD::special_queue()` telemetry into `TutorialDirector` via `TutorialSelectionView`:

- Actively painting (`Right-Drag` or `Shift + Right-Drag`) hides the animated tile-paint drag guide so the real tile preview overlay stays unobstructed.
- Committing 2+ tiles into `GroupSpecialQueue` (via drag-paint, filled box, or modifier queueing) latches multi-tile recognition, chimes, and updates the Coach Bar with live modifier tips (`Ctrl + Right-Click/Drag` to add/erase, `Ctrl + Left-Click` to promote).
- If a player places a single tile without multi-tile paint, the Coach Bar posts a gentle reminder toast to hold right-click or use modifiers, while still allowing clean completion once the required tiles are placed so players can never soft-lock.

## Implementation & Tests

- Map coordinates & generator: `include/ants_app/tutorial_map_layout.hpp`, `tools/gen_tutorial_map.cpp`, `assets/tutorial/TUTORIAL.LVL`.
- Headless state machine & Coach Card overlay: `include/ants_app/tutorial_mode.hpp`, `src/ants_app/tutorial_mode.cpp`, `src/ants_app/tutorial_mode_snapshot.cpp`, `src/ants_app/tutorial_mode_advanced.cpp`, `src/ants_app/tutorial_overlay_3d.cpp`, `src/ants_app/application_tutorial.cpp`.
- Automated coverage: `tests/test_sim/test_tutorial_hooks.cpp` and `tests/test_app/test_tutorial.cpp` (including end-to-end `HUD -> SimulationEngine -> TutorialDirector` multi-tile paint integration).
