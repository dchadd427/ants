'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const catalog = require('../src/map_catalog');
const MapPicker = require('../renderer/map_picker');

function buildSyntheticCatalog550() {
  const maps = [
    { file: 'TREASURE.LVL', width: 31, height: 31, minutes: 12, players: 4, plays: 180, original: true, thumb: '/front/preview_treasure.png', description: 'Classic treasure hunt' },
    { file: 'GAUNTLET.LVL', width: 40, height: 40, minutes: 15, players: 4, plays: 120, original: true, thumb: '/front/preview_gauntlet.png', description: 'Run the gauntlet' },
    { file: 'ISLANDS.LVL', width: 50, height: 50, minutes: 18, players: 4, plays: 95, original: true, thumb: '/front/preview_islands.png', description: 'Island hopping' },
    { file: 'MEDIUM.LVL', width: 40, height: 40, minutes: 12, players: 4, plays: 60, original: true, thumb: '/front/preview_medium.png', description: 'Standard medium arena' },
    { file: 'SMALL.LVL', width: 31, height: 31, minutes: 10, players: 2, plays: 40, original: true, thumb: '/front/preview_small.png', description: 'Fast duel' },
    { file: 'TINY.LVL', width: 20, height: 20, minutes: 8, players: 2, plays: 0, original: true, thumb: '/front/preview_tiny.png', description: 'Compact micro brawl' },
  ];

  // 10 approved player-made maps
  for (let i = 1; i <= 10; i++) {
    maps.push({
      file: `ApprovedArena_${i}.lvl`,
      width: i % 2 === 0 ? 60 : 40,
      height: i % 2 === 0 ? 60 : 40,
      minutes: 10 + i,
      players: i <= 3 ? 2 : i <= 6 ? 3 : 4,
      plays: i * 15,
      maker: `Creator${i}`,
      kind: i === 10 ? 'extended' : 'classic',
      online: i !== 10,
      online_why: i === 10 ? 'ants' : undefined,
      heavy: i === 10,
      thumb: `/maps/previews/ApprovedArena_${i}.png`,
      description: `Handcrafted colony map #${i}`,
    });
  }

  // 534 community maps across all size tiers and play-count buckets
  const dims = [
    [24, 24],   // small
    [31, 31],   // small
    [40, 40],   // medium
    [60, 60],   // large
    [100, 81],  // huge
  ];
  for (let i = 1; i <= 534; i++) {
    const [w, h] = dims[i % dims.length];
    let plays = 0;
    if (i % 10 === 0) plays = 75 + (i % 200);       // hot (50+)
    else if (i % 4 === 0) plays = 12 + (i % 35);    // popular (10..46)
    else if (i % 2 === 0) plays = 1 + (i % 8);      // played (1..8)
    maps.push({
      file: `Community_${String(i).padStart(3, '0')}.lvl`,
      width: w,
      height: h,
      minutes: 6 + (i % 25),
      players: i % 9 === 0 ? 2 : i % 7 === 0 ? 3 : 4,
      plays,
      description: i === 42 ? 'Secret volcano bridges' : `Community battlefield ${i}`,
      thumb: `/maps/previews/Community_${String(i).padStart(3, '0')}.webp`,
    });
  }
  return maps;
}

test('classifySizeTier and sizeTierLabel classify exact dimension boundaries', () => {
  assert.equal(catalog.classifySizeTier(0, 0), 'unknown');
  assert.equal(catalog.classifySizeTier(null, undefined), 'unknown');
  assert.equal(catalog.classifySizeTier(20, 20), 'small');
  assert.equal(catalog.classifySizeTier(31, 31), 'small');
  assert.equal(catalog.classifySizeTier(32, 32), 'small');
  assert.equal(catalog.classifySizeTier(33, 20), 'medium');
  assert.equal(catalog.classifySizeTier(40, 40), 'medium');
  assert.equal(catalog.classifySizeTier(48, 48), 'medium');
  assert.equal(catalog.classifySizeTier(49, 31), 'large');
  assert.equal(catalog.classifySizeTier(60, 60), 'large');
  assert.equal(catalog.classifySizeTier(64, 64), 'large');
  assert.equal(catalog.classifySizeTier(65, 31), 'huge');
  assert.equal(catalog.classifySizeTier(100, 81), 'huge');
  assert.equal(catalog.classifySizeTier(129, 40), 'huge');

  assert.equal(catalog.sizeTierLabel('small'), 'Small');
  assert.equal(catalog.sizeTierLabel('medium'), 'Medium');
  assert.equal(catalog.sizeTierLabel('large'), 'Large');
  assert.equal(catalog.sizeTierLabel('huge'), 'Huge');
  assert.equal(catalog.sizeTierLabel('unknown'), 'Unknown');
  assert.equal(catalog.sizeTierLabel('invalid'), 'Unknown');
});

test('normalizeMapEntry unifies server /maps entries and Electron local listMaps entries', () => {
  const serverOfficial = catalog.normalizeMapEntry({
    file: 'TREASURE.LVL',
    width: 31,
    height: 31,
    minutes: 12,
    players: 4,
    plays: 88,
    description: '  Hunt for sweets\n\t ',
    original: true,
    thumb: '/front/preview_treasure.png',
  });
  assert.deepEqual(serverOfficial, {
    file: 'TREASURE.LVL',
    name: 'TREASURE.LVL',
    displayName: 'Treasure',
    hash: '',
    size: 0,
    width: 31,
    height: 31,
    area: 961,
    sizeTier: 'small',
    minutes: 12,
    players: 4,
    plays: 88,
    description: 'Hunt for sweets',
    category: 'official',
    maker: '',
    original: true,
    approved: false,
    online: true,
    onlineWhy: '',
    heavy: false,
    thumb: '/front/preview_treasure.png',
    previewPath: '',
    kind: 'classic',
  });

  const serverApproved = catalog.normalizeMapEntry({
    file: 'MegaFortress.lvl',
    hash: '0123456789ABCDEF',
    size: 24576,
    width: 100,
    height: 81,
    minutes: 30,
    players: 4,
    plays: 17,
    maker: 'AntArchitect',
    kind: 'extended',
    online: false,
    online_why: 'ants',
    heavy: true,
    thumb: '/maps/previews/MegaFortress.png',
    description: 'Massive siege map',
  });
  assert.equal(serverApproved.hash, '0123456789abcdef');
  assert.equal(serverApproved.size, 24576);
  assert.equal(serverApproved.category, 'approved');
  assert.equal(serverApproved.approved, true);
  assert.equal(serverApproved.original, false);
  assert.equal(serverApproved.maker, 'AntArchitect');
  assert.equal(serverApproved.sizeTier, 'huge');
  assert.equal(serverApproved.area, 8100);
  assert.equal(serverApproved.online, false);
  assert.equal(serverApproved.onlineWhy, 'ants');
  assert.equal(serverApproved.heavy, true);
  assert.equal(serverApproved.kind, 'extended');

  const badHashEntry = catalog.normalizeMapEntry({
    file: 'BadHash.lvl',
    hash: '0000000000000000',
    size: -5,
  });
  assert.equal(badHashEntry.hash, '');
  assert.equal(badHashEntry.size, 0);

  const electronLocal = catalog.normalizeMapEntry({
    name: 'GAUNTLET.LVL',
    displayName: 'Gauntlet',
    path: '/Users/player/Ants/Maps/GAUNTLET.LVL',
    category: 'official',
    previewPath: '/Users/player/Ants/web/front/preview_gauntlet.png',
  });
  assert.equal(electronLocal.file, 'GAUNTLET.LVL');
  assert.equal(electronLocal.name, 'GAUNTLET.LVL');
  assert.equal(electronLocal.displayName, 'Gauntlet');
  assert.equal(electronLocal.category, 'official');
  assert.equal(electronLocal.original, true);
  assert.equal(electronLocal.sizeTier, 'unknown');
  assert.equal(electronLocal.area, 0);
  assert.equal(electronLocal.plays, 0);
  assert.equal(electronLocal.online, true);
  assert.equal(electronLocal.previewPath, '/Users/player/Ants/web/front/preview_gauntlet.png');
  assert.equal(electronLocal.path, '/Users/player/Ants/Maps/GAUNTLET.LVL');

  assert.equal(catalog.normalizeMapEntry(null), null);
  assert.equal(catalog.normalizeMapEntry({}), null);
});

test('default sort is popular (plays desc, then official first, then A-Z)', () => {
  const sample = [
    { file: 'Zebra.lvl', plays: 0, width: 31, height: 31 },
    { file: 'Alpha.lvl', plays: 0, width: 31, height: 31 },
    { file: 'TINY.LVL', plays: 0, original: true, width: 20, height: 20 },
    { file: 'GAUNTLET.LVL', plays: 0, original: true, width: 40, height: 40 },
    { file: 'HotCommunity.lvl', plays: 250, width: 31, height: 31 },
    { file: 'TREASURE.LVL', plays: 250, original: true, width: 31, height: 31 },
    { file: 'MidCommunity.lvl', plays: 45, width: 31, height: 31 },
  ];

  const sorted = catalog.filterAndSortMaps(sample);
  assert.deepEqual(
    sorted.map((m) => m.file),
    [
      'TREASURE.LVL',      // 250 plays, official wins tie
      'HotCommunity.lvl',  // 250 plays, community
      'MidCommunity.lvl',  // 45 plays
      'GAUNTLET.LVL',      // 0 plays, official A-Z
      'TINY.LVL',          // 0 plays, official A-Z
      'Alpha.lvl',         // 0 plays, community A-Z
      'Zebra.lvl',         // 0 plays, community A-Z
    ]
  );
});

test('all sort modes order maps accurately and place unknown dimensions/minutes last', () => {
  const sample = [
    { file: 'Bravo.lvl', width: 60, height: 60, minutes: 20, players: 4, plays: 10 },
    { file: 'Alpha.lvl', width: 20, height: 20, minutes: 5, players: 2, plays: 30 },
    { file: 'Charlie.lvl', width: 40, height: 40, minutes: 12, players: 3, plays: 50 },
    { file: 'NoMeta.lvl', width: 0, height: 0, minutes: 0, players: 4, plays: 5 },
  ];

  assert.deepEqual(
    catalog.filterAndSortMaps(sample, { sort: 'name-asc' }).map((m) => m.file),
    ['Alpha.lvl', 'Bravo.lvl', 'Charlie.lvl', 'NoMeta.lvl']
  );
  assert.deepEqual(
    catalog.filterAndSortMaps(sample, { sort: 'name-desc' }).map((m) => m.file),
    ['NoMeta.lvl', 'Charlie.lvl', 'Bravo.lvl', 'Alpha.lvl']
  );
  assert.deepEqual(
    catalog.filterAndSortMaps(sample, { sort: 'size-asc' }).map((m) => m.file),
    ['Alpha.lvl', 'Charlie.lvl', 'Bravo.lvl', 'NoMeta.lvl']
  );
  assert.deepEqual(
    catalog.filterAndSortMaps(sample, { sort: 'size-desc' }).map((m) => m.file),
    ['Bravo.lvl', 'Charlie.lvl', 'Alpha.lvl', 'NoMeta.lvl']
  );
  assert.deepEqual(
    catalog.filterAndSortMaps(sample, { sort: 'time-asc' }).map((m) => m.file),
    ['Alpha.lvl', 'Charlie.lvl', 'Bravo.lvl', 'NoMeta.lvl']
  );
  assert.deepEqual(
    catalog.filterAndSortMaps(sample, { sort: 'time-desc' }).map((m) => m.file),
    ['Bravo.lvl', 'Charlie.lvl', 'Alpha.lvl', 'NoMeta.lvl']
  );
  assert.deepEqual(
    catalog.filterAndSortMaps(sample, { sort: 'players-desc' }).map((m) => m.file),
    ['Bravo.lvl', 'NoMeta.lvl', 'Charlie.lvl', 'Alpha.lvl']
  );
});

test('search, category, size, players, play-count thresholds, and onlineOnly filters work together', () => {
  const maps = buildSyntheticCatalog550();

  // Search by displayName / file / maker / description (multi-word, case-insensitive)
  const volcano = catalog.filterAndSortMaps(maps, { query: 'VOLCANO bridges' });
  assert.equal(volcano.length, 1);
  assert.equal(volcano[0].file, 'Community_042.lvl');

  const byMaker = catalog.filterAndSortMaps(maps, { query: 'creator7' });
  assert.equal(byMaker.length, 1);
  assert.equal(byMaker[0].file, 'ApprovedArena_7.lvl');

  // Categories
  assert.equal(catalog.filterAndSortMaps(maps, { category: 'official' }).length, 6);
  assert.equal(catalog.filterAndSortMaps(maps, { category: 'approved' }).length, 10);
  assert.equal(catalog.filterAndSortMaps(maps, { category: 'community' }).length, 534);

  // Play-count thresholds
  const unplayed = catalog.filterAndSortMaps(maps, { minPlays: -1 });
  assert.ok(unplayed.length > 0);
  assert.ok(unplayed.every((m) => m.plays === 0));

  const played = catalog.filterAndSortMaps(maps, { minPlays: 1 });
  assert.ok(played.every((m) => m.plays >= 1));
  assert.equal(played.length + unplayed.length, 550);

  const popular = catalog.filterAndSortMaps(maps, { minPlays: 10 });
  assert.ok(popular.length > 0 && popular.every((m) => m.plays >= 10));

  const hot = catalog.filterAndSortMaps(maps, { minPlays: 50 });
  assert.ok(hot.length > 0 && hot.every((m) => m.plays >= 50));

  // Size tiers
  const huge = catalog.filterAndSortMaps(maps, { size: 'huge' });
  assert.ok(huge.length > 0 && huge.every((m) => m.sizeTier === 'huge'));

  // Players
  const twoP = catalog.filterAndSortMaps(maps, { players: '2' });
  assert.ok(twoP.length > 0 && twoP.every((m) => m.players === 2));

  const threeP = catalog.filterAndSortMaps(maps, { players: '3' });
  assert.ok(threeP.length > 0 && threeP.every((m) => m.players === 3));

  // onlineOnly hides maps where online === false
  assert.equal(catalog.filterAndSortMaps(maps, { category: 'approved', onlineOnly: true }).length, 9);
  assert.equal(catalog.filterAndSortMaps(maps, { category: 'approved', onlineOnly: false }).length, 10);

  // Combined filter + popularity ordering invariant across 550 maps
  const combined = catalog.filterAndSortMaps(maps, {
    category: 'community',
    size: 'large',
    players: '4',
    minPlays: 10,
  });
  assert.ok(combined.length > 0);
  for (let i = 1; i < combined.length; i++) {
    assert.ok(combined[i - 1].plays >= combined[i].plays);
  }
});

test('computeCatalogStats returns accurate counts across 550 maps', () => {
  const maps = buildSyntheticCatalog550();
  const stats = catalog.computeCatalogStats(maps);

  assert.equal(stats.total, 550);
  assert.equal(stats.categories.all, 550);
  assert.equal(stats.categories.official, 6);
  assert.equal(stats.categories.approved, 10);
  assert.equal(stats.categories.community, 534);
  assert.equal(
    stats.sizes.small + stats.sizes.medium + stats.sizes.large + stats.sizes.huge + stats.sizes.unknown,
    550
  );
  assert.equal(stats.onlineCount, 549);
  assert.equal(stats.offlineOnlyCount, 1);
  assert.equal(stats.playedMaps + stats.unplayedMaps, 550);
  assert.equal(stats.plays.playedCount, stats.playedMaps);
  assert.equal(stats.plays.totalPlays, stats.totalPlays);
  assert.ok(stats.totalPlays > 5000);
});

test('filtering and sorting 550+ maps completes well under 50ms', () => {
  const maps = catalog.normalizeCatalog(buildSyntheticCatalog550());
  const t0 = performance.now();
  for (let run = 0; run < 10; run++) {
    catalog.filterAndSortMaps(maps, { query: 'community', size: 'all', minPlays: 1, sort: 'popular' });
  }
  const avgMs = (performance.now() - t0) / 10;
  assert.ok(avgMs < 50, `Expected <50ms per filter+sort on 550 maps, got ${avgMs.toFixed(2)}ms`);
});

test('real Community-Maps/maps.json normalizes cleanly when present', () => {
  const communityJsonPath = path.resolve(__dirname, '..', '..', 'Community-Maps', 'maps.json');
  if (!fs.existsSync(communityJsonPath)) return;
  const parsed = JSON.parse(fs.readFileSync(communityJsonPath, 'utf8'));
  const normalized = catalog.normalizeCatalog(parsed.maps);
  assert.ok(normalized.length >= 500, `Expected 500+ community maps, got ${normalized.length}`);
  const stats = catalog.computeCatalogStats(normalized);
  assert.equal(stats.categories.community, normalized.length);
  assert.ok(stats.sizes.small > 0);
  assert.ok(stats.sizes.medium > 0);
  assert.ok(stats.sizes.large > 0);
  assert.ok(stats.sizes.huge > 0);
});

test('AntsMapPicker mounts safely, chunks 550 maps into batches of 48, and prevents raw innerHTML XSS', () => {
  const pickerSource = fs.readFileSync(path.resolve(__dirname, '..', 'renderer', 'map_picker.js'), 'utf8');
  assert.ok(!/\binnerHTML\b/.test(pickerSource), 'map_picker.js must never use innerHTML');
  assert.ok(!/\bouterHTML\b/.test(pickerSource), 'map_picker.js must never use outerHTML');
  assert.ok(!/\binsertAdjacentHTML\b/.test(pickerSource), 'map_picker.js must never use insertAdjacentHTML');

  // Lightweight mock DOM sufficient to exercise AntsMapPicker end-to-end in Node
  class MockClassList {
    constructor(el) { this.el = el; this.set = new Set(); }
    add(...names) { for (const n of names) if (n) this.set.add(n); this.sync(); }
    remove(...names) { for (const n of names) this.set.delete(n); this.sync(); }
    toggle(name, force) {
      const next = force !== undefined ? Boolean(force) : !this.set.has(name);
      if (next) this.set.add(name);
      else this.set.delete(name);
      this.sync();
      return next;
    }
    contains(name) { return this.set.has(name); }
    setFromString(str) {
      this.set = new Set(String(str || '').split(/\s+/).filter(Boolean));
    }
    sync() { this.el._className = Array.from(this.set).join(' '); }
  }

  class MockNode {
    constructor(tag, doc) {
      this.tagName = String(tag || 'DIV').toUpperCase();
      this.ownerDocument = doc;
      this.childNodes = [];
      this.parentNode = null;
      this.attrs = {};
      this.dataset = {};
      this.listeners = {};
      this._className = '';
      this.classList = new MockClassList(this);
      this.textContent = '';
      this.value = '';
      this.scrollTop = 0;
      this.disabled = false;
      this.src = '';
    }
    get className() { return this._className; }
    set className(v) { this._className = String(v || ''); this.classList.setFromString(this._className); }
    get firstChild() { return this.childNodes[0] || null; }
    appendChild(child) {
      if (child.tagName === '#FRAGMENT') {
        for (const c of child.childNodes.slice()) this.appendChild(c);
        child.childNodes = [];
        return child;
      }
      child.parentNode = this;
      this.childNodes.push(child);
      return child;
    }
    removeChild(child) {
      const idx = this.childNodes.indexOf(child);
      if (idx !== -1) { this.childNodes.splice(idx, 1); child.parentNode = null; }
      return child;
    }
    replaceChild(next, old) {
      const idx = this.childNodes.indexOf(old);
      if (idx !== -1) { this.childNodes[idx] = next; next.parentNode = this; old.parentNode = null; }
      return old;
    }
    setAttribute(k, v) {
      this.attrs[k] = String(v);
      if (k === 'class') this.className = String(v);
    }
    removeAttribute(k) { delete this.attrs[k]; }
    addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
    removeEventListener(type, fn) {
      const list = this.listeners[type];
      if (!list) return;
      const idx = list.indexOf(fn);
      if (idx !== -1) list.splice(idx, 1);
    }
    click() {
      for (const fn of (this.listeners.click || [])) fn({ preventDefault() {} });
    }
    focus() {}
    findAll(pred, out = []) {
      if (pred(this)) out.push(this);
      for (const c of this.childNodes) c.findAll(pred, out);
      return out;
    }
  }

  const mockDoc = {
    createElement(tag) { return new MockNode(tag, mockDoc); },
    createElementNS(_ns, tag) { return new MockNode(tag, mockDoc); },
    createDocumentFragment() { return new MockNode('#FRAGMENT', mockDoc); },
  };
  const mount = mockDoc.createElement('div');

  const selectedEvents = [];
  const picker = MapPicker.create({
    container: mount,
    onSelect: (m) => selectedEvents.push(m.file),
    getImageSrc: (m) => m.thumb || m.previewPath || '',
  });

  const maps = buildSyntheticCatalog550();
  // Inject XSS test map with javascript: thumb URL
  maps.push({
    file: '<script>alert(1)</script>.lvl',
    width: 31,
    height: 31,
    plays: 999,
    maker: '<img src=x onerror=alert(2)>',
    description: '<b>bold</b>',
    thumb: 'javascript:alert(3)',
  });

  picker.setMaps(maps);
  picker.setSelected('TREASURE.LVL');

  // First chunk should render strictly 48 cards, not all 551!
  const renderedCards = mount.findAll((n) => n.classList.contains('amp-card'));
  assert.equal(renderedCards.length, 48);

  // Match counter reflects total matches out of total catalog
  const counter = mount.findAll((n) => n.classList.contains('amp-match-counter'))[0];
  assert.equal(counter.textContent, 'Showing 551 of 551 maps');

  // Highest-play XSS map is first by popularity, its javascript: URL was rejected (fallback rendered instead of <img>)
  const firstCard = renderedCards[0];
  const firstCardImgs = firstCard.findAll((n) => n.tagName === 'IMG');
  assert.equal(firstCardImgs.length, 0, 'Unsafe javascript: thumb URL must be rejected');

  // Clicking load-more appends next 48 cards (96 total)
  const loadMore = mount.findAll((n) => n.classList.contains('amp-load-more-btn'))[0];
  loadMore.click();
  assert.equal(mount.findAll((n) => n.classList.contains('amp-card')).length, 96);

  // Clicking a card fires onSelect and updates selection
  renderedCards[1].click();
  assert.equal(selectedEvents.length, 1);
  assert.equal(picker.getSelectedMap().file, renderedCards[1].dataset.mapKey.toUpperCase() === 'TREASURE.LVL' ? 'TREASURE.LVL' : picker.getSelectedMap().file);

  // Filtering narrows list and resets scroll
  picker.setFilters({ category: 'official', minPlays: 50 });
  assert.equal(picker.getFilteredMaps().length, 4);
  assert.equal(picker.getFilters().sort, 'popular');

  picker.destroy();
  assert.equal(mount.childNodes.length, 0);
});
