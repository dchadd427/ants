'use strict';

window.createDesktopHandoff = function createDesktopHandoff({
    state, platform, $, DESKTOP_BEACON_URL, parseRoomSlotSafe, leaveLobby, showToast,
}) {
  // ==================== WEB DESKTOP APP DETECTION ====================
  function detectWebDownloadLabel() {
    const ua = (navigator.userAgent || '').toLowerCase();
    if (ua.includes('mac os') || ua.includes('macintosh')) return 'Download for macOS';
    if (ua.includes('win')) return 'Download for Windows';
    if (ua.includes('linux') && !ua.includes('android')) return 'Download for Linux';
    return 'Download App';
  }

  const LEGAL_PATHS = Object.freeze({
    '/legal': '/legal',
    '/legal#privacy': '/legal#privacy',
    '/legal#terms': '/legal#terms',
  });

  function getLegalOrigin() {
    const raw = String(
      (state.platformInfo && state.platformInfo.serverUrl) ||
      (state.settings && state.settings.serverUrl) ||
      'https://play.playants.org'
    ).trim();
    try {
      const parsed = new URL(raw);
      if (parsed.protocol === 'https:' || parsed.protocol === 'http:') {
        return parsed.origin;
      }
    } catch (_) {
      // Fall through to default origin.
    }
    return 'https://play.playants.org';
  }

  function syncLegalLinks() {
    if (!platform.isElectron) return;
    const origin = getLegalOrigin();
    document.querySelectorAll('a.legal-link[data-legal-path]').forEach((a) => {
      const key = a.getAttribute('data-legal-path') || '/legal';
      const safePath = Object.prototype.hasOwnProperty.call(LEGAL_PATHS, key) ? LEGAL_PATHS[key] : '/legal';
      a.href = `${origin}${safePath}`;
    });
  }

  function computeDesktopHandoffPlan(lobbyState, gameRunning, parseSlotFn) {
    const lobby = lobbyState && typeof lobbyState === 'object' ? lobbyState : {};
    const rawCode = !gameRunning && typeof lobby.roomCode === 'string' ? lobby.roomCode.trim() : '';
    const slotNumber = rawCode
      ? (Number.isInteger(lobby.slotNumber) && lobby.slotNumber >= 1
        ? lobby.slotNumber
        : (typeof parseSlotFn === 'function' ? (parseSlotFn(rawCode) || null) : null))
      : null;
    const slotLabel = rawCode
      ? (slotNumber >= 1 ? `Lobby #${slotNumber}` : `Room ${rawCode}`)
      : '';
    const deepLink = rawCode ? `ants3d://join/${encodeURIComponent(rawCode)}` : 'ants3d://open';
    return {
      roomCode: rawCode,
      slotNumber,
      slotLabel,
      deepLink,
    };
  }

  function renderDesktopHandoffBar() {
    const bar = $('desktopHandoffBar');
    if (!bar) return;
    const handoff = !platform.isElectron ? state.desktopHandoff : null;
    const shouldShow = Boolean(handoff && handoff.roomCode && !state.lobby.roomCode && !state.gameRunning);
    bar.classList.toggle('hidden', !shouldShow);
    if (!shouldShow) return;
    const pill = $('desktopHandoffRoomPill');
    if (pill) pill.textContent = handoff.slotLabel || `Room ${handoff.roomCode}`;
    const note = $('desktopHandoffNote');
    if (note) {
      note.textContent = 'Left this browser seat so you only occupy one seat.';
    }
  }

  function clearDesktopHandoffBar() {
    state.desktopHandoff = null;
    renderDesktopHandoffBar();
  }

  function renderWebDesktopAppCta() {
    const wrap = $('webDesktopAppCta');
    const openBtn = $('btnOpenDesktopApp');
    const dlBtn = $('btnDownloadDesktopApp');
    const installedBtn = $('btnLaunchInstalledApp');
    if (platform.isElectron) {
      syncLegalLinks();
      if (wrap) {
        wrap.classList.add('hidden');
        wrap.setAttribute('aria-hidden', 'true');
      }
      if (openBtn) openBtn.classList.add('hidden');
      if (dlBtn) dlBtn.classList.add('hidden');
      if (installedBtn) installedBtn.classList.add('hidden');
      clearDesktopHandoffBar();
      return;
    }
    if (!wrap) return;
    wrap.classList.remove('hidden');
    wrap.removeAttribute('aria-hidden');
    if (dlBtn) dlBtn.textContent = detectWebDownloadLabel();
    if (openBtn) openBtn.classList.toggle('hidden', !state.desktopAppDetected);
    if (dlBtn) dlBtn.classList.toggle('hidden', state.desktopAppDetected);
    if (installedBtn) installedBtn.classList.toggle('hidden', state.desktopAppDetected);
  }

  async function probeLocalDesktopApp(force) {
    if (platform.isElectron) return;
    const host = window.location && window.location.hostname ? window.location.hostname.toLowerCase() : '';
    const isLoopback = host === '127.0.0.1' || host === 'localhost';
    const isCoarsePointer = typeof window.matchMedia === 'function' && window.matchMedia('(pointer: coarse) and (max-width: 960px)').matches;
    if (!isLoopback || isCoarsePointer) {
      state.desktopAppDetected = false;
      renderWebDesktopAppCta();
      return;
    }
    const now = Date.now();
    if (!force && now - state.lastBeaconProbeAt < 5000) return;
    state.lastBeaconProbeAt = now;

    const controller = typeof AbortController === 'function' ? new AbortController() : null;
    const timer = controller ? setTimeout(() => controller.abort(), 800) : null;
    try {
      const res = await fetch(`${DESKTOP_BEACON_URL}/ping`, {
        method: 'GET',
        mode: 'cors',
        cache: 'no-store',
        signal: controller ? controller.signal : undefined,
      });
      if (res && res.ok) {
        const data = await res.json().catch(() => null);
        state.desktopAppDetected = Boolean(data && data.ok);
      } else {
        state.desktopAppDetected = false;
      }
    } catch (_err) {
      state.desktopAppDetected = false;
    } finally {
      if (timer) clearTimeout(timer);
    }
    renderWebDesktopAppCta();
  }

  async function openInstalledDesktopApp(opts) {
    if (platform.isElectron) return;
    const tryBeacon = !opts || opts.tryBeacon !== false;
    const plan = computeDesktopHandoffPlan(state.lobby, state.gameRunning, parseRoomSlotSafe);

    // Release the browser tab's lobby seat BEFORE launching/focusing Electron so
    // the player never sits in duplicate seats or triggers split-brain lobby state.
    if (plan.roomCode) {
      leaveLobby();
      state.desktopHandoff = {
        roomCode: plan.roomCode,
        slotNumber: plan.slotNumber,
        slotLabel: plan.slotLabel,
        at: Date.now(),
      };
      renderDesktopHandoffBar();
    }

    if (tryBeacon) {
      const openEndpoint = `${DESKTOP_BEACON_URL}/open`;
      const controller = typeof AbortController === 'function' ? new AbortController() : null;
      const timer = controller ? setTimeout(() => controller.abort(), 1000) : null;
      try {
        const res = await fetch(openEndpoint, {
          method: 'POST',
          mode: 'cors',
          cache: 'no-store',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(plan.roomCode ? { room: plan.roomCode } : {}),
          signal: controller ? controller.signal : undefined,
        });
        if (res && res.ok) {
          showToast(plan.roomCode
            ? 'Opened lobby in Desktop App — browser seat released.'
            : 'Switched to Ants & Uncles Desktop App.');
          return;
        }
      } catch (_err) {
        // Fall back to custom URL scheme below.
      } finally {
        if (timer) clearTimeout(timer);
      }
    }

    if (plan.roomCode) {
      showToast('Opened lobby in Desktop App — browser seat released.');
    }
    window.location.href = plan.deepLink;
  }

  return {
    getLegalOrigin, syncLegalLinks, clearDesktopHandoffBar, renderWebDesktopAppCta,
    probeLocalDesktopApp, openInstalledDesktopApp,
  };
};
