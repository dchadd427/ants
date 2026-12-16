#!/usr/bin/env python3
"""Tests for content-hashed immutable WebAssembly game assets and optional ANTS_ASSET_ORIGIN.

Covers:
  - tools/hash_game_assets.py: strict origin validation, independent per-file SHA-256[:8]
    hashing, hardlink/copy emission (+ .gz), --no-emit mode, and HTML placeholder stamping
  - web/shell.html & web/player_boot.js: ANTS_PAGE.sanitizeAssetOrigin, sanitizeAssetHash,
    assetUrl (same-origin hashed, cross-origin CDN hashed, unhashed dev fallback),
    getPreloadedPackage path matching, and crossOrigin='anonymous' / credentials handling
  - docker/nginx.conf: immutable /assets/<sha8>/index.{data,wasm,js} location routing,
    headers (Cache-Control, CORP, CORS, Vary, MIME types, HSTS, COOP, COEP, nosniff),
    and live nginx verification when nginx is installed
  - docker/web-log.sh: runtime ANTS_ASSET_ORIGIN & ANTS_ASSET_ALLOW_ORIGIN validation,
    fail-closed injection rejection, CSP pinning, runtime HTML stamping, and zero-op default
  - Dockerfile & build_web.sh wiring
"""
import gzip
import hashlib
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools"))

import hash_game_assets as hga  # noqa: E402
import test_nginx_clean_urls as clean_urls  # noqa: E402
import test_nginx_headers as H  # noqa: E402
import test_nginx_stats as stats  # noqa: E402

CONF_RAW = stats.read("docker", "nginx.conf")
CONF = stats.strip_comments(CONF_RAW)
WEB_LOG_SH = os.path.join(REPO, "docker", "web-log.sh")


class HashGameAssetsToolTests(unittest.TestCase):
    def test_validate_asset_origin_accepts_valid_origins(self):
        valid = [
            "",
            "https://assets.playants.org",
            "http://assets.playants.org",
            "https://assets.playants.org:8443",
            "http://localhost:8080",
            "http://127.0.0.1:19980",
            "https://[2001:db8::1]",
            "https://[2001:db8::1]:8443",
            "http://a.b.c-1.example",
        ]
        for origin in valid:
            with self.subTest(origin=origin):
                self.assertEqual(hga.validate_asset_origin(origin), origin)

    def test_validate_asset_origin_rejects_invalid_and_injected_values(self):
        invalid = [
            "https://assets.playants.org/",
            "https://assets.playants.org/assets",
            "https://assets.playants.org?x=1",
            "https://assets.playants.org#frag",
            "https://user@assets.playants.org",
            "https://assets.playants.org; evil",
            "https://assets.playants.org' evil",
            'https://assets.playants.org" evil',
            "https://assets.playants.org\nevil",
            "https://assets.playants.org ",
            " https://assets.playants.org",
            "ftp://assets.playants.org",
            "javascript:alert(1)",
            "HTTPS://assets.playants.org",
            "//assets.playants.org",
            "assets.playants.org",
            "https://",
            "https://assets.playants.org:0",
            "https://assets.playants.org:65536",
            "https://assets.playants.org:080",
            "https://999.0.0.1",
            "https://01.2.3.4",
            "https://1.2.3",
            "https://-bad.example",
            "https://bad-.example",
            "https://a..b.example",
            "https://bad_host.example",
            "https://[not-ipv6]",
        ]
        for bad in invalid:
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    hga.validate_asset_origin(bad)

    def test_emit_and_stamp_per_file_hashes_and_gz(self):
        with tempfile.TemporaryDirectory(prefix="ants_hash_") as tmp:
            payloads = {
                "index.data": b"DATA-BUNDLE-V1" * 100,
                "index.wasm": b"\x00asm\x01\x00\x00\x00WASM-V1",
                "index.js": b"console.log('ants v1');",
            }
            for name, content in payloads.items():
                p = os.path.join(tmp, name)
                with open(p, "wb") as f:
                    f.write(content)
                with open(p + ".gz", "wb") as f:
                    f.write(gzip.compress(content))
            html = os.path.join(tmp, "index.html")
            with open(html, "w", encoding="utf-8") as f:
                f.write(
                    '<body data-asset-origin="@@ASSET_ORIGIN@@" '
                    'data-data-hash="@@DATA_HASH@@" '
                    'data-wasm-hash="@@WASM_HASH@@" '
                    'data-js-hash="@@JS_HASH@@"></body>\n'
                )

            rc = hga.main(["--dir", tmp, "--html", html, "--asset-origin", "https://assets.playants.org"])
            self.assertEqual(rc, 0)

            expected = {
                "data": hashlib.sha256(payloads["index.data"]).hexdigest()[:8],
                "wasm": hashlib.sha256(payloads["index.wasm"]).hexdigest()[:8],
                "js": hashlib.sha256(payloads["index.js"]).hexdigest()[:8],
            }
            for key, name in (("data", "index.data"), ("wasm", "index.wasm"), ("js", "index.js")):
                hashed_path = os.path.join(tmp, "assets", expected[key], name)
                self.assertTrue(os.path.isfile(hashed_path), hashed_path)
                self.assertTrue(os.path.isfile(hashed_path + ".gz"), hashed_path + ".gz")
                with open(hashed_path, "rb") as f:
                    self.assertEqual(f.read(), payloads[name])
                # Original /index.* stays intact for backward compatibility
                self.assertTrue(os.path.isfile(os.path.join(tmp, name)))

            with open(html, encoding="utf-8") as f:
                stamped = f.read()
            self.assertIn('data-asset-origin="https://assets.playants.org"', stamped)
            self.assertIn(f'data-data-hash="{expected["data"]}"', stamped)
            self.assertIn(f'data-wasm-hash="{expected["wasm"]}"', stamped)
            self.assertIn(f'data-js-hash="{expected["js"]}"', stamped)
            self.assertNotIn("@@", stamped)

            # Updating index.wasm must NOT change index.data's hash
            with open(os.path.join(tmp, "index.wasm"), "wb") as f:
                f.write(b"\x00asm\x01\x00\x00\x00WASM-V2")
            new_hashes = hga.compute_hashes(tmp)
            self.assertEqual(new_hashes["data"], expected["data"])
            self.assertNotEqual(new_hashes["wasm"], expected["wasm"])

    def test_no_emit_stamps_html_without_creating_assets_dir(self):
        with tempfile.TemporaryDirectory(prefix="ants_noemit_") as tmp:
            for name in ("index.data", "index.wasm", "index.js"):
                with open(os.path.join(tmp, name), "wb") as f:
                    f.write(name.encode("ascii"))
            html = os.path.join(tmp, "index.html")
            with open(html, "w", encoding="utf-8") as f:
                f.write('<body data-asset-origin="@@ASSET_ORIGIN@@" data-data-hash="@@DATA_HASH@@" data-wasm-hash="@@WASM_HASH@@" data-js-hash="@@JS_HASH@@">')
            rc = hga.main(["--dir", tmp, "--html", html, "--no-emit"])
            self.assertEqual(rc, 0)
            self.assertFalse(os.path.exists(os.path.join(tmp, "assets")))
            with open(html, encoding="utf-8") as f:
                stamped = f.read()
            self.assertIn('data-asset-origin=""', stamped)
            self.assertNotIn("@@", stamped)

    def test_cli_rejects_bad_asset_origin(self):
        with tempfile.TemporaryDirectory(prefix="ants_bad_") as tmp:
            for name in ("index.data", "index.wasm", "index.js"):
                with open(os.path.join(tmp, name), "wb") as f:
                    f.write(b"x")
            rc = hga.main(["--dir", tmp, "--asset-origin", "https://assets.playants.org/"])
            self.assertEqual(rc, 2)


class PlayerBootAssetUrlTests(unittest.TestCase):
    def test_shell_html_has_asset_origin_and_hash_attributes(self):
        shell = stats.read("web", "shell.html")
        self.assertIn('data-asset-origin="@@ASSET_ORIGIN@@"', shell)
        self.assertIn('data-data-hash="@@DATA_HASH@@"', shell)
        self.assertIn('data-wasm-hash="@@WASM_HASH@@"', shell)
        self.assertIn('data-js-hash="@@JS_HASH@@"', shell)

    def test_player_boot_crossorigin_and_preloaded_package_matching(self):
        boot = stats.read("web", "player_boot.js")
        self.assertIn("s.crossOrigin = 'anonymous'", boot)
        self.assertIn("link.crossOrigin = 'anonymous'", boot)
        self.assertIn("credentials: crossOrigin ? 'omit' : 'same-origin'", boot)
        self.assertIn("credentials: isCrossOriginUrl(url) ? 'omit' : 'same-origin'", boot)
        self.assertIn("var SCRIPT_URL = Module.locateFile('index.js', '');", boot)
        self.assertIn("/(?:^|\\/)index\\.data(?:\\?|$)/.test(String(name))", boot)

    @unittest.skipUnless(shutil.which("node"), "node is not installed")
    def test_ants_page_asset_helpers_in_node(self):
        boot = stats.read("web", "player_boot.js")
        shapes_path = os.path.join(REPO, "web", "shapes.js")
        start = boot.index("// ANTS_PAGE_BEGIN")
        end = boot.index("var ANTS_ARGS =", start)
        harness = (
            "var AntsShapes = require(%s);\n" % json.dumps(shapes_path)
            + "var window = globalThis;\n"
            + "var document = { body: { dataset: {} } };\n"
            + "var _bodyDs = {};\n"
            + "var AntsNameLetters = { wireOnly: function (s) { return s; } };\n"
            + boot[start:end]
            + r"""
const assert = require('assert');
const P = ANTS_PAGE;
// sanitizeAssetOrigin
assert.strictEqual(P.sanitizeAssetOrigin(''), '');
assert.strictEqual(P.sanitizeAssetOrigin('@@ASSET_ORIGIN@@'), '');
assert.strictEqual(P.sanitizeAssetOrigin('https://assets.playants.org'), 'https://assets.playants.org');
assert.strictEqual(P.sanitizeAssetOrigin('http://localhost:8080'), 'http://localhost:8080');
assert.strictEqual(P.sanitizeAssetOrigin('https://assets.playants.org/'), '');
assert.strictEqual(P.sanitizeAssetOrigin('https://assets.playants.org/sub'), '');
assert.strictEqual(P.sanitizeAssetOrigin('https://assets.playants.org?x=1'), '');
assert.strictEqual(P.sanitizeAssetOrigin('https://assets.playants.org;evil'), '');
assert.strictEqual(P.sanitizeAssetOrigin('javascript:alert(1)'), '');
assert.strictEqual(P.sanitizeAssetOrigin('https://999.0.0.1'), '');
assert.strictEqual(P.sanitizeAssetOrigin('https://127.0.0.1:8443'), 'https://127.0.0.1:8443');

// sanitizeAssetHash
assert.strictEqual(P.sanitizeAssetHash('DEADBEEF'), 'deadbeef');
assert.strictEqual(P.sanitizeAssetHash('01234567'), '01234567');
assert.strictEqual(P.sanitizeAssetHash('@@DATA_HASH@@'), '');
assert.strictEqual(P.sanitizeAssetHash('1234567'), '');
assert.strictEqual(P.sanitizeAssetHash('123456789'), '');
assert.strictEqual(P.sanitizeAssetHash('zzzzzzzz'), '');

// assetUrl: same-origin hashed (default when ANTS_ASSET_ORIGIN is unset)
const hashes = { data: 'aaaa1111', wasm: 'bbbb2222', js: 'cccc3333' };
assert.strictEqual(P.assetUrl('index.data', '', hashes, '', '999'), '/assets/aaaa1111/index.data');
assert.strictEqual(P.assetUrl('index.wasm', '', hashes, '', '999'), '/assets/bbbb2222/index.wasm');
assert.strictEqual(P.assetUrl('index.js', '', hashes, '', '999'), '/assets/cccc3333/index.js');

// assetUrl: cross-origin CDN hashed (when ANTS_ASSET_ORIGIN is set)
assert.strictEqual(
  P.assetUrl('index.data', '', hashes, 'https://assets.playants.org', '999'),
  'https://assets.playants.org/assets/aaaa1111/index.data'
);
assert.strictEqual(
  P.assetUrl('index.wasm', '/prefix/', hashes, 'https://assets.playants.org', '999'),
  'https://assets.playants.org/assets/bbbb2222/index.wasm'
);
assert.strictEqual(
  P.assetUrl('index.js', '', hashes, 'https://assets.playants.org', '999'),
  'https://assets.playants.org/assets/cccc3333/index.js'
);

// assetUrl: unhashed dev fallback keeps ?v=<buildVer>
assert.strictEqual(P.assetUrl('index.data', '', {}, '', '12345'), 'index.data?v=12345');
assert.strictEqual(P.assetUrl('index.wasm', '', {}, 'https://assets.playants.org', '12345'), 'index.wasm?v=12345');
assert.strictEqual(P.assetUrl('index.js', '', {}, '', '12345'), 'index.js?v=12345');
assert.strictEqual(P.assetUrl('other.bin', '/p/', hashes, 'https://assets.playants.org', '12345'), '/p/other.bin');

// getPreloadedPackage pattern matches plain, query-busted, same-origin hashed, and CDN hashed paths
const pat = /(?:^|\/)index\.data(?:\?|$)/;
assert.strictEqual(pat.test('index.data'), true);
assert.strictEqual(pat.test('index.data?v=12345'), true);
assert.strictEqual(pat.test('/assets/aaaa1111/index.data'), true);
assert.strictEqual(pat.test('https://assets.playants.org/assets/aaaa1111/index.data'), true);
assert.strictEqual(pat.test('/assets/aaaa1111/index.wasm'), false);
assert.strictEqual(pat.test('notindex.data'), false);

// declaredStreamLength (Issue #198): never compare decompressed stream length against compressed/cross-origin Content-Length
assert.strictEqual(P.declaredStreamLength('24248449', null, true, 47857140), 0);
assert.strictEqual(P.declaredStreamLength('47857140', null, true, 47857140), 0);
assert.strictEqual(P.declaredStreamLength('24248449', 'gzip', false, 47857140), 0);
assert.strictEqual(P.declaredStreamLength('24248449', null, false, 47857140), 0);
assert.strictEqual(P.declaredStreamLength('47857140', null, false, 47857140), 47857140);
assert.strictEqual(P.declaredStreamLength('47857140', '', false, 0), 47857140);
assert.strictEqual(P.declaredStreamLength('0', null, false, 0), 0);
assert.strictEqual(P.declaredStreamLength('-5', null, false, 0), 0);
assert.strictEqual(P.declaredStreamLength('abc', null, false, 0), 0);
assert.strictEqual(P.badDownload('application/octet-stream', 47857140, 47857140), null);
assert.ok(P.badDownload('application/octet-stream', 24248449, 47857140));
console.log('OK');
"""
        )
        done = subprocess.run([shutil.which("node")], input=harness, capture_output=True, text=True, timeout=30)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertEqual(done.stdout.strip(), "OK")

    def test_cross_origin_gzipped_stream_and_same_origin_fallback(self):
        if not shutil.which("node"):
            self.skipTest("node is not installed")
        player_boot = stats.read("web", "player_boot.js")
        shapes_path = os.path.join(REPO, "web", "shapes.js")
        start = player_boot.index("// ANTS_PAGE_BEGIN")
        end = player_boot.index("var ANTS_ARGS =", start)
        match = re.search(r"(window\.antsStartDataDownload\s*=\s*function\s*\(\)\s*\{.*?\n\};)", player_boot, re.S)
        self.assertIsNotNone(match, "window.antsStartDataDownload not found in web/player_boot.js")
        harness = (
            "const assert = require('assert');\n"
            "const vm = require('vm');\n"
            + "var AntsShapes = require(%s);\n" % json.dumps(shapes_path)
            + "var window = globalThis;\n"
            + "var document = { body: { dataset: {} } };\n"
            + "var _bodyDs = {};\n"
            + "var AntsNameLetters = { wireOnly: function (s) { return s; } };\n"
            + player_boot[start:end]
            + "\nconst START_SRC = "
            + json.dumps(match.group(1))
            + ";\n"
            + """
async function runCase({ expectedSize, fetchImpl, failFirstScript }) {
  const appendedScripts = [];
  const fetchCalls = [];
  let downloadError = null;
  const ctx = {
    ANTS_PAGE,
    ANTS_ASSET_ORIGIN: 'https://assets.playants.org',
    ANTS_ASSET_HASHES: { data: 'aaaa1111', wasm: 'bbbb2222', js: 'cccc3333' },
    ANTS_BUILD_VER: '999',
    ANTS_DATA_SIZE: expectedSize,
    ANTS_REPLAY_MODE: false,
    ANTS_TEST: null,
    ANTS_LOCAL_FILE: '',
    ANTS_NAME_GATE: { pending: () => false, when: (fn) => fn() },
    isReadyToPlay: false,
    antsDataPackage: null,
    progressContainer: { style: {} },
    progressFill: { style: {} },
    statusElement: { textContent: '' },
    showDownloadError: (err, kind) => { downloadError = { message: String(err && err.message || err), kind }; },
    Module: {
      locateFile: (p, prefix) => ANTS_PAGE.assetUrl(p, prefix, { data: 'aaaa1111', wasm: 'bbbb2222', js: 'cccc3333' }, 'https://assets.playants.org', '999'),
    },
    document: {
      head: { appendChild: () => {} },
      body: {
        appendChild: (el) => {
          appendedScripts.push({ src: el.src, crossOrigin: el.crossOrigin || '' });
          if (failFirstScript && appendedScripts.length === 1 && typeof el.onerror === 'function') {
            el.onerror();
          }
        },
      },
      createElement: (tag) => {
        const el = { tag, attrs: {}, setAttribute(k, v) { this.attrs[k] = v; this[k] = v; } };
        return el;
      },
    },
    console: { warn: () => {}, error: () => {} },
    setTimeout: (fn, ms) => {
      if (ms <= 5000) return setTimeout(fn, 1);
      return 0;
    },
    clearTimeout: () => {},
    Promise,
    Uint8Array,
    Error,
    Math,
    String,
    parseInt,
    fetch: (url, opts) => {
      fetchCalls.push({ url, opts });
      return fetchImpl(url, opts, fetchCalls.length);
    },
  };
  ctx.window = ctx;
  ctx.window.location = { origin: 'https://play.playants.org' };
  ctx.window.localStorage = { getItem: () => null, setItem: () => {} };
  vm.runInNewContext(START_SRC, ctx);
  ctx.window.antsStartDataDownload();
  await new Promise((r) => setTimeout(r, 80));
  return { ctx, fetchCalls, appendedScripts, downloadError };
}

function makeStreamResponse(totalBytes, contentLengthHeader, contentEncodingHeader) {
  const half = Math.floor(totalBytes / 2);
  const chunks = [new Uint8Array(half), new Uint8Array(totalBytes - half)];
  let idx = 0;
  return Promise.resolve({
    ok: true,
    status: 200,
    headers: {
      get: (k) => {
        const lk = k.toLowerCase();
        if (lk === 'content-type') return 'application/octet-stream';
        if (lk === 'content-length') return contentLengthHeader;
        if (lk === 'content-encoding') return contentEncodingHeader;
        return null;
      },
    },
    body: {
      getReader: () => ({
        read: () => {
          if (idx < chunks.length) return Promise.resolve({ done: false, value: chunks[idx++] });
          return Promise.resolve({ done: true });
        },
      }),
    },
  });
}

(async () => {
  // 1. Cross-origin gzipped response with hidden Content-Encoding (null) and compressed Content-Length succeeds
  const ok = await runCase({
    expectedSize: 4096,
    fetchImpl: (url) => {
      if (url.endsWith('index.wasm')) return Promise.resolve({ arrayBuffer: () => Promise.resolve(new ArrayBuffer(4)) });
      return makeStreamResponse(4096, '1900', null);
    },
  });
  assert.strictEqual(ok.downloadError, null, 'cross-origin gzipped response must not fail early-end check');
  assert.ok(ok.ctx.antsDataPackage && ok.ctx.antsDataPackage.byteLength === 4096);
  assert.strictEqual(ok.appendedScripts.length, 1);
  assert.strictEqual(ok.appendedScripts[0].src, 'https://assets.playants.org/assets/cccc3333/index.js');
  assert.strictEqual(ok.appendedScripts[0].crossOrigin, 'anonymous');

  // 2. Truncated cross-origin stream is STILL rejected by badDownload
  const trunc = await runCase({
    expectedSize: 4096,
    fetchImpl: (url) => {
      if (url.endsWith('index.wasm')) return Promise.resolve({ arrayBuffer: () => Promise.resolve(new ArrayBuffer(4)) });
      return makeStreamResponse(3000, '1900', null);
    },
  });
  assert.ok(trunc.downloadError && /3000 bytes/.test(trunc.downloadError.message), 'truncated cross-origin download must be rejected');

  // 3. Same-origin fallback activates on attempt >= 2 when cross-origin CDN fails, AND script falls back once on onerror
  let dataAttempts = 0;
  const fallback = await runCase({
    expectedSize: 4096,
    failFirstScript: true,
    fetchImpl: (url, opts) => {
      if (url.endsWith('index.wasm')) return Promise.resolve({ arrayBuffer: () => Promise.resolve(new ArrayBuffer(4)) });
      dataAttempts++;
      if (url.startsWith('https://assets.playants.org/')) {
        return Promise.reject(new Error('CDN unreachable'));
      }
      assert.strictEqual(url, '/assets/aaaa1111/index.data');
      assert.strictEqual(opts.credentials, 'same-origin');
      return makeStreamResponse(4096, '4096', null);
    },
  });
  assert.strictEqual(fallback.downloadError, null, 'same-origin fallback must recover from CDN failure');
  assert.strictEqual(dataAttempts, 3, 'two cross-origin attempts then same-origin fallback on attempt 2');
  assert.deepStrictEqual(fallback.appendedScripts, [
    { src: 'https://assets.playants.org/assets/cccc3333/index.js', crossOrigin: 'anonymous' },
    { src: '/assets/cccc3333/index.js', crossOrigin: '' },
  ]);
  console.log('OK');
})().catch((e) => { console.error(e); process.exit(1); });
"""
        )
        done = subprocess.run([shutil.which("node")], input=harness, capture_output=True, text=True, timeout=30)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertEqual(done.stdout.strip(), "OK")


class NginxImmutableAssetConfigTests(unittest.TestCase):
    LOC_PATTERN = '"^/assets/[0-9a-f]{8}/index\\.(?:data|wasm|js)\\z"'

    def test_immutable_location_routing_and_directives(self):
        block = stats.block_of(CONF, "location ~ %s " % self.LOC_PATTERN)
        self.assertTrue(block, "hashed immutable asset location must exist in docker/nginx.conf")
        self.assertIn('if ($request_method !~ "^(GET|HEAD)\\z") { return 405; }', block)
        self.assertIn("if ($is_args) { return 404; }", block)
        self.assertIn("application/wasm wasm;", block)
        self.assertIn("application/octet-stream data;", block)
        self.assertIn("application/javascript js;", block)
        self.assertIn("try_files $uri =404;", block)
        # Cache-Control must NOT have `always` so 404s are never cached immutably
        self.assertIn('add_header Cache-Control "public, max-age=31536000, immutable";', block)
        self.assertNotIn('immutable" always', block)
        self.assertIn('add_header Cross-Origin-Resource-Policy "cross-origin" always;', block)
        self.assertIn("add_header Access-Control-Allow-Origin $ants_asset_cors_origin always;", block)
        self.assertIn('add_header Access-Control-Expose-Headers "Content-Encoding, Content-Length" always;', block)
        self.assertIn('add_header Vary "Origin" always;', block)
        self.assertIn('add_header Cross-Origin-Opener-Policy "same-origin" always;', block)
        self.assertIn('add_header Cross-Origin-Embedder-Policy "require-corp" always;', block)
        self.assertIn('add_header X-Content-Type-Options "nosniff" always;', block)
        self.assertIn('add_header Strict-Transport-Security "max-age=604800" always;', block)

        # Verify nginx location precedence
        want = ("~", self.LOC_PATTERN)
        for path in (
            "/assets/01234567/index.data",
            "/assets/deadbeef/index.wasm",
            "/assets/abcdef01/index.js",
        ):
            self.assertEqual(clean_urls.chosen(path), want, path)
        for non_match in (
            "/assets/ui_3d/app_icon_3d.png",
            "/assets/0123456/index.data",
            "/assets/012345678/index.data",
            "/assets/DEADBEEF/index.wasm",
            "/assets/01234567/index.html",
            "/assets/01234567/index.data.gz",
            "/index.data",
            "/index.wasm",
            "/index.js",
        ):
            self.assertNotEqual(clean_urls.chosen(non_match), want, non_match)

    def test_asset_cors_map_allowlists_site_origins_without_wildcard(self):
        head = CONF[: CONF.index("server {")]
        cors_map = stats.block_of(head, 'map "$request_method $uri|$http_origin" $ants_asset_cors_origin ')
        self.assertTrue(cors_map)
        self.assertIn('default "";', cors_map)
        for origin in ("https://play.playants.org", "https://beta.playants.org", "https://playants.org"):
            self.assertIn('"%s";' % origin, cors_map)
        self.assertNotIn('"*"', cors_map)
        self.assertNotIn("$http_origin;", cors_map)

    def test_dockerfile_compose_and_build_web_wiring(self):
        dockerfile = stats.read("Dockerfile")
        build_web = stats.read("build_web.sh")
        self.assertIn("COPY tools/hash_game_assets.py /src/tools/hash_game_assets.py", dockerfile)
        self.assertIn("python3 tools/hash_game_assets.py", dockerfile)
        self.assertIn("--no-emit", dockerfile)
        runner = dockerfile[dockerfile.index(" AS runner") :]
        self.assertIn('ln "$f" "assets/$h/$f"', runner)
        self.assertIn('ln "$f.gz" "assets/$h/$f.gz"', runner)
        self.assertIn("tools/hash_game_assets.py", build_web)
        self.assertIn('--asset-origin "${ANTS_ASSET_ORIGIN:-}"', build_web)
        for compose in ("docker-compose.yml", "docker-compose.stack.yml", "docker-compose.staging.yml"):
            with self.subTest(compose=compose):
                yml = stats.read(compose)
                self.assertIn("ANTS_ASSET_ORIGIN: ${ANTS_ASSET_ORIGIN:-}", yml)
                self.assertIn("ANTS_ASSET_ALLOW_ORIGIN: ${ANTS_ASSET_ALLOW_ORIGIN:-}", yml)


def _posix_sh():
    if sys.platform != "win32" and os.path.exists("/bin/sh"):
        return "/bin/sh"
    return None


@unittest.skipUnless(_posix_sh(), "POSIX /bin/sh runtime tests run on Linux/macOS")
class WebLogAssetOriginTests(unittest.TestCase):
    def _run_web_log(self, env_overrides, argv, with_html=True, html_content=None):
        tmp = tempfile.mkdtemp(prefix="ants_weblog_cdn.")
        log_dir = os.path.join(tmp, "logs")
        runtime_dir = os.path.join(tmp, "runtime")
        html_dir = os.path.join(tmp, "html")
        argv_out = os.path.join(tmp, "argv.json")
        stderr_out = os.path.join(tmp, "stderr.txt")
        site_path = os.path.join(tmp, "default.conf")
        main_path = os.path.join(tmp, "nginx.conf")
        shutil.copyfile(os.path.join(REPO, "docker", "nginx.conf"), site_path)
        with open(main_path, "w", encoding="utf-8") as f:
            f.write("worker_processes auto;\nhttp {\n    include /etc/nginx/conf.d/*.conf;\n}\n")
        if with_html:
            os.makedirs(html_dir, exist_ok=True)
            body = (
                html_content
                if html_content is not None
                else '<body data-asset-origin="" data-data-hash="11111111"></body>\n'
            )
            for page in ("index.html", "play.html"):
                with open(os.path.join(html_dir, page), "w", encoding="utf-8") as f:
                    f.write(body)
        stub = os.path.join(tmp, "nginx")
        with open(stub, "w", encoding="utf-8") as f:
            f.write(
                "#!%s\nimport json, sys\nwith open(%r, 'w', encoding='utf-8') as out:\n    json.dump(sys.argv, out)\n"
                % (sys.executable, argv_out)
            )
        os.chmod(stub, 0o755)
        cmd_argv = [stub if a == "__STUB_NGINX__" else a for a in argv]
        env = {
            "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
            "ANTS_LOG_DIR": log_dir,
            "ANTS_LOG_TICK": "3600",
            "ANTS_NGINX_MAIN_CONF": main_path,
            "ANTS_NGINX_SITE_CONF": site_path,
            "ANTS_NGINX_RUNTIME_DIR": runtime_dir,
            "ANTS_HTML_DIR": html_dir,
        }
        env.update(env_overrides)
        with open(stderr_out, "w", encoding="utf-8") as errf:
            proc = subprocess.Popen(
                [_posix_sh(), WEB_LOG_SH] + cmd_argv,
                env=env,
                stdout=subprocess.DEVNULL,
                stderr=errf,
                start_new_session=True,
            )
            try:
                rc = proc.wait(timeout=10)
            finally:
                try:
                    os.killpg(proc.pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass
        with open(stderr_out, encoding="utf-8") as f:
            stderr = f.read()
        recorded = None
        if os.path.exists(argv_out):
            with open(argv_out, encoding="utf-8") as f:
                recorded = json.loads(f.read())
        rendered_site = None
        if os.path.exists(os.path.join(runtime_dir, "default.conf")):
            with open(os.path.join(runtime_dir, "default.conf"), encoding="utf-8") as f:
                rendered_site = f.read()
        rendered_html = {}
        for page in ("index.html", "play.html"):
            hp = os.path.join(runtime_dir, "html", page)
            if os.path.exists(hp):
                with open(hp, encoding="utf-8") as f:
                    rendered_html[page] = f.read()
        shutil.rmtree(tmp, ignore_errors=True)
        return rc, stderr, recorded, rendered_site, rendered_html, runtime_dir

    def test_unset_asset_origin_makes_zero_changes(self):
        rc, stderr, recorded, rendered_site, rendered_html, _ = self._run_web_log(
            {"ANTS_ASSET_ORIGIN": "", "ANTS_ASSET_ALLOW_ORIGIN": ""},
            ["__STUB_NGINX__", "-g", "daemon off;"],
        )
        self.assertEqual(rc, 0, stderr)
        self.assertEqual(recorded[1:], ["-g", "daemon off;"])
        self.assertIsNone(rendered_site)
        self.assertEqual(rendered_html, {})

    def test_valid_asset_origin_pins_csp_and_stamps_runtime_html(self):
        origin = "https://assets.playants.org"
        rc, stderr, recorded, rendered_site, rendered_html, runtime_dir = self._run_web_log(
            {"ANTS_ASSET_ORIGIN": origin, "ANTS_ASSET_ALLOW_ORIGIN": "https://staging.example.org"},
            ["__STUB_NGINX__", "-g", "daemon off;"],
        )
        self.assertEqual(rc, 0, stderr)
        self.assertEqual(recorded[1:], ["-c", os.path.join(runtime_dir, "nginx.conf"), "-g", "daemon off;"])
        self.assertIsNotNone(rendered_site)
        code = stats.strip_comments(rendered_site)
        self.assertIn("img-src 'self' data: blob: https://cdn.buymeacoffee.com %s;" % origin, code)
        self.assertIn("connect-src 'self' %s $ants_ws_sources;" % origin, code)
        self.assertIn('game "$ants_csp_common; script-src \'self\' %s \'wasm-unsafe-eval\' \'unsafe-eval\';' % origin, code)
        # Lobby and generic pages must NOT gain the CDN origin in script-src
        self.assertIn("lobby \"$ants_csp_common; script-src 'self'; frame-ancestors 'none'\";", code)
        # Runtime HTML stamped and aliased via exact locations (clean /play rewrites internally to /play.html)
        self.assertEqual(code.count("location = /play {"), 1)
        self.assertIn("rewrite ^ /play.html last;", code)
        for page in ("index.html", "play.html"):
            self.assertIn('data-asset-origin="%s"' % origin, rendered_html[page])
            self.assertIn("location = /%s {" % page, code)
            self.assertIn("root %s;" % os.path.join(runtime_dir, "html"), code)
        # Extra allowlisted CORS origin escaped properly
        self.assertIn(
            '"~^(?:GET|HEAD) /assets/[0-9a-f]{8}/index\\.(?:data|wasm|js)\\|https://staging\\.example\\.org\\z" "https://staging.example.org";',
            code,
        )

    def test_minified_unquoted_and_alternate_asset_origin_attributes_are_stamped(self):
        origin = "https://assets.playants.org"
        want = 'data-asset-origin="%s"' % origin
        cases = (
            (
                "minified_unquoted_empty",
                "<body data-build-ver=1700 data-data-size=42 data-asset-origin= data-data-hash=11111111 data-wasm-hash=22222222 data-js-hash=33333333></body>\n",
                "<body data-build-ver=1700 data-data-size=42 %s data-data-hash=11111111 data-wasm-hash=22222222 data-js-hash=33333333></body>\n" % want,
            ),
            (
                "minified_unquoted_empty_before_gt",
                "<body data-build-ver=1700 data-asset-origin=></body>\n",
                "<body data-build-ver=1700 %s></body>\n" % want,
            ),
            (
                "minified_unquoted_non_empty",
                "<body data-asset-origin=https://old.example data-data-hash=11111111></body>\n",
                "<body %s data-data-hash=11111111></body>\n" % want,
            ),
            (
                "minified_unquoted_non_empty_before_gt",
                "<body data-asset-origin=https://old.example></body>\n",
                "<body %s></body>\n" % want,
            ),
            (
                "bare_boolean_before_space",
                "<body data-asset-origin data-data-hash=11111111></body>\n",
                "<body %s data-data-hash=11111111></body>\n" % want,
            ),
            (
                "bare_boolean_before_gt",
                "<body data-asset-origin></body>\n",
                "<body %s></body>\n" % want,
            ),
            (
                "single_quoted_empty",
                "<body data-asset-origin='' data-data-hash='11111111'></body>\n",
                "<body %s data-data-hash='11111111'></body>\n" % want,
            ),
            (
                "double_quoted_non_empty",
                '<body data-asset-origin="https://old.example" data-data-hash="11111111"></body>\n',
                '<body %s data-data-hash="11111111"></body>\n' % want,
            ),
        )
        for label, src_html, expected_html in cases:
            with self.subTest(label=label):
                rc, stderr, _, _, rendered_html, _ = self._run_web_log(
                    {"ANTS_ASSET_ORIGIN": origin},
                    ["__STUB_NGINX__", "-g", "daemon off;"],
                    html_content=src_html,
                )
                self.assertEqual(rc, 0, stderr)
                for page in ("index.html", "play.html"):
                    self.assertEqual(rendered_html[page], expected_html, page)

    def test_invalid_asset_origin_fails_closed(self):
        bad_origins = [
            "https://assets.playants.org/",
            "https://assets.playants.org/path",
            "https://assets.playants.org?a=1",
            "https://assets.playants.org#h",
            "https://assets.playants.org; return 200 ok;",
            "https://assets.playants.org\nevil",
            "https://assets.playants.org' evil",
            "ftp://assets.playants.org",
            "javascript:alert(1)",
            "https://assets.playants.org:0",
            "https://assets.playants.org:70000",
            "https://999.0.0.1",
            "https://bad_host",
        ]
        for var in ("ANTS_ASSET_ORIGIN", "ANTS_ASSET_ALLOW_ORIGIN"):
            for bad in bad_origins:
                with self.subTest(var=var, bad=bad):
                    rc, stderr, recorded, rendered_site, _, _ = self._run_web_log(
                        {var: bad}, ["__STUB_NGINX__", "-t"]
                    )
                    self.assertNotEqual(rc, 0)
                    self.assertIn("invalid " + var, stderr)
                    self.assertIsNone(recorded)
                    self.assertIsNone(rendered_site)


@unittest.skipUnless(H.nginx_binary(), "nginx is not installed: live immutable asset test skipped")
class LiveNginxImmutableAssetsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix="ants_cdn_live.")
        cls.proc = None
        try:
            cls.docroot = os.path.join(cls.tmp, "html")
            os.makedirs(cls.docroot)
            cls.maps = os.path.join(cls.tmp, "maps")
            os.makedirs(cls.maps)
            cls.payloads = {
                "index.data": b"ANTS-DATA-" * 400,
                "index.wasm": b"\x00asm\x01\x00\x00\x00" + b"\x01" * 2000,
                "index.js": b"var ANTS = 1;\n" * 200,
            }
            for name, data in cls.payloads.items():
                p = os.path.join(cls.docroot, name)
                with open(p, "wb") as f:
                    f.write(data)
                with open(p + ".gz", "wb") as f:
                    f.write(gzip.compress(data, 9, mtime=0))
            cls.hashes = hga.compute_hashes(cls.docroot)
            hga.emit_hashed_assets(cls.docroot, cls.hashes)
            cls.port = H.free_port()
            folder = os.path.join(cls.tmp, "live")
            for sub in ("tmp", "cache_stats", "cache_history", "cache_hub_pics"):
                os.makedirs(os.path.join(folder, sub), exist_ok=True)
            log = os.path.join(folder, "access.log")
            text = H.RAW
            for old, new, count in (
                ("    listen 80;", "    listen 127.0.0.1:%d;" % cls.port, 1),
                ("    listen [::]:80;", "", 1),
            ):
                assert text.count(old) == count, old
                text = text.replace(old, new)
            text = text.replace("/usr/share/nginx/html", cls.docroot).replace("/srv/community-maps", cls.maps)
            text = (
                text.replace("/var/cache/nginx/ants_stats", folder + "/cache_stats")
                .replace("/var/cache/nginx/ants_history", folder + "/cache_history")
                .replace("/var/cache/nginx/ants_hub_pics", folder + "/cache_hub_pics")
            )
            upstream = H.free_port()
            text, n = re.subn(r"set \$(\w+) [a-z-]+:\d+;", lambda m: "set $%s 127.0.0.1:%d;" % (m.group(1), upstream), text)
            assert n >= 10, n
            text = text.replace("access_log /var/log/ants/web.log ants_noquery;", "access_log %s ants_noquery;" % log).replace(
                "error_log /var/log/ants/web.log", "error_log %s/loc.log" % folder
            )
            with open(os.path.join(folder, "site.conf"), "w", encoding="utf-8") as f:
                f.write(text)
            with open(os.path.join(folder, "nginx.conf"), "w", encoding="utf-8") as f:
                f.write(
                    "daemon off;\nmaster_process off;\npid %(t)s/nginx.pid;\nerror_log %(t)s/error.log;\n"
                    "events { worker_connections 256; }\nhttp {\n  %(mime)s\n  default_type application/octet-stream;\n"
                    "  sendfile on;\n  client_body_temp_path %(t)s/tmp/b;\n  proxy_temp_path %(t)s/tmp/p;\n"
                    "  fastcgi_temp_path %(t)s/tmp/f;\n  uwsgi_temp_path %(t)s/tmp/u;\n  scgi_temp_path %(t)s/tmp/s;\n"
                    "  include %(t)s/site.conf;\n}\n" % {"t": folder, "mime": H.mime_line()}
                )
            cls.proc = subprocess.Popen(
                [H.nginx_binary(), "-c", os.path.join(folder, "nginx.conf"), "-p", folder],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
            )
            for _ in range(100):
                try:
                    socket.create_connection(("127.0.0.1", cls.port), timeout=0.5).close()
                    break
                except OSError:
                    if cls.proc.poll() is not None:
                        message = cls.proc.stderr.read().decode(errors="replace")
                        if "unknown directive" in message:
                            raise unittest.SkipTest("this nginx lacks a module that the file needs: " + message.strip()[:200])
                        raise AssertionError("nginx would not start: " + message[:600])
                    time.sleep(0.05)
            else:
                raise AssertionError("nginx did not come up")
        except BaseException:
            cls.tearDownClass()
            raise

    @classmethod
    def tearDownClass(cls):
        proc = getattr(cls, "proc", None)
        if proc is not None:
            try:
                proc.send_signal(signal.SIGTERM)
                proc.wait(5)
            except (ProcessLookupError, OSError):
                pass
            except subprocess.TimeoutExpired:
                proc.kill()
            if proc.stderr:
                proc.stderr.close()
        shutil.rmtree(getattr(cls, "tmp", ""), ignore_errors=True)

    def test_hashed_assets_immutable_headers_gzip_static_and_cors(self):
        expected_types = {
            "index.data": "application/octet-stream",
            "index.wasm": "application/wasm",
            "index.js": "application/javascript",
        }
        for key, name in (("data", "index.data"), ("wasm", "index.wasm"), ("js", "index.js")):
            path = f"/assets/{self.hashes[key]}/{name}"
            ans = H.fetch(
                self.port,
                path,
                headers=(("Accept-Encoding", "gzip"), ("Origin", "https://play.playants.org")),
            )
            self.assertEqual(ans.status, 200, path)
            self.assertEqual(ans.get("cache-control"), "public, max-age=31536000, immutable", path)
            self.assertEqual(ans.get("cross-origin-resource-policy"), "cross-origin", path)
            self.assertEqual(ans.get("access-control-allow-origin"), "https://play.playants.org", path)
            self.assertEqual(ans.get("access-control-expose-headers"), "Content-Encoding, Content-Length", path)
            vary_values = ", ".join(v for k, v in ans.headers if k == "vary").lower()
            self.assertIn("origin", vary_values, path)
            self.assertEqual(ans.get("content-encoding"), "gzip", path)
            self.assertEqual(gzip.decompress(ans.body), self.payloads[name], path)
            self.assertTrue((ans.get("content-type") or "").startswith(expected_types[name]), (path, ans.get("content-type")))
            self.assertEqual(ans.get("strict-transport-security"), H.HSTS, path)

            # Untrusted origin receives no Access-Control-Allow-Origin
            evil = H.fetch(self.port, path, headers=(("Origin", "https://evil.example"),))
            self.assertEqual(evil.status, 200, path)
            self.assertIsNone(evil.get("access-control-allow-origin"), path)

            # Query string rejected (prevents CDN cache-busting DoS)
            self.assertEqual(H.fetch(self.port, path + "?bust=1").status, 404, path)
            # POST rejected
            self.assertEqual(H.fetch(self.port, path, method="POST").status, 405, path)

        # Missing hash returns 404 without immutable Cache-Control
        missing = H.fetch(self.port, "/assets/00000000/index.data")
        self.assertEqual(missing.status, 404)
        self.assertNotIn("immutable", (missing.get("cache-control") or ""))

    @unittest.skipUnless(_posix_sh(), "POSIX /bin/sh runtime tests run on Linux/macOS")
    def test_runtime_web_log_serves_stamped_minified_play_and_join_html(self):
        origin = "https://assets.playants.org"
        tmp = tempfile.mkdtemp(prefix="ants_cdn_live_wl.")
        proc = None
        try:
            docroot = os.path.join(tmp, "html")
            maps = os.path.join(tmp, "maps")
            folder = os.path.join(tmp, "live")
            logs = os.path.join(tmp, "logs")
            runtime = os.path.join(tmp, "runtime")
            os.makedirs(docroot)
            os.makedirs(maps)
            for sub in ("tmp", "cache_stats", "cache_history", "cache_hub_pics"):
                os.makedirs(os.path.join(folder, sub), exist_ok=True)
            minified = (
                "<!doctype html><html><body data-build-ver=1700 data-data-size=42 "
                "data-asset-origin= data-data-hash=11111111 data-wasm-hash=22222222 "
                "data-js-hash=33333333></body></html>\n"
            )
            for page in ("index.html", "play.html"):
                with open(os.path.join(docroot, page), "w", encoding="utf-8") as f:
                    f.write(minified)
            with open(os.path.join(docroot, "lobby.html"), "w", encoding="utf-8") as f:
                f.write("<!doctype html><html><body>lobby</body></html>\n")

            port = H.free_port()
            upstream = H.free_port()
            text = H.RAW
            for old, new, count in (
                ("    listen 80;", "    listen 127.0.0.1:%d;" % port, 1),
                ("    listen [::]:80;", "", 1),
            ):
                assert text.count(old) == count, old
                text = text.replace(old, new)
            text = text.replace("/usr/share/nginx/html", docroot).replace("/srv/community-maps", maps)
            text = (
                text.replace("/var/cache/nginx/ants_stats", folder + "/cache_stats")
                .replace("/var/cache/nginx/ants_history", folder + "/cache_history")
                .replace("/var/cache/nginx/ants_hub_pics", folder + "/cache_hub_pics")
            )
            text, n = re.subn(
                r"set \$(\w+) [a-z-]+:\d+;",
                lambda m: "set $%s 127.0.0.1:%d;" % (m.group(1), upstream),
                text,
            )
            assert n >= 10, n
            text = text.replace(
                "access_log /var/log/ants/web.log ants_noquery;",
                "access_log %s/access.log ants_noquery;" % folder,
            ).replace("error_log /var/log/ants/web.log", "error_log %s/loc.log" % folder)

            site_conf = os.path.join(folder, "site.conf")
            main_conf = os.path.join(folder, "nginx.conf")
            with open(site_conf, "w", encoding="utf-8") as f:
                f.write(text)
            with open(main_conf, "w", encoding="utf-8") as f:
                f.write(
                    "daemon off;\nmaster_process off;\npid %(t)s/nginx.pid;\nerror_log %(t)s/error.log;\n"
                    "events { worker_connections 256; }\nhttp {\n  %(mime)s\n  default_type application/octet-stream;\n"
                    "  sendfile on;\n  client_body_temp_path %(t)s/tmp/b;\n  proxy_temp_path %(t)s/tmp/p;\n"
                    "  fastcgi_temp_path %(t)s/tmp/f;\n  uwsgi_temp_path %(t)s/tmp/u;\n"
                    "  scgi_temp_path %(t)s/tmp/s;\n  include /etc/nginx/conf.d/*.conf;\n}\n"
                    % {"t": folder, "mime": H.mime_line()}
                )
            env = {
                "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
                "ANTS_LOG_DIR": logs,
                "ANTS_LOG_TICK": "3600",
                "ANTS_NGINX_MAIN_CONF": main_conf,
                "ANTS_NGINX_SITE_CONF": site_conf,
                "ANTS_NGINX_RUNTIME_DIR": runtime,
                "ANTS_HTML_DIR": docroot,
                "ANTS_ASSET_ORIGIN": origin,
            }
            proc = subprocess.Popen(
                [_posix_sh(), WEB_LOG_SH, H.nginx_binary(), "-p", folder],
                env=env,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
                start_new_session=True,
            )
            for _ in range(100):
                try:
                    socket.create_connection(("127.0.0.1", port), timeout=0.5).close()
                    break
                except OSError:
                    if proc.poll() is not None:
                        message = proc.stderr.read().decode(errors="replace")
                        if "unknown directive" in message:
                            self.skipTest("this nginx lacks a module that the file needs: " + message.strip()[:200])
                        self.fail("nginx via web-log.sh would not start: " + message[:600])
                    time.sleep(0.05)
            else:
                self.fail("nginx via web-log.sh did not come up")

            # Clean URL /play serves runtime-stamped play.html with CDN CSP
            play = H.fetch(port, "/play")
            self.assertEqual(play.status, 200)
            play_body = play.body.decode("utf-8")
            self.assertIn('data-asset-origin="%s"' % origin, play_body)
            self.assertNotIn("data-asset-origin= ", play_body)
            play_csp = play.get("content-security-policy") or ""
            self.assertIn("script-src 'self' %s 'wasm-unsafe-eval' 'unsafe-eval'" % origin, play_csp)
            self.assertIn("connect-src 'self' %s " % origin, play_csp)
            self.assertIn("img-src 'self' data: blob: https://cdn.buymeacoffee.com %s;" % origin, play_csp)

            # /?join=... serves runtime-stamped index.html with CDN CSP
            join = H.fetch(port, "/?join=ABCD")
            self.assertEqual(join.status, 200)
            self.assertIn('data-asset-origin="%s"' % origin, join.body.decode("utf-8"))
            self.assertIn("script-src 'self' %s 'wasm-unsafe-eval' 'unsafe-eval'" % origin, join.get("content-security-policy") or "")

            # / (lobby) stays on lobby.html without CDN origin in script-src
            lobby = H.fetch(port, "/")
            self.assertEqual(lobby.status, 200)
            self.assertIn("lobby", lobby.body.decode("utf-8"))
            self.assertNotIn("script-src 'self' %s" % origin, lobby.get("content-security-policy") or "")

            # /play.html still 301-redirects to clean /play
            redir = H.fetch(port, "/play.html?map=TREASURE.LVL")
            self.assertEqual(redir.status, 301)
            self.assertEqual(redir.get("location"), "/play?map=TREASURE.LVL")
        finally:
            if proc is not None:
                try:
                    os.killpg(proc.pid, signal.SIGTERM)
                    proc.wait(5)
                except (ProcessLookupError, OSError):
                    pass
                except subprocess.TimeoutExpired:
                    try:
                        os.killpg(proc.pid, signal.SIGKILL)
                    except (ProcessLookupError, OSError):
                        pass
                if proc.stderr:
                    proc.stderr.close()
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
