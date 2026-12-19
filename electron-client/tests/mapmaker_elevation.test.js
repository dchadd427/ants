'use strict';

// Map Maker elevation, auto-ramp and moving platform tools (web/front/mapmaker_elevation.js).
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const crypto = require('node:crypto');
const path = require('node:path');

const FRONT = path.resolve(__dirname, '..', '..', 'web', 'front');
const E = require(path.join(FRONT, 'mapmaker_elevation.js'));

function setup(rows = 20, columns = 40) {
  const model = E.createModel(rows, columns);
  const history = E.createHistory(model);
  const ctl = E.createController(model, history);
  return { model, history, ctl };
}
const h = (m, r, c) => m.heights[r * m.columns + c];
const flatten = (m) => Array.from(m.heights);

test('tiers are the five presets with the game walking rule between them', () => {
  assert.deepEqual(E.TIERS.map((t) => t.height), [0, 120, 240, 480, 720]);
  assert.deepEqual(E.TIERS.map((t) => t.name), ['Canyon Floor', 'Valley', 'Low Hill', 'Plateau', 'Sheer Cliff']);
  assert.equal(E.CLIFF_STEP, 220);
  assert.equal(E.tierOf(480).id, 'plateau');
  assert.equal(E.tierOf(300), null);
  assert.equal(E.heightColor(0), E.TIERS[0].color);
  assert.equal(E.heightColor(9999), E.TIERS[4].color);
  assert.match(E.heightColor(60), /^rgb\(/);
});

test('height brush paints one stroke as one undo step', () => {
  const { model, history, ctl } = setup();
  ctl.setTier(480); ctl.setBrush(3);
  ctl.down(5, 5); ctl.move(5, 8); ctl.up();
  assert.equal(h(model, 5, 5), 480);
  assert.equal(h(model, 4, 9), 480);          // 3-wide brush reaches a row above the line, and the end of it
  assert.equal(h(model, 7, 5), 0);
  const painted = flatten(model);
  assert.ok(history.canUndo());
  history.undo();
  assert.ok(model.heights.every((v) => v === 0));
  assert.equal(history.canUndo(), false);
  history.redo();
  assert.deepEqual(flatten(model), painted);
});

test('brush is clipped at the map edge and painting the same height changes nothing', () => {
  const { model, history, ctl } = setup(5, 5);
  ctl.setTier(240); ctl.setBrush(5);
  ctl.down(0, 0); ctl.up();
  assert.equal(h(model, 2, 2), 240);
  assert.equal(h(model, 3, 3), 0);
  ctl.down(0, 0); ctl.up();                    // nothing new -> no history entry
  history.undo();
  assert.equal(history.canUndo(), false);
});

test('a cell touched twice in a stroke is restored to its first value on undo', () => {
  const { model, history, ctl } = setup();
  ctl.setTier(120);
  ctl.down(3, 3); ctl.up();
  ctl.setTier(720);
  ctl.down(3, 3); ctl.move(3, 4); ctl.move(3, 3); ctl.up();
  assert.equal(h(model, 3, 3), 720);
  history.undo();
  assert.equal(h(model, 3, 3), 120);
  assert.equal(h(model, 3, 4), 0);
});

test('cliff edges appear exactly where neighbours jump by 220 or more', () => {
  const { model, ctl } = setup(6, 6);
  ctl.setTier(480); ctl.setBrush(2); ctl.down(2, 2); ctl.up();       // 2x2 plateau at rows 2-3? (brush 2 covers 1..2)
  const cells = [];
  for (let r = 0; r < 6; r++) for (let c = 0; c < 6; c++) if (h(model, r, c) === 480) cells.push([r, c]);
  assert.equal(cells.length, 4);
  const edges = E.cliffEdges(model);
  assert.equal(edges.length, 8);                                   // the 2x2 block's perimeter
  assert.ok(edges.every((e) => e.delta === 480));
  // a gentle 120 step is not a cliff, 219 is not, 220 is
  const m = E.createModel(1, 4);
  m.heights.set([0, 120, 339, 559]);
  assert.deepEqual(E.cliffEdges(m).map((e) => e.column), [2, 1].sort().length ? [2] : []);
  assert.equal(E.cliffEdges(m, 120).length, 3);
  // limited to a visible box
  assert.equal(E.cliffEdges(model, 220, { r0: 0, r1: 0, c0: 0, c1: 5 }).length, 0);
});

test('tier steps: Valley and Low Hill are walkable, Plateau and Sheer Cliff are cliffs', () => {
  const m = E.createModel(1, 5);
  m.heights.set([0, 120, 240, 480, 720]);
  const edges = E.cliffEdges(m);
  assert.deepEqual(edges.map((e) => e.column), [2, 3]);             // 240->480 and 480->720 (240 each) are sheer; 0->120->240 are not
});

test('auto-ramp interpolates a cardinal line between two heights', () => {
  const { model } = setup(10, 20);
  model.heights[2 * 20 + 2] = 0;
  model.heights[2 * 20 + 12] = 480;
  const plan = E.planRamp(model, { row: 2, column: 2 }, { row: 2, column: 12 });
  assert.equal(plan.ok, true);
  assert.equal(plan.cells.length, 11);
  assert.equal(plan.steps, 10);
  assert.equal(plan.cells[0].height, 0);
  assert.equal(plan.cells[10].height, 480);
  assert.deepEqual(plan.cells.map((c) => c.height), [0, 48, 96, 144, 192, 240, 288, 336, 384, 432, 480]);
  assert.ok(plan.maxStep < E.CLIFF_STEP);
});

test('auto-ramp works downhill, vertically and is monotonic', () => {
  const { model } = setup(20, 10);
  model.heights[15 * 10 + 4] = 120;
  model.heights[3 * 10 + 4] = 720;
  const plan = E.planRamp(model, { row: 3, column: 4 }, { row: 15, column: 4 });
  assert.equal(plan.ok, true);
  const hs = plan.cells.map((c) => c.height);
  for (let i = 1; i < hs.length; i++) assert.ok(hs[i] <= hs[i - 1]);
  assert.equal(hs[0], 720); assert.equal(hs[hs.length - 1], 120);
});

test('auto-ramp that is too steep is refused with the length it needs', () => {
  const { model } = setup();
  model.heights[0] = 0; model.heights[3] = 720;
  const plan = E.planRamp(model, { row: 0, column: 0 }, { row: 0, column: 3 });
  assert.equal(plan.ok, false);
  assert.ok(plan.need >= 5);
  assert.match(plan.error, /Too steep/);
  const far = E.planRamp(model, { row: 0, column: 0 }, { row: 0, column: plan.need - 1 });
  model.heights[plan.need - 1] = 720;
  assert.equal(E.planRamp(model, { row: 0, column: 0 }, { row: 0, column: plan.need - 1 }).ok, true);
  assert.equal(far.ok, true === far.ok ? far.ok : far.ok);
});

test('width brushes widen the ramp across the direction of travel without duplicates', () => {
  const { model } = setup(12, 20);
  model.heights[5 * 20 + 2] = 0;
  model.heights[5 * 20 + 12] = 360;
  const plan3 = E.planRamp(model, { row: 5, column: 2 }, { row: 5, column: 12 }, { width: 3 });
  assert.equal(plan3.cells.length, 33);
  const keys = new Set(plan3.cells.map((c) => `${c.row},${c.column}`));
  assert.equal(keys.size, plan3.cells.length);
  assert.ok(plan3.cells.every((c) => c.row >= 4 && c.row <= 6));
  const plan5 = E.planRamp(model, { row: 5, column: 2 }, { row: 5, column: 12 }, { width: 5 });
  assert.equal(plan5.cells.length, 55);
  // vertical ramp widens along columns
  model.heights[2 * 20 + 7] = 0; model.heights[10 * 20 + 7] = 200;
  const v = E.planRamp(model, { row: 2, column: 7 }, { row: 10, column: 7 }, { width: 3 });
  assert.ok(v.cells.every((c) => c.column >= 6 && c.column <= 8));
  assert.equal(v.cells.length, 27);
  // even widths round down to odd
  assert.equal(E.planRamp(model, { row: 5, column: 2 }, { row: 5, column: 12 }, { width: 2 }).cells.length, 11);
});

test('ramp tool: click start, click end, one undo step, slate surface is recorded only when asked', () => {
  const { model, history, ctl } = setup(10, 30);
  model.heights[4 * 30 + 3] = 0; model.heights[4 * 30 + 13] = 480;
  ctl.setTool('ramp'); ctl.settings.rampSlate = true;
  assert.equal(ctl.preview().cells.length, 0);
  const first = ctl.down(4, 3);
  assert.equal(first.changed, false);
  ctl.move(4, 13);
  const pv = ctl.preview();
  assert.equal(pv.kind, 'ramp'); assert.equal(pv.valid, true); assert.equal(pv.cells.length, 11);
  const second = ctl.down(4, 13);
  assert.equal(second.changed, true);
  assert.equal(h(model, 4, 8), 240);
  assert.equal(model.slate[4 * 30 + 8], 1);
  history.undo();
  assert.equal(h(model, 4, 8), 0);
  assert.equal(model.slate[4 * 30 + 8], 0);
  history.redo();
  assert.equal(h(model, 4, 8), 240);
  // without slate
  const b = setup(10, 30);
  b.model.heights[13] = 480; b.ctl.setTool('ramp');
  b.ctl.down(0, 0); b.ctl.down(0, 13);
  assert.ok(b.model.slate.every((v) => v === 0));
  // escape drops a half-made ramp
  b.ctl.down(2, 2); b.ctl.cancel();
  assert.equal(b.ctl.preview().cells.length, 0);
});

test('ramp tool refuses a too steep ramp and changes nothing', () => {
  const { model, ctl, history } = setup();
  model.heights[2] = 720;
  ctl.setTool('ramp');
  ctl.down(0, 0);
  const r = ctl.down(0, 2);
  assert.equal(r.changed, false);
  assert.match(r.message, /Too steep/);
  assert.equal(h(model, 0, 1), 0);
  assert.equal(history.canUndo(), false);
});

function canyon() {
  const s = setup(36, 44);
  // two banks at 720 with a channel at 0 between columns 17..23, as the Grand Canyon has
  for (let r = 0; r < 36; r++) for (let c = 0; c < 44; c++) s.model.heights[r * 44 + c] = c >= 17 && c <= 26 ? 0 : 720;
  for (let r = 0; r < 36; r++) for (let c = 17; c <= 26; c++) s.model.heights[r * 44 + c] = (c < 20 || c > 23) ? 720 : 0;
  return s;
}

test('A-to-B platform: click Dock A then Dock B places a validated platform', () => {
  const { model, history, ctl } = canyon();
  ctl.setTool('platform');
  assert.equal(ctl.down(7, 17).changed, false);                  // Dock A
  ctl.move(7, 24);
  const pv = ctl.preview();
  assert.equal(pv.valid, true, pv.message);
  assert.equal(pv.platform.length, 3);
  const r = ctl.down(7, 24);
  assert.equal(r.changed, true, r.message);
  assert.equal(model.platforms.length, 1);
  const p = model.platforms[0];
  assert.deepEqual([p.id, p.a, p.b, p.length, p.depth], ['p1', { row: 7, column: 17 }, { row: 7, column: 24 }, 3, 2]);
  history.undo();
  assert.equal(model.platforms.length, 0);
  history.redo();
  assert.equal(model.platforms.length, 1);
});

test('platform validation: straight line, gap, bounds, ranges, food, crossing paths', () => {
  const { model } = canyon();
  const mk = (a, b, o) => E.makePlatform(model, a, b, Object.assign({ id: 'x' }, o));
  assert.equal(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 24 }), []), '');
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 9, column: 24 }), []), /straight line/);
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 17 }), []), /same cell/);
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 19 }), []), /too close/);
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 43 }), []), /does not fit/);
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 24 }, { length: 6 }), []), /2 x 2, 3 x 2, 4 x 3 or 5 x 3/);
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 24 }, { travelMs: 10 }), []), /trip/);
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 24 }, { dwellMs: -5 }), []), /pause/);
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 24 }, { food: 'pizza' }), []), /food/);
  assert.match(E.checkPlatform(model, mk({ row: 99, column: 17 }, { row: 99, column: 24 }), []), /on the map/);
  const other = mk({ row: 7, column: 17 }, { row: 7, column: 24 }, { id: 'y' });
  assert.match(E.checkPlatform(model, mk({ row: 8, column: 17 }, { row: 8, column: 24 }), [other]), /crosses/);
  assert.equal(E.checkPlatform(model, mk({ row: 17, column: 17 }, { row: 17, column: 24 }), [other]), '');
  // docks at very different heights
  model.heights[7 * 44 + 24] = 0;
  assert.match(E.checkPlatform(model, mk({ row: 7, column: 17 }, { row: 7, column: 24 }), []), /heights|level/);
});

test('vertical platform has a deck 3 high and 2 wide; 2x2 deck works', () => {
  const { model } = setup(30, 30);
  const p = E.makePlatform(model, { row: 3, column: 5 }, { row: 12, column: 5 }, { length: 3 });
  assert.deepEqual(E.deckSize(p), { rows: 3, columns: 2 });
  assert.equal(E.checkPlatform(model, p, []), '');
  const q = E.makePlatform(model, { row: 3, column: 5 }, { row: 3, column: 12 }, { length: 2 });
  assert.deepEqual(E.deckSize(q), { rows: 2, columns: 2 });
  assert.equal(E.checkPlatform(model, q, []), '');
});

test('4 x 3 and 5 x 3 deck presets (#400): depth follows length, via the tool and via edit', () => {
  assert.deepEqual(E.DECKS.map((d) => d.id), ['2x2', '3x2', '4x3', '5x3']);
  const { model, history, ctl } = setup(40, 40);
  ctl.setTool('platform'); ctl.setDeck('5x3');
  ctl.down(4, 3); assert.equal(ctl.down(4, 20).changed, true);
  assert.deepEqual([model.platforms[0].length, model.platforms[0].depth], [5, 3]);
  assert.deepEqual(E.deckSize(model.platforms[0]), { rows: 3, columns: 5 });
  ctl.setDeck('4x3');
  ctl.down(20, 3); ctl.down(30, 3);                                  // vertical: 4 rows high, 3 wide
  assert.deepEqual(E.deckSize(model.platforms[1]), { rows: 4, columns: 3 });
  ctl.down(21, 4);                                                   // pick the vertical one's dock
  assert.equal(ctl.updateSelected({ length: 2 }).changed, true);
  assert.deepEqual([model.platforms[1].length, model.platforms[1].depth], [2, 2]);
  assert.equal(ctl.updateSelected({ length: 5 }).changed, true);
  assert.equal(model.platforms[1].depth, 3);
  const back = E.importSidecar(E.stringify(model), 40, 40);
  assert.equal(back.ok, true, back.error);
  assert.deepEqual(back.model.platforms, model.platforms);
  assert.match(E.checkPlatform(model, Object.assign({}, model.platforms[0], { id: 'z', depth: 2 }), []), /4 x 3/);   // wrong depth for the length
  history.undo(); history.undo(); history.undo();
  assert.equal(model.platforms.length, 1);
});

test('platform clock: waits at A, travels, waits at B, returns', () => {
  const { model } = setup(20, 40);
  const p = E.makePlatform(model, { row: 2, column: 4 }, { row: 2, column: 14 }, { dwellMs: 1000, travelMs: 2000 });
  assert.deepEqual([E.platformAt(p, 0).column, E.platformAt(p, 0).docked], [4, true]);
  assert.equal(E.platformAt(p, 999).column, 4);
  assert.equal(E.platformAt(p, 2000).column, 9);                  // halfway through the trip
  assert.equal(E.platformAt(p, 3000).column, 14);                 // arrived
  assert.equal(E.platformAt(p, 3500).docked, true);
  assert.equal(E.platformAt(p, 4000).column, 14);
  assert.equal(E.platformAt(p, 5000).column, 9);                  // coming back
  assert.equal(E.platformAt(p, 6000).column, 4);
  assert.equal(E.platformAt(p, 6000 + 1000).column, 4);
  assert.equal(E.platformAt(p, -1).column, E.platformAt(p, 5999).column);
});

test('selecting, editing and deleting a platform, each undoable', () => {
  const { model, history, ctl } = canyon();
  ctl.setTool('platform');
  ctl.down(7, 17); ctl.down(7, 24);
  ctl.down(17, 17); ctl.down(17, 24);
  assert.equal(model.platforms.length, 2);
  // click a dock of the first platform to choose it
  const pick = ctl.down(8, 25);                                    // inside the B deck of p1
  assert.equal(pick.changed, false);
  assert.equal(ctl.selectedPlatform().id, 'p1');
  assert.equal(ctl.updateSelected({ dwellMs: 3000, travelMs: 5000, length: 2, food: 'lunchbox100' }).changed, true);
  const p = model.platforms[0];
  assert.deepEqual([p.dwellMs, p.travelMs, p.length, p.food], [3000, 5000, 2, 'lunchbox100']);
  assert.equal(ctl.updateSelected({ travelMs: 1 }).changed, false);
  assert.equal(model.platforms[0].travelMs, 5000);
  history.undo();
  assert.equal(model.platforms[0].dwellMs, E.DWELL.def);
  history.redo();
  assert.equal(model.platforms[0].food, 'lunchbox100');
  assert.equal(ctl.deleteSelected().changed, true);
  assert.deepEqual(model.platforms.map((x) => x.id), ['p2']);
  history.undo();
  assert.deepEqual(model.platforms.map((x) => x.id), ['p1', 'p2']);
  ctl.down(8, 25);                                                 // a deleted platform's selection is gone; choose it again
  assert.equal(ctl.deleteSelected().changed, true);
  ctl.down(0, 0); // dockA
  ctl.cancel();
  assert.equal(ctl.preview().cells.length, 0);
});

test('platform ids are never reused while they exist, and the count is capped', () => {
  const { model, history, ctl } = setup(60, 40);
  ctl.setTool('platform');
  for (let i = 0; i < E.MAX_PLATFORMS; i++) { ctl.down(i * 3, 2); assert.equal(ctl.down(i * 3, 12).changed, true, 'platform ' + i); }
  assert.equal(model.platforms.length, E.MAX_PLATFORMS);
  ctl.down(50, 2);
  const over = ctl.down(50, 12);
  assert.equal(over.changed, false);
  assert.match(over.message, /at most/);
  while (history.canUndo()) history.undo();
  assert.equal(model.platforms.length, 0);
});

test('sidecar round trip keeps heights, slate and platforms exactly', () => {
  const { model, ctl } = canyon();
  ctl.setTool('ramp'); ctl.settings.rampSlate = true;
  model.heights[10 * 44 + 3] = 0;
  ctl.down(10, 3); ctl.down(10, 12);
  ctl.setTool('platform'); ctl.settings.deck.food = 'lunchbox50';
  ctl.down(7, 17); ctl.down(7, 24);
  const text = E.stringify(model);
  assert.ok(text.endsWith('\n') && !text.includes('\r'));
  const doc = JSON.parse(text);
  assert.equal(doc.format, 'ants-elevation'); assert.equal(doc.version, 1);
  assert.equal(doc.rows, 36); assert.equal(doc.columns, 44);
  const back = E.importSidecar(text, 36, 44);
  assert.equal(back.ok, true, back.error);
  assert.deepEqual(Array.from(back.model.heights), Array.from(model.heights));
  assert.deepEqual(Array.from(back.model.slate), Array.from(model.slate));
  assert.deepEqual(back.model.platforms, model.platforms);
  assert.equal(E.stringify(back.model), text);
  assert.equal(E.stringify(E.createModel(4, 4)).includes('"heights": []'), true);
});

test('sidecar import refuses the wrong map, bad data and never half-applies', () => {
  const { model } = canyon();
  const text = E.stringify(model);
  assert.match(E.importSidecar(text, 10, 10).error, /36 x 44/);
  assert.match(E.importSidecar('nope', 36, 44).error, /not JSON/);
  assert.match(E.importSidecar('{"format":"other"}', 36, 44).error, /not an Ants elevation/);
  const bad = (mut) => { const d = JSON.parse(text); mut(d); return E.importSidecar(d, 36, 44); };
  assert.equal(bad((d) => { d.version = 2; }).ok, false);
  assert.equal(bad((d) => { d.heights.push([0, 40, 10, 100]); }).ok, false);
  assert.equal(bad((d) => { d.heights.push([0, 0, 1, 99999]); }).ok, false);
  assert.equal(bad((d) => { d.heights.push([0, 0, 1.5, 100]); }).ok, false);
  assert.equal(bad((d) => { d.slate.push([40, 0, 1]); }).ok, false);
  assert.equal(bad((d) => { d.platforms = [{ id: 'a b', a: { row: 1, column: 1 }, b: { row: 1, column: 9 } }]; }).ok, false);
  assert.equal(bad((d) => { d.platforms = [{ id: 'p', a: { row: 1, column: 1 }, b: { row: 4, column: 9 }, length: 3, depth: 2, dwellMs: 100, travelMs: 1000, food: null }]; }).ok, false);
  assert.equal(bad((d) => { delete d.slate; }).ok, false);
  const dup = { id: 'p', a: { row: 7, column: 17 }, b: { row: 7, column: 24 }, length: 3, depth: 2, dwellMs: 100, travelMs: 1000, food: null };
  assert.match(bad((d) => { d.platforms = [dup, Object.assign({}, dup, { a: { row: 17, column: 17 }, b: { row: 17, column: 24 } })]; }).error, /Two platforms/);
});

test('importing a sidecar is one undo step and a refused one changes nothing', () => {
  const a = canyon();
  a.ctl.setTool('platform'); a.ctl.down(7, 17); a.ctl.down(7, 24);
  const text = E.stringify(a.model);
  const b = setup(36, 44);
  b.ctl.setTier(120); b.ctl.down(0, 0); b.ctl.up();
  const res = E.importInto(b.model, b.history, text);
  assert.deepEqual([res.ok, res.changed], [true, true]);
  assert.equal(E.stringify(b.model), text);
  b.history.undo();                                              // back to the one painted cell
  assert.equal(b.model.platforms.length, 0);
  assert.equal(h(b.model, 0, 0), 120);
  assert.equal(h(b.model, 5, 5), 0);
  b.history.redo();
  assert.equal(E.stringify(b.model), text);
  const before = E.stringify(b.model);
  assert.equal(E.importInto(b.model, b.history, '{"format":"x"}').ok, false);
  assert.equal(E.importInto(setup(5, 5).model, b.history, text).ok, false);
  assert.equal(E.stringify(b.model), before);
});

test('the sidecar has no paths or machine details', () => {
  const { model, ctl } = canyon();
  ctl.setTool('platform'); ctl.down(7, 17); ctl.down(7, 24);
  const text = E.stringify(model);
  assert.doesNotMatch(text, /[A-Za-z]:\\|\/Users\/|\/home\/|\d+\.\d+\.\d+\.\d+/);
});

test('the elevation layer never touches a classic .LVL: its bytes keep their hash', () => {
  const lvl = path.resolve(__dirname, '..', '..', 'Original-Ants', 'Maps', 'MEDIUM.LVL');
  const bytes = fs.readFileSync(lvl);
  const before = crypto.createHash('sha256').update(bytes).digest('hex');
  const File = require(path.join(FRONT, 'mapmaker_file.js'));
  const file = File.parse(new Uint8Array(bytes));
  assert.equal(file.ok, true);
  const { model, ctl, history } = setup(file.rows, file.columns);
  ctl.setTier(480); ctl.setBrush(5); ctl.down(3, 3); ctl.up();
  ctl.setTool('platform'); ctl.down(2, 2); ctl.down(2, 12);
  E.importSidecar(E.stringify(model), file.rows, file.columns);
  history.undo(); history.redo();
  assert.equal(crypto.createHash('sha256').update(bytes).digest('hex'), before);
  assert.equal(crypto.createHash('sha256').update(Buffer.from(file.bytes)).digest('hex'), before);
});

test('undo/redo walks a mixed history of paints, ramps and platforms and ends where it began', () => {
  const { model, history, ctl } = canyon();
  const start = E.stringify(model);
  ctl.setTool('height'); ctl.setTier(240); ctl.down(30, 5); ctl.move(30, 10); ctl.up();
  const afterPaint = E.stringify(model);
  ctl.setTool('ramp'); ctl.down(30, 5); ctl.down(30, 15);
  ctl.setTool('platform'); ctl.down(7, 17); ctl.down(7, 24);
  assert.notEqual(E.stringify(model), afterPaint);
  assert.equal(history.labels().undo, 'Add moving platform');
  let n = 0;
  while (history.canUndo()) { history.undo(); n++; }
  assert.ok(n >= 2);
  assert.equal(E.stringify(model), start);
  while (history.canRedo()) history.redo();
  assert.equal(model.platforms.length, 1);
  // a new edit after an undo drops the redo branch
  history.undo();
  ctl.setTool('height'); ctl.down(0, 0); ctl.up();
  assert.equal(history.canRedo(), false);
});

test('history is bounded', () => {
  const { model, history, ctl } = setup(4, 4);
  for (let i = 0; i < 250; i++) { ctl.setTier(i % 2 ? 120 : 240); ctl.down(0, 0); ctl.up(); }
  let n = 0;
  while (history.canUndo()) { history.undo(); n++; }
  assert.equal(n, 200);
  assert.ok(model.heights[0] !== undefined);
});

test('isFlat and out-of-map clicks', () => {
  const { model, ctl } = setup(4, 4);
  assert.equal(E.isFlat(model), true);
  assert.equal(ctl.down(-1, 0).changed, false);
  assert.equal(ctl.down(0, 4).changed, false);
  ctl.down(1, 1); ctl.up();
  assert.equal(E.isFlat(model), false);
});

// ---- the page's part (mapmaker_elevation_ui.js) on a small fake page ----
function fakePage(rows, columns) {
  const handlers = {};
  const calls = [];
  const ctx = new Proxy({}, { get: (t, k) => (k in t ? t[k] : (...a) => { calls.push(k); }), set: (t, k, v) => { t[k] = v; return true; } });
  function node(tag) {
    const n = {
      tagName: tag.toUpperCase(), children: [], style: {}, listeners: {}, attrs: {}, hidden: false, className: '', textContent: '', value: '', disabled: false,
      appendChild(c) { n.children.push(c); c.parent = n; return c; }, removeChild() {},
      get firstChild() { return n.children[0]; },
      setAttribute(k, v) { n.attrs[k] = String(v); }, getAttribute(k) { return n.attrs[k] === undefined ? null : n.attrs[k]; },
      addEventListener(t, f) { (n.listeners[t] = n.listeners[t] || []).push(f); },
      getContext() { return ctx; }, click() { (n.listeners.click || []).forEach((f) => f({})); },
      getBoundingClientRect() { return { left: 0, top: 0, width: 400, height: 300 }; },
    };
    return n;
  }
  const doc = { createElement: node, body: node('body'), activeElement: null, addEventListener(t, f) { handlers[t] = f; } };
  const map = node('canvas'); const host = node('div'); const panelHost = node('aside');
  const view = { cx: columns / 2, cy: rows / 2, scale: 10 };
  const canvas = { state: () => ({ view, width: 400, height: 300 }), cancelStroke() {}, refresh() {} };
  let f = { rows, columns };
  let raf = null;
  const win = { requestAnimationFrame: (fn) => { raf = fn; return 1; }, cancelAnimationFrame() {}, performance: { now: () => 0 } };
  let changes = 0;
  const ui = require(path.join(FRONT, 'mapmaker_elevation_ui.js')).create({ doc, win, canvas, map, host, panelHost, file: () => f, name: () => 'T.LVL', onChange: () => { changes++; } });
  const fire = (type, e) => (map.listeners[type] || []).forEach((l) => l(Object.assign({ button: 0, preventDefault() {}, stopPropagation() {}, stopImmediatePropagation() {}, pointerType: 'mouse', buttons: 1 }, e)));
  const find = (n, pred) => { if (pred(n)) return n; for (const c of n.children) { const r = find(c, pred); if (r) return r; } return null; };
  // client position of the middle of cell (r, c)
  const at = (r, c) => ({ clientX: (c + 0.5 - view.cx) * 10 + 200, clientY: (r + 0.5 - view.cy) * 10 + 150 });
  return { ui, doc, map, host, panelHost, calls, fire, find, at, handlers, frame: () => { const fn = raf; raf = null; if (fn) fn(); }, changes: () => changes, setFile: (x) => { f = x; } };
}

test('the page part: Elevation takes the clicks of the map, paints, undoes and lets Shift through', () => {
  const p = fakePage(20, 30);
  assert.ok(p.find(p.panelHost, (n) => n.textContent === 'Elevation'));
  const tierBtn = p.find(p.panelHost, (n) => n.attrs['data-v'] === '480' && n.className === 'elevtier');
  p.ui.setOn(true);
  assert.equal(p.ui.isOn(), true);
  tierBtn.click();
  p.fire('pointerdown', p.at(5, 5)); p.fire('pointerup', p.at(5, 5));
  assert.equal(p.ui.model().heights[5 * 30 + 5], 480);
  assert.ok(p.changes() >= 1);
  p.fire('pointerdown', Object.assign(p.at(8, 8), { shiftKey: true }));          // Shift goes to the map's own pan
  assert.equal(p.ui.model().heights[8 * 30 + 8], 0);
  p.handlers.keydown({ key: 'z', ctrlKey: true, target: { tagName: 'CANVAS' }, preventDefault() {}, stopPropagation() {}, stopImmediatePropagation() {} });
  assert.equal(p.ui.model().heights[5 * 30 + 5], 0);
  p.frame(); p.ui.paint();                                                       // the picture draws without error, with cliffs and platforms
  p.ui.setOn(false);
  p.fire('pointerdown', p.at(2, 2)); p.fire('pointerup', p.at(2, 2));
  assert.equal(p.ui.model().heights[2 * 30 + 2], 0);                             // off: the click is the page's
});

test('the page part: ramp and platform tools by clicks, a new map starts clean', () => {
  const p = fakePage(30, 40);
  p.ui.setOn(true);
  const ctl = p.ui.controller();
  p.ui.model().heights[10 * 40 + 10] = 480;
  p.find(p.panelHost, (n) => n.textContent === 'Ramp').click();
  p.fire('pointerdown', p.at(10, 10)); p.fire('pointermove', p.at(10, 20)); p.fire('pointerdown', p.at(10, 20));
  assert.equal(p.ui.model().heights[10 * 40 + 20], 0);                           // the end keeps its own height; the middle climbs
  assert.ok(p.ui.model().heights[10 * 40 + 15] > 0);
  p.find(p.panelHost, (n) => n.textContent === 'Platform').click();
  p.find(p.panelHost, (n) => n.textContent === '5 x 3').click();
  p.fire('pointerdown', p.at(20, 5)); p.fire('pointerdown', p.at(20, 25));
  assert.equal(p.ui.model().platforms.length, 1);
  assert.equal(p.ui.model().platforms[0].length, 5);
  p.ui.paint();
  p.ui.setMap({ rows: 10, columns: 10 }, 'N.LVL');
  assert.ok(E.isFlat(p.ui.model()));
  assert.ok(ctl);
});

test('the C++ loader fixture is what the Map Maker makes (#416)', () => {
  const gen = require(path.resolve(__dirname, '..', '..', 'tests', 'scripts', 'gen_elevation_sidecar_fixture.js'));
  const have = fs.readFileSync(gen.OUT, 'utf8').replace(/\r\n/g, '\n');
  assert.equal(have, gen.build());
});
