(function (root, factory) {
  'use strict';
  if (typeof module === 'object' && module.exports) {
    module.exports = factory();
  } else {
    root.AntsBuildInfo = factory();
  }
})(typeof globalThis !== 'undefined' ? globalThis : typeof window !== 'undefined' ? window : this, function () {
  'use strict';

  const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];

  function cleanValue(raw, maxLen) {
    if (raw == null) return '';
    const s = String(raw).replace(/[\r\n\t]+/g, ' ').trim();
    if (!s || /^@@[A-Z0-9_]+@@$/.test(s)) return '';
    if (s.toLowerCase() === 'unknown' || s.toLowerCase() === 'none') return '';
    return maxLen && s.length > maxLen ? s.slice(0, maxLen) : s;
  }

  function cleanBuildNumber(raw) {
    const s = cleanValue(raw, 24).replace(/^#+/, '').trim();
    if (!s || !/^\d{1,12}$/.test(s)) return '';
    return s;
  }

  function cleanBuildId(raw) {
    const s = cleanValue(raw, 40);
    if (!s) return '';
    if (/^[0-9a-f]{8,40}$/i.test(s)) return s.slice(0, 7).toLowerCase();
    return /^[A-Za-z0-9._-]{1,24}$/.test(s) ? s : '';
  }

  function normalizeBuildInfo(raw) {
    if (!raw || typeof raw !== 'object') {
      return { buildNumber: '', buildId: '', buildDate: '' };
    }
    const buildNumber = cleanBuildNumber(raw.buildNumber != null ? raw.buildNumber : raw.number);
    const buildId = cleanBuildId(raw.buildId != null ? raw.buildId : (raw.sha != null ? raw.sha : raw.commit));
    const buildDate = cleanValue(raw.buildDate != null ? raw.buildDate : (raw.built != null ? raw.built : raw.date), 64);
    return { buildNumber, buildId, buildDate };
  }

  function formatBuildDate(rawDate) {
    const s = cleanValue(rawDate, 64);
    if (!s) return '';
    // Matches YYYY-MM-DD (including "2026-12-15 18:55 PT" or ISO "2026-12-15T18:55:00Z")
    const ymd = /^(\d{4})-(\d{2})-(\d{2})(?:$|[\sT])/.exec(s);
    if (ymd) {
      const year = Number(ymd[1]);
      const month = Number(ymd[2]);
      const day = Number(ymd[3]);
      if (year >= 2000 && year <= 2199 && month >= 1 && month <= 12 && day >= 1 && day <= 31) {
        return `${MONTHS[month - 1]} ${day}, ${year}`;
      }
    }
    // Compact YYYYMMDD (e.g., fallback build stamp)
    const compact = /^(\d{4})(\d{2})(\d{2})(?:$|[^0-9])/.exec(s);
    if (compact) {
      const year = Number(compact[1]);
      const month = Number(compact[2]);
      const day = Number(compact[3]);
      if (year >= 2000 && year <= 2199 && month >= 1 && month <= 12 && day >= 1 && day <= 31) {
        return `${MONTHS[month - 1]} ${day}, ${year}`;
      }
    }
    const parsed = Date.parse(s);
    if (Number.isFinite(parsed)) {
      const d = new Date(parsed);
      return `${MONTHS[d.getUTCMonth()]} ${d.getUTCDate()}, ${d.getUTCFullYear()}`;
    }
    return s;
  }

  function formatBuildMetaLine(raw) {
    const info = normalizeBuildInfo(raw);
    const dateText = formatBuildDate(info.buildDate);
    const parts = [];
    if (info.buildNumber && info.buildId) {
      parts.push(`Build #${info.buildNumber} (${info.buildId})`);
    } else if (info.buildNumber) {
      parts.push(`Build #${info.buildNumber}`);
    } else if (info.buildId) {
      parts.push(`Build ${info.buildId}`);
    }
    if (dateText) {
      parts.push(parts.length ? dateText : `Built ${dateText}`);
    }
    return parts.join(' \u00b7 ');
  }

  function formatBuildTooltipTag(raw) {
    const info = normalizeBuildInfo(raw);
    const dateText = formatBuildDate(info.buildDate);
    const parts = [];
    if (info.buildNumber) {
      parts.push(`Build #${info.buildNumber}`);
    } else if (info.buildId) {
      parts.push(`Build ${info.buildId}`);
    }
    if (dateText) {
      parts.push(parts.length ? dateText : `Built ${dateText}`);
    }
    return parts.join(' \u00b7 ');
  }

  function withBuildTag(prefix, tag, suffix) {
    const body = tag ? `${prefix} \u00b7 ${tag}` : prefix;
    return suffix ? `${body} \u2014 ${suffix}` : body;
  }

  function formatVersionTooltip(opts) {
    const o = opts && typeof opts === 'object' ? opts : {};
    const status = String(o.status || 'idle');
    const ver = cleanValue(o.version, 32) || '0.28.0';
    const isElectron = o.isElectron !== false;
    const tag = formatBuildTooltipTag(o.buildInfo);

    if (!isElectron || status === 'web') {
      return withBuildTag(`Web client (v${ver})`, tag, 'click to view Profile & Version');
    }
    if (status === 'checking') {
      return withBuildTag('Checking for updates...', tag, '');
    }
    if (status === 'available') {
      const targetVer = cleanValue(o.targetVersion, 32) || '';
      if (o.manualDownload) {
        return withBuildTag(`Update v${targetVer} available`, tag, 'click to download');
      }
      return withBuildTag(`Update v${targetVer} found`, tag, 'downloading...');
    }
    if (status === 'downloading') {
      const pct = Number.isFinite(Number(o.percent)) ? Math.max(0, Math.min(100, Math.round(Number(o.percent)))) : 0;
      return withBuildTag(`Downloading update (${pct}%)...`, tag, '');
    }
    if (status === 'downloaded') {
      const targetVer = cleanValue(o.targetVersion, 32) || '';
      return withBuildTag(`Update v${targetVer} ready`, tag, 'click to restart & update');
    }
    if (status === 'not-available') {
      return withBuildTag(`Up to date (v${ver})`, tag, 'click to check again');
    }
    if (status === 'dev') {
      return withBuildTag(`Development build (v${ver})`, tag, 'click to open Profile & Updates');
    }
    if (status === 'error') {
      const errText = cleanValue(o.error, 140) || 'Could not check for updates.';
      return withBuildTag(errText, tag, 'click to retry');
    }
    return withBuildTag(`Ants & Uncles v${ver}`, tag, 'click to check for updates');
  }

  function readDomBuildInfo(doc) {
    if (!doc || typeof doc.querySelector !== 'function') {
      return { buildNumber: '', buildId: '', buildDate: '' };
    }
    try {
      const hdr = doc.querySelector('header.topnav');
      if (!hdr || typeof hdr.getAttribute !== 'function') {
        return { buildNumber: '', buildId: '', buildDate: '' };
      }
      return normalizeBuildInfo({
        buildNumber: hdr.getAttribute('data-build-number') || '',
        buildId: hdr.getAttribute('data-build') || '',
        buildDate: hdr.getAttribute('data-built') || '',
      });
    } catch (_err) {
      return { buildNumber: '', buildId: '', buildDate: '' };
    }
  }

  return {
    normalizeBuildInfo,
    formatBuildDate,
    formatBuildMetaLine,
    formatBuildTooltipTag,
    formatVersionTooltip,
    readDomBuildInfo,
  };
});
