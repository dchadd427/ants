(function (root, factory) {
  const api = factory(
    (typeof root !== 'undefined' && root && root.AntsNameLetters) ||
      (typeof globalThis !== 'undefined' && globalThis.AntsNameLetters) ||
      null
  );
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  }
  if (typeof root !== 'undefined' && root) {
    root.AntsNameSheet = api;
  }
})(typeof window !== 'undefined' ? window : typeof self !== 'undefined' ? self : this, function (defaultNameLetters) {
  'use strict';

  const NICK_MIN = 3;
  const NICK_MAX = 16;
  const TAG_MIN = 2;
  const TAG_MAX = 5;
  const GUEST_DIGITS_KEY = 'ants.guest';
  const GUEST_NAME_KEY = 'ants.guestname';
  const GUEST_WELCOME_KEY = 'ants.guestwelcome';
  const DEFAULT_FALLBACK_GUEST_DIGITS = '482913';
  const DEFAULT_DEBOUNCE_MS = 280;
  const CHECK_OFFLINE_FALLBACK_MS = 2500;
  let memoryFallbackGuestDigits = '';
  const SIGN_CHARS = new Set([' ', '.', '_', '-', "'"]);
  const FOLD_MAP = {
    '\u2018': "'",
    '\u2019': "'",
    '\u02bc': "'",
    '\u2010': '-',
    '\u2011': '-',
    '\u2012': '-',
    '\u2013': '-',
    '\u2014': '-',
    '\u2015': '-',
  };

  const OFFLINE_RESERVED = new Set([
    'mod', 'admin', 'moderator', 'administrator', 'system', 'server', 'staff',
    'ants', 'antsbot', 'hub', 'everyone', 'here', 'owner', 'developer', 'dev',
    'host', 'gm', 'guest', 'player', 'computer', 'anonymous', 'null', 'undefined',
    'bot', 'bots', 'nobody', 'unknown',
  ]);

  const REFUSAL_WORDS = Object.freeze([
    'empty', 'short', 'long', 'chars', 'script', 'alphabets', 'reserved',
    'rude', 'staff', 'bot', 'taken', 'lookalike', 'soon', 'rate', 'busy',
    'nick', 'banned',
  ]);

  function getNL(override) {
    if (override) return override;
    if (typeof window !== 'undefined' && window.AntsNameLetters) return window.AntsNameLetters;
    if (typeof globalThis !== 'undefined' && globalThis.AntsNameLetters) return globalThis.AntsNameLetters;
    return defaultNameLetters;
  }

  function normalizeNameInput(raw) {
    if (typeof raw !== 'string') return '';
    let s = raw;
    try { s = s.normalize('NFC'); } catch (_err) {}
    let folded = '';
    for (let i = 0; i < s.length; i++) {
      const ch = s[i];
      folded += FOLD_MAP[ch] || ch;
    }
    return folded
      .replace(/[\s\u00a0\u1680\u2000-\u200a\u2028\u2029\u202f\u205f\u3000]+/g, ' ')
      .trim();
  }

  function countCodePoints(text) {
    if (typeof text !== 'string' || !text) return 0;
    let n = 0;
    for (let i = 0; i < text.length; i++) {
      const c = text.charCodeAt(i);
      if (c >= 0xd800 && c <= 0xdbff && i + 1 < text.length) {
        const d = text.charCodeAt(i + 1);
        if (d >= 0xdc00 && d <= 0xdfff) i++;
      }
      n++;
    }
    return n;
  }

  function formatCooldownRemaining(untilSec, nowSec) {
    const until = Number(untilSec) || 0;
    const now = Number.isFinite(nowSec) ? nowSec : Math.floor(Date.now() / 1000);
    const remain = Math.max(0, Math.ceil(until - now));
    if (remain <= 0) return '';
    if (remain >= 3600) {
      const hrs = Math.floor(remain / 3600);
      const mins = Math.floor((remain % 3600) / 60);
      return `Next change in ${hrs}h ${mins}m`;
    }
    if (remain >= 60) {
      const mins = Math.ceil(remain / 60);
      return `Next change in ${mins}m`;
    }
    return 'Next change in <1m';
  }

  function describeNameRefusal(why, field, untilSec, nowSec) {
    const code = String(why || '').trim().toLowerCase();
    const isTag = field === 'tag';
    switch (code) {
      case 'empty':
        return isTag
          ? 'Clan tag is optional \u2014 leave blank to remove it.'
          : 'Enter a nickname (3\u201316 characters).';
      case 'short':
        return isTag
          ? 'Too short \u2014 clan tags must be 2\u20135 letters or digits.'
          : 'Too short \u2014 nicknames must be at least 3 characters.';
      case 'long':
        return isTag
          ? 'Too long \u2014 clan tags can be at most 5 characters.'
          : 'Too long \u2014 nicknames can be at most 16 characters.';
      case 'chars':
        return isTag
          ? 'Use only letters or digits (2\u20135 characters).'
          : "Use letters, digits, spaces, or . _ - ' (start and end with a letter or digit, no double signs).";
      case 'script':
        return 'Only Latin or Cyrillic letters are supported in game names.';
      case 'alphabets':
        return 'Use one alphabet only (Latin or Cyrillic), not both.';
      case 'reserved':
        return isTag
          ? 'That clan tag is reserved \u2014 choose another.'
          : 'That nickname is reserved \u2014 choose another.';
      case 'rude':
        return isTag
          ? 'That clan tag is not allowed \u2014 choose another.'
          : 'That nickname is not allowed \u2014 choose another.';
      case 'staff':
        return 'That clan tag looks like a staff badge \u2014 choose another.';
      case 'bot':
        return 'That clan tag reads like a bot label \u2014 choose another.';
      case 'taken':
        return 'That nickname is already taken \u2014 choose another.';
      case 'lookalike':
        return 'Too similar to an existing nickname \u2014 choose another.';
      case 'soon': {
        const cd = formatCooldownRemaining(untilSec, nowSec);
        return cd
          ? `1 nickname change per 24h \u00b7 ${cd}.`
          : 'Nicknames can only be changed once every 24 hours.';
      }
      case 'rate':
        return 'Too many requests \u2014 wait a moment and try again.';
      case 'busy':
        return 'Server is busy right now \u2014 try again in a moment.';
      case 'nick':
        return 'Choose a nickname first before adding a clan tag.';
      case 'banned':
        return 'Your access to Ants & Uncles has been suspended.';
      default:
        return 'That value cannot be used right now.';
    }
  }

  function formatShownName(nick, tag) {
    const cleanNick = typeof nick === 'string' ? nick.trim() : '';
    const cleanTag = typeof tag === 'string' ? tag.trim() : '';
    if (!cleanNick) return '';
    return cleanTag ? `[${cleanTag}] ${cleanNick}` : cleanNick;
  }

  function formatGuestName(nick) {
    const cleanNick = typeof nick === 'string' ? nick.trim() : '';
    return cleanNick ? `${cleanNick} (Guest)` : '';
  }

  function isValidGuestDigits(raw) {
    return typeof raw === 'string' && /^[1-9][0-9]{5}$/.test(raw);
  }

  function cleanCustomGuestName(raw) {
    let s = typeof raw === 'string' ? raw.trim() : '';
    if (!s) return '';
    s = s.replace(/\s+\(Guest\)$/i, '').trim();
    if (!s || /^player$/i.test(s) || /^guest\s+[0-9]{6}$/i.test(s)) return '';
    return s;
  }

  function generateGuestDigits(cryptoOverride) {
    const c =
      cryptoOverride ||
      (typeof globalThis !== 'undefined' && globalThis.crypto) ||
      (typeof window !== 'undefined' && window.crypto) ||
      null;
    const RANGE = 900000;
    if (c && typeof c.getRandomValues === 'function') {
      const limit = Math.floor(0x100000000 / RANGE) * RANGE;
      const buf = new Uint32Array(1);
      for (let i = 0; i < 64; i++) {
        c.getRandomValues(buf);
        if (buf[0] < limit) {
          return String(100000 + (buf[0] % RANGE));
        }
      }
      return String(100000 + (buf[0] % RANGE));
    }
    return DEFAULT_FALLBACK_GUEST_DIGITS;
  }

  function getOrCreateGuestDigits(storageOverride, cryptoOverride) {
    let store = storageOverride;
    if (store === undefined) {
      try {
        store = typeof localStorage !== 'undefined' ? localStorage : null;
      } catch (_err) {
        store = null;
      }
    }
    let stored = null;
    let storageBroken = !store || typeof store.getItem !== 'function';
    if (!storageBroken) {
      try {
        stored = store.getItem(GUEST_DIGITS_KEY);
      } catch (_err) {
        storageBroken = true;
        stored = null;
      }
    }
    if (isValidGuestDigits(stored)) {
      return stored;
    }
    if (storageBroken && isValidGuestDigits(memoryFallbackGuestDigits)) {
      return memoryFallbackGuestDigits;
    }
    const digits = generateGuestDigits(cryptoOverride);
    if (!storageBroken && typeof store.setItem === 'function') {
      try {
        store.setItem(GUEST_DIGITS_KEY, digits);
        return digits;
      } catch (_err) {
        storageBroken = true;
      }
    }
    if (storageBroken) {
      if (!isValidGuestDigits(memoryFallbackGuestDigits)) {
        memoryFallbackGuestDigits = digits;
      }
      return memoryFallbackGuestDigits;
    }
    return digits;
  }

  function formatDefaultGuestName(digits) {
    const raw = digits === undefined || digits === null ? '' : String(digits).trim();
    const valid = isValidGuestDigits(raw) ? raw : DEFAULT_FALLBACK_GUEST_DIGITS;
    return `Guest ${valid}`;
  }

  function resolveGuestDisplayName(customName, digitsOrStorage, cryptoOverride) {
    const clean = cleanCustomGuestName(customName);
    if (clean) return formatGuestName(clean);
    let digits = '';
    if (typeof digitsOrStorage === 'string' || typeof digitsOrStorage === 'number') {
      const candidate = String(digitsOrStorage).trim();
      if (isValidGuestDigits(candidate)) digits = candidate;
    }
    if (!digits) {
      const store = digitsOrStorage && typeof digitsOrStorage === 'object' ? digitsOrStorage : undefined;
      digits = getOrCreateGuestDigits(store, cryptoOverride);
    }
    return formatDefaultGuestName(digits);
  }

  function getAvatarInitial(name, nameLettersOverride) {
    const raw = typeof name === 'string' ? name.trim() : '';
    if (!raw) return '?';
    const nl = getNL(nameLettersOverride);
    if (nl && typeof nl.initial === 'function') {
      const ch = nl.initial(raw);
      if (ch && ch !== '[') return ch;
    }
    const stripped = raw.replace(/^\[[^\]\s]{2,5}\]\s+/, '').trim();
    if (!stripped) return '?';
    const first = Array.from(stripped)[0];
    return first ? first.toUpperCase() : '?';
  }

  function appendFormattedName(doc, container, rawName, explicitTag, nameLettersOverride) {
    if (!doc || !container) return container;
    const nl = getNL(nameLettersOverride);
    const nameStr = typeof rawName === 'string' ? rawName : '';
    const cleanTag = typeof explicitTag === 'string' ? explicitTag.trim() : '';
    const parts = nl && typeof nl.split === 'function'
      ? nl.split(nameStr)
      : (() => {
          let t = '';
          let g = '';
          let rest = nameStr;
          const tm = /^\[([^\]\s]{2,5})\] (.+)$/.exec(rest);
          if (tm) { t = `[${tm[1]}]`; rest = tm[2]; }
          const gm = /^(.+?)( \(Guest\))$/.exec(rest);
          if (gm) { rest = gm[1]; g = gm[2]; }
          return { tag: t, name: rest, guest: g };
        })();

    const tagLabel = parts.tag || (cleanTag ? `[${cleanTag}]` : '');
    if (tagLabel) {
      const tagSpan = doc.createElement('span');
      tagSpan.className = 'nm-tag';
      tagSpan.textContent = tagLabel;
      container.appendChild(tagSpan);
      container.appendChild(doc.createTextNode(' '));
    }
    container.appendChild(doc.createTextNode(parts.name || nameStr));
    if (parts.guest) {
      const guestSpan = doc.createElement('span');
      guestSpan.className = 'nm-guest';
      guestSpan.textContent = parts.guest;
      container.appendChild(guestSpan);
    }
    return container;
  }

  function validateGuestOffline(raw, nameLettersOverride) {
    const nl = getNL(nameLettersOverride);
    const name = normalizeNameInput(raw);
    if (!name) return { ok: false, why: 'empty', name: '' };
    const chars = Array.from(name);
    let hasLetter = false;
    const alphabets = new Set();
    let otherBad = false;

    for (let i = 0; i < chars.length; i++) {
      const ch = chars[i];
      const cp = ch.codePointAt(0);
      const isAsciiDigit = cp >= 0x30 && cp <= 0x39;
      const alpha = nl && typeof nl.alphabetOf === 'function'
        ? nl.alphabetOf(cp)
        : ((cp >= 0x41 && cp <= 0x5a) || (cp >= 0x61 && cp <= 0x7a) ? 0 : -1);
      if (alpha >= 0) {
        hasLetter = true;
        alphabets.add(alpha);
        continue;
      }
      if (isAsciiDigit || SIGN_CHARS.has(ch)) continue;
      if (/\p{L}/u.test(ch)) {
        return { ok: false, why: 'script', name: '' };
      }
      otherBad = true;
    }
    if (otherBad) return { ok: false, why: 'chars', name: '' };
    if (chars.length < NICK_MIN) return { ok: false, why: 'short', name: '' };
    if (chars.length > NICK_MAX) return { ok: false, why: 'long', name: '' };
    if (alphabets.size > 1) return { ok: false, why: 'alphabets', name: '' };

    const isLetterOrDigit = (ch) => {
      const cp = ch.codePointAt(0);
      if (cp >= 0x30 && cp <= 0x39) return true;
      return nl && typeof nl.alphabetOf === 'function'
        ? nl.alphabetOf(cp) >= 0
        : (cp >= 0x41 && cp <= 0x5a) || (cp >= 0x61 && cp <= 0x7a);
    };
    if (!isLetterOrDigit(chars[0]) || !isLetterOrDigit(chars[chars.length - 1])) {
      return { ok: false, why: 'chars', name: '' };
    }
    if (!hasLetter) return { ok: false, why: 'chars', name: '' };
    for (let i = 0; i + 1 < chars.length; i++) {
      if (SIGN_CHARS.has(chars[i]) && SIGN_CHARS.has(chars[i + 1])) {
        return { ok: false, why: 'chars', name: '' };
      }
    }
    const stripped = name.toLowerCase().replace(/[ ._'-]/g, '');
    if (OFFLINE_RESERVED.has(stripped) || /^guest[0-9]*$/.test(stripped)) {
      return { ok: false, why: 'reserved', name: '' };
    }
    return { ok: true, why: '', name, shown: formatGuestName(name) };
  }

  function createSvgIcon(doc, kind) {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = doc.createElementNS ? doc.createElementNS(ns, 'svg') : doc.createElement('svg');
    if (svg.setAttribute) {
      svg.setAttribute('viewBox', '0 0 16 16');
      svg.setAttribute('fill', 'none');
      svg.setAttribute('stroke', 'currentColor');
      svg.setAttribute('stroke-width', '2');
      svg.setAttribute('stroke-linecap', 'round');
      svg.setAttribute('stroke-linejoin', 'round');
      svg.setAttribute('aria-hidden', 'true');
    }
    if (!doc.createElementNS) return svg;
    if (kind === 'check') {
      const p = doc.createElementNS(ns, 'path');
      p.setAttribute('d', 'M3.2 8.4L6.4 11.6L12.8 4.6');
      svg.appendChild(p);
    } else if (kind === 'lock') {
      const r = doc.createElementNS(ns, 'rect');
      r.setAttribute('x', '3.5');
      r.setAttribute('y', '7.2');
      r.setAttribute('width', '9');
      r.setAttribute('height', '6.3');
      r.setAttribute('rx', '1.4');
      const s = doc.createElementNS(ns, 'path');
      s.setAttribute('d', 'M5.5 7.2V5.3a2.5 2.5 0 0 1 5 0v1.9');
      svg.appendChild(r);
      svg.appendChild(s);
    } else if (kind === 'error') {
      const p1 = doc.createElementNS(ns, 'path');
      p1.setAttribute('d', 'M4.5 4.5L11.5 11.5');
      const p2 = doc.createElementNS(ns, 'path');
      p2.setAttribute('d', 'M11.5 4.5L4.5 11.5');
      svg.appendChild(p1);
      svg.appendChild(p2);
    }
    return svg;
  }

  function createNameSheetController(ctx) {
    const doc = (ctx && ctx.document) || (typeof document !== 'undefined' ? document : null);
    const win = (ctx && ctx.window) || (typeof window !== 'undefined' ? window : null);
    const $ = (id) => (doc ? doc.getElementById(id) : null);
    const nowMs = (ctx && typeof ctx.nowMs === 'function') ? ctx.nowMs : () => Date.now();
    const nowSec = () => Math.floor(nowMs() / 1000);
    const debounceMs = (ctx && typeof ctx.debounceMs === 'number' && ctx.debounceMs >= 0)
      ? ctx.debounceMs
      : DEFAULT_DEBOUNCE_MS;
    const setTimer = (ctx && typeof ctx.setTimeout === 'function') ? ctx.setTimeout : setTimeout;
    const clearTimer = (ctx && typeof ctx.clearTimeout === 'function') ? ctx.clearTimeout : clearTimeout;
    const setTick = (ctx && typeof ctx.setInterval === 'function') ? ctx.setInterval : setInterval;
    const clearTick = (ctx && typeof ctx.clearInterval === 'function') ? ctx.clearInterval : clearInterval;

    let isOpen = false;
    let mode = 'guest'; // 'signed' | 'guest'
    let firstTimeMode = false;
    let pendingStartTutorial = false;
    let baselineNick = '';
    let baselineTag = '';
    let baselineHasNick = false;
    let baselineDisplay = '';
    let baselineRole = 'none';
    let baselineAvatarUrl = '';
    let renderedAvatarKey = '';
    let failedAvatarUrl = '';
    let cooldownUntilSec = 0;

    let seq = 0;
    let latestCheckSeq = 0;
    let pendingSaveSeq = 0;
    let debounceTimer = null;
    let fallbackTimer = null;
    let cooldownTimer = null;
    let checkInFlight = false;
    let saveInFlight = false;
    let lastNickOk = false;
    let lastTagOk = true;
    let lastCheckOk = false;
    let lastShown = '';
    let lastNickMsg = '';
    let lastNickTone = 'muted'; // 'muted' | 'ok' | 'error' | 'warn'
    let lastTagMsg = '2\u20135 letters or digits \u00b7 Case preserved \u00b7 Change anytime';
    let lastTagTone = 'muted';
    let bannerMsg = '';
    let wired = false;

    function clearNode(node) {
      while (node && node.firstChild) node.removeChild(node.firstChild);
    }

    function readUser() {
      const raw = ctx && typeof ctx.getUser === 'function' ? ctx.getUser() : null;
      if (raw && raw.signedIn) {
        return {
          signedIn: true,
          name: typeof raw.name === 'string' ? raw.name.trim() : '',
          nick: typeof raw.nick === 'string' ? raw.nick.trim() : '',
          tag: typeof raw.tag === 'string' ? raw.tag.trim() : '',
          role: typeof raw.role === 'string' ? raw.role : 'none',
          avatarUrl: typeof raw.avatarUrl === 'string' ? raw.avatarUrl : '',
          nickat: Number.isFinite(raw.nickat) ? raw.nickat : 0,
          nickfree: Number.isFinite(raw.nickfree) ? raw.nickfree : 0,
        };
      }
      const rawGuestName = ctx && typeof ctx.getGuestName === 'function' ? String(ctx.getGuestName() || '').trim() : '';
      const guestName = cleanCustomGuestName(rawGuestName);
      return {
        signedIn: false,
        name: guestName,
        nick: guestName,
        tag: '',
        role: 'none',
        avatarUrl: '',
        nickat: 0,
        nickfree: 0,
      };
    }

    function resolveDefaultGuestLabel() {
      if (ctx && typeof ctx.getDefaultGuestName === 'function') {
        const provided = String(ctx.getDefaultGuestName() || '').trim();
        if (provided) return provided;
      }
      return formatDefaultGuestName(getOrCreateGuestDigits());
    }

    function isNickLocked() {
      return mode === 'signed' && baselineHasNick && cooldownUntilSec > nowSec();
    }

    function getCurrentInputs() {
      const nickInput = $('nameSheetNickInput');
      const tagInput = $('nameSheetTagInput');
      const rawNick = isNickLocked() ? baselineNick : (nickInput ? nickInput.value : '');
      const rawTag = mode === 'signed' && tagInput ? tagInput.value : '';
      return {
        rawNick,
        rawTag,
        normNick: normalizeNameInput(rawNick),
        normTag: normalizeNameInput(rawTag),
      };
    }

    function hasChanges() {
      const { normNick, normTag } = getCurrentInputs();
      if (mode === 'guest') {
        if (firstTimeMode) return Boolean(normNick);
        return Boolean(normNick) && normNick !== baselineNick;
      }
      if (!baselineHasNick) {
        return Boolean(normNick);
      }
      if (isNickLocked()) {
        return normTag !== baselineTag;
      }
      return normNick !== baselineNick || normTag !== baselineTag;
    }

    function clearTimers() {
      if (debounceTimer) { clearTimer(debounceTimer); debounceTimer = null; }
      if (fallbackTimer) { clearTimer(fallbackTimer); fallbackTimer = null; }
    }

    function stopCooldownTicker() {
      if (cooldownTimer) { clearTick(cooldownTimer); cooldownTimer = null; }
    }

    function startCooldownTicker() {
      stopCooldownTicker();
      if (!isNickLocked()) return;
      cooldownTimer = setTick(() => {
        if (!isOpen) {
          stopCooldownTicker();
          return;
        }
        if (!isNickLocked()) {
          stopCooldownTicker();
          syncLockedUi();
          scheduleCheck(true);
        } else {
          updateCooldownBadge();
        }
      }, 30000);
    }

    function updateCooldownBadge() {
      const badge = $('nameSheetCooldownBadge');
      if (!badge) return;
      if (isNickLocked()) {
        const text = formatCooldownRemaining(cooldownUntilSec, nowSec());
        badge.textContent = text || 'Cooldown active';
        badge.classList.remove('hidden');
      } else {
        badge.textContent = '';
        badge.classList.add('hidden');
      }
    }

    function syncLockedUi() {
      const locked = isNickLocked();
      const nickInput = $('nameSheetNickInput');
      const nickWrap = $('nameSheetNickWrap');
      const lockedPill = $('nameSheetNickLockedPill');
      const tagEditPill = $('nameSheetTagEditablePill');
      const saveBtn = $('btnSaveNameSheet');

      updateCooldownBadge();
      if (nickInput) {
        nickInput.readOnly = locked;
        nickInput.disabled = locked;
        if (locked) nickInput.value = baselineNick;
      }
      if (nickWrap) nickWrap.classList.toggle('is-locked', locked);
      if (lockedPill) lockedPill.classList.toggle('hidden', !locked);
      if (tagEditPill) tagEditPill.classList.toggle('hidden', !(mode === 'signed' && locked));
      if (saveBtn) {
        if (saveInFlight) {
          saveBtn.textContent = 'Saving...';
        } else if (firstTimeMode) {
          saveBtn.textContent = 'Save & Enter Lobby';
        } else if (mode === 'guest') {
          saveBtn.textContent = 'Save Name';
        } else if (locked) {
          saveBtn.textContent = 'Save Tag';
        } else {
          saveBtn.textContent = 'Save Name & Tag';
        }
      }
      const tutSaveBtn = $('btnSaveNameSheetTutorial');
      if (tutSaveBtn) {
        tutSaveBtn.classList.toggle('hidden', !firstTimeMode);
        tutSaveBtn.textContent = saveInFlight && pendingStartTutorial ? 'Starting...' : 'Save & Start Tutorial';
      }
      if (locked) {
        lastNickOk = true;
        lastNickTone = 'warn';
        lastNickMsg = '1 nickname change per 24h \u00b7 Clan tag unaffected';
      }
    }

    function renderPreview() {
      const { normNick, normTag } = getCurrentInputs();
      const customGuestPreview = mode === 'guest' ? (normNick || baselineNick) : '';
      const showGuestSuffix = mode === 'guest' && Boolean(customGuestPreview);
      const displayNick = mode === 'guest'
        ? (customGuestPreview || resolveDefaultGuestLabel())
        : (normNick || baselineNick || baselineDisplay || resolveDefaultGuestLabel());
      const displayTag = mode === 'signed' ? normTag : '';

      const av = $('nameSheetPreviewAvatar');
      if (av) {
        av.classList.toggle('is-guest', mode === 'guest');
        const initial = getAvatarInitial(displayNick);
        const useImg = mode === 'signed' && Boolean(baselineAvatarUrl) && failedAvatarUrl !== baselineAvatarUrl;
        const desiredKey = useImg ? `img:${baselineAvatarUrl}` : `txt:${initial}`;
        const hasRenderedContent = Boolean(av.firstChild || av.textContent);
        if (renderedAvatarKey !== desiredKey || !hasRenderedContent) {
          clearNode(av);
          renderedAvatarKey = desiredKey;
          if (useImg) {
            const targetUrl = baselineAvatarUrl;
            const img = doc.createElement('img');
            img.alt = displayNick;
            img.onerror = () => {
              failedAvatarUrl = targetUrl;
              if (renderedAvatarKey !== desiredKey) return;
              const cur = getCurrentInputs();
              const curNick = mode === 'guest'
                ? (cur.normNick || baselineNick || resolveDefaultGuestLabel())
                : (cur.normNick || baselineNick || baselineDisplay || resolveDefaultGuestLabel());
              const curInitial = getAvatarInitial(curNick);
              clearNode(av);
              renderedAvatarKey = `txt:${curInitial}`;
              av.appendChild(doc.createTextNode(curInitial));
            };
            img.src = targetUrl;
            av.appendChild(img);
          } else {
            av.appendChild(doc.createTextNode(initial));
          }
        } else if (useImg) {
          const existingImg = av.firstChild;
          if (existingImg && existingImg.tagName === 'IMG' && existingImg.alt !== displayNick) {
            existingImg.alt = displayNick;
          }
        }
      }

      const tagEl = $('nameSheetPreviewTag');
      if (tagEl) {
        if (displayTag) {
          tagEl.textContent = `[${displayTag}]`;
          tagEl.classList.remove('hidden');
        } else {
          tagEl.textContent = '';
          tagEl.classList.add('hidden');
        }
      }

      const nickEl = $('nameSheetPreviewNick');
      if (nickEl) nickEl.textContent = displayNick;

      const guestEl = $('nameSheetPreviewGuest');
      if (guestEl) {
        guestEl.textContent = showGuestSuffix ? '(Guest)' : '';
        guestEl.classList.toggle('hidden', !showGuestSuffix);
      }

      const roleEl = $('nameSheetPreviewRole');
      if (roleEl) {
        const r = String(baselineRole || '').toLowerCase();
        if (mode === 'signed' && (r === 'admin' || r === 'owner')) {
          roleEl.textContent = 'ADMIN';
          roleEl.className = 'role-badge admin';
        } else if (mode === 'signed' && (r === 'mod' || r === 'moderator')) {
          roleEl.textContent = 'MOD';
          roleEl.className = 'role-badge mod';
        } else {
          roleEl.textContent = '';
          roleEl.className = 'role-badge hidden';
        }
      }

      const noteEl = $('nameSheetPreviewNote');
      if (noteEl) {
        if (mode === 'guest') {
          noteEl.textContent = 'Shown with (Guest) in lobbies and matches. Saved on this device.';
        } else {
          noteEl.textContent = 'Avatar initial always uses your nickname\u2019s first letter (never "["). Clan tag displays dimmer before your name.';
        }
      }
    }

    function renderCountersAndStatus() {
      const { normNick, normTag } = getCurrentInputs();
      const nickCount = $('nameSheetNickCount');
      const nickLen = countCodePoints(normNick);
      if (nickCount) {
        nickCount.textContent = `${nickLen} / ${NICK_MAX}`;
        nickCount.classList.toggle('is-over', nickLen > NICK_MAX);
      }

      const tagCount = $('nameSheetTagCount');
      const tagLen = countCodePoints(normTag);
      if (tagCount) {
        tagCount.textContent = `${tagLen} / ${TAG_MAX}`;
        tagCount.classList.toggle('is-over', tagLen > TAG_MAX);
      }

      const tagPill = $('nameSheetTagPreviewPill');
      if (tagPill) {
        if (normTag) {
          tagPill.textContent = `[${normTag}]`;
          tagPill.classList.remove('hidden');
        } else {
          tagPill.textContent = '';
          tagPill.classList.add('hidden');
        }
      }

      const clearTagBtn = $('btnClearNameSheetTag');
      if (clearTagBtn) {
        clearTagBtn.disabled = saveInFlight || !normTag;
      }

      const nickWrap = $('nameSheetNickWrap');
      const nickIcon = $('nameSheetNickStateIcon');
      const locked = isNickLocked();
      if (nickWrap) {
        nickWrap.classList.toggle('is-locked', locked);
        nickWrap.classList.toggle('is-valid', !locked && lastNickTone === 'ok');
        nickWrap.classList.toggle('is-error', !locked && lastNickTone === 'error');
      }
      if (nickIcon) {
        clearNode(nickIcon);
        nickIcon.className = 'ns-field-icon';
        if (locked) {
          nickIcon.classList.add('is-locked');
          nickIcon.appendChild(createSvgIcon(doc, 'lock'));
        } else if (lastNickTone === 'ok') {
          nickIcon.classList.add('is-ok');
          nickIcon.appendChild(createSvgIcon(doc, 'check'));
        } else if (lastNickTone === 'error') {
          nickIcon.classList.add('is-error');
          nickIcon.appendChild(createSvgIcon(doc, 'error'));
        }
      }

      const nickStatus = $('nameSheetNickStatus');
      if (nickStatus) {
        nickStatus.textContent = lastNickMsg;
        nickStatus.className = `ns-status is-${lastNickTone}`;
      }

      const tagStatus = $('nameSheetTagStatus');
      if (tagStatus) {
        tagStatus.textContent = lastTagMsg;
        tagStatus.className = `ns-status is-${lastTagTone}`;
      }

      const tagWrap = $('nameSheetTagWrap');
      if (tagWrap) {
        tagWrap.classList.toggle('is-valid', mode === 'signed' && lastTagTone === 'ok' && Boolean(normTag));
        tagWrap.classList.toggle('is-error', mode === 'signed' && lastTagTone === 'error');
      }

      const banner = $('nameSheetBanner');
      if (banner) {
        if (bannerMsg) {
          banner.textContent = bannerMsg;
          banner.classList.remove('hidden');
        } else {
          banner.textContent = '';
          banner.classList.add('hidden');
        }
      }

      const saveBtn = $('btnSaveNameSheet');
      const canSave =
        !saveInFlight &&
        !checkInFlight &&
        !debounceTimer &&
        lastCheckOk &&
        hasChanges() &&
        (mode === 'guest' || (ctx && typeof ctx.isWsOpen === 'function' && ctx.isWsOpen()));
      if (saveBtn) {
        saveBtn.disabled = !canSave;
        if (saveInFlight) saveBtn.textContent = 'Saving...';
        else if (firstTimeMode) saveBtn.textContent = 'Save & Enter Lobby';
        else if (mode === 'guest') saveBtn.textContent = 'Save Name';
        else if (locked) saveBtn.textContent = 'Save Tag';
        else saveBtn.textContent = 'Save Name & Tag';
      }
      const tutSaveBtn = $('btnSaveNameSheetTutorial');
      if (tutSaveBtn) {
        tutSaveBtn.classList.toggle('hidden', !firstTimeMode);
        tutSaveBtn.disabled = !canSave;
        tutSaveBtn.textContent = saveInFlight && pendingStartTutorial ? 'Starting...' : 'Save & Start Tutorial';
      }
    }

    function applyOfflineGuestCheck() {
      const { rawNick } = getCurrentInputs();
      const res = validateGuestOffline(rawNick);
      checkInFlight = false;
      if (res.ok) {
        lastNickOk = true;
        lastTagOk = true;
        lastCheckOk = true;
        lastShown = res.shown || formatGuestName(res.name);
        lastNickTone = 'ok';
        lastNickMsg = 'Looks good \u00b7 Saved locally on this device (offline check)';
      } else {
        lastNickOk = false;
        lastTagOk = true;
        lastCheckOk = false;
        lastShown = '';
        lastNickTone = res.why === 'empty' ? 'muted' : 'error';
        lastNickMsg = describeNameRefusal(res.why, 'nick');
      }
      renderPreview();
      renderCountersAndStatus();
    }

    function sendCheckNow() {
      clearTimers();
      if (!isOpen || saveInFlight) return;
      const { rawNick, rawTag, normNick, normTag } = getCurrentInputs();
      bannerMsg = '';

      if (mode === 'guest') {
        if (!normNick) {
          checkInFlight = false;
          lastNickOk = false;
          lastCheckOk = false;
          lastNickTone = 'muted';
          lastNickMsg = '3\u201316 characters \u00b7 Shown with (Guest)';
          renderPreview();
          renderCountersAndStatus();
          return;
        }
        const wsOpen = Boolean(ctx && typeof ctx.isWsOpen === 'function' && ctx.isWsOpen());
        if (!wsOpen) {
          applyOfflineGuestCheck();
          return;
        }
        const reqId = ++seq;
        latestCheckSeq = reqId;
        checkInFlight = true;
        lastNickTone = 'muted';
        lastNickMsg = 'Checking availability...';
        renderPreview();
        renderCountersAndStatus();
        const sent = ctx && typeof ctx.sendWsFrame === 'function'
          ? ctx.sendWsFrame({ t: 'name', r: reqId, guest: true, nick: rawNick })
          : false;
        if (!sent) {
          applyOfflineGuestCheck();
          return;
        }
        fallbackTimer = setTimer(() => {
          fallbackTimer = null;
          if (isOpen && checkInFlight && latestCheckSeq === reqId && mode === 'guest') {
            applyOfflineGuestCheck();
          }
        }, CHECK_OFFLINE_FALLBACK_MS);
        return;
      }

      // Signed-in check
      const wsOpen = Boolean(ctx && typeof ctx.isWsOpen === 'function' && ctx.isWsOpen());
      if (!wsOpen) {
        checkInFlight = false;
        lastCheckOk = false;
        bannerMsg = 'Reconnecting to server \u2014 name changes require an active connection.';
        renderPreview();
        renderCountersAndStatus();
        return;
      }

      if (!normNick && !isNickLocked()) {
        checkInFlight = false;
        lastNickOk = false;
        lastCheckOk = false;
        lastNickTone = 'muted';
        lastNickMsg = 'Enter a nickname (3\u201316 characters).';
        lastTagTone = normTag ? 'error' : 'muted';
        lastTagMsg = normTag
          ? describeNameRefusal('nick', 'tag')
          : '2\u20135 letters or digits \u00b7 Case preserved \u00b7 Change anytime';
        renderPreview();
        renderCountersAndStatus();
        return;
      }

      const reqId = ++seq;
      latestCheckSeq = reqId;
      checkInFlight = true;
      if (!isNickLocked()) {
        lastNickTone = 'muted';
        lastNickMsg = 'Checking availability...';
      }
      if (normTag) {
        lastTagTone = 'muted';
        lastTagMsg = 'Checking clan tag...';
      } else {
        lastTagTone = 'muted';
        lastTagMsg = '2\u20135 letters or digits \u00b7 Case preserved \u00b7 Change anytime';
      }
      renderPreview();
      renderCountersAndStatus();

      const sent = ctx && typeof ctx.sendWsFrame === 'function'
        ? ctx.sendWsFrame({ t: 'name', r: reqId, nick: rawNick, tag: rawTag, save: false })
        : false;
      if (!sent) {
        checkInFlight = false;
        lastCheckOk = false;
        bannerMsg = 'Reconnecting to server \u2014 name changes require an active connection.';
        renderCountersAndStatus();
      }
    }

    function scheduleCheck(immediate) {
      clearTimers();
      if (!isOpen || saveInFlight) return;
      renderPreview();
      if (immediate) {
        sendCheckNow();
        return;
      }
      lastCheckOk = false;
      renderCountersAndStatus();
      debounceTimer = setTimer(() => {
        debounceTimer = null;
        sendCheckNow();
      }, debounceMs);
    }

    function triggerSave(saveOpts) {
      if (!isOpen || saveInFlight) return;
      if (debounceTimer) {
        // Flush pending check first instead of saving unvalidated text.
        sendCheckNow();
        return;
      }
      if (checkInFlight || !lastCheckOk || !hasChanges()) return;

      const startTutorial = Boolean(saveOpts && typeof saveOpts === 'object' && saveOpts.startTutorial === true);
      const { rawNick, rawTag, normNick } = getCurrentInputs();
      if (mode === 'guest') {
        const finalGuest = normNick;
        if (!finalGuest) return;
        baselineNick = finalGuest;
        if (ctx && typeof ctx.onSaveGuest === 'function') {
          ctx.onSaveGuest(finalGuest, formatGuestName(finalGuest));
        }
        close();
        if (ctx && typeof ctx.showToast === 'function') {
          ctx.showToast(`Name updated to ${formatGuestName(finalGuest)}.`);
        }
        if (startTutorial && ctx && typeof ctx.onStartTutorial === 'function') {
          ctx.onStartTutorial();
        }
        return;
      }

      const wsOpen = Boolean(ctx && typeof ctx.isWsOpen === 'function' && ctx.isWsOpen());
      if (!wsOpen) {
        bannerMsg = 'Reconnecting to server \u2014 name changes require an active connection.';
        renderCountersAndStatus();
        return;
      }

      const reqId = ++seq;
      pendingSaveSeq = reqId;
      pendingStartTutorial = startTutorial;
      saveInFlight = true;
      bannerMsg = '';
      renderCountersAndStatus();

      const sent = ctx && typeof ctx.sendWsFrame === 'function'
        ? ctx.sendWsFrame({ t: 'name', r: reqId, nick: rawNick, tag: rawTag, save: true })
        : false;
      if (!sent) {
        saveInFlight = false;
        pendingSaveSeq = 0;
        pendingStartTutorial = false;
        bannerMsg = 'Could not send save request \u2014 check your connection.';
        renderCountersAndStatus();
      }
    }

    function onNameFrame(msg) {
      if (!isOpen || !msg || typeof msg !== 'object') return;
      const r = typeof msg.r === 'number' ? msg.r : -1;
      const isSaveReply = saveInFlight && r === pendingSaveSeq;
      const isCheckReply = !saveInFlight && r === latestCheckSeq;
      if (!isSaveReply && !isCheckReply) return;

      if (fallbackTimer) { clearTimer(fallbackTimer); fallbackTimer = null; }
      checkInFlight = false;
      if (isSaveReply) {
        saveInFlight = false;
        pendingSaveSeq = 0;
      }

      const now = nowSec();
      // Top-level refusal (rate | banned | busy)
      if (!msg.ok && typeof msg.why === 'string' && msg.why) {
        if (isSaveReply) pendingStartTutorial = false;
        lastCheckOk = false;
        bannerMsg = describeNameRefusal(msg.why, 'top', null, now);
        renderPreview();
        renderCountersAndStatus();
        return;
      }

      bannerMsg = '';
      const nickField = msg.nick && typeof msg.nick === 'object' ? msg.nick : null;
      const tagField = msg.tag && typeof msg.tag === 'object' ? msg.tag : null;
      const { normNick, normTag } = getCurrentInputs();

      if (nickField) {
        lastNickOk = Boolean(nickField.ok);
        if (nickField.ok) {
          if (isNickLocked()) {
            lastNickTone = 'warn';
            lastNickMsg = '1 nickname change per 24h \u00b7 Clan tag unaffected';
          } else if (mode === 'guest') {
            lastNickTone = 'ok';
            lastNickMsg = 'Available \u00b7 Saved locally on this device';
          } else if (baselineHasNick && normNick === baselineNick) {
            lastNickTone = 'muted';
            lastNickMsg = 'Current nickname';
          } else if (!baselineHasNick) {
            lastNickTone = 'ok';
            lastNickMsg = 'Available \u00b7 First nickname is free (changes once every 24h after)';
          } else {
            lastNickTone = 'ok';
            lastNickMsg = 'Available \u00b7 Can be changed again in 24 hours';
          }
        } else {
          if (nickField.why === 'soon' && Number.isFinite(nickField.until) && nickField.until > now) {
            cooldownUntilSec = nickField.until;
            syncLockedUi();
            startCooldownTicker();
          }
          lastNickTone = nickField.why === 'soon' ? 'warn' : 'error';
          lastNickMsg = describeNameRefusal(nickField.why, 'nick', nickField.until, now);
        }
      }

      if (mode === 'signed') {
        if (tagField) {
          lastTagOk = Boolean(tagField.ok);
          if (tagField.ok) {
            lastTagTone = normTag ? 'ok' : 'muted';
            lastTagMsg = normTag
              ? 'Valid clan tag \u00b7 Case preserved \u00b7 Change anytime'
              : '2\u20135 letters or digits \u00b7 Case preserved \u00b7 Change anytime';
          } else {
            lastTagTone = 'error';
            lastTagMsg = describeNameRefusal(tagField.why, 'tag', null, now);
          }
        } else {
          lastTagOk = true;
          lastTagTone = 'muted';
          lastTagMsg = '2\u20135 letters or digits \u00b7 Case preserved \u00b7 Change anytime';
        }
      } else {
        lastTagOk = true;
      }

      lastCheckOk = Boolean(msg.ok);
      lastShown = typeof msg.shown === 'string' ? msg.shown : '';

      if (isSaveReply && msg.saved === true) {
        const savedShown = lastShown || formatShownName(normNick, normTag);
        const shouldStartTutorial = pendingStartTutorial;
        pendingStartTutorial = false;
        if (ctx && typeof ctx.onSavedSignedIn === 'function') {
          ctx.onSavedSignedIn(savedShown, normNick, normTag);
        }
        close();
        if (ctx && typeof ctx.showToast === 'function') {
          ctx.showToast(savedShown ? `Saved as ${savedShown}.` : 'Name & Clan Tag saved.');
        }
        if (shouldStartTutorial && ctx && typeof ctx.onStartTutorial === 'function') {
          ctx.onStartTutorial();
        }
        return;
      }
      if (isSaveReply) {
        pendingStartTutorial = false;
      }

      renderPreview();
      renderCountersAndStatus();
    }

    function onYouUpdated() {
      if (!isOpen) return;
      const user = readUser();
      if (mode === 'signed' && !user.signedIn) {
        close();
        return;
      }
      if (mode === 'guest' && user.signedIn) {
        open();
        return;
      }
      if (mode === 'signed') {
        const prevLocked = isNickLocked();
        baselineNick = user.nick || '';
        baselineHasNick = Boolean(user.nick);
        baselineTag = user.tag || '';
        baselineDisplay = user.name || '';
        baselineRole = user.role || 'none';
        baselineAvatarUrl = user.avatarUrl || '';
        if (failedAvatarUrl && failedAvatarUrl !== baselineAvatarUrl) failedAvatarUrl = '';
        cooldownUntilSec = user.nickfree || 0;
        const nowLocked = isNickLocked();
        syncLockedUi();
        if (nowLocked) startCooldownTicker();
        else stopCooldownTicker();
        if (prevLocked !== nowLocked) {
          scheduleCheck(true);
        } else {
          renderPreview();
          renderCountersAndStatus();
        }
      }
    }

    function open(options) {
      const overlay = $('nameSheetOverlay');
      if (!overlay) return;
      clearTimers();
      stopCooldownTicker();

      const openOpts = options && typeof options === 'object' ? options : {};
      firstTimeMode = openOpts.firstTime === true;
      pendingStartTutorial = false;

      const user = readUser();
      mode = user.signedIn ? 'signed' : 'guest';
      baselineHasNick = Boolean(user.signedIn && user.nick);
      baselineNick = user.signedIn ? (user.nick || '') : (user.name || '');
      baselineTag = user.signedIn ? (user.tag || '') : '';
      baselineDisplay = user.name || '';
      baselineRole = user.role || 'none';
      baselineAvatarUrl = user.avatarUrl || '';
      if (failedAvatarUrl && failedAvatarUrl !== baselineAvatarUrl) failedAvatarUrl = '';
      cooldownUntilSec = user.signedIn && user.nickfree > nowSec() ? user.nickfree : 0;

      checkInFlight = false;
      saveInFlight = false;
      pendingSaveSeq = 0;
      lastCheckOk = false;
      lastNickOk = false;
      lastTagOk = true;
      lastShown = '';
      bannerMsg = '';
      lastNickTone = 'muted';
      lastNickMsg = mode === 'guest'
        ? '3\u201316 characters \u00b7 Shown with (Guest)'
        : '3\u201316 characters \u00b7 Unique across Ants & Uncles';
      lastTagTone = 'muted';
      lastTagMsg = '2\u20135 letters or digits \u00b7 Case preserved \u00b7 Change anytime';

      const titleEl = $('nameSheetTitle');
      if (titleEl) {
        titleEl.textContent = mode === 'signed' ? 'Your Name & Clan Tag' : 'Your Name';
      }
      const subEl = $('nameSheetSubtitle');
      if (subEl) {
        clearNode(subEl);
        if (mode === 'signed') {
          subEl.appendChild(doc.createTextNode('Signed in with '));
          const pill = doc.createElement('span');
          pill.className = 'ns-discord-pill';
          pill.textContent = user.provider === 'local' ? 'a local account' : 'Discord';
          subEl.appendChild(pill);
        } else {
          subEl.textContent = 'Guest profile \u00b7 Saved locally on this device';
        }
      }

      const tagSection = $('nameSheetTagSection');
      if (tagSection) tagSection.classList.toggle('hidden', mode !== 'signed');
      const guestNotice = $('nameSheetGuestNotice');
      if (guestNotice) guestNotice.classList.toggle('hidden', mode !== 'guest');

      const nickInput = $('nameSheetNickInput');
      if (nickInput) {
        nickInput.placeholder = mode === 'guest' ? 'Pick a guest nickname...' : 'Choose your nickname...';
        nickInput.value = mode === 'signed'
          ? (baselineHasNick ? baselineNick : baselineDisplay)
          : baselineNick;
      }
      const tagInput = $('nameSheetTagInput');
      if (tagInput) {
        tagInput.value = mode === 'signed' ? baselineTag : '';
      }

      isOpen = true;
      if (mode === 'guest' && ctx && typeof ctx.onGuestSheetOpened === 'function') {
        ctx.onGuestSheetOpened();
      }
      overlay.classList.remove('hidden');
      const pill = $('profilePill');
      if (pill) pill.classList.add('active');

      syncLockedUi();
      if (isNickLocked()) startCooldownTicker();
      renderPreview();
      renderCountersAndStatus();

      // Run initial live check if there is initial text (e.g., claiming Discord name or editing tag during cooldown)
      if ((nickInput && nickInput.value.trim()) || isNickLocked()) {
        scheduleCheck(true);
      }

      const focusTarget = mode === 'signed' && isNickLocked() ? tagInput : nickInput;
      if (focusTarget && typeof focusTarget.focus === 'function') {
        setTimer(() => {
          if (isOpen && focusTarget && !focusTarget.disabled) {
            focusTarget.focus();
            if (typeof focusTarget.select === 'function' && !isNickLocked()) {
              focusTarget.select();
            }
          }
        }, 30);
      }
    }

    function close() {
      clearTimers();
      stopCooldownTicker();
      isOpen = false;
      firstTimeMode = false;
      pendingStartTutorial = false;
      checkInFlight = false;
      saveInFlight = false;
      pendingSaveSeq = 0;
      const overlay = $('nameSheetOverlay');
      if (overlay) overlay.classList.add('hidden');
      const tutSaveBtn = $('btnSaveNameSheetTutorial');
      if (tutSaveBtn) tutSaveBtn.classList.add('hidden');
      const pill = $('profilePill');
      if (pill) pill.classList.remove('active');
    }

    function wireEvents() {
      if (wired || !doc) return;
      wired = true;

      const closeBtn = $('btnCloseNameSheet');
      if (closeBtn) closeBtn.addEventListener('click', close);
      const cancelBtn = $('btnCancelNameSheet');
      if (cancelBtn) cancelBtn.addEventListener('click', close);
      const saveBtn = $('btnSaveNameSheet');
      if (saveBtn) saveBtn.addEventListener('click', () => triggerSave({ startTutorial: false }));
      const tutSaveBtn = $('btnSaveNameSheetTutorial');
      if (tutSaveBtn) tutSaveBtn.addEventListener('click', () => triggerSave({ startTutorial: true }));

      const overlay = $('nameSheetOverlay');
      if (overlay) {
        overlay.addEventListener('click', (ev) => {
          if (ev.target === overlay) close();
        });
      }

      const nickInput = $('nameSheetNickInput');
      if (nickInput) {
        nickInput.addEventListener('input', () => {
          if (isNickLocked()) return;
          scheduleCheck(false);
        });
        nickInput.addEventListener('keydown', (ev) => {
          if (ev.key === 'Enter') {
            ev.preventDefault();
            triggerSave();
          }
        });
      }

      const tagInput = $('nameSheetTagInput');
      if (tagInput) {
        tagInput.addEventListener('input', () => {
          scheduleCheck(false);
        });
        tagInput.addEventListener('keydown', (ev) => {
          if (ev.key === 'Enter') {
            ev.preventDefault();
            triggerSave();
          }
        });
      }

      const clearTagBtn = $('btnClearNameSheetTag');
      if (clearTagBtn) {
        clearTagBtn.addEventListener('click', () => {
          const inp = $('nameSheetTagInput');
          if (!inp || !inp.value) return;
          inp.value = '';
          scheduleCheck(true);
          if (typeof inp.focus === 'function') inp.focus();
        });
      }

      const guestDiscordBtn = $('btnNameSheetDiscordSignIn');
      if (guestDiscordBtn) {
        guestDiscordBtn.addEventListener('click', () => {
          if (ctx && typeof ctx.onTriggerDiscordLogin === 'function') {
            ctx.onTriggerDiscordLogin();
          }
        });
      }

      if (win && typeof win.addEventListener === 'function') {
        win.addEventListener('keydown', (ev) => {
          if (ev.key === 'Escape' && isOpen) {
            ev.preventDefault();
            close();
          }
        });
      }
    }

    return {
      wireEvents,
      open,
      close,
      isOpen: () => isOpen,
      onNameFrame,
      onYouUpdated,
      scheduleCheck,
      triggerSave,
      getState: () => ({
        isOpen,
        mode,
        firstTimeMode,
        baselineNick,
        baselineTag,
        baselineHasNick,
        cooldownUntilSec,
        isNickLocked: isNickLocked(),
        lastCheckOk,
        lastNickOk,
        lastTagOk,
        checkInFlight,
        saveInFlight,
        hasChanges: hasChanges(),
      }),
    };
  }

  return {
    NICK_MIN,
    NICK_MAX,
    TAG_MIN,
    TAG_MAX,
    GUEST_DIGITS_KEY,
    GUEST_NAME_KEY,
    GUEST_WELCOME_KEY,
    DEFAULT_DEBOUNCE_MS,
    REFUSAL_WORDS,
    normalizeNameInput,
    countCodePoints,
    formatCooldownRemaining,
    describeNameRefusal,
    formatShownName,
    formatGuestName,
    isValidGuestDigits,
    cleanCustomGuestName,
    generateGuestDigits,
    getOrCreateGuestDigits,
    formatDefaultGuestName,
    resolveGuestDisplayName,
    getAvatarInitial,
    appendFormattedName,
    validateGuestOffline,
    createNameSheetController,
  };
});
