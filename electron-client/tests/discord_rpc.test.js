'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { EventEmitter } = require('node:events');
const fs = require('node:fs');
const Module = require('node:module');
const os = require('node:os');
const path = require('node:path');
const { pathToFileURL } = require('node:url');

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

  // Online public lobby with open seats: Join Lobby + Play on Web buttons, party size, NO secrets/instance.
  const publicLobby = rpc.buildDiscordActivity(
    {
      mode: 'lobby',
      map: 'TREASURE.LVL',
      roomCode: 'room-4',
      slotNumber: 4,
      visibility: 'public',
      playerCount: 2,
      maxPlayers: 4,
      online: true,
    },
    { serverUrl: 'https://play.playants.org', startedAt: 1700000000000 }
  );
  assert.equal(publicLobby.details, 'Lobby #4 — Treasure');
  assert.equal(publicLobby.state, 'In Public Lobby');
  assert.deepEqual(publicLobby.party.size, [2, 4]);
  assert.equal(publicLobby.party.id, rpc.buildPartyId('room-4'));
  assert.equal(publicLobby.secrets, undefined, 'Discord forbids combining buttons and secrets');
  assert.equal(publicLobby.instance, undefined);
  assert.deepEqual(publicLobby.buttons, [
    { label: 'Join Lobby', url: 'https://play.playants.org/?room=room-4' },
    { label: 'Play on Web', url: 'https://play.playants.org/' },
  ]);

  // Online public lobby when full (no open seats): Play on Web only, NO Join Lobby button and NO secrets.
  const fullPublicLobby = rpc.buildDiscordActivity(
    {
      mode: 'lobby',
      map: 'TREASURE.LVL',
      roomCode: 'room-4',
      slotNumber: 4,
      visibility: 'public',
      playerCount: 4,
      maxPlayers: 4,
      online: true,
    },
    { serverUrl: 'https://play.playants.org', startedAt: 1700000000000 }
  );
  assert.equal(fullPublicLobby.state, 'In Public Lobby');
  assert.deepEqual(fullPublicLobby.party.size, [4, 4]);
  assert.equal(fullPublicLobby.secrets, undefined);
  assert.deepEqual(fullPublicLobby.buttons, [
    { label: 'Play on Web', url: 'https://play.playants.org/' },
  ]);

  // Public lobby on loopback/HTTP dev server: never emits invalid button URLs.
  const localPublicLobby = rpc.buildDiscordActivity(
    {
      mode: 'lobby',
      map: 'TREASURE.LVL',
      roomCode: 'room-4',
      slotNumber: 4,
      visibility: 'public',
      playerCount: 1,
      maxPlayers: 4,
      online: true,
    },
    { serverUrl: 'http://127.0.0.1:8080', startedAt: 1700000000000 }
  );
  assert.equal(localPublicLobby.buttons, undefined);
  assert.equal(localPublicLobby.secrets, undefined);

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

  // Solo, offline, or private/invite matches must never expose a Watch Live button even if liveId is present.
  for (const nonPublic of [
    { mode: 'match', map: 'SMALL.LVL', alone: true, online: true, liveId: 'ants-Small-20261208-210500Z' },
    { mode: 'match', map: 'SMALL.LVL', alone: false, online: false, liveId: 'ants-Small-20261208-210500Z' },
    { mode: 'match', map: 'SMALL.LVL', alone: false, online: true, visibility: 'invite', liveId: 'ants-Small-20261208-210500Z' },
  ]) {
    const act = rpc.buildDiscordActivity(nonPublic, { serverUrl, startedAt: 1700000200000 });
    assert.deepEqual(act.buttons, [{ label: 'Play on Web', url: 'https://beta.playants.org/' }]);
  }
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
  assert.equal(frames[2].data.args.activity.secrets, undefined);
  assert.deepEqual(frames[2].data.args.activity.buttons, [
    { label: 'Join Lobby', url: 'https://beta.playants.org/?room=room-4' },
    { label: 'Play on Web', url: 'https://beta.playants.org/' },
  ]);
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
  assert.equal(frames[5].data.args.activity.secrets, undefined);
  assert.deepEqual(frames[5].data.args.activity.buttons, [
    { label: 'Join Lobby', url: 'https://beta.playants.org/?room=room-4' },
    { label: 'Play on Web', url: 'https://beta.playants.org/' },
  ]);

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

test('discord_rpc: a socket that is let go never throws a late error into the main process', () => {
  const sockets = [];
  const client = rpc.createDiscordRpcClient({
    clientId: '123456789012345678',
    platform: 'darwin',
    env: { TMPDIR: '/tmp' },
    minReconnectMs: 25,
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
  client.start();
  return new Promise((resolve) => setTimeout(resolve, 20)).then(() => {
    assert.equal(client.isReady(), true);
    client.destroy();
    assert.doesNotThrow(() => sockets[0].emit('error', new Error('late pipe error')));
  });
});

test('presence controller: the connection speaks for the game while it runs and for the window before and after', () => {
  const calls = [];
  const fakeRpc = {
    setPresence: (p) => { calls.push(['presence', p.mode, p.roomCode]); return true; },
    setPid: (pid, p) => { calls.push(['pid', pid, p.mode, p.liveId || '']); return true; },
  };
  const ctl = rpc.createPresenceController(fakeRpc, { selfPid: 100 });

  ctl.rendererPresence({ mode: 'lobby', roomCode: 'room-4', online: true });
  assert.deepEqual(calls.pop(), ['presence', 'lobby', 'room-4']);

  // An online match: the game's pid, then the window names the live match and it is taken in.
  assert.equal(ctl.gameStarted(2222, { mode: 'match', map: 'TREASURE.LVL', roomCode: 'room-4', online: true }), true);
  assert.deepEqual(calls.pop(), ['pid', 2222, 'match', '']);
  assert.equal(ctl.isGameActive(), true);
  ctl.rendererPresence({ mode: 'match', liveId: 'ants-Treasure-20261208-211000Z', online: true });
  assert.deepEqual(calls.pop(), ['pid', 2222, 'match', 'ants-Treasure-20261208-211000Z']);

  // What the window does that is not the game's own is kept for the game's end and sends nothing.
  const before = calls.length;
  assert.equal(ctl.rendererPresence({ mode: 'lobby', roomCode: 'room-7', online: true }), false);
  assert.equal(calls.length, before);
  assert.equal(ctl.gameEnded(), true);
  assert.deepEqual(calls.pop(), ['pid', 100, 'lobby', '']);
  assert.equal(ctl.isGameActive(), false);
  assert.equal(ctl.gameEnded(), false, 'a second end sends nothing');

  // A solo game and a game with computer players only never get a live match of somebody else.
  for (const presence of [{ mode: 'match', alone: true, online: false }, { mode: 'match', online: false }]) {
    ctl.gameStarted(3333, presence);
    calls.length = 0;
    ctl.rendererPresence({ mode: 'match', liveId: 'ants-Other-20261208-211000Z', online: true });
    assert.deepEqual(calls.pop(), ['pid', 3333, 'match', ''], JSON.stringify(presence));
    ctl.gameEnded();
  }

  // A spectated match keeps its own id.
  ctl.gameStarted(4444, { mode: 'spectate', liveId: 'ants-Seen-20261208-211000Z' });
  ctl.rendererPresence({ mode: 'spectate', liveId: 'ants-Other-20261208-211000Z', map: 'MEDIUM.LVL' });
  assert.deepEqual(calls.pop(), ['pid', 4444, 'spectate', 'ants-Seen-20261208-211000Z']);
  ctl.gameEnded();

  // A pid that is not one switches nothing.
  calls.length = 0;
  assert.equal(ctl.gameStarted(0, { mode: 'match' }), false);
  assert.equal(ctl.gameStarted(NaN, { mode: 'match' }), false);
  assert.equal(calls.length, 0);
  assert.equal(ctl.isGameActive(), false);
});

test('client id discovery: asks again only after the cooldown, one ask at a time, and stops when it has the id', async () => {
  let now = 1000000;
  let asks = 0;
  let answer = '';
  let known = '';
  let release = null;
  const discovery = rpc.createClientIdDiscovery({
    nowFn: () => now,
    missCooldownMs: 300000,
    errorCooldownMs: 30000,
    hasClientId: () => Boolean(known),
    onClientId: (id) => { known = id; },
    fetchClientId: () => {
      asks += 1;
      if (answer === 'throw') return Promise.reject(new Error('hub is down'));
      if (answer === 'hold') return new Promise((resolve) => { release = () => resolve('555555555555555555'); });
      return Promise.resolve(answer);
    },
  });

  // A hub that has no id is not asked at every poll.
  assert.equal(await discovery.discover(), '');
  assert.equal(asks, 1);
  for (let i = 0; i < 20; i++) {
    now += 1000;
    await discovery.discover();
  }
  assert.equal(asks, 1);
  now += 300000;
  await discovery.discover();
  assert.equal(asks, 2);

  // A failed ask waits for the shorter cooldown.
  answer = 'throw';
  now += 300000;
  assert.equal(await discovery.discover(), '');
  assert.equal(asks, 3);
  now += 29000;
  await discovery.discover();
  assert.equal(asks, 3);
  now += 2000;
  answer = 'hold';
  const open = discovery.discover();
  assert.equal(asks, 4);
  await discovery.discover();
  assert.equal(asks, 4, 'one ask at a time');
  release();
  assert.equal(await open, '555555555555555555');
  assert.equal(known, '555555555555555555');
  now += 10 * 300000;
  await discovery.discover();
  assert.equal(asks, 4, 'an application that has its id asks no more');

  // An answer that is not an id is a miss, and is never handed on.
  let handed = '';
  let n = 0;
  const bad = rpc.createClientIdDiscovery({
    nowFn: () => now,
    hasClientId: () => false,
    onClientId: (id) => { handed = id; },
    fetchClientId: () => { n += 1; return Promise.resolve('not-a-number'); },
  });
  assert.equal(await bad.discover(), '');
  assert.equal(handed, '');
  assert.equal(n, 1);
});

// ---- main.js, run with a fake electron, a fake pipe and a fake game program ----

function loadMainWithFakeDiscord(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-discord-main-test-'));
  const ipcHandlers = new Map();
  const appEvents = new EventEmitter();
  const windows = [];
  const pipes = [];
  const games = [];
  const rendererUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;

  class FakeWebContents extends EventEmitter {
    constructor() {
      super();
      this.id = 1;
      this.mainFrame = { url: rendererUrl };
      this.sent = [];
    }
    send(channel, payload) { this.sent.push({ channel, payload }); }
    setWindowOpenHandler() {}
    setUserAgent() {}
    getURL() { return rendererUrl; }
    isLoadingMainFrame() { return false; }
    isCrashed() { return false; }
    isDestroyed() { return false; }
  }
  class FakeBrowserWindow extends EventEmitter {
    constructor() {
      super();
      this.webContents = new FakeWebContents();
      windows.push(this);
    }
    loadFile() {}
    loadURL() { return Promise.resolve(); }
    isDestroyed() { return false; }
    isMinimized() { return false; }
    isVisible() { return true; }
    minimize() {}
    restore() {}
    show() {}
    hide() {}
    focus() {}
    setAlwaysOnTop() {}
    close() {}
  }
  class FakeTray extends EventEmitter {
    setToolTip() {}
    setContextMenu() {}
    isDestroyed() { return false; }
    destroy() {}
  }
  const fakeApp = Object.assign(appEvents, {
    isPackaged: Boolean(opts.isPackaged),
    userAgentFallback: 'Mozilla/5.0 Chrome/134.0.0.0',
    requestSingleInstanceLock: () => true,
    setAsDefaultProtocolClient: () => true,
    getPath: () => userDataDir,
    getVersion: () => '0.24.3',
    isReady: () => true,
    whenReady: () => Promise.resolve(),
    relaunch() {},
    quit() { appEvents.emit('before-quit'); appEvents.emit('will-quit'); },
    exit() {},
  });
  const nativeImage = {
    createEmpty: () => ({ isEmpty: () => true, resize: () => ({ isEmpty: () => true }) }),
    createFromPath: () => ({ isEmpty: () => false, resize: () => ({ isEmpty: () => false }) }),
  };
  const dialogCalls = [];
  const dialogResponse = typeof opts.dialogResponse === 'number' ? opts.dialogResponse : 0;
  const fakeElectron = {
    app: fakeApp,
    BrowserWindow: FakeBrowserWindow,
    ipcMain: { handle: (channel, handler) => ipcHandlers.set(channel, handler) },
    dialog: {
      showMessageBox: async (_win, dialogOpts) => {
        dialogCalls.push(dialogOpts);
        return { response: dialogResponse };
      },
      showSaveDialog: async () => ({ canceled: true }),
    },
    Menu: { buildFromTemplate: (template) => ({ template }) },
    nativeImage,
    powerMonitor: new EventEmitter(),
    screen: {
      getPrimaryDisplay: () => ({ id: 1, size: { width: 1920, height: 1080 }, scaleFactor: 1 }),
      getAllDisplays: () => [{ id: 1, size: { width: 1920, height: 1080 }, scaleFactor: 1 }],
    },
    session: {
      defaultSession: {
        setPermissionRequestHandler() {},
        setPermissionCheckHandler() {},
        cookies: { get: async () => [], remove: async () => {} },
        webRequest: { onBeforeRequest() {}, onHeadersReceived() {}, onBeforeSendHeaders() {} },
      },
    },
    shell: { openExternal: async () => {} },
    Tray: FakeTray,
  };
  const fakeNet = {
    createConnection(ipcPath) {
      const pipe = new MockIpcSocket(ipcPath);
      pipes.push(pipe);
      queueMicrotask(() => {
        pipe.emit('connect');
        pipe.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'READY', data: { v: 1 } });
      });
      return pipe;
    },
  };
  const fakeChildProcess = {
    spawn(bin, args) {
      const child = new EventEmitter();
      child.pid = 42000 + games.length;
      child.stderr = new EventEmitter();
      games.push(child);
      return child;
    },
  };

  const binPath = path.join(userDataDir, process.platform === 'win32' ? 'ants.exe' : 'ants');
  fs.writeFileSync(binPath, 'stub-binary', 'utf8');
  fs.writeFileSync(path.join(userDataDir, 'ants-uncles-config.json'), JSON.stringify({ gameBinaryPath: binPath }), 'utf8');

  const mainPath = path.join(CLIENT_DIR, 'main.js');
  const rpcPath = require.resolve('../src/discord_rpc');
  const origLoad = Module._load;
  const origHomedir = os.homedir;
  const prevEnv = {
    watch: process.env.ANTS_NO_WATCH,
    client: process.env.ANTS_DISCORD_CLIENT_ID,
    sdlPref: process.env.ANTS_SDL_PREF_DIR,
    appData: process.env.APPDATA,
    xdgData: process.env.XDG_DATA_HOME,
  };
  process.env.ANTS_NO_WATCH = '1';
  process.env.ANTS_SDL_PREF_DIR = path.join(userDataDir, 'Ants', 'Ants');
  process.env.APPDATA = userDataDir;
  process.env.XDG_DATA_HOME = userDataDir;
  os.homedir = () => userDataDir;
  if (opts.clientId) process.env.ANTS_DISCORD_CLIENT_ID = opts.clientId;
  else delete process.env.ANTS_DISCORD_CLIENT_ID;
  delete require.cache[mainPath];
  delete require.cache[rpcPath];
  const fakeFs = Object.assign({}, fs, {
    lstatSync(p, ...rest) {
      if (typeof p === 'string' && p.includes('discord-ipc-')) {
        return { isSocket: () => true, uid: typeof process.getuid === 'function' ? process.getuid() : 0 };
      }
      return fs.lstatSync(p, ...rest);
    },
  });
  Module._load = function patchedLoad(request) {
    if (request === 'electron') return fakeElectron;
    if (request === 'electron-updater') return { autoUpdater: Object.assign(new EventEmitter(), { checkForUpdates: async () => {} }) };
    if (request === 'child_process') return fakeChildProcess;
    if (request === 'net') return fakeNet;
    if (request === 'fs') return fakeFs;
    return origLoad.apply(this, arguments);
  };
  const restore = () => {
    Module._load = origLoad;
    os.homedir = origHomedir;
    if (prevEnv.watch === undefined) delete process.env.ANTS_NO_WATCH;
    else process.env.ANTS_NO_WATCH = prevEnv.watch;
    if (prevEnv.client === undefined) delete process.env.ANTS_DISCORD_CLIENT_ID;
    else process.env.ANTS_DISCORD_CLIENT_ID = prevEnv.client;
    if (prevEnv.sdlPref === undefined) delete process.env.ANTS_SDL_PREF_DIR;
    else process.env.ANTS_SDL_PREF_DIR = prevEnv.sdlPref;
    if (prevEnv.appData === undefined) delete process.env.APPDATA;
    else process.env.APPDATA = prevEnv.appData;
    if (prevEnv.xdgData === undefined) delete process.env.XDG_DATA_HOME;
    else process.env.XDG_DATA_HOME = prevEnv.xdgData;
    delete require.cache[mainPath];
    delete require.cache[rpcPath];
  };
  try {
    require(mainPath);
  } catch (err) {
    restore();
    fs.rmSync(userDataDir, { recursive: true, force: true });
    throw err;
  }
  return {
    ipcHandlers,
    pipes,
    games,
    dialogCalls,
    window: () => windows[0],
    authorized: () => ({ sender: windows[0].webContents, senderFrame: windows[0].webContents.mainFrame }),
    quit: () => appEvents.emit('will-quit'),
    cleanup: () => {
      try { appEvents.emit('will-quit'); } catch (_err) {}
      restore();
      fs.rmSync(userDataDir, { recursive: true, force: true });
    },
  };
}

const settle = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const lastActivity = (pipe) => {
  const sets = pipe.sentFrames().filter((f) => f.data && f.data.cmd === 'SET_ACTIVITY');
  return sets.length ? sets[sets.length - 1].data.args : null;
};

test('main.js live: Discord presence follows the window and the game, an invite opens the room, and quitting closes the pipe', async () => {
  const h = loadMainWithFakeDiscord({ clientId: '123456789012345678' });
  try {
    await settle(40);
    assert.ok(h.pipes.length >= 1, 'the application connects to Discord on its own when it has a client id');
    const pipe = h.pipes[h.pipes.length - 1];
    const hello = pipe.sentFrames();
    assert.equal(hello[0].opcode, rpc.OP_HANDSHAKE);
    assert.equal(hello[0].data.client_id, '123456789012345678');
    assert.ok(hello.some((f) => f.data && f.data.cmd === 'SUBSCRIBE' && f.data.evt === 'ACTIVITY_JOIN'));
    assert.equal(lastActivity(pipe).pid, process.pid);
    assert.equal(lastActivity(pipe).activity.details, 'In Hub');

    // Only the main window may set the presence.
    const setPresence = h.ipcHandlers.get('discord:setPresence');
    assert.throws(() => setPresence({ sender: {}, senderFrame: {} }, { mode: 'hub' }), /Unauthorized IPC sender/);

    // A public lobby exposes direct Join Lobby + Play on Web buttons (no secrets), while a private lobby keeps secrets.join (no buttons).
    await setPresence(h.authorized(), { mode: 'lobby', roomCode: 'room-4', slotNumber: 4, visibility: 'public', playerCount: 2, maxPlayers: 4, online: true, map: 'TREASURE.LVL' });
    let args = lastActivity(pipe);
    assert.equal(args.pid, process.pid);
    assert.equal(args.activity.secrets, undefined);
    assert.deepEqual(args.activity.party.size, [2, 4]);
    assert.equal(args.activity.buttons.length, 2);
    assert.equal(args.activity.buttons[0].label, 'Join Lobby');
    assert.ok(args.activity.buttons[0].url.endsWith('/?room=room-4'));
    assert.equal(args.activity.buttons[1].label, 'Play on Web');

    await setPresence(h.authorized(), { mode: 'lobby', roomCode: 'p4-privatesecret', slotNumber: 4, visibility: 'invite', playerCount: 2, maxPlayers: 4, online: true, map: 'TREASURE.LVL' });
    args = lastActivity(pipe);
    assert.equal(args.pid, process.pid);
    assert.equal(args.activity.secrets.join, 'ants3d:join:p4-privatesecret');
    assert.deepEqual(args.activity.party.size, [2, 4]);
    assert.equal(args.activity.buttons, undefined);

    await setPresence(h.authorized(), { mode: 'lobby', roomCode: '--evil --flag', online: true });
    args = lastActivity(pipe);
    assert.equal(args.activity.secrets, undefined, 'a room name that is not one is no invitation');
    await setPresence(h.authorized(), { mode: 'lobby', roomCode: 'room-4', slotNumber: 4, visibility: 'public', playerCount: 2, maxPlayers: 4, online: true, map: 'TREASURE.LVL' });

    // A game starts: the connection speaks for its process.
    const launch = h.ipcHandlers.get('game:launch');
    const launched = await launch(h.authorized(), { map: 'TREASURE.LVL', alone: true, userInitiated: true });
    assert.equal(launched.ok, true, launched.error || '');
    assert.equal(h.games.length, 1);
    args = lastActivity(pipe);
    assert.equal(args.pid, h.games[0].pid);
    assert.equal(args.activity.details, 'Playing Treasure');
    assert.equal(args.activity.state, 'Solo Practice');
    assert.equal(args.activity.secrets, undefined);

    // During a solo game, a live match that the window names is not shown, and the window's own presence waits.
    await setPresence(h.authorized(), { mode: 'match', liveId: 'ants-Other-20261208-211000Z', online: true });
    args = lastActivity(pipe);
    assert.equal(args.pid, h.games[0].pid);
    assert.equal(args.activity.buttons.some((b) => b.label === 'Watch Live'), false);
    const framesAfterLive = pipe.sentFrames().length;
    await setPresence(h.authorized(), { mode: 'lobby', roomCode: 'room-9', online: true });
    assert.equal(pipe.sentFrames().length, framesAfterLive, 'the window\'s lobby sends nothing while the game runs');
    assert.equal(lastActivity(pipe).pid, h.games[0].pid, 'the window\'s lobby is not shown while the game runs');

    // The game ends: back to the application's own process and the window's last word.
    h.games[0].emit('exit', 0, null);
    args = lastActivity(pipe);
    assert.equal(args.pid, process.pid);
    assert.equal(args.activity.secrets.join, 'ants3d:join:room-9');

    // An error of the game program does the same.
    const second = await launch(h.authorized(), { map: 'TREASURE.LVL', alone: true, userInitiated: true });
    assert.equal(second.ok, true);
    assert.equal(lastActivity(pipe).pid, h.games[1].pid);
    h.games[1].emit('error', new Error('spawn failed'));
    assert.equal(lastActivity(pipe).pid, process.pid);

    // A friend's invitation reaches the same door as an ants3d:// link, and only for a good room name.
    const sentToWindow = () => h.window().webContents.sent.filter((m) => m.channel === 'deeplink:join').map((m) => m.payload.room);
    pipe.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'ACTIVITY_JOIN', data: { secret: 'ants3d:join:room-12' } });
    pipe.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'ACTIVITY_JOIN', data: { secret: 'ants3d:join:--server=evil.example' } });
    pipe.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'ACTIVITY_JOIN', data: { secret: 'https://evil.example/room-1' } });
    assert.deepEqual(sentToWindow(), ['room-12']);

    // Quitting closes the pipe the polite way.
    h.quit();
    assert.equal(pipe.destroyed, true);
    const frames = pipe.sentFrames();
    assert.equal(frames[frames.length - 1].opcode, rpc.OP_CLOSE);
  } finally {
    h.cleanup();
  }
});

test('main.js live: a packaged build ignores the development client id and never opens a pipe without one', async () => {
  const dev = loadMainWithFakeDiscord({ isPackaged: true, clientId: '123456789012345678' });
  try {
    await settle(40);
    assert.equal(dev.pipes.length, 0);
  } finally {
    dev.cleanup();
  }
  const none = loadMainWithFakeDiscord({});
  try {
    await settle(40);
    assert.equal(none.pipes.length, 0, 'no client id, no connection');
    // The window may still say what it does: nothing is sent, nothing fails.
    const result = await none.ipcHandlers.get('discord:setPresence')(none.authorized(), { mode: 'hub', view: 'history' });
    assert.deepEqual(result, { ok: true });
  } finally {
    none.cleanup();
  }
});

test('discord_rpc: POSIX IPC probe requires a socket owned by the current uid', async () => {
  const attempted = [];
  const fakeStats = {
    '/tmp/discord-ipc-0': { isSocket: () => true, uid: 0 },      // wrong owner -> skip
    '/tmp/discord-ipc-1': { isSocket: () => false, uid: 1000 },  // not a socket -> skip
    '/tmp/discord-ipc-2': { isSocket: () => true, uid: 1000 },   // valid owner + socket -> connect
  };
  const client = rpc.createDiscordRpcClient({
    clientId: '123456789012345678',
    pid: 1234,
    serverUrl: 'https://beta.playants.org',
    platform: 'linux',
    env: { TMPDIR: '/tmp' },
    getUidFn: () => 1000,
    fs: {
      lstatSync(p) {
        if (!Object.prototype.hasOwnProperty.call(fakeStats, p)) {
          throw Object.assign(new Error('ENOENT'), { code: 'ENOENT' });
        }
        return fakeStats[p];
      },
    },
    connectFn: (ipcPath) => {
      attempted.push(ipcPath);
      const sock = new MockIpcSocket(ipcPath);
      queueMicrotask(() => {
        sock.emit('connect');
        sock.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'READY', data: { v: 1 } });
      });
      return sock;
    },
  });
  client.start();
  await new Promise((r) => setTimeout(r, 30));
  assert.equal(client.isReady(), true);
  assert.deepEqual(attempted, ['/tmp/discord-ipc-2']);
  client.destroy();

  // Windows named pipes bypass lstatSync entirely.
  const winAttempted = [];
  let winStatCalls = 0;
  const winClient = rpc.createDiscordRpcClient({
    clientId: '123456789012345678',
    pid: 1234,
    serverUrl: 'https://beta.playants.org',
    platform: 'win32',
    env: {},
    getUidFn: () => 1000,
    fs: {
      lstatSync() {
        winStatCalls += 1;
        throw new Error('should not stat Windows named pipes');
      },
    },
    connectFn: (ipcPath) => {
      winAttempted.push(ipcPath);
      const sock = new MockIpcSocket(ipcPath);
      queueMicrotask(() => {
        sock.emit('connect');
        sock.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'READY', data: { v: 1 } });
      });
      return sock;
    },
  });
  winClient.start();
  await new Promise((r) => setTimeout(r, 30));
  assert.equal(winClient.isReady(), true);
  assert.equal(winStatCalls, 0);
  assert.deepEqual(winAttempted, ['\\\\.\\pipe\\discord-ipc-0']);
  winClient.destroy();
});

test('main.js live: ACTIVITY_JOIN room launch requires confirmation even if userInitiated is true', async () => {
  const h = loadMainWithFakeDiscord({ clientId: '123456789012345678', dialogResponse: 1 });
  try {
    await settle(40);
    const pipe = h.pipes[0];
    pipe.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'READY', data: { v: 1 } });
    pipe.receiveFrame(rpc.OP_FRAME, { cmd: 'DISPATCH', evt: 'ACTIVITY_JOIN', data: { secret: 'ants3d:join:room-77' } });

    const launch = h.ipcHandlers.get('game:launch');
    const res = await launch(h.authorized(), { room: 'room-77', userInitiated: true });
    assert.equal(h.dialogCalls.length, 1);
    assert.equal(res.ok, false);
    assert.equal(res.canceled, true);
    assert.equal(h.games.length, 0);
  } finally {
    h.cleanup();
  }
});
