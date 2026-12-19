/* Shared 15-theme synchronous initializer & cross-tab sync for all Ants & Uncles web pages. */
(function () {
    'use strict';

    var STORAGE_KEY = 'ants_uncles_settings_v2';
    var DEFAULT_THEME = 'colony-obsidian';
    var THEMES = {
        'colony-obsidian':  { bg: '#070b10', light: false, label: 'Colony Obsidian' },
        'amber-anthill':    { bg: '#120b07', light: false, label: 'Amber Anthill' },
        'emerald-canopy':   { bg: '#05110c', light: false, label: 'Emerald Canopy' },
        'crimson-swarm':    { bg: '#110709', light: false, label: 'Crimson Swarm' },
        'arctic-tundra':    { bg: '#060d17', light: false, label: 'Arctic Tundra' },
        'neon-cyber':       { bg: '#090714', light: false, label: 'Neon Cyber' },
        'royal-sapphire':   { bg: '#060d1c', light: false, label: 'Royal Sapphire' },
        'volcanic-basalt':  { bg: '#0e0c0c', light: false, label: 'Volcanic Basalt' },
        'mossy-hollow':     { bg: '#0b110a', light: false, label: 'Mossy Hollow' },
        'sunlit-sandstone': { bg: '#f5efe2', light: true,  label: 'Sunlit Sandstone' },
        'meadow-morning':   { bg: '#f4f8f1', light: true,  label: 'Meadow Morning' },
        'picnic-linen':     { bg: '#faf6f0', light: true,  label: 'Picnic Linen' },
        'glacier-daylight': { bg: '#f0f6fc', light: true,  label: 'Glacier Daylight' },
        'honeycomb-ivory':  { bg: '#fdf8ec', light: true,  label: 'Honeycomb Ivory' },
        'lavender-mist':    { bg: '#f6f3fb', light: true,  label: 'Lavender Mist' }
    };
    var THEME_ORDER = [
        'colony-obsidian', 'amber-anthill', 'emerald-canopy', 'crimson-swarm',
        'arctic-tundra', 'neon-cyber', 'royal-sapphire', 'volcanic-basalt', 'mossy-hollow',
        'sunlit-sandstone', 'meadow-morning', 'picnic-linen', 'glacier-daylight',
        'honeycomb-ivory', 'lavender-mist'
    ];
    var changeListeners = [];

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

    function notifyChange(id) {
        for (var i = 0; i < changeListeners.length; i++) {
            try { changeListeners[i](id); } catch (e) { /* listener error isolated */ }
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
        notifyChange(id);
        return id;
    }

    function saveTheme(raw) {
        var id = normalizeTheme(raw);
        try {
            var parsed = {};
            var existing = window.localStorage.getItem(STORAGE_KEY);
            if (existing) {
                var obj = JSON.parse(existing);
                if (obj && typeof obj === 'object' && !Array.isArray(obj)) parsed = obj;
            }
            parsed.theme = id;
            window.localStorage.setItem(STORAGE_KEY, JSON.stringify(parsed));
        } catch (e) { /* storage unavailable */ }
        return applyTheme(id);
    }

    function listThemes() {
        var out = [];
        for (var i = 0; i < THEME_ORDER.length; i++) {
            var id = THEME_ORDER[i];
            var meta = THEMES[id];
            out.push({ id: id, label: meta.label, light: meta.light, bg: meta.bg });
        }
        return out;
    }

    function onChange(fn) {
        if (typeof fn !== 'function') return function () {};
        changeListeners.push(fn);
        return function () {
            var idx = changeListeners.indexOf(fn);
            if (idx !== -1) changeListeners.splice(idx, 1);
        };
    }

    if (readQueryEmbed() && document.documentElement) {
        document.documentElement.dataset.embed = '1';
    }

    applyTheme(readQueryTheme() || readStoredTheme());

    try {
        window.addEventListener('storage', function (ev) {
            if (!ev || ev.key !== STORAGE_KEY) return;
            applyTheme(ev.newValue ? readThemeFromJson(ev.newValue) : DEFAULT_THEME);
        });
    } catch (e) { /* storage listener unavailable */ }

    try {
        window.addEventListener('message', function (ev) {
            if (!ev || !ev.data || typeof ev.data !== 'object') return;
            if (!ev.source || (ev.source !== window && ev.source !== window.parent && ev.source !== window.opener)) return;
            var expectedOrigin = window.location && window.location.origin;
            var isFileOrigin = window.location && window.location.protocol === 'file:' && ev.origin === 'null';
            if (!isFileOrigin && (!expectedOrigin || expectedOrigin === 'null' || ev.origin !== expectedOrigin)) return;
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
            save: saveTheme,
            list: listThemes,
            onChange: onChange,
            current: function () {
                return (document.documentElement && document.documentElement.dataset.theme) || DEFAULT_THEME;
            }
        };
    } catch (e) { /* non-writable window */ }
})();
