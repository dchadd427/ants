/* ==========================================================================
   Ants & Uncles — In-App Match Detail & Full Beta Stats View
   Preserves 100% of beta match stats (highlights, scoreboard + share bar,
   special ants, interactive over-time charts, YouTube-style activity curve,
   spatial "Where ants died" heatmap with map-wide aggregate toggle,
   activity breakdown, and match facts) in a modern 15-theme-aware layout.
   Pure DOM, SVG, and Canvas rendering with strict textContent escaping.
   ========================================================================== */
(function (root, factory) {
  'use strict';
  const api = factory(root);
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else {
    root.AntsMatchDetail = api;
  }
})(typeof self !== 'undefined' ? self : globalThis, function (root) {
  'use strict';

  const SVG_NS = 'http://www.w3.org/2000/svg';
  const ID_RE = /^ants-[A-Za-z0-9_]{1,24}-[0-9]{8}-[0-9]{6}Z(-[0-9]{1,4})?$/;
  const FILE_RE = /^ants-[A-Za-z0-9_]{1,24}-[0-9]{8}-[0-9]{6}Z(-[0-9]{1,4})?\.antsrep$/;
  const COLORS = ['Green', 'Red', 'Blue', 'Black'];
  const SHAPES = ['circle', 'square', 'triangle', 'diamond'];
  const ANT_TYPES = ['Worker', 'Bomber', 'Fire', 'Thief', 'Combat', 'Swimmer'];
  const FORMATS = {
    '1v1': '1 v 1',
    '1v2': '1v2', '2v1': '2 v 1',
    '2v1v1': '2 v 1 v 1',
    '2v2': '2 v 2',
    ffa3: 'Free for all',
    ffa4: 'Free for all',
    solo: 'Alone',
  };
  const MODES = {
    'highest-score': 'Highest Score',
    '187': 'Mode 187',
  };
  const OFFICIAL_MAPS = {
    TINY: 'Tiny',
    SMALL: 'Small',
    MEDIUM: 'Medium',
    GAUNTLET: 'Gauntlet',
    TREASURE: 'Treasure',
    ISLANDS: 'Islands',
  };
  const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
  const LETTERS = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_';

  // Activity curve constants (1:1 parity with web/replay_activity.js)
  const ACT_KINDS = ['death', 'bomb', 'theft', 'fire', 'hit'];
  const ACT_WEIGHTS = { death: 14, bomb: 10, theft: 6, fire: 5, hit: 2 };
  const ACT_NAMES = {
    death: ['death', 'deaths'],
    bomb: ['bomb', 'bombs'],
    theft: ['theft', 'thefts'],
    fire: ['fire', 'fires'],
  };
  const ACT_BASE = 5;
  const ACT_MAX_BUCKETS = 240;
  const ACT_MAX_SECONDS = 5 * 1048576;
  const ACT_MAX_COUNT = 63;
  const ACT_MAX_ANTS = 400;
  const ACT_MAX_TOTAL = 4294967296 / 20;
  const ACT_KERNEL = [3, 2, 1];
  const ACT_POWER = 0.8;
  const ACT_TOP = 12;
  const ACT_FIGHT = 3;
  const ACT_WIDTH = 1000;

  // Over-time & stats limits (1:1 parity with web/match_stats.js)
  const MAX_POINTS = 200;
  const MAX_MINUTES = 120;
  const MAX_TURNS = 2200000;
  const MAX_LEAD = 200;
  const MAX_ROWS = 8;
  const MAX_GRID = 60;
  const MAX_COUNT = 1000000000;

  // Death map limits (1:1 parity with web/death_map.js)
  const DM_MAX_ANTS = 400;
  const DM_MAX_CELLS = 4000;
  const DM_MAX_SIDE = 4096;
  const DM_MAX_TOTAL = 100000000;
  const DM_MAX_MATCHES = 1000000;
  const DM_HUGE = 256;
  const DM_MODE_KEY = 'ants.deathmap.mode';

  const FALLBACK_DARK_RGB = [
    [74, 222, 128],
    [248, 113, 113],
    [96, 165, 250],
    [203, 213, 225],
  ];
  const FALLBACK_LIGHT_RGB = [
    [21, 128, 61],
    [185, 28, 28],
    [29, 78, 216],
    [51, 65, 85],
  ];
  const DEFAULT_DARK_BASE_RGB = [14, 21, 31];
  const DEFAULT_LIGHT_BASE_RGB = [242, 238, 230];

  const LIGHT_THEMES = new Set([
    'sunlit-sandstone',
    'meadow-morning',
    'picnic-linen',
    'glacier-daylight',
    'honeycomb-ivory',
    'lavender-mist',
  ]);

  // =========================================================================
  // 1. Defensive Primitives & Formatting Helpers
  // =========================================================================

  function num(x) {
    return typeof x === 'number' && Number.isFinite(x) ? x : 0;
  }

  function whole(n) {
    return typeof n === 'number' && Number.isFinite(n) && n > 0 ? Math.floor(n) : 0;
  }

  function wholeInRange(x, lo, hi) {
    return typeof x === 'number' && Number.isFinite(x) && Math.floor(x) === x && x >= lo && x <= hi;
  }

  function signedWhole(x, allowNeg) {
    if (typeof x !== 'number' || !Number.isFinite(x)) return null;
    if (!allowNeg && x < 0) return null;
    return Math.max(-MAX_COUNT, Math.min(MAX_COUNT, Math.round(x)));
  }

  function list(x) {
    return Array.isArray(x) ? x : [];
  }

  function obj(x) {
    return x && typeof x === 'object' && !Array.isArray(x) ? x : {};
  }

  function text(s) {
    return typeof s === 'string' ? s : '';
  }

  function cleanText(s, maxLen) {
    if (typeof s !== 'string') return '';
    return s
      .replace(/[\u0000-\u001f\u007f-\u009f\u00ad\u200b-\u200f\u2028-\u202e\u2060-\u206f\ufeff\ufff9-\ufffb]/g, '')
      .slice(0, maxLen || 64);
  }

  function shortBotName(s) {
    return String(s || '').replace(/ \(bot, [A-Za-z]+\)$/, '');
  }

  function numberText(n) {
    const s = String(whole(n));
    let out = '';
    for (let i = s.length; i > 0; i -= 3) {
      out = s.slice(Math.max(0, i - 3), i) + (out ? ',' + out : '');
    }
    return out;
  }

  function signedNumberText(n) {
    const v = typeof n === 'number' && Number.isFinite(n) ? Math.round(n) : 0;
    return v < 0 ? '\u2212' + numberText(-v) : numberText(v);
  }

  function plural(n, one, many) {
    return numberText(n) + ' ' + (n === 1 ? one : many);
  }

  function formatClock(seconds) {
    const s = Math.max(0, Math.floor(typeof seconds === 'number' && Number.isFinite(seconds) ? seconds : 0));
    const m = Math.floor(s / 60);
    const rem = s % 60;
    return m + ':' + (rem < 10 ? '0' : '') + rem;
  }

  function turnsClock(turns) {
    return formatClock(Math.floor(Math.max(0, num(turns)) / 20));
  }

  function turnsSecondsLabel(turns) {
    return Math.round(Math.max(0, num(turns)) / 20) + ' s';
  }

  function formatWhen(endedSec, nowDate) {
    if (typeof endedSec !== 'number' || !Number.isFinite(endedSec) || endedSec <= 0) return '';
    const at = new Date(endedSec * 1000);
    if (!Number.isFinite(at.getTime())) return '';
    const ref = nowDate instanceof Date && Number.isFinite(nowDate.getTime()) ? nowDate : new Date();
    const dayNum = (d) => Math.round(Date.UTC(d.getFullYear(), d.getMonth(), d.getDate()) / 86400000);
    const diffDays = dayNum(at) - dayNum(ref);
    let dayPart;
    if (diffDays === 0) dayPart = 'Today';
    else if (diffDays === -1) dayPart = 'Yesterday';
    else if (diffDays === 1) dayPart = 'Tomorrow';
    else {
      dayPart =
        MONTHS[at.getMonth()] +
        ' ' +
        at.getDate() +
        (at.getFullYear() !== ref.getFullYear() ? ', ' + at.getFullYear() : '');
    }
    const h = at.getHours();
    const min = at.getMinutes();
    const clockStr = (h % 12 === 0 ? 12 : h % 12) + ':' + (min < 10 ? '0' : '') + min + (h < 12 ? ' AM' : ' PM');
    return dayPart + ', ' + clockStr;
  }

  function encodeQueryStrict(s) {
    return encodeURIComponent(String(s || '')).replace(/[!'()*~]/g, function (c) {
      return '%' + c.charCodeAt(0).toString(16).toUpperCase();
    });
  }

  function normalizeBaseUrl(raw) {
    const t = typeof raw === 'string' && raw.trim() ? raw.trim() : '';
    return t.replace(/\/+$/, '');
  }

  function formatText(f) {
    return Object.prototype.hasOwnProperty.call(FORMATS, f) ? FORMATS[f] : text(f);
  }

  function modeText(m) {
    return Object.prototype.hasOwnProperty.call(MODES, m) ? MODES[m] : text(m) || 'Highest Score';
  }

  function mapKey(map) {
    const name = typeof map === 'string' ? map.replace(/^.*[\\/]/, '').replace(/\.lvl$/i, '').toUpperCase() : '';
    return Object.prototype.hasOwnProperty.call(OFFICIAL_MAPS, name) ? name.toLowerCase() : '';
  }

  function mapTitle(map) {
    const name = typeof map === 'string' ? map.replace(/^.*[\\/]/, '').replace(/\.lvl$/i, '') : '';
    const up = name.toUpperCase();
    if (Object.prototype.hasOwnProperty.call(OFFICIAL_MAPS, up)) return OFFICIAL_MAPS[up];
    return cleanText(name, 80) || 'Unknown Map';
  }

  function fileOfId(id) {
    return typeof id === 'string' && ID_RE.test(id) ? id + '.antsrep' : '';
  }

  function idOfFile(file) {
    return typeof file === 'string' && FILE_RE.test(file) ? file.slice(0, -'.antsrep'.length) : '';
  }

  // =========================================================================
  // 2. Scoreboard, Sides, Shares & Record Model (Parity with web/history_page.js)
  // =========================================================================

  function seatIndexOf(x) {
    return typeof x === 'number' && x >= 0 && x <= 3 && x === Math.floor(x) ? x : -1;
  }

  function colorOf(seat) {
    const s = obj(seat);
    if (COLORS.indexOf(s.color) !== -1) return s.color;
    if (s.color === undefined && seatIndexOf(s.seat) >= 0) {
      return COLORS[s.seat];
    }
    return '';
  }

  function seatLabel(seat) {
    const s = obj(seat);
    const name = cleanText(text(s.name), 64);
    const bot = cleanText(text(s.bot), 24);
    if (bot) {
      if (bot === 'Bot') return name ? name + ' (bot)' : 'Bot';
      return name ? name + ' (bot, ' + bot + ')' : 'Bot (' + bot + ')';
    }
    return name || colorOf(s) || 'Player';
  }

  function seatsOf(rec) {
    const out = [];
    const rawSeats = rec && Array.isArray(rec.seats) ? rec.seats : [];
    for (let i = 0; i < rawSeats.length; i++) {
      const s = rawSeats[i];
      if (s && typeof s === 'object' && colorOf(s)) out.push(s);
    }
    return out;
  }

  function sidesOf(rec) {
    const seats = seatsOf(rec);
    const by = {};
    for (let i = 0; i < seats.length; i++) {
      const idx = seatIndexOf(seats[i].seat) >= 0 ? seats[i].seat : i;
      by[idx] = seats[i];
    }
    const rows = rec && Array.isArray(rec.rows) ? rec.rows : [];
    const out = [];
    const covered = {};
    const makeRowNums = (o) => ({
      score: whole(o.score),
      killed: whole(o.killed),
      lost: whole(o.lost),
      hatched: whole(o.hatched),
    });

    for (let i = 0; i < rows.length; i++) {
      const r = rows[i];
      if (!r || typeof r !== 'object' || !Array.isArray(r.seats)) continue;
      const members = [];
      for (let j = 0; j < r.seats.length; j++) {
        const m = by[r.seats[j]];
        if (m) members.push(m);
      }
      if (members.length) {
        out.push({
          seats: members,
          row: makeRowNums(r),
          winner: r.winner === true,
          left: false,
        });
        for (let j = 0; j < members.length; j++) {
          const idx = seatIndexOf(members[j].seat) >= 0 ? members[j].seat : j;
          covered[idx] = true;
        }
      }
    }

    if (!out.length) {
      const is187 = Boolean(rec && rec.mode === '187');
      const sorted = seats.slice().sort(function (a, b) {
        if (is187) return whole(b.killed) - whole(a.killed);
        return whole(b.score) - whole(a.score) || whole(b.killed) - whole(a.killed);
      });
      return sorted.map(function (s) {
        return {
          seats: [s],
          row: makeRowNums(s),
          winner: s.winner === true,
          left: s.left === true,
        };
      });
    }

    for (let i = 0; i < seats.length; i++) {
      const s = seats[i];
      const idx = seatIndexOf(s.seat) >= 0 ? s.seat : i;
      if (!covered[idx]) {
        out.push({
          seats: [s],
          row: makeRowNums(s),
          winner: false,
          left: true,
        });
      }
    }
    return out;
  }

  function rankedOf(sides) {
    return list(sides).filter(function (s) {
      return !s.left;
    });
  }

  function sideName(side) {
    return list(side && side.seats).map(seatLabel).join(' & ');
  }

  function scoreText(rec, side) {
    const r = (side && side.row) || {};
    return rec && rec.mode === '187' ? numberText(r.killed) + ' kills' : numberText(r.score);
  }

  function winnerSide(rec, sides) {
    if (!rec || rec.draw === true) return null;
    const arr = list(sides);
    for (let i = 0; i < arr.length; i++) {
      if (arr[i] && arr[i].winner) return arr[i];
    }
    return null;
  }

  function noWinnerText(rec) {
    if (rec && rec.format === 'solo') return 'Played alone';
    if (rec && rec.draw === true) return 'A draw: nobody won';
    return 'No winner';
  }

  function playersText(rec) {
    const seats = seatsOf(rec);
    if (!seats.length && rec && Array.isArray(rec.players)) {
      return plural(rec.players.length, 'player', 'players');
    }
    const bots = seats.filter((s) => text(s.bot) !== '').length;
    const people = seats.length - bots;
    const parts = [];
    if (people) parts.push(people + (people === 1 ? ' person' : ' people'));
    if (bots) parts.push(bots + (bots === 1 ? ' computer player' : ' computer players'));
    return parts.join(', ');
  }

  function howEnded(rec) {
    if (!rec) return '';
    if (rec.quitter !== null && rec.quitter !== undefined) return 'Ended by a quit';
    if (rec.draw === true) return 'The rules ended it: a draw';
    if (rec.result === 'cut') return 'Cut short: a player left or the clock ran out';
    return 'The rules ended the match';
  }

  function columnsOf(rec) {
    const cols = [];
    if (!rec || rec.mode !== '187') cols.push({ key: 'score', label: 'Score' });
    cols.push(
      { key: 'killed', label: 'Killed' },
      { key: 'lost', label: 'Lost' },
      { key: 'hatched', label: 'Hatched' }
    );
    return cols;
  }

  function sumSeatsKey(seats, key) {
    let total = 0;
    const arr = list(seats);
    for (let i = 0; i < arr.length; i++) {
      const s = arr[i];
      if (s && typeof s[key] === 'number' && Number.isFinite(s[key]) && s[key] > 0) {
        total += Math.floor(s[key]);
      }
    }
    return total;
  }

  function sideTotals(side, cols) {
    const out = {};
    const seats = list(side && side.seats);
    const listCols = list(cols);
    for (let i = 0; i < listCols.length; i++) {
      const k = listCols[i].key;
      const fromSeats = sumSeatsKey(seats, k);
      out[k] = fromSeats > 0 || !side || !side.row ? fromSeats : whole(side.row[k]);
    }
    return out;
  }

  // Largest-remainder whole percentages adding to 100 (1:1 parity with web/history_page.js)
  function shareOf(rec, sides) {
    const arr = list(sides);
    const values = arr.map(function (s) {
      const r = (s && s.row) || {};
      return rec && rec.mode === '187' ? whole(r.killed) : whole(r.score);
    });
    const total = values.reduce((a, b) => a + b, 0);
    if (!total) return [];
    const parts = values.map(function (x) {
      const exact = (x * 100) / total;
      return { pct: Math.floor(exact), rest: exact - Math.floor(exact) };
    });
    const left = 100 - parts.reduce((a, p) => a + p.pct, 0);
    parts
      .map((_, i) => i)
      .sort((a, b) => parts[b].rest - parts[a].rest || a - b)
      .slice(0, left)
      .forEach((i) => {
        parts[i].pct += 1;
      });
    return values.map((x, i) => ({ value: x, percent: parts[i].pct }));
  }

  function recState(rec) {
    let kind = rec && (rec.recording === 'watch' || rec.recording === 'old') ? rec.recording : 'removed';
    let file = rec && typeof rec.file === 'string' && FILE_RE.test(rec.file) ? rec.file : '';
    if (!file && rec && typeof rec.id === 'string' && ID_RE.test(rec.id) && kind !== 'removed') {
      file = rec.id + '.antsrep';
    }
    if (rec && rec.recording === undefined && file) {
      kind = 'watch';
    }
    if (kind !== 'removed' && !file) kind = 'removed';
    const game = rec ? cleanText(text(rec.game), 32) : '';
    if (kind === 'watch') return { kind: 'watch', label: 'Replay', file, note: '' };
    if (kind === 'old') {
      return {
        kind: 'old',
        label: 'Older version',
        file,
        note:
          'Recorded by an older version (' +
          (game || 'unknown') +
          ') and this version cannot play it. The match stats below are complete.',
      };
    }
    return {
      kind: 'removed',
      label: 'Replay removed',
      file: '',
      note: 'Replay removed: recordings expire after retention. The stats below stay.',
    };
  }

  function detailsOf(rec) {
    const d = rec && typeof rec === 'object' ? rec.details : null;
    if (!d || typeof d !== 'object' || Array.isArray(d)) return null;
    return d;
  }

  // =========================================================================
  // 3. Stats, Highlights, Special Ants & Over-Time Models (web/match_stats.js)
  // =========================================================================

  function contextOf(rec) {
    const by = {};
    const played = [];
    seatsOf(rec).forEach(function (s) {
      const idx = seatIndexOf(s.seat);
      if (idx >= 0) {
        by[idx] = s;
        if (played.indexOf(idx) === -1) played.push(idx);
      }
    });
    played.sort((a, b) => a - b);
    return {
      rec,
      by,
      played,
      d: detailsOf(rec),
      mode187: Boolean(rec && rec.mode === '187'),
    };
  }

  function ctxSeatName(ctx, seat) {
    return ctx.by[seat] ? seatLabel(ctx.by[seat]) : COLORS[seat] || '';
  }

  function ctxSideText(ctx, sideRef) {
    return ctxSeatName(ctx, sideRef.seat) + (sideRef.ally >= 0 ? ' & ' + ctxSeatName(ctx, sideRef.ally) : '');
  }

  function sideRef(seat, ally) {
    return { seat: seatIndexOf(seat), ally: seatIndexOf(ally) };
  }

  function sumNums(arr) {
    return list(arr).reduce((acc, v) => acc + num(v), 0);
  }

  function atNum(arr, i) {
    return num(list(arr)[i]);
  }

  function turnsOf(x, fallback) {
    const n = num(x);
    return Math.min(MAX_TURNS, Math.max(1, n > 0 ? n : fallback));
  }

  function leadersOf(d) {
    const out = [];
    list(obj(d && d.highlights).lead)
      .slice(0, MAX_LEAD)
      .forEach(function (e) {
        const row = list(e);
        const s = seatIndexOf(row[1]);
        if (s >= 0) out.push({ t: num(row[0]), seat: s, ally: seatIndexOf(row[2]) });
      });
    return out;
  }

  function leadSentence(lead) {
    if (!lead || !lead.length) return null;
    const parts = [
      lead.length > 1
        ? 'Changed hands ' + plural(lead.length - 1, 'time', 'times') + ': '
        : 'Never changed hands: ',
    ];
    lead.forEach(function (e, i) {
      if (i) parts.push(', then ');
      parts.push(sideRef(e.seat, e.ally));
      parts.push(i + 1 < lead.length ? ' until ' + turnsClock(lead[i + 1].t) : ' to the end');
    });
    parts.push('.');
    return parts;
  }

  function peakOrdersOf(ctx, pm) {
    let busiest = null;
    let peak = null;
    ctx.played.forEach(function (p) {
      const n = sumNums(pm[p]);
      if (!busiest || n > busiest.n) busiest = { seat: p, n };
      list(pm[p]).forEach(function (v, k) {
        if (!peak || num(v) > peak.n) peak = { seat: p, minute: k + 1, n: num(v) };
      });
    });
    return { busiest, peak };
  }

  function noAntLost(ctx, combat) {
    const c = obj(combat);
    if (!combat || sumNums(c.dealt) !== 0 || sumNums(list(c.kills).map(sumNums)) !== 0 || list(c.ev).length > 0) {
      return false;
    }
    return (
      ctx.played.length > 0 &&
      ctx.played.every(function (p) {
        const l = ctx.by[p] && ctx.by[p].lost;
        return typeof l === 'number' && l === 0;
      })
    );
  }

  function chipsOf(ctx) {
    const d = ctx.d;
    const chips = [];
    if (!d) return chips;
    const hl = obj(d.highlights);
    const fb = obj(hl.first_blood);
    const act = obj(d.activity);
    const lead = leadersOf(d);
    const cb = obj(hl.comeback);
    const bu = obj(hl.burst);
    const by = seatIndexOf(fb.by);
    const of = seatIndexOf(fb.of);

    if (fb.t !== undefined && by >= 0 && of >= 0) {
      chips.push({
        target: 'overtime',
        label: 'First blood',
        parts: [sideRef(by, -1), ' on ', sideRef(of, -1), ', ' + turnsClock(fb.t)],
      });
    } else if (noAntLost(ctx, d.combat)) {
      chips.push({
        target: 'overtime',
        label: 'Fights',
        parts: ['No ant was lost in this match'],
      });
    }

    if (lead.length > 1) {
      const lastLead = lead[lead.length - 1];
      chips.push({
        target: 'overtime',
        label: 'Lead',
        parts: [
          'Changed hands ' + plural(lead.length - 1, 'time', 'times') + '; ',
          sideRef(lastLead.seat, lastLead.ally),
          ' took it at ' + turnsClock(lastLead.t),
        ],
      });
    } else if (lead.length === 1) {
      chips.push({
        target: 'overtime',
        label: 'Lead',
        parts: [sideRef(lead[0].seat, lead[0].ally), ' led from ' + turnsClock(lead[0].t) + ' to the end'],
      });
    }

    if (num(cb.behind) >= 100 && seatIndexOf(cb.seat) >= 0) {
      chips.push({
        target: 'overtime',
        label: 'Comeback',
        parts: [
          sideRef(cb.seat, cb.ally),
          ' won from ' + numberText(cb.behind) + ' points behind (at ' + turnsClock(cb.t) + ')',
        ],
      });
    }

    const busiest = peakOrdersOf(ctx, list(act.per_minute)).busiest;
    if (busiest && busiest.n > 0) {
      chips.push({
        target: 'activity',
        label: 'Busiest',
        parts: [sideRef(busiest.seat, -1), ': ' + numberText(busiest.n) + ' orders'],
      });
    }

    if (chips.length < 4 && num(bu.kills) >= 3 && seatIndexOf(bu.seat) >= 0) {
      chips.push({
        target: 'overtime',
        label: 'Best run',
        parts: [
          sideRef(bu.seat, -1),
          ': ' + numberText(bu.kills) + ' kills in ' + turnsSecondsLabel(num(bu.t1) - num(bu.t0)),
        ],
      });
    }

    return chips.slice(0, 4);
  }

  function overTimeFacts(ctx) {
    const d = ctx.d;
    if (!d) return [];
    const hl = obj(d.highlights);
    const rows = [];
    const fb = obj(hl.first_blood);
    const lk = obj(hl.last_kill);
    const cb = obj(hl.comeback);
    const bu = obj(hl.burst);
    const lead = leadSentence(leadersOf(d));

    if (fb.t !== undefined && seatIndexOf(fb.by) >= 0 && seatIndexOf(fb.of) >= 0) {
      rows.push([
        'First blood',
        [sideRef(fb.by, -1), ' killed an ant of ', sideRef(fb.of, -1), ' at ' + turnsClock(fb.t)],
      ]);
    }
    if (lk.t !== undefined && lk.t !== fb.t && seatIndexOf(lk.by) >= 0 && seatIndexOf(lk.of) >= 0) {
      rows.push([
        'Last kill',
        [sideRef(lk.by, -1), ' killed an ant of ', sideRef(lk.of, -1), ' at ' + turnsClock(lk.t)],
      ]);
    }
    if (lead) rows.push(['Lead', lead]);
    if (num(cb.behind) > 0 && seatIndexOf(cb.seat) >= 0) {
      rows.push([
        'Comeback',
        [sideRef(cb.seat, cb.ally), ' was ' + numberText(cb.behind) + ' points behind at ' + turnsClock(cb.t) + ' and won.'],
      ]);
    }
    if (num(bu.kills) >= 3 && seatIndexOf(bu.seat) >= 0) {
      rows.push([
        'Best run',
        [
          sideRef(bu.seat, -1),
          ' killed ' +
            numberText(bu.kills) +
            ' ants in ' +
            turnsSecondsLabel(num(bu.t1) - num(bu.t0)) +
            ' (from ' +
            turnsClock(bu.t0) +
            ').',
        ],
      ]);
    }
    const outList = list(hl.out).slice(0, MAX_ROWS);
    list(hl.wiped_out)
      .slice(0, MAX_ROWS)
      .forEach(function (w) {
        const wRow = list(w);
        const s = seatIndexOf(wRow[0]);
        if (s < 0) return;
        const gone = outList.some((o) => seatIndexOf(list(o)[0]) === s);
        const times = num(wRow[2]);
        rows.push([
          gone ? 'Out' : 'Wiped out',
          [
            sideRef(s, -1),
            ' had no ant left at ' +
              turnsClock(wRow[1]) +
              (gone
                ? ' and was out of the match.'
                : (times > 1 ? ' (' + times + ' times)' : '') + '; an egg hatched a new one.'),
          ],
        ]);
      });
    return rows;
  }

  function activityFacts(ctx, minutes) {
    const pm = list(obj(ctx.d && ctx.d.activity).per_minute);
    const p = peakOrdersOf(ctx, pm);
    const turns = Math.max(1, num(ctx.d && ctx.d.turns));
    const rows = [];
    if (p.busiest && p.busiest.n > 0) {
      rows.push([
        'Busiest seat',
        [
          sideRef(p.busiest.seat, -1),
          ': ' + numberText(p.busiest.n) + ' orders, ' + Math.round(p.busiest.n / Math.max(1, turns / 1200)) + ' a minute',
        ],
      ]);
    }
    const all = [];
    let best = 0;
    for (let m = 0; m < minutes; m++) {
      const sumM = ctx.played.reduce((acc, s) => acc + atNum(pm[s], m), 0);
      all.push(sumM);
      if (sumM > all[best]) best = m;
    }
    if (all.length && all[best] > 0) {
      rows.push([
        'Busiest minute',
        ['Minute ' + (best + 1) + ' (' + best + ':00 to ' + (best + 1) + ':00): ' + numberText(all[best]) + ' orders from all seats'],
      ]);
    }
    if (p.peak && p.peak.n > 0) {
      rows.push([
        'Busiest single minute',
        [sideRef(p.peak.seat, -1), ' in minute ' + p.peak.minute + ': ' + numberText(p.peak.n) + ' orders'],
      ]);
    }
    return rows;
  }

  // ---- Special ants model (1:1 parity with web/match_stats.js) ----
  function bySeat(a, seat) {
    return signedWhole(list(a)[seat], false);
  }
  function inSeat(a, seat, i, debt) {
    return signedWhole(list(list(a)[seat])[i], debt);
  }
  function seatRowVal(by, seat, key) {
    const r = by[seat];
    return r && typeof r === 'object' ? signedWhole(r[key], false) : null;
  }
  function cellOne(n) {
    return n === null ? null : { n };
  }
  function beganRaidsOf(combat) {
    const c = obj(combat);
    const raids = c.raids;
    if (!Array.isArray(raids) || c.raids_n !== undefined) return null;
    const began = [0, 0, 0, 0];
    raids.slice(0, 30).forEach(function (r) {
      const t = seatIndexOf(list(r)[1]);
      if (t >= 0) began[t] += 1;
    });
    return began;
  }
  function raidCell(c, s) {
    const tried = inSeat(c.sp.raids, s, 0, false);
    const home = inSeat(c.sp.raids, s, 1, false);
    if (tried !== null && home !== null) return { n: home, of: tried };
    const began = c.began ? c.began[s] : null;
    return typeof began === 'number' ? { n: began, tag: 'tried' } : null;
  }

  const PU_TITLE = 'Ants of the seat that took this power-up and became this type';
  const RAIDS_NOTE = 'Raids: \u201c5 of 8\u201d is 8 times a Thief went into an enemy hill, 5 times the loot reached its own hill.';
  const SPECIAL_CARDS = [
    [
      'Swimmer',
      4,
      [
        ['Built', 'Water squares that its Swimmers bridged all the way', (c, s) => cellOne(bySeat(c.sp.built, s)), 'Built: water squares bridged all the way.'],
        ['Taken down', 'Finished bridges that its Swimmers dug away', (c, s) => cellOne(bySeat(c.sp.undug, s)), 'Taken down: finished bridges its Swimmers dug away. A bridge that falls by itself after 3 minutes is not counted.'],
      ],
    ],
    [
      'Fire Ant',
      1,
      [
        ['Lit', 'Fire walls that its Fire Ants lit', (c, s) => cellOne(seatRowVal(c.by, s, 'fires_lit')), 'Lit: fire walls started.'],
        ['Put out', 'Fires that its Fire Ants put out', (c, s) => cellOne(bySeat(c.sp.out, s)), 'Put out: fires its Fire Ants put out, its own or anyone\u2019s. A fire that burns out by itself after 3 minutes is not counted.'],
      ],
    ],
    [
      'Bomber',
      0,
      [
        ['Set', 'Bombs that its Bombers put down', (c, s) => cellOne(seatRowVal(c.by, s, 'bombs_planted')), 'Set: bombs put down.'],
        ['Defused', 'Enemy bombs that its Bombers took away', (c, s) => cellOne(seatRowVal(c.by, s, 'bombs_defused')), 'Defused: enemy bombs taken away.'],
        ['Went off', 'Its bombs that an ant stepped on', (c, s) => cellOne(bySeat(c.eco.bombs_off, s)), 'Went off: its bombs that an ant stepped on.'],
      ],
    ],
    [
      'Thief',
      2,
      [
        ['Raids', 'Raids that brought loot home, of the raids tried', raidCell, RAIDS_NOTE],
        ['Loot', 'Points that its Thieves brought home', (c, s) => cellOne(inSeat(c.sp.raids, s, 2, true)), 'Loot: the points brought home.'],
      ],
    ],
  ];
  const OTHER_CARD = [
    'Food and fighting',
    [
      ['Food trips', 'Times an ant picked food up', (c, s) => (c.mode187 ? null : cellOne(inSeat(c.eco.food, s, 0, false))), 'Food trips: times an ant picked food up.'],
      ['Food pts', 'Points earned carrying food home', (c, s) => (c.mode187 ? null : cellOne(inSeat(c.eco.food, s, 1, false))), 'Food pts: score points from food carried home.'],
      ['Combat Ants', 'Ants that took the Combat power-up', (c, s) => cellOne(inSeat(c.eco.taken, s, 3, false)), 'Combat Ants: ants that took the Combat power-up.'],
      ['Damage dealt', 'Hit points its ants took from enemy ants', (c, s) => cellOne(bySeat(c.com.dealt, s)), 'Damage: hit points taken from enemy ants, and lost to them.'],
      ['Damage taken', 'Hit points its ants lost', (c, s) => cellOne(bySeat(c.com.taken, s)), ''],
    ],
  ];

  function joinOrList(names) {
    return names.length < 2 ? names.join('') : names.slice(0, -1).join(', ') + ' or ' + names[names.length - 1];
  }

  function specialOf(ctx) {
    const d = ctx.d;
    const order = [];
    sidesOf(ctx.rec).forEach(function (sd) {
      sd.seats.forEach(function (seat) {
        const idx = seatIndexOf(seat.seat);
        if (idx >= 0 && order.indexOf(idx) === -1) order.push(idx);
      });
    });
    if (!order.length) return null;

    const c = {
      by: ctx.by,
      eco: obj(d && d.economy),
      com: obj(d && d.combat),
      sp: obj(d && d.special),
      mode187: ctx.mode187,
      began: null,
    };
    c.began = beganRaidsOf(c.com);
    const known = Array.isArray(c.eco.taken);

    function colOf(def, puIdx) {
      const cells = order.map((s) => (puIdx === undefined ? def[2](c, s) : cellOne(inSeat(c.eco.taken, s, puIdx, false))));
      if (!cells.every((x) => x !== null)) return null;
      const raidsTried = puIdx === undefined && def[2] === raidCell && cells.some((x) => x.tag);
      return {
        label: puIdx === undefined ? def[0] : 'Ants',
        title: puIdx === undefined ? def[1] : PU_TITLE,
        pu: puIdx !== undefined,
        cells,
        note: puIdx !== undefined ? '' : raidsTried ? 'Raids: times a Thief went into an enemy hill.' : def[3],
      };
    }

    function cardOf(name, defs, puIdx) {
      const cols = (puIdx === undefined ? [] : [colOf(null, puIdx)])
        .concat(defs.map((def) => colOf(def)))
        .filter(Boolean);
      if (!cols.length) return null;
      const none = order.map((_, i) =>
        cols.every((col) => {
          const x = col.cells[i];
          return !(x.n || x.of);
        })
      );
      return {
        name,
        cols,
        note: cols
          .map((col) => col.note)
          .filter(Boolean)
          .join(' '),
        none,
        used: none.some((n) => !n),
      };
    }

    const cards = [];
    const gone = [];
    SPECIAL_CARDS.forEach(function (def) {
      const card = cardOf(def[0], def[2], def[1]);
      if (card && card.used) cards.push(card);
      else if (known) gone.push(def[0]);
    });
    const other = cardOf(OTHER_CARD[0], OTHER_CARD[1]);
    if (!cards.length && !other && !known) return null;
    return { order, cards, gone: known ? gone : null, other, known };
  }

  function hasStats(rec) {
    const d = detailsOf(rec);
    return Boolean(d && (obj(d.over_time).kills !== undefined || obj(d.activity).per_minute !== undefined));
  }

  function noStatsNote(rec) {
    if (hasStats(rec)) return '';
    const st = recState(rec);
    const what = 'Over-time charts and activity stats are computed from ';
    if (detailsOf(rec)) {
      return what + 'the recording, and this match could not be counted. Only the scoreboard totals above were kept.';
    }
    if (st.kind === 'old') {
      return (
        what +
        'a recording that this version can play. This match was recorded by an older version (' +
        (rec && typeof rec.game === 'string' && rec.game ? cleanText(rec.game, 32) : 'unknown') +
        '), so only the totals above were kept.'
      );
    }
    if (st.kind === 'removed') {
      return what + 'the recording. This one was removed before stats were computed, so only the totals above were kept.';
    }
    return what + 'the recording shortly after a match ends. Extended stats are not ready for this match yet.';
  }

  function niceStep(v, rows) {
    if (!(v > 0) || !Number.isFinite(v)) return 1;
    const raw = v / Math.max(1, rows || 5);
    const p = Math.pow(10, Math.floor(Math.log(raw) / Math.LN10));
    const m = raw / p;
    return (m <= 1 ? 1 : m <= 2 ? 2 : m <= 5 ? 5 : 10) * p;
  }

  function extractOverTimeModel(rec) {
    const ctx = contextOf(rec);
    const d = ctx.d;
    if (!d) return null;
    const ot = obj(d.over_time);
    const rawScore = list(ot.score);
    const rawKills = list(ot.kills);
    const primary = ctx.mode187 ? rawKills : rawScore;
    if (!primary.some((v) => list(v).length > 0)) return null;

    const step = turnsOf(d.step, 300);
    const turns = turnsOf(d.turns, Math.max(1, whole(rec && rec.turns) || whole(rec && rec.seconds) * 20));
    const hl = obj(d.highlights);
    const first = obj(hl.first_blood);

    const normalizeSeries = (raw) => {
      const out = {};
      let maxVal = 0;
      let maxLen = 0;
      ctx.played.forEach(function (s) {
        const pts = list(raw[s])
          .slice(0, MAX_POINTS)
          .map((v) => Math.max(0, num(v)));
        out[s] = pts;
        if (pts.length > maxLen) maxLen = pts.length;
        for (let i = 0; i < pts.length; i++) {
          if (pts[i] > maxVal) maxVal = pts[i];
        }
      });
      return { bySeat: out, maxVal, maxLen };
    };

    const score = ctx.mode187 ? null : normalizeSeries(rawScore);
    const kills = normalizeSeries(rawKills);
    const rawAnts = list(ot.ants);
    const rawFood = list(ot.food);
    const ants = rawAnts.some((v) => list(v).length > 0) ? normalizeSeries(rawAnts) : null;
    const food = !ctx.mode187 && rawFood.some((v) => list(v).length > 0) ? normalizeSeries(rawFood) : null;
    const hasKills = ctx.played.some((p) => sumNums(kills.bySeat[p]) > 0);
    const flags =
      first.t !== undefined && seatIndexOf(first.by) >= 0
        ? [{ t: Math.min(turns, Math.max(0, num(first.t))), label: 'First blood ' + turnsClock(first.t) }]
        : [];
    const lead = leadersOf(d);
    const leadSegments = lead.map(function (e, i) {
      const t0 = i === 0 ? 0 : e.t;
      const t1 = i + 1 < lead.length ? lead[i + 1].t : turns;
      return {
        t0,
        t1,
        duration: Math.max(1, t1 - t0),
        seat: e.seat,
        ally: e.ally,
      };
    });

    return {
      ctx,
      step,
      turns,
      mode187: ctx.mode187,
      score,
      kills,
      ants,
      food,
      hasKills,
      flags,
      lead,
      leadSegments,
      facts: overTimeFacts(ctx),
    };
  }

  // =========================================================================
  // 4. Activity Curve Decoding & Spline (1:1 parity with web/replay_activity.js)
  // =========================================================================

  function letterAt(str, at) {
    const ch = str.charAt(at);
    return ch === '' ? -1 : LETTERS.indexOf(ch);
  }

  function activityShape(total) {
    const base = Math.max(1, Math.ceil(total / ACT_BASE));
    let f = 1;
    while (Math.ceil(base / f) > ACT_MAX_BUCKETS) f *= 2;
    return { seconds: ACT_BASE * f, buckets: Math.ceil(base / f) };
  }

  function decodeAction(a) {
    const o = obj(a);
    if (
      o.v !== 1 ||
      !wholeInRange(o.s, ACT_BASE, ACT_MAX_SECONDS) ||
      o.s % ACT_BASE !== 0 ||
      !wholeInRange(o.n, 1, ACT_MAX_BUCKETS)
    ) {
      return null;
    }
    const counts = {};
    for (let k = 0; k < ACT_KINDS.length; k++) {
      const str = o[ACT_KINDS[k]];
      if (typeof str !== 'string' || str.length !== o.n) return null;
      const vals = [];
      for (let i = 0; i < str.length; i++) {
        const v = letterAt(str, i);
        if (v < 0) return null;
        vals.push(v);
      }
      counts[ACT_KINDS[k]] = vals;
    }
    return { seconds: o.s, buckets: o.n, counts };
  }

  function decodeDeathsToAction(d, total) {
    const o = obj(d);
    if (
      o.v !== 1 ||
      o.k !== 'x' ||
      typeof o.d !== 'string' ||
      o.d.length === 0 ||
      o.d.length % 9 !== 0 ||
      o.d.length > 9 * ACT_MAX_ANTS
    ) {
      return null;
    }
    const sh = activityShape(total);
    const death = new Array(sh.buckets).fill(0);
    for (let at = 0; at < o.d.length; at += 9) {
      const a = letterAt(o.d, at + 4);
      const b = letterAt(o.d, at + 5);
      const c = letterAt(o.d, at + 6);
      if (a < 0 || b < 0 || c < 0) return null;
      const bucket = Math.min(sh.buckets - 1, Math.floor((a + 64 * b + 4096 * c) / sh.seconds));
      death[bucket] = Math.min(ACT_MAX_COUNT, death[bucket] + 1);
    }
    const zero = new Array(sh.buckets).fill(0);
    return {
      seconds: sh.seconds,
      buckets: sh.buckets,
      counts: {
        death,
        bomb: zero.slice(),
        theft: zero.slice(),
        fire: zero.slice(),
        hit: zero.slice(),
      },
      deathsOnly: true,
    };
  }

  function activitySeriesOf(rec) {
    const r = obj(rec);
    let total = wholeInRange(r.seconds, 1, ACT_MAX_TOTAL)
      ? r.seconds
      : wholeInRange(r.turns, 1, 4294967295)
      ? Math.floor(r.turns / 20)
      : 0;
    let s = decodeAction(r.action);
    if (!s) s = decodeDeathsToAction(r.deaths, total || 5);
    if (!s) return null;
    if (!(total > 0)) total = s.buckets * s.seconds;
    const weight = [];
    let any = false;
    let peakIdx = 0;
    for (let i = 0; i < s.buckets; i++) {
      let w = 0;
      for (let k = 0; k < ACT_KINDS.length; k++) {
        w += ACT_WEIGHTS[ACT_KINDS[k]] * s.counts[ACT_KINDS[k]][i];
      }
      weight.push(w);
      if (w > 0) any = true;
      if (w > weight[peakIdx]) peakIdx = i;
    }
    if (!any) return null;
    return {
      seconds: s.seconds,
      buckets: s.buckets,
      counts: s.counts,
      total,
      weight,
      peakIdx,
      deathsOnly: Boolean(s.deathsOnly),
    };
  }

  function smoothActivity(arr) {
    const out = [];
    for (let i = 0; i < arr.length; i++) {
      let sum = 0;
      let w = 0;
      for (let j = -ACT_KERNEL.length + 1; j < ACT_KERNEL.length; j++) {
        const x = arr[i + j];
        if (x === undefined) continue;
        const kk = ACT_KERNEL[Math.abs(j)];
        sum += x * kk;
        w += kk;
      }
      out.push(w > 0 ? sum / w : 0);
    }
    return out;
  }

  function monotoneSlopes(xs, ys) {
    const n = xs.length;
    const d = [];
    const m = [];
    for (let i = 0; i < n - 1; i++) d.push((ys[i + 1] - ys[i]) / (xs[i + 1] - xs[i]));
    m.push(d[0]);
    for (let i = 1; i < n - 1; i++) m.push(d[i - 1] * d[i] <= 0 ? 0 : (d[i - 1] + d[i]) / 2);
    m.push(d[n - 2]);
    for (let i = 0; i < n - 1; i++) {
      if (d[i] === 0) {
        m[i] = 0;
        m[i + 1] = 0;
        continue;
      }
      const a = m[i] / d[i];
      const b = m[i + 1] / d[i];
      const h = a * a + b * b;
      if (h > 9) {
        const t = 3 / Math.sqrt(h);
        m[i] = t * a * d[i];
        m[i + 1] = t * b * d[i];
      }
    }
    return m;
  }

  function buildActivityCurve(series) {
    if (!series || !Array.isArray(series.weight) || !series.weight.length) return null;
    const sm = smoothActivity(series.weight);
    const top = Math.max.apply(null, sm);
    if (!(top > 0)) return null;
    const xs = [0];
    const ys = [];
    const last = series.total > 0 ? series.total : series.buckets * series.seconds;
    for (let i = 0; i < sm.length; i++) {
      xs.push((ACT_WIDTH * Math.min((i + 0.5) * series.seconds, last)) / last);
      ys.push(100 - Math.pow(sm[i] / top, ACT_POWER) * (100 - ACT_TOP));
    }
    ys.unshift(ys[0]);
    xs.push(ACT_WIDTH);
    ys.push(ys[ys.length - 1]);
    for (let i = 1; i < xs.length; i++) {
      if (xs[i] <= xs[i - 1]) xs[i] = xs[i - 1] + 1e-6;
    }
    const m = monotoneSlopes(xs, ys);
    const fix = (n) => n.toFixed(2);
    let line = 'M' + fix(xs[0]) + ',' + fix(ys[0]);
    for (let i = 0; i < xs.length - 1; i++) {
      const dx = (xs[i + 1] - xs[i]) / 3;
      line +=
        ' C' +
        fix(xs[i] + dx) +
        ',' +
        fix(ys[i] + m[i] * dx) +
        ' ' +
        fix(xs[i + 1] - dx) +
        ',' +
        fix(ys[i + 1] - m[i + 1] * dx) +
        ' ' +
        fix(xs[i + 1]) +
        ',' +
        fix(ys[i + 1]);
    }
    return {
      line,
      area: line + ' L' + ACT_WIDTH + ',100 L0,100 Z',
      at: function (fraction) {
        const x = Math.max(0, Math.min(1, fraction)) * ACT_WIDTH;
        let k = 0;
        while (k < xs.length - 2 && x > xs[k + 1]) k++;
        const h = xs[k + 1] - xs[k];
        const t = (x - xs[k]) / h;
        const t2 = t * t;
        const t3 = t2 * t;
        return (
          (2 * t3 - 3 * t2 + 1) * ys[k] +
          (t3 - 2 * t2 + t) * h * m[k] +
          (-2 * t3 + 3 * t2) * ys[k + 1] +
          (t3 - t2) * h * m[k + 1]
        );
      },
    };
  }

  function activityTipOf(series, seconds) {
    const t = Math.max(0, Math.min(series.total, seconds));
    const idx = Math.min(series.buckets - 1, Math.floor(t / series.seconds));
    const parts = [];
    Object.keys(ACT_NAMES).forEach(function (kind) {
      const n = series.counts[kind][idx];
      if (n > 0) {
        parts.push((n >= ACT_MAX_COUNT ? ACT_MAX_COUNT + '+' : n) + ' ' + ACT_NAMES[kind][n === 1 ? 0 : 1]);
      }
    });
    if (!parts.length) {
      parts.push(series.deathsOnly ? 'no deaths' : series.counts.hit[idx] >= ACT_FIGHT ? 'fighting' : 'quiet');
    }
    return { time: formatClock(t), what: parts.join(', '), bucket: idx };
  }

  // =========================================================================
  // 5. Death Map Decoding & Heatmap Math (1:1 parity with web/death_map.js)
  // =========================================================================

  function takeBase64(str, at, n) {
    let v = 0;
    for (let i = 0; i < n; i++) {
      const ch = str.charAt(at + i);
      const k = ch === '' ? -1 : LETTERS.indexOf(ch);
      if (k < 0) return -1;
      v += k * Math.pow(64, i);
    }
    return v;
  }

  function decodeAntAt(str, at, w, h) {
    const x = takeBase64(str, at, 2);
    const y = takeBase64(str, at + 2, 2);
    const t = takeBase64(str, at + 4, 3);
    const f = takeBase64(str, at + 7, 2);
    if (x < 0 || y < 0 || t < 0 || f < 0) return null;
    const type = (f >> 2) & 7;
    const killer = (f >> 6) & 7;
    if (type > 5 || (killer > 3 && killer !== 7)) return null;
    return {
      x: Math.min(x, w - 1),
      y: Math.min(y, h - 1),
      t,
      team: f & 3,
      type,
      drowned: (f & 32) !== 0,
      killer: killer === 7 ? -1 : killer,
    };
  }

  function decodeDeaths(d) {
    const o = obj(d);
    if (
      o.v !== 1 ||
      !wholeInRange(o.w, 1, DM_MAX_SIDE) ||
      !wholeInRange(o.h, 1, DM_MAX_SIDE) ||
      !wholeInRange(o.n, 1, DM_MAX_TOTAL) ||
      typeof o.d !== 'string'
    ) {
      return null;
    }
    const m = {
      w: o.w,
      h: o.h,
      total: 0,
      of: o.n,
      side: 1,
      squares: false,
      ants: [],
      cells: [],
      first: null,
      last: null,
      matches: wholeInRange(o.matches, 1, DM_MAX_MATCHES) ? o.matches : 0,
      map: cleanText(o.map, 64),
    };
    const raw = o.d;
    if (o.k === 'x') {
      if (raw.length % 9 !== 0 || raw.length > 9 * DM_MAX_ANTS) return null;
      for (let i = 0; i < raw.length; i += 9) {
        const a = decodeAntAt(raw, i, m.w, m.h);
        if (!a) return null;
        m.ants.push(a);
        if (a.killer >= 0) {
          if (!m.first) m.first = a;
          m.last = a;
        }
      }
      m.total = m.ants.length;
    } else if (o.k === 'b') {
      if (!wholeInRange(o.s, 1, DM_MAX_SIDE) || raw.length % 8 !== 0 || raw.length > 8 * DM_MAX_CELLS) {
        return null;
      }
      m.squares = true;
      m.side = o.s;
      const cx = Math.floor((m.w - 1) / m.side);
      const cy = Math.floor((m.h - 1) / m.side);
      for (let i = 0; i < raw.length; i += 8) {
        const x = takeBase64(raw, i, 2);
        const y = takeBase64(raw, i + 2, 2);
        const f = takeBase64(raw, i + 4, 1);
        const c = takeBase64(raw, i + 5, 3);
        if (x < 0 || y < 0 || f < 0 || f > 7 || c < 1) return null;
        m.cells.push({
          x: Math.min(x, cx),
          y: Math.min(y, cy),
          team: f & 3,
          drowned: (f & 4) !== 0,
          count: c,
        });
        m.total += c;
      }
      if (typeof o.f === 'string' && o.f.length === 9) m.first = decodeAntAt(o.f, 0, m.w, m.h);
      if (typeof o.l === 'string' && o.l.length === 9) m.last = decodeAntAt(o.l, 0, m.w, m.h);
      if (m.first && m.first.killer < 0) m.first = null;
      if (m.last && m.last.killer < 0) m.last = null;
    } else {
      return null;
    }
    if (m.total < 1) return null;
    if (m.of < m.total) m.of = m.total;
    return m;
  }

  function isHugeDeathMap(m) {
    return Boolean(m.squares || Math.max(m.w, m.h) > DM_HUGE);
  }

  function selectDeaths(m, st) {
    const by = [0, 0, 0, 0];
    const ants = [];
    const cells = [];
    let total = 0;
    m.ants.forEach(function (a) {
      if (a.drowned && st.drowned === false) return;
      by[a.team] += 1;
      if (st.team < 0 || a.team === st.team) {
        ants.push(a);
        total += 1;
      }
    });
    m.cells.forEach(function (c) {
      if (c.drowned && st.drowned === false) return;
      by[c.team] += c.count;
      if (st.team < 0 || c.team === st.team) {
        cells.push(c);
        total += c.count;
      }
    });
    return { ants, cells, by, total, all: by[0] + by[1] + by[2] + by[3] };
  }

  function deathPointsOf(m, sel) {
    if (m.squares || m.side > 1) {
      return sel.cells.map((c) => [c.x * m.side + (m.side - 1) / 2, c.y * m.side + (m.side - 1) / 2, c.count]);
    }
    return sel.ants
      .map((a) => [a.x, a.y, 1])
      .concat(sel.cells.map((c) => [c.x, c.y, c.count]));
  }

  function deathRadiusOf(m) {
    return Math.max(2, Math.round(m.w / 30), m.squares ? m.side : 0);
  }

  function busiestDeathSpot(points, r) {
    const grid = {};
    let best = null;
    points.forEach(function (p) {
      const k = Math.floor(p[0] / r) + ',' + Math.floor(p[1] / r);
      (grid[k] = grid[k] || []).push(p);
    });
    points.forEach(function (p) {
      const bx = Math.floor(p[0] / r);
      const by = Math.floor(p[1] / r);
      let n = 0;
      for (let dx = -1; dx <= 1; dx++) {
        for (let dy = -1; dy <= 1; dy++) {
          const bucket = grid[(bx + dx) + ',' + (by + dy)] || [];
          for (let j = 0; j < bucket.length; j++) {
            const q = bucket[j];
            if (Math.abs(q[0] - p[0]) <= r && Math.abs(q[1] - p[1]) <= r) n += q[2];
          }
        }
      }
      if (!best || n > best.n) best = { x: Math.round(p[0]), y: Math.round(p[1]), n };
    });
    return best;
  }

  function mixRgb(a, b, t) {
    return [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];
  }

  function rgbCss(c) {
    return 'rgb(' + Math.round(c[0]) + ',' + Math.round(c[1]) + ',' + Math.round(c[2]) + ')';
  }

  function luminance(c) {
    const f = c.map(function (v) {
      const x = v / 255;
      return x <= 0.03928 ? x / 12.92 : Math.pow((x + 0.055) / 1.055, 2.4);
    });
    return 0.2126 * f[0] + 0.7152 * f[1] + 0.0722 * f[2];
  }

  function tintOf(rgb, alpha, baseRgb) {
    const base = Array.isArray(baseRgb) && baseRgb.length === 3 ? baseRgb : DEFAULT_DARK_BASE_RGB;
    const a = Math.max(0, Math.min(1, alpha));
    const m = rgb.map((v, i) => Math.round(base[i] + (v - base[i]) * a));
    return {
      background: 'rgb(' + m.join(',') + ')',
      color: luminance(m) > 0.34 ? '#0a1410' : '#f4f7fa',
    };
  }

  function heatRamp(team, rgbs) {
    if (team < 0) {
      // Scientific thermal ramp (deep crimson -> vivid coral -> luminous gold -> pale ivory)
      return [
        [0, [153, 27, 46]],
        [0.32, [220, 68, 55]],
        [0.65, [245, 196, 81]],
        [1, [255, 248, 220]],
      ];
    }
    const c = (rgbs && rgbs[team]) || FALLBACK_DARK_RGB[team];
    return [
      [0, mixRgb(c, [0, 0, 0], 0.55)],
      [0.35, mixRgb(c, [0, 0, 0], 0.1)],
      [0.7, c],
      [1, mixRgb(c, [255, 255, 255], 0.78)],
    ];
  }

  function rampAt(r, v) {
    for (let i = 1; i < r.length; i++) {
      if (v <= r[i][0]) {
        return mixRgb(r[i - 1][1], r[i][1], (v - r[i - 1][0]) / (r[i][0] - r[i - 1][0]));
      }
    }
    return r[r.length - 1][1];
  }

  function heatRampCss(team, rgbs, baseHex) {
    const r = heatRamp(team, rgbs);
    const stops = [];
    for (let i = 0; i <= 10; i++) {
      stops.push(rgbCss(rampAt(r, i / 10)) + ' ' + i * 10 + '%');
    }
    return 'linear-gradient(90deg, ' + (baseHex || 'transparent') + ' 0%, ' + stops.join(', ') + ')';
  }

  function heatField(points, w, h, ppt, sigma) {
    const cw = Math.max(1, Math.min(2400, Math.round(w * ppt)));
    const ch = Math.max(1, Math.min(2400, Math.round(h * ppt)));
    const f = new Float32Array(cw * ch);
    const s = Math.max(0.5, sigma * ppt);
    const R = Math.min(600, Math.ceil(s * 2.6));
    const kern = new Float32Array(R + 1);
    for (let i = 0; i <= R; i++) kern[i] = Math.exp(-(i * i) / (2 * s * s));
    points.forEach(function (p) {
      const px = Math.round(((p[0] + 0.5) * cw) / w);
      const py = Math.round(((p[1] + 0.5) * ch) / h);
      const x0 = Math.max(0, px - R);
      const x1 = Math.min(cw - 1, px + R);
      const y0 = Math.max(0, py - R);
      const y1 = Math.min(ch - 1, py + R);
      for (let y = y0; y <= y1; y++) {
        const ky = p[2] * kern[Math.abs(y - py)];
        const row = y * cw;
        for (let x = x0; x <= x1; x++) {
          f[row + x] += ky * kern[Math.abs(x - px)];
        }
      }
    });
    return { cw, ch, data: f };
  }

  function heatPixels(field, team, rgbs, top) {
    const f = field.data;
    let max = 0;
    for (let i = 0; i < f.length; i++) if (f[i] > max) max = f[i];
    const cap = Math.max(max, top || 2.2);
    const r = heatRamp(team, rgbs);
    const out = new Uint8ClampedArray(f.length * 4);
    for (let i = 0; i < f.length; i++) {
      const v = Math.min(1, f[i] / cap);
      const a = Math.max(0, Math.min(1, (v - 0.035) / 0.22)) * 0.92;
      const c = rampAt(r, Math.pow(v, 0.8));
      out[i * 4] = c[0];
      out[i * 4 + 1] = c[1];
      out[i * 4 + 2] = c[2];
      out[i * 4 + 3] = Math.round(a * 255);
    }
    return out;
  }

  function dmTickStep(span) {
    return span <= 14 ? 2 : span <= 34 ? 5 : span <= 84 ? 10 : span <= 220 ? 25 : span <= 600 ? 50 : 250;
  }

  function parseCssColorToRgb(val) {
    if (typeof val !== 'string') return null;
    const trimmed = val.trim();
    const hex = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(trimmed);
    if (hex) return [parseInt(hex[1], 16), parseInt(hex[2], 16), parseInt(hex[3], 16)];
    const rgb = /^rgba?\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)/i.exec(trimmed);
    if (rgb) return [Number(rgb[1]), Number(rgb[2]), Number(rgb[3])];
    return null;
  }

  function isLightThemeActive(doc) {
    const rootEl = doc && doc.documentElement;
    if (!rootEl) return false;
    const id = rootEl.dataset ? rootEl.dataset.theme : rootEl.getAttribute && rootEl.getAttribute('data-theme');
    return LIGHT_THEMES.has(String(id || ''));
  }

  function readThemePalette(doc, container) {
    const light = isLightThemeActive(doc);
    const fallbackSeats = light ? FALLBACK_LIGHT_RGB : FALLBACK_DARK_RGB;
    const fallbackBase = light ? DEFAULT_LIGHT_BASE_RGB : DEFAULT_DARK_BASE_RGB;
    let style = null;
    try {
      const win = (doc && doc.defaultView) || (typeof window !== 'undefined' ? window : null);
      if (win && typeof win.getComputedStyle === 'function') {
        style = win.getComputedStyle(container || doc.documentElement);
      }
    } catch (_err) {
      style = null;
    }
    const seats = COLORS.map(function (c, i) {
      const raw = style ? style.getPropertyValue('--md-c-' + c.toLowerCase()) : '';
      return parseCssColorToRgb(raw) || fallbackSeats[i];
    });
    const baseRaw = style ? style.getPropertyValue('--bg-elev') || style.getPropertyValue('--glass-solid') : '';
    const baseRgb = parseCssColorToRgb(baseRaw) || fallbackBase;
    return { light, seats, baseRgb };
  }

  // =========================================================================
  // 6. DOM & SVG Helpers (Strict textContent-only construction)
  // =========================================================================

  function createDomTools(doc) {
    function el(tag, className, textVal) {
      const node = doc.createElement(tag);
      if (className) node.className = className;
      if (textVal !== undefined && textVal !== null) node.textContent = String(textVal);
      return node;
    }

    function sv(tag, attrs, parent) {
      const node = doc.createElementNS(SVG_NS, tag);
      if (attrs) {
        const keys = Object.keys(attrs);
        for (let i = 0; i < keys.length; i++) {
          node.setAttribute(keys[i], String(attrs[keys[i]]));
        }
      }
      if (parent) parent.appendChild(node);
      return node;
    }

    function clear(node) {
      while (node && node.firstChild) node.removeChild(node.firstChild);
    }

    function paintLabel(node, label) {
      const L = root && root.AntsNameLetters;
      if (L && typeof L.paint === 'function') {
        try {
          L.paint(doc, node, label);
          return node;
        } catch (_err) {}
      }
      node.textContent = label;
      return node;
    }

    function paintSide(node, side) {
      clear(node);
      list(side && side.seats).forEach(function (seat, i) {
        if (i > 0) node.appendChild(doc.createTextNode(' & '));
        node.appendChild(paintLabel(el('span', ''), seatLabel(seat)));
      });
      return node;
    }

    function swatch(colorName) {
      const i = el('i', 'md-sq');
      if (colorName) i.setAttribute('data-c', colorName);
      return i;
    }

    function mark(seatIdx) {
      const m = el('i', 'md-mk ' + (SHAPES[seatIdx] || 'circle'));
      if (COLORS[seatIdx]) m.setAttribute('data-c', COLORS[seatIdx]);
      return m;
    }

    function sayParts(ctx, parts) {
      const wrap = el('span', 'md-say');
      list(parts).forEach(function (x) {
        if (typeof x === 'string') {
          wrap.appendChild(doc.createTextNode(x));
          return;
        }
        if (!x || x.seat < 0) return;
        const nm = el('span', 'md-nm');
        nm.appendChild(swatch(COLORS[x.seat]));
        nm.appendChild(doc.createTextNode(ctxSeatName(ctx, x.seat)));
        wrap.appendChild(nm);
        if (x.ally >= 0) {
          wrap.appendChild(doc.createTextNode(' & '));
          const nm2 = el('span', 'md-nm');
          nm2.appendChild(swatch(COLORS[x.ally]));
          nm2.appendChild(doc.createTextNode(ctxSeatName(ctx, x.ally)));
          wrap.appendChild(nm2);
        }
      });
      return wrap;
    }

    function meter(colorName, value, maxVal) {
      const bar = el('span', 'md-meter');
      const fill = el('i', '');
      const pct = maxVal > 0 ? Math.round(Math.max(0, Math.min(1, value / maxVal)) * 100) : 0;
      fill.style.width = pct + '%';
      if (colorName) fill.setAttribute('data-c', colorName);
      bar.appendChild(fill);
      return bar;
    }

    function panel(sectionKey, title, countText) {
      const s = el('section', 'md-panel');
      if (sectionKey) s.setAttribute('data-section', sectionKey);
      if (title) {
        const head = el('div', 'md-panel-head');
        const left = el('div', 'md-panel-title-wrap');
        left.appendChild(el('span', 'md-accent-bar'));
        left.appendChild(el('h2', 'md-panel-title', title));
        head.appendChild(left);
        if (countText) head.appendChild(el('span', 'md-panel-count', countText));
        s.appendChild(head);
      }
      return s;
    }

    return { el, sv, clear, paintLabel, paintSide, swatch, mark, sayParts, meter, panel };
  }

  function resolveMapPreviewUrl(mapName, serverUrl, helpers) {
    if (helpers && typeof helpers.toImageSrc === 'function') {
      const localSrc = helpers.toImageSrc('', mapName);
      if (localSrc) return localSrc;
    }
    const base = normalizeBaseUrl(serverUrl);
    const key = mapKey(mapName);
    if (key) {
      return base ? base + '/web/front/preview_' + key + '.png' : '../../web/front/preview_' + key + '.png';
    }
    const stem = cleanText(String(mapName || '').replace(/^.*[\\/]/, '').replace(/\.lvl$/i, ''), 80);
    if (base && stem) {
      return base + '/maps/previews/' + encodeQueryStrict(stem + '.png');
    }
    return '';
  }

  function copyTextSafe(doc, textToCopy, done) {
    const win = (doc && doc.defaultView) || (typeof window !== 'undefined' ? window : null);
    const nav = win && win.navigator;
    function fallback() {
      let ok = false;
      try {
        const ta = doc.createElement('textarea');
        ta.value = textToCopy;
        ta.setAttribute('readonly', '');
        ta.style.position = 'fixed';
        ta.style.opacity = '0';
        doc.body.appendChild(ta);
        ta.select();
        ok = Boolean(doc.execCommand && doc.execCommand('copy'));
        doc.body.removeChild(ta);
      } catch (_err) {
        ok = false;
      }
      done(ok);
    }
    if (nav && nav.clipboard && typeof nav.clipboard.writeText === 'function') {
      nav.clipboard.writeText(textToCopy).then(
        () => done(true),
        () => fallback()
      );
    } else {
      fallback();
    }
  }

  // =========================================================================
  // 7. Interactive Section Builders
  // =========================================================================

  function buildBackHeader(dom, opts) {
    const { matchId, rec, serverUrl, onBack, showToast } = opts;
    const bar = dom.el('div', 'md-topbar');
    const left = dom.el('div', 'md-topbar-left');

    const backBtn = dom.el('button', 'md-back-btn', '\u2039 Back to Match History');
    backBtn.type = 'button';
    backBtn.addEventListener('click', function () {
      if (typeof onBack === 'function') onBack();
    });
    left.appendChild(backBtn);

    if (matchId) {
      const idChip = dom.el('span', 'md-id-chip', matchId);
      idChip.title = 'Match ID: ' + matchId;
      left.appendChild(idChip);
    }
    bar.appendChild(left);

    const right = dom.el('div', 'md-topbar-actions');
    const base = normalizeBaseUrl(serverUrl);
    const webMatchUrl = base && matchId ? base + '/match?id=' + encodeURIComponent(matchId) : '';

    if (webMatchUrl) {
      const copyBtn = dom.el('button', 'btn-sm btn-ghost md-act-btn', 'Copy Link');
      copyBtn.type = 'button';
      copyBtn.addEventListener('click', function () {
        copyTextSafe(bar.ownerDocument, webMatchUrl, function (ok) {
          copyBtn.textContent = ok ? 'Copied!' : 'Copy Failed';
          if (typeof showToast === 'function') {
            showToast(ok ? 'Match link copied to clipboard.' : 'Could not copy match link.', !ok);
          }
          setTimeout(function () {
            copyBtn.textContent = 'Copy Link';
          }, 1800);
        });
      });
      right.appendChild(copyBtn);

      const webBtn = dom.el('button', 'btn-sm btn-ghost md-act-btn', 'Open on Web \u2197');
      webBtn.type = 'button';
      webBtn.addEventListener('click', function () {
        const win = bar.ownerDocument && bar.ownerDocument.defaultView;
        if (win && typeof win.open === 'function') {
          win.open(webMatchUrl, '_blank', 'noopener,noreferrer');
        }
      });
      right.appendChild(webBtn);
    }

    const st = rec ? recState(rec) : { file: '' };
    if (st.file && base) {
      const dl = dom.el('a', 'btn-sm btn-gold-outline md-act-btn md-dl-link', 'Download .antsrep');
      dl.href = base + '/replays/' + encodeURIComponent(st.file);
      dl.setAttribute('download', st.file);
      dl.rel = 'noopener noreferrer';
      right.appendChild(dl);
    }

    bar.appendChild(right);
    return bar;
  }

  function buildHeroSection(dom, rec, sides, opts) {
    const { serverUrl, helpers, onWatchReplay } = opts;
    const s = dom.el('section', 'md-panel md-hero');

    const media = dom.el('div', 'md-hero-thumb');
    const title = helpers && typeof helpers.formatMapLabel === 'function' ? helpers.formatMapLabel(rec.map) : mapTitle(rec.map);
    const src = resolveMapPreviewUrl(rec.map, serverUrl, helpers);
    if (src) {
      const img = dom.el('img', 'md-hero-img');
      img.src = src;
      img.alt = title;
      img.addEventListener('error', function () {
        dom.clear(media);
        media.appendChild(dom.el('div', 'md-hero-thumb-fb', title.slice(0, 2).toUpperCase()));
      });
      media.appendChild(img);
    } else {
      media.appendChild(dom.el('div', 'md-hero-thumb-fb', title.slice(0, 2).toUpperCase()));
    }
    s.appendChild(media);

    const body = dom.el('div', 'md-hero-body');
    const titleRow = dom.el('div', 'md-hero-title-row');
    titleRow.appendChild(dom.el('h1', 'md-hero-title', title));

    const tags = dom.el('div', 'md-hero-tags');
    if (rec.format) tags.appendChild(dom.el('span', 'md-pill md-pill-fmt', formatText(rec.format)));
    tags.appendChild(dom.el('span', 'md-pill ' + (rec.mode === '187' ? 'md-pill-mode' : 'md-pill-fmt'), modeText(rec.mode)));
    if (rec.draw === true) tags.appendChild(dom.el('span', 'md-pill md-pill-draw', 'Draw'));
    else if (rec.result === 'cut') tags.appendChild(dom.el('span', 'md-pill md-pill-cut', 'Cut short'));
    titleRow.appendChild(tags);
    body.appendChild(titleRow);

    const secs = typeof rec.seconds === 'number' ? rec.seconds : typeof rec.turns === 'number' ? Math.floor(rec.turns / 20) : 0;
    const metaParts = [];
    const when = formatWhen(rec.ended, new Date());
    if (when) metaParts.push(when);
    if (secs > 0) metaParts.push(formatClock(secs) + ' long');
    if (whole(rec.plays) > 0) metaParts.push(plural(rec.plays, 'play', 'plays'));
    if (whole(rec.likes) > 0) metaParts.push(plural(rec.likes, 'like', 'likes'));
    body.appendChild(dom.el('p', 'md-hero-meta', metaParts.join(' \u00b7 ')));

    const verdict = dom.el('div', 'md-hero-verdict');
    const who = dom.el('span', 'md-verdict-who');
    const win = winnerSide(rec, sides);
    if (win) {
      const em = dom.el('em', '');
      dom.paintSide(em, win);
      who.appendChild(em);
      who.appendChild(s.ownerDocument.createTextNode(' won'));
    } else {
      who.textContent = noWinnerText(rec);
    }
    verdict.appendChild(who);

    const ranked = rankedOf(sides);
    if (ranked.length > 1) {
      verdict.appendChild(
        dom.el(
          'span',
          'md-verdict-score',
          ranked.map((sd) => scoreText(rec, sd)).join('  \u2013  ')
        )
      );
    }
    body.appendChild(verdict);

    const acts = dom.el('div', 'md-hero-actions');
    const st = recState(rec);
    if (st.kind === 'watch') {
      const watchBtn = dom.el('button', 'md-watch-btn', '\u25b6  Watch Replay');
      watchBtn.type = 'button';
      watchBtn.addEventListener('click', function () {
        if (typeof onWatchReplay === 'function') onWatchReplay(st.file, rec.map, watchBtn);
      });
      acts.appendChild(watchBtn);
    } else if (st.note) {
      acts.appendChild(dom.el('span', 'md-hero-note', st.note));
    }
    body.appendChild(acts);
    s.appendChild(body);
    return s;
  }

  function buildHighlightsStrip(dom, rec, rootContainer) {
    const ctx = contextOf(rec);
    const chips = chipsOf(ctx);
    if (!chips.length) return null;

    const s = dom.el('section', 'md-highlights');
    s.setAttribute('aria-label', 'Match highlights');
    const grid = dom.el('div', 'md-hl-grid');
    chips.forEach(function (c) {
      const btn = dom.el('button', 'md-hl-chip');
      btn.type = 'button';
      btn.appendChild(dom.el('span', 'md-hl-lab', c.label));
      btn.appendChild(dom.sayParts(ctx, c.parts));
      btn.addEventListener('click', function () {
        const target = rootContainer && rootContainer.querySelector('[data-section="' + c.target + '"]');
        if (target && typeof target.scrollIntoView === 'function') {
          target.scrollIntoView({ behavior: 'smooth', block: 'start' });
        }
      });
      grid.appendChild(btn);
    });
    s.appendChild(grid);
    return s;
  }

  function buildScoreboardSection(dom, rec, sides) {
    const seats = seatsOf(rec);
    if (!seats.length) return null;
    const cols = columnsOf(rec);
    const s = dom.panel(
      'scoreboard',
      'Scoreboard',
      rec.mode === '187' ? 'Ranked by kills' : 'Ranked by score, as the game ranks them'
    );

    const maxByKey = {};
    cols.forEach(function (c) {
      let m = 0;
      seats.forEach(function (seat) {
        m = Math.max(m, whole(seat[c.key]));
      });
      maxByKey[c.key] = m;
    });

    const ranked = rankedOf(sides);
    const shares = shareOf(rec, ranked);
    if (shares.length) {
      const shareWrap = dom.el('div', 'md-share');
      const bar = dom.el('div', 'md-share-bar');
      bar.setAttribute('role', 'img');
      bar.setAttribute('aria-label', rec.mode === '187' ? 'Share of kills' : 'Share of score');
      const ul = dom.el('ul', 'md-share-legend');
      ranked.forEach(function (sd, i) {
        const cName = colorOf(sd.seats[0]);
        const seg = dom.el('i', 'md-share-seg');
        seg.style.flex = shares[i].value ? shares[i].value + ' 1 0' : '0 0 4px';
        if (cName) seg.setAttribute('data-c', cName);
        seg.title = sideName(sd) + ': ' + shares[i].percent + '%';
        bar.appendChild(seg);

        const li = dom.el('li', '');
        li.appendChild(dom.swatch(cName));
        li.appendChild(s.ownerDocument.createTextNode(sideName(sd) + ' '));
        li.appendChild(dom.el('b', '', shares[i].percent + '%'));
        ul.appendChild(li);
      });
      shareWrap.appendChild(bar);
      shareWrap.appendChild(ul);
      s.appendChild(shareWrap);
    }

    function buildWho(seat, side) {
      const w = dom.el('span', 'md-who');
      w.appendChild(dom.swatch(colorOf(seat)));
      w.appendChild(dom.paintLabel(dom.el('span', 'md-who-name'), seatLabel(seat)));
      if (side.winner && rec.draw !== true) w.appendChild(dom.el('span', 'md-badge-won', 'Won'));
      if (seat.left === true) w.appendChild(dom.el('span', 'md-badge-left', 'Left early'));
      return w;
    }

    // Wide table
    const tableWrap = dom.el('div', 'md-tbl-wrap');
    const tbl = dom.el('table', 'md-tbl');
    const thead = dom.el('thead', '');
    const hr = dom.el('tr', '');
    hr.appendChild(dom.el('th', '', 'Player'));
    cols.forEach((c) => hr.appendChild(dom.el('th', '', c.label)));
    thead.appendChild(hr);
    tbl.appendChild(thead);

    const tbody = dom.el('tbody', '');
    sides.forEach(function (sd) {
      const isWin = sd.winner && rec.draw !== true;
      const isAlliance = sd.seats.length > 1;
      sd.seats.forEach(function (seat) {
        const tr = dom.el('tr', (isWin ? 'is-win' : '') + (isAlliance ? ' is-ally' : ''));
        const tdName = dom.el('td', '');
        tdName.appendChild(buildWho(seat, sd));
        tr.appendChild(tdName);

        cols.forEach(function (c) {
          const td = dom.el('td', '');
          const n = whole(seat[c.key]);
          td.appendChild(dom.el('b', n ? 'md-num' : 'md-num is-zero', numberText(n)));
          td.appendChild(dom.meter(colorOf(seat), n, maxByKey[c.key]));
          tr.appendChild(td);
        });
        tbody.appendChild(tr);
      });

      if (isAlliance) {
        const totals = sideTotals(sd, cols);
        const totTr = dom.el('tr', 'is-tot is-ally' + (isWin ? ' is-win' : ''));
        totTr.appendChild(dom.el('td', '', 'Side total'));
        cols.forEach(function (c) {
          totTr.appendChild(dom.el('td', 'md-num', numberText(totals[c.key])));
        });
        tbody.appendChild(totTr);
      }
    });
    tbl.appendChild(tbody);
    tableWrap.appendChild(tbl);
    s.appendChild(tableWrap);

    // Narrow card fallback (container query driven)
    const cards = dom.el('div', 'md-seatcards');
    sides.forEach(function (sd) {
      const isWin = sd.winner && rec.draw !== true;
      const isAlliance = sd.seats.length > 1;
      sd.seats.forEach(function (seat) {
        const card = dom.el('div', 'md-seatcard' + (isWin ? ' is-win' : ''));
        const top = dom.el('div', 'md-seatcard-top');
        top.appendChild(buildWho(seat, sd));
        card.appendChild(top);
        const grid = dom.el('div', 'md-seatcard-grid cols-' + cols.length);
        cols.forEach(function (c) {
          const cell = dom.el('div', 'md-seatcard-cell');
          const n = whole(seat[c.key]);
          cell.appendChild(dom.el('span', 'md-seatcard-lab', c.label));
          cell.appendChild(dom.el('b', n ? 'md-num' : 'md-num is-zero', numberText(n)));
          cell.appendChild(dom.meter(colorOf(seat), n, maxByKey[c.key]));
          grid.appendChild(cell);
        });
        card.appendChild(grid);
        cards.appendChild(card);
      });
      if (isAlliance) {
        const totals = sideTotals(sd, cols);
        const totCard = dom.el('div', 'md-seatcard is-tot');
        totCard.appendChild(dom.el('div', 'md-seatcard-top', 'Side total'));
        const grid = dom.el('div', 'md-seatcard-grid cols-' + cols.length);
        cols.forEach(function (c) {
          const cell = dom.el('div', 'md-seatcard-cell');
          cell.appendChild(dom.el('span', 'md-seatcard-lab', c.label));
          cell.appendChild(dom.el('b', 'md-num', numberText(totals[c.key])));
          grid.appendChild(cell);
        });
        totCard.appendChild(grid);
        cards.appendChild(totCard);
      }
    });
    s.appendChild(cards);

    s.appendChild(
      dom.el(
        'p',
        'md-footnote',
        'Killed: enemy ants killed. Lost: your own ants lost. Hatched: new ants hatched from eggs. Allied sides sum their seats.' +
          (rec.mode === '187' ? ' In Mode 187, kills determine the ranking.' : '')
      )
    );
    return s;
  }

  function buildSpecialAntsSection(dom, rec) {
    const ctx = contextOf(rec);
    const model = specialOf(ctx);
    if (!model) return null;

    const s = dom.panel('special', 'Special Ants & Economy', 'What each ant type did, seat by seat');
    const grid = dom.el('div', 'md-ab-grid');

    function buildCardTable(card) {
      const tbl = dom.el('table', 'md-abt');
      const thead = dom.el('thead', '');
      const hr = dom.el('tr', '');
      hr.appendChild(dom.el('th', '', 'Player'));
      card.cols.forEach(function (col) {
        const th = dom.el('th', col.pu ? 'is-pu' : '', col.label);
        if (col.title) th.title = col.title;
        hr.appendChild(th);
      });
      thead.appendChild(hr);
      tbl.appendChild(thead);

      const maxCol = card.cols.map((col) => Math.max.apply(null, col.cells.map((x) => x.n).concat([0])));
      const tbody = dom.el('tbody', '');
      model.order.forEach(function (seatIdx, rowIdx) {
        const tr = dom.el('tr', card.none[rowIdx] ? 'is-none' : '');
        const tdWho = dom.el('td', '');
        const w = dom.el('span', 'md-who');
        w.appendChild(dom.swatch(COLORS[seatIdx]));
        w.appendChild(dom.el('span', 'md-who-name', ctxSeatName(ctx, seatIdx)));
        tdWho.appendChild(w);
        tr.appendChild(tdWho);

        card.cols.forEach(function (col, colIdx) {
          const x = col.cells[rowIdx];
          const td = dom.el('td', col.pu ? 'is-pu' : '');
          if (col.title) td.title = col.title;
          const share = x.of !== undefined ? (x.of ? x.n / x.of : 0) : maxCol[colIdx] > 0 ? x.n / maxCol[colIdx] : 0;
          const valWrap = dom.el('div', 'md-abt-val');
          valWrap.appendChild(dom.el('b', x.n || x.of ? 'md-num' : 'md-num is-zero', signedNumberText(x.n)));
          if (x.of) valWrap.appendChild(dom.el('span', 'md-abt-of', 'of ' + numberText(x.of)));
          else if (x.tag) valWrap.appendChild(dom.el('span', 'md-abt-of', x.tag));
          td.appendChild(valWrap);
          td.appendChild(dom.meter(COLORS[seatIdx], share, 1));
          tr.appendChild(td);
        });
        tbody.appendChild(tr);
      });
      tbl.appendChild(tbody);
      return tbl;
    }

    function appendCard(card, wide) {
      const box = dom.el('div', 'md-ab-card' + (wide ? ' is-wide' : ''));
      box.appendChild(dom.el('h3', 'md-ab-title', card.name));
      box.appendChild(buildCardTable(card));
      if (card.note) box.appendChild(dom.el('p', 'md-footnote', card.note));
      grid.appendChild(box);
    }

    model.cards.forEach((card) => appendCard(card, false));
    if (model.other) appendCard(model.other, true);

    const goneNode =
      model.gone && model.gone.length
        ? dom.el('p', 'md-ab-note', 'No ' + joinOrList(model.gone) + ' took a power-up or did anything in this match.')
        : null;

    if (goneNode && !model.cards.length) s.appendChild(goneNode);
    if (grid.childNodes.length) s.appendChild(grid);
    if (goneNode && model.cards.length) s.appendChild(goneNode);
    if (model.cards.length && model.cards.some((c) => c.cols[0] && c.cols[0].pu)) {
      s.appendChild(dom.el('p', 'md-footnote', 'Ants: how many of the seat\u2019s ants took the power-up and became this type.'));
    }
    return s;
  }

  // ---- Interactive Over-Time SVG Charts ----
  function svgMarkerPath(shape, x, y, r) {
    if (shape === 'square') {
      return 'M' + (x - r) + ' ' + (y - r) + 'h' + 2 * r + 'v' + 2 * r + 'h' + -2 * r + 'z';
    }
    if (shape === 'triangle') {
      return 'M' + x + ' ' + (y - r - 1) + 'L' + (x + r + 1) + ' ' + (y + r) + 'L' + (x - r - 1) + ' ' + (y + r) + 'z';
    }
    if (shape === 'diamond') {
      return (
        'M' +
        x +
        ' ' +
        (y - r - 1) +
        'L' +
        (x + r + 1) +
        ' ' +
        y +
        'L' +
        x +
        ' ' +
        (y + r + 1) +
        'L' +
        (x - r - 1) +
        ' ' +
        y +
        'z'
      );
    }
    return null;
  }

  function clampCoord(v) {
    return v < -100000 ? -100000 : v > 100000 ? 100000 : v;
  }

  function buildOverTimeSection(dom, rec, registerRedraw) {
    const model = extractOverTimeModel(rec);
    if (!model) return null;

    const { ctx, step, turns, mode187, score, kills, ants, food, hasKills, flags, leadSegments, facts } = model;
    const s = dom.panel('overtime', 'Over Time', 'Every ' + turnsSecondsLabel(step) + ' \u00b7 ' + turnsClock(turns) + ' long');

    let focusedSeat = -1;
    const chartBoxes = [];

    // Legend with interactive colony highlight
    const legendUl = dom.el('ul', 'md-legend');
    const legendButtons = [];
    ctx.played.forEach(function (seatIdx) {
      const li = dom.el('li', '');
      const btn = dom.el('button', 'md-legend-btn');
      btn.type = 'button';
      btn.setAttribute('data-seat', String(seatIdx));
      btn.setAttribute('aria-pressed', 'false');
      btn.appendChild(dom.mark(seatIdx));
      btn.appendChild(dom.el('span', '', ctxSeatName(ctx, seatIdx)));
      btn.addEventListener('click', function () {
        focusedSeat = focusedSeat === seatIdx ? -1 : seatIdx;
        legendButtons.forEach(function (b) {
          const idx = Number(b.getAttribute('data-seat'));
          b.setAttribute('aria-pressed', String(focusedSeat === idx));
          b.classList.toggle('is-dim', focusedSeat >= 0 && focusedSeat !== idx);
        });
        chartBoxes.forEach((cb) => cb.applyFocus(focusedSeat));
      });
      legendButtons.push(btn);
      li.appendChild(btn);
      legendUl.appendChild(li);
    });
    s.appendChild(legendUl);

    function createInteractiveChart(chartOpts) {
      const wrap = dom.el('div', 'md-chart-wrap');
      const box = dom.el('div', 'md-chart-box');
      const tip = dom.el('div', 'md-chart-tip hidden');
      wrap.appendChild(box);
      wrap.appendChild(tip);

      let lastWidth = 0;
      let svgEl = null;

      function applyFocus(seatIdx) {
        if (!svgEl) return;
        const lines = svgEl.querySelectorAll('.md-ln, .md-mkp');
        for (let i = 0; i < lines.length; i++) {
          const c = lines[i].getAttribute('data-seat');
          const dim = seatIdx >= 0 && Number(c) !== seatIdx;
          lines[i].classList.toggle('is-dim', dim);
        }
      }

      function drawForWidth(W) {
        const Ht = chartOpts.height(W);
        const L = 52;
        const R = 16;
        const T = 14;
        const B = 30;
        const w = W - L - R;
        const h = Ht - T - B;
        const maxV = Math.max(chartOpts.data.maxVal, chartOpts.ymax || 0);
        const tstep = niceStep(maxV, 5);
        const top = Math.max(tstep, Math.ceil(maxV / tstep) * tstep);

        const X = (t) => clampCoord(L + (w * t) / turns);
        const Y = (v) => clampCoord(T + h - (h * v) / top);
        const jit = (seat) => (chartOpts.stepped ? (seat - 1.5) * 2.4 : 0);

        const svg = dom.sv('svg', {
          viewBox: '0 0 ' + W + ' ' + Ht,
          width: W,
          height: Ht,
          role: 'img',
          'aria-label': chartOpts.ariaLabel,
          class: 'md-chart-svg',
        });

        const ticks = Math.round(top / tstep);
        for (let i = 0; i <= ticks; i++) {
          const y = Y(tstep * i);
          dom.sv('line', { x1: L, x2: W - R, y1: y, y2: y, class: i ? 'md-grid' : 'md-axis' }, svg);
          const lbl = dom.sv('text', { x: L - 8, y: y + 4, class: 'md-tick', 'text-anchor': 'end' }, svg);
          lbl.textContent = numberText(Math.round(tstep * i));
        }

        const totalMins = turns / 1200;
        const every = Math.max(totalMins > 18 ? 5 : totalMins > 9 ? 2 : 1, Math.ceil(totalMins / MAX_GRID));
        for (let m = 0; m * 1200 <= turns; m += every) {
          const x = X(m * 1200);
          dom.sv('line', { x1: x, x2: x, y1: T, y2: T + h, class: m ? 'md-vgrid' : 'md-axis' }, svg);
          const lbl = dom.sv('text', { x, y: Ht - 10, class: 'md-tick', 'text-anchor': 'middle' }, svg);
          lbl.textContent = m + ':00';
        }

        flags.forEach(function (f) {
          const fx = X(f.t);
          const late = fx > W * 0.68;
          dom.sv('line', { x1: fx, x2: fx, y1: T, y2: T + h, class: 'md-flag' }, svg);
          const ft = dom.sv(
            'text',
            { x: late ? fx - 6 : fx + 6, y: T + 12, class: 'md-flagt', 'text-anchor': late ? 'end' : 'start' },
            svg
          );
          ft.textContent = f.label;
        });

        function addDot(seat, cx, cy, r) {
          const dPath = svgMarkerPath(SHAPES[seat], cx, cy, r);
          const node = dPath
            ? dom.sv('path', { d: dPath }, svg)
            : dom.sv('circle', { cx, cy, r }, svg);
          node.setAttribute('class', 'md-mkp');
          node.setAttribute('data-c', COLORS[seat]);
          node.setAttribute('data-seat', String(seat));
          return node;
        }

        ctx.played.forEach(function (seat) {
          const vals = chartOpts.data.bySeat[seat] || [];
          if (!vals.length) return;
          let dStr = 'M' + X(0).toFixed(1) + ' ' + (Y(0) + jit(seat)).toFixed(1);
          for (let k = 0; k < vals.length; k++) {
            const px = X(Math.min(turns, (k + 1) * step)).toFixed(1);
            const py = (Y(vals[k]) + jit(seat)).toFixed(1);
            dStr += chartOpts.stepped ? 'H' + px + 'V' + py : 'L' + px + ' ' + py;
          }
          dom.sv(
            'path',
            { d: dStr, class: 'md-ln', 'data-c': COLORS[seat], 'data-seat': String(seat), fill: 'none' },
            svg
          );
        });

        ctx.played.forEach(function (seat) {
          const vals = chartOpts.data.bySeat[seat] || [];
          if (!vals.length) return;
          if (chartOpts.stepped) {
            for (let k = 0; k < vals.length; k++) {
              if (vals[k] > (k ? vals[k - 1] : 0)) {
                addDot(seat, X(Math.min(turns, (k + 1) * step)), Y(vals[k]) + jit(seat), 3.4);
              }
            }
          } else {
            addDot(seat, X(Math.min(turns, vals.length * step)), Y(vals[vals.length - 1]), 4.6);
          }
        });

        // Interactive crosshair group
        const hoverG = dom.sv('g', { class: 'md-hover-g', style: 'display:none' }, svg);
        const hoverLine = dom.sv('line', { x1: L, x2: L, y1: T, y2: T + h, class: 'md-crosshair' }, hoverG);
        const hoverRings = {};
        ctx.played.forEach(function (seat) {
          hoverRings[seat] = dom.sv(
            'circle',
            { cx: L, cy: Y(0), r: 5.5, class: 'md-hover-dot', 'data-c': COLORS[seat] },
            hoverG
          );
        });

        // Transparent overlay for pointer scrubbing
        const hitRect = dom.sv(
          'rect',
          { x: L, y: T, width: Math.max(1, w), height: Math.max(1, h), fill: 'transparent', class: 'md-hit-area' },
          svg
        );

        function updateHover(clientX) {
          const rect = svg.getBoundingClientRect();
          if (!rect || rect.width <= 0) return;
          const svgX = ((clientX - rect.left) / rect.width) * W;
          const frac = Math.max(0, Math.min(1, (svgX - L) / Math.max(1, w)));
          const approxTurn = frac * turns;
          const maxIdx = Math.max(1, chartOpts.data.maxLen);
          const idx = Math.max(0, Math.min(maxIdx, Math.round(approxTurn / step)));
          const sampleTurn = idx === 0 ? 0 : Math.min(turns, idx * step);
          const cx = X(sampleTurn);

          hoverG.style.display = '';
          hoverLine.setAttribute('x1', cx.toFixed(1));
          hoverLine.setAttribute('x2', cx.toFixed(1));

          const entries = [];
          ctx.played.forEach(function (seat) {
            const vals = chartOpts.data.bySeat[seat] || [];
            if (!vals.length) {
              hoverRings[seat].style.display = 'none';
              return;
            }
            const val = idx === 0 ? 0 : vals[Math.min(vals.length - 1, idx - 1)] || 0;
            const cy = Y(val) + jit(seat);
            hoverRings[seat].setAttribute('cx', cx.toFixed(1));
            hoverRings[seat].setAttribute('cy', cy.toFixed(1));
            hoverRings[seat].style.display = '';
            entries.push({ seat, val });
          });
          entries.sort((a, b) => b.val - a.val || a.seat - b.seat);

          dom.clear(tip);
          tip.appendChild(dom.el('div', 'md-chart-tip-time', turnsClock(sampleTurn) + ' \u00b7 ' + chartOpts.unitTitle));
          entries.forEach(function (e) {
            const row = dom.el('div', 'md-chart-tip-row');
            const left = dom.el('span', 'md-chart-tip-who');
            left.appendChild(dom.mark(e.seat));
            left.appendChild(dom.el('span', '', shortBotName(ctxSeatName(ctx, e.seat))));
            row.appendChild(left);
            row.appendChild(dom.el('b', 'md-num', numberText(e.val)));
            tip.appendChild(row);
          });
          tip.classList.remove('hidden');

          const tipW = tip.offsetWidth || 180;
          const wrapW = wrap.clientWidth || W;
          const relX = (cx / W) * wrapW;
          const placeLeft = relX > wrapW * 0.62;
          const leftPx = placeLeft ? Math.max(6, relX - tipW - 14) : Math.min(wrapW - tipW - 6, relX + 14);
          tip.style.left = leftPx + 'px';
          tip.style.top = '10px';
        }

        function hideHover() {
          hoverG.style.display = 'none';
          tip.classList.add('hidden');
        }

        hitRect.addEventListener('pointerenter', (ev) => updateHover(ev.clientX));
        hitRect.addEventListener('pointermove', (ev) => updateHover(ev.clientX));
        hitRect.addEventListener('pointerdown', (ev) => updateHover(ev.clientX));
        hitRect.addEventListener('pointerleave', hideHover);
        hitRect.addEventListener('pointercancel', hideHover);

        svgEl = svg;
        applyFocus(focusedSeat);
        return svg;
      }

      function redraw(force) {
        const w = Math.max(300, Math.floor(box.clientWidth || 640));
        if (!force && w === lastWidth) return;
        lastWidth = w;
        dom.clear(box);
        box.appendChild(drawForWidth(w));
      }

      const handle = { node: wrap, redraw, applyFocus };
      chartBoxes.push(handle);
      registerRedraw(redraw);
      return wrap;
    }

    const primaryData = mode187 ? kills : score;
    const endSummary = (dataObj) =>
      ctx.played
        .map(function (p) {
          const arr = dataObj.bySeat[p] || [];
          return ctxSeatName(ctx, p) + ' ' + numberText(arr[arr.length - 1] || 0);
        })
        .join(', ');

    s.appendChild(dom.el('h3', 'md-subhead', mode187 ? 'Kills Over Time' : 'Score Over Time'));
    s.appendChild(
      createInteractiveChart({
        data: primaryData,
        stepped: mode187,
        ymax: mode187 ? 4 : 0,
        unitTitle: mode187 ? 'Kills' : 'Score',
        height: (w) => (w < 520 ? 200 : 244),
        ariaLabel: (mode187 ? 'Kills' : 'Score') + ' of every seat over time. At the end: ' + endSummary(primaryData),
      })
    );

    if (leadSegments.length) {
      const leadRow = dom.el('div', 'md-lead-row');
      leadRow.appendChild(dom.el('span', 'md-lead-lab', 'Lead'));
      const bar = dom.el('div', 'md-lead-bar');
      bar.setAttribute('role', 'img');
      leadSegments.forEach(function (seg) {
        const elSeg = dom.el('i', seg.ally >= 0 ? 'is-two' : '');
        elSeg.style.flex = seg.duration + ' 1 0';
        elSeg.setAttribute('data-c', COLORS[seg.seat]);
        if (seg.ally >= 0) elSeg.setAttribute('data-c2', COLORS[seg.ally]);
        elSeg.title = ctxSideText(ctx, seg) + ' (' + turnsClock(seg.t0) + ' \u2013 ' + turnsClock(seg.t1) + ')';
        bar.appendChild(elSeg);
      });
      bar.setAttribute(
        'aria-label',
        'Who led: ' + leadSegments.map((e) => ctxSideText(ctx, e) + ' from ' + turnsClock(e.t0)).join(', then ')
      );
      leadRow.appendChild(bar);
      s.appendChild(leadRow);
    }

    if (!mode187) {
      s.appendChild(dom.el('h3', 'md-subhead', 'Kills Over Time'));
      if (!hasKills) {
        s.appendChild(dom.el('p', 'md-quiet', 'No ant was killed in this match.'));
      } else {
        s.appendChild(
          createInteractiveChart({
            data: kills,
            stepped: true,
            ymax: 4,
            unitTitle: 'Kills',
            height: (w) => (w < 520 ? 168 : 196),
            ariaLabel: 'Kills of every seat over time. At the end: ' + endSummary(kills),
          })
        );
      }
    }

    if (ants) {
      s.appendChild(dom.el('h3', 'md-subhead', 'Ants Over Time'));
      s.appendChild(
        createInteractiveChart({
          data: ants,
          stepped: false,
          ymax: 4,
          unitTitle: 'Ants',
          height: (w) => (w < 520 ? 168 : 196),
          ariaLabel: 'Ants of every seat over time. At the end: ' + endSummary(ants),
        })
      );
    }

    if (food) {
      s.appendChild(dom.el('h3', 'md-subhead', 'Food Over Time'));
      s.appendChild(
        createInteractiveChart({
          data: food,
          stepped: false,
          ymax: 0,
          unitTitle: 'Food',
          height: (w) => (w < 520 ? 168 : 196),
          ariaLabel: 'Food of every seat over time. At the end: ' + endSummary(food),
        })
      );
    }

    if (facts.length) {
      const dl = dom.el('dl', 'md-facts md-facts-2col');
      facts.forEach(function (row) {
        const box = dom.el('div', 'md-fact-item');
        box.appendChild(dom.el('dt', '', row[0]));
        const dd = dom.el('dd', '');
        dd.appendChild(dom.sayParts(ctx, row[1]));
        box.appendChild(dd);
        dl.appendChild(box);
      });
      s.appendChild(dl);
    }

    s.appendChild(
      dom.el(
        'p',
        'md-footnote',
        'Hover or scrub across any chart to inspect colony totals at that exact moment. Click a colony in the legend to isolate its line.'
      )
    );
    return s;
  }

  // ---- YouTube-style Match Activity Curve ----
  function buildActivityCurveSection(dom, rec) {
    const series = activitySeriesOf(rec);
    if (!series) return null;
    const curve = buildActivityCurve(series);
    if (!curve) return null;

    const peakTip = activityTipOf(series, (series.peakIdx + 0.5) * series.seconds);
    const s = dom.panel(
      'activity-curve',
      'Match Action Curve',
      'Peak action at ' + peakTip.time + ' \u00b7 ' + peakTip.what
    );

    const stage = dom.el('div', 'md-curve-stage');
    stage.setAttribute('role', 'img');
    stage.setAttribute('aria-label', 'Match action intensity over time. Peak at ' + peakTip.time + ': ' + peakTip.what);

    const gradId = 'md-act-grad-' + Math.random().toString(36).slice(2, 9);
    const svg = dom.sv('svg', {
      viewBox: '0 0 ' + ACT_WIDTH + ' 100',
      preserveAspectRatio: 'none',
      class: 'md-curve-svg',
    });
    const defs = dom.sv('defs', {}, svg);
    const grad = dom.sv('linearGradient', { id: gradId, x1: '0', y1: '0', x2: '0', y2: '1' }, defs);
    dom.sv('stop', { offset: '0%', 'stop-color': 'var(--accent, var(--gold))', 'stop-opacity': '0.52' }, grad);
    dom.sv('stop', { offset: '100%', 'stop-color': 'var(--accent, var(--gold))', 'stop-opacity': '0.03' }, grad);

    dom.sv('path', { d: curve.area, fill: 'url(#' + gradId + ')', class: 'md-curve-area' }, svg);
    dom.sv('path', { d: curve.line, fill: 'none', class: 'md-curve-line' }, svg);
    stage.appendChild(svg);

    const vline = dom.el('i', 'md-curve-vline');
    const dot = dom.el('i', 'md-curve-dot');
    const tip = dom.el('div', 'md-curve-tip');
    const tipTime = dom.el('b', '', '');
    const tipWhat = dom.el('span', '', '');
    tip.appendChild(tipTime);
    tip.appendChild(tipWhat);
    stage.appendChild(vline);
    stage.appendChild(dot);
    stage.appendChild(tip);

    function place(clientX) {
      const r = stage.getBoundingClientRect();
      const w = r.width > 0 ? r.width : 1;
      const x = Math.max(0, Math.min(w, clientX - r.left));
      const frac = x / w;
      const tp = activityTipOf(series, frac * series.total);
      vline.style.left = x + 'px';
      dot.style.left = x + 'px';
      dot.style.top = curve.at(frac) + '%';
      tipTime.textContent = tp.time;
      tipWhat.textContent = ' \u00b7 ' + tp.what;
      const half = (tip.offsetWidth || 130) / 2;
      tip.style.left = Math.max(half + 4, Math.min(w - half - 4, x)) + 'px';
      stage.classList.add('is-hover');
    }

    stage.addEventListener('pointerenter', (ev) => place(ev.clientX));
    stage.addEventListener('pointermove', (ev) => place(ev.clientX));
    stage.addEventListener('pointerdown', (ev) => place(ev.clientX));
    stage.addEventListener('pointerleave', () => stage.classList.remove('is-hover'));
    stage.addEventListener('pointercancel', () => stage.classList.remove('is-hover'));

    s.appendChild(stage);

    const axis = dom.el('div', 'md-curve-axis');
    const ticks = [0, 0.25, 0.5, 0.75, 1];
    ticks.forEach((f) => axis.appendChild(dom.el('span', '', formatClock(Math.round(series.total * f)))));
    s.appendChild(axis);

    const totals = {
      death: sumNums(series.counts.death),
      bomb: sumNums(series.counts.bomb),
      theft: sumNums(series.counts.theft),
      fire: sumNums(series.counts.fire),
    };
    const pills = [];
    if (totals.death) pills.push(plural(totals.death, 'death', 'deaths'));
    if (totals.bomb) pills.push(plural(totals.bomb, 'bomb blast', 'bomb blasts'));
    if (totals.theft) pills.push(plural(totals.theft, 'theft', 'thefts'));
    if (totals.fire) pills.push(plural(totals.fire, 'fire', 'fires'));
    if (pills.length) {
      s.appendChild(
        dom.el(
          'p',
          'md-footnote',
          (series.deathsOnly ? 'Weighted by deaths over time: ' : 'Weighted action intensity (deaths, bombs, thefts, fires, combat): ') +
            pills.join(' \u00b7 ') +
            '. Hover along the curve to inspect each ' +
            series.seconds +
            ' s window.'
        )
      );
    }

    return s;
  }

  // ---- Spatial "Where Ants Died" Death Heatmap (1:1 parity with web/death_map.js) ----
  function buildDeathMapSection(dom, rec, opts) {
    const { serverUrl, helpers, fetchMapDeaths, registerRedraw, registerThemeRefresh, isDestroyed } = opts;
    if (noStatsNote(rec)) return null;

    const model = decodeDeaths(obj(rec).deaths);
    if (!model) {
      const q = dom.panel('deaths', 'Where Ants Died');
      q.appendChild(dom.el('p', 'md-quiet', 'No map of deaths for this match.'));
      return q;
    }

    const ctx = contextOf(rec);
    const mapName = typeof rec.map === 'string' ? cleanText(rec.map, 80) : '';
    const storage = (function () {
      try {
        return typeof window !== 'undefined' ? window.localStorage : null;
      } catch (_err) {
        return null;
      }
    })();
    const savedMode = (function () {
      try {
        return storage ? storage.getItem(DM_MODE_KEY) : null;
      } catch (_err) {
        return null;
      }
    })();

    const st = {
      mode: isHugeDeathMap(model) ? 'dots' : savedMode === 'dots' ? 'dots' : 'heat',
      team: -1,
      first: true,
      last: true,
      drowned: true,
      zoom: null,
      pick: null,
      scope: 'match',
      sum: null,
      sumState: '',
    };

    const sec = dom.el('section', 'md-panel md-dm');
    sec.setAttribute('data-section', 'deaths');

    let drawStage = function () {};

    function activeModel() {
      return st.scope === 'all' && st.sum ? st.sum : model;
    }

    function seatDisplay(seat) {
      return shortBotName(st.scope === 'all' ? COLORS[seat] : ctxSeatName(ctx, seat));
    }

    function svgShape(kind, x, y, r, seat, sw, parent) {
      let node;
      if (kind === 'circle') {
        node = dom.sv('circle', { cx: x, cy: y, r });
      } else if (kind === 'square') {
        node = dom.sv('rect', { x: x - r * 0.88, y: y - r * 0.88, width: r * 1.76, height: r * 1.76 });
      } else if (kind === 'triangle') {
        node = dom.sv('polygon', {
          points: [x, y - r * 1.12, x + r * 1.08, y + r * 0.85, x - r * 1.08, y + r * 0.85].join(','),
        });
      } else {
        node = dom.sv('polygon', {
          points: [x, y - r * 1.2, x + r * 1.2, y, x, y + r * 1.2, x - r * 1.2, y].join(','),
        });
      }
      node.setAttribute('class', 'md-dm-mkp');
      node.setAttribute('data-c', COLORS[seat]);
      node.setAttribute('stroke-width', String(sw));
      if (parent) parent.appendChild(node);
      return node;
    }

    function renderCard() {
      dom.clear(sec);
      sec.className = 'md-panel md-dm is-' + st.mode;

      const palette = readThemePalette(sec.ownerDocument, sec);
      const m = activeModel();
      const isAll = m !== model;
      const sel = selectDeaths(m, st);

      let countText;
      if (isAll) {
        countText =
          (st.team < 0
            ? plural(sel.total, 'ant', 'ants') + ' died'
            : numberText(sel.total) + ' of ' + seatDisplay(st.team) + '\u2019s ants died') +
          ' in ' +
          plural(m.matches || 1, 'match', 'matches');
      } else if (st.team < 0) {
        countText = plural(sel.total, 'ant', 'ants') + ' died';
      } else {
        countText = numberText(sel.total) + ' of ' + seatDisplay(st.team) + '\u2019s ants died (of ' + numberText(sel.all) + ')';
      }
      if (st.drowned === false) countText += ', excluding drowned';
      if (!isAll && m.of > m.total) countText += ' (showing ' + numberText(m.total) + ' of ' + numberText(m.of) + ')';

      const head = dom.el('div', 'md-panel-head');
      const left = dom.el('div', 'md-panel-title-wrap');
      left.appendChild(dom.el('span', 'md-accent-bar'));
      left.appendChild(dom.el('h2', 'md-panel-title', 'Where Ants Died'));
      head.appendChild(left);
      head.appendChild(dom.el('span', 'md-panel-count', countText));
      sec.appendChild(head);

      const body = dom.el('div', 'md-dm-body');
      const mapCol = dom.el('div', 'md-dm-mapcol');
      const side = dom.el('div', 'md-dm-side');

      const rulerTop = dom.el('div', 'md-dm-ruler-top');
      const mapWrap = dom.el('div', 'md-dm-mapwrap');
      const rulerLeft = dom.el('div', 'md-dm-ruler-left');
      const stage = dom.el('div', 'md-dm-stage');
      const world = dom.el('div', 'md-dm-world');
      stage.style.setProperty('--ar', m.w + ' / ' + m.h);
      stage.setAttribute('tabindex', '0');
      stage.setAttribute('role', 'group');
      stage.setAttribute('aria-label', 'Spatial map of where ants died. ' + countText);

      const previewUrl = resolveMapPreviewUrl(mapName, serverUrl, helpers);
      if (previewUrl) {
        const img = dom.el('img', 'md-dm-img');
        img.alt = '';
        img.draggable = false;
        img.setAttribute('draggable', 'false');
        img.src = previewUrl;
        img.addEventListener('error', function () {
          if (img.parentNode) img.parentNode.removeChild(img);
        });
        world.appendChild(img);
      }

      const canvas = dom.el('canvas', 'md-dm-canvas');
      world.appendChild(canvas);
      const pts = deathPointsOf(m, sel);
      if (st.mode === 'heat') {
        let ctx2 = null;
        try {
          ctx2 = typeof canvas.getContext === 'function' ? canvas.getContext('2d') : null;
        } catch (_err) {
          ctx2 = null;
        }
        if (ctx2 && typeof ctx2.createImageData === 'function') {
          const per = Math.min(12, Math.max(2, Math.floor(1100 / Math.max(m.w, m.h))));
          const sigma = Math.max(1.4, m.w * 0.028) * (m.side > 1 ? 1.1 : 1);
          const field = heatField(pts, m.w, m.h, per, sigma);
          canvas.width = field.cw;
          canvas.height = field.ch;
          const imgData = ctx2.createImageData(field.cw, field.ch);
          imgData.data.set(heatPixels(field, st.team, palette.seats, 2.2));
          ctx2.putImageData(imgData, 0, 0);
        }
      }

      const svg = dom.sv('svg', { viewBox: '0 0 ' + m.w + ' ' + m.h, preserveAspectRatio: 'none', class: 'md-dm-svg' });
      world.appendChild(svg);
      stage.appendChild(world);
      mapWrap.appendChild(rulerLeft);
      mapWrap.appendChild(stage);
      mapCol.appendChild(rulerTop);
      mapCol.appendChild(mapWrap);

      const zoomBar = dom.el('div', 'md-dm-zoom');
      [
        ['+', 'Zoom in', () => zoomBy(1.6)],
        ['\u2212', 'Zoom out', () => zoomBy(1 / 1.6)],
        [
          'Fit',
          'Reset zoom',
          () => {
            st.zoom = null;
            st.pick = null;
            drawStage();
          },
        ],
      ].forEach(function (cfg) {
        const b = dom.el('button', cfg[0] === 'Fit' ? 'md-dm-zbtn is-fit' : 'md-dm-zbtn', cfg[0]);
        b.type = 'button';
        b.title = cfg[1];
        b.setAttribute('aria-label', cfg[1]);
        b.addEventListener('click', cfg[2]);
        zoomBar.appendChild(b);
      });
      const zoomLbl = dom.el('div', 'md-dm-zlbl', '');
      zoomBar.appendChild(zoomLbl);
      stage.appendChild(zoomBar);

      // Controls sidebar
      if (typeof fetchMapDeaths === 'function' && mapName) {
        const gScope = dom.el('div', 'md-dm-group');
        gScope.appendChild(dom.el('span', 'md-dm-lab', 'Scope'));
        const seg = dom.el('div', 'md-seg');
        seg.setAttribute('role', 'group');
        seg.setAttribute('aria-label', 'Which matches');
        [
          ['match', 'This Match'],
          ['all', 'All Matches on This Map'],
        ].forEach(function (pair) {
          const b = dom.el('button', 'md-seg-btn', pair[1]);
          b.type = 'button';
          b.setAttribute('aria-pressed', String(st.scope === pair[0]));
          b.addEventListener('click', () => pickScope(pair[0]));
          seg.appendChild(b);
        });
        gScope.appendChild(seg);
        if (st.sumState === 'loading') {
          gScope.appendChild(dom.el('p', 'md-dm-hint', 'Aggregating deaths across all matches on this map\u2026'));
        } else if (st.sumState === 'none') {
          gScope.appendChild(dom.el('p', 'md-dm-hint', 'No map-wide death data is available for this map yet.'));
        }
        side.appendChild(gScope);
      }

      // Colony filter pills
      const gTeam = dom.el('div', 'md-dm-group');
      gTeam.appendChild(dom.el('span', 'md-dm-lab', 'Colony Filter'));
      const chipsWrap = dom.el('div', 'md-dm-chips');
      function addChip(teamIdx, label, count) {
        const b = dom.el('button', 'md-dm-chip');
        b.type = 'button';
        b.setAttribute('aria-pressed', String(st.team === teamIdx));
        if (teamIdx >= 0) b.appendChild(dom.mark(teamIdx));
        b.appendChild(sec.ownerDocument.createTextNode(label + ' '));
        b.appendChild(dom.el('b', 'md-num', numberText(count)));
        b.addEventListener('click', function () {
          st.team = teamIdx;
          st.pick = null;
          renderCard();
          drawStage();
        });
        chipsWrap.appendChild(b);
      }
      addChip(-1, 'All teams', sel.all);
      for (let t = 0; t < 4; t++) {
        if (isAll || ctx.by[t] || sel.by[t] > 0) addChip(t, seatDisplay(t), sel.by[t]);
      }
      gTeam.appendChild(chipsWrap);
      side.appendChild(gTeam);

      // Heat vs Dots display mode
      const gMode = dom.el('div', 'md-dm-group');
      gMode.appendChild(dom.el('span', 'md-dm-lab', 'Display Mode'));
      const segMode = dom.el('div', 'md-seg');
      segMode.setAttribute('role', 'group');
      segMode.setAttribute('aria-label', 'Display mode');
      [
        ['heat', 'Heatmap'],
        ['dots', 'Points'],
      ].forEach(function (pair) {
        const b = dom.el('button', 'md-seg-btn', pair[1]);
        b.type = 'button';
        b.setAttribute('aria-pressed', String(st.mode === pair[0]));
        b.addEventListener('click', function () {
          st.mode = pair[0];
          try {
            if (storage) storage.setItem(DM_MODE_KEY, pair[0]);
          } catch (_err) {}
          st.pick = null;
          renderCard();
          drawStage();
        });
        segMode.appendChild(b);
      });
      gMode.appendChild(segMode);
      side.appendChild(gMode);

      // First blood / Last kill / Drowned toggles
      const anyDrowned = m.ants.some((a) => a.drowned) || m.cells.some((c) => c.drowned);
      const showMarks = !isAll && Boolean(m.first || m.last);
      if (showMarks || anyDrowned) {
        const gOv = dom.el('div', 'md-dm-group');
        gOv.appendChild(dom.el('span', 'md-dm-lab', 'Overlays'));
        const row = dom.el('div', 'md-dm-toggles');
        if (showMarks) {
          [
            ['first', 'First blood', 'md-dm-ring'],
            ['last', 'Last kill', 'md-dm-ring is-last'],
          ].forEach(function (cfg) {
            const b = dom.el('button', 'md-dm-tog');
            b.type = 'button';
            b.setAttribute('aria-pressed', String(Boolean(st[cfg[0]])));
            b.appendChild(dom.el('span', cfg[2]));
            b.appendChild(sec.ownerDocument.createTextNode(cfg[1]));
            b.addEventListener('click', function () {
              st[cfg[0]] = !st[cfg[0]];
              b.setAttribute('aria-pressed', String(Boolean(st[cfg[0]])));
              drawStage();
            });
            row.appendChild(b);
          });
        }
        if (anyDrowned) {
          const dBtn = dom.el('button', 'md-dm-tog');
          dBtn.type = 'button';
          dBtn.setAttribute('aria-pressed', String(st.drowned));
          dBtn.appendChild(dom.el('span', 'md-dm-drop'));
          dBtn.appendChild(sec.ownerDocument.createTextNode('Drowned'));
          dBtn.addEventListener('click', function () {
            st.drowned = !st.drowned;
            st.pick = null;
            renderCard();
            drawStage();
          });
          row.appendChild(dBtn);
        }
        gOv.appendChild(row);
        side.appendChild(gOv);
      }

      // Legend
      const gLeg = dom.el('div', 'md-dm-group md-dm-legend');
      if (st.mode === 'heat') {
        gLeg.appendChild(dom.el('span', 'md-dm-lab', 'Death Density'));
        const bar = dom.el('div', 'md-dm-ramp');
        bar.style.background = heatRampCss(st.team, palette.seats, 'rgba(0,0,0,0.2)');
        gLeg.appendChild(bar);
        const ends = dom.el('div', 'md-dm-ends');
        ends.appendChild(dom.el('span', '', 'Few'));
        ends.appendChild(dom.el('span', '', m.side > 1 ? 'Many per square' : 'Many'));
        gLeg.appendChild(ends);
      } else {
        gLeg.appendChild(dom.el('span', 'md-dm-lab', m.side > 1 || isAll ? 'Each square is a cluster' : 'Each mark is one ant'));
        const ul = dom.el('ul', 'md-dm-key');
        for (let q = 0; q < 4; q++) {
          if (st.team >= 0 && st.team !== q) continue;
          if (!isAll && !ctx.by[q]) continue;
          const li = dom.el('li', '');
          li.appendChild(dom.mark(q));
          li.appendChild(sec.ownerDocument.createTextNode(seatDisplay(q)));
          ul.appendChild(li);
        }
        gLeg.appendChild(ul);
      }
      side.appendChild(gLeg);

      // Spatial facts
      const near = pts.length ? busiestDeathSpot(pts, deathRadiusOf(m)) : null;
      const dl = dom.el('dl', 'md-dm-facts');
      const pushFact = (titleText, fillFn) => {
        const dt = dom.el('dt', '', titleText);
        const dd = dom.el('dd', '');
        fillFn(dd);
        dl.appendChild(dt);
        dl.appendChild(dd);
      };
      if (near) {
        pushFact('Hottest zone', function (dd) {
          dd.textContent =
            (isAll ? plural(near.n, 'ant', 'ants') + ' across all matches' : plural(near.n, 'ant', 'ants')) +
            ' died within ' +
            plural(deathRadiusOf(m), 'tile', 'tiles') +
            ' of tile ' +
            near.x +
            ', ' +
            near.y +
            '.';
        });
      }
      const addKillFact = (titleText, ant) => {
        if (!ant || isAll || ant.killer < 0) return;
        pushFact(titleText, function (dd) {
          dd.appendChild(dom.mark(ant.killer));
          dd.appendChild(sec.ownerDocument.createTextNode(' ' + shortBotName(ctxSeatName(ctx, ant.killer)) + ' on '));
          dd.appendChild(dom.mark(ant.team));
          dd.appendChild(
            sec.ownerDocument.createTextNode(
              ' ' + shortBotName(ctxSeatName(ctx, ant.team)) + ' at ' + formatClock(ant.t) + ', tile ' + ant.x + ', ' + ant.y
            )
          );
        });
      };
      addKillFact('First blood', m.first);
      if (
        m.last &&
        m.last !== m.first &&
        !(m.first && m.last.t === m.first.t && m.last.x === m.first.x && m.last.y === m.first.y && m.last.team === m.first.team)
      ) {
        addKillFact('Last kill', m.last);
      }
      if (dl.childNodes.length) side.appendChild(dl);

      side.appendChild(
        dom.el(
          'p',
          'md-dm-hint',
          m.side > 1
            ? 'Squares span ' + m.side + ' \u00d7 ' + m.side + ' tiles. Scroll or click +/\u2212 to zoom, drag to pan.'
            : 'Scroll or click +/\u2212 to zoom, drag to pan. Switch to Points and click any mark to inspect tile, time, ant class, and killer.'
        )
      );
      if (m.squares && !isAll) {
        const note = dom.el('div', 'md-dm-note');
        note.appendChild(dom.el('b', '', 'High-casualty match: '));
        note.appendChild(
          sec.ownerDocument.createTextNode(
            numberText(m.of) + ' total deaths were binned into ' + m.side + '\u00d7' + m.side + ' tile squares.'
          )
        );
        side.appendChild(note);
      }

      body.appendChild(mapCol);
      body.appendChild(side);
      sec.appendChild(body);

      // Geometry + interactive zoom/pan/inspect
      let tags = [];
      let tipNode = null;

      function geometry() {
        const sw = stage.clientWidth;
        const sh = stage.clientHeight;
        if (!(sw > 0) || !(sh > 0)) return null;
        const sVal = st.zoom ? st.zoom.s : 1;
        const ppt = sw / m.w;
        const vw = m.w / sVal;
        const vh = m.h / sVal;
        return {
          sw,
          sh,
          s: sVal,
          ppt,
          vw,
          vh,
          vx: st.zoom ? Math.max(0, Math.min(m.w - vw, st.zoom.cx - vw / 2)) : 0,
          vy: st.zoom ? Math.max(0, Math.min(m.h - vh, st.zoom.cy - vh / 2)) : 0,
        };
      }
      function maxZoom(g) {
        return Math.max(8, Math.ceil(26 / g.ppt));
      }
      function setZoom(sVal, cx, cy) {
        const g = geometry();
        if (!g) return;
        const clamped = Math.min(maxZoom(g), sVal);
        st.zoom = clamped < 1.15 ? null : { s: clamped, cx, cy };
        drawStage();
      }
      function zoomBy(factor) {
        const g = geometry();
        if (!g) return;
        setZoom(g.s * factor, g.vx + g.vw / 2, g.vy + g.vh / 2);
      }
      function zoomAt(factor, clientX, clientY) {
        const g = geometry();
        if (!g) return;
        const r = stage.getBoundingClientRect();
        const tx = (clientX - r.left) / (g.ppt * g.s) + g.vx;
        const ty = (clientY - r.top) / (g.ppt * g.s) + g.vy;
        const s2 = Math.min(maxZoom(g), g.s * factor);
        const vw2 = m.w / s2;
        const vh2 = m.h / s2;
        const fx = (clientX - r.left) / g.sw;
        const fy = (clientY - r.top) / g.sh;
        setZoom(s2, tx - fx * vw2 + vw2 / 2, ty - fy * vh2 + vh2 / 2);
      }

      drawStage = function () {
        const g = geometry();
        if (!g) return;
        const u = 1 / (g.ppt * g.s);
        const { vx, vy, vw, vh } = g;
        const ppx = g.ppt * g.s;
        world.style.transform = 'translate(' + -vx * ppx + 'px,' + -vy * ppx + 'px) scale(' + g.s + ')';
        stage.className = 'md-dm-stage' + (st.zoom ? ' is-zoomed' : '');
        zoomLbl.textContent = st.zoom ? Math.round(g.s * 100) + '%' : '';

        const step = dmTickStep(Math.max(vw, vh));
        dom.clear(rulerTop);
        dom.clear(rulerLeft);
        for (let tx = Math.ceil(vx / step) * step; tx < vx + vw; tx += step) {
          const sp = dom.el('span', '', String(tx));
          sp.style.left = (tx + 0.5 - vx) * ppx + 'px';
          rulerTop.appendChild(sp);
        }
        for (let ty = Math.ceil(vy / step) * step; ty < vy + vh; ty += step) {
          const sp = dom.el('span', '', String(ty));
          sp.style.top = (ty + 0.5 - vy) * ppx + 'px';
          rulerLeft.appendChild(sp);
        }
        rulerTop.style.width = g.sw + 'px';
        canvas.style.display = st.mode === 'heat' ? '' : 'none';
        dom.clear(svg);

        const tileMode = ppx >= 20 && m.side === 1 && !isAll;
        const tiles = {};
        if (ppx >= 20 && m.side === 1) {
          const grid = dom.sv('g', { stroke: 'rgba(255,255,255,0.16)', 'stroke-width': u }, svg);
          for (let gx = Math.floor(vx); gx <= Math.ceil(vx + vw); gx++) {
            dom.sv('line', { x1: gx, y1: vy, x2: gx, y2: vy + vh }, grid);
          }
          for (let gy = Math.floor(vy); gy <= Math.ceil(vy + vh); gy++) {
            dom.sv('line', { x1: vx, y1: gy, x2: vx + vw, y2: gy }, grid);
          }
        }

        const inView = (x, y, pad) => !(x < vx - pad || x > vx + vw + pad || y < vy - pad || y > vy + vh + pad);

        if (st.mode === 'dots' && !m.squares && !isAll && m.side === 1) {
          sel.ants.forEach(function (a) {
            const k = a.x + ',' + a.y;
            (tiles[k] = tiles[k] || []).push(a);
          });
          const minPx = 4;
          Object.keys(tiles).forEach(function (k) {
            const group = tiles[k];
            const a = group[group.length - 1];
            const x = a.x + 0.5;
            const y = a.y + 0.5;
            if (!inView(x, y, 2)) return;
            const picked = st.pick && st.pick.kind === 'ant' && group.indexOf(st.pick.ant) >= 0;
            if (ppx < 2.2) {
              dom.sv(
                'rect',
                {
                  x: x - (minPx * u) / 2,
                  y: y - (minPx * u) / 2,
                  width: minPx * u,
                  height: minPx * u,
                  class: 'md-dm-mkq',
                  'data-c': COLORS[a.team],
                },
                svg
              );
              return;
            }
            if (tileMode) {
              dom.sv(
                'rect',
                {
                  x: a.x + 0.04,
                  y: a.y + 0.04,
                  width: 0.92,
                  height: 0.92,
                  class: 'md-dm-cell',
                  'data-c': COLORS[a.team],
                  'stroke-width': 1.6 * u,
                },
                svg
              );
            }
            const r = tileMode ? 0.3 : 5.4 * u;
            if (picked) {
              dom.sv('circle', { cx: x, cy: y, r: r * 2.1, fill: 'none', stroke: '#fff', 'stroke-width': 2 * u }, svg);
            }
            for (let j = 0; j < group.length - 1; j++) {
              svgShape(SHAPES[group[j].team], x + 1.5 * u, y - 1.5 * u, r, group[j].team, 1.3 * u, svg);
            }
            const topMark = svgShape(SHAPES[a.team], x, y, r, a.team, 1.5 * u, svg);
            const titleEl = dom.sv('title', {}, topMark);
            titleEl.textContent = seatDisplay(a.team) + ' \u00b7 tile ' + a.x + ', ' + a.y + ' \u00b7 ' + formatClock(a.t);
            if (group.length > 1) {
              const cnt = dom.sv(
                'text',
                { x: x + r * 1.15, y: y - r * 1.1, 'font-size': 12 * u, 'stroke-width': 3 * u },
                svg
              );
              cnt.textContent = '\u00d7' + group.length;
            }
          });
        }

        if (st.mode === 'dots' && (m.squares || isAll || m.side > 1)) {
          const merged = {};
          let mx = 0;
          const sd = m.side;
          sel.cells.forEach(function (c) {
            const k = c.x + ',' + c.y;
            const e = (merged[k] = merged[k] || { x: c.x, y: c.y, n: 0, by: [0, 0, 0, 0] });
            e.n += c.count;
            e.by[c.team] += c.count;
          });
          Object.keys(merged).forEach((k) => {
            mx = Math.max(mx, merged[k].n);
          });
          Object.keys(merged).forEach(function (k) {
            const e = merged[k];
            let lead = 0;
            for (let t2 = 1; t2 < 4; t2++) if (e.by[t2] > e.by[lead]) lead = t2;
            const px = e.x * sd;
            const py = e.y * sd;
            const wd = Math.min(sd, m.w - px);
            const ht = Math.min(sd, m.h - py);
            if (px + wd < vx || px > vx + vw || py + ht < vy || py > vy + vh) return;
            const picked2 = st.pick && st.pick.kind === 'sq' && st.pick.key === k;
            const rectNode = dom.sv(
              'rect',
              {
                x: px + 0.05 * Math.min(1, sd),
                y: py + 0.05 * Math.min(1, sd),
                width: Math.max(0.1, wd - 0.1 * Math.min(1, sd)),
                height: Math.max(0.1, ht - 0.1 * Math.min(1, sd)),
                class: 'md-dm-sq',
                'data-c': COLORS[lead],
                'fill-opacity': 0.2 + (0.6 * e.n) / Math.max(1, mx),
                'stroke-width': (picked2 ? 2.6 : 1.3) * u,
              },
              svg
            );
            const tl = dom.sv('title', {}, rectNode);
            tl.textContent = plural(e.n, 'ant', 'ants') + ' \u00b7 tiles ' + px + ', ' + py;
            if (e.n > 1 && sd * ppx > 17) {
              const t3 = dom.sv(
                'text',
                { x: px + wd / 2, y: py + ht / 2 + 4 * u, 'text-anchor': 'middle', 'font-size': 12 * u, 'stroke-width': 3 * u },
                svg
              );
              t3.textContent = String(e.n);
            }
          });
        }

        tags.forEach((tg) => {
          if (tg.parentNode) tg.parentNode.removeChild(tg);
        });
        tags = [];
        function drawRing(a, kind, label) {
          const x = a.x + 0.5;
          const y = a.y + 0.5;
          const rad = tileMode ? 0.9 : 11 * u;
          if (!inView(x, y, 0)) return;
          dom.sv(
            'circle',
            {
              cx: x,
              cy: y,
              r: rad,
              fill: 'none',
              class: 'md-dm-ring-' + kind,
              'stroke-width': 2.4 * u,
              'stroke-dasharray': kind === 'first' ? '' : 4 * u + ' ' + 3 * u,
            },
            svg
          );
          const tg = dom.el('div', 'md-dm-tag' + (kind === 'last' ? ' is-last' : ''));
          tg.appendChild(dom.el('b', '', label));
          tg.appendChild(sec.ownerDocument.createTextNode(' ' + formatClock(a.t)));
          stage.appendChild(tg);
          tags.push(tg);
          const px = (x - vx) * ppx;
          const py = (y - vy) * ppx;
          const wdt = tg.offsetWidth || 96;
          const above = py > 40;
          tg.style.top = (above ? py - 24 : py + 26) + 'px';
          tg.style.left = Math.max(4, Math.min(g.sw - wdt - 4, px - wdt / 2)) + 'px';
        }

        if (showMarks) {
          const visible = (a) => a && (st.team < 0 || a.team === st.team) && !(a.drowned && st.drowned === false);
          if (st.first && visible(m.first)) drawRing(m.first, 'first', 'First blood');
          if (st.last && visible(m.last) && m.last !== m.first) drawRing(m.last, 'last', 'Last kill');
        }

        const oldMini = stage.querySelector ? stage.querySelector('.md-dm-mini') : null;
        if (oldMini && oldMini.parentNode) oldMini.parentNode.removeChild(oldMini);
        if (st.zoom && previewUrl) {
          const mini = dom.el('div', 'md-dm-mini');
          const mi = dom.el('img', '');
          mi.alt = '';
          mi.draggable = false;
          mi.setAttribute('draggable', 'false');
          mi.src = previewUrl;
          mini.appendChild(mi);
          const bx = dom.el('i', '');
          bx.style.left = (vx / m.w) * 100 + '%';
          bx.style.top = (vy / m.h) * 100 + '%';
          bx.style.width = (vw / m.w) * 100 + '%';
          bx.style.height = (vh / m.h) * 100 + '%';
          mini.appendChild(bx);
          mini.style.setProperty('--ar', m.w + ' / ' + m.h);
          stage.appendChild(mini);
        }

        if (tipNode && tipNode.parentNode) tipNode.parentNode.removeChild(tipNode);
        tipNode = null;
        if (st.pick) {
          const tt = dom.el('div', 'md-dm-tt');
          const top2 = dom.el('div', 'md-dm-tt-head');
          const rw = dom.el('div', 'md-dm-tt-grid');
          let where = [0, 0];
          let more = '';
          if (st.pick.kind === 'ant') {
            const p = st.pick.ant;
            const same = (tiles[p.x + ',' + p.y] || [p]).length - 1;
            top2.appendChild(dom.mark(p.team));
            top2.appendChild(sec.ownerDocument.createTextNode(seatDisplay(p.team) + '\u2019s ant died'));
            const how = p.drowned
              ? 'Drowned' + (p.killer >= 0 ? '; last hit by ' + seatDisplay(p.killer) : '')
              : p.killer >= 0
              ? seatDisplay(p.killer)
              : 'Unknown';
            [
              ['Tile', p.x + ', ' + p.y],
              ['Time', formatClock(p.t)],
              ['Class', (ANT_TYPES[p.type] || 'Worker') + ' ant'],
              [p.drowned ? 'Cause' : 'Killed by', how],
            ].forEach(function (pair) {
              rw.appendChild(dom.el('span', 'md-dm-tt-k', pair[0]));
              rw.appendChild(dom.el('span', 'md-dm-tt-v', pair[1]));
            });
            if (same > 0) more = plural(same, 'more ant', 'more ants') + ' died on this tile';
            where = [(p.x + 0.5 - vx) * ppx, (p.y + 0.5 - vy) * ppx];
          } else {
            const e2 = st.pick.sq;
            const sd2 = m.side;
            top2.appendChild(sec.ownerDocument.createTextNode(plural(e2.n, 'ant', 'ants') + ' died here'));
            const by2 = [];
            for (let t5 = 0; t5 < 4; t5++) {
              if (e2.by[t5] > 0) by2.push(shortBotName(isAll ? COLORS[t5] : ctxSeatName(ctx, t5)) + ' ' + e2.by[t5]);
            }
            [
              ['Tiles', e2.x * sd2 + '\u2013' + Math.min(m.w, e2.x * sd2 + sd2) + ', ' + e2.y * sd2 + '\u2013' + Math.min(m.h, e2.y * sd2 + sd2)],
              ['Colonies', by2.join(', ')],
            ].forEach(function (pair) {
              rw.appendChild(dom.el('span', 'md-dm-tt-k', pair[0]));
              rw.appendChild(dom.el('span', 'md-dm-tt-v', pair[1]));
            });
            where = [(e2.x * sd2 + sd2 / 2 - vx) * ppx, (e2.y * sd2 + sd2 / 2 - vy) * ppx];
          }
          tt.appendChild(top2);
          tt.appendChild(rw);
          if (more) tt.appendChild(dom.el('div', 'md-dm-tt-more', more));
          tipNode = tt;
          stage.appendChild(tt);
          const tw = tt.offsetWidth || 224;
          const th = tt.offsetHeight || 110;
          let lx = where[0] + 16;
          const ly = where[1] - th / 2;
          if (lx + tw > g.sw - 6) lx = where[0] - 16 - tw;
          tt.style.left = Math.max(6, lx) + 'px';
          tt.style.top = Math.max(6, Math.min(g.sh - th - 6, ly)) + 'px';
        }
        stage._geo = g;
      };

      function findAt(clientX, clientY) {
        const g = stage._geo || geometry();
        if (!g || st.mode !== 'dots') return null;
        const r = stage.getBoundingClientRect();
        const x = (clientX - r.left) / (g.ppt * g.s) + g.vx;
        const y = (clientY - r.top) / (g.ppt * g.s) + g.vy;
        if (!m.squares && !isAll && m.side === 1) {
          let best = null;
          let bd = 1e9;
          for (let i = 0; i < sel.ants.length; i++) {
            const a = sel.ants[i];
            const dd = Math.hypot(a.x + 0.5 - x, a.y + 0.5 - y) * g.ppt * g.s;
            if (dd < bd) {
              bd = dd;
              best = a;
            }
          }
          return best && bd < 22 ? { kind: 'ant', ant: best } : null;
        }
        const sd = m.side;
        const cx = Math.floor(x / sd);
        const cy = Math.floor(y / sd);
        const e = { x: cx, y: cy, n: 0, by: [0, 0, 0, 0] };
        sel.cells.forEach(function (c) {
          if (c.x === cx && c.y === cy) {
            e.n += c.count;
            e.by[c.team] += c.count;
          }
        });
        return e.n > 0 ? { kind: 'sq', key: cx + ',' + cy, sq: e } : null;
      }

      const down = {};
      let dragged = false;
      let lastPt = null;
      stage.addEventListener('pointerdown', function (ev) {
        down[ev.pointerId] = { x: ev.clientX, y: ev.clientY };
        dragged = false;
        lastPt = { x: ev.clientX, y: ev.clientY };
        if (stage.setPointerCapture) {
          try {
            stage.setPointerCapture(ev.pointerId);
          } catch (_err) {}
        }
      });
      stage.addEventListener('pointermove', function (ev) {
        if (!down[ev.pointerId] || !lastPt) return;
        const g = geometry();
        if (!g) return;
        const dx = ev.clientX - lastPt.x;
        const dy = ev.clientY - lastPt.y;
        if (!dragged && Math.abs(dx) + Math.abs(dy) < 5) return;
        dragged = true;
        if (st.zoom) {
          st.zoom = {
            s: st.zoom.s,
            cx: g.vx + g.vw / 2 - dx / (g.ppt * g.s),
            cy: g.vy + g.vh / 2 - dy / (g.ppt * g.s),
          };
          drawStage();
        }
        lastPt = { x: ev.clientX, y: ev.clientY };
      });
      function onPointerEnd(ev) {
        const was = down[ev.pointerId];
        delete down[ev.pointerId];
        if (!was || dragged || ev.type === 'pointercancel') {
          if (!Object.keys(down).length) dragged = false;
          return;
        }
        st.pick = findAt(ev.clientX, ev.clientY);
        drawStage();
      }
      stage.addEventListener('pointerup', onPointerEnd);
      stage.addEventListener('pointercancel', onPointerEnd);
      stage.addEventListener('dragstart', function (ev) {
        ev.preventDefault();
      });
      stage.addEventListener('selectstart', function (ev) {
        ev.preventDefault();
      });
      stage.addEventListener(
        'wheel',
        function (ev) {
          ev.preventDefault();
          zoomAt(ev.deltaY < 0 ? 1.25 : 0.8, ev.clientX, ev.clientY);
        },
        { passive: false }
      );
      stage.addEventListener('keydown', function (ev) {
        const g = geometry();
        if (!g) return;
        const mv = g.vw * 0.2;
        if (ev.key === '+' || ev.key === '=') {
          zoomBy(1.6);
          ev.preventDefault();
        } else if (ev.key === '-' || ev.key === '_') {
          zoomBy(1 / 1.6);
          ev.preventDefault();
        } else if (ev.key === '0') {
          st.zoom = null;
          drawStage();
          ev.preventDefault();
        } else if (st.zoom && (ev.key === 'ArrowLeft' || ev.key === 'ArrowRight' || ev.key === 'ArrowUp' || ev.key === 'ArrowDown')) {
          st.zoom = {
            s: st.zoom.s,
            cx: g.vx + g.vw / 2 + (ev.key === 'ArrowLeft' ? -mv : ev.key === 'ArrowRight' ? mv : 0),
            cy: g.vy + g.vh / 2 + (ev.key === 'ArrowUp' ? -mv : ev.key === 'ArrowDown' ? mv : 0),
          };
          drawStage();
          ev.preventDefault();
        } else if (ev.key === 'Escape' && st.pick) {
          st.pick = null;
          drawStage();
          ev.stopPropagation();
        }
      });
    }

    function pickScope(scope) {
      if (scope === st.scope) return;
      st.team = -1;
      st.pick = null;
      st.zoom = null;
      if (scope === 'match') {
        st.scope = 'match';
        st.sumState = '';
        renderCard();
        drawStage();
        return;
      }
      if (st.sum) {
        st.scope = 'all';
        st.sumState = '';
        renderCard();
        drawStage();
        return;
      }
      st.sumState = 'loading';
      renderCard();
      drawStage();
      Promise.resolve(fetchMapDeaths(mapName))
        .then(function (data) {
          if (typeof isDestroyed === 'function' && isDestroyed()) return;
          const sum = decodeDeaths(data);
          if (!sum || sum.w !== model.w || sum.h !== model.h) {
            st.sumState = 'none';
            renderCard();
            drawStage();
            return;
          }
          st.sum = sum;
          st.scope = 'all';
          st.sumState = '';
          renderCard();
          drawStage();
        })
        .catch(function () {
          if (typeof isDestroyed === 'function' && isDestroyed()) return;
          st.sumState = 'none';
          renderCard();
          drawStage();
        });
    }

    renderCard();
    registerRedraw(() => drawStage());
    if (typeof registerThemeRefresh === 'function') {
      registerThemeRefresh(function () {
        renderCard();
        drawStage();
      });
    }
    return sec;
  }

  // ---- Activity Breakdown (1:1 parity with web/match_stats.js) ----
  function buildActivitySection(dom, rec, registerThemeRefresh) {
    const ctx = contextOf(rec);
    const a = ctx.d && obj(ctx.d.activity);
    const pm = a && list(a.per_minute);
    if (!pm || !ctx.played.some((p) => list(pm[p]).length > 0)) return null;

    const kinds = obj(a.by_kind);
    let minutes = 0;
    ctx.played.forEach((p) => {
      minutes = Math.max(minutes, Math.min(MAX_MINUTES, list(pm[p]).length));
    });
    const total = ctx.played.reduce((acc, p) => acc + sumNums(pm[p]), 0);
    const s = dom.panel('activity', 'Activity Breakdown', numberText(total) + ' orders in all');

    let gmax = 0;
    ctx.played.forEach((p) => {
      list(pm[p])
        .slice(0, minutes)
        .forEach((v) => {
          gmax = Math.max(gmax, num(v));
        });
    });

    s.appendChild(dom.el('h3', 'md-subhead', 'Orders per Minute'));
    const heatWrap = dom.el('div', 'md-heat-scroll');
    const heat = dom.el('div', 'md-heat');
    heat.style.setProperty('--n', String(minutes));
    heat.setAttribute('role', 'table');
    heat.setAttribute('aria-label', 'Orders of each seat in each minute');

    const hdr = dom.el('div', 'md-hrow is-hdr');
    hdr.setAttribute('role', 'row');
    hdr.appendChild(dom.el('span', 'md-hl', 'Minute'));
    for (let m = 0; m < minutes; m++) hdr.appendChild(dom.el('span', 'md-hm', String(m + 1)));
    heat.appendChild(hdr);

    const paintedCells = [];
    ctx.played.forEach(function (p) {
      const r = dom.el('div', 'md-hrow');
      r.setAttribute('role', 'row');
      const lab = dom.el('span', 'md-hl');
      lab.appendChild(dom.swatch(COLORS[p]));
      lab.appendChild(dom.el('span', 'md-hn', ctxSeatName(ctx, p)));
      r.appendChild(lab);

      const rowMax = Math.max.apply(null, list(pm[p]).slice(0, minutes).map(num).concat([0]));
      for (let k = 0; k < minutes; k++) {
        const v = atNum(pm[p], k);
        const cell = dom.el(
          'span',
          'md-hc' + (v === 0 ? ' is-zero' : '') + (v === rowMax && v > 0 ? ' is-top' : ''),
          v ? String(v) : '\u00b7'
        );
        cell.setAttribute('role', 'cell');
        cell.title = ctxSeatName(ctx, p) + ', minute ' + (k + 1) + ': ' + v + ' orders';
        if (v > 0 && gmax > 0) {
          paintedCells.push({ node: cell, seat: p, alpha: 0.18 + (0.82 * v) / gmax });
        }
        r.appendChild(cell);
      }
      heat.appendChild(r);
    });

    function paintHeatmapCells() {
      const palette = readThemePalette(s.ownerDocument, s);
      paintedCells.forEach(function (entry) {
        const t = tintOf(palette.seats[entry.seat], entry.alpha, palette.baseRgb);
        entry.node.style.background = t.background;
        entry.node.style.color = t.color;
      });
    }
    paintHeatmapCells();
    if (typeof registerThemeRefresh === 'function') registerThemeRefresh(paintHeatmapCells);

    heatWrap.appendChild(heat);
    s.appendChild(heatWrap);
    s.appendChild(
      dom.el(
        'p',
        'md-footnote',
        'More saturated cells indicate more orders in that minute (shared scale). A ring marks each colony\u2019s busiest minute.'
      )
    );

    // Orders by kind table
    s.appendChild(dom.el('h3', 'md-subhead', 'Orders by Kind'));
    const kindDefs = [
      ['move', 'Moves'],
      ['attack', 'Attacks'],
      ['bomb', 'Bombs'],
      ['fire', 'Fires'],
      ['bridge', 'Bridges'],
      ['raid', 'Raids'],
    ];
    const cols = [{ label: 'Orders', val: (p) => sumNums(pm[p]), first: false }].concat(
      kindDefs.map((k, i) => ({ label: k[1], val: (p) => atNum(kinds[k[0]], p), first: i === 0 }))
    );
    const maxCols = cols.map((c) => Math.max.apply(null, ctx.played.map((p) => num(c.val(p))).concat([0])));

    const tblWrap = dom.el('div', 'md-tbl-wrap');
    const tbl = dom.el('table', 'md-tbl md-tbl-compact');
    const thead = dom.el('thead', '');
    const hr = dom.el('tr', '');
    hr.appendChild(dom.el('th', '', 'Player'));
    cols.forEach((c) => hr.appendChild(dom.el('th', c.first ? 'is-sp' : '', c.label)));
    thead.appendChild(hr);
    tbl.appendChild(thead);

    const tbody = dom.el('tbody', '');
    ctx.played.forEach(function (p) {
      const tr = dom.el('tr', '');
      const tdWho = dom.el('td', '');
      const w = dom.el('span', 'md-who');
      w.appendChild(dom.swatch(COLORS[p]));
      w.appendChild(dom.el('span', 'md-who-name', ctxSeatName(ctx, p)));
      tdWho.appendChild(w);
      tr.appendChild(tdWho);
      cols.forEach(function (c, i) {
        const v = num(c.val(p));
        const td = dom.el('td', c.first ? 'is-sp' : '');
        td.appendChild(dom.el('b', v ? 'md-num' : 'md-num is-zero', numberText(v)));
        td.appendChild(dom.meter(COLORS[p], v, maxCols[i]));
        tr.appendChild(td);
      });
      tbody.appendChild(tr);
    });
    tbl.appendChild(tbody);
    tblWrap.appendChild(tbl);
    s.appendChild(tblWrap);

    const facts = activityFacts(ctx, minutes);
    if (facts.length) {
      const dl = dom.el('dl', 'md-facts md-facts-3col');
      facts.forEach(function (row) {
        const box = dom.el('div', 'md-fact-item');
        box.appendChild(dom.el('dt', '', row[0]));
        const dd = dom.el('dd', '');
        dd.appendChild(dom.sayParts(ctx, row[1]));
        box.appendChild(dd);
        dl.appendChild(box);
      });
      s.appendChild(dl);
    }

    s.appendChild(
      dom.el(
        'p',
        'md-footnote',
        'Includes every order issued by players and bots: moves, attacks, special abilities (bombs, fires, bridges, raids), stops, hatches, and alliance offers.'
      )
    );
    return s;
  }

  function buildNoStatsSection(dom, rec) {
    const note = noStatsNote(rec);
    if (!note) return null;
    const s = dom.panel('more', 'Extended Stats');
    s.appendChild(dom.el('p', 'md-quiet', note));
    return s;
  }

  function buildAboutSection(dom, rec, sides, helpers) {
    const s = dom.panel('about', 'About This Match');
    const dm = decodeDeaths(obj(rec).deaths);
    const title = helpers && typeof helpers.formatMapLabel === 'function' ? helpers.formatMapLabel(rec.map) : mapTitle(rec.map);
    const mapExtra = dm ? ' (' + dm.w + ' \u00d7 ' + dm.h + ')' : '';
    const secs = typeof rec.seconds === 'number' ? rec.seconds : typeof rec.turns === 'number' ? Math.floor(rec.turns / 20) : 0;
    const rankedLen = rankedOf(sides).length;
    const seatsLen = seatsOf(rec).length;
    const fmtExtra = rankedLen && seatsLen && rankedLen !== seatsLen ? ', ' + rankedLen + ' sides at end' : '';

    const items = [
      ['Map', title + mapExtra],
      ['Mode', modeText(rec.mode)],
      ['Players', playersText(rec) || '\u2014'],
      ['Format', (formatText(rec.format) || '\u2014') + fmtExtra],
      ['Length', formatClock(secs) + (whole(rec.turns) ? ' (' + numberText(rec.turns) + ' turns)' : '')],
      ['Ended', formatWhen(rec.ended, new Date()) || '\u2014'],
      ['How it ended', howEnded(rec) || '\u2014'],
      ['Game version', cleanText(text(rec.game), 32) || '\u2014'],
    ];

    const dl = dom.el('dl', 'md-facts md-facts-4col');
    items.forEach(function (pair) {
      const box = dom.el('div', 'md-fact-item');
      box.appendChild(dom.el('dt', '', pair[0]));
      box.appendChild(dom.el('dd', '', pair[1]));
      dl.appendChild(box);
    });
    s.appendChild(dl);
    if (rec.id) s.appendChild(dom.el('p', 'md-id-footer', 'Match ID: ' + cleanText(rec.id, 80)));
    return s;
  }

  // =========================================================================
  // 8. Main Entry Point: renderMatchDetail(...)
  // =========================================================================

  function fetchJsonWithTimeout(fetcher, url, timeoutMs, externalSignal) {
    const canAbort = typeof AbortController === 'function';
    const controller = canAbort ? new AbortController() : null;
    const timer = controller ? setTimeout(() => controller.abort(), timeoutMs || 8000) : null;
    const onExternalAbort = () => {
      if (controller) controller.abort();
    };
    if (externalSignal && typeof externalSignal.addEventListener === 'function') {
      externalSignal.addEventListener('abort', onExternalAbort, { once: true });
    }
    return Promise.resolve()
      .then(() =>
        fetcher(url, {
          method: 'GET',
          cache: 'no-store',
          headers: { Accept: 'application/json' },
          signal: controller ? controller.signal : undefined,
        })
      )
      .then(function (res) {
        if (!res) return { ok: false, status: 0, data: null };
        return res
          .json()
          .then((data) => ({ ok: Boolean(res.ok), status: res.status || 0, data }))
          .catch(() => ({ ok: false, status: res.status || 0, data: null }));
      })
      .catch(function (err) {
        return { ok: false, status: 0, data: null, error: err && err.message ? err.message : String(err) };
      })
      .finally(function () {
        if (timer) clearTimeout(timer);
        if (externalSignal && typeof externalSignal.removeEventListener === 'function') {
          externalSignal.removeEventListener('abort', onExternalAbort);
        }
      });
  }

  function renderMatchDetail(options) {
    const opts = options && typeof options === 'object' ? options : {};
    const container = opts.container;
    if (!container) return { destroy() {}, reload() {} };

    const doc = container.ownerDocument || (typeof document !== 'undefined' ? document : null);
    const win = (doc && doc.defaultView) || (typeof window !== 'undefined' ? window : null);
    const dom = createDomTools(doc);
    const helpers = opts.helpers || {};
    const showToast = helpers.showToast || opts.showToast;
    const baseUrl = normalizeBaseUrl(opts.serverUrl);
    const matchId = cleanText(
      String(opts.matchId || (opts.summaryItem && (opts.summaryItem.id || idOfFile(opts.summaryItem.file))) || ''),
      80
    );
    const fetcher =
      typeof opts.fetcher === 'function'
        ? opts.fetcher
        : typeof fetch === 'function'
        ? fetch.bind(globalThis)
        : null;

    let destroyed = false;
    let activeAbort = null;
    let redrawFns = [];
    let themeRefreshFns = [];
    let resizeRaf = 0;

    function runRedraws(force) {
      if (destroyed) return;
      redrawFns.forEach(function (fn) {
        try {
          fn(force);
        } catch (_err) {}
      });
    }

    function onWindowResize() {
      if (destroyed || resizeRaf) return;
      const schedule = win && typeof win.requestAnimationFrame === 'function' ? win.requestAnimationFrame : (cb) => setTimeout(cb, 16);
      resizeRaf = schedule(function () {
        resizeRaf = 0;
        runRedraws(false);
      });
    }

    if (win && typeof win.addEventListener === 'function') {
      win.addEventListener('resize', onWindowResize);
    }

    let themeObserver = null;
    if (win && typeof win.MutationObserver === 'function' && doc && doc.documentElement) {
      themeObserver = new win.MutationObserver(function () {
        if (destroyed) return;
        themeRefreshFns.forEach(function (fn) {
          try {
            fn();
          } catch (_err) {}
        });
      });
      themeObserver.observe(doc.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    }

    function fetchMapDeaths(mapName) {
      if (opts.platform && typeof opts.platform.fetchDeathMap === 'function') {
        return Promise.resolve(opts.platform.fetchDeathMap(mapName)).then((r) =>
          r && r.ok ? (r.deaths || r.data || null) : null
        );
      }
      if (!fetcher || !baseUrl || !mapName) return Promise.resolve(null);
      const url = baseUrl + '/history/deaths?map=' + encodeQueryStrict(mapName);
      return fetchJsonWithTimeout(fetcher, url, 8000, activeAbort ? activeAbort.signal : null).then((r) =>
        r.ok ? r.data : null
      );
    }

    function mountRecord(rec, bannerNotice) {
      if (destroyed) return;
      redrawFns = [];
      themeRefreshFns = [];
      dom.clear(container);

      const rootEl = dom.el('div', 'match-detail');
      rootEl.appendChild(
        buildBackHeader(dom, {
          matchId: rec.id || matchId,
          rec,
          serverUrl: baseUrl,
          onBack: opts.onBack,
          showToast,
        })
      );

      if (bannerNotice) {
        const notice = dom.el('div', 'md-banner');
        notice.appendChild(dom.el('span', '', bannerNotice));
        const retryBtn = dom.el('button', 'btn-sm btn-gold-outline', 'Retry');
        retryBtn.type = 'button';
        retryBtn.addEventListener('click', () => load());
        notice.appendChild(retryBtn);
        rootEl.appendChild(notice);
      }

      const sides = sidesOf(rec);
      const sections = [
        buildHeroSection(dom, rec, sides, {
          serverUrl: baseUrl,
          helpers,
          onWatchReplay: opts.onWatchReplay,
        }),
        buildHighlightsStrip(dom, rec, rootEl),
        buildScoreboardSection(dom, rec, sides),
        buildSpecialAntsSection(dom, rec),
        buildOverTimeSection(dom, rec, (fn) => redrawFns.push(fn)),
        buildActivityCurveSection(dom, rec),
        buildDeathMapSection(dom, rec, {
          serverUrl: baseUrl,
          helpers,
          fetchMapDeaths,
          registerRedraw: (fn) => redrawFns.push(fn),
          registerThemeRefresh: (fn) => themeRefreshFns.push(fn),
          isDestroyed: () => destroyed,
        }),
        buildActivitySection(dom, rec, (fn) => themeRefreshFns.push(fn)),
        buildNoStatsSection(dom, rec),
        buildAboutSection(dom, rec, sides, helpers),
      ];

      sections.forEach(function (secNode) {
        if (secNode) rootEl.appendChild(secNode);
      });
      container.appendChild(rootEl);

      // Draw width-dependent SVG charts & death map stage after mount
      const raf = win && typeof win.requestAnimationFrame === 'function' ? win.requestAnimationFrame : null;
      if (raf) {
        raf(() => runRedraws(true));
      } else {
        runRedraws(true);
      }
    }

    function mountLoading() {
      dom.clear(container);
      const rootEl = dom.el('div', 'match-detail');
      rootEl.appendChild(
        buildBackHeader(dom, {
          matchId,
          rec: opts.summaryItem || null,
          serverUrl: baseUrl,
          onBack: opts.onBack,
          showToast,
        })
      );
      if (opts.summaryItem && typeof opts.summaryItem === 'object') {
        const sides = sidesOf(opts.summaryItem);
        rootEl.appendChild(
          buildHeroSection(dom, opts.summaryItem, sides, {
            serverUrl: baseUrl,
            helpers,
            onWatchReplay: opts.onWatchReplay,
          })
        );
      }
      const loadCard = dom.el('div', 'md-panel md-loading-card');
      loadCard.appendChild(dom.el('div', 'md-spinner'));
      loadCard.appendChild(dom.el('span', '', 'Loading full match statistics\u2026'));
      rootEl.appendChild(loadCard);
      container.appendChild(rootEl);
    }

    function mountError(message, canRetry) {
      if (destroyed) return;
      dom.clear(container);
      const rootEl = dom.el('div', 'match-detail');
      rootEl.appendChild(
        buildBackHeader(dom, {
          matchId,
          rec: null,
          serverUrl: baseUrl,
          onBack: opts.onBack,
          showToast,
        })
      );
      const errPanel = dom.el('section', 'md-panel md-error-panel');
      errPanel.appendChild(dom.el('h2', 'md-panel-title', 'Match Stats Unavailable'));
      errPanel.appendChild(dom.el('p', 'md-quiet', message));
      const row = dom.el('div', 'md-error-actions');
      if (canRetry) {
        const retryBtn = dom.el('button', 'btn-sm btn-emerald', 'Try Again');
        retryBtn.type = 'button';
        retryBtn.addEventListener('click', () => load());
        row.appendChild(retryBtn);
      }
      const backBtn = dom.el('button', 'btn-sm btn-ghost', '\u2039 Back to Match History');
      backBtn.type = 'button';
      backBtn.addEventListener('click', () => {
        if (typeof opts.onBack === 'function') opts.onBack();
      });
      row.appendChild(backBtn);
      errPanel.appendChild(row);
      rootEl.appendChild(errPanel);
      container.appendChild(rootEl);
    }

    function load() {
      if (destroyed) return;
      if (activeAbort) {
        try {
          activeAbort.abort();
        } catch (_err) {}
      }
      activeAbort = typeof AbortController === 'function' ? new AbortController() : null;

      if (!matchId || !ID_RE.test(matchId)) {
        if (opts.summaryItem && typeof opts.summaryItem === 'object') {
          mountRecord(opts.summaryItem, '');
        } else {
          mountError('Invalid or missing match ID.', false);
        }
        return Promise.resolve();
      }

      if (!fetcher || !baseUrl) {
        if (opts.summaryItem) {
          mountRecord(opts.summaryItem, 'Offline mode: showing cached match summary.');
        } else {
          mountError('Server address is not configured.', false);
        }
        return Promise.resolve();
      }

      mountLoading();

      const detailPromise =
        opts.platform && typeof opts.platform.fetchMatchDetail === 'function'
          ? Promise.resolve(opts.platform.fetchMatchDetail(matchId)).then((r) => {
              const payload = (r && (r.data || r.record)) || null;
              return {
                ok: Boolean(r && r.ok && payload),
                status: (r && r.status) || 0,
                data: payload,
              };
            })
          : fetchJsonWithTimeout(
              fetcher,
              baseUrl + '/history/' + encodeURIComponent(matchId),
              8000,
              activeAbort ? activeAbort.signal : null
            );

      return detailPromise.then(function (r) {
        if (destroyed) return;
        if (r.ok && r.data && typeof r.data === 'object' && Array.isArray(r.data.seats)) {
          mountRecord(r.data, '');
          return;
        }
        if (opts.summaryItem && typeof opts.summaryItem === 'object') {
          const reason =
            r.status === 404
              ? 'Full replay analytics are not yet indexed for this match \u2014 showing summary.'
              : 'Could not reach server for full stats \u2014 showing summary.';
          mountRecord(opts.summaryItem, reason);
          return;
        }
        if (r.status === 404) {
          mountError('This match is not in the server history yet. Newly finished matches can take a moment to appear.', true);
        } else {
          mountError('Could not load match statistics from the server right now.', true);
        }
      });
    }

    function destroy() {
      destroyed = true;
      if (activeAbort) {
        try {
          activeAbort.abort();
        } catch (_err) {}
        activeAbort = null;
      }
      if (win && typeof win.removeEventListener === 'function') {
        win.removeEventListener('resize', onWindowResize);
      }
      if (themeObserver) {
        try {
          themeObserver.disconnect();
        } catch (_err) {}
        themeObserver = null;
      }
      redrawFns = [];
      themeRefreshFns = [];
    }

    const readyPromise = load();
    return { destroy, reload: load, ready: readyPromise };
  }

  return {
    // Main UI entry point
    renderMatchDetail,
    // Constants
    ID_RE,
    FILE_RE,
    COLORS,
    SHAPES,
    ANT_TYPES,
    ACT_WEIGHTS,
    ACT_KINDS,
    // Formatting & record helpers
    cleanText,
    whole,
    numberText,
    signedNumberText,
    formatClock,
    turnsClock,
    formatWhen,
    formatText,
    modeText,
    mapKey,
    mapTitle,
    fileOfId,
    idOfFile,
    encodeQueryStrict,
    colorOf,
    seatLabel,
    seatsOf,
    sidesOf,
    rankedOf,
    sideName,
    scoreText,
    winnerSide,
    noWinnerText,
    playersText,
    howEnded,
    columnsOf,
    sideTotals,
    shareOf,
    recState,
    detailsOf,
    // Stats, highlights, special ants & over-time helpers
    contextOf,
    leadersOf,
    leadSentence,
    chipsOf,
    overTimeFacts,
    activityFacts,
    specialOf,
    hasStats,
    noStatsNote,
    niceStep,
    tintOf,
    extractOverTimeModel,
    // Activity curve helpers (web/replay_activity.js parity)
    activityShape,
    decodeAction,
    decodeDeathsToAction,
    activitySeriesOf,
    smoothActivity,
    buildActivityCurve,
    activityTipOf,
    // Death heatmap helpers (web/death_map.js parity)
    takeBase64,
    decodeDeaths,
    isHugeDeathMap,
    selectDeaths,
    deathPointsOf,
    deathRadiusOf,
    busiestDeathSpot,
    heatRamp,
    heatRampCss,
    heatField,
    heatPixels,
    dmTickStep,
  };
});
