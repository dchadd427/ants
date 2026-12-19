# Larger Grand Canyon platforms (#400)

TL;DR: each Grand Canyon deck is now 4 x 3 tiles (was 3 x 2) and carries a four-bite pizza as its centerpiece, so four or five ants can ride, eat and brawl on one deck. Classic maps are untouched.

## What changed

- **Deck size.** `MovingPlatform` is 4 wide and 3 deep. The east berth moved from column 24 to 23, so the deck ends flush with the east rim (x = 27) just as it starts flush with the west rim (x = 17). The crossing is one column shorter and the timings (80 tick dwell, 112 tick travel) are unchanged.
- **Centerpiece food.** The per-deck lunchbox is replaced by a pizza (tiles `fdpizz1` to `fdpizz4`, four bites). Its 2x2 footprint covers the middle of the deck, anchored at (column + 2, row + 1), which leaves eight free tiles around it. The center deck pays 50 points per bite and the outer decks 30. The map's tile dictionary does not name the pizza stages, so the canyon setup marks them loaded. The pizza moves with the deck like the old cargo.
- **Rendering.** The deck mesh (planks, underside, rails, rivets, crossbeams), the river-bed shadow cutout and the dock pier plates are widened to match. Picking, hover and deck projection use `MovingPlatform::contains`, so they follow the new footprint with no extra code.
- **Rim clearance.** Bank rows 7-9, 17-19 and 27-29 all sit at column 17, so a deck never overlaps either rim at any point of its travel.
- **Edge safety.** Unchanged. Only deck tiles are walkable, so ants cannot walk off the edge. A knockback that lands outside the deck starts the canyon fall.
- **Classic maps.** Platforms only exist when `Grid::canyon()` is set, so `ISLANDS.LVL` and `SMALL.LVL` stay flat (#405).

## Verification

- `test_moving_platform`: lock-step hashes, boarding and carrying, pizza kept through the crossing, harvest in transit, knock-off from the deck edge and the cliff, bots, a sweep of every lane and tick proving the deck never touches either rim, and five riders seated around the pizza.
- `test_pointer_model` now also picks a rider at the new right-hand tile.
- Also run `test_slope_speed`, `test_gl3d_smoke`, `test_vfx_3d`, `test_scene_list`, `test_app_integration` and `lvl_tool check assets/maps/GRANDCANYON.LVL --new-map`.
