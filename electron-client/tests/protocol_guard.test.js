'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const guard = require('../src/protocol_guard');

const ROOT = path.resolve(__dirname, '..');
const REPO = path.resolve(ROOT, '..');

test('parseBinaryProtocolVersion parses ants --version output and rejects invalid text', () => {
  assert.equal(guard.parseBinaryProtocolVersion('ants v0.28.1 build abc1234 (network protocol 36)\n'), 36);
  assert.equal(guard.parseBinaryProtocolVersion('ants v0.28.0 build 999 (Network Protocol 35)\r\n'), 35);
  assert.equal(guard.parseBinaryProtocolVersion('ants_server v0.28.1 build def (network protocol 1)'), 1);
  assert.equal(guard.parseBinaryProtocolVersion('ants v0.28.1 build abc (network protocol 0)'), null);
  assert.equal(guard.parseBinaryProtocolVersion('ants v0.28.1 build abc (network protocol 70000)'), null);
  assert.equal(guard.parseBinaryProtocolVersion(''), null);
  assert.equal(guard.parseBinaryProtocolVersion(null), null);
});

test('extractServerProtocol reads protocol from direct fields or nested live/lobbies responses', () => {
  assert.equal(guard.extractServerProtocol({ serverProtocol: 36 }), 36);
  assert.equal(guard.extractServerProtocol({ game_protocol: 37 }), 37);
  assert.equal(guard.extractServerProtocol({ live: { count: 0, live: [], sim_rules: 24, protocol: 36 } }), 36);
  assert.equal(guard.extractServerProtocol({ lobbies: { format: 1, lobbies: [], count: 0, protocol: 37 } }), 37);
  assert.equal(guard.extractServerProtocol({ live: { count: 0, live: [], sim_rules: 24 } }), null);
  assert.equal(guard.extractServerProtocol({ protocol: true }), null);
  assert.equal(guard.extractServerProtocol({ protocol: 0 }), null);
  assert.equal(guard.extractServerProtocol(null), null);
});

test('resolveClientProtocol prefers binary protocol on Electron, falls back cleanly, and detects binary/lobby drift', () => {
  const electronMatch = guard.resolveClientProtocol({ isElectron: true, binaryProtocol: 36, lobbyProtocol: 36 });
  assert.deepEqual(electronMatch, { protocol: 36, binaryProtocol: 36, lobbyProtocol: 36, binaryLobbyMismatch: false });

  const electronDrift = guard.resolveClientProtocol({ isElectron: true, binaryProtocol: 35, lobbyProtocol: 36 });
  assert.equal(electronDrift.protocol, 35);
  assert.equal(electronDrift.binaryLobbyMismatch, true);

  const electronFallback = guard.resolveClientProtocol({ isElectron: true, binaryProtocol: null, lobbyProtocol: 36 });
  assert.equal(electronFallback.protocol, 36);
  assert.equal(electronFallback.binaryLobbyMismatch, false);

  const webClient = guard.resolveClientProtocol({ isElectron: false, binaryProtocol: 35, lobbyProtocol: 36 });
  assert.equal(webClient.protocol, 36);
  assert.equal(webClient.binaryLobbyMismatch, false);
});

test('evaluateProtocolCompatibility flags outdated and newer Electron clients and blocks online play', () => {
  const outdated = guard.evaluateProtocolCompatibility({
    isElectron: true,
    online: true,
    binaryProtocol: 35,
    lobbyProtocol: 35,
    serverProtocol: 36,
  });
  assert.equal(outdated.status, 'mismatch');
  assert.equal(outdated.mismatch, true);
  assert.equal(outdated.reason, 'client_outdated');
  assert.equal(outdated.headline, 'Update required');
  assert.match(outdated.detail, /Protocol v35/);
  assert.match(outdated.detail, /Protocol v36/);
  assert.equal(outdated.canHostOnline, false);
  assert.equal(outdated.canJoinOnline, false);
  assert.equal(outdated.canReadyOrStartOnline, false);

  const newer = guard.evaluateProtocolCompatibility({
    isElectron: true,
    online: true,
    binaryProtocol: 37,
    lobbyProtocol: 37,
    serverProtocol: 36,
  });
  assert.equal(newer.mismatch, true);
  assert.equal(newer.reason, 'server_outdated');
  assert.match(newer.detail, /newer than the live server/i);
  assert.equal(newer.canHostOnline, false);

  const binDrift = guard.evaluateProtocolCompatibility({
    isElectron: true,
    online: true,
    binaryProtocol: 35,
    lobbyProtocol: 36,
    serverProtocol: 36,
  });
  assert.equal(binDrift.mismatch, true);
  assert.equal(binDrift.reason, 'binary_lobby_mismatch');
  assert.equal(binDrift.clientProtocol, 35);
  assert.equal(binDrift.canReadyOrStartOnline, false);
});

test('evaluateProtocolCompatibility handles Web mismatch, compatible match, offline/older servers, and WS reject fallback', () => {
  const webOld = guard.evaluateProtocolCompatibility({
    isElectron: false,
    online: true,
    lobbyProtocol: 35,
    serverProtocol: 36,
  });
  assert.equal(webOld.mismatch, true);
  assert.equal(webOld.headline, 'Reload required');
  assert.match(webOld.detail, /Reload to update/i);

  const ok = guard.evaluateProtocolCompatibility({
    isElectron: true,
    online: true,
    binaryProtocol: 36,
    lobbyProtocol: 36,
    serverProtocol: 36,
  });
  assert.equal(ok.status, 'compatible');
  assert.equal(ok.mismatch, false);
  assert.equal(ok.canHostOnline, true);
  assert.equal(ok.canJoinOnline, true);
  assert.equal(ok.canReadyOrStartOnline, true);

  // Backwards-compatible: server that doesn't publish protocol yet never false-positives
  const legacyServer = guard.evaluateProtocolCompatibility({
    isElectron: true,
    online: true,
    binaryProtocol: 36,
    lobbyProtocol: 36,
    serverProtocol: null,
  });
  assert.equal(legacyServer.status, 'unknown');
  assert.equal(legacyServer.mismatch, false);
  assert.equal(legacyServer.canHostOnline, true);

  // WS VersionMismatch reject fallback triggers guard immediately even if HTTP /live was stale
  const wsReject = guard.evaluateProtocolCompatibility({
    isElectron: true,
    online: true,
    binaryProtocol: 35,
    lobbyProtocol: 35,
    serverProtocol: null,
    rejectedVersionMismatch: true,
  });
  assert.equal(wsReject.mismatch, true);
  assert.equal(wsReject.reason, 'rejected_version_mismatch');
  assert.equal(wsReject.canHostOnline, false);
});

test('evaluateSeatProtocol and findMismatchedLobbySeats flag mismatched human seats and ignore bots/open', () => {
  const m = guard.evaluateSeatProtocol(35, 36);
  assert.equal(m.mismatch, true);
  assert.equal(m.badgeText, 'Outdated v35');
  assert.match(m.tooltip, /v35/);
  assert.match(m.tooltip, /v36/);

  assert.equal(guard.evaluateSeatProtocol(36, 36).mismatch, false);
  assert.equal(guard.evaluateSeatProtocol(null, 36).mismatch, false);

  const seats = [
    { role: 'you', name: 'Host' },
    { role: 'human', name: 'OldClient' },
    { role: 'bot-medium', name: 'Mandible (bot, Medium)' },
    { role: 'open', name: '' },
  ];
  const protos = { Host: 36, OldClient: 35 };
  const found = guard.findMismatchedLobbySeats(seats, 36, (seat) => protos[seat.name] || null);
  assert.equal(found.length, 1);
  assert.equal(found[0].seatIndex, 1);
  assert.equal(found[0].name, 'OldClient');
  assert.equal(found[0].peerProtocol, 35);
});

test('Electron/Web wiring includes protocol mismatch banner, binary probe, guards, and packaging', () => {
  const indexHtml = fs.readFileSync(path.join(ROOT, 'renderer', 'index.html'), 'utf8');
  assert.match(indexHtml, /id="protocolMismatchBar"/);
  assert.match(indexHtml, /id="btnProtocolUpdateAction"/);
  assert.match(indexHtml, /id="btnProtocolPlayWeb"/);
  assert.match(indexHtml, /id="hostProtocolNotice"/);
  assert.match(indexHtml, /src="\.\.\/src\/protocol_guard\.js"/);

  const mainJs = fs.readFileSync(path.join(ROOT, 'main.js'), 'utf8');
  assert.match(mainJs, /function probeBinaryProtocol/);
  assert.match(mainJs, /execFile\(binPath,\s*\['--version'\]/);
  assert.match(mainJs, /clientProtocol,/);
  assert.match(mainJs, /serverProtocol,/);

  const appJs = fs.readFileSync(path.join(ROOT, 'renderer', 'app.js'), 'utf8');
  assert.match(appJs, /function syncProtocolMismatchGuard/);
  assert.match(appJs, /if \(state\.hubSupportsClientProto\)/);
  assert.match(appJs, /seat-proto-mismatch-badge/);
  assert.match(appJs, /getLobbySeatProtocolMismatches/);

  const dockerfile = fs.readFileSync(path.join(REPO, 'Dockerfile'), 'utf8');
  assert.match(dockerfile, /electron-client\/src\/protocol_guard\.js/);

  const buildSite = fs.readFileSync(path.join(REPO, 'scripts/build_site.sh'), 'utf8');
  assert.match(buildSite, /electron-client\/src\/protocol_guard\.js/);
});
