(function (root, factory) {
  const api = factory();
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else {
    root.AntsLobbyTeams = api;
  }
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
  'use strict';

  const NO_TEAM = 255;
  const DEFAULT_SEAT_LABELS = ['Green', 'Red', 'Blue', 'Black'];
  const DEFAULT_SEAT_SHORT = ['G', 'R', 'B', 'K'];

  function validSeat(n) {
    return Number.isInteger(n) && n >= 0 && n <= 3;
  }

  function validTeamPair(teamA, teamB) {
    return validSeat(teamA) && validSeat(teamB) && teamA < teamB;
  }

  function normalizeTeamPair(a, b) {
    if (!validSeat(a) || !validSeat(b) || a === b) {
      return [NO_TEAM, NO_TEAM];
    }
    return a < b ? [a, b] : [b, a];
  }

  function parseTeamPairText(spec) {
    if (typeof spec !== 'string') return [NO_TEAM, NO_TEAM];
    const m = /^\s*([0-3])\s*\+\s*([0-3])\s*$/.exec(spec);
    if (!m) return [NO_TEAM, NO_TEAM];
    return normalizeTeamPair(Number(m[1]), Number(m[2]));
  }

  function formatTeamsCliArg(teamA, teamB) {
    return validTeamPair(teamA, teamB) ? `${teamA}+${teamB}` : 'ffa';
  }

  function activeSeatsFromSeats(seats) {
    if (!Array.isArray(seats)) return [0, 1, 2, 3];
    const out = [];
    for (let i = 0; i < 4; i++) {
      const seat = seats[i];
      if (!seat || seat.role !== 'empty') {
        out.push(i);
      }
    }
    return out;
  }

  function defaultTeamPairForSeats(activeSeats) {
    const active = Array.isArray(activeSeats)
      ? activeSeats.filter(validSeat).sort((x, y) => x - y)
      : [0, 1, 2, 3];
    if (active.length >= 2) {
      return [active[0], active[1]];
    }
    return [0, 1];
  }

  function coercePairToActiveSeats(activeSeats, teamA, teamB) {
    const active = Array.isArray(activeSeats)
      ? activeSeats.filter(validSeat).sort((x, y) => x - y)
      : [0, 1, 2, 3];
    if (validTeamPair(teamA, teamB) && active.includes(teamA) && active.includes(teamB)) {
      return [teamA, teamB];
    }
    return defaultTeamPairForSeats(active);
  }

  function getSeatTeamAssignment(seatIdx, activeSeats, teamA, teamB) {
    if (!validSeat(seatIdx) || !validTeamPair(teamA, teamB)) return 'none';
    const active = Array.isArray(activeSeats) ? activeSeats.filter(validSeat) : [0, 1, 2, 3];
    if (!active.includes(seatIdx)) return 'none';
    if (seatIdx === teamA || seatIdx === teamB) return 'team1';
    if (active.length === 3) return 'solo';
    return 'team2';
  }

  /**
   * Toggle a seat's team assignment while preserving a valid Protocol 31 (teamA < teamB) pair.
   * Guarantees the clicked active seat flips between Team 1 and Team 2 (or Solo in 3-seat games).
   */
  function toggleSeatTeam(seatIdx, activeSeats, teamA, teamB) {
    const active = Array.isArray(activeSeats)
      ? Array.from(new Set(activeSeats.filter(validSeat))).sort((x, y) => x - y)
      : [0, 1, 2, 3];
    if (!active.includes(seatIdx) || active.length < 3) {
      return coercePairToActiveSeats(active, teamA, teamB);
    }

    const [a, b] = coercePairToActiveSeats(active, teamA, teamB);
    if (seatIdx === a || seatIdx === b) {
      const staying = seatIdx === a ? b : a;
      const others = active.filter((s) => s !== a && s !== b);
      const nextHigher = others.find((s) => s > seatIdx);
      const incoming = nextHigher !== undefined ? nextHigher : others[0];
      return normalizeTeamPair(staying, incoming);
    }

    return normalizeTeamPair(a, seatIdx);
  }

  function getQuickTeamPresets(activeSeats, labels) {
    const names = Array.isArray(labels) && labels.length === 4 ? labels : DEFAULT_SEAT_LABELS;
    const active = Array.isArray(activeSeats)
      ? Array.from(new Set(activeSeats.filter(validSeat))).sort((x, y) => x - y)
      : [0, 1, 2, 3];

    if (active.length === 4) {
      const pairs = [
        [0, 1, 2, 3],
        [0, 2, 1, 3],
        [0, 3, 1, 2],
      ];
      return pairs.map(([a, b, c, d]) => ({
        a,
        b,
        label: `${names[a]} + ${names[b]} vs ${names[c]} + ${names[d]}`,
        shortLabel: `${DEFAULT_SEAT_SHORT[a]}+${DEFAULT_SEAT_SHORT[b]} vs ${DEFAULT_SEAT_SHORT[c]}+${DEFAULT_SEAT_SHORT[d]}`,
      }));
    }

    if (active.length === 3) {
      const [s0, s1, s2] = active;
      const triples = [
        [s0, s1, s2],
        [s0, s2, s1],
        [s1, s2, s0],
      ];
      return triples.map(([a, b, solo]) => ({
        a,
        b,
        label: `${names[a]} + ${names[b]} vs ${names[solo]}`,
        shortLabel: `${DEFAULT_SEAT_SHORT[a]}+${DEFAULT_SEAT_SHORT[b]} vs ${DEFAULT_SEAT_SHORT[solo]}`,
      }));
    }

    return [];
  }

  function isPresetActive(preset, teamA, teamB, activeSeats) {
    if (!preset || !validTeamPair(teamA, teamB)) return false;
    if (teamA === preset.a && teamB === preset.b) return true;
    const active = Array.isArray(activeSeats) ? activeSeats.filter(validSeat) : [0, 1, 2, 3];
    if (active.length === 4) {
      const others = active.filter((s) => s !== preset.a && s !== preset.b);
      if (others.length === 2 && teamA === Math.min(others[0], others[1]) && teamB === Math.max(others[0], others[1])) {
        return true;
      }
    }
    return false;
  }

  function formatTeamsSummary(activeSeats, teamA, teamB, labels) {
    const names = Array.isArray(labels) && labels.length === 4 ? labels : DEFAULT_SEAT_LABELS;
    if (!validTeamPair(teamA, teamB)) return 'Free-for-All';
    const active = Array.isArray(activeSeats)
      ? Array.from(new Set(activeSeats.filter(validSeat))).sort((x, y) => x - y)
      : [0, 1, 2, 3];
    if (active.length < 3) return 'Need 3\u20134 active seats for Teams';
    const [a, b] = coercePairToActiveSeats(active, teamA, teamB);
    const others = active.filter((s) => s !== a && s !== b);
    const team1Text = `${names[a]} + ${names[b]}`;
    if (others.length === 2) {
      return `${team1Text} vs ${names[others[0]]} + ${names[others[1]]}`;
    }
    if (others.length === 1) {
      return `${team1Text} vs ${names[others[0]]} (Solo)`;
    }
    return team1Text;
  }

  /**
   * Determine whether a host in a public lobby should (re-)assert MSG.Visibility(true)
   * on the server — including when reclaiming an unexpired slot where Welcome.created === false.
   */
  function shouldForcePublicSync(params) {
    if (!params || typeof params !== 'object') return false;
    const { isJoining, canAct, isLeader, desiredVisibility, pendingVisibility, serverRoom } = params;
    if (isJoining || !canAct || !isLeader) return false;
    if (desiredVisibility !== 'public') return false;
    if (pendingVisibility === 'invite') return false;
    return Boolean(serverRoom && serverRoom.isPublic !== true);
  }

  /**
   * Compute Ready Up summary for connected lobbies.
   */
  function computeReadySummary(seats, isConnected, labels) {
    const names = Array.isArray(labels) && labels.length === 4 ? labels : DEFAULT_SEAT_LABELS;
    if (!isConnected || !Array.isArray(seats)) {
      return { totalGuests: 0, readyGuests: 0, waitingNames: [], allReady: true };
    }
    let totalGuests = 0;
    let readyGuests = 0;
    const waitingNames = [];
    for (let i = 0; i < seats.length; i++) {
      const s = seats[i];
      if (!s || (s.role !== 'human' && s.role !== 'you')) continue;
      if (s.mustReady) {
        totalGuests++;
        if (s.ready) readyGuests++;
        else waitingNames.push(s.name || `${names[i]} Colony`);
      }
    }
    return {
      totalGuests,
      readyGuests,
      waitingNames,
      allReady: waitingNames.length === 0,
    };
  }

  return {
    NO_TEAM,
    validSeat,
    validTeamPair,
    normalizeTeamPair,
    parseTeamPairText,
    formatTeamsCliArg,
    activeSeatsFromSeats,
    defaultTeamPairForSeats,
    coercePairToActiveSeats,
    getSeatTeamAssignment,
    toggleSeatTeam,
    getQuickTeamPresets,
    isPresetActive,
    formatTeamsSummary,
    shouldForcePublicSync,
    computeReadySummary,
  };
});
