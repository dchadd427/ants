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
    createGain() {
      return {
        gain: {
          setValueAtTime() {},
          exponentialRampToValueAtTime() {},
        },
        connect() {},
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
  assert.equal(createdOscillators.length, 3);
  assert.equal(createdOscillators[0].type, 'sine');
  assert.equal(createdOscillators[1].type, 'triangle');
  assert.equal(createdOscillators[2].freqs[0][0], 620);

  // Focused input suppresses lobby chat sound
  chatFocused = true;
  assert.equal(ctrl.playLobbyChatChime({ isSelf: false }), false);
  assert.equal(createdOscillators.length, 3);

  // Muting UI audio blocks all events
  chatFocused = false;
  uiAudio = { ...uiAudio, uiAudioMuted: true };
  assert.equal(ctrl.playJoinChime(), false);
  assert.equal(ctrl.playLeaveChime(), false);
  assert.equal(createdOscillators.length, 3);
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
    previewUiAudio: (vol) => previewCalls.push(vol),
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
  assert.deepEqual(previewCalls, [45]);

  getEl('toggleNotifyLeaveSound').dispatch('click');
  getEl('toggleUiAudioMute').dispatch('click');

  getEl('btnSaveSettings').dispatch('click');
  await new Promise((r) => setTimeout(r, 10));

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
