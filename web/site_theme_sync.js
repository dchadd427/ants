/* Shared 15-theme synchronous initializer & cross-tab sync for all Ants & Uncles web pages. */
(function () {
    'use strict';

    var STORAGE_KEY = 'ants_uncles_settings_v2';
    var DEFAULT_THEME = 'colony-obsidian';
    var THEMES = {
        'colony-obsidian':  { bg: '#070b10', light: false },
        'amber-anthill':    { bg: '#120b07', light: false },
        'emerald-canopy':   { bg: '#05110c', light: false },
        'crimson-swarm':    { bg: '#110709', light: false },
        'arctic-tundra':    { bg: '#060d17', light: false },
        'neon-cyber':       { bg: '#090714', light: false },
        'royal-sapphire':   { bg: '#060d1c', light: false },
        'volcanic-basalt':  { bg: '#0e0c0c', light: false },
        'mossy-hollow':     { bg: '#0b110a', light: false },
        'sunlit-sandstone': { bg: '#f5efe2', light: true },
        'meadow-morning':   { bg: '#f4f8f1', light: true },
        'picnic-linen':     { bg: '#faf6f0', light: true },
        'glacier-daylight': { bg: '#f0f6fc', light: true },
        'honeycomb-ivory':  { bg: '#fdf8ec', light: true },
        'lavender-mist':    { bg: '#f6f3fb', light: true }
    };

    function isValidTheme(raw) {
        if (typeof raw !== 'string') return false;
        var candidate = raw.trim().toLowerCase();
        return Object.prototype.hasOwnProperty.call(THEMES, candidate);
    }

    function normalizeTheme(raw) {
        if (!isValidTheme(raw)) return DEFAULT_THEME;
        return raw.trim().toLowerCase();
    }

    function readQueryTheme() {
        try {
            if (typeof window === 'undefined' || !window.location || !window.location.search) return '';
            var params = new URLSearchParams(window.location.search);
            var raw = params.get('theme');
            return isValidTheme(raw) ? raw.trim().toLowerCase() : '';
        } catch (e) {
            return '';
        }
    }

    function readQueryEmbed() {
        try {
            if (typeof window === 'undefined' || !window.location || !window.location.search) return false;
            var params = new URLSearchParams(window.location.search);
            return params.get('embed') === '1';
        } catch (e) {
            return false;
        }
    }

    function readThemeFromJson(raw) {
        if (typeof raw !== 'string' || !raw) return DEFAULT_THEME;
        try {
            var parsed = JSON.parse(raw);
            if (parsed && typeof parsed.theme === 'string') return normalizeTheme(parsed.theme);
        } catch (e) { /* malformed settings JSON: fall back to default */ }
        return DEFAULT_THEME;
    }

    function readStoredTheme() {
        try {
            return readThemeFromJson(window.localStorage.getItem(STORAGE_KEY));
        } catch (e) {
            return DEFAULT_THEME;
        }
    }

    function applyTheme(raw) {
        var id = normalizeTheme(raw);
        var meta = THEMES[id];
        var root = document.documentElement;
        if (root) {
            root.dataset.theme = id;
            root.dataset.themeMode = meta.light ? 'light' : 'dark';
        }
        try {
            var tag = document.querySelector('meta[name="theme-color"]');
            if (tag) tag.setAttribute('content', meta.bg);
        } catch (e) { /* document not ready or no meta tag */ }
        return id;
    }

    if (readQueryEmbed() && document.documentElement) {
        document.documentElement.dataset.embed = '1';
    }

    // The desktop hub is a file: parent of an HTTP(S) player. Only a
    // framed replay or spectator with a known skin opts into desktop sync.
    function desktopViewerTheme() {
        if (!readQueryEmbed() || window.parent === window || window.location.pathname !== '/play') return '';
        var query = new URLSearchParams(window.location.search);
        if (!query.get('replay') && !query.get('spectate')) return '';
        var theme = new URLSearchParams((window.location.hash || '').slice(1)).get('theme');
        return isValidTheme(theme) ? normalizeTheme(theme) : '';
    }

    var desktopTheme = desktopViewerTheme();
    applyTheme(desktopTheme || readQueryTheme() || readStoredTheme());

    try {
        window.addEventListener('storage', function (ev) {
            if (desktopTheme || !ev || ev.key !== STORAGE_KEY) return;
            applyTheme(ev.newValue ? readThemeFromJson(ev.newValue) : DEFAULT_THEME);
        });
    } catch (e) { /* storage listener unavailable */ }

    try {
        window.addEventListener('message', function (ev) {
            if (!ev || !ev.data || typeof ev.data !== 'object') return;
            if (!ev.source || (ev.source !== window && ev.source !== window.parent && ev.source !== window.opener)) return;
            var expectedOrigin = window.location && window.location.origin;
            var isFileOrigin = window.location && window.location.protocol === 'file:' && ev.origin === 'null';
            var desktopParent = desktopTheme && ev.source === window.parent &&
                (ev.origin === 'file://' || ev.origin === 'null');
            if (desktopTheme && !desktopParent) return;
            if (!desktopParent && !isFileOrigin && (!expectedOrigin || expectedOrigin === 'null' || ev.origin !== expectedOrigin)) return;
            if (ev.data.type !== 'ants-theme') return;
            if (!isValidTheme(ev.data.theme)) return;
            applyTheme(ev.data.theme);
        });
    } catch (e) { /* message listener unavailable */ }

    try {
        window.AntsSiteTheme = {
            STORAGE_KEY: STORAGE_KEY,
            DEFAULT_THEME: DEFAULT_THEME,
            THEMES: THEMES,
            normalize: normalizeTheme,
            apply: applyTheme,
            current: function () {
                return (document.documentElement && document.documentElement.dataset.theme) || DEFAULT_THEME;
            }
        };
    } catch (e) { /* non-writable window */ }
})();
