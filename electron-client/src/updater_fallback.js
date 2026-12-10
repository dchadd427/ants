'use strict';

const {
  buildValidatedReleaseUrl,
  isAllowedReleaseDownloadUrl,
} = require('./security_guards');

const GITHUB_LATEST_RELEASE_API_URL =
  'https://api.github.com/repos/dchadd427/ants-dist/releases/latest';
const PERIODIC_UPDATE_CHECK_INTERVAL_MS = 30 * 60 * 1000;
const SEMVER_RE = /^v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?(?:\+[0-9A-Za-z.-]+)?$/;

function parseSemver(raw) {
  if (typeof raw !== 'string') return null;
  const match = SEMVER_RE.exec(raw.trim());
  if (!match) return null;
  return {
    major: Number(match[1]),
    minor: Number(match[2]),
    patch: Number(match[3]),
    prerelease: match[4] || '',
  };
}

function compareSemver(a, b) {
  const pa = parseSemver(a);
  const pb = parseSemver(b);
  if (!pa || !pb) return null;
  if (pa.major !== pb.major) return pa.major > pb.major ? 1 : -1;
  if (pa.minor !== pb.minor) return pa.minor > pb.minor ? 1 : -1;
  if (pa.patch !== pb.patch) return pa.patch > pb.patch ? 1 : -1;
  if (!pa.prerelease && !pb.prerelease) return 0;
  if (!pa.prerelease && pb.prerelease) return 1;
  if (pa.prerelease && !pb.prerelease) return -1;
  if (pa.prerelease === pb.prerelease) return 0;
  return pa.prerelease > pb.prerelease ? 1 : -1;
}

async function checkGithubLatestReleaseFallback(options = {}) {
  const currentVersion = typeof options.currentVersion === 'string'
    ? options.currentVersion.trim().replace(/^v/i, '')
    : '0.0.0';
  const fetchImpl = typeof options.fetchImpl === 'function' ? options.fetchImpl : global.fetch;
  const timeoutMs = Number.isFinite(options.timeoutMs) && options.timeoutMs > 0
    ? options.timeoutMs
    : 5000;

  if (typeof fetchImpl !== 'function') {
    return { ok: false, status: 'error', error: 'Fetch API unavailable for update check.' };
  }

  const controller = typeof AbortController === 'function' ? new AbortController() : null;
  const timer = controller ? setTimeout(() => controller.abort(), timeoutMs) : null;
  if (timer && typeof timer.unref === 'function') timer.unref();

  try {
    const res = await fetchImpl(GITHUB_LATEST_RELEASE_API_URL, {
      method: 'GET',
      headers: {
        Accept: 'application/vnd.github+json',
        'User-Agent': `Ants-and-Uncles-Client/${currentVersion || '0.0.0'}`,
      },
      ...(controller ? { signal: controller.signal } : {}),
    });
    if (!res || !res.ok) {
      const code = res && typeof res.status === 'number' ? res.status : 'unknown';
      return { ok: false, status: 'error', error: `GitHub release check failed (HTTP ${code}).` };
    }
    const data = await res.json();
    const rawTag = data && typeof data.tag_name === 'string' ? data.tag_name.trim() : '';
    const latestVersion = rawTag.replace(/^v/i, '');
    const cmp = compareSemver(latestVersion, currentVersion);
    if (cmp === null) {
      return { ok: false, status: 'error', error: 'GitHub release returned an invalid version.' };
    }
    if (cmp > 0) {
      const candidateUrl = data && typeof data.html_url === 'string' ? data.html_url.trim() : '';
      const releaseUrl = isAllowedReleaseDownloadUrl(candidateUrl)
        ? candidateUrl
        : buildValidatedReleaseUrl(latestVersion);
      return {
        ok: true,
        status: 'available',
        manualDownload: true,
        version: latestVersion,
        releaseUrl,
      };
    }
    return {
      ok: true,
      status: 'not-available',
      version: currentVersion,
    };
  } catch (err) {
    const isAbort = err && (err.name === 'AbortError' || /abort/i.test(String(err.message || '')));
    const message = isAbort
      ? 'Update check timed out.'
      : (err && err.message ? err.message : String(err));
    return { ok: false, status: 'error', error: message };
  } finally {
    if (timer) clearTimeout(timer);
  }
}

function createPeriodicUpdateChecker(options = {}) {
  const intervalMs = Number.isFinite(options.intervalMs) && options.intervalMs > 0
    ? options.intervalMs
    : PERIODIC_UPDATE_CHECK_INTERVAL_MS;
  const isMatchRunning = typeof options.isMatchRunning === 'function'
    ? options.isMatchRunning
    : () => false;
  const checkUpdate = typeof options.checkUpdate === 'function'
    ? options.checkUpdate
    : () => {};
  const setIntervalFn = typeof options.setIntervalFn === 'function'
    ? options.setIntervalFn
    : setInterval;
  const clearIntervalFn = typeof options.clearIntervalFn === 'function'
    ? options.clearIntervalFn
    : clearInterval;

  let stopped = false;
  const handle = setIntervalFn(() => {
    if (stopped) return;
    if (isMatchRunning()) return;
    try {
      Promise.resolve(checkUpdate()).catch(() => {});
    } catch (_err) {
      // Ignore synchronous check errors in background timer.
    }
  }, intervalMs);

  if (handle && typeof handle.unref === 'function') {
    handle.unref();
  }

  return {
    stop() {
      if (stopped) return;
      stopped = true;
      clearIntervalFn(handle);
    },
  };
}

module.exports = {
  GITHUB_LATEST_RELEASE_API_URL,
  PERIODIC_UPDATE_CHECK_INTERVAL_MS,
  parseSemver,
  compareSemver,
  checkGithubLatestReleaseFallback,
  createPeriodicUpdateChecker,
};
