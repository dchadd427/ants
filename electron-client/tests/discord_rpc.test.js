'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { EventEmitter } = require('node:events');
const fs = require('node:fs');
const path = require('node:path');

const CLIENT_DIR = path.resolve(__dirname, '..');
const rpc = require('../src/discord_rpc');
const guards = require('../src/security_guards');

function decodeFrames(buffers) {
  const out = [];
  const parser = rpc.createFrameParser(
    (frame) => out.push(frame),
    (err) => { throw err; }
  );
  for (const chunk of buffers) {
    parser(chunk);
  }
  return out;
}

class MockIpcSocket extends EventEmitter {
  constructor(ipcPath) {
    super();
    this.ipcPath = ipcPath;
    this.written = [];
    this.destroyed = false;
    this.writable = true;
  }

  write(chunk) {
    if (this.destroyed) throw new Error('write after destroy');
    this.written.push(Buffer.from(chunk));
    return true;
  }

  destroy() {
    if (this.destroyed) return;
    this.destroyed = true;
    this.writable = false;
    this.emit('close');
  }

  sentFrames() {
    return decodeFrames(this.written);
  }

  receiveFrame(opcode, payload) {
    this.emit('data', rpc.encodeFrame(opcode, payload));
  }
}

test('discord_rpc: encodeFrame and createFrameParser handle fragmented, batched, oversized, and malformed frames', () => {
  const f1 = rpc.encodeFrame(rpc.OP_HANDSHAKE, { v: 1, client_id: '123456789012345678' });
  const f2 = rpc.encodeFrame(rpc.OP_FRAME, { cmd: 'SET_ACTIVITY', args: { pid: 42 } });
  const combined = Buffer.concat([f1, f2]);

  const seen = [];
  const errors = [];
  const parser = rpc.createFrameParser(
    (frame) => seen.push(frame),
    (err) => errors.push(err)
  );

  // Feed 3 bytes at a time to exercise header + body reassembly across chunks.
  for (let i = 0; i < combined.length; i += 3) {
    parser(combined.subarray(i, Math.min(i + 3, combined.length)));
  }
  assert.equal(errors.length, 0);
  assert.equal(seen.length, 2);
  assert.equal(seen[0].opcode, rpc.OP_HANDSHAKE);
  assert.deepEqual(seen[0].data, { v: 1, client_id: '123456789012345678' });
  assert.equal(seen[1].opcode, rpc.OP_FRAME);
  assert.deepEqual(seen[1].data, { cmd: 'SET_ACTIVITY', args: { pid: 42 } });

  // Oversized frame header (> MAX_FRAME_BYTES) must trigger onError without buffering.
  const oversizeErrors = [];
  const oversizeParser = rpc.createFrameParser(() => {}, (err) => oversizeErrors.push(err));
  const badHeader = Buffer.alloc(8);
  badHeader.writeUInt32LE(rpc.OP_FRAME, 0);
  badHeader.writeUInt32LE(rpc.MAX_FRAME_BYTES + 1, 4);
  oversizeParser(badHeader);
  assert.equal(oversizeErrors.length, 1);

  // Invalid JSON payload triggers onError cleanly.
  const jsonErrors = [];
  const jsonParser = rpc.createFrameParser(() => {}, (err) => jsonErrors.push(err));
  jsonParser(rpc.encodeFrame(rpc.OP_FRAME, Buffer.from('{bad-json', 'utf8')));
  assert.equal(jsonErrors.length, 1);
});

test('discord_rpc: getIpcCandidatePaths discovers Windows named pipes and POSIX runtime/tmp/sandbox sockets', () => {
  const winPaths = rpc.getIpcCandidatePaths('win32', {});
  assert.equal(winPaths.length, 10);
  assert.equal(winPaths[0], '\\\\.\\pipe\\discord-ipc-0');
  assert.equal(winPaths[9], '\\\\.\\pipe\\discord-ipc-9');

  const macPaths = rpc.getIpcCandidatePaths('darwin', { TMPDIR: '/var/folders/ab/T/' });
  assert.equal(macPaths[0], '/var/folders/ab/T/discord-ipc-0');
  assert.equal(macPaths[9], '/var/folders/ab/T/discord-ipc-9');
  assert.equal(macPaths[10], '/tmp/discord-ipc-0');

  const linuxPaths = rpc.getIpcCandidatePaths('linux', { XDG_RUNTIME_DIR: '/run/user/1000/', TMPDIR: '/tmp/' });
  assert.equal(linuxPaths[0], '/run/user/1000/discord-ipc-0');
  assert.ok(linuxPaths.includes('/run/user/1000/app/com.discordapp.Discord/discord-ipc-0'));
  assert.ok(linuxPaths.includes('/run/user/1000/snap.discord/discord-ipc-0'));
  assert.ok(linuxPaths.includes('/tmp/discord-ipc-9'));
  // Deduplicates /tmp vs /tmp/
  assert.equal(linuxPaths.filter((p) => p === '/tmp/discord-ipc-0').length, 1);
});

test('discord_rpc: Lobby vs Match vs Spectate activity payloads enforce Discord mutual-exclusion and privacy rules', () => {
  const serverUrl = 'https://beta.playants.org';

  // Online private lobby: party + secrets.join, NO buttons, NEVER leaks raw private room code in party.id / details / state.
  const privateRoom = 'p7-secretcode12';
  const lobbyActivity = rpc.buildDiscordActivity(
    {
      mode: 'lobby',
      map: 'TREASURE.LVL',
      roomCode: privateRoom,
      slotNumber: 7,
      visibility: 'invite',
      playerCount: 2,
      maxPlayers: 4,
      online: true,
    },
    { serverUrl, startedAt: 1700000000000 }
  );
  assert.equal(lobbyActivity.details, 'Lobby #7 — Treasure');
  assert.equal(lobbyActivity.state, 'In Private Lobby');
  assert.equal(lobbyActivity.timestamps.start, 1700000000);
  assert.deepEqual(lobbyActivity.party.size, [2, 4]);
  assert.equal(lobbyActivity.party.id, rpc.buildPartyId(privateRoom));
  assert.ok(!lobbyActivity.party.id.includes(privateRoom), 'party.id must hash private room code');
  assert.ok(!lobbyActivity.details.includes(privateRoom), 'details must never expose private room code');
  assert.ok(!lobbyActivity.state.includes(privateRoom), 'state must never expose private room code');
  assert.equal(lobbyActivity.secrets.join, `ants3d:join:${privateRoom}`);
  assert.equal(lobbyActivity.instance, true);
  assert.equal(lobbyActivity.buttons, undefined, 'Discord forbids combining secrets and buttons');

  // Offline lobby: no secrets or party, falls back to Play on Web button.
  const offlineLobby = rpc.buildDiscordActivity(
    { mode: 'lobby', map: 'GAUNTLET.LVL', roomCode: 'room-1', online: false },
    { serverUrl, startedAt: 1700000000000 }
  );
  assert.equal(offlineLobby.secrets, undefined);
  assert.equal(offlineLobby.party, undefined);
  assert.deepEqual(offlineLobby.buttons, [{ label: 'Play on Web', url: 'https://beta.playants.org/' }]);

  // Active online match with liveId: Watch Live + Play on Web buttons, NO secrets.
  const matchActivity = rpc.buildDiscordActivity(
    {
      mode: 'match',
      map: 'ISLANDS.LVL',
      gameMode: '187',
      liveId: 'ants-Islands-20261208-210000Z',
      online: true,
    },
    { serverUrl, startedAt: 1700000100000 }
  );
  assert.equal(matchActivity.details, 'Playing Islands');
  assert.equal(matchActivity.state, 'In Match — Mode 187');
  assert.equal(matchActivity.secrets, undefined);
  assert.deepEqual(matchActivity.buttons, [
    { label: 'Watch Live', url: 'https://beta.playants.org/play?live=ants-Islands-20261208-210000Z' },
    { label: 'Play on Web', url: 'https://beta.playants.org/' },
  ]);

  // Spectating live match: Watch Live + Play on Web buttons.
  const specActivity = rpc.buildDiscordActivity(
    { mode: 'spectate', map: 'MEDIUM.LVL', liveId: 'ants-Medium-20261208-210500Z' },
    { serverUrl, startedAt: 1700000200000 }
  );
  assert.equal(specActivity.details, 'Spectating Medium');
  assert.equal(specActivity.state, 'Watching Live');
  assert.equal(specActivity.secrets, undefined);
  assert.equal(specActivity.buttons.length, 2);
  assert.equal(specActivity.buttons[0].label, 'Watch Live');

  // Loopback / HTTP dev server URL must never emit invalid button URLs to Discord.
  const localMatch = rpc.buildDiscordActivity(
    { mode: 'match', map: 'TINY.LVL', liveId: 'ants-Tiny-20261208-210500Z' },
    { serverUrl: 'http://127.0.0.1:8080', startedAt: 1700000200000 }
  );
  assert.equal(localMatch.buttons, undefined);
});

test('discord_rpc: single persistent IPC connection handles pipe probing, PING/PONG, PID switching, and ACTIVITY_JOIN -> dispatch', async () => {
  const attemptedPaths = [];
  const sockets = [];
  const joinedRooms = [];
  let now = 1700001000000;

  const client = rpc.createDiscordRpcClient({
    clientId: '123456789012345678',
    pid: 1111,
    serverUrl: 'https://beta.playants.org',
    platform: 'darwin',
    env: { TMPDIR: '/tmp' },
    minReconnectMs: 25,
    maxReconnectMs: 100,
    handshakeTimeoutMs: 200,
    nowFn: () => now,
    onActivityJoin: (roomCode) => joinedRooms.push(roomCode),
    connectFn: (ipcPath) => {
      attemptedPaths.push(ipcPath);
      const sock = new MockIpcSocket(ipcPath);
      sockets.push(sock);

      // Pipe 0 refuses immediately (ENOENT), pipe 1 closes during handshake, pipe 2 succeeds!
      if (ipcPath.endsWith('discord-ipc-0')) {
        queueMicrotask(() => sock.emit('error', Object.assign(new Error('ENOENT'), { code: 'ENOENT' })));
      } else if (ipcPath.endsWith('discord-ipc-1')) {
        queueMicrotask(() => {
          sock.emit('connect');
          sock.receiveFrame(rpc.OP_CLOSE, { code: 4000, message: 'stale' });
        });
      } else if (ipcPath.endsWith('discord-ipc-2')) {
        queueMicrotask(() => {
          sock.emit('connect');
          sock.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'READY', data: { v: 1 } });
        });
      }
      return sock;
    },
  });

  client.setPresence({
    mode: 'lobby',
    map: 'TREASURE.LVL',
    roomCode: 'room-4',
    slotNumber: 4,
    visibility: 'public',
    playerCount: 1,
    maxPlayers: 4,
    online: true,
  });
  client.start();

  await new Promise((r) => setTimeout(r, 30));

  assert.equal(client.isReady(), true);
  assert.deepEqual(attemptedPaths, [
    '/tmp/discord-ipc-0',
    '/tmp/discord-ipc-1',
    '/tmp/discord-ipc-2',
  ]);

  const activeSock = sockets[2];
  let frames = activeSock.sentFrames();
  assert.equal(frames.length, 3);
  assert.equal(frames[0].opcode, rpc.OP_HANDSHAKE);
  assert.deepEqual(frames[0].data, { v: 1, client_id: '123456789012345678' });
  assert.equal(frames[1].data.cmd, 'SUBSCRIBE');
  assert.equal(frames[1].data.evt, 'ACTIVITY_JOIN');
  assert.equal(frames[2].data.cmd, 'SET_ACTIVITY');
  assert.equal(frames[2].data.args.pid, 1111);
  assert.equal(frames[2].data.args.activity.secrets.join, 'ants3d:join:room-4');
  assert.deepEqual(frames[2].data.args.activity.party.size, [1, 4]);
  const lobbyStartTs = frames[2].data.args.activity.timestamps.start;

  // Seat update in same lobby keeps timestamps.start steady and sends updated party size.
  now += 15000;
  client.setPresence({
    mode: 'lobby',
    map: 'TREASURE.LVL',
    roomCode: 'room-4',
    slotNumber: 4,
    visibility: 'public',
    playerCount: 3,
    maxPlayers: 4,
    online: true,
  });
  frames = activeSock.sentFrames();
  assert.equal(frames.length, 4);
  assert.deepEqual(frames[3].data.args.activity.party.size, [3, 4]);
  assert.equal(frames[3].data.args.activity.timestamps.start, lobbyStartTs);

  // Native game launches -> switch PID to activeGameChild.pid (2222) on the SAME persistent socket!
  now += 5000;
  client.setPid(2222, {
    mode: 'match',
    map: 'TREASURE.LVL',
    roomCode: 'room-4',
    liveId: 'ants-Treasure-20261208-211000Z',
    gameMode: 'highest-score',
    online: true,
  });
  assert.equal(sockets.length, 3, 'PID switch must reuse the single persistent IPC socket');
  frames = activeSock.sentFrames();
  assert.equal(frames.length, 5);
  assert.equal(frames[4].data.cmd, 'SET_ACTIVITY');
  assert.equal(frames[4].data.args.pid, 2222);
  assert.equal(frames[4].data.args.activity.secrets, undefined);
  assert.equal(frames[4].data.args.activity.buttons[0].label, 'Watch Live');

  // Native game exits -> switch PID back to process.pid (1111) and restore lobby presence.
  now += 60000;
  client.setPid(1111, {
    mode: 'lobby',
    map: 'TREASURE.LVL',
    roomCode: 'room-4',
    slotNumber: 4,
    visibility: 'public',
    playerCount: 2,
    maxPlayers: 4,
    online: true,
  });
  frames = activeSock.sentFrames();
  assert.equal(frames.length, 6);
  assert.equal(frames[5].data.args.pid, 1111);
  assert.equal(frames[5].data.args.activity.secrets.join, 'ants3d:join:room-4');

  // OP_PING receives OP_PONG echo.
  activeSock.receiveFrame(rpc.OP_PING, { hello: 'ping' });
  frames = activeSock.sentFrames();
  assert.equal(frames[6].opcode, rpc.OP_PONG);
  assert.deepEqual(frames[6].data, { hello: 'ping' });

  // ACTIVITY_JOIN triggers onActivityJoin only for strictly validated room codes.
  activeSock.receiveFrame(rpc.OP_FRAME, {
    cmd: 'DISPATCH',
    evt: 'ACTIVITY_JOIN',
    data: { secret: 'ants3d:join:room-4' },
  });
  activeSock.receiveFrame(rpc.OP_FRAME, {
    cmd: 'DISPATCH',
    evt: 'ACTIVITY_JOIN',
    data: { secret: 'ants3d:join:--server=evil.example' },
  });
  activeSock.receiveFrame(rpc.OP_FRAME, {
    cmd: 'DISPATCH',
    evt: 'ACTIVITY_JOIN',
    data: { secret: 'ants3d:join:room-1;rm -rf /' },
  });
  activeSock.receiveFrame(rpc.OP_FRAME, {
    cmd: 'DISPATCH',
    evt: 'ACTIVITY_JOIN',
    data: { secret: 'ants3d:join:p9-abcd1234ef56' },
  });
  assert.deepEqual(joinedRooms, ['room-4', 'p9-abcd1234ef56']);

  // Clean shutdown sends OP_CLOSE and destroys socket.
  client.destroy();
  assert.equal(activeSock.destroyed, true);
  assert.equal(client.isReady(), false);
  const finalFrames = activeSock.sentFrames();
  assert.equal(finalFrames[finalFrames.length - 1].opcode, rpc.OP_CLOSE);
});

test('discord_rpc: gracefully survives Discord not running and reconnects with backoff once Discord starts', async () => {
  let discordRunning = false;
  let connectAttempts = 0;

  const client = rpc.createDiscordRpcClient({
    clientId: '987654321098765432',
    pid: 3333,
    serverUrl: 'https://beta.playants.org',
    platform: 'win32',
    minReconnectMs: 25,
    maxReconnectMs: 80,
    handshakeTimeoutMs: 100,
    connectFn: (ipcPath) => {
      connectAttempts += 1;
      const sock = new MockIpcSocket(ipcPath);
      if (!discordRunning || !ipcPath.endsWith('discord-ipc-0')) {
        queueMicrotask(() => sock.emit('error', Object.assign(new Error('ENOENT'), { code: 'ENOENT' })));
      } else {
        queueMicrotask(() => {
          sock.emit('connect');
          sock.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'READY', data: { v: 1 } });
        });
      }
      return sock;
    },
  });

  client.start();
  await new Promise((r) => setTimeout(r, 20));
  assert.equal(client.isReady(), false);
  assert.ok(connectAttempts >= 10, 'must probe all 10 candidate pipes before backing off');

  // Discord starts later -> backoff timer reconnects automatically.
  discordRunning = true;
  await new Promise((r) => setTimeout(r, 80));
  assert.equal(client.isReady(), true);

  client.destroy();
  assert.equal(client.isReady(), false);
});

test('discord_rpc: late setClientId (async /hub/me discovery) connects and flushes stored presence', async () => {
  const sockets = [];
  const client = rpc.createDiscordRpcClient({
    clientId: '',
    pid: 4444,
    serverUrl: 'https://beta.playants.org',
    platform: 'darwin',
    env: { TMPDIR: '/tmp' },
    minReconnectMs: 25,
    maxReconnectMs: 100,
    connectFn: (ipcPath) => {
      const sock = new MockIpcSocket(ipcPath);
      sockets.push(sock);
      queueMicrotask(() => {
        sock.emit('connect');
        sock.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'READY', data: { v: 1 } });
      });
      return sock;
    },
  });

  // Before clientId is known, start() and setPresence() do not open any socket.
  assert.equal(client.start(), false);
  client.setPresence({ mode: 'hub', view: 'mapmaker' });
  assert.equal(sockets.length, 0);

  // Invalid clientIds are ignored cleanly.
  assert.equal(client.setClientId('not-a-snowflake'), false);
  assert.equal(client.setClientId('123'), false);
  assert.equal(sockets.length, 0);

  // Valid clientId arrives from /hub/me -> connects immediately and flushes stored Map Maker presence.
  assert.equal(client.setClientId('555555555555555555'), true);
  await new Promise((r) => setTimeout(r, 25));
  assert.equal(client.isReady(), true);
  assert.equal(sockets.length, 1);
  const frames = sockets[0].sentFrames();
  assert.equal(frames[0].opcode, rpc.OP_HANDSHAKE);
  assert.equal(frames[0].data.client_id, '555555555555555555');
  assert.equal(frames[2].data.cmd, 'SET_ACTIVITY');
  assert.equal(frames[2].data.args.pid, 4444);
  assert.equal(frames[2].data.args.activity.details, 'Map Maker');
  assert.equal(frames[2].data.args.activity.state, 'Designing a Map');
  client.destroy();
});

test('discord_rpc: replay, tutorial, solo match, and hub views build valid activity payloads', () => {
  const serverUrl = 'https://beta.playants.org';
  const replay = rpc.buildDiscordActivity({ mode: 'replay', map: 'TREASURE.LVL' }, { serverUrl, startedAt: 1700000000000 });
  assert.equal(replay.details, 'Watching Replay — Treasure');
  assert.equal(replay.state, 'Reviewing Match');
  assert.equal(replay.secrets, undefined);
  assert.equal(replay.buttons.length, 1);

  const tutorial = rpc.buildDiscordActivity({ mode: 'tutorial' }, { serverUrl, startedAt: 1700000000000 });
  assert.equal(tutorial.details, 'Interactive Tutorial');
  assert.equal(tutorial.state, 'Learning the Colony');

  const solo = rpc.buildDiscordActivity({ mode: 'match', map: 'SMALL.LVL', alone: true }, { serverUrl, startedAt: 1700000000000 });
  assert.equal(solo.details, 'Playing Small');
  assert.equal(solo.state, 'Solo Practice');
  assert.deepEqual(solo.buttons, [{ label: 'Play on Web', url: 'https://beta.playants.org/' }]);

  const history = rpc.buildDiscordActivity({ mode: 'hub', view: 'history' }, { serverUrl, startedAt: 1700000000000 });
  assert.equal(history.details, 'Match History');
  assert.equal(history.state, 'Reviewing Matches');
});

test('security_guards + discord_rpc: ants3d:// deep-link parser and join secret parser block command injection and URL spoofing', () => {
  // Valid deep links
  assert.deepEqual(guards.parseDeepLinkUrlSafe('ants3d://join/room-5'), { action: 'join', room: 'room-5' });
  assert.deepEqual(guards.parseDeepLinkUrlSafe('ants3d://join?room=p2-abc123def456'), { action: 'join', room: 'p2-abc123def456' });
  assert.deepEqual(guards.parseDeepLinkUrlSafe('ants3d://open'), { action: 'open', room: '' });
  assert.deepEqual(guards.parseDeepLinkUrlSafe('ants3d://open?room=room-9'), { action: 'join', room: 'room-9' });
  assert.deepEqual(guards.parseDeepLinkUrlSafe('ants3d://?room=room-12'), { action: 'join', room: 'room-12' });

  // Spoofed / malicious deep links MUST be rejected (return null)
  for (const bad of [
    'ants3d://join/--server',
    'ants3d://join/-flag',
    'ants3d://join/room-1/extra',
    'ants3d://join/room%20space',
    'ants3d://evil.example/room-1',
    'ants3d://evil.example?room=room-1',
    'ants3d://user:pass@join/room-1',
    'ants3d://join/room-1\\evil',
    'ants3d://join/room-1\r\n--server=evil',
    'ants3d://open?room=--name-pass=abc',
    'ants3d://join/',
    'https://beta.playants.org/?room=room-1',
    'javascript:alert(1)',
    `ants3d://join/${'a'.repeat(600)}`,
    '',
    null,
  ]) {
    assert.equal(guards.parseDeepLinkUrlSafe(bad), null, `must reject deep link: ${String(bad)}`);
  }

  // Join secret parsing
  assert.equal(rpc.parseJoinSecret('ants3d:join:room-3'), 'room-3');
  assert.equal(rpc.parseJoinSecret('room:p4-a1b2c3d4e5f6'), 'p4-a1b2c3d4e5f6');
  assert.equal(rpc.parseJoinSecret('ants3d://join/room-8'), 'room-8');
  assert.equal(rpc.parseJoinSecret('room-11'), 'room-11');
  for (const badSecret of [
    '--server',
    'ants3d:join:--token',
    'ants3d:join:../secret',
    'ants3d:join:room 1',
    'ants3d:join:room-1\n--evil',
    'ants3d:join:room-1\\bad',
    'https://evil.example/join/room-1',
    '',
    null,
  ]) {
    assert.equal(rpc.parseJoinSecret(badSecret), '', `must reject join secret: ${String(badSecret)}`);
  }
});

test('electron wiring: main.js, preload.js, platform_bridge.js, and package.json wire Discord RPC and ants3d:// securely', () => {
  const mainJs = fs.readFileSync(path.join(CLIENT_DIR, 'main.js'), 'utf8');
  const preloadJs = fs.readFileSync(path.join(CLIENT_DIR, 'preload.js'), 'utf8');
  const bridgeJs = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'platform_bridge.js'), 'utf8');
  const pkg = JSON.parse(fs.readFileSync(path.join(CLIENT_DIR, 'package.json'), 'utf8'));

  assert.ok(mainJs.includes("require('./src/discord_rpc')"), 'main.js must load src/discord_rpc');
  assert.ok(mainJs.includes('parseDeepLinkUrlSafe'), 'main.js must use parseDeepLinkUrlSafe');
  assert.ok(mainJs.includes('discordRpc.setPid(child.pid'), 'main.js must switch Discord RPC PID to activeGameChild.pid on launch');
  assert.ok(mainJs.includes('discordRpc.setPid(process.pid'), 'main.js must restore Discord RPC PID to process.pid on exit/error');
  assert.ok(mainJs.includes('dispatchDeepLinkRoom(roomCode)'), 'ACTIVITY_JOIN must dispatch via dispatchDeepLinkRoom');
  assert.ok(mainJs.includes("ipcMain.handle('discord:setPresence'"), 'main.js must register authorized discord:setPresence IPC');
  assert.ok(mainJs.includes('destroyDiscordRpc()'), 'main.js must shut down Discord RPC cleanly on quit');
  assert.ok(preloadJs.includes("ipcRenderer.invoke('discord:setPresence'"), 'preload.js must expose setDiscordPresence');
  assert.ok(bridgeJs.includes('setDiscordPresence'), 'platform_bridge.js must expose setDiscordPresence');
  assert.ok(
    Array.isArray(pkg.build && pkg.build.protocols) &&
      pkg.build.protocols.some((p) => Array.isArray(p.schemes) && p.schemes.includes('ants3d')),
    'package.json must register ants3d:// protocol'
  );
  // Zero external RPC packages added
  assert.equal(pkg.dependencies && pkg.dependencies['discord-rpc'], undefined);
  assert.equal(pkg.devDependencies && pkg.devDependencies['discord-rpc'], undefined);
});
