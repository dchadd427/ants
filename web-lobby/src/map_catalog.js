(function (root, factory) {
  'use strict';
  const api = factory();
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  }
  if (root && typeof root === 'object') {
    root.AntsMapCatalog = api;
  }
})(typeof globalThis !== 'undefined' ? globalThis : typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  const OFFICIAL_FILES = Object.freeze([
    'treasure.lvl',
    'gauntlet.lvl',
    'islands.lvl',
    'medium.lvl',
    'small.lvl',
    'tiny.lvl',
  ]);
  const OFFICIAL_FILE_SET = new Set(OFFICIAL_FILES);

  const SIZE_TIERS = Object.freeze(['small', 'medium', 'large', 'huge']);

  const SIZE_TIER_LABELS = Object.freeze({
    small: 'Small',
    medium: 'Medium',
    large: 'Large',
    huge: 'Huge',
    unknown: 'Unknown',
  });

  const SORT_OPTIONS = Object.freeze([
    Object.freeze({ id: 'popular', label: 'Most Popular' }),
    Object.freeze({ id: 'name-asc', label: 'Name (A \u2192 Z)' }),
    Object.freeze({ id: 'name-desc', label: 'Name (Z \u2192 A)' }),
    Object.freeze({ id: 'size-asc', label: 'Size (Smallest)' }),
    Object.freeze({ id: 'size-desc', label: 'Size (Largest)' }),
    Object.freeze({ id: 'time-asc', label: 'Time (Shortest)' }),
    Object.freeze({ id: 'time-desc', label: 'Time (Longest)' }),
    Object.freeze({ id: 'players-desc', label: 'Most Players' }),
  ]);

  const VALID_SORTS = new Set(SORT_OPTIONS.map((o) => o.id));
  const VALID_CATEGORIES = new Set(['all', 'official', 'community', 'approved']);
  const VALID_SIZES = new Set(['all', 'small', 'medium', 'large', 'huge']);

  const DEFAULT_FILTERS = Object.freeze({
    query: '',
    category: 'all',
    size: 'all',
    players: 'all',
    minPlays: 0,
    onlineOnly: false,
    sort: 'popular',
  });

  function sanitizeText(raw, maxLen) {
    if (typeof raw !== 'string') return '';
    const cleaned = raw.replace(/[\u0000-\u001f\u007f]/g, ' ').trim();
    return maxLen && cleaned.length > maxLen ? cleaned.slice(0, maxLen).trim() : cleaned;
  }

  function toNonNegInt(raw) {
    if (typeof raw === 'number' && Number.isFinite(raw) && raw > 0) {
      return Math.floor(raw);
    }
    if (typeof raw === 'string' && raw.trim() !== '') {
      const parsed = Number(raw);
      if (Number.isFinite(parsed) && parsed > 0) return Math.floor(parsed);
    }
    return 0;
  }

  function formatDisplayName(fileName, isOriginal) {
    const base = String(fileName || '').replace(/^.*[\\/]/, '').replace(/\.lvl$/i, '').trim();
    if (!base) return 'Unknown Map';
    if (isOriginal || (base === base.toUpperCase() && /^[A-Z0-9 _-]+$/.test(base) && /[A-Z]/.test(base))) {
      return base
        .toLowerCase()
        .replace(/(^|\s|[_-])([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase());
    }
    return base;
  }

  /**
   * Classifies a map's grid dimensions into a human-friendly size tier:
   *  - 'small'   : max(width, height) <= 32
   *  - 'medium'  : 33..48
   *  - 'large'   : 49..64
   *  - 'huge'    : > 64
   *  - 'unknown' : dimensions missing / 0
   */
  function classifySizeTier(width, height) {
    const w = toNonNegInt(width);
    const h = toNonNegInt(height);
    const maxDim = Math.max(w, h);
    if (maxDim <= 0) return 'unknown';
    if (maxDim <= 32) return 'small';
    if (maxDim <= 48) return 'medium';
    if (maxDim <= 64) return 'large';
    return 'huge';
  }

  function sizeTierLabel(tier) {
    const key = typeof tier === 'string' ? tier.trim().toLowerCase() : '';
    return SIZE_TIER_LABELS[key] || SIZE_TIER_LABELS.unknown;
  }

  function formatPlayCount(count) {
    const n = toNonNegInt(count);
    return String(n).replace(/\B(?=(\d{3})+(?!\d))/g, ',');
  }

  function formatPlaysLabel(count) {
    const n = toNonNegInt(count);
    if (n === 0) return 'Unplayed';
    if (n === 1) return '1 play';
    return `${formatPlayCount(n)} plays`;
  }

  /**
   * Normalizes either a server `/maps` JSON entry or an Electron local `listMaps()`
   * entry into a unified catalog object.
   */
  function normalizeMapEntry(raw) {
    if (!raw || typeof raw !== 'object') return null;

    const rawFile = sanitizeText(raw.file, 128);
    const rawName = sanitizeText(raw.name, 128);
    const file = rawFile || rawName;
    if (!file) return null;

    const fileLower = file.toLowerCase();
    const rawCategory = typeof raw.category === 'string' ? raw.category.trim().toLowerCase() : '';
    const maker = sanitizeText(raw.maker || raw.author || '', 80);

    let original;
    if (raw.original === true) {
      original = true;
    } else if (raw.original === false) {
      original = false;
    } else if (rawCategory === 'official') {
      original = true;
    } else if (rawCategory === 'community' || rawCategory === 'approved' || raw.approved === true || maker.length > 0) {
      original = false;
    } else {
      original = OFFICIAL_FILE_SET.has(fileLower);
    }

    let approved;
    if (raw.approved === true) {
      approved = true;
    } else if (raw.approved === false) {
      approved = false;
    } else if (rawCategory === 'approved') {
      approved = true;
    } else if (rawCategory === 'community' || original) {
      approved = false;
    } else {
      approved = maker.length > 0;
    }

    let category;
    if (original || rawCategory === 'official') {
      category = 'official';
      original = true;
    } else if (approved || rawCategory === 'approved') {
      category = 'approved';
      approved = true;
    } else {
      category = 'community';
    }

    const explicitDisplay = sanitizeText(raw.displayName, 128);
    const altNameDisplay = rawFile && rawName && rawName.toLowerCase() !== rawFile.toLowerCase() && !/\.lvl$/i.test(rawName)
      ? rawName
      : '';
    const displayName = explicitDisplay || altNameDisplay || formatDisplayName(file, original);

    const width = toNonNegInt(raw.width);
    const height = toNonNegInt(raw.height);
    const area = width > 0 && height > 0 ? width * height : 0;
    const sizeTier = classifySizeTier(width, height);
    const minutes = toNonNegInt(raw.minutes);
    const players = toNonNegInt(raw.players);
    const plays = toNonNegInt(raw.plays);
    const description = sanitizeText(raw.description, 240);
    const online = raw.online !== false;
    const onlineWhy = sanitizeText(raw.onlineWhy !== undefined ? raw.onlineWhy : raw.online_why, 80);
    const heavy = raw.heavy === true;
    const thumb = sanitizeText(raw.thumb, 512);
    const previewPath = sanitizeText(raw.previewPath, 512);
    const kind = raw.kind === 'extended' ? 'extended' : 'classic';
    const path = sanitizeText(raw.path, 512);
    const rawHash = typeof raw.hash === 'string' ? raw.hash.trim().toLowerCase() : '';
    const hash = /^[0-9a-f]{16}$/.test(rawHash) && !/^0{16}$/.test(rawHash) ? rawHash : '';
    const size = toNonNegInt(raw.size);

    const entry = {
      file,
      name: file,
      displayName,
      hash,
      size,
      width,
      height,
      area,
      sizeTier,
      minutes,
      players,
      plays,
      description,
      category,
      maker,
      original,
      approved,
      online,
      onlineWhy,
      heavy,
      thumb,
      previewPath,
      kind,
    };

    if (path) entry.path = path;
    return entry;
  }

  function isNormalizedEntry(item) {
    return (
      Boolean(item) &&
      typeof item === 'object' &&
      typeof item.file === 'string' &&
      item.file.length > 0 &&
      typeof item.displayName === 'string' &&
      typeof item.sizeTier === 'string' &&
      typeof item.plays === 'number' &&
      typeof item.area === 'number' &&
      typeof item.category === 'string' &&
      typeof item.original === 'boolean' &&
      typeof item.online === 'boolean'
    );
  }

  function normalizeCatalog(rawList) {
    if (!Array.isArray(rawList)) return [];
    const seen = new Set();
    const out = [];
    for (let i = 0; i < rawList.length; i++) {
      const item = rawList[i];
      const norm = isNormalizedEntry(item) ? item : normalizeMapEntry(item);
      if (!norm) continue;
      const key = norm.file.toLowerCase();
      if (seen.has(key)) continue;
      seen.add(key);
      out.push(norm);
    }
    return out;
  }

  function normalizeFilters(raw) {
    const f = raw && typeof raw === 'object' ? raw : {};
    const query = typeof f.query === 'string' ? f.query : '';

    const rawCat = typeof f.category === 'string' ? f.category.trim().toLowerCase() : 'all';
    const category = VALID_CATEGORIES.has(rawCat) ? rawCat : 'all';

    const rawSize = typeof f.size === 'string' ? f.size.trim().toLowerCase() : 'all';
    const size = VALID_SIZES.has(rawSize) ? rawSize : 'all';

    let players = 'all';
    if (f.players !== undefined && f.players !== null && f.players !== 'all' && f.players !== '') {
      const pStr = String(f.players).trim();
      if (pStr === '2' || pStr === '3' || pStr === '4' || pStr === '2+' || pStr === '3+' || pStr === '4+') {
        players = pStr;
      }
    }

    let minPlays = 0;
    if (f.minPlays !== undefined && f.minPlays !== null && f.minPlays !== '') {
      const parsed = Number(f.minPlays);
      if (Number.isFinite(parsed)) {
        minPlays = parsed < 0 ? -1 : Math.floor(parsed);
      }
    }

    const onlineOnly = Boolean(f.onlineOnly);

    const rawSort = typeof f.sort === 'string' ? f.sort.trim().toLowerCase() : 'popular';
    const sort = VALID_SORTS.has(rawSort) ? rawSort : 'popular';

    return { query, category, size, players, minPlays, onlineOnly, sort };
  }

  function isDefaultFilters(filters) {
    const f = normalizeFilters(filters);
    return (
      f.query.trim() === '' &&
      f.category === 'all' &&
      f.size === 'all' &&
      f.players === 'all' &&
      f.minPlays === 0 &&
      f.onlineOnly === false
    );
  }

  function compareNames(a, b) {
    const na = (a.displayName || a.file || '').toLowerCase();
    const nb = (b.displayName || b.file || '').toLowerCase();
    if (na < nb) return -1;
    if (na > nb) return 1;
    const fa = (a.file || '').toLowerCase();
    const fb = (b.file || '').toLowerCase();
    return fa < fb ? -1 : fa > fb ? 1 : 0;
  }

  function comparePositiveAsc(va, vb, a, b) {
    if (va === vb) return compareNames(a, b);
    if (va <= 0) return 1;
    if (vb <= 0) return -1;
    return va - vb;
  }

  function comparePositiveDesc(va, vb, a, b) {
    if (va === vb) return compareNames(a, b);
    if (va <= 0) return 1;
    if (vb <= 0) return -1;
    return vb - va;
  }

  /**
   * Filters and sorts a list of normalized (or raw) map entries.
   * Default sort is `'popular'`: plays descending, then official maps first, then A-Z.
   */
  function filterAndSortMaps(maps, filters) {
    const list = normalizeCatalog(maps);
    const f = normalizeFilters(filters);
    const tokens = f.query.trim().toLowerCase().split(/\s+/).filter(Boolean);

    const playersPlus = f.players.endsWith('+');
    const targetPlayers = f.players === 'all' ? 0 : parseInt(f.players, 10) || 0;

    const filtered = [];
    for (let i = 0; i < list.length; i++) {
      const m = list[i];

      if (f.onlineOnly && m.online === false) continue;

      if (f.category === 'official' && !(m.category === 'official' || m.original)) continue;
      if (f.category === 'community' && m.category !== 'community') continue;
      if (f.category === 'approved' && !(m.category === 'approved' || m.approved)) continue;

      if (f.size !== 'all' && m.sizeTier !== f.size) continue;

      if (targetPlayers > 0) {
        if (playersPlus) {
          if (m.players < targetPlayers) continue;
        } else if (m.players !== targetPlayers) {
          continue;
        }
      }

      if (f.minPlays === -1) {
        if (m.plays !== 0) continue;
      } else if (f.minPlays > 0) {
        if (m.plays < f.minPlays) continue;
      }

      if (tokens.length > 0) {
        const hay = `${m.displayName}\n${m.file}\n${m.maker}\n${m.description}`.toLowerCase();
        let matchedAll = true;
        for (let t = 0; t < tokens.length; t++) {
          if (hay.indexOf(tokens[t]) === -1) {
            matchedAll = false;
            break;
          }
        }
        if (!matchedAll) continue;
      }

      filtered.push(m);
    }

    filtered.sort((a, b) => {
      switch (f.sort) {
        case 'name-asc':
          return compareNames(a, b);
        case 'name-desc':
          return compareNames(b, a);
        case 'size-asc':
          return comparePositiveAsc(a.area, b.area, a, b);
        case 'size-desc':
          return comparePositiveDesc(a.area, b.area, a, b);
        case 'time-asc':
          return comparePositiveAsc(a.minutes, b.minutes, a, b);
        case 'time-desc':
          return comparePositiveDesc(a.minutes, b.minutes, a, b);
        case 'players-desc':
          if (b.players !== a.players) return b.players - a.players;
          if (b.plays !== a.plays) return b.plays - a.plays;
          return compareNames(a, b);
        case 'popular':
        default:
          if (b.plays !== a.plays) return b.plays - a.plays;
          if (a.original !== b.original) return a.original ? -1 : 1;
          return compareNames(a, b);
      }
    });

    return filtered;
  }

  /**
   * Computes aggregate catalog counts across categories, size tiers, player counts,
   * and play-count buckets.
   */
  function computeCatalogStats(maps) {
    const list = normalizeCatalog(maps);
    const categories = { all: list.length, official: 0, community: 0, approved: 0 };
    const sizes = { all: list.length, small: 0, medium: 0, large: 0, huge: 0, unknown: 0 };
    const players = { 2: 0, 3: 0, 4: 0 };

    let totalPlays = 0;
    let playedCount = 0;
    let popularCount = 0;
    let hotCount = 0;
    let unplayedCount = 0;
    let onlineCount = 0;
    let offlineOnlyCount = 0;

    for (let i = 0; i < list.length; i++) {
      const m = list[i];

      if (m.category === 'official') categories.official += 1;
      else if (m.category === 'approved') categories.approved += 1;
      else categories.community += 1;

      if (Object.prototype.hasOwnProperty.call(sizes, m.sizeTier)) {
        sizes[m.sizeTier] += 1;
      } else {
        sizes.unknown += 1;
      }

      if (m.players === 2 || m.players === 3 || m.players === 4) {
        players[m.players] += 1;
      }

      totalPlays += m.plays;
      if (m.plays === 0) {
        unplayedCount += 1;
      } else {
        playedCount += 1;
        if (m.plays >= 10) popularCount += 1;
        if (m.plays >= 50) hotCount += 1;
      }

      if (m.online === false) offlineOnlyCount += 1;
      else onlineCount += 1;
    }

    return {
      total: list.length,
      categories,
      sizes,
      players,
      plays: {
        totalPlays,
        playedCount,
        popularCount,
        hotCount,
        unplayedCount,
      },
      onlineCount,
      offlineOnlyCount,
      totalPlays,
      playedMaps: playedCount,
      unplayedMaps: unplayedCount,
    };
  }

  return Object.freeze({
    OFFICIAL_FILES,
    SIZE_TIERS,
    SORT_OPTIONS,
    DEFAULT_FILTERS,
    classifySizeTier,
    sizeTierLabel,
    formatDisplayName,
    formatPlayCount,
    formatPlaysLabel,
    normalizeMapEntry,
    normalizeCatalog,
    normalizeFilters,
    isDefaultFilters,
    filterAndSortMaps,
    computeCatalogStats,
  });
});
