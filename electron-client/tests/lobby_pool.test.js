'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const {
  computeLobbyPool,
  parseRoomSlot,
  roomCodeForSlot,
  describeLiveMatchSpectate,
  computeSlotLayout,
  createLobbyHandoff,
  DEFAULT_BASE_SIZE,
  DEFAULT_STEP_SIZE,
  DEFAULT_BATCH_SIZE,
} = require('../src/lobby_pool');

test('defaults to 25 total slots when 0 lobbies are taken', () => {
  assert.equal(DEFAULT_BASE_SIZE, 25);
  assert.equal(DEFAULT_STEP_SIZE, 10);
  assert.equal(DEFAULT_BATCH_SIZE, 25);
  assert.deepEqual(computeLobbyPool(0), {
    totalSlots: 25,
    takenCount: 0,
    emptySlots: 25,
  });
});

test('stays at 25 total slots while fewer than 25 rooms are taken', () => {
  assert.deepEqual(computeLobbyPool(1), { totalSlots: 25, takenCount: 1, emptySlots: 24 });
  assert.deepEqual(computeLobbyPool(12), { totalSlots: 25, takenCount: 12, emptySlots: 13 });
  assert.deepEqual(computeLobbyPool(24), { totalSlots: 25, takenCount: 24, emptySlots: 1 });
});

test('adds 10 rooms each time the pool fills (25 -> 35 -> 45 -> 55)', () => {
  assert.deepEqual(computeLobbyPool(25), { totalSlots: 35, takenCount: 25, emptySlots: 10 });
  assert.deepEqual(computeLobbyPool(26), { totalSlots: 35, takenCount: 26, emptySlots: 9 });
  assert.deepEqual(computeLobbyPool(34), { totalSlots: 35, takenCount: 34, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool(35), { totalSlots: 45, takenCount: 35, emptySlots: 10 });
  assert.deepEqual(computeLobbyPool(44), { totalSlots: 45, takenCount: 44, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool(45), { totalSlots: 55, takenCount: 45, emptySlots: 10 });
});

test('returns to 25 when taken dips back below 25', () => {
  assert.equal(computeLobbyPool(35).totalSlots, 45);
  assert.equal(computeLobbyPool(25).totalSlots, 35);
  assert.equal(computeLobbyPool(24).totalSlots, 25);
  assert.equal(computeLobbyPool(12).totalSlots, 25);
});

test('handles negative, NaN, float, and non-numeric inputs safely', () => {
  assert.deepEqual(computeLobbyPool(-5), { totalSlots: 25, takenCount: 0, emptySlots: 25 });
  assert.deepEqual(computeLobbyPool(Number.NaN), { totalSlots: 25, takenCount: 0, emptySlots: 25 });
  assert.deepEqual(computeLobbyPool(Number.POSITIVE_INFINITY), { totalSlots: 25, takenCount: 0, emptySlots: 25 });
  assert.deepEqual(computeLobbyPool(24.9), { totalSlots: 25, takenCount: 24, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool('invalid'), { totalSlots: 25, takenCount: 0, emptySlots: 25 });
});

test('supports custom baseSize/stepSize and falls back to 25/10 for invalid values', () => {
  assert.deepEqual(computeLobbyPool(9, 10, 5), { totalSlots: 10, takenCount: 9, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool(10, 10, 5), { totalSlots: 15, takenCount: 10, emptySlots: 5 });
  assert.deepEqual(computeLobbyPool(25, 0, -5), { totalSlots: 35, takenCount: 25, emptySlots: 10 });
});

test('maintains pool invariants across 0..200 taken slots', () => {
  for (let taken = 0; taken <= 200; taken += 1) {
    const pool = computeLobbyPool(taken, 25, 10);
    assert.equal(pool.takenCount, taken);
    assert.equal(pool.totalSlots, pool.takenCount + pool.emptySlots);
    assert.ok(pool.totalSlots >= 25);
    assert.equal((pool.totalSlots - 25) % 10, 0);
    assert.ok(pool.emptySlots >= 1);
    if (taken >= 25) assert.ok(pool.emptySlots <= 10);
  }
});

test('parseRoomSlot and roomCodeForSlot encode and decode numbered slots', () => {
  assert.equal(parseRoomSlot('room-1'), 1);
  assert.equal(parseRoomSlot('room-42'), 42);
  assert.equal(parseRoomSlot('p7-abc123'), 7);
  assert.equal(parseRoomSlot('bot-12'), 12);
  assert.equal(parseRoomSlot('abc-def'), 0);
  assert.equal(parseRoomSlot('room-0'), 0);

  const pubCode = roomCodeForSlot(5, false);
  assert.equal(pubCode, 'room-5');
  assert.equal(parseRoomSlot(pubCode), 5);

  const privCode = roomCodeForSlot(9, true);
  assert.match(privCode, /^p9-[a-z0-9]{12}$/);
  assert.equal(parseRoomSlot(privCode), 9);

  // Verify CSPRNG produces distinct 12-char codes without collisions
  const seen = new Set();
  for (let i = 0; i < 50; i++) {
    const code = roomCodeForSlot(3, true);
    assert.match(code, /^p3-[abcdefghjkmnpqrstuvwxyz23456789]{12}$/);
    seen.add(code);
  }
  assert.equal(seen.size, 50);
});

test('computeSlotLayout picks first available slot and builds strictly ordered 1..25 unified slots', () => {
  const layout = computeSlotLayout(
    [
      { code: 'room-1', host: 'Alice', map: 'TREASURE.LVL' },
      { private: true, slot: 3, host: 'Bob', map: 'TINY.LVL' },
    ],
    [{ id: 'TINY-20261205-000000Z', slot: 4, map: 'TINY.LVL' }]
  );
  assert.equal(layout.totalSlots, 25);
  assert.equal(layout.takenCount, 3);
  assert.equal(layout.emptySlots, 22);
  assert.equal(layout.firstAvailableSlot, 2);
  assert.deepEqual(layout.occupiedSlots, [1, 3, 4]);
  assert.ok(!layout.emptySlotNumbers.includes(1));
  assert.ok(layout.emptySlotNumbers.includes(2));
  assert.ok(!layout.emptySlotNumbers.includes(3));
  assert.ok(!layout.emptySlotNumbers.includes(4));
  assert.ok(layout.emptySlotNumbers.includes(25));

  assert.equal(layout.slots.length, 25);
  assert.deepEqual(
    layout.slots.map((entry) => entry.slot),
    Array.from({ length: 25 }, (_, i) => i + 1)
  );
  assert.equal(layout.slots[0].kind, 'open');
  assert.equal(layout.slots[0].item.host, 'Alice');
  assert.equal(layout.slots[1].kind, 'empty');
  assert.equal(layout.slots[1].item, null);
  assert.equal(layout.slots[2].kind, 'open');
  assert.equal(layout.slots[2].item.host, 'Bob');
  assert.equal(layout.slots[3].kind, 'live');
  assert.equal(layout.slots[3].item.id, 'TINY-20261205-000000Z');
  assert.equal(layout.slots[24].kind, 'empty');
});

test('computeSlotLayout expands 25 -> 35 -> 45 in strict numerical order when slots fill', () => {
  const lobbies25 = Array.from({ length: 25 }, (_, i) => ({
    code: `room-${i + 1}`,
    host: `Player${i + 1}`,
    map: 'TINY.LVL',
  }));
  const expanded35 = computeSlotLayout(lobbies25, []);
  assert.equal(expanded35.totalSlots, 35);
  assert.equal(expanded35.takenCount, 25);
  assert.equal(expanded35.emptySlots, 10);
  assert.equal(expanded35.firstAvailableSlot, 26);
  assert.equal(expanded35.slots.length, 35);
  assert.deepEqual(
    expanded35.slots.map((e) => e.slot),
    Array.from({ length: 35 }, (_, i) => i + 1)
  );
  assert.ok(expanded35.slots.slice(0, 25).every((e) => e.kind === 'open'));
  assert.ok(expanded35.slots.slice(25, 35).every((e) => e.kind === 'empty'));

  const live10 = Array.from({ length: 10 }, (_, i) => ({
    id: `TINY-LIVE-${i + 1}`,
    slot: 26 + i,
    map: 'TINY.LVL',
  }));
  const expanded45 = computeSlotLayout(lobbies25, live10);
  assert.equal(expanded45.totalSlots, 45);
  assert.equal(expanded45.takenCount, 35);
  assert.equal(expanded45.emptySlots, 10);
  assert.equal(expanded45.firstAvailableSlot, 36);
  assert.deepEqual(
    expanded45.slots.map((e) => e.slot),
    Array.from({ length: 45 }, (_, i) => i + 1)
  );
  assert.ok(expanded45.slots.slice(25, 35).every((e) => e.kind === 'live'));
  assert.ok(expanded45.slots.slice(35, 45).every((e) => e.kind === 'empty'));
});

test('computeSlotLayout handles high explicit slot numbers and non-numbered codes cleanly', () => {
  const layout = computeSlotLayout(
    [
      { code: 'room-27', host: 'HighSlot', map: 'TINY.LVL' },
      { code: 'custom-code', host: 'CustomHost', map: 'SMALL.LVL' },
    ],
    []
  );
  assert.equal(layout.totalSlots, 35);
  assert.equal(layout.slots.length, 35);
  assert.deepEqual(
    layout.slots.map((e) => e.slot),
    Array.from({ length: 35 }, (_, i) => i + 1)
  );
  assert.equal(layout.slots[0].kind, 'open');
  assert.equal(layout.slots[0].item.host, 'CustomHost');
  assert.equal(layout.slots[26].kind, 'open');
  assert.equal(layout.slots[26].item.host, 'HighSlot');
  assert.equal(layout.slots[1].kind, 'empty');
});

test('Issue #494: computeSlotLayout keeps slot #1 as live In Match throughout 0..30s delay, FoW empty-id matches, and launch cache straddles', () => {
  // 1. Delayed 0..30s 2+ human match in Lobby #1 (spectatable: false, live_delay_remaining_s: 28)
  const delayedSlot1 = computeSlotLayout(
    [],
    [
      {
        id: 'TREASURE-20261219-210000Z',
        slot: 1,
        map: 'TREASURE.LVL',
        players: ['Green (Alice)', 'Red (Bob)'],
        spectatable: false,
        live_delay_remaining_s: 28,
      },
    ]
  );
  assert.equal(delayedSlot1.takenCount, 1);
  assert.equal(delayedSlot1.firstAvailableSlot, 2);
  assert.equal(delayedSlot1.slots[0].slot, 1);
  assert.equal(delayedSlot1.slots[0].kind, 'live');
  assert.equal(delayedSlot1.slots[0].item.spectatable, false);
  assert.ok(!delayedSlot1.emptySlotNumbers.includes(1));

  // 2. Non-streamable Fog-of-War numbered slot match (id: '', fog: true, spectatable: false)
  const fogSlot1 = computeSlotLayout(
    [],
    [
      {
        id: '',
        slot: 1,
        map: 'TINY.LVL',
        fog: true,
        players: ['Green (Alice)', 'Red (Bob)'],
        spectatable: false,
        live_delay_remaining_s: 0,
      },
    ]
  );
  assert.equal(fogSlot1.takenCount, 1);
  assert.equal(fogSlot1.firstAvailableSlot, 2);
  assert.equal(fogSlot1.slots[0].kind, 'live');
  assert.equal(fogSlot1.slots[0].item.fog, true);

  // 3. 1s cache straddle where /lobbies still reports room-1 starting while /live already reports slot 1 running
  const straddle = computeSlotLayout(
    [{ code: 'room-1', slot: 1, host: 'Alice', map: 'TREASURE.LVL', starting: true }],
    [{ id: 'TREASURE-20261219-210000Z', slot: 1, map: 'TREASURE.LVL', spectatable: false, live_delay_remaining_s: 30 }]
  );
  assert.equal(straddle.takenCount, 1);
  assert.equal(straddle.lobbies.length, 0);
  assert.equal(straddle.live.length, 1);
  assert.equal(straddle.slots[0].slot, 1);
  assert.equal(straddle.slots[0].kind, 'live');
  assert.equal(straddle.slots[1].slot, 2);
  assert.equal(straddle.slots[1].kind, 'empty');

  const differentShards = computeSlotLayout(
    [{ code: 'room-1', shard: 'a' }], [{ slot: 1, shard: 'b', id: 'b/live' }]
  );
  assert.equal(differentShards.takenCount, 2);
  assert.equal(differentShards.slots[0].kind, 'live');
  assert.equal(differentShards.slots[1].kind, 'open');
  assert.equal(straddle.firstAvailableSlot, 2);
});

test('Issue #494: describeLiveMatchSpectate tracks 0..30s anti-ghosting delay, smooth between-poll countdown, FoW lock, and 30s+ unlock', () => {
  // Initial 30s delay window
  assert.deepEqual(
    describeLiveMatchSpectate({
      id: 'TINY-20261219-210000Z',
      spectatable: false,
      live_delay_remaining_s: 24,
      turns: 120,
    }),
    {
      spectatable: false,
      delayed: true,
      delayRemainingS: 24,
      fogLocked: false,
      label: 'Spectate in 24s',
    }
  );

  // Between-poll elapsed tick clamps at >= 1s until server confirms spectatable: true (and pauses hold countdown steady)
  assert.equal(
    describeLiveMatchSpectate(
      { id: 'TINY-20261219-210000Z', spectatable: false, live_delay_remaining_s: 3, turns: 540 },
      { fetchedAtMs: 1000, nowMs: 3200 }
    ).label,
    'Spectate in 1s'
  );
  assert.equal(
    describeLiveMatchSpectate(
      { id: 'TINY-20261219-210000Z', spectatable: false, live_delay_remaining_s: 2, turns: 560 },
      { fetchedAtMs: 1000, nowMs: 9000 }
    ).delayRemainingS,
    1
  );
  assert.equal(
    describeLiveMatchSpectate(
      { id: 'TINY-20261219-210000Z', spectatable: false, live_delay_remaining_s: 18, turns: 240, paused: true },
      { fetchedAtMs: 1000, nowMs: 5000 }
    ).delayRemainingS,
    18
  );

  // 30s+ unlocked transition & legacy server compatibility
  assert.deepEqual(
    describeLiveMatchSpectate({
      id: 'TINY-20261219-210000Z',
      spectatable: true,
      live_delay_remaining_s: 0,
      turns: 620,
    }),
    {
      spectatable: true,
      delayed: false,
      delayRemainingS: 0,
      fogLocked: false,
      label: 'Spectate',
    }
  );
  assert.equal(describeLiveMatchSpectate({ id: 'LEGACY-ID' }).spectatable, true);

  // Fog-of-War active slot match (permanently non-spectatable while running)
  assert.deepEqual(
    describeLiveMatchSpectate({
      id: '',
      fog: true,
      spectatable: false,
      live_delay_remaining_s: 0,
    }),
    {
      spectatable: false,
      delayed: false,
      delayRemainingS: 0,
      fogLocked: true,
      label: 'Fog of War',
    }
  );
});

test('Issue #494: buildLiveMatchCard renders IN MATCH badge, disabled "Spectate in Xs" button during 0..30s delay, and unlocks Spectate at 30s+', async () => {
  const appSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'app.js'), 'utf8');
  function extractFn(name) {
    const asyncStart = appSrc.indexOf(`async function ${name}(`);
    const start = asyncStart !== -1 ? asyncStart : appSrc.indexOf(`function ${name}(`);
    assert.ok(start !== -1, `Expected ${name} in app.js`);
    let depth = 0;
    for (let i = appSrc.indexOf('{', start); i < appSrc.length; i++) {
      if (appSrc[i] === '{') depth++;
      else if (appSrc[i] === '}' && --depth === 0) return appSrc.slice(start, i + 1);
    }
    throw new Error(`Unterminated ${name}`);
  }
  function makeEl(tag, className = '', text = '') {
    return {
      tag,
      className,
      text,
      disabled: false,
      title: '',
      attrs: {},
      events: {},
      children: [],
      style: {},
      dataset: {},
      get textContent() {
        return (this.text || '') + this.children.map((c) => c.textContent || '').join('');
      },
      set textContent(v) {
        this.text = String(v);
      },
      appendChild(child) {
        this.children.push(child);
        return child;
      },
      setAttribute(k, v) {
        this.attrs[k] = v;
      },
      addEventListener(ev, fn) {
        this.events[ev] = fn;
      },
    };
  }
  const flatten = (n) => [n, ...(n.children || []).flatMap(flatten)];
  const launches = [];
  const ctx = {
    window: { AntsLobbyPool: require('../src/lobby_pool') },
    state: { hub: { online: true }, lobby: { lighting: 0 }, gameRunning: false, hubViewMode: '', hubFilter: '' },
    openViewer(kind, liveId) {
      assert.equal(kind, 'spectate');
      launches.push({ liveId });
    },
    el: makeEl,
    document: { createTextNode: (t) => makeEl('#text', '', t) },
    buildTileArtImg: () => makeEl('img'),
    bindLiveStats: () => {},
    parseLivePlayerEntry: (raw, idx) => ({ seat: idx, name: String(raw || 'Player'), bot: false }),
    createEyeIconSvg: () => makeEl('svg'),
    buildMapThumb: () => makeEl('img'),
    buildFowBadge: (f) => makeEl('span', f ? 'badge fow-on' : 'badge fow-off', f ? 'FOW ON' : 'FOW OFF'),
    appendNameWithTagSafe: (n, t) => {
      n.textContent = t;
    },
    formatMapLabel: (m) => m || '',
    formatMatchClock: (s) => `00:${String(Math.floor(s)).padStart(2, '0')}`,
    buildCommonDisplayLaunchOpts: () => ({}),
    sendHubPresence: () => {},
    showToast: () => {},
  };
  vm.createContext(ctx);
  for (const fnName of ['appendSeatIdentity', 'liveMatchStats', 'buildLiveMatchCard', 'buildLiveMatchCardSig', 'spectateLiveMatch']) {
    vm.runInContext(extractFn(fnName), ctx);
  }

  const delayedMatch = {
    id: 'TREASURE-20261219-210000Z',
    slot: 1,
    map: 'TREASURE.LVL',
    mode: 'highest-score',
    fog: false,
    seconds: 6,
    turns: 120,
    spectatable: false,
    live_delay_remaining_s: 24,
    players: ['Green (Alice)', 'Red (Bob)'],
  };

  const delayedCard = ctx.buildLiveMatchCard(delayedMatch);
  const liveBadge = flatten(delayedCard).find((n) => n.className === 'badge live');
  assert.ok(liveBadge);
  assert.match(liveBadge.textContent, /IN MATCH/);
  assert.doesNotMatch(delayedCard.textContent, /CLAIM THIS COLONY|\+ HOST/);

  const delayedBtn = flatten(delayedCard).find((n) => n.tag === 'button');
  assert.ok(delayedBtn);
  assert.equal(delayedBtn.disabled, true);
  assert.equal(delayedBtn.attrs['aria-disabled'], 'true');
  assert.match(delayedBtn.className, /is-delayed/);
  assert.equal(delayedBtn.textContent, 'Spectate in 24s');
  assert.equal(delayedBtn.events.click, undefined);

  // Direct call to spectateLiveMatch while delayed is also blocked
  await ctx.spectateLiveMatch(delayedMatch);
  assert.equal(launches.length, 0);

  // Signature updates every second of countdown and when unlocking at 30s+
  const readyMatch = { ...delayedMatch, seconds: 31, turns: 620, spectatable: true, live_delay_remaining_s: 0 };
  assert.notEqual(
    ctx.buildLiveMatchCardSig(delayedMatch),
    ctx.buildLiveMatchCardSig({ ...delayedMatch, live_delay_remaining_s: 23 })
  );
  assert.notEqual(ctx.buildLiveMatchCardSig(delayedMatch), ctx.buildLiveMatchCardSig(readyMatch));

  const readyCard = ctx.buildLiveMatchCard(readyMatch);
  const readyBtn = flatten(readyCard).find((n) => n.tag === 'button');
  assert.ok(readyBtn);
  assert.equal(readyBtn.disabled, false);
  assert.equal(readyBtn.textContent, 'Spectate');
  assert.equal(typeof readyBtn.events.click, 'function');
  await readyBtn.events.click();
  assert.equal(launches.length, 1);
  assert.equal(launches[0].liveId, 'TREASURE-20261219-210000Z');
});

test('launch survives two missing polls and hands the same slot to live once', () => {
  const update = createLobbyHandoff();
  const room = { code: 'room-7', shard: 'a', starting: true };
  const match = { slot: 7, shard: 'a', id: '', spectatable: false };
  update([room], [], 0);
  for (const now of [2000, 4000]) {
    const { layout } = update([], [], now);
    assert.equal(layout.slots[6].item.starting, true);
    assert.equal(layout.emptySlotNumbers.includes(7), false);
    assert.equal(layout.takenCount, 1);
  }
  assert.equal(update([], [match], 6000).layout.slots[6].kind, 'live');
  assert.equal(update([], [], 6100).layout.slots[6].kind, 'empty');
});

test('missing launch expires on a fixed deadline and releases Quick Host', () => {
  const update = createLobbyHandoff();
  update([{ private: true, slot: 1, starting: true }], [], 0);
  const { expiresAt } = update([], [], 2000);
  assert.equal(expiresAt, 7000);
  assert.equal(update([], [], 6999).layout.firstAvailableSlot, 2);
  assert.equal(update([], [], 7000).layout.firstAvailableSlot, 1);
});

test('waiting rooms and cancelled starts clear immediately, including after a gap', () => {
  const update = createLobbyHandoff();
  const room = { code: 'room-1' };
  update([room], [], 0);
  assert.equal(update([], [], 1).layout.takenCount, 0);
  update([{ ...room, starting: true }], [], 2);
  update([], [], 3);
  assert.equal(update([room], [], 4).layout.slots[0].item.starting, undefined);
  assert.equal(update([], [], 5).layout.takenCount, 0);
});

test('same numbered rooms on different shards keep their display slots through launch', () => {
  const update = createLobbyHandoff();
  const a = { shard: 'a', slot: 3, starting: true };
  const b = { shard: 'b', slot: 3, starting: true };
  update([a, b], [], 0);
  const match = { shard: 'b', slot: 3, id: 'b/new' };
  const { layout } = update([], [match], 1);
  assert.equal(layout.slots[2].item.shard, 'a');
  assert.equal(layout.slots[0].item.id, match.id);
  assert.equal(update([a], [match], 2).layout.takenCount, 2);
});

test('web renderer expires the hold without another poll and resets on server change', () => {
  const app = fs.readFileSync(path.join(__dirname, '../renderer/app.js'), 'utf8');
  const pool = fs.readFileSync(path.join(__dirname, '../src/lobby_pool.js'), 'utf8');
  const state = { hubFilter: 'all', hub: { serverUrl: 'a', lobbies: [], live: [] } };
  let now = 0;
  let timer;
  const context = vm.createContext({
    state, POOL_BASE_SIZE: 25, POOL_STEP_SIZE: 10,
    performance: { now: () => now },
    setTimeout(fn, delay) { timer = { fn, delay }; return timer; },
    clearTimeout(id) { if (id === timer) timer = undefined; },
    $: () => ({ classList: { toggle() {} } }),
    renderAllRoomsUnified() {},
  });
  vm.runInContext('window = globalThis;', context);
  vm.runInContext(pool, context);
  vm.runInContext(app.slice(app.indexOf('let handoffServer;'), app.indexOf('function buildMapThumb(')), context);
  const launch = () => {
    state.hub.lobbies = [{ slot: 4, starting: true }];
    context.renderHubView();
    state.hub.lobbies = [];
    context.renderHubView();
    assert.equal(state.hub.layout.slots[3].item.starting, true);
    assert.equal(state.hub.lobbies.length, 0);
  };
  launch();
  now += timer.delay;
  timer.fn();
  assert.equal(state.hub.layout.slots[3].kind, 'empty');
  launch();
  state.hub.serverUrl = 'b';
  context.renderHubView();
  assert.equal(state.hub.layout.slots[3].kind, 'empty');
  assert.equal(timer, undefined);
});
