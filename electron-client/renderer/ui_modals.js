(function (root) {
  'use strict';

  const GUEST_WELCOME_STORAGE_KEY = 'ants.guestwelcome';

  const $ = (id) => document.getElementById(id);

  function cleanCustomGuestName(raw) {
    if (root.AntsNameSheet && typeof root.AntsNameSheet.cleanCustomGuestName === 'function') {
      return root.AntsNameSheet.cleanCustomGuestName(raw);
    }
    let s = typeof raw === 'string' ? raw.trim() : '';
    if (!s) return '';
    s = s.replace(/\s+\(Guest\)$/i, '').trim();
    if (!s || /^player$/i.test(s) || /^guest\s+[0-9]{6}$/i.test(s)) return '';
    return s;
  }

  function el(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function clearNode(node) {
    while (node.firstChild) node.removeChild(node.firstChild);
  }

  function setSwitchVisual(btn, on) {
    if (!btn) return;
    btn.classList.toggle('on', Boolean(on));
    btn.setAttribute('aria-checked', on ? 'true' : 'false');
  }

  function cursorSizeToPx(raw) {
    const v = Math.max(0, Math.min(99, Number(raw) || 0));
    if (v <= 50) return Math.round(18 + (v / 50) * 14);
    return Math.round(32 + ((v - 50) / 49) * 32);
  }

  function normalizeChatFilter(raw) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase();
    return val === 'team' || val === '1' ? 'team' : 'all';
  }

  function normalizeGamepadGlyphs(raw) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase();
    if (val === 'xbox' || val === '1') return 'xbox';
    if (val === 'playstation' || val === 'ps' || val === 'ps4' || val === 'ps5' || val === '2') return 'playstation';
    if (val === 'nintendo' || val === 'switch' || val === '3') return 'nintendo';
    return 'auto';
  }

  function normalizeInputDevice(raw) {
    if (root.AntsSettingsIni && typeof root.AntsSettingsIni.normalizeInputDevice === 'function') {
      return root.AntsSettingsIni.normalizeInputDevice(raw, 'kbm');
    }
    if (root.AntsGamepadUI && typeof root.AntsGamepadUI.normalizeInputDevice === 'function') {
      return root.AntsGamepadUI.normalizeInputDevice(raw);
    }
    if (typeof raw !== 'string') return 'kbm';
    const trimmed = raw.trim();
    const lower = trimmed.toLowerCase();
    if (lower === 'auto' || lower === '1') return 'auto';
    if (lower.startsWith('device:')) {
      const name = trimmed.slice(7).trim();
      if (name && name.length <= 128 && /^[\x20-\x7e]+$/.test(name)) return `device:${name}`;
    }
    return 'kbm';
  }

  function normalizeCloseAction(raw) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase();
    return val === 'tray' || val === 'quit' ? val : 'ask';
  }

  function normalizeThemeId(raw) {
    if (root.AntsThemes && typeof root.AntsThemes.normalizeThemeId === 'function') {
      return root.AntsThemes.normalizeThemeId(raw);
    }
    return typeof raw === 'string' && raw.trim() ? raw.trim() : 'colony-obsidian';
  }

  function getThemesList() {
    if (root.AntsThemes && Array.isArray(root.AntsThemes.THEMES) && root.AntsThemes.THEMES.length) {
      return root.AntsThemes.THEMES;
    }
    return [
      {
        id: 'colony-obsidian',
        name: 'Colony Obsidian',
        tagline: 'Deep slate & warm amber gold',
        isLight: false,
        swatches: ['#070b10', '#101823', '#f0bc56', '#168a4a'],
      },
    ];
  }

  const STANDARD_RESOLUTIONS = [
    { w: 800, h: 600, tag: 'SVGA' },
    { w: 1024, h: 768, tag: 'XGA' },
    { w: 1280, h: 720, tag: 'HD' },
    { w: 1280, h: 800, tag: 'WXGA' },
    { w: 1280, h: 1024, tag: 'SXGA' },
    { w: 1366, h: 768, tag: 'WXGA' },
    { w: 1440, h: 900, tag: 'WXGA+' },
    { w: 1600, h: 900, tag: 'HD+' },
    { w: 1680, h: 1050, tag: 'WSXGA+' },
    { w: 1920, h: 1080, tag: 'Full HD' },
    { w: 1920, h: 1200, tag: 'WUXGA' },
    { w: 2560, h: 1080, tag: 'UWFHD' },
    { w: 2560, h: 1440, tag: 'QHD' },
    { w: 2560, h: 1600, tag: 'WQXGA' },
    { w: 3440, h: 1440, tag: 'UWQHD' },
    { w: 3840, h: 1600, tag: 'UW4K' },
    { w: 3840, h: 2160, tag: '4K UHD' },
    { w: 5120, h: 1440, tag: 'DQHD' },
  ];

  function parseResolutionDims(raw) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase().replace(',', 'x');
    const m = /^(\d{3,5})x(\d{3,5})$/.exec(val);
    if (!m) return null;
    const w = Number(m[1]);
    const h = Number(m[2]);
    if (!Number.isSafeInteger(w) || !Number.isSafeInteger(h) || w < 640 || h < 480 || w > 100000 || h > 100000) {
      return null;
    }
    return { w, h, value: `${w}x${h}` };
  }

  function buildResolutionOptions(selectedDisplay, currentValue) {
    const byKey = new Map();
    for (const p of STANDARD_RESOLUTIONS) {
      const value = `${p.w}x${p.h}`;
      byKey.set(value, { w: p.w, h: p.h, value, tag: p.tag, isNative: false });
    }

    let nativeKey = '';
    if (selectedDisplay && typeof selectedDisplay === 'object') {
      const nw = Math.round(Number(selectedDisplay.width) || 0);
      const nh = Math.round(Number(selectedDisplay.height) || 0);
      if (Number.isSafeInteger(nw) && Number.isSafeInteger(nh) && nw >= 640 && nh >= 480 && nw <= 100000 && nh <= 100000) {
        nativeKey = `${nw}x${nh}`;
        const existing = byKey.get(nativeKey);
        if (existing) {
          existing.isNative = true;
        } else {
          byKey.set(nativeKey, { w: nw, h: nh, value: nativeKey, tag: '', isNative: true });
        }
      }
    }

    const parsedCurrent = parseResolutionDims(currentValue);
    let selectedValue = parsedCurrent ? parsedCurrent.value : '';
    if (parsedCurrent && !byKey.has(parsedCurrent.value)) {
      byKey.set(parsedCurrent.value, {
        w: parsedCurrent.w,
        h: parsedCurrent.h,
        value: parsedCurrent.value,
        tag: '',
        isNative: false,
      });
    }
    if (!selectedValue) {
      selectedValue = nativeKey || '1920x1080';
    }

    const options = Array.from(byKey.values())
      .sort((a, b) => (a.w * a.h) - (b.w * b.h) || a.w - b.w)
      .map((entry) => {
        let label = `${entry.w} \u00d7 ${entry.h}`;
        if (entry.isNative) {
          label += ' (Native)';
        } else if (entry.tag) {
          label += ` (${entry.tag})`;
        }
        return {
          value: entry.value,
          label,
          isNative: entry.isNative,
          w: entry.w,
          h: entry.h,
        };
      });

    return { options, selectedValue };
  }

  function buildWebResolutionOptions(selectedDisplay, currentValue) {
    const byKey = new Map();
    for (const p of STANDARD_RESOLUTIONS) {
      const value = `${p.w}x${p.h}`;
      byKey.set(value, { w: p.w, h: p.h, value, tag: p.tag, isNative: false });
    }

    let nativeDims = null;
    if (selectedDisplay && typeof selectedDisplay === 'object') {
      const nw = Math.round(Number(selectedDisplay.width) || 0);
      const nh = Math.round(Number(selectedDisplay.height) || 0);
      if (Number.isSafeInteger(nw) && Number.isSafeInteger(nh) && nw >= 640 && nh >= 480 && nw <= 100000 && nh <= 100000) {
        nativeDims = { w: nw, h: nh, value: `${nw}x${nh}` };
        const existing = byKey.get(nativeDims.value);
        if (existing) {
          existing.isNative = true;
        } else {
          byKey.set(nativeDims.value, { w: nw, h: nh, value: nativeDims.value, tag: '', isNative: true });
        }
      }
    }

    const raw = String(currentValue == null ? '' : currentValue).trim().toLowerCase();
    const parsedCurrent = raw && raw !== 'auto' ? parseResolutionDims(raw) : null;
    const selectedValue = raw === 'auto' ? 'auto' : (parsedCurrent ? parsedCurrent.value : '1920x1080');
    if (parsedCurrent && !byKey.has(parsedCurrent.value)) {
      byKey.set(parsedCurrent.value, {
        w: parsedCurrent.w,
        h: parsedCurrent.h,
        value: parsedCurrent.value,
        tag: '',
        isNative: false,
      });
    }

    const autoLabel = nativeDims
      ? `Auto (Native \u2014 ${nativeDims.w} \u00d7 ${nativeDims.h})`
      : 'Auto (Native)';
    const options = [{ value: 'auto', label: autoLabel, isAuto: true, isNative: false, w: 0, h: 0 }];

    const sorted = Array.from(byKey.values()).sort((a, b) => (b.w * b.h) - (a.w * a.h) || b.w - a.w);
    for (const entry of sorted) {
      let label = `${entry.w} \u00d7 ${entry.h}`;
      if (entry.isNative) {
        label += ' (Native)';
      } else if (entry.tag) {
        label += ` (${entry.tag})`;
      }
      options.push({
        value: entry.value,
        label,
        isAuto: false,
        isNative: entry.isNative,
        w: entry.w,
        h: entry.h,
      });
    }

    return { options, selectedValue };
  }

  function previewTheme(themeId) {
    const id = normalizeThemeId(themeId);
    document.documentElement.dataset.theme = id;
    return id;
  }

  function createModalsController(ctx) {
    let settingsOpen = false;
    let settingsTab = 'appearance';
    let settingsDraft = { ...ctx.platform.DEFAULT_SETTINGS };
    let gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS };
    let graphicsQualityTouched = false;
    let advancedVideo = false;
    let loginItemSupported = true;
    let savedThemeBeforeOpen = null;
    let savedGamepadBeforeOpen = null;
    let resetConfirmOpen = false;
    let resetConfirmBusy = false;
    let hostPromptSlot = null;
    let guestWelcomeOpen = false;
    let guestWelcomeShownThisSession = false;
    let guestWelcomeSeenMemory = false;
    let guestWelcomeDiscordBusy = false;
    let closePromptOpen = false;
    let closePromptBusy = false;

    const hotkeysCtrl =
      root.AntsHotkeysUI && typeof root.AntsHotkeysUI.createHotkeysController === 'function'
        ? root.AntsHotkeysUI.createHotkeysController({
            document: root.document || document,
            $,
            getHotkeys: () => gameSettingsDraft.hotkeys,
            setHotkeys: (nextMap) => {
              gameSettingsDraft.hotkeys = { ...nextMap };
            },
          })
        : null;

    function getStorageSafe() {
      if (ctx && typeof ctx.getStorage === 'function') {
        try { return ctx.getStorage(); } catch (_err) { return null; }
      }
      try {
        if (root && root.localStorage) return root.localStorage;
      } catch (_err) {}
      try {
        if (typeof localStorage !== 'undefined') return localStorage;
      } catch (_err) {}
      return null;
    }

    function hasSeenGuestWelcome() {
      if (guestWelcomeSeenMemory) return true;
      const store = getStorageSafe();
      if (!store || typeof store.getItem !== 'function') return false;
      try {
        return store.getItem(GUEST_WELCOME_STORAGE_KEY) === '1';
      } catch (_err) {
        return false;
      }
    }

    function markGuestWelcomeSeen() {
      guestWelcomeSeenMemory = true;
      const store = getStorageSafe();
      if (!store || typeof store.setItem !== 'function') return;
      try {
        store.setItem(GUEST_WELCOME_STORAGE_KEY, '1');
      } catch (_err) {}
    }

    function resolveWelcomeGuestName() {
      if (ctx && typeof ctx.getDefaultGuestName === 'function') {
        const provided = String(ctx.getDefaultGuestName() || '').trim();
        if (provided) return provided;
      }
      if (
        root.AntsNameSheet &&
        typeof root.AntsNameSheet.formatDefaultGuestName === 'function' &&
        typeof root.AntsNameSheet.getOrCreateGuestDigits === 'function'
      ) {
        return root.AntsNameSheet.formatDefaultGuestName(
          root.AntsNameSheet.getOrCreateGuestDigits(getStorageSafe())
        );
      }
      return 'Guest 482913';
    }

    function resolveWelcomeAvatarInitial(name) {
      if (root.AntsNameSheet && typeof root.AntsNameSheet.getAvatarInitial === 'function') {
        return root.AntsNameSheet.getAvatarInitial(name);
      }
      const trimmed = String(name || '').trim();
      return trimmed ? trimmed.charAt(0).toUpperCase() : 'G';
    }

    function setSettingsTab(tab) {
      const valid = ['appearance', 'audio', 'video', 'interface', 'controls', 'gameplay', 'client', 'account', 'credits'];
      const desktopOnly = tab === 'client' && !(ctx.platform && ctx.platform.isElectron);
      settingsTab = valid.includes(tab) && !desktopOnly ? tab : 'appearance';
      if (hotkeysCtrl && settingsTab !== 'controls') {
        hotkeysCtrl.cancelCapture();
      }
      $('settingsNav').querySelectorAll('.s-nav-item').forEach((btn) => {
        btn.classList.toggle('active', btn.dataset.stab === settingsTab);
      });
      $('stabAppearance').classList.toggle('hidden', settingsTab !== 'appearance');
      $('stabAudio').classList.toggle('hidden', settingsTab !== 'audio');
      $('stabVideo').classList.toggle('hidden', settingsTab !== 'video');
      if ($('stabInterface')) $('stabInterface').classList.toggle('hidden', settingsTab !== 'interface');
      if ($('stabControls')) $('stabControls').classList.toggle('hidden', settingsTab !== 'controls');
      $('stabGameplay').classList.toggle('hidden', settingsTab !== 'gameplay');
      if ($('stabClient')) $('stabClient').classList.toggle('hidden', settingsTab !== 'client');
      $('stabAccount').classList.toggle('hidden', settingsTab !== 'account');
      $('stabCredits').classList.toggle('hidden', settingsTab !== 'credits');
      if (settingsTab === 'controls' && hotkeysCtrl) {
        hotkeysCtrl.render();
      }
    }

    function renderThemeGrid() {
      const grid = $('themeGrid');
      if (!grid) return;
      clearNode(grid);

      const themes = getThemesList();
      const activeId = normalizeThemeId(settingsDraft.theme);
      const activeTheme = themes.find((t) => t.id === activeId) || themes[0];
      const badge = $('activeThemeBadge');
      if (badge && activeTheme) {
        const isPreview = savedThemeBeforeOpen && activeId !== savedThemeBeforeOpen;
        badge.textContent = isPreview ? `${activeTheme.name} \u00b7 Preview` : activeTheme.name;
        badge.classList.toggle('is-preview', Boolean(isPreview));
      }

      for (const theme of themes) {
        const isActive = theme.id === activeId;
        const swatches = Array.isArray(theme.swatches) && theme.swatches.length >= 4
          ? theme.swatches
          : ['#070b10', '#101823', '#f0bc56', '#168a4a'];
        const [bg, surface, accent, secondary] = swatches;

        const card = el('button', `theme-card${isActive ? ' active' : ''}`);
        card.type = 'button';
        card.setAttribute('role', 'radio');
        card.setAttribute('aria-checked', isActive ? 'true' : 'false');
        card.dataset.themeId = theme.id;

        // Mini UI preview
        const preview = el('div', 'theme-preview');
        preview.style.background = bg;

        const bar = el('div', 'theme-preview-bar');
        bar.style.background = surface;
        bar.style.borderBottomColor = `${accent}44`;
        const dots = el('div', 'theme-preview-dots');
        const dot1 = el('span', 'theme-preview-dot');
        dot1.style.background = accent;
        const dot2 = el('span', 'theme-preview-dot');
        dot2.style.background = secondary;
        dots.appendChild(dot1);
        dots.appendChild(dot2);
        bar.appendChild(dots);
        const modeTag = el('span', 'theme-mode-tag', theme.isLight ? 'Light' : 'Dark');
        modeTag.style.color = theme.isLight ? '#1f2937' : '#e2e8f0';
        modeTag.style.background = theme.isLight ? 'rgba(0,0,0,0.08)' : 'rgba(255,255,255,0.1)';
        bar.appendChild(modeTag);
        preview.appendChild(bar);

        const body = el('div', 'theme-preview-body');
        const mainBox = el('div', 'theme-preview-pane');
        mainBox.style.background = surface;
        const accentLine = el('div', 'theme-preview-line');
        accentLine.style.background = accent;
        const mutedLine = el('div', 'theme-preview-line short');
        mutedLine.style.background = theme.isLight ? 'rgba(15, 23, 42, 0.22)' : 'rgba(255, 255, 255, 0.22)';
        const ctaChip = el('div', 'theme-preview-cta');
        ctaChip.style.background = secondary;
        mainBox.appendChild(accentLine);
        mainBox.appendChild(mutedLine);
        mainBox.appendChild(ctaChip);

        const sideBox = el('div', 'theme-preview-side');
        sideBox.style.background = surface;
        const sideDot = el('div', 'theme-preview-side-bar');
        sideDot.style.background = accent;
        sideBox.appendChild(sideDot);

        body.appendChild(mainBox);
        body.appendChild(sideBox);
        preview.appendChild(body);
        card.appendChild(preview);

        // Card metadata & swatches
        const info = el('div', 'theme-card-body');
        const topRow = el('div', 'theme-card-top');
        topRow.appendChild(el('span', 'theme-card-name', theme.name));
        const pill = el('span', `theme-active-pill${isActive ? ' visible' : ''}`, '\u2713 Active');
        topRow.appendChild(pill);
        info.appendChild(topRow);
        info.appendChild(el('div', 'theme-card-tagline', theme.tagline || ''));

        const swatchRow = el('div', 'theme-swatches');
        swatches.slice(0, 4).forEach((hex) => {
          const chip = el('span', 'theme-swatch');
          chip.style.background = hex;
          chip.title = hex;
          swatchRow.appendChild(chip);
        });
        info.appendChild(swatchRow);
        card.appendChild(info);

        card.addEventListener('click', () => {
          settingsDraft.theme = previewTheme(theme.id);
          renderThemeGrid();
        });

        grid.appendChild(card);
      }
    }

    function syncChatFilterVisual(rawVal) {
      const chatFilter = normalizeChatFilter(rawVal);
      const chatFilterGroup = $('setChatFilterGroup');
      if (!chatFilterGroup) return;
      chatFilterGroup.querySelectorAll('.seg-btn').forEach((b) => {
        const active = b.dataset.value === chatFilter;
        b.classList.toggle('active', active);
        b.setAttribute('aria-pressed', active ? 'true' : 'false');
      });
    }

    function syncInputDeviceSelect(rawVal, detail) {
      const chosen = normalizeInputDevice(rawVal);
      const sel = $('setInputDevice');
      if (sel) {
        const devices =
          (detail && Array.isArray(detail.availableDevices) && detail.availableDevices) ||
          (root.AntsGamepadUI && typeof root.AntsGamepadUI.listConnectedGamepads === 'function'
            ? root.AntsGamepadUI.listConnectedGamepads()
            : []);
        clearNode(sel);
        const addOpt = (value, label) => {
          const opt = el('option', '', label);
          opt.value = value;
          sel.appendChild(opt);
        };
        addOpt('kbm', 'Keyboard & Mouse Only (Default)');
        addOpt('auto', 'Auto (Standard Controller)');
        const seen = new Set(['kbm', 'auto']);
        for (const devName of devices) {
          const clean = String(devName || '').trim();
          if (!clean) continue;
          const val = `device:${clean}`;
          if (seen.has(val)) continue;
          seen.add(val);
          addOpt(val, clean);
        }
        if (chosen.startsWith('device:') && !seen.has(chosen)) {
          addOpt(chosen, `${chosen.slice(7)} (Disconnected)`);
        }
        sel.value = chosen;
      }
      if (root.AntsGamepadUI && typeof root.AntsGamepadUI.setSettings === 'function') {
        root.AntsGamepadUI.setSettings({
          inputDevice: chosen,
          deadzone: gameSettingsDraft.gamepadDeadzone !== undefined ? gameSettingsDraft.gamepadDeadzone : 15,
          sensitivity: gameSettingsDraft.gamepadSensitivity !== undefined ? gameSettingsDraft.gamepadSensitivity : 50,
          glyphs: normalizeGamepadGlyphs(gameSettingsDraft.gamepadGlyphs),
        });
      }
    }

    function syncGamepadGlyphsVisual(rawVal) {
      const glyphs = normalizeGamepadGlyphs(rawVal);
      const group = $('setGamepadGlyphsGroup');
      if (group) {
        group.querySelectorAll('.seg-btn').forEach((b) => {
          const active = b.dataset.value === glyphs;
          b.classList.toggle('active', active);
          b.setAttribute('aria-pressed', active ? 'true' : 'false');
        });
      }
      if (root.AntsGamepadUI && typeof root.AntsGamepadUI.setSettings === 'function') {
        root.AntsGamepadUI.setSettings({
          inputDevice: normalizeInputDevice(gameSettingsDraft.inputDevice),
          deadzone: gameSettingsDraft.gamepadDeadzone !== undefined ? gameSettingsDraft.gamepadDeadzone : 15,
          sensitivity: gameSettingsDraft.gamepadSensitivity !== undefined ? gameSettingsDraft.gamepadSensitivity : 50,
          glyphs,
        });
      }
    }

    function syncGamepadStatusBadge(detail) {
      const badge = $('gamepadStatusBadge');
      if (!badge) return;
      const st = detail || (root.AntsGamepadUI && typeof root.AntsGamepadUI.getStatus === 'function' ? root.AntsGamepadUI.getStatus() : null);
      const mode = normalizeInputDevice(gameSettingsDraft.inputDevice !== undefined ? gameSettingsDraft.inputDevice : (st && st.inputDevice));
      if (mode === 'kbm') {
        badge.textContent = 'Keyboard & Mouse only';
        badge.classList.remove('is-connected');
        return;
      }
      if (st && st.connected) {
        const fam = st.prompts && st.prompts.family ? st.prompts.family : 'Xbox';
        const name = st.controllerName ? String(st.controllerName) : 'Controller';
        badge.textContent = `${name} (${fam})`;
        badge.classList.add('is-connected');
      } else if (mode.startsWith('device:')) {
        badge.textContent = `Waiting for ${mode.slice(7)}`;
        badge.classList.remove('is-connected');
      } else {
        badge.textContent = 'No standard controller detected';
        badge.classList.remove('is-connected');
      }
    }

    function syncCloseActionVisual(rawVal) {
      const action = normalizeCloseAction(rawVal);
      const isDesktop = Boolean(ctx.platform && ctx.platform.isElectron);
      const clientNav = $('sNavClient');
      if (clientNav) clientNav.classList.toggle('hidden', !isDesktop);
      if (!isDesktop && settingsTab === 'client') setSettingsTab('appearance');
      const row = $('gameplayCloseActionRow');
      if (row) {
        row.classList.toggle('hidden', !isDesktop);
      }
      const winCard = $('gameplayWindowCard');
      if (winCard) {
        winCard.classList.toggle('hidden', !isDesktop);
      }
      const group = $('setCloseActionGroup');
      if (!group) return;
      group.querySelectorAll('.seg-close-btn').forEach((b) => {
        const active = b.dataset.value === action;
        b.classList.toggle('active', active);
        b.setAttribute('aria-pressed', active ? 'true' : 'false');
      });
    }

    function syncLaunchAtLoginVisual(rawVal) {
      const isDesktop = Boolean(ctx.platform && ctx.platform.isElectron);
      const row = $('gameplayLaunchAtLoginRow');
      const showRow = isDesktop && loginItemSupported !== false;
      if (row) {
        row.classList.toggle('hidden', !showRow);
      }
      const info = typeof ctx.getPlatformInfo === 'function' ? ctx.getPlatformInfo() : null;
      const titleEl = $('launchAtLoginTitle');
      if (titleEl) {
        titleEl.textContent = info && info.platform === 'darwin' ? 'Start at Login' : 'Start with Windows';
      }
      const btn = $('toggleLaunchAtLogin');
      if (btn) {
        setSwitchVisual(btn, Boolean(rawVal));
      }
    }

    function readWebPointerLockPref() {
      const store = getStorageSafe();
      try {
        if (store && typeof store.getItem === 'function') {
          return store.getItem('ants.pointerlock') === 'off' ? 'off' : 'on';
        }
      } catch (_err) {}
      return 'on';
    }

    function writeWebPointerLockPref(val) {
      const store = getStorageSafe();
      try {
        if (store && typeof store.setItem === 'function') {
          store.setItem('ants.pointerlock', val === 'off' ? 'off' : 'on');
        }
      } catch (_err) {}
    }

    function syncPointerLockVisual(rawVal) {
      const val = rawVal === 'off' ? 'off' : 'on';
      const group = $('setPointerLockGroup');
      if (!group) return;
      group.querySelectorAll('.seg-btn').forEach((b) => {
        const active = b.dataset.value === val;
        b.classList.toggle('active', active);
        b.setAttribute('aria-pressed', active ? 'true' : 'false');
      });
    }

    function getKnownDisplays() {
      const info = ctx.getPlatformInfo();
      return info && Array.isArray(info.displays) && info.displays.length ? info.displays : [];
    }

    function populateResolutionOptions(selectedDisplay, currentValue) {
      const resSelect = $('setResolution');
      if (!resSelect) return;
      const { options, selectedValue } = buildResolutionOptions(selectedDisplay, currentValue);
      clearNode(resSelect);
      for (const item of options) {
        const opt = el('option', '', item.label);
        opt.value = item.value;
        if (item.value === selectedValue) opt.selected = true;
        resSelect.appendChild(opt);
      }
      resSelect.value = selectedValue;
    }

    function populateWebResolutionOptions(selectedDisplay, currentValue) {
      const resSelect = $('setResolution');
      if (!resSelect) return;
      const { options, selectedValue } = buildWebResolutionOptions(selectedDisplay, currentValue);
      clearNode(resSelect);
      for (const item of options) {
        const opt = el('option', '', item.label);
        opt.value = item.value;
        if (item.value === selectedValue) opt.selected = true;
        resSelect.appendChild(opt);
      }
      resSelect.value = selectedValue;
    }

    const videoKeys = ['visual_style', 'shadows', 'terrain_detail', 'lighting', 'particles', 'ant_sheen', 'resolution_scale'];

    function showVideoControls(advanced) {
      advancedVideo = advanced;
      $('setVideoView')?.querySelectorAll('.seg-btn').forEach((button) => {
        const active = button.dataset.value === (advanced ? 'advanced' : 'simple');
        button.classList.toggle('active', active);
        button.setAttribute('aria-pressed', String(active));
      });
      $('setGraphicsQualityGroup')?.querySelectorAll('.seg-btn').forEach((button) => {
        if (button.dataset.value === 'custom') button.style.display = advanced || gameSettingsDraft.customVideo ? '' : 'none';
      });
      for (const key of videoKeys) {
        if (key === 'visual_style') continue;
        const field = $('video-' + key)?.parentElement;
        if (field) field.style.display = advanced ? '' : 'none';
      }
    }

    function updateVideo(quality, key, value) {
      if (quality === 'custom' && !key) advancedVideo = true;
      graphicsQualityTouched = true;
      const g = gameSettingsDraft;
      g.customVideo = quality === 'custom';
      if (!g.customVideo) {
        g.graphicsQuality = quality;
        g.video = root.AntsSettingsIni.videoPreset(quality);
      }
      if (key) g.video = { ...g.video, [key]: value };
      g.shadows = g.video.shadows !== 0;
      settingsDraft.shadows = g.shadows;
      settingsDraft.graphicsQuality = g.graphicsQuality;
      populateSettingsForm();
    }

    function populateSettingsForm() {
      const s = settingsDraft;
      const g = gameSettingsDraft;

      // Appearance
      renderThemeGrid();

      // Audio
      setSwitchVisual($('toggleAudioMute'), Boolean(g.mute));
      $('sliderMasterVol').value = String(g.master);
      $('valMasterVol').textContent = `${g.master}%`;
      $('sliderSoundVol').value = String(g.soundVolume);
      $('valSoundVol').textContent = `${g.soundVolume}%`;
      $('sliderMusicVol').value = String(g.musicVolume);
      $('valMusicVol').textContent = `${g.musicVolume}%`;
      if ($('sliderWeatherVol')) {
        const weatherVol = g.weatherVolume !== undefined ? g.weatherVolume : 50;
        $('sliderWeatherVol').value = String(weatherVol);
        if ($('valWeatherVol')) $('valWeatherVol').textContent = `${weatherVol}%`;
      }
      if ($('sliderCantGoVol')) {
        const cantGo = g.cantGoVolume !== undefined ? g.cantGoVolume : 50;
        $('sliderCantGoVol').value = String(cantGo);
        $('valCantGoVol').textContent = `${cantGo}%`;
      }

      // Lobby & UI Audio (independent of in-game audio mix)
      const rawUiVol = Number(s.uiAudioVolume);
      const uiAudioVol = Number.isFinite(rawUiVol)
        ? Math.max(0, Math.min(100, Math.round(rawUiVol)))
        : (ctx.platform && ctx.platform.DEFAULT_SETTINGS && Number.isFinite(ctx.platform.DEFAULT_SETTINGS.uiAudioVolume)
            ? ctx.platform.DEFAULT_SETTINGS.uiAudioVolume
            : 70);
      settingsDraft.lobbySoundPack = s.lobbySoundPack || 'classic';
      if ($('lobbySoundPack')) $('lobbySoundPack').value = settingsDraft.lobbySoundPack;
      settingsDraft.uiAudioVolume = uiAudioVol;
      settingsDraft.uiAudioMuted = Boolean(s.uiAudioMuted);
      settingsDraft.notifyJoinSound = s.notifyJoinSound !== false;
      settingsDraft.notifyLeaveSound = s.notifyLeaveSound !== false;
      settingsDraft.notifyLobbyChatSound = s.notifyLobbyChatSound !== false;
      if ($('toggleUiAudioMute')) {
        setSwitchVisual($('toggleUiAudioMute'), settingsDraft.uiAudioMuted);
      }
      if ($('sliderUiAudioVol')) {
        $('sliderUiAudioVol').value = String(uiAudioVol);
      }
      if ($('valUiAudioVol')) {
        $('valUiAudioVol').textContent = `${uiAudioVol}%`;
      }
      if ($('toggleNotifyJoinSound')) {
        setSwitchVisual($('toggleNotifyJoinSound'), settingsDraft.notifyJoinSound);
      }
      if ($('toggleNotifyLeaveSound')) {
        setSwitchVisual($('toggleNotifyLeaveSound'), settingsDraft.notifyLeaveSound);
      }
      if ($('toggleNotifyLobbyChatSound')) {
        setSwitchVisual($('toggleNotifyLobbyChatSound'), settingsDraft.notifyLobbyChatSound);
      }

      // Video
      const isDesktop = Boolean(ctx.platform && ctx.platform.isElectron);
      if ($('setDisplayModeGroup')) $('setDisplayModeGroup').classList.toggle('hidden', !isDesktop);
      const desktopGrid = $('setDesktopDisplayGrid');
      if (desktopGrid) {
        desktopGrid.classList.remove('hidden');
        if (desktopGrid.style) desktopGrid.style.gridTemplateColumns = isDesktop ? '' : '1fr';
      }
      const monSelect = $('setMonitor');
      const monField = monSelect && typeof monSelect.closest === 'function' ? monSelect.closest('.s-field') : null;
      if (monField) monField.classList.toggle('hidden', !isDesktop);
      const aspectEl = $('setAspectRatio');
      const aspectField = $('setAspectRatioField') || (aspectEl && typeof aspectEl.closest === 'function' ? aspectEl.closest('.s-field') : null);
      if (aspectField) aspectField.classList.toggle('hidden', isDesktop);
      if ($('setWebPointerLockField')) $('setWebPointerLockField').classList.toggle('hidden', isDesktop);
      if ($('videoCardDesc')) {
        $('videoCardDesc').textContent = isDesktop
          ? 'Configure display mode, resolution, and monitor target.'
          : 'Configure render resolution, aspect ratio, and fullscreen mouse behavior.';
      }
      if (!isDesktop) {
        if (s.pointerLock !== 'on' && s.pointerLock !== 'off') {
          s.pointerLock = readWebPointerLockPref();
        }
        syncPointerLockVisual(s.pointerLock);
      }
      const validModes = ['windowed', 'borderless', 'fullscreen'];
      const rawMode = String(s.displayMode || g.displayMode || (g.fullscreen === false ? 'windowed' : 'borderless')).toLowerCase();
      const dispMode = validModes.includes(rawMode) ? rawMode : 'borderless';
      $('setDisplayModeGroup').querySelectorAll('.seg-btn').forEach((b) => {
        b.classList.toggle('active', b.dataset.value === dispMode);
      });

      clearNode(monSelect);
      const info = ctx.getPlatformInfo();
      const knownDisplays = getKnownDisplays();
      const displays = knownDisplays.length
        ? knownDisplays
        : [{ index: 0, label: 'Display 1', width: 1920, height: 1080, primary: true }];
      const desiredMonIdx = Number(s.displayIndex);
      let activeDisplay = displays[0];
      for (const disp of displays) {
        const opt = el('option', '', `${disp.label || `Display ${disp.index + 1}`} (${disp.width}\u00d7${disp.height}${disp.primary ? ' \u00b7 Primary' : ''})`);
        opt.value = String(disp.index);
        if (desiredMonIdx === disp.index) {
          opt.selected = true;
          activeDisplay = disp;
        }
        monSelect.appendChild(opt);
      }
      if (activeDisplay) {
        monSelect.value = String(activeDisplay.index);
        if (monSelect.childNodes && monSelect.childNodes.length && !Array.from(monSelect.childNodes).some((c) => c.selected)) {
          monSelect.childNodes[0].selected = true;
        }
      }

      const resSelect = $('setResolution');
      if (isDesktop) {
        populateResolutionOptions(knownDisplays.length ? activeDisplay : null, g.resolution || s.resolution || '');
        resSelect.disabled = dispMode === 'borderless';
        if ($('lblResolution')) {
          $('lblResolution').textContent = dispMode === 'borderless' ? 'Resolution (Native in Borderless)' : 'Resolution';
        }
      } else {
        populateWebResolutionOptions(knownDisplays.length ? activeDisplay : null, g.webResolution || s.webResolution || '1920x1080');
        resSelect.disabled = false;
        if ($('lblResolution')) {
          $('lblResolution').textContent = 'Render Resolution';
        }
      }
      if ($('setAspectRatio')) {
        $('setAspectRatio').value = isDesktop ? 'auto' : (g.aspect || 'auto');
      }

      showVideoControls(advancedVideo);
      const gfxQuality = String(
        g.graphicsQuality || s.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality || 'high'
      ).toLowerCase();
      const gfxGroup = $('setGraphicsQualityGroup');
      if (gfxGroup) {
        gfxGroup.querySelectorAll('.seg-btn').forEach((b) => {
          const active = b.dataset.value === (g.customVideo ? 'custom' : gfxQuality === 'ultra' ? 'high' : gfxQuality);
          b.classList.toggle('active', active);
          b.setAttribute('aria-pressed', String(active));
        });
      }
      for (const key of videoKeys) {
        const select = $('video-' + key);
        if (!select) continue;
        if (!g.video && !root.AntsSettingsIni) continue;
        if (!g.video) g.video = root.AntsSettingsIni.videoPreset(gfxQuality);
        select.value = String(g.video[key]);
      }
      const fpsVal = String(g.fpsLimit || s.fpsLimit || 'unlimited').toLowerCase();
      const fpsGroup = $('setFpsLimitGroup');
      if (fpsGroup) {
        fpsGroup.querySelectorAll('.seg-btn').forEach((b) => {
          b.classList.toggle('active', b.dataset.value === fpsVal);
        });
      }

      setSwitchVisual($('toggleShowFps'), Boolean(g.showFps));
      setSwitchVisual($('toggleShowPing'), Boolean(g.showPing));
      syncCloseActionVisual(s.closeAction);
      setSwitchVisual($('toggleAutoMinimize'), s.autoMinimizeOnLaunch !== false);
      $('inlineViewerRow')?.classList.toggle('hidden', !isDesktop);
      setSwitchVisual($('toggleInlineViewer'), s.inlineViewer === true);
      syncLaunchAtLoginVisual(Boolean(s.launchAtLogin));

      // Gameplay & Controls
      $('sliderScrollSpeed').value = String(g.scrollSpeed);
      $('valScrollSpeed').textContent = String(g.scrollSpeed);
      $('sliderCursorSize').value = String(g.cursorSize);
      $('valCursorSize').textContent = `${cursorSizeToPx(g.cursorSize)} px`;
      setSwitchVisual($('toggleMapZoom'), g.zoomEnabled !== false);
      $('setAntHealth').value = g.antHealth || 'hurt';
      $('setHealthStyle').value = g.antHealthStyle || 'bar';
      setSwitchVisual($('toggleHealthChanges'), g.healthChanges !== false);
      const toggleAutoPotgEl = $('toggleAutoPlayPotg');
      if (toggleAutoPotgEl) {
        setSwitchVisual(toggleAutoPotgEl, g.autoPlayPotg !== false);
      }
      const toggleAttackAlertsEl = $('toggleAttackAlerts');
      if (toggleAttackAlertsEl) {
        setSwitchVisual(toggleAttackAlertsEl, g.attackAlerts !== false);
      }
      syncChatFilterVisual(
        g.chatFilter !== undefined ? g.chatFilter : ctx.platform.DEFAULT_GAME_SETTINGS.chatFilter
      );
      const showTutorialBtn = $('toggleShowTutorialBanner');
      if (showTutorialBtn) {
        const hideBanner = Boolean(
          g.hideTutorialBanner !== undefined ? g.hideTutorialBanner : s.hideTutorialBanner
        );
        setSwitchVisual(showTutorialBtn, !hideBanner);
      }
      setSwitchVisual($('toggleInGameChat'), g.chat !== false);

      // Controls / Hotkeys
      if (hotkeysCtrl) {
        hotkeysCtrl.render();
      }
      const inputDev = normalizeInputDevice(g.inputDevice);
      const gpDz = Number.isFinite(Number(g.gamepadDeadzone)) ? Math.max(5, Math.min(45, Math.round(Number(g.gamepadDeadzone)))) : 15;
      const gpSens = Number.isFinite(Number(g.gamepadSensitivity)) ? Math.max(10, Math.min(100, Math.round(Number(g.gamepadSensitivity)))) : 50;
      const gpGlyphs = normalizeGamepadGlyphs(g.gamepadGlyphs);
      if ($('sliderGamepadDeadzone')) $('sliderGamepadDeadzone').value = String(gpDz);
      if ($('valGamepadDeadzone')) $('valGamepadDeadzone').textContent = `${gpDz}%`;
      if ($('sliderGamepadSensitivity')) $('sliderGamepadSensitivity').value = String(gpSens);
      if ($('valGamepadSensitivity')) $('valGamepadSensitivity').textContent = String(gpSens);
      syncInputDeviceSelect(inputDev);
      syncGamepadGlyphsVisual(gpGlyphs);
      syncGamepadStatusBadge();

      // Profile & Updates
      renderSettingsProfileCard(s);
      const appVer = (info && info.appVersion) || ctx.platform.APP_VERSION || '0.30.3';
      $('settingsAppVersion').textContent = `v${appVer}`;
      const buildMetaEl = $('settingsBuildMeta');
      if (buildMetaEl) {
        const buildApi = root.AntsBuildInfo;
        const rawBuildInfo =
          (info && info.buildInfo) ||
          (buildApi && typeof buildApi.readDomBuildInfo === 'function' ? buildApi.readDomBuildInfo(root.document) : null);
        const metaText =
          buildApi && typeof buildApi.formatBuildMetaLine === 'function'
            ? buildApi.formatBuildMetaLine(rawBuildInfo)
            : '';
        buildMetaEl.textContent = metaText;
        buildMetaEl.classList.toggle('hidden', !metaText);
      }
      const updatesTitle = $('settingsUpdatesTitle');
      const updatesDesc = $('settingsUpdatesDesc');
      const updatesStatus = $('updaterStatusLabel');
      const updatesActions = $('settingsUpdateActions');
      const checkUpdatesBtn = $('btnCheckUpdates');
      const installUpdateBtn = $('btnSettingsInstallUpdate');
      if (!isDesktop) {
        if (updatesTitle) updatesTitle.textContent = 'Web Client';
        if (updatesDesc) updatesDesc.textContent = 'Updates automatically whenever you reload the page.';
        if (updatesStatus) updatesStatus.textContent = `Web client (v${appVer}) — always up to date.`;
        if (updatesActions) updatesActions.classList.add('hidden');
        if (checkUpdatesBtn) checkUpdatesBtn.classList.add('hidden');
        if (installUpdateBtn) installUpdateBtn.classList.add('hidden');
      } else {
        if (updatesTitle) updatesTitle.textContent = 'Client Updates';
        if (updatesDesc) updatesDesc.textContent = 'Stay current with the latest hub and engine improvements.';
        if (updatesActions) updatesActions.classList.remove('hidden');
      }
    }

    function resolveSignedInProfile() {
      if (ctx && typeof ctx.getSignedInProfile === 'function') {
        const prof = ctx.getSignedInProfile();
        if (prof && prof.signedIn) return prof;
      }
      if (ctx && typeof ctx.isDiscordSignedIn === 'function' && ctx.isDiscordSignedIn()) {
        const activeName =
          ctx && typeof ctx.getActivePlayName === 'function' ? String(ctx.getActivePlayName() || '').trim() : '';
        return {
          signedIn: true,
          provider: 'discord',
          name: activeName || 'Player',
          nick: activeName || 'Player',
          tag: '',
          avatarUrl: '',
        };
      }
      return null;
    }

    function renderSettingsProfileCard(settingsObj) {
      const s = settingsObj || settingsDraft || (ctx && typeof ctx.getSettings === 'function' ? ctx.getSettings() : {}) || {};
      const signedInProf = resolveSignedInProfile();
      const descEl = $('settingsProfileDesc');
      const identityEl = $('settingsSignedInIdentity');
      const offlineFieldEl = $('settingsOfflineNameField');
      const nameInput = $('setPlayerName');

      if (signedInProf) {
        if (descEl) {
          descEl.textContent = 'Synced with your hub account across lobbies, chat, and matches.';
        }
        if (identityEl) identityEl.classList.remove('hidden');
        if (offlineFieldEl) offlineFieldEl.classList.add('hidden');

        const rawNick = String(signedInProf.nick || signedInProf.name || '').trim() || 'Player';
        const rawTag = String(signedInProf.tag || '').trim();
        const isDev = signedInProf.provider === 'dev';

        const nickEl = $('settingsProfileNick');
        if (nickEl) nickEl.textContent = rawNick;

        const tagEl = $('settingsProfileTag');
        if (tagEl) {
          if (rawTag) {
            tagEl.textContent = `[${rawTag}]`;
            tagEl.classList.remove('hidden');
          } else {
            tagEl.textContent = '';
            tagEl.classList.add('hidden');
          }
        }

        const badgeEl = $('settingsProfileProviderBadge');
        if (badgeEl) {
          badgeEl.textContent = isDev ? 'Dev Account' : 'Account';
        }

        const subEl = $('settingsProfileSub');
        if (subEl) {
          subEl.textContent = isDev
            ? 'Signed in with dev account \u00b7 Use Edit Name & Tag to update your profile.'
            : 'Signed in \u00b7 Use Edit Name & Tag to update your nickname or clan tag.';
        }

        const avEl = $('settingsProfileAvatar');
        if (avEl) {
          clearNode(avEl);
          const initial = resolveWelcomeAvatarInitial(rawNick);
          const avatarUrl = String(signedInProf.avatarUrl || '').trim();
          if (avatarUrl) {
            const img = el('img');
            img.alt = rawNick;
            img.src = avatarUrl;
            img.onerror = () => {
              clearNode(avEl);
              avEl.textContent = initial;
            };
            avEl.appendChild(img);
          } else {
            avEl.textContent = initial;
          }
        }

        if (nameInput) {
          const activeSignedName =
            (ctx && typeof ctx.getActivePlayName === 'function' ? String(ctx.getActivePlayName() || '').trim() : '') ||
            (rawTag ? `[${rawTag}] ${rawNick}` : rawNick);
          nameInput.value = activeSignedName;
          nameInput.readOnly = true;
        }
      } else {
        if (descEl) {
          descEl.textContent = 'Your display name in lobbies and offline or unlinked matches.';
        }
        if (identityEl) identityEl.classList.add('hidden');
        if (offlineFieldEl) offlineFieldEl.classList.remove('hidden');

        const customPlayerName = cleanCustomGuestName(s.playerName);
        if (nameInput) {
          nameInput.readOnly = false;
          nameInput.title = '';
          nameInput.value = customPlayerName;
          nameInput.placeholder = resolveWelcomeGuestName();
        }
      }
    }

    function refreshProfileCard() {
      if (!settingsOpen) return;
      renderSettingsProfileCard(settingsDraft);
    }

    async function openSettingsModal(initialTab) {
      settingsOpen = true;
      graphicsQualityTouched = false;
      const currentSettings = ctx.getSettings();
      savedThemeBeforeOpen = normalizeThemeId(currentSettings.theme);
      settingsDraft = { ...currentSettings, theme: savedThemeBeforeOpen };
      try {
        const loadedGame = await ctx.platform.loadGameSettings();
        gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS, ...(loadedGame || {}) };
      } catch (_err) {
        gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS };
      }
      advancedVideo = Boolean(gameSettingsDraft.customVideo);
      gameSettingsDraft.chatFilter = normalizeChatFilter(gameSettingsDraft.chatFilter);
      gameSettingsDraft.inputDevice = normalizeInputDevice(gameSettingsDraft.inputDevice);
      gameSettingsDraft.gamepadDeadzone = Number.isFinite(Number(gameSettingsDraft.gamepadDeadzone))
        ? Math.max(5, Math.min(45, Math.round(Number(gameSettingsDraft.gamepadDeadzone))))
        : 15;
      gameSettingsDraft.gamepadSensitivity = Number.isFinite(Number(gameSettingsDraft.gamepadSensitivity))
        ? Math.max(10, Math.min(100, Math.round(Number(gameSettingsDraft.gamepadSensitivity))))
        : 50;
      gameSettingsDraft.gamepadGlyphs = normalizeGamepadGlyphs(gameSettingsDraft.gamepadGlyphs);
      savedGamepadBeforeOpen = {
        inputDevice: gameSettingsDraft.inputDevice,
        deadzone: gameSettingsDraft.gamepadDeadzone,
        sensitivity: gameSettingsDraft.gamepadSensitivity,
        glyphs: gameSettingsDraft.gamepadGlyphs,
      };
      if (root.AntsGamepadUI && typeof root.AntsGamepadUI.setSettings === 'function') {
        root.AntsGamepadUI.setSettings(savedGamepadBeforeOpen);
      }
      // Keep display mode & resolution aligned with settings.ini.
      const loadedMode = String(gameSettingsDraft.displayMode || (gameSettingsDraft.fullscreen === false ? 'windowed' : 'borderless')).toLowerCase();
      settingsDraft.displayMode = ['windowed', 'borderless', 'fullscreen'].includes(loadedMode) ? loadedMode : 'borderless';
      if (gameSettingsDraft.resolution) {
        settingsDraft.resolution = gameSettingsDraft.resolution;
      }
      settingsDraft.webResolution = gameSettingsDraft.webResolution || settingsDraft.webResolution || '1920x1080';
      settingsDraft.graphicsQuality = gameSettingsDraft.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality;
      settingsDraft.shadows = gameSettingsDraft.shadows !== false;
      settingsDraft.fpsLimit = gameSettingsDraft.fpsLimit || 'unlimited';
      settingsDraft.zoomEnabled = gameSettingsDraft.zoomEnabled !== false;
      settingsDraft.showFps = Boolean(gameSettingsDraft.showFps);
      settingsDraft.showPing = Boolean(gameSettingsDraft.showPing);
      const hideBanner = Boolean(
        gameSettingsDraft.hideTutorialBanner !== undefined
          ? gameSettingsDraft.hideTutorialBanner
          : settingsDraft.hideTutorialBanner
      );
      settingsDraft.hideTutorialBanner = hideBanner;
      gameSettingsDraft.hideTutorialBanner = hideBanner;
      settingsDraft.closeAction = normalizeCloseAction(settingsDraft.closeAction);
      settingsDraft.launchAtLogin = Boolean(settingsDraft.launchAtLogin);
      if (ctx.platform && ctx.platform.isElectron) {
        delete settingsDraft.pointerLock;
        if (typeof ctx.platform.getLoginItemSettings === 'function') {
          try {
            const loginState = await ctx.platform.getLoginItemSettings();
            if (loginState && typeof loginState === 'object') {
              loginItemSupported = loginState.supported !== false;
              if (loginState.ok && loginItemSupported) {
                settingsDraft.launchAtLogin = Boolean(loginState.openAtLogin);
              }
            }
          } catch (_err) {}
        }
      } else {
        loginItemSupported = false;
        settingsDraft.pointerLock = readWebPointerLockPref();
      }

      if (hotkeysCtrl) {
        hotkeysCtrl.cancelCapture();
        hotkeysCtrl.setStatus('', 'muted');
      }
      setSettingsTab(initialTab || 'appearance');
      populateSettingsForm();
      $('settingsOverlay').classList.remove('hidden');
      const settingsTrigger = $('btnOpenSettings') || $('profilePill');
      if (settingsTrigger) settingsTrigger.classList.add('active');
    }

    function openResetConfirm() {
      const overlay = $('resetConfirmOverlay');
      if (!overlay) return false;
      if (hotkeysCtrl) hotkeysCtrl.cancelCapture();
      resetConfirmOpen = true;
      resetConfirmBusy = false;
      for (const id of ['btnConfirmResetAll', 'btnCancelResetAll', 'btnCloseResetConfirm']) {
        const btn = $(id);
        if (btn) btn.disabled = false;
      }
      overlay.classList.remove('hidden');
      const cancelBtn = $('btnCancelResetAll');
      if (cancelBtn && typeof cancelBtn.focus === 'function') cancelBtn.focus();
      return true;
    }

    function closeResetConfirm() {
      resetConfirmOpen = false;
      resetConfirmBusy = false;
      const overlay = $('resetConfirmOverlay');
      if (overlay) overlay.classList.add('hidden');
    }

    async function performMasterResetAll() {
      if (resetConfirmBusy) return;
      resetConfirmBusy = true;
      for (const id of ['btnConfirmResetAll', 'btnCancelResetAll', 'btnCloseResetConfirm']) {
        const btn = $(id);
        if (btn) btn.disabled = true;
      }
      if (hotkeysCtrl) hotkeysCtrl.cancelCapture();

      const keptName = cleanCustomGuestName(settingsDraft.playerName);
      let resetClient = {
        ...ctx.platform.DEFAULT_SETTINGS,
        theme: normalizeThemeId(ctx.platform.DEFAULT_SETTINGS.theme),
        playerName: keptName,
        usernameConfigured: Boolean(keptName || settingsDraft.usernameConfigured),
      };
      let resetGame = {
        ...ctx.platform.DEFAULT_GAME_SETTINGS,
        hotkeys: ctx.platform.DEFAULT_GAME_SETTINGS.hotkeys
          ? { ...ctx.platform.DEFAULT_GAME_SETTINGS.hotkeys }
          : undefined,
      };

      try {
        if (ctx.platform && typeof ctx.platform.resetAllSettings === 'function') {
          const res = await ctx.platform.resetAllSettings();
          if (res && res.settings) resetClient = { ...resetClient, ...res.settings };
          if (res && res.gameSettings) resetGame = { ...resetGame, ...res.gameSettings };
        } else {
          if (ctx.platform && typeof ctx.platform.saveGameSettings === 'function') {
            await ctx.platform.saveGameSettings(resetGame);
          }
          if (ctx.platform && typeof ctx.platform.saveSettings === 'function') {
            const saved = await ctx.platform.saveSettings(resetClient);
            if (saved) resetClient = { ...resetClient, ...saved };
          }
        }
      } finally {
        resetConfirmBusy = false;
        closeResetConfirm();
      }

      graphicsQualityTouched = false;
      advancedVideo = false;
      settingsDraft = { ...resetClient, theme: normalizeThemeId(resetClient.theme) };
      if (ctx.platform && ctx.platform.isElectron) {
        delete settingsDraft.pointerLock;
      } else {
        settingsDraft.pointerLock = readWebPointerLockPref();
      }
      gameSettingsDraft = {
        ...resetGame,
        hotkeys: resetGame.hotkeys ? { ...resetGame.hotkeys } : undefined,
      };
      savedThemeBeforeOpen = settingsDraft.theme;
      savedGamepadBeforeOpen = {
        inputDevice: normalizeInputDevice(gameSettingsDraft.inputDevice),
        deadzone: Number.isFinite(Number(gameSettingsDraft.gamepadDeadzone)) ? Math.round(Number(gameSettingsDraft.gamepadDeadzone)) : 15,
        sensitivity: Number.isFinite(Number(gameSettingsDraft.gamepadSensitivity)) ? Math.round(Number(gameSettingsDraft.gamepadSensitivity)) : 50,
        glyphs: normalizeGamepadGlyphs(gameSettingsDraft.gamepadGlyphs),
      };
      previewTheme(settingsDraft.theme);
      if (hotkeysCtrl) hotkeysCtrl.setStatus('All hotkeys reset to defaults.', 'ok');
      populateSettingsForm();
      if (ctx && typeof ctx.onAllSettingsReset === 'function') {
        ctx.onAllSettingsReset({ settings: settingsDraft, gameSettings: gameSettingsDraft });
      } else if (ctx && typeof ctx.onSettingsSaved === 'function') {
        ctx.onSettingsSaved(settingsDraft);
      }
      if (ctx && typeof ctx.showToast === 'function') {
        ctx.showToast('All settings reset to factory defaults.');
      }
    }

    function closeSettingsModal(opts) {
      if (hotkeysCtrl) hotkeysCtrl.cancelCapture();
      closeResetConfirm();
      const keepTheme = Boolean(opts && opts.keepTheme);
      if (!keepTheme && savedThemeBeforeOpen) {
        previewTheme(savedThemeBeforeOpen);
      }
      if (!keepTheme && savedGamepadBeforeOpen && root.AntsGamepadUI && typeof root.AntsGamepadUI.setSettings === 'function') {
        root.AntsGamepadUI.setSettings(savedGamepadBeforeOpen);
      }
      savedThemeBeforeOpen = null;
      savedGamepadBeforeOpen = null;
      settingsOpen = false;
      $('settingsOverlay').classList.add('hidden');
      if ($('btnOpenSettings')) $('btnOpenSettings').classList.remove('active');
      if ($('profilePill')) $('profilePill').classList.remove('active');
    }

    async function saveSettingsModal() {
      const nameInputEl = $('setPlayerName');
      const signedInProf = resolveSignedInProfile();
      const isSignedInReadOnly = Boolean(signedInProf || (nameInputEl && nameInputEl.readOnly));
      const existingSettings = (ctx && typeof ctx.getSettings === 'function' ? ctx.getSettings() : {}) || {};
      const rawTypedName = isSignedInReadOnly
        ? String(existingSettings.playerName || settingsDraft.playerName || '')
        : String((nameInputEl && nameInputEl.value) || '').trim();
      const customPlayerName = cleanCustomGuestName(rawTypedName);
      const activeGameName =
        (isSignedInReadOnly
          ? (ctx && typeof ctx.getActivePlayName === 'function' ? String(ctx.getActivePlayName() || '').trim() : '')
          : customPlayerName) ||
        (ctx && typeof ctx.getActivePlayName === 'function' ? String(ctx.getActivePlayName() || '').trim() : '') ||
        resolveWelcomeGuestName();
      const isDesktop = Boolean(ctx.platform && ctx.platform.isElectron);
      const dispMode = ['windowed', 'borderless', 'fullscreen'].includes(String(settingsDraft.displayMode || '').toLowerCase())
        ? String(settingsDraft.displayMode).toLowerCase()
        : (isDesktop ? 'borderless' : 'windowed');
      const isFullscreen = isDesktop && dispMode !== 'windowed';
      const chosenTheme = normalizeThemeId(settingsDraft.theme);
      const chosenRes = $('setResolution').value;

      const gamePatch = {
        ...(graphicsQualityTouched ? { video: gameSettingsDraft.video, customVideo: gameSettingsDraft.customVideo } : {}),
        master: Number($('sliderMasterVol').value),
        mute: Boolean(gameSettingsDraft.mute),
        soundVolume: Number($('sliderSoundVol').value),
        musicVolume: Number($('sliderMusicVol').value),
        weatherVolume: $('sliderWeatherVol')
          ? Number($('sliderWeatherVol').value)
          : (gameSettingsDraft.weatherVolume !== undefined ? gameSettingsDraft.weatherVolume : 50),
        cantGoVolume: $('sliderCantGoVol') ? Number($('sliderCantGoVol').value) : 50,
        aspect: isDesktop ? 'auto' : (($('setAspectRatio') && $('setAspectRatio').value) || 'auto'),
        shadows: gameSettingsDraft.shadows !== false,
        fpsLimit: gameSettingsDraft.fpsLimit || 'unlimited',
        zoomEnabled: gameSettingsDraft.zoomEnabled !== false,
        showFps: Boolean(gameSettingsDraft.showFps),
        showPing: Boolean(gameSettingsDraft.showPing),
        scrollSpeed: Number($('sliderScrollSpeed').value),
        cursorSize: Number($('sliderCursorSize').value),
        antHealth: $('setAntHealth').value,
        antHealthStyle: $('setHealthStyle').value,
        healthChanges: Boolean(gameSettingsDraft.healthChanges),
        autoPlayPotg: gameSettingsDraft.autoPlayPotg !== false,
        attackAlerts: gameSettingsDraft.attackAlerts !== false,
        chatFilter: normalizeChatFilter(gameSettingsDraft.chatFilter),
        inputDevice: $('setInputDevice')
          ? normalizeInputDevice($('setInputDevice').value)
          : normalizeInputDevice(gameSettingsDraft.inputDevice),
        gamepadDeadzone: $('sliderGamepadDeadzone')
          ? Math.max(5, Math.min(45, Math.round(Number($('sliderGamepadDeadzone').value) || 15)))
          : (gameSettingsDraft.gamepadDeadzone !== undefined ? gameSettingsDraft.gamepadDeadzone : 15),
        gamepadSensitivity: $('sliderGamepadSensitivity')
          ? Math.max(10, Math.min(100, Math.round(Number($('sliderGamepadSensitivity').value) || 50)))
          : (gameSettingsDraft.gamepadSensitivity !== undefined ? gameSettingsDraft.gamepadSensitivity : 50),
        gamepadGlyphs: normalizeGamepadGlyphs(gameSettingsDraft.gamepadGlyphs),
        hideTutorialBanner: Boolean(settingsDraft.hideTutorialBanner),
        chat: Boolean(gameSettingsDraft.chat),
        hotkeys: gameSettingsDraft.hotkeys ? { ...gameSettingsDraft.hotkeys } : undefined,
        name: activeGameName,
      };
      if (isDesktop) {
        gamePatch.displayMode = dispMode;
        gamePatch.monitor = Number($('setMonitor').value) || 0;
        gamePatch.resolution = dispMode === 'borderless' ? '' : chosenRes;
        gamePatch.fullscreen = isFullscreen;
        gamePatch.graphicsQuality = gameSettingsDraft.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality;
      } else {
        gamePatch.webResolution = chosenRes || '1920x1080';
        if (graphicsQualityTouched || gameSettingsDraft.graphicsQualityExplicit) {
          gamePatch.graphicsQuality = gameSettingsDraft.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality;
        }
      }

      const clientPatch = {
        ...settingsDraft,
        theme: chosenTheme,
        displayMode: dispMode,
        resolution: isDesktop ? chosenRes : (settingsDraft.resolution || ''),
        webResolution: isDesktop ? (settingsDraft.webResolution || '1920x1080') : (chosenRes || '1920x1080'),
        displayIndex: Number($('setMonitor').value) || 0,
        graphicsQuality: gameSettingsDraft.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality,
        graphicsQualityExplicit: isDesktop ? true : Boolean(graphicsQualityTouched || gameSettingsDraft.graphicsQualityExplicit),
        shadows: gameSettingsDraft.shadows !== false,
        fpsLimit: gameSettingsDraft.fpsLimit || 'unlimited',
        zoomEnabled: gameSettingsDraft.zoomEnabled !== false,
        showFps: Boolean(gameSettingsDraft.showFps),
        showPing: Boolean(gameSettingsDraft.showPing),
        hideTutorialBanner: Boolean(settingsDraft.hideTutorialBanner),
        closeAction: normalizeCloseAction(settingsDraft.closeAction),
        launchAtLogin: Boolean(settingsDraft.launchAtLogin),
        ...(isDesktop ? { inlineViewer: settingsDraft.inlineViewer === true } : {}),
        lobbySoundPack: settingsDraft.lobbySoundPack,
        uiAudioVolume: $('sliderUiAudioVol')
          ? Math.max(0, Math.min(100, Math.round(Number($('sliderUiAudioVol').value) || 0)))
          : (Number.isFinite(Number(settingsDraft.uiAudioVolume)) ? Math.max(0, Math.min(100, Math.round(Number(settingsDraft.uiAudioVolume)))) : 70),
        uiAudioMuted: Boolean(settingsDraft.uiAudioMuted),
        notifyJoinSound: settingsDraft.notifyJoinSound !== false,
        notifyLeaveSound: settingsDraft.notifyLeaveSound !== false,
        notifyLobbyChatSound: settingsDraft.notifyLobbyChatSound !== false,
        playerName: customPlayerName,
        usernameConfigured: Boolean(customPlayerName || settingsDraft.usernameConfigured),
      };
      delete clientPatch.pointerLock;

      if (!ctx.platform.isElectron && (settingsDraft.pointerLock === 'on' || settingsDraft.pointerLock === 'off')) {
        writeWebPointerLockPref(settingsDraft.pointerLock);
      }
      if (isDesktop && loginItemSupported !== false && typeof ctx.platform.setLoginItemSettings === 'function') {
        try {
          const loginRes = await ctx.platform.setLoginItemSettings(Boolean(settingsDraft.launchAtLogin));
          if (loginRes && loginRes.ok && loginRes.supported) {
            clientPatch.launchAtLogin = Boolean(loginRes.openAtLogin);
          }
        } catch (_err) {}
      }
      const savedGame = await ctx.platform.saveGameSettings(gamePatch);
      const saved = await ctx.platform.saveSettings(clientPatch);
      previewTheme(chosenTheme);
      ctx.onSettingsSaved(saved || clientPatch, savedGame || gamePatch);
      closeSettingsModal({ keepTheme: true });
      ctx.showToast('Settings saved.');
    }

    // ==================== FIRST-LOAD GUEST WELCOME CARD (PREVIEW 10) ====================
    function openGuestWelcome() {
      const overlay = $('guestWelcomeOverlay');
      if (!overlay) return false;
      const guestName = resolveWelcomeGuestName();
      const avEl = $('guestWelcomeAvatar');
      if (avEl) avEl.textContent = resolveWelcomeAvatarInitial(guestName);
      const nameEl = $('guestWelcomeName');
      if (nameEl) nameEl.textContent = guestName;
      const contEl = $('guestWelcomeContinueName');
      if (contEl) contEl.textContent = guestName;
      const discordBtn = $('btnGuestWelcomeDiscord');
      if (discordBtn) discordBtn.disabled = false;

      guestWelcomeDiscordBusy = false;
      guestWelcomeOpen = true;
      guestWelcomeShownThisSession = true;
      overlay.classList.remove('hidden');

      const modal = $('guestWelcomeModal');
      if (modal && typeof modal.focus === 'function') {
        modal.focus();
      }
      return true;
    }

    function closeGuestWelcome(opts) {
      const markSeen = Boolean(opts && opts.markSeen);
      const restoreFocus = Boolean(opts && opts.restoreFocus);
      if (markSeen) markGuestWelcomeSeen();
      const wasOpen = guestWelcomeOpen;
      guestWelcomeOpen = false;
      guestWelcomeDiscordBusy = false;
      const overlay = $('guestWelcomeOverlay');
      if (overlay) overlay.classList.add('hidden');
      const discordBtn = $('btnGuestWelcomeDiscord');
      if (discordBtn) discordBtn.disabled = false;
      if (wasOpen && restoreFocus) {
        const chip = $('profilePill');
        if (chip && typeof chip.focus === 'function') chip.focus();
      }
    }

    function onSignedIn() {
      markGuestWelcomeSeen();
      if (guestWelcomeOpen) {
        closeGuestWelcome({ markSeen: true, restoreFocus: false });
      }
    }

    function canShowGuestWelcome() {
      if (guestWelcomeOpen || guestWelcomeShownThisSession) return false;
      if (ctx && typeof ctx.isDiscordSignedIn === 'function' && ctx.isDiscordSignedIn()) return false;
      if (hasSeenGuestWelcome()) return false;
      if (ctx && typeof ctx.hasCustomGuestName === 'function') {
        if (ctx.hasCustomGuestName()) return false;
      } else {
        const s = ctx && typeof ctx.getSettings === 'function' ? ctx.getSettings() : null;
        if (s && cleanCustomGuestName(s.playerName)) return false;
      }
      if (settingsOpen) return false;
      if (closePromptOpen) return false;
      const hostOverlay = $('hostPromptOverlay');
      if (hostOverlay && !hostOverlay.classList.contains('hidden')) return false;
      if (ctx && typeof ctx.canShowGuestWelcome === 'function' && !ctx.canShowGuestWelcome()) return false;
      return true;
    }

    function maybeShowGuestWelcome() {
      if (!canShowGuestWelcome()) return false;
      return openGuestWelcome();
    }

    // ==================== HOST GAME PROMPT MODAL ====================
    function sanitizeHostRoomTitle(raw) {
      const nl = window.AntsNameLetters;
      if (nl && typeof nl.sanitizeRoomTitle === 'function') return nl.sanitizeRoomTitle(raw || '');
      return String(raw || '').replace(/[\x00-\x1f\x7f<>]/g, '').replace(/\s+/g, ' ').trim().slice(0, 40);
    }

    function syncHostPromptOnline() {
      const online = Boolean(ctx.isHubOnline());
      const protoGuard = ctx && typeof ctx.getProtocolGuard === 'function' ? ctx.getProtocolGuard() : null;
      const protoBlocked = Boolean(protoGuard && protoGuard.mismatch);
      const notice = $('hostProtocolNotice');
      if (notice) {
        if (protoBlocked) {
          notice.textContent = protoGuard.detail || 'Update required before hosting online matches.';
          notice.classList.remove('hidden');
        } else {
          notice.textContent = '';
          notice.classList.add('hidden');
        }
      }
      const btnPublic = $('btnHostPublic');
      if (btnPublic) btnPublic.disabled = !online || protoBlocked;
      const btnPrivate = $('btnHostPrivate');
      if (btnPrivate) btnPrivate.disabled = !online || protoBlocked;
      const btnRatedChallenge = $('btnHostRatedChallenge');
      if (btnRatedChallenge) btnRatedChallenge.disabled = !online || protoBlocked;
    }

    function openHostPrompt(slotNumber) {
      hostPromptSlot = slotNumber || null;
      syncHostPromptOnline();
      const tutBtn = $('btnHostTutorial');
      if (tutBtn) {
        const s = ctx && typeof ctx.getSettings === 'function' ? ctx.getSettings() : null;
        const g = ctx && typeof ctx.getGameSettings === 'function' ? ctx.getGameSettings() : null;
        const hideTut = Boolean(
          (s && s.hideTutorialBanner) || (g && g.hideTutorialBanner)
        );
        tutBtn.disabled = false;
        tutBtn.classList.toggle('hidden', hideTut);
      }
      const titleInput = $('hostRoomTitleInput');
      if (titleInput) titleInput.value = '';
      $('hostPromptOverlay').classList.remove('hidden');
      if (titleInput) setTimeout(() => titleInput.focus(), 40);
    }

    function closeHostPrompt() {
      hostPromptSlot = null;
      $('hostPromptOverlay').classList.add('hidden');
    }

    // ==================== CLOSE WINDOW PROMPT MODAL (PREVIEW 13) ====================
    function openClosePrompt() {
      const overlay = $('closePromptOverlay');
      if (!overlay) return false;
      const mp = $('mapPickerModal');
      if (mp && mp.open && typeof mp.close === 'function') {
        try { mp.close(); } catch (_err) {}
      }
      closePromptOpen = true;
      closePromptBusy = false;
      const chk = $('chkCloseDontAsk');
      if (chk) chk.checked = false;
      for (const id of ['btnClosePromptTray', 'btnClosePromptQuit', 'btnClosePromptCancel', 'btnClosePromptDismiss']) {
        const btn = $(id);
        if (btn) btn.disabled = false;
      }
      overlay.classList.remove('hidden');
      const trayBtn = $('btnClosePromptTray');
      const modal = $('closePromptModal');
      if (trayBtn && typeof trayBtn.focus === 'function') trayBtn.focus();
      else if (modal && typeof modal.focus === 'function') modal.focus();
      return true;
    }

    function closeClosePrompt() {
      closePromptOpen = false;
      closePromptBusy = false;
      const overlay = $('closePromptOverlay');
      if (overlay) overlay.classList.add('hidden');
    }

    async function submitClosePrompt(action) {
      if (closePromptBusy) return;
      const cleanAction = action === 'tray' || action === 'quit' ? action : 'cancel';
      const chk = $('chkCloseDontAsk');
      const remember = cleanAction !== 'cancel' && Boolean(chk && chk.checked);
      closePromptBusy = true;
      for (const id of ['btnClosePromptTray', 'btnClosePromptQuit', 'btnClosePromptCancel', 'btnClosePromptDismiss']) {
        const btn = $(id);
        if (btn) btn.disabled = true;
      }
      closeClosePrompt();
      closePromptBusy = true;

      if (remember) {
        settingsDraft.closeAction = cleanAction;
        if (settingsOpen) syncCloseActionVisual(cleanAction);
        if (ctx && typeof ctx.onCloseActionRemembered === 'function') {
          ctx.onCloseActionRemembered(cleanAction);
        }
      }

      try {
        if (ctx && ctx.platform && typeof ctx.platform.resolveWindowClose === 'function') {
          await ctx.platform.resolveWindowClose({ action: cleanAction, remember });
        }
      } catch (_err) {
        // Non-fatal if main process is already tearing down.
      } finally {
        closePromptBusy = false;
      }
    }

    function wireModalEvents() {
      $('btnCloseSettings').addEventListener('click', () => closeSettingsModal());
      $('btnCancelSettings').addEventListener('click', () => closeSettingsModal());
      $('btnSaveSettings').addEventListener('click', saveSettingsModal);
      if ($('btnSettingsEditName')) {
        $('btnSettingsEditName').addEventListener('click', () => {
          closeSettingsModal();
          if (ctx && typeof ctx.openNameSheet === 'function') ctx.openNameSheet();
        });
      }
      $('btnResetSettings').addEventListener('click', () => {
        if ($('resetConfirmOverlay')) {
          openResetConfirm();
          return;
        }
        settingsDraft = {
          ...ctx.platform.DEFAULT_SETTINGS,
          theme: normalizeThemeId(ctx.platform.DEFAULT_SETTINGS.theme),
          playerName: cleanCustomGuestName(settingsDraft.playerName),
          usernameConfigured: Boolean(cleanCustomGuestName(settingsDraft.playerName)),
        };
        gameSettingsDraft = {
          ...ctx.platform.DEFAULT_GAME_SETTINGS,
          hotkeys: ctx.platform.DEFAULT_GAME_SETTINGS.hotkeys
            ? { ...ctx.platform.DEFAULT_GAME_SETTINGS.hotkeys }
            : undefined,
        };
        previewTheme(settingsDraft.theme);
        populateSettingsForm();
      });
      if ($('btnConfirmResetAll')) {
        $('btnConfirmResetAll').addEventListener('click', () => {
          performMasterResetAll();
        });
      }
      if ($('btnCancelResetAll')) {
        $('btnCancelResetAll').addEventListener('click', closeResetConfirm);
      }
      if ($('btnCloseResetConfirm')) {
        $('btnCloseResetConfirm').addEventListener('click', closeResetConfirm);
      }
      if ($('resetConfirmOverlay')) {
        $('resetConfirmOverlay').addEventListener('click', (ev) => {
          if (ev.target === $('resetConfirmOverlay')) closeResetConfirm();
        });
      }
      if (hotkeysCtrl) {
        hotkeysCtrl.wireEvents();
      }
      $('settingsOverlay').addEventListener('click', (ev) => {
        if (ev.target === $('settingsOverlay')) closeSettingsModal();
      });
      $('settingsNav').querySelectorAll('.s-nav-item').forEach((btn) => {
        btn.addEventListener('click', () => setSettingsTab(btn.dataset.stab || 'appearance'));
      });

      // Audio controls
      $('toggleAudioMute').addEventListener('click', () => {
        gameSettingsDraft.mute = !gameSettingsDraft.mute;
        setSwitchVisual($('toggleAudioMute'), gameSettingsDraft.mute);
      });
      $('sliderMasterVol').addEventListener('input', (ev) => {
        gameSettingsDraft.master = Number(ev.target.value);
        $('valMasterVol').textContent = `${gameSettingsDraft.master}%`;
      });
      $('sliderSoundVol').addEventListener('input', (ev) => {
        gameSettingsDraft.soundVolume = Number(ev.target.value);
        $('valSoundVol').textContent = `${gameSettingsDraft.soundVolume}%`;
      });
      $('sliderMusicVol').addEventListener('input', (ev) => {
        gameSettingsDraft.musicVolume = Number(ev.target.value);
        $('valMusicVol').textContent = `${gameSettingsDraft.musicVolume}%`;
      });
      if ($('sliderWeatherVol')) {
        $('sliderWeatherVol').addEventListener('input', (ev) => {
          gameSettingsDraft.weatherVolume = Number(ev.target.value);
          if ($('valWeatherVol')) $('valWeatherVol').textContent = `${gameSettingsDraft.weatherVolume}%`;
        });
      }
      if ($('sliderCantGoVol')) {
        $('sliderCantGoVol').addEventListener('input', (ev) => {
          gameSettingsDraft.cantGoVolume = Number(ev.target.value);
          $('valCantGoVol').textContent = `${gameSettingsDraft.cantGoVolume}%`;
        });
      }
      if ($('toggleUiAudioMute')) {
        $('toggleUiAudioMute').addEventListener('click', () => {
          settingsDraft.uiAudioMuted = !settingsDraft.uiAudioMuted;
          setSwitchVisual($('toggleUiAudioMute'), settingsDraft.uiAudioMuted);
        });
      }
      function previewPack() {
        const { uiAudioVolume, uiAudioMuted, lobbySoundPack } = settingsDraft;
        if (!uiAudioMuted && uiAudioVolume > 0 && lobbySoundPack !== 'muted') {
          ctx.previewUiAudio?.(uiAudioVolume, lobbySoundPack);
        }
      }
      $('lobbySoundPack')?.addEventListener('change', (ev) => {
        settingsDraft.lobbySoundPack = ev.target.value;
        previewPack();
      });
      $('previewLobbySound')?.addEventListener('click', previewPack);
      if ($('sliderUiAudioVol')) {
        $('sliderUiAudioVol').addEventListener('input', (ev) => {
          const v = Math.max(0, Math.min(100, Math.round(Number(ev.target.value) || 0)));
          settingsDraft.uiAudioVolume = v;
          if ($('valUiAudioVol')) $('valUiAudioVol').textContent = `${v}%`;
        });
        $('sliderUiAudioVol').addEventListener('change', (ev) => {
          const v = Math.max(0, Math.min(100, Math.round(Number(ev.target.value) || 0)));
          settingsDraft.uiAudioVolume = v;
          previewPack();
        });
      }
      if ($('toggleNotifyJoinSound')) {
        $('toggleNotifyJoinSound').addEventListener('click', () => {
          settingsDraft.notifyJoinSound = !settingsDraft.notifyJoinSound;
          setSwitchVisual($('toggleNotifyJoinSound'), settingsDraft.notifyJoinSound);
        });
      }
      if ($('toggleNotifyLeaveSound')) {
        $('toggleNotifyLeaveSound').addEventListener('click', () => {
          settingsDraft.notifyLeaveSound = !settingsDraft.notifyLeaveSound;
          setSwitchVisual($('toggleNotifyLeaveSound'), settingsDraft.notifyLeaveSound);
        });
      }
      if ($('toggleNotifyLobbyChatSound')) {
        $('toggleNotifyLobbyChatSound').addEventListener('click', () => {
          settingsDraft.notifyLobbyChatSound = !settingsDraft.notifyLobbyChatSound;
          setSwitchVisual($('toggleNotifyLobbyChatSound'), settingsDraft.notifyLobbyChatSound);
        });
      }

      // Video controls
      const resetAspectDraftToAuto = () => {
        gameSettingsDraft.aspect = 'auto';
        const aspectEl = $('setAspectRatio');
        if (aspectEl) aspectEl.value = 'auto';
      };
      const aspectSelectEl = $('setAspectRatio');
      if (aspectSelectEl) {
        aspectSelectEl.addEventListener('change', (ev) => {
          const nextAspect = String(ev && ev.target ? ev.target.value : aspectSelectEl.value || '').trim();
          if (nextAspect) gameSettingsDraft.aspect = nextAspect;
        });
      }
      $('setDisplayModeGroup').querySelectorAll('.seg-btn').forEach((btn) => {
        btn.addEventListener('click', () => {
          settingsDraft.displayMode = btn.dataset.value;
          gameSettingsDraft.displayMode = btn.dataset.value;
          gameSettingsDraft.fullscreen = btn.dataset.value !== 'windowed';
          resetAspectDraftToAuto();
          populateSettingsForm();
        });
      });
      const monSelectEl = $('setMonitor');
      if (monSelectEl) {
        monSelectEl.addEventListener('change', (ev) => {
          const nextIdx = Number(ev && ev.target ? ev.target.value : monSelectEl.value) || 0;
          settingsDraft.displayIndex = nextIdx;
          gameSettingsDraft.monitor = nextIdx;
          resetAspectDraftToAuto();
          const knownDisplays = getKnownDisplays();
          const chosenDisplay = knownDisplays.find((d) => Number(d.index) === nextIdx) || knownDisplays[0] || null;
          const resSelect = $('setResolution');
          const curRes = (resSelect && resSelect.value) || gameSettingsDraft.resolution || settingsDraft.resolution || '';
          populateResolutionOptions(chosenDisplay, curRes);
        });
      }
      const resSelectEl = $('setResolution');
      if (resSelectEl) {
        resSelectEl.addEventListener('change', (ev) => {
          const nextRes = String(ev && ev.target ? ev.target.value : resSelectEl.value || '').trim();
          if (ctx.platform && ctx.platform.isElectron) {
            if (nextRes) {
              settingsDraft.resolution = nextRes;
              gameSettingsDraft.resolution = nextRes;
            }
            resetAspectDraftToAuto();
          } else if (nextRes) {
            settingsDraft.webResolution = nextRes;
            gameSettingsDraft.webResolution = nextRes;
          }
        });
      }
      const pointerLockGroup = $('setPointerLockGroup');
      if (pointerLockGroup) {
        pointerLockGroup.querySelectorAll('.seg-btn').forEach((btn) => {
          btn.addEventListener('click', () => {
            settingsDraft.pointerLock = btn.dataset.value === 'off' ? 'off' : 'on';
            syncPointerLockVisual(settingsDraft.pointerLock);
          });
        });
      }
      $('setVideoView')?.querySelectorAll('.seg-btn').forEach((btn) => {
        btn.addEventListener('click', () => showVideoControls(btn.dataset.value === 'advanced'));
      });
      const gfxGroup = $('setGraphicsQualityGroup');
      if (gfxGroup) {
        gfxGroup.querySelectorAll('.seg-btn').forEach((btn) => {
          btn.addEventListener('click', () => {
            updateVideo(btn.dataset.value);
          });
        });
      }
      for (const key of videoKeys) {
        const select = $('video-' + key);
        if (select) select.addEventListener('change', () => updateVideo('custom', key, Number(select.value)));
      }
      const fpsGroup = $('setFpsLimitGroup');
      if (fpsGroup) {
        fpsGroup.querySelectorAll('.seg-btn').forEach((btn) => {
          btn.addEventListener('click', () => {
            const val = btn.dataset.value || 'unlimited';
            gameSettingsDraft.fpsLimit = val;
            settingsDraft.fpsLimit = val;
            populateSettingsForm();
          });
        });
      }
      const toggleMapZoom = $('toggleMapZoom');
      if (toggleMapZoom) {
        toggleMapZoom.addEventListener('click', () => {
          gameSettingsDraft.zoomEnabled = !(gameSettingsDraft.zoomEnabled !== false);
          settingsDraft.zoomEnabled = gameSettingsDraft.zoomEnabled;
          setSwitchVisual(toggleMapZoom, gameSettingsDraft.zoomEnabled);
        });
      }
      $('toggleShowFps').addEventListener('click', () => {
        gameSettingsDraft.showFps = !gameSettingsDraft.showFps;
        settingsDraft.showFps = gameSettingsDraft.showFps;
        setSwitchVisual($('toggleShowFps'), gameSettingsDraft.showFps);
      });
      $('toggleShowPing').addEventListener('click', () => {
        gameSettingsDraft.showPing = !gameSettingsDraft.showPing;
        settingsDraft.showPing = gameSettingsDraft.showPing;
        setSwitchVisual($('toggleShowPing'), gameSettingsDraft.showPing);
      });
      $('toggleAutoMinimize').addEventListener('click', () => {
        settingsDraft.autoMinimizeOnLaunch = !(settingsDraft.autoMinimizeOnLaunch !== false);
        setSwitchVisual($('toggleAutoMinimize'), settingsDraft.autoMinimizeOnLaunch);
      });
      $('toggleInlineViewer')?.addEventListener('click', () => {
        settingsDraft.inlineViewer = !settingsDraft.inlineViewer;
        setSwitchVisual($('toggleInlineViewer'), settingsDraft.inlineViewer);
      });
      const toggleLaunchAtLogin = $('toggleLaunchAtLogin');
      if (toggleLaunchAtLogin) {
        toggleLaunchAtLogin.addEventListener('click', () => {
          settingsDraft.launchAtLogin = !Boolean(settingsDraft.launchAtLogin);
          syncLaunchAtLoginVisual(settingsDraft.launchAtLogin);
        });
      }
      const closeActionGroup = $('setCloseActionGroup');
      if (closeActionGroup) {
        closeActionGroup.querySelectorAll('.seg-close-btn').forEach((btn) => {
          btn.addEventListener('click', () => {
            settingsDraft.closeAction = normalizeCloseAction(btn.dataset.value);
            syncCloseActionVisual(settingsDraft.closeAction);
          });
        });
      }
      syncCloseActionVisual(settingsDraft.closeAction);
      syncLaunchAtLoginVisual(Boolean(settingsDraft.launchAtLogin));

      // Gameplay controls
      $('sliderScrollSpeed').addEventListener('input', (ev) => {
        gameSettingsDraft.scrollSpeed = Number(ev.target.value);
        $('valScrollSpeed').textContent = String(gameSettingsDraft.scrollSpeed);
      });
      $('sliderCursorSize').addEventListener('input', (ev) => {
        gameSettingsDraft.cursorSize = Number(ev.target.value);
        $('valCursorSize').textContent = `${cursorSizeToPx(gameSettingsDraft.cursorSize)} px`;
      });
      $('toggleHealthChanges').addEventListener('click', () => {
        gameSettingsDraft.healthChanges = !gameSettingsDraft.healthChanges;
        setSwitchVisual($('toggleHealthChanges'), gameSettingsDraft.healthChanges);
      });
      const toggleAutoPotgBtn = $('toggleAutoPlayPotg');
      if (toggleAutoPotgBtn) {
        toggleAutoPotgBtn.addEventListener('click', () => {
          gameSettingsDraft.autoPlayPotg = gameSettingsDraft.autoPlayPotg === false;
          setSwitchVisual(toggleAutoPotgBtn, gameSettingsDraft.autoPlayPotg);
        });
      }
      const toggleAttackAlertsBtn = $('toggleAttackAlerts');
      if (toggleAttackAlertsBtn) {
        toggleAttackAlertsBtn.addEventListener('click', () => {
          gameSettingsDraft.attackAlerts = gameSettingsDraft.attackAlerts === false;
          setSwitchVisual(toggleAttackAlertsBtn, gameSettingsDraft.attackAlerts);
        });
      }
      const antHealthEl = $('setAntHealth');
      if (antHealthEl) {
        antHealthEl.addEventListener('change', (ev) => {
          const val = String(ev && ev.target ? ev.target.value : antHealthEl.value || '').trim();
          if (val) gameSettingsDraft.antHealth = val;
        });
      }
      const healthStyleEl = $('setHealthStyle');
      if (healthStyleEl) {
        healthStyleEl.addEventListener('change', (ev) => {
          const val = String(ev && ev.target ? ev.target.value : healthStyleEl.value || '').trim();
          if (val) gameSettingsDraft.antHealthStyle = val;
        });
      }
      const chatFilterGroup = $('setChatFilterGroup');
      if (chatFilterGroup) {
        chatFilterGroup.querySelectorAll('.seg-btn').forEach((btn) => {
          btn.addEventListener('click', () => {
            gameSettingsDraft.chatFilter = normalizeChatFilter(btn.dataset.value);
            syncChatFilterVisual(gameSettingsDraft.chatFilter);
          });
        });
      }
      const inputDevEl = $('setInputDevice');
      if (inputDevEl) {
        inputDevEl.addEventListener('change', (ev) => {
          const raw = ev && ev.target ? ev.target.value : inputDevEl.value;
          gameSettingsDraft.inputDevice = normalizeInputDevice(raw);
          syncInputDeviceSelect(gameSettingsDraft.inputDevice);
          syncGamepadStatusBadge();
        });
      }
      const gpDzEl = $('sliderGamepadDeadzone');
      if (gpDzEl) {
        gpDzEl.addEventListener('input', (ev) => {
          gameSettingsDraft.gamepadDeadzone = Math.max(5, Math.min(45, Math.round(Number(ev.target.value) || 15)));
          if ($('valGamepadDeadzone')) $('valGamepadDeadzone').textContent = `${gameSettingsDraft.gamepadDeadzone}%`;
          syncGamepadGlyphsVisual(gameSettingsDraft.gamepadGlyphs);
        });
      }
      const gpSensEl = $('sliderGamepadSensitivity');
      if (gpSensEl) {
        gpSensEl.addEventListener('input', (ev) => {
          gameSettingsDraft.gamepadSensitivity = Math.max(10, Math.min(100, Math.round(Number(ev.target.value) || 50)));
          if ($('valGamepadSensitivity')) $('valGamepadSensitivity').textContent = String(gameSettingsDraft.gamepadSensitivity);
          syncGamepadGlyphsVisual(gameSettingsDraft.gamepadGlyphs);
        });
      }
      const gpGlyphsGroup = $('setGamepadGlyphsGroup');
      if (gpGlyphsGroup) {
        gpGlyphsGroup.querySelectorAll('.seg-btn').forEach((btn) => {
          btn.addEventListener('click', () => {
            gameSettingsDraft.gamepadGlyphs = normalizeGamepadGlyphs(btn.dataset.value);
            syncGamepadGlyphsVisual(gameSettingsDraft.gamepadGlyphs);
          });
        });
      }
      if (typeof root.addEventListener === 'function') {
        root.addEventListener('ants-gamepad-status', (ev) => {
          const detail = ev && ev.detail ? ev.detail : null;
          if (settingsOpen && detail && Array.isArray(detail.availableDevices)) {
            const sel = $('setInputDevice');
            if (sel) {
              const curVal = normalizeInputDevice(gameSettingsDraft.inputDevice);
              const existingVals = Array.from(sel.options || []).map((o) => o.value).join('\n');
              const expectedVals = ['kbm', 'auto', ...detail.availableDevices.map((d) => `device:${d}`)];
              if (curVal.startsWith('device:') && !expectedVals.includes(curVal)) expectedVals.push(curVal);
              if (existingVals !== expectedVals.join('\n')) {
                syncInputDeviceSelect(curVal, detail);
              }
            }
          }
          syncGamepadStatusBadge(detail);
        });
      }
      const toggleTutorialBanner = $('toggleShowTutorialBanner');
      if (toggleTutorialBanner) {
        toggleTutorialBanner.addEventListener('click', () => {
          const nextHidden = !Boolean(settingsDraft.hideTutorialBanner);
          settingsDraft.hideTutorialBanner = nextHidden;
          gameSettingsDraft.hideTutorialBanner = nextHidden;
          setSwitchVisual(toggleTutorialBanner, !nextHidden);
        });
      }
      $('toggleInGameChat').addEventListener('click', () => {
        gameSettingsDraft.chat = !gameSettingsDraft.chat;
        setSwitchVisual($('toggleInGameChat'), gameSettingsDraft.chat);
      });

      // First-load guest welcome card (Preview 10)
      const gwDiscordBtn = $('btnGuestWelcomeDiscord');
      if (gwDiscordBtn) {
        gwDiscordBtn.addEventListener('click', async () => {
          if (guestWelcomeDiscordBusy) return;
          guestWelcomeDiscordBusy = true;
          gwDiscordBtn.disabled = true;
          try {
            // Do NOT mark ants.guestwelcome on click alone — only once signed in,
            // so a cancelled OAuth attempt continues to offer the welcome card.
            const ok = ctx && typeof ctx.triggerDiscordLogin === 'function'
              ? await ctx.triggerDiscordLogin()
              : false;
            if (ok) {
              onSignedIn();
            }
          } finally {
            guestWelcomeDiscordBusy = false;
            gwDiscordBtn.disabled = false;
          }
        });
      }

      const gwSetNameBtn = $('btnGuestWelcomeSetName');
      if (gwSetNameBtn) {
        gwSetNameBtn.addEventListener('click', () => {
          closeGuestWelcome({ markSeen: true, restoreFocus: false });
          if (ctx && typeof ctx.openNameSheet === 'function') ctx.openNameSheet({ firstTime: true });
        });
      }

      const gwTutorialBtn = $('btnGuestWelcomeTutorial');
      if (gwTutorialBtn) {
        gwTutorialBtn.addEventListener('click', () => {
          closeGuestWelcome({ markSeen: true, restoreFocus: false });
          if (ctx && typeof ctx.launchTutorial === 'function') ctx.launchTutorial();
        });
      }

      const gwContinueBtn = $('btnGuestWelcomeContinue');
      if (gwContinueBtn) {
        gwContinueBtn.addEventListener('click', () => {
          closeGuestWelcome({ markSeen: true, restoreFocus: true });
        });
      }

      const gwOverlay = $('guestWelcomeOverlay');
      if (gwOverlay) {
        gwOverlay.addEventListener('click', (ev) => {
          if (ev.target === gwOverlay) {
            closeGuestWelcome({ markSeen: true, restoreFocus: true });
          }
        });
      }

      // Host game prompt modal
      $('btnCloseHostPrompt').addEventListener('click', closeHostPrompt);
      $('hostPromptOverlay').addEventListener('click', (ev) => {
        if (ev.target === $('hostPromptOverlay')) closeHostPrompt();
      });
      $('btnHostPublic').addEventListener('click', () => {
        const slot = hostPromptSlot;
        const titleInput = $('hostRoomTitleInput');
        const title = sanitizeHostRoomTitle(titleInput ? titleInput.value : '');
        closeHostPrompt();
        ctx.openUnifiedLobby({ visibility: 'public', slotNumber: slot, title });
      });
      $('btnHostPrivate').addEventListener('click', () => {
        const slot = hostPromptSlot;
        const titleInput = $('hostRoomTitleInput');
        const title = sanitizeHostRoomTitle(titleInput ? titleInput.value : '');
        closeHostPrompt();
        ctx.openUnifiedLobby({ visibility: 'invite', slotNumber: slot, title });
      });
      const hostChallengeBtn = $('btnHostRatedChallenge');
      if (hostChallengeBtn) {
        hostChallengeBtn.addEventListener('click', () => {
          const slot = hostPromptSlot;
          closeHostPrompt();
          if (ctx && typeof ctx.launchBotChallenge === 'function') ctx.launchBotChallenge({ slotNumber: slot });
        });
      }
      const hostTutorialBtn = $('btnHostTutorial');
      if (hostTutorialBtn) {
        hostTutorialBtn.addEventListener('click', () => {
          closeHostPrompt();
          if (ctx && typeof ctx.launchTutorial === 'function') ctx.launchTutorial();
        });
      }

      // Close window prompt modal (Preview 13)
      const btnCloseTray = $('btnClosePromptTray');
      if (btnCloseTray) {
        btnCloseTray.addEventListener('click', () => {
          submitClosePrompt('tray');
        });
      }
      const btnCloseQuit = $('btnClosePromptQuit');
      if (btnCloseQuit) {
        btnCloseQuit.addEventListener('click', () => {
          submitClosePrompt('quit');
        });
      }
      const btnCloseCancel = $('btnClosePromptCancel');
      if (btnCloseCancel) {
        btnCloseCancel.addEventListener('click', () => {
          submitClosePrompt('cancel');
        });
      }
      const btnCloseDismiss = $('btnClosePromptDismiss');
      if (btnCloseDismiss) {
        btnCloseDismiss.addEventListener('click', () => {
          submitClosePrompt('cancel');
        });
      }
      const closeOverlay = $('closePromptOverlay');
      if (closeOverlay) {
        closeOverlay.addEventListener('click', (ev) => {
          if (ev.target === closeOverlay) {
            submitClosePrompt('cancel');
          }
        });
      }

      window.addEventListener('mousedown', (ev) => {
        if (settingsOpen && hotkeysCtrl && hotkeysCtrl.isCapturing() && typeof hotkeysCtrl.handleMouseDown === 'function') {
          hotkeysCtrl.handleMouseDown(ev);
        }
      }, true);
      window.addEventListener('auxclick', (ev) => {
        if (settingsOpen && hotkeysCtrl && hotkeysCtrl.isCapturing()) {
          const btn = ev && typeof ev.button === 'number' ? ev.button : -1;
          if (btn === 1 || btn === 3 || btn === 4) {
            if (typeof ev.preventDefault === 'function') ev.preventDefault();
            if (typeof ev.stopPropagation === 'function') ev.stopPropagation();
          }
        }
      }, true);

      window.addEventListener('keydown', (ev) => {
        if (settingsOpen && hotkeysCtrl && hotkeysCtrl.isCapturing()) {
          if (hotkeysCtrl.handleKeyDown(ev)) return;
        }
        if (ev.key === 'Escape') {
          if (resetConfirmOpen) {
            if (typeof ev.preventDefault === 'function') ev.preventDefault();
            if (typeof ev.stopImmediatePropagation === 'function') ev.stopImmediatePropagation();
            closeResetConfirm();
            return;
          }
          if (closePromptOpen) {
            if (typeof ev.preventDefault === 'function') ev.preventDefault();
            if (typeof ev.stopImmediatePropagation === 'function') ev.stopImmediatePropagation();
            submitClosePrompt('cancel');
            return;
          }
          if (settingsOpen) {
            closeSettingsModal();
          } else if (guestWelcomeOpen) {
            if (typeof ev.preventDefault === 'function') ev.preventDefault();
            closeGuestWelcome({ markSeen: true, restoreFocus: true });
          } else if ($('hostPromptOverlay') && !$('hostPromptOverlay').classList.contains('hidden')) {
            closeHostPrompt();
          }
          return;
        }
        if (ev.key === 'Tab' && closePromptOpen) {
          const focusables = [
            'btnClosePromptDismiss',
            'chkCloseDontAsk',
            'btnClosePromptTray',
            'btnClosePromptQuit',
            'btnClosePromptCancel',
          ]
            .map((id) => $(id))
            .filter((node) => node && !node.disabled);
          if (!focusables.length) return;
          const active = document.activeElement;
          const first = focusables[0];
          const last = focusables[focusables.length - 1];
          if (ev.shiftKey) {
            if (!active || active === first || active === $('closePromptModal')) {
              if (typeof ev.preventDefault === 'function') ev.preventDefault();
              if (typeof last.focus === 'function') last.focus();
            }
          } else if (active === last) {
            if (typeof ev.preventDefault === 'function') ev.preventDefault();
            if (typeof first.focus === 'function') first.focus();
          }
          return;
        }
        if (ev.key === 'Tab' && guestWelcomeOpen) {
          const focusables = ['btnGuestWelcomeDiscord', 'btnGuestWelcomeSetName', 'btnGuestWelcomeTutorial', 'btnGuestWelcomeContinue']
            .map((id) => $(id))
            .filter((node) => node && !node.disabled);
          if (!focusables.length) return;
          const active = document.activeElement;
          const first = focusables[0];
          const last = focusables[focusables.length - 1];
          if (ev.shiftKey) {
            if (!active || active === first || active === $('guestWelcomeModal')) {
              if (typeof ev.preventDefault === 'function') ev.preventDefault();
              if (typeof last.focus === 'function') last.focus();
            }
          } else if (active === last) {
            if (typeof ev.preventDefault === 'function') ev.preventDefault();
            if (typeof first.focus === 'function') first.focus();
          }
        }
      });
    }

    return {
      wireModalEvents,
      openSettingsModal,
      closeSettingsModal,
      setSettingsTab,
      refreshProfileCard,
      openGuestWelcome,
      closeGuestWelcome,
      maybeShowGuestWelcome,
      markGuestWelcomeSeen,
      onSignedIn,
      isGuestWelcomeOpen: () => guestWelcomeOpen,
      isSettingsOpen: () => settingsOpen,
      openHostPrompt,
      closeHostPrompt,
      syncHostPromptOnline,
      openClosePrompt,
      closeClosePrompt,
      submitClosePrompt,
      isClosePromptOpen: () => closePromptOpen,
      openResetConfirm,
      closeResetConfirm,
      performMasterResetAll,
      isResetConfirmOpen: () => resetConfirmOpen,
      getHotkeysController: () => hotkeysCtrl,
    };
  }

  root.AntsModals = { createModalsController, buildResolutionOptions, buildWebResolutionOptions };
})(window);
