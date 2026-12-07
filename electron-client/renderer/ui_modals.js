(function (root) {
  'use strict';

  const $ = (id) => document.getElementById(id);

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
    let savedThemeBeforeOpen = null;
    let hostPromptSlot = null;

    function setSettingsTab(tab) {
      const valid = ['appearance', 'audio', 'video', 'interface', 'gameplay', 'account', 'credits'];
      settingsTab = valid.includes(tab) ? tab : 'appearance';
      $('settingsNav').querySelectorAll('.s-nav-item').forEach((btn) => {
        btn.classList.toggle('active', btn.dataset.stab === settingsTab);
      });
      $('stabAppearance').classList.toggle('hidden', settingsTab !== 'appearance');
      $('stabAudio').classList.toggle('hidden', settingsTab !== 'audio');
      $('stabVideo').classList.toggle('hidden', settingsTab !== 'video');
      if ($('stabInterface')) $('stabInterface').classList.toggle('hidden', settingsTab !== 'interface');
      $('stabGameplay').classList.toggle('hidden', settingsTab !== 'gameplay');
      $('stabAccount').classList.toggle('hidden', settingsTab !== 'account');
      $('stabCredits').classList.toggle('hidden', settingsTab !== 'credits');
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
      if ($('sliderCantGoVol')) {
        const cantGo = g.cantGoVolume !== undefined ? g.cantGoVolume : 50;
        $('sliderCantGoVol').value = String(cantGo);
        $('valCantGoVol').textContent = `${cantGo}%`;
      }

      // Video
      const validModes = ['windowed', 'borderless', 'fullscreen'];
      const rawMode = String(s.displayMode || g.displayMode || (g.fullscreen === false ? 'windowed' : 'borderless')).toLowerCase();
      const dispMode = validModes.includes(rawMode) ? rawMode : 'borderless';
      $('setDisplayModeGroup').querySelectorAll('.seg-btn').forEach((b) => {
        b.classList.toggle('active', b.dataset.value === dispMode);
      });
      const resSelect = $('setResolution');
      resSelect.value = g.resolution || s.resolution || '1920x1080';
      resSelect.disabled = dispMode === 'borderless';
      if ($('lblResolution')) {
        $('lblResolution').textContent = dispMode === 'borderless' ? 'Resolution (Native in Borderless)' : 'Resolution';
      }
      $('setAspectRatio').value = g.aspect || '16:9';

      const monSelect = $('setMonitor');
      clearNode(monSelect);
      const info = ctx.getPlatformInfo();
      const displays = info && Array.isArray(info.displays) && info.displays.length
        ? info.displays
        : [{ index: 0, label: 'Display 1', width: 1920, height: 1080, primary: true }];
      for (const disp of displays) {
        const opt = el('option', '', `${disp.label || `Display ${disp.index + 1}`} (${disp.width}\u00d7${disp.height}${disp.primary ? ' \u00b7 Primary' : ''})`);
        opt.value = String(disp.index);
        if (Number(s.displayIndex) === disp.index) opt.selected = true;
        monSelect.appendChild(opt);
      }

      const gfxQuality = String(
        g.graphicsQuality || s.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality || 'high'
      ).toLowerCase();
      const gfxGroup = $('setGraphicsQualityGroup');
      if (gfxGroup) {
        gfxGroup.querySelectorAll('.seg-btn').forEach((b) => {
          b.classList.toggle('active', b.dataset.value === gfxQuality);
        });
      }
      setSwitchVisual($('toggleShadows'), g.shadows !== false);

      setSwitchVisual($('toggleShowFps'), Boolean(g.showFps));
      setSwitchVisual($('toggleShowPing'), Boolean(g.showPing));
      setSwitchVisual($('toggleAutoMinimize'), s.autoMinimizeOnLaunch !== false);

      // Gameplay & Controls
      $('sliderScrollSpeed').value = String(g.scrollSpeed);
      $('valScrollSpeed').textContent = String(g.scrollSpeed);
      $('sliderCursorSize').value = String(g.cursorSize);
      $('valCursorSize').textContent = `${cursorSizeToPx(g.cursorSize)} px`;
      setSwitchVisual($('toggleMapZoom'), g.zoomEnabled !== false);
      $('setAntHealth').value = g.antHealth || 'hurt';
      $('setHealthStyle').value = g.antHealthStyle || 'bar';
      setSwitchVisual($('toggleHealthChanges'), g.healthChanges !== false);
      syncChatFilterVisual(
        g.chatFilter !== undefined ? g.chatFilter : ctx.platform.DEFAULT_GAME_SETTINGS.chatFilter
      );
      setSwitchVisual($('toggleInGameChat'), g.chat !== false);

      // Profile & Updates
      $('setPlayerName').value = s.playerName || '';
      $('settingsAppVersion').textContent = `v${(info && info.appVersion) || ctx.platform.APP_VERSION || '0.24.3'}`;
    }

    async function openSettingsModal(initialTab) {
      settingsOpen = true;
      const currentSettings = ctx.getSettings();
      savedThemeBeforeOpen = normalizeThemeId(currentSettings.theme);
      settingsDraft = { ...currentSettings, theme: savedThemeBeforeOpen };
      try {
        const loadedGame = await ctx.platform.loadGameSettings();
        gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS, ...(loadedGame || {}) };
      } catch (_err) {
        gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS };
      }
      gameSettingsDraft.chatFilter = normalizeChatFilter(gameSettingsDraft.chatFilter);
      // Keep display mode & resolution aligned with settings.ini.
      const loadedMode = String(gameSettingsDraft.displayMode || (gameSettingsDraft.fullscreen === false ? 'windowed' : 'borderless')).toLowerCase();
      settingsDraft.displayMode = ['windowed', 'borderless', 'fullscreen'].includes(loadedMode) ? loadedMode : 'borderless';
      if (gameSettingsDraft.resolution) {
        settingsDraft.resolution = gameSettingsDraft.resolution;
      }
      settingsDraft.graphicsQuality = gameSettingsDraft.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality;
      settingsDraft.shadows = gameSettingsDraft.shadows !== false;
      settingsDraft.zoomEnabled = gameSettingsDraft.zoomEnabled !== false;
      settingsDraft.showFps = Boolean(gameSettingsDraft.showFps);
      settingsDraft.showPing = Boolean(gameSettingsDraft.showPing);

      setSettingsTab(initialTab || 'appearance');
      populateSettingsForm();
      $('settingsOverlay').classList.remove('hidden');
      const settingsTrigger = $('btnOpenSettings') || $('profilePill');
      if (settingsTrigger) settingsTrigger.classList.add('active');
    }

    function closeSettingsModal(opts) {
      const keepTheme = Boolean(opts && opts.keepTheme);
      if (!keepTheme && savedThemeBeforeOpen) {
        previewTheme(savedThemeBeforeOpen);
      }
      savedThemeBeforeOpen = null;
      settingsOpen = false;
      $('settingsOverlay').classList.add('hidden');
      if ($('btnOpenSettings')) $('btnOpenSettings').classList.remove('active');
      if ($('profilePill')) $('profilePill').classList.remove('active');
    }

    async function saveSettingsModal() {
      const playerName = $('setPlayerName').value.trim() || 'Player';
      const dispMode = ['windowed', 'borderless', 'fullscreen'].includes(String(settingsDraft.displayMode || '').toLowerCase())
        ? String(settingsDraft.displayMode).toLowerCase()
        : 'borderless';
      const isFullscreen = dispMode !== 'windowed';
      const chosenTheme = normalizeThemeId(settingsDraft.theme);
      const chosenRes = $('setResolution').value;

      const gamePatch = {
        master: Number($('sliderMasterVol').value),
        mute: Boolean(gameSettingsDraft.mute),
        soundVolume: Number($('sliderSoundVol').value),
        musicVolume: Number($('sliderMusicVol').value),
        cantGoVolume: $('sliderCantGoVol') ? Number($('sliderCantGoVol').value) : 50,
        displayMode: dispMode,
        resolution: chosenRes,
        fullscreen: isFullscreen,
        aspect: $('setAspectRatio').value,
        graphicsQuality: gameSettingsDraft.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality,
        shadows: gameSettingsDraft.shadows !== false,
        zoomEnabled: gameSettingsDraft.zoomEnabled !== false,
        showFps: Boolean(gameSettingsDraft.showFps),
        showPing: Boolean(gameSettingsDraft.showPing),
        scrollSpeed: Number($('sliderScrollSpeed').value),
        cursorSize: Number($('sliderCursorSize').value),
        antHealth: $('setAntHealth').value,
        antHealthStyle: $('setHealthStyle').value,
        healthChanges: Boolean(gameSettingsDraft.healthChanges),
        chatFilter: normalizeChatFilter(gameSettingsDraft.chatFilter),
        chat: Boolean(gameSettingsDraft.chat),
        name: playerName,
      };

      const clientPatch = {
        ...settingsDraft,
        theme: chosenTheme,
        displayMode: dispMode,
        resolution: chosenRes,
        displayIndex: Number($('setMonitor').value) || 0,
        graphicsQuality: gameSettingsDraft.graphicsQuality || ctx.platform.DEFAULT_GAME_SETTINGS.graphicsQuality,
        shadows: gameSettingsDraft.shadows !== false,
        zoomEnabled: gameSettingsDraft.zoomEnabled !== false,
        showFps: Boolean(gameSettingsDraft.showFps),
        showPing: Boolean(gameSettingsDraft.showPing),
        playerName,
        usernameConfigured: true,
      };

      await ctx.platform.saveGameSettings(gamePatch);
      const saved = await ctx.platform.saveSettings(clientPatch);
      previewTheme(chosenTheme);
      ctx.onSettingsSaved(saved || clientPatch);
      closeSettingsModal({ keepTheme: true });
      ctx.showToast('Settings saved.');
    }

    // ==================== FIRST-TIME USERNAME MODAL ====================
    function openUsernameModal() {
      $('firstUsernameInput').value = '';
      $('usernameOverlay').classList.remove('hidden');
      setTimeout(() => $('firstUsernameInput').focus(), 40);
    }

    function closeUsernameModal() {
      $('usernameOverlay').classList.add('hidden');
    }

    function maybePromptFirstUsername() {
      const s = ctx.getSettings();
      if (ctx.isDiscordSignedIn()) return;
      const name = String(s.playerName || '').trim();
      if (!s.usernameConfigured && (!name || name.toLowerCase() === 'player')) {
        openUsernameModal();
      }
    }

    // ==================== HOST GAME PROMPT MODAL ====================
    function sanitizeHostRoomTitle(raw) {
      const nl = window.AntsNameLetters;
      if (nl && typeof nl.sanitizeRoomTitle === 'function') return nl.sanitizeRoomTitle(raw || '');
      return String(raw || '').replace(/[\x00-\x1f\x7f<>]/g, '').replace(/\s+/g, ' ').trim().slice(0, 40);
    }

    function openHostPrompt(slotNumber) {
      hostPromptSlot = slotNumber || null;
      const online = ctx.isHubOnline();
      $('btnHostPublic').disabled = !online;
      $('btnHostPrivate').disabled = !online;
      const titleInput = $('hostRoomTitleInput');
      if (titleInput) titleInput.value = '';
      $('hostPromptOverlay').classList.remove('hidden');
      if (titleInput) setTimeout(() => titleInput.focus(), 40);
    }

    function closeHostPrompt() {
      hostPromptSlot = null;
      $('hostPromptOverlay').classList.add('hidden');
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
        settingsDraft = {
          ...ctx.platform.DEFAULT_SETTINGS,
          theme: normalizeThemeId(ctx.platform.DEFAULT_SETTINGS.theme),
          playerName: settingsDraft.playerName || 'Player',
          usernameConfigured: true,
        };
        gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS };
        previewTheme(settingsDraft.theme);
        populateSettingsForm();
      });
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
      if ($('sliderCantGoVol')) {
        $('sliderCantGoVol').addEventListener('input', (ev) => {
          gameSettingsDraft.cantGoVolume = Number(ev.target.value);
          $('valCantGoVol').textContent = `${gameSettingsDraft.cantGoVolume}%`;
        });
      }

      // Video controls
      $('setDisplayModeGroup').querySelectorAll('.seg-btn').forEach((btn) => {
        btn.addEventListener('click', () => {
          settingsDraft.displayMode = btn.dataset.value;
          gameSettingsDraft.displayMode = btn.dataset.value;
          gameSettingsDraft.fullscreen = btn.dataset.value !== 'windowed';
          populateSettingsForm();
        });
      });
      const gfxGroup = $('setGraphicsQualityGroup');
      if (gfxGroup) {
        gfxGroup.querySelectorAll('.seg-btn').forEach((btn) => {
          btn.addEventListener('click', () => {
            const val = btn.dataset.value;
            gameSettingsDraft.graphicsQuality = val;
            settingsDraft.graphicsQuality = val;
            populateSettingsForm();
          });
        });
      }
      const toggleShadows = $('toggleShadows');
      if (toggleShadows) {
        toggleShadows.addEventListener('click', () => {
          gameSettingsDraft.shadows = !(gameSettingsDraft.shadows !== false);
          settingsDraft.shadows = gameSettingsDraft.shadows;
          setSwitchVisual(toggleShadows, gameSettingsDraft.shadows);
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
      const chatFilterGroup = $('setChatFilterGroup');
      if (chatFilterGroup) {
        chatFilterGroup.querySelectorAll('.seg-btn').forEach((btn) => {
          btn.addEventListener('click', () => {
            gameSettingsDraft.chatFilter = normalizeChatFilter(btn.dataset.value);
            syncChatFilterVisual(gameSettingsDraft.chatFilter);
          });
        });
      }
      $('toggleInGameChat').addEventListener('click', () => {
        gameSettingsDraft.chat = !gameSettingsDraft.chat;
        setSwitchVisual($('toggleInGameChat'), gameSettingsDraft.chat);
      });

      // First-time username modal
      $('firstUsernameForm').addEventListener('submit', async (ev) => {
        ev.preventDefault();
        const name = $('firstUsernameInput').value.trim();
        if (!name) {
          ctx.showToast('Please enter a username to continue.', true);
          $('firstUsernameInput').focus();
          return;
        }
        const saved = await ctx.platform.saveSettings({ playerName: name, usernameConfigured: true });
        await ctx.platform.saveGameSettings({ name });
        ctx.onSettingsSaved(saved || { ...ctx.getSettings(), playerName: name, usernameConfigured: true });
        closeUsernameModal();
        ctx.showToast(`Welcome, ${name}!`);
      });

      $('btnFirstDiscordLogin').addEventListener('click', async () => {
        const ok = await ctx.triggerDiscordLogin();
        if (ok) {
          await ctx.platform.saveSettings({ usernameConfigured: true });
          closeUsernameModal();
        }
      });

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

      window.addEventListener('keydown', (ev) => {
        if (ev.key === 'Escape') {
          if (settingsOpen) closeSettingsModal();
          else if (!$('hostPromptOverlay').classList.contains('hidden')) closeHostPrompt();
        }
      });
    }

    return {
      wireModalEvents,
      openSettingsModal,
      closeSettingsModal,
      setSettingsTab,
      openUsernameModal,
      closeUsernameModal,
      maybePromptFirstUsername,
      openHostPrompt,
      closeHostPrompt,
    };
  }

  root.AntsModals = { createModalsController };
})(window);
