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
    return Math.round(32 + (v / 99) * 64);
  }

  function createModalsController(ctx) {
    let settingsOpen = false;
    let settingsTab = 'audio';
    let settingsDraft = { ...ctx.platform.DEFAULT_SETTINGS };
    let gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS };
    let hostPromptSlot = null;

    function setSettingsTab(tab) {
      const valid = ['audio', 'video', 'gameplay', 'account', 'credits'];
      settingsTab = valid.includes(tab) ? tab : 'audio';
      $('settingsNav').querySelectorAll('.s-nav-item').forEach((btn) => {
        btn.classList.toggle('active', btn.dataset.stab === settingsTab);
      });
      $('stabAudio').classList.toggle('hidden', settingsTab !== 'audio');
      $('stabVideo').classList.toggle('hidden', settingsTab !== 'video');
      $('stabGameplay').classList.toggle('hidden', settingsTab !== 'gameplay');
      $('stabAccount').classList.toggle('hidden', settingsTab !== 'account');
      $('stabCredits').classList.toggle('hidden', settingsTab !== 'credits');
    }

    function populateSettingsForm() {
      const s = settingsDraft;
      const g = gameSettingsDraft;

      // Audio
      setSwitchVisual($('toggleAudioMute'), Boolean(g.mute));
      $('sliderMasterVol').value = String(g.master);
      $('valMasterVol').textContent = `${g.master}%`;
      $('sliderSoundVol').value = String(g.soundVolume);
      $('valSoundVol').textContent = `${g.soundVolume}%`;
      $('sliderMusicVol').value = String(g.musicVolume);
      $('valMusicVol').textContent = `${g.musicVolume}%`;

      // Video
      const dispMode = g.fullscreen === false ? 'windowed' : (s.displayMode || 'fullscreen');
      $('setDisplayModeGroup').querySelectorAll('.seg-btn').forEach((b) => {
        b.classList.toggle('active', b.dataset.value === dispMode);
      });
      $('setResolution').value = s.resolution || '1920x1080';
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

      setSwitchVisual($('toggleShowFps'), Boolean(g.showFps));
      setSwitchVisual($('toggleShowPing'), Boolean(g.showPing));
      setSwitchVisual($('toggleAutoMinimize'), s.autoMinimizeOnLaunch !== false);

      // Gameplay & Controls
      $('sliderScrollSpeed').value = String(g.scrollSpeed);
      $('valScrollSpeed').textContent = String(g.scrollSpeed);
      $('sliderCursorSize').value = String(g.cursorSize);
      $('valCursorSize').textContent = `${cursorSizeToPx(g.cursorSize)} px`;
      $('setAntHealth').value = g.antHealth || 'hurt';
      $('setHealthStyle').value = g.antHealthStyle || 'bar';
      setSwitchVisual($('toggleHealthChanges'), g.healthChanges !== false);
      setSwitchVisual($('toggleInGameChat'), g.chat !== false);
      setSwitchVisual($('toggleQuickHelp'), g.quickHelp !== false);

      // Profile & Updates
      $('setPlayerName').value = s.playerName || '';
      $('settingsAppVersion').textContent = `v${(info && info.appVersion) || '0.1.0'}`;
    }

    async function openSettingsModal(initialTab) {
      settingsOpen = true;
      settingsDraft = { ...ctx.getSettings() };
      try {
        const loadedGame = await ctx.platform.loadGameSettings();
        gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS, ...(loadedGame || {}) };
      } catch (_err) {
        gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS };
      }
      // Keep display mode aligned with settings.ini fullscreen key.
      settingsDraft.displayMode = gameSettingsDraft.fullscreen === false ? 'windowed' : 'fullscreen';
      settingsDraft.showFps = Boolean(gameSettingsDraft.showFps);
      settingsDraft.showPing = Boolean(gameSettingsDraft.showPing);

      if (initialTab) setSettingsTab(initialTab);
      populateSettingsForm();
      $('settingsOverlay').classList.remove('hidden');
      $('profilePill').classList.add('active');
    }

    function closeSettingsModal() {
      settingsOpen = false;
      $('settingsOverlay').classList.add('hidden');
      $('profilePill').classList.remove('active');
    }

    async function saveSettingsModal() {
      const playerName = $('setPlayerName').value.trim() || 'Player';
      const isFullscreen = settingsDraft.displayMode !== 'windowed';

      const gamePatch = {
        master: Number($('sliderMasterVol').value),
        mute: Boolean(gameSettingsDraft.mute),
        soundVolume: Number($('sliderSoundVol').value),
        musicVolume: Number($('sliderMusicVol').value),
        fullscreen: isFullscreen,
        aspect: $('setAspectRatio').value,
        showFps: Boolean(gameSettingsDraft.showFps),
        showPing: Boolean(gameSettingsDraft.showPing),
        scrollSpeed: Number($('sliderScrollSpeed').value),
        cursorSize: Number($('sliderCursorSize').value),
        antHealth: $('setAntHealth').value,
        antHealthStyle: $('setHealthStyle').value,
        healthChanges: Boolean(gameSettingsDraft.healthChanges),
        chat: Boolean(gameSettingsDraft.chat),
        quickHelp: Boolean(gameSettingsDraft.quickHelp),
        name: playerName,
      };

      const clientPatch = {
        ...settingsDraft,
        displayMode: isFullscreen ? 'fullscreen' : 'windowed',
        resolution: $('setResolution').value,
        displayIndex: Number($('setMonitor').value) || 0,
        showFps: Boolean(gameSettingsDraft.showFps),
        showPing: Boolean(gameSettingsDraft.showPing),
        playerName,
        usernameConfigured: true,
      };

      await ctx.platform.saveGameSettings(gamePatch);
      const saved = await ctx.platform.saveSettings(clientPatch);
      ctx.onSettingsSaved(saved || clientPatch);
      closeSettingsModal();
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
    function openHostPrompt(slotNumber) {
      hostPromptSlot = slotNumber || null;
      const online = ctx.isHubOnline();
      $('btnHostPublic').disabled = !online;
      $('btnHostPrivate').disabled = !online;
      $('hostPromptOverlay').classList.remove('hidden');
    }

    function closeHostPrompt() {
      hostPromptSlot = null;
      $('hostPromptOverlay').classList.add('hidden');
    }

    function wireModalEvents() {
      $('btnCloseSettings').addEventListener('click', closeSettingsModal);
      $('btnCancelSettings').addEventListener('click', closeSettingsModal);
      $('btnSaveSettings').addEventListener('click', saveSettingsModal);
      $('btnResetSettings').addEventListener('click', () => {
        settingsDraft = { ...ctx.platform.DEFAULT_SETTINGS, playerName: settingsDraft.playerName || 'Player', usernameConfigured: true };
        gameSettingsDraft = { ...ctx.platform.DEFAULT_GAME_SETTINGS };
        populateSettingsForm();
      });
      $('settingsOverlay').addEventListener('click', (ev) => {
        if (ev.target === $('settingsOverlay')) closeSettingsModal();
      });
      $('settingsNav').querySelectorAll('.s-nav-item').forEach((btn) => {
        btn.addEventListener('click', () => setSettingsTab(btn.dataset.stab || 'audio'));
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

      // Video controls
      $('setDisplayModeGroup').querySelectorAll('.seg-btn').forEach((btn) => {
        btn.addEventListener('click', () => {
          settingsDraft.displayMode = btn.dataset.value;
          gameSettingsDraft.fullscreen = btn.dataset.value !== 'windowed';
          populateSettingsForm();
        });
      });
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
      $('toggleInGameChat').addEventListener('click', () => {
        gameSettingsDraft.chat = !gameSettingsDraft.chat;
        setSwitchVisual($('toggleInGameChat'), gameSettingsDraft.chat);
      });
      $('toggleQuickHelp').addEventListener('click', () => {
        gameSettingsDraft.quickHelp = !gameSettingsDraft.quickHelp;
        setSwitchVisual($('toggleQuickHelp'), gameSettingsDraft.quickHelp);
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
        closeHostPrompt();
        ctx.openUnifiedLobby({ visibility: 'public', slotNumber: slot });
      });
      $('btnHostPrivate').addEventListener('click', () => {
        const slot = hostPromptSlot;
        closeHostPrompt();
        ctx.openUnifiedLobby({ visibility: 'invite', slotNumber: slot });
      });
      $('btnHostSolo').addEventListener('click', () => {
        const slot = hostPromptSlot;
        closeHostPrompt();
        ctx.openUnifiedLobby({ visibility: 'solo', slotNumber: slot });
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
