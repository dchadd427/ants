'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const REPO_ROOT = path.resolve(__dirname, '..', '..');
const RENDERER_DIR = path.join(REPO_ROOT, 'electron-client', 'renderer');
const INDEX_HTML_PATH = path.join(RENDERER_DIR, 'index.html');
const APP_JS_PATH = path.join(RENDERER_DIR, 'app.js');
const CHAT_PLUS_JS_PATH = path.join(RENDERER_DIR, 'chat_plus.js');
const UI_MODALS_JS_PATH = path.join(RENDERER_DIR, 'ui_modals.js');
const PLATFORM_BRIDGE_JS_PATH = path.join(RENDERER_DIR, 'platform_bridge.js');
const MAIN_JS_PATH = path.join(REPO_ROOT, 'electron-client', 'main.js');

const securityGuards = require(path.join(REPO_ROOT, 'electron-client', 'src', 'security_guards.js'));
const chatPlus = require(CHAT_PLUS_JS_PATH);

test('web settings restore the sound pack after reload and fall back safely on invalid data', async () => {
  const store = new Map([['ants_chat_sound_pack_v1', 'soft']]);
  const source = fs.readFileSync(PLATFORM_BRIDGE_JS_PATH, 'utf8');
  function loadBridge() {
    const sandbox = {
      AntsLobbyAudio: require('../renderer/lobby_audio'),
      localStorage: {
        getItem: key => store.get(key) ?? null,
        setItem: (key, value) => store.set(key, value),
      },
      location: { protocol: 'file:' },
      navigator: { userAgent: 'test' },
      screen: { width: 1920, height: 1080 },
      URLSearchParams,
    };
    sandbox.window = sandbox;
    vm.runInNewContext(source, sandbox);
    return sandbox.AntsPlatform;
  }
  const bridge = loadBridge();
  assert.equal((await bridge.loadSettings()).lobbySoundPack, 'soft');
  await bridge.saveSettings({ lobbySoundPack: 'tactical' });
  assert.equal((await loadBridge().loadSettings()).lobbySoundPack, 'tactical');
  store.set('ants_uncles_settings_v2', JSON.stringify({ lobbySoundPack: 'invalid' }));
  assert.equal((await loadBridge().loadSettings()).lobbySoundPack, 'classic');
});

function makeFakeElement(id = '') {
  const listeners = Object.create(null);
  const classes = new Set();
  const attrs = Object.create(null);
  const children = [];
  const el = {
    id,
    tagName: 'DIV',
    value: '',
    placeholder: '',
    readOnly: false,
    disabled: false,
    title: '',
    textContent: '',
    src: '',
    alt: '',
    dataset: {},
    style: {},
    childNodes: children,
    get firstChild() {
      return children[0] || null;
    },
    classList: {
      add(...names) {
        for (const n of names) if (n) classes.add(n);
      },
      remove(...names) {
        for (const n of names) classes.delete(n);
      },
      toggle(name, force) {
        if (force === undefined) {
          if (classes.has(name)) {
            classes.delete(name);
            return false;
          }
          classes.add(name);
          return true;
        }
        if (force) classes.add(name);
        else classes.delete(name);
        return Boolean(force);
      },
      contains(name) {
        return classes.has(name);
      },
    },
    setAttribute(k, v) {
      attrs[k] = String(v);
    },
    getAttribute(k) {
      return Object.prototype.hasOwnProperty.call(attrs, k) ? attrs[k] : null;
    },
    addEventListener(type, fn) {
      if (!listeners[type]) listeners[type] = [];
      listeners[type].push(fn);
    },
    removeEventListener(type, fn) {
      if (!listeners[type]) return;
      listeners[type] = listeners[type].filter((f) => f !== fn);
    },
    dispatch(type, ev = {}) {
      const list = listeners[type] || [];
      const payload = { target: el, ...ev };
      for (const fn of list) fn(payload);
    },
    appendChild(child) {
      children.push(child);
      return child;
    },
    removeChild(child) {
      const idx = children.indexOf(child);
      if (idx >= 0) children.splice(idx, 1);
      return child;
    },
    querySelectorAll() {
      return [];
    },
    closest() {
      return null;
    },
    focus() {},
  };
  return el;
}

function loadUiModalsInSandbox() {
  const elements = new Map();
  const getEl = (id) => {
    if (!elements.has(id)) elements.set(id, makeFakeElement(id));
    return elements.get(id);
  };
  const docListeners = Object.create(null);
  const document = {
    activeElement: null,
    visibilityState: 'visible',
    documentElement: { dataset: {} },
    getElementById: (id) => getEl(id),
    createElement: (tag) => {
      const node = makeFakeElement();
      node.tagName = String(tag || 'div').toUpperCase();
      return node;
    },
    createTextNode: (txt) => ({ nodeType: 3, textContent: String(txt || '') }),
    addEventListener: (type, fn) => {
      if (!docListeners[type]) docListeners[type] = [];
      docListeners[type].push(fn);
    },
    removeEventListener: (type, fn) => {
      if (!docListeners[type]) return;
      docListeners[type] = docListeners[type].filter((f) => f !== fn);
    },
  };
  const win = {
    document,
    localStorage: {
      getItem: () => null,
      setItem: () => {},
      removeItem: () => {},
    },
    addEventListener: () => {},
    removeEventListener: () => {},
    AntsThemes: {
      THEMES: [{ id: 'colony-obsidian', name: 'Colony Obsidian', accent: '#f0bc56', desc: 'Default' }],
      DEFAULT_THEME_ID: 'colony-obsidian',
      normalizeThemeId: (id) => id || 'colony-obsidian',
    },
    AntsNameSheet: {
      cleanCustomGuestName: (raw) => String(raw || '').trim(),
      resolveGuestDisplayName: (raw) => String(raw || '').trim() || 'Guest',
      getAvatarInitial: (name) => (String(name || 'P').trim().charAt(0) || 'P').toUpperCase(),
    },
  };
  win.window = win;
  const code = fs.readFileSync(UI_MODALS_JS_PATH, 'utf8');
  vm.runInNewContext(code, { window: win, document, console, setTimeout, clearTimeout });
  return { AntsModals: win.AntsModals, elements, getEl };
}

test('Issue #14: security_guards allowlists and normalizes Lobby & UI Audio settings', () => {
  const sanitized = securityGuards.sanitizeSettingsPatch({
    uiAudioVolume: 145,
    uiAudioMuted: 1,
    notifyJoinSound: 0,
    notifyLeaveSound: true,
    notifyLobbyChatSound: false,
    unknownKey: 'dropped',
  });
  assert.deepEqual(sanitized, {
    uiAudioVolume: 100,
    uiAudioMuted: true,
    notifyJoinSound: false,
    notifyLeaveSound: true,
    notifyLobbyChatSound: false,
  });

  assert.deepEqual(
    securityGuards.sanitizeSettingsPatch({ uiAudioVolume: -25 }),
    { uiAudioVolume: 0 }
  );
  assert.deepEqual(
    securityGuards.sanitizeSettingsPatch({ uiAudioVolume: 'not-a-number' }),
    {}
  );
});

test('Issue #14: chat_plus sound profiles are distinct, scale with volume, and mute cleanly at 0%', () => {
  const join = chatPlus.resolveSoundProfile('join', 70);
  const leave = chatPlus.resolveSoundProfile('leave', 70);
  const lobbyChat = chatPlus.resolveSoundProfile('lobby_chat', 70);

  assert.ok(join && leave && lobbyChat);
  assert.notEqual(join.f1, leave.f1);
  assert.notEqual(join.f2, leave.f2);
  assert.notEqual(lobbyChat.f1, join.f1);
  assert.ok(leave.f2 < leave.f1, 'leave tone should descend');
  assert.ok(join.f2 > join.f1, 'join chime should ascend');
  assert.ok(lobbyChat.duration < join.duration, 'lobby chat pop should be shorter and subtler');

  assert.equal(chatPlus.resolveSoundProfile('join', 0), null, '0% volume must return null');
  assert.equal(chatPlus.resolveSoundProfile('leave', -10), null);

  const half = chatPlus.resolveSoundProfile('join', 50);
  const full = chatPlus.resolveSoundProfile('join', 100);
  assert.ok(Math.abs(full.peakGain / half.peakGain - 2) < 1e-6, 'gain scales linearly with volume');
});

test('Issue #14: shouldPlayLobbySound enforces mute, per-event toggles, focus suppression, and rate limits', () => {
  const base = {
    uiAudioVolume: 70,
    uiAudioMuted: false,
    chatChimeMuted: false,
    notifyJoinSound: true,
    notifyLeaveSound: true,
    notifyLobbyChatSound: true,
    isSelf: false,
    chatInputFocused: false,
    pageHidden: false,
    nowMs: 5000,
    lastPlayedMs: 0,
  };

  assert.equal(chatPlus.shouldPlayLobbySound('join', base), true);
  assert.equal(chatPlus.shouldPlayLobbySound('leave', base), true);
  assert.equal(chatPlus.shouldPlayLobbySound('lobby_chat', base), true);

  // Master UI audio mute & 0% volume
  assert.equal(chatPlus.shouldPlayLobbySound('join', { ...base, uiAudioMuted: true }), false);
  assert.equal(chatPlus.shouldPlayLobbySound('leave', { ...base, uiAudioVolume: 0 }), false);
  assert.equal(chatPlus.shouldPlayLobbySound('lobby_chat', { ...base, uiAudioMuted: true }), false);

  // Per-event toggles
  assert.equal(chatPlus.shouldPlayLobbySound('join', { ...base, notifyJoinSound: false }), false);
  assert.equal(chatPlus.shouldPlayLobbySound('leave', { ...base, notifyLeaveSound: false }), false);
  assert.equal(chatPlus.shouldPlayLobbySound('lobby_chat', { ...base, notifyLobbyChatSound: false }), false);

  // Self messages & focused chat input suppression (unless page hidden)
  assert.equal(chatPlus.shouldPlayLobbySound('lobby_chat', { ...base, isSelf: true }), false);
  assert.equal(chatPlus.shouldPlayLobbySound('lobby_chat', { ...base, chatInputFocused: true, pageHidden: false }), false);
  assert.equal(chatPlus.shouldPlayLobbySound('lobby_chat', { ...base, chatInputFocused: true, pageHidden: true }), true);

  // Rate limiting
  assert.equal(
    chatPlus.shouldPlayLobbySound('lobby_chat', { ...base, nowMs: 5500, lastPlayedMs: 5000 }),
    false,
    'lobby_chat within 1200ms cooldown should be rate-limited'
  );
  assert.equal(
    chatPlus.shouldPlayLobbySound('lobby_chat', { ...base, nowMs: 6300, lastPlayedMs: 5000 }),
    true,
    'lobby_chat after cooldown should play'
  );
  assert.equal(
    chatPlus.shouldPlayLobbySound('join', { ...base, nowMs: 5100, lastPlayedMs: 5000 }),
    false,
    'join within 250ms cooldown should be rate-limited'
  );

  // Preview overrides mute/cooldown when volume > 0
  assert.equal(
    chatPlus.shouldPlayLobbySound('join', { ...base, uiAudioMuted: true, preview: true, volumeOverride: 60 }),
    true
  );
  assert.equal(
    chatPlus.shouldPlayLobbySound('join', { ...base, preview: true, volumeOverride: 0 }),
    false
  );
});

test('Issue #14: chat_plus controller plays Web Audio tones and unlocks AudioContext on user gesture', () => {
  const createdOscillators = [];
  const limiters = [];
  const busGains = [];
  let resumeCount = 0;
  class FakeAudioContext {
    constructor() {
      this.state = 'suspended';
      this.currentTime = 1.0;
      this.destination = {};
    }
    resume() {
      resumeCount++;
      this.state = 'running';
      return Promise.resolve();
    }
    createOscillator() {
      const osc = {
        type: 'sine',
        freqs: [],
        frequency: {
          setValueAtTime: (f, t) => osc.freqs.push([f, t]),
        },
        connect() {},
        start() {},
        stop() {},
      };
      createdOscillators.push(osc);
      return osc;
    }
    createWaveShaper() {
      const limiter = { connect() {} };
      limiters.push(limiter);
      return limiter;
    }
    createGain() {
      return {
        gain: {
          setValueAtTime() {},
          exponentialRampToValueAtTime() {},
        },
        connect(target) {
          if (limiters.includes(target)) busGains.push(this.gain.value);
        },
      };
    }
  }

  const docListeners = Object.create(null);
  const fakeDoc = {
    visibilityState: 'visible',
    addEventListener(type, fn) {
      if (!docListeners[type]) docListeners[type] = [];
      docListeners[type].push(fn);
    },
    removeEventListener(type, fn) {
      if (!docListeners[type]) return;
      docListeners[type] = docListeners[type].filter((f) => f !== fn);
    },
  };
  const win = { AudioContext: FakeAudioContext, document: fakeDoc };
  const code = fs.readFileSync(CHAT_PLUS_JS_PATH, 'utf8');
  const mod = { exports: {} };
  vm.runInNewContext(code, {
    window: win,
    AntsLobbyAudio: require('../renderer/lobby_audio'),
    AudioContext: FakeAudioContext,
    document: fakeDoc,
    module: mod,
    exports: mod.exports,
    console,
    Date,
  });

  let uiAudio = {
    uiAudioVolume: 80,
    uiAudioMuted: false,
    notifyJoinSound: true,
    notifyLeaveSound: true,
    notifyLobbyChatSound: true,
  };
  let chatFocused = false;

  const ctrl = mod.exports.createChatPlusController({
    getUiAudioSettings: () => uiAudio,
    isSoundMuted: () => false,
    isLobbyChatInputFocused: () => chatFocused,
  });

  // Trigger user gesture to unlock AudioContext
  assert.ok(Array.isArray(docListeners.pointerdown) && docListeners.pointerdown.length > 0);
  docListeners.pointerdown[0]();
  assert.equal(resumeCount, 1, 'pointerdown gesture should unlock suspended AudioContext');

  assert.equal(ctrl.playJoinChime(), true);
  assert.equal(ctrl.playLeaveChime(), true);
  assert.equal(ctrl.playLobbyChatChime({ isSelf: false }), true);
  assert.equal(createdOscillators.length, 10);
  assert.equal(createdOscillators[0].type, 'sine');
  assert.equal(createdOscillators[1].freqs[0][0], 523.25 * 2.01);
  assert.equal(createdOscillators[8].freqs[0][0], 620);
  assert.equal(limiters.length, 1, 'overlapping sounds share the limiter');
  assert.deepEqual(busGains, [0.18 / 8], 'shared master gain includes 8x limiter headroom');
  assert.ok(limiters[0].curve.every(sample => Math.abs(sample) < 1));

  // Focused input suppresses lobby chat sound
  chatFocused = true;
  assert.equal(ctrl.playLobbyChatChime({ isSelf: false }), false);
  assert.equal(createdOscillators.length, 10);

  // Muting UI audio blocks all events
  chatFocused = false;
  uiAudio = { ...uiAudio, uiAudioMuted: true };
  assert.equal(ctrl.playJoinChime(), false);
  assert.equal(ctrl.playLeaveChime(), false);
  assert.equal(createdOscillators.length, 10);

  uiAudio = { ...uiAudio, uiAudioMuted: false, lobbySoundPack: 'muted' };
  assert.equal(ctrl.playAllReadyChime(), false);
  assert.equal(ctrl.previewUiAudio(70, 'tactical'), true);
  assert.equal(createdOscillators[10].type, 'triangle');
  assert.equal(ctrl.playStartChime(), false, 'a preview does not replace the saved pack');
});

test('Issue #16 & #14: ui_modals unifies signed-in Discord Profile card and persists Lobby & UI Audio settings', async () => {
  const { AntsModals, getEl } = loadUiModalsInSandbox();
  let signedInProfile = {
    signedIn: true,
    provider: 'discord',
    name: 'dAwGy',
    nick: 'dAwGy',
    tag: 'bLiNd',
    avatarUrl: '',
  };
  let savedClientPatch = null;
  let savedGamePatch = null;
  const previewCalls = [];

  const currentSettings = {
    playerName: 'dAwGy_testing',
    usernameConfigured: true,
    theme: 'colony-obsidian',
    displayMode: 'borderless',
    resolution: '',
    webResolution: '1920x1080',
    displayIndex: 0,
    graphicsQuality: 'high',
    shadows: true,
    fpsLimit: 'unlimited',
    zoomEnabled: true,
    showFps: false,
    showPing: false,
    autoMinimizeOnLaunch: true,
    closeAction: 'ask',
    hideTutorialBanner: false,
    uiAudioVolume: 70,
    uiAudioMuted: false,
    notifyJoinSound: true,
    notifyLeaveSound: true,
    notifyLobbyChatSound: true,
  };

  const platform = {
    isElectron: false,
    APP_VERSION: '0.27.4',
    DEFAULT_SETTINGS: { ...currentSettings },
    DEFAULT_GAME_SETTINGS: {
      master: 100,
      mute: false,
      soundVolume: 100,
      musicVolume: 65,
      weatherVolume: 50,
      cantGoVolume: 50,
      scrollSpeed: 50,
      cursorSize: 32,
      antHealth: 'hurt',
      antHealthStyle: 'bar',
      healthChanges: true,
      chatFilter: 'all',
      chat: true,
      graphicsQuality: 'high',
    },
    loadGameSettings: async () => ({ ...platform.DEFAULT_GAME_SETTINGS }),
    saveGameSettings: async (patch) => {
      savedGamePatch = patch;
      return patch;
    },
    saveSettings: async (patch) => {
      savedClientPatch = patch;
      return patch;
    },
  };

  const ctrl = AntsModals.createModalsController({
    platform,
    showToast: () => {},
    getSettings: () => currentSettings,
    getPlatformInfo: () => ({ appVersion: '0.27.4', displays: [] }),
    isDiscordSignedIn: () => Boolean(signedInProfile && signedInProfile.signedIn),
    getSignedInProfile: () => signedInProfile,
    getDefaultGuestName: () => 'Guest#1234',
    getActivePlayName: () =>
      signedInProfile && signedInProfile.signedIn
        ? `[${signedInProfile.tag}] ${signedInProfile.nick}`
        : currentSettings.playerName,
    previewUiAudio: (vol, pack) => previewCalls.push([vol, pack]),
    onSettingsSaved: () => {},
  });

  ctrl.wireModalEvents();
  await ctrl.openSettingsModal('account');

  // Signed-in Discord mode: hide stale offline input, show unified identity card
  assert.equal(getEl('settingsSignedInIdentity').classList.contains('hidden'), false);
  assert.equal(getEl('settingsOfflineNameField').classList.contains('hidden'), true);
  assert.equal(getEl('settingsProfileTag').textContent, '[bLiNd]');
  assert.equal(getEl('settingsProfileTag').classList.contains('hidden'), false);
  assert.equal(getEl('settingsProfileNick').textContent, 'dAwGy');
  assert.equal(getEl('settingsProfileProviderBadge').textContent, 'Discord');

  // Adjust Lobby & UI Audio controls
  getEl('sliderUiAudioVol').value = '45';
  getEl('sliderUiAudioVol').dispatch('input');
  assert.equal(getEl('valUiAudioVol').textContent, '45%');
  getEl('sliderUiAudioVol').dispatch('change');
  getEl('lobbySoundPack').value = 'retro';
  getEl('lobbySoundPack').dispatch('change');
  getEl('previewLobbySound').dispatch('click');
  assert.deepEqual(previewCalls, [[45, 'classic'], [45, 'retro'], [45, 'retro']]);

  getEl('toggleNotifyLeaveSound').dispatch('click');
  getEl('toggleUiAudioMute').dispatch('click');

  getEl('btnSaveSettings').dispatch('click');
  await new Promise((r) => setTimeout(r, 10));

  assert.equal(savedClientPatch.lobbySoundPack, 'retro');
  assert.equal(savedClientPatch.uiAudioVolume, 45);
  assert.equal(savedClientPatch.uiAudioMuted, true);
  assert.equal(savedClientPatch.notifyJoinSound, true);
  assert.equal(savedClientPatch.notifyLeaveSound, false);
  assert.equal(savedClientPatch.notifyLobbyChatSound, true);
  assert.equal(savedGamePatch.name, '[bLiNd] dAwGy', 'signed-in save must use hub identity, not stale local name');

  // Signed-out / offline mode: hide unified card, show editable Display Name input
  signedInProfile = { signedIn: false };
  await ctrl.openSettingsModal('account');
  assert.equal(getEl('settingsSignedInIdentity').classList.contains('hidden'), true);
  assert.equal(getEl('settingsOfflineNameField').classList.contains('hidden'), false);
  assert.equal(getEl('setPlayerName').readOnly, false);
  assert.equal(getEl('setPlayerName').value, 'dAwGy_testing');
});

test('Issue #14 & #16: Electron and Web parity across index.html, main.js, platform_bridge.js, and app.js', () => {
  const html = fs.readFileSync(INDEX_HTML_PATH, 'utf8');
  const mainJs = fs.readFileSync(MAIN_JS_PATH, 'utf8');
  const bridgeJs = fs.readFileSync(PLATFORM_BRIDGE_JS_PATH, 'utf8');
  const appJs = fs.readFileSync(APP_JS_PATH, 'utf8');

  const requiredIds = [
    'toggleUiAudioMute',
    'sliderUiAudioVol',
    'valUiAudioVol',
    'toggleNotifyJoinSound',
    'toggleNotifyLeaveSound',
    'toggleNotifyLobbyChatSound',
    'settingsProfileDesc',
    'settingsSignedInIdentity',
    'settingsProfileAvatar',
    'settingsProfileTag',
    'settingsProfileNick',
    'settingsProfileProviderBadge',
    'settingsProfileSub',
    'settingsOfflineNameField',
  ];
  for (const id of requiredIds) {
    const matches = html.match(new RegExp(`id="${id}"`, 'g')) || [];
    assert.equal(matches.length, 1, `index.html must contain unique id="${id}"`);
  }

  for (const key of ['uiAudioVolume', 'uiAudioMuted', 'notifyJoinSound', 'notifyLeaveSound', 'notifyLobbyChatSound']) {
    assert.match(mainJs, new RegExp(`\\b${key}\\b`), `main.js must persist ${key}`);
    assert.match(bridgeJs, new RegExp(`\\b${key}\\b`), `platform_bridge.js must persist ${key}`);
  }

  assert.match(appJs, /playJoinChime/);
  assert.match(appJs, /playLeaveChime/);
  assert.match(appJs, /playLobbyChatChime/);
  assert.match(appJs, /getSignedInProfile/);
  assert.match(appJs, /refreshProfileCard/);
});

test('sound packs validate at the IPC boundary and voice each cue with a sustained tail', () => {
  for (const lobbySoundPack of ['classic', 'tactical', 'retro', 'soft', 'muted']) {
    const patch = { lobbySoundPack };
    assert.deepEqual(securityGuards.sanitizeSettingsPatch(patch), patch);
  }
  assert.deepEqual(securityGuards.sanitizeSettingsPatch({ lobbySoundPack: 'unknown' }), {});
  const profile = chatPlus.resolveSoundProfile;
  for (const kind of ['join', 'leave', 'lobby_chat', 'mention', 'whisper', 'dm', 'invite', 'start', 'all_ready']) {
    assert.equal(profile(kind, 100, 'muted'), null);
    assert.deepEqual(profile(kind, 70, 'unknown'), profile(kind, 70, 'classic'));
    const voices = ['classic', 'tactical', 'retro', 'soft'].map(pack => profile(kind, 70, pack));
    assert.equal(new Set(voices.map(v => v.f1)).size, 4);
    for (const voice of voices) {
      assert.ok(voice.duration >= 0.32 && voice.duration <= 0.65);
      assert.ok(voice.hold > voice.attack && voice.mix > 0);
    }
  }
  assert.deepEqual(profile('all_ready', 70).notes, [523.25, 659.25, 784]);
});

test('web alerts read the persisted pack and respect UI mute, volume and join preferences', () => {
  const core = require('../../web/alert_core');
  const audio = require('../renderer/lobby_audio');
  const saved = new Map([['ants_chat_sound_pack_v1', 'retro']]);
  const played = [];
  const win = {
    localStorage: { getItem: key => saved.get(key) },
    AudioContext: class {},
    AntsLobbyAudio: { ...audio, play: (_, sound) => played.push(sound) },
  };
  const alerts = core.sounds({ win, settings: { on: () => true } });
  let time = 0;
  function play(name, prefs) {
    saved.set('ants_uncles_settings_v2', JSON.stringify(prefs));
    time += core.SOUND_GAP_MS;
    return alerts.play(name, time);
  }
  assert.equal(play('start', { uiAudioVolume: 45 }), true);
  assert.deepEqual(played, [audio.profile('start', 45, 'retro')]);
  assert.equal(play('start', { uiAudioMuted: true }), false);
  assert.equal(play('join', { notifyJoinSound: false }), false);
  saved.set(audio.storageKey, 'muted');
  assert.equal(play('start', {}), false);
  assert.equal(played.length, 1);
});
