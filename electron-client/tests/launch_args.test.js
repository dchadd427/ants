'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const {
  toGameWsUrl,
  normalizeMapServerUrl,
  normalizeTeamColorsSpec,
  buildFillBotsPlan,
  redactSensitiveArgs,
  buildGameArgs,
} = require('../src/launch_args');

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
  assert.equal(toGameWsUrl('https://play.playants.org'), 'wss://play.playants.org/ws');
  assert.equal(toGameWsUrl('ws://127.0.0.1:8080/ws'), 'ws://127.0.0.1:8080/ws');
  assert.equal(toGameWsUrl('wss://play.playants.org/ws/'), 'wss://play.playants.org/ws');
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
      server: 'https://play.playants.org',
      room: 'abc-123',
    },
    BASE_SETTINGS
  );
  assert.equal(args[args.indexOf('--join-url') + 1], 'wss://play.playants.org/ws');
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

test('buildGameArgs passes --name-pass for valid Protocol 29 passes when online and ignores invalid or offline passes', () => {
  const validPass = '1893456000.0123456789abcdef0123456789abcdef';
  const onlineArgs = buildGameArgs(
    {
      joinUrl: 'https://play.playants.org',
      room: 'room-1',
      name: 'Alice',
      namePass: `  ${validPass}  `,
    },
    BASE_SETTINGS
  );
  assert.ok(onlineArgs.includes('--name-pass'));
  assert.equal(onlineArgs[onlineArgs.indexOf('--name-pass') + 1], validPass);
  assert.equal(onlineArgs[onlineArgs.indexOf('--name') + 1], 'Alice');

  const badPasses = [
    '',
    '0.0123456789abcdef0123456789abcdef',
    '1893456000.0123456789ABCDEF0123456789ABCDEF',
    '1893456000.short',
    'not-a-pass',
    '1893456000.0123456789abcdef0123456789abcdef --extra',
  ];
  for (const bad of badPasses) {
    const args = buildGameArgs(
      {
        joinUrl: 'https://play.playants.org',
        room: 'room-1',
        namePass: bad,
      },
      BASE_SETTINGS
    );
    assert.ok(!args.includes('--name-pass'), `expected invalid namePass "${bad}" to be ignored`);
  }

  const offlineArgs = buildGameArgs(
    {
      map: 'TREASURE.LVL',
      namePass: validPass,
    },
    BASE_SETTINGS
  );
  assert.ok(!offlineArgs.includes('--name-pass'));
});

test('buildGameArgs passes --lighting preset for both online and offline launches and ignores invalid values', () => {
  const presets = ['day', 'sunset', 'night', 'twilight', 'overcast', 'storm', 'snow'];
  for (const preset of presets) {
    const onlineArgs = buildGameArgs(
      {
        joinUrl: 'https://play.playants.org',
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

test('buildGameArgs passes --map-server and --map-cache across online, offline, replay, and live launches', () => {
  const scenarios = [
    { joinUrl: 'http://127.0.0.1:8080', room: 'room-1', mapServer: 'http://127.0.0.1:8080/', mapCache: '/tmp/maps-cache' },
    { map: '/tmp/maps-cache/Arena.lvl', player: 0, mapServer: 'https://play.playants.org/', mapCache: 'C:\\Ants\\maps-cache' },
    { replay: '/tmp/match.antsrep', mapServer: 'https://play.playants.org', mapCache: '/var/cache/ants' },
    { replay: '/tmp/live.antsrep', replayLive: true, mapServer: 'http://127.0.0.1:8080', mapCache: '/var/cache/ants' },
  ];

  for (const opts of scenarios) {
    const args = buildGameArgs(opts, BASE_SETTINGS);
    assert.ok(args.includes('--map-server'), 'expected --map-server to be included');
    assert.equal(args[args.indexOf('--map-server') + 1], opts.mapServer.replace(/\/+$/, ''));
    assert.ok(args.includes('--map-cache'), 'expected --map-cache to be included');
    assert.equal(args[args.indexOf('--map-cache') + 1], opts.mapCache);
  }

  assert.equal(normalizeMapServerUrl('ftp://bad.example.com'), '');
  assert.equal(normalizeMapServerUrl('javascript:alert(1)'), '');
  const badArgs = buildGameArgs(
    { map: 'TREASURE.LVL', mapServer: 'ws://127.0.0.1:8080/ws', mapCache: '   ' },
    BASE_SETTINGS
  );
  assert.ok(!badArgs.includes('--map-server'));
  assert.ok(!badArgs.includes('--map-cache'));
});

test('normalizeTeamColorsSpec and buildGameArgs emit --team-colors for valid hex specs and safely ignore invalid values', () => {
  assert.equal(normalizeTeamColorsSpec(['', '', '#9B59B6', 'f59e0b']), ',,9b59b6,f59e0b');
  assert.equal(normalizeTeamColorsSpec(['#22c55e', '#e83a30', '#9b59b6', '#f5b82e']), '22c55e,e83a30,9b59b6,f5b82e');
  assert.equal(normalizeTeamColorsSpec(',,#06B6D4,'), ',,06b6d4,');
  assert.equal(normalizeTeamColorsSpec(['', '', '', '']), '');
  assert.equal(normalizeTeamColorsSpec(['nothex', '#123', '#zzzzzz', '1234567']), '');
  assert.equal(normalizeTeamColorsSpec(['bad', '#14b8a6', 'xyz', '#EC4899']), ',14b8a6,,ec4899');

  const onlineArgs = buildGameArgs(
    {
      joinUrl: 'http://127.0.0.1:8080',
      room: 'room-1',
      teamColors: ['', '', '#9b59b6', '#f59e0b'],
    },
    BASE_SETTINGS
  );
  assert.ok(onlineArgs.includes('--team-colors'));
  assert.equal(onlineArgs[onlineArgs.indexOf('--team-colors') + 1], ',,9b59b6,f59e0b');

  const soloArgs = buildGameArgs(
    {
      map: 'TREASURE.LVL',
      teams: '0+3',
      teamColors: ['#9B59B6', '', '', '#06B6D4'],
    },
    BASE_SETTINGS
  );
  assert.equal(soloArgs[soloArgs.indexOf('--teams') + 1], '0+3');
  assert.equal(soloArgs[soloArgs.indexOf('--team-colors') + 1], '9b59b6,,,06b6d4');

  const invalidArgs = buildGameArgs(
    {
      map: 'TREASURE.LVL',
      teamColors: ['red', '#fff', '', 'javascript:1'],
    },
    BASE_SETTINGS
  );
  assert.ok(!invalidArgs.includes('--team-colors'));
});

test('buildGameArgs emits --quality and --no-shadows from options or settings and ignores invalid values', () => {
  for (const level of ['low', 'medium', 'high']) {
    const args = buildGameArgs(
      { map: 'TREASURE.LVL', graphicsQuality: level.toUpperCase(), shadows: false },
      BASE_SETTINGS
    );
    assert.equal(args[args.indexOf('--quality') + 1], level);
    assert.ok(args.includes('--no-shadows'));
  }

  const fromSettings = buildGameArgs(
    { map: 'TREASURE.LVL' },
    { ...BASE_SETTINGS, graphicsQuality: 'medium', shadows: false }
  );
  assert.equal(fromSettings[fromSettings.indexOf('--quality') + 1], 'medium');
  assert.ok(fromSettings.includes('--no-shadows'));

  const overrideShadowsOn = buildGameArgs(
    { map: 'TREASURE.LVL', graphicsQuality: 'high', shadows: true },
    { ...BASE_SETTINGS, graphicsQuality: 'low', shadows: false }
  );
  assert.equal(overrideShadowsOn[overrideShadowsOn.indexOf('--quality') + 1], 'high');
  assert.ok(!overrideShadowsOn.includes('--no-shadows'));

  const invalidQuality = buildGameArgs(
    { map: 'TREASURE.LVL', graphicsQuality: 'ultra' },
    BASE_SETTINGS
  );
  assert.ok(!invalidQuality.includes('--quality'));
  assert.ok(!invalidQuality.includes('--no-shadows'));
  assert.ok(!invalidQuality.includes('--no-zoom'));

  const noZoomFromOpts = buildGameArgs(
    { map: 'TREASURE.LVL', zoomEnabled: false },
    BASE_SETTINGS
  );
  assert.ok(noZoomFromOpts.includes('--no-zoom'));

  const noZoomFromSettings = buildGameArgs(
    { map: 'TREASURE.LVL' },
    { ...BASE_SETTINGS, zoomEnabled: false }
  );
  assert.ok(noZoomFromSettings.includes('--no-zoom'));

  const zoomOverrideOn = buildGameArgs(
    { map: 'TREASURE.LVL', zoomEnabled: true },
    { ...BASE_SETTINGS, zoomEnabled: false }
  );
  assert.ok(!zoomOverrideOn.includes('--no-zoom'));
});

test('buildGameArgs enforces strict CLI allowlists, pinnedOrigin, and redactSensitiveArgs', () => {
  // Reject option injection (leading '-') and control chars across CLI flags
  const injectedOnline = buildGameArgs(
    {
      joinUrl: 'https://play.playants.org',
      room: '--server',
      token: '--evil',
      roomTeams: '9+9',
      fillBots: 'none,evil,none,none',
      roomMap: '--bad.lvl',
      name: '  --Alice\r\n\x07  ',
      mapCache: '--cache',
    },
    BASE_SETTINGS,
    { allowLoopback: false, pinnedOrigin: 'https://play.playants.org' }
  );
  assert.ok(!injectedOnline.includes('--room'), 'leading hyphen room must be rejected');
  assert.ok(!injectedOnline.includes('--token'), 'leading hyphen token must be rejected');
  assert.ok(!injectedOnline.includes('--room-teams'), 'invalid roomTeams must be rejected');
  assert.ok(!injectedOnline.includes('--fill-bots'), 'invalid fillBots must be rejected');
  assert.ok(!injectedOnline.includes('--room-map'), 'invalid roomMap must be rejected');
  assert.ok(!injectedOnline.includes('--map-cache'), 'leading hyphen mapCache must be rejected');
  assert.equal(injectedOnline[injectedOnline.indexOf('--name') + 1], 'Alice');

  // Reject arbitrary/cleartext/userinfo URLs under pinnedOrigin
  assert.equal(toGameWsUrl('https://evil.example', { allowLoopback: false, pinnedOrigin: 'https://play.playants.org' }), '');
  assert.equal(toGameWsUrl('http://play.playants.org', { allowLoopback: false, pinnedOrigin: 'https://play.playants.org' }), '');
  assert.equal(toGameWsUrl('https://u:p@play.playants.org', { allowLoopback: false, pinnedOrigin: 'https://play.playants.org' }), '');
  assert.equal(normalizeMapServerUrl('https://evil.example', { allowLoopback: false, pinnedOrigin: 'https://play.playants.org' }), '');
  assert.equal(normalizeMapServerUrl('http://play.playants.org', { allowLoopback: false, pinnedOrigin: 'https://play.playants.org' }), '');

  // Reject invalid offline bots, teams, gameMode, non-.lvl map, and leading-hyphen replay
  const injectedOffline = buildGameArgs(
    {
      replay: '--flag.antsrep',
      map: 'C:\\Windows\\System32\\cmd.exe',
      bots: ['--evil', { seat: 5, level: 'hard' }, { seat: 1, level: 'godmode' }, { seat: 2, level: 'hard' }],
      teams: '0+0',
      gameMode: 'deathmatch --evil',
    },
    BASE_SETTINGS
  );
  assert.ok(!injectedOffline.includes('--replay'));
  assert.ok(!injectedOffline.includes('--map'));
  assert.ok(!injectedOffline.includes('--teams'));
  assert.ok(!injectedOffline.includes('--game-mode'));
  assert.deepEqual(
    injectedOffline.filter((v, i) => i > 0 && injectedOffline[i - 1] === '--bot'),
    ['2:hard']
  );

  // Redact --name-pass, --seat-key, and --token without mutating original array
  const rawArgs = [
    '--join-url', 'wss://play.playants.org/ws',
    '--room', 'room-1',
    '--seat-key', 'a1b2c3d4e5f60718293a4b5c6d7e8f90',
    '--name-pass', '1893456000.0123456789abcdef0123456789abcdef',
    '--token', 'secretToken123',
  ];
  const redacted = redactSensitiveArgs(rawArgs);
  assert.equal(redacted[redacted.indexOf('--seat-key') + 1], '[REDACTED]');
  assert.equal(redacted[redacted.indexOf('--name-pass') + 1], '[REDACTED]');
  assert.equal(redacted[redacted.indexOf('--token') + 1], '[REDACTED]');
  assert.equal(redacted[redacted.indexOf('--room') + 1], 'room-1');
  assert.equal(rawArgs[rawArgs.indexOf('--token') + 1], 'secretToken123');
});

test('buildGameArgs emits 3-way display mode flags (windowed, borderless, fullscreen) and resolution', () => {
  const winArgs = buildGameArgs(
    { map: 'TREASURE.LVL', windowed: true, fullscreen: false, windowSize: '1600x900' },
    { ...BASE_SETTINGS, displayMode: 'windowed', resolution: '1600x900' }
  );
  assert.ok(winArgs.includes('--windowed'));
  assert.ok(!winArgs.includes('--display-mode'));
  assert.equal(winArgs[winArgs.indexOf('--window-size') + 1], '1600x900');

  // Legacy app.js passes { fullscreen: true } for both borderless and exclusive fullscreen; settings.displayMode disambiguates
  const borderlessArgs = buildGameArgs(
    { map: 'TREASURE.LVL', fullscreen: true, windowed: false },
    { ...BASE_SETTINGS, displayMode: 'borderless', resolution: '1920x1080' }
  );
  assert.equal(borderlessArgs[borderlessArgs.indexOf('--display-mode') + 1], 'borderless');
  assert.ok(!borderlessArgs.includes('--window-size'));
  assert.ok(!borderlessArgs.includes('--windowed'));

  const exclusiveArgs = buildGameArgs(
    { map: 'TREASURE.LVL', fullscreen: true, windowed: false },
    { ...BASE_SETTINGS, displayMode: 'fullscreen', resolution: '2560x1440' }
  );
  assert.equal(exclusiveArgs[exclusiveArgs.indexOf('--display-mode') + 1], 'fullscreen');
  assert.equal(exclusiveArgs[exclusiveArgs.indexOf('--window-size') + 1], '2560x1440');

  const explicitOpt = buildGameArgs(
    { map: 'TREASURE.LVL', displayMode: 'borderless' },
    { ...BASE_SETTINGS, displayMode: 'windowed' }
  );
  assert.equal(explicitOpt[explicitOpt.indexOf('--display-mode') + 1], 'borderless');
});

test('web platform bridge forwards storm and snow ambience presets in play URL and ignores unknown values', async () => {
  const fs = require('node:fs');
  const path = require('node:path');
  const vm = require('node:vm');

  const bridgeSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'platform_bridge.js'), 'utf8');
  const storage = new Map();
  const openedUrls = [];
  const win = {
    location: { protocol: 'https:', origin: 'https://play.playants.org', href: 'https://play.playants.org/', search: '', pathname: '/' },
    localStorage: {
      getItem: (k) => (storage.has(k) ? storage.get(k) : null),
      setItem: (k, v) => { storage.set(k, String(v)); },
      removeItem: (k) => { storage.delete(k); },
    },
    open: (url) => { openedUrls.push(url); return {}; },
    addEventListener: () => {},
    removeEventListener: () => {},
    URLSearchParams,
    URL,
    console,
  };
  win.window = win;
  win.self = win;
  vm.runInNewContext(bridgeSrc, win);
  assert.ok(win.AntsPlatform && typeof win.AntsPlatform.launchGame === 'function');

  const resStorm = await win.AntsPlatform.launchGame({ map: 'TREASURE.LVL', lighting: 'STORM' });
  assert.equal(resStorm.ok, true);
  assert.equal(new URL(resStorm.url).searchParams.get('lighting'), 'storm');

  const resSnow = await win.AntsPlatform.launchGame({ map: 'TREASURE.LVL', lighting: 'SNOW' });
  assert.equal(resSnow.ok, true);
  assert.equal(new URL(resSnow.url).searchParams.get('lighting'), 'snow');

  const resReplay = await win.AntsPlatform.launchGame({ replayFile: 'match.antsrep', lighting: 'storm' });
  assert.equal(resReplay.ok, true);
  assert.equal(new URL(resReplay.url).searchParams.get('lighting'), 'storm');

  const resReplaySnow = await win.AntsPlatform.launchGame({ replayFile: 'match.antsrep', lighting: 'snow' });
  assert.equal(resReplaySnow.ok, true);
  assert.equal(new URL(resReplaySnow.url).searchParams.get('lighting'), 'snow');

  const resBad = await win.AntsPlatform.launchGame({ map: 'TREASURE.LVL', lighting: 'blizzard' });
  assert.equal(resBad.ok, true);
  assert.equal(new URL(resBad.url).searchParams.get('lighting'), null);
  assert.equal(openedUrls.length, 2);
  assert.equal(new URL(openedUrls[0]).searchParams.get('lighting'), 'storm');
  assert.equal(new URL(openedUrls[1]).searchParams.get('lighting'), 'snow');
});

test('web platform bridge opens spectate, replay, and admin in a single tab without double-navigating', async () => {
  const fs = require('node:fs');
  const path = require('node:path');
  const vm = require('node:vm');

  const bridgeSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'platform_bridge.js'), 'utf8');

  function makeBridgeContext(openImpl) {
    const storage = new Map();
    const win = {
      location: { protocol: 'https:', origin: 'https://play.playants.org', href: 'https://play.playants.org/', search: '', pathname: '/' },
      localStorage: {
        getItem: (k) => (storage.has(k) ? storage.get(k) : null),
        setItem: (k, v) => { storage.set(k, String(v)); },
        removeItem: (k) => { storage.delete(k); },
      },
      open: openImpl,
      addEventListener: () => {},
      removeEventListener: () => {},
      URLSearchParams,
      URL,
      console,
    };
    win.window = win;
    win.self = win;
    vm.runInNewContext(bridgeSrc, win);
    return win;
  }

  // Case 1: open() succeeds and returns a WindowProxy — must not pass 'noopener' (which returns null per HTML spec),
  // must null out opener on the returned window, and must NOT navigate location.href.
  const openCalls = [];
  const openedWindows = [];
  const winAllowed = makeBridgeContext((url, target, features) => {
    const child = { opener: 'parent-ref' };
    openCalls.push({ url, target, features });
    openedWindows.push(child);
    return child;
  });

  const liveRes = await winAllowed.AntsPlatform.launchGame({ liveId: 'match-42' });
  assert.equal(liveRes.ok, true);
  assert.equal(winAllowed.location.href, 'https://play.playants.org/');
  assert.equal(openCalls.length, 1);
  assert.equal(openCalls[0].target, '_blank');
  assert.equal(openCalls[0].features, undefined);
  assert.equal(openedWindows[0].opener, null);
  assert.equal(new URL(openCalls[0].url).searchParams.get('live'), 'match-42');

  const replayRes = await winAllowed.AntsPlatform.launchGame({ replayFile: 'game-99.antsrep' });
  assert.equal(replayRes.ok, true);
  assert.equal(winAllowed.location.href, 'https://play.playants.org/');
  assert.equal(openCalls.length, 2);
  assert.equal(openCalls[1].target, '_blank');
  assert.equal(openCalls[1].features, undefined);
  assert.equal(openedWindows[1].opener, null);
  assert.equal(new URL(openCalls[1].url).searchParams.get('replay'), 'game-99.antsrep');

  const adminRes = await winAllowed.AntsPlatform.openAdminPage();
  assert.equal(adminRes.ok, true);
  assert.equal(winAllowed.location.href, 'https://play.playants.org/');
  assert.equal(openCalls.length, 3);
  assert.equal(openCalls[2].url, 'https://play.playants.org/admin');
  assert.equal(openCalls[2].target, '_blank');
  assert.equal(openCalls[2].features, undefined);
  assert.equal(openedWindows[2].opener, null);

  // Case 2: open() returns null (popup blocked) — must fall back to location.href = url.
  const winBlocked = makeBridgeContext(() => null);

  const liveBlocked = await winBlocked.AntsPlatform.launchGame({ liveId: 'match-77' });
  assert.equal(liveBlocked.ok, true);
  assert.equal(winBlocked.location.href, liveBlocked.url);
  assert.equal(new URL(winBlocked.location.href).searchParams.get('live'), 'match-77');

  const replayBlocked = await winBlocked.AntsPlatform.launchGame({ replayFile: 'game-88.antsrep' });
  assert.equal(replayBlocked.ok, true);
  assert.equal(winBlocked.location.href, replayBlocked.url);
  assert.equal(new URL(winBlocked.location.href).searchParams.get('replay'), 'game-88.antsrep');

  const adminBlocked = await winBlocked.AntsPlatform.openAdminPage();
  assert.equal(adminBlocked.ok, true);
  assert.equal(winBlocked.location.href, 'https://play.playants.org/admin');
});

test('buildGameArgs emits --fps-limit for valid caps and ignores invalid values', () => {
  for (const val of ['unlimited', '30', '60', '120', '144']) {
    const args = buildGameArgs({ map: 'TREASURE.LVL', fpsLimit: val }, BASE_SETTINGS);
    assert.equal(args[args.indexOf('--fps-limit') + 1], val);
  }
  const fromSettings = buildGameArgs({ map: 'TREASURE.LVL' }, { ...BASE_SETTINGS, fpsLimit: '60' });
  assert.equal(fromSettings[fromSettings.indexOf('--fps-limit') + 1], '60');

  const invalid = buildGameArgs({ map: 'TREASURE.LVL', fpsLimit: '999' }, BASE_SETTINGS);
  assert.ok(!invalid.includes('--fps-limit'));
});

test('Issue #111: unified lobby launch emits --launch-sync on Electron, launchsync=1 on Web, and --launch-sync in player_boot.js', async () => {
  const fs = require('fs');
  const path = require('path');
  const vm = require('vm');

  // 1. Electron launch_args.js emits --launch-sync ONLY for online launches with launchSync: true
  const onlineSynced = buildGameArgs(
    {
      joinUrl: 'https://play.playants.org',
      room: 'room-1',
      seat: 0,
      seatKey: 'a1b2c3d4e5f60718293a4b5c6d7e8f90',
      launchSync: true,
    },
    BASE_SETTINGS
  );
  assert.ok(onlineSynced.includes('--launch-sync'));

  const onlinePlain = buildGameArgs(
    {
      joinUrl: 'https://play.playants.org',
      room: 'room-1',
      seat: 0,
    },
    BASE_SETTINGS
  );
  assert.ok(!onlinePlain.includes('--launch-sync'));

  const localIgnore = buildGameArgs(
    {
      map: 'TREASURE.LVL',
      launchSync: true,
    },
    BASE_SETTINGS
  );
  assert.ok(!localIgnore.includes('--launch-sync'));

  // 2. Web platform_bridge.js forwards launchsync=1 in /play URL
  const bridgeSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'platform_bridge.js'), 'utf8');
  const storage = new Map();
  const win = {
    location: { protocol: 'https:', origin: 'https://play.playants.org', href: 'https://play.playants.org/', search: '', pathname: '/' },
    localStorage: {
      getItem: (k) => (storage.has(k) ? storage.get(k) : null),
      setItem: (k, v) => { storage.set(k, String(v)); },
      removeItem: (k) => { storage.delete(k); },
    },
    sessionStorage: {
      getItem: () => null,
      setItem: () => {},
      removeItem: () => {},
    },
    addEventListener: () => {},
    removeEventListener: () => {},
    URLSearchParams,
    URL,
    console,
  };
  win.window = win;
  win.self = win;
  vm.runInNewContext(bridgeSrc, win);

  const webRes = await win.AntsPlatform.launchGame({
    joinUrl: 'https://play.playants.org',
    room: 'room-1',
    seat: 1,
    seatKey: '11223344556677889900aabbccddeeff',
    launchSync: true,
    name: 'BobWeb',
  });
  assert.equal(webRes.ok, true);
  const playUrl = new URL(webRes.url);
  assert.equal(playUrl.searchParams.get('launchsync'), '1');

  // 3. web/player_boot.js joinArguments converts ?launchsync=1 into --launch-sync and ignores invalid values
  const bootSrc = fs.readFileSync(path.join(__dirname, '..', '..', 'web', 'player_boot.js'), 'utf8');
  const begin = bootSrc.indexOf('// ANTS_PAGE_BEGIN');
  const end = bootSrc.indexOf('// ANTS_PAGE_END');
  assert.ok(begin >= 0 && end > begin);
  const shapesSrc = fs.readFileSync(path.join(__dirname, '..', '..', 'web', 'shapes.js'), 'utf8');
  const nameLettersSrc = fs.readFileSync(path.join(__dirname, '..', '..', 'web', 'front', 'name_letters.js'), 'utf8');
  const bootCtx = {
    URLSearchParams,
    window: { location: { search: '', protocol: 'https:', host: 'play.playants.org', pathname: '/play', hash: '' } },
    document: { getElementById: () => null, body: { style: { setProperty: () => {} } } },
  };
  vm.runInNewContext(shapesSrc + '\n' + nameLettersSrc + '\n' + bootSrc.slice(begin, end), bootCtx);
  const parsedSynced = bootCtx.ANTS_PAGE.joinArguments('?join=/ws&room=room-1&seat=1&launchsync=1', true, 'play.playants.org');
  assert.ok(parsedSynced.args.includes('--launch-sync'));
  const parsedUnsynced = bootCtx.ANTS_PAGE.joinArguments('?join=/ws&room=room-1&seat=1&launchsync=0', true, 'play.playants.org');
  assert.ok(!parsedUnsynced.args.includes('--launch-sync'));

  // 4. Unified lobby app.js passes launchSync: true when starting a match
  const appSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'app.js'), 'utf8');
  assert.ok(appSrc.includes('launchSync: true'), 'app.js must pass launchSync: true when launching from starting lobby');
});

test('buildGameArgs emits --fog for offline solo/bot launches and omits it for online/tutorial', () => {
  const soloFog = buildGameArgs({ map: 'TREASURE.LVL', player: 0, fog: true }, BASE_SETTINGS);
  assert.ok(soloFog.includes('--fog'));

  const soloFogOff = buildGameArgs({ map: 'TREASURE.LVL', player: 0, fog: false }, BASE_SETTINGS);
  assert.ok(!soloFogOff.includes('--fog'));

  const soloWithBots = buildGameArgs(
    { map: 'TREASURE.LVL', player: 0, fog: true, bots: [{ seat: 1, level: 'hard' }] },
    BASE_SETTINGS
  );
  assert.ok(soloWithBots.includes('--fog'));

  const onlineFog = buildGameArgs(
    { joinUrl: 'https://play.playants.org', room: 'abc-123', fog: true },
    BASE_SETTINGS
  );
  assert.ok(!onlineFog.includes('--fog'));

  const tutorialFog = buildGameArgs({ tutorial: true, fog: true }, BASE_SETTINGS);
  assert.ok(!tutorialFog.includes('--fog'));
  assert.ok(!tutorialFog.includes('--fog-mode'));
});
