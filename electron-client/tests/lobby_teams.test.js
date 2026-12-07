'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');

const teams = require('../src/lobby_teams');

test('custom team pair encoding supports all three 4-player 2v2 combos and all 3-player 2v1 pairs', () => {
  // All 3 4-seat 2v2 combos
  assert.equal(teams.formatTeamsCliArg(0, 1), '0+1');
  assert.equal(teams.formatTeamsCliArg(0, 2), '0+2');
  assert.equal(teams.formatTeamsCliArg(0, 3), '0+3');
  assert.equal(teams.formatTeamsCliArg(255, 255), 'ffa');

  // 3-player 2v1 pairs (e.g. Black + Green vs Red, Red + Blue vs Black)
  assert.deepEqual(teams.normalizeTeamPair(3, 0), [0, 3]);
  assert.equal(teams.formatTeamsCliArg(0, 3), '0+3');
  assert.deepEqual(teams.parseTeamPairText('3+0'), [0, 3]);
  assert.deepEqual(teams.parseTeamPairText('1+2'), [1, 2]);
  assert.deepEqual(teams.parseTeamPairText('2+2'), [255, 255]);
  assert.deepEqual(teams.parseTeamPairText('ffa'), [255, 255]);

  // Quick presets for 4 seats
  const presets4 = teams.getQuickTeamPresets([0, 1, 2, 3]);
  assert.equal(presets4.length, 3);
  assert.deepEqual(
    presets4.map((p) => `${p.a}+${p.b}`),
    ['0+1', '0+2', '0+3']
  );
  assert.equal(teams.formatTeamsSummary([0, 1, 2, 3], 0, 3), 'Green + Black vs Red + Blue');
  assert.equal(teams.isPresetActive(presets4[2], 0, 3, [0, 1, 2, 3]), true);
  // Complementary 2v2 partition (1+2 == 0+3 vs 1+2)
  assert.equal(teams.isPresetActive(presets4[2], 1, 2, [0, 1, 2, 3]), true);
  assert.equal(teams.isPresetActive(presets4[0], 1, 2, [0, 1, 2, 3]), false);

  // Quick presets for 3 seats (Green=0, Red=1, Black=3)
  const presets3 = teams.getQuickTeamPresets([0, 1, 3]);
  assert.equal(presets3.length, 3);
  assert.deepEqual(
    presets3.map((p) => `${p.a}+${p.b}`),
    ['0+1', '0+3', '1+3']
  );
  assert.equal(teams.formatTeamsSummary([0, 1, 3], 0, 3), 'Green + Black vs Red (Solo)');
  assert.equal(teams.getSeatTeamAssignment(0, [0, 1, 3], 0, 3), 'team1');
  assert.equal(teams.getSeatTeamAssignment(3, [0, 1, 3], 0, 3), 'team1');
  assert.equal(teams.getSeatTeamAssignment(1, [0, 1, 3], 0, 3), 'solo');
  assert.equal(teams.getSeatTeamAssignment(2, [0, 1, 3], 0, 3), 'none');
});

test('toggleSeatTeam flips clicked seat cleanly across 4-seat 2v2 and 3-seat 2v1 while staying Protocol-31 valid', () => {
  const active4 = [0, 1, 2, 3];
  // Start with Green+Red (0+1) vs Blue+Black (2+3)
  let [a, b] = [0, 1];

  // Click Black (3, currently Team 2) -> moves Black onto Team 1 (0+3)
  [a, b] = teams.toggleSeatTeam(3, active4, a, b);
  assert.deepEqual([a, b], [0, 3]);
  assert.equal(teams.getSeatTeamAssignment(3, active4, a, b), 'team1');

  // Click Green (0, currently Team 1) -> moves Green onto Team 2 (1+3)
  [a, b] = teams.toggleSeatTeam(0, active4, a, b);
  assert.ok(teams.validTeamPair(a, b));
  assert.equal(teams.getSeatTeamAssignment(0, active4, a, b), 'team2');

  // 3-seat 2v1 (seats 0, 1, 3): start 0+1 vs 3 (Solo)
  const active3 = [0, 1, 3];
  let [a3, b3] = [0, 1];
  // Click Solo seat 3 -> moves 3 onto Team 1 (0+3 vs 1 Solo)
  [a3, b3] = teams.toggleSeatTeam(3, active3, a3, b3);
  assert.deepEqual([a3, b3], [0, 3]);
  assert.equal(teams.getSeatTeamAssignment(3, active3, a3, b3), 'team1');
  assert.equal(teams.getSeatTeamAssignment(1, active3, a3, b3), 'solo');

  // Click Team 1 seat 0 -> moves 0 to Solo (1+3 vs 0 Solo)
  [a3, b3] = teams.toggleSeatTeam(0, active3, a3, b3);
  assert.deepEqual([a3, b3], [1, 3]);
  assert.equal(teams.getSeatTeamAssignment(0, active3, a3, b3), 'solo');
});

test('shouldForcePublicSync recovers public visibility when reclaiming an unexpired slot (created === false)', () => {
  // Host opens room-1 as public, server replies created=false with isPublic=false -> MUST force setPublic(true)
  assert.equal(
    teams.shouldForcePublicSync({
      isJoining: false,
      canAct: true,
      isLeader: true,
      desiredVisibility: 'public',
      pendingVisibility: 'public',
      serverRoom: { isPublic: false },
    }),
    true
  );

  // Already public on server -> no redundant call
  assert.equal(
    teams.shouldForcePublicSync({
      isJoining: false,
      canAct: true,
      isLeader: true,
      desiredVisibility: 'public',
      pendingVisibility: '',
      serverRoom: { isPublic: true },
    }),
    false
  );

  // Host explicitly chose Private ('invite') -> MUST NOT force public
  assert.equal(
    teams.shouldForcePublicSync({
      isJoining: false,
      canAct: true,
      isLeader: true,
      desiredVisibility: 'invite',
      pendingVisibility: 'invite',
      serverRoom: { isPublic: false },
    }),
    false
  );

  // Joining guest -> MUST NEVER force public
  assert.equal(
    teams.shouldForcePublicSync({
      isJoining: true,
      canAct: true,
      isLeader: true,
      desiredVisibility: 'public',
      pendingVisibility: '',
      serverRoom: { isPublic: false },
    }),
    false
  );

  // Non-leader -> MUST NOT force public
  assert.equal(
    teams.shouldForcePublicSync({
      isJoining: false,
      canAct: true,
      isLeader: false,
      desiredVisibility: 'public',
      pendingVisibility: '',
      serverRoom: { isPublic: false },
    }),
    false
  );
});

test('computeReadySummary tracks guest Ready Up transitions accurately', () => {
  const hostOnly = [
    { role: 'you', name: 'Alice', isLeader: true, mustReady: false, ready: false },
    { role: 'bot-hard' },
    { role: 'open' },
    { role: 'empty' },
  ];
  assert.deepEqual(teams.computeReadySummary(hostOnly, true), {
    totalGuests: 0,
    readyGuests: 0,
    waitingNames: [],
    allReady: true,
  });

  // 2 guests join: neither ready yet
  const twoUnready = [
    { role: 'you', name: 'Alice', isLeader: true, mustReady: false, ready: false },
    { role: 'human', name: 'Bob', isLeader: false, mustReady: true, ready: false },
    { role: 'human', name: 'Cara', isLeader: false, mustReady: true, ready: false },
    { role: 'open' },
  ];
  assert.deepEqual(teams.computeReadySummary(twoUnready, true), {
    totalGuests: 2,
    readyGuests: 0,
    waitingNames: ['Bob', 'Cara'],
    allReady: false,
  });

  // Bob clicks READY UP
  twoUnready[1].ready = true;
  assert.deepEqual(teams.computeReadySummary(twoUnready, true), {
    totalGuests: 2,
    readyGuests: 1,
    waitingNames: ['Cara'],
    allReady: false,
  });

  // Cara clicks READY UP -> all ready!
  twoUnready[2].ready = true;
  assert.deepEqual(teams.computeReadySummary(twoUnready, true), {
    totalGuests: 2,
    readyGuests: 2,
    waitingNames: [],
    allReady: true,
  });

  // Offline lobby -> always allReady with 0 guests
  assert.deepEqual(teams.computeReadySummary(twoUnready, false), {
    totalGuests: 0,
    readyGuests: 0,
    waitingNames: [],
    allReady: true,
  });
});

test('Protocol 32 seatTeams supports FFA, 2v1, 2v1v1, 2v2, partial selections, and 1-click toggle/deselect', () => {
  const active4 = [0, 1, 2, 3];
  const active3 = [0, 1, 3];

  // Start FFA (0)
  let packed = 0;
  assert.equal(teams.getTeamsModeLabel(packed, active4), 'FFA');
  assert.equal(teams.formatSeatTeamsCliArg(packed, active4), 'ffa');

  // Toggle Green (0) into Team 1 -> partial Team 1: 1/2
  packed = teams.toggleSeatInTeam(packed, 0, teams.SEAT_TEAM.TEAM1, active4);
  assert.equal(teams.seatTeamAt(packed, 0), teams.SEAT_TEAM.TEAM1);
  assert.equal(teams.getTeamsModeLabel(packed, active4), 'Team 1: 1/2');

  // Toggle Red (1) into Team 1 -> 2v1v1!
  packed = teams.toggleSeatInTeam(packed, 1, teams.SEAT_TEAM.TEAM1, active4);
  assert.equal(teams.getTeamsModeLabel(packed, active4), '2v1v1');
  assert.equal(teams.formatSeatTeamsCliArg(packed, active4), '0+1-');
  assert.equal(teams.formatSeatTeamsSummary(packed, active4), '2v1v1: Team 1 (Green + Red) vs Blue vs Black');

  // Trying to add Blue (2) to full Team 1 (2/2) is ignored
  assert.equal(teams.toggleSeatInTeam(packed, 2, teams.SEAT_TEAM.TEAM1, active4), packed);

  // Add Blue (2) and Black (3) to Team 2 -> 2v2!
  packed = teams.toggleSeatInTeam(packed, 2, teams.SEAT_TEAM.TEAM2, active4);
  packed = teams.toggleSeatInTeam(packed, 3, teams.SEAT_TEAM.TEAM2, active4);
  assert.equal(teams.getTeamsModeLabel(packed, active4), '2v2');
  assert.equal(teams.formatSeatTeamsCliArg(packed, active4), '0+1');
  assert.equal(teams.formatSeatTeamsSummary(packed, active4), '2v2: Team 1 (Green + Red) vs Team 2 (Blue + Black)');

  // 1-click deselect Black (3) from Team 2 -> back to 2v1v1 (Blue becomes lone partial, effectively solo)
  packed = teams.toggleSeatInTeam(packed, 3, teams.SEAT_TEAM.TEAM2, active4);
  assert.equal(teams.seatTeamAt(packed, 3), teams.SEAT_TEAM.SOLO);
  assert.equal(teams.getTeamsModeLabel(packed, active4), '2v1v1');

  // 3-seat 2v1
  const p3 = teams.packSinglePair(0, 3);
  assert.equal(teams.getTeamsModeLabel(p3, active3), '2v1');
  assert.equal(teams.formatSeatTeamsSummary(p3, active3), '2v1: Team 1 (Green + Black) vs Red');
  assert.equal(teams.formatSeatTeamsCliArg(p3, active3), '0+3-');

  // Parsing CLI specs roundtrips 2v1v1, 2v2, and t:ABCD
  assert.equal(teams.parseTeamsSpecToPacked('0+1-'), teams.packSinglePair(0, 1));
  assert.equal(teams.parseTeamsSpecToPacked('0+1'), teams.packPair2v2(0, 1));
  assert.equal(teams.parseTeamsSpecToPacked('0+2,1+3'), teams.packTwoPairs(0, 2, 1, 3));
  assert.equal(teams.parseTeamsSpecToPacked('t:1100'), teams.packSinglePair(0, 1));
  assert.equal(teams.parseTeamsSpecToPacked('ffa'), 0);

  // Validation rejects invalid 2-bit value 3 or >2 members per team
  assert.equal(teams.validSeatTeams(0x03), false);
  assert.equal(teams.validSeatTeams(0x15), false); // 3 seats on Team 1
  assert.equal(teams.validSeatTeams(teams.packSinglePair(0, 1)), true);
  assert.equal(teams.validSeatTeams(teams.packPair2v2(0, 1)), true);
});
