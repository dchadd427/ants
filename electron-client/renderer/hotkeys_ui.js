(function (root, factory) {
  'use strict';
  const api = factory(root);
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else if (root) {
    root.AntsHotkeysUI = api;
  }
})(typeof self !== 'undefined' ? self : typeof globalThis !== 'undefined' ? globalThis : this, function (root) {
  'use strict';

  const GROUPS = Object.freeze([
    Object.freeze({ id: 'units', title: 'Unit Commands' }),
    Object.freeze({ id: 'hud', title: 'Camera & HUD' }),
    Object.freeze({ id: 'system', title: 'System & Votes' }),
  ]);

  function getIniApi() {
    if (root && root.AntsSettingsIni) return root.AntsSettingsIni;
    if (typeof require === 'function') {
      try {
        return require('../src/settings_ini');
      } catch (_err) {}
    }
    return null;
  }

  function createHotkeysController(ctx) {
    const doc = (ctx && ctx.document) || (root && root.document) || null;
    const $ = (ctx && typeof ctx.$ === 'function') ? ctx.$ : (id) => (doc ? doc.getElementById(id) : null);
    const ini = getIniApi();

    let capturingAction = '';
    let statusText = '';
    let statusTone = 'muted'; // 'muted' | 'info' | 'ok' | 'warn'
    let wired = false;

    function clearNode(node) {
      while (node && node.firstChild) node.removeChild(node.firstChild);
    }

    function createEl(tag, className, text) {
      const node = doc.createElement(tag);
      if (className) node.className = className;
      if (text !== undefined) node.textContent = text;
      return node;
    }

    function getActions() {
      return ini && Array.isArray(ini.HOTKEY_ACTIONS) ? ini.HOTKEY_ACTIONS : [];
    }

    function getHotkeys() {
      const raw = ctx && typeof ctx.getHotkeys === 'function' ? ctx.getHotkeys() : null;
      return ini && typeof ini.normalizeHotkeysMap === 'function'
        ? ini.normalizeHotkeysMap(raw)
        : { ...(raw || {}) };
    }

    function setHotkeys(nextMap) {
      if (ctx && typeof ctx.setHotkeys === 'function') {
        ctx.setHotkeys(nextMap);
      }
    }

    function setStatus(text, tone) {
      statusText = text || '';
      statusTone = tone || 'muted';
      const banner = $('hotkeysStatusBanner');
      if (!banner) return;
      banner.textContent = statusText;
      banner.className = `hk-status is-${statusTone}`;
      banner.classList.toggle('hidden', !statusText);
    }

    function cancelCapture(message) {
      if (!capturingAction) return;
      capturingAction = '';
      if (message) setStatus(message, 'muted');
      else setStatus('', 'muted');
      render();
    }

    function startCapture(actionKey) {
      if (capturingAction === actionKey) {
        cancelCapture('Rebind canceled.');
        return;
      }
      capturingAction = actionKey;
      const found = getActions().find((a) => a.action === actionKey);
      const label = found ? found.label : actionKey;
      setStatus(`Press a key or Mouse3/4/5 for "${label}" (Esc to cancel).`, 'info');
      render();
    }

    function resetOne(actionKey) {
      if (!ini) return;
      const found = getActions().find((a) => a.action === actionKey);
      if (!found) return;
      capturingAction = '';
      const res = ini.bindHotkeyWithSwap(getHotkeys(), actionKey, found.defaultChord);
      if (!res.ok) return;
      setHotkeys(res.hotkeys);
      if (res.swappedWith) {
        setStatus(`Reset "${found.label}" to ${found.defaultChord} (swapped with "${res.swappedWith.label}").`, 'ok');
      } else {
        setStatus(`Reset "${found.label}" to ${found.defaultChord}.`, 'ok');
      }
      render();
    }

    function resetAll() {
      if (!ini) return;
      capturingAction = '';
      setHotkeys(ini.cloneDefaultHotkeys());
      setStatus('All hotkeys reset to defaults. Click Save & Apply to persist.', 'ok');
      render();
    }

    function handleKeyDown(ev) {
      if (!capturingAction || !ini) return false;
      if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
      if (ev && typeof ev.stopPropagation === 'function') ev.stopPropagation();
      if (ev && typeof ev.stopImmediatePropagation === 'function') ev.stopImmediatePropagation();
      if (ev && ev.repeat) return true;

      const parsed = ini.eventToHotkeyChord(ev);
      if (parsed.reason === 'cancel') {
        cancelCapture('Rebind canceled.');
        return true;
      }
      if (parsed.reason === 'modifier') {
        return true;
      }
      if (!parsed.ok) {
        const msg =
          parsed.reason === 'reserved'
            ? 'That key is reserved by the game or system. Try another key (Esc to cancel).'
            : 'Unsupported key. Use letters, digits, F1-F12, Space, Tab, arrows, or punctuation (Esc to cancel).';
        setStatus(msg, 'warn');
        return true;
      }

      const targetAction = capturingAction;
      const found = getActions().find((a) => a.action === targetAction);
      const res = ini.bindHotkeyWithSwap(getHotkeys(), targetAction, parsed.chord);
      if (!res.ok) {
        setStatus('Could not bind that key combination. Try another key (Esc to cancel).', 'warn');
        return true;
      }

      capturingAction = '';
      setHotkeys(res.hotkeys);
      const label = found ? found.label : targetAction;
      if (res.swappedWith) {
        setStatus(`Bound "${label}" to ${res.chord} (swapped with "${res.swappedWith.label}").`, 'ok');
      } else {
        setStatus(`Bound "${label}" to ${res.chord}.`, 'ok');
      }
      render();
      return true;
    }

    function handleMouseDown(ev) {
      if (!capturingAction || !ini || typeof ini.mouseEventToHotkeyChord !== 'function') return false;
      const btn = ev && typeof ev.button === 'number' ? ev.button : -1;
      if (btn !== 1 && btn !== 3 && btn !== 4) return false;
      if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
      if (ev && typeof ev.stopPropagation === 'function') ev.stopPropagation();
      if (ev && typeof ev.stopImmediatePropagation === 'function') ev.stopImmediatePropagation();

      const parsed = ini.mouseEventToHotkeyChord(ev);
      if (!parsed.ok) return true;
      const targetAction = capturingAction;
      const found = getActions().find((a) => a.action === targetAction);
      const res = ini.bindHotkeyWithSwap(getHotkeys(), targetAction, parsed.chord);
      if (!res.ok) {
        setStatus('Could not bind that mouse button. Try another key or Esc to cancel.', 'warn');
        return true;
      }
      capturingAction = '';
      setHotkeys(res.hotkeys);
      const label = found ? found.label : targetAction;
      if (res.swappedWith) {
        setStatus(`Bound "${label}" to ${res.chord} (swapped with "${res.swappedWith.label}").`, 'ok');
      } else {
        setStatus(`Bound "${label}" to ${res.chord}.`, 'ok');
      }
      render();
      return true;
    }

    function renderChordVisual(parent, chord) {
      const parts = String(chord || '').split('+').filter(Boolean);
      parts.forEach((part, idx) => {
        if (idx > 0) {
          parent.appendChild(createEl('span', 'hk-plus', '+'));
        }
        parent.appendChild(createEl('kbd', 'hk-kbd', part));
      });
    }

    function render() {
      const host = $('hotkeysListContainer');
      if (!host || !doc) return;
      clearNode(host);

      const current = getHotkeys();
      const actions = getActions();
      let modifiedCount = 0;

      for (const group of GROUPS) {
        const items = actions.filter((a) => a.group === group.id);
        if (!items.length) continue;

        const section = createEl('div', 'hk-group');
        section.appendChild(createEl('div', 'hk-group-title', group.title));

        for (const item of items) {
          const chord = current[item.action] || item.defaultChord;
          const isModified = chord !== item.defaultChord;
          if (isModified) modifiedCount += 1;
          const isCapturingThis = capturingAction === item.action;

          const row = createEl('div', `hk-row${isModified ? ' is-modified' : ''}${isCapturingThis ? ' is-capturing' : ''}`);
          row.dataset.action = item.action;

          const labelCol = createEl('div', 'hk-label-col');
          const nameRow = createEl('div', 'hk-label-row');
          nameRow.appendChild(createEl('span', 'hk-label', item.label));
          if (isModified) {
            const dot = createEl('span', 'hk-modified-badge', 'Custom');
            nameRow.appendChild(dot);
          }
          labelCol.appendChild(nameRow);
          if (isModified) {
            labelCol.appendChild(createEl('div', 'hk-default-sub', `Default: ${item.defaultChord}`));
          }
          row.appendChild(labelCol);

          const ctlCol = createEl('div', 'hk-controls');
          const keyBtn = createEl('button', `hk-keycap${isCapturingThis ? ' is-capturing' : ''}`);
          keyBtn.type = 'button';
          keyBtn.dataset.hotkeyAction = item.action;
          keyBtn.setAttribute('aria-label', `${item.label}: ${chord}. Click to rebind.`);
          if (isCapturingThis) {
            keyBtn.appendChild(createEl('span', 'hk-listen-txt', 'Press key / mouse...'));
          } else {
            renderChordVisual(keyBtn, chord);
          }
          keyBtn.addEventListener('click', () => startCapture(item.action));
          ctlCol.appendChild(keyBtn);

          const resetBtn = createEl('button', 'hk-reset-one', '\u21ba');
          resetBtn.type = 'button';
          resetBtn.dataset.hotkeyReset = item.action;
          resetBtn.disabled = !isModified;
          resetBtn.title = isModified ? `Reset ${item.label} to ${item.defaultChord}` : 'Using default binding';
          resetBtn.setAttribute('aria-label', `Reset ${item.label} to default`);
          resetBtn.addEventListener('click', () => resetOne(item.action));
          ctlCol.appendChild(resetBtn);

          row.appendChild(ctlCol);
          section.appendChild(row);
        }
        host.appendChild(section);
      }

      const resetAllBtn = $('btnResetHotkeys');
      if (resetAllBtn) {
        resetAllBtn.disabled = modifiedCount === 0;
      }

      const banner = $('hotkeysStatusBanner');
      if (banner) {
        banner.textContent = statusText;
        banner.className = `hk-status is-${statusTone}`;
        banner.classList.toggle('hidden', !statusText);
      }
    }

    function wireEvents() {
      if (wired) return;
      wired = true;
      const resetAllBtn = $('btnResetHotkeys');
      if (resetAllBtn) {
        resetAllBtn.addEventListener('click', () => resetAll());
      }
    }

    return {
      wireEvents,
      render,
      handleKeyDown,
      handleMouseDown,
      startCapture,
      cancelCapture,
      resetOne,
      resetAll,
      setStatus,
      isCapturing: () => Boolean(capturingAction),
      getCapturingAction: () => capturingAction,
    };
  }

  return {
    GROUPS,
    createHotkeysController,
  };
});
