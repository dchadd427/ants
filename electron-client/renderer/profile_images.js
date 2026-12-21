'use strict';

window.createProfileImages = function createProfileImages({
    state, platform, findMapInCatalog, OFFICIAL_PREVIEW_FALLBACK, OFFICIAL_PREVIEW_3D_MAP,
}) {
  function isValidPreviewMapFile(raw) {
    if (typeof raw !== 'string') return false;
    const s = raw.trim();
    if (!s || s.length > 96) return false;
    if (/[\/\\:*?"<>|\x00-\x1f]/.test(s) || s.startsWith('.')) return false;
    return true;
  }

  const ELECTRON_PREVIEW_FILE_RE =
    /^file:\/\/\/[^\0?#]*(?:(?:\/assets\/ui_3d\/map_previews_3d\/|\/web\/front\/)[^\/\\?#]+\.(?:png|webp|jpg|jpeg)|\/maps-cache\/thumbs\/[0-9a-f]{16}_\d+\.(?:png|webp))$/i;

  function resolveSafeAvatarUrl(pic, baseUrl) {
    if (!pic) return '';
    const raw = String(pic).trim();
    if (!raw || /[\x00-\x1f\x7f]/.test(raw)) return '';
    const cleanBase = typeof baseUrl === 'string' ? baseUrl.trim().replace(/\/+$/, '') : '';
    let baseOrigin = '';
    if (cleanBase) {
      try { baseOrigin = new URL(cleanBase).origin; } catch (_err) { baseOrigin = ''; }
    }
    if (/^https?:\/\//i.test(raw)) {
      try {
        const parsed = new URL(raw);
        if (parsed.username || parsed.password) return '';
        const host = parsed.hostname.toLowerCase();
        if (parsed.protocol === 'https:' && host === 'cdn.discordapp.com') {
          return parsed.href;
        }
        if (baseOrigin && parsed.origin === baseOrigin) {
          return parsed.href;
        }
      } catch (_err) {}
      return '';
    }
    if (/^[A-Za-z0-9._-]{1,64}$/.test(raw) && cleanBase) {
      return `${cleanBase}/hub/pic/${encodeURIComponent(raw)}.png`;
    }
    return '';
  }

  const AVATAR_FAIL_MAX = 200;
  const AVATAR_FAIL_TTL_MS = 10 * 60 * 1000;
  const failedAvatarUrls = new Map();

  function isAvatarUrlFailed(url, nowMs) {
    if (!url || typeof url !== 'string') return false;
    const failedAt = failedAvatarUrls.get(url);
    if (failedAt === undefined) return false;
    const now = typeof nowMs === 'number' ? nowMs : Date.now();
    if (now - failedAt >= AVATAR_FAIL_TTL_MS) {
      failedAvatarUrls.delete(url);
      return false;
    }
    return true;
  }

  function markAvatarUrlFailed(url, nowMs) {
    if (!url || typeof url !== 'string') return;
    const now = typeof nowMs === 'number' ? nowMs : Date.now();
    if (failedAvatarUrls.has(url)) {
      failedAvatarUrls.delete(url);
    }
    failedAvatarUrls.set(url, now);
    while (failedAvatarUrls.size > AVATAR_FAIL_MAX) {
      const oldestKey = failedAvatarUrls.keys().next().value;
      if (oldestKey === undefined) break;
      failedAvatarUrls.delete(oldestKey);
    }
  }

  function resolveRenderableAvatarUrl(rawPic, baseUrl) {
    const url = resolveSafeAvatarUrl(rawPic, baseUrl);
    if (!url || isAvatarUrlFailed(url)) return '';
    return url;
  }

  function normalizePreviewUrl(raw) {
    if (typeof raw !== 'string') return '';
    const trimmed = raw.trim();
    if (!trimmed || /[\x00-\x1f\x7f]/.test(trimmed)) return '';
    if (/^https?:\/\//i.test(trimmed)) {
      try {
        const parsed = new URL(trimmed);
        if (parsed.username || parsed.password) return '';
        return parsed.href;
      } catch (_err) {
        return '';
      }
    }
    if (/^file:\/\//i.test(trimmed)) {
      if (!platform.isElectron) return '';
      if (/(?:^|[\/\\])\.\.(?:[\/\\]|$)/.test(trimmed)) return '';
      return ELECTRON_PREVIEW_FILE_RE.test(trimmed.replace(/\\/g, '/')) ? trimmed : '';
    }
    if (/^\.\.\/\.\.\/(?:assets\/ui_3d|web\/front)\//i.test(trimmed) && !/\.\.[/\\].*\.\./.test(trimmed.slice(6))) {
      return trimmed;
    }
    if (/^\/(?!\/)/.test(trimmed)) {
      if (platform.isElectron && /^\/(?:maps|front|web|assets)\//i.test(trimmed)) {
        const base = platform.normalizeServerUrl(state.settings.serverUrl);
        return base ? `${base}${trimmed}` : trimmed;
      }
      return trimmed;
    }
    if (platform.isElectron && /^[A-Za-z]:[\\/]/.test(trimmed)) {
      const asFileUrl = `file:///${trimmed.replace(/\\/g, '/')}`;
      if (/(?:^|[\/\\])\.\.(?:[\/\\]|$)/.test(asFileUrl)) return '';
      return ELECTRON_PREVIEW_FILE_RE.test(asFileUrl) ? asFileUrl : '';
    }
    return '';
  }

  function is3DPreviewUrl(url) {
    return typeof url === 'string' && /(?:map_previews_3d\/|\/maps\/previews_3d\/|\/maps-cache\/thumbs\/[0-9a-f]{16}_\d+\.(?:png|webp)$)/i.test(url);
  }

  function toFallbackImageSrc(previewPath, mapName) {
    const raw = typeof previewPath === 'string' ? previewPath.trim() : '';
    if (raw && !is3DPreviewUrl(raw)) {
      const norm = normalizePreviewUrl(raw);
      if (norm) return norm;
    }
    const found = mapName ? findMapInCatalog(mapName) : null;
    if (found) {
      const thumbRaw = String(found.thumb || '').trim();
      if (thumbRaw && !is3DPreviewUrl(thumbRaw)) {
        const normThumb = normalizePreviewUrl(thumbRaw);
        if (normThumb) return normThumb;
      }
      const prevRaw = String(found.previewPath || '').trim();
      if (prevRaw && !is3DPreviewUrl(prevRaw)) {
        const normPrev = normalizePreviewUrl(prevRaw);
        if (normPrev) return normPrev;
      }
    }
    const lower = String((found && (found.file || found.name)) || mapName || '').trim().toLowerCase();
    const key = lower.endsWith('.lvl') ? lower : (lower ? `${lower}.lvl` : '');
    const fb = OFFICIAL_PREVIEW_FALLBACK[key] || '';
    if (fb) return platform.isElectron ? fb : fb.replace(/^\.\.\/\.\.\//, '/');
    return '';
  }

  function toImageSrc(previewPath, mapName) {
    const raw = typeof previewPath === 'string' ? previewPath.trim() : '';
    if (raw && is3DPreviewUrl(raw)) {
      const norm = normalizePreviewUrl(raw);
      if (norm) return norm;
    }
    const found = mapName ? findMapInCatalog(mapName) : null;
    const mapFile = String((found && (found.file || found.name)) || mapName || '').trim();
    const lower = mapFile.toLowerCase();
    const officialKey = lower.endsWith('.lvl') ? lower : (lower ? `${lower}.lvl` : '');

    if (platform.isElectron) {
      if (found && found.previewPath && is3DPreviewUrl(found.previewPath)) {
        const normFound = normalizePreviewUrl(found.previewPath);
        if (normFound) return normFound;
      }
      if (OFFICIAL_PREVIEW_3D_MAP[officialKey]) {
        return `../../assets/ui_3d/map_previews_3d/${OFFICIAL_PREVIEW_3D_MAP[officialKey]}`;
      }
    }

    if (isValidPreviewMapFile(mapFile)) {
      const base = platform.normalizeServerUrl(state.settings.serverUrl);
      if (base) {
        const stem = mapFile.replace(/\.lvl$/i, '');
        return `${base}/maps/previews_3d/${encodeURIComponent(stem)}.png`;
      }
    }

    return toFallbackImageSrc(previewPath, mapName);
  }

  function formatMapLabel(mapFile) {
    const found = findMapInCatalog(mapFile);
    if (found && found.displayName) return found.displayName;
    const base = String(mapFile || 'Unknown').replace(/\.lvl$/i, '');
    return base === base.toUpperCase()
      ? base.toLowerCase().replace(/(^|\s|[_-])([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase())
      : base;
  }

  return {
    resolveSafeAvatarUrl, isAvatarUrlFailed, markAvatarUrlFailed, resolveRenderableAvatarUrl,
    toFallbackImageSrc, toImageSrc, formatMapLabel,
  };
};
