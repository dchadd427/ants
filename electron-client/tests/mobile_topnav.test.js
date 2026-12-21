'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

function readRepoFile(rel) {
  return fs.readFileSync(path.join(REPO_ROOT, rel), 'utf8');
}

function makeFakeDom() {
  function makeClassList(node) {
    const list = () => (node.attrs.class || '').split(/\s+/).filter(Boolean);
    const set = (arr) => { node.attrs.class = arr.join(' '); };
    return {
      contains: (c) => list().includes(c),
      add: (...cs) => {
        const cur = list();
        cs.forEach((c) => { if (!cur.includes(c)) cur.push(c); });
        set(cur);
      },
      remove: (...cs) => { set(list().filter((x) => !cs.includes(x))); },
      toggle: (c, force) => {
        const cur = list();
        const has = cur.includes(c);
        const on = force === undefined ? !has : Boolean(force);
        if (on && !has) cur.push(c);
        if (!on && has) cur.splice(cur.indexOf(c), 1);
        set(cur);
      },
    };
  }

  function createNode(tag) {
    const n = {
      tagName: tag.toLowerCase(),
      attrs: {},
      children: [],
      parentNode: null,
      listeners: {},
      focused: false,
      styleSet: [],
      innerHTMLUsed: false,
    };
    Object.defineProperty(n, 'id', {
      get: () => n.attrs.id || '',
      set: (v) => { n.attrs.id = String(v); },
    });
    Object.defineProperty(n, 'className', {
      get: () => n.attrs.class || '',
      set: (v) => { n.attrs.class = String(v); },
    });
    Object.defineProperty(n, 'nextSibling', {
      get: () => {
        if (!n.parentNode) return null;
        const idx = n.parentNode.children.indexOf(n);
        return idx >= 0 && idx + 1 < n.parentNode.children.length ? n.parentNode.children[idx + 1] : null;
      },
    });
    Object.defineProperty(n, 'innerHTML', {
      get: () => '',
      set: () => {
        n.innerHTMLUsed = true;
        throw new Error('innerHTML is forbidden by strict CSP');
      },
    });
    n.style = new Proxy({}, {
      set: (_t, prop, val) => {
        n.styleSet.push([String(prop), String(val)]);
        throw new Error(`inline style is forbidden by strict CSP: ${String(prop)}`);
      },
    });
    n.classList = makeClassList(n);
    n.setAttribute = (k, v) => {
      if (String(k).toLowerCase() === 'style') throw new Error('style attribute is forbidden by strict CSP');
      n.attrs[k] = String(v);
    };
    n.getAttribute = (k) => (Object.prototype.hasOwnProperty.call(n.attrs, k) ? n.attrs[k] : null);
    n.appendChild = (c) => {
      if (c.parentNode) c.parentNode.removeChild(c);
      c.parentNode = n;
      n.children.push(c);
      return c;
    };
    n.insertBefore = (c, ref) => {
      if (c.parentNode) c.parentNode.removeChild(c);
      c.parentNode = n;
      const at = ref ? n.children.indexOf(ref) : -1;
      if (at < 0) n.children.push(c);
      else n.children.splice(at, 0, c);
      return c;
    };
    n.removeChild = (c) => {
      const at = n.children.indexOf(c);
      if (at >= 0) n.children.splice(at, 1);
      c.parentNode = null;
      return c;
    };
    n.addEventListener = (t, f) => { (n.listeners[t] = n.listeners[t] || []).push(f); };
    n.focus = () => { n.focused = true; };
    n.closest = (sel) => {
      const tags = sel.split(',').map((s) => s.trim().toLowerCase());
      let cur = n;
      while (cur) {
        if (tags.includes(cur.tagName)) return cur;
        cur = cur.parentNode;
      }
      return null;
    };
    n.click = () => {
      const ev = { target: n, preventDefault() {} };
      let cur = n;
      while (cur) {
        (cur.listeners.click || []).forEach((f) => f(ev));
        cur = cur.parentNode;
      }
    };
    n.all = () => n.children.reduce((acc, c) => acc.concat([c], c.all()), []);
    n.querySelector = (sel) => {
      if (sel === 'header.topnav') return n.all().find((x) => x.tagName === 'header' && x.classList.contains('topnav')) || null;
      if (sel.startsWith('#')) return n.all().find((x) => x.id === sel.slice(1)) || null;
      if (sel.startsWith('.')) return n.all().find((x) => x.classList.contains(sel.slice(1))) || null;
      return n.all().find((x) => x.tagName === sel.toLowerCase()) || null;
    };
    return n;
  }

  const body = createNode('body');
  const header = createNode('header');
  header.className = 'topnav';
  const navLeft = createNode('div');
  navLeft.className = 'nav-left';
  const brand = createNode('div'); brand.id = 'brandHome'; brand.className = 'brand-lockup';
  const play = createNode('button'); play.id = 'btnPlay'; play.className = 'play-cta';
  const tut = createNode('div'); tut.id = 'tutorialNavPill'; tut.className = 'tutorial-nav-pill';
  const tutBtn = createNode('button'); tutBtn.id = 'btnNavTutorial'; tutBtn.className = 'tutorial-nav-btn';
  const tutHide = createNode('button'); tutHide.id = 'btnHideNavTutorial'; tutHide.className = 'tutorial-nav-hide';
  tut.appendChild(tutBtn); tut.appendChild(tutHide);
  const navTabs = createNode('nav'); navTabs.className = 'nav-tabs';
  const tabLobbies = createNode('button'); tabLobbies.id = 'tabLobbies'; tabLobbies.className = 'nav-tab active';
  const tabHistory = createNode('button'); tabHistory.id = 'tabHistory'; tabHistory.className = 'nav-tab';
  const tabMapMaker = createNode('button'); tabMapMaker.id = 'tabMapMaker'; tabMapMaker.className = 'nav-tab';
  navTabs.appendChild(tabLobbies); navTabs.appendChild(tabHistory); navTabs.appendChild(tabMapMaker);
  navLeft.appendChild(brand); navLeft.appendChild(play); navLeft.appendChild(tut); navLeft.appendChild(navTabs);

  const navRight = createNode('div'); navRight.className = 'nav-right';
  const dev = createNode('span'); dev.id = 'devServerBadge'; dev.className = 'dev-pill hidden';
  const upd = createNode('button'); upd.id = 'btnUpdateReady'; upd.className = 'btn-update-pill hidden';
  const cta = createNode('div'); cta.id = 'webDesktopAppCta'; cta.className = 'web-app-cta hidden';
  const stats = createNode('div'); stats.id = 'navStatsChip'; stats.className = 'stats-chip';
  const admin = createNode('button'); admin.id = 'btnAdminPanel'; admin.className = 'btn-sm btn-admin hidden';
  const login = createNode('button'); login.id = 'btnDiscordLogin'; login.className = 'btn-sm btn-discord';
  const pill = createNode('button'); pill.id = 'profilePill'; pill.className = 'profile-pill';
  const settings = createNode('button'); settings.id = 'btnOpenSettings'; settings.className = 'btn-icon-nav';
  const logout = createNode('button'); logout.id = 'btnDiscordLogout'; logout.className = 'btn-sm btn-ghost btn-signout hidden';
  [dev, upd, cta, stats, admin, login, pill, settings, logout].forEach((el) => navRight.appendChild(el));

  const toggle = createNode('button'); toggle.id = 'btnMobileNavToggle'; toggle.className = 'nav-hamburger-btn';
  toggle.setAttribute('aria-label', 'Open menu');
  toggle.setAttribute('aria-expanded', 'false');
  toggle.setAttribute('aria-controls', 'mobileNavDrawer');
  const backdrop = createNode('div'); backdrop.id = 'mobileNavBackdrop'; backdrop.className = 'mobile-nav-backdrop';
  const drawer = createNode('div'); drawer.id = 'mobileNavDrawer'; drawer.className = 'mobile-nav-drawer';
  const profileCard = createNode('div'); profileCard.className = 'mobile-nav-profile-card';
  const profileRow = createNode('div'); profileRow.className = 'mobile-nav-profile-row';
  const authRow = createNode('div'); authRow.className = 'mobile-nav-auth-row';
  profileCard.appendChild(profileRow); profileCard.appendChild(authRow);
  const links = createNode('div'); links.className = 'mobile-nav-links';
  const footer = createNode('div'); footer.className = 'mobile-nav-footer';
  drawer.appendChild(profileCard); drawer.appendChild(links); drawer.appendChild(footer);

  header.appendChild(navLeft);
  header.appendChild(navRight);
  header.appendChild(toggle);
  header.appendChild(backdrop);
  header.appendChild(drawer);
  body.appendChild(header);

  const docListeners = {};
  const doc = {
    body,
    querySelector: (sel) => body.querySelector(sel),
    getElementById: (id) => body.all().find((x) => x.id === id) || null,
    addEventListener: (t, f) => { (docListeners[t] = docListeners[t] || []).push(f); },
    dispatchEvent: (t, ev) => { (docListeners[t] || []).forEach((f) => f(ev || {})); },
  };
  return { doc, header, navLeft, navRight, toggle, backdrop, drawer };
}

test('lobby index.html includes CSP-safe mobile hamburger drawer markup while preserving all existing nav IDs', () => {
  const html = readRepoFile('electron-client/renderer/index.html');
  const headerMatch = html.match(/<header class="topnav">([\s\S]*?)<\/header>/);
  assert.ok(headerMatch, 'expected <header class="topnav"> in index.html');
  const headerHtml = headerMatch[1];

  // Zero inline style attributes inside topnav header
  assert.equal(/\bstyle\s*=/i.test(headerHtml), false, 'topnav header must have zero inline style attributes');

  // New mobile portrait hamburger toggle + backdrop + drawer
  assert.match(headerHtml, /id="btnMobileNavToggle"/);
  assert.match(headerHtml, /class="nav-hamburger-btn"/);
  assert.match(headerHtml, /aria-expanded="false"/);
  assert.match(headerHtml, /aria-controls="mobileNavDrawer"/);
  assert.match(headerHtml, /id="mobileNavBackdrop"/);
  assert.match(headerHtml, /id="mobileNavDrawer"/);

  // All existing lobby topnav IDs remain intact and unique
  const preservedIds = [
    'brandHome',
    'btnPlay',
    'tutorialNavPill',
    'btnNavTutorial',
    'tabLobbies',
    'tabHistory',
    'tabMapMaker',
    'navStatsChip',
    'btnAdminPanel',
    'btnDiscordLogin',
    'profilePill',
    'btnOpenSettings',
    'btnDiscordLogout',
  ];
  for (const id of preservedIds) {
    const matches = headerHtml.match(new RegExp(`id="${id}"`, 'g')) || [];
    assert.equal(matches.length, 1, `expected unique id="${id}" inside topnav header`);
  }
});

test('topnav.css scopes single-row 54px bar + hamburger drawer strictly to mobile portrait', () => {
  const css = readRepoFile('web/front/topnav.css');
  assert.match(css, /\.nav-hamburger-btn\s*\{[\s\S]*?display:\s*none;/);
  assert.match(css, /@media\s*\(max-width:\s*768px\)\s*and\s*\(min-height:\s*501px\)/);
  assert.match(css, /\.topnav\.is-mobile-menu-open\s+\.mobile-nav-drawer/);
  assert.match(css, /\.topnav\.is-mobile-menu-open\s+\.mobile-nav-backdrop/);
});

test('app.js mobile nav drawer toggles cleanly, restores DOM on close, and obeys strict CSP', () => {
  const appSrc = readRepoFile('electron-client/renderer/mobile_navigation.js').replace(/\r\n/g, '\n');
  const fnMatch = appSrc.match(/const mobileNavRestoreStack = \[\];[\s\S]*?function setMobileNavDrawer\(open\) \{[\s\S]*?\n  \}\n\n  function setMobilePlayersDrawer/);
  assert.ok(fnMatch, 'expected setMobileNavDrawer helper in mobile_navigation.js');

  const fnCode = fnMatch[0].replace(/\n\n  function setMobilePlayersDrawer$/, '');
  const { doc, header, navLeft, navRight, toggle, backdrop, drawer } = makeFakeDom();
  const state = { mobileNavDrawerOpen: false };
  const winListeners = {};
  const win = {
    innerWidth: 390,
    innerHeight: 844,
    addEventListener: (t, f) => { (winListeners[t] = winListeners[t] || []).push(f); },
    dispatchEvent: (t, ev) => { (winListeners[t] || []).forEach((f) => f(ev || {})); },
  };

  const sandbox = {
    document: doc,
    window: win,
    state,
    $: (id) => doc.getElementById(id),
  };
  vm.runInNewContext(
    `${fnCode}
    $('btnMobileNavToggle').addEventListener('click', () => setMobileNavDrawer(!state.mobileNavDrawerOpen));
    $('mobileNavBackdrop').addEventListener('click', () => setMobileNavDrawer(false));
    $('mobileNavDrawer').addEventListener('click', (ev) => {
      if (!state.mobileNavDrawerOpen || !ev.target || typeof ev.target.closest !== 'function') return;
      const trigger = ev.target.closest('a, button');
      if (trigger && trigger.id !== 'btnHideNavTutorial') setMobileNavDrawer(false);
    });
    document.addEventListener('keydown', (ev) => {
      if (ev.key === 'Escape' && state.mobileNavDrawerOpen) {
        setMobileNavDrawer(false);
        const btn = $('btnMobileNavToggle');
        if (btn && typeof btn.focus === 'function') btn.focus();
      }
    });
    window.addEventListener('resize', () => {
      if (state.mobileNavDrawerOpen && (window.innerWidth > 768 || window.innerHeight <= 500)) {
        setMobileNavDrawer(false);
      }
    });
    `,
    sandbox
  );

  // Open via hamburger toggle
  toggle.click();
  assert.equal(header.classList.contains('is-mobile-menu-open'), true);
  assert.equal(toggle.getAttribute('aria-expanded'), 'true');
  assert.equal(toggle.getAttribute('aria-label'), 'Close menu');
  assert.ok(drawer.querySelector('#profilePill'));
  assert.ok(drawer.querySelector('#btnOpenSettings'));
  assert.ok(drawer.querySelector('.nav-tabs'));
  assert.ok(drawer.querySelector('#tutorialNavPill'));
  assert.ok(drawer.querySelector('#navStatsChip'));

  // Clicking hide-tutorial button does not prematurely close drawer; clicking a nav tab does
  doc.getElementById('btnHideNavTutorial').click();
  assert.equal(header.classList.contains('is-mobile-menu-open'), true);
  doc.getElementById('tabHistory').click();
  assert.equal(header.classList.contains('is-mobile-menu-open'), false);
  assert.equal(toggle.getAttribute('aria-expanded'), 'false');
  assert.ok(navLeft.querySelector('.nav-tabs'));
  assert.ok(navRight.querySelector('#profilePill'));

  // Open & close via backdrop
  toggle.click();
  assert.equal(header.classList.contains('is-mobile-menu-open'), true);
  backdrop.click();
  assert.equal(header.classList.contains('is-mobile-menu-open'), false);

  // Open & close via Escape (focuses toggle)
  toggle.click();
  doc.dispatchEvent('keydown', { key: 'Escape' });
  assert.equal(header.classList.contains('is-mobile-menu-open'), false);
  assert.equal(toggle.focused, true);

  // Open & auto-close on resize to desktop or landscape
  toggle.click();
  win.innerWidth = 1024;
  win.dispatchEvent('resize');
  assert.equal(header.classList.contains('is-mobile-menu-open'), false);

  win.innerWidth = 667;
  win.innerHeight = 375;
  toggle.click();
  win.dispatchEvent('resize');
  assert.equal(header.classList.contains('is-mobile-menu-open'), false);

  // Strict CSP check: zero inline style and zero innerHTML across all nodes
  assert.equal(header.all().every((n) => n.styleSet.length === 0 && !n.innerHTMLUsed), true);
});
