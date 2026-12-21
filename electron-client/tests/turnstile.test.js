'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const vm = require('node:vm');
const fs = require('node:fs');
const { createHubWsController } = require('../src/hub_reconnect');
const code = fs.readFileSync(require.resolve('../../web/front/turnstile.js'), 'utf8');

function page(fetch, widget) {
  const window = {
    fetch, location: { origin: 'https://example.org', reload() { window.reloaded = true; } },
    parent: { postMessage(message) { window.message = message; } },
    document: { currentScript: { dataset: { widget } }, getElementById: () => ({}) },
    setTimeout, clearTimeout
  };
  vm.runInNewContext(code, { window });
  return window;
}

test('native guests keep a credential-free handshake', () => {
  const guards = require('../src/security_guards');
  const frame = {};
  const headers = guards.applyDesktopWsBeforeSendHeaders({
    webContentsId: 10, frame, resourceType: 'webSocket', url: 'wss://example.org/hub/ws',
    requestHeaders: { Origin: 'file://', 'Sec-Fetch-Site': 'cross-site' }
  }, { mainWindowId: 10, mainFrame: frame, httpOrigin: 'https://example.org' });
  assert.deepEqual(headers, {});
});

test('no widget when disabled, no request on desktop', async () => {
  let calls = 0;
  const win = page(async () => {
    calls++;
    return { ok: true, json: () => ({ turnstileSiteKey: '' }) };
  });
  assert.equal(await win.AntsTurnstile.ensure(true), true);
  assert.equal(calls, 0);
  assert.equal(await win.AntsTurnstile.ensure(false), true);
  assert.equal(calls, 1);
});

test('concurrent joins share a widget and reject unrelated messages', async () => {
  const win = page(async () => ({ ok: true, json: () => ({ turnstileSiteKey: 'test' }) }));
  const frame = { style: {}, contentWindow: {}, remove() { this.removed = true; } };
  win.document.createElement = () => frame;
  win.document.body = { appendChild() {} };
  win.addEventListener = (_, fn) => { win.receive = fn; };
  win.removeEventListener = () => {};
  const first = win.AntsTurnstile.ensure(false);
  assert.equal(first, win.AntsTurnstile.ensure(false));
  await new Promise(resolve => setImmediate(resolve));
  const event = { origin: win.location.origin, source: frame.contentWindow, data: 'ants-verified' };
  win.receive({ ...event, source: {} });
  win.receive({ ...event, origin: 'https://other.example' });
  assert.equal(frame.removed, undefined);
  win.receive(event);
  assert.equal(await first, true);
  assert.equal(frame.removed, true);
});

test('only successful verification admits a guest or resumes login', async () => {
  for (const [token, status] of [['valid', 204], ['', 403], ['expired', 403], ['invalid', 403], ['timeout', 503], ['limited', 429]]) {
    const win = page(async (url, options) => {
      assert.equal(url, '/hub/config');
      assert.equal(options.method, 'POST');
      assert.equal(options.headers['X-Turnstile-Token'], token);
      assert.equal(options.headers['X-Ants-Action'], 'guest');
      return { status };
    }, 'guest');
    await win.verified(token);
    assert.equal(win.message, status === 204 ? 'ants-verified' : 'ants-failed');
  }
  const login = page(async () => ({ status: 204 }), 'login');
  await login.verified('valid');
  assert.equal(login.reloaded, true);
});

test('a stopped controller cannot reconnect after verification', async () => {
  let sockets = 0;
  const ctrl = createHubWsController({ beforeConnect: async () => true, createSocket() { sockets++; } });
  const pending = ctrl.connect();
  ctrl.disconnect();
  await pending;
  assert.equal(sockets, 0);
});
