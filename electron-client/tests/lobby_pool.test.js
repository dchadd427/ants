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

test('defaults to 50 total slots when 0 lobbies are taken', () => {
  assert.equal(DEFAULT_BASE_SIZE, 50);
  assert.equal(DEFAULT_STEP_SIZE, 10);
  assert.equal(DEFAULT_BATCH_SIZE, 50);
  assert.deepEqual(computeLobbyPool(0), {
    totalSlots: 50,
    takenCount: 0,
    emptySlots: 50,
  });
});

test('stays at 50 total slots while fewer than 50 rooms are taken', () => {
  assert.deepEqual(computeLobbyPool(1), { totalSlots: 50, takenCount: 1, emptySlots: 49 });
  assert.deepEqual(computeLobbyPool(25), { totalSlots: 50, takenCount: 25, emptySlots: 25 });
  assert.deepEqual(computeLobbyPool(49), { totalSlots: 50, takenCount: 49, emptySlots: 1 });
});

test('adds 10 rooms each time the pool fills (50 -> 60 -> 70 -> 80)', () => {
  assert.deepEqual(computeLobbyPool(50), { totalSlots: 60, takenCount: 50, emptySlots: 10 });
  assert.deepEqual(computeLobbyPool(51), { totalSlots: 60, takenCount: 51, emptySlots: 9 });
  assert.deepEqual(computeLobbyPool(59), { totalSlots: 60, takenCount: 59, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool(60), { totalSlots: 70, takenCount: 60, emptySlots: 10 });
  assert.deepEqual(computeLobbyPool(69), { totalSlots: 70, takenCount: 69, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool(70), { totalSlots: 80, takenCount: 70, emptySlots: 10 });
});

test('returns to 50 when taken dips back below 50', () => {
  assert.equal(computeLobbyPool(60).totalSlots, 70);
  assert.equal(computeLobbyPool(50).totalSlots, 60);
  assert.equal(computeLobbyPool(49).totalSlots, 50);
  assert.equal(computeLobbyPool(12).totalSlots, 50);
});

test('handles negative, NaN, float, and non-numeric inputs safely', () => {
  assert.deepEqual(computeLobbyPool(-5), { totalSlots: 50, takenCount: 0, emptySlots: 50 });
  assert.deepEqual(computeLobbyPool(Number.NaN), { totalSlots: 50, takenCount: 0, emptySlots: 50 });
  assert.deepEqual(computeLobbyPool(Number.POSITIVE_INFINITY), { totalSlots: 50, takenCount: 0, emptySlots: 50 });
  assert.deepEqual(computeLobbyPool(49.9), { totalSlots: 50, takenCount: 49, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool('invalid'), { totalSlots: 50, takenCount: 0, emptySlots: 50 });
});

test('supports custom baseSize/stepSize and falls back to 50/10 for invalid values', () => {
  assert.deepEqual(computeLobbyPool(9, 10, 5), { totalSlots: 10, takenCount: 9, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool(10, 10, 5), { totalSlots: 15, takenCount: 10, emptySlots: 5 });
  assert.deepEqual(computeLobbyPool(50, 0, -5), { totalSlots: 60, takenCount: 50, emptySlots: 10 });
});

test('maintains pool invariants across 0..200 taken slots', () => {
  for (let taken = 0; taken <= 200; taken += 1) {
    const pool = computeLobbyPool(taken, 50, 10);
    assert.equal(pool.takenCount, taken);
    assert.equal(pool.totalSlots, pool.takenCount + pool.emptySlots);
    assert.ok(pool.totalSlots >= 50);
    assert.equal((pool.totalSlots - 50) % 10, 0);
    assert.ok(pool.emptySlots >= 1);
    if (taken >= 50) assert.ok(pool.emptySlots <= 10);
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

test('computeSlotLayout picks first available slot and excludes occupied slots from emptySlotNumbers', () => {
  const layout = computeSlotLayout(
    [
      { code: 'room-1', host: 'Alice', map: 'TREASURE.LVL' },
      { private: true, slot: 3, host: 'Bob', map: 'TINY.LVL' },
    ],
    [{ id: 'TINY-20261205-000000Z', slot: 4, map: 'TINY.LVL' }]
  );
  assert.equal(layout.totalSlots, 50);
  assert.equal(layout.takenCount, 3);
  assert.equal(layout.emptySlots, 47);
  assert.equal(layout.firstAvailableSlot, 2);
  assert.deepEqual(layout.occupiedSlots, [1, 3, 4]);
  assert.ok(!layout.emptySlotNumbers.includes(1));
  assert.ok(layout.emptySlotNumbers.includes(2));
  assert.ok(!layout.emptySlotNumbers.includes(3));
  assert.ok(!layout.emptySlotNumbers.includes(4));
  assert.ok(layout.emptySlotNumbers.includes(50));
});
