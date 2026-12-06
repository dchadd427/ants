'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { toGameWsUrl, buildFillBotsPlan, buildGameArgs } = require('../src/launch_args');

const BASE_SETTINGS = {
  playerName: 'Player',
  displayMode: 'fullscreen',
  resolution: '1920x1080',
  displayIndex: 0,
  showFps: false,
  showPing: true,
  startCardSeconds: 10,
};

test('toGameWsUrl converts http/https/ws/wss URLs to /ws door URL', () => {
  assert.equal(toGameWsUrl('http://127.0.0.1:8080'), 'ws://127.0.0.1:8080/ws');
  assert.equal(toGameWsUrl('http://127.0.0.1:8080/'), 'ws://127.0.0.1:8080/ws');
  assert.equal(toGameWsUrl('https://beta.playants.org'), 'wss://beta.playants.org/ws');
  assert.equal(toGameWsUrl('ws://127.0.0.1:8080/ws'), 'ws://127.0.0.1:8080/ws');
  assert.equal(toGameWsUrl('wss://beta.playants.org/ws/'), 'wss://beta.playants.org/ws');
  assert.equal(toGameWsUrl('not-a-url'), '');
});

test('buildFillBotsPlan encodes 4-seat bot levels', () => {
  assert.equal(buildFillBotsPlan([]), '');
  assert.equal(buildFillBotsPlan([{ seat: 1, level: 'hard' }]), 'none,hard,none,none');
  assert.equal(
    buildFillBotsPlan([
      { seat: 1, level: 'easy' },
      { seat: 3, level: 'medium' },
    ]),
    'none,easy,none,medium'
  );
});

test('buildGameArgs builds online Public/Private room creation flags without local-only flags', () => {
  const args = buildGameArgs(
    {
      joinUrl: 'http://127.0.0.1:8080',
      room: 'nz3-d22',
      seat: 0,
      roomMap: 'C:\\GitHub\\Ants-3D\\Original-Ants\\Maps\\TINY.LVL',
      roomSeats: 2,
      roomTeams: 'ffa',
      roomLeaderStart: true,
      startWhen: 1,
      bots: [{ seat: 1, level: 'hard' }],
      fullscreen: true,
      display: 0,
    },
    BASE_SETTINGS
  );

  assert.ok(args.includes('--join-url'));
  assert.equal(args[args.indexOf('--join-url') + 1], 'ws://127.0.0.1:8080/ws');
  assert.equal(args[args.indexOf('--room') + 1], 'nz3-d22');
  assert.equal(args[args.indexOf('--seat') + 1], '0');
  assert.equal(args[args.indexOf('--room-map') + 1], 'TINY.LVL');
  assert.equal(args[args.indexOf('--room-seats') + 1], '2');
  assert.equal(args[args.indexOf('--room-teams') + 1], 'ffa');
  assert.ok(args.includes('--room-leader-start'));
  assert.equal(args[args.indexOf('--fill-bots') + 1], 'none,hard,none,none');
  assert.equal(args[args.indexOf('--start-when') + 1], '1');

  // Must never include local-only or invalid flags alongside --join-url
  assert.ok(!args.includes('--server'));
  assert.ok(!args.includes('--map'));
  assert.ok(!args.includes('--player'));
  assert.ok(!args.includes('--bot'));
  assert.ok(!args.includes('--game-mode'));
  assert.ok(!args.includes('--start-card-seconds'));
});

test('buildGameArgs converts legacy opts.server + opts.room into --join-url', () => {
  const args = buildGameArgs(
    {
      server: 'https://beta.playants.org',
      room: 'abc-123',
    },
    BASE_SETTINGS
  );
  assert.equal(args[args.indexOf('--join-url') + 1], 'wss://beta.playants.org/ws');
  assert.equal(args[args.indexOf('--room') + 1], 'abc-123');
  assert.ok(!args.includes('--server'));
});

test('buildGameArgs preserves Solo (Bots) local launch flags', () => {
  const args = buildGameArgs(
    {
      map: 'C:\\GitHub\\Ants-3D\\Original-Ants\\Maps\\TINY.LVL',
      player: 0,
      bots: [{ seat: 1, level: 'hard' }],
      teams: 'ffa',
      gameMode: 'highest-score',
      startCardSeconds: 10,
    },
    BASE_SETTINGS
  );
  assert.equal(args[args.indexOf('--map') + 1], 'C:\\GitHub\\Ants-3D\\Original-Ants\\Maps\\TINY.LVL');
  assert.equal(args[args.indexOf('--player') + 1], '0');
  assert.equal(args[args.indexOf('--bot') + 1], '1:hard');
  assert.equal(args[args.indexOf('--teams') + 1], 'ffa');
  assert.equal(args[args.indexOf('--game-mode') + 1], 'highest-score');
  assert.equal(args[args.indexOf('--start-card-seconds') + 1], '10');
  assert.ok(!args.includes('--join-url'));
});

test('buildGameArgs preserves replay and live spectate flags', () => {
  const args = buildGameArgs(
    {
      replay: 'C:\\Temp\\live.antsrep',
      replayLive: true,
    },
    BASE_SETTINGS
  );
  assert.equal(args[args.indexOf('--replay') + 1], 'C:\\Temp\\live.antsrep');
  assert.ok(args.includes('--replay-live'));
  assert.ok(!args.includes('--join-url'));
  assert.ok(!args.includes('--map'));
});

test('buildGameArgs passes --seat-key for valid 32-hex keys when online and ignores invalid or offline keys', () => {
  const validKey = 'A1B2C3D4E5F60718293A4B5C6D7E8F90';
  const onlineArgs = buildGameArgs(
    {
      joinUrl: 'http://127.0.0.1:8080',
      room: 'room-1',
      seat: 2,
      seatKey: `  ${validKey}  `,
    },
    BASE_SETTINGS
  );
  assert.ok(onlineArgs.includes('--seat-key'));
  assert.equal(onlineArgs[onlineArgs.indexOf('--seat-key') + 1], validKey.toLowerCase());

  const badKeys = ['', 'short', 'zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz', '0'.repeat(32)];
  for (const bad of badKeys) {
    const args = buildGameArgs(
      {
        joinUrl: 'http://127.0.0.1:8080',
        room: 'room-1',
        seatKey: bad,
      },
      BASE_SETTINGS
    );
    assert.ok(!args.includes('--seat-key'), `expected invalid seatKey "${bad}" to be ignored`);
  }

  const offlineArgs = buildGameArgs(
    {
      map: 'TREASURE.LVL',
      seatKey: validKey,
    },
    BASE_SETTINGS
  );
  assert.ok(!offlineArgs.includes('--seat-key'));
});

test('buildGameArgs passes --lighting preset for both online and offline launches and ignores invalid values', () => {
  const presets = ['day', 'sunset', 'night', 'twilight', 'overcast'];
  for (const preset of presets) {
    const onlineArgs = buildGameArgs(
      {
        joinUrl: 'https://beta.playants.org',
        room: 'room-4',
        lighting: preset.toUpperCase(),
      },
      BASE_SETTINGS
    );
    assert.equal(onlineArgs[onlineArgs.indexOf('--lighting') + 1], preset);

    const offlineArgs = buildGameArgs(
      {
        map: 'TREASURE.LVL',
        lighting: preset,
      },
      BASE_SETTINGS
    );
    assert.equal(offlineArgs[offlineArgs.indexOf('--lighting') + 1], preset);
  }

  const invalidArgs = buildGameArgs(
    {
      map: 'TREASURE.LVL',
      lighting: 'neon-disco',
    },
    BASE_SETTINGS
  );
  assert.ok(!invalidArgs.includes('--lighting'));
});

test('buildGameArgs extracts roomMap basename for both POSIX and Windows paths', () => {
  const posixArgs = buildGameArgs(
    {
      joinUrl: 'http://127.0.0.1:8080',
      room: 'room-2',
      roomMap: '/Users/dev/Desktop/Ants-3D/ants-server/Original-Ants/Maps/TREASURE.LVL',
    },
    BASE_SETTINGS
  );
  assert.equal(posixArgs[posixArgs.indexOf('--room-map') + 1], 'TREASURE.LVL');

  const winArgs = buildGameArgs(
    {
      joinUrl: 'http://127.0.0.1:8080',
      room: 'room-3',
      roomMap: 'C:\\Users\\Dev\\Ants-3D\\Community-Maps\\MyArena.lvl',
    },
    BASE_SETTINGS
  );
  assert.equal(winArgs[winArgs.indexOf('--room-map') + 1], 'MyArena.lvl');
});
