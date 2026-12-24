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

  const DEFAULT_BASE_SIZE = 25;
  const DEFAULT_STEP_SIZE = 10;
  const DEFAULT_BATCH_SIZE = DEFAULT_BASE_SIZE;
  const PRIVATE_ROOM_ALPHABET = 'abcdefghjkmnpqrstuvwxyz23456789';
  const PRIVATE_ROOM_SUFFIX_LEN = 12;

  let nodeCrypto = null;
  if (typeof require === 'function') {
    try {
      nodeCrypto = require('crypto');
    } catch (_err) {
      nodeCrypto = null;
    }
  }

  function randomSuffixCsprng(length, alphabet) {
    const alphaLen = alphabet.length;
    if (nodeCrypto && typeof nodeCrypto.randomInt === 'function') {
      let out = '';
      for (let i = 0; i < length; i++) {
        out += alphabet[nodeCrypto.randomInt(alphaLen)];
      }
      return out;
    }
    const webCrypto =
      (typeof globalThis !== 'undefined' && globalThis.crypto) ||
      (typeof self !== 'undefined' && self.crypto) ||
      null;
    if (webCrypto && typeof webCrypto.getRandomValues === 'function') {
      // Rejection sampling to avoid modulo bias (256 % 31 != 0).
      const maxUnbiased = Math.floor(256 / alphaLen) * alphaLen;
      const buf = new Uint8Array(Math.max(32, length * 2));
      let out = '';
      while (out.length < length) {
        webCrypto.getRandomValues(buf);
        for (let i = 0; i < buf.length && out.length < length; i++) {
          if (buf[i] < maxUnbiased) {
            out += alphabet[buf[i] % alphaLen];
          }
        }
      }
      return out;
    }
    throw new Error('CSPRNG unavailable for private room code generation.');
  }

  /**
   * Computes the dynamic lobby slot pool for Ants & Uncles.
   * Starts with `baseSize` (25) total slots. While fewer than `baseSize` rooms
   * are taken, the pool stays at `baseSize` (25). Once all `baseSize` slots fill,
   * the pool expands in increments of `stepSize` (10): 25 -> 35 -> 45 -> 55 -> ...
   * When active rooms dip back below `baseSize`, the pool returns to `baseSize` (25).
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
   *   "room-7"             -> 7
   *   "p7-k9x2m4q8r3t6"    -> 7
   *   "bot-7"              -> 7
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
   * Public rooms use predictable `room-<N>` codes; Private rooms use `p<N>-<12 CSPRNG chars>`
   * so the server can report `slot: N` without exposing the secret join code.
   */
  function roomCodeForSlot(slotNumber, isPrivate) {
    const slot = Number.isInteger(slotNumber) && slotNumber >= 1 ? slotNumber : 1;
    if (!isPrivate) return `room-${slot}`;
    const suffix = randomSuffixCsprng(PRIVATE_ROOM_SUFFIX_LEN, PRIVATE_ROOM_ALPHABET);
    return `p${slot}-${suffix}`;
  }

  /**
   * Evaluates non-spoiling spectate readiness for an active /live match entry.
   * Preserves the server's 30-second anti-ghosting spectate delay (`spectatable === false`
   * with `live_delay_remaining_s > 0`) and Fog-of-War / unrecorded non-streamable slots
   * (`spectatable === false` or empty `id`) while keeping legacy payloads spectatable.
   */
  function describeLiveMatchSpectate(match, opts) {
    if (!match || typeof match !== 'object') {
      return { spectatable: false, delayed: false, delayRemainingS: 0, fogLocked: false, label: 'In Match' };
    }
    const rawDelay =
      typeof match.live_delay_remaining_s === 'number' && Number.isFinite(match.live_delay_remaining_s)
        ? Math.max(0, Math.ceil(match.live_delay_remaining_s))
        : 0;
    const hasEmptyId = typeof match.id === 'string' && match.id.trim().length === 0;
    const spectatable = match.spectatable !== false && rawDelay === 0 && !hasEmptyId;
    if (spectatable) {
      return { spectatable: true, delayed: false, delayRemainingS: 0, fogLocked: false, label: 'Spectate' };
    }
    if (rawDelay > 0) {
      let delayRemainingS = rawDelay;
      const fetchedAtMs = opts && Number.isFinite(opts.fetchedAtMs) ? opts.fetchedAtMs : 0;
      const nowMs = opts && Number.isFinite(opts.nowMs) ? opts.nowMs : 0;
      const countingDownTurns =
        match.paused !== true && (typeof match.turns !== 'number' || match.turns > 0);
      if (countingDownTurns && fetchedAtMs > 0 && nowMs > fetchedAtMs) {
        const elapsedS = Math.floor((nowMs - fetchedAtMs) / 1000);
        delayRemainingS = Math.max(1, rawDelay - elapsedS);
      }
      return {
        spectatable: false,
        delayed: true,
        delayRemainingS,
        fogLocked: false,
        label: `Spectate in ${delayRemainingS}s`,
      };
    }
    const fogLocked = match.fog === true;
    return {
      spectatable: false,
      delayed: false,
      delayRemainingS: 0,
      fogLocked,
      label: fogLocked ? 'Fog of War' : 'In Match',
    };
  }

  function explicitSlotOf(row) {
    if (!row) return 0;
    return Number.isInteger(row.slot) && row.slot >= 1 ? row.slot : parseRoomSlot(row.code);
  }

  function roomKey(row) {
    const slot = explicitSlotOf(row);
    return slot ? (row.shard || '') + ':' + slot : null;
  }

  // Only numbered slots are shared between the two feeds. Private lobbies
  // omit the code and a non-streamable match can have an empty id.
  function createLobbyHandoff(baseSize, stepSize) {
    const positions = new Map();
    const starting = new Map();
    return function update(lobbies, live, now) {
      const liveKeys = new Set(live.map(roomKey));
      const present = new Set();
      const visible = lobbies.slice();
      for (const room of lobbies) {
        const key = roomKey(room);
        if (!key) continue;
        present.add(key);
        if (room.starting === true) starting.set(key, { room, expiresAt: null });
        else starting.delete(key);
      }
      let expiresAt = Infinity;
      for (const [key, entry] of starting) {
        if (liveKeys.has(key)) {
          starting.delete(key);
        } else if (!present.has(key)) {
          // Five seconds from the first miss covers two normal 2s polls.
          if (entry.expiresAt === null) entry.expiresAt = now + 5000;
          if (now >= entry.expiresAt) starting.delete(key);
          else {
            visible.push(entry.room);
            expiresAt = Math.min(expiresAt, entry.expiresAt);
          }
        }
      }
      return { layout: computeSlotLayout(visible, live, baseSize, stepSize, positions), expiresAt };
    };
  }

  /**
   * Assigns every active lobby and live match to a stable 1-based slot number and
   * computes the exact list of remaining unoccupied empty room numbers plus the
   * lowest available slot for Quick Host / Host Game.
   */
  function computeSlotLayout(lobbies, live, baseSize = DEFAULT_BASE_SIZE, stepSize = DEFAULT_STEP_SIZE, positions) {
    const safeBase = Number.isInteger(baseSize) && baseSize > 0 ? baseSize : DEFAULT_BASE_SIZE;
    const safeStep = Number.isInteger(stepSize) && stepSize > 0 ? stepSize : DEFAULT_STEP_SIZE;
    const lobbyList = Array.isArray(lobbies) ? lobbies : [];
    const liveList = Array.isArray(live) ? live : [];

    const occupied = new Set();

    const claimNextFree = () => {
      let n = 1;
      while (occupied.has(n)) n += 1;
      occupied.add(n);
      return n;
    };

    // Reserve prior display slots before a same-numbered match on another
    // shard can claim them. Keep wire identities separate from display slots.
    const reserved = new Map();
    if (positions) {
      for (const row of [...liveList, ...lobbyList]) {
        const key = roomKey(row);
        const slot = positions.get(key);
        if (slot && !occupied.has(slot)) {
          reserved.set(row, slot);
          occupied.add(slot);
        }
      }
      positions.clear();
    }

    // A cached waiting row may overlap its running match for one poll.
    const liveKeys = new Set(liveList.map(roomKey).filter(Boolean));
    const filteredLobbyList = lobbyList.filter(room => !liveKeys.has(roomKey(room)));

    const claimExplicit = (row) => {
      if (reserved.has(row)) return reserved.get(row);
      const slot = explicitSlotOf(row);
      if (!slot || occupied.has(slot)) return 0;
      occupied.add(slot);
      return slot;
    };
    const liveSlots = liveList.map(claimExplicit);
    const lobbySlots = filteredLobbyList.map(claimExplicit);

    const assign = (row, preferred) => {
      const slot = preferred || claimNextFree();
      const key = roomKey(row);
      if (positions && key) positions.set(key, slot);
      return { ...row, slot };
    };
    const assignedLobbies = filteredLobbyList.map((room, i) => assign(room, lobbySlots[i]));
    const assignedLive = liveList.map((match, i) => assign(match, liveSlots[i]));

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

    const slotMap = new Map();
    for (const room of assignedLobbies) {
      slotMap.set(room.slot, { slot: room.slot, kind: 'open', item: room });
    }
    for (const match of assignedLive) {
      slotMap.set(match.slot, { slot: match.slot, kind: 'live', item: match });
    }

    const emptySlotNumbers = [];
    const slots = [];
    for (let n = 1; n <= totalSlots; n++) {
      const existing = slotMap.get(n);
      if (existing) {
        slots.push(existing);
      } else {
        emptySlotNumbers.push(n);
        slots.push({ slot: n, kind: 'empty', item: null });
      }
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
      slots,
    };
  }

  return {
    DEFAULT_BASE_SIZE,
    DEFAULT_STEP_SIZE,
    DEFAULT_BATCH_SIZE,
    PRIVATE_ROOM_SUFFIX_LEN,
    computeLobbyPool,
    parseRoomSlot,
    roomCodeForSlot,
    describeLiveMatchSpectate,
    computeSlotLayout,
    createLobbyHandoff,
  };
});
