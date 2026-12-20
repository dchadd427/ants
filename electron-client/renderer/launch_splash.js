(function () {
  'use strict';

  function applyPayload(payload) {
    if (!payload || typeof payload !== 'object') return;
    const root = document.getElementById('launchSplashRoot');
    const logoEl = document.getElementById('launchSplashLogo');
    const wordmarkEl = document.getElementById('launchSplashWordmark');
    const modeEl = document.getElementById('launchSplashMode');
    const mapEl = document.getElementById('launchSplashMap');
    const barEl = document.getElementById('launchSplashBar');
    const statusEl = document.getElementById('launchSplashStatus');

    if (
      logoEl &&
      typeof payload.logoSrc === 'string' &&
      payload.logoSrc.startsWith('data:image/png;base64,') &&
      logoEl.getAttribute('src') !== payload.logoSrc
    ) {
      logoEl.setAttribute('src', payload.logoSrc);
      logoEl.hidden = false;
      if (wordmarkEl) wordmarkEl.hidden = true;
    }

    if (modeEl && typeof payload.modeLabel === 'string' && payload.modeLabel.trim()) {
      modeEl.textContent = payload.modeLabel.trim();
    }
    if (mapEl && typeof payload.mapName === 'string' && payload.mapName.trim()) {
      mapEl.textContent = payload.mapName.trim();
    }
    if (statusEl && typeof payload.status === 'string' && payload.status.trim()) {
      statusEl.textContent = payload.status.trim();
    }
    if (barEl && typeof payload.progress === 'number' && Number.isFinite(payload.progress)) {
      const clamped = Math.max(0, Math.min(100, Math.round(payload.progress)));
      barEl.style.width = `${clamped}%`;
    }
    if (root) {
      if (payload.fadingOut) {
        root.classList.add('fade-out');
      } else {
        root.classList.remove('fade-out');
      }
    }
  }

  function applyQueryParams() {
    try {
      const search = window.location && typeof window.location.search === 'string' ? window.location.search : '';
      if (!search) return;
      const params = new URLSearchParams(search);
      const progressNum = Number(params.get('progress'));
      applyPayload({
        modeLabel: params.get('mode') || '',
        mapName: params.get('map') || '',
        status: params.get('status') || '',
        progress: Number.isFinite(progressNum) ? progressNum : undefined,
        fadingOut: false,
      });
    } catch (_err) {}
  }

  function init() {
    const logoEl = document.getElementById('launchSplashLogo');
    const wordmarkEl = document.getElementById('launchSplashWordmark');
    if (logoEl && typeof logoEl.addEventListener === 'function') {
      logoEl.addEventListener('error', function () {
        logoEl.hidden = true;
        if (wordmarkEl) wordmarkEl.hidden = false;
      });
    }
    applyQueryParams();
    if (window.antsLaunchSplash && typeof window.antsLaunchSplash.onUpdate === 'function') {
      window.antsLaunchSplash.onUpdate(applyPayload);
    }
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();
