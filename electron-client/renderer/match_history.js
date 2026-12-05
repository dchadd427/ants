(function (root) {
  'use strict';

  function el(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function clearNode(node) {
    while (node.firstChild) node.removeChild(node.firstChild);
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

  function buildHistoryThumb(mapName, helpers) {
    const src = helpers.toImageSrc('', mapName);
    const label = helpers.formatMapLabel(mapName);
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
    let loading = false;
    let lastError = '';

    async function refresh() {
      loading = true;
      lastError = '';
      render();
      try {
        const res = await ctx.platform.fetchMatchHistory({ limit: 50 });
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
      const row = el('div', 'history-row');
      row.appendChild(buildHistoryThumb(item.map, ctx));

      const main = el('div', 'history-main');
      const top = el('div', 'history-top');
      top.appendChild(el('span', 'history-map', ctx.formatMapLabel(item.map)));

      const is187 = item.mode === '187';
      top.appendChild(el('span', 'badge mode', is187 ? 'Mode 187' : 'Highest Score'));

      if (item.format) {
        top.appendChild(el('span', 'badge locked', String(item.format).toUpperCase()));
      }
      if (item.draw) {
        top.appendChild(el('span', 'badge locked', 'Draw'));
      }

      const secs = typeof item.seconds === 'number' ? item.seconds : (typeof item.turns === 'number' ? item.turns / 20 : 0);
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
        watchBtn.addEventListener('click', () => watchReplay(replayFile, item.map, watchBtn));
        actions.appendChild(watchBtn);
      } else if (item.recording === 'old') {
        actions.appendChild(el('span', 'badge locked', 'Older Version'));
      } else {
        actions.appendChild(el('span', 'badge locked', 'No Replay'));
      }

      row.appendChild(actions);
      return row;
    }

    function render() {
      const list = document.getElementById('historyList');
      if (!list) return;
      clearNode(list);

      if (loading && items.length === 0) {
        list.appendChild(el('div', 'empty-state-box', 'Loading match history...'));
        return;
      }

      if (!items.length) {
        const msg = lastError || 'No completed matches recorded on the server yet.';
        list.appendChild(el('div', 'empty-state-box', msg));
        return;
      }

      for (const item of items) {
        list.appendChild(renderHistoryItem(item));
      }
    }

    return {
      refresh,
      render,
      getSource: () => source,
    };
  }

  root.AntsMatchHistory = { createMatchHistoryController };
})(window);
