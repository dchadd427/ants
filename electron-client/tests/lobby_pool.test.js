'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { computeLobbyPool, DEFAULT_BATCH_SIZE } = require('../src/lobby_pool');

test('defaults to 10 total slots when 0 lobbies are taken', () => {
  assert.equal(DEFAULT_BATCH_SIZE, 10);
  assert.deepEqual(computeLobbyPool(0), {
    totalSlots: 10,
    takenCount: 0,
    emptySlots: 10,
  });
});

test('deducts taken lobbies from the initial 10-slot pool up to 9 taken', () => {
  assert.deepEqual(computeLobbyPool(1), {
    totalSlots: 10,
    takenCount: 1,
    emptySlots: 9,
  });
  assert.deepEqual(computeLobbyPool(5), {
    totalSlots: 10,
    takenCount: 5,
    emptySlots: 5,
  });
  assert.deepEqual(computeLobbyPool(9), {
    totalSlots: 10,
    takenCount: 9,
    emptySlots: 1,
  });
});

test('expands to 20 total slots when all 10 slots fill up', () => {
  assert.deepEqual(computeLobbyPool(10), {
    totalSlots: 20,
    takenCount: 10,
    emptySlots: 10,
  });
  assert.deepEqual(computeLobbyPool(11), {
    totalSlots: 20,
    takenCount: 11,
    emptySlots: 9,
  });
  assert.deepEqual(computeLobbyPool(19), {
    totalSlots: 20,
    takenCount: 19,
    emptySlots: 1,
  });
});

test('expands cleanly at 20, 29, and 30 taken', () => {
  assert.deepEqual(computeLobbyPool(20), {
    totalSlots: 30,
    takenCount: 20,
    emptySlots: 10,
  });
  assert.deepEqual(computeLobbyPool(29), {
    totalSlots: 30,
    takenCount: 29,
    emptySlots: 1,
  });
  assert.deepEqual(computeLobbyPool(30), {
    totalSlots: 40,
    takenCount: 30,
    emptySlots: 10,
  });
});

test('handles negative, NaN, float, and non-numeric inputs safely', () => {
  assert.deepEqual(computeLobbyPool(-5), { totalSlots: 10, takenCount: 0, emptySlots: 10 });
  assert.deepEqual(computeLobbyPool(Number.NaN), { totalSlots: 10, takenCount: 0, emptySlots: 10 });
  assert.deepEqual(computeLobbyPool(Number.POSITIVE_INFINITY), {
    totalSlots: 10,
    takenCount: 0,
    emptySlots: 10,
  });
  assert.deepEqual(computeLobbyPool(9.9), { totalSlots: 10, takenCount: 9, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool('invalid'), { totalSlots: 10, takenCount: 0, emptySlots: 10 });
});

test('supports custom batchSize and falls back to 10 for invalid batchSize', () => {
  assert.deepEqual(computeLobbyPool(49, 50), { totalSlots: 50, takenCount: 49, emptySlots: 1 });
  assert.deepEqual(computeLobbyPool(50, 50), { totalSlots: 100, takenCount: 50, emptySlots: 50 });
  assert.deepEqual(computeLobbyPool(10, 0), { totalSlots: 20, takenCount: 10, emptySlots: 10 });
  assert.deepEqual(computeLobbyPool(10, -10), { totalSlots: 20, takenCount: 10, emptySlots: 10 });
});

test('maintains pool invariants across 0..100 taken slots', () => {
  for (let taken = 0; taken <= 100; taken += 1) {
    const pool = computeLobbyPool(taken, 10);
    assert.equal(pool.takenCount, taken);
    assert.equal(pool.totalSlots, pool.takenCount + pool.emptySlots);
    assert.equal(pool.totalSlots % 10, 0);
    assert.ok(pool.emptySlots >= 1 && pool.emptySlots <= 10);
  }
});
