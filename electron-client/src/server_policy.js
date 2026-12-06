'use strict';

const DEFAULT_SERVER_URL = 'https://beta.playants.org';
const DEV_COMPANION_ORIGINS = ['http://127.0.0.1:8080', 'http://localhost:8080'];

function parseIpv4Bytes(host) {
  const parts = host.split('.');
  if (parts.length !== 4) return null;
  const out = [];
  for (const part of parts) {
    if (!/^\d{1,3}$/.test(part)) return null;
    const n = Number(part);
    if (!Number.isInteger(n) || n < 0 || n > 255) return null;
    out.push(n);
  }
  return out;
}

function parseIpv6Bytes(raw) {
  if (!raw.includes(':')) return null;
  let host = raw;
  const doubleColonParts = host.split('::');
  if (doubleColonParts.length > 2) return null;

  const parseSide = (side) => {
    if (!side) return [];
    const tokens = side.split(':');
    const words = [];
    for (let i = 0; i < tokens.length; i++) {
      const tok = tokens[i];
      if (tok.includes('.')) {
        if (i !== tokens.length - 1) return null;
        const v4 = parseIpv4Bytes(tok);
        if (!v4) return null;
        words.push((v4[0] << 8) | v4[1], (v4[2] << 8) | v4[3]);
      } else {
        if (!/^[0-9a-f]{1,4}$/.test(tok)) return null;
        words.push(parseInt(tok, 16));
      }
    }
    return words;
  };

  let words;
  if (doubleColonParts.length === 2) {
    const left = parseSide(doubleColonParts[0]);
    const right = parseSide(doubleColonParts[1]);
    if (!left || !right) return null;
    const missing = 8 - (left.length + right.length);
    if (missing < 1) return null;
    words = [...left, ...new Array(missing).fill(0), ...right];
  } else {
    words = parseSide(host);
    if (!words || words.length !== 8) return null;
  }

  const bytes = new Uint8Array(16);
  for (let i = 0; i < 8; i++) {
    bytes[i * 2] = (words[i] >> 8) & 0xff;
    bytes[i * 2 + 1] = words[i] & 0xff;
  }
  return bytes;
}

function isLoopbackHost(rawHost) {
  if (typeof rawHost !== 'string') return false;
  let host = rawHost.trim().toLowerCase();
  if (!host) return false;

  if (host.startsWith('[') && host.endsWith(']')) {
    host = host.slice(1, -1).trim();
  }
  const zoneIdx = host.indexOf('%');
  if (zoneIdx !== -1) {
    host = host.slice(0, zoneIdx);
  }
  host = host.replace(/\.+$/, '');
  if (!host) return false;

  if (host === 'localhost' || host.endsWith('.localhost')) {
    return true;
  }

  const v4 = parseIpv4Bytes(host);
  if (v4) {
    return v4[0] === 127 || (v4[0] === 0 && v4[1] === 0 && v4[2] === 0 && v4[3] === 0);
  }

  const v6 = parseIpv6Bytes(host);
  if (v6) {
    let first15Zero = true;
    for (let i = 0; i < 15; i++) {
      if (v6[i] !== 0) {
        first15Zero = false;
        break;
      }
    }
    if (first15Zero && (v6[15] === 0 || v6[15] === 1)) {
      return true;
    }
    let first10Zero = true;
    for (let i = 0; i < 10; i++) {
      if (v6[i] !== 0) {
        first10Zero = false;
        break;
      }
    }
    if (first10Zero && v6[10] === 0xff && v6[11] === 0xff) {
      return v6[12] === 127 || (v6[12] === 0 && v6[13] === 0 && v6[14] === 0 && v6[15] === 0);
    }
    return false;
  }

  // Catch numeric/shorthand IPv4 literals (e.g. "127.1", "0", "0x7f000001") via URL parser canonicalization.
  if (/^[0-9a-fx.]+$/i.test(host)) {
    try {
      const canonical = new URL(`http://${host}/`).hostname;
      if (canonical && canonical !== host) {
        return isLoopbackHost(canonical);
      }
    } catch (_err) {
      return false;
    }
  }

  return false;
}

function isLoopbackUrl(rawUrl) {
  if (typeof rawUrl !== 'string') return false;
  const trimmed = rawUrl.trim();
  if (!trimmed) return false;
  try {
    const parsed = new URL(trimmed);
    return isLoopbackHost(parsed.hostname);
  } catch (_err) {
    // Also handle bare host[:port] values if passed without scheme.
    if (!trimmed.includes('://') && !trimmed.includes('/')) {
      const hostOnly = trimmed.startsWith('[')
        ? trimmed.replace(/\]:\d+$/, ']')
        : trimmed.replace(/:\d+$/, '');
      return isLoopbackHost(hostOnly);
    }
    return false;
  }
}

function cleanBaseUrl(rawUrl, fallback) {
  const text = typeof rawUrl === 'string' && rawUrl.trim() ? rawUrl.trim() : fallback;
  return text.replace(/\/+$/, '');
}

function resolveServerPolicy(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const isPackaged = Boolean(opts.isPackaged);
  const env = opts.env && typeof opts.env === 'object' ? opts.env : {};
  const defaultServerUrl = cleanBaseUrl(opts.defaultServerUrl, DEFAULT_SERVER_URL);

  if (isPackaged) {
    const normalizeServerUrl = (raw) => {
      if (typeof raw !== 'string' || !raw.trim()) return defaultServerUrl;
      const trimmed = raw.trim().replace(/\/+$/, '');
      let parsed;
      try {
        parsed = new URL(trimmed);
      } catch (_err) {
        return defaultServerUrl;
      }
      if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') {
        return defaultServerUrl;
      }
      if (isLoopbackHost(parsed.hostname)) {
        return defaultServerUrl;
      }
      return trimmed;
    };

    const companionAllowedOrigins = new Set([defaultServerUrl]);
    return {
      isPackaged: true,
      isDevServer: false,
      allowLoopback: false,
      defaultServerUrl,
      activeServerUrl: defaultServerUrl,
      companionAllowedOrigins,
      normalizeServerUrl,
      getActiveServerUrl: () => defaultServerUrl,
    };
  }

  const rawEnvUrl = typeof env.ANTS_SERVER_URL === 'string' ? env.ANTS_SERVER_URL.trim() : '';
  const isDevServer = env.ANTS_DEV_MODE === '1' && rawEnvUrl.length > 0;
  const normalizeServerUrl = (raw) => cleanBaseUrl(raw, defaultServerUrl);
  const activeServerUrl = normalizeServerUrl(isDevServer ? rawEnvUrl : defaultServerUrl);
  const companionAllowedOrigins = new Set([...DEV_COMPANION_ORIGINS, defaultServerUrl]);

  return {
    isPackaged: false,
    isDevServer,
    allowLoopback: true,
    defaultServerUrl,
    activeServerUrl,
    companionAllowedOrigins,
    normalizeServerUrl,
    getActiveServerUrl: () => activeServerUrl,
  };
}

module.exports = {
  DEFAULT_SERVER_URL,
  DEV_COMPANION_ORIGINS,
  isLoopbackHost,
  isLoopbackUrl,
  resolveServerPolicy,
};
