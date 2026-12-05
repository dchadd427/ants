'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { computeLobbyPool, DEFAULT_BATCH_SIZE } = require('../src/lobby_pool');

test('defaults to 50 total slots when 0 lobbies are taken', () => {
  assert.equal(DEFAULT_BATCH_SIZE, 50);
  assert.deepEqual(computeLobbyPool(0), {
    totalSlots: 50,
    takenCount: 0,
    emptySlots: 50,
  });
});

test('deducts taken lobbies from the initial 50-slot pool up to 49 taken', () => {
  assert.deepEqual(computeLobbyPool(1), {
    totalSlots: 50,
    takenCount: 1,
    emptySlots: 49,
  });
  assert.deepEqual(computeLobbyPool(23), {
    totalSlots: 50,
    takenCount: 23,
    emptySlots: 27,
  });
  assert.deepEqual(computeLobbyPool(49), {
    totalSlots: 50,
    takenCount: 49,
    emptySlots: 1,
  });
});

test('expands to 100 total slots when all 50 slots fill up', () => {
  assert.deepEqual(computeLobbyPool(50), {
    totalSlots: 100,
    takenCount: 50,
    emptySlots: 50,
  });
  assert.deepEqual(computeLobbyPool(51), {
    totalSlots: 100,
    takenCount: 51,
    emptySlots: 49,
  });
  assert.deepEqual(computeLobbyPool(99), {
    totalSlots: 100,
    takenCount: 99,
    emptySlots: 1,
  });
});

test('expands cleanly at 100, 149, and 150 taken', () => {
  assert.deepEqual(computeLobbyPool(100), {
    totalSlots: 150,
    takenCount: 100,
    emptySlots: 50,
  });
  assert.deepEqual(computeLobbyPool(149), {
    totalSlots: 150,
    takenCount: 149,
    emptySlots: 1,
  });
  assert.deepEqual(computeLobbyPool(150), {
    totalSlots: 200,
    takenCount: 150,
    emptySlots: 50,
  });
});

test('handles negative, NaN, float, and non-numeric inputs safely', () => {
  assert.deepEqual(computeLobbyPool(-5), { totalSlots: 50, takenCount: 0, emptySlots: 50 });
  assert.deepEqual(computeLobbyPool(Number.NaN), { totalSlots: 50, takenCount: 0, emptySlots: 50 });
  assert.deepEqual(computeLobbyPool(Number.POSITIVE_INFINITY), {
    totalSlots: 50,
    takenCount: 0,
    emptySlots: 50,
  });
  assert.deepEqual(computeLobbyPool(49.9), { totalSlots: 50, takenCount: 49, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool('invalid'), { totalSlots: 50, takenCount: 0, emptySlots: 50 });
});

test('supports custom batchSize and falls back to 50 for invalid batchSize', () => {
  assert.deepEqual(computeLobbyPool(9, 10), { totalSlots: 10, takenCount: 9, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool(10, 10), { totalSlots: 20, takenCount: 10, emptySlots: 10 });
  assert.deepEqual(computeLobbyPool(50, 0), { totalSlots: 100, takenCount: 50, emptySlots: 50 });
  assert.deepEqual(computeLobbyPool(50, -10), { totalSlots: 100, takenCount: 50, emptySlots: 50 });
});

test('maintains pool invariants across 0..250 taken slots', () => {
  for (let taken = 0; taken <= 250; taken += 1) {
    const pool = computeLobbyPool(taken, 50);
    assert.equal(pool.takenCount, taken);
    assert.equal(pool.totalSlots, pool.takenCount + pool.emptySlots);
    assert.equal(pool.totalSlots % 50, 0);
    assert.ok(pool.emptySlots >= 1 && pool.emptySlots <= 50);
  }
});
