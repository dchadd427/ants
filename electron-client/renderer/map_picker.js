(function (root, factory) {
  'use strict';
  const api = factory(root);
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  }
  if (root && typeof root === 'object') {
    root.AntsMapPicker = api;
  }
})(typeof globalThis !== 'undefined' ? globalThis : typeof self !== 'undefined' ? self : this, function (root) {
  'use strict';

  const SVG_NS = 'http://www.w3.org/2000/svg';
  const DEFAULT_BATCH_SIZE = 48;

  const SIZE_CHIPS = Object.freeze([
    Object.freeze({ value: 'all', label: 'All Sizes' }),
    Object.freeze({ value: 'small', label: 'Small' }),
    Object.freeze({ value: 'medium', label: 'Medium' }),
    Object.freeze({ value: 'large', label: 'Large' }),
    Object.freeze({ value: 'huge', label: 'Huge' }),
  ]);

  const PLAY_CHIPS = Object.freeze([
    Object.freeze({ value: 0, label: 'Any Plays' }),
    Object.freeze({ value: 1, label: 'Played (1+)' }),
    Object.freeze({ value: 10, label: 'Popular (10+)' }),
    Object.freeze({ value: 50, label: 'Hot (50+)' }),
    Object.freeze({ value: -1, label: 'Unplayed' }),
  ]);

  const PLAYER_CHIPS = Object.freeze([
    Object.freeze({ value: 'all', label: 'Any' }),
    Object.freeze({ value: '2', label: '2P' }),
    Object.freeze({ value: '3', label: '3P' }),
    Object.freeze({ value: '4', label: '4P' }),
  ]);

  function getCatalog() {
    if (root && root.AntsMapCatalog) return root.AntsMapCatalog;
    if (typeof require === 'function') {
      try {
        return require('../src/map_catalog');
      } catch (_err) {}
    }
    throw new Error('AntsMapCatalog must be loaded before AntsMapPicker.');
  }

  const ELECTRON_SAFE_FILE_PREVIEW_RE =
    /^file:\/\/\/[^\0?#]*(?:(?:\/assets\/ui_3d\/map_previews_3d\/|\/web\/front\/|\/Community-Maps\/previews\/)[^\/\\?#]+\.(?:png|webp|jpg|jpeg)|\/maps-cache\/thumbs\/[0-9a-f]{16}_\d+\.(?:png|webp))$/i;

  function isElectronContext() {
    return Boolean(root && typeof root.antsBridge === 'object' && root.antsBridge !== null);
  }

  function isSafeImageUrl(raw) {
    if (typeof raw !== 'string') return false;
    const url = raw.trim();
    if (!url || /[\x00-\x1f\x7f]/.test(url)) return false;
    if (/^https?:\/\//i.test(url)) {
      try {
        const parsed = new URL(url);
        return !parsed.username && !parsed.password;
      } catch (_err) {
        return false;
      }
    }
    if (/^file:\/\//i.test(url)) {
      if (!isElectronContext()) return false;
      if (/(?:^|[\/\\])\.\.(?:[\/\\]|$)/.test(url)) return false;
      return ELECTRON_SAFE_FILE_PREVIEW_RE.test(url.replace(/\\/g, '/'));
    }
    if (/^\/(?!\/)/.test(url) || /^\.\.?\//.test(url)) {
      return true;
    }
    if (/^data:image\/(?:png|jpeg|jpg|webp|gif);base64,[A-Za-z0-9+/=]+$/i.test(url)) return true;
    return false;
  }

  function normalizeLocalImageSrc(raw) {
    if (typeof raw !== 'string') return '';
    const trimmed = raw.trim();
    if (!trimmed) return '';
    if (isSafeImageUrl(trimmed)) return trimmed;
    // Windows drive path (Electron local preview directories only)
    if (isElectronContext() && /^[A-Za-z]:[\\/]/.test(trimmed)) {
      const asFileUrl = `file:///${trimmed.replace(/\\/g, '/')}`;
      return isSafeImageUrl(asFileUrl) ? asFileUrl : '';
    }
    return '';
  }

  function mapInitials(displayName) {
    const clean = String(displayName || '').replace(/[^A-Za-z0-9 ]+/g, ' ').trim();
    if (!clean) return '??';
    const parts = clean.split(/\s+/).filter(Boolean);
    if (parts.length >= 2) return (parts[0][0] + parts[1][0]).toUpperCase();
    return clean.slice(0, 2).toUpperCase();
  }

  function formatCompactPlays(n) {
    const count = typeof n === 'number' && Number.isFinite(n) && n > 0 ? Math.floor(n) : 0;
    if (count >= 10000) return `${Math.round(count / 1000)}k`;
    if (count >= 1000) return `${(count / 1000).toFixed(1).replace(/\.0$/, '')}k`;
    return String(count);
  }

  function formatCategoryLabel(category) {
    if (category === 'official') return 'Official';
    if (category === 'approved') return 'Approved';
    return 'Community';
  }

  function createSvg(doc, viewBox, className, shapes) {
    const svg = doc.createElementNS(SVG_NS, 'svg');
    svg.setAttribute('viewBox', viewBox);
    svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor');
    svg.setAttribute('stroke-width', '2');
    svg.setAttribute('stroke-linecap', 'round');
    svg.setAttribute('stroke-linejoin', 'round');
    svg.setAttribute('aria-hidden', 'true');
    if (className) svg.setAttribute('class', className);
    for (let i = 0; i < shapes.length; i++) {
      const spec = shapes[i];
      const node = doc.createElementNS(SVG_NS, spec.tag);
      const keys = Object.keys(spec.attrs);
      for (let k = 0; k < keys.length; k++) {
        node.setAttribute(keys[k], spec.attrs[keys[k]]);
      }
      svg.appendChild(node);
    }
    return svg;
  }

  function createSearchIcon(doc) {
    return createSvg(doc, '0 0 24 24', 'amp-ico', [
      { tag: 'circle', attrs: { cx: '11', cy: '11', r: '7' } },
      { tag: 'line', attrs: { x1: '20', y1: '20', x2: '16.65', y2: '16.65' } },
    ]);
  }

  function createGridIcon(doc) {
    return createSvg(doc, '0 0 24 24', 'amp-ico', [
      { tag: 'rect', attrs: { x: '3', y: '3', width: '7', height: '7', rx: '1.2' } },
      { tag: 'rect', attrs: { x: '14', y: '3', width: '7', height: '7', rx: '1.2' } },
      { tag: 'rect', attrs: { x: '3', y: '14', width: '7', height: '7', rx: '1.2' } },
      { tag: 'rect', attrs: { x: '14', y: '14', width: '7', height: '7', rx: '1.2' } },
    ]);
  }

  function createListIcon(doc) {
    return createSvg(doc, '0 0 24 24', 'amp-ico', [
      { tag: 'line', attrs: { x1: '8', y1: '6', x2: '21', y2: '6' } },
      { tag: 'line', attrs: { x1: '8', y1: '12', x2: '21', y2: '12' } },
      { tag: 'line', attrs: { x1: '8', y1: '18', x2: '21', y2: '18' } },
      { tag: 'circle', attrs: { cx: '4', cy: '6', r: '1' } },
      { tag: 'circle', attrs: { cx: '4', cy: '12', r: '1' } },
      { tag: 'circle', attrs: { cx: '4', cy: '18', r: '1' } },
    ]);
  }

  function createShuffleIcon(doc) {
    return createSvg(doc, '0 0 24 24', 'amp-ico', [
      { tag: 'polyline', attrs: { points: '16 3 21 3 21 8' } },
      { tag: 'line', attrs: { x1: '4', y1: '20', x2: '21', y2: '3' } },
      { tag: 'polyline', attrs: { points: '21 16 21 21 16 21' } },
      { tag: 'line', attrs: { x1: '15', y1: '15', x2: '21', y2: '21' } },
      { tag: 'line', attrs: { x1: '4', y1: '4', x2: '9', y2: '9' } },
    ]);
  }

  function createCheckIcon(doc) {
    return createSvg(doc, '0 0 24 24', 'amp-ico-check', [
      { tag: 'polyline', attrs: { points: '20 6 9 17 4 12' } },
    ]);
  }

  /**
   * Creates an interactive high-density lobby map browser for 500+ maps.
   *
   * @param {object} options
   * @param {HTMLElement} options.container Mount element.
   * @param {(map: object) => void} [options.onSelect] Fired when user picks a map.
   * @param {(map: object) => string} [options.getImageSrc] Resolves preview image src for a map.
   * @param {object} [options.initialFilters] Initial filter state patch.
   * @param {number} [options.batchSize=48] Cards rendered per incremental batch.
   * @param {'grid'|'list'} [options.initialDensity='grid'] Initial card density.
   * @param {boolean} [options.disabled=false] Read-only browse mode (e.g. non-leader guest).
   */
  function create(options) {
    const opts = options && typeof options === 'object' ? options : {};
    const container = opts.container;
    if (!container || typeof container.appendChild !== 'function') {
      throw new Error('AntsMapPicker.create requires a valid DOM container element.');
    }

    const doc = container.ownerDocument || root.document;
    const catalog = getCatalog();
    const onSelect = typeof opts.onSelect === 'function' ? opts.onSelect : null;
    const getImageSrc = typeof opts.getImageSrc === 'function' ? opts.getImageSrc : null;
    const getFallbackImageSrc = typeof opts.getFallbackImageSrc === 'function' ? opts.getFallbackImageSrc : null;
    const batchSize =
      Number.isInteger(opts.batchSize) && opts.batchSize >= 12 && opts.batchSize <= 200
        ? opts.batchSize
        : DEFAULT_BATCH_SIZE;

    let destroyed = false;
    let disabled = Boolean(opts.disabled);
    let density = opts.initialDensity === 'list' ? 'list' : 'grid';
    let filters = catalog.normalizeFilters(opts.initialFilters);
    let allMaps = [];
    let mapByKey = new Map();
    let stats = catalog.computeCatalogStats([]);
    let filteredMaps = [];
    let selectedKey = '';
    let renderedCount = 0;
    let cardNodesByKey = new Map();
    let observer = null;

    function el(tag, className, text) {
      const node = doc.createElement(tag);
      if (className) node.className = className;
      if (text !== undefined && text !== null) node.textContent = String(text);
      return node;
    }

    function clearNode(node) {
      while (node.firstChild) node.removeChild(node.firstChild);
    }

    function resolveImageSrc(map) {
      if (!map) return '';
      if (getImageSrc) {
        try {
          const custom = getImageSrc(map);
          const safe = normalizeLocalImageSrc(custom);
          if (safe) return safe;
        } catch (_err) {}
      }
      const fallback = map.previewPath || map.thumb || '';
      return normalizeLocalImageSrc(fallback);
    }

    function resolveFallbackImageSrc(map, primarySrc) {
      if (!map) return '';
      if (getFallbackImageSrc) {
        try {
          const customFb = getFallbackImageSrc(map);
          const safeFb = normalizeLocalImageSrc(customFb);
          if (safeFb && safeFb !== primarySrc) return safeFb;
        } catch (_err) {}
      }
      const thumbFb = normalizeLocalImageSrc(map.thumb || '');
      if (thumbFb && thumbFb !== primarySrc) return thumbFb;
      return '';
    }

    function buildThumbFallback(map, isHero) {
      const wrap = el('div', isHero ? 'amp-thumb-fallback is-hero' : 'amp-thumb-fallback');
      wrap.appendChild(el('span', 'amp-thumb-initials', mapInitials(map.displayName)));
      if (map.width > 0 && map.height > 0) {
        wrap.appendChild(el('span', 'amp-thumb-dims', `${map.width}\u00d7${map.height}`));
      }
      return wrap;
    }

    function buildThumbImage(map, isHero) {
      const primarySrc = resolveImageSrc(map);
      const fallbackSrc = resolveFallbackImageSrc(map, primarySrc);
      const initialSrc = primarySrc || fallbackSrc;
      if (!initialSrc) return buildThumbFallback(map, isHero);
      const img = el('img', isHero ? 'amp-hero-img' : 'amp-card-img');
      img.alt = map.displayName;
      img.loading = isHero ? 'eager' : 'lazy';
      img.decoding = 'async';
      img.src = initialSrc;
      let triedFallback = initialSrc === fallbackSrc;
      img.addEventListener('error', () => {
        if (!triedFallback && fallbackSrc && fallbackSrc !== initialSrc) {
          triedFallback = true;
          img.src = fallbackSrc;
          return;
        }
        if (img.parentNode) {
          img.parentNode.replaceChild(buildThumbFallback(map, isHero), img);
        }
      });
      return img;
    }

    // ==================== STATIC SKELETON (preserves search focus!) ====================
    clearNode(container);
    const rootEl = el('div', 'amp-root');
    if (disabled) rootEl.classList.add('is-disabled');

    // 1. Selected Map Hero Banner
    const heroEl = el('section', 'amp-hero');
    heroEl.setAttribute('aria-label', 'Selected map preview');
    rootEl.appendChild(heroEl);

    // 2. Top Toolbar: Search + Sort + Random + Grid/List toggle
    const toolbarEl = el('div', 'amp-toolbar');

    const searchWrap = el('div', 'amp-search-wrap');
    searchWrap.appendChild(createSearchIcon(doc));
    const searchInput = el('input', 'amp-search-input');
    searchInput.type = 'search';
    searchInput.autocomplete = 'off';
    searchInput.spellcheck = false;
    searchInput.placeholder = 'Search maps by name, maker, or notes...';
    searchInput.setAttribute('aria-label', 'Search maps');
    searchInput.value = filters.query;
    searchWrap.appendChild(searchInput);

    const searchClearBtn = el('button', 'amp-search-clear hidden', '\u00d7');
    searchClearBtn.type = 'button';
    searchClearBtn.title = 'Clear search';
    searchClearBtn.setAttribute('aria-label', 'Clear search');
    searchWrap.appendChild(searchClearBtn);
    toolbarEl.appendChild(searchWrap);

    const controlsGroup = el('div', 'amp-toolbar-controls');

    const sortSelect = el('select', 'amp-sort-select');
    sortSelect.setAttribute('aria-label', 'Sort maps');
    for (let i = 0; i < catalog.SORT_OPTIONS.length; i++) {
      const sOpt = catalog.SORT_OPTIONS[i];
      const optEl = el('option', '', sOpt.label);
      optEl.value = sOpt.id;
      if (sOpt.id === filters.sort) optEl.selected = true;
      sortSelect.appendChild(optEl);
    }
    controlsGroup.appendChild(sortSelect);

    const randomBtn = el('button', 'amp-icon-btn amp-random-btn');
    randomBtn.type = 'button';
    randomBtn.title = 'Pick a random map from matching results';
    randomBtn.setAttribute('aria-label', 'Pick random map');
    randomBtn.appendChild(createShuffleIcon(doc));
    randomBtn.appendChild(el('span', 'amp-random-label', 'Random'));
    controlsGroup.appendChild(randomBtn);

    const densityToggle = el('div', 'amp-density-toggle');
    densityToggle.setAttribute('role', 'group');
    densityToggle.setAttribute('aria-label', 'Map display density');

    const gridBtn = el('button', 'amp-density-btn');
    gridBtn.type = 'button';
    gridBtn.dataset.density = 'grid';
    gridBtn.title = 'Card grid view';
    gridBtn.setAttribute('aria-label', 'Grid view');
    gridBtn.appendChild(createGridIcon(doc));

    const listBtn = el('button', 'amp-density-btn');
    listBtn.type = 'button';
    listBtn.dataset.density = 'list';
    listBtn.title = 'Compact list view';
    listBtn.setAttribute('aria-label', 'Compact list view');
    listBtn.appendChild(createListIcon(doc));

    densityToggle.appendChild(gridBtn);
    densityToggle.appendChild(listBtn);
    controlsGroup.appendChild(densityToggle);

    toolbarEl.appendChild(controlsGroup);
    rootEl.appendChild(toolbarEl);

    // 3. Filter Ribbon (Category tabs + Size / Plays / Players chips + Match Counter + Reset)
    const ribbonEl = el('div', 'amp-filter-ribbon');

    const catRow = el('div', 'amp-cat-row');
    const catTabsEl = el('div', 'amp-cat-tabs');
    catTabsEl.setAttribute('role', 'tablist');
    catTabsEl.setAttribute('aria-label', 'Map categories');
    catRow.appendChild(catTabsEl);

    const statusRight = el('div', 'amp-status-right');
    const matchCounterEl = el('span', 'amp-match-counter', 'Showing 0 of 0 maps');
    statusRight.appendChild(matchCounterEl);

    const resetBtn = el('button', 'amp-reset-btn hidden', 'Reset filters');
    resetBtn.type = 'button';
    statusRight.appendChild(resetBtn);
    catRow.appendChild(statusRight);
    ribbonEl.appendChild(catRow);

    const chipsRow = el('div', 'amp-chips-row');

    const sizeGroupEl = el('div', 'amp-chip-group');
    sizeGroupEl.setAttribute('role', 'group');
    sizeGroupEl.setAttribute('aria-label', 'Filter by map size');
    chipsRow.appendChild(sizeGroupEl);

    const playsGroupEl = el('div', 'amp-chip-group');
    playsGroupEl.setAttribute('role', 'group');
    playsGroupEl.setAttribute('aria-label', 'Filter by play count');
    chipsRow.appendChild(playsGroupEl);

    const playersGroupEl = el('div', 'amp-chip-group');
    playersGroupEl.setAttribute('role', 'group');
    playersGroupEl.setAttribute('aria-label', 'Filter by max players');
    chipsRow.appendChild(playersGroupEl);

    const onlineToggleBtn = el('button', 'amp-chip amp-online-chip hidden', 'Online Ready');
    onlineToggleBtn.type = 'button';
    chipsRow.appendChild(onlineToggleBtn);

    ribbonEl.appendChild(chipsRow);
    rootEl.appendChild(ribbonEl);

    // 4. Scrollable Virtualized / Chunked Cards Viewport
    const viewportEl = el('div', 'amp-viewport');
    const cardsEl = el('div', 'amp-cards');
    viewportEl.appendChild(cardsEl);

    const footerEl = el('div', 'amp-list-footer hidden');
    const footerCountEl = el('span', 'amp-footer-note');
    const loadMoreBtn = el('button', 'amp-load-more-btn', 'Load More Maps');
    loadMoreBtn.type = 'button';
    footerEl.appendChild(footerCountEl);
    footerEl.appendChild(loadMoreBtn);
    viewportEl.appendChild(footerEl);

    const sentinelEl = el('div', 'amp-sentinel');
    sentinelEl.setAttribute('aria-hidden', 'true');
    viewportEl.appendChild(sentinelEl);

    rootEl.appendChild(viewportEl);
    container.appendChild(rootEl);

    // ==================== RENDER HELPERS ====================
    function syncToolbarState() {
      if (searchInput.value !== filters.query) {
        searchInput.value = filters.query;
      }
      searchClearBtn.classList.toggle('hidden', !filters.query);
      sortSelect.value = filters.sort;
      gridBtn.classList.toggle('active', density === 'grid');
      gridBtn.setAttribute('aria-pressed', density === 'grid' ? 'true' : 'false');
      listBtn.classList.toggle('active', density === 'list');
      listBtn.setAttribute('aria-pressed', density === 'list' ? 'true' : 'false');
      cardsEl.classList.toggle('is-grid', density === 'grid');
      cardsEl.classList.toggle('is-list', density === 'list');
      randomBtn.disabled = disabled || filteredMaps.length === 0;
    }

    function renderHero() {
      clearNode(heroEl);
      const selected = selectedKey ? mapByKey.get(selectedKey) || null : null;

      if (!selected) {
        heroEl.classList.add('is-empty');
        const emptyMsg = el('div', 'amp-hero-empty');
        emptyMsg.appendChild(el('div', 'amp-hero-empty-title', allMaps.length ? 'Select a Map' : 'Loading Maps...'));
        emptyMsg.appendChild(
          el(
            'div',
            'amp-hero-empty-sub',
            allMaps.length
              ? `Browse ${catalog.formatPlayCount(allMaps.length)} maps below by popularity, size, or search.`
              : 'Waiting for map catalog.'
          )
        );
        heroEl.appendChild(emptyMsg);
        return;
      }

      heroEl.classList.remove('is-empty');

      const media = el('div', 'amp-hero-media');
      media.appendChild(buildThumbImage(selected, true));
      heroEl.appendChild(media);

      const info = el('div', 'amp-hero-info');

      const head = el('div', 'amp-hero-head');
      const titleWrap = el('div', 'amp-hero-title-wrap');
      const titleEl = el('div', 'amp-hero-title', selected.displayName);
      titleEl.title = selected.file;
      titleWrap.appendChild(titleEl);
      titleWrap.appendChild(el('span', `amp-cat-badge is-${selected.category}`, formatCategoryLabel(selected.category)));
      if (selected.online === false) {
        const offBadge = el('span', 'amp-warn-badge', 'Offline Only');
        if (selected.onlineWhy) offBadge.title = `Not eligible for online rooms (${selected.onlineWhy})`;
        titleWrap.appendChild(offBadge);
      } else if (selected.heavy) {
        const heavyBadge = el('span', 'amp-warn-badge', 'Heavy');
        heavyBadge.title = 'High starting ant count — may run slower on some devices';
        titleWrap.appendChild(heavyBadge);
      }
      head.appendChild(titleWrap);

      const playsPill = el(
        'span',
        selected.plays >= 10 ? 'amp-plays-pill is-hot' : selected.plays > 0 ? 'amp-plays-pill is-played' : 'amp-plays-pill',
        `\u25b6 ${catalog.formatPlaysLabel(selected.plays)}`
      );
      head.appendChild(playsPill);
      info.appendChild(head);

      const specs = el('div', 'amp-hero-specs');
      if (selected.width > 0 && selected.height > 0) {
        specs.appendChild(
          el('span', 'amp-spec-pill', `${selected.width}\u00d7${selected.height} \u00b7 ${catalog.sizeTierLabel(selected.sizeTier)}`)
        );
      } else if (selected.sizeTier !== 'unknown') {
        specs.appendChild(el('span', 'amp-spec-pill', catalog.sizeTierLabel(selected.sizeTier)));
      }
      if (selected.players > 0) {
        specs.appendChild(el('span', 'amp-spec-pill', `${selected.players} Players`));
      }
      if (selected.minutes > 0) {
        specs.appendChild(el('span', 'amp-spec-pill', `${selected.minutes} min`));
      }
      if (selected.maker) {
        specs.appendChild(el('span', 'amp-spec-pill is-maker', `by ${selected.maker}`));
      }
      if (specs.childNodes.length > 0) {
        info.appendChild(specs);
      }

      if (selected.description) {
        const desc = el('div', 'amp-hero-desc', selected.description);
        desc.title = selected.description;
        info.appendChild(desc);
      }

      heroEl.appendChild(info);
    }

    function renderFilterRibbon() {
      // Category tabs with live counts
      clearNode(catTabsEl);
      const cats = [
        { id: 'all', label: 'All', count: stats.categories.all },
        { id: 'official', label: 'Official', count: stats.categories.official },
        { id: 'community', label: 'Community', count: stats.categories.community },
      ];
      if (stats.categories.approved > 0 || filters.category === 'approved') {
        cats.push({ id: 'approved', label: 'Approved', count: stats.categories.approved });
      }

      for (let i = 0; i < cats.length; i++) {
        const c = cats[i];
        const active = filters.category === c.id;
        const btn = el('button', active ? 'amp-cat-tab active' : 'amp-cat-tab');
        btn.type = 'button';
        btn.setAttribute('role', 'tab');
        btn.setAttribute('aria-selected', active ? 'true' : 'false');
        btn.appendChild(el('span', '', c.label));
        btn.appendChild(el('span', 'amp-cat-count', String(c.count)));
        btn.addEventListener('click', () => {
          if (filters.category !== c.id) applyFilterPatch({ category: c.id });
        });
        catTabsEl.appendChild(btn);
      }

      // Match counter & Reset button
      matchCounterEl.textContent = `Showing ${catalog.formatPlayCount(filteredMaps.length)} of ${catalog.formatPlayCount(allMaps.length)} maps`;
      resetBtn.classList.toggle('hidden', catalog.isDefaultFilters(filters));

      // Size chips
      clearNode(sizeGroupEl);
      for (let i = 0; i < SIZE_CHIPS.length; i++) {
        const sc = SIZE_CHIPS[i];
        const active = filters.size === sc.value;
        const btn = el('button', active ? 'amp-chip active' : 'amp-chip', sc.label);
        btn.type = 'button';
        btn.setAttribute('aria-pressed', active ? 'true' : 'false');
        btn.addEventListener('click', () => {
          const nextSize = active && sc.value !== 'all' ? 'all' : sc.value;
          applyFilterPatch({ size: nextSize });
        });
        sizeGroupEl.appendChild(btn);
      }

      // Play-count chips
      clearNode(playsGroupEl);
      for (let i = 0; i < PLAY_CHIPS.length; i++) {
        const pc = PLAY_CHIPS[i];
        const active = filters.minPlays === pc.value;
        const btn = el('button', active ? 'amp-chip active' : 'amp-chip', pc.label);
        btn.type = 'button';
        btn.setAttribute('aria-pressed', active ? 'true' : 'false');
        btn.addEventListener('click', () => {
          const nextMin = active && pc.value !== 0 ? 0 : pc.value;
          applyFilterPatch({ minPlays: nextMin });
        });
        playsGroupEl.appendChild(btn);
      }

      // Players chips
      clearNode(playersGroupEl);
      for (let i = 0; i < PLAYER_CHIPS.length; i++) {
        const plc = PLAYER_CHIPS[i];
        const active = filters.players === plc.value;
        const btn = el('button', active ? 'amp-chip active' : 'amp-chip', plc.label);
        btn.type = 'button';
        btn.setAttribute('aria-pressed', active ? 'true' : 'false');
        btn.addEventListener('click', () => {
          const nextPlayers = active && plc.value !== 'all' ? 'all' : plc.value;
          applyFilterPatch({ players: nextPlayers });
        });
        playersGroupEl.appendChild(btn);
      }

      // Online-ready toggle chip (only displayed if catalog contains offline-only maps or filter is active)
      const showOnlineChip = stats.offlineOnlyCount > 0 || filters.onlineOnly;
      onlineToggleBtn.classList.toggle('hidden', !showOnlineChip);
      onlineToggleBtn.classList.toggle('active', filters.onlineOnly);
      onlineToggleBtn.setAttribute('aria-pressed', filters.onlineOnly ? 'true' : 'false');
    }

    function buildMapCard(map) {
      const key = map.file.toLowerCase();
      const isSelected = key === selectedKey;
      const card = el('button', isSelected ? 'amp-card is-selected' : 'amp-card');
      card.type = 'button';
      card.dataset.mapKey = key;
      card.setAttribute('aria-pressed', isSelected ? 'true' : 'false');
      if (disabled) card.setAttribute('aria-disabled', 'true');
      card.title = map.description ? `${map.displayName} — ${map.description}` : map.displayName;

      // Media stage
      const media = el('div', 'amp-card-media');
      media.appendChild(buildThumbImage(map, false));

      // Overlay badges for Grid view
      if (map.category === 'official' || map.category === 'approved') {
        media.appendChild(el('span', `amp-media-tag is-${map.category}`, formatCategoryLabel(map.category)));
      } else if (map.online === false) {
        media.appendChild(el('span', 'amp-media-tag is-warn', 'Offline'));
      }

      const playOverlay = el(
        'span',
        map.plays >= 10 ? 'amp-media-plays is-hot' : map.plays > 0 ? 'amp-media-plays is-played' : 'amp-media-plays',
        `\u25b6 ${formatCompactPlays(map.plays)}`
      );
      playOverlay.title = catalog.formatPlaysLabel(map.plays);
      media.appendChild(playOverlay);

      const checkBadge = el('span', 'amp-selected-badge');
      checkBadge.appendChild(createCheckIcon(doc));
      media.appendChild(checkBadge);

      card.appendChild(media);

      // Text / Meta body
      const body = el('div', 'amp-card-body');
      const titleRow = el('div', 'amp-card-title-row');
      titleRow.appendChild(el('span', 'amp-card-name', map.displayName));
      body.appendChild(titleRow);

      const metaRow = el('div', 'amp-card-meta');
      if (map.sizeTier !== 'unknown') {
        const sizeText = map.width > 0 && map.height > 0
          ? `${map.width}\u00d7${map.height}`
          : catalog.sizeTierLabel(map.sizeTier);
        const sizePill = el('span', `amp-meta-pill is-size-${map.sizeTier}`, sizeText);
        sizePill.title = `${catalog.sizeTierLabel(map.sizeTier)} map`;
        metaRow.appendChild(sizePill);
      }
      if (map.players > 0) {
        metaRow.appendChild(el('span', 'amp-meta-pill', `${map.players}P`));
      }
      if (map.minutes > 0) {
        metaRow.appendChild(el('span', 'amp-meta-pill', `${map.minutes}m`));
      }
      if (map.maker) {
        metaRow.appendChild(el('span', 'amp-card-maker', map.maker));
      } else if (density === 'list' && map.description) {
        metaRow.appendChild(el('span', 'amp-card-desc-inline', map.description));
      }
      body.appendChild(metaRow);
      card.appendChild(body);

      // Compact list right-side play counter
      const listRight = el('div', 'amp-card-list-right');
      listRight.appendChild(
        el(
          'span',
          map.plays >= 10 ? 'amp-list-plays is-hot' : map.plays > 0 ? 'amp-list-plays is-played' : 'amp-list-plays',
          `\u25b6 ${catalog.formatPlayCount(map.plays)}`
        )
      );
      card.appendChild(listRight);

      card.addEventListener('click', () => {
        if (disabled) return;
        selectMapInternal(map, true);
      });

      return card;
    }

    function updateFooterState() {
      const remaining = Math.max(0, filteredMaps.length - renderedCount);
      if (remaining <= 0) {
        footerEl.classList.add('hidden');
        return;
      }
      footerEl.classList.remove('hidden');
      footerCountEl.textContent = `Loaded ${catalog.formatPlayCount(renderedCount)} of ${catalog.formatPlayCount(filteredMaps.length)} matching maps`;
      const nextChunk = Math.min(batchSize, remaining);
      loadMoreBtn.textContent = `Load ${nextChunk} More (${catalog.formatPlayCount(remaining)} remaining)`;
    }

    function appendNextBatch() {
      if (destroyed || renderedCount >= filteredMaps.length) {
        updateFooterState();
        return;
      }
      const end = Math.min(filteredMaps.length, renderedCount + batchSize);
      const frag = doc.createDocumentFragment();
      for (let i = renderedCount; i < end; i++) {
        const map = filteredMaps[i];
        const node = buildMapCard(map);
        cardNodesByKey.set(map.file.toLowerCase(), node);
        frag.appendChild(node);
      }
      cardsEl.appendChild(frag);
      renderedCount = end;
      updateFooterState();
    }

    function renderCardsReset() {
      clearNode(cardsEl);
      cardNodesByKey = new Map();
      renderedCount = 0;
      viewportEl.scrollTop = 0;

      if (filteredMaps.length === 0) {
        footerEl.classList.add('hidden');
        const empty = el('div', 'amp-empty-state');
        empty.appendChild(
          el(
            'div',
            'amp-empty-title',
            allMaps.length === 0 ? 'No maps loaded yet.' : 'No maps match your current filters.'
          )
        );
        if (allMaps.length > 0 && !catalog.isDefaultFilters(filters)) {
          empty.appendChild(
            el('div', 'amp-empty-sub', 'Try widening your search query, size tier, or play-count filter.')
          );
          const btn = el('button', 'amp-empty-reset-btn', 'Reset All Filters');
          btn.type = 'button';
          btn.addEventListener('click', resetAllFilters);
          empty.appendChild(btn);
        }
        cardsEl.appendChild(empty);
        return;
      }

      appendNextBatch();
    }

    function updateSelectedCardHighlight(prevKey, nextKey) {
      if (prevKey && cardNodesByKey.has(prevKey)) {
        const prevNode = cardNodesByKey.get(prevKey);
        prevNode.classList.remove('is-selected');
        prevNode.setAttribute('aria-pressed', 'false');
      }
      if (nextKey && cardNodesByKey.has(nextKey)) {
        const nextNode = cardNodesByKey.get(nextKey);
        nextNode.classList.add('is-selected');
        nextNode.setAttribute('aria-pressed', 'true');
      }
    }

    function selectMapInternal(map, emit) {
      if (!map) return;
      const prevKey = selectedKey;
      selectedKey = map.file.toLowerCase();
      updateSelectedCardHighlight(prevKey, selectedKey);
      renderHero();
      if (emit && onSelect) {
        onSelect(map);
      }
    }

    function recomputeAndRender() {
      if (destroyed) return;
      filteredMaps = catalog.filterAndSortMaps(allMaps, filters);
      syncToolbarState();
      renderHero();
      renderFilterRibbon();
      renderCardsReset();
    }

    function applyFilterPatch(patch) {
      if (destroyed) return;
      filters = catalog.normalizeFilters({ ...filters, ...(patch && typeof patch === 'object' ? patch : {}) });
      recomputeAndRender();
    }

    function resetAllFilters() {
      filters = catalog.normalizeFilters({ sort: filters.sort });
      recomputeAndRender();
    }

    // ==================== EVENT LISTENERS ====================
    const onSearchInput = () => {
      applyFilterPatch({ query: searchInput.value });
    };
    const onSearchKeydown = (ev) => {
      if (ev.key === 'Escape' && searchInput.value) {
        ev.preventDefault();
        if (typeof ev.stopPropagation === 'function') ev.stopPropagation();
        applyFilterPatch({ query: '' });
      }
    };
    const onSearchClear = () => {
      applyFilterPatch({ query: '' });
      searchInput.focus();
    };
    const onSortChange = () => {
      applyFilterPatch({ sort: sortSelect.value });
    };
    const onRandomClick = () => {
      if (disabled || filteredMaps.length === 0) return;
      const pool = filteredMaps.length > 1
        ? filteredMaps.filter((m) => m.file.toLowerCase() !== selectedKey)
        : filteredMaps;
      const chosen = pool[Math.floor(Math.random() * pool.length)] || filteredMaps[0];
      if (chosen) selectMapInternal(chosen, true);
    };
    const onGridClick = () => setDensity('grid');
    const onListClick = () => setDensity('list');
    const onOnlineToggle = () => applyFilterPatch({ onlineOnly: !filters.onlineOnly });
    const onLoadMoreClick = () => appendNextBatch();

    searchInput.addEventListener('input', onSearchInput);
    searchInput.addEventListener('keydown', onSearchKeydown);
    searchClearBtn.addEventListener('click', onSearchClear);
    sortSelect.addEventListener('change', onSortChange);
    randomBtn.addEventListener('click', onRandomClick);
    gridBtn.addEventListener('click', onGridClick);
    listBtn.addEventListener('click', onListClick);
    resetBtn.addEventListener('click', resetAllFilters);
    onlineToggleBtn.addEventListener('click', onOnlineToggle);
    loadMoreBtn.addEventListener('click', onLoadMoreClick);

    if (typeof root.IntersectionObserver === 'function') {
      observer = new root.IntersectionObserver(
        (entries) => {
          for (let i = 0; i < entries.length; i++) {
            if (entries[i].isIntersecting) {
              appendNextBatch();
              break;
            }
          }
        },
        { root: viewportEl, rootMargin: '220px 0px' }
      );
      observer.observe(sentinelEl);
    }

    // ==================== PUBLIC CONTROLLER API ====================
    function setMaps(rawMaps) {
      if (destroyed) return;
      const listInput = Array.isArray(rawMaps)
        ? rawMaps
        : rawMaps && typeof rawMaps === 'object' && Array.isArray(rawMaps.maps)
          ? rawMaps.maps
          : [];
      allMaps = catalog.normalizeCatalog(listInput);
      mapByKey = new Map();
      for (let i = 0; i < allMaps.length; i++) {
        mapByKey.set(allMaps[i].file.toLowerCase(), allMaps[i]);
      }
      if (selectedKey && !mapByKey.has(selectedKey) && mapByKey.has(`${selectedKey}.lvl`)) {
        selectedKey = `${selectedKey}.lvl`;
      }
      stats = catalog.computeCatalogStats(allMaps);
      recomputeAndRender();
    }

    function setSelected(mapName) {
      if (destroyed) return;
      const prevKey = selectedKey;
      const rawName =
        typeof mapName === 'string'
          ? mapName
          : mapName && typeof mapName === 'object'
            ? mapName.file || mapName.name || ''
            : '';
      const candidate = String(rawName).trim().toLowerCase();
      if (!candidate) {
        selectedKey = '';
      } else if (mapByKey.has(candidate)) {
        selectedKey = candidate;
      } else if (mapByKey.has(`${candidate}.lvl`)) {
        selectedKey = `${candidate}.lvl`;
      } else {
        selectedKey = candidate;
      }
      updateSelectedCardHighlight(prevKey, selectedKey);
      renderHero();
    }

    function setFilters(patch) {
      applyFilterPatch(patch);
    }

    function getFilters() {
      return { ...filters };
    }

    function setDensity(mode) {
      if (destroyed) return;
      const next = mode === 'list' ? 'list' : 'grid';
      if (next === density) return;
      density = next;
      syncToolbarState();
      renderCardsReset();
    }

    function setDisabled(nextDisabled) {
      if (destroyed) return;
      disabled = Boolean(nextDisabled);
      rootEl.classList.toggle('is-disabled', disabled);
      randomBtn.disabled = disabled || filteredMaps.length === 0;
      cardNodesByKey.forEach((node) => {
        if (disabled) node.setAttribute('aria-disabled', 'true');
        else node.removeAttribute('aria-disabled');
      });
    }

    function getSelectedMap() {
      return selectedKey ? mapByKey.get(selectedKey) || null : null;
    }

    function getFilteredMaps() {
      return filteredMaps.slice();
    }

    function focusSearch() {
      if (destroyed) return;
      if (searchInput && typeof searchInput.focus === 'function') {
        searchInput.focus();
      }
    }

    function render() {
      recomputeAndRender();
    }

    function destroy() {
      if (destroyed) return;
      destroyed = true;
      if (observer) {
        try {
          observer.disconnect();
        } catch (_err) {}
        observer = null;
      }
      searchInput.removeEventListener('input', onSearchInput);
      searchInput.removeEventListener('keydown', onSearchKeydown);
      searchClearBtn.removeEventListener('click', onSearchClear);
      sortSelect.removeEventListener('change', onSortChange);
      randomBtn.removeEventListener('click', onRandomClick);
      gridBtn.removeEventListener('click', onGridClick);
      listBtn.removeEventListener('click', onListClick);
      resetBtn.removeEventListener('click', resetAllFilters);
      onlineToggleBtn.removeEventListener('click', onOnlineToggle);
      loadMoreBtn.removeEventListener('click', onLoadMoreClick);
      cardNodesByKey.clear();
      mapByKey.clear();
      allMaps = [];
      filteredMaps = [];
      clearNode(container);
    }

    // Initial render
    recomputeAndRender();

    return {
      setMaps,
      setSelected,
      setFilters,
      getFilters,
      setDensity,
      setDisabled,
      getSelectedMap,
      getFilteredMaps,
      focusSearch,
      render,
      destroy,
    };
  }

  return Object.freeze({
    DEFAULT_BATCH_SIZE,
    create,
  });
});
