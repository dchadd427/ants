(function (root, factory) {
  'use strict';
  const api = factory();
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else if (root) {
    root.AntsGamepadUI = api;
  }
})(typeof self !== 'undefined' ? self : typeof globalThis !== 'undefined' ? globalThis : this, function () {
  'use strict';

  const PROMPTS = Object.freeze({
    xbox: Object.freeze({
      family: 'Xbox',
      confirm: 'A',
      cancel: 'B',
      special: 'Y',
      stop: 'X',
      selectDrag: 'RT',
      order: 'LT',
      tabPrev: 'LB',
      tabNext: 'RB',
      ping: 'RS',
      pause: 'Menu',
    }),
    playstation: Object.freeze({
      family: 'PlayStation',
      confirm: 'Cross',
      cancel: 'Circle',
      special: 'Triangle',
      stop: 'Square',
      selectDrag: 'R2',
      order: 'L2',
      tabPrev: 'L1',
      tabNext: 'R1',
      ping: 'R3',
      pause: 'Options',
    }),
    nintendo: Object.freeze({
      family: 'Nintendo',
      confirm: 'B',
      cancel: 'A',
      special: 'X',
      stop: 'Y',
      selectDrag: 'ZR',
      order: 'ZL',
      tabPrev: 'L',
      tabNext: 'R',
      ping: 'RS',
      pause: '+',
    }),
  });

  function detectGlyphStyle(controllerName) {
    const lower = String(controllerName || '').toLowerCase();
    if (lower.includes('xbox') || lower.includes('xinput') || lower.includes('microsoft')) {
      return 'xbox';
    }
    if (
      lower.includes('playstation') ||
      lower.includes('dualsense') ||
      lower.includes('dualshock') ||
      lower.includes('sony') ||
      lower.includes('ps5') ||
      lower.includes('ps4') ||
      lower.includes('ps3') ||
      lower.includes('wireless controller')
    ) {
      return 'playstation';
    }
    if (
      lower.includes('nintendo') ||
      lower.includes('switch') ||
      lower.includes('joy-con') ||
      lower.includes('joycon') ||
      lower.includes('pro controller')
    ) {
      return 'nintendo';
    }
    return 'xbox';
  }

  function resolveGlyphStyle(setting, controllerName) {
    const clean = String(setting || 'auto').trim().toLowerCase();
    if (clean === 'xbox' || clean === 'playstation' || clean === 'nintendo') return clean;
    return detectGlyphStyle(controllerName);
  }

  function promptsForStyle(setting, controllerName) {
    const family = resolveGlyphStyle(setting, controllerName);
    return PROMPTS[family] || PROMPTS.xbox;
  }

  function applyRadialDeadzone(rawX, rawY, deadzonePct) {
    const x = Number.isFinite(rawX) ? Math.max(-1, Math.min(1, rawX)) : 0;
    const y = Number.isFinite(rawY) ? Math.max(-1, Math.min(1, rawY)) : 0;
    const dz = Math.max(0.05, Math.min(0.45, (Number(deadzonePct) || 15) / 100));
    const mag = Math.hypot(x, y);
    if (mag <= dz || mag <= 1e-6) return { x: 0, y: 0 };
    const t = Math.max(0, Math.min(1, (mag - dz) / (1 - dz)));
    const curved = 0.55 * t + 0.45 * t * t;
    const scale = curved / mag;
    return { x: x * scale, y: y * scale };
  }

  function createController(options) {
    const opts = options && typeof options === 'object' ? options : {};
    const win = opts.win || (typeof window !== 'undefined' ? window : null);
    const doc = opts.doc || (win && win.document) || (typeof document !== 'undefined' ? document : null);
    const nav = opts.navigator || (win && win.navigator) || (typeof navigator !== 'undefined' ? navigator : null);

    const state = {
      deadzone: 15,
      sensitivity: 50,
      glyphs: 'auto',
      connected: false,
      controllerName: '',
      active: false,
      rafId: 0,
      lastTs: 0,
      prevButtons: {},
      navDir: '',
      navTimer: 0,
      navRepeating: false,
      started: false,
    };

    const FOCUS_SELECTOR = [
      'button:not([disabled]):not([tabindex="-1"])',
      'a[href]:not([tabindex="-1"])',
      'input:not([disabled]):not([type="hidden"]):not([tabindex="-1"])',
      'select:not([disabled]):not([tabindex="-1"])',
      'textarea:not([disabled]):not([tabindex="-1"])',
      '[role="button"]:not([aria-disabled="true"]):not([tabindex="-1"])',
      '[tabindex]:not([tabindex="-1"])',
    ].join(', ');

    function isVisibleElement(el) {
      if (!el || el.hidden || el.disabled) return false;
      if (el.getAttribute && (el.getAttribute('aria-hidden') === 'true' || el.getAttribute('inert') !== null)) {
        return false;
      }
      if (el.classList && el.classList.contains('hidden')) return false;
      if (typeof el.closest === 'function' && el.closest('.hidden, [hidden], [inert]')) return false;
      if (win && typeof win.getComputedStyle === 'function') {
        try {
          const cs = win.getComputedStyle(el);
          if (cs && (cs.display === 'none' || cs.visibility === 'hidden')) return false;
        } catch (_e) {}
      }
      if (typeof el.getBoundingClientRect === 'function') {
        const r = el.getBoundingClientRect();
        if (r && r.width === 0 && r.height === 0) return false;
      }
      return true;
    }

    function activeScopeRoot() {
      if (!doc) return null;
      const modals = doc.querySelectorAll
        ? Array.from(doc.querySelectorAll('.modal-backdrop:not(.hidden), [role="dialog"]:not(.hidden):not([hidden]), #game-menu'))
        : [];
      for (let i = modals.length - 1; i >= 0; i -= 1) {
        if (isVisibleElement(modals[i])) return modals[i];
      }
      return doc.body || doc.documentElement || null;
    }

    function getFocusables(scope) {
      const rootEl = scope || activeScopeRoot();
      if (!rootEl || typeof rootEl.querySelectorAll !== 'function') return [];
      const list = Array.from(rootEl.querySelectorAll(FOCUS_SELECTOR));
      return list.filter(isVisibleElement);
    }

    function syncBodyAttributes() {
      if (!doc || !doc.body) return;
      const resolved = resolveGlyphStyle(state.glyphs, state.controllerName);
      if (doc.body.classList) {
        doc.body.classList.toggle('is-gamepad-active', state.connected && state.active);
      }
      if (doc.body.dataset) {
        doc.body.dataset.gamepadGlyphs = resolved;
        doc.body.dataset.gamepadConnected = state.connected ? '1' : '0';
      }
    }

    function emitStatus() {
      syncBodyAttributes();
      const detail = getStatus();
      if (typeof opts.onStatus === 'function') {
        try { opts.onStatus(detail); } catch (_e) {}
      }
      if (win && typeof win.dispatchEvent === 'function' && typeof win.CustomEvent === 'function') {
        try {
          win.dispatchEvent(new win.CustomEvent('ants-gamepad-status', { detail }));
        } catch (_e) {}
      }
    }

    function getStatus() {
      const resolvedGlyphs = resolveGlyphStyle(state.glyphs, state.controllerName);
      return {
        connected: state.connected,
        active: state.connected && state.active,
        controllerName: state.controllerName,
        glyphSetting: state.glyphs,
        resolvedGlyphs,
        prompts: PROMPTS[resolvedGlyphs] || PROMPTS.xbox,
        deadzone: state.deadzone,
        sensitivity: state.sensitivity,
      };
    }

    function setSettings(next) {
      if (!next || typeof next !== 'object') return getStatus();
      if (next.deadzone !== undefined) {
        const dz = Number(next.deadzone);
        if (Number.isFinite(dz)) state.deadzone = Math.max(5, Math.min(45, Math.round(dz)));
      }
      if (next.sensitivity !== undefined) {
        const s = Number(next.sensitivity);
        if (Number.isFinite(s)) state.sensitivity = Math.max(10, Math.min(100, Math.round(s)));
      }
      if (next.glyphs !== undefined) {
        const g = String(next.glyphs || '').trim().toLowerCase();
        if (g === 'auto' || g === 'xbox' || g === 'playstation' || g === 'nintendo') {
          state.glyphs = g;
        }
      }
      emitStatus();
      return getStatus();
    }

    function pickNextFocusable(dir) {
      const items = getFocusables();
      if (!items.length) return null;
      const current = doc && doc.activeElement;
      const curIdx = items.indexOf(current);
      if (curIdx < 0) return items[0];

      // Spatial pick when layout rects exist; deterministic DOM-order wrap fallback otherwise.
      const curRect = typeof current.getBoundingClientRect === 'function' ? current.getBoundingClientRect() : null;
      const hasGeom = curRect && (curRect.width > 0 || curRect.height > 0);
      if (hasGeom) {
        const cx = curRect.left + curRect.width / 2;
        const cy = curRect.top + curRect.height / 2;
        let best = null;
        let bestScore = Infinity;
        for (let i = 0; i < items.length; i += 1) {
          const cand = items[i];
          if (cand === current || typeof cand.getBoundingClientRect !== 'function') continue;
          const r = cand.getBoundingClientRect();
          if (!r || (r.width === 0 && r.height === 0)) continue;
          const tx = r.left + r.width / 2;
          const ty = r.top + r.height / 2;
          const dx = tx - cx;
          const dy = ty - cy;
          let primary = 0;
          let cross = 0;
          if (dir === 'up') { primary = -dy; cross = Math.abs(dx); }
          else if (dir === 'down') { primary = dy; cross = Math.abs(dx); }
          else if (dir === 'left') { primary = -dx; cross = Math.abs(dy); }
          else if (dir === 'right') { primary = dx; cross = Math.abs(dy); }
          if (primary <= 4) continue;
          const score = primary + cross * 2.2;
          if (score < bestScore) {
            bestScore = score;
            best = cand;
          }
        }
        if (best) return best;
      }

      const delta = (dir === 'up' || dir === 'left') ? -1 : 1;
      return items[(curIdx + delta + items.length) % items.length];
    }

    function stepRangeOrSelect(el, delta) {
      if (!el) return false;
      const tag = String(el.tagName || '').toLowerCase();
      if (tag === 'input' && String(el.type || '').toLowerCase() === 'range') {
        const min = Number(el.min || 0);
        const max = Number(el.max || 100);
        const step = Math.max(1, Number(el.step || 1));
        const cur = Number(el.value || min);
        const span = Math.max(1, max - min);
        const stride = span >= 40 ? Math.max(step, Math.round(span / 20)) : step;
        const nextVal = Math.max(min, Math.min(max, cur + delta * stride));
        if (nextVal !== cur) {
          el.value = String(nextVal);
          if (typeof el.dispatchEvent === 'function' && win && typeof win.Event === 'function') {
            el.dispatchEvent(new win.Event('input', { bubbles: true }));
            el.dispatchEvent(new win.Event('change', { bubbles: true }));
          }
        }
        return true;
      }
      if (tag === 'select' && el.options && el.options.length > 1) {
        const nextIdx = (el.selectedIndex + delta + el.options.length) % el.options.length;
        el.selectedIndex = nextIdx;
        if (typeof el.dispatchEvent === 'function' && win && typeof win.Event === 'function') {
          el.dispatchEvent(new win.Event('change', { bubbles: true }));
        }
        return true;
      }
      return false;
    }

    function navigate(dir) {
      const activeEl = doc && doc.activeElement;
      if ((dir === 'left' || dir === 'right') && stepRangeOrSelect(activeEl, dir === 'right' ? 1 : -1)) {
        return true;
      }
      const next = pickNextFocusable(dir);
      if (next && typeof next.focus === 'function') {
        next.focus();
        if (typeof next.scrollIntoView === 'function') {
          try { next.scrollIntoView({ block: 'nearest', inline: 'nearest' }); } catch (_e) {}
        }
        return true;
      }
      return false;
    }

    function activateFocused() {
      const items = getFocusables();
      let target = doc && doc.activeElement;
      if (!target || items.indexOf(target) < 0) {
        target = items[0] || null;
        if (target && typeof target.focus === 'function') target.focus();
      }
      if (!target) return false;
      if (typeof target.click === 'function') {
        target.click();
        return true;
      }
      return false;
    }

    function triggerBack() {
      if (!doc) return false;
      const scope = activeScopeRoot();
      if (scope && scope !== doc.body && typeof scope.querySelector === 'function') {
        const closeBtn = scope.querySelector(
          '#btnCloseSettings, #btnCloseMapPicker, #btnCloseMatchDetail, .gm-x, .gm-resume, [data-close-modal], .modal-close'
        );
        if (closeBtn && isVisibleElement(closeBtn) && typeof closeBtn.click === 'function') {
          closeBtn.click();
          return true;
        }
      }
      if (typeof doc.dispatchEvent === 'function' && win && typeof win.KeyboardEvent === 'function') {
        doc.dispatchEvent(new win.KeyboardEvent('keydown', { key: 'Escape', code: 'Escape', bubbles: true, cancelable: true }));
        return true;
      }
      return false;
    }

    function switchTabs(delta) {
      if (!doc || typeof doc.querySelectorAll !== 'function') return false;
      const scope = activeScopeRoot();
      const selectors = [
        '#settingsNav .settings-nav-btn',
        '.gm-tabs .gm-tab',
        '#mobileTabBar .mobile-tab-btn',
        '.nav-tabs .nav-tab',
      ];
      for (const sel of selectors) {
        const container = scope && scope !== doc.body ? scope : doc;
        const tabs = Array.from(container.querySelectorAll(sel)).filter(isVisibleElement);
        if (tabs.length < 2) continue;
        let idx = tabs.findIndex(
          (t) =>
            (t.classList && (t.classList.contains('active') || t.classList.contains('on'))) ||
            (t.getAttribute && t.getAttribute('aria-selected') === 'true')
        );
        if (idx < 0) idx = 0;
        const next = tabs[(idx + delta + tabs.length) % tabs.length];
        if (next && typeof next.click === 'function') {
          next.click();
          if (typeof next.focus === 'function') next.focus();
          return true;
        }
      }
      return false;
    }

    function toggleSettings() {
      if (!doc || typeof doc.getElementById !== 'function') return false;
      const overlay = doc.getElementById('settingsOverlay');
      if (overlay && isVisibleElement(overlay)) {
        return triggerBack();
      }
      const btn = doc.getElementById('btnOpenSettings');
      if (btn && isVisibleElement(btn) && typeof btn.click === 'function') {
        btn.click();
        return true;
      }
      return false;
    }

    function readPrimaryGamepad() {
      if (!nav || typeof nav.getGamepads !== 'function') return null;
      const pads = nav.getGamepads();
      if (!pads) return null;
      for (let i = 0; i < pads.length; i += 1) {
        if (pads[i] && pads[i].connected !== false) return pads[i];
      }
      return null;
    }

    function buttonPressed(pad, idx) {
      const b = pad && pad.buttons && pad.buttons[idx];
      if (!b) return false;
      if (typeof b === 'object') return Boolean(b.pressed || (typeof b.value === 'number' && b.value >= 0.5));
      return Boolean(b);
    }

    function stepFrame(pad, dtSec) {
      if (!pad) return;
      const dt = Math.max(0, Math.min(0.1, Number.isFinite(dtSec) ? dtSec : 0.016));
      const axes = pad.axes || [];
      const stick = applyRadialDeadzone(Number(axes[0] || 0), Number(axes[1] || 0), state.deadzone);

      const curButtons = {
        south: buttonPressed(pad, 0),
        east: buttonPressed(pad, 1),
        west: buttonPressed(pad, 2),
        north: buttonPressed(pad, 3),
        lb: buttonPressed(pad, 4),
        rb: buttonPressed(pad, 5),
        start: buttonPressed(pad, 9),
        up: buttonPressed(pad, 12),
        down: buttonPressed(pad, 13),
        left: buttonPressed(pad, 14),
        right: buttonPressed(pad, 15),
      };

      const justPressed = (k) => curButtons[k] && !state.prevButtons[k];
      const anyActive =
        stick.x !== 0 ||
        stick.y !== 0 ||
        Object.keys(curButtons).some((k) => curButtons[k]);

      if (anyActive && !state.active) {
        state.active = true;
        emitStatus();
      }

      // Compute directional navigation from D-pad or Left Stick
      let dir = '';
      if (curButtons.up) dir = 'up';
      else if (curButtons.down) dir = 'down';
      else if (curButtons.left) dir = 'left';
      else if (curButtons.right) dir = 'right';
      else if (Math.abs(stick.x) >= 0.45 || Math.abs(stick.y) >= 0.45) {
        if (Math.abs(stick.y) >= Math.abs(stick.x)) dir = stick.y < 0 ? 'up' : 'down';
        else dir = stick.x < 0 ? 'left' : 'right';
      }

      if (!dir) {
        state.navDir = '';
        state.navTimer = 0;
        state.navRepeating = false;
      } else if (dir !== state.navDir) {
        state.navDir = dir;
        state.navTimer = 0;
        state.navRepeating = false;
        navigate(dir);
      } else {
        state.navTimer += dt;
        const threshold = state.navRepeating ? 0.11 : 0.34;
        if (state.navTimer >= threshold) {
          state.navTimer -= threshold;
          state.navRepeating = true;
          navigate(dir);
        }
      }

      if (justPressed('south')) activateFocused();
      if (justPressed('east')) triggerBack();
      if (justPressed('lb')) switchTabs(-1);
      if (justPressed('rb')) switchTabs(1);
      if (justPressed('start')) toggleSettings();

      state.prevButtons = curButtons;
    }

    function tick(ts) {
      state.rafId = 0;
      const pad = readPrimaryGamepad();
      if (!pad) {
        if (state.connected) {
          state.connected = false;
          state.active = false;
          state.controllerName = '';
          state.prevButtons = {};
          emitStatus();
        }
        return;
      }
      if (!state.connected || state.controllerName !== String(pad.id || 'Gamepad')) {
        state.connected = true;
        state.controllerName = String(pad.id || 'Gamepad');
        emitStatus();
      }
      const dt = state.lastTs > 0 ? (ts - state.lastTs) / 1000 : 0.016;
      state.lastTs = ts;
      stepFrame(pad, dt);
      if (win && typeof win.requestAnimationFrame === 'function') {
        state.rafId = win.requestAnimationFrame(tick);
      }
    }

    function ensurePolling() {
      if (state.rafId) return;
      state.lastTs = 0;
      if (win && typeof win.requestAnimationFrame === 'function') {
        state.rafId = win.requestAnimationFrame(tick);
      }
    }

    function onGamepadConnected(ev) {
      const pad = (ev && ev.gamepad) || readPrimaryGamepad();
      state.connected = true;
      state.controllerName = String((pad && pad.id) || 'Gamepad');
      emitStatus();
      ensurePolling();
    }

    function onGamepadDisconnected() {
      const pad = readPrimaryGamepad();
      if (pad) {
        state.connected = true;
        state.controllerName = String(pad.id || 'Gamepad');
        emitStatus();
        ensurePolling();
        return;
      }
      state.connected = false;
      state.active = false;
      state.controllerName = '';
      state.prevButtons = {};
      if (state.rafId && win && typeof win.cancelAnimationFrame === 'function') {
        win.cancelAnimationFrame(state.rafId);
        state.rafId = 0;
      }
      emitStatus();
    }

    function onPointerInput() {
      if (!state.active) return;
      state.active = false;
      emitStatus();
    }

    function start() {
      if (state.started) return;
      state.started = true;
      if (win && typeof win.addEventListener === 'function') {
        win.addEventListener('gamepadconnected', onGamepadConnected);
        win.addEventListener('gamepaddisconnected', onGamepadDisconnected);
        win.addEventListener('pointerdown', onPointerInput, { passive: true });
        win.addEventListener('touchstart', onPointerInput, { passive: true });
      }
      const pad = readPrimaryGamepad();
      if (pad) {
        state.connected = true;
        state.controllerName = String(pad.id || 'Gamepad');
        emitStatus();
        ensurePolling();
      } else {
        syncBodyAttributes();
      }
    }

    function stop() {
      if (!state.started) return;
      state.started = false;
      if (state.rafId && win && typeof win.cancelAnimationFrame === 'function') {
        win.cancelAnimationFrame(state.rafId);
        state.rafId = 0;
      }
      if (win && typeof win.removeEventListener === 'function') {
        win.removeEventListener('gamepadconnected', onGamepadConnected);
        win.removeEventListener('gamepaddisconnected', onGamepadDisconnected);
        win.removeEventListener('pointerdown', onPointerInput);
        win.removeEventListener('touchstart', onPointerInput);
      }
    }

    return {
      start,
      stop,
      setSettings,
      getStatus,
      stepFrame,
      onGamepadConnected,
      onGamepadDisconnected,
      onPointerInput,
    };
  }

  // Singleton auto-boot when loaded directly in browser / Electron renderer.
  let defaultInstance = null;
  function getDefault() {
    if (!defaultInstance && typeof window !== 'undefined' && typeof document !== 'undefined') {
      defaultInstance = createController({ win: window, doc: document, navigator: window.navigator });
      defaultInstance.start();
    }
    return defaultInstance;
  }

  if (typeof window !== 'undefined' && typeof document !== 'undefined') {
    if (document.readyState === 'loading') {
      document.addEventListener('DOMContentLoaded', () => { getDefault(); }, { once: true });
    } else {
      getDefault();
    }
  }

  return {
    PROMPTS,
    detectGlyphStyle,
    resolveGlyphStyle,
    promptsForStyle,
    applyRadialDeadzone,
    createController,
    getDefault,
    setSettings: (next) => {
      const inst = getDefault();
      return inst ? inst.setSettings(next) : null;
    },
    getStatus: () => {
      const inst = getDefault();
      return inst ? inst.getStatus() : null;
    },
  };
});
