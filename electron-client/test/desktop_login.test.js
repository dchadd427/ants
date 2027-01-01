'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { createDesktopLogin } = require('../src/desktop_login');

const origin = 'https://play.playants.org';
const start = {
  login_url: origin + '/hub/login?desktop=' + 'a'.repeat(32), user_code: 'ABCD-2345',
  poll_token: 'b'.repeat(64), expires_in: 300, session_kind: 'web',
};
const ready = { done: true, session_kind: 'web', token: 'c'.repeat(32), expires_in: 900 };

function fixture(replies, overrides = {}) {
  const calls = [], opened = [], codes = [], stored = [], verified = [];
  const flow = createDesktopLogin({
    request: async (url, options) => {
      calls.push({ url, ...options });
      const item = replies.shift();
      if (item instanceof Error) throw item;
      return { ok: true, json: async () => item, ...item };
    },
    openExternal: async url => opened.push(url),
    showCode: (code, signal) => {
      codes.push(code);
      return new Promise(resolve => signal.addEventListener('abort', resolve));
    },
    sleep: async () => {},
    verify: async (...args) => { verified.push(args); return { authed: true }; },
    cookies: () => ({ set: async data => stored.push(data) }),
    ...overrides,
  });
  return { ...flow, calls, opened, codes, stored, verified };
}

test('start, display matching code, poll pending then ready and verify before persistence', async () => {
  const f = fixture([start, { done: false }, ready]);
  assert.deepEqual(await f.login(origin), { ok: true });
  assert.deepEqual(f.opened, [start.login_url]);
  assert.deepEqual(f.codes, [start.user_code]);
  assert.deepEqual(f.calls.map(c => c.url), ['start', 'poll', 'poll'].map(p => origin + '/hub/desktop/' + p));
  assert.deepEqual(JSON.parse(f.calls[0].body), { session_kind: 'web' });
  assert.deepEqual(JSON.parse(f.calls[1].body), { poll_token: start.poll_token });
  assert.ok(f.calls.every(c => c.method === 'POST' && c.redirect === 'error'));
  assert.deepEqual(f.verified, [[origin, '__Host-ants_hub=' + ready.token]]);
  const { expirationDate, ...cookie } = f.stored[0];
  assert.ok(expirationDate > Date.now() / 1000);
  assert.deepEqual(cookie, { url: origin, name: '__Host-ants_hub', value: ready.token,
    path: '/', secure: true, httpOnly: true, sameSite: 'strict' });
});

test('reject unpinned, ambiguous or malformed browser destinations before opening', async () => {
  const url = start.login_url;
  for (const login_url of [url.replace('https:', 'http:'), url.replace('.org', '.org.evil.test'),
    url.replace('//', '//user@'), url.replace('login', 'logout'), url + '#frag', url + '&next=x',
    url.replace('desktop', 'next'), url.slice(0, -1), url.replace('/hub', '/a/../hub')]) {
    const f = fixture([{ ...start, login_url }]);
    assert.equal((await f.login(origin)).ok, false);
    assert.deepEqual(f.opened, []);
  }
});

test('reject old hubs, malformed poll secrets and desktop-scoped sessions', async () => {
  for (const replies of [[{ ...start, session_kind: undefined }], [{ ...start, poll_token: 'x' }],
    [start, { ...ready, session_kind: 'desktop' }], [start, { ...ready, token: 'short' }]]) {
    const f = fixture(replies);
    assert.equal((await f.login(origin)).ok, false);
    assert.deepEqual(f.stored, []);
    assert.deepEqual(f.verified, []);
  }
});

test('expiration and 404 stop polling', async () => {
  for (const reply of [{ status: 'expired' }, { status: 404, ok: false }]) {
    const f = fixture([start, reply]);
    assert.match((await f.login(origin)).error, /expired/);
    assert.equal(f.calls.length, 2);
  }
});

test('network errors never expose sensitive details', async () => {
  const failure = new Error(start.poll_token);
  for (const replies of [[failure], [start, failure]]) {
    const f = fixture(replies);
    const result = await f.login(origin);
    assert.equal(result.ok, false);
    assert.ok(!result.error.includes(start.poll_token));
    assert.ok(!/discord/i.test(result.error));
    assert.deepEqual(f.stored, []);
  }
});

test('cancel via dialog and block double starts', async () => {
  const f = fixture([start, ready], { showCode: async () => {} });
  const first = f.login(origin);
  assert.match((await f.login(origin)).error, /already/);
  assert.deepEqual(await first, { ok: false, canceled: true });
  assert.equal(f.calls.length, 1);
});

test('cancellation during verification prevents late sign-in', async () => {
  const f = fixture([start, ready], { verify: async () => { f.cancel(); return { authed: true }; } });
  assert.deepEqual(await f.login(origin), { ok: false, canceled: true });
  assert.deepEqual(f.stored, []);
});

test('failed verification leaves current cookie alone', async () => {
  const f = fixture([start, ready], { verify: async () => ({ authed: false }) });
  assert.equal((await f.login(origin)).ok, false);
  assert.deepEqual(f.stored, []);
});

test('local deadline aborts polling', async () => {
  const f = fixture([{ ...start, expires_in: 1 }], { sleep: require('node:timers/promises').setTimeout });
  assert.match((await f.login(origin)).error, /expired/);
  assert.equal(f.calls.length, 1);
});

test('cancel even when the system browser launch is stalled', async () => {
  const f = fixture([start], { showCode: async () => {}, openExternal: () => new Promise(() => {}) });
  assert.deepEqual(await f.login(origin), { ok: false, canceled: true });
  assert.equal(f.calls.length, 1);
});

test('a failed browser launch releases the login lock for a retry', async () => {
  let attempts = 0;
  const f = fixture([start, start, ready], { openExternal: async () => {
    if (++attempts === 1) throw new Error(start.login_url);
  } });
  const error = await f.login(origin);
  assert.equal(error.ok, false);
  assert.ok(!error.error.includes(start.login_url));
  assert.deepEqual(await f.login(origin), { ok: true });
});
