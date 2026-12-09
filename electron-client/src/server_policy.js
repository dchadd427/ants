'use strict';

const DEFAULT_SERVER_URL = 'https://play.playants.org';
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

function isLoopbackOrUnspecifiedV4(a) {
  return a === 127 || a === 0;
}

function parseIpv6Bytes(raw) {
  if (!raw.includes(':')) return null;
  if (/\s/.test(raw)) return null;
  const host = raw;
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

function isAllZero(bytes, start, end) {
  for (let i = start; i < end; i++) {
    if (bytes[i] !== 0) return false;
  }
  return true;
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

  if (
    host === 'localhost' ||
    host.endsWith('.localhost') ||
    host === 'localhost.localdomain' ||
    host.endsWith('.localhost.localdomain') ||
    host === 'ip6-localhost' ||
    host === 'ip6-loopback'
  ) {
    return true;
  }

  const v4 = parseIpv4Bytes(host);
  if (v4) {
    return isLoopbackOrUnspecifiedV4(v4[0]);
  }

  const v6 = parseIpv6Bytes(host);
  if (v6) {
    // :: and ::1
    if (isAllZero(v6, 0, 15) && (v6[15] === 0 || v6[15] === 1)) {
      return true;
    }
    // IPv4-mapped ::ffff:a.b.c.d
    if (isAllZero(v6, 0, 10) && v6[10] === 0xff && v6[11] === 0xff) {
      return isLoopbackOrUnspecifiedV4(v6[12]);
    }
    // IPv4-compatible ::a.b.c.d
    if (isAllZero(v6, 0, 12)) {
      return isLoopbackOrUnspecifiedV4(v6[12]);
    }
    // IPv4-translated ::ffff:0:a.b.c.d (RFC 2765)
    if (isAllZero(v6, 0, 8) && v6[8] === 0xff && v6[9] === 0xff && v6[10] === 0 && v6[11] === 0) {
      return isLoopbackOrUnspecifiedV4(v6[12]);
    }
    // NAT64 well-known prefix 64:ff9b::/96 (RFC 6052)
    if (v6[0] === 0x00 && v6[1] === 0x64 && v6[2] === 0xff && v6[3] === 0x9b && isAllZero(v6, 4, 12)) {
      return isLoopbackOrUnspecifiedV4(v6[12]);
    }
    return false;
  }

  // Catch numeric/shorthand/octal/hex IPv4 literals (e.g. "127.1", "0", "0.1", "0x7f000001", "2130706433")
  // via URL parser canonicalization.
  if (/^[0-9a-fx.]+$/i.test(host)) {
    try {
      const canonical = new URL(`http://${host}/`).hostname;
      if (canonical && canonical !== host) {
        return isLoopbackHost(canonical);
      }
    } catch (_err) {
      return true;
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
    if (!trimmed.includes('://') && !trimmed.includes('/') && !trimmed.includes('\\')) {
      const hostOnly = trimmed.startsWith('[')
        ? trimmed.replace(/\]:\d+$/, ']')
        : trimmed.replace(/:\d+$/, '');
      if (hostOnly.includes(':') && !parseIpv6Bytes(hostOnly.replace(/^\[|\]$/g, '').split('%')[0])) {
        return true;
      }
      return isLoopbackHost(hostOnly);
    }
    // Fail closed on unparseable scheme/path-bearing URLs (e.g. IPv6 zone IDs).
    return true;
  }
}

function cleanBaseUrl(rawUrl, fallback) {
  const text = typeof rawUrl === 'string' && rawUrl.trim() ? rawUrl.trim() : fallback;
  return text.replace(/\/+$/, '');
}

function parsePinnedOrigin(baseUrl) {
  try {
    const parsed = new URL(cleanBaseUrl(baseUrl, DEFAULT_SERVER_URL));
    if (parsed.protocol !== 'https:' || parsed.username || parsed.password) {
      return new URL(DEFAULT_SERVER_URL);
    }
    return parsed;
  } catch (_err) {
    return new URL(DEFAULT_SERVER_URL);
  }
}

/**
 * Verify that `rawUrl` uses TLS (https: or wss: when allowWs=true), has no userinfo,
 * and matches the exact host (hostname + port) of `pinnedBaseUrl`.
 */
function isPinnedOriginUrl(rawUrl, pinnedBaseUrl, options) {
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
  const allowWs = Boolean(options && options.allowWs);
  const validProto = parsed.protocol === 'https:' || (allowWs && parsed.protocol === 'wss:');
  if (!validProto) return false;
  if (isLoopbackHost(parsed.hostname)) return false;
  const pinned = parsePinnedOrigin(pinnedBaseUrl);
  return parsed.host.toLowerCase() === pinned.host.toLowerCase();
}

function resolveServerPolicy(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const isPackaged = Boolean(opts.isPackaged);
  const env = opts.env && typeof opts.env === 'object' ? opts.env : {};
  const defaultServerUrl = parsePinnedOrigin(opts.defaultServerUrl || DEFAULT_SERVER_URL).origin;

  if (isPackaged) {
    const normalizeServerUrl = (raw) => {
      if (typeof raw !== 'string' || !raw.trim()) return defaultServerUrl;
      if (!isPinnedOriginUrl(raw, defaultServerUrl, { allowWs: false })) {
        return defaultServerUrl;
      }
      return defaultServerUrl;
    };

    const isUrlAllowed = (rawUrl, checkOpts) => isPinnedOriginUrl(rawUrl, defaultServerUrl, checkOpts);
    const companionAllowedOrigins = new Set([defaultServerUrl]);

    return {
      isPackaged: true,
      isDevServer: false,
      allowLoopback: false,
      pinnedOrigin: defaultServerUrl,
      defaultServerUrl,
      activeServerUrl: defaultServerUrl,
      companionAllowedOrigins,
      normalizeServerUrl,
      isUrlAllowed,
      getActiveServerUrl: () => defaultServerUrl,
    };
  }

  const rawEnvUrl = typeof env.ANTS_SERVER_URL === 'string' ? env.ANTS_SERVER_URL.trim() : '';
  const isDevServer = env.ANTS_DEV_MODE === '1' && rawEnvUrl.length > 0;
  const normalizeServerUrl = (raw) => cleanBaseUrl(raw, defaultServerUrl);
  const activeServerUrl = normalizeServerUrl(isDevServer ? rawEnvUrl : defaultServerUrl);
  const companionAllowedOrigins = new Set([...DEV_COMPANION_ORIGINS, defaultServerUrl]);
  const isUrlAllowed = (rawUrl, checkOpts) => {
    if (typeof rawUrl !== 'string' || !rawUrl.trim()) return false;
    try {
      const parsed = new URL(rawUrl.trim());
      if (parsed.username || parsed.password) return false;
      const allowWs = Boolean(checkOpts && checkOpts.allowWs);
      return (
        parsed.protocol === 'http:' ||
        parsed.protocol === 'https:' ||
        (allowWs && (parsed.protocol === 'ws:' || parsed.protocol === 'wss:'))
      );
    } catch (_err) {
      return false;
    }
  };

  return {
    isPackaged: false,
    isDevServer,
    allowLoopback: true,
    pinnedOrigin: '',
    defaultServerUrl,
    activeServerUrl,
    companionAllowedOrigins,
    normalizeServerUrl,
    isUrlAllowed,
    getActiveServerUrl: () => activeServerUrl,
  };
}

module.exports = {
  DEFAULT_SERVER_URL,
  DEV_COMPANION_ORIGINS,
  isLoopbackHost,
  isLoopbackUrl,
  isPinnedOriginUrl,
  resolveServerPolicy,
};
