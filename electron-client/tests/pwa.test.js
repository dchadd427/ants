const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const read = file => fs.readFileSync(path.join(__dirname, '../..', file));
const script = read('electron-client/renderer/pwa.js').toString();

test('lobby and game use the same standalone manifest and correctly sized PNGs', () => {
  const { icons, ...settings } = JSON.parse(read('web/manifest.webmanifest'));
  assert.deepEqual(settings, {
    name: 'Ants', short_name: 'Ants', start_url: '/', scope: '/',
    display: 'standalone', orientation: 'any', background_color: '#070b10', theme_color: '#070b10',
  });
  for (const page of ['electron-client/renderer/index.html', 'web/shell.html']) {
    const html = read(page).toString();
    assert.ok(html.includes('rel="manifest" href="/manifest.webmanifest"'));
    assert.ok(html.includes('name="theme-color" content="#070b10"'));
    assert.ok(html.includes('src="pwa.js"'));
  }
  assert.equal(icons.length, 4);
  for (const purpose of ['any', 'maskable']) {
    for (const size of [192, 512]) {
      const src = '/icon-' + (purpose === 'any' ? '' : 'maskable-') + size + '.png';
      assert.deepEqual(icons.find(i => i.src === src), { purpose, src, sizes: size + 'x' + size, type: 'image/png' });
      const png = read('web' + src);
      assert.equal(png.toString('hex', 0, 8), '89504e470d0a1a0a');
      assert.equal(png.readUInt32BE(16), size);
      assert.equal(png.readUInt32BE(20), size);
      if (purpose === 'maskable') assert.equal(png[25], 2, 'opaque RGB');
    }
  }
});

function lobby({ protocol = 'https:', globals = {}, agent = '', standalone = false, iosStandalone = false } = {}) {
  const events = new EventTarget();
  const mode = Object.assign(new EventTarget(), { matches: standalone });
  const compact = Object.assign(new EventTarget(), { matches: false });
  const registrations = [];
  const nodes = {};
  for (const id of ['webInstall', 'btnInstallWebApp', 'iosInstallTip', 'webDesktopAppCta', 'footer']) {
    const node = nodes[id] = new EventTarget();
    node.classList = { toggle: (name, hidden) => { node.hidden = hidden; } };
    node.appendChild = child => { child.parentNode = node; };
  }
  vm.runInNewContext(script, {
    window: Object.assign(events, globals, { matchMedia: q => q.includes('standalone') ? mode : compact }),
    document: { getElementById: id => nodes[id], querySelector: () => nodes.footer },
    location: { protocol },
    navigator: { userAgent: agent, standalone: iosStandalone,
      serviceWorker: { register: async url => registrations.push(url) } },
  });
  return { events, registrations, mode, compact, nodes, button: nodes.btnInstallWebApp, tip: nodes.iosInstallTip };
}

test('file, Electron and desktop bridges never register or capture prompts', () => {
  for (const options of [{ protocol: 'file:' }, { globals: { antsBridge: {} } },
    { globals: { antsElectron: {} } }, { globals: { AntsPlatform: { isElectron: true } } }, { agent: 'Electron/45' }]) {
    const { registrations, events } = lobby(options);
    assert.deepEqual(registrations, []);
    assert.ok(events.dispatchEvent(new Event('beforeinstallprompt', { cancelable: true })));
  }
});

test('one click consumes each prompt, with a fresh offer after dismissal and none after install', () => {
  const { events, registrations, mode, compact, nodes, button, tip } = lobby();
  assert.deepEqual(registrations, ['/sw.js']);
  assert.ok(button.hidden && tip.hidden);
  let count = 0;
  const offer = () => events.dispatchEvent(Object.assign(new Event('beforeinstallprompt', { cancelable: true }),
    { prompt: async () => { count++; return { outcome: 'dismissed' }; } }));
  assert.equal(offer(), false);
  assert.equal(button.hidden, false);
  compact.matches = true;
  compact.dispatchEvent(new Event('change'));
  assert.equal(nodes.webInstall.parentNode, nodes.footer);
  button.dispatchEvent(new Event('click'));
  button.dispatchEvent(new Event('click'));
  assert.equal(count, 1);
  assert.ok(button.hidden);
  offer();
  assert.equal(button.hidden, false);
  mode.matches = true;
  mode.dispatchEvent(new Event('change'));
  assert.ok(button.hidden);
  mode.matches = false;
  mode.dispatchEvent(new Event('change'));
  events.dispatchEvent(new Event('appinstalled'));
  assert.ok(offer());
  assert.ok(button.hidden);
});

test('iOS Safari gets instructions only outside standalone mode', () => {
  const agent = 'iPhone Version/18.0 Mobile Safari/604.1';
  assert.equal(lobby({ agent }).tip.hidden, false);
  assert.ok(lobby({ agent, iosStandalone: true }).tip.hidden);
  assert.ok(lobby({ agent, standalone: true }).tip.hidden);
  assert.ok(lobby({ agent: 'iPhone CriOS/123 Mobile Safari/604.1' }).tip.hidden);
});

test('worker forwards each request unchanged without storing responses', () => {
  let handle;
  let calls = 0;
  const origin = 'https://example.org';
  vm.runInNewContext(read('web/sw.js').toString(), {
    URL, self: { location: { origin }, addEventListener: (name, fn) => { handle = fn; } },
    fetch: req => { calls++; return req; },
  });
  const request = new Request(origin + '/app.js');
  for (let i = 0; i < 2; i++) handle({ request, respondWith: value => assert.equal(value, request) });
  handle({ request: new Request(origin, { method: 'POST' }) });
  handle({ request: new Request('https://example.net/') });
  assert.equal(calls, 2);
});
