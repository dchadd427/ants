// Chat helpers (61-icon Nano Banana Golden-Glass Emoji Picker + browser SpeechRecognition voice-to-text).
// Strict CSP-safe (DOM node APIs only, inline SVG built node-by-node), zero dependencies, UMD (window.AntsChatTalk / module.exports).
(function (root, factory) {
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.AntsChatTalk = api;
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    var ROW = 44;                                              // px: single-line composer height threshold
    var BUBBLE = 6000;                                         // ms status bubble lifetime
    var LIMIT = 1000;                                          // max code points in a chat line
    var COLS = 7;                                              // fallback grid columns when computed layout is unavailable
    var hosts = [];                                            // mounted pickers eligible for reaction mode
    var RECENT = 16, SHOWN = 61, KEY = 'ants.emoji.recent';
    var TEXT = {
        emoji: 'Emoji', emojiList: 'Ants Pack emoji: choose one to add it to your message',
        find: 'Search Ants Pack (:thiefant:, bomb, gg, rofl...)', findLabel: 'Search Ants Pack',
        clear: 'Clear search', groups: 'Ants Pack categories', recent: 'Recently used',
        all: 'All Ants Pack', pickOne: 'Pick an emoji', react: 'Add reaction',
        noRecent: 'Golden-glass emoji that you pick show up here.', none: 'No emoji found. Try another word.',
        voice: 'Voice to text: your browser\'s speech service hears you',
        voiceWin: 'Voice dictation: click to open Windows Voice Typing (Win + H)',
        voiceMac: 'Voice dictation: click to start macOS Dictation (Fn twice)',
        voiceDesktop: 'Voice dictation: click to focus chat (Windows: Win + H \u00b7 macOS: press Fn twice)',
        openingWin: 'Opening Windows Voice Typing\u2026',
        openingMac: 'Opening macOS Dictation\u2026',
        openedWin: 'Windows Voice Typing opened \u2014 speak now.',
        openedMac: 'macOS Dictation opened \u2014 speak now.',
        openedDesktop: 'Voice dictation opened \u2014 speak now.',
        nativeWin: 'Chat input focused \u2014 press Win + H to dictate with Windows Voice Typing.',
        nativeMac: 'Chat input focused \u2014 press Fn twice to dictate with macOS Dictation.',
        nativeDesktop: 'Chat input focused \u2014 use your OS voice typing shortcut (Windows: Win + H \u00b7 macOS: press Fn twice).',
        tipWin: ' Press Win + H to dictate with Windows Voice Typing.',
        tipMac: ' Press Fn twice to dictate with macOS Dictation.',
        asking: 'Your browser\'s speech service hears you. Allow the microphone if it asks.', listening: 'Listening. Press the microphone again to stop. Then press Send.',
        full: 'The message is full.', nothing: 'No speech was heard. Press the microphone and speak.', blocked: 'The microphone is blocked for this site. Allow it in your browser\'s site settings, then try again.', service: 'The browser\'s speech service is not available.', policy: 'This page does not allow the microphone.', mic: 'No microphone was found.',
        network: 'The speech service could not be reached. Check your connection and try again.', failed: 'Voice to text did not work.'
    };
    var ERR = { 'not-allowed': 'blocked', 'service-not-allowed': 'service', 'no-speech': 'nothing', 'audio-capture': 'mic', 'network': 'network' };

    // Complete 61-icon Nano Banana Golden-Glass Pack: [groupId, groupTitle, [[id, label, unicode, commaKeywords], ...]].
    // Zero flat OS system emoji rows: every picker button renders its 128x128 golden-glass PNG.
    var GROUPS = [
        ['ants', 'Ants & Game', [
            ['ant', 'Worker Ant', '🐜', 'ants,worker,workerant,colony,bug,class'],
            ['soldierant', 'Soldier Ant', '', 'ant,ants,soldier,combat,combatant,helmet,army,class'],
            ['bomberant', 'Bomber Ant', '', 'ant,ants,bomber,bomb,goggles,pilot,class'],
            ['fireant', 'Fire Ant', '', 'ant,ants,fire,firefighter,helmet,hat,class'],
            ['swimmerant', 'Swimmer Ant', '', 'ant,ants,swimmer,swim,snorkel,mask,goggles,class'],
            ['thiefant', 'Thief Ant', '', 'ant,ants,thief,bandit,steal,robber,bandana,class'],
            ['bomb', 'Ants Bomb', '💣', 'boom,explode,fuse,cylindrical,dynamite'],
            ['anthill', 'Anthill', '', 'ant,ants,hill,colony,mound,base,home,bottlecap'],
            ['pretzel', 'Pretzel', '🥨', 'food,snack,twist,bread'],
            ['lunchbox', 'Lunchbox', '', 'food,lunch,box,picnic,treasure,case'],
            ['pizza', 'Pizza', '🍕', 'food,slice,cheese'],
            ['explosion', 'Explosion', '💥', 'boom,blast,kaboom,detonate,bang'],
            ['fight', 'Fight', '⚔️', 'battle,swords,attack,duel,combat'],
            ['shield', 'Shield', '🛡️', 'defend,guard,armor,block'],
            ['splash', 'Splash', '💧', 'water,drop,droplet,pond,wet'],
            ['hourglass', 'Hourglass', '⏳', 'time,timer,wait,clock,sand'],
            ['players', 'Players', '👥', 'people,squad,team,lobby,group'],
            ['unlocked', 'Unlocked', '🔓', 'open,lock,padlock,public,room']
        ]],
        ['reactions', 'Reactions', [
            ['thumbsup', 'Thumbs Up', '👍', '+1,thumbs,like,yes,good,ok,approve'],
            ['thumbsdown', 'Thumbs Down', '👎', '-1,thumbs,dislike,no,bad,boo'],
            ['lol', 'LOL', '😂', 'joy,laugh,funny,tears,haha'],
            ['rofl', 'ROFL', '🤣', 'lmao,laugh,rolling,hilarious,haha'],
            ['wink', 'Wink', '😉', 'flirt,blink,playful'],
            ['hearteyes', 'Heart Eyes', '😍', 'love,adore,crush,amazing'],
            ['cool', 'Cool', '😎', 'sunglasses,shades,chill,swag'],
            ['smirk', 'Smirk', '😏', 'smug,sly,grin,clever'],
            ['sweat', 'Sweat Smile', '😅', 'phew,nervous,relief,close'],
            ['think', 'Thinking', '🤔', 'hmm,wonder,ponder'],
            ['eyes', 'Eyes', '👀', 'look,watch,see,peeking,stare'],
            ['shush', 'Shush', '🤫', 'shh,quiet,secret,silence'],
            ['salute', 'Salute', '🫡', 'o7,respect,honor,yes,sir'],
            ['plead', 'Pleading', '🥺', 'pls,please,beg,puppy,cute,mercy'],
            ['cry', 'Crying', '😢', 'sad,tear,unhappy,sob'],
            ['angry', 'Angry', '😡', 'rage,mad,furious,upset'],
            ['devil', 'Devil', '😈', 'evil,horns,demon,mischief'],
            ['wow', 'Mind Blown', '🤯', 'mindblown,shock,amazed,whoa'],
            ['dizzy', 'Dizzy', '😵', 'ko,knocked,dazed,stunned,spiral'],
            ['sleep', 'Sleeping', '😴', 'zzz,tired,snooze,afk,nap'],
            ['clap', 'Clap', '👏', 'applause,bravo,praise'],
            ['wave', 'Wave', '👋', 'hi,bye,hello,welcome'],
            ['flex', 'Flex', '💪', 'strong,muscle,biceps,power,carry'],
            ['heart', 'Heart', '❤️', 'love,like,red'],
            ['brokenheart', 'Broken Heart', '💔', 'heartbreak,sad,ouch,betrayal'],
            ['popcorn', 'Popcorn', '🍿', 'watch,spectate,drama,snack,movie']
        ]],
        ['hype', 'Hype & Callouts', [
            ['gg', 'GG', '', 'good,game,match'],
            ['gl', 'GL', '', 'glhf,good,luck,have,fun'],
            ['wp', 'WP', '', 'well,played,nice'],
            ['ez', 'EZ', '', 'easy,win,sweep'],
            ['rip', 'RIP', '🪦', 'tombstone,grave,rest,peace,dead,rekt'],
            ['fire', 'Fire', '🔥', 'lit,flame,hot,streak'],
            ['hundred', '100', '💯', '100,perfect,score,max,facts'],
            ['trophy', 'Trophy', '🏆', 'win,winner,champion,cup,first'],
            ['crown', 'Crown', '👑', 'king,queen,royal,leader,mvp'],
            ['star', 'Star', '⭐', 'gold,favorite,mvp,shine'],
            ['rocket', 'Rocket', '🚀', 'launch,fast,space,moon,boost'],
            ['bolt', 'Bolt', '⚡', 'zap,lightning,fast,speed,shock,electric'],
            ['target', 'Target', '🎯', 'bullseye,aim,snipe,direct,hit'],
            ['party', 'Party', '🎉', 'tada,celebrate,confetti,congrats,hooray'],
            ['salt', 'Salt', '🧂', 'salty,mad,tilt,shaker'],
            ['skull', 'Skull', '💀', 'dead,death,bones,rekt'],
            ['ghost', 'Ghost', '👻', 'boo,spooky,phantom,vanish']
        ]]
    ];

    var ICONS = {
        face: [['circle', 'cx:12;cy:12;r:9'], ['circle', 'cx:9;cy:10;r:1;class:gt-eye'], ['circle', 'cx:15;cy:10;r:1;class:gt-eye'], ['path', 'd:M8 14.5c1 1.6 2.4 2.5 4 2.5s3-.9 4-2.5']],
        mic: [['rect', 'x:9;y:3;width:6;height:11;rx:3;class:gt-cap'], ['path', 'd:M5 11a7 7 0 0 0 14 0M12 18v3M9 21h6']],
        recent: [['circle', 'cx:12;cy:12;r:9'], ['path', 'd:M12 7v5l3 2']],
        spark: [['path', 'd:M12 3l2.2 5.8L20 11l-5.8 2.2L12 19l-2.2-5.8L4 11l5.8-2.2L12 3z']],
        shield: [['path', 'd:M12 3l7 3v5c0 4.8-3 8.8-7 10-4-1.2-7-5.2-7-10V6l7-3z']],
        flame: [['path', 'd:M12 3c2.5 3.2 5 5.7 5 9.5A5 5 0 0 1 7 12.5c0-2.1 1-3.9 2.3-5.3.3 1.5 1.1 2.3 2 2.3.5-2.3.3-4.3.7-6.5z']],
        lens: [['circle', 'cx:11;cy:11;r:6'], ['path', 'd:M16 16l4.5 4.5']],
        cross: [['path', 'd:M7 7l10 10M17 7L7 17']]
    };
    var TABS = [
        { id: 'recent', label: 'Recent', title: TEXT.recent, icon: 'recent' },
        { id: 'all', label: 'All', title: TEXT.all, icon: 'spark' },
        { id: 'ants', label: 'Ants', title: 'Ants & Game', icon: 'shield' },
        { id: 'reactions', label: 'Reactions', title: 'Reactions', icon: 'face' },
        { id: 'hype', label: 'Hype', title: 'Hype & Callouts', icon: 'flame' }
    ];

    function chr(cp) { return cp < 0x10000 ? String.fromCharCode(cp) : String.fromCharCode(0xd800 + ((cp - 0x10000) >> 10), 0xdc00 + ((cp - 0x10000) & 0x3ff)); }
    function words(s) { return String(s).toLowerCase().match(/[+-]?[a-z0-9]+/g) || []; }

    function table() {
        var all = [], by = {}, byId = {}, byUnicode = {};
        var groups = GROUPS.map(function (g) {
            var out = { id: g[0], name: g[1], list: [], names: [], keys: [], items: [] };
            g[2].forEach(function (row) {
                var id = row[0], name = row[1], uni = row[2] || '', keys = row[3] ? row[3].split(',') : [];
                var code = ':' + id + ':';
                var it = {
                    id: id,
                    code: code,
                    ch: code,
                    unicode: uni,
                    name: name,
                    group: g[0],
                    keys: keys,
                    nw: [id].concat(words(name)),
                    kw: words(keys.join(' '))
                };
                out.list.push(code);
                out.names.push(name);
                out.keys.push(keys);
                out.items.push(it);
                all.push(it);
                byId[id] = it;
                by[code] = it;
                by[id] = it;
                if (uni) {
                    byUnicode[uni] = it;
                    byUnicode[uni.replace('\ufe0f', '')] = it;
                    by[uni] = it;
                    by[uni.replace('\ufe0f', '')] = it;
                }
            });
            return out;
        });
        if (byId.hourglass) {
            byUnicode['\u231b'] = byId.hourglass;
            by['\u231b'] = byId.hourglass;
        }
        return { groups: groups, all: all, by: by, byId: byId, byUnicode: byUnicode };
    }

    function emoji() {
        return table().groups.map(function (g) {
            return { id: g.id, name: g.name, list: g.list, names: g.names, keys: g.keys };
        });
    }

    function rank(it, t) {
        var best = -1, i, v;
        for (i = 0; i < it.nw.length; i++) {
            v = it.nw[i] === t ? 0 : it.nw[i].indexOf(t) === 0 ? 2 : -1;
            if (v !== -1 && (best === -1 || v < best)) best = v;
        }
        for (i = 0; i < it.kw.length; i++) {
            v = it.kw[i] === t ? 1 : t.length >= 2 && it.kw[i].indexOf(t) === 0 ? 3 : -1;
            if (v !== -1 && (best === -1 || v < best)) best = v;
        }
        return best;
    }

    function search(tab, query) {
        var raw = String(query || '').trim();
        if (!raw) return [];
        var stripped = raw.replace(/^:+|:+$/g, '').replace('\ufe0f', '');
        if (tab.byUnicode && tab.byUnicode[stripped]) return [tab.byUnicode[stripped]];
        var t = words(stripped), out = [], i, j, s, r;
        if (!t.length) return [];
        for (i = 0; i < tab.all.length; i++) {
            for (s = 0, j = 0; j < t.length && s !== -1; j++) {
                r = rank(tab.all[i], t[j]);
                if (r === -1 && t[j].length > 3 && t[j].charAt(t[j].length - 1) === 's') r = rank(tab.all[i], t[j].slice(0, -1));
                s = r === -1 ? -1 : s + r;
            }
            if (s !== -1) out.push({ s: s, i: i });
        }
        return out
            .sort(function (a, b) { return a.s - b.s || tab.all[a.i].nw.length - tab.all[b.i].nw.length || a.i - b.i; })
            .map(function (x) { return tab.all[x.i]; });
    }

    function points(s) { var n = 0; for (var i = 0; i < s.length; i++) { var c = s.charCodeAt(i); if (!(c >= 0xdc00 && c <= 0xdfff)) n++; } return n; }
    function head(s, n) {
        var i = 0, k = 0;
        while (i < s.length && k < n) { var c = s.charCodeAt(i); i += c >= 0xd800 && c <= 0xdbff && i + 1 < s.length ? 2 : 1; k++; }
        return s.slice(0, i);
    }
    function insert(value, from, to, text, limit) {
        var a = typeof from === 'number' && from >= 0 && from <= value.length ? from : value.length, b = typeof to === 'number' && to >= a && to <= value.length ? to : a;
        var held = a === b;
        if (a > 0 && a < value.length && /[\udc00-\udfff]/.test(value.charAt(a)) && /[\ud800-\udbff]/.test(value.charAt(a - 1))) a--;
        if (held) b = a;
        else if (b < value.length && /[\udc00-\udfff]/.test(value.charAt(b)) && /[\ud800-\udbff]/.test(value.charAt(b - 1))) b++;
        var next = value.slice(0, a) + text + value.slice(b);
        return points(next) > (limit || LIMIT) ? null : { value: next, caret: a + text.length };
    }
    function speak(before, said, after, limit, asciiOnly) {
        var raw = String(said).replace(/[<>]/g, ' ');
        if (asciiOnly) raw = raw.replace(/[^\x20-\x7E]/g, ' ');
        var t = raw.replace(/\s+/g, ' ').trim();
        if (!t) return { value: before + after, caret: before.length };
        t = head(t, Math.max(0, (limit || LIMIT) - points(before + after) - 2)).replace(/\s+$/, '');
        if (!t) return { value: before + after, caret: before.length };
        var lead = before && !/\s$/.test(before) ? ' ' : '', tail = after && !/^\s/.test(after) ? ' ' : '';
        return { value: before + lead + t + tail + after, caret: (before + lead + t).length };
    }
    function isElectron(win) {
        if (!win) return false;
        if (win.antsBridge && typeof win.antsBridge === 'object') return true;
        var ua = win.navigator && typeof win.navigator.userAgent === 'string' ? win.navigator.userAgent : '';
        return /Electron\//i.test(ua);
    }
    function desktopOs(win) {
        var nav = (win && win.navigator) || {};
        var plat = (nav.userAgentData && nav.userAgentData.platform) || nav.platform || '';
        var ua = nav.userAgent || '';
        var probe = String(plat + ' ' + ua);
        if (/Android|iPhone|iPad|iPod/i.test(probe)) return 'mobile';
        if (/Win/i.test(probe)) return 'windows';
        if (/Mac/i.test(probe)) return 'macos';
        return 'other';
    }
    function nativeDictationHint(win) {                        // packaged Electron lacks Google's proprietary Chromium Speech API keys: launch or guide native OS dictation directly inside the focused chat field
        if (!isElectron(win)) return null;
        var os = desktopOs(win);
        if (os === 'windows') return { os: 'windows', label: TEXT.voiceWin, openingMessage: TEXT.openingWin, openedMessage: TEXT.openedWin, message: TEXT.nativeWin };
        if (os === 'macos') return { os: 'macos', label: TEXT.voiceMac, openingMessage: TEXT.openingMac, openedMessage: TEXT.openedMac, message: TEXT.nativeMac };
        return { os: os, label: TEXT.voiceDesktop, openingMessage: '', openedMessage: TEXT.openedDesktop, message: TEXT.nativeDesktop };
    }
    function findVoiceDictationStarter(win, env) {
        var list = [env && env.platform, win && win.AntsPlatform, win && win.antsBridge, win && win.antsDesktop];
        for (var i = 0; i < list.length; i++) {
            var cand = list[i];
            if (cand && typeof cand.startVoiceDictation === 'function') {
                return (function (target) { return function () { return target.startVoiceDictation(); }; })(cand);
            }
        }
        return null;
    }
    function recognition(win) {                                // the browser's constructor, or null: hidden on insecure remote pages, unsupported browsers, or Electron desktop builds without Google Speech API keys
        if (!win || isElectron(win) || win.isSecureContext !== true) return null;
        var C = win.SpeechRecognition || win.webkitSpeechRecognition;
        return typeof C === 'function' ? C : null;
    }

    function policyBlocks(doc) {
        try {
            var p = doc && (doc.permissionsPolicy || doc.featurePolicy);
            return !!(p && typeof p.allowsFeature === 'function' && p.allowsFeature('microphone') === false);
        } catch (e) { return false; }
    }

    function mount(env) {
        var doc = env.doc, win = env.win, dock = env.dock, field = dock.field, form = field.parentNode;
        if (!form) return null;
        var max = env.limit || LIMIT, withEmoji = env.emoji !== false, allowReact = withEmoji && env.reactions !== false, asciiOnly = !!env.asciiOnly;
        var pickId = env.pickId || 'gt-pick';
        function el(tag, cls, text) { var e = doc.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; }
        function button(cls, label, text) { var b = el('button', 'gt-btn ' + cls, text); b.type = 'button'; b.setAttribute('aria-label', label); b.setAttribute('title', label); return b; }
        var NS = ['http' + ':', '', 'www.w3.org', '2000', 'svg'].join('/');
        function part(tag, attrs, into) { var n = doc.createElementNS ? doc.createElementNS(NS, tag) : doc.createElement(tag); attrs.split(';').forEach(function (a) { n.setAttribute(a.split(':')[0], a.split(':')[1]); }); if (into) into.appendChild(n); return n; }
        function icon(kind) {
            var svg = part('svg', 'viewBox:0 0 24 24;class:gt-ico;aria-hidden:true;focusable:false');
            ICONS[kind].forEach(function (p) { part(p[0], p[1], svg); });
            return svg;
        }
        var send = env.send || null, i;
        if (!send) {
            for (i = 0; i < form.children.length; i++) {
                var ch = form.children[i];
                if (String(ch.className).indexOf('gc-send') !== -1 || (ch.tagName && String(ch.tagName).toUpperCase() === 'BUTTON' && ch.type === 'submit')) {
                    send = ch; break;
                }
            }
        }
        var tools = el('span', 'gt-tools'), emojiBtn = button('gt-emoji', TEXT.emoji, ''), micBtn = null;
        emojiBtn.appendChild(icon('face')); emojiBtn.setAttribute('aria-expanded', 'false'); emojiBtn.setAttribute('aria-controls', pickId);
        if (withEmoji) tools.appendChild(emojiBtn);
        var Ctor = recognition(win), nativeHint = Ctor ? null : nativeDictationHint(win);
        if (Ctor || nativeHint) { micBtn = button('gt-mic', nativeHint ? nativeHint.label : TEXT.voice, ''); micBtn.appendChild(icon('mic')); micBtn.setAttribute('aria-pressed', 'false'); tools.appendChild(micBtn); }
        var say = el('p', 'gt-say'); say.setAttribute('role', 'status'); say.setAttribute('aria-live', 'polite'); say.hidden = true;
        var pick = el('div', 'gt-pick'); pick.id = pickId; pick.setAttribute('role', 'group'); pick.setAttribute('aria-label', TEXT.emojiList); pick.hidden = true;
        var T = withEmoji ? table() : null, cells = [], shown = [], tabBtns = [], recent = null, tab = 1, query = '', found = [], at = 0, mode = '';
        var reactCap = null, react = null, plus = win ? win.AntsChatPlus : null, packBadge = null;
        var lastW = 0, held = null, q = null, clear = null, body = null, big = null, nm = null, kw = null;

        if (withEmoji) {
            var header = el('div', 'gt-pack-header'), brand = el('div', 'gt-pack-brand');
            var motion = el('label', 'emoji-setting', 'Animate'), check = el('input');
            check.type = 'checkbox';
            check.className = 'toggle-switch';
            check.setAttribute('role', 'switch');
            check.checked = !(doc.documentElement && doc.documentElement.classList && doc.documentElement.classList.contains('no-emoji-anim'));
            motion.appendChild(check);
            brand.appendChild(el('strong', 'gt-cap', 'Ants Pack'));
            packBadge = el('span', 'gt-pack-badge', T.all.length + ' Golden-Glass');
            brand.appendChild(packBadge);
            header.appendChild(brand);
            header.appendChild(motion);

            var top = el('div', 'gt-top'), tabs = el('div', 'gt-tabs'), find = el('div', 'gt-find'), foot = el('div', 'gt-foot'), grab = el('span', 'gt-grab'), lens = icon('lens');
            grab.setAttribute('aria-hidden', 'true'); foot.setAttribute('aria-hidden', 'true');
            tabs.setAttribute('role', 'tablist'); tabs.setAttribute('aria-label', TEXT.groups);
            TABS.forEach(function (def, k) {
                var b = el('button', 'gt-tab');
                b.type = 'button'; b.setAttribute('role', 'tab'); b.setAttribute('aria-label', def.title); b.setAttribute('title', def.title);
                b.setAttribute('data-tab', def.id);
                b.appendChild(icon(def.icon));
                b.appendChild(el('span', 'gt-tab-lbl', def.label));
                b.addEventListener('pointerdown', stay); b.addEventListener('click', function () { select(k); });
                tabBtns.push(b); tabs.appendChild(b);
            });
            lens.setAttribute('class', 'gt-ico gt-lens');
            q = el('input', 'gt-q'); q.type = 'text'; q.setAttribute('aria-label', TEXT.findLabel); q.setAttribute('placeholder', TEXT.find); q.setAttribute('maxlength', '40');
            q.setAttribute('autocomplete', 'off'); q.setAttribute('autocapitalize', 'none'); q.setAttribute('autocorrect', 'off'); q.setAttribute('spellcheck', 'false'); q.setAttribute('enterkeyhint', 'search');
            clear = el('button', 'gt-x'); clear.type = 'button'; clear.setAttribute('aria-label', TEXT.clear); clear.setAttribute('title', TEXT.clear); clear.hidden = true; clear.appendChild(icon('cross'));
            find.appendChild(lens); find.appendChild(q); find.appendChild(clear);

            pick.appendChild(grab);
            reactCap = el('p', 'gt-react-cap', TEXT.react); reactCap.hidden = true; pick.appendChild(reactCap);
            pick.appendChild(header);
            top.appendChild(tabs); top.appendChild(find);
            body = el('div', 'gt-body'); body.setAttribute('role', 'tabpanel');
            big = el('span', 'gt-big'); nm = el('span', 'gt-nm', TEXT.pickOne); kw = el('span', 'gt-kw');
            foot.appendChild(big); foot.appendChild(nm); foot.appendChild(kw);
            pick.appendChild(top); pick.appendChild(body); pick.appendChild(foot);
        }
        form.insertBefore(say, form.children[0] || null); if (withEmoji) form.insertBefore(pick, say.nextSibling);
        if (send) form.insertBefore(tools, send); else form.appendChild(tools);
        form.className = String(form.className) + ' gt-on';

        var open = false, byPointer = false, run = null, said = '', gone = 0, updatingField = false, nativeTicket = 0, launchingNative = false;
        function notifyFieldChanged() {
            if (typeof env.onChange === 'function') env.onChange(field.value);
            if (win && typeof win.Event === 'function' && typeof field.dispatchEvent === 'function') {
                updatingField = true;
                try { field.dispatchEvent(new win.Event('input', { bubbles: true })); } catch (_e) {}
                updatingField = false;
            }
        }
        function note(text) {
            said = text; say.textContent = text; say.hidden = !text;
            if (gone) { clearTimeout(gone); gone = 0; }
            if (text && text !== TEXT.asking && text !== TEXT.listening) gone = setTimeout(function () { gone = 0; if (said === text) note(''); }, BUBBLE);
        }
        field.gtFit = function () {
            var s = field.style, h;
            form.classList.remove('gt-tall'); s.height = 'auto'; h = field.scrollHeight;
            if (!field.disabled && field.value !== '' && h > ROW) { form.classList.add('gt-tall'); s.height = 'auto'; h = field.scrollHeight; }
            return h;
        };
        function grown() { if (dock.grow) dock.grow(); }
        function sync() {
            var noTools = !withEmoji && !micBtn;
            var off = noTools || !!field.disabled || !!(dock.off && dock.off());
            tools.hidden = off;
            if (off || form.hidden || (form.classList && form.classList.contains('hidden'))) { drop(); if (!react) close(false); }
        }

        // ---- Nano Banana Golden-Glass Picker
        function stay(e) { if (e && e.preventDefault) e.preventDefault(); }
        function store() { try { return win.localStorage || null; } catch (e) { return null; } }
        function loadRecent() {
            var out = [], s = store(), v = '';
            try { v = s ? String(s.getItem(KEY) || '') : ''; } catch (e) { v = ''; }
            v.slice(0, 400).split(/\s+/).forEach(function (tok) {
                if (!tok) return;
                var it = T.byId[tok];
                if (!it && /^[0-9A-F]{4,5}$/i.test(tok)) {
                    var ch = chr(parseInt(tok, 16));
                    it = T.byUnicode[ch] || null;
                }
                if (it && out.indexOf(it.id) === -1 && out.length < RECENT) out.push(it.id);
            });
            return out;
        }
        function remember(id) {
            if (!id || !T.byId[id]) return;
            var s = store();
            if (!recent) recent = loadRecent();
            recent = [id].concat(recent.filter(function (x) { return x !== id; })).slice(0, RECENT);
            if (s) try { s.setItem(KEY, recent.join(' ')); } catch (e) {}
        }
        function drawIcon(node, it) {
            if (!it) return;
            if (plus && typeof plus.appendEmojiText === 'function') {
                plus.appendEmojiText(node, it.code, { omitTitle: true });
                return;
            }
            var img = doc.createElement('img');
            img.className = 'ants-emoji emoji-' + it.id;
            img.src = '../../assets/ui_3d/emojis/' + it.id + '.png';
            img.alt = it.code;
            node.appendChild(img);
        }
        function visible(list) {
            return react ? list.filter(function (it) { return !!it.unicode; }) : list.slice();
        }
        function previewHint(it) {
            if (!it) return '';
            var extra = [];
            for (var k = 0; k < it.keys.length && extra.length < 2; k++) {
                if (it.keys[k] !== it.id) extra.push(it.keys[k]);
            }
            return extra.length ? it.code + ' \u00b7 ' + extra.join(', ') : it.code;
        }
        function show(it) {
            big.textContent = '';
            if (it) drawIcon(big, it);
            nm.textContent = it ? it.name : TEXT.pickOne;
            kw.textContent = previewHint(it);
        }
        function stops() {
            if (at >= cells.length) at = cells.length - 1;
            if (at < 0) at = 0;
            cells.forEach(function (b, k) { b.tabIndex = k === at ? 0 : -1; });
        }
        function fill(grid, list) {
            list.forEach(function (it) {
                var k = cells.length, b = el('button', 'gt-e');
                drawIcon(b, it);
                b.type = 'button'; b.tabIndex = -1;
                b.setAttribute('aria-label', it.code);
                b.setAttribute('title', react ? 'React with ' + it.name : it.name + ' (' + it.code + ')');
                b.setAttribute('data-emoji', it.id);
                b.addEventListener('pointerdown', stay);
                b.addEventListener('click', function () { at = k; choose(it); });
                b.addEventListener('mouseover', function () { show(it); });
                b.addEventListener('focus', function () { at = k; show(it); });
                cells.push(b); shown.push(it); grid.appendChild(b);
            });
        }
        function addSection(title, list, withRoleStatus) {
            var sec = el('section', 'gt-sec'), cap = el('p', 'gt-cap', title), grid = el('div', 'gt-grid');
            if (withRoleStatus) cap.setAttribute('role', 'status');
            sec.appendChild(cap);
            if (list.length) {
                fill(grid, list);
                sec.appendChild(grid);
            }
            body.appendChild(sec);
        }
        function updateBadge() {
            if (!packBadge) return;
            var total = visible(T.all).length;
            packBadge.textContent = react ? total + ' Reactions' : total + ' Golden-Glass';
        }
        function render() {
            var searching = query.trim() !== '';
            var mine = visible((recent || []).map(function (id) { return T.byId[id]; }).filter(Boolean));
            cells = []; shown = [];
            body.textContent = '';
            updateBadge();
            pick.classList[searching ? 'add' : 'remove']('gt-seeking');
            tabBtns.forEach(function (b, k) {
                b.setAttribute('aria-selected', k === tab ? 'true' : 'false');
                b.tabIndex = k === tab ? 0 : -1;
                b.className = 'gt-tab' + (k === tab && !searching ? ' gt-sel' : '');
            });
            clear.hidden = !searching;
            if (searching) {
                found = visible(search(T, query));
                var shownHits = found.slice(0, SHOWN);
                var capText = !found.length ? TEXT.none : found.length + (found.length === 1 ? ' result' : ' results');
                addSection(capText, shownHits, true);
                body.setAttribute('aria-label', TEXT.findLabel);
            } else if (tab === 0) {
                found = [];
                addSection(mine.length ? TEXT.recent : TEXT.noRecent, mine, true);
                body.setAttribute('aria-label', TEXT.recent);
            } else if (tab === 1) {
                found = [];
                T.groups.forEach(function (g) {
                    var items = visible(g.items);
                    if (items.length) addSection(g.name, items, false);
                });
                body.setAttribute('aria-label', TEXT.all);
            } else {
                found = [];
                var g = T.groups[tab - 2];
                addSection(g.name, visible(g.items), true);
                body.setAttribute('aria-label', g.name);
            }
            body.scrollTop = 0; at = 0; stops(); show(null);
        }
        function select(k) { tab = k; query = ''; q.value = ''; render(); }
        function rove(n) { at = n; stops(); if (cells[at] && cells[at].focus) cells[at].focus(); }
        function near(from, dir) {
            var c = cells[from], best = -1, bs = 1e9, k, d, s;
            if (!c || typeof c.offsetTop !== 'number') return -1;
            for (k = 0; k < cells.length; k++) {
                d = (cells[k].offsetTop - c.offsetTop) * dir;
                if (d <= 0) continue;
                s = d * 10000 + Math.abs(cells[k].offsetLeft - c.offsetLeft);
                if (s < bs) { bs = s; best = k; }
            }
            return best;
        }
        function ahead(dir, rows) { var to = at, n; while (rows-- > 0 && (n = near(to, dir)) !== -1) to = n; return to; }
        function modeNow() { var w = win.innerWidth || 1280, h = win.innerHeight || 800; return h <= 500 ? 'low' : w <= 700 ? 'sheet' : 'pop'; }
        function keepEnd(change) {
            var log = env.feed || (dock.root && dock.root.querySelector ? dock.root.querySelector('.chat-feed, .gc-log') : null), end = !!log && log.scrollHeight - log.scrollTop - log.clientHeight < 6;
            change();
            if (end) log.scrollTop = log.scrollHeight;
        }
        function sheetFit() {
            var v = win.visualViewport, ih = win.innerHeight || 800, vh = v && v.height ? v.height : ih, lift = v ? Math.max(0, Math.round(ih - vh - (v.offsetTop || 0))) : 0, h = Math.round(Math.min(0.54 * ih, 0.56 * vh)), s = doc.documentElement && doc.documentElement.style;
            pick.style.height = h + 'px'; pick.style.bottom = lift + 'px';
            if (s && s.setProperty) s.setProperty('--gt-sheet', (h + lift) + 'px');
        }
        function unsheet() { var h = doc.documentElement; if (h && h.classList) h.classList.remove('gt-sheet-open'); if (h && h.style && h.style.removeProperty) h.style.removeProperty('--gt-sheet'); }
        function viewRect() { var iw = win.innerWidth || 1280, ih = win.innerHeight || 800; return { left: 8, top: ih - 6, width: iw - 16 }; }
        function reactBox() {
            var iw = win.innerWidth || 1280, ih = win.innerHeight || 800, s = pick.style, a = react.anchor && react.anchor.getBoundingClientRect ? react.anchor.getBoundingClientRect() : { left: 16, right: 320, top: 320, bottom: 340 };
            var w = Math.min(380, iw - 16), ph = Math.max(120, Math.min(410, ih - 16)), top = a.top - ph - 6;
            if (top < 8) top = Math.min(ih - ph - 8, a.bottom + 6);
            s.width = w + 'px'; s.height = ph + 'px'; s.left = Math.round(Math.max(8, Math.min(iw - w - 8, a.right - w))) + 'px'; s.top = Math.round(Math.max(8, top)) + 'px';
        }
        function place() {
            var m = mode || modeNow(), s = pick.style, r = react ? viewRect() : form.getBoundingClientRect(), h;
            s.left = ''; s.right = ''; s.top = ''; s.bottom = ''; s.width = ''; s.height = '';
            ['pop', 'low', 'sheet'].forEach(function (k) { pick.classList[k === m ? 'add' : 'remove']('gt-' + k); });
            if (m === 'sheet') { if (doc.documentElement && doc.documentElement.classList) doc.documentElement.classList.add('gt-sheet-open'); sheetFit(); }
            else unsheet();
            if (m === 'pop' && react) reactBox();
            else if (m === 'pop') { s.height = Math.max(120, Math.min(410, Math.floor(r.top - 20))) + 'px'; }
            else if (m === 'low') { h = Math.max(96, Math.floor(r.top - 12)); s.left = Math.round(r.left) + 'px'; s.width = Math.round(r.width) + 'px'; s.top = '6px'; s.height = h + 'px'; pick.classList[h < 220 ? 'add' : 'remove']('gt-tight'); }
            pick.classList[parseFloat(s.height) < 300 || win.innerWidth < 360 ? 'add' : 'remove']('gt-scroll');
            mode = m;
        }
        function close(back) {
            if (!open) return;
            open = false; pick.hidden = true; emojiBtn.setAttribute('aria-expanded', 'false');
            if (react) { unreact(); return; }
            if (mode === 'sheet') keepEnd(unsheet);
            mode = ''; held = null;
            if (back && field.focus) field.focus();
        }
        function unreact() {
            var was = react;
            react = null; mode = ''; held = null; unsheet();
            pick.classList.remove('gt-react'); ['pop', 'low', 'sheet'].forEach(function (k) { pick.classList.remove('gt-' + k); });
            pick.style.left = ''; pick.style.right = ''; pick.style.top = ''; pick.style.bottom = ''; pick.style.width = ''; pick.style.height = '';
            if (reactCap) reactCap.hidden = true;
            updateBadge();
            form.insertBefore(pick, say.nextSibling);
            if (was && typeof was.onClose === 'function') was.onClose();
        }
        function openReact(opts) {
            if (!allowReact || !opts || typeof opts.onPick !== 'function') return false;
            if (open) close(false);
            react = opts; (doc.body || form).appendChild(pick); pick.classList.add('gt-react');
            reactCap.textContent = opts.label || TEXT.react; reactCap.hidden = false;
            open = true; pick.hidden = false; pick.scrollTop = 0;
            if (!recent) recent = loadRecent();
            query = ''; q.value = ''; mode = ''; lastW = win.innerWidth; place(); render();
            if (q.focus) q.focus();
            return true;
        }
        function closeReact() { if (react) close(false); }
        function toggle() {
            if (open) { close(true); return; }
            open = true; pick.hidden = false; pick.scrollTop = 0; emojiBtn.setAttribute('aria-expanded', 'true'); if (!run) note('');
            if (!recent) recent = loadRecent();
            query = ''; q.value = '';
            mode = ''; lastW = win.innerWidth; keepEnd(place); render();
            if (byPointer) { if (mode === 'sheet' && (doc.activeElement === field || (field._antsRichInput && doc.activeElement === field._antsRichInput)) && field.blur) field.blur(); }
            else if (q.focus) q.focus();
        }
        function resolveItem(itemOrText) {
            if (!itemOrText) return null;
            if (typeof itemOrText === 'object' && itemOrText.id) return itemOrText;
            var str = String(itemOrText);
            return T.by[str] || T.by[str.replace('\ufe0f', '')] || null;
        }
        function reactPick(itemOrText) {
            var it = resolveItem(itemOrText), cb = react && react.onPick;
            if (!it || !it.unicode || typeof cb !== 'function') return;
            remember(it.id); close(false);
            cb(it.unicode);
        }
        function choose(itemOrText) {
            if (react) { reactPick(itemOrText); return; }
            var it = resolveItem(itemOrText);
            var text = it ? it.code : String(itemOrText || '');
            if (!text) return;
            var r = insert(field.value, held ? held.a : field.selectionStart, held ? held.b : field.selectionEnd, text, max);
            if (!r) { note(TEXT.full); return; }
            note(''); field.value = r.value; grown(); notifyFieldChanged();
            if (field.setSelectionRange) field.setSelectionRange(r.caret, r.caret);
            if (held) held = { a: r.caret, b: r.caret };
            if (it) remember(it.id);
        }

        // ---- voice
        function paint(me, words) { if (micBtn) { micBtn.setAttribute('aria-pressed', run === me && !me.over ? 'true' : 'false'); micBtn.className = 'gt-btn gt-mic' + (run === me && !me.over ? ' gt-hot' : ''); } note(words); }
        function draw(me) { var r = speak(me.before, me.text, me.after, max, asciiOnly); field.value = r.value; grown(); notifyFieldChanged(); if (field.setSelectionRange) field.setSelectionRange(r.caret, r.caret); }
        function drop() {
            var me = run; if (!me) return;
            run = null; me.over = true; paint(me, '');
            try { me.rec.abort(); } catch (e) {}
        }
        function why(code) {                                   // (a refusal by the page's own policy says so; keyless Chromium speech errors on desktop offer OS dictation shortcuts)
            if (policyBlocks(doc) && ERR[code] === 'blocked') return TEXT.policy;
            var key = ERR[code] || 'failed';
            var base = TEXT[key];
            var online = !(win && win.navigator && win.navigator.onLine === false);
            if (key === 'service' || (key === 'network' && online)) {
                var os = desktopOs(win);
                if (os === 'windows') return base + TEXT.tipWin;
                if (os === 'macos') return base + TEXT.tipMac;
            }
            return base;
        }
        function finish(me) {
            if (run !== me) return;
            run = null; me.over = true;
            if ((me.error === 'service-not-allowed' || me.error === 'network') && field.focus) {
                var os = desktopOs(win);
                if (os === 'windows' || os === 'macos') field.focus();
            }
            paint(me, me.error ? why(me.error) : me.full ? TEXT.full : (me.text.trim() ? '' : TEXT.nothing));
        }
        function focusFieldPreservingCaret() {
            if (field.focus) field.focus();
            if (field.setSelectionRange && typeof field.value === 'string') {
                var start = typeof field.selectionStart === 'number' ? field.selectionStart : field.value.length;
                var end = typeof field.selectionEnd === 'number' ? field.selectionEnd : start;
                try { field.setSelectionRange(start, end); } catch (_e) {}
            }
        }
        function guideNativeDictation() {
            if (!nativeHint) return;
            if (policyBlocks(doc)) { note(TEXT.policy); return; }
            focusFieldPreservingCaret();
            var starter = findVoiceDictationStarter(win, env);
            if (!starter) {
                note(nativeHint.message);
                return;
            }
            if (launchingNative) return;
            launchingNative = true;
            var ticket = ++nativeTicket;
            var initialValue = field.value;
            var p;
            try {
                p = starter();
            } catch (_err) {
                launchingNative = false;
                note(nativeHint.message);
                return;
            }
            if (!p || typeof p.then !== 'function') {
                launchingNative = false;
                if (p && p.ok) note(nativeHint.openedMessage || nativeHint.message);
                else note(nativeHint.message);
                return;
            }
            if (nativeHint.openingMessage) note(nativeHint.openingMessage);
            p.then(function (res) {
                if (ticket !== nativeTicket) return;
                launchingNative = false;
                if (!open && doc.activeElement !== field) focusFieldPreservingCaret();
                if (field.value !== initialValue) return;
                if (res && res.ok) note(nativeHint.openedMessage || nativeHint.message);
                else note(nativeHint.message);
            }, function () {
                if (ticket !== nativeTicket) return;
                launchingNative = false;
                if (field.value !== initialValue) return;
                note(nativeHint.message);
            });
        }
        function halted(me) { var held = dock.root && dock.root.closest && dock.root.closest('[inert]'); if (held && run === me) drop(); return !!held; }       // (the page is on its way to the game, or a question stands over it: nothing is written, and nothing listens)
        function listen() {
            if (run) { run.over = true; paint(run, ''); try { run.rec.stop(); } catch (e) { drop(); } return; }
            if (policyBlocks(doc)) { note(TEXT.policy); return; }
            var v = field.value, a = typeof field.selectionStart === 'number' ? field.selectionStart : v.length, b = typeof field.selectionEnd === 'number' ? field.selectionEnd : a;
            var me = { rec: null, before: v.slice(0, a), after: v.slice(b), text: '', error: '', over: false, full: false };
            try {
                var rec = new Ctor();
                rec.lang = (win.navigator && win.navigator.language) || 'en-US'; rec.continuous = true; rec.interimResults = true; rec.maxAlternatives = 1;
                rec.onstart = function () { if (halted(me)) return; if (run === me && !me.over) paint(me, TEXT.listening); };
                rec.onresult = function (e) {
                    if (run !== me || halted(me)) return;
                    var t = '', rs = (e && e.results) || [];
                    for (var k = 0; k < rs.length; k++) if (rs[k] && rs[k][0] && typeof rs[k][0].transcript === 'string') t += rs[k][0].transcript + ' ';
                    me.text = t; draw(me);
                    if (points(field.value) >= max - 2 && !me.over) { me.over = true; me.full = true; try { rec.stop(); } catch (x) {} paint(me, TEXT.full); }
                };
                rec.onerror = function (e) { if (run === me && e && e.error !== 'aborted') { me.error = String(e.error || 'failed'); note(why(me.error)); } };
                rec.onend = function () { finish(me); };
                me.rec = rec; run = me; paint(me, TEXT.asking);
                rec.start();
            } catch (e) { if (run === me) run = null; me.over = true; paint(me, TEXT.failed); }
        }
        function hold(e) { byPointer = true; if (e && e.preventDefault) e.preventDefault(); }
        emojiBtn.addEventListener('pointerdown', hold);
        emojiBtn.addEventListener('click', function () { toggle(); byPointer = false; });
        if (micBtn) {
            micBtn.addEventListener('pointerdown', stay);
            micBtn.addEventListener('click', function () { if (open) close(false); if (nativeHint) guideNativeDictation(); else listen(); });
        }
        if (withEmoji) {
            clear.addEventListener('pointerdown', stay);
            clear.addEventListener('click', function () { q.value = ''; query = ''; render(); if (q.focus) q.focus(); });
            q.addEventListener('input', function () { query = q.value; render(); });
            q.addEventListener('keydown', function (e) {
                var k = e && e.key;
                if (k === 'Enter') { if (e.preventDefault) e.preventDefault(); if (found.length) choose(found[0]); }
                else if (k === 'ArrowDown' && cells.length) { if (e.preventDefault) e.preventDefault(); rove(0); }
            });
            tabs.addEventListener('keydown', function (e) {
                var k = e && e.key, to = k === 'ArrowRight' ? tab + 1 : k === 'ArrowLeft' ? tab - 1 : k === 'Home' ? 0 : k === 'End' ? TABS.length - 1 : -1;
                if (to === -1) return;
                if (e.preventDefault) e.preventDefault();
                select(Math.max(0, Math.min(TABS.length - 1, to)));
                if (tabBtns[tab].focus) tabBtns[tab].focus();
            });
            body.addEventListener('keydown', function (e) {
                var k = e && e.key, to = -1;
                if (k === 'ArrowRight') to = at + 1; else if (k === 'ArrowLeft') to = at - 1; else if (k === 'ArrowDown') to = near(at, 1);
                else if (k === 'ArrowUp') { to = near(at, -1); if (to === -1) { if (e.preventDefault) e.preventDefault(); if (q.focus) q.focus(); return; } }
                else if (k === 'PageDown') to = ahead(1, 3); else if (k === 'PageUp') to = ahead(-1, 3);
                else if (k === 'Home') to = 0; else if (k === 'End') to = cells.length - 1;
                else return;
                if (e.preventDefault) e.preventDefault();
                if (to >= 0 && to < cells.length) rove(to);
            });
            pick.addEventListener('keydown', function (e) { if (react && e && e.key === 'Escape') { if (e.preventDefault) e.preventDefault(); if (e.stopPropagation) e.stopPropagation(); close(false); } });
            pick.addEventListener('mouseleave', function () { show(doc.activeElement === cells[at] ? shown[at] : null); });
            field.addEventListener('blur', function () { if (open) held = { a: field.selectionStart, b: field.selectionEnd }; });
            field.addEventListener('focus', function () { held = null; if (open && mode === 'sheet') close(false); });
            if (win.visualViewport && win.visualViewport.addEventListener) { var follow = function () { if (open && mode === 'sheet') keepEnd(sheetFit); }; win.visualViewport.addEventListener('resize', follow); win.visualViewport.addEventListener('scroll', follow); }
        }
        form.addEventListener('keydown', function (e) {        // (before the dock's own Escape, which folds the panel: the picker, the listening, or the status bubble is closed first)
            if (!e || e.key !== 'Escape' || !(open || run || said || launchingNative)) return;
            if (e.stopPropagation) e.stopPropagation();
            nativeTicket++; launchingNative = false;
            if (open) close(true); else if (run) listen(); else note('');
        });
        form.addEventListener('submit', function () { nativeTicket++; launchingNative = false; drop(); close(false); note(''); });
        field.addEventListener('input', function () { if (updatingField) return; nativeTicket++; launchingNative = false; if (run) drop(); else note(''); });
        doc.addEventListener('visibilitychange', function () { if (doc.hidden) { drop(); close(false); } });
        doc.addEventListener('pointerdown', function (e) { if (open && e && e.target && !form.contains(e.target) && !pick.contains(e.target)) close(false); });
        win.addEventListener('pagehide', function () { drop(); });
        win.addEventListener('resize', function () { if (!open) return; var was = mode; if (win.innerWidth !== lastW) { lastW = win.innerWidth; mode = ''; } keepEnd(place); if (mode !== was) render(); });
        if (dock.tap) dock.tap(function () { sync(); });
        sync();
        var ctrl = { root: tools, pick: pick, say: say, emoji: withEmoji ? emojiBtn : null, mic: micBtn, field: field, drop: drop, close: close, sync: sync, react: openReact, closeReact: closeReact, COLS: COLS };
        if (allowReact) hosts.push(ctrl);
        return ctrl;
    }

    function canReact() { return hosts.length > 0; }
    function openReaction(opts) { for (var i = hosts.length - 1; i >= 0; i--) if (hosts[i].react(opts)) return true; return false; }
    function closeReaction() { hosts.forEach(function (h) { h.closeReact(); }); }

    return { LIMIT: LIMIT, TEXT: TEXT, ERR: ERR, GROUPS: GROUPS, emoji: emoji, table: table, search: search, points: points, head: head, insert: insert, speak: speak, isElectron: isElectron, desktopOs: desktopOs, nativeDictationHint: nativeDictationHint, recognition: recognition, policyBlocks: policyBlocks, mount: mount, canReact: canReact, openReaction: openReaction, closeReaction: closeReaction };
});
