'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const chat = require('../renderer/chat_plus');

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

test('all pack codes and legacy reaction keys round-trip', () => {
  assert.equal(chat.emojiNames.length, 26);
  assert.deepEqual(render(chat.emojiNames.map(name => ':' + name + ':').join('')), chat.emojiNames);
  assert.deepEqual(render(':+1:'), ['thumbsup']);
  assert.deepEqual(chat.ALLOWED_REACTIONS, [...'👍🔥😂🐜🏆💀']);
  assert.deepEqual(render('👍🔥😂🐜🏆💀❤️😎😢😡🤔🤯👏👋👑💣🍕⚔️🛡️⭐💧'), chat.emojiNames.filter(n => chat.emojiUnicode(n)).filter(n => n !== 'gg'));
  assert.deepEqual(render('👍🏽 ❤️‍🔥'), []);
});

test('classic faces require boundaries and leave URLs and markup inert', () => {
  assert.deepEqual(render(':) :-) :D :-D <3 :( :-( B) >:( :O'), [
    'lol', 'lol', 'lol', 'lol', 'heart', 'cry', 'cry', 'cool', 'angry', 'wow',
  ]);
  assert.deepEqual(render('https://play.playants.org https://play.playants.org/:ant:/🔥 hello:D aB) B)z'), []);
  assert.deepEqual(render('<img src=x onerror=alert(1)>:fire:<script>alert(1)</script> :../evil:'), ['fire']);
  assert.equal(chat.detectAutocompleteContext('try :fi', 7).kind, 'emoji');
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

// ---- Issue #363: four ant-class heads, the bomb art, and the one unified picker ----
const fs = require('node:fs');
const path = require('node:path');
const talk = require('../renderer/chat_talk');

const REPO = path.join(__dirname, '..', '..');
const CLASS_HEADS = ['bomberant', 'fireant', 'swimmerant', 'soldierant'];

function pngInfo(file) {
  const b = fs.readFileSync(file);
  assert.equal(b.slice(1, 4).toString('latin1'), 'PNG');
  return { w: b.readUInt32BE(16), h: b.readUInt32BE(20), colorType: b[25] };
}

test('four ant-class heads are shortcode-only pack entries with aliases, keywords, art and motion', () => {
  for (const name of CLASS_HEADS) {
    assert.ok(chat.emojiNames.includes(name), name + ' is in the pack');
    assert.equal(chat.emojiUnicode(name), '', name + ' has no Unicode twin, so reactions never offer it');
    const info = pngInfo(path.join(REPO, 'assets', 'ui_3d', 'emojis', name + '.png'));
    assert.deepEqual([info.w, info.h, info.colorType], [128, 128, 6], name + '.png is 128x128 RGBA');
    assert.ok(chat.emojiKeywords(name).includes('ant'), name + ' is found by "ant"');
  }
  assert.deepEqual(render(':bomberant::fireant::swimmerant::soldierant:'), CLASS_HEADS);
  assert.deepEqual(render(':bomber: :combatant: :soldier: :swimmer:'), ['bomberant', 'soldierant', 'soldierant', 'swimmerant']);
  const css = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.css'), 'utf8');
  for (const name of CLASS_HEADS) assert.ok(css.includes('.emoji-' + name + ' {'), name + ' has its motion class');
  assert.deepEqual(chat.ALLOWED_REACTIONS, [...'👍🔥😂🐜🏆💀'], 'the six quick reactions are unchanged');
  const bomb = pngInfo(path.join(REPO, 'assets', 'ui_3d', 'emojis', 'bomb.png'));
  assert.deepEqual([bomb.w, bomb.h, bomb.colorType], [128, 128, 6]);
});

// A small fake page: enough of the DOM for the picker to build itself, re-parent and be searched.
function fakePage() {
  const doc = { listeners: {} };
  function node(tag) {
    const cls = new Set();
    const attrs = {};
    const n = {
      tagName: String(tag).toUpperCase(), nodeType: 1, children: [], parentNode: null, hidden: false, disabled: false,
      value: '', type: '', style: {}, ownerDocument: doc, listeners: {}, _text: '',
      get className() { return [...cls].join(' '); },
      set className(v) { cls.clear(); String(v || '').split(/\s+/).filter(Boolean).forEach((c) => cls.add(c)); },
      get textContent() { return n.children.length ? n.children.map((c) => c.textContent).join('') : n._text; },
      set textContent(v) { n.children.forEach((c) => { c.parentNode = null; }); n.children = []; n._text = String(v); },
      classList: { add: (c) => cls.add(c), remove: (c) => cls.delete(c), contains: (c) => cls.has(c) },
      setAttribute: (k, v) => { attrs[k] = String(v); },
      getAttribute: (k) => (k in attrs ? attrs[k] : null),
      detach() { if (n.parentNode) n.parentNode.children = n.parentNode.children.filter((c) => c !== n); n.parentNode = null; },
      appendChild(c) { c.detach && c.detach(); c.parentNode = n; n.children.push(c); return c; },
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
  doc.createTextNode = (t) => ({ nodeType: 3, textContent: t, detach() {} });
  doc.addEventListener = () => {};
  doc.documentElement = node('html');
  doc.body = node('body');
  const win = {
    AntsChatPlus: chat, innerWidth: 1280, innerHeight: 800, addEventListener: () => {},
    navigator: { userAgent: 'Chrome/130', language: 'en-US' },
  };
  return { doc, win, node };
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
const cellsOf = (pick) => find(pick, (n) => /\bgt-e\b/.test(n.className));

test('unified picker draws the overlapping Unicode emoji as golden-glass icons in categories, search and the preview', () => {
  const { form, ctrl } = mountPicker();
  const tab = talk.table();
  assert.equal(tab.all.length, 879);
  assert.equal(tab.groups.length, 8);
  fire(ctrl.emoji, 'click');
  assert.equal(ctrl.pick.hidden, false);
  const q = find(ctrl.pick, (n) => /\bgt-q\b/.test(n.className))[0];
  const seen = new Set();
  for (const name of ['thumbsup', 'fire', 'bomb', 'lol', 'ant', 'trophy', 'skull', 'cool', 'cry', 'angry', 'think', 'clap', 'wave', 'crown', 'pizza', 'star', 'splash']) {
    q.value = chat.emojiUnicode(name).replace('\ufe0f', '');
    // search by the table's own words so the Unicode entry itself is the hit
    const entry = tab.by[chat.emojiUnicode(name)];
    assert.ok(entry, name + ' has a table entry');
    q.value = entry.name;
    fire(q, 'input');
    const cell = cellsOf(ctrl.pick).find((c) => c.getAttribute('aria-label') === entry.name);
    assert.ok(cell, name + ' is found by search');
    assert.deepEqual(imgNames(cell), [name], name + ' shows its golden-glass icon, not flat Unicode');
    seen.add(name);
  }
  assert.equal(seen.size, 17);
  // a category page (not only search) and the hover preview use the icons too
  q.value = ''; fire(q, 'input');
  const faces = cellsOf(ctrl.pick);
  const laugh = faces.find((c) => c.getAttribute('aria-label') === 'Face with tears of joy');
  assert.deepEqual(imgNames(laugh), ['lol']);
  const plain = faces.find((c) => c.getAttribute('aria-label') === 'Grinning face');
  assert.equal(plain.textContent, tab.by[plain.textContent].ch, 'emoji with no pack icon stay text');
  fire(laugh, 'mouseover');
  const big = find(ctrl.pick, (n) => /\bgt-big\b/.test(n.className))[0];
  assert.deepEqual(imgNames(big), ['lol'], 'the hover preview shows the icon');
  assert.equal(form.children.includes(ctrl.pick), true, 'composer mode keeps the picker in the composer');
});

test('unified picker searches Ants Pack names and aliases and inserts shortcodes in composer mode', () => {
  const { field, ctrl } = mountPicker();
  fire(ctrl.emoji, 'click');
  const q = find(ctrl.pick, (n) => /\bgt-q\b/.test(n.className))[0];
  const first = (text) => { q.value = text; fire(q, 'input'); return cellsOf(ctrl.pick).map((c) => c.getAttribute('aria-label')); };
  assert.ok(first('bomber').includes(':bomberant:'));
  assert.ok(first('swimmer').includes(':swimmerant:'));
  assert.ok(first('soldier').includes(':soldierant:'));
  assert.ok(first('combatant').includes(':soldierant:'));
  assert.ok(first('fire').includes(':fireant:'));
  assert.ok(first('gg').includes(':gg:'));
  const ants = first('ant');
  for (const name of CLASS_HEADS) assert.ok(ants.includes(':' + name + ':'), '"ant" finds ' + name);
  assert.ok(ants.includes('Ant'), 'the Unicode ant stays in the same results');
  first('bomber');
  const hit = cellsOf(ctrl.pick)[0];
  assert.deepEqual(imgNames(hit), ['bomberant']);
  fire(hit, 'click');
  assert.equal(field.value, ':bomberant:');
});

test('the same picker opens in reaction mode: Unicode only, placed by the button, and returns to the composer', () => {
  const { page, form, field, ctrl } = mountPicker();
  assert.equal(talk.canReact(), true);
  const picked = []; let closed = 0;
  const anchor = page.node('button');
  assert.equal(talk.openReaction({ anchor, label: 'Add reaction', onPick: (ch) => picked.push(ch), onClose: () => { closed++; } }), true);
  assert.equal(ctrl.pick.hidden, false);
  assert.equal(ctrl.pick.parentNode, page.doc.body, 'reaction mode lifts the picker out of a hidden composer');
  assert.ok(ctrl.pick.classList.contains('gt-react'));
  const packBtns = find(ctrl.pick, (n) => /\bgt-pack-icon\b/.test(n.className));
  const byCode = (code) => packBtns.find((b) => b.getAttribute('aria-label') === code);
  for (const name of [...CLASS_HEADS, 'gg', 'heart']) assert.equal(byCode(':' + name + ':').hidden, true, name + ' has no reactable Unicode');
  assert.equal(byCode(':thumbsup:').hidden, false);
  const q = find(ctrl.pick, (n) => /\bgt-q\b/.test(n.className))[0];
  q.value = 'bomber'; fire(q, 'input');
  assert.equal(cellsOf(ctrl.pick).length, 0, 'shortcode-only art never appears in reaction search');
  q.value = 'thumbs up'; fire(q, 'input');
  const thumb = cellsOf(ctrl.pick).find((c) => c.getAttribute('aria-label') === 'Thumbs up');
  fire(thumb, 'click');
  assert.deepEqual(picked, ['👍'], 'the reaction is the Unicode emoji itself');
  assert.equal(ctrl.pick.hidden, true);
  assert.equal(ctrl.pick.parentNode, form, 'the picker goes back into its composer');
  assert.equal(ctrl.pick.classList.contains('gt-react'), false);
  assert.equal(closed, 1);
  assert.equal(field.value, '', 'a reaction never writes into the composer');
  // a pack icon with a Unicode twin reacts with that Unicode
  talk.openReaction({ anchor, onPick: (ch) => picked.push(ch) });
  fire(byCode(':fire:'), 'click');
  assert.deepEqual(picked, ['👍', '🔥']);
  // closing from outside restores it too
  talk.openReaction({ anchor, onPick: () => {}, onClose: () => { closed++; } });
  talk.closeReaction();
  assert.equal(closed, 2);
  assert.equal(ctrl.pick.parentNode, form);
});

test('room chat keeps no emoji picker and chat_plus no longer carries a second one', () => {
  const plusSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.js'), 'utf8');
  const plusCss = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.css'), 'utf8');
  const appSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'app.js'), 'utf8');
  assert.ok(!plusSrc.includes('openFullReactEmojiPicker') && !plusSrc.includes('chat-react-full'));
  assert.ok(!plusCss.includes('chat-react-full'));
  assert.ok(plusSrc.includes('openReaction'), 'the + button opens the unified picker');
  assert.match(appSrc, /emoji: false,\s*asciiOnly: true/, 'room chat stays ASCII-only with no picker');
  const page = fakePage();
  const form = page.node('form'), field = page.node('textarea'), send = page.node('button');
  form.appendChild(field); form.appendChild(send);
  const room = talk.mount({ doc: page.doc, win: page.win, dock: { root: form, field }, send, limit: 100, emoji: false, asciiOnly: true });
  assert.equal(room.emoji, null);
  assert.equal(room.react({ onPick() {} }), false);
});
