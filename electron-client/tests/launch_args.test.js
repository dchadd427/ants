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
