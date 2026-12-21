'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

globalThis.AntsNameLetters = require(path.join(REPO_ROOT, 'web', 'front', 'name_letters.js'));
const NET = require(path.join(REPO_ROOT, 'web', 'front', 'lobby_net.js'));

function readClient(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

function buildFakeRoomBytes(opts) {
  const o = opts || {};
  const w = [12];
  const seats = o.seats || [[NET.SLOT.Client, 'Host'], [NET.SLOT.Client, 'Guest'], [NET.SLOT.Empty, ''], [NET.SLOT.Empty, '']];
  for (const s of seats) {
    w.push(s[0], s[1].length);
    for (let i = 0; i < s[1].length; i++) w.push(s[1].charCodeAt(i));
    w.push(20, 0, 0);
  }
  const map = o.map !== undefined ? o.map : 'TREASURE.LVL';
  w.push(map.length);
  for (let i = 0; i < map.length; i++) w.push(map.charCodeAt(i));
  w.push(o.fog ? 1 : 0, o.you ?? 0, o.leader ?? 0, o.seatTeams ?? 0, o.flags ?? 3);
  for (const k of (o.plan || [0, 0, 0, 0])) w.push(k);
  w.push(o.inGame ?? 0, o.mode ?? 0, o.ready ?? 0);
  const title = o.title || '';
  w.push(title.length);
  for (let i = 0; i < title.length; i++) w.push(title.charCodeAt(i));
  w.push(o.lighting ?? 0, 0, o.countdown ?? 10);
  return Uint8Array.from(w);
}

test('Issue #165: index.html Countdown selector defaults to 10s with 0/5/10/15/30 options', () => {
  const html = readClient('renderer/index.html');
  const match = html.match(/<label[^>]*for="lobbyCountdownSelect"[^>]*>([\s\S]*?)<\/select>/);
  assert.ok(match, 'index.html must contain lobbyCountdownSelect');
  const block = match[0];
  assert.match(block, /<option value="0">Instant \(0s\)<\/option>/);
  assert.match(block, /<option value="5">5 seconds<\/option>/);
  assert.match(block, /<option value="10" selected>10 seconds<\/option>/);
  assert.match(block, /<option value="15">15 seconds<\/option>/);
  assert.match(block, /<option value="30">30 seconds<\/option>/);
});

test('Issue #165: AntsLobbyNet Protocol 36+ encodes and decodes host-controlled countdown', () => {
  assert.ok(NET.PROTOCOL >= 36, `Expected NET.PROTOCOL >= 36, got ${NET.PROTOCOL}`);
  assert.equal(NET.DEFAULT_COUNTDOWN, 10);
  assert.equal(NET.MAX_COUNTDOWN, 60);
  assert.equal(NET.COUNTDOWN_UNSET, 255);

  const planDefault = NET.encodePlan('TINY.LVL', [0, 0, 0, 0], 0);
  assert.equal(planDefault[planDefault.length - 1], 255);

  for (const cd of [0, 5, 10, 15, 30, 60]) {
    const planBytes = NET.encodePlan('TINY.LVL', [0, 0, 0, 0], 0, 0, false, '', 0, ['', '', '', ''], cd);
    assert.equal(planBytes[planBytes.length - 1], cd);

    const decoded = NET.decode(buildFakeRoomBytes({ countdown: cd }));
    assert.ok(decoded, `RoomMsg with countdown=${cd} must decode`);
    assert.equal(decoded.countdown, cd);
  }

  // Out-of-range countdown values are rejected
  assert.throws(() => NET.encodePlan('TINY.LVL', [0, 0, 0, 0], 0, 0, false, '', 0, undefined, 61), RangeError);
  assert.throws(() => NET.encodePlan('TINY.LVL', [0, 0, 0, 0], 0, 0, false, '', 0, undefined, -1), RangeError);
  assert.equal(NET.decode(buildFakeRoomBytes({ countdown: 61 })), null);
  assert.equal(NET.decode(buildFakeRoomBytes({ flags: 1, countdown: 10 })), null);
});

test('Issue #165: app.js wires lobbyCountdownSelect to host-only online PlanMsg/RoomMsg sync', () => {
  const appJs = readClient('renderer/app.js');
  // Countdown selector must be disabled only when !isLeader (not whenever isConnected!)
  assert.ok(!appJs.includes('if (cdSel.disabled !== isConnected) cdSel.disabled = isConnected;'),
    'app.js must not unconditionally disable lobbyCountdownSelect when connected online');
  assert.ok(appJs.includes('const cdDisabled = !isLeader;') && appJs.includes('if (cdSel.disabled !== cdDisabled) cdSel.disabled = cdDisabled;'),
    'syncLobbyRuleSelects must disable lobbyCountdownSelect only for non-leaders');
  assert.ok(appJs.includes("'Host controls countdown'"),
    'renderLobbyView must explain host ownership to non-leader guests');
  // pushLobbyPlan must send countdown to client.setPlan
  assert.ok(appJs.includes('client.setPlan({ map: mapFile, kinds, seatTeams, mode: gameMode, fog, exploredStart, title, lighting, customColors, countdown })'),
    'pushLobbyPlan must include countdown in client.setPlan');
  // applyServerRoomToState must sync room.countdown (and match against pendingPlan)
  assert.ok(appJs.includes('room.countdown !== pending.countdown'),
    'applyServerRoomToState must verify pendingPlan countdown against room.countdown');
  assert.ok(appJs.includes("if (typeof room.countdown === 'number' && Number.isFinite(room.countdown))"),
    'applyServerRoomToState must apply room.countdown to state.lobby.countdown');
  // Change listener must guard non-leaders and push plan when online leader
  assert.ok(appJs.includes('pushLobbyPlan({ countdown: state.lobby.countdown });'),
    'lobbyCountdownSelect change listener must pushLobbyPlan({ countdown }) for online host');
});

test('Issue #165: LobbyClient.setPlan sends countdown when leader and updates room.countdown on broadcast', () => {
  const sent = [];
  let sock = null;
  function FakeWS() {
    sock = this;
    this.readyState = 0;
    this.send = (b) => sent.push(Uint8Array.from(b));
    this.close = () => {};
  }
  const client = new NET.LobbyClient({
    url: 'ws://127.0.0.1:1/ws',
    code: 'room01',
    name: 'Host',
    WebSocket: FakeWS,
    setTimeout: () => 1,
    clearTimeout: () => {},
    now: () => 1000,
  });
  client.connect();
  sock.readyState = 1;
  sock.onopen();
  const key = Uint8Array.from({ length: 16 }, (_, i) => i + 1);
  sock.onmessage({ data: Uint8Array.from([2, 0, 4, ...key, 2]).buffer });
  sock.onmessage({ data: buildFakeRoomBytes({ you: 0, leader: 0, countdown: 10 }).buffer });

  assert.equal(client.room.countdown, 10);
  const ok = client.setPlan({ map: 'TINY.LVL', kinds: [0, 0, 0, 0], seatTeams: 0, mode: 0, fog: false, title: '', lighting: 0, customColors: ['', '', '', ''], countdown: 15 });
  assert.equal(ok, true);
  const lastPlan = sent[sent.length - 1];
  assert.equal(lastPlan[0], NET.MSG.Plan);
  assert.equal(lastPlan[lastPlan.length - 1], 15);

  let sawPlanEvent = false;
  client.on('plan', () => { sawPlanEvent = true; });
  sock.onmessage({ data: buildFakeRoomBytes({ you: 0, leader: 0, countdown: 15 }).buffer });
  assert.equal(client.room.countdown, 15);
  assert.equal(sawPlanEvent, true);
});
