'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const http = require('node:http');
const { once } = require('node:events');

function loadStack(t, listenHost, optIn) {
  const file = require.resolve('../scripts/dev_stack');
  const previous = require.cache[file];
  const env = process.env;
  t.after(() => {
    process.env = env;
    if (previous) require.cache[file] = previous;
    else delete require.cache[file];
  });
  process.env = { ...env, ANTS_DEV_LISTEN_HOST: listenHost };
  delete process.env.ANTS_DEV_ALLOW_LAN_ORIGINS;
  if (optIn) process.env.ANTS_DEV_ALLOW_LAN_ORIGINS = optIn;
  delete require.cache[file];
  return require(file);
}

const request = { socket: { localPort: 8080 }, headers: { host: 'proxy.example' } };
const sharedOrigin = octet => `http://100.${octet}.0.0:8080`;

for (const [bind, flag] of [['0.0.0.0'], ['0.0.0.0', 'true'], ['127.0.0.1', '1'], ['::1', '1']]) {
  test(`loopback only with bind ${bind} and opt-in ${flag}`, t => {
    const { isAllowedDevOrigin: allowed } = loadStack(t, bind, flag);
    assert.ok(allowed('http://localhost:8080', request));
    assert.ok(!allowed('http://localhost:8081', request));
    assert.ok(!allowed(sharedOrigin(64), request));
    assert.ok(!allowed('http://example.ts.net:8080', request));
    assert.ok(!allowed('https://proxy.example', request));
  });
}

test('LAN opt-in checks shared address boundaries, mesh suffix and HTTP port', t => {
  const { isAllowedDevOrigin: allowed } = loadStack(t, '0.0.0.0', '1');
  assert.ok(!allowed(sharedOrigin(63), request));
  assert.ok(allowed(sharedOrigin(64), request));
  assert.ok(allowed(sharedOrigin(127), request));
  assert.ok(!allowed(sharedOrigin(128), request));
  assert.ok(allowed('http://node.example.ts.net:8080', request));
  assert.ok(!allowed('http://node.example.ts.net:8081', request));
  assert.ok(!allowed('http://ts.net.example:8080', request));
  assert.ok(!allowed('http://examplets.net:8080', request));
});

test('HTTPS matches the forwarded authority, falling back to Host', t => {
  const { isAllowedDevOrigin: allowed } = loadStack(t, '0.0.0.0', '1');
  const forwarded = { ...request, headers: { ...request.headers, 'x-forwarded-host': 'Edge.Example:8443' } };
  assert.ok(allowed('https://proxy.example', request));
  assert.ok(allowed('https://edge.example:8443', forwarded));
  assert.ok(!allowed('https://edge.example', forwarded));
  assert.ok(!allowed('https://proxy.example', forwarded));
  assert.ok(!allowed('https://user@proxy.example', request));
  assert.ok(!allowed('https://example.ts.net', request));
});

test('dev hub serves empty configuration and lobbies and discards analytics', async t => {
  const hub = loadStack(t, '127.0.0.1').createDevHub();
  const server = http.createServer((req, res) => hub.handleHttp(req, res, new URL(req.url, 'http://localhost')));
  t.after(() => {
    server.close();
    hub.close();
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  const base = `http://127.0.0.1:${server.address().port}/hub`;
  const config = await fetch(base + '/config');
  assert.equal(config.status, 200);
  assert.deepEqual(await config.json(), { turnstileSiteKey: '' });
  const lobbies = await fetch(base + '/shards/lobbies');
  assert.equal(lobbies.status, 200);
  assert.deepEqual(await lobbies.json(), { shards: [], lobbies: [] });
  const analytics = await fetch(base + '/a', { method: 'POST', body: '{}' });
  assert.equal(analytics.status, 204);
  assert.equal(await analytics.text(), '');
});
