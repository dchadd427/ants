'use strict';

const DEFAULT_BATCH_SIZE = 50;

/**
 * Computes the dynamic lobby slot pool for Ants & Uncles.
 * Starts with `batchSize` (50) total slots; as open/locked/live games fill
 * slots, they consume from the pool, and once a block of `batchSize` fills up,
 * the pool expands by another `batchSize` (50 -> 100 -> 150 -> ...).
 *
 * @param {number} takenCount Number of active lobbies (open + locked + live).
 * @param {number} [batchSize=50] Slot increment per expansion block.
 * @returns {{ totalSlots: number, takenCount: number, emptySlots: number }}
 */
function computeLobbyPool(takenCount, batchSize = DEFAULT_BATCH_SIZE) {
  const safeBatch =
    Number.isInteger(batchSize) && batchSize > 0 ? batchSize : DEFAULT_BATCH_SIZE;
  const safeTaken =
    typeof takenCount === 'number' && Number.isFinite(takenCount) && takenCount > 0
      ? Math.floor(takenCount)
      : 0;

  const totalSlots = (Math.floor(safeTaken / safeBatch) + 1) * safeBatch;
  const emptySlots = totalSlots - safeTaken;

  return {
    totalSlots,
    takenCount: safeTaken,
    emptySlots,
  };
}

module.exports = {
  DEFAULT_BATCH_SIZE,
  computeLobbyPool,
};
