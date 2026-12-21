'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const http = require('node:http');
const { once, EventEmitter } = require('node:events');
const WebSocket = require('ws');
const { createDevHub } = require('../scripts/dev_stack');

async function listen(t, server) {
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  t.after(() => server.close());
  return server.address().port;
}

async function setup(t, submitPort) {
  let now = Date.now();
  const hub = createDevHub({ now: () => now, roles: { Boss: 'admin', Player: 'none' }, submitPort });
  const server = http.createServer((req, res) => hub.handleHttp(req, res, new URL(req.url, 'http://localhost')));
  server.on('upgrade', hub.handleUpgrade);
  const port = await listen(t, server);
  t.after(() => hub.close());
  const admin = hub.issueSignedCookie('Boss');
  const player = hub.issueSignedCookie('Player');
  const api = async (path, data, cookie = admin, token = csrf) => {
    const r = await fetch('http://127.0.0.1:' + port + path, {
      method: data ? 'POST' : 'GET',
      headers: { cookie, 'X-Ants-Csrf': token, 'Content-Type': 'application/json', 'X-Ants-Admin-Pass': 'spoof' },
      body: data ? JSON.stringify(data) : undefined,
    });
    return { status: r.status, ...await r.json() };
  };
  let csrf = '';
  csrf = (await api('/hub/admin/api/me')).csrf;
  const connect = async cookie => {
    const ws = new WebSocket('ws://127.0.0.1:' + port + '/hub/ws', { headers: cookie ? { cookie } : {} });
    const next = kind => new Promise((resolve, reject) => {
      const timeout = setTimeout(() => reject(Error('Missing ' + kind)), 2500);
      ws.on('message', function read(raw) {
        const message = JSON.parse(raw);
        if (kind && message.t !== kind) return;
        ws.off('message', read);
        clearTimeout(timeout);
        resolve(message);
      });
    });
    const first = await next();
    return { first, next, say: text => ws.send(JSON.stringify({ t: 'say', text })) };
  };
  const game = (cookie, socket) => hub.admitGame({ headers: cookie ? { cookie } : {} }, socket);
  return { hub, api, player, connect, game, staff: await connect(admin), advance: ms => { now += ms; } };
}

test('#518 kick revokes all logins, evicts live gameplay and denies both account and guest entry for 60s', async t => {
  const { hub, api, player, connect, game, staff, advance } = await setup(t);
  const other = hub.issueSignedCookie('Player');
  const peer = await connect(player);
  const socket = new EventEmitter();
  socket.destroy = () => { socket.destroyed = true; socket.emit('close'); };
  assert.equal(game(player, socket), null);
  const goodbye = peer.next('bye');
  staff.say('/kick Player');
  assert.deepEqual(await goodbye, { t: 'bye', why: 'kicked', guest: false, seconds: 60 });
  assert.ok(socket.destroyed);
  for (const cookie of [player, other]) assert.equal((await api('/hub/me', null, cookie)).authenticated, false);
  const renewed = hub.issueSignedCookie('Player');
  advance(59999);
  assert.equal(game(player).seconds, 1);
  assert.equal((await connect(renewed)).first.why, 'kicked');
  assert.equal((await api('/hub/me', null, renewed)).play.name, null);
  advance(1);
  assert.equal(game(renewed), null);
  const guest = await connect();
  const kicked = guest.next('bye');
  staff.say('/kick guest:g' + guest.first.me);
  assert.equal((await kicked).seconds, 60);
  assert.equal(game().why, 'kicked');
  advance(60000);
  assert.equal(game(), null);
});

test('#518 account and guest bans block both sockets until lifted, guest mute can be lifted from admin', async t => {
  const { api, player, connect, game, staff } = await setup(t);
  const call = (action, body) => api('/hub/admin/api/' + action, body);
  assert.equal((await call('ban', { account: 'Player' })).status, 200);
  assert.equal((await connect(player)).first.why, 'banned');
  assert.equal(game(player).why, 'banned');
  const account = (await call('bans')).bans.find(row => row.name === 'Player').ref;
  assert.equal((await call('unban', { account })).status, 200);
  assert.equal(game(player), null);
  const guest = await connect();
  const target = 'guest:g' + guest.first.me;
  const muted = guest.next('guest_mute');
  staff.say('/mute ' + target + ' 5');
  assert.equal((await muted).seconds, 300);
  const unmuted = guest.next('guest_mute');
  assert.equal((await call('unmute', { ref: (await call('mutes')).guests[0].ref })).status, 200);
  assert.equal((await unmuted).seconds, 0);
  const banned = guest.next('bye');
  staff.say('/ban ' + target + ' 17');
  assert.equal((await banned).seconds, 1020);
  assert.equal((await connect()).first.why, 'banned');
  assert.equal(game().seconds, 1020);
  assert.equal(game(player), null);
  const { ref, until } = (await call('bans')).guests[0];
  assert.ok(until > 0);
  assert.equal((await api('/hub/admin/api/unban', { ref }, player)).status, 403);
  assert.equal((await call('unban', { ref })).status, 200);
  assert.equal(game(), null);
  const again = await connect();
  const permanent = again.next('bye');
  staff.say('/ban guest:g' + again.first.me + ' permanent');
  assert.equal((await permanent).seconds, 0);
  assert.equal((await call('bans')).guests[0].until, 0);
  assert.equal((await call('unban', { ref })).status, 404);
});

test('#518 Rooms forwards a fresh pass to the game API only after role and CSRF checks', async t => {
  const calls = [];
  const port = await listen(t, http.createServer((req, res) => {
    calls.push(req.headers);
    res.end(JSON.stringify({ rooms: [{ code: 'abc' }] }));
  }));
  const { api, player } = await setup(t, port);
  const path = '/admin/api/rooms';
  assert.equal((await api(path, null, player)).status, 403);
  assert.equal((await api(path + '/abc/close', {})).status, 403);
  assert.equal((await api(path)).rooms[0].code, 'abc');
  const token = (await api('/admin/api/me')).csrf;
  assert.equal((await api(path + '/abc/close', {}, undefined, token)).status, 200);
  assert.equal(calls.length, 2);
  assert.equal(calls[0].cookie, undefined);
  assert.match(calls[0]['x-ants-admin-pass'], /^v1\..+\.[a-f0-9]{64}$/);
  assert.notEqual(calls[0]['x-ants-admin-pass'], calls[1]['x-ants-admin-pass']);
  assert.match(calls[1]['x-ants-csrf'], /^[a-f0-9]{32}$/);
});

for (const scope of ['account', 'ip', 'both', 'guest']) {
  test('#560 private suspension and independent unban for ' + scope, async t => {
    const { api, player, connect } = await setup(t);
    const call = (action, body) => api('/hub/admin/api/' + action, body);
    const peer = await connect(scope === 'guest' ? undefined : player);
    const bye = peer.next('bye');
    const body = scope === 'guest' ? { ref: (await call('bans')).online[0].ref, scope: 'ip' } : { account: 'Player', scope };
    assert.equal((await call('ban', body)).status, 200);
    const denied = { t: 'bye', why: 'banned', seconds: 0 };
    assert.deepEqual(await bye, denied);
    assert.deepEqual((await connect(player)).first, denied);
    const { guests, bans } = await call('bans');
    assert.equal(guests.length, Number(scope !== 'account'));
    assert.equal(bans.length, Number(scope === 'account' || scope === 'both'));
    if (guests.length) {
      assert.deepEqual((await connect()).first, denied);
      assert.equal((await call('unban', { ref: guests[0].ref })).status, 200);
    }
    if (bans.length) {
      assert.deepEqual((await connect(player)).first, denied);
      assert.equal((await call('unban', { account: bans[0].ref })).status, 200);
    }
    assert.equal((await connect(player)).first.t, 'welcome');
  });
}
