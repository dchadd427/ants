/* ==========================================================================
   Ants & Uncles — Site Top Navigation Hydration for the Web Player Page
   Private script (export/private.txt), injected into /play via
   web/site/site_hooks.js. Hydrates live server stats, Discord auth/profile,
   lobby nav tabs, Tutorial pill, and Desktop App CTA in <header class="topnav">
   without affecting standalone public builds (build_web.sh).
   ========================================================================== */

(function (win, doc) {
    'use strict';
    if (!doc || !doc.body || doc.body.classList.contains('embed')) return;
    var topnav = doc.querySelector('header.topnav');
    if (!topnav) return;

    function $(id) { return doc.getElementById(id); }

    function readClientSettings() {
        try {
            var raw = win.localStorage.getItem('ants_uncles_settings_v2');
            return raw ? JSON.parse(raw) : {};
        } catch (e) {
            return {};
        }
    }

    function saveClientSettingsPatch(patch) {
        try {
            var cur = readClientSettings();
            Object.keys(patch).forEach(function (k) { cur[k] = patch[k]; });
            win.localStorage.setItem('ants_uncles_settings_v2', JSON.stringify(cur));
        } catch (e) {}
    }

    // 1. Upgrade brand emblem to full 3D lobby icon when served by the site
    var emblem = $('brandEmblemImg');
    if (emblem) {
        emblem.onerror = function () { emblem.onerror = null; emblem.src = 'app/icon-192.png'; };
        emblem.src = '/assets/ui_3d/app_icon_3d.png';
    }

    // 2. Show site navigation tabs and Tutorial pill
    ['tabLobbies', 'tabHistory', 'tabMapMaker', 'navStatsChip', 'profilePill'].forEach(function (id) {
        var el = $(id);
        if (el) el.classList.remove('hidden');
    });
    var tabMapMaker = $('tabMapMaker');
    if (tabMapMaker) {
        tabMapMaker.setAttribute('href', '/?view=mapmaker');
        tabMapMaker.setAttribute('data-nav-href', '/?view=mapmaker');
    }

    var settings = readClientSettings();
    var tutPill = $('tutorialNavPill');
    if (tutPill && !settings.hideNavTutorial) {
        tutPill.classList.remove('hidden');
    }
    var hideTutBtn = $('btnHideNavTutorial');
    if (hideTutBtn && tutPill) {
        hideTutBtn.addEventListener('click', function (e) {
            e.preventDefault();
            e.stopPropagation();
            tutPill.classList.add('hidden');
            saveClientSettingsPatch({ hideNavTutorial: true });
        });
    }

    // Show DEV badge on localhost
    var devBadge = $('devServerBadge');
    if (devBadge && (win.location.hostname === 'localhost' || win.location.hostname === '127.0.0.1')) {
        devBadge.textContent = 'DEV · ' + win.location.host;
        devBadge.classList.remove('hidden');
    }

    // Show Desktop App CTA on desktop browsers
    var desktopCta = $('webDesktopAppCta');
    var isMobile = /android|iphone|ipad|ipod|mobile/i.test(navigator.userAgent || '');
    if (desktopCta && !isMobile) {
        desktopCta.classList.remove('hidden');
    }
    var launchInstalled = $('btnLaunchInstalledApp');
    if (launchInstalled) {
        launchInstalled.addEventListener('click', function () {
            try { win.location.href = 'ants3d://open'; } catch (e) {}
        });
    }

    // 3. Live match indicator on PLAY CTA & profile subtitle
    var playBtn = $('btnPlay');
    var playIcon = $('btnPlayIcon');
    var playDot = $('btnPlayDot');
    var profileSub = $('profileStatus');

    function isReplayMode() {
        if (typeof win.ANTS_REPLAY_MODE === 'boolean') return win.ANTS_REPLAY_MODE;
        return /(^|[?&])(replay|live|local)=/.test((win.location && win.location.search) || '');
    }

    function isLiveMode() {
        if (typeof win.ANTS_LIVE_MODE === 'boolean') return win.ANTS_LIVE_MODE;
        var search = (win.location && win.location.search) || '';
        return /(^|[?&])live=/.test(search) && !/(^|[?&])replay=/.test(search) && !/(^|[?&])local=/.test(search);
    }

    function syncPlayState() {
        var replay = isReplayMode();
        var live = replay && isLiveMode();
        var running = false;
        try {
            running = !!win.isReadyToPlay && typeof win.Module !== 'undefined' && win.Module &&
                typeof win.Module._ants_match_running === 'function' && win.Module._ants_match_running() === 1;
        } catch (e) {}
        var inOnline = Array.isArray(win.ANTS_ARGS) && win.ANTS_ARGS.indexOf('--join-url') !== -1 && !win.__antsMatchOver;
        var active = !replay && (running || inOnline);
        if (playBtn) playBtn.classList.toggle('is-in-match', active);
        if (playDot) playDot.classList.toggle('hidden', !active);
        if (playIcon) playIcon.classList.toggle('hidden', active);
        if (profileSub) {
            profileSub.textContent = replay ? (live ? 'Spectating' : 'Replay') : (active ? 'In Match' : 'Online');
        }
    }
    syncPlayState();
    setTimeout(syncPlayState, 0);
    doc.addEventListener('DOMContentLoaded', syncPlayState);
    setInterval(syncPlayState, 1500);

    // 4. Live server stats chip (/stats + /live)
    function fetchJson(url) {
        if (typeof win.fetch !== 'function') return Promise.resolve(null);
        return win.fetch(url, { cache: 'no-store', credentials: 'same-origin' })
            .then(function (r) { return r.ok ? r.json() : null; })
            .catch(function () { return null; });
    }

    function refreshStats() {
        if (doc.hidden) return;
        Promise.all([fetchJson('/stats'), fetchJson('/live')]).then(function (pair) {
            var stats = pair[0], live = pair[1];
            var dot = $('navConnDot'), mEl = $('navMatchesCount'), oEl = $('navOnlineCount');
            var ok = !!(stats || live);
            if (dot) dot.classList.toggle('offline', !ok);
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
    setInterval(refreshStats, 15000);
    doc.addEventListener('visibilitychange', function () { if (!doc.hidden) refreshStats(); });

    // 5. Discord auth & profile pill (/hub/me, popup /hub/login, /hub/logout)
    var loginBtn = $('btnDiscordLogin');
    var logoutBtn = $('btnDiscordLogout');
    var avatarEl = $('profileAvatar');
    var nameEl = $('profileName');
    var loginPoll = null;
    var LOGIN_POLL_MS = 4000;
    var LOGIN_POLL_MAX = 45;
    var PIC_HEX_RE = /^[0-9a-f]{32}$/;

    function extractYou(me) {
        if (!me || typeof me !== 'object' || Array.isArray(me)) return null;
        var you = me.you && typeof me.you === 'object' && !Array.isArray(me.you) ? me.you : null;
        if (!you || typeof you.name !== 'string' || !you.name.trim()) return null;
        return you;
    }

    function renderProfile(me) {
        var you = extractYou(me);
        if (you) {
            var display = you.name.trim();
            var initial = display.charAt(0).toUpperCase();
            if (nameEl) nameEl.textContent = display;
            if (avatarEl) {
                avatarEl.classList.remove('is-guest');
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
            if (loginBtn) loginBtn.classList.add('hidden');
            if (logoutBtn) logoutBtn.classList.remove('hidden');
        } else {
            var guest = (readClientSettings().playerName || '').trim() || 'Guest';
            if (nameEl) nameEl.textContent = guest;
            if (avatarEl) {
                avatarEl.classList.add('is-guest');
                avatarEl.textContent = guest.charAt(0).toUpperCase();
            }
            if (loginBtn) loginBtn.classList.toggle('hidden', !!(me && me.login === false));
            if (logoutBtn) logoutBtn.classList.add('hidden');
        }
    }

    function refreshMe() {
        return fetchJson('/hub/me').then(function (me) {
            renderProfile(me);
            return me;
        });
    }
    refreshMe();

    if (loginBtn) {
        loginBtn.addEventListener('click', function () {
            if (loginPoll !== null) {
                clearInterval(loginPoll);
                loginPoll = null;
            }
            var popup = win.open('/hub/login?next=home', 'antsDiscordLogin', 'width=520,height=680,noopener=no');
            var tries = 0;
            loginPoll = setInterval(function () {
                tries++;
                if (tries > LOGIN_POLL_MAX) {
                    clearInterval(loginPoll);
                    loginPoll = null;
                    return;
                }
                refreshMe().then(function (me) {
                    if (extractYou(me)) {
                        if (loginPoll !== null) {
                            clearInterval(loginPoll);
                            loginPoll = null;
                        }
                        try { if (popup && !popup.closed) popup.close(); } catch (e) {}
                    }
                });
            }, LOGIN_POLL_MS);
        });
    }

    if (logoutBtn) {
        logoutBtn.addEventListener('click', function (e) {
            e.preventDefault();
            var doLogout = function () {
                if (typeof win.fetch === 'function') {
                    win.fetch('/hub/logout', { method: 'POST', credentials: 'same-origin' })
                        .catch(function () {})
                        .then(function () { win.location.assign('/'); });
                } else {
                    win.location.assign('/');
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
})(window, document);
