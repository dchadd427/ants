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
  const SEAT_TEAM = { SOLO: 0, TEAM1: 1, TEAM2: 2 };
  const DEFAULT_SEAT_LABELS = ['Green', 'Red', 'Blue', 'Black'];
  const DEFAULT_SEAT_SHORT = ['G', 'R', 'B', 'K'];

  function validSeat(n) {
    return Number.isInteger(n) && n >= 0 && n <= 3;
  }

  function seatTeamAt(packed, seat) {
    if (!Number.isInteger(packed) || !validSeat(seat)) return SEAT_TEAM.SOLO;
    return (packed >>> (seat * 2)) & 3;
  }

  function setSeatTeam(packed, seat, team) {
    if (!validSeat(seat)) return packed & 0xff;
    const base = Number.isInteger(packed) ? packed & 0xff : 0;
    const cleared = base & ~(3 << (seat * 2));
    return (cleared | ((team & 3) << (seat * 2))) & 0xff;
  }

  function validSeatTeams(packed) {
    if (!Number.isInteger(packed) || packed < 0 || packed > 255) return false;
    let c1 = 0;
    let c2 = 0;
    for (let s = 0; s < 4; s++) {
      const t = seatTeamAt(packed, s);
      if (t === 3) return false;
      if (t === SEAT_TEAM.TEAM1) c1++;
      else if (t === SEAT_TEAM.TEAM2) c2++;
    }
    return c1 <= 3 && c2 <= 3;
  }

  function packTrio(a, b, c, team = SEAT_TEAM.TEAM1) {
    if (!validSeat(a) || !validSeat(b) || !validSeat(c)) return 0;
    if (a === b || a === c || b === c) return 0;
    if (team !== SEAT_TEAM.TEAM1 && team !== SEAT_TEAM.TEAM2) return 0;
    let out = 0;
    out = setSeatTeam(out, a, team);
    out = setSeatTeam(out, b, team);
    out = setSeatTeam(out, c, team);
    return out;
  }

  function packSinglePair(a, b) {
    if (!validSeat(a) || !validSeat(b) || a === b) return 0;
    let out = 0;
    out = setSeatTeam(out, a, SEAT_TEAM.TEAM1);
    out = setSeatTeam(out, b, SEAT_TEAM.TEAM1);
    return out;
  }

  function packPair2v2(a, b) {
    if (!validSeat(a) || !validSeat(b) || a === b) return 0;
    let out = 0;
    for (let s = 0; s < 4; s++) {
      out = setSeatTeam(out, s, s === a || s === b ? SEAT_TEAM.TEAM1 : SEAT_TEAM.TEAM2);
    }
    return out;
  }

  function packTwoPairs(a, b, c, d) {
    if (!validSeat(a) || !validSeat(b) || !validSeat(c) || !validSeat(d)) return 0;
    if (new Set([a, b, c, d]).size !== 4) return 0;
    let out = 0;
    out = setSeatTeam(out, a, SEAT_TEAM.TEAM1);
    out = setSeatTeam(out, b, SEAT_TEAM.TEAM1);
    out = setSeatTeam(out, c, SEAT_TEAM.TEAM2);
    out = setSeatTeam(out, d, SEAT_TEAM.TEAM2);
    return out;
  }

  function normalizeActiveSeats(activeSeats) {
    if (!Array.isArray(activeSeats)) return [0, 1, 2, 3];
    return Array.from(new Set(activeSeats.filter(validSeat))).sort((x, y) => x - y);
  }

  function maskSeatTeamsToActive(packed, activeSeats) {
    if (!validSeatTeams(packed)) return 0;
    const active = normalizeActiveSeats(activeSeats);
    if (active.length < 3) return 0;
    const activeSet = new Set(active);
    let out = 0;
    for (let s = 0; s < 4; s++) {
      if (activeSet.has(s)) {
        out = setSeatTeam(out, s, seatTeamAt(packed, s));
      }
    }
    return validSeatTeams(out) ? out : 0;
  }

  function collectTeamMembers(packed, activeSeats) {
    const active = normalizeActiveSeats(activeSeats);
    const cleaned = maskSeatTeamsToActive(packed, active);
    const t1 = [];
    const t2 = [];
    const solo = [];
    for (const s of active) {
      const t = seatTeamAt(cleaned, s);
      if (t === SEAT_TEAM.TEAM1) t1.push(s);
      else if (t === SEAT_TEAM.TEAM2) t2.push(s);
      else solo.push(s);
    }
    return { active, cleaned, t1, t2, solo };
  }

  function getMaxTeamSize(activeSeats) {
    const active = normalizeActiveSeats(activeSeats);
    if (active.length < 3) return 0;
    return active.length >= 4 ? 3 : 2;
  }

  function getTeamMemberCount(packed, targetTeam, activeSeats) {
    if (targetTeam !== SEAT_TEAM.TEAM1 && targetTeam !== SEAT_TEAM.TEAM2) return 0;
    const { t1, t2 } = collectTeamMembers(packed, activeSeats);
    return targetTeam === SEAT_TEAM.TEAM1 ? t1.length : t2.length;
  }

  function isTeamFull(packed, targetTeam, activeSeats) {
    const maxSize = getMaxTeamSize(activeSeats);
    if (maxSize === 0) return true;
    return getTeamMemberCount(packed, targetTeam, activeSeats) >= maxSize;
  }

  function canToggleSeatInTeam(packed, seat, targetTeam, activeSeats) {
    const active = normalizeActiveSeats(activeSeats);
    if (!validSeat(seat) || (targetTeam !== SEAT_TEAM.TEAM1 && targetTeam !== SEAT_TEAM.TEAM2)) {
      return false;
    }
    if (active.length < 3 || !active.includes(seat)) return false;
    const cleaned = maskSeatTeamsToActive(packed, active);
    if (seatTeamAt(cleaned, seat) === targetTeam) return true;
    return getTeamMemberCount(cleaned, targetTeam, active) < getMaxTeamSize(active);
  }

  function syncTeamsExpandedFromServer(currentExpanded, nextSeatTeams, isLeader, activeSeats) {
    const active = normalizeActiveSeats(activeSeats);
    if (active.length < 3) return false;
    const cleaned = maskSeatTeamsToActive(nextSeatTeams, active);
    if (cleaned !== 0) return true;
    if (!isLeader) return false;
    return Boolean(currentExpanded);
  }

  function applyTeamsModeToggle(mode, currentExpanded, packed, activeSeats) {
    const active = normalizeActiveSeats(activeSeats);
    const cleaned = maskSeatTeamsToActive(packed, active);
    if (mode === 'teams') {
      if (active.length < 3) {
        return { teamsExpanded: false, seatTeams: 0, changed: Boolean(currentExpanded) || cleaned !== 0 };
      }
      return {
        teamsExpanded: true,
        seatTeams: cleaned,
        changed: !currentExpanded,
      };
    }
    return {
      teamsExpanded: false,
      seatTeams: 0,
      changed: Boolean(currentExpanded) || cleaned !== 0,
    };
  }

  function getSeatShortInitial(label, seatIdx) {
    const clean = typeof label === 'string' ? label.trim() : '';
    if (clean) {
      if (clean.toLowerCase() === 'black') return 'K';
      return clean.charAt(0).toUpperCase();
    }
    return validSeat(seatIdx) ? DEFAULT_SEAT_SHORT[seatIdx] : '?';
  }

  /**
   * Toggle `seat` in `targetTeam` (1 = Team 1, 2 = Team 2) given active seats.
   * Mirrors C++ `sim::toggle_seat_in_team` 1:1.
   */
  function toggleSeatInTeam(packed, seat, targetTeam, activeSeats) {
    const active = normalizeActiveSeats(activeSeats);
    if (!validSeat(seat) || (targetTeam !== SEAT_TEAM.TEAM1 && targetTeam !== SEAT_TEAM.TEAM2)) {
      return maskSeatTeamsToActive(packed, active);
    }
    if (active.length < 3 || !active.includes(seat)) {
      return maskSeatTeamsToActive(packed, active);
    }
    const cleaned = maskSeatTeamsToActive(packed, active);
    const current = seatTeamAt(cleaned, seat);
    if (current === targetTeam) {
      return setSeatTeam(cleaned, seat, SEAT_TEAM.SOLO);
    }
    const maxSize = getMaxTeamSize(active);
    let count = 0;
    for (const s of active) {
      if (seatTeamAt(cleaned, s) === targetTeam) count++;
    }
    if (count >= maxSize) return cleaned;
    return setSeatTeam(cleaned, seat, targetTeam);
  }

  /**
   * Cycle a single seat's team assignment when clicking its badge on a seat card:
   * Solo -> Team 1 (if room) -> Team 2 (if room) -> Solo.
   */
  function cycleSeatTeam(packed, seat, activeSeats) {
    const active = normalizeActiveSeats(activeSeats);
    if (!validSeat(seat) || active.length < 3 || !active.includes(seat)) {
      return maskSeatTeamsToActive(packed, active);
    }
    const cleaned = maskSeatTeamsToActive(packed, active);
    const maxSize = getMaxTeamSize(active);
    const cur = seatTeamAt(cleaned, seat);
    let c1 = 0;
    let c2 = 0;
    for (const s of active) {
      const t = seatTeamAt(cleaned, s);
      if (t === SEAT_TEAM.TEAM1) c1++;
      else if (t === SEAT_TEAM.TEAM2) c2++;
    }
    if (cur === SEAT_TEAM.SOLO) {
      if (c1 < maxSize) return setSeatTeam(cleaned, seat, SEAT_TEAM.TEAM1);
      if (c2 < maxSize) return setSeatTeam(cleaned, seat, SEAT_TEAM.TEAM2);
      return cleaned;
    }
    if (cur === SEAT_TEAM.TEAM1) {
      if (c2 < maxSize) return setSeatTeam(cleaned, seat, SEAT_TEAM.TEAM2);
      return setSeatTeam(cleaned, seat, SEAT_TEAM.SOLO);
    }
    return setSeatTeam(cleaned, seat, SEAT_TEAM.SOLO);
  }

  function getSeatTeamRole(packed, seat, activeSeats) {
    const active = normalizeActiveSeats(activeSeats);
    if (!validSeat(seat) || active.length < 3 || !active.includes(seat)) return 'none';
    const t = seatTeamAt(maskSeatTeamsToActive(packed, active), seat);
    if (t === SEAT_TEAM.TEAM1) return 'team1';
    if (t === SEAT_TEAM.TEAM2) return 'team2';
    return 'solo';
  }

  function getTeamsModeLabel(packed, activeSeats) {
    const { active, cleaned, t1, t2 } = collectTeamMembers(packed, activeSeats);
    if (cleaned === 0 || active.length < 3) return 'FFA';
    if (t1.length === 3 || t2.length === 3) {
      return active.length >= 4 ? '3v1' : 'FFA';
    }
    const pairs = (t1.length === 2 ? 1 : 0) + (t2.length === 2 ? 1 : 0);
    if (pairs === 2) return '2v2';
    if (pairs === 1) return active.length >= 4 ? '2v1v1' : '2v1';
    if (t1.length === 1) return 'Team 1: 1/2';
    if (t2.length === 1) return 'Team 2: 1/2';
    return 'FFA';
  }

  function formatSeatTeamsSummary(packed, activeSeats, labels) {
    const names = Array.isArray(labels) && labels.length === 4 ? labels : DEFAULT_SEAT_LABELS;
    const { active, cleaned, t1, t2, solo } = collectTeamMembers(packed, activeSeats);
    if (active.length < 3) return 'Need 3\u20134 active seats for Teams';
    if (cleaned === 0) return 'Free-for-All';

    const sides = [];
    if (t1.length >= 2) sides.push(`Team 1 (${t1.map((s) => names[s]).join(' + ')})`);
    if (t2.length >= 2) sides.push(`Team 2 (${t2.map((s) => names[s]).join(' + ')})`);

    if (sides.length === 0) {
      if (t1.length === 1) return `Pick 1 more colony for Team 1 (${names[t1[0]]} + ?)`;
      if (t2.length === 1) return `Pick 1 more colony for Team 2 (${names[t2[0]]} + ?)`;
      return 'Free-for-All';
    }

    const leftovers = [];
    if (t1.length === 1) leftovers.push(t1[0]);
    if (t2.length === 1) leftovers.push(t2[0]);
    for (const s of solo) leftovers.push(s);
    leftovers.sort((x, y) => x - y);
    for (const s of leftovers) sides.push(names[s]);

    if (sides.length < 2) return 'Free-for-All';

    const label = getTeamsModeLabel(cleaned, active);
    return `${label}: ${sides.join(' vs ')}`;
  }

  function formatSeatTeamsCliArg(packed, activeSeats) {
    const { cleaned, t1, t2 } = collectTeamMembers(packed, activeSeats);
    if (cleaned === 0) return 'ffa';
    if (t1.length === 2 && t2.length === 2) return `${t1[0]}+${t1[1]}`;
    if (t1.length === 2 && t2.length === 0) return `${t1[0]}+${t1[1]}-`;
    if (t2.length === 2 && t1.length === 0) return `${t2[0]}+${t2[1]}-`;
    let digits = '';
    for (let s = 0; s < 4; s++) digits += String(seatTeamAt(cleaned, s));
    return `t:${digits}`;
  }

  function parseTeamsSpecToPacked(spec) {
    if (typeof spec !== 'string') return 0;
    const raw = spec.trim().toLowerCase();
    if (!raw || raw === 'ffa') return 0;
    let m = /^([0-3])\+([0-3])(-)?$/.exec(raw);
    if (m) {
      const a = Number(m[1]);
      const b = Number(m[2]);
      if (a === b) return 0;
      return m[3] === '-' ? packSinglePair(a, b) : packPair2v2(a, b);
    }
    m = /^([0-3])\+([0-3]),([0-3])\+([0-3])$/.exec(raw);
    if (m) {
      return packTwoPairs(Number(m[1]), Number(m[2]), Number(m[3]), Number(m[4]));
    }
    m = /^t:([0-2]{4})$/.exec(raw);
    if (m) {
      let packed = 0;
      for (let s = 0; s < 4; s++) packed = setSeatTeam(packed, s, Number(m[1][s]));
      return validSeatTeams(packed) ? packed : 0;
    }
    return 0;
  }

  // Legacy pair helpers kept for compatibility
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

  function challengePlan(format, seats) {
    const host = seats.findIndex(s => s.role === 'you');
    const partner = seats.findIndex(s => s.role === 'human');
    if (host < 0 || seats.filter(s => s.role === 'human').length > 1 ||
        (partner >= 0 && format !== '2v2')) return null;
    const free = [0, 1, 2, 3].filter(i => i !== host && i !== partner);
    const next = seats.map(s => ['human', 'you'].includes(s.role) ? s : { role: 'empty' });
    let seatTeams = 0;
    if (format === '2v2') {
      const ally = partner >= 0 ? partner : (3 - host);
      if (partner < 0) {
        const idx = free.indexOf(ally);
        if (idx >= 0) free.splice(idx, 1);
        next[ally] = { role: 'open' };
      }
      seatTeams = packPair2v2(host, ally);
    } else if (format === '1v2') {
      seatTeams = packSinglePair(free[0], free[1]);
    } else if (format !== '1v1') return null;
    for (const i of free.slice(0, format === '1v1' ? 1 : 2)) next[i] = { role: 'bot-hard' };
    return { seats: next, seatTeams };
  }

  function sameSeatPair(a, b) {
    return a.length === 2 && b.length === 2 && a[0] === b[0] && a[1] === b[1];
  }

  function challengeFormat(seats, packed) {
    if (!Array.isArray(seats) || seats.length !== 4 || !validSeatTeams(packed)) return '';
    const humans = [];
    const open = [];
    const bots = [];
    for (let i = 0; i < 4; i++) {
      const role = seats[i] && seats[i].role;
      if (role === 'you' || role === 'human') humans.push(i);
      else if (role === 'open') open.push(i);
      else if (role === 'bot-hard') bots.push(i);
      else if (role !== 'empty') return '';
    }
    if (humans.length < 1 || humans.length > 2) return '';
    const active = activeSeatsFromSeats(seats);
    const { cleaned, t1, t2 } = collectTeamMembers(packed, active);
    if (t1.length >= 3 || t2.length >= 3) return '';

    // 1v1: 1 human vs 1 Hard bot in any 2 seats with no teams (mirrors bot_challenge.hpp)
    if (humans.length === 1 && open.length === 0 && bots.length === 1) {
      return packed === 0 && cleaned === 0 ? '1v1' : '';
    }

    // 1v2: 1 human vs 2 teamed Hard bots in any 3 seats (e.g. Red vs Green + Black)
    if (humans.length === 1 && open.length === 0 && bots.length === 2) {
      const botsPaired = (sameSeatPair(t1, bots) && t2.length <= 1) ||
        (sameSeatPair(t2, bots) && t1.length <= 1);
      return botsPaired ? '1v2' : '';
    }

    // 2v2 Co-op: 2 teamed humans (or 1 human + 1 open partner seat) vs 2 teamed Hard bots
    if (bots.length === 2 && humans.length + open.length === 2) {
      const humanSide = humans.concat(open).sort((a, b) => a - b);
      const splitSides = (sameSeatPair(t1, humanSide) && sameSeatPair(t2, bots)) ||
        (sameSeatPair(t1, bots) && sameSeatPair(t2, humanSide));
      return splitSides ? '2v2' : '';
    }

    // 2v2 with Hard Bot teammate: 1 human + 1 teamed Hard bot vs 2 teamed Hard bots
    if (humans.length === 1 && open.length === 0 && bots.length === 3) {
      return (t1.length === 2 && t2.length === 2) ? '2v2' : '';
    }

    return '';
  }

  function isBotRole(role) {
    return role === 'bot-easy' || role === 'bot-medium' || role === 'bot-hard';
  }

  function defaultBotRoleForSeats(seats, preferredRole) {
    if (isBotRole(preferredRole)) return preferredRole;
    if (Array.isArray(seats)) {
      for (let i = 0; i < seats.length; i++) {
        if (seats[i] && isBotRole(seats[i].role)) return seats[i].role;
      }
    }
    return 'bot-hard';
  }

  /**
   * Plan what happens when the host clicks an inactive (empty) color swatch `seat`
   * in Team 1 or Team 2:
   *  - Move an unassigned Solo bot into `seat` and assign it to `targetTeam` (keeps 1v2 clean).
   *  - Or if `targetTeam` is full and has a bot, swap the highest-index bot in `targetTeam`
   *    into `seat` (1-click Green+Blue -> Green+Black in 1v2).
   *  - Otherwise activate `seat` with a bot role and assign it to `targetTeam` (e.g. expanding
   *    1v2 into 2v2 with a Hard Bot teammate).
   */
  function activateSeatForTeam(seats, packed, seat, targetTeam, opts) {
    if (!Array.isArray(seats) || seats.length !== 4) return null;
    if (!validSeat(seat) || (targetTeam !== SEAT_TEAM.TEAM1 && targetTeam !== SEAT_TEAM.TEAM2)) return null;
    if (!seats[seat] || seats[seat].role !== 'empty') return null;

    const active = activeSeatsFromSeats(seats);
    if (active.length < 3) return null;
    const cleaned = maskSeatTeamsToActive(packed, active);
    const { t1, t2, solo } = collectTeamMembers(cleaned, active);
    const members = targetTeam === SEAT_TEAM.TEAM1 ? t1 : t2;
    const maxSize = getMaxTeamSize(active);
    const nextSeats = seats.map((s) => (s ? { ...s } : { role: 'empty' }));

    const soloBots = solo.filter((idx) => nextSeats[idx] && isBotRole(nextSeats[idx].role));
    if (soloBots.length > 0 && members.length < maxSize) {
      const src = soloBots[soloBots.length - 1];
      nextSeats[seat] = { ...nextSeats[src] };
      nextSeats[src] = { role: 'empty' };
      const nextTeams = setSeatTeam(setSeatTeam(cleaned, src, SEAT_TEAM.SOLO), seat, targetTeam);
      return { seats: nextSeats, seatTeams: nextTeams, action: 'move', sourceSeat: src };
    }

    if (members.length >= maxSize) {
      const teamBots = members.filter((idx) => nextSeats[idx] && isBotRole(nextSeats[idx].role));
      if (teamBots.length > 0) {
        const src = teamBots[teamBots.length - 1];
        nextSeats[seat] = { ...nextSeats[src] };
        nextSeats[src] = { role: 'empty' };
        const nextTeams = setSeatTeam(setSeatTeam(cleaned, src, SEAT_TEAM.SOLO), seat, targetTeam);
        return { seats: nextSeats, seatTeams: nextTeams, action: 'swap', sourceSeat: src };
      }
      if (active.length >= 4) return null;
    }

    const preferred = opts && typeof opts === 'object' ? opts.defaultRole : undefined;
    nextSeats[seat] = { role: defaultBotRoleForSeats(nextSeats, preferred) };
    const nextTeams = setSeatTeam(cleaned, seat, targetTeam);
    return { seats: nextSeats, seatTeams: nextTeams, action: 'activate', sourceSeat: -1 };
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
    const active = normalizeActiveSeats(activeSeats);
    if (active.length >= 2) {
      return [active[0], active[1]];
    }
    return [0, 1];
  }

  function coercePairToActiveSeats(activeSeats, teamA, teamB) {
    const active = normalizeActiveSeats(activeSeats);
    if (validTeamPair(teamA, teamB) && active.includes(teamA) && active.includes(teamB)) {
      return [teamA, teamB];
    }
    return defaultTeamPairForSeats(active);
  }

  function getSeatTeamAssignment(seatIdx, activeSeats, teamA, teamB) {
    if (!validSeat(seatIdx) || !validTeamPair(teamA, teamB)) return 'none';
    const active = normalizeActiveSeats(activeSeats);
    if (!active.includes(seatIdx)) return 'none';
    if (seatIdx === teamA || seatIdx === teamB) return 'team1';
    if (active.length === 3) return 'solo';
    return 'team2';
  }

  function toggleSeatTeam(seatIdx, activeSeats, teamA, teamB) {
    const active = normalizeActiveSeats(activeSeats);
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
    const active = normalizeActiveSeats(activeSeats);

    if (active.length === 4) {
      const pairs = [
        [0, 1, 2, 3],
        [0, 2, 1, 3],
        [0, 3, 1, 2],
      ];
      return pairs.map(([a, b, c, d]) => ({
        a,
        b,
        seatTeams: packPair2v2(a, b),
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
        seatTeams: packSinglePair(a, b),
        label: `${names[a]} + ${names[b]} vs ${names[solo]}`,
        shortLabel: `${DEFAULT_SEAT_SHORT[a]}+${DEFAULT_SEAT_SHORT[b]} vs ${DEFAULT_SEAT_SHORT[solo]}`,
      }));
    }

    return [];
  }

  function isPresetActive(preset, teamA, teamB, activeSeats) {
    if (!preset || !validTeamPair(teamA, teamB)) return false;
    if (teamA === preset.a && teamB === preset.b) return true;
    const active = normalizeActiveSeats(activeSeats);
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
    const active = normalizeActiveSeats(activeSeats);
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

  function shouldForcePublicSync(params) {
    if (!params || typeof params !== 'object') return false;
    const {
      isJoining,
      canAct,
      isLeader,
      desiredVisibility,
      pendingVisibility,
      serverRoom,
      serverConfirmedPublic,
    } = params;
    if (isJoining || !canAct || !isLeader) return false;
    if (serverConfirmedPublic === true) return false;
    if (desiredVisibility !== 'public') return false;
    if (pendingVisibility === 'invite') return false;
    return Boolean(serverRoom && serverRoom.isPublic !== true);
  }

  /**
   * Mirror C++ `Room::lobby_joinable` + `Room::listing` (`src/ants_server/room.cpp`)
   * against a decoded `RoomMsg` from `AntsLobbyNet`.
   * A public lobby is omitted from `GET /lobbies` when `starting`, `any_reserved()`
   * (non-zero `inGame` bits while not `starting`), missing a valid leader, or `open_colors() == 0`.
   */
  function analyzeServerRoomPresence(serverRoom) {
    if (!serverRoom || typeof serverRoom !== 'object') {
      return {
        isPublic: false,
        starting: false,
        hasLeader: false,
        hasReservedSeat: false,
        openSeats: 0,
        occupiedSeats: 0,
        totalSeats: 0,
        joinable: false,
      };
    }
    const isPublic = serverRoom.isPublic === true;
    const starting = serverRoom.starting === true;
    const hasLeader = Number.isInteger(serverRoom.leader) && serverRoom.leader >= 0 && serverRoom.leader < 4;
    const inGameMask = Number.isInteger(serverRoom.inGame) ? (serverRoom.inGame & 0x0f) : 0;

    const slots = Array.isArray(serverRoom.slots) ? serverRoom.slots : null;
    const plan = Array.isArray(serverRoom.plan) ? serverRoom.plan : null;

    let openSeats = 0;
    let peopleSeats = 0;
    let botSeats = 0;
    let totalSeats = 0;
    const hasReservedSeat = false;

    if (slots && slots.length >= 4 && plan && plan.length >= 4) {
      for (let s = 0; s < 4; s++) {
        const slot = slots[s];
        const slotState = slot && Number.isInteger(slot.state) ? slot.state : 0;
        const planKind = Number.isInteger(plan[s]) ? plan[s] : 0;
        if (slotState === 1 || slotState === 2) {
          peopleSeats++;
          totalSeats++;
        } else if (slotState === 3) {
          botSeats++;
          totalSeats++;
        } else {
          if (planKind === 0) {
            openSeats++;
            totalSeats++;
          } else if (planKind >= 1 && planKind <= 3) {
            botSeats++;
            totalSeats++;
          }
        }
      }
    }

    const occupiedSeats = peopleSeats + botSeats;
    const joinable = Boolean(
      isPublic &&
      !starting &&
      hasLeader &&
      openSeats > 0
    );

    return {
      isPublic,
      starting,
      hasLeader,
      hasReservedSeat,
      openSeats,
      occupiedSeats,
      totalSeats,
      joinable,
    };
  }

  /**
   * Returns true iff a lobby entry from `GET /lobbies` is publicly joinable right now:
   * public (not `private`), has a non-empty `code`, not `starting`, and has `free > 0`.
   * Post-match reopened rooms are never locked behind a rematch barrier.
   */
  function isListedLobbyJoinable(room) {
    if (!room || typeof room !== 'object') return false;
    if (room.private === true) return false;
    if (typeof room.code !== 'string' || !room.code.trim()) return false;
    if (room.starting === true) return false;
    if (room.post_match === true) return false;
    if (typeof room.free === 'number' && Number.isFinite(room.free)) return room.free > 0;
    const people = Number(room.people) || 0;
    const bots = Number(room.bots) || 0;
    const size = Math.max(1, Math.min(4, Number(room.size) || 4));
    return size - (people + bots) > 0;
  }

  /**
   * Computes display labels and joinability for a `GET /lobbies` card (both public and private,
   * including full (`free === 0`), `starting === true`, and `post_match === true` rooms; once
   * a player clicks Back to Lobby, `post_match` clears and open slots display as OPEN + Join).
   */
  function describeListedLobbyStatus(room) {
    const isPrivate = Boolean(room && room.private === true);
    const isStarting = Boolean(room && room.starting === true);
    const isPostMatch = Boolean(room && room.post_match === true);
    const isReserved = false;
    const people = Number(room && room.people) || 0;
    const bots = Number(room && room.bots) || 0;
    const size = Math.max(1, Math.min(4, Number(room && room.size) || 4));
    const filled = Math.min(size, people + bots);
    const freeSeats =
      room && typeof room.free === 'number' && Number.isFinite(room.free)
        ? Math.max(0, Math.floor(room.free))
        : Math.max(0, size - filled);
    const isFull = freeSeats === 0;
    const joinable = isListedLobbyJoinable(room);

    let badgeText = `${filled}/${size} OPEN`;
    let badgeCls = 'badge open';
    let footerNote = freeSeats === 1 ? '1 open seat' : `${freeSeats} open seats`;
    let actionLabel = 'Join';

    if (isPrivate) {
      badgeCls = 'badge locked';
      if (isStarting) {
        badgeText = 'Private \u00b7 Starting';
        footerNote = 'Match starting';
      } else if (isPostMatch) {
        badgeText = 'Private \u00b7 Post-Match';
        footerNote = 'Viewing scorecard';
      } else if (isFull) {
        badgeText = 'Private \u00b7 Full';
        footerNote = 'Room full';
      } else {
        badgeText = 'Private';
      }
    } else if (isStarting) {
      badgeCls = 'badge locked';
      badgeText = 'STARTING';
      footerNote = 'Match starting';
      actionLabel = 'Starting';
    } else if (isPostMatch) {
      badgeCls = 'badge locked';
      badgeText = 'POST-MATCH';
      footerNote = 'Viewing scorecard';
      actionLabel = 'Scorecard';
    } else if (isFull) {
      badgeCls = 'badge locked';
      badgeText = `${filled}/${size} FULL`;
      footerNote = 'Room full';
      actionLabel = 'Full';
    }

    return {
      isPrivate,
      isStarting,
      isPostMatch,
      isReserved,
      isFull,
      freeSeats,
      filled,
      size,
      joinable,
      badgeText,
      badgeCls,
      footerNote,
      actionLabel,
    };
  }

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

  const FFA_CONFIRM_OPT_OUT_KEY = 'ants_skip_ffa_start_confirm_v1';

  /**
   * True when at least two active/occupied seats share Team 1 or Team 2.
   */
  function hasAnyPairedTeam(packed, activeSeats) {
    const { t1, t2 } = collectTeamMembers(packed, activeSeats);
    return t1.length >= 2 || t2.length >= 2;
  }

  function isFfaConfirmOptedOut(storage) {
    if (!storage || typeof storage.getItem !== 'function') return false;
    try {
      const raw = storage.getItem(FFA_CONFIRM_OPT_OUT_KEY);
      return raw === '1' || raw === 'true';
    } catch (_err) {
      return false;
    }
  }

  function setFfaConfirmOptOut(storage, optedOut) {
    if (!storage) return false;
    try {
      if (optedOut) {
        if (typeof storage.setItem === 'function') {
          storage.setItem(FFA_CONFIRM_OPT_OUT_KEY, '1');
        }
      } else if (typeof storage.removeItem === 'function') {
        storage.removeItem(FFA_CONFIRM_OPT_OUT_KEY);
      }
      return true;
    } catch (_err) {
      return false;
    }
  }

  /**
   * Determines whether clicking Start Game should prompt the host that no teams
   * are paired in a 3+ occupied-seat room (Issue #486).
   */
  function shouldPromptNoTeamsFfaStart(opts) {
    if (!opts || typeof opts !== 'object') return false;
    if (opts.skipConfirm || opts.dontAskAgain) return false;
    if (opts.isLeader === false) return false;
    if (opts.storage && isFfaConfirmOptedOut(opts.storage)) return false;
    const active = Array.isArray(opts.activeSeats)
      ? normalizeActiveSeats(opts.activeSeats)
      : Array.isArray(opts.seats)
      ? activeSeatsFromSeats(opts.seats)
      : [];
    if (active.length < 3) return false;
    return !hasAnyPairedTeam(Number.isInteger(opts.seatTeams) ? opts.seatTeams : 0, active);
  }

  // ---- Ready-up nudge (#234): when the host presses START while people are not ready, the host's client sends a
  // tagged room-chat line (printable ASCII, <= 100 chars) that every client intercepts and renders as a polite system notice.
  const READY_NUDGE_TAG = '[READY?]';
  const READY_NUDGE_LIMIT = 100;
  const READY_NUDGE_SEND_GAP_MS = 8000; // the host: at most one nudge in this time (the room chat's own flood limit stands behind it)
  const READY_NUDGE_SHOW_GAP_MS = 4000; // a guest: at most one banner in this time

  function nudgeToken(name, max) {
    const raw = String(name == null ? '' : name)
      .replace(/[^\x20-\x7e]/g, '')
      .replace(/[[\]<>@]/g, '')
      .replace(/\s+/g, ' ')
      .trim();
    const stripped = raw.replace(/\s*\(guest\)$/i, '').trim();
    const t = stripped || raw;
    if (t.length <= max) return t;
    const cut = t.slice(0, max).trim();
    return cut.replace(/\s*\([^)]*$/, '').trim() || cut;
  }

  function formatPoliteNameList(names) {
    if (!Array.isArray(names) || names.length === 0) return '';
    if (names.length === 1) return names[0];
    if (names.length === 2) return names[0] + ' and ' + names[1];
    return names.slice(0, -1).join(', ') + ', and ' + names[names.length - 1];
  }

  function formatReadyNudgeNotice(waitingNames, limit) {
    const max = Number.isFinite(limit) && limit > 0 ? Math.floor(limit) : READY_NUDGE_LIMIT;
    const names = (Array.isArray(waitingNames) ? waitingNames : [])
      .map((n) => nudgeToken(n, 16))
      .filter(Boolean)
      .map((name) => '@' + name);
    const tail = ', click Ready Up, please.';
    const fallback = 'Please click Ready Up.';
    if (names.length > 0) {
      const full = formatPoliteNameList(names) + tail;
      if (full.length <= max) return full;
      for (let shown = names.length - 1; shown >= 1; shown--) {
        const rest = names.length - shown;
        const compact = names.slice(0, shown).join(', ') + ' +' + rest + ' more' + tail;
        if (compact.length <= max) return compact;
      }
    }
    return fallback.slice(0, max);
  }

  function buildReadyNudgeText(first, second, third) {
    const firstIsList = Array.isArray(first);
    const waitingNames = firstIsList ? first : second;
    const limit = firstIsList ? second : third;
    const max = Number.isFinite(limit) && limit > 0 ? Math.floor(limit) : READY_NUDGE_LIMIT;
    const prefix = READY_NUDGE_TAG + ' ';
    if (max <= prefix.length) return prefix.trim().slice(0, max);
    return prefix + formatReadyNudgeNotice(waitingNames, max - prefix.length);
  }

  function parseReadyNudge(text) {
    if (typeof text !== 'string' || !text.startsWith(READY_NUDGE_TAG + ' ')) return null;
    const body = text
      .slice(READY_NUDGE_TAG.length + 1)
      .replace(/[^\x20-\x7e]/g, '')
      .replace(/\s+/g, ' ')
      .trim();
    if (!body) return null;
    const legacyMatch = /^.+?\bwants to start\s*-\s*waiting on\s+(.+?)\.\s*Click READY UP!$/i.exec(body);
    if (legacyMatch) {
      const rawNames = legacyMatch[1].split(/\s*,\s*/).filter(Boolean);
      if (rawNames.length > 0) return formatReadyNudgeNotice(rawNames, READY_NUDGE_LIMIT);
    }
    if (/^.+?\bwants to start\s*-\s*not everyone is ready\.\s*Click READY UP!$/i.test(body)) {
      return 'Please click Ready Up.';
    }
    return body;
  }

  function isReadyNudgeText(text) {
    return parseReadyNudge(text) !== null;
  }

  function gapElapsed(lastAt, now, gapMs) {
    const n = Number(now);
    const l = Number(lastAt);
    if (!Number.isFinite(n)) return false;
    if (!Number.isFinite(l) || l <= 0) return true;
    return n < l || n - l >= gapMs;
  }

  function canSendReadyNudge(lastSentAt, now) {
    return gapElapsed(lastSentAt, now, READY_NUDGE_SEND_GAP_MS);
  }

  // A banner is for a person who must ready, has not, and only when the line comes from the room's current leader
  // (chat text is untrusted: a line from anyone else, or one that is not the tagged text, is just chat).
  function shouldShowReadyNudge(o) {
    const x = o || {};
    if (!isReadyNudgeText(x.text)) return false;
    if (x.isLeader || x.isReady || !x.mustReady) return false;
    if (x.isFromLeader === false) return false;
    const author = String(x.author || '').trim().toLowerCase();
    const leader = String(x.leaderName || '').trim().toLowerCase();
    if (!author || author !== leader) return false;
    return gapElapsed(x.lastShownAt, x.now, READY_NUDGE_SHOW_GAP_MS);
  }

  return {
    READY_NUDGE_TAG,
    READY_NUDGE_LIMIT,
    READY_NUDGE_SEND_GAP_MS,
    READY_NUDGE_SHOW_GAP_MS,
    formatReadyNudgeNotice,
    buildReadyNudgeText,
    parseReadyNudge,
    isReadyNudgeText,
    canSendReadyNudge,
    shouldShowReadyNudge,
    NO_TEAM,
    SEAT_TEAM,
    DEFAULT_SEAT_LABELS,
    DEFAULT_SEAT_SHORT,
    FFA_CONFIRM_OPT_OUT_KEY,
    validSeat,
    seatTeamAt,
    setSeatTeam,
    validSeatTeams,
    packSinglePair,
    packPair2v2,
    packTwoPairs,
    packTrio,
    maskSeatTeamsToActive,
    getMaxTeamSize,
    getTeamMemberCount,
    isTeamFull,
    canToggleSeatInTeam,
    syncTeamsExpandedFromServer,
    applyTeamsModeToggle,
    getSeatShortInitial,
    toggleSeatInTeam,
    cycleSeatTeam,
    getSeatTeamRole,
    getTeamsModeLabel,
    formatSeatTeamsSummary,
    formatSeatTeamsCliArg,
    parseTeamsSpecToPacked,
    validTeamPair,
    normalizeTeamPair,
    parseTeamPairText,
    formatTeamsCliArg,
    challengePlan,
    challengeFormat,
    activateSeatForTeam,
    activeSeatsFromSeats,
    defaultTeamPairForSeats,
    coercePairToActiveSeats,
    getSeatTeamAssignment,
    toggleSeatTeam,
    getQuickTeamPresets,
    isPresetActive,
    formatTeamsSummary,
    shouldForcePublicSync,
    analyzeServerRoomPresence,
    isListedLobbyJoinable,
    describeListedLobbyStatus,
    computeReadySummary,
    hasAnyPairedTeam,
    isFfaConfirmOptedOut,
    setFfaConfirmOptOut,
    shouldPromptNoTeamsFfaStart,
  };
});
