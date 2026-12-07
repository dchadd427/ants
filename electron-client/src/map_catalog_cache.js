'use strict';

const fs = require('fs');
const path = require('path');
const { pathToFileURL } = require('url');
const {
  MAX_CATALOG_BYTES,
  THUMB_SIZE,
  validMapName,
  percentEncodeMapName,
  normalizeHash16,
  computeFileHashAndSize,
  loadCachedCatalog,
  saveCachedCatalog,
  findCachedThumb,
} = require('./map_cache');

const OFFICIAL_PREVIEW_MAP = Object.freeze({
  'tiny.lvl': 'preview_tiny.png',
  'small.lvl': 'preview_small.png',
  'medium.lvl': 'preview_medium.png',
  'gauntlet.lvl': 'preview_gauntlet.png',
  'treasure.lvl': 'preview_treasure.png',
  'islands.lvl': 'preview_islands.png',
});

const OFFICIAL_FALLBACK_DIMS = Object.freeze({
  'tiny.lvl': Object.freeze({ width: 31, height: 31, minutes: 6, players: 4 }),
  'small.lvl': Object.freeze({ width: 40, height: 40, minutes: 10, players: 4 }),
  'medium.lvl': Object.freeze({ width: 60, height: 60, minutes: 15, players: 4 }),
  'gauntlet.lvl': Object.freeze({ width: 60, height: 60, minutes: 20, players: 4 }),
  'treasure.lvl': Object.freeze({ width: 60, height: 60, minutes: 20, players: 4 }),
  'islands.lvl': Object.freeze({ width: 60, height: 60, minutes: 20, players: 4 }),
});

function isExistingFile(filePath) {
  if (!filePath || typeof filePath !== 'string') return false;
  try {
    return fs.statSync(filePath).isFile();
  } catch (_err) {
    return false;
  }
}

function formatMapDisplayName(fileName) {
  const base = String(fileName || '').replace(/\.lvl$/i, '');
  if (base === base.toUpperCase() && /^[A-Z0-9 _-]+$/.test(base)) {
    return base
      .toLowerCase()
      .replace(/(^|\s|[_-])([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase());
  }
  return base;
}

function readLocalCommunityCatalog(communityDir) {
  const described = new Map();
  const pictured = new Map();
  if (!communityDir || !fs.existsSync(communityDir)) {
    return { described, pictured };
  }
  try {
    const mapsJsonPath = path.join(communityDir, 'maps.json');
    if (isExistingFile(mapsJsonPath)) {
      const parsed = JSON.parse(fs.readFileSync(mapsJsonPath, 'utf8'));
      const list = parsed && Array.isArray(parsed.maps) ? parsed.maps : [];
      for (const m of list) {
        if (m && typeof m.file === 'string') {
          described.set(m.file.toLowerCase(), m);
        }
      }
    }
  } catch (_err) {}
  try {
    const previewsJsonPath = path.join(communityDir, 'previews.json');
    if (isExistingFile(previewsJsonPath)) {
      const parsed = JSON.parse(fs.readFileSync(previewsJsonPath, 'utf8'));
      if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) {
        for (const [fileName, info] of Object.entries(parsed)) {
          if (info && typeof info.picture === 'string') {
            pictured.set(fileName.toLowerCase(), info.picture);
          }
        }
      }
    }
  } catch (_err) {}
  return { described, pictured };
}

function preview3DUrlForMap(baseUrl, mapName) {
  const cleanBase = typeof baseUrl === 'string' ? baseUrl.trim().replace(/\/+$/, '') : '';
  if (!cleanBase || !validMapName(mapName)) return '';
  const stem = mapName.slice(0, -4);
  return `${cleanBase}/maps/previews_3d/${percentEncodeMapName(stem)}.png`;
}

/**
 * Resolve preview URLs for a map, checking:
 *   1. Unified content-addressed disk cache `<cacheDir>/thumbs/<hash>_640.png` (shared with C++ `--map-cache`)
 *   2. Bundled 640x640 official 3D PNG in `assets/ui_3d/map_previews_3d/`
 *   3. Server `/maps/previews_3d/<stem>.png`
 */
function resolveUnifiedMapPreviewPath(fileName, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const name = typeof fileName === 'string' ? fileName.trim() : '';
  const lower = name.toLowerCase();
  const cacheDir = typeof opts.cacheDir === 'string' ? opts.cacheDir : '';
  const cleanHash = normalizeHash16(opts.hash);
  const previews3DDir = opts.previews3DDir || '';
  const webFrontDir = opts.webFrontDir || '';
  const communityPreviewsDir = opts.communityPreviewsDir || '';
  const pictured = opts.pictured instanceof Map ? opts.pictured : null;
  const baseUrl = typeof opts.baseUrl === 'string' ? opts.baseUrl.trim().replace(/\/+$/, '') : '';
  const serverThumb = typeof opts.serverThumb === 'string' ? opts.serverThumb.trim() : '';

  let preview3d = '';
  let preview2d = '';

  if (cacheDir && cleanHash) {
    const cached = findCachedThumb(cacheDir, cleanHash, { size: THUMB_SIZE, ext: 'png', touch: false });
    if (cached.ok && cached.path) {
      preview3d = pathToFileURL(cached.path).href;
    }
  }

  if (OFFICIAL_PREVIEW_MAP[lower]) {
    if (!preview3d && previews3DDir) {
      const file3d = path.join(previews3DDir, OFFICIAL_PREVIEW_MAP[lower]);
      if (isExistingFile(file3d)) preview3d = pathToFileURL(file3d).href;
    }
    if (webFrontDir) {
      const file2d = path.join(webFrontDir, OFFICIAL_PREVIEW_MAP[lower]);
      if (isExistingFile(file2d)) preview2d = pathToFileURL(file2d).href;
    }
  } else {
    if (!preview3d && previews3DDir) {
      const stem = lower.replace(/\.lvl$/i, '');
      if (/^[a-z0-9_-]{1,64}$/.test(stem)) {
        const file3d = path.join(previews3DDir, `preview_${stem}.png`);
        if (isExistingFile(file3d)) preview3d = pathToFileURL(file3d).href;
      }
    }
    if (pictured && pictured.has(lower) && communityPreviewsDir) {
      const picName = path.basename(pictured.get(lower));
      const candidate2d = path.join(communityPreviewsDir, picName);
      if (isExistingFile(candidate2d)) preview2d = pathToFileURL(candidate2d).href;
    }
  }

  if (!preview2d && serverThumb) {
    preview2d = serverThumb;
  }
  if (!preview3d && baseUrl && name && validMapName(name)) {
    preview3d = preview3DUrlForMap(baseUrl, name);
  }

  return {
    preview3d,
    preview2d,
    previewPath: preview3d || preview2d,
    thumb: preview2d || serverThumb || '',
  };
}

function isLocalFile3DPreview(url) {
  return (
    typeof url === 'string' &&
    /^file:\/\//i.test(url) &&
    (/(?:map_previews_3d\/)/i.test(url) || /\/maps-cache\/thumbs\/[0-9a-f]{16}_\d+\.(?:png|webp)$/i.test(url))
  );
}

/**
 * Scan local disk maps:
 *   - 6 official `.LVL` maps (`assets/maps` or `Original-Ants/Maps`) — always works completely offline
 *   - optional `Community-Maps/` (present in repo dev mode; absent in slimmed packaged Electron builds)
 *   - persistent `<cacheDir>` (and optional `<cacheDir>/maps`) cached `.lvl` files
 */
function scanLocalDiskMaps(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const assetsMapsDir = opts.assetsMapsDir || '';
  const originalMapsDir = opts.originalMapsDir || '';
  const communityDir = opts.communityDir || '';
  const cacheDir = opts.cacheDir || '';
  const previews3DDir = opts.previews3DDir || '';
  const webFrontDir = opts.webFrontDir || '';
  const baseUrl = opts.baseUrl || '';
  const communityPreviewsDir = communityDir ? path.join(communityDir, 'previews') : '';
  const { described, pictured } = readLocalCommunityCatalog(communityDir);

  const results = [];
  const seenLower = new Set();

  const scanDir = (dirPath, category, hashFiles) => {
    if (!dirPath || !fs.existsSync(dirPath)) return;
    let entries = [];
    try {
      entries = fs.readdirSync(dirPath, { withFileTypes: true });
    } catch (_err) {
      return;
    }
    for (const entry of entries) {
      if (!entry.isFile() || entry.isSymbolicLink() || !/\.lvl$/i.test(entry.name)) continue;
      if (!validMapName(entry.name)) continue;
      const lower = entry.name.toLowerCase();
      if (seenLower.has(lower)) continue;
      seenLower.add(lower);

      const fullPath = path.join(dirPath, entry.name);
      const meta = described.get(lower) || OFFICIAL_FALLBACK_DIMS[lower] || null;
      let hash = meta && typeof meta.hash === 'string' ? normalizeHash16(meta.hash) : '';
      let size = 0;
      if (hashFiles || !hash) {
        const info = computeFileHashAndSize(fullPath);
        if (info.ok) {
          if (!hash) hash = info.hash;
          size = info.size;
        }
      } else {
        try {
          size = fs.statSync(fullPath).size;
        } catch (_err) {}
      }

      const resolvedPreviews = resolveUnifiedMapPreviewPath(entry.name, {
        cacheDir,
        hash,
        previews3DDir,
        webFrontDir,
        communityPreviewsDir,
        pictured,
        baseUrl,
      });

      results.push({
        file: entry.name,
        name: entry.name,
        displayName: formatMapDisplayName(entry.name),
        path: fullPath,
        hash,
        size,
        category,
        original: category === 'official' && Boolean(OFFICIAL_PREVIEW_MAP[lower]),
        width: meta && typeof meta.width === 'number' ? meta.width : 0,
        height: meta && typeof meta.height === 'number' ? meta.height : 0,
        minutes: meta && typeof meta.minutes === 'number' ? meta.minutes : 0,
        players: meta && typeof meta.players === 'number' ? meta.players : 4,
        plays: 0,
        description: meta && typeof meta.description === 'string' ? meta.description : '',
        maker: '',
        kind: 'classic',
        online: true,
        online_why: '',
        heavy: false,
        thumb: resolvedPreviews.thumb,
        previewPath: resolvedPreviews.previewPath,
      });
    }
  };

  const officialDir = assetsMapsDir && fs.existsSync(assetsMapsDir) ? assetsMapsDir : originalMapsDir;
  scanDir(officialDir, 'official', true);
  scanDir(communityDir, 'community', false);
  scanDir(cacheDir, 'community', true);
  if (cacheDir) {
    scanDir(path.join(cacheDir, 'maps'), 'community', true);
  }
  return results;
}

/**
 * Merge local disk maps with a server or persisted `catalog.json` map array,
 * resolving content-addressed `thumbs/<hash>_640.png` hits immediately.
 */
function mergeCatalogMaps(localMaps, rawCatalogMaps, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const baseUrl = typeof opts.baseUrl === 'string' ? opts.baseUrl.trim().replace(/\/+$/, '') : '';
  const cacheDir = opts.cacheDir || '';
  const previews3DDir = opts.previews3DDir || '';
  const webFrontDir = opts.webFrontDir || '';

  const byKey = new Map();
  for (const m of Array.isArray(localMaps) ? localMaps : []) {
    if (!m || typeof m.file !== 'string') continue;
    byKey.set(m.file.toLowerCase(), { ...m });
  }

  const resolveThumbUrl = (thumb) => {
    if (typeof thumb !== 'string' || !thumb.trim()) return '';
    const t = thumb.trim();
    if (/^https?:\/\//i.test(t)) return t;
    if (t.startsWith('/') && baseUrl) return `${baseUrl}${t}`;
    return '';
  };

  if (Array.isArray(rawCatalogMaps)) {
    for (const raw of rawCatalogMaps) {
      if (!raw || typeof raw !== 'object') continue;
      const file = typeof raw.file === 'string' ? raw.file : typeof raw.name === 'string' ? raw.name : '';
      if (!file) continue;
      const key = file.toLowerCase();
      const existing = byKey.get(key);
      const isOriginal = raw.original === true || Boolean(OFFICIAL_PREVIEW_MAP[key]);
      const maker = typeof raw.maker === 'string' ? raw.maker : '';
      const serverThumb = resolveThumbUrl(raw.thumb);
      const category = isOriginal ? 'official' : maker ? 'approved' : 'community';
      const rawHash = normalizeHash16(raw.hash) || (existing && existing.hash) || '';
      const rawSize =
        typeof raw.size === 'number' && Number.isFinite(raw.size) && raw.size > 0
          ? Math.floor(raw.size)
          : (existing && existing.size) || 0;

      const resolvedPreviews = resolveUnifiedMapPreviewPath(file, {
        cacheDir,
        hash: rawHash,
        previews3DDir,
        webFrontDir,
        baseUrl,
        serverThumb,
      });

      if (existing) {
        existing.file = file;
        existing.name = file;
        existing.original = isOriginal;
        existing.category = category;
        if (rawHash) existing.hash = rawHash;
        if (rawSize > 0) existing.size = rawSize;
        if (typeof raw.width === 'number' && raw.width > 0) existing.width = raw.width;
        if (typeof raw.height === 'number' && raw.height > 0) existing.height = raw.height;
        if (typeof raw.minutes === 'number' && raw.minutes > 0) existing.minutes = raw.minutes;
        if (typeof raw.players === 'number' && raw.players > 0) existing.players = raw.players;
        if (typeof raw.plays === 'number' && Number.isFinite(raw.plays)) existing.plays = Math.max(0, Math.floor(raw.plays));
        if (typeof raw.description === 'string' && raw.description.trim()) existing.description = raw.description;
        if (maker) existing.maker = maker;
        if (typeof raw.kind === 'string' && raw.kind) existing.kind = raw.kind;
        if (typeof raw.online === 'boolean') existing.online = raw.online;
        if (typeof raw.online_why === 'string') existing.online_why = raw.online_why;
        if (typeof raw.heavy === 'boolean') existing.heavy = raw.heavy;
        if (!existing.thumb && resolvedPreviews.thumb) {
          existing.thumb = resolvedPreviews.thumb;
        } else if (serverThumb && !existing.thumb) {
          existing.thumb = serverThumb;
        }
        if (isLocalFile3DPreview(resolvedPreviews.preview3d)) {
          existing.previewPath = resolvedPreviews.preview3d;
        } else if (resolvedPreviews.preview3d && !isLocalFile3DPreview(existing.previewPath)) {
          existing.previewPath = resolvedPreviews.preview3d;
        } else if (!existing.previewPath) {
          existing.previewPath = resolvedPreviews.previewPath;
        }
      } else {
        byKey.set(key, {
          file,
          name: file,
          displayName: formatMapDisplayName(file),
          path: '',
          hash: rawHash,
          size: rawSize,
          category,
          original: isOriginal,
          width: typeof raw.width === 'number' ? raw.width : 0,
          height: typeof raw.height === 'number' ? raw.height : 0,
          minutes: typeof raw.minutes === 'number' ? raw.minutes : 0,
          players: typeof raw.players === 'number' ? raw.players : 4,
          plays: typeof raw.plays === 'number' && Number.isFinite(raw.plays) ? Math.max(0, Math.floor(raw.plays)) : 0,
          description: typeof raw.description === 'string' ? raw.description : '',
          maker,
          kind: typeof raw.kind === 'string' ? raw.kind : 'classic',
          online: raw.online !== false,
          online_why: typeof raw.online_why === 'string' ? raw.online_why : '',
          heavy: raw.heavy === true,
          thumb: resolvedPreviews.thumb,
          previewPath: resolvedPreviews.previewPath,
        });
      }
    }
  }

  for (const item of byKey.values()) {
    if (!isLocalFile3DPreview(item.previewPath) && baseUrl && validMapName(item.file)) {
      if (!item.thumb && item.previewPath) item.thumb = item.previewPath;
      item.previewPath = preview3DUrlForMap(baseUrl, item.file);
    }
  }

  const results = Array.from(byKey.values());
  results.sort((a, b) => {
    const playDiff = (b.plays || 0) - (a.plays || 0);
    if (playDiff !== 0) return playDiff;
    if (Boolean(a.original) !== Boolean(b.original)) return a.original ? -1 : 1;
    return a.displayName.localeCompare(b.displayName);
  });

  return results;
}

/**
 * Create a unified catalog manager backed by `<cacheDir>/catalog.json`:
 *   - If `catalog.json` exists on disk, `listMaps()` returns immediately with merged cached+local maps
 *     and triggers an async background refresh from `${baseUrl}/maps/all`.
 *   - If `catalog.json` does not exist yet (first cold boot), awaits live `/maps/all` (falling back
 *     to bundled 6 official `.LVL` maps when offline), persisting valid responses atomically.
 */
function createUnifiedCatalogManager(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const getBaseUrl = typeof opts.getBaseUrl === 'function' ? opts.getBaseUrl : () => opts.baseUrl || '';
  const getCacheDir = typeof opts.getCacheDir === 'function' ? opts.getCacheDir : () => opts.cacheDir || '';
  const getDirs = typeof opts.getDirs === 'function' ? opts.getDirs : () => opts;
  const fetchJson = opts.fetchJson;
  const onUpdated = typeof opts.onUpdated === 'function' ? opts.onUpdated : null;

  let refreshInFlight = null;

  function buildFromRaw(rawMaps) {
    const dirs = getDirs() || {};
    const baseUrl = getBaseUrl();
    const cacheDir = getCacheDir();
    const localMaps = scanLocalDiskMaps({
      assetsMapsDir: dirs.assetsMapsDir,
      originalMapsDir: dirs.originalMapsDir,
      communityDir: dirs.communityDir,
      cacheDir,
      previews3DDir: dirs.previews3DDir,
      webFrontDir: dirs.webFrontDir,
      baseUrl,
    });
    return mergeCatalogMaps(localMaps, rawMaps, {
      baseUrl,
      cacheDir,
      previews3DDir: dirs.previews3DDir,
      webFrontDir: dirs.webFrontDir,
    });
  }

  async function refreshFromServer(notify) {
    if (refreshInFlight) return refreshInFlight;
    refreshInFlight = (async () => {
      const baseUrl = getBaseUrl();
      const cacheDir = getCacheDir();
      if (!baseUrl || typeof fetchJson !== 'function') {
        return { ok: false, maps: null };
      }
      let serverRes = await fetchJson(`${baseUrl}/maps/all`, 3500);
      if (!serverRes || !serverRes.ok || !serverRes.data || !Array.isArray(serverRes.data.maps)) {
        serverRes = await fetchJson(`${baseUrl}/maps`, 3500);
      }
      if (!serverRes || !serverRes.ok || !serverRes.data || !Array.isArray(serverRes.data.maps)) {
        return { ok: false, maps: null };
      }
      if (cacheDir) {
        saveCachedCatalog(cacheDir, serverRes.data, { maxBytes: MAX_CATALOG_BYTES });
      }
      const merged = buildFromRaw(serverRes.data.maps);
      if (notify && onUpdated) {
        try {
          onUpdated(merged);
        } catch (_err) {}
      }
      return { ok: true, maps: merged };
    })().finally(() => {
      refreshInFlight = null;
    });
    return refreshInFlight;
  }

  async function listMaps() {
    const cacheDir = getCacheDir();
    const cached = cacheDir ? loadCachedCatalog(cacheDir) : { ok: false, maps: [] };
    if (cached.ok && cached.maps.length > 0) {
      // Instant startup/offline response from catalog.json + non-blocking async background refresh
      refreshFromServer(true).catch(() => {});
      return buildFromRaw(cached.maps);
    }
    // Cold first boot with no catalog.json: await live fetch (falls back cleanly to 6 official .LVL offline)
    const live = await refreshFromServer(false);
    if (live.ok && Array.isArray(live.maps)) {
      return live.maps;
    }
    return buildFromRaw([]);
  }

  function findCatalogHash(mapName) {
    if (!validMapName(mapName)) return '';
    const cacheDir = getCacheDir();
    if (!cacheDir) return '';
    const cached = loadCachedCatalog(cacheDir);
    if (!cached.ok) return '';
    const lower = mapName.toLowerCase();
    for (const raw of cached.maps) {
      if (!raw || typeof raw !== 'object') continue;
      const f = typeof raw.file === 'string' ? raw.file : typeof raw.name === 'string' ? raw.name : '';
      if (f.toLowerCase() === lower) {
        return normalizeHash16(raw.hash);
      }
    }
    return '';
  }

  return {
    listMaps,
    refreshFromServer,
    findCatalogHash,
  };
}

module.exports = {
  OFFICIAL_PREVIEW_MAP,
  OFFICIAL_FALLBACK_DIMS,
  formatMapDisplayName,
  readLocalCommunityCatalog,
  preview3DUrlForMap,
  resolveUnifiedMapPreviewPath,
  scanLocalDiskMaps,
  mergeCatalogMaps,
  createUnifiedCatalogManager,
};
