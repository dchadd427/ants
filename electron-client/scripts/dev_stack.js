#!/usr/bin/env node
'use strict';

/**
 * Unified Local Dev Stack for Ants & Uncles Electron Client
 *
 * Usage:
 *   npm run dev          -> starts ants_server + proxy/hub on 127.0.0.1:8080 + Electron
 *   npm run dev:server   -> starts ants_server + proxy/hub on 127.0.0.1:8080 (no Electron)
 */

const fs = require('fs');
const http = require('http');
const net = require('net');
const path = require('path');
const { spawn, execFileSync } = require('child_process');
const { WebSocketServer } = require('ws');

const ELECTRON_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(ELECTRON_DIR, '..');

const HOST = '127.0.0.1';
const PROXY_PORT = Number(process.env.ANTS_DEV_PORT || 8080);
const TCP_PORT = 4001;
const WS_PORT = 4002;
const CTL_PORT = 4010;
const REPLAY_PORT = 4020;

const SERVER_ONLY = process.argv.includes('--server-only');
const IS_WIN = process.platform === 'win32';
const COOKIE_NAME = 'ants_dev_user';
const MAX_CHAT_HISTORY = 50;

// ---- Helpers ----------------------------------------------------------------

function findServerBinary() {
  const candidates = IS_WIN
    ? [
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'Release', 'ants_server.exe'),
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'ants_server.exe'),
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'Debug', 'ants_server.exe'),
      ]
    : [
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'ants_server'),
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'Release', 'ants_server'),
      ];
  for (const candidate of candidates) {
    if (fs.existsSync(candidate)) return candidate;
  }
  return null;
}

function resolveMapsConfig() {
  const officialDir = path.join(REPO_ROOT, 'Original-Ants', 'Maps');
  const communityDir = path.join(REPO_ROOT, 'Community-Maps');
  const hasOfficial = fs.existsSync(officialDir);
  const mapsDir = hasOfficial ? 'Original-Ants/Maps' : 'Community-Maps';
  let demoMap = 'TREASURE.LVL';
  if (!hasOfficial && fs.existsSync(communityDir)) {
    const first = fs.readdirSync(communityDir).find((f) => /\.lvl$/i.test(f));
    if (first) demoMap = first;
  }
  return { mapsDir, communityDir: 'Community-Maps', demoMap };
}

function parseCookies(header) {
  const out = {};
  if (!header || typeof header !== 'string') return out;
  for (const part of header.split(';')) {
    const idx = part.indexOf('=');
    if (idx <= 0) continue;
    const key = part.slice(0, idx).trim();
    const val = part.slice(idx + 1).trim();
    try {
      out[key] = decodeURIComponent(val);
    } catch (_err) {
      out[key] = val;
    }
  }
  return out;
}

function sanitizeUsername(raw) {
  if (typeof raw !== 'string') return '';
  const cleaned = raw.replace(/[^\x20-\x7e]/g, '').trim().slice(0, 24);
  return cleaned;
}

function escapeHtml(text) {
  return String(text || '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

function addCorsHeaders(req, res) {
  const origin = req.headers.origin;
  if (origin) {
    res.setHeader('Access-Control-Allow-Origin', origin);
    res.setHeader('Access-Control-Allow-Credentials', 'true');
    res.setHeader('Vary', 'Origin');
  } else {
    res.setHeader('Access-Control-Allow-Origin', '*');
  }
  res.setHeader('Access-Control-Allow-Methods', 'GET, POST, OPTIONS');
  res.setHeader('Access-Control-Allow-Headers', 'Content-Type, Accept');
}

function sendJson(req, res, statusCode, obj, extraHeaders) {
  addCorsHeaders(req, res);
  const body = JSON.stringify(obj);
  res.writeHead(statusCode, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store',
    ...(extraHeaders || {}),
  });
  res.end(body);
}

function sendHtml(req, res, statusCode, html, extraHeaders) {
  addCorsHeaders(req, res);
  res.writeHead(statusCode, {
    'Content-Type': 'text/html; charset=utf-8',
    'Cache-Control': 'no-store',
    ...(extraHeaders || {}),
  });
  res.end(html);
}

function readRequestBody(req, maxBytes) {
  return new Promise((resolve) => {
    const chunks = [];
    let total = 0;
    req.on('data', (chunk) => {
      total += chunk.length;
      if (total <= maxBytes) chunks.push(chunk);
    });
    req.on('end', () => resolve(Buffer.concat(chunks).toString('utf8')));
    req.on('error', () => resolve(''));
  });
}

function waitForPort(port, pathToProbe, timeoutMs) {
  const deadline = Date.now() + timeoutMs;
  return new Promise((resolve) => {
    function probe() {
      const req = http.get({ host: HOST, port, path: pathToProbe, timeout: 1000 }, (res) => {
        res.resume();
        resolve(true);
      });
      req.on('error', () => {
        if (Date.now() >= deadline) return resolve(false);
        setTimeout(probe, 200);
      });
      req.on('timeout', () => {
        req.destroy();
        if (Date.now() >= deadline) return resolve(false);
        setTimeout(probe, 200);
      });
    }
    probe();
  });
}

// ---- HTTP & WS Proxy --------------------------------------------------------

function proxyHttp(req, res, targetPort) {
  addCorsHeaders(req, res);
  const headers = { ...req.headers, host: `${HOST}:${targetPort}` };
  const upstream = http.request(
    {
      hostname: HOST,
      port: targetPort,
      path: req.url,
      method: req.method,
      headers,
    },
    (upRes) => {
      const outHeaders = { ...upRes.headers };
      delete outHeaders['access-control-allow-origin'];
      delete outHeaders['access-control-allow-credentials'];
      res.writeHead(upRes.statusCode || 502, outHeaders);
      upRes.pipe(res);
    }
  );
  upstream.on('error', (err) => {
    if (!res.headersSent) {
      sendJson(req, res, 502, { error: 'Upstream unavailable', detail: err.message });
    } else {
      res.end();
    }
  });
  req.pipe(upstream);
}

function proxyRawWebSocket(req, clientSocket, head, targetPort) {
  const upstream = net.connect(targetPort, HOST, () => {
    let raw = `${req.method} ${req.url} HTTP/${req.httpVersion}\r\n`;
    for (let i = 0; i < req.rawHeaders.length; i += 2) {
      const name = req.rawHeaders[i];
      const value = req.rawHeaders[i + 1];
      if (name.toLowerCase() === 'host') {
        raw += `Host: ${HOST}:${targetPort}\r\n`;
      } else {
        raw += `${name}: ${value}\r\n`;
      }
    }
    raw += '\r\n';
    upstream.write(raw);
    if (head && head.length > 0) upstream.write(head);
    upstream.pipe(clientSocket);
    clientSocket.pipe(upstream);
  });

  const cleanup = () => {
    if (!upstream.destroyed) upstream.destroy();
    if (!clientSocket.destroyed) clientSocket.destroy();
  };
  upstream.on('error', cleanup);
  clientSocket.on('error', cleanup);
  upstream.on('close', cleanup);
  clientSocket.on('close', cleanup);
}

// ---- Local Dev Hub (JSON v1 Protocol + Dev Login) ---------------------------

function createDevHub() {
  const wss = new WebSocketServer({ noServer: true });
  const clients = new Map(); // ws -> { id, user, here }
  const chatHistory = [
    { name: 'System', text: 'Local Dev Hub connected (127.0.0.1:' + PROXY_PORT + ').', sys: true, at: Math.floor(Date.now() / 1000) },
  ];
  let nextClientId = 1;

  function buildPlayersList() {
    const byName = new Map();
    for (const info of clients.values()) {
      if (!info.user) continue;
      const existing = byName.get(info.user);
      const entry = {
        name: info.user,
        role: 'dev',
        at: info.here ? info.here.at || 'home' : 'home',
        ...(info.here || {}),
      };
      if (!existing || entry.at === 'play') {
        byName.set(info.user, entry);
      }
    }
    return Array.from(byName.values());
  }

  function sendWs(ws, payload) {
    if (ws.readyState === ws.OPEN) {
      try {
        ws.send(JSON.stringify(payload));
      } catch (_err) {}
    }
  }

  function broadcast(payload) {
    const encoded = JSON.stringify(payload);
    for (const ws of clients.keys()) {
      if (ws.readyState === ws.OPEN) {
        try {
          ws.send(encoded);
        } catch (_err) {}
      }
    }
  }

  function broadcastPresence() {
    const players = buildPlayersList();
    broadcast({ t: 'online', count: clients.size, online: clients.size, players });
  }

  wss.on('connection', (ws, req) => {
    const cookies = parseCookies(req.headers.cookie);
    let queryUser = '';
    try {
      const parsed = new URL(req.url || '/hub/ws', `http://${HOST}:${PROXY_PORT}`);
      queryUser = parsed.searchParams.get('user') || '';
    } catch (_err) {}
    const user = sanitizeUsername(cookies[COOKIE_NAME] || queryUser || '');
    const info = { id: nextClientId++, user, here: { at: 'home' } };
    clients.set(ws, info);

    sendWs(ws, {
      t: 'welcome',
      v: 1,
      you: user ? { name: user, role: 'dev' } : null,
      online: clients.size,
      players: buildPlayersList(),
      history: chatHistory.slice(-MAX_CHAT_HISTORY),
    });
    broadcastPresence();

    ws.on('message', (raw) => {
      let msg;
      try {
        msg = JSON.parse(String(raw));
      } catch (_err) {
        return;
      }
      if (!msg || typeof msg !== 'object' || typeof msg.t !== 'string') return;

      if (msg.t === 'ping') {
        sendWs(ws, { t: 'pong' });
        return;
      }
      if (msg.t === 'you') {
        sendWs(ws, { t: 'you', you: info.user ? { name: info.user, role: 'dev' } : null });
        return;
      }
      if (msg.t === 'who') {
        const players = buildPlayersList();
        sendWs(ws, { t: 'players', players, count: clients.size, online: clients.size });
        return;
      }
      if (msg.t === 'here') {
        const nextHere = { at: typeof msg.at === 'string' ? msg.at : 'home' };
        if (typeof msg.pub === 'boolean') nextHere.pub = msg.pub;
        if (typeof msg.solo === 'boolean') nextHere.solo = msg.solo;
        if (typeof msg.map === 'string' && msg.map.length <= 64) nextHere.map = msg.map;
        if (typeof msg.n === 'number') nextHere.n = msg.n;
        if (typeof msg.of === 'number') nextHere.of = msg.of;
        info.here = nextHere;
        broadcastPresence();
        return;
      }
      if (msg.t === 'say') {
        if (!info.user) {
          sendWs(ws, { t: 'err', code: 'login' });
          return;
        }
        const text = typeof msg.text === 'string' ? msg.text.replace(/[\x00-\x1f]/g, ' ').trim().slice(0, 300) : '';
        if (!text) return;
        const line = { t: 'line', name: info.user, text, mod: true, at: Math.floor(Date.now() / 1000) };
        chatHistory.push({ name: line.name, text: line.text, mod: true, at: line.at });
        if (chatHistory.length > MAX_CHAT_HISTORY) chatHistory.shift();
        broadcast(line);
      }
    });

    ws.on('close', () => {
      clients.delete(ws);
      broadcastPresence();
    });
    ws.on('error', () => {
      clients.delete(ws);
    });
  });

  function renderLoginHtml(currentUser) {
    const presets = ['DevAlice', 'DevBob', 'DevCharlie', 'TestPlayer'];
    const presetButtons = presets
      .map(
        (name) =>
          `<button type="submit" name="user" value="${escapeHtml(name)}" class="preset">${escapeHtml(name)}</button>`
      )
      .join('');
    return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<title>Local Dev Login — Ants &amp; Uncles</title>
<style>
  body { margin:0; font-family: system-ui, -apple-system, sans-serif; background:#0c121a; color:#eef3f8; display:flex; align-items:center; justify-content:center; min-height:100vh; }
  .card { width:380px; background:#141d29; border:1px solid rgba(240,188,86,.35); border-radius:12px; padding:24px; box-shadow:0 16px 40px rgba(0,0,0,.45); }
  .badge { display:inline-block; background:rgba(240,188,86,.18); color:#f0bc56; border:1px solid rgba(240,188,86,.45); border-radius:999px; padding:3px 10px; font-size:11px; font-weight:700; letter-spacing:.06em; }
  h1 { margin:12px 0 6px; font-size:20px; }
  p { margin:0 0 16px; font-size:13px; color:#9eb0c4; }
  .presets { display:grid; grid-template-columns:1fr 1fr; gap:8px; margin-bottom:16px; }
  button { cursor:pointer; border-radius:8px; font-size:13px; font-weight:600; padding:10px 12px; transition:.15s; }
  .preset { background:#1d2a3a; color:#eef3f8; border:1px solid rgba(160,178,198,.25); }
  .preset:hover { background:#26384d; border-color:#f0bc56; }
  .row { display:flex; gap:8px; }
  input { flex:1; background:#0a1017; color:#fff; border:1px solid rgba(160,178,198,.3); border-radius:8px; padding:10px 12px; font-size:13px; }
  .primary { background:#1c9c56; color:#fff; border:1px solid #5ee298; }
  .primary:hover { background:#23b665; }
</style>
</head>
<body>
  <div class="card">
    <span class="badge">DEV HUB · 127.0.0.1:${PROXY_PORT}</span>
    <h1>Instant Dev Sign-In</h1>
    <p>${currentUser ? `Currently signed in as <strong>${escapeHtml(currentUser)}</strong>.` : 'Pick a test identity or enter any username to sign into the local Dev Hub.'}</p>
    <form method="POST" action="/hub/login">
      <div class="presets">${presetButtons}</div>
    </form>
    <form method="POST" action="/hub/login" class="row">
      <input type="text" name="user" maxlength="24" placeholder="Custom username..." required autofocus />
      <button type="submit" class="primary">Sign In</button>
    </form>
  </div>
</body>
</html>`;
  }

  function renderDoneHtml(user) {
    return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<title>Signed In — Ants &amp; Uncles Dev Hub</title>
<style>
  body { margin:0; font-family: system-ui, -apple-system, sans-serif; background:#0c121a; color:#eef3f8; display:flex; align-items:center; justify-content:center; min-height:100vh; text-align:center; }
  .card { background:#141d29; border:1px solid rgba(94,226,152,.4); border-radius:12px; padding:24px 32px; }
  h1 { margin:0 0 8px; font-size:18px; color:#7cf2ad; }
  p { margin:0; font-size:13px; color:#9eb0c4; }
</style>
</head>
<body>
  <div class="card">
    <h1>Signed in as ${escapeHtml(user)}</h1>
    <p>Closing popup... You can close this window if it stays open.</p>
  </div>
  <script>try { window.close(); } catch (e) {}</script>
</body>
</html>`;
  }

  async function handleHttp(req, res, parsedUrl) {
    const pathname = parsedUrl.pathname;
    const cookies = parseCookies(req.headers.cookie);
    const currentUser = sanitizeUsername(cookies[COOKIE_NAME] || '');

    if (pathname === '/hub/me') {
      sendJson(req, res, 200, {
        authenticated: Boolean(currentUser),
        you: currentUser ? { name: currentUser, role: 'dev' } : null,
      });
      return true;
    }

    if (pathname === '/hub/logout') {
      sendJson(req, res, 200, { ok: true }, {
        'Set-Cookie': `${COOKIE_NAME}=; Path=/; Max-Age=0; SameSite=Lax`,
      });
      return true;
    }

    if (pathname === '/hub/done') {
      sendHtml(req, res, 200, renderDoneHtml(currentUser || 'DevUser'));
      return true;
    }

    if (pathname === '/hub/login' || pathname === '/hub/login/select') {
      let chosen = '';
      if (req.method === 'POST') {
        const body = await readRequestBody(req, 4096);
        const params = new URLSearchParams(body);
        chosen = sanitizeUsername(params.get('user') || params.get('username') || '');
      } else if (parsedUrl.searchParams.has('user')) {
        chosen = sanitizeUsername(parsedUrl.searchParams.get('user') || '');
      }

      if (chosen) {
        addCorsHeaders(req, res);
        res.writeHead(302, {
          'Set-Cookie': `${COOKIE_NAME}=${encodeURIComponent(chosen)}; Path=/; Max-Age=604800; SameSite=Lax`,
          Location: '/hub/done',
          'Cache-Control': 'no-store',
        });
        res.end();
        return true;
      }

      sendHtml(req, res, 200, renderLoginHtml(currentUser));
      return true;
    }

    return false;
  }

  function handleUpgrade(req, socket, head) {
    wss.handleUpgrade(req, socket, head, (ws) => {
      wss.emit('connection', ws, req);
    });
  }

  function close() {
    for (const ws of clients.keys()) {
      try {
        ws.terminate();
      } catch (_err) {}
    }
    clients.clear();
    try {
      wss.close();
    } catch (_err) {}
  }

  return { handleHttp, handleUpgrade, close };
}

// ---- Process Management -----------------------------------------------------

function killTree(child) {
  if (!child || child.exitCode !== null || !child.pid) return;
  try {
    if (IS_WIN) {
      execFileSync('taskkill', ['/PID', String(child.pid), '/T', '/F'], { stdio: 'ignore' });
    } else {
      child.kill('SIGTERM');
    }
  } catch (_err) {
    try {
      child.kill('SIGKILL');
    } catch (_err2) {}
  }
}

function spawnElectron() {
  const env = { ...process.env };
  delete env.ELECTRON_RUN_AS_NODE;
  env.ANTS_DEV_MODE = '1';
  env.ANTS_SERVER_URL = `http://${HOST}:${PROXY_PORT}`;

  try {
    const electronExe = require('electron');
    if (typeof electronExe === 'string' && fs.existsSync(electronExe)) {
      return spawn(electronExe, ['.'], {
        cwd: ELECTRON_DIR,
        env,
        stdio: 'inherit',
        shell: false,
      });
    }
  } catch (_err) {
    // Fall back to .bin launcher below if electron package resolution fails.
  }

  const localBin = path.join(ELECTRON_DIR, 'node_modules', '.bin', IS_WIN ? 'electron.cmd' : 'electron');
  if (fs.existsSync(localBin)) {
    if (IS_WIN) {
      return spawn(process.env.ComSpec || 'cmd.exe', ['/d', '/s', '/c', localBin, '.'], {
        cwd: ELECTRON_DIR,
        env,
        stdio: 'inherit',
        shell: false,
      });
    }
    return spawn(localBin, ['.'], {
      cwd: ELECTRON_DIR,
      env,
      stdio: 'inherit',
      shell: false,
    });
  }
  return spawn(IS_WIN ? (process.env.ComSpec || 'cmd.exe') : 'npx', IS_WIN ? ['/d', '/s', '/c', 'npx', 'electron', '.'] : ['electron', '.'], {
    cwd: ELECTRON_DIR,
    env,
    stdio: 'inherit',
    shell: false,
  });
}

// ---- Main -------------------------------------------------------------------

async function main() {
  const serverBin = findServerBinary();
  if (!serverBin) {
    console.error('[dev_stack] Could not find ants_server binary. Build it first:');
    console.error('  cmake --build build --config Release --target ants_server -j8');
    process.exit(1);
  }

  const resultsDir = path.join(REPO_ROOT, '.local-server', 'results');
  fs.mkdirSync(resultsDir, { recursive: true });

  const { mapsDir, communityDir, demoMap } = resolveMapsConfig();
  const serverArgs = [
    '--maps', mapsDir,
    '--community-maps', communityDir,
    '--port', String(TCP_PORT),
    '--ws-port', String(WS_PORT),
    '--ctl-port', String(CTL_PORT),
    '--replay-port', String(REPLAY_PORT),
    '--demo-rooms', '64',
    '--demo-map', demoMap,
    '--demo-lobbies', '150',
    '--replay-demo',
    '--no-address-limits',
    '--results-dir', '.local-server/results',
  ];

  console.log(`[dev_stack] Starting ants_server: ${path.relative(REPO_ROOT, serverBin)}`);
  const serverProc = spawn(serverBin, serverArgs, {
    cwd: REPO_ROOT,
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  serverProc.stdout.on('data', (d) => process.stdout.write(`[ants_server] ${d}`));
  serverProc.stderr.on('data', (d) => process.stderr.write(`[ants_server] ${d}`));

  const devHub = createDevHub();
  let electronProc = null;
  let shuttingDown = false;

  const httpServer = http.createServer(async (req, res) => {
    if (req.method === 'OPTIONS') {
      addCorsHeaders(req, res);
      res.writeHead(204);
      res.end();
      return;
    }

    let parsedUrl;
    try {
      parsedUrl = new URL(req.url, `http://${HOST}:${PROXY_PORT}`);
    } catch (_err) {
      sendJson(req, res, 400, { error: 'Bad request' });
      return;
    }

    const p = parsedUrl.pathname;

    // 1. Built-in Local Dev Hub HTTP endpoints
    if (p.startsWith('/hub/')) {
      const handled = await devHub.handleHttp(req, res, parsedUrl);
      if (handled) return;
    }

    // 2. Replay/public door routes -> 127.0.0.1:4020
    if (
      p === '/lobbies' ||
      p === '/live' || p.startsWith('/live/') ||
      p === '/replays' || p.startsWith('/replays/') ||
      p === '/history' || p.startsWith('/history/') ||
      p === '/maps' || p.startsWith('/maps/')
    ) {
      proxyHttp(req, res, REPLAY_PORT);
      return;
    }

    // 3. Game WS door status routes -> 127.0.0.1:4002
    if (p === '/stats' || p === '/busy') {
      proxyHttp(req, res, WS_PORT);
      return;
    }

    // 4. Root dev stack health/info
    if (p === '/') {
      sendJson(req, res, 200, {
        ok: true,
        dev: true,
        serverUrl: `http://${HOST}:${PROXY_PORT}`,
        endpoints: ['/lobbies', '/live', '/replays', '/history', '/maps', '/stats', '/busy', '/ws', '/hub/ws', '/hub/login', '/hub/me', '/hub/logout'],
      });
      return;
    }

    sendJson(req, res, 404, { error: 'Not found', path: p });
  });

  httpServer.on('upgrade', (req, socket, head) => {
    let parsedUrl;
    try {
      parsedUrl = new URL(req.url, `http://${HOST}:${PROXY_PORT}`);
    } catch (_err) {
      socket.destroy();
      return;
    }
    const p = parsedUrl.pathname;
    if (p === '/hub/ws') {
      devHub.handleUpgrade(req, socket, head);
      return;
    }
    if (p === '/ws') {
      proxyRawWebSocket(req, socket, head, WS_PORT);
      return;
    }
    socket.destroy();
  });

  function shutdown(exitCode) {
    if (shuttingDown) return;
    shuttingDown = true;
    console.log('\n[dev_stack] Shutting down cleanly...');
    devHub.close();
    try {
      httpServer.close();
    } catch (_err) {}
    if (electronProc) killTree(electronProc);
    killTree(serverProc);
    process.exit(typeof exitCode === 'number' ? exitCode : 0);
  }

  process.on('SIGINT', () => shutdown(0));
  process.on('SIGTERM', () => shutdown(0));
  serverProc.on('exit', (code) => {
    if (!shuttingDown) {
      console.error(`[dev_stack] ants_server exited unexpectedly (code ${code}).`);
      shutdown(code || 1);
    }
  });

  await new Promise((resolve, reject) => {
    httpServer.once('error', reject);
    httpServer.listen(PROXY_PORT, HOST, resolve);
  });

  const ready = await waitForPort(REPLAY_PORT, '/lobbies', 10000);
  if (!ready) {
    console.error('[dev_stack] Timed out waiting for ants_server on port ' + REPLAY_PORT);
    shutdown(1);
    return;
  }

  console.log(`[dev_stack] Unified local server ready at http://${HOST}:${PROXY_PORT}`);
  console.log(`[dev_stack]   Game WS:   ws://${HOST}:${PROXY_PORT}/ws -> ${HOST}:${WS_PORT}`);
  console.log(`[dev_stack]   Dev Hub:   ws://${HOST}:${PROXY_PORT}/hub/ws (login: http://${HOST}:${PROXY_PORT}/hub/login)`);
  console.log(`[dev_stack]   API Proxy: /lobbies, /live, /replays, /history, /maps -> ${HOST}:${REPLAY_PORT}`);

  if (SERVER_ONLY) {
    console.log('[dev_stack] Running in --server-only mode. Press Ctrl+C to stop.');
    return;
  }

  console.log('[dev_stack] Launching Electron client...');
  electronProc = spawnElectron();
  electronProc.on('exit', (code) => {
    console.log(`[dev_stack] Electron exited (code ${code}).`);
    shutdown(code || 0);
  });
}

main().catch((err) => {
  console.error('[dev_stack] Fatal error:', err);
  process.exit(1);
});
