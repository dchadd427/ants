'use strict';

// Makes tests/data/elevation_sidecar/mm_fixture.elev.json: a real Map Maker sidecar, drawn with the Map Maker's own controller
// (web/front/mapmaker_elevation.js) exactly as a person would (tiers, a slate ramp, a cliff block and the four deck presets), for a 24 x 44 map.
// The C++ test test_elevation_sidecar reads it next to a blank 24 x 44 map. `node tests/scripts/gen_elevation_sidecar_fixture.js` rewrites the file,
// `--check` fails when the committed file is not what the Map Maker makes (electron-client/tests/mapmaker_elevation.test.js runs that check).

const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..', '..');
const E = require(path.join(ROOT, 'web', 'front', 'mapmaker_elevation.js'));
const OUT = path.join(ROOT, 'tests', 'data', 'elevation_sidecar', 'mm_fixture.elev.json');

const ROWS = 24, COLUMNS = 44;

function build() {
  const model = E.createModel(ROWS, COLUMNS);
  const history = E.createHistory(model);
  const ctl = E.createController(model, history);
  const must = (r) => { if (r.message && !r.changed && /(not|must|cannot|refus|least)/i.test(r.message)) throw new Error(r.message); return r; };

  // A rectangle of one tier, one stroke per row.
  function fill(r0, c0, r1, c1, height) {
    ctl.setTool('height'); ctl.setTier(height); ctl.setBrush(1);
    for (let r = r0; r <= r1; r++) { ctl.down(r, c0); ctl.move(r, c1); ctl.up(); }
  }
  function ramp(from, to, slate) {
    ctl.setTool('ramp'); ctl.settings.rampSlate = !!slate; ctl.settings.rampWidth = 1;
    ctl.down(from[0], from[1]);
    must(ctl.down(to[0], to[1]));
  }
  function deck(id, a, b, opts) {
    ctl.setTool('platform'); ctl.setDeck(id);
    ctl.settings.deck.dwellMs = opts.dwellMs; ctl.settings.deck.travelMs = opts.travelMs; ctl.settings.deck.food = opts.food;
    ctl.down(a[0], a[1]);
    const r = ctl.down(b[0], b[1]);
    if (!r.changed) throw new Error('platform ' + id + ': ' + r.message);
  }

  // Height tiers: a Valley block and a Low Hill block side by side (a 120 step is walkable), a Sheer Cliff block (720) in the open.
  fill(19, 3, 22, 5, 120);
  fill(19, 6, 22, 8, 240);
  fill(12, 3, 16, 8, 720);
  // A Plateau (480) with a slate ramp up to it from the ground, and a plain ramp up to the cliff-top plateau next to it.
  fill(8, 18, 13, 24, 480);
  ramp([10, 12], [10, 18], true);
  // Three more plateaus that are the docks of the platforms, and the deck presets that run between them.
  fill(2, 18, 6, 22, 480); fill(2, 28, 6, 32, 480);
  deck('3x2', [3, 20], [3, 28], { dwellMs: 1600, travelMs: 2240, food: 'lunchbox50' });
  fill(16, 18, 21, 24, 480);
  deck('4x3', [9, 20], [17, 20], { dwellMs: 1600, travelMs: 2240, food: 'lunchbox100' });
  fill(8, 29, 12, 35, 480); fill(8, 37, 12, 43, 480);
  deck('5x3', [9, 30], [9, 38], { dwellMs: 2000, travelMs: 3000, food: null });
  fill(15, 29, 18, 32, 480); fill(20, 29, 22, 32, 480);
  deck('2x2', [16, 30], [20, 30], { dwellMs: 400, travelMs: 800, food: null });

  return E.stringify(model);
}

module.exports = { build, OUT, ROWS, COLUMNS };

if (require.main === module) {
  const text = build();
  if (process.argv.includes('--check')) {
    const have = fs.existsSync(OUT) ? fs.readFileSync(OUT, 'utf8').replace(/\r\n/g, '\n') : '';
    if (have !== text) { console.error('tests/data/elevation_sidecar/mm_fixture.elev.json is not what the Map Maker makes; run node tests/scripts/gen_elevation_sidecar_fixture.js'); process.exit(1); }
  } else {
    fs.mkdirSync(path.dirname(OUT), { recursive: true });
    fs.writeFileSync(OUT, text);
    console.log('wrote ' + path.relative(ROOT, OUT) + ' (' + text.length + ' bytes)');
  }
}
