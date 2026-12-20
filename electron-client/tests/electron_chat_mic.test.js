'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');

const fs = require('node:fs');
const CLIENT_DIR = path.resolve(__dirname, '..');
const talk = require(path.join(CLIENT_DIR, 'renderer', 'chat_talk.js'));
const guards = require(path.join(CLIENT_DIR, 'src', 'security_guards.js'));
const voiceDictation = require(path.join(CLIENT_DIR, 'src', 'voice_dictation.js'));

function makeFakeDom() {
  function makeEl(tag) {
    const cls = new Set();
    const attrs = {};
    const listeners = {};
    const node = {
      tagName: String(tag || 'div').toUpperCase(),
      children: [],
      parentNode: null,
      hidden: false,
      disabled: false,
      value: '',
      selectionStart: 0,
      selectionEnd: 0,
      textContent: '',
      type: '',
      style: {},
      focused: false,
      get className() {
        return [...cls].join(' ');
      },
      set className(v) {
        cls.clear();
        String(v || '')
          .split(/\s+/)
          .filter(Boolean)
          .forEach((c) => cls.add(c));
      },
      classList: {
        add: (c) => cls.add(c),
        remove: (c) => cls.delete(c),
        contains: (c) => cls.has(c),
      },
      setAttribute: (k, v) => {
        attrs[k] = String(v);
      },
      getAttribute: (k) => (Object.prototype.hasOwnProperty.call(attrs, k) ? attrs[k] : null),
      appendChild: (child) => {
        child.parentNode = node;
        node.children.push(child);
        return child;
      },
      insertBefore: (child, ref) => {
        child.parentNode = node;
        const idx = ref ? node.children.indexOf(ref) : -1;
        if (idx === -1) node.children.push(child);
        else node.children.splice(idx, 0, child);
        return child;
      },
      contains: (target) => {
        let cur = target;
        while (cur) {
          if (cur === node) return true;
          cur = cur.parentNode;
        }
        return false;
      },
      focus: () => {
        node.focused = true;
        doc.activeElement = node;
      },
      blur: () => {
        node.focused = false;
        if (doc.activeElement === node) doc.activeElement = null;
      },
      setSelectionRange: (a, b) => {
        node.selectionStart = a;
        node.selectionEnd = b;
      },
      addEventListener: (ev, fn) => {
        if (!listeners[ev]) listeners[ev] = [];
        listeners[ev].push(fn);
      },
      dispatch: (ev, payload) => {
        const list = listeners[ev] || [];
        for (const fn of list) fn(payload || {});
      },
      dispatchEvent: (ev) => {
        const type = ev && ev.type ? ev.type : String(ev || '');
        node.dispatch(type, ev);
      },
      getBoundingClientRect: () => ({ top: 520, left: 0, width: 420 }),
    };
    return node;
  }

  const docListeners = {};
  const doc = {
    activeElement: null,
    hidden: false,
    documentElement: makeEl('html'),
    createElement: (t) => makeEl(t),
    createElementNS: (_ns, t) => makeEl(t),
    addEventListener: (ev, fn) => {
      if (!docListeners[ev]) docListeners[ev] = [];
      docListeners[ev].push(fn);
    },
    dispatch: (ev, payload) => {
      for (const fn of docListeners[ev] || []) fn(payload || {});
    },
  };

  const form = makeEl('form');
  const input = makeEl('textarea');
  const send = makeEl('button');
  send.type = 'submit';
  form.appendChild(input);
  form.appendChild(send);

  return { doc, form, input, send, makeEl };
}

test('Issue #464: Electron desktop mic button focuses chat input and shows OS-native dictation shortcut without calling keyless webkitSpeechRecognition', () => {
  let webkitConstructed = 0;
  function BrokenElectronWebkitSpeech() {
    webkitConstructed += 1;
  }

  // 1. Windows Electron Desktop (via antsBridge + Windows UA)
  {
    const { doc, form, input, send } = makeFakeDom();
    input.value = 'hello';
    input.selectionStart = 5;
    input.selectionEnd = 5;
    const win = {
      isSecureContext: true,
      antsBridge: { getPlatformInfo: () => {} },
      webkitSpeechRecognition: BrokenElectronWebkitSpeech,
      location: { protocol: 'file:' },
      navigator: {
        platform: 'Win32',
        userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Electron/45.7.0 Safari/537.36',
      },
      addEventListener: () => {},
      innerWidth: 1280,
      innerHeight: 800,
    };

    assert.equal(talk.isElectron(win), true);
    assert.equal(talk.recognition(win), null, 'must not use keyless webkitSpeechRecognition in Electron');
    const mounted = talk.mount({ doc, win, dock: { root: form, field: input }, send, limit: 300, emoji: true });
    assert.ok(mounted.mic, 'mic button is mounted in Windows Electron client');
    assert.match(mounted.mic.getAttribute('title'), /Win \+ H/);

    let defaultPrevented = false;
    mounted.mic.dispatch('pointerdown', {
      preventDefault: () => {
        defaultPrevented = true;
      },
    });
    assert.equal(defaultPrevented, true, 'pointerdown on micBtn prevents focus theft from chat input');

    mounted.mic.dispatch('click');
    assert.equal(webkitConstructed, 0, 'webkitSpeechRecognition must never be instantiated in Electron');
    assert.equal(input.focused, true, 'clicking Electron mic focuses the chat input');
    assert.equal(input.selectionStart, 5, 'caret position is preserved');
    assert.equal(mounted.say.hidden, false, 'status bubble is visible');
    assert.match(mounted.say.textContent, /Win \+ H/, 'status bubble guides Windows Voice Typing (Win + H)');

    // Escape dismisses the hint bubble without collapsing chat dock
    let propagationStopped = false;
    form.dispatch('keydown', {
      key: 'Escape',
      stopPropagation: () => {
        propagationStopped = true;
      },
    });
    assert.equal(propagationStopped, true);
    assert.equal(mounted.say.hidden, true, 'Escape dismisses the native dictation hint bubble');

    // Clicking again re-shows hint, and typing/dictating into input auto-dismisses it
    mounted.mic.dispatch('click');
    assert.equal(mounted.say.hidden, false);
    input.value = 'hello team';
    input.dispatch('input');
    assert.equal(mounted.say.hidden, true, 'dictated text input clears the hint bubble');
  }

  // 2. macOS Electron Desktop
  {
    const { doc, form, input, send } = makeFakeDom();
    const win = {
      isSecureContext: true,
      antsBridge: { getPlatformInfo: () => {} },
      webkitSpeechRecognition: BrokenElectronWebkitSpeech,
      location: { protocol: 'file:' },
      navigator: {
        platform: 'MacIntel',
        userAgent: 'Mozilla/5.0 (Macintosh; Intel Mac OS X 14_5) Electron/45.7.0',
      },
      addEventListener: () => {},
      innerWidth: 1280,
      innerHeight: 800,
    };

    const mounted = talk.mount({ doc, win, dock: { root: form, field: input }, send, limit: 100, emoji: false, asciiOnly: true });
    assert.ok(mounted.mic, 'mic button is mounted in Room Chat on macOS Electron');
    assert.match(mounted.mic.getAttribute('title'), /Fn twice/);
    mounted.mic.dispatch('click');
    assert.equal(webkitConstructed, 0);
    assert.equal(input.focused, true);
    assert.equal(mounted.say.hidden, false);
    assert.match(mounted.say.textContent, /Fn twice/, 'status bubble guides macOS Dictation (Fn twice)');
    form.dispatch('submit');
    assert.equal(mounted.say.hidden, true);
  }

  // 3. Linux Electron Desktop (even without webkitSpeechRecognition on window)
  {
    const { doc, form, input, send } = makeFakeDom();
    const win = {
      isSecureContext: true,
      antsBridge: { getPlatformInfo: () => {} },
      location: { protocol: 'file:' },
      navigator: {
        platform: 'Linux x86_64',
        userAgent: 'Mozilla/5.0 (X11; Linux x86_64) Electron/45.7.0',
      },
      addEventListener: () => {},
      innerWidth: 1280,
      innerHeight: 800,
    };

    const mounted = talk.mount({ doc, win, dock: { root: form, field: input }, send, limit: 300, emoji: true });
    assert.ok(mounted.mic, 'mic button mounts via native hint even if webkitSpeechRecognition is absent');
    mounted.mic.dispatch('click');
    assert.equal(input.focused, true);
    assert.equal(mounted.say.hidden, false);
    assert.match(mounted.say.textContent, /Win \+ H/);
    assert.match(mounted.say.textContent, /Fn twice/);
    form.dispatch('submit');
    assert.equal(mounted.say.hidden, true);
  }
});

test('Issue #464: Web browsers keep SpeechRecognition active and surface OS dictation tip if a keyless Chromium browser rejects speech service', () => {
  let activeRec = null;
  function FakeBrowserSpeech() {
    activeRec = this;
  }
  FakeBrowserSpeech.prototype.start = function start() {
    if (this.onstart) this.onstart();
  };
  FakeBrowserSpeech.prototype.stop = function stop() {
    if (this.onend) this.onend();
  };
  FakeBrowserSpeech.prototype.abort = function abort() {
    if (this.onend) this.onend();
  };

  const { doc, form, input, send } = makeFakeDom();
  const win = {
    isSecureContext: true,
    webkitSpeechRecognition: FakeBrowserSpeech,
    Event: function FakeEvent(type) {
      this.type = type;
    },
    location: { protocol: 'https:' },
    navigator: {
      onLine: true,
      language: 'en-US',
      platform: 'Win32',
      userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/134.0.0.0 Safari/537.36',
    },
    addEventListener: () => {},
    innerWidth: 1280,
    innerHeight: 800,
  };

  assert.equal(talk.isElectron(win), false);
  assert.equal(talk.recognition(win), FakeBrowserSpeech);
  assert.equal(talk.nativeDictationHint(win), null);

  const mounted = talk.mount({ doc, win, dock: { root: form, field: input }, send, limit: 300, emoji: true });
  assert.ok(mounted.mic);
  assert.equal(mounted.mic.getAttribute('title'), talk.TEXT.voice);

  // Normal web browser speech dictation flow
  mounted.mic.dispatch('click');
  assert.ok(activeRec, 'SpeechRecognition started in web browser');
  assert.equal(mounted.mic.getAttribute('aria-pressed'), 'true');
  activeRec.onresult({ results: [[{ transcript: 'attack red hill' }]] });
  assert.equal(input.value, 'attack red hill');
  mounted.mic.dispatch('click');
  assert.equal(mounted.mic.getAttribute('aria-pressed'), 'false');

  // Keyless Chromium browser (e.g. Brave) failing with service-not-allowed falls back gracefully with Win + H tip
  mounted.mic.dispatch('click');
  activeRec.onerror({ error: 'service-not-allowed' });
  activeRec.onend();
  assert.equal(input.focused, true);
  assert.match(mounted.say.textContent, /Win \+ H/);
  form.dispatch('submit');
  assert.equal(mounted.say.hidden, true);
});

test('Issue #464: security_guards.isPermissionAllowed allows audioCapture and singular mediaType audio only on mainWindow trusted mainFrame', () => {
  const rendererUrl = 'file:///app/renderer/index.html';
  const fakeWc = { getURL: () => rendererUrl };
  const fakeWin = { isDestroyed: () => false, webContents: fakeWc };
  const otherWc = { getURL: () => rendererUrl };
  const untrustedWc = { getURL: () => 'https://play.playants.org/mapmaker' };

  assert.equal(guards.isPermissionAllowed(fakeWc, 'audioCapture', fakeWin, rendererUrl), true);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl, { mediaType: 'audio', isMainFrame: true }), true);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl, { mediaTypes: ['audio'], isMainFrame: true }), true);

  // Reject video, subframes, other webContents, and untrusted origins
  assert.equal(guards.isPermissionAllowed(fakeWc, 'videoCapture', fakeWin, rendererUrl), false);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl, { mediaType: 'video' }), false);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl, { mediaType: 'audio', isMainFrame: false }), false);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'audioCapture', fakeWin, rendererUrl, { isMainFrame: false }), false);
  assert.equal(guards.isPermissionAllowed(otherWc, 'audioCapture', fakeWin, rendererUrl), false);
  assert.equal(guards.isPermissionAllowed(untrustedWc, 'audioCapture', { isDestroyed: () => false, webContents: untrustedWc }, rendererUrl), false);
});

test('Issue #464: Electron mic click triggers startVoiceDictation() automatically, displays live opened status, suppresses stale bubbles on input/Escape, and falls back cleanly on failure', async () => {
  // 1. Windows Electron: startVoiceDictation resolves { ok: true }
  {
    const { doc, form, input, send } = makeFakeDom();
    input.value = 'gg';
    input.selectionStart = 2;
    input.selectionEnd = 2;
    let calls = 0;
    let resolveStart;
    const win = {
      isSecureContext: true,
      antsBridge: {
        getPlatformInfo: () => {},
        startVoiceDictation: () => {
          calls += 1;
          assert.equal(input.focused, true, 'chat input must be focused BEFORE startVoiceDictation IPC fires');
          return new Promise((resolve) => {
            resolveStart = resolve;
          });
        },
      },
      location: { protocol: 'file:' },
      navigator: {
        platform: 'Win32',
        userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) Electron/45.7.0',
      },
      addEventListener: () => {},
      innerWidth: 1280,
      innerHeight: 800,
    };

    const mounted = talk.mount({ doc, win, dock: { root: form, field: input }, send, limit: 300, emoji: true });
    mounted.mic.dispatch('click');
    // Second rapid click while in-flight is ignored so Win + H is not toggled shut
    mounted.mic.dispatch('click');
    assert.equal(calls, 1, 'rapid double-click while IPC is in-flight only invokes startVoiceDictation once');
    assert.equal(mounted.say.hidden, false);
    assert.equal(mounted.say.textContent, talk.TEXT.openingWin);

    resolveStart({ ok: true, platform: 'win32', method: 'win-h' });
    await new Promise((r) => setImmediate(r));
    assert.equal(mounted.say.hidden, false);
    assert.equal(mounted.say.textContent, 'Windows Voice Typing opened \u2014 speak now.');

    // Dictated text entering the field clears the status bubble immediately
    input.value = 'gg well played';
    input.dispatch('input');
    assert.equal(mounted.say.hidden, true);
  }

  // 2. macOS Electron via AntsPlatform: startVoiceDictation resolves { ok: true }
  {
    const { doc, form, input, send } = makeFakeDom();
    const win = {
      isSecureContext: true,
      antsBridge: { getPlatformInfo: () => {} },
      AntsPlatform: {
        startVoiceDictation: () => Promise.resolve({ ok: true, platform: 'darwin', method: 'first-responder' }),
      },
      location: { protocol: 'file:' },
      navigator: {
        platform: 'MacIntel',
        userAgent: 'Mozilla/5.0 (Macintosh; Intel Mac OS X 14_5) Electron/45.7.0',
      },
      addEventListener: () => {},
      innerWidth: 1280,
      innerHeight: 800,
    };

    const mounted = talk.mount({ doc, win, dock: { root: form, field: input }, send, limit: 100, emoji: false, asciiOnly: true });
    mounted.mic.dispatch('click');
    await new Promise((r) => setImmediate(r));
    assert.equal(input.focused, true);
    assert.equal(mounted.say.hidden, false);
    assert.equal(mounted.say.textContent, 'macOS Dictation opened \u2014 speak now.');
  }

  // 3. Fallback when startVoiceDictation resolves { ok: false } or rejects
  {
    const { doc, form, input, send } = makeFakeDom();
    let shouldReject = false;
    const win = {
      isSecureContext: true,
      antsBridge: {
        getPlatformInfo: () => {},
        startVoiceDictation: () =>
          shouldReject ? Promise.reject(new Error('ipc error')) : Promise.resolve({ ok: false, unsupported: true }),
      },
      location: { protocol: 'file:' },
      navigator: {
        platform: 'Win32',
        userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) Electron/45.7.0',
      },
      addEventListener: () => {},
      innerWidth: 1280,
      innerHeight: 800,
    };

    const mounted = talk.mount({ doc, win, dock: { root: form, field: input }, send, limit: 300, emoji: true });
    mounted.mic.dispatch('click');
    await new Promise((r) => setImmediate(r));
    assert.match(mounted.say.textContent, /Win \+ H/, 'falls back to manual Win + H shortcut hint when ok === false');

    shouldReject = true;
    mounted.mic.dispatch('click');
    await new Promise((r) => setImmediate(r));
    assert.match(mounted.say.textContent, /Win \+ H/, 'falls back to manual Win + H shortcut hint on IPC rejection');
  }

  // 4. Typing into field while IPC is still in-flight suppresses late bubble overwrite
  {
    const { doc, form, input, send } = makeFakeDom();
    let resolveLate;
    const win = {
      isSecureContext: true,
      antsBridge: {
        getPlatformInfo: () => {},
        startVoiceDictation: () => new Promise((r) => { resolveLate = r; }),
      },
      location: { protocol: 'file:' },
      navigator: {
        platform: 'Win32',
        userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) Electron/45.7.0',
      },
      addEventListener: () => {},
      innerWidth: 1280,
      innerHeight: 800,
    };

    const mounted = talk.mount({ doc, win, dock: { root: form, field: input }, send, limit: 300, emoji: true });
    mounted.mic.dispatch('click');
    assert.equal(mounted.say.hidden, false);
    input.value = 'already speaking';
    input.dispatch('input');
    assert.equal(mounted.say.hidden, true);
    resolveLate({ ok: true, platform: 'win32' });
    await new Promise((r) => setImmediate(r));
    assert.equal(mounted.say.hidden, true, 'late IPC resolution must not re-open status bubble after text input');
  }
});

test('Issue #464: voice_dictation.js and IPC bridges enforce authorized ants:start-voice-dictation, shell:false, windowsHide:true, and Win key release safety', async () => {
  // 1. Verify Win32 constant script safety invariants
  assert.match(voiceDictation.WIN32_VOICE_TYPING_PS_SCRIPT, /keybd_event\(0x5B,\s*\$scWin,\s*0x0001/);
  assert.match(voiceDictation.WIN32_VOICE_TYPING_PS_SCRIPT, /keybd_event\(0x48,\s*\$scH,\s*0x0000/);
  assert.match(voiceDictation.WIN32_VOICE_TYPING_PS_SCRIPT, /\}\s*finally\s*\{[\s\S]*keybd_event\(0x48,\s*\$scH,\s*0x0002[\s\S]*keybd_event\(0x5B,\s*\$scWin,\s*0x0003/);

  // 2. Win32 execFile contract: shell: false, windowsHide: true, stdin closed, de-duplicated concurrent calls
  let winRestored = 0;
  let winFocused = 0;
  let wcFocused = 0;
  const fakeMainWindow = {
    isDestroyed: () => false,
    isMinimized: () => winRestored === 0,
    restore: () => { winRestored += 1; },
    focus: () => { winFocused += 1; },
    webContents: { focus: () => { wcFocused += 1; } },
  };
  let execCalls = 0;
  let stdinEnded = false;
  let pendingCb = null;
  const winStarter = voiceDictation.createVoiceDictationStarter({
    platform: 'win32',
    getMainWindow: () => fakeMainWindow,
    env: { SystemRoot: 'C:\\Windows' },
    existsSyncFn: () => true,
    execFileFn: (file, args, opts, cb) => {
      execCalls += 1;
      assert.equal(file, 'C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe');
      assert.equal(opts.shell, false);
      assert.equal(opts.windowsHide, true);
      assert.ok(args.includes('-NoProfile'));
      assert.ok(args.includes('-NonInteractive'));
      assert.ok(args.includes('-InputFormat'));
      assert.equal(args[args.length - 1], voiceDictation.WIN32_VOICE_TYPING_PS_SCRIPT);
      pendingCb = cb;
      return {
        stdin: {
          end: () => { stdinEnded = true; },
        },
      };
    },
  });

  const p1 = winStarter();
  const p2 = winStarter();
  assert.equal(p1, p2, 'concurrent calls share in-flight promise');
  assert.equal(execCalls, 1);
  assert.equal(stdinEnded, true, 'child stdin must be ended immediately so PowerShell never waits on EOF');
  assert.equal(winRestored, 1);
  assert.ok(winFocused >= 1 && wcFocused >= 1);
  pendingCb(null, 'ANTS_VOICE_OK\r\n', '');
  const winRes = await p1;
  assert.deepEqual(winRes, { ok: true, platform: 'win32', method: 'win-h' });

  // 3. macOS Menu.sendActionToFirstResponder('startDictation:')
  let sentAction = '';
  const macStarter = voiceDictation.createVoiceDictationStarter({
    platform: 'darwin',
    getMainWindow: () => fakeMainWindow,
    menu: {
      sendActionToFirstResponder: (action) => { sentAction = action; },
    },
  });
  const macRes = await macStarter();
  assert.equal(sentAction, 'startDictation:');
  assert.deepEqual(macRes, { ok: true, platform: 'darwin', method: 'first-responder' });

  // 4. Linux & destroyed-window fallback
  const linuxStarter = voiceDictation.createVoiceDictationStarter({
    platform: 'linux',
    getMainWindow: () => fakeMainWindow,
  });
  assert.deepEqual(await linuxStarter(), { ok: false, platform: 'linux', unsupported: true });

  const noWinStarter = voiceDictation.createVoiceDictationStarter({
    platform: 'win32',
    getMainWindow: () => ({ isDestroyed: () => true }),
  });
  assert.deepEqual(await noWinStarter(), { ok: false, platform: 'win32', error: 'no-window' });

  // 5. main.js, preload.js, and platform_bridge.js IPC authorization & web unsupported contract
  const mainJs = fs.readFileSync(path.join(CLIENT_DIR, 'main.js'), 'utf8');
  const preloadJs = fs.readFileSync(path.join(CLIENT_DIR, 'preload.js'), 'utf8');
  const platformBridgeJs = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'platform_bridge.js'), 'utf8');
  assert.match(mainJs, /ipcMain\.handle\('ants:start-voice-dictation',\s*\(event\)\s*=>\s*\{\s*assertAuthorizedIpc\(event\);/);
  assert.match(preloadJs, /startVoiceDictation:\s*\(\)\s*=>\s*ipcRenderer\.invoke\('ants:start-voice-dictation'\)/);
  assert.match(platformBridgeJs, /async startVoiceDictation\(\)\s*\{\s*return\s*\{\s*ok:\s*false,\s*unsupported:\s*true\s*\};/);
});
