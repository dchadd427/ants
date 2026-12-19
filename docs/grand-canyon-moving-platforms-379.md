# Grand Canyon ? #379

Pick GRANDCANYON.LVL in Play Offline or launch with `--canyon-demo`. Green and Blue start on the west mesa, Red and Black on the east. Each bank has a flower and six food piles. Move onto a stopped deck, grab its pizza or fight for the crossing, then order a move ashore at the next stop. A fall into the river gorge is fatal.

## Simulation

The classic level carries its identity in the 44 ? 36 dimensions and Grand Canyon description so loading the same bytes from a replay also builds the canyon. The banks stay at 720 and the channel at 0. Three 4 × 3 decks (#400) run on rows 7, 17 and 27. Each waits 80 ticks and travels 112 ticks, with departures spaced one third of a cycle apart. Each deck carries a four-bite pizza worth 50 points a bite on the middle deck and 30 on the others. The usual no-food rule applies in 187.

Position uses integer 1/256 tiles. The grid overlays the nearest deck cells on the permanent elevation field. At cell crossings the simulation moves occupants, orders and food anchors together. The renderer applies the remainder to the deck and its contents, and picking subtracts it before resolving a target. Only canyon matches add platform state to the hash.

## Verification

- Check the map with `lvl_tool check assets/maps/GRANDCANYON.LVL --new-map`.
- Run `test_moving_platform` for crossing, harvest, combat, deterministic hashes, bot activity and reset. Run `test_pointer_model` for edge and rider picking.
- Use `hyperrealism_preview --mode canyon379` with the playtest models and photo pack to capture both views. The preview stages extra ants on the decks and banks.

## Review notes

The first proof revealed that cutting only the water-bed pass left the dry terrain covering the gorge. Both now use the same cutout. The banks have separate rock geometry so their tops stay flat through the last walkable pixel. No terrain texture is rebuilt for a deck step.

The camera pan smoke test exposed two independent causes of shadow refreshes. The light projection now covers the diagonal of the padded view. The stationary pan fixture excludes animated cola and meat, which changed the caster hash even without simulation movement. The full sweep still uses the complete map. Use the standard model pack for the regression suites. The larger playtest pack has different eyelid data and exceeds the WebGL memory fixture.
