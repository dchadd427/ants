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
    let source = 'none';
    let serverUrl = '';
    let loading = false;
    let lastError = '';
    let activeMatchId = '';
    let savedScrollTop = 0;
    let activeDetailHandle = null;
    let navListenersBound = false;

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
      return 'https://beta.playants.org';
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

    function syncVisibility() {
      const list = document.getElementById('historyList');
      const head = getHistoryHeader();
      const detail = document.getElementById('historyDetail');
      const showingDetail = Boolean(activeMatchId);
      if (list) list.classList.toggle('hidden', showingDetail);
      if (head) head.classList.toggle('hidden', showingDetail);
      if (detail) detail.classList.toggle('hidden', !showingDetail);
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
        onWatchReplay: (fileName, mapName, btn) => watchReplay(fileName, mapName, btn),
      });
    }

    async function refresh() {
      bindNavigationShortcuts();
      loading = true;
      lastError = '';
      render();
      try {
        const res = await ctx.platform.fetchMatchHistory({ limit: 50 });
        if (res && typeof res.serverUrl === 'string' && res.serverUrl.trim()) {
          serverUrl = res.serverUrl.trim().replace(/\/+$/, '');
        }
        if (res && res.ok) {
          items = Array.isArray(res.items) ? res.items : [];
          source = res.source || 'history';
        } else {
          items = [];
          source = 'none';
          lastError = (res && res.error) || 'Match history is unavailable.';
        }
      } catch (_err) {
        items = [];
        source = 'none';
        lastError = 'Could not load match history.';
      } finally {
        loading = false;
        render();
      }
    }

    async function watchReplay(fileName, mapName, btn) {
      if (!fileName) return;
      if (btn) btn.disabled = true;
      try {
        const res = await ctx.platform.launchGame({
          ...ctx.buildDisplayLaunchOpts(),
          replayFile: fileName,
        });
        if (!res || !res.ok) {
          ctx.showToast((res && res.error) || 'Failed to launch replay.', true);
        } else {
          ctx.showToast(`Watching ${ctx.formatMapLabel(mapName)} replay...`);
        }
      } finally {
        if (btn) btn.disabled = false;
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
        top.appendChild(el('span', 'badge locked', String(item.format).toUpperCase()));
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
          playersRow.appendChild(chip);
        }
      } else if (Array.isArray(item.players) && item.players.length > 0) {
        for (const p of item.players) {
          playersRow.appendChild(el('span', 'history-seat-chip', String(p)));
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
          watchReplay(replayFile, item.map, watchBtn);
        });
        actions.appendChild(watchBtn);
      } else if (item.recording === 'old') {
        actions.appendChild(el('span', 'badge locked', 'Older Version'));
      } else {
        actions.appendChild(el('span', 'badge locked', 'No Replay'));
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
      const list = document.getElementById('historyList');
      if (!list) return;
      clearNode(list);

      if (loading && items.length === 0) {
        list.appendChild(el('div', 'empty-state-box', 'Loading match history...'));
        syncVisibility();
        return;
      }

      if (!items.length) {
        const msg = lastError || 'No completed matches recorded on the server yet.';
        list.appendChild(el('div', 'empty-state-box', msg));
        syncVisibility();
        return;
      }

      for (const item of items) {
        list.appendChild(renderHistoryItem(item));
      }
      syncVisibility();
    }

    return {
      refresh,
      render,
      openMatch,
      closeMatch,
      getActiveMatchId: () => activeMatchId,
      getSource: () => source,
    };
  }

  return { createMatchHistoryController, extractMatchId };
});
