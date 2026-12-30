/* ==========================================================================
   Ants & Uncles -- Shared Unified Top Navigation Bar Engine
   Private script (export/private.txt). One ES5 engine for both:
     - /play (web/shell.html, loaded via web/site/site_hooks.js): hydrates
       the static <header class="topnav"> in place without breaking
       standalone public builds (build_web.sh) or antsPlayerLeave guards.
     - Site pages (/admin, /matches, /match): renders the exact 62px lobby
       top bar into <header class="topnav topnav--site" data-topnav-page="...">
       using pure CSP-safe DOM APIs (createElement / createElementNS +
       textContent; no HTML strings, no inline style attributes).
   ========================================================================== */
(function (root, factory) {
    'use strict';
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else api.init(root, root.document);
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    var SVG_NS = 'http://www.w3.org/2000/svg';
    var PIC_HEX_RE = /^[0-9a-f]{32}$/;
    var LOGIN_POLL_MS = 4000;
    var LOGIN_POLL_MAX = 45;
    var DESKTOP_RELEASE_URL = 'https://github.com/dchadd427/ants/releases/latest';

    function isAdminRole(role) {
        var r = String(role || '').toLowerCase();
        return r === 'admin' || r === 'owner';
    }

    function isModRole(role) {
        var r = String(role || '').toLowerCase();
        return r === 'mod' || r === 'moderator' || isAdminRole(r);
    }

    function extractYou(me) {
        if (!me || typeof me !== 'object' || Array.isArray(me)) return null;
        var you = me.you && typeof me.you === 'object' && !Array.isArray(me.you) ? me.you : null;
        if (!you || typeof you.name !== 'string' || !you.name.trim()) return null;
        return you;
    }

    function makeEl(doc, tag, cls, text) {
        var node = doc.createElement(tag);
        if (cls) node.className = cls;
        if (text !== undefined && text !== null) node.textContent = text;
        return node;
    }

    function makeSvg(doc, attrs, shapes) {
        var svg = doc.createElementNS(SVG_NS, 'svg');
        var keys = Object.keys(attrs);
        var i;
        for (i = 0; i < keys.length; i++) svg.setAttribute(keys[i], attrs[keys[i]]);
        for (i = 0; i < shapes.length; i++) {
            var spec = shapes[i];
            var child = doc.createElementNS(SVG_NS, spec[0]);
            var sk = Object.keys(spec[1]);
            for (var j = 0; j < sk.length; j++) child.setAttribute(sk[j], spec[1][sk[j]]);
            svg.appendChild(child);
        }
        return svg;
    }

    function buildPencilIcon(doc) {
        return makeSvg(doc, {
            'class': 'profile-edit-ico',
            viewBox: '0 0 24 24',
            fill: 'none',
            stroke: 'currentColor',
            'stroke-width': '2',
            'stroke-linecap': 'round',
            'stroke-linejoin': 'round',
            'aria-hidden': 'true'
        }, [
            ['path', { d: 'M12 20h9' }],
            ['path', { d: 'M16.5 3.5a2.121 2.121 0 0 1 3 3L7 19l-4 1 1-4L16.5 3.5z' }]
        ]);
    }

    function buildSettingsIcon(doc) {
        return makeSvg(doc, {
            viewBox: '0 0 24 24',
            fill: 'none',
            stroke: 'currentColor',
            'stroke-width': '2',
            'stroke-linecap': 'round',
            'stroke-linejoin': 'round',
            'aria-hidden': 'true'
        }, [
            ['circle', { cx: '12', cy: '12', r: '3' }],
            ['path', {
                d: 'M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z'
            }]
        ]);
    }

    function buildHamburgerButton(doc) {
        var btn = makeEl(doc, 'button', 'nav-hamburger-btn');
        btn.id = 'btnMobileNavToggle';
        btn.type = 'button';
        btn.setAttribute('aria-label', 'Open menu');
        btn.setAttribute('aria-expanded', 'false');
        btn.setAttribute('aria-controls', 'mobileNavDrawer');
        var bars = makeEl(doc, 'span', 'nav-hamburger-bars');
        bars.setAttribute('aria-hidden', 'true');
        bars.appendChild(makeEl(doc, 'span', 'nav-hamburger-bar'));
        bars.appendChild(makeEl(doc, 'span', 'nav-hamburger-bar'));
        bars.appendChild(makeEl(doc, 'span', 'nav-hamburger-bar'));
        btn.appendChild(bars);
        return btn;
    }

    function ensureMobileNavScaffold(doc, topnav) {
        var toggleBtn = doc.getElementById ? doc.getElementById('btnMobileNavToggle') : null;
        if (!toggleBtn) {
            toggleBtn = buildHamburgerButton(doc);
            topnav.appendChild(toggleBtn);
        }
        var backdrop = doc.getElementById ? doc.getElementById('mobileNavBackdrop') : null;
        if (!backdrop) {
            backdrop = makeEl(doc, 'div', 'mobile-nav-backdrop');
            backdrop.id = 'mobileNavBackdrop';
            backdrop.setAttribute('aria-hidden', 'true');
            topnav.appendChild(backdrop);
        }
        var drawer = doc.getElementById ? doc.getElementById('mobileNavDrawer') : null;
        if (!drawer) {
            drawer = makeEl(doc, 'div', 'mobile-nav-drawer');
            drawer.id = 'mobileNavDrawer';
            drawer.setAttribute('aria-label', 'Mobile navigation menu');
            var profileCard = makeEl(doc, 'div', 'mobile-nav-profile-card');
            profileCard.appendChild(makeEl(doc, 'div', 'mobile-nav-profile-row'));
            profileCard.appendChild(makeEl(doc, 'div', 'mobile-nav-auth-row'));
            drawer.appendChild(profileCard);
            drawer.appendChild(makeEl(doc, 'div', 'mobile-nav-links'));
            drawer.appendChild(makeEl(doc, 'div', 'mobile-nav-footer'));
            topnav.appendChild(drawer);
        }
        return { toggleBtn: toggleBtn, backdrop: backdrop, drawer: drawer };
    }

    function nextSiblingOf(el) {
        if (!el || !el.parentNode) return null;
        if (el.nextSibling !== undefined) return el.nextSibling;
        var kids = el.parentNode.children;
        if (!kids || typeof kids.indexOf !== 'function') return null;
        var idx = kids.indexOf(el);
        return idx >= 0 && idx + 1 < kids.length ? kids[idx + 1] : null;
    }

    function findInteractiveAncestor(target, stopAt) {
        var cur = target;
        while (cur && cur !== stopAt) {
            var tag = cur.tagName ? String(cur.tagName).toLowerCase() : '';
            if (tag === 'a' || tag === 'button') return cur;
            cur = cur.parentNode;
        }
        return null;
    }

    function buildAdminLink(doc, isPlay, isAdminPage) {
        var link = makeEl(doc, 'a', 'btn-sm btn-admin' + (isAdminPage ? ' active' : ''), 'Admin');
        link.id = 'btnAdminPanel';
        link.setAttribute('href', '/admin');
        link.setAttribute('title', 'Admin & Moderation');
        if (isAdminPage) link.setAttribute('aria-current', 'page');
        if (isPlay) {
            link.setAttribute('data-nav-href', '/admin');
            link.setAttribute('data-nav-label', 'Admin');
        }
        return link;
    }

    function buildSiteBar(doc, topnav, pageKind) {
        topnav.textContent = '';
        if (topnav.classList && topnav.classList.add) topnav.classList.add('topnav--site');

        // Left group: Brand lockup + PLAY CTA + Main navigation tabs
        var left = makeEl(doc, 'div', 'nav-left');

        var brand = makeEl(doc, 'a', 'brand-lockup');
        brand.id = 'brandHome';
        brand.setAttribute('href', '/');
        brand.setAttribute('title', 'Ants & Uncles Home');
        var emblemWrap = makeEl(doc, 'div', 'brand-emblem');
        var emblemImg = makeEl(doc, 'img');
        emblemImg.id = 'brandEmblemImg';
        emblemImg.setAttribute('src', '/assets/ui_3d/app_icon_3d.png?v=5');
        emblemImg.setAttribute('alt', 'Ants & Uncles');
        emblemWrap.appendChild(emblemImg);
        brand.appendChild(emblemWrap);
        brand.appendChild(makeEl(doc, 'span', 'brand-word', 'Ants & Uncles'));
        left.appendChild(brand);

        var playCta = makeEl(doc, 'a', 'play-cta');
        playCta.id = 'btnPlay';
        playCta.setAttribute('href', '/?action=play');
        playCta.setAttribute('title', 'Play Ants & Uncles');
        var playIco = makeEl(doc, 'span', 'play-cta-icon', '\u25b6');
        playIco.id = 'btnPlayIcon';
        playIco.setAttribute('aria-hidden', 'true');
        var playLbl = makeEl(doc, 'span', '', 'PLAY');
        playLbl.id = 'btnPlayLabel';
        playCta.appendChild(playIco);
        playCta.appendChild(playLbl);
        left.appendChild(playCta);

        var nav = makeEl(doc, 'nav', 'nav-tabs');
        nav.setAttribute('aria-label', 'Main navigation');
        var tabs = [
            { id: 'tabLobbies', href: '/?view=lobbies', label: 'Lobbies', active: false },
            { id: 'tabHistory', href: '/matches', label: 'Match History', active: pageKind === 'matches' || pageKind === 'match' },
            { id: 'tabMapMaker', href: '/?view=mapmaker', label: 'Map Maker', active: false }
        ];
        for (var i = 0; i < tabs.length; i++) {
            var t = tabs[i];
            var a = makeEl(doc, 'a', 'nav-tab' + (t.active ? ' active' : ''), t.label);
            a.id = t.id;
            a.setAttribute('href', t.href);
            if (t.active) a.setAttribute('aria-current', 'page');
            nav.appendChild(a);
        }
        left.appendChild(nav);

        // Right group: DEV badge, Desktop App CTA, live stats, (dynamic Admin), Discord login, profile pill, settings, sign out
        var right = makeEl(doc, 'div', 'nav-right');

        var devBadge = makeEl(doc, 'span', 'dev-pill hidden', 'DEV');
        devBadge.id = 'devServerBadge';
        devBadge.setAttribute('title', 'Connected to local development server');
        right.appendChild(devBadge);

        var desktopCta = makeEl(doc, 'div', 'web-app-cta hidden');
        desktopCta.id = 'webDesktopAppCta';
        var dlBtn = makeEl(doc, 'a', 'btn-sm btn-gold-outline', 'Download App');
        dlBtn.id = 'btnDownloadDesktopApp';
        dlBtn.setAttribute('href', DESKTOP_RELEASE_URL);
        dlBtn.setAttribute('target', '_blank');
        dlBtn.setAttribute('rel', 'noopener noreferrer');
        dlBtn.setAttribute('title', 'Download the native 3D Ants & Uncles desktop app');
        var openAppBtn = makeEl(doc, 'button', 'btn-app-link', 'Open Installed App');
        openAppBtn.id = 'btnLaunchInstalledApp';
        openAppBtn.type = 'button';
        openAppBtn.setAttribute('title', 'Open installed desktop app via ants3d://');
        desktopCta.appendChild(dlBtn);
        desktopCta.appendChild(openAppBtn);
        right.appendChild(desktopCta);

        var statsChip = makeEl(doc, 'div', 'stats-chip');
        statsChip.id = 'navStatsChip';
        statsChip.setAttribute('title', 'Live server status');
        var dot = makeEl(doc, 'span', 'dot-live');
        dot.id = 'navConnDot';
        var liveWrap = makeEl(doc, 'span');
        var matchesCount = makeEl(doc, 'b', '', '0');
        matchesCount.id = 'navMatchesCount';
        liveWrap.appendChild(matchesCount);
        liveWrap.appendChild(doc.createTextNode(' live'));
        var sep = makeEl(doc, 'span', 'stats-sep', '\u00b7');
        sep.setAttribute('aria-hidden', 'true');
        var onlineWrap = makeEl(doc, 'span');
        var onlineCount = makeEl(doc, 'b', '', '0');
        onlineCount.id = 'navOnlineCount';
        onlineWrap.appendChild(onlineCount);
        onlineWrap.appendChild(doc.createTextNode(' online'));
        statsChip.appendChild(dot);
        statsChip.appendChild(liveWrap);
        statsChip.appendChild(sep);
        statsChip.appendChild(onlineWrap);
        right.appendChild(statsChip);

        var loginBtn = makeEl(doc, 'button', 'btn-sm btn-discord hidden', 'Sign in');
        loginBtn.id = 'btnDiscordLogin';
        loginBtn.type = 'button';
        loginBtn.setAttribute('title', 'Sign in');
        right.appendChild(loginBtn);

        var pill = makeEl(doc, 'a', 'profile-pill');
        pill.id = 'profilePill';
        pill.setAttribute('href', '/?action=profile');
        pill.setAttribute('title', 'Edit Your Name');
        pill.setAttribute('aria-label', 'Edit Your Name');
        var avatar = makeEl(doc, 'div', 'avatar is-guest', 'G');
        avatar.id = 'profileAvatar';
        var meta = makeEl(doc, 'div', 'profile-meta');
        var nameEl = makeEl(doc, 'span', 'profile-name');
        nameEl.id = 'profileName';
        nameEl.appendChild(makeEl(doc, 'span', 'profile-name-text', 'Guest'));
        var subEl = makeEl(doc, 'span', 'profile-sub', 'Guest');
        subEl.id = 'profileStatus';
        meta.appendChild(nameEl);
        meta.appendChild(subEl);
        pill.appendChild(avatar);
        pill.appendChild(meta);
        pill.appendChild(buildPencilIcon(doc));
        right.appendChild(pill);

        var settingsBtn = makeEl(doc, 'a', 'btn-icon-nav');
        settingsBtn.id = 'btnOpenSettings';
        settingsBtn.setAttribute('href', '/?action=settings');
        settingsBtn.setAttribute('title', 'Settings & Profile');
        settingsBtn.setAttribute('aria-label', 'Settings & Profile');
        settingsBtn.appendChild(buildSettingsIcon(doc));
        right.appendChild(settingsBtn);

        var logoutBtn = makeEl(doc, 'button', 'btn-sm btn-ghost btn-signout hidden', 'Sign Out');
        logoutBtn.id = 'btnDiscordLogout';
        logoutBtn.type = 'button';
        logoutBtn.setAttribute('title', 'Sign out');
        right.appendChild(logoutBtn);

        topnav.appendChild(left);
        topnav.appendChild(right);
    }

    function isEmbeddedAdmin(win, pageKind) {
        if (pageKind !== 'admin') return false;
        var search = (win && win.location && win.location.search) || '';
        if (/(^|[?&])embed=1(&|$)/.test(search)) {
            try {
                if (win.sessionStorage && typeof win.sessionStorage.setItem === 'function') {
                    win.sessionStorage.setItem('ants_admin_embed', '1');
                }
            } catch (e) {}
            return true;
        }
        try {
            return !!(win && win.sessionStorage && typeof win.sessionStorage.getItem === 'function' &&
                win.sessionStorage.getItem('ants_admin_embed') === '1');
        } catch (e) {
            return false;
        }
    }

    function init(win, doc) {
        if (!win || !doc || !doc.body) return null;
        var topnav = doc.querySelector ? doc.querySelector('header.topnav') : null;
        var pageKind = (topnav && topnav.getAttribute && topnav.getAttribute('data-topnav-page')) || '';
        if ((doc.body.classList && doc.body.classList.contains('embed')) || isEmbeddedAdmin(win, pageKind)) {
            if (doc.body.classList && doc.body.classList.add) doc.body.classList.add('embed');
            if (topnav && topnav.classList && topnav.classList.add) topnav.classList.add('hidden');
            return null;
        }
        if (!topnav) return null;

        var isSiteMode = !!pageKind && pageKind !== 'play';
        var isPlayMode = !isSiteMode;

        if (isSiteMode) {
            buildSiteBar(doc, topnav, pageKind);
        }

        function $(id) { return doc.getElementById ? doc.getElementById(id) : null; }

        function readClientSettings() {
            try {
                var raw = win.localStorage && win.localStorage.getItem('ants_uncles_settings_v2');
                return raw ? JSON.parse(raw) : {};
            } catch (e) {
                return {};
            }
        }

        // 1. Brand emblem (3D icon with fallback)
        var emblem = $('brandEmblemImg');
        if (emblem) {
            var fallbackSrc = isSiteMode ? '/app/icon-192.png' : 'app/icon-192.png';
            emblem.onerror = function () { emblem.onerror = null; emblem.src = fallbackSrc; };
            emblem.src = '/assets/ui_3d/app_icon_3d.png?v=5';
        }

        // 2. Hydrate /play static elements when in play mode
        if (isPlayMode) {
            ['navStatsChip', 'profilePill'].forEach(function (id) {
                var el = $(id);
                if (el && el.classList) el.classList.remove('hidden');
            });
            var playPill = $('profilePill');
            if (playPill) {
                playPill.setAttribute('href', '/?action=profile');
                playPill.setAttribute('data-nav-href', '/?action=profile');
            }
        }

        // Show DEV badge on localhost
        var devBadge = $('devServerBadge');
        var hostName = win.location && win.location.hostname ? win.location.hostname : '';
        if (devBadge && (hostName === 'localhost' || hostName === '127.0.0.1')) {
            devBadge.textContent = 'DEV \u00b7 ' + (win.location.host || hostName);
            devBadge.classList.remove('hidden');
        }

        // Show Desktop App CTA on desktop browsers (never inside the Electron app or mobile browsers)
        var desktopCta = $('webDesktopAppCta');
        var ua = (win.navigator && win.navigator.userAgent) || '';
        var isMobile = /android|iphone|ipad|ipod|mobile/i.test(ua);
        var isElectron = /electron\//i.test(ua) || !!(win.antsApi) || !!(win.AntsPlatform && win.AntsPlatform.isElectron);
        if (desktopCta) {
            if (!isMobile && !isElectron) {
                desktopCta.classList.remove('hidden');
            } else {
                desktopCta.classList.add('hidden');
            }
        }
        var launchInstalled = $('btnLaunchInstalledApp');
        if (launchInstalled) {
            if (isElectron && launchInstalled.classList) {
                launchInstalled.classList.add('hidden');
            }
            launchInstalled.addEventListener('click', function () {
                if (isElectron) return;
                try { win.location.href = 'ants3d://open'; } catch (e) {}
            });
        }

        // 3. Live match indicator on /play profile subtitle
        var profileSub = $('profileStatus');
        function isReplayMode() {
            if (typeof win.ANTS_REPLAY_MODE === 'boolean') return win.ANTS_REPLAY_MODE;
            return /(^|[?&])(replay|spectate|live|local)=/.test((win.location && win.location.search) || '');
        }
        function isLiveMode() {
            if (typeof win.ANTS_LIVE_MODE === 'boolean') return win.ANTS_LIVE_MODE;
            var search = (win.location && win.location.search) || '';
            return /(^|[?&])(spectate|live)=/.test(search) && !/(^|[?&])replay=/.test(search) && !/(^|[?&])local=/.test(search);
        }
        function syncPlayState() {
            if (!isPlayMode || !profileSub) return;
            var replay = isReplayMode();
            var live = replay && isLiveMode();
            var running = false;
            try {
                running = !!win.isReadyToPlay && typeof win.Module !== 'undefined' && win.Module &&
                    typeof win.Module._ants_match_running === 'function' && win.Module._ants_match_running() === 1;
            } catch (e) {}
            var inOnline = Array.isArray(win.ANTS_ARGS) && win.ANTS_ARGS.indexOf('--join-url') !== -1 && !win.__antsMatchOver;
            var active = !replay && (running || inOnline);
            profileSub.textContent = replay ? (live ? 'Spectating' : 'Replay') : (active ? 'In Match' : 'Online');
        }
        if (isPlayMode) {
            syncPlayState();
            if (typeof win.setTimeout === 'function') win.setTimeout(syncPlayState, 0);
            if (typeof doc.addEventListener === 'function') doc.addEventListener('DOMContentLoaded', syncPlayState);
            if (typeof win.setInterval === 'function') win.setInterval(syncPlayState, 1500);
        }

        // 3b. Cross-tab active-match safety lock & secondary-tab return-to-lobby cooperation (Web only; no-op in Electron)
        var GUARD_CHANNEL = 'ants_lobby_tab_guard_v1';
        var GUARD_LEASE_KEY = 'ants_lobby_tab_guard_lease_v1';
        var WATCH_CHANNEL = 'ants-watch';
        var SIDE_KEY = 'ants.side';

        function isActivePlayMatch() {
            if (!isPlayMode || isReplayMode()) return false;
            if (win.__antsMatchOver === true) return false;
            var running = false;
            try {
                running = !!win.isReadyToPlay && typeof win.Module !== 'undefined' && win.Module &&
                    typeof win.Module._ants_match_running === 'function' && win.Module._ants_match_running() === 1;
            } catch (e) {}
            if (running) return true;
            if (Array.isArray(win.ANTS_ARGS)) {
                if (win.ANTS_ARGS.indexOf('--join-url') !== -1 ||
                    win.ANTS_ARGS.indexOf('--bot') !== -1 ||
                    win.ANTS_ARGS.indexOf('--tutorial') !== -1) {
                    return true;
                }
            }
            var search = (win.location && win.location.search) || '';
            return /(^|[?&])(join|tutorial|map)=/.test(search);
        }

        function currentPlayRoomCode() {
            if (Array.isArray(win.ANTS_ARGS)) {
                var idx = win.ANTS_ARGS.indexOf('--room');
                if (idx !== -1 && idx + 1 < win.ANTS_ARGS.length && typeof win.ANTS_ARGS[idx + 1] === 'string') {
                    var argCode = win.ANTS_ARGS[idx + 1].trim();
                    if (/^[A-Za-z0-9_-]{1,32}$/.test(argCode)) return argCode;
                }
            }
            var search = (win.location && win.location.search) || '';
            var m = /(?:^|[?&])room=([A-Za-z0-9_-]{1,32})(?:&|$)/.exec(search);
            return m ? m[1] : '';
        }

        if (isPlayMode && !isElectron) {
            var playTabId = 'play-' + Date.now().toString(36) + '-' + Math.floor(Math.random() * 0xffffff).toString(16);
            var guardTalk = null;
            var guardTimer = null;
            var writePlayLease = function () {
                if (!isActivePlayMatch()) return false;
                try {
                    if (win.localStorage && typeof win.localStorage.setItem === 'function') {
                        win.localStorage.setItem(GUARD_LEASE_KEY, JSON.stringify({
                            tabId: playTabId,
                            inMatch: true,
                            roomCode: currentPlayRoomCode(),
                            ts: Date.now()
                        }));
                    }
                } catch (e) {}
                return true;
            };
            var clearPlayLease = function () {
                try {
                    if (win.localStorage && typeof win.localStorage.getItem === 'function' && typeof win.localStorage.removeItem === 'function') {
                        var raw = win.localStorage.getItem(GUARD_LEASE_KEY);
                        var parsed = raw ? JSON.parse(raw) : null;
                        if (parsed && parsed.tabId === playTabId) {
                            win.localStorage.removeItem(GUARD_LEASE_KEY);
                        }
                    }
                } catch (e) {}
                if (guardTalk) {
                    try { guardTalk.postMessage({ type: 'release', tabId: playTabId, ts: Date.now() }); } catch (e) {}
                }
            };
            var publishPlayPresence = function (extra) {
                if (!writePlayLease() || !guardTalk) return;
                var msg = {
                    type: 'presence',
                    tabId: playTabId,
                    inMatch: true,
                    roomCode: currentPlayRoomCode(),
                    ts: Date.now()
                };
                if (extra) {
                    if (extra.toTabId) msg.toTabId = extra.toTabId;
                    if (extra.probeId) msg.probeId = extra.probeId;
                }
                try { guardTalk.postMessage(msg); } catch (e) {}
            };
            if (typeof win.BroadcastChannel === 'function') {
                try {
                    guardTalk = new win.BroadcastChannel(GUARD_CHANNEL);
                    guardTalk.onmessage = function (ev) {
                        var data = ev && ev.data;
                        if (!data || typeof data !== 'object') return;
                        if ((data.type === 'probe' || data.type === 'takeover') && isActivePlayMatch()) {
                            publishPlayPresence({
                                toTabId: typeof data.fromTabId === 'string' ? data.fromTabId : '',
                                probeId: typeof data.probeId === 'string' ? data.probeId : ''
                            });
                        }
                    };
                } catch (e) { guardTalk = null; }
            }
            publishPlayPresence(null);
            if (typeof win.setInterval === 'function') {
                guardTimer = win.setInterval(function () {
                    if (isActivePlayMatch()) writePlayLease();
                    else clearPlayLease();
                }, 2500);
            }
            var stopPlayGuard = function () {
                if (guardTimer !== null && typeof win.clearInterval === 'function') {
                    win.clearInterval(guardTimer);
                    guardTimer = null;
                }
                clearPlayLease();
                if (guardTalk) {
                    try { if (typeof guardTalk.close === 'function') guardTalk.close(); } catch (e) {}
                    guardTalk = null;
                }
            };
            if (typeof win.addEventListener === 'function') {
                win.addEventListener('pagehide', stopPlayGuard);
                win.addEventListener('beforeunload', stopPlayGuard);
            }
        }

        if (!isElectron && (isSiteMode || isReplayMode()) && typeof win.BroadcastChannel === 'function') {
            var readSide = function () {
                try { return (win.sessionStorage && win.sessionStorage.getItem(SIDE_KEY)) || ''; } catch (e) { return ''; }
            };
            var writeSide = function (val) {
                try {
                    if (!win.sessionStorage) return;
                    if (val) win.sessionStorage.setItem(SIDE_KEY, val);
                    else win.sessionStorage.removeItem(SIDE_KEY);
                } catch (e) {}
            };
            var initialSide = readSide() || ((win.history && win.history.length === 1) ? (pageKind || 'watch') : '');
            if (initialSide) {
                var sideTalk = null;
                var sideToken = '';
                var sideCallback = null;
                var sideHeard = false;
                var sideWaiting = false;
                var askLobby = function (cb) {
                    if (!sideTalk) return false;
                    sideToken = String(Math.random()).slice(2);
                    sideCallback = cb;
                    try {
                        sideTalk.postMessage({ t: 'back', side: initialSide, token: sideToken });
                        return true;
                    } catch (e) {
                        sideCallback = null;
                        return false;
                    }
                };
                try {
                    sideTalk = new win.BroadcastChannel(WATCH_CHANNEL);
                    sideTalk.onmessage = function (ev) {
                        var d = ev && ev.data;
                        var cb = sideCallback;
                        if (cb && d && d.t === 'here' && d.token === sideToken) {
                            sideCallback = null;
                            cb();
                        }
                    };
                    askLobby(function () {
                        sideHeard = true;
                        writeSide(initialSide);
                    });
                } catch (e) { sideTalk = null; }

                topnav.addEventListener('click', function (ev) {
                    if (!sideTalk || !sideHeard || !ev || ev.ctrlKey || ev.metaKey || ev.shiftKey || ev.altKey || ev.button) return;
                    var link = findInteractiveAncestor(ev.target, topnav);
                    if (!link) return;
                    var href = link.getAttribute ? (link.getAttribute('href') || '') : '';
                    if (href !== '/' && href !== '/?view=lobbies') return;
                    if (typeof ev.preventDefault === 'function') ev.preventDefault();
                    if (sideWaiting) return;
                    sideWaiting = true;
                    var timer = null;
                    var fallback = function () {
                        sideWaiting = false;
                        sideCallback = null;
                        writeSide('');
                        if (win.location && typeof win.location.assign === 'function') win.location.assign(href);
                    };
                    if (!askLobby(function () {
                        if (timer !== null && typeof win.clearTimeout === 'function') win.clearTimeout(timer);
                        try { if (typeof win.close === 'function') win.close(); } catch (e) {}
                        if (typeof win.setTimeout === 'function') win.setTimeout(fallback, 350);
                    })) {
                        fallback();
                    } else if (typeof win.setTimeout === 'function') {
                        timer = win.setTimeout(fallback, 250);
                    }
                });
            }
        }

        // 4. Live server stats chip (/stats + /live)
        function fetchJson(url, creds) {
            if (typeof win.fetch !== 'function') return Promise.resolve(null);
            return win.fetch(url, { cache: 'no-store', credentials: creds || 'omit' })
                .then(function (r) { return r && r.ok ? r.json() : null; })
                .catch(function () { return null; });
        }

        function refreshStats() {
            if (doc.hidden) return Promise.resolve();
            return Promise.all([fetchJson('/stats', 'omit'), fetchJson('/live', 'omit')]).then(function (pair) {
                var stats = pair[0], live = pair[1];
                var dot = $('navConnDot'), mEl = $('navMatchesCount'), oEl = $('navOnlineCount');
                var ok = !!(stats || live);
                if (dot && dot.classList) dot.classList.toggle('offline', !ok);
                if (!ok) return;
                var now = stats && stats.now && typeof stats.now === 'object' ? stats.now : null;
                var liveCount = 0;
                if (now && typeof now.matches === 'number' && isFinite(now.matches)) liveCount = now.matches;
                else if (live && Array.isArray(live.live)) liveCount = live.live.length;
                else if (live && typeof live.count === 'number' && isFinite(live.count)) liveCount = live.count;
                var onlineCount = 0;
                if (now && typeof now.players === 'number' && isFinite(now.players)) onlineCount = now.players;
                if (mEl) mEl.textContent = String(liveCount);
                if (oEl) oEl.textContent = String(onlineCount);
            });
        }
        refreshStats();
        if (typeof win.setInterval === 'function') win.setInterval(refreshStats, 15000);
        if (typeof doc.addEventListener === 'function') {
            doc.addEventListener('visibilitychange', function () { if (!doc.hidden) refreshStats(); });
        }

        // 5. Unified account auth, profile pill, role badge, and admin-only button (/hub/me, /hub/auth/methods, /hub/auth/account, /hub/login, /hub/logout)
        var navRight = topnav.querySelector ? topnav.querySelector('.nav-right') : null;
        var loginBtn = $('btnDiscordLogin');
        var logoutBtn = $('btnDiscordLogout');
        var avatarEl = $('profileAvatar');
        var nameEl = $('profileName');
        var profilePill = $('profilePill');
        var loginPoll = null;
        var loginChannel = null;
        var accountAuthAvailable = false;
        var lastMe = null;

        // 5a. Mobile portrait hamburger toggle + slide-down drawer (<= 768px & >= 501px height)
        var mobileNav = ensureMobileNavScaffold(doc, topnav);
        var mobileMenuOpen = false;
        var mobileRestoreStack = [];

        function setMobileMenuOpen(open) {
            var next = !!open;
            if (next === mobileMenuOpen) return;
            mobileMenuOpen = next;
            if (next) {
                mobileRestoreStack.length = 0;
                var profileRow = mobileNav.drawer.querySelector('.mobile-nav-profile-row');
                var authRow = mobileNav.drawer.querySelector('.mobile-nav-auth-row');
                var linksSlot = mobileNav.drawer.querySelector('.mobile-nav-links');
                var footerSlot = mobileNav.drawer.querySelector('.mobile-nav-footer');
                var moveInto = function (el, slot) {
                    if (!el || !slot || el.parentNode === slot) return;
                    mobileRestoreStack.push({ el: el, parent: el.parentNode, next: nextSiblingOf(el) });
                    slot.appendChild(el);
                };
                moveInto($('profilePill'), profileRow);
                moveInto($('btnOpenSettings'), profileRow);
                moveInto($('btnDiscordLogin'), authRow);
                moveInto($('btnDiscordLogout'), authRow);
                moveInto(topnav.querySelector ? topnav.querySelector('.nav-tabs') : null, linksSlot);
                moveInto($('btnAdminPanel'), linksSlot);
                moveInto($('navStatsChip'), footerSlot);
                moveInto($('webDesktopAppCta'), footerSlot);
                moveInto($('devServerBadge'), footerSlot);
                if (footerSlot && !footerSlot.querySelector('.mobile-nav-legal')) {
                    var legalRow = makeEl(doc, 'div', 'mobile-nav-legal');
                    [['Legal', '/legal'], ['Privacy', '/legal#privacy'], ['Terms', '/legal#terms']].forEach(function (pair, idx) {
                        if (idx > 0) legalRow.appendChild(doc.createTextNode('\u00b7'));
                        var a = makeEl(doc, 'a', '', pair[0]);
                        a.setAttribute('href', pair[1]);
                        a.setAttribute('target', '_blank');
                        a.setAttribute('rel', 'noopener noreferrer');
                        legalRow.appendChild(a);
                    });
                    footerSlot.appendChild(legalRow);
                }
                if (topnav.classList) topnav.classList.add('is-mobile-menu-open');
                mobileNav.toggleBtn.setAttribute('aria-expanded', 'true');
                mobileNav.toggleBtn.setAttribute('aria-label', 'Close menu');
            } else {
                if (topnav.classList) topnav.classList.remove('is-mobile-menu-open');
                mobileNav.toggleBtn.setAttribute('aria-expanded', 'false');
                mobileNav.toggleBtn.setAttribute('aria-label', 'Open menu');
                for (var r = mobileRestoreStack.length - 1; r >= 0; r--) {
                    var rec = mobileRestoreStack[r];
                    if (!rec.el || !rec.parent) continue;
                    if (rec.next && rec.next.parentNode === rec.parent) {
                        rec.parent.insertBefore(rec.el, rec.next);
                    } else {
                        rec.parent.appendChild(rec.el);
                    }
                }
                mobileRestoreStack.length = 0;
            }
        }

        mobileNav.toggleBtn.addEventListener('click', function () {
            setMobileMenuOpen(!mobileMenuOpen);
        });
        mobileNav.backdrop.addEventListener('click', function () {
            setMobileMenuOpen(false);
        });
        mobileNav.drawer.addEventListener('click', function (ev) {
            if (!mobileMenuOpen || !ev) return;
            var hit = findInteractiveAncestor(ev.target, mobileNav.drawer);
            if (hit) setMobileMenuOpen(false);
        });
        if (typeof doc.addEventListener === 'function') {
            doc.addEventListener('keydown', function (ev) {
                if (ev && ev.key === 'Escape' && mobileMenuOpen) {
                    setMobileMenuOpen(false);
                    if (typeof mobileNav.toggleBtn.focus === 'function') mobileNav.toggleBtn.focus();
                }
            });
        }
        if (typeof win.addEventListener === 'function') {
            win.addEventListener('resize', function () {
                if (!mobileMenuOpen) return;
                var w = typeof win.innerWidth === 'number' ? win.innerWidth : 0;
                var h = typeof win.innerHeight === 'number' ? win.innerHeight : 999;
                if (w > 768 || h <= 500) setMobileMenuOpen(false);
            });
        }

        function syncAdminButton(isAdmin) {
            var existing = $('btnAdminPanel');
            if (isAdmin) {
                if (!existing && navRight) {
                    var btn = buildAdminLink(doc, isPlayMode, pageKind === 'admin');
                    var anchor = loginBtn && loginBtn.parentNode === navRight ? loginBtn : (profilePill && profilePill.parentNode === navRight ? profilePill : null);
                    var linksSlot = mobileMenuOpen && mobileNav.drawer.querySelector ? mobileNav.drawer.querySelector('.mobile-nav-links') : null;
                    if (linksSlot) {
                        mobileRestoreStack.push({ el: btn, parent: navRight, next: anchor });
                        linksSlot.appendChild(btn);
                    } else if (anchor) {
                        navRight.insertBefore(btn, anchor);
                    } else {
                        navRight.appendChild(btn);
                    }
                } else if (existing && existing.classList) {
                    existing.classList.remove('hidden');
                    if (pageKind === 'admin') {
                        existing.classList.add('active');
                        existing.setAttribute('aria-current', 'page');
                    }
                }
            } else if (existing && existing.parentNode) {
                existing.parentNode.removeChild(existing);
            }
        }

        function setProfileName(display, role) {
            if (!nameEl) return;
            nameEl.textContent = '';
            nameEl.appendChild(makeEl(doc, 'span', 'profile-name-text', display));
            if (isAdminRole(role)) {
                nameEl.appendChild(makeEl(doc, 'span', 'role-badge admin', 'ADMIN'));
            } else if (isModRole(role)) {
                nameEl.appendChild(makeEl(doc, 'span', 'role-badge mod', 'MOD'));
            }
        }

        function renderProfile(me) {
            var you = extractYou(me);
            if (you) {
                var display = you.name.trim();
                var initial = display.charAt(0).toUpperCase();
                var role = typeof you.role === 'string' && you.role ? you.role : (you.mod ? 'mod' : 'none');
                var admin = isAdminRole(role);
                setProfileName(display, role);
                if (avatarEl) {
                    if (avatarEl.classList) avatarEl.classList.remove('is-guest');
                    avatarEl.textContent = '';
                    if (typeof you.pic === 'string' && PIC_HEX_RE.test(you.pic)) {
                        var img = doc.createElement('img');
                        img.src = '/hub/pic/' + you.pic + '.png';
                        img.alt = display;
                        img.onerror = function () {
                            avatarEl.textContent = initial;
                        };
                        avatarEl.appendChild(img);
                    } else {
                        avatarEl.textContent = initial;
                    }
                }
                if (isSiteMode && profileSub) profileSub.textContent = 'Online';
                if (isSiteMode && profilePill) {
                    profilePill.setAttribute('title', 'Edit Name & Clan Tag');
                    profilePill.setAttribute('aria-label', 'Edit Name & Clan Tag');
                }
                syncAdminButton(admin);
                if (loginBtn && loginBtn.classList) loginBtn.classList.add('hidden');
                if (logoutBtn && logoutBtn.classList) logoutBtn.classList.remove('hidden');
            } else {
                var guest = (readClientSettings().playerName || '').trim() || 'Guest';
                setProfileName(guest, 'none');
                if (avatarEl) {
                    if (avatarEl.classList) avatarEl.classList.add('is-guest');
                    avatarEl.textContent = guest.charAt(0).toUpperCase();
                }
                if (isSiteMode && profileSub) profileSub.textContent = 'Guest';
                if (isSiteMode && profilePill) {
                    profilePill.setAttribute('title', 'Edit Your Name');
                    profilePill.setAttribute('aria-label', 'Edit Your Name');
                }
                syncAdminButton(false);
                if (loginBtn && loginBtn.classList) loginBtn.classList.toggle('hidden', !accountAuthAvailable && !!(me && me.login === false));
                if (logoutBtn && logoutBtn.classList) logoutBtn.classList.add('hidden');
            }
        }

        function hasAccountAuth(res) {
            if (!res || typeof res !== 'object' || Array.isArray(res)) return false;
            if (res.mail === true || res.discord === true) return true;
            if (typeof res.mail === 'boolean' || typeof res.discord === 'boolean') return false;
            return Object.prototype.hasOwnProperty.call(res, 'methods');
        }

        function refreshAuthMethods() {
            return fetchJson('/hub/auth/methods', 'same-origin').then(function (res) {
                accountAuthAvailable = hasAccountAuth(res);
                if (lastMe !== null) renderProfile(lastMe);
                return accountAuthAvailable;
            });
        }

        function refreshMe() {
            return fetchJson('/hub/me', 'same-origin').then(function (me) {
                lastMe = me;
                renderProfile(me);
                return me;
            });
        }
        refreshMe();
        refreshAuthMethods();

        function fallbackNext() {
            if (pageKind === 'admin') return 'admin';
            if (pageKind === 'matches') return 'matches';
            return 'home';
        }

        function popupLoginUrl() {
            return accountAuthAvailable ? '/hub/auth/account?next=popup' : '/hub/login?next=home';
        }

        function fallbackLoginUrl() {
            return (accountAuthAvailable ? '/hub/auth/account?next=' : '/hub/login?next=') + fallbackNext();
        }

        function clearLoginWatch() {
            if (loginPoll !== null) {
                win.clearInterval(loginPoll);
                loginPoll = null;
            }
            if (loginChannel) {
                try { loginChannel.close(); } catch (e) {}
                loginChannel = null;
            }
        }

        function checkLoginCompleted(popup) {
            var wasSignedOut = !extractYou(lastMe);
            return refreshMe().then(function (me) {
                if (extractYou(me)) {
                    clearLoginWatch();
                    try { if (popup && !popup.closed) popup.close(); } catch (e) {}
                    if (wasSignedOut && pageKind === 'admin' && win.location && typeof win.location.reload === 'function') {
                        win.location.reload();
                    }
                    return true;
                }
                return false;
            });
        }

        if (typeof win.addEventListener === 'function') {
            win.addEventListener('storage', function (ev) {
                if (ev && ev.key === 'ants_hub_auth_ts') {
                    checkLoginCompleted(null);
                }
            });
        }

        if (loginBtn) {
            loginBtn.addEventListener('click', function () {
                clearLoginWatch();
                var popup = null;
                var features = accountAuthAvailable ? 'width=520,height=740,noopener=no' : 'width=520,height=680,noopener=no';
                try {
                    if (typeof win.open === 'function') {
                        popup = win.open(popupLoginUrl(), 'antsDiscordLogin', features);
                    }
                } catch (e) { popup = null; }
                if (!popup && win.location && typeof win.location.assign === 'function') {
                    win.location.assign(fallbackLoginUrl());
                    return;
                }
                if (typeof win.BroadcastChannel === 'function') {
                    try {
                        loginChannel = new win.BroadcastChannel('ants_hub_auth');
                        loginChannel.onmessage = function () {
                            checkLoginCompleted(popup);
                        };
                    } catch (e) { loginChannel = null; }
                }
                var tries = 0;
                loginPoll = win.setInterval(function () {
                    tries++;
                    if (tries > LOGIN_POLL_MAX) {
                        clearLoginWatch();
                        return;
                    }
                    checkLoginCompleted(popup);
                }, LOGIN_POLL_MS);
            });
        }

        if (logoutBtn) {
            logoutBtn.addEventListener('click', function (e) {
                if (e && typeof e.preventDefault === 'function') e.preventDefault();
                var afterLogout = function () {
                    if (isSiteMode && win.location && typeof win.location.reload === 'function') {
                        win.location.reload();
                    } else if (win.location && typeof win.location.assign === 'function') {
                        win.location.assign('/');
                    }
                };
                var doLogout = function () {
                    if (typeof win.fetch === 'function') {
                        var attempt = function (retry) {
                            return win.fetch('/hub/logout', { method: 'POST', credentials: 'same-origin', cache: 'no-store' })
                                .then(function (r) {
                                    if (r && r.ok) return true;
                                    var status = r && typeof r.status === 'number' ? r.status : 0;
                                    if (retry && (!r || status === 429 || status >= 500)) {
                                        return new Promise(function (resolve) { win.setTimeout(resolve, 350); })
                                            .then(function () { return attempt(false); });
                                    }
                                    return false;
                                })
                                .catch(function () {
                                    if (retry) {
                                        return new Promise(function (resolve) { win.setTimeout(resolve, 350); })
                                            .then(function () { return attempt(false); });
                                    }
                                    return false;
                                });
                        };
                        attempt(true).then(function (ok) {
                            if (ok) afterLogout();
                        });
                    } else {
                        afterLogout();
                    }
                };
                if (win.antsPlayerLeave && typeof win.antsPlayerLeave.requestNavigation === 'function') {
                    win.antsPlayerLeave.requestNavigation({
                        label: 'Sign Out',
                        isAction: true,
                        trigger: logoutBtn,
                        onConfirm: doLogout
                    });
                } else {
                    doLogout();
                }
            });
        }

        return {
            refreshStats: refreshStats,
            refreshMe: refreshMe,
            renderProfile: renderProfile,
            setMobileMenuOpen: setMobileMenuOpen
        };
    }

    return {
        init: init,
        isAdminRole: isAdminRole,
        isModRole: isModRole,
        extractYou: extractYou,
        isEmbeddedAdmin: isEmbeddedAdmin
    };
});
