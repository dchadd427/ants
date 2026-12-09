'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const {
  computeLobbyPool,
  parseRoomSlot,
  roomCodeForSlot,
  computeSlotLayout,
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
