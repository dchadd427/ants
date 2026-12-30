'use strict';

// Issue #714: Silently prefetch the hashed WebAssembly game bundle while the
// player sits idle in the web lobby so clicking Start Match launches almost
// immediately without waiting on a cold first-pass download.
(function (root, factory) {
  if (typeof module === 'object' && module.exports) {
    module.exports = factory();
  } else {
    const api = factory();
    root.AntsWasmPrefetch = api;
    api.scheduleAutoPrefetch(root);
  }
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
  const HEX8_RE = /^[0-9a-f]{8}$/;
  const STORAGE_KEY = 'ants_wasm_prefetched_v1';

  function parsePlayBodyAttrs(html) {
    if (typeof html !== 'string' || !html) return null;
    const bodyMatch = html.match(/<body\b[^>]*>/i);
    if (!bodyMatch) return null;
    const attrSrc = bodyMatch[0].replace(/^<body\b/i, '').replace(/>$/, '');
    const attrs = Object.create(null);
    // Support double-quoted, single-quoted, unquoted, and empty unquoted
    // minified attributes (e.g. `data-asset-origin= data-build-ver=123`)
    // without bleeding into the following attribute.
    const attrRe = /([^\s"'=<>`/]+)(?:\s*=(?:\s*"([^"]*)"|\s*'([^']*)'|([^\s"'=<>`]*)))?/g;
    let m;
    while ((m = attrRe.exec(attrSrc)) !== null) {
      const key = m[1].toLowerCase();
      if (!(key in attrs)) {
        const val = m[2] !== undefined ? m[2] : m[3] !== undefined ? m[3] : m[4];
        attrs[key] = (val || '').trim();
      }
    }
    const readAttr = (name) => attrs[name.toLowerCase()] || '';
    const jsHash = readAttr('data-js-hash');
    const wasmHash = readAttr('data-wasm-hash');
    const dataHash = readAttr('data-data-hash');
    const assetOrigin = readAttr('data-asset-origin').replace(/\/+$/, '');
    if (!HEX8_RE.test(jsHash) || !HEX8_RE.test(wasmHash) || !HEX8_RE.test(dataHash)) {
      return null;
    }
    return {
      assetOrigin,
      jsHash,
      wasmHash,
      dataHash,
      key: jsHash + ':' + wasmHash + ':' + dataHash,
      urls: [
        assetOrigin + '/assets/' + jsHash + '/index.js',
        assetOrigin + '/assets/' + wasmHash + '/index.wasm',
        assetOrigin + '/assets/' + dataHash + '/index.data',
      ],
    };
  }

  function shouldPrefetch(env) {
    if (!env) return false;
    // Desktop Electron launches the native executable and never loads WASM.
    if (env.antsApp || env.isElectron) return false;
    const conn = env.navigator && env.navigator.connection;
    if (conn) {
      if (conn.saveData) return false;
      const eff = String(conn.effectiveType || '').toLowerCase();
      if (eff === 'slow-2g' || eff === '2g') return false;
    }
    return typeof env.fetch === 'function';
  }

  async function prefetchGameAssets(opts) {
    const o = opts || {};
    const env = o.env || (typeof globalThis !== 'undefined' ? globalThis : null);
    if (!shouldPrefetch(env)) return { status: 'skipped', reason: 'env' };

    const fetchFn = o.fetch || env.fetch.bind(env);
    const storage = o.storage !== undefined ? o.storage : (env.sessionStorage || null);
    const playUrl = o.playUrl || '/play';
    const signal = o.signal;

    let html;
    try {
      const resp = await fetchFn(playUrl, {
        credentials: 'same-origin',
        cache: 'no-cache',
        priority: 'low',
        signal,
      });
      if (!resp || !resp.ok) return { status: 'skipped', reason: 'play-http' };
      html = await resp.text();
    } catch (err) {
      if (signal && signal.aborted) return { status: 'aborted' };
      return { status: 'skipped', reason: 'play-error' };
    }

    const parsed = parsePlayBodyAttrs(html);
    if (!parsed) return { status: 'skipped', reason: 'unhashed' };

    try {
      if (storage && storage.getItem(STORAGE_KEY) === parsed.key) {
        return { status: 'cached', key: parsed.key, urls: parsed.urls };
      }
    } catch (_) { /* ignore storage access errors */ }

    const fetched = [];
    for (const url of parsed.urls) {
      if (signal && signal.aborted) return { status: 'aborted', fetched };
      try {
        const res = await fetchFn(url, {
          credentials: parsed.assetOrigin ? 'omit' : 'same-origin',
          cache: 'force-cache',
          priority: 'low',
          signal,
        });
        if (!res || !res.ok) return { status: 'partial', fetched };
        // Drain body so the browser writes the complete resource into HTTP cache.
        if (typeof res.arrayBuffer === 'function') {
          await res.arrayBuffer();
        } else if (typeof res.text === 'function') {
          await res.text();
        }
        fetched.push(url);
      } catch (err) {
        if (signal && signal.aborted) return { status: 'aborted', fetched };
        return { status: 'partial', fetched };
      }
    }

    try {
      if (storage) storage.setItem(STORAGE_KEY, parsed.key);
    } catch (_) { /* ignore storage access errors */ }

    return { status: 'prefetched', key: parsed.key, urls: fetched };
  }

  function scheduleAutoPrefetch(win) {
    if (!win || !win.document || !shouldPrefetch(win)) return;
    if (win.__antsWasmPrefetchScheduled) return;
    win.__antsWasmPrefetchScheduled = true;

    const controller = typeof win.AbortController === 'function' ? new win.AbortController() : null;
    const cancel = () => {
      try { if (controller) controller.abort(); } catch (_) {}
    };
    win.addEventListener('pagehide', cancel, { once: true });
    win.addEventListener('beforeunload', cancel, { once: true });

    const kick = () => {
      if (win.document.visibilityState === 'hidden') return;
      void prefetchGameAssets({ env: win, signal: controller ? controller.signal : undefined });
    };
    const arm = () => {
      if (typeof win.requestIdleCallback === 'function') {
        win.requestIdleCallback(kick, { timeout: 4000 });
      } else {
        win.setTimeout(kick, 2500);
      }
    };

    if (win.document.readyState === 'complete') {
      win.setTimeout(arm, 1500);
    } else {
      win.addEventListener('load', () => win.setTimeout(arm, 1500), { once: true });
    }
  }

  return {
    STORAGE_KEY,
    parsePlayBodyAttrs,
    shouldPrefetch,
    prefetchGameAssets,
    scheduleAutoPrefetch,
  };
});
