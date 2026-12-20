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
  assert.equal(chat.emojiNames.length, 22);
  assert.deepEqual(render(chat.emojiNames.map(name => ':' + name + ':').join('')), chat.emojiNames);
  assert.deepEqual(render(':+1:'), ['thumbsup']);
  assert.deepEqual(chat.ALLOWED_REACTIONS, [...'👍🔥😂🐜🏆💀']);
  assert.deepEqual(render('👍🔥😂🐜🏆💀❤️😎😢😡🤔🤯👏👋👑💣🍕⚔️🛡️⭐💧'), chat.emojiNames.filter(n => n !== 'gg'));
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
