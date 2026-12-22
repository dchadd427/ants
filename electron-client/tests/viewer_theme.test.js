'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const AntsThemes = require('../src/themes');

const read = file => fs.readFileSync(path.join(__dirname, file), 'utf8');
const app = read('../renderer/app.js');
const sync = read('../../web/site_theme_sync.js');

function player(url) {
  const events = {};
  const window = {
    location: new URL(url), parent: {},
    addEventListener(type, fn) { events[type] = fn; },
  };
  const document = { documentElement: { dataset: {} }, querySelector: () => null };
  vm.runInNewContext(sync, { window, document, URLSearchParams });
  return { window, events, root: document.documentElement.dataset };
}

for (const kind of ['replay', 'spectate']) {
  test(kind + ' launches the desktop game by default', async () => {
    const launches = [];
    const context = {
      state: { settings: {} },
      platform: { isElectron: true, launchGame: async opts => { launches.push(opts); return { ok: true }; } },
      buildCommonDisplayLaunchOpts: () => ({ display: 1 }),
    };
    vm.runInNewContext(app.slice(app.indexOf('let viewerThemeObserver'), app.indexOf('function backToHistory')), context);
    const id = kind === 'spectate' ? 's2/match' : 'match.antsrep';
    await Promise.all([context.openViewer(kind, id), context.openViewer(kind, id)]);
    assert.deepEqual({ ...launches[0] }, { display: 1, [kind === 'spectate' ? 'liveId' : 'replayFile']: id, userInitiated: true });
    assert.equal(launches.length, 1);
  });

  test(kind + ' follows the hub skin at creation, load and live preview', () => {
    const root = { dataset: { theme: 'lavender-mist' } };
    let refresh, loaded;
    const frame = { addEventListener(type, fn) { assert.equal(type, 'load'); loaded = fn; } };
    const popOut = {};
    const url = 'https://game.example/play?' + kind + '=a%2Fb';
    const context = {
      window: { AntsThemes }, state: { settings: { inlineViewer: true } }, URL,
      platform: { isElectron: true, viewerUrl: () => url },
      document: { documentElement: root, createElement: () => frame },
      MutationObserver: class {
        constructor(fn) { refresh = fn; }
        observe(target, opts) {
          assert.equal(target, root);
          assert.equal(opts.attributeFilter.join(), 'data-theme');
        }
      },
      $: id => id === 'watchPopOut' ? popOut : { replaceChildren() {} },
      setActiveView() {},
    };
    vm.runInNewContext(app.slice(app.indexOf('let viewerThemeObserver'), app.indexOf('function backToHistory')), context);
    context.openViewer(kind, 'a/b');
    assert.equal(popOut.href, url);
    assert.equal(frame.src, url + '&embed=1#theme=lavender-mist');
    const child = player(frame.src);
    assert.equal(child.root.theme, root.dataset.theme);
    frame.contentWindow = {
      postMessage(data, origin) {
        assert.equal(origin, 'https://game.example');
        child.events.message({ data, source: child.window.parent, origin: 'null' });
      },
    };
    root.dataset.theme = 'neon-cyber';
    loaded();
    assert.equal(child.root.theme, 'neon-cyber');
    for (const theme of AntsThemes.THEMES) {
      root.dataset.theme = theme.id;
      refresh();
      assert.equal(child.root.theme, theme.id);
      assert.equal(child.root.themeMode, theme.isLight ? 'light' : 'dark');
    }
    child.events.storage({ key: child.window.AntsSiteTheme.STORAGE_KEY, newValue: null });
    assert.equal(child.root.theme, root.dataset.theme);
  });
}

test('desktop messages require the embedded viewer parent and a known skin', () => {
  for (const route of ['play?replay=x&embed=1', 'play?join=x&embed=1', 'play?replay=x', 'admin?embed=1']) {
    const { window, events, root } = player('https://game.example/' + route + '#theme=amber-anthill');
    const initial = root.theme;
    const send = (source, origin, theme) => events.message({ source, origin, data: { type: 'ants-theme', theme } });
    send({}, 'file://', 'royal-sapphire');
    send(window.parent, 'https://other.example', 'royal-sapphire');
    send(window.parent, 'file://', 'unknown');
    assert.equal(root.theme, initial);
    send(window.parent, 'file://', 'royal-sapphire');
    assert.equal(root.theme, route === 'play?replay=x&embed=1' ? 'royal-sapphire' : initial);
  }
});

test('history inputs and detail metadata share the non-default hub palette', () => {
  const css = read('../renderer/themes.css');
  assert.match(css, /:not\(\[data-theme="colony-obsidian"\]\) #viewHistory\s*\{\s*--text-muted: var\(--text-dim\)/);
  assert.match(css, /#viewHistory :is\(\s*\.history-search-input, \.history-select,[^{}]*\{\s*background: var\(--input-bg\)/);
  assert.match(read('../renderer/match_detail.css'), /\.md-id-chip\s*\{[^}]*color: var\(--text-muted\)[^}]*background: var\(--input-bg\)/);
});
