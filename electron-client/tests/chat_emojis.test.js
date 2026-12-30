'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const chat = require('../renderer/chat_plus');
const talk = require('../renderer/chat_talk');

const REPO = path.join(__dirname, '..', '..');
const EMOJI_DIR = path.join(REPO, 'assets', 'ui_3d', 'emojis');
const ALL_CLASS_HEADS = ['ant', 'soldierant', 'bomberant', 'fireant', 'swimmerant', 'thiefant'];
const SHORTCODE_ONLY = ['soldierant', 'bomberant', 'fireant', 'swimmerant', 'thiefant', 'anthill', 'lunchbox', 'gg', 'gl', 'wp', 'ez'];
const TOP_TEN_HERO = ['ant', 'soldierant', 'bomberant', 'fireant', 'swimmerant', 'thiefant', 'bomb', 'anthill', 'pretzel', 'lunchbox'];

function render(text) {
  const nodes = [];
  const ownerDocument = {
    createTextNode: textContent => ({ textContent }),
    createElement(tag) {
      assert.equal(tag, 'img');
      return {};
    },
  };
  chat.appendEmojiText({ ownerDocument, appendChild: node => nodes.push(node) }, text);
  assert.equal(nodes.map(n => n.alt || n.textContent).join(''), text);
  return nodes.filter(n => n.src).map(n => n.src.split('/').pop().replace('.png', ''));
}

function pngInfo(file) {
  const b = fs.readFileSync(file);
  assert.equal(b.slice(1, 4).toString('latin1'), 'PNG');
  return { w: b.readUInt32BE(16), h: b.readUInt32BE(20), colorType: b[25] };
}

test('all 61 Nano Banana golden-glass PNGs exist on disk as 128x128 RGBA and are bundled cleanly', () => {
  const diskPngs = fs.readdirSync(EMOJI_DIR).filter(f => f.endsWith('.png')).map(f => f.slice(0, -4)).sort();
  assert.equal(diskPngs.length, 61, 'assets/ui_3d/emojis must hold all 61 golden-glass PNGs');
  assert.equal(chat.emojiNames.length, 61, 'chat_plus must register all 61 golden-glass emojis');
  assert.deepEqual([...chat.emojiNames].sort(), diskPngs, 'registered pack names match disk PNGs 1-to-1 with zero missing or orphan files');

  for (const name of chat.emojiNames) {
    const info = pngInfo(path.join(EMOJI_DIR, name + '.png'));
    assert.deepEqual([info.w, info.h, info.colorType], [128, 128, 6], name + '.png must be 128x128 RGBA');
  }

  // Verify top-10 hero placement: ALL 6 Ant Class Heads + Cylindrical Bomb + Anthill + Pretzel + Lunchbox
  assert.deepEqual(chat.emojiNames.slice(0, 10), TOP_TEN_HERO);

  // Verify Electron package.json extraResources bundles assets/ui_3d/emojis/*.png
  const pkg = JSON.parse(fs.readFileSync(path.join(REPO, 'electron-client', 'package.json'), 'utf8'));
  const assetsBundle = (pkg.build && pkg.build.extraResources || []).find(r => r.from === '../assets' && r.to === 'assets');
  assert.ok(assetsBundle && assetsBundle.filter.includes('**/*'), 'electron-client extraResources bundles ../assets/**/*');
  assert.ok(!assetsBundle.filter.some(f => f.includes('emojis')), 'extraResources filter must not exclude ui_3d/emojis');
});

test('all 61 shortcodes, aliases (:100:, :+1:, :-1:, class aliases), and all 50 Unicode equivalents round-trip', () => {
  assert.deepEqual(render(chat.emojiNames.map(name => ':' + name + ':').join('')), chat.emojiNames);
  assert.deepEqual(
    render(':+1: :-1: :100: :hundred: :worker: :soldier: :combatant: :bomber: :firefighter: :swimmer: :thief: :bandit: :o7: :glhf:'),
    ['thumbsup', 'thumbsdown', 'hundred', 'hundred', 'ant', 'soldierant', 'soldierant', 'bomberant', 'fireant', 'swimmerant', 'thiefant', 'thiefant', 'salute', 'gl']
  );
  assert.deepEqual(chat.ALLOWED_REACTIONS, [...'👍🔥😂🐜🏆💀']);

  const unicodeBacked = chat.emojiNames.filter(n => chat.emojiUnicode(n));
  assert.equal(unicodeBacked.length, 50, '50 golden-glass emojis map to standard Unicode equivalents');
  assert.deepEqual(chat.emojiNames.filter(n => !chat.emojiUnicode(n)), SHORTCODE_ONLY);
  assert.deepEqual(render(unicodeBacked.map(n => chat.emojiUnicode(n)).join('')), unicodeBacked);
  assert.deepEqual(render('🤣😉😍😅😈🫡👀🤫😴😵🥺😏👎💪💯🍿🥨💥🚀⚡🎯🧂💔👻🎉⏳⌛🪦👥🔓'), [
    'rofl', 'wink', 'hearteyes', 'sweat', 'devil', 'salute', 'eyes', 'shush', 'sleep', 'dizzy',
    'plead', 'smirk', 'thumbsdown', 'flex', 'hundred', 'popcorn', 'pretzel', 'explosion', 'rocket',
    'bolt', 'target', 'salt', 'brokenheart', 'ghost', 'party', 'hourglass', 'hourglass', 'rip', 'players', 'unlocked',
  ]);
  // Compound skin-tone / ZWJ sequences stay untouched
  assert.deepEqual(render('👍🏽 ❤️‍🔥'), []);
});

test('classic faces require boundaries and leave URLs and markup inert', () => {
  assert.deepEqual(render(':) :-) :D :-D <3 :( :-( B) >:( :O ;) ;-)'), [
    'lol', 'lol', 'lol', 'lol', 'heart', 'cry', 'cry', 'cool', 'angry', 'wow', 'wink', 'wink',
  ]);
  assert.deepEqual(render('https://play.playants.org https://play.playants.org/:ant:/🔥 hello:D aB) B)z'), []);
  assert.deepEqual(render('<img src=x onerror=alert(1)>:fire:<script>alert(1)</script> :../evil:'), ['fire']);
  assert.equal(chat.detectAutocompleteContext('try :thief', 10).kind, 'emoji');
  assert.equal(chat.detectAutocompleteContext('try :100', 8).kind, 'emoji');
  assert.equal(chat.detectAutocompleteContext('https://play.playants.org', 25), null);
});

test('motion defaults on, syncs both controls and persists off across reloads', () => {
  const controls = [{ matches: () => true }, {}];
  let disabled, change;
  const data = new Map();
  const win = {
    localStorage: { getItem: k => data.get(k), setItem: (k, v) => data.set(k, v) },
    document: {
      documentElement: { classList: { toggle(k, v) { assert.equal(k, 'no-emoji-anim'); disabled = v; } } },
      querySelectorAll: () => controls,
      addEventListener(k, fn) { if (k === 'change') change = fn; },
    },
  };
  chat.bindEmojiMotion(win);
  assert.equal(disabled, false);
  controls[0].checked = false;
  change({ target: controls[0] });
  assert.equal(data.get('ants_animated_emojis'), '0');
  assert.equal(controls[1].checked, false);
  chat.bindEmojiMotion(win);
  assert.equal(disabled, true);
});

test('all 6 ant-class heads + cylindrical bomb have keywords, art, and dedicated motion classes', () => {
  const css = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.css'), 'utf8');
  for (const name of ALL_CLASS_HEADS) {
    assert.ok(chat.emojiNames.includes(name), name + ' is in the pack');
    if (name === 'ant') {
      assert.equal(chat.emojiUnicode(name), '🐜', 'worker ant maps to 🐜');
    } else {
      assert.equal(chat.emojiUnicode(name), '', name + ' is shortcode-only');
    }
    const info = pngInfo(path.join(EMOJI_DIR, name + '.png'));
    assert.deepEqual([info.w, info.h, info.colorType], [128, 128, 6], name + '.png is 128x128 RGBA');
    assert.ok(chat.emojiKeywords(name).includes('ant') || chat.emojiKeywords(name).includes('ants'), name + ' matches ant search');
    assert.ok(css.includes('.emoji-' + name + ' {'), name + ' has its dedicated motion class');
  }
  const bomb = pngInfo(path.join(EMOJI_DIR, 'bomb.png'));
  assert.deepEqual([bomb.w, bomb.h, bomb.colorType], [128, 128, 6]);
});

// Minimal DOM harness for picker mounting, categorized tabs, search, Recent, and reaction mode.
function fakePage() {
  const doc = { listeners: {} };
  const storage = new Map();
  function node(tag) {
    const cls = new Set();
    const attrs = {};
    const n = {
      tagName: String(tag).toUpperCase(), nodeType: 1, children: [], parentNode: null, hidden: false, disabled: false,
      value: '', type: '', style: {}, dataset: {}, ownerDocument: doc, listeners: {}, _text: '',
      get firstChild() { return n.children[0] || null; },
      get className() { return [...cls].join(' '); },
      set className(v) { cls.clear(); String(v || '').split(/\s+/).filter(Boolean).forEach((c) => cls.add(c)); },
      get textContent() { return n.children.length ? n.children.map((c) => c.textContent).join('') : n._text; },
      set textContent(v) { n.children.forEach((c) => { c.parentNode = null; }); n.children = []; n._text = String(v); },
      classList: { add: (c) => cls.add(c), remove: (c) => cls.delete(c), contains: (c) => cls.has(c), toggle: (c, f) => (f === undefined ? (cls.has(c) ? cls.delete(c) : cls.add(c)) : (f ? cls.add(c) : cls.delete(c))) },
      setAttribute: (k, v) => { attrs[k] = String(v); },
      getAttribute: (k) => (k in attrs ? attrs[k] : null),
      removeAttribute: (k) => { delete attrs[k]; },
      detach() { if (n.parentNode) n.parentNode.children = n.parentNode.children.filter((c) => c !== n); n.parentNode = null; },
      appendChild(c) { c.detach && c.detach(); c.parentNode = n; n.children.push(c); return c; },
      removeChild(c) { c.detach && c.detach(); return c; },
      insertBefore(c, ref) {
        c.detach && c.detach();
        c.parentNode = n;
        const i = ref ? n.children.indexOf(ref) : -1;
        if (i < 0) n.children.push(c); else n.children.splice(i, 0, c);
        return c;
      },
      contains(t) { return t === n || n.children.some((c) => c.contains && c.contains(t)); },
      addEventListener(k, fn) { (n.listeners[k] = n.listeners[k] || []).push(fn); },
      getBoundingClientRect: () => ({ top: 500, left: 0, width: 400, right: 400, bottom: 540 }),
    };
    return n;
  }
  doc.createElement = (t) => node(t);
  doc.createElementNS = (_ns, t) => node(t);
  doc.createTextNode = (t) => {
    const tn = {
      nodeType: 3,
      textContent: String(t),
      parentNode: null,
      detach() {
        if (tn.parentNode) tn.parentNode.children = tn.parentNode.children.filter((c) => c !== tn);
        tn.parentNode = null;
      },
    };
    return tn;
  };
  doc.addEventListener = () => {};
  doc.removeEventListener = () => {};
  doc.documentElement = node('html');
  doc.body = node('body');
  const win = {
    AntsChatPlus: chat, innerWidth: 1280, innerHeight: 800, addEventListener: () => {},
    localStorage: {
      getItem: (k) => (storage.has(k) ? storage.get(k) : null),
      setItem: (k, v) => storage.set(k, String(v)),
    },
    navigator: { userAgent: 'Chrome/130', language: 'en-US' },
  };
  return { doc, win, node, storage };
}
function walk(n, fn) { fn(n); (n.children || []).forEach((c) => walk(c, fn)); }
function find(root, pred) { const out = []; walk(root, (n) => { if (n.nodeType === 1 && pred(n)) out.push(n); }); return out; }
function fire(n, type, ev) { (n.listeners[type] || []).forEach((fn) => fn(ev || { preventDefault() {}, stopPropagation() {}, target: n })); }
function imgNames(button) { return button.children.filter((c) => c.src).map((c) => c.src.split('/').pop().replace('.png', '')); }

function mountPicker() {
  const page = fakePage();
  const form = page.node('form'), field = page.node('textarea'), send = page.node('button');
  send.type = 'submit'; form.appendChild(field); form.appendChild(send);
  const ctrl = talk.mount({ doc: page.doc, win: page.win, dock: { root: form, field }, send, limit: 300, emoji: true });
  return { page, form, field, ctrl };
}
const cellsOf = (pick) => find(pick, (n) => n.classList.contains('gt-e'));
const tabsOf = (pick) => find(pick, (n) => n.classList.contains('gt-tab'));

test('picker renders strictly custom golden-glass icons across categorized tabs with zero stock OS emoji sheet', () => {
  const { form, ctrl } = mountPicker();
  const tab = talk.table();
  assert.equal(tab.all.length, 61, 'chat_talk table carries strictly the 61 golden-glass pack items');
  assert.equal(tab.groups.length, 3, 'chat_talk organizes the pack into 3 clean categories');
  assert.deepEqual(tab.groups.map(g => g.id), ['ants', 'reactions', 'hype']);
  assert.deepEqual(tab.all.map(it => it.id), [...chat.emojiNames], 'chat_talk order matches chat_plus 1-to-1');

  // Ensure legacy flat OS category tabs (Smileys, People, Animals, Travel, Objects, Symbols) are completely gone
  const talkSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_talk.js'), 'utf8');
  for (const legacyCat of ['Smileys', 'Animals and nature', 'Travel and places', '@1F600']) {
    assert.ok(!talkSrc.includes(legacyCat), `legacy OS Unicode table marker "${legacyCat}" must be gone`);
  }

  fire(ctrl.emoji, 'click');
  assert.equal(ctrl.pick.hidden, false);

  // Default All tab shows all 61 golden-glass icons, with the 6 Ant Class Heads + Bomb + Anthill + Pretzel + Lunchbox first
  const allCells = cellsOf(ctrl.pick);
  assert.equal(allCells.length, 61);
  assert.deepEqual(allCells.slice(0, 10).map(c => c.getAttribute('data-emoji')), TOP_TEN_HERO);
  for (const cell of allCells) {
    const imgs = imgNames(cell);
    assert.equal(imgs.length, 1, 'every picker cell must contain an img.ants-emoji');
    assert.equal(cell.children.some(ch => ch.nodeType === 3), false, 'zero plain text Unicode nodes inside picker cells');
  }

  // Category tabs filter cleanly: Ants & Game (18), Reactions (26), Hype & Callouts (17)
  const tabs = tabsOf(ctrl.pick);
  assert.deepEqual(tabs.map(t => t.getAttribute('data-tab')), ['recent', 'all', 'ants', 'reactions', 'hype']);
  fire(tabs[2], 'click');
  assert.equal(cellsOf(ctrl.pick).length, 18);
  fire(tabs[3], 'click');
  assert.equal(cellsOf(ctrl.pick).length, 26);
  fire(tabs[4], 'click');
  assert.equal(cellsOf(ctrl.pick).length, 17);

  // Hover preview shows the golden-glass icon, title, and shortcode hint
  const firstHype = cellsOf(ctrl.pick)[0];
  fire(firstHype, 'mouseover');
  const big = find(ctrl.pick, (n) => /\bgt-big\b/.test(n.className))[0];
  assert.deepEqual(imgNames(big), ['gg']);
  assert.equal(form.children.includes(ctrl.pick), true, 'composer mode keeps picker inside composer');
});

test('picker live search matches all 61 golden-glass names, aliases, keywords, and Unicode, inserting shortcodes & saving Recent', () => {
  const { page, field, ctrl } = mountPicker();
  // Seed legacy hex codepoint (1F525 = 🔥) in localStorage to verify clean migration into golden-glass Recent
  page.storage.set('ants.emoji.recent', '1F525');

  fire(ctrl.emoji, 'click');
  const q = find(ctrl.pick, (n) => /\bgt-q\b/.test(n.className))[0];
  const hitsFor = (text) => { q.value = text; fire(q, 'input'); return cellsOf(ctrl.pick).map((c) => c.getAttribute('aria-label')); };

  assert.ok(hitsFor('thief').includes(':thiefant:'));
  assert.ok(hitsFor('bandit').includes(':thiefant:'));
  assert.ok(hitsFor('bomber').includes(':bomberant:'));
  assert.ok(hitsFor('swimmer').includes(':swimmerant:'));
  assert.ok(hitsFor('soldier').includes(':soldierant:'));
  assert.ok(hitsFor('combatant').includes(':soldierant:'));
  assert.ok(hitsFor('firefighter').includes(':fireant:'));
  assert.ok(hitsFor('100').includes(':hundred:'));
  assert.ok(hitsFor('o7').includes(':salute:'));
  assert.ok(hitsFor('glhf').includes(':gl:'));
  assert.ok(hitsFor('🤣').includes(':rofl:'));

  const antHits = hitsFor('ant');
  for (const name of ALL_CLASS_HEADS) assert.ok(antHits.includes(':' + name + ':'), '"ant" finds ' + name);
  assert.ok(antHits.includes(':anthill:'), '"ant" finds :anthill:');

  hitsFor('thiefant');
  const thiefBtn = cellsOf(ctrl.pick)[0];
  assert.deepEqual(imgNames(thiefBtn), ['thiefant']);
  fire(thiefBtn, 'click');
  assert.equal(field.value, ':thiefant:');

  // Switch to Recent tab: must contain both newly picked :thiefant: and migrated :fire: as golden-glass icons
  const recentTab = tabsOf(ctrl.pick)[0];
  fire(recentTab, 'click');
  assert.deepEqual(cellsOf(ctrl.pick).map(c => c.getAttribute('aria-label')), [':thiefant:', ':fire:']);
});

test('the same picker opens in reaction mode: 50 Unicode-backed golden-glass icons only, hides 11 shortcode-only entries, and returns to composer', () => {
  const { page, form, field, ctrl } = mountPicker();
  assert.equal(talk.canReact(), true);
  const picked = []; let closed = 0;
  const anchor = page.node('button');
  assert.equal(talk.openReaction({ anchor, label: 'Add reaction', onPick: (ch) => picked.push(ch), onClose: () => { closed++; } }), true);
  assert.equal(ctrl.pick.hidden, false);
  assert.equal(ctrl.pick.parentNode, page.doc.body, 'reaction mode lifts picker out of composer');
  assert.ok(ctrl.pick.classList.contains('gt-react'));

  const reactCells = cellsOf(ctrl.pick);
  assert.equal(reactCells.length, 50, 'all 50 Unicode-backed golden-glass emojis are available as reactions');
  const reactCodes = new Set(reactCells.map(c => c.getAttribute('aria-label')));
  for (const sc of SHORTCODE_ONLY) assert.equal(reactCodes.has(':' + sc + ':'), false, sc + ' is hidden in reaction mode');
  for (const ok of ['ant', 'bomb', 'pretzel', 'rofl', 'salute', 'heart', 'fight', 'shield', 'hundred', 'rip']) {
    assert.equal(reactCodes.has(':' + ok + ':'), true, ok + ' is offered in reaction mode');
  }

  const q = find(ctrl.pick, (n) => /\bgt-q\b/.test(n.className))[0];
  q.value = 'thiefant'; fire(q, 'input');
  assert.equal(cellsOf(ctrl.pick).length, 0, 'shortcode-only art never appears in reaction search');

  q.value = 'salute'; fire(q, 'input');
  const saluteBtn = cellsOf(ctrl.pick)[0];
  assert.deepEqual(imgNames(saluteBtn), ['salute']);
  fire(saluteBtn, 'click');
  assert.deepEqual(picked, ['🫡'], 'reaction click emits standard Unicode emoji');
  assert.equal(ctrl.pick.hidden, true);
  assert.equal(ctrl.pick.parentNode, form, 'picker returns to its composer');
  assert.equal(ctrl.pick.classList.contains('gt-react'), false);
  assert.equal(closed, 1);
  assert.equal(field.value, '', 'reaction never writes into composer');

  talk.openReaction({ anchor, onPick: () => {}, onClose: () => { closed++; } });
  talk.closeReaction();
  assert.equal(closed, 2);
  assert.equal(ctrl.pick.parentNode, form);
});

test('both Main Hub chat and Game Room lobby chat mount the unified 61-icon picker, insert ASCII shortcodes, and isolate reactions (#478)', () => {
  const plusSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.js'), 'utf8');
  const plusCss = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.css'), 'utf8');
  const appSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'app.js'), 'utf8');
  assert.ok(!plusSrc.includes('openFullReactEmojiPicker') && !plusSrc.includes('chat-react-full'));
  assert.ok(!plusCss.includes('chat-react-full'));
  assert.ok(plusSrc.includes('openReaction'), 'the + button opens the unified picker');
  assert.match(appSrc, /pickId:\s*'gt-pick-global'/, 'global chat mounts unified picker');
  assert.match(appSrc, /emoji:\s*true,\s*reactions:\s*false,\s*pickId:\s*'gt-pick-room',\s*asciiOnly:\s*true/, 'room chat mounts unified picker with reactions:false and asciiOnly:true');
  assert.match(appSrc, /replaceUnicodeEmojisWithShortcodes/, 'room chat converts mapped Unicode emojis to ASCII shortcodes before wire send');

  // Verify Unicode-to-shortcode conversion preserves pure ASCII for the 100-char room chat wire protocol
  assert.equal(
    chat.replaceUnicodeEmojisWithShortcodes('Ready up 🐜🔥🤣 :thiefant: https://play.playants.org :)'),
    'Ready up :ant::fire::rofl: :thiefant: https://play.playants.org :)'
  );

  // Mount both Global and Room pickers on the same page and verify insertion + reaction host isolation
  const page = fakePage();
  const gForm = page.node('form'), gField = page.node('textarea'), gSend = page.node('button');
  gForm.appendChild(gField); gForm.appendChild(gSend);
  const rForm = page.node('form'), rField = page.node('textarea'), rSend = page.node('button');
  rForm.appendChild(rField); rForm.appendChild(rSend);

  const globalCtrl = talk.mount({ doc: page.doc, win: page.win, dock: { root: gForm, field: gField }, send: gSend, limit: 300, emoji: true, pickId: 'gt-pick-global' });
  const roomCtrl = talk.mount({ doc: page.doc, win: page.win, dock: { root: rForm, field: rField }, send: rSend, limit: 100, emoji: true, reactions: false, pickId: 'gt-pick-room', asciiOnly: true });

  assert.ok(globalCtrl.emoji, 'global chat mounts emoji button');
  assert.ok(roomCtrl.emoji, 'room chat mounts emoji button');
  assert.equal(roomCtrl.pick.id, 'gt-pick-room');
  assert.equal(roomCtrl.react({ onPick() {} }), false, 'room picker does not act as reaction host');

  // Open room chat picker, verify all 61 custom icons render, and click :thiefant: to insert into roomChatInput
  fire(roomCtrl.emoji, 'click');
  assert.equal(roomCtrl.pick.hidden, false);
  const roomCells = cellsOf(roomCtrl.pick);
  assert.equal(roomCells.length, 61, 'room chat picker exposes all 61 custom emojis');
  const thiefCell = roomCells.find((c) => c.getAttribute('aria-label') === ':thiefant:');
  assert.ok(thiefCell, 'room chat picker includes :thiefant:');
  fire(thiefCell, 'click');
  assert.equal(rField.value, ':thiefant:');
  assert.equal(gField.value, '', 'room chat picker never writes into global chat input');

  // Verify room chat message row renders inserted/converted shortcodes as custom animated emoji images
  const roomFeedBox = page.node('div');
  chat.appendEmojiText(roomFeedBox, chat.replaceUnicodeEmojisWithShortcodes(rField.value + ' 💣🤣'));
  assert.deepEqual(imgNames(roomFeedBox), ['thiefant', 'bomb', 'rofl']);

  // Verify openReaction lifts globalCtrl.pick (the reaction host), leaving roomCtrl untouched
  roomCtrl.close(false);
  const anchor = page.node('button');
  assert.equal(talk.openReaction({ anchor, onPick() {} }), true);
  assert.equal(globalCtrl.pick.hidden, false);
  assert.equal(roomCtrl.pick.hidden, true);
  talk.closeReaction();

  // Explicit emoji:false opt-out still works cleanly when requested
  const plainForm = page.node('form'), plainField = page.node('textarea'), plainSend = page.node('button');
  plainForm.appendChild(plainField); plainForm.appendChild(plainSend);
  const plain = talk.mount({ doc: page.doc, win: page.win, dock: { root: plainForm, field: plainField }, send: plainSend, limit: 100, emoji: false, asciiOnly: true });
  assert.equal(plain.emoji, null);
  assert.equal(plain.react({ onPick() {} }), false);
});

test('reaction picker buttons, reaction pills, and emoji picker tiles never leak raw OS Unicode tooltips and show custom PNG hover tooltips', () => {
  const vm = require('node:vm');
  const plusSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.js'), 'utf8');
  const plusCss = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.css'), 'utf8');
  assert.match(plusCss, /\.chat-react-tip\b/, 'chat_plus.css defines custom .chat-react-tip tooltip');
  assert.match(plusCss, /\.chat-react-tip-icon\.ants-emoji\b/, 'chat_plus.css styles custom PNG icon inside tooltip');

  // 1. Verify unified picker tiles (.gt-e) in both composer and reaction modes have strictly ASCII titles & zero child img.title
  const { page, ctrl } = mountPicker();
  fire(ctrl.emoji, 'click');
  for (const cell of cellsOf(ctrl.pick)) {
    const t = cell.getAttribute('title') || '';
    const a = cell.getAttribute('aria-label') || '';
    assert.match(t, /^[\x20-\x7e]+$/, 'composer picker tile title is strictly ASCII: ' + t);
    assert.match(a, /^[\x20-\x7e]+$/, 'composer picker tile aria-label is strictly ASCII: ' + a);
    for (const img of find(cell, (n) => n.tagName === 'IMG')) {
      assert.ok(!img.title, 'picker tile img omits native title');
    }
  }
  ctrl.close(false);
  talk.openReaction({ anchor: page.node('button'), onPick() {} });
  for (const cell of cellsOf(ctrl.pick)) {
    const t = cell.getAttribute('title') || '';
    assert.match(t, /^React with [\x20-\x7e]+$/, 'reaction mode tile title is strictly ASCII: ' + t);
  }
  talk.closeReaction();

  // 2. Mount createChatPlusController in a VM DOM and verify quick-reaction buttons + message reaction pills
  const domPage = fakePage();
  const sandbox = {
    window: domPage.win,
    self: domPage.win,
    globalThis: domPage.win,
    document: domPage.doc,
    localStorage: domPage.win.localStorage,
    navigator: { userAgent: 'Electron/45', onLine: true },
    setTimeout,
    clearTimeout,
  };
  domPage.win.window = domPage.win;
  domPage.win.document = domPage.doc;
  domPage.win.AntsChatTalk = { canReact: () => true, openReaction: () => true, closeReaction: () => {} };
  vm.runInNewContext(plusSrc, sandbox);
  const cpApi = domPage.win.AntsChatPlus;

  assert.equal(cpApi.emojiLabel('👍'), 'Thumbs Up');
  assert.equal(cpApi.emojiLabel('🔥'), 'Fire');
  assert.equal(cpApi.emojiLabel('😂'), 'Laugh');
  assert.equal(cpApi.emojiLabel('🐜'), 'Ant');
  assert.equal(cpApi.emojiLabel('🏆'), 'Trophy');
  assert.equal(cpApi.emojiLabel('💀'), 'Skull');

  const controller = cpApi.createChatPlusController({
    getSelfInfo: () => ({ name: 'Alice', role: 'none', authenticated: true }),
    getLobbyInfo: () => ({ inLobby: false }),
    toggleReaction: () => {},
  });

  const row = controller.renderMessageRow(
    {
      id: 42,
      ts: '8:00 PM',
      tsMs: 1700000000000,
      author: 'Bob',
      text: 'GG!',
      reactions: { '👍': ['Alice', 'Bob'], '🤣': ['Wren'] },
    },
    null,
    { channel: 'global', knownNames: ['Alice', 'Bob', 'Wren'] }
  );
  domPage.doc.body.appendChild(row);

  // Verify reaction pills carry zero raw Unicode title and show custom PNG tooltip on hover/focus
  const pills = find(row, (n) => n.classList && n.classList.contains('chat-react-pill'));
  assert.equal(pills.length, 2);
  for (const pill of pills) {
    assert.ok(!pill.title, 'reaction pill must not set native title');
    assert.match(pill.getAttribute('aria-label') || '', /^[\x20-\x7e]+$/, 'reaction pill aria-label is pure ASCII');
    for (const img of find(pill, (n) => n.tagName === 'IMG')) {
      assert.ok(!img.title, 'reaction pill img omits native title');
    }
  }
  assert.equal(pills[0].getAttribute('aria-label'), 'Alice, Bob reacted with Thumbs Up');
  assert.equal(pills[1].getAttribute('aria-label'), 'Wren reacted with ROFL');

  fire(pills[0], 'mouseenter');
  let tips = find(domPage.doc.body, (n) => n.classList && n.classList.contains('chat-react-tip'));
  assert.equal(tips.length, 1, 'hovering reaction pill mounts custom .chat-react-tip');
  assert.deepEqual(imgNames(tips[0]), ['thumbsup']);
  assert.equal(find(tips[0], (n) => n.classList && n.classList.contains('chat-react-tip-text'))[0].textContent, 'Alice, Bob reacted with Thumbs Up');
  fire(pills[0], 'mouseleave');
  assert.equal(find(domPage.doc.body, (n) => n.classList && n.classList.contains('chat-react-tip')).length, 0, 'leaving reaction pill removes tooltip');

  // Click message "Add reaction" button to open the 6+1 quick reaction bar
  const actBtns = find(row, (n) => n.classList && n.classList.contains('chat-msg-act-btn'));
  const reactTrigger = actBtns.find((b) => b.getAttribute('aria-label') === 'Add reaction');
  assert.ok(reactTrigger, 'found Add reaction trigger');
  fire(reactTrigger, 'click');

  const picker = find(domPage.doc.body, (n) => n.classList && n.classList.contains('chat-react-picker'))[0];
  assert.ok(picker, 'quick reaction picker opened');
  const optBtns = find(picker, (n) => n.classList && n.classList.contains('chat-react-opt'));
  assert.deepEqual(
    optBtns.map((b) => b.getAttribute('aria-label')),
    [
      'React with Thumbs Up',
      'React with Fire',
      'React with Laugh',
      'React with Ant',
      'React with Trophy',
      'React with Skull',
      'More emoji',
    ]
  );

  const expectedIcons = ['thumbsup', 'fire', 'lol', 'ant', 'trophy', 'skull', ''];
  optBtns.forEach((btn, idx) => {
    assert.ok(!btn.title, 'quick reaction button must NEVER set native title');
    for (const img of find(btn, (n) => n.tagName === 'IMG')) {
      assert.ok(!img.title, 'quick reaction button img must NEVER set native title');
    }
    fire(btn, 'focus');
    tips = find(domPage.doc.body, (n) => n.classList && n.classList.contains('chat-react-tip'));
    assert.equal(tips.length, 1, 'focus/hover renders custom .chat-react-tip');
    const tipText = find(tips[0], (n) => n.classList && n.classList.contains('chat-react-tip-text'))[0].textContent;
    assert.equal(tipText, btn.getAttribute('aria-label'));
    assert.deepEqual(imgNames(tips[0]), expectedIcons[idx] ? [expectedIcons[idx]] : []);
    fire(btn, 'blur');
  });
  assert.equal(find(domPage.doc.body, (n) => n.classList && n.classList.contains('chat-react-tip')).length, 0);
});

test('inline visual emoji composer renders custom <img> icons inside both Main Hub and Game Room inputs while serializing :shortcodes: on send', () => {
  const vm = require('node:vm');
  const plusSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.js'), 'utf8');
  const plusCss = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.css'), 'utf8');
  assert.match(plusCss, /\.chat-input-field\.chat-input-backing\b/, 'hides backing textarea cleanly');
  assert.match(plusCss, /\.chat-rich-input\b/, 'styles contenteditable rich composer');
  assert.match(plusCss, /\.chat-composer-emoji\.ants-emoji\b/, 'styles inline composer emoji PNGs');

  const domPage = fakePage();
  const sandbox = {
    window: domPage.win,
    self: domPage.win,
    globalThis: domPage.win,
    document: domPage.doc,
    localStorage: domPage.win.localStorage,
    navigator: { userAgent: 'Electron/45', onLine: true },
    setTimeout,
    clearTimeout,
  };
  domPage.win.window = domPage.win;
  domPage.win.document = domPage.doc;
  vm.runInNewContext(plusSrc, sandbox);
  const cpApi = domPage.win.AntsChatPlus;
  domPage.win.AntsChatPlus = cpApi;

  const controller = cpApi.createChatPlusController({
    getSelfInfo: () => ({ name: 'Alice', role: 'none', authenticated: true }),
    getLobbyInfo: () => ({ inLobby: true, roomCode: 'room-1' }),
  });

  // Mount rich visual composers + unified emoji pickers for both Main Hub and Game Room chat
  const gForm = domPage.node('form'), gField = domPage.node('textarea'), gSend = domPage.node('button');
  gField.id = 'globalChatInput';
  gField.setAttribute('maxlength', '300');
  gField.setAttribute('placeholder', 'Message Ants & Uncles...');
  gSend.type = 'submit';
  gForm.appendChild(gField);
  gForm.appendChild(gSend);
  domPage.doc.body.appendChild(gForm);

  const rForm = domPage.node('form'), rField = domPage.node('textarea'), rSend = domPage.node('button');
  rField.id = 'roomChatInput';
  rField.setAttribute('maxlength', '100');
  rField.setAttribute('placeholder', 'Message room...');
  rSend.type = 'submit';
  rForm.appendChild(rField);
  rForm.appendChild(rSend);
  domPage.doc.body.appendChild(rForm);

  controller.attachComposer({ input: gField, form: gForm, channel: 'global', richEmoji: true });
  controller.attachComposer({ input: rField, form: rForm, channel: 'room', richEmoji: true });

  const globalTalk = talk.mount({ doc: domPage.doc, win: domPage.win, dock: { root: gForm, field: gField }, send: gSend, limit: 300, emoji: true, pickId: 'gt-pick-global' });
  const roomTalk = talk.mount({ doc: domPage.doc, win: domPage.win, dock: { root: rForm, field: rField }, send: rSend, limit: 100, emoji: true, reactions: false, pickId: 'gt-pick-room', asciiOnly: true });

  const gRich = gField._antsRichInput;
  const rRich = rField._antsRichInput;
  assert.ok(gRich && gRich.classList.contains('chat-rich-input'), 'globalChatInput mounts rich visual surface');
  assert.ok(rRich && rRich.classList.contains('chat-rich-input'), 'roomChatInput mounts rich visual surface');
  assert.ok(gField.classList.contains('chat-input-backing'), 'backing textarea is hidden');
  assert.ok(gRich.classList.contains('is-empty'), 'starts in empty placeholder state');
  assert.equal(gRich.getAttribute('data-placeholder'), 'Message Ants & Uncles...');

  // 1. Clicking emojis in the picker renders actual <img> elements inside richEl (not raw :shortcode: text!) while .value serializes to :shortcodes:
  fire(globalTalk.emoji, 'click');
  const gCells = cellsOf(globalTalk.pick);
  fire(gCells.find((c) => c.getAttribute('aria-label') === ':thiefant:'), 'click');
  fire(gCells.find((c) => c.getAttribute('aria-label') === ':fire:'), 'click');

  assert.equal(gField.value, ':thiefant::fire:', 'backing .value serializes exact shortcodes for wire send');
  assert.equal(gRich.classList.contains('is-empty'), false);
  const gImgs = find(gRich, (n) => n.tagName === 'IMG' && n.classList.contains('chat-composer-emoji'));
  assert.equal(gImgs.length, 2, 'rich composer renders 2 visual <img> emoji nodes');
  assert.deepEqual(gImgs.map((n) => n.getAttribute('data-code')), [':thiefant:', ':fire:']);
  assert.equal(gRich.children.some((n) => n.nodeType === 3), false, 'no raw :thiefant: text nodes shown in composer');

  // Clearing on submit restores empty placeholder state
  gField.value = '';
  assert.equal(gField.value, '');
  assert.equal(gRich.children.length, 0);
  assert.equal(gRich.classList.contains('is-empty'), true);

  // 2. Typing/inputting completed :shortcodes:, aliases (:+1:), and Unicode (🔥) inside richEl converts them live into visual <img> nodes
  gRich.appendChild(domPage.doc.createTextNode('gg :soldierant: :+1: 🔥 https://play.playants.org/:ant:'));
  fire(gRich, 'input');
  assert.equal(gField.value, 'gg :soldierant: :thumbsup: :fire: https://play.playants.org/:ant:');
  assert.deepEqual(imgNames(gRich), ['soldierant', 'thumbsup', 'fire'], 'URLs stay plain text while shortcodes/aliases/Unicode render as visual PNGs');

  // 3. Partial :thief stays plain text while typing so :emoji autocomplete works cleanly
  gField.value = 'rush :thief';
  assert.equal(imgNames(gRich).length, 0, 'partial :thief stays plain text for autocomplete');
  assert.equal(gField.value, 'rush :thief');

  // 4. Plain-text paste sanitizes newlines and renders visual emojis; image file paste still forwards to backing input listeners
  let imagePasteIntercepted = 0;
  gField.addEventListener('paste', (ev) => {
    if (ev.clipboardData && ev.clipboardData.hasImageFile) {
      imagePasteIntercepted++;
      ev.preventDefault();
    }
  });
  fire(gRich, 'paste', {
    clipboardData: { hasImageFile: true, getData: () => 'ignored' },
    preventDefault() {},
  });
  assert.equal(imagePasteIntercepted, 1, 'screenshot paste forwards to backing input listener (chat_images.js)');
  assert.equal(gField.value, 'rush :thief');

  gField.value = '';
  fire(gRich, 'paste', {
    clipboardData: { getData: () => 'Line 1\n:bomberant: 🤣' },
    preventDefault() {},
  });
  assert.equal(gField.value, 'Line 1 :bomberant: :rofl:');
  assert.deepEqual(imgNames(gRich), ['bomberant', 'rofl']);

  // 5. Copy & cut serialize visual <img> nodes back to :shortcodes:
  gField.setSelectionRange(7, gField.value.length);
  let copiedText = '';
  fire(gRich, 'copy', {
    clipboardData: { setData: (_t, val) => { copiedText = val; } },
    preventDefault() {},
    stopPropagation() {},
  });
  assert.equal(copiedText, ':bomberant: :rofl:');

  // 6. Game Room composer also renders visual <img> icons and enforces its 100-char limit + disabled/placeholder sync
  fire(roomTalk.emoji, 'click');
  const rCells = cellsOf(roomTalk.pick);
  fire(rCells.find((c) => c.getAttribute('aria-label') === ':swimmerant:'), 'click');
  assert.equal(rField.value, ':swimmerant:');
  assert.deepEqual(imgNames(rRich), ['swimmerant']);

  gField.disabled = true;
  gField.placeholder = 'Sign in with Discord to chat';
  assert.equal(gRich.getAttribute('contenteditable'), 'false');
  assert.equal(gRich.classList.contains('is-disabled'), true);
  assert.equal(gRich.getAttribute('data-placeholder'), 'Sign in with Discord to chat');
  gField.disabled = false;
  assert.equal(gRich.getAttribute('contenteditable'), 'true');
  assert.equal(gRich.classList.contains('is-disabled'), false);

  // 7. Pressing Enter inside richEl triggers form submit
  let roomSubmitted = 0;
  rForm.requestSubmit = () => { roomSubmitted++; };
  fire(rRich, 'keydown', { key: 'Enter', shiftKey: false, isComposing: false, preventDefault() {} });
  assert.equal(roomSubmitted, 1, 'Enter inside rich composer submits the chat form');
});

test('bumped 26px inline emoji sizing and 38px Discord-style jumbo 1-3 emoji-only messages work across Main Hub and Game Room chat', () => {
  const vm = require('node:vm');
  const plusSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.js'), 'utf8');
  const plusCss = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.css'), 'utf8');
  const talkCss = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_talk.css'), 'utf8');

  // Verify CSS sizing rules for standard 26px inline, 38px jumbo, reaction pills/buttons, and picker tiles
  assert.match(plusCss, /\.ants-emoji\s*\{[^}]*width:\s*26px;\s*height:\s*26px;/s);
  assert.match(plusCss, /\.chat-text\.is-jumbo-emoji\s+\.ants-emoji\s*\{[^}]*width:\s*38px;\s*height:\s*38px;/s);
  assert.match(plusCss, /\.chat-react-emoji\s+\.ants-emoji\s*\{[^}]*width:\s*19px;\s*height:\s*19px;/s);
  assert.match(plusCss, /\.chat-react-opt\s+\.ants-emoji\s*\{[^}]*width:\s*25px;\s*height:\s*25px;/s);
  assert.match(talkCss, /\.gt-e\s+\.ants-emoji\s*\{[^}]*width:\s*34px;\s*height:\s*34px;/s);

  // Pure helper classification checks
  assert.equal(chat.isJumboEmojiMessage(':thiefant:'), true, 'single custom emoji is jumbo');
  assert.equal(chat.isJumboEmojiMessage('  :soldierant:   :fire:  '), true, '2 emojis with whitespace are jumbo');
  assert.equal(chat.isJumboEmojiMessage('🔥 🤣 :ant:'), true, '3 mixed Unicode + shortcode emojis are jumbo');
  assert.equal(chat.isJumboEmojiMessage(':ant::fire::rofl:'), true, '3 contiguous shortcodes are jumbo');
  assert.equal(chat.isJumboEmojiMessage(':) :D'), true, '2 mapped emoticons are jumbo');
  assert.equal(chat.isJumboEmojiMessage(''), false);
  assert.equal(chat.isJumboEmojiMessage('   '), false);
  assert.equal(chat.isJumboEmojiMessage(':ant: :ant: :ant: :ant:'), false, '4+ emojis stay standard inline size');
  assert.equal(chat.isJumboEmojiMessage('gg :thiefant:'), false, 'mixed text + emoji stays standard inline size');
  assert.equal(chat.isJumboEmojiMessage('@Alice :fire:'), false, 'mention + emoji stays standard inline size');
  assert.equal(chat.isJumboEmojiMessage('https://play.playants.org'), false, 'URL is never jumbo');
  assert.equal(chat.isJumboEmojiMessage('👍🏽'), false, 'unmapped skin-tone grapheme is not jumbo');

  // Verify renderMessageRow applies .is-jumbo-emoji in both global and room channels (and skips emotes/system/mixed lines)
  const domPage = fakePage();
  const sandbox = {
    window: domPage.win,
    self: domPage.win,
    globalThis: domPage.win,
    document: domPage.doc,
    localStorage: domPage.win.localStorage,
    navigator: { userAgent: 'Electron/45', onLine: true },
    setTimeout,
    clearTimeout,
  };
  domPage.win.window = domPage.win;
  domPage.win.document = domPage.doc;
  vm.runInNewContext(plusSrc, sandbox);
  const controller = domPage.win.AntsChatPlus.createChatPlusController({
    getSelfInfo: () => ({ name: 'Alice', role: 'none', authenticated: true }),
    getLobbyInfo: () => ({ inLobby: true }),
  });

  const jumboGlobal = controller.renderMessageRow(
    { id: 101, ts: '9:00 PM', author: 'Bob', text: ':soldierant: 🔥' },
    null,
    { channel: 'global', knownNames: ['Alice', 'Bob'] }
  );
  const jumboGlobalText = find(jumboGlobal, (n) => n.classList && n.classList.contains('chat-text'))[0];
  assert.ok(jumboGlobalText.classList.contains('is-jumbo-emoji'), '2-emoji global message gets is-jumbo-emoji');

  const jumboRoom = controller.renderMessageRow(
    { ts: '9:01 PM', author: 'Alice', text: ':thiefant:' },
    null,
    { channel: 'room', knownNames: ['Alice', 'Bob'] }
  );
  const jumboRoomText = find(jumboRoom, (n) => n.classList && n.classList.contains('chat-text'))[0];
  assert.ok(jumboRoomText.classList.contains('is-jumbo-emoji'), '1-emoji room message gets is-jumbo-emoji');

  const mixedRow = controller.renderMessageRow(
    { id: 102, ts: '9:02 PM', author: 'Bob', text: 'gg :thiefant:' },
    null,
    { channel: 'global', knownNames: ['Alice', 'Bob'] }
  );
  const mixedText = find(mixedRow, (n) => n.classList && n.classList.contains('chat-text'))[0];
  assert.equal(mixedText.classList.contains('is-jumbo-emoji'), false, 'mixed text+emoji stays standard 26px inline');

  const fourEmojiRow = controller.renderMessageRow(
    { id: 103, ts: '9:03 PM', author: 'Bob', text: ':ant: :ant: :ant: :ant:' },
    null,
    { channel: 'global', knownNames: ['Alice', 'Bob'] }
  );
  const fourText = find(fourEmojiRow, (n) => n.classList && n.classList.contains('chat-text'))[0];
  assert.equal(fourText.classList.contains('is-jumbo-emoji'), false, '4 emojis stay standard 26px inline');

  const emoteRow = controller.renderMessageRow(
    { id: 104, ts: '9:04 PM', author: 'Bob', text: ':fire:', emote: true },
    null,
    { channel: 'global', knownNames: ['Alice', 'Bob'] }
  );
  const emoteText = find(emoteRow, (n) => n.classList && n.classList.contains('chat-text'))[0];
  assert.equal(emoteText.classList.contains('is-jumbo-emoji'), false, '/me emote row stays inline');
});

test('Issue #752: Emoji picker header keeps ANTS PACK single-line, badge non-overlapping, and Animate snug with toggle', () => {
  const css = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_talk.css'), 'utf8');
  const capRule = css.match(/\.gt-pack-header\s+\.gt-cap\s*\{([^}]+)\}/);
  assert.ok(capRule, '.gt-pack-header .gt-cap rule must exist');
  assert.match(capRule[1], /white-space:\s*nowrap/);
  assert.match(capRule[1], /flex:\s*0\s+0\s+auto/);

  const brandRule = css.match(/\.gt-pack-brand\s*\{([^}]+)\}/);
  assert.ok(brandRule, '.gt-pack-brand rule must exist');
  assert.match(brandRule[1], /min-width:\s*0/);
  assert.match(brandRule[1], /overflow:\s*hidden/);

  const badgeRule = css.match(/\.gt-pack-badge\s*\{([^}]+)\}/);
  assert.ok(badgeRule, '.gt-pack-badge rule must exist');
  assert.match(badgeRule[1], /white-space:\s*nowrap/);
  assert.match(badgeRule[1], /overflow:\s*hidden/);
  assert.match(badgeRule[1], /text-overflow:\s*ellipsis/);

  const toggleRule = css.match(/\.gt-pack-header\s+label,\s*\.gt-pack-header\s+\.emoji-setting\s*\{([^}]+)\}/);
  assert.ok(toggleRule, '.gt-pack-header .emoji-setting override must exist to beat .emoji-setting width:100%');
  assert.match(toggleRule[1], /width:\s*auto/);
  assert.match(toggleRule[1], /flex:\s*0\s+0\s+auto/);
  assert.match(toggleRule[1], /margin-left:\s*auto/);
  assert.match(toggleRule[1], /gap:\s*[678]px/);
  assert.match(toggleRule[1], /white-space:\s*nowrap/);
});
