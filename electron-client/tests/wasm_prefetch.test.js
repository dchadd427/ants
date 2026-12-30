'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const wp = require('../renderer/wasm_prefetch');

const SAMPLE_PLAY_HTML = `<!doctype html><html><head></head>
<body data-build-ver="20261228" data-data-size="19000000" data-asset-origin="" data-data-hash="deadbeef" data-wasm-hash="01234567" data-js-hash="abcdef01">
</body></html>`;

const MINIFIED_UNQUOTED_PLAY_HTML =
  '<!doctype html><html><head></head>' +
  '<body data-asset-origin= data-build-ver=1798609887 data-data-hash=1c9899a7 data-data-size=52691976 data-js-hash=0028fc70 data-wasm-hash=09bd2ea7>' +
  '</body></html>';

test('parsePlayBodyAttrs extracts valid 8-hex hashed asset URLs', () => {
  const parsed = wp.parsePlayBodyAttrs(SAMPLE_PLAY_HTML);
  assert.ok(parsed);
  assert.equal(parsed.assetOrigin, '');
  assert.equal(parsed.key, 'abcdef01:01234567:deadbeef');
  assert.deepEqual(parsed.urls, [
    '/assets/abcdef01/index.js',
    '/assets/01234567/index.wasm',
    '/assets/deadbeef/index.data',
  ]);
});

test('parsePlayBodyAttrs parses minified unquoted body attributes with empty data-asset-origin', () => {
  const parsed = wp.parsePlayBodyAttrs(MINIFIED_UNQUOTED_PLAY_HTML);
  assert.ok(parsed);
  assert.equal(parsed.assetOrigin, '');
  assert.equal(parsed.jsHash, '0028fc70');
  assert.equal(parsed.wasmHash, '09bd2ea7');
  assert.equal(parsed.dataHash, '1c9899a7');
  assert.equal(parsed.key, '0028fc70:09bd2ea7:1c9899a7');
  assert.deepEqual(parsed.urls, [
    '/assets/0028fc70/index.js',
    '/assets/09bd2ea7/index.wasm',
    '/assets/1c9899a7/index.data',
  ]);
});

test('parsePlayBodyAttrs parses unquoted populated data-asset-origin and trailing empty attr', () => {
  const populated =
    '<body data-asset-origin=https://cdn.example.com/ data-build-ver=1798609887 ' +
    'data-data-hash=1c9899a7 data-js-hash=0028fc70 data-wasm-hash=09bd2ea7>';
  const parsed = wp.parsePlayBodyAttrs(populated);
  assert.ok(parsed);
  assert.equal(parsed.assetOrigin, 'https://cdn.example.com');
  assert.deepEqual(parsed.urls, [
    'https://cdn.example.com/assets/0028fc70/index.js',
    'https://cdn.example.com/assets/09bd2ea7/index.wasm',
    'https://cdn.example.com/assets/1c9899a7/index.data',
  ]);

  const trailingEmpty =
    '<body data-js-hash=0028fc70 data-wasm-hash=09bd2ea7 data-data-hash=1c9899a7 data-asset-origin=>';
  const parsedEmpty = wp.parsePlayBodyAttrs(trailingEmpty);
  assert.ok(parsedEmpty);
  assert.equal(parsedEmpty.assetOrigin, '');
  assert.deepEqual(parsedEmpty.urls, [
    '/assets/0028fc70/index.js',
    '/assets/09bd2ea7/index.wasm',
    '/assets/1c9899a7/index.data',
  ]);
});

test('parsePlayBodyAttrs parses single-quoted and double-quoted attributes', () => {
  const singleQuoted =
    "<body data-asset-origin='https://cdn.example.com/' data-js-hash='0028fc70' " +
    "data-wasm-hash='09bd2ea7' data-data-hash='1c9899a7'>";
  const parsedSingle = wp.parsePlayBodyAttrs(singleQuoted);
  assert.ok(parsedSingle);
  assert.equal(parsedSingle.assetOrigin, 'https://cdn.example.com');
  assert.deepEqual(parsedSingle.urls, [
    'https://cdn.example.com/assets/0028fc70/index.js',
    'https://cdn.example.com/assets/09bd2ea7/index.wasm',
    'https://cdn.example.com/assets/1c9899a7/index.data',
  ]);

  const mixedQuoted =
    '<body data-asset-origin = "https://cdn.example.com/" data-js-hash = \'0028fc70\' ' +
    'data-wasm-hash="09bd2ea7" data-data-hash=1c9899a7>';
  const parsedMixed = wp.parsePlayBodyAttrs(mixedQuoted);
  assert.ok(parsedMixed);
  assert.equal(parsedMixed.assetOrigin, 'https://cdn.example.com');
  assert.equal(parsedMixed.key, '0028fc70:09bd2ea7:1c9899a7');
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

test('prefetchGameAssets fetches hashed bundle from minified unquoted /play HTML', async () => {
  const calls = [];
  const fakeFetch = async (url, init) => {
    calls.push({ url, credentials: init && init.credentials });
    if (url === '/play') {
      return { ok: true, text: async () => MINIFIED_UNQUOTED_PLAY_HTML };
    }
    return { ok: true, arrayBuffer: async () => new ArrayBuffer(8) };
  };

  const res = await wp.prefetchGameAssets({
    env: { fetch: fakeFetch },
    fetch: fakeFetch,
    storage: null,
  });
  assert.equal(res.status, 'prefetched');
  assert.equal(res.key, '0028fc70:09bd2ea7:1c9899a7');
  assert.deepEqual(res.urls, [
    '/assets/0028fc70/index.js',
    '/assets/09bd2ea7/index.wasm',
    '/assets/1c9899a7/index.data',
  ]);
  assert.deepEqual(calls, [
    { url: '/play', credentials: 'same-origin' },
    { url: '/assets/0028fc70/index.js', credentials: 'same-origin' },
    { url: '/assets/09bd2ea7/index.wasm', credentials: 'same-origin' },
    { url: '/assets/1c9899a7/index.data', credentials: 'same-origin' },
  ]);
});
