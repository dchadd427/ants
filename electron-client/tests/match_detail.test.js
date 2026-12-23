'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const MD = require('../renderer/match_detail');
const MH = require('../renderer/match_history');

const LETTERS = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_';

function encBase64(val, width) {
  let v = Math.floor(val);
  let out = '';
  for (let i = 0; i < width; i++) {
    out += LETTERS[v % 64];
    v = Math.floor(v / 64);
  }
  return out;
}

function encodeAnt({ x, y, t, team, type = 0, drowned = false, killer = -1 }) {
  const k = killer >= 0 && killer <= 3 ? killer : 7;
  const f = (team & 3) | ((type & 7) << 2) | (drowned ? 32 : 0) | ((k & 7) << 6);
  return encBase64(x, 2) + encBase64(y, 2) + encBase64(t, 3) + encBase64(f, 2);
}

function encodeCell({ x, y, team, drowned = false, count }) {
  const f = (team & 3) | (drowned ? 4 : 0);
  return encBase64(x, 2) + encBase64(y, 2) + encBase64(f, 1) + encBase64(count, 3);
}

// ---- Lightweight Fake DOM for rendering & XSS tests ----
class FakeClassList {
  constructor(node) {
    this.node = node;
  }
  _list() {
    return this.node.className ? this.node.className.split(/\s+/).filter(Boolean) : [];
  }
  add(...names) {
    const s = new Set(this._list());
    names.forEach((n) => s.add(n));
    this.node.className = Array.from(s).join(' ');
  }
  remove(...names) {
    const s = new Set(this._list());
    names.forEach((n) => s.delete(n));
    this.node.className = Array.from(s).join(' ');
  }
  toggle(name, force) {
    const has = this.contains(name);
    const next = force === undefined ? !has : Boolean(force);
    if (next) this.add(name);
    else this.remove(name);
    return next;
  }
  contains(name) {
    return this._list().includes(name);
  }
}

class FakeNode {
  constructor(tag, doc, textVal) {
    this.tagName = tag;
    this.ownerDocument = doc;
    this.childNodes = [];
    this.parentNode = null;
    this.className = '';
    this.classList = new FakeClassList(this);
    this.attrs = {};
    this.dataset = {};
    this.listeners = {};
    this.style = {
      setProperty: (k, v) => {
        this.style[k] = String(v);
      },
    };
    this._text = textVal;
    this.id = '';
    this.title = '';
    this.href = '';
    this.src = '';
    this.alt = '';
    this.type = '';
    this.disabled = false;
    this.clientWidth = 720;
    this.clientHeight = 420;
    this.offsetWidth = 140;
    this.offsetHeight = 60;
    this.scrollTop = 0;
  }
  get firstChild() {
    return this.childNodes[0] || null;
  }
  get children() {
    return this.childNodes.filter((c) => c.tagName !== '#text');
  }
  appendChild(child) {
    if (child.parentNode) child.parentNode.removeChild(child);
    child.parentNode = this;
    this.childNodes.push(child);
    return child;
  }
  removeChild(child) {
    const idx = this.childNodes.indexOf(child);
    if (idx >= 0) {
      this.childNodes.splice(idx, 1);
      child.parentNode = null;
    }
    return child;
  }
  replaceChild(nextNode, oldNode) {
    const idx = this.childNodes.indexOf(oldNode);
    if (idx >= 0) {
      oldNode.parentNode = null;
      nextNode.parentNode = this;
      this.childNodes[idx] = nextNode;
    }
    return oldNode;
  }
  setAttribute(k, v) {
    this.attrs[k] = String(v);
    if (k === 'class') this.className = String(v);
    if (k === 'id') this.id = String(v);
  }
  getAttribute(k) {
    if (k === 'class') return this.className;
    if (k === 'id') return this.id;
    return Object.prototype.hasOwnProperty.call(this.attrs, k) ? this.attrs[k] : null;
  }
  addEventListener(type, fn) {
    (this.listeners[type] = this.listeners[type] || []).push(fn);
  }
  removeEventListener(type, fn) {
    if (!this.listeners[type]) return;
    this.listeners[type] = this.listeners[type].filter((f) => f !== fn);
  }
  dispatchEvent(ev) {
    const event = Object.assign(
      {
        target: this,
        defaultPrevented: false,
        propagationStopped: false,
        preventDefault() {
          this.defaultPrevented = true;
        },
        stopPropagation() {
          this.propagationStopped = true;
        },
      },
      ev
    );
    let cur = this;
    while (cur && !event.propagationStopped) {
      const fns = (cur.listeners[event.type] || []).slice();
      for (const fn of fns) fn(event);
      cur = cur.parentNode;
    }
    return event;
  }
  click() {
    return this.dispatchEvent({ type: 'click', clientX: 50, clientY: 50 });
  }
  closest(sel) {
    const tags = sel.split(',').map((s) => s.trim().toLowerCase());
    let cur = this;
    while (cur) {
      if (tags.includes(String(cur.tagName).toLowerCase())) return cur;
      cur = cur.parentNode;
    }
    return null;
  }
  getBoundingClientRect() {
    return { left: 0, top: 0, width: this.clientWidth, height: this.clientHeight, right: this.clientWidth, bottom: this.clientHeight };
  }
  set textContent(t) {
    this.childNodes.forEach((c) => {
      c.parentNode = null;
    });
    this.childNodes = [];
    this._text = String(t);
  }
  get textContent() {
    return (this._text === undefined ? '' : this._text) + this.childNodes.map((c) => c.textContent).join('');
  }
  all(pred, out = []) {
    for (const c of this.childNodes) {
      if (pred(c)) out.push(c);
      c.all(pred, out);
    }
    return out;
  }
  byClass(cls) {
    return this.all((n) => n.classList && n.classList.contains(cls));
  }
  byTag(tag) {
    return this.all((n) => n.tagName === tag);
  }
  querySelector(sel) {
    return this.querySelectorAll(sel)[0] || null;
  }
  querySelectorAll(sel) {
    if (sel.startsWith('#')) {
      const id = sel.slice(1);
      return this.all((n) => n.id === id);
    }
    const attrMatch = /^\[([a-z0-9_-]+)="([^"]+)"\]$/i.exec(sel);
    if (attrMatch) {
      return this.all((n) => n.getAttribute(attrMatch[1]) === attrMatch[2]);
    }
    if (sel.includes(',')) {
      const parts = sel.split(',').map((s) => s.trim());
      return this.all((n) => parts.some((p) => (p.startsWith('.') ? n.classList.contains(p.slice(1)) : n.tagName === p)));
    }
    if (sel.startsWith(':scope > .')) {
      const cls = sel.slice(':scope > .'.length);
      return this.children.filter((c) => c.classList.contains(cls));
    }
    if (sel.startsWith('.')) {
      const cls = sel.slice(1).split(':')[0];
      return this.all((n) => n.classList.contains(cls));
    }
    return this.byTag(sel);
  }
}

function createFakeDocument() {
  const win = {
    listeners: {},
    addEventListener(type, fn) {
      (this.listeners[type] = this.listeners[type] || []).push(fn);
    },
    removeEventListener(type, fn) {
      if (!this.listeners[type]) return;
      this.listeners[type] = this.listeners[type].filter((f) => f !== fn);
    },
    openCalls: [],
    open(url, target, feat) {
      this.openCalls.push({ url, target, feat });
    },
    getComputedStyle() {
      return { getPropertyValue: () => '' };
    },
    navigator: {
      clipboard: {
        written: '',
        writeText(t) {
          this.written = t;
          return Promise.resolve();
        },
      },
    },
  };
  const doc = {
    defaultView: win,
    listeners: {},
    documentElement: null,
    body: null,
    createElement(tag) {
      return new FakeNode(tag, doc);
    },
    createElementNS(_ns, tag) {
      return new FakeNode(tag, doc);
    },
    createTextNode(t) {
      return new FakeNode('#text', doc, String(t));
    },
    addEventListener(type, fn) {
      (this.listeners[type] = this.listeners[type] || []).push(fn);
    },
    removeEventListener(type, fn) {
      if (!this.listeners[type]) return;
      this.listeners[type] = this.listeners[type].filter((f) => f !== fn);
    },
    getElementById(id) {
      return doc.body ? doc.body.all((n) => n.id === id)[0] || null : null;
    },
    querySelector(sel) {
      return doc.body ? doc.body.querySelector(sel) : null;
    },
    querySelectorAll(sel) {
      return doc.body ? doc.body.querySelectorAll(sel) : [];
    },
  };
  doc.documentElement = new FakeNode('html', doc);
  doc.documentElement.dataset = { theme: 'colony-obsidian' };
  doc.body = new FakeNode('body', doc);
  doc.documentElement.appendChild(doc.body);
  win.document = doc;
  return { doc, win };
}

function sampleSeat(i, name, bot, extra) {
  return Object.assign(
    {
      seat: i,
      color: ['Green', 'Red', 'Blue', 'Black'][i],
      name,
      bot,
      score: 0,
      killed: 0,
      lost: 0,
      hatched: 0,
      bombs_planted: 0,
      bombs_defused: 0,
      fires_lit: 0,
      left: false,
      winner: false,
    },
    extra || {}
  );
}

function makeRichRecord(overrides) {
  const deathsRaw =
    encodeAnt({ x: 14, y: 20, t: 48, team: 0, type: 0, drowned: false, killer: 2 }) +
    encodeAnt({ x: 15, y: 21, t: 120, team: 1, type: 1, drowned: false, killer: 0 }) +
    encodeAnt({ x: 30, y: 32, t: 250, team: 3, type: 4, drowned: true, killer: 1 }) +
    encodeAnt({ x: 14, y: 20, t: 714, team: 1, type: 2, drowned: false, killer: 0 });

  return Object.assign(
    {
      v: 1,
      id: 'ants-TREASURE-20261015-051557Z',
      ended: 1792041357,
      map: 'TREASURE.LVL',
      game: 'v0.12.41',
      turns: 14405,
      seconds: 720,
      finished: true,
      quitter: null,
      mode: 'highest-score',
      format: '2v2',
      draw: false,
      result: 'decided',
      computers_only: false,
      plays: 12,
      likes: 4,
      recording: 'watch',
      file: 'ants-TREASURE-20261015-051557Z.antsrep',
      seats: [
        sampleSeat(0, 'Alice', '', { score: 1500, killed: 8, lost: 4, hatched: 3, fires_lit: 5, bombs_planted: 2, bombs_defused: 1, winner: true }),
        sampleSeat(1, 'Bob', '', { score: 1000, killed: 6, lost: 5, hatched: 2, fires_lit: 3, bombs_planted: 1, bombs_defused: 0, winner: true }),
        sampleSeat(2, 'Finn', 'Hard', { score: 1200, killed: 5, lost: 7, hatched: 1, fires_lit: 0, bombs_planted: 4, bombs_defused: 2 }),
        sampleSeat(3, 'Cocoa', 'Hard', { score: 300, killed: 2, lost: 7, hatched: 0, fires_lit: 0, bombs_planted: 0, bombs_defused: 0 }),
      ],
      rows: [
        { seats: [0, 1], score: 2500, killed: 14, lost: 9, hatched: 5, winner: true },
        { seats: [2, 3], score: 1500, killed: 7, lost: 14, hatched: 1, winner: false },
      ],
      details: {
        v: 1,
        turns: 14405,
        step: 300,
        over_time: {
          score: [
            [0, 250, 600, 950, 1250, 1500],
            [0, 150, 400, 650, 820, 1000],
            [0, 300, 700, 900, 1100, 1200],
            [0, 100, 220, 260, 280, 300],
          ],
          kills: [
            [0, 1, 2, 4, 6, 8],
            [0, 0, 2, 3, 5, 6],
            [0, 1, 2, 3, 4, 5],
            [0, 0, 1, 1, 2, 2],
          ],
        },
        highlights: {
          first_blood: { t: 960, by: 2, of: 0 },
          last_kill: { t: 14280, by: 0, of: 1 },
          lead: [
            [300, 2, 3],
            [4800, 0, 1],
          ],
          comeback: { seat: 0, ally: 1, behind: 285, t: 3600 },
          burst: { seat: 0, kills: 4, t0: 6000, t1: 6800 },
          wiped_out: [[3, 12000, 1]],
        },
        activity: {
          per_minute: [
            [45, 62, 80, 51],
            [38, 54, 49, 44],
            [60, 95, 72, 30],
            [30, 41, 28, 12],
          ],
          by_kind: {
            move: [110, 95, 130, 60],
            attack: [80, 52, 92, 34],
            bomb: [4, 2, 12, 1],
            fire: [8, 5, 0, 0],
            bridge: [3, 0, 2, 0],
            raid: [6, 4, 5, 0],
          },
        },
        combat: {
          kills: [
            [0, 0, 4, 4],
            [0, 0, 3, 3],
            [3, 2, 0, 0],
            [1, 1, 0, 0],
          ],
          dealt: [120, 88, 95, 42],
          taken: [60, 77, 110, 98],
        },
        economy: {
          food: [
            [20, 500],
            [16, 400],
            [18, 450],
            [8, 200],
          ],
          bombs_off: [2, 0, 3, 0],
          taken: [
            [1, 2, 1, 2, 1],
            [1, 1, 1, 1, 0],
            [2, 0, 1, 1, 1],
            [0, 0, 0, 0, 0],
          ],
        },
        special: {
          built: [5, 0, 2, 0],
          undug: [1, 0, 3, 0],
          out: [2, 1, 0, 0],
          raids: [
            [8, 5, 250],
            [4, 2, 100],
            [5, 1, -25],
            [0, 0, 0],
          ],
        },
      },
      action: {
        v: 1,
        s: 5,
        n: 6,
        death: 'ABDABA', // [0,1,3,0,1,0]
        bomb: 'AABAAA',  // [0,0,1,0,0,0]
        theft: 'ABAAAA', // [0,1,0,0,0,0]
        fire: 'AAAAAB',  // [0,0,0,0,0,1]
        hit: 'ADFAAA',   // [0,3,5,0,0,0]
      },
      deaths: {
        v: 1,
        w: 60,
        h: 60,
        n: 4,
        k: 'x',
        d: deathsRaw,
      },
    },
    overrides || {}
  );
}

// =========================================================================
// 1. Scoreboard Columns, Sides & Alliance Side-Totals
// =========================================================================

test('columnsOf matches AntsHistory columns for Highest Score and Mode 187', () => {
  assert.deepEqual(
    MD.columnsOf({ mode: 'highest-score' }).map((c) => c.key),
    ['score', 'killed', 'lost', 'hatched']
  );
  assert.deepEqual(
    MD.columnsOf({ mode: '187' }).map((c) => c.key),
    ['killed', 'lost', 'hatched']
  );
});

test('sidesOf and sideTotals compute 2v2 alliances and separate left-early seats', () => {
  const rec = makeRichRecord({
    seats: [
      sampleSeat(0, 'Alice', '', { score: 1500, killed: 8, lost: 4, hatched: 3 }),
      sampleSeat(1, 'Bob', '', { score: 1000, killed: 6, lost: 5, hatched: 2 }),
      sampleSeat(2, 'Finn', 'Hard', { score: 1200, killed: 5, lost: 7, hatched: 1 }),
      sampleSeat(3, 'Leaver', '', { score: 100, killed: 0, lost: 3, hatched: 0, left: true }),
    ],
    rows: [
      { seats: [0, 1], score: 2500, killed: 14, lost: 9, hatched: 5, winner: true },
      { seats: [2], score: 1200, killed: 5, lost: 7, hatched: 1, winner: false },
    ],
  });

  const sides = MD.sidesOf(rec);
  assert.equal(sides.length, 3);
  assert.equal(sides[0].seats.length, 2);
  assert.equal(sides[0].winner, true);
  assert.equal(sides[2].left, true);
  assert.equal(MD.rankedOf(sides).length, 2);

  const cols = MD.columnsOf(rec);
  assert.deepEqual(MD.sideTotals(sides[0], cols), {
    score: 2500,
    killed: 14,
    lost: 9,
    hatched: 5,
  });
});

// =========================================================================
// 2. Proportional Share Bar Percentages
// =========================================================================

test('shareOf uses largest-remainder rounding summing to 100% for score and 187 kills', () => {
  const threeWay = [
    { row: { score: 100, killed: 1 } },
    { row: { score: 100, killed: 1 } },
    { row: { score: 100, killed: 1 } },
  ];
  const sh = MD.shareOf({ mode: 'highest-score' }, threeWay);
  assert.equal(sh.length, 3);
  assert.equal(sh.reduce((a, b) => a + b.percent, 0), 100);
  assert.deepEqual(sh.map((x) => x.percent), [34, 33, 33]);

  const m187 = [
    { row: { score: 0, killed: 15 } },
    { row: { score: 0, killed: 5 } },
  ];
  const sh187 = MD.shareOf({ mode: '187' }, m187);
  assert.deepEqual(sh187.map((x) => x.percent), [75, 25]);

  assert.deepEqual(MD.shareOf({ mode: 'highest-score' }, [{ row: { score: 0, killed: 0 } }]), []);
});

// =========================================================================
// 3. Activity Curve Decoding (web/replay_activity.js parity)
// =========================================================================

test('activitySeriesOf decodes action field, computes weights, smooth curve, and hover tips', () => {
  const rec = makeRichRecord({ seconds: 30 });
  const series = MD.activitySeriesOf(rec);
  assert.ok(series);
  assert.equal(series.deathsOnly, false);
  assert.equal(series.buckets, 6);
  // Bucket 2 has 3 deaths (42) + 1 bomb (10) + 5 hits (10) = 62
  assert.equal(series.weight[2], 3 * 14 + 1 * 10 + 5 * 2);
  assert.equal(series.peakIdx, 2);

  const curve = MD.buildActivityCurve(series);
  assert.ok(curve);
  assert.ok(curve.line.startsWith('M'));
  assert.ok(curve.area.endsWith('Z'));
  const yMid = curve.at(0.45);
  assert.ok(Number.isFinite(yMid) && yMid >= 10 && yMid <= 100);

  // Bucket 2 covers seconds 10..14 -> "0:12" · "3 deaths, 1 bomb"
  const tipPeak = MD.activityTipOf(series, 12);
  assert.equal(tipPeak.time, '0:12');
  assert.equal(tipPeak.what, '3 deaths, 1 bomb');

  // Bucket 0 is quiet
  assert.equal(MD.activityTipOf(series, 1).what, 'quiet');
  // Bucket 1 has 1 death, 1 theft
  assert.equal(MD.activityTipOf(series, 6).what, '1 death, 1 theft');
});

test('activitySeriesOf falls back to deaths when action is absent and rejects malformed payloads', () => {
  const rec = makeRichRecord({ action: undefined, seconds: 720 });
  const series = MD.activitySeriesOf(rec);
  assert.ok(series);
  assert.equal(series.deathsOnly, true);
  assert.ok(series.weight.some((w) => w > 0));
  assert.equal(MD.activityTipOf(series, 0).what, 'no deaths');

  // Malformed action (invalid character '!' & wrong length) + invalid deaths -> null
  assert.equal(
    MD.activitySeriesOf({
      seconds: 60,
      action: { v: 1, s: 5, n: 2, death: 'A!', bomb: 'AA', theft: 'AA', fire: 'AA', hit: 'AA' },
      deaths: { v: 1, k: 'x', d: 'bad' },
    }),
    null
  );
  // Binned deaths (k: 'b') has no timestamps, cannot build activity curve
  assert.equal(
    MD.activitySeriesOf({
      seconds: 60,
      deaths: { v: 1, w: 60, h: 60, n: 5, k: 'b', s: 4, d: encodeCell({ x: 1, y: 1, team: 0, count: 5 }) },
    }),
    null
  );
});

// =========================================================================
// 4. Spatial Death Heatmap Decoding (web/death_map.js parity)
// =========================================================================

test('decodeDeaths parses per-ant (k=x) and binned (k=b) payloads and computes heatfield', () => {
  const rec = makeRichRecord();
  const decoded = MD.decodeDeaths(rec.deaths);
  assert.ok(decoded);
  assert.equal(decoded.w, 60);
  assert.equal(decoded.h, 60);
  assert.equal(decoded.total, 4);
  assert.equal(decoded.squares, false);
  assert.equal(decoded.ants.length, 4);
  assert.equal(decoded.first.t, 48);
  assert.equal(decoded.first.killer, 2);
  assert.equal(decoded.last.t, 714);
  assert.equal(decoded.ants[2].drowned, true);

  const noDrowned = MD.selectDeaths(decoded, { team: -1, drowned: false });
  assert.equal(noDrowned.total, 3);
  const onlyRed = MD.selectDeaths(decoded, { team: 1, drowned: true });
  assert.equal(onlyRed.total, 2);

  const pts = MD.deathPointsOf(decoded, MD.selectDeaths(decoded, { team: -1, drowned: true }));
  const hot = MD.busiestDeathSpot(pts, MD.deathRadiusOf(decoded));
  assert.ok(hot && hot.n >= 2);

  const field = MD.heatField(pts, 60, 60, 2, 2);
  const pixels = MD.heatPixels(field, -1, [[74, 222, 128], [248, 113, 113], [96, 165, 250], [203, 213, 225]], 2.2);
  assert.equal(pixels.length, field.cw * field.ch * 4);
  let nonZeroAlpha = 0;
  for (let i = 3; i < pixels.length; i += 4) if (pixels[i] > 0) nonZeroAlpha++;
  assert.ok(nonZeroAlpha > 0);

  // Binned k='b' aggregate map deaths
  const binned = MD.decodeDeaths({
    v: 1,
    w: 120,
    h: 120,
    n: 25,
    k: 'b',
    s: 4,
    matches: 14,
    map: 'TREASURE.LVL',
    d: encodeCell({ x: 3, y: 4, team: 0, count: 15 }) + encodeCell({ x: 5, y: 6, team: 2, drowned: true, count: 10 }),
  });
  assert.ok(binned);
  assert.equal(binned.squares, true);
  assert.equal(binned.total, 25);
  assert.equal(binned.matches, 14);
  assert.equal(binned.cells.length, 2);

  // Malformed inputs rejected safely
  assert.equal(MD.decodeDeaths({ v: 2, w: 60, h: 60, n: 1, k: 'x', d: 'AAAAAAAAA' }), null);
  assert.equal(MD.decodeDeaths({ v: 1, w: 60, h: 60, n: 1, k: 'x', d: 'short' }), null);
  assert.equal(MD.decodeDeaths({ v: 1, w: 60, h: 60, n: 1, k: 'x', d: 'AAAA!AAAA' }), null);
});

// =========================================================================
// 5. Over-Time Normalization & Special Ants Model
// =========================================================================

test('extractOverTimeModel and specialOf preserve full beta analytics and debt formatting', () => {
  const rec = makeRichRecord();
  const ot = MD.extractOverTimeModel(rec);
  assert.ok(ot);
  assert.equal(ot.step, 300);
  assert.equal(ot.turns, 14405);
  assert.equal(ot.score.maxVal, 1500);
  assert.equal(ot.kills.maxVal, 8);
  assert.equal(ot.leadSegments.length, 2);
  assert.equal(ot.flags.length, 1);
  assert.equal(MD.niceStep(1500, 5), 500);

  const ctx = MD.contextOf(rec);
  const chips = MD.chipsOf(ctx);
  assert.deepEqual(
    chips.map((c) => c.label),
    ['First blood', 'Lead', 'Comeback', 'Busiest']
  );

  const sp = MD.specialOf(ctx);
  assert.ok(sp);
  assert.deepEqual(
    sp.cards.map((c) => c.name),
    ['Swimmer', 'Fire Ant', 'Bomber', 'Thief']
  );
  assert.equal(sp.other.name, 'Food and fighting');
  // Thief card includes negative loot debt (-25 -> "−25")
  const thiefCard = sp.cards.find((c) => c.name === 'Thief');
  const lootCol = thiefCard.cols.find((c) => c.label === 'Loot');
  assert.equal(lootCol.cells[2].n, -25);
  assert.equal(MD.signedNumberText(-25), '\u221225');
});

// =========================================================================
// 6. Full DOM Render, XSS Safety, Map-Wide Deaths Fetch & Offline Fallback
// =========================================================================

test('renderMatchDetail renders all sections, prevents XSS, and fetches map aggregate deaths on demand', async () => {
  const { doc } = createFakeDocument();
  const container = doc.createElement('div');
  doc.body.appendChild(container);

  const xssName = '<script>alert("xss")</script><img src=x onerror=alert(1)>';
  const xssMap = '<svg onload=alert(1)>TREASURE.LVL';
  const rec = makeRichRecord({
    map: xssMap,
    seats: [
      sampleSeat(0, xssName, '', { score: 1500, killed: 8, lost: 4, hatched: 3, winner: true }),
      sampleSeat(1, 'Bob', '', { score: 1000, killed: 6, lost: 5, hatched: 2, winner: true }),
      sampleSeat(2, 'Finn', 'Hard', { score: 1200, killed: 5, lost: 7, hatched: 1 }),
      sampleSeat(3, 'Cocoa', 'Hard', { score: 300, killed: 2, lost: 7, hatched: 0 }),
    ],
  });

  const fetchedUrls = [];
  const fakeFetch = async (url) => {
    fetchedUrls.push(url);
    if (url.includes('/history/deaths?map=')) {
      return {
        ok: true,
        status: 200,
        json: async () => ({
          v: 1,
          w: 60,
          h: 60,
          n: 12,
          k: 'b',
          s: 4,
          matches: 5,
          d: encodeCell({ x: 2, y: 2, team: 0, count: 12 }),
        }),
      };
    }
    return { ok: true, status: 200, json: async () => rec };
  };

  let backClicked = false;
  let watchedFile = '';
  const handle = MD.renderMatchDetail({
    container,
    matchId: rec.id,
    summaryItem: rec,
    serverUrl: 'https://play.playants.org',
    fetcher: fakeFetch,
    helpers: {
      toImageSrc: () => '',
      formatMapLabel: (m) => m,
    },
    onBack: () => {
      backClicked = true;
    },
    onWatchReplay: (file) => {
      watchedFile = file;
    },
  });

  await handle.ready;

  // Fetched full match record
  assert.ok(fetchedUrls.some((u) => u === 'https://play.playants.org/history/' + rec.id));

  // Verify ALL sections rendered
  const renderedSections = container.all((n) => n.getAttribute('data-section')).map((n) => n.getAttribute('data-section'));
  assert.deepEqual(renderedSections, [
    'scoreboard',
    'special',
    'overtime',
    'activity-curve',
    'deaths',
    'activity',
    'about',
  ]);

  // Verify XSS safety: zero <script> elements created, malicious string is plain textContent only
  assert.equal(container.byTag('script').length, 0);
  assert.ok(container.textContent.includes(xssName));

  // Click Watch Replay button
  const watchBtn = container.byClass('md-watch-btn')[0];
  assert.ok(watchBtn);
  watchBtn.click();
  assert.equal(watchedFile, rec.file);

  // Click "All Matches on This Map" toggle in Death Map -> triggers GET /history/deaths?map=...
  const allMatchesBtn = container
    .byTag('button')
    .find((b) => b.textContent === 'All Matches on This Map');
  assert.ok(allMatchesBtn);
  allMatchesBtn.click();
  await new Promise((r) => setImmediate(r));
  assert.ok(fetchedUrls.some((u) => u.includes('/history/deaths?map=')));
  assert.ok(container.textContent.includes('5 matches'));

  // Click Back button
  const backBtn = container.byClass('md-back-btn')[0];
  backBtn.click();
  assert.equal(backClicked, true);

  // Interactive hover on Over-Time chart updates tooltip & crosshair
  const hitArea = container.byClass('md-hit-area')[0];
  assert.ok(hitArea);
  hitArea.dispatchEvent({ type: 'pointermove', clientX: 360 });
  const chartTip = container.byClass('md-chart-tip')[0];
  assert.ok(chartTip && !chartTip.classList.contains('hidden'));
  assert.ok(chartTip.textContent.includes('Score'));
  hitArea.dispatchEvent({ type: 'pointerleave' });
  assert.ok(chartTip.classList.contains('hidden'));

  // Interactive hover on Activity Curve updates tooltip text
  const curveStage = container.byClass('md-curve-stage')[0];
  assert.ok(curveStage);
  curveStage.dispatchEvent({ type: 'pointermove', clientX: 300 });
  assert.ok(curveStage.classList.contains('is-hover'));
  const curveTip = container.byClass('md-curve-tip')[0];
  assert.ok(curveTip && curveTip.textContent.includes('\u00b7'));

  // Legend toggle isolates a single colony line
  const legendBtn = container.byClass('md-legend-btn')[0];
  legendBtn.click();
  assert.equal(legendBtn.getAttribute('aria-pressed'), 'true');

  // Death map Points switch + colony filter pill + non-selectable / non-draggable stage
  const dmStage = container.byClass('md-dm-stage')[0];
  assert.ok(dmStage);
  let dmDragPrevented = false;
  let dmSelectPrevented = false;
  dmStage.dispatchEvent({ type: 'dragstart', preventDefault() { dmDragPrevented = true; } });
  dmStage.dispatchEvent({ type: 'selectstart', preventDefault() { dmSelectPrevented = true; } });
  assert.equal(dmDragPrevented, true, 'md-dm-stage must prevent native dragstart');
  assert.equal(dmSelectPrevented, true, 'md-dm-stage must prevent native selectstart');
  const dmImg = container.byClass('md-dm-img')[0];
  if (dmImg) {
    assert.equal(dmImg.draggable, false);
    assert.equal(dmImg.getAttribute('draggable'), 'false');
  }
  const matchDetailCss = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'match_detail.css'), 'utf8');
  assert.match(matchDetailCss, /\.md-dm-stage \{[^}]*user-select:\s*none/);
  assert.match(matchDetailCss, /\.md-dm-stage \{[^}]*-webkit-user-select:\s*none/);
  assert.match(matchDetailCss, /\.md-dm-img \{[^}]*-webkit-user-drag:\s*none/);
  assert.match(matchDetailCss, /\.md-dm-mini img \{[^}]*-webkit-user-drag:\s*none/);

  const pointsBtn = container.byTag('button').find((b) => b.textContent === 'Points');
  assert.ok(pointsBtn);
  pointsBtn.click();
  assert.ok(container.byClass('md-dm')[0].classList.contains('is-dots'));

  handle.destroy();
});

test('renderMatchDetail renders Mode 187 without Score column/chart and shows error state when offline with no summary', async () => {
  const { doc } = createFakeDocument();
  const container = doc.createElement('div');
  doc.body.appendChild(container);

  const rec187 = makeRichRecord({ mode: '187' });
  delete rec187.details.over_time.score;

  const h1 = MD.renderMatchDetail({
    container,
    matchId: rec187.id,
    serverUrl: 'https://play.playants.org',
    fetcher: async () => ({ ok: true, status: 200, json: async () => rec187 }),
  });
  await h1.ready;

  const boardSec = container.querySelector('[data-section="scoreboard"]');
  const headers = boardSec.byTag('th').map((th) => th.textContent);
  assert.deepEqual(headers, ['Player', 'Killed', 'Lost', 'Hatched']);

  const otSec = container.querySelector('[data-section="overtime"]');
  assert.equal(otSec.byClass('md-chart-svg').length, 1);
  assert.ok(otSec.textContent.includes('Kills Over Time'));
  h1.destroy();

  // Error state with no summaryItem
  const h2 = MD.renderMatchDetail({
    container,
    matchId: 'ants-TREASURE-20261015-051557Z',
    serverUrl: 'https://play.playants.org',
    fetcher: async () => ({ ok: false, status: 503, json: async () => ({ error: 'busy' }) }),
  });
  await h2.ready;
  assert.equal(container.byClass('md-error-panel').length, 1);
  assert.ok(container.textContent.includes('Match Stats Unavailable'));
  h2.destroy();
});

test('renderMatchDetail falls back gracefully when details/deaths/action are absent or server is offline', async () => {
  const { doc } = createFakeDocument();
  const container = doc.createElement('div');
  doc.body.appendChild(container);

  const minimalSummary = {
    id: 'ants-TINY-20261015-051557Z',
    ended: 1792041357,
    map: 'TINY.LVL',
    game: 'v0.11.0',
    turns: 2400,
    seconds: 120,
    mode: '187',
    format: '1v1',
    draw: false,
    result: 'decided',
    recording: 'removed',
    seats: [
      sampleSeat(0, 'Alice', '', { killed: 12, lost: 3, hatched: 1, winner: true }),
      sampleSeat(1, 'Bob', 'Medium', { killed: 3, lost: 12, hatched: 0 }),
    ],
  };

  const failingFetch = async () => {
    throw new Error('ECONNREFUSED');
  };

  const handle = MD.renderMatchDetail({
    container,
    matchId: minimalSummary.id,
    summaryItem: minimalSummary,
    serverUrl: 'http://127.0.0.1:8080',
    fetcher: failingFetch,
  });

  await handle.ready;

  // Renders offline fallback banner + scoreboard + extended stats note + about
  assert.equal(container.byClass('md-banner').length, 1);
  const renderedSections = container.all((n) => n.getAttribute('data-section')).map((n) => n.getAttribute('data-section'));
  assert.deepEqual(renderedSections, ['scoreboard', 'more', 'about']);
  assert.ok(container.textContent.includes('Alice'));
  assert.ok(container.textContent.includes('12 kills'));
  handle.destroy();
});

// =========================================================================
// 7. Match History Clickable Rows & Back Scroll Restoration
// =========================================================================

test('match_history renders clickable accessible rows, keeps 1-click Watch Replay, and restores scroll on Back', async () => {
  const { doc, win } = createFakeDocument();
  const viewHistory = doc.createElement('main');
  viewHistory.id = 'viewHistory';
  const head = doc.createElement('div');
  head.className = 'section-head';
  const historyList = doc.createElement('div');
  historyList.id = 'historyList';
  viewHistory.appendChild(head);
  viewHistory.appendChild(historyList);
  doc.body.appendChild(viewHistory);

  const prevDoc = global.document;
  const prevAntsDetail = global.AntsMatchDetail;
  global.document = doc;

  let detailOpenedId = '';
  let capturedOnBack = null;
  let launchedReplay = '';
  global.AntsMatchDetail = {
    renderMatchDetail(opts) {
      detailOpenedId = opts.matchId;
      capturedOnBack = opts.onBack;
      return { destroy() {} };
    },
  };

  try {
    const rec = makeRichRecord();
    const ctrl = MH.createMatchHistoryController({
      platform: {
        async fetchMatchHistory() {
          return { ok: true, source: 'history', serverUrl: 'http://127.0.0.1:8080', items: [rec] };
        },
      },
      onWatchReplay(file) { launchedReplay = file; },
      toImageSrc: () => '',
      formatMapLabel: (m) => MD.mapTitle(m),
      showToast: () => {},
      buildDisplayLaunchOpts: () => ({}),
    });

    await ctrl.refresh();
    const rows = historyList.byClass('history-row');
    assert.equal(rows.length, 1);
    assert.ok(rows[0].classList.contains('clickable'));
    assert.equal(rows[0].getAttribute('role'), 'button');
    assert.equal(rows[0].getAttribute('tabindex'), '0');

    // Clicking "Watch Replay" button launches replay WITHOUT opening detail
    const watchBtn = rows[0].byTag('button').find((b) => b.textContent === 'Watch Replay');
    assert.ok(watchBtn);
    watchBtn.click();
    await new Promise((r) => setImmediate(r));
    assert.equal(launchedReplay, rec.file);
    assert.equal(detailOpenedId, '');

    // Scroll down, then click the row to open Match Detail
    viewHistory.scrollTop = 340;
    rows[0].click();
    await new Promise((r) => setImmediate(r));
    assert.equal(detailOpenedId, rec.id);
    assert.equal(ctrl.getActiveMatchId(), rec.id);
    assert.ok(historyList.classList.contains('hidden'));
    assert.equal(viewHistory.scrollTop, 0);

    // Click Back restores list visibility and scroll position
    capturedOnBack();
    assert.equal(ctrl.getActiveMatchId(), '');
    assert.ok(!historyList.classList.contains('hidden'));
    assert.equal(viewHistory.scrollTop, 340);

    // Keyboard Enter on row opens match detail
    detailOpenedId = '';
    rows[0].dispatchEvent({ type: 'keydown', key: 'Enter' });
    await new Promise((r) => setImmediate(r));
    assert.equal(detailOpenedId, rec.id);
  } finally {
    global.document = prevDoc;
    global.AntsMatchDetail = prevAntsDetail;
    void win;
  }
});

test('MatchHistoryController defaults to self filter on tab open, clears to all matches, and supports viewing another player', async () => {
  const { doc } = createFakeDocument();
  const viewHistory = doc.createElement('main');
  viewHistory.id = 'viewHistory';
  const sectionHead = doc.createElement('div');
  sectionHead.className = 'section-head';
  const filterBar = doc.createElement('div');
  filterBar.id = 'historyPlayerFilterBar';
  filterBar.className = 'history-filter-bar hidden';
  const historyList = doc.createElement('div');
  historyList.id = 'historyList';
  viewHistory.appendChild(sectionHead);
  viewHistory.appendChild(filterBar);
  viewHistory.appendChild(historyList);
  doc.body.appendChild(viewHistory);

  const prevDoc = global.document;
  global.document = doc;

  const myTaggedMatch = makeRichRecord({
    id: 'match-mine-tagged',
    file: 'match-mine-tagged.antsrep',
    seats: [
      { seat: 0, color: 'Green', name: '[ANT] DChadd', score: 1900, winner: true },
      { seat: 1, color: 'Red', name: 'OtherAce', score: 1200, winner: false },
    ],
  });
  const guestMatch = makeRichRecord({
    id: 'match-guest',
    file: 'match-guest.antsrep',
    seats: [
      { seat: 0, color: 'Green', name: 'Wren (Guest)', score: 1500, winner: true },
      { seat: 1, color: 'Blue', name: 'Guest 482913', score: 1100, winner: false },
    ],
  });
  const otherOnlyMatch = makeRichRecord({
    id: 'match-other',
    file: 'match-other.antsrep',
    seats: [
      { seat: 0, color: 'Green', name: 'OtherAce', score: 2100, winner: true },
      { seat: 1, color: 'Black', name: 'ScoutTwo', score: 900, winner: false },
    ],
  });

  try {
    const ctrl = MH.createMatchHistoryController({
      platform: {
        async fetchMatchHistory() {
          return {
            ok: true,
            source: 'history',
            serverUrl: 'http://127.0.0.1:8080',
            items: [myTaggedMatch, guestMatch, otherOnlyMatch],
          };
        },
      },
      toImageSrc: () => '',
      formatMapLabel: (m) => MD.mapTitle(m),
      showToast: () => {},
      buildDisplayLaunchOpts: () => ({}),
    });

    // Filtering by self name matches [TAG] DChadd and hides unrelated matches
    ctrl.setPlayerFilter('DChadd');
    await ctrl.refresh();
    assert.equal(ctrl.getPlayerFilter(), 'DChadd');
    assert.equal(historyList.byClass('history-row').length, 1);
    assert.ok(!filterBar.classList.contains('hidden'));

    // Clicking Clear in the filter bar reveals all matches and persists across refresh
    const clearBtn = filterBar.byClass('history-filter-clear')[0];
    assert.ok(clearBtn, 'Clear button must render in filter bar');
    assert.equal(clearBtn.title, 'Clear filter to show all matches');
    clearBtn.click();
    assert.equal(ctrl.getPlayerFilter(), '');
    assert.ok(filterBar.classList.contains('hidden'));
    assert.equal(historyList.byClass('history-row').length, 3);
    await ctrl.refresh();
    assert.equal(ctrl.getPlayerFilter(), '');
    assert.equal(historyList.byClass('history-row').length, 3);

    // Right-clicking another player filters to their matches
    ctrl.setPlayerFilter('OtherAce');
    assert.equal(ctrl.getPlayerFilter(), 'OtherAce');
    assert.equal(historyList.byClass('history-row').length, 2);

    // Guest names match exact guest display names without colliding with non-guest accounts
    ctrl.setPlayerFilter('Guest 482913');
    assert.equal(historyList.byClass('history-row').length, 1);
    ctrl.setPlayerFilter('Wren (Guest)');
    assert.equal(historyList.byClass('history-row').length, 1);

    // Player with zero matches gets Show All Matches empty-state CTA
    ctrl.setPlayerFilter('BrandNewPlayer');
    assert.equal(historyList.byClass('history-row').length, 0);
    const showAllBtn = historyList.byTag('button').find((b) => b.textContent === 'Show All Matches');
    assert.ok(showAllBtn, 'Empty filtered state must offer Show All Matches');
    showAllBtn.click();
    await new Promise((r) => setImmediate(r));
    assert.equal(ctrl.getPlayerFilter(), '');
    assert.equal(historyList.byClass('history-row').length, 3);

    // App top-bar Match History tab wires default self filter before switching view
    const appSrc = fs.readFileSync(path.resolve(__dirname, '../renderer/app.js'), 'utf8');
    const tabIdx = appSrc.indexOf("$('tabHistory').addEventListener('click'");
    assert.ok(tabIdx > 0, 'tabHistory listener must exist in app.js');
    const tabBlock = appSrc.slice(tabIdx, tabIdx + 550);
    assert.ok(tabBlock.includes('getActivePlayerName()'), 'tabHistory click must read active player name');
    assert.ok(tabBlock.includes('historyCtrl.setPlayerFilter('), 'tabHistory click must set default player filter');
  } finally {
    global.document = prevDoc;
  }
});

// =========================================================================
// 8. Static Policy & Security Invariants
// =========================================================================

test('match_detail and match_history contain zero XSS sinks, zero legacy orange, and zero forbidden terms', () => {
  const files = [
    path.resolve(__dirname, '../renderer/match_detail.js'),
    path.resolve(__dirname, '../renderer/match_detail.css'),
    path.resolve(__dirname, '../renderer/match_history.js'),
  ];
  const forbidden = ['m', 'i', 'c', 'r', 'o', 's', 'o', 'f', 't'].join('');
  for (const file of files) {
    const src = fs.readFileSync(file, 'utf8');
    assert.ok(!/\b(innerHTML|outerHTML|insertAdjacentHTML)\b/.test(src), 'No HTML sink in ' + path.basename(file));
    assert.ok(!/#db4b13/i.test(src), 'No legacy orange #db4b13 in ' + path.basename(file));
    assert.ok(!src.toLowerCase().includes(forbidden), 'No forbidden term in ' + path.basename(file));
  }
});

test('match_history custom filters: Real Players vs Bots Only, player/map search, mode, and format', () => {
  const matchHistory = require('../renderer/match_history.js');
  const humanVsBot = {
    id: 'm1',
    map: 'TREASURE.LVL',
    mode: 'highest-score',
    format: '2v2',
    seats: [
      { name: '[bLiNd] dAwGy', bot: '' },
      { name: 'Arlo', bot: 'Hard' },
    ],
  };
  const botsOnly = {
    id: 'm2',
    map: 'TINY.LVL',
    mode: '187',
    format: 'ffa4',
    seats: [
      { name: 'Arlo', bot: 'Hard' },
      { name: 'Wren', bot: 'Medium' },
    ],
  };

  assert.equal(matchHistory.matchHasRealPlayer(humanVsBot), true);
  assert.equal(matchHistory.matchIsBotsOnly(humanVsBot), false);
  assert.equal(matchHistory.matchHasRealPlayer(botsOnly), false);
  assert.equal(matchHistory.matchIsBotsOnly(botsOnly), true);

  assert.equal(matchHistory.matchesCustomFilters(humanVsBot, { who: 'people' }), true);
  assert.equal(matchHistory.matchesCustomFilters(botsOnly, { who: 'people' }), false);
  assert.equal(matchHistory.matchesCustomFilters(humanVsBot, { who: 'computers' }), false);
  assert.equal(matchHistory.matchesCustomFilters(botsOnly, { who: 'computers' }), true);
  assert.equal(matchHistory.matchesCustomFilters({ ...humanVsBot, format: '1v2', bot_challenge: true },
    { who: 'challenge', format: 'team' }), true);
  assert.equal(matchHistory.matchesCustomFilters(humanVsBot, { who: 'challenge' }), false);
  assert.equal(matchHistory.matchesCustomFilters({ ...humanVsBot, bot_challenge: true }, { who: 'challenge' }), true);

  assert.equal(matchHistory.matchesCustomFilters(humanVsBot, { q: 'dawgy' }), true);
  assert.equal(matchHistory.matchesCustomFilters(humanVsBot, { q: 'treasure' }), true);
  assert.equal(matchHistory.matchesCustomFilters(botsOnly, { q: 'dawgy' }), false);

  assert.equal(matchHistory.matchesCustomFilters(humanVsBot, { mode: 'highest-score', format: 'team' }), true);
  assert.equal(matchHistory.matchesCustomFilters(humanVsBot, { mode: '187' }), false);
  assert.equal(matchHistory.matchesCustomFilters(botsOnly, { mode: '187', format: 'ffa' }), true);
  assert.equal(matchHistory.matchesCustomFilters(botsOnly, { format: '1v1' }), false);
});

test('Issue #54: Match History rows include direct Copy Link button alongside Watch Replay and Stats (Electron & web parity)', async () => {
  assert.equal(
    MH.buildCanonicalMatchUrl('https://play.playants.org/', 'ants-TREASURE-20260402-191522Z'),
    'https://play.playants.org/match?id=ants-TREASURE-20260402-191522Z'
  );
  assert.equal(
    MH.buildCanonicalMatchUrl('', 'ants-TINY-20260402-191522Z'),
    'https://play.playants.org/match?id=ants-TINY-20260402-191522Z'
  );
  assert.equal(MH.buildCanonicalMatchUrl('https://play.playants.org', ''), '');

  const { doc, win } = createFakeDocument();
  const viewHistory = doc.createElement('main');
  viewHistory.id = 'viewHistory';
  const head = doc.createElement('div');
  head.className = 'section-head';
  const historyList = doc.createElement('div');
  historyList.id = 'historyList';
  viewHistory.appendChild(head);
  viewHistory.appendChild(historyList);
  doc.body.appendChild(viewHistory);

  const copiedTexts = [];
  const toasts = [];
  let detailOpened = false;
  win.navigator.clipboard = {
    writeText: async (txt) => {
      copiedTexts.push(txt);
    },
  };

  const prevDoc = global.document;
  const prevAntsDetail = global.AntsMatchDetail;
  global.document = doc;
  global.AntsMatchDetail = {
    renderMatchDetail() {
      detailOpened = true;
      return { destroy() {} };
    },
  };

  try {
    const rec = makeRichRecord();
    const ctrl = MH.createMatchHistoryController({
      platform: {
        async fetchMatchHistory() {
          return { ok: true, source: 'history', serverUrl: 'https://play.playants.org', items: [rec] };
        },
        async launchGame() { return { ok: true }; },
      },
      toImageSrc: () => '',
      formatMapLabel: (m) => MD.mapTitle(m),
      showToast: (msg, isErr) => toasts.push({ msg, isErr: Boolean(isErr) }),
      buildDisplayLaunchOpts: () => ({}),
    });

    await ctrl.refresh();
    const rows = historyList.byClass('history-row');
    assert.equal(rows.length, 1);

    const buttons = rows[0].byTag('button');
    const watchBtn = buttons.find((b) => b.textContent === 'Watch Replay');
    const copyBtn = buttons.find((b) => b.textContent === 'Copy Link');
    const statsBtn = buttons.find((b) => b.classList.contains('history-stats-hint'));
    assert.ok(watchBtn, 'Watch Replay button must exist');
    assert.ok(copyBtn, 'Direct Copy Link button must exist on Match History row');
    assert.ok(statsBtn, 'Stats button must exist');

    copyBtn.click();
    await new Promise((r) => setImmediate(r));
    assert.deepEqual(copiedTexts, [`https://play.playants.org/match?id=${encodeURIComponent(rec.id)}`]);
    assert.equal(copyBtn.textContent, 'Copied!');
    assert.equal(copyBtn.classList.contains('is-copied'), true);
    assert.equal(detailOpened, false, 'Clicking Copy Link must not open Match Detail');
    assert.ok(toasts.some((t) => !t.isErr && /copied/i.test(t.msg)));
  } finally {
    global.document = prevDoc;
    global.AntsMatchDetail = prevAntsDetail;
  }

  // Standalone web/matches.html & web/matches.css parity
  const repoRoot = path.resolve(__dirname, '..', '..');
  const webMatchesHtml = fs.readFileSync(path.join(repoRoot, 'web', 'matches.html'), 'utf8');
  const webMatchesCss = fs.readFileSync(path.join(repoRoot, 'web', 'matches.css'), 'utf8');
  assert.ok(webMatchesHtml.includes("el('button', 'btn sm copy-link', 'Copy Link')"), 'web/matches.html must render Copy Link button on cards');
  assert.ok(webMatchesHtml.includes("'Copied!'"), 'web/matches.html must display Copied! feedback');
  assert.ok(webMatchesCss.includes('.m .copy-link'), 'web/matches.css must style .copy-link above the full-card link overlay');
});

test('Issue #255: clicking × Clear on the player filter banner clears playerFilter and refreshes all unfiltered matches', async () => {
  const { doc } = createFakeDocument();
  const viewHistory = doc.createElement('main');
  viewHistory.id = 'viewHistory';
  const head = doc.createElement('div');
  head.className = 'section-head';
  const historyList = doc.createElement('div');
  historyList.id = 'historyList';
  viewHistory.appendChild(head);
  viewHistory.appendChild(historyList);
  doc.body.appendChild(viewHistory);

  const recDawgy = {
    ...makeRichRecord(),
    id: 'ants-TREASURE-20261216-010000Z',
    seats: [
      { name: 'dAwGy', kind: 'human', winner: true, score: 1500 },
      { name: 'Arlo', kind: 'bot', winner: false, score: 900 },
    ],
  };
  const recOther = {
    ...makeRichRecord(),
    id: 'ants-RING-20261216-020000Z',
    map: 'RING.LVL',
    seats: [
      { name: 'Maple', kind: 'human', winner: true, score: 1700 },
      { name: 'Wren', kind: 'human', winner: false, score: 1200 },
    ],
  };

  const queries = [];
  const prevDoc = global.document;
  global.document = doc;
  try {
    const ctrl = MH.createMatchHistoryController({
      platform: {
        async fetchMatchHistory(opts) {
          queries.push({ ...opts });
          const filtered = opts && opts.q === 'dAwGy' ? [recDawgy] : [recDawgy, recOther];
          return {
            ok: true,
            source: 'history',
            serverUrl: 'https://play.playants.org',
            items: filtered,
            total: filtered.length,
          };
        },
        async launchGame() { return { ok: true }; },
      },
      toImageSrc: () => '',
      formatMapLabel: (m) => MD.mapTitle(m),
      showToast: () => {},
      buildDisplayLaunchOpts: () => ({}),
    });

    // 1. Enter Match History filtered to self/player ("dAwGy")
    ctrl.setPlayerFilter('dAwGy');
    await ctrl.refresh();
    assert.equal(queries.length, 1);
    assert.equal(queries[0].q, 'dAwGy');
    assert.equal(historyList.byClass('history-row').length, 1);

    const filterBar = doc.getElementById('historyPlayerFilterBar');
    assert.ok(filterBar && !filterBar.classList.contains('hidden'), 'player filter banner must be visible');
    const clearBannerBtn = filterBar.byClass('history-filter-clear')[0];
    assert.ok(clearBannerBtn, '× Clear button must render inside the player filter banner');

    // 2. Click × Clear on the banner -> clears playerFilter AND refreshes full unfiltered match list
    clearBannerBtn.click();
    await new Promise((r) => setImmediate(r));
    assert.equal(ctrl.getPlayerFilter(), '');
    assert.equal(queries.length, 2, 'banner × Clear must trigger fetchMatchHistory refresh');
    assert.equal(queries[1].q, '');
    assert.equal(queries[1].who, 'all');
    assert.equal(queries[1].limit, 50);
    assert.equal(filterBar.classList.contains('hidden'), true, 'banner must hide after clearing');
    assert.equal(historyList.byClass('history-row').length, 2, 'all unfiltered matches must render');

    // 3. Empty-state "Show All Matches" button also refreshes unfiltered matches
    ctrl.setPlayerFilter('NobodyHere');
    await ctrl.refresh();
    assert.equal(historyList.byClass('history-row').length, 0);
    const emptyShowAll = historyList.byTag('button').find((b) => b.textContent === 'Show All Matches');
    assert.ok(emptyShowAll, 'Show All Matches button must appear in empty player-filtered state');
    emptyShowAll.click();
    await new Promise((r) => setImmediate(r));
    assert.equal(ctrl.getPlayerFilter(), '');
    assert.equal(historyList.byClass('history-row').length, 2);
  } finally {
    global.document = prevDoc;
  }
});

test('History pages use the filtered count and show server errors for player searches', async () => {
  const { doc } = createFakeDocument();
  const prevDoc = global.document;
  global.document = doc;
  try {
    for (const id of ['viewHistory', 'historyFilterControls', 'historyPlayerFilterBar', 'historyList',
      'historyWhoTabs', 'historyPager', 'historyPrevious', 'historyNext', 'historyCountChip']) {
      const node = doc.createElement(id === 'historyNext' || id === 'historyPrevious' ? 'button' : 'div');
      node.id = id;
      doc.body.appendChild(node);
    }
    const queries = [];
    const ctrl = MH.createMatchHistoryController({
      platform: {
        async fetchMatchHistory(opts) {
          queries.push(opts);
          if (opts.q) return { ok: false, error: 'Please narrow this search' };
          return { ok: true, items: Array(opts.offset ? 1 : 50).fill(makeRichRecord()), count: 51, total: 2628 };
        },
      },
      toImageSrc: () => '',
      formatMapLabel: (m) => MD.mapTitle(m),
    });
    const previous = doc.getElementById('historyPrevious');
    const next = doc.getElementById('historyNext');
    const chip = doc.getElementById('historyCountChip');
    await ctrl.refresh();
    assert.equal(chip.textContent, 'Showing 1–50 of 51');
    assert.equal(previous.disabled, true);
    next.click();
    await new Promise((resolve) => setImmediate(resolve));
    assert.equal(chip.textContent, 'Showing 51–51 of 51');
    assert.equal(next.disabled, true);
    previous.click();
    await new Promise((resolve) => setImmediate(resolve));
    assert.deepEqual(queries.map((q) => q.offset), [0, 50, 0]);
    next.click();
    await new Promise((resolve) => setImmediate(resolve));
    doc.getElementById('historyWhoTabs').dispatchEvent({
      type: 'click', target: { closest: () => ({ getAttribute: () => 'people' }) },
    });
    await new Promise((resolve) => setImmediate(resolve));
    assert.equal(queries.at(-1).offset, 0);
    next.click();
    await new Promise((resolve) => setImmediate(resolve));
    assert.equal(queries.at(-1).who, 'people');
    assert.equal(queries.at(-1).offset, 50);
    ctrl.setPlayerFilter('Ann');
    await ctrl.refresh();
    assert.equal(doc.getElementById('historyList').byClass('empty-state-box')[0].textContent, 'Please narrow this search');
    assert.ok(doc.getElementById('historyPager').classList.contains('hidden'));
  } finally {
    global.document = prevDoc;
  }
});
