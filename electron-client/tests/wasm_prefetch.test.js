'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const wp = require('../renderer/wasm_prefetch');

const SAMPLE_PLAY_HTML = `<!doctype html><html><head></head>
<body data-build-ver="20261228" data-data-size="19000000" data-asset-origin="" data-data-hash="deadbeef" data-wasm-hash="01234567" data-js-hash="abcdef01">
</body></html>`;

test('parsePlayBodyAttrs extracts valid 8-hex hashed asset URLs', () => {
  const parsed = wp.parsePlayBodyAttrs(SAMPLE_PLAY_HTML);
  assert.ok(parsed);
  assert.equal(parsed.key, 'abcdef01:01234567:deadbeef');
  assert.deepEqual(parsed.urls, [
    '/assets/abcdef01/index.js',
    '/assets/01234567/index.wasm',
    '/assets/deadbeef/index.data',
  ]);
});

test('parsePlayBodyAttrs rejects unstamped placeholders', () => {
  const raw = '<body data-data-hash="@@DATA_HASH@@" data-wasm-hash="@@WASM_HASH@@" data-js-hash="@@JS_HASH@@">';
  assert.equal(wp.parsePlayBodyAttrs(raw), null);
});

test('shouldPrefetch skips Electron desktop and saveData / 2g connections', () => {
  const fn = () => {};
  assert.equal(wp.shouldPrefetch({ fetch: fn, antsApp: {} }), false);
  assert.equal(wp.shouldPrefetch({ fetch: fn, navigator: { connection: { saveData: true } } }), false);
  assert.equal(wp.shouldPrefetch({ fetch: fn, navigator: { connection: { effectiveType: '2g' } } }), false);
  assert.equal(wp.shouldPrefetch({ fetch: fn, navigator: { connection: { effectiveType: '4g', saveData: false } } }), true);
});

test('prefetchGameAssets warms js, wasm, and data sequentially and skips duplicates', async () => {
  const calls = [];
  const store = new Map();
  const storage = {
    getItem: (k) => (store.has(k) ? store.get(k) : null),
    setItem: (k, v) => store.set(k, v),
  };
  const fakeFetch = async (url) => {
    calls.push(url);
    if (url === '/play') {
      return { ok: true, text: async () => SAMPLE_PLAY_HTML };
    }
    return { ok: true, arrayBuffer: async () => new ArrayBuffer(8) };
  };

  const first = await wp.prefetchGameAssets({ env: { fetch: fakeFetch }, fetch: fakeFetch, storage });
  assert.equal(first.status, 'prefetched');
  assert.deepEqual(calls, [
    '/play',
    '/assets/abcdef01/index.js',
    '/assets/01234567/index.wasm',
    '/assets/deadbeef/index.data',
  ]);

  const second = await wp.prefetchGameAssets({ env: { fetch: fakeFetch }, fetch: fakeFetch, storage });
  assert.equal(second.status, 'cached');
  assert.equal(calls.length, 5); // only re-checked /play, zero re-downloads of heavy assets
});

test('prefetchGameAssets aborts cleanly when signal is aborted', async () => {
  const ac = new AbortController();
  const calls = [];
  const fakeFetch = async (url) => {
    calls.push(url);
    if (url === '/play') {
      return { ok: true, text: async () => SAMPLE_PLAY_HTML };
    }
    ac.abort();
    return { ok: true, arrayBuffer: async () => new ArrayBuffer(4) };
  };

  const res = await wp.prefetchGameAssets({
    env: { fetch: fakeFetch },
    fetch: fakeFetch,
    storage: null,
    signal: ac.signal,
  });
  assert.equal(res.status, 'aborted');
  assert.deepEqual(calls, ['/play', '/assets/abcdef01/index.js']);
});
