'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { createChatPlusController } = require('../renderer/chat_plus');
const read = file => fs.readFileSync(path.join(__dirname, '..', file), 'utf8');

test('desktop and web lobby use the same game title', () => {
  const html = read('renderer/index.html').replaceAll('&amp;', '&');
  assert.ok(html.includes('<title>Ants & Uncles</title>'));
  assert.ok(html.includes('<span class="brand-word">Ants & Uncles</span>'));
  assert.match(read('main.js'), /title: 'Ants & Uncles'/);
  assert.equal(require('../package.json').build.productName, 'Ants & Uncles');
});

test('welcome resets global unread, only live lines count until jump or scroll to bottom', () => {
  const feed = Object.assign(new EventTarget(), {
    clientHeight: 200, scrollHeight: 1000, scrollTop: 0, appendChild() {},
  });
  const classes = new Set();
  const jump = Object.assign(new EventTarget(), { classList: classes });
  classes.remove = classes.delete;
  const ctrl = createChatPlusController({});
  ctrl.bindFeedScroll(feed, jump);
  const state = { chatScrollTop: {}, chatExpanded: true, activeChatTab: 'global', mobileTab: 'chat' };
  const noop = () => {};
  const ctx = {
    state, platform: {}, window: {}, MAX_CHAT_LINES: 200, formatTime: noop, clearNode: noop,
    $: id => id === 'globalChatFeed' ? feed : {},
    chatPlusCtrl: { ...ctrl, getKnownNamesSnapshot: () => [], renderMessageRow: noop, noteIncomingLine: noop },
    chatImagesCtrl: null, nameSheetCtrl: null, markInitialAuthResolved: noop,
    updateChatDockVisibility: noop, updateMobileTabBadges: noop, renderPinnedBanner: noop,
    updateProfileHeader: noop, updateNavStats: noop, sendHubPresence: noop, refreshRejoinMatchOffer: noop,
  };
  const app = read('renderer/app.js');
  const block = (from, to) => app.slice(app.indexOf('  function ' + from + '('), app.indexOf('  function ' + to + '('));
  vm.runInNewContext(block('hydrateGlobalChat', 'clearGlobalChatStatusCountdown') +
    block('handleGlobalChatMessage', 'onGlobalChatOpen'), ctx);
  const connect = () => ctx.handleGlobalChatMessage({
    t: 'welcome', history: Array.from({ length: 50 }, (_, id) => ({ id: id + 1, text: 'old' })),
  });
  const live = () => ctx.handleGlobalChatMessage({ t: 'line', text: 'live' });
  const scroll = top => { feed.scrollTop = top; feed.dispatchEvent(new Event('scroll')); };
  const cleared = () => {
    assert.ok(classes.has('hidden'));
    assert.equal(state.chatUnread, 0);
    assert.equal(state.mobileChatUnread, 0);
  };
  connect();
  assert.equal(state.globalChatLines.length, 50);
  cleared();
  scroll(100);
  for (let i = 1; i <= 3; i++) {
    live();
    assert.ok(!classes.has('hidden'));
    assert.ok(jump.textContent.endsWith(i + (i === 1 ? ' new message' : ' new messages')));
  }
  jump.dispatchEvent(new Event('click'));
  cleared();
  live();
  cleared();
  scroll(100);
  live();
  assert.ok(jump.textContent.endsWith('1 new message'));
  scroll(800);
  cleared();
  live();
  cleared();
  scroll(100);
  state.activeChatTab = 'room';
  state.mobileTab = 'home';
  state.mobileRoomUnread = 2;
  live();
  assert.equal(state.chatUnread, 1);
  assert.equal(state.mobileChatUnread, 1);
  connect();
  cleared();
  assert.equal(state.mobileRoomUnread, 2);
  assert.equal(state.globalChatLines.length, 50);
});
