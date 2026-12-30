'use strict';

const fs = require('fs');
const path = require('path');
const { isLoopbackHost } = require('./server_policy');

const ALLOWED_SETTINGS_KEYS = new Set([
  'playerName',
  'usernameConfigured',
  'lobbyViewMode',
  'theme',
  'displayMode',
  'resolution',
  'displayIndex',
  'graphicsQuality',
  'shadows',
  'fpsLimit',
  'zoomEnabled',
  'showFps',
  'showPing',
  'autoMinimizeOnLaunch',
  'launchAtLogin',
  'inlineViewer',
  'closeAction',
  'startCardSeconds',
  'hideTutorialBanner',
  'lobbySoundPack',
  'uiAudioVolume',
  'uiAudioMuted',
  'notifyJoinSound',
  'notifyLeaveSound',
  'notifyLobbyChatSound',
  'inputDevice',
  'gamepadDeadzone',
  'gamepadSensitivity',
  'gamepadGlyphs',
]);

const ALLOWED_CLOSE_ACTIONS = new Set(['ask', 'tray', 'quit']);
const ALLOWED_CLOSE_PROMPT_ACTIONS = new Set(['tray', 'quit', 'cancel']);

const ALLOWED_PERMISSIONS = new Set(['clipboard-sanitized-write']);

const DISCORD_AUTH_HOSTS = new Set(['discord.com', 'discordapp.com']);

function normalizeCloseAction(raw, fallback = 'ask') {
  if (typeof raw === 'string') {
    const clean = raw.trim().toLowerCase();
    if (ALLOWED_CLOSE_ACTIONS.has(clean)) return clean;
  }
  return fallback;
}

function resolveCloseBehavior(input) {
  const opts = input && typeof input === 'object' ? input : {};
  if (opts.isQuitting) {
    return {
      ok: true,
      action: 'allow',
      preventDefault: false,
      shouldQuit: false,
      shouldHideToTray: false,
      shouldPrompt: false,
      persistCloseAction: null,
    };
  }

  if (
    Object.prototype.hasOwnProperty.call(opts, 'promptAction') ||
    Object.prototype.hasOwnProperty.call(opts, 'action')
  ) {
    const rawChoice = opts.promptAction !== undefined ? opts.promptAction : opts.action;
    const choice = typeof rawChoice === 'string' ? rawChoice.trim().toLowerCase() : '';
    if (!ALLOWED_CLOSE_PROMPT_ACTIONS.has(choice)) {
      return {
        ok: false,
        action: 'invalid',
        preventDefault: true,
        shouldQuit: false,
        shouldHideToTray: false,
        shouldPrompt: false,
        persistCloseAction: null,
      };
    }
    const remember = Boolean(opts.remember);
    if (choice === 'cancel') {
      return {
        ok: true,
        action: 'cancel',
        preventDefault: true,
        shouldQuit: false,
        shouldHideToTray: false,
        shouldPrompt: false,
        persistCloseAction: null,
      };
    }
    if (choice === 'tray') {
      return {
        ok: true,
        action: 'tray',
        preventDefault: true,
        shouldQuit: false,
        shouldHideToTray: true,
        shouldPrompt: false,
        persistCloseAction: remember ? 'tray' : null,
      };
    }
    return {
      ok: true,
      action: 'quit',
      preventDefault: false,
      shouldQuit: true,
      shouldHideToTray: false,
      shouldPrompt: false,
      persistCloseAction: remember ? 'quit' : null,
    };
  }

  const closeAction = normalizeCloseAction(opts.closeAction, 'ask');
  if (closeAction === 'quit') {
    return {
      ok: true,
      action: 'quit',
      preventDefault: false,
      shouldQuit: true,
      shouldHideToTray: false,
      shouldPrompt: false,
      persistCloseAction: null,
    };
  }
  if (closeAction === 'tray') {
    return {
      ok: true,
      action: 'tray',
      preventDefault: true,
      shouldQuit: false,
      shouldHideToTray: true,
      shouldPrompt: false,
      persistCloseAction: null,
    };
  }
  return {
    ok: true,
    action: 'ask',
    preventDefault: true,
    shouldQuit: false,
    shouldHideToTray: false,
    shouldPrompt: true,
    persistCloseAction: null,
  };
}

function sanitizeSettingsPatch(patch) {
  const out = {};
  if (!patch || typeof patch !== 'object' || Array.isArray(patch)) return out;
  for (const key of Object.keys(patch)) {
    if (!ALLOWED_SETTINGS_KEYS.has(key)) continue;
    if (key === 'closeAction') {
      const normalized = normalizeCloseAction(patch[key], '');
      if (normalized) {
        out.closeAction = normalized;
      }
      continue;
    }
    if (key === 'hideTutorialBanner' || key === 'launchAtLogin' || key === 'inlineViewer') {
      out[key] = Boolean(patch[key]);
      continue;
    }
    if (key === 'lobbySoundPack') {
      if (['classic', 'tactical', 'retro', 'soft', 'muted'].includes(patch[key])) out[key] = patch[key];
      continue;
    }
    if (key === 'uiAudioVolume') {
      const n = Number(patch[key]);
      if (Number.isFinite(n)) {
        out.uiAudioVolume = Math.max(0, Math.min(100, Math.round(n)));
      }
      continue;
    }
    if (key === 'inputDevice') {
      if (typeof patch[key] === 'string') {
        const trimmed = patch[key].trim();
        const lower = trimmed.toLowerCase();
        if (lower === 'kbm' || lower === 'auto') {
          out.inputDevice = lower;
        } else if (lower.startsWith('device:')) {
          const name = trimmed.slice(7).trim();
          if (name && name.length <= 128 && /^[\x20-\x7e]+$/.test(name)) {
            out.inputDevice = `device:${name}`;
          }
        }
      }
      continue;
    }
    if (key === 'gamepadDeadzone') {
      const n = Number(patch[key]);
      if (Number.isFinite(n)) {
        out.gamepadDeadzone = Math.max(5, Math.min(45, Math.round(n)));
      }
      continue;
    }
    if (key === 'gamepadSensitivity') {
      const n = Number(patch[key]);
      if (Number.isFinite(n)) {
        out.gamepadSensitivity = Math.max(10, Math.min(100, Math.round(n)));
      }
      continue;
    }
    if (key === 'gamepadGlyphs') {
      const raw = typeof patch[key] === 'string' ? patch[key].trim().toLowerCase() : '';
      if (raw === 'auto' || raw === 'xbox' || raw === 'playstation' || raw === 'nintendo') {
        out.gamepadGlyphs = raw;
      }
      continue;
    }
    if (
      key === 'uiAudioMuted' ||
      key === 'notifyJoinSound' ||
      key === 'notifyLeaveSound' ||
      key === 'notifyLobbyChatSound'
    ) {
      out[key] = Boolean(patch[key]);
      continue;
    }
    out[key] = patch[key];
  }
  return out;
}

function isSafeExternalUrl(rawUrl, options) {
  if (typeof rawUrl !== 'string') return false;
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.length > 2048) return false;
  if (trimmed.includes('\\') || /[\x00-\x1f\x7f]/.test(trimmed)) return false;
  if (/^\/\//.test(trimmed)) return false;

  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return false;
  }
  if (parsed.username || parsed.password) return false;
  if (!parsed.hostname) return false;

  const isPackaged = Boolean(options && options.isPackaged);
  if (isPackaged) {
    if (parsed.protocol !== 'https:') return false;
    if (isLoopbackHost(parsed.hostname)) return false;
    return true;
  }
  return parsed.protocol === 'https:' || parsed.protocol === 'http:';
}

const TRUSTED_EXTERNAL_HOSTS = new Set([
  'playants.org',
  'play.playants.org',
  'beta.playants.org',
  'discord.com',
  'discord.gg',
]);

function isAllowlistedExternalUrl(rawUrl, options) {
  if (!isSafeExternalUrl(rawUrl, options)) return false;
  let parsed;
  try {
    parsed = new URL(String(rawUrl).trim());
  } catch (_err) {
    return false;
  }
  const host = parsed.hostname.toLowerCase().replace(/\.+$/, '');
  const isPackaged = Boolean(options && options.isPackaged);
  if (!isPackaged && isLoopbackHost(host)) return true;
  if (TRUSTED_EXTERNAL_HOSTS.has(host) || host.endsWith('.playants.org')) return true;
  if (host === 'github.com' && /^\/dchadd427\/ants(?:-3d|-dist)?(?:\/|$)/i.test(parsed.pathname || '')) return true;
  return false;
}

function isDiscordAuthHost(hostname) {
  const h = String(hostname || '').trim().toLowerCase().replace(/\.+$/, '');
  if (!h) return false;
  if (DISCORD_AUTH_HOSTS.has(h)) return true;
  return h.endsWith('.discord.com') || h.endsWith('.discordapp.com');
}

function isAllowedAuthNavUrl(rawUrl, serverOrigin, options) {
  if (typeof rawUrl !== 'string') return false;
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.includes('\\') || /[\x00-\x1f\x7f]/.test(trimmed)) return false;

  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return false;
  }
  if (parsed.username || parsed.password) return false;
  if (serverOrigin && parsed.origin === serverOrigin) {
    const isPackaged = Boolean(options && options.isPackaged);
    if (isPackaged && parsed.protocol !== 'https:') return false;
    return true;
  }
  if (parsed.protocol === 'https:' && isDiscordAuthHost(parsed.hostname)) {
    return true;
  }
  return false;
}

function isAllowedAdminNavUrl(rawUrl, serverOrigin, options) {
  if (typeof rawUrl !== 'string') return false;
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.includes('\\') || /[\x00-\x1f\x7f]/.test(trimmed)) return false;

  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return false;
  }
  if (parsed.username || parsed.password) return false;
  if (serverOrigin && parsed.origin === serverOrigin) {
    const isPackaged = Boolean(options && options.isPackaged);
    if (isPackaged && parsed.protocol !== 'https:') return false;
    const p = parsed.pathname || '';
    if (p === '/admin' || p.startsWith('/admin/')) return true;
    if (p === '/hub/login' || p.startsWith('/hub/login/') || p === '/hub/callback' || p === '/hub/done') {
      return true;
    }
    return false;
  }
  if (parsed.protocol === 'https:' && isDiscordAuthHost(parsed.hostname)) {
    return true;
  }
  return false;
}

function normalizeFileUrlForCompare(rawUrl) {
  if (typeof rawUrl !== 'string' || !rawUrl.trim()) return '';
  let parsed;
  try {
    parsed = new URL(rawUrl.trim());
  } catch (_err) {
    return '';
  }
  if (parsed.protocol !== 'file:') return '';
  if (parsed.search) return '';
  parsed.hash = '';
  const href = parsed.href;
  return process.platform === 'win32' ? href.toLowerCase() : href;
}

function isAllowedMainRendererUrl(rawUrl, expectedRendererFileUrl) {
  const actual = normalizeFileUrlForCompare(rawUrl);
  const expected = normalizeFileUrlForCompare(expectedRendererFileUrl);
  return Boolean(actual && expected && actual === expected);
}

function isAuthorizedIpcEvent(event, mainWindow, expectedRendererFileUrl) {
  if (!event || !mainWindow || (typeof mainWindow.isDestroyed === 'function' && mainWindow.isDestroyed())) {
    return false;
  }
  if (!mainWindow.webContents || event.sender !== mainWindow.webContents) {
    return false;
  }
  const frame = event.senderFrame;
  if (!frame) return false;
  if (mainWindow.webContents.mainFrame && frame !== mainWindow.webContents.mainFrame) {
    return false;
  }
  return isAllowedMainRendererUrl(frame.url, expectedRendererFileUrl);
}

function isPermissionAllowed(webContents, permission, mainWindow, expectedRendererFileUrl, details) {
  let allowed = ALLOWED_PERMISSIONS.has(permission);
  if (!allowed && permission === 'audioCapture') {
    allowed = true;
  } else if (!allowed && permission === 'media') {
    const mediaTypes = details && Array.isArray(details.mediaTypes) ? details.mediaTypes : null;
    if (mediaTypes && mediaTypes.length > 0 && mediaTypes.every((t) => t === 'audio')) {
      allowed = true;
    } else if (!mediaTypes && details && details.mediaType === 'audio') {
      allowed = true;
    }
  }
  if (!allowed) return false;
  if (details && typeof details.isMainFrame === 'boolean' && !details.isMainFrame) return false;
  if (!mainWindow || (typeof mainWindow.isDestroyed === 'function' && mainWindow.isDestroyed())) return false;
  if (!webContents || webContents !== mainWindow.webContents) return false;
  const currentUrl = typeof webContents.getURL === 'function' ? webContents.getURL() : '';
  return isAllowedMainRendererUrl(currentUrl, expectedRendererFileUrl);
}

function buildTextContextMenuTemplate(params) {
  const p = params && typeof params === 'object' ? params : {};
  const flags = p.editFlags && typeof p.editFlags === 'object' ? p.editFlags : {};
  const isEditable = Boolean(p.isEditable);
  const selectedText = typeof p.selectionText === 'string' ? p.selectionText : '';
  const hasSelection = selectedText.trim().length > 0;
  if (!isEditable && !hasSelection) return [];

  const template = [];
  if (isEditable) {
    template.push(
      { role: 'cut', enabled: flags.canCut !== undefined ? Boolean(flags.canCut) : hasSelection },
      { role: 'copy', enabled: flags.canCopy !== undefined ? Boolean(flags.canCopy) : hasSelection },
      { role: 'paste', enabled: flags.canPaste !== undefined ? Boolean(flags.canPaste) : true },
      { type: 'separator' },
      { role: 'selectAll', enabled: flags.canSelectAll !== undefined ? Boolean(flags.canSelectAll) : true }
    );
  } else {
    template.push(
      { role: 'copy', enabled: flags.canCopy !== undefined ? Boolean(flags.canCopy) : true },
      { role: 'selectAll', enabled: flags.canSelectAll !== undefined ? Boolean(flags.canSelectAll) : true }
    );
  }
  return template;
}

function validateCompanionHost(hostHeader, port) {
  if (typeof hostHeader !== 'string') return false;
  const normalized = hostHeader.trim().toLowerCase();
  return normalized === `127.0.0.1:${port}` || normalized === `localhost:${port}`;
}

function isSameOriginAsBase(targetUrl, baseUrl) {
  if (typeof targetUrl !== 'string' || typeof baseUrl !== 'string') return false;
  const rawTarget = targetUrl.trim();
  const rawBase = baseUrl.trim();
  if (!rawTarget || !rawBase || rawTarget.includes('\\') || rawBase.includes('\\')) return false;
  let parsedTarget;
  let parsedBase;
  try {
    parsedTarget = new URL(rawTarget);
    parsedBase = new URL(rawBase);
  } catch (_err) {
    return false;
  }
  if (parsedTarget.username || parsedTarget.password || parsedBase.username || parsedBase.password) {
    return false;
  }
  const normProto = (p) => (p === 'wss:' ? 'https:' : p === 'ws:' ? 'http:' : p);
  const tProto = normProto(parsedTarget.protocol);
  const bProto = normProto(parsedBase.protocol);
  if ((tProto !== 'http:' && tProto !== 'https:') || tProto !== bProto) {
    return false;
  }
  return parsedTarget.host.toLowerCase() === parsedBase.host.toLowerCase();
}

function sanitizeDeepLinkRoomStrict(raw) {
  if (typeof raw !== 'string') return '';
  const clean = raw.trim();
  return /^[A-Za-z0-9][A-Za-z0-9_-]{0,31}$/.test(clean) ? clean : '';
}

function parseDeepLinkUrlSafe(rawUrl) {
  if (typeof rawUrl !== 'string') return null;
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.length > 512) return null;
  if (trimmed.includes('\\') || /[\x00-\x1f\x7f]/.test(trimmed)) return null;
  if (!/^ants3d:\/\//i.test(trimmed)) return null;

  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return null;
  }
  if (parsed.protocol !== 'ants3d:') return null;
  if (parsed.username || parsed.password) return null;

  const host = (parsed.hostname || '').toLowerCase();
  const pathParts = (parsed.pathname || '')
    .split('/')
    .map((p) => p.trim())
    .filter(Boolean);

  if (host === 'join') {
    const rawCandidate = pathParts.length > 0 ? pathParts[0] : parsed.searchParams.get('room') || '';
    if (pathParts.length > 1) return null;
    const room = sanitizeDeepLinkRoomStrict(rawCandidate);
    if (!room) return null;
    return { action: 'join', room };
  }
  if (host === 'open' || host === '') {
    if (pathParts.length > 0) return null;
    const rawRoom = parsed.searchParams.get('room');
    if (rawRoom !== null && rawRoom !== '') {
      const room = sanitizeDeepLinkRoomStrict(rawRoom);
      if (!room) return null;
      return { action: 'join', room };
    }
    return { action: 'open', room: '' };
  }
  return null;
}

const HUB_CHAT_IMAGE_PATH_RE = /^\/hub\/img\/[0-9a-f]{32}(?:\.t)?\.(?:jpg|png|gif)$/;
const HUB_CHAT_FULL_IMAGE_PATH_RE = /^\/hub\/img\/[0-9a-f]{32}\.(?:jpg|png|gif)$/;
const HUB_PIC_PATH_RE = /^\/hub\/pic\/[0-9a-f]{32}\.png$/;
const HUB_CHAT_IMAGE_MAX_UPLOAD_BYTES = 4 * 1024 * 1024;

function isHubChatImageUrl(rawUrl, serverOrigin, fullOnly) {
  if (typeof rawUrl !== 'string' || typeof serverOrigin !== 'string' || !serverOrigin.trim()) {
    return false;
  }
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.includes('\\') || /[\x00-\x1f\x7f]/.test(trimmed)) return false;
  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return false;
  }
  if (parsed.username || parsed.password || parsed.search) return false;
  if (parsed.origin !== serverOrigin.trim()) return false;
  const re = fullOnly ? HUB_CHAT_FULL_IMAGE_PATH_RE : HUB_CHAT_IMAGE_PATH_RE;
  return re.test(parsed.pathname);
}

function isHubPictureUrl(rawUrl, serverOrigin) {
  if (typeof rawUrl !== 'string' || typeof serverOrigin !== 'string' || !serverOrigin.trim()) {
    return false;
  }
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.includes('\\') || /[\x00-\x1f\x7f]/.test(trimmed)) return false;
  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return false;
  }
  if (parsed.username || parsed.password || parsed.search || parsed.hash) return false;
  if (parsed.origin !== serverOrigin.trim()) return false;
  return HUB_PIC_PATH_RE.test(parsed.pathname);
}

function hasValidChatImageMagic(rawBytes) {
  if (!rawBytes) return false;
  let bytes = null;
  if (Buffer.isBuffer(rawBytes)) bytes = rawBytes;
  else if (rawBytes instanceof Uint8Array) bytes = rawBytes;
  else if (rawBytes instanceof ArrayBuffer) bytes = new Uint8Array(rawBytes);
  if (!bytes || bytes.byteLength < 12 || bytes.byteLength > HUB_CHAT_IMAGE_MAX_UPLOAD_BYTES) {
    return false;
  }
  // PNG: \x89PNG\r\n\x1a\n
  if (
    bytes[0] === 0x89 && bytes[1] === 0x50 && bytes[2] === 0x4e && bytes[3] === 0x47 &&
    bytes[4] === 0x0d && bytes[5] === 0x0a && bytes[6] === 0x1a && bytes[7] === 0x0a
  ) {
    return true;
  }
  // JPEG: \xff\xd8\xff
  if (bytes[0] === 0xff && bytes[1] === 0xd8 && bytes[2] === 0xff) {
    return true;
  }
  // GIF87a / GIF89a
  if (
    bytes[0] === 0x47 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x38 &&
    (bytes[4] === 0x37 || bytes[4] === 0x39) && bytes[5] === 0x61
  ) {
    return true;
  }
  // RIFF....WEBP
  if (
    bytes[0] === 0x52 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x46 &&
    bytes[8] === 0x57 && bytes[9] === 0x45 && bytes[10] === 0x42 && bytes[11] === 0x50
  ) {
    return true;
  }
  return false;
}

function deleteHeaderCaseInsensitive(headers, targetLower) {
  for (const key of Object.keys(headers)) {
    if (key.toLowerCase() === targetLower) delete headers[key];
  }
}

const GAME_WS_SHARD_PATH_RE = /^\/ws\/[a-z0-9_-]{1,32}$/;

function isGameWsPath(pathname) {
  return typeof pathname === 'string' && (pathname === '/ws' || GAME_WS_SHARD_PATH_RE.test(pathname));
}

function isMapMakerUrl(rawUrl, serverOrigin) {
  if (typeof rawUrl !== 'string' || !rawUrl || !serverOrigin) return false;
  if (!isSameOriginAsBase(rawUrl, serverOrigin)) return false;
  try {
    const parsed = new URL(rawUrl);
    return /^\/mapmaker(?:\/|$)/i.test(parsed.pathname);
  } catch (_err) {
    return false;
  }
}

function isMapMakerAiPath(pathname) {
  return pathname === '/hub/ai/keys' || pathname === '/hub/ai/keys/revoke' || pathname === '/hub/ai/ws';
}

function attachHubSessionCookie(headers, cookieHeader) {
  const cleanCookie = typeof cookieHeader === 'string' ? cookieHeader.trim() : '';
  if (!cleanCookie) return;
  let cookieKey = '';
  for (const key of Object.keys(headers)) {
    if (key.toLowerCase() === 'cookie') cookieKey = key;
  }
  const existingCookie = cookieKey ? String(headers[cookieKey] || '').trim() : '';
  // The request may have been prepared before login completed. Use the same
  // current session as /hub/me, preserving unrelated browser cookies.
  const other = existingCookie.split(';').map(part => part.trim())
    .filter(part => part && !/^(?:__Host-ants_hub|ants_hub|ants_dev_user)=/.test(part));
  if (cookieKey && cookieKey !== 'Cookie') delete headers[cookieKey];
  headers.Cookie = [...other, cleanCookie].join('; ');
}

function stripFrameAncestorsDirective(cspValue) {
  if (typeof cspValue !== 'string') return cspValue;
  return cspValue
    .split(';')
    .map((part) => part.trim())
    .filter((part) => part && !/^frame-ancestors(?:\s|$)/i.test(part))
    .join('; ');
}

function applyDesktopWsBeforeSendHeaders(details, options) {
  const headers = details && details.requestHeaders ? { ...details.requestHeaders } : {};
  const opts = options && typeof options === 'object' ? options : {};
  const mainWindowId = opts.mainWindowId;
  const mainFrame = opts.mainFrame || null;
  const httpOrigin = opts.httpOrigin || '';

  if (
    mainWindowId === null ||
    mainWindowId === undefined ||
    !details ||
    details.webContentsId !== mainWindowId
  ) {
    return headers;
  }

  let pathname = '';
  let parsedUrl = null;
  try {
    parsedUrl = new URL(details.url);
    pathname = parsedUrl.pathname;
  } catch (_err) {
    return headers;
  }

  let originKey = '';
  for (const key of Object.keys(headers)) {
    if (key.toLowerCase() === 'origin') originKey = key;
  }
  const curOrigin = originKey ? String(headers[originKey] || '').trim().toLowerCase() : '';
  const rtype = typeof details.resourceType === 'string' ? details.resourceType : '';

  // Map Maker "Connect an AI" (/hub/ai/keys, /hub/ai/keys/revoke, /hub/ai/ws):
  // Scoped strictly to the embedded /mapmaker subFrame inside mainWindow on serverOrigin.
  // Chromium omits SameSite=Strict hub cookies inside an iframe whose top-level ancestor is file://,
  // and nginx/hub require Sec-Fetch-Site: same-origin.
  if (isMapMakerAiPath(pathname)) {
    if (
      !httpOrigin ||
      !isSameOriginAsBase(details.url, httpOrigin) ||
      parsedUrl.search ||
      !mainFrame ||
      !details.frame ||
      details.frame === mainFrame ||
      !isMapMakerUrl(details.frame.url, httpOrigin)
    ) {
      return headers;
    }
    const expectedType = pathname === '/hub/ai/ws' ? 'webSocket' : 'xhr';
    if (rtype && rtype !== expectedType) {
      return headers;
    }
    const expectedOrigin = httpOrigin.toLowerCase();
    if (curOrigin && curOrigin !== expectedOrigin) {
      return headers;
    }
    deleteHeaderCaseInsensitive(headers, 'sec-fetch-site');
    headers['Sec-Fetch-Site'] = 'same-origin';
    attachHubSessionCookie(headers, opts.cookieHeader);
    return headers;
  }

  if (mainFrame && details.frame && details.frame !== mainFrame) {
    return headers;
  }

  if (isGameWsPath(pathname)) {
    if (httpOrigin && isSameOriginAsBase(details.url, httpOrigin)) {
      if (!curOrigin || curOrigin === 'file://' || curOrigin === 'null') {
        if (originKey) delete headers[originKey];
        // The edge authenticates this request and strips the cookie before forwarding.
        if (mainFrame && details.frame === mainFrame && rtype === 'webSocket' && !parsedUrl.search) {
          attachHubSessionCookie(headers, opts.cookieHeader);
        }
      }
    }
    return headers;
  }

  if (pathname === '/hub/ws') {
    if (!httpOrigin || !isSameOriginAsBase(details.url, httpOrigin)) {
      return headers;
    }
    if (!curOrigin || curOrigin === 'file://' || curOrigin === 'null') {
      if (originKey) delete headers[originKey];
      deleteHeaderCaseInsensitive(headers, 'sec-fetch-site');
      // Use the native handshake for desktop guests. Cookie sessions require Origin.
      if (!opts.cookieHeader && !Object.keys(headers).some(key => key.toLowerCase() === 'cookie')) {
        return headers;
      }
      headers.Origin = httpOrigin;
      headers['Sec-Fetch-Site'] = 'same-origin';
    }
    if (httpOrigin) {
      attachHubSessionCookie(headers, opts.cookieHeader);
    }
    return headers;
  }

  // Scoped strictly to mainWindow + mainFrame + exact /hub/img/<32hex>(.t)?.<jpg|png|gif> or /hub/pic/<32hex>.png on serverOrigin
  const isImgResource = !rtype || rtype === 'image' || rtype === 'xhr';
  if (
    isImgResource &&
    (!mainFrame || details.frame === mainFrame) &&
    (isHubChatImageUrl(details.url, httpOrigin, false) || isHubPictureUrl(details.url, httpOrigin))
  ) {
    deleteHeaderCaseInsensitive(headers, 'sec-fetch-site');
    headers['Sec-Fetch-Site'] = 'same-origin';
    return headers;
  }

  return headers;
}

function applyMapMakerEmbedResponseHeaders(details, options) {
  const headers = details && details.responseHeaders ? { ...details.responseHeaders } : {};
  const opts = options && typeof options === 'object' ? options : {};
  const mainWindowId = opts.mainWindowId;

  if (
    mainWindowId === null ||
    mainWindowId === undefined ||
    !details ||
    details.webContentsId !== mainWindowId
  ) {
    return headers;
  }

  for (const key of Object.keys(headers)) {
    const lower = key.toLowerCase();
    if (lower === 'x-frame-options') {
      delete headers[key];
    } else if (lower === 'content-security-policy' && Array.isArray(headers[key])) {
      // Strip frame-ancestors cleanly rather than rewriting to `frame-ancestors *`:
      // per W3C CSP, `*` excludes `file:`, which blocks the packaged Electron renderer
      // from embedding /mapmaker?embed=1. All other CSP directives stay intact.
      const cleaned = headers[key]
        .map((val) => (typeof val === 'string' ? stripFrameAncestorsDirective(val) : val))
        .filter((val) => (typeof val === 'string' ? val.length > 0 : true));
      if (cleaned.length > 0) {
        headers[key] = cleaned;
      } else {
        delete headers[key];
      }
    }
  }
  return headers;
}

function applyDesktopResponseHeaders(details, options) {
  const headers = details && details.responseHeaders ? { ...details.responseHeaders } : {};
  const opts = options && typeof options === 'object' ? options : {};
  const mainWindowId = opts.mainWindowId;
  const mainFrame = opts.mainFrame || null;
  const serverOrigin = typeof opts.serverOrigin === 'string' ? opts.serverOrigin.trim() : '';

  if (
    mainWindowId === null ||
    mainWindowId === undefined ||
    !details ||
    details.webContentsId !== mainWindowId ||
    typeof details.url !== 'string'
  ) {
    return headers;
  }

  let parsed;
  try {
    parsed = new URL(details.url);
  } catch (_err) {
    return headers;
  }
  if (serverOrigin && parsed.origin !== serverOrigin) {
    return headers;
  }

  const rtype = typeof details.resourceType === 'string' ? details.resourceType : '';
  const query = parsed.searchParams;
  const viewer = rtype === 'subFrame' && serverOrigin && parsed.pathname === '/play' &&
    query.size === 2 && query.get('embed') === '1' && (query.get('replay') || query.get('spectate'));
  if (viewer) return applyMapMakerEmbedResponseHeaders(details, options);

  if ((!rtype || rtype === 'subFrame') && /^\/mapmaker(?:\/|$)/i.test(parsed.pathname)) {
    return applyMapMakerEmbedResponseHeaders(details, options);
  }

  if (
    (rtype === 'image' || rtype === 'xhr') &&
    (!mainFrame || details.frame === mainFrame) &&
    (isHubChatImageUrl(details.url, serverOrigin || parsed.origin, false) ||
      isHubPictureUrl(details.url, serverOrigin || parsed.origin))
  ) {
    // Allow file:// Electron renderer to render validated hub images and avatars while keeping CSP sandbox & nosniff intact.
    deleteHeaderCaseInsensitive(headers, 'cross-origin-resource-policy');
    headers['Cross-Origin-Resource-Policy'] = ['cross-origin'];
    return headers;
  }

  return headers;
}

function findGameBinarySafe(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const isPackaged = Boolean(opts.isPackaged);
  const resourcesPath = typeof opts.resourcesPath === 'string' ? opts.resourcesPath : '';
  const repoRoot = typeof opts.repoRoot === 'string' ? opts.repoRoot : '';
  const platform = typeof opts.platform === 'string' ? opts.platform : process.platform;
  const configuredPath = typeof opts.configuredPath === 'string' ? opts.configuredPath : '';
  const isFileFn =
    typeof opts.isFileFn === 'function'
      ? opts.isFileFn
      : (p) => {
          if (!p || typeof p !== 'string') return false;
          try {
            return fs.statSync(p).isFile();
          } catch (_err) {
            return false;
          }
        };

  if (isPackaged) {
    if (!resourcesPath) return '';
    const exeName = platform === 'win32' ? 'ants.exe' : 'ants';
    const packagedCandidates = [
      path.join(resourcesPath, 'bin', exeName),
      path.join(resourcesPath, exeName),
      path.join(resourcesPath, 'game', exeName),
    ];
    for (const candidate of packagedCandidates) {
      if (isFileFn(candidate)) return candidate;
    }
    return '';
  }

  if (configuredPath && isFileFn(configuredPath)) {
    return path.resolve(configuredPath);
  }

  const winCandidates = [
    resourcesPath ? path.join(resourcesPath, 'bin', 'ants.exe') : '',
    repoRoot ? path.join(repoRoot, 'build', 'src', 'ants_app', 'Release', 'ants.exe') : '',
    repoRoot ? path.join(repoRoot, 'build', 'src', 'ants_app', 'Debug', 'ants.exe') : '',
    repoRoot ? path.join(repoRoot, 'build', 'Release', 'ants.exe') : '',
    repoRoot ? path.join(repoRoot, 'build', 'ants.exe') : '',
    repoRoot ? path.join(repoRoot, 'ants.exe') : '',
  ];
  const posixCandidates = [
    resourcesPath ? path.join(resourcesPath, 'bin', 'ants') : '',
    repoRoot ? path.join(repoRoot, 'build', 'src', 'ants_app', 'ants') : '',
    repoRoot ? path.join(repoRoot, 'build', 'src', 'ants_app', 'Release', 'ants') : '',
    repoRoot ? path.join(repoRoot, 'build', 'ants') : '',
    repoRoot ? path.join(repoRoot, 'ants') : '',
  ];
  const ordered =
    platform === 'win32'
      ? [...winCandidates, ...posixCandidates]
      : [...posixCandidates, ...winCandidates];

  for (const candidate of ordered) {
    if (candidate && isFileFn(candidate)) return candidate;
  }
  return '';
}

const RELEASE_REPO_BASE_URL = 'https://github.com/dchadd427/ants/releases';
const RELEASE_LATEST_URL = `${RELEASE_REPO_BASE_URL}/latest`;
const RELEASE_SEMVER_RE = /^(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$/;
const RELEASE_PATH_RE = /^\/dchadd427\/ants\/releases\/(?:latest|tag\/v(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?)$/;

function parseCodesignHasDeveloperId(output) {
  if (typeof output !== 'string' || !output.trim()) return false;
  const normalized = output.replace(/\r\n?/g, '\n');
  if (/^Signature=adhoc(?:\s|$)/mi.test(normalized)) return false;
  return /^Authority=Developer ID Application:/m.test(normalized);
}

function buildValidatedReleaseUrl(version) {
  if (typeof version === 'string') {
    const cleaned = version.trim().replace(/^v/i, '');
    if (RELEASE_SEMVER_RE.test(cleaned)) {
      return `${RELEASE_REPO_BASE_URL}/tag/v${cleaned}`;
    }
  }
  return RELEASE_LATEST_URL;
}

function isAllowedReleaseDownloadUrl(rawUrl) {
  if (typeof rawUrl !== 'string') return false;
  if (/[\x00-\x1f\x7f]/.test(rawUrl)) return false;
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.length > 256) return false;
  if (trimmed.includes('\\')) return false;
  if (trimmed.includes('?') || trimmed.includes('#')) return false;

  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return false;
  }
  if (parsed.protocol !== 'https:') return false;
  if (parsed.username || parsed.password) return false;
  if (parsed.hostname.toLowerCase() !== 'github.com') return false;
  if (parsed.port) return false;
  if (parsed.search || parsed.hash) return false;
  return RELEASE_PATH_RE.test(parsed.pathname);
}

function shouldUseManualMacUpdate(options) {
  const opts = options && typeof options === 'object' ? options : {};
  if (opts.platform !== 'darwin') return false;
  if (!opts.isPackaged) return false;
  return !Boolean(opts.hasDeveloperIdCert);
}

module.exports = {
  ALLOWED_SETTINGS_KEYS,
  ALLOWED_CLOSE_ACTIONS,
  ALLOWED_CLOSE_PROMPT_ACTIONS,
  ALLOWED_PERMISSIONS,
  normalizeCloseAction,
  resolveCloseBehavior,
  sanitizeSettingsPatch,
  isSafeExternalUrl,
  isAllowlistedExternalUrl,
  isDiscordAuthHost,
  isAllowedAuthNavUrl,
  isAllowedAdminNavUrl,
  isAllowedMainRendererUrl,
  isAuthorizedIpcEvent,
  isPermissionAllowed,
  buildTextContextMenuTemplate,
  validateCompanionHost,
  isSameOriginAsBase,
  sanitizeDeepLinkRoomStrict,
  parseDeepLinkUrlSafe,
  HUB_CHAT_IMAGE_PATH_RE,
  HUB_CHAT_FULL_IMAGE_PATH_RE,
  HUB_PIC_PATH_RE,
  HUB_CHAT_IMAGE_MAX_UPLOAD_BYTES,
  GAME_WS_SHARD_PATH_RE,
  isGameWsPath,
  isHubChatImageUrl,
  isHubPictureUrl,
  hasValidChatImageMagic,
  applyDesktopWsBeforeSendHeaders,
  applyMapMakerEmbedResponseHeaders,
  applyDesktopResponseHeaders,
  findGameBinarySafe,
  parseCodesignHasDeveloperId,
  buildValidatedReleaseUrl,
  isAllowedReleaseDownloadUrl,
  shouldUseManualMacUpdate,
};
