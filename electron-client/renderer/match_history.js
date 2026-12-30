(function (root, factory) {
  'use strict';
  const api = factory(root);
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else {
    root.AntsMatchHistory = api;
  }
})(typeof self !== 'undefined' ? self : globalThis, function (root) {
  'use strict';

  function el(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function clearNode(node) {
    while (node && node.firstChild) node.removeChild(node.firstChild);
  }

  function formatDuration(seconds) {
    const s = Math.max(0, Math.floor(Number(seconds) || 0));
    return `${String(Math.floor(s / 60)).padStart(2, '0')}:${String(s % 60).padStart(2, '0')}`;
  }

  function formatTimestamp(endedSec) {
    const sec = Number(endedSec);
    if (!Number.isFinite(sec) || sec <= 0) return '';
    const d = new Date(sec * 1000);
    const diffMs = Date.now() - d.getTime();
    if (diffMs >= 0 && diffMs < 60000) return 'Just now';
    if (diffMs >= 0 && diffMs < 3600000) return `${Math.floor(diffMs / 60000)}m ago`;
    if (diffMs >= 0 && diffMs < 86400000) return `${Math.floor(diffMs / 3600000)}h ago`;
    return d.toLocaleDateString(undefined, { month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit' });
  }

  function seatDisplayName(seat) {
    if (!seat || typeof seat !== 'object') return 'Player';
    const base = seat.name || seat.color || 'Player';
    return seat.bot ? `${base} (${seat.bot})` : base;
  }

  function extractMatchId(item) {
    if (!item || typeof item !== 'object') return '';
    if (typeof item.id === 'string' && item.id.trim()) return item.id.trim();
    if (typeof item.file === 'string' && item.file.endsWith('.antsrep')) {
      return item.file.slice(0, -'.antsrep'.length);
    }
    return '';
  }

  function normalizeBaseUrl(raw) {
    const s = typeof raw === 'string' ? raw.trim() : '';
    if (!s) return '';
    return s.replace(/\/+$/, '');
  }

  function buildCanonicalMatchUrl(serverUrl, matchId) {
    const id = typeof matchId === 'string' ? matchId.trim() : '';
    if (!id) return '';
    const base = normalizeBaseUrl(serverUrl) || 'https://play.playants.org';
    return `${base}/match?id=${encodeURIComponent(id)}`;
  }

  function copyTextSafe(doc, textToCopy, done) {
    const targetDoc = doc || (typeof document !== 'undefined' ? document : null);
    const win = (targetDoc && targetDoc.defaultView) || (typeof window !== 'undefined' ? window : null);
    const nav = (win && win.navigator) || (typeof navigator !== 'undefined' ? navigator : null);
    const fallback = () => {
      let ok = false;
      try {
        if (targetDoc && targetDoc.body && typeof targetDoc.createElement === 'function') {
          const ta = targetDoc.createElement('textarea');
          ta.value = textToCopy;
          ta.setAttribute('readonly', '');
          if (ta.style) {
            ta.style.position = 'fixed';
            ta.style.opacity = '0';
          }
          targetDoc.body.appendChild(ta);
          if (typeof ta.select === 'function') ta.select();
          ok = Boolean(typeof targetDoc.execCommand === 'function' && targetDoc.execCommand('copy'));
          targetDoc.body.removeChild(ta);
        }
      } catch (_err) {
        ok = false;
      }
      done(ok);
    };
    if (nav && nav.clipboard && typeof nav.clipboard.writeText === 'function') {
      Promise.resolve(nav.clipboard.writeText(textToCopy)).then(
        () => done(true),
        () => fallback()
      );
    } else {
      fallback();
    }
  }

  function stripClanTag(rawName) {
    return String(rawName || '').trim().replace(/^\[[^\]]{1,12}\]\s*/, '').trim();
  }

  function extractSeatCandidateNames(raw) {
    const out = [];
    if (typeof raw !== 'string') return out;
    const trimmed = raw.trim();
    if (!trimmed) return out;
    out.push(trimmed.toLowerCase());
    const stripped = stripClanTag(trimmed);
    if (stripped && stripped.toLowerCase() !== trimmed.toLowerCase()) out.push(stripped.toLowerCase());
    const paren = /^(?:Green|Red|Blue|Black)\s*\((.+)\)$/i.exec(trimmed);
    if (paren && paren[1]) {
      const inner = paren[1].trim();
      if (inner && !/^bot\b|\(bot/i.test(inner)) {
        out.push(inner.toLowerCase());
        const innerStripped = stripClanTag(inner);
        if (innerStripped && innerStripped.toLowerCase() !== inner.toLowerCase()) {
          out.push(innerStripped.toLowerCase());
        }
      }
    }
    return out;
  }

  function matchesPlayerFilter(item, playerName) {
    const target = String(playerName || '').trim().toLowerCase();
    const targetStripped = stripClanTag(playerName).toLowerCase();
    if (!target) return true;
    if (!item || typeof item !== 'object') return false;

    const matchName = (val) => {
      const v = String(val || '').trim().toLowerCase();
      if (!v) return false;
      if (v === target || (targetStripped && v === targetStripped)) return true;
      const vs = stripClanTag(v).toLowerCase();
      return Boolean(vs && (vs === target || (targetStripped && vs === targetStripped)));
    };

    if (Array.isArray(item.seats)) {
      for (const seat of item.seats) {
        if (!seat || typeof seat !== 'object' || seat.bot) continue;
        if (typeof seat.name === 'string' && matchName(seat.name)) {
          return true;
        }
      }
    }

    if (Array.isArray(item.players)) {
      for (const entry of item.players) {
        if (typeof entry === 'string') {
          const candidates = extractSeatCandidateNames(entry);
          if (candidates.includes(target) || (targetStripped && candidates.includes(targetStripped))) return true;
        } else if (entry && typeof entry === 'object' && typeof entry.name === 'string') {
          if (matchName(entry.name)) return true;
        }
      }
    }

    if (typeof item.winner === 'string' && matchName(item.winner)) {
      return true;
    }

    return false;
  }

  function seatIsBot(seat) {
    if (!seat || typeof seat !== 'object') return false;
    if (seat.bot) return true;
    if (String(seat.kind || '').toLowerCase() === 'bot') return true;
    return false;
  }

  function matchHasRealPlayer(item) {
    if (!item || typeof item !== 'object') return false;
    if (Array.isArray(item.seats) && item.seats.length > 0) {
      return item.seats.some((s) => s && !seatIsBot(s));
    }
    if (Array.isArray(item.players) && item.players.length > 0) {
      return item.players.some((p) => {
        if (typeof p === 'string') return !/\(bot\b|\b(?:easy|medium|hard|bot)\)/i.test(p);
        return Boolean(p && typeof p === 'object' && !seatIsBot(p));
      });
    }
    return false;
  }

  function matchIsBotsOnly(item) {
    if (!item || typeof item !== 'object') return false;
    const hasSeats = (Array.isArray(item.seats) && item.seats.length > 0) ||
                     (Array.isArray(item.players) && item.players.length > 0);
    return hasSeats && !matchHasRealPlayer(item);
  }

  function matchesCustomFilters(item, filters) {
    if (!item || typeof item !== 'object') return false;
    const f = filters && typeof filters === 'object' ? filters : {};
    if (f.who === 'challenge' && !item.bot_challenge) return false;
    if (f.who === 'people' && !matchHasRealPlayer(item)) return false;
    if (f.who === 'computers' && !matchIsBotsOnly(item)) return false;
    if (f.mode && f.mode !== 'all') {
      const itemMode = item.mode === '187' || item.mode === 1 ? '187' : 'highest-score';
      if (itemMode !== f.mode) return false;
    }
    if (f.format && f.format !== 'all') {
      const fmt = String(item.format || '').toLowerCase();
      if (f.format === '1v1' && fmt !== '1v1') return false;
      if (f.format === 'team' && !['2v2', '1v2', '2v1', '2v1v1', '3v1'].includes(fmt)) return false;
      if (f.format === 'ffa' && !fmt.startsWith('ffa')) return false;
    }
    const q = String(f.q || '').trim().toLowerCase();
    if (q) {
      const mapText = String(item.map || '').toLowerCase();
      let hit = mapText.includes(q);
      if (!hit && Array.isArray(item.seats)) {
        hit = item.seats.some((s) => s && typeof s.name === 'string' && s.name.toLowerCase().includes(q));
      }
      if (!hit && Array.isArray(item.players)) {
        hit = item.players.some((p) => {
          const text = typeof p === 'string' ? p : (p && p.name ? String(p.name) : '');
          return text.toLowerCase().includes(q);
        });
      }
      if (!hit) return false;
    }
    return true;
  }

  function buildHistoryThumb(mapName, helpers) {
    const src = helpers && typeof helpers.toImageSrc === 'function' ? helpers.toImageSrc('', mapName) : '';
    const label = helpers && typeof helpers.formatMapLabel === 'function' ? helpers.formatMapLabel(mapName) : String(mapName || 'Map');
    if (src) {
      const img = el('img', 'history-thumb');
      img.src = src;
      img.alt = label;
      img.onerror = () => {
        const fb = el('div', 'history-thumb-fb', label.slice(0, 2).toUpperCase());
        if (img.parentNode) img.parentNode.replaceChild(fb, img);
      };
      return img;
    }
    return el('div', 'history-thumb-fb', label.slice(0, 2).toUpperCase());
  }

  function createMatchHistoryController(ctx) {
    let items = [];
    const pageSize = 50;
    let offset = 0;
    let totalCount = 0;
    let source = 'none';
    let serverUrl = '';
    let loading = false;
    let lastError = '';
    let activeMatchId = '';
    let playerFilter = '';
    let filters = { who: 'all', q: '', mode: 'all', format: 'all', sort: 'new' };
    let searchTimer = null;
    let filterListenersBound = false;
    let savedScrollTop = 0;
    let activeDetailHandle = null;
    let navListenersBound = false;
    let refreshSeq = 0;

    function getHistoryView() {
      return document.getElementById('viewHistory');
    }

    function getHistoryHeader() {
      const view = getHistoryView();
      return view ? view.querySelector(':scope > .section-head') || view.querySelector('.section-head') : null;
    }

    function ensureDetailContainer() {
      const existing = document.getElementById('historyDetail');
      if (existing) return existing;
      const view = getHistoryView();
      if (!view) return null;
      const host = el('div', 'history-detail-host hidden');
      host.id = 'historyDetail';
      view.appendChild(host);
      return host;
    }

    async function resolveServerUrl() {
      if (serverUrl) return serverUrl;
      const plat = ctx && ctx.platform;
      try {
        if (plat && typeof plat.getPlatformInfo === 'function') {
          const info = await plat.getPlatformInfo();
          if (info && typeof info.serverUrl === 'string' && info.serverUrl.trim()) {
            serverUrl = info.serverUrl.trim().replace(/\/+$/, '');
            return serverUrl;
          }
        }
      } catch (_err) {}
      try {
        if (plat && typeof plat.loadSettings === 'function') {
          const settings = await plat.loadSettings();
          if (settings && typeof settings.serverUrl === 'string' && settings.serverUrl.trim()) {
            serverUrl = settings.serverUrl.trim().replace(/\/+$/, '');
            return serverUrl;
          }
        }
      } catch (_err) {}
      if (plat && plat.DEFAULT_SETTINGS && plat.DEFAULT_SETTINGS.serverUrl) {
        return String(plat.DEFAULT_SETTINGS.serverUrl).replace(/\/+$/, '');
      }
      if (root && root.location && /^https?:$/i.test(root.location.protocol)) {
        return root.location.origin.replace(/\/+$/, '');
      }
      return 'https://play.playants.org';
    }

    function bindNavigationShortcuts() {
      if (navListenersBound || typeof document === 'undefined') return;
      navListenersBound = true;

      const tabHistory = document.getElementById('tabHistory');
      if (tabHistory) {
        tabHistory.addEventListener('click', () => {
          if (activeMatchId) closeMatch();
        });
      }

      document.addEventListener('keydown', (ev) => {
        if (ev.key !== 'Escape' || !activeMatchId) return;
        const view = getHistoryView();
        if (!view || view.classList.contains('hidden')) return;
        const openModal = document.querySelector('.modal-backdrop:not(.hidden)');
        if (openModal) return;
        closeMatch();
      });
    }

    function ensureFilterBar() {
      const existing = document.getElementById('historyPlayerFilterBar');
      if (existing) return existing;
      const view = getHistoryView();
      const list = document.getElementById('historyList');
      if (!view || !list) return null;
      const bar = el('div', 'history-filter-bar hidden');
      bar.id = 'historyPlayerFilterBar';
      if (typeof view.insertBefore === 'function') {
        view.insertBefore(bar, list);
      } else if (typeof view.appendChild === 'function') {
        view.appendChild(bar);
      }
      return bar;
    }

    function renderFilterBar() {
      if (!playerFilter) {
        const existing = document.getElementById('historyPlayerFilterBar');
        if (existing) {
          clearNode(existing);
          existing.classList.add('hidden');
        }
        return;
      }
      const bar = ensureFilterBar();
      if (!bar) return;
      clearNode(bar);
      const pill = el('div', 'history-filter-pill');
      pill.appendChild(el('span', 'history-filter-label', 'Filtered'));
      pill.appendChild(document.createTextNode('Matches for '));
      pill.appendChild(el('span', 'history-filter-name', playerFilter));
      const countText = lastError ? 'Search failed' : loading
        ? 'Searching...'
        : `${totalCount} ${totalCount === 1 ? 'match' : 'matches'}`;
      pill.appendChild(el('span', 'history-filter-count', countText));
      bar.appendChild(pill);

      const clearBtn = el('button', 'history-filter-clear', '\u00d7 Clear');
      clearBtn.type = 'button';
      clearBtn.title = 'Clear filter to show all matches';
      clearBtn.setAttribute('aria-label', 'Clear filter to show all matches');
      clearBtn.addEventListener('click', () => clearPlayerFilter());
      bar.appendChild(clearBtn);
      bar.classList.toggle('hidden', Boolean(activeMatchId));
    }

    function syncVisibility() {
      if (typeof document === 'undefined' || !document) return;
      const list = document.getElementById('historyList');
      const head = getHistoryHeader();
      const detail = document.getElementById('historyDetail');
      const filterBar = document.getElementById('historyPlayerFilterBar');
      const controlsBar = document.getElementById('historyFilterControls');
      const showingDetail = Boolean(activeMatchId);
      if (list) list.classList.toggle('hidden', showingDetail);
      if (head) head.classList.toggle('hidden', showingDetail);
      if (controlsBar) controlsBar.classList.toggle('hidden', showingDetail);
      if (filterBar) filterBar.classList.toggle('hidden', showingDetail || !playerFilter);
      const pager = document.getElementById('historyPager');
      if (pager) pager.classList.toggle('hidden', showingDetail || !!lastError || !totalCount);
      if (detail) detail.classList.toggle('hidden', !showingDetail);
    }

    function hasActiveCustomFilters() {
      return Boolean(
        filters.who !== 'all' ||
        filters.q ||
        filters.mode !== 'all' ||
        filters.format !== 'all' ||
        filters.sort !== 'new'
      );
    }

    function syncFilterControlsUi() {
      if (typeof document === 'undefined' || !document) return;
      const whoTabs = document.getElementById('historyWhoTabs');
      if (whoTabs) {
        whoTabs.querySelectorAll('button[data-who]').forEach((btn) => {
          const on = btn.getAttribute('data-who') === filters.who;
          btn.classList.toggle('active', on);
          btn.setAttribute('aria-pressed', on ? 'true' : 'false');
        });
      }
      const searchIn = document.getElementById('historySearchInput');
      if (searchIn && searchIn.value !== filters.q) searchIn.value = filters.q;
      const modeSel = document.getElementById('historyModeSelect');
      if (modeSel && modeSel.value !== filters.mode) modeSel.value = filters.mode;
      const fmtSel = document.getElementById('historyFormatSelect');
      if (fmtSel && fmtSel.value !== filters.format) fmtSel.value = filters.format;
      const sortSel = document.getElementById('historySortSelect');
      if (sortSel && sortSel.value !== filters.sort) sortSel.value = filters.sort;
      const clearBtn = document.getElementById('btnClearHistoryFilters');
      if (clearBtn) clearBtn.classList.toggle('hidden', !hasActiveCustomFilters() && !playerFilter);
    }

    function resetAllFilters() {
      if (searchTimer) { clearTimeout(searchTimer); searchTimer = null; }
      playerFilter = '';
      filters = { who: 'all', q: '', mode: 'all', format: 'all', sort: 'new' };
      syncFilterControlsUi();
      refresh();
    }

    function bindFilterControls() {
      if (filterListenersBound || typeof document === 'undefined') return;
      const bar = document.getElementById('historyFilterControls');
      if (!bar) return;
      filterListenersBound = true;
      const previous = document.getElementById('historyPrevious');
      const next = document.getElementById('historyNext');
      if (previous) previous.addEventListener('click', () => refresh(Math.max(0, offset - pageSize)));
      if (next) next.addEventListener('click', () => refresh(offset + pageSize));

      const whoTabs = document.getElementById('historyWhoTabs');
      if (whoTabs) {
        whoTabs.addEventListener('click', (ev) => {
          const btn = ev.target && ev.target.closest ? ev.target.closest('button[data-who]') : null;
          if (!btn) return;
          const nextWho = btn.getAttribute('data-who') || 'all';
          if (filters.who === nextWho) return;
          filters.who = nextWho;
          syncFilterControlsUi();
          refresh();
        });
      }

      const searchIn = document.getElementById('historySearchInput');
      if (searchIn) {
        const triggerSearch = (immediate) => {
          if (searchTimer) { clearTimeout(searchTimer); searchTimer = null; }
          const run = () => {
            const q = String(searchIn.value || '').replace(/[^\x20-\x7e]/g, '').replace(/\s+/g, ' ').trim().slice(0, 40);
            if (q === filters.q) return;
            playerFilter = '';
            filters.q = q;
            syncFilterControlsUi();
            refresh();
          };
          if (immediate) run();
          else searchTimer = setTimeout(run, 350);
        };
        searchIn.addEventListener('input', () => triggerSearch(false));
        searchIn.addEventListener('keydown', (ev) => {
          if (ev.key === 'Enter') { ev.preventDefault(); triggerSearch(true); }
        });
      }

      const modeSel = document.getElementById('historyModeSelect');
      if (modeSel) {
        modeSel.addEventListener('change', () => {
          filters.mode = modeSel.value || 'all';
          syncFilterControlsUi();
          refresh();
        });
      }

      const fmtSel = document.getElementById('historyFormatSelect');
      if (fmtSel) {
        fmtSel.addEventListener('change', () => {
          filters.format = fmtSel.value || 'all';
          syncFilterControlsUi();
          refresh();
        });
      }

      const sortSel = document.getElementById('historySortSelect');
      if (sortSel) {
        sortSel.addEventListener('change', () => {
          filters.sort = sortSel.value || 'new';
          syncFilterControlsUi();
          refresh();
        });
      }

      const clearBtn = document.getElementById('btnClearHistoryFilters');
      if (clearBtn) {
        clearBtn.addEventListener('click', () => resetAllFilters());
      }
      syncFilterControlsUi();
    }

    function setPlayerFilter(name) {
      const clean = String(name || '').trim();
      offset = 0;
      playerFilter = clean;
      if (activeMatchId) closeMatch();
      syncFilterControlsUi();
      render();
    }

    function setWhoFilter(who) {
      const nextWho = ['all', 'people', 'computers', 'challenge'].includes(who) ? who : 'all';
      if (searchTimer !== null) { clearTimeout(searchTimer); searchTimer = null; }
      playerFilter = '';
      offset = 0;
      filters = { who: nextWho, q: '', mode: 'all', format: 'all', sort: 'new' };
      if (activeMatchId) closeMatch();
      syncFilterControlsUi();
      render();
    }

    function clearPlayerFilter() {
      if (!playerFilter) return;
      const prev = playerFilter;
      playerFilter = '';
      if (filters.who === 'mine') filters.who = 'all';
      if (filters.q && filters.q.toLowerCase() === prev.toLowerCase()) filters.q = '';
      syncFilterControlsUi();
      render();
      if (ctx && ctx.platform && typeof ctx.platform.fetchMatchHistory === 'function') {
        return refresh();
      }
    }

    function closeMatch() {
      if (!activeMatchId && !activeDetailHandle) return;
      activeMatchId = '';
      if (activeDetailHandle && typeof activeDetailHandle.destroy === 'function') {
        activeDetailHandle.destroy();
      }
      activeDetailHandle = null;
      const detail = document.getElementById('historyDetail');
      if (detail) clearNode(detail);
      syncVisibility();

      const view = getHistoryView();
      const restore = savedScrollTop;
      if (view) {
        if (typeof requestAnimationFrame === 'function') {
          requestAnimationFrame(() => {
            view.scrollTop = restore;
          });
        } else {
          view.scrollTop = restore;
        }
      }
    }

    async function openMatch(id, summaryItem) {
      const targetId = typeof id === 'string' ? id.trim() : extractMatchId(summaryItem);
      const item =
        summaryItem ||
        items.find((entry) => extractMatchId(entry) === targetId) ||
        null;

      if (!targetId && !item) return;

      const detailApi = root && root.AntsMatchDetail;
      if (!detailApi || typeof detailApi.renderMatchDetail !== 'function') {
        if (ctx && typeof ctx.showToast === 'function') {
          ctx.showToast('Match stats module is unavailable.', true);
        }
        return;
      }

      bindNavigationShortcuts();

      const view = getHistoryView();
      if (!activeMatchId && view) {
        savedScrollTop = view.scrollTop || 0;
      }

      if (activeDetailHandle && typeof activeDetailHandle.destroy === 'function') {
        activeDetailHandle.destroy();
        activeDetailHandle = null;
      }

      const detailContainer = ensureDetailContainer();
      if (!detailContainer) return;

      activeMatchId = targetId || (item && item.map) || 'match';
      syncVisibility();
      if (view) view.scrollTop = 0;

      const resolvedUrl = await resolveServerUrl();
      if (activeMatchId !== (targetId || (item && item.map) || 'match')) return;

      activeDetailHandle = detailApi.renderMatchDetail({
        container: detailContainer,
        matchId: targetId,
        summaryItem: item,
        serverUrl: resolvedUrl,
        platform: ctx.platform,
        helpers: {
          toImageSrc: ctx.toImageSrc,
          formatMapLabel: ctx.formatMapLabel,
          showToast: ctx.showToast,
        },
        onBack: () => closeMatch(),
        onWatchReplay: ctx.onWatchReplay,
      });
    }

    async function refresh(start = 0) {
      bindNavigationShortcuts();
      bindFilterControls();
      const seq = ++refreshSeq;
      offset = start;
      loading = true;
      lastError = '';
      render();
      try {
        const queryOpts = {
          limit: pageSize,
          offset,
          who: filters.who,
          mode: filters.mode,
          format: filters.format,
          sort: filters.sort,
          q: playerFilter || filters.q,
        };
        const res = await ctx.platform.fetchMatchHistory(queryOpts);
        if (seq !== refreshSeq) return;
        if (res && typeof res.serverUrl === 'string' && res.serverUrl.trim()) {
          serverUrl = res.serverUrl.trim().replace(/\/+$/, '');
        }
        if (res && res.ok) {
          items = Array.isArray(res.items) ? res.items : [];
          totalCount = res.count ?? res.total ?? items.length;
          if (offset && offset >= totalCount) return refresh(0);
          const view = getHistoryView();
          if (view) view.scrollTop = 0;
          source = res.source || 'history';
        } else {
          items = [];
          totalCount = 0;
          source = 'none';
          lastError = (res && res.error) || 'Match history is unavailable.';
        }
      } catch (_err) {
        if (seq !== refreshSeq) return;
        items = [];
        totalCount = 0;
        source = 'none';
        lastError = 'Could not load match history.';
      } finally {
        if (seq === refreshSeq) {
          loading = false;
          render();
        }
      }
    }

    function renderHistoryItem(item) {
      const matchId = extractMatchId(item);
      const mapLabel = ctx.formatMapLabel(item.map);
      const row = el('div', 'history-row clickable');
      row.setAttribute('role', 'button');
      row.setAttribute('tabindex', '0');
      row.setAttribute('aria-label', `View match stats for ${mapLabel}`);
      if (matchId) row.dataset.matchId = matchId;

      const triggerOpen = () => openMatch(matchId, item);
      row.addEventListener('click', triggerOpen);
      row.addEventListener('keydown', (ev) => {
        if (ev.target && ev.target.closest && ev.target.closest('button, a')) return;
        if (ev.key === 'Enter' || ev.key === ' ') {
          ev.preventDefault();
          triggerOpen();
        }
      });

      row.appendChild(buildHistoryThumb(item.map, ctx));

      const main = el('div', 'history-main');
      const top = el('div', 'history-top');
      top.appendChild(el('span', 'history-map', mapLabel));

      const is187 = item.mode === '187';
      top.appendChild(el('span', 'badge mode', is187 ? 'Mode 187' : 'Highest Score'));

      if (item.format) {
        top.appendChild(el('span', 'badge locked', item.bot_challenge ? item.format : String(item.format).toUpperCase()));
      }
      if (item.draw) {
        top.appendChild(el('span', 'badge locked', 'Draw'));
      } else if (item.result === 'cut') {
        top.appendChild(el('span', 'badge locked', 'Cut Short'));
      }

      const secs =
        typeof item.seconds === 'number'
          ? item.seconds
          : typeof item.turns === 'number'
          ? item.turns / 20
          : 0;
      const ts = formatTimestamp(item.ended);
      const metaParts = [formatDuration(secs)];
      if (ts) metaParts.push(ts);
      top.appendChild(el('span', 'history-meta', metaParts.join(' \u00b7 ')));
      main.appendChild(top);

      const playersRow = el('div', 'history-players');
      const attachChipMenu = (chipEl, rawName) => {
        const clean = String(rawName || '').trim();
        if (!clean || /\(bot/i.test(clean) || /^bot\b/i.test(clean)) return;
        if (!ctx || typeof ctx.onPlayerContextMenu !== 'function') return;
        chipEl.classList.add('is-player-chip');
        chipEl.title = `Right-click for ${clean} options`;
        chipEl.addEventListener('contextmenu', (ev) => {
          ev.preventDefault();
          ev.stopPropagation();
          ctx.onPlayerContextMenu({ name: clean }, ev);
        });
      };
      if (Array.isArray(item.seats) && item.seats.length > 0) {
        for (const seat of item.seats) {
          const isWinner = Boolean(seat.winner);
          const chip = el('span', isWinner ? 'history-seat-chip winner' : 'history-seat-chip');
          const label = isWinner ? `\u2605 ${seatDisplayName(seat)}` : seatDisplayName(seat);
          chip.appendChild(el('span', '', label));
          if (!is187 && typeof seat.score === 'number') {
            chip.appendChild(el('span', 'mono', seat.score.toLocaleString()));
          } else if (is187 && typeof seat.killed === 'number') {
            chip.appendChild(el('span', 'mono', `${seat.killed} KOs`));
          }
          if (seat && seat.kind !== 'bot' && typeof seat.name === 'string' && seat.name.trim()) {
            attachChipMenu(chip, seat.name);
          }
          playersRow.appendChild(chip);
        }
      } else if (Array.isArray(item.players) && item.players.length > 0) {
        for (const p of item.players) {
          const text = String(p);
          const chip = el('span', 'history-seat-chip', text);
          const m = /^(?:Green|Red|Blue|Black)\s*\(([^)]+)\)\s*$/i.exec(text);
          const candidate = m ? m[1].trim() : text.trim();
          attachChipMenu(chip, candidate);
          playersRow.appendChild(chip);
        }
      }
      main.appendChild(playersRow);
      row.appendChild(main);

      const actions = el('div', 'history-actions');
      const replayFile = item.file || (item.id && item.recording !== 'removed' ? `${item.id}.antsrep` : '');
      const playable = Boolean(replayFile) && item.recording !== 'removed' && item.recording !== 'old';

      if (playable) {
        const watchBtn = el('button', 'btn-sm btn-emerald', 'Watch Replay');
        watchBtn.type = 'button';
        watchBtn.addEventListener('click', (ev) => {
          ev.stopPropagation();
          ctx.onWatchReplay(replayFile);
        });
        actions.appendChild(watchBtn);
      } else if (item.recording === 'old') {
        actions.appendChild(el('span', 'badge locked', 'Older Version'));
      } else {
        actions.appendChild(el('span', 'badge locked', 'No Replay'));
      }

      const resolvedBaseUrl =
        serverUrl ||
        (ctx && typeof ctx.getServerUrl === 'function' ? normalizeBaseUrl(ctx.getServerUrl()) : '') ||
        (ctx && ctx.platform && ctx.platform.DEFAULT_SETTINGS && ctx.platform.DEFAULT_SETTINGS.serverUrl
          ? normalizeBaseUrl(ctx.platform.DEFAULT_SETTINGS.serverUrl)
          : '') ||
        (root && root.location && /^https?:$/i.test(root.location.protocol)
          ? normalizeBaseUrl(root.location.origin)
          : '');
      const shareUrl = buildCanonicalMatchUrl(resolvedBaseUrl, matchId);
      if (shareUrl) {
        const copyBtn = el('button', 'btn-sm btn-ghost history-copy-btn', 'Copy Link');
        copyBtn.type = 'button';
        copyBtn.title = 'Copy shareable match link';
        copyBtn.setAttribute('aria-label', 'Copy match link');
        let copyResetTimer = null;
        copyBtn.addEventListener('click', (ev) => {
          ev.stopPropagation();
          copyTextSafe(row.ownerDocument || document, shareUrl, (ok) => {
            copyBtn.textContent = ok ? 'Copied!' : 'Copy Failed';
            if (copyBtn.classList) copyBtn.classList.toggle('is-copied', Boolean(ok));
            if (ctx && typeof ctx.showToast === 'function') {
              ctx.showToast(ok ? 'Match link copied to clipboard.' : 'Could not copy match link.', !ok);
            }
            if (copyResetTimer) clearTimeout(copyResetTimer);
            copyResetTimer = setTimeout(() => {
              copyBtn.textContent = 'Copy Link';
              if (copyBtn.classList) copyBtn.classList.remove('is-copied');
              copyResetTimer = null;
            }, 1800);
          });
        });
        actions.appendChild(copyBtn);
      }

      const statsBtn = el('button', 'history-stats-hint');
      statsBtn.type = 'button';
      statsBtn.appendChild(el('span', '', 'Stats'));
      statsBtn.appendChild(el('span', 'history-stats-chev', '\u203a'));
      statsBtn.addEventListener('click', (ev) => {
        ev.stopPropagation();
        triggerOpen();
      });
      actions.appendChild(statsBtn);

      row.appendChild(actions);
      return row;
    }

    function render() {
      if (typeof document === 'undefined' || !document) return;
      bindFilterControls();
      syncFilterControlsUi();
      const list = document.getElementById('historyList');
      if (!list) return;
      clearNode(list);

      let visibleItems = items;
      if (playerFilter) {
        visibleItems = visibleItems.filter((item) => matchesPlayerFilter(item, playerFilter));
      }
      if (hasActiveCustomFilters()) {
        visibleItems = visibleItems.filter((item) => matchesCustomFilters(item, filters));
      }

      const countChip = document.getElementById('historyCountChip');
      if (countChip) {
        countChip.textContent = loading ? 'Loading...' :
          `Showing ${offset + 1}–${offset + items.length} of ${totalCount.toLocaleString()}`;
      }
      const previous = document.getElementById('historyPrevious');
      const next = document.getElementById('historyNext');
      if (previous) previous.disabled = loading || offset === 0;
      if (next) next.disabled = loading || offset + pageSize >= totalCount;
      renderFilterBar();

      if (loading && items.length === 0) {
        list.appendChild(el('div', 'empty-state-box', 'Loading match history...'));
        syncVisibility();
        return;
      }

      if (lastError || (!items.length && !hasActiveCustomFilters() && !playerFilter)) {
        const msg = lastError || 'No completed matches recorded on the server yet.';
        list.appendChild(el('div', 'empty-state-box', msg));
        syncVisibility();
        return;
      }

      if ((playerFilter || hasActiveCustomFilters()) && !visibleItems.length) {
        const box = el('div', 'empty-state-box');
        const label = playerFilter
          ? `No recent matches found for ${playerFilter}.`
          : 'No matches match the selected filters.';
        box.appendChild(el('span', '', label));
        const clearBtn = el('button', 'btn-sm btn-gold-outline', playerFilter ? 'Show All Matches' : 'Clear Filters');
        clearBtn.type = 'button';
        clearBtn.addEventListener('click', () => (playerFilter ? clearPlayerFilter() : resetAllFilters()));
        box.appendChild(clearBtn);
        list.appendChild(box);
        syncVisibility();
        return;
      }

      for (const item of visibleItems) {
        list.appendChild(renderHistoryItem(item));
      }
      syncVisibility();
    }

    return {
      refresh: () => refresh(offset),
      render,
      openMatch,
      closeMatch,
      setPlayerFilter,
      setWhoFilter,
      clearPlayerFilter,
      resetAllFilters,
      getFilters: () => ({ ...filters }),
      getPlayerFilter: () => playerFilter,
      getActiveMatchId: () => activeMatchId,
      getSource: () => source,
    };
  }

  return {
    createMatchHistoryController,
    extractMatchId,
    buildCanonicalMatchUrl,
    matchesPlayerFilter,
    matchInvolvesPlayer: matchesPlayerFilter,
    matchHasRealPlayer,
    matchIsBotsOnly,
    matchesCustomFilters,
    stripClanTag,
  };
});
