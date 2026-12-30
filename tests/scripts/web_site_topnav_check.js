// Unit tests for the shared unified topbar engine (web/site/site_topnav.js) run in Node against a lightweight fake DOM.
// Covers:
//   - Site-page render mode (/matches, /match, /admin): full lobby topbar DOM, active tab / active admin state, CSP safety (zero innerHTML, zero inline style / .style.*)
//   - Strict admin-only visibility: #btnAdminPanel and /admin href NEVER present in DOM for signed-out, none, or mod users; present ONLY when /hub/me confirms admin or owner
//   - XSS & avatar safety: malicious display name rendered as plain text, invalid pic rejected, valid 32-hex pic rendered as /hub/pic/<hex>.png
//   - Live server stats hydration (/stats + /live) and offline indicator
//   - /play hydration mode: preserves static shell.html markup, keeps navigation tabs hidden and shows stats/profile, attaches data-nav-href="/admin" for admin/owner, wires antsPlayerLeave on Sign Out, tracks match/replay/spectating status, skips body.embed
//   - DEV pill on localhost and Desktop App CTA hidden on mobile UA
// Usage: node tests/scripts/web_site_topnav_check.js web/site/site_topnav.js
'use strict';
const path = require('path');

const TARGET = path.resolve(process.argv[2] || path.join(__dirname, '..', '..', 'web', 'site', 'site_topnav.js'));
const TOPNAV = require(TARGET);

let checks = 0;
let failures = 0;
function check(label, ok, detail) {
    checks++;
    if (!ok) {
        failures++;
        console.log('FAIL ' + label + (detail === undefined ? '' : ' (' + detail + ')'));
    }
}
const same = (label, got, want) => check(label, JSON.stringify(got) === JSON.stringify(want), JSON.stringify(got) + ' !== ' + JSON.stringify(want));
const flush = async () => { for (let i = 0; i < 6; i++) await new Promise((r) => setImmediate(r)); };

function makeDom() {
    function makeClassList(node) {
        const list = () => (node.attrs['class'] || '').split(/\s+/).filter(Boolean);
        const set = (arr) => { node.attrs['class'] = arr.join(' '); };
        return {
            contains: (c) => list().includes(c),
            add: (...cs) => { const cur = list(); cs.forEach((c) => { if (!cur.includes(c)) cur.push(c); }); set(cur); },
            remove: (...cs) => { set(list().filter((x) => !cs.includes(x))); },
            toggle: (c, force) => {
                const cur = list();
                const has = cur.includes(c);
                const on = force === undefined ? !has : !!force;
                if (on && !has) cur.push(c);
                if (!on && has) cur.splice(cur.indexOf(c), 1);
                set(cur);
            }
        };
    }

    function createNode(tag, ns) {
        const n = {
            tagName: tag.toLowerCase(),
            namespaceURI: ns || null,
            attrs: {},
            children: [],
            parentNode: null,
            listeners: {},
            own: '',
            type: '',
            styleSet: [],
            innerHTMLUsed: false
        };
        Object.defineProperty(n, 'id', {
            get: () => n.attrs.id || '',
            set: (v) => { n.attrs.id = String(v); }
        });
        Object.defineProperty(n, 'className', {
            get: () => n.attrs['class'] || '',
            set: (v) => { n.attrs['class'] = String(v); }
        });
        Object.defineProperty(n, 'src', {
            get: () => n.attrs.src || '',
            set: (v) => { n.attrs.src = String(v); }
        });
        Object.defineProperty(n, 'alt', {
            get: () => n.attrs.alt || '',
            set: (v) => { n.attrs.alt = String(v); }
        });
        Object.defineProperty(n, 'innerHTML', {
            get: () => '',
            set: () => { n.innerHTMLUsed = true; throw new Error('innerHTML is forbidden by strict CSP'); }
        });
        n.style = new Proxy({}, {
            set: (_t, prop, val) => { n.styleSet.push([String(prop), String(val)]); throw new Error('inline style is forbidden by strict CSP: ' + String(prop)); }
        });
        n.classList = makeClassList(n);
        n.setAttribute = (k, v) => {
            if (String(k).toLowerCase() === 'style') throw new Error('style attribute is forbidden by strict CSP');
            n.attrs[k] = String(v);
        };
        n.getAttribute = (k) => (Object.prototype.hasOwnProperty.call(n.attrs, k) ? n.attrs[k] : null);
        n.hasAttribute = (k) => Object.prototype.hasOwnProperty.call(n.attrs, k);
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
        n.focused = false;
        n.focus = () => { n.focused = true; };
        n.click = () => {
            const ev = { target: n, preventDefault() {} };
            let cur = n;
            while (cur) {
                (cur.listeners.click || []).forEach((f) => f(ev));
                cur = cur.parentNode;
            }
        };
        Object.defineProperty(n, 'textContent', {
            get: () => n.own + n.children.map((c) => c.textContent).join(''),
            set: (v) => { n.own = String(v); n.children.forEach((c) => { c.parentNode = null; }); n.children = []; }
        });
        n.all = () => n.children.reduce((acc, c) => acc.concat([c], c.all ? c.all() : []), []);
        n.querySelector = (sel) => {
            if (sel === 'header.topnav') return n.all().find((x) => x.tagName === 'header' && x.classList.contains('topnav')) || null;
            if (sel === '.nav-right') return n.all().find((x) => x.classList.contains('nav-right')) || null;
            if (sel.startsWith('#')) return n.all().find((x) => x.id === sel.slice(1)) || null;
            if (sel.startsWith('.')) return n.all().find((x) => x.classList.contains(sel.slice(1))) || null;
            return n.all().find((x) => x.tagName === sel.toLowerCase()) || null;
        };
        n.querySelectorAll = (sel) => {
            if (sel.startsWith('.')) return n.all().filter((x) => x.classList.contains(sel.slice(1)));
            return n.all().filter((x) => x.tagName === sel.toLowerCase());
        };
        return n;
    }

    const doc = {
        hidden: false,
        listeners: {},
        body: createNode('body'),
        createElement: (tag) => createNode(tag, null),
        createElementNS: (ns, tag) => createNode(tag, ns),
        createTextNode: (text) => { const t = createNode('#text'); t.own = String(text); return t; },
        addEventListener: (t, f) => { (doc.listeners[t] = doc.listeners[t] || []).push(f); },
        dispatchEvent: (t, ev) => { (doc.listeners[t] || []).forEach((f) => f(ev || {})); }
    };
    doc.querySelector = (sel) => doc.body.querySelector(sel);
    doc.querySelectorAll = (sel) => doc.body.querySelectorAll(sel);
    doc.getElementById = (id) => doc.body.all().find((x) => x.id === id) || null;
    return doc;
}

function makeEnv(opts) {
    opts = Object.assign({
        pageKind: 'matches',
        embed: false,
        hostname: 'beta.playants.org',
        host: 'beta.playants.org',
        search: '',
        ua: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/130.0',
        me: { login: true, you: null },
        stats: { now: { matches: 2, players: 14 } },
        live: { live: [{ id: 'a' }, { id: 'b' }] },
        localStorageData: {},
        sessionStorageData: {}
    }, opts);

    const doc = makeDom();
    if (opts.embed) doc.body.classList.add('embed');

    let header;
    if (opts.pageKind === 'play') {
        header = doc.createElement('header');
        header.className = 'topnav';
        const left = doc.createElement('div'); left.className = 'nav-left';
        const brand = doc.createElement('a'); brand.id = 'brandHome'; brand.className = 'brand-lockup'; brand.setAttribute('href', '/');
        const img = doc.createElement('img'); img.id = 'brandEmblemImg'; img.src = 'assets/ui_3d/app_icon_3d.png?v=5';
        brand.appendChild(img);
        left.appendChild(brand);
        const nav = doc.createElement('nav'); nav.className = 'nav-tabs';
        [['tabLobbies', '/?view=lobbies'], ['tabHistory', '/?view=history'], ['tabMapMaker', '/mapmaker']].forEach(([id, href]) => {
            const a = doc.createElement('a'); a.id = id; a.className = 'nav-tab hidden'; a.setAttribute('href', href); a.setAttribute('data-nav-href', href);
            nav.appendChild(a);
        });
        left.appendChild(nav);
        const right = doc.createElement('div'); right.className = 'nav-right';
        const dev = doc.createElement('span'); dev.id = 'devServerBadge'; dev.className = 'dev-pill hidden'; right.appendChild(dev);
        const cta = doc.createElement('div'); cta.id = 'webDesktopAppCta'; cta.className = 'web-app-cta hidden';
        const launch = doc.createElement('button'); launch.id = 'btnLaunchInstalledApp'; cta.appendChild(launch);
        right.appendChild(cta);
        const stats = doc.createElement('div'); stats.id = 'navStatsChip'; stats.className = 'stats-chip hidden';
        const dot = doc.createElement('span'); dot.id = 'navConnDot'; dot.className = 'dot-live'; stats.appendChild(dot);
        const mc = doc.createElement('b'); mc.id = 'navMatchesCount'; mc.textContent = '0'; stats.appendChild(mc);
        const oc = doc.createElement('b'); oc.id = 'navOnlineCount'; oc.textContent = '0'; stats.appendChild(oc);
        right.appendChild(stats);
        const login = doc.createElement('button'); login.id = 'btnDiscordLogin'; login.className = 'btn-sm btn-discord hidden'; right.appendChild(login);
        const pill = doc.createElement('a'); pill.id = 'profilePill'; pill.className = 'profile-pill hidden'; pill.setAttribute('href', '/');
        const av = doc.createElement('div'); av.id = 'profileAvatar'; av.className = 'avatar is-guest'; pill.appendChild(av);
        const nm = doc.createElement('span'); nm.id = 'profileName'; nm.className = 'profile-name'; pill.appendChild(nm);
        const st = doc.createElement('span'); st.id = 'profileStatus'; st.className = 'profile-sub'; pill.appendChild(st);
        right.appendChild(pill);
        const logout = doc.createElement('button'); logout.id = 'btnDiscordLogout'; logout.className = 'btn-sm btn-ghost btn-signout hidden'; right.appendChild(logout);
        header.appendChild(left);
        header.appendChild(right);
    } else {
        header = doc.createElement('header');
        header.className = 'topnav topnav--site';
        header.setAttribute('data-topnav-page', opts.pageKind);
    }
    doc.body.appendChild(header);

    const fetches = [];
    const navLog = [];
    const intervals = [];
    const winListeners = {};
    const win = {
        document: doc,
        innerWidth: 390,
        innerHeight: 844,
        addEventListener: (t, f) => { (winListeners[t] = winListeners[t] || []).push(f); },
        dispatchEvent: (t, ev) => { (winListeners[t] || []).forEach((f) => f(ev || {})); },
        navigator: { userAgent: opts.ua },
        location: {
            hostname: opts.hostname,
            host: opts.host,
            search: opts.search,
            href: '',
            assign: (u) => navLog.push(['assign', u]),
            reload: () => navLog.push(['reload'])
        },
        localStorage: {
            getItem: (k) => (Object.prototype.hasOwnProperty.call(opts.localStorageData, k) ? opts.localStorageData[k] : null)
        },
        sessionStorage: {
            getItem: (k) => (Object.prototype.hasOwnProperty.call(opts.sessionStorageData, k) ? opts.sessionStorageData[k] : null),
            setItem: (k, v) => { opts.sessionStorageData[k] = String(v); }
        },
        setTimeout: (fn) => { fn(); return 1; },
        setInterval: (fn, ms) => { intervals.push({ fn, ms }); return intervals.length; },
        clearInterval: () => {},
        fetch: (url, init) => {
            fetches.push({ url, init });
            if (url === '/hub/me') {
                if (opts.me === 'fail') return Promise.reject(new Error('offline'));
                const mePayload = typeof opts.me === 'function' ? opts.me() : opts.me;
                return Promise.resolve({ ok: true, json: () => Promise.resolve(mePayload) });
            }
            if (url === '/hub/auth/methods') {
                if (opts.authMethods === 'fail') return Promise.reject(new Error('offline'));
                if (opts.authMethods !== undefined && opts.authMethods !== null) {
                    return Promise.resolve({ ok: true, json: () => Promise.resolve(opts.authMethods) });
                }
                return Promise.resolve({ ok: false, json: () => Promise.resolve(null) });
            }
            if (url === '/stats') {
                if (opts.stats === 'fail') return Promise.reject(new Error('offline'));
                return Promise.resolve({ ok: opts.stats !== null, json: () => Promise.resolve(opts.stats) });
            }
            if (url === '/live') {
                if (opts.live === 'fail') return Promise.reject(new Error('offline'));
                return Promise.resolve({ ok: opts.live !== null, json: () => Promise.resolve(opts.live) });
            }
            if (url === '/hub/logout') {
                return Promise.resolve({ ok: true, json: () => Promise.resolve({ ok: true }) });
            }
            return Promise.resolve({ ok: false, json: () => Promise.resolve(null) });
        }
    };
    if (opts.extraWin) Object.assign(win, opts.extraWin);
    const ctrl = TOPNAV.init(win, doc);
    return { doc, win, header, ctrl, fetches, navLog };
}

function allHrefs(root) {
    return root.all().map((n) => n.getAttribute('href')).filter(Boolean);
}

(async () => {
    // 1. /matches signed-out guest: full lobby topbar, active Match History tab, NO /admin link anywhere
    {
        const env = makeEnv({
            pageKind: 'matches',
            localStorageData: { ants_uncles_settings_v2: JSON.stringify({ playerName: 'Wren' }) }
        });
        await flush();
        const h = env.header;
        check('/matches builds brandHome -> /', env.doc.getElementById('brandHome').getAttribute('href') === '/');
        check('/matches uses cache-busted v5 brand icon', env.doc.getElementById('brandEmblemImg').getAttribute('src') === '/assets/ui_3d/app_icon_3d.png?v=5');
        check('/matches builds PLAY CTA -> /?action=play', env.doc.getElementById('btnPlay').getAttribute('href') === '/?action=play');
        check('/matches marks Match History active + aria-current="page"',
            env.doc.getElementById('tabHistory').classList.contains('active') &&
            env.doc.getElementById('tabHistory').getAttribute('aria-current') === 'page' &&
            env.doc.getElementById('tabHistory').getAttribute('href') === '/matches');
        check('/matches links Lobbies -> /?view=lobbies and Map Maker -> /?view=mapmaker',
            env.doc.getElementById('tabLobbies').getAttribute('href') === '/?view=lobbies' &&
            env.doc.getElementById('tabMapMaker').getAttribute('href') === '/?view=mapmaker');
        check('/matches links Profile -> /?action=profile and Settings -> /?action=settings',
            env.doc.getElementById('profilePill').getAttribute('href') === '/?action=profile' &&
            env.doc.getElementById('btnOpenSettings').getAttribute('href') === '/?action=settings');
        check('/matches uses .stats-sep instead of inline style', h.querySelectorAll('.stats-sep').length === 1);
        check('/matches hydrates stats chip (2 live, 14 online)',
            env.doc.getElementById('navMatchesCount').textContent === '2' &&
            env.doc.getElementById('navOnlineCount').textContent === '14' &&
            !env.doc.getElementById('navConnDot').classList.contains('offline'));
        check('/matches guest shows localStorage playerName and unified Sign in button',
            env.doc.getElementById('profileName').textContent === 'Wren' &&
            env.doc.getElementById('profileAvatar').classList.contains('is-guest') &&
            !env.doc.getElementById('btnDiscordLogin').classList.contains('hidden') &&
            env.doc.getElementById('btnDiscordLogin').textContent === 'Sign in' &&
            env.doc.getElementById('btnDiscordLogin').getAttribute('title') === 'Sign in' &&
            env.doc.getElementById('btnDiscordLogout').getAttribute('title') === 'Sign out' &&
            env.doc.getElementById('btnDiscordLogout').classList.contains('hidden'));
        check('/matches signed-out DOM has ZERO /admin links and no #btnAdminPanel',
            env.doc.getElementById('btnAdminPanel') === null &&
            allHrefs(env.doc.body).every((u) => !/\/admin\b/.test(u)));
        check('/matches uses SVG createElementNS for pencil and settings icons (no inline style)',
            h.querySelectorAll('svg').length === 2 &&
            h.querySelectorAll('svg').every((s) => s.namespaceURI === 'http://www.w3.org/2000/svg') &&
            h.all().every((n) => n.styleSet.length === 0 && !n.innerHTMLUsed));
    }

    {
        const env = makeEnv({ pageKind: 'changelog' });
        await flush();
        check('/changelog links to the lobby and history without marking history active',
            env.doc.getElementById('tabLobbies').getAttribute('href') === '/?view=lobbies' &&
            env.doc.getElementById('tabHistory').getAttribute('href') === '/matches' &&
            !env.doc.getElementById('tabHistory').classList.contains('active'));
    }

    // 2. /match marks Match History active too
    {
        const env = makeEnv({ pageKind: 'match' });
        await flush();
        check('/match marks Match History active + aria-current="page"',
            env.doc.getElementById('tabHistory').classList.contains('active') &&
            env.doc.getElementById('tabHistory').getAttribute('aria-current') === 'page');
    }

    // 3. Role-based visibility: none & mod NEVER get /admin; admin & owner DO get /admin
    for (const [label, you, wantAdmin, wantBadge] of [
        ['player role=none', { name: 'pebble', role: 'none', mod: false }, false, null],
        ['moderator role=mod', { name: 'sage', role: 'mod', mod: true }, false, 'MOD'],
        ['admin role=admin', { name: 'basil', role: 'admin', mod: true, pic: 'a'.repeat(32) }, true, 'ADMIN'],
        ['owner role=owner', { name: 'tess', role: 'owner', mod: true, pic: '../evil' }, true, 'ADMIN']
    ]) {
        const env = makeEnv({ pageKind: 'matches', me: { login: true, you } });
        await flush();
        const adminBtn = env.doc.getElementById('btnAdminPanel');
        check(label + ': admin button presence', (adminBtn !== null) === wantAdmin);
        check(label + ': non-admin DOM free of /admin', wantAdmin || allHrefs(env.doc.body).every((u) => !/\/admin\b/.test(u)));
        const badge = env.header.querySelector('.role-badge');
        same(label + ': role badge text', badge ? badge.textContent : null, wantBadge);
        same(label + ': signed-in profileStatus shows Online (not Discord)',
            env.doc.getElementById('profileStatus').textContent, 'Online');
        if (you.pic === 'a'.repeat(32)) {
            const img = env.doc.getElementById('profileAvatar').querySelector('img');
            check('valid 32-hex avatar renders /hub/pic/<hex>.png', !!img && img.src === '/hub/pic/' + 'a'.repeat(32) + '.png');
        }
        if (you.pic === '../evil') {
            check('invalid avatar pic rejected and falls back to initial',
                env.doc.getElementById('profileAvatar').querySelector('img') === null &&
                env.doc.getElementById('profileAvatar').textContent === 'T');
        }
    }

    // 4. /admin page: signed-out has NO Admin button; verified admin gets active Admin button with aria-current="page"
    {
        const outEnv = makeEnv({ pageKind: 'admin', me: { login: true, you: null } });
        await flush();
        check('/admin signed-out has no #btnAdminPanel and no active nav tab',
            outEnv.doc.getElementById('btnAdminPanel') === null &&
            !outEnv.doc.getElementById('tabHistory').classList.contains('active'));

        const admEnv = makeEnv({ pageKind: 'admin', me: { login: true, you: { name: 'basil', role: 'admin', mod: true } } });
        await flush();
        const btn = admEnv.doc.getElementById('btnAdminPanel');
        check('/admin signed-in admin shows active #btnAdminPanel with aria-current="page"',
            !!btn && btn.classList.contains('active') && btn.getAttribute('aria-current') === 'page' && btn.getAttribute('href') === '/admin');
        // Logout on /admin posts /hub/logout with credentials and reloads
        admEnv.doc.getElementById('btnDiscordLogout').click();
        await flush();
        const post = admEnv.fetches.find((f) => f.url === '/hub/logout');
        check('/admin Sign Out POSTs /hub/logout with same-origin credentials and reloads',
            !!post && post.init.method === 'POST' && post.init.credentials === 'same-origin' &&
            JSON.stringify(admEnv.navLog) === JSON.stringify([['reload']]));

        // Transient 429 on /hub/logout retries once and reloads on 200; persistent 500 does not reload
        let retryCount = 0;
        const retryEnv = makeEnv({
            pageKind: 'admin',
            me: { login: true, you: { name: 'basil', role: 'admin', mod: true } },
            extraWin: {
                fetch: (url) => {
                    if (url === '/hub/me') {
                        return Promise.resolve({ ok: true, json: () => Promise.resolve({ login: true, you: { name: 'basil', role: 'admin', mod: true } }) });
                    }
                    if (url === '/hub/logout') {
                        retryCount++;
                        return Promise.resolve(retryCount === 1
                            ? { ok: false, status: 429 }
                            : { ok: true, status: 200 });
                    }
                    return Promise.resolve({ ok: true, json: () => Promise.resolve({}) });
                }
            }
        });
        await flush();
        retryEnv.doc.getElementById('btnDiscordLogout').click();
        await flush();
        check('/admin Sign Out retries once on transient 429 and reloads after 200',
            retryCount === 2 && JSON.stringify(retryEnv.navLog) === JSON.stringify([['reload']]));

        let failCount = 0;
        const failEnv = makeEnv({
            pageKind: 'admin',
            me: { login: true, you: { name: 'basil', role: 'admin', mod: true } },
            extraWin: {
                fetch: (url) => {
                    if (url === '/hub/me') {
                        return Promise.resolve({ ok: true, json: () => Promise.resolve({ login: true, you: { name: 'basil', role: 'admin', mod: true } }) });
                    }
                    if (url === '/hub/logout') {
                        failCount++;
                        return Promise.resolve({ ok: false, status: 503 });
                    }
                    return Promise.resolve({ ok: true, json: () => Promise.resolve({}) });
                }
            }
        });
        await flush();
        failEnv.doc.getElementById('btnDiscordLogout').click();
        await flush();
        check('/admin Sign Out retries once on 503 and does not pretend logout succeeded',
            failCount === 2 && failEnv.navLog.length === 0);

        // 4b. Electron embedded /admin (?embed=1) hides outer topnav without polling and persists across OAuth redirects
        const sharedSession = {};
        const embAdmin = makeEnv({
            pageKind: 'admin',
            search: '?embed=1',
            sessionStorageData: sharedSession,
            me: { login: true, you: { name: 'basil', role: 'admin', mod: true } }
        });
        await flush();
        check('/admin?embed=1 hides outer topnav, marks body.embed, persists session flag, and skips fetches',
            embAdmin.ctrl === null &&
            embAdmin.doc.body.classList.contains('embed') &&
            embAdmin.header.classList.contains('hidden') &&
            embAdmin.header.children.length === 0 &&
            embAdmin.fetches.length === 0 &&
            sharedSession.ants_admin_embed === '1');

        // Subsequent /admin navigation in the same Electron admin window (e.g. post-Discord OAuth redirect without ?embed=1) stays hidden
        const postOauthAdmin = makeEnv({
            pageKind: 'admin',
            search: '',
            sessionStorageData: sharedSession,
            me: { login: true, you: { name: 'basil', role: 'admin', mod: true } }
        });
        await flush();
        check('/admin in same Electron window session keeps outer topnav hidden after OAuth redirect',
            postOauthAdmin.ctrl === null &&
            postOauthAdmin.doc.body.classList.contains('embed') &&
            postOauthAdmin.header.classList.contains('hidden') &&
            postOauthAdmin.fetches.length === 0);

        // Standard web browser /admin (no ?embed=1, fresh sessionStorage) keeps full outer topnav intact
        const browserAdmin = makeEnv({
            pageKind: 'admin',
            search: '',
            me: { login: true, you: { name: 'basil', role: 'admin', mod: true } }
        });
        await flush();
        check('standard web browser /admin keeps full outer topnav visible',
            browserAdmin.ctrl !== null &&
            !browserAdmin.doc.body.classList.contains('embed') &&
            !browserAdmin.header.classList.contains('hidden') &&
            browserAdmin.doc.getElementById('brandHome') !== null);

        // Non-admin site page with ?embed=1 is NOT affected by isEmbeddedAdmin
        const nonAdminEmbed = makeEnv({ pageKind: 'matches', search: '?embed=1' });
        await flush();
        check('/matches?embed=1 is not suppressed by isEmbeddedAdmin',
            nonAdminEmbed.ctrl !== null && !nonAdminEmbed.header.classList.contains('hidden'));
    }

    // 5. XSS safety: HTML in display name is text-only
    {
        const evil = '<img src=x onerror=alert(1)>';
        const env = makeEnv({ pageKind: 'matches', me: { login: true, you: { name: evil, role: 'none' } } });
        await flush();
        const nameSpan = env.doc.getElementById('profileName');
        check('malicious display name rendered strictly as text with no injected img',
            nameSpan.textContent === evil && nameSpan.querySelectorAll('img').length === 0);
    }

    // 6. Stats offline fallback, DEV badge on localhost, Desktop CTA hidden on mobile
    {
        const env = makeEnv({
            pageKind: 'matches',
            hostname: 'localhost',
            host: 'localhost:8080',
            ua: 'Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) Mobile/15E148',
            stats: 'fail',
            live: 'fail'
        });
        await flush();
        check('offline stats sets dot-live.offline', env.doc.getElementById('navConnDot').classList.contains('offline'));
        check('localhost shows DEV badge', !env.doc.getElementById('devServerBadge').classList.contains('hidden') && env.doc.getElementById('devServerBadge').textContent.includes('localhost:8080'));
        check('mobile UA keeps Desktop App CTA hidden', env.doc.getElementById('webDesktopAppCta').classList.contains('hidden'));
    }

    // 7. /play hydration mode: unhides tabs, keeps leave guard, injects guarded admin link for admins, skips embed
    {
        const leaveCalls = [];
        const env = makeEnv({
            pageKind: 'play',
            me: { login: true, you: { name: 'basil', role: 'admin', mod: true } },
            extraWin: {
                isReadyToPlay: true,
                Module: { _ants_match_running: () => 1 },
                antsPlayerLeave: { requestNavigation: (opts) => { leaveCalls.push(opts); opts.onConfirm(); } }
            }
        });
        await flush();
        check('/play keeps navigation tabs hidden after hydration',
            ['tabLobbies', 'tabHistory', 'tabMapMaker'].every(id => env.doc.getElementById(id).classList.contains('hidden')));
        check('/play hydrates the brand and profile',
            env.doc.getElementById('brandEmblemImg').src === '/assets/ui_3d/app_icon_3d.png?v=5' &&
            env.doc.getElementById('profilePill').getAttribute('href') === '/?action=profile');
        check('/play sets profileStatus to In Match when WASM match is running',
            env.doc.getElementById('profileStatus').textContent === 'In Match');
        const adm = env.doc.getElementById('btnAdminPanel');
        check('/play injects guarded #btnAdminPanel with data-nav-href="/admin" for admin',
            !!adm && adm.getAttribute('href') === '/admin' && adm.getAttribute('data-nav-href') === '/admin');
        env.doc.getElementById('btnDiscordLogout').click();
        await flush();
        check('/play Sign Out routes through antsPlayerLeave and navigates to /',
            leaveCalls.length === 1 && leaveCalls[0].label === 'Sign Out' &&
            JSON.stringify(env.navLog) === JSON.stringify([['assign', '/']]));

        const embedEnv = makeEnv({ pageKind: 'play', embed: true });
        await flush();
        check('/play skips hydration in embed mode', embedEnv.ctrl === null && embedEnv.fetches.length === 0);
    }

    // 8. Mobile portrait hamburger toggle, slide-down drawer, Escape & backdrop close, resize auto-close, strict CSP
    {
        const env = makeEnv({
            pageKind: 'matches',
            me: { login: true, you: { name: 'basil', role: 'admin', mod: true } }
        });
        await flush();
        const toggle = env.doc.getElementById('btnMobileNavToggle');
        const backdrop = env.doc.getElementById('mobileNavBackdrop');
        const drawer = env.doc.getElementById('mobileNavDrawer');
        const navLeft = env.header.querySelector('.nav-left');
        const navRight = env.header.querySelector('.nav-right');

        check('mobile nav scaffold created with aria-expanded="false" and zero inline style/innerHTML',
            !!toggle && !!backdrop && !!drawer &&
            toggle.getAttribute('aria-expanded') === 'false' &&
            toggle.getAttribute('aria-label') === 'Open menu' &&
            toggle.getAttribute('aria-controls') === 'mobileNavDrawer' &&
            !env.header.classList.contains('is-mobile-menu-open') &&
            env.header.all().every((n) => n.styleSet.length === 0 && !n.innerHTMLUsed));

        // Open via hamburger button
        toggle.click();
        check('clicking hamburger opens drawer, sets is-mobile-menu-open + aria-expanded="true", moves sections into drawer',
            env.header.classList.contains('is-mobile-menu-open') &&
            toggle.getAttribute('aria-expanded') === 'true' &&
            toggle.getAttribute('aria-label') === 'Close menu' &&
            drawer.querySelector('#profilePill') !== null &&
            drawer.querySelector('#btnOpenSettings') !== null &&
            drawer.querySelector('#btnDiscordLogout') !== null &&
            drawer.querySelector('.nav-tabs') !== null &&
            drawer.querySelector('#btnAdminPanel') !== null &&
            drawer.querySelector('#navStatsChip') !== null);

        // Close via backdrop tap restores elements back to .nav-left and .nav-right
        backdrop.click();
        check('clicking backdrop closes drawer and restores nav items to original parents',
            !env.header.classList.contains('is-mobile-menu-open') &&
            toggle.getAttribute('aria-expanded') === 'false' &&
            toggle.getAttribute('aria-label') === 'Open menu' &&
            navLeft.querySelector('.nav-tabs') !== null &&
            navRight.querySelector('#profilePill') !== null &&
            navRight.querySelector('#btnAdminPanel') !== null &&
            navRight.querySelector('#navStatsChip') !== null);

        // Open again and close via Escape key (returns focus to toggle)
        toggle.click();
        env.doc.dispatchEvent('keydown', { key: 'Escape' });
        check('Escape key closes mobile drawer and returns focus to hamburger button',
            !env.header.classList.contains('is-mobile-menu-open') &&
            toggle.getAttribute('aria-expanded') === 'false' &&
            toggle.focused === true);

        // Open again and close via clicking a nav link inside drawer
        toggle.click();
        env.doc.getElementById('tabLobbies').click();
        check('clicking a nav link inside mobile drawer closes drawer cleanly',
            !env.header.classList.contains('is-mobile-menu-open') &&
            toggle.getAttribute('aria-expanded') === 'false');

        // Open again and auto-close on resize to desktop (> 768px) or landscape (<= 500px height)
        toggle.click();
        env.win.innerWidth = 1024;
        env.win.innerHeight = 800;
        env.win.dispatchEvent('resize');
        check('resizing to desktop auto-closes mobile drawer',
            !env.header.classList.contains('is-mobile-menu-open') &&
            toggle.getAttribute('aria-expanded') === 'false');

        env.win.innerWidth = 667;
        env.win.innerHeight = 375;
        toggle.click();
        env.win.dispatchEvent('resize');
        check('resizing to landscape (height <= 500) auto-closes mobile drawer',
            !env.header.classList.contains('is-mobile-menu-open'));

        // /play mode also gets hamburger toggle + drawer without breaking data-nav-href or CSP
        const playEnv = makeEnv({ pageKind: 'play', me: { login: true, you: { name: 'basil', role: 'admin' } } });
        await flush();
        const playToggle = playEnv.doc.getElementById('btnMobileNavToggle');
        check('/play injects hamburger toggle and toggles drawer with zero inline style',
            !!playToggle && playToggle.getAttribute('aria-expanded') === 'false');
        playToggle.click();
        check('/play drawer contains nav-tabs and guarded admin link when open',
            playEnv.header.classList.contains('is-mobile-menu-open') &&
            playEnv.doc.getElementById('mobileNavDrawer').querySelector('#btnAdminPanel') !== null &&
            playEnv.doc.getElementById('btnAdminPanel').getAttribute('data-nav-href') === '/admin' &&
            playEnv.header.all().every((n) => n.styleSet.length === 0 && !n.innerHTMLUsed));
        playToggle.click();
        check('/play second hamburger click closes drawer cleanly',
            !playEnv.header.classList.contains('is-mobile-menu-open') &&
            playToggle.getAttribute('aria-expanded') === 'false');
    }

    // 10. Unified /hub/auth/account routing & fallback when /hub/auth/methods is available vs absent
    {
        const opened = [];
        const popupStub = { closed: false, close() { this.closed = true; } };
        let signedInUser = null;
        const acctEnv = makeEnv({
            pageKind: 'matches',
            me: () => ({ login: true, you: signedInUser }),
            authMethods: { methods: null, discord: true, mail: true },
            extraWin: {
                open: (url, name, features) => {
                    opened.push({ url, name, features });
                    return popupStub;
                }
            }
        });
        await flush();
        acctEnv.doc.getElementById('btnDiscordLogin').click();
        check('/matches with account auth opens unified /hub/auth/account?next=popup',
            opened.length === 1 &&
            opened[0].url === '/hub/auth/account?next=popup' &&
            opened[0].features === 'width=520,height=740,noopener=no');

        // Cross-tab storage notification refreshes profile and shows Online subtitle
        signedInUser = { name: 'clover', role: 'none', mod: false };
        acctEnv.win.dispatchEvent('storage', { key: 'ants_hub_auth_ts' });
        await flush();
        check('cross-tab auth storage signal hydrates signed-in user with Online subtitle',
            acctEnv.doc.getElementById('profileName').textContent === 'clover' &&
            acctEnv.doc.getElementById('profileStatus').textContent === 'Online' &&
            acctEnv.doc.getElementById('btnDiscordLogin').classList.contains('hidden') &&
            !acctEnv.doc.getElementById('btnDiscordLogout').classList.contains('hidden'));

        // Popup blocked fallback uses /hub/auth/account?next=<page>
        const blockedMatches = makeEnv({
            pageKind: 'matches',
            authMethods: { methods: null, discord: true, mail: true },
            extraWin: { open: () => null }
        });
        await flush();
        blockedMatches.doc.getElementById('btnDiscordLogin').click();
        check('/matches blocked popup falls back to /hub/auth/account?next=matches',
            JSON.stringify(blockedMatches.navLog) === JSON.stringify([['assign', '/hub/auth/account?next=matches']]));

        // Email-only hub (Discord login disabled) still reveals Sign in and opens /hub/auth/account?next=popup
        const emailOpened = [];
        const emailOnly = makeEnv({
            pageKind: 'play',
            me: { login: false, you: null },
            authMethods: { methods: null, discord: false, mail: true },
            extraWin: {
                open: (url, name, features) => {
                    emailOpened.push({ url, name, features });
                    return { closed: false, close() {} };
                }
            }
        });
        await flush();
        check('/play email-only hub reveals #btnDiscordLogin even when me.login is false',
            !emailOnly.doc.getElementById('btnDiscordLogin').classList.contains('hidden'));
        emailOnly.doc.getElementById('btnDiscordLogin').click();
        check('/play Sign in opens unified /hub/auth/account?next=popup',
            emailOpened.length === 1 && emailOpened[0].url === '/hub/auth/account?next=popup');

        // Legacy hub (no /hub/auth/methods) preserves /hub/login fallback
        const legacyOpened = [];
        const legacyEnv = makeEnv({
            pageKind: 'matches',
            extraWin: {
                open: (url, name, features) => {
                    legacyOpened.push({ url, name, features });
                    return { closed: false, close() {} };
                }
            }
        });
        await flush();
        legacyEnv.doc.getElementById('btnDiscordLogin').click();
        check('legacy hub without /hub/auth/methods opens /hub/login?next=home',
            legacyOpened.length === 1 && legacyOpened[0].url === '/hub/login?next=home');

        const legacyBlocked = makeEnv({
            pageKind: 'admin',
            extraWin: { open: () => null }
        });
        await flush();
        legacyBlocked.doc.getElementById('btnDiscordLogin').click();
        check('legacy /admin blocked popup falls back to /hub/login?next=admin',
            JSON.stringify(legacyBlocked.navLog) === JSON.stringify([['assign', '/hub/login?next=admin']]));
    }

    console.log(failures ? failures + ' of ' + checks + ' checks FAILED' : 'site topnav: all ' + checks + ' checks passed');
    process.exit(failures ? 1 : 0);
})().catch((err) => { console.log('FAIL: ' + (err && err.stack || err)); process.exit(1); });
