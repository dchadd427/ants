(function (root, factory) {
  'use strict';
  const api = factory();
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else {
    root.AntsLobbyPool = api;
  }
})(typeof globalThis !== 'undefined' ? globalThis : typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  const DEFAULT_BASE_SIZE = 50;
  const DEFAULT_STEP_SIZE = 10;
  const DEFAULT_BATCH_SIZE = DEFAULT_BASE_SIZE;

  /**
   * Computes the dynamic lobby slot pool for Ants & Uncles.
   * Starts with `baseSize` (50) total slots. While fewer than `baseSize` rooms
   * are taken, the pool stays at `baseSize` (50). Once all `baseSize` slots fill,
   * the pool expands in increments of `stepSize` (10): 50 -> 60 -> 70 -> 80 -> ...
   * When active rooms dip back below `baseSize`, the pool returns to `baseSize` (50).
   *
   * @param {number} takenCount Number of active lobbies (open + private + live).
   * @param {number} [baseSize=50] Minimum / base room count.
   * @param {number} [stepSize=10] Expansion increment once `baseSize` is filled.
   * @returns {{ totalSlots: number, takenCount: number, emptySlots: number }}
   */
  function computeLobbyPool(takenCount, baseSize = DEFAULT_BASE_SIZE, stepSize = DEFAULT_STEP_SIZE) {
    const safeBase = Number.isInteger(baseSize) && baseSize > 0 ? baseSize : DEFAULT_BASE_SIZE;
    const safeStep = Number.isInteger(stepSize) && stepSize > 0 ? stepSize : DEFAULT_STEP_SIZE;
    const safeTaken =
      typeof takenCount === 'number' && Number.isFinite(takenCount) && takenCount > 0
        ? Math.floor(takenCount)
        : 0;

    const totalSlots =
      safeTaken < safeBase
        ? safeBase
        : safeBase + (Math.floor((safeTaken - safeBase) / safeStep) + 1) * safeStep;
    const emptySlots = totalSlots - safeTaken;

    return {
      totalSlots,
      takenCount: safeTaken,
      emptySlots,
    };
  }

  /**
   * Extracts a 1-based lobby slot number from a structured room code:
   *   "room-7"       -> 7
   *   "p7-k9x2m4"    -> 7
   *   "bot-7"        -> 7
   * Returns 0 if the code does not encode a numbered slot.
   */
  function parseRoomSlot(code) {
    if (typeof code !== 'string') return 0;
    const s = code.trim().toLowerCase();
    const m = /^(?:room|bot)-([1-9][0-9]{0,5})$/.exec(s) || /^p([1-9][0-9]{0,5})-[a-z0-9_-]+$/.exec(s);
    if (!m) return 0;
    const n = Number(m[1]);
    return Number.isInteger(n) && n >= 1 ? n : 0;
  }

  /**
   * Generates a valid ants_server public_room_code bound to a numbered lobby slot.
   * Public rooms use predictable `room-<N>` codes; Private rooms use `p<N>-<rand6>`
   * so the server can report `slot: N` without exposing the secret join code.
   */
  function roomCodeForSlot(slotNumber, isPrivate) {
    const slot = Number.isInteger(slotNumber) && slotNumber >= 1 ? slotNumber : 1;
    if (!isPrivate) return `room-${slot}`;
    const chars = 'abcdefghjkmnpqrstuvwxyz23456789';
    let suffix = '';
    for (let i = 0; i < 6; i++) {
      suffix += chars[Math.floor(Math.random() * chars.length)];
    }
    return `p${slot}-${suffix}`;
  }

  /**
   * Assigns every active lobby and live match to a stable 1-based slot number and
   * computes the exact list of remaining unoccupied empty room numbers plus the
   * lowest available slot for Quick Host / Host Game.
   */
  function computeSlotLayout(lobbies, live, baseSize = DEFAULT_BASE_SIZE, stepSize = DEFAULT_STEP_SIZE) {
    const safeBase = Number.isInteger(baseSize) && baseSize > 0 ? baseSize : DEFAULT_BASE_SIZE;
    const safeStep = Number.isInteger(stepSize) && stepSize > 0 ? stepSize : DEFAULT_STEP_SIZE;
    const lobbyList = Array.isArray(lobbies) ? lobbies : [];
    const liveList = Array.isArray(live) ? live : [];

    const occupied = new Set();
    const assignedLobbies = [];
    const assignedLive = [];

    const claimNextFree = () => {
      let n = 1;
      while (occupied.has(n)) n += 1;
      occupied.add(n);
      return n;
    };

    const explicitSlotOf = (item) => {
      if (!item || typeof item !== 'object') return 0;
      if (Number.isInteger(item.slot) && item.slot >= 1) return item.slot;
      if (typeof item.code === 'string') return parseRoomSlot(item.code);
      return 0;
    };

    // First pass: claim explicit server-assigned slots so numbered rooms stay anchored.
    const lobbySlots = lobbyList.map((room) => {
      const s = explicitSlotOf(room);
      if (s >= 1 && !occupied.has(s)) {
        occupied.add(s);
        return s;
      }
      return 0;
    });
    const liveSlots = liveList.map((match) => {
      const s = explicitSlotOf(match);
      if (s >= 1 && !occupied.has(s)) {
        occupied.add(s);
        return s;
      }
      return 0;
    });

    // Second pass: assign lowest available slot to any unnumbered legacy/external room.
    for (let i = 0; i < lobbyList.length; i++) {
      const slot = lobbySlots[i] || claimNextFree();
      assignedLobbies.push({ ...lobbyList[i], slot });
    }
    for (let i = 0; i < liveList.length; i++) {
      const slot = liveSlots[i] || claimNextFree();
      assignedLive.push({ ...liveList[i], slot });
    }

    assignedLobbies.sort((a, b) => a.slot - b.slot);
    assignedLive.sort((a, b) => a.slot - b.slot);

    const takenCount = assignedLobbies.length + assignedLive.length;
    const basePool = computeLobbyPool(takenCount, safeBase, safeStep);
    let maxOccupied = 0;
    for (const s of occupied) {
      if (s > maxOccupied) maxOccupied = s;
    }

    let totalSlots = basePool.totalSlots;
    if (maxOccupied > totalSlots) {
      totalSlots = safeBase + Math.ceil((maxOccupied - safeBase) / safeStep) * safeStep;
    }

    const emptySlotNumbers = [];
    for (let n = 1; n <= totalSlots; n++) {
      if (!occupied.has(n)) emptySlotNumbers.push(n);
    }

    let firstAvailableSlot = 1;
    while (occupied.has(firstAvailableSlot)) firstAvailableSlot += 1;

    return {
      totalSlots,
      takenCount,
      emptySlots: emptySlotNumbers.length,
      emptySlotNumbers,
      occupiedSlots: Array.from(occupied).sort((a, b) => a - b),
      firstAvailableSlot,
      lobbies: assignedLobbies,
      live: assignedLive,
    };
  }

  return {
    DEFAULT_BASE_SIZE,
    DEFAULT_STEP_SIZE,
    DEFAULT_BATCH_SIZE,
    computeLobbyPool,
    parseRoomSlot,
    roomCodeForSlot,
    computeSlotLayout,
  };
});
